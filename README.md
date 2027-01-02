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
| **Version** | v0.105 (container v45 with audio; v32/v3 video-only) |
| **Extension / magic** | `.zvx` / `ZVX1` |
| **Implementation** | C11, no dependencies |
| **License** | MIT |

## Features

- **Bit-exact, always.** Encode → decode round-trips are verified
  bit-exact by the test suite. Incompressible frames fall back to
  raw storage, so a frame never grows beyond its raw size.
- **Intra + inter prediction.** MED intra prediction (with
  a gradient-branch blend retuned per domain in v0.42:
  transformed tiles (13·AVG + 3·(W + N − NW) + 8)/16 plus
  NE/WW/NNE neighbour terms, hard-clamped to [min(W,N),
  max(W,N)]; RGB tiles the (3·AVG + W + N − NW + 1)/4
  blend plus neighbour terms, clamped to ±2) and
  motion-compensated inter prediction (16×16 blocks, diamond
  search, half-pel), with the per-block mode chosen by estimated
  coded size rather than SAD — the decision that matters on noisy
  footage.
- **Context-adaptive rANS entropy coding** with frame-pooled
  frequency tables and four interleaved decoder states per
  tile. Each frame picks, by exact costing, between the
  60/234-context structure and a flag/magnitude/sign/tail
  split whose contexts key on decoder-known neighbour
  residuals (the zero flag on the W/N/NN/NE/WW/NW zero
  pattern, sign/magnitude on the previous symbol's class) —
  the split wins on real footage, the old structure on
  smooth content where its tables would dominate. In the
  split mode each of the four streams (flag, magnitude,
  sign, tail) independently exact-costs a small set of
  context schemes per frame — splits by gradient/branch,
  channel-0 sign, current/previous magnitude class, the
  left/above neighbours' residual magnitude/sign class
  and (for the zero flag) checkerboard phase, which the
  zero-residual rate alternates with on 4:2:0-sourced
  RGB — signalled, with per-stream frequency-table
  quantization indices, in a 2-byte scheme/quant field,
  with the base scheme always included so a frame never
  costs more than the base set. The pooled frequency tables are stored as
  packed bitstreams (escape-min binary codes, magnitude
  bitmaps, derived last frequency) — cheap tables are
  what make the richer contexts pay, especially on
  textured content, where the left-neighbour schemes
  measured -16.7% on a synthetic texture clip. After the
  first frame the encoder hints the previous frame's winner
  (with a sampled check of the other mode and an exact
  backstop every 16 frames), so it stops paying to cost
  both structures on every frame.
- **Colour-transform selection** — each tile is coded in
  whichever of RGB, YCoCg-R, Gdiff or Rdiff estimates smallest,
  or the whole frame switches to the Ylift transform
  (G + ((R−G)+(B−G))/4, R−G, (B−G) − 85(R−G)/256 — the
  chroma-lift form) when the aggregated gate
  estimates say it wins — it does on real footage, where a
  per-tile five-way gate measured worse (split pooled table
  sets) and forced Ylift measured -0.56%.
- **Tiled and multithreaded.** Independent 512×512 tiles for
  parallel encode and decode; output is byte-identical at any
  thread count (`ZVX_THREADS`, 1–64).
- **HDR and alpha.** 10/12/16-bit samples and a transparency
  channel through the same lossless pipeline.
- **Complete container.** Lossless coded audio (exact-choice
  coded vs PCM per frame, never larger than PCM), seek index,
  chapters and metadata in one `.zvx` file.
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
| footage 1280×720×30 | **29.94%** | 35.23% | 56.59% | 9.07 / 3.67 | 2.20 / 2.21 |
| pan 1280×720×30 | **0.03%** | 7.60% | 4.57% | 2.33 / 0.88 | — |
| ball 320×240×60 | **0.22%** | 15.13% | 1.04% | 1.15 / 0.21 | — |
| noise 320×240×30 | **100.01%** | 110.96% | 100.29% | 2.53 / 0.05 | — |

On real footage ZVX is **0.85× the size of FFV1** and **0.53×
lossless x264rgb**. That was not always true: the first honest
measurement (v0.7) put ZVX at 61.44% of raw, 1.74× FFV1. Every
release since has been measured against that number, and the
benchmarks — including the losses — are published in full.
The v0.26 size win was not free: the new entropy structure
cost roughly +50% encode and +35% decode time on footage
vs v0.25 (interleaved A/B, median of 5). v0.27–v0.29
recover much of it — the previous-frame mode hint, compact
decode tables, SSE2 intra prediction and sampled-mode
symbol lists; v0.29 is smaller than v0.28 on footage
(-1.87%) and still faster (single-thread interleaved A/B:
encode -7%, decode -11% vs v0.28). v0.30 (packed table
bitstreams + richer exact-costed contexts) is smaller
again on every compressible clip — footage -1.14%, pan
-6.1%, ball -13.7% vs v0.29 — at roughly v0.29 speed.
v0.31 generalises the rich set into per-stream context
schemes exact-costed independently per frame: footage
-0.05% more (30.47% of raw), a synthetic texture clip
-16.7%, other bench clips unchanged — at a real speed
cost (interleaved A/B vs v0.30, median of 5: footage
encode +14% single-thread / +11% default threads,
decode +7-8%; byte-identical AVX2/SSSE3 speed work
merged in the same release recovered about half of
the encode regression the scheme costing introduced).
v0.32 was speed recovery with byte-identical output
(container stays v17): symbol-indexed class/context
tables and hoisted scheme state on encode, and on
decode the magnitude slot table is gone (coarse bucket
map + cumulative search over the 9-symbol alphabet;
old-mode tables get the same coarse treatment).
Interleaved A/B vs v0.31, median of 5: footage encode
-3.3% single-thread / -2.1% default, decode -6.3% /
-8.3%; ball decode -3.0%, pan encode +1.3% (layout
sensitivity, disclosed).
v0.33 continues the speed recovery, still byte-identical
(container stays v17): magnitude class tables in the
all-intra emit path and a combined left-neighbour feature
table on encode; state-maintained residual classes and
scheme-specialized Ylift decode loops on decode.
Interleaved A/B vs v0.32, median of 5: footage encode
-7.2% single-thread / -5.6% default, decode -8.6% /
-5.5%; texture encode -3.4%, decode -11.1% single-thread;
ball encode +1.3% (layout sensitivity, disclosed).
v0.34 is size work again (container v18): a fourth
exact-costed context scheme for the flag/sign/magnitude
streams (neighbour-residual features the predictor does
not already use — sign split by the residual two rows
up, flag/magnitude by left/above magnitude classes),
retuned table Exp-Golomb orders (binary EG9, magnitude
EG8), two gradient-branch predictor terms, cross-channel
residual prediction on Ylift intra pixels, and a larger
intra/inter mode-decision lambda. Footage -0.35%
(30.47% -> 30.36% of raw), pan -1.3%, ball -0.8%, demo
-0.7%, a synthetic texture clip -4.0%, noise unchanged;
no bench clip regresses. The price is speed: interleaved
A/B vs v0.33, median of 5, footage encode +10% / decode
+4% (default threads) — exact-costing the fourth scheme
per frame is the main cost, and recovering it is the
obvious next speed pass. (Bench times in the table are
from a loaded VM run; the A/B ratios are the speed
evidence.)
v0.35 is the speed-recovery pass for that cost, still
byte-identical (container stays v18): a rewritten exact
scheme-costing path with parallel per-stream costing,
neighbour features computed once in phase A and consumed
by phase B, AVX2 motion SAD and forward transform on
encode; packed neighbour-feature bytes and early
magnitude/sign context derivation on decode.
Interleaved A/B vs v0.34, median of 5: footage encode
-5.6% single-thread / -2.2% default threads, decode
-5.6% / -4.0%; pan roughly neutral; ball encode +3.2%
single-thread (disclosed — small-frame feature traffic).
Closing the remaining speed gap vs FFV1 is ongoing work.
v0.36 is size work again (container v19), from two
parallel tracks merged into one release: a fifth
exact-costed context scheme per stream (flag split by
checkerboard phase, sign by NN-sign × W-sign, magnitude
by wmag7 × nmag3, tail by grad × nmag5) with per-frame
exact-costed frequency-table quantization, plus an
entropy-coded mode/MV section (adaptive arithmetic
coding of modes/same-bits/MV differences, written only
when strictly smaller than the raw bitmaps), a retuned
Ylift cross-channel coefficient and a per-frame
tile-edge neighbour rule. Footage -0.69% (30.36% ->
30.15% of raw), pan -50% (the mode/MV section was half
the file), ball -9.8%, demo -9.9%, a synthetic texture
clip -2.0%, noise -0.07%; no bench clip regresses. The
price is encode speed: interleaved A/B vs v0.35, median
of 5, footage encode +21% default threads /
+20% single-thread, decode +4% default / neutral
single-thread — histogramming and exact-costing the
fifth scheme per frame is the main cost, and recovering
it is the obvious next speed pass.
v0.37 is that speed-recovery pass, byte-identical
(container stays v19): the scheme histograms no longer
store arrays that are exact summations of others (they
are derived when costing; per-nonzero-symbol histogram
increments drop from 8 to 6), exact scheme costing
gains a reciprocal-multiply division, hoisted binary
candidates and an exact early abort for schemes that
can no longer win, and decode stores only the
neighbour-feature fields the frame's schemes actually
read, with the checkerboard phase kept as state.
Interleaved A/B vs v0.36, median of 5: footage encode
-6.0% single-thread / -1.5% default threads, decode
-3.1% / -2.0%; sizes byte-identical on every clip
(footage still 30.15% of raw, 0.86x FFV1). That claws
back only part of the v0.36 encode regression — the
remaining scheme-histogramming cost is structural.
v0.38 is size work (container v20): a sixth exact-costed
context scheme per stream (flag hi rows split by wmag5,
magnitude by wmag7 × nemag3, sign split by mag>=8, tail
by nmag5 × wmag5), every frequency-table quantization
index exact-costed (sign shifts {0,3,5,6}, tail {0,1,2}
newly quantized), old-mode table quantization (shifts
{0,1,2}) exact-costed jointly with the 60/234 scheme
choice, trimmed tile/stream signalling (1-byte tile
header, uvarint lengths, tail length derived), and an
encoder-only keyframe flip for (near-)all-intra predicted
frames. Footage -0.03% (30.15% -> 30.14% of raw), pan
-7.7%, ball -6.3%, demo -6.2%, texture -0.5%, noise
-0.004%; no bench clip regresses. The price is encode speed again: interleaved A/B vs
v0.37, median of 5, footage encode +21% single-thread /
+30% default threads, ball encode +32% / +35%, pan
+5% / +12%; decode neutral to slightly faster —
histogramming and exact-costing a sixth scheme, four
quantization indices and the old-mode quant shifts per
frame is the main cost, and recovering it is the obvious
next speed pass.
v0.39 is that speed-recovery pass, byte-identical
(container stays v20): the scheme histograms store only
non-derivable unions (flag4/flag5 share lo rows plus one
hi union, all six sign schemes derive from one mega
union, tail0/1/2 derive from tail3 — per-tile histogram
597,426 -> 479,934 u32), the exact scheme-costing abort
now applies to every single-transform frame (exact and
sampled costing, with bit-length bucket abort order for
the magnitude stream), old-mode (scheme, quant)
candidates abort against the best completed candidate,
and decode gains AVX2-target clones of the specialised
Ylift loops plus an equivalent OR-form pixel range
check. Interleaved A/B vs v0.38, median of 5 CPU:
footage encode -7.7% single-thread / -5.7% default
threads, decode -4.0% / -3.4%; ball encode -17% / -20%,
pan encode -5.7% / -10%, noise encode roughly neutral;
sizes byte-identical on every clip (footage still
30.14% of raw, 0.86x FFV1, 0.53x x264rgb).
It also fixes a
pre-existing bug (latent since the v0.34 cross-channel
term, common since its v0.36 retune): on correlated
noise the Ylift cross term and the unclamped gradient
predictor could push an intra residual past the entropy
alphabet, corrupting the histogram — small frames
encoded to undecodable files, larger ones failed with
ERR_BUFFER. Intra residuals are now wrapped modulo the
alphabet size and unwrapped on decode (a no-op for every
previously valid pixel, so bench output is unchanged);
a correlated-noise regression test covers it.
v0.105 is speed recovery only, bitstream unchanged, every
output byte-identical to v0.104 (containers stay v45 with
audio, v32/v3 video-only, payload v19 unchanged; bench sizes
unchanged, footage 24,831,859 bytes, 29.94% of raw, 0.85x
FFV1; audio suite level 21 5,629,524 bytes, level 20
5,640,656 bytes, unchanged). Audio: single-add shared
accumulators in the fused-costing walks (the shared
ideal-length term is added once, the second accumulator
materialised only where read) plus an AVX-512 residual
zigzag in the histogram prune (runtime-gated on
AVX-512F+DQ, other CPUs run the v0.104 scalar form);
level-21 encode 0.9821x v0.104 total paired same-binary
toggle over 4 rounds (per-signal 0.9002-0.9928, rock
1.0146 disclosed; A/A 0.9960 on a contended host; level
20 0.9799x over 2 rounds, piano24 1.0099 disclosed),
byte-identical at all levels 0-21, decode untouched.
Video: no speed change shipped -- a phase-split mag
union (texture/footage encode CPU 1.0435/1.0488) and
mag/sign histogram dimension reorders (mixed, within
noise) were measured and rejected.
v0.104 is speed recovery only, bitstream unchanged, every
output byte-identical to v0.103 (containers stay v45 with
audio, v32/v3 video-only, payload v19 unchanged; bench sizes
unchanged, footage 24,831,859 bytes, 29.94% of raw, 0.85x
FFV1; audio suite level 21 5,629,524 bytes, level 20
5,640,656 bytes, unchanged). Audio: AVX-512 forms of the
candidate proxy and the weighted-coupling proxy scans
(runtime-gated on AVX-512F+DQ+FMA / AVX-512F, other CPUs run
the v0.103 AVX2 forms) plus an unrolled 3-variant inner loop
in the histogram prune; level-21 encode 0.9825x v0.103 total
paired same-binary toggle over 4 rounds (per-signal
0.9694-0.9926, none regressed; A/A 0.9900 on a contended
host; level 20 0.9765x over 2 rounds, none regressed),
byte-identical at all levels 0-21, decode untouched. Video:
no speed change shipped -- a one-pass sampled gate, packed
feature-row derivation and base-indexed feature rows were
measured within noise or slower (texture/footage encode CPU
up to 1.0126/1.0115) and rejected. Both pre-existing UBSan
pointer-arithmetic reports from the v0.103 review are fixed
byte-identically: the audio LPC-sums tail subscript and the
video old-mode NULL+offset table pointer (the latter proven
with a sanitizer build that aborts on v0.103 and runs clean
on v0.104).
v0.103 is speed recovery only, bitstream unchanged, every
output byte-identical to v0.102 (containers stay v45 with
audio, v32/v3 video-only, payload v19 unchanged; bench sizes
unchanged, footage 24,831,859 bytes, 29.94% of raw, 0.85x
FFV1; audio suite level 21 5,629,524 bytes, level 20
5,640,656 bytes, unchanged). Audio: compile-time-specialised
fused-costing clones (the pair/quad/segmented-pair costing
walks instantiated with their sharing flags as constants, so
the dead sharing paths and per-bit branches are eliminated)
plus per-mode noinline encode/cost loop functions split out
of the combined adaptive loops; level-21 encode 0.9760x
v0.102 total paired same-binary toggle over 4 rounds (A/A
1.0034; speech16 1.0534 on the shortest run disclosed as
noise, its A/A 1.2108; level 20 0.9856x over 2 rounds, rock
1.0268 and speech stereo 1.0189 disclosed), byte-identical
at all levels 0-21, decode untouched. Video: sampled-gate
kind-skip (single-mode tiles zero and scan only the
intra/inter histogram kind they actually sample; mixed tiles
keep the full path) plus a branchless mask-arithmetic range
update in the adaptive flag/sign decode steps, the decode
mirror of the v0.100 encode form, byte-identical; same-binary
encode CPU t1 footage 0.9899, texture 0.9908 (default threads
0.9849), pan 0.9971, ball 0.9844, noise 0.9807 (A/A texture
0.9986); decode harness (encode + 4 decodes, so diluted)
texture t1 0.9590 (~0.93 decode-only implied), footage
0.9911, noise 1.0118 on short runs disclosed. Packed byte
feature rows, counts-split, finer abort-check granularity and
a uint16 log table were measured slower and rejected.
v0.102 is speed recovery only, bitstream unchanged, every
output byte-identical to v0.101 (containers stay v45 with
audio, v32/v3 video-only, payload v19 unchanged; bench sizes
unchanged, footage 24,831,859 bytes, 29.94% of raw, 0.85x
FFV1; audio suite level 21 5,629,524 bytes, level 20
5,640,656 bytes, unchanged). Audio: packed PDEP histograms
in the four Rice-costing histogram loops (four 16-bit
counters per 64-bit word, flushed every 256 residuals;
BMI2-gated with v0.101 fallback, decoder untouched);
level-21 encode 0.9874x v0.101 total paired same-binary
toggle (per-signal 0.9776-0.9993, none regressed; level 20
0.9803x, A/A 0.9977), byte-identical at all levels 0-21.
AMD Zen1/Zen2 (family 0x17), where PDEP is
microcoded, are gated off and keep the v0.101 path.
Video: linear-form nonzero-symbol histogram indices
in new_mode_emit (flag increments keep the nested form;
full-linear measured footage +1.4% and rejected) plus
adaptive-trial trims (branchless range update in the
separate sign/flag impls, multiply-free parent contexts
for sign schemes 3/7/8), byte-identical; same-binary
encode CPU pan 0.9886, footage 0.9947 (linear) / 0.9899
(adaptive trims), texture ~1.00, ball 1.0001, noise 1.0054
disclosed (host contended, A/A 1.0093, so ~1% effects are
directional); decode untouched.
v0.101 is speed recovery only, bitstream unchanged, every
output byte-identical to v0.100 (containers stay v45 with
audio, v32/v3 video-only, payload v19 unchanged; bench sizes
unchanged, footage 24,831,859 bytes, 29.94% of raw, 0.85x
FFV1; audio suite level 21 5,629,524 bytes, level 20
5,640,656 bytes, unchanged). Audio: shared context states
in fused costing walks (pc<7 rows of pc7+pc11 pairs stepped
once for both modes, extending v0.99 parent sharing);
level-21 encode 0.9148x v0.100 total paired same-binary
toggle (per-signal 0.8624-0.9910, piano24 1.0094 disclosed;
level 20 0.9181x, A/A 0.9957), byte-identical at all levels
0-21, decode untouched. Video: fused-encode prefetch
distance 24 -> 48 symbols (scalar and AVX2 copies in sync),
byte-identical; same-binary encode CPU texture 0.9901 /
footage 0.9903 single-thread, texture default 0.9736,
noise 0.9807, ball 0.9963, pan 1.0058 single-thread
disclosed; decode untouched. Packed class table,
branchless fad/sad, adaptive prefetch and histogram
prefetch were measured slower and rejected.
v0.100 is speed recovery only, bitstream unchanged, every
output byte-identical to v0.99 (containers stay v45 with
audio, v32/v3 video-only, payload v19 unchanged; bench sizes
unchanged, footage 24,831,859 bytes, 29.94% of raw, 0.85x
FFV1; audio suite level 21 5,629,524 bytes, level 20
5,640,656 bytes, unchanged). Audio: AVX-512 forms of the
three pitch proxy walks (runtime-gated on AVX-512F+DQ+CD,
v0.99 scalar walks as fallback on other CPUs);
level-21 encode 0.8850x v0.99 total paired same-binary
toggle (per-signal 0.7475-0.9788, none regressed; level 20
0.8864x, none regressed; A/A control 0.9876), byte-identical
at all levels 0-21, decode untouched. Video: branchless
mask-arithmetic adaptive range update in the flag/sign
streams plus always_inline scheme-context helpers,
byte-identical; same-binary encode CPU texture 0.9947 /
footage 0.9946 single-thread, texture default 0.9873,
footage default 0.9706, ball 0.9976, pan 1.0079 and noise
1.0013 single-thread disclosed; decode untouched.
Table_norm fusion, snap dominant-term cache, small-row
block winners and AVX-512 present-scan were measured
slower or mixed and rejected.
v0.99 is speed recovery only, bitstream unchanged, every
output byte-identical to v0.98 (containers stay v45 with
audio, v32/v3 video-only, payload v19 unchanged; bench sizes
unchanged, footage 24,831,859 bytes, 29.94% of raw, 0.85x
FFV1; audio suite level 21 5,629,524 bytes, level 20
5,640,656 bytes, unchanged). Audio: pc<7 flag/sign parent
sharing in the fused costing walks, unrolled pitch proxy
walks, and a pending==0 fast emit in the arithmetic coder;
level-21 encode 0.9776x v0.98 total paired same-binary
toggle (per-signal 0.9514-0.9977, rock 1.0101 and speech16
1.0177 on the shortest runs disclosed; level 20 0.9624x,
none regressed; A/A control 1.0054), byte-identical at
all levels 0-21, decode untouched. Video: dominant-symbol
snap terms cached per row, snap candidate loop unrolled
by 2, and gap Exp-Golomb length from a table in table_norm
(scalar and AVX2 copies in sync), byte-identical;
same-binary encode CPU texture 0.9852 / footage 0.9891
single-thread, footage default 0.9902, pan 0.9749, ball
0.9783, noise 0.9782; decode untouched. Lazy runner-up
shield and wide-row batched swaps were measured slower
and rejected.
v0.98 is speed recovery only, bitstream unchanged, every
output byte-identical to v0.97 (containers stay v45 with
audio, v32/v3 video-only, payload v19 unchanged; bench sizes
unchanged, footage 24,831,859 bytes, 29.94% of raw, 0.85x
FFV1; audio suite level 21 5,629,524 bytes, level 20
5,640,656 bytes, unchanged). Audio: pitch fast paths
(exact integer proxy walks + AVX-512 dot) enabled for every
coupling instead of only coupling >= 12, register-resident
costing accumulators in the fused costing walks, and
branchless histogram adds; level-21 encode 0.9507x v0.97
total paired same-binary toggle (per-signal 0.8558-0.9733,
none regressed; level 20 0.9685x, music 1.0172 in two
rounds disclosed; A/A control 1.0004), byte-identical at
all levels 0-21, decode untouched. Video: batched-swap
other-marginals in exact_cost always exact via a masked
4-way max/min reduction instead of the early-exit scan
(scalar and AVX2 copies in sync), byte-identical;
same-binary encode CPU texture 0.9761 / footage 0.9878
single-thread, footage default 0.9679; pan/ball/noise
neutral within noise disclosed; decode untouched. Snap
candidate bounds and 4-way winner scans were measured
slower and rejected.
v0.97 is speed recovery only, bitstream unchanged, every
output byte-identical to v0.96 (containers stay v45 with
audio, v32/v3 video-only, payload v19 unchanged; bench sizes
unchanged, footage 24,831,859 bytes, 29.94% of raw, 0.85x
FFV1; audio suite level 21 5,629,524 bytes, level 20
5,640,656 bytes, unchanged). Audio: register-blocked LPC
prediction sums (the four AVX2/FMA memory-resident sums[256]
loops share one helper keeping 16 accumulators in registers;
per-element FMA sequence identical, sums exact integers in
double) plus AVX2 cand_proxy_lim for LPC candidates
(reversed-coefficient dot product, identical scores/abort
points); level-21 encode 0.9825x v0.96 total paired
same-binary toggle (per-signal 0.9755 electronic to 0.9987
piano 24-bit / 0.9992 speech 16-bit near-neutral disclosed,
none regressed in aggregate; level 20 0.9945x; A/A control
1.0042), byte-identical at all levels 0-21, decode
untouched. An AVX-512 LPC-sum form won an isolated
microbench but was slower in situ and was rejected. Video:
binary-row split candidates materialised lazily into one
streamed struct array plus boundary-snap delta hoist
(scalar and AVX2 copies in sync), byte-identical;
same-binary encode CPU texture 0.9688 / footage 0.9927
single-thread (footage default 0.9894, pan 0.9975), ball
1.0103 disclosed; decode untouched. A small-row top-2 swap
cache was measured no-gain (texture 1.0025) and rejected.
v0.96 is speed recovery only, bitstream unchanged, every
output byte-identical to v0.95 (containers stay v45 with
audio, v32/v3 video-only, payload v19 unchanged; bench sizes
unchanged, footage 24,831,859 bytes, 29.94% of raw, 0.85x
FFV1; audio suite level 21 5,629,524 bytes, level 20
5,640,656 bytes, unchanged). Audio: shared parent banks in
fused costing (modes 4-7 share the parent-context update
rule, so cost_quad4576, the fused pairs and cost_seg_pair47
step one shared bank per coded bit; intervals, abort points
and results identical by construction); level-21 encode
0.9416x v0.95 total paired same-binary toggle (per-signal
0.9235 live-room to 0.9768 ambient, none regressed; level 20
0.9366x; A/A control 0.9973), byte-identical at all levels
0-21, decode untouched. Video: center-first binary-row
split search (the part prune skips far fstar candidates, tie
rule preserved) plus wide-row swap runner-up from cached
block winners (scalar and AVX2 copies in sync),
byte-identical; same-binary encode CPU texture 0.9862
single-thread, footage neutral disclosed (0.9998-1.0057
within A/A drift), pan 1.0085 / ball 1.0036 disclosed;
decode untouched. A 2-way binary memo was measured slower
(texture 1.0126) and rejected.
v0.95 adds encoder-only audio level 21, no format change
(container stays v45 with audio, payload v19 unchanged, v32/v3
video-only; levels 0-20 byte-identical, earlier decoders read
level-21 payloads unchanged). Audio: the four extra LPC
candidates are selected from a widened analysis pool (orders
12/16/20/24/32/40/48/56/64, shifts 12/13/14 for every order,
Blackman window added; same 1.01 proxy gate and selection).
Suite level 21 5,629,524 bytes vs level 20 5,640,656
(-11,132, -0.197%: piano 24-bit -9,517, ambient -1,094, music
-325, live-room -270, speech 16-bit -35, speech stereo -21,
rock unchanged, electronic +130 disclosed); encode 1.060x
level 20 paired same-binary (A/A control 1.0025), decode
unchanged. No-regress is empirical, not proven (the widened
pool can displace a level-20 candidate; electronic +130 bytes
on the suite). Video: fused exact_cost passes (opt-row copy +
dominant scan + eval_ver clear; gain/loss build + block-winner
init; winning-row copy + quant shift + memo store; scalar and
AVX2 copies in sync), byte-identical (footage 24,831,859
bytes, 29.94% of raw, 0.85x FFV1); same-binary encode CPU
footage 0.9829 single-thread / 0.9828 default threads (A/A
control 0.9896), texture 0.9759 single-thread, pan/ball
neutral disclosed; decode untouched. Snap bound-break pruning
was measured slower (texture 1.046) and rejected.
v0.94 is speed recovery only, bitstream unchanged, every output
byte-identical to v0.93 (containers stay v45 with audio, v32/v3
video-only, payload v19 unchanged; bench sizes unchanged, footage
24,831,859 bytes, 29.94% of raw, 0.85x FFV1; audio suite level 20
5,640,656 bytes unchanged). Audio: mode-14 segmented-pitch pc11
interval parking (pass 0 costs ctx 4 + ctx 7 in one walk and parks
the proven ctx-7 interval; the pass-20 trial skips or reuses it),
gated level >= 18, mono/stereo only; level-20 encode 0.981x,
level 19 0.977x, level 18 0.983x v0.93 paired same-binary toggle
(A/A control 1.000; per-signal level 20: ambient 0.954, live-room
0.967, rock 0.973, electronic 0.987, piano 24-bit 0.988, music
0.989, speech stereo 0.991, speech 16-bit mono 1.003 disclosed as
neutral), byte-identical at all levels 0-20, decode untouched.
Video: exact_cost batched-swap other-marginals single-slot cache
(exact/blocked slot per row, early-exit scan with the threshold
test on new extrema only; scalar and AVX2 copies in sync),
byte-identical; same-binary toggle encode CPU footage 0.9825
single-thread / 0.9782 default threads (A/A control 0.9946),
texture 0.9810 / 0.9582, pan 0.9932, ball 1.0072 single-thread
disclosed (may regress slightly), noise 0.9996 neutral; decode
untouched.
v0.93 is speed recovery only, bitstream unchanged, every output
byte-identical to v0.92 (containers stay v45 with audio, v32/v3
video-only, payload v19 unchanged; bench sizes unchanged, footage
24,831,859 bytes, 29.94% of raw, 0.85x FFV1; audio suite level 20
5,640,656 bytes unchanged). Audio: pitch pc11 interval parking plus
4-way fused plain costing (modes 4+5+7+6 costed in one residual
walk), gated to level >= 18 with a loose win bound, mono/stereo
only; level-20 encode 0.912x, level 19 0.941x, level 18 0.943x
v0.92 paired same-binary toggle (A/A control 1.001; per-signal
level 20: music 0.882, electronic 0.889, speech stereo 0.902,
speech 16-bit 0.910, live-room 0.924, ambient 0.925, piano 24-bit
0.975, rock 1.015 disclosed), byte-identical at all levels 0-20,
decode untouched. This recovers most of the level-20 premium
(derived level-20/level-19 ~1.09x, was 1.129x). Video: exact_cost
batched-swap step check halved (two marginals per step via the
loss[f] == gain[f-1] identity, plus pre-scan necessary-condition
gates), byte-identical; same-binary toggle footage encode
0.987-0.993 single-thread / 0.960 default threads, pan 0.988,
ball 0.981, texture 1.027 single-thread disclosed -- the solid
claim is ~0.7-1.2% footage encode CPU; cross-binary layout
effects flip pan/ball/texture and texture may regress slightly.
Tail/old batched swaps, snap right-break and a bigger off-TLS
memo were measured and rejected.
v0.92 is an encoder-only audio level 20 plus byte-identical video
encode speed, no format change: the container stays v45 with audio
(payload v19 unchanged), v32/v3 video-only, so earlier decoders read
level-20 payloads unchanged and levels 0-19 are byte-identical to
v0.91; video bench sizes unchanged (footage 24,831,859 bytes, 29.94%
of raw, 0.85x FFV1). Audio: level 20 trials a fourth extra LPC
predictor candidate (pool 3 -> 4) at the unchanged 1.01 proxy gate,
with doubled trial-cache caps at level 20 only (adaptive 512 -> 1024,
pitch 1024 -> 2048; at the old caps the extra trials could fill the
adaptive cache before pass 20 and lose a level-19 winner -- measured
+1 byte on one suite frame, fixed by the doubled caps). Suite level
20 is 5,640,656 bytes vs level 19 5,640,825 (-169, -0.0030%):
electronic -71, music -69, speech stereo -15, live-room -14, rest
unchanged (piano 24-bit unchanged, ~0.930x FLAC-12 derived);
level-20 encode 1.129x level 19 paired (per-signal 1.006-1.169,
A/A control 0.993) disclosed -- a thin trade at the opt-in top
level; decode neutral (decoder untouched). Pool 5 / gate 1.03 was
measured and rejected (same gain at 1.299x encode; gate-only gained
zero). No-regress for the widened pool is empirical (208/208 suite
frames and all differentials show none), not proven by construction.
Video: exact_cost 2-way magnitude memo (8192 sets x 2 ways LRU, same
TLS size; single-symbol rows now stored) plus batched multi-unit
swaps for small rows when every intermediate step provably re-chooses
the same pair, byte-identical; same-binary paired encode CPU footage
0.984x single-thread / 0.959x default threads, texture 0.963x
single-thread (A/A footage 1.014/0.999; pan 1.007x disclosed on the
earlier build). Snap-skip beyond fs==1 was measured dead (~2% of
evals) and not shipped.
v0.91 is speed recovery only, bitstream unchanged, every output
byte-identical to v0.90 (containers stay v45 with audio, v32/v3
video-only; bench sizes unchanged, footage 24,831,859 bytes, 29.94%
of raw, 0.85x FFV1). Audio: the exact trial-result caches are
enlarged (adaptive 64 -> 512 entries, pitch 256 -> 1024, scaled
down on huge frames to bound retained bytes) — at level 19 a stereo
frame runs 16 couplings x up to 8 inner modes x 2 passes, the old
caps filled during the plain couplings, and every weighted/FIR/
segmented coupling then re-costed and re-encoded substreams whose
exact length was already known. Entries are exact for their key and
selection is interval-first exact whether recomputed or recalled,
so output is byte-identical at every level; level-19 encode 0.860x
v0.90 total paired (3-frame suite slices, per-signal 0.806 piano
24-bit to 0.994 mono neutral disclosed, no regressions; same-binary
toggle A/B 0.867x, A/A control 1.007), sizes unchanged, decode
untouched. Video: an exact_cost bundle in codec23 (memo parameters
hoisted out of the row loop, a proven fs==1 snap-skip bound,
incremental swap winners with tie-exact rescan, memo-slot prefetch
lookahead), byte-identical; same-binary paired encode CPU footage
0.992x single-thread / 0.977x default threads (texture 0.992x is
within its A/A drift, disclosed; the claim rests on footage).
v0.90 is an encoder-only audio level 19, no format change: the
container stays v45 with audio (payload v19 unchanged; modes
18/19/20 already defined), v32/v3 video-only, so earlier decoders
read level-19 payloads unchanged and levels 0-18 are byte-identical
to v0.89; video bench sizes unchanged (footage 24,831,859 bytes,
29.94% of raw, 0.85x FFV1). Audio: the FIR weighted-coupling proxy
trial gate drops from 1024/2048 to 256/512 units at level 19 (the
first-difference proxy underestimates some finished gains),
exact-chosen against the level-18 result so no frame regresses. On
the audio suite, same-build (-O3 -march=native) level 19 is
5,640,825 bytes vs level 18 5,642,478 (-1,653, -0.029%; the
level-18 same-build total differs from the 5,646,424 quoted for
v0.88/v0.89 by a build/FMA difference on piano 24-bit, so the delta
is the same-build one): piano 24-bit -1,532 (-0.176%, ~0.930x
FLAC-12 derived), live-room -99, music -22, rest unchanged.
Level-19 encode 1.131x level 18 total paired same-binary (6-frame
suite slices, per-signal 0.96-1.50, ambient 1.50 for zero gain
there) disclosed; decode neutral (0.986x, noise; decoder
untouched). Video unchanged (serial-chain loop restructuring
measured within A/A noise and rejected; sub-modes 8/12 trialled in
pass 20 gained zero everywhere and were not shipped).
v0.89 is speed recovery only, bitstream unchanged, every output
byte-identical to v0.88 (containers stay v45 with audio, v32/v3
video-only; bench sizes unchanged, footage 24,831,859 bytes, 29.94%
of raw, 0.85x FFV1). Audio: level-18 encode cost recovery — the
pc11 (mode 20) trial costing is fused into the level-17 trial
costing: plain mode 4/5 costing also costs its pc11 counterpart
(mode 7/6) in the same residual walk, segmented-adaptive mode 11
costing likewise parks its pc11 variant, and the proven intervals
are reused by the pass-20 exact-choice selection, so selection and
output are byte-identical at every level; level-18 encode 0.919x
v0.88 total paired same-binary (95.96 vs 104.37 CPU-s on 6-frame
suite slices, per-signal 0.905-0.968, all eight signals faster),
level-18/level-17 encode ratio ~1.70x derived (was 1.855x), sizes
unchanged (suite level 18 5,646,424 bytes); decode unchanged.
Video unchanged (tile histogram coalescing and bound-ordered
scheme costing measured and rejected).
v0.88 adds container v45 for streams with audio (v1-v44 files still decode bit-exact): audio payload v19 at encode level 18, exact-chosen per frame against payload v18 and older, so no audio frame regresses and levels 0-17 are byte-identical to v0.87 (container v45 for streams with audio; video-only files stay v32 8-bit RGB / v3 HDR/alpha, byte-identical). Entropy mode 20 is an extended-header form -- byte 0 = 0x40 | coupling, byte 1 = 20, byte 2 = sub-mode -- over the existing adaptive sub-modes 4/5/8/11/12/13/14/16 plain and 15/17/18/19 weighted (weighted inner modes 4/5/8/11/12/13/14/16), with every adaptive context bank widened to pc = min(bitlen(|prev residual|), 11) instead of 7 (context mode 6 = mode-5 layout, 2434 contexts; context mode 7 = mode-4 layout, 1630 contexts), separating the large-residual regime the pc cap of 7 merged; older decoders reject the extended header's reserved bits. The encoder trials sub-modes 4/5/11/13/14/16 plain and 15/17/18/19 weighted (inner 4/11/13/5/14/16; sub-modes 8/12 are defined in the format and decoder but not trialled) in a second pass after the level-17 trials. On the audio suite vs level 17: rock -6,030 bytes (-1.753%), piano 24-bit -3,555 bytes (-0.405%, ~0.936x FLAC-12 derived), speech stereo -362, live-room -9, electronic -8, rest unchanged, suite aggregate 5,656,388 -> 5,646,424 bytes (-9,964, -0.176%); level-18 encode 1.43-2.01x level 17 (1.855x total) disclosed -- the second trial pass -- decode neutral (0.994x). Video: gate_estimates histogram cache (3 of the 30 per-tile domain histograms are exact repeats of an already-summed array; cached by pointer within the call), byte-identical output; same-binary encode CPU at default threads footage 0.994x / texture 0.992x / ball 0.993x, single-thread neutral disclosed; bench sizes unchanged (footage 24,831,859 bytes, 29.94% of raw, 0.85x FFV1).
v0.87 is speed recovery only, bitstream unchanged, every output
byte-identical to v0.86 (containers stay v44 with audio, v32/v3
video-only; bench sizes unchanged, footage 24,831,859 bytes, 29.94%
of raw, 0.85x FFV1). Video: the v0.86 proven-lower-bound abort is
extended to old-mode (234/60-context) candidate costing, and abort
checks run at a granularity matched to row width (binary rows every
32, magnitude every 8, wide generic rows every row), byte-identical
output; single-thread same-binary encode CPU vs v0.86 behaviour:
footage 0.940x, texture 0.850x, ball 0.937x, noise 0.874x, pan
0.988x disclosed as neutral (footage 0.933x vs pristine v0.86);
default-thread wall footage 0.899x, texture 0.905x, ball 0.891x.
Audio: level-17 encode cost recovery (fused mode 4+5 costing for
segmented side channels, exact integer pitch proxy, AVX-512 exact
pitch dot and least-squares accumulation runtime-gated with scalar
fallback, int32 segmented FIR proxy), byte-identical at every level
0-17; level-17 encode 0.992x v0.86 overall (speech stereo 0.982x,
speech mono 0.988x, live-room 0.990x, electronic/ambient 0.991x,
music 0.997x; piano 24-bit 1.005x / rock 1.014x within the
level-16 control noise, disclosed), sizes unchanged (suite level 17
5,656,388 bytes, piano 24-bit -0.090% vs level 16, ~0.940x
FLAC-12); decode untouched.
v0.86 adds container v44 for streams with audio
(v1-v43 files still decode bit-exact): audio payload
v18 at encode level 17, exact-chosen per frame against
payload v17 and older, so no audio frame regresses and
levels 0-16 are byte-identical to v0.85 (container v44
for streams with audio; video-only files stay v32
8-bit RGB / v3 HDR/alpha, byte-identical). Entropy
mode 19 is segmented FIR weighted coupling: mode 18's
3-tap cross-channel FIR side = other - floor((c*base[i+1]
+ a*base[i] + b*base[i-1])/128) with the gains
(gains in [-512,511], inner modes 4/5/8/11/12/13/14/16)
re-fit per 4096-sample segment, tracking a drifting
interchannel gain/delay; it reuses the mode 17 header
combination with nonzero coupling bits (1/2 = form
0/1, 3 reserved), which older decoders reject -- the
last reserved escape of this kind. On the audio suite
vs level 16: piano 24-bit -788 bytes (-0.090%),
live-room -36 bytes, suite aggregate -824 bytes
(-0.015%), zero on the rest; piano 24-bit is ~0.940x
FLAC-12 (derived). Level-17 encode 1.12-1.37x level
16 stereo disclosed (including signals where mode 19
wins nothing), decode ~unchanged. Video:
proven-lower-bound scheme-costing abort (a scheme or
quant variant stops exact-costing once the exact
partial cost plus a proven lower bound on every
uncosted row passes the incumbent cap), byte-identical
output; footage encode CPU 0.931x v0.85 single-thread
(0.932x same-binary control, 0.927x default threads),
texture 0.931x, noise 0.861x, pan 1.015x / ball
0.996x vs pristine (1.003x / 1.015x same-binary)
disclosed as neutral; bench sizes unchanged (footage
24,831,859 bytes, 29.94% of raw, 0.85x FFV1).
v0.85 is speed recovery only, bitstream unchanged, every output
byte-identical to v0.84 (containers stay v43 with audio, v32/v3
video-only; bench sizes unchanged, footage 24,831,859 bytes, 29.94%
of raw, 0.85x FFV1). Audio: the mode-18 FIR gain proxy (wa_fir_proxy, 2,764 evaluations per stereo frame, the only scalar proxy scan left) is now AVX2-vectorised with identical integer terms and identical abort points/returns, and its exact int32 admission bound is widened from the fixed |a|+|b|+|c| <= 255 to INT32_MAX / max|base| per form, so at 16-bit depths every searched triple takes the int32/AVX2 path; exact, no heuristic skipping, decoder untouched.
Level-16 encode paired ratios vs v0.84: piano 24-bit 0.819, live-room 0.910, electronic 0.927, music 0.909, ambient 0.806, rock 0.786, speech stereo 0.927; mono speech 1.010 disclosed as neutral (mono never enters the FIR search); level-16/level-15 overhead ~1.07-1.34x on those slices (was 1.32-1.48x); sizes byte-identical everywhere (suite level 16 5,657,212 bytes, -0.035% vs level 15, piano 24-bit -0.185% vs level 15, unchanged); decode untouched.
Video unchanged: a previous-frame winner-first scheme-costing ordering hint was measured byte-identical but its apparent gain vanished under a same-binary order-disabled control (footage encode CPU 0.992x vs control 1.001x, pan/ball +0.7-0.8%) and was rejected; bench sizes unchanged (footage 24,831,859 bytes, 29.94% of raw, 0.85x FFV1).
v0.84 adds container v43 for streams with audio
(v1-v42 files still decode bit-exact): audio payload
v17 at encode level 16, exact-chosen per frame against
payload v16 and older, so no audio frame regresses and
levels 0-15 are byte-identical to v0.83 (container v43
for streams with audio; video-only files stay v32
8-bit RGB / v3 HDR/alpha, byte-identical). Entropy
mode 18 is FIR weighted coupling: mode 17's single
gain a/128 is extended to a 3-tap cross-channel FIR
side = other - floor((c*base[i+1] + a*base[i] +
b*base[i-1])/128) (gains in [-512,511], inner modes
4/5/8/11/12/13/14/16), absorbing the interchannel
phase/delay a single gain cannot; it reuses the
mode 15 header combination with nonzero coupling bits
(1/2 = form 0/1, 3 reserved), which older decoders
reject. On the audio suite vs level 15: piano 24-bit
-1,624 bytes (-0.185%), live-room -231, electronic
-115, music -11 bytes, suite aggregate -1,981 bytes
(-0.035%), zero on the rest; piano 24-bit is ~0.941x
FLAC-12 (derived from the v0.78 0.943x). Level-16
encode 1.32-1.48x level 15 stereo disclosed
(including signals where mode 18 wins nothing),
1.01x mono, decode ~unchanged. Video unchanged:
flag-adaptive packed-count repacking and fused-encode
prefetch gating were measured byte-identical but
neutral-to-slower on footage (paired CPU 1.001-1.022x)
and rejected; bench sizes unchanged (footage
24,831,859 bytes, 29.94% of raw, 0.85x FFV1).
v0.83 is speed recovery only, bitstream unchanged, every output
byte-identical to v0.82 (containers stay v42 with audio, v32/v3
video-only; bench sizes unchanged, footage 24,831,859 bytes, 29.94%
of raw, 0.85x FFV1). Audio: plain-coupling pitch-cache lookup in the interval-first pitch path (plain mode 12/13 re-costings in later couplings now hit the already-populated pitch cache instead of re-running trial costing; the establish-from-lag-cache guard preserves candidate-0 lag semantics exactly), gbest-limit exclusion for plain/segmented/pitch interval hits whose proven lower bound already exceeds the tightened limit, and partial-lo refinement of the cached interval on pitch/segmented encode abort; exact, no heuristic skipping. Level-15 encode paired-median ambient 0.972x, music 0.986x, live-room 0.987x, rock 0.989x, piano 24-bit 0.991x v0.82; electronic 1.000x and mono speech 1.018x disclosed; level 14 piano 24-bit 0.956x, electronic 0.965x, ambient 0.968x, rock 0.979x, live-room 0.997x, music 1.012x disclosed; decode untouched. Encode-abort partial-lo capture was scouted and rejected as nearly empty (0-3 aborts per 2 frames at level 15, ~99% through the loop). Video unchanged: packed encode neighbour-feature rows were measured byte-identical but net slower on footage encode (CPU 1.017x single-thread, 1.034x default; tile_residuals is ALU-bound, unpack cost exceeds the saved memory ops) and rejected.
v0.82 is speed recovery only, bitstream unchanged, every output
byte-identical to v0.81 (containers stay v42 with audio, v32/v3
video-only; bench sizes unchanged, footage 24,831,859 bytes, 29.94%
of raw, 0.85x FFV1). Audio: partial proven-interval caching. The adaptive costing passes early-abort once a trial provably cannot win, but previously reported only failure, so callers cached just the abort limit and a repeat of the same stream/candidate/mode in a later coupling re-ran the costing. The proven partial lower bound from the aborted pass is now captured as a length interval and cached everywhere an interval is already stored (plain and segmented adaptive paths, pitch kind-0 trials, mode 14), so repeats enter the existing interval-first selection instead of re-costing; exact, no heuristic skipping. Level-15 encode paired-median electronic 0.967x, piano 24-bit 0.973x, rock 0.976x, music 0.978x v0.81; ambient 0.996x, live-room 1.012x and mono speech 1.029x (bimodal; absolute time unchanged, the pristine side moved) disclosed; level 14 neutral to slightly slower (electronic 0.987x, ambient 1.002x, music 1.008x, live-room 1.010x) disclosed; decode untouched. Video unchanged: snap-candidate pruning and swap-scan skipping were measured byte-identical but net slower on texture/footage (per-symbol bound overhead exceeds the few candidate evaluations saved; pan 0.998x in one attempt) and rejected.
v0.81 is speed recovery only, bitstream unchanged, every output
byte-identical to v0.80 (containers stay v42 with audio, v32/v3
video-only; bench sizes unchanged, footage 24,831,859 bytes, 29.94%
of raw, 0.85x FFV1). Audio: pitch-trial interval caching with deferred reconstruction (a costed pitch trial now stores its proven length interval; a later lookup that cannot use an exact/lower-bound result enters interval-first selection from the cached interval and only rebuilds the trial state if the encode phase actually picks it; exact, no heuristic skipping): level-15 encode paired-median electronic 0.957x, ambient 0.978x, live-room 0.984x, music 0.984x, piano 24-bit 0.988x v0.80; rock 1.001x and mono speech 1.002x disclosed as neutral (the mechanism predicts ~zero there); level 14 music 0.966x, electronic 0.975x, ambient 0.979x, live-room 0.984x; decode untouched. Bucketed cache lookup and larger adaptive/pitch caches were measured and rejected (full-cache costs are distinct keys, scan steps negligible).
Video: two quadratic scans removed from exact_cost_counts on wide rows (npresent > 24; magnitude rows keep the original code): the normalized-row excess adjustment is computed directly from its water level instead of rescanning all present symbols per unit of excess, and the freq-opt swap scan caches per-block best gain/loss with the scan's exact tie rules, refreshing only touched blocks; identical final rows and costs. Texture encode CLI single-thread 0.787x / default 0.846x v0.80 (harness single-thread texture 0.723x, noise 0.723x, footage 0.949x, pan 0.948x, ball 0.968x); footage encode CLI single-thread 0.991x, default 1.002x and ball 1.017x disclosed as neutral within noise; decode untouched.
v0.80 is speed recovery only, bitstream unchanged, every output
byte-identical to v0.79 (containers stay v42 with audio, v32/v3
video-only; bench sizes unchanged, footage 24,831,859 bytes, 29.94%
of raw, 0.85x FFV1). Audio: plain-adaptive proven-interval caching
(the segmented-adaptive path has cached its proven length interval
since v0.69; the plain adaptive path now stores and reuses it too,
so a repeated stream/candidate/mode in a later coupling enters
interval-first selection instead of re-running the whole
ideal-length costing pass; exact, no heuristic skipping):
level-15 encode paired-median live-room 0.965x, music 0.971x,
electronic 0.978x, rock 0.984x v0.79; ambient 1.003x, piano
24-bit 1.018x and mono speech 1.009x disclosed as neutral within
A/A noise (the mechanism predicts ~zero there); level 14 music
0.953x, electronic 0.989x, rock 0.991x, ambient 1.000x; decode
untouched. Raising the adaptive-cache size was measured and
rejected (linear-scan lookup eats the extra hits). Video:
tightened provable rANS lower bound for the adaptive flag/sign
streams (the per-symbol slack charge split by renorm count, the
code taking the max of the old and new proven bounds, ~295 bytes
tighter on footage) + halved flag-hint gate slack + near-miss
short backoff + parallel redo of unproved-skip tiles, so the
adaptive flag skip -- which wins the exact choice on nearly
every footage frame but previously could not be proven -- now
proves on 22 of 23 speculated footage frames (1 near-miss redo,
missed by 6 bytes, then re-armed): footage encode single-thread
wall 0.951x / CPU 0.956x v0.79, default threads wall 0.993x /
CPU 0.983x; pan/ball/texture/noise encode neutral within noise,
decode untouched.
v0.79 is speed recovery only, bitstream unchanged, every output
byte-identical to v0.78 (containers stay v42 with audio, v32/v3
video-only; bench sizes unchanged, footage 24,831,859 bytes, 29.94%
of raw, 0.85x FFV1). Audio: level-15 encode 0.777-0.933x v0.78
stereo (paired interleaved A/B; rock 0.777, ambient 0.827, piano
24-bit 0.888, electronic 0.889, live-room 0.925, music 0.933; mono
speech 0.986 untouched path, noise) by exact gain-search sharing
(fine forms seeded/reused from the coarse search), an int32/AVX2
gain proxy scan, and skipping couplings 6/7 when their side stream
is identical to the mode-15 one (proven unable to win); level 14
also improves on most signals (0.943-0.989x stereo; electronic
1.014x and mono 1.011x disclosed as noise-level), decode untouched.
A heuristic gate on couplings 6/7 was measured (piano 24-bit +5,100
bytes) and rejected -- only exact pruning ships. Video: exact_cost candidate ordering (boundary candidates visited in
ascending larger-count order, turning the prune into a break with
tie priority preserved) + cheaper mag-memo hash, in both exact_cost
copies: harness single-thread encode CPU texture 0.978x, ball 0.974x
v0.78, footage 1.004-1.013x in the harness but 1.000x CPU in the
full CLI build (neutral/layout effect disclosed; pan/noise neutral,
decode untouched).
v0.78 adds container v42 for streams with audio
(v1-v41 files still decode bit-exact): audio payload
v16 at encode level 15, exact-chosen per frame against
payload v15 and older, so no audio frame regresses and
levels 0-14 are byte-identical to v0.77 (container v42
for streams with audio; video-only files stay v32
8-bit RGB / v3 HDR/alpha, byte-identical). Entropy
mode 17 is fine-gain weighted coupling: mode 15's gain
grid a/32 is coarse at 24-bit depths (one step moves
the side by up to ~262k), so mode 17 repeats it with
gain a/128 (a in [-256,255], inner modes
4/5/8/11/12/13/14/16); keeping both grids exact-chosen
per frame beats either alone. On the audio suite vs
level 14: piano 24-bit -0.624%, live-room -123 bytes,
electronic -6 bytes, suite aggregate -0.053%, zero on
20 of 23 signals; piano 24-bit is 0.943x FLAC-12
(was 0.949x). Level-15 encode 1.29-1.35x level 14
stereo disclosed (including signals where mode 17
wins nothing), 1.036x mono, decode ~1.00x. Video: the
four encode tile phases now run largest-tile-first
(LPT, mirroring decode since v0.77; single-thread
raster unchanged, ZVX_LPT_ENC=0 restores raster
order), output byte-identical (footage 24,831,859
bytes, 29.94% of raw, 0.85x FFV1). Paired interleaved
A/B encode wall: pan1080 0.978x, footage 0.981x, pan
0.977x, ball 0.985x, texture 1.000x; noise encode
+2.0% wall and decode CPU +1-4% disclosed, decode
wall neutral. Pool spin-wait was measured (footage
encode wall 1.049x under the CPU quota) and rejected.
v0.77 is speed recovery only, bitstream unchanged, every
output byte-identical to v0.76 (containers stay v41 with
audio, v32/v3 video-only; bench sizes unchanged, footage
24,831,859 bytes, 29.94% of raw, 0.85x FFV1). Audio:
interval-first pitch selection. Most pitch trial encodes
only improve an intermediate best and lose to a later
candidate/variant (music clip, level 14: 76 pitch
arithmetic encodes per 4 frames), so modes 12/13/16 now
cost every candidate/variant by its proven ideal-length
interval first -- in the sequential trial order, with lag
establishment and cache behaviour replicated, so lag
provenance is unchanged -- and then arithmetic-encode
only the entries whose interval could still beat the best
exact length, smallest interval first, ties to the
earliest entry (music pitch encodes 76 -> 40 per
4 frames). Level-14 encode 0.976-0.989x v0.76,
paired-median interleaved A/B, on the five pitch-relevant
suite signals (piano 24-bit 0.976x, ambient 0.977x,
live-room 0.979x, electronic 0.983x, music 0.989x);
rock 1.012x and mono speech 1.014x disclosed -- pitch
trials there encode almost nothing (rock 2 encodes per
clip, speech 0), so the interval bookkeeping is pure
overhead. Level 13 improves on six of seven signals
(0.944-0.999x; ambient 1.031x disclosed), decode
untouched. Video: tile decode jobs now run
largest-tile-first (LPT scheduling for the unequal tile
jobs behind the frame barrier -- at 1080p the 384-wide
and 56-high edge tiles interleave with full tiles in
raster order, so a full tile could start last) and the
decode default thread cap is min(16, 1.5x online CPUs)
instead of min(16, CPUs), partially undoing the v0.75
pan-decode quantisation disclosed then (encode keeps the
1x cap, explicit ZVX_THREADS honoured exactly,
>=16-CPU machines unchanged; cap 2x measured worse --
six tile jobs cannot feed eight workers). Paired
interleaved A/B at default threads on this 4-vCPU VM:
pan decode wall 0.933x v0.76, footage decode 0.997x,
ball decode 1.000x, noise decode 0.985x, pan1080 decode
mixed across two runs (1.023x / 0.922x). Disclosed cost:
footage encode 1.038x wall / 1.022x CPU -- a code-layout
effect of the decode clones (encode source untouched;
other placements traded it against footage decode).
v0.76 is speed recovery only, bitstream unchanged, every
output byte-identical to v0.75 (containers stay v41 with
audio, v32/v3 video-only; bench sizes unchanged, footage
24,831,859 bytes, 29.94% of raw, 0.85x FFV1). Audio:
level-14 encode 0.663x (piano 24-bit) to 0.817x (mono
speech) v0.75, paired-median interleaved A/B (ambient
0.668x, rock 0.712x, music 0.718x, electronic 0.727x,
live-room 0.732x) -- mode 16 was excluded from the
adaptive cache, so repeated streams re-ran full
candidate x variant pitch trials; a pitch-result cache
keyed by (stream, mode, variant, candidate, lag-source
candidate) makes reuse provably exact (the lag-source
key preserves lag provenance), weighted-coupling bases
share the plain couplings' pitch/segment caches, the
lag search gets an exact AVX2 dot product, and provable
bound skips prune pool generation. Proxy gating was
measured and rejected (it would skip winning trials).
Level 13 also improves (0.874-0.971x), decode untouched;
the level-14/13 encode overhead is now 1.21-1.56x,
was 1.39-1.89x in v0.75. Video: the older codecs
(codec2-22 -- codec3 is the live HDR/alpha path, the
rest decode old containers) no longer default to 16
threads on every machine: default is now
min(16, 2x online CPUs), explicit ZVX_THREADS 1-64
honoured as before, machines with >=8 CPUs unchanged,
and their parallel helpers grab jobs from a shared
atomic counter instead of a fixed stride (coarse tile
counts no longer quantise on the slowest stride).
2x CPUs, not the current codec's 1x cap, because cap 4
on this 4-vCPU VM made 720p alpha/HDR10 encode wall
1.135x/1.163x (6-tile phase quantisation) while cap 8
wins everywhere measured: final-binary default-vs-
default alpha encode wall 0.899x / CPU 0.923x, HDR10
encode wall 0.881x / CPU 0.966x, alpha-small encode
wall 0.566x, 720p alpha decode wall 0.973x; old-codec
decode harness codec22 wall 0.827x, codec10 0.836x
(A/A control wall 1.038 / CPU 1.013 under cross-track
contention). The codec23 pan-decode wall regression
disclosed in v0.75 remains (per-tile sequential decode;
needs redesign, not done).
v0.75 adds container v41 for streams with audio
(v1-v40 files still decode bit-exact): audio payload
v15 at encode level 14, exact-chosen per frame against
payload v14 and older, so no audio frame regresses and
levels 0-13 are byte-identical to v0.74 (container v41
for streams with audio; video-only files stay v32
8-bit RGB / v3 HDR/alpha, byte-identical). One new
entropy mode: mode 16, pitch-adaptive with segment/lag
variants (per channel substream, variant 0 =
2048-sample segments with lag <= 1024, variant 1 =
4096-sample segments with lag <= 2048; the mode 13
3-tap pitch filter and mode 4 adaptive substream,
trialled over the full predictor candidate pool
instead of only candidates 0 and 2), and weighted
coupling also trials inner modes 5, 8, 12, 14 and 16.
On the 10 s audio suite vs level 13: piano 24-bit
-0.140%, electronic 16-bit -0.105%, live-room 16-bit
-0.043%, music 16-bit -0.039%, suite aggregate
-0.034% (11 of 23 signals improve, 12 identical,
including rock and 24-bit music/speech); against
FLAC-12 the level-14 payload totals are 0.973x (music
16-bit), 0.971x (speech 16-bit), 0.944x (piano
24-bit), 0.934x (ambient 16-bit). Trade-off disclosed:
level-14 encode is 1.39-1.89x level 13 (two extra pitch
variants over the full candidate pool plus extra
weighted inner modes, interleaved A/B medians),
decode neutral (0.98-1.02x). Video: byte-identical
output, but the default thread count for the current
8-bit RGB codec is now
min(16, online CPUs) instead of always 16 (HDR/alpha
and older-container codecs still default to 16; the cap was
dead code since v0.45; explicit ZVX_THREADS 1-64 is
honoured as before, machines with >=16 CPUs unchanged).
On this 4-vCPU VM, default-vs-default paired medians vs
v0.74: footage encode CPU 0.855x, ball 0.324x; via the
env proxy (threads=4 vs default-16 on pristine) encode
wall/CPU footage 0.868/0.886, texture 0.874/0.875, pan
0.600/0.650, ball 0.324/0.319, noise 0.690/0.674, A/A
control ~1.00. Disclosed regression: pan decode wall
~1.11-1.17x (six coarse tile jobs quantise worse at 4
threads); footage decode neutral. Pool hardening:
targeted wakeups when a batch needs fewer workers than
the pool holds, a nested-parallel_jobs deadlock guard,
and a TSan-found pool_pid data race fixed (atomic).
Bench sizes unchanged (footage 24,831,859 bytes,
29.94% of raw, 0.85x FFV1).
v0.74 is speed recovery only, bitstream unchanged, every
output byte-identical to v0.73 (containers stay v40 with
audio, v32/v3 video-only; bench sizes unchanged, footage
24,831,859 bytes, 29.94% of raw, 0.85x FFV1). Audio:
level-13 encode 0.791x (rock) to 0.971x (mono speech)
v0.73, paired-median interleaved A/B (piano 24-bit
0.875x, live-room 0.895x, music 0.896x, electronic
0.901x, ambient 0.871x) -- the weighted-coupling base
channel is exactly the plain L/R channel already
trialled, so it now shares those trial caches instead
of regenerating candidates and re-encoding inner
trials per form (the mode 13 pitch trial keeps its own
cache ids: its lag provenance differs); losing pitch
trials cache a proven lower bound instead of re-running
per coupling, mode 14 is interval-costed before encode,
and the weighted gain search aborts provably. That
recovers a good part of the v0.73 level-13 overhead
(rock's 1.79x level 12 becomes ~1.42x, cross-run
estimate); level 12 neutral, decode untouched. Video:
parallel phases now run on a persistent worker pool
instead of spawning and joining fresh workers per phase
per frame -- the spawn was cheap, but each fresh worker
repaid cold thread-local memo/model/arena state, to
the point that default-thread footage encode cost more
CPU than single-thread. Same-binary attribution
(ZVX_POOL=0 restores spawn-per-phase), default threads,
paired medians: footage encode 0.617x wall / 0.670x
CPU, texture 0.681x / 0.686x, pan 0.637x / 0.681x;
decode footage 0.944x wall / 0.968x CPU, pan 0.952x /
0.896x, texture neutral. Trade-offs disclosed: once a
multithreaded phase runs, detached workers live for
the process lifetime (opt out with ZVX_POOL=0; up to
63 per codec translation unit after a ZVX_THREADS=64
batch, never shrunk), and
parallel phases from concurrent encoder/decoder
instances serialise against each other instead of
overlapping. Plus two single-thread texture wins: a
specialised decode loop for its winning scheme combo
f0/m0/s2/t0 (previously the generic adaptive loop,
87% of texture decode; 0.960x CPU) and a combined
sign+flag adaptive encode trial for (sign 2, flag 0)
(0.983x CPU); footage decode single-thread pooled
neutral, disclosed.
v0.73 adds container v40 for streams with audio
(v1-v39 files still decode bit-exact): audio payload
v14 at encode level 13, exact-chosen per frame against
payload v13 and older, so no audio frame regresses and
levels 0-12 are byte-identical to v0.72 (container v40
for streams with audio; video-only files stay v32
8-bit RGB / v3 HDR/alpha, byte-identical). Two new
entropy modes: mode 14, segmented pitch-adaptive (the
mode 13 pitch filter on mode 11 segment-predictor
residuals), and mode 15, weighted coupling (stereo
coded as (base, other - floor(a*base/32)) with a
per-frame gain a/32 and an inner entropy mode, for
stereo whose channels correlate at a fractional gain
the fixed mid/left/right couplings cannot express).
On the 10 s audio suite vs level 12: piano 24-bit
-1.08%, live-room 16-bit -0.17%, electronic 16-bit
-0.03%, music 16-bit -0.02%, suite aggregate -0.110%,
rock, speech, piano 16-bit, 24-bit music/speech and
wasted-bits material identical; against FLAC-12 the
level-13 payload totals are 0.973x (music 16-bit),
0.971x (speech 16-bit), 0.951x (piano 24-bit), 0.935x
(ambient 16-bit). Trade-off disclosed: level-13
encode is 1.61-1.79x level 12 on stereo clips
(1.14x mono speech; two extra weighted-coupling trial
families, interleaved A/B medians), decode neutral
(0.97-1.03x). Video
unchanged, byte-identical video output; bench sizes
unchanged (footage 24,831,859 bytes, 29.94% of raw,
0.85x FFV1).
v0.72 is speed recovery only, bitstream unchanged, every
output byte-identical to v0.71 (containers stay v39 with
audio, v32/v3 video-only; bench sizes unchanged, footage
24,831,859 bytes, 29.94% of raw, 0.85x FFV1). Audio:
level-12 encode 0.921-0.965x v0.71 across the suite
(paired-median interleaved A/B; music 0.921x, electronic
0.928x, ambient 0.933x, speech 0.956x, rock 0.960x,
piano 24-bit 0.965x) -- the mode 12 and mode 13 pitch
trials of a channel stream now share their preparation
(base residuals, segment proxies, 1-tap and 3-tap gain
fits, the 1-tap gain search) through an exact cache, and
a mode 13 trial that keeps no 3-tap segment splices the
cached mode 12 substream with rewritten segment headers
instead of re-running the adaptive costing and encode
passes. That recovers roughly a third to a half of the
v0.71 level-12/level-11 encode overhead (music 1.164x
level 11 becomes ~1.07x); level 11 neutral (0.991-1.005x
spot check), decode untouched. Video: a binary-row memo
in exact_cost (the v0.65 magnitude-row memo's sibling; a
binary row's chosen split and costs are a pure function
of its two counts plus costing parameters, cached
direct-mapped per thread), plus two exact trims (a
provably unreachable lower clamp in the adaptive
flag/sign encoder, a sampled-counter hoist in
gate_sample) -- encode paired-median 0.991x footage
(4/5 pairs faster) and 0.978x noise single-thread
interleaved A/B, pan ~0.99-1.00x, texture and ball
neutral pooled (forward/reversed sets disagreed in
sign, disclosed; same-binary memo attribution footage
0.987x, pan 0.979x, texture 0.994x), decode untouched.
v0.71 adds container v39 for streams with audio
(v1-v38 files still decode bit-exact): audio payload
v13 (entropy mode 13, 3-tap pitch-adaptive) at encode level 12, exact-chosen per
frame against payload v12 and older, so no audio frame
regresses and levels 0-11 are byte-identical to v0.70
(container v39 for streams with audio; video-only
files stay v32 8-bit RGB / v3 HDR/alpha). Mode 13
extends mode 12's pitch predictor to three taps
f[i] = e[i] - floor((q0*f[i-lag+1] + q1*f[i-lag] +
q2*f[i-lag-1]) / 32), |q0|+|q1|+|q2| <= 31, fitted per
4096-sample segment by least squares on the unfiltered
residuals and kept only when it beats both the
unfiltered segment and the best 1-tap segment by the
extra header bytes; the segment header packs lag and
form into one uvarint (2*lag + 3-tap flag). On the
10 s audio suite vs level 11: piano 24-bit -0.60%,
ambient 16-bit -0.20%, electronic and piano 16-bit
-0.10%, music 16-bit -0.03%, suite aggregate -0.08%,
rock, 24-bit music/speech and all 8-in-16-bit material
identical; against FLAC-12 the level-12 payload totals
are 0.974x (music 16-bit), 0.971x (speech 16-bit),
0.961x (piano 24-bit), 0.935x (ambient 16-bit).
Trade-offs disclosed: level-12 encode 1.03-1.16x
level 11 (worst music/electronic where 3-tap wins
often, rock +3% for zero gain; pitch lag searches are
now cached across couplings and the mode 12/13
trials, level-11 encode measured neutral), decode
neutral (0.99-1.04x interleaved A/B). Video is
byte-identical encode speed recovery (uni-layout
clones of the all-intra tile-residuals instantiations,
exact_cost swap deltas read from the difference
tables): footage encode 0.995x, texture 0.984x, pan
0.997x, noise 0.989x single-thread interleaved A/B
(ball neutral, pooled pairs disagreed in sign),
decode untouched; bench sizes unchanged (footage
24,831,859 bytes, 29.94% of raw, 0.85x FFV1, 0.53x
x264rgb).
v0.70 adds container v38 for streams with audio (every
video type; video-only files stay v32 8-bit RGB / v3
HDR/alpha, byte-identical to v0.58; v1-v37 files still
decode bit-exact): coded audio payload v12, entropy
mode 12 (pitch-adaptive) at encode level 11,
exact-chosen per frame against payload v11 and older,
so no audio frame regresses and levels 0-10 are
byte-identical to v0.69. Mode 12 is long-term
prediction, which FLAC does not have: the best standard
and first extra mode 4 candidate residuals are filtered
per 4096-sample segment by a pitch predictor
f[i] = e[i] - floor(q * f[i-lag] / 32), lag 20..1024,
|q| <= 31, f history continuous across segments, and f
is coded by one continuous mode 4 adaptive arithmetic
stream (wasted-bits shift whenever waste > 0; the
shifted candidate pool only at shifted depth <= 8,
as in mode 10); lags are searched once per
channel stream by normalised autocorrelation of the
first candidate's clipped residuals and gains refit per
candidate/segment. On the 10 s audio suite vs level 10:
piano 24-bit -0.70%, electronic 16-bit -0.55%, music
16-bit -0.16%, wasted-24 music -0.15%, ambient/live
16-bit -0.13%, speech -0.03%, rock and all 8-in-16-bit
material identical, suite aggregate -0.15%; against
FLAC-12 the level-11 payload totals are 0.974x (music
16-bit), 0.971x (speech 16-bit), 0.967x (piano 24-bit),
0.937x (ambient 16-bit). Trade-offs disclosed:
level-11 encode +8..+34% vs level 10 (worst
ambient/music where pitch wins often, rock +8% for zero
gain), and decode up to +43% on the music clip where
mode 12 replaces fast segmented-Rice frames (neutral
where it replaces mode 4/5/11). Video is byte-identical
encode speed recovery (WW sign/nonzero read from the
neighbour-feature array instead of reloading the packed
symbol, __restrict__ on the tile output/state arrays):
footage encode 0.994x, texture 0.995x, noise 0.993x
single-thread interleaved A/B (gcc; clang screening
disagreed on footage, 1.017x, disclosed), decode
untouched; bench sizes unchanged (footage 24,831,859
bytes, 29.94% of raw, 0.85x FFV1, 0.53x x264rgb).
v0.69 is speed recovery only, bitstream unchanged, every
output byte-identical to v0.68 (containers stay v37 with
audio, v32/v3 video-only; bench sizes unchanged, footage
24,831,859 bytes, 29.94% of raw, 0.85x FFV1). Audio:
level-10 encode 0.944-0.980x v0.68 across the suite --
mode 11 segmented-adaptive variants are now costed by
proven ideal-length interval (the v0.62 mechanism,
extended to the one trial family it did not cover) and
only possible winners are trial-encoded, with identical
acceptance rules; that recovers roughly a fifth to a
quarter of the v0.68 level-10/level-9 encode overhead.
Level 9 and decode neutral. Video: rolling
neighbour-class registers in tile residuals and the
adaptive trial encoder remove packed-symbol reloads
from the hot loops -- encode ~1% faster on
footage/texture, ~1.5% on pan/noise, ball neutral,
single-thread interleaved A/B, decode untouched. Also
fixed (found in review, pre-existing): audio frames
over 262144 samples could overrun the segment-candidate
arrays (floor instead of ceiling segment count);
output changes only where the encoder previously
crashed, so every previously valid output is
byte-identical.
v0.68 adds container v37 for streams with audio (every
video type; video-only files stay v32 8-bit RGB / v3
HDR/alpha, byte-identical to v0.58; v1-v36 files still
decode bit-exact): coded audio payload v11, entropy
mode 11 (segmented-adaptive) at encode level 10,
exact-chosen per frame against payload v10 and older,
so no audio frame regresses and levels 0-9 are
byte-identical to v0.67. Mode 11 combines what mode 6
(segmented Rice) and modes 4/5 each had half of: the
mode 6 segment predictor candidates (4096/8192-sample
segments, per-segment predictor chosen by exact Rice
costing, shared with the mode 6 trial) with residuals
coded by one continuous mode 4 adaptive arithmetic
stream -- context state and prediction history run
across segment boundaries -- each variant also trialled
wasted-bits-shifted when a channel has waste >= 1.
On the 10 s audio suite vs level 9: piano 24-bit
-0.54%, music 4-in-16-bit -0.39%, speech 8-in-16-bit
-0.35%, music/speech/ambient 16-bit -0.05..-0.11%,
stationary material (rock/electronic) identical;
against FLAC-12 the level-10 payload totals are
0.975x (music 16-bit), 0.971x (speech 16-bit),
0.974x (piano 24-bit), 0.938x (ambient 16-bit).
Trade-offs disclosed: level-10 encode 1.15-1.39x
level 9 (two segment variants, each also
wasted-shifted; worst where mode 11 never wins), and
decode up to 1.29-1.31x on speech where mode 11
replaces fast segmented-Rice frames (neutral where it
replaces mode 4/5). Video is byte-identical speed
recovery (adaptive-trial prob/update merge, sign8/7
table contexts in the adaptive trial encoder): encode
~0.5% faster on footage/texture, ~1% on pan/noise,
ball neutral, single-thread interleaved A/B, decode
untouched; bench sizes unchanged (footage 24,831,859
bytes, 29.94% of raw, 0.85x FFV1, 0.53x x264rgb).
v0.67 is speed recovery only, bitstream unchanged,
every output byte-identical to v0.66 (bench sizes
unchanged, footage still 29.94% of raw, 0.85x FFV1,
0.53x x264rgb). Video encode is faster: exact_cost
(20.7% of footage encode, 45.7% of texture encode;
snap+swap ~60-70% of it) now tracks only best
gain/loss in the swap scan and rescans runner-ups
only when needed, prunes the binary split search
with a one-multiply bound, and reads Exp-Golomb
marginals from a difference table -- footage encode
0.959x, texture 0.913x, pan/noise 0.986x, ball
neutral, single-thread interleaved A/B; decode
untouched. Audio encode is 0.966-0.992x at levels
8-9 (level 4 neutral) and decode
0.942-0.980x v0.66: the mode 4/5 parent-context and
rate-bump tables became closed forms passed from
the call sites (both 2,544-entry tables deleted,
formulas verified entry-by-entry, exact even on
corrupt streams), plus a defensive extra_std
shifted-pool consistency guard (the fallback it
covers proved unreachable; byte-identical). The
union pool (unshifted + shifted extras at level 9)
was measured at -0.19% best (speech 8-in-16) for
+3-9% level-9 encode and rejected.
v0.66 adds container v36 for streams with audio (every
video type; video-only files stay v32 8-bit RGB / v3
HDR/alpha, byte-identical to v0.58; v1-v35 files still
decode bit-exact): coded audio payload v10, entropy
modes 9/10 at encode level 9, exact-chosen per frame
against payload v9 and older, so no audio frame
regresses and levels 0-8 are byte-identical to v0.65.
Modes 9/10 are an encoder-pool variant of modes 7/8:
the channel substream format is identical (u8 waste,
then a mode 5 (mode 9) or mode 4 (mode 10) adaptive
substream coding x >> waste at depth - waste), but
when a channel has waste >= 1 and shifted depth <= 8
-- 8-bit audio upconverted to 16-bit is the common
case -- the two standard predictor candidates are
costed on the shifted stream instead of the unshifted
one, whose Rice costing pays the waste bits on every
residual and ranks predictors by a criterion too
distorted to pick the adaptive-optimal candidates at
that depth. On realistic generated 8-in-16-bit
material (10 s, 44.1 kHz) vs level 8: music -6.10%,
piano -7.11%, ambient -6.58%, electronic -0.89%,
speech -0.16%, rock identical, beating FLAC-12 by
31.8-72.1% on that suite; 16-in-24-bit the same
(music -6.10%, piano -7.11%); gated-off material
(shifted depth > 8: 4/6-in-16-bit, 8-in-24-bit wasted,
non-wasted) is byte-identical to level 8. Trade-off
disclosed: level-9 encode 1.07-1.12x level 8 on
qualifying material (two extra trial costing passes
plus one shifted costing per distinct stream), gated-
off material ~neutral; decode mostly faster where
mode 9 displaces mode 8 (0.88-0.97x), mono speech
+1% disclosed. Video unchanged: a tail/old-mode row
memo in exact_cost was implemented three ways and
measured slower on footage/texture/pan (paired
medians 0.96-0.99x; exact row repeats are only 4-7%
on realistic content and the memo's presence costs
more than the hits save), so it was rejected; bench
sizes unchanged (footage 24,831,859 bytes, 29.94% of
raw, 0.85x FFV1).
v0.65 is speed recovery only, bitstream unchanged
(containers v35/v32/v3, every output byte-identical to
v0.64, bench sizes unchanged: footage 24,831,859 bytes,
29.94% of raw, 0.85x FFV1). Audio encode is ~5-11%
faster at levels 4-8 (interleaved A/B median of 5:
music16 level 4 0.915x, speech16 level 4 0.891x, music
wasted24 level 8 0.911x v0.64): adaptive trial/costing
residuals now use exact AVX2/FMA 256-sample block
prediction (same exactness argument as v0.64 decode,
scalar fallback), and the magnitude-class context walk
is incremental. Video encode is ~0.7-1.4% faster
single-thread on footage/texture: magnitude-row results
in exact_cost are memoised (a pure function of the 9
counts + quant/eg/kind; ~20% hit rate on footage), and
the sign/flag adaptive trial runs combined in the skip
path. Decode untouched.
v0.64 is speed recovery only, bitstream unchanged
(containers v35/v32/v3, every output byte-identical to
v0.63, bench sizes unchanged: footage 24,831,859 bytes,
29.94% of raw, 0.85x FFV1). Audio: adaptive-mode decode
(modes 2/3/4/5/7/8 frames) is ~2-6% faster -- the
residual loop is extracted into per-mode noinline
functions with decoder state in locals, renormalisation
shifts a single 64-bit window, and LPC prediction in
the decode loop uses an exact AVX2/FMA form (products
and partial sums are integers below 2^45, so the double
arithmetic is exact; scalar fallback off AVX2).
Interleaved A/B paired medians vs v0.63: music16
level 4 decode 0.944x, music wasted24 level 8 0.966x,
speech wasted24 level 8 mono 0.982x, music wasted24
level 7 0.943x; encode code unchanged (measured
1.002-1.025x, code-layout/noise on a shared VM,
disclosed). The planned mode-4 parent-lookup
tabulation turned out to already exist in v0.63;
profiling showed scalar LPC prediction plus the
inlined serial bit loop were the real cost. Video:
sign-mega/mag-union present-row tracking was
implemented two ways (emit-time recording and
scan-derived lists) and measured slower both times
(footage encode 1.030x / 1.019x single-thread paired
medians -- scattered present-row work loses to dense
passes over L3-resident arrays), so it was rejected
and video code is unchanged.
v0.63 adds container v35 for streams with audio (every
video type; video-only files stay v32 8-bit RGB / v3
HDR/alpha, byte-identical to v0.58; v1-v34 files still
decode bit-exact): coded audio payload v9, entropy mode
8 at encode level 8, exact-chosen per frame against
payload v8 and older, so no audio frame regresses and
levels 0-7 are byte-identical to v0.62. Mode 8 is mode
7's wasted-bits shift (per-channel u8 waste prefix,
x >> waste at depth - waste) with the mode 4 adaptive
contexts instead of mode 5's: on shifted material the
mode 5 refinement never won in scouting, and the
simpler context model codes the shifted signal smaller.
On realistic generated 16-in-24-bit material (10 s,
44.1 kHz) vs level 7: aggregate -0.29% (music -0.32%,
electronic -0.36%, ambient -0.27%, piano -0.18%,
speech -0.16%), beating FLAC-12 by 2.8-26.5% on the
wasted suite; music 4-in-16-bit -0.80%. Non-wasted
material is byte-identical to level 7 (waste gate).
Trade-offs disclosed: level-8 encode +9-19% vs level 7
on wasted material (+23% low-waste where mode 8 never
wins; the v0.62 ideal-length costing covers mode 8, so
it is a costing pass, not a full extra trial), decode
mixed (music +22%, mono speech +58% on a small base;
electronic -8%, piano -4%). Video: tail-event deferral
in the new-mode histogram (tail symbols append packed
events instead of two dense random-access increments;
pooling scatters them), byte-identical output, bench
sizes unchanged (footage 24,831,859 bytes, 29.94% of
raw, 0.85x FFV1): footage encode ~0.993x, texture
~0.979x single-thread interleaved A/B, decode
untouched.
v0.62 is speed recovery only, bitstream unchanged
(containers v34/v32/v3, every output byte-identical to
v0.61, bench sizes unchanged: footage 24,831,859 bytes,
29.94% of raw, 0.85x FFV1). Audio: adaptive-mode
candidates (modes 2/3/4/5/7) are no longer all
trial-encoded in full to pick the winner -- a costing
pass runs the identical residual/context/probability
sequence accumulating ideal length in fixed point, a
proven interval (finished length within a few bytes of
the ideal) decides which candidates could still win,
and only those are actually encoded, with the same
acceptance rules (payload bound, trial-cap rejection,
strict improvement, earliest on ties). Interleaved A/B
vs v0.61: audio encode 0.68-0.86x at levels 5-7 across
wasted, realistic and noisy material (stereo typically
0.77-0.85x, mono wasted speech 0.68x), sizes and FLAC
ratios unchanged; this also shrinks the level-7
low-waste trial penalty disclosed in v0.61 in absolute
terms. Video: when a tile trials both adaptive streams
(sign and flag), one forward pass runs both arithmetic
coders instead of two passes over the tile (specialised
for the scheme pairs footage/texture pick; other pairs
keep separate trials, each coder sees the identical
event sequence, so output is byte-identical): footage
encode ~0.995x, texture ~0.992x single-thread
interleaved A/B; ball/pan/noise do not take the
combined path, decode untouched. Two exact-costing
micro-optimisations (snap lower-bound pruning,
vectorised swap scan) were measured slower in situ
(1.039x / 1.022x footage encode) and rejected.
v0.61 adds container v34 for streams with audio (every
video type; video-only files stay v32 8-bit RGB / v3
HDR/alpha, byte-identical to v0.58; v1-v33 files still
decode bit-exact): coded audio payload v8, entropy mode
7 wasted-bits adaptive at encode level 7, exact-chosen
per frame against payload v7 and older, so no audio
frame regresses and levels 0-6 are byte-identical to
v0.60. Mode 7 is the adaptive counterpart of mode 6's
wasted-bits form: when a channel's samples are all
multiples of 2^waste (upconverted material, e.g. 16-bit
audio in a 24-bit container), a per-channel u8 waste
prefix precedes a mode 5 adaptive substream coding
x >> waste at depth - waste. Segmented Rice alone
cannot match the adaptive coder's context modelling
once the zero low bits are shifted out. On realistic
generated 16-in-24-bit material (10 s, 44.1 kHz) vs
level 6: piano -15.9%, ambient -2.3%, electronic
-1.0%, music -0.4%, speech -0.1% (aggregate -2.51%),
beating FLAC-12 by 2.7-26.3%; 8-in-16-bit piano
-37.9%, music -28.9%. Material with no wasted channel
in any coupling (the tested non-wasted realistic
subset) is byte-identical to level 6; note a coupled
side channel can have waste even when both source
channels are odd, and mode 7 then still engages. Trade-off disclosed:
level-7 encode 1.12-1.27x level 6 on wasted material,
and +23-35% trial CPU on low-waste noisy material
where mode 7 never wins (size never regresses).
v0.61 also fixes a pre-existing decoder bug: v0.59/
v0.60 segmented-Rice payloads with a transient exactly
at a segment boundary could emit a Rice quotient above
the decoder's cap, so the v0.60 decoder rejected its
own level-6 output; the cap is raised (encoder
unchanged, encode output byte-identical at every
level) and such v33 files now decode. Video is
unchanged: a byte-identical AVX2 binary-context
costing variant was measured slower in situ (footage
encode 1.023-1.025x) and rejected, so bench sizes are
unchanged (footage 24,831,859 bytes, 29.94% of raw,
0.85x FFV1).
v0.60 is speed recovery only, bitstream unchanged
(containers v33/v32/v3, every output byte-identical to
v0.59, bench sizes unchanged: footage 24,831,859 bytes,
29.94% of raw, 0.85x FFV1). Audio: level-6 segmented-Rice
encode gets cheaper -- segment generation was essentially
the whole level-6-vs-5 delta (five channel streams x two
segment sizes re-costed per frame, unused context
histograms, cos() recomputed per sample per segment), so
segment histograms drop the unused contexts, predictor
candidates are pruned mid-histogram only when a provable
bound (Rice bits >= bitlen(zz)+1, per-finest-segment
minimum-bits) shows they cannot change the segment pick
(ties included, original-index tie-break kept), the Hann
window is cached by segment length, and segmented trial
encodes use AVX2/FMA block prediction with batched Rice
writes (exact integer sums, identical bitstream).
Interleaved A/B level-6 encode vs v0.59: piano16 0.885x
(level 6/5 ratio 1.576 -> 1.395), ambient16 0.926x,
music_mix16 0.954x, speech24 0.956x, speech16 0.976x,
wasted-bits music24 0.942x; sizes unchanged, decode
untouched. Deliberately not done: skipping plain segment
trials at waste >= 2 or the 8192 variant (not provably
size-neutral). Video: the fused-encode skip dispatchers
keep compile-time clones only for mask 1 (sign-skip, the
hot path); masks 2/3 (flag-skip, margin-gated, never
armed on bench clips) share one runtime-mask clone set,
cutting skip instantiations per codec24/25 translation
unit 36 -> 24 (codec25 compile CPU -1.6%, object -9 KB;
peak compiler memory unchanged, dominated by the decode
scheme clones). Runtime encode/decode unchanged within
noise, forced mask-3 encode shows no runtime-mask cost.
v0.59 adds container v33 for streams with audio (every
video type; video-only files stay v32 8-bit RGB / v3
HDR/alpha, byte-identical to v0.58; v1-v32 files still
decode bit-exact): coded audio payload v7, entropy mode
6 segmented Rice at encode level 6, exact-chosen per
frame against payload v6 and older, so no audio frame
regresses and levels 0-5 are byte-identical to v0.58.
The 24-bit gap against FLAC measured in v0.58 turned
out to be predictor refresh, not entropy coding (at
equal 16384-sample frames level 5 and FLAC-12 tie on
24-bit speech; FLAC's 4096-sample blocks re-fit the
predictor per block): mode 6 splits each channel into
4096/8192-sample segments with per-segment predictor
and Rice parameters, and adds a wasted-bits-shifted
form for upconverted material (16-in-24-bit audio,
where Rice otherwise pays 8 bits per sample). On the
realistic generated suite (10 s, 44.1 kHz,
16384-sample frames) vs level 5: 24-bit speech -1.46%,
24-bit music -0.53%, 16-bit speech -0.61%, 16-bit
music -0.11%, wasted-bits 24-bit music -51%; level 6
beats FLAC-12 on all 17 signals (24-bit speech by
1.14%, music by 0.86%, wasted-bits music by 3.6%).
Trade-off disclosed: audio encode CPU 1.13-1.53x level
5 (segment costing plus trial encodes; zero-gain
signals pay the most), decode roughly level with
level 5. Video payloads are byte-identical to v0.58;
the release also carries byte-identical video speed
recovery for the adaptive flag/sign paths (decode
q-cache packing the current probability beside the
adaptive counts, margin-gated flag-skip speculation
mirroring the v0.57 sign-skip, tightened skip lower
bounds, first-frame sign speculation): footage decode
0.971x single-thread vs v0.58, texture decode 0.981x,
encode roughly level (texture encode +1.6%
single-thread disclosed).
v0.58 adds container v32 for 8-bit RGB streams (HDR/alpha
keep v31 with audio / v3 video-only; coded audio payload
v6 as in v31): new-mode frames exact-choose jointly over
neither/sign/flag/both between the pooled rANS flag/sign
streams and adaptive-arithmetic flag/sign streams
(per-tile-reset models over the winning scheme's
contexts; flag is child-only KT alpha=1, cap 4096),
with shared ext3 signalling and tile-length prefix
deltas charged in the choice, so no frame regresses vs
v0.57. Footage 24,846,938 -> 24,831,859 bytes (-0.061%,
29.94% of raw, 0.85x FFV1, 0.53x x264rgb), synthetic
texture -0.056%; pan/ball/noise/demo unchanged.
Trade-off disclosed, and it is a worse ratio than the
v0.55 sign stream: footage encode CPU 1.029x
single-thread / 1.047x default, decode 1.109x / 1.044x
(interleaved A/B) -- the flag events are a second
serial arithmetic chain. The exact-choice accounting
also now charges tile-length uvarint prefix deltas
(a gap inherited from the v0.55 sign choice, caught in
review). Audio code is unchanged; it was validated
against FLAC on realistic generated material (10 s,
44.1 kHz, reverb/noise-floor variants): levels 4/5 beat
FLAC-12 by 1.6-3.2% on noisy 16-bit material (ambient
-6.1%), 24-bit is the weak spot (music24 -0.3%,
speech24 +0.3% -- FLAC wins), and level 5 gave zero
gain over level 4 on 12 of 15 signals at +55-65%
encode CPU, so level 4 is the sweet spot there.
v1-v31 files still decode bit-exact.
v0.57 is a speed-recovery release, bitstream unchanged
and byte-identical to v0.56 everywhere (container stays
v31 with audio / v30/v3 video-only; bench sizes
unchanged: footage 24,846,938 bytes, 29.96% of raw,
0.85x FFV1, 0.53x x264rgb; pan/ball/noise/demo
unchanged). Video encode skips the fused rANS sign
step on frames where a provable lower bound on the
rANS sign stream (state-potential argument over the
pooled sign counts/frequencies, plus prefix and exact
table-set bytes) shows the adaptive sign stream wins,
so the exact choice -- and every emitted byte -- is
unchanged; a previous-frame hint with backoff gates
the speculation, and any frame the bound cannot prove
is redone unskipped with the ordinary exact
comparison. Interleaved A/B vs v0.56: footage encode
0.962x single-thread / 0.951x default threads, texture
encode 0.968x; pan/ball (never speculate) within
layout noise; decode untouched. Audio: mode-5 parent
lookup tabulated (was division/modulo per coded bit),
constant-divisor mixing, rounded-residual cache
extended to mode-4/5 extra candidates incl. long LPC,
mono extra candidates cached across mode-4/5 trials --
byte-identical at levels 0-5; level-5 mono encode
0.910x, stereo decode 0.935x, stereo encode ~0.97x
(17 interleaved pairs; small effect at the shared-VM
measurability edge, disclosed); level 5 remains ~1.4x
level-4 encode on stereo.
v0.56 adds container v31, written only for streams with
audio (every video type; video-only files stay v30 for
8-bit RGB / v3 for HDR/alpha, byte-identical to v0.55):
coded audio payload v6 (entropy mode 5) refines the
mode-4 adaptive contexts with the magnitude class of the
residual before the previous one (pc2: flag split at
pc2 >= 3, sign split at pc2 >= 2, magnitude-class split
by the pc2-vs-pc trend) and count-dependent parent
mixing (k = 2/4/12 by context count); 1650 contexts.
Mode 5 is trialled after mode 4 at the new encode level
5 and the smallest finished payload wins, so no audio
frame regresses vs v0.55; levels 0-4 are byte-identical
to v0.55. Measured 44.1 kHz 1 s payloads vs level 4:
realistic generated suite stereo 16-bit -0.55%, mono
16-bit -0.65%, stereo 24-bit -0.16% (full 24-signal
suite -0.40% / -0.47% / -0.29%). Disclosed cost: audio
encode 1.42x level 4 (the extra full trial), decode of
mode-5 payloads 1.08x (interleaved A/B, realistic stereo
16-bit). Video is a byte-identical speed recovery of
the v0.55 adaptive sign stream (scheme-specialised
encode trial with coder state in locals, grouped
child+parent state, sized state reset, single-if
renorm): bench sizes unchanged (footage 24,846,938
bytes, 29.96% of raw, 0.85x FFV1, 0.53x x264rgb;
pan/ball/noise/demo unchanged); interleaved A/B vs
v0.55: synthetic texture encode/decode -2.4%/-2.5%,
footage default-thread encode 0.990x, decode ~0.999x;
footage single-thread neutral (encode 1.003x, decode
1.004x) and ball encode +1.0% (code-layout) disclosed.
v1-v30 files still decode bit-exact.
v0.55 adds container v30: new-mode frames exact-choose
per frame between the pooled rANS sign streams and an
adaptive-arithmetic sign stream (per-tile-reset
capped-count parent-mixed model over the winning sign
scheme's contexts, signalling charged in the choice), so
no frame regresses vs the v0.54 payload. Footage
24,895,050 -> 24,846,938 bytes (-0.19%, 29.96% of raw,
0.85x FFV1, 0.53x x264rgb), synthetic texture -0.54%;
pan/ball/demo/noise unchanged. Trade-off disclosed:
footage encode CPU 1.083x single-thread / 1.046x
default, decode 1.063x / 1.096x (interleaved A/B). This
ships the sign-only variant of the adaptive flag/sign
idea measured in v0.54 (flag+sign estimated decode
+10-30% for -0.30..-0.33%; sign-only keeps most of the
gain per event at roughly a third of that cost). v30 is
written for every 8-bit RGB stream (coded audio payload
v5 as in v29); HDR/alpha keep v29 with audio / v3
video-only; v1-v29 files still decode bit-exact. Audio
is a byte-identical speed recovery over v0.54
(48,632-check differential, levels 0-4): mode-4
rounded-residual reuse, Hann autocorrelation reuse,
batched pending-bit emit, specialised decode and PCM
deinterleave fast paths -- audio encode total CPU
0.956x v0.54 at level 4 / 0.966x at level 3, decode
0.962x (interleaved A/B, 44.1 kHz stereo 16-bit).
v0.54 is an audio speed-recovery release, bitstream
unchanged: output is byte-identical to v0.53 at every
encode level (48,632-check differential over signals x
channels x depths x frame sizes x levels, plus
small-buffer and random frames), container stays v29
with audio / v25/v3 video-only, bench video sizes
unchanged. The v0.53 level-4 trials were already
cache-deduplicated across couplings and mostly abort on
the win bound, so the work went into the inner loops:
always-inlined arithmetic-coder bit paths (the compiler
was emitting a call per coded bit), packed adaptive
state (probability + count in one word per context),
merged segment/context histogram passes, AVX2/FMA LPC
costing histograms with scalar fallback (exact integer
sums, so identical results), a provable proxy-selection
bound for long-LPC candidates, and four partial sums in
the LPC predictor. Measured interleaved A/B (44.1 kHz
stereo 16-bit, 44100- and 4096-sample frames): audio
encode total CPU 0.745x v0.53 at level 4 and 0.760x at
level 3 (median of 7, every signal faster), audio
decode 0.851x (best of 21); with plain repo flags (-O3, no -march)
level 4 is 0.793x. Level 4 therefore still costs
roughly 1.7x level 3 -- both got faster together.
Video: adaptive arithmetic coding of the flag/sign
streams was quantified exactly this cycle (per-tile
reset, seek/parallel-safe: -0.30% to -0.33% footage,
-0.86% texture, no change on pan/ball/demo/noise which
use old-mode/raw) but estimated decode +10-30% CPU and
encode +4-8% for that gain, so it was not shipped --
the video codec is unchanged.
v0.53 is a coded-audio size release (container v29,
written only for streams with audio; video-only files
stay byte-identical v25/v3 and bench video sizes are
unchanged). Audio payload v5 (entropy mode 4) refines
the payload-v4 adaptive contexts -- previous-residual
magnitude class on |prev| instead of zigzag, lower-bit
position class capped at 4, parent-context probability
mixing (4:1), slower count-based adaptation with a
minimum step, flag probabilities initialised by class --
rounds LPC prediction to nearest, and trials extra
long-LPC predictor candidates (orders up to 64, Hann/
rectangular/Welch analyses, proxy-gated) alongside the
standard pool. The level-3 trials run first and mode 4
is exact-chosen against them, so no frame regresses
against payload v4, v3, v2, v1 or PCM; encode levels
0-3 are byte-identical to v0.52. Measured 44.1 kHz
stereo 16-bit payload bytes vs v0.52 (44100-sample and
4096-sample frames): realistic generated suite
(formant speech, chord music, piano, strings, pluck,
drums, choir, mix) -1.33% aggregate, all-signal suite
-1.35%; speech-like signals only -0.1% to -0.9%, and
harmonic synthetic signals (piano -5.9% aggregate)
likely flatter the long-LPC gain vs real recordings --
the realistic aggregate is the honest guide. Mono and
24-bit configs -0.9% to -1.5%. Disclosed cost: audio
encode at the new level is ~1.76x v0.52 level 3
(interleaved A/B, median of 7; range 1.32-2.20x across
signals), decode ~1.11x. Video speed/size ideas
measured this cycle (exact-cost abort publish interval,
scattered-row abort order, EG-delta alt-costing abort,
magnitude histogram merge) all came out mixed or
slower and were rejected -- the video codec is
unchanged. v1-v28 files still decode bit-exact.
v0.52 is an audio-encode speed-recovery release,
bitstream unchanged: output is byte-identical to v0.51
at every encode level (20,161-check differential over
signals x channels x depths x frame sizes x levels,
plus small-buffer and random frames), container stays
v28 with audio / v25/v3 video-only, bench video sizes
unchanged. The four stereo couplings' eight channel
slots hold only five distinct data streams, so costing
and finished adaptive substreams are now cached by
data identity; adaptive trials abort early once a
provable lower bound on their final length passes the
current best (preserving v0.51's exact cap-rejection
behaviour), LPC residuals are reused between the two
adaptive-mode trials, and the arithmetic-coder inner
loop is mode-specialised. Measured interleaved A/B,
median of 9, 44.1 kHz stereo 16-bit level 3: encode
CPU 0.58-0.68x v0.51 across signals (silence 0.81x) (music-like
252 -> 157 ms per second of audio, speech-like
285 -> 173 ms, realistic generated speech/music
0.60-0.65x; level 2 similar), no regressions, sizes
unchanged. Video speed ideas measured this cycle
(winner-first scheme costing, binary boundary-candidate
pruning, finer magnitude abort checks) all came out
neutral-to-slower and were rejected -- the video codec
is unchanged. v1-v28 files still decode bit-exact.
v0.51 is a coded-audio size release (container v28,
written only for streams with audio; video-only files
stay byte-identical v25/v3 and bench video sizes are
unchanged). Audio payload v4 refines the adaptive
arithmetic contexts of payload v3 with residual history
(zero flag on the previous four residuals' zero pattern,
sign on the previous three sign classes, lower bits on
bit-position class; 784 contexts) and count-based
adaptation rates; both adaptive modes are actually
encoded and the smallest finished payload wins, so no
frame regresses against payload v3, v2, v1 or PCM.
Measured 44.1 kHz stereo 16-bit, 1 s, payload bytes vs
v0.50: music-like 29,800 -> 28,069 (-5.8%), transient
15,464 -> 12,350 (-20.1%), quiet 12,360 -> 10,946
(-11.4%), correlated -2.2%, sine -0.9%; speech-like,
silence, noise and DC unchanged (exact choice keeps the
v3 form). On more realistic generated signals (formant
speech, chord/kick music, inharmonic piano) the gain is
-1.1% to -4.5% -- the honest guide for real audio, since
the quiet/transient synthetic gains are inflated by
zero/sign periodicity. At the zvxenc 4096-sample frame
size: music-like -5.5%, transient -22.2%, quiet -12.3%,
speech-like -0.6%. Disclosed cost: trialling both
adaptive modes makes audio encode roughly 1.6-2.3x the
v0.50 time at 4096-sample frames (hundreds of ms per
second of stereo audio on this VM); decode is
comparable to payload v3.
Video speed ideas measured this cycle (branchless
decode renorm, exact-cost clones, unroll pragmas,
restrict qualifiers) all came out neutral-to-slower in
interleaved A/B and were rejected -- the video codec is
unchanged. v1-v27 files still decode bit-exact.
v0.50 is a coded-audio size release (container v27,
written only for streams with audio; video-only files
stay byte-identical v25/v3 and bench video sizes are
unchanged). Audio payload v3 adds adaptive binary
arithmetic residual coding (zero flag / sign / magnitude
class / lower bits, 272 adaptive contexts, no
transmitted tables) on top of the v0.49 predictors and
couplings; it is actually encoded for the best
candidates and emitted only when strictly smaller than
the best v0.49-form payload, so no frame regresses.
Measured 44.1 kHz stereo 16-bit, 1 s, payload bytes vs
v0.49: speech-like 20,263 -> 12,124 (-40%), music-like
38,983 -> 29,800 (-24%), transient 31,435 -> 15,464
(-51%), sine -44%, quiet -39%, correlated -42%;
silence, noise and DC unchanged. Honest caveat: these
synthetic residuals are small and nonstationary, which
is Rice coding's weakest case — real-audio gains will
be smaller. At the zvxenc 4096-sample frame size the
gains hold (speech-like 17,487 -> 12,798, music-like
37,848 -> 30,253). Scouted and rejected on measurement:
rANS with transmitted tables (near the entropy bound
but well above adaptive on speech/quiet/transient —
per-frame tables cannot track within-frame scale
drift), finer Rice partitions and wider context Rice.
Disclosed cost: audio encode +7-35% vs v0.49 on
compressible signals (+49% on noise, where trials
abort at the PCM cap; still tens of ms per second of
audio), decode
~5-7 ms per second of stereo. Video encode gets a
small byte-identical speed trim (fused rANS renorm,
prefetch; footage encode ~-1% interleaved A/B,
small clips within layout noise). v1-v26 files still
decode bit-exact.
v0.49 is a coded-audio size release plus a faster audio
decoder (container v26, written
only for streams with audio; video-only files stay
byte-identical v25/v3 and bench video sizes are unchanged —
ball re-encodes byte-identical at 30,699 bytes). Audio
payload v2 exact-costs two more stereo coupling modes
(left/side and right/side, next to mid/side) and a
context-Rice entropy mode (Rice parameter chosen by the
previous residual's magnitude class, 4 exact-costed ks per
channel) against the v0.48 form and PCM, so no frame
regresses. Container v26 also brings the packed v24
framing and coded audio to HDR/alpha streams (their video
payload stays the v3 codec; before, they were container v3
with PCM audio). Measured 44.1 kHz stereo 16-bit, 1 s,
file bytes vs v0.48: music-like (correlated stereo)
48,646 -> 39,006 (-19.8%), transient/bursts 61,538 ->
31,458 (-48.9%, context Rice adapts where fixed partitions
cannot), correlated probe 24,024 -> 22,654 (-5.7%),
speech-like 20,573 -> 20,286 (-1.4%); sine, quiet, silence,
noise and DC unchanged (exact choice keeps the old form).
At the zvxenc 4096-sample frame size: music-like -4.3%,
transient -4.0%, speech-like -1.2%, nothing regresses.
Scouted and rejected on measurement: adaptive-k Rice,
FLAC-style escape Rice, and a wider LPC order/shift grid
(all ~0 or worse). Disclosed cost: stereo audio encode
exact-costs 4 coupling modes instead of 2 (up to ~2x the
v0.48 audio encode time, still tens of ms per second of
audio). Audio decode is also faster: a 64-bit MSB-first bit
accumulator with clz-based unary-run decoding replaces the
bit-at-a-time reader (output identical; interleaved A/B,
10 s 44.1 kHz stereo: decode 1.18-2.5x faster across
sine/speech/music/noise/quiet-loud, 16- and 24-bit).
v1-v25 files still decode bit-exact.
v0.48 is a speed-recovery release over v0.47 with
byte-identical output (container stays v25). The big win
is audio encode: v0.47 re-ran the whole LPC analysis
(Hann window, autocorrelation, Levinson-Durbin) and
residual costing for every coupling x partition-order
combination; v0.48 analyses once per coupling/channel
(one autocorrelation to lag 32, Levinson snapshots at
each candidate order, identical floating-point summation
order), folds residuals into bit-count histograms so
exact Rice costs for every partition order come from
histogram merges, and writes unary quotients in bulk.
Interleaved A/B vs v0.47, median of 9 CPU, 1 s of
44.1 kHz stereo 16-bit: sine 897 -> 47 ms (19x),
speech-like 1229 -> 129 ms (9.6x), music-like
897 -> 74 ms (12x), noise 1218 -> 153 ms (8x);
4096-sample frames (the zvxenc frame size) 7.7-13.7x;
24-bit speech-like 6.3x. Coded sizes identical
everywhere; the audio decoder is untouched. Video:
AVX-512BW/VL present-row scans in the encoder's exact
scheme costing (runtime-dispatched, scalar/AVX2
fallbacks unchanged) — footage encode about -0.5%
single-thread in interleaved A/B pairs, ball -1.7%,
demo -5%, decode code untouched (layout noise only);
larger AVX-512 clones of the residual/costing/fused
loops all measured slower and were rejected. Bench
sizes byte-identical on every clip (footage
24,895,050 bytes, 30.01% of raw, 0.85x FFV1, 0.53x
x264rgb; official bench median of 3, bit-exact:
footage enc 8.90 s dec 3.40 s, FFV1 2.07/2.18).
v0.47 adds lossless coded audio (container v25 = v24 plus
coded audio frames signalled by frame_no bit 31; PCM and
video frames byte-identical to v24, packed index unchanged).
Each audio frame exact-costs fixed predictors, LPC orders
4-32, constant mode, Rice partitions and mid/side coupling,
and is written coded only when strictly smaller than PCM
including signalling, so audio never regresses. Measured
44.1 kHz stereo 16-bit, 1 s: sine 176,400 -> 24,390 bytes
(13.8% of PCM), speech-like 54.7%, music-like 61.6%, quiet
36.8%, silence 99 bytes, white noise 93.6% (PCM fallback
bounds the worst case at 100%). Also a 1-lane rANS gate for
small tiles (estimated <1024 bytes, at most 16,384 px) and
byte-identical AVX2 encode clones (tile residuals, exact
scheme costing, fused phase-B; footage encode about -1%
single-thread in interleaved A/B, decode neutral, texture
decode +1.3% single-thread layout noise disclosed). Bench
video sizes are unchanged from v0.46 on every clip (footage
24,895,050 bytes, 30.01% of raw, 0.85x FFV1, 0.53x x264rgb;
official bench median of 3, bit-exact: footage enc 8.83 s
dec 3.59 s, FFV1 2.20/2.18). HDR/alpha stay container v3
(PCM audio there); v1-v24 files still decode bit-exact.
v0.46 is a speed-recovery release over v0.45 with
byte-identical output (container stays v24), merging two
parallel tracks. Encode: on large frames the flag/sign
scheme histograms merge into the union histograms (the
flag45 lo rows gain a wmag7 split so flag scheme 2
derives by summation; the sign mega-union gains a
wwsign3 split so sign scheme 8 derives), removing
per-symbol increments; fused phase-B clones for the
sign8 winners f4/m7/s8/t0 and f4/m1/s8/t0 (sign8 wins
22/30 footage frames but had no clone); mag5 feature
rows; AVX2 present-row scans over the enlarged union
arrays. Decode: old-mode RGB frequency-table rows
compact from stride 1024 to 512 (120 KB vs 240 KB),
and AVX2+BMI2 clones of the generic new-mode RGB loops
for tiles of at least 100,000 pixels (the texture/pan
path; small tiles keep the scalar loop, where the
clones measured neutral-to-slower). Merged interleaved
A/B vs v0.45, median of 5 CPU: footage encode -0.7%
single-thread / -1.8% default threads, decode -0.4% /
+0.7% (neutral within code-layout noise — the
specialised footage loops are untouched); pan decode
-2.3%, ball encode -2.1%, demo encode -2.0%, texture
encode -1.3% / decode -0.6% single-thread. Disclosed:
pan encode +0.9% single-thread, noise encode +0.3%
and texture encode neutral at default threads (the
encode track alone measured noise/texture-default
~1-2% slower; the merged layout shifted it), demo
decode +0.5%; several figures are within run-to-run
spread on this shared VM. Sizes byte-identical on
every clip (footage still 30.01% of raw, 0.85x FFV1,
0.53x x264rgb; demo file unchanged). Official bench
median of 3, bit-exact: footage encode 8.90 s decode
3.60 s (FFV1 2.19/2.32).
v0.45 is container v24 plus the v23 payload codec, merging
two parallel tracks. Container v24 (8-bit RGB; HDR/alpha
stay v3) packs the header/descriptors (uvarint dimensions,
one packed video byte, audio channels in a packed byte with
a >63-channel escape), the frame header (one packed
uvarint: payload_len<<2 | tag, explicit frame number as a
following uvarint), the index (entries tile the frame
region exactly; delta<<3 | flags per entry) and the footer
(metadata_len/index_len uvarints + tail_len byte, counted
back from EOF; non-tiling entries fall back to the legacy
`ZVXI` index, told apart by magic + exact region bounds).
Payload v23: lane-gated rANS tiles (tile-header lane code;
2 lanes for coded tiles estimated under 4096 bytes, 4
otherwise — the per-stream state header halves where the
flush dominates), sign scheme 8 (sign3 x WW-sign, 7290
contexts, ext bit 6 with sign field 3, exact-costed
including the ext byte), old-mode EG dk=-2 (old-field
value 3; exact-costed, wins rarely — the scout model's
ball/demo gain was against a dk=0-only base), and encode
speed work (always_inline emit, pool/threading with the
calling thread working and a default cap at online CPUs,
exact-division binary costing, AVX2 clones). Sizes vs
v0.44: footage -4,201 bytes (24,895,050, 30.01% of
raw, 0.85x FFV1), pan -1,513 (-6.3%), ball -589 (-1.9%),
demo -301 (15,352 bytes), texture -45, noise -92; no clip
regresses. Interleaved A/B vs v0.44, median of 5 CPU:
footage encode -1.3% single-thread / -3.3% default,
decode -1.7% / -2.0% (sign8 specialised loops; the first
merged decode was +9% before them); pan encode +0.4% /
-4.2%, decode +0.4% / +2.2% (lane-gated tiles; inter/
sparse lane variants added after a +4-9% first merge);
ball/demo encode/decode within ~1-3% either way. Old
containers v1-v23 still decode and seek bit-exact;
corrupt v24 framing is rejected (canonical uvarints,
tiling/cross-checks; 3,000-run fuzz + 800 ASan/UBSan,
0 crashes).
v0.44 is container work plus encode speed, merging two
parallel tracks. Container v23 (8-bit RGB; HDR/alpha stay
v3) compacts the framing around the unchanged v22 payload
codec: a frame header is now a 1-byte tag (`V`/`A` implicit
frame number, lowercase `v`/`a` with an explicit uvarint
number for gaps/restarts; video and audio count separately)
plus a uvarint payload length, and the index (`ZVXJ` footer)
stores uvarint offset-deltas + a flags byte per entry, with
payload length recovered from and cross-checked against the
frame header (non-compactable entries fall back to a legacy
`ZVXI` index inside the v23 file). Payload bytes are
byte-identical to v0.43; only framing shrinks: footage
-726 bytes (24,899,251, still 30.02% of raw, 0.85x FFV1,
0.53x x264rgb), pan -785 (-3.2%), ball -1,565 (-4.8%),
demo -785 (15,653 bytes, -4.8%), texture -294, noise -726;
no clip regresses. Old containers v1-v22 still decode and
seek bit-exact; corrupt v23 framing is rejected (canonical
uvarints, bounds/type/frame-number cross-checks; 6,468-run
fuzz, 0 crashes). API note: implicit frame numbers need
state, so sequential I/O moves to `zvx_container_state` +
the `_ex` frame/index functions; the legacy frame API keeps
its exact behaviour on <= v22 files and returns
`ZVX_ERR_BAD_PARAM` on v23 instead of misreading it.
Encode also gets byte-identical speed work in codec22.c
(exact-cost micro-optimisations, direct penta/pair
prediction indexing): interleaved A/B vs v0.43, median of
5 CPU, footage encode -0.9% single-thread / -1.7% default,
noise -5.9%, texture -2.4%, ball -1.3%, demo -1.9%, pan
neutral single-thread / -3.5% default; decode unchanged.
A flag-union histogram bundle was measured and rejected
(default-threads regression). Official bench median of 3,
bit-exact: footage encode 9.39 s decode 3.39 s (FFV1
2.11/1.92).
v0.43 is a speed-recovery release over v0.42 with
byte-identical output (container stays v22), merging two
parallel tracks. Encode: exact scheme costing now costs
only context rows that actually occur (most rows are
empty; empty rows contribute their exact table cost),
with derived mag1/flag6-hi histograms on large frames,
shared flag 4-7 lo-row costing, snap-evaluation
skipping, binary candidate dedupe and phase-B
scheme-constant clones. Decode: the eighth schemes made
mag7 the winner on real footage (27/30 frames
f4/m7/s3/t0) but only m1 had specialised loops, so
f4/m7/s3/t0 gets specialised scalar + AVX2/BMI2 Ylift
loops, early mag/sign contexts generalise to sign3
frames, and neighbour-state stores are scheme-gated.
Merged interleaved A/B vs v0.42, median of 5 CPU:
footage encode -6.1% single-thread / -5.4% default
(CPU), decode -9.0% / -9.3%; encode also pan -4.5%,
ball -15.7%, noise -8.5%, demo -11.3%, texture -13.4%
(single-thread). Disclosed: pan decode +0.5%, ball
decode +0.6% and texture decode +2.0% single-thread
(within run-to-run spread; no old-mode/RGB-generic
path changed except gated-store tests). Sizes
byte-identical on every clip (footage still 30.02% of
raw, 0.85x FFV1, 0.53x x264rgb).
v0.42 is size work again (container v22), merging two
parallel tracks: an eighth exact-costed context scheme
per stream (flag hi rows split by NE-nonzero, sign by
N-magnitude >= 2, magnitude 1 by checkerboard phase,
tail 4 by NW-nonzero), old-mode table-quantization
shifts {0,1,2,3,4,5} jointly exact-costed with an
Exp-Golomb order delta, a new-mode EG-order choice and
mode/MV section variants 2a/2b signalled by a second
extension byte (all exact-costed including the byte),
a gradient-branch predictor retune split by domain
(ported to every SIMD core), the Ylift c2 coefficient
5/16 -> 85/256, an RGB branch-0/1 predictor term
signalled per frame, and encoder-only mode-decision
calibration (lambda 20480, intra x1.025, inter x1.20)
with motion-search multistart seeds. Footage -0.09%
(30.05% -> 30.02% of raw), pan -1.9%, ball -2.4%, demo
-2.3%, a synthetic texture clip -0.82%, noise -0.24%;
no bench clip regresses. The size win costs speed:
interleaved A/B vs v0.41 on footage, median of 5 CPU,
encode +7.8% and decode +8.0% (the eighth schemes and
EG/quant costing on encode; generic scheme loops in
place of the specialised f4/m1/s3 decode path).
v0.41 is a speed-recovery release over v0.40 with
byte-identical output (container stays v21), merging two
parallel tracks. Encode: magnitude and sign scheme
histograms are stored as single union histograms (the
seventh schemes derived from them) on frames of at
least 262,144 pixels, binary table costing uses
Exp-Golomb length tables, and phase-B context
derivation gets fused fast paths for schemes 5/6.
Decode: the AVX2 specialised Ylift loops drop RGB-only
aux bits, reuse gradient diffs for activity, compile
with BMI2 and dispatch on AVX2+BMI2 (scalar specialised
fallback otherwise), and rANS renorm is an if-if
instead of a loop (at most two bytes by construction).
Merged interleaved A/B vs v0.40, median of 5 CPU:
footage decode -2.6% single-thread / -2.8% default;
encode is neutral within host-load noise on footage
(pan/noise/demo measured 1-7% faster in the encode
track's own A/B, ball ~1-2% slower); sizes
byte-identical on every clip (footage still 30.05% of
raw, 0.85x FFV1, 0.53x x264rgb).
v0.40 is size work again (container v21), merging two
parallel tracks: chroma-lift Ylift (channel 2 becomes
(B−G) − 5(R−G)/16, with a retuned cross-channel term),
RGB-only mode-shift bias splits, two gradient-branch
predictor terms, a flag-first frame payload (the u32
width/height prefix is gone), a mode/MV section variant
exact-costed against the base coded section and the raw
bitmaps, retuned table-quantization sets (old-mode
shift 3, magnitude {0,3,4,5}, sign {0,3,5,7}, flag
table EG(8−shift)), and a seventh exact-costed context
scheme per stream (flag hi rows split by WW-nonzero,
magnitude by wmag7 × nemag5, sign split by N-magnitude
>= 2, tail by nemag5 × wmag5). Footage -0.31% (30.14%
-> 30.05% of raw), pan -4.3%, ball -2.6%, demo -2.7%,
a synthetic texture clip -0.87%, noise -0.003%; no
bench clip regresses. Speed is roughly unchanged within host-load noise (footage enc 8.98 s / dec 3.30 s in this bench vs 7.82 / 3.74 for v0.39 and FFV1 2.16 / 1.87; no interleaved A/B was run for this size release).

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

`demo/gradient-ball.zvx` is a 320×240, 30-frame clip (15,352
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
frequency tables pooled per frame and stored as packed
bitstreams. Predicted frames store modes and
median-predicted motion vectors either as raw bitmaps or,
when smaller, as one adaptive arithmetic-coded section. The full design, including the
ideas that were measured and rejected, is in [SPEC.md](SPEC.md).

## Project status

ZVX is developed in small, measured, incremental releases
(v0.2, v0.3, …), each one benchmarked against FFV1 and lossless
x264rgb before it ships. Current state: **v0.105** — smaller than
FFV1 on real footage (0.85×), still slower; closing the speed
gap is the active work. (v0.105 is byte-identical speed
recovery: audio single-add shared accumulators +
AVX-512 residual zigzag, level-21 encode 0.9821x
v0.104 paired same-binary (level 20 0.9799x, A/A
0.9960, sizes unchanged, decode untouched), video no
speed change (mag histogram layout candidates
measured/rejected); v0.104 was byte-identical speed
recovery: audio AVX-512 candidate/weighted proxy scans
+ unrolled histogram prune, level-21 encode 0.9825x
v0.103 paired same-binary (level 20 0.9765x, A/A
0.9900, sizes unchanged, decode untouched), video no
speed change (three candidates measured/rejected),
both v0.103-review UBSan pointer-arithmetic reports
fixed byte-identically; v0.103 was audio
compile-time-specialised fused-costing clones,
level-21 encode 0.9760x, video sampled-gate
kind-skip + branchless adaptive flag/sign decode;
v0.102 was
audio packed PDEP histograms in Rice costing,
level-21 encode 0.9874x, video linear-form
histogram indices; v0.101 was
audio shared context states in fused costing
walks, level-21 encode 0.9148x, video fused-encode
prefetch distance 48; v0.100 was audio AVX-512
pitch proxy walks, level-21 encode 0.8850x, video
branchless adaptive range update;
v0.99 was audio pc<7 parent sharing + unrolled pitch
proxy walks, level-21 encode 0.9776x, video cached
dominant snap terms + unrolled snap loop; v0.98 was
audio pitch fast paths for every coupling, level-21
encode 0.9507x, video exact batched-swap
other-marginals; v0.97 was audio register-blocked LPC
sums + AVX2 cand_proxy, level-21 encode 0.9825x,
video lazy binary candidates + snap delta hoist,
sizes unchanged.)
v0.90 is encoder-only audio
level 19 (FIR proxy trial gate 1024/2048 -> 256/512,
exact-chosen vs level 18; container stays v45, payload
unchanged, levels 0-18 byte-identical): suite -0.029%
vs level 18 same-build (5,640,825 vs 5,642,478 bytes),
piano 24-bit -0.176% (~0.930x FLAC-12 derived), encode
1.131x level 18 disclosed (ambient 1.50, zero gain
there), decode neutral; video unchanged.
v0.89 is byte-identical speed
recovery: audio level-18 encode 0.919x v0.88 (fused
pc7+pc11 trial costing, per-signal 0.905-0.968, all
faster; level-18/level-17 ~1.70x derived, was 1.855x),
decode unchanged, sizes unchanged; video unchanged.
v0.88, container v45 with audio, adds entropy mode 20 (pc-to-11 adaptive contexts, extended header) audio payload v19: rock -1.753%, piano 24-bit -0.405% (~0.936x FLAC-12 derived), suite aggregate -0.176% vs v0.87 level 17, level-18 encode 1.43-2.01x level 17 disclosed, decode neutral; video gate_estimates histogram cache, byte-identical, encode CPU ~0.994x footage default threads (single-thread neutral disclosed), sizes unchanged. v0.87 is byte-identical speed
recovery: video old-mode lower-bound abort + finer
abort checks, footage encode CPU 0.933x v0.86
single-thread (pan neutral disclosed); audio level-17
encode 0.992x v0.86 (piano/rock within control noise
disclosed), decode untouched, sizes unchanged.
v0.86, container v44 with
audio, adds segmented FIR weighted-coupling (mode 19)
audio payload v18: piano 24-bit -0.090%, suite
aggregate -0.015% vs v0.85 level 16, piano 24-bit
~0.940x FLAC-12 derived, level-17 encode 1.12-1.37x
stereo disclosed, decode ~unchanged; video
proven-lower-bound scheme-costing abort,
byte-identical, footage encode CPU 0.931x v0.85
single-thread (pan/ball neutral disclosed), sizes
unchanged.
v0.85 is byte-identical speed
recovery: audio level-16 FIR gain proxy AVX2-vectorised +
widened exact int32 admission bound, level-16 encode
0.786-0.927x v0.84 stereo paired (mono speech 1.010 disclosed,
level-16/level-15 overhead ~1.07-1.34x was 1.32-1.48x, decode
untouched, sizes byte-identical); video unchanged,
scheme-ordering hint measured byte-identical but gain vanished
under same-binary control and rejected, sizes unchanged.
v0.84, container v43 with
audio, adds FIR weighted-coupling (mode 18) audio
payload v17: piano 24-bit -0.185%, suite aggregate
-0.035% vs v0.83 level 15, piano 24-bit ~0.941x
FLAC-12 derived, level-16 encode 1.32-1.48x stereo
disclosed, decode ~unchanged; video unchanged,
flag-adaptive packed-count repacking and fused-encode
prefetch gating measured byte-identical but
neutral-to-slower on footage and rejected, sizes
unchanged.
v0.83 is byte-identical speed
recovery: audio plain-coupling pitch-cache lookup + gbest-limit
exclusion + partial-lo refinement, level-15 encode 0.972-0.991x
v0.82 on ambient/music/live-room/rock/piano (electronic 1.000x,
mono 1.018x disclosed; level 14 mostly faster, music 1.012x
disclosed, decode untouched); video unchanged, packed encode
neighbour-feature rows measured slower and rejected, sizes
unchanged.
v0.82 is byte-identical speed
recovery: audio partial proven-interval caching, level-15 encode
0.967-0.978x v0.81 on electronic/piano/rock/music (ambient 0.996x,
live-room 1.012x, mono 1.029x bimodal disclosed; level 14 neutral
disclosed, decode untouched); video unchanged, snap-pruning and
swap-skip measured slower and rejected, sizes unchanged.
v0.81 is byte-identical speed
recovery: audio pitch-trial interval caching with deferred
reconstruction, level-15 encode 0.957-0.988x v0.80 on most stereo
signals (rock 1.001x / mono 1.002x neutral disclosed, decode
untouched); video exact_cost wide-row water-level adjustment +
block swap scan, texture encode CLI single-thread 0.787x /
default 0.846x, footage default 1.002x / ball 1.017x neutral
disclosed, sizes unchanged.
v0.80 is byte-identical speed
recovery: audio plain-adaptive interval caching, level-15 encode
0.965-0.984x v0.79 on live-room/music/electronic/rock (ambient
1.003x / piano 24-bit 1.018x / mono 1.009x neutral disclosed,
decode untouched); video tightened provable flag-skip bound +
parallel redo, footage encode single-thread wall 0.951x / CPU
0.956x, default CPU 0.983x, other clips neutral, sizes unchanged.
v0.79 is byte-identical speed
recovery: audio level-15 encode 0.777-0.933x v0.78 stereo
(exact gain-search sharing, AVX2 proxy scan, identical-side
coupling skip; level 14 0.943-0.989x on most signals,
electronic 1.014x / mono 1.011x disclosed as noise, decode
untouched); video exact_cost candidate ordering + mag-memo
hash, harness single-thread texture 0.978x / ball 0.974x,
footage neutral in the full build (1.000x CPU; harness
1.004-1.013x layout effect disclosed), sizes unchanged.
v0.78, container v42 with
audio, adds fine-gain weighted-coupling (mode 17)
audio payload v16: piano 24-bit -0.624%, suite
aggregate -0.053% vs v0.77 level 14, piano 24-bit
0.943x FLAC-12, level-15 encode 1.29-1.35x stereo
disclosed, decode ~1.00x; video encode tile phases
largest-tile-first, byte-identical, encode wall
0.977-0.985x on pan/footage/ball, noise +2.0%
disclosed, sizes unchanged.
v0.77 is byte-identical speed
recovery: audio interval-first pitch selection, level-14
encode 0.976-0.989x v0.76 on pitch-relevant signals
(rock 1.012x / mono speech 1.014x disclosed), level 13
0.944-0.999x on six of seven, decode untouched; video
largest-tile-first decode order + decode default thread
cap min(16, 1.5x online CPUs), pan decode wall 0.933x at
default threads, footage decode 0.997x, footage encode
1.038x wall / 1.022x CPU layout effect disclosed, sizes
unchanged.
v0.76 is byte-identical speed
recovery: audio level-14 encode 0.663-0.817x v0.75
(pitch-result cache with lag-source keying, weighted-base
cache sharing, AVX2 lag-search dot; level 13 0.874-0.971x,
decode untouched, level-14/13 overhead now 1.21-1.56x);
video older codecs (incl. HDR/alpha) default to
min(16, 2x online CPUs) threads with dynamic job grabbing
(alpha encode wall 0.899x, HDR10 0.881x on this 4-vCPU VM),
sizes unchanged.
v0.75, container v41 with
audio, adds pitch segment/lag-variant (mode 16) audio
payload v15: piano 24-bit -0.140%, electronic 16-bit
-0.105%, suite aggregate -0.034% vs v0.74 level 13,
beating FLAC-12 by 2.7-6.6% on the quoted signals,
level-14 encode 1.39-1.89x disclosed, decode neutral (0.98-1.02x);
video unchanged, sizes unchanged.
v0.74 is byte-identical speed
recovery: audio level-13 encode 0.79-0.97x v0.73
(shared weighted-coupling base caches, proven
lower-bound caching of losing pitch trials), level 12
neutral, decode untouched; video default-thread encode
0.62-0.68x wall on footage/texture/pan from a
persistent worker pool (ZVX_POOL=0 opts out; workers
live for the process lifetime and concurrent
instances' phases serialise, disclosed), texture
decode 0.960x / encode 0.983x single-thread, sizes
unchanged.
v0.73, container v40 with
audio, adds segmented pitch-adaptive (mode 14) and
weighted-coupling (mode 15) audio payload v14: piano
24-bit -1.08%, live-room -0.17%, suite aggregate
-0.110% vs v0.72 level 12, beating FLAC-12 by
2.7-6.5% on the quoted signals, level-13 encode much
slower (1.61-1.79x stereo) disclosed, decode
neutral; video unchanged,
sizes unchanged.
v0.72 is byte-identical speed
recovery: audio level-12 encode 0.921-0.965x v0.71
(shared pitch-trial preparation + mode-13 splice;
recovers roughly a third to a half of the
level-12/level-11 overhead), level 11 neutral, decode
untouched; video encode paired 0.991x footage / 0.978x
noise single-thread (binary-row memo in exact_cost;
texture/ball neutral pooled, disclosed), decode
untouched, sizes unchanged.
v0.71, container v39 with
audio, adds 3-tap pitch-adaptive audio payload v13
(mode 13): piano 24-bit -0.60%, ambient -0.20%,
suite aggregate -0.077% vs v0.70 level 11, beating
FLAC-12 by 2.6-6.5% on the quoted signals, level-12
encode 1.025-1.164x disclosed, decode neutral;
video byte-identical encode speed recovery (footage
0.995x, texture 0.984x single-thread interleaved
A/B, ball neutral, decode untouched), sizes
unchanged.
v0.70, container v38 with
audio, adds pitch-adaptive audio payload v12
(mode 12): piano 24-bit -0.70%, electronic -0.55%,
music 16-bit -0.16%, suite aggregate -0.15% vs v0.69
level 10, beating FLAC-12 by 2.6-6.3% on the quoted
signals, level-11 encode +8..+34% and music decode up
to +43% disclosed; video byte-identical encode speed
recovery (footage 0.994x, texture 0.995x single-thread
interleaved A/B, decode untouched), sizes unchanged.
v0.69 is byte-identical speed
recovery: audio level-10 encode 0.944-0.980x v0.68 by
ideal-length-interval costing of mode 11 variants,
video encode ~1% faster footage/texture and ~1.5%
pan/noise single-thread (ball neutral), sizes
unchanged. v0.68, container v37 with
audio, adds segmented-adaptive audio payload v11
(mode 11): piano 24-bit -0.54%, music 4-in-16-bit
-0.39%, speech 8-in-16-bit -0.35%, music 16-bit
-0.11% vs v0.67 level 9, beating FLAC-12 by
2.5-6.2% on the quoted signals, level-10 encode
1.15-1.39x and speech decode up to 1.29-1.31x
disclosed; video byte-identical encode speed
recovery (~0.5% footage/texture, ~1% pan/noise,
ball neutral), sizes unchanged. v0.67 is byte-identical
speed recovery: video encode 0.959x footage /
0.913x texture single-thread (exact_cost swap-scan
and split-search trims), audio encode 0.966-0.992x
at levels 8-9 (level 4 neutral) and decode
0.942-0.980x v0.66 (parent-context
closed forms), sizes unchanged. v0.66, container v36 with
audio, adds shifted-stream standard-candidate audio
payload v10 (modes 9/10): 8-in-16-bit music -6.10%,
piano -7.11%, ambient -6.58% vs v0.65 level 8,
gated-off material identical, level-9 encode
1.07-1.12x on qualifying material disclosed; video
tail/old-mode row memo measured slower and rejected,
sizes unchanged. v0.65 is byte-identical speed
recovery: audio encode 0.89-0.95x v0.64 at levels 4-8
(exact AVX2/FMA adaptive-trial residuals), video encode
~0.7-1.4% faster on footage/texture (exact_cost
magnitude-row memo), sizes unchanged. v0.64 is
byte-identical speed recovery: adaptive audio decode
0.943-0.982x v0.63 by per-mode residual loops + exact
AVX2/FMA LPC prediction, sizes unchanged; video
present-row tracking measured slower and rejected. v0.63, container v35 with
audio, adds mode-4-context wasted-bits audio payload
v9: 16-in-24-bit material -0.29% aggregate vs v0.62,
beating FLAC-12 on the wasted suite, encode +9-19%
level 8 vs 7 on wasted material disclosed; video
tail-event deferral, byte-identical, footage encode
~0.993x. v0.62 is byte-identical speed recovery: audio
adaptive candidates costed by proven ideal-length
interval instead of full trial encodes, audio encode
0.68-0.86x v0.61 at levels 5-7, sizes unchanged; video
sign+flag adaptive trials combined into one pass,
footage encode ~0.995x. v0.61, container v34 with
audio, adds wasted-bits adaptive audio payload v8:
16-in-24-bit material -2.51% aggregate vs v0.60,
beating FLAC-12 by 2.7-26.3%, encode 1.12-1.27x level 6
on wasted material disclosed; also fixes decoding of
v0.59/v0.60 segmented-Rice payloads with a transient at
a segment boundary; video unchanged. v0.60 is byte-identical speed recovery: level-6 audio
encode 0.885-0.976x v0.59, video skip-clone compile cost
trimmed, sizes unchanged. v0.59, container v33 with
audio, adds segmented-Rice audio payload v7 with
wasted-bits shifting: 24-bit speech -1.46% / music
-0.53% vs v0.58, beating FLAC-12 on the whole audio
suite, encode 1.13-1.53x level 5 disclosed; video
byte-identical with decode speed recovery (footage
decode 0.971x single-thread). v0.58, container v32 for
8-bit RGB, adds the exact-chosen adaptive-arithmetic
flag stream jointly with sign: footage -0.061% at
decode 1.109x/1.044x single/default threads, disclosed;
audio validated vs FLAC, level 4 the sweet spot.
v0.57 is a byte-identical speed
recovery: footage encode 0.962x/0.951x single/default
threads via the provable sign-skip, audio level-5 mono
encode 0.910x / stereo decode 0.935x; sizes unchanged.
v0.56, container v31 with audio,
adds coded audio payload v6 (realistic stereo 16-bit
-0.55% vs v0.55 at 1.42x audio encode / 1.08x decode,
disclosed) plus a byte-identical adaptive-sign video
speed recovery (texture -2.4%/-2.5% encode/decode,
footage ~neutral); video-only files byte-identical to
v0.55. v0.55, container v30, adds the
exact-chosen adaptive-arithmetic sign stream (footage
-0.19% at +5-9% footage CPU, disclosed) plus
byte-identical audio speed recovery (~4% faster).
v0.54 is an audio speed-recovery
release, byte-identical output to v0.53, container v29
with audio: audio encode ~25% faster at levels 3/4,
decode ~15% faster; video unchanged. v0.53, container v29 with audio,
adds payload v5 to coded audio; video unchanged.
v0.52 is an audio-encode
speed-recovery release, byte-identical output to v0.51,
container v28 with audio. v0.51, container v28 with audio,
refines the adaptive-arithmetic audio contexts; video
unchanged. v0.50, container v27 with audio,
adds adaptive arithmetic residual coding to coded audio;
video sizes unchanged, encode ~-1%. v0.49, container v26
with audio, adds left/side + right/side coupling and
context Rice to coded audio and brings packed framing +
coded audio to HDR/alpha; video sizes unchanged. v0.48
is a speed-recovery
release over v0.47 with byte-identical output, container
v25: audio encode 6-19x faster (cached LPC analysis +
histogram Rice costing), AVX-512 present-row scans
(footage encode about -0.5% single-thread A/B). v0.47,
container v25, adds lossless
coded audio with exact-choice PCM fallback, a small-tile
1-lane gate and AVX2 encode clones; bench video sizes
unchanged. v0.46 is a speed-recovery
release over v0.45 with byte-identical output, container
v24: footage encode -0.7%/-1.8% CPU single/default thread
in merged interleaved A/B, decode neutral. v0.45, container v24, packs the
framing and adds lane-gated tiles + sign scheme 8
(footage -4,201 bytes, pan -6.3%, demo -301) with encode
speed work. v0.44, container v23, compacts
frame headers + index around the unchanged v22 payload
codec (footage -726 bytes, demo -4.8%) and adds
byte-identical encode speed work. v0.43 is a speed-recovery
release over v0.42 with byte-identical output, container
v22: footage encode -6.1% and decode -9.0% CPU
single-thread in merged interleaved A/B. v0.42, container v22, is the
size release described above: footage 30.05% -> 30.02%
of raw, pan -1.9%, ball -2.4%, demo -2.3%, texture
-0.82%, noise -0.24%. v0.41 is a speed-recovery
release over v0.40 with byte-identical output, container
v21. v0.40, container v21, is the
size release described above: footage 30.14% -> 30.05%
of raw, pan -4.3%, ball/demo about -2.7%, texture
-0.87%. v0.39 is a speed-recovery
release over v0.38 with byte-identical output, container
v20. v0.38, container v20, is the
size release described above: footage
30.15% -> 30.14% of raw, pan -7.7%, ball/demo about
-6%, texture -0.5%.
v0.37 is a speed-recovery
release over v0.36 with byte-identical output, container
v19. v0.36, container v19, is the size
release described above: footage 30.36% -> 30.15% of raw,
pan -50%, ball/demo about -10%, texture -2.0%, encode
slower as measured there. v0.35 is a speed-recovery
release over v0.34 with byte-identical output, container
v18. v0.34, container v18, is the size
release described above: footage 30.47% -> 30.36% of raw,
texture -4.0%, encode/decode slower as measured there.
v0.33 and v0.32 were speed-recovery releases over v0.31
with byte-identical output.
v0.31 exact-costs
per-stream new-mode context schemes per frame, signalled in
one scheme byte; footage 30.48% -> 30.47% of raw, synthetic
texture -16.7%, pan/ball/demo/noise unchanged, encode/decode
slower on footage as measured above. v0.30 stored the pooled
frequency tables as packed bitstreams; v0.29 reallocated the
new entropy mode's contexts to neighbour-residual features;
v0.28 added the Ylift colour transform.)
Known limitations: playback is via the command-line tools
(no player/ffmpeg integration yet).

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
