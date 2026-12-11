# ZVX — Zero-loss Video eXtended

**ZVX** is a new open-source lossless video format: bit-exact quality,
better compression than today's lossless formats, fast multithreaded
encode and decode, and a complete container (video + audio + chapters
+ metadata).

- **Extension:** `.zvx`
- **Magic bytes:** `ZVX1`
- **License:** MIT (see [LICENSE](LICENSE))
- **Language:** C11, no dependencies
- **Status:** v0.22 — working codec with interleaved 4-state
  rANS (faster decode), inter prediction,
  frame-pooled rANS frequency tables with a per-frame
  60/234-context scheme choice, per-tile colour-transform
  selection (RGB / YCoCg-R / Gdiff / Rdiff), entropy-based
  intra/inter mode decision, bit-packed mode/MV section,
  MED-branch contexts and a causal mode-shift bias, tiled
  multithreaded encode and decode, seek index, chapters, HDR
  bit depths (10/12/16-bit) and alpha, plus measured
  benchmarks against FFV1 and lossless x264rgb on synthetic
  clips and real camera footage, and a demo clip. Encode →
  decode round-trips are bit-exact, verified by tests.
  Honest headline: ZVX wins big on smooth synthetic content
  and beats both lossless x264rgb and FFV1 on real camera
  footage (32.98% vs FFV1's 35.23% of raw) — see v0.22
  results below. FFV1 still encodes and decodes faster.

## What is ZVX?

Most video formats throw away picture data to get small files. ZVX does
not: every pixel survives, bit for bit. It still beats current lossless
formats (FFV1, HuffYUV, H.264/AV1 lossless) by combining:

1. **Modern prediction** — MED intra prediction plus
   motion-compensated inter prediction (16x16 blocks, diamond
   search, half-pel refinement) since v0.3 (FFV1 is intra-only).
   Since v0.15 the intra/inter choice per block is made by
   estimated coded size (entropy-approx cost of the residuals
   in both colour domains), not SAD — on noisy footage SAD
   systematically picked the wrong mode.
2. **Efficient entropy coding** — rANS since v0.3
   (near-arithmetic-coding ratio at near-Huffman speed), with a
   per-tile frequency table; since v0.8 the rANS coding is
   context-adaptive, and since v0.11 each tile carries 24
   tables: local gradient activity x channel x intra/inter.
   Since v0.12 those tables are Exp-Golomb bit-packed instead
   of fixed 4-byte entries, since v0.13 each context is
   also split by whether the previous symbol was zero, and
   since v0.16 low-activity intra contexts are split by which
   MED branch fired (60 tables) with a causal mode-shift
   bias on the prediction. Since v0.18 the tables are pooled
   per frame instead of per tile (one set per colour
   transform present), which pays for a richer 234-context
   scheme (branch x gradient-sign x gradient-size) chosen
   per frame by exact costing when it wins. Since v0.19
   each tile's rANS stream runs four interleaved states
   (symbol i on lane i mod 4), so the decoder's serial
   state chain no longer stalls on one dependency.
3. **Tiles** — frames split into independent 512x512 tiles for real
   multithreaded encode and decode, smooth even at 4K (decode
   since v0.3, encode since v0.6).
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

## v0.5 results

Benchmarks vs FFV1, measured on this VM (ffmpeg 8.1.2, median of 3
runs, all decodes verified bit-exact) — full method in
[BENCHMARKS.md](BENCHMARKS.md):

| Clip | ZVX | FFV1 | ZVX vs FFV1 |
|------|-----|------|-------------|
| ball 320x240x60 (13.18 MiB raw) | 298.9 KiB (2.21%) | 1.99 MiB (15.13%) | **0.15x** |
| pan 1280x720x30 (79.10 MiB raw) | 573.6 KiB (0.71%) | 6.01 MiB (7.60%) | **0.09x** |
| noise 320x240x30 (6.59 MiB raw) | 6.62 MiB (100.42%) | 7.31 MiB (110.96%) | 0.91x |

On smooth synthetic content ZVX files are 7–11x smaller than FFV1
(inter prediction + rANS); on pure noise both store essentially raw
data. The trade-off is encode speed: ZVX encodes the 720p clip in
8.6 s vs FFV1's 1.0 s (single-threaded encode — the next thing to
fix). Decode is comparable (1.21 s vs 0.93 s). These are clean
synthetic clips; real camera footage will compress worse for every
codec, so the gap needs re-checking on real footage.

## v0.6 results

Multithreaded encode: motion search and tile coding now run in
parallel (same `ZVX_THREADS` control as decode, 1..64, default 16).
The bitstream is unchanged — outputs are byte-identical at any
thread count, verified by a dedicated `ctest` case
(`tests/thread_determinism.sh`, 8-bit/10-bit/16-bit + alpha paths).
On this VM's shared CPUs the 720p pan clip encodes in 7.26 s at
4 threads vs 8.87 s single-threaded (1.22x, median of 3 runs;
raw numbers in `bench/encode_speed.json`); a machine with more
real cores should see more. File sizes are unchanged from v0.5,
and v0.2/v0.3 files still decode bit-exact.

## v0.7 results

Honest benchmarks: the suite now includes real camera footage
and a lossless x264rgb column (`bench/fetch_footage.py` +
`bench/run_bench.py`; full method and numbers in
[BENCHMARKS.md](BENCHMARKS.md)). Footage is the first 30 frames
of ParkJoy (SVT Multi Format Test Set, 1280x720p50, shot on 65mm
film) — and on it ZVX **loses**:

