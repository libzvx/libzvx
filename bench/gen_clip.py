#!/usr/bin/env python3
"""Generate deterministic synthetic raw RGB24 clips for ZVX benchmarks.

Clips are fully deterministic (fixed seeds, no wall-clock or random
state): running the same command twice produces byte-identical output.

    python3 gen_clip.py <name> <out.raw> [--frames N] [--size WxH]

Clips:
  ball   320x240, 60 frames: smooth RGB gradient + a moving white ball
         (typical content; good inter-prediction case).
  pan   1280x720, 30 frames: gradient background panning horizontally
         + a moving ball (global camera motion).
  noise  320x240, 30 frames: seeded pseudo-random noise per frame
         (worst case; ZVX is expected to fall back to raw storage).

Output is packed RGB24 (3 bytes/pixel), frames back to back, no header.
"""

import argparse
import math
import random
import sys

WHITE = b"\xff\xff\xff"


def gradient_row(w, y, h, xoff=0):
    """One RGB24 row of a smooth diagonal gradient, as bytes.

    r grows left->right, g grows top->bottom, b grows along the diagonal.
    xoff shifts the gradient horizontally (used for panning).
    """
    g = (y * 255) // max(h - 1, 1)
    row = bytearray(3 * w)
    for x in range(w):
        xx = x + xoff
        r = (xx * 255) // max(w - 1, 1)
        b = ((xx + y) * 255) // max(w + h - 2, 1)
        i = 3 * x
        row[i] = r
        row[i + 1] = g
        row[i + 2] = b
    return bytes(row)


def draw_ball(frame, w, h, cx, cy, radius):
    """Draw a solid white circle into a bytearray RGB24 frame, in place."""
    top = max(0, cy - radius)
    bottom = min(h - 1, cy + radius)
    for y in range(top, bottom + 1):
        dy = y - cy
        dx = int(math.sqrt(radius * radius - dy * dy))
        x0 = max(0, cx - dx)
        x1 = min(w - 1, cx + dx)
        if x1 < x0:
            continue
        start = 3 * (y * w + x0)
        frame[start:start + 3 * (x1 - x0 + 1)] = WHITE * (x1 - x0 + 1)


def gen_ball(w, h, nframes):
    base = b"".join(gradient_row(w, y, h) for y in range(h))
    for f in range(nframes):
        frame = bytearray(base)
        # Ball bounces in a smooth Lissajous-ish path across the frame.
        cx = int(w / 2 + (w / 2 - 30) * math.sin(2 * math.pi * f / 40.0))
        cy = int(h / 2 + (h / 2 - 30) * math.sin(2 * math.pi * f / 27.0 + 0.7))
        draw_ball(frame, w, h, cx, cy, 20)
        yield bytes(frame)


def gen_pan(w, h, nframes):
    pan_range = 200  # total horizontal pan, in pixels
    wide = w + pan_range
    base_rows = [gradient_row(wide, y, h) for y in range(h)]
    for f in range(nframes):
        off = int(pan_range * f / max(nframes - 1, 1))
        frame = bytearray()
        for y in range(h):
            row = base_rows[y]
            frame += row[3 * off:3 * (off + w)]
        cx = int(w * 0.2 + (w * 0.6) * f / max(nframes - 1, 1))
        cy = int(h / 2 + (h / 4) * math.sin(2 * math.pi * f / 15.0))
        draw_ball(frame, w, h, cx, cy, 30)
        yield bytes(frame)


def gen_noise(w, h, nframes):
    rng = random.Random(0x5EED1234)  # fixed seed -> identical every run
    size = 3 * w * h
    for _ in range(nframes):
        yield rng.randbytes(size)


GENERATORS = {
    "ball": (gen_ball, 320, 240, 60),
    "pan": (gen_pan, 1280, 720, 30),
    "noise": (gen_noise, 320, 240, 30),
}


def parse_size(text):
    try:
        w, h = text.lower().split("x")
        return int(w), int(h)
    except ValueError:
        raise argparse.ArgumentTypeError("size must look like 320x240")


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("name", choices=sorted(GENERATORS),
                    help="clip to generate")
    ap.add_argument("out", help="output .raw file (packed RGB24)")
    ap.add_argument("--frames", type=int, default=None,
                    help="override frame count (default per clip)")
    ap.add_argument("--size", type=parse_size, default=None,
                    help="override size as WxH (default per clip)")
    args = ap.parse_args(argv)

    gen, dw, dh, dframes = GENERATORS[args.name]
    w, h = args.size or (dw, dh)
    nframes = args.frames if args.frames is not None else dframes

    with open(args.out, "wb") as f:
        for frame in gen(w, h, nframes):
            f.write(frame)
    print(f"{args.name}: {w}x{h}x{nframes} -> {args.out} "
          f"({3 * w * h * nframes} bytes)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
