#!/usr/bin/env python3
"""Compare the Astra prediction-tree pass with the locked quality gates."""

import argparse
import json
import subprocess
import tempfile
import time
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path

from blockiness_m0 import (
    ENCODER, QINDICES, boundary_diagnostic, sha256_file, split_planes, ssim_q1e9,
)
from blocky_m1_gate import baya_weaver_cases, prepared_corpus_cases
from blocky_m4_partition_gate import decode_exact, tokens
from m3_dc_model import qlookup


BUILD = ENCODER / "build"
METRICS = ENCODER / "metrics"
CLI = BUILD / "av2-encoder-experiment"
DRIVER = BUILD / "ac8x8-color-gate-driver"


def measure(job):
    case, q, avm, project, directory = job
    source = Path(case["source_path"])
    fmt = case["pixel_format"]
    w, h = case["width"], case["height"]
    name = case["id"].removesuffix("q100") + f"q{q}"
    if sha256_file(source) != case["source_sha256"]:
        raise ValueError(f"{name}: source hash mismatch")
    work = directory / name
    work.mkdir()
    obu = work / "rd.obu"
    local = work / "local.raw"
    start = time.monotonic_ns()
    cli = subprocess.run(
        [CLI, source, "--width", str(w), "--height", str(h), "--qindex",
         str(q), "-o", obu],
        check=True, stderr=subprocess.PIPE, timeout=300)
    elapsed = time.monotonic_ns() - start
    stats = tokens(cli.stderr.decode())
    repeat = work / "repeat.obu"
    subprocess.run([DRIVER, source, str(w), str(h), str(q), repeat, local, fmt],
                   check=True, stdout=subprocess.PIPE, timeout=300)
    if obu.read_bytes() != repeat.read_bytes():
        raise ValueError(f"{name}: CLI and second core encode differ")
    decoded = decode_exact(obu, fmt, avm, project, work)
    if decoded != local.read_bytes():
        raise ValueError(f"{name}: local reconstruction mismatch")
    if stats.get("cfl_blocks"):
        previous = METRICS / "blocky-m3-gate" / f"{name}.obu"
        before = decode_exact(previous, fmt, avm, project, work)
        if decoded[:w*h] != before[:w*h]:
            raise ValueError(f"{name}: CfL changed Y reconstruction")
    inputs = split_planes(source.read_bytes(), fmt, w, h)
    outputs = split_planes(decoded, fmt, w, h)
    sse = [sum((a - b) ** 2 for a, b in zip(src, rec))
           for src, rec in zip(inputs, outputs)]
    if sse != [stats[f"sse_{p}"] for p in "yuv"[:len(inputs)]]:
        raise ValueError(f"{name}: local SSE mismatch")
    result = {
        "id": name, "format": fmt, "qindex": q, "source_sha256": case["source_sha256"],
        "bytes": obu.stat().st_size, "obu_sha256": sha256_file(obu),
        "decoded_sha256": sha256_file(local), "sse": sse,
        "y_ssim_q1e9": ssim_q1e9(inputs[0], outputs[0], w, h),
        "y_boundary_sse": boundary_diagnostic(inputs[0], outputs[0], w, h, 8)[
            "boundary_gradient_error_squared"],
        "broad_selected": bool(stats["rd_broad_selected"]),
        "deblock_mask": stats["deblock_mask"],
        "partition_selected": bool(stats.get("rd_partition_selected", 0)),
        "horizontal_splits": stats.get("rd_horizontal_splits", 0),
        "vertical_splits": stats.get("rd_vertical_splits", 0),
        "transforms_16x16": stats.get("rd_candidate_transform_16x16", 0),
        "cfl_blocks": stats.get("cfl_blocks", 0),
        "cdef_strength": stats.get("cdef_strength", 0),
        "restoration_units": stats.get("restoration_units", 0),
        "adst_blocks": stats.get("adst_blocks", 0),
        "workspace_bytes": stats["workspace_bytes"], "encode_ns": elapsed,
    }
    print(name, result["bytes"], sse, result["broad_selected"], flush=True)
    return result


