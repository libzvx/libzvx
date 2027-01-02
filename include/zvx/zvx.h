/* zvx.h - public API of libzvx (ZVX lossless video format). */
#ifndef ZVX_H
#define ZVX_H

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ZVX_VERSION_MAJOR 0
#define ZVX_VERSION_MINOR 105
#define ZVX_VERSION_PATCH 0

/* Magic bytes at the start of every .zvx file: "ZVX1" */
#define ZVX_MAGIC "ZVX1"
#define ZVX_MAGIC_LEN 4

/* Newest container version (v45). v45 is the packed v24
 * framing (header/descriptors, frame headers, index/footer,
 * SPEC.md section 3) written only for streams with audio,
 * for every video type: the v25 payload codec for 8-bit RGB
 * (as v32) or the v3 payload codec for HDR/alpha (as v31),
 * plus coded audio payload v19 (entropy mode 20: an
 * extended three-byte header -- 0x40 | coupling, mode
 * byte 20, sub-mode byte -- over the existing adaptive
 * sub-modes 4/5/8/11/12/13/14/16 plain and 15/17/18/19
 * weighted, with the adaptive context banks widened to
 * pc = min(bitlen(|prev_r|), 11); see src/audio.h),
 * exact-chosen per frame against
 * payload v18/v17/v16/v15/v14/v13/v12/v11/v10/v9/v8/v7/v6/v5/
 * v4/v3/v2/v1 and PCM, so no audio frame regresses
 * vs v44. A v44 decoder rejects container v45 (version
 * out of range) and payload v19 (reserved header bits).
 * Video-only streams stay v32 (8-bit RGB) / v3 (HDR/alpha),
 * byte-identical to v0.58. Older containers (v1-v44)
 * still decode bit-exact. */
#define ZVX_CONTAINER_VERSION 45

/* Error codes (0 = ok, negative = error). */
#define ZVX_OK 0
#define ZVX_ERR_NOT_IMPLEMENTED (-1)
#define ZVX_ERR_BAD_MAGIC (-2)
#define ZVX_ERR_BAD_PARAM (-3)
#define ZVX_ERR_IO (-4)
#define ZVX_ERR_BUFFER (-5)
#define ZVX_ERR_CORRUPT (-6)
#define ZVX_ERR_EOF (-7)

/* Colour formats supported by the video stream. */
typedef enum {
    ZVX_COLOR_RGB = 0,
    ZVX_COLOR_YCBCR444,
    ZVX_COLOR_YCBCR422,
    ZVX_COLOR_YCBCR420
} zvx_color_format;

/* Colour transfer characteristics. */
typedef enum {
    ZVX_TRANSFER_SDR = 0,
    ZVX_TRANSFER_PQ,   /* HDR10-style perceptual quantizer */
    ZVX_TRANSFER_HLG   /* Hybrid log-gamma */
} zvx_transfer;

/* Video stream description (see SPEC.md §3.2). */
typedef struct {
    uint32_t width;
    uint32_t height;
    uint32_t fps_num;      /* frame rate numerator   */
    uint32_t fps_den;      /* frame rate denominator */
    zvx_color_format color;
    uint8_t bit_depth;     /* 8, 10, 12 or 16 */
    zvx_transfer transfer;
    uint8_t has_alpha;     /* 1 if an alpha channel is present */
} zvx_video_info;

/* Audio stream description (PCM in v1). */
typedef struct {
    uint32_t sample_rate;
    uint16_t channels;
    uint8_t bits_per_sample; /* 16 or 24 */
} zvx_audio_info;

/* A single decoded video frame (planar, 16-bit containers). */
typedef struct {
    uint32_t width;
    uint32_t height;
    uint16_t *planes[4];   /* Y/R, Cb/G, Cr/B, A (optional) */
    size_t stride[4];      /* samples per row, per plane */
} zvx_frame;

/* Opaque encoder / decoder contexts. */
typedef struct zvx_encoder zvx_encoder;
typedef struct zvx_decoder zvx_decoder;

/* Library version as "0.105.0". */
const char *zvx_version_string(void);

