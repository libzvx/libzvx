# ZVX — Zero-loss Video eXtended

**Lossless video that compresses better than FFV1.**

ZVX is an open-source lossless video format. Every pixel survives
bit for bit — nothing is thrown away — yet on real camera footage
ZVX files are smaller than both FFV1 and lossless x264rgb, and on
smooth or synthetic content they are smaller by an order of
magnitude. The trade-off, stated plainly: FFV1 still encodes and
decodes faster.

| | |
|---|---|
| **Version** | v0.28 (container v14) |
| **Extension / magic** | `.zvx` / `ZVX1` |
| **Implementation** | C11, no dependencies |
| **License** | MIT |

## Features

- **Bit-exact, always.** Encode → decode round-trips are verified
  bit-exact by the test suite. Incompressible frames fall back to
  raw storage, so a frame never grows beyond its raw size.
- **Intra + inter prediction.** MED intra prediction (with
  an AVG(W, N) predictor in the MED gradient branch) and
  motion-compensated inter prediction (16×16 blocks, diamond
  search, half-pel), with the per-block mode chosen by estimated
  coded size rather than SAD — the decision that matters on noisy
  footage.
- **Context-adaptive rANS entropy coding** with frame-pooled
  frequency tables and four interleaved decoder states per
  tile. Each frame picks, by exact costing, between the
  60/234-context structure and a flag/magnitude/sign/tail
  split with rich binary contexts (1746 flag contexts) —
  the split wins on real footage, the old structure on
  smooth content where its tables would dominate. After the
  first frame the encoder hints the previous frame's winner
  (with a sampled check of the other mode and an exact
  backstop every 16 frames), so it stops paying to cost
  both structures on every frame.
- **Colour-transform selection** — each tile is coded in
  whichever of RGB, YCoCg-R, Gdiff or Rdiff estimates smallest,
  or the whole frame switches to the Ylift transform
  (G + (R−2G+B)/4, R−G, B−G) when the aggregated gate
  estimates say it wins — it does on real footage, where a
  per-tile five-way gate measured worse (split pooled table
  sets) and forced Ylift measured -0.56%.
- **Tiled and multithreaded.** Independent 512×512 tiles for
  parallel encode and decode; output is byte-identical at any
  thread count (`ZVX_THREADS`, 1–64).
- **HDR and alpha.** 10/12/16-bit samples and a transparency
  channel through the same lossless pipeline.
- **Complete container.** PCM audio, seek index, chapters and
  metadata in one `.zvx` file.
- **Backward compatible.** Every container version since v1 still
  decodes bit-exact.

## Benchmarks

Sizes are percent of raw; times are seconds for the whole clip
(median of 3, shared-CPU VM — treat absolute times as rough, the
ratios are the point). "Footage" is real camera material: the
first 30 frames of ParkJoy (SVT Multi Format Test Set, 720p,
shot on 65 mm film). Full method and numbers in
[BENCHMARKS.md](BENCHMARKS.md); reproduce with
`python3 bench/run_bench.py`.

| Clip | ZVX | FFV1 | x264rgb lossless | ZVX enc / dec | FFV1 enc / dec |
|------|-----|------|------------------|---------------|----------------|
| footage 1280×720×30 | **31.42%** | 35.23% | 56.59% | 5.50 / 3.67 | 2.18 / 2.18 |
| pan 1280×720×30 | **0.07%** | 7.60% | 4.57% | 1.73 / 0.86 | — |
| ball 320×240×60 | **0.35%** | 15.13% | 1.04% | 0.44 / 0.21 | — |
| noise 320×240×30 | **100.34%** | 110.96% | 100.29% | 0.36 / 0.08 | — |

On real footage ZVX is **0.89× the size of FFV1** and **0.56×
lossless x264rgb**. That was not always true: the first honest
measurement (v0.7) put ZVX at 61.44% of raw, 1.74× FFV1. Every
release since has been measured against that number, and the
benchmarks — including the losses — are published in full.
The v0.26 size win is not free: the new entropy structure
costs roughly +50% encode and +35% decode time on footage
vs v0.25 (interleaved A/B, median of 5). v0.27 recovers
part of it — encode -18-23% on smooth (old-mode) content
and -2-4% on footage via the mode hint, footage decode
-6% via compact decode tables — with sizes unchanged
(byte-identical on every bench clip, scene changes
included); closing the rest of the gap is ongoing work.