| Clip | ZVX | FFV1 | x264rgb lossless | ZVX vs FFV1 |
|------|-----|------|------------------|-------------|
| footage 1280x720x30 (79.10 MiB raw) | 48.60 MiB (61.44%) | 27.86 MiB (35.23%) | 44.76 MiB (56.59%) | **1.74x** |
| ball 320x240x60 | 298.9 KiB (2.21%) | 1.99 MiB (15.13%) | 140.4 KiB (1.04%) | 0.15x |
| pan 1280x720x30 | 573.6 KiB (0.71%) | 6.01 MiB (7.60%) | 3.62 MiB (4.57%) | 0.09x |
| noise 320x240x30 | 6.62 MiB (100.42%) | 7.31 MiB (110.96%) | 6.61 MiB (100.29%) | 0.91x |

The synthetic-clip wins do not survive sensor noise and fine
texture: on real footage ZVX is 1.74x the size of FFV1 and 1.09x
the size of lossless x264rgb. On the small `ball` clip x264rgb
also beats ZVX (1.04% vs 2.21% of raw); ZVX only beats x264rgb
on `pan`. The predictor/entropy stage is the weak spot on real
content — that is the next thing to fix. ZVX encode is still
slow (footage: 8.61 s vs FFV1's 2.43 s); decode is competitive
(2.09 s vs 2.16 s). All decodes verified bit-exact. No codec
change in v0.7, so the bitstream is unchanged and v0.2/v0.3
files still decode bit-exact.

## v0.8 results

Context-adaptive rANS: each tile now codes its residuals with
four frequency tables instead of one, selected by the local
gradient activity of each symbol (smooth areas and textured
areas get separate models); container v4 for 8-bit RGB, HDR and
alpha stay on v3. The MED predictor is kept — the GAP predictor
was tried and rejected: its truncating blend is biased on
smooth linear gradients, where MED is exact (see SPEC §4.1).
Measured the same way as v0.7 (full method and numbers in
[BENCHMARKS.md](BENCHMARKS.md)):

| Clip | ZVX | FFV1 | x264rgb lossless | ZVX vs FFV1 |
|------|-----|------|------------------|-------------|
| footage 1280x720x30 (79.10 MiB raw) | 45.68 MiB (57.74%) | 27.86 MiB (35.23%) | 44.76 MiB (56.59%) | **1.64x** |
| ball 320x240x60 | 252.1 KiB (1.87%) | 1.99 MiB (15.13%) | 140.4 KiB (1.04%) | 0.12x |
| pan 1280x720x30 | 518.0 KiB (0.64%) | 6.01 MiB (7.60%) | 3.62 MiB (4.57%) | 0.08x |
| noise 320x240x30 | 6.62 MiB (100.42%) | 7.31 MiB (110.96%) | 6.61 MiB (100.29%) | 0.91x |

vs v0.7, ZVX files got smaller everywhere it matters: ball
-15.7%, pan -9.7%, footage -6.0% (61.44% → 57.74% of raw);
noise is unchanged (raw fallback). On real footage ZVX is now
essentially tied with lossless x264rgb (1.02x) instead of 1.09x,
and the gap to FFV1 narrowed from 1.74x to 1.64x — still a
loss, and still the honest number to quote. The demo clip
re-encoded with v0.8 is 128,468 bytes (1.9% of raw, was 2.2%).
Trade-off: the incremental context-adaptive decode is slower
(footage decode 4.03 s vs 2.09 s in v0.7; encode 10.43 s vs
8.61 s) — speeding that up is v0.9 work. All decodes verified
bit-exact; v0.2/v0.3/v0.4 files still decode bit-exact.

## v0.9 results

Faster encode and decode, no bitstream change: the v0.9 encoder
produces byte-identical output to v0.8 on every clip, and all
container versions (v1–v4) still decode bit-exact. What changed
is implementation only: exact fast division (precomputed
reciprocals replace the per-symbol hardware division in the
rANS encoder), motion search with per-pixel RGB-triple loads
and early abort against the running best, a per-block
motion-compensated plane shared by the three channels, and the
rANS decode step inlined into the tile decode loop. Measured
the same way as v0.8 (median of 3, full method and numbers in
[BENCHMARKS.md](BENCHMARKS.md)):

| Clip | Encode v0.8 → v0.9 | Decode v0.8 → v0.9 |
|------|-------------------|-------------------|
| ball 320x240x60 | 1.45 s → **0.60 s (2.4x)** | 0.73 s → **0.45 s (1.6x)** |
| pan 1280x720x30 | 10.05 s → **3.46 s (2.9x)** | 3.20 s → **2.03 s (1.6x)** |
| footage 1280x720x30 | 10.02 s → **7.27 s (1.4x)** | 3.55 s → **3.06 s (1.2x)** |
| noise 320x240x30 | 1.02 s → **0.81 s (1.3x)** | 0.06 s → 0.06 s (raw fallback) |

File sizes are unchanged (byte-identical to v0.8: footage still
57.74% of raw, 1.64x FFV1, 1.02x lossless x264rgb). Encode is
still slower than FFV1 on real footage (7.27 s vs 2.14 s) and
decode is now closer (3.06 s vs 2.10 s) — the remaining gap is
the next work. The demo clip re-encodes byte-identical
(128,468 bytes). All decodes verified bit-exact.

## v0.10 results

Per-tile colour-transform selection: each 512x512 tile of an
8-bit RGB frame is now coded in whichever domain a sampled
residual-entropy gate estimates smaller — plain RGB (as in
v0.8/v0.9) or the reversible YCoCg-R transform, which
decorrelates the colour channels (container v5; HDR and alpha
stay on v3, and v1–v4 files still decode bit-exact). Motion
compensation is defined in RGB (half-pel averaging first); a
YCoCg tile's predictor is the transform of that pixel. Only
the winning domain's full residual pass runs, so encode stays
fast. Measured the same way as v0.9 (median of 3, full method
and numbers in [BENCHMARKS.md](BENCHMARKS.md)):

| Clip | ZVX v0.9 → v0.10 | FFV1 | x264rgb lossless |
|------|-------------------|------|------------------|
| footage 1280x720x30 | 57.74% → **47.44% of raw (-17.9%)** | 35.23% | 56.59% |
| ball 320x240x60 | 1.87% → **1.86%** | 15.13% | 1.04% |
| pan 1280x720x30 | 0.64% → **0.64%** | 7.60% | 4.57% |
| noise 320x240x30 | 100.42% → **100.42%** | 110.96% | 100.29% |

On real footage ZVX now **beats lossless x264rgb** (0.84x its
size, was 1.02x) and the gap to FFV1 narrowed from 1.64x to
**1.35x** — still a loss, and still the honest number to
quote. Synthetic clips are unchanged in size (their tiles
mostly keep picking RGB) and slightly faster. Speed on
footage: encode 7.27 s → 7.40 s, decode 3.06 s → 3.57 s vs
v0.9 — the -17.9% size win costs about 2% encode and 17%
decode time; both remain far faster than x264rgb there
(11.24 s / 6.63 s) and slower than FFV1 (2.27 s / 2.34 s).
The demo clip's tiles pick RGB, so it re-encodes to the same
128,468 bytes (container v5). All decodes verified bit-exact.

## v0.11 results

Richer rANS context model: the four activity-band tables that
v0.8–v0.10 shared across all channels and both prediction
modes are now split by channel and by intra/inter — 24
contexts per tile (`ctx = band*6 + inter*3 + ch`, container
v6; HDR and alpha stay on v3, and v1–v5 files still decode
bit-exact). Channel and mode are known to the decoder before
each symbol, so the split costs no signalling, only bigger
per-tile tables. The model was chosen by measuring the exact
encoder residuals: channel split alone -2.1% and mode split
alone -3.1% on footage, together -5.9%; finer activity bands
and previous-residual contexts were measured and rejected
(their table overhead ate the entropy gain). Measured the
same way as v0.10 (median of 3, full method and numbers in
[BENCHMARKS.md](BENCHMARKS.md)):

| Clip | ZVX v0.10 → v0.11 | FFV1 | x264rgb lossless |
|------|--------------------|------|------------------|
| footage 1280x720x30 | 47.44% → **44.63% of raw (-5.9%)** | 35.23% | 56.59% |
| ball 320x240x60 | 1.86% → **1.31% (-29%)** | 15.13% | 1.04% |
| pan 1280x720x30 | 0.64% → **0.56% (-13%)** | 7.60% | 4.57% |
| noise 320x240x30 | 100.42% → **100.42%** | 110.96% | 100.29% |

On real footage the FFV1 gap narrowed from 1.35x to **1.27x**
and ZVX is now 0.79x the size of lossless x264rgb there —
FFV1 is still ahead, and still the honest number to quote.
The synthetic wins are large because inter residuals there
are near-zero and were previously modelled together with
intra residuals. The cost is speed: footage encode 7.40 s →
8.54 s and decode 3.57 s → 4.56 s on this VM (FFV1 also ran
~10% slower in the same bench run, so part of that is host
load; the rest is 24 tables per tile). The demo clip
re-encodes to 89,943 bytes (was 128,468, -30%, container
v6). All decodes verified bit-exact.

## v0.12 results

Compressed frequency tables: prediction, contexts, transform
selection and the rANS stream are unchanged from v0.11 — only
how each tile stores its 24 frequency tables changed
(container v7; HDR and alpha stay on v3, and v1–v6 files
still decode bit-exact). v0.11 stored a u16 count plus
`(u16 symbol, u16 freq)` per entry — 4 bytes, mostly zeros:
on the footage clip the tables were 1.37 MB of the 37.0 MB
file, 85% of symbol gaps were 0 (consecutive symbols) and a
third of frequencies were 1. v0.12 stores a uvarint count
plus the entries bit-packed as Exp-Golomb codes of
`(gap, freq - 1)`. Measured on the exact v0.11 tables first:
delta+varint would give 0.71 MB, a bitmap 0.90 MB,
Exp-Golomb 0.33 MB. Same bench as v0.11 (median of 3, full
method and numbers in [BENCHMARKS.md](BENCHMARKS.md)):

| Clip | ZVX v0.11 → v0.12 | FFV1 | x264rgb lossless |
|------|--------------------|------|------------------|
| footage 1280x720x30 | 44.63% → **43.37% of raw (-2.8%)** | 35.23% | 56.59% |
| ball 320x240x60 | 1.31% → **1.17% (-11%)** | 15.13% | 1.04% |
| pan 1280x720x30 | 0.56% → **0.54% (-3.0%)** | 7.60% | 4.57% |
| noise 320x240x30 | 100.42% → **100.42%** | 110.96% | 100.29% |

On real footage the FFV1 gap narrowed from 1.27x to **1.23x**
and ZVX is now 0.77x the size of lossless x264rgb there —
FFV1 is still ahead, and still the honest number to quote.
Speed is unchanged within noise (footage encode 8.54 s →
8.55 s, decode 4.56 s → 4.61 s on this VM). The demo clip
re-encodes to 79,152 bytes (was 89,943, -12%, container v7).
All decodes verified bit-exact.

## v0.13 results

48-context rANS: each of the 24 v0.12 contexts (activity band
x channel x intra/inter) is split by whether the previous
symbol in tile raster order was zero or not
(`ctx = (band*6 + inter*3 + ch)*2 + (prev != 0)`, container
v8; HDR and alpha stay on v3, and v1–v7 files still decode
bit-exact). This is the previous-residual context idea that
v0.11 measured and rejected — correctly, at the old table
prices. Re-measured on the exact v0.12 encoder residuals with
exact Exp-Golomb table costing, the rejection turned out to
be an artifact of the 4-byte table entries: with v0.12's
bit-packed tables the split pays. Finer prev-magnitude
classes (3 or 4), 8 activity bands, same-channel previous
symbol and a direction split were all measured too and lost
to plain zero-vs-nonzero on real footage — almost all the
gain is in that one bit, and extra contexts eat it back in
table bytes. Same bench as v0.12 (median of 3, full method
and numbers in [BENCHMARKS.md](BENCHMARKS.md)):

| Clip | ZVX v0.12 → v0.13 | FFV1 | x264rgb lossless |
|------|--------------------|------|------------------|
| footage 1280x720x30 | 43.37% → **42.18% of raw (-2.7%)** | 35.23% | 56.59% |
| ball 320x240x60 | 1.17% → **1.00% (-14%)** | 15.13% | 1.04% |
| pan 1280x720x30 | 0.54% → **0.53% (-1.2%)** | 7.60% | 4.57% |
| noise 320x240x30 | 100.42% → **100.42%** | 110.96% | 100.29% |

On real footage the FFV1 gap narrowed from 1.23x to **1.20x**
and ZVX is now 0.75x the size of lossless x264rgb there;
on ball ZVX now also beats x264rgb (1.00% vs 1.04%).
FFV1 is still ahead on real footage, and still the honest
number to quote. Speed is unchanged within noise (footage
encode 8.55 s → 8.50 s, decode 4.61 s → 4.70 s on this VM;
the 48 decode tables are ~767 KiB per tile job, so decode
is the number to watch). The demo clip re-encodes to
68,806 bytes (was 79,152, -13%, container v8). All decodes
verified bit-exact.

## v0.14 results

Speed only, bitstream unchanged: every output is byte-identical
to v0.13 (verified on all four bench clips and the demo clip,
which re-encodes to the same 68,806 bytes). Profiling found the
real bug first: the motion-compensated plane cache held only
the last block visited, but raster order revisits each block on
16 consecutive pixel rows interleaved with its row neighbours —
so every inter block's 18x19 plane was rebuilt 16 times
(237M `mc_pixel` calls to decode the 30-frame footage clip;
~15M suffice). v0.14 caches the planes of the whole block row,
builds them through an in-frame fast path, inlines the YCoCg-R
transform, builds the decode rANS tables directly while parsing
the Exp-Golomb entries (no freq/cum arrays, no extra scans),
skips motion-search candidates the diamond walk already
evaluated, and checks the SAD early-abort once per row. Same
bench as v0.13 (median of 3, full method and numbers in
[BENCHMARKS.md](BENCHMARKS.md)):

| Clip | ZVX size (unchanged) | encode v0.13 → v0.14 | decode v0.13 → v0.14 |
|------|----------------------|----------------------|----------------------|
| footage 1280x720x30 | 42.18% of raw | 8.50 s → **5.71 s (-33%)** | 4.70 s → **2.70 s (-43%)** |
| pan 1280x720x30 | 0.53% | — → **2.59 s** | — → **1.25 s** |
| ball 320x240x60 | 1.00% | — → **0.43 s** | — → **0.32 s** |
| noise 320x240x30 | 100.42% | — → **0.50 s** | — → **0.06 s** |

Sizes are unchanged, so the honest headline stands: on real
footage ZVX is 1.20x FFV1 and 0.75x lossless x264rgb. The speed
gap to FFV1 on footage narrows to encode 5.71 s vs 2.27 s and
decode 2.70 s vs 2.20 s — decode is now close. All decodes
verified bit-exact.

## v0.15 results

Two changes, both measured first on the bench clips
(median of 3, all decodes bit-exact; full numbers in
[BENCHMARKS.md](BENCHMARKS.md)):

1. **Entropy-based mode decision.** The encoder used to code a
   block inter whenever its motion-compensated SAD beat the
   intra MED SAD. On noisy camera footage that picked inter
   for 41.5% of blocks — but the inter residual is the
   difference of two noisy frames, and its entropy is *higher*
   than intra's; SAD cannot see that coded size is dominated
   by how often the residual is exactly zero. v0.15 costs each
   block as `sum 256*log2(1+8|residual|)` in both the RGB and
   YCoCg domains (min wins, matching the per-tile transform
   choice) and picks the cheaper mode. Footage flips to 99.9%
   intra blocks. Per-block intra predictor selection
   (MED/W/N/AVG/GRAD/NE) was measured and rejected: the other
   predictors almost never produce exact-zero residuals, so
   they code far larger than their SAD suggests (AVG: similar
   SAD, +38% coded size on the footage keyframe). Larger
   motion-search ranges also measured worse.
2. **Bit-packed mode/MV section (container v9).** Predicted
   frames used to store 1 mode byte per block plus two MV
   varints per inter block — 70% of the whole pan file. v9
   packs modes to 1 bit/block and stores one bit per inter
   block for "MV equals the median-neighbour predictor", with
   zigzag diff varints only for the rest. The tile bitstream
   is unchanged from v8; v1-v8 files still decode.

| Clip | ZVX v0.14 → v0.15 | FFV1 | x264rgb | enc / dec v0.15 |
|------|-------------------|------|---------|-----------------|
| footage 1280x720x30 | 42.18% → **35.13%** of raw (-16.7%) | 35.23% | 56.59% | 6.29 s / 3.30 s |
| pan 1280x720x30 | 0.53% → **0.20%** (-63%) | 7.60% | 4.57% | 3.16 s / 1.42 s |
| ball 320x240x60 | 1.00% → **0.66%** (-33%) | 15.13% | 1.04% | 0.52 s / 0.30 s |
| noise 320x240x30 | 100.42% → **100.34%** | 110.96% | 100.29% | 0.70 s / 1.87 s |

On real footage ZVX is now 1.00x FFV1 (35.13% vs 35.23% of
raw — a hair smaller) and 0.62x lossless x264rgb. The honest
caveats: encode got slower (the entropy costing runs per
block; this bench run also hit host load on the shared-CPU
VM — FFV1's own footage times inflated from 2.27 s/2.20 s in
the v0.14 run to 3.92 s/5.67 s here, so cross-run time
comparisons are rough) and FFV1 still encodes footage
faster. Demo clip
re-encoded: 68,806 → 46,041 bytes.

## v0.16 results

Context/bias refinement, measured first with exact costing on
the v0.15 encoder's residuals (quantized cross-entropy plus
exact Exp-Golomb table bytes; baseline reproduced the real
files within 0.03%), then confirmed by the official bench
(median of 3, all decodes bit-exact; full numbers in
[BENCHMARKS.md](BENCHMARKS.md)). Container v10, 8-bit RGB;
v1-v9 files still decode.

