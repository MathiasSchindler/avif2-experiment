#!/usr/bin/env python3
"""Compare still-image encode time and rate/distortion with two AVM pins."""

import argparse
import bisect
import json
import math
import os
import platform
import re
import shutil
import statistics
import subprocess
import tempfile
import time
from pathlib import Path
from typing import TextIO

from generate_image_references import (
    ENCODINGS_PATH,
    IMAGES_ROOT,
    PREPARED_LOCK_PATH,
    REPOSITORY_ROOT,
    decode_command,
    encode_command,
    expected_size,
    run,
    sha256,
)

DEFAULT_SOURCES = ("baya-weaver", "hong-kong-harbour-night", "pastel-chalks")
QPS = (96, 128, 152, 176)
THREADS = 4
METRICS = {
    "psnr_db": r"\bPSNR .*?average:([0-9.]+|inf)",
    "ssim": r"\bSSIM .*?All:([0-9.]+)",
    "xpsnr_min_db": r"\bXPSNR .*?minimum: ([0-9.]+|inf)",
}


def execute(command: list[str], timeout: int) -> subprocess.CompletedProcess[str]:
    result = subprocess.run(command, capture_output=True, text=True, timeout=timeout)
    if result.returncode:
        raise RuntimeError(f"{' '.join(command)} failed ({result.returncode}):\n{result.stderr}")
    return result


def quality(
    ffmpeg: str, source: Path, decoded: Path, width: int, height: int, *,
    allow_infinite: bool = False,
) -> dict[str, float]:
    raw = ["-f", "rawvideo", "-pixel_format", "yuv420p", "-video_size", f"{width}x{height}"]
    result = execute([
        ffmpeg, "-hide_banner", "-nostats",
        *raw, "-i", str(source), *raw, "-i", str(decoded),
        "-filter_complex_threads", "1",
        "-filter_complex",
        "[0:v]split=3[a][b][c];[1:v]split=3[d][e][f];"
        "[a][d]psnr[p];[b][e]ssim[s];[c][f]xpsnr[x]",
        "-map", "[p]", "-map", "[s]", "-map", "[x]", "-f", "null", "-",
    ], 30)
    metrics = {}
    for key, pattern in METRICS.items():
        match = re.search(pattern, result.stderr)
        if match is None:
            raise RuntimeError(f"missing {key} in FFmpeg output:\n{result.stderr}")
        value = float(match[1])
        if not allow_infinite and not math.isfinite(value):
            raise ValueError(f"{decoded}: rate comparison requires finite quality values")
        metrics[key] = value
    return metrics


def matched_rate_change(
    old: list[tuple[float, int]], new: list[tuple[float, int]]
) -> float:
    """Return percent rate change averaged in log space at equal quality."""
    old, new = sorted(old), sorted(new)
    for points in (old, new):
        if len(points) < 2 or any(
            q0 >= q1 or size0 >= size1
            for (q0, size0), (q1, size1) in zip(points, points[1:])
        ):
            raise ValueError(f"rate/distortion points are not strictly monotonic: {points}")
    low, high = max(old[0][0], new[0][0]), min(old[-1][0], new[-1][0])
    if low >= high:
        raise ValueError("rate/distortion curves have no shared quality interval")

    def log_rate_at(points: list[tuple[float, int]], quality_point: float) -> float:
        index = max(0, bisect.bisect_left(points, (quality_point, 0)) - 1)
        q0, size0 = points[index]
        q1, size1 = points[index + 1]
        fraction = (quality_point - q0) / (q1 - q0)
        return math.log(size0) + fraction * (math.log(size1) - math.log(size0))

    knots = sorted({low, high} | {q for q, _ in old + new if low < q < high})
    differences = [log_rate_at(new, q) - log_rate_at(old, q) for q in knots]
    area = sum(
        (b - a) * (d0 + d1) / 2
        for a, b, d0, d1 in zip(knots, knots[1:], differences, differences[1:])
    )
    return 100 * math.expm1(area / (high - low))