/* --- Encoder (v0.105: speed recovery only, bitstream
 * unchanged, byte-identical to v0.104 -- containers
 * stay v45 with audio (payload v19 unchanged),
 * v32/v3 video-only; bench sizes unchanged, footage
 * 24,831,859 bytes, 29.94% of raw, 0.85x FFV1; audio
 * suite level 21 5,629,524 bytes unchanged). Audio:
 * single-add shared accumulators in the fused-costing
 * walks + AVX-512 residual zigzag in the histogram
 * prune (runtime-gated AVX-512F+DQ, scalar fallback);
 * level-21 encode 0.9821x v0.104 paired same-binary
 * (level 20 0.9799x, A/A 0.9960, rock 1.0146
 * disclosed), byte-identical at all levels 0-21,
 * decode untouched. Video: no speed change shipped
 * (mag histogram layout changes measured slower/
 * mixed, rejected).
 * v0.104: speed recovery only, bitstream
 * unchanged, byte-identical to v0.103 -- containers
 * stay v45 with audio (payload v19 unchanged),
 * v32/v3 video-only; bench sizes unchanged, footage
 * 24,831,859 bytes, 29.94% of raw, 0.85x FFV1; audio
 * suite level 21 5,629,524 bytes unchanged). Audio:
 * AVX-512 candidate/weighted-coupling proxy scans
 * (runtime-gated, AVX2 fallback) + unrolled 3-variant
 * histogram prune loop; level-21 encode 0.9825x
 * v0.103 paired same-binary (level 20 0.9765x, A/A
 * 0.9900, no signal regressed), byte-identical at
 * all levels 0-21, decode untouched; plus a UBSan
 * pointer-arithmetic fix in the LPC sums tail.
 * Video: no speed change shipped (three candidates
 * measured within noise or slower, rejected); only
 * a UBSan NULL+offset guard in the old-mode table
 * setup, byte-identical.
 * v0.103: speed recovery only, bitstream unchanged,
 * byte-identical to v0.102 -- audio compile-time-
 * specialised fused-costing clones, level-21 encode
 * 0.9760x; video sampled-gate kind-skip + branchless
 * adaptive flag/sign decode.
 * v0.102: speed recovery only, bitstream unchanged,
 * byte-identical to v0.101 -- audio packed PDEP
 * histograms in Rice costing, level-21 encode
 * 0.9874x; video linear-form histogram indices.
 * v0.101: speed recovery only, bitstream unchanged,
 * byte-identical to v0.100 -- audio shared context
 * states in fused costing walks, level-21 encode
 * 0.9148x; video fused-encode prefetch distance 48.
 * (v0.95: encoder-only audio level 21, no
 * format change -- container stays v45 with audio
 * (payload v19 unchanged), v32/v3 video-only; levels
 * 0-20 byte-identical, earlier decoders read level-21
 * payloads unchanged). Audio: extra LPC candidates
 * selected from a widened analysis pool (orders
 * 12/16/20/24/32/40/48/56/64, shifts 12/13/14 for
 * every order, Blackman window added; four candidates,
 * same 1.01 proxy gate); suite level 21 5,629,524
 * bytes vs level 20 5,640,656 (-0.197%, piano 24-bit
 * -9,517, ambient -1,094, music -325, live-room -270,
 * speech 16-bit -35, speech stereo -21, rock
 * unchanged, electronic +130 disclosed); encode
 * 1.060x level 20 paired same-binary (A/A 1.0025),
 * decode unchanged; no-regress empirical, not proven.
 * Video: fused exact_cost passes (opt-row/dominant/
 * eval-ver, gain-loss/block-winners, copy/quant-shift/
 * memo store; scalar and AVX2 copies in sync),
 * byte-identical (footage 24,831,859 bytes, 29.94% of
 * raw, 0.85x FFV1); footage encode CPU 0.9829
 * single-thread / 0.9828 default threads same-binary
 * toggle (A/A 0.9896), texture 0.9759 single-thread,
 * pan/ball neutral disclosed; decode untouched.
 * v0.94: speed recovery only, bitstream
 * unchanged, every output byte-identical to v0.93 --
 * containers stay v45 with audio (payload v19
 * unchanged), v32/v3 video-only; bench sizes unchanged,
 * footage 24,831,859 bytes, 29.94% of raw, 0.85x FFV1;
 * audio suite level 20 5,640,656 bytes unchanged).
 * Audio: mode-14 segmented-pitch pc11 interval parking
 * (pass 0 costs ctx 4 + ctx 7 in one walk, parks the
 * proven ctx-7 interval for the pass-20 trial), gated
 * level >= 18, mono/stereo only; level-20 encode
 * 0.981x, level 19 0.977x, level 18 0.983x v0.93
 * paired same-binary toggle (A/A 1.000; per-signal
 * level 20 ambient 0.954, live-room 0.967, rock 0.973,
 * electronic 0.987, piano 24-bit 0.988, music 0.989,
 * speech stereo 0.991, speech 16-bit mono 1.003
 * disclosed as neutral), byte-identical all levels
 * 0-20, decode untouched. Video: exact_cost
 * batched-swap other-marginals single-slot cache
 * (exact/blocked slot per row, early-exit scan with
 * threshold test on new extrema only; scalar and AVX2
 * copies in sync), byte-identical; footage encode CPU
 * 0.9825 single-thread / 0.9782 default threads
 * same-binary toggle (A/A 0.9946), texture 0.9810 /
 * 0.9582, pan 0.9932, ball 1.0072 single-thread
 * disclosed (may regress slightly), noise 0.9996
 * neutral; decode untouched.
 * v0.93: speed recovery only, bitstream
 * unchanged, every output byte-identical to v0.92 --
 * containers stay v45 with audio (payload v19
 * unchanged), v32/v3 video-only; bench sizes unchanged,
 * footage 24,831,859 bytes, 29.94% of raw, 0.85x FFV1;
 * audio suite level 20 5,640,656 bytes unchanged).
 * Audio: pitch pc11 interval parking plus 4-way fused
 * plain costing (modes 4+5+7+6 in one residual walk),
 * gated level >= 18, loose win bound, mono/stereo
 * only; level-20 encode 0.912x, level 19 0.941x,
 * level 18 0.943x v0.92 paired same-binary toggle
 * (A/A 1.001; per-signal level 20 music 0.882,
 * electronic 0.889, speech stereo 0.902, speech
 * 16-bit 0.910, live-room 0.924, ambient 0.925, piano
 * 24-bit 0.975, rock 1.015 disclosed), byte-identical
 * all levels 0-20, decode untouched. Video:
 * exact_cost batched-swap step check halved (two
 * marginals per step via loss[f] == gain[f-1], plus
 * pre-scan necessary-condition gates), byte-identical;
 * footage encode 0.987-0.993 single-thread / 0.960
 * default threads same-binary toggle, pan 0.988, ball
 * 0.981, texture 1.027 single-thread disclosed (only
 * ~0.7-1.2% footage encode CPU claimed; texture may
 * regress slightly).
 * v0.92: encoder-only audio level 20 plus
 * byte-identical video encode speed, no format change
 * -- container stays v45 with audio (payload v19
 * unchanged), v32/v3 video-only, so earlier decoders
 * read level-20 payloads unchanged and levels 0-19 are
 * byte-identical to v0.91; video bench sizes unchanged,
 * footage 24,831,859 bytes, 29.94% of raw, 0.85x FFV1).
 * Audio: level 20 trials a fourth extra LPC predictor
 * candidate (pool 3 -> 4) at the unchanged 1.01 proxy
 * gate, with doubled trial-cache caps at level 20 only
 * (adaptive 512 -> 1024, pitch 1024 -> 2048). Suite
 * level 20 is 5,640,656 bytes vs level 19 5,640,825
 * (-169, -0.0030%): electronic -71, music -69, speech
 * stereo -15, live-room -14, rest unchanged;
 * level-20 encode 1.129x level 19 paired disclosed (a
 * thin trade at the opt-in top level), decode neutral.
 * Pool 5 / gate 1.03 measured and rejected (same gain
 * at 1.299x encode; gate-only gained zero). Level
 * 20's no-regress is empirical, not proven by
 * construction. Video:
 * exact_cost 2-way magnitude memo (8192 sets x 2 ways
 * LRU, same TLS size) plus batched multi-unit swaps
 * for small rows, byte-identical; footage encode
 * 0.984x single-thread / 0.959x default threads
 * same-binary, texture 0.963x single-thread, pan
 * 1.007x on the earlier build disclosed.
 * v0.91: speed recovery only, bitstream
 * unchanged, every output byte-identical to v0.90
 * (containers stay v45 with audio, v32/v3 video-only;
 * bench sizes unchanged, footage 24,831,859 bytes,
 * 29.94% of raw, 0.85x FFV1). Audio: exact trial-result
 * caches enlarged (adaptive 64 -> 512, pitch 256 ->
 * 1024, scaled down on huge frames); level-19 encode
 * 0.860x v0.90 total paired (per-signal 0.806-0.994,
 * mono neutral disclosed), sizes unchanged, decode
 * untouched. Video: exact_cost bundle (memo hoist,
 * fs==1 snap-skip, incremental swap winners, memo
 * prefetch), byte-identical, footage encode 0.992x
 * single-thread / 0.977x default threads same-binary
 * (texture within A/A drift disclosed).
 * v0.90: encoder-only audio level 19, no
 * format change -- container stays v45 with audio
 * (payload v19 unchanged; modes 18/19/20 already
 * defined), v32/v3 video-only, so earlier decoders
 * read level-19 payloads unchanged and levels 0-18
 * are byte-identical to v0.89; video bench sizes
 * unchanged, footage 24,831,859 bytes, 29.94% of raw,
 * 0.85x FFV1). Audio: the FIR weighted-coupling proxy
 * trial gate drops from 1024/2048 to 256/512 units at
 * level 19 (the first-difference proxy underestimates
 * some finished gains), exact-chosen against the
 * level-18 result so no frame regresses. On the audio
 * suite, same-build (-O3 -march=native) level 19 is
 * 5,640,825 bytes vs level 18 5,642,478 (-1,653,
 * -0.029%; the level-18 same-build total differs from
 * the 5,646,424 quoted for v0.88/v0.89 by a build/FMA
 * difference on piano 24-bit, so the delta is the
 * same-build one): piano 24-bit -1,532 (-0.176%,
 * ~0.930x FLAC-12 derived), live-room -99, music -22,
 * rest unchanged. Level-19 encode 1.131x level 18
 * total paired same-binary (6-frame suite slices,
 * per-signal 0.96-1.50, ambient 1.50 for zero gain
 * there) disclosed; decode neutral (0.986x, noise;
 * decoder untouched). Video unchanged (serial-chain
 * loop restructuring measured within A/A noise and
 * rejected).
 * v0.89: speed recovery only, bitstream
 * unchanged, every output byte-identical to v0.88
 * (containers stay v45 with audio, v32/v3 video-only;
 * bench sizes unchanged, footage 24,831,859 bytes,
 * 29.94% of raw, 0.85x FFV1). Audio: level-18 encode
 * cost recovery -- the pc11 (mode 20) trial costing is
 * fused into the level-17 trial costing: plain mode
 * 4/5 costing also costs its pc11 counterpart (mode
 * 7/6) in the same residual walk, segmented-adaptive
 * mode 11 costing likewise parks its pc11 variant,
 * and the proven intervals are reused by the pass-20
 * exact-choice selection, so selection and output are
 * byte-identical at every level; level-18 encode
 * 0.919x v0.88 total paired same-binary (95.96 vs
 * 104.37 CPU-s on 6-frame suite slices, per-signal
 * 0.905-0.968, all eight signals faster), level-18 /
 * level-17 encode ratio ~1.70x derived (was 1.855x),
 * sizes unchanged (suite level 18 5,646,424 bytes),
 * decode unchanged. Video unchanged (tile histogram
 * coalescing and bound-ordered scheme costing
 * measured and rejected).
 * v0.88: container v45 for streams with audio (v1-v44 files still decode bit-exact): audio payload v19 at encode level 18, exact-chosen per frame against payload v18 and older, so no audio frame regresses and levels 0-17 are byte-identical to v0.87 (container v45 for streams with audio; video-only files stay v32 8-bit RGB / v3 HDR/alpha, byte-identical). Entropy mode 20 is an extended-header form -- byte 0 = 0x40 | coupling, byte 1 = 20, byte 2 = sub-mode -- over the existing adaptive sub-modes 4/5/8/11/12/13/14/16 plain and 15/17/18/19 weighted (weighted inner modes 4/5/8/11/12/13/14/16), with every adaptive context bank widened to pc = min(bitlen(|prev residual|), 11) instead of 7 (context mode 6 = mode-5 layout, 2434 contexts; context mode 7 = mode-4 layout, 1630 contexts), separating the large-residual regime the pc cap of 7 merged; older decoders reject the extended header's reserved bits. The encoder trials sub-modes 4/5/11/13/14/16 plain and 15/17/18/19 weighted (inner 4/11/13/5/14/16; sub-modes 8/12 are defined in the format and decoder but not trialled) in a second pass after the level-17 trials. On the audio suite vs level 17: rock -6,030 bytes (-1.753%), piano 24-bit -3,555 bytes (-0.405%, ~0.936x FLAC-12 derived), speech stereo -362, live-room -9, electronic -8, rest unchanged, suite aggregate 5,656,388 -> 5,646,424 bytes (-9,964, -0.176%); level-18 encode 1.43-2.01x level 17 (1.855x total) disclosed -- the second trial pass -- decode neutral (0.994x). Video: gate_estimates histogram cache (3 of the 30 per-tile domain histograms are exact repeats of an already-summed array; cached by pointer within the call), byte-identical output; same-binary encode CPU at default threads footage 0.994x / texture 0.992x / ball 0.993x, single-thread neutral disclosed; bench sizes unchanged (footage 24,831,859 bytes, 29.94% of raw, 0.85x FFV1).
 * v0.87: speed recovery only, bitstream
 * unchanged, every output byte-identical to v0.86
 * (containers stay v44 with audio, v32/v3 video-only;
 * bench sizes unchanged, footage 24,831,859 bytes,
 * 29.94% of raw, 0.85x FFV1). Video: the v0.86
 * proven-lower-bound abort extended to old-mode
 * (234/60-context) candidate costing, plus abort
 * checks at a granularity matched to row width
 * (binary rows every 32, magnitude every 8, wide
 * generic rows every row), byte-identical output;
 * single-thread same-binary encode CPU vs v0.86
 * behaviour: footage 0.940x, texture 0.850x, ball
 * 0.937x, noise 0.874x, pan 0.988x disclosed as
 * neutral (footage 0.933x vs pristine v0.86);
 * default-thread wall footage 0.899x, texture
 * 0.905x, ball 0.891x. Audio: level-17 encode cost
 * recovery (fused mode 4+5 costing for segmented
 * side channels, exact integer pitch proxy, AVX-512
 * exact pitch dot + least-squares accumulation,
 * runtime-gated with scalar fallback, int32
 * segmented FIR proxy), byte-identical at every
 * level 0-17; level-17 encode 0.992x v0.86 overall
 * (speech stereo 0.982x, speech mono 0.988x,
 * live-room 0.990x, electronic/ambient 0.991x, music
 * 0.997x; piano 24-bit 1.005x / rock 1.014x within
 * the level-16 control noise, disclosed), sizes
 * unchanged (suite level 17 5,656,388 bytes, piano
 * 24-bit -0.090% vs level 16, ~0.940x FLAC-12);
 * decode untouched.
 * v0.86: container v44 for streams with
 * audio -- coded audio payload v18 (entropy mode 19,
 * segmented FIR weighted coupling) exact-chosen at
 * encode level 17, so no audio frame regresses vs
 * v0.85 and levels 0-16 are byte-identical to v0.85;
 * suite -824 bytes (-0.015%) vs
 * level 16, piano 24-bit -788 bytes (-0.090%,
 * ~0.940x FLAC-12 derived), live-room -36 bytes,
 * rest unchanged; level-17 encode 1.12-1.37x level
 * 16 stereo disclosed, decode ~unchanged.
 * Video: proven-lower-bound scheme-costing abort
 * (a scheme/quant variant stops exact-costing once
 * the exact partial cost plus a proven lower bound
 * on every uncosted row passes the incumbent cap),
 * byte-identical output; footage encode CPU 0.931x
 * v0.85 single-thread (0.932x same-binary control,
 * 0.927x default threads), texture 0.931x, noise
 * 0.861x, pan 1.015x / ball 0.996x vs pristine
 * (1.003x / 1.015x same-binary) disclosed as
 * neutral; bench sizes unchanged, footage
 * 24,831,859 bytes, 29.94% of raw, 0.85x FFV1.
 * v0.85: speed recovery only, bitstream
 * unchanged, every output byte-identical to v0.84
 * (containers stay v43 with audio, v32/v3 video-only;
 * bench sizes unchanged, footage 24,831,859 bytes,
 * 29.94% of raw, 0.85x FFV1). Audio: the mode-18 FIR gain proxy (wa_fir_proxy, 2,764 evaluations per stereo frame, the only scalar proxy scan left) is now AVX2-vectorised with identical integer terms and identical abort points/returns, and its exact int32 admission bound is widened from the fixed |a|+|b|+|c| <= 255 to INT32_MAX / max|base| per form, so at 16-bit depths every searched triple takes the int32/AVX2 path; exact, no heuristic skipping, decoder untouched.
 * Level-16 encode paired ratios vs v0.84: piano 24-bit 0.819, live-room 0.910, electronic 0.927, music 0.909, ambient 0.806, rock 0.786, speech stereo 0.927; mono speech 1.010 disclosed as neutral (mono never enters the FIR search); level-16/level-15 overhead ~1.07-1.34x on those slices (was 1.32-1.48x); sizes byte-identical everywhere (suite level 16 5,657,212 bytes, -0.035% vs level 15, piano 24-bit -0.185% vs level 15, unchanged); decode untouched.
 * Video unchanged: a previous-frame winner-first scheme-costing ordering hint was measured byte-identical but its apparent gain vanished under a same-binary order-disabled control (footage encode CPU 0.992x vs control 1.001x, pan/ball +0.7-0.8%) and was rejected; bench sizes unchanged (footage 24,831,859 bytes, 29.94% of raw, 0.85x FFV1).
 * v0.84: container v43 for streams with
 * audio -- coded audio payload v17 (entropy mode 18,
 * FIR weighted coupling) exact-chosen at encode
 * level 16, so no audio frame regresses vs v0.83 and
 * levels 0-15 are byte-identical to v0.83; suite
 * -1,981 bytes (-0.035%) vs level 15, piano 24-bit
 * -1,624 bytes (-0.185%, ~0.941x FLAC-12 derived),
 * live-room -231, electronic -115, music -11 bytes,
 * rest unchanged; level-16 encode 1.32-1.48x level 15
 * stereo disclosed (1.01x mono), decode ~unchanged.
 * Video unchanged: flag-adaptive packed-count
 * repacking and fused-encode prefetch gating were
 * measured byte-identical but neutral-to-slower on
 * footage (CPU 1.001-1.022x paired) and rejected;
 * bench sizes unchanged, footage 24,831,859 bytes,
 * 29.94% of raw, 0.85x FFV1.
 * v0.83: speed recovery only, bitstream
 * unchanged, every output byte-identical to v0.82 (containers
 * stay v42 with audio, v32/v3 video-only; bench sizes unchanged,
 * footage 24,831,859 bytes, 29.94% of raw, 0.85x FFV1). Audio: plain-coupling pitch-cache lookup in the interval-first pitch path (plain mode 12/13 re-costings in later couplings now hit the already-populated pitch cache instead of re-running trial costing; the establish-from-lag-cache guard preserves candidate-0 lag semantics exactly), gbest-limit exclusion for plain/segmented/pitch interval hits whose proven lower bound already exceeds the tightened limit, and partial-lo refinement of the cached interval on pitch/segmented encode abort; exact, no heuristic skipping. Level-15 encode paired-median ambient 0.972x, music 0.986x, live-room 0.987x, rock 0.989x, piano 24-bit 0.991x v0.82; electronic 1.000x and mono speech 1.018x disclosed; level 14 piano 24-bit 0.956x, electronic 0.965x, ambient 0.968x, rock 0.979x, live-room 0.997x, music 1.012x disclosed; decode untouched. Encode-abort partial-lo capture was scouted and rejected as nearly empty (0-3 aborts per 2 frames at level 15, ~99% through the loop). Video unchanged: packed encode neighbour-feature rows were measured byte-identical but net slower on footage encode (CPU 1.017x single-thread, 1.034x default; tile_residuals is ALU-bound, unpack cost exceeds the saved memory ops) and rejected.
 * v0.82: speed recovery only, bitstream
 * unchanged, every output byte-identical to v0.81 (containers
 * stay v42 with audio, v32/v3 video-only; bench sizes unchanged,
 * footage 24,831,859 bytes, 29.94% of raw, 0.85x FFV1). Audio: partial proven-interval caching. The adaptive costing passes early-abort once a trial provably cannot win, but previously reported only failure, so callers cached just the abort limit and a repeat of the same stream/candidate/mode in a later coupling re-ran the costing. The proven partial lower bound from the aborted pass is now captured as a length interval and cached everywhere an interval is already stored (plain and segmented adaptive paths, pitch kind-0 trials, mode 14), so repeats enter the existing interval-first selection instead of re-costing; exact, no heuristic skipping. Level-15 encode paired-median electronic 0.967x, piano 24-bit 0.973x, rock 0.976x, music 0.978x v0.81; ambient 0.996x, live-room 1.012x and mono speech 1.029x (bimodal; absolute time unchanged, the pristine side moved) disclosed; level 14 neutral to slightly slower (electronic 0.987x, ambient 1.002x, music 1.008x, live-room 1.010x) disclosed; decode untouched. Video unchanged: snap-candidate pruning and swap-scan skipping were measured byte-identical but net slower on texture/footage (per-symbol bound overhead exceeds the few candidate evaluations saved; pan 0.998x in one attempt) and rejected.
 * v0.81: speed recovery only, bitstream
 * unchanged, every output byte-identical to v0.80 (containers
 * stay v42 with audio, v32/v3 video-only; bench sizes unchanged,
 * footage 24,831,859 bytes, 29.94% of raw, 0.85x FFV1). Audio:
 * pitch-trial interval caching with deferred reconstruction (a costed pitch trial now stores its proven length interval; a later lookup that cannot use an exact/lower-bound result enters interval-first selection from the cached interval and only rebuilds the trial state if the encode phase actually picks it; exact, no heuristic skipping): level-15 encode paired-median electronic 0.957x, ambient 0.978x, live-room 0.984x, music 0.984x, piano 24-bit 0.988x v0.80; rock 1.001x and mono speech 1.002x disclosed as neutral (the mechanism predicts ~zero there); level 14 music 0.966x, electronic 0.975x, ambient 0.979x, live-room 0.984x; decode untouched.
 * Bucketed cache lookup and larger adaptive/pitch caches were measured and rejected (full-cache costs are distinct keys, scan steps negligible).
 * Video: two quadratic scans removed from exact_cost_counts on wide rows (npresent > 24; magnitude rows keep the original code): the normalized-row excess adjustment is computed directly from its water level instead of rescanning all present symbols per unit of excess, and the freq-opt swap scan caches per-block best gain/loss with the scan's exact tie rules, refreshing only touched blocks; identical final rows and costs.
 * Texture encode CLI single-thread 0.787x / default 0.846x v0.80 (harness single-thread texture 0.723x, noise 0.723x, footage 0.949x, pan 0.948x, ball 0.968x); footage encode CLI single-thread 0.991x, default 1.002x and ball 1.017x disclosed as neutral within noise; decode untouched.
 * v0.80: speed recovery only, bitstream
 * unchanged, every output byte-identical to v0.79 (containers
 * stay v42 with audio, v32/v3 video-only; bench sizes unchanged,
 * footage 24,831,859 bytes, 29.94% of raw, 0.85x FFV1). Audio:
 * plain-adaptive proven-interval caching (the segmented path
 * has cached its interval since v0.69; the plain path now does
 * too, so repeated stream/candidate/mode trials in later
 * couplings reuse it instead of re-costing): level-15 encode
 * paired-median live-room 0.965x, music 0.971x, electronic
 * 0.978x, rock 0.984x v0.79, ambient 1.003x / piano 24-bit
 * 1.018x / mono speech 1.009x neutral within A/A noise
 * disclosed; level 14 music 0.953x, electronic 0.989x, rock
 * 0.991x, ambient 1.000x; decode untouched. Video: tightened
 * provable rANS lower bound for the adaptive flag/sign streams
 * (per-symbol slack split by renorm count, max of old/new
 * proven bounds) + halved flag-hint gate slack + near-miss
 * short backoff + parallel redo, so the flag skip now proves
 * on 22 of 23 speculated footage frames instead of rarely
 * arming: footage encode single-thread wall 0.951x / CPU
 * 0.956x v0.79, default threads wall 0.993x / CPU 0.983x;
 * pan/ball/texture/noise encode neutral within noise, decode
 * untouched.
 * v0.79: speed recovery only, bitstream
 * unchanged, every output byte-identical to v0.78 (containers
 * stay v42 with audio, v32/v3 video-only; bench sizes unchanged,
 * footage 24,831,859 bytes, 29.94% of raw, 0.85x FFV1). Audio:
 * audio level-15 encode 0.777-0.933x v0.78 stereo (paired
 * interleaved A/B; rock 0.777, ambient 0.827, piano 24-bit
 * 0.888, electronic 0.889, live-room 0.925, music 0.933; mono
 * speech 0.986 untouched path, noise) by exact gain-search
 * sharing (fine forms seeded/reused from the coarse search), an
 * int32/AVX2 gain proxy scan, and skipping couplings 6/7 when
 * their side stream is identical to the mode-15 one (proven
 * unable to win); level 14 also improves on most signals
 * (0.943-0.989x stereo; electronic 1.014x and mono 1.011x
 * disclosed as noise-level), decode untouched. A heuristic gate
 * on couplings 6/7 was measured (piano 24-bit +5,100 bytes) and
 * rejected -- only exact pruning ships. Video: exact_cost
 * candidate ordering (boundary candidates visited in ascending
 * larger-count order, turning the prune into a break with tie
 * priority preserved) + cheaper mag-memo hash, in both
 * exact_cost copies: harness single-thread encode CPU texture
 * 0.978x, ball 0.974x v0.78, footage 1.004-1.013x in the harness
 * but 1.000x CPU in the full CLI build (neutral/layout effect
 * disclosed; pan/noise neutral, decode untouched).
 * v0.78: container v42 for streams with
 * audio -- coded audio payload v16 (entropy mode 17,
 * fine-gain weighted coupling) exact-chosen at encode
 * level 15, so no audio frame regresses vs v0.77 and
 * levels 0-14 are byte-identical to v0.77; piano 24-bit
 * -0.624%, suite aggregate -0.053% vs level 14, piano
 * 24-bit 0.943x FLAC-12, level-15 encode 1.29-1.35x
 * level 14 stereo disclosed (1.036x mono), decode
 * ~1.00x. Video: the four encode tile phases run
 * largest-tile-first (LPT, as decode since v0.77;
 * single-thread raster unchanged, ZVX_LPT_ENC=0 restores
 * raster order), byte-identical output; paired
 * interleaved A/B encode wall pan1080 0.978x, footage
 * 0.981x, pan 0.977x, ball 0.985x, texture 1.000x,
 * noise +2.0% disclosed, decode wall neutral.
 * v0.77: speed recovery only, bitstream
 * unchanged, every output byte-identical to v0.76
 * (containers stay v41 with audio, v32/v3 video-only).
 * Audio: interval-first pitch selection for modes
 * 12/13/16 -- every candidate/variant is costed by its
 * proven ideal-length interval first (sequential order,
 * lag provenance preserved), then only entries that
 * could still win are arithmetic-encoded, smallest
 * interval first; level-14 encode 0.976-0.989x v0.76
 * paired interleaved A/B on the five pitch-relevant
 * suite signals (rock 1.012 / mono speech 1.014
 * disclosed -- pitch trials encode almost nothing
 * there, so the interval bookkeeping is pure overhead;
 * level 13 0.944-0.999x on six of seven signals,
 * ambient 1.031 disclosed; decode untouched). Video:
 * tile decode jobs run largest-tile-first (LPT) and
 * the decode default thread cap is min(16, 1.5x online
 * CPUs) instead of min(16, CPUs) (encode keeps the 1x
 * cap, explicit ZVX_THREADS honoured, >=16-CPU
 * machines unchanged); pan decode wall 0.933x v0.76 at
 * default threads on this 4-vCPU VM, footage decode
 * 0.997x; footage encode 1.038x wall / 1.022x CPU
 * disclosed -- a code-layout effect, encode source
 * untouched.
 * v0.76: speed recovery only, bitstream
 * unchanged, every output byte-identical to v0.75
 * (containers stay v41 with audio, v32/v3 video-only).
 * Audio level-14 encode 0.663-0.817x v0.75 paired
 * interleaved A/B (pitch-result cache keyed by stream/
 * mode/variant/candidate/lag-source, weighted-base
 * cache sharing, AVX2 exact lag-search dot; level 13
 * 0.874-0.971x, decode untouched; level-14/13 overhead
 * now 1.21-1.56x, was 1.39-1.89x). Video: older codecs
 * (codec2-22, incl. live HDR/alpha codec3) default to
 * min(16, 2x online CPUs) threads instead of always 16
 * (explicit ZVX_THREADS honoured; >=8-CPU machines
 * unchanged) with dynamic atomic job grabbing instead
 * of fixed stride; on this 4-vCPU VM alpha encode wall
 * 0.899x / CPU 0.923x, HDR10 encode wall 0.881x.
 * v0.75: container v41 for streams with
 * audio -- coded audio payload v15 (entropy mode 16,
 * pitch segment/lag variants) exact-chosen at encode
 * level 14, so no audio frame regresses vs v0.74 and
 * levels 0-13 are byte-identical to v0.74; piano
 * 24-bit -0.140%, electronic 16-bit -0.105%, suite
 * aggregate -0.034% vs level 13, level-14 encode
 * 1.39-1.89x level 13 disclosed, decode neutral (0.98-1.02x). Video
 * unchanged; video-only files byte-identical v32/v3.
 * v0.74: speed recovery only, bitstream
 * unchanged, every output byte-identical to v0.73 --
 * audio level-13 encode 0.79-0.97x v0.73 (weighted-
 * coupling base channels share the plain couplings'
 * trial caches, proven lower-bound caching of losing
 * pitch trials, mode 14 interval costing; level 12
 * neutral, decode untouched); video default-thread
 * encode 0.62-0.68x wall on footage/texture/pan
 * (persistent worker pool for parallel phases instead
 * of spawn/join per phase, so thread-local memo/model/
 * arena state stays warm; ZVX_POOL=0 restores spawn-
 * per-phase; batches from concurrent callers serialise
 * and detached workers live for the process lifetime),
 * texture decode 0.960x / encode 0.983x single-thread
 * (specialised f0/m0/s2/t0 decode combo, combined
 * sign+flag adaptive trial). Container stays v40 with
 * audio, v32/v3 video-only.
 * v0.73: container v40 for streams with
 * audio -- coded audio payload v14 (entropy modes 14
 * segmented pitch-adaptive and 15 weighted coupling)
 * exact-chosen at encode level 13, so no audio frame
 * regresses vs v0.72 and levels 0-12 are byte-identical
 * to v0.72; piano 24-bit -1.08%, live-room -0.17%,
 * suite aggregate -0.110% vs level 12, level-13 encode
 * 1.61-1.79x level 12 on stereo clips (two extra
 * weighted-coupling trial families), decode neutral. Video unchanged;
 * video-only files byte-identical v32/v3.
 * v0.72: speed recovery only, bitstream
 * unchanged, every output byte-identical to v0.71 --
 * audio level-12 encode 0.921-0.965x v0.71 (mode 12/13
 * pitch trials share preparation through an exact cache;
 * a mode 13 trial keeping no 3-tap segment splices the
 * cached mode 12 substream; recovers roughly a third to
 * a half of the level-12/level-11 overhead; level 11
 * neutral, decode untouched); video encode paired
 * 0.991x footage / 0.978x noise single-thread
 * (binary-row memo in exact_cost, texture/ball neutral
 * pooled, decode untouched). Container stays v39 with
 * audio, v32/v3 video-only.
 * v0.71: container v39 for streams with
 * audio -- coded audio payload v13 (entropy mode 13,
 * 3-tap pitch-adaptive) exact-chosen at encode level
 * 12, so no audio frame regresses vs v0.70 and levels
 * 0-11 are byte-identical to v0.70; piano 24-bit
 * -0.60%, ambient -0.20%, suite aggregate -0.077% vs
 * level 11, level-12 encode 1.025-1.164x level 11
 * disclosed, decode neutral. Video byte-identical
 * encode speed recovery (uni-layout tile_residuals
 * clones, exact_cost swap deltas via difference
 * tables; footage encode 0.995x, texture 0.984x
 * single-thread interleaved A/B, ball neutral,
 * decode untouched); video-only files byte-identical
 * v32/v3.
 * v0.70: container v38 for streams with
 * audio -- coded audio payload v12 (entropy mode 12,
 * pitch-adaptive) exact-chosen at encode level 11, so
 * no audio frame regresses vs v0.69 and levels 0-10 are
 * byte-identical to v0.69; piano 24-bit -0.70%,
 * electronic -0.55%, music 16-bit -0.16%, suite
 * aggregate -0.15% vs level 10, level-11 encode
 * +8..+34% and decode up to +43% on music where mode 12
 * replaces segmented Rice, disclosed. Video
 * byte-identical encode speed recovery (WW sign/nonzero
 * read from feat, __restrict__ tile arrays; footage
 * encode 0.994x, texture 0.995x single-thread
 * interleaved A/B, decode untouched); video-only files
 * byte-identical v32/v3.
 * v0.69: speed recovery only, bitstream
 * unchanged, every output byte-identical to v0.68 --
 * audio level-10 encode 0.944-0.980x v0.68 (mode 11
 * segmented-adaptive variants costed by proven
 * ideal-length interval, only possible winners
 * trial-encoded; level 9 and decode neutral); video
 * encode ~1% faster footage/texture, ~1.5% pan/noise
 * single-thread, ball neutral (rolling neighbour-class
 * registers in tile residuals and the adaptive trial
 * encoder, decode untouched). Also fixed
 * (pre-existing): segment-count OOB on audio frames
 * over 262144 samples; output changes only where the
 * encoder previously crashed. Container stays v37
 * with audio, v32/v3 video-only.
 * v0.68: container v37 for streams with
 * audio -- coded audio payload v11 (entropy mode 11,
 * segmented-adaptive) exact-chosen at encode level 10,
 * so no audio frame regresses vs v0.67 and levels 0-9
 * are byte-identical to v0.67; piano 24-bit -0.54%,
 * music 4-in-16-bit -0.39%, speech 8-in-16-bit -0.35%,
 * music 16-bit -0.11% vs level 9, level-10 encode
 * 1.15-1.39x level 9 and decode up to 1.29-1.31x on
 * speech where mode 11 replaces segmented Rice,
 * disclosed. Video byte-identical speed recovery
 * (adaptive-trial prob/update merge, sign8/7 table
 * contexts; encode ~0.5% faster footage/texture,
 * ~1% pan/noise single-thread, ball neutral, decode
 * untouched); video-only files byte-identical v32/v3.
 * v0.67: speed recovery only, bitstream
 * unchanged, every output byte-identical to v0.66 --
 * video encode faster (exact_cost swap-scan runner-up
 * rescan, binary split-search prune, eg difference
 * table; footage encode 0.959x, texture 0.913x
 * single-thread interleaved A/B, decode untouched);
 * audio encode 0.966-0.992x at levels 8-9 (level 4
 * neutral) and decode 0.942-0.980x
 * v0.66 (parent-context closed forms in modes 4/5,
 * parent tables deleted; extra_std shifted-pool
 * consistency guard, byte-identical; union pool
 * measured -0.19% best at +3-9% level-9 encode,
 * rejected). Container stays v36 with audio, v32/v3
 * video-only.
 * v0.66: container v36 for streams with
 * audio -- coded audio payload v10 (entropy modes 9/10,
 * shifted-stream standard candidates) exact-chosen at
 * encode level 9, so no audio frame regresses vs v0.65
 * and levels 0-8 are byte-identical to v0.65; on
 * 8-in-16-bit material music -6.10%, piano -7.11%,
 * ambient -6.58% vs level 8, gated-off material
 * identical; level-9 encode 1.07-1.12x level 8 on
 * qualifying material, disclosed. Video unchanged
 * (tail/old-mode row memo in exact_cost measured
 * slower, rejected); video-only files byte-identical
 * v32/v3.
 * v0.65: speed recovery only, bitstream
 * unchanged, every output byte-identical to v0.64 --
 * audio encode ~5-11% faster at levels 4-8 (exact
 * AVX2/FMA block residuals in adaptive trials, decode
 * untouched); video encode ~0.7-1.4% faster on
 * footage/texture (magnitude-row memo in exact_cost,
 * combined adaptive trial in the skip path).
 * v0.64: adaptive audio decode ~2-6% faster (per-mode
 * noinline residual loops, 64-bit renormalisation
 * window, exact AVX2/FMA LPC prediction).
 * v0.63: container v35 for streams with
 * audio -- coded audio payload v9 (entropy mode 8:
 * mode 4 contexts on wasted-bits-shifted samples)
 * exact-chosen at encode level 8, so no audio frame
 * regresses vs v0.62; on 16-in-24-bit wasted material
 * -0.29% aggregate vs level 7 (music -0.32%, beating
 * FLAC-12 by 4.3%), non-wasted material byte-identical
 * to level 7. Video encode speed: tail-event deferral,
 * byte-identical output (footage encode ~0.993x,
 * texture ~0.979x); video-only files byte-identical
 * v32/v3.
 * v0.62: speed recovery only, bitstream unchanged,
 * every output byte-identical to v0.61 -- audio
 * adaptive candidates costed by proven ideal-length
 * interval, only possible winners trial-encoded
 * (audio encode 0.68-0.86x at levels 5-7); video
 * sign+flag adaptive trials combined into one pass
 * (footage encode ~0.995x).
 * v0.61: container v34 for streams with
 * audio -- coded audio payload v8 (entropy mode 7
 * wasted-bits-shifted adaptive arithmetic) exact-chosen
 * at encode level 7, so no audio frame regresses vs
 * v0.60; on 16-in-24-bit wasted material -2.51% aggregate
 * vs level 6 (piano -15.9%), beating FLAC-12 by
 * 2.7-26.3%; material with no wasted channel in any
 * coupling byte-identical to level 6 (a coupled side
 * channel can have waste even when both source
 * channels are odd). Also fixes decoding of v0.59/v0.60
 * segmented-Rice payloads with a transient at a segment
 * boundary, which the v0.60 decoder rejected. Video
 * payloads unchanged; video-only files byte-identical
 * v32/v3.
 * v0.60: speed recovery only, bitstream unchanged --
 * containers v33/v32/v3 and every output byte-identical
 * to v0.59; level-6 audio encode 0.885-0.976x v0.59 on
 * the realistic suite, video skip-clone compile cost
 * trimmed.
 * v0.59: container v33 for streams with
 * audio -- coded audio payload v7 (entropy mode 6
 * segmented Rice, per-segment predictor refresh, plus
 * wasted-bits shifting for upconverted material)
 * exact-chosen at encode level 6, so no audio frame
 * regresses vs v0.58; on realistic generated material
 * 24-bit speech -1.46% and music -0.53% vs level 5,
 * beating FLAC-12 by 1.15% / 0.86% (16-bit speech
 * -0.61%, music -0.11%; 16-in-24-bit wasted-bits music
 * -51% vs level 5, beating FLAC-12 by 3.6%). Video
 * payloads unchanged;
 * video-only files byte-identical v32/v3.
 * v0.58: container v32 for 8-bit RGB --
 * adaptive-arithmetic flag stream exact-chosen jointly
 * with the adaptive sign stream per new-mode frame
 * (neither/sign/flag/both, shared signalling and
 * tile-length prefix deltas charged, so no frame
 * regresses); footage -0.061%, texture -0.056%,
 * pan/ball/noise/demo unchanged; encode 1.029x/1.047x,
 * decode 1.109x/1.044x (1-thread/default, interleaved
 * A/B) disclosed. HDR/alpha stay v31 with audio / v3
 * video-only; audio payload v6 as in v31. Audio
 * validated vs FLAC on realistic generated material:
 * levels 4/5 beat FLAC-12 by 1.6-3.2% on noisy 16-bit,
 * 24-bit is the weak spot (speech24 +0.3% vs FLAC-12).
 * v0.57: speed recovery only, bitstream
 * unchanged, byte-identical output to v0.56 at every
 * level -- video encode skips the fused rANS sign step
 * when a provable bound shows the adaptive sign stream
 * wins (footage encode 0.962x 1-thread / 0.951x default,
 * interleaved A/B); audio mode-5 parent lookup tabulated
 * + residual/mono candidate caches (level-5 mono encode
 * 0.910x, stereo decode 0.935x, stereo encode ~0.97x).
 * Container stays v31 with audio / v30/v3 video-only.
 * v0.56: container v31 for streams with audio (coded
 * audio payload v6, exact-choice) + byte-identical
 * adaptive-sign speed recovery. v0.55: container v30 adaptive-arithmetic
 * sign stream exact-chosen per frame (footage -0.19%,
 * encode/decode CPU +5-9% on footage, disclosed) + audio
 * speed recovery byte-identical to v0.54 (encode ~4%
 * faster level 4, decode ~4% faster). v0.54: audio
 * encode/decode speed recovery,
 * bitstream unchanged from v0.53 (byte-identical output
 * at every encode level); container stays v29 with
 * audio, v25/v3 video-only. v0.53: container v29 coded audio payload
 * v5 for streams with audio; video payload unchanged,
 * audio encode ~1.76x v0.52 at the new level. v0.52:
 * audio encode speed recovery,
 * bitstream unchanged from v0.51 (byte-identical output
 * at every encode level); container stays v28 with
 * audio, v25/v3 video-only. v0.51: container v28 coded
 * audio payload v4
 * (refined adaptive-arithmetic contexts) for streams with
 * audio; video payload unchanged. v0.50: container v27
 * coded audio payload v3. v0.49:
 * container v26 coded audio payload v2. v0.48: speed recovery, bitstream unchanged
 * from v0.47 -- audio encode 6-19x faster (cached LPC
 * analysis + histogram Rice costing), AVX-512 present-row
 * scans; container stays v25. v0.47: container v25 coded
 * lossless audio,
 * 1-lane gate for small tiles, AVX2 encode clones; video
 * payload unchanged from v0.46; v0.46 speed recovery,
 * bitstream unchanged from v0.45; container v24 framing
 * over the v23 payload
 * codec: lane-gated rANS tiles (2 lanes for small coded
 * tiles), sign scheme 8 (sign3 x WW-sign), old-mode EG
 * dk=-2, plus the v0.45 encode speed work; over the v0.44
 * container v23 / v22 payload codec; v0.42:
 * eighth
 * exact-costed context schemes, old-mode quant shifts
 * 4-5 + EG-order choice, new-mode EG-order choice and
 * mode/MV variants 2a/2b via a second extension byte,
 * retuned gradient-branch predictor split by domain,
 * Ylift c2 coefficient 85/256, RGB branch-0/1 term and
 * encoder-only mode-decision calibration, over the
 * v0.41/v0.40 container v21 codec (v0.41 speed
 * recovery, bitstream unchanged from v0.40): chroma-lift
 * Ylift, RGB mode-shift bias splits, gradient-branch
 * predictor terms, mode/MV section variant, retuned
 * quantization sets, seventh exact-costed context
 * schemes and a flag-first payload, over the v0.39
 * container v20 codec: sixth
 * exact-costed context schemes, every quantization index
 * exact-costed, old-mode table quantization, trimmed
 * tile/stream signalling and an encoder-only keyframe
 * flip for (near-)all-intra predicted frames, over the
 * v0.36/v0.37 container v19 codec: a fifth per-stream
 * new-mode context scheme (flag checkerboard phase, sign
 * NN-sign x W-sign, magnitude wmag7 x nmag3, tail grad x
 * nmag5), per-frame exact-costed frequency-table
 * quantization for the flag/sign/magnitude streams, an
 * entropy-coded mode/MV section (written only when
 * smaller than the raw bitmaps), a retuned Ylift
 * cross-channel coefficient and a per-frame tile-edge
 * neighbour rule, over
 * the v18 schemes, v17 per-stream scheme choice and v16
 * packed table bitstreams, rich new-mode contexts chosen
 * per frame by exact costing (frame flag bit 3), on top
 * of five
 * per-tile colour transforms
 * (RGB / YCoCg-R / Gdiff / Rdiff / Ylift), the per-frame
 * entropy-mode choice with previous-frame hint, freq-opt
 * allocation, interleaved 4-state rANS and frame-pooled
 * tables) --- */
