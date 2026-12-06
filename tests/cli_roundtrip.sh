#!/bin/bash
# cli_roundtrip.sh - end-to-end test for zvxenc / zvxdec / zvxinfo.
# Usage: cli_roundtrip.sh <zvxenc> <zvxdec> <zvxinfo>
set -e
ZVXENC="$1"
ZVXDEC="$2"
ZVXINFO="$3"
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT

# 64x48, 6 frames: gradient + a moving white square.
python3 - "$TMP/test.raw" "$TMP/test.pcm" <<'PYEOF'
import sys
w, h, frames = 64, 48, 6
with open(sys.argv[1], "wb") as f:
    for n in range(frames):
        for y in range(h):
            for x in range(w):
                r = (x * 255) // (w - 1)
                g = ((x + y) * 255) // (w + h - 2)
                b = 255 - r
                if 10 + n * 4 <= x < 22 + n * 4 and 10 <= y < 22:
                    r, g, b = 255, 255, 255
                f.write(bytes((r, g, b)))
# 8000 Hz mono 16-bit PCM: one second of a simple ramp pattern.
with open(sys.argv[2], "wb") as f:
    for i in range(8000):
        v = (i * 7) % 65536 - 32768
        f.write(v.to_bytes(2, "little", signed=True))
PYEOF

"$ZVXENC" -w 64 -h 48 -r 30 -a "$TMP/test.pcm" --rate 8000 --channels 1 \
    -o "$TMP/test.zvx" "$TMP/test.raw"
"$ZVXINFO" "$TMP/test.zvx" | grep -q "64x48"
"$ZVXINFO" "$TMP/test.zvx" | grep -q "8000 Hz"
"$ZVXINFO" "$TMP/test.zvx" | grep -q "6 video"
"$ZVXDEC" -o "$TMP/out.raw" -a "$TMP/out.pcm" "$TMP/test.zvx"
cmp "$TMP/test.raw" "$TMP/out.raw"
cmp "$TMP/test.pcm" "$TMP/out.pcm"

# The coded file must be smaller than the raw inputs: the gradient
# compresses, the square is flat, and PCM passes through as-is.
raw_size=$(stat -c%s "$TMP/test.raw")
pcm_size=$(stat -c%s "$TMP/test.pcm")
zvx_size=$(stat -c%s "$TMP/test.zvx")
if [ "$zvx_size" -ge $((raw_size + pcm_size)) ]; then
    echo "FAIL: .zvx ($zvx_size) not smaller than raw inputs ($((raw_size + pcm_size)))"
    exit 1
fi
echo "cli roundtrip ok: raw $raw_size + pcm $pcm_size -> zvx $zvx_size"