1. **MED-branch contexts (60 tables).** Which MED branch fired
   (pred = min(W,N), max(W,N), or W+N-NW) turns out to be a
   strong context feature the earlier rounds had not tried:
   splitting low-activity intra contexts by branch, keeping
   the previous-symbol-zero split, and shrinking the now
   rarely used inter contexts to a 2-band model gives 60
   contexts. Finer previous-symbol classes, direction splits
   and finer activity bands were all measured and lost to
   table overhead, as in v0.11/v0.13.
2. **Mode-shift bias.** JPEG-LS-style mean bias correction was
   measured and rejected — it destroys P(residual = 0) and
   costs +4.6% on footage, the same failure as the AVG
   predictor. What works is shifting the prediction by +-1
   only when, in that (branch x sign(NE-N) x channel) context,
   residual +1 (or -1) has occurred more often than residual
   0 so far in the tile: on noisy content nothing shifts, on
   deterministic gradients the systematic +-1 is absorbed.

| Clip | ZVX v0.15 → v0.16 | FFV1 | x264rgb | enc / dec v0.16 |
|------|-------------------|------|---------|-----------------|
| footage 1280x720x30 | 35.13% → **34.24%** of raw (-2.6%) | 35.23% | 56.59% | 7.09 s / 4.40 s |
| pan 1280x720x30 | 0.20% → **0.09%** (-54%) | 7.60% | 4.57% | 3.22 s / 1.30 s |
| ball 320x240x60 | 0.66% → **0.39%** (-41%) | 15.13% | 1.04% | 0.59 s / 0.36 s |
| noise 320x240x30 | 100.34% → **100.34%** | 110.96% | 100.29% | 0.59 s / 0.07 s |