zvx_encoder *zvx_encoder_create(const zvx_video_info *video,
                                const zvx_audio_info *audio);
void zvx_encoder_destroy(zvx_encoder *enc);
/* Worst-case coded size of one frame (for sizing the output buffer). */
size_t zvx_encode_frame_max_size(const zvx_video_info *video);
/* Encode one frame into out (out_cap must hold the max size).
 * Predicted frame: motion-compensated against the previous frame.
 * The first frame, or one encoded without a previous frame, is
 * automatically a keyframe. RGB only, 8/10/12/16-bit, with or
 * without alpha; YCbCr is still rejected. 8-bit RGB without
 * alpha uses the v23 codec, framed as container v24
 * (per-tile gate among RGB /
 * YCoCg-R / Gdiff / Rdiff, or per-frame forced Ylift
 * transform, + MED/gradient-branch prediction +
 * frame-pooled packed-bitstream frequency tables with a
 * per-frame entropy-mode choice, entropy-based
 * intra/inter mode decision, bit-packed mode/MV section,
 * mode-shift intra bias); HDR or
 * alpha still use the v3 codec. (The coded frame payload
 * does not depend on the container version; the container
 * only frames it -- v45 with audio, v32/v3 video-only.) */
int zvx_encode_frame(zvx_encoder *enc, const zvx_frame *frame,
                     uint8_t *out, size_t out_cap, size_t *out_len);
