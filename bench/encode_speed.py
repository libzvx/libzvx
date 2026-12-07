#!/usr/bin/env python3
"""Measure ZVX encode speedup from multithreaded encode (v0.6).

    python3 encode_speed.py [--zvxenc PATH] [--zvxdec PATH]
                            [--threads 1,4] [--runs N]

Encodes the deterministic 1280x720x30 pan clip at each thread count
(ZVX_THREADS), median of N runs each, verifies every output is
byte-identical to the single-threaded one (sha256), and that the
threaded output still decodes bit-exact. Writes bench/encode_speed.json.
"""
import argparse
import hashlib
import json
import os
import statistics
import subprocess
import sys
import tempfile
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
REPO = HERE.parent
sys.path.insert(0, str(HERE))
import gen_clip  # noqa: E402


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def timed(cmd, env):
    t0 = time.perf_counter()
    p = subprocess.run(cmd, capture_output=True, text=True, env=env)
    return time.perf_counter() - t0, p.returncode, p.stderr.strip()


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--zvxenc", default=str(REPO / "build" / "zvxenc"))
    ap.add_argument("--zvxdec", default=str(REPO / "build" / "zvxdec"))
    ap.add_argument("--threads", default="1,4",
                    help="comma-separated ZVX_THREADS values to measure")
    ap.add_argument("--runs", type=int, default=3)
    ap.add_argument("--out", default=str(HERE / "encode_speed.json"))
    args = ap.parse_args(argv)

    thread_counts = [int(t) for t in args.threads.split(",")]
    workdir = Path(tempfile.mkdtemp(prefix="zvx-encspeed-", dir=HERE))
    raw = workdir / "pan.raw"
    gen, _, _, _ = gen_clip.GENERATORS["pan"]
    with open(raw, "wb") as f:
        for frame in gen(1280, 720, 30):
            f.write(frame)
    src_hash = sha256(raw)
    raw_size = raw.stat().st_size
    print(f"clip: pan 1280x720x30, raw {raw_size} bytes, "
          f"sha256 {src_hash[:16]}...")

    results = {"clip": "pan 1280x720x30", "raw_bytes": raw_size,
               "runs": args.runs, "threads": {}}
    ref_hash = None
    for t in thread_counts:
        env = dict(os.environ)
        env["ZVX_THREADS"] = str(t)
        out = workdir / f"pan-t{t}.zvx"
        times = []
        for _ in range(args.runs):
            secs, rc, err = timed(
                [args.zvxenc, "-w", "1280", "-h", "720", "-r", "30",
                 "-o", str(out), str(raw)], env)
            if rc != 0:
                print(f"  threads={t}: encode failed: {err[:300]}",
                      file=sys.stderr)
                return 1
            times.append(secs)
        h = sha256(out)
        if ref_hash is None:
            ref_hash = h
        identical = h == ref_hash
        med = statistics.median(times)
        results["threads"][str(t)] = {
            "encode_s": times, "encode_s_median": med,
            "size_bytes": out.stat().st_size,
            "sha256": h, "identical_to_1_thread": identical,
        }
        print(f"  threads={t}: median {med:.2f}s "
              f"(runs {[f'{x:.2f}' for x in times]}), "
              f"{out.stat().st_size} bytes, identical={identical}")
        if not identical:
            print("  FAIL: threaded output differs from single-threaded",
                  file=sys.stderr)
            return 1

    # Bit-exact decode of the threaded output.
    dec = workdir / "pan-out.raw"
    p = subprocess.run([args.zvxdec, "-o", str(dec),
                        str(workdir / f"pan-t{thread_counts[-1]}.zvx")],
                       capture_output=True, text=True)
    if p.returncode != 0 or sha256(dec) != src_hash:
        print("  FAIL: threaded output does not decode bit-exact",
              file=sys.stderr)
        return 1
    results["decode_bit_exact"] = True
    print("  decode bit-exact: yes")

    base = results["threads"][str(thread_counts[0])]["encode_s_median"]
    for t in thread_counts[1:]:
        med = results["threads"][str(t)]["encode_s_median"]
        results["threads"][str(t)]["speedup_vs_first"] = base / med
        print(f"  speedup {thread_counts[0]} -> {t} threads: "
              f"{base / med:.2f}x")
    Path(args.out).write_text(json.dumps(results, indent=2))
    print(f"wrote {args.out}")

    # Clean up the scratch dir (clips are regenerated every run).
    import shutil
    shutil.rmtree(workdir)
    return 0


if __name__ == "__main__":
    sys.exit(main())
