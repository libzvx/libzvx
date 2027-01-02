# ZVX — Zero-loss Video eXtended

## Specification v0.105 (DRAFT)

- **Format name:** ZVX — *Zero-loss Video eXtended*
- **File extension:** `.zvx`
- **MIME type:** `video/x-zvx` (proposed)
- **Magic bytes:** `ZVX1` (`0x5A 0x56 0x58 0x31`) at offset 0
- **License:** MIT (see LICENSE)
- **Status:** DRAFT — open questions marked with [?]. libzvx
  0.105.0 is speed recovery only, bitstream unchanged,
  every output byte-identical to 0.104.0: container
  stays v45 with audio (payload v19 unchanged),
  v32/v3 video-only; bench sizes unchanged (footage
  24,831,859 bytes, 29.94% of raw, 0.85x FFV1; audio
  suite level 21 5,629,524 bytes unchanged). Audio:
  single-add shared accumulators in fused-costing
  walks + AVX-512 residual zigzag (runtime-gated,
  scalar fallback); level-21 encode 0.9821x v0.104
  paired same-binary toggle (level 20 0.9799x, A/A
  0.9960, rock 1.0146 disclosed), decode untouched.
  Video: no speed change (mag histogram layout
  candidates measured slower/mixed, rejected). No
  format change.
  0.104.0 is speed recovery only, bitstream unchanged,
  every output byte-identical to 0.103.0: container
  stays v45 with audio (payload v19 unchanged),
  v32/v3 video-only; bench sizes unchanged (footage
  24,831,859 bytes, 29.94% of raw, 0.85x FFV1; audio
  suite level 21 5,629,524 bytes unchanged). Audio:
  AVX-512 candidate/weighted-coupling proxy scans
  (runtime-gated, AVX2 fallback) + unrolled 3-variant
  histogram prune; level-21 encode 0.9825x v0.103
  paired same-binary toggle (level 20 0.9765x, A/A
  0.9900, none regressed), decode untouched. Video:
  no speed change (three candidates measured within
  noise or slower, rejected). Both v0.103-review
  UBSan pointer-arithmetic reports fixed byte-
  identically. No format change.
  0.103.0 is speed recovery only, bitstream unchanged,
  every output byte-identical to 0.102.0: container
  stays v45 with audio (payload v19 unchanged),
  v32/v3 video-only; bench sizes unchanged (footage
  24,831,859 bytes, 29.94% of raw, 0.85x FFV1; audio
  suite level 21 5,629,524 bytes unchanged). Audio:
  compile-time-specialised fused-costing clones +
  per-mode encode/cost loop functions; level-21
  encode 0.9760x v0.102 paired same-binary toggle
  (level 20 0.9856x, A/A 1.0034, speech16 noise
  disclosed), decode untouched. Video: sampled-gate
  kind-skip + branchless adaptive flag/sign decode,
  byte-identical; encode CPU t1 footage 0.9899,
  texture 0.9908, pan 0.9971, ball 0.9844, noise
  0.9807 same-binary, decode texture ~0.93 implied,
  noise 1.0118 disclosed. No format change.
  0.102.0 is speed recovery only, bitstream unchanged,
  every output byte-identical to 0.101.0: container
  stays v45 with audio (payload v19 unchanged),
  v32/v3 video-only; bench sizes unchanged (footage
  24,831,859 bytes, 29.94% of raw, 0.85x FFV1; audio
  suite level 21 5,629,524 bytes unchanged). Audio:
  packed PDEP histograms in Rice costing (BMI2-gated,
  v0.101 fallback); level-21 encode 0.9874x v0.101
  paired same-binary toggle (level 20 0.9803x,
  A/A 0.9977), decode untouched. Video: linear-form
  nonzero-symbol histogram indices + adaptive-trial
  trims, byte-identical; pan encode CPU 0.9886
  same-binary, noise slightly slower disclosed.
  No format change.
  0.101.0 is speed recovery only, bitstream unchanged,
  every output byte-identical to 0.100.0: container
  stays v45 with audio (payload v19 unchanged),
  v32/v3 video-only; bench sizes unchanged (footage
  24,831,859 bytes, 29.94% of raw, 0.85x FFV1; audio
  suite level 21 5,629,524 bytes unchanged). Audio:
  shared context states in fused costing walks;
  level-21 encode 0.9148x v0.100 paired same-binary
  toggle (level 20 0.9181x, A/A 0.9957, piano24
  disclosed), decode untouched. Video: fused-encode
  prefetch distance 24 -> 48 symbols, byte-identical;
  texture encode CPU 0.9901 / footage 0.9903
  single-thread same-binary, pan slightly slower
  disclosed. No format change.
  0.100.0 is speed recovery only, bitstream unchanged,
  every output byte-identical to 0.99.0: container
  stays v45 with audio (payload v19 unchanged),
  v32/v3 video-only; bench sizes unchanged (footage
  24,831,859 bytes, 29.94% of raw, 0.85x FFV1; audio
  suite level 21 5,629,524 bytes unchanged). Audio:
  AVX-512 pitch proxy walks (AVX-512F+DQ+CD gated,
  scalar fallback); level-21 encode 0.8850x v0.99
  paired same-binary toggle (level 20 0.8864x,
  A/A 0.9876), decode untouched. Video: branchless
  adaptive range update + always_inline context
  helpers, byte-identical; texture encode CPU 0.9947 /
  footage 0.9946 single-thread same-binary, pan/noise
  slightly slower disclosed. No format change.
  0.99.0 is speed recovery only, bitstream unchanged,
  every output byte-identical to 0.98.0: container
  stays v45 with audio (payload v19 unchanged),
  v32/v3 video-only; bench sizes unchanged (footage
  24,831,859 bytes, 29.94% of raw, 0.85x FFV1; audio
  suite level 21 5,629,524 bytes unchanged). Audio:
  pc<7 flag/sign parent sharing in fused costing +
  unrolled pitch proxy walks + pending==0 fast emit;
  level-21 encode 0.9776x v0.98 paired same-binary
  toggle (level 20 0.9624x, A/A 1.0054), decode
  untouched. Video: cached dominant snap terms +
  unrolled snap loop + table gap EG length,
  byte-identical; texture encode CPU 0.9852 /
  footage 0.9891 single-thread same-binary, pan/ball/
  noise faster disclosed. No format change.
  0.98.0 is speed recovery only, bitstream unchanged,
  every output byte-identical to 0.97.0: container
  stays v45 with audio (payload v19 unchanged),
  v32/v3 video-only; bench sizes unchanged (footage
  24,831,859 bytes, 29.94% of raw, 0.85x FFV1; audio
  suite level 21 5,629,524 bytes unchanged). Audio:
  pitch fast paths for every coupling + register
  costing accumulators + branchless histogram adds;
  level-21 encode 0.9507x v0.97 paired same-binary
  toggle (per-signal 0.8558-0.9733, level 20 0.9685x,
  A/A 1.0004), decode untouched. Video: exact
  batched-swap other-marginals, byte-identical;
  texture encode CPU 0.9761 / footage 0.9878
  single-thread same-binary, pan/ball/noise neutral
  disclosed. No format change.
  0.97.0 is speed recovery only, bitstream unchanged,
  every output byte-identical to 0.96.0: container
  stays v45 with audio (payload v19 unchanged),
  v32/v3 video-only; bench sizes unchanged (footage
  24,831,859 bytes, 29.94% of raw, 0.85x FFV1; audio
  suite level 21 5,629,524 bytes unchanged). Audio:
  register-blocked LPC prediction sums (16 register
  accumulators, identical FMA sequence) + AVX2
  cand_proxy_lim; level-21 encode 0.9825x v0.96
  paired same-binary toggle (per-signal 0.9755-
  0.9992, level 20 0.9945x, A/A 1.0042), decode
  untouched. Video: lazy binary-row candidates +
  boundary-snap delta hoist, byte-identical; texture
  encode CPU 0.9688 / footage 0.9927 single-thread
  same-binary, ball 1.0103 disclosed. No format
  change.
  0.96.0 is speed recovery only, bitstream unchanged,
  every output byte-identical to 0.95.0: container
  stays v45 with audio (payload v19 unchanged),
  v32/v3 video-only; bench sizes unchanged (footage
  24,831,859 bytes, 29.94% of raw, 0.85x FFV1; audio
  suite level 21 5,629,524 bytes unchanged). Audio:
  shared parent banks in fused costing (modes 4-7
  share the parent update rule; cost_quad4576, fused
  pairs and cost_seg_pair47 step one bank per bit,
  intervals/aborts identical by construction);
  level-21 encode 0.9416x v0.95 paired same-binary
  toggle (per-signal 0.9235-0.9768, none regressed;
  level 20 0.9366x; A/A 0.9973), decode untouched.
  Video: center-first binary-row split search (part
  prune, tie rule preserved) + wide-row swap
  runner-up from cached block winners, byte-identical;
  texture encode CPU 0.9862 single-thread same-binary,
  footage neutral, pan 1.0085 / ball 1.0036 disclosed.
  No format change.
  0.95.0 adds encoder-only audio level 21, no format
  change: container stays v45 with audio (payload v19
  unchanged), v32/v3 video-only; levels 0-20
  byte-identical, earlier decoders read level-21
  payloads unchanged. Audio: extra LPC candidates
  selected from a widened analysis pool (orders
  12-64, shifts 12/13/14 for every order, Blackman
  window added; four candidates, same 1.01 proxy
  gate); suite level 21 5,629,524 bytes vs level 20
  5,640,656 (-0.197%, piano 24-bit -9,517, electronic
  +130 disclosed), encode 1.060x level 20 paired
  same-binary (A/A 1.0025), decode unchanged;
  no-regress empirical, not proven. Video: fused
  exact_cost passes, byte-identical (footage
  24,831,859 bytes, 29.94% of raw, 0.85x FFV1);
  footage encode CPU 0.9829 single-thread / 0.9828
  default threads same-binary toggle (A/A 0.9896;
  texture 0.9759 single-thread, pan/ball neutral
  disclosed). No format change.
  0.94.0 is speed recovery only, bitstream unchanged,
  every output byte-identical to 0.93.0: container
  stays v45 with audio (payload v19 unchanged), v32/v3
  video-only; bench sizes unchanged (footage
  24,831,859 bytes, 29.94% of raw, 0.85x FFV1; audio
  suite level 20 5,640,656 bytes unchanged). Audio:
  mode-14 segmented-pitch pc11 interval parking (pass 0
  costs ctx 4 + ctx 7 in one walk, parks the proven
  ctx-7 interval for the pass-20 trial), gated
  level >= 18, mono/stereo only; level-20 encode
  0.981x, level 19 0.977x, level 18 0.983x v0.93
  paired same-binary toggle (A/A 1.000; speech 16-bit
  mono 1.003 disclosed as neutral), byte-identical all
  levels 0-20, decode untouched. Video: exact_cost
  batched-swap other-marginals single-slot cache
  (exact/blocked slot per row, early-exit scan),
  byte-identical; footage encode CPU 0.9825
  single-thread / 0.9782 default threads same-binary
  toggle (A/A 0.9946; texture 0.9810 / 0.9582, pan
  0.9932, ball 1.0072 disclosed, noise 0.9996).
  No format change.
  0.93.0 is speed recovery only, bitstream unchanged,
  every output byte-identical to 0.92.0: container
  stays v45 with audio (payload v19 unchanged), v32/v3
  video-only; bench sizes unchanged (footage
  24,831,859 bytes, 29.94% of raw, 0.85x FFV1; audio
  suite level 20 5,640,656 bytes unchanged). Audio:
  pitch pc11 interval parking plus 4-way fused plain
  costing (modes 4+5+7+6 in one residual walk), gated
  level >= 18, loose win bound, mono/stereo only;
  level-20 encode 0.912x, level 19 0.941x, level 18
  0.943x v0.92 paired same-binary toggle (A/A 1.001;
  rock 1.015 disclosed), byte-identical all levels
  0-20, decode untouched. Video: exact_cost
  batched-swap step check halved (two marginals per
  step via loss[f] == gain[f-1], plus pre-scan
  necessary-condition gates), byte-identical; footage
  encode ~0.7-1.2% faster CPU same-binary (0.987-0.993
  single-thread / 0.960 default threads; texture 1.027
  disclosed, may regress slightly). No format change.
  0.92.0 is encoder-only audio level 20 plus byte-identical
  video encode speed, no format change: container stays
  v45 with audio (payload v19 unchanged), v32/v3
  video-only; earlier decoders read level-20 payloads
  unchanged, levels 0-19 byte-identical to 0.91.0, video
  bench sizes unchanged (footage 24,831,859 bytes,
  29.94% of raw, 0.85x FFV1). Audio: level 20 trials a
  fourth extra LPC predictor candidate (pool 3 -> 4) at
  the unchanged 1.01 proxy gate, doubled trial-cache
  caps at level 20 only (adaptive 512 -> 1024, pitch
  1024 -> 2048). Suite level 20 5,640,656 bytes vs
  level 19 5,640,825 (-169, -0.0030%): electronic -71,
  music -69, speech stereo -15, live-room -14, rest
  unchanged; level-20 encode 1.129x level 19 paired
  disclosed, decode neutral. Pool 5 / gate 1.03
  measured and rejected (same gain at 1.299x encode).
  Level 20's no-regress is empirical, not proven by
  construction (see README).
  Video: exact_cost 2-way magnitude memo + batched
  multi-unit swaps for small rows, byte-identical,
  footage encode 0.984x single-thread / 0.959x default
  threads same-binary. No format change.
  0.90.0 is encoder-only audio level 19, no format
  change: container stays v45 with audio (payload v19
  unchanged), v32/v3 video-only; earlier decoders read
  level-19 payloads unchanged, levels 0-18
  byte-identical to 0.89.0, video bench sizes
  unchanged (footage 24,831,859 bytes, 29.94% of raw,
  0.85x FFV1). Audio: FIR weighted-coupling proxy
  trial gate 1024/2048 -> 256/512 units at level 19,
  exact-chosen against the level-18 result, no frame
  regresses. Suite same-build (-O3 -march=native)
  level 19 5,640,825 bytes vs level 18 5,642,478
  (-1,653, -0.029%; same-build level-18 total differs
  from the 5,646,424 quoted for 0.88.0/0.89.0 by a
  build/FMA difference on piano 24-bit): piano 24-bit
  -1,532 (-0.176%, ~0.930x FLAC-12 derived), live-room
  -99, music -22, rest unchanged; level-19 encode
  1.131x level 18 total paired same-binary (6-frame
  suite slices, per-signal 0.96-1.50, ambient 1.50
  for zero gain there) disclosed, decode neutral
  (0.986x, noise; decoder untouched). Video unchanged
  (serial-chain loop restructuring within A/A noise,
  rejected; sub-modes 8/12 trialled in pass 20 gained
  zero, not shipped). No format change.
  0.89.0 is speed recovery only, bitstream unchanged,
  every output byte-identical to 0.88.0 (containers stay
  v45 with audio, v32/v3 video-only; bench sizes
  unchanged, footage 24,831,859 bytes, 29.94% of raw,
  0.85x FFV1). Audio: level-18 encode cost recovery --
  pc11 (mode 20) trial costing fused into the level-17
  trial costing (plain mode 4/5 walks also cost the
  pc11 counterpart mode 7/6, segmented-adaptive mode
  11 costing parks its pc11 variant; proven intervals
  reused by pass-20 exact choice), byte-identical at
  every level; level-18 encode 0.919x v0.88 total
  paired same-binary (95.96 vs 104.37 CPU-s, 6-frame
  suite slices, per-signal 0.905-0.968, all faster),
  level-18/level-17 ~1.70x derived (was 1.855x), sizes
  unchanged (suite level 18 5,646,424 bytes); decode
  unchanged. Video unchanged (tile histogram
  coalescing and bound-ordered scheme costing measured
  and rejected). No format change.
  0.88.0 adds container v45 (written only for streams
  with audio, every video type; video-only files stay
  v32 8-bit RGB / v3 HDR/alpha, byte-identical; v1-v44
  files still decode bit-exact): coded audio payload
  v19 (entropy mode 20, section 5) exact-chosen per frame
  at encode level 18 against payload v18 and older, so
  no audio frame regresses; levels 0-17 byte-identical
  to 0.87.0. No reserved one-byte-header escapes
  remained, so mode 20 uses an extended header: byte 0
  = 0x40 | coupling (bit 7 clear, bit 6 set, bits 2-5
  reserved zero), byte 1 = 20, byte 2 = sub-mode, then
  uvarint nsamples and the sub-mode's gains/inner
  byte/substreams exactly as in the sub-mode's own
  payload; every earlier decoder rejects byte 0's
  reserved bits. Sub-modes: plain 4, 5, 8, 11, 12, 13,
  14, 16 (coupling bits are the plain coupling 0-3);
  weighted 15, 17 (coupling bits must be 0, 2 channels);
  FIR weighted 18, 19 (coupling bits 1/2 = form, as
  modes 18/19; 3 reserved). The weighted inner byte
  keeps its allowed set {4, 5, 8, 11, 12, 13, 14, 16}.
  Every adaptive context bank uses
  pc = min(bitlen(|prev residual|), 11) (pc2 likewise):
  context mode 6 = mode-5 layout widened (2434
  contexts), context mode 7 = mode-4 layout widened
  (1630 contexts); sub/inner mode 5 uses context mode
  6, sub/inner modes 4, 8, 11 (bit 6 clear), 12, 13, 14, 16 context
  mode 7, segmented-adaptive (11) header bit 6 set =
  context mode 6, clear = context mode 7 (full layout
  in section 5 / src/audio.h). The encoder trials
  sub-modes 4, 5, 11, 13, 14, 16 plain and weighted
  15, 17, 18, 19 with inner 4, 11, 13, 5, 14, 16 in a
  second pass after the level-17 trials (sub-modes
  8/12 are defined in the format and decoder but not
  trialled), exact-chosen with the two extra header
  bytes charged. On the audio suite vs level 17: rock
  -6,030 bytes (-1.753%), piano 24-bit -3,555 bytes
  (-0.405%, ~0.936x FLAC-12 derived), speech stereo
  -362, live-room -9, electronic -8, rest unchanged,
  suite 5,656,388 -> 5,646,424 bytes (-9,964,
  -0.176%); level-18 encode 1.43-2.01x level 17
  (1.855x total) disclosed, decode neutral (0.994x).
  Video: gate_estimates histogram cache,
  byte-identical output; same-binary encode CPU at
  default threads footage 0.994x / texture 0.992x /
  ball 0.993x, single-thread neutral disclosed; bench
  sizes unchanged (footage 24,831,859 bytes, 29.94%
  of raw, 0.85x FFV1).
  0.87.0 is speed recovery only, bitstream unchanged,
  every output byte-identical to 0.86.0 (containers stay
  v44 with audio, v32/v3 video-only; bench sizes
  unchanged, footage 24,831,859 bytes, 29.94% of raw,
  0.85x FFV1). Video: the v0.86 proven-lower-bound
  abort extended to old-mode (234/60-context)
  candidate costing, plus abort-check granularity by
  row width (binary every 32, magnitude every 8, wide
  generic every row), byte-identical output;
  single-thread same-binary encode CPU vs v0.86
  behaviour footage 0.940x, texture 0.850x, ball
  0.937x, noise 0.874x, pan 0.988x neutral disclosed
  (footage 0.933x vs pristine); default-thread wall
  footage 0.899x, texture 0.905x, ball 0.891x. Audio:
  level-17 encode cost recovery (fused mode 4+5
  costing for segmented side channels, exact integer
  pitch proxy, AVX-512 exact pitch dot +
  least-squares accumulation runtime-gated with scalar
  fallback, int32 segmented FIR proxy), byte-identical
  at every level 0-17; level-17 encode 0.992x v0.86
  overall (speech stereo 0.982x, speech mono 0.988x,
  live-room 0.990x, electronic/ambient 0.991x, music
  0.997x; piano 24-bit 1.005x / rock 1.014x within
  level-16 control noise, disclosed), sizes unchanged
  (suite level 17 5,656,388 bytes, piano 24-bit
  -0.090% vs level 16, ~0.940x FLAC-12); decode
  untouched.
  0.86.0 adds container v44 (written only for streams
  with audio, every video type; video-only files stay
  v32 8-bit RGB / v3 HDR/alpha, byte-identical; v1-v43
  files still decode bit-exact): coded audio payload
  v18 (entropy mode 19 segmented FIR weighted
  coupling, section 5) exact-chosen per frame at
  encode level 17 against payload v17 and older, so
  no audio frame regresses; levels 0-16
  byte-identical to 0.85.0. Mode 19 re-fits mode 18's
  3-tap cross-channel FIR gains (c, a, b)/128 (gains
  in [-512,511], inner modes 4/5/8/11/12/13/14/16)
  per 4096-sample segment, signalled by reusing the
  mode 17 header combination with coupling bits 1/2
  (form 0/1; 3 reserved), which older decoders
  reject -- the last reserved escape of this kind.
  On the audio suite vs level 16: piano 24-bit -788
  bytes (-0.090%), live-room -36 bytes, suite
  aggregate -824 bytes (-0.015%), zero on the rest,
  piano 24-bit ~0.940x FLAC-12 (derived); level-17
  encode 1.12-1.37x level 16 stereo disclosed,
  decode ~unchanged. Video: proven-lower-bound
  scheme-costing abort, byte-identical output;
  footage encode CPU 0.931x 0.85.0 single-thread
  (0.932x same-binary control, 0.927x default
  threads), texture 0.931x, noise 0.861x, pan/ball
  neutral disclosed; bench sizes unchanged (footage
  24,831,859 bytes, 29.94% of raw, 0.85x FFV1).
  0.85.0 is speed recovery only, bitstream unchanged,
  every output byte-identical to 0.84.0 (containers stay
  v43 with audio, v32/v3 video-only): audio the mode-18 FIR gain proxy (wa_fir_proxy, 2,764 evaluations per stereo frame, the only scalar proxy scan left) is now AVX2-vectorised with identical integer terms and identical abort points/returns, and its exact int32 admission bound is widened from the fixed |a|+|b|+|c| <= 255 to INT32_MAX / max|base| per form, so at 16-bit depths every searched triple takes the int32/AVX2 path; exact, no heuristic skipping, decoder untouched.
  Level-16 encode paired ratios vs v0.84: piano 24-bit 0.819, live-room 0.910, electronic 0.927, music 0.909, ambient 0.806, rock 0.786, speech stereo 0.927; mono speech 1.010 disclosed as neutral (mono never enters the FIR search); level-16/level-15 overhead ~1.07-1.34x on those slices (was 1.32-1.48x); sizes byte-identical everywhere (suite level 16 5,657,212 bytes, -0.035% vs level 15, piano 24-bit -0.185% vs level 15, unchanged); decode untouched.
  Video unchanged: a previous-frame winner-first scheme-costing ordering hint was measured byte-identical but its apparent gain vanished under a same-binary order-disabled control (footage encode CPU 0.992x vs control 1.001x, pan/ball +0.7-0.8%) and was rejected; bench sizes unchanged (footage 24,831,859 bytes, 29.94% of raw, 0.85x FFV1).
  0.84.0 adds container v43 (written only for streams
  with audio, every video type; video-only files stay
  v32 8-bit RGB / v3 HDR/alpha, byte-identical; v1-v42
  files still decode bit-exact): coded audio payload
  v17 (entropy mode 18 FIR weighted coupling,
  section 5) exact-chosen per frame at encode level 16
  against payload v16 and older, so no audio frame
  regresses; levels 0-15 byte-identical to 0.83.0.
  Mode 18 extends mode 17's single gain to a 3-tap
  cross-channel FIR (c, a, b)/128 (gains in
  [-512,511], inner modes 4/5/8/11/12/13/14/16),
  signalled by reusing the mode 15 header combination
  with coupling bits 1/2 (form 0/1; 3 reserved), which
  older decoders reject. On the audio suite vs level
  15: piano 24-bit -1,624 bytes (-0.185%), live-room
  -231, electronic -115, music -11 bytes, suite
  aggregate -1,981 bytes (-0.035%), piano 24-bit
  ~0.941x FLAC-12 (derived); level-16 encode
  1.32-1.48x level 15 stereo disclosed, 1.01x mono,
  decode ~unchanged. Video unchanged: flag-adaptive
  packed-count repacking and fused-encode prefetch
  gating measured byte-identical but neutral-to-slower
  on footage and rejected; bench sizes unchanged
  (footage 24,831,859 bytes, 29.94% of raw,
  0.85x FFV1).
  0.83.0 is speed recovery only, bitstream unchanged, every output
  byte-identical to 0.82.0 (containers stay v42 with audio, v32/v3
  video-only): Audio: plain-coupling pitch-cache lookup in the interval-first pitch path (plain mode 12/13 re-costings in later couplings now hit the already-populated pitch cache instead of re-running trial costing; the establish-from-lag-cache guard preserves candidate-0 lag semantics exactly), gbest-limit exclusion for plain/segmented/pitch interval hits whose proven lower bound already exceeds the tightened limit, and partial-lo refinement of the cached interval on pitch/segmented encode abort; exact, no heuristic skipping. Level-15 encode paired-median ambient 0.972x, music 0.986x, live-room 0.987x, rock 0.989x, piano 24-bit 0.991x v0.82; electronic 1.000x and mono speech 1.018x disclosed; level 14 piano 24-bit 0.956x, electronic 0.965x, ambient 0.968x, rock 0.979x, live-room 0.997x, music 1.012x disclosed; decode untouched. Encode-abort partial-lo capture was scouted and rejected as nearly empty (0-3 aborts per 2 frames at level 15, ~99% through the loop). Video unchanged: packed encode neighbour-feature rows were measured byte-identical but net slower on footage encode (CPU 1.017x single-thread, 1.034x default; tile_residuals is ALU-bound, unpack cost exceeds the saved memory ops) and rejected.
  Bench sizes unchanged (footage 24,831,859 bytes, 29.94% of raw,
  0.85x FFV1).
  0.82.0 is speed recovery only, bitstream unchanged, every output
  byte-identical to 0.81.0 (containers stay v42 with audio, v32/v3
  video-only): Audio: partial proven-interval caching. The adaptive costing passes early-abort once a trial provably cannot win, but previously reported only failure, so callers cached just the abort limit and a repeat of the same stream/candidate/mode in a later coupling re-ran the costing. The proven partial lower bound from the aborted pass is now captured as a length interval and cached everywhere an interval is already stored (plain and segmented adaptive paths, pitch kind-0 trials, mode 14), so repeats enter the existing interval-first selection instead of re-costing; exact, no heuristic skipping. Level-15 encode paired-median electronic 0.967x, piano 24-bit 0.973x, rock 0.976x, music 0.978x v0.81; ambient 0.996x, live-room 1.012x and mono speech 1.029x (bimodal; absolute time unchanged, the pristine side moved) disclosed; level 14 neutral to slightly slower (electronic 0.987x, ambient 1.002x, music 1.008x, live-room 1.010x) disclosed; decode untouched. Video unchanged: snap-candidate pruning and swap-scan skipping were measured byte-identical but net slower on texture/footage (per-symbol bound overhead exceeds the few candidate evaluations saved; pan 0.998x in one attempt) and rejected.
  Bench sizes unchanged (footage 24,831,859 bytes, 29.94% of raw,
  0.85x FFV1).
  0.81.0 is speed recovery only, bitstream unchanged, every output
  byte-identical to 0.80.0 (containers stay v42 with audio, v32/v3
  video-only): audio pitch-trial interval caching with deferred reconstruction (a costed pitch trial now stores its proven length interval; a later lookup that cannot use an exact/lower-bound result enters interval-first selection from the cached interval and only rebuilds the trial state if the encode phase actually picks it; exact, no heuristic skipping): level-15 encode paired-median electronic 0.957x, ambient 0.978x, live-room 0.984x, music 0.984x, piano 24-bit 0.988x v0.80; rock 1.001x and mono speech 1.002x disclosed as neutral (the mechanism predicts ~zero there); level 14 music 0.966x, electronic 0.975x, ambient 0.979x, live-room 0.984x; decode untouched. Bucketed cache lookup and larger adaptive/pitch caches were measured and rejected (full-cache costs are distinct keys, scan steps negligible).
  Video: two quadratic scans removed from exact_cost_counts on wide rows (npresent > 24; magnitude rows keep the original code): the normalized-row excess adjustment is computed directly from its water level instead of rescanning all present symbols per unit of excess, and the freq-opt swap scan caches per-block best gain/loss with the scan's exact tie rules, refreshing only touched blocks; identical final rows and costs. Texture encode CLI single-thread 0.787x / default 0.846x v0.80 (harness single-thread texture 0.723x, noise 0.723x, footage 0.949x, pan 0.948x, ball 0.968x); footage encode CLI single-thread 0.991x, default 1.002x and ball 1.017x disclosed as neutral within noise; decode untouched.
  Bench sizes unchanged (footage 24,831,859 bytes, 29.94% of raw,
  0.85x FFV1).
  0.80.0 is speed recovery only, bitstream unchanged, every output
  byte-identical to 0.79.0 (containers stay v42 with audio, v32/v3
  video-only): audio plain-adaptive proven-interval caching (the
  segmented-adaptive path has cached its proven length interval
  since v0.69; the plain adaptive path now stores and reuses it
  too, so repeated stream/candidate/mode trials in later
  couplings enter interval-first selection instead of re-costing;
  exact, no heuristic skipping): level-15 encode paired-median
  live-room 0.965x, music 0.971x, electronic 0.978x, rock 0.984x
  v0.79, ambient 1.003x / piano 24-bit 1.018x / mono speech
  1.009x neutral within A/A noise disclosed; level 14 music
  0.953x, electronic 0.989x, rock 0.991x, ambient 1.000x; decode
  untouched; raising the adaptive-cache size measured and
  rejected. Video: tightened provable rANS lower bound for the
  adaptive flag/sign streams (per-symbol slack split by renorm
  count, max of old/new proven bounds, ~295 bytes tighter on
  footage) + halved flag-hint gate slack + near-miss short
  backoff + parallel redo, so the flag skip proves on 22 of 23
  speculated footage frames: footage encode single-thread wall
  0.951x / CPU 0.956x v0.79, default threads wall 0.993x / CPU
  0.983x; pan/ball/texture/noise encode neutral within noise,
  decode untouched; bench sizes unchanged (footage 24,831,859
  bytes, 29.94% of raw, 0.85x FFV1).
  0.79.0 is speed recovery only, bitstream unchanged, every output
  byte-identical to 0.78.0 (containers stay v42 with audio, v32/v3
  video-only): audio level-15 encode 0.777-0.933x v0.78
  stereo (paired interleaved A/B; rock 0.777, ambient 0.827, piano
  24-bit 0.888, electronic 0.889, live-room 0.925, music 0.933;
  mono speech 0.986 untouched path, noise) by exact gain-search
  sharing (fine forms seeded/reused from the coarse search), an
  int32/AVX2 gain proxy scan, and skipping couplings 6/7 when
  their side stream is identical to the mode-15 one (proven unable
  to win); level 14 also improves on most signals (0.943-0.989x
  stereo; electronic 1.014x and mono 1.011x disclosed as
  noise-level), decode untouched. A heuristic gate on couplings
  6/7 was measured (piano 24-bit +5,100 bytes) and rejected --
  only exact pruning ships; video exact_cost candidate
  ordering (boundary candidates visited in ascending larger-count
  order, turning the prune into a break with tie priority
  preserved) + cheaper mag-memo hash, in both exact_cost copies:
  harness single-thread encode CPU texture 0.978x, ball 0.974x
  v0.78, footage 1.004-1.013x in the harness but 1.000x CPU in the
  full CLI build (neutral/layout effect disclosed; pan/noise
  neutral, decode untouched); bench sizes unchanged (footage
  24,831,859 bytes, 29.94% of raw, 0.85x FFV1).
  0.78.0 adds container v42 (written only for streams
  with audio, every video type; video-only files stay
  v32 8-bit RGB / v3 HDR/alpha, byte-identical; v1-v41
  files still decode bit-exact): coded audio payload
  v16 (entropy mode 17 fine-gain weighted coupling,
  section 5) exact-chosen per frame at encode level 15
  against payload v15 and older, so no audio frame
  regresses; levels 0-14 byte-identical to 0.77.0.
  Mode 17 is mode 15 weighted coupling with gain a/128
  (a in [-256,255]) instead of a/32, inner modes
  4/5/8/11/12/13/14/16; both grids are trialled and
  exact-chosen per frame. On the audio suite vs level
  14: piano 24-bit -0.624%, suite aggregate -0.053%,
  piano 24-bit 0.943x FLAC-12; level-15 encode
  1.29-1.35x level 14 stereo disclosed, decode ~1.00x.
  Video: encode tile phases run largest-tile-first
  (LPT), byte-identical output, encode wall
  0.977-0.985x on pan/footage/ball paired A/B, noise
  +2.0% disclosed; bench sizes unchanged (footage
  24,831,859 bytes, 29.94% of raw, 0.85x FFV1).
  0.77.0 is speed recovery only, bitstream unchanged,
  every output byte-identical to 0.76.0 (containers stay
  v41 with audio, v32/v3 video-only): audio
  interval-first pitch selection (modes 12/13/16 costed
  by proven ideal-length interval in sequential order
  before any arithmetic encode, only possible winners
  encoded, smallest interval first; level-14 encode
  0.976-0.989x 0.76.0 on the five pitch-relevant suite
  signals, rock 1.012x / mono speech 1.014x disclosed,
  level 13 0.944-0.999x on six of seven with ambient
  1.031x disclosed, decode untouched); video tile
  decode jobs largest-tile-first (LPT) + decode default
  thread cap min(16, 1.5x online CPUs) (encode keeps
  the 1x cap, explicit ZVX_THREADS honoured, >=16-CPU
  machines unchanged; pan decode wall 0.933x, footage
  decode 0.997x at default threads on this 4-vCPU VM,
  footage encode 1.038x wall / 1.022x CPU code-layout
  effect disclosed); bench sizes unchanged (footage
  24,831,859 bytes, 29.94% of raw, 0.85x FFV1).
  0.76.0 is speed recovery only, bitstream unchanged,
  every output byte-identical to 0.75.0 (containers stay
  v41 with audio, v32/v3 video-only): audio level-14
  encode 0.663-0.817x 0.75.0 (pitch-result cache keyed
  by stream/mode/variant/candidate/lag-source,
  weighted-base cache sharing, exact AVX2 lag-search
  dot; level 13 0.874-0.971x, decode untouched;
  level-14/13 overhead now 1.21-1.56x, was 1.39-1.89x);
  video older codecs (codec2-22, incl. live HDR/alpha)
  default to min(16, 2x online CPUs) threads with
  dynamic atomic job grabbing (explicit ZVX_THREADS
  honoured, >=8-CPU machines unchanged; alpha encode
  wall 0.899x, HDR10 0.881x on this 4-vCPU VM; cap 4
  measured worse on coarse tile counts, disclosed in
  README); bench sizes unchanged (footage 24,831,859
  bytes, 29.94% of raw, 0.85x FFV1).
  0.75.0 adds container v41 (written only for streams
  with audio, every video type; video-only files stay
  v32 8-bit RGB / v3 HDR/alpha, byte-identical; v1-v40
  files still decode bit-exact): coded audio payload
  v15 (entropy mode 16 pitch segment/lag variants,
  section 5) exact-chosen per frame at encode level 14
  against payload v14 and older, so no audio frame
  regresses; levels 0-13 byte-identical to 0.74.0.
  Mode 16 is mode 13 pitch-adaptive with a per-channel
  variant byte: 2048-sample segments with lag <= 1024,
  or 4096-sample segments with lag <= 2048, trialled
  over the full predictor candidate pool; weighted
  coupling also trials inner modes 5, 8, 12, 14 and 16.
  On the 10 s audio suite vs level 13: piano 24-bit
  -0.140%, electronic 16-bit -0.105%, live-room -0.043%,
  music 16-bit -0.039%, suite aggregate -0.034%
  (11 of 23 signals improve, 12 identical), beating
  FLAC-12 by 2.7-6.6% on the quoted signals; level-14
  encode cost is disclosed in README, decode neutral.
  Video output byte-identical; default thread count is
  now min(16, online CPUs) (explicit ZVX_THREADS 1-64
  honoured), with worker-pool wakeup/deadlock/race
  hardening -- see README for measured numbers and the
  disclosed pan-decode regression on few-CPU machines.
  0.74.0 is speed recovery only, bitstream unchanged,
  every output byte-identical to 0.73.0 (containers stay
  v40 with audio, v32/v3 video-only): audio level-13
  encode 0.79-0.97x 0.73.0 (weighted-coupling base
  channels share the plain couplings' trial caches,
  proven lower-bound caching of losing pitch trials,
  mode 14 interval costing; level 12 neutral, decode
  untouched); video default-thread encode 0.62-0.68x
  wall on footage/texture/pan (persistent worker pool
  for parallel phases, ZVX_POOL=0 restores
  spawn-per-phase; detached workers live for the
  process lifetime and concurrent instances' phases
  serialise), texture decode 0.960x / encode 0.983x
  single-thread; bench sizes unchanged (footage
  24,831,859 bytes, 29.94% of raw, 0.85x FFV1).
  0.73.0 adds container v40 (written only for streams
  with audio, every video type; video-only files stay
  v32 8-bit RGB / v3 HDR/alpha, byte-identical to
  0.58.0; v1-v39 files still decode bit-exact): coded
  audio payload v14 (entropy mode 14 segmented
  pitch-adaptive and entropy mode 15 weighted coupling,
  section 5) exact-chosen per frame at encode level 13
  against payload v13 and older, so no audio frame
  regresses; levels 0-12 byte-identical to 0.72.0.
  Mode 14 puts the mode 13 pitch filter on mode 11
  segment-predictor residuals; mode 15 codes stereo as
  (base, other - floor(a*base/32)) with a per-frame gain
  and an inner entropy mode. On the 10 s audio suite vs
  level 12: piano 24-bit -1.08%, live-room 16-bit
  -0.17%, electronic 16-bit -0.03%, suite aggregate
  -0.110%, rock, speech, piano 16-bit, 24-bit
  music/speech and wasted-bits material identical,
  beating FLAC-12 by 2.7-6.5% on the quoted signals;
  level-13 encode is 1.61-1.79x level 12 on stereo
  clips (two extra weighted-coupling trial families;
  see README), decode neutral. Video unchanged, byte-identical video
  output.
  0.72.0 is speed recovery only, bitstream unchanged,
  every output byte-identical to 0.71.0 (containers stay
  v39 with audio, v32/v3 video-only): audio level-12
  encode 0.921-0.965x 0.71.0 (shared pitch-trial
  preparation, mode-13 splice; level 11 neutral, decode
  untouched); video encode paired 0.991x footage /
  0.978x noise single-thread (binary-row memo in
  exact_cost, texture/ball neutral pooled, decode
  untouched); bench sizes unchanged (footage 24,831,859
  bytes, 29.94% of raw, 0.85x FFV1).
  0.71.0 adds container v39 (written only for streams
  with audio, every video type; video-only files stay
  v32 8-bit RGB / v3 HDR/alpha, byte-identical to
  0.58.0; v1-v38 files still decode bit-exact): coded
  audio payload v13 (entropy mode 13 3-tap
  pitch-adaptive, section 5) exact-chosen per frame
  at encode level 12 against payload
  v12/v11/v10/v9/v8/v7/v6/v5/v4/v3/v2/v1 and PCM, so
  no audio frame regresses; levels 0-11 byte-identical
  to 0.70.0. Mode 13 extends mode 12's pitch predictor
  to three taps per 4096-sample segment,
  f[i] = e[i] - floor((q0*f[i-lag+1] + q1*f[i-lag] +
  q2*f[i-lag-1]) / 32), |q0|+|q1|+|q2| <= 31, gains
  least-squares fitted per segment and kept only when
  they beat the unfiltered and best 1-tap segments by
  the extra header bytes: on the 10 s audio suite vs
  level 11, piano 24-bit -0.60%, ambient 16-bit
  -0.20%, electronic/piano 16-bit -0.10%, suite
  aggregate -0.077%, rock, 24-bit music/speech and
  all 8-in-16-bit material identical, beating FLAC-12
  by 2.6-6.5% on the quoted signals; level-12 encode
  1.025-1.164x level 11 disclosed in README, decode
  neutral. Video is byte-identical encode speed
  recovery (uni-layout tile-residuals clones,
  exact_cost swap deltas via difference tables;
  footage encode 0.995x, texture 0.984x single-thread
  interleaved A/B, ball neutral, decode untouched);
  bench sizes unchanged (footage 24,831,859 bytes,
  29.94% of raw, 0.85x FFV1).
  0.70.0 adds container v38 (written only for streams
  with audio, every video type; video-only files stay
  v32 8-bit RGB / v3 HDR/alpha, byte-identical to
  0.58.0; v1-v37 files still decode bit-exact): coded
  audio payload v12 (entropy mode 12 pitch-adaptive,
  section 5) exact-chosen per frame at encode level 11
  against payload
  v11/v10/v9/v8/v7/v6/v5/v4/v3/v2/v1 and PCM, so no
  audio frame regresses; levels 0-10 byte-identical to
  0.69.0. Mode 12 filters the best standard and first
  extra mode 4 candidate residuals per 4096-sample
  segment by a pitch predictor
  f[i] = e[i] - floor(q * f[i-lag] / 32), lag 20..1024,
  |q| <= 31, f history continuous across segments, and
  codes f with one continuous mode 4 adaptive
  arithmetic stream (wasted-bits shift whenever
  waste > 0; shifted candidate pool only at shifted
  depth <= 8): on the 10 s audio suite vs
  level 10, piano 24-bit -0.70%, electronic 16-bit
  -0.55%, music 16-bit -0.16%, suite aggregate -0.15%,
  rock and 8-in-16-bit material identical, beating
  FLAC-12 by 2.6-6.3% on the quoted signals; level-11
  encode +8..+34% and decode up to +43% on music where
  mode 12 replaces segmented Rice, disclosed in
  README. Video is byte-identical encode speed recovery
  (WW sign/nonzero read from the neighbour-feature
  array, __restrict__ tile arrays; footage encode
  0.994x, texture 0.995x single-thread interleaved A/B,
  decode untouched); bench sizes unchanged (footage
  24,831,859 bytes, 29.94% of raw, 0.85x FFV1).
  0.69.0 is speed recovery only, bitstream unchanged,
  every output byte-identical to 0.68.0 (containers stay
  v37 with audio, v32/v3 video-only; bench sizes
  unchanged, footage 24,831,859 bytes, 29.94% of raw,
  0.85x FFV1): audio level-10 encode 0.944-0.980x 0.68.0
  (mode 11 segmented-adaptive variants costed by proven
  ideal-length interval, only possible winners
  trial-encoded, identical acceptance rules; level 9
  and decode neutral); video encode ~1% faster
  footage/texture, ~1.5% pan/noise single-thread, ball
  neutral (rolling neighbour-class registers, decode
  untouched). Also fixed (pre-existing): segment count
  for audio frames over 262144 samples used floor
  instead of ceiling division, overrunning the
  segment-candidate arrays; output changes only where
  the encoder previously crashed. 0.68.0 adds container v37 (written only for streams
  with audio, every video type; video-only files stay
  v32 8-bit RGB / v3 HDR/alpha, byte-identical to
  0.58.0; v1-v36 files still decode bit-exact): coded
  audio payload v11 (entropy mode 11
  segmented-adaptive, section 5) exact-chosen per
  frame at encode level 10 against payload
  v10/v9/v8/v7/v6/v5/v4/v3/v2/v1 and PCM, so no
  audio frame regresses; levels 0-9 byte-identical to
  0.67.0. Mode 11 codes the mode 6 segment predictor
  candidates (4096/8192-sample segments, per-segment
  predictor chosen by exact Rice costing) with one
  continuous mode 4 adaptive arithmetic stream
  (context state and prediction history across segment
  boundaries), each variant also trialled
  wasted-bits-shifted when a channel has waste >= 1:
  on the 10 s audio suite vs level 9, piano 24-bit
  -0.54%, music 4-in-16-bit -0.39%, speech
  8-in-16-bit -0.35%, music 16-bit -0.11%, stationary
  material identical, beating FLAC-12 by 2.5-6.2% on
  the quoted signals; level-10 encode 1.15-1.39x
  level 9 and decode up to 1.29-1.31x on speech where
  mode 11 replaces segmented Rice, disclosed in
  README. Video is byte-identical speed recovery
  (adaptive-trial prob/update merge, sign8/7 table
  contexts; encode ~0.5% faster footage/texture, ~1%
  pan/noise single-thread, ball neutral, decode
  untouched); bench sizes unchanged (footage
  24,831,859 bytes, 29.94% of raw, 0.85x FFV1).
  0.67.0 is speed recovery only, bitstream unchanged,
  every output byte-identical to 0.66.0 (container
  stays v36 with audio, v32/v3 video-only): video
  encode exact_cost trims (swap-scan runner-up
  rescan, binary split-search prune, Exp-Golomb
  difference table; footage encode 0.959x, texture
  0.913x single-thread interleaved A/B, decode
  untouched) and audio parent-context closed forms
  in modes 4/5 (encode 0.966-0.992x at levels 8-9,
  level 4 neutral, decode
  0.942-0.980x v0.66) plus a byte-identical extra_std
  shifted-pool consistency guard; the level-9 union
  pool measured -0.19% best at +3-9% encode and was
  rejected. 0.66.0 adds container v36 (written only for streams
  with audio, every video type; video-only files stay
  v32 8-bit RGB / v3 HDR/alpha, byte-identical to
  0.58.0; v1-v35 files still decode bit-exact): coded
  audio payload v10 (entropy modes 9/10, section 5)
  exact-chosen per frame at encode level 9 against
  payload v9/v8/v7/v6/v5/v4/v3/v2/v1 and PCM, so no
  audio frame regresses; levels 0-8 byte-identical to
  0.65.0. Modes 9/10 are an encoder-pool variant of
  modes 7/8 with identical substream format (u8 waste,
  then a mode 5 (mode 9) or mode 4 (mode 10) adaptive
  substream coding x >> waste at depth - waste); only
  the header field values (partition-order field 1,
  entropy field 1/0) are new. When a channel has
  waste >= 1 and shifted depth <= 8 the two standard
  predictor candidates are costed on the shifted
  stream: on realistic generated 8-in-16-bit material
  vs level 8, music -6.10%, piano -7.11%, ambient
  -6.58%, beating FLAC-12 by 31.8-72.1% on that suite;
  gated-off material byte-identical to level 8;
  level-9 encode 1.07-1.12x level 8 on qualifying
  material, disclosed in README. Video unchanged
  (tail/old-mode row memo in exact_cost measured
  slower, rejected). 0.65.0 is speed recovery only, bitstream unchanged
  (containers v35/v32/v3, every output byte-identical
  to 0.64.0): audio encode ~5-11% faster at levels 4-8
  (exact AVX2/FMA block residuals in adaptive
  trial/costing, incremental magnitude-class context
  walk; decode untouched); video encode ~0.7-1.4%
  faster on footage/texture (magnitude-row memo in
  exact_cost, combined sign/flag adaptive trial in the
  skip path). 0.64.0: adaptive audio decode ~2-6%
  faster (per-mode noinline residual loops, 64-bit
  renormalisation window, exact AVX2/FMA LPC
  prediction with scalar fallback); encode and video
  unchanged (video present-row tracking measured
  slower, rejected). 0.63.0 adds container v35 (written only for streams
  with audio, every video type; video-only files stay
  v32 8-bit RGB / v3 HDR/alpha, byte-identical to
  0.58.0; v1-v34 files still decode bit-exact): coded
  audio payload v9 (entropy mode 8, section 5)
  exact-chosen per frame at encode level 8 against
  payload v8/v7/v6/v5/v4/v3/v2/v1 and PCM, so no audio
  frame regresses; levels 0-7 byte-identical to 0.62.0.
  Mode 8 is mode 7's wasted-bits shift (x >> waste at
  depth - waste) with the mode 4 adaptive contexts:
  on realistic generated 16-in-24-bit material vs
  level 7, aggregate -0.29% (music -0.32%, electronic
  -0.36%), beating FLAC-12 by 2.8-26.5% on the wasted
  suite; non-wasted material byte-identical to level
  7; level-8 encode +9-19% on wasted material and
  mixed decode cost, disclosed in README. Video
  payloads unchanged; encode-side tail-event deferral
  is byte-identical (footage encode ~0.993x).
  0.62.0 is speed recovery only, bitstream unchanged
  (containers v34/v32/v3, every output byte-identical
  to 0.61.0): audio adaptive candidates are costed by
  a proven ideal-length interval and only possible
  winners are trial-encoded (audio encode 0.68-0.86x
  at levels 5-7, sizes unchanged); video sign+flag
  adaptive trials run in one combined pass (footage
  encode ~0.995x). 0.61.0 adds container v34 (written only for streams
  with audio, every video type; video-only files stay
  v32 8-bit RGB / v3 HDR/alpha, byte-identical to
  0.58.0; v1-v33 files still decode bit-exact): coded
  audio payload v8 (entropy mode 7 wasted-bits
  adaptive, section 5) exact-chosen per frame at
  encode level 7 against payload v7/v6/v5/v4/v3/v2/v1
  and PCM, so no audio frame regresses; levels 0-6
  byte-identical to 0.60.0. Mode 7 codes x >> waste at
  depth - waste with the mode 5 adaptive model when a
  channel's samples are all multiples of 2^waste
  (upconverted material). On realistic generated
  16-in-24-bit material vs level 6: piano -15.9%,
  ambient -2.3%, electronic -1.0%, music -0.4%, speech
  -0.1% (aggregate -2.51%), beating FLAC-12 by
  2.7-26.3%; material with no wasted channel in any
  coupling byte-identical to level 6 (a coupled side
  channel can have waste even when both source
  channels are odd); level-7 encode 1.12-1.27x level 6 on wasted
  material, disclosed. 0.61.0 also raises the segmented-
  Rice decoder quotient cap: v0.59/v0.60 payloads with a
  transient exactly at a segment boundary could exceed
  the old cap and were rejected by their own decoder;
  encode output is unchanged. Video payloads unchanged
  (v25 codec 8-bit RGB, v3 codec HDR/alpha); a
  byte-identical AVX2 binary-context costing variant
  measured slower in situ and was rejected.
  0.60.0 is speed recovery only, bitstream unchanged
  (containers v33/v32/v3, every output byte-identical to
  0.59.0): level-6 audio encode 0.885-0.976x on the
  realistic suite (provable segment-candidate pruning,
  context-free segment histograms, cached Hann windows,
  AVX2/FMA segmented trial encodes), video skip-clone
  compile cost trimmed (runtime-mask clones for the
  flag-skip masks). 0.59.0 adds container v33 (written only for streams with
  audio, every video type; video-only files stay v32
  8-bit RGB / v3 HDR/alpha, byte-identical to 0.58.0;
  v1-v32 files still decode bit-exact): coded audio
  payload v7 (entropy mode 6 segmented Rice, section 5)
  exact-chosen per frame at encode level 6 against
  payload v6/v5/v4/v3/v2/v1 and PCM, so no audio frame
  regresses; levels 0-5 byte-identical to 0.58.0. The
  24-bit gap against FLAC measured in 0.58.0 was
  predictor refresh, not entropy coding (at equal
  16384-sample frames level 5 and FLAC-12 tie on 24-bit
  speech; FLAC's 4096-sample blocks re-fit the predictor
  per block): mode 6 splits each channel substream into
  4096/8192-sample segments with per-segment predictor
  and Rice partition parameters in one continuous
  bitstream. On realistic generated material (10 s,
  44.1 kHz, 16384-sample frames) vs level 5: 24-bit
  speech -1.46%, 24-bit music -0.53%, 16-bit speech
  -0.61%, 16-bit music -0.11%, beating FLAC-12 by 1.15%
  / 0.86% on the 24-bit pair. Mode 6 also has a
  wasted-bits form (segment-size code 6) for upconverted
  material: 16-in-24-bit music -51% vs level 5, beating
  FLAC-12 by 3.6%. Video payloads unchanged
  (v25 codec 8-bit RGB, v3 codec HDR/alpha). 0.58.0 adds
  container v32 (written for every 8-bit RGB
  stream, with coded audio payload v6 when audio is
  present; HDR/alpha keep v31 with audio / v3 video-only;
  v1-v31 files still decode bit-exact): the v25 payload
  codec exact-chooses per new-mode frame jointly over
  neither/sign/flag/both between the pooled rANS flag/sign
  streams + their table sets and adaptive-arithmetic
  flag/sign streams (per-tile-reset models over the
  winning scheme's contexts; flag child-only KT alpha=1,
  cap 4096, halve (c+1)/2; ext3 byte bit 0 =
  sign-adaptive, bits 1..2 = tail quant index, bit 3 =
  flag-adaptive, bits 4..7 reserved and rejected), with
  shared signalling and tile-length uvarint prefix deltas
  charged in the choice, so no frame regresses. Footage
  24,846,938 -> 24,831,859 bytes (-0.061%, 29.94% of raw,
  0.85x FFV1), texture -0.056%, pan/ball/noise/demo
  unchanged; footage encode CPU 1.029x/1.047x and decode
  1.109x/1.044x (single-thread/default, interleaved A/B)
  -- disclosed, a worse size/speed ratio than the v0.55
  sign stream. Audio code unchanged; validated vs FLAC
  on realistic generated material (levels 4/5 beat
  FLAC-12 by 1.6-3.2% on noisy 16-bit; speech24 loses
  by 0.3%; level 5 zero gain over level 4 on 12/15
  signals). 0.57.0 is a speed-recovery release: bitstream
  unchanged, byte-identical output to 0.56.0 at every
  encode level, container stays v31 with audio / v30/v3
  video-only, bench sizes unchanged (footage
  24,846,938 bytes, 29.96% of raw, 0.85x FFV1, 0.53x
  x264rgb). Video encode skips the fused rANS sign step
  when a provable lower bound proves the adaptive sign
  stream wins the exact choice (footage encode 0.962x
  single-thread / 0.951x default, interleaved A/B vs
  0.56.0; decode untouched). Audio mode-5 speed
  recovery, byte-identical levels 0-5 (level-5 mono
  encode 0.910x, stereo decode 0.935x, stereo encode
  ~0.97x). 0.56.0 adds container v31 (written only for
  streams with
  audio, every video type; video-only files stay v30 for
  8-bit RGB / v3 for HDR/alpha, byte-identical to 0.55.0;
  v1-v30 files still decode bit-exact): coded audio
  payload v6 (entropy mode 5, section 5) exact-chosen per
  frame against payload v5/v4/v3/v2/v1 and PCM at encode
  level 5, so no audio frame regresses; levels 0-4 are
  byte-identical to 0.55.0. Measured 44.1 kHz 1 s vs
  level 4: realistic generated suite stereo 16-bit
  -0.55%, mono 16-bit -0.65%, stereo 24-bit -0.16%;
  audio encode 1.42x level 4, decode 1.08x (interleaved
  A/B) -- disclosed. Video payload unchanged (v24 codec
  for 8-bit RGB, v3 codec for HDR/alpha) with a
  byte-identical adaptive-sign speed recovery: bench
  sizes unchanged (footage 24,846,938 bytes, 29.96% of
  raw, 0.85x FFV1, 0.53x x264rgb; pan/ball/noise/demo
  unchanged), texture encode/decode -2.4%/-2.5%,
  footage default-thread encode 0.990x / decode ~0.999x,
  footage single-thread neutral (1.003x/1.004x) and ball
  encode +1.0% disclosed (interleaved A/B vs 0.55.0).
  0.55.0 adds container v30 (written for every 8-bit RGB
  stream; HDR/alpha keep v29 with audio / v3 video-only;
  v1-v29 files still decode bit-exact): the v24 payload
  codec exact-chooses per new-mode frame between the
  pooled rANS sign streams + sign table set and an
  adaptive-arithmetic sign stream (per-tile-reset
  capped-count parent-mixed model over the winning sign
  scheme's contexts; ext byte tail-quant bits = 3 plus an
  ext3 byte, bit 0 = sign-adaptive, bits 1..2 = tail
  quant index), signalling charged in the choice so no
  frame regresses. Footage 24,895,050 -> 24,846,938
  bytes (-0.19%, 29.96% of raw, 0.85x FFV1), texture
  -0.54%, pan/ball/demo/noise unchanged; footage encode
  CPU 1.083x/1.046x and decode 1.063x/1.096x
  (single-thread/default, interleaved A/B) -- disclosed.
  Audio output is byte-identical to 0.54.0 at every
  encode level (speed recovery only: encode 0.956x level
  4 / 0.966x level 3, decode 0.962x).
  0.54.0 is an audio speed-recovery release: output is
  byte-identical to 0.53.0 at every encode level and the
  container stays v29 (audio) / v25/v3 (video-only).
  Audio encode total CPU 0.745x v0.53 at level 4 and
  0.760x at level 3 (interleaved A/B, median of 7,
  44.1 kHz stereo 16-bit), audio decode 0.851x; video codec
  unchanged (adaptive flag/sign arithmetic coding
  measured -0.30% to -0.33% footage at an estimated
  +10-30% decode CPU -- not shipped).
  0.53.0 adds container v29 (written only for streams
  with audio; video-only files stay byte-identical
  v25/v3, bench video sizes unchanged): coded audio
  payload v5 -- parent-mixed adaptive contexts (1122),
  rounded LPC prediction and long-LPC predictor
  candidates (orders to 64), exact-chosen against the
  payload-v4 result so no frame regresses (section 5).
  Measured 44.1 kHz stereo 16-bit payload vs v0.52:
  realistic generated suite -1.33% aggregate,
  speech-like -0.1% to -0.9%; audio encode ~1.76x
  v0.52 level 3, decode ~1.11x. Video codec unchanged
  (speed/size ideas measured and rejected this cycle).
  0.52.0 is an audio-encode speed release: output is
  byte-identical to 0.51.0 at every encode level and the
  container stays v28 (audio) / v25/v3 (video-only).
  0.51.0 adds container v28 (written only for streams with
  audio; video-only files stay byte-identical v25/v3, bench
  video sizes unchanged): coded audio payload v4 —
  refined adaptive-arithmetic contexts (zero flag on the
  previous four residuals' zero pattern, sign on the
  previous three sign classes, lower bits on bit-position
  class; 784 contexts, count-based adaptation rates),
  both adaptive modes actually encoded and the smallest
  finished payload emitted, so no frame regresses
  against payload v3/v2/v1 or PCM (section 5). Measured
  44.1 kHz stereo 16-bit 1 s payload bytes vs v0.50:
  music-like -5.8%, transient -20.1%, quiet -11.4%,
  correlated -2.2%; speech-like/silence/noise/DC
  unchanged. On more realistic generated signals
  (formant speech, chord/kick music, inharmonic piano)
  -1.1% to -4.5%, the honest real-audio guide. Audio
  encode ~1.6-2.3x v0.50 at 4096-sample frames (both
  adaptive modes trialled), decode comparable to v3.
  Video codec unchanged (speed ideas measured and
  rejected this cycle). libzvx
  0.50.0 adds container v27 (written only for streams with
  audio; video-only files stay byte-identical v25/v3, bench
  video sizes unchanged): coded audio payload v3 —
  adaptive binary arithmetic residual coding (zero flag /
  sign / magnitude class / lower bits, 272 adaptive
  contexts, no transmitted tables) on top of the v2
  predictors and couplings, actually encoded for the best
  candidates and emitted only when strictly smaller than
  the best v2/v1 payload, so no frame regresses
  (section 5). Measured 44.1 kHz stereo 16-bit 1 s payload
  bytes vs v0.49: speech-like -40%, music-like -24%,
  transient -51%, sine -44%, quiet -39%; silence/noise/DC
  unchanged. Caveat: these synthetic residuals are
  small/nonstationary (Rice's weakest case); real-audio
  gains will be smaller. Audio encode +7-35% vs v0.49 on compressible
  signals (+49% on noise; adaptive trials), decode
  ~5-7 ms per second of stereo.
  Video encode speed only (fused rANS renorm, prefetch;
  output byte-identical, footage encode ~-1% interleaved
  A/B). libzvx
  0.49.0 adds container v26 (written only for streams with
  audio; video-only files stay byte-identical v25/v3, bench
  video sizes unchanged): packed v24 framing for every
  video type (HDR/alpha included, payload stays the v3
  codec) and coded audio payload v2 — left/side and
  right/side coupling plus context Rice, exact-costed
  against the v0.48 form and PCM (section 5). Measured
  44.1 kHz stereo 1 s vs v0.48: music-like -19.8%,
  transient -48.9%, correlated -5.7%, speech-like -1.4%,
  sine/quiet/silence/noise unchanged. Audio decode is
  1.18-2.5x faster (64-bit bit accumulator, clz unary
  runs; output identical). libzvx
  0.48.0 is a speed-recovery release over 0.47.0 with
  byte-identical output (container stays v25): audio
  encode 6-19x faster (LPC analysis once per
  coupling/channel with Levinson snapshots, residual
  bit-count histograms for exact Rice costing across
  partition orders, bulk unary writes; decoder
  untouched) and AVX-512BW/VL present-row scans in
  encoder scheme costing (footage encode about -0.5%
  single-thread interleaved A/B; larger AVX-512 clones
  measured slower, rejected). Bench sizes unchanged
  (footage 24,895,050 bytes, 30.01% of raw, 0.85x
  FFV1). libzvx
  0.47.0 adds container v25: v24 plus lossless coded audio
  frames (exact-choice coded vs PCM per frame; fixed/LPC
  predictors, Rice partitions, mid/side coupling; section
  5), a 1-lane rANS gate for small tiles, and byte-identical
  AVX2 encode clones. Bench video sizes unchanged from
  0.46.0 (footage 24,895,050 bytes, 30.01% of raw, 0.85x
  FFV1); HDR/alpha stay container v3. libzvx
  0.46.0 is a speed-recovery release over 0.45.0 with
  byte-identical output (container stays v24; merged
  interleaved A/B vs v0.45, median of 5 CPU: footage encode
  -0.7% single-thread / -1.8% default, decode neutral within
  layout noise; pan encode +0.9% single-thread and noise
  encode +0.3% default disclosed). Container v24
  is implemented in libzvx 0.45.0: packed header/descriptors,
  packed frame headers ((payload_len << 2) | tag uvarint),
  packed tiling index + length-prefixed footer (legacy `ZVXI`
  fallback), and the v23 payload codec (lane-gated rANS
  tiles, sign scheme 8 = sign3 x WW-sign via ext bit 6,
  old-mode EG dk=-2 via old-field value 3; frame format in
  src/codec23.h). Footage -4,201 bytes (24,895,050, 30.02%
  of raw, 0.85x FFV1), pan -6.3%, ball -1.9%, demo -301 B,
  texture -45 B, noise -92 B vs v0.44; no clip regresses.
  Container v23 was implemented in libzvx 0.44.0: compact frame headers
  (1-byte tag + uvarint payload_len, implicit per-type frame
  numbers with an explicit-number escape) and a compact
  `ZVXJ` index (uvarint offset-deltas + flags byte) around
  the unchanged v22 payload codec, plus byte-identical
  encode speed work. Footage -726 bytes (30.02% of raw,
  0.85x FFV1), pan -3.2%, ball/demo -4.8%, texture -294 B,
  noise -726 B; payloads byte-identical to v0.43.
  -0.24%; frame format in src/codec22.h, otherwise
  identical to v21). Container v21
  was implemented in libzvx 0.40.0 (v0.41 is a
  speed-recovery release over v0.40, bitstream
  unchanged; chroma-lift Ylift,
  RGB mode-shift bias splits, gradient-branch predictor
  terms, flag-first payload, mode/MV section variant,
  retuned quantization sets, seventh exact-costed
  context schemes; footage 30.14% -> 30.05% of raw,
  pan -4.3%, ball -2.6%, demo -2.7%, texture -0.87%,
  noise -0.003%; Speed is roughly unchanged within host-load noise (footage enc 8.98 s / dec 3.30 s in this bench vs 7.82 / 3.74 for v0.39 and FFV1 2.16 / 1.87; no interleaved A/B was run for this size release); frame format in
  src/codec21.h, otherwise identical to v20. Container v20
  was implemented in libzvx 0.38.0 (v0.39 speed recovery over
  v0.38, bitstream unchanged; sixth exact-costed
  context scheme per stream — flag hi rows by wmag5,
  magnitude by wmag7 x nemag3, sign split by mag>=8, tail
  by nmag5 x wmag5; every table-quantization index
  exact-costed, sign shifts {0,3,5,6} and tail {0,1,2}
  signalled in a flag-bit-7 extension byte; old-mode
  table quantization shifts {0,1,2} signalled by flag
  bit 3 plus a 1-byte field; trimmed tile/stream
  signalling — 1-byte tile header, uvarint tile and
  new-mode stream lengths, tail length derived — and an
  encoder-only keyframe flip for (near-)all-intra
  predicted frames, with the container index marked from
  the coded flag byte; footage 30.15% -> 30.14% of raw,
  pan -7.7%, ball -6.3%, demo -6.2%, texture -0.5%,
  noise -0.004%; footage encode +21% single-thread /
  +30% default, decode neutral, vs v0.37 interleaved
  A/B median of 5; frame format in
  src/codec20.h, otherwise identical to v19. Container v19
  was implemented in libzvx 0.36.0 (v0.37 speed recovery,
  byte-identical output; fifth exact-costed
  context scheme per stream — flag split by checkerboard
  phase, sign by NN-sign x W-sign, magnitude by wmag7 x
  nmag3, tail by grad x nmag5 — signalled with per-stream
  frequency-table quantization indices in a 2-byte
  scheme/quant field; entropy-coded mode/MV section
  under frame flag bit 4, written only when strictly
  smaller than the raw bitmaps; retuned Ylift
  cross-channel coefficient; per-frame tile-edge
  neighbour rule in flag bits 5-6, bit 7 reserved;
  footage 30.36% -> 30.15% of raw (-0.69%), pan -50%,
  ball -9.8%, demo -9.9%, texture -2.0%, noise -0.07%;
  footage encode +21% / decode +4% vs
  v0.35 interleaved A/B; frame format in src/codec19.h,
  otherwise identical to v18. Container
  v18 was implemented in libzvx 0.34.0 (v0.35 speed
  recovery, byte-identical output; fourth exact-costed
  context scheme for flag/sign/magnitude, scheme byte
  2 bits/stream, table EG orders binary EG9 / magnitude
  EG8, gradient-branch predictor terms, Ylift-intra
  cross-channel residual prediction, mode lambda 16384;
  footage 30.47% -> 30.36% of raw, texture -4.0%, pan
  -1.3%, ball -0.8%, demo -0.7%, noise unchanged;
  footage encode +10% / decode +4% vs v0.33 interleaved
  A/B; frame format in src/codec18.h, otherwise identical
  to v17. Container v17 was implemented in libzvx
  0.31.0 (v0.32/v0.33 speed recovery, byte-identical
  output; per-stream new-mode
  context schemes exact-costed independently per frame,
  signalled in one scheme byte present iff frame flag
  bit 3 is set; footage 30.48% -> 30.47% of raw, a
  synthetic texture clip -16.7%, pan/ball/demo/noise
  unchanged; frame format in src/codec17.h, otherwise
  identical to v16. Container v16 was
  implemented in libzvx 0.30.0 (stores the frame-pooled
  frequency tables as packed bitstreams — escape-min binary
  codes, magnitude bitmaps, generic Exp-Golomb gaps/freqs
  with the last frequency derived from the 4096 sum — and,
  in the new entropy mode, exact-costs a richer context set
  per frame (flag 2322, sign 3240) against the v15 base set
  under frame flag bit 3; gradient-branch predictor gains
  a (NE-N)/8 correction; footage 30.83% -> 30.48% of raw,
  0.88x -> 0.87x FFV1, pan -6.1%, ball -13.7%, demo -13.5%,
  noise unchanged; frame format in src/codec16.h, otherwise
  identical to v15. Container v15 was implemented in libzvx
  0.29.0 (reallocates the new entropy
  mode's contexts to decoder-known neighbour-residual features
  — flag 402 contexts on the W/N/NN/NE/WW/NW residual-zero
  pattern, sign 270 on the previous symbol's sign class,
  magnitude 252 on the previous-magnitude class — and blends
  the MED gradient-branch predictor to (3*AVG(W,N)+W+N-NW)/4;
  footage 31.42% -> 30.83% of raw, 0.89x -> 0.88x FFV1,
  pan/ball/noise/demo unchanged, encode/decode faster than
  v0.28 via SSE2 intra prediction and sampled-mode symbol
  lists; frame format in src/codec15.h, otherwise identical
  to v14. Container v14 was implemented in libzvx 0.28.0
  (adds the Ylift colour
  transform as transform 4 — tile_flags bits 1..3, mask
  bit 4 — chosen per frame against the per-tile four-way
  gate by aggregated sampled gate estimates; footage
  31.60% -> 31.42% of raw, 0.90x -> 0.89x FFV1, other
  bench clips unchanged; frame format in src/codec14.h,
  otherwise identical to v13. The v13 format: per-frame choice
  between the v12 60/234-context structure and a
  flag/magnitude/sign/tail split, order-2 Exp-Golomb
  frequency tables with freq-opt allocation, AVG(W, N)
  predictor in the MED gradient branch; footage 32.98% ->
  31.60% of raw, 0.94x -> 0.90x FFV1, pan -3.3%, ball
  -13.5%, noise unchanged; frame format documented in
  src/codec13.h). Container v12 was implemented in libzvx
  0.19.0-0.25.0 (v0.20-v0.24 are
  speed-only, byte-identical bitstream: v0.20 per-thread
  scratch-arena reuse, present-symbol table passes,
  in-place rANS renorm emit; v0.21 fused tile histogram,
  per-block-run MC plane resolution, histogram-summed
  raw-fallback cost, present-symbol costing passes —
  footage encode -30% single-thread in interleaved A/B vs
  v0.20; v0.22 templated residual/decode loops, per-tile
  decode dispatch, unrolled rANS encoder — single-thread
  encode -8% footage / -25% noise, pan decode -14% in
  interleaved A/B vs v0.21; v0.23 decode lane states in
  rotating locals with per-transform loop specialisation,
  encode mode-mix dispatch for residuals/gate, inlined
  motion search — single-thread decode -7% footage /
  -18% pan, encode -6% pan / -3% ball, footage encode
  neutral, in interleaved A/B vs v0.22; v0.24 gate
  mode-mix folding, SSE2 diagonal half-pel row fill in
  the mode decision, aligned mode-decision entry —
  single-thread encode -2% footage in interleaved A/B
  vs v0.23, decode unchanged; v0.25 is a byte-identical
  undefined-behaviour cleanup — unsigned zigzag in the
  legacy codecs (codec.c-codec10.c; codec11/12 were already
  safe), well-defined unzigzag everywhere, full test suite
  clean under ASan/UBSan, no size or speed change)
  (interleaved
  4-state rANS
  per tile — symbol i on lane i mod 4, one shared renorm
  byte stream, 16-byte lane-state header; footage decode
  3.33 s -> 3.05 s at +~10.5 bytes/tile, size still 32.98%
  of raw, 0.94x FFV1; frame format documented in
  src/codec12.h). Container v11 was implemented in libzvx
  0.18.0 (frame-pooled frequency tables, per-frame
  60/234-context scheme, four per-tile colour transforms;
  footage 34.24% -> 32.98% of raw; src/codec11.h). Container
  v10 and the v0.16 codec below were implemented in libzvx
  0.16.0/0.17.0 (MED-branch contexts + mode-shift bias,
  §4.1/§4.2; footage 35.13% -> 34.24% of raw, 0.97x FFV1).
  v0.17 is a speed-only
  release with a byte-identical bitstream (SSE2 SAD, interior
  neighbour fast paths, split-domain entropy costing, packed
  symbol/rANS tables — footage encode 7.09 s -> 4.95 s,
  decode 4.40 s -> 3.50 s on the bench VM). v0.14 was a speed-only release with a byte-identical
  bitstream (MC plane row cache, direct decode-table build,
  motion-search visited-candidate skip — footage encode
  8.50 s -> 5.71 s, decode 4.70 s -> 2.70 s on the bench VM).
  Container v1 (v0.2), v2 (v0.3), v3 (v0.4+), v4
  (v0.8/v0.9), v5 (v0.10), v6 (v0.11), v7 (v0.12), v8
  (v0.13/v0.14), v9 (v0.15), v10 (v0.16/v0.17) and v11
  (v0.18) files still decode; the v1 payload format is documented in the v0.2 spec
  for reference, the v2 payload in §3.3/§4.4 below. v0.5 adds
  benchmarks vs FFV1, a demo clip, release polish and the MIT
  license file (see BENCHMARKS.md). v0.6 adds multithreaded
  encode with an unchanged bitstream: outputs are byte-identical
  at any thread count. v0.7 adds no codec change: honest
  benchmarks on real camera footage (ParkJoy) plus a lossless
  x264rgb column — on real footage ZVX is currently 1.74x the
  size of FFV1, so §2 goal 2 (beat current lossless formats on
  real-world video) is not yet met. v0.8 takes the first step
  toward closing that gap: context-adaptive rANS (four
  per-tile frequency tables selected by local activity) with the
  MED predictor kept — see §4.2 and the GAP experiment note in
  §4.1. v0.9 changes no codec: faster encode/decode with a
  byte-identical bitstream (see README, v0.9 results). v0.10
  adds per-tile reversible YCoCg-R colour-transform selection
  for 8-bit RGB (container v5, §4.5): on real camera footage
  ZVX drops from 57.74% to 47.44% of raw, beating lossless
  x264rgb (56.59%) and narrowing the FFV1 gap to 1.35x.
  v0.11 splits the rANS contexts by channel and intra/inter
  (24 tables per tile, container v6, §4.2): footage drops to
  44.63% of raw and the FFV1 gap to 1.27x. v0.12 compresses
  the frequency tables themselves (Exp-Golomb bit-packed
  entries, container v7, §4.2/§4.4): footage drops to 43.37%
  of raw and the FFV1 gap to 1.23x. v0.13 splits each context
  by whether the previous symbol was zero (48 tables per tile,
  container v8, §4.2): footage drops to 42.18% of raw and the
  FFV1 gap to 1.20x. v0.15 fixes the mode decision the SAD
  criterion was getting wrong on noisy footage (entropy-approx
  costing in both colour domains) and bit-packs the mode/MV
  section (container v9, §3.3/§4.1): footage drops to 35.13%
  of raw, level with FFV1 (35.23%), pan drops 63% and ball
  33%. v0.16 refines the context model now that footage is
  ~all-intra: low-activity intra contexts split by which MED
  branch fired, inter contexts shrink to a 2-band model (60
  tables), plus a causal mode-shift bias (container v10,
  §4.1/§4.2): footage drops to 34.24% of raw (0.97x FFV1),
  pan drops 54% and ball 41%. Mean (JPEG-LS-style) bias
  correction was measured and rejected (+4.6% on footage —
  it destroys P(residual = 0)).

## 1. Goals

1. **Bit-exact lossless video.** Decoding a `.zvx` file must reproduce the
   source frames pixel-for-pixel. No quality loss, ever.
2. **Better compression than current lossless formats** (FFV1, HuffYUV,
   Ut Video, H.264/AV1 lossless modes) on real-world video.
3. **Fast encode and decode.** Multithreaded, tile-based encode and
   decode; smooth 4K playback on ordinary hardware. Threaded encode
   (v0.6) must produce output byte-identical to single-threaded
   encode — the bitstream never depends on the thread count.
4. **Complete container.** Video + audio + metadata + chapters in one file.
5. **Modern features.** HDR (PQ/HLG), alpha channel (transparency),
   8/10/12/16-bit depth, high frame rates.
6. **Simple, open spec.** Small enough for one person to implement; no
   royalties, no patents.

## 2. Non-goals (v1)

- Lossy compression. (A lossy mode may come later as a separate profile,
  never inside the lossless core.)
- DRM or encryption.
- Live low-latency streaming protocol (the file format must stay
  streamable, but a streaming protocol is out of scope).

## 3. Container layout

All integers are little-endian. A `.zvx` file is:

```
[ File Header ] [ Video Descriptor ]
[ Audio Descriptor (only if the audio flag is set) ]
[ Frame ... ] [ Metadata (only if chapters exist) ] [ Index ] [ Footer ]
```

Container v24-v45 pack the header/descriptors/frame headers/
index/footer (§3.1-3.5); containers <= v23 use the fixed
8-byte header, 24-byte video descriptor and 8-byte audio
descriptor described there.

The index and metadata sections are defined in §3.4/§3.5; v0.2
and v0.3 files end after the last frame (no trailer).

### 3.1 File header

Container v24-v45 header (6 bytes): magic (4), version (1),
flags (1; bit 0 has audio, other bits reserved and
must be zero). Containers <= v23: 8 bytes (magic, version,
flags, u16 header size = 8).

| Field | Size | Value |
|---|---|---|
| magic | 4 bytes | `ZVX1` |
| version | 1 byte | `45` (files with audio written by v0.88-v0.105, any depth/alpha; `44` files with audio written by v0.86/v0.87, any depth/alpha; `43` files with audio written by v0.84/v0.85, any depth/alpha; `42` files with audio written by v0.78-v0.83, any depth/alpha; `41` files with audio written by v0.75-v0.77, any depth/alpha; `40` files with audio written by v0.73/v0.74, any depth/alpha; `39` files with audio written by v0.71/v0.72, any depth/alpha; `38` files with audio written by v0.70, any depth/alpha; `37` files with audio written by v0.68/v0.69, any depth/alpha; `36` files with audio written by v0.66/v0.67, any depth/alpha; `35` files with audio written by v0.63/v0.64/v0.65, any depth/alpha; `34` files with audio written by v0.61/v0.62, any depth/alpha; `33` files with audio written by v0.59/v0.60, any depth/alpha; `32` 8-bit RGB files written by v0.58, with or without audio, and video-only 8-bit RGB written by v0.59-v0.105; `31` files with audio written by v0.56/v0.57, any depth/alpha, and HDR/alpha with audio written by v0.58; `30` 8-bit RGB files written by v0.55, with or without audio, and video-only 8-bit RGB written by v0.56; `29` files with audio written by v0.53/v0.54, any depth/alpha, and HDR/alpha with audio written by v0.55; `28` files with audio written by v0.51/v0.52; `27` files with audio written by v0.50; `26` files with audio written by v0.49; `25` 8-bit RGB files written by v0.47/v0.48 and video-only v0.49; `24` v0.45/v0.46; `23` v0.44, `22` v0.42/v0.43, `21` v0.40/v0.41, `20` v0.38/v0.39, `19` v0.36/v0.37, `18` v0.34/v0.35, `17` v0.31-v0.33, `16` v0.30, `15` v0.29, `14` v0.28, `13` v0.26/v0.27, `12` v0.19-v0.25, `11` v0.18, `10` v0.16/v0.17, `9` v0.15, `8` v0.13/v0.14, `7` v0.12, `6` v0.11, `5` v0.10, `4` v0.8/v0.9, `3` for HDR or alpha, `2` for v0.3 files, `1` for v0.2 files) |
| flags | 1 byte | bit 0: has audio; other bits reserved, must be zero (v24). Containers <= v23: bit 1 has alpha, bit 2 has index |
| header size | 2 bytes | `8` |

### 3.2 Stream descriptors

Container v24-v45 video descriptor: uvarint width, height,
fps_num, fps_den, then one packed byte (bits 0..1 colour,
2..3 depth index 8/10/12/16, 4..5 transfer, 6 alpha,
7 reserved zero). v24/v25 are defined only for 8-bit RGB
without alpha (transfer <= 2; v30/v32 likewise); other
combinations are corrupt. v26-v29, v31, v33, v34, v35, v36, v37, v38, v39, v40, v41, v42, v43, v44 and v45
carry every depth/alpha combination (colour must still be RGB,
transfer <= 2). Container v24-v45 audio
descriptor (audio flag set):
uvarint sample_rate, then one packed byte (bits 0..5
channels-1 for 1..63 channels, value 63 = escape followed
by a uvarint channel count 64..65535, bit 6 = 24-bit
samples (else 16), bit 7 reserved zero). Uvarints are
canonical unsigned LEB128, at most 5 bytes.

Video descriptor (24 bytes, containers <= v23):

| Field | Size |
|---|---|
| width | u32 |
| height | u32 |
| fps_num | u32 |
| fps_den | u32 |
| color | u8 (0 RGB, 1 YCbCr 4:4:4, 2 YCbCr 4:2:2, 3 YCbCr 4:2:0) |
| bit_depth | u8 (8, 10, 12, 16) |
| transfer | u8 (0 SDR, 1 PQ, 2 HLG) |
| has_alpha | u8 (0 or 1) |
| reserved | u32 (0) |

Audio descriptor (8 bytes, containers <= v23, present only when the audio flag is set):

| Field | Size |
|---|---|
| sample_rate | u32 |
| channels | u16 |
| bits_per_sample | u8 (16 or 24) |
| reserved | u8 (0) |

### 3.3 Frame data

In container v24-v45 each frame starts with a packed header:
one uvarint `(payload_len << 2) | tag` (tag bit 0 = audio,
bit 1 = explicit frame number), followed by a uvarint
frame_no only when tag bit 1 is set. Frame numbers are
otherwise implicit per type in file order, as in v23.
Uvarints are canonical (minimal, at most 5 bytes);
payload_len keeps the 512 MiB cap. The v24/v25 video payload
is the v23 payload codec (below); HDR/alpha stay
container v3 there (v26-v29/v31 below).

Container v25 is v24 plus lossless coded audio frames:
an audio frame whose explicit frame_no has bit 31 set
(the low 31 bits are the frame number) carries a coded
payload (section 5) instead of raw PCM; every other
frame is byte-identical to v24, and the packed index is
unchanged (a coded audio entry is explicit in the index
and the reader cross-checks bit 31 against its header).
The encoder writes a coded frame only when it is
strictly smaller than the PCM form including header
signalling, so audio never regresses. Container v26 is
the same packed framing for every video type (HDR/alpha
video payloads are the v3 codec, 8-bit RGB the v23 codec)
plus coded audio payload v2 (section 5); it is written
only for streams with audio, so video-only files keep
the v25 (8-bit RGB) / v3 (HDR/alpha) form byte-identical.
Container v27 is the same framing with coded audio
payload v3 (section 5), likewise audio-only. Container
v32 is the same framing for 8-bit RGB only (the v25
payload codec: exact-chosen adaptive-arithmetic flag
and/or sign streams, ext3 bit 3 = flag-adaptive, see
the 0.58.0 note at the top) with coded audio payload
v6 as in v31 when audio is present; HDR/alpha never
use v32 (v31 with audio, v3 video-only), and v32 with
HDR/alpha is rejected. Container v31 is the same framing for every video type,
written only for streams with audio: the v24 payload
codec for 8-bit RGB, the v3 payload codec for HDR/alpha,
and coded audio payload v6 (section 5); video-only
streams stay v30/v3. Container v33 is the same framing for every video type,
written only for streams with audio: the v25 payload
codec for 8-bit RGB, the v3 payload codec for HDR/alpha,
and coded audio payload v7 (section 5); video-only
streams stay v32/v3. Container v34 is the same framing
for every video type, written only for streams with
audio: the v25 payload codec for 8-bit RGB, the v3
payload codec for HDR/alpha, and coded audio payload
v8 (section 5); video-only streams stay v32/v3.
Container v45 is the same framing for every video
type, written only for streams with audio: the v25
payload codec for 8-bit RGB, the v3 payload codec for
HDR/alpha, and coded audio payload v19 (section 5);
video-only streams stay v32/v3. Container v44 is the
same framing with coded audio payload v18 (section 5),
likewise audio-only. Container v43 is the
same framing with coded audio payload v17 (section 5),
likewise audio-only. Container v42 is the
same framing with coded audio payload v16 (section 5),
likewise audio-only. Container v41 is the same framing
with coded audio payload v15 (section 5), likewise
audio-only. Container v40 is the
same framing with coded audio payload v14 (section 5),
likewise audio-only. Container v39 is the
same framing with coded audio payload v13 (section 5),
likewise audio-only. Container v38 is the
same framing with coded audio payload v12 (section 5),
likewise audio-only. Container v37 is the
same framing with coded audio payload v11 (section 5),
likewise audio-only. Container v36 is the
same framing with coded audio payload v10 (section 5),
likewise audio-only. Container v35 is the
same framing with coded audio payload v9 (section 5),
likewise audio-only.
Container
v30 is the same framing with the v24 payload codec for
8-bit RGB (exact-chosen adaptive-arithmetic sign stream,
see the 0.55.0 note at the top) and coded audio payload
v5 as in v29; HDR/alpha never use v30. v29 is the same
framing with coded audio payload v5
(section 5). v28 is the same framing with coded audio
payload v4
(section 5), likewise audio-only.

In container v23 each frame starts with a compact header: a
1-byte tag (`V`/`A` = video/audio with implicit frame number,
lowercase `v`/`a` = an explicit uvarint frame_no follows),
then a uvarint payload_len. Video and audio frame numbers
count separately from 0 in file order; the explicit form is
used only when the number is not the next implicit one.
Uvarints are canonical unsigned LEB128 (minimal form, at
most 5 bytes); non-canonical, overflowing or truncated
encodings are corrupt, and payload_len keeps the 512 MiB
cap. The v23 video payload is the v22 payload codec
unchanged (below); HDR/alpha stay container v3.

In containers <= v22 each frame starts with a 12-byte header:

| Field | Size |
|---|---|
| type | u8 (`V` = 0x56 video, `A` = 0x41 audio) |
| flags | u8 (0 in v0.3) |
| frame_no | u32 (video frames count from 0) |
| payload_len | u32 |
| reserved | u16 (0) |

- Video payload (v23, container version 24): as v22
  (below), except tile headers carry a lane code in bits
  4..5 (0 = 4 rANS lanes, 1 = 2, 2 = 1, 3 reserved/
  rejected; bits 6..7 reserved, raw tiles are exactly
  0x01; the encoder writes 2 lanes for coded tiles
  estimated under 4096 bytes), sign scheme 8 (sign3 x
  WW-sign class, 7290 contexts) is signalled by ext bit 6
  with the scheme-field sign bits = 3 (ext bit 6 otherwise
  rejected), and old-mode EG dk=-2 is old-field EG choice
  value 3. Full format in src/codec23.h. Always 8-bit
  RGB; HDR and alpha still use v3.
- Video payload (v22, container versions 22/23): as v21
  (below), except eighth exact-costed context schemes
  (flag7/sign7/mag7/tail5, tail5 via ext2 bit 5), old-mode
  quant shifts {0..5} jointly exact-costed with an
  EG-order delta {-1,0,+1} in the old field byte,
  new-mode EG-order choice and mode/MV variants 2a/2b via
  ext2, a domain-split gradient-branch predictor retune,
  Ylift c2 = floor(85*(R-G)/256), an RGB branch-0/1 term
  (ext bit 5) and encoder-only mode-decision calibration.
  Full format in src/codec22.h. Always 8-bit RGB; HDR
  and alpha still use v3.
- Video payload (v21, container version 21): as v20
  (below), except the payload starts at the frame flag
  byte (no u32 width/height prefix; dimensions come
  from the video descriptor), DOM_YLIFT is chroma-lift
  (c2 = (B-G) - floor(5*(R-G)/16), cross term
  round(4*r1/16) / round(9*r1/16) for |r1| >= 16),
  RGB mode-shift bias contexts split by (NW<W) and, on
  all-intra tiles, (N<NW), the gradient-branch predictor
  gains trunc((N-NW)/16) + trunc((W-NW)/32), a mode/MV
  section variant is exact-costed against the base
  coded section and raw bitmaps (ext bit 3), quant sets
  are old {0,1,2,3} / magnitude {0,3,4,5} / sign
  {0,3,5,7} with flag table EG(8-shift), and seventh
  context schemes (flag6/mag6/sign6/tail4, tail4 via
  ext bit 4) join the exact-costed set. The ext byte
  (frame flag bit 7) may appear in any mode: bits 0..1
  tail quant, bit 2 sign quant high bit, bit 3 mode
  variant, bit 4 tail4, bits 5..7 reserved/rejected.
  Full format in src/codec21.h. Always 8-bit RGB; HDR
  and alpha still use v3.
- Video payload (v20, container version 20): as v19,
  except a sixth context scheme per stream, every
  quantization index exact-costed, old-mode table
  quantization, trimmed tile/stream signalling (1-byte
  tile header, uvarint lengths, tail length derived)
  and an encoder-only keyframe flip. Full format in
  src/codec20.h. Always 8-bit RGB; HDR and alpha still
  use v3.
- Video payload (v19, container version 19): as v18,
  except a fifth context scheme per stream, per-frame
  table quantization in a 2-byte scheme/quant field, an
  entropy-coded mode/MV section, a retuned Ylift cross
  coefficient and a tile-edge neighbour rule. Full
  format in src/codec19.h. Always 8-bit RGB; HDR and
  alpha still use v3.
- Video payload (v18, container version 18): as v17,
  except a fourth context scheme for flag/sign/
  magnitude, binary EG9 / magnitude EG8 table orders,
  gradient-branch predictor terms and Ylift cross-
  channel residual prediction. Full format in
  src/codec18.h. Always 8-bit RGB; HDR and alpha still
  use v3.
- Video payload (v17, container version 17): as v16,
  except per-stream new-mode context schemes exact-
  costed independently per frame, signalled in one
  scheme byte present iff frame flag bit 3 is set.
  Full format in src/codec17.h. Always 8-bit RGB; HDR
  and alpha still use v3.
- Video payload (v16, container version 16): as v15
  (below), except the pooled frequency tables are packed
  bitstreams (one per transform/set, byte-aligned only at
  set end; §4.2), frame flag bit 3 selects the rich
  new-mode context set (flag 2322 / sign 3240 contexts,
  §4.2) over the v15 base set, and the gradient-branch
  predictor adds the (NE - N) / 8 correction (§4.1). Full
  format in src/codec16.h. Always 8-bit RGB; HDR and alpha
  still use v3.
- Video payload (v15, container version 15): as v14
  (below), except the new entropy mode's contexts are the
  neighbour-feature ones (§4.2: flag 402, magnitude 252,
  sign 270, tail 12 contexts) and the intra predictor is
  the (3*AVG(W, N) + W + N - NW) / 4 blend in the MED
  gradient branch (§4.1). Full format in src/codec15.h.
  Always 8-bit RGB; HDR and alpha still use v3.
- Video payload (v14, container version 14): as v13
  (below), except a fifth colour transform, Ylift
  (transform 4: tile_flags bits 1..3, transform-mask
  bit 4; §4.5). Full format in src/codec14.h. Always
  8-bit RGB; HDR and alpha still use v3.
- Video payload (v13, container version 13): as v12 (below),
  except the payload flags gain bit 2 (entropy mode), the
  frequency-table freq fields are order-2 Exp-Golomb, the
  intra predictor is AVG(W, N) in the MED gradient branch,
  and in the new entropy mode each transform carries four
  pooled table sets (flag 1746 binary contexts, magnitude
  234 contexts capped at 8 with escape, sign 336 binary
  contexts, tail 12 contexts) and each coded tile carries
  four length-prefixed interleaved 4-state rANS sub-streams
  (flag/magnitude/sign/tail). Full format in src/codec13.h.
  Always 8-bit RGB; HDR and alpha still use v3.
- Video payload (v12, container version 12): as v11, except
  each coded tile's rANS stream is interleaved 4-state
  (symbol i on lane i mod 4, 16-byte lane-state header).
  Full format in src/codec12.h.
- Video payload (v11, container version 11): frame-pooled
  frequency tables per colour transform (tiles carry no
  tables), per-frame 60/234-context scheme choice, four
  per-tile colour transforms. Full format in src/codec11.h.
- Video payload (v10, container version 10): as v9, with
  the 60-context model and mode-shift bias (§4.1/§4.2).
- Video payload (v9, container version 9): as v8, except the
  motion data of predicted frames is bit-packed. After the
  9-byte payload header: mode bits (1 bit per 16x16 block,
  raster order, LSB first within each byte; 1 = inter,
  0 = intra), then MV-same bits (1 bit per inter block,
  raster order; 1 = the motion vector equals its predictor,
  the per-component median of the left / top / top-right
  neighbours' MVs with intra or out-of-frame neighbours
  counting as (0,0)), then for each inter block whose MV
  differs from the predictor, two zigzag LEB128 varints of
  (mv - predictor) in half-pel units, raster order. Tiles
  follow as in v8. Always 8-bit RGB; HDR and alpha still
  use v3.
- Video payload (v8, container version 8): as v7, except each
  coded tile carries 48 per-context frequency tables (the v7
  contexts split by previous-symbol-zero-or-not, §4.2).
  Always 8-bit RGB; HDR and alpha still use v3.
- Video payload (v7, container version 7): as v6, except each
  tile's 24 frequency tables are Exp-Golomb bit-packed (§4.2).
  Always 8-bit RGB; HDR and alpha still use v3.
- Video payload (v6, container version 6): as v5, except each
  coded tile carries 24 per-context frequency tables
  (activity x channel x intra/inter, §4.2) instead of four.
- Video payload (v5, container version 5): the same 9-byte
  payload header, motion data and four-table tiles as v4, plus
  per-tile colour-transform selection (§4.5): tile_flags bit 1
  marks a YCoCg-R tile. Always 8-bit RGB; HDR and alpha still
  use v3.
- Video payload (v4, container version 4): the same 9-byte
  payload header as v2 (u32 width, u32 height, u8 flags), then
  motion data and tiles as in v2; each coded tile carries four
  per-context frequency tables instead of one (§4.4). Always
  8-bit RGB; HDR and alpha still use v3.
- Video payload (v3, container version 3): `u32 width, u32 height,
  u8 flags` (bit 0: predicted frame), `u8 bit_depth, u8 has_alpha,
  u8 reserved`, then motion data for predicted frames (one byte
  per 16x16 block: 0 intra, 1 inter; inter blocks add two zigzag
  LEB128 varints, the motion vector in half-pel units), then tiles
  in raster order, each prefixed with its `u32` length. Tile layout
  is defined in §4.4.
- Video payload (v2, container version 2): the same, without the
  `bit_depth` / `has_alpha` / `reserved` bytes (9-byte payload
  header instead of 12); always 8-bit RGB.
- Audio payload: raw PCM bytes, or (container v25-v44) a coded
  payload as in section 5. `zvxenc` writes audio in
  16384-sample-per-channel frames.

### 3.4 Index

The file ends with an index and a footer, written by the
encoder after the last frame (v0.4 and later). The full trailer
layout is:

```
[ Frame ... ] [ Metadata (only if chapters exist) ] [ Index ] [ Footer ]
```

Packed index + footer (container v24-v45): entries tile the
frame region exactly (first entry at the first frame, each
next entry where the previous frame ended, last frame
ending at the trailer; no entries only when the frame
region is empty). Each entry is a uvarint
`(offset_delta << 3) | flags` (flags bit 0 type, bit 1
keyframe, bit 2 explicit frame_no follows; the first
entry's delta is from the frame-region start, so 0) plus a
uvarint frame_no only when bit 2 is set. The footer is the
last bytes of the file: uvarint metadata_len, uvarint
index_len, u8 tail_len (the footer's own length, 3..11),
so the metadata/index regions are located by counting back
from EOF; the count is implicit in the index region
length. The reader validates exact tiling, exact region
consumption and cross-checks every entry against its frame
header. Entries that cannot tile (or a write-only stream,
where the frame-region start cannot be peeked) fall back
to the legacy `ZVXI` index/footer inside the v24-v45 file;
the reader tells it apart by the magic plus the legacy
index region ending exactly at EOF-16. A structurally
plausible packed footer whose index/metadata then fails
validation is corrupt; a tail that cannot be a packed
footer at all (tail_len out of range, non-canonical
lengths, regions exceeding the file) means no index.

Footer (16 bytes, containers <= v23 and the legacy
fallback; the last bytes of the file):

| Field | Size | Value |
|---|---|---|
| magic | 4 bytes | `ZVXJ` (compact index, container v23) or `ZVXI` (legacy index; also the fallback inside a v23-v33 file when entries cannot be delta-coded / cannot tile) |
| index_offset | u32 | absolute file offset of the index |
| index_count | u32 | number of index entries |
| metadata_offset | u32 | absolute file offset of the metadata, or 0 when there are no chapters |

Compact index (footer magic `ZVXJ`, container v23 only):
`index_count` entries with no count field, each a uvarint
offset-delta (first entry: absolute offset), a flags byte
(bit 0 type, bit 1 keyframe, bit 2 explicit frame_no
follows, bits 3..7 reserved/rejected) and a uvarint
frame_no only when bit 2 is set. Frame numbers are
otherwise implicit per type in entry order; payload_len is
not stored — the reader reads it from the frame header at
the entry offset and cross-checks tag/type, frame number,
payload bounds inside the frame region, strictly increasing
non-overlapping offsets, and that the entries exactly fill
the index region. A compact index in a non-v23 file is
corrupt.

Legacy index (footer magic `ZVXI`): `u32 count`, then
`count` entries of 20 bytes each:

| Field | Size |
|---|---|
| frame_no | u32 |
| offset | u64 (absolute offset of the frame's 12-byte frame header) |
| payload_len | u32 |
| type | u8 (`V` = 0x56 video, `A` = 0x41 audio) |
| keyframe | u8 (1 or 0; audio frames are 0) |
| reserved | u16 (0) |

A player seeks by reading the footer, loading the index, finding
the last video keyframe at or before the wanted frame, and decoding
forward from there. A file without an index trailer (no
`ZVXJ`/`ZVXI` footer, and for v24-v45 no plausible packed
footer) has no index (older files); that is not an error.
Readers must validate the offsets and counts (index_count
<= 10,000,000, every entry must point at a frame inside
the file); anything implausible is corrupt.

### 3.5 Metadata

Metadata (at metadata_offset, or the metadata_len region
before the index in v24; present only when chapters
exist). In v24 the region must parse exactly to its
length and chapter_count must be nonzero:

| Field | Size |
|---|---|
| chapter_count | u32 (<= 10000) |
| per chapter: start_frame | u32 |
| per chapter: title_len | u16 (<= 1024) |
| per chapter: title | title_len bytes, UTF-8, no NUL terminator |

Chapters mark the start frame of a named section (for example the
start of a scene). There is no other metadata in v0.4; title,
creator and encoder name stay out of scope until v1.0.

## 4. Video codec (lossless core)

Pipeline per tile: **predict → residual → entropy-code**.

### 4.1 Prediction (implemented in v0.3, extended in v0.4)

- **Intra prediction:** the MED (median edge detector) predictor
  from JPEG-LS, applied per channel. For a pixel with left neighbour
  `a`, top neighbour `b` and top-left neighbour `c`:
  if `c >= max(a, b)` predict `min(a, b)`; if `c <= min(a, b)`
  predict `max(a, b)`; otherwise predict `a + b - c`. Missing
  neighbours at the tile edges are 0 (prediction never crosses a
  tile boundary). In v0.4 the same predictor runs on planar
  uint16 samples at 8/10/12/16 bits, with an optional 4th (alpha)
  channel predicted like the others. In v0.8 the predictor stays
  MED for 8-bit RGB too: the GAP (gradient-adjusted) predictor
  was tried and rejected in v0.8 — its truncating blend has a
  systematic +/-1 bias on smooth linear gradients, where MED is
  exact (on the synthetic ball clip GAP cost +42% entropy vs
  MED, while on real footage it was only ~1.4% better). A
  per-pixel MED/GAP selection by local activity was also tried
  and did not beat plain MED on synthetic clips. Since v0.26
  (container v13) the gradient branch (c strictly between a
  and b) predicts AVG(a, b) = (a + b + 1) / 2 instead of
  a + b - c, in both entropy modes: exact costing on the
  bench clips measured footage -0.35% and pan/ball exactly
  neutral (the branch rarely fires there), and the mode
  decision / transform gate still cost with MED residuals.
  Since v0.29 (container v15) the gradient branch predicts
  the blend (3*AVG(a, b) + (a + b - c)) / 4 (C truncating
  division): exact costing measured footage a further
  -5,312 bytes vs plain AVG, pan/ball/demo unchanged;
  (AVG+MED)/2 and (AVG+3MED)/4 both measured worse.
  Since v0.30 (container v16) it predicts
  (3*AVG(a, b) + (a + b - c) + 1) / 4 + (NE - b) / 8
  (truncating division; NE is the north-east neighbour):
  real re-encodes measured footage -30,318 bytes vs the
  v15 blend, pan/ball/demo unchanged. Blending the other
  MED branches toward AVG measured catastrophically worse
  (+6.07 MB footage) and is not done.
- **Inter prediction:** block-based motion compensation, 16x16
  blocks, integer search range ±32 pixels (diamond search) plus
  half-pel refinement (bilinear interpolation). The first frame
  and every keyframe (default every 30th frame) are intra-only.
  Because the codec is lossless, the encoder's reference frame
  is exactly what the decoder reconstructs — no drift.
- **Mode decision (encoder only, not part of the bitstream):**
  until v0.14 a block was coded inter when its
  motion-compensated SAD beat the MED SAD. That criterion is
  wrong on noisy content: inter residuals are differences of
  two noisy frames and have higher entropy than intra
  residuals even at lower SAD, because coded size is dominated
  by P(residual = 0). Since v0.15 (8-bit RGB) each block is
  costed as `sum 256*log2(1+8|residual|)` over its residuals,
  in both the RGB and YCoCg domains with the min winning
  (the tile transform is chosen per tile, §4.5, so the block
  decision must not assume a domain), and the cheaper mode
  wins; blocks whose intra cost is already negligible skip
  motion search. Measured: bench footage flips from 58.5%
  intra blocks to 99.9% and the file shrinks 16.4% from this
  change alone. Per-block intra predictor selection
  (MED/W/N/AVG/GRAD/NE) was measured and rejected in v0.15 —
  non-MED predictors almost never yield exact-zero residuals
  and code far larger than their SAD suggests — as were
  larger motion-search ranges (±48/±64 measured worse with
  the diamond search). HDR/alpha (container v3) still use the
  SAD decision.
- **Mode-shift bias (v0.16, 8-bit RGB, intra only):** per
  (MED branch x sign(NE-N) x channel) context — 27 count
  contexts, state reset per tile — the codec counts how often
  the original residual (value minus unshifted MED prediction)
  was -1, 0 or +1. The prediction is shifted by +1 only when
  count(+1) > count(0) and count(+1) >= count(-1), by -1 only
  when count(-1) > count(0) and count(-1) > count(+1), and
  clamped to the channel range (0..255, or -255..255 for
  Co/Cg); the coded residual is value minus the shifted
  prediction. The decoder recomputes the identical state from
  decoded pixels, so nothing is signalled. On noisy content
  count(0) wins and nothing shifts; on deterministic
  gradients the systematic +-1 residual is absorbed. Mean
  bias correction (JPEG-LS style) was measured first and
  rejected: +4.6% on footage, because shifting by the mean
  destroys P(residual = 0), which dominates the entropy.
- **Residual:** the difference between the pixel and its prediction.
  There is no quantization step — the residual is coded directly
  (like FFV1 and JPEG-LS). Since v0.10 an 8-bit RGB tile may
  first pass through the reversible YCoCg-R colour transform
  (§4.5); prediction and residuals then run in that domain,
  with the inter predictor defined as the transform of the RGB
  motion-compensated pixel (half-pel averaging in RGB first).

### 4.2 Entropy coding (implemented in v0.3, extended in v0.4, v0.8, v0.11, v0.12, v0.13, v0.16, v0.26, v0.29, v0.30, v0.31)

- Residuals are zigzag-mapped to unsigned values 0..2*(2^bit_depth
  - 1) (0..510 at 8-bit, 0..131070 at 16-bit) and coded with
  **rANS (range Asymmetric Numeral Systems)**, MSB-first byte
  output, state in [2^23, 2^31), frequencies normalized to
  sum 4096 (12 bits). Each tile carries its own frequency table
  (see §4.4), built from that tile's residuals.
- **Context-adaptive rANS (v0.8, 8-bit RGB only):** each residual
  symbol is coded with one of four per-tile frequency tables,
  selected by the local activity `act = dh + dv` of the
  symbol's seven neighbours (W, N, NW, NE, WW, NN, NNE),
  where `dh = |W-WW| + |N-NW| + |N-NE|` and
  `dv = |W-NW| + |N-NN| + |NE-NNE|`: `act <= 8` -> table 0,
  `<= 32` -> 1, `<= 128` -> 2, else 3. For inter pixels the
  neighbours are motion-compensated samples from the reference
  frame; for intra pixels they are the already-coded neighbours
  in the current tile. All four tables are stored in the tile
  (empty tables as a zero count); the single rANS stream codes
  every symbol with its own table, decoded incrementally so the
  decoder always knows each symbol's context from already
  decoded pixels. Smooth areas (small residuals) and textured
  areas (large residuals) get separate models, which is where
  most of the v0.8 gain comes from on real footage.
- **24 contexts (v0.11, 8-bit RGB only):** the four activity
  tables are split by channel and by intra/inter prediction
  mode, for 24 per-tile tables:
  `ctx = band*6 + inter*3 + ch`, where band is the v0.8
  activity band and ch is the channel index in the tile's
  domain (R/G/B or Y/Co/Cg). Channel and mode are known to
  the decoder before each symbol, so nothing extra is
  signalled. Measured on the exact encoder residuals (table
  overhead included): footage -5.9%, ball -37% and pan -32%
  of coded tile bytes vs the shared 4-table model. Finer
  activity bands (8) and previous-residual-magnitude contexts
  were measured and rejected — their table overhead (4 bytes
  per distinct symbol per context) ate the entropy gain,
  which also makes compressing the tables themselves the
  obvious next step.
- **Compressed frequency tables (v0.12, 8-bit RGB only):**
  each of the 24 tables is stored as a uvarint entry count
  followed by the entries bit-packed MSB-first (byte-aligned
  per context, final byte zero-padded): for each entry in
  increasing symbol order, an order-0 Exp-Golomb code of the
  symbol gap (`sym - prev_sym - 1`, prev starts at -1) and an
  Exp-Golomb code of `freq - 1`. Exp-Golomb order 0 writes
  value v as `floor(log2(v+1))` zero bits followed by `v+1`
  in binary, so v = 0 costs 1 bit — the common case for both
  fields (85% of gaps are 0 on real footage, a third of
  frequencies are 1). An empty context is a single zero count
  byte. On the bench footage the tables shrink from 1.37 MB
  to ~0.33 MB; delta+varint (0.71 MB) and bitmap+varint
  (0.90 MB) were measured on the same tables and rejected.
  Prediction, contexts and the rANS stream are unchanged
  from v0.11.
- **48 contexts (v0.13, 8-bit RGB only):** each v0.11 context
  is split by whether the previous symbol in tile raster
  order (channels interleaved, reset to zero at the tile
  start) was zero: `ctx = (band*6 + inter*3 + ch)*2 +
  (prev_symbol != 0)`. A zigzag symbol is 0 exactly when the
  residual was 0, and the decoder knows the previous symbol,
  so nothing extra is signalled. This is the
  previous-residual context v0.11 rejected at 4-byte table
  prices; re-measured on the exact v0.12 residuals with exact
  Exp-Golomb table costing it is worth -2.7% on the bench
  footage, -14% on ball and -1.2% on pan. Finer
  prev-magnitude classes (3/4), 8 activity bands,
  same-channel prev and direction splits were measured on
  the same residuals and all lost to zero-vs-nonzero on
  footage (extra contexts eat the entropy gain back in table
  bytes).
- **60 contexts (v0.16, 8-bit RGB only):** the context model
  is reshaped around the v0.15 mode decision, which made
  footage ~99.9% intra. Low-activity intra contexts (bands
  0-1, act <= 32) split by which MED branch fired (0:
  NW >= max(W,N), pred = min(W,N); 1: NW <= min(W,N),
  pred = max(W,N); 2: pred = W+N-NW), keeping channel and
  previous-symbol-zero: `ctx = ((band*3 + ch)*2 + prev2)*3 +
  branch` (0..35). High-activity intra keeps the v0.13 model:
  `36 + ((band-2)*3 + ch)*2 + prev2` (36..47). Inter shrinks
  to a 2-band model: `48 + ((act > 32)*3 + ch)*2 + prev2`
  (48..59). Measured on the exact v0.15 residuals with exact
  table costing, combined with the mode-shift bias (§4.1):
  footage -2.6%, ball -41%, pan -54% of file size. Finer
  previous-symbol classes, direction splits, finer bands and
  W/N-residual-zero splits were measured on the same
  residuals and all lost to table overhead.
- **Entropy-mode choice (v0.26, container v13):** each frame
  is exact-costed under two entropy structures and the
  cheaper is written (payload flags bit 2; ties go to the
  old structure). Old: the v12 60/234-context zigzag-symbol
  structure. New: each residual is split into a zero flag
  (1746 binary contexts: the 234-context base split by
  W-residual-zero x N-residual-zero x (W == NW) on
  low/mid-activity intra, unsplit on high-activity intra
  and inter), a magnitude |r| capped at 8 with escape (234
  contexts), a tail |r| - 8 on escape (12 band x channel
  contexts), and a sign coded only for nonzero residuals
  (336 binary contexts). Each symbol type is its own
  interleaved 4-state rANS sub-stream per tile; binary
  flag/sign steps are specialised (no 4096-entry slot table
  per binary context). Exact costing includes every table
  byte and stream overhead actually written (16 bytes/tile
  old, 80 new), so smooth content — where the new tables
  would dominate (+118% pan / +287% ball if forced) — keeps
  the old structure automatically. Measured: footage -3.9%
  from the structure, pan/ball protected by the choice.
  Frequency-table freq fields become order-2 Exp-Golomb
  (order-0 of (freq-1) >> 2, then the low 2 bits) and the
  frequency allocation is min(normalize, freq-opt) per
  context, freq-opt hill-climbing boundary-snap and unit
  swaps on cross-entropy plus table bits (exact candidate
  search for binary contexts): pan -3.3% and ball -13.5%
  in total with the choice keeping them on the old
  structure. Decode of new-mode frames costs ~2.1 rANS
  steps per symbol on footage (flag always, magnitude+sign
  on nonzero, tail on escape).
- **Neighbour-feature contexts (v0.29, container v15):** the
  v13 new-mode context allocation was far from optimal;
  exact costing on the real encoder residuals (baseline
  validated within 0.12% of the real file; projected delta
  matched realized within 3 bytes) reallocates context bits
  from ctx234 features (branch/sign/grad) to decoder-known
  neighbour-residual features. Flag: 1746 -> 402 contexts —
  (channel, prev-nonzero) base split by the residual-zero
  pattern of the W/N/NN/NE/WW/NW neighbours (6 bits) on
  band < 3 intra, unsplit on band 3 / inter (-301,494 bytes
  on footage alone). Sign: 336 -> 270 — (band/channel/
  branch) base x previous-symbol sign class (zero/pos/neg;
  cross-channel sign agreement is the big term; W/N-sign
  splits lose). Magnitude: 234 -> 252 — (band/channel/
  branch/grad) base x previous-magnitude class
  (0 / 1-2 / 3-5 / >=6). Tail unchanged (every split
  measured worse); magnitude cap 8 re-measured optimal
  (per-frame cap choice worth -2 bytes). Old mode,
  transforms, table coding and the per-frame old/new choice
  are unchanged, so smooth content keeps the old structure
  and pan/ball/demo/noise sizes are unchanged; footage
  -1.87% in total with the predictor blend (§4.1).
  Exact derivations (ch = channel 0..2, band = activity
  band 0..3, branch = MED branch 0..2, grad = the
  gradient-size bit of the 234-context index, prev = the
  previous symbol in tile raster order, channels
  interleaved, reset to zero at the tile start; a
  neighbour's residual-zero bit is 1 iff that neighbour's
  coded residual was 0, and 0 for neighbours outside the
  tile; inter pixels update the same state):
  flag = ((ch*2 + (prev != 0)) << 6) | Wzero<<5 |
  Nzero<<4 | NNzero<<3 | NEzero<<2 | WWzero<<1 | NWzero
  on band < 3 intra, else 384 + (ctx234 - 216), where
  ctx234 is the v13 234-context index (216..233 on band-3
  intra and inter); magnitude base = band*18 + ch*6 +
  branch*2 + grad on band < 3 intra, 54 + ch on band-3
  intra, 57 + (act > 32)*3 + ch on inter, and
  magctx = base*4 + prev-magnitude class; sign base =
  (band*3 + ch)*3 + branch on band < 3 intra, 81 + ch on
  band-3 intra, 84 + (act > 32)*3 + ch on inter, and
  signctx = base*3 + prev-sign class (0 zero, 1 positive,
  2 negative); tailctx = band*3 + ch, as in v13.
- **Packed tables + rich contexts (v0.30, container v16):**
  v15 stored each pooled table as a uvarint count plus
  byte-aligned Exp-Golomb gap/freq fields (224 KB of the
  footage file). v16 packs each (transform, set) into one
  bitstream, byte-aligned only at set end. Binary
  (flag/sign) contexts use an escape-min code on
  v = min(f1, 4096-f1): v = 0 (including empty) is 2 bits
  (escape + side bit; side 0 means f1 = 0, side 1 means
  f1 = 4096), otherwise 1 escape bit + EG4(v-1) + side bit
  (side omitted at v = 2048). Magnitude contexts: 1-bit
  empty escape, else 1 + an 8-bit bitmap over symbols 1..8
  (bit i-1 set iff symbol i is present) + EG4(freq-1) for
  each present symbol except the last, whose frequency is
  derived from the 4096 sum. Generic (tail / old-mode)
  contexts: 1-bit empty escape, else 1 + EG count + EG0
  symbol gaps + EGk(freq-1) except the last present
  (derived); k = 3 for tail, k = 4 for old mode. Empty
  contexts cost 2 bits (binary) or 1 bit (magnitude/
  generic). Freq-opt costing prices this format exactly.
  Exact-costed deltas vs the v15 format: footage -97,201
  bytes, pan -3,578, ball -6,431, demo -3,187. (Binary
  probability precision 2048/8192 and order-3 EG alone
  measured worse/smaller; adaptive binary probabilities
  lose to the static tables even at the KT ideal-bits
  bound.) Cheap tables unlock richer contexts: frame flag
  bit 3 selects, in the new entropy mode, a rich set
  exact-costed per frame against the v15 base set (base
  counts derived by summation from the rich histogram).
  Flag rich: base contexts < 384 split by grad x branch
  (6), band-3/inter unsplit — 384*6 + 18 = 2,322 contexts
  (footage -120,065 bytes). Sign rich: base split by
  channel-0 sign class (channel 0 constant 0; channels
  1/2 use channel 0's sign class of the same pixel) x
  current-magnitude class (1 / 2-3 / 4-7 / >= 8) —
  270*12 = 3,240 contexts (footage -44,309). Magnitude
  and tail contexts are unchanged (every split measured
  worse). The per-frame choice protects content where the
  rich set regresses (a synthetic texture clip measured
  +8,844 bytes if forced rich; the choice keeps it on
  base). Pan/ball/demo stay on the old entropy mode and
  gain from the packed tables alone.
- **Per-stream context schemes (v0.31, container v17):**
  v16 exact-costed one rich context set against the base
  set for the whole new entropy mode. v17 generalises
  this: each of the four streams (flag, magnitude, sign,
  tail) independently exact-costs a small scheme set per
  frame (pooled tables + cross-entropy, summed over the
  frame's coded transforms; the base scheme is always
  included, so new mode never costs more than v16's
  base/rich choice on the same residuals). Schemes are
  signalled in one scheme byte after the frame flags,
  present iff frame flag bit 3 is set (new mode with at
  least one non-base scheme; all-base frames omit it and
  cost exactly the v16 base size): bits 0-1 flag, 2-3
  sign, 4-5 magnitude, 6 tail, 7 reserved zero. With
  wmag7 = left-neighbour (W, same channel) residual
  magnitude class (cuts 1/2/3/4/6/8, 0 at the left tile
  edge), wsign3 = W residual sign class, prevmag6 =
  previous-symbol magnitude class (cuts 1/2/3/6/8),
  echsign = channel-0 sign class (0 for channel 0):
  flag {base 402; base<384 by grad x branch + band-3/
  inter by wmag7 = 2,430; base x wmag7 = 2,814};
  sign {base 270; base x echsign x current-magnitude
  class (1 / 2-3 / >=4) = 2,430; base x wsign3 x
  (mag>=8) = 1,620}; magnitude {base 252; magbase x
  prevmag6 = 378; base x wmag7 = 1,764}; tail {base 12;
  base x grad x wmag5 = 120}. All features are
  decoder-known. Chosen by exact costing on real
  residuals (baseline within 0.12%): stacking further
  splits on the v16 rich set loses on footage; the
  texture win lives in W-residual features, including
  the band-3/inter flag split v16 skipped. Measured:
  footage 25,282,556 -> 25,269,274 bytes (-0.05%,
  30.47% of raw, 0.86x FFV1), synthetic texture
  4,176,378 -> 3,481,239 (-16.7%), pan/ball/demo/noise
  unchanged. Trade-off: union histogramming + costing
  11 scheme sets costs encode/decode time (interleaved
  A/B vs v0.30: footage encode +14% 1-thread, decode
  +7%; byte-identical AVX2/SSSE3 speed work merged in
  the same release recovered about half the encode
  regression). Future context ideas plug in as new
  schemes (at most 3 per stream, 2 for tail) without
  another format break.
- **Fourth schemes + table/predictor retune (v0.34,
  container v18):** the scheme byte is now 2 bits per
  stream (flag bits 0-1, sign 2-3, magnitude 4-5, tail
  6-7; tail keeps schemes {0, 1}, values 2-3 reserved
  and rejected). With wmag3/nmag3 = magnitude class
  (cuts 1/3) of the W / N coded residual (0 outside the
  tile) and nnsign3 = sign class of the same-channel
  coded residual two rows up (0 above the tile's second
  row): flag 3 = rich lo as flag 1, band-3/inter base
  split by wmag3 x nmag3 (2,466); sign 3 = base x
  echsign x nnsign3 (2,430); magnitude 3 = base x wmag5
  x nmag3 (3,780). The winning features are ones the
  predictor does not already consume (W/N/NW/NE
  residuals are predictor inputs and decorrelated; NN
  and WW are not). Table Exp-Golomb orders retuned by
  exact measurement: binary (flag/sign) freqs EG9,
  magnitude freqs EG8 (tail EG3, old-mode EG4 already
  optimal), freq-opt costing prices the new orders.
  Gradient-branch predictor gains trunc((W-WW)/8) +
  trunc((NE-NNE)/8). Cross-channel residual prediction
  on Ylift intra pixels only: coded channel-2 residual
  is r2 - round(2*r1/8) with r1 the coded channel-1
  residual (ungated it destroys RGB content; the gate
  is essential). Encoder-only: intra/inter mode lambda
  512 -> 16384. Measured: footage 25,269,274 ->
  25,180,850 bytes (-0.35%, 30.36% of raw, 0.86x FFV1,
  0.54x x264rgb), pan 58,440 -> 57,669 (-1.3%), ball
  41,225 -> 40,906 (-0.8%), demo 20,599 -> 20,457,
  synthetic texture 3,481,173 -> 3,341,243 (-4.0%),
  noise unchanged; no clip regresses. Trade-off:
  footage encode +10% / decode +4% vs v0.33
  (interleaved A/B, default threads), mostly
  exact-costing the fourth scheme per frame.
- **Fifth schemes + table quantization (v0.36,
  container v19):** the scheme byte becomes a 2-byte
  little-endian scheme/quant field (present iff frame
  flag bit 3 is set, new mode only; absent means
  all-base schemes, no quantization): flag scheme bits
  0-2, sign scheme 3-5, magnitude scheme 6-8, tail
  scheme 9-10, flag quant index 11-12, sign quant index
  13, magnitude quant index 14-15. Flag/sign/magnitude
  schemes 5-7 and tail scheme 3 are reserved and
  rejected. With phase = (x+y) & 1 of the pixel and
  nmag5 = magnitude class (cuts 1/2/4/8) of the N coded
  residual: flag 4 = flag 3 split by phase (4,932; the
  zero-residual rate alternates strongly with phase on
  4:2:0-sourced RGB, whose chroma is upsampled from a
  2x2 grid — measured 59.5% vs 31.7% nonzero by phase on
  ParkJoy, winning 30/30 frames), sign 4 = base x
  nnsign3 x wsign3 (2,430), magnitude 4 = base x wmag7
  x nmag3 (5,292), tail 2 = base x grad x nmag5 (120).
  Frequency-table quantization, exact-costed jointly
  with the scheme: every coded flag/sign/magnitude
  frequency is a multiple of 2^quant_shift (flag shifts
  {0,2,3,4}, sign {0,4}, magnitude {0,2,4,5} by quant
  index; tail and old mode unquantized), the table
  bitstream codes the divided frequencies with the
  Exp-Golomb order reduced by the shift (binary
  EG(9-shift), magnitude EG(8-shift)), and rANS
  frequencies are scaled back to the 4096 budget. With
  hundreds of symbols per context the 12-bit probability
  precision costs more table bits than quantization
  loses in cross-entropy. The encoder exact-costs only
  quant indices {0, max} per stream and, in a second
  costing pass, only for schemes that can plausibly win
  with quantization (intermediate shifts measured at
  most a few hundred bytes on texture, never on
  footage; costing every shift roughly doubles
  scheme-costing time). Measured on its own track:
   footage 25,180,850 -> 25,060,896 bytes (-0.48%,
   30.21% of raw), synthetic texture 3,341,243 ->
   3,287,198 (-1.6%), pan/ball/demo a few bytes smaller,
   noise unchanged; footage encode +19-21% / decode
   +2-4% vs v0.35 (interleaved A/B), mostly
   histogramming and exact-costing the fifth scheme per
   frame; recovering it is the obvious next speed pass.
- **Coded mode/MV section, cross-channel retune, tile-edge
  rule (v0.36, container v19):** the v18 mode/MV section
  was raw bitmaps (1 bit/block mode, 1 bit/inter-block
  same-as-predictor, two uvarints per non-same block) —
  a flat 450 B/frame at 720p even when every block is
  intra, and half of pan's file. In v19 the encoder may
  instead write the section as one adaptive binary
  arithmetic stream (LZMA-style range coder, count-based
  probabilities with priors, rescale halving above count
  sum 1024, no stored table), in raster order: mode bit
  with left/top context (4 contexts, strong priors on
  the all-intra/all-inter contexts), same bit with
  left/top state context (9 contexts), MV zigzag
  differences from the median predictor with staged
  binarisation (v==0 / v<4 / v<20 / v<84 / else) and
  adaptive value-bit contexts. Signalled by frame flag
  bit 4 plus a uvarint length prefix, immediately after
  the scheme/quant field when present; written only
  when strictly smaller than the raw form, so no frame
  regresses. Bit 4 without the predicted bit, MV zigzag
  differences > 260, MVs outside [-65, 65] and stream
  overrun are rejected. The Ylift-intra cross-channel
  coefficient is retuned: coded r2 -= round(9*r1/16), or
  round(14*r1/16) for |r1| >= 16 (was round(2*r1/8);
  rounding (k*r1 + sign*8)/16 truncating). A per-frame
  tile-edge neighbour rule (flag bits 5-6; bit 7
  reserved and rejected) chooses how missing neighbours
  (W/N/NW/NE/WW/NN/NNE at a tile edge) are filled:
  0 = all zero (the v18 rule), 1 = all replicate the
  nearest existing neighbour, 2 = far neighbours only
  (WW/NN/NE/NNE), 3 = all but NE/NNE. The encoder picks
  by edge-residual smoothness (zero fraction of the
  replicate-all residuals) with a simulated mode-shift
  cost guardrail, because a plain edge-residual cost
  estimate mispicks (replication usually leaves the MED
  prediction unchanged; the difference is the context
  the edge symbols land in). Interior pixels and the
  SIMD prediction cores are unaffected. Measured on its
  own track: footage 25,180,850 -> 25,123,395 (-0.23%),
  pan 57,669 -> 28,703 (-50.2%), ball 40,906 -> 36,896
  (-9.8%), demo 20,457 -> 18,432 (-9.9%), synthetic
  texture 3,341,243 -> 3,328,595 (-0.38%), noise
  6,935,392 -> 6,930,238 (-0.07%); footage encode +0.8%
  (interleaved A/B). Merged with the fifth schemes +
  quantization above (one container v19): footage
  25,005,920 bytes (30.15% of raw, 0.86x FFV1, 0.53x
  x264rgb), pan 28,697, ball 36,891, demo 18,432,
  texture 3,274,328 (-2.0%), noise 6,930,238; every clip
  at or below either track alone, no clip regresses.
- **Seventh schemes + chroma-lift + mode variant
  (v0.40, container v21):** flag 6 = flag 5 lo rows,
  hi rows split further by (WW residual magnitude > 0)
  (5,688); magnitude 6 = base x wmag7 x nemag5 (NE
  magnitude class 5, cuts 1/2/4/8) (8,820; the same
  histogram derives magnitude 5 by summing nemag5 to
  nemag3); sign 6 = sign 5 split by (N residual
  magnitude >= 2) (9,720); tail 4 = base x grad x
  nemag5 x wmag5 (600, signalled by ext bit 4 with the
  field tail bits = 3). Scheme 7 (flag/sign/magnitude)
  is reserved and rejected. Quant sets: old-mode
  shifts {0,1,2,3} (a shift whose divided budget
  cannot give every present symbol a frequency is not
  a candidate), magnitude {0,3,4,5}, sign
  {0,3,5,7}; flag table EG order is the constant
  EG(8-shift) — measured no-regression on every bench
  clip, so no per-frame EG choice is signalled and ext
  bits 5..7 stay reserved. DOM_YLIFT becomes
  chroma-lift: c2 = (B-G) - floor(5*(R-G)/16), cross
  term round(4*r1/16) / round(9*r1/16) for |r1| >= 16,
  gate histograms the lifted channel 2. RGB mode-shift
  bias contexts split by (NW<W) always and (N<NW) on
  all-intra tiles (sparse = mixed). Gradient-branch
  predictor gains trunc((N-NW)/16) + trunc((W-NW)/32).
  The mode/MV section gains a variant (mode contexts
  split by neighbour mode and tile edge, same-bit
  contexts only renumbered, MV-difference contexts
  split by axis) exact-costed
  against the base coded section and the raw bitmaps,
  ext bit 3. The frame payload drops its u32
  width/height prefix (-8 B/frame). Measured: footage
  24,999,501 -> 24,923,234 bytes (-0.31%, 30.05% of
  raw, 0.85x FFV1), pan 26,499 -> 25,351 (-4.3%), ball
  34,584 -> 33,672 (-2.6%), demo 17,285 -> 16,819
  (-2.7%), synthetic texture 3,258,077 -> 3,229,646
  (-0.87%), noise 6,929,968 -> 6,929,728 (-0.003%);
  no clip regresses. Speed is roughly unchanged within host-load noise (footage enc 8.98 s / dec 3.30 s in this bench vs 7.82 / 3.74 for v0.39 and FFV1 2.16 / 1.87; no interleaved A/B was run for this size release).
- **Eighth schemes + EG choice + predictor retune
  (v0.42, container v22):** flag 7 = flag 6 hi rows
  split further by (NE residual magnitude > 0) (6,768);
  sign 7 = sign 4 split by (N magnitude >= 2) (4,860);
  magnitude 7 = magnitude 1 split by checkerboard phase
  (756); tail 5 = tail 4 split by (NW magnitude > 0)
  (1,200, ext2 bit 5 with field tail bits = 3 and ext
  bit 4 clear). Old-mode quant shifts {0,1,2,3,4,5}
  jointly exact-costed with an EG-order delta
  {-1,0,+1} (old field: quant bits 0..2, EG choice
  bits 3..4, bits 5..7 reserved). New-mode EG-order
  choice via ext2 (flag/mag EG-1, sign EG+1, tail
  EG-1/k/EG+1), exact-costed including the ext2 byte.
  Mode/MV variants 2a (mode context split by NE
  neighbour, halving 4096) and 2b (MV stage contexts by
  previous diff class, value-bit contexts by higher
  bits nonzero) via ext2 bits 6/7, exact-costed with
  ext/ext2 charged. Ext bit 5 signals the RGB
  branch-0/1 predictor term trunc((W-WW)/16); ext bit 6
  reserved, bit 7 = ext2 present. Gradient-branch
  predictor retuned split by domain (transformed:
  (13*avg+3*t+8)/16 + NE/5 + WNW/16 terms, hard clamp
  [min,max]; RGB: NE/4 + NNE/16, clamp +-2; all SIMD
  cores ported). Ylift c2 coefficient 5/16 -> 85/256.
  Encoder-only: mode-decision lambda 20480, intra cost
  x1.025, inter cost x1.20, motion multistart seeds.
  Measured: footage 24,923,234 -> 24,899,977 bytes
  (30.05% -> 30.02% of raw, 0.85x FFV1), pan 25,351 ->
  24,859 (-1.9%), ball 33,672 -> 32,853 (-2.4%), demo
  16,819 -> 16,438 (-2.3%), synthetic texture
  3,229,646 -> 3,203,279 (-0.82%), noise 6,929,728 ->
  6,913,192 (-0.24%); no clip regresses. Interleaved
  A/B vs v0.41 on footage, median of 5 CPU: encode
  +7.8%, decode +8.0%.
- **Raw fallback:** if the coded form is larger than the raw pixels,
  the tile is stored raw instead. A tile therefore never grows
  beyond raw size + 9 bytes. Pure noise hits this fallback. A tile
  with more than 4096 distinct residual symbols cannot be rANS-coded
  at all (each present symbol needs a frequency slot, and the
  total is 4096), so it is stored raw too — 16-bit noise hits
  this path. (In v0.8 the 4096 budget applies per context.)

### 4.3 Why this should beat FFV1

- rANS beats range coding on speed at equal ratio.
- Tiles give real multithreaded decode (FFV1 slices exist but are
  rarely used by encoders).
- Modern inter prediction (FFV1 is intra-only) cuts size a lot on
  normal video with little camera/subject motion.

### 4.4 Tiles and tile payload (implemented in v0.3, extended in v0.4)

- Tile grid: `ceil(width / 512)` x `ceil(height / 512)`. Tiles are
  independent: own predictor state and own rANS table, so they can
  be encoded and decoded in parallel. (16x16 blocks never straddle
  a tile boundary, because 512 is a multiple of 16.)
- Tile payload (v3):
```
u32 tile_w, u32 tile_h, u8 tile_flags, then pixel data
```
- tile_flags bit 0: 1 = raw samples follow, 0 = rANS-coded.
  Raw samples are channel-interleaved (R,G,B, then A when present),
  raster order within the tile: 1 byte per sample at 8-bit,
  2 bytes (little-endian uint16) at 10/12/16-bit.
- Coded form: `u16 table_count`, then that many
  `(u32 symbol, u16 freq)` pairs (symbols sorted ascending,
  frequencies summing to 4096), then the rANS stream: `u32` final
  state (little-endian) followed by the emitted bytes in reverse
  emission order. The decoder decodes exactly
  `tile_w * tile_h * channels` symbols (channels = 3, or 4 with
  alpha); a stream that does not end at the initial state
  (2^23) with every byte consumed is corrupt.
- Tile payload (v4, 8-bit RGB only): the coded form carries
  FOUR tables instead of one — for ctx 0..3, `u16 table_count`
  then that many `(u16 symbol, u16 freq)` pairs (an empty
  context has count 0 and no entries) — followed by ONE
  context-adaptive rANS stream holding all `tw*th*3` symbols
  in raster order (R, G, B per pixel). The frame header and
  motion data are the same as v2.
- Tile payload (v2): the same, except the table entries are
  `(u16 symbol, u16 freq)` and raw samples are packed RGB24 bytes.
- Tile payload (v5, 8-bit RGB only): as v4, plus tile_flags
  bit 1 (0x02): 1 = the tile's residuals are in the YCoCg-R
  domain (§4.5), 0 = RGB. Raw tiles (bit 0) always store
  packed RGB24 regardless.
- Tile payload (v6, 8-bit RGB only): as v5, except the coded
  form carries 24 tables (ctx 0..23, §4.2) instead of four,
  each stored as `u16 table_count` plus `(u16 symbol, u16
  freq)` pairs.
- Tile payload (v7, 8-bit RGB only): as v6, except each of
  the 24 tables is stored compressed (§4.2): uvarint count
  plus Exp-Golomb bit-packed `(gap, freq - 1)` entries.
- Tile payload (v8, 8-bit RGB only): as v7, except the coded
  form carries 48 tables (ctx 0..47, §4.2), each stored
  compressed the same way.
- Tile payload (v9, 8-bit RGB only): identical to v8; only
  the frame-level mode/MV section changed (§3.3).
- Tile payload (v21, 8-bit RGB only): identical tile
  layout to v20; the frame payload starts at the flag
  byte (no u32 width/height), the ext byte may appear
  in any mode (tail quant / sign quant high bit / mode
  variant / tail4; reserved bits rejected) and old-mode
  quant index 3 is used. Full layout: src/codec21.h.
- Tile payload (v20, 8-bit RGB only): the header is 1 flags
  byte (bit 0 raw, bits 1..3 transform, bits 4..7 reserved
  and rejected; dimensions come from the 512 grid, no
  longer stored). Tiles are length-prefixed in the frame
  with an unsigned LEB128 uvarint (was u32). In the new
  entropy mode the flag/magnitude/sign sub-streams carry
  uvarint lengths and the tail sub-stream length is
  derived from the tile body; frame flag bit 7 signals a
  1-byte extension field after the 2-byte scheme/quant
  field (tail quant index + sign quant high bit, reserved
  bits/values rejected), and in old mode flag bit 3
  signals a 1-byte old-quant field (reserved bits/values
  rejected). Full layout: src/codec20.h.
- v0.4 supports RGB 8/10/12/16-bit, with or without alpha; YCbCr
  is still rejected by the encoder.

### 4.5 Colour transform (implemented in v0.10, 8-bit RGB)

- Each tile is coded in RGB or in the reversible **YCoCg-R**
  transform (Malvar & Sullivan), whichever the encoder
  estimates smaller; tile_flags bit 1 records the choice, so
  the decoder never needs the estimator. Forward:
  `Co = R-B; t = B + floor(Co/2); Cg = G-t; Y = t + floor(Cg/2)`.
  Inverse: `t = Y - floor(Cg/2); G = Cg+t; B = t - floor(Co/2);
  R = B+Co`. Ranges: Y 0..255, Co/Cg -255..255, so YCoCg
  residuals span -255..255 (Y) and -510..510 (Co/Cg) — 1021
  zigzag symbols instead of RGB's 511. Forward + inverse is
  exact on every RGB triple (brute-force tested).
- Prediction in a YCoCg tile: MED intra prediction on the
  transformed neighbours (missing neighbours are 0, as in RGB);
  inter prediction is the YCoCg-R transform of the RGB
  motion-compensated pixel — half-pel averaging happens in
  RGB, then the transform is applied. Context activity is
  computed from the transformed neighbours with the same
  thresholds. Motion search stays in the RGB domain; since
  v0.15 the mode decision costs residuals in both domains
  (§4.1).
- Encoder selection (not part of the bitstream): a sampled
  gate estimates each domain's coded size from residuals at
  ~1/8 of the tile's pixels (one histogram per domain) and
  only the winner's full residual pass runs; small tiles
  (<= 8192 pixels) are evaluated exactly in both domains.
  The gate can only affect size, never correctness.

## 5. Audio

- Containers <= v24: uncompressed PCM (16/24-bit)
  interleaved with video.
- Container v25: each audio frame is exact-choice coded
  vs PCM. A coded payload is: u8 header (bit 0 mid/side
  coupling for 2 channels, bits 1..2 Rice partition
  order 0..3, rest zero), uvarint samples per channel,
  then one byte-aligned substream per channel. A
  substream is a header byte (predictor type 0..3 fixed,
  4 LPC, 5 constant; Rice parameter), LPC order/shift
  and int16 coefficients when type 4, per-partition Rice
  parameters when partitioned, then an MSB-first
  bitstream of raw warmup samples and Rice-coded zigzag
  residuals. The encoder exact-costs fixed predictors
  0..3, LPC orders 4/8/12/16/24/32 at three coefficient
  shifts, constant, partition order and mid/side
  coupling per frame.
- Container v26: payload v2 header (bit 7 set, which a
  v1 decoder rejects as reserved): bits 0..1 coupling
  mode (0 independent, 1 mid/side, 2 left/side (L, R-L),
  3 right/side (R, L-R); nonzero needs 2 channels, side
  channel at depth+1), bits 2..3 partition order, bits
  4..5 entropy mode (0 Rice partitions as v1, 1 context
  Rice, requiring partition order 0), bit 6 reserved
  zero. Context Rice stores 4 Rice-parameter nibbles per
  channel (none for constant channels); a residual's
  context is min(bitlen(prev_zz)/2, 3) over the previous
  zigzag residual in the channel (0 before the first).
  The encoder exact-costs coupling mode and entropy mode
  too, and still emits the v1 header when the winner is
  v1-representable. Unary quotients above 2^31 are
  corrupt in both payload versions (decoders before
  0.61.0 capped them at 4096; see the v34 note).
- Container v27: payload v3 header (bits 7 and 6 set,
  which a v2 decoder rejects as reserved): bits 0..1
  coupling mode as v2, bits 2..3 partition order (must
  be 0), bits 4..5 entropy mode (must be 2, adaptive
  arithmetic). Per channel: type byte (k field zero),
  LPC header as before, uvarint arithmetic-stream
  length, warmup samples bit-packed and zero-padded to
  a byte boundary (constant channels: the single
  sample, length 0), then a Witten-Neal-Cleary binary
  arithmetic stream with 12-bit adaptive probabilities
  (rate 1/32, no transmitted tables) coding each
  residual as zero flag / sign / magnitude class
  (unary bitlen(|r|)-1) / magnitude lower bits, every
  binary symbol contexted on the previous residual's
  magnitude class min(bitlen(prev_zz), 7) plus
  symbol-specific features (previous zero/sign, class
  position, lower-bit distance from the MSB and the
  bit above); 272 contexts. The encoder actually
  encodes the adaptive form for the best predictor
  candidates of each coupling and emits it only when
  strictly smaller than the best v1/v2 payload.
- Container v28: payload v4, identical framing to v3
  except entropy mode 3 (which a v3 decoder rejects,
  requiring mode 2 when bit 6 is set). The contexts are
  refined with the recent residual history (normative
  layout in src/audio.h): zero flag on the previous
  residual magnitude class and the zero/nonzero pattern
  of the previous four residuals, sign on that class
  and the sign classes of the previous three residuals,
  magnitude class as v3 at a new offset, lower bits
  additionally on bit-position class; 784 contexts.
  The adaptation rate depends on how many symbols the
  context has coded (shift 1, 2, 3, 4, 5 for counts 0,
  1-2, 3-6, 7-14, 15-62, then 6). The encoder actually
  encodes both adaptive modes (mode 3 also trials extra
  predictor candidates from coarser partition orders)
  and emits the smallest finished payload, so a v28
  frame never regresses against payload v3 either.
- Container v29: payload v5 header (bits 7 and 6 set,
  partition-order field 1, entropy field 3; a v4
  decoder rejects it, requiring partition field 0 when
  bit 6 is set). Framing as v4, with entropy mode 4
  contexts (normative layout in src/audio.h): the
  mode-3 decomposition with previous-residual class
  pc = min(bitlen(|prev|), 7), lower-bit position class
  min(j, 4), and parent-context probability mixing
  p_used = (4*p_ctx + p_parent)/5 over a coarser parent
  bank (1122 contexts total); slower count-based
  adaptation (shift 1, 2, 3, 4, 5 for counts 0, 1-2,
  3-8, 9-24, 25-94, then 6; lower-bit contexts one
  shift slower; minimum probability step 1) and flag
  probabilities initialised by pc. LPC prediction
  rounds to nearest (mode 4 only). Predictor type 6 is
  long LPC (order 1..64, shift byte 8..15, int16
  coefficients), mode 4 only; the encoder trials extra
  Hann/rectangular/Welch LPC analyses (orders 16..64)
  gated by a subsampled residual proxy. The encoder
  runs the payload-v4 trials first, then mode 4, and
  emits the smallest finished payload, so a v29 frame
  never regresses against payload v4 either.

- Container v31: payload v6 header (bits 7 and 6 set,
  partition-order field 2, entropy field 3; a v5 decoder
  rejects it, requiring partition field 0 or 1 when bit 6
  is set). Framing as v5, with entropy mode 5 contexts
  (normative layout in src/audio.h): the mode-4
  decomposition, predictors, rounded/long LPC and rate
  schedule, refined with pc2 = min(bitlen(|prev2|), 7),
  the magnitude class of the residual before the previous
  one -- zero flag split by pc2 >= 3, sign split by
  pc2 >= 2, magnitude class split by the pc2-vs-pc trend
  (pc2 > pc / = / <), lower bits as mode 4 -- and
  parent-context mixing with a count-dependent weight,
  p_used = (k*p_ctx + p_parent)/(k+1), k = 2/4/12 for
  context counts < 4 / < 16 / else (1650 contexts total,
  parents [1536, 1650)). The encoder runs the payload-v5
  trials first, then mode 5 (encode level 5), and emits
  the smallest finished payload, so a v31 frame never
  regresses against payload v5 either; encode levels
  0-4 are byte-identical to v0.55.

- Container v33: payload v7 header (bits 7 and 6 set,
  partition-order field 3, entropy field 3; a v6 decoder
  rejects it, requiring partition field 0, 1 or 2 when
  bit 6 is set). Entropy mode 6 is segmented Rice: the
  channel substream is a u8 with predictor-type field 7
  and a segment-size code in bits 3..7 (segment length
  1024 << code samples, code 0..5; code 6 is the
  wasted-bits form: a second u8 with waste-1 in bits
  0..4 and the segment-size code in bits 5..7, segments
  coding x >> waste at depth - waste, waste < depth),
  one predictor header
  per segment (u8 predictor type 0..4 or 6 -- type 5
  constant is not used in segments -- with the Rice
  partition order p in bits 3..4 and bits 5..7 zero,
  the LPC header as in payload v1/v5 for types 4/6, then
  the Rice parameter byte at p = 0 or the partition k
  nibbles), then one continuous MSB-first bitstream:
  warmup samples (the first segment's predictor order,
  raw bits at the channel depth, side channel depth+1),
  then each segment's Rice-coded zigzag residuals
  (partition boundaries split the segment's residual
  count as in payload v1), zero-padded to a byte
  boundary. Prediction history runs across segment
  boundaries. The encoder trials 4096- and 8192-sample
  segments (doubled while a frame would exceed 64
  segments, each also on wasted-bits-shifted samples
  when the channel has waste >= 1) with each segment's
  predictor and Rice
  parameters chosen by the exact Rice costing of that
  segment, runs the payload-v6 trials first (encode
  level 6), and emits the smallest finished payload, so
  a v33 frame never regresses against payload v6
  either; encode levels 0-5 are byte-identical to
  v0.58.

- Container v34: payload v8 header (bits 7 and 6 set,
  partition-order field 0, entropy field 1; a v7
  decoder rejects it, requiring entropy field 2 or 3
  when bit 6 is set at partition-order field 0).
  Entropy mode 7 is wasted-bits adaptive: each channel
  substream is a u8 waste (0 <= waste < depth; the
  encoder caps it at depth - 2) followed by a mode 5
  adaptive substream (payload v6 framing and contexts)
  coding x >> waste at depth - waste; waste 0 is a
  plain mode 5 substream, so mixed-waste stereo works.
  The encoder trials mode 7 at encode level 7 only
  when some channel of the coupling has waste >= 1
  (every sample a multiple of 2^waste), reusing the
  mode 5 candidate pool from the unshifted costing,
  runs the payload-v7 trials first, and emits the
  smallest finished payload, so a v34 frame never
  regresses against payload v7 either; encode levels
  0-6 are byte-identical to v0.60. Decoder note:
  Rice unary quotients in every mode are accepted up
  to 2^31 (the shared unary reader); earlier decoders
  capped them at 4096 and rejected some valid v33
  segmented-Rice payloads with a transient at a
  segment boundary (segment costing does not see the
  first `order` residuals of later segments).

- Container v35: payload v9 header (bits 7 and 6 set,
  partition-order field 0, entropy field 0; a v8
  decoder rejects it, requiring entropy field 1, 2 or
  3 when bit 6 is set at partition-order field 0).
  Entropy mode 8 is wasted-bits adaptive with mode 4
  contexts: each channel substream is a u8 waste
  (0 <= waste < depth; the encoder caps it at
  depth - 2) followed by a mode 4 adaptive substream
  (payload v4 framing and contexts) coding x >> waste
  at depth - waste; waste 0 is a plain mode 4
  substream, so mixed-waste stereo works. The encoder
  trials mode 8 at encode level 8 only when some
  channel of the coupling has waste >= 1 (every
  sample a multiple of 2^waste), reusing the mode
  4/5/7 candidate pool, runs the payload-v8 trials
  first, and emits the smallest finished payload, so
  a v35 frame never regresses against payload v8
  either; encode levels 0-7 are byte-identical to
  v0.62.

- Container v36: payload v10 header (bits 7 and 6 set,
  partition-order field 1, entropy field 1 for entropy
  mode 9 or 0 for entropy mode 10; a v9 decoder rejects
  both, requiring entropy field 3 at partition-order
  field 1). Modes 9/10 are an encoder-pool variant of
  modes 7/8 with identical substream format: each
  channel substream is a u8 waste (0 <= waste < depth;
  the encoder caps it at depth - 2) followed by a
  mode 5 (mode 9) or mode 4 (mode 10) adaptive
  substream coding x >> waste at depth - waste; waste
  0 is a plain mode 5/mode 4 substream, so mixed-waste
  stereo works. Only the encoder candidate pool
  differs: for a channel with waste >= 1 and shifted
  depth (depth - waste) <= 8, the two standard
  candidates (best context-Rice and best partitioned-
  Rice) are costed on the shifted stream; extra
  candidates stay the unshifted cached set and
  non-qualifying channels keep the unshifted pool. The
  encoder trials mode 9 then mode 10 at encode level
  9, gated per coupling on some channel qualifying,
  runs the payload-v9 trials first, and emits the
  smallest finished payload, so a v36 frame never
  regresses against payload v9 either; encode levels
  0-8 are byte-identical to v0.65.

- Container v37: payload v11 header (bits 7 and 6 set,
  partition-order field 2, entropy field 2; a v10
  decoder rejects it, requiring entropy field 3 at
  partition-order field 2). Entropy mode 11 is
  segmented-adaptive: each channel substream is a u8
  (predictor-type field 7, segment-size code in bits
  3..5 -- segment length 1024 << code samples -- bit 6
  set for mode 5 contexts, which the encoder does not
  emit, bit 7 set for the wasted-bits form, where a
  waste byte follows (1 <= waste < depth; the decoder
  rejects waste 0 with bit 7 set) and segments
  code x >> waste at depth - waste), one predictor
  header per segment (u8 predictor type 0..4 or 6,
  bits 3..7 zero, the LPC header as in the adaptive
  substream for types 4/6, no Rice parameters), then a
  uvarint arithmetic-stream length, the first
  segment's warmup samples bit-packed as in the
  adaptive modes and zero-padded to a byte boundary,
  and one continuous adaptive arithmetic stream
  coding every segment's residuals -- mode 4 contexts
  when bit 6 is clear, mode 5 contexts when bit 6 is
  set (format-defined; the encoder emits mode 4). Prediction history
  and context state run across segment boundaries;
  only the first segment has warmup. The encoder
  trials 4096- and 8192-sample segments (the mode 6
  segment candidates, each segment's predictor chosen
  by exact Rice costing and shared with the mode 6
  trial), each also wasted-bits-shifted when the
  channel has waste >= 1, at encode level 10, runs
  the payload-v10 trials first, and emits the smallest
  finished payload, so a v37 frame never regresses
  against payload v10 either; encode levels 0-9 are
  byte-identical to v0.67.

- Container v38: payload v12 header (bits 7 and 6 set,
  partition-order field 3, entropy field 2; a v11
  decoder rejects it, requiring entropy field 3 at
  partition-order field 3). Entropy mode 12 is
  pitch-adaptive: each channel substream is a u8 waste
  (0 <= waste < depth), then per 4096-sample segment a
  uvarint pitch lag (0 = no pitch in this segment, else
  1..4096) plus an i8 gain q (-31..31, nonzero) when
  lag > 0, then a mode 4 adaptive substream (predictor
  type 0..4/6, not 5) coding the pitch-filtered
  residuals f[i] = e[i] - floor(q * f[i-lag] / 32) on
  x >> waste at depth - waste, where e is the base
  predictor residual, i indexes residuals (the segment
  of residual i is (order + i) / 4096) and f history
  runs across segments with f[<0] = 0. The encoder
  trials the best standard candidate and the first
  extra candidate from the mode 4 pool (shifted-stream
  standard candidates at shifted depth <= 8, as in
  mode 10), with lags searched once per channel stream
  by normalised autocorrelation of the first
  candidate's clipped residuals (lags 20..1024) and
  gains refit per candidate and segment, only for
  frames of 2048..262144 samples, at encode level 11,
  runs the payload-v11 trials first, and emits the
  smallest finished payload, so a v38 frame never
  regresses against payload v11 either; encode levels
  0-10 are byte-identical to v0.69.

- Container v39: payload v13 header (bits 7 and 6 set,
  partition-order field 3, entropy field 1; a v12
  decoder rejects it, requiring entropy field 2 or 3
  at partition-order field 3). Entropy mode 13 is
  3-tap pitch-adaptive: as mode 12, but the
  per-4096-sample segment header is a uvarint v
  (0 = no pitch in this segment; else lag = v >> 1,
  1..4096, and v & 1 selects the form). The 1-tap form
  (v even) is one i8 gain q as mode 12. The 3-tap form
  (v odd, lag >= 2) is three i8 gains q0 q1 q2 with
  |q0|+|q1|+|q2| <= 31, not all zero, coding
  f[i] = e[i] - floor((q0*f[i-lag+1] + q1*f[i-lag] +
  q2*f[i-lag-1]) / 32) for i > lag and f[i] = e[i]
  before that, in the same mode 4 adaptive substream
  on x >> waste at depth - waste. The encoder fits
  the three gains per segment by least squares on the
  unfiltered residuals (rounded to /32, sum capped at
  31) and keeps the 3-tap form only when its residual
  proxy beats the unfiltered segment by its header
  and the best 1-tap segment by the two extra gain
  bytes; lags, candidate pool and the
  2048..262144-sample frame gate are as mode 12, at
  encode level 12, runs the payload-v12 trials first,
  and emits the smallest finished payload, so a v39
  frame never regresses against payload v12 either;
  encode levels 0-11 are byte-identical to v0.70.
  Pitch lag searches are cached per channel stream
  and candidate across couplings and the mode 12/13
  trials (encoder-side only, output unchanged at
  levels 0-11).

- Container v40: payload v14 header (bits 7 and 6 set,
  partition-order field 2, entropy field 0 for mode 14
  or 1 for mode 15; a v13 decoder rejects each,
  requiring entropy field 2 or 3 at partition-order
  field 2). Entropy mode 14 is segmented
  pitch-adaptive: each channel substream starts with
  the waste byte (0 <= waste < depth; segments code
  x >> waste at depth - waste), then one predictor
  header per 4096-sample segment (u8 predictor type
  0..4 or 6, bits 3..7 zero, the LPC header as in the
  adaptive substream for types 4/6), then one mode 13
  pitch header per segment (uvarint v and gain bytes
  as mode 13; lag 1..4096), then a mode 4 adaptive
  substream in the usual form -- segment 0's predictor
  header repeated (same type byte and LPC header),
  uvarint arithmetic-stream length, segment 0's
  warmup samples (its predictor order, bit-packed at
  the shifted depth and zero-padded to a byte
  boundary), and one continuous mode 4 arithmetic
  stream coding the pitch-filtered residuals of every
  segment (later segments warm up from the previous
  segment's last samples; pitch history is the
  filtered residual stream, as mode 13). There is no
  mode 11 type-7 segment header. The decoder rejects
  waste >= depth, segment predictor type 5 or 7, a
  repeated header that does not match segment 0, and
  pitch headers violating the mode 13 gain/lag rules. Entropy mode 15 is weighted
  coupling (stereo only, coupling bits 0): after the
  header and nsamples, a form/gain byte (bit 7 = form,
  bits 0..6 = a + 64, a in -64..63) and an inner
  entropy-mode byte (4, 5, 8, 11, 12, 13, 14 or 16; other
  values are corrupt), then two channel substreams in
  the inner mode's format coding (base, side) at the
  channel depth and depth+1, where form 0 is base = R,
  side = L - floor(a*R/32) and form 1 is base = L,
  side = R - floor(a*L/32); reconstruction is exact.
  The encoder trials mode 14 (mode 11 candidate
  variants with per-segment pitch) and both weighted
  forms (a chosen by a first-difference residual proxy
  over -64..63, inner modes 4/11/13, skipped when both
  channels have wasted low bits; a form is also
  skipped when any side sample falls outside the
  depth+1 range, which |a| > 32 plus an
  opposite-extreme outlier can cause) at encode
  level 13,
  runs the payload-v13 trials first, and emits the
  smallest finished payload, so a v40 frame never
  regresses against payload v13 either; encode levels
  0-12 are byte-identical to v0.72.

- Container v41: payload v15 header (bits 7 and 6 set,
  partition-order field 3, entropy field 0 for mode 16;
  a v14 decoder rejects it, requiring entropy field 1,
  2 or 3 at partition-order field 3). Entropy mode 16
  is pitch-adaptive with segment/lag variants: each
  channel substream starts with the waste byte
  (0 <= waste < depth), then a variant byte (0 or 1;
  other values are corrupt), then one mode 13 pitch
  header per segment (uvarint v and gain bytes as
  mode 13), then the mode 4 adaptive substream coding
  the pitch-filtered residuals. Variant 0 uses
  2048-sample segments with lag 1..1024; variant 1
  uses 4096-sample segments with lag 1..2048. The
  variant is chosen per channel substream. Weighted
  coupling (mode 15) inner modes in v41 may also be
  12 or 16. The encoder trials both variants over the
  full predictor candidate pool and the extra weighted
  inner modes 5, 8, 12, 14 and 16 at encode level 14,
  runs the payload-v14 trials first, and emits the
  smallest finished payload, so a v41 frame never
  regresses against payload v14 either; encode levels
  0-13 are byte-identical to v0.74.

- Container v42: payload v16 header (bits 7 and 6 set,
  partition-order field 1, entropy field 2 for mode 17;
  a v15 decoder rejects it, requiring entropy field
  0, 1 or 3 at partition-order field 1 -- this was the
  last free field combination). Entropy mode 17 is
  fine-gain weighted coupling: a form byte (0 or 1;
  other values are corrupt), an i16 little-endian gain
  a in [-256,255] (other values are corrupt), an
  entropy-mode byte (4, 5, 8, 11, 12, 13, 14 or 16;
  other values are corrupt), then two channel
  substreams in the inner mode's format coding
  (base, side) at the channel depth and depth+1, where
  form 0 is base = R, side = L - floor(a*R/128) and
  form 1 is base = L, side = R - floor(a*L/128);
  reconstruction is exact. The encoder trials both
  fine-gain forms (a chosen by the same first-difference
  residual proxy as mode 15, skipped when both channels
  have wasted low bits, and a form is skipped when any
  side sample falls outside the depth+1 range) at
  encode level 15, runs the payload-v15 trials first,
  and emits the smallest finished payload, so a v42
  frame never regresses against payload v15 either;
  encode levels 0-14 are byte-identical to v0.77.

- Container v43: payload v17 header (bits 7 and 6 set,
  partition-order field 2, entropy field 1 -- the mode
  15 combination -- with coupling bits 1 or 2 selecting
  entropy mode 18 form 0 or 1; coupling bits 0 remain
  mode 15 and coupling bits 3 are reserved/corrupt; a
  v16 decoder rejects mode 15 with nonzero coupling
  bits, so the escape is unambiguous; the mode 17
  combination with nonzero coupling bits stays
  rejected/reserved in v43 -- container v44 uses it
  for mode 19, below). Entropy mode 18 is FIR weighted
  coupling (stereo only): three i16 little-endian
  gains a, b, c, each in [-512,511] (other values are
  corrupt), an entropy-mode byte (4, 5, 8, 11, 12, 13,
  14 or 16; other values are corrupt), then two
  channel substreams in the inner mode's format coding
  (base, side) at the channel depth and depth+1, where
  form 0 is base = R, side = L - floor((c*R[i+1] +
  a*R[i] + b*R[i-1])/128) and form 1 is base = L,
  side = R - floor((c*L[i+1] + a*L[i] + b*L[i-1])/128),
  with base[-1] = base[n] = 0 (the c tap is noncausal;
  the decoder has the whole base channel);
  reconstruction is exact and the decoder validates
  the gain ranges, inner mode and reconstructed
  channel range as for modes 15/17. The encoder
  searches (a, b, c) per form by the first-difference
  residual proxy (a within 16 of the mode 17 gain,
  b in -96..96, c in -64..64), exact-trials two
  refinement local optima per form whose proxy gain
  is at least 1024 units (skipped when both channels
  have wasted low bits, as modes 15/17, and a form is
  skipped when any side sample falls outside the
  depth+1 range) at encode level 16, runs the
  payload-v16 trials first, and emits the smallest
  finished payload, so a v43 frame never regresses
  against payload v16 either; encode levels 0-15 are
  byte-identical to v0.83.

- Container v44: payload v18 header (bits 7 and 6 set,
  partition-order field 1, entropy field 2 -- the mode
  17 combination -- with coupling bits 1 or 2 selecting
  entropy mode 19 form 0 or 1; coupling bits 0 remain
  mode 17 and coupling bits 3 are reserved/corrupt; a
  v17 decoder rejects mode 17 with nonzero coupling
  bits, so the escape is unambiguous; this was the
  last reserved escape of this kind). Entropy mode 19
  is segmented FIR weighted coupling (stereo only):
  three i16 little-endian gains a, b, c, each in
  [-512,511] (other values are corrupt), per
  4096-sample segment (nseg = ceil(nsamples/4096),
  derived from nsamples; a payload too short for the
  6*nseg+1 gain/inner-mode header is corrupt), an
  entropy-mode byte (4, 5, 8, 11, 12, 13, 14 or 16;
  other values are corrupt), then two channel
  substreams in the inner mode's format coding
  (base, side) at the channel depth and depth+1,
  where form 0 is base = R, side = L - floor((c*R[i+1]
  + a*R[i] + b*R[i-1])/128) with the segment's taps
  and form 1 is base = L, side = R - floor((c*L[i+1]
  + a*L[i] + b*L[i-1])/128), with base[-1] = base[n]
  = 0 and segment-boundary taps reading the true
  neighbours; reconstruction is exact and the decoder
  validates the gain ranges, inner mode and
  reconstructed channel range as for modes 15/17/18.
  The encoder seeds two candidates per form at the
  two mode 18 local optima, coordinate-refines each
  segment's taps on the first-difference side proxy
  clamped to +/-8 of the seed (unconstrained
  per-segment taps overfit the proxy and lost every
  suite frame measured), exact-trials candidates
  whose full-frame proxy gain against the mode 17
  gain is at least 2048 units (skipped when both
  channels have wasted low bits, as modes 15/17/18,
  a form is skipped when any side sample falls
  outside the depth+1 range, and trialled only for
  4096 < nsamples <= 32768) at encode level 17, runs
  the payload-v17 trials first, and emits the
  smallest finished payload, so a v44 frame never
  regresses against payload v17 either; encode
  levels 0-16 are byte-identical to v0.85.

- Container v45: payload v19, entropy mode 20, the
  extended-header form. Byte 0 = 0x40 | coupling
  (bit 7 clear, bit 6 set, bits 2-5 reserved zero;
  every earlier decoder rejects byte 0 because bit 7
  is clear with reserved bits 3-6 set), byte 1 = 20
  (the mode byte; any other value is corrupt), byte 2
  = sub-mode, then uvarint nsamples and the
  sub-mode's gains/inner byte/substreams exactly as
  in the sub-mode's own payload. Sub-modes: plain 4,
  5, 8, 11, 12, 13, 14, 16 (byte 0 coupling bits are
  the plain coupling 0-3); weighted 15, 17 (coupling
  bits must be 0, 2 channels); FIR weighted 18, 19
  (coupling bits 1/2 = form 0/1, as modes 18/19; 3
  reserved/corrupt). Other sub-mode values are
  corrupt. The weighted inner byte keeps its allowed
  set {4, 5, 8, 11, 12, 13, 14, 16}. The payload is
  byte-for-byte the sub-mode's payload except that
  every adaptive context bank uses
  pc = min(bitlen(|prev residual|), 11) instead of 7
  (pc2 likewise), separating the large-residual
  regime the pc cap of 7 merged. Context mode 6 is
  the mode-5 layout widened (2434 contexts: flag
  [0,384), sign [384,1032), class [1032,1464), lower
  [1464,2304), parents [2304,2434) in flag/sign/class/
  lower order 12/36/12/70); context mode 7 is the
  mode-4 layout widened (1630 contexts: flag [0,192),
  sign [192,516), class [516,660), lower [660,1500),
  parents [1500,1630)). Sub/inner mode 5 uses context
  mode 6; sub/inner modes 4, 8, 11 (bit 6 clear), 12, 13, 14, 16
  use context mode 7; segmented-adaptive sub/inner
  mode 11 with its header bit 6 set uses context mode
  6, clear context mode 7. Context formulas, parent
  mixing, rate schedules and initial probabilities
  are the mode-5/4 ones, with flag initial
  probabilities extended by pc: 3000, 2200, 1400,
  900, 600, 450, 350, 300, 250, 220, 200, 180 for
  pc 0-11 (normative layout in src/audio.h). The
  encoder runs the level-17 trials first, then a
  second pass trialling sub-modes 4, 5, 11, 13, 14,
  16 plain and weighted 15, 17, 18, 19 with inner
  modes 4, 11, 13, 5, 14, 16 (sub-modes 8/12 are
  defined in the format and decoder but not
  trialled: wasted-shifted residuals rarely reach
  pc > 7, and sub-modes 13/16 cover 12), exact-chosen
  against the level-17 result at encode level 18
  with the two extra header bytes charged, so a v45
  frame never regresses against payload v18 either;
  encode levels 0-17 are byte-identical to v0.87.

## 6. Tools

- `libzvx` — C11 library: encoder + decoder, no dependencies.
- `zvxenc` — CLI: raw video (+ optional PCM audio) → `.zvx`;
  `--depth <8|10|12|16>`, `--alpha`, `--chapter <frame>:<title>`,
  `--keyint <n>`, `--no-inter`.
- `zvxdec` — CLI: `.zvx` → raw video / PCM audio; `--seek <N>`
  decodes only frame N (via the seek index).
- `zvxinfo` — CLI: print header, streams, frame table, chapters
  and index summary.

## 7. Testing

- Round-trip test: encode → decode → byte-compare against source.
  Any single differing pixel is a failure.
- Reference test clips: synthetic (gradients, noise, text, flat
  colors) + real footage, SD through 4K.
- Benchmarks vs FFV1 and H.264 lossless: file size + encode/decode time.
  Measured by `bench/run_bench.py` on deterministic synthetic clips
  (see BENCHMARKS.md); a smoke version runs in `ctest` when ffmpeg
  is available.

## 8. Roadmap

1. **v0.1** — This spec + repo skeleton + build system (CMake). Done.
2. **v0.2** — Prototype: intra-only encoder/decoder, PCM audio,
   round-trip tests passing. Done (libzvx 0.2.0).
3. **v0.3** — Inter prediction + rANS + tiles (multithreaded decode).
   Done (libzvx 0.3.0).
4. **v0.4** — Index/seeking, chapters, HDR + alpha.
   Done (libzvx 0.4.0).
5. **v0.5** — Benchmarks vs FFV1, demo clip, release polish, MIT
   license file. Done (libzvx 0.5.0).
6. **v0.6** — Multithreaded encode (motion search + tile coding in
   parallel, `ZVX_THREADS` 1..64, default 16; bitstream unchanged,
   byte-identical output at any thread count). Done (libzvx 0.6.0).
7. **v0.7** — Honest benchmarks: real camera footage (ParkJoy,
   first 30 frames 1280x720) + lossless x264rgb column in
   BENCHMARKS.md. No codec change. Result: on real footage ZVX
   is 1.74x FFV1 (61.4% vs 35.2% of raw) — predictor/entropy
   stage is the next work. Done (libzvx 0.7.0).
8. **v0.8** — Context-adaptive rANS (four per-tile frequency
   tables by local activity, §4.2) for 8-bit RGB, container v4;
   MED predictor kept (GAP tried and rejected, §4.1). HDR and
   alpha stay on container v3. Results in BENCHMARKS.md.
   Done (libzvx 0.8.0).
9. **v0.9** — Faster encode/decode, no codec change: exact
   fast division (precomputed reciprocals) in the rANS
   encoder, RGB-triple loads + early abort in motion search,
   per-block motion-compensated plane, inlined rANS decode
   step. Bitstream byte-identical to v0.8 on every clip.
   Footage encode 10.02 s -> 7.27 s, decode 3.55 s -> 3.06 s;
   pan encode 10.05 s -> 3.46 s. Done (libzvx 0.9.0).
10. **v0.10** — Per-tile reversible YCoCg-R colour-transform
    selection for 8-bit RGB, container v5 (§4.5). Footage
    57.74% -> 47.44% of raw (-17.9%); now beats lossless
    x264rgb on real footage (0.84x), FFV1 gap 1.64x -> 1.35x.
    Done (libzvx 0.10.0).
11. **v0.11** — 24-context rANS (activity x channel x
    intra/inter, §4.2) for 8-bit RGB, container v6. Footage
    47.44% -> 44.63% of raw (-5.9%), ball -29%, pan -13%;
    FFV1 gap 1.35x -> 1.27x. Done (libzvx 0.11.0).
12. **v0.12** — Compressed frequency tables (Exp-Golomb
    bit-packed `(gap, freq - 1)` entries, §4.2) for 8-bit
    RGB, container v7. Footage 44.63% -> 43.37% of raw
    (-2.8%), ball -11%, pan -3.0%, noise unchanged; FFV1 gap
    1.27x -> 1.23x. Done (libzvx 0.12.0).
13. **v0.13** — 48-context rANS (each v0.11 context split by
    previous-symbol-zero-or-not, §4.2) for 8-bit RGB,
    container v8. Footage 43.37% -> 42.18% of raw (-2.7%),
    ball -14%, pan -1.2%, noise unchanged; FFV1 gap
    1.23x -> 1.20x. Done (libzvx 0.13.0).
14. **v0.14** — Faster encode/decode, bitstream unchanged
    (byte-identical output to v0.13). Footage encode
    8.50 s -> 5.71 s (-33%), decode 4.70 s -> 2.70 s (-43%);
    sizes unchanged. Done (libzvx 0.14.0).
15. **v0.15** — Entropy-based intra/inter mode decision
    (both colour domains, §4.1) + bit-packed mode/MV section
    for 8-bit RGB, container v9 (§3.3). Footage 42.18% ->
    35.13% of raw (-16.7%; FFV1 35.23%, gap closed), pan
    -63%, ball -33%, noise ~unchanged; encode somewhat slower
    (per-block entropy costing). Done (libzvx 0.15.0).
16. **v0.16** — MED-branch contexts (60 tables) + causal
    mode-shift bias for 8-bit RGB, container v10 (§4.1/§4.2).
    Footage 35.13% -> 34.24% of raw (-2.6%; 0.97x FFV1),
    pan -54%, ball -41%, noise unchanged; speed somewhat
    slower (per-symbol mode-shift state). Done (libzvx
    0.16.0).
17. **v0.17** — Faster encode/decode, bitstream unchanged
    (byte-identical output to v0.16). SSE2 SAD (PSADBW, exact
    half-pel averaging), interior neighbour fast paths with
    fused prediction/context computation, split-domain
    entropy costing with early abort, packed symbol stream
    and rANS tables, flat mode-shift state. Footage encode
    7.09 s -> 4.95 s, decode 4.40 s -> 3.50 s; sizes
    unchanged. Done (libzvx 0.17.0).
18. **v0.18** — Frame-pooled frequency tables (one set per
    colour transform present in the frame; tiles carry no
    tables) + per-frame 60/234-context scheme choice by exact
    costing + four per-tile colour transforms (RGB / YCoCg-R
    / Gdiff / Rdiff, sampled gate) for 8-bit RGB, container
    v11 (frame format in src/codec11.h). Footage 34.24% ->
    32.98% of raw (-3.7%; 0.94x FFV1), pan -15%, ball/noise
    ~unchanged. Done (libzvx 0.18.0).
19. **v0.19** — Interleaved 4-state rANS per tile (symbol i
    on lane i mod 4, shared renorm byte stream, 16-byte
    lane-state header), container v12 (frame format in
    src/codec12.h); contexts/tables/prediction unchanged
    from v0.18. Footage decode 3.33 s -> 3.05 s (-8%),
    encode ~unchanged, size +~10.5 bytes/tile (32.98% of
    raw, 0.94x FFV1). Done (libzvx 0.19.0).
20. **v0.20** — Faster encode/decode, bitstream unchanged
    (byte-identical output to v0.19, container stays v12).
    Per-thread grow-only scratch arena for the large
    per-frame buffers (nested/large frames fall back to
    plain allocation; large-frame decode keeps per-tile
    allocation), present-symbol table passes, both scheme
    frequency sets kept from costing, in-place rANS renorm
    emit. Interleaved A/B vs v0.19: footage 1-thread enc
    -10% dec -4%, ball enc -29%, pan enc -10%, noise enc
    -18%; sizes unchanged (32.98% of raw, 0.94x FFV1).
    Done (libzvx 0.20.0).
21. **v0.21** — Faster encode, bitstream unchanged
    (byte-identical output to v0.20, container stays v12).
    Profiling showed serial pooling/scheme-costing was not
    the bottleneck (~1% of footage encode); the separate
    tile histogram pass was (21.5%). Fused histogram into
    residual generation, inter flag + MC plane resolved
    once per block run, raw-fallback cost summed from the
    tile histogram (scheme-60 context remap moved into the
    rANS loop), exact costing reuses present-symbol lists
    and derives the 60-context counts during the
    234-context costing. Interleaved A/B vs v0.20, median
    of 5: footage encode -30% single-thread / -29%
    default threads, pan -10%, ball -16% single-thread,
    noise -21% single-thread; decode neutral; sizes
    unchanged (32.98% of raw, 0.94x FFV1).
    Done (libzvx 0.21.0).
22. **v0.22** — Faster encode/decode, bitstream unchanged
    (byte-identical output to v0.21, container stays v12).
    Residual generation templated on transform/histogram
    mode with advancing pointers and block-run tracking;
    rANS encoder unrolled four symbols at a time with lane
    states in locals; motion-search block geometry computed
    once per block; SSE2 SAD row sum via one shuffle/add;
    transform gate drops two duplicate histograms; decode
    dispatches per tile to a loop specialised on mode mix
    (all-intra / all-inter / sparse-inter / mixed) and
    context scheme. Interleaved A/B vs v0.21, median of 5:
    single-thread encode -8% footage, -8% pan, -13% ball,
    -25% noise; decode -14% pan, -7% ball, footage within
    a few percent either way across runs; sizes unchanged
    (32.98% of raw, 0.94x FFV1).
    Done (libzvx 0.22.0).
23. **v0.23** — Faster encode/decode, bitstream unchanged
    (byte-identical output to v0.22, container stays v12).
    Decode: the four rANS lane states live in rotating
    locals instead of an indexed array, channels unrolled,
    loops specialised per colour transform as well as mode
    mix and scheme, one merged block-mode scan deciding
    both dispatch and transformed-tile need. Encode:
    residual generation dispatches on
    the tile's mode mix, tile transform specialised per
    transform, gate drops a duplicate residual via the
    Rdiff/Gdiff negation identity, motion search and SAD
    inlined. Interleaved A/B vs v0.22, median of 5,
    single-thread: decode -7% footage, -18% pan, -9%
    ball; encode -6% pan, -3% ball, footage neutral
    (-0.4% median, paired 1.002), noise within noise;
    sizes unchanged (32.98% of raw, 0.94x FFV1).
    Done (libzvx 0.23.0).
24. **v0.24** — Faster encode, bitstream unchanged
    (byte-identical output to v0.23, container stays v12).
    The transform gate's mode-mix template parameter now
    folds the per-sample intra/inter kind (it was unused
    in v0.23) and the intra Rdiff channel-1 residual uses
    the negation identity d1 = -g1; the mode decision's
    motion-compensated row fill gains the SSE2 diagonal
    half-pel path (exact 16-bit widening, as block_sad_hp
    already had) instead of falling back to scalar; the
    mode-decision entry is cache-line aligned.
    Interleaved A/B vs v0.23, median of 5, single-thread:
    encode -2% footage, pan/ball/noise within a few
    percent either way across runs; decode unchanged
    (no decode code changed); sizes unchanged (32.98%
    of raw, 0.94x FFV1). Measured and rejected: chunked
    SAD abort, subset-row SAD pre-check, SAD-capped
    motion search (changes the diamond walk), branchless
    rANS division correction, uint32 reciprocal table,
    activity early-exit, gate histogram row pointers,
    flat motion-search visited stamps, decode tp-check
    folding, parallel tframe transform / histogram
    pooling (thread-creation cost on this VM).
    Done (libzvx 0.24.0).
25. **v0.25** — Undefined-behaviour cleanup, bitstream
    unchanged (byte-identical output to v0.24, container
    stays v12). The legacy codecs' zigzag mapping shifted
    negative residuals left (`(r << 1) ^ (r >> 31)` on a
    signed `r`), which is undefined behaviour and which
    UBSan flagged in codec.c/codec3.c during the test
    suite; codec.c-codec10.c now use the unsigned
    branchless form codec12 already had, and unzigzag in
    every codec converts via memcpy instead of an
    implementation-defined uint32-to-int cast. No other
    ASan/UBSan findings in the full test suite (which
    failed 3/5 under the sanitizers before this change
    and passes 5/5 after). Output verified byte-identical
    to v0.24 on the bench clips, demo, HDR/alpha and
    odd-geometry cases; sizes unchanged (32.98% of raw,
    0.94x FFV1). Done (libzvx 0.25.0).
26. **v0.26** — Per-frame entropy-mode choice (old 60/234
    structure vs flag/magnitude/sign/tail split with 1746
    binary flag contexts), order-2 Exp-Golomb frequency
    tables with freq-opt allocation, AVG(W, N) predictor in
    the MED gradient branch, SSE2 entropy costing in the
    mode decision / transform gate, container v13 (frame
    format in src/codec13.h). Footage 32.98% -> 31.60% of
    raw (-4.2%; 0.90x FFV1), pan -3.3%, ball -13.5%, noise
    unchanged. The size win costs speed: interleaved A/B
    vs v0.25, median of 5, footage encode +54% single-thread
    / +48% default threads, decode +37% / +31% (the new
    structure is ~2.1 rANS steps per symbol and the encoder
    exact-costs both modes every frame); pan/ball decode
    ~unchanged (old mode). Done (libzvx 0.26.0).
27. **v0.27** — Speed recovery for the v13 entropy
    structure, bitstream unchanged (container stays v13).
    Encoder: previous-frame entropy-mode hint — keyframes
    and the first frame exact-cost both modes; later frames
    histogram/cost only the previous winner, with a
    1/16-sampled histogram of the other mode whose scaled
    estimate triggers an exact redo when within 2% of the
    hinted total, and an exact backstop every 16 frames
    (ZVX_ENT_POLICY=exact restores v0.26 behaviour). Mode
    choice never flipped mid-clip on any bench clip
    (footage new 30/30, ball/pan/demo old every frame), so
    sizes are byte-identical to v0.26 on every bench clip
    and on both measured scene-change clips (the sampled
    check fires on the transition frame); encode CPU
    -18-23% on old-mode content (pan/ball/noise/demo),
    -2-4% on footage (hinting new only skips the old
    counts/costing; the new mode's own emit remains), so
    the footage encode gap vs v0.25 is mostly still open.
    Decoder: compact coarse magnitude/tail lookup tables
    (234x256 B bucket table + stride-16 fc, 12x1024 tail
    buckets, full-table fallback) replacing lookups into
    the 1.9 MB magnitude slot table; footage decode -6%
    single-thread, -4% at 16 threads, byte-identical.
    Done (libzvx 0.27.0).
28. **v0.28** — Ylift colour transform (G + floor((R-G+B-G)/4),
    R-G, B-G), container v14 (transform 4: tile_flags bits
    1..3, transform-mask bit 4; otherwise identical to v13,
    frame format in src/codec14.h). A per-tile five-candidate
    gate measured +0.499% on footage (per-tile picks split
    across pooled table sets) while forced Ylift measured
    -0.557%, so the encoder chooses per frame between the
    v13 per-tile gate4 and forced Ylift from aggregated
    sampled gate estimates (estimate biased ~0.94% against
    Ylift on textured content; threshold ratio 1.010 plus an
    absolute estimate floor so tiny/near-static frames stay
    on gate4; ZVX_TPOLICY=gate|ylift forces a policy).
    Footage 31.60% -> 31.42% of raw (0.89x FFV1, 0.56x
    x264rgb), pan/ball/noise/demo sizes unchanged; a
    pan->footage scene-change clip flips policy at the cut
    and beats both fixed policies. Done (libzvx 0.28.0).
29. **v0.29** — Neighbour-feature contexts for the new
    entropy mode (flag 402 / sign 270 / magnitude 252, §4.2)
    + gradient-branch predictor blend (§4.1), container v15
    (frame format in src/codec15.h; otherwise identical to
    v14), plus SSE2 intra prediction, sampled-mode symbol
    lists and zero-pattern registers/rows (speed, output
    byte-identical to the size-only v15). Footage 31.42% ->
    30.83% of raw (-1.87%; 0.88x FFV1, 0.54x x264rgb),
    pan/ball/noise/demo sizes unchanged; single-thread
    interleaved A/B vs v0.28: footage encode -7%, decode
    -11% (the richer contexts alone cost +12%/+11%; the
    speed work more than pays for them). Done (libzvx
    0.29.0).
30. **v0.30** — Packed table bitstreams + rich new-mode
    contexts exact-costed per frame (flag 2322 / sign 3240,
    frame flag bit 3) + gradient-branch predictor NE
    correction (§4.1/§4.2), container v16 (frame format in
    src/codec16.h; otherwise identical to v15), plus
    byte-identical speed work (two-pixel SSE2 intra
    prediction, present-symbol scan skipping, zero-row
    rotation, rotating flag rANS lanes). Chosen by exact
    costing on real residuals (baseline within 0.12%;
    projection sum -291,893 vs measured -291,509 bytes on
    footage). Footage 30.83% -> 30.48% of raw (-1.14%;
    0.87x FFV1, 0.54x x264rgb), pan -6.1%, ball -13.7%,
    demo -13.5%, noise unchanged; speed roughly v0.29
    (official bench footage enc 4.92 dec 3.61 vs FFV1
    2.22/2.13). Independent review caught a fused-encode
    lane-state permutation for tiles whose symbol count
    is not a multiple of 4 (undecodable stream; bench
    geometries never hit it) — fixed before release, with
    regression tests. Done (libzvx 0.30.0).
31. **v0.31** — Per-stream new-mode context schemes
    exact-costed independently per frame (scheme byte,
    §4.2), container v17 (frame format in src/codec17.h;
    otherwise identical to v16), plus byte-identical
    AVX2/SSSE3 speed work (five-pixel prediction,
    mode-decide costing, MC plane rows, pack/unpack,
    gate transform frame, decode clones). Footage
    30.48% -> 30.47% of raw (-0.05%; 0.86x FFV1, 0.54x
    x264rgb), synthetic texture -16.7%, pan/ball/demo/
    noise unchanged; footage encode +14% / decode +7%
    single-thread vs v0.30 (interleaved A/B). Independent
    review caught a flag-scheme context-count error
    (2,454 vs the 2,430 ids actually generated; 24 dead
    table contexts per frame) — fixed before release,
    with v17 regression tests. Done (libzvx 0.31.0).
32. **v0.32** — Speed recovery, bitstream unchanged
    (container stays v17, output byte-identical to
    v0.31). Encode: symbol-indexed class tables
    (wmag7/prevmag6), magnitude scheme-context tables,
    hoisted winning-scheme state in the fused phase B,
    flag scheme-1 fast path. Decode: magnitude slot
    table eliminated (coarse bucket map + stride-16
    cumulative table + branchless cumulative search
    over the 9-symbol alphabet), tail slot table filled
    only in ambiguous buckets, old-mode coarse bucket
    map, lazy wmag7. Profiling showed scheme
    histogramming/costing is only ~3% of footage encode
    (the v0.31 regression is per-symbol context
    derivation) and table build only ~0.6% of decode
    (the cost was cache eviction from multi-MB slot
    tables). Interleaved A/B vs v0.31, median of 5:
    footage encode -3.3% single-thread / -2.1% default
    threads, decode -6.3% / -8.3%; ball decode -3.0%,
    pan decode -1.7%, pan encode +1.3% (layout
    sensitivity). Sizes unchanged (footage 30.47% of
    raw, 0.86x FFV1, 0.54x x264rgb). Done (libzvx
    0.32.0).
33. **v0.33** — Speed recovery, bitstream unchanged
    (container stays v17, output byte-identical to
    v0.32). Encode: magnitude class tables in the
    all-intra emit instantiation (gated so mixed/inter
    tiles keep the baseline formulas), combined
    left-neighbour feature table, fused phase-B pointer
    hoists. Decode: residual classes maintained as state
    (updated once per channel via small tables instead of
    compare chains at every use), padded NE zero-flag
    row, scheme-specialized Ylift loops for the
    flag1/mag1/sign1/tail0 combination footage picks.
    Interleaved A/B vs v0.32, median of 5: footage encode
    -7.2% single-thread / -5.6% default threads, decode
    -8.6% / -5.5%; texture encode -3.4%, decode -11.1%
    single-thread; ball encode +1.3% (layout
    sensitivity). Sizes unchanged (footage 30.47% of
    raw, 0.86x FFV1, 0.54x x264rgb). Done (libzvx
    0.33.0).
34. **v0.34** — Fourth exact-costed context schemes
    (flag3/sign3/mag3, scheme byte 2 bits/stream),
    table EG retune (binary EG9, magnitude EG8),
    gradient-branch predictor terms, Ylift-intra
    cross-channel residual prediction, mode lambda
    16384; container v18 (frame format in
    src/codec18.h; otherwise identical to v17).
    Footage 30.47% -> 30.36% of raw (-0.35%; 0.86x
    FFV1, 0.54x x264rgb), pan -1.3%, ball -0.8%, demo
    -0.7%, synthetic texture -4.0%, noise unchanged;
    footage encode +10% / decode +4% vs v0.33
    (interleaved A/B). Independent review:
    ship-with-fixes (uninitialized-read guard,
    lambda-underflow early-out, stale comments — all
    applied, sizes byte-identical after). Done (libzvx
    0.34.0).
35. **v0.35** — Speed recovery, bitstream unchanged
    (container stays v18, output byte-identical to
    v0.34): rewritten exact scheme costing with parallel
    per-stream costing, phase-A neighbour-feature array
    consumed by phase B, AVX2 motion SAD + forward
    transform; packed neighbour-feature decode with
    early magnitude/sign contexts. Interleaved A/B vs
    v0.34, median of 5: footage encode -5.6%
    single-thread / -2.2% default, decode -5.6% / -4.0%;
    pan ~neutral, ball encode +3.2% single-thread
    (disclosed). Sizes unchanged (footage 30.36% of
    raw, 0.86x FFV1, 0.54x x264rgb). Independent review:
    ship-with-fixes (AVX2 over-read past exact-size
    frame buffer fixed with loadl, ASan/UBSan clean).
    Done (libzvx 0.35.0).
36. **v0.36** — Fifth exact-costed context schemes
    (flag4 checkerboard phase / sign4 / mag4 / tail2)
    and per-frame exact-costed frequency-table
    quantization, signalled in a 2-byte scheme/quant
    field, plus an entropy-coded mode/MV section, a
    retuned Ylift cross-channel coefficient and a
    per-frame tile-edge neighbour rule; container v19
    (frame format in src/codec19.h; otherwise identical
    to v18). Footage 30.36% -> 30.15% of raw (-0.69%;
    0.86x FFV1, 0.53x x264rgb), pan -50%, ball -9.8%,
    demo -9.9%, synthetic texture -2.0%, noise -0.07%;
    footage encode +21% / decode +4% vs v0.35
    (interleaved A/B, default threads). Done (libzvx
    0.36.0).
37. **v0.37** — Speed recovery, bitstream unchanged
    (container stays v19, output byte-identical to
    v0.36): scheme histograms store only non-derivable
    arrays (exact summations derived at costing time;
    8 -> 6 increments per nonzero symbol), exact
    costing gains reciprocal-multiply division, hoisted
    binary candidates and an exact early abort for
    schemes that can no longer win; decode stores only
    neighbour-feature fields the frame's schemes read,
    checkerboard phase as state. Interleaved A/B vs
    v0.36, median of 5: footage encode -6.0%
    single-thread / -1.5% default, decode -3.1% /
    -2.0%; sizes unchanged (footage 30.15% of raw,
    0.86x FFV1, 0.53x x264rgb). Independent review:
    ship, no findings (228 encode + 435 decode
    differential cases, 600 corrupt fuzz, ASan/UBSan
    clean). Done (libzvx 0.37.0).

38. **v0.38** — Size work, container
    v20 (frame format in src/codec20.h; otherwise
    identical to v19): sixth exact-costed context scheme
    per stream (flag5 hi rows by wmag5 / mag5 nemag3 /
    sign5 mag>=8 / tail3 nmag5 x wmag5), every
    table-quantization index exact-costed (flag {0,2,3,4},
    mag {0,2,4,5}, sign {0,3,5,6}, tail {0,1,2}; tail and
    sign-high signalling in a flag-bit-7 extension byte),
    old-mode table quantization (shifts {0,1,2}, flag
    bit 3 + 1-byte field) exact-costed jointly with the
    60/234 choice, trimmed tile/stream signalling
    (1-byte tile header; uvarint tile and flag/mag/sign
    stream lengths; tail length derived from the tile
    body), and an encoder-only keyframe flip for
    (near-)all-intra predicted frames (index marked from
    the coded flag byte, so seeking stays optimal).
    Variable tile geometry was measured (larger tiles
    code smaller) and deferred: 720p decode regressed
    43-76% on inter-heavy content and tile parallelism
    drops 6 -> 2, so tiles stay 512x512. Footage 30.15%
    -> 30.14% of raw (-0.03%; 0.86x FFV1), pan -7.7%,
    ball -6.3%, demo -6.2%, texture -0.5%, noise
    -0.004%; footage encode +21% single-thread / +30%
    default, ball encode +32%/+35%, decode neutral to
    slightly faster, vs v0.37 (interleaved A/B, median
    of 5). Done (libzvx 0.38.0).
39. **v0.39** — Speed recovery, bitstream unchanged
    (container stays v20; output byte-identical to
    v0.38 on every bench clip and the demo at 1 and
    default threads). Encode: scheme histograms store
    only non-derivable unions (flag4/flag5 share lo rows
    plus one hi union; all six sign schemes derive from
    one mega union; tail0/1/2 derive from tail3;
    per-tile histogram 597,426 -> 479,934 u32), the
    exact scheme-costing abort extends to every
    single-transform frame (exact and sampled costing,
    not just new-mode-hinted frames) with bit-length
    bucket abort order for the magnitude stream, and
    old-mode (scheme, quant) candidates abort against
    the best completed candidate. Decode: AVX2-target
    clones of the specialised Ylift new-mode loops
    (per-tile CPU dispatch, scalar/SSE2 fallback) and
    the per-channel pixel range check reduced to the
    equivalent RGB OR form. Interleaved A/B vs v0.38,
    median of 5 CPU: footage encode -7.7% single-thread
    / -5.7% default, decode -4.0% / -3.4%; ball encode
    -17% / -20%, pan encode -5.7% / -10%, noise encode
    ~neutral; sizes unchanged (footage 30.14% of raw,
    0.86x FFV1, 0.53x x264rgb). Also fixes a
    pre-existing bug (latent since the v0.34
    cross-channel term, common since the v0.36 retune):
    the Ylift cross term and unclamped gradient
    predictor could push an intra residual past the
    entropy alphabet on correlated noise, corrupting
    the histogram (undecodable output on small frames,
    ERR_BUFFER on larger). Intra residuals now wrap
    modulo the alphabet size (1021/511) and unwrap on
    decode into the channel range; no-op for previously
    valid pixels, bench output byte-identical.
    Correlated-noise regression test added. Done
    (libzvx 0.39.0).
40. **v0.40** — Size work, container v21 (frame format
    in src/codec21.h; otherwise identical to v20):
    chroma-lift DOM_YLIFT, RGB mode-shift bias splits,
    gradient-branch predictor terms, flag-first payload
    (u32 width/height dropped), mode/MV section variant
    exact-costed vs base/raw (ext bit 3), quant sets
    old {0,1,2,3} / mag {0,3,4,5} / sign
    {0,3,5,7} with flag table EG(8-shift) constant
    (per-frame EG choice measured unnecessary; ext bits
    5..7 stay reserved), seventh exact-costed schemes
    flag6/mag6/sign6/tail4 (tail4 ext bit 4). Footage
    30.14% -> 30.05% of raw (-0.31%; 0.85x FFV1), pan
    -4.3%, ball -2.6%, demo -2.7%, texture -0.87%,
    noise -0.003%; no clip regresses. Speed is roughly unchanged within host-load noise (footage enc 8.98 s / dec 3.30 s in this bench vs 7.82 / 3.74 for v0.39 and FFV1 2.16 / 1.87; no interleaved A/B was run for this size release). Done
    (libzvx 0.40.0).
41. **v0.41** — Speed recovery, bitstream unchanged
    (container stays v21, output byte-identical to
    v0.40 on every bench clip at any thread count).
    Encode: magnitude/sign union histograms with
    derived seventh schemes (frames >= 262,144 px;
    smaller frames keep the v0.40 layout), EG-length
    tables for binary table costing, fused phase-B
    context fast paths for schemes 5/6. Decode: AVX2
    specialised Ylift loop trims, BMI2 compilation
    with AVX2+BMI2 dispatch (scalar specialised
    fallback), if-if rANS renorm. Merged interleaved
    A/B vs v0.40, median of 5 CPU: footage decode
    -2.6% single-thread / -2.8% default; encode
    neutral within noise on footage; sizes unchanged
    (footage 30.05% of raw, 0.85x FFV1, 0.53x
    x264rgb). Done (libzvx 0.41.0).
42. **v0.42** — Size work, container v22 (frame format
    in src/codec22.h; otherwise identical to v21):
    eighth exact-costed schemes flag7/sign7/mag7/tail5
    (tail5 ext2 bit 5), old-mode quant shifts
    {0,1,2,3,4,5} + EG-order delta jointly exact-costed
    (old field bits 3..4), new-mode EG-order choice
    and mode/MV variants 2a/2b via ext2 (ext bit 7),
    gradient-branch predictor retune split by domain
    (all SIMD cores), Ylift c2 85/256, RGB branch-0/1
    term (ext bit 5, per-frame heuristic), encoder-only
    mode-decision calibration (lambda 20480, intra
    x1.025, inter x1.20) and motion multistart seeds.
    Footage 30.05% -> 30.02% of raw (0.85x FFV1,
    0.53x x264rgb), pan -1.9%, ball -2.4%, demo -2.3%,
    texture -0.82%, noise -0.24%; no clip regresses.
    Footage encode +7.8% / decode +8.0% CPU vs v0.41
    (interleaved A/B, median of 5). Done (libzvx
    0.42.0).
43. **v0.43** — Speed recovery, bitstream unchanged
    (container stays v22, output byte-identical to
    v0.42 on every bench clip at any thread count).
    Encode: present-row exact costing (only context
    rows with counts are costed; empty rows add their
    exact table cost) for new-mode schemes and the
    old-mode 234/60 structures, derived mag1/flag6-hi
    histograms on frames >= 262,144 px, shared flag
    4-7 lo-row costing, tile_qent union-row path for
    every winner scheme, snap-evaluation version
    skipping, binary candidate dedupe, phase-B
    scheme-constant clones. Decode: specialised
    f4/m7/s3/t0 Ylift loops (scalar + AVX2/BMI2; mag7
    wins 27/30 footage frames but had no specialised
    loop), early mag/sign contexts generalised to
    sign3 frames, scheme-gated neighbour-state
    stores. Merged interleaved A/B vs v0.42, median
    of 5 CPU: footage encode -6.1% single-thread /
    -5.4% default, decode -9.0% / -9.3%; encode pan
    -4.5%, ball -15.7%, noise -8.5%, demo -11.3%,
    texture -13.4% (single-thread). Disclosed: pan
    decode +0.5%, ball decode +0.6%, texture decode
    +2.0% single-thread (within spread). Sizes
    unchanged (footage 30.02% of raw, 0.85x FFV1,
    0.53x x264rgb). Done (libzvx 0.43.0).
## 9. Open questions [?]

- Tile size default and maximum.
- Audio: settled — own coded audio (v0.47 payload v1,
  v0.49 payload v2 with coupling modes + context Rice,
  v0.50 payload v3 with adaptive arithmetic residuals,
  v0.51 payload v4 with refined adaptive contexts,
  v0.53 payload v5 with parent-mixed contexts and
  long-LPC candidates, v0.56 payload v6 with
  previous-previous-residual contexts and count-dependent
  parent mixing;
  rANS with transmitted tables measured worse than
  adaptive on nonstationary residuals).
- Keyframe interval default.
- FourCC/magic registration and MIME registration process.
- (Settled in v0.8 by experiment: rANS context model for 8-bit
  is 4 activity tables, thresholds 8/32/128, 12-bit rANS;
  a 12-context activity x direction model was tested and did
  NOT beat it — an early prototype number for it was a bug
  that dropped the two highest-activity contexts. Extended in
  v0.11: the 4 bands split by channel and intra/inter (24
  contexts) DO beat it; finer bands and previous-residual
  contexts do not, because of table overhead. v0.12 shrinks
  that overhead ~4x by bit-packing the tables; re-measured
  for v0.13, the previous-symbol-zero split (48 contexts) DO
  pay, while finer prev-magnitude classes, 8 bands,
  same-channel prev and direction splits still do not.
  Settled further in v0.18: pooling the tables per frame
  (instead of per tile) pays for a 234-context scheme
  (branch x sign(N-NW) x gradient-size, chosen per frame by
  exact costing); run-length zero coding, temporal
  predictors/contexts, JPEG-LS gradient contexts and
  adaptive arithmetic coding were measured and rejected.)