/* Encode one frame as a keyframe (intra-only, no reference). */
int zvx_encode_keyframe(zvx_encoder *enc, const zvx_frame *frame,
                        uint8_t *out, size_t out_cap, size_t *out_len);

/* --- Decoder --- */
zvx_decoder *zvx_decoder_create(void);
void zvx_decoder_destroy(zvx_decoder *dec);
/* Container version of the files this decoder reads: 45
 * (v0.88-v0.105 with audio; v25 payload codec for 8-bit RGB,
 * v3 payload codec for HDR/alpha -- set the stream's video
 * info with zvx_decoder_set_video_info so HDR/alpha v45
 * payloads dispatch to the v3 codec, or set version 3),
 * 44 (v0.86/v0.87 with audio; same video dispatch),
 * 43 (v0.84/v0.85 with audio; same video dispatch),
 * 42 (v0.78-v0.83 with audio; same video dispatch),
 * 41 (v0.75-v0.77 with audio; same video dispatch),
 * 40 (v0.73/v0.74 with audio; same video dispatch),
 * 39 (v0.71/v0.72 with audio; same video dispatch),
 * 38 (v0.70 with audio; same video dispatch),
 * 37 (v0.68/v0.69 with audio; same video dispatch),
 * 36 (v0.66/v0.67 with audio; same video dispatch),
 * 35 (v0.63-v0.65 with audio; same video dispatch),
 * 34 (v0.61/v0.62 with audio; same video dispatch),
 * 33 (v0.59/v0.60 with audio; same video dispatch),
 * 32 (v0.58 8-bit RGB and video-only 8-bit RGB
 * v0.59+, v25 payload codec),
 * 31 (v0.56/v0.57 with audio; v24 payload codec for
 * 8-bit RGB, v3 payload codec for HDR/alpha),
 * 30 (v0.55 8-bit RGB, v24 payload codec),
 * 29 (v23 payload codec for 8-bit RGB -- for v26-v29
 * HDR/alpha files, whose payload is the v3 codec, set 3
 * or the video info),
 * 28 (v0.51/v0.52, coded audio payload v4),
 * 27 (v0.50, coded audio payload v3),
 * 26 (v0.49, coded audio payload v2),
 * 25 (v0.47/v0.48 8-bit RGB, coded audio payload v1),
 * 24 (v0.45/v0.46 8-bit RGB; v23 payload codec, packed
 * framing),
 * 23 (v0.44 8-bit RGB; v22 payload codec, compact framing),
 * 22 (v0.42/v0.43 8-bit RGB), 21 (v0.40/v0.41 files),
 * 20 (v0.38/v0.39 files),
 * 19 (v0.36/v0.37 files), 18 (v0.34/v0.35 files),
 * 17 (v0.31-v0.33 files),
 * 16 (v0.30 files),
 * 15 (v0.29 files), 14
 * (v0.28 files), 13
 * (v0.26/v0.27 files), 12
 * (v0.19-v0.25 files), 11
 * (v0.18 files), 10
 * (v0.16/v0.17 files), 9
 * (v0.15 files), 8 (v0.13/v0.14 files), 7 (v0.12 files), 6
 * (v0.11 files), 5 (v0.10 files), 4 (v0.8/v0.9 files), 3
 * (v0.4+ HDR/alpha files), 2 (v0.3 files) or 1 (v0.2 files,
 * single-tile Rice format). Defaults to
 * ZVX_CONTAINER_VERSION (8-bit RGB dispatch until video
 * info is set). */