def totals(records):
    return {
        "bytes": sum(size for size, _ in records),
        "sse": [sum(planes[i] for _, planes in records if len(planes) > i)
                for i in range(3)],
    }


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--avmdec", required=True, type=Path)
    parser.add_argument("--project-decoder", required=True, type=Path)
    args = parser.parse_args()
    m0 = {(r["pixel_format"], r["qindex"]): r for r in
           json.loads((METRICS / "blockiness-m0.json").read_text())["cases"]
           if r["search"] == "bounded"}
    m1 = {c["id"]: c["searches"]["rd"] for c in
          json.loads((METRICS / "blocky-m1-gate.json").read_text())["cases"]}
    m2 = {r["id"]: r for r in
          json.loads((METRICS / "blocky-m2-gate.json").read_text())["cases"]}
    m3 = {r["id"]: r for r in
          json.loads((METRICS / "blocky-m3-gate.json").read_text())["cases"]}
    previous = {r["id"]: r for r in
                json.loads((METRICS / "blocky-quality-gate.json").read_text())["cases"]}
    baya, _ = baya_weaver_cases()
    prepared, _ = prepared_corpus_cases("smallest", None)
    with tempfile.TemporaryDirectory(dir=BUILD) as tmp:
        jobs = [(c, q, args.avmdec, args.project_decoder, Path(tmp))
                for c in baya + prepared
                for q in (QINDICES if c["subset"] == "baya-weaver" else (100,))]
        with ProcessPoolExecutor(max_workers=8) as pool:
            cases = list(pool.map(measure, jobs))
        wins = []
        perceptual = []
        filtered = []
        partitions = []
        rectangles = []
        cfl = []
        for r in cases:
            name = r["id"]
            incumbent = previous[name]
            if (r["source_sha256"] != incumbent["source_sha256"] or
                    r["workspace_bytes"] > incumbent["workspace_bytes"]):
                raise ValueError(f"{name}: source or workspace changed")
            if r["horizontal_splits"] or r["vertical_splits"]:
                if (r["format"] != "i400" or r["bytes"] > incumbent["bytes"] or
                        r["sse"][0] > incumbent["sse"][0] or
                        (r["bytes"] == incumbent["bytes"] and r["sse"] == incumbent["sse"])):
                    raise ValueError(f"{name}: no strict prediction-tree gain")
                rectangles.append(name)
                r["stream"] = f"astra-p1-gate/{name}.obu"
            else:
                r["stream"] = f"blocky-quality-gate/{name}.obu"
                if (r["obu_sha256"] != incumbent["obu_sha256"] or
                        sha256_file(METRICS / r["stream"]) != r["obu_sha256"]):
                    raise ValueError(f"{name}: previously admitted stream changed")
            prev = m2[name]
            if prev["source_sha256"] != r["source_sha256"]:
                raise ValueError(f"{name}: M2 source mismatch")
            if r["cfl_blocks"]:
                if (r["bytes"] > m3[name]["bytes"] or
                        any(a > b for a, b in zip(r["sse"], m3[name]["sse"])) or
                        r["sse"][1:] == m3[name]["sse"][1:]):
                    raise ValueError(f"{name}: no verified chroma gain")
                cfl.append(name)
            if r["partition_selected"] or r["adst_blocks"]:
                if ((not r["transforms_16x16"] and not r["adst_blocks"])
                        or r["bytes"] > m3[name]["bytes"]
                        or r["sse"][0] > m3[name]["sse"][0]
                        or (r["bytes"] == m3[name]["bytes"] and r["sse"] == m3[name]["sse"])):
                    raise ValueError(f"{name}: no verified mixed-tree gain")
                if r["partition_selected"]:
                    partitions.append(name)
            elif r["deblock_mask"]:
                if (any(a > b for a, b in zip(r["sse"], prev["sse"])) or
                        r["y_boundary_sse"] > prev["y_boundary_sse"]):
                    raise ValueError(f"{name}: filter regression")
                if r["sse"][0] < prev["sse"][0]:
                    filtered.append(name)
            elif name not in rectangles and not r["cfl_blocks"] and r["obu_sha256"] != prev["obu_sha256"]:
                raise ValueError(f"{name}: filter-off stream changed")
            if r["qindex"] == 100:
                ref = m1[name]
                if (r["source_sha256"] != ref["input_sha256"] or
                        r["bytes"] > ref["obu_bytes"] or
                        any(a > b for a, b in zip(r["sse"], ref["reported_sse"]))):
                    raise ValueError(f"{name}: M1 regression")
                if r["broad_selected"] and r["sse"][0] < ref["reported_sse"][0]:
                    wins.append(name)
            if name.startswith("baya-"):
                ref = m0[r["format"], r["qindex"]]
                y = ref["planes"][0]
                edge = next(b for b in y["boundaries"] if b["block"] == 8)
                if (r["broad_selected"] and r["bytes"] <= ref["obu_bytes"]
                        and r["sse"][0] < y["sse"] and
                        (r["y_ssim_q1e9"] > y["ssim_q1e9"] or
                         r["y_boundary_sse"] < edge["boundary_gradient_error_squared"])):
                    perceptual.append(name)
        sweep = [r for r in cases if r["id"].startswith("baya-")]
        baseline = totals([(r["obu_bytes"], r["encoder_reported_sse"]) for r in m0.values()])
        actual = totals([(r["bytes"], r["sse"]) for r in sweep])
        if set(previous) != {r["id"] for r in cases} or not rectangles:
            raise ValueError("Expected the complete pre-Astra corpus and an emitted prediction split")
        if not partitions or not cfl:
            raise ValueError("Expected real-image gains from both mixed transforms and CfL")
        if not any(r["cdef_strength"] and not r["restoration_units"] for r in cases) or \
                not any(r["restoration_units"] for r in cases):
            raise ValueError("Expected CDEF alone and CDEF with restoration")
        filter_cost_delta = sum(
            4096 * (r["sse"][0] - m2[r["id"]]["sse"][0]) +
            (r["bytes"] - m2[r["id"]]["bytes"]) * 8 * qlookup(r["qindex"]) ** 2
            for r in cases if r["deblock_mask"])
        if not filtered or all(r["deblock_mask"] for r in cases) or filter_cost_delta >= 0:
            raise ValueError("Expected off, nonzero and a strict aggregate RD improvement")
        if (not wins or not perceptual or actual["bytes"] > baseline["bytes"]
                or any(a > b for a, b in zip(actual["sse"], baseline["sse"]))):
            raise ValueError(f"M2 gate failed: {wins=} {perceptual=} {baseline=} {actual=}")
        report = {
            "status": "pass", "deterministic_and_three_way_exact": len(cases),
            "m1_full_image_wins": wins, "m0_perceptual_wins": perceptual,
            "m2_filter_wins": filtered,
            "m3_partition_wins": partitions,
            "prediction_split_wins": rectangles,
            "previous_report_sha256": sha256_file(METRICS / "blocky-quality-gate.json"),
            "cfl_wins": cfl,
            "m0_sweep": baseline, "rd_sweep": actual,
            "tools": {p.name: sha256_file(p) for p in
                      (CLI, DRIVER, args.avmdec, args.project_decoder)},
            "cases": cases,
        }
        streams = METRICS / "astra-p1-gate"
        streams.mkdir(exist_ok=True)
        for name in rectangles:
            (streams / (name + ".obu")).write_bytes((Path(tmp) / name / "rd.obu").read_bytes())
        (METRICS / "astra-p1-gate.json").write_text(
            json.dumps(report, indent=2, sort_keys=True) + "\n")
        print("Quality gate PASS", baseline, actual, "prediction split wins:", rectangles)


if __name__ == "__main__":
    main()