def checkpoint(output: TextIO, report: dict) -> None:
    output.seek(0)
    json.dump(report, output, indent=2, allow_nan=False)
    output.write("\n")
    output.truncate()
    output.flush()


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source", action="append", help="le896 source ID (repeatable)")
    parser.add_argument("--output", type=Path, required=True, help="JSON report path")
    parser.add_argument("--resume", action="store_true", help="continue an incomplete report")
    parser.add_argument("--encode-timeout", type=int, default=240, help="timeout per encode, in seconds")
    args = parser.parse_args()
    if args.encode_timeout < 1:
        parser.error("--encode-timeout must be positive")
    sources = tuple(dict.fromkeys(args.source or DEFAULT_SOURCES))
    ffmpeg = shutil.which("ffmpeg")
    if ffmpeg is None:
        parser.error("FFmpeg with psnr, ssim and xpsnr filters is required")
    root = REPOSITORY_ROOT
    old_recipe = json.loads(ENCODINGS_PATH.read_text())
    current_recipe = json.loads(ENCODINGS_PATH.with_name("encodings-current.json").read_text())
    profiles = {
        "limited": old_recipe["suites"][0]["encoder"],
        "default-tools": current_recipe["suites"][0]["encoder"],
    }
    encoders = {}
    tools = {}
    for label, recipe in (("old", old_recipe), ("new", current_recipe)):
        install = recipe.get("avm_install", "avm")
        source = root / "vendor" / install
        build = root / "build" / "reference" / install
        revision = recipe["avm_revision"]
        if run(["git", "-C", str(source), "rev-parse", "HEAD"]).strip() != revision:
            raise ValueError(f"unexpected AVM revision: {source}")
        if run(["git", "-C", str(source), "status", "--short"]).strip():
            raise ValueError(f"AVM checkout is dirty: {source}")
        if label == "new" and (build / "oracle-revision.txt").read_text().strip() != revision:
            raise ValueError(f"AVM build is stale: {build}")
        encoders[label] = build / "avmenc"
        tools[label] = {"revision": revision, "encoder_sha256": sha256(encoders[label])}
    decoder = encoders["new"].with_name("avmdec")
    prepared = {
        p["source_id"]: p for p in json.loads(PREPARED_LOCK_PATH.read_text())["preparations"]
        if p["preparation_id"] == "le896"
    }
    if missing := set(sources) - prepared.keys():
        parser.error(f"unknown le896 sources: {', '.join(sorted(missing))}")
    metadata = {
        "avm": tools, "oracle_decoder_sha256": sha256(decoder),
        "ffmpeg": run([ffmpeg, "-version"]).splitlines()[0],
        "host": platform.platform(),
        "cpu_affinity": sorted(os.sched_getaffinity(0)) if hasattr(os, "sched_getaffinity") else None,
        "profiles": {key: config["profile_arguments"] for key, config in profiles.items()},
        "cpu_used": 9, "encoder_threads": THREADS, "row_mt": False,
        "qps": list(QPS),
    }
    report = {**metadata, "samples": [], "comparisons": [], "complete": False}
    existing = {}
    if args.resume:
        previous = json.loads(args.output.read_text(encoding="utf-8"))
        if previous["complete"]:
            parser.error("the report is already complete")
        if any(previous[key] != value for key, value in metadata.items()):
            parser.error("the report was produced with different benchmark settings or binaries")
        for sample in previous["samples"]:
            key = (sample["source"], sample["profile"], sample["qp"], sample["version"])
            if sample["source"] not in sources or key in existing:
                parser.error(f"unexpected or duplicate sample in the report: {key}")
            existing[key] = sample
        report["samples"] = previous["samples"]
    mode = "r+" if args.resume else "x"
    with args.output.open(mode, encoding="utf-8") as output, tempfile.TemporaryDirectory() as work:
        checkpoint(output, report)
        for source_id in sources:
            preparation = prepared[source_id]
            width, height = preparation["dimensions"]
            prepared_input = preparation["outputs"]["yuv420p8"]
            source = (IMAGES_ROOT / preparation["manifest"]).with_name(prepared_input["filename"])
            if sha256(source) != prepared_input["sha256"]:
                raise ValueError(f"prepared input hash mismatch: {source}")
            for profile, config in profiles.items():
                suite = {"encoder": {**config, "row_mt": False, "test_decode": "off"}}
                samples = {"old": [], "new": []}
                for index, qp in enumerate(QPS):
                    for label in (("old", "new") if index % 2 == 0 else ("new", "old")):
                        key = (source_id, profile, qp, label)
                        if key in existing:
                            sample = existing[key]
                            if sample["source_sha256"] != prepared_input["sha256"]:
                                raise ValueError(f"{source_id}: prepared input changed since the previous run")
                            samples[label].append(sample)
                            continue
                        obu = Path(work) / "encoded.obu"
                        decoded = Path(work) / "decoded.i420"
                        command = encode_command(
                            encoders[label], suite, source, obu, "i420", width, height, qp, THREADS
                        )
                        start = time.perf_counter()
                        execute(command, args.encode_timeout)
                        seconds = time.perf_counter() - start
                        execute(decode_command(decoder, obu, decoded), 30)
                        if decoded.stat().st_size != expected_size("i420", width, height):
                            raise ValueError(f"{source_id}: unexpected decoded byte size")
                        sample = {
                            "version": label, "source": source_id, "source_sha256": prepared_input["sha256"],
                            "profile": profile, "qp": qp, "seconds": seconds, "bytes": obu.stat().st_size,
                            "obu_sha256": sha256(obu), "decoded_sha256": sha256(decoded),
                            **quality(ffmpeg, source, decoded, width, height),
                        }
                        samples[label].append(sample)
                        report["samples"].append(sample)
                        checkpoint(output, report)
                        print(f"{source_id} {profile} QP {qp} {label}: {seconds:.2f} s", flush=True)
                        obu.unlink()
                        decoded.unlink()
                comparison = {
                    "source": source_id, "profile": profile,
                    "median_speedup": statistics.median(
                        a["seconds"] / b["seconds"] for a, b in zip(samples["old"], samples["new"])
                    ),
                }
                for metric in ("psnr_db", "ssim", "xpsnr_min_db"):
                    comparison[f"matched_rate_change_percent_{metric}"] = matched_rate_change(
                        [(sample[metric], sample["bytes"]) for sample in samples["old"]],
                        [(sample[metric], sample["bytes"]) for sample in samples["new"]],
                    )
                report["comparisons"].append(comparison)
                checkpoint(output, report)
        report["complete"] = True
        checkpoint(output, report)


if __name__ == "__main__":
    main()