void zvx_decoder_set_container_version(zvx_decoder *dec, int version);
/* Stream descriptors for payload dispatch: containers
 * v26-v45 carry the v25/v24/v23 payload codec for 8-bit
 * RGB and the v3 payload codec for HDR/alpha, which the
 * frame payload alone does not distinguish. Call this with
 * the video info from zvx_read_header_ex (zvxdec does);
 * without it, v33-v45 dispatch as 8-bit RGB except that an
 * alpha
 * plane pointer selects the v3 codec. */
void zvx_decoder_set_video_info(zvx_decoder *dec,
                                const zvx_video_info *video);
/* Decode one coded frame payload into frame. frame must have width,
 * height and planes[0..2] allocated (stride = width samples);
 * planes[3] must be allocated too when the payload carries alpha.
 * Predicted frames decode against the previously decoded frame,
 * which the decoder keeps internally. */
int zvx_decode_frame(zvx_decoder *dec, const uint8_t *data, size_t len,
                     zvx_frame *frame);
/* Check the 4 magic bytes. Returns ZVX_OK or ZVX_ERR_BAD_MAGIC. */
int zvx_check_magic(const uint8_t *data, size_t len);

/* --- Container I/O (see SPEC.md section 3) --- */
/* Container version for a video-only stream: 32 for 8-bit
 * RGB without alpha (v25 payload codec with the
 * exact-chosen adaptive-arithmetic flag/sign streams), 3
 * for HDR or alpha. */
