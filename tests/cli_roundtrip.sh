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

# Inter prediction: a moving square over a static gradient.
# With inter, predicted frames must be much smaller than keyframes.
python3 - "$TMP/move.raw" <<'PYEOF'
import sys
w, h, frames = 64, 48, 12
with open(sys.argv[1], "wb") as f:
    for n in range(frames):
        sx = 8 + n * 4
        for y in range(h):
            for x in range(w):
                r = (x * 255) // (w - 1)
                g = (y * 255) // (h - 1)
                b = 128
                if sx <= x < sx + 12 and 10 <= y < 22:
                    r, g, b = 255, 255, 255
                f.write(bytes((r, g, b)))
PYEOF
"$ZVXENC" -w 64 -h 48 -r 30 -o "$TMP/move.zvx" "$TMP/move.raw"
"$ZVXENC" -w 64 -h 48 -r 30 --no-inter -o "$TMP/move-intra.zvx" "$TMP/move.raw"
"$ZVXDEC" -o "$TMP/move-out.raw" "$TMP/move.zvx"
"$ZVXDEC" -o "$TMP/move-intra-out.raw" "$TMP/move-intra.zvx"
cmp "$TMP/move.raw" "$TMP/move-out.raw"
cmp "$TMP/move.raw" "$TMP/move-intra-out.raw"
inter_size=$(stat -c%s "$TMP/move.zvx")
intra_size=$(stat -c%s "$TMP/move-intra.zvx")
if [ "$inter_size" -ge "$intra_size" ]; then
    echo "FAIL: inter file ($inter_size) not smaller than intra-only ($intra_size)"
    exit 1
fi
"$ZVXINFO" "$TMP/move.zvx" | grep -q "1 keyframes, 11 predicted"
"$ZVXINFO" "$TMP/move-intra.zvx" | grep -q "12 keyframes, 0 predicted"
echo "cli inter ok: inter $inter_size bytes vs intra-only $intra_size bytes"

# Chapters + seek index (v0.4): encode with chapters, check zvxinfo,
# then seek to a middle frame and compare it against the source.
"$ZVXENC" -w 64 -h 48 -r 30 --chapter 0:Intro --chapter 6:Chase \
    -o "$TMP/chap.zvx" "$TMP/move.raw"
"$ZVXINFO" "$TMP/chap.zvx" | grep -q "chapter 0: Intro"
"$ZVXINFO" "$TMP/chap.zvx" | grep -q "chapter 6: Chase"
"$ZVXINFO" "$TMP/chap.zvx" | grep -q "index: 12 entries, 1 keyframes"
"$ZVXDEC" --seek 7 -o "$TMP/seek7.raw" "$TMP/chap.zvx"
python3 - "$TMP/move.raw" "$TMP/seek7.raw" <<'PYEOF'
import sys
w, h = 64, 48
fb = w * h * 3
with open(sys.argv[1], "rb") as f:
    f.seek(7 * fb)
    frame7 = f.read(fb)
with open(sys.argv[2], "rb") as f:
    got = f.read()
assert got == frame7, "seek frame 7 mismatch"
PYEOF
echo "cli chapters/seek ok: chapters listed, --seek 7 bit-exact"
# Container v39 (packed frame headers + index + coded audio):
# video-only 8-bit files are v32, with audio v39, seek works
# at both ends, and audio + chapters together
# round-trip (audio frame numbering is implicit and separate).
"$ZVXINFO" "$TMP/chap.zvx" | grep -q "container v32"
"$ZVXDEC" --seek 0 -o "$TMP/seek0.raw" "$TMP/chap.zvx"
"$ZVXDEC" --seek 11 -o "$TMP/seek11.raw" "$TMP/chap.zvx"
python3 - "$TMP/move.raw" "$TMP/seek0.raw" "$TMP/seek11.raw" <<'PYEOF2'
import sys
fb = 64 * 48 * 3
with open(sys.argv[1], "rb") as f:
    raw = f.read()
assert open(sys.argv[2], "rb").read() == raw[:fb], "seek 0 mismatch"
assert open(sys.argv[3], "rb").read() == raw[11 * fb:], "seek 11 mismatch"
PYEOF2
"$ZVXENC" -w 64 -h 48 -r 30 -a "$TMP/test.pcm" --rate 8000 \
    --channels 1 --chapter 0:Intro --chapter 6:Chase \
    -o "$TMP/full.zvx" "$TMP/move.raw"
"$ZVXINFO" "$TMP/full.zvx" | grep -q "container v39"
"$ZVXINFO" "$TMP/full.zvx" | grep -q "chapter 6: Chase"
"$ZVXINFO" "$TMP/full.zvx" | grep -q "index: 13 entries"
"$ZVXDEC" -o "$TMP/full-out.raw" -a "$TMP/full-out.pcm" "$TMP/full.zvx"
cmp "$TMP/move.raw" "$TMP/full-out.raw"
cmp "$TMP/test.pcm" "$TMP/full-out.pcm"
"$ZVXDEC" --seek 7 -o "$TMP/full-seek7.raw" "$TMP/full.zvx"
cmp "$TMP/seek7.raw" "$TMP/full-seek7.raw"
echo "cli container v39 ok: v32 video-only, v39 with audio, seek ends, audio+chapters"

