#!/usr/bin/env python3
"""Benchmark ZVX against FFV1 (and optionally lossless x264) on
deterministic synthetic clips.

    python3 run_bench.py [--smoke] [--zvxenc PATH] [--zvxdec PATH]
                         [--ffmpeg PATH] [--results PATH]

Full mode: for each clip (ball 320x240x60, pan 1280x720x30,
noise 320x240x30) encode + decode with ZVX and FFV1, median of 3
runs each, verify every decode is bit-exact (sha256 vs source),
and write bench/results.json plus repo-root BENCHMARKS.md.

--smoke mode: one tiny 64x48x6 ball clip, one quick encode +
FFV1 comparison each, verify bit-exact; exits non-zero on any
failure. This is what ctest runs.

x264 lossless is attempted as a third column but included ONLY if
its decode verifies bit-exact; otherwise it is dropped silently.
"""

import argparse
import hashlib
import json
import statistics
import subprocess
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
REPO = HERE.parent
sys.path.insert(0, str(HERE))
import gen_clip  # noqa: E402  (local helper, stdlib-only)

CLIPS = {
    "ball": (320, 240, 60),
    "pan": (1280, 720, 30),
    "noise": (320, 240, 30),
}
FPS = 30
RUNS = 3


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def timed(cmd):
    """Run cmd once; return (seconds, returncode, stderr)."""
    t0 = time.perf_counter()
    p = subprocess.run(cmd, capture_output=True, text=True)
    return time.perf_counter() - t0, p.returncode, p.stderr.strip()


def run_codec(name, workdir, raw, w, h, frames, zvxenc, zvxdec, ffmpeg):
    """Encode + decode one clip with one codec; return result dict or None.

    Returns None when the codec fails or its decode is not bit-exact.
    """
    src_hash = sha256(raw)
    raw_size = raw.stat().st_size
    enc = {"times": [], "size": None}
    dec = {"times": [], "bit_exact": False}

    if name == "zvx":
        out_enc = workdir / "out.zvx"
        out_dec = workdir / "out.raw"
        enc_cmd = [str(zvxenc), "-w", str(w), "-h", str(h), "-r", str(FPS),
                   "-o", str(out_enc), str(raw)]
        dec_cmd = [str(zvxdec), "-o", str(out_dec), str(out_enc)]
    elif name == "ffv1":
        out_enc = workdir / "out.mkv"
        out_dec = workdir / "out.raw"
        enc_cmd = [str(ffmpeg), "-v", "error", "-y",
                   "-f", "rawvideo", "-pix_fmt", "rgb24",
                   "-s", f"{w}x{h}", "-r", str(FPS), "-i", str(raw),
                   "-vf", "format=gbrp", "-c:v", "ffv1",
                   "-level", "3", "-slices", "4", str(out_enc)]
        dec_cmd = [str(ffmpeg), "-v", "error", "-y", "-i", str(out_enc),
                   "-f", "rawvideo", "-pix_fmt", "rgb24", str(out_dec)]
    elif name == "x264":
        out_enc = workdir / "out.mkv"
        out_dec = workdir / "out.raw"
        enc_cmd = [str(ffmpeg), "-v", "error", "-y",
                   "-f", "rawvideo", "-pix_fmt", "rgb24",
                   "-s", f"{w}x{h}", "-r", str(FPS), "-i", str(raw),
                   "-vf", "format=gbrp", "-c:v", "libx264",
                   "-qp", "0", "-preset", "medium", str(out_enc)]
        dec_cmd = [str(ffmpeg), "-v", "error", "-y", "-i", str(out_enc),
                   "-f", "rawvideo", "-pix_fmt", "rgb24", str(out_dec)]
    else:
        raise ValueError(name)

    for _ in range(RUNS):
        secs, rc, err = timed(enc_cmd)
        if rc != 0:
            print(f"  {name}: encode failed (rc={rc}): {err[:300]}",
                  file=sys.stderr)
            return None
        enc["times"].append(secs)
    enc["size"] = out_enc.stat().st_size

    for _ in range(RUNS):
        secs, rc, err = timed(dec_cmd)
        if rc != 0:
            print(f"  {name}: decode failed (rc={rc}): {err[:300]}",
                  file=sys.stderr)
            return None
        dec["times"].append(secs)
    dec["bit_exact"] = sha256(out_dec) == src_hash
    if not dec["bit_exact"]:
        print(f"  {name}: decode NOT bit-exact, dropping", file=sys.stderr)
        return None

    return {
        "size_bytes": enc["size"],
        "pct_of_raw": 100.0 * enc["size"] / raw_size,
        "encode_s": enc["times"],
        "encode_s_median": statistics.median(enc["times"]),
        "decode_s": dec["times"],
        "decode_s_median": statistics.median(dec["times"]),
        "bit_exact": True,
    }


