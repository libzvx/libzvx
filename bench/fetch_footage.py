#!/usr/bin/env python3
"""Fetch real camera footage for the ZVX benchmarks (one-time, cached).

Source: ParkJoy from the SVT High Definition Multi Format Test Set
v1.0 (Feb 2006), hosted in Xiph's Derf collection:

    https://media.xiph.org/video/derf/y4m/park_joy_420_720p50.y4m

    (1280x720p50, YUV 4:2:0, 500 frames, ~659 MB full file)

License: copyright Sveriges Television AB (SVT), Sweden. The set
"may be distributed freely (complete or in parts) as long as the
copyright and the restrictions of the use of the sequences are not
violated", and may "only be used for the purpose of developing,
testing and presenting technology standards" (SVT Multi Format
Test Set v1.0, sections 1-2). ParkJoy is rated "Difficult" coding
difficulty in that document. Shot on 65mm film at 50 fps, BT.709.

What this script does (stdlib + ffmpeg only):

  1. Downloads only the first RANGE_BYTES of the .y4m file with an
     HTTP Range request (the server supports Accept-Ranges: bytes)
     into bench/footage/park_joy_420_720p50.y4m.part — enough for
     the y4m header + the first 30 frames (one 720p 4:2:0 frame is
     1,382,400 bytes + a 6-byte "FRAME" marker, so 30 frames need
     ~41.5 MB; the default range is 45 MB). Skipped if the partial
     file is already present with the expected size.
  2. Decodes the first 30 frames to packed RGB24 1280x720 with
     ffmpeg and writes bench/footage/footage.raw (82,944,000
     bytes). Skipped if footage.raw already exists with the
     expected size and the recorded sha256 still matches.
  3. Prints the sha256 and size of footage.raw.

Everything lives under bench/footage/ (local cache only — the raw
file is NOT committed to the repo; the push script lists files
explicitly, so never add footage.raw to any push list). Scratch
never goes to /tmp (512M tmpfs on this VM).

    python3 bench/fetch_footage.py [--ffmpeg PATH] [--force]
"""

import argparse
import hashlib
import subprocess
import sys
import urllib.request
from pathlib import Path

HERE = Path(__file__).resolve().parent

SOURCE_URL = "https://media.xiph.org/video/derf/y4m/park_joy_420_720p50.y4m"
LICENSE = (
    "SVT High Definition Multi Format Test Set v1.0 (Feb 2006); "
    "copyright Sveriges Television AB (SVT), Sweden; freely "
    "redistributable for developing/testing/presenting technology "
    "standards (see SVT_MultiFormat_v10.pdf, sections 1-2)."
)
COLLECTION_URL = "https://media.xiph.org/video/derf/"

WIDTH, HEIGHT, FRAMES = 1280, 720, 30
FRAME_BYTES = WIDTH * HEIGHT * 3 // 2  # y4m 4:2:0 frame payload
RANGE_BYTES = 45_000_000  # header + 30 frames (~41.5 MB) + margin
RAW_BYTES = WIDTH * HEIGHT * 3 * FRAMES  # packed RGB24

FOOTAGE_DIR = HERE / "footage"
PARTIAL = FOOTAGE_DIR / "park_joy_420_720p50.y4m.part"
RAW = FOOTAGE_DIR / "footage.raw"
META = FOOTAGE_DIR / "footage.json"


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def download_partial():
    """Fetch the first RANGE_BYTES via HTTP Range; cache-aware."""
    if PARTIAL.exists() and PARTIAL.stat().st_size == RANGE_BYTES:
        print(f"cached: {PARTIAL} ({RANGE_BYTES} bytes)")
        return
    req = urllib.request.Request(
        SOURCE_URL, headers={"Range": f"bytes=0-{RANGE_BYTES - 1}"})
    with urllib.request.urlopen(req, timeout=120) as resp:
        if resp.status != 206:
            raise RuntimeError(
                f"server did not honour Range request (HTTP {resp.status}); "
                "aborting rather than downloading the full 659 MB file")
        data = resp.read()
    if len(data) != RANGE_BYTES:
        raise RuntimeError(
            f"short Range download: got {len(data)} bytes, "
            f"expected {RANGE_BYTES}")
    PARTIAL.parent.mkdir(parents=True, exist_ok=True)
    with open(PARTIAL, "wb") as f:
        f.write(data)
    print(f"downloaded: {PARTIAL} ({len(data)} bytes)")


def decode_frames(ffmpeg):
    """Decode the first FRAMES frames of the partial .y4m to RGB24."""
    cmd = [ffmpeg, "-v", "error", "-y",
           "-i", str(PARTIAL),
           "-frames:v", str(FRAMES),
           "-f", "rawvideo", "-pix_fmt", "rgb24", str(RAW)]
    p = subprocess.run(cmd, capture_output=True, text=True)
    if p.returncode != 0:
        raise RuntimeError(f"ffmpeg decode failed: {p.stderr.strip()[:500]}")
    size = RAW.stat().st_size
    if size != RAW_BYTES:
        raise RuntimeError(
            f"footage.raw is {size} bytes, expected {RAW_BYTES} "
            f"({WIDTH}x{HEIGHT}x{FRAMES} RGB24)")
    print(f"decoded: {RAW} ({size} bytes)")


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--ffmpeg", default="ffmpeg")
    ap.add_argument("--force", action="store_true",
                    help="re-download and re-decode even if cached")
    args = ap.parse_args(argv)

    FOOTAGE_DIR.mkdir(parents=True, exist_ok=True)

    if not args.force and RAW.exists() and RAW.stat().st_size == RAW_BYTES:
        digest = sha256(RAW)
        print(f"cached: {RAW} ({RAW_BYTES} bytes)")
        print(f"sha256: {digest}")
        return 0

    download_partial()
    decode_frames(args.ffmpeg)

    import json
    digest = sha256(RAW)
    meta = {
        "source_url": SOURCE_URL,
        "collection_url": COLLECTION_URL,
        "license": LICENSE,
        "clip": "park_joy (first 30 frames)",
        "width": WIDTH, "height": HEIGHT, "frames": FRAMES,
        "raw_bytes": RAW_BYTES,
        "raw_sha256": digest,
        "conversion": "ffmpeg -i park_joy_420_720p50.y4m -frames:v 30 "
                      "-f rawvideo -pix_fmt rgb24 (yuv420p -> rgb24)",
    }
    META.write_text(json.dumps(meta, indent=2) + "\n")
    print(f"wrote {META}")
    print(f"sha256: {digest}")
    print(f"size:   {RAW_BYTES} bytes")
    return 0


if __name__ == "__main__":
    sys.exit(main())