# HDR + alpha (v0.4): 10-bit RGBA clip, encode and decode bit-exact.
python3 - "$TMP/hdr.raw" <<'PYEOF'
import sys
w, h, frames = 64, 48, 6
with open(sys.argv[1], "wb") as f:
    for n in range(frames):
        for y in range(h):
            for x in range(w):
                r = ((x + n * 2) % w) * 1023 // (w - 1)
                g = ((x + y) * 1023) // (w + h - 2)
                b = 1023 - r
                a = 1023 if not (w // 3 < x < 2 * w // 3 and h // 3 < y < 2 * h // 3) else 0
                for v in (r, g, b, a):
                    f.write(v.to_bytes(2, "little"))
PYEOF
"$ZVXENC" -w 64 -h 48 -r 30 --depth 10 --alpha -o "$TMP/hdr.zvx" "$TMP/hdr.raw"
"$ZVXINFO" "$TMP/hdr.zvx" | grep -q "10-bit"
"$ZVXINFO" "$TMP/hdr.zvx" | grep -q "alpha"
"$ZVXINFO" "$TMP/hdr.zvx" | grep -q "container v3"
"$ZVXDEC" -o "$TMP/hdr-out.raw" "$TMP/hdr.zvx"
cmp "$TMP/hdr.raw" "$TMP/hdr-out.raw"
echo "cli HDR+alpha ok: 10-bit RGBA round-trip bit-exact"

# HDR + alpha + audio: container v39 packed framing and
# coded audio; video-only HDR above stays container v3.
"$ZVXENC" -w 64 -h 48 -r 30 --depth 10 --alpha -a "$TMP/test.pcm" --rate 8000 --channels 1 -o "$TMP/hdra.zvx" "$TMP/hdr.raw"
"$ZVXINFO" "$TMP/hdra.zvx" | grep -q "container v39"
"$ZVXINFO" "$TMP/hdra.zvx" | grep -q "10-bit"
"$ZVXDEC" -o "$TMP/hdra-out.raw" -a "$TMP/hdra-out.pcm" "$TMP/hdra.zvx"
cmp "$TMP/hdr.raw" "$TMP/hdra-out.raw"
cmp "$TMP/test.pcm" "$TMP/hdra-out.pcm"
echo "cli HDR+alpha+audio ok: container v39 round-trip bit-exact"

# 8-bit alpha + audio: container v39 (v3 video payload).
python3 - "$TMP/alpha.raw" <<'PYEOF'
import sys
w, h, frames = 64, 48, 4
with open(sys.argv[1], "wb") as f:
    for n in range(frames):
        for y in range(h):
            for x in range(w):
                f.write(bytes(((x * 4) % 256, (y * 5) % 256,
                               128, 255 if x > n * 8 else 0)))
PYEOF
"$ZVXENC" -w 64 -h 48 -r 30 --alpha -a "$TMP/test.pcm" --rate 8000 --channels 1 -o "$TMP/alphaa.zvx" "$TMP/alpha.raw"
"$ZVXINFO" "$TMP/alphaa.zvx" | grep -q "container v39"
"$ZVXDEC" -o "$TMP/alphaa-out.raw" -a "$TMP/alphaa-out.pcm" "$TMP/alphaa.zvx"
cmp "$TMP/alpha.raw" "$TMP/alphaa-out.raw"
cmp "$TMP/test.pcm" "$TMP/alphaa-out.pcm"
echo "cli alpha+audio ok: container v39 round-trip bit-exact"

# Flag-skip-only adaptive shape (v0.65 review regression):
# forcing flag skip without sign skip must produce the
# identical, decodable file as the default encode.
python3 - "$TMP/tex.raw" <<'PYEOF'
import sys
w, h, frames = 640, 480, 6
state = 123456789
def rnd():
    global state
    state = (state * 1103515245 + 12345) & 0x7fffffff
    return state >> 16
with open(sys.argv[1], "wb") as f:
    for n in range(frames):
        for y in range(h):
            row = bytearray()
            for x in range(w):
                base = (x * 3 + y * 5 + n * 7) % 256
                row += bytes(((base + rnd() % 17) % 256,
                              (base // 2 + rnd() % 13) % 256,
                              (255 - base + rnd() % 11) % 256))
            f.write(row)
PYEOF
ZVX_THREADS=1 "$ZVXENC" -w 640 -h 480 -r 30 -o "$TMP/tex.zvx" "$TMP/tex.raw"
ZVX_THREADS=1 ZVX_FLAG_AD_SKIP=1 ZVX_SIGN_AD_SKIP=0 \
    "$ZVXENC" -w 640 -h 480 -r 30 -o "$TMP/tex-flagskip.zvx" "$TMP/tex.raw"
cmp "$TMP/tex.zvx" "$TMP/tex-flagskip.zvx"
"$ZVXDEC" -o "$TMP/tex-out.raw" "$TMP/tex-flagskip.zvx"
cmp "$TMP/tex.raw" "$TMP/tex-out.raw"
echo "cli flag-skip-only ok: identical to default, round-trip bit-exact"
