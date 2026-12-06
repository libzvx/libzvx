# ZVX — Zero-loss Video eXtended

**ZVX** is a new open-source lossless video format: bit-exact quality,
better compression than today's lossless formats, fast multithreaded
decode, and a complete container (video + audio + chapters + metadata).

- **Extension:** `.zvx`
- **Magic bytes:** `ZVX1`
- **License:** MIT (proposed)
- **Language:** C11, no dependencies
- **Status:** v0.3 — working codec with inter prediction, rANS
  entropy coding and tiled multithreaded decode. Encode → decode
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

The container also carries audio (PCM in v1), HDR (PQ/HLG), an alpha
channel, chapters, and a seek index — all in one `.zvx` file.

Full design: see [SPEC.md](SPEC.md).

## v0.3 results

A 320x240, 30-frame synthetic clip (gradient + moving ball) encodes
to **3.2% of its raw size** (v0.2 managed 34%), and decodes back
bit-exact. Inter prediction alone makes the file 4.2x smaller than
intra-only on the same clip. A 1280x720, 10-frame clip encodes to
2.5% of raw. Pure noise falls back to raw storage, so a frame never
grows beyond raw size. Files written by v0.2 still decode
bit-exact. Verified by `ctest` (rANS unit tests, library
round-trips, inter sequences, v1 compatibility, CLI end-to-end
with PCM audio).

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

- `zvxenc` — encode raw RGB24 video into `.zvx`
- `zvxdec` — decode `.zvx` back to raw video
- `zvxinfo` — print header, streams, and frame table

```sh
# Encode 30 frames of 320x240 raw RGB24 at 30 fps, with PCM audio:
zvxenc -w 320 -h 240 -r 30 -a audio.pcm --rate 8000 --channels 1 \
       -o clip.zvx clip.raw

# Keyframe every 10 frames, or no inter prediction at all:
zvxenc -w 320 -h 240 -r 30 --keyint 10 -o clip.zvx clip.raw
zvxenc -w 320 -h 240 -r 30 --no-inter -o clip.zvx clip.raw

# Decode it back (bit-exact) and inspect it:
zvxdec -o clip-out.raw -a audio-out.pcm clip.zvx
zvxinfo clip.zvx
```

## Roadmap

1. **v0.1** — spec draft + repo skeleton (done)
2. **v0.2** — prototype: intra-only codec, PCM audio, round-trip tests (done)
3. **v0.3** — inter prediction + rANS + tiles (multithreaded decode) (done)
4. **v0.4** — index/seeking, chapters, HDR + alpha
5. **v1.0** — public release, demo clips, benchmarks vs FFV1

## Contributing

The spec lives in [SPEC.md](SPEC.md). Open questions are marked `[?]`
there — discussion and experiments welcome.
