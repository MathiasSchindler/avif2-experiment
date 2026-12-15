#!/usr/bin/env python3
"""Select and verify a fixed-qindex portfolio under the locked M3 byte total."""

import argparse
import json
import subprocess
import tempfile
import time
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path

from ac8x8_hardbudget_model import pareto
from blocky_m4_partition_gate import decode_exact, tokens
from encoder_quality_baseline import (
    DEFAULT_ENCODER, ENCODER_ROOT, QINDICES, all_cases, psnr, sha256_file, split_planes,
)


BASELINE = ENCODER_ROOT / "metrics/encoder-quality-baseline.json"
DRIVER = ENCODER_ROOT / "build/ac8x8-color-gate-driver"
TEXTURES = {"checkerboard-4", "horizontal-lines-2", "vertical-lines-2"}


def select(frontiers, budget):
    """Multiple-choice knapsack. Reserve the cheapest remaining stream per input."""
    remaining = sum(min(c["bytes"] for c in choices) for choices in frontiers)
    states = [{"bytes": 0, "sse": 0, "choices": []}]
    for choices in frontiers:
        remaining -= min(c["bytes"] for c in choices)
        states = pareto([
            {"bytes": state["bytes"] + c["bytes"],
             "sse": state["sse"] + c["sse"],
             "choices": state["choices"] + [c]}
            for state in states for c in choices
            if state["bytes"] + c["bytes"] + remaining <= budget
        ])
        if not states:
            raise ValueError("No complete selection fits the M3 byte budget")
    return states[-1]["choices"]


def measure(job):
    case, anchor, work = job
    name, q = anchor["id"], anchor["qindex"]
    source, w, h = case["path"], case["width"], case["height"]
    if (sha256_file(source) != anchor["input_sha256"] or
            (w, h, case["pixel_format"]) != (anchor["width"], anchor["height"], anchor["pixel_format"])):
        raise ValueError(f"{name}: input differs from the locked corpus")
    directory = work / name
    directory.mkdir()
    candidates = []
    for search in ("off", "intra", "rd"):
        obu = directory / f"{search}.obu"
        start = time.monotonic_ns()
        run = subprocess.run(
            [DEFAULT_ENCODER, source, "--width", str(w), "--height", str(h),
             "--qindex", str(q), "--search", search, "-o", obu],
            check=True, timeout=240, capture_output=True, text=True)
        elapsed = time.monotonic_ns() - start
        stats = tokens(run.stderr)
        if stats["qindex"] != q or stats["bytes"] != obu.stat().st_size:
            raise ValueError(f"{name}: wrong qindex or byte count")
        errors = [stats["sse_" + p["plane"]] for p in anchor["planes"]]
        candidates.append({"search": search, "bytes": stats["bytes"], "planes": errors,
                           "sse": sum(errors), "obu_sha256": sha256_file(obu),
                           "workspace": stats["workspace_bytes"], "encode_ns": elapsed})
    return candidates


def eligible(candidates, anchor):
    ceiling = [p["sse"] for p in anchor["planes"]]
    return pareto([c for c in candidates
                   if all(a <= b for a, b in zip(c["planes"], ceiling, strict=True))])


def verify(job):
    (case, anchor, work), choice, avm, project = job
    name, q = anchor["id"], anchor["qindex"]
    source, w, h, fmt = case["path"], case["width"], case["height"], case["pixel_format"]
    directory = work / name
    obu = directory / (choice["search"] + ".obu")
    local, repeat = directory / "local.raw", directory / "core.obu"
    core = subprocess.run(
        [DRIVER, source, str(w), str(h), str(q), repeat, local, fmt, choice["search"]],
        check=True, timeout=240, capture_output=True, text=True)
    decoded = decode_exact(obu, fmt, avm, project, directory)
    if repeat.read_bytes() != obu.read_bytes() or decoded != local.read_bytes():
        raise ValueError(f"{name}: CLI/core bytes or three-way pixels differ")
    src = split_planes(source.read_bytes(), fmt, w, h)
    rec = split_planes(decoded, fmt, w, h)
    errors = [sum((x - y) ** 2 for x, y in zip(a, b, strict=True))
              for a, b in zip(src, rec, strict=True)]
    if errors != choice["planes"]:
        raise ValueError(f"{name}: reported and decoded distortion differ")
    return {"id": name, "input_sha256": anchor["input_sha256"], "qindex": q,
            "format": fmt, "m3_bytes": anchor["obu_bytes"],
            "m3_sse": [p["sse"] for p in anchor["planes"]],
            "texture": anchor["pattern"] in TEXTURES,
            "ac_blocks": int(core.stdout), "decoded_sha256": sha256_file(local), **choice}


