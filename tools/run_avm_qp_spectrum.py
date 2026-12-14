#!/usr/bin/env python3
"""Encode and measure every 8-bit AV2 I420 QP for Scarlet Flycatcher le896."""

import argparse
import csv
import json
import math
import shutil
import subprocess
import tempfile
import time
from concurrent.futures import ThreadPoolExecutor, as_completed
from pathlib import Path

from compare_avm_encoders import execute, quality
from generate_image_references import (
    ENCODINGS_PATH,
    IMAGES_ROOT,
    PREPARED_LOCK_PATH,
    REPOSITORY_ROOT,
    decode_command,
    encode_command,
    run,
    sha256,
    verify_tools,
)

CHECKPOINT_QPS = (64, 96, 128, 152, 176, 208)
PROFILES = {
    "default": {"cpu_used": 9, "profile_arguments": []},
    "cpu4": {"cpu_used": 4, "profile_arguments": ["--enable-qm=0"]},
    "cpu4-qm": {"cpu_used": 4, "profile_arguments": ["--enable-qm=1"]},
}
DESTINATION = REPOSITORY_ROOT / "experimental" / "spectrum" / "flycatcher"


def stem(profile: str, qp: int) -> str:
    return f"qp{qp:03d}" if profile == "default" else f"{profile}-qp{qp:03d}"


def preview(ffmpeg: str, source: Path, output: Path, width: int, height: int) -> None:
    execute([
        ffmpeg, "-v", "error", "-f", "rawvideo", "-pixel_format", "yuv420p",
        "-video_size", f"{width}x{height}", "-i", str(source), "-frames:v", "1",
        "-filter_threads", "1",
        "-vf", "scale=in_range=full:in_color_matrix=bt709:out_range=full:"
        "flags=accurate_rnd+full_chroma_int,format=rgb24",
        "-threads", "1", "-y", str(output),
    ], 30)


def encode_case(
    profile: str, qp: int, encoder: Path, decoder: Path, ffmpeg: str, source: Path,
    width: int, height: int, output: Path,
) -> dict[str, object]:
    name = stem(profile, qp)
    suite = {"encoder": {**PROFILES[profile], "row_mt": False, "test_decode": "fatal"}}
    with tempfile.TemporaryDirectory(prefix=f".{name}-", dir=output) as directory:
        work = Path(directory)
        obu, decoded, png = work / f"{name}.obu", work / "decoded.i420", work / f"{name}.png"
        command = encode_command(encoder, suite, source, obu, "i420", width, height, qp, 1)
        start = time.perf_counter()
        execute(command, 900)
        elapsed = time.perf_counter() - start
        execute(decode_command(decoder, obu, decoded), 30)
        if decoded.stat().st_size != width * height * 3 // 2:
            raise RuntimeError(f"{name}: unexpected I420 output size")
        metrics = quality(ffmpeg, source, decoded, width, height, allow_infinite=True)
        preview(ffmpeg, decoded, png, width, height)
        size = obu.stat().st_size
        preview_path = Path("previews") / png.name
        row = {
            "profile": profile,
            "qp": qp,
            "obu": obu.name,
            "preview": preview_path.as_posix(),
            "bytes": size,
            "bits_per_pixel": 8 * size / (width * height),
            "seconds": elapsed,
            **{key: "inf" if math.isinf(value) else value for key, value in metrics.items()},
            "obu_sha256": sha256(obu),
            "decoded_sha256": sha256(decoded),
        }
        obu.replace(output / obu.name)
        png.replace(output / preview_path)
        return row


