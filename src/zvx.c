/* zvx.c - libzvx implementation (v0.105: speed
 * recovery, bitstream unchanged, byte-identical to
 * v0.104 -- audio single-add shared accumulators in
 * fused-costing walks + AVX-512 residual zigzag
 * (runtime-gated), level-21 encode 0.9821x v0.104
 * paired same-binary (level 20 0.9799x, A/A 0.9960,
 * sizes unchanged, decode untouched); video no
 * speed change (mag histogram layout candidates
 * measured slower/mixed, rejected); containers
 * v45/v32/v3, payload v19.
 * v0.104: speed
 * recovery, bitstream unchanged, byte-identical to
 * v0.103 -- audio AVX-512 candidate/weighted proxy
 * scans (runtime-gated) + unrolled 3-variant
 * histogram prune, level-21 encode 0.9825x v0.103
 * paired same-binary (level 20 0.9765x, A/A 0.9900,
 * sizes unchanged, decode untouched) + UBSan
 * pointer-arithmetic fix; video no speed change
 * (three candidates measured/rejected), only a
 * UBSan NULL+offset guard, byte-identical;
 * containers v45/v32/v3, payload v19.
 * v0.103: audio compile-time-specialised fused-
 * costing clones, level-21 encode 0.9760x; video
 * sampled-gate kind-skip + branchless adaptive
 * flag/sign decode.
 * v0.102: audio packed PDEP histograms in Rice
 * costing, level-21 encode 0.9874x; video linear-
 * form histogram indices, byte-identical.
 * v0.101: audio shared context states in fused
 * costing walks, level-21 encode 0.9148x; video
 * fused-encode prefetch distance 48, byte-identical.
 * v0.100: audio AVX-512 pitch proxy walks, level-21
 * encode 0.8850x; video branchless adaptive range
 * update, byte-identical.
 * v0.99: audio pc<7 parent sharing + unrolled pitch
 * proxy walks, level-21 encode 0.9776x; video cached
 * dominant snap terms + unrolled snap loop,
 * byte-identical.
 * v0.95: encoder-only
 * audio level 21, no format change -- extra LPC
 * candidates from a widened analysis pool; suite
 * level 21 5,629,524 bytes vs level 20 5,640,656
 * (-0.197%, piano 24-bit -9,517, electronic +130
 * disclosed), encode 1.060x level 20 paired
 * same-binary (A/A 1.0025), decode unchanged, levels
 * 0-20 byte-identical, no-regress empirical; video
 * fused exact_cost passes, byte-identical, footage
 * encode CPU 0.9829 single-thread / 0.9828 default
 * threads same-binary (A/A 0.9896), pan/ball neutral
 * disclosed; containers v45/v32/v3, payload v19.
 * v0.94: speed recovery,
 * bitstream unchanged, byte-identical to v0.93 -- audio
 * level-20 encode 0.981x v0.93 paired same-binary
 * toggle (level 19 0.977x, level 18 0.983x, A/A 1.000,
 * speech 16-bit mono 1.003 disclosed; mode-14
 * segmented-pitch pc11 interval parking gated
 * level >= 18, sizes unchanged, decode untouched);
 * video exact_cost batched-swap other-marginals
 * single-slot cache (exact/blocked slot per row,
 * early-exit scan), byte-identical, footage encode CPU
 * 0.9825 single-thread / 0.9782 default threads
 * same-binary (A/A 0.9946), ball 1.0072 disclosed;
 * containers v45/v32/v3.
 * v0.93: speed recovery,
 * bitstream unchanged, byte-identical to v0.92 -- audio
 * level-20 encode 0.912x v0.92 paired same-binary
 * toggle (level 19 0.941x, level 18 0.943x, A/A 1.001,
 * rock 1.015 disclosed; pitch pc11 interval parking +
 * 4-way fused plain costing gated level >= 18, sizes
 * unchanged, decode untouched); video exact_cost
 * batched-swap step check halved (two marginals per
 * step via loss[f] == gain[f-1] plus pre-scan gates),
 * byte-identical, footage encode 0.987-0.993
 * single-thread / 0.960 default threads same-binary,
 * texture 1.027 disclosed; containers v45/v32/v3.
 * v0.92: encoder-only
 * audio level 20, no format change -- fourth extra LPC
 * candidate (pool 3 -> 4) at the 1.01 gate, doubled
 * trial-cache caps at level 20 only; suite level 20
 * 5,640,656 bytes vs level 19 5,640,825 (-0.0030%),
 * encode 1.129x level 19 disclosed, decode neutral,
 * levels 0-19 byte-identical to v0.91; video exact_cost
 * 2-way magnitude memo + batched multi-unit swaps,
 * byte-identical, footage encode 0.984x single-thread /
 * 0.959x default threads same-binary, pan 1.007x
 * on the earlier build disclosed; containers v45/v32/v3.
 * v0.91: speed recovery,
 * bitstream unchanged, byte-identical to v0.90 -- audio
 * level-19 encode 0.860x v0.90 total paired (exact
 * trial-result caches enlarged: adaptive 64 -> 512,
 * pitch 256 -> 1024, scaled down on huge frames; the
 * level-19 coupling count overflowed the old caps so
 * weighted/FIR/segmented couplings re-costed known
 * substreams; per-signal 0.806-0.994, mono neutral
 * disclosed, sizes unchanged); video exact_cost bundle
 * (memo hoist, fs==1 snap-skip, incremental swap
 * winners, memo prefetch), byte-identical, footage
 * encode 0.992x single-thread / 0.977x default threads
 * same-binary (texture gain within A/A drift
 * disclosed); containers v45/v32/v3.
 * v0.90: encoder-only
 * audio level 19, no format change -- FIR weighted-
 * coupling proxy trial gate 1024/2048 -> 256/512
 * units, exact-chosen against level 18, levels 0-18
 * byte-identical to v0.89, container stays v45 with
 * audio (payload v19 unchanged), v32/v3 video-only;
 * suite level 19 5,640,825 bytes vs level 18
 * 5,642,478 same-build (-0.029%, piano 24-bit -0.176%
 * ~0.930x FLAC-12 derived), encode 1.131x level 18
 * disclosed (ambient 1.50, zero gain there), decode
 * neutral; video unchanged (serial-chain loop
 * restructuring within A/A noise, rejected).
 * v0.89: speed recovery,
 * bitstream unchanged, byte-identical to v0.88 -- audio
 * level-18 encode 0.919x v0.88 total paired same-binary
 * (fused pc7+pc11 trial costing: pc11 mode-20 trial
 * intervals costed inside the level-17 trial walks and
 * parked for pass-20 exact choice; per-signal
 * 0.905-0.968, all faster; level-18/level-17 ~1.70x
 * derived, was 1.855x), decode unchanged, sizes
 * unchanged; video unchanged (histogram coalescing and
 * bound-ordered scheme costing measured/rejected);
 * containers v45/v32/v3.
 * v0.88: container v45
 * for streams with audio, coded audio payload v19 /
 * entropy mode 20 (extended header 0x40|coupling, mode
 * byte 20, sub-mode byte; adaptive contexts widened to
 * pc cap 11, context modes 6/7) exact-chosen at encode
 * level 18 against the level-17 result; levels 0-17
 * byte-identical to v0.87; suite -0.176% vs level 17
 * (rock -1.753%, piano 24-bit -0.405%, ~0.936x FLAC-12
 * derived), encode 1.43-2.01x level 17 disclosed,
 * decode neutral; video gate_estimates histogram
 * cache, byte-identical output, encode CPU ~0.994x
 * footage default threads, single-thread neutral
 * disclosed; containers v45/v32/v3.
 * v0.87: speed recovery,
 * bitstream unchanged, byte-identical to v0.86 -- video
 * old-mode lower-bound abort + abort-check granularity
 * by row width (footage encode CPU 0.933x v0.86
 * single-thread, pan neutral disclosed), audio
 * level-17 encode 0.992x v0.86 (fused mode 4+5
 * costing, exact integer pitch proxy, AVX-512 pitch
 * dot/LS, int32 segmented FIR proxy; piano/rock
 * within control noise disclosed), decode untouched;
 * containers v44/v32/v3.
 * v0.86: container v44
 * for streams with audio, coded audio payload v18 /
 * entropy mode 19 (segmented FIR weighted coupling:
 * mode 18's 3-tap FIR gains re-fit per 4096-sample
 * segment) exact-chosen at encode level 17 against
 * the level-16 result; levels 0-16 byte-identical to
 * v0.85; video proven-lower-bound scheme-costing
 * abort, byte-identical output, footage encode CPU
 * 0.931x v0.85 single-thread (pan/ball neutral
 * disclosed); containers v44/v32/v3.
 * v0.85: speed recovery,
 * bitstream unchanged, byte-identical to v0.84 -- audio
 * level-16 FIR gain proxy AVX2-vectorised + widened
 * exact int32 admission bound (level-16 encode
 * 0.786-0.927x v0.84 stereo paired, mono speech 1.010
 * disclosed, decode untouched), video unchanged
 * (scheme-ordering hint measured byte-identical but
 * gain vanished under same-binary control, rejected);
 * containers v43/v32/v3.
 * v0.84: container v43
 * for streams with audio, coded audio payload v17 /
 * entropy mode 18 (FIR weighted coupling: mode 17's
 * single gain extended to a 3-tap cross-channel FIR
 * (c, a, b)/128, inner modes 4/5/8/11/12/13/14/16)
 * exact-chosen at encode level 16 against the level-15
 * result; levels 0-15 byte-identical to v0.83; video
 * unchanged (flag-adaptive packed-count repacking and
 * fused-encode prefetch gating measured byte-identical
 * but neutral-to-slower on footage, rejected);
 * containers v43/v32/v3.
 * v0.83: speed recovery,
 * bitstream unchanged, byte-identical to v0.82 -- audio
 * plain-coupling pitch-cache lookup + gbest-limit exclusion
 * + partial-lo refinement (level-15 encode 0.972-0.991x on
 * ambient/music/live-room/rock/piano, electronic/mono and
 * level-14 music disclosed), video unchanged (packed encode
 * neighbour-feature rows measured slower, rejected);
 * containers v42/v32/v3.
 * v0.82: speed recovery,
 * bitstream unchanged, byte-identical to v0.81 -- audio
 * partial proven-interval caching (level-15 encode
 * 0.967-0.978x on electronic/piano/rock/music, ambient/
 * live-room/mono and level 14 neutral disclosed), video
 * unchanged (snap-pruning/swap-skip measured slower,
 * rejected); containers v42/v32/v3.
 * v0.81: speed recovery,
 * bitstream unchanged, byte-identical to v0.80 -- audio
 * pitch-trial interval caching with deferred reconstruction
 * (level-15 encode 0.957-0.988x on most stereo signals,
 * rock/mono neutral disclosed), video exact_cost wide-row
 * water-level adjustment + block swap scan (texture encode
 * CLI single-thread 0.787x, footage/ball neutral disclosed);
 * containers v42/v32/v3.
 * v0.80: speed recovery,
 * bitstream unchanged, byte-identical to v0.79 -- audio
 * plain-adaptive interval caching (level-15 encode
 * 0.965-0.984x on several stereo signals, neutral
 * piano/ambient/mono disclosed), video tightened provable
 * flag-skip bound + parallel redo (footage encode
 * single-thread wall 0.951x / CPU 0.956x, other clips
 * neutral); containers v42/v32/v3.
 * v0.79: speed recovery,
 * bitstream unchanged, byte-identical to v0.78 -- audio
 * level-15 encode 0.777-0.933x stereo (exact gain-search
 * sharing + AVX2 proxy scan + identical-side coupling
 * skip), video exact_cost candidate ordering + mag-memo
 * hash (texture/ball encode ~0.97x harness, footage
 * neutral in full build); containers v42/v32/v3.
 * v0.78: container v42
 * for streams with audio, coded audio payload v16 /
 * entropy mode 17 (fine-gain weighted coupling: mode 15
 * with gain a/128 instead of a/32, inner modes
 * 4/5/8/11/12/13/14/16) exact-chosen at encode level 15;
 * video byte-identical encode LPT tile order (largest
 * tile first in the four encode tile phases);
 * containers v42/v32/v3. v0.77: speed recovery,
 * bitstream unchanged, byte-identical to v0.76 -- audio
 * interval-first pitch selection (modes 12/13/16 costed
 * by proven ideal-length interval before any arithmetic
 * encode, only possible winners encoded), video
 * largest-tile-first decode job order + decode default
 * thread cap min(16, 1.5x online CPUs); containers
 * v41/v32/v3. v0.76: speed recovery,
 * bitstream unchanged, byte-identical to v0.75;
 * v0.75: container v41
 * for streams with audio, coded audio payload v15 /
 * entropy mode 16 (pitch segment/lag variants: mode 13
 * 3-tap pitch with per-channel 2048-sample/lag<=1024 or
 * 4096-sample/lag<=2048 segments, full candidate pool;
 * weighted inner modes 5/8/12/14/16 also trialled)
 * exact-chosen at encode level 14; video unchanged;
 * containers v41/v32/v3. v0.74: speed recovery only,
 * bitstream unchanged, byte-identical to v0.73 -- audio
 * level-13 encode recovery, video persistent worker pool
 * + texture combo; containers v40/v32/v3. v0.73:
 * container v40 for streams with audio, coded audio
 * payload v14 / entropy modes 14 (segmented
 * pitch-adaptive: mode 11 segment predictors with the
 * mode 13 3-tap pitch filter on their residuals) and 15
 * (weighted coupling: (base, other - floor(a*base/32))
 * with an inner entropy mode) exact-chosen at encode
 * level 13; video unchanged; containers v40/v32/v3.
 * v0.72: speed recovery
 * only, bitstream unchanged -- audio level-12 encode
 * shared pitch-trial preparation + mode-13 splice,
 * video binary-row memo in exact_cost; containers
 * v39/v32/v3. v0.71: container v39
 * for streams with audio, coded audio payload v13 /
 * entropy mode 13 (3-tap pitch-adaptive: mode 12 pitch
 * predictor extended to three taps per 4096-sample
 * segment, gains least-squares fitted, exact-chosen
 * per segment against the 1-tap form) exact-chosen at
 * encode level 12; video byte-identical encode speed
 * recovery in codec23.c (uni-layout tile_residuals
 * clones, exact_cost swap deltas via difference
 * tables); containers v39/v32/v3.
 * v0.70: container v38
 * for streams with audio, coded audio payload v12 /
 * entropy mode 12 (pitch-adaptive: mode 4 candidate
 * residuals filtered per 4096-sample segment by a pitch
 * predictor, coded by one continuous mode 4 adaptive
 * arithmetic stream) exact-chosen at encode level 11;
 * video byte-identical encode speed recovery in
 * codec23.c (WW sign/nonzero read from feat,
 * __restrict__ tile arrays); containers v38/v32/v3.
 * v0.69: speed recovery
 * only, bitstream unchanged -- audio level-10 encode
 * ideal-length-interval costing of mode 11 variants,
 * video rolling neighbour-class registers; containers
 * v37/v32/v3. v0.68: container v37
 * for streams with audio, coded audio payload v11 /
 * entropy mode 11 (segmented-adaptive: mode 6 segment
 * predictors with one continuous mode 4 adaptive
 * arithmetic stream) exact-chosen at encode level 10;
 * video byte-identical speed recovery in codec23.c
 * (adaptive-trial prob/update merge, sign8/7 table
 * contexts); containers v37/v32/v3. v0.67: speed
 * recovery only, bitstream unchanged. v0.66: container v36
 * for streams with audio, coded audio payload v10 /
 * entropy modes 9/10 (shifted-stream standard
 * candidates) exact-chosen at encode level 9; video
 * unchanged (tail/old-mode row memo measured slower,
 * rejected), byte-identical video output; containers
 * v36/v32/v3. v0.65/v0.64: speed recovery only,
 * bitstream unchanged. v0.63: container v35
 * for streams with audio, coded audio payload v9 /
 * entropy mode 8 (mode 4 contexts on wasted-bits-shifted
 * samples) exact-chosen at encode level 8; video
 * tail-event deferral encode speed, byte-identical
 * video output; containers v35/v32/v3. v0.62: speed
 * recovery only, bitstream unchanged, byte-identical
 * to v0.61. v0.61: container v34
 * for streams with audio, coded audio payload v8 /
 * entropy mode 7 wasted-bits-shifted adaptive arithmetic
 * exact-chosen at encode level 7, plus a decoder fix for
 * v0.59/v0.60 segmented-Rice payloads its own decoder
 * rejected at segment boundaries; video payloads as
 * v33/v32, video-only files byte-identical v32/v3.
 * v0.60: speed recovery only, bitstream unchanged,
 * byte-identical to v0.59. v0.59: container v33
 * for streams with audio, coded audio payload v7 /
 * entropy mode 6 segmented Rice exact-chosen at encode
 * level 6; video payloads as v32/v31, video-only files
 * byte-identical v32/v3. v0.58: container v32
 * for 8-bit RGB, adaptive-arithmetic flag stream
 * exact-chosen jointly with sign; HDR/alpha v31/v3.
 * v0.57: byte-identical speed recovery. v0.56: container v31
 * for streams with audio (coded audio payload v6 /
 * entropy mode 5 at encode level 5, exact-choice;
 * video payload unchanged: v24 codec for 8-bit RGB,
 * v3 codec for HDR/alpha) + byte-identical adaptive-
 * sign speed recovery in codec23.c; video-only files
 * stay byte-identical v30/v3. v0.55: container v30
 * adaptive-arithmetic sign stream + byte-identical audio
 * speed recovery; v0.54: audio speed recovery, bitstream
 * unchanged from v0.53, container stays v29; v0.53:
 * container v29
 * coded audio payload v5 for streams with audio; video
 * payload unchanged. v0.52: audio encode
 * speed recovery, bitstream unchanged from v0.51,
 * container stays v28; v0.51: container v28 --
 * coded audio payload v4 (refined adaptive-arithmetic
 * contexts, exact-choice vs payload v3/v2/v1/PCM) for
 * streams with audio; video-only files stay byte-identical
 * v25/v3 and the video payload codec is unchanged.
 * v0.50: container v27, coded audio payload v3.
 * v0.49: container v26, coded audio payload
 * v2; v0.48:
 * speed recovery,
 * bitstream unchanged from v0.47, container stays v25;
 * v0.47: container v25
 * coded lossless audio; v0.46: speed recovery, bitstream
 * unchanged from v0.45; v0.45: packed
 * container v24 framing over the v23 payload codec
 * (lane-gated rANS tiles, sign scheme 8, old-mode EG
 * dk=-2) + encode speed work; v0.44: compact container
 * v23 framing over the v22 payload codec; v0.43 speed recovery,
 * container v22; v0.42 container v22; v0.41 speed
 * recovery over v0.40, bitstream unchanged, container v21;
 * v0.40: container v21 --
 * chroma-lift Ylift, RGB mode-shift bias splits,
 * gradient-branch predictor terms, a mode/MV section
 * variant, retuned quantization sets, seventh
 * exact-costed context schemes and a flag-first payload
 * over the v20 schemes and v16 packed table bitstreams,
 * rich new-mode contexts chosen per frame by exact
 * costing (frame flag bit 3), on top of the v15 codec's
 * neighbour-feature
 * contexts, fifth colour transform (Ylift, chosen by a
 * per-frame policy decision), per-frame entropy-mode
 * choice, freq-opt allocation, interleaved 4-state rANS
 * tile streams and frame-pooled tables).
 *
 * The v1 tile codec (MED + Rice) lives in codec.c and is kept for
 * reading v0.2 files. The v2 frame codec (tiles, inter prediction,
 * rANS) lives in codec2.c and is kept for v0.3 files. The v3 frame
 * codec (HDR bit depths, alpha) lives in codec3.c. The v4 frame
 * codec (MED predictor + context-adaptive rANS, 8-bit RGB) lives
 * in codec4.c and is kept for v0.8/v0.9 files. The v5 frame codec
 * (per-tile YCoCg-R transform selection on top of v4) lives in
 * codec5.c and is kept for v0.10 files. The v6 frame codec
 * (24-context rANS on top of v5) lives in codec6.c and is kept
 * for v0.11 files. The v7 frame codec (v6 with Exp-Golomb
 * bit-packed frequency tables) lives in codec7.c and is kept
 * for v0.12 files. The v8 frame codec (48-context rANS: each
 * v7 context split by previous-symbol-zero-or-not) lives in
 * codec8.c and is kept for v0.13/v0.14 files. The v9 frame
 * codec (v8 tiles with an entropy-based mode decision and a
 * bit-packed mode/MV section) lives in codec9.c and is kept
 * for v0.15 files. The v10 frame codec (60-context rANS:
 * MED-branch split on low-band intra, shrunk inter contexts,
 * plus a mode-shift intra bias) lives in codec10.c and is
 * kept for v0.16/v0.17 files. The v11 frame codec
 * (frame-pooled frequency tables, per-frame 60/234-context
 * scheme choice, per-tile RGB/YCoCg-R/Gdiff/Rdiff transform
 * choice) lives in codec11.c and is kept for v0.18 files.
 * The v12 frame codec (v11 with interleaved 4-state rANS
 * tile streams) lives in codec12.c and is kept for
 * v0.19-v0.25 files. The v13 frame codec (v0.26/v0.27
 * files) lives in codec13.c. The v14 frame codec lives in
 * codec14.c and is kept for v0.28 files. The v15 frame
 * codec lives in codec15.c and is kept for v0.29 files.
 * The v16 frame codec lives in codec16.c and is kept for
 * v0.30 files. The v17 frame codec lives in codec17.c
 * and is kept for v0.31-v0.33 files. The v18 frame codec
 * lives in codec18.c and is kept for v0.34/v0.35 files.
 * The v19 frame codec lives in codec19.c and is kept for
 * v0.36/v0.37 files. The v20 frame codec lives in
 * codec20.c and is kept for v0.38/v0.39 files. The v21
 * frame codec lives in codec21.c.
 * This file
 * holds the public API: version, magic
 * check, encoder / decoder contexts, frame encode / decode, and
 * container I/O.
 */
