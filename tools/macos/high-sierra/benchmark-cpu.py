#!/usr/bin/env python3
"""Measure existing two-core scheduling knobs; no changes to simulation settings."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import platform
import statistics
import subprocess
import time

# Test each change separately against the port's normal two-core scheduling,
# so we can identify which change is responsible for a regression/improvement.
VARIANTS = {
    "baseline": {},
    "physics1": {"RUSTUDIO_PHYSICS_THREADS": "1"},
    "poses1": {"RUSTUDIO_POSE_THREADS": "1"},
    "outline1": {"RUSTUDIO_OUTLINE_THREADS": "1"},
    "render-inline": {"RUSTUDIO_RENDER_THREAD": "0"},
}


def score(path):
    report = json.loads(path.read_text())
    if report.get("frames", 0) <= 0:
        raise ValueError(f"{path}: no measured frames")
    metrics = {k: report[k] for k in ("avg_fps", "low1_fps", "avg_work_ms", "avg_cpu_ms")}
    metrics["p99_frame_ms"] = report["frame_ms"]["p99"]
    metrics["p99_work_ms"] = report["work_ms"]["p99"]
    return metrics


def sha(path):
    h = hashlib.sha256()
    with path.open("rb") as f:
        for block in iter(lambda: f.read(1024 * 1024), b""):
            h.update(block)
    return h.hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path)
    parser.add_argument("place", type=Path)
    parser.add_argument("output", type=Path, help="new directory, must not already exist")
    parser.add_argument("--trials", type=int, default=3)
    parser.add_argument("--seconds", type=int, default=20)
    parser.add_argument("--fps", type=int, default=30)
    parser.add_argument("--window", default="960x640")
    parser.add_argument("--variant", nargs="+", choices=list(VARIANTS), default=list(VARIANTS))
    parser.add_argument("--mode", nargs="+", choices=["edit", "play"], default=["edit", "play"])
    args = parser.parse_args()
    if args.trials < 1 or args.seconds < 5 or args.fps < 1:
        parser.error("need at least one trial, five seconds per trial and positive fps")
    root, binary, place = args.output.resolve(), args.binary.resolve(), args.place.resolve()
    if not binary.is_file() or not place.is_file():
        parser.error("binary and local trusted place must be regular files")
    root.mkdir(exist_ok=False)
    env = os.environ.copy()
    # Do not silently inherit a competing scheduling experiment.
    for key in ("RUSTUDIO_PHYSICS_THREADS", "RUSTUDIO_POSE_THREADS", "RUSTUDIO_OUTLINE_THREADS",
                "RUSTUDIO_RENDER_THREAD", "RUSTUDIO_SOLVER_SERIAL", "RUSTUDIO_BENCH_TIMELINE",
                "RUSTUDIO_HEADLESS_HZ", "RUSTUDIO_DETERMINISTIC", "WGPU_FORCE_FALLBACK_ADAPTER"):
        env.pop(key, None)
    env.update(RUSTUDIO_PERF_FPS=str(args.fps), RUSTUDIO_CHRISTMAS="0",
               RUSTUDIO_BENCH_WARMUP="3", RUSTUDIO_NO_UPDATE_CHECK="1")
    meta = {"platform": platform.platform(), "architecture": platform.machine(),
            "binary_sha256": sha(binary), "place_sha256": sha(place),
            "trials": args.trials, "window": args.window, "seconds": args.seconds,
            "fps_cap": args.fps, "logical_cpus": os.cpu_count(),
            "variants": {v: VARIANTS[v] for v in args.variant}}
    if platform.system() == "Darwin":
        for key in ("machdep.cpu.brand_string", "machdep.cpu.features", "hw.memsize"):
            result = subprocess.run(["sysctl", "-n", key], capture_output=True, text=True)
            meta[key] = result.stdout.strip() if result.returncode == 0 else None
    (root / "meta.json").write_text(json.dumps(meta, indent=2))
    results = {}
    failed = []
    for trial in range(args.trials):
        # Rotate variant order across trials to lessen warm-cache and heat bias.
        variants = args.variant[trial % len(args.variant):] + args.variant[:trial % len(args.variant)]
        for mode in args.mode:
            for variant in variants:
                run = root / f"{mode}-{variant}-{trial + 1}"
                run.mkdir()
                command = [str(binary), str(place), "--bench", str(run / "report.json"),
                           "--seconds", str(args.seconds), "--window", args.window]
                if mode == "play":
                    command.append("--play")
                try:
                    with (run / "console.log").open("wb") as out:
                        # Keep the window frontmost; the OS throttles hidden windows.
                        subprocess.run(command, env={**env, **VARIANTS[variant]}, stdout=out,
                                       stderr=subprocess.STDOUT, timeout=args.seconds + 180, check=True)
                    metrics = score(run / "report.json")
                except (subprocess.SubprocessError, OSError, ValueError, KeyError) as error:
                    failed.append({"run": run.name, "error": str(error)})
                    print(f"{run.name}: FAILED - see console.log", flush=True)
                else:
                    results.setdefault(f"{mode}/{variant}", []).append(metrics)
                    print(f"{run.name}: {metrics['avg_fps']:.1f} fps, "
                          f"P99 {metrics['p99_frame_ms']:.1f} ms", flush=True)
                time.sleep(2)
    summary = {k: {"successful_trials": len(v), "median_across_trials": {
        field: statistics.median(m[field] for m in v) for field in v[0]}}
        for k, v in results.items()}
    (root / "summary.json").write_text(json.dumps({"results": summary, "failed": failed}, indent=2))
    return bool(failed)


if __name__ == "__main__":
    raise SystemExit(main())