On real footage ZVX is now 0.97x FFV1 and 0.60x lossless
x264rgb. The honest caveat: speed. The mode-shift state is a
per-symbol serial dependency and there are 12 more tables per
tile; this run's footage encode/decode (7.09 s / 4.40 s vs
FFV1's 2.24 s / 2.39 s) is slower than the v0.15 run's, and
while shared-CPU host load makes cross-run times rough,
speed recovery is the obvious next target. Demo clip
re-encoded: 46,041 → 27,186 bytes (0.4% of raw).

## v0.17 results

Speed recovery, bitstream unchanged: output is byte-identical
to v0.16 on every bench clip and the demo clip (same sizes,
same sha256), so this release is purely encode/decode time.
Profile first (gprof, single thread): motion-search SAD,
tile residuals, the entropy mode decision and the rANS
encode loop were the hot spots. Changes, all exact:

1. **SSE2 SAD.** Integer motion search uses PSADBW row sums;
   half-pel uses `_mm_avg_epu8` (exactly `(a+b+1)/2`) and a
   16-bit widening for the diagonal case so `(a+b+c+d+2)/4`
   keeps its rounding (avg-of-avgs would not). Scalar
   fallback off x86-64.
2. **Interior neighbour fast paths.** Away from tile edges
   every neighbour exists, so encode/decode read them at
   fixed offsets and compute MED prediction, MED branch,
   activity, mode-shift index and the context base in one
   fused pass instead of the gating switch plus separate
   branch/sign/context computations per symbol.
