# ZVX — Zero-loss Video eXtended

**ZVX** is a new open-source lossless video format: bit-exact quality,
better compression than today's lossless formats, fast multithreaded
decode, and a complete container (video + audio + chapters + metadata).

- **Extension:** `.zvx`
- **Magic bytes:** `ZVX1`
- **License:** MIT (proposed)
- **Language:** C11, no dependencies
- **Status:** v0.4 — working codec with inter prediction, rANS
  entropy coding, tiled multithreaded decode, seek index, chapters,
  HDR bit depths (10/12/16-bit) and alpha. Encode → decode
  round-trips are bit-exact, verified by tests.

## What is ZVX?

Most video formats throw away picture data to get small files. ZVX does
not: every pixel survives, bit for bit. It still beats current lossless
formats (FFV1, HuffYUV, H.264/AV1 lossless) by combining:

1. **Modern prediction** — MED intra prediction plus
   motion-compensated inter prediction (16x16 blocks, diamond
   search, half-pel refinement) since v0.3 (FFV1 is intra-only).
2. **Efficient entropy coding** — rANS since v0.3
   (near-arithmetic-coding ratio at near-Huffman speed), with a
   per-tile frequency table.
3. **Tiles** — frames split into independent 512x512 tiles for real
   multithreaded decode, smooth even at 4K (since v0.3).
4. **HDR + alpha** — 10/12/16-bit samples and a transparency channel,
   coded with the same lossless pipeline (since v0.4).

The container also carries audio (PCM in v1), a seek index and
chapters (since v0.4) — all in one `.zvx` file.

Full design: see [SPEC.md](SPEC.md).

## v0.4 results

A 320x240, 30-frame synthetic clip (gradient + moving ball) encodes
to **3.2% of its raw size** at 8-bit (v0.2 managed 34%), and decodes
back bit-exact. Inter prediction alone makes the file 4.2x smaller
than intra-only on the same clip. The same clip at 10-bit encodes
to **1.0% of raw** (13.8 MB → 132 KB); a 1280x720, 10-frame 10-bit
clip encodes to **0.7% of raw** (55.3 MB → 392 KB). An 8-bit RGBA
clip (with a transparent square) encodes to 0.8% of raw. Pure noise
falls back to raw storage, so a frame never grows beyond raw size.
Files written by v0.2 and v0.3 still decode bit-exact. Verified by
`ctest` (rANS unit tests, library round-trips, HDR/alpha sequences,
v1/v2 compatibility, container v2/v3 I/O, CLI end-to-end with PCM
audio, chapters and seeking).

## Building

```sh
cmake -S . -B build
cmake --build build
ctest --test-dir build
```

Or with plain GCC:

```sh
gcc -std=c11 -O2 -Wall -Wextra -Iinclude -o build/zvxenc tools/zvxenc.c src/zvx.c src/codec.c
gcc -std=c11 -O2 -Wall -Wextra -Iinclude -o build/zvxdec tools/zvxdec.c src/zvx.c src/codec.c
gcc -std=c11 -O2 -Wall -Wextra -Iinclude -o build/zvxinfo tools/zvxinfo.c src/zvx.c src/codec.c
```

## Tools

- `zvxenc` — encode raw video into `.zvx` (3 or 4 channels, 1 byte
  per sample at 8-bit, 2 bytes at 10/12/16-bit)
- `zvxdec` — decode `.zvx` back to raw video
- `zvxinfo` — print header, streams, frame table, chapters and index

```sh
# Encode 30 frames of 320x240 raw RGB24 at 30 fps, with PCM audio:
zvxenc -w 320 -h 240 -r 30 -a audio.pcm --rate 8000 --channels 1 \
       -o clip.zvx clip.raw

# Keyframe every 10 frames, or no inter prediction at all:
zvxenc -w 320 -h 240 -r 30 --keyint 10 -o clip.zvx clip.raw
zvxenc -w 320 -h 240 -r 30 --no-inter -o clip.zvx clip.raw

# 10-bit with alpha, plus chapters:
zvxenc -w 320 -h 240 -r 30 --depth 10 --alpha \
       --chapter 0:Intro --chapter 15:Chase -o clip.zvx clip.raw

# Decode it back (bit-exact) and inspect it:
zvxdec -o clip-out.raw -a audio-out.pcm clip.zvx
zvxinfo clip.zvx

# Decode only frame 7 (jumps to the keyframe before it):
zvxdec --seek 7 -o frame7.raw clip.zvx
```

## Roadmap

1. **v0.1** — spec draft + repo skeleton (done)
2. **v0.2** — prototype: intra-only codec, PCM audio, round-trip tests (done)
3. **v0.3** — inter prediction + rANS + tiles (multithreaded decode) (done)
4. **v0.4** — index/seeking, chapters, HDR + alpha (done)
5. **v1.0** — public release, demo clips, benchmarks vs FFV1

## Contributing

The spec lives in [SPEC.md](SPEC.md). Open questions are marked `[?]`
there — discussion and experiments welcome.