int zvx_container_version_for(const zvx_video_info *video);
/* Container version for a stream with this audio (NULL for
 * none): 45 whenever audio is present, for every video
 * type (coded audio payload v19; v25 video payload for
 * 8-bit RGB, v3 video payload for HDR/alpha); video-only
 * 32 for 8-bit RGB, 3 for HDR/alpha. Pair with
 * zvx_write_header / zvx_write_header_ex and a container
 * state of the same version. */
int zvx_container_version_for_stream(const zvx_video_info *video,
                                     const zvx_audio_info *audio);
/* Write the file header + stream descriptors. audio may be NULL. */
int zvx_write_header(FILE *f, const zvx_video_info *video,
                     const zvx_audio_info *audio);
/* Like zvx_write_header, with an explicit container version:
 * either zvx_container_version_for_stream(video, audio)
 * (45 with audio, 32/3 video-only; the zvx_write_header
 * behaviour), or 25, 26, 27, 28, 29, 30, 31, 32, 33, 34,
 * 35, 36, 37, 38, 39, 40, 41, 42, 43, 44 or 45 for compatibility writing (25,
 * 30 and 32 are 8-bit RGB without alpha only; 31, 33, 34,
 * 35, 36, 37, 38, 39, 40, 41, 42, 43, 44 and 45 carry
 * every video
 * type).
 * Old-version
 * output is byte-identical to the release that introduced
 * it. */