3. **Split-domain entropy costing.** The mode decision costs
   one colour domain first (thread-local winner hint) and
   the second only until it cannot win / cannot come under
   the inter limit, instead of always paying for both.
4. **Packed streams and tables.** Symbols travel as
   `sym | ctx << 16`, counts and rANS freq/cum tables use a
   padded 1024 stride (`freq | cum << 13`, one load per
   symbol), renorm bytes are emitted backward so the final
   copy is a forward memcpy, frequency normalization scans
   only present symbols and does the increment adjustment
   in one exact step, and the mode-shift state is flat with
   cached shifts.

| Clip | ZVX size (unchanged) | enc v0.16 → v0.17 | dec v0.16 → v0.17 |
|------|----------------------|-------------------|-------------------|
| footage 1280x720x30 | 34.24% of raw | 7.09 s → **4.95 s** | 4.40 s → **3.50 s** |
| pan 1280x720x30 | 0.09% of raw | 3.22 s → **1.95 s** | 1.30 s → **1.21 s** |
| ball 320x240x60 | 0.39% of raw | 0.59 s → **0.43 s** | 0.36 s → **0.34 s** |
| noise 320x240x30 | 100.34% of raw | 0.59 s → **0.39 s** | 0.07 s → **0.05 s** |

Official bench, median of 3, all decodes bit-exact (full
numbers in [BENCHMARKS.md](BENCHMARKS.md)). Cross-run times
on this shared-CPU VM are rough, but the direction is
consistent across clips and single-thread runs (footage
encode ~8.8 s → ~5.9 s, decode ~4.9 s → ~4.7 s). FFV1 still
encodes/decodes footage faster (2.29 s / 2.13 s in the same
run). Demo clip re-encodes byte-identical (27,186 bytes).