#include "zvx/zvx.h"
#include "codec.h"
#include "codec2.h"
#include "codec3.h"
#include "codec4.h"
#include "codec5.h"
#include "codec6.h"
#include "codec7.h"
#include "codec8.h"
#include "codec9.h"
#include "codec10.h"
#include "codec11.h"
#include "codec12.h"
#include "codec13.h"
#include "codec14.h"
#include "codec15.h"
#include "codec16.h"
#include "codec17.h"
#include "codec18.h"
#include "codec19.h"
#include "codec20.h"
#include "codec21.h"
#include "codec22.h"
#include "audio.h"
#include "codec23.h"
#include "codec24.h"
#include "codec25.h"

#include <stdlib.h>
#include <string.h>
#if (defined(__x86_64__) || defined(__i386__)) && \
    (defined(__GNUC__) || defined(__clang__))
#include <immintrin.h>
#define ZVX_HAVE_SSSE3_RT 1
#else
#define ZVX_HAVE_SSSE3_RT 0
#endif

/* Container layout (SPEC.md section 3), all integers little-endian:
 *   v45: as v44 with coded audio payload v19 (entropy
 *            mode 20, extended header, pc-to-11 adaptive
 *            contexts over the existing adaptive
 *            sub-modes, src/audio.h) exact-chosen per
 *            frame against payload v18.
 *   v44: as v43 with coded audio payload v18 (entropy
 *            mode 19 segmented FIR weighted coupling,
 *            src/audio.h) exact-chosen per frame against
 *            payload v17.
 *   v43: as v42 with coded audio payload v17 (entropy
 *            mode 18 FIR weighted coupling, src/audio.h)
 *            exact-chosen per frame against payload v16.
 *   v42: as v41 with coded audio payload v16 (entropy
 *            mode 17 fine-gain weighted coupling,
 *            src/audio.h) exact-chosen per frame against
 *            payload v15.
 *   v41: as v40 with coded audio payload v15 (entropy
 *            mode 16 pitch segment/lag variants, src/audio.h)
 *            exact-chosen per frame against payload v14.
 *   v40: packed v24 framing for every video type, written
 *            only for streams with audio: v25 payload codec
 *            for 8-bit RGB (as v32), v3 payload codec for
 *            HDR/alpha (as v31), coded audio payload v14
 *            (entropy modes 14 segmented pitch-adaptive
 *            and 15 weighted coupling, src/audio.h)
 *            exact-chosen per frame against payload v13.
 *            Video-only streams stay v32 (8-bit RGB) / v3
 *            (HDR/alpha), byte-identical to v0.58.
 *   v39: as v40 with coded audio payload v13 (entropy
 *            mode 13 3-tap pitch-adaptive) exact-chosen
 *            per frame.
 *   v38: as v39 with coded audio payload v12 (entropy
 *            mode 12 pitch-adaptive) exact-chosen
 *            per frame.
 *   v37: as v38 with coded audio payload v11 (entropy
 *            mode 11 segmented-adaptive) exact-chosen
 *            per frame.
 *   v36: as v37 with coded audio payload v10 (entropy
 *            modes 9/10: encoder-pool variant of modes
 *            7/8 with shifted-stream standard candidates)
 *            exact-chosen per frame.
 *   v35: as v36 with coded audio payload v9 (entropy
 *            mode 8: mode 4 contexts on
 *            wasted-bits-shifted samples) exact-chosen
 *            per frame.
 *   v34: as v35 with coded audio payload v8 (entropy
 *            mode 7 wasted-bits-shifted adaptive
 *            arithmetic) exact-chosen per frame.
 *   v33: as v34 with coded audio payload v7 (entropy
 *            mode 6 segmented Rice) exact-chosen per frame.
 *   v32: packed v24 framing, v25 payload codec for 8-bit
 *            RGB (exact-chosen adaptive-arithmetic flag
 *            and/or sign streams), coded audio payload v6
 *            as v31 when audio is present. Written for
 *            every 8-bit RGB stream; HDR/alpha keep v31
 *            with audio / v3 video-only.
 *   v31: packed v24 framing for every video type, written
 *            only for streams with audio: v24 payload codec
 *            for 8-bit RGB, v3 payload codec for HDR/alpha,
 *            coded audio payload v6 (entropy mode 5,
 *            src/audio.h) exact-chosen per frame. Video-only
 *            streams stay v30 (8-bit RGB) / v3 (HDR/alpha),
 *            byte-identical to v0.55.
 *   v30: packed v24 framing, v24 payload codec for 8-bit
 *            RGB (exact-chosen adaptive-arithmetic sign
 *            stream), coded audio payload v5 as v29.
 *            Written for every 8-bit RGB stream; HDR/alpha
 *            keep v29 with audio / v3 video-only.
 *   v29: as v28, plus coded audio payload v5 (src/audio.h).
 *            Written only when the stream has audio, so
 *            video-only files stay byte-identical v25/v3.
 *   v28: as v27, plus coded audio payload v4 (src/audio.h).
 *            Written only when the stream has audio, so
 *            video-only files stay byte-identical v25/v3.
 *   v27: as v26, plus coded audio payload v3 (src/audio.h).
 *   v26: packed v24 framing for every video type (HDR/alpha
 *            included; their payload stays the v3 codec),
 *            coded audio frames as v25 plus payload v2
 *            (src/audio.h). Written only when the stream has
 *            audio (zvx_write_header_ex / zvxenc), so
 *            video-only files stay byte-identical v25/v3.
 *   v25: v24 plus coded audio frames: an audio frame with an
 *            explicit frame number whose bit 31 is set carries
 *            a coded payload (src/audio.h); low 31 bits are
 *            the frame number. PCM audio and all video frames
 *            are byte-identical to v24.
 *   v24 header: "ZVX1" u8 version u8 flags (bit 0 = audio;
 *            other bits reserved, zero)
 *   v24 video:  uvarint w/h/fps_num/fps_den, u8 packed
 *            (bits 0..1 color, 2..3 depth index 8/10/12/16,
 *            4..5 transfer, 6 alpha, 7 reserved zero)
 *   v24 audio:  uvarint sample_rate, u8 packed (bits 0..5
 *            channels-1, 63 = escape + uvarint channels,
 *            bit 6 = 24-bit, bit 7 reserved zero)
 *   v24 frame:  uvarint (payload_len << 2) | tag (bit 0 =
 *            audio, bit 1 = explicit [uvarint frame_no])
 *   header (<= v23): "ZVX1" u8 version u8 flags
 *            u16 header_size (= 8)
 *   video (<= v23): u32 w u32 h u32 fps_num u32 fps_den
 *            u8 color u8 bit_depth u8 transfer u8 has_alpha
 *            u32 reserved
 *   audio (<= v23): u32 sample_rate u16 channels u8 bits
 *            u8 reserved
 *   frame (v23): u8 tag ('V'/'A' implicit frame_no, 'v'/'a'
 *            explicit) [uvarint frame_no] uvarint payload_len
 *   frame (<= v22): u8 type u8 flags u32 frame_no
 *            u32 payload_len u16 reserved
 */
#define ZVX_HEADER_LEN 8
#define ZVX_VIDEO_DESC_LEN 24
#define ZVX_AUDIO_DESC_LEN 8
#define ZVX_FRAME_HEADER_LEN 12

#define ZVX_FLAG_HAS_AUDIO 0x01
#define ZVX_FLAG_HAS_ALPHA 0x02
#define ZVX_FLAG_HAS_INDEX 0x04

#define ZVX_FRAME_VIDEO 'V'
#define ZVX_FRAME_AUDIO 'A'

/* Largest single frame payload the container reader accepts (512 MiB). */
#define ZVX_MAX_PAYLOAD (512u * 1024u * 1024u)

const char *zvx_version_string(void)
{
    /* Built from the ZVX_VERSION_* macros in zvx.h, so the string
     * can never drift from the header version again. */
    static char buf[16];
    if (buf[0] == '\0')
        snprintf(buf, sizeof(buf), "%d.%d.%d",
                 ZVX_VERSION_MAJOR, ZVX_VERSION_MINOR,
                 ZVX_VERSION_PATCH);
    return buf;
}

int zvx_check_magic(const uint8_t *data, size_t len)
{
    if (data == NULL || len < ZVX_MAGIC_LEN)
        return ZVX_ERR_BAD_PARAM;
    if (memcmp(data, ZVX_MAGIC, ZVX_MAGIC_LEN) != 0)
        return ZVX_ERR_BAD_MAGIC;
    return ZVX_OK;
}

/* --- little-endian helpers --- */

static void write_u16le(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v & 0xffu);
    p[1] = (uint8_t)((v >> 8) & 0xffu);
}

static void write_u32le(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v & 0xffu);
    p[1] = (uint8_t)((v >> 8) & 0xffu);
    p[2] = (uint8_t)((v >> 16) & 0xffu);
    p[3] = (uint8_t)((v >> 24) & 0xffu);
}