int zvx_write_header_ex(FILE *f, const zvx_video_info *video,
                        const zvx_audio_info *audio, int version);

/* Sequential container state for frame headers. Container v24
 * frame headers are one packed uvarint, (payload_len << 2) |
 * tag (tag bit 0 = audio, bit 1 = explicit frame number
 * follows as a uvarint); container v23 headers are a tag byte
 * ('V'/'A', or lowercase 'v'/'a' for explicit) plus a uvarint
 * payload length. In both, the frame number is
 * implicit: video and audio frames each count up from 0 in
 * file order, so interleaved audio keeps its own numbering.
 * A frame whose number is not the next implicit one (a gap, a
 * restart) is written with the lowercase tag and an explicit
 * uvarint frame number, so any numbering stays representable.
 * The state tracks the next implicit number per type; after a
 * seek, set the counters from the index entry landed on (video:
 * that entry's frame_no; audio: one past the last audio entry
 * before it, or 0) before reading further frames. For container
 * versions <= 22 the _ex functions read/write the legacy
 * 12-byte frame header and keep the counters in sync. */
typedef struct {
    int version;                 /* container version, 1..45 */
    uint32_t next_video_frame_no;
    uint32_t next_audio_frame_no;
    int last_audio_coded;        /* set by zvx_read_frame_ex:
                                    the frame just read was a
                                    coded audio frame (v25-v45) */
} zvx_container_state;