## v0.18 results

Container v11, chosen by exact costing on the real encoder's
residuals (quantized cross-entropy + exact table bytes,
validated to 0.0003% on footage). Three stackable wins:

1. **Frame-pooled frequency tables.** Tiles no longer carry
   their own 60 tables; one set per colour transform present
   in the frame is shared by all tiles (tiles, parallelism
   and prediction edges unchanged). Tables were 525 KB of
   the footage file and 67% of pan tile payload: pooling
   alone is -0.58% footage, -30% pan tile payload.
2. **234-context scheme, chosen per frame.** Pooling makes
   richer contexts affordable: low/mid bands split by MED
   branch x sign(N-NW) x gradient size (234 contexts), exact-
   costed against the 60-context scheme per frame (60 wins
   on pan/ball, so they never regress). Pooling + 234 is
   -2.64% on footage.
3. **Four per-tile colour transforms.** RGB / YCoCg-R /
   Gdiff (G, R-G, B-G) / Rdiff (R, G-R, B-R), picked by a
   sampled gate (staggered stride-5 grid, histograms split
   by channel and intra/inter — the split is essential, a
   single histogram mispicks on channel-correlated content).
   Rdiff beats YCoCg-R on real footage. Exact costing of the
   top two was measured too: it cost +49% encode time for
   less size than the final sampled gate, so it was dropped.

Measured and rejected this cycle: run-length zero coding
(an early -8.4% was a costing flaw; corrected, it loses
everywhere), temporal predictors/contexts (noise makes the
previous frame a worse predictor), JPEG-LS gradient
contexts, adaptive arithmetic coding, larger tiles (pooling
gets the same saving without losing decode parallelism),
per-block transform choice (signaling kills it).

| Clip | ZVX v0.17 → v0.18 | FFV1 | x264rgb | enc / dec v0.18 |
|------|-------------------|------|---------|-----------------|
| footage 1280x720x30 | 34.24% → **32.98%** of raw (-3.7%) | 35.23% | 56.59% | 5.26 s / 3.33 s |
| pan 1280x720x30 | 0.09% → **0.08%** of raw (-15%) | 7.60% | 4.57% | 2.28 s / 1.36 s |
| ball 320x240x60 | 0.39% → **0.40%** of raw (+33 B) | 15.13% | 1.04% | 0.58 s / 0.31 s |
| noise 320x240x30 | 100.34% → **100.34%** | 110.96% | 100.29% | 0.50 s / 0.05 s |

Official bench, median of 3, all decodes bit-exact (full
numbers in [BENCHMARKS.md](BENCHMARKS.md)). On real footage
ZVX is now 0.94x FFV1 and 0.58x lossless x264rgb. Speed is
roughly held (footage enc 4.95 s → 5.26 s, dec 3.50 s →
3.33 s on this shared-CPU VM; FFV1 2.11 s / 2.21 s in the
same run) — the remaining gap is the next target. Demo clip
re-encoded with 0.18.0: 27,216 bytes (0.4% of raw; the demo
is a single tile, so pooling cannot help it). Container
v1-v10 files still decode.

## v0.19 results

Container v12: speed, at a tiny size cost. The rANS decoder
is a serial dependency chain — each symbol's state update
must finish before the next symbol can start — and profiling
put that chain at ~38% of decode time. Each tile now runs
**four interleaved rANS states**: symbol i (tile raster
order) is coded on lane i mod 4, each lane with its own
state, all four sharing one renorm byte stream (encode
processes symbols in global reverse order, so the decoder
reading forward gets each symbol's renorm bytes right after
decoding it). Contexts, tables, prediction and mode
decisions are unchanged from v0.18; the only size cost is
three extra 4-byte lane states per tile, partly absorbed by
renorm bytes the extra final states hold (~+10.5
bytes/tile measured). A microbenchmark of the isolated chain
showed -36% at 4 lanes; end-to-end decode gains are smaller
because prediction/context work is the rest of the loop.

| Clip | ZVX v0.18 → v0.19 | FFV1 | x264rgb | enc / dec v0.19 |
|------|-------------------|------|---------|-----------------|
| footage 1280x720x30 | 32.98% → **32.98%** of raw (+1,888 B) | 35.23% | 56.59% | 5.17 s / 3.05 s |
| pan 1280x720x30 | 0.08% → **0.08%** of raw (+1,907 B) | 7.60% | 4.57% | 1.99 s / 1.23 s |
| ball 320x240x60 | 0.40% → **0.40%** of raw (+630 B) | 15.13% | 1.04% | 0.63 s / 0.30 s |
| noise 320x240x30 | 100.34% → **100.34%** | 110.96% | 100.29% | 0.55 s / 0.07 s |

Official bench, median of 3, all decodes bit-exact (full
numbers in [BENCHMARKS.md](BENCHMARKS.md)). Footage decode
3.33 s → 3.05 s (-8%), encode 5.26 s → 5.17 s (within noise
on this shared-CPU VM; FFV1 2.12 s / 2.08 s in the same
run). Size is still 0.94x FFV1 and 0.58x lossless x264rgb
on real footage. Demo clip re-encoded with 0.19.0: 27,528
bytes (0.4% of raw). Container v1-v11 files still decode.

## v0.20 results

