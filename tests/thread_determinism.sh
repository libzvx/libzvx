#!/bin/bash
# thread_determinism.sh - threaded encode must be byte-identical to
# serial encode, and decode bit-exact, on every codec path.
# Usage: thread_determinism.sh <zvxenc> <zvxdec>
set -e
ZVXENC="$1"
ZVXDEC="$2"
REPO="$(cd "$(dirname "$0")/.." && pwd)"
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT

# Encode a raw file with the given zvxenc args at 1, 4 and 16
# threads: all three outputs must be byte-identical, and the
# 4-thread file must decode bit-exact against the source raw.
check() {
    local name="$1" raw="$2"
    shift 2
    ZVX_THREADS=1 "$ZVXENC" "$@" -o "$TMP/$name-t1.zvx" "$raw" >/dev/null
    ZVX_THREADS=4 "$ZVXENC" "$@" -o "$TMP/$name-t4.zvx" "$raw" >/dev/null
    ZVX_THREADS=16 "$ZVXENC" "$@" -o "$TMP/$name-t16.zvx" "$raw" >/dev/null
    cmp "$TMP/$name-t1.zvx" "$TMP/$name-t4.zvx"
    cmp "$TMP/$name-t1.zvx" "$TMP/$name-t16.zvx"
    "$ZVXDEC" -o "$TMP/$name-out.raw" "$TMP/$name-t4.zvx" >/dev/null
    cmp "$raw" "$TMP/$name-out.raw"
    echo "threads deterministic ok: $name ($(stat -c%s "$TMP/$name-t1.zvx") bytes)"
}

# 8-bit RGB (v4 codec): ball + 720p pan, inter and keyframe-only.
python3 "$REPO/bench/gen_clip.py" ball "$TMP/ball8.raw" --frames 12
check ball8 "$TMP/ball8.raw" -w 320 -h 240 -r 30
check ball8-intra "$TMP/ball8.raw" -w 320 -h 240 -r 30 --no-inter
python3 "$REPO/bench/gen_clip.py" pan "$TMP/pan8.raw" --frames 10 --size 1280x720
check pan8 "$TMP/pan8.raw" -w 1280 -h 720 -r 30

# 10-bit RGB (v3 codec) and 16-bit noise (raw-fallback path): expand
# the 8-bit RGB24 clips to 2 bytes/sample.
python3 - "$TMP/ball8.raw" "$TMP/ball10.raw" "$TMP/noise16.raw" <<'PYEOF'
import sys
with open(sys.argv[1], "rb") as f:
    rgb = f.read()
with open(sys.argv[2], "wb") as f:
    for v in rgb:
        f.write((v * 4).to_bytes(2, "little"))  # 8-bit -> 10-bit range
with open(sys.argv[3], "wb") as f:
    # 16-bit noise: deterministic pattern, >4096 distinct residuals
    import random
    rnd = random.Random(1234)
    for _ in range(320 * 240 * 30 * 3):
        f.write(rnd.randrange(65536).to_bytes(2, "little"))
PYEOF
check ball10 "$TMP/ball10.raw" -w 320 -h 240 -r 30 --depth 10
check noise16 "$TMP/noise16.raw" -w 320 -h 240 -r 30 --depth 16

# 8-bit RGBA (v3 codec, alpha path): varying alpha per pixel.
python3 - "$TMP/ball8.raw" "$TMP/ballA.raw" <<'PYEOF'
import sys
w, h, frames = 320, 240, 12
with open(sys.argv[1], "rb") as f:
    rgb = f.read()
with open(sys.argv[2], "wb") as f:
    for n in range(frames):
        for y in range(h):
            for x in range(w):
                i = (n * w * h + y * w + x) * 3
                f.write(rgb[i:i + 3])
                f.write(bytes(((x * 3 + y * 5 + n * 7) % 256,)))
PYEOF
check ballA "$TMP/ballA.raw" -w 320 -h 240 -r 30 --alpha

# Correlated noise, small frame (v0.45 review M1 regression):
# predicted frames whose mode decision is marginal. The
# inter-cost domain order once depended on thread-local
# history, so with dynamic block grabbing the output varied
# run to run at threads > 1 while smooth clips stayed stable.
# Check t1 == t2 == t4 and repeat t2 (run-to-run stability).
python3 - "$TMP/corr.raw" <<'PYEOF'
import random, sys
rnd = random.Random(7)
w, h, frames = 128, 96, 6
with open(sys.argv[1], "wb") as f:
    for fr in range(frames):
        buf = bytearray(w * h * 3)
        for y in range(h):
            for x in range(w):
                i = (y * w + x) * 3
                base = (x * 2 + y * 3 + fr * 11) & 255
                buf[i] = base
                buf[i + 1] = (base + rnd.randrange(5) - 2) & 255
                buf[i + 2] = (base + rnd.randrange(9) - 4) & 255
        f.write(buf)
PYEOF
check corr "$TMP/corr.raw" -w 128 -h 96 -r 30
for i in 1 2 3 4; do
    ZVX_THREADS=2 "$ZVXENC" -w 128 -h 96 -r 30 \
        -o "$TMP/corr-r$i.zvx" "$TMP/corr.raw" >/dev/null
    cmp "$TMP/corr-t1.zvx" "$TMP/corr-r$i.zvx"
done
echo "threads deterministic ok: corr repeats"

echo "thread determinism ok"