void zvx_container_state_init(zvx_container_state *state, int version);
/* Write one frame header for the state's container version.
 * type is 'V' (video) or 'A' (audio). */
int zvx_write_frame_header_ex(FILE *f, zvx_container_state *state,
                              uint8_t type, uint32_t frame_no,
                              uint32_t payload_len);
/* Legacy 12-byte frame header (container <= 22 only). Returns
 * ZVX_ERR_BAD_PARAM on a v23/v24 file, and also when the container
 * version cannot be determined from the stream (write-only or
 * non-seekable, or no header written yet) — use
 * zvx_write_frame_header_ex with an explicit state there. */
int zvx_write_frame_header(FILE *f, uint8_t type, uint32_t frame_no,
                           uint32_t payload_len);
/* Read the file header + stream descriptors. audio is filled only
 * when *has_audio comes back 1. *version reports the container
 * version (1..45). */
int zvx_read_header_ex(FILE *f, zvx_video_info *video,
                       zvx_audio_info *audio, int *has_audio,
                       int *version);
/* Same as zvx_read_header_ex, without the version. */
int zvx_read_header(FILE *f, zvx_video_info *video,
                    zvx_audio_info *audio, int *has_audio);
/* Read one frame for the state's container version: type, frame
 * number and a malloc'd payload the caller must free. Returns
 * ZVX_ERR_EOF at a clean end of file, ZVX_ERR_CORRUPT on a
 * truncated or implausible frame header/payload. */
int zvx_read_frame_ex(FILE *f, zvx_container_state *state,
                      uint8_t *type, uint32_t *frame_no,
                      uint8_t **payload, size_t *payload_len);
/* Legacy frame reader (container <= 22 only). Returns
 * ZVX_ERR_BAD_PARAM on a v23/v24 file, and also when the container
 * version cannot be determined (non-seekable stream); use
 * zvx_read_frame_ex with the version from zvx_read_header_ex. */
int zvx_read_frame(FILE *f, uint8_t *type, uint32_t *frame_no,
                   uint8_t **payload, size_t *payload_len);
/* Write one audio frame (container v25-v45):
 * interleaved PCM (16/24-bit LE per the audio descriptor)
 * is lossless-coded (fixed/LPC prediction + Rice
 * residuals, exact-costed per frame; v26 also exact-costs
 * left/side and right/side coupling and context Rice; v27
 * also exact-costs adaptive binary arithmetic residual
 * coding, payload v3; v28 also exact-costs the refined-
 * context payload v4; v29/v30 also exact-cost payload
 * v5; v31/v32 also exact-cost payload v6, entropy
 * mode 5; v33 also exact-costs payload v7, segmented
 * Rice; v34 also exact-costs payload v8, wasted-bits
 * adaptive; v35 also exact-costs payload v9, mode 4
 * contexts on wasted-bits-shifted samples; v36 also
 * exact-costs payload v10, modes 9/10 shifted-stream
 * standard candidates; v37 also exact-costs payload
 * v11, mode 11 segmented-adaptive; v38 also exact-costs
 * payload v12, mode 12 pitch-adaptive; v39 also
 * exact-costs payload v13, mode 13 3-tap
 * pitch-adaptive; v40 also exact-costs payload v14,
 * modes 14 segmented pitch-adaptive and 15 weighted
 * coupling; v45 also exact-costs payload v19, mode 20
 * pc-to-11 contexts; v44 exact-costs payload v18, mode 19
 * segmented FIR weighted coupling; v43 exact-costs
 * payload v17, mode 18 FIR weighted coupling; v42
 * exact-costs payload v16, mode 17
 * fine-gain weighted coupling; v41 exact-costs payload v15, mode 16
 * pitch segment/lag variants) and written
 * coded only when strictly smaller than the PCM form
 * including header signalling, so a frame never regresses.
 * Coded frames are signalled by an explicit frame number
 * with bit 31 set (the low 31 bits are the frame number,
 * which must be < 2^31); PCM frames are byte-identical to
 * v24. A v25 state emits exactly the v0.48 payload, a
 * v26 state exactly the v0.49 payload, a v27 state
 * exactly the v0.50 payload, a v28 state exactly the
 * v0.51/v0.52 payload and a v29/v30 state exactly the
 * v0.53-v0.55 payload.
 * *coded_out (when non-NULL) reports the form written and
 * *payload_len_out its payload length, for index entries.
 * Recommended frame size is ~4096 samples per channel. */
int zvx_write_audio_frame(FILE *f, zvx_container_state *state,
                          const zvx_audio_info *audio,
                          uint32_t frame_no, const uint8_t *pcm,
                          size_t pcm_len, int *coded_out,
                          uint32_t *payload_len_out);
/* Expand a coded audio payload (state.last_audio_coded after
 * zvx_read_frame_ex) to interleaved PCM. *pcm_len_out is the
 * PCM length; when pcm is NULL only the length is reported.
 * Returns ZVX_ERR_CORRUPT on an invalid payload. */
int zvx_decode_audio_payload(const uint8_t *data, size_t len,
                             const zvx_audio_info *audio,
                             uint8_t *pcm, size_t pcm_cap,
                             size_t *pcm_len_out);

#ifdef __cplusplus
}
#endif

#endif /* ZVX_H */