Speed only, bitstream unchanged: output is **byte-identical
to v0.19** on every bench clip and the demo clip, at any
thread count (container stays v12). Profiling showed the
encoder/decoder spending real time allocating and
page-faulting the same large scratch buffers every frame
(packed symbols, context counts, tile scratch, decode
tables — tens of MB per frame, ~58k minor faults encoding
the footage clip). Those buffers now live in a grow-only
per-thread scratch arena reused across frames (freed at
thread exit; nested calls and frames over ~2 Mpx fall back
to plain allocation, and large-frame decode keeps the old
per-tile allocation so memory limits behave as before).
Table passes walk only symbols that are actually present,
the 60/234 scheme costing keeps both normalized frequency
sets instead of recomputing the winner, and the rANS
encoder emits renorm bytes in place instead of through a
temporary buffer.

| Clip | ZVX size (unchanged) | FFV1 | x264rgb | enc / dec v0.20 bench |
|------|----------------------|------|---------|-----------------------|
| footage 1280x720x30 | **32.98%** of raw | 35.23% | 56.59% | 5.53 s / 3.81 s |
| pan 1280x720x30 | **0.08%** of raw | 7.60% | 4.57% | 2.75 s / 1.85 s |
| ball 320x240x60 | **0.40%** of raw | 15.13% | 1.04% | 0.59 s / 0.39 s |
| noise 320x240x30 | **100.34%** | 110.96% | 100.29% | 0.48 s / 0.08 s |

Official bench, median of 3, all decodes bit-exact (full
numbers in [BENCHMARKS.md](BENCHMARKS.md)); this run's
absolute times are inflated by host load (FFV1 also slowed
to 2.52 s / 2.71 s from 2.12 s / 2.08 s), so the speed
evidence is interleaved A/B against the v0.19 binaries:
footage single-thread encode -10%, decode -4%; ball
encode -29%, pan encode -10%, noise encode -18%
(default-thread footage was neutral within noise — tile
parallelism already hid much of the allocation cost on
this VM). Size is still 0.94x FFV1 and 0.58x lossless
x264rgb on real footage. Demo clip is unchanged (27,528
bytes, byte-identical re-encode). Container v1-v12 files
decode.

## v0.21 results

Speed only, bitstream unchanged: output is **byte-identical
to v0.20** on every bench clip and the demo clip, at any
thread count (container stays v12). Profiling showed the
serial pooling/scheme-costing was *not* the encode
bottleneck on this VM (about 1% of footage encode); the
biggest single cost after tile residuals was a separate
histogram pass re-reading every packed symbol (21.5% of
footage encode). That histogram is now fused into residual
generation, the inter flag and motion-compensation plane
are resolved once per block run instead of per pixel, the
raw-fallback cost is summed from the tile histogram instead
of a per-symbol pass (and the scheme-60 context remap moved
into the rANS loop), and exact scheme costing reuses its
present-symbol lists instead of rescanning alphabets
(including deriving the 60-context counts during the
234-context costing). Decode is unchanged apart from a
code-alignment pin.

| Clip | ZVX size (unchanged) | FFV1 | x264rgb | enc / dec v0.21 bench |
|------|----------------------|------|---------|-----------------------|
| footage 1280x720x30 | **32.98%** of raw | 35.23% | 56.59% | 3.57 s / 2.97 s |
| pan 1280x720x30 | **0.08%** of raw | 7.60% | 4.57% | 1.84 s / 1.20 s |
| ball 320x240x60 | **0.40%** of raw | 15.13% | 1.04% | 0.38 s / 0.31 s |
| noise 320x240x30 | **100.34%** | 110.96% | 100.29% | 0.39 s / 0.06 s |

Official bench, median of 3, all decodes bit-exact (full
numbers in [BENCHMARKS.md](BENCHMARKS.md); FFV1 2.24 s /
2.09 s in the same run). The speed evidence is interleaved
A/B against the v0.20 binaries, median of 5: footage
encode **-30%** single-thread and **-29%** at default
threads, pan encode -10%, ball encode -16% single-thread,
noise encode -21% single-thread; decode neutral within
noise. Size is still 0.94x FFV1 and 0.58x lossless x264rgb
on real footage. Demo clip is unchanged (27,528 bytes,
byte-identical re-encode). Container v1-v12 files decode.

## v0.22 results

Speed only, bitstream unchanged: output is **byte-identical
to v0.21** on every bench clip and the demo clip, at any
thread count (container stays v12). Profiling put tile
residual generation at about half of footage encode, with
the rANS encoder, motion search/block SAD, the transform
gate and mode decision behind it; decode was 98% one tile
loop. Changes: residual generation is templated on
transform/histogram mode with advancing pointers and
block-run tracking instead of per-pixel index arithmetic;
the rANS encoder unrolls four symbols at a time with the
lane states in locals; motion search computes block
geometry once for all candidates and the SSE2 SAD row sum
uses one shuffle/add instead of two extracts; the
transform gate no longer increments two histograms that
duplicate RGB channels; and decode dispatches per tile to
a loop specialised on the tile's mode mix (all-intra /
all-inter / sparse-inter / mixed) and context scheme, with
block-run MC-plane resolution in inter-heavy tiles.

| Clip | ZVX size (unchanged) | FFV1 | x264rgb | enc / dec v0.22 bench |
|------|----------------------|------|---------|-----------------------|
| footage 1280x720x30 | **32.98%** of raw | 35.23% | 56.59% | 3.52 s / 3.02 s |
| pan 1280x720x30 | **0.08%** of raw | 7.60% | 4.57% | 1.69 s / 1.03 s |
| ball 320x240x60 | **0.40%** of raw | 15.13% | 1.04% | 0.38 s / 0.26 s |
| noise 320x240x30 | **100.34%** | 110.96% | 100.29% | 0.30 s / 0.07 s |