def bench_clip(name, w, h, frames, workdir, zvxenc, zvxdec, ffmpeg,
               include_x264=True):
    print(f"== {name} {w}x{h}x{frames} ==")
    raw = workdir / f"{name}.raw"
    gen, _, _, _ = gen_clip.GENERATORS[name]
    with open(raw, "wb") as f:
        for frame in gen(w, h, frames):
            f.write(frame)
    clip = {
        "width": w, "height": h, "frames": frames,
        "raw_bytes": raw.stat().st_size,
        "raw_sha256": sha256(raw),
        "codecs": {},
    }
    for codec in ("zvx", "ffv1", "x264" if include_x264 else "none"):
        if codec == "none":
            continue
        res = run_codec(codec, workdir, raw, w, h, frames,
                        zvxenc, zvxdec, ffmpeg)
        if res is not None:
            clip["codecs"][codec] = res
            print(f"  {codec}: {res['size_bytes']} bytes "
                  f"({res['pct_of_raw']:.2f}% of raw), "
                  f"enc {res['encode_s_median']:.2f}s, "
                  f"dec {res['decode_s_median']:.2f}s, bit-exact")
        else:
            print(f"  {codec}: dropped")
    return clip


def fmt_size(n):
    if n >= 1 << 20:
        return f"{n / (1 << 20):.2f} MiB"
    return f"{n / 1024:.1f} KiB"


def write_benchmarks_md(results, path):
    lines = [
        "# ZVX benchmarks",
        "",
        "Lossless compression vs FFV1 (and lossless x264 where it verifies",
        "bit-exact), measured on this machine. All decodes verified",
        "bit-exact (sha256 of the decoded raw matches the source).",
        "",
        "## Method",
        "",
        "- Clips are deterministic synthetic raw RGB24, generated by",
        "  `bench/gen_clip.py` (fixed seeds, byte-identical every run):",
        "  `ball` 320x240x60 (gradient + moving ball), `pan` 1280x720x30",
        "  (panning gradient + moving ball), `noise` 320x240x30 (seeded",
        "  random noise per frame).",
        "- Encode and decode times are the median of 3 runs each",
        "  (`time.perf_counter` around the whole process).",
        "- Machine: this VM (1.5 shared CPUs), ffmpeg 8.1.2.",
        "  `zvxenc` encodes multithreaded (ZVX_THREADS, default 16;",
        "  outputs are byte-identical at any thread count — see",
        "  `bench/encode_speed.py`); FFV1 uses `-level 3",
        "  -slices 4`; x264 lossless uses `-qp 0 -preset medium` with",
        "  pixel format `gbrp` (planar RGB, the fair lossless path from",
        "  rgb24 for both ffmpeg codecs).",
        "- Raw numbers for every run are in `bench/results.json`.",
        "",
    ]
    for clip_name, clip in results["clips"].items():
        codecs = clip["codecs"]
        ffv1_size = codecs.get("ffv1", {}).get("size_bytes")
        lines += [
            f"## {clip_name} — {clip['width']}x{clip['height']}x"
            f"{clip['frames']} (raw {fmt_size(clip['raw_bytes'])})",
            "",
            "| Codec | File size | % of raw | vs FFV1 | Encode | Decode |",
            "|-------|----------:|---------:|--------:|-------:|-------:|",
        ]
        for codec in ("zvx", "ffv1", "x264"):
            c = codecs.get(codec)
            if c is None:
                continue
            vs = "—"
            if codec != "ffv1" and ffv1_size:
                vs = f"{c['size_bytes'] / ffv1_size:.2f}x"
            label = {"zvx": "ZVX", "ffv1": "FFV1", "x264": "x264 lossless"}[codec]
            lines.append(
                f"| {label} | {fmt_size(c['size_bytes'])} | "
                f"{c['pct_of_raw']:.2f}% | {vs} | "
                f"{c['encode_s_median']:.2f} s | {c['decode_s_median']:.2f} s |")
        lines.append("")
    speed_path = HERE / "encode_speed.json"
    if speed_path.exists():
        speed = json.loads(speed_path.read_text())
        th = speed["threads"]
        keys = sorted(th, key=lambda k: int(k))
        lines += [
            "## Encode speed (multithreaded, v0.6)",
            "",
            f"ZVX encode of the {speed['clip']} clip (median of "
            f"{speed['runs']} runs; outputs byte-identical at every "
            "thread count, decode verified bit-exact):",
            "",
            "| Threads | Encode (median) | Speedup |",
            "|--------:|----------------:|--------:|",
        ]
        for k in keys:
            t = th[k]
            sp = t.get("speedup_vs_first")
            lines.append(
                f"| {k} | {t['encode_s_median']:.2f} s | "
                f"{f'{sp:.2f}x' if sp else '—'} |")
        lines += [
            "",
            "Thread count is `ZVX_THREADS` (1..64, default 16). On this",
            "shared-CPU VM the gain is modest; a machine with more real",
            "cores should see more. Raw numbers:",
            "`bench/encode_speed.json`.",
            "",
        ]
    lines += ["## Reading", "", results["reading"], ""]
    path.write_text("\n".join(lines))
    print(f"wrote {path}")


