#!/usr/bin/env python3
"""Check upper partition competition against the locked 32x32 search."""

import argparse
import json
import subprocess
import tempfile
import time
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path

from blockiness_m0 import (
    ENCODER, QINDICES, boundary_diagnostic, sha256_bytes, sha256_file, split_planes, ssim_q1e9,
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
    if (stats.get("cfl_blocks") and not stats["tree_angular"] and
            not stats["tree_uv_directional"] and not stats["tree_uv_paeth"]):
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
        "tree": {k.removeprefix("tree_"): v for k, v in stats.items() if k.startswith("tree_")},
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
    previous_path = METRICS / "astra-p1-tree32-gate.json"
    previous = {r["id"]: r for r in json.loads(previous_path.read_text())["cases"]}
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
        recursive = []
        angular = []
        joint = []
        split64 = []
        cfl = []
        for r in cases:
            name = r["id"]
            incumbent = previous[name]
            if (r["source_sha256"] != incumbent["source_sha256"] or
                    r["workspace_bytes"] > incumbent["workspace_bytes"]):
                raise ValueError(f"{name}: source or workspace changed")
            tree = r["tree"]
            if tree["angular"]:
                angular.append(name)
            lines = sum(tree[f"mrl{i}"] for i in (1, 2, 3))
            uv = tree["uv_directional"] + tree["uv_paeth"]
            if tree["blended"] or uv or (tree["angular"] and tree["selected"]):
                joint.append(name)
            types = (tree["tx_hybrid"] + tree["tx_flip"] + r["adst_blocks"] +
                     tree["tx_vert"] + tree["tx_horiz"])
            if (tree["tx_rect"] > types or tree["tx_ac16"] > r["transforms_16x16"] or
                    tree["tx_wide16"] > tree["tx_ac16"]):
                raise ValueError(f"{name}: inconsistent transform geometry counts")
            if (max(lines, tree["outward"]) > tree["angular"] or
                    tree["blended"] > lines or (uv and r["format"] == "i400")):
                raise ValueError(f"{name}: inconsistent emitted directional counts")
            edits = tree["trellis_blocks"]
            if (max(tree["trellis_joint"], tree["trellis_eob"]) > edits or
                    edits > tree["trellis_trials"] or
                    (tree["trellis_uv"] and (not edits or r["format"] == "i400"))):
                raise ValueError(f"{name}: inconsistent trellis counts")
            if (tree["trials32"] != tree["parents32"] * 4 or
                    max(tree["changed32"], tree["three32"]) > tree["parents32"]):
                raise ValueError(f"{name}: inconsistent 32x32 search counts")
            roots, halves = tree["roots64"], tree["halves64"]
            if (roots + halves > 4 or tree["trials64"] != 18 * roots + 3 * halves or
                    tree["changed64"] > roots + halves or tree["vertical64"] > roots):
                raise ValueError(f"{name}: inconsistent upper-tree counts")
            if r["obu_sha256"] != incumbent["obu_sha256"]:
                if not tree["selected"] or not (tree["changed64"] or tree["changed32"]):
                    raise ValueError(f"{name}: changed without an emitted partition decision")
                if (r["bytes"] > incumbent["bytes"] or
                        any(a > b for a, b in zip(r["sse"], incumbent["sse"], strict=True)) or
                        (r["bytes"] == incumbent["bytes"] and r["sse"] == incumbent["sse"])):
                    raise ValueError(f"{name}: no strict gain against the previous search")
                split64.append(name)
                r["stream"] = f"astra-p1-tree64-gate/{name}.obu"
            else:
                if (tree["changed64"] or tree["vertical64"] or
                        tree["changed32"] != incumbent["tree"]["changed32"] or
                        tree["three32"] != incumbent["tree"]["three32"] or
                        edits != incumbent["tree"]["trellis_blocks"] or
                        r["decoded_sha256"] != incumbent["decoded_sha256"]):
                    raise ValueError(f"{name}: inconsistent retained 32x32 incumbent")
                r["stream"] = incumbent["stream"]
                if sha256_file(METRICS / r["stream"]) != r["obu_sha256"]:
                    raise ValueError(f"{name}: retained stream hash mismatch")
            if tree["selected"]:
                recursive.append(name)
            if r["horizontal_splits"] or r["vertical_splits"]:
                rectangles.append(name)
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
            elif (name not in rectangles and name not in recursive and name not in angular
                  and not edits and not r["cfl_blocks"]
                  and r["obu_sha256"] != prev["obu_sha256"]):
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
        if set(previous) != {r["id"] for r in cases} or not rectangles or not any(
                r["tree"]["selected"] and r["tree"]["split8"] for r in cases):
            raise ValueError("Expected complete Astra corpus and an emitted depth-two gain")
        if not cfl or not all(any(r["tree"][tool] for r in cases)
                              for tool in ("outward", "mrl1", "mrl2", "mrl3", "blended")):
            raise ValueError("Expected CfL, outward angles, all three extra lines and blending")
        # A strictly better tree can replace a tool's only photographic witness.
        # Revalidate the displaced OBU rather than attributing its tools to the new tree.
        superseded = {}
        for tool in ("tx_hybrid", "tx_flip", "tx_rect", "tx_mixed", "tx_wide16"):
            if any(r["tree"][tool] for r in cases):
                continue
            name = next((n for n in split64 if previous[n]["tree"][tool]), None)
            if not name:
                raise ValueError(f"Missing transform evidence for {tool}")
            if name not in superseded:
                prior = previous[name]
                path = METRICS / prior["stream"]
                pixels = decode_exact(path, prior["format"], args.avmdec, args.project_decoder,
                                      Path(tmp) / name)
                if (sha256_file(path) != prior["obu_sha256"] or
                        sha256_bytes(pixels) != prior["decoded_sha256"]):
                    raise ValueError(f"{name}: displaced transform witness mismatch")
                superseded[name] = []
            superseded[name].append(tool)
        if not any(r["tree"]["changed64"] for r in cases) or not any(
                r["tree"]["trials64"] and r["id"] not in split64 for r in cases):
            raise ValueError("Expected both an admitted and a retained upper-tree comparison")
        for fmt in ("i420", "i444"):
            if not any(r["format"] == fmt and r["tree"]["roots64"] and
                       r["tree"]["parents32"] for r in cases):
                raise ValueError(f"{fmt}: missing large color tree trials")
            if not any(r["format"] == fmt and
                       r["tree"]["trellis_joint"] and r["tree"]["trellis_eob"] and
                       r["tree"]["trellis_uv"] for r in cases):
                raise ValueError(f"{fmt}: expected joint edits, EOB changes and UV refinement")
        if not any(r["tree"]["trellis_trials"] and not r["tree"]["trellis_blocks"]
                   for r in cases):
            raise ValueError("Expected a rejected trellis trial with exact fallback")
        for fmt in ("i400", "i420", "i444"):
            if not any(r["format"] == fmt and r["id"] in joint and r["tree"]["blended"]
                       and r["tree"]["selected"] and (fmt == "i400" or
                       (r["tree"]["uv_directional"] and r["tree"]["uv_paeth"]))
                       for r in cases):
                raise ValueError(f"{fmt}: missing real-image joint prediction win")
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
            "recursive_wins": recursive,
            "angular_wins": angular,
            "joint_wins": joint,
            "split64_wins": split64,
            "superseded_transform_witnesses": superseded,
            "previous_report_sha256": sha256_file(previous_path),
            "before": totals([(r["bytes"], r["sse"]) for r in previous.values()]),
            "after": totals([(r["bytes"], r["sse"]) for r in cases]),
            "before_encode_ns": sum(r["encode_ns"] for r in previous.values()),
            "after_encode_ns": sum(r["encode_ns"] for r in cases),
            "cfl_wins": cfl,
            "m0_sweep": baseline, "rd_sweep": actual,
            "tools": {p.name: sha256_file(p) for p in
                      (CLI, DRIVER, args.avmdec, args.project_decoder)},
            "cases": cases,
        }
        streams = METRICS / "astra-p1-tree64-gate"
        streams.mkdir(exist_ok=True)
        for name in split64:
            (streams / (name + ".obu")).write_bytes((Path(tmp) / name / "rd.obu").read_bytes())
        (METRICS / "astra-p1-tree64-gate.json").write_text(
            json.dumps(report, indent=2, sort_keys=True) + "\n")
        print("Quality gate PASS", report["before"], report["after"],
              "upper trees:", split64)


if __name__ == "__main__":
    main()