def summarize(cases, anchors):
    textures = [c for c in cases if c["texture"]]
    wins = sum(c["ac_blocks"] > 0 and c["planes"][0] < c["m3_sse"][0] for c in textures)
    before = sum(c["m3_sse"][0] for c in textures)
    after = sum(c["planes"][0] for c in textures)
    budget = sum(c["m3_bytes"] for c in cases)
    size = sum(c["bytes"] for c in cases)
    if (len(cases) != 90 or len(textures) != 27 or wins < 9 or
            after * 100 > before * 92 or size > budget):
        raise ValueError(f"M4 failed: {size}/{budget} bytes, {wins} AC wins, Y SSE {before} -> {after}")
    planes = {}
    for i, plane in enumerate("yuv"):
        samples = sum(c["planes"][i]["samples"] for c in anchors if len(c["planes"]) > i)
        old = sum(c["m3_sse"][i] for c in cases if len(c["m3_sse"]) > i)
        new = sum(c["planes"][i] for c in cases if len(c["planes"]) > i)
        if new > old:
            raise ValueError(f"M4: aggregate {plane} regression")
        planes[plane] = {"samples": samples, "m3_sse": old, "sse": new,
                         "m3_psnr_db": psnr(old, samples), "psnr_db": psnr(new, samples)}
    return {"m3_bytes": budget, "bytes": size, "planes": planes, "texture_ac_wins": wins,
            "texture_m3_sse_y": before, "texture_sse_y": after,
            "larger_streams": sum(c["bytes"] > c["m3_bytes"] for c in cases)}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--avmdec", required=True, type=Path)
    parser.add_argument("--project-decoder", required=True, type=Path)
    parser.add_argument("--output", type=Path, default=ENCODER_ROOT / "metrics/m4-quality-gate.json")
    args = parser.parse_args()
    locked = json.loads(BASELINE.read_text())
    anchors = locked["cases"]
    budget = locked["summary"]["total_obu_bytes"]
    with tempfile.TemporaryDirectory(dir=ENCODER_ROOT / "build") as tmp:
        work = Path(tmp)
        sources = {f"{case['id']}-q{q}": case for case in all_cases(work) for q in QINDICES}
        if set(sources) != {c["id"] for c in anchors} or len(anchors) != len(sources):
            raise ValueError("M4: case inventory changed")
        jobs = [(sources[c["id"]], c, work) for c in anchors]
        with ProcessPoolExecutor(max_workers=8) as pool:
            candidates = list(pool.map(measure, jobs))
            frontiers = [eligible(group, anchor) for group, anchor in zip(candidates, anchors)]
            if not all(frontiers):
                raise ValueError("M4: input without a non-regressing candidate")
            choices = select(frontiers, budget)
            cases = list(pool.map(verify, [(job, choice, args.avmdec, args.project_decoder)
                                           for job, choice in zip(jobs, choices, strict=True)]))
    summary = summarize(cases, anchors)
    report = {"status": "pass", "baseline_sha256": sha256_file(BASELINE),
              "budget": "aggregate complete OBU bytes; same input, format and qindex",
              "objective": "minimum pooled SSE, no individual plane regression",
              "searches": ["off", "intra", "rd"], "deterministic_and_three_way_exact": len(cases),
              "tools": {p.name: sha256_file(p) for p in
                        (DEFAULT_ENCODER, DRIVER, args.avmdec, args.project_decoder)},
              "summary": summary, "cases": cases}
    args.output.write_text(json.dumps(report, indent=2, sort_keys=True) + "\n")
    print("M4 PASS", summary)


if __name__ == "__main__":
    main()