static uint16_t read_u16le(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t read_u32le(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static int write_all(FILE *f, const uint8_t *buf, size_t len)
{
    return (f == NULL || fwrite(buf, 1, len, f) != len) ? ZVX_ERR_IO
                                                       : ZVX_OK;
}

static int read_all(FILE *f, uint8_t *buf, size_t len)
{
    if (f == NULL)
        return ZVX_ERR_IO;
    if (fread(buf, 1, len, f) != len)
        return feof(f) ? ZVX_ERR_EOF : ZVX_ERR_IO;
    return ZVX_OK;
}

/* --- encoder / decoder contexts --- */

struct zvx_encoder {
    zvx_video_info video;
    zvx_audio_info audio;
    int has_audio;
    uint8_t *prev;      /* previous frame, packed RGB24 (v2) */
    int have_prev;
    uint16_t *prev_planes[4]; /* previous frame, planar (v3) */
    int have_prev_planes;
    zvx_codec25_ent_state ent_state; /* v0.27 mode hint */
};

struct zvx_decoder {
    uint8_t *ref;       /* last decoded frame, packed RGB24 (v2) */
    uint32_t ref_w, ref_h;
    int have_ref;
    uint16_t *ref_planes[4]; /* last decoded frame, planar (v3) */
    uint32_t ref_planes_w, ref_planes_h;
    int have_ref_planes;
    int container_version; /* 1..45, default ZVX_CONTAINER_VERSION */
    int video_bit_depth;   /* from zvx_decoder_set_video_info */
    int video_has_alpha;
    int have_video_info;
};

/* Free a planar reference and null the pointers. */
static void free_planes(uint16_t *planes[4])
{
    int i;
    for (i = 0; i < 4; i++) {
        free(planes[i]);
        planes[i] = NULL;
    }
}

/* Allocate planar reference storage (stride = width), freeing any
 * previous one. Returns 0 on success, -1 on allocation failure. */
static int alloc_planes(uint16_t *planes[4], uint32_t w, uint32_t h,
                        int has_alpha)
{
    int i, nch = has_alpha ? 4 : 3;

    free_planes(planes);
    for (i = 0; i < nch; i++) {
        planes[i] = (uint16_t *)malloc((size_t)w * h * sizeof(uint16_t));
        if (planes[i] == NULL) {
            free_planes(planes);
            return -1;
        }
    }
    return 0;
}

static int video_info_valid(const zvx_video_info *video)
{
    if (video == NULL || video->width == 0 || video->height == 0)
        return 0;
    if (video->width > 16384 || video->height > 16384)
        return 0;
    if ((uint64_t)video->width * video->height > 268435456ull)
        return 0;
    if (video->fps_den == 0)
        return 0;
    if (video->bit_depth != 8 && video->bit_depth != 10 &&
        video->bit_depth != 12 && video->bit_depth != 16)
        return 0;
    return 1;
}

zvx_encoder *zvx_encoder_create(const zvx_video_info *video,
                                const zvx_audio_info *audio)
{
    zvx_encoder *enc;
    if (!video_info_valid(video))
        return NULL;
    enc = (zvx_encoder *)calloc(1, sizeof(*enc));
    if (enc == NULL)
        return NULL;
    enc->video = *video;
    enc->ent_state.mode = -1;
    /* v0.59: speculate the sign skip on the first frame
     * too (hint 2 = retry state); the provable bound or
     * the unskipped redo keeps the bytes identical, and a
     * failed proof backs off as usual. */
    enc->ent_state.sign_ad_hint = 2;
    enc->ent_state.flag_ad_hint = 0;
    if (audio != NULL) {
        if (audio->sample_rate == 0 || audio->channels == 0 ||
            (audio->bits_per_sample != 16 &&
             audio->bits_per_sample != 24)) {
            free(enc);
            return NULL;
        }
        enc->audio = *audio;
        enc->has_audio = 1;
    }
    return enc;
}

void zvx_encoder_destroy(zvx_encoder *enc)
{
    if (enc == NULL)
        return;
    free(enc->prev);
    free_planes(enc->prev_planes);
    free(enc);
}

zvx_decoder *zvx_decoder_create(void)
{
    zvx_decoder *dec = (zvx_decoder *)calloc(1, sizeof(zvx_decoder));
    if (dec != NULL)
        dec->container_version = ZVX_CONTAINER_VERSION;
    return dec;
}

void zvx_decoder_destroy(zvx_decoder *dec)
{
    if (dec == NULL)
        return;
    free(dec->ref);
    free_planes(dec->ref_planes);
    free(dec);
}

void zvx_decoder_set_container_version(zvx_decoder *dec, int version)
{
    if (dec == NULL)
        return;
    if (version >= 1 && version <= 45)
        dec->container_version = version;
}

void zvx_decoder_set_video_info(zvx_decoder *dec,
                                const zvx_video_info *video)
{
    if (dec == NULL || video == NULL)
        return;
    dec->video_bit_depth = video->bit_depth;
    dec->video_has_alpha = video->has_alpha ? 1 : 0;
    dec->have_video_info = 1;
}

/* --- frame encode / decode --- */

size_t zvx_encode_frame_max_size(const zvx_video_info *video)
{
    if (!video_info_valid(video))
        return 0;
    if (video->bit_depth == 8 && !video->has_alpha)
        return zvx_codec25_max_size(video->width, video->height);
    return zvx_codec3_max_size(video->width, video->height,
                               video->has_alpha);
}

/* Pack planar 16-bit planes into packed RGB24 (low byte of
 * each sample), and the inverse unpack. SSSE3 shuffle
 * versions (v0.31 speed, runtime-dispatched; the scalar
 * loops remain the fallback and handle the <16-pixel row
 * tail): 16 pixels at a time, pshufb deinterleave /
 * interleave. Same bytes as the scalar loops for every
 * input (pack masks to the low byte via packus after an
 * AND with 0xff, exactly the scalar & 0xff). */
#if ZVX_HAVE_SSSE3_RT
static __attribute__((target("ssse3"))) void
unpack_row_ssse3(const uint8_t *src, uint16_t *dst0,
                 uint16_t *dst1, uint16_t *dst2, uint32_t w)
{
    static const int8_t sh[3][3][16] = {
        { { 0, 3, 6, 9, 12, 15, -1, -1, -1, -1, -1, -1, -1,
            -1, -1, -1 },
          { -1, -1, -1, -1, -1, -1, 2, 5, 8, 11, 14, -1, -1,
            -1, -1, -1 },
          { -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, 1, 4,
            7, 10, 13 } },
        { { 1, 4, 7, 10, 13, -1, -1, -1, -1, -1, -1, -1, -1,
            -1, -1, -1 },
          { -1, -1, -1, -1, -1, 0, 3, 6, 9, 12, 15, -1, -1,
            -1, -1, -1 },
          { -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, 2, 5,
            8, 11, 14 } },
        { { 2, 5, 8, 11, 14, -1, -1, -1, -1, -1, -1, -1, -1,
            -1, -1, -1 },
          { -1, -1, -1, -1, -1, 1, 4, 7, 10, 13, -1, -1, -1,
            -1, -1, -1 },
          { -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, 0, 3, 6,
            9, 12, 15 } }
    };
    uint32_t x;
    __m128i zero = _mm_setzero_si128();
    for (x = 0; x + 16 <= w; x += 16) {
        const uint8_t *sp = src + (size_t)x * 3;
        __m128i r0 = _mm_loadu_si128((const __m128i *)sp);
        __m128i r1 = _mm_loadu_si128((const __m128i *)(sp + 16));
        __m128i r2 = _mm_loadu_si128((const __m128i *)(sp + 32));
        uint16_t *dst[3] = { dst0 + x, dst1 + x, dst2 + x };
        int ch;
        for (ch = 0; ch < 3; ch++) {
            __m128i v = _mm_or_si128(
                _mm_shuffle_epi8(
                    r0, _mm_loadu_si128(
                            (const __m128i *)sh[ch][0])),
                _mm_or_si128(
                    _mm_shuffle_epi8(
                        r1, _mm_loadu_si128(
                                (const __m128i *)sh[ch][1])),
                    _mm_shuffle_epi8(
                        r2, _mm_loadu_si128(
                                (const __m128i *)sh[ch][2]))));
            _mm_storeu_si128((__m128i *)dst[ch],
                             _mm_unpacklo_epi8(v, zero));
            _mm_storeu_si128((__m128i *)(dst[ch] + 8),
                             _mm_unpackhi_epi8(v, zero));
        }
    }
}
static __attribute__((target("ssse3"))) void
pack_row_ssse3(const uint16_t *src0, const uint16_t *src1,
               const uint16_t *src2, uint8_t *dst, uint32_t w)
{
    static const int8_t sh[3][3][16] = {
        { { 0, -1, -1, 1, -1, -1, 2, -1, -1, 3, -1, -1, 4,
            -1, -1, 5 },
          { -1, 0, -1, -1, 1, -1, -1, 2, -1, -1, 3, -1, -1,
            4, -1, -1 },
          { -1, -1, 0, -1, -1, 1, -1, -1, 2, -1, -1, 3, -1,
            -1, 4, -1 } },
        { { -1, -1, 6, -1, -1, 7, -1, -1, 8, -1, -1, 9, -1,
            -1, 10, -1 },
          { 5, -1, -1, 6, -1, -1, 7, -1, -1, 8, -1, -1, 9,
            -1, -1, 10 },
          { -1, 5, -1, -1, 6, -1, -1, 7, -1, -1, 8, -1, -1,
            9, -1, -1 } },
        { { -1, 11, -1, -1, 12, -1, -1, 13, -1, -1, 14, -1,
            -1, 15, -1, -1 },
          { -1, -1, 11, -1, -1, 12, -1, -1, 13, -1, -1, 14,
            -1, -1, 15, -1 },
          { 10, -1, -1, 11, -1, -1, 12, -1, -1, 13, -1, -1,
            14, -1, -1, 15 } }
    };
    uint32_t x;
    __m128i mask = _mm_set1_epi16(0xff);
    for (x = 0; x + 16 <= w; x += 16) {
        const uint16_t *src[3] = { src0 + x, src1 + x,
                                   src2 + x };
        __m128i v[3];
        int ch, reg;
        for (ch = 0; ch < 3; ch++) {
            __m128i lo = _mm_and_si128(
                _mm_loadu_si128((const __m128i *)src[ch]),
                mask);
            __m128i hi = _mm_and_si128(
                _mm_loadu_si128(
                    (const __m128i *)(src[ch] + 8)),
                mask);
            v[ch] = _mm_packus_epi16(lo, hi);
        }
        for (reg = 0; reg < 3; reg++) {
            __m128i out = _mm_or_si128(
                _mm_shuffle_epi8(
                    v[0], _mm_loadu_si128(
                              (const __m128i *)sh[reg][0])),
                _mm_or_si128(
                    _mm_shuffle_epi8(
                        v[1], _mm_loadu_si128(
                                  (const __m128i *)sh[reg][1])),
                    _mm_shuffle_epi8(
                        v[2], _mm_loadu_si128(
                                  (const __m128i *)sh[reg][2]))));
            _mm_storeu_si128(
                (__m128i *)(dst + (size_t)x * 3 + 16 * reg),
                out);
        }
    }
}
#endif /* ZVX_HAVE_SSSE3_RT */

static uint8_t *pack_frame(const zvx_frame *frame, uint32_t w,
                           uint32_t h)
{
    uint8_t *packed = (uint8_t *)malloc((size_t)w * h * 3);
    uint32_t x, y, x0 = 0;

    if (packed == NULL)
        return NULL;
#if ZVX_HAVE_SSSE3_RT
    if (__builtin_cpu_supports("ssse3"))
        x0 = w & ~15u;
#endif
    for (y = 0; y < h; y++) {
#if ZVX_HAVE_SSSE3_RT
        if (x0 != 0)
            pack_row_ssse3(
                frame->planes[0] +
                    (size_t)y * frame->stride[0],
                frame->planes[1] +
                    (size_t)y * frame->stride[1],
                frame->planes[2] +
                    (size_t)y * frame->stride[2],
                packed + (size_t)y * w * 3, w);
#endif
        for (x = x0; x < w; x++) {
            size_t dst = ((size_t)y * w + x) * 3;
            packed[dst + 0] =
                (uint8_t)(frame->planes[0][(size_t)y * frame->stride[0] + x] & 0xffu);
            packed[dst + 1] =
                (uint8_t)(frame->planes[1][(size_t)y * frame->stride[1] + x] & 0xffu);
            packed[dst + 2] =
                (uint8_t)(frame->planes[2][(size_t)y * frame->stride[2] + x] & 0xffu);
        }
    }
    return packed;
}

/* Unpack packed RGB24 into planar 16-bit planes. */
static void unpack_frame(const uint8_t *packed, zvx_frame *frame,
                         uint32_t w, uint32_t h)
{
    uint32_t x, y, x0 = 0;

#if ZVX_HAVE_SSSE3_RT
    if (__builtin_cpu_supports("ssse3"))
        x0 = w & ~15u;
#endif
    for (y = 0; y < h; y++) {
#if ZVX_HAVE_SSSE3_RT
        if (x0 != 0)
            unpack_row_ssse3(
                packed + (size_t)y * w * 3,
                frame->planes[0] +
                    (size_t)y * frame->stride[0],
                frame->planes[1] +
                    (size_t)y * frame->stride[1],
                frame->planes[2] +
                    (size_t)y * frame->stride[2],
                w);
#endif
        for (x = x0; x < w; x++) {
            size_t src = ((size_t)y * w + x) * 3;
            frame->planes[0][(size_t)y * frame->stride[0] + x] = packed[src + 0];
            frame->planes[1][(size_t)y * frame->stride[1] + x] = packed[src + 1];
            frame->planes[2][(size_t)y * frame->stride[2] + x] = packed[src + 2];
        }
    }
}

static int encode_frame_v23(zvx_encoder *enc, const zvx_frame *frame,
                           int keyframe, uint8_t *out, size_t out_cap,
                           size_t *out_len);
static int encode_frame_v3(zvx_encoder *enc, const zvx_frame *frame,
                           int keyframe, uint8_t *out, size_t out_cap,
                           size_t *out_len);

static int encode_frame_inner(zvx_encoder *enc, const zvx_frame *frame,
                              int keyframe, uint8_t *out, size_t out_cap,
                              size_t *out_len)
{
    uint32_t w, h;

    if (enc == NULL || frame == NULL || out == NULL || out_len == NULL)
        return ZVX_ERR_BAD_PARAM;
    /* RGB only (YCbCr still rejected); any bit depth. */
    if (enc->video.color != ZVX_COLOR_RGB)
        return ZVX_ERR_BAD_PARAM;
    w = enc->video.width;
    h = enc->video.height;
    if (frame->width != w || frame->height != h)
        return ZVX_ERR_BAD_PARAM;
    if (frame->planes[0] == NULL || frame->planes[1] == NULL ||
        frame->planes[2] == NULL)
        return ZVX_ERR_BAD_PARAM;
    if (enc->video.has_alpha && frame->planes[3] == NULL)
        return ZVX_ERR_BAD_PARAM;
    if (frame->stride[0] < w || frame->stride[1] < w ||
        frame->stride[2] < w)
        return ZVX_ERR_BAD_PARAM;
    if (enc->video.has_alpha && frame->stride[3] < w)
        return ZVX_ERR_BAD_PARAM;
    /* Reject out-of-range samples: the codecs index tables
     * by sample/residual value, so a sample >= 2^bit_depth
     * (e.g. >1023 at 10-bit) would read/write out of bounds. */
    if (enc->video.bit_depth < 16) {
        uint32_t limit = 1u << enc->video.bit_depth;
        int nch = enc->video.has_alpha ? 4 : 3, c;
        for (c = 0; c < nch; c++) {
            uint32_t x, y;
            for (y = 0; y < h; y++) {
                const uint16_t *row =
                    frame->planes[c] + (size_t)y * frame->stride[c];
                for (x = 0; x < w; x++)
                    if (row[x] >= limit)
                        return ZVX_ERR_BAD_PARAM;
            }
        }
    }

    if (enc->video.bit_depth == 8 && !enc->video.has_alpha)
        return encode_frame_v23(enc, frame, keyframe, out, out_cap,
                               out_len);
    return encode_frame_v3(enc, frame, keyframe, out, out_cap, out_len);
}

/* 8-bit RGB, no alpha: v21 codec (per-frame transform
 * policy decision + MED/gradient-branch prediction +
 * frame-pooled packed-bitstream frequency tables,
 * per-frame exact-costed choice between the
 * 60/234-context structure and the flag/magnitude/sign/
 * tail structure (per-stream context schemes and table
 * quantization chosen by exact costing, signalled in a
 * scheme/quant field), interleaved 4-state rANS, entropy
 * mode decision, bit-packed mode/MV section, mode-shift
 * intra bias, codec21.c). The packed-RGB24
 * reference handling is the same as the old v2 path; only the
 * frame codec changed. */
static int encode_frame_v23(zvx_encoder *enc, const zvx_frame *frame,
                           int keyframe, uint8_t *out, size_t out_cap,
                           size_t *out_len)
{
    uint8_t *packed;
    uint32_t w = enc->video.width, h = enc->video.height;
    size_t need, got;

    need = zvx_codec25_max_size(w, h);
    if (need == 0 || out_cap < need)
        return ZVX_ERR_BUFFER;

    packed = pack_frame(frame, w, h);
    if (packed == NULL)
        return ZVX_ERR_IO;
    got = zvx_codec25_encode_frame_hint(packed,
                                  keyframe ? NULL
                                           : (enc->have_prev ? enc->prev
                                                             : NULL),
                                  keyframe || !enc->have_prev, w, h,
                                  out, out_cap, &enc->ent_state);
    if (got == 0) {
        free(packed);
        return ZVX_ERR_BUFFER;
    }
    /* Keep this frame as the reference for the next one. The codec
     * is lossless, so the packed source is exactly what the
     * decoder reconstructs. */
    if (enc->prev == NULL) {
        enc->prev = (uint8_t *)malloc((size_t)w * h * 3);
        if (enc->prev == NULL) {
            free(packed);
            return ZVX_ERR_IO;
        }
    }
    memcpy(enc->prev, packed, (size_t)w * h * 3);
    enc->have_prev = 1;
    free(packed);
    *out_len = got;
    return ZVX_OK;
}

/* HDR (10/12/16-bit) or alpha: v3 codec (planar, codec3.c). */
static int encode_frame_v3(zvx_encoder *enc, const zvx_frame *frame,
                           int keyframe, uint8_t *out, size_t out_cap,
                           size_t *out_len)
{
    uint32_t w = enc->video.width, h = enc->video.height;
    uint32_t strides[4];
    const uint16_t *planes[4];
    size_t need, got;
    int i, nch = enc->video.has_alpha ? 4 : 3;

    need = zvx_codec3_max_size(w, h, enc->video.has_alpha);
    if (need == 0 || out_cap < need)
        return ZVX_ERR_BUFFER;
    for (i = 0; i < 4; i++) {
        strides[i] = (uint32_t)frame->stride[i];
        planes[i] = frame->planes[i];
    }
    got = zvx_codec3_encode_frame(
        planes, strides,
        (keyframe || !enc->have_prev_planes) ? NULL
                                            : (const uint16_t **)
                                                  enc->prev_planes,
        keyframe || !enc->have_prev_planes, w, h,
        enc->video.bit_depth, enc->video.has_alpha, out, out_cap);
    if (got == 0)
        return ZVX_ERR_BUFFER;
    /* Keep this frame as the reference for the next one. */
    if (!enc->have_prev_planes ||
        enc->prev_planes[0] == NULL) {
        if (alloc_planes(enc->prev_planes, w, h,
                         enc->video.has_alpha) != 0)
            return ZVX_ERR_IO;
    }
    for (i = 0; i < nch; i++) {
        uint32_t y;
        for (y = 0; y < h; y++) {
            memcpy(enc->prev_planes[i] + (size_t)y * w,
                   frame->planes[i] + (size_t)y * frame->stride[i],
                   (size_t)w * sizeof(uint16_t));
        }
    }
    enc->have_prev_planes = 1;
    *out_len = got;
    return ZVX_OK;
}

int zvx_encode_frame(zvx_encoder *enc, const zvx_frame *frame,
                     uint8_t *out, size_t out_cap, size_t *out_len)
{
    return encode_frame_inner(enc, frame, 0, out, out_cap, out_len);
}

int zvx_encode_keyframe(zvx_encoder *enc, const zvx_frame *frame,
                        uint8_t *out, size_t out_cap, size_t *out_len)
{
    return encode_frame_inner(enc, frame, 1, out, out_cap, out_len);
}

static int decode_frame_v1(zvx_decoder *dec, const uint8_t *data,
                           size_t len, zvx_frame *frame);
static int decode_frame_v2(zvx_decoder *dec, const uint8_t *data,
                           size_t len, zvx_frame *frame);
static int decode_frame_v3(zvx_decoder *dec, const uint8_t *data,
                           size_t len, zvx_frame *frame);
static int decode_frame_v4(zvx_decoder *dec, const uint8_t *data,
                           size_t len, zvx_frame *frame);
static int decode_frame_v5(zvx_decoder *dec, const uint8_t *data,
                           size_t len, zvx_frame *frame);
static int decode_frame_v6(zvx_decoder *dec, const uint8_t *data,
                           size_t len, zvx_frame *frame);
static int decode_frame_v7(zvx_decoder *dec, const uint8_t *data,
                           size_t len, zvx_frame *frame);
static int decode_frame_v8(zvx_decoder *dec, const uint8_t *data,
                           size_t len, zvx_frame *frame);
static int decode_frame_v9(zvx_decoder *dec, const uint8_t *data,
                           size_t len, zvx_frame *frame);
static int decode_frame_v10(zvx_decoder *dec, const uint8_t *data,
                            size_t len, zvx_frame *frame);
static int decode_frame_v11(zvx_decoder *dec, const uint8_t *data,
                            size_t len, zvx_frame *frame);
static int decode_frame_v12(zvx_decoder *dec, const uint8_t *data,
                            size_t len, zvx_frame *frame);
static int decode_frame_v13(zvx_decoder *dec, const uint8_t *data,
                            size_t len, zvx_frame *frame);
static int decode_frame_v23(zvx_decoder *dec, const uint8_t *data,
                           size_t len, zvx_frame *frame);
static int decode_frame_v22(zvx_decoder *dec, const uint8_t *data,
                           size_t len, zvx_frame *frame);
static int decode_frame_v21(zvx_decoder *dec, const uint8_t *data,
                           size_t len, zvx_frame *frame);
static int decode_frame_v20(zvx_decoder *dec, const uint8_t *data,
                           size_t len, zvx_frame *frame);
static int decode_frame_v19(zvx_decoder *dec, const uint8_t *data,
                           size_t len, zvx_frame *frame);
static int decode_frame_v18(zvx_decoder *dec, const uint8_t *data,
                           size_t len, zvx_frame *frame);
static int decode_frame_v17(zvx_decoder *dec, const uint8_t *data,
                           size_t len, zvx_frame *frame);
static int decode_frame_v16(zvx_decoder *dec, const uint8_t *data,
                           size_t len, zvx_frame *frame);
static int decode_frame_v15(zvx_decoder *dec, const uint8_t *data,
                           size_t len, zvx_frame *frame);
static int decode_frame_v14(zvx_decoder *dec, const uint8_t *data,
                            size_t len, zvx_frame *frame);
static int decode_frame_v24(zvx_decoder *dec, const uint8_t *data,
                            size_t len, zvx_frame *frame);
static int decode_frame_v25(zvx_decoder *dec, const uint8_t *data,
                            size_t len, zvx_frame *frame);

int zvx_decode_frame(zvx_decoder *dec, const uint8_t *data, size_t len,
                     zvx_frame *frame)
{
    uint32_t w, h;

    if (dec == NULL || data == NULL || frame == NULL)
        return ZVX_ERR_BAD_PARAM;
    w = frame->width;
    h = frame->height;
    if (w == 0 || h == 0 || w > 16384 || h > 16384)
        return ZVX_ERR_BAD_PARAM;
    if (frame->planes[0] == NULL || frame->planes[1] == NULL ||
        frame->planes[2] == NULL)
        return ZVX_ERR_BAD_PARAM;
    if (frame->stride[0] < w || frame->stride[1] < w ||
        frame->stride[2] < w)
        return ZVX_ERR_BAD_PARAM;

    if (dec->container_version == 1)
        return decode_frame_v1(dec, data, len, frame);
    if (dec->container_version == 2)
        return decode_frame_v2(dec, data, len, frame);
    if (dec->container_version == 4)
        return decode_frame_v4(dec, data, len, frame);
    if (dec->container_version == 5)
        return decode_frame_v5(dec, data, len, frame);
    if (dec->container_version == 6)
        return decode_frame_v6(dec, data, len, frame);
    if (dec->container_version == 7)
        return decode_frame_v7(dec, data, len, frame);
    if (dec->container_version == 8)
        return decode_frame_v8(dec, data, len, frame);
    if (dec->container_version == 9)
        return decode_frame_v9(dec, data, len, frame);
    if (dec->container_version == 10)
        return decode_frame_v10(dec, data, len, frame);
    if (dec->container_version == 11)
        return decode_frame_v11(dec, data, len, frame);
    if (dec->container_version == 12)
        return decode_frame_v12(dec, data, len, frame);
    if (dec->container_version == 13)
        return decode_frame_v13(dec, data, len, frame);
    if (dec->container_version == 33 ||
        dec->container_version == 34 ||
        dec->container_version == 35 ||
        dec->container_version == 36 ||
        dec->container_version == 37 ||
        dec->container_version == 38 ||
        dec->container_version == 39 ||
        dec->container_version == 40 ||
        dec->container_version == 41 ||
        dec->container_version == 42 ||
        dec->container_version == 43 ||
        dec->container_version == 44 ||
        dec->container_version == 45) {
        /* v33-v45 carry every video type: v25 payload codec
         * for 8-bit RGB (as v32), v3 payload codec for
         * HDR/alpha (as v31, selected from the stream
         * descriptors / alpha plane pointer). */
        if ((dec->have_video_info &&
             (dec->video_bit_depth > 8 ||
              dec->video_has_alpha)) ||
            frame->planes[3] != NULL)
            return decode_frame_v3(dec, data, len, frame);
        return decode_frame_v25(dec, data, len, frame);
    }
    if (dec->container_version == 32) {
        /* v32 is 8-bit RGB only (v25 payload codec:
         * adaptive flag/sign streams); HDR/alpha in v32
         * is corrupt, as in v30. */
        if ((dec->have_video_info &&
             (dec->video_bit_depth > 8 ||
              dec->video_has_alpha)) ||
            frame->planes[3] != NULL)
            return ZVX_ERR_CORRUPT;
        return decode_frame_v25(dec, data, len, frame);
    }
    if (dec->container_version >= 26 &&
        dec->container_version <= 31 && dec->have_video_info &&
        (dec->video_bit_depth > 8 || dec->video_has_alpha))
        /* v26-v31 HDR/alpha payloads are the v3 codec
         * (v33-v45 handled above)
         * (selected here from the stream descriptors the
         * caller supplied); v30 never carries HDR/alpha. */
        return decode_frame_v3(dec, data, len, frame);
    if (dec->container_version == 30 ||
        dec->container_version == 31) {
        /* v30/v31 8-bit RGB payloads are the v24 codec
         * (adaptive sign stream). A v31 alpha payload is
         * the v3 codec; without video info the alpha plane
         * pointer is the tell. HDR v31 without video info
         * cannot be told apart here -- callers decoding
         * HDR must set the video info (or version 3), as
         * zvxdec does from the header descriptors. */
        if (dec->container_version == 31 &&
            frame->planes[3] != NULL)
            return decode_frame_v3(dec, data, len, frame);
        return decode_frame_v24(dec, data, len, frame);
    }
    if (dec->container_version == 24 ||
        dec->container_version == 25 ||
        dec->container_version == 26 ||
        dec->container_version == 27 ||
        dec->container_version == 28 ||
        dec->container_version == 29)
        /* v26-v29 8-bit RGB payloads are the v23 codec; their
         * HDR/alpha payloads are the v3 codec, selected by
         * setting the decoder version to 3 (zvxdec does this
         * from the header descriptors). */
        return decode_frame_v23(dec, data, len, frame);
    if (dec->container_version == 22 ||
        dec->container_version == 23)
        return decode_frame_v22(dec, data, len, frame);
    if (dec->container_version == 21)
        return decode_frame_v21(dec, data, len, frame);
    if (dec->container_version == 20)
        return decode_frame_v20(dec, data, len, frame);
    if (dec->container_version == 19)
        return decode_frame_v19(dec, data, len, frame);
    if (dec->container_version == 18)
        return decode_frame_v18(dec, data, len, frame);
    if (dec->container_version == 17)
        return decode_frame_v17(dec, data, len, frame);
    if (dec->container_version == 16)
        return decode_frame_v16(dec, data, len, frame);
    if (dec->container_version == 15)
        return decode_frame_v15(dec, data, len, frame);
    if (dec->container_version == 14)
        return decode_frame_v14(dec, data, len, frame);
    return decode_frame_v3(dec, data, len, frame);
}

/* v0.2 file: single-tile Rice payload, no reference. */
static int decode_frame_v1(zvx_decoder *dec, const uint8_t *data,
                           size_t len, zvx_frame *frame)
{
    uint8_t *packed;
    uint32_t w = frame->width, h = frame->height;
    int rc;

    (void)dec;

    packed = (uint8_t *)malloc((size_t)w * h * 3);
    if (packed == NULL)
        return ZVX_ERR_IO;
    rc = zvx_codec_decode_tile(data, len, packed, w, h);
    if (rc != 0) {
        free(packed);
        return ZVX_ERR_CORRUPT;
    }
    unpack_frame(packed, frame, w, h);
    free(packed);
    return ZVX_OK;
}

/* v0.3 file: v2 codec (packed RGB24, codec2.c). */
static int decode_frame_v2(zvx_decoder *dec, const uint8_t *data,
                           size_t len, zvx_frame *frame)
{
    uint8_t *packed;
    uint32_t w = frame->width, h = frame->height;
    int rc;

    packed = (uint8_t *)malloc((size_t)w * h * 3);
    if (packed == NULL)
        return ZVX_ERR_IO;
    rc = zvx_codec2_decode_frame(data, len,
                                 dec->have_ref ? dec->ref : NULL,
                                 packed, w, h);
    if (rc != 0) {
        free(packed);
        return ZVX_ERR_CORRUPT;
    }
    unpack_frame(packed, frame, w, h);
    /* Keep this frame as the reference for the next one. */
    if (dec->ref == NULL || dec->ref_w != w || dec->ref_h != h) {
        free(dec->ref);
        dec->ref = (uint8_t *)malloc((size_t)w * h * 3);
        if (dec->ref == NULL) {
            free(packed);
            return ZVX_ERR_IO;
        }
        dec->ref_w = w;
        dec->ref_h = h;
    }
    memcpy(dec->ref, packed, (size_t)w * h * 3);
    dec->have_ref = 1;
    free(packed);
    return ZVX_OK;
}

/* v0.8 file: v4 codec (MED + context rANS, codec4.c). Same
 * packed-RGB24 reference handling as the v2 path. */
static int decode_frame_v4(zvx_decoder *dec, const uint8_t *data,
                           size_t len, zvx_frame *frame)
{
    uint8_t *packed;
    uint32_t w = frame->width, h = frame->height;
    int rc;

    packed = (uint8_t *)malloc((size_t)w * h * 3);
    if (packed == NULL)
        return ZVX_ERR_IO;
    rc = zvx_codec4_decode_frame(data, len,
                                 dec->have_ref ? dec->ref : NULL,
                                 packed, w, h);
    if (rc != 0) {
        free(packed);
        return ZVX_ERR_CORRUPT;
    }
    unpack_frame(packed, frame, w, h);
    /* Keep this frame as the reference for the next one. */
    if (dec->ref == NULL || dec->ref_w != w || dec->ref_h != h) {
        free(dec->ref);
        dec->ref = (uint8_t *)malloc((size_t)w * h * 3);
        if (dec->ref == NULL) {
            free(packed);
            return ZVX_ERR_IO;
        }
        dec->ref_w = w;
        dec->ref_h = h;
    }
    memcpy(dec->ref, packed, (size_t)w * h * 3);
    dec->have_ref = 1;
    free(packed);
    return ZVX_OK;
}

/* v0.10 file: v5 codec (per-tile YCoCg-R + MED + context rANS,
 * codec5.c). Same packed-RGB24 reference handling as the v2 path. */
static int decode_frame_v5(zvx_decoder *dec, const uint8_t *data,
                           size_t len, zvx_frame *frame)
{
    uint8_t *packed;
    uint32_t w = frame->width, h = frame->height;
    int rc;

    packed = (uint8_t *)malloc((size_t)w * h * 3);
    if (packed == NULL)
        return ZVX_ERR_IO;
    rc = zvx_codec5_decode_frame(data, len,
                                 dec->have_ref ? dec->ref : NULL,
                                 packed, w, h);
    if (rc != 0) {
        free(packed);
        return ZVX_ERR_CORRUPT;
    }
    unpack_frame(packed, frame, w, h);
    /* Keep this frame as the reference for the next one. */
    if (dec->ref == NULL || dec->ref_w != w || dec->ref_h != h) {
        free(dec->ref);
        dec->ref = (uint8_t *)malloc((size_t)w * h * 3);
        if (dec->ref == NULL) {
            free(packed);
            return ZVX_ERR_IO;
        }
        dec->ref_w = w;
        dec->ref_h = h;
    }
    memcpy(dec->ref, packed, (size_t)w * h * 3);
    dec->have_ref = 1;
    free(packed);
    return ZVX_OK;
}

/* v0.11 file: v6 codec (24-context rANS on top of v5,
 * codec6.c). Same packed-RGB24 reference handling as the v5 path. */
static int decode_frame_v6(zvx_decoder *dec, const uint8_t *data,
                           size_t len, zvx_frame *frame)
{
    uint8_t *packed;
    uint32_t w = frame->width, h = frame->height;
    int rc;

    packed = (uint8_t *)malloc((size_t)w * h * 3);
    if (packed == NULL)
        return ZVX_ERR_IO;
    rc = zvx_codec6_decode_frame(data, len,
                                 dec->have_ref ? dec->ref : NULL,
                                 packed, w, h);
    if (rc != 0) {
        free(packed);
        return ZVX_ERR_CORRUPT;
    }
    unpack_frame(packed, frame, w, h);
    /* Keep this frame as the reference for the next one. */
    if (dec->ref == NULL || dec->ref_w != w || dec->ref_h != h) {
        free(dec->ref);
        dec->ref = (uint8_t *)malloc((size_t)w * h * 3);
        if (dec->ref == NULL) {
            free(packed);
            return ZVX_ERR_IO;
        }
        dec->ref_w = w;
        dec->ref_h = h;
    }
    memcpy(dec->ref, packed, (size_t)w * h * 3);
    dec->have_ref = 1;
    free(packed);
    return ZVX_OK;
}

/* v0.12 file: v7 codec (v6 codec with Exp-Golomb
 * bit-packed frequency tables, codec7.c). Same packed-RGB24
 * reference handling as the v6 path. */
static int decode_frame_v7(zvx_decoder *dec, const uint8_t *data,
                           size_t len, zvx_frame *frame)
{
    uint8_t *packed;
    uint32_t w = frame->width, h = frame->height;
    int rc;

    packed = (uint8_t *)malloc((size_t)w * h * 3);
    if (packed == NULL)
        return ZVX_ERR_IO;
    rc = zvx_codec7_decode_frame(data, len,
                                 dec->have_ref ? dec->ref : NULL,
                                 packed, w, h);
    if (rc != 0) {
        free(packed);
        return ZVX_ERR_CORRUPT;
    }
    unpack_frame(packed, frame, w, h);
    /* Keep this frame as the reference for the next one. */
    if (dec->ref == NULL || dec->ref_w != w || dec->ref_h != h) {
        free(dec->ref);
        dec->ref = (uint8_t *)malloc((size_t)w * h * 3);
        if (dec->ref == NULL) {
            free(packed);
            return ZVX_ERR_IO;
        }
        dec->ref_w = w;
        dec->ref_h = h;
    }
    memcpy(dec->ref, packed, (size_t)w * h * 3);
    dec->have_ref = 1;
    free(packed);
    return ZVX_OK;
}

/* v0.13 file: v8 codec (48-context rANS,
 * codec8.c). Same packed-RGB24
 * reference handling as the v6 path. */
static int decode_frame_v8(zvx_decoder *dec, const uint8_t *data,
                           size_t len, zvx_frame *frame)
{
    uint8_t *packed;
    uint32_t w = frame->width, h = frame->height;
    int rc;

    packed = (uint8_t *)malloc((size_t)w * h * 3);
    if (packed == NULL)
        return ZVX_ERR_IO;
    rc = zvx_codec8_decode_frame(data, len,
                                 dec->have_ref ? dec->ref : NULL,
                                 packed, w, h);
    if (rc != 0) {
        free(packed);
        return ZVX_ERR_CORRUPT;
    }
    unpack_frame(packed, frame, w, h);
    /* Keep this frame as the reference for the next one. */
    if (dec->ref == NULL || dec->ref_w != w || dec->ref_h != h) {
        free(dec->ref);
        dec->ref = (uint8_t *)malloc((size_t)w * h * 3);
        if (dec->ref == NULL) {
            free(packed);
            return ZVX_ERR_IO;
        }
        dec->ref_w = w;
        dec->ref_h = h;
    }
    memcpy(dec->ref, packed, (size_t)w * h * 3);
    dec->have_ref = 1;
    free(packed);
    return ZVX_OK;
}

/* v0.15 file: v9 codec (entropy mode decision +
 * bit-packed mode/MV section, codec9.c). Same packed-RGB24
 * reference handling as the v6 path. */
static int decode_frame_v9(zvx_decoder *dec, const uint8_t *data,
                           size_t len, zvx_frame *frame)
{
    uint8_t *packed;
    uint32_t w = frame->width, h = frame->height;
    int rc;

    packed = (uint8_t *)malloc((size_t)w * h * 3);
    if (packed == NULL)
        return ZVX_ERR_IO;
    rc = zvx_codec9_decode_frame(data, len,
                                 dec->have_ref ? dec->ref : NULL,
                                 packed, w, h);
    if (rc != 0) {
        free(packed);
        return ZVX_ERR_CORRUPT;
    }
    unpack_frame(packed, frame, w, h);
    /* Keep this frame as the reference for the next one. */
    if (dec->ref == NULL || dec->ref_w != w || dec->ref_h != h) {
        free(dec->ref);
        dec->ref = (uint8_t *)malloc((size_t)w * h * 3);
        if (dec->ref == NULL) {
            free(packed);
            return ZVX_ERR_IO;
        }
        dec->ref_w = w;
        dec->ref_h = h;
    }
    memcpy(dec->ref, packed, (size_t)w * h * 3);
    dec->have_ref = 1;
    free(packed);
    return ZVX_OK;
}

/* v0.16 file: v10 codec (60-context rANS + mode-shift intra
 * bias, codec10.c). Same packed-RGB24 reference handling as
 * the v6 path. */
static int decode_frame_v10(zvx_decoder *dec, const uint8_t *data,
                            size_t len, zvx_frame *frame)
{
    uint8_t *packed;
    uint32_t w = frame->width, h = frame->height;
    int rc;

    packed = (uint8_t *)malloc((size_t)w * h * 3);
    if (packed == NULL)
        return ZVX_ERR_IO;
    rc = zvx_codec10_decode_frame(data, len,
                                  dec->have_ref ? dec->ref : NULL,
                                  packed, w, h);
    if (rc != 0) {
        free(packed);
        return ZVX_ERR_CORRUPT;
    }
    unpack_frame(packed, frame, w, h);
    /* Keep this frame as the reference for the next one. */
    if (dec->ref == NULL || dec->ref_w != w || dec->ref_h != h) {
        free(dec->ref);
        dec->ref = (uint8_t *)malloc((size_t)w * h * 3);
        if (dec->ref == NULL) {
            free(packed);
            return ZVX_ERR_IO;
        }
        dec->ref_w = w;
        dec->ref_h = h;
    }
    memcpy(dec->ref, packed, (size_t)w * h * 3);
    dec->have_ref = 1;
    free(packed);
    return ZVX_OK;
}

/* v0.18 file: v11 codec (frame-pooled tables, 60/234-context
 * scheme choice, four per-tile transforms, codec11.c). Same
 * packed-RGB24 reference handling as the v6 path. */
static int decode_frame_v11(zvx_decoder *dec, const uint8_t *data,
                            size_t len, zvx_frame *frame)
{
    uint8_t *packed;
    uint32_t w = frame->width, h = frame->height;
    int rc;

    packed = (uint8_t *)malloc((size_t)w * h * 3);
    if (packed == NULL)
        return ZVX_ERR_IO;
    rc = zvx_codec11_decode_frame(data, len,
                                  dec->have_ref ? dec->ref : NULL,
                                  packed, w, h);
    if (rc != 0) {
        free(packed);
        return ZVX_ERR_CORRUPT;
    }
    unpack_frame(packed, frame, w, h);
    /* Keep this frame as the reference for the next one. */
    if (dec->ref == NULL || dec->ref_w != w || dec->ref_h != h) {
        free(dec->ref);
        dec->ref = (uint8_t *)malloc((size_t)w * h * 3);
        if (dec->ref == NULL) {
            free(packed);
            return ZVX_ERR_IO;
        }
        dec->ref_w = w;
        dec->ref_h = h;
    }
    memcpy(dec->ref, packed, (size_t)w * h * 3);
    dec->have_ref = 1;
    free(packed);
    return ZVX_OK;
}

/* v0.19 file: v12 codec (v11 with interleaved 4-state rANS
 * tile streams, codec12.c). Same packed-RGB24 reference
 * handling as the v6 path. */
static int decode_frame_v12(zvx_decoder *dec, const uint8_t *data,
                            size_t len, zvx_frame *frame)
{
    uint8_t *packed;
    uint32_t w = frame->width, h = frame->height;
    int rc;

    packed = (uint8_t *)malloc((size_t)w * h * 3);
    if (packed == NULL)
        return ZVX_ERR_IO;
    rc = zvx_codec12_decode_frame(data, len,
                                  dec->have_ref ? dec->ref : NULL,
                                  packed, w, h);
    if (rc != 0) {
        free(packed);
        return ZVX_ERR_CORRUPT;
    }
    unpack_frame(packed, frame, w, h);
    /* Keep this frame as the reference for the next one. */
    if (dec->ref == NULL || dec->ref_w != w || dec->ref_h != h) {
        free(dec->ref);
        dec->ref = (uint8_t *)malloc((size_t)w * h * 3);
        if (dec->ref == NULL) {
            free(packed);
            return ZVX_ERR_IO;
        }
        dec->ref_w = w;
        dec->ref_h = h;
    }
    memcpy(dec->ref, packed, (size_t)w * h * 3);
    dec->have_ref = 1;
    free(packed);
    return ZVX_OK;
}

/* v0.26 file: v13 codec (v12 with per-frame entropy-mode
 * choice, order-2 table coding and AVG gradient-branch
 * predictor, codec13.c). Same packed-RGB24 reference
 * handling as the v6 path. */
static int decode_frame_v13(zvx_decoder *dec, const uint8_t *data,
                            size_t len, zvx_frame *frame)
{
    uint8_t *packed;
    uint32_t w = frame->width, h = frame->height;
    int rc;

    packed = (uint8_t *)malloc((size_t)w * h * 3);
    if (packed == NULL)
        return ZVX_ERR_IO;
    rc = zvx_codec13_decode_frame(data, len,
                                  dec->have_ref ? dec->ref : NULL,
                                  packed, w, h);
    if (rc != 0) {
        free(packed);
        return ZVX_ERR_CORRUPT;
    }
    unpack_frame(packed, frame, w, h);
    /* Keep this frame as the reference for the next one. */
    if (dec->ref == NULL || dec->ref_w != w || dec->ref_h != h) {
        free(dec->ref);
        dec->ref = (uint8_t *)malloc((size_t)w * h * 3);
        if (dec->ref == NULL) {
            free(packed);
            return ZVX_ERR_IO;
        }
        dec->ref_w = w;
        dec->ref_h = h;
    }
    memcpy(dec->ref, packed, (size_t)w * h * 3);
    dec->have_ref = 1;
    free(packed);
    return ZVX_OK;
}

/* v0.28 file: v14 codec (v13 with the Ylift transform,
 * codec14.c). Same packed-RGB24 reference handling as the
 * v13 path. */
static int decode_frame_v14(zvx_decoder *dec, const uint8_t *data,
                            size_t len, zvx_frame *frame)
{
    uint8_t *packed;
    uint32_t w = frame->width, h = frame->height;
    int rc;

    packed = (uint8_t *)malloc((size_t)w * h * 3);
    if (packed == NULL)
        return ZVX_ERR_IO;
    rc = zvx_codec14_decode_frame(data, len,
                                  dec->have_ref ? dec->ref : NULL,
                                  packed, w, h);
    if (rc != 0) {
        free(packed);
        return ZVX_ERR_CORRUPT;
    }
    unpack_frame(packed, frame, w, h);
    /* Keep this frame as the reference for the next one. */
    if (dec->ref == NULL || dec->ref_w != w || dec->ref_h != h) {
        free(dec->ref);
        dec->ref = (uint8_t *)malloc((size_t)w * h * 3);
        if (dec->ref == NULL) {
            free(packed);
            return ZVX_ERR_IO;
        }
        dec->ref_w = w;
        dec->ref_h = h;
    }
    memcpy(dec->ref, packed, (size_t)w * h * 3);
    dec->have_ref = 1;
    free(packed);
    return ZVX_OK;
}

/* Container v24 file (v0.45): codec23.c, 8-bit RGB. */
static int decode_frame_v23(zvx_decoder *dec, const uint8_t *data,
                            size_t len, zvx_frame *frame)
{
    uint8_t *packed;
    uint32_t w = frame->width, h = frame->height;
    int rc;

    packed = (uint8_t *)malloc((size_t)w * h * 3);
    if (packed == NULL)
        return ZVX_ERR_IO;
    rc = zvx_codec23_decode_frame(data, len,
                                  dec->have_ref ? dec->ref : NULL,
                                  packed, w, h);
    if (rc != 0) {
        free(packed);
        return ZVX_ERR_CORRUPT;
    }
    unpack_frame(packed, frame, w, h);
    /* Keep this frame as the reference for the next one. */
    if (dec->ref == NULL || dec->ref_w != w || dec->ref_h != h) {
        free(dec->ref);
        dec->ref = (uint8_t *)malloc((size_t)w * h * 3);
        if (dec->ref == NULL) {
            free(packed);
            return ZVX_ERR_IO;
        }
        dec->ref_w = w;
        dec->ref_h = h;
    }
    memcpy(dec->ref, packed, (size_t)w * h * 3);
    dec->have_ref = 1;
    free(packed);
    return ZVX_OK;
}

/* Container v32 file: codec25.c, 8-bit RGB. */
static int decode_frame_v25(zvx_decoder *dec, const uint8_t *data,
                            size_t len, zvx_frame *frame)
{
    uint8_t *packed;
    uint32_t w = frame->width, h = frame->height;
    int rc;

    packed = (uint8_t *)malloc((size_t)w * h * 3);
    if (packed == NULL)
        return ZVX_ERR_IO;
    rc = zvx_codec25_decode_frame(data, len,
                                  dec->have_ref ? dec->ref : NULL,
                                  packed, w, h);
    if (rc != 0) {
        free(packed);
        return ZVX_ERR_CORRUPT;
    }
    unpack_frame(packed, frame, w, h);
    if (dec->ref == NULL || dec->ref_w != w || dec->ref_h != h) {
        free(dec->ref);
        dec->ref = (uint8_t *)malloc((size_t)w * h * 3);
        if (dec->ref == NULL) {
            free(packed);
            return ZVX_ERR_IO;
        }
        dec->ref_w = w;
        dec->ref_h = h;
    }
    memcpy(dec->ref, packed, (size_t)w * h * 3);
    dec->have_ref = 1;
    free(packed);
    return ZVX_OK;
}


/* Container v30 file: codec24.c, 8-bit RGB. */
static int decode_frame_v24(zvx_decoder *dec, const uint8_t *data,
                            size_t len, zvx_frame *frame)
{
    uint8_t *packed;
    uint32_t w = frame->width, h = frame->height;
    int rc;

    packed = (uint8_t *)malloc((size_t)w * h * 3);
    if (packed == NULL)
        return ZVX_ERR_IO;
    rc = zvx_codec24_decode_frame(data, len,
                                  dec->have_ref ? dec->ref : NULL,
                                  packed, w, h);
    if (rc != 0) {
        free(packed);
        return ZVX_ERR_CORRUPT;
    }
    unpack_frame(packed, frame, w, h);
    if (dec->ref == NULL || dec->ref_w != w || dec->ref_h != h) {
        free(dec->ref);
        dec->ref = (uint8_t *)malloc((size_t)w * h * 3);
        if (dec->ref == NULL) {
            free(packed);
            return ZVX_ERR_IO;
        }
        dec->ref_w = w;
        dec->ref_h = h;
    }
    memcpy(dec->ref, packed, (size_t)w * h * 3);
    dec->have_ref = 1;
    free(packed);
    return ZVX_OK;
}

/* Container v22 file (v0.42/v0.43): codec22.c, 8-bit RGB. */
static int decode_frame_v22(zvx_decoder *dec, const uint8_t *data,
                            size_t len, zvx_frame *frame)
{
    uint8_t *packed;
    uint32_t w = frame->width, h = frame->height;
    int rc;

    packed = (uint8_t *)malloc((size_t)w * h * 3);
    if (packed == NULL)
        return ZVX_ERR_IO;
    rc = zvx_codec22_decode_frame(data, len,
                                  dec->have_ref ? dec->ref : NULL,
                                  packed, w, h);
    if (rc != 0) {
        free(packed);
        return ZVX_ERR_CORRUPT;
    }
    unpack_frame(packed, frame, w, h);
    /* Keep this frame as the reference for the next one. */
    if (dec->ref == NULL || dec->ref_w != w || dec->ref_h != h) {
        free(dec->ref);
        dec->ref = (uint8_t *)malloc((size_t)w * h * 3);
        if (dec->ref == NULL) {
            free(packed);
            return ZVX_ERR_IO;
        }
        dec->ref_w = w;
        dec->ref_h = h;
    }
    memcpy(dec->ref, packed, (size_t)w * h * 3);
    dec->have_ref = 1;
    free(packed);
    return ZVX_OK;
}

/* Container v21 file (v0.40): codec21.c, 8-bit RGB. */
static int decode_frame_v21(zvx_decoder *dec, const uint8_t *data,
                            size_t len, zvx_frame *frame)
{
    uint8_t *packed;
    uint32_t w = frame->width, h = frame->height;
    int rc;

    packed = (uint8_t *)malloc((size_t)w * h * 3);
    if (packed == NULL)
        return ZVX_ERR_IO;
    rc = zvx_codec21_decode_frame(data, len,
                                  dec->have_ref ? dec->ref : NULL,
                                  packed, w, h);
    if (rc != 0) {
        free(packed);
        return ZVX_ERR_CORRUPT;
    }
    unpack_frame(packed, frame, w, h);
    /* Keep this frame as the reference for the next one. */
    if (dec->ref == NULL || dec->ref_w != w || dec->ref_h != h) {
        free(dec->ref);
        dec->ref = (uint8_t *)malloc((size_t)w * h * 3);
        if (dec->ref == NULL) {
            free(packed);
            return ZVX_ERR_IO;
        }
        dec->ref_w = w;
        dec->ref_h = h;
    }
    memcpy(dec->ref, packed, (size_t)w * h * 3);
    dec->have_ref = 1;
    free(packed);
    return ZVX_OK;
}

/* Container v20 file (v0.38): codec20.c, 8-bit RGB. */
static int decode_frame_v20(zvx_decoder *dec, const uint8_t *data,
                            size_t len, zvx_frame *frame)
{
    uint8_t *packed;
    uint32_t w = frame->width, h = frame->height;
    int rc;

    packed = (uint8_t *)malloc((size_t)w * h * 3);
    if (packed == NULL)
        return ZVX_ERR_IO;
    rc = zvx_codec20_decode_frame(data, len,
                                  dec->have_ref ? dec->ref : NULL,
                                  packed, w, h);
    if (rc != 0) {
        free(packed);
        return ZVX_ERR_CORRUPT;
    }
    unpack_frame(packed, frame, w, h);
    /* Keep this frame as the reference for the next one. */
    if (dec->ref == NULL || dec->ref_w != w || dec->ref_h != h) {
        free(dec->ref);
        dec->ref = (uint8_t *)malloc((size_t)w * h * 3);
        if (dec->ref == NULL) {
            free(packed);
            return ZVX_ERR_IO;
        }
        dec->ref_w = w;
        dec->ref_h = h;
    }
    memcpy(dec->ref, packed, (size_t)w * h * 3);
    dec->have_ref = 1;
    free(packed);
    return ZVX_OK;
}

/* Container v19 file (v0.36): codec19.c, 8-bit RGB. */
static int decode_frame_v19(zvx_decoder *dec, const uint8_t *data,
                            size_t len, zvx_frame *frame)
{
    uint8_t *packed;
    uint32_t w = frame->width, h = frame->height;
    int rc;

    packed = (uint8_t *)malloc((size_t)w * h * 3);
    if (packed == NULL)
        return ZVX_ERR_IO;
    rc = zvx_codec19_decode_frame(data, len,
                                  dec->have_ref ? dec->ref : NULL,
                                  packed, w, h);
    if (rc != 0) {
        free(packed);
        return ZVX_ERR_CORRUPT;
    }
    unpack_frame(packed, frame, w, h);
    /* Keep this frame as the reference for the next one. */
    if (dec->ref == NULL || dec->ref_w != w || dec->ref_h != h) {
        free(dec->ref);
        dec->ref = (uint8_t *)malloc((size_t)w * h * 3);
        if (dec->ref == NULL) {
            free(packed);
            return ZVX_ERR_IO;
        }
        dec->ref_w = w;
        dec->ref_h = h;
    }
    memcpy(dec->ref, packed, (size_t)w * h * 3);
    dec->have_ref = 1;
    free(packed);
    return ZVX_OK;
}

/* Container v18 file (v0.34): codec18.c, 8-bit RGB. */
static int decode_frame_v18(zvx_decoder *dec, const uint8_t *data,
                            size_t len, zvx_frame *frame)
{
    uint8_t *packed;
    uint32_t w = frame->width, h = frame->height;
    int rc;

    packed = (uint8_t *)malloc((size_t)w * h * 3);
    if (packed == NULL)
        return ZVX_ERR_IO;
    rc = zvx_codec18_decode_frame(data, len,
                                  dec->have_ref ? dec->ref : NULL,
                                  packed, w, h);
    if (rc != 0) {
        free(packed);
        return ZVX_ERR_CORRUPT;
    }
    unpack_frame(packed, frame, w, h);
    /* Keep this frame as the reference for the next one. */
    if (dec->ref == NULL || dec->ref_w != w || dec->ref_h != h) {
        free(dec->ref);
        dec->ref = (uint8_t *)malloc((size_t)w * h * 3);
        if (dec->ref == NULL) {
            free(packed);
            return ZVX_ERR_IO;
        }
        dec->ref_w = w;
        dec->ref_h = h;
    }
    memcpy(dec->ref, packed, (size_t)w * h * 3);
    dec->have_ref = 1;
    free(packed);
    return ZVX_OK;
}


/* Container v17 file (v0.31): codec17.c, 8-bit RGB. */
static int decode_frame_v17(zvx_decoder *dec, const uint8_t *data,
                            size_t len, zvx_frame *frame)
{
    uint8_t *packed;
    uint32_t w = frame->width, h = frame->height;
    int rc;

    packed = (uint8_t *)malloc((size_t)w * h * 3);
    if (packed == NULL)
        return ZVX_ERR_IO;
    rc = zvx_codec17_decode_frame(data, len,
                                  dec->have_ref ? dec->ref : NULL,
                                  packed, w, h);
    if (rc != 0) {
        free(packed);
        return ZVX_ERR_CORRUPT;
    }
    unpack_frame(packed, frame, w, h);
    /* Keep this frame as the reference for the next one. */
    if (dec->ref == NULL || dec->ref_w != w || dec->ref_h != h) {
        free(dec->ref);
        dec->ref = (uint8_t *)malloc((size_t)w * h * 3);
        if (dec->ref == NULL) {
            free(packed);
            return ZVX_ERR_IO;
        }
        dec->ref_w = w;
        dec->ref_h = h;
    }
    memcpy(dec->ref, packed, (size_t)w * h * 3);
    dec->have_ref = 1;
    free(packed);
    return ZVX_OK;
}

/* Container v16 file (v0.30): codec16.c, 8-bit RGB. */
static int decode_frame_v16(zvx_decoder *dec, const uint8_t *data,
                            size_t len, zvx_frame *frame)
{
    uint8_t *packed;
    uint32_t w = frame->width, h = frame->height;
    int rc;

    packed = (uint8_t *)malloc((size_t)w * h * 3);
    if (packed == NULL)
        return ZVX_ERR_IO;
    rc = zvx_codec16_decode_frame(data, len,
                                  dec->have_ref ? dec->ref : NULL,
                                  packed, w, h);
    if (rc != 0) {
        free(packed);
        return ZVX_ERR_CORRUPT;
    }
    unpack_frame(packed, frame, w, h);
    /* Keep this frame as the reference for the next one. */
    if (dec->ref == NULL || dec->ref_w != w || dec->ref_h != h) {
        free(dec->ref);
        dec->ref = (uint8_t *)malloc((size_t)w * h * 3);
        if (dec->ref == NULL) {
            free(packed);
            return ZVX_ERR_IO;
        }
        dec->ref_w = w;
        dec->ref_h = h;
    }
    memcpy(dec->ref, packed, (size_t)w * h * 3);
    dec->have_ref = 1;
    free(packed);
    return ZVX_OK;
}

/* Container v15 file (v0.29): codec15.c, 8-bit RGB. */
static int decode_frame_v15(zvx_decoder *dec, const uint8_t *data,
                            size_t len, zvx_frame *frame)
{
    uint8_t *packed;
    uint32_t w = frame->width, h = frame->height;
    int rc;

    packed = (uint8_t *)malloc((size_t)w * h * 3);
    if (packed == NULL)
        return ZVX_ERR_IO;
    rc = zvx_codec15_decode_frame(data, len,
                                  dec->have_ref ? dec->ref : NULL,
                                  packed, w, h);
    if (rc != 0) {
        free(packed);
        return ZVX_ERR_CORRUPT;
    }
    unpack_frame(packed, frame, w, h);
    /* Keep this frame as the reference for the next one. */
    if (dec->ref == NULL || dec->ref_w != w || dec->ref_h != h) {
        free(dec->ref);
        dec->ref = (uint8_t *)malloc((size_t)w * h * 3);
        if (dec->ref == NULL) {
            free(packed);
            return ZVX_ERR_IO;
        }
        dec->ref_w = w;
        dec->ref_h = h;
    }
    memcpy(dec->ref, packed, (size_t)w * h * 3);
    dec->have_ref = 1;
    free(packed);
    return ZVX_OK;
}

/* v0.4 file: v3 codec (planar, HDR + alpha, codec3.c). The payload
 * header carries the bit depth and the alpha flag, so the decoder
 * needs no stream state beyond the reference frame. */
static int decode_frame_v3(zvx_decoder *dec, const uint8_t *data,
                           size_t len, zvx_frame *frame)
{
    uint32_t w = frame->width, h = frame->height;
    uint32_t strides[4];
    int bit_depth, has_alpha, i, nch;
    int rc;

    if (len < 12)
        return ZVX_ERR_CORRUPT;
    bit_depth = data[9];
    has_alpha = data[10];
    if (bit_depth != 8 && bit_depth != 10 && bit_depth != 12 &&
        bit_depth != 16)
        return ZVX_ERR_CORRUPT;
    if (has_alpha != 0 && has_alpha != 1)
        return ZVX_ERR_CORRUPT;
    if (has_alpha) {
        if (frame->planes[3] == NULL || frame->stride[3] < w)
            return ZVX_ERR_BAD_PARAM;
    }
    for (i = 0; i < 4; i++)
        strides[i] = (uint32_t)frame->stride[i];
    rc = zvx_codec3_decode_frame(
        data, len,
        (dec->have_ref_planes && dec->ref_planes[0] != NULL)
            ? (const uint16_t **)dec->ref_planes
            : NULL,
        frame->planes, strides, w, h, bit_depth, has_alpha);
    if (rc != 0)
        return ZVX_ERR_CORRUPT;
    /* Keep this frame as the reference for the next one. */
    nch = has_alpha ? 4 : 3;
    if (!dec->have_ref_planes || dec->ref_planes[0] == NULL ||
        dec->ref_planes_w != w || dec->ref_planes_h != h) {
        if (alloc_planes(dec->ref_planes, w, h, has_alpha) != 0)
            return ZVX_ERR_IO;
        dec->ref_planes_w = w;
        dec->ref_planes_h = h;
    }
    for (i = 0; i < nch; i++) {
        uint32_t y;
        for (y = 0; y < h; y++) {
            memcpy(dec->ref_planes[i] + (size_t)y * w,
                   frame->planes[i] + (size_t)y * frame->stride[i],
                   (size_t)w * sizeof(uint16_t));
        }
    }
    dec->have_ref_planes = 1;
    return ZVX_OK;
}

/* --- container I/O --- */

int zvx_container_version_for(const zvx_video_info *video)
{
    if (video == NULL)
        return 0;
    return (video->bit_depth > 8 || video->has_alpha) ? 3 : 32;
}

int zvx_container_version_for_stream(const zvx_video_info *video,
                                     const zvx_audio_info *audio)
{
    if (video == NULL)
        return 0;
    /* v45 is written for every stream with audio (coded
     * audio payload v19; v25 video payload for 8-bit RGB
     * as v32, v3 video payload for HDR/alpha as v31).
     * Video-only streams stay v32 (8-bit RGB) / v3
     * (HDR/alpha), byte-identical to v0.58. */
    if (audio != NULL)
        return 45;
    return zvx_container_version_for(video);
}

static size_t write_uvarint32(uint8_t *buf, uint32_t v);

int zvx_write_header_ex(FILE *f, const zvx_video_info *video,
                        const zvx_audio_info *audio, int version)
{
    uint8_t hdr[ZVX_HEADER_LEN];
    uint8_t desc[ZVX_VIDEO_DESC_LEN];
    uint8_t adesc[ZVX_AUDIO_DESC_LEN];
    int rc;

    if (f == NULL || !video_info_valid(video))
        return ZVX_ERR_BAD_PARAM;
    if (audio != NULL &&
        (audio->sample_rate == 0 || audio->channels == 0 ||
         (audio->bits_per_sample != 16 && audio->bits_per_sample != 24)))
        return ZVX_ERR_BAD_PARAM;

    if (version != 25 && version != 26 && version != 27 &&
        version != 28 && version != 29 && version != 30 &&
        version != 31 && version != 32 && version != 33 &&
        version != 34 && version != 35 && version != 36 &&
        version != 37 && version != 38 && version != 39 &&
        version != 40 && version != 41 &&
        version != 42 && version != 43 &&
        version != 44 && version != 45 &&
        version != zvx_container_version_for(video))
        return ZVX_ERR_BAD_PARAM;
    if (version == 25 || version == 26 || version == 27 ||
        version == 28 || version == 29 || version == 30 ||
        version == 31 || version == 32 || version == 33 ||
        version == 34 || version == 35 || version == 36 ||
        version == 37 || version == 38 || version == 39 ||
        version == 40 || version == 41 ||
        version == 42 || version == 43 ||
        version == 44 || version == 45) {
        /* Packed v24 header + descriptors (see the layout
         * comment at the top of this file). The packed
         * fields need in-range enum values, unlike the
         * legacy descriptor's unchecked byte casts. v25 and
         * v30/v32 are 8-bit RGB without alpha only;
         * v26-v29, v31, v33, v34, v35, v36, v37, v38, v39,
         * v40, v41, v42, v43, v44 and v45 carry every depth/alpha
         * combination (the
         * packed byte already encodes depth index and the
         * alpha bit). */
        uint8_t buf[48];
        size_t n = 0;
        int depth_idx = video->bit_depth == 8 ? 0
                        : video->bit_depth == 10 ? 1
                        : video->bit_depth == 12 ? 2 : 3;
        /* Refuse to write what cannot be read back;
         * negative enum casts would set reserved bits. */
        if (video->color != ZVX_COLOR_RGB ||
            video->transfer < ZVX_TRANSFER_SDR ||
            video->transfer > ZVX_TRANSFER_HLG)
            return ZVX_ERR_BAD_PARAM;
        if ((version == 25 || version == 30 ||
             version == 32) &&
            (video->bit_depth != 8 || video->has_alpha))
            return ZVX_ERR_BAD_PARAM;
        memcpy(buf, ZVX_MAGIC, ZVX_MAGIC_LEN);
        buf[4] = (uint8_t)version;
        buf[5] = (uint8_t)(audio != NULL ? ZVX_FLAG_HAS_AUDIO : 0);
        n = 6;
        n += write_uvarint32(buf + n, video->width);
        n += write_uvarint32(buf + n, video->height);
        n += write_uvarint32(buf + n, video->fps_num);
        n += write_uvarint32(buf + n, video->fps_den);
        buf[n++] = (uint8_t)((unsigned)video->color |
                             ((unsigned)depth_idx << 2) |
                             ((unsigned)video->transfer << 4) |
                             (video->has_alpha ? 0x40u : 0u));
        if (audio != NULL) {
            n += write_uvarint32(buf + n, audio->sample_rate);
            if (audio->channels <= 63) {
                buf[n++] = (uint8_t)(
                    (unsigned)(audio->channels - 1) |
                    (audio->bits_per_sample == 24 ? 0x40u : 0u));
            } else {
                /* Escape: field 63, then the channel count
                 * as a uvarint (keeps >63-channel streams
                 * representable). */
                buf[n++] = (uint8_t)(
                    63u |
                    (audio->bits_per_sample == 24 ? 0x40u : 0u));
                n += write_uvarint32(buf + n, audio->channels);
            }
        }
        return write_all(f, buf, n);
    }

    memcpy(hdr, ZVX_MAGIC, ZVX_MAGIC_LEN);
    hdr[4] = (uint8_t)version;
    hdr[5] = (uint8_t)((audio != NULL ? ZVX_FLAG_HAS_AUDIO : 0) |
                       (video->has_alpha ? ZVX_FLAG_HAS_ALPHA : 0));
    write_u16le(hdr + 6, ZVX_HEADER_LEN);
    rc = write_all(f, hdr, sizeof(hdr));
    if (rc != ZVX_OK)
        return rc;

    write_u32le(desc + 0, video->width);
    write_u32le(desc + 4, video->height);
    write_u32le(desc + 8, video->fps_num);
    write_u32le(desc + 12, video->fps_den);
    desc[16] = (uint8_t)video->color;
    desc[17] = video->bit_depth;
    desc[18] = (uint8_t)video->transfer;
    desc[19] = video->has_alpha ? 1 : 0;
    write_u32le(desc + 20, 0);
    rc = write_all(f, desc, sizeof(desc));
    if (rc != ZVX_OK)
        return rc;

    if (audio != NULL) {
        write_u32le(adesc + 0, audio->sample_rate);
        write_u16le(adesc + 4, audio->channels);
        adesc[6] = audio->bits_per_sample;
        adesc[7] = 0;
        rc = write_all(f, adesc, sizeof(adesc));
        if (rc != ZVX_OK)
            return rc;
    }
    return ZVX_OK;
}

int zvx_write_header(FILE *f, const zvx_video_info *video,
                     const zvx_audio_info *audio)
{
    /* v45 for every stream with audio; video-only v32
     * (8-bit RGB) / v3 (HDR/alpha). Pair with a container
     * state of
     * zvx_container_version_for_stream(video, audio). */
    if (video == NULL)
        return ZVX_ERR_BAD_PARAM;
    return zvx_write_header_ex(
        f, video, audio,
        zvx_container_version_for_stream(video, audio));
}

void zvx_container_state_init(zvx_container_state *state, int version)
{
    if (state == NULL)
        return;
    state->version = version;
    state->next_video_frame_no = 0;
    state->next_audio_frame_no = 0;
    state->last_audio_coded = 0;
}

/* Canonical unsigned LEB128 for a u32: 1..5 bytes, minimal form. */
static size_t write_uvarint32(uint8_t *buf, uint32_t v)
{
    size_t n = 0;
    do {
        uint8_t b = (uint8_t)(v & 0x7fu);
        v >>= 7;
        if (v != 0)
            b = (uint8_t)(b | 0x80u);
        buf[n++] = b;
    } while (v != 0);
    return n;
}

/* Read a canonical u32 uvarint. Returns 0 on success, 1 when EOF
 * hits before the first byte, -1 on a truncated, non-canonical
 * or overflowing encoding, -2 on I/O error. */
static int read_uvarint32(FILE *f, uint32_t *out)
{
    uint32_t v = 0;
    int shift = 0, n = 0;

    for (;;) {
        int c = fgetc(f);
        uint8_t b;
        if (c == EOF) {
            if (n == 0 && feof(f))
                return 1;
            return feof(f) ? -1 : -2;
        }
        b = (uint8_t)c;
        n++;
        if (n == 5 && (b & 0x7fu) > 0x0fu)
            return -1; /* would overflow u32 */
        v |= (uint32_t)(b & 0x7fu) << shift;
        if ((b & 0x80u) == 0) {
            if (n > 1 && (b & 0x7fu) == 0)
                return -1; /* non-canonical: leading zero group */
            *out = v;
            return 0;
        }
        if (n == 5)
            return -1; /* continuation past 5 bytes */
        shift += 7;
    }
}

/* Container version in the file header, without disturbing the
 * file position. Returns the version, -1 when it cannot be told
 * (not seekable, too short, bad magic), -2 when the position
 * could not be restored. */
static int peek_container_version(FILE *f)
{
    uint8_t hdr[5];
    long pos = ftell(f);
    size_t got;

    if (pos < 0)
        return -1;
    if (fseek(f, 0, SEEK_SET) != 0)
        return -1;
    got = fread(hdr, 1, sizeof(hdr), f);
    if (fseek(f, pos, SEEK_SET) != 0)
        return -2;
    if (got != sizeof(hdr) ||
        memcmp(hdr, ZVX_MAGIC, ZVX_MAGIC_LEN) != 0)
        return -1;
    return hdr[4];
}

static uint32_t *state_counter(zvx_container_state *state, uint8_t type)
{
    return type == ZVX_FRAME_VIDEO ? &state->next_video_frame_no
                                   : &state->next_audio_frame_no;
}

int zvx_write_frame_header_ex(FILE *f, zvx_container_state *state,
                              uint8_t type, uint32_t frame_no,
                              uint32_t payload_len)
{
    uint8_t hdr[ZVX_FRAME_HEADER_LEN];
    size_t n;
    int rc;

    if (f == NULL || state == NULL)
        return ZVX_ERR_BAD_PARAM;
    if (state->version < 1 || state->version > 45)
        return ZVX_ERR_BAD_PARAM;
    if (type != ZVX_FRAME_VIDEO && type != ZVX_FRAME_AUDIO)
        return ZVX_ERR_BAD_PARAM;
    if (payload_len > ZVX_MAX_PAYLOAD)
        return ZVX_ERR_BAD_PARAM;
    if (state->version >= 25 && type == ZVX_FRAME_AUDIO &&
        frame_no >= 0x80000000u)
        return ZVX_ERR_BAD_PARAM; /* bit 31 marks coded audio */

    if (state->version >= 24) {
        /* Packed header: uvarint (payload_len << 2) | tag,
         * then [uvarint frame_no] when explicit. The payload
         * cap above keeps the packed value inside u32. */
        int explicit_no = frame_no != *state_counter(state, type);
        uint32_t tag = (type == ZVX_FRAME_AUDIO ? 1u : 0u) |
                       (explicit_no ? 2u : 0u);
        n = write_uvarint32(hdr, (payload_len << 2) | tag);
        if (explicit_no)
            n += write_uvarint32(hdr + n, frame_no);
    } else if (state->version == 23) {
        /* Compact header: tag, [explicit frame_no], payload_len.
         * The lowercase tag marks the explicit form, used only
         * when frame_no is not the next implicit number. */
        int explicit_no = frame_no != *state_counter(state, type);
        hdr[0] = explicit_no
                     ? (uint8_t)(type == ZVX_FRAME_VIDEO ? 'v' : 'a')
                     : type;
        n = 1;
        if (explicit_no)
            n += write_uvarint32(hdr + n, frame_no);
        n += write_uvarint32(hdr + n, payload_len);
    } else {
        hdr[0] = type;
        hdr[1] = 0;
        write_u32le(hdr + 2, frame_no);
        write_u32le(hdr + 6, payload_len);
        write_u16le(hdr + 10, 0);
        n = ZVX_FRAME_HEADER_LEN;
    }
    rc = write_all(f, hdr, n);
    if (rc != ZVX_OK)
        return rc;
    *state_counter(state, type) = frame_no + 1;
    return ZVX_OK;
}

int zvx_write_frame_header(FILE *f, uint8_t type, uint32_t frame_no,
                           uint32_t payload_len)
{
    zvx_container_state state;
    int version;

    if (f == NULL)
        return ZVX_ERR_BAD_PARAM;
    /* Writing the legacy header into a v23/v24 file would
     * silently corrupt it; refuse and point at the _ex
     * function. */
    version = peek_container_version(f);
    if (version >= 23 || version == -1)
        /* -1: version undeterminable (write-only or
         * non-seekable stream, or no header yet). Refuse
         * rather than risk a legacy header in a v23/v24
         * file; the _ex function takes the version
         * explicitly. */
        return ZVX_ERR_BAD_PARAM;
    if (version == -2)
        return ZVX_ERR_IO;
    zvx_container_state_init(&state, 22);
    return zvx_write_frame_header_ex(f, &state, type, frame_no,
                                     payload_len);
}

int zvx_read_header_ex(FILE *f, zvx_video_info *video,
                       zvx_audio_info *audio, int *has_audio,
                       int *version)
{
    uint8_t hdr[ZVX_HEADER_LEN];
    uint8_t desc[ZVX_VIDEO_DESC_LEN];
    uint8_t adesc[ZVX_AUDIO_DESC_LEN];
    int rc, ver;

    if (f == NULL || video == NULL || has_audio == NULL)
        return ZVX_ERR_BAD_PARAM;
    rc = read_all(f, hdr, 6);
    if (rc != ZVX_OK)
        return rc == ZVX_ERR_EOF ? ZVX_ERR_CORRUPT : rc;
    if (zvx_check_magic(hdr, ZVX_MAGIC_LEN) != ZVX_OK)
        return ZVX_ERR_BAD_MAGIC;
    ver = hdr[4];
    if (ver < 1 || ver > 45)
        return ZVX_ERR_CORRUPT;
    if (version != NULL)
        *version = ver;
    *has_audio = (hdr[5] & ZVX_FLAG_HAS_AUDIO) != 0;

    if (ver >= 24) {
        /* Packed v24-v45 descriptors (see the layout comment
         * at the top of this file). v24/v25/v30/v32 are
         * defined only for 8-bit RGB without alpha;
         * v26-v29, v31, v33, v34, v35, v36, v37, v38, v39,
         * v40, v41, v42, v43, v44 and v45
         * carry every
         * depth/alpha
         * combination. Reserved
         * bits must be zero. */
        static const uint8_t depth_of_idx[4] = { 8, 10, 12, 16 };
        uint32_t *fields[4];
        int i, c;
        unsigned packed;

        if ((hdr[5] & ~ZVX_FLAG_HAS_AUDIO) != 0)
            return ZVX_ERR_CORRUPT;
        fields[0] = &video->width;
        fields[1] = &video->height;
        fields[2] = &video->fps_num;
        fields[3] = &video->fps_den;
        for (i = 0; i < 4; i++) {
            int urc = read_uvarint32(f, fields[i]);
            if (urc != 0)
                return urc == -2 ? ZVX_ERR_IO : ZVX_ERR_CORRUPT;
        }
        c = fgetc(f);
        if (c == EOF)
            return feof(f) ? ZVX_ERR_CORRUPT : ZVX_ERR_IO;
        packed = (unsigned)c;
        if ((packed & 0x80u) != 0)
            return ZVX_ERR_CORRUPT;
        video->color = (zvx_color_format)(packed & 0x03u);
        video->bit_depth = depth_of_idx[(packed >> 2) & 0x03u];
        video->transfer = (zvx_transfer)((packed >> 4) & 0x03u);
        video->has_alpha = (packed & 0x40u) != 0 ? 1 : 0;
        if (!video_info_valid(video))
            return ZVX_ERR_CORRUPT;
        if (video->transfer > ZVX_TRANSFER_HLG)
            return ZVX_ERR_CORRUPT;
        if (video->color != ZVX_COLOR_RGB)
            return ZVX_ERR_CORRUPT;
        if ((ver < 26 || ver == 30 || ver == 32) &&
            (video->bit_depth != 8 || video->has_alpha))
            return ZVX_ERR_CORRUPT;
        if (*has_audio) {
            unsigned apacked, ch_field;
            int urc;
            if (audio == NULL)
                return ZVX_ERR_BAD_PARAM;
            urc = read_uvarint32(f, &audio->sample_rate);
            if (urc != 0)
                return urc == -2 ? ZVX_ERR_IO : ZVX_ERR_CORRUPT;
            c = fgetc(f);
            if (c == EOF)
                return feof(f) ? ZVX_ERR_CORRUPT : ZVX_ERR_IO;
            apacked = (unsigned)c;
            if ((apacked & 0x80u) != 0)
                return ZVX_ERR_CORRUPT;
            ch_field = apacked & 0x3fu;
            audio->bits_per_sample =
                (apacked & 0x40u) != 0 ? 24 : 16;
            if (ch_field < 63) {
                audio->channels = (uint16_t)(ch_field + 1);
            } else {
                uint32_t channels;
                urc = read_uvarint32(f, &channels);
                if (urc != 0)
                    return urc == -2 ? ZVX_ERR_IO
                                     : ZVX_ERR_CORRUPT;
                /* The escape is only for counts the direct
                 * field cannot hold. */
                if (channels < 64 || channels > 0xffffu)
                    return ZVX_ERR_CORRUPT;
                audio->channels = (uint16_t)channels;
            }
            if (audio->sample_rate == 0)
                return ZVX_ERR_CORRUPT;
        }
        return ZVX_OK;
    }

    rc = read_all(f, hdr + 6, 2);
    if (rc != ZVX_OK)
        return rc == ZVX_ERR_EOF ? ZVX_ERR_CORRUPT : rc;
    if (read_u16le(hdr + 6) != ZVX_HEADER_LEN)
        return ZVX_ERR_CORRUPT;

    rc = read_all(f, desc, sizeof(desc));
    if (rc != ZVX_OK)
        return rc == ZVX_ERR_EOF ? ZVX_ERR_CORRUPT : rc;
    video->width = read_u32le(desc + 0);
    video->height = read_u32le(desc + 4);
    video->fps_num = read_u32le(desc + 8);
    video->fps_den = read_u32le(desc + 12);
    video->color = (zvx_color_format)desc[16];
    video->bit_depth = desc[17];
    video->transfer = (zvx_transfer)desc[18];
    video->has_alpha = desc[19] ? 1 : 0;
    if (!video_info_valid(video))
        return ZVX_ERR_CORRUPT;
    if (video->color > ZVX_COLOR_YCBCR420 ||
        video->transfer > ZVX_TRANSFER_HLG)
        return ZVX_ERR_CORRUPT;
    if (ver == 23) {
        /* v23 is defined only for 8-bit RGB without alpha (HDR
         * and alpha stay on container v3), and its reserved
         * fields must be zero so they can mean something later. */
        if ((hdr[5] & ~(ZVX_FLAG_HAS_AUDIO | ZVX_FLAG_HAS_ALPHA)) != 0)
            return ZVX_ERR_CORRUPT;
        if (desc[19] > 1 || read_u32le(desc + 20) != 0)
            return ZVX_ERR_CORRUPT;
        if (video->bit_depth != 8 || video->has_alpha ||
            video->color != ZVX_COLOR_RGB)
            return ZVX_ERR_CORRUPT;
        if (((hdr[5] & ZVX_FLAG_HAS_ALPHA) != 0) !=
            (video->has_alpha != 0))
            return ZVX_ERR_CORRUPT;
    }

    if (*has_audio) {
        if (audio == NULL)
            return ZVX_ERR_BAD_PARAM;
        rc = read_all(f, adesc, sizeof(adesc));
        if (rc != ZVX_OK)
            return rc == ZVX_ERR_EOF ? ZVX_ERR_CORRUPT : rc;
        audio->sample_rate = read_u32le(adesc + 0);
        audio->channels = read_u16le(adesc + 4);
        audio->bits_per_sample = adesc[6];
        if (audio->sample_rate == 0 || audio->channels == 0 ||
            (audio->bits_per_sample != 16 &&
             audio->bits_per_sample != 24))
            return ZVX_ERR_CORRUPT;
        if (ver == 23 && adesc[7] != 0)
            return ZVX_ERR_CORRUPT;
    }
    return ZVX_OK;
}

int zvx_read_header(FILE *f, zvx_video_info *video,
                    zvx_audio_info *audio, int *has_audio)
{
    return zvx_read_header_ex(f, video, audio, has_audio, NULL);
}

/* Bytes from the current position to EOF, or -1 when the file
 * is not seekable. Restores the position. */
static long remaining_bytes(FILE *f)
{
    long pos = ftell(f), size;

    if (pos < 0 || fseek(f, 0, SEEK_END) != 0)
        return -1;
    size = ftell(f);
    if (fseek(f, pos, SEEK_SET) != 0)
        return -1;
    return size < pos ? -1 : size - pos;
}

int zvx_read_frame_ex(FILE *f, zvx_container_state *state,
                      uint8_t *type, uint32_t *frame_no,
                      uint8_t **payload, size_t *payload_len)
{
    uint8_t ftype;
    uint32_t fno, len;
    long remaining;
    int rc;

    if (f == NULL || state == NULL || type == NULL ||
        frame_no == NULL || payload == NULL || payload_len == NULL)
        return ZVX_ERR_BAD_PARAM;
    if (state->version < 1 || state->version > 45)
        return ZVX_ERR_BAD_PARAM;
    *payload = NULL;
    state->last_audio_coded = 0;
    *payload_len = 0;

    if (state->version >= 24) {
        uint32_t packed;
        int urc = read_uvarint32(f, &packed);
        if (urc == 1)
            return ZVX_ERR_EOF; /* clean end before a header */
        if (urc != 0)
            return ZVX_ERR_CORRUPT;
        ftype = (packed & 1u) != 0 ? ZVX_FRAME_AUDIO
                                   : ZVX_FRAME_VIDEO;
        len = packed >> 2;
        if ((packed & 2u) != 0) {
            if (read_uvarint32(f, &fno) != 0)
                return ZVX_ERR_CORRUPT;
            if (state->version >= 25 &&
                ftype == ZVX_FRAME_AUDIO &&
                (fno & 0x80000000u) != 0) {
                state->last_audio_coded = 1;
                fno &= 0x7fffffffu;
            }
        } else {
            fno = *state_counter(state, ftype);
        }
    } else if (state->version == 23) {
        int c = fgetc(f);
        int explicit_no;
        if (c == EOF)
            return feof(f) ? ZVX_ERR_EOF : ZVX_ERR_IO;
        if (c == 'V' || c == 'v')
            ftype = ZVX_FRAME_VIDEO;
        else if (c == 'A' || c == 'a')
            ftype = ZVX_FRAME_AUDIO;
        else
            return ZVX_ERR_CORRUPT;
        explicit_no = c == 'v' || c == 'a';
        if (explicit_no) {
            if (read_uvarint32(f, &fno) != 0)
                return ZVX_ERR_CORRUPT;
        } else {
            fno = *state_counter(state, ftype);
        }
        if (read_uvarint32(f, &len) != 0)
            return ZVX_ERR_CORRUPT;
    } else {
        uint8_t hdr[ZVX_FRAME_HEADER_LEN];
        int c = fgetc(f);
        if (c == EOF)
            return feof(f) ? ZVX_ERR_EOF : ZVX_ERR_IO;
        hdr[0] = (uint8_t)c;
        rc = read_all(f, hdr + 1, sizeof(hdr) - 1);
        if (rc != ZVX_OK)
            return rc == ZVX_ERR_EOF ? ZVX_ERR_CORRUPT : rc;
        if (hdr[0] != ZVX_FRAME_VIDEO && hdr[0] != ZVX_FRAME_AUDIO)
            return ZVX_ERR_CORRUPT;
        ftype = hdr[0];
        fno = read_u32le(hdr + 2);
        len = read_u32le(hdr + 6);
    }
    if (len > ZVX_MAX_PAYLOAD)
        return ZVX_ERR_CORRUPT;
    /* Reject a payload that runs past EOF before allocating. */
    remaining = remaining_bytes(f);
    if (remaining >= 0 && (uint64_t)len > (uint64_t)remaining)
        return ZVX_ERR_CORRUPT;
    *payload = (uint8_t *)malloc(len > 0 ? len : 1);
    if (*payload == NULL)
        return ZVX_ERR_IO;
    rc = read_all(f, *payload, len);
    if (rc != ZVX_OK) {
        free(*payload);
        *payload = NULL;
        return rc == ZVX_ERR_EOF ? ZVX_ERR_CORRUPT : rc;
    }
    *type = ftype;
    *frame_no = fno;
    *payload_len = len;
    *state_counter(state, ftype) = fno + 1;
    return ZVX_OK;
}

int zvx_read_frame(FILE *f, uint8_t *type, uint32_t *frame_no,
                   uint8_t **payload, size_t *payload_len)
{
    zvx_container_state state;
    int version;

    if (f == NULL || type == NULL || frame_no == NULL ||
        payload == NULL || payload_len == NULL)
        return ZVX_ERR_BAD_PARAM;
    version = peek_container_version(f);
    if (version >= 23 || version == -1)
        /* -1: version undeterminable (non-seekable stream
         * or no header); refuse rather than misread a
         * v23/v24 file. Use zvx_read_frame_ex with the
         * version from zvx_read_header_ex. */
        return ZVX_ERR_BAD_PARAM;
    if (version == -2)
        return ZVX_ERR_IO;
    zvx_container_state_init(&state, 22);
    return zvx_read_frame_ex(f, &state, type, frame_no, payload,
                             payload_len);
}

int zvx_write_audio_frame(FILE *f, zvx_container_state *state,
                          const zvx_audio_info *audio,
                          uint32_t frame_no, const uint8_t *pcm,
                          size_t pcm_len, int *coded_out,
                          uint32_t *payload_len_out)
{
    uint8_t *coded = NULL;
    size_t coded_len = 0;
    int use_coded = 0, rc;
    uint8_t hdr[16];
    size_t n;

    if (f == NULL || state == NULL || audio == NULL ||
        pcm == NULL ||
        (state->version != 25 && state->version != 26 &&
         state->version != 27 && state->version != 28 &&
         state->version != 29 && state->version != 30 &&
         state->version != 31 && state->version != 32 &&
         state->version != 33 && state->version != 34 &&
         state->version != 35 && state->version != 36 &&
         state->version != 37 && state->version != 38 &&
         state->version != 39 && state->version != 40 &&
         state->version != 41 && state->version != 42 &&
         state->version != 43 && state->version != 44 &&
         state->version != 45) ||
        frame_no >= 0x80000000u || pcm_len == 0 ||
        pcm_len > ZVX_MAX_PAYLOAD)
        return ZVX_ERR_BAD_PARAM;
    if (audio->channels == 0 ||
        (audio->bits_per_sample != 16 &&
         audio->bits_per_sample != 24) ||
        pcm_len % ((size_t)audio->channels *
                   (size_t)(audio->bits_per_sample / 8)) != 0)
        return ZVX_ERR_BAD_PARAM;
    coded = (uint8_t *)malloc(pcm_len + 64 +
                              32u * (size_t)audio->channels);
    if (coded != NULL) {
        /* Payload v19 only in container v45 (encode
         * level 21, encoder-only widened extra-LPC
         * analysis pool, same payload format), payload v18
         * only in container v44, payload v17
         * only in container v43, payload v16
         * only in container v42, payload v15
         * only in container v41, payload v14
         * only in container v40, payload v13
         * only in container v39, payload v12
         * only in container v38, payload v11
         * only in container v37, payload v10
         * only in container v36, payload v9
         * only in container v35, payload v8
         * only in container v34, payload v7
         * only in v33, payload v6
         * only in v31/v32, payload v5
         * only
         * in v29/v30, payload v4 only in v28, payload v3
         * only in v27, payload v2 only in v26; a v25 state
         * keeps the exact v0.48 payload. Framing is the
         * packed form in all of them. */
        coded_len = zvx_audio_encode_ex(
            pcm, pcm_len, audio, coded,
            pcm_len + 64 + 32u * (size_t)audio->channels,
            state->version >= 45 ? 21
            : state->version >= 44 ? 17
            : state->version >= 43 ? 16
            : state->version >= 42 ? 15
            : state->version >= 41 ? 14
            : state->version >= 40 ? 13
            : state->version >= 39 ? 12
            : state->version >= 38 ? 11
            : state->version >= 37 ? 10
            : state->version >= 36 ? 9
            : state->version >= 35 ? 8
            : state->version >= 34 ? 7
            : state->version >= 33 ? 6
            : state->version >= 31 ? 5
            : state->version >= 29 ? 4
            : state->version == 28 ? 3
            : state->version == 27 ? 2
            : state->version == 26 ? 1 : 0);
        if (coded_len > 0) {
            /* Exact choice including header signalling: the
             * coded form always carries an explicit frame
             * number (frame_no | bit 31); the PCM form is
             * implicit when frame_no is the next counter. */
            int pcm_explicit =
                frame_no != state->next_audio_frame_no;
            size_t coded_total =
                write_uvarint32(hdr, ((uint32_t)coded_len << 2) | 3u) +
                write_uvarint32(hdr, frame_no | 0x80000000u) +
                coded_len;
            size_t pcm_total =
                write_uvarint32(hdr, ((uint32_t)pcm_len << 2) |
                                         (pcm_explicit ? 3u : 1u)) +
                (pcm_explicit ? write_uvarint32(hdr, frame_no)
                              : 0) +
                pcm_len;
            use_coded = coded_total < pcm_total;
        }
    }
    if (use_coded) {
        n = write_uvarint32(hdr, ((uint32_t)coded_len << 2) | 3u);
        n += write_uvarint32(hdr + n, frame_no | 0x80000000u);
        rc = write_all(f, hdr, n);
        if (rc == ZVX_OK)
            rc = write_all(f, coded, coded_len);
        if (coded_out != NULL)
            *coded_out = 1;
        if (payload_len_out != NULL)
            *payload_len_out = (uint32_t)coded_len;
    } else {
        rc = zvx_write_frame_header_ex(f, state, ZVX_FRAME_AUDIO,
                                       frame_no,
                                       (uint32_t)pcm_len);
        if (rc == ZVX_OK)
            rc = write_all(f, pcm, pcm_len);
        if (coded_out != NULL)
            *coded_out = 0;
        if (payload_len_out != NULL)
            *payload_len_out = (uint32_t)pcm_len;
        free(coded);
        return rc;
    }
    free(coded);
    if (rc == ZVX_OK)
        state->next_audio_frame_no = frame_no + 1;
    return rc;
}

int zvx_decode_audio_payload(const uint8_t *data, size_t len,
                             const zvx_audio_info *audio,
                             uint8_t *pcm, size_t pcm_cap,
                             size_t *pcm_len_out)
{
    size_t need;
    if (data == NULL || audio == NULL || pcm_len_out == NULL)
        return ZVX_ERR_BAD_PARAM;
    need = zvx_audio_decoded_size(data, len, audio);
    if (need == 0)
        return ZVX_ERR_CORRUPT;
    *pcm_len_out = need;
    if (pcm == NULL)
        return ZVX_OK;
    if (pcm_cap < need)
        return ZVX_ERR_BAD_PARAM;
    return zvx_audio_decode(data, len, audio, pcm, need) == 0
               ? ZVX_OK
               : ZVX_ERR_CORRUPT;
}