Official bench, median of 3, all decodes bit-exact (full
numbers in [BENCHMARKS.md](BENCHMARKS.md); FFV1 2.21 s /
2.09 s in the same run). The speed evidence is interleaved
A/B against the v0.21 binaries, median of 5: single-thread
encode **-8%** footage, -8% pan, -13% ball, -25% noise;
single-thread decode -14% pan and -7% ball, footage decode
within a few percent either way across runs (the all-intra
decode loop is layout-sensitive on this VM); default-thread
encode -10% ball / -16% noise, pan decode -15%. Size is
still 0.94x FFV1 and 0.58x lossless x264rgb on real
footage. Demo clip is unchanged (27,528 bytes,
byte-identical re-encode). Container v1-v12 files decode.

## Benchmarks

Measured against FFV1 and lossless x264rgb (via ffmpeg) on
deterministic synthetic clips plus real camera footage; full
method and numbers in [BENCHMARKS.md](BENCHMARKS.md). Reproduce
them with:

```sh
python3 bench/run_bench.py
```

## Demo clip

`demo/gradient-ball.zvx` — a 320x240, 30-frame clip (gradient + moving
ball) encoded with ZVX. Decode it back to raw video and play it:

```sh
./build/zvxdec -o demo-out.raw demo/gradient-ball.zvx
ffmpeg -f rawvideo -pix_fmt rgb24 -s 320x240 -r 30 -i demo-out.raw \
       -c:v libx264 -pix_fmt yuv420p demo.mp4
```

Regenerate the clip with `python3 bench/gen_clip.py ball demo.raw`
(see `bench/`).

## Building

```sh
cmake -S . -B build
cmake --build build
ctest --test-dir build
```

Or with plain GCC:

```sh
gcc -std=c11 -O2 -Wall -Wextra -Iinclude -o build/zvxenc tools/zvxenc.c src/*.c -lm -lpthread
gcc -std=c11 -O2 -Wall -Wextra -Iinclude -o build/zvxdec tools/zvxdec.c src/*.c -lm -lpthread
gcc -std=c11 -O2 -Wall -Wextra -Iinclude -o build/zvxinfo tools/zvxinfo.c src/*.c -lm -lpthread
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
5. **v0.5** — benchmarks vs FFV1, demo clips, release polish, MIT
   license file (done)
6. **v0.6** — multithreaded encode (done)
7. **v0.7** — honest benchmarks: real camera footage (ParkJoy)
   + lossless x264rgb column (done)
8. **v0.8** — context-adaptive rANS (four per-tile tables by
   local activity), container v4 for 8-bit RGB; MED kept, GAP
   tried and rejected (done)
9. **v0.9** — faster encode/decode, bitstream unchanged
   (byte-identical output to v0.8; see v0.9 results above) (done)
10. **v0.10** — per-tile reversible YCoCg-R colour-transform
    selection, container v5 (done)
11. **v0.11** — 24-context rANS (activity x channel x
    intra/inter), container v6 (done)
12. **v0.12** — compressed frequency tables (Exp-Golomb
    bit-packed), container v7 (done)
13. **v0.13** — 48-context rANS (each v0.12 context split by
    previous-symbol-zero-or-not), container v8 (done)
14. **v0.14** — faster encode/decode, bitstream unchanged
    (byte-identical output to v0.13; MC plane row cache,
    direct decode-table build, motion-search visited skip;
    see v0.14 results above) (done)
15. **v0.15** — entropy-based intra/inter mode decision +
    bit-packed mode/MV section, container v9 (footage
    42.18% -> 35.13% of raw, now level with FFV1; pan -63%,
    ball -33%; see v0.15 results above) (done)
16. **v0.16** — MED-branch contexts (60 tables) + causal
    mode-shift bias, container v10 (footage 35.13% -> 34.24%
    of raw, 0.97x FFV1; pan -54%, ball -41%; see v0.16
    results above) (done)
17. **v0.17** — faster encode/decode, bitstream unchanged
    (byte-identical output to v0.16; SSE2 SAD, interior
    neighbour fast paths, split-domain entropy costing,
    packed symbol/rANS tables; footage enc 7.09 s -> 4.95 s,
    dec 4.40 s -> 3.50 s; see v0.17 results above) (done)
18. **v0.18** — frame-pooled frequency tables + per-frame
    60/234-context scheme + four per-tile colour transforms
    (RGB/YCoCg-R/Gdiff/Rdiff), container v11 (footage
    34.24% -> 32.98% of raw, 0.94x FFV1; pan -15%; see
    v0.18 results above) (done)
19. **v0.19** — interleaved 4-state rANS per tile (symbol i
    on lane i mod 4, one shared renorm byte stream),
    container v12 (footage decode 3.33 s -> 3.05 s, size
    +~10.5 bytes/tile; see v0.19 results above) (done)
20. **v0.20** — faster encode/decode, bitstream unchanged
    (byte-identical output to v0.19; per-thread scratch-arena
    reuse, present-symbol table passes, in-place rANS renorm
    emit; footage 1-thread enc -10% dec -4%, ball enc -29%;
    see v0.20 results above) (done)
21. **v0.21** — faster encode, bitstream unchanged
    (byte-identical output to v0.20; fused tile histogram,
    per-block-run MC plane resolution, histogram-summed
    raw-fallback cost, present-symbol costing passes;
    footage encode -30% single-thread / -29% default
    threads in interleaved A/B; see v0.21 results above)
    (done)
22. **v0.22** — faster encode/decode, bitstream unchanged
    (byte-identical output to v0.21; templated residual and
    decode loops, per-tile decode dispatch, unrolled rANS
    encoder, motion-search geometry hoist, gate histogram
    deduplication; single-thread encode -8% footage /
    -13% ball / -25% noise, pan decode -14% in interleaved
    A/B; see v0.22 results above) (done)
23. **v0.23** — next incremental release (scope set by the next
    cycle run; candidates in SPEC §9)

## Contributing

The spec lives in [SPEC.md](SPEC.md). Open questions are marked `[?]`
there — discussion and experiments welcome.