def checkpoint(output: Path, report: dict) -> None:
    scratch = output / ".spectrum.json.tmp"
    scratch.write_text(json.dumps(report, indent=2, allow_nan=False) + "\n", encoding="utf-8")
    scratch.replace(output / "spectrum.json")


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--jobs", type=int, default=12)
    parser.add_argument("--output", type=Path, default=DESTINATION)
    parser.add_argument("--resume", action="store_true")
    args = parser.parse_args()
    if args.jobs < 1:
        parser.error("--jobs must be positive")
    ffmpeg = shutil.which("ffmpeg")
    if ffmpeg is None:
        parser.error("FFmpeg with psnr, ssim and xpsnr filters is required")
    recipe = json.loads(ENCODINGS_PATH.with_name("encodings-current.json").read_text())
    encoder, decoder, tools = verify_tools(recipe["avm_revision"], recipe["avm_install"], None, None)
    prepared = next(
        p for p in json.loads(PREPARED_LOCK_PATH.read_text())["preparations"]
        if p["source_id"] == "scarlet-flycatcher" and p["preparation_id"] == "le896"
    )
    width, height = prepared["dimensions"]
    folder = (IMAGES_ROOT / prepared["manifest"]).parent
    inputs = []
    for key in ("master", "yuv420p8"):
        record = prepared["outputs"][key]
        asset = folder / record["filename"]
        if sha256(asset) != record["sha256"]:
            raise ValueError(f"prepared input differs from its lock: {asset}")
        inputs.append({"path": str(asset.relative_to(REPOSITORY_ROOT)), "sha256": record["sha256"]})
    source = REPOSITORY_ROOT / inputs[1]["path"]
    early_qps = (0, 255, 1, *CHECKPOINT_QPS)
    cases = (
        [("default", qp) for qp in early_qps]
        + [(profile, qp) for qp in CHECKPOINT_QPS for profile in PROFILES if profile != "default"]
        + [("default", qp) for qp in range(256) if qp not in early_qps]
    )
    metadata = {
        "avm": tools, "inputs": inputs, "dimensions": [width, height], "format": "i420",
        "ffmpeg": run([ffmpeg, "-version"]).splitlines()[0],
        "profiles": PROFILES, "row_mt": False, "encoder_threads": 1,
        "comparison_qps": list(CHECKPOINT_QPS), "total": len(cases),
    }
    output = args.output.resolve()
    report = {**metadata, "complete": False, "completed": 0, "rows": [], "errors": []}
    seen = set()
    if args.resume:
        previous = json.loads((output / "spectrum.json").read_text(encoding="utf-8"))
        if any(previous[key] != value for key, value in metadata.items()):
            parser.error("the report was produced with different inputs, tools, or settings")
        for row in previous["rows"]:
            case = (row["profile"], row["qp"])
            if case not in cases or case in seen:
                raise ValueError(f"unexpected or duplicate case in the report: {case}")
            if sha256(output / row["obu"]) != row["obu_sha256"] or not (output / row["preview"]).is_file():
                raise ValueError(f"missing or modified spectrum output: {stem(*case)}")
            seen.add(case)
        report["rows"] = previous["rows"]
        report["completed"] = len(seen)
    else:
        output.mkdir(parents=True, exist_ok=False)
        (output / "previews").mkdir()
    preview(ffmpeg, source, output / "previews" / "reference-i420.png", width, height)
    checkpoint(output, report)
    print(f"{len(seen)}/{len(cases)} complete; {args.jobs} parallel workers; {output}", flush=True)
    with ThreadPoolExecutor(max_workers=args.jobs) as pool:
        pending = {
            pool.submit(encode_case, profile, qp, encoder, decoder, ffmpeg, source, width, height, output):
                (profile, qp)
            for profile, qp in cases if (profile, qp) not in seen
        }
        for future in as_completed(pending):
            try:
                row = future.result()
            except (RuntimeError, subprocess.TimeoutExpired) as error:
                name = stem(*pending[future])
                report["errors"].append({"case": name, "message": str(error)})
                checkpoint(output, report)
                print(f"{name}: {error}", flush=True)
                continue
            report["rows"].append(row)
            report["completed"] += 1
            checkpoint(output, report)
            print(
                f"[{report['completed']:03d}/{len(cases)}] "
                f"{row['obu']}: {row['bytes']} B, XPSNR {row['xpsnr_min_db']} dB",
                flush=True,
            )
    report["rows"].sort(key=lambda row: (list(PROFILES).index(row["profile"]), row["qp"]))
    if report["rows"]:
        with (output / "spectrum.csv").open("w", newline="", encoding="utf-8") as file:
            writer = csv.DictWriter(file, fieldnames=list(report["rows"][0]))
            writer.writeheader()
            writer.writerows(report["rows"])
    report["complete"] = report["completed"] == len(cases)
    if report["complete"]:
        (output / "spectrum-data.js").write_text(
            "window.spectrumRows = " + json.dumps(report["rows"], allow_nan=False) + ";\n",
            encoding="utf-8",
        )
    checkpoint(output, report)
    if not report["complete"]:
        raise SystemExit(f"spectrum incomplete; see {output / 'spectrum.json'} and rerun with --resume")


if __name__ == "__main__":
    main()