## Quick start

Build with CMake:

```sh
cmake -S . -B build
cmake --build build
ctest --test-dir build
```

This produces three tools: `zvxenc`, `zvxdec` and `zvxinfo`.

```sh
# Encode 30 frames of 320×240 raw RGB24 at 30 fps, with PCM audio
zvxenc -w 320 -h 240 -r 30 -a audio.pcm --rate 8000 --channels 1 \
       -o clip.zvx clip.raw

# Decode it back (bit-exact) and inspect the container
zvxdec -o clip-out.raw -a audio-out.pcm clip.zvx
zvxinfo clip.zvx

# 10-bit with alpha and chapters; keyframe every 10 frames
zvxenc -w 320 -h 240 -r 30 --depth 10 --alpha --keyint 10 \
       --chapter 0:Intro --chapter 15:Chase -o clip.zvx clip.raw

# Decode only frame 7 (seeks via the index)
zvxdec --seek 7 -o frame7.raw clip.zvx
```

No CMake? Plain GCC works too:

```sh
gcc -std=c11 -O2 -Wall -Wextra -Iinclude -o zvxenc tools/zvxenc.c src/*.c -lm -lpthread
gcc -std=c11 -O2 -Wall -Wextra -Iinclude -o zvxdec tools/zvxdec.c src/*.c -lm -lpthread
gcc -std=c11 -O2 -Wall -Wextra -Iinclude -o zvxinfo tools/zvxinfo.c src/*.c -lm -lpthread
```

### Demo clip

`demo/gradient-ball.zvx` is a 320×240, 30-frame clip (23,819
bytes). Decode and play it:

```sh
./build/zvxdec -o demo-out.raw demo/gradient-ball.zvx
ffmpeg -f rawvideo -pix_fmt rgb24 -s 320x240 -r 30 -i demo-out.raw \
       -c:v libx264 -pix_fmt yuv420p demo.mp4
```

## How it works

Each frame is split into 512×512 tiles. Per tile, the encoder
picks a colour transform, predicts every block intra (MED) or
inter (motion compensation) — whichever codes smaller — and
entropy-codes the residuals with context-adaptive rANS: contexts
are split by local gradient activity, channel, prediction mode,
MED branch and whether the previous symbol was zero, with
frequency tables pooled per frame and stored Exp-Golomb
bit-packed. Predicted frames store modes at 1 bit per block with
median-predicted motion vectors. The full design, including the
ideas that were measured and rejected, is in [SPEC.md](SPEC.md).

## Project status

ZVX is developed in small, measured, incremental releases
(v0.2, v0.3, …), each one benchmarked against FFV1 and lossless
x264rgb before it ships. Current state: **v0.28** — smaller than
FFV1 on real footage (0.89×), still slower; closing the speed
gap is the active work. (v0.28 adds the Ylift colour
transform, container v14, chosen per frame against the
per-tile gate by aggregated gate estimates; footage
31.60% -> 31.42% of raw, pan/ball/noise/demo unchanged.
v0.27 was speed recovery for the v0.26 entropy structure.)
Known limitations: audio is PCM only, and playback is via the
command-line tools (no player/ffmpeg integration yet).

## Repository layout

```
include/zvx/   public C API
src/           codec and container implementation
tools/         zvxenc, zvxdec, zvxinfo
tests/         round-trip, compatibility and CLI tests (ctest)
bench/         benchmark harness and clip generators
demo/          demo clip
SPEC.md        format specification
BENCHMARKS.md  benchmark method and full results
```

## Contributing

The spec lives in [SPEC.md](SPEC.md); open questions are marked
`[?]` there. Discussion, experiments and patches are welcome —
please include benchmark numbers for codec changes.

## License

MIT — see [LICENSE](LICENSE).