def build_reading(clips):
    """One honest paragraph from the measured numbers."""
    parts = []
    for name, clip in clips.items():
        c = clip["codecs"]
        if "zvx" in c and "ffv1" in c:
            z, f = c["zvx"], c["ffv1"]
            parts.append(
                f"on {name} ZVX is {z['size_bytes'] / f['size_bytes']:.2f}x "
                f"the size of FFV1 ({z['pct_of_raw']:.1f}% vs "
                f"{f['pct_of_raw']:.1f}% of raw)")
    if not parts:
        return ("No comparable numbers were measured.")
    text = "Measured on this VM, " + "; ".join(parts) + ". "
    noise = clips.get("noise", {}).get("codecs", {}).get("zvx")
    if noise and noise["pct_of_raw"] > 95:
        text += ("On pure noise ZVX stores essentially the raw frame "
                 "(raw fallback, as designed — incompressible data cannot "
                 "be compressed losslessly), so it neither wins nor loses "
                 "there; FFV1 behaves the same way. ")
    ball = clips.get("ball", {}).get("codecs", {})
    if "zvx" in ball and "ffv1" in ball:
        if ball["zvx"]["size_bytes"] < ball["ffv1"]["size_bytes"]:
            text += ("ZVX's win on smooth synthetic content comes from "
                     "its inter prediction and rANS coding, but these are "
                     "clean synthetic clips — real camera footage with "
                     "sensor noise and fine texture will compress worse "
                     "for every codec here, so the gap should be "
                     "re-checked on real footage before any claim is made.")
        else:
            text += ("ZVX does not yet beat FFV1 on smooth synthetic "
                     "content; the next versions need a stronger "
                     "predictor/entropy stage before claiming an edge "
                     "over FFV1.")
    return text


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--smoke", action="store_true",
                    help="tiny 64x48x6 clip, quick check for ctest")
    ap.add_argument("--zvxenc", default=str(REPO / "build" / "zvxenc"))
    ap.add_argument("--zvxdec", default=str(REPO / "build" / "zvxdec"))
    ap.add_argument("--ffmpeg", default="ffmpeg")
    ap.add_argument("--results", default=str(HERE / "results.json"))
    ap.add_argument("--workdir", default=None,
                    help="scratch dir (default: temp dir, kept on failure)")
    args = ap.parse_args(argv)

    # /tmp is a small tmpfs on this VM (512M); the 720p clip alone is
    # 83MB raw, so scratch goes in bench/ (auto-cleaned) instead.
    import tempfile
    tmp = tempfile.TemporaryDirectory(prefix="zvx-bench-", dir=HERE) \
        if args.workdir is None else None
    workdir = Path(args.workdir) if args.workdir else Path(tmp.name)
    workdir.mkdir(parents=True, exist_ok=True)

    if args.smoke:
        clip = bench_clip("ball", 64, 48, 6, workdir,
                          args.zvxenc, args.zvxdec, args.ffmpeg,
                          include_x264=False)
        ok = ("zvx" in clip["codecs"] and "ffv1" in clip["codecs"])
        print("smoke: " + ("PASS" if ok else "FAIL"))
        return 0 if ok else 1

    results = {"clips": {}}
    for name, (w, h, frames) in CLIPS.items():
        results["clips"][name] = bench_clip(
            name, w, h, frames, workdir,
            args.zvxenc, args.zvxdec, args.ffmpeg)
    results["reading"] = build_reading(results["clips"])

    results_path = Path(args.results)
    results_path.write_text(json.dumps(results, indent=2))
    print(f"wrote {results_path}")
    write_benchmarks_md(results, REPO / "BENCHMARKS.md")
    print()
    print(results["reading"])
    return 0


if __name__ == "__main__":
    sys.exit(main())
