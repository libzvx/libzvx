/* codec23.c - v23 frame codec (ZVX v0.45, container
 * v24): the v22 frame codec with lane-gated rANS tiles
 * (tile header bits 4..5 lane code; 2 lanes for coded
 * tiles estimated under 4096 bytes, 4 otherwise, decoder
 * also accepts 1), sign scheme 8 (sign3 x WW-sign, 7290
 * contexts, ext bit 6 with sign field 3, exact-costed
 * including the ext byte), old-mode EG dk=-2 (old-field
 * EG choice 3), and the v0.45 encode speed work
 * (always_inline emit, pool/threading, exact-division
 * binary costing, AVX2 clones). Exact layout in
 * codec23.h; codec22.c is untouched and kept for
 * decoding v22/v23 containers. The v22 description
 * follows.
 *
 * v22 frame codec (ZVX v0.42, merged): the
 * v21 frame codec with Track B (Ylift c2 coefficient
 * floor(5*(R-G)/16) -> floor(85*(R-G)/256); domain-split
 * gradient-branch predictor retune -- transformed
 * (13*avg + 3*t + 8)/16 + trunc((NE-N)/5) +
 * trunc((W-WW)/8) + trunc((NE-NNE)/8) +
 * trunc((N-NW)/16) + trunc((W-NW)/16), hard clamp
 * [min, max], RGB (3*avg + t + 1)/4 + trunc((NE-N)/4) +
 * trunc((W-WW)/8) + trunc((NE-NNE)/16) +
 * trunc((N-NW)/16) + trunc((W-NW)/32), clamp
 * [min-2, max+2]; RGB branch-0/1 term
 * += trunc((W-WW)/16) per frame via ext bit 5;
 * encoder-only mode-decision lambda 20480, intra x1.025,
 * inter x1.20, motion multistart seeds) and Track A
 * (eighth exact-costed schemes flag7/sign7/mag7/tail5,
 * tail5 via ext2 bit 5; old-mode quant shifts 0..5
 * jointly exact-costed with an EG-order delta, old field
 * bits 3..4; new-mode EG-order choice flag/mag -1,
 * sign +1, tail -1/0/+1 via ext2; mode/MV section
 * variants 2a/2b via ext2 bits 6/7; all exact-costed
 * including the ext/ext2 bytes and, for EG, the scheme
 * field when it would not otherwise be written).
 * Exact layout in codec22.h. The v21 description
 * follows.
 *
 * v21 frame codec (ZVX v0.40, merged): the v20 frame
 * codec with Track B (chroma-lift DOM_YLIFT
 * c2 = (B-G) - floor(5*(R-G)/16) with cross term
 * round(4*r1/16) / round(9*r1/16) for |r1| >= 16 and a
 * gate that histograms the lifted channel 2; RGB-only
 * mode-shift bias splits (NW<W always, N<NW on all-intra
 * tiles, sparse tiles mixed); gradient-branch predictor
 * += trunc((N-NW)/16) + trunc((W-NW)/32); frame payload
 * drops the u32 w/h prefix) and Track A (mode/MV section
 * variant exact-costed vs base/raw, ext bit 3; quant sets
 * old {0,1,2,3}, mag {0,3,4,5}, sign {0,3,5,7}, flag
 * table EG(8-shift) constant; seventh exact-costed
 * schemes flag6/mag6/sign6/tail4, tail4 ext bit 4; ext
 * byte generalised to any mode, reserved bits rejected).
 * codec20.c is untouched and kept for decoding v20
 * files. The v20 description follows.
 *
 * v20 frame codec (ZVX v0.38, merged): the
 * v19 frame codec with (a) sixth exact-costed context
 * schemes, every quantization index exact-costed, and
 * old-mode table quantization (hidden_files/v038-size-a),
 * and (b) trimmed tile/stream signalling (1-byte tile
 * header, uvarint tile and new-mode stream lengths, tail
 * length derived) plus an encoder-only keyframe flip for
 * (near-)all-intra predicted frames
 * (hidden_files/v038-size-b; its variable tile geometry
 * was measured and deferred -- tiles stay 512x512). The
 * exact v20 frame/tile layout is in codec20.h. codec19.c
 * is untouched and kept for decoding v19 files. The v19
 * description follows.
 *
 * v19 frame codec (ZVX v0.36): the v18 frame
 * codec with a fifth flag/sign/magnitude context scheme
 * and a third tail scheme (flag 4 = flag 3 split by
 * checkerboard phase, sign 4 = base x NN-sign x W-sign,
 * mag 4 = base x wmag7 x nmag3, tail 2 = base x grad x
 * nmag5), per-frame frequency-table quantization for the
 * flag/sign/magnitude streams exact-costed jointly with
 * the scheme choice, and a 2-byte scheme/quant field
 * replacing the v18 scheme byte (see codec22.h for the
 * exact layouts; measured in hidden_files/v036-size-a),
 * plus, from hidden_files/v036-size-b: an entropy-coded
 * mode/MV section (frame flag bit 4 + uvarint length,
 * written only when strictly smaller than the raw v18
 * bitmaps), a retuned Ylift cross-channel coefficient
 * (r2 -= round(9*r1/16), round(14*r1/16) for |r1| >= 16)
 * and a per-frame tile-edge neighbour rule (flag bits
 * 5..6; bit 7 reserved and rejected).
 * codec18.c is untouched and kept for decoding v18 files.
 * The v18 description follows.
 *
 * v18 frame codec (ZVX v0.34): the v17 codec
 * with five format changes, all measured by exact costing /
 * real re-encodes in hidden_files/v034-size-a and
 * v034-size-b (footage -0.3% vs v0.33, texture -4%,
 * pan/ball/demo small wins, noise unchanged):
 *
 * 1. A fourth context scheme per new-mode stream except
 *    tail (scheme byte is now 2 bits per stream; tail
 *    values 2..3 are reserved and rejected): flag 3 is
 *    rich-lo + band3/inter split by wmag3 x nmag3 (2466),
 *    sign 3 is base x echsign x NN-sign class (2430),
 *    mag 3 is base x wmag5 x nmag3 (3780). nmag3 / NN-sign
 *    are the N / NN coded-residual classes (0 outside the
 *    tile). All schemes exact-costed per frame as in v17;
 *    sign/mag scheme-3 counts are histogrammed in their
 *    own NC_SIGN3 / NC_MAG3 arrays instead of expanding
 *    the sign/mag unions (smaller memset/pool/derive and
 *    histogram footprint; flag scheme 3 derives from the
 *    flag union, whose hi part gains the nmag3 split).
 * 2. Table Exp-Golomb orders retuned: binary (flag/sign)
 *    table freqs EG9 (was EG4), magnitude table freqs EG8
 *    (was EG4), with matching freq-opt costing (eg8_tab /
 *    snap8, binary split boundaries at v = 512 / 1536).
 *    Tail EG3 and old-mode EG4 unchanged.
 * 3. Gradient-branch predictor gains two gradient terms:
 *    grad_pred += trunc((W-WW)/8) + trunc((NE-NNE)/8) in
 *    every prediction core (scalar, SSE2, pair, AVX2).
 *    Gate / mode-decide keep their MED approximations, as
 *    scouted.
 * 4. Cross-channel residual prediction, Ylift intra only:
 *    coded r2 -= round(2 * r1_coded / 8) (both entropy
 *    modes; r1_coded is the mode-shift-adjusted channel-1
 *    residual). Neighbour-context features use the coded
 *    residuals on both sides; mode_shift_update keeps
 *    using the pre-cross r0.
 * 5. Encoder-only: ENT_INTER_LAMBDA 512 -> 16384 (the
 *    entropy cost model overvalues inter; 20480 measured
 *    slightly better but sits nearer the pan cliff at
 *    24576, so 16384 is the conservative step).
 *
 * codec17.c is untouched and kept for decoding v17 files.
 * The v17 description follows.
 *
 * v17 frame codec (ZVX v0.31): the v16 codec
 * with per-stream new-mode context schemes (v031-size;
 * exact costing on the real encoder's residuals, then real
 * re-encodes; footage -0.052% vs v0.30, texture -16.6%,
 * pan/ball/demo/noise unchanged). Each new-mode stream
 * (flag/magnitude/sign/tail) picks one of a small scheme
 * set per frame by exact costing, signalled in a scheme
 * byte present iff frame flag bit 3 is set (all-base
 * frames omit it); see codec22.h for the scheme
 * definitions. The encoder histograms union contexts per
 * stream and derives every scheme's counts by summation.
 * codec16.c is untouched and kept for decoding v16 files.
 * The v16 description follows.
 *
 * v16 frame codec (ZVX v0.30): the v15 codec
 * (five colour transforms with the per-frame Ylift policy,
 * neighbour-feature new-mode contexts, frame-pooled rANS
 * tables, per-frame entropy-mode choice with previous-frame
 * hint, interleaved 4-state rANS tile streams) with three
 * format changes, all measured in hidden_files/v030-size
 * (exact costing on the real encoder's residuals, then real
 * re-encodes; footage -1.140% vs v0.29, pan -6.05%, ball
 * -13.68%, demo -13.52%, noise unchanged):
 *
 * 1. Packed table bitstreams. Each (transform, set) pooled
 *    frequency table set is one bitstream, byte-aligned only
 *    at the end of the set, instead of per-context
 *    byte-aligned count + gap/freq fields. Binary (flag/sign)
 *    contexts use an esc-min code: v = min(f1, 4096 - f1);
 *    v = 0 (including empty) is 2 bits (escape + side), else
 *    1 escape bit + EG4(v - 1) + side bit (side omitted at
 *    v = 2048). Magnitude contexts: 1-bit empty escape, else
 *    1 + 8-bit bitmap over symbols 1..8 + EG4(freq - 1) for
 *    every present symbol except the last, whose frequency
 *    is derived from the 4096 sum. Generic (tail / old-mode)
 *    contexts: 1-bit empty escape, else 1 +
 *    EG_count(count - 1) + EG0 gaps + EGk(freq - 1) except
 *    the last present symbol (derived); tail k = 3,
 *    count_k = 2, old mode k = 4, count_k = 0. Empty
 *    contexts cost 2 bits (binary) or 1 bit (magnitude /
 *    generic). Freq-opt costing prices this format exactly.
 * 2. Rich new-mode contexts, chosen per frame by exact
 *    costing against the v15 base contexts (frame flag
 *    bit 3, new mode only): flag base<384 split by
 *    grad x branch (384*6 + 18 = 2322 contexts; the
 *    band3/inter 18 unsplit), sign base split by
 *    channel-0 sign class x current-magnitude class
 *    (270*12 = 3240); magnitude/tail unchanged. The encoder
 *    histograms the rich contexts always and derives the
 *    base counts by summation, so content where rich
 *    regresses keeps the base scheme.
 * 3. Gradient-branch predictor:
 *    grad_pred = (3*AVG(W,N) + (W+N-NW) + 1)/4 + (NE-N)/8
 *    with AVG = (W+N+1)/2 and C truncating division
 *    throughout, in both entropy modes (scalar and SSE2
 *    cores identical).
 *
 * The v030 speed merge adds two-pixel SSE2 encode
 * prediction (the pair core implements the v16 predictor
 * above exactly), present-symbol SSE2 zero-block scanning,
 * zero-row pointer rotation in encode/decode, fused-encode
 * flag lane locals, and branchless previous-magnitude
 * class -- all byte-identical to the size-track v16
 * encoder. codec15.c is untouched and kept for decoding
 * v15 files. Everything else is the v13-v15 codec below,
 * unchanged.
 *
 * The exact v18 frame format is documented in codec22.h.
 *
 * The v13 codec (ZVX v0.26): the v12 codec
 * (frame-pooled rANS frequency tables, per-tile choice among
 * RGB / YCoCg-R / Gdiff / Rdiff, entropy mode decision,
 * bit-packed mode/MV section, mode-shift intra bias,
 * interleaved 4-state rANS tile streams) with three changes,
 * all measured in hidden_files/v026-size (exact costing on
 * the real encoder's residuals) and v026-speed:
 *
 * 1. A per-frame entropy-mode choice. The old mode is the
 *    v12 60/234-context zigzag-symbol structure. The new
 *    mode splits each residual into a zero flag (1746 binary
 *    contexts: the 234 base split by W-residual-zero,
 *    N-residual-zero and W == NW on band < 3 intra), a
 *    magnitude capped at 8 with an escape to a tail symbol
 *    (234 magnitude contexts, 12 band x channel tail
 *    contexts) and a sign bit (336 binary contexts), coded
 *    as four separate interleaved 4-state rANS streams per
 *    tile. The encoder exact-costs both modes from the same
 *    histograms (quantized cross-entropy + exact table
 *    bytes + per-tile stream overhead, with the raw-tile
 *    fallback applied per tile) and writes the winner:
 *    footage -3.9%, pan/ball keep the old mode every frame.
 * 2. Frequency tables are coded with order-2 Exp-Golomb
 *    freq fields (gap stays order-0) and the 4096 budget is
 *    allocated by min(normalize, freq-opt) per context,
 *    where freq-opt is a table-byte-aware local search
 *    (exact candidate search for binary contexts). Pan
 *    -2.5%, ball -8.2% with (1) protecting them.
 * 3. The intra predictor is AVG(W, N) in the MED gradient
 *    branch (branch 2) instead of W + N - NW, in both
 *    entropy modes: footage -0.35% on top, pan/ball
 *    measured exactly neutral. Branches 0/1 keep MED, so
 *    P(0) where MED is exact is preserved. The mode
 *    decision and transform gate still cost with MED
 *    residuals (approximations, as measured).
 *
 * Plus the v026-speed wins: SSE2 entropy costing in the
 * mode decision (guarded, scalar fallback, decisions
 * unchanged) and the codec11 zigzag unification.
 * codec12.c is untouched and kept for decoding v12 files. */
#include "codec23.h"
#include "codec5.h" /* YCoCg-R */
#include "rans.h"

#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#if defined(__SSE2__)
#include <emmintrin.h>
#endif
#if (defined(__x86_64__) || defined(__i386__)) && \
    (defined(__GNUC__) || defined(__clang__))
#include <immintrin.h>
#define ZVX_HAVE_AVX2_RT 1
#else
#define ZVX_HAVE_AVX2_RT 0
#endif
#include <stdio.h>
#include <stdlib.h>
#if defined(_SC_NPROCESSORS_ONLN)
#include <unistd.h>
#endif
#include <string.h>
#include <math.h>
/* Measurement env (v0.36): ZVX_EDGE_FORCE=0..3 forces the
 * tile-edge neighbour variant (read per frame in
 * edge_choose, like ZVX_TPOLICY / ZVX_SCHEME, so tests can
 * setenv it); unset (the default) is the per-frame encoder
 * choice. The v0.36 scouting envs ZVX_MODE_LAMBDA /
 * ZVX_ENT_M were removed at merge time: their defaults
 * (lambda 16384, ent_cost m=8) are the shipped constants. */

#if defined(__GNUC__) || defined(__clang__)
#define ZVX_LIKELY(x) __builtin_expect(!!(x), 1)
#define ZVX_UNLIKELY(x) __builtin_expect(!!(x), 0)
#define ZVX_PREFETCH(p) __builtin_prefetch((p), 0, 1)
#else
#define ZVX_LIKELY(x) (x)
#define ZVX_UNLIKELY(x) (x)
#define ZVX_PREFETCH(p) do { } while (0)
#endif
#if defined(__GNUC__) || defined(__clang__)
#define ZVX_ALWAYS_INLINE inline __attribute__((always_inline))
#define ZVX_ALIGNED64 __attribute__((aligned(64)))
#else
#define ZVX_ALWAYS_INLINE inline
#define ZVX_ALIGNED64
#endif

#define TILE_SIZE 512u
#define BLOCK_SIZE 16u
#define MV_RANGE 32

/* Same sanity limits as the v1 codec. */
#define ZVX_MAX_DIM 16384u
#define ZVX_MAX_PIXELS 268435456u

/* ------------------------------------------------------------------ */
/* Small helpers.                                                     */
/* ------------------------------------------------------------------ */

static void write_u32le(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v & 0xffu);
    p[1] = (uint8_t)((v >> 8) & 0xffu);
    p[2] = (uint8_t)((v >> 16) & 0xffu);
    p[3] = (uint8_t)((v >> 24) & 0xffu);
}

static uint32_t read_u32le(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

/* Context schemes (see codec22.h for the exact layouts).
 * prev is whether the previous coded symbol in tile raster
 * order (channels interleaved) was nonzero, 0 at the tile
 * start; a zigzag symbol is 0 exactly when the coded
 * residual was 0. Scheme 0 is the v10 60-context model;
 * scheme 1 is the 234-context model. The encoder always
 * histograms 234 contexts and derives the 60 counts by
 * summation through ctx234_to_60. */
#define ZVX_NCTX60 60
#define ZVX_NCTX234 234

/* New entropy mode contexts (see codec22.h). Base scheme
 * (v15): flag 402, magnitude 252 (alphabet 9: magnitudes
 * 1..7 plus escape 8; symbol 0 unused), sign 270, tail 12
 * (alphabet 511: tail = magnitude - 8, magnitude <= 510).
 * v17: each of the four streams has its own per-frame
 * exact-costed context scheme (scheme byte after the frame
 * flags, new mode only):
 *   flag 0 base 402; 1 rich + W-magnitude split of the
 *     band3/inter contexts (384*6 + 18*7 = 2430);
 *     2 base split by W-magnitude class everywhere
 *     (402*7 = 2814); 3 rich-lo + band3/inter split by
 *     wmag3 x nmag3 (2304 + 18*9 = 2466).
 *   sign 0 base 270; 1 channel-0 sign x current-magnitude
 *     class 3 (270*9 = 2430); 2 W-sign x current-magnitude
 *     class 2 (270*6 = 1620); 3 channel-0 sign x NN-sign
 *     class (270*9 = 2430).
 *   mag 0 base 252; 1 previous-magnitude class 6 in place
 *     of the 4-class pmc (63*6 = 378); 2 base split by
 *     W-magnitude class 7 (252*7 = 1764); 3 base split by
 *     wmag5 x nmag3 (252*15 = 3780).
 *   tail 0 base 12; 1 grad x W-magnitude class 5
 *     (12*10 = 120); schemes 2..3 reserved.
 * v19 adds, exact-costed per frame like the rest:
 *   flag 4 flag-3 contexts split by checkerboard phase
 *     (2466*2 = 4932), sign 4 base x NN-sign x W-sign
 *     (270*9 = 2430), mag 4 base x wmag7 x nmag3
 *     (252*21 = 5292), tail 2 base x grad x nmag5
 *     (12*10 = 120); tail scheme 3 reserved. Flag 4 /
 *     mag 4 / tail 2 counts are histogrammed separately
 *     (NC_FLAG4 / NC_MAG4 / NC_TAIL2); sign 4 shares the
 *     combined sign34 array (v0.37, below).
 * v19 also exact-costs a frequency-table quantization
 * shift per flag/sign/mag stream (see codec22.h).
 * wmag3/nmag3 are magnitude classes with cuts 1/3 of the
 * W / N coded residual (0 outside the tile); NN-sign is
 * the sign class of the coded residual two rows up (0
 * above the tile's second row).
 * W-magnitude class 7 of the W residual magnitude:
 * 0 / 1 / 2 / 3 / 4-5 / 6-7 / >=8 (0 at the tile's left
 * edge); class 5 merges 2-3 and 4-7. W-sign class is
 * zero/pos/neg of the W residual (0 at the left edge).
 * The encoder histograms, per stream, the finest
 * partitions the schemes refine and derives every other
 * scheme's counts by summation in the costing job
 * (v0.37 layout; before, mag/sign scheme-3 counts and
 * the mag union were histogrammed separately too):
 *   flag union 384*42 + 18*21 = 16506 (base x grad/branch
 *     x wmag7; band3/inter x wmag7 x nmag3) for schemes
 *     0..3, plus flag 4 separately,
 *   sign union 270*36 = 9720 (base x ech x curmag4 x
 *     wsign3) for schemes 0..2, plus the combined
 *     sign34 array 270*27 = 7290 (base x ech x nnsign3 x
 *     wsign3) for schemes 3 (sum wsign3) and 4 (sum ech),
 *   mag scheme 1 (378, magbase x prevmag6) and mag 4
 *     (5292) histogrammed; schemes 0/2/3 are summations
 *     of mag 4 (see derive_all_schemes),
 *   tail union 120 (the grad/wmag5 scheme itself) plus
 *     tail 2 separately.
 * aux still packs the v16 rich contexts (flagrich12 |
 * signrich12 | tailctx4 | pmc2); phase B / qent derive the
 * chosen scheme's context from aux plus the W / previous
 * symbols in the packed array. The four union count arrays
 * of one transform share one allocation at NC_* offsets
 * (counts uint32, stride = alphabet size); the winning
 * schemes' frequencies share one allocation at NF_*
 * offsets (uint16, stride = alphabet size, sized for the
 * largest scheme of each stream); packed fc at PFC_*
 * offsets (strides 2 / 16 / 2 / 512). */
#define ZVX_NCTX_FLAG 402
#define ZVX_NCTX_SIGN 270
#define ZVX_NCTX_FLAG_RICH 2322
#define ZVX_NCTX_SIGN_RICH 3240
#define ZVX_NCTX_MAG 252
#define ZVX_NCTX_TAIL 12
#define ZVX_MAG_CAP 8
#define ZVX_MAG_SYMS 9
#define ZVX_TAIL_SYMS 511
#define SIGN_MEGA_NCTX 174960
#define TAIL_UNION_NCTX 120
/* v0.37 encode speed: the histogram layout drops every
 * array whose counts are an exact summation of another
 * histogrammed array. Magnitude histograms only scheme 1
 * (magbase x prevmag6, 378) and scheme 4 (5292): schemes
 * 0/2/3 are summations of scheme 4 (0 = sum wmag7/nmag3,
 * 2 = sum nmag3, 3 = sum over the wmag7 preimage of
 * wmag5), derived in derive_all_schemes. Sign histograms
 * the union plus one combined scheme-3/4 array
 * (signctx x ech x nnsign3 x wsign3, 7290): scheme 3 =
 * sum wsign3, scheme 4 = sum ech. That is two fewer
 * random-access increments per nonzero symbol (mag union
 * + mag3 + sign3 + sign4 -> mag1 + sign34) and a ~17%
 * smaller NC block to memset/pool; every scheme count is
 * the identical integer summation, so costs, winners and
 * bytes are unchanged. */
/* v0.39 encode speed: histogram only the finest
 * partitions and derive the rest (exact summations, so
 * scheme counts/costs/winners/bytes are unchanged):
 * flag schemes 4/5 share their lo rows (flagrich x phase)
 * and their hi rows are summations of one hi union
 * (hi x wmag7 x nmag3 x phase, 756 rows) -- one increment
 * per symbol instead of two; all six sign schemes are
 * summations of one mega union (base x ech x curmag4 x
 * nnsign3 x wsign3, 29160 rows) -- one increment per
 * nonzero symbol instead of three; tail schemes 0/1/2 are
 * summations of the tail-3 array -- one increment per
 * tail symbol instead of three, and the two 120x511 tail
 * arrays leave the per-tile histogram. NC_TOTAL drops
 * 597426 -> 479934 u32 (-20% memset/pool traffic). */
#define NC_FLAG2_OFF 0
#define NC_FLAG45_OFF (2814 * 2)
/* v0.46 encode speed (uni layout only): the flag45 lo rows
 * gain a wmag7 split (flagrich x wmag7 x phase, 32256 rows
 * at the layout end; hi union rows stay at row 4608) so
 * flag scheme 2 is a
 * summation of them and the per-symbol flag2 increment is
 * gone on uni frames. Small frames keep the v0.45 lo shape
 * (flagrich x phase, hi at row 4608) inside the same region;
 * the gap is memset/pooled but never read there. Likewise
 * the sign mega union gains a wwsign3 split on uni frames
 * (SIGN_MEGA_NCTX rows; small frames use the first 29160),
 * so sign scheme 8 is a summation and its per-nonzero
 * increment is gone; the uni layout drops the sign8 array.
 * Every scheme count is the identical integer summation, so
 * costs, winners and bytes are unchanged. */
#define NC_MAG1_OFF (NC_FLAG45_OFF + 5364 * 2)
#define NC_SIGN_MEGA_OFF (NC_MAG1_OFF + 378 * ZVX_MAG_SYMS)
#define NC_MAGU_OFF (NC_SIGN_MEGA_OFF + SIGN_MEGA_NCTX * 2)
#define NC_TAIL3_OFF (NC_MAGU_OFF + 26460 * ZVX_MAG_SYMS)
#define NC_FLAG6HI_OFF (NC_TAIL3_OFF + 600 * ZVX_TAIL_SYMS)
#define NC_TAIL4_OFF (NC_FLAG6HI_OFF + 1080 * 2)
/* v22: NC_TAIL4 holds the tail45 union (tail4ctx x 2 +
 * (NW residual magnitude > 0), 1200 rows; tail 4 derives
 * by summing the low bit, tail 5 is in place), then the
 * flag7 hi rows (2160) and the mag7 array (756 x 9). */
#define NC_FLAG7HI_OFF (NC_TAIL4_OFF + 1200 * ZVX_TAIL_SYMS)
#define NC_MAG7_OFF (NC_FLAG7HI_OFF + 2160 * 2)
#define NC_SIGN8_OFF (NC_MAG7_OFF + 756 * ZVX_MAG_SYMS)
/* Uni flag45 lo extension (flagrich x wmag7 x phase) lives
 * at the end of the uni layout, where sign8 used to be, so
 * small-frame offsets/sizes are unchanged from v0.45. The
 * hi union rows stay in the flag45 region at row 4608. */
#define NC_FLAG45EXT_OFF NC_SIGN8_OFF
#define NC_TOTAL (NC_FLAG45EXT_OFF + 32256 * 2)
/* v0.41: the union layout's fixed derive/qent/memset scans
 * only repay on large frames; below 262144 pixels the
 * encoder keeps the v0.40 histogram layout (same
 * allocation, old offsets). Flag2/flag45/mag1/sign-mega
 * offsets coincide; the rest differ. */
#define NC_MAG4_OLD_OFF (NC_SIGN_MEGA_OFF + 29160 * 2)
#define NC_MAG56_OLD_OFF (NC_MAG4_OLD_OFF + 5292 * ZVX_MAG_SYMS)
#define NC_TAIL3_OLD_OFF \
    (NC_MAG56_OLD_OFF + 8820 * ZVX_MAG_SYMS)
#define NC_FLAG6HI_OLD_OFF \
    (NC_TAIL3_OLD_OFF + 600 * ZVX_TAIL_SYMS)
#define NC_SIGN6_OLD_OFF (NC_FLAG6HI_OLD_OFF + 1080 * 2)
#define NC_TAIL4_OLD_OFF (NC_SIGN6_OLD_OFF + 9720 * 2)
#define NC_FLAG7HI_OLD_OFF \
    (NC_TAIL4_OLD_OFF + 1200 * ZVX_TAIL_SYMS)
#define NC_MAG7_OLD_OFF (NC_FLAG7HI_OLD_OFF + 2160 * 2)
#define NC_SIGN8_OLD_OFF (NC_MAG7_OLD_OFF + 756 * ZVX_MAG_SYMS)
#define NC_TOTAL_OLD (NC_SIGN8_OLD_OFF + 7290 * 2)
/* Derive scratch counts area (u32): the largest
 * materialised set is tail schemes 0+1+2,
 * (12 + 120 + 120) * 511 = 128772. */
/* v22: tail derive materialises schemes 0+1+2+4
 * ((12+120+120+600) x 511) and the d[5] offset must stay
 * inside the scratch. */
#define DERIVE_SCRATCH_U32 741972
#define NF_FLAG_OFF 0
#define NF_MAG_OFF (6768 * 2)
#define NF_SIGN_OFF (NF_MAG_OFF + 8820 * ZVX_MAG_SYMS)
#define NF_TAIL_OFF (NF_SIGN_OFF + 9720 * 2)
#define NF_TOTAL (NF_TAIL_OFF + 1200 * ZVX_TAIL_SYMS)
#define PFC_FLAG_OFF 0
#define PFC_MAG_OFF (6768 * 2)
#define PFC_SIGN_OFF (PFC_MAG_OFF + 8820 * 16)
#define PFC_TAIL_OFF (PFC_SIGN_OFF + 9720 * 2)
#define PFC_TOTAL (PFC_TAIL_OFF + 1200 * 512)
/* Per-tile stream overhead charged in the mode costing and
 * the raw-fallback decision: old mode one 16-byte state
 * header; new mode four streams, each a 4-byte length plus
 * a 16-byte state header. */
#define TILE_STREAM_OLD 16
#define TILE_STREAM_NEW 80

/* Scheme context counts per stream (flag/sign/mag have
 * schemes 0..4, tail 0..2 with 3 reserved). */
static const int flag_scheme_nctx[8] = { 402, 2430, 2814, 2466,
                                         4932, 5148, 5688, 6768 };
static const int sign_scheme_nctx[9] = { 270, 2430, 1620, 2430,
                                         2430, 4860, 9720, 4860,
                                         7290 };
static const int mag_scheme_nctx[8] = { 252, 378, 1764, 3780,
                                        5292, 5292, 8820, 756 };
static const int tail_scheme_nctx[6] = { 12, 120, 120, 600, 600,
                                         1200 };

/* v19 table quantization options per stream (table-set
 * order flag/mag/sign/tail): the shift each quant index
 * means, and the subset of indices the encoder
 * exact-costs per frame. Every coded frequency is a
 * multiple of 1 << shift; the table bitstream codes the
 * divided frequencies with the Exp-Golomb order reduced
 * by the shift. The decoder accepts every index; the
 * encoder exact-costs every index per frame (since
 * v0.38). */
static const int stream_nquant[4] = { 4, 4, 4, 3 };
static const int stream_quant_idx[4][4] = {
    { 0, 1, 2, 3 }, /* flag: shifts 0, 2, 3, 4 */
    { 0, 1, 2, 3 }, /* mag: shifts 0, 3, 4, 5 */
    { 0, 1, 2, 3 }, /* sign: shifts 0, 3, 5, 7 */
    { 0, 1, 2, 0 }, /* tail: shifts 0, 1, 2 */
};
static const int stream_quant_shift[4][4] = {
    { 0, 2, 3, 4 }, /* flag */
    { 0, 3, 4, 5 }, /* mag */
    { 0, 3, 5, 7 }, /* sign */
    { 0, 1, 2, 0 }, /* tail */
};
/* v20 old-mode table quantization shifts by quant index
 * (exact-costed per frame jointly with the 60/234 scheme
 * choice; signalled in a 1-byte field when nonzero). */
static const int old_quant_shift[6] = { 0, 1, 2, 3, 4, 5 };

/* W-magnitude classes (v17). */
static inline int wmag7_class(int mag)
{
    return mag <= 0 ? 0 : mag == 1 ? 1 : mag == 2 ? 2
           : mag == 3 ? 3 : mag <= 5 ? 4 : mag <= 7 ? 5 : 6;
}
static inline int wmag5_from7(int w7)
{
    static const int8_t m[7] = { 0, 1, 2, 2, 3, 3, 4 };
    return m[w7];
}
/* Magnitude class 3 (cuts 1/3: 0 / 1-2 / >=3) from the
 * wmag7 class, and directly from a zigzag symbol (the
 * N-residual feature); sign class of a zigzag symbol
 * (the NN-residual feature). */
static inline int wmag3_from7(int w7)
{
    static const int8_t m[7] = { 0, 1, 1, 2, 2, 2, 2 };
    return m[w7];
}
static inline int mag3_of_sym(uint32_t sym)
{
    /* magnitude (sym+1)/2: 0 -> 0, 1..2 -> 1, >=3 -> 2 */
    return (int)((sym != 0) + (sym > 4));
}
static inline int sign3_of_sym(uint32_t sym)
{
    return sym == 0 ? 0 : 1 + (int)(sym & 1u);
}
/* Magnitude class 5 (cuts 1/2/4/8) of a zigzag symbol
 * (the v19 tail-2 N-residual feature). */
static inline int mag5_of_sym(uint32_t sym)
{
    /* Saturates at magnitude 8 (symbol 15), like
     * wmag7_of_sym: table values are the threshold-sum
     * formula's for every symbol. */
    static const int8_t m[16] = { 0, 1, 1, 2, 2, 2, 2, 3,
                                  3, 3, 3, 3, 3, 3, 3, 4 };
    return m[sym < 15 ? sym : 15];
}
static inline int mag3_from5(int m5)
{
    static const int8_t m[5] = { 0, 1, 1, 2, 2 };
    return m[m5];
}
/* Previous-magnitude class 6 (0 / 1 / 2 / 3-5 / 6-7 /
 * >=8) and the v15 pmc it refines (0 / 1-2 / 3-5 / >=6). */
static inline int prevmag6_class(int prev_mag)
{
    return (prev_mag > 0) + (prev_mag > 1) + (prev_mag > 2) +
           (prev_mag > 5) + (prev_mag > 7);
}
/* Class of a zigzag symbol directly (v0.32): magnitude
 * classes saturate at magnitude 8 (symbol 15), so a
 * 16-entry table indexed by min(sym, 15) replaces the
 * (sym + 1) >> 1 plus class-table chain on hot paths.
 * Values are wmag7_class / prevmag6_class of the symbol's
 * magnitude for every symbol. */
static inline int wmag7_of_sym(uint32_t sym)
{
    static const int8_t m[16] = { 0, 1, 1, 2, 2, 3, 3, 4,
                                  4, 4, 4, 5, 5, 5, 5, 6 };
    return m[sym < 15 ? sym : 15];
}
static inline int prevmag6_of_sym(uint32_t sym)
{
    static const int8_t m[16] = { 0, 1, 1, 2, 2, 3, 3, 3,
                                  3, 3, 3, 4, 4, 4, 4, 5 };
    return m[sym < 15 ? sym : 15];
}
static inline int pmc_from_prevmag6(int p6)
{
    static const int8_t m[6] = { 0, 1, 1, 2, 3, 3 };
    return m[p6];
}
static inline int curmag3_from4(int c4)
{
    return c4 < 2 ? c4 : 2;
}

/* Rich -> base context maps (v16): flag rich<2304 is
 * base*6 + grad*3 + branch, rich>=2304 is the unsplit
 * band3/inter base 384 + (rich - 2304); sign rich is
 * base*12 + echsign*4 + curmag4. */
static inline int flag_base_ctx(int rich)
{
    return rich < 2304 ? rich / 6 : 384 + (rich - 2304);
}
static inline int sign_base_ctx(int rich)
{
    return rich / 12;
}

/* Union context ids (v17 histogramming) and the scheme
 * context each union row belongs to (costing derivation
 * and large-tile qent). gb = grad*3 + branch. */
static inline int sign_union_ctx(int signbase, int ech,
                                 int curmag4, int wsign3)
{
    return signbase * 36 + (ech * 4 + curmag4) * 3 + wsign3;
}
static inline int sign_scheme_ctx_from_union(int u, int scheme)
{
    int base = u / 36, rem = u % 36;
    int ech = rem / 12, curmag4 = (rem % 12) / 3, wsign3 = rem % 3;
    if (scheme == 0)
        return base;
    if (scheme == 1)
        return base * 9 + ech * 3 + curmag3_from4(curmag4);
    return base * 6 + wsign3 * 2 + (curmag4 == 3);
}
static inline int tail_union_ctx(int tailctx, int grad, int wmag7)
{
    return tailctx * 10 + grad * 5 + wmag5_from7(wmag7);
}
static inline int tail_scheme_ctx_from_union(int u, int scheme)
{
    return scheme == 0 ? u / 10 : u;
}

/* Magnitude scheme-context tables (v0.32 encode speed):
 * mag_s0_tab[magbase * 6 + prevmag6] is the scheme-0 mag
 * context (magbase * 4 + pmc_from_prevmag6(prevmag6)) and
 * mag_s2_tab[...] is that times 7 (the scheme-2 base
 * before + wmag7), generated from mag_scheme_ctx_comp's
 * formula over all 63 * 6 inputs, so contexts, costs and
 * bytes are unchanged. (Flag/sign context tables were
 * measured and dropped: no footage gain over the formulas
 * once the other changes were in, and ball regressed.) */
static const uint16_t mag_s0_tab[378] = {
    0, 1, 1, 2, 3, 3, 4, 5, 5, 6, 7, 7, 8, 9, 9, 10,
    11, 11, 12, 13, 13, 14, 15, 15, 16, 17, 17, 18, 19, 19, 20, 21,
    21, 22, 23, 23, 24, 25, 25, 26, 27, 27, 28, 29, 29, 30, 31, 31,
    32, 33, 33, 34, 35, 35, 36, 37, 37, 38, 39, 39, 40, 41, 41, 42,
    43, 43, 44, 45, 45, 46, 47, 47, 48, 49, 49, 50, 51, 51, 52, 53,
    53, 54, 55, 55, 56, 57, 57, 58, 59, 59, 60, 61, 61, 62, 63, 63,
    64, 65, 65, 66, 67, 67, 68, 69, 69, 70, 71, 71, 72, 73, 73, 74,
    75, 75, 76, 77, 77, 78, 79, 79, 80, 81, 81, 82, 83, 83, 84, 85,
    85, 86, 87, 87, 88, 89, 89, 90, 91, 91, 92, 93, 93, 94, 95, 95,
    96, 97, 97, 98, 99, 99, 100, 101, 101, 102, 103, 103, 104, 105, 105, 106,
    107, 107, 108, 109, 109, 110, 111, 111, 112, 113, 113, 114, 115, 115, 116, 117,
    117, 118, 119, 119, 120, 121, 121, 122, 123, 123, 124, 125, 125, 126, 127, 127,
    128, 129, 129, 130, 131, 131, 132, 133, 133, 134, 135, 135, 136, 137, 137, 138,
    139, 139, 140, 141, 141, 142, 143, 143, 144, 145, 145, 146, 147, 147, 148, 149,
    149, 150, 151, 151, 152, 153, 153, 154, 155, 155, 156, 157, 157, 158, 159, 159,
    160, 161, 161, 162, 163, 163, 164, 165, 165, 166, 167, 167, 168, 169, 169, 170,
    171, 171, 172, 173, 173, 174, 175, 175, 176, 177, 177, 178, 179, 179, 180, 181,
    181, 182, 183, 183, 184, 185, 185, 186, 187, 187, 188, 189, 189, 190, 191, 191,
    192, 193, 193, 194, 195, 195, 196, 197, 197, 198, 199, 199, 200, 201, 201, 202,
    203, 203, 204, 205, 205, 206, 207, 207, 208, 209, 209, 210, 211, 211, 212, 213,
    213, 214, 215, 215, 216, 217, 217, 218, 219, 219, 220, 221, 221, 222, 223, 223,
    224, 225, 225, 226, 227, 227, 228, 229, 229, 230, 231, 231, 232, 233, 233, 234,
    235, 235, 236, 237, 237, 238, 239, 239, 240, 241, 241, 242, 243, 243, 244, 245,
    245, 246, 247, 247, 248, 249, 249, 250, 251, 251,
};
static const uint16_t mag_s2_tab[378] = {
    0, 7, 7, 14, 21, 21, 28, 35, 35, 42, 49, 49, 56, 63, 63, 70,
    77, 77, 84, 91, 91, 98, 105, 105, 112, 119, 119, 126, 133, 133, 140, 147,
    147, 154, 161, 161, 168, 175, 175, 182, 189, 189, 196, 203, 203, 210, 217, 217,
    224, 231, 231, 238, 245, 245, 252, 259, 259, 266, 273, 273, 280, 287, 287, 294,
    301, 301, 308, 315, 315, 322, 329, 329, 336, 343, 343, 350, 357, 357, 364, 371,
    371, 378, 385, 385, 392, 399, 399, 406, 413, 413, 420, 427, 427, 434, 441, 441,
    448, 455, 455, 462, 469, 469, 476, 483, 483, 490, 497, 497, 504, 511, 511, 518,
    525, 525, 532, 539, 539, 546, 553, 553, 560, 567, 567, 574, 581, 581, 588, 595,
    595, 602, 609, 609, 616, 623, 623, 630, 637, 637, 644, 651, 651, 658, 665, 665,
    672, 679, 679, 686, 693, 693, 700, 707, 707, 714, 721, 721, 728, 735, 735, 742,
    749, 749, 756, 763, 763, 770, 777, 777, 784, 791, 791, 798, 805, 805, 812, 819,
    819, 826, 833, 833, 840, 847, 847, 854, 861, 861, 868, 875, 875, 882, 889, 889,
    896, 903, 903, 910, 917, 917, 924, 931, 931, 938, 945, 945, 952, 959, 959, 966,
    973, 973, 980, 987, 987, 994, 1001, 1001, 1008, 1015, 1015, 1022, 1029, 1029, 1036, 1043,
    1043, 1050, 1057, 1057, 1064, 1071, 1071, 1078, 1085, 1085, 1092, 1099, 1099, 1106, 1113, 1113,
    1120, 1127, 1127, 1134, 1141, 1141, 1148, 1155, 1155, 1162, 1169, 1169, 1176, 1183, 1183, 1190,
    1197, 1197, 1204, 1211, 1211, 1218, 1225, 1225, 1232, 1239, 1239, 1246, 1253, 1253, 1260, 1267,
    1267, 1274, 1281, 1281, 1288, 1295, 1295, 1302, 1309, 1309, 1316, 1323, 1323, 1330, 1337, 1337,
    1344, 1351, 1351, 1358, 1365, 1365, 1372, 1379, 1379, 1386, 1393, 1393, 1400, 1407, 1407, 1414,
    1421, 1421, 1428, 1435, 1435, 1442, 1449, 1449, 1456, 1463, 1463, 1470, 1477, 1477, 1484, 1491,
    1491, 1498, 1505, 1505, 1512, 1519, 1519, 1526, 1533, 1533, 1540, 1547, 1547, 1554, 1561, 1561,
    1568, 1575, 1575, 1582, 1589, 1589, 1596, 1603, 1603, 1610, 1617, 1617, 1624, 1631, 1631, 1638,
    1645, 1645, 1652, 1659, 1659, 1666, 1673, 1673, 1680, 1687, 1687, 1694, 1701, 1701, 1708, 1715,
    1715, 1722, 1729, 1729, 1736, 1743, 1743, 1750, 1757, 1757,
};

/* v0.35 encode speed: scheme-3 context bases as tables.
 * mag3_tab[magbase * 6 + prevmag6] = mag_s0_tab[...] * 15
 * (the scheme-3 mag context before the wmag5/nmag3 add);
 * sign3_tab[signrich] = (signrich / 12) * 9 +
 * ((signrich % 12) / 4) * 3 (the scheme-3 sign context
 * before + nnsign3), replacing a magic-multiply division
 * per nonzero symbol in the fused encode. Built in
 * tables_init; values are the formulas'. */
static uint16_t mag3_tab[378];
static uint16_t sign3_tab[3240];
/* v0.37 encode speed: scheme-4 context bases, same
 * pattern: mag4_tab[magbase * 6 + prevmag6] =
 * mag_s0_tab[...] * 21 (before + wmag7 * 3 + nmag3);
 * sign4_tab[signrich] = (signrich / 12) * 9 (before
 * + nnsign3 * 3 + wsign3), replacing the signrich / 12
 * division per nonzero symbol in the fused encode when
 * scheme 4 wins. Built in tables_init. */
static uint16_t mag4_tab[378];
static uint16_t sign4_tab[3240];
/* v0.41 encode speed: same pattern for mag 6 / sign 5/6
 * (mag6_tab = mag_s0_tab * 35; sign5_tab[signrich] =
 * (signrich / 12) * 18 + (curmag4 == 3), before
 * + nnsign3 * 6 + wsign3 * 2; sign6_tab = (signrich / 12)
 * * 36 + (curmag4 == 3) * 2, before + nnsign3 * 12 +
 * wsign3 * 4 + (nmag5 >= 2)). */
static uint16_t mag6_tab[378];
static uint16_t sign5_tab[3240];
static uint16_t sign6_tab[3240];
static uint16_t sign7_tab[3240];
static const uint8_t mag3_add[21] = {
    0, 1, 2, 3, 4, 5, 6, 7, 8, 6, 7, 8, 9, 10, 11, 9, 10, 11,
    12, 13, 14
};
static const uint8_t flag3_hi_add[21] = {
    0, 1, 2, 3, 4, 5, 3, 4, 5, 6, 7, 8, 6, 7, 8, 6, 7, 8,
    6, 7, 8
};

/* Scheme context from the aux-packed rich contexts plus
 * the W features (phase B / small-tile qent / staged). */
static inline int flag_scheme_ctx_aux(int flagrich, int wmag7,
                                      int nmag3, int phase,
                                      int scheme, int wwnz,
                                      int nenez)
{
    if (scheme == 7)
        return flagrich < 2304
                   ? flagrich * 2 + phase
                   : 4608 +
                         ((((flagrich - 2304) * 15 +
                            wmag5_from7(wmag7) * 3 + nmag3) *
                               2 +
                           wwnz) *
                              2 +
                          nenez) *
                             2 +
                         phase;
    if (scheme == 6)
        return flagrich < 2304
                   ? flagrich * 2 + phase
                   : 4608 +
                         (((flagrich - 2304) * 15 +
                           wmag5_from7(wmag7) * 3 + nmag3) *
                              2 +
                          wwnz) *
                             2 +
                         phase;
    if (scheme == 5)
        return (flagrich < 2304
                    ? flagrich
                    : 2304 + (flagrich - 2304) * 15 +
                          wmag5_from7(wmag7) * 3 + nmag3) *
                   2 +
               phase;
    if (scheme == 4)
        return (flagrich < 2304
                    ? flagrich
                    : 2304 + (flagrich - 2304) * 9 +
                          wmag3_from7(wmag7) * 3 + nmag3) *
                   2 +
               phase;
    if (scheme == 1)
        return flagrich < 2304
                   ? flagrich
                   : 2304 + (flagrich - 2304) * 7 + wmag7;
    if (scheme == 3)
        return flagrich < 2304
                   ? flagrich
                   : 2304 + (flagrich - 2304) * 9 +
                         wmag3_from7(wmag7) * 3 + nmag3;
    {
        int base = flagrich < 2304 ? flagrich / 6
                                   : 384 + (flagrich - 2304);
        return scheme == 0 ? base : base * 7 + wmag7;
    }
}
static inline int sign_scheme_ctx_aux(int signrich, int wsign3,
                                      int nnsign3, int scheme,
                                      int nmag2, int wwsign3)
{
    {
        int base = signrich / 12;
        if (scheme == 0)
            return base;
        if (scheme == 1)
            return base * 9 + ((signrich % 12) / 4) * 3 +
                   curmag3_from4(signrich % 4);
        if (scheme == 3)
            return base * 9 + ((signrich % 12) / 4) * 3 +
                   nnsign3;
        if (scheme == 8)
            /* Sign 8 (v23): sign 3 x WW-sign class. */
            return (base * 9 + ((signrich % 12) / 4) * 3 +
                    nnsign3) *
                       3 +
                   wwsign3;
        if (scheme == 7)
            return (base * 9 + nnsign3 * 3 + wsign3) * 2 +
                   nmag2;
        if (scheme == 6)
            return ((base * 9 + nnsign3 * 3 + wsign3) * 2 +
                    ((signrich % 4) == 3)) *
                       2 +
                   nmag2;
        if (scheme == 5)
            return (base * 9 + nnsign3 * 3 + wsign3) * 2 +
                   ((signrich % 4) == 3);
        if (scheme == 4)
            return base * 9 + nnsign3 * 3 + wsign3;
        return base * 6 + wsign3 * 2 + ((signrich % 4) == 3);
    }
}
static inline int mag_scheme_ctx_comp(int magbase, int prevmag6,
                                      int wmag7, int nmag3,
                                      int scheme, int phase)
{
    if (scheme == 7)
        return (magbase * 6 + prevmag6) * 2 + phase;
    if (scheme == 1)
        return magbase * 6 + prevmag6;
    if (scheme == 0)
        return mag_s0_tab[magbase * 6 + prevmag6];
    if (scheme == 3)
        return mag_s0_tab[magbase * 6 + prevmag6] * 15 +
               wmag5_from7(wmag7) * 3 + nmag3;
    if (scheme == 6)
        /* nmag3 argument carries nemag5 */
        return mag_s0_tab[magbase * 6 + prevmag6] * 35 +
               wmag7 * 5 + nmag3;
    if (scheme == 4 || scheme == 5)
        /* scheme 5: nmag3 argument carries nemag3 */
        return mag_s0_tab[magbase * 6 + prevmag6] * 21 +
               wmag7 * 3 + nmag3;
    return mag_s2_tab[magbase * 6 + prevmag6] + wmag7;
}
static inline int tail_scheme_ctx_comp(int tailctx, int grad,
                                       int wmag7, int nmag5,
                                       int scheme, int nwnz)
{
    /* schemes 4/5: nmag5 argument carries nemag5 */
    return scheme == 0 ? tailctx
           : scheme == 1
               ? tailctx * 10 + grad * 5 + wmag5_from7(wmag7)
           : scheme == 2
               ? tailctx * 10 + grad * 5 + nmag5
           : scheme == 5
               ? ((tailctx * 10 + grad * 5 + nmag5) * 5 +
                  wmag5_from7(wmag7)) *
                         2 +
                     nwnz
               : (tailctx * 10 + grad * 5 + nmag5) * 5 +
                     wmag5_from7(wmag7);
}

/* W-residual features and previous-magnitude class from
 * the packed symbol array at symbol i (lx = tile column):
 * the W symbol is packed[i-3], the previous symbol
 * packed[i-1]; both are decoder-known. */
static inline void w_features(const uint32_t *packed, size_t i,
                              uint32_t lx, int *wmag7,
                              int *wsign3)
{
    /* One table load for both features (v0.33 encode
     * speed): entry = wmag7 | wsign3 << 3 for the W
     * symbol, indexed by the symbol capped at 16 with
     * the parity kept above the cap (wmag7 saturates at
     * symbol 15, wsign3 only needs zero/parity), so the
     * values are exactly wmag7_of_sym / the sign class
     * for every symbol. */
    static const uint8_t wfeat_tab[18] = {
        0, 17, 9, 18, 10, 19, 11, 20, 12,
        20, 12, 21, 13, 21, 13, 22, 14, 22
    };
    uint32_t wsym = lx > 0 ? packed[i - 3] & 0xffffu : 0;
    uint32_t f = wfeat_tab[wsym < 16 ? wsym
                                     : 16 + (wsym & 1u)];
    *wmag7 = (int)(f & 7u);
    *wsign3 = (int)(f >> 3);
}
static inline int prevmag6_at(const uint32_t *packed, size_t i)
{
    uint32_t psym = i > 0 ? packed[i - 1] & 0xffffu : 0;
    return prevmag6_of_sym(psym);
}

/* Magnitude base from the packed 234 context and channel
 * (v16 aux no longer stores magctx; see new_mode_emit).
 * ctx234 layout: band<3 intra band*72 + ch*24 + branch*4 +
 * signbit*2 + grad (+12 if prev_nz); band3 intra
 * 216 + ch*2 + prev_nz; inter 222 + act32*6 + ch*2 +
 * prev_nz. magbase: band<3 band*18 + ch*6 + branch*2 +
 * grad; band3 54 + ch; inter 57 + act32*3 + ch. */
/* magbase is a function of ctx234 alone (the context
 * already encodes band/channel/branch/grad, resp. channel
 * and act32), so the per-nonzero derivation in the fused
 * encode / qent / sampled-pooling paths is one table load
 * instead of two magic-multiply divisions (v0.31 speed).
 * Values are exactly mag_ctx_from234's magbase for every
 * valid ctx234 (verified by construction over the layout
 * above; ctx234 is unchanged in v17, and the table was
 * re-verified against mag_base_from234's formula over all
 * 234 contexts in the v0.31 merge). */
static const uint8_t magbase_tab[ZVX_NCTX234] = {
    0,1,0,1,2,3,2,3,4,5,4,5,0,1,0,1,2,3,2,3,4,5,4,5,
    6,7,6,7,8,9,8,9,10,11,10,11,6,7,6,7,8,9,8,9,10,11,10,11,
    12,13,12,13,14,15,14,15,16,17,16,17,12,13,12,13,14,15,14,15,16,17,16,17,
    18,19,18,19,20,21,20,21,22,23,22,23,18,19,18,19,20,21,20,21,22,23,22,23,
    24,25,24,25,26,27,26,27,28,29,28,29,24,25,24,25,26,27,26,27,28,29,28,29,
    30,31,30,31,32,33,32,33,34,35,34,35,30,31,30,31,32,33,32,33,34,35,34,35,
    36,37,36,37,38,39,38,39,40,41,40,41,36,37,36,37,38,39,38,39,40,41,40,41,
    42,43,42,43,44,45,44,45,46,47,46,47,42,43,42,43,44,45,44,45,46,47,46,47,
    48,49,48,49,50,51,50,51,52,53,52,53,48,49,48,49,50,51,50,51,52,53,52,53,
    54,54,55,55,56,56,57,57,58,58,59,59,60,60,61,61,62,62
};
static inline int mag_base_from234(uint32_t ctx234, int ch)
{
    (void)ch; /* ctx234 encodes channel */
    return magbase_tab[ctx234];
}
static inline int mag_ctx_from234(uint32_t ctx234, int ch, int pmc)
{
    return mag_base_from234(ctx234, ch) * 4 + pmc;
}

/* Colour transforms (tile_flags bits 1..3). */
enum {
    DOM_RGB = 0, DOM_YCOCG = 1, DOM_GDIFF = 2, DOM_RDIFF = 3,
    DOM_YLIFT = 4
};
#define ZVX_NDOM 5

/* Zigzag symbol counts: 511 in RGB (residuals -255..255),
 * 1021 in the other transforms (channel 0 residuals
 * -255..255, channels 1..2 -510..510). */
#define ZVX_SYMS_RGB 511
#define ZVX_SYMS_YCOCG 1021

static int dom_nsyms(int dom)
{
    return dom == DOM_RGB ? ZVX_SYMS_RGB : ZVX_SYMS_YCOCG;
}

/* Forward declaration: defined below in the motion compensation
 * section; the tile helpers need it for the MC plane. */
static inline void mc_pixel(const uint8_t *ref, uint32_t w, uint32_t h,
                     int x, int y, int mx, int my, int rgb[3]);
/* Defined with the MC plane cache below. */
static inline void ycocg_forward_i(int r, int g, int b,
                                   int *y, int *co, int *cg);
static inline void ycocg_inverse_i(int y, int co, int cg,
                                   int *r, int *g, int *b);

/* Mathematical floor(x / 4) for either sign, written
 * portably (right-shifting a negative int is
 * implementation-defined in C11, arithmetic on gcc/clang
 * but not guaranteed). x here is a sum of two channel
 * differences, in [-510, 510], so -x cannot overflow. */
static inline int floor_div4_i(int x)
{
    return x >= 0 ? x / 4 : -((-x + 3) / 4);
}

/* Mathematical floor(x / 16), same portability reason. */
static inline int floor_div16_i(int x)
{
    return x >= 0 ? x / 16 : -((-x + 15) / 16);
}

/* v22 Ylift c2 lift: floor(85*dr/256) (v042-size-b;
 * was floor(5*dr/16) in v21; 85/256 = 0.33203, just
 * below the measured cliff above 1/3). dr in [-255,255],
 * so 85*dr fits epi16 and srai 8 is the floor. */
static inline int ylift_c2_lift(int dr)
{
    int x = 85 * dr;
    return x >= 0 ? x / 256 : -((-x + 255) / 256);
}

/* Ylift forward channel 0: G + floor((R-G+B-G)/4). Channel
 * 1 is R-G; channel 2 is the chroma-lifted (B-G) -
 * floor(85*(R-G)/256) (v21 form, v040-size-b: lifting the channel
 * decorrelates the neighbours the predictor and contexts
 * read, worth far more than the residual cross term alone;
 * c2 stays in [-255, 255] for all RGB in [0,255]^3 because
 * R-G and B-G share G, so alphabet/wrap/clamp bounds are
 * unchanged). */
static inline int ylift_y_i(int r, int g, int b)
{
    return g + floor_div4_i((r - g) + (b - g));
}

/* Forward colour transform of one RGB pixel (definitions in
 * codec22.h). Channel 0 lands in 0..255 and channels 1..2 in
 * -255..255 for every non-RGB transform, so residuals fit
 * the 1021-symbol alphabet; RGB residuals fit 511. The
 * transform of (0,0,0) is (0,0,0) for all five, which is
 * what makes the missing-neighbour gating domain-neutral. */
static inline void dom_forward(int dom, int r, int g, int b,
                               int out[3])
{
    switch (dom) {
    case DOM_YCOCG:
        ycocg_forward_i(r, g, b, &out[0], &out[1], &out[2]);
        break;
    case DOM_GDIFF: /* G, R-G, B-G */
        out[0] = g;
        out[1] = r - g;
        out[2] = b - g;
        break;
    case DOM_RDIFF: /* R, G-R, B-R */
        out[0] = r;
        out[1] = g - r;
        out[2] = b - r;
        break;
    case DOM_YLIFT: /* v21 chroma-lift, see above */
        out[0] = ylift_y_i(r, g, b);
        out[1] = r - g;
        out[2] = (b - g) - ylift_c2_lift(r - g);
        break;
    default: /* DOM_RGB */
        out[0] = r;
        out[1] = g;
        out[2] = b;
        break;
    }
}

/* Inverse colour transform. The caller range-checks the
 * result: channel values inside their ranges can still
 * invert outside 0..255 on corrupt input. */
static inline void dom_inverse(int dom, const int v[3], int rgb[3])
{
    switch (dom) {
    case DOM_YCOCG:
        ycocg_inverse_i(v[0], v[1], v[2], &rgb[0], &rgb[1],
                        &rgb[2]);
        break;
    case DOM_GDIFF:
        rgb[0] = v[1] + v[0];
        rgb[1] = v[0];
        rgb[2] = v[2] + v[0];
        break;
    case DOM_RDIFF:
        rgb[0] = v[0];
        rgb[1] = v[1] + v[0];
        rgb[2] = v[2] + v[0];
        break;
    case DOM_YLIFT: {
        int db = v[2] + ylift_c2_lift(v[1]);
        int g = v[0] - floor_div4_i(v[1] + db);
        rgb[0] = g + v[1];
        rgb[1] = g;
        rgb[2] = g + db;
        break;
    }
    default:
        rgb[0] = v[0];
        rgb[1] = v[1];
        rgb[2] = v[2];
        break;
    }
}

/* Activity (dh + dv over the seven neighbours W, N, NW, NE,
 * WW, NN, NNE) is computed inline at the inter call sites
 * (v0.22) from the MC-plane neighbours directly. */

/* MED (median edge detector) predictor from JPEG-LS, on the
 * first three neighbours (W, N, NW). Always in [0, 255] when the
 * neighbours are, so no clamping is needed. (v0.8 experiment:
 * the GAP predictor was tried first and REJECTED — its
 * truncating blend has a systematic +/-1 bias on smooth linear
 * gradients, where MED is exact: on the ball clip GAP cost
 * +42% entropy vs MED. GAP is only ~1.4% better on real
 * footage, so MED stays. See CYCLE.md.) */
static int med_predict(int a, int b, int c)
{
    /* Branchless clamp form (v0.21), as in intra_pred3:
     * MED is clamp(a + b - c, min(a, b), max(a, b)) exactly
     * -- c >= max gives a + b - c <= min, c <= min gives
     * a + b - c >= max, and between them a + b - c is
     * strictly inside. Same value on every reachable input
     * (callers pass channel values in [-255, 255], so
     * a + b - c cannot overflow). */
    int mn = a < b ? a : b;
    int mx = a > b ? a : b;
    int t = a + b - c;
    return t < mn ? mn : (t > mx ? mx : t);
}

/* Activity band -> context. */
static int gap_ctx(int act)
{
    return (act > 8) + (act > 32) + (act > 128);
}

/* Build the 234 -> 60 context map by enumerating the context
 * components (exact layouts in codec22.h; the 60 scheme is
 * intra band < 2: ((band*3+ch)*2+prev)*3+branch, band >= 2:
 * 36+((band-2)*3+ch)*2+prev, inter:
 * 48+((act>32)*3+ch)*2+prev). Intra band < 3 splits by branch,
 * sign(N - NW) and gradient > 7 in the 234 scheme; dropping
 * the sign/gradient split (and the branch at band 2) gives
 * the 60 context. Band 3 and inter are the same split in
 * both schemes at different bases. */
static void build_ctx234_to_60(uint8_t map[ZVX_NCTX234])
{
    int band, ch, prev2, branch, sign, grad, acthi;
    for (band = 0; band < 3; band++)
        for (ch = 0; ch < 3; ch++)
            for (prev2 = 0; prev2 < 2; prev2++)
                for (branch = 0; branch < 3; branch++)
                    for (sign = 0; sign < 2; sign++)
                        for (grad = 0; grad < 2; grad++) {
                            int c234 =
                                ((((band * 3 + ch) * 2 + prev2) *
                                      3 +
                                  branch) *
                                     2 +
                                 sign) *
                                    2 +
                                grad;
                            map[c234] = (uint8_t)(
                                band < 2
                                    ? ((band * 3 + ch) * 2 + prev2) *
                                              3 +
                                          branch
                                    : 36 + (ch * 2 + prev2));
                        }
    for (ch = 0; ch < 3; ch++)
        for (prev2 = 0; prev2 < 2; prev2++)
            map[216 + ch * 2 + prev2] =
                (uint8_t)(42 + ch * 2 + prev2);
    for (acthi = 0; acthi < 2; acthi++)
        for (ch = 0; ch < 3; ch++)
            for (prev2 = 0; prev2 < 2; prev2++)
                map[222 + ((acthi * 3 + ch) * 2 + prev2)] =
                    (uint8_t)(48 + ((acthi * 3 + ch) * 2 + prev2));
}

/* Mode-shift bias state for one tile: counts per
 * (branch, sign, channel) bias context
 * [r + 1] counts original intra residuals r in {-1, 0, +1},
 * where r = value - unshifted MED prediction and sign is
 * sign(NE - N) as 0 (>), 1 (<) or 2 (=). Reset per tile, so
 * tiles stay independently decodable. Encoder and decoder
 * update it identically after each intra symbol. */
typedef struct {
    /* Flat bias-context index k = branch*9 + sign*3 + ch
     * (v0.17), computed once per pixel-channel by intra_pred3
     * instead of in both the get and the update. */
    uint32_t cnt[108][3];
    /* Cached shift per bias context, recomputed by
     * mode_shift_update whenever a count changes (v0.17): the
     * per-symbol read is then one load instead of three loads
     * and two comparisons. Identical values to recomputing
     * from the counts on every symbol. */
    int8_t shift[108];
} mode_shift_state;

static inline int mode_shift_get(const mode_shift_state *st, int k)
{
    return st->shift[k];
}

/* v21 RGB mode-shift splits (v040-size-b MS27): RGB tiles
 * split the bias context by (NW<W) always and by (N<NW)
 * in all-intra tiles; non-RGB tiles keep k (splits cost
 * footage +1.1k..+14k there). auxbase bit5 = NW<W,
 * bit4 = N<NW. Max index 26 + 27 + 54 = 107. Sparse
 * decode tiles (MODE 3) count as mixed, matching the
 * encoder's MODE 0. */
static inline int mode_shift_ctx(int k, int auxbase, int is_rgb,
                                 int all_intra)
{
    return is_rgb ? k + ((auxbase >> 5) & 1) * 27 +
                        (all_intra ? ((auxbase >> 4) & 1) * 54
                                   : 0)
                  : k;
}

/* Macro instantiated twice (v0.31 speed): plain inline
 * for encode, always_inline clone for the decode
 * channel loops, where the profile showed a separate
 * mode_shift_update.part.0 call. One body. */
#define MODE_SHIFT_UPDATE(NAME, ATTR) \
    static ATTR void NAME(mode_shift_state *st, int k, \
                          int r) \
    { \
        if (r >= -1 && r <= 1) { \
            uint32_t *c = st->cnt[k]; \
            /* Steady-state fast path (v018-speed prototype): \
             * incrementing the count that already determines \
             * the shift cannot change it -- r == 0 with shift 0 \
             * (both strict-> conditions only get harder), r == \
             * +1 with shift +1, r == -1 with shift -1. */ \
            if (st->shift[k] == r) { \
                c[r + 1]++; \
                return; \
            } \
            c[r + 1]++; \
            /* Shift for the next symbol in this bias context: +1 \
             * when residual +1 is strictly more frequent than 0 \
             * (and at least as frequent as -1), -1 when -1 is \
             * strictly more frequent than both, else 0. */ \
            st->shift[k] = \
                (int8_t)(c[2] > c[1] && c[2] >= c[0] \
                             ? 1 \
                             : (c[0] > c[1] && c[0] > c[2] ? -1 : 0)); \
        } \
    }

MODE_SHIFT_UPDATE(mode_shift_update, inline)
/* The decode clone is instantiated after the decode loops
 * (layout: its text here shifted the encode residuals and
 * cost ball encode ~+2%); a forward declaration is enough
 * for always_inline on GCC/clang. */
static ZVX_ALWAYS_INLINE void mode_shift_update_dec(
    mode_shift_state *st, int k, int r);

/* Whether shifting pred by shift would clamp to the channel
 * range (0..255 for RGB and channel 0 of the other
 * transforms, -255..255 for their channels 1..2). When it
 * clamps, the shifted prediction equals pred itself
 * (pred == 255 with shift +1, or pred == lo with shift -1),
 * so the coded residual is the unshifted residual r0; when it
 * does not, the coded residual is r0 - shift. The call sites
 * use that algebra instead of materialising the shifted
 * prediction (v0.17); values are identical. */
static inline int mode_shift_clamps(int pred, int shift, int dom,
                                    int ch)
{
    int lo = (dom != DOM_RGB && ch > 0) ? -255 : 0;
    return (shift > 0 && pred >= 255) || (shift < 0 && pred <= lo);
}

/* Same test with the channel's lo bound precomputed by the
 * caller (v0.22: lo depends only on dom/ch, both fixed per
 * tile/channel, so the hot loops hoist it into lo3[3]). */
static inline int mode_shift_clamps_lo(int pred, int shift, int lo)
{
    return (shift > 0 && pred >= 255) || (shift < 0 && pred <= lo);
}

/* Neighbour offsets (W, N, NW, NE, WW, NN, NNE), shared by the
 * intra neighbour loader and the motion-compensated plane. */
static const int NB_OFF[7][2] = { { -1, 0 }, { 0, -1 }, { -1, -1 },
                                  { 1, -1 }, { -2, 0 }, { 0, -2 },
                                  { 1, -2 } };

/* Tile-edge neighbour rule (container v19, frame flag bits
 * 5..6): a missing neighbour is 0 (variant 0, the v18
 * rule) or replicates the nearest existing neighbour.
 * Variant 1 replicates all seven, variant 2 only the far
 * neighbours (WW/NN/NE/NNE), variant 3 all but NE/NNE.
 * Which wins is content-dependent (measured v036-size-b:
 * all-replication is -9,337 B on texture but +2,265 B on
 * pan against zero; far-only is best on footage;
 * all-but-NE best on pan), so the encoder estimates the
 * edge-pixel residual cost of each variant per frame and
 * signals the winner. Interior pixels (lx>=2, ly>=2,
 * lx+1<tw) are unaffected, so the SIMD prediction cores,
 * which only run there, need no change. */
static void apply_edge(int nb[7][3], uint32_t lx, uint32_t ly,
                       uint32_t tw, int variant)
{
    int ch;
    if (variant == 0)
        return;
    for (ch = 0; ch < 3; ch++) {
        if (variant != 2) {
            if (lx == 0 && ly > 0) nb[0][ch] = nb[1][ch];
            if (ly == 0 && lx > 0) nb[1][ch] = nb[0][ch];
            if (lx == 0 || ly == 0)
                nb[2][ch] = ly > 0 ? nb[1][ch] : nb[0][ch];
        }
        if (variant != 3 && lx + 1 >= tw && ly > 0)
            nb[3][ch] = nb[1][ch];
        if (lx <= 1) nb[4][ch] = nb[0][ch];
        if (ly <= 1) nb[5][ch] = nb[1][ch];
        if (variant != 3 && (lx + 1 >= tw || ly <= 1))
            nb[6][ch] = ly > 1 ? nb[3][ch] : nb[1][ch];
    }
}

/* Gather the seven neighbours of tile pixel (lx, ly) at frame
 * position (x, y) from a frame buffer; missing neighbours are 0.
 * nb[k][ch] holds neighbour k's RGB triple (W, N, NW, NE, WW, NN,
 * NNE in that order). Loading triples once per pixel replaces
 * three per-channel pixel_at calls with the same values. */
static void intra_neighbors3(const uint8_t *rgb, uint32_t w,
                             uint32_t x, uint32_t y,
                             uint32_t lx, uint32_t ly,
                             uint32_t tw, uint32_t th,
                             int nb[7][3], int edge_variant)
{
    int k, ch;

    (void)th; /* ly < th always inside the tile; only tw gates NE. */
    for (k = 0; k < 7; k++) {
        int nx = (int)x + NB_OFF[k][0], ny = (int)y + NB_OFF[k][1];
        int ok;
        switch (k) {
        case 0: ok = (lx > 0); break;
        case 1: ok = (ly > 0); break;
        case 2: ok = (lx > 0 && ly > 0); break;
        case 3: ok = (lx + 1 < tw && ly > 0); break;
        case 4: ok = (lx > 1); break;
        case 5: ok = (ly > 1); break;
        default: ok = (lx + 1 < tw && ly > 1); break;
        }
        if (ok) {
            const uint8_t *p =
                rgb + ((size_t)ny * w + (uint32_t)nx) * 3;
            for (ch = 0; ch < 3; ch++)
                nb[k][ch] = p[ch];
        } else {
            for (ch = 0; ch < 3; ch++)
                nb[k][ch] = 0;
        }
    }
    apply_edge(nb, lx, ly, tw, edge_variant);
}

/* Transformed-domain counterpart of intra_neighbors3: gathers
 * the seven neighbours of tile pixel (lx, ly) from a tile-local
 * int16 transformed buffer (stride tw). Same gating, same neighbour
 * order; neighbours stop at tile edges exactly as in the RGB
 * version. */
static void intra_neighbors3_t(const int16_t *t, uint32_t lx,
                               uint32_t ly, uint32_t tw, uint32_t th,
                               int nb[7][3], int edge_variant)
{
    int k, ch;

    (void)th; /* ly < th always inside the tile; only tw gates NE. */
    for (k = 0; k < 7; k++) {
        int nx = (int)lx + NB_OFF[k][0], ny = (int)ly + NB_OFF[k][1];
        int ok;
        switch (k) {
        case 0: ok = (lx > 0); break;
        case 1: ok = (ly > 0); break;
        case 2: ok = (lx > 0 && ly > 0); break;
        case 3: ok = (lx + 1 < tw && ly > 0); break;
        case 4: ok = (lx > 1); break;
        case 5: ok = (ly > 1); break;
        default: ok = (lx + 1 < tw && ly > 1); break;
        }
        if (ok) {
            const int16_t *p =
                t + ((size_t)ny * tw + (uint32_t)nx) * 3;
            for (ch = 0; ch < 3; ch++)
                nb[k][ch] = p[ch];
        } else {
            for (ch = 0; ch < 3; ch++)
                nb[k][ch] = 0;
        }
    }
    apply_edge(nb, lx, ly, tw, edge_variant);
}

/* Fused per-channel intra prediction data: MED prediction,
 * MED branch (0 when NW >= max(W, N), prediction min(W, N);
 * 1 when NW <= min(W, N), prediction max(W, N); 2 otherwise,
 * prediction W + N - NW), activity (dh + dv), mode-shift
 * sign, and the context index split as base + prev2 * step
 * for the frame's context scheme (0 = 60, 1 = 234; see
 * codec22.h). Branchless MED/branch/sign (v018-speed
 * prototype): MED is clamp(W + N - NW, min, max) exactly,
 * branch = (NW < max) * (1 + (NW > min)), and the
 * mode-shift sign (NE > N ? 0 : NE < N ? 1 : 2) is
 * (NE < N) | ((NE == N) << 1). The 234 scheme additionally
 * reads sign(N - NW) and max(|NE-N|, |N-NW|, |NW-W|) > 7.
 * The scheme branch is per channel but perfectly predicted
 * within a frame. */

/* Gradient-branch predictor (v16):
 * (3*AVG(W,N) + (W+N-NW) + 1)/4 + (NE-N)/8, AVG = (W+N+1)/2,
 * C truncating division throughout. The v15 form was
 * (3*AVG + (W+N-NW))/4 without the rounding term or the
 * NE-gradient correction. */
static inline int grad_pred(int a, int b, int c, int ne, int ww,
                            int nne, int is_rgb)
{
    /* v22 domain-split gradient branch (v042-size-b, exact
     * encodes): transformed tiles blend (13*avg + 3*t + 8)/16
     * with NE/5 and (W-NW)/16 and a hard clamp to
     * [min(W,N), max(W,N)]; RGB tiles keep the v21 blend
     * with NE/4, (NE-NNE)/16 and clamp [min-2, max+2].
     * Common terms: (W-WW)/8 + (N-NW)/16. C truncating
     * division throughout (avg = (a + b + 1) / 2, t = a+b-c). */
    int avg = (a + b + 1) / 2;
    int t = a + b - c;
    int mn = a < b ? a : b;
    int mx = a > b ? a : b;
    int base;
    if (is_rgb) {
        base = (3 * avg + t + 1) / 4 + (ne - b) / 4 +
               (a - ww) / 8 + (ne - nne) / 16 + (b - c) / 16 +
               (a - c) / 32;
        if (base < mn - 2)
            base = mn - 2;
        if (base > mx + 2)
            base = mx + 2;
    } else {
        base = (13 * avg + 3 * t + 8) / 16 + (ne - b) / 5 +
               (a - ww) / 8 + (ne - nne) / 8 + (b - c) / 16 +
               (a - c) / 16;
        if (base < mn)
            base = mn;
        if (base > mx)
            base = mx;
    }
    return base;
}
static inline void intra_pred3(const int nb[7][3], int scheme,
                               int is_rgb, int b01, int pred3[3],
                               int k3[3], int ctxbase3[3],
                               int ctxstep3[3], int auxbase3[3])
{
    int ch;
    for (ch = 0; ch < 3; ch++) {
        int a = nb[0][ch], b = nb[1][ch], c = nb[2][ch];
        int mn = a < b ? a : b;
        int mx = a > b ? a : b;
        int t = a + b - c;
        int act, band, branch, sign;
        /* Context base formulas are the nested ones expanded
         * (v0.22): ((((band*3+ch)*2)*3+branch)*2+sign)*2+grad
         * is band*72+ch*24+branch*4+sign*2+grad, and
         * ((band*3+ch)*2)*3+branch is band*18+ch*6+branch.
         * (Storing the three activity differences for reuse
         * in the gradient term was measured and rejected:
         * register pressure in the decode loop cost more on
         * footage than the recomputation.) */
        branch = (c < mx) * (1 + (c > mn));
        /* v13 predictor: AVG(W, N) in the gradient branch
         * (branch 2, NW strictly between W and N) instead of
         * the MED extrapolation W + N - NW; branches 0/1 are
         * MED unchanged. (a + b + 1) / 2 is C truncating
         * division, exactly as measured in v026-size. */
        /* v22: RGB branch-0/1 term trunc((W-WW)/16), only
         * when the frame signals it (ext bit 5). */
        pred3[ch] = branch == 2
                        ? grad_pred(a, b, c, nb[3][ch], nb[4][ch],
                                    nb[6][ch], is_rgb)
                        : (t < mn ? mn : (t > mx ? mx : t)) +
                              (is_rgb && b01
                                   ? (a - nb[4][ch]) / 16
                                   : 0);
        act = abs(a - nb[4][ch]) + abs(b - c) +
              abs(b - nb[3][ch]) + abs(a - c) +
              abs(b - nb[5][ch]) + abs(nb[3][ch] - nb[6][ch]);
        sign = (nb[3][ch] < b) | ((nb[3][ch] == b) << 1);
        k3[ch] = branch * 9 + sign * 3 + ch;
        band = gap_ctx(act);
        /* New-mode context features (v13): band, branch,
         * sign(N - NW) as (N < NW), (NW < W), (W == NW) and
         * act > 32, packed for the flag/sign/tail context
         * formulas at the call sites. */
        auxbase3[ch] = band | (branch << 2) | ((b < c) << 4) |
                       ((c < a) << 5) | ((a == c) << 6) |
                       ((act > 32) << 7);
        if (scheme == 0) {
            if (band < 2) {
                ctxbase3[ch] = band * 18 + ch * 6 + branch;
                ctxstep3[ch] = 3;
            } else {
                ctxbase3[ch] = 36 + ((band - 2) * 3 + ch) * 2;
                ctxstep3[ch] = 1;
            }
        } else if (band < 3) {
            int d1 = nb[3][ch] - b, d2 = b - c, d3 = c - a;
            int m = abs(d1);
            if (abs(d2) > m)
                m = abs(d2);
            if (abs(d3) > m)
                m = abs(d3);
            ctxbase3[ch] = band * 72 + ch * 24 + branch * 4 +
                           (d2 < 0) * 2 + (m > 7);
            ctxstep3[ch] = 12;
        } else {
            ctxbase3[ch] = 216 + ch * 2;
            ctxstep3[ch] = 1;
        }
    }
}

/* Interior intra prediction (v0.17; v0.22 expanded context
 * formulas as in intra_pred3 above): when lx >= 2, ly >= 2
 * and lx + 1 < tw every neighbour exists inside the tile, so
 * the gating switch in intra_neighbors3 is dead and the seven
 * triples sit at fixed offsets from the pixel pointer (stride
 * = elements per row). Reading them straight into the
 * prediction computation avoids materialising nb[7][3] on the
 * stack per pixel. Same values as intra_pred3 on the gathered
 * neighbours. */
#define INTRA_PRED3_DIRECT(TYPE, NAME, ISRGB)                      \
    static inline void NAME(const TYPE *p, size_t stride,          \
                            int scheme, int b01, int pred3[3],     \
                            int k3[3],                             \
                            int ctxbase3[3], int ctxstep3[3],      \
                            int auxbase3[3])                       \
    {                                                              \
        const TYPE *wp = p - 3;                                    \
        const TYPE *np = p - stride;                               \
        const TYPE *nwp = np - 3;                                  \
        const TYPE *nep = np + 3;                                  \
        const TYPE *wwp = p - 6;                                   \
        const TYPE *nnp = p - 2 * stride;                          \
        const TYPE *nnep = nnp + 3;                                \
        int ch;                                                    \
        for (ch = 0; ch < 3; ch++) {                               \
            int a = wp[ch], b = np[ch], c = nwp[ch];               \
            int mn = a < b ? a : b;                                \
            int mx = a > b ? a : b;                                \
            int t = a + b - c;                                     \
            int act, band, branch, sign;                           \
            branch = (c < mx) * (1 + (c > mn));                    \
            pred3[ch] = branch == 2                                \
                            ? grad_pred(a, b, c, nep[ch],          \
                                        wwp[ch], nnep[ch], ISRGB)  \
                            : (t < mn ? mn                         \
                                      : (t > mx ? mx : t)) +       \
                                  (ISRGB && b01                    \
                                       ? (a - wwp[ch]) / 16        \
                                       : 0);                       \
            act = abs(a - wwp[ch]) + abs(b - c) +                  \
                  abs(b - nep[ch]) + abs(a - c) +                  \
                  abs(b - nnp[ch]) + abs(nep[ch] - nnep[ch]);      \
            sign = (nep[ch] < b) | ((nep[ch] == b) << 1);          \
            k3[ch] = branch * 9 + sign * 3 + ch;                   \
            band = gap_ctx(act);                                   \
            auxbase3[ch] = band | (branch << 2) |                  \
                           ((b < c) << 4) | ((c < a) << 5) |       \
                           ((a == c) << 6) | ((act > 32) << 7);    \
            if (scheme == 0) {                                     \
                if (band < 2) {                                    \
                    ctxbase3[ch] = band * 18 + ch * 6 + branch;    \
                    ctxstep3[ch] = 3;                              \
                } else {                                           \
                    ctxbase3[ch] =                                 \
                        36 + ((band - 2) * 3 + ch) * 2;            \
                    ctxstep3[ch] = 1;                              \
                }                                                  \
            } else if (band < 3) {                                 \
                int d1 = nep[ch] - b, d2 = b - c, d3 = c - a;      \
                int m = abs(d1);                                   \
                if (abs(d2) > m)                                   \
                    m = abs(d2);                                   \
                if (abs(d3) > m)                                   \
                    m = abs(d3);                                   \
                ctxbase3[ch] = band * 72 + ch * 24 +               \
                               branch * 4 + (d2 < 0) * 2 +         \
                               (m > 7);                            \
                ctxstep3[ch] = 12;                                 \
            } else {                                               \
                ctxbase3[ch] = 216 + ch * 2;                       \
                ctxstep3[ch] = 1;                                  \
            }                                                      \
        }                                                          \
    }

INTRA_PRED3_DIRECT(uint8_t, intra_pred3_u8_scalar, 1)
INTRA_PRED3_DIRECT(int16_t, intra_pred3_i16_scalar, 0)

#undef INTRA_PRED3_DIRECT

#if defined(__SSE2__)
#define ZVX_PAIR_PRED 1
/* SSE2 intra prediction for transformed tiles (v0.29):
 * the three channels sit in lanes 0..2 of epi16 vectors
 * (lane 3+ holds neighbouring pixels' channels, computed
 * and discarded). Every neighbour load is 8 int16 from a
 * triple inside the tile; callers guarantee lx >= 2,
 * ly >= 2 and lx + 1 < tw, so the furthest read (NE
 * triple + 7) lands at most 5 int16 into the current row
 * and the nearest (NW) is inside the tile -- all reads
 * stay inside the tw*th*3 trec/tcur buffer. Channel
 * values are in [-255, 255] in every lane read (adjacent
 * pixels included), so a + b - c, the activity sum
 * (<= 3060) and every context formula fit epi16 exactly.
 * AVG uses (t + (t < 0)) >> 1 arithmetic, which equals
 * C truncating t / 2 for t = a + b + 1 in [-509, 511];
 * the v16 gradient-branch predictor
 * (3*AVG + (a+b-c) + 1)/4 + (ne-b)/8 uses
 * (x + ((x >> 15) & 3)) >> 2 for the /4 (C truncating,
 * x in [-1530, 1530], pad lanes included) and
 * (d + ((d >> 15) & 7)) >> 3 for trunc((ne-b)/8).
 * Scheme 1 only; scheme 0 keeps the scalar loop.
 * Microbench (random neighbours): 3.6x the scalar pred. */
static inline __m128i pred_abs16(__m128i d)
{
    return _mm_max_epi16(d, _mm_sub_epi16(_mm_setzero_si128(), d));
}
static inline __m128i pred_gt1(__m128i a, __m128i b)
{
    return _mm_and_si128(_mm_cmpgt_epi16(a, b),
                         _mm_set1_epi16(1));
}
/* trunc(d / 5) in epi16 for |d| <= 510 (v22 transformed
 * NE term): q = floor(|d| * 26215 / 131072) via mulhi +
 * shift (exact for |d| <= 510, verified exhaustively),
 * sign applied after. */
static inline __m128i pred_div5(__m128i d)
{
    __m128i q = _mm_srai_epi16(
        _mm_mulhi_epi16(pred_abs16(d), _mm_set1_epi16(26215)),
        1);
    __m128i sgn = _mm_srai_epi16(d, 15);
    return _mm_sub_epi16(_mm_xor_si128(q, sgn), sgn);
}
/* trunc(d / 2^k) in epi16: (d + ((d >> 15) & (2^k - 1))) >> k
 * arithmetic, as the existing cores spell it inline. */
#define PRED_TRUNC_POW2(d, k, mask)                                \
    _mm_srai_epi16(_mm_add_epi16((d), _mm_and_si128(               \
                                          _mm_srai_epi16((d), 15), \
                                          _mm_set1_epi16(mask))),  \
                   k)
/* The core is a macro instantiated twice (v0.31 speed):
 * the plain inline for encode, and an always_inline
 * clone for the decode loops (see intra_pred3_i16_dec
 * below). One body, so the two cannot drift. */
#define INTRA_PRED3_SSE_CORE(NAME, ATTR, ISRGB) \
    static ATTR void NAME(__m128i a, __m128i b, __m128i c, \
                          __m128i ne, __m128i ww, \
                          __m128i nn, __m128i nne, int b01, \
                          int pred3[3], int k3[3], \
                          int ctxbase3[3], \
                          int ctxstep3[3], \
                          int auxbase3[3]) \
    { \
        __m128i one = _mm_set1_epi16(1); \
        __m128i mn = _mm_min_epi16(a, b); \
        __m128i mx = _mm_max_epi16(a, b); \
        __m128i branch = _mm_mullo_epi16( \
            pred_gt1(mx, c), _mm_add_epi16(one, pred_gt1(c, mn))); \
        __m128i t = _mm_sub_epi16(_mm_add_epi16(a, b), c); \
        __m128i med = _mm_min_epi16(_mm_max_epi16(t, mn), mx); \
        __m128i sum1 = _mm_add_epi16(_mm_add_epi16(a, b), one); \
        __m128i avg = _mm_srai_epi16( \
            _mm_add_epi16(sum1, _mm_and_si128( \
                                    _mm_srai_epi16(sum1, 15), one)), \
            1); \
        __m128i is2 = _mm_cmpeq_epi16(branch, _mm_set1_epi16(2)); \
        /* v22 domain-split gradient branch (see grad_pred). \
         * ISRGB is a compile-time constant per clone. */ \
        __m128i grad; \
        __m128i d_a_ww = _mm_sub_epi16(a, ww); \
        if (ISRGB) { \
            __m128i gx = _mm_add_epi16( \
                _mm_add_epi16(_mm_add_epi16(avg, avg), \
                              _mm_add_epi16(avg, t)), \
                one); \
            grad = PRED_TRUNC_POW2(gx, 2, 3); \
            grad = _mm_add_epi16( \
                grad, PRED_TRUNC_POW2(_mm_sub_epi16(ne, b), 2, 3)); \
            grad = _mm_add_epi16(grad, \
                                 PRED_TRUNC_POW2(d_a_ww, 3, 7)); \
            grad = _mm_add_epi16( \
                grad, \
                PRED_TRUNC_POW2(_mm_sub_epi16(ne, nne), 4, 15)); \
            grad = _mm_add_epi16( \
                grad, \
                PRED_TRUNC_POW2(_mm_sub_epi16(b, c), 4, 15)); \
            grad = _mm_add_epi16( \
                grad, \
                PRED_TRUNC_POW2(_mm_sub_epi16(a, c), 5, 31)); \
            grad = _mm_min_epi16( \
                _mm_max_epi16( \
                    grad, _mm_sub_epi16(mn, _mm_set1_epi16(2))), \
                _mm_add_epi16(mx, _mm_set1_epi16(2))); \
            if (b01) \
                med = _mm_add_epi16( \
                    med, PRED_TRUNC_POW2(d_a_ww, 4, 15)); \
        } else { \
            __m128i gx = _mm_add_epi16( \
                _mm_add_epi16( \
                    _mm_mullo_epi16(avg, _mm_set1_epi16(13)), \
                    _mm_add_epi16(_mm_add_epi16(t, t), t)), \
                _mm_set1_epi16(8)); \
            (void)b01; \
            grad = PRED_TRUNC_POW2(gx, 4, 15); \
            grad = _mm_add_epi16( \
                grad, pred_div5(_mm_sub_epi16(ne, b))); \
            grad = _mm_add_epi16(grad, \
                                 PRED_TRUNC_POW2(d_a_ww, 3, 7)); \
            grad = _mm_add_epi16( \
                grad, \
                PRED_TRUNC_POW2(_mm_sub_epi16(ne, nne), 3, 7)); \
            grad = _mm_add_epi16( \
                grad, \
                PRED_TRUNC_POW2(_mm_sub_epi16(b, c), 4, 15)); \
            grad = _mm_add_epi16( \
                grad, \
                PRED_TRUNC_POW2(_mm_sub_epi16(a, c), 4, 15)); \
            grad = _mm_min_epi16(_mm_max_epi16(grad, mn), mx); \
        } \
        __m128i pred = _mm_or_si128(_mm_and_si128(is2, grad), \
                                    _mm_andnot_si128(is2, med)); \
        __m128i act = pred_abs16(_mm_sub_epi16(a, ww)); \
        __m128i band, sign, chv, k, aux, m, ctxlo, ctxhi, lt3, ctx; \
        __m128i step; \
        int16_t tmp[5][8]; \
        int ch; \
        act = _mm_add_epi16(act, pred_abs16(_mm_sub_epi16(b, c))); \
        act = _mm_add_epi16(act, pred_abs16(_mm_sub_epi16(b, ne))); \
        act = _mm_add_epi16(act, pred_abs16(_mm_sub_epi16(a, c))); \
        act = _mm_add_epi16(act, pred_abs16(_mm_sub_epi16(b, nn))); \
        act = _mm_add_epi16(act, \
                            pred_abs16(_mm_sub_epi16(ne, nne))); \
        band = _mm_add_epi16( \
            _mm_add_epi16(pred_gt1(act, _mm_set1_epi16(8)), \
                          pred_gt1(act, _mm_set1_epi16(32))), \
            pred_gt1(act, _mm_set1_epi16(128))); \
        sign = _mm_or_si128( \
            pred_gt1(b, ne), \
            _mm_slli_epi16( \
                _mm_and_si128(_mm_cmpeq_epi16(ne, b), one), 1)); \
        chv = _mm_set_epi16(0, 0, 0, 0, 0, 2, 1, 0); \
        k = _mm_add_epi16( \
            _mm_add_epi16(_mm_mullo_epi16(branch, _mm_set1_epi16(9)), \
                          _mm_mullo_epi16(sign, _mm_set1_epi16(3))), \
            chv); \
        aux = band; \
        aux = _mm_or_si128(aux, _mm_slli_epi16(branch, 2)); \
        aux = _mm_or_si128(aux, _mm_slli_epi16(pred_gt1(c, b), 4)); \
        aux = _mm_or_si128(aux, _mm_slli_epi16(pred_gt1(a, c), 5)); \
        aux = _mm_or_si128( \
            aux, _mm_slli_epi16( \
                     _mm_and_si128(_mm_cmpeq_epi16(a, c), one), 6)); \
        aux = _mm_or_si128( \
            aux, _mm_slli_epi16(pred_gt1(act, _mm_set1_epi16(32)), \
                                7)); \
        m = pred_abs16(_mm_sub_epi16(ne, b)); \
        m = _mm_max_epi16(m, pred_abs16(_mm_sub_epi16(b, c))); \
        m = _mm_max_epi16(m, pred_abs16(_mm_sub_epi16(c, a))); \
        ctxlo = _mm_add_epi16( \
            _mm_add_epi16(_mm_mullo_epi16(band, _mm_set1_epi16(72)), \
                          _mm_mullo_epi16(chv, _mm_set1_epi16(24))), \
            _mm_add_epi16(_mm_slli_epi16(branch, 2), \
                          _mm_add_epi16( \
                              _mm_slli_epi16(pred_gt1(c, b), 1), \
                              pred_gt1(m, _mm_set1_epi16(7))))); \
        ctxhi = _mm_add_epi16(_mm_set1_epi16(216), \
                              _mm_slli_epi16(chv, 1)); \
        lt3 = _mm_cmpgt_epi16(_mm_set1_epi16(3), band); \
        ctx = _mm_or_si128(_mm_and_si128(lt3, ctxlo), \
                           _mm_andnot_si128(lt3, ctxhi)); \
        step = _mm_or_si128(_mm_and_si128(lt3, _mm_set1_epi16(12)), \
                            _mm_andnot_si128(lt3, one)); \
        _mm_storeu_si128((__m128i *)tmp[0], pred); \
        _mm_storeu_si128((__m128i *)tmp[1], k); \
        _mm_storeu_si128((__m128i *)tmp[2], ctx); \
        _mm_storeu_si128((__m128i *)tmp[3], step); \
        _mm_storeu_si128((__m128i *)tmp[4], aux); \
        for (ch = 0; ch < 3; ch++) { \
            pred3[ch] = tmp[0][ch]; \
            k3[ch] = tmp[1][ch]; \
            ctxbase3[ch] = tmp[2][ch]; \
            ctxstep3[ch] = tmp[3][ch]; \
            auxbase3[ch] = tmp[4][ch]; \
        } \
    }

INTRA_PRED3_SSE_CORE(intra_pred3_sse_core_rgb, inline, 1)
INTRA_PRED3_SSE_CORE(intra_pred3_sse_core_tr, inline, 0)
/* Decode clone instantiated after the decode loops, as
 * mode_shift_update_dec (layout). */
static ZVX_ALWAYS_INLINE void intra_pred3_sse_core_dec_rgb(
    __m128i a, __m128i b, __m128i c, __m128i ne, __m128i ww,
    __m128i nn, __m128i nne, int b01, int pred3[3], int k3[3],
    int ctxbase3[3], int ctxstep3[3], int auxbase3[3]);
static ZVX_ALWAYS_INLINE void intra_pred3_sse_core_dec_tr(
    __m128i a, __m128i b, __m128i c, __m128i ne, __m128i ww,
    __m128i nn, __m128i nne, int b01, int pred3[3], int k3[3],
    int ctxbase3[3], int ctxstep3[3], int auxbase3[3]);
/* New-entropy-mode decode clone (v0.35), defined after the
 * decode loops with the old-mode clone. */
static ZVX_ALWAYS_INLINE void intra_pred3_sse_core_dec_new(
    __m128i a, __m128i b, __m128i c, __m128i ne, __m128i ww,
    __m128i nn, __m128i nne, int is_rgb, int b01,
    int pred3[3], int k3[3],
    int ctxbase3[3], int ctxstep3[3], int auxbase3[3]);
#if ZVX_HAVE_AVX2_RT
/* AVX2/SSSE3 clone for the f4 decode loops (v0.39 decode),
 * defined with the dec_new wrappers below. */
static inline __attribute__((target("avx2"), always_inline)) void
intra_pred3_i16_dec_new_avx2(const int16_t *p, size_t stride,
                             int b01, int pred3[3], int k3[3],
                             int ctxbase3[3], int ctxstep3[3],
                             int auxbase3[3]);
static inline __attribute__((target("avx2"), always_inline)) void
intra_pred3_u8_dec_new_avx2(const uint8_t *p, size_t stride,
                            int sse_ok, int b01, int pred3[3],
                            int k3[3],
                            int ctxbase3[3], int ctxstep3[3],
                            int auxbase3[3]);
#endif

static inline void intra_pred3_i16_sse(const int16_t *p,
                                       size_t stride,
                                       int pred3[3], int k3[3],
                                       int ctxbase3[3],
                                       int ctxstep3[3],
                                       int auxbase3[3])
{
    intra_pred3_sse_core_tr(
        _mm_loadu_si128((const __m128i *)(p - 3)),
        _mm_loadu_si128((const __m128i *)(p - stride)),
        _mm_loadu_si128((const __m128i *)(p - stride - 3)),
        _mm_loadu_si128((const __m128i *)(p - stride + 3)),
        _mm_loadu_si128((const __m128i *)(p - 6)),
        _mm_loadu_si128((const __m128i *)(p - 2 * stride)),
        _mm_loadu_si128((const __m128i *)(p - 2 * stride + 3)),
        0, pred3, k3, ctxbase3, ctxstep3, auxbase3);
}

/* RGB variant: neighbour triples are bytes, unpacked to
 * epi16 lanes 0..2. The 16-byte loads read past each
 * triple into following pixels; the caller passes
 * sse_ok only when the pixel is not in the frame's last
 * row (and the interior conditions hold), which keeps
 * every load inside the w*h*3 frame buffer: the furthest
 * read is the W load at x <= w-2, y <= h-2, ending at
 * most 13 bytes past that row's last pixel, inside the
 * next row. Values are 0..255 in every lane read. */
static inline void intra_pred3_u8_sse(const uint8_t *p,
                                      size_t stride, int b01,
                                      int pred3[3], int k3[3],
                                      int ctxbase3[3],
                                      int ctxstep3[3],
                                      int auxbase3[3])
{
    __m128i zero = _mm_setzero_si128();
#define LD8(off)                                                       \
    _mm_unpacklo_epi8(                                                 \
        _mm_loadu_si128((const __m128i *)(p + (off))), zero)
    intra_pred3_sse_core_rgb(LD8(-3), LD8(-(ptrdiff_t)stride),
                         LD8(-(ptrdiff_t)stride - 3),
                         LD8(-(ptrdiff_t)stride + 3), LD8(-6),
                         LD8(-2 * (ptrdiff_t)stride),
                         LD8(-2 * (ptrdiff_t)stride + 3),
                         b01, pred3, k3, ctxbase3, ctxstep3,
                         auxbase3);
#undef LD8
}
/* Pair-prediction wrappers are defined after the decode
 * loops (v0.30): keeping the pair core's code out of the
 * text before decode_new_* preserves those loops' code
 * layout, which measured ~3% on footage decode. */
static inline void intra_pred3_i16_sse_pair(
    const int16_t *p, size_t stride, int pred3[6], int k3[6],
    int ctxbase3[6], int ctxstep3[6], int auxbase3[6]);
static inline void intra_pred3_u8_sse_pair(
    const uint8_t *p, size_t stride, int b01, int pred3[6],
    int k3[6], int ctxbase3[6], int ctxstep3[6],
    int auxbase3[6]);
#endif /* __SSE2__ */

/* Five-pixel AVX2 encode prediction (v0.31 speed): the
 * pair trick extended -- lanes 0..14 of one epi16 vector
 * are five consecutive pixels' channels, because every
 * neighbour triple of x+k is the triple k steps after
 * x's. Runtime-dispatched (the baseline build stays
 * x86-64/SSE2); defined after the decode loops with the
 * pair core for layout. Microbench vs the SSE2 pair core:
 * ~2.7x per pixel. Encode-only, same values. */
#if ZVX_HAVE_AVX2_RT
static inline int zvx_cpu_avx2(void)
{
    static _Thread_local int cached = -1;
    if (cached < 0)
        cached = __builtin_cpu_supports("avx2");
    return cached;
}
static void intra_pred3_i16_avx2_penta(
    const int16_t *p, size_t stride, int pred3[16], int k3[16],
    int ctxbase3[16], int ctxstep3[16], int auxbase3[16]);
/* v0.48 encode speed: AVX-512BW/VL dispatch for the
 * present-row scans at EOF (identical present order,
 * totals and first-present row; only the zero-test width
 * differs). */
static inline int zvx_cpu_avx512_enc(void)
{
    static _Thread_local int cached = -1;
    if (cached < 0)
        cached = __builtin_cpu_supports("avx512f") &&
                 __builtin_cpu_supports("avx512bw") &&
                 __builtin_cpu_supports("avx512vl");
    return cached;
}
#else
static inline int zvx_cpu_avx2(void) { return 0; }
static inline void intra_pred3_i16_avx2_penta(
    const int16_t *p, size_t stride, int pred3[16], int k3[16],
    int ctxbase3[16], int ctxstep3[16], int auxbase3[16])
{
    (void)p; (void)stride; (void)pred3; (void)k3;
    (void)ctxbase3; (void)ctxstep3; (void)auxbase3;
}
#endif

#if !defined(__SSE2__)
#define ZVX_PAIR_PRED 0
/* Stubs (never called: ZVX_PAIR_PRED folds the branch). */
static inline void intra_pred3_i16_sse_pair(
    const int16_t *p, size_t stride, int pred3[6], int k3[6],
    int ctxbase3[6], int ctxstep3[6], int auxbase3[6])
{
    (void)p; (void)stride; (void)pred3; (void)k3;
    (void)ctxbase3; (void)ctxstep3; (void)auxbase3;
}
static inline void intra_pred3_u8_sse_pair(
    const uint8_t *p, size_t stride, int b01, int pred3[6],
    int k3[6], int ctxbase3[6], int ctxstep3[6],
    int auxbase3[6])
{
    (void)p; (void)stride; (void)b01; (void)pred3; (void)k3;
    (void)ctxbase3; (void)ctxstep3; (void)auxbase3;
}
#endif
static inline void intra_pred3_u8(const uint8_t *p,
                                  size_t stride, int scheme,
                                  int sse_ok, int b01, int pred3[3],
                                  int k3[3], int ctxbase3[3],
                                  int ctxstep3[3],
                                  int auxbase3[3])
{
#if defined(__SSE2__)
    if (scheme == 1 && sse_ok) {
        intra_pred3_u8_sse(p, stride, b01, pred3, k3, ctxbase3,
                           ctxstep3, auxbase3);
        return;
    }
#else
    (void)sse_ok;
#endif
    intra_pred3_u8_scalar(p, stride, scheme, b01, pred3, k3,
                          ctxbase3, ctxstep3, auxbase3);
}

static inline void intra_pred3_i16(const int16_t *p,
                                   size_t stride, int scheme,
                                   int pred3[3], int k3[3],
                                   int ctxbase3[3],
                                   int ctxstep3[3],
                                   int auxbase3[3])
{
#if defined(__SSE2__)
    if (scheme == 1) {
        intra_pred3_i16_sse(p, stride, pred3, k3, ctxbase3,
                            ctxstep3, auxbase3);
        return;
    }
#endif
    intra_pred3_i16_scalar(p, stride, scheme, 0, pred3, k3,
                           ctxbase3, ctxstep3, auxbase3);
}

/* Decode-only prediction entry (v0.31 speed): the profile
 * showed intra_pred3_i16_sse as a separate call taking
 * ~22% of footage decode; forcing it (and the SSE2 core
 * clone under it) into the decode loops measured
 * footage decode ~-5%, while forcing the same inlining at
 * every call site (encode residuals included) cost encode
 * ~+2% and ball decode ~+4% from text bloat/layout. So
 * only the decode loops call these wrappers; encode keeps
 * the plain entry points. Same values in every build:
 * non-SSE2 and non-GNU/clang fall back to the scalar core
 * (scheme 1, the only scheme the decode loops request). */
static ZVX_ALWAYS_INLINE void intra_pred3_i16_dec(
    const int16_t *p, size_t stride, int pred3[3], int k3[3],
    int ctxbase3[3], int ctxstep3[3], int auxbase3[3])
{
#if defined(__SSE2__)
    intra_pred3_sse_core_dec_tr(
        _mm_loadu_si128((const __m128i *)(p - 3)),
        _mm_loadu_si128((const __m128i *)(p - stride)),
        _mm_loadu_si128((const __m128i *)(p - stride - 3)),
        _mm_loadu_si128((const __m128i *)(p - stride + 3)),
        _mm_loadu_si128((const __m128i *)(p - 6)),
        _mm_loadu_si128((const __m128i *)(p - 2 * stride)),
        _mm_loadu_si128((const __m128i *)(p - 2 * stride + 3)),
        0, pred3, k3, ctxbase3, ctxstep3, auxbase3);
#else
    intra_pred3_i16_scalar(p, stride, 1, 0, pred3, k3, ctxbase3,
                           ctxstep3, auxbase3);
#endif
}
static ZVX_ALWAYS_INLINE void intra_pred3_u8_dec(
    const uint8_t *p, size_t stride, int sse_ok, int b01,
    int pred3[3],
    int k3[3], int ctxbase3[3], int ctxstep3[3],
    int auxbase3[3])
{
#if defined(__SSE2__)
    if (sse_ok) {
        __m128i zero = _mm_setzero_si128();
#define LD8D(off) \
    _mm_unpacklo_epi8( \
        _mm_loadu_si128((const __m128i *)(p + (off))), zero)
        intra_pred3_sse_core_dec_rgb(
            LD8D(-3), LD8D(-(ptrdiff_t)stride),
            LD8D(-(ptrdiff_t)stride - 3),
            LD8D(-(ptrdiff_t)stride + 3), LD8D(-6),
            LD8D(-2 * (ptrdiff_t)stride),
            LD8D(-2 * (ptrdiff_t)stride + 3),
            b01, pred3, k3, ctxbase3, ctxstep3, auxbase3);
#undef LD8D
        return;
    }
#else
    (void)sse_ok;
#endif
    intra_pred3_u8_scalar(p, stride, 1, b01, pred3, k3, ctxbase3,
                          ctxstep3, auxbase3);
}

/* New-entropy-mode decode prediction wrappers (v0.35),
 * defined after the decode loops with their SSE core
 * clone (layout: keeping their text out of the code
 * before the decode loops). */
static ZVX_ALWAYS_INLINE void intra_pred3_i16_dec_new(
    const int16_t *p, size_t stride, int b01, int pred3[3],
    int k3[3], int ctxbase3[3], int ctxstep3[3],
    int auxbase3[3]);
static ZVX_ALWAYS_INLINE void intra_pred3_u8_dec_new(
    const uint8_t *p, size_t stride, int sse_ok, int b01,
    int pred3[3], int k3[3], int ctxbase3[3], int ctxstep3[3],
    int auxbase3[3]);

static uint32_t zigzag(int r)
{
    /* 0, -1, 1, -2, 2, ... -> 0, 1, 2, 3, 4, ... Branchless
     * form (v0.22): (r << 1) ^ (r >> 31) computed on the
     * unsigned bit pattern, exact for every r this codec
     * passes (|r| <= 510 residuals, small MV diffs). */
    return ((uint32_t)r << 1) ^ (r < 0 ? 0xffffffffu : 0u);
}

static int unzigzag(uint32_t z)
{
    /* Via memcpy: converting a uint32_t above INT_MAX to int
     * is implementation-defined; this is exact for every z
     * and compiles to the same xor as the old cast form. */
    uint32_t v = (z >> 1) ^ (0u - (z & 1u));
    int32_t r;
    memcpy(&r, &v, sizeof r);
    return r;
}

/* The reversible YCoCg-R transform: shared definitions in
 * codec5 (zvx_ycocg_forward / zvx_ycocg_inverse, codec5.h);
 * identical inlined copies (ycocg_forward_i /
 * ycocg_inverse_i) are defined below. */

#if ZVX_HAVE_AVX2_RT
/* Vectorised forward transform of 8 pixels (v0.35 encode
 * speed): deinterleave RGB bytes to epi16 channels, apply
 * the same integer formulas as dom_forward (arithmetic
 * right shift is floor division by 2/4 for these ranges,
 * matching floor_div2_i/floor_div4_i), interleave int16
 * triples. Values are identical per pixel. */
static __attribute__((target("avx2"))) inline void
transform8_avx2(const uint8_t *p, int dom, int16_t *op)
{
    __m128i a = _mm_loadu_si128((const __m128i *)p);
    /* Only b[0..7] are used (8 px = 24 bytes); loadl avoids
     * reading past an exact-size frame buffer (review M1). */
    __m128i b = _mm_loadl_epi64((const __m128i *)(p + 16));
    __m128i R = _mm_cvtepu8_epi16(_mm_or_si128(
        _mm_shuffle_epi8(
            a, _mm_setr_epi8(0, 3, 6, 9, 12, 15, -1, -1, -1,
                             -1, -1, -1, -1, -1, -1, -1)),
        _mm_shuffle_epi8(
            b, _mm_setr_epi8(-1, -1, -1, -1, -1, -1, 2, 5, -1,
                             -1, -1, -1, -1, -1, -1, -1))));
    __m128i G = _mm_cvtepu8_epi16(_mm_or_si128(
        _mm_shuffle_epi8(
            a, _mm_setr_epi8(1, 4, 7, 10, 13, -1, -1, -1, -1,
                             -1, -1, -1, -1, -1, -1, -1)),
        _mm_shuffle_epi8(
            b, _mm_setr_epi8(-1, -1, -1, -1, -1, 0, 3, 6, -1,
                             -1, -1, -1, -1, -1, -1, -1))));
    __m128i B = _mm_cvtepu8_epi16(_mm_or_si128(
        _mm_shuffle_epi8(
            a, _mm_setr_epi8(2, 5, 8, 11, 14, -1, -1, -1, -1,
                             -1, -1, -1, -1, -1, -1, -1)),
        _mm_shuffle_epi8(
            b, _mm_setr_epi8(-1, -1, -1, -1, -1, 1, 4, 7, -1,
                             -1, -1, -1, -1, -1, -1, -1))));
    __m128i c0, c1, c2, t0, t1;
    if (dom == DOM_GDIFF) {
        c0 = G;
        c1 = _mm_sub_epi16(R, G);
        c2 = _mm_sub_epi16(B, G);
    } else if (dom == DOM_RDIFF) {
        c0 = R;
        c1 = _mm_sub_epi16(G, R);
        c2 = _mm_sub_epi16(B, R);
    } else if (dom == DOM_YLIFT) {
        c1 = _mm_sub_epi16(R, G);
        c2 = _mm_sub_epi16(B, G);
        c0 = _mm_add_epi16(
            G, _mm_srai_epi16(_mm_add_epi16(c1, c2), 2));
        /* v22 chroma-lift: c2 -= floor(85*c1/256); srai
         * is arithmetic (floor) on epi16, 85*c1 fits. */
        c2 = _mm_sub_epi16(c2, _mm_srai_epi16(
            _mm_mullo_epi16(c1, _mm_set1_epi16(85)), 8));
    } else { /* DOM_YCOCG */
        __m128i co = _mm_sub_epi16(R, B);
        __m128i t = _mm_add_epi16(B, _mm_srai_epi16(co, 1));
        __m128i cg = _mm_sub_epi16(G, t);
        c0 = _mm_add_epi16(t, _mm_srai_epi16(cg, 1));
        c1 = co;
        c2 = cg;
    }
    t0 = _mm_unpacklo_epi16(c0, c1); /* c0[0..3] c1[0..3] */
    t1 = _mm_unpackhi_epi16(c0, c1); /* c0[4..7] c1[4..7] */
    _mm_storeu_si128(
        (__m128i *)op,
        _mm_or_si128(
            _mm_shuffle_epi8(
                t0, _mm_setr_epi8(0, 1, 2, 3, -1, -1, 4, 5, 6,
                                  7, -1, -1, 8, 9, 10, 11)),
            _mm_shuffle_epi8(
                c2, _mm_setr_epi8(-1, -1, -1, -1, 0, 1, -1, -1,
                                  -1, -1, 2, 3, -1, -1, -1,
                                  -1))));
    _mm_storeu_si128(
        (__m128i *)(op + 8),
        _mm_or_si128(
            _mm_or_si128(
                _mm_shuffle_epi8(
                    t0,
                    _mm_setr_epi8(-1, -1, 12, 13, 14, 15, -1,
                                  -1, -1, -1, -1, -1, -1, -1,
                                  -1, -1)),
                _mm_shuffle_epi8(
                    t1,
                    _mm_setr_epi8(-1, -1, -1, -1, -1, -1, -1,
                                  -1, 0, 1, 2, 3, -1, -1, 4,
                                  5))),
            _mm_shuffle_epi8(
                c2, _mm_setr_epi8(4, 5, -1, -1, -1, -1, 6, 7,
                                  -1, -1, -1, -1, 8, 9, -1,
                                  -1))));
    _mm_storeu_si128(
        (__m128i *)(op + 16),
        _mm_or_si128(
            _mm_shuffle_epi8(
                t1, _mm_setr_epi8(6, 7, -1, -1, 8, 9, 10, 11,
                                  -1, -1, 12, 13, 14, 15, -1,
                                  -1)),
            _mm_shuffle_epi8(
                c2, _mm_setr_epi8(-1, -1, 10, 11, -1, -1, -1,
                                  -1, 12, 13, -1, -1, -1, -1,
                                  14, 15))));
}
#else
static inline void transform8_avx2(const uint8_t *p, int dom,
                                   int16_t *op)
{
    (void)p; (void)dom; (void)op;
}
#endif /* ZVX_HAVE_AVX2_RT */

/* Transform one tile of the current frame into a tile-local
 * int16 buffer in transform dom (stride tw). Only called
 * for dom != DOM_RGB; RGB residuals read the frame directly.
 * Templated on dom (v0.23) so dom_forward's switch folds and
 * the pointers advance; same values per pixel. */
#define TRANSFORM_TILE_DOM(NAME, DOM)                              \
    static void NAME(const uint8_t *rgb, uint32_t w,               \
                     uint32_t tx0, uint32_t ty0,                   \
                     uint32_t tw, uint32_t th, int16_t *out)       \
    {                                                              \
        uint32_t ly, lx;                                           \
        int16_t *op = out;                                         \
        for (ly = 0; ly < th; ly++) {                              \
            const uint8_t *cp =                                    \
                rgb + ((size_t)(ty0 + ly) * w + tx0) * 3;          \
            lx = 0;                                                \
            if (zvx_cpu_avx2())                                    \
                for (; lx + 8 <= tw; lx += 8) {                    \
                    transform8_avx2(cp, DOM, op);                  \
                    cp += 24;                                      \
                    op += 24;                                      \
                }                                                  \
            for (; lx < tw; lx++) {                                \
                int v[3];                                          \
                dom_forward(DOM, cp[0], cp[1], cp[2], v);          \
                op[0] = (int16_t)v[0];                             \
                op[1] = (int16_t)v[1];                             \
                op[2] = (int16_t)v[2];                             \
                cp += 3;                                           \
                op += 3;                                           \
            }                                                      \
        }                                                          \
    }

TRANSFORM_TILE_DOM(transform_tile_ycocg, DOM_YCOCG)
TRANSFORM_TILE_DOM(transform_tile_gdiff, DOM_GDIFF)
TRANSFORM_TILE_DOM(transform_tile_rdiff, DOM_RDIFF)
TRANSFORM_TILE_DOM(transform_tile_ylift, DOM_YLIFT)

#undef TRANSFORM_TILE_DOM

static void transform_tile_dom(const uint8_t *rgb, uint32_t w,
                               uint32_t tx0, uint32_t ty0,
                               uint32_t tw, uint32_t th, int dom,
                               int16_t *out)
{
    if (dom == DOM_YCOCG)
        transform_tile_ycocg(rgb, w, tx0, ty0, tw, th, out);
    else if (dom == DOM_GDIFF)
        transform_tile_gdiff(rgb, w, tx0, ty0, tw, th, out);
    else if (dom == DOM_RDIFF)
        transform_tile_rdiff(rgb, w, tx0, ty0, tw, th, out);
    else if (dom == DOM_YLIFT)
        transform_tile_ylift(rgb, w, tx0, ty0, tw, th, out);
    /* DOM_RGB never reaches here (caller skips the transform);
     * anything else is a no-op rather than a silent Rdiff. */
}

/* Unsigned LEB128. Returns 0 on success, -1 when out of space. */
static int write_uvarint(uint8_t *out, size_t cap, size_t *pos,
                         uint32_t v)
{
    do {
        uint8_t b;
        if (*pos >= cap)
            return -1;
        b = (uint8_t)(v & 0x7fu);
        v >>= 7;
        if (v != 0)
            b |= 0x80u;
        out[(*pos)++] = b;
    } while (v != 0);
    return 0;
}

static int read_uvarint(const uint8_t *data, size_t len, size_t *pos,
                        uint32_t *v)
{
    uint32_t r = 0;
    int shift = 0;

    for (;;) {
        uint8_t b;
        if (*pos >= len)
            return -1;
        b = data[(*pos)++];
        r |= (uint32_t)(b & 0x7fu) << shift;
        if ((b & 0x80u) == 0)
            break;
        shift += 7;
        if (shift > 28)
            return -1;
    }
    *v = r;
    return 0;
}

/* ------------------------------------------------------------------ */
/* Exp-Golomb table coding (v7).                                      */
/*                                                                    */
/* Order-0 Exp-Golomb: value v >= 0 is written as                     */
/* floor(log2(v + 1)) zero bits followed by v + 1 in binary           */
/* (MSB first), for a total of 2*floor(log2(v + 1)) + 1 bits.         */
/* v = 0 costs 1 bit, which is the common case for both table         */
/* fields: most symbol gaps are 0 (consecutive symbols) and a         */
/* third of frequencies are 1 (freq - 1 = 0).                         */
/* ------------------------------------------------------------------ */

/* floor(log2(v + 1)) via clz (v0.20; callers pass table
 * gaps/frequencies, always far from UINT32_MAX, but keep the
 * old wrap-to-zero behaviour exact rather than clz(0)). */
static inline int eg_lz(uint32_t v)
{
    uint32_t code = v + 1;
    if (code == 0)
        return 0;
#if defined(__GNUC__) || defined(__clang__)
    return 31 - __builtin_clz(code);
#else
    {
        int lz = 0;
        while (code >>= 1)
            lz++;
        return lz;
    }
#endif
}

static int eg_bits(uint32_t v)
{
    return 2 * eg_lz(v) + 1;
}

/* Order-2 Exp-Golomb (v13 table freq fields): eg(v >> 2)
 * followed by the low 2 bits of v, eg_bits(v >> 2) + 2 bits
 * total. Frequencies cluster at larger values than gaps, so
 * the two raw low bits pay (v026-size: table freq order-2
 * is -0.07% footage / -1.9% pan / -6.2% ball; gap order
 * stays 0, order-1/2 gaps lose everywhere). */
static int eg2_bits(uint32_t v)
{
    return eg_bits(v >> 2) + 2;
}

/* Order-k Exp-Golomb bit length (v16 table coding). */
static int egk_bits(uint32_t v, int k)
{
    return eg_bits(v >> k) + k;
}

/* v16 table set kinds for exact costing / table I/O. */
#define TSET_GENERIC 0 /* count-esc + gaps + EGk freqs, last derived */
#define TSET_BINARY 1  /* esc-min binary code, EG9 (v18) */
#define TSET_MAG 2     /* empty-esc + bitmap8 + EG8 freqs, last derived */

/* Binary table code length in bits for split f1 (f0 = 4096-f1;
 * f1 = 0 also encodes an empty context): v = min(f1, 4096-f1);
 * v = 0 costs 2 bits (escape + side), otherwise 1 escape bit +
 * EG9(v-1) + side bit (side omitted at v = 2048). The EG9
 * order (v18, was EG4) matches the typical coded magnitude:
 * v is usually in the hundreds. */
static int bin_table_bits(int f1)
{
    int v = f1 < 4096 - f1 ? f1 : 4096 - f1;
    if (v == 0)
        return 2;
    return (v == 2048 ? 0 : 1) + 1 + egk_bits((uint32_t)v - 1u, 9);
}

/* Quantized binary table code length (v19): f1q is the
 * split in units of 1 << quant_shift (budget
 * psize = 4096 >> quant_shift), coded with the esc-min
 * code at Exp-Golomb order 9 - quant_shift. At shift 0
 * this is bin_table_bits. */
static int bin_table_bits_q(int f1q, int psize, int eg_order)
{
    int v = f1q < psize - f1q ? f1q : psize - f1q;
    if (v == 0)
        return 2;
    return (v == psize / 2 ? 0 : 1) + 1 +
           egk_bits((uint32_t)v - 1u, eg_order);
}

/* eg2_bits(v) for v in 0..4096 and the binary-context table
 * byte count by f1 (1..4095), for exact costing: same values
 * as the clz form, one load instead of two clz chains in the
 * snap/swap/binary inner loops. */
static uint8_t eg2_tab[4097];
static uint8_t bin_tb_tab[4096];
static uint8_t eg3_tab[4097];
static uint8_t eg4_tab[4097];
static uint8_t eg8_tab[4097];
static uint8_t eg6_tab[4097]; /* v19 mag quant EG6 */
static uint8_t eg1_tab[4097]; /* v20 tail quant EG1 */
static uint8_t eg5_tab[4097]; /* v20 mag quant EG5 */
static uint8_t eg7_tab[4097]; /* v0.41 bin table EG7 */
static uint8_t eg9_tab[4097]; /* v0.41 bin table EG9 */
static uint8_t eg0_tab[4097]; /* v22 EG choice / old quant */
static uint8_t eg10_tab[4097]; /* v22 sign EG+1 */
static uint8_t bin_tb16_tab[4097]; /* bin_table_bits by f1 0..4096 */


/* Coded size in BITS of one context's frequency table in the
 * v16 packed table bitstream (one bitstream per transform /
 * set, byte-aligned only at the end of the set): binary sets
 * use the esc-min code above; magnitude sets an empty-escape
 * bit + 8-bit symbol bitmap + EG8(freq - 1) for every present
 * symbol except the last (derived from the 4096 sum); generic
 * sets an empty-escape bit + EG_count(count-1) + EG0 gaps +
 * EGk(freq-1) except the last present symbol. Empty generic /
 * magnitude contexts cost 1 bit, empty binary contexts 2. */
static size_t table_bits_present(const uint16_t *freq,
                                 const uint16_t *present,
                                 int npresent, int set_kind,
                                 int eg_order, int count_order,
                                 int quant_shift)
{
    size_t bits;
    int prev = -1, j;
    if (set_kind == TSET_BINARY) {
        if (npresent == 0)
            return 2;
        return (size_t)bin_table_bits_q(
            freq[1] >> quant_shift, 4096 >> quant_shift,
            eg_order);
    }
    if (npresent == 0)
        return 1;
    if (set_kind == TSET_MAG) {
        bits = 1 + 8;
        for (j = 0; j + 1 < npresent; j++)
            bits += (size_t)egk_bits(
                ((uint32_t)freq[present[j]] >> quant_shift) -
                    1u,
                eg_order);
        return bits;
    }
    bits = 1 + (size_t)egk_bits((uint32_t)npresent - 1u, count_order);
    for (j = 0; j < npresent; j++) {
        int sym = present[j];
        bits += (size_t)eg_bits((uint32_t)(sym - prev - 1));
        if (j + 1 < npresent)
            bits += (size_t)egk_bits(
                    ((uint32_t)freq[sym] >> quant_shift) - 1u,
                    eg_order);
        prev = sym;
    }
    return bits;
}

static size_t table_bits(const uint16_t *freq, int nsyms,
                         int set_kind, int eg_order, int count_order,
                         int quant_shift)
{
    uint16_t present[ZVX_SYMS_YCOCG];
    int npresent = 0, s2;
    for (s2 = 0; s2 < nsyms; s2++)
        if (freq[s2] != 0)
            present[npresent++] = (uint16_t)s2;
    return table_bits_present(freq, present, npresent, set_kind,
                              eg_order, count_order, quant_shift);
}

typedef struct {
    uint8_t *buf;
    size_t byte_pos;
    uint32_t acc;   /* pending bits, low acc_bits of acc */
    int acc_bits;   /* 0..7 between writes */
} bit_writer;

static void bw_put_bits(bit_writer *bw, uint32_t v, int n)
{
    bw->acc = (bw->acc << n) | v;
    bw->acc_bits += n;
    while (bw->acc_bits >= 8) {
        bw->acc_bits -= 8;
        bw->buf[bw->byte_pos++] =
            (uint8_t)(bw->acc >> bw->acc_bits);
    }
    if (bw->acc_bits > 0)
        bw->acc &= (1u << bw->acc_bits) - 1u;
    else
        bw->acc = 0;
}

static void bw_put_eg(bit_writer *bw, uint32_t v)
{
    uint32_t code = v + 1;
    int lz = eg_lz(v);
    if (lz > 0)
        bw_put_bits(bw, 0, lz);
    bw_put_bits(bw, code, lz + 1);
}


static void bw_put_egk(bit_writer *bw, uint32_t v, int k)
{
    bw_put_eg(bw, v >> k);
    if (k > 0)
        bw_put_bits(bw, v & ((1u << k) - 1u), k);
}

/* Pad the final byte with zero bits. Returns bytes written. */
static size_t bw_finish(bit_writer *bw)
{
    if (bw->acc_bits > 0) {
        bw->buf[bw->byte_pos++] =
            (uint8_t)(bw->acc << (8 - bw->acc_bits));
        bw->acc = 0;
        bw->acc_bits = 0;
    }
    return bw->byte_pos;
}

typedef struct {
    const uint8_t *data;
    size_t len;
    size_t byte_pos; /* next byte to load */
    uint32_t acc;    /* current byte; low acc_bits are unread */
    int acc_bits;    /* 0..8 */
} bit_reader;

static int br_get_bit(bit_reader *br)
{
    if (br->acc_bits == 0) {
        if (br->byte_pos >= br->len)
            return -1;
        br->acc = br->data[br->byte_pos++];
        br->acc_bits = 8;
    }
    br->acc_bits--;
    return (int)((br->acc >> br->acc_bits) & 1u);
}

/* Read one Exp-Golomb value. Leading zeros are capped at 12:
 * the largest legal table value is freq - 1 = 4095 (code 4096,
 * 12 leading zeros); gaps are at most 1020. Anything longer is
 * corrupt, and the cap also bounds the shift below. */
static int br_get_eg(bit_reader *br, uint32_t *v)
{
    int lz = 0, i, bit;
    uint32_t suffix = 0;
    for (;;) {
        bit = br_get_bit(br);
        if (bit < 0)
            return -1;
        if (bit == 1)
            break;
        if (++lz > 12)
            return -1;
    }
    for (i = 0; i < lz; i++) {
        bit = br_get_bit(br);
        if (bit < 0)
            return -1;
        suffix = (suffix << 1) | (uint32_t)bit;
    }
    *v = ((1u << lz) | suffix) - 1u;
    return 0;
}

/* Read one order-2 Exp-Golomb value (see eg2_bits). The
 * order-0 part is capped by br_get_eg as before; the result
 * is at most (8190 << 2) | 3, and callers range-check it. */

static int br_get_egk(bit_reader *br, uint32_t *v, int k)
{
    uint32_t hi;
    int i, bit;
    if (br_get_eg(br, &hi) != 0)
        return -1;
    if (hi > (0xffffffffu >> k))
        return -1;
    *v = hi << k;
    for (i = 0; i < k; i++) {
        bit = br_get_bit(br);
        if (bit < 0)
            return -1;
        *v |= (uint32_t)bit << (k - 1 - i);
    }
    return 0;
}

/* After a context's entries: the unread bits of the final byte
 * must be the zero padding the encoder wrote. Returns the byte
 * position just past the bitstream, or 0 on corrupt padding
 * (a real position is always > 0 here: the frame header
 * alone is 9 bytes). */
static size_t br_finish(bit_reader *br)
{
    if (br->acc_bits > 0 &&
        (br->acc & ((1u << br->acc_bits) - 1u)) != 0)
        return 0;
    return br->byte_pos;
}



/* Tile grid helpers. */
static uint32_t tile_cols(uint32_t w)
{
    return (w + TILE_SIZE - 1) / TILE_SIZE;
}

static uint32_t tile_rows(uint32_t h)
{
    return (h + TILE_SIZE - 1) / TILE_SIZE;
}

static int dims_valid(uint32_t w, uint32_t h)
{
    if (w == 0 || h == 0 || w > ZVX_MAX_DIM || h > ZVX_MAX_DIM)
        return 0;
    if ((uint64_t)w * h > ZVX_MAX_PIXELS)
        return 0;
    return 1;
}

size_t zvx_codec23_max_size(uint32_t w, uint32_t h)
{
    uint64_t blocks, tiles, total;

    if (!dims_valid(w, h))
        return 0;
    blocks = (uint64_t)((w + BLOCK_SIZE - 1) / BLOCK_SIZE) *
             ((h + BLOCK_SIZE - 1) / BLOCK_SIZE);
    tiles = (uint64_t)tile_cols(w) * tile_rows(h);
    /* 9 header + 1 mask + mode/MV allowance + pooled tables
     * + tiles. One pooled table holds at most 1021 entries;
     * each entry costs at most 44 Exp-Golomb bits (gap <=
     * 1020 is 19 bits, freq - 1 <= 4095 is 25 bits) plus a
     * 2-byte count varint, so a context table is at most
     * 2 + ceil(1021 * 44 / 8) = 5618 bytes and the pooled
     * section at most 5 * 234 * 5618 bytes. A tile never
     * exceeds its raw fallback (9 + tw*th*3) plus the
     * 4-byte length prefix; the extra 12 bytes per tile
     * cover the 16-byte (was 4-byte) rANS state header
     * conservatively. */
    total = 4 + blocks * 5 +
            (uint64_t)ZVX_NDOM * ZVX_NCTX234 * 5618 +
            tiles * (4 + 9 + 12) + (uint64_t)w * h * 3;
    if (total > (uint64_t)SIZE_MAX)
        return 0;
    return (size_t)total;
}

/* ------------------------------------------------------------------ */
/* Motion compensation.                                               */
/* ------------------------------------------------------------------ */

/* Reference RGB triple with edge clamping. Loads all three
 * channels at once: the old per-channel ref_sample recomputed
 * the same index and bounds checks three times per pixel. */
static inline void ref_pixel(const uint8_t *ref, uint32_t w, uint32_t h,
                      int x, int y, int rgb[3])
{
    const uint8_t *p;

    if (x < 0)
        x = 0;
    if (x >= (int)w)
        x = (int)w - 1;
    if (y < 0)
        y = 0;
    if (y >= (int)h)
        y = (int)h - 1;
    p = ref + ((size_t)y * w + (uint32_t)x) * 3;
    rgb[0] = p[0];
    rgb[1] = p[1];
    rgb[2] = p[2];
}

/* Motion-compensated RGB triple: mx, my are in half-pel units.
 * The up-to-four reference triples are loaded once and blended
 * per channel (the old mc_sample did the same four loads
 * separately for each channel). Values are identical to the old
 * per-channel version: same clamping, same rounding. */
static inline void mc_pixel(const uint8_t *ref, uint32_t w, uint32_t h,
                     int x, int y, int mx, int my, int rgb[3])
{
    int ix = mx >> 1, iy = my >> 1;
    int fx = mx & 1, fy = my & 1;
    int a[3], b[3], c[3], d[3];
    int ch;

    ref_pixel(ref, w, h, x + ix, y + iy, a);
    if (!fx && !fy) {
        for (ch = 0; ch < 3; ch++)
            rgb[ch] = a[ch];
        return;
    }
    if (fx && !fy) {
        ref_pixel(ref, w, h, x + ix + 1, y + iy, b);
        for (ch = 0; ch < 3; ch++)
            rgb[ch] = (a[ch] + b[ch] + 1) / 2;
        return;
    }
    if (!fx && fy) {
        ref_pixel(ref, w, h, x + ix, y + iy + 1, c);
        for (ch = 0; ch < 3; ch++)
            rgb[ch] = (a[ch] + c[ch] + 1) / 2;
        return;
    }
    ref_pixel(ref, w, h, x + ix + 1, y + iy, b);
    ref_pixel(ref, w, h, x + ix, y + iy + 1, c);
    ref_pixel(ref, w, h, x + ix + 1, y + iy + 1, d);
    for (ch = 0; ch < 3; ch++)
        rgb[ch] = (a[ch] + b[ch] + c[ch] + d[ch] + 2) / 4;
}

/* YCoCg-R transform, inlined (identical arithmetic to
 * zvx_ycocg_forward / zvx_ycocg_inverse in codec5.c, which stay
 * the shared definitions for the older codecs; the brute-force
 * transform test plus the byte-identical output check pin the
 * equivalence). The out-of-line calls cost a measurable share
 * of encode/decode at ~83M symbols per footage clip. */
static inline int floor_div2_i(int x)
{
    return (x - (x & 1)) / 2;
}

static inline void ycocg_forward_i(int r, int g, int b,
                                   int *y, int *co, int *cg)
{
    int c_o = r - b;
    int t = b + floor_div2_i(c_o);
    int c_g = g - t;
    *y = t + floor_div2_i(c_g);
    *co = c_o;
    *cg = c_g;
}

static inline void ycocg_inverse_i(int y, int co, int cg,
                                   int *r, int *g, int *b)
{
    int t = y - floor_div2_i(cg);
    int gg = cg + t;
    int bb = t - floor_div2_i(co);
    *r = bb + co;
    *g = gg;
    *b = bb;
}

/* Motion-compensated plane cache for one block row of a tile.
 * A plane holds the MC pixels of one 16x16 block plus the
 * neighbour halo the context model reads: block-local coords
 * px -2..16, py -2..15, per channel, in the tile's transform
 * domain. Tiles are at most TILE_SIZE wide, so at most
 * 32 block columns; the whole cache is 32*3*18*19 int16 =
 * ~66 KiB on the stack. Raster-order coding revisits each
 * block on 16 pixel rows interleaved with its row neighbours,
 * so caching only the last block (the pre-v0.14 code) rebuilt
 * every plane 16 times. Values are identical either way: same
 * mc_pixel arithmetic, same clamping, same transform. */
#define MC_PLANE_W 19
#define MC_PLANE_H 18
#define MC_MAX_COLS (TILE_SIZE / BLOCK_SIZE)

typedef struct {
    int16_t plane[MC_MAX_COLS][3][MC_PLANE_H][MC_PLANE_W];
    uint8_t valid[MC_MAX_COLS];
    uint32_t by; /* block row the valid flags belong to */
} mc_row_cache;

static void mc_row_cache_init(mc_row_cache *cache)
{
    memset(cache->valid, 0, sizeof(cache->valid));
    cache->by = 0xffffffffu;
}

/* Build (or fetch) the MC plane of block (bx, by), which sits
 * at tile-local block column `col`. Returns a pointer to
 * [3][MC_PLANE_H][MC_PLANE_W] int16 values. */
#if ZVX_HAVE_AVX2_RT
/* AVX2/SSSE3 MC plane row (v0.31 speed): 19 pixels of the
 * mc_row_plane fast path -- half-pel average, deinterleave
 * to planar epi16, colour transform in epi16. Every value
 * is the scalar loop's integer (avg_epu8 is (a+b+1)/2, the
 * diagonal widens for (a+b+c+d+2)/4, dom transforms are the
 * dom_forward formulas with arithmetic shifts). Pixels
 * 16..18 are the scalar tail. Runtime-dispatched. */
static __attribute__((target("avx2"))) void
mc_plane_row_avx2(const uint8_t *rp, const uint8_t *rp1, int fx,
                  int fy, int dom, int16_t *pl, int py)
{
    /* Deinterleave masks, shift baked in as -1 padding
     * (same table as zvx.c unpack_row_ssse3). */
    static const int8_t sh[3][3][16] = {
        { { 0, 3, 6, 9, 12, 15, -1, -1, -1, -1, -1, -1, -1,
            -1, -1, -1 },
          { -1, -1, -1, -1, -1, -1, 2, 5, 8, 11, 14, -1,
            -1, -1, -1, -1 },
          { -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, 1,
            4, 7, 10, 13 } },
        { { 1, 4, 7, 10, 13, -1, -1, -1, -1, -1, -1, -1,
            -1, -1, -1, -1 },
          { -1, -1, -1, -1, -1, 0, 3, 6, 9, 12, 15, -1,
            -1, -1, -1, -1 },
          { -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, 2,
            5, 8, 11, 14 } },
        { { 2, 5, 8, 11, 14, -1, -1, -1, -1, -1, -1, -1,
            -1, -1, -1, -1 },
          { -1, -1, -1, -1, -1, 1, 4, 7, 10, 13, -1, -1,
            -1, -1, -1, -1 },
          { -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, 0, 3,
            6, 9, 12, 15 } }
    };
    __m128i v[3], chv[3];
    int j, px;
    if (fx && fy) {
        for (j = 0; j < 3; j++) {
            __m128i a = _mm_loadu_si128(
                (const __m128i *)(rp + 16 * j));
            __m128i b = _mm_loadu_si128(
                (const __m128i *)(rp + 16 * j + 3));
            __m128i c = _mm_loadu_si128(
                (const __m128i *)(rp1 + 16 * j));
            __m128i d = _mm_loadu_si128(
                (const __m128i *)(rp1 + 16 * j + 3));
            __m256i sum = _mm256_add_epi16(
                _mm256_add_epi16(_mm256_cvtepu8_epi16(a),
                                 _mm256_cvtepu8_epi16(b)),
                _mm256_add_epi16(_mm256_cvtepu8_epi16(c),
                                 _mm256_cvtepu8_epi16(d)));
            __m256i avg = _mm256_srli_epi16(
                _mm256_add_epi16(sum, _mm256_set1_epi16(2)), 2);
            v[j] = _mm_packus_epi16(
                _mm256_castsi256_si128(avg),
                _mm256_extracti128_si256(avg, 1));
        }
    } else {
        for (j = 0; j < 3; j++) {
            __m128i a = _mm_loadu_si128(
                (const __m128i *)(rp + 16 * j));
            if (fx)
                a = _mm_avg_epu8(
                    a, _mm_loadu_si128(
                           (const __m128i *)(rp + 16 * j + 3)));
            else if (fy)
                a = _mm_avg_epu8(
                    a, _mm_loadu_si128(
                           (const __m128i *)(rp1 + 16 * j)));
            v[j] = a;
        }
    }
    for (j = 0; j < 3; j++)
        chv[j] = _mm_or_si128(
            _mm_shuffle_epi8(
                v[0], _mm_loadu_si128((const __m128i *)sh[j][0])),
            _mm_or_si128(
                _mm_shuffle_epi8(
                    v[1],
                    _mm_loadu_si128((const __m128i *)sh[j][1])),
                _mm_shuffle_epi8(
                    v[2],
                    _mm_loadu_si128((const __m128i *)sh[j][2]))));
    {
        __m256i r = _mm256_cvtepu8_epi16(chv[0]);
        __m256i g = _mm256_cvtepu8_epi16(chv[1]);
        __m256i b = _mm256_cvtepu8_epi16(chv[2]);
        __m256i o0, o1, o2;
        switch (dom) {
        case DOM_YCOCG: {
            __m256i co = _mm256_sub_epi16(r, b);
            __m256i t = _mm256_add_epi16(
                b, _mm256_srai_epi16(co, 1));
            __m256i cg = _mm256_sub_epi16(g, t);
            o0 = _mm256_add_epi16(t, _mm256_srai_epi16(cg, 1));
            o1 = co;
            o2 = cg;
            break;
        }
        case DOM_GDIFF:
            o0 = g;
            o1 = _mm256_sub_epi16(r, g);
            o2 = _mm256_sub_epi16(b, g);
            break;
        case DOM_RDIFF:
            o0 = r;
            o1 = _mm256_sub_epi16(g, r);
            o2 = _mm256_sub_epi16(b, r);
            break;
        case DOM_YLIFT: {
            __m256i d1 = _mm256_sub_epi16(r, g);
            __m256i d2 = _mm256_sub_epi16(b, g);
            o0 = _mm256_add_epi16(
                g, _mm256_srai_epi16(
                       _mm256_add_epi16(d1, d2), 2));
            o1 = d1;
            /* v22 chroma-lift: floor(85*d1/256) */
            o2 = _mm256_sub_epi16(d2, _mm256_srai_epi16(
                _mm256_mullo_epi16(d1, _mm256_set1_epi16(85)),
                8));
            break;
        }
        default:
            o0 = r;
            o1 = g;
            o2 = b;
            break;
        }
        _mm256_storeu_si256(
            (__m256i *)(pl + py * MC_PLANE_W), o0);
        _mm256_storeu_si256(
            (__m256i *)(pl + (MC_PLANE_H + py) * MC_PLANE_W),
            o1);
        _mm256_storeu_si256(
            (__m256i *)(pl + (2 * MC_PLANE_H + py) *
                                  MC_PLANE_W),
            o2);
    }
    for (px = 16; px < MC_PLANE_W; px++) {
        const uint8_t *q = rp + px * 3;
        const uint8_t *q1 = rp1 + px * 3;
        int t[3], ch;
        if (!fx && !fy) {
            t[0] = q[0]; t[1] = q[1]; t[2] = q[2];
        } else if (fx && !fy) {
            t[0] = (q[0] + q[3] + 1) / 2;
            t[1] = (q[1] + q[4] + 1) / 2;
            t[2] = (q[2] + q[5] + 1) / 2;
        } else if (!fx && fy) {
            t[0] = (q[0] + q1[0] + 1) / 2;
            t[1] = (q[1] + q1[1] + 1) / 2;
            t[2] = (q[2] + q1[2] + 1) / 2;
        } else {
            t[0] = (q[0] + q[3] + q1[0] + q1[3] + 2) / 4;
            t[1] = (q[1] + q[4] + q1[1] + q1[4] + 2) / 4;
            t[2] = (q[2] + q[5] + q1[2] + q1[5] + 2) / 4;
        }
        if (dom != DOM_RGB) {
            int vv[3];
            dom_forward(dom, t[0], t[1], t[2], vv);
            t[0] = vv[0]; t[1] = vv[1]; t[2] = vv[2];
        }
        for (ch = 0; ch < 3; ch++)
            pl[(ch * MC_PLANE_H + py) * MC_PLANE_W + px] =
                (int16_t)t[ch];
    }
}
#endif /* ZVX_HAVE_AVX2_RT */

static const int16_t *mc_row_plane(mc_row_cache *cache,
                                   const uint8_t *ref,
                                   uint32_t w, uint32_t h,
                                   uint32_t bx, uint32_t by,
                                   uint32_t col, int mx, int my,
                                   int dom)
{
    int16_t *pl = &cache->plane[col][0][0][0];
    int ix, iy, fx, fy, x0, y0, py, px, ch;

    if (cache->by != by) {
        memset(cache->valid, 0, sizeof(cache->valid));
        cache->by = by;
    }
    if (cache->valid[col])
        return pl;
    cache->valid[col] = 1;

    ix = mx >> 1;
    iy = my >> 1;
    fx = mx & 1;
    fy = my & 1;
    x0 = (int)bx * (int)BLOCK_SIZE - 2 + ix;
    y0 = (int)by * (int)BLOCK_SIZE - 2 + iy;
    /* Fast path: every half-pel tap of the whole plane is
     * in-frame, so the clamps in mc_pixel are dead. Taps span
     * x0..x0+18+fx and y0..y0+17+fy. */
    if (x0 >= 0 && x0 + MC_PLANE_W - 1 + fx < (int)w &&
        y0 >= 0 && y0 + MC_PLANE_H - 1 + fy < (int)h) {
#if ZVX_HAVE_AVX2_RT
        if (zvx_cpu_avx2()) {
            for (py = 0; py < MC_PLANE_H; py++) {
                const uint8_t *rp =
                    ref + ((size_t)(y0 + py) * w +
                           (uint32_t)x0) * 3;
                const uint8_t *rp1 =
                    fy ? rp + (size_t)w * 3 : rp;
                mc_plane_row_avx2(rp, rp1, fx, fy, dom, pl,
                                  py);
            }
            return pl;
        }
#endif
        for (py = 0; py < MC_PLANE_H; py++) {
            const uint8_t *rp =
                ref + ((size_t)(y0 + py) * w + (uint32_t)x0) * 3;
            const uint8_t *rp1 = fy ? rp + (size_t)w * 3 : rp;
            for (px = 0; px < MC_PLANE_W; px++) {
                int t[3];
                if (!fx && !fy) {
                    t[0] = rp[0];
                    t[1] = rp[1];
                    t[2] = rp[2];
                } else if (fx && !fy) {
                    t[0] = (rp[0] + rp[3] + 1) / 2;
                    t[1] = (rp[1] + rp[4] + 1) / 2;
                    t[2] = (rp[2] + rp[5] + 1) / 2;
                } else if (!fx && fy) {
                    t[0] = (rp[0] + rp1[0] + 1) / 2;
                    t[1] = (rp[1] + rp1[1] + 1) / 2;
                    t[2] = (rp[2] + rp1[2] + 1) / 2;
                } else {
                    t[0] = (rp[0] + rp[3] + rp1[0] + rp1[3] + 2) / 4;
                    t[1] = (rp[1] + rp[4] + rp1[1] + rp1[4] + 2) / 4;
                    t[2] = (rp[2] + rp[5] + rp1[2] + rp1[5] + 2) / 4;
                }
                if (dom != DOM_RGB) {
                    int v[3];
                    dom_forward(dom, t[0], t[1], t[2], v);
                    t[0] = v[0];
                    t[1] = v[1];
                    t[2] = v[2];
                }
                for (ch = 0; ch < 3; ch++)
                    pl[(ch * MC_PLANE_H + py) * MC_PLANE_W + px] =
                        (int16_t)t[ch];
                rp += 3;
                rp1 += 3;
            }
        }
        return pl;
    }
    for (py = -2; py < MC_PLANE_H - 2; py++) {
        for (px = -2; px < MC_PLANE_W - 2; px++) {
            int t[3];
            mc_pixel(ref, w, h,
                     (int)bx * (int)BLOCK_SIZE + px,
                     (int)by * (int)BLOCK_SIZE + py, mx, my, t);
            if (dom != DOM_RGB) {
                int v[3];
                dom_forward(dom, t[0], t[1], t[2], v);
                t[0] = v[0];
                t[1] = v[1];
                t[2] = v[2];
            }
            for (ch = 0; ch < 3; ch++)
                pl[(ch * MC_PLANE_H + py + 2) * MC_PLANE_W + px + 2] =
                    (int16_t)t[ch];
        }
    }
    return pl;
}

#if defined(__SSE2__)
/* Sum of |cp[i] - pred[i]| over one 48-byte block row (16 RGB
 * pixels), pred given as three 16-byte vectors. PSADBW sums
 * eight byte differences per 64-bit lane; the row total is
 * the same integer the scalar loop computes. */
static inline uint32_t sad48_vec(const uint8_t *cp, __m128i p0,
                                 __m128i p1, __m128i p2)
{
    __m128i s = _mm_sad_epu8(
        _mm_loadu_si128((const __m128i *)cp), p0);
    s = _mm_add_epi32(s, _mm_sad_epu8(
        _mm_loadu_si128((const __m128i *)(cp + 16)), p1));
    s = _mm_add_epi32(s, _mm_sad_epu8(
        _mm_loadu_si128((const __m128i *)(cp + 32)), p2));
    /* The two 16-bit lane sums sit in epi32 lanes 0 and 2
     * (v0.22): one shuffle+add+movd replaces two
     * extract_epi16. Same integer total. */
    s = _mm_add_epi32(s, _mm_shuffle_epi32(s, _MM_SHUFFLE(0, 0, 0, 2)));
    return (uint32_t)_mm_cvtsi128_si32(s);
}

static inline uint32_t sad48(const uint8_t *cp, const uint8_t *rp)
{
    return sad48_vec(
        cp, _mm_loadu_si128((const __m128i *)rp),
        _mm_loadu_si128((const __m128i *)(rp + 16)),
        _mm_loadu_si128((const __m128i *)(rp + 32)));
}

/* v0.35 encode speed: accumulate PSADBW lane sums over a
 * group of rows and reduce/check the abort limit once per
 * group instead of per row. The returned partial sum at an
 * abort is larger than the row-granular one but still
 * > limit, which is all any caller distinguishes (a
 * candidate wins only with an exact sum < best <= limit;
 * see block_sad's contract), and a sum that never exceeds
 * limit is exact. Lane sums stay far inside epi32 (at most
 * 4 rows x 3 chunks x 2040 per lane). */
static inline __m128i sad48_acc(const uint8_t *cp, __m128i p0,
                                __m128i p1, __m128i p2,
                                __m128i acc)
{
    acc = _mm_add_epi32(
        acc, _mm_sad_epu8(_mm_loadu_si128((const __m128i *)cp),
                          p0));
    acc = _mm_add_epi32(
        acc, _mm_sad_epu8(
                 _mm_loadu_si128((const __m128i *)(cp + 16)), p1));
    acc = _mm_add_epi32(
        acc, _mm_sad_epu8(
                 _mm_loadu_si128((const __m128i *)(cp + 32)), p2));
    return acc;
}
static inline uint32_t sad_acc_reduce(__m128i acc)
{
    acc = _mm_add_epi32(
        acc, _mm_shuffle_epi32(acc, _MM_SHUFFLE(0, 0, 0, 2)));
    return (uint32_t)_mm_cvtsi128_si32(acc);
}
#if ZVX_HAVE_AVX2_RT
/* AVX2 full-width block SAD (32+16 bytes per row, grouped
 * abort checks as above). Same sums, same winner. */
static __attribute__((target("avx2"))) uint32_t
block_sad_avx2(const uint8_t *cur, const uint8_t *ref, uint32_t w,
               uint32_t x0, uint32_t y0, uint32_t y1, int dx,
               int dy, uint32_t limit)
{
    const uint8_t *cp = cur + ((size_t)y0 * w + x0) * 3;
    const uint8_t *rp = ref + ((size_t)((int)y0 + dy) * w +
                               (uint32_t)((int)x0 + dx)) * 3;
    size_t stride = (size_t)w * 3;
    uint32_t y, sad = 0;
    __m256i acc256 = _mm256_setzero_si256();
    __m128i acc128 = _mm_setzero_si128();
    int group = 0;
    for (y = y0; y < y1; y++) {
        acc256 = _mm256_add_epi64(
            acc256,
            _mm256_sad_epu8(
                _mm256_loadu_si256((const __m256i *)cp),
                _mm256_loadu_si256((const __m256i *)rp)));
        acc128 = _mm_add_epi32(
            acc128,
            _mm_sad_epu8(
                _mm_loadu_si128((const __m128i *)(cp + 32)),
                _mm_loadu_si128((const __m128i *)(rp + 32))));
        cp += stride;
        rp += stride;
        if (++group == 4 || y + 1 == y1) {
            __m128i lo = _mm256_castsi256_si128(acc256);
            __m128i hi = _mm256_extracti128_si256(acc256, 1);
            __m128i sum = _mm_add_epi64(lo, hi);
            sad += (uint32_t)_mm_cvtsi128_si64(sum) +
                   (uint32_t)_mm_cvtsi128_si64(
                       _mm_shuffle_epi32(sum,
                                         _MM_SHUFFLE(1, 0, 3, 2))) +
                   sad_acc_reduce(acc128);
            if (sad > limit)
                return sad;
            acc256 = _mm256_setzero_si256();
            acc128 = _mm_setzero_si128();
            group = 0;
        }
    }
    return sad;
}
/* AVX2 half-pel block SAD, full-width in-frame: avg_epu8
 * for the single-axis cases, widened 16-bit sums with the
 * exact (a+b+c+d+2)/4 rounding for the diagonal. */
static __attribute__((target("avx2"))) uint32_t
block_sad_hp_avx2(const uint8_t *cur, const uint8_t *ref,
                  uint32_t w, uint32_t x0, uint32_t y0,
                  uint32_t y1, int ix, int iy, int fx, int fy,
                  uint32_t limit)
{
    size_t stride = (size_t)w * 3;
    uint32_t y, sad = 0;
    __m256i acc256 = _mm256_setzero_si256();
    __m128i acc128 = _mm_setzero_si128();
    int group = 0;
    for (y = y0; y < y1; y++) {
        const uint8_t *cp = cur + ((size_t)y * w + x0) * 3;
        const uint8_t *r0 = ref + ((size_t)((int)y + iy) * w +
                                   (uint32_t)((int)x0 + ix)) * 3;
        const uint8_t *r1 = r0 + stride;
        __m256i pv32;
        __m128i pv16;
        if (fx && fy) {
            __m256i a = _mm256_loadu_si256((const __m256i *)r0);
            __m256i b =
                _mm256_loadu_si256((const __m256i *)(r0 + 3));
            __m256i c = _mm256_loadu_si256((const __m256i *)r1);
            __m256i d =
                _mm256_loadu_si256((const __m256i *)(r1 + 3));
            __m256i two = _mm256_set1_epi16(2);
            __m256i lo = _mm256_add_epi16(
                _mm256_add_epi16(
                    _mm256_cvtepu8_epi16(
                        _mm256_castsi256_si128(a)),
                    _mm256_cvtepu8_epi16(
                        _mm256_castsi256_si128(b))),
                _mm256_add_epi16(
                    _mm256_cvtepu8_epi16(
                        _mm256_castsi256_si128(c)),
                    _mm256_cvtepu8_epi16(
                        _mm256_castsi256_si128(d))));
            __m256i hi = _mm256_add_epi16(
                _mm256_add_epi16(
                    _mm256_cvtepu8_epi16(
                        _mm256_extracti128_si256(a, 1)),
                    _mm256_cvtepu8_epi16(
                        _mm256_extracti128_si256(b, 1))),
                _mm256_add_epi16(
                    _mm256_cvtepu8_epi16(
                        _mm256_extracti128_si256(c, 1)),
                    _mm256_cvtepu8_epi16(
                        _mm256_extracti128_si256(d, 1))));
            pv32 = _mm256_permute4x64_epi64(
                _mm256_packus_epi16(
                    _mm256_srli_epi16(_mm256_add_epi16(lo, two),
                                      2),
                    _mm256_srli_epi16(_mm256_add_epi16(hi, two),
                                      2)),
                0xd8);
            {
                __m128i a16 =
                    _mm_loadu_si128((const __m128i *)(r0 + 32));
                __m128i b16 =
                    _mm_loadu_si128((const __m128i *)(r0 + 35));
                __m128i c16 =
                    _mm_loadu_si128((const __m128i *)(r1 + 32));
                __m128i d16 =
                    _mm_loadu_si128((const __m128i *)(r1 + 35));
                __m128i zero = _mm_setzero_si128();
                __m128i two16 = _mm_set1_epi16(2);
                __m128i lo16 = _mm_add_epi16(
                    _mm_add_epi16(_mm_unpacklo_epi8(a16, zero),
                                  _mm_unpacklo_epi8(b16, zero)),
                    _mm_add_epi16(_mm_unpacklo_epi8(c16, zero),
                                  _mm_unpacklo_epi8(d16, zero)));
                __m128i hi16 = _mm_add_epi16(
                    _mm_add_epi16(_mm_unpackhi_epi8(a16, zero),
                                  _mm_unpackhi_epi8(b16, zero)),
                    _mm_add_epi16(_mm_unpackhi_epi8(c16, zero),
                                  _mm_unpackhi_epi8(d16, zero)));
                pv16 = _mm_packus_epi16(
                    _mm_srli_epi16(_mm_add_epi16(lo16, two16), 2),
                    _mm_srli_epi16(_mm_add_epi16(hi16, two16), 2));
            }
        } else {
            const uint8_t *ro = fx ? r0 + 3 : r1;
            pv32 = _mm256_avg_epu8(
                _mm256_loadu_si256((const __m256i *)r0),
                _mm256_loadu_si256((const __m256i *)ro));
            pv16 = _mm_avg_epu8(
                _mm_loadu_si128((const __m128i *)(r0 + 32)),
                _mm_loadu_si128((const __m128i *)(ro + 32)));
        }
        acc256 = _mm256_add_epi64(
            acc256,
            _mm256_sad_epu8(
                _mm256_loadu_si256((const __m256i *)cp), pv32));
        acc128 = _mm_add_epi32(
            acc128,
            _mm_sad_epu8(
                _mm_loadu_si128((const __m128i *)(cp + 32)),
                pv16));
        if (++group == 4 || y + 1 == y1) {
            __m128i lo = _mm256_castsi256_si128(acc256);
            __m128i hi = _mm256_extracti128_si256(acc256, 1);
            __m128i sum = _mm_add_epi64(lo, hi);
            sad += (uint32_t)_mm_cvtsi128_si64(sum) +
                   (uint32_t)_mm_cvtsi128_si64(
                       _mm_shuffle_epi32(sum,
                                         _MM_SHUFFLE(1, 0, 3, 2))) +
                   sad_acc_reduce(acc128);
            if (sad > limit)
                return sad;
            acc256 = _mm256_setzero_si256();
            acc128 = _mm_setzero_si128();
            group = 0;
        }
    }
    return sad;
}
#endif /* ZVX_HAVE_AVX2_RT */

#endif


/* SAD of one block between the current frame and the reference
 * shifted by integer (dx, dy). The reference is clamped at the
 * frame edges, as before.
 * limit: stop early and return the partial sum once it exceeds
 * limit. Callers only ever compare the result against a best
 * that is <= limit, so a partial sum > limit can never win and
 * the early return cannot change the outcome; when the sum stays
 * at or below limit the exact SAD is returned. The abort is
 * strict (>) on purpose: a partial sum merely equal to limit
 * proves nothing — the true sum may still exceed it — and the
 * mode decision puts this result on the right side of a strict
 * comparison (sad_inter < sad_intra), where returning limit
 * instead of a larger true sum would flip inter blocks to
 * intra. (v0.9 bug, caught by the byte-identical check: with >=
 * and a zero inter SAD every background block went intra.) */
/* always_inline (v0.23): 4.04M calls on footage encode, one
 * caller (motion_search); inlining removes call/argument
 * setup per candidate. Same arithmetic and abort points. */
static ZVX_ALWAYS_INLINE uint32_t block_sad(const uint8_t *cur, const uint8_t *ref,
                          uint32_t w, uint32_t h,
                          uint32_t x0, uint32_t x1,
                          uint32_t y0, uint32_t y1, int dx, int dy,
                          uint32_t limit, int use_avx2)
{
    uint32_t x, y, sad = 0;
    (void)use_avx2;

    /* Fast path: the whole reference window is in-frame, so the
     * per-sample clamps are dead. Both paths load each pixel's
     * RGB triple once (the old code called ref_sample once per
     * channel, redoing the index and the four bounds checks). */
    if ((int)x0 + dx >= 0 && (int)x1 + dx <= (int)w &&
        (int)y0 + dy >= 0 && (int)y1 + dy <= (int)h) {
#if defined(__SSE2__)
        if (x1 - x0 == BLOCK_SIZE) {
            /* Full-width block: PSADBW row sums accumulated
             * over 4-row groups (v0.35; abort partials stay
             * > limit, exact sums unchanged). */
            const uint8_t *cp = cur + ((size_t)y0 * w + x0) * 3;
            const uint8_t *rp =
                ref + ((size_t)((int)y0 + dy) * w +
                       (uint32_t)((int)x0 + dx)) * 3;
            __m128i acc = _mm_setzero_si128();
            int group = 0;
#if ZVX_HAVE_AVX2_RT
            if (use_avx2)
                return block_sad_avx2(cur, ref, w, x0, y0, y1,
                                      dx, dy, limit);
#endif
            for (y = y0; y < y1; y++) {
                acc = sad48_acc(
                    cp,
                    _mm_loadu_si128((const __m128i *)rp),
                    _mm_loadu_si128((const __m128i *)(rp + 16)),
                    _mm_loadu_si128((const __m128i *)(rp + 32)),
                    acc);
                cp += (size_t)w * 3;
                rp += (size_t)w * 3;
                if (++group == 4 || y + 1 == y1) {
                    sad += sad_acc_reduce(acc);
                    if (sad > limit)
                        return sad;
                    acc = _mm_setzero_si128();
                    group = 0;
                }
            }
            return sad;
        }
#endif
        for (y = y0; y < y1; y++) {
            const uint8_t *cp = cur + ((size_t)y * w + x0) * 3;
            const uint8_t *rp =
                ref + ((size_t)((int)y + dy) * w +
                       (uint32_t)((int)x0 + dx)) * 3;
            for (x = x0; x < x1; x++) {
                sad += (uint32_t)(abs(cp[0] - rp[0]) +
                                  abs(cp[1] - rp[1]) +
                                  abs(cp[2] - rp[2]));
                cp += 3;
                rp += 3;
            }
            /* Row-granular abort (v0.14): a partial sum already
             * over limit stays over limit, so checking once per
             * row preserves every caller decision and lets the
             * inner loop vectorise. */
            if (sad > limit)
                return sad;
        }
        return sad;
    }
    for (y = y0; y < y1; y++) {
        const uint8_t *cp = cur + ((size_t)y * w + x0) * 3;
        for (x = x0; x < x1; x++) {
            int t[3];
            ref_pixel(ref, w, h, (int)x + dx, (int)y + dy, t);
            sad += (uint32_t)(abs(cp[0] - t[0]) + abs(cp[1] - t[1]) +
                              abs(cp[2] - t[2]));
            cp += 3;
            if (sad > limit)
                return sad;
        }
    }
    return sad;
}

/* SAD with a half-pel motion vector (mx, my in half-pel units).
 * Same early-abort contract as block_sad. */
static ZVX_ALWAYS_INLINE uint32_t block_sad_hp(const uint8_t *cur, const uint8_t *ref,
                             uint32_t w, uint32_t h,
                             uint32_t x0, uint32_t x1,
                             uint32_t y0, uint32_t y1, int mx, int my,
                             uint32_t limit, int use_avx2)
{
    uint32_t x, y, sad = 0;
    (void)use_avx2;
    int ix = mx >> 1, iy = my >> 1;
    int fx = mx & 1, fy = my & 1;

    /* Fast path: all four half-pel taps are in-frame for the whole
     * block, so the clamps in mc_pixel are dead. Taps span
     * x0+ix .. x1+ix and y0+iy .. y1+iy. */
    if ((int)x0 + ix >= 0 && (int)x1 + ix < (int)w &&
        (int)y0 + iy >= 0 && (int)y1 + iy < (int)h) {
#if defined(__SSE2__)
        if (x1 - x0 == BLOCK_SIZE) {
            /* Half-pel row prediction with SSE2: _mm_avg_epu8
             * is exactly (a + b + 1) / 2 per byte; the diagonal
             * case widens to 16 bits so (a+b+c+d+2)/4 keeps
             * its exact rounding (avg of avgs would not).
             * PSADBW sums accumulate over 4-row groups
             * (v0.35, same abort contract as block_sad). */
            __m128i acc = _mm_setzero_si128();
            int group = 0;
#if ZVX_HAVE_AVX2_RT
            if (use_avx2)
                return block_sad_hp_avx2(cur, ref, w, x0, y0, y1,
                                         ix, iy, fx, fy, limit);
#endif
            for (y = y0; y < y1; y++) {
                const uint8_t *cp = cur + ((size_t)y * w + x0) * 3;
                const uint8_t *r0 =
                    ref + ((size_t)((int)y + iy) * w +
                           (uint32_t)((int)x0 + ix)) * 3;
                const uint8_t *r1 = r0 + (size_t)w * 3;
                __m128i pv[3];
                int j;
                for (j = 0; j < 3; j++) {
                    __m128i a = _mm_loadu_si128(
                        (const __m128i *)(r0 + 16 * j));
                    if (!fx && !fy) {
                        pv[j] = a;
                    } else if (fx && !fy) {
                        pv[j] = _mm_avg_epu8(a, _mm_loadu_si128(
                            (const __m128i *)(r0 + 16 * j + 3)));
                    } else if (!fx && fy) {
                        pv[j] = _mm_avg_epu8(a, _mm_loadu_si128(
                            (const __m128i *)(r1 + 16 * j)));
                    } else {
                        __m128i b = _mm_loadu_si128(
                            (const __m128i *)(r0 + 16 * j + 3));
                        __m128i c = _mm_loadu_si128(
                            (const __m128i *)(r1 + 16 * j));
                        __m128i d = _mm_loadu_si128(
                            (const __m128i *)(r1 + 16 * j + 3));
                        __m128i zero = _mm_setzero_si128();
                        __m128i two = _mm_set1_epi16(2);
                        __m128i lo = _mm_add_epi16(
                            _mm_add_epi16(
                                _mm_unpacklo_epi8(a, zero),
                                _mm_unpacklo_epi8(b, zero)),
                            _mm_add_epi16(
                                _mm_unpacklo_epi8(c, zero),
                                _mm_unpacklo_epi8(d, zero)));
                        __m128i hi = _mm_add_epi16(
                            _mm_add_epi16(
                                _mm_unpackhi_epi8(a, zero),
                                _mm_unpackhi_epi8(b, zero)),
                            _mm_add_epi16(
                                _mm_unpackhi_epi8(c, zero),
                                _mm_unpackhi_epi8(d, zero)));
                        pv[j] = _mm_packus_epi16(
                            _mm_srli_epi16(_mm_add_epi16(lo, two),
                                           2),
                            _mm_srli_epi16(_mm_add_epi16(hi, two),
                                           2));
                    }
                }
                acc = sad48_acc(cp, pv[0], pv[1], pv[2], acc);
                if (++group == 4 || y + 1 == y1) {
                    sad += sad_acc_reduce(acc);
                    if (sad > limit)
                        return sad;
                    acc = _mm_setzero_si128();
                    group = 0;
                }
            }
            return sad;
        }
#endif
        for (y = y0; y < y1; y++) {
            const uint8_t *cp = cur + ((size_t)y * w + x0) * 3;
            const uint8_t *r0 =
                ref + ((size_t)((int)y + iy) * w +
                       (uint32_t)((int)x0 + ix)) * 3;
            const uint8_t *r1 = r0 + (size_t)w * 3;
            for (x = x0; x < x1; x++) {
                int d0, d1, d2;
                if (!fx && !fy) {
                    d0 = cp[0] - r0[0];
                    d1 = cp[1] - r0[1];
                    d2 = cp[2] - r0[2];
                } else if (fx && !fy) {
                    d0 = cp[0] - (r0[0] + r0[3] + 1) / 2;
                    d1 = cp[1] - (r0[1] + r0[4] + 1) / 2;
                    d2 = cp[2] - (r0[2] + r0[5] + 1) / 2;
                } else if (!fx && fy) {
                    d0 = cp[0] - (r0[0] + r1[0] + 1) / 2;
                    d1 = cp[1] - (r0[1] + r1[1] + 1) / 2;
                    d2 = cp[2] - (r0[2] + r1[2] + 1) / 2;
                } else {
                    d0 = cp[0] - (r0[0] + r0[3] + r1[0] + r1[3] + 2) / 4;
                    d1 = cp[1] - (r0[1] + r0[4] + r1[1] + r1[4] + 2) / 4;
                    d2 = cp[2] - (r0[2] + r0[5] + r1[2] + r1[5] + 2) / 4;
                }
                sad += (uint32_t)(abs(d0) + abs(d1) + abs(d2));
                cp += 3;
                r0 += 3;
                r1 += 3;
            }
            if (sad > limit)
                return sad;
        }
        return sad;
    }
    for (y = y0; y < y1; y++) {
        const uint8_t *cp = cur + ((size_t)y * w + x0) * 3;
        for (x = x0; x < x1; x++) {
            int t[3];
            mc_pixel(ref, w, h, (int)x, (int)y, mx, my, t);
            sad += (uint32_t)(abs(cp[0] - t[0]) + abs(cp[1] - t[1]) +
                              abs(cp[2] - t[2]));
            cp += 3;
            if (sad > limit)
                return sad;
        }
    }
    return sad;
}

/* SAD of MED intra prediction for one block, with neighbours
 * limited to the tile (tx0, ty0, tw, th). Same early-abort
 * contract as block_sad. Neighbour triples are loaded once per
 * pixel instead of once per channel. */
static uint32_t block_sad_intra(const uint8_t *cur, uint32_t w,
                                uint32_t h, uint32_t bx, uint32_t by,
                                uint32_t tx0, uint32_t ty0,
                                uint32_t tw, uint32_t th,
                                uint32_t limit)
{
    uint32_t x0 = bx * BLOCK_SIZE, y0 = by * BLOCK_SIZE;
    uint32_t x1 = x0 + BLOCK_SIZE < w ? x0 + BLOCK_SIZE : w;
    uint32_t y1 = y0 + BLOCK_SIZE < h ? y0 + BLOCK_SIZE : h;
    uint32_t x, y, sad = 0;
    int ch;

    for (y = y0; y < y1; y++) {
        const uint8_t *cp = cur + ((size_t)y * w + x0) * 3;
        for (x = x0; x < x1; x++) {
            int nb[7][3];
            intra_neighbors3(cur, w, x, y, x - tx0, y - ty0,
                             tw, th, nb, 0);
            for (ch = 0; ch < 3; ch++) {
                int pred = med_predict(nb[0][ch], nb[1][ch],
                                       nb[2][ch]);
                sad += (uint32_t)abs(cp[ch] - pred);
            }
            cp += 3;
            if (sad > limit)
                return sad;
        }
    }
    return sad;
}


/* ------------------------------------------------------------------ */
/* Entropy-approx block costs for the mode decision (v0.15).          */
/*                                                                    */
/* Cost of a residual r is 256*log2(1+8|r|) (1/256-bit units):       */
/* zero is free, |r|=1 costs ~3.2 bits, and the tail is logarithmic.  */
/* The steep near-zero shape is the point -- coded size is dominated  */
/* by P(0) and the prev-zero context, which SAD cannot see. The       */
/* shape constant (8) was swept in prototyping (K = 1/8 in            */
/* log2(1+|r|/K)); K=0.125 and K=0.0625 were within 0.003% on         */
/* footage, flatter shapes (K>=0.5, sqrt) were worse.                 */
/* ------------------------------------------------------------------ */

static uint16_t ent_cost[511] = {
    0, 812, 1046, 1189, 1291, 1372, 1437, 1493, 1542, 1585, 1623, 1658,
    1690, 1719, 1746, 1771, 1795, 1817, 1838, 1858, 1877, 1895, 1912, 1928,
    1944, 1959, 1973, 1987, 2000, 2013, 2026, 2038, 2049, 2061, 2072, 2082,
    2093, 2103, 2113, 2122, 2132, 2141, 2150, 2158, 2167, 2175, 2183, 2191,
    2199, 2206, 2214, 2221, 2228, 2235, 2242, 2249, 2256, 2262, 2268, 2275,
    2281, 2287, 2293, 2299, 2305, 2310, 2316, 2322, 2327, 2332, 2338, 2343,
    2348, 2353, 2358, 2363, 2368, 2373, 2378, 2382, 2387, 2392, 2396, 2401,
    2405, 2409, 2414, 2418, 2422, 2426, 2430, 2435, 2439, 2443, 2446, 2450,
    2454, 2458, 2462, 2466, 2469, 2473, 2477, 2480, 2484, 2487, 2491, 2494,
    2498, 2501, 2504, 2508, 2511, 2514, 2518, 2521, 2524, 2527, 2530, 2533,
    2537, 2540, 2543, 2546, 2549, 2552, 2555, 2557, 2560, 2563, 2566, 2569,
    2572, 2574, 2577, 2580, 2583, 2585, 2588, 2591, 2593, 2596, 2599, 2601,
    2604, 2606, 2609, 2611, 2614, 2616, 2619, 2621, 2624, 2626, 2629, 2631,
    2633, 2636, 2638, 2640, 2643, 2645, 2647, 2650, 2652, 2654, 2656, 2659,
    2661, 2663, 2665, 2667, 2669, 2672, 2674, 2676, 2678, 2680, 2682, 2684,
    2686, 2688, 2690, 2692, 2694, 2696, 2698, 2700, 2702, 2704, 2706, 2708,
    2710, 2712, 2714, 2716, 2718, 2719, 2721, 2723, 2725, 2727, 2729, 2731,
    2732, 2734, 2736, 2738, 2740, 2741, 2743, 2745, 2747, 2748, 2750, 2752,
    2753, 2755, 2757, 2759, 2760, 2762, 2764, 2765, 2767, 2769, 2770, 2772,
    2773, 2775, 2777, 2778, 2780, 2781, 2783, 2785, 2786, 2788, 2789, 2791,
    2792, 2794, 2795, 2797, 2798, 2800, 2801, 2803, 2804, 2806, 2807, 2809,
    2810, 2812, 2813, 2815, 2816, 2818, 2819, 2820, 2822, 2823, 2825, 2826,
    2828, 2829, 2830, 2832, 2833, 2834, 2836, 2837, 2839, 2840, 2841, 2843,
    2844, 2845, 2847, 2848, 2849, 2851, 2852, 2853, 2854, 2856, 2857, 2858,
    2860, 2861, 2862, 2863, 2865, 2866, 2867, 2869, 2870, 2871, 2872, 2873,
    2875, 2876, 2877, 2878, 2880, 2881, 2882, 2883, 2884, 2886, 2887, 2888,
    2889, 2890, 2892, 2893, 2894, 2895, 2896, 2897, 2899, 2900, 2901, 2902,
    2903, 2904, 2905, 2907, 2908, 2909, 2910, 2911, 2912, 2913, 2914, 2915,
    2917, 2918, 2919, 2920, 2921, 2922, 2923, 2924, 2925, 2926, 2927, 2928,
    2930, 2931, 2932, 2933, 2934, 2935, 2936, 2937, 2938, 2939, 2940, 2941,
    2942, 2943, 2944, 2945, 2946, 2947, 2948, 2949, 2950, 2951, 2952, 2953,
    2954, 2955, 2956, 2957, 2958, 2959, 2960, 2961, 2962, 2963, 2964, 2965,
    2966, 2967, 2968, 2969, 2970, 2971, 2972, 2973, 2973, 2974, 2975, 2976,
    2977, 2978, 2979, 2980, 2981, 2982, 2983, 2984, 2985, 2986, 2986, 2987,
    2988, 2989, 2990, 2991, 2992, 2993, 2994, 2995, 2995, 2996, 2997, 2998,
    2999, 3000, 3001, 3002, 3002, 3003, 3004, 3005, 3006, 3007, 3008, 3009,
    3009, 3010, 3011, 3012, 3013, 3014, 3014, 3015, 3016, 3017, 3018, 3019,
    3019, 3020, 3021, 3022, 3023, 3024, 3024, 3025, 3026, 3027, 3028, 3029,
    3029, 3030, 3031, 3032, 3033, 3033, 3034, 3035, 3036, 3037, 3037, 3038,
    3039, 3040, 3040, 3041, 3042, 3043, 3044, 3044, 3045, 3046, 3047, 3047,
    3048, 3049, 3050, 3051, 3051, 3052, 3053, 3054, 3054, 3055, 3056, 3057,
    3057, 3058, 3059, 3060, 3060, 3061, 3062, 3063, 3063, 3064, 3065, 3066,
    3066, 3067, 3068, 3068, 3069, 3070, 3071,
};
/* Blocks whose intra cost is at most this (16 bits) skip motion
 * search and code intra: inter could save at most the intra
 * cost, and it would pay MV bits to do it. On clean content
 * (gradient backgrounds) this skips most searches. */
#define ENT_SKIP_COST 4096u
/* Inter pays mode/MV bits intra does not; charge it ~2 bits. */
#define ENT_INTER_LAMBDA 20480u /* v22 (v042-size-b) */


/* SSE2 entropy costing (v0.26, from hidden_files/v026-speed:
 * footage encode -2.5%, pan -10%, ball -9% at 1 thread,
 * byte-identical output). MED is elementwise, so a full-width
 * interior block row vectorises directly: |residual| is
 * staged to a stack row and the ent_cost lookups stay scalar
 * (no SSE2 gather), with three accumulators. Row sums and
 * the per-row abort points are exact, so every mode decision
 * is unchanged. The costing still uses MED residuals (the
 * mode decision is an approximation; the coded predictor's
 * AVG gradient branch is not modelled here, as measured).
 * Guarded: non-SSE2 builds take the scalar loops below. */
#if defined(__SSE2__)
#define ZVX_SSE_COST 1
#if ZVX_HAVE_AVX2_RT
/* AVX2 staging for the entropy costing below (v0.31
 * speed): same ad[] row, same scalar ent_cost lookups in
 * the same order, same abort points -- only the MED /
 * |residual| staging widens to 256 bits. */
static uint32_t avx2_cost_intra_u8(const uint8_t *frame,
                                   uint32_t w, uint32_t x0,
                                   uint32_t y0, uint32_t y1,
                                   uint32_t limit);
static uint32_t avx2_cost_intra_i16(const int16_t *frame,
                                    uint32_t w, uint32_t x0,
                                    uint32_t y0, uint32_t y1,
                                    uint32_t limit);
#endif
static uint32_t sse_cost_intra_u8(const uint8_t *frame, uint32_t w,
                                  uint32_t x0, uint32_t y0,
                                  uint32_t y1, uint32_t limit)
{
#if ZVX_HAVE_AVX2_RT
    if (zvx_cpu_avx2())
        return avx2_cost_intra_u8(frame, w, x0, y0, y1, limit);
#endif
    uint32_t y, cost = 0;
    for (y = y0; y < y1; y++) {
        const uint8_t *cp = frame + ((size_t)y * w + x0) * 3;
        const uint8_t *wp = cp - 3;
        const uint8_t *np = cp - (size_t)w * 3;
        const uint8_t *nwp = np - 3;
        uint16_t ad[48];
        uint32_t c0 = 0, c1 = 0, c2 = 0;
        int j;
        for (j = 0; j < 3; j++) {
            __m128i zero = _mm_setzero_si128();
            __m128i a8 = _mm_loadu_si128(
                (const __m128i *)(wp + 16 * j));
            __m128i b8 = _mm_loadu_si128(
                (const __m128i *)(np + 16 * j));
            __m128i c8 = _mm_loadu_si128(
                (const __m128i *)(nwp + 16 * j));
            __m128i u8 = _mm_loadu_si128(
                (const __m128i *)(cp + 16 * j));
            int half;
            for (half = 0; half < 2; half++) {
                __m128i a = half ? _mm_unpackhi_epi8(a8, zero)
                                 : _mm_unpacklo_epi8(a8, zero);
                __m128i b = half ? _mm_unpackhi_epi8(b8, zero)
                                 : _mm_unpacklo_epi8(b8, zero);
                __m128i c = half ? _mm_unpackhi_epi8(c8, zero)
                                 : _mm_unpacklo_epi8(c8, zero);
                __m128i cur = half ? _mm_unpackhi_epi8(u8, zero)
                                   : _mm_unpacklo_epi8(u8, zero);
                __m128i mn = _mm_min_epi16(a, b);
                __m128i mx = _mm_max_epi16(a, b);
                __m128i t = _mm_sub_epi16(_mm_add_epi16(a, b), c);
                __m128i pred = _mm_min_epi16(_mm_max_epi16(t, mn),
                                             mx);
                __m128i d = _mm_sub_epi16(cur, pred);
                __m128i ad16 = _mm_max_epi16(
                    d, _mm_sub_epi16(zero, d));
                _mm_storeu_si128(
                    (__m128i *)(ad + 16 * j + 8 * half), ad16);
            }
        }
        for (j = 0; j < 48; j += 3) {
            c0 += ent_cost[ad[j]];
            c1 += ent_cost[ad[j + 1]];
            c2 += ent_cost[ad[j + 2]];
        }
        cost += c0 + c1 + c2;
        if (cost >= limit)
            return cost;
    }
    return cost;
}
static uint32_t sse_cost_intra_i16(const int16_t *frame, uint32_t w,
                                   uint32_t x0, uint32_t y0,
                                   uint32_t y1, uint32_t limit)
{
#if ZVX_HAVE_AVX2_RT
    if (zvx_cpu_avx2())
        return avx2_cost_intra_i16(frame, w, x0, y0, y1, limit);
#endif
    uint32_t y, cost = 0;
    for (y = y0; y < y1; y++) {
        const int16_t *cp = frame + ((size_t)y * w + x0) * 3;
        const int16_t *wp = cp - 3;
        const int16_t *np = cp - (size_t)w * 3;
        const int16_t *nwp = np - 3;
        uint16_t ad[48];
        uint32_t c0 = 0, c1 = 0, c2 = 0;
        int j;
        for (j = 0; j < 6; j++) {
            __m128i a = _mm_loadu_si128(
                (const __m128i *)(wp + 8 * j));
            __m128i b = _mm_loadu_si128(
                (const __m128i *)(np + 8 * j));
            __m128i c = _mm_loadu_si128(
                (const __m128i *)(nwp + 8 * j));
            __m128i cur = _mm_loadu_si128(
                (const __m128i *)(cp + 8 * j));
            __m128i mn = _mm_min_epi16(a, b);
            __m128i mx = _mm_max_epi16(a, b);
            __m128i t = _mm_sub_epi16(_mm_add_epi16(a, b), c);
            __m128i pred = _mm_min_epi16(_mm_max_epi16(t, mn), mx);
            __m128i d = _mm_sub_epi16(cur, pred);
            __m128i ad16 = _mm_max_epi16(
                d, _mm_sub_epi16(_mm_setzero_si128(), d));
            _mm_storeu_si128((__m128i *)(ad + 8 * j), ad16);
        }
        for (j = 0; j < 48; j += 3) {
            c0 += ent_cost[ad[j]];
            c1 += ent_cost[ad[j + 1]];
            c2 += ent_cost[ad[j + 2]];
        }
        cost += c0 + c1 + c2;
        if (cost >= limit)
            return cost;
    }
    return cost;
}
static uint32_t sse_cost_inter_row(const uint8_t *cp,
                                   const uint8_t *prow)
{
    uint16_t ad[48];
    uint32_t c0 = 0, c1 = 0, c2 = 0;
    int j;
    for (j = 0; j < 3; j++) {
        __m128i zero = _mm_setzero_si128();
        __m128i a8 = _mm_loadu_si128(
            (const __m128i *)(cp + 16 * j));
        __m128i b8 = _mm_loadu_si128(
            (const __m128i *)(prow + 16 * j));
        int half;
        for (half = 0; half < 2; half++) {
            __m128i a = half ? _mm_unpackhi_epi8(a8, zero)
                             : _mm_unpacklo_epi8(a8, zero);
            __m128i b = half ? _mm_unpackhi_epi8(b8, zero)
                             : _mm_unpacklo_epi8(b8, zero);
            __m128i d = _mm_sub_epi16(a, b);
            __m128i ad16 = _mm_max_epi16(
                d, _mm_sub_epi16(zero, d));
            _mm_storeu_si128(
                (__m128i *)(ad + 16 * j + 8 * half), ad16);
        }
    }
    for (j = 0; j < 48; j += 3) {
        c0 += ent_cost[ad[j]];
        c1 += ent_cost[ad[j + 1]];
        c2 += ent_cost[ad[j + 2]];
    }
    return c0 + c1 + c2;
}
#if ZVX_HAVE_AVX2_RT
static __attribute__((target("avx2"))) uint32_t
avx2_cost_intra_i16(const int16_t *frame, uint32_t w, uint32_t x0,
                    uint32_t y0, uint32_t y1, uint32_t limit)
{
    uint32_t y, cost = 0;
    for (y = y0; y < y1; y++) {
        const int16_t *cp = frame + ((size_t)y * w + x0) * 3;
        const int16_t *wp = cp - 3;
        const int16_t *np = cp - (size_t)w * 3;
        const int16_t *nwp = np - 3;
        uint16_t ad[48];
        uint32_t c0 = 0, c1 = 0, c2 = 0;
        int j;
        for (j = 0; j < 3; j++) {
            __m256i a = _mm256_loadu_si256(
                (const __m256i *)(wp + 16 * j));
            __m256i b = _mm256_loadu_si256(
                (const __m256i *)(np + 16 * j));
            __m256i c = _mm256_loadu_si256(
                (const __m256i *)(nwp + 16 * j));
            __m256i cur = _mm256_loadu_si256(
                (const __m256i *)(cp + 16 * j));
            __m256i mn = _mm256_min_epi16(a, b);
            __m256i mx = _mm256_max_epi16(a, b);
            __m256i t =
                _mm256_sub_epi16(_mm256_add_epi16(a, b), c);
            __m256i pred =
                _mm256_min_epi16(_mm256_max_epi16(t, mn), mx);
            __m256i d = _mm256_sub_epi16(cur, pred);
            __m256i ad16 = _mm256_max_epi16(
                d, _mm256_sub_epi16(_mm256_setzero_si256(), d));
            _mm256_storeu_si256((__m256i *)(ad + 16 * j), ad16);
        }
        for (j = 0; j < 48; j += 3) {
            c0 += ent_cost[ad[j]];
            c1 += ent_cost[ad[j + 1]];
            c2 += ent_cost[ad[j + 2]];
        }
        cost += c0 + c1 + c2;
        if (cost >= limit)
            return cost;
    }
    return cost;
}
static __attribute__((target("avx2"))) uint32_t
avx2_cost_intra_u8(const uint8_t *frame, uint32_t w, uint32_t x0,
                   uint32_t y0, uint32_t y1, uint32_t limit)
{
    uint32_t y, cost = 0;
    for (y = y0; y < y1; y++) {
        const uint8_t *cp = frame + ((size_t)y * w + x0) * 3;
        const uint8_t *wp = cp - 3;
        const uint8_t *np = cp - (size_t)w * 3;
        const uint8_t *nwp = np - 3;
        uint16_t ad[48];
        uint32_t c0 = 0, c1 = 0, c2 = 0;
        int j;
        for (j = 0; j < 3; j++) {
            __m128i a8 = _mm_loadu_si128(
                (const __m128i *)(wp + 16 * j));
            __m128i b8 = _mm_loadu_si128(
                (const __m128i *)(np + 16 * j));
            __m128i c8 = _mm_loadu_si128(
                (const __m128i *)(nwp + 16 * j));
            __m128i u8 = _mm_loadu_si128(
                (const __m128i *)(cp + 16 * j));
            __m256i a = _mm256_cvtepu8_epi16(a8);
            __m256i b = _mm256_cvtepu8_epi16(b8);
            __m256i c = _mm256_cvtepu8_epi16(c8);
            __m256i cur = _mm256_cvtepu8_epi16(u8);
            __m256i mn = _mm256_min_epi16(a, b);
            __m256i mx = _mm256_max_epi16(a, b);
            __m256i t =
                _mm256_sub_epi16(_mm256_add_epi16(a, b), c);
            __m256i pred =
                _mm256_min_epi16(_mm256_max_epi16(t, mn), mx);
            __m256i d = _mm256_sub_epi16(cur, pred);
            __m256i ad16 = _mm256_max_epi16(
                d, _mm256_sub_epi16(_mm256_setzero_si256(), d));
            _mm256_storeu_si256((__m256i *)(ad + 16 * j), ad16);
        }
        for (j = 0; j < 48; j += 3) {
            c0 += ent_cost[ad[j]];
            c1 += ent_cost[ad[j + 1]];
            c2 += ent_cost[ad[j + 2]];
        }
        cost += c0 + c1 + c2;
        if (cost >= limit)
            return cost;
    }
    return cost;
}
#endif /* ZVX_HAVE_AVX2_RT */
#else
#define ZVX_SSE_COST 0
static uint32_t sse_cost_intra_u8(const uint8_t *frame, uint32_t w,
                                  uint32_t x0, uint32_t y0,
                                  uint32_t y1, uint32_t limit)
{
    (void)frame; (void)w; (void)x0; (void)y0; (void)y1;
    (void)limit;
    return 0;
}
static uint32_t sse_cost_intra_i16(const int16_t *frame, uint32_t w,
                                   uint32_t x0, uint32_t y0,
                                   uint32_t y1, uint32_t limit)
{
    (void)frame; (void)w; (void)x0; (void)y0; (void)y1;
    (void)limit;
    return 0;
}
static uint32_t sse_cost_inter_row(const uint8_t *cp,
                                   const uint8_t *prow)
{
    (void)cp; (void)prow;
    return 0;
}
#endif

/* Intra cost of one block in one domain: MED residuals,
 * summed ent_cost. Aborts per row and returns a partial sum
 * >= limit as soon as it reaches limit (terms are
 * non-negative, so the exact cost is then >= limit too).
 * Neighbours stop at tile edges exactly as in tile_residuals
 * (missing neighbour = 0). */
#define BLOCK_COST_INTRA_DOMAIN(TYPE, NAME)                        \
    static uint32_t NAME(const TYPE *frame, uint32_t w,            \
                         uint32_t x0, uint32_t x1, uint32_t y0,    \
                         uint32_t y1, uint32_t tx0, uint32_t ty0,  \
                         uint32_t limit)                           \
    {                                                              \
        uint32_t x, y, cost = 0;                                   \
        int ch;                                                    \
        if (x0 > tx0 && y0 > ty0) {                                \
            if (ZVX_SSE_COST && x1 - x0 == BLOCK_SIZE)             \
                return sizeof(TYPE) == 1                           \
                           ? sse_cost_intra_u8(                    \
                                 (const uint8_t *)frame, w, x0,    \
                                 y0, y1, limit)                    \
                           : sse_cost_intra_i16(                   \
                                 (const int16_t *)frame, w, x0,    \
                                 y0, y1, limit);                   \
            /* Interior block: W/N/NW exist for every pixel     \
             * (blocks never cross tile edges). */              \
            for (y = y0; y < y1; y++) {                            \
                const TYPE *cp = frame + ((size_t)y * w + x0) * 3; \
                const TYPE *wp = cp - 3;                           \
                const TYPE *np = cp - (size_t)w * 3;               \
                const TYPE *nwp = np - 3;                          \
                for (x = x0; x < x1; x++) {                        \
                    for (ch = 0; ch < 3; ch++)                     \
                        cost += ent_cost[abs(                      \
                            cp[ch] -                               \
                            med_predict(wp[ch], np[ch],            \
                                        nwp[ch]))];                \
                    cp += 3;                                       \
                    wp += 3;                                       \
                    np += 3;                                       \
                    nwp += 3;                                      \
                }                                                  \
                if (cost >= limit)                                 \
                    return cost;                                   \
            }                                                      \
            return cost;                                           \
        }                                                          \
        for (y = y0; y < y1; y++) {                                \
            uint32_t ly = y - ty0;                                 \
            for (x = x0; x < x1; x++) {                            \
                uint32_t lx = x - tx0;                             \
                const TYPE *cp = frame + ((size_t)y * w + x) * 3;  \
                const TYPE *wp = lx > 0 ? cp - 3 : NULL;           \
                const TYPE *np =                                   \
                    ly > 0 ? cp - (size_t)w * 3 : NULL;            \
                const TYPE *nwp = (lx > 0 && ly > 0)               \
                                      ? cp - (size_t)w * 3 - 3     \
                                      : NULL;                      \
                for (ch = 0; ch < 3; ch++)                         \
                    cost += ent_cost[abs(                          \
                        cp[ch] -                                   \
                        med_predict(wp ? wp[ch] : 0,               \
                                    np ? np[ch] : 0,               \
                                    nwp ? nwp[ch] : 0))];          \
            }                                                      \
            if (cost >= limit)                                     \
                return cost;                                       \
        }                                                          \
        return cost;                                               \
    }

BLOCK_COST_INTRA_DOMAIN(uint8_t, block_cost_intra_rgb)
BLOCK_COST_INTRA_DOMAIN(int16_t, block_cost_intra_y)

#undef BLOCK_COST_INTRA_DOMAIN

/* Fill one block row of motion-compensated RGB pixels
 * (prow, (x1-x0)*3 bytes) at motion vector (mx, my). Same
 * arithmetic as mc_pixel; the fast path has every half-pel
 * tap in-frame. */
static void fill_mc_row(const uint8_t *ref, uint32_t w, uint32_t h,
                        uint32_t x0, uint32_t x1, uint32_t y,
                        int mx, int my, int fast, int ix, int iy,
                        int fx, int fy, uint8_t *prow)
{
    uint32_t x;
    if (!fast) {
        for (x = x0; x < x1; x++) {
            int t[3];
            mc_pixel(ref, w, h, (int)x, (int)y, mx, my, t);
            prow[0] = (uint8_t)t[0];
            prow[1] = (uint8_t)t[1];
            prow[2] = (uint8_t)t[2];
            prow += 3;
        }
        return;
    }
    {
        const uint8_t *r0 =
            ref + ((size_t)((int)y + iy) * w +
                   (uint32_t)((int)x0 + ix)) * 3;
        const uint8_t *r1 = r0 + (size_t)w * 3;
#if defined(__SSE2__)
        if (x1 - x0 == BLOCK_SIZE) {
            /* _mm_avg_epu8 is exactly (a + b + 1) / 2; the
             * diagonal case widens to 16 bits so
             * (a+b+c+d+2)/4 keeps its exact rounding, as in
             * block_sad_hp (v0.24: fill_mc_row previously
             * fell back to the scalar loop for fx && fy). */
            int j;
            for (j = 0; j < 3; j++) {
                __m128i a = _mm_loadu_si128(
                    (const __m128i *)(r0 + 16 * j));
                if (fx && fy) {
                    __m128i b = _mm_loadu_si128(
                        (const __m128i *)(r0 + 16 * j + 3));
                    __m128i c = _mm_loadu_si128(
                        (const __m128i *)(r1 + 16 * j));
                    __m128i d = _mm_loadu_si128(
                        (const __m128i *)(r1 + 16 * j + 3));
                    __m128i zero = _mm_setzero_si128();
                    __m128i two = _mm_set1_epi16(2);
                    __m128i lo = _mm_add_epi16(
                        _mm_add_epi16(
                            _mm_unpacklo_epi8(a, zero),
                            _mm_unpacklo_epi8(b, zero)),
                        _mm_add_epi16(
                            _mm_unpacklo_epi8(c, zero),
                            _mm_unpacklo_epi8(d, zero)));
                    __m128i hi = _mm_add_epi16(
                        _mm_add_epi16(
                            _mm_unpackhi_epi8(a, zero),
                            _mm_unpackhi_epi8(b, zero)),
                        _mm_add_epi16(
                            _mm_unpackhi_epi8(c, zero),
                            _mm_unpackhi_epi8(d, zero)));
                    a = _mm_packus_epi16(
                        _mm_srli_epi16(_mm_add_epi16(lo, two), 2),
                        _mm_srli_epi16(_mm_add_epi16(hi, two), 2));
                } else if (fx)
                    a = _mm_avg_epu8(a, _mm_loadu_si128(
                        (const __m128i *)(r0 + 16 * j + 3)));
                else if (fy)
                    a = _mm_avg_epu8(a, _mm_loadu_si128(
                        (const __m128i *)(r1 + 16 * j)));
                _mm_storeu_si128((__m128i *)(prow + 16 * j), a);
            }
            return;
        }
#endif
        for (x = x0; x < x1; x++) {
            if (!fx && !fy) {
                prow[0] = r0[0];
                prow[1] = r0[1];
                prow[2] = r0[2];
            } else if (fx && !fy) {
                prow[0] = (uint8_t)((r0[0] + r0[3] + 1) / 2);
                prow[1] = (uint8_t)((r0[1] + r0[4] + 1) / 2);
                prow[2] = (uint8_t)((r0[2] + r0[5] + 1) / 2);
            } else if (!fx && fy) {
                prow[0] = (uint8_t)((r0[0] + r1[0] + 1) / 2);
                prow[1] = (uint8_t)((r0[1] + r1[1] + 1) / 2);
                prow[2] = (uint8_t)((r0[2] + r1[2] + 1) / 2);
            } else {
                prow[0] = (uint8_t)(
                    (r0[0] + r0[3] + r1[0] + r1[3] + 2) / 4);
                prow[1] = (uint8_t)(
                    (r0[1] + r0[4] + r1[1] + r1[4] + 2) / 4);
                prow[2] = (uint8_t)(
                    (r0[2] + r0[5] + r1[2] + r1[5] + 2) / 4);
            }
            prow += 3;
            r0 += 3;
            r1 += 3;
        }
    }
}

/* Inter cost of one block in one domain, aborting per row at
 * limit (partial sum >= limit returned). */
static uint32_t block_cost_inter_domain(
    const uint8_t *cur, const int16_t *tframe, const uint8_t *ref,
    uint32_t w, uint32_t h, uint32_t x0, uint32_t x1, uint32_t y0,
    uint32_t y1, int mx, int my, int ycocg, uint32_t limit)
{
    int ix = mx >> 1, iy = my >> 1;
    int fx = mx & 1, fy = my & 1;
    int fast = ((int)x0 + ix >= 0 && (int)x1 + ix < (int)w &&
                (int)y0 + iy >= 0 && (int)y1 + iy < (int)h);
    uint32_t y, cost = 0;

    for (y = y0; y < y1; y++) {
        uint8_t prow[BLOCK_SIZE * 3];
        uint32_t i, nbytes = (x1 - x0) * 3;
        fill_mc_row(ref, w, h, x0, x1, y, mx, my, fast, ix, iy,
                    fx, fy, prow);
        if (!ycocg && ZVX_SSE_COST && nbytes == BLOCK_SIZE * 3) {
            const uint8_t *cp = cur + ((size_t)y * w + x0) * 3;
            cost += sse_cost_inter_row(cp, prow);
        } else if (!ycocg) {
            const uint8_t *cp = cur + ((size_t)y * w + x0) * 3;
            for (i = 0; i < nbytes; i++)
                cost += ent_cost[abs(cp[i] - prow[i])];
        } else {
            const int16_t *tp = tframe + ((size_t)y * w + x0) * 3;
            for (i = 0; i < nbytes; i += 3) {
                int ty[3], ch;
                ycocg_forward_i(prow[i], prow[i + 1], prow[i + 2],
                                &ty[0], &ty[1], &ty[2]);
                for (ch = 0; ch < 3; ch++)
                    cost += ent_cost[abs(tp[i + ch] - ty[ch])];
            }
        }
        if (cost >= limit)
            return cost;
    }
    return cost;
}

/* Inter cost of one block at motion vector (mx, my), both
 * domains, min wins. Costs the YCoCg domain first; if it
 * finishes under limit, the RGB domain is still costed
 * with that cost as
 * its abort limit, so the returned value is the exact
 * min of the two domains whenever it is under limit
 * (and >= limit otherwise). The mode decision scales
 * and compares the exact value, so it must not depend
 * on which thread happens to decide the block: the
 * previous thread-local winner hint returned whichever
 * domain ran first when it finished under limit, which
 * made threaded output run-to-run nondeterministic once
 * blocks were grabbed dynamically (v0.45 review M1). */
static uint32_t block_cost_inter(const uint8_t *cur,
                                 const int16_t *tframe,
                                 const uint8_t *ref,
                                 uint32_t w, uint32_t h,
                                 uint32_t bx, uint32_t by,
                                 int mx, int my, uint32_t limit)
{
    uint32_t x0 = bx * BLOCK_SIZE, y0 = by * BLOCK_SIZE;
    uint32_t x1 = x0 + BLOCK_SIZE < w ? x0 + BLOCK_SIZE : w;
    uint32_t y1 = y0 + BLOCK_SIZE < h ? y0 + BLOCK_SIZE : h;
    uint32_t cost, other;

    cost = block_cost_inter_domain(cur, tframe, ref, w, h, x0, x1,
                                   y0, y1, mx, my, 1, limit);
    if (cost >= limit)
        return block_cost_inter_domain(cur, tframe, ref, w, h,
                                       x0, x1, y0, y1, mx, my,
                                       0, limit);
    other = block_cost_inter_domain(cur, tframe, ref, w, h, x0, x1,
                                    y0, y1, mx, my, 0, cost);
    return other < cost ? other : cost;
}

/* Motion-vector predictor: per-component median of the left,
 * top and top-right neighbours' MVs; intra or out-of-frame
 * neighbours count as (0,0). Shared by the v9 mode/MV section
 * writer and reader; all three neighbours precede the block
 * in raster order, so the decoder knows them. */
static void mv_predictor(const uint8_t *modes, const int16_t *mvs,
                         uint32_t bw, uint32_t bx, uint32_t by,
                         int *pmx, int *pmy)
{
    static const int off[3][2] = { { -1, 0 }, { 0, -1 }, { 1, -1 } };
    int cand[3][2];
    int k, ch;

    for (k = 0; k < 3; k++) {
        int nx = (int)bx + off[k][0];
        int ny = (int)by + off[k][1];
        cand[k][0] = 0;
        cand[k][1] = 0;
        if (nx >= 0 && ny >= 0 && nx < (int)bw) {
            size_t nb = (size_t)ny * bw + (uint32_t)nx;
            if (modes[nb] != 0) {
                cand[k][0] = mvs[nb * 2];
                cand[k][1] = mvs[nb * 2 + 1];
            }
        }
    }
    for (ch = 0; ch < 2; ch++) {
        int a = cand[0][ch], b = cand[1][ch], c = cand[2][ch];
        int mn = a < b ? (a < c ? a : c) : (b < c ? b : c);
        int mx = a > b ? (a > c ? a : c) : (b > c ? b : c);
        int med = a + b + c - mn - mx;
        if (ch == 0)
            *pmx = med;
        else
            *pmy = med;
    }
}


/* ------------------------------------------------------------------ */
/* Entropy-coded mode/MV section (container v19, v0.36).              */
/*                                                                    */
/* Until v18 the mode/MV section was raw bitmaps: 1 bit per block     */
/* for intra/inter, 1 bit per inter block for same-as-predictor,     */
/* plus two uvarints per non-same block. On inter-heavy content      */
/* that is most of the file (pan: 25,827 of 57,669 bytes; ball:      */
/* 4,294 of 40,906) and on intra-heavy content it is a flat          */
/* 450 bytes/frame at 720p (footage: 13,051 bytes for one inter      */
/* block in 30 frames). The bitmaps are extremely skewed given       */
/* their left/top neighbours, so v19 codes the whole section         */
/* (mode, same, MV differences, in raster order) with one adaptive   */
/* binary arithmetic stream:                                         */
/*                                                                    */
/*   mode bit:  context = left_mode*2 + top_mode (4)                 */
/*   same bit:  context = left_state*3 + top_state (9), state =      */
/*              0 intra/no neighbour, 1 inter not-same, 2 inter same */
/*   MV diff:   zigzag value v in stages v==0 / v<4 / v<20 /         */
/*              v<84 / else, value bits adaptive per (stage, bit)    */
/*                                                                    */
/* Probabilities are count-based per context (pseudo-count priors    */
/* below, counts halved when their sum passes 512), identical on     */
/* both sides, so no table is stored. The encoder writes the coded   */
/* section only when it is strictly smaller than the raw v18         */
/* section (frame flag bit 4 + uvarint length prefix); otherwise     */
/* the raw section is written exactly as in v18, so no frame can     */
/* regress. Keyframes have no mode section either way.               */
/* ------------------------------------------------------------------ */

#define AC_NCTX 528
typedef struct {
    uint16_t c0[AC_NCTX], c1[AC_NCTX];
    int halve;
} ac_model;

static void ac_model_init_var(ac_model *m, int variant)
{
    int i;
    /* Mode contexts 0..3 (left*2+top): neighbours that agree
     * make the same mode likely. */
    static const uint16_t mode_prior[4][2] = {
        { 8, 1 }, { 2, 2 }, { 2, 2 }, { 1, 8 }
    };
    for (i = 0; i < AC_NCTX; i++) {
        m->c0[i] = 2;
        m->c1[i] = 2;
    }
    for (i = 0; i < 4; i++) {
        m->c0[i] = mode_prior[i][0];
        m->c1[i] = mode_prior[i][1];
    }
    m->c0[0] = 16; m->c1[0] = 1;
    m->c0[3] = 1; m->c1[3] = 16;
    /* Same contexts 4..12 (left_state*3+top_state): a same
     * neighbour makes same likely, an intra neighbour is
     * neutral. */
    for (i = 0; i < 9; i++) {
        int ls = i / 3, ts = i % 3;
        int same_nb = (ls == 2) + (ts == 2);
        int diff_nb = (ls == 1) + (ts == 1);
        m->c0[4 + i] = (uint16_t)(1 + 2 * diff_nb);
        m->c1[4 + i] = (uint16_t)(2 + 3 * same_nb);
    }
    /* MV-diff stage contexts 13..16 and value-bit contexts
     * 17.. : small differences are the norm. */
    m->c0[13] = 3; m->c1[13] = 2; /* v == 0 */
    m->c0[14] = 2; m->c1[14] = 3; /* v < 4 */
    m->c0[15] = 2; m->c1[15] = 2; /* v < 20 */
    m->c0[16] = 3; m->c1[16] = 1; /* v < 84 */
    m->halve = variant == 2 ? 4096 : 1024;
    if (variant) {
        /* v21 variant: mode ctx 0..7 = (left*2+top)*2+edge,
         * same ctx 8..16, MV ctx 17+axis*36 (stage 0..3,
         * value 4..35). Priors measured in modesim.py. */
        static const uint16_t mode_prior_v[8][2] = {
            { 16, 1 }, { 8, 1 }, { 2, 2 }, { 2, 2 },
            { 2, 2 }, { 2, 2 }, { 1, 16 }, { 1, 8 }
        };
        for (i = 0; i < 8; i++) {
            m->c0[i] = mode_prior_v[i][0];
            m->c1[i] = mode_prior_v[i][1];
        }
        for (i = 0; i < 9; i++) {
            int ls = i / 3, ts = i % 3;
            int same_nb = (ls == 2) + (ts == 2);
            int diff_nb = (ls == 1) + (ts == 1);
            m->c0[8 + i] = (uint16_t)(1 + 2 * diff_nb);
            m->c1[8 + i] = (uint16_t)(2 + 3 * same_nb);
        }
        /* x axis (17): diff usually nonzero; y axis (53):
         * diff usually zero. Stage priors as base otherwise. */
        m->c0[17] = 6; m->c1[17] = 1;
        m->c0[18] = 2; m->c1[18] = 3;
        m->c0[19] = 2; m->c1[19] = 2;
        m->c0[20] = 3; m->c1[20] = 1;
        m->c0[53] = 1; m->c1[53] = 6;
        m->c0[54] = 1; m->c1[54] = 4;
        m->c0[55] = 2; m->c1[55] = 2;
        m->c0[56] = 3; m->c1[56] = 1;
        if (variant == 2) {
            /* v22 variant2a: mode ctx 100+modepos*2+NE
             * (priors copied from modepos), same/MV as
             * variant 1, halving threshold 4096. */
            for (i = 0; i < 8; i++)
                for (int j = 0; j < 2; j++) {
                    m->c0[100 + i * 2 + j] = m->c0[i];
                    m->c1[100 + i * 2 + j] = m->c1[i];
                }
        }
        if (variant == 3) {
            /* v22 variant2b: MV stage ctx 300+axis*12+
             * prevdiff_class*4+stage (priors copied from
             * the axis stage contexts), value ctx
             * 400+axis*64+hi_nonzero*32+stage*8+bit
             * (default priors). Mode/same as variant 1. */
            int axis, cls;
            for (axis = 0; axis < 2; axis++)
                for (cls = 0; cls < 3; cls++)
                    for (i = 0; i < 4; i++) {
                        m->c0[300 + axis * 12 + cls * 4 + i] =
                            m->c0[17 + axis * 36 + i];
                        m->c1[300 + axis * 12 + cls * 4 + i] =
                            m->c1[17 + axis * 36 + i];
                    }
        }
    }
}
static inline uint32_t ac_prob1(const ac_model *m, int ctx)
{
    uint32_t c0 = m->c0[ctx], c1 = m->c1[ctx];
    return (c1 << 12) / (c0 + c1); /* in [1, 4095] by construction */
}

static inline void ac_update(ac_model *m, int ctx, int bit)
{
    if (bit)
        m->c1[ctx]++;
    else
        m->c0[ctx]++;
    if (m->c0[ctx] + m->c1[ctx] > m->halve) {
        m->c0[ctx] = (uint16_t)((m->c0[ctx] + 1) >> 1);
        m->c1[ctx] = (uint16_t)((m->c1[ctx] + 1) >> 1);
    }
}

typedef struct {
    uint64_t low;
    uint32_t range;
    uint8_t cache;
    uint64_t cache_len;
    uint8_t *out;
    size_t pos, cap;
    int overflow;
    int skip_first; /* the first cache byte is always 0 */
} ac_enc;

static void ac_enc_byte(ac_enc *e, uint8_t b)
{
    if (e->skip_first) {
        e->skip_first = 0;
        return;
    }
    if (e->pos < e->cap)
        e->out[e->pos] = b;
    else
        e->overflow = 1;
    e->pos++;
}

static void ac_enc_shift(ac_enc *e)
{
    if (e->low < 0xff000000ull ||
        (uint32_t)(e->low >> 32) != 0) {
        uint8_t carry = (uint8_t)(e->low >> 32);
        uint8_t temp = e->cache;
        do {
            ac_enc_byte(e, (uint8_t)(temp + carry));
            temp = 0xff;
        } while (--e->cache_len != 0);
        e->cache = (uint8_t)(e->low >> 24);
    }
    e->cache_len++;
    e->low = (uint32_t)(e->low << 8);
}

static void ac_enc_bit(ac_enc *e, ac_model *m, int ctx, int bit)
{
    uint32_t bound = (e->range >> 12) *
                     (4096u - ac_prob1(m, ctx));
    if (bit) {
        e->low += bound;
        e->range -= bound;
    } else {
        e->range = bound;
    }
    ac_update(m, ctx, bit);
    while (e->range < 0x01000000u) {
        e->range <<= 8;
        ac_enc_shift(e);
    }
}

static size_t ac_enc_finish(ac_enc *e)
{
    int i;
    for (i = 0; i < 5; i++)
        ac_enc_shift(e);
    return e->pos;
}

typedef struct {
    uint32_t code, range;
    const uint8_t *data;
    size_t pos, len;
    size_t overrun; /* bytes read past the section end */
} ac_dec;

static uint8_t ac_dec_byte(ac_dec *d)
{
    if (d->pos < d->len)
        return d->data[d->pos++];
    d->overrun++;
    return 0;
}

static void ac_dec_init(ac_dec *d, const uint8_t *data, size_t len)
{
    int i;
    d->data = data;
    d->len = len;
    d->pos = 0;
    d->overrun = 0;
    d->code = 0;
    d->range = 0xffffffffu;
    for (i = 0; i < 4; i++)
        d->code = (d->code << 8) | ac_dec_byte(d);
}

static int ac_dec_bit(ac_dec *d, ac_model *m, int ctx)
{
    uint32_t bound = (d->range >> 12) *
                     (4096u - ac_prob1(m, ctx));
    int bit;
    if (d->code >= bound) {
        bit = 1;
        d->code -= bound;
        d->range -= bound;
    } else {
        bit = 0;
        d->range = bound;
    }
    ac_update(m, ctx, bit);
    while (d->range < 0x01000000u) {
        d->code = (d->code << 8) | ac_dec_byte(d);
        d->range <<= 8;
    }
    return bit;
}


/* ------------------------------------------------------------------ */
/* Sign-adaptive arithmetic stream (payload codec24, container v30;   */
/* compiled in only when ZVX_CODEC24=1, i.e. in codec24.c which      */
/* includes this file with the public symbols renamed -- the codec23  */
/* build is byte-identical to v0.54).                                 */
/*                                                                    */
/* In a new-mode frame the sign sub-stream of every coded tile may    */
/* be coded with a per-tile-reset adaptive binary arithmetic coder    */
/* instead of the pooled-table rANS stream, exact-chosen per frame    */
/* against the rANS sign streams plus the sign table set (which is    */
/* then omitted), so no frame regresses beyond the ext3 signalling    */
/* byte (charged in the choice). Contexts are the winning sign       */
/* scheme's contexts (scheme 8 is 7290: sign3 x WW-sign class);      */
/* the model is the cheap capped-                                    */
/* count parent-mixed model measured in v0.54 (tabmix63_3): child     */
/* and parent (sign3, ctx/3) counts c0/c1, halved when either passes  */
/* 63, KT alpha=1/2 probabilities mixed 3:1 child:parent. Per-tile    */
/* reset keeps tile parallelism and keyframe seeking intact.          */
/* Signalling: ext byte tail-quant bits = 3 (reserved/rejected in    */
/* codec23) means an ext3 byte follows the ext byte (before ext2):    */
/* bit 0 = sign-adaptive, bits 1..2 = tail quant index, bits 3..7     */
/* reserved. The scheme field sign bits must be 3 with ext bit 6      */
/* (sign scheme 8) or another winning scheme, new-mode frame.        */
/* ------------------------------------------------------------------ */
#ifndef ZVX_CODEC24
#define ZVX_CODEC24 0
#endif
#define SAD_NCTX 9720 /* max sign scheme contexts (sign 6) */
#define SAD_PNCTX 4860 /* max parent contexts (sign scheme 6) */
/* Parent context = child / div (v0.54 parent schemes:
 * sign1/3/4 -> sign0, sign2 -> sign0, sign5/7 -> sign4,
 * sign6 -> sign5, sign8 -> sign3; sign0 parent is itself). */
/* parent = (ctx * mult) >> 16, exact for ctx < 9720:
 * avoids two integer divisions per sign event. */
static const int sad_parent_mult[9] = { 65536, 7282, 10923,
                                        7282, 7282, 32768,
                                        32768, 32768, 21846 };
typedef struct {
    uint16_t child[SAD_NCTX];  /* packed c0 | c1 << 6, each <= 62 */
    uint16_t parent[SAD_PNCTX];
} sad_state;
/* v0.56 encode-trial state: child and parent counts
 * grouped by parent (the div children of parent pctx
 * occupy slots pctx*(div+1) .. +div-1, slot = ctx + pctx,
 * parent count in the next slot), so one sign event
 * touches one cache line of state instead of two arrays.
 * Measured: encode -1.1% footage 1-thread; the same
 * layout in the decoder cost +10.7% (index arithmetic
 * spills in the register-starved decode loop), so decode
 * keeps the separate arrays above. The layouts are
 * independent -- counts and probabilities are identical. */
typedef struct {
    uint16_t slot[SAD_NCTX + SAD_PNCTX];
} sad_state_enc;
static _Thread_local sad_state_enc sad_tls_enc
    __attribute__((unused)); /* codec24 only */
/* Parent context counts per sign scheme (parent = ctx / div
 * exactly for every ctx, div = 1,9,6,9,9,2,2,2,3). */
static const int sad_parent_nctx[9] = { 270, 270, 270, 270,
                                        270, 2430, 4860, 2430,
                                        2430 };
static const int sad_parent_div[9]
    __attribute__((unused)) = { 1, 9, 6, 9, 9, 2, 2, 2, 3 };
static _Thread_local sad_state sad_tls;

/* ------------------------------------------------------------------ */
/* Flag-adaptive arithmetic stream (payload codec25, container v32;   */
/* compiled in only when ZVX_CODEC25=1, i.e. in codec25.c which       */
/* includes this file with ZVX_CODEC24=1 as well -- the codec23/24    */
/* builds reject the ext3 flag bit as reserved).                      */
/*                                                                    */
/* In a new-mode frame the flag sub-stream of every coded tile may    */
/* be coded with a per-tile-reset adaptive binary arithmetic coder    */
/* instead of the pooled-table rANS flag stream, exact-chosen per     */
/* frame jointly with the adaptive sign stream (four combinations:   */
/* neither / sign / flag / both; the shared ext3 signalling byte is   */
/* charged once, each adaptive stream replaces its own table set),    */
/* so no frame regresses. Contexts are the winning flag scheme's      */
/* contexts. Model: KT counts with alpha=1 and a 4096 count cap       */
/* (halve (c+1)/2 when c0+c1 reaches 4096), child contexts only --    */
/* the v0.54 scouting measured parent mixing helping flag far less    */
/* than sign (ktmix1_1024_7 874,426 vs kt1_4096 child-only 874,910    */
/* bits/frame on footage, a 60 B/frame difference) while the capped-  */
/* count parent model that suits sign (tabmix63_3) is much worse on   */
/* flag (889,850) than the current table+qent (881,211); the large    */
/* cap is what flag needs (tab255 876,194, tab63 890,222). Signalling: */
/* ext3 bit 3 = flag-adaptive (bits 4..7 reserved, validated).       */
/* ------------------------------------------------------------------ */
#ifndef ZVX_CODEC25
#define ZVX_CODEC25 0
#endif
#define FAD_NCTX 6768 /* max flag scheme contexts (flag 7) */
typedef struct {
    uint32_t cnt[FAD_NCTX]; /* packed c0 | c1 << 13, each <= 4096 */
} fad_state;
static _Thread_local fad_state fad_tls;
static _Thread_local fad_state fad_tls_enc
    __attribute__((unused)); /* codec25 encode trial only */
/* ceil(262144 / n) for n = c0+c1+2 in [2, 4098], built in
 * tables_init: q0 = clamp(((c0+1) * fad_inv[sum+2]) >> 6,
 * 1, 4095) approximates 4096*(c0+1)/(sum+2) (KT alpha=1)
 * with error < 2/4096, identical on both sides. */
static uint32_t fad_inv[4099];
static inline void fad_state_init(fad_state *st, int scheme)
{
    memset(st->cnt, 0,
           (size_t)flag_scheme_nctx[scheme] * sizeof(uint32_t));
}
static inline uint32_t fad_prob0(const fad_state *st, int ctx)
{
    uint32_t pk = st->cnt[ctx];
    uint32_t c0 = pk & 0x1fffu, c1 = pk >> 13;
    uint32_t q = ((c0 + 1u) * fad_inv[c0 + c1 + 2u]) >> 6;
    return q < 1u ? 1u : q > 4095u ? 4095u : q;
}
static inline void fad_update(fad_state *st, int ctx, int bit)
{
    uint32_t pk = st->cnt[ctx] + (bit ? 8192u : 1u);
    uint32_t c0 = pk & 0x1fffu, c1 = pk >> 13;
    if (c0 + c1 >= 4096u)
        pk = ((c0 + 1u) >> 1) | (((c1 + 1u) >> 1) << 13);
    st->cnt[ctx] = pk;
}

/* p1 * 4096 for packed counts, tabled by packed count
 * pair (c0 | c1 << 6, each <= 63) in tables_init:
 * ((2*c1+1) / (2*(c0+c1+1))) * 4096 via reciprocal
 * (error < 2/4096, identical both sides). A direct table
 * load replaces the reciprocal load + multiply per event. */
static const uint32_t sad_inv[130] = { 0, 262144, 131072, 87381, 65536, 52428, 43690, 37449, 32768, 29127, 26214, 23831, 21845, 20164, 18724, 17476, 16384, 15420, 14563, 13797, 13107, 12483, 11915, 11397, 10922, 10485, 10082, 9709, 9362, 9039, 8738, 8456, 8192, 7943, 7710, 7489, 7281, 7084, 6898, 6721, 6553, 6393, 6241, 6096, 5957, 5825, 5698, 5577, 5461, 5349, 5242, 5140, 5041, 4946, 4854, 4766, 4681, 4599, 4519, 4443, 4369, 4297, 4228, 4161, 4096, 4032, 3971, 3912, 3855, 3799, 3744, 3692, 3640, 3591, 3542, 3495, 3449, 3404, 3360, 3318, 3276, 3236, 3196, 3158, 3120, 3084, 3048, 3013, 2978, 2945, 2912, 2880, 2849, 2818, 2788, 2759, 2730, 2702, 2674, 2647, 2621, 2595, 2570, 2545, 2520, 2496, 2473, 2449, 2427, 2404, 2383, 2361, 2340, 2319, 2299, 2279, 2259, 2240, 2221, 2202, 2184, 2166, 2148, 2131, 2114, 2097, 2080, 2064, 2048, 2032 };
static uint16_t sad_prob_tab[64 * 64];
static inline void sad_state_init(sad_state *st, int scheme)
{
    /* Only the winning scheme's contexts are ever read
     * (ctx < sign_scheme_nctx[scheme], pctx below the
     * parent count, both by construction on encode and
     * decode), so reset only those instead of the full
     * 29 KB state per tile. Same model, same bytes. */
    memset(st->child, 0,
           (size_t)sign_scheme_nctx[scheme] * sizeof(uint16_t));
    memset(st->parent, 0,
           (size_t)sad_parent_nctx[scheme] * sizeof(uint16_t));
}
static inline void sad_state_enc_init(sad_state_enc *st,
                                      int scheme)
{
    memset(st->slot, 0,
           (size_t)(sign_scheme_nctx[scheme] +
                    sad_parent_nctx[scheme]) *
               sizeof(uint16_t));
}
/* q0 = 4096 - p1 (mixed), pctx precomputed by caller so
 * prob + update share the parent index computation. */
static inline uint32_t sad_prob0(const sad_state *st, int ctx,
                                 int pctx)
{
    uint32_t qc = sad_prob_tab[st->child[ctx]];
    uint32_t qp = sad_prob_tab[st->parent[pctx]];
    return (3u * qc + qp + 2u) >> 2;
}
static inline __attribute__((always_inline)) uint32_t sad_prob0_enc(const sad_state_enc *st,
                                     int ctx, int pctx, int div)
{
    uint32_t qc = sad_prob_tab[st->slot[ctx + pctx]];
    uint32_t qp =
        sad_prob_tab[st->slot[pctx * (div + 1) + div]];
    return (3u * qc + qp + 2u) >> 2;
}
static inline uint16_t sad_bump(uint32_t pk, int bit)
{
    /* Packed c0 | c1 << 6, each capped at 63 (halved past
     * 62): the packed value indexes sad_prob_tab directly. */
    uint32_t half;
    pk += bit ? 64u : 1u;
    /* Only the incremented field can pass 62 (the stored
     * invariant is both fields <= 62), so testing that
     * field alone is the same condition. */
    half = ((pk & 63u) >> 1) | (((pk >> 6) >> 1) << 6);
    if ((bit ? (pk >> 6) : (pk & 63u)) > 62u)
        pk = half;
    return (uint16_t)pk;
}
static inline void sad_update(sad_state *st, int ctx, int pctx,
                              int bit)
{
    st->child[ctx] = sad_bump(st->child[ctx], bit);
    st->parent[pctx] = sad_bump(st->parent[pctx], bit);
}
static inline __attribute__((always_inline)) void sad_update_enc(sad_state_enc *st, int ctx,
                                  int pctx, int div, int bit)
{
    int cs = ctx + pctx;
    int ps = pctx * (div + 1) + div;
    st->slot[cs] = sad_bump(st->slot[cs], bit);
    st->slot[ps] = sad_bump(st->slot[ps], bit);
}

/* MV-difference zigzag value, stage binarisation shared by
 * both sides. Value-bit contexts start at 17, laid out as
 * stage*8 + bit position from the top. */
static void ac_enc_mv_diff_var(ac_enc *e, ac_model *m, uint32_t v,
                               int variant, int axis,
                               int *prevdiff)
{
    int cbase = variant == 3
                    ? 300 + axis * 12 + prevdiff[axis] * 4
                : variant ? 17 + axis * 36
                          : 13;
    int vbase = variant ? 21 + axis * 36 : 17;
    int stage, nbits, i;
    uint32_t val;
    if (v == 0) {
        ac_enc_bit(e, m, cbase + 0, 1);
        prevdiff[axis] = 0;
        return;
    }
    ac_enc_bit(e, m, cbase + 0, 0);
    if (v < 4) {
        stage = 0; nbits = 2; val = v - 1;
        ac_enc_bit(e, m, cbase + 1, 1);
    } else if (v < 20) {
        stage = 1; nbits = 4; val = v - 4;
        ac_enc_bit(e, m, cbase + 1, 0);
        ac_enc_bit(e, m, cbase + 2, 1);
    } else if (v < 84) {
        stage = 2; nbits = 6; val = v - 20;
        ac_enc_bit(e, m, cbase + 1, 0);
        ac_enc_bit(e, m, cbase + 2, 0);
        ac_enc_bit(e, m, cbase + 3, 1);
    } else {
        stage = 3; nbits = 8; val = v - 84;
        ac_enc_bit(e, m, cbase + 1, 0);
        ac_enc_bit(e, m, cbase + 2, 0);
        ac_enc_bit(e, m, cbase + 3, 0);
    }
    {
        int hi = 0;
        for (i = nbits - 1; i >= 0; i--) {
            int b = (int)((val >> i) & 1u);
            ac_enc_bit(e, m,
                       variant == 3
                           ? 400 + axis * 64 + hi * 32 +
                                 stage * 8 + i
                           : vbase + stage * 8 + i,
                       b);
            hi = hi || b;
        }
    }
    prevdiff[axis] = v < 4 ? 1 : 2;
}

static uint32_t ac_dec_mv_diff_var(ac_dec *d, ac_model *m,
                                   int variant, int axis,
                                   int *prevdiff)
{
    int cbase = variant == 3
                    ? 300 + axis * 12 + prevdiff[axis] * 4
                : variant ? 17 + axis * 36
                          : 13;
    int vbase = variant ? 21 + axis * 36 : 17;
    int stage, nbits, i;
    uint32_t val = 0, base;
    if (ac_dec_bit(d, m, cbase + 0)) {
        prevdiff[axis] = 0;
        return 0;
    }
    if (ac_dec_bit(d, m, cbase + 1)) {
        stage = 0; nbits = 2; base = 1;
    } else if (ac_dec_bit(d, m, cbase + 2)) {
        stage = 1; nbits = 4; base = 4;
    } else if (ac_dec_bit(d, m, cbase + 3)) {
        stage = 2; nbits = 6; base = 20;
    } else {
        stage = 3; nbits = 8; base = 84;
    }
    {
        int hi = 0;
        for (i = nbits - 1; i >= 0; i--) {
            int b = ac_dec_bit(
                d, m,
                variant == 3
                    ? 400 + axis * 64 + hi * 32 + stage * 8 + i
                    : vbase + stage * 8 + i);
            val = (val << 1) | (uint32_t)b;
            hi = hi || b;
        }
    }
    prevdiff[axis] = base + val < 4 ? 1 : 2;
    return base + val;
}

/* Neighbour state for the same-bit context: 0 intra or no
 * neighbour, 1 inter not-same, 2 inter same. same_of holds
 * the per-block same flag for blocks already processed in
 * raster order (both sides maintain it identically). */
static int ac_nb_state(const uint8_t *modes,
                       const uint8_t *same_of, size_t blk)
{
    if (!modes[blk])
        return 0;
    return same_of[blk] ? 2 : 1;
}

/* Encode the mode/MV section into out (cap bytes). Returns
 * the coded length, or 0 if it does not fit cap. */
static size_t mode_section_encode_var(const uint8_t *modes,
                                  const int16_t *mvs,
                                  uint32_t bw, uint32_t bh,
                                  uint8_t *out, size_t cap,
                                  uint8_t *same_of, int variant)
{
    ac_enc e;
    ac_model m;
    size_t blk, nblocks = (size_t)bw * bh;
    memset(&e, 0, sizeof(e));
    e.range = 0xffffffffu;
    e.cache_len = 1;
    e.skip_first = 1;
    e.out = out;
    e.cap = cap;
    ac_model_init_var(&m, variant);
    memset(same_of, 0, nblocks);
    {
        int prevdiff[2] = { 0, 0 };
    for (blk = 0; blk < nblocks; blk++) {
        uint32_t bx = (uint32_t)(blk % bw);
        uint32_t by = (uint32_t)(blk / bw);
        int left = bx > 0 ? modes[blk - 1] != 0 : 0;
        int top = by > 0 ? modes[blk - bw] != 0 : 0;
        int inter = modes[blk] != 0;
        ac_enc_bit(&e, &m,
                   variant == 2
                       ? 100 +
                             ((left * 2 + top) * 2 +
                              (bx == 0 || by == 0)) *
                                 2 +
                             (by > 0 && bx + 1 < bw &&
                              modes[blk - bw + 1] != 0)
                   : variant ? (left * 2 + top) * 2 +
                                   (bx == 0 || by == 0)
                             : left * 2 + top,
                   inter);
        if (inter) {
            int pmx, pmy, same, ls, ts;
            mv_predictor(modes, mvs, bw, bx, by, &pmx, &pmy);
            same = mvs[blk * 2] == pmx &&
                   mvs[blk * 2 + 1] == pmy;
            same_of[blk] = (uint8_t)same;
            ls = bx > 0 ? ac_nb_state(modes, same_of, blk - 1) : 0;
            ts = by > 0 ? ac_nb_state(modes, same_of, blk - bw) : 0;
            ac_enc_bit(&e, &m, (variant ? 8 : 4) + ls * 3 + ts, same);
            if (!same) {
                ac_enc_mv_diff_var(&e, &m,
                               zigzag(mvs[blk * 2] - pmx),
                               variant, 0, prevdiff);
                ac_enc_mv_diff_var(&e, &m,
                               zigzag(mvs[blk * 2 + 1] - pmy),
                               variant, 1, prevdiff);
            }
        }
    }
    }
    {
        size_t len = ac_enc_finish(&e);
        return e.overflow ? 0 : len;
    }
}

/* Decode a coded mode/MV section. Returns 0 on success. */
static int mode_section_decode_var(const uint8_t *data, size_t len,
                               uint32_t bw, uint32_t bh,
                               uint8_t *modes, int16_t *mvs,
                               uint8_t *same_of, int variant)
{
    ac_dec d;
    ac_model m;
    size_t blk, nblocks = (size_t)bw * bh;
    ac_dec_init(&d, data, len);
    ac_model_init_var(&m, variant);
    memset(same_of, 0, nblocks);
    {
        int prevdiff[2] = { 0, 0 };
    for (blk = 0; blk < nblocks; blk++) {
        uint32_t bx = (uint32_t)(blk % bw);
        uint32_t by = (uint32_t)(blk / bw);
        int left = bx > 0 ? modes[blk - 1] != 0 : 0;
        int top = by > 0 ? modes[blk - bw] != 0 : 0;
        int inter = ac_dec_bit(
            &d, &m,
            variant == 2
                ? 100 +
                      ((left * 2 + top) * 2 +
                       (bx == 0 || by == 0)) *
                          2 +
                      (by > 0 && bx + 1 < bw &&
                       modes[blk - bw + 1] != 0)
            : variant ? (left * 2 + top) * 2 +
                            (bx == 0 || by == 0)
                      : left * 2 + top);
        modes[blk] = (uint8_t)inter;
        mvs[blk * 2] = 0;
        mvs[blk * 2 + 1] = 0;
        if (inter) {
            int pmx, pmy, same, ls, ts;
            ls = bx > 0 ? ac_nb_state(modes, same_of, blk - 1) : 0;
            ts = by > 0 ? ac_nb_state(modes, same_of, blk - bw) : 0;
            same = ac_dec_bit(&d, &m, (variant ? 8 : 4) + ls * 3 + ts);
            same_of[blk] = (uint8_t)same;
            mv_predictor(modes, mvs, bw, bx, by, &pmx, &pmy);
            if (same) {
                mvs[blk * 2] = (int16_t)pmx;
                mvs[blk * 2 + 1] = (int16_t)pmy;
            } else {
                uint32_t zx =
                    ac_dec_mv_diff_var(&d, &m, variant, 0,
                                       prevdiff);
                uint32_t zy =
                    ac_dec_mv_diff_var(&d, &m, variant, 1,
                                       prevdiff);
                if (zx > 260 || zy > 260)
                    return -1;
                mvs[blk * 2] = (int16_t)(pmx + unzigzag(zx));
                mvs[blk * 2 + 1] = (int16_t)(pmy + unzigzag(zy));
            }
            if (mvs[blk * 2] < -65 || mvs[blk * 2] > 65 ||
                mvs[blk * 2 + 1] < -65 || mvs[blk * 2 + 1] > 65)
                return -1;
        }
    }
    }
    /* The encoder flushes 5 bytes; a section that needs
     * materially more than that past its end is corrupt. */
    if (d.overrun > 5)
        return -1;
    return 0;
}

/* Cross-channel term (v19): round(9*r1/16), or
 * round(14*r1/16) for |r1| >= 16. v18 used
 * round(2*r1/8); the coefficient sweep (v036-size-b,
 * exact encodes) found 2/8 far from optimal: 4/8 is
 * -26,018 B on footage, 9/16 flat is -29,497, and this
 * piecewise form is the best measured (threshold 8 and
 * 24, and large-|r1| coefficients 12/13/15, all worse).
 * Rounding is (k*r1 + sign*8)/16 truncating. */
static inline int cross_term(int r1)
{
    int a = r1 >= 0 ? r1 : -r1;
    /* v21: chroma-lift leaves less to decorrelate:
     * round(4*r1/16), round(9*r1/16) for |r1| >= 16
     * (v040-size-b sweep). */
    int k = a >= 16 ? 9 : 4;
    return (k * r1 + (r1 >= 0 ? 8 : -8)) / 16;
}

/* Residual wrap (v0.39 bug fix): the coded intra residual
 * is taken modulo the alphabet size (511 for RGB, 1021
 * otherwise) into [-half, half]. The gradient-branch
 * predictor extrapolates past the channel range (pred in
 * [-379, 380] for channels 1..2, [-61, 316] for RGB /
 * channel 0, by exhaustive neighbour search), so a plain
 * residual reaches |r| <= 636, and the Ylift cross term
 * above pushes channel 2 to |r| <= 1193 -- all past the
 * alphabet, which used to spill histogram counts into
 * neighbouring contexts and emit undecodable files (or
 * fail with ZVX_ERR_BUFFER) on correlated-noise content.
 * Wrapping is a no-op whenever |r| <= half, so every
 * previously decodable file is byte-identical; the
 * decoder unwraps by shifting the reconstructed channel
 * value by one alphabet size into its range, which is
 * unambiguous because the channel range (256 or 511
 * values) is narrower than the alphabet. Inter residuals
 * are bounded by the channel ranges and never wrap. */
static inline int resid_wrap(int r, int half)
{
    return r - (r > half) * (2 * half + 1) +
           (r < -half) * (2 * half + 1);
}

/* Decoder side of resid_wrap: px was reconstructed from
 * the wrapped residual (plus the cross term on Ylift
 * channel 2); shift it by one alphabet size into the
 * channel range [lo, 255]. A no-op on every pixel the
 * pre-fix decoder accepted (those already land in range,
 * as the rgb check enforced); it only rescues pixels
 * whose residual wrapped. */
static inline int resid_unwrap_px(int px, int dom, int ch)
{
    int lo = (dom != DOM_RGB && ch > 0) ? -255 : 0;
    int n = dom == DOM_RGB ? 511 : 1021;
    return px + (px < lo) * n - (px > 255) * n;
}

/* Diamond-style search for the best integer motion vector of a
 * block, then half-pel refinement. Returns the best SAD.
 * Candidates abort early against the running best (see
 * block_sad): a candidate that cannot beat the best is dropped
 * as soon as its partial sum exceeds it, which cannot change
 * which vector wins or the returned minimum. */
static ZVX_ALWAYS_INLINE uint32_t motion_search(const uint8_t *cur, const uint8_t *ref,
                              uint32_t w, uint32_t h,
                              uint32_t bx, uint32_t by,
                              int *out_mx, int *out_my)
{
    int dx = 0, dy = 0, step = MV_RANGE / 2;
    /* Block geometry computed once for all candidates (v0.22);
     * identical values to the per-call computation it replaces. */
    uint32_t x0 = bx * BLOCK_SIZE, y0 = by * BLOCK_SIZE;
    uint32_t x1 = x0 + BLOCK_SIZE < w ? x0 + BLOCK_SIZE : w;
    uint32_t y1 = y0 + BLOCK_SIZE < h ? y0 + BLOCK_SIZE : h;
    /* AVX2 dispatch checked once per search instead of
     * per candidate (the thread-local cached check was
     * paid ~43 times per block on footage). */
    int use_avx2 = zvx_cpu_avx2();
    uint32_t best = block_sad(cur, ref, w, h, x0, x1, y0, y1,
                              0, 0, UINT32_MAX, use_avx2);
    /* Candidates already evaluated (v0.14): the diamond walk
     * revisits positions after the centre moves. Skipping a
     * repeat cannot change the outcome — best only decreases,
     * so a candidate that lost (s >= best then) or aborted
     * (partial sum > best then) still cannot win now, where
     * winning needs s < best. */
    /* Thread-local stamp array instead of a 1 KiB memset per
     * block (v0.17): a candidate counts as visited when its
     * stamp equals this search's generation. Same skip
     * semantics as the bitset it replaces. */
    static _Thread_local uint32_t
        visited_stamp[2 * MV_RANGE + 1][2 * MV_RANGE + 1];
    static _Thread_local uint32_t visited_gen = 0;
    uint32_t gen = ++visited_gen;
    if (gen == 0) {
        memset(visited_stamp, 0, sizeof(visited_stamp));
        gen = ++visited_gen;
    }
    visited_stamp[MV_RANGE][MV_RANGE] = gen;
    static const int nb[8][2] = { { -1, -1 }, { 0, -1 }, { 1, -1 },
                                  { -1, 0 },  { 1, 0 },
                                  { -1, 1 },  { 0, 1 },  { 1, 1 } };
    int i;

    /* Zero SAD cannot be beaten (winning needs s < best),
     * so once best hits 0 the remaining candidates and the
     * half-pel refinement cannot change the vector or the
     * returned minimum (v0.21). Clean-background blocks hit
     * this at the (0,0) candidate. */
    /* v22 motion multistart (v042-size-b, encoder-only):
     * seed SADs at (+-16,0), (0,+-16), (+-16,+-16) before
     * the diamond; a winning seed restarts it at step 8. */
    if (best != 0) {
        static const int seeds[8][2] = {
            { -16, 0 }, { 16, 0 }, { 0, -16 }, { 0, 16 },
            { -16, -16 }, { 16, -16 }, { -16, 16 }, { 16, 16 }
        };
        int si;
        for (si = 0; si < 8; si++) {
            uint32_t s2 = block_sad(cur, ref, w, h, x0, x1,
                                    y0, y1, seeds[si][0],
                                    seeds[si][1], best,
                                    use_avx2);
            if (s2 < best) {
                best = s2;
                dx = seeds[si][0];
                dy = seeds[si][1];
            }
        }
        if (dx != 0 || dy != 0)
            step = 8;
    }
    while (step >= 1 && best != 0) {
        int improved = 0;
        for (i = 0; i < 8 && best != 0; i++) {
            int ndx = dx + nb[i][0] * step;
            int ndy = dy + nb[i][1] * step;
            uint32_t s;
            if (ndx < -MV_RANGE || ndx > MV_RANGE ||
                ndy < -MV_RANGE || ndy > MV_RANGE)
                continue;
            if (visited_stamp[ndy + MV_RANGE][ndx + MV_RANGE] ==
                gen)
                continue;
            visited_stamp[ndy + MV_RANGE][ndx + MV_RANGE] = gen;
            s = block_sad(cur, ref, w, h, x0, x1, y0, y1, ndx, ndy,
                          best, use_avx2);
            if (s < best) {
                best = s;
                dx = ndx;
                dy = ndy;
                improved = 1;
            }
        }
        if (!improved)
            step /= 2;
    }

    /* Half-pel refinement around the integer best. */
    *out_mx = dx * 2;
    *out_my = dy * 2;
    for (i = 0; i < 8 && best != 0; i++) {
        int mx = dx * 2 + nb[i][0];
        int my = dy * 2 + nb[i][1];
        uint32_t s;
        if (mx < -(MV_RANGE * 2 + 1) || mx > MV_RANGE * 2 + 1 ||
            my < -(MV_RANGE * 2 + 1) || my > MV_RANGE * 2 + 1)
            continue;
        s = block_sad_hp(cur, ref, w, h, x0, x1, y0, y1, mx, my,
                         best, use_avx2);
        if (s < best) {
            best = s;
            *out_mx = mx;
            *out_my = my;
        }
    }
    return best;
}

/* ------------------------------------------------------------------ */
/* Tile encode / decode.                                              */
/* ------------------------------------------------------------------ */

/* Compute the residual symbols of one tile in transform
 * dom, plus each symbol's 234-scheme context, packed as
 * sym | ctx << 16. packed must hold tw*th*3 entries.
 * modes/mvs cover the whole frame; ref is NULL for keyframes
 * (all intra). Intra pixels use the MED predictor on the
 * transformed neighbours (tcur is the tile's transformed
 * buffer for dom != DOM_RGB, NULL for RGB) with the
 * mode-shift bias; neighbours stop at tile edges. Inter
 * pixels predict from the motion-compensated plane: motion
 * compensation in RGB, then the tile's transform (the v10
 * predictor definition, generalised from YCoCg-R to all
 * five transforms). Contexts are always the 234 scheme
 * here; the 60 counts derive by summation and, when the
 * frame picks 60, the phase-B rANS encode maps the packed
 * contexts through the 234 -> 60 map.
 * prev_nz (previous coded symbol nonzero in tile raster order,
 * reset per tile) feeds both schemes' prev split.
 * When counts is non-NULL (v0.21, single-candidate tiles)
 * the 234-context histogram is accumulated here, at emit
 * time, instead of in a second pass over the packed stream
 * in tile_phase_a2: the increments are the same ones, in the
 * same order, into the same caller-zeroed table -- only the
 * re-read of the packed symbols (4 bytes per symbol) and
 * the extra loop are gone. */
/* Templated on (dom == DOM_RGB) and HIST (v0.22; v0.27
 * prototype: HIST is a bitmask -- 1 = full old-mode counts,
 * 2 = full new-mode emit (aux + newcounts), 4 = sampled
 * (1/16) histogram of the other mode for the hint check;
 * 0 = packed symbols only, 3 = both full (exact costing),
 * 5 = old full + new sampled, 6 = new full + old sampled).
 * Sampled symbols are stored as a list, not histogrammed
 * in the residual pass (v0.29): HIST 6 stores packed
 * symbols in the counts slot, HIST 5 stores (packed, aux)
 * pairs in the aux slot; the frame encoder histograms the
 * list straight into the pooled counts (identical pool,
 * no per-tile histogram memset/pooling scan for the
 * sampled mode).
 * Zero-pattern registers/rows are maintained only when
 * the new mode is histogrammed in full (HIST & 2); on the
 * sampled-new path (HIST 5) the 1/16 sampled emits read
 * the neighbour zero pattern from the packed symbols
 * instead, so old-mode content pays no per-symbol zero
 * maintenance (pan encode measured +5% with it).
 * Sampled symbols are those with (index & 15) == 15 in tile
 * raster order.
 * The templating folds the per-pixel dom/hist branches away; the four
 * instantiations run identical arithmetic in identical order
 * -- only branch removal and the pointer/run tracking below
 * differ from the v0.21 loop:
 *  - cur/packed pointers advance instead of recomputing
 *    ((ly*tw+lx)*3 / idx) per pixel;
 *  - the block run end is tracked (next block boundary in lx)
 *    instead of dividing x by BLOCK_SIZE per pixel;
 *  - the inter MC-plane channel pointers advance with lx
 *    instead of recomputing (ch*H+lby+2)*W+lbx+2 per channel;
 *  - mode-shift lo bounds are hoisted into lo3[3].
 * Entry aligned(64) (v0.23): the loop is layout-sensitive,
 * as decode was in v0.21.
 * Symbol order, contexts, prev_nz and mode-shift updates are
 * unchanged, so the packed stream and histogram are identical. */
/* New-mode per-symbol bookkeeping (v13): from the zigzag
 * symbol, its 234 context, the packed neighbour features
 * (auxbase: band | branch<<2 | (N<NW)<<4 | (NW<W)<<5 |
 * (W==NW)<<6 | (act>32)<<7), channel, inter flag, previous
 * symbol nonzero, and whether the W / N coded residuals
 * were zero, derive the flag/sign/tail contexts, store
 * them packed in *aux_out (flagrich12 | signrich12<<12 |
 * tailctx4<<24 | pmc2<<28; magctx is recomputed from the
 * packed 234 context, channel and pmc) for phase B, and
 * histogram
 * the four symbol types into nc (NC_* layout) when nc is
 * non-NULL (NULL on the sampled-new hint-check path,
 * where the caller histograms the stored (packed, aux)
 * pairs at pooling time instead). Base context
 * definitions are the v15 ones, rich splits are v16 (see
 * the function body); tailctx is
 * band*3+ch (band from activity in both modes). The
 * auxbase bits 4/5 ((N<NW), (NW<W)) are no longer read
 * by the new mode. */
static ZVX_ALWAYS_INLINE void new_mode_emit(uint32_t sym, uint32_t ctx234,
                                 int auxbase, int ch, int inter,
                                 int prev_nz, int wzero, int nzero,
                                 int nnzero, int nezero, int wwzero,
                                 int nwzero, int prev_mag,
                                 int prev_sign3, int echsign,
                                 int wmag7, int wsign3,
                                 int nmag3, int nnsign3,
                                 int phase, int nmag5, int nemag5,
                                 int wwnz, int nwnz, int wwsign3,
                                 uint32_t *aux_out, uint32_t *nc,
                                 int fast, uint16_t *feat_out,
                                 int uni)
{
    /* v15 contexts (v029-size exact costing): flag = channel/
     * prev base split by the W/N/NN/NE/WW/NW residual-zero
     * pattern on band<3 intra (384 contexts), unsplit band3/
     * inter (18); magnitude = (band/ch/branch/grad base, no
     * prev/sign split) x previous-magnitude class
     * (0 / 1-2 / 3-5 / >=6), 252 contexts; sign =
     * (band/ch/branch base) x previous-symbol sign class
     * (zero/pos/neg), 270 contexts; tail unchanged.
     * The rich flag/sign contexts derived below are what
     * aux packs and nc histograms. */
    int band = auxbase & 3;
    int branch = (auxbase >> 2) & 3;
    int flagctx, signctx, magbase, signbase;
    int flagrich, signrich, curmag4;
    int tailctx = band * 3 + ch;
    /* Magnitude classes (v0.33 encode speed): fast (the
     * all-intra tile instantiation, MODE == 1 at the call
     * site, a compile-time constant there) reads pmc /
     * curmag4 / prevmag6 from small capped tables; the
     * mixed/inter instantiations keep the v0.30
     * threshold-sum formulas. Class tables in every
     * instantiation were measured in v0.32 and dropped
     * (footage -4% but ball +6-10%); gating them to the
     * all-intra instantiation keeps the mixed/inter code
     * -- ball/pan content -- on the old formulas. Table
     * values are exactly the formulas' for every input
     * (classes saturate: pmc at prev_mag 6, curmag4 at
     * sym 15, prevmag6 at prev_mag 8). */
    static const int8_t pmc_tab[7] = { 0, 1, 1, 2, 2, 2, 3 };
    static const int8_t curmag4_tab[16] = {
        0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 2, 2, 2, 2, 3
    };
    static const int8_t prevmag6_tab[9] = {
        0, 1, 2, 3, 3, 3, 4, 4, 5
    };
    int pmc = fast ? pmc_tab[prev_mag < 6 ? prev_mag : 6]
                   : (prev_mag > 0) + (prev_mag > 2) +
                         (prev_mag > 5);
    if (!inter && band < 3) {
        /* The common case (footage is ~all intra band<3)
         * derives all three contexts under one test. */
        flagctx = ((ch * 2 + prev_nz) << 6) | (wzero << 5) |
                  (nzero << 4) | (nnzero << 3) | (nezero << 2) |
                  (wwzero << 1) | nwzero;
        magbase = band * 18 + ch * 6 + branch * 2 +
                  (int)(ctx234 & 1u); /* grad bit */
        signbase = (band * 3 + ch) * 3 + branch;
    } else {
        flagctx = 384 + ((int)ctx234 - 216);
        if (inter) {
            magbase = 57 + ((auxbase >> 7) & 1) * 3 + ch;
            signbase = 84 + ((auxbase >> 7) & 1) * 3 + ch;
        } else { /* band == 3 intra */
            magbase = 54 + ch;
            signbase = 81 + ch;
        }
    }
    signctx = signbase * 3 + prev_sign3;
    /* v16 rich contexts: flag split by grad (ctx234 bit 0,
     * band<3 intra only) x branch; sign split by channel-0
     * sign class (echsign: 0 for ch0, ch0's class for
     * ch1/ch2) x current-magnitude class (1 / 2-3 / 4-7 /
     * >=8). aux packs flagrich(12) | signrich(12)<<12 |
     * tail(4)<<24 | pmc(2)<<28; magctx is recomputed from
     * the packed ctx234 + channel + pmc where needed. */
    flagrich = flagctx < 384
                   ? flagctx * 6 + (int)(ctx234 & 1u) * 3 + branch
                   : 2304 + (flagctx - 384);
    if (fast)
        curmag4 = curmag4_tab[sym < 15 ? sym : 15];
    else {
        uint32_t mag0 = (sym + 1) >> 1;
        curmag4 = mag0 <= 1 ? 0 : mag0 <= 3 ? 1
                  : mag0 <= 7 ? 2 : 3;
    }
    signrich = signctx * 12 + echsign * 4 + curmag4;
    *aux_out = (uint32_t)flagrich |
               ((uint32_t)signrich << 12) |
               ((uint32_t)tailctx << 24) |
               ((uint32_t)pmc << 28);
    /* v0.41: prevmag6 once, shared by feat pack + mag1
     * histogram (was computed in both). */
    int p6 = fast ? prevmag6_tab[prev_mag < 8 ? prev_mag : 8]
                  : prevmag6_class(prev_mag);
    if (feat_out != NULL) {
        /* v0.35 encode speed: pack the neighbour features
         * phase B / tile_qent need (wmag7 | wsign3<<3 |
         * nmag3<<5 | nnsign3<<7 | prevmag6<<9) while they
         * are in registers here, instead of re-deriving
         * them from the packed neighbours in the reverse
         * fused pass. Same values by construction. */
        /* nmag5 is not packed (v0.37): it is only read
         * for tail symbols (mag >= 8), where phase B /
         * qent recompute it from the packed N symbol;
         * maintaining mag5 feature rows for every symbol
         * cost a row read + write + class computation
         * per symbol in phase A2. */
        *feat_out = (uint16_t)(wmag7 | (wsign3 << 3) |
                               (nmag3 << 5) | (nnsign3 << 7) |
                               (p6 << 9) | (phase << 12) |
                               (nemag5 << 13));
    }
    if (nc != NULL) {
        /* v17 union histogram (see the layout comment):
         * flag base x grad/branch x wmag7 (hi x nmag3),
         * mag magbase x prevmag6 x wmag7, sign base x ech
         * x curmag4 x wsign3, tail grad x wmag5; plus the
         * v18 scheme-3 counts in their own arrays. */
        int grad = (!inter && band < 3) ? (int)(ctx234 & 1u) : 0;
        /* Flag schemes 0/1/3 derive from the flag-4 array
         * (plus flag-2's hi rows for scheme 1); only
         * scheme 2 (base x wmag7, whose wmag7 split flag 4
         * does not refine) is histogrammed beside flag 4
         * (v0.37; the 16506-context flag union is gone). */
        if (!uni)
            nc[NC_FLAG2_OFF + (flagctx * 7 + wmag7) * 2 +
               (sym != 0)]++;
        nc[(uni && flagrich < 2304 ? NC_FLAG45EXT_OFF
                                   : NC_FLAG45_OFF) +
           (flagrich < 2304
                ? (uni ? (flagrich * 7 + wmag7) * 2 + phase
                       : flagrich * 2 + phase)
                : 4608 +
                      (((flagrich - 2304) * 7 + wmag7) * 3 +
                       nmag3) *
                              2 +
                          phase) *
                   2 +
               (sym != 0)]++;
        if (flagrich >= 2304) {
            int hi15 = (flagrich - 2304) * 15 +
                       wmag5_from7(wmag7) * 3 + nmag3;
            /* Flag 6 hi is the nemag5-bit sum of flag 7 hi,
             * derived in derive_all_schemes on uni frames
             * (v0.43 encode speed: one fewer random-access
             * increment for hi symbols; identical counts).
             * Small frames keep histogramming it: the derive
             * scan did not repay there (ball +3%). */
            if (!uni)
                nc[NC_FLAG6HI_OLD_OFF +
                   ((hi15 * 2 + wwnz) * 2 + phase) * 2 +
                   (sym != 0)]++;
            nc[(uni ? NC_FLAG7HI_OFF : NC_FLAG7HI_OLD_OFF) +
               (((hi15 * 2 + wwnz) * 2 + (nemag5 > 0)) * 2 +
                phase) *
                   2 +
               (sym != 0)]++;
        }
        if (sym != 0) {
            uint32_t mag = (sym + 1) >> 1;
            /* Mag 1 is the phase sum of mag 7, derived in
             * derive_all_schemes on uni frames (v0.43
             * encode speed: one fewer random-access
             * increment per nonzero symbol; identical
             * counts). Small frames keep histogramming it
             * (see flag 6 hi above). */
            if (!uni)
                nc[NC_MAG1_OFF + (size_t)(magbase * 6 + p6) *
                       ZVX_MAG_SYMS +
                   (mag < ZVX_MAG_CAP ? mag : ZVX_MAG_CAP)]++;
            nc[(uni ? NC_MAG7_OFF : NC_MAG7_OLD_OFF) +
               (size_t)((magbase * 6 + p6) * 2 + phase) *
                   ZVX_MAG_SYMS +
               (mag < ZVX_MAG_CAP ? mag : ZVX_MAG_CAP)]++;
            /* v0.41 encode speed: mag schemes 4/5/6 are
             * summations of one union (base x wmag7 x
             * nemag5 x nmag3, 26460 rows) and sign scheme
             * 6 is a summation of the mega union extended
             * by the nmag5 >= 2 bit -- two fewer random-
             * access increments per nonzero symbol. Every
             * scheme count is the identical integer
             * summation, so costs, winners and bytes are
             * unchanged. */
            if (uni) {
                nc[NC_MAGU_OFF +
                   (size_t)(((magbase * 4 + pmc) * 7 + wmag7) *
                                15 +
                            nemag5 * 3 + nmag3) *
                       ZVX_MAG_SYMS +
                   (mag < ZVX_MAG_CAP ? mag
                                      : ZVX_MAG_CAP)]++;
                nc[NC_SIGN_MEGA_OFF +
                   (((((signctx * 3 + echsign) * 4 + curmag4) *
                          9 +
                      nnsign3 * 3 + wsign3) *
                         2 +
                     (nmag5 >= 2)) *
                        3 +
                    wwsign3) *
                           2 +
                       (sym & 1u)]++;
            } else {
                nc[NC_MAG4_OLD_OFF +
                   (size_t)((magbase * 4 + pmc) * 21 +
                            wmag7 * 3 + nmag3) *
                       ZVX_MAG_SYMS +
                   (mag < ZVX_MAG_CAP ? mag
                                      : ZVX_MAG_CAP)]++;
                nc[NC_MAG56_OLD_OFF +
                   (size_t)((magbase * 4 + pmc) * 35 +
                            wmag7 * 5 + nemag5) *
                       ZVX_MAG_SYMS +
                   (mag < ZVX_MAG_CAP ? mag
                                      : ZVX_MAG_CAP)]++;
                nc[NC_SIGN_MEGA_OFF +
                   (((signctx * 3 + echsign) * 4 + curmag4) *
                        9 +
                    nnsign3 * 3 + wsign3) *
                           2 +
                       (sym & 1u)]++;
                nc[NC_SIGN6_OLD_OFF +
                   (((signctx * 9 + nnsign3 * 3 + wsign3) *
                         2 +
                     (curmag4 == 3)) *
                        2 +
                    (nmag5 >= 2)) *
                       2 +
                   (sym & 1u)]++;
            }
            /* Sign 8 (v23): sign 3 x WW-sign class. On uni
             * frames it derives from the mega union's
             * wwsign3 split (v0.46); small frames keep
             * histogramming it directly. */
            if (!uni)
                nc[NC_SIGN8_OLD_OFF +
                   ((signctx * 9 + echsign * 3 + nnsign3) * 3 +
                    wwsign3) *
                           2 +
                       (sym & 1u)]++;
            if (mag >= ZVX_MAG_CAP) {
                nc[(uni ? NC_TAIL3_OFF : NC_TAIL3_OLD_OFF) +
                   (size_t)((tailctx * 10 + grad * 5 + nmag5) *
                                5 +
                            wmag5_from7(wmag7)) *
                       ZVX_TAIL_SYMS +
                   (mag - ZVX_MAG_CAP)]++;
                nc[(uni ? NC_TAIL4_OFF : NC_TAIL4_OLD_OFF) +
                   (size_t)(((tailctx * 10 + grad * 5 + nemag5) *
                                 5 +
                             wmag5_from7(wmag7)) *
                                2 +
                            nwnz) *
                       ZVX_TAIL_SYMS +
                   (mag - ZVX_MAG_CAP)]++;
            }
        }
    }
}

/* Encode zero-pattern rows (v0.29 merge): thread-local
 * scratch shared by every TILE_RESIDUALS instantiation
 * (one tile job per thread at a time, never nested), so
 * the 4.5 KB does not inflate every instantiation's stack
 * frame -- only HIST & 2 instantiations touch them. */
static _Thread_local uint8_t enc_prevzero[TILE_SIZE * 3];
static _Thread_local uint8_t enc_prevprevzero[TILE_SIZE * 3];
static _Thread_local uint8_t enc_curzero[TILE_SIZE * 3];
/* v18 scheme-3 feature rows, same rotation discipline:
 * previous-row magnitude class (nmag3) and two-rows-up
 * sign class (nnsign3) for the histogramming path. */
static _Thread_local uint8_t enc_prevmag3[TILE_SIZE * 3];
static _Thread_local uint8_t enc_curmag3[TILE_SIZE * 3];
static _Thread_local uint8_t enc_prevprevsign3[TILE_SIZE * 3];
static _Thread_local uint8_t enc_prevsign3[TILE_SIZE * 3];
static _Thread_local uint8_t enc_cursign3[TILE_SIZE * 3];
/* v0.46: previous-row mag5 class, same rotation. */
static _Thread_local uint8_t enc_prevmag5[TILE_SIZE * 3];
static _Thread_local uint8_t enc_curmag5[TILE_SIZE * 3];

#define TILE_RESIDUALS_IMPL(NAME, IS_RGB, HIST, MODE)                          \
    static void ZVX_ALIGNED64 NAME(const uint8_t *rgb, const uint8_t *ref,     \
                     const int16_t *tcur, int dom,                             \
                     const uint8_t *modes, const int16_t *mvs,                 \
                     uint32_t w, uint32_t h,                                   \
                     uint32_t tx0, uint32_t ty0,                               \
                     uint32_t tw, uint32_t th,                                 \
                     uint32_t *packed, uint32_t *counts,                       \
                     uint32_t *aux, uint32_t *newcounts,                       \
                     uint16_t *feat, int edge_variant, int uni, int b01)        \
    {                                                                          \
        uint32_t bw = (w + BLOCK_SIZE - 1) / BLOCK_SIZE;                       \
        uint32_t lx, ly;                                                       \
        uint32_t *pp = packed;                                                 \
        uint32_t *ap = aux;                                                    \
        uint16_t *fp = feat;                                                   \
        uint32_t *sp = HIST == 6 ? counts : aux;                               \
        int ch;                                                                \
        int prev_nz = 0; int prev_mag = 0, prev_sign3 = 0, prev2_sign3 = 0; /* v15/v16 */                    \
        int wz[3] = { 0, 0, 0 }; /* W residual zero (v0.29) */                 \
        int wwz[3] = { 0, 0, 0 }; /* WW residual zero */                       \
        int pnz[3] = { 0, 0, 0 }; /* NW residual zero */                       \
        uint8_t *prevzero = enc_prevzero;                                       \
        uint8_t *prevprevzero = enc_prevprevzero;                                   \
        uint8_t *curzero = enc_curzero;                                        \
        uint8_t *prevmag3 = enc_prevmag3;                                      \
        uint8_t *curmag3 = enc_curmag3;                                        \
        uint8_t *prevprevsign3 = enc_prevprevsign3;                            \
        uint8_t *prevsign3 = enc_prevsign3;                                    \
        uint8_t *cursign3 = enc_cursign3;                                      \
        uint8_t *prevmag5 = enc_prevmag5;                              \
        uint8_t *curmag5 = enc_curmag5;                                \
        int pair_pred[16], pair_k[16], pair_ctxbase[16];                       \
        int pair_ctxstep[16], pair_auxbase[16];                                \
        int have_pair = 0, pair_pos = 0;                                       \
        int use_avx2 = zvx_cpu_avx2();                                         \
        (void)pair_pred; (void)pair_k; (void)pair_ctxbase;                     \
        (void)pair_ctxstep; (void)pair_auxbase; (void)have_pair;               \
        (void)pair_pos; (void)use_avx2;                                        \
        (void)sp; (void)wz; (void)wwz; (void)pnz;                              \
        (void)prevzero; (void)prevprevzero; (void)curzero;                     \
        (void)prevmag3; (void)curmag3;                                         \
        (void)prevprevsign3; (void)prevsign3; (void)cursign3;                  \
        (void)prevmag5; (void)curmag5;                                  \
        int lo3[3];                                                            \
        mode_shift_state ms;                                                   \
        mc_row_cache mc_cache;                                                 \
        (void)dom;                                                             \
        if (!(HIST & 1) && HIST != 6)                                          \
            (void)counts;                                                      \
        if (!(HIST & 2)) {                                                     \
            (void)aux;                                                         \
            if (HIST != 5)                                                     \
                (void)newcounts;                                               \
        }                                                                      \
        lo3[0] = 0;                                                            \
        lo3[1] = lo3[2] = IS_RGB ? 0 : -255;                                   \
        if (MODE != 2)                                                         \
            memset(&ms, 0, sizeof(ms));                                        \
        if (MODE != 1)                                                         \
            mc_row_cache_init(&mc_cache);                                      \
        if (HIST & 2) {                                         \
            memset(prevzero, 0, TILE_SIZE * 3);                             \
            memset(prevprevzero, 0, TILE_SIZE * 3);                                         \
            memset(prevmag3, 0, TILE_SIZE * 3);                                \
            memset(prevprevsign3, 0, TILE_SIZE * 3);                           \
            memset(prevsign3, 0, TILE_SIZE * 3);                               \
            memset(prevmag5, 0, TILE_SIZE * 3);                                \
        }                                                                      \
        for (ly = 0; ly < th; ly++) {                                          \
            uint32_t y = ty0 + ly;                                             \
            uint32_t by = y / BLOCK_SIZE;                                      \
            size_t blk_row = (size_t)by * bw;                                  \
            int lby = (int)(y - by * BLOCK_SIZE);                              \
            int row_interior = ly >= 2;                                        \
            uint32_t bx = tx0 / BLOCK_SIZE;                                    \
            uint32_t run_end = (bx + 1) * BLOCK_SIZE - tx0;                    \
            int inter = MODE == 2;                                             \
            const int16_t *pl = NULL;                                          \
            const int16_t *pc0 = NULL;                                         \
            const uint8_t *cp =                                                \
                rgb + ((size_t)y * w + tx0) * 3;                               \
            const int16_t *tp =                                                \
                IS_RGB ? NULL : tcur + (size_t)ly * tw * 3;                    \
            if (run_end > tw)                                                  \
                run_end = tw;                                                  \
            const uint8_t *pz = prevzero;                                      \
            const uint8_t *pz2 = prevprevzero;                                 \
            uint8_t *cz = curzero;                                             \
            const uint8_t *pm3r = prevmag3;                                    \
            const uint8_t *pps3r = prevprevsign3;                              \
            uint8_t *cm3r = curmag3;                                           \
            uint8_t *cs3r = cursign3;                                          \
            const uint8_t *pm5r = prevmag5;                                    \
            uint8_t *cm5r = curmag5;                                           \
            (void)pm3r; (void)pps3r;                                           \
            (void)cm3r; (void)cs3r;                                            \
            (void)pm5r; (void)cm5r;                                            \
            wz[0] = wz[1] = wz[2] = 0;                                         \
            wwz[0] = wwz[1] = wwz[2] = 0;                                      \
            pnz[0] = pnz[1] = pnz[2] = 0;                                         \
            have_pair = 0;                                                     \
            for (lx = 0; lx < tw; lx++) {                                      \
                uint32_t x = tx0 + lx;                                         \
                int cur3[3];                                                   \
                if (MODE != 1 && (lx == 0 || lx >= run_end)) {                 \
                    size_t blk;                                                \
                    if (lx != 0) {                                             \
                        bx++;                                                  \
                        run_end = (bx + 1) * BLOCK_SIZE - tx0;                 \
                        if (run_end > tw)                                      \
                            run_end = tw;                                      \
                    }                                                          \
                    blk = blk_row + bx;                                        \
                    inter = MODE == 2 ||                                       \
                            (ref != NULL && modes != NULL &&                   \
                             modes[blk] != 0);                                 \
                    pl = inter ? mc_row_plane(                                 \
                                     &mc_cache, ref, w, h, bx,                 \
                                     by, bx - tx0 / BLOCK_SIZE,                \
                                     mvs[blk * 2],                             \
                                     mvs[blk * 2 + 1], dom)                    \
                               : NULL;                                         \
                    if (inter)                                                 \
                        pc0 = pl + (lby + 2) * MC_PLANE_W +                    \
                              (int)(x - bx * BLOCK_SIZE) + 2;                  \
                }                                                              \
                if (IS_RGB) {                                                  \
                    cur3[0] = cp[0];                                           \
                    cur3[1] = cp[1];                                           \
                    cur3[2] = cp[2];                                           \
                } else {                                                       \
                    cur3[0] = tp[0];                                           \
                    cur3[1] = tp[1];                                           \
                    cur3[2] = tp[2];                                           \
                }                                                              \
                if (inter) {                                                   \
                    for (ch = 0; ch < 3; ch++) {                               \
                        const int16_t *pc =                                    \
                            pc0 + ch * (MC_PLANE_H * MC_PLANE_W);              \
                        int nb0 = pc[-1], nb1 = pc[-MC_PLANE_W];               \
                        int nb2 = pc[-MC_PLANE_W - 1];                         \
                        int nb3 = pc[-MC_PLANE_W + 1];                         \
                        int nb4 = pc[-2];                                      \
                        int nb5 = pc[-2 * MC_PLANE_W];                         \
                        int nb6 = pc[-2 * MC_PLANE_W + 1];                     \
                        int act = abs(nb0 - nb4) +                             \
                                  abs(nb1 - nb2) +                             \
                                  abs(nb1 - nb3) +                             \
                                  abs(nb0 - nb2) +                             \
                                  abs(nb1 - nb5) +                             \
                                  abs(nb3 - nb6);                              \
                        int r = cur3[ch] - pc[0];                              \
                        uint32_t sym = zigzag(r);                              \
                        uint32_t ctx =                                         \
                            222 +                                              \
                            (((act > 32) * 3 + ch) * 2 +                       \
                             prev_nz);                                         \
                        *pp++ = sym | (ctx << 16);                             \
                        if (HIST) {                                            \
                            int sampled = (HIST & 4) &&                        \
                                (((size_t)(pp - packed) & 15) == 0);           \
                            if (HIST & 1)                                      \
                                counts[(ctx << 10) | sym]++;                   \
                            else if (HIST == 6 && sampled)                     \
                                *sp++ = sym | (ctx << 16);                     \
                            if ((HIST & 2) || (HIST == 5 && sampled)) {        \
                                int mn2 = nb0 < nb1 ? nb0 : nb1;               \
                                int mx2 = nb0 < nb1 ? nb1 : nb0;               \
                                int auxbase =                                  \
                                    gap_ctx(act) |                             \
                                    (((nb2 < mx2) * (1 + (nb2 > mn2)))         \
                                     << 2) |                                   \
                                    ((nb1 < nb2) << 4) |                       \
                                    ((nb2 < nb0) << 5) |                       \
                                    ((nb0 == nb2) << 6) |                      \
                                    ((act > 32) << 7);                         \
                                uint32_t dummy_aux;                            \
                                new_mode_emit(                                 \
                                    sym, ctx, auxbase, ch, 1, prev_nz,         \
                                    HIST == 5 ? (lx > 0 &&                     \
                                        (pp[-4] & 0xffffu) == 0) : wz[ch],     \
                                    HIST == 5 ? (ly > 0 &&                     \
                                        (pp[-1 - (ptrdiff_t)tw * 3] &          \
                                            0xffffu) == 0) : pz[ch],           \
                                    HIST == 5 ? (ly > 1 &&                     \
                                        (pp[-1 - (ptrdiff_t)tw * 6] &          \
                                            0xffffu) == 0) : pz2[ch],          \
                                    HIST == 5 ? (lx + 1 < tw && ly > 0 &&      \
                                        (pp[2 - (ptrdiff_t)tw * 3] &           \
                                            0xffffu) == 0)                     \
                                        : (lx + 1 < tw ? pz[3 + ch] : 0),      \
                                    HIST == 5 ? (lx > 1 &&                     \
                                        (pp[-7] & 0xffffu) == 0) : wwz[ch],    \
                                    HIST == 5 ? (lx > 0 && ly > 0 &&           \
                                        (pp[-4 - (ptrdiff_t)tw * 3] &          \
                                            0xffffu) == 0) : pnz[ch],          \
                                    HIST == 5 ? (int)(((pp[-2] & 0xffffu) + 1) >> 1)\
                                    : prev_mag,                                \
                                    HIST == 5 ? ((pp[-2] & 0xffffu) == 0 ? 0   \
                                    : (pp[-2] & 1u) ? 2 : 1)                   \
                                    : prev_sign3,                      \
                                    ch == 0 ? 0 : HIST == 5 ?            \
                                        ((pp[-1 - (ptrdiff_t)ch] &      \
                                              0xffffu) == 0            \
                                             ? 0                        \
                                             : (pp[-1 - (ptrdiff_t)ch] & \
                                                1u)                     \
                                                   ? 2                  \
                                                   : 1)                 \
                                        : ch == 1 ? prev_sign3          \
                                                  : prev2_sign3,        \
                                    lx > 0 ? (MODE == 1                   \
                                        ? wmag7_of_sym(pp[-4] & 0xffffu)  \
                                        : wmag7_class((int)(              \
                                              ((pp[-4] & 0xffffu) + 1)    \
                                              >> 1)))                     \
                                           : 0,                           \
                                    lx > 0 && (pp[-4] & 0xffffu) != 0     \
                                        ? 1 + (int)(pp[-4] & 1u)          \
                                        : 0,                              \
                                    (HIST & 2) ? pm3r[ch]                     \
                                    : ly > 0 ? mag3_of_sym(                    \
                                        pp[-1 - (ptrdiff_t)tw * 3] &           \
                                        0xffffu)                               \
                                           : 0,                                \
                                    (HIST & 2) ? pps3r[ch]                    \
                                    : ly > 1 ? sign3_of_sym(                   \
                                        pp[-1 - (ptrdiff_t)tw * 6] &           \
                                        0xffffu)                               \
                                           : 0,                                \
                                    (int)((x + y) & 1u),                       \
                                    (HIST & 2) ? pm5r[ch] : 0,                \
                                    (HIST & 2) && lx + 1 < tw                 \
                                        ? pm5r[3 + ch] : 0,                    \
                                    (HIST & 2) && lx > 1                       \
                                        ? (pp[-7] & 0xffffu) != 0              \
                                        : 0,                                   \
                                    (HIST & 2) && lx > 0 && ly > 0             \
                                        ? (pp[-4 - (ptrdiff_t)tw * 3] &        \
                                           0xffffu) != 0                       \
                                        : 0,                                   \
                                    lx > 1 && (pp[-7] & 0xffffu) != 0          \
                                        ? 1 + (int)(pp[-7] & 1u) : 0,          \
                                    (HIST & 2) ? ap                            \
                                        : HIST == 5 ? sp + 1 : &dummy_aux,     \
                                    (HIST & 2) ? newcounts : NULL,       \
                                    MODE == 1,                           \
                                    (HIST & 2) ? fp : NULL, uni);        \
                                if (HIST & 2) {                                \
                                    ap++;                                      \
                                    fp++;                                      \
                                }                                              \
                                else if (HIST == 5) {                          \
                                    sp[0] = sym | (ctx << 16);                 \
                                    sp += 2;                                   \
                                }                                              \
                            }                                                  \
                        }                                                      \
                        prev_nz = sym != 0;                                    \
                        if (HIST & 2) {                                        \
                            prev_mag = (int)((sym + 1) >> 1);                  \
                            prev2_sign3 = prev_sign3;                          \
                            prev_sign3 = sym == 0 ? 0                          \
                                : (sym & 1u) ? 2 : 1;                          \
                        }                                                      \
                        if (HIST & 2) {                         \
                            wwz[ch] = wz[ch];                                  \
                            wz[ch] = sym == 0;                                 \
                            pnz[ch] = pz[ch];                                  \
                            *cz++ = (uint8_t)(sym == 0);                       \
                            cm3r[ch] = (uint8_t)mag3_of_sym(sym);              \
                            cs3r[ch] = (uint8_t)sign3_of_sym(sym);             \
                            cm5r[ch] = (uint8_t)mag5_of_sym(sym);              \
                        }                                                      \
                    }                                                          \
                    pc0++;                                                     \
                } else {                                                       \
                    int loc_pred[3], loc_k[3];                       \
                    int loc_ctxbase[3], loc_ctxstep[3];              \
                    int loc_auxbase[3];                              \
                    const int *pred3, *k3;                           \
                    const int *ctxbase3, *ctxstep3, *auxbase3;       \
                    /* Penta/pair prediction writes straight      \
                     * into the pair buffers and the channel     \
                     * loop indexes them at pair_pos: the        \
                     * former per-pixel copy of 15 ints into     \
                     * pred3/k3/... locals (plus the 60-int      \
                     * staging copy on penta pixels) is gone.    \
                     * Same values at the same offsets. */       \
                    if (have_pair) {                                 \
                        pred3 = pair_pred + pair_pos;                \
                        k3 = pair_k + pair_pos;                      \
                        ctxbase3 = pair_ctxbase + pair_pos;          \
                        ctxstep3 = pair_ctxstep + pair_pos;          \
                        auxbase3 = pair_auxbase + pair_pos;          \
                        pair_pos += 3;                               \
                        have_pair--;                                 \
                    } else if (use_avx2 && !IS_RGB && row_interior && \
                               lx >= 2 && lx + 5 < tw &&             \
                               (MODE == 1 || lx + 4 < run_end)) {    \
                        intra_pred3_i16_avx2_penta(                  \
                            tp, (size_t)tw * 3, pair_pred, pair_k,   \
                            pair_ctxbase, pair_ctxstep,              \
                            pair_auxbase);                           \
                        pred3 = pair_pred;                           \
                        k3 = pair_k;                                 \
                        ctxbase3 = pair_ctxbase;                     \
                        ctxstep3 = pair_ctxstep;                     \
                        auxbase3 = pair_auxbase;                     \
                        pair_pos = 3;                                \
                        have_pair = 4;                               \
                    } else if (ZVX_PAIR_PRED && row_interior &&      \
                               lx >= 2 && lx + 2 < tw &&             \
                               (MODE == 1 || lx + 1 < run_end) &&    \
                               (!IS_RGB || y + 1 < h)) {             \
                        if (IS_RGB)                                  \
                            intra_pred3_u8_sse_pair(                 \
                                cp, (size_t)w * 3, b01, pair_pred,   \
                                pair_k, pair_ctxbase,                \
                                pair_ctxstep, pair_auxbase);         \
                        else                                         \
                            intra_pred3_i16_sse_pair(                \
                                tp, (size_t)tw * 3, pair_pred,       \
                                pair_k, pair_ctxbase,                \
                                pair_ctxstep, pair_auxbase);         \
                        pred3 = pair_pred;                           \
                        k3 = pair_k;                                 \
                        ctxbase3 = pair_ctxbase;                     \
                        ctxstep3 = pair_ctxstep;                     \
                        auxbase3 = pair_auxbase;                     \
                        pair_pos = 3;                                \
                        have_pair = 1;                               \
                    } else if (row_interior && lx >= 2 && lx + 1 < tw) { \
                        if (IS_RGB)                                  \
                            intra_pred3_u8(cp, (size_t)w * 3, 1,    \
                                           y + 1 < h, b01, loc_pred, \
                                           loc_k, loc_ctxbase,       \
                                           loc_ctxstep,              \
                                           loc_auxbase);             \
                        else                                         \
                            intra_pred3_i16(tp, (size_t)tw * 3,     \
                                            1, loc_pred, loc_k,      \
                                            loc_ctxbase,             \
                                            loc_ctxstep,             \
                                            loc_auxbase);            \
                        pred3 = loc_pred;                            \
                        k3 = loc_k;                                  \
                        ctxbase3 = loc_ctxbase;                      \
                        ctxstep3 = loc_ctxstep;                      \
                        auxbase3 = loc_auxbase;                      \
                    } else {                                         \
                        int nb[7][3];                                \
                        if (IS_RGB)                                  \
                            intra_neighbors3(rgb, w, x, y, lx,       \
                                             ly, tw, th, nb,         \
                                             edge_variant);          \
                        else                                         \
                            intra_neighbors3_t(tcur, lx, ly, tw,    \
                                               th, nb, edge_variant); \
                        intra_pred3(nb, 1, IS_RGB, b01, loc_pred,    \
                                    loc_k, loc_ctxbase,              \
                                    loc_ctxstep, loc_auxbase);       \
                        pred3 = loc_pred;                            \
                        k3 = loc_k;                                  \
                        ctxbase3 = loc_ctxbase;                      \
                        ctxstep3 = loc_ctxstep;                      \
                        auxbase3 = loc_auxbase;                      \
                    }                                                \
                    { int xprev_r = 0;                                         \
                    for (ch = 0; ch < 3; ch++) {                               \
                        int r0 = cur3[ch] - pred3[ch];                         \
                        int msk = mode_shift_ctx(k3[ch], auxbase3[ch],         \
                                                 IS_RGB, MODE == 1);           \
                        int shift = mode_shift_get(&ms, msk);                  \
                        int r = mode_shift_clamps_lo(                          \
                                    pred3[ch], shift, lo3[ch])                 \
                                    ? r0                                       \
                                    : r0 - shift;                              \
                        if (ch == 2 && dom == DOM_YLIFT)                       \
                            r -= cross_term(xprev_r);                          \
                        xprev_r = r; /* true r1 for the cross term */          \
                        uint32_t sym =                                         \
                            zigzag(resid_wrap(r, IS_RGB ? 255 : 510));         \
                        uint32_t ctx =                                         \
                            (uint32_t)(ctxbase3[ch] +                          \
                                       prev_nz *                               \
                                           ctxstep3[ch]);                      \
                        *pp++ = sym | (ctx << 16);                             \
                        if (HIST) {                                            \
                            int sampled = (HIST & 4) &&                        \
                                (((size_t)(pp - packed) & 15) == 0);           \
                            if (HIST & 1)                                      \
                                counts[(ctx << 10) | sym]++;                   \
                            else if (HIST == 6 && sampled)                     \
                                *sp++ = sym | (ctx << 16);                     \
                            if ((HIST & 2) || (HIST == 5 && sampled)) {        \
                                uint32_t dummy_aux;                            \
                                new_mode_emit(                                 \
                                    sym, ctx, auxbase3[ch], ch, 0,             \
                                    prev_nz,                                   \
                                    HIST == 5 ? (lx > 0 &&                     \
                                        (pp[-4] & 0xffffu) == 0) : wz[ch],     \
                                    HIST == 5 ? (ly > 0 &&                     \
                                        (pp[-1 - (ptrdiff_t)tw * 3] &          \
                                            0xffffu) == 0) : pz[ch],           \
                                    HIST == 5 ? (ly > 1 &&                     \
                                        (pp[-1 - (ptrdiff_t)tw * 6] &          \
                                            0xffffu) == 0) : pz2[ch],          \
                                    HIST == 5 ? (lx + 1 < tw && ly > 0 &&      \
                                        (pp[2 - (ptrdiff_t)tw * 3] &           \
                                            0xffffu) == 0)                     \
                                        : (lx + 1 < tw ? pz[3 + ch] : 0),      \
                                    HIST == 5 ? (lx > 1 &&                     \
                                        (pp[-7] & 0xffffu) == 0) : wwz[ch],    \
                                    HIST == 5 ? (lx > 0 && ly > 0 &&           \
                                        (pp[-4 - (ptrdiff_t)tw * 3] &          \
                                            0xffffu) == 0) : pnz[ch],          \
                                    HIST == 5 ? (int)(((pp[-2] & 0xffffu) + 1) >> 1)\
                                    : prev_mag,                                \
                                    HIST == 5 ? ((pp[-2] & 0xffffu) == 0 ? 0   \
                                    : (pp[-2] & 1u) ? 2 : 1)                   \
                                    : prev_sign3,                      \
                                    ch == 0 ? 0 : HIST == 5 ?            \
                                        ((pp[-1 - (ptrdiff_t)ch] &      \
                                              0xffffu) == 0            \
                                             ? 0                        \
                                             : (pp[-1 - (ptrdiff_t)ch] & \
                                                1u)                     \
                                                   ? 2                  \
                                                   : 1)                 \
                                        : ch == 1 ? prev_sign3          \
                                                  : prev2_sign3,        \
                                    lx > 0 ? (MODE == 1                   \
                                        ? wmag7_of_sym(pp[-4] & 0xffffu)  \
                                        : wmag7_class((int)(              \
                                              ((pp[-4] & 0xffffu) + 1)    \
                                              >> 1)))                     \
                                           : 0,                           \
                                    lx > 0 && (pp[-4] & 0xffffu) != 0     \
                                        ? 1 + (int)(pp[-4] & 1u)          \
                                        : 0,                              \
                                    (HIST & 2) ? pm3r[ch]                     \
                                    : ly > 0 ? mag3_of_sym(                    \
                                        pp[-1 - (ptrdiff_t)tw * 3] &           \
                                        0xffffu)                               \
                                           : 0,                                \
                                    (HIST & 2) ? pps3r[ch]                    \
                                    : ly > 1 ? sign3_of_sym(                   \
                                        pp[-1 - (ptrdiff_t)tw * 6] &           \
                                        0xffffu)                               \
                                           : 0,                                \
                                    (int)((x + y) & 1u),                       \
                                    (HIST & 2) ? pm5r[ch] : 0,                \
                                    (HIST & 2) && lx + 1 < tw                 \
                                        ? pm5r[3 + ch] : 0,                    \
                                    (HIST & 2) && lx > 1                       \
                                        ? (pp[-7] & 0xffffu) != 0              \
                                        : 0,                                   \
                                    (HIST & 2) && lx > 0 && ly > 0             \
                                        ? (pp[-4 - (ptrdiff_t)tw * 3] &        \
                                           0xffffu) != 0                       \
                                        : 0,                                   \
                                    lx > 1 && (pp[-7] & 0xffffu) != 0          \
                                        ? 1 + (int)(pp[-7] & 1u) : 0,          \
                                    (HIST & 2) ? ap                            \
                                        : HIST == 5 ? sp + 1 : &dummy_aux,     \
                                    (HIST & 2) ? newcounts : NULL,       \
                                    MODE == 1,                           \
                                    (HIST & 2) ? fp : NULL, uni);        \
                                if (HIST & 2) {                                \
                                    ap++;                                      \
                                    fp++;                                      \
                                }                                              \
                                else if (HIST == 5) {                          \
                                    sp[0] = sym | (ctx << 16);                 \
                                    sp += 2;                                   \
                                }                                              \
                            }                                                  \
                        }                                                      \
                        prev_nz = sym != 0;                                    \
                        if (HIST & 2) {                                        \
                            prev_mag = (int)((sym + 1) >> 1);                  \
                            prev2_sign3 = prev_sign3;                          \
                            prev_sign3 = sym == 0 ? 0                          \
                                : (sym & 1u) ? 2 : 1;                          \
                        }                                                      \
                        if (HIST & 2) {                         \
                            wwz[ch] = wz[ch];                                  \
                            wz[ch] = sym == 0;                                 \
                            pnz[ch] = pz[ch];                                  \
                            *cz++ = (uint8_t)(sym == 0);                       \
                            cm3r[ch] = (uint8_t)mag3_of_sym(sym);              \
                            cs3r[ch] = (uint8_t)sign3_of_sym(sym);             \
                            cm5r[ch] = (uint8_t)mag5_of_sym(sym);              \
                        }                                                      \
                        mode_shift_update(&ms, msk, r0);                       \
                    } }                                                        \
                }                                                              \
                pz += 3;                                                       \
                pz2 += 3;                                                      \
                pm3r += 3;                                                     \
                pps3r += 3;                                                    \
                cm3r += 3;                                                     \
                cs3r += 3;                                                     \
                pm5r += 3;                                                     \
                cm5r += 3;                                                     \
                cp += 3;                                                       \
                if (!IS_RGB)                                                   \
                    tp += 3;                                                   \
            }                                                                  \
            if (HIST & 2) {                                     \
                /* Rotate the three zero rows instead of       \
                 * copying them (v0.30): curzero is fully      \
                 * rewritten every row, prev/prevprev start    \
                 * zeroed, so rotation yields identical rows. */ \
                uint8_t *rot = prevprevzero;                           \
                prevprevzero = prevzero;                               \
                prevzero = curzero;                                    \
                curzero = rot;                                         \
                rot = prevmag3;                                        \
                prevmag3 = curmag3;                                    \
                curmag3 = rot;                                         \
                rot = prevprevsign3;                                   \
                prevprevsign3 = prevsign3;                             \
                prevsign3 = cursign3;                                  \
                cursign3 = rot;                                        \
                rot = prevmag5;                                                \
                prevmag5 = curmag5;                                            \
                curmag5 = rot;                                                 \
            }                                                                  \
        }                                                                      \
    }                                                                          \

#define TILE_RESIDUALS_SET(BASE, IS_RGB, HIST)                         \
    TILE_RESIDUALS_IMPL(BASE, IS_RGB, HIST, 0)                         \
    TILE_RESIDUALS_IMPL(BASE##_intra, IS_RGB, HIST, 1)                 \
    TILE_RESIDUALS_IMPL(BASE##_inter, IS_RGB, HIST, 2)
TILE_RESIDUALS_SET(tile_residuals_rgb_counts, 1, 3)
TILE_RESIDUALS_SET(tile_residuals_rgb_old, 1, 1)
TILE_RESIDUALS_SET(tile_residuals_rgb_new, 1, 2)
TILE_RESIDUALS_SET(tile_residuals_rgb_oldchk, 1, 5)
TILE_RESIDUALS_SET(tile_residuals_rgb_newchk, 1, 6)
TILE_RESIDUALS_SET(tile_residuals_rgb, 1, 0)
TILE_RESIDUALS_SET(tile_residuals_dom_counts, 0, 3)
TILE_RESIDUALS_SET(tile_residuals_dom_old, 0, 1)
TILE_RESIDUALS_SET(tile_residuals_dom_new, 0, 2)
TILE_RESIDUALS_SET(tile_residuals_dom_oldchk, 0, 5)
TILE_RESIDUALS_SET(tile_residuals_dom_newchk, 0, 6)
TILE_RESIDUALS_SET(tile_residuals_dom, 0, 0)
#undef TILE_RESIDUALS_SET

/* v0.47: TILE_RESIDUALS_IMPL kept defined for the EOF
 * AVX2 intra clones; undef'd there. */

/* Tile mode mix for the encode dispatch (v0.23, mirroring
 * the v0.22 decode dispatch): 1 = all intra blocks (also
 * keyframes), 2 = all inter, 0 = mixed. One scan of the
 * tile's blocks (at most 32x32), shared by gate_sample and
 * tile_residuals via tile_phase_a2. */
static int tile_mode_of(const uint8_t *ref, const uint8_t *modes,
                        uint32_t w, uint32_t tx0, uint32_t ty0,
                        uint32_t tw, uint32_t th)
{
    uint32_t bw, bx0, bx1, by0, by1, bx, by;
    int any_inter = 0, any_intra = 0;
    if (ref == NULL || modes == NULL)
        return 1;
    bw = (w + BLOCK_SIZE - 1) / BLOCK_SIZE;
    bx0 = tx0 / BLOCK_SIZE;
    bx1 = (tx0 + tw - 1) / BLOCK_SIZE;
    by0 = ty0 / BLOCK_SIZE;
    by1 = (ty0 + th - 1) / BLOCK_SIZE;
    for (by = by0; by <= by1; by++)
        for (bx = bx0; bx <= bx1; bx++) {
            if (modes[(size_t)by * bw + bx] != 0)
                any_inter = 1;
            else
                any_intra = 1;
        }
    return !any_inter ? 1 : !any_intra ? 2 : 0;
}

#if ZVX_HAVE_AVX2_RT
/* v0.47 encode speed: AVX2 clones of the all-intra dom
 * tile_residuals instantiations (HIST 6 newchk = footage
 * phase A2, 3 counts, 2 new), defined at EOF so no
 * existing loop layout shifts. Same macro body:
 * byte-identical packed/aux/feat/histograms. */
static void tile_residuals_dom_newchk_intra_avx2(const uint8_t *, const uint8_t *, const int16_t *, int,
    const uint8_t *, const int16_t *, uint32_t, uint32_t,
    uint32_t, uint32_t, uint32_t, uint32_t, uint32_t *,
    uint32_t *, uint32_t *, uint32_t *, uint16_t *, int,
    int, int);
static void tile_residuals_dom_counts_intra_avx2(const uint8_t *, const uint8_t *, const int16_t *, int,
    const uint8_t *, const int16_t *, uint32_t, uint32_t,
    uint32_t, uint32_t, uint32_t, uint32_t, uint32_t *,
    uint32_t *, uint32_t *, uint32_t *, uint16_t *, int,
    int, int);
static void tile_residuals_dom_new_intra_avx2(const uint8_t *, const uint8_t *, const int16_t *, int,
    const uint8_t *, const int16_t *, uint32_t, uint32_t,
    uint32_t, uint32_t, uint32_t, uint32_t, uint32_t *,
    uint32_t *, uint32_t *, uint32_t *, uint16_t *, int,
    int, int);
#endif

static void tile_residuals(const uint8_t *rgb, const uint8_t *ref,
                           const int16_t *tcur, int dom,
                           const uint8_t *modes, const int16_t *mvs,
                           uint32_t w, uint32_t h,
                           uint32_t tx0, uint32_t ty0,
                           uint32_t tw, uint32_t th,
                           uint32_t *packed, uint32_t *counts,
                           uint32_t *aux, uint32_t *newcounts,
                           uint16_t *feat, int mode, int hist,
                           int edge_variant, int uni, int b01)
{
#define TR_CALL(BASE)                                                  \
    do {                                                               \
        if (mode == 1)                                                 \
            BASE##_intra(rgb, ref, tcur, dom, modes, mvs, w, h,        \
                         tx0, ty0, tw, th, packed, counts, aux, newcounts, feat, edge_variant, uni, b01);       \
        else if (mode == 2)                                            \
            BASE##_inter(rgb, ref, tcur, dom, modes, mvs, w, h,        \
                         tx0, ty0, tw, th, packed, counts, aux, newcounts, feat, edge_variant, uni, b01);       \
        else                                                           \
            BASE(rgb, ref, tcur, dom, modes, mvs, w, h, tx0, ty0,      \
                 tw, th, packed, counts, aux, newcounts, feat,         \
                 edge_variant, uni, b01);                    \
    } while (0)
    if (dom == DOM_RGB) {
        switch (hist) {
        case 3: TR_CALL(tile_residuals_rgb_counts); break;
        case 1: TR_CALL(tile_residuals_rgb_old); break;
        case 2: TR_CALL(tile_residuals_rgb_new); break;
        case 5: TR_CALL(tile_residuals_rgb_oldchk); break;
        case 6: TR_CALL(tile_residuals_rgb_newchk); break;
        default: TR_CALL(tile_residuals_rgb); break;
        }
    } else {
#if ZVX_HAVE_AVX2_RT
        if (mode == 1 && zvx_cpu_avx2() &&
            (size_t)tw * th >= 100000 &&
            (hist == 6 || hist == 3 || hist == 2)) {
            if (hist == 6)
                tile_residuals_dom_newchk_intra_avx2(rgb, ref, tcur, dom, modes, mvs, w, h, tx0, ty0,
                 tw, th, packed, counts, aux, newcounts,
                 feat, edge_variant, uni, b01);
            else if (hist == 3)
                tile_residuals_dom_counts_intra_avx2(rgb, ref, tcur, dom, modes, mvs, w, h, tx0, ty0,
                 tw, th, packed, counts, aux, newcounts,
                 feat, edge_variant, uni, b01);
            else
                tile_residuals_dom_new_intra_avx2(rgb, ref, tcur, dom, modes, mvs, w, h, tx0, ty0,
                 tw, th, packed, counts, aux, newcounts,
                 feat, edge_variant, uni, b01);
        } else
#endif
        switch (hist) {
        case 3: TR_CALL(tile_residuals_dom_counts); break;
        case 1: TR_CALL(tile_residuals_dom_old); break;
        case 2: TR_CALL(tile_residuals_dom_new); break;
        case 5: TR_CALL(tile_residuals_dom_oldchk); break;
        case 6: TR_CALL(tile_residuals_dom_newchk); break;
        default: TR_CALL(tile_residuals_dom); break;
        }
    }
#undef TR_CALL
}

/* ------------------------------------------------------------------ */
/* Exact costing, transform gate, tile encode phases.                 */
/*                                                                    */
/* Costs are integers in units of 1/65536 bit: bits[f] is             */
/* round((12 - log2 f) * 65536) for a normalized frequency f, so a    */
/* quantized cross-entropy sum is exact to well under a byte per      */
/* tile and comparisons are deterministic for any thread count.       */
/* ------------------------------------------------------------------ */

#define COST_SCALE 65536u

/* Exact cost of counts[nctx][stride] over nsyms symbols:
 * quantized cross-entropy under the chosen frequencies, plus
 * the exact table bytes (order-2 freq Exp-Golomb; an empty
 * context costs its 1-byte zero count). This is the
 * proto-v018 cost_counts definition with the v0.26 table
 * coding and frequency allocation: per context the encoder
 * takes min(normalize, freq-opt), where freq-opt starts
 * from the normalized row and hill-climbs unit swaps
 * (decrement one symbol, increment another) on the
 * objective qent + table EG bits -- the marginal-gain
 * allocation of v026-size, made local so encode time does
 * not blow up (the exact greedy is ~4096 heap steps per
 * context; from the normalized start the improving swaps
 * are few). Binary contexts (nsyms == 2, the flag/sign
 * tables) get an exact candidate search instead: table
 * bytes are constant between Exp-Golomb boundaries and the
 * cross-entropy is convex in the split, so the optimum is
 * at the proportional split or a boundary. When freq_out is
 * non-NULL it receives the chosen frequencies at stride
 * nsyms. qent_out / table_out (either may be NULL) receive
 * the two cost parts separately (the mode choice needs the
 * table part on its own: tables are only written for
 * transforms with a coded tile). Returns UINT64_MAX on
 * normalization failure (cannot happen for nsyms <= 1021).
 * When derive60 is non-NULL (only for the 234-context pooled
 * costing, stride 1024, with ctxmap the 234 -> 60 map) the
 * 60-context counts are accumulated into the caller-zeroed
 * derive60[60][stride 1024] during the present-symbol scan. */

/* Present-symbol scan (v0.30): fill present[] with the
 * ascending indices of nonzero counts and optionally sum
 * them. The context count rows this runs on are mostly
 * zeros (234 contexts x up to 1021 symbols, sampled or
 * pooled), so SSE2 zero-block skipping (16 counts per
 * test) replaces the per-symbol branch; present order and
 * the integer total are identical to the scalar scan.
 * Small rows (binary/magnitude contexts) keep the scalar
 * loop. */
/* cost_dbits[qs][f] = cost_bits[f << qs] -
 * cost_bits[(f + 1) << qs] for f >= 1 with
 * (f + 1) << qs <= 4096, built in tables_init. The
 * freq-opt gain/loss marginals read one difference
 * instead of two cost_bits entries and a subtraction;
 * values are exactly the differences the marginal
 * formulas computed. exact_cost_counts is only ever
 * called with bits == cost_bits. */
static int32_t cost_dbits[8][4097];

#if ZVX_HAVE_AVX2_RT
/* AVX2 present scan (v0.45 encode speed): 32 counts per
 * zero test instead of 16; present order and total are
 * identical to the SSE2 scan below. */
static __attribute__((target("avx2"))) int
present_scan_avx2(const uint32_t *cc, int nsyms,
                  uint16_t *present, uint64_t *total_out)
{
    int npresent = 0, s2 = 0;
    uint64_t total = 0;
    __m256i zero = _mm256_setzero_si256();
    for (; s2 + 32 <= nsyms; s2 += 32) {
        int m = _mm256_movemask_epi8(_mm256_cmpeq_epi32(
                    _mm256_loadu_si256(
                        (const __m256i *)(cc + s2)),
                    zero)) &
                _mm256_movemask_epi8(_mm256_cmpeq_epi32(
                    _mm256_loadu_si256(
                        (const __m256i *)(cc + s2 + 8)),
                    zero)) &
                _mm256_movemask_epi8(_mm256_cmpeq_epi32(
                    _mm256_loadu_si256(
                        (const __m256i *)(cc + s2 + 16)),
                    zero)) &
                _mm256_movemask_epi8(_mm256_cmpeq_epi32(
                    _mm256_loadu_si256(
                        (const __m256i *)(cc + s2 + 24)),
                    zero));
        int j;
        if (m == -1)
            continue;
        for (j = 0; j < 32; j++) {
            uint32_t v = cc[s2 + j];
            present[npresent] = (uint16_t)(s2 + j);
            npresent += v != 0;
            total += v;
        }
    }
    for (; s2 < nsyms; s2++) {
        uint32_t v = cc[s2];
        present[npresent] = (uint16_t)s2;
        npresent += v != 0;
        total += v;
    }
    if (total_out != NULL)
        *total_out = total;
    return npresent;
}
#endif

#if ZVX_HAVE_AVX2_RT
static int present_scan_avx512(const uint32_t *, int,
                               uint16_t *, uint64_t *);
#endif
static int present_scan(const uint32_t *cc, int nsyms,
                        uint16_t *present, uint64_t *total_out)
{
#if ZVX_HAVE_AVX2_RT
    if (nsyms >= 32 && zvx_cpu_avx512_enc())
        return present_scan_avx512(cc, nsyms, present,
                                   total_out);
    if (nsyms >= 32 && zvx_cpu_avx2())
        return present_scan_avx2(cc, nsyms, present,
                                 total_out);
#endif
    int npresent = 0, s2 = 0;
    uint64_t total = 0;
    if (nsyms == 9) {
        /* Magnitude rows: unrolled branchless scan, same
         * present order and total. */
        int j;
        for (j = 0; j < 9; j++) {
            uint32_t v = cc[j];
            present[npresent] = (uint16_t)j;
            npresent += v != 0;
            total += v;
        }
        if (total_out != NULL)
            *total_out = total;
        return npresent;
    }
#if defined(__SSE2__)
    if (nsyms >= 32) {
        __m128i zero = _mm_setzero_si128();
        for (; s2 + 16 <= nsyms; s2 += 16) {
            int m0 = _mm_movemask_epi8(_mm_cmpeq_epi32(
                _mm_loadu_si128((const __m128i *)(cc + s2)),
                zero));
            int m1 = _mm_movemask_epi8(_mm_cmpeq_epi32(
                _mm_loadu_si128((const __m128i *)(cc + s2 + 4)),
                zero));
            int m2 = _mm_movemask_epi8(_mm_cmpeq_epi32(
                _mm_loadu_si128((const __m128i *)(cc + s2 + 8)),
                zero));
            int m3 = _mm_movemask_epi8(_mm_cmpeq_epi32(
                _mm_loadu_si128((const __m128i *)(cc + s2 + 12)),
                zero));
            int j;
            if ((m0 & m1 & m2 & m3) == 0xffff)
                continue;
            for (j = 0; j < 16; j++) {
                uint32_t v = cc[s2 + j];
                present[npresent] = (uint16_t)(s2 + j);
                npresent += v != 0;
                total += v;
            }
        }
    }
#endif
    for (; s2 < nsyms; s2++) {
        uint32_t v = cc[s2];
        present[npresent] = (uint16_t)s2;
        npresent += v != 0;
        total += v;
    }
    if (total_out != NULL)
        *total_out = total;
    return npresent;
}

/* Next present binary row at or after pos in rows[nrows][2],
 * or nrows if none (v0.46 encode speed): the extended flag/
 * sign union arrays are mostly empty rows, so derive/qent
 * scans skip 16-row zero blocks with SIMD instead of walking
 * every row. Present rows are visited in the same ascending
 * order, so every integer sum is identical. */
#if ZVX_HAVE_AVX2_RT
static __attribute__((target("avx2"))) int
next_present_row_avx2(const uint32_t *rows, int nrows, int pos)
{
        __m256i zero = _mm256_setzero_si256();
        while (pos + 16 <= nrows) {
            const uint32_t *r = rows + (size_t)pos * 2;
            int m = _mm256_movemask_epi8(_mm256_cmpeq_epi32(
                        _mm256_loadu_si256(
                            (const __m256i *)r),
                        zero)) &
                    _mm256_movemask_epi8(_mm256_cmpeq_epi32(
                        _mm256_loadu_si256(
                            (const __m256i *)(r + 8)),
                        zero)) &
                    _mm256_movemask_epi8(_mm256_cmpeq_epi32(
                        _mm256_loadu_si256(
                            (const __m256i *)(r + 16)),
                        zero)) &
                    _mm256_movemask_epi8(_mm256_cmpeq_epi32(
                        _mm256_loadu_si256(
                            (const __m256i *)(r + 24)),
                        zero));
            if (m == -1) {
                pos += 16;
                continue;
            }
            break;
        }
    while (pos < nrows &&
           (rows[(size_t)pos * 2] |
            rows[(size_t)pos * 2 + 1]) == 0)
        pos++;
    return pos;
}
#endif
#if ZVX_HAVE_AVX2_RT
static int next_present_row_avx512(const uint32_t *, int, int);
#endif
static inline int next_present_row(const uint32_t *rows,
                                   int nrows, int pos)
{
#if ZVX_HAVE_AVX2_RT
    if (zvx_cpu_avx512_enc())
        return next_present_row_avx512(rows, nrows, pos);
    if (zvx_cpu_avx2())
        return next_present_row_avx2(rows, nrows, pos);
#endif
    while (pos < nrows &&
           (rows[(size_t)pos * 2] |
            rows[(size_t)pos * 2 + 1]) == 0)
        pos++;
    return pos;
}

/* Exact floor(N / total) for N < 2^35 via one reciprocal
 * (v0.37 encode speed): with inv = floor((2^64 - 1) /
 * total), q = (N * inv) >> 64 satisfies q <= N / total
 * (inv <= 2^64 / total) and q > N / total - 1 - N / 2^64
 * (inv > 2^64 / total - 1), so q is the true quotient or
 * one below it; the single correction step makes it
 * exact. Replaces one u64 division per present symbol
 * (mag/tail/old-mode contexts) and per binary split with
 * one division per context plus a 64x64->128 multiply
 * per symbol. Quotients are identical to the division
 * form, so frequencies, costs and bytes are unchanged. */
static inline uint32_t div_recip(uint64_t n, uint32_t total,
                                 uint64_t inv)
{
#if defined(__SIZEOF_INT128__)
    uint64_t q = (uint64_t)(((unsigned __int128)n * inv) >> 64);
    if ((q + 1) * (uint64_t)total <= n)
        q++;
    return (uint32_t)q;
#else
    (void)inv;
    return (uint32_t)(n / total);
#endif
}

/* Scheme-costing abort state (v0.37 encode speed): a
 * scheme whose exact cost provably cannot win, and
 * cannot be selected for the quant pass, stops costing
 * early. Chunks of one scheme share partial_v /
 * partial_qent (exact integer sums over the disjoint
 * context subsets costed so far, in the winner-selection
 * units v: cost, or qent * 16 + table when sampled);
 * cap_best / cap_second / cap_best_sc are the stream's
 * best and second-best completed scheme values this
 * quant pass (best seeded from quant pass 0 in pass 1).
 * Completed-scheme values only move down as more schemes
 * complete, so a partial sum over the current second
 * proves the final value over the final second, and a
 * partial qent at or over the current best proves the
 * quant-selection qent test false; together the scheme
 * is neither winner nor quant-selected, exactly as the
 * full costing would find. In quant pass 1 the abort is
 * against the incumbent winner with the lexicographic
 * (scheme, quant) tie rule. Contexts are costed in
 * decreasing row-total order (the order array) so the
 * partial sums front-load; per-context frequencies and
 * integer sums are order-independent. Only single-
 * transform frames abort (the frame winner is then the
 * local winner); other callers pass NULL. */
typedef struct {
    _Atomic uint64_t partial_v;
    _Atomic uint64_t partial_qent;
    _Atomic int aborted;
    _Atomic uint64_t *cap_best;
    _Atomic uint64_t *cap_second;
    _Atomic int *cap_best_sc;
    int sc, qpass, sampled;
} cost_abort;
#define COST_ABORTED (UINT64_MAX - 1)

#if ZVX_HAVE_AVX2_RT
static uint64_t exact_cost_counts_avx2(const uint32_t *, int, int,
    int, const uint32_t *, uint16_t *, uint32_t *,
    const uint8_t *, uint64_t *, uint64_t *, int, int, int, int,
    const uint16_t *, cost_abort *);
#endif
static uint64_t exact_cost_counts_scalar(const uint32_t *counts, int nctx,
                                  int nsyms, int stride,
                                  const uint32_t *bits,
                                  uint16_t *freq_out,
                                  uint32_t *derive60,
                                  const uint8_t *ctxmap,
                                  uint64_t *qent_out,
                                  uint64_t *table_out,
                                  int set_kind, int eg_order,
                                  int count_order,
                                  int quant_shift,
                                  const uint16_t *order,
                                  cost_abort *ab)
{
    /* v19: quant_shift > 0 codes every frequency as a
     * multiple of 1 << quant_shift: the allocation below
     * works in divided units (budget psize = 4096 >>
     * quant_shift, eg_order already reduced by the shift),
     * qent prices the scaled frequencies bits[f <<
     * quant_shift], and freq_out receives the scaled
     * frequencies. At shift 0 every value is the v18 one.
     * v16: table cost is in BITS (packed table bitstream),
     * scaled by COST_SCALE like qent. eg_tab is the EGk(freq-1)
     * length table for this set's freq order (3, 4 or 8); the
     * last present symbol's freq is derived, so its EG term
     * is 0. v0.35 encode speed: the normalized row is built
     * locally (one u64 division per present symbol instead of
     * the rANS normalizer's __int128 reciprocal division per
     * context -- the quotients and the sum adjustment are
     * exactly zvx_rans_normalize_freq_present's), qent_norm
     * accumulates during that build, and the freq-opt
     * objective is tracked incrementally through the snap /
     * swap moves (exact integer deltas) instead of
     * re-summing qent and table bits over the present list
     * afterwards. Binary contexts take a dedicated path that
     * reuses the candidate search's proportional split as the
     * normalized row. Every cost, winner and frequency is
     * identical to the v0.34 computation. */
    const uint8_t *eg_tab = eg_order == 0 ? eg0_tab
                            : eg_order == 1 ? eg1_tab
                            : eg_order == 2 ? eg2_tab
                            : eg_order == 3 ? eg3_tab
                            : eg_order == 5 ? eg5_tab
                            : eg_order == 6 ? eg6_tab
                            : eg_order == 7 ? eg7_tab
                            : eg_order == 8 ? eg8_tab
                            : eg_order == 9 ? eg9_tab
                            : eg_order == 10 ? eg10_tab
                                             : eg4_tab;
    const int psize = 4096 >> quant_shift;
    uint64_t qent_tot = 0, table_tot = 0;
    int c, s;
    uint16_t freq_row[ZVX_SYMS_YCOCG];
    uint16_t opt_row[ZVX_SYMS_YCOCG];
    /* Boundary-snap candidate values (largest freq with a
     * given EGk length: (1<<k) * (2^(j+1) - 1)) with their
     * qent/table terms, built once per call. */
    int snap_vals_buf[12];
    const int *snap_vals = snap_vals_buf;
    int nsnap = 0;
    int snap_bits[12], snap_eg[12], vi;
    for (vi = 0; vi < 12; vi++) {
        int v = (1 << eg_order) * ((1 << (vi + 1)) - 1);
        if (v > psize)
            break;
        snap_vals_buf[nsnap++] = v;
    }
    for (vi = 0; vi < nsnap; vi++) {
        snap_bits[vi] = (int)bits[snap_vals[vi] << quant_shift];
        snap_eg[vi] = eg_tab[snap_vals[vi] - 1];
    }
    /* Binary-split boundary candidates (v0.37): the
     * Exp-Golomb boundary splits and their qent/table
     * terms depend only on psize/eg_order, not on the
     * context counts, so they are built once per call
     * instead of per binary context. Order is the
     * original per-context order (bi ascending: b - 1,
     * b, psize - b, psize - b + 1, then 1, psize / 2,
     * psize - 1), and the fstar +- 2 candidates are
     * still evaluated first, so strict-< tie behaviour
     * and the chosen split are identical. */
    int bcand[64], nbcand = 0;
    uint32_t bcand_b0[64], bcand_b1[64];
    uint64_t bcand_tab[64];
    /* v0.41 encode speed: bin_table_bits_q(f1, psize,
     * eg_order) via the EG length table for eg_order
     * (bin_eg_tab[v - 1] is egk_bits(v - 1, eg_order))
     * instead of the clz chain per candidate/context.
     * Same values; no per-call table build (that cost
     * more than it saved on small frames). */
    const uint8_t *bin_eg_tab =
        eg_order == 10 ? eg10_tab
        : eg_order == 9 ? eg9_tab
        : eg_order == 8 ? eg8_tab
        : eg_order == 7 ? eg7_tab
        : eg_order == 6 ? eg6_tab
        : eg_order == 5 ? eg5_tab
        : eg_order == 4 ? eg4_tab
        : eg_order == 3 ? eg3_tab
        : eg_order == 2 ? eg2_tab
        : eg_order == 1 ? eg1_tab
                        : eg0_tab;
#define BIN_TB_Q(f1)                                                    \
    ((f1) == 0 || (f1) == psize                                        \
         ? 2                                                            \
         : ((f1) == psize / 2 || (f1) == psize - psize / 2 ? 0 : 1) +   \
               1 +                                                      \
               bin_eg_tab[((f1) < psize - (f1) ? (f1)                   \
                                               : psize - (f1)) -        \
                          1])
    if (nsyms == 2) {
        int bi;
        for (bi = 0; bi < 12; bi++) {
            int b = (1 << eg_order) * ((1 << bi) - 1) + 1;
            if (b > psize / 2)
                break;
            bcand[nbcand++] = b - 1;
            bcand[nbcand++] = b;
            bcand[nbcand++] = psize - b;
            bcand[nbcand++] = psize - b + 1;
        }
        bcand[nbcand++] = 1;
        bcand[nbcand++] = psize / 2;
        bcand[nbcand++] = psize - 1;
        /* v0.43: drop duplicate candidates (first
         * occurrence kept, so strict-< tie behaviour is
         * unchanged; a duplicate evaluates to the same
         * cost and can never replace the incumbent). */
        {
            int w2 = 0, r2, k2;
            for (r2 = 0; r2 < nbcand; r2++) {
                for (k2 = 0; k2 < w2; k2++)
                    if (bcand[k2] == bcand[r2])
                        break;
                if (k2 == w2)
                    bcand[w2++] = bcand[r2];
            }
            nbcand = w2;
        }
        for (bi = 0; bi < nbcand; bi++) {
            int f1 = bcand[bi];
            if (f1 < 1 || f1 > psize - 1) {
                bcand_tab[bi] = UINT64_MAX;
                bcand_b0[bi] = bcand_b1[bi] = 0;
                continue;
            }
            bcand_b0[bi] = bits[(psize - f1) << quant_shift];
            bcand_b1[bi] = bits[f1 << quant_shift];
            bcand_tab[bi] =
                (uint64_t)bin_table_bits_q(f1, psize,
                                           eg_order) *
                COST_SCALE;
        }
    }

    uint64_t ab_last_qent = 0, ab_last_table = 0;
    {
    int pos;
    for (pos = 0; pos < nctx; pos++) {
        if (ab != NULL && (pos & 31) == 0) {
            uint64_t dq = qent_tot - ab_last_qent;
            uint64_t dt = table_tot - ab_last_table;
            uint64_t pv, pq, best, second;
            int do_abort = 0;
            ab_last_qent = qent_tot;
            ab_last_table = table_tot;
            pv = atomic_fetch_add_explicit(
                     &ab->partial_v,
                     ab->sampled ? dq * 16 + dt : dq + dt,
                     memory_order_relaxed) +
                 (ab->sampled ? dq * 16 + dt : dq + dt);
            pq = atomic_fetch_add_explicit(
                     &ab->partial_qent,
                     ab->sampled ? dq * 16 : dq,
                     memory_order_relaxed) +
                 (ab->sampled ? dq * 16 : dq);
            if (atomic_load_explicit(&ab->aborted,
                                     memory_order_relaxed))
                do_abort = 1;
            else if (ab->qpass == 0) {
                best = atomic_load_explicit(
                    ab->cap_best, memory_order_relaxed);
                second = atomic_load_explicit(
                    ab->cap_second, memory_order_relaxed);
                if (second != UINT64_MAX && pv > second &&
                    pq >= best)
                    do_abort = 1;
            } else {
                /* Strict > only: the (best, best_sc) pair
                 * is published under a mutex but read
                 * lock-free here, so a stale best_sc could
                 * misjudge an exact tie; pv over the
                 * incumbent best cannot win or tie
                 * regardless. */
                best = atomic_load_explicit(
                    ab->cap_best, memory_order_relaxed);
                if (pv > best)
                    do_abort = 1;
            }
            if (do_abort) {
                atomic_store_explicit(&ab->aborted, 1,
                                      memory_order_release);
                if (qent_out != NULL)
                    *qent_out = qent_tot;
                if (table_out != NULL)
                    *table_out = table_tot;
                return COST_ABORTED;
            }
        }
        c = order != NULL ? order[pos] : pos;
        {
        const uint32_t *cc = counts + (size_t)c * stride;
        uint16_t *frow = freq_out ? freq_out + (size_t)c * nsyms
                                  : freq_row;
        if (nsyms == 2 && derive60 == NULL) {
            /* Binary context (flag/sign schemes): the whole
             * computation is the normalized split vs the
             * exact candidate search. */
            uint32_t c0 = cc[0], c1 = cc[1];
            uint64_t total = (uint64_t)c0 + c1;
            int f1_norm, f1_best, fstar;
            uint64_t qent_norm, qent_opt, best;
            size_t table_norm, table_opt;
            if (total == 0) {
                frow[0] = frow[1] = 0;
                table_tot += (uint64_t)2 * COST_SCALE;
                continue;
            }
            if (c0 == 0 || c1 == 0) {
                frow[0] = (uint16_t)(c0 ? 4096 : 0);
                frow[1] = (uint16_t)(c1 ? 4096 : 0);
                /* (single-symbol row is unquantized) */
                table_tot += (uint64_t)2 * COST_SCALE;
                continue;
            }
            {
                /* Normalized row, exactly as the generic
                 * normalizer builds it: rounded proportional
                 * freqs clamped to >= 1, sum adjusted to
                 * 4096 (decrement the largest > 1, ties to
                 * the lowest index; increment the largest). */
                /* One division for both rounded splits:
                 * with A = c1 * psize + total / 2,
                 * f1 = A / total and the c0 numerator is
                 * total * (psize + 1) - A, so
                 * f0 = psize + 1 - f1 - ((A % total != 0) ||
                 * (total & 1)): the c0 numerator is
                 * total * (psize + 1) - A - (total & 1),
                 * since both rounded splits add total / 2
                 * (floor). Identical quotients to the two
                 * div_recip evaluations this replaces
                 * (review-caught: without the odd-total term
                 * f0 was one too large when A % total == 0,
                 * changing the written row on exact cost
                 * ties). */
                uint64_t a1 = (uint64_t)c1 * (uint64_t)psize +
                              total / 2;
                /* Exact quotient via double division plus
                 * integer correction (v0.45 encode speed):
                 * a1 < 2^53 and total are exact in double,
                 * so the rounded quotient is within 1 of
                 * the true one and the two correction
                 * tests make f1 and the remainder exact
                 * for every input; a u64 division per
                 * binary context was a measurable slice of
                 * exact_cost_counts. Same f1/f0. */
                uint64_t q1 = (uint64_t)((double)a1 /
                                         (double)total);
                uint64_t r1;
                if (q1 * total > a1)
                    q1--;
                else if ((q1 + 1) * total <= a1)
                    q1++;
                r1 = a1 - q1 * total;
                int f1 = (int)q1;
                int f0 = psize + 1 - f1 -
                         (int)((r1 != 0) || (total & 1u));
                fstar = f1;
                int sum;
                if (f0 < 1)
                    f0 = 1;
                if (f1 < 1)
                    f1 = 1;
                sum = f0 + f1;
                while (sum > psize) {
                    if (f0 > 1 && f0 >= f1)
                        f0--;
                    else if (f1 > 1)
                        f1--;
                    else
                        return UINT64_MAX;
                    sum--;
                }
                if (sum < psize) {
                    if (f0 >= f1)
                        f0 += psize - sum;
                    else
                        f1 += psize - sum;
                }
                f1_norm = f1;
            }
            qent_norm =
                (uint64_t)c0 *
                    bits[(psize - f1_norm) << quant_shift] +
                (uint64_t)c1 * bits[f1_norm << quant_shift];
            table_norm = (size_t)BIN_TB_Q(f1_norm);
            {
                /* Exact binary split search (see header):
                 * the esc-min table length is constant
                 * between Exp-Golomb boundaries of
                 * v = min(f1, psize-f1) and the
                 * cross-entropy is convex in the split, so
                 * the optimum is at the proportional split
                 * or a boundary. Boundaries are the first
                 * v of each EG length: (1 << eg_order) *
                 * (2^m - 1) + 1. */
                int bi, d;
                best = UINT64_MAX;
                f1_best = f1_norm;
                for (d = -2; d <= 2; d++) {
                    int f1 = fstar + d, f0;
                    uint64_t cost;
                    if (f1 < 1 || f1 > psize - 1)
                        continue;
                    f0 = psize - f1;
                    cost = (uint64_t)c0 *
                               bits[f0 << quant_shift] +
                           (uint64_t)c1 *
                               bits[f1 << quant_shift] +
                           (uint64_t)BIN_TB_Q(f1) *
                               COST_SCALE;
                    if (cost < best) {
                        best = cost;
                        f1_best = f1;
                    }
                }
                for (bi = 0; bi < nbcand; bi++) {
                    uint64_t cost;
                    if (bcand_tab[bi] == UINT64_MAX)
                        continue;
                    /* Already evaluated in the fstar +- 2
                     * loop above (same split, same cost,
                     * strict < cannot replace). */
                    if (bcand[bi] >= fstar - 2 &&
                        bcand[bi] <= fstar + 2)
                        continue;
                    cost = (uint64_t)c0 * bcand_b0[bi] +
                           (uint64_t)c1 * bcand_b1[bi] +
                           bcand_tab[bi];
                    if (cost < best) {
                        best = cost;
                        f1_best = bcand[bi];
                    }
                }
            }
            table_opt = (size_t)BIN_TB_Q(f1_best);
            qent_opt = best - (uint64_t)table_opt * COST_SCALE;
            if (qent_opt + (uint64_t)table_opt * COST_SCALE <
                qent_norm + (uint64_t)table_norm * COST_SCALE) {
                frow[0] = (uint16_t)((psize - f1_best)
                                     << quant_shift);
                frow[1] = (uint16_t)(f1_best << quant_shift);
                qent_tot += qent_opt;
                table_tot += (uint64_t)table_opt * COST_SCALE;
            } else {
                frow[0] = (uint16_t)((psize - f1_norm)
                                     << quant_shift);
                frow[1] = (uint16_t)(f1_norm << quant_shift);
                qent_tot += qent_norm;
                table_tot += (uint64_t)table_norm * COST_SCALE;
            }
            continue;
        }
        {
        uint64_t total = 0;
        uint16_t present[ZVX_SYMS_YCOCG];
        int npresent, j;
        uint64_t qent_norm = 0, qent_opt;
        size_t table_norm, table_opt;
        uint32_t sum = 0;
        npresent = present_scan(cc, nsyms, present, &total);
        if (derive60 != NULL) {
            uint32_t *dst = derive60 + ((size_t)ctxmap[c] << 10);
            for (j = 0; j < npresent; j++)
                dst[present[j]] += cc[present[j]];
        }
        if (total == 0) {
            /* v0.43: with no freq output only present
             * entries of the stack row are ever read, so
             * the zeroing memset is skipped (sampled and
             * EG re-costing paths). */
            if (freq_out != NULL) {
                if (nsyms == 9) {
                    static const uint16_t z9[9] = { 0 };
                    memcpy(frow, z9, sizeof(z9));
                } else
                    memset(frow, 0,
                           (size_t)nsyms * sizeof(uint16_t));
            }
            table_tot += (uint64_t)(set_kind == TSET_BINARY
                                        ? 2
                                        : 1) *
                         COST_SCALE;
            continue;
        }
        if (npresent == 1) {
            /* Single present symbol (v0.37): the
             * normalized row is f = psize at that symbol
             * (the rounded quotient is exactly psize and
             * the sum needs no adjustment), qent is
             * total * bits[4096], and the table length is
             * the table_norm formula below with one
             * present symbol. Same values as the general
             * path, without the division / snap / swap
             * machinery. */
            size_t table1;
            s = present[0];
            if (freq_out != NULL) {
                if (nsyms == 9) {
                    static const uint16_t z9[9] = { 0 };
                    memcpy(frow, z9, sizeof(z9));
                } else
                    memset(frow, 0,
                           (size_t)nsyms * sizeof(uint16_t));
            }
            frow[s] = 4096;
            if (set_kind == TSET_MAG)
                table1 = 1 + 8;
            else if (set_kind == TSET_BINARY)
                table1 = (size_t)BIN_TB_Q(s == 1 ? psize : 0);
            else
                table1 = 1 +
                         (size_t)egk_bits(0, count_order) +
                         (size_t)eg_bits((uint32_t)s);
            qent_tot += (uint64_t)total * bits[4096];
            table_tot += (uint64_t)table1 * COST_SCALE;
            continue;
        }
        /* Normalized row + qent_norm in one present pass
         * (see the function header). */
        if (freq_out != NULL) {
            if (nsyms == 9) {
                static const uint16_t z9[9] = { 0 };
                memcpy(frow, z9, sizeof(z9));
            } else
                memset(frow, 0,
                       (size_t)nsyms * sizeof(uint16_t));
        }
        {
            uint64_t inv = UINT64_MAX / (uint32_t)total;
            for (j = 0; j < npresent; j++) {
                uint32_t f;
                s = present[j];
                f = div_recip((uint64_t)cc[s] *
                                      (uint64_t)psize +
                                  total / 2,
                              (uint32_t)total, inv);
                if (f == 0)
                    f = 1;
                frow[s] = (uint16_t)f;
                sum += f;
                qent_norm +=
                    (uint64_t)cc[s] * bits[f << quant_shift];
            }
        }
        while (sum > (uint32_t)psize) {
            int best = -1;
            for (j = 0; j < npresent; j++) {
                s = present[j];
                if (frow[s] > 1 &&
                    (best < 0 || frow[s] > frow[best]))
                    best = s;
            }
            if (best < 0)
                return UINT64_MAX;
            qent_norm += (uint64_t)((int64_t)cc[best] *
                                    ((int64_t)bits[(frow[best] - 1)
                                                   << quant_shift] -
                                     bits[frow[best]
                                          << quant_shift]));
            frow[best]--;
            sum--;
        }
        if (sum < (uint32_t)psize) {
            int best = -1;
            uint32_t delta = (uint32_t)psize - sum;
            for (j = 0; j < npresent; j++) {
                s = present[j];
                if (best < 0 || frow[s] > frow[best])
                    best = s;
            }
            qent_norm += (uint64_t)((int64_t)cc[best] *
                                    ((int64_t)bits[(frow[best] +
                                                    delta)
                                                   << quant_shift] -
                                     bits[frow[best]
                                          << quant_shift]));
            frow[best] = (uint16_t)(frow[best] + delta);
        }
        /* Table bits of the normalized row (table_bits_present
         * with the EGk freq terms read from eg_tab). */
        if (set_kind == TSET_MAG) {
            table_norm = 1 + 8;
            for (j = 0; j + 1 < npresent; j++)
                table_norm += eg_tab[frow[present[j]] - 1];
        } else if (set_kind == TSET_BINARY) {
            table_norm = (size_t)BIN_TB_Q(frow[1]);
        } else {
            int prev = -1;
            table_norm = 1 + (size_t)egk_bits(
                                 (uint32_t)npresent - 1u,
                                 count_order);
            for (j = 0; j < npresent; j++) {
                s = present[j];
                table_norm += (size_t)eg_bits(
                    (uint32_t)(s - prev - 1));
                if (j + 1 < npresent)
                    table_norm += eg_tab[frow[s] - 1];
                prev = s;
            }
        }
        if (npresent == 1) {
            /* opt row == normalized row; the strict <
             * comparison keeps the normalized cost. */
            if (quant_shift)
                frow[present[0]] =
                    (uint16_t)(frow[present[0]] << quant_shift);
            qent_tot += qent_norm;
            table_tot += (uint64_t)table_norm * COST_SCALE;
            continue;
        }
        for (j = 0; j < npresent; j++)
            opt_row[present[j]] = frow[present[j]];
        qent_opt = qent_norm;
        table_opt = table_norm;
        {
            /* Boundary-snap moves first: unit swaps alone
             * stick at the normalized row (freeing one unit
             * rarely pays until a symbol crosses an
             * Exp-Golomb boundary), so try snapping each
             * symbol down/up to a boundary value (1, 4, 12,
             * 28, ...: the largest freq with a given EG
             * length), moving the freed/absorbed units to
             * or from the dominant symbol, evaluated on the
             * exact objective. Repeat while improving. */
            int last_s = present[npresent - 1];
            int round, dom_s = present[0];
            for (j = 1; j < npresent; j++)
                if (opt_row[present[j]] > opt_row[dom_s])
                    dom_s = present[j];
            /* v0.43: skip a symbol whose last snap
             * evaluation saw the same dominant freq
             * (snap_ver unchanged since) and the same own
             * freq: the delta evaluation would repeat
             * exactly and not move. Any move bumps the
             * version, so symbols passed earlier in the
             * round are re-evaluated next round exactly as
             * the full scan does. Same moves, same row. */
            int snap_ver = 0;
            int eval_ver[ZVX_SYMS_YCOCG];
            int eval_fs[ZVX_SYMS_YCOCG];
            for (j = 0; j < npresent; j++)
                eval_ver[j] = -1;
            for (round = 0; round < 3; round++) {
                int moved = 0;
                for (j = 0; j < npresent; j++) {
                    int fs, fd, best_f;
                    int64_t best_delta = 0;
                    int64_t cc_s, cc_dom;
                    int bits_fs, bits_fd, eg_fs, eg_fd;
                    s = present[j];
                    if (s == dom_s)
                        continue;
                    fs = opt_row[s];
                    if (eval_ver[j] == snap_ver &&
                        eval_fs[j] == fs)
                        continue;
                    eval_ver[j] = snap_ver;
                    eval_fs[j] = fs;
                    fd = opt_row[dom_s];
                    cc_s = cc[s];
                    cc_dom = cc[dom_s];
                    bits_fs = (int)bits[fs << quant_shift];
                    bits_fd = (int)bits[fd << quant_shift];
                    eg_fs = s == last_s ? 0 : eg_tab[fs - 1];
                    eg_fd = dom_s == last_s ? 0 : eg_tab[fd - 1];
                    best_f = fs;
                    for (vi = 0; vi < nsnap; vi++) {
                        int nf = snap_vals[vi], nfd;
                        int64_t delta;
                        if (nf == fs)
                            continue;
                        nfd = fd + (fs - nf);
                        if (nfd < 1)
                            break; /* snap_vals ascending:
                                    * later candidates only
                                    * shrink nfd further */
                        if (nfd > psize)
                            continue;
                        delta =
                            cc_s * (snap_bits[vi] - bits_fs) +
                            cc_dom * ((int64_t)bits[nfd
                                                    << quant_shift] -
                                      bits_fd) +
                            (int64_t)COST_SCALE *
                                ((s == last_s
                                      ? 0
                                      : snap_eg[vi] - eg_fs) +
                                 (dom_s == last_s
                                      ? 0
                                      : eg_tab[nfd - 1] - eg_fd));
                        if (delta < best_delta) {
                            best_delta = delta;
                            best_f = nf;
                        }
                    }
                    if (best_f != fs) {
                        int nfd = fd + fs - best_f;
                        qent_opt += (uint64_t)(
                            cc_s * ((int64_t)bits[best_f
                                                  << quant_shift] -
                                    bits_fs) +
                            cc_dom * ((int64_t)bits[nfd
                                                    << quant_shift] -
                                      bits_fd));
                        table_opt = (size_t)(
                            (int64_t)table_opt +
                            (s == last_s
                                 ? 0
                                 : eg_tab[best_f - 1] - eg_fs) +
                            (dom_s == last_s
                                 ? 0
                                 : eg_tab[nfd - 1] - eg_fd));
                        opt_row[dom_s] = (uint16_t)nfd;
                        opt_row[s] = (uint16_t)best_f;
                        moved = 1;
                        snap_ver++;
                    }
                }
                if (!moved)
                    break;
            }
            /* Local-swap freq-opt (see header). Marginal
             * gain/loss of one unit, in scaled bits, table
             * EG bits included at COST_SCALE per bit.
             * gain/loss are dense in present order (v0.29)
             * so the per-iteration best/second scan is
             * sequential; scan order and tie rules are
             * unchanged, so every swap choice is identical. */
            int64_t gain[ZVX_SYMS_YCOCG], loss[ZVX_SYMS_YCOCG];
            int iter;
            for (j = 0; j < npresent; j++) {
                int f;
                s = present[j];
                f = opt_row[s];
                gain[j] = f >= psize
                              ? INT64_MIN / 4
                              : (int64_t)cc[s] *
                                        cost_dbits[quant_shift][f] -
                                    (int64_t)COST_SCALE *
                                        (s == last_s
                                             ? 0
                                             : eg_tab[f] -
                                                   eg_tab[f - 1]);
                loss[j] = f <= 1
                              ? INT64_MAX / 4
                              : (int64_t)cc[s] *
                                        cost_dbits[quant_shift]
                                                  [f - 1] +
                                    (int64_t)COST_SCALE *
                                        (s == last_s
                                             ? 0
                                             : eg_tab[f - 2] -
                                                   eg_tab[f - 1]);
            }
            for (iter = 0; iter < 96; iter++) {
                int bj = -1, bi2 = -1;
                int bj_pos = -1, bi_pos = -1;
                int sg_pos = -1, sl_pos = -1;
                int64_t best_gain = INT64_MIN / 4;
                int64_t best_loss = INT64_MAX / 4;
                int64_t second_gain = INT64_MIN / 4;
                int64_t second_loss = INT64_MAX / 4;
                /* Runner-up positions tracked during the
                 * scan (first position attaining the
                 * second value among positions other than
                 * the winner's -- exactly what the former
                 * runner-up rescan found), so the
                 * bj == bi2 case needs no second pass. */
                for (j = 0; j < npresent; j++) {
                    if (gain[j] > best_gain) {
                        second_gain = best_gain;
                        sg_pos = bj_pos;
                        best_gain = gain[j];
                        bj = present[j];
                        bj_pos = j;
                    } else if (gain[j] > second_gain) {
                        second_gain = gain[j];
                        sg_pos = j;
                    }
                    if (loss[j] < best_loss) {
                        second_loss = best_loss;
                        sl_pos = bi_pos;
                        best_loss = loss[j];
                        bi2 = present[j];
                        bi_pos = j;
                    } else if (loss[j] < second_loss) {
                        second_loss = loss[j];
                        sl_pos = j;
                    }
                }
                if (bj < 0 || bi2 < 0)
                    break;
                if (bj == bi2) {
                    /* Same symbol cannot swap with itself;
                     * take the better of the two runner-up
                     * pairings. */
                    if (best_gain - second_loss >=
                        second_gain - best_loss) {
                        best_loss = second_loss;
                        bi_pos = sl_pos;
                        bi2 = bi_pos >= 0 ? present[bi_pos]
                                          : -1;
                    } else {
                        best_gain = second_gain;
                        bj_pos = sg_pos;
                        bj = bj_pos >= 0 ? present[bj_pos]
                                         : -1;
                    }
                    if (bj < 0 || bi2 < 0)
                        break;
                }
                if (best_gain - best_loss <= 0)
                    break;
                {
                    int f_bj = opt_row[bj], f_bi = opt_row[bi2];
                    qent_opt += (uint64_t)(
                        (int64_t)cc[bj] *
                            ((int64_t)bits[(f_bj + 1)
                                           << quant_shift] -
                             bits[f_bj << quant_shift]) +
                        (int64_t)cc[bi2] *
                            ((int64_t)bits[(f_bi - 1)
                                           << quant_shift] -
                             bits[f_bi << quant_shift]));
                    table_opt = (size_t)(
                        (int64_t)table_opt +
                        (bj == last_s
                             ? 0
                             : eg_tab[f_bj] - eg_tab[f_bj - 1]) +
                        (bi2 == last_s
                             ? 0
                             : eg_tab[f_bi - 2] - eg_tab[f_bi - 1]));
                }
                opt_row[bi2]--;
                opt_row[bj]++;
                /* Refresh the two touched marginals. */
                {
                    int syms2[2] = { bi2, bj };
                    int pos2[2] = { bi_pos, bj_pos }, t2;
                    for (t2 = 0; t2 < 2; t2++) {
                        int f;
                        s = syms2[t2];
                        f = opt_row[s];
                        gain[pos2[t2]] =
                            f >= psize
                                ? INT64_MIN / 4
                                : (int64_t)cc[s] *
                                          cost_dbits[quant_shift][f] -
                                      (int64_t)COST_SCALE *
                                          (s == last_s ? 0 : eg_tab[f] - eg_tab[f - 1]);
                        loss[pos2[t2]] =
                            f <= 1
                                ? INT64_MAX / 4
                                : (int64_t)cc[s] *
                                          cost_dbits[quant_shift][f - 1] +
                                      (int64_t)COST_SCALE *
                                          (s == last_s ? 0 : eg_tab[f - 2] - eg_tab[f - 1]);
                    }
                }
            }
        }
        if (qent_opt + (uint64_t)table_opt * COST_SCALE <
            qent_norm + (uint64_t)table_norm * COST_SCALE) {
            for (j = 0; j < npresent; j++)
                frow[present[j]] = opt_row[present[j]];
            qent_tot += qent_opt;
            table_tot += (uint64_t)table_opt * COST_SCALE;
        } else {
            qent_tot += qent_norm;
            table_tot += (uint64_t)table_norm * COST_SCALE;
        }
        if (quant_shift)
            for (j = 0; j < npresent; j++)
                frow[present[j]] =
                    (uint16_t)(frow[present[j]] << quant_shift);
        }
        }
    }
    }
    if (ab != NULL) {
        uint64_t dq = qent_tot - ab_last_qent;
        uint64_t dt = table_tot - ab_last_table;
        atomic_fetch_add_explicit(
            &ab->partial_v, ab->sampled ? dq * 16 + dt : dq + dt,
            memory_order_relaxed);
        atomic_fetch_add_explicit(
            &ab->partial_qent, ab->sampled ? dq * 16 : dq,
            memory_order_relaxed);
    }
    if (qent_out != NULL)
        *qent_out = qent_tot;
    if (table_out != NULL)
        *table_out = table_tot;
    return qent_tot + table_tot;
}

/* v0.47 encode speed: AVX2+BMI2 clone of exact_cost_counts at
 * EOF (same source, byte-identical costs/frequencies); the
 * scalar original stays for other CPUs. BMI2 dispatch needs
 * the check here, before zvx_cpu_avx2_bmi2's definition. */
#if ZVX_HAVE_AVX2_RT
static inline int zvx_cpu_avx2_bmi2_enc(void)
{
    static _Thread_local int cached = -1;
    if (cached < 0)
        cached = __builtin_cpu_supports("avx2") &&
                 __builtin_cpu_supports("bmi") &&
                 __builtin_cpu_supports("bmi2");
    return cached;
}
#endif
static inline uint64_t exact_cost_counts(const uint32_t *counts,
    int nctx, int nsyms, int stride, const uint32_t *bits,
    uint16_t *freq_out, uint32_t *derive60, const uint8_t *ctxmap,
    uint64_t *qent_out, uint64_t *table_out, int set_kind,
    int eg_order, int count_order, int quant_shift,
    const uint16_t *order, cost_abort *ab)
{
#if ZVX_HAVE_AVX2_RT
    if (zvx_cpu_avx2_bmi2_enc())
        return exact_cost_counts_avx2(counts, nctx, nsyms, stride,
            bits, freq_out, derive60, ctxmap, qent_out, table_out,
            set_kind, eg_order, count_order, quant_shift, order, ab);
#endif
    return exact_cost_counts_scalar(counts, nctx, nsyms, stride,
        bits, freq_out, derive60, ctxmap, qent_out, table_out,
        set_kind, eg_order, count_order, quant_shift, order, ab);
}

/* Transform gate (proto-v018 sampled estimate): histogram the
 * residuals of a subsampled grid of pixels in each of the five
 * transforms -- predictors exactly as coded (MED intra on
 * transformed neighbours, RGB motion compensation then
 * transform), mode-shift ignored -- split by channel and by
 * intra/inter, and estimate each transform's coded size as
 * the sampled histogram entropy scaled to the full tile plus
 * 8 bytes per distinct sampled symbol. The channel/inter
 * split is essential: a single mixed histogram cannot see
 * that the context coder codes each channel separately, and
 * on correlated-channel content it confidently picks a
 * transform that codes several percent larger (measured on
 * the textured test sequence, where the split estimate
 * matches the exact-cost choice). The five transforms share
 * the neighbour loads and part of the residual arithmetic:
 * Gdiff channel 0 is the RGB green residual and Rdiff channel 0 the RGB red residual in
 * both modes, Ylift channels 1..2 are exactly Gdiff's, and
 * for inter pixels the Gdiff/Rdiff/Ylift channels 1..2
 * residuals are plain differences of the RGB residuals (the
 * predictor is the transform of the motion-compensated RGB
 * pixel); only Ylift channel 0 needs its own residual.
 * Sampling is incremental: gate_sample adds one subgrid
 * (lx = ox mod sx, ly = oy mod sy) to the histograms, so a
 * coarse pass can be densified later without resampling. */
typedef struct {
    /* [dom][inter][ch][sym] */
    uint32_t hist[ZVX_NDOM][2][3][ZVX_SYMS_YCOCG];
    uint64_t sampled; /* pixels */
} gate_state;


#define GATE_SAMPLE_IMPL(NAME, MODE) \
        static void NAME(const uint8_t *rgb, const uint8_t *ref, \
                            const int16_t *tframe, \
                            const uint8_t *modes, const int16_t *mvs, \
                            uint32_t w, uint32_t h, uint32_t tx0, \
                            uint32_t ty0, uint32_t tw, uint32_t th, \
                            uint32_t sx, uint32_t sy, uint32_t ox, \
                            uint32_t oy, gate_state *gs) \
    { \
        uint32_t bw = (w + BLOCK_SIZE - 1) / BLOCK_SIZE; \
        uint32_t lx, ly; \
        uint32_t (*h_rgb)[3][ZVX_SYMS_YCOCG] = gs->hist[DOM_RGB]; \
        uint32_t (*h_y)[3][ZVX_SYMS_YCOCG] = gs->hist[DOM_YCOCG]; \
        uint32_t (*h_g)[3][ZVX_SYMS_YCOCG] = gs->hist[DOM_GDIFF]; \
        uint32_t (*h_r)[3][ZVX_SYMS_YCOCG] = gs->hist[DOM_RDIFF]; \
        uint32_t (*h_l)[3][ZVX_SYMS_YCOCG] = gs->hist[DOM_YLIFT]; \
 \
        for (ly = oy; ly < th; ly += sy) { \
            uint32_t y = ty0 + ly; \
            const uint8_t *row = rgb + (size_t)y * w * 3; \
            for (lx = ox; lx < tw; lx += sx) { \
                uint32_t x = tx0 + lx; \
                const uint8_t *cp = row + (size_t)x * 3; \
                int cr = cp[0], cg = cp[1], cb = cp[2]; \
                int r_r, r_g, r_b; /* RGB residuals */ \
                int g1, g2;        /* Gdiff channels 1..2 */ \
                int d1, d2;        /* Rdiff channels 1..2 */ \
                int y0, y1, y2;    /* YCoCg residuals */ \
                int l0, l2;        /* Ylift ch0/ch2 residuals */ \
                size_t blk = (size_t)(y / BLOCK_SIZE) * bw + \
                             x / BLOCK_SIZE; \
                /* MODE folds kind (v0.24; it was unused in \
                 * v0.23, so every sample re-read modes[blk] \
                 * even in single-mode tiles): tile_mode_of \
                 * guarantees MODE 1 tiles have no inter \
                 * block and MODE 2 tiles no intra block, \
                 * and MODE 0 keeps the per-sample test. \
                 * Same kind value at every sample. */ \
                int kind = MODE == 2 ? 1 \
                           : MODE == 1 ? 0 \
                                       : (ref != NULL && \
                                          modes != NULL && \
                                          modes[blk] != 0); \
                if (kind) { \
                    int pr[3], cy[3], py[3]; \
                    mc_pixel(ref, w, h, (int)x, (int)y, \
                             mvs[blk * 2], mvs[blk * 2 + 1], pr); \
                    r_r = cr - pr[0]; \
                    r_g = cg - pr[1]; \
                    r_b = cb - pr[2]; \
                    g1 = r_r - r_g; \
                    g2 = r_b - r_g; \
                    d1 = -g1; /* = r_g - r_r exactly */ \
                    d2 = r_b - r_r; \
                    if (tframe != NULL) { \
                        const int16_t *tp = tframe + \
                            ((size_t)y * w + x) * 3; \
                        cy[0] = tp[0]; cy[1] = tp[1]; \
                        cy[2] = tp[2]; \
                    } else \
                        ycocg_forward_i(cr, cg, cb, &cy[0], \
                                        &cy[1], &cy[2]); \
                    ycocg_forward_i(pr[0], pr[1], pr[2], &py[0], \
                                    &py[1], &py[2]); \
                    y0 = cy[0] - py[0]; \
                    y1 = cy[1] - py[1]; \
                    y2 = cy[2] - py[2]; \
                    /* ylift_y from the channel diffs already \
                     * computed: pred diffs are cur diffs minus \
                     * (g1, g2) (v0.35; same integers). */ \
                    l0 = r_g + \
                         floor_div4_i((cr - cg) + (cb - cg)) - \
                         floor_div4_i((cr - cg) - g1 + \
                                      (cb - cg) - g2); \
                    { int cd1_ = cr - cg, cd2_ = cb - cg; \
                      l2 = (cd2_ - ylift_c2_lift(cd1_)) - \
                           ((cd2_ - g2) - \
                            ylift_c2_lift(cd1_ - g1)); } \
                } else { \
                    /* W, N, NW neighbours, tile-gated, missing = \
                     * (0,0,0) (transforms to (0,0,0) in every \
                     * domain, matching the coded gating). */ \
                    int wr = 0, wg = 0, wb = 0; \
                    int nr = 0, ng = 0, nb = 0; \
                    int xr = 0, xg = 0, xb = 0; \
                    int cy[3], wy[3], ny[3], xy[3]; \
                    if (lx > 0) { \
                        wr = cp[-3]; \
                        wg = cp[-2]; \
                        wb = cp[-1]; \
                    } \
                    if (ly > 0) { \
                        const uint8_t *np = cp - (size_t)w * 3; \
                        nr = np[0]; \
                        ng = np[1]; \
                        nb = np[2]; \
                        if (lx > 0) { \
                            xr = np[-3]; \
                            xg = np[-2]; \
                            xb = np[-1]; \
                        } \
                    } \
                    r_r = cr - med_predict(wr, nr, xr); \
                    r_g = cg - med_predict(wg, ng, xg); \
                    r_b = cb - med_predict(wb, nb, xb); \
                    /* Channel diffs per point, shared by the \
                     * Gdiff/Rdiff/Ylift residuals (v0.35; \
                     * identical integers to recomputing \
                     * each transform's diffs inline). */ \
                    { \
                    int cd1 = cr - cg, cd2 = cb - cg; \
                    int wd1 = wr - wg, wd2 = wb - wg; \
                    int nd1 = nr - ng, nd2 = nb - ng; \
                    int xd1 = xr - xg, xd2 = xb - xg; \
                    g1 = cd1 - med_predict(wd1, nd1, xd1); \
                    g2 = cd2 - med_predict(wd2, nd2, xd2); \
                    d1 = -g1; /* (cg-cr) - med(wg-wr, ng-nr, \
                               * xg-xr) == -g1 exactly, since \
                               * med(-a,-b,-c) = -med(a,b,c) \
                               * (v0.24; the inter form already \
                               * used this identity in v0.23) */ \
                    d2 = (cd2 - cd1) - \
                         med_predict(wd2 - wd1, nd2 - nd1, \
                                     xd2 - xd1); \
                    l0 = cg + floor_div4_i(cd1 + cd2) - \
                         med_predict( \
                             wg + floor_div4_i(wd1 + wd2), \
                             ng + floor_div4_i(nd1 + nd2), \
                             xg + floor_div4_i(xd1 + xd2)); \
                    l2 = (cd2 - ylift_c2_lift(cd1)) - \
                         med_predict( \
                             wd2 - ylift_c2_lift(wd1), \
                             nd2 - ylift_c2_lift(nd1), \
                             xd2 - ylift_c2_lift(xd1)); \
                    } \
                    if (tframe != NULL) { \
                        /* The mode decision's whole-frame \
                         * YCoCg conversion already holds \
                         * exactly ycocg_forward_i of every \
                         * pixel (missing neighbours are \
                         * (0,0,0), which transforms to \
                         * (0,0,0)); reading it replaces four \
                         * forward transforms per sample with \
                         * the same values (v0.31 speed). */ \
                        const int16_t *tp = tframe + \
                            ((size_t)y * w + x) * 3; \
                        const int16_t *twp = tp - 3; \
                        const int16_t *tnp = \
                            tp - (ptrdiff_t)w * 3; \
                        cy[0] = tp[0]; cy[1] = tp[1]; \
                        cy[2] = tp[2]; \
                        wy[0] = lx > 0 ? twp[0] : 0; \
                        wy[1] = lx > 0 ? twp[1] : 0; \
                        wy[2] = lx > 0 ? twp[2] : 0; \
                        ny[0] = ly > 0 ? tnp[0] : 0; \
                        ny[1] = ly > 0 ? tnp[1] : 0; \
                        ny[2] = ly > 0 ? tnp[2] : 0; \
                        xy[0] = (lx > 0 && ly > 0) \
                                    ? tnp[-3] : 0; \
                        xy[1] = (lx > 0 && ly > 0) \
                                    ? tnp[-2] : 0; \
                        xy[2] = (lx > 0 && ly > 0) \
                                    ? tnp[-1] : 0; \
                    } else { \
                        ycocg_forward_i(cr, cg, cb, &cy[0], \
                                        &cy[1], &cy[2]); \
                        ycocg_forward_i(wr, wg, wb, &wy[0], \
                                        &wy[1], &wy[2]); \
                        ycocg_forward_i(nr, ng, nb, &ny[0], \
                                        &ny[1], &ny[2]); \
                        ycocg_forward_i(xr, xg, xb, &xy[0], \
                                        &xy[1], &xy[2]); \
                    } \
                    y0 = cy[0] - med_predict(wy[0], ny[0], xy[0]); \
                    y1 = cy[1] - med_predict(wy[1], ny[1], xy[1]); \
                    y2 = cy[2] - med_predict(wy[2], ny[2], xy[2]); \
                } \
                h_rgb[kind][0][zigzag(r_r)]++; \
                h_rgb[kind][1][zigzag(r_g)]++; \
                h_rgb[kind][2][zigzag(r_b)]++; \
                h_y[kind][0][zigzag(y0)]++; \
                h_y[kind][1][zigzag(y1)]++; \
                h_y[kind][2][zigzag(y2)]++; \
                /* Gdiff channel 0 is the RGB green residual and \
                 * Rdiff channel 0 the RGB red residual (both \
                 * modes), so their histograms are exactly the \
                 * RGB ones already incremented above: v0.22 does \
                 * not increment the duplicates, and \
                 * gate_estimates reads the RGB histogram for \
                 * those two channels. Same counts, same \
                 * estimates, two fewer random-access increments \
                 * per sampled pixel. */ \
                h_g[kind][1][zigzag(g1)]++; \
                h_g[kind][2][zigzag(g2)]++; \
                h_r[kind][1][zigzag(d1)]++; \
                h_r[kind][2][zigzag(d2)]++; \
                /* Ylift channels 1..2 are Gdiff's channels \
                 * 1..2 exactly (both modes), so only its \
                 * channel 0 is histogrammed here and \
                 * gate_estimates reads the Gdiff histograms \
                 * for Ylift channels 1..2. */ \
                h_l[kind][0][zigzag(l0)]++; \
                h_l[kind][2][zigzag(resid_wrap(l2, 510))]++; \
                gs->sampled++; \
            } \
        } \
    }

GATE_SAMPLE_IMPL(gate_sample_mixed, 0)
GATE_SAMPLE_IMPL(gate_sample_intra, 1)
GATE_SAMPLE_IMPL(gate_sample_inter, 2)

#undef GATE_SAMPLE_IMPL

#undef BIN_TB_Q

static void gate_sample(const uint8_t *rgb, const uint8_t *ref,
                        const int16_t *tframe,
                        const uint8_t *modes, const int16_t *mvs,
                        uint32_t w, uint32_t h, uint32_t tx0,
                        uint32_t ty0, uint32_t tw, uint32_t th,
                        uint32_t sx, uint32_t sy, uint32_t ox,
                        uint32_t oy, gate_state *gs, int mode)
{
    if (mode == 1)
        gate_sample_intra(rgb, ref, tframe, modes, mvs, w, h, tx0, ty0,
                          tw, th, sx, sy, ox, oy, gs);
    else if (mode == 2)
        gate_sample_inter(rgb, ref, tframe, modes, mvs, w, h, tx0, ty0,
                          tw, th, sx, sy, ox, oy, gs);
    else
        gate_sample_mixed(rgb, ref, tframe, modes, mvs, w, h, tx0, ty0,
                          tw, th, sx, sy, ox, oy, gs);
}

/* Estimate every transform's coded bytes from the sampled
 * histograms into est[ZVX_NDOM] (the v13 estimate
 * arithmetic, unchanged), and rank the original four
 * transforms (DOM_RGB..DOM_RDIFF) into top[0]/top[1] --
 * the v13 gate winner and runner-up, ties to the lower
 * index. Ylift (DOM_YLIFT) is estimated but never ranked
 * here: it enters only through the per-frame policy
 * decision, which aggregates est[] over the frame. */
static void gate_estimates(const gate_state *gs, uint32_t tw,
                           uint32_t th, int top[2],
                           double est[ZVX_NDOM])
{
    double scale = (double)tw * (double)th / (double)gs->sampled;
    int dom, kind, ch;
    for (dom = 0; dom < ZVX_NDOM; dom++) {
        double bits = 0.0;
        int distinct = 0;
        for (kind = 0; kind < 2; kind++) {
            for (ch = 0; ch < 3; ch++) {
                /* Aliased channels (see gate_sample): Gdiff
                 * ch0 = RGB ch1 histogram, Rdiff ch0 = RGB
                 * ch0, Ylift ch1/ch2 = Gdiff ch1/ch2.
                 * Entries above the RGB alphabet are zero in
                 * the aliased array, so scanning
                 * dom_nsyms(dom) entries reads the same
                 * counts the duplicate histogram held. */
                const uint32_t *hh =
                    (dom == DOM_GDIFF && ch == 0)
                        ? gs->hist[DOM_RGB][kind][1]
                        : (dom == DOM_RDIFF && ch == 0)
                              ? gs->hist[DOM_RGB][kind][0]
                              : (dom == DOM_YLIFT && ch == 1)
                                    ? gs->hist[DOM_GDIFF][kind][ch]
                                    : gs->hist[dom][kind][ch];
                double total;
                uint64_t total_i = 0;
                int s2, j, npresent;
                /* Present list from the total scan (v0.23):
                 * the entropy sum then walks only present
                 * symbols, in the same ascending order with
                 * the same terms, so bits/distinct are
                 * bit-identical. */
                uint16_t present[ZVX_SYMS_YCOCG];
                /* Integer total cast to double: the count
                 * sum is far below 2^53, so this equals the
                 * old ascending double accumulation exactly
                 * (zero terms never changed it). */
                npresent = present_scan(hh, dom_nsyms(dom),
                                        present, &total_i);
                total = (double)total_i;
                if (total == 0.0)
                    continue;
                for (j = 0; j < npresent; j++) {
                    s2 = present[j];
                    distinct++;
                    bits -= (double)hh[s2] *
                            log2((double)hh[s2] / total);
                }
            }
        }
        est[dom] = bits * scale / 8.0 + 8.0 * distinct;
    }
    top[0] = 0;
    for (dom = 1; dom < DOM_YLIFT; dom++)
        if (est[dom] < est[top[0]])
            top[0] = dom;
    top[1] = top[0] == 0 ? 1 : 0;
    for (dom = 0; dom < DOM_YLIFT; dom++)
        if (dom != top[0] && est[dom] < est[top[1]])
            top[1] = dom;
}

/* One tile encode job, carried through phase A1 (sampled
 * gate estimates), the per-frame transform policy
 * decision, phase A2 (winner residuals + histogram),
 * pooling, and phase B (raw decision
 * + rANS encode into scratch). All buffers are frame-arena
 * slots owned by the frame encoder (v0.20 scratch reuse;
 * see the arena comment at the frame functions) -- phases
 * never allocate or free. scratch holds 9 + 2*tw*th*3 + 32
 * bytes: phase A overlays the transformed tile (tcur, 2
 * bytes per symbol) on it, phase B rANS-encodes directly
 * into scratch + 9 (the stream is at most 16 + 2*n bytes
 * and only kept when under the raw size n, so the tile
 * itself still never exceeds 9 + n). packed is this tile's
 * packed-symbol slot; counts its 234-context histogram slot
 * (phase A also overlays the small-tile second candidate's
 * packed symbols on it; single-candidate tiles histogram
 * fused into tile_residuals, small tiles after the winner
 * is known); counts60 is the small-tile costing
 * histogram slot. */
typedef struct {
    const uint8_t *rgb;
    const uint8_t *ref;
    const int16_t *tframe; /* frame YCoCg for the gate, or NULL */
    const uint8_t *modes;
    const int16_t *mvs;
    uint32_t w, h;
    uint32_t tx0, ty0, tw, th;
    const uint32_t *bits;   /* cost table, frame-shared */
    const uint8_t *ctxmap;  /* 234 -> 60 map, frame-shared */
    int dom;                /* winning transform (phase A) */
    int failed;
    uint32_t *packed;       /* packed-symbol slot (winner) */
    uint32_t *aux;          /* new-mode contexts slot (winner) */
    uint16_t *feat;         /* v0.35 neighbour-feature slot */
    size_t nz, tailn;       /* nonzero / escape counts (qent) */
    uint32_t *counts;       /* 234-context counts slot */
    uint32_t *newcounts;    /* new-mode counts slot (NC_*) */
    uint32_t *counts60;     /* small-tile 60-context slot */
    uint32_t *tmp;          /* phase B packed staging slot */
    uint8_t *scratch;
    size_t len;             /* tile length (phase B) */
    int raw;                /* stored raw (phase B) */
    const uint32_t *packed_fc; /* pooled old-mode freq|cum */
    const uint32_t *pfc_new;   /* pooled new-mode freq|cum */
    int scheme;             /* frame context scheme (old mode) */
    int win_scheme[4];      /* v17: scheme winners, stream
                               order flag/mag/sign/tail */
    int ent_mode;           /* 0 old, 1 new (phase B) */
    uint64_t qent_old;      /* tile cross-entropy, old mode */
    uint64_t qent_new;      /* tile cross-entropy, new mode */
    uint64_t qent_sign;     /* v0.57: sign-stream part of
                             * qent_new (1/65536-bit units),
                             * for the sign-skip raw guard */
    int raw_old;            /* raw fallback under old mode */
    int raw_new;            /* raw fallback under new mode */
    int want;               /* v0.27: -1 both, 0 old, 1 new */
    int hist;               /* v0.27: TILE_RESIDUALS HIST */
    double est[ZVX_NDOM];   /* phase A1 gate estimates */
    int gate_top[2];        /* phase A1 gate4 winner/runner-up */
    int tpolicy;            /* frame policy: 0 gate4, 1 Ylift */
    int uni;                /* v0.41 union histogram layout */
    int edge_variant;       /* v19 tile-edge neighbour rule */
    int b01;                /* v22 RGB branch-0/1 term */
    int lanes;              /* v23 rANS lane count (phase B) */
    int sign_trial;         /* codec24: trial adaptive sign */
    size_t sign_ad_len;     /* codec24: adaptive sign length
                             * (bytes in tmp, or in the scratch
                             * staging area when sign_skipped),
                             * 0 = none */
    int sign_skip;          /* codec24 v0.57: speculate that
                             * adaptive sign wins; skip the
                             * fused rANS sign step */
    int flag_trial;         /* codec25: trial adaptive flag */
    size_t flag_ad_len;     /* codec25: adaptive flag length
                             * (bytes in the counts slot, dead
                             * after pooling/qent; phase B and
                             * the sign-skip redo never read
                             * counts), 0 = none */
    int sign_skipped;       /* codec24 v0.57: body holds a
                             * zero-length sign placeholder and
                             * the adaptive stream is staged in
                             * scratch + 48 + 2*n */
} tile_enc_job;

/* Phase A1: sampled transform gate. The gate samples a
 * staggered 1/5 of the tile's pixels (every fifth column,
 * offset by one on odd rows, all rows sampled) and stores
 * the five transform estimates plus the gate4 winner and
 * runner-up in the job; the frame encoder aggregates the
 * estimates into the per-frame policy decision (gate4 vs
 * forced Ylift) before phase A2 generates any residuals.
 * The sampled histograms themselves are not kept. The grid
 * shape matters more than its density: sampling every row
 * with an odd column step mixes column parities and row
 * content, and on the bench footage this grid with the
 * split estimate picks transforms better than the original
 * two-stage gate (1/2-pixel sampling plus exact costing of
 * the top two) at a fraction of the encode cost -- denser
 * grids, margin-triggered densification and
 * margin-triggered exact costing were all measured and none
 * beat it (the exact 60-context tile cost is not the pooled
 * 234-context cost actually paid, so exacting near-ties
 * buys nothing). */

/* Per-frame tile-edge variant choice (v19). The variants
 * differ mostly not in the edge residuals themselves --
 * replicating W/N/NW or NE/NNE usually leaves the MED
 * prediction unchanged -- but in the activity band and
 * mode-shift bias context the edge symbols land in, and
 * in how their bias counts steer the shift state for
 * interior symbols. A plain edge-residual ent_cost sum
 * therefore mispicks (measured v036-size-b: it chooses
 * variant 1 on every bench clip, while the exact best
 * is 3 on pan/ball/demo, 2 on footage, 1 on texture).
 * What does separate the regimes is how smooth the edge
 * residuals are: when they are mostly zero (synthetic /
 * screen-like content) leaving NE/NNE at zero (variant
 * 3) wins by putting edge symbols in their own bias
 * context; at intermediate smoothness (camera footage)
 * zero W/N/NW with replicated far neighbours (variant
 * 2) wins; on rough content full replication (variant
 * 1) wins. So: simulate the mode-shift state over the
 * edge symbols of intra blocks (fresh per tile, as
 * coded) for each variant's shifted-residual ent_cost,
 * and apply the smoothness rule below with the cost as
 * a guardrail. Only ~1.6% of pixels are edge-affected,
 * so this serial pass is negligible next to phase A2.
 * ZVX_EDGE_FORCE=0..3 forces a variant for measurement. */
static int edge_choose(const uint8_t *rgb, const uint8_t *modes,
                       uint32_t w, uint32_t bw,
                       const tile_enc_job *jobs, size_t ntiles,
                       int tpolicy, int b01)
{
    uint64_t cost[4] = { 0, 0, 0, 0 };
    uint64_t edge_zero = 0, edge_n = 0;
    size_t t;
    {
        const char *e = getenv("ZVX_EDGE_FORCE");
        if (e != NULL) {
            int v = atoi(e);
            if (v >= 0 && v <= 3)
                return v;
        }
    }
    for (t = 0; t < ntiles; t++) {
        const tile_enc_job *job = &jobs[t];
        int dom = tpolicy ? DOM_YLIFT : job->gate_top[0];
        uint32_t lx, ly;
        /* v21: mirror the RGB mode-shift all-intra split. */
        int tile_all_intra = 1;
        mode_shift_state ms[4];
        if (modes != NULL) {
            uint32_t bx0 = job->tx0 / BLOCK_SIZE;
            uint32_t bx1 = (job->tx0 + job->tw - 1) / BLOCK_SIZE;
            uint32_t by0 = job->ty0 / BLOCK_SIZE;
            uint32_t by1 = (job->ty0 + job->th - 1) / BLOCK_SIZE;
            uint32_t bx, by;
            for (by = by0; by <= by1 && tile_all_intra; by++)
                for (bx = bx0; bx <= bx1; bx++)
                    if (modes[(size_t)by * bw + bx] != 0)
                        tile_all_intra = 0;
        }
        memset(ms, 0, sizeof(ms));
        for (ly = 0; ly < job->th; ly++) {
            /* Edge-affected columns only: the full row for
             * ly < 2, else lx in {0, 1, tw-1}. */
            uint32_t edge_lx[3] = { 0, 1, job->tw - 1 };
            uint32_t nedge = ly < 2 || job->tw <= 3
                                 ? job->tw
                                 : 3;
            uint32_t ei;
            for (ei = 0; ei < nedge; ei++) {
                uint32_t x, y;
                int nb0[7][3], cur[3];
                int k, variant;
                lx = ly < 2 || job->tw <= 3 ? ei : edge_lx[ei];
                x = job->tx0 + lx;
                y = job->ty0 + ly;
                if (modes != NULL &&
                    modes[(size_t)(y / BLOCK_SIZE) * bw +
                          x / BLOCK_SIZE] != 0)
                    continue;
                /* Neighbours in the tile domain, missing
                 * = 0; each variant then applies its own
                 * replication to a copy. */
                {
                    const uint8_t *cp =
                        rgb + ((size_t)y * w + x) * 3;
                    dom_forward(dom, cp[0], cp[1], cp[2], cur);
                }
                for (k = 0; k < 7; k++) {
                    int nx = (int)lx + NB_OFF[k][0];
                    int ny = (int)ly + NB_OFF[k][1];
                    int ok;
                    switch (k) {
                    case 0: ok = lx > 0; break;
                    case 1: ok = ly > 0; break;
                    case 2: ok = lx > 0 && ly > 0; break;
                    case 3: ok = lx + 1 < job->tw && ly > 0;
                        break;
                    case 4: ok = lx > 1; break;
                    case 5: ok = ly > 1; break;
                    default: ok = lx + 1 < job->tw && ly > 1;
                        break;
                    }
                    if (ok) {
                        const uint8_t *np =
                            rgb + ((size_t)(job->ty0 +
                                            (uint32_t)ny) * w +
                                   job->tx0 + (uint32_t)nx) * 3;
                        dom_forward(dom, np[0], np[1], np[2],
                                    nb0[k]);
                    } else {
                        nb0[k][0] = nb0[k][1] = nb0[k][2] = 0;
                    }
                }
                /* Variant 0's cost is never read by the
                 * decision below (only cost[1..3] and the
                 * variant-1 zero fraction), and its
                 * mode-shift state is independent, so
                 * simulating it was pure waste (v0.37). */
                for (variant = 1; variant < 4; variant++) {
                    int nb[7][3], pred3[3], k3[3];
                    int ctxbase3[3], ctxstep3[3], auxbase3[3];
                    int ch, r1 = 0;
                    memcpy(nb, nb0, sizeof(nb));
                    apply_edge(nb, lx, ly, job->tw, variant);
                    intra_pred3(nb, 1, dom == DOM_RGB, b01, pred3,
                                k3, ctxbase3, ctxstep3, auxbase3);
                    for (ch = 0; ch < 3; ch++) {
                        int r0 = cur[ch] - pred3[ch];
                        int msk = mode_shift_ctx(
                            k3[ch], auxbase3[ch],
                            dom == DOM_RGB, tile_all_intra);
                        int shift =
                            mode_shift_get(&ms[variant], msk);
                        int lo = (dom == DOM_RGB || ch == 0)
                                     ? 0
                                     : -255;
                        int r = mode_shift_clamps_lo(pred3[ch],
                                                     shift, lo)
                                    ? r0
                                    : r0 - shift;
                        if (ch == 2 && dom == DOM_YLIFT)
                            r -= cross_term(r1);
                        if (ch == 1)
                            r1 = r;
                        {
                            int cr = resid_wrap(
                                r, dom == DOM_RGB ? 255 : 510);
                            cost[variant] += ent_cost[abs(cr)];
                            if (variant == 1) {
                                edge_n++;
                                edge_zero += (cr == 0);
                            }
                        }
                        mode_shift_update(&ms[variant], msk,
                                          r0);
                    }
                }
            }
        }
    }
    if (edge_n == 0)
        return 1;
    /* Smoothness rule (see header comment): zero fraction
     * of variant-1 edge residuals, with the simulated
     * shifted-residual cost as a guardrail so a variant
     * whose edge residuals are genuinely much worse is
     * never picked. Thresholds sit in the wide gaps
     * between the measured regimes (zero fraction >= 0.85
     * pan/ball/demo, 0.57 footage, <= 0.03 texture/noise). */
    if (edge_zero * 4 >= edge_n * 3 &&
        cost[3] <= cost[1] + cost[1] / 50)
        return 3;
    if (edge_zero * 20 >= edge_n * 7 &&
        edge_zero * 4 < edge_n * 3 &&
        cost[2] <= cost[1] + cost[1] / 100)
        return 2;
    return 1;
}

static void tile_phase_a1(void *arg)
{
    tile_enc_job *job = (tile_enc_job *)arg;
    gate_state gs;
    int tile_mode = tile_mode_of(job->ref, job->modes, job->w,
                                 job->tx0, job->ty0, job->tw,
                                 job->th);

    memset(&gs, 0, sizeof(gs));
    gate_sample(job->rgb, job->ref, job->tframe, job->modes,
                job->mvs,
                job->w, job->h, job->tx0, job->ty0, job->tw,
                job->th, 5, 2, 0, 0, &gs, tile_mode);
    gate_sample(job->rgb, job->ref, job->tframe, job->modes,
                job->mvs,
                job->w, job->h, job->tx0, job->ty0, job->tw,
                job->th, 5, 2, 1, 1, &gs, tile_mode);
    gate_estimates(&gs, job->tw, job->th, job->gate_top,
                   job->est);
    job->dom = job->gate_top[0];
}

/* Phase A2: winner residuals under the frame's transform
 * policy. Under gate4 this is exactly the v13 phase A: the
 * sampled winner's residuals are generated directly, and
 * small tiles (<= 8192 pixels, where the dual pass is
 * cheap and the sample count is low) still exact-cost the
 * gate4 top two (full residuals + 60-context quantized
 * cross-entropy + exact table bytes, the proto-v018 tile
 * cost; ties to the sampled runner-up as in the
 * prototype). Under forced Ylift every tile codes as
 * DOM_YLIFT with a single candidate (no exact top-2: the
 * policy decision already aggregated the frame). The
 * winner's packed symbols (234 contexts) and 234-context
 * histogram are kept for pooling. */
static void tile_phase_a2(void *arg)
{
    tile_enc_job *job = (tile_enc_job *)arg;
    size_t n = (size_t)job->tw * job->th * 3;
    int top[2], k, ncand, win;
    /* Arena slots (see tile_enc_job): candidate 0 packs into
     * the packed slot, candidate 1 (small tiles only, n <=
     * 24576 symbols) overlays the counts slot, the transformed
     * tile overlays scratch, and the costing histogram has
     * its own slot. Nothing here allocates. */
    uint32_t *packed[2] = { job->packed, job->counts };
    int16_t *tcur = (int16_t *)job->scratch;
    uint64_t cost[2] = { UINT64_MAX, UINT64_MAX };
    size_t i;

    int tile_mode = tile_mode_of(job->ref, job->modes, job->w,
                                 job->tx0, job->ty0, job->tw,
                                 job->th);
    job->failed = 1;
    if (job->tpolicy) {
        top[0] = top[1] = DOM_YLIFT;
        ncand = 1;
    } else {
        top[0] = job->gate_top[0];
        top[1] = job->gate_top[1];
        ncand = (size_t)job->tw * job->th <= 8192 ? 2 : 1;
    }
    if (ncand == 1) {
        /* The winner is known up front, so its histogram is
         * accumulated inside tile_residuals (v0.21) and the
         * counts slot is zeroed here instead of after the
         * residual pass. Small tiles keep the old shape: the
         * counts slot is overlaid by candidate 1's packed
         * symbols, so the winner is histogrammed below. */
        if (job->hist & 1)
            memset(job->counts, 0,
                   (size_t)ZVX_NCTX234 * 1024 * sizeof(uint32_t));
        if (job->hist & 2)
            memset(job->newcounts, 0,
                   (size_t)(job->uni ? NC_TOTAL
                                      : NC_TOTAL_OLD) *
                       sizeof(uint32_t));
    }
    for (k = 0; k < ncand; k++) {
        int dom = top[k];
        if (dom != DOM_RGB)
            transform_tile_dom(job->rgb, job->w, job->tx0,
                               job->ty0, job->tw, job->th, dom,
                               tcur);
        tile_residuals(job->rgb, job->ref,
                       dom != DOM_RGB ? tcur : NULL, dom,
                       job->modes, job->mvs, job->w, job->h,
                       job->tx0, job->ty0, job->tw, job->th,
                       packed[k],
                       ncand == 1 ? job->counts : NULL,
                       ncand == 1 ? job->aux : NULL,
                       ncand == 1 ? job->newcounts : NULL,
                       ncand == 1 ? job->feat : NULL,
                       tile_mode, ncand == 1 ? job->hist : 0,
                       job->edge_variant, job->uni, job->b01);
        if (ncand == 2) {
            /* Histogram straight into the 60 contexts (through
             * the map) for the exact cost: the 60 table is a
             * quarter the size of the 234 table, and only the
             * winner needs its 234 histogram for pooling. The
             * counts are exactly the derived 60 counts. */
            memset(job->counts60, 0,
                   (size_t)ZVX_NCTX60 * 1024 * sizeof(uint32_t));
            for (i = 0; i < n; i++) {
                uint32_t pk = packed[k][i];
                job->counts60[((uint32_t)job->ctxmap[pk >> 16]
                               << 10) |
                              (pk & 0xffffu)]++;
            }
            cost[k] = exact_cost_counts(job->counts60,
                                        ZVX_NCTX60,
                                        dom_nsyms(dom), 1024,
                                        job->bits, NULL, NULL,
                                        NULL, NULL, NULL,
                                        TSET_GENERIC, 4, 0, 0, NULL, NULL);
            if (cost[k] == UINT64_MAX)
                return;
        }
    }
    win = ncand == 2 ? (cost[0] < cost[1] ? 0 : 1) : 0;
    job->dom = top[win];
    if (ncand == 2) {
        /* Small tile: regenerate the winner with histograms
         * and new-mode contexts fused (v13; the candidates
         * above were packed without them, and the tile is at
         * most 8192 pixels so the extra pass is cheap). The
         * residuals are identical to the candidate pass. */
        int dom = job->dom;
        if (dom != DOM_RGB)
            transform_tile_dom(job->rgb, job->w, job->tx0,
                               job->ty0, job->tw, job->th, dom,
                               tcur);
        if (job->hist & 1)
            memset(job->counts, 0,
                   (size_t)ZVX_NCTX234 * 1024 * sizeof(uint32_t));
        if (job->hist & 2)
            memset(job->newcounts, 0,
                   (size_t)(job->uni ? NC_TOTAL
                                      : NC_TOTAL_OLD) *
                       sizeof(uint32_t));
        tile_residuals(job->rgb, job->ref,
                       dom != DOM_RGB ? tcur : NULL, dom,
                       job->modes, job->mvs, job->w, job->h,
                       job->tx0, job->ty0, job->tw, job->th,
                       job->packed, job->counts, job->aux,
                       job->newcounts, job->feat, tile_mode,
                       job->hist, job->edge_variant, job->uni, job->b01);
    }
    job->failed = 0;
}

/* Tile cross-entropies under both entropy modes (v13),
 * computed in parallel after pooling: qent_old under the
 * chosen 60/234 scheme, qent_new under the pooled
 * flag/mag/sign/tail frequencies, each summed from the
 * tile histograms for large tiles (the v0.21 shape) or per
 * symbol for small ones. The raw-fallback decision per
 * mode is qent_bytes + stream overhead >= raw bytes. The
 * frame encoder exact-costs the two modes from these
 * (tables of transforms with a coded tile, plus per tile
 * min(raw, qent_bytes + overhead)); phase B then encodes
 * the winning mode, with the actual-stream-length raw
 * fallback as a backstop. */
static void tile_qent(void *arg)
{
    tile_enc_job *job = (tile_enc_job *)arg;
    size_t n = (size_t)job->tw * job->th * 3;
    uint64_t qo = 0, qn = 0, qsign = 0;
    size_t i, nz = 0, tailn = 0;
    /* v0.43: the union-row qent below now covers every
     * winner scheme (mag 6 / sign 6 / tail 4/5 / flag 6
     * regroupings added; texture winners hit the old
     * per-symbol fallback). Same integer sums. */
    int large_qent = n >= 65536;

    if (large_qent) {
        int nsyms = dom_nsyms(job->dom);
        int c, s2, u;
        const uint32_t *nc = job->newcounts;
        const uint32_t *pf = job->pfc_new;
        for (c = 0; job->want != 1 && c < ZVX_NCTX234; c++) {
            const uint32_t *cc = job->counts + ((size_t)c << 10);
            const uint32_t *pfc =
                job->packed_fc +
                ((size_t)(job->scheme ? c : job->ctxmap[c])
                 << 10);
            uint16_t present[ZVX_SYMS_YCOCG];
            int npresent, j;
            npresent = present_scan(cc, nsyms, present, NULL);
            for (j = 0; j < npresent; j++) {
                s2 = present[j];
                qo += (uint64_t)cc[s2] *
                      job->bits[pfc[s2] & 0x1fffu];
            }
        }
        /* New mode: sum the union counts through the chosen
         * scheme's context map (v17). */
        if (job->want != 0) {
            if (job->win_scheme[0] == 2 && job->uni) {
                /* Flag 2 rows are summations of the flag45
                 * lo wmag7 split and the hi union (v0.46);
                 * same integer sum, regrouped. */
                int fr, hi, w7, n3, ph;
                for (fr = 0; fr < 2304; fr++)
                    for (w7 = 0; w7 < 7; w7++)
                        for (ph = 0; ph < 2; ph++) {
                            const uint32_t *row =
                                nc + NC_FLAG45EXT_OFF +
                                (size_t)((fr * 7 + w7) * 2 +
                                         ph) *
                                    2;
                            const uint32_t *pfc;
                            if (!(row[0] | row[1]))
                                continue;
                            pfc = pf + PFC_FLAG_OFF +
                                  (size_t)((fr / 6) * 7 + w7) * 2;
                            nz += row[1];
                            qn += (uint64_t)row[0] *
                                      job->bits[pfc[0] &
                                                0x1fffu] +
                                  (uint64_t)row[1] *
                                      job->bits[pfc[1] &
                                                0x1fffu];
                        }
                for (hi = 0; hi < 18; hi++)
                    for (w7 = 0; w7 < 7; w7++)
                        for (n3 = 0; n3 < 3; n3++)
                            for (ph = 0; ph < 2; ph++) {
                                const uint32_t *row =
                                    nc + NC_FLAG45_OFF +
                                    (size_t)(4608 +
                                             ((hi * 7 + w7) * 3 +
                                              n3) *
                                                 2 +
                                             ph) *
                                        2;
                                const uint32_t *pfc;
                                if (!(row[0] | row[1]))
                                    continue;
                                pfc = pf + PFC_FLAG_OFF +
                                      (size_t)(2688 + hi * 7 +
                                               w7) *
                                          2;
                                nz += row[1];
                                qn += (uint64_t)row[0] *
                                          job->bits[pfc[0] &
                                                    0x1fffu] +
                                      (uint64_t)row[1] *
                                          job->bits[pfc[1] &
                                                    0x1fffu];
                            }
            } else if (job->win_scheme[0] == 2) {
                for (u = 0; u < 2814; u++) {
                    const uint32_t *row =
                        nc + NC_FLAG2_OFF + (size_t)u * 2;
                    if (row[0] | row[1]) {
                        const uint32_t *pfc =
                            pf + PFC_FLAG_OFF + (size_t)u * 2;
                        nz += row[1];
                        qn += (uint64_t)row[0] *
                                  job->bits[pfc[0] & 0x1fffu] +
                              (uint64_t)row[1] *
                                  job->bits[pfc[1] & 0x1fffu];
                    }
                }
            } else {
                /* Schemes 0/1/3/4/5 from the flag45 union
                 * rows (v0.39 layout); scheme 1's hi rows
                 * come from flag 2's hi rows. Same integer
                 * sum, regrouped. */
                int fr, hi, w7, n3, ph;
                for (fr = 0; fr < 2304; fr++)
                  for (w7 = 0; w7 < (job->uni ? 7 : 1); w7++)
                    for (ph = 0; ph < 2; ph++) {
                        const uint32_t *row =
                            nc + (job->uni
                                      ? NC_FLAG45EXT_OFF
                                      : NC_FLAG45_OFF) +
                            (size_t)((job->uni
                                          ? (fr * 7 + w7) * 2
                                          : fr * 2) +
                                     ph) *
                                2;
                        int ctx;
                        const uint32_t *pfc;
                        if (!(row[0] | row[1]))
                            continue;
                        ctx = job->win_scheme[0] >= 4
                                  ? fr * 2 + ph
                              : job->win_scheme[0] == 0
                                  ? fr / 6
                                  : fr;
                        pfc = pf + PFC_FLAG_OFF +
                              (size_t)ctx * 2;
                        nz += row[1];
                        qn += (uint64_t)row[0] *
                                  job->bits[pfc[0] & 0x1fffu] +
                              (uint64_t)row[1] *
                                  job->bits[pfc[1] & 0x1fffu];
                    }
                if (job->win_scheme[0] == 7) {
                    for (u = 0; u < 2160; u++) {
                        const uint32_t *row =
                            nc + (job->uni ? NC_FLAG7HI_OFF
                                           : NC_FLAG7HI_OLD_OFF) +
                            (size_t)u * 2;
                        if (row[0] | row[1]) {
                            const uint32_t *pfc =
                                pf + PFC_FLAG_OFF +
                                (size_t)(4608 + u) * 2;
                            nz += row[1];
                            qn += (uint64_t)row[0] *
                                      job->bits[pfc[0] &
                                                0x1fffu] +
                                  (uint64_t)row[1] *
                                      job->bits[pfc[1] &
                                                0x1fffu];
                        }
                    }
                } else if (job->win_scheme[0] == 6) {
                    /* Flag 6 hi rows are the nemag5-bit sums
                     * of flag 7 hi on uni frames (histogrammed
                     * directly on small frames); regroup by
                     * the source row either way. */
                    if (job->uni) {
                        for (u = 0; u < 2160; u++) {
                            const uint32_t *row =
                                nc + NC_FLAG7HI_OFF +
                                (size_t)u * 2;
                            if (row[0] | row[1]) {
                                const uint32_t *pfc =
                                    pf + PFC_FLAG_OFF +
                                    (size_t)(4608 +
                                             ((u >> 2) << 1) +
                                             (u & 1)) *
                                        2;
                                nz += row[1];
                                qn += (uint64_t)row[0] *
                                          job->bits[pfc[0] &
                                                    0x1fffu] +
                                      (uint64_t)row[1] *
                                          job->bits[pfc[1] &
                                                    0x1fffu];
                            }
                        }
                    } else {
                        for (u = 0; u < 1080; u++) {
                            const uint32_t *row =
                                nc + NC_FLAG6HI_OLD_OFF +
                                (size_t)u * 2;
                            if (row[0] | row[1]) {
                                const uint32_t *pfc =
                                    pf + PFC_FLAG_OFF +
                                    (size_t)(4608 + u) * 2;
                                nz += row[1];
                                qn += (uint64_t)row[0] *
                                          job->bits[pfc[0] &
                                                    0x1fffu] +
                                      (uint64_t)row[1] *
                                          job->bits[pfc[1] &
                                                    0x1fffu];
                            }
                        }
                    }
                } else if (job->win_scheme[0] == 1 && job->uni) {
                    for (hi = 0; hi < 18; hi++)
                        for (w7 = 0; w7 < 7; w7++)
                            for (n3 = 0; n3 < 3; n3++)
                                for (ph = 0; ph < 2; ph++) {
                                    const uint32_t *row =
                                        nc + NC_FLAG45_OFF +
                                        (size_t)(4608 +
                                                 ((hi * 7 +
                                                   w7) *
                                                      3 +
                                                  n3) *
                                                     2 +
                                                 ph) *
                                            2;
                                    const uint32_t *pfc;
                                    if (!(row[0] | row[1]))
                                        continue;
                                    pfc = pf + PFC_FLAG_OFF +
                                          (size_t)(2304 +
                                                   hi * 7 + w7) *
                                              2;
                                    nz += row[1];
                                    qn +=
                                        (uint64_t)row[0] *
                                            job->bits[pfc[0] &
                                                      0x1fffu] +
                                        (uint64_t)row[1] *
                                            job->bits[pfc[1] &
                                                      0x1fffu];
                                }
                } else if (job->win_scheme[0] == 1) {
                    for (u = 0; u < 126; u++) {
                        const uint32_t *row =
                            nc + NC_FLAG2_OFF +
                            (size_t)(2688 + u) * 2;
                        if (row[0] | row[1]) {
                            const uint32_t *pfc =
                                pf + PFC_FLAG_OFF +
                                (size_t)(2304 + u) * 2;
                            nz += row[1];
                            qn +=
                                (uint64_t)row[0] *
                                    job->bits[pfc[0] &
                                              0x1fffu] +
                                (uint64_t)row[1] *
                                    job->bits[pfc[1] &
                                              0x1fffu];
                        }
                    }
                } else
                    for (hi = 0; hi < 18; hi++)
                        for (w7 = 0; w7 < 7; w7++)
                            for (n3 = 0; n3 < 3; n3++)
                                for (ph = 0; ph < 2; ph++) {
                                    const uint32_t *row =
                                        nc + NC_FLAG45_OFF +
                                        (size_t)(4608 +
                                                 ((hi * 7 + w7) *
                                                      3 +
                                                  n3) *
                                                         2 +
                                                     ph) *
                                            2;
                                    int ctx;
                                    const uint32_t *pfc;
                                    if (!(row[0] | row[1]))
                                        continue;
                                    ctx =
                                        job->win_scheme[0] == 5
                                            ? (2304 + hi * 15 +
                                               wmag5_from7(w7) *
                                                   3 +
                                               n3) *
                                                      2 +
                                                  ph
                                        : job->win_scheme[0] ==
                                                  4
                                            ? (2304 + hi * 9 +
                                               wmag3_from7(w7) *
                                                   3 +
                                               n3) *
                                                      2 +
                                                  ph
                                        : job->win_scheme[0] ==
                                                  3
                                            ? 2304 + hi * 9 +
                                                  wmag3_from7(
                                                      w7) *
                                                      3 +
                                                  n3
                                            : 384 + hi;
                                    pfc = pf + PFC_FLAG_OFF +
                                          (size_t)ctx * 2;
                                    nz += row[1];
                                    qn +=
                                        (uint64_t)row[0] *
                                            job->bits
                                                [pfc[0] &
                                                 0x1fffu] +
                                        (uint64_t)row[1] *
                                            job->bits
                                                [pfc[1] &
                                                 0x1fffu];
                                }
            }
            if (job->win_scheme[1] == 7) {
                for (u = 0; u < 756; u++) {
                    const uint32_t *row =
                        nc + (job->uni ? NC_MAG7_OFF
                                       : NC_MAG7_OLD_OFF) +
                        (size_t)u * ZVX_MAG_SYMS;
                    const uint32_t *pfc =
                        pf + PFC_MAG_OFF + (size_t)u * 16;
                    for (s2 = 0; s2 < ZVX_MAG_SYMS; s2++)
                        if (row[s2])
                            qn += (uint64_t)row[s2] *
                                  job->bits[pfc[s2] & 0x1fffu];
                }
            } else if (job->win_scheme[1] == 1) {
                /* Mag 1 rows are the phase sums of mag 7
                 * on uni frames (v0.43: mag 1 is not
                 * histogrammed there); the same integer sum
                 * regrouped by mag-7 row. Small frames
                 * histogram mag 1 directly. */
                for (u = 0; u < (job->uni ? 756 : 378); u++) {
                    const uint32_t *row =
                        nc + (job->uni ? NC_MAG7_OFF
                                       : NC_MAG1_OFF) +
                        (size_t)u * ZVX_MAG_SYMS;
                    const uint32_t *pfc =
                        pf + PFC_MAG_OFF +
                        (size_t)(job->uni ? (u >> 1) : u) * 16;
                    for (s2 = 0; s2 < ZVX_MAG_SYMS; s2++)
                        if (row[s2])
                            qn += (uint64_t)row[s2] *
                                  job->bits[pfc[s2] & 0x1fffu];
                }
            } else if (!job->uni &&
                       job->win_scheme[1] == 6) {
                for (u = 0; u < 8820; u++) {
                    const uint32_t *row =
                        nc + NC_MAG56_OLD_OFF +
                        (size_t)u * ZVX_MAG_SYMS;
                    const uint32_t *pfc =
                        pf + PFC_MAG_OFF + (size_t)u * 16;
                    for (s2 = 0; s2 < ZVX_MAG_SYMS; s2++)
                        if (row[s2])
                            qn += (uint64_t)row[s2] *
                                  job->bits[pfc[s2] & 0x1fffu];
                }
            } else if (!job->uni &&
                       job->win_scheme[1] == 5) {
                for (u = 0; u < 8820; u++) {
                    const uint32_t *row =
                        nc + NC_MAG56_OLD_OFF +
                        (size_t)u * ZVX_MAG_SYMS;
                    const uint32_t *pfc =
                        pf + PFC_MAG_OFF +
                        (size_t)((u / 35) * 21 +
                                 ((u % 35) / 5) * 3 +
                                 mag3_from5(u % 5)) *
                            16;
                    for (s2 = 0; s2 < ZVX_MAG_SYMS; s2++)
                        if (row[s2])
                            qn += (uint64_t)row[s2] *
                                  job->bits[pfc[s2] & 0x1fffu];
                }
            } else if (!job->uni) {
                int b, w7, n3;
                for (b = 0; b < 252; b++)
                    for (w7 = 0; w7 < 7; w7++)
                        for (n3 = 0; n3 < 3; n3++) {
                            const uint32_t *row =
                                nc + NC_MAG4_OLD_OFF +
                                (size_t)(b * 21 + w7 * 3 + n3) *
                                    ZVX_MAG_SYMS;
                            int ctx =
                                job->win_scheme[1] == 4
                                    ? b * 21 + w7 * 3 + n3
                                : job->win_scheme[1] == 3
                                    ? b * 15 +
                                          wmag5_from7(w7) * 3 + n3
                                : job->win_scheme[1] == 2
                                    ? b * 7 + w7
                                    : b;
                            const uint32_t *pfc =
                                pf + PFC_MAG_OFF +
                                (size_t)ctx * 16;
                            for (s2 = 0; s2 < ZVX_MAG_SYMS;
                                 s2++)
                                if (row[s2])
                                    qn +=
                                        (uint64_t)row[s2] *
                                        job->bits[pfc[s2] &
                                                  0x1fffu];
                        }
            } else {
                /* Schemes 0/2/3/4/5/6 from the mag union
                 * rows (v0.41 layout): qn is the same
                 * integer sum, regrouped by the union
                 * context's scheme context (scheme 6 keeps
                 * the v0.40 regrouping). */
                int b, w7, ne5, n3;
                for (b = 0; b < 252; b++)
                    for (w7 = 0; w7 < 7; w7++)
                        for (ne5 = 0; ne5 < 5; ne5++)
                            for (n3 = 0; n3 < 3; n3++) {
                                const uint32_t *row =
                                    nc + NC_MAGU_OFF +
                                    (size_t)(((b * 7 + w7) *
                                                  15 +
                                              ne5 * 3 + n3) *
                                             ZVX_MAG_SYMS);
                                int ctx =
                                    job->win_scheme[1] == 6
                                        ? b * 35 + w7 * 5 + ne5
                                    : job->win_scheme[1] == 5
                                        ? b * 21 + w7 * 3 +
                                              mag3_from5(ne5)
                                    : job->win_scheme[1] == 4
                                        ? b * 21 + w7 * 3 + n3
                                    : job->win_scheme[1] == 3
                                        ? b * 15 +
                                              wmag5_from7(w7) *
                                                  3 +
                                              n3
                                    : job->win_scheme[1] == 2
                                        ? b * 7 + w7
                                        : b;
                                const uint32_t *pfc =
                                    pf + PFC_MAG_OFF +
                                    (size_t)ctx * 16;
                                for (s2 = 0;
                                     s2 < ZVX_MAG_SYMS;
                                     s2++)
                                    if (row[s2])
                                        qn +=
                                            (uint64_t)row[s2] *
                                            job->bits
                                                [pfc[s2] &
                                                 0x1fffu];
                            }
            }
            if (job->win_scheme[2] == 8 && job->uni) {
                /* Sign 8 rows are summations of the mega
                 * union's wwsign3 split (v0.46); same
                 * integer sum, regrouped over present
                 * rows only. */
                const uint32_t *mega = nc + NC_SIGN_MEGA_OFF;
                int uidx;
                for (uidx = next_present_row(mega,
                                             SIGN_MEGA_NCTX, 0);
                     uidx < SIGN_MEGA_NCTX;
                     uidx = next_present_row(mega,
                                             SIGN_MEGA_NCTX,
                                             uidx + 1)) {
                    const uint32_t *row =
                        mega + (size_t)uidx * 2;
                    const uint32_t *pfc;
                    int t = uidx, ww3, nn3, ech, base;
                    ww3 = t % 3; t /= 3;
                    t >>= 1;          /* nmg */
                    t /= 3;           /* ws3 */
                    nn3 = t % 3; t /= 3;
                    t >>= 2;          /* cm4 */
                    ech = t % 3;
                    base = t / 3;
                    pfc = pf + PFC_SIGN_OFF +
                          (size_t)(((base * 9 + ech * 3 +
                                     nn3) *
                                        3 +
                                    ww3) *
                                   2);
                    qsign += (uint64_t)row[0] *
                              job->bits[pfc[0] & 0x1fffu] +
                          (uint64_t)row[1] *
                              job->bits[pfc[1] & 0x1fffu];
                }
            } else if (job->win_scheme[2] == 8) {
                /* Sign 8 rows are histogrammed in place
                 * on small frames. */
                for (u = 0; u < 7290; u++) {
                    const uint32_t *row =
                        nc + NC_SIGN8_OLD_OFF +
                        (size_t)u * 2;
                    if (row[0] | row[1]) {
                        const uint32_t *pfc =
                            pf + PFC_SIGN_OFF + (size_t)u * 2;
                        qsign += (uint64_t)row[0] *
                                  job->bits[pfc[0] & 0x1fffu] +
                              (uint64_t)row[1] *
                                  job->bits[pfc[1] & 0x1fffu];
                    }
                }
            } else if (!job->uni && job->win_scheme[2] == 6) {
                for (u = 0; u < 9720; u++) {
                    const uint32_t *row =
                        nc + NC_SIGN6_OLD_OFF + (size_t)u * 2;
                    if (row[0] | row[1]) {
                        const uint32_t *pfc =
                            pf + PFC_SIGN_OFF + (size_t)u * 2;
                        qsign += (uint64_t)row[0] *
                                  job->bits[pfc[0] & 0x1fffu] +
                              (uint64_t)row[1] *
                                  job->bits[pfc[1] & 0x1fffu];
                    }
                }
            } else if (!job->uni && job->win_scheme[2] == 7) {
                /* Sign 7 from the sign-6 rows: ctx =
                 * (u >> 2) * 2 + (u & 1). */
                for (u = 0; u < 9720; u++) {
                    const uint32_t *row =
                        nc + NC_SIGN6_OLD_OFF + (size_t)u * 2;
                    if (row[0] | row[1]) {
                        const uint32_t *pfc =
                            pf + PFC_SIGN_OFF +
                            (size_t)((u >> 2) * 2 + (u & 1)) * 2;
                        qsign += (uint64_t)row[0] *
                                  job->bits[pfc[0] & 0x1fffu] +
                              (uint64_t)row[1] *
                                  job->bits[pfc[1] & 0x1fffu];
                    }
                }
            } else {
                /* All sign schemes from the mega union
                 * rows (v0.39 layout); same integer sum,
                 * regrouped. */
                int base, ech, cm4, nn3, ws3, nmg, ww3;
                for (base = 0; base < 270; base++)
                    for (ech = 0; ech < 3; ech++)
                        for (cm4 = 0; cm4 < 4; cm4++)
                            for (nn3 = 0; nn3 < 3; nn3++)
                                for (ws3 = 0; ws3 < 3; ws3++)
                                    for (nmg = 0;
                                         nmg < (job->uni ? 2 : 1);
                                         nmg++)
                                    for (ww3 = 0;
                                         ww3 < (job->uni ? 3 : 1);
                                         ww3++) {
                                    const uint32_t *row =
                                        nc + NC_SIGN_MEGA_OFF +
                                        (size_t)((((((base * 3 +
                                                      ech) *
                                                         4 +
                                                     cm4) *
                                                        9 +
                                                    nn3 * 3 +
                                                    ws3) *
                                                       (job->uni
                                                            ? 2
                                                            : 1) +
                                                   nmg) *
                                                      (job->uni
                                                           ? 3
                                                           : 1) +
                                                  ww3) *
                                                 2);
                                    int ctx;
                                    const uint32_t *pfc;
                                    if (!(row[0] | row[1]))
                                        continue;
                                    ctx =
                                        job->win_scheme[2] == 0
                                            ? base
                                        : job->win_scheme[2] ==
                                                  1
                                            ? base * 9 +
                                                  ech * 3 +
                                                  curmag3_from4(
                                                      cm4)
                                        : job->win_scheme[2] ==
                                                  2
                                            ? base * 6 +
                                                  ws3 * 2 +
                                                  (cm4 == 3)
                                        : job->win_scheme[2] ==
                                                  3
                                            ? base * 9 +
                                                  ech * 3 + nn3
                                        : job->win_scheme[2] ==
                                                  4
                                            ? base * 9 +
                                                  nn3 * 3 + ws3
                                        : job->win_scheme[2] ==
                                                  7
                                            ? (base * 9 +
                                               nn3 * 3 + ws3) *
                                                      2 +
                                                  nmg
                                        : job->win_scheme[2] ==
                                                  6
                                            ? ((base * 9 +
                                                nn3 * 3 + ws3) *
                                                       2 +
                                               (cm4 == 3)) *
                                                      2 +
                                                  nmg
                                            : (base * 9 +
                                               nn3 * 3 + ws3) *
                                                      2 +
                                                  (cm4 == 3);
                                    pfc = pf + PFC_SIGN_OFF +
                                          (size_t)ctx * 2;
                                    qsign +=
                                        (uint64_t)row[0] *
                                            job->bits
                                                [pfc[0] &
                                                 0x1fffu] +
                                        (uint64_t)row[1] *
                                            job->bits
                                                [pfc[1] &
                                                 0x1fffu];
                                }
            }
            if (job->win_scheme[3] >= 4) {
                /* Tail 5 is the tail45 union in place;
                 * tail 4 sums its nwnz bit (v0.43). */
                for (u = 0; u < 1200; u++) {
                    const uint32_t *row =
                        nc + (job->uni ? NC_TAIL4_OFF
                                       : NC_TAIL4_OLD_OFF) +
                        (size_t)u * ZVX_TAIL_SYMS;
                    const uint32_t *pfc =
                        pf + PFC_TAIL_OFF +
                        (size_t)(job->win_scheme[3] == 5
                                     ? u
                                     : (u >> 1)) *
                            512;
                    uint16_t present[ZVX_TAIL_SYMS];
                    int npresent = present_scan(
                        row, ZVX_TAIL_SYMS, present, NULL);
                    int j;
                    for (j = 0; j < npresent; j++) {
                        s2 = present[j];
                        tailn += row[s2];
                        qn += (uint64_t)row[s2] *
                              job->bits[pfc[s2] & 0x1fffu];
                    }
                }
            } else {
                /* All tail schemes from the tail-3 rows
                 * (v0.39 layout); same integer sum,
                 * regrouped. */
                int base, grad, nm5, w5;
                for (base = 0; base < 12; base++)
                    for (grad = 0; grad < 2; grad++)
                        for (nm5 = 0; nm5 < 5; nm5++)
                            for (w5 = 0; w5 < 5; w5++) {
                                int u3 =
                                    ((base * 10 + grad * 5 +
                                      nm5) *
                                         5 +
                                     w5);
                                const uint32_t *row =
                                    nc +
                                    (job->uni ? NC_TAIL3_OFF
                                              : NC_TAIL3_OLD_OFF) +
                                    (size_t)u3 *
                                        ZVX_TAIL_SYMS;
                                int ctx =
                                    job->win_scheme[3] == 3
                                        ? u3
                                    : job->win_scheme[3] == 2
                                        ? base * 10 +
                                              grad * 5 + nm5
                                    : job->win_scheme[3] == 1
                                        ? base * 10 +
                                              grad * 5 + w5
                                        : base;
                                const uint32_t *pfc =
                                    pf + PFC_TAIL_OFF +
                                    (size_t)ctx * 512;
                                uint16_t present[ZVX_TAIL_SYMS];
                                int npresent = present_scan(
                                    row, ZVX_TAIL_SYMS,
                                    present, NULL);
                                int j;
                                for (j = 0; j < npresent; j++) {
                                    s2 = present[j];
                                    tailn += row[s2];
                                    qn += (uint64_t)row[s2] *
                                          job->bits
                                              [pfc[s2] &
                                               0x1fffu];
                                }
                            }
            }
        }
    } else {
        const uint32_t *pf = job->pfc_new;
        uint32_t lx = 0, ly = 0;
        int ch = 0;
        for (i = 0; i < n; i++) {
            uint32_t pk = job->packed[i];
            uint32_t sym = pk & 0xffffu;
            uint32_t ctx = pk >> 16;
            uint32_t aux = job->aux[i];
            uint32_t ctxo = job->scheme ? ctx : job->ctxmap[ctx];
            int wmag7, wsign3, nmag3, nnsign3;
            if (job->want != 1)
                qo += job->bits[job->packed_fc[(ctxo << 10) |
                                               sym] &
                                0x1fffu];
            if (job->want != 0) {
                uint32_t ft = job->feat[i];
                wmag7 = (int)(ft & 7u);
                wsign3 = (int)((ft >> 3) & 3u);
                nmag3 = (int)((ft >> 5) & 3u);
                nnsign3 = (int)((ft >> 7) & 3u);
                (void)lx; (void)ly;
                qn += job->bits[pf[PFC_FLAG_OFF +
                                   (size_t)flag_scheme_ctx_aux(
                                       (int)(aux & 0xfffu), wmag7,
                                       nmag3, (int)((ft >> 12) & 1u),
                                       job->win_scheme[0],
                                       lx >= 2 &&
                                           (job->packed[i - 6] &
                                            0xffffu) != 0,
                                       ((ft >> 13) & 7u) != 0) *
                                           2 +
                                       (sym != 0)] &
                                0x1fffu];
                if (sym != 0) {
                    uint32_t mag = (sym + 1) >> 1;
                    qn += job->bits[pf[PFC_MAG_OFF +
                                       (size_t)mag_scheme_ctx_comp(
                                           mag_base_from234(ctx,
                                                            ch),
                                           (int)((job->feat[i] >> 9) & 7u),
                                           wmag7,
                                           job->win_scheme[1] == 6
                                               ? (int)((ft >> 13) & 7u)
                                           : job->win_scheme[1] == 5
                                               ? mag3_from5(
                                                     (int)((ft >> 13) &
                                                           7u))
                                               : nmag3,
                                           job->win_scheme[1],
                                           (int)((ft >> 12) & 1u)) *
                                               16 +
                                           (mag < ZVX_MAG_CAP
                                                ? mag
                                                : ZVX_MAG_CAP)] &
                                    0x1fffu];
                    qsign += job->bits[pf[PFC_SIGN_OFF +
                                       (size_t)sign_scheme_ctx_aux(
                                           (int)((aux >> 12) &
                                                 0xfffu),
                                           wsign3, nnsign3,
                                           job->win_scheme[2],
                                           ly > 0 &&
                                               (job->packed[i - (size_t)job->tw * 3] &
                                                0xffffu) >= 3,
                                           lx >= 2 &&
                                                   (job->packed[i - 6] &
                                                    0xffffu) != 0
                                               ? 1 +
                                                     (int)(job->packed[i - 6] &
                                                           1u)
                                               : 0) *
                                               2 +
                                           (sym & 1u)] &
                                    0x1fffu];
                    if (mag >= ZVX_MAG_CAP)
                        qn += job->bits[pf[PFC_TAIL_OFF +
                                           (size_t)tail_scheme_ctx_comp(
                                               (int)((aux >> 24) &
                                                     0xfu),
                                               ctx < 216
                                                   ? (int)(ctx & 1u)
                                                   : 0,
                                               wmag7,
                                               (job->win_scheme[3] >= 4
                                                    ? (lx + 1 < job->tw &&
                                                               ly > 0
                                                           ? mag5_of_sym(
                                                                 job->packed[i + 3 - (size_t)job->tw * 3] &
                                                                 0xffffu)
                                                           : 0)
                                                    : ly > 0
                                                          ? mag5_of_sym(
                                                                job->packed[i - (size_t)job->tw * 3] &
                                                                0xffffu)
                                                          : 0),
                                               job->win_scheme[3],
                                               lx > 0 && ly > 0 &&
                                                   (job->packed[i - 3 - (size_t)job->tw * 3] &
                                                    0xffffu) != 0) *
                                                   512 +
                                           (mag - ZVX_MAG_CAP)] &
                                        0x1fffu];
                }
            }
            if (++ch == 3) {
                ch = 0;
                if (++lx == job->tw) {
                    lx = 0;
                    ly++;
                }
            }
        }
    }
    if (!large_qent && job->want != 0) {
        /* Small-tile nz/tailn for the fused phase B (the
         * large-tile path accumulated them from the union
         * counts above). */
        for (i = 0; i < n; i++) {
            uint32_t sym = job->packed[i] & 0xffffu;
            nz += sym != 0;
            tailn += sym != 0 && (sym + 1) / 2 >= ZVX_MAG_CAP;
        }
    }
    job->nz = nz;
    job->tailn = tailn;
    job->qent_old = qo;
    qn += qsign;
    job->qent_new = qn;
    job->qent_sign = qsign;
    job->raw_old =
        (qo + 8 * COST_SCALE - 1) / (8 * COST_SCALE) +
                TILE_STREAM_OLD >=
            n;
    job->raw_new =
        (qn + 8 * COST_SCALE - 1) / (8 * COST_SCALE) +
                TILE_STREAM_NEW >=
            n;
}

/* Fused new-mode tile encode (v13): one reverse pass over
 * the packed symbols encodes all four sub-streams at once
 * (flag per symbol, mag/sign per nonzero, tail per escape),
 * instead of staging each type and re-scanning. The streams
 * produced are byte-identical to the staged path: same lane
 * assignment (symbol index in its stream & 3), same renorm
 * arithmetic, renorm bytes written backward into per-stream
 * regions of the tmp slot and assembled in flag/mag/sign/
 * tail order. Returns the body length, 0 when the body
 * reaches the raw size, or (size_t)-1 when a renorm region
 * would overflow (the caller then takes the staged path;
 * region sizes are count + 64, so this needs a stream whose
 * renorm bytes exceed its symbol count, i.e. near-raw
 * content the raw decision almost always catches first). */
#define FUSED_STEP(ST, BUF, POS, PFC)                              \
    do {                                                           \
        uint32_t pfc_ = (PFC);                                     \
        uint32_t f_ = pfc_ & 0x1fffu;                              \
        uint32_t x_ = (ST);                                        \
        uint32_t xmax_ = (ZVX_RANS_L >> 4) * f_;                   \
        uint32_t q_, r_;                                           \
        /* Renorm is at most two bytes: the state entering
         * the step is < 2^31 + 2^12 (q < 2^19 after the previous
         * step, state = q << 12 + r + cum) and xmax >=
         * (L >> 4) = 2^19 for f >= 1, so two shifts always
         * bring x below xmax. If-if replaces the loop, as
         * in the decoder. Same bytes, same failure point. */ \
        if (ZVX_UNLIKELY(x_ >= xmax_)) {                           \
            if ((POS) == (BUF))                                    \
                return (size_t)-1;                                 \
            *--(POS) = (uint8_t)(x_ & 0xffu);                      \
            x_ >>= 8;                                              \
            if (x_ >= xmax_) {                                     \
                if ((POS) == (BUF))                                \
                    return (size_t)-1;                             \
                *--(POS) = (uint8_t)(x_ & 0xffu);                  \
                x_ >>= 8;                                          \
            }                                                      \
        }                                                          \
        q_ = (uint32_t)(((uint64_t)x_ * inv[f_]) >> 32);           \
        r_ = x_ - q_ * f_;                                         \
        if (ZVX_UNLIKELY(r_ >= f_)) {                              \
            q_--;                                                  \
            r_ += f_;                                              \
        }                                                          \
        (ST) = (q_ << ZVX_RANS_PROB_BITS) + r_ + (pfc_ >> 13);     \
    } while (0)

#if ZVX_HAVE_AVX2_RT
static size_t encode_new_fused_avx2(tile_enc_job *, size_t,
                                    uint8_t *);
#endif
static inline __attribute__((always_inline)) size_t
encode_new_fused_impl(tile_enc_job *job, size_t n,
                      uint8_t *body, const int FS,
                      const int MS, const int SS,
                      const int TS, const int SKIP_SIGN)
{
    const uint32_t *nc = job->newcounts;
    const uint32_t *pf = job->pfc_new;
    const uint64_t *inv = zvx_rans_reciprocals();
    uint8_t *tmp = (uint8_t *)job->tmp;
    size_t nz = job->nz, tailn = job->tailn, i;
    size_t cap[4], pos[4], body_pos = 0;
    uint8_t *buf[4], *wpos[4];
    uint32_t st[4][4];
    int t, li;
    size_t nz_idx, tail_idx;

    (void)nc; /* nz/tailn counted by tile_qent (v0.35) */
    cap[0] = n + 64;
    cap[1] = nz + 64;
    cap[2] = nz + 64;
    cap[3] = tailn + 64;
    if (cap[0] + cap[1] + cap[2] + cap[3] > 4 * n)
        return (size_t)-1;
    pos[0] = 0;
    for (t = 1; t < 4; t++)
        pos[t] = pos[t - 1] + cap[t - 1];
    for (t = 0; t < 4; t++) {
        buf[t] = tmp + pos[t];
        wpos[t] = buf[t] + cap[t];
        for (li = 0; li < 4; li++)
            st[t][li] = ZVX_RANS_L;
    }
    nz_idx = nz;
    tail_idx = tailn;
    /* Flag lane states in rotating locals (v0.30, as the
     * decoder's xst rotation): symbol i uses lane i & 3 and
     * the reverse loop visits lanes in strict rotation, so
     * fst0 is always the current lane; mag/sign/tail lanes
     * depend on the nonzero/escape counts and keep the
     * indexed form. Renorm bytes go through a local wpos
     * for the flag stream too. Same states, same bytes
     * (rich/base flag row selection unchanged). */
    {
        uint32_t fst0 = st[0][0], fst1 = st[0][1];
        uint32_t fst2 = st[0][2], fst3 = st[0][3];
        /* packed/aux/tw hoisted out of job (v0.33 encode
         * speed): stores through the stream buffers may
         * alias *job in the compiler's view, forcing
         * reloads per symbol. Same states, same bytes.
         * (Rotating mag/sign lane locals like the flag
         * lanes were measured and dropped: footage
         * encode +3.3% -- register pressure in the fused
         * loop outweighs the indexed lane load/store.) */
        uint8_t *fwpos = wpos[0];
        uint8_t *fbuf = buf[0];
        const uint32_t *packed = job->packed;
        const uint32_t *aux = job->aux;
        const uint16_t *feat = job->feat;
        uint32_t jtw = job->tw;
        /* Align the rotation to the first visited symbol
         * (i = n - 1): rotate left by (n - 1) & 3. */
        {
            int rot = (int)((n - 1) & 3);
            uint32_t tmp4[4] = { fst0, fst1, fst2, fst3 };
            fst0 = tmp4[rot];
            fst1 = tmp4[(rot + 3) & 3];
            fst2 = tmp4[(rot + 2) & 3];
            fst3 = tmp4[(rot + 1) & 3];
        }
    {
        /* Reverse raster position for the W features
         * (v17): symbol n-1 is channel 2 of column tw-1. */
        uint32_t lx = jtw - 1;
        uint32_t ly = job->th - 1;
        int ch = 2;
        /* Hoisted scheme ids / table bases (v0.32): job may
         * alias pf in the compiler's view, so win_scheme
         * was reloaded per symbol. */
        int fscheme = FS;
        int mscheme = MS;
        int sscheme = SS;
        int tscheme = TS;
        const uint32_t *pf_flag = pf + PFC_FLAG_OFF;
        const uint32_t *pf_mag = pf + PFC_MAG_OFF;
        const uint32_t *pf_sign = pf + PFC_SIGN_OFF;
        const uint32_t *pf_tail = pf + PFC_TAIL_OFF;
    for (i = n; i-- > 0;) {
        /* Reverse raster walk: hardware prefetchers
         * track it poorly once the pf table loads
         * interleave, so pull the packed/aux/feat lines
         * 24 symbols ahead explicitly. */
        if (i >= 24) {
            ZVX_PREFETCH(packed + i - 24);
            ZVX_PREFETCH(aux + i - 24);
            ZVX_PREFETCH(feat + i - 24);
        }
        uint32_t pk = packed[i];
        uint32_t sym = pk & 0xffffu;
        uint32_t ax = aux[i];
        int fr = (int)(ax & 0xfffu);
        uint32_t ft = feat[i];
        int wmag7 = (int)(ft & 7u);
        int wsign3 = (int)((ft >> 3) & 3u);
        int nmag3 = (int)((ft >> 5) & 3u);
        int nnsign3 = (int)((ft >> 7) & 3u);
        (void)lx; (void)ly; (void)fscheme; (void)sscheme;
        FUSED_STEP(fst0, fbuf, fwpos,
                   pf_flag[(fscheme == 3
                                ? (fr < 2304
                                       ? fr
                                       : 2304 + (fr - 2304) * 9 +
                                             flag3_hi_add[wmag7 * 3 +
                                                          nmag3])
                            : fscheme == 4
                                ? (fr < 2304
                                       ? fr
                                       : 2304 + (fr - 2304) * 9 +
                                             flag3_hi_add[wmag7 * 3 +
                                                          nmag3]) *
                                          2 +
                                      (int)((ft >> 12) & 1u)
                            : fscheme == 5
                                ? (fr < 2304
                                       ? fr
                                       : 2304 + (fr - 2304) * 15 +
                                             mag3_add[wmag7 * 3 +
                                                      nmag3]) *
                                          2 +
                                      (int)((ft >> 12) & 1u)
                            : fscheme == 6
                                ? (fr < 2304
                                       ? fr * 2 +
                                             (int)((ft >> 12) & 1u)
                                       : 4608 +
                                             (((fr - 2304) * 15 +
                                               mag3_add[wmag7 * 3 +
                                                        nmag3]) *
                                                  2 +
                                              (lx >= 2 &&
                                               (packed[i - 6] &
                                                0xffffu) != 0)) *
                                                 2 +
                                             (int)((ft >> 12) &
                                                   1u))
                                : flag_scheme_ctx_aux(
                                      fr, wmag7, nmag3,
                                      (int)((ft >> 12) & 1u),
                                      fscheme,
                                      lx >= 2 &&
                                          (packed[i - 6] &
                                           0xffffu) != 0,
                                      ((ft >> 13) & 7u) != 0)) *
                               2 +
                           (sym != 0)]);
        {
            uint32_t rot = fst0;
            fst0 = fst1;
            fst1 = fst2;
            fst2 = fst3;
            fst3 = rot;
        }
        if (ZVX_LIKELY(sym != 0)) {
            uint32_t mag = (sym + 1) >> 1;
            int sr = (int)((ax >> 12) & 0xfffu);
            nz_idx--;
            FUSED_STEP(st[1][nz_idx & 3], buf[1], wpos[1],
                       pf_mag[(mscheme == 3
                                   ? mag3_tab[mag_base_from234(
                                                  pk >> 16, ch) *
                                                  6 +
                                              ((ft >> 9) & 7u)] +
                                         mag3_add[wmag7 * 3 + nmag3]
                               : mscheme == 4
                                   ? mag4_tab[mag_base_from234(
                                                  pk >> 16, ch) *
                                                  6 +
                                              ((ft >> 9) & 7u)] +
                                         wmag7 * 3 + nmag3
                               : mscheme == 5
                                   ? mag4_tab[mag_base_from234(
                                                  pk >> 16, ch) *
                                                  6 +
                                              ((ft >> 9) & 7u)] +
                                         wmag7 * 3 +
                                         mag3_from5(
                                             (int)((ft >> 13) & 7u))
                               : mscheme == 6
                                   ? mag6_tab[mag_base_from234(
                                                  pk >> 16, ch) *
                                                  6 +
                                              ((ft >> 9) & 7u)] +
                                         wmag7 * 5 +
                                         (int)((ft >> 13) & 7u)
                                   : mag_scheme_ctx_comp(
                                         mag_base_from234(
                                             pk >> 16, ch),
                                         (int)((ft >> 9) & 7u),
                                         wmag7,
                                         mscheme == 6
                                             ? (int)((ft >> 13) & 7u)
                                         : mscheme == 5
                                             ? mag3_from5(
                                                   (int)((ft >> 13) &
                                                         7u))
                                             : nmag3,
                                         mscheme,
                                         (int)((ft >> 12) & 1u))) *
                                  16 +
                              (mag < ZVX_MAG_CAP ? mag
                                                 : ZVX_MAG_CAP)]);
            if (!SKIP_SIGN) FUSED_STEP(st[2][nz_idx & 3], buf[2], wpos[2],
                       pf_sign[(sscheme == 3
                                    ? sign3_tab[sr] + nnsign3
                                : sscheme == 4
                                    ? sign4_tab[sr] + nnsign3 * 3 +
                                          wsign3
                                : sscheme == 5
                                    ? sign5_tab[sr] + nnsign3 * 6 +
                                          wsign3 * 2
                                : sscheme == 7
                                    ? sign7_tab[sr] + nnsign3 * 6 +
                                          wsign3 * 2 +
                                          (ly > 0 &&
                                           (packed[i - (size_t)jtw *
                                                           3] &
                                            0xffffu) >= 3)
                                : sscheme == 6
                                    ? sign6_tab[sr] + nnsign3 * 12 +
                                          wsign3 * 4 +
                                          (ly > 0 &&
                                           (packed[i - (size_t)jtw *
                                                           3] &
                                            0xffffu) >= 3)
                                    : sscheme == 8
                                    ? (sign3_tab[sr] + nnsign3) * 3 +
                                          (lx >= 2 &&
                                                   (packed[i - 6] &
                                                    0xffffu) != 0
                                               ? 1 +
                                                     (int)(packed[i - 6] &
                                                           1u)
                                               : 0)
                                    : sign_scheme_ctx_aux(
                                          sr, wsign3, nnsign3,
                                          sscheme,
                                          ly > 0 &&
                                              (packed[i - (size_t)jtw * 3] &
                                               0xffffu) >= 3,
                                          0)) *
                                   2 +
                               (sym & 1u)]);
            if (mag >= ZVX_MAG_CAP) {
                tail_idx--;
                FUSED_STEP(st[3][tail_idx & 3], buf[3], wpos[3],
                           pf_tail[tail_scheme_ctx_comp(
                                       (int)((ax >> 24) & 0xfu),
                                       (pk >> 16) < 216
                                           ? (int)((pk >> 16) & 1u)
                                           : 0,
                                       wmag7,
                                       (tscheme >= 4
                                            ? (lx + 1 < jtw && ly > 0
                                                   ? mag5_of_sym(
                                                         packed[i + 3 - (size_t)jtw * 3] &
                                                         0xffffu)
                                                   : 0)
                                            : ly > 0
                                                  ? mag5_of_sym(
                                                        packed[i - (size_t)jtw * 3] &
                                                        0xffffu)
                                                  : 0),
                                       tscheme,
                                       lx > 0 && ly > 0 &&
                                           (packed[i - 3 - (size_t)jtw * 3] &
                                            0xffffu) != 0) *
                                       512 +
                                   (mag - ZVX_MAG_CAP)]);
            }
        }
        if (--ch < 0) {
            ch = 2;
            if (lx > 0)
                lx--;
            else {
                lx = jtw - 1;
                ly--;
            }
        }
    }
    }
        /* fst0..3 always hold lanes 3,2,1,0 (the rotation
         * is by symbol index, independent of n). */
        st[0][3] = fst0;
        st[0][2] = fst1;
        st[0][1] = fst2;
        st[0][0] = fst3;
        wpos[0] = fwpos;
    }
    for (t = 0; t < 4; t++) {
        size_t renorm;
        if (SKIP_SIGN && t == 2) {
            /* v0.57 sign skip: a zero-length sign section
             * placeholder; the frame assembly splices the
             * staged adaptive stream over it, or the tile
             * is redone with the rANS sign step when the
             * provable bound does not prove adaptive wins.
             * body_pos < n here (the flag/mag checks below
             * keep the running body under n), so the
             * placeholder byte is in bounds. */
            body[body_pos++] = 0;
            continue;
        }
        renorm = (size_t)(buf[t] + cap[t] - wpos[t]);
        size_t stream_len = 16 + renorm;
        /* v20: uvarint lengths for flag/mag/sign; the tail
         * length is the rest of the tile body. */
        size_t len_bytes = 0;
        if (t < 3) {
            size_t v = stream_len;
            do {
                len_bytes++;
                v >>= 7;
            } while (v != 0);
        }
        if (body_pos + len_bytes + stream_len >= n)
            return 0;
        if (t < 3) {
            size_t lp = body_pos;
            if (write_uvarint(body, n, &lp,
                              (uint32_t)stream_len) != 0)
                return 0;
            body_pos = lp;
        }
        for (li = 0; li < 4; li++)
            write_u32le(body + body_pos + 4 * li, st[t][li]);
        memcpy(body + body_pos + 16, wpos[t], renorm);
        body_pos += stream_len;
    }
    if (SKIP_SIGN &&
        ((job->qent_sign == 0 && nz != 0) ||
         body_pos - 1 + 24 +
                 (size_t)(job->qent_sign / (8 * 65536u)) +
                 nz / 4096 >=
             n))
        /* The unskipped body might reach the raw size,
         * where the pristine encoder stores the tile raw
         * (or the staged path's cumulative checks do).
         * Upper bound on the sign section, from the same
         * state-potential argument as sign_rans_lb run in
         * reverse: stream bytes <= 16 + (CE + 32 +
         * 0.0015 nz)/8 + 1, CE the tile sign cross-entropy
         * (job->qent_sign, tile_qent), plus at most 4
         * length-prefix bytes; the constants here carry
         * slack over that bound. Refuse the skip when it
         * cannot prove the unskipped body coded (or the
         * sign CE was not computed); the caller falls
         * back to the pristine path, so the raw/coded
         * decision is bit-identical. */
        return (size_t)-2;
    return body_pos;
}

/* v0.43 encode speed: scheme-constant clones of the fused
 * loop for the winner combinations real content picks
 * (footage flag4/mag7/sign3/tail0 and flag4/mag1/sign3/
 * tail0, texture flag6/mag6/sign7/tail4); the per-symbol
 * scheme branch chains and the generic ctx-comp calls
 * fold away. Any other combination takes the generic
 * instantiation. Same contexts, same bytes. */
static size_t encode_new_fused_scalar(tile_enc_job *job,
                                      size_t n,
                               uint8_t *body)
{
    int fs = job->win_scheme[0], ms = job->win_scheme[1];
    int ss = job->win_scheme[2], ts = job->win_scheme[3];
    if (fs == 4 && ms == 7 && ss == 3 && ts == 0)
        return encode_new_fused_impl(job, n, body, 4, 7, 3,
                                     0, 0);
    if (fs == 4 && ms == 1 && ss == 3 && ts == 0)
        return encode_new_fused_impl(job, n, body, 4, 1, 3,
                                     0, 0);
    /* v0.46: sign 8 is the footage winner on most frames
     * since v0.45, so its combinations get clones too
     * (they previously ran the generic instantiation). */
    if (fs == 4 && ms == 7 && ss == 8 && ts == 0)
        return encode_new_fused_impl(job, n, body, 4, 7, 8,
                                     0, 0);
    if (fs == 4 && ms == 1 && ss == 8 && ts == 0)
        return encode_new_fused_impl(job, n, body, 4, 1, 8,
                                     0, 0);
    if (fs == 6 && ms == 6 && ss == 7 && ts == 4)
        return encode_new_fused_impl(job, n, body, 6, 6, 7,
                                     4, 0);
    return encode_new_fused_impl(job, n, body, fs, ms, ss,
                                 ts, 0);
}

#if ZVX_CODEC24
/* v0.57 sign-skip clones of the fused encoder: identical
 * streams for flag/mag/tail, a zero-length sign placeholder
 * instead of the rANS sign stream (see the SKIP_SIGN
 * branches in encode_new_fused_impl). Separate dispatchers
 * so the unskipped path's code layout is untouched. */
static size_t encode_new_fused_scalar_skip(tile_enc_job *job,
                                           size_t n,
                                           uint8_t *body)
{
    int fs = job->win_scheme[0], ms = job->win_scheme[1];
    int ss = job->win_scheme[2], ts = job->win_scheme[3];
    if (fs == 4 && ms == 7 && ss == 3 && ts == 0)
        return encode_new_fused_impl(job, n, body, 4, 7, 3,
                                     0, 1);
    if (fs == 4 && ms == 1 && ss == 3 && ts == 0)
        return encode_new_fused_impl(job, n, body, 4, 1, 3,
                                     0, 1);
    if (fs == 4 && ms == 7 && ss == 8 && ts == 0)
        return encode_new_fused_impl(job, n, body, 4, 7, 8,
                                     0, 1);
    if (fs == 4 && ms == 1 && ss == 8 && ts == 0)
        return encode_new_fused_impl(job, n, body, 4, 1, 8,
                                     0, 1);
    if (fs == 6 && ms == 6 && ss == 7 && ts == 4)
        return encode_new_fused_impl(job, n, body, 6, 6, 7,
                                     4, 1);
    return encode_new_fused_impl(job, n, body, fs, ms, ss,
                                 ts, 1);
}
#if ZVX_HAVE_AVX2_RT
static size_t encode_new_fused_avx2_skip(tile_enc_job *,
                                         size_t, uint8_t *);
#endif
static inline size_t encode_new_fused_skip(tile_enc_job *job,
                                           size_t n,
                                           uint8_t *body)
{
#if ZVX_HAVE_AVX2_RT
    if (zvx_cpu_avx2_bmi2_enc())
        return encode_new_fused_avx2_skip(job, n, body);
#endif
    return encode_new_fused_scalar_skip(job, n, body);
}
#endif

/* v0.47 encode speed: AVX2+BMI2 clone of the fused phase-B
 * encoder at EOF (same source, byte-identical streams). */
static inline size_t encode_new_fused(tile_enc_job *job, size_t n,
                                      uint8_t *body)
{
#if ZVX_HAVE_AVX2_RT
    if (zvx_cpu_avx2_bmi2_enc())
        return encode_new_fused_avx2(job, n, body);
#endif
    return encode_new_fused_scalar(job, n, body);
}
/* v0.47: FUSED_STEP kept for EOF clone; undef'd there. */

/* Phase B: rANS-encode the tile in the frame's chosen
 * entropy mode into scratch, or copy the raw pixels when
 * the tile_qent raw decision (or the actual stream length)
 * reaches the raw size, so a tile never exceeds
 * 9 + tw*th*3 bytes. The scratch slot holds 96 + 4*n
 * bytes: the tile body at scratch + 9 (kept only under n)
 * and, for the new mode, a 2*n + 48 staging area at
 * scratch + 48 + 2*n that each sub-stream is encoded into
 * first (the packed4 encoder needs a 2*count + 16 buffer
 * regardless of the stream's final size). */


#if ZVX_CODEC24
/* Adaptive sign stream for one coded new-mode tile: forward
 * pass over the packed symbols (sign context from aux/feat
 * exactly as the fused rANS encoder derives it), arithmetic
 * coded into out (cap bytes). Returns the length, 0 on
 * overflow. State resets per tile.
 *
 * v0.56 speed (byte-identical): scheme-specialised clones
 * (the per-event scheme branch chain and the generic
 * context call fold away), coder state in locals instead
 * of through the ac_enc struct, and the pending-0xff run
 * emitted as one clipped memset instead of a call per
 * byte. The emitted bytes, the returned length and the
 * overflow condition (any emitted byte at index >= cap,
 * i.e. final pos > cap) are exactly ac_enc's. Renorm is a
 * single if: q0 in [32, 4064] (counts <= 62) makes the
 * new range >= 2^17, so one shift restores range >= 2^24,
 * as in the decoder. */
static inline __attribute__((always_inline)) size_t
sign_ad_encode_tile_impl(tile_enc_job *job, size_t n,
                         uint8_t *out, size_t cap,
                         const int SCHEME)
{
    sad_state_enc *st = &sad_tls_enc;
    const uint32_t *packed = job->packed;
    const uint32_t *aux = job->aux;
    const uint16_t *feat = job->feat;
    const int mult = sad_parent_mult[SCHEME];
    const int div = sad_parent_div[SCHEME];
    uint32_t tw = job->tw, th = job->th, lx, ly;
    size_t i = 0, pos = 0;
    uint64_t low = 0, cache_len = 1;
    uint32_t range = 0xffffffffu;
    uint8_t cache = 0;
    int skip_first = 1, overflow = 0;
    (void)n;
    sad_state_enc_init(st, SCHEME);
#define SAD_SHIFT()                                                \
    do {                                                           \
        if (low < 0xff000000ull || (uint32_t)(low >> 32) != 0) {  \
            uint8_t carry = (uint8_t)(low >> 32);                 \
            uint64_t cnt = cache_len; cache_len = 0;                              \
            if (skip_first) {                                      \
                /* First emitted byte (always 0) is dropped;     \
                 * the rest of the run is 0xff + carry. */        \
                skip_first = 0;                                    \
                cnt--;                                             \
                if (cnt != 0) {                                    \
                    if (pos < cap) {                               \
                        size_t room = cap - pos;                   \
                        memset(out + pos, 0xff + carry,            \
                               cnt < room ? (size_t)cnt : room);   \
                    }                                              \
                    if (cnt > cap - (pos < cap ? pos : cap))       \
                        overflow = 1;                              \
                    pos += (size_t)cnt;                            \
                }                                                  \
            } else {                                               \
                if (pos < cap)                                     \
                    out[pos] = (uint8_t)(cache + carry);           \
                else                                               \
                    overflow = 1;                                  \
                pos++;                                             \
                cnt--;                                             \
                if (cnt != 0) {                                    \
                    if (pos < cap) {                               \
                        size_t room = cap - pos;                   \
                        memset(out + pos, 0xff + carry,            \
                               cnt < room ? (size_t)cnt : room);   \
                    }                                              \
                    if (cnt > cap - (pos < cap ? pos : cap))       \
                        overflow = 1;                              \
                    pos += (size_t)cnt;                            \
                }                                                  \
            }                                                      \
            cache = (uint8_t)(low >> 24);                          \
        }                                                          \
        cache_len++;                                               \
        low = (uint32_t)(low << 8);                                \
    } while (0)
    for (ly = 0; ly < th; ly++) {
        for (lx = 0; lx < tw; lx++) {
            int ch;
            for (ch = 0; ch < 3; ch++, i++) {
                uint32_t sym = packed[i] & 0xffffu;
                int ctx, pctx;
                uint32_t bound;
                if (sym == 0)
                    continue;
                {
                    int sr = (int)((aux[i] >> 12) & 0xfffu);
                    uint32_t ft = feat[i];
                    int nnsign3 = (int)((ft >> 7) & 3u);
                    if (SCHEME == 8) {
                        int wwsign3 =
                            lx >= 2 &&
                                    (packed[i - 6] & 0xffffu) != 0
                                ? 1 + (int)(packed[i - 6] & 1u)
                                : 0;
                        ctx = (sign3_tab[sr] + nnsign3) * 3 +
                              wwsign3;
                    } else if (SCHEME == 3) {
                        ctx = sign3_tab[sr] + nnsign3;
                    } else {
                        int wsign3 = (int)((ft >> 3) & 3u);
                        int wwsign3 =
                            lx >= 2 &&
                                    (packed[i - 6] & 0xffffu) != 0
                                ? 1 + (int)(packed[i - 6] & 1u)
                                : 0;
                        int nmag2 = ly > 0 &&
                                    (packed[i - (size_t)tw * 3] &
                                     0xffffu) >= 3;
                        ctx = sign_scheme_ctx_aux(
                            sr, wsign3, nnsign3, SCHEME, nmag2,
                            wwsign3);
                    }
                }
                pctx = (ctx * mult) >> 16;
                bound = (range >> 12) *
                        sad_prob0_enc(st, ctx, pctx, div);
                if (sym & 1u) {
                    low += bound;
                    range -= bound;
                } else {
                    range = bound;
                }
                sad_update_enc(st, ctx, pctx, div,
                               (int)(sym & 1u));
                if (range < 0x01000000u) {
                    range <<= 8;
                    SAD_SHIFT();
                }
            }
        }
    }
    {
        int k;
        for (k = 0; k < 5; k++)
            SAD_SHIFT();
    }
#undef SAD_SHIFT
    if (getenv("ZVX_SIGN_AD_DEBUG") != NULL)
        fprintf(stderr, "sad tile n=%zu nz=%zu len=%zu ovf=%d\n",
                n, job->nz, pos, overflow);
    return overflow ? 0 : pos;
}

static size_t sign_ad_encode_tile(tile_enc_job *job, size_t n,
                                  uint8_t *out, size_t cap)
{
    switch (job->win_scheme[2]) {
    case 0: return sign_ad_encode_tile_impl(job, n, out, cap, 0);
    case 1: return sign_ad_encode_tile_impl(job, n, out, cap, 1);
    case 2: return sign_ad_encode_tile_impl(job, n, out, cap, 2);
    case 3: return sign_ad_encode_tile_impl(job, n, out, cap, 3);
    case 4: return sign_ad_encode_tile_impl(job, n, out, cap, 4);
    case 5: return sign_ad_encode_tile_impl(job, n, out, cap, 5);
    case 6: return sign_ad_encode_tile_impl(job, n, out, cap, 6);
    case 7: return sign_ad_encode_tile_impl(job, n, out, cap, 7);
    default: return sign_ad_encode_tile_impl(job, n, out, cap, 8);
    }
}
#endif

#if ZVX_CODEC25
/* Adaptive flag stream for one coded new-mode tile: forward
 * pass over every packed symbol (flag context from aux/feat
 * exactly as the staged rANS encoder derives it), arithmetic
 * coded into out (cap bytes). Returns the length, 0 on
 * overflow. State resets per tile. Coder state in locals and
 * the pending-0xff run emitted as one clipped memset, as in
 * sign_ad_encode_tile_impl; renorm is if-if (q0 in [1,4095]
 * makes the new range >= 4096, so at most two shifts restore
 * range >= 2^24, as in the decoder). */
static inline __attribute__((always_inline)) size_t
flag_ad_encode_tile_impl(tile_enc_job *job, size_t n,
                         uint8_t *out, size_t cap,
                         const int SCHEME)
{
    fad_state *st = &fad_tls_enc;
    const uint32_t *packed = job->packed;
    const uint32_t *aux = job->aux;
    const uint16_t *feat = job->feat;
    uint32_t tw = job->tw, th = job->th, lx, ly;
    size_t i = 0, pos = 0;
    uint64_t low = 0, cache_len = 1;
    uint32_t range = 0xffffffffu;
    uint8_t cache = 0;
    int skip_first = 1, overflow = 0;
    (void)n;
    fad_state_init(st, SCHEME);
#define FAD_SHIFT()                                                \
    do {                                                           \
        if (low < 0xff000000ull || (uint32_t)(low >> 32) != 0) {  \
            uint8_t carry = (uint8_t)(low >> 32);                 \
            uint64_t cnt = cache_len; cache_len = 0;                              \
            if (skip_first) {                                      \
                skip_first = 0;                                    \
                cnt--;                                             \
                if (cnt != 0) {                                    \
                    if (pos < cap) {                               \
                        size_t room = cap - pos;                   \
                        memset(out + pos, 0xff + carry,            \
                               cnt < room ? (size_t)cnt : room);   \
                    }                                              \
                    if (cnt > cap - (pos < cap ? pos : cap))       \
                        overflow = 1;                              \
                    pos += (size_t)cnt;                            \
                }                                                  \
            } else {                                               \
                if (pos < cap)                                     \
                    out[pos] = (uint8_t)(cache + carry);           \
                else                                               \
                    overflow = 1;                                  \
                pos++;                                             \
                cnt--;                                             \
                if (cnt != 0) {                                    \
                    if (pos < cap) {                               \
                        size_t room = cap - pos;                   \
                        memset(out + pos, 0xff + carry,            \
                               cnt < room ? (size_t)cnt : room);   \
                    }                                              \
                    if (cnt > cap - (pos < cap ? pos : cap))       \
                        overflow = 1;                              \
                    pos += (size_t)cnt;                            \
                }                                                  \
            }                                                      \
            cache = (uint8_t)(low >> 24);                          \
        }                                                          \
        cache_len++;                                               \
        low = (uint32_t)(low << 8);                                \
    } while (0)
    for (ly = 0; ly < th; ly++) {
        for (lx = 0; lx < tw; lx++) {
            int ch;
            for (ch = 0; ch < 3; ch++, i++) {
                int bit = (packed[i] & 0xffffu) != 0;
                int fr = (int)(aux[i] & 0xfffu);
                uint32_t ft = feat[i];
                int ctx;
                uint32_t bound;
                if (SCHEME == 4) {
                    ctx = fr < 2304
                              ? fr * 2 + (int)((ft >> 12) & 1u)
                              : (2304 + (fr - 2304) * 9 +
                                 wmag3_from7((int)(ft & 7u)) * 3 +
                                 (int)((ft >> 5) & 3u)) *
                                        2 +
                                    (int)((ft >> 12) & 1u);
                } else {
                    ctx = flag_scheme_ctx_aux(
                        fr, (int)(ft & 7u), (int)((ft >> 5) & 3u),
                        (int)((ft >> 12) & 1u), SCHEME,
                        lx >= 2 &&
                            (packed[i - 6] & 0xffffu) != 0,
                        ((ft >> 13) & 7u) != 0);
                }
                bound = (range >> 12) * fad_prob0(st, ctx);
                if (bit) {
                    low += bound;
                    range -= bound;
                } else {
                    range = bound;
                }
                fad_update(st, ctx, bit);
                if (range < 0x01000000u) {
                    range <<= 8;
                    FAD_SHIFT();
                    if (range < 0x01000000u) {
                        range <<= 8;
                        FAD_SHIFT();
                    }
                }
            }
        }
    }
    {
        int k;
        for (k = 0; k < 5; k++)
            FAD_SHIFT();
    }
#undef FAD_SHIFT
    if (getenv("ZVX_FLAG_AD_DEBUG") != NULL)
        fprintf(stderr, "fad tile n=%zu len=%zu ovf=%d\n", n,
                pos, overflow);
    return overflow ? 0 : pos;
}

static size_t flag_ad_encode_tile(tile_enc_job *job, size_t n,
                                  uint8_t *out, size_t cap)
{
    switch (job->win_scheme[0]) {
    case 0: return flag_ad_encode_tile_impl(job, n, out, cap, 0);
    case 1: return flag_ad_encode_tile_impl(job, n, out, cap, 1);
    case 2: return flag_ad_encode_tile_impl(job, n, out, cap, 2);
    case 3: return flag_ad_encode_tile_impl(job, n, out, cap, 3);
    case 4: return flag_ad_encode_tile_impl(job, n, out, cap, 4);
    case 5: return flag_ad_encode_tile_impl(job, n, out, cap, 5);
    case 6: return flag_ad_encode_tile_impl(job, n, out, cap, 6);
    default: return flag_ad_encode_tile_impl(job, n, out, cap, 7);
    }
}
#endif

static void tile_phase_b(void *arg)
{
    tile_enc_job *job = (tile_enc_job *)arg;
    size_t n = (size_t)job->tw * job->th * 3;
    int raw = job->ent_mode ? job->raw_new : job->raw_old;

    job->failed = 1;
    job->len = 0;
    job->sign_skipped = 0;
    job->flag_ad_len = 0;
    if (!raw && job->ent_mode == 0) {
        size_t rans_len = job->lanes == 4
            ? zvx_rans_encode_ctx_packed4_map(
                  job->packed, n, job->packed_fc,
                  job->scheme == 0 ? job->ctxmap : NULL,
                  job->scratch + 1, 2 * n + 32)
            : zvx_rans_encode_ctx_packed_lanes(
                  job->packed, n, job->packed_fc,
                  job->scheme == 0 ? job->ctxmap : NULL, 10,
                  job->lanes, job->scratch + 1, 2 * n + 32);
        if (rans_len == 0)
            return;
        if (rans_len < n) {
            /* v20 tile header: 1 flags byte (dimensions
             * come from the 512 grid). */
            job->scratch[0] = (uint8_t)(
                (job->dom << 1) |
                ((job->lanes == 4 ? 0 : job->lanes == 2 ? 1 : 2)
                 << 4));
            job->len = 1 + rans_len;
            job->raw = 0;
            job->failed = 0;
            return;
        }
        raw = 1;
    }
    if (!raw && job->ent_mode == 1) {
#if ZVX_CODEC24
        if (job->sign_skip && job->sign_trial &&
            job->lanes == 4) {
            /* v0.57 sign skip: trial the adaptive stream
             * first, staged in the scratch area the staged
             * fallback would use (cap 48 + 2*n; the trial
             * needs at most ~7 bits per sign symbol, so
             * this cap cannot bind when nz <= n, and a
             * failure simply falls through to the pristine
             * path below), then encode flag/mag/tail with
             * a zero-length sign placeholder. Any failure
             * (trial overflow, renorm-region overflow, the
             * raw-size guard) falls through to the pristine
             * fused/staged path + trial, byte-identical. */
            uint8_t *staging_ad = job->scratch + 48 + 2 * n;
            size_t ad_len = sign_ad_encode_tile(
                job, n, staging_ad, 48 + 2 * n);
            if (ad_len != 0) {
                size_t fused_skip = encode_new_fused_skip(
                    job, n, job->scratch + 1);
                if (fused_skip != 0 &&
                    fused_skip != (size_t)-1 &&
                    fused_skip != (size_t)-2) {
                    job->scratch[0] =
                        (uint8_t)(job->dom << 1);
                    job->len = 1 + fused_skip;
                    job->raw = 0;
                    job->failed = 0;
                    job->sign_ad_len = ad_len;
                    job->sign_skipped = 1;
#if ZVX_CODEC25
                    if (job->flag_trial)
                        job->flag_ad_len = flag_ad_encode_tile(
                            job, n, (uint8_t *)job->counts,
                            (size_t)ZVX_NCTX234 * 1024 *
                                sizeof(uint32_t));
#endif
                    return;
                }
            }
        }
#endif
        /* Four sub-streams (flag, mag, sign, tail), each
         * u32 length + interleaved 4-state rANS stream.
         * Fused single reverse pass first; the staged path
         * below is the fallback when a renorm region would
         * overflow (near-raw content). */
        uint8_t *body = job->scratch + 1;
        size_t fused = job->lanes == 4
                           ? encode_new_fused(job, n, body)
                           : (size_t)-1;
        if (fused != (size_t)-1) {
            if (fused == 0) {
                raw = 1;
            } else {
                job->scratch[0] = (uint8_t)(job->dom << 1);
                job->len = 1 + fused;
                job->raw = 0;
                job->failed = 0;
#if ZVX_CODEC24
                if (job->sign_trial)
                    job->sign_ad_len = sign_ad_encode_tile(
                        job, n, (uint8_t *)job->tmp, 4 * n);
#endif
#if ZVX_CODEC25
                if (job->flag_trial)
                    job->flag_ad_len = flag_ad_encode_tile(
                        job, n, (uint8_t *)job->counts,
                        (size_t)ZVX_NCTX234 * 1024 *
                            sizeof(uint32_t));
#endif
                return;
            }
        }
        uint8_t *staging = job->scratch + 48 + 2 * n;
        size_t body_pos = 0;
        int type;
        for (type = 0; type < 4 && !raw; type++) {
            size_t count = 0, i, stream_len;
            const uint32_t *pfc;
            int shift;
            if (type == 0) {
                uint32_t lx = 0, ly = 0;
                int ch = 0;
                for (i = 0; i < n; i++) {
                    int fr = (int)(job->aux[i] & 0xfffu);
                    uint32_t ft = job->feat[i];
                    int wmag7 = (int)(ft & 7u);
                    int nmag3 = (int)((ft >> 5) & 3u);
                    (void)lx; (void)ly;
                    job->tmp[i] =
                        ((job->packed[i] & 0xffffu) != 0) |
                        ((uint32_t)flag_scheme_ctx_aux(
                             fr, wmag7, nmag3,
                             (int)((ft >> 12) & 1u),
                             job->win_scheme[0],
                             lx >= 2 &&
                                 (job->packed[i - 6] &
                                  0xffffu) != 0,
                             ((ft >> 13) & 7u) != 0)
                         << 16);
                    if (++ch == 3) {
                        ch = 0;
                        if (++lx == job->tw) {
                            lx = 0;
                            ly++;
                        }
                    }
                }
                count = n;
                pfc = job->pfc_new + PFC_FLAG_OFF;
                shift = 1;
            } else if (type == 1) {
                uint32_t lx = 0, ly = 0;
                int ch = 0;
                for (i = 0; i < n; i++) {
                    uint32_t sym = job->packed[i] & 0xffffu;
                    if (sym != 0) {
                        uint32_t mag = (sym + 1) >> 1;
                        uint32_t ft = job->feat[i];
                        int wmag7 = (int)(ft & 7u);
                        int nmag3 = (int)((ft >> 5) & 3u);
                        (void)lx; (void)ly;
                        job->tmp[count++] =
                            (mag < ZVX_MAG_CAP ? mag
                                               : ZVX_MAG_CAP) |
                            ((uint32_t)mag_scheme_ctx_comp(
                                 mag_base_from234(
                                     job->packed[i] >> 16, ch),
                                 (int)((ft >> 9) & 7u),
                                 wmag7,
                                 job->win_scheme[1] == 6
                                     ? (int)((ft >> 13) & 7u)
                                 : job->win_scheme[1] == 5
                                     ? mag3_from5(
                                           (int)((ft >> 13) & 7u))
                                     : nmag3,
                                 job->win_scheme[1],
                                 (int)((ft >> 12) & 1u))
                             << 16);
                    }
                    if (++ch == 3) {
                        ch = 0;
                        if (++lx == job->tw) {
                            lx = 0;
                            ly++;
                        }
                    }
                }
                pfc = job->pfc_new + PFC_MAG_OFF;
                shift = 4;
            } else if (type == 2) {
                uint32_t lx = 0, ly = 0;
                int ch = 0;
                for (i = 0; i < n; i++) {
                    uint32_t sym = job->packed[i] & 0xffffu;
                    if (sym != 0) {
                        int sr =
                            (int)((job->aux[i] >> 12) & 0xfffu);
                        uint32_t ft = job->feat[i];
                        int wsign3 = (int)((ft >> 3) & 3u);
                        int nnsign3 = (int)((ft >> 7) & 3u);
                        (void)lx; (void)ly;
                        job->tmp[count++] =
                            (sym & 1u) |
                            ((uint32_t)sign_scheme_ctx_aux(
                                 sr, wsign3, nnsign3,
                                 job->win_scheme[2],
                                 ly > 0 &&
                                     (job->packed[i - (size_t)job->tw * 3] &
                                      0xffffu) >= 3,
                                 lx >= 2 &&
                                         (job->packed[i - 6] &
                                          0xffffu) != 0
                                     ? 1 +
                                           (int)(job->packed[i - 6] &
                                                 1u)
                                     : 0)
                             << 16);
                    }
                    if (++ch == 3) {
                        ch = 0;
                        if (++lx == job->tw) {
                            lx = 0;
                            ly++;
                        }
                    }
                }
                pfc = job->pfc_new + PFC_SIGN_OFF;
                shift = 1;
            } else {
                uint32_t lx = 0, ly = 0;
                int ch = 0;
                for (i = 0; i < n; i++) {
                    uint32_t sym = job->packed[i] & 0xffffu;
                    uint32_t mag = (sym + 1) >> 1;
                    if (sym != 0 && mag >= ZVX_MAG_CAP) {
                        int wmag7 = (int)(job->feat[i] & 7u);
                        int nmag5 =
                            job->win_scheme[3] >= 4
                                ? (lx + 1 < job->tw && ly > 0
                                       ? mag5_of_sym(
                                             job->packed[i + 3 - (size_t)job->tw * 3] &
                                             0xffffu)
                                       : 0)
                                : i >= (size_t)job->tw * 3
                                      ? mag5_of_sym(
                                            job->packed[i - (size_t)job->tw * 3] &
                                            0xffffu)
                                      : 0;
                        int wsign3 = 0;
                        (void)wsign3; (void)lx;
                        job->tmp[count++] =
                            (mag - ZVX_MAG_CAP) |
                            ((uint32_t)tail_scheme_ctx_comp(
                                 (int)((job->aux[i] >> 24) & 0xfu),
                                 (job->packed[i] >> 16) < 216
                                     ? (int)((job->packed[i] >> 16) &
                                             1u)
                                     : 0,
                                 wmag7, nmag5, job->win_scheme[3],
                                 lx > 0 && ly > 0 &&
                                     (job->packed[i - 3 - (size_t)job->tw * 3] &
                                      0xffffu) != 0)
                             << 16);
                    }
                    if (++ch == 3) {
                        ch = 0;
                        if (++lx == job->tw) {
                            lx = 0;
                            ly++;
                        }
                    }
                }
                pfc = job->pfc_new + PFC_TAIL_OFF;
                shift = 9;
            }
            if (count == 0) {
                /* Empty stream: initial lane states. */
                int li;
                stream_len = (size_t)job->lanes * 4;
                for (li = 0; li < job->lanes; li++)
                    write_u32le(staging + 4 * li, ZVX_RANS_L);
            } else {
                stream_len = job->lanes == 4
                    ? zvx_rans_encode_ctx_packed4_stride(
                          job->tmp, count, pfc, shift, staging,
                          2 * n + 48)
                    : zvx_rans_encode_ctx_packed_lanes(
                          job->tmp, count, pfc, NULL, shift,
                          job->lanes, staging, 2 * n + 48);
                if (stream_len == 0)
                    return;
            }
            {
                size_t len_bytes = 0;
                if (type < 3) {
                    size_t v = stream_len;
                    do {
                        len_bytes++;
                        v >>= 7;
                    } while (v != 0);
                }
                if (body_pos + len_bytes + stream_len >= n) {
                    raw = 1;
                    break;
                }
                if (type < 3 &&
                    write_uvarint(body, n, &body_pos,
                                  (uint32_t)stream_len) != 0) {
                    raw = 1;
                    break;
                }
            }
            memcpy(body + body_pos, staging, stream_len);
            body_pos += stream_len;
        }
        if (!raw) {
            job->scratch[0] = (uint8_t)(
                (job->dom << 1) |
                ((job->lanes == 4 ? 0 : job->lanes == 2 ? 1 : 2)
                 << 4));
            job->len = 1 + body_pos;
            job->raw = 0;
            job->failed = 0;
#if ZVX_CODEC24
            if (job->sign_trial)
                job->sign_ad_len = sign_ad_encode_tile(
                    job, n, (uint8_t *)job->tmp, 4 * n);
#endif
#if ZVX_CODEC25
            if (job->flag_trial)
                job->flag_ad_len = flag_ad_encode_tile(
                    job, n, (uint8_t *)job->counts,
                    (size_t)ZVX_NCTX234 * 1024 *
                        sizeof(uint32_t));
#endif
            return;
        }
    }
    if (raw) {
        uint32_t ly;
        job->scratch[0] = 0x01;
        for (ly = 0; ly < job->th; ly++)
            memcpy(job->scratch + 1 + (size_t)ly * job->tw * 3,
                   job->rgb +
                       ((size_t)(job->ty0 + ly) * job->w +
                        job->tx0) * 3,
                   (size_t)job->tw * 3);
        job->len = 1 + n;
        job->raw = 1;
        job->failed = 0;
    }
}

/* One tile decode job (shared by the serial and threaded paths).
 * stab/fc are the frame's pooled decode tables per transform
 * (NULL for transforms absent from the mask), shared
 * read-only across tile threads. */
typedef struct {
    const uint8_t *data;
    size_t len;
    const uint8_t *ref;
    const uint8_t *modes;
    const int16_t *mvs;
    uint8_t *rgb;
    uint32_t w, h;
    uint32_t tx0, ty0, tw, th;
    int scheme;
    int edge_variant; /* v19 tile-edge neighbour rule */
    int b01;          /* v22 RGB branch-0/1 term */
    int win_scheme[4]; /* v17: stream schemes */
    int ent_mode; /* 0 old, 1 new (v13) */
    int sign_adaptive; /* codec24: adaptive sign stream */
    int flag_adaptive; /* codec25: adaptive flag stream */
    const uint16_t *stab[ZVX_NDOM]; /* old-mode tables (NULL new) */
    const uint32_t *fc[ZVX_NDOM];
    const uint16_t *bin_f0[ZVX_NDOM];   /* flag+sign f0 (new) */
    const uint16_t *tail_stab[ZVX_NDOM];
    const uint32_t *tail_fc[ZVX_NDOM];
    const uint8_t *mag_coarse[ZVX_NDOM];  /* nctx x 256 (new) */
    const uint32_t *mag_fc_c[ZVX_NDOM];   /* nctx x 16 (new) */
    const uint16_t *tail_coarse[ZVX_NDOM]; /* nctx x 1024 (new) */
    const uint16_t *old_coarse[ZVX_NDOM]; /* nctx x 256 (old) */
    int16_t *trec; /* arena slot, tw*th*3 int16 (v0.20);
                    * NULL over the arena cap / on arena OOM,
                    * then the tile mallocs its own */
    int result;
} tile_job;

/* Decode and reconstruct one coded tile in raster order:
 * the context of each symbol comes from neighbours already
 * reconstructed (intra) or motion-compensated (inter).
 * Templated on the tile's mode mix and the frame's
 * context scheme (v0.22): MODE 1 = all
 * intra blocks, MODE 2 = all inter, MODE 0 = mixed,
 * MODE 3 = mixed but mostly intra (sparse inter). The
 * instantiations run identical arithmetic; in the
 * single-mode ones the dead branch (and its live variables:
 * MC plane pointers in intra tiles, mode-shift state in
 * inter tiles) folds away. Measured motivation: the mixed
 * loop's register pressure cost ~7-9% on all-intra footage
 * decode while the block-run/MC-plane hoist gained ~17% on
 * all-inter pan decode -- per-tile dispatch keeps both.
 * Returns 0 on success (st/rptr updated), -1 on corrupt
 * input, exactly the old loop's goto coded_fail exits. */
#if defined(__GNUC__) && !defined(__clang__)
#define ZVX_DECODE_ATTR \
    __attribute__((aligned(64)))
#elif defined(__clang__)
#define ZVX_DECODE_ATTR __attribute__((aligned(64)))
#else
#define ZVX_DECODE_ATTR
#endif

/* One channel of the decode pixel loop (v0.23): CH is a
 * compile-time constant and XVAR the rANS lane state local
 * for this channel (see the lane rotation in
 * DECODE_CODED_LOOP), so ctxbase3/k3/px3 indexing, the
 * channel range bound and the mode-shift clamp bound all
 * fold to constants. Identical arithmetic and corrupt-input
 * exits to the v0.22 ch loop. */
#define DECODE_CHANNEL(CH, XVAR)                                       \
    do {                                                               \
        int msk = k3[CH];                                              \
        int ctx = ctxbase3[CH] + prev_nz * ctxstep3[CH];               \
        uint32_t sym, slot, f, c, packed_fc;                            \
        int px;                                                        \
        slot = (XVAR) & (ZVX_RANS_PROB_SIZE - 1);                      \
        sym = coarse[((size_t)ctx << 8) + (slot >> 4)];               \
        if (ZVX_UNLIKELY(sym == 0xffffu))                              \
            sym = stab[(size_t)ctx * ZVX_RANS_PROB_SIZE + slot];       \
        packed_fc = fc[((size_t)ctx << (dom == DOM_RGB ? 9 : 10)) + sym];                     \
        f = packed_fc & 0x1fffu;                                       \
        c = packed_fc >> 13;                                           \
        if (f == 0)                                                    \
            return -1;                                                 \
        prev_nz = sym != 0;                                            \
        (XVAR) = f * ((XVAR) >> ZVX_RANS_PROB_BITS) + (slot - c);      \
        while ((XVAR) < ZVX_RANS_L) {                                  \
            if (rptr >= rend)                                          \
                return -1;                                             \
            (XVAR) = ((XVAR) << 8) | *rptr++;                          \
        }                                                              \
        {                                                              \
            int unz = unzigzag(sym);                                   \
            if (CH == 2 && !inter && dom == DOM_YLIFT)                 \
                unz += cross_term(cross_r1);                           \
            if (inter) {                                               \
                px = pred3[CH] + unz;                                  \
                if (CH == 1)                                           \
                    cross_r1 = unz;                                    \
            } else {                                                   \
                msk = mode_shift_ctx(k3[CH], auxbase3[CH],             \
                                     dom == DOM_RGB, tile_mode == 1);       \
                int shift = mode_shift_get(&ms, msk);                  \
                int sadj = mode_shift_clamps(pred3[CH], shift,         \
                                             dom, CH)                  \
                               ? 0                                     \
                               : shift;                                \
                px = resid_unwrap_px(pred3[CH] + unz + sadj, dom,      \
                                     CH);                              \
                if (CH == 1) /* true (unwrapped) r1 for cross */       \
                    cross_r1 = px - pred3[CH] - sadj;                  \
            }                                                          \
        }                                                              \
        /* No per-channel range check for non-RGB doms: the     \
         * rgb OR check after the inverse transform rejects     \
         * exactly the same pixels (rgb in [0,255]^3 implies    \
         * every channel in its range for all four non-RGB     \
         * transforms). RGB keeps the check (it is the rgb     \
         * check there). tp/mode-shift state written before     \
         * the rgb check is discarded with the tile on          \
         * failure. */                                          \
        if (dom == DOM_RGB && (px < 0 || px > 255))                \
            return -1;                                                 \
        px3[CH] = px;                                                  \
        if (tp != NULL)                                                \
            tp[CH] = (int16_t)px;                                      \
        if (!inter)                                                    \
            mode_shift_update_dec(&ms, msk, px - pred3[CH]);               \
    } while (0)

#define DECODE_CODED_LOOP(NAME, MODE, SCHEME, DOM, LANES)                     \
    static int ZVX_DECODE_ATTR NAME(                                   \
        tile_job *job, const uint16_t *stab,                           \
        const uint16_t *coarse,                                        \
        const uint32_t *fc, int16_t *trec, uint32_t st[4],             \
        const uint8_t **rptr_io, const uint8_t *rend)                  \
    {                                                                  \
        uint32_t tw = job->tw, th = job->th, lx, ly;                   \
        int ch;                                                        \
        const uint8_t *rptr = *rptr_io;                                \
        /* Lane states in four locals (v0.23; v0.22 used a             \
         * local array indexed by a rotating lane counter,             \
         * which forced a stack load/store per symbol). The            \
         * three channels of a pixel always run on lanes               \
         * l, l+1, l+2 (mod 4) and the next pixel starts at            \
         * l+3, so after each pixel the locals rotate by one           \
         * position (xst0 takes the spare lane) and channel            \
         * CH always uses xstCH. The rotation is undone at            \
         * write-back from the pixel count; on failure the             \
         * caller discards the tile either way, as before. */          \
        uint32_t xst0 = st[0], xst1 = st[1];                           \
        uint32_t xst2 = st[2], xst3 = st[3];                           \
        /* Job fields cached in locals (v0.22): stores                 \
         * through op/tp may alias *job, so the compiler               \
         * otherwise reloads job->scheme/w/tx0 per pixel. */           \
        uint32_t jw = job->w, jh = job->h;                             \
        uint32_t jtx0 = job->tx0, jty0 = job->ty0;                     \
        int jscheme = SCHEME;                                          \
        int jedge = job->edge_variant; \
        int jb01 = job->b01;                                 \
        const int dom = DOM; /* v0.23: per-tile transform is           \
         * a compile-time constant in each instantiation, so           \
         * the dom branches (pred source, clamp/range bounds,          \
         * inverse transform) fold away */                             \
        const int tile_mode = MODE;                                    \
        const uint8_t *jref = job->ref;                                \
        const uint8_t *jmodes = job->modes;                            \
        const int16_t *jmvs = job->mvs;                                \
        uint8_t *jrgb = job->rgb;                                      \
        uint32_t bw = (jw + BLOCK_SIZE - 1) / BLOCK_SIZE;              \
        mc_row_cache mc_cache;                                         \
        if (MODE != 1) /* dead in all-intra tiles (v0.23) */           \
            mc_row_cache_init(&mc_cache);                              \
        int prev_nz = 0; /* previous symbol != 0 (v0.23: the        \
         * full symbol is never read, only its zeroness) */            \
        int lane_parity = 0; /* v23 2-lane pixel parity */            \
        (void)lane_parity;                                            \
        int cross_r1 = 0; /* v18: coded ch1 residual (Ylift) */        \
        mode_shift_state ms;                                           \
        /* v0.22 decode trims, mirroring tile_residuals:               \
         * block-run tracking instead of per-pixel bx/blk              \
         * recomputation and mc_row_plane calls, advancing             \
         * output/trec/MC-plane pointers and hoisted                   \
         * inter context base. Same contexts, same rANS                \
         * steps, same checks. (A hoisted lo3[3] bound                 \
         * array was tried and reverted: stack loads per               \
         * channel cost more than the dom/ch branches                  \
         * they replaced.) */                                          \
        int inter_ctx_base = jscheme ? 222 : 48;                       \
        if (MODE != 2) /* dead in all-inter tiles (v0.23) */           \
            memset(&ms, 0, sizeof(ms));                                \
        for (ly = 0; ly < th; ly++) {                                  \
            uint32_t y = jty0 + ly;                                    \
            uint32_t by = y / BLOCK_SIZE;                              \
            size_t blk_row = (size_t)by * bw;                          \
            int lby = (int)(y - by * BLOCK_SIZE);                      \
            int row_interior = ly >= 2;                                \
            uint32_t bx = jtx0 / BLOCK_SIZE;                           \
            uint32_t run_end =                                         \
                (bx + 1) * BLOCK_SIZE - jtx0;                          \
            int inter = MODE == 2;                                             \
            const int16_t *pc0 = NULL;                                 \
            (void)blk_row; (void)lby; (void)pc0; (void)bx;             \
            uint8_t *op = jrgb +                                       \
                          ((size_t)y * jw + jtx0) * 3;                 \
            int16_t *tp =                                              \
                (DOM != DOM_RGB && trec != NULL)                       \
                    ? trec + (size_t)ly * tw * 3                       \
                    : NULL;                                            \
            if (run_end > tw)                                          \
                run_end = tw;                                          \
            for (lx = 0; lx < tw; lx++) {                              \
                uint32_t x = jtx0 + lx;                                \
                if (MODE != 1 && MODE != 3 && (lx == 0 || lx >= run_end)) { \
                    size_t blk;                                        \
                    if (lx != 0) {                                     \
                        bx++;                                          \
                        run_end = (bx + 1) * BLOCK_SIZE -              \
                                  jtx0;                                \
                        if (run_end > tw)                              \
                            run_end = tw;                              \
                    }                                                  \
                    blk = blk_row + bx;                                \
                    inter = MODE == 1 ? 0                              \
                                    : MODE == 2 ? 1                    \
                                                : (jref != NULL &&     \
                                                   jmodes != NULL &&   \
                                                   jmodes[blk] != 0);  \
                    if (inter) {                                       \
                        const int16_t *pl = mc_row_plane(              \
                            &mc_cache, jref, jw,                       \
                            jh, bx, by,                                \
                            bx - jtx0 / BLOCK_SIZE,                    \
                            jmvs[blk * 2],                             \
                            jmvs[blk * 2 + 1], dom);                   \
                        pc0 = pl + (lby + 2) * MC_PLANE_W +            \
                              (int)(x - bx * BLOCK_SIZE) + 2;          \
                    }                                                  \
                }                                                      \
                /* MODE 3 (mostly-intra tile): resolve inter           \
                 * per pixel, the pre-v0.22 loop shape. The            \
                 * block-run tracking variables stay dead,             \
                 * which is what the all-intra footage path            \
                 * needs; inter pixels are rare here, so the           \
                 * per-pixel mc_row_plane call is cheap. */            \
                if (MODE == 3) {                                       \
                    size_t blk;                                        \
                    bx = x / BLOCK_SIZE;                               \
                    blk = blk_row + bx;                                \
                    inter = (jref != NULL && jmodes != NULL &&         \
                             jmodes[blk] != 0);                        \
                    if (inter) {                                       \
                        const int16_t *pl = mc_row_plane(              \
                            &mc_cache, jref, jw, jh, bx, by,           \
                            bx - jtx0 / BLOCK_SIZE,                    \
                            jmvs[blk * 2], jmvs[blk * 2 + 1], dom);    \
                        pc0 = pl + (lby + 2) * MC_PLANE_W +            \
                              (int)(x - bx * BLOCK_SIZE) + 2;          \
                    }                                                  \
                }                                                      \
                int pred3[3], act3[3];                                 \
                int k3[3] = { 0, 0, 0 };                               \
                int ctxbase3[3] = { 0, 0, 0 };                         \
                int ctxstep3[3] = { 1, 1, 1 };                         \
                int auxbase3[3] = { 0, 0, 0 };                         \
                int px3[3];                                            \
                if (inter) {                                           \
                    for (ch = 0; ch < 3; ch++) {                       \
                        const int16_t *pc =                            \
                            pc0 + ch * (MC_PLANE_H *                   \
                                        MC_PLANE_W);                   \
                        int nb0 = pc[-1];                              \
                        int nb1 = pc[-MC_PLANE_W];                     \
                        int nb2 = pc[-MC_PLANE_W - 1];                 \
                        int nb3 = pc[-MC_PLANE_W + 1];                 \
                        int nb4 = pc[-2];                              \
                        int nb5 = pc[-2 * MC_PLANE_W];                 \
                        int nb6 = pc[-2 * MC_PLANE_W + 1];             \
                        act3[ch] = abs(nb0 - nb4) +                    \
                                   abs(nb1 - nb2) +                    \
                                   abs(nb1 - nb3) +                    \
                                   abs(nb0 - nb2) +                    \
                                   abs(nb1 - nb5) +                    \
                                   abs(nb3 - nb6);                     \
                        pred3[ch] = pc[0];                             \
                        ctxbase3[ch] =                                 \
                            inter_ctx_base +                           \
                            (((act3[ch] > 32) * 3 + ch) * 2);          \
                        ctxstep3[ch] = 1;                              \
                    }                                                  \
                    pc0++;                                             \
                } else {                                               \
                    if (row_interior && lx >= 2 &&                     \
                        lx + 1 < tw) {                                 \
                        /* Interior: every neighbour exists            \
                         * and is already reconstructed.               \
                         * trec is non-NULL here when                  \
                         * dom != DOM_RGB: an intra pixel              \
                         * means need_trec. */                         \
                        if (dom != DOM_RGB) {                          \
                            if (jscheme)                               \
                                intra_pred3_i16_dec(                   \
                                    tp, (size_t)tw * 3, pred3, k3,     \
                                    ctxbase3, ctxstep3, auxbase3);     \
                            else                                       \
                                intra_pred3_i16(                       \
                                    tp, (size_t)tw * 3, jscheme,       \
                                    pred3, k3, ctxbase3, ctxstep3,     \
                                    auxbase3);                         \
                        } else if (jscheme)                            \
                            intra_pred3_u8_dec(                        \
                                op, (size_t)jw * 3, y + 1 < jh, jb01,  \
                                pred3, k3, ctxbase3, ctxstep3,         \
                                auxbase3);                             \
                        else                                           \
                            intra_pred3_u8(                            \
                                op, (size_t)jw * 3,                    \
                                jscheme, y + 1 < jh, jb01, pred3, k3,  \
                                ctxbase3, ctxstep3, auxbase3);         \
                    } else {                                           \
                        int nb[7][3];                                  \
                        if (dom != DOM_RGB)                            \
                            intra_neighbors3_t(trec, lx, ly,           \
                                               tw, th, nb,             \
                                               jedge);                 \
                        else                                           \
                            intra_neighbors3(jrgb, jw,                 \
                                             x, y, lx, ly,             \
                                             tw, th, nb, jedge);       \
                        intra_pred3(nb, jscheme, dom == DOM_RGB,       \
                                    jb01, pred3, k3, ctxbase3,         \
                                    ctxstep3, auxbase3);               \
                    }                                                  \
                }                                                      \
                /* rANS step comment (v0.22, unchanged): no             \
                 * x >= 2^31 check is needed -- every lane's           \
                 * initial state is validated < 2^31, every            \
                 * table freq is <= 4096, so                            \
                 * f*(x>>12)+(slot-c) < 2^31, and the renorm           \
                 * shift only runs while x < 2^23, keeping              \
                 * (x<<8)|byte < 2^31. Each lane state stays            \
                 * in [2^23, 2^31) after every step. */                 \
                if (LANES == 4) {                                      \
                    DECODE_CHANNEL(0, xst0);                           \
                    DECODE_CHANNEL(1, xst1);                           \
                    DECODE_CHANNEL(2, xst2);                           \
                    uint32_t rot = xst0;                               \
                    xst0 = xst3;                                       \
                    xst3 = xst2;                                       \
                    xst2 = xst1;                                       \
                    xst1 = rot;                                        \
                } else if (LANES == 2) {                               \
                    /* xst0/xst1 are lanes 0/1 (no rotation);  \
                     * the pixel's first symbol lane alternates */\
                    if (lane_parity) {                                 \
                        DECODE_CHANNEL(0, xst1);                       \
                        DECODE_CHANNEL(1, xst0);                       \
                        DECODE_CHANNEL(2, xst1);                       \
                    } else {                                           \
                        DECODE_CHANNEL(0, xst0);                       \
                        DECODE_CHANNEL(1, xst1);                       \
                        DECODE_CHANNEL(2, xst0);                       \
                    }                                                  \
                    lane_parity ^= 1;                                  \
                } else {                                               \
                    DECODE_CHANNEL(0, xst0);                           \
                    DECODE_CHANNEL(1, xst0);                           \
                    DECODE_CHANNEL(2, xst0);                           \
                }                                                      \
                if (dom != DOM_RGB) {                                  \
                    int rgb3[3];                                       \
                    dom_inverse(dom, px3, rgb3);                       \
                    /* In-range channels can still invert              \
                     * outside 0..255 on corrupt input. */             \
                    if ((uint32_t)(rgb3[0] | rgb3[1] | rgb3[2]) >      \
                        255u)                                          \
                        return -1;                                     \
                    op[0] = (uint8_t)rgb3[0];                          \
                    op[1] = (uint8_t)rgb3[1];                          \
                    op[2] = (uint8_t)rgb3[2];                          \
                } else {                                               \
                    op[0] = (uint8_t)px3[0];                           \
                    op[1] = (uint8_t)px3[1];                           \
                    op[2] = (uint8_t)px3[2];                           \
                }                                                      \
                op += 3;                                               \
                if (tp != NULL)                                        \
                    tp += 3;                                           \
            }                                                          \
        }                                                              \
        {                                                              \
            /* Undo the per-pixel lane rotation: after P               \
             * pixels xst0 holds lane (3P mod 4)'s state. */           \
            if (LANES == 4) {                                          \
                int rot = (int)(((size_t)tw * th * 3) & 3);            \
                st[rot] = xst0;                                        \
                st[(rot + 1) & 3] = xst1;                              \
                st[(rot + 2) & 3] = xst2;                              \
                st[(rot + 3) & 3] = xst3;                              \
            } else {                                                   \
                st[0] = xst0;                                          \
                if (LANES == 2)                                        \
                    st[1] = xst1;                                      \
            }                                                          \
        }                                                              \
        *rptr_io = rptr;                                               \
        return 0;                                                      \
    }

DECODE_CODED_LOOP(decode_coded_mixed60_rgb, 0, 0, 0, 4)
DECODE_CODED_LOOP(decode_coded_mixed60_ycocg, 0, 0, 1, 4)
DECODE_CODED_LOOP(decode_coded_mixed60_gdiff, 0, 0, 2, 4)
DECODE_CODED_LOOP(decode_coded_mixed60_rdiff, 0, 0, 3, 4)
DECODE_CODED_LOOP(decode_coded_mixed60_ylift, 0, 0, 4, 4)
DECODE_CODED_LOOP(decode_coded_intra60_rgb, 1, 0, 0, 4)
DECODE_CODED_LOOP(decode_coded_intra60_ycocg, 1, 0, 1, 4)
DECODE_CODED_LOOP(decode_coded_intra60_gdiff, 1, 0, 2, 4)
DECODE_CODED_LOOP(decode_coded_intra60_rdiff, 1, 0, 3, 4)
DECODE_CODED_LOOP(decode_coded_intra60_ylift, 1, 0, 4, 4)
DECODE_CODED_LOOP(decode_coded_inter60_rgb, 2, 0, 0, 4)
DECODE_CODED_LOOP(decode_coded_inter60_ycocg, 2, 0, 1, 4)
DECODE_CODED_LOOP(decode_coded_inter60_gdiff, 2, 0, 2, 4)
DECODE_CODED_LOOP(decode_coded_inter60_rdiff, 2, 0, 3, 4)
DECODE_CODED_LOOP(decode_coded_inter60_ylift, 2, 0, 4, 4)
DECODE_CODED_LOOP(decode_coded_sparse60_rgb, 3, 0, 0, 4)
DECODE_CODED_LOOP(decode_coded_sparse60_ycocg, 3, 0, 1, 4)
DECODE_CODED_LOOP(decode_coded_sparse60_gdiff, 3, 0, 2, 4)
DECODE_CODED_LOOP(decode_coded_sparse60_rdiff, 3, 0, 3, 4)
DECODE_CODED_LOOP(decode_coded_sparse60_ylift, 3, 0, 4, 4)
DECODE_CODED_LOOP(decode_coded_mixed234_rgb, 0, 1, 0, 4)
DECODE_CODED_LOOP(decode_coded_mixed234_ycocg, 0, 1, 1, 4)
DECODE_CODED_LOOP(decode_coded_mixed234_gdiff, 0, 1, 2, 4)
DECODE_CODED_LOOP(decode_coded_mixed234_rdiff, 0, 1, 3, 4)
DECODE_CODED_LOOP(decode_coded_mixed234_ylift, 0, 1, 4, 4)
DECODE_CODED_LOOP(decode_coded_intra234_rgb, 1, 1, 0, 4)
DECODE_CODED_LOOP(decode_coded_intra234_ycocg, 1, 1, 1, 4)
DECODE_CODED_LOOP(decode_coded_intra234_gdiff, 1, 1, 2, 4)
DECODE_CODED_LOOP(decode_coded_intra234_rdiff, 1, 1, 3, 4)
DECODE_CODED_LOOP(decode_coded_intra234_ylift, 1, 1, 4, 4)
DECODE_CODED_LOOP(decode_coded_inter234_rgb, 2, 1, 0, 4)
DECODE_CODED_LOOP(decode_coded_inter234_ycocg, 2, 1, 1, 4)
DECODE_CODED_LOOP(decode_coded_inter234_gdiff, 2, 1, 2, 4)
DECODE_CODED_LOOP(decode_coded_inter234_rdiff, 2, 1, 3, 4)
DECODE_CODED_LOOP(decode_coded_inter234_ylift, 2, 1, 4, 4)
DECODE_CODED_LOOP(decode_coded_sparse234_rgb, 3, 1, 0, 4)
DECODE_CODED_LOOP(decode_coded_sparse234_ycocg, 3, 1, 1, 4)
DECODE_CODED_LOOP(decode_coded_sparse234_gdiff, 3, 1, 2, 4)
DECODE_CODED_LOOP(decode_coded_sparse234_rdiff, 3, 1, 3, 4)
DECODE_CODED_LOOP(decode_coded_sparse234_ylift, 3, 1, 4, 4)

/* Dispatch table [scheme][dom][mode] (v0.23): mode numbers
 * match the MODE template values (0 mixed, 1 intra, 2 inter,
 * 3 sparse). One indirect call per tile. */
typedef int (*decode_coded_fn)(tile_job *, const uint16_t *,
                               const uint16_t *,
                               const uint32_t *, int16_t *,
                               uint32_t[4], const uint8_t **,
                               const uint8_t *);
static const decode_coded_fn decode_coded_table[2][ZVX_NDOM][4] = {
    {
        { decode_coded_mixed60_rgb, decode_coded_intra60_rgb, decode_coded_inter60_rgb, decode_coded_sparse60_rgb },
        { decode_coded_mixed60_ycocg, decode_coded_intra60_ycocg, decode_coded_inter60_ycocg, decode_coded_sparse60_ycocg },
        { decode_coded_mixed60_gdiff, decode_coded_intra60_gdiff, decode_coded_inter60_gdiff, decode_coded_sparse60_gdiff },
        { decode_coded_mixed60_rdiff, decode_coded_intra60_rdiff, decode_coded_inter60_rdiff, decode_coded_sparse60_rdiff },
        { decode_coded_mixed60_ylift, decode_coded_intra60_ylift, decode_coded_inter60_ylift, decode_coded_sparse60_ylift },
    },
    {
        { decode_coded_mixed234_rgb, decode_coded_intra234_rgb, decode_coded_inter234_rgb, decode_coded_sparse234_rgb },
        { decode_coded_mixed234_ycocg, decode_coded_intra234_ycocg, decode_coded_inter234_ycocg, decode_coded_sparse234_ycocg },
        { decode_coded_mixed234_gdiff, decode_coded_intra234_gdiff, decode_coded_inter234_gdiff, decode_coded_sparse234_gdiff },
        { decode_coded_mixed234_rdiff, decode_coded_intra234_rdiff, decode_coded_inter234_rdiff, decode_coded_sparse234_rdiff },
        { decode_coded_mixed234_ylift, decode_coded_intra234_ylift, decode_coded_inter234_ylift, decode_coded_sparse234_ylift },
    },
};

/* v23 lane-gated variants (1/2 lanes), all tile modes
 * (routing inter/sparse tiles to the mixed loop cost
 * ~4-9% decode on pan; A/B v0.45). */
DECODE_CODED_LOOP(decode_coded_mixed60_rgb_l1, 0, 0, 0, 1)
DECODE_CODED_LOOP(decode_coded_mixed60_ycocg_l1, 0, 0, 1, 1)
DECODE_CODED_LOOP(decode_coded_mixed60_gdiff_l1, 0, 0, 2, 1)
DECODE_CODED_LOOP(decode_coded_mixed60_rdiff_l1, 0, 0, 3, 1)
DECODE_CODED_LOOP(decode_coded_mixed60_ylift_l1, 0, 0, 4, 1)
DECODE_CODED_LOOP(decode_coded_intra60_rgb_l1, 1, 0, 0, 1)
DECODE_CODED_LOOP(decode_coded_intra60_ycocg_l1, 1, 0, 1, 1)
DECODE_CODED_LOOP(decode_coded_intra60_gdiff_l1, 1, 0, 2, 1)
DECODE_CODED_LOOP(decode_coded_intra60_rdiff_l1, 1, 0, 3, 1)
DECODE_CODED_LOOP(decode_coded_intra60_ylift_l1, 1, 0, 4, 1)
DECODE_CODED_LOOP(decode_coded_inter60_rgb_l1, 2, 0, 0, 1)
DECODE_CODED_LOOP(decode_coded_inter60_ycocg_l1, 2, 0, 1, 1)
DECODE_CODED_LOOP(decode_coded_inter60_gdiff_l1, 2, 0, 2, 1)
DECODE_CODED_LOOP(decode_coded_inter60_rdiff_l1, 2, 0, 3, 1)
DECODE_CODED_LOOP(decode_coded_inter60_ylift_l1, 2, 0, 4, 1)
DECODE_CODED_LOOP(decode_coded_sparse60_rgb_l1, 3, 0, 0, 1)
DECODE_CODED_LOOP(decode_coded_sparse60_ycocg_l1, 3, 0, 1, 1)
DECODE_CODED_LOOP(decode_coded_sparse60_gdiff_l1, 3, 0, 2, 1)
DECODE_CODED_LOOP(decode_coded_sparse60_rdiff_l1, 3, 0, 3, 1)
DECODE_CODED_LOOP(decode_coded_sparse60_ylift_l1, 3, 0, 4, 1)
DECODE_CODED_LOOP(decode_coded_mixed234_rgb_l1, 0, 1, 0, 1)
DECODE_CODED_LOOP(decode_coded_mixed234_ycocg_l1, 0, 1, 1, 1)
DECODE_CODED_LOOP(decode_coded_mixed234_gdiff_l1, 0, 1, 2, 1)
DECODE_CODED_LOOP(decode_coded_mixed234_rdiff_l1, 0, 1, 3, 1)
DECODE_CODED_LOOP(decode_coded_mixed234_ylift_l1, 0, 1, 4, 1)
DECODE_CODED_LOOP(decode_coded_intra234_rgb_l1, 1, 1, 0, 1)
DECODE_CODED_LOOP(decode_coded_intra234_ycocg_l1, 1, 1, 1, 1)
DECODE_CODED_LOOP(decode_coded_intra234_gdiff_l1, 1, 1, 2, 1)
DECODE_CODED_LOOP(decode_coded_intra234_rdiff_l1, 1, 1, 3, 1)
DECODE_CODED_LOOP(decode_coded_intra234_ylift_l1, 1, 1, 4, 1)
DECODE_CODED_LOOP(decode_coded_inter234_rgb_l1, 2, 1, 0, 1)
DECODE_CODED_LOOP(decode_coded_inter234_ycocg_l1, 2, 1, 1, 1)
DECODE_CODED_LOOP(decode_coded_inter234_gdiff_l1, 2, 1, 2, 1)
DECODE_CODED_LOOP(decode_coded_inter234_rdiff_l1, 2, 1, 3, 1)
DECODE_CODED_LOOP(decode_coded_inter234_ylift_l1, 2, 1, 4, 1)
DECODE_CODED_LOOP(decode_coded_sparse234_rgb_l1, 3, 1, 0, 1)
DECODE_CODED_LOOP(decode_coded_sparse234_ycocg_l1, 3, 1, 1, 1)
DECODE_CODED_LOOP(decode_coded_sparse234_gdiff_l1, 3, 1, 2, 1)
DECODE_CODED_LOOP(decode_coded_sparse234_rdiff_l1, 3, 1, 3, 1)
DECODE_CODED_LOOP(decode_coded_sparse234_ylift_l1, 3, 1, 4, 1)
DECODE_CODED_LOOP(decode_coded_mixed60_rgb_l2, 0, 0, 0, 2)
DECODE_CODED_LOOP(decode_coded_mixed60_ycocg_l2, 0, 0, 1, 2)
DECODE_CODED_LOOP(decode_coded_mixed60_gdiff_l2, 0, 0, 2, 2)
DECODE_CODED_LOOP(decode_coded_mixed60_rdiff_l2, 0, 0, 3, 2)
DECODE_CODED_LOOP(decode_coded_mixed60_ylift_l2, 0, 0, 4, 2)
DECODE_CODED_LOOP(decode_coded_intra60_rgb_l2, 1, 0, 0, 2)
DECODE_CODED_LOOP(decode_coded_intra60_ycocg_l2, 1, 0, 1, 2)
DECODE_CODED_LOOP(decode_coded_intra60_gdiff_l2, 1, 0, 2, 2)
DECODE_CODED_LOOP(decode_coded_intra60_rdiff_l2, 1, 0, 3, 2)
DECODE_CODED_LOOP(decode_coded_intra60_ylift_l2, 1, 0, 4, 2)
DECODE_CODED_LOOP(decode_coded_inter60_rgb_l2, 2, 0, 0, 2)
DECODE_CODED_LOOP(decode_coded_inter60_ycocg_l2, 2, 0, 1, 2)
DECODE_CODED_LOOP(decode_coded_inter60_gdiff_l2, 2, 0, 2, 2)
DECODE_CODED_LOOP(decode_coded_inter60_rdiff_l2, 2, 0, 3, 2)
DECODE_CODED_LOOP(decode_coded_inter60_ylift_l2, 2, 0, 4, 2)
DECODE_CODED_LOOP(decode_coded_sparse60_rgb_l2, 3, 0, 0, 2)
DECODE_CODED_LOOP(decode_coded_sparse60_ycocg_l2, 3, 0, 1, 2)
DECODE_CODED_LOOP(decode_coded_sparse60_gdiff_l2, 3, 0, 2, 2)
DECODE_CODED_LOOP(decode_coded_sparse60_rdiff_l2, 3, 0, 3, 2)
DECODE_CODED_LOOP(decode_coded_sparse60_ylift_l2, 3, 0, 4, 2)
DECODE_CODED_LOOP(decode_coded_mixed234_rgb_l2, 0, 1, 0, 2)
DECODE_CODED_LOOP(decode_coded_mixed234_ycocg_l2, 0, 1, 1, 2)
DECODE_CODED_LOOP(decode_coded_mixed234_gdiff_l2, 0, 1, 2, 2)
DECODE_CODED_LOOP(decode_coded_mixed234_rdiff_l2, 0, 1, 3, 2)
DECODE_CODED_LOOP(decode_coded_mixed234_ylift_l2, 0, 1, 4, 2)
DECODE_CODED_LOOP(decode_coded_intra234_rgb_l2, 1, 1, 0, 2)
DECODE_CODED_LOOP(decode_coded_intra234_ycocg_l2, 1, 1, 1, 2)
DECODE_CODED_LOOP(decode_coded_intra234_gdiff_l2, 1, 1, 2, 2)
DECODE_CODED_LOOP(decode_coded_intra234_rdiff_l2, 1, 1, 3, 2)
DECODE_CODED_LOOP(decode_coded_intra234_ylift_l2, 1, 1, 4, 2)
DECODE_CODED_LOOP(decode_coded_inter234_rgb_l2, 2, 1, 0, 2)
DECODE_CODED_LOOP(decode_coded_inter234_ycocg_l2, 2, 1, 1, 2)
DECODE_CODED_LOOP(decode_coded_inter234_gdiff_l2, 2, 1, 2, 2)
DECODE_CODED_LOOP(decode_coded_inter234_rdiff_l2, 2, 1, 3, 2)
DECODE_CODED_LOOP(decode_coded_inter234_ylift_l2, 2, 1, 4, 2)
DECODE_CODED_LOOP(decode_coded_sparse234_rgb_l2, 3, 1, 0, 2)
DECODE_CODED_LOOP(decode_coded_sparse234_ycocg_l2, 3, 1, 1, 2)
DECODE_CODED_LOOP(decode_coded_sparse234_gdiff_l2, 3, 1, 2, 2)
DECODE_CODED_LOOP(decode_coded_sparse234_rdiff_l2, 3, 1, 3, 2)
DECODE_CODED_LOOP(decode_coded_sparse234_ylift_l2, 3, 1, 4, 2)
static const decode_coded_fn
    decode_coded_lanes_table[2][2][ZVX_NDOM][4] = {
    {
        {
            { decode_coded_mixed60_rgb_l1, decode_coded_intra60_rgb_l1, decode_coded_inter60_rgb_l1, decode_coded_sparse60_rgb_l1 },
            { decode_coded_mixed60_ycocg_l1, decode_coded_intra60_ycocg_l1, decode_coded_inter60_ycocg_l1, decode_coded_sparse60_ycocg_l1 },
            { decode_coded_mixed60_gdiff_l1, decode_coded_intra60_gdiff_l1, decode_coded_inter60_gdiff_l1, decode_coded_sparse60_gdiff_l1 },
            { decode_coded_mixed60_rdiff_l1, decode_coded_intra60_rdiff_l1, decode_coded_inter60_rdiff_l1, decode_coded_sparse60_rdiff_l1 },
            { decode_coded_mixed60_ylift_l1, decode_coded_intra60_ylift_l1, decode_coded_inter60_ylift_l1, decode_coded_sparse60_ylift_l1 },
        },
        {
            { decode_coded_mixed234_rgb_l1, decode_coded_intra234_rgb_l1, decode_coded_inter234_rgb_l1, decode_coded_sparse234_rgb_l1 },
            { decode_coded_mixed234_ycocg_l1, decode_coded_intra234_ycocg_l1, decode_coded_inter234_ycocg_l1, decode_coded_sparse234_ycocg_l1 },
            { decode_coded_mixed234_gdiff_l1, decode_coded_intra234_gdiff_l1, decode_coded_inter234_gdiff_l1, decode_coded_sparse234_gdiff_l1 },
            { decode_coded_mixed234_rdiff_l1, decode_coded_intra234_rdiff_l1, decode_coded_inter234_rdiff_l1, decode_coded_sparse234_rdiff_l1 },
            { decode_coded_mixed234_ylift_l1, decode_coded_intra234_ylift_l1, decode_coded_inter234_ylift_l1, decode_coded_sparse234_ylift_l1 },
        },
    },
    {
        {
            { decode_coded_mixed60_rgb_l2, decode_coded_intra60_rgb_l2, decode_coded_inter60_rgb_l2, decode_coded_sparse60_rgb_l2 },
            { decode_coded_mixed60_ycocg_l2, decode_coded_intra60_ycocg_l2, decode_coded_inter60_ycocg_l2, decode_coded_sparse60_ycocg_l2 },
            { decode_coded_mixed60_gdiff_l2, decode_coded_intra60_gdiff_l2, decode_coded_inter60_gdiff_l2, decode_coded_sparse60_gdiff_l2 },
            { decode_coded_mixed60_rdiff_l2, decode_coded_intra60_rdiff_l2, decode_coded_inter60_rdiff_l2, decode_coded_sparse60_rdiff_l2 },
            { decode_coded_mixed60_ylift_l2, decode_coded_intra60_ylift_l2, decode_coded_inter60_ylift_l2, decode_coded_sparse60_ylift_l2 },
        },
        {
            { decode_coded_mixed234_rgb_l2, decode_coded_intra234_rgb_l2, decode_coded_inter234_rgb_l2, decode_coded_sparse234_rgb_l2 },
            { decode_coded_mixed234_ycocg_l2, decode_coded_intra234_ycocg_l2, decode_coded_inter234_ycocg_l2, decode_coded_sparse234_ycocg_l2 },
            { decode_coded_mixed234_gdiff_l2, decode_coded_intra234_gdiff_l2, decode_coded_inter234_gdiff_l2, decode_coded_sparse234_gdiff_l2 },
            { decode_coded_mixed234_rdiff_l2, decode_coded_intra234_rdiff_l2, decode_coded_inter234_rdiff_l2, decode_coded_sparse234_rdiff_l2 },
            { decode_coded_mixed234_ylift_l2, decode_coded_intra234_ylift_l2, decode_coded_inter234_ylift_l2, decode_coded_sparse234_ylift_l2 },
        },
    },
};


#undef DECODE_CODED_LOOP
#undef DECODE_CHANNEL

/* New entropy mode tile decode (v13): four interleaved
 * 4-state rANS streams (flag, mag, sign, tail), each with
 * its own lane states and renorm pointer. The flag stream
 * carries one symbol per coded symbol (lane rotation as in
 * the old loop); mag and sign carry one per nonzero
 * residual and share a lane counter; tail carries one per
 * magnitude >= 8. Binary flag/sign steps are specialised:
 * one f0 load and a slot comparison, no 4096-entry stab.
 * Contexts are exactly the encoder's (new_mode_emit):
 * flagctx 402 from the W/N/NN/NE/WW/NW residual-zero
 * pattern (band < 3 intra; unsplit band 3 / inter),
 * magctx 252, signctx 270, tailctx band*3+ch.
 * Residual-zero neighbours come from zero-flag row
 * buffers plus W/WW/NW registers (the flag itself is
 * residual-zero). Corrupt-input checks:
 * empty binary context (f0 = 0xffff), mag symbol 0,
 * magnitude > 510, zero frequencies, renorm overrun, and
 * the caller's finish check (all 16 lane states back at
 * ZVX_RANS_L, every stream byte consumed). Templated on
 * tile mode mix and transform like the old loop. */
typedef struct {
    uint32_t st[4];
    const uint8_t *rptr;
    const uint8_t *rend;
} rans_stream4;

/* Magnitude-class tables indexed by min(mag, 8) (v0.33
 * decode): pm6_tab[m] = prevmag6_class(m) and w7_tab[m] =
 * wmag7_class(m) for m <= 8, saturating above (both classes
 * saturate at magnitude 8). The decode loop maintains the
 * classes as state (prev_mag6, wr_mag7[], wr_sign3[]) with
 * one table load per channel instead of recomputing them
 * from the residuals with compare chains at every use. */
static const int8_t pm6_tab[9] = { 0, 1, 2, 3, 3, 3, 4, 4, 5 };
static const int8_t w7_tab[9] = { 0, 1, 2, 3, 4, 4, 5, 5, 6 };

#define DECODE_NEW_CHANNEL(CH, FXVAR, WZVAR, LANES, SIGNAD)                           \
    do {                                                               \
        int auxbase = auxbase3[CH];                                    \
        int band = auxbase & 3;                                        \
        int grad = (auxbase >> 8) & 1; /* v0.35: see below */      \
        int flagctx, signctx = 0, magctx = 0;                          \
        int signbase = 0;                                          \
        int early_ctx = 0; /* v0.35: mag/sign ctx precomputed */   \
        int wmag7 = -1; /* lazy: from wr_mag[CH] below */      \
        int nfeat = nf[CH]; /* packed N-row features (v0.35) */   \
        int r = 0, px;                                                 \
        int msk = k3[CH];                                              \
        int mag = 0, sign = 0;                                         \
        uint32_t slot, f, f0;                                          \
        int flag;                                                      \
        if (!inter && band < 3)                                        \
            flagctx = ((CH * 2 + prev_nz) << 6) |                      \
                      ((WZVAR) << 5) | ((nfeat & 1) << 4) |           \
                      ((pz2[CH] & 1) << 3) |                           \
                      ((nef[CH] & 1) << 2) |                           \
                      (wwz[CH] << 1) | pnz[CH];                        \
        else                                                           \
            /* 384 + (ctx234 - 216) expanded: intra band 3     \
             * ctx234 = 216 + CH*2 + prev_nz, inter ctx234 =   \
             * 222 + ((act32*3 + CH) * 2) + prev_nz. The new-  \
             * mode loop never materialises ctx234 (v0.35):    \
             * its only other uses were ctx234 & 1 (the grad   \
             * bit, now auxbase bit 8) in the flag-lo/magbase/ \
             * tail formulas. */                                \
            flagctx = inter ? 390 +                                    \
                                  ((((auxbase >> 7) & 1) * 3 + CH)     \
                                   << 1) + prev_nz                     \
                            : 384 + CH * 2 + prev_nz;                  \
        if (flag_scheme == 1) {                                    \
            if (flagctx < 384)                                     \
                flagctx = flagctx * 6 + grad * 3 +            \
                          ((auxbase >> 2) & 3);                    \
            else {                                                 \
                if (wmag7 < 0)                                     \
                    wmag7 = w7_tab[wr_mag[CH] > 8 ? 8 : wr_mag[CH]];                           \
                flagctx = 2304 + (flagctx - 384) * 7 + wmag7;      \
            }                                                      \
        } else if (flag_scheme == 2) {                             \
            wmag7 = w7_tab[wr_mag[CH] > 8 ? 8 : wr_mag[CH]];                                   \
            flagctx = flagctx * 7 + wmag7;                         \
        } else if (flag_scheme >= 3) {         \
            if (flagctx < 384)                                     \
                flagctx = flagctx * 6 + grad * 3 +            \
                          ((auxbase >> 2) & 3);                    \
            else {                                                 \
                if (wmag7 < 0)                                     \
                    wmag7 = w7_tab[wr_mag[CH] > 8 ? 8 : wr_mag[CH]];                           \
                flagctx = flag_scheme == 7                         \
                              ? 4608 +                             \
                                    ((((flagctx - 384) * 15 +      \
                                       wmag5_from7(wmag7) * 3 +    \
                                       ((nfeat >> 1) & 3)) *       \
                                          2 +                      \
                                      (lx >= 2 && !wwz[CH])) *     \
                                         2 +                       \
                                     (((nef[CH] >> 5) & 7) > 0)) * \
                                        2 +                        \
                                    phase                          \
                          : flag_scheme == 6                       \
                              ? 4608 +                             \
                                    (((flagctx - 384) * 15 +       \
                                      wmag5_from7(wmag7) * 3 +     \
                                      ((nfeat >> 1) & 3)) *        \
                                         2 +                       \
                                     (lx >= 2 && !wwz[CH])) *      \
                                        2 +                        \
                                    phase                          \
                          : flag_scheme == 5                       \
                              ? 2304 + (flagctx - 384) * 15 +      \
                                    wmag5_from7(wmag7) * 3 +       \
                                    ((nfeat >> 1) & 3)             \
                              : 2304 + (flagctx - 384) * 9 +       \
                                    wmag3_from7(wmag7) * 3 +       \
                                    ((nfeat >> 1) & 3);            \
            }                                                      \
            if (flag_scheme >= 4 &&                                \
                !(flag_scheme >= 6 && flagctx >= 4608))            \
                flagctx = flagctx * 2 + phase;       \
        }                                                          \
        if (early_ok) {                                                \
            /* Early mag/sign contexts (v0.35 decode,         \
             * generalised v0.43): with sign3 both contexts    \
             * are fully known before the flag step, for       \
             * every flag/mag scheme (mag contexts read only   \
             * prev_mag6, the W/N/NE features and phase;       \
             * sign3 needs echsign + the NN sign class --      \
             * neither depends on this symbol's magnitude).    \
             * Computing them here lets the compiler schedule  \
             * the mag fc and sign f0 loads ahead of the flag  \
             * rANS step instead of serialising after it       \
             * (explicit prefetches of those rows measured     \
             * neutral and were dropped). The flag branch      \
             * below reuses magctx/signctx verbatim; zero      \
             * symbols pay the context arithmetic, so this     \
             * stays gated to sign3 frames (sign4/7 early      \
             * measured +2.7% on texture decode, v0.43). In    \
             * the scheme-specialised loops the tests fold. */ \
            int magbase;                                               \
            if (inter) {                                               \
                magbase = 57 + ((auxbase >> 7) & 1) * 3 + CH;          \
                signbase = 84 + ((auxbase >> 7) & 1) * 3 + CH;         \
            } else if (band == 3) {                                    \
                magbase = 54 + CH;                                     \
                signbase = 81 + CH;                                    \
            } else {                                                   \
                magbase = band * 18 + CH * 6 +                         \
                          ((auxbase >> 2) & 3) * 2 + grad;        \
                signbase = (band * 3 + CH) * 3 +                       \
                           ((auxbase >> 2) & 3);                       \
            }                                                          \
            if (mag_scheme >= 2 && mag_scheme <= 6 &&                  \
                wmag7 < 0)                                             \
                wmag7 = w7_tab[wr_mag[CH] > 8 ? 8 : wr_mag[CH]];       \
            magctx = mag_scheme_ctx_comp(                              \
                magbase, prev_mag6, wmag7 < 0 ? 0 : wmag7,             \
                mag_scheme == 6 ? ((nef[CH] >> 5) & 7)                 \
                : mag_scheme == 5                                      \
                    ? mag3_from5((nef[CH] >> 5) & 7)                   \
                : (mag_scheme == 3 || mag_scheme == 4)                 \
                    ? ((nfeat >> 1) & 3)                               \
                    : 0,                                               \
                mag_scheme, phase);                                    \
            signctx = (signbase * 3 + prev_sign3) * 9 +                \
                      (CH == 0 ? 0 : echsign) * 3 +                    \
                      ((pz2[CH] >> 3) & 3);                            \
            early_ctx = 1;                                             \
        }                                                              \
        if (SIGNAD & 2) {                                               \
            /* codec25 adaptive flag: winner-scheme context,            \
             * per-tile-reset KT model, serial arithmetic chain.        \
             * Renorm if-if: q0 in [1,4095] makes the new range         \
             * >= 4096, so at most two shifts restore >= 2^24. */       \
            uint32_t bound = (fad_range >> 12) *                        \
                             fad_prob0(fad, flagctx);                   \
            if (fad_code >= bound) {                                    \
                flag = 1;                                               \
                fad_code -= bound;                                      \
                fad_range -= bound;                                     \
            } else {                                                    \
                flag = 0;                                               \
                fad_range = bound;                                      \
            }                                                           \
            fad_update(fad, flagctx, flag);                             \
            if (fad_range < 0x01000000u) {                              \
                fad_code = (fad_code << 8) |                            \
                    (frptr < frend ? *frptr++                           \
                                   : (fad_overrun++, 0));               \
                fad_range <<= 8;                                        \
                if (fad_range < 0x01000000u) {                          \
                    fad_code = (fad_code << 8) |                        \
                        (frptr < frend ? *frptr++                       \
                                       : (fad_overrun++, 0));           \
                    fad_range <<= 8;                                    \
                }                                                       \
            }                                                           \
        } else {                                                        \
        f0 = bin_f0[flagctx];                                          \
        if (ZVX_UNLIKELY(f0 == 0xffffu))                               \
            return -1;                                                 \
        slot = (FXVAR) & (ZVX_RANS_PROB_SIZE - 1);                     \
        flag = slot >= f0;                                             \
        f = flag ? ZVX_RANS_PROB_SIZE - f0 : f0;                       \
        (FXVAR) = f * ((FXVAR) >> ZVX_RANS_PROB_BITS) +                \
                  (slot - (flag ? f0 : 0));                            \
        /* Renorm: at most two bytes (post-step state                       \
         * >= 2^11), so if-if replaces the loop. */                         \
        if ((FXVAR) < ZVX_RANS_L) {                                         \
            if (frptr >= frend)                                             \
                return -1;                                                  \
            FXVAR = ((FXVAR) << 8) | *frptr++;                              \
            if ((FXVAR) < ZVX_RANS_L) {                                     \
                if (frptr >= frend)                                         \
                    return -1;                                              \
                FXVAR = ((FXVAR) << 8) | *frptr++;                          \
            }                                                               \
        }                                                                   \
        }                                                               \
        wwz[CH] = (WZVAR);                                             \
        (WZVAR) = !flag;                                               \
        if (tail_scheme == 5)                                          \
            nwz[CH] = pnz[CH];                                         \
        pnz[CH] = nfeat & 1;                                           \
        if (ZVX_LIKELY(flag)) {                                        \
            uint32_t msym, pfc, tsym;                                  \
            if (!early_ctx) {                                          \
                int magbase;                                 \
                if (inter) {                                           \
                    magbase = 57 + ((auxbase >> 7) & 1) * 3 + CH;      \
                    signbase = 84 + ((auxbase >> 7) & 1) * 3 + CH;     \
                } else if (band == 3) {                                \
                    magbase = 54 + CH;                                 \
                    signbase = 81 + CH;                                \
                } else {                                               \
                    magbase = band * 18 + CH * 6 +                     \
                              ((auxbase >> 2) & 3) * 2 + grad;    \
                    signbase = (band * 3 + CH) * 3 +                   \
                               ((auxbase >> 2) & 3);                   \
                }                                                      \
                if (mag_scheme >= 2 && mag_scheme <= 6 &&          \
                    wmag7 < 0)                                     \
                    wmag7 = w7_tab[wr_mag[CH] > 8 ? 8 : wr_mag[CH]];                           \
                magctx = mag_scheme_ctx_comp(                      \
                    magbase, prev_mag6,                            \
                    wmag7 < 0 ? 0 : wmag7,                         \
                    mag_scheme == 6 ? ((nef[CH] >> 5) & 7)         \
                    : mag_scheme == 5                              \
                        ? mag3_from5((nef[CH] >> 5) & 7)           \
                    : (mag_scheme == 3 || mag_scheme == 4)         \
                        ? ((nfeat >> 1) & 3)                       \
                        : 0,                                       \
                    mag_scheme, phase);                            \
                signctx = signbase * 3 + prev_sign3;                   \
            }                                                          \
            uint32_t mst, sst;                                         \
            switch (nzcnt) {                                           \
            case 0: mst = mst0; sst = sst0; break;                     \
            case 1:                                                    \
                mst = LANES == 1 ? mst0 : mst1;                        \
                sst = LANES == 1 ? sst0 : sst1;                        \
                break;                                                 \
            default:                                                   \
                mst = LANES == 4 ? mst2 : mst0;                        \
                sst = LANES == 4 ? sst2 : sst0;                        \
                break;                                                 \
            }                                                          \
            slot = mst & (ZVX_RANS_PROB_SIZE - 1);                     \
            {                                                          \
                /* Magnitude from the fc row thresholds only   \
                 * (v0.35 decode): the branchless cumulative    \
                 * count the ambiguous-bucket fallback used     \
                 * (absent symbols carry the next present       \
                 * symbol's cum, so the count is exact; an      \
                 * empty context gives msym 8 with f = 0 and    \
                 * is rejected below, as before). Dropping the  \
                 * mag_coarse bucket load removes a second      \
                 * random cache line (378x256 B table) from     \
                 * every nonzero symbol; the fc row is one      \
                 * 64 B line and pfc comes from it directly. */  \
                const uint32_t *mfc =                                  \
                    mag_fc + ((size_t)magctx << 4);                    \
                msym = 1u + (slot >= (mfc[2] >> 13)) +                 \
                       (slot >= (mfc[3] >> 13)) +                      \
                       (slot >= (mfc[4] >> 13)) +                      \
                       (slot >= (mfc[5] >> 13)) +                      \
                       (slot >= (mfc[6] >> 13)) +                      \
                       (slot >= (mfc[7] >> 13)) +                      \
                       (slot >= (mfc[8] >> 13));                       \
                pfc = mfc[msym];                                       \
            }                                                          \
            f = pfc & 0x1fffu;                                         \
            if (ZVX_UNLIKELY(f == 0 || msym == 0))                     \
                return -1;                                             \
            mst = f * (mst >> ZVX_RANS_PROB_BITS) +                    \
                  (slot - (pfc >> 13));                                \
            /* Renorm: at most two bytes (post-step state                   \
             * >= 2^11), so if-if replaces the loop. */                     \
            if (mst < ZVX_RANS_L) {                                         \
                if (mrptr >= mrend)                                         \
                    return -1;                                              \
                mst = (mst << 8) | *mrptr++;                                \
                if (mst < ZVX_RANS_L) {                                     \
                    if (mrptr >= mrend)                                     \
                        return -1;                                          \
                    mst = (mst << 8) | *mrptr++;                            \
                }                                                           \
            }                                                               \
            if (ZVX_UNLIKELY(msym == ZVX_MAG_CAP)) {                   \
                if ((tail_scheme == 1 || tail_scheme >= 3) &&      \
                    wmag7 < 0)                                     \
                    wmag7 = w7_tab[wr_mag[CH] > 8 ? 8 : wr_mag[CH]];                           \
                int tctx = tail_scheme_ctx_comp(                   \
                    band * 3 + CH,                                 \
                    (!inter && band < 3) ? grad : 0,          \
                    wmag7 < 0 ? 0 : wmag7,                         \
                    tail_scheme >= 4 ? ((nef[CH] >> 5) & 7)        \
                                     : ((nfeat >> 5) & 7),         \
                    tail_scheme,                                   \
                    lx > 0 && ly > 0 && !nwz[CH]);                 \
                uint32_t tst;                                          \
                switch (tailcnt) {                                     \
                case 0: tst = tst0; break;                             \
                case 1: tst = LANES == 1 ? tst0 : tst1; break;         \
                default: tst = LANES == 4 ? tst2 : tst0; break;        \
                }                                                      \
                slot = tst & (ZVX_RANS_PROB_SIZE - 1);                 \
                tsym = tail_coarse[((size_t)tctx << 10) +              \
                                   (slot >> 2)];                       \
                if (ZVX_UNLIKELY(tsym == 0xffffu))                     \
                    tsym = tail_stab[(size_t)tctx *                    \
                                         ZVX_RANS_PROB_SIZE +          \
                                     slot];                            \
                pfc = tail_fc[(size_t)tctx * 512 + tsym];              \
                f = pfc & 0x1fffu;                                     \
                if (f == 0)                                            \
                    return -1;                                         \
                tst = f * (tst >> ZVX_RANS_PROB_BITS) +                \
                      (slot - (pfc >> 13));                            \
                /* Renorm: at most two bytes (post-step state               \
                 * >= 2^11), so if-if replaces the loop. */                 \
                if (tst < ZVX_RANS_L) {                                     \
                    if (trptr >= trend)                                     \
                        return -1;                                          \
                    tst = (tst << 8) | *trptr++;                            \
                    if (tst < ZVX_RANS_L) {                                 \
                        if (trptr >= trend)                                 \
                            return -1;                                      \
                        tst = (tst << 8) | *trptr++;                        \
                    }                                                       \
                }                                                           \
                switch (tailcnt) {                                     \
                case 0: tst0 = tst; break;                             \
                case 1:                                                \
                    if (LANES == 1) tst0 = tst; else tst1 = tst;       \
                    break;                                             \
                default:                                               \
                    if (LANES == 4) tst2 = tst; else tst0 = tst;       \
                    break;                                             \
                }                                                      \
                tailcnt++;                                             \
                mag = ZVX_MAG_CAP + (int)tsym;                         \
                if (mag > 510)                                         \
                    return -1;                                         \
            } else {                                                   \
                mag = (int)msym;                                       \
            }                                                          \
            if (sign_scheme == 1)                                  \
                signctx = signctx * 9 +                           \
                          (CH == 0 ? 0 : echsign) * 3 +            \
                          (mag > 1) + (mag > 3);                   \
            else if (sign_scheme == 2)                             \
                signctx = signctx * 6 + wr_sign3[CH] * 2 +         \
                          (mag >= 8);                              \
            else if (sign_scheme == 3 && !early_ctx)               \
                signctx = signctx * 9 +                           \
                          (CH == 0 ? 0 : echsign) * 3 +            \
                          ((pz2[CH] >> 3) & 3);                    \
            else if (sign_scheme == 7 && !early_ctx)               \
                signctx = (signctx * 9 +                           \
                           ((pz2[CH] >> 3) & 3) * 3 +              \
                           wr_sign3[CH]) * 2 +                     \
                          (((nfeat >> 5) & 7) >= 2);              \
            else if (sign_scheme == 6 && !early_ctx)               \
                signctx = ((signctx * 9 +                          \
                            ((pz2[CH] >> 3) & 3) * 3 +             \
                            wr_sign3[CH]) *                        \
                               2 +                                 \
                           (mag >= 8)) *                           \
                              2 +                                  \
                          (((nfeat >> 5) & 7) >= 2);               \
            else if (sign_scheme == 5 && !early_ctx)               \
                signctx = (signctx * 9 +                           \
                           ((pz2[CH] >> 3) & 3) * 3 +              \
                           wr_sign3[CH]) * 2 + (mag >= 8);         \
            else if (sign_scheme == 4 && !early_ctx)               \
                signctx = signctx * 9 +                           \
                          ((pz2[CH] >> 3) & 3) * 3 +               \
                          wr_sign3[CH];                            \
            else if (sign_scheme == 8 && !early_ctx)               \
                signctx = (signctx * 9 +                           \
                           (CH == 0 ? 0 : echsign) * 3 +            \
                           ((pz2[CH] >> 3) & 3)) *                 \
                              3 +                                  \
                          wwr_sign3[CH];                           \
            else if (sign_scheme == 8)                             \
                /* early_ctx: signctx is the sign3 context */      \
                signctx = signctx * 3 + wwr_sign3[CH];             \
            if (SIGNAD & 1) {                                              \
                /* codec24 adaptive sign: winner-scheme context,       \
                 * per-tile-reset capped-count parent-mixed model,      \
                 * serial arithmetic chain. */                 \
                int sad_pctx = (signctx * sad_div) >> 16;              \
                uint32_t bound = (sad_range >> 12) *                   \
                    sad_prob0(sad, signctx, sad_pctx);                 \
                if (sad_code >= bound) {                               \
                    sign = 1;                                          \
                    sad_code -= bound;                                 \
                    sad_range -= bound;                                \
                } else {                                               \
                    sign = 0;                                          \
                    sad_range = bound;                                 \
                }                                                      \
                sad_update(sad, signctx, sad_pctx, sign);               \
                /* One renorm byte always suffices: q0 is in          \
                 * [32, 4064] (counts <= 62), so the new range is      \
                 * >= 2^17 (bound >= (range>>12)*32, or                 \
                 * range-bound >= range/128) and one shift restores     \
                 * range >= 2^24. Same bytes consumed, same overrun. */ \
                if (sad_range < 0x01000000u) {                         \
                    sad_code = (sad_code << 8) |                       \
                        (srptr < srend ? *srptr++                      \
                                       : (sad_overrun++, 0));          \
                    sad_range <<= 8;                                   \
                }                                                      \
            } else {                                                   \
            f0 = sign_f0[signctx];                          \
            if (ZVX_UNLIKELY(f0 == 0xffffu))                           \
                return -1;                                             \
            slot = sst & (ZVX_RANS_PROB_SIZE - 1);                     \
            sign = slot >= f0;                                         \
            f = sign ? ZVX_RANS_PROB_SIZE - f0 : f0;                   \
            sst = f * (sst >> ZVX_RANS_PROB_BITS) +                    \
                  (slot - (sign ? f0 : 0));                            \
            /* Renorm: at most two bytes (post-step state                   \
             * >= 2^11), so if-if replaces the loop. */                     \
            if (sst < ZVX_RANS_L) {                                         \
                if (srptr >= srend)                                         \
                    return -1;                                              \
                sst = (sst << 8) | *srptr++;                                \
                if (sst < ZVX_RANS_L) {                                     \
                    if (srptr >= srend)                                     \
                        return -1;                                          \
                    sst = (sst << 8) | *srptr++;                            \
                }                                                           \
            }                                                               \
            }                                                               \
            switch (nzcnt) {                                           \
            case 0: mst0 = mst; sst0 = sst; break;                     \
            case 1:                                                    \
                if (LANES == 1) { mst0 = mst; sst0 = sst; }            \
                else { mst1 = mst; sst1 = sst; }                       \
                break;                                                 \
            default:                                                   \
                if (LANES == 4) { mst2 = mst; sst2 = sst; }            \
                else { mst0 = mst; sst0 = sst; }                       \
                break;                                                 \
            }                                                          \
            nzcnt++;                                                   \
            r = sign ? -mag : mag;                                     \
        }                                                              \
        prev_nz = flag;                                                \
        prev_mag6 = pm6_tab[mag > 8 ? 8 : mag];                        \
        prev_sign3 = flag * (sign + 1);                                \
        if (CH == 0)                                                   \
            echsign = prev_sign3;                                      \
        /* wmag7 derived lazily (v0.35) from wr_mag at its   \
         * use sites; the store itself is gated to frames    \
         * whose schemes can read it (v0.43 decode), as is   \
         * wr_sign3 (sign2/4/5/6/7 only). In the             \
         * specialised loops the tests fold. */               \
        if (flag_scheme >= 1 || mag_scheme >= 2 ||                     \
            tail_scheme == 1 || tail_scheme >= 3)                      \
            wr_mag[CH] = mag;                                          \
        if (sign_scheme == 8)                                          \
            wwr_sign3[CH] = wr_sign3[CH];                              \
        if (sign_scheme == 2 || sign_scheme >= 4)                      \
            wr_sign3[CH] = prev_sign3;                                 \
        /* Packed neighbour features for the rows below:       \
         * bit0 residual-zero, bits1-2 mag3, bits3-4 sign3.    \
         * One byte store replaces the three row stores, and   \
         * nf/nef register-cache the N/NE bytes (shifted       \
         * here; the NE reload reads the +6 pad at row end    \
         * and is discarded by the next row's re-init). */      \
        {                                                          \
            /* Only the fields some scheme of this frame reads   \
             * are stored (v0.37 decode): mag3 bits feed flag3/4 \
             * hi and mag3/4, sign3 bits sign3/4/5/6/7, mag5     \
             * bits tail2/3 (N), tail4/5, mag5/6 and flag7      \
             * (NE) and sign6/7 (N >= 2). Every reader of the   \
             * mag5 bits must appear in the store test: mag5    \
             * was missing (v0.42 review), so a mag5 frame with \
             * flag < 7, sign < 6 and tail < 2 decoded with a   \
             * zero NE feature and desynchronised. In the       \
             * specialised loops the tests fold; flag ==        \
             * (mag > 0) by construction. Unread fields stay     \
             * zero and are never read back this frame. */       \
            int feat = !flag;                                      \
            if (flag_scheme >= 3 || mag_scheme >= 3)               \
                feat |= (flag + (mag > 2)) << 1;                   \
            if (sign_scheme >= 3)                                  \
                feat |= prev_sign3 << 3;                           \
            if (tail_scheme >= 2 || mag_scheme == 5 ||             \
                mag_scheme == 6 || sign_scheme >= 6 ||             \
                flag_scheme == 7)                                  \
                feat |= (flag + (mag > 1) + (mag > 3) +            \
                         (mag > 7)) << 5;                          \
            *cz++ = (uint8_t)feat;                                 \
        }                                                          \
        nf[CH] = nef[CH];                                              \
        nef[CH] = pz[6 + CH];                                          \
        if (CH == 2 && !inter && dom == DOM_YLIFT)                     \
            r += cross_term(cross_r1);                                 \
        if (inter) {                                                   \
            px = pred3[CH] + r;                                        \
            if (CH == 1)                                               \
                cross_r1 = r;                                          \
        } else {                                                       \
            msk = mode_shift_ctx(k3[CH], auxbase,                      \
                                 dom == DOM_RGB, tile_mode == 1);           \
            int shift = mode_shift_get(&ms, msk);                      \
            int sadj = mode_shift_clamps(pred3[CH], shift, dom, CH)    \
                           ? 0                                         \
                           : shift;                                    \
            px = resid_unwrap_px(pred3[CH] + r + sadj, dom, CH);       \
            if (CH == 1) /* true (unwrapped) r1 for cross */           \
                cross_r1 = px - pred3[CH] - sadj;                      \
        }                                                              \
        /* No per-channel range check for non-RGB doms: the     \
         * rgb OR check after the inverse transform rejects     \
         * exactly the same pixels (rgb in [0,255]^3 implies    \
         * every channel in its range for all four non-RGB     \
         * transforms). RGB keeps the check (it is the rgb     \
         * check there). tp/mode-shift state written before     \
         * the rgb check is discarded with the tile on          \
         * failure. */                                          \
        if (dom == DOM_RGB && (px < 0 || px > 255))                \
            return -1;                                                 \
        px3[CH] = px;                                                  \
        if (tp != NULL)                                                \
            tp[CH] = (int16_t)px;                                      \
        if (!inter)                                                    \
            mode_shift_update_dec(&ms, msk, px - pred3[CH]);               \
    } while (0)

#define DECODE_NEW_LOOP_IMPL2(NAME, MODE, DOM, FS, MS, SS, TS, LANES, SIGNAD)          \
    static int ZVX_DECODE_ATTR NAME(                                   \
        tile_job *job, const uint16_t *bin_f0,                         \
        const uint16_t *mag_stab, const uint32_t *mag_fc,              \
        const uint16_t *tail_stab, const uint32_t *tail_fc,            \
        const uint8_t *mag_coarse, const uint16_t *tail_coarse,        \
        int16_t *trec, rans_stream4 streams[4])                        \
    {                                                                  \
        uint32_t tw = job->tw, th = job->th, lx, ly;                   \
        int ch;                                                        \
        (void)mag_stab; /* v0.32: fallback is cum search */            \
        (void)mag_coarse; /* v0.35: fc thresholds only */              \
        uint32_t xst0 = streams[0].st[0], xst1 = streams[0].st[1];     \
        uint32_t xst2 = streams[0].st[2], xst3 = streams[0].st[3];     \
        const uint8_t *frptr = streams[0].rptr;                        \
        const uint8_t *frend = streams[0].rend;                        \
        uint32_t mst0 = streams[1].st[0], mst1 = streams[1].st[1];     \
        uint32_t mst2 = streams[1].st[2], mst3 = streams[1].st[3];     \
        uint32_t sst0 = streams[2].st[0], sst1 = streams[2].st[1];     \
        uint32_t sst2 = streams[2].st[2], sst3 = streams[2].st[3];     \
        uint32_t tst0 = streams[3].st[0], tst1 = streams[3].st[1];     \
        uint32_t tst2 = streams[3].st[2], tst3 = streams[3].st[3];     \
        int mrot = 0, trot = 0;                                        \
        int lane_parity = 0; /* v23 2-lane pixel parity */             \
        (void)lane_parity;                                             \
        const uint8_t *mrptr = streams[1].rptr;                        \
        const uint8_t *mrend = streams[1].rend;                        \
        const uint8_t *srptr = streams[2].rptr;                        \
        const uint8_t *srend = streams[2].rend;                        \
        const uint8_t *trptr = streams[3].rptr;                        \
        const uint8_t *trend = streams[3].rend;                        \
        sad_state *sad = &sad_tls;                                     \
        uint32_t sad_code = 0, sad_range = 0xffffffffu;                \
        uint32_t sad_overrun = 0;                                      \
        (void)sad; (void)sad_code; (void)sad_range;                     \
        (void)sad_overrun;                                             \
        fad_state *fad = &fad_tls;                                     \
        uint32_t fad_code = 0, fad_range = 0xffffffffu;                \
        uint32_t fad_overrun = 0;                                      \
        (void)fad; (void)fad_code; (void)fad_range;                    \
        (void)fad_overrun;                                             \
        if (SIGNAD & 2) {                                              \
            int fad_i;                                                 \
            fad_state_init(fad, FS >= 0 ? FS                           \
                                        : job->win_scheme[0]);         \
            for (fad_i = 0; fad_i < 4; fad_i++)                        \
                fad_code = (fad_code << 8) |                           \
                    (frptr < frend ? *frptr++                          \
                                   : (fad_overrun++, 0));              \
        }                                                              \
        if (SIGNAD & 1) {                                              \
            int sad_i;                                                 \
            sad_state_init(sad, SS >= 0 ? SS                           \
                                        : job->win_scheme[2]);         \
            for (sad_i = 0; sad_i < 4; sad_i++)                        \
                sad_code = (sad_code << 8) |                           \
                    (srptr < srend ? *srptr++                          \
                                   : (sad_overrun++, 0));              \
        }                                                              \
        int nzcnt = 0, tailcnt = 0;                                    \
        uint32_t jw = job->w, jh = job->h;                             \
        uint32_t jtx0 = job->tx0, jty0 = job->ty0;                     \
        int jedge = job->edge_variant; \
        int jb01 = job->b01;                                 \
        const int dom = DOM;                                           \
        const int tile_mode = MODE;                                    \
        const uint8_t *jref = job->ref;                                \
        const uint8_t *jmodes = job->modes;                            \
        const int16_t *jmvs = job->mvs;                                \
        uint8_t *jrgb = job->rgb;                                      \
        uint32_t bw = (jw + BLOCK_SIZE - 1) / BLOCK_SIZE;              \
        mc_row_cache mc_cache;                                         \
        int prev_nz = 0, prev_mag6 = 0, prev_sign3 = 0;                \
        int flag_scheme = FS >= 0 ? FS : job->win_scheme[0];       \
        int mag_scheme = MS >= 0 ? MS : job->win_scheme[1];        \
        int sign_scheme = SS >= 0 ? SS : job->win_scheme[2];       \
        int tail_scheme = TS >= 0 ? TS : job->win_scheme[3];       \
        int flag_nctx = flag_scheme_nctx[flag_scheme];             \
        int early_ok = sign_scheme == 3 || sign_scheme == 8;       \
        int sad_div = sad_parent_mult[sign_scheme];                 \
        (void)sad_div;                                             \
        const uint16_t *sign_f0 = bin_f0 + flag_nctx;              \
        int phase = 0;                                             \
        int echsign = 0;                                               \
        mode_shift_state ms;                                           \
        /* Packed neighbour-feature rows (v0.35 decode): one    \
         * byte per symbol -- bit0 residual-zero, bits1-2       \
         * mag3 (N-row feature for flag3/mag3), bits3-4 sign3  \
         * (NN-row feature for sign3) -- in three rotating     \
         * rows, replacing the separate zero/mag3/sign3 rows   \
         * (three byte stores per symbol become one, and the   \
         * N byte serves both the zero flag and nmag3). +6     \
         * pad: the NE register reload pz[6 + CH] at the last  \
         * columns lands on pad bytes, which stay zero (cz     \
         * writes only tw*3 bytes a row); the reloaded value   \
         * is discarded by the next row's re-init. Zero-       \
         * initialised, so above-tile features read 0. Same    \
         * context values as the separate rows. */              \
        uint8_t feat_bufs[3][TILE_SIZE * 3 + 6];                       \
        uint8_t *prevfeat = feat_bufs[0];                              \
        uint8_t *prevprevfeat = feat_bufs[1];                          \
        uint8_t *curfeat = feat_bufs[2];                               \
        int cross_r1 = 0;                                              \
        memset(feat_bufs, 0, sizeof(feat_bufs));                       \
        if (MODE != 1)                                                 \
            mc_row_cache_init(&mc_cache);                              \
        if (MODE != 2)                                                 \
            memset(&ms, 0, sizeof(ms));                                \
        for (ly = 0; ly < th; ly++) {                                  \
            uint32_t y = jty0 + ly;                                    \
            uint32_t by = y / BLOCK_SIZE;                              \
            size_t blk_row = (size_t)by * bw;                          \
            int lby = (int)(y - by * BLOCK_SIZE);                      \
            int row_interior = ly >= 2;                                \
            uint32_t bx = jtx0 / BLOCK_SIZE;                           \
            uint32_t run_end = (bx + 1) * BLOCK_SIZE - jtx0;           \
            int inter = MODE == 2;                                     \
            const int16_t *pc0 = NULL;                                 \
            uint8_t *op = jrgb + ((size_t)y * jw + jtx0) * 3;          \
            int16_t *tp = (DOM != DOM_RGB && trec != NULL)             \
                              ? trec + (size_t)ly * tw * 3             \
                              : NULL;                                  \
            (void)blk_row; (void)lby; (void)pc0; (void)bx;             \
            if (run_end > tw)                                          \
                run_end = tw;                                          \
            const uint8_t *pz = prevfeat;                              \
            const uint8_t *pz2 = prevprevfeat;                         \
            int nf[3] = { pz[0], pz[1], pz[2] };                       \
            int nef[3] = { pz[3], pz[4], pz[5] };                      \
            int wwz[3] = { 0, 0, 0 };                                  \
            int pnz[3] = { 0, 0, 0 };                                  \
            int nwz[3] = { 0, 0, 0 }; /* NW zero (tail 5) */          \
            uint8_t *cz = curfeat;                                     \
            int wz0 = 0, wz1 = 0, wz2 = 0;                             \
            phase = (int)((jtx0 + y) & 1u);                        \
            int wr_mag[3] = { 0, 0, 0 };                           \
            int wr_sign3[3] = { 0, 0, 0 };                         \
            int wwr_sign3[3] = { 0, 0, 0 }; /* WW sign (sign 8) */ \
            for (lx = 0; lx < tw; lx++) {                              \
                uint32_t x = jtx0 + lx;                                \
                if (MODE != 1 && MODE != 3 &&                          \
                    (lx == 0 || lx >= run_end)) {                      \
                    size_t blk;                                        \
                    if (lx != 0) {                                     \
                        bx++;                                          \
                        run_end = (bx + 1) * BLOCK_SIZE - jtx0;        \
                        if (run_end > tw)                              \
                            run_end = tw;                              \
                    }                                                  \
                    blk = blk_row + bx;                                \
                    inter = MODE == 2                                  \
                                ? 1                                    \
                                : (jref != NULL && jmodes != NULL &&   \
                                   jmodes[blk] != 0);                  \
                    if (inter) {                                       \
                        const int16_t *pl = mc_row_plane(              \
                            &mc_cache, jref, jw, jh, bx, by,           \
                            bx - jtx0 / BLOCK_SIZE, jmvs[blk * 2],     \
                            jmvs[blk * 2 + 1], dom);                   \
                        pc0 = pl + (lby + 2) * MC_PLANE_W +            \
                              (int)(x - bx * BLOCK_SIZE) + 2;          \
                    }                                                  \
                }                                                      \
                if (MODE == 3) {                                       \
                    size_t blk;                                        \
                    bx = x / BLOCK_SIZE;                               \
                    blk = blk_row + bx;                                \
                    inter = (jref != NULL && jmodes != NULL &&         \
                             jmodes[blk] != 0);                        \
                    if (inter) {                                       \
                        const int16_t *pl = mc_row_plane(              \
                            &mc_cache, jref, jw, jh, bx, by,           \
                            bx - jtx0 / BLOCK_SIZE, jmvs[blk * 2],     \
                            jmvs[blk * 2 + 1], dom);                   \
                        pc0 = pl + (lby + 2) * MC_PLANE_W +            \
                            (int)(x - bx * BLOCK_SIZE) + 2;            \
                    }                                                  \
                }                                                      \
                int pred3[3], act3[3];                                 \
                int k3[3] = { 0, 0, 0 };                               \
                int ctxbase3[3] = { 0, 0, 0 };                         \
                int ctxstep3[3] = { 1, 1, 1 };                         \
                int auxbase3[3] = { 0, 0, 0 };                         \
                int px3[3];                                            \
                if (inter) {                                           \
                    for (ch = 0; ch < 3; ch++) {                       \
                        const int16_t *pc =                            \
                            pc0 + ch * (MC_PLANE_H * MC_PLANE_W);      \
                        int nb0 = pc[-1];                              \
                        int nb1 = pc[-MC_PLANE_W];                     \
                        int nb2 = pc[-MC_PLANE_W - 1];                 \
                        int nb3 = pc[-MC_PLANE_W + 1];                 \
                        int nb4 = pc[-2];                              \
                        int nb5 = pc[-2 * MC_PLANE_W];                 \
                        int nb6 = pc[-2 * MC_PLANE_W + 1];             \
                        int mn2 = nb0 < nb1 ? nb0 : nb1;               \
                        int mx2 = nb0 < nb1 ? nb1 : nb0;               \
                        act3[ch] = abs(nb0 - nb4) + abs(nb1 - nb2) +   \
                                   abs(nb1 - nb3) + abs(nb0 - nb2) +   \
                                   abs(nb1 - nb5) + abs(nb3 - nb6);    \
                        pred3[ch] = pc[0];                             \
                        ctxbase3[ch] =                                 \
                            222 + (((act3[ch] > 32) * 3 + ch) * 2);    \
                        ctxstep3[ch] = 1;                              \
                        auxbase3[ch] =                                 \
                            gap_ctx(act3[ch]) |                        \
                            (((nb2 < mx2) * (1 + (nb2 > mn2))) << 2) | \
                            ((nb1 < nb2) << 4) | ((nb2 < nb0) << 5) |  \
                            ((nb0 == nb2) << 6) |                      \
                            ((act3[ch] > 32) << 7);                    \
                    }                                                  \
                    pc0++;                                             \
                } else {                                               \
                    if (ZVX_LIKELY(row_interior && lx >= 2 &&               \
                                   lx + 1 < tw)) {      \
                        if (dom != DOM_RGB)                            \
                            intra_pred3_i16_dec_new(tp,                \
                                                (size_t)tw * 3, jb01,  \
                                                pred3, k3, ctxbase3,   \
                                                ctxstep3, auxbase3);   \
                        else                                           \
                            intra_pred3_u8_dec_new(op, (size_t)jw * 3, \
                                               y + 1 < jh, jb01,       \
                                               pred3, k3, ctxbase3,    \
                                               ctxstep3, auxbase3);    \
                    } else {                                           \
                        int nb[7][3];                                  \
                        if (dom != DOM_RGB)                            \
                            intra_neighbors3_t(trec, lx, ly, tw, th,   \
                                               nb, jedge);             \
                        else                                           \
                            intra_neighbors3(jrgb, jw, x, y, lx, ly,   \
                                             tw, th, nb, jedge);       \
                        intra_pred3(nb, 1, dom == DOM_RGB, jb01,       \
                                    pred3, k3, ctxbase3, ctxstep3,     \
                                    auxbase3);                         \
                        /* grad bit into auxbase bit 8 (v0.35):  \
                         * ctxbase parity is the grad bit for   \
                         * band < 3; band 3 never reads it. */   \
                        auxbase3[0] |= (ctxbase3[0] & 1) << 8;         \
                        auxbase3[1] |= (ctxbase3[1] & 1) << 8;         \
                        auxbase3[2] |= (ctxbase3[2] & 1) << 8;         \
                    }                                                  \
                }                                                      \
                nzcnt = 0;                                             \
                tailcnt = 0;                                           \
                if (LANES == 4) {                                      \
                    DECODE_NEW_CHANNEL(0, xst0, wz0, LANES, SIGNAD);           \
                    DECODE_NEW_CHANNEL(1, xst1, wz1, LANES, SIGNAD);           \
                    DECODE_NEW_CHANNEL(2, xst2, wz2, LANES, SIGNAD);           \
                } else if (LANES == 2) {                               \
                    if (lane_parity) {                                 \
                        DECODE_NEW_CHANNEL(0, xst1, wz0, LANES, SIGNAD);       \
                        DECODE_NEW_CHANNEL(1, xst0, wz1, LANES, SIGNAD);       \
                        DECODE_NEW_CHANNEL(2, xst1, wz2, LANES, SIGNAD);       \
                    } else {                                           \
                        DECODE_NEW_CHANNEL(0, xst0, wz0, LANES, SIGNAD);       \
                        DECODE_NEW_CHANNEL(1, xst1, wz1, LANES, SIGNAD);       \
                        DECODE_NEW_CHANNEL(2, xst0, wz2, LANES, SIGNAD);       \
                    }                                                  \
                    lane_parity ^= 1;                                  \
                } else {                                               \
                    DECODE_NEW_CHANNEL(0, xst0, wz0, LANES, SIGNAD);           \
                    DECODE_NEW_CHANNEL(1, xst0, wz1, LANES, SIGNAD);           \
                    DECODE_NEW_CHANNEL(2, xst0, wz2, LANES, SIGNAD);           \
                }                                                      \
                /* Toggle only for flag4 (the only reader): the \
                 * unconditional toggle cost the generic loops   \
                 * (texture f3m4s4t2 +8%) register pressure.      \
                 * Folds in the specialised loops. */            \
                if (flag_scheme >= 4 || mag_scheme == 7)           \
                    phase ^= 1;                                    \
                pz += 3;                                               \
                pz2 += 3;                                              \
                mrot = (mrot + nzcnt) & (LANES - 1);                   \
                trot = (trot + tailcnt) & (LANES - 1);                 \
                if (LANES == 2 && (nzcnt & 1)) {                       \
                    uint32_t t0 = mst0, u0 = sst0;                     \
                    mst0 = mst1; mst1 = t0;                            \
                    sst0 = sst1; sst1 = u0;                            \
                } else if (LANES == 4 && nzcnt == 1) {                 \
                    uint32_t t0 = mst0, u0 = sst0;                     \
                    mst0 = mst1; mst1 = mst2; mst2 = mst3; mst3 = t0;  \
                    sst0 = sst1; sst1 = sst2; sst2 = sst3; sst3 = u0;  \
                } else if (LANES == 4 && nzcnt == 2) {                 \
                    uint32_t t0 = mst0, t1 = mst1;                     \
                    uint32_t u0 = sst0, u1 = sst1;                     \
                    mst0 = mst2; mst1 = mst3; mst2 = t0; mst3 = t1;    \
                    sst0 = sst2; sst1 = sst3; sst2 = u0; sst3 = u1;    \
                } else if (LANES == 4 && nzcnt == 3) {                 \
                    uint32_t t3 = mst3, u3 = sst3;                     \
                    mst3 = mst2; mst2 = mst1; mst1 = mst0; mst0 = t3;  \
                    sst3 = sst2; sst2 = sst1; sst1 = sst0; sst0 = u3;  \
                }                                                      \
                if (LANES == 2 && (tailcnt & 1)) {                     \
                    uint32_t t0 = tst0;                                \
                    tst0 = tst1; tst1 = t0;                            \
                } else if (LANES == 4 && tailcnt == 1) {               \
                    uint32_t t0 = tst0;                                \
                    tst0 = tst1; tst1 = tst2; tst2 = tst3; tst3 = t0;  \
                } else if (LANES == 4 && tailcnt == 2) {               \
                    uint32_t t0 = tst0, t1 = tst1;                     \
                    tst0 = tst2; tst1 = tst3; tst2 = t0; tst3 = t1;    \
                } else if (LANES == 4 && tailcnt == 3) {               \
                    uint32_t t3 = tst3;                                \
                    tst3 = tst2; tst2 = tst1; tst1 = tst0; tst0 = t3;  \
                }                                                      \
                if (LANES == 4) {                                      \
                    uint32_t rot = xst0;                               \
                    xst0 = xst3;                                       \
                    xst3 = xst2;                                       \
                    xst2 = xst1;                                       \
                    xst1 = rot;                                        \
                }                                                      \
                if (dom != DOM_RGB) {                                  \
                    int rgb3[3];                                       \
                    dom_inverse(dom, px3, rgb3);                       \
                    /* Any channel outside [0,255] sets a bit  \
                     * above bit 7 in the OR (negatives set    \
                     * the sign bits); all in range keeps the  \
                     * OR <= 255. Same accept/reject. */       \
                    if ((uint32_t)(rgb3[0] | rgb3[1] | rgb3[2]) >      \
                        255u)                                          \
                        return -1;                                     \
                    op[0] = (uint8_t)rgb3[0];                          \
                    op[1] = (uint8_t)rgb3[1];                          \
                    op[2] = (uint8_t)rgb3[2];                          \
                } else {                                               \
                    op[0] = (uint8_t)px3[0];                           \
                    op[1] = (uint8_t)px3[1];                           \
                    op[2] = (uint8_t)px3[2];                           \
                }                                                      \
                op += 3;                                               \
                if (tp != NULL)                                        \
                    tp += 3;                                           \
            }                                                          \
            {                                                          \
                /* Rotate feature rows: curfeat is fully       \
                 * rewritten every row. */                      \
                uint8_t *rot = prevprevfeat;                           \
                prevprevfeat = prevfeat;                               \
                prevfeat = curfeat;                                    \
                curfeat = rot;                                         \
            }                                                          \
        }                                                              \
        {                                                              \
            if (LANES == 4) {                                          \
                int rot = (int)(((size_t)tw * th * 3) & 3);            \
                streams[0].st[rot] = xst0;                             \
                streams[0].st[(rot + 1) & 3] = xst1;                   \
                streams[0].st[(rot + 2) & 3] = xst2;                   \
                streams[0].st[(rot + 3) & 3] = xst3;                   \
                streams[1].st[mrot] = mst0;                            \
                streams[1].st[(mrot + 1) & 3] = mst1;                  \
                streams[1].st[(mrot + 2) & 3] = mst2;                  \
                streams[1].st[(mrot + 3) & 3] = mst3;                  \
                streams[2].st[mrot] = sst0;                            \
                streams[2].st[(mrot + 1) & 3] = sst1;                  \
                streams[2].st[(mrot + 2) & 3] = sst2;                  \
                streams[2].st[(mrot + 3) & 3] = sst3;                  \
                streams[3].st[trot] = tst0;                            \
                streams[3].st[(trot + 1) & 3] = tst1;                  \
                streams[3].st[(trot + 2) & 3] = tst2;                  \
                streams[3].st[(trot + 3) & 3] = tst3;                  \
            } else {                                                   \
                streams[0].st[0] = xst0;                               \
                streams[1].st[mrot] = mst0;                            \
                streams[2].st[mrot] = sst0;                            \
                streams[3].st[trot] = tst0;                            \
                if (LANES == 2) {                                      \
                    streams[0].st[1] = xst1;                           \
                    streams[1].st[mrot ^ 1] = mst1;                    \
                    streams[2].st[mrot ^ 1] = sst1;                    \
                    streams[3].st[trot ^ 1] = tst1;                    \
                }                                                      \
            }                                                          \
            streams[0].rptr = frptr;                                   \
            if (SIGNAD & 2)                                            \
                streams[0].st[0] = fad_overrun;                        \
            streams[1].rptr = mrptr;                                   \
            streams[2].rptr = srptr;                                   \
            if (SIGNAD & 1)                                            \
                streams[2].st[0] = sad_overrun;                        \
            streams[3].rptr = trptr;                                   \
        }                                                              \
        return 0;                                                      \
    }

#define DECODE_NEW_LOOP_IMPL(NAME, MODE, DOM, FS, MS, SS, TS, LANES) \
    DECODE_NEW_LOOP_IMPL2(NAME, MODE, DOM, FS, MS, SS, TS, LANES, 0)
#define DECODE_NEW_LOOP(NAME, MODE, DOM) \
    DECODE_NEW_LOOP_IMPL(NAME, MODE, DOM, -1, -1, -1, -1, 4)
DECODE_NEW_LOOP(decode_new_mixed_rgb, 0, 0)
DECODE_NEW_LOOP(decode_new_mixed_ycocg, 0, 1)
DECODE_NEW_LOOP(decode_new_mixed_gdiff, 0, 2)
DECODE_NEW_LOOP(decode_new_mixed_rdiff, 0, 3)
DECODE_NEW_LOOP(decode_new_mixed_ylift, 0, 4)
DECODE_NEW_LOOP(decode_new_intra_rgb, 1, 0)
DECODE_NEW_LOOP(decode_new_intra_ycocg, 1, 1)
DECODE_NEW_LOOP(decode_new_intra_gdiff, 1, 2)
DECODE_NEW_LOOP(decode_new_intra_rdiff, 1, 3)
DECODE_NEW_LOOP(decode_new_intra_ylift, 1, 4)
DECODE_NEW_LOOP(decode_new_inter_rgb, 2, 0)
DECODE_NEW_LOOP(decode_new_inter_ycocg, 2, 1)
DECODE_NEW_LOOP(decode_new_inter_gdiff, 2, 2)
DECODE_NEW_LOOP(decode_new_inter_rdiff, 2, 3)
DECODE_NEW_LOOP(decode_new_inter_ylift, 2, 4)
DECODE_NEW_LOOP(decode_new_sparse_rgb, 3, 0)
DECODE_NEW_LOOP(decode_new_sparse_ycocg, 3, 1)
DECODE_NEW_LOOP(decode_new_sparse_gdiff, 3, 2)
DECODE_NEW_LOOP(decode_new_sparse_rdiff, 3, 3)
DECODE_NEW_LOOP(decode_new_sparse_ylift, 3, 4)

/* Scheme-specialized intra/Ylift loop (v0.33 decode): the
 * flag1/mag1/sign1/tail0 combination the exact-cost scheme
 * choice picks for real camera footage; with the schemes
 * compile-time constants the per-channel scheme branches
 * fold away. Identical arithmetic and corrupt-input exits;
 * dispatch in decode_tile_job checks the combination. */
DECODE_NEW_LOOP_IMPL(decode_new_intra_ylift_f1m1s1t0, 1, 4,
                     1, 1, 1, 0, 4)
DECODE_NEW_LOOP_IMPL(decode_new_sparse_ylift_f1m1s1t0, 3, 4,
                     1, 1, 1, 0, 4)
DECODE_NEW_LOOP_IMPL(decode_new_mixed_ylift_f1m1s1t0, 0, 4,
                     1, 1, 1, 0, 4)
/* Same for the v18 footage combination flag3/mag1/sign3/
 * tail0 (the scheme-3 winners exact costing picks on
 * real camera footage). */
DECODE_NEW_LOOP_IMPL(decode_new_intra_ylift_f3m1s3t0, 1, 4,
                     3, 1, 3, 0, 4)
DECODE_NEW_LOOP_IMPL(decode_new_sparse_ylift_f3m1s3t0, 3, 4,
                     3, 1, 3, 0, 4)
DECODE_NEW_LOOP_IMPL(decode_new_mixed_ylift_f3m1s3t0, 0, 4,
                     3, 1, 3, 0, 4)
/* Same for the v19 footage combination flag4/mag1/sign3/
 * tail0 (checkerboard-phase flag scheme). */
DECODE_NEW_LOOP_IMPL(decode_new_intra_ylift_f4m1s3t0, 1, 4,
                     4, 1, 3, 0, 4)
DECODE_NEW_LOOP_IMPL(decode_new_sparse_ylift_f4m1s3t0, 3, 4,
                     4, 1, 3, 0, 4)
DECODE_NEW_LOOP_IMPL(decode_new_mixed_ylift_f4m1s3t0, 0, 4,
                     4, 1, 3, 0, 4)
/* Same for the v22 footage combination flag4/mag7/sign3/
 * tail0 (mag7 is the exact-cost winner on most real
 * camera footage frames since v0.42; without this the
 * tiles fell back to the generic loop and lost the AVX2
 * prediction core and the early mag/sign contexts). */
DECODE_NEW_LOOP_IMPL(decode_new_intra_ylift_f4m7s3t0, 1, 4,
                     4, 7, 3, 0, 4)
DECODE_NEW_LOOP_IMPL(decode_new_sparse_ylift_f4m7s3t0, 3, 4,
                     4, 7, 3, 0, 4)
DECODE_NEW_LOOP_IMPL(decode_new_mixed_ylift_f4m7s3t0, 0, 4,
                     4, 7, 3, 0, 4)
/* Same for the v23 sign8 footage combinations (sign8
 * replaces sign3 on most real-footage frames; without
 * these the tiles fell back to the generic loop). */
DECODE_NEW_LOOP_IMPL(decode_new_intra_ylift_f4m7s8t0, 1, 4,
                     4, 7, 8, 0, 4)
DECODE_NEW_LOOP_IMPL(decode_new_sparse_ylift_f4m7s8t0, 3, 4,
                     4, 7, 8, 0, 4)
DECODE_NEW_LOOP_IMPL(decode_new_mixed_ylift_f4m7s8t0, 0, 4,
                     4, 7, 8, 0, 4)
DECODE_NEW_LOOP_IMPL(decode_new_intra_ylift_f4m1s8t0, 1, 4,
                     4, 1, 8, 0, 4)
DECODE_NEW_LOOP_IMPL(decode_new_sparse_ylift_f4m1s8t0, 3, 4,
                     4, 1, 8, 0, 4)
DECODE_NEW_LOOP_IMPL(decode_new_mixed_ylift_f4m1s8t0, 0, 4,
                     4, 1, 8, 0, 4)
DECODE_NEW_LOOP_IMPL(decode_new_intra_ylift_f3m1s8t0, 1, 4,
                     3, 1, 8, 0, 4)
DECODE_NEW_LOOP_IMPL(decode_new_sparse_ylift_f3m1s8t0, 3, 4,
                     3, 1, 8, 0, 4)
DECODE_NEW_LOOP_IMPL(decode_new_mixed_ylift_f3m1s8t0, 0, 4,
                     3, 1, 8, 0, 4)
#if ZVX_HAVE_AVX2_RT
/* AVX2-target clones of the v19 footage loops (v0.39
 * decode): same macro body, but the whole tile loop
 * compiles with AVX2 so the SSE2 prediction core gets VEX
 * three-operand forms and the scalar channel code gets
 * the newer instruction set. Bit-identical by
 * construction (same source); dispatch checks
 * zvx_cpu_avx2() per tile. */
/* v0.41 decode: the AVX2 clones also require BMI/BMI2
 * (dispatch checks zvx_cpu_avx2_bmi2) and are marked
 * hot; same source, bit-identical output. */
static inline int zvx_cpu_avx2_bmi2(void)
{
    static _Thread_local int cached = -1;
    if (cached < 0)
        cached = __builtin_cpu_supports("avx2") &&
                 __builtin_cpu_supports("bmi") &&
                 __builtin_cpu_supports("bmi2");
    return cached;
}
#undef ZVX_DECODE_ATTR
#define ZVX_DECODE_ATTR \
    __attribute__((aligned(64), hot, \
                   target("avx2,bmi,bmi2")))
#define intra_pred3_i16_dec_new intra_pred3_i16_dec_new_avx2
#define intra_pred3_u8_dec_new intra_pred3_u8_dec_new_avx2
DECODE_NEW_LOOP_IMPL(decode_new_intra_ylift_f4m1s3t0_avx2,
                     1, 4, 4, 1, 3, 0, 4)
DECODE_NEW_LOOP_IMPL(decode_new_sparse_ylift_f4m1s3t0_avx2,
                     3, 4, 4, 1, 3, 0, 4)
DECODE_NEW_LOOP_IMPL(decode_new_mixed_ylift_f4m1s3t0_avx2,
                     0, 4, 4, 1, 3, 0, 4)
DECODE_NEW_LOOP_IMPL(decode_new_intra_ylift_f4m7s3t0_avx2,
                     1, 4, 4, 7, 3, 0, 4)
DECODE_NEW_LOOP_IMPL(decode_new_sparse_ylift_f4m7s3t0_avx2,
                     3, 4, 4, 7, 3, 0, 4)
DECODE_NEW_LOOP_IMPL(decode_new_mixed_ylift_f4m7s3t0_avx2,
                     0, 4, 4, 7, 3, 0, 4)
DECODE_NEW_LOOP_IMPL(decode_new_intra_ylift_f3m1s3t0_avx2,
                     1, 4, 3, 1, 3, 0, 4)
DECODE_NEW_LOOP_IMPL(decode_new_sparse_ylift_f3m1s3t0_avx2,
                     3, 4, 3, 1, 3, 0, 4)
DECODE_NEW_LOOP_IMPL(decode_new_mixed_ylift_f3m1s3t0_avx2,
                     0, 4, 3, 1, 3, 0, 4)
DECODE_NEW_LOOP_IMPL(decode_new_intra_ylift_f1m1s1t0_avx2,
                     1, 4, 1, 1, 1, 0, 4)
DECODE_NEW_LOOP_IMPL(decode_new_sparse_ylift_f1m1s1t0_avx2,
                     3, 4, 1, 1, 1, 0, 4)
DECODE_NEW_LOOP_IMPL(decode_new_mixed_ylift_f1m1s1t0_avx2,
                     0, 4, 1, 1, 1, 0, 4)
DECODE_NEW_LOOP_IMPL(decode_new_intra_ylift_f4m7s8t0_avx2,
                     1, 4, 4, 7, 8, 0, 4)
DECODE_NEW_LOOP_IMPL(decode_new_sparse_ylift_f4m7s8t0_avx2,
                     3, 4, 4, 7, 8, 0, 4)
DECODE_NEW_LOOP_IMPL(decode_new_mixed_ylift_f4m7s8t0_avx2,
                     0, 4, 4, 7, 8, 0, 4)
DECODE_NEW_LOOP_IMPL(decode_new_intra_ylift_f4m1s8t0_avx2,
                     1, 4, 4, 1, 8, 0, 4)
DECODE_NEW_LOOP_IMPL(decode_new_sparse_ylift_f4m1s8t0_avx2,
                     3, 4, 4, 1, 8, 0, 4)
DECODE_NEW_LOOP_IMPL(decode_new_mixed_ylift_f4m1s8t0_avx2,
                     0, 4, 4, 1, 8, 0, 4)
DECODE_NEW_LOOP_IMPL(decode_new_intra_ylift_f3m1s8t0_avx2,
                     1, 4, 3, 1, 8, 0, 4)
DECODE_NEW_LOOP_IMPL(decode_new_sparse_ylift_f3m1s8t0_avx2,
                     3, 4, 3, 1, 8, 0, 4)
DECODE_NEW_LOOP_IMPL(decode_new_mixed_ylift_f3m1s8t0_avx2,
                     0, 4, 3, 1, 8, 0, 4)
#undef intra_pred3_i16_dec_new
#undef intra_pred3_u8_dec_new
#undef ZVX_DECODE_ATTR
#define ZVX_DECODE_ATTR __attribute__((aligned(64)))
#endif

typedef int (*decode_new_fn)(tile_job *, const uint16_t *,
                             const uint16_t *, const uint32_t *,
                             const uint16_t *, const uint32_t *,
                             const uint8_t *, const uint16_t *,
                             int16_t *, rans_stream4[4]);
/* Scheme-specialised Ylift loops by combo (v0.43
 * decode dispatch tables): combo 0 = f1/m1/s1/t0,
 * 1 = f3/m1/s3/t0, 2 = f4/m1/s3/t0, 3 = f4/m7/s3/t0,
 * 4 = f4/m7/s8/t0, 5 = f4/m1/s8/t0, 6 = f3/m1/s8/t0;
 * columns are tile modes intra / sparse / mixed. */
static const decode_new_fn decode_spec_ylift[7][3] = {
    { decode_new_intra_ylift_f1m1s1t0,
      decode_new_sparse_ylift_f1m1s1t0,
      decode_new_mixed_ylift_f1m1s1t0 },
    { decode_new_intra_ylift_f3m1s3t0,
      decode_new_sparse_ylift_f3m1s3t0,
      decode_new_mixed_ylift_f3m1s3t0 },
    { decode_new_intra_ylift_f4m1s3t0,
      decode_new_sparse_ylift_f4m1s3t0,
      decode_new_mixed_ylift_f4m1s3t0 },
    { decode_new_intra_ylift_f4m7s3t0,
      decode_new_sparse_ylift_f4m7s3t0,
      decode_new_mixed_ylift_f4m7s3t0 },
    { decode_new_intra_ylift_f4m7s8t0,
      decode_new_sparse_ylift_f4m7s8t0,
      decode_new_mixed_ylift_f4m7s8t0 },
    { decode_new_intra_ylift_f4m1s8t0,
      decode_new_sparse_ylift_f4m1s8t0,
      decode_new_mixed_ylift_f4m1s8t0 },
    { decode_new_intra_ylift_f3m1s8t0,
      decode_new_sparse_ylift_f3m1s8t0,
      decode_new_mixed_ylift_f3m1s8t0 },
};
#if ZVX_HAVE_AVX2_RT
static const decode_new_fn decode_spec_ylift_avx2[7][3] = {
    { decode_new_intra_ylift_f1m1s1t0_avx2,
      decode_new_sparse_ylift_f1m1s1t0_avx2,
      decode_new_mixed_ylift_f1m1s1t0_avx2 },
    { decode_new_intra_ylift_f3m1s3t0_avx2,
      decode_new_sparse_ylift_f3m1s3t0_avx2,
      decode_new_mixed_ylift_f3m1s3t0_avx2 },
    { decode_new_intra_ylift_f4m1s3t0_avx2,
      decode_new_sparse_ylift_f4m1s3t0_avx2,
      decode_new_mixed_ylift_f4m1s3t0_avx2 },
    { decode_new_intra_ylift_f4m7s3t0_avx2,
      decode_new_sparse_ylift_f4m7s3t0_avx2,
      decode_new_mixed_ylift_f4m7s3t0_avx2 },
    { decode_new_intra_ylift_f4m7s8t0_avx2,
      decode_new_sparse_ylift_f4m7s8t0_avx2,
      decode_new_mixed_ylift_f4m7s8t0_avx2 },
    { decode_new_intra_ylift_f4m1s8t0_avx2,
      decode_new_sparse_ylift_f4m1s8t0_avx2,
      decode_new_mixed_ylift_f4m1s8t0_avx2 },
    { decode_new_intra_ylift_f3m1s8t0_avx2,
      decode_new_sparse_ylift_f3m1s8t0_avx2,
      decode_new_mixed_ylift_f3m1s8t0_avx2 },
};
#endif

static const decode_new_fn decode_new_table[ZVX_NDOM][4] = {
    { decode_new_mixed_rgb, decode_new_intra_rgb,
      decode_new_inter_rgb, decode_new_sparse_rgb },
    { decode_new_mixed_ycocg, decode_new_intra_ycocg,
      decode_new_inter_ycocg, decode_new_sparse_ycocg },
    { decode_new_mixed_gdiff, decode_new_intra_gdiff,
      decode_new_inter_gdiff, decode_new_sparse_gdiff },
    { decode_new_mixed_rdiff, decode_new_intra_rdiff,
      decode_new_inter_rdiff, decode_new_sparse_rdiff },
    { decode_new_mixed_ylift, decode_new_intra_ylift,
      decode_new_inter_ylift, decode_new_sparse_ylift },
};

#if ZVX_CODEC24
/* codec24 adaptive-sign variants (winning sign scheme,
 * 4 lanes): generic per dom/mode plus the Ylift sign8
 * scheme-specialised combinations footage picks. */
DECODE_NEW_LOOP_IMPL2(decode_new_mixed_rgb_sad, 0, 0, -1, -1, -1, -1, 4, 1)
DECODE_NEW_LOOP_IMPL2(decode_new_intra_rgb_sad, 1, 0, -1, -1, -1, -1, 4, 1)
DECODE_NEW_LOOP_IMPL2(decode_new_inter_rgb_sad, 2, 0, -1, -1, -1, -1, 4, 1)
DECODE_NEW_LOOP_IMPL2(decode_new_sparse_rgb_sad, 3, 0, -1, -1, -1, -1, 4, 1)
DECODE_NEW_LOOP_IMPL2(decode_new_mixed_ycocg_sad, 0, 1, -1, -1, -1, -1, 4, 1)
DECODE_NEW_LOOP_IMPL2(decode_new_intra_ycocg_sad, 1, 1, -1, -1, -1, -1, 4, 1)
DECODE_NEW_LOOP_IMPL2(decode_new_inter_ycocg_sad, 2, 1, -1, -1, -1, -1, 4, 1)
DECODE_NEW_LOOP_IMPL2(decode_new_sparse_ycocg_sad, 3, 1, -1, -1, -1, -1, 4, 1)
DECODE_NEW_LOOP_IMPL2(decode_new_mixed_gdiff_sad, 0, 2, -1, -1, -1, -1, 4, 1)
DECODE_NEW_LOOP_IMPL2(decode_new_intra_gdiff_sad, 1, 2, -1, -1, -1, -1, 4, 1)
DECODE_NEW_LOOP_IMPL2(decode_new_inter_gdiff_sad, 2, 2, -1, -1, -1, -1, 4, 1)
DECODE_NEW_LOOP_IMPL2(decode_new_sparse_gdiff_sad, 3, 2, -1, -1, -1, -1, 4, 1)
DECODE_NEW_LOOP_IMPL2(decode_new_mixed_rdiff_sad, 0, 3, -1, -1, -1, -1, 4, 1)
DECODE_NEW_LOOP_IMPL2(decode_new_intra_rdiff_sad, 1, 3, -1, -1, -1, -1, 4, 1)
DECODE_NEW_LOOP_IMPL2(decode_new_inter_rdiff_sad, 2, 3, -1, -1, -1, -1, 4, 1)
DECODE_NEW_LOOP_IMPL2(decode_new_sparse_rdiff_sad, 3, 3, -1, -1, -1, -1, 4, 1)
DECODE_NEW_LOOP_IMPL2(decode_new_mixed_ylift_sad, 0, 4, -1, -1, -1, -1, 4, 1)
DECODE_NEW_LOOP_IMPL2(decode_new_intra_ylift_sad, 1, 4, -1, -1, -1, -1, 4, 1)
DECODE_NEW_LOOP_IMPL2(decode_new_inter_ylift_sad, 2, 4, -1, -1, -1, -1, 4, 1)
DECODE_NEW_LOOP_IMPL2(decode_new_sparse_ylift_sad, 3, 4, -1, -1, -1, -1, 4, 1)
DECODE_NEW_LOOP_IMPL2(decode_new_intra_ylift_f4m7s8t0_sad, 1, 4, 4, 7, 8, 0, 4, 1)
DECODE_NEW_LOOP_IMPL2(decode_new_sparse_ylift_f4m7s8t0_sad, 3, 4, 4, 7, 8, 0, 4, 1)
DECODE_NEW_LOOP_IMPL2(decode_new_mixed_ylift_f4m7s8t0_sad, 0, 4, 4, 7, 8, 0, 4, 1)
DECODE_NEW_LOOP_IMPL2(decode_new_intra_ylift_f4m1s8t0_sad, 1, 4, 4, 1, 8, 0, 4, 1)
DECODE_NEW_LOOP_IMPL2(decode_new_sparse_ylift_f4m1s8t0_sad, 3, 4, 4, 1, 8, 0, 4, 1)
DECODE_NEW_LOOP_IMPL2(decode_new_mixed_ylift_f4m1s8t0_sad, 0, 4, 4, 1, 8, 0, 4, 1)
DECODE_NEW_LOOP_IMPL2(decode_new_intra_ylift_f3m1s8t0_sad, 1, 4, 3, 1, 8, 0, 4, 1)
DECODE_NEW_LOOP_IMPL2(decode_new_sparse_ylift_f3m1s8t0_sad, 3, 4, 3, 1, 8, 0, 4, 1)
DECODE_NEW_LOOP_IMPL2(decode_new_mixed_ylift_f3m1s8t0_sad, 0, 4, 3, 1, 8, 0, 4, 1)
DECODE_NEW_LOOP_IMPL2(decode_new_intra_ylift_f4m7s3t0_sad, 1, 4, 4, 7, 3, 0, 4, 1)
DECODE_NEW_LOOP_IMPL2(decode_new_intra_ylift_f4m1s3t0_sad, 1, 4, 4, 1, 3, 0, 4, 1)
DECODE_NEW_LOOP_IMPL2(decode_new_intra_ylift_f3m1s3t0_sad, 1, 4, 3, 1, 3, 0, 4, 1)
DECODE_NEW_LOOP_IMPL2(decode_new_sparse_ylift_f4m7s3t0_sad, 3, 4, 4, 7, 3, 0, 4, 1)
DECODE_NEW_LOOP_IMPL2(decode_new_sparse_ylift_f4m1s3t0_sad, 3, 4, 4, 1, 3, 0, 4, 1)
DECODE_NEW_LOOP_IMPL2(decode_new_sparse_ylift_f3m1s3t0_sad, 3, 4, 3, 1, 3, 0, 4, 1)
DECODE_NEW_LOOP_IMPL2(decode_new_mixed_ylift_f4m7s3t0_sad, 0, 4, 4, 7, 3, 0, 4, 1)
DECODE_NEW_LOOP_IMPL2(decode_new_mixed_ylift_f4m1s3t0_sad, 0, 4, 4, 1, 3, 0, 4, 1)
DECODE_NEW_LOOP_IMPL2(decode_new_mixed_ylift_f3m1s3t0_sad, 0, 4, 3, 1, 3, 0, 4, 1)
static const decode_new_fn decode_new_table_sad[ZVX_NDOM][4] = {
    { decode_new_mixed_rgb_sad, decode_new_intra_rgb_sad, decode_new_inter_rgb_sad, decode_new_sparse_rgb_sad },
    { decode_new_mixed_ycocg_sad, decode_new_intra_ycocg_sad, decode_new_inter_ycocg_sad, decode_new_sparse_ycocg_sad },
    { decode_new_mixed_gdiff_sad, decode_new_intra_gdiff_sad, decode_new_inter_gdiff_sad, decode_new_sparse_gdiff_sad },
    { decode_new_mixed_rdiff_sad, decode_new_intra_rdiff_sad, decode_new_inter_rdiff_sad, decode_new_sparse_rdiff_sad },
    { decode_new_mixed_ylift_sad, decode_new_intra_ylift_sad, decode_new_inter_ylift_sad, decode_new_sparse_ylift_sad },
};
/* Ylift spec combos x intra/sparse/mixed:
 * f4m7s8, f4m1s8, f3m1s8, f4m7s3, f4m1s3, f3m1s3. */
static const decode_new_fn decode_spec_ylift_sad[6][3] = {
    { decode_new_intra_ylift_f4m7s8t0_sad, decode_new_sparse_ylift_f4m7s8t0_sad, decode_new_mixed_ylift_f4m7s8t0_sad },
    { decode_new_intra_ylift_f4m1s8t0_sad, decode_new_sparse_ylift_f4m1s8t0_sad, decode_new_mixed_ylift_f4m1s8t0_sad },
    { decode_new_intra_ylift_f3m1s8t0_sad, decode_new_sparse_ylift_f3m1s8t0_sad, decode_new_mixed_ylift_f3m1s8t0_sad },
    { decode_new_intra_ylift_f4m7s3t0_sad, decode_new_sparse_ylift_f4m7s3t0_sad, decode_new_mixed_ylift_f4m7s3t0_sad },
    { decode_new_intra_ylift_f4m1s3t0_sad, decode_new_sparse_ylift_f4m1s3t0_sad, decode_new_mixed_ylift_f4m1s3t0_sad },
    { decode_new_intra_ylift_f3m1s3t0_sad, decode_new_sparse_ylift_f3m1s3t0_sad, decode_new_mixed_ylift_f3m1s3t0_sad },
};
#if ZVX_HAVE_AVX2_RT
#undef ZVX_DECODE_ATTR
#define ZVX_DECODE_ATTR __attribute__((aligned(64), hot, target("avx2,bmi,bmi2")))
#define intra_pred3_i16_dec_new intra_pred3_i16_dec_new_avx2
#define intra_pred3_u8_dec_new intra_pred3_u8_dec_new_avx2
DECODE_NEW_LOOP_IMPL2(decode_new_intra_ylift_f4m7s8t0_sad_avx2, 1, 4, 4, 7, 8, 0, 4, 1)
DECODE_NEW_LOOP_IMPL2(decode_new_sparse_ylift_f4m7s8t0_sad_avx2, 3, 4, 4, 7, 8, 0, 4, 1)
DECODE_NEW_LOOP_IMPL2(decode_new_mixed_ylift_f4m7s8t0_sad_avx2, 0, 4, 4, 7, 8, 0, 4, 1)
DECODE_NEW_LOOP_IMPL2(decode_new_intra_ylift_f4m1s8t0_sad_avx2, 1, 4, 4, 1, 8, 0, 4, 1)
DECODE_NEW_LOOP_IMPL2(decode_new_sparse_ylift_f4m1s8t0_sad_avx2, 3, 4, 4, 1, 8, 0, 4, 1)
DECODE_NEW_LOOP_IMPL2(decode_new_mixed_ylift_f4m1s8t0_sad_avx2, 0, 4, 4, 1, 8, 0, 4, 1)
DECODE_NEW_LOOP_IMPL2(decode_new_intra_ylift_f3m1s8t0_sad_avx2, 1, 4, 3, 1, 8, 0, 4, 1)
DECODE_NEW_LOOP_IMPL2(decode_new_sparse_ylift_f3m1s8t0_sad_avx2, 3, 4, 3, 1, 8, 0, 4, 1)
DECODE_NEW_LOOP_IMPL2(decode_new_mixed_ylift_f3m1s8t0_sad_avx2, 0, 4, 3, 1, 8, 0, 4, 1)
DECODE_NEW_LOOP_IMPL2(decode_new_intra_ylift_f4m7s3t0_sad_avx2, 1, 4, 4, 7, 3, 0, 4, 1)
DECODE_NEW_LOOP_IMPL2(decode_new_sparse_ylift_f4m7s3t0_sad_avx2, 3, 4, 4, 7, 3, 0, 4, 1)
DECODE_NEW_LOOP_IMPL2(decode_new_mixed_ylift_f4m7s3t0_sad_avx2, 0, 4, 4, 7, 3, 0, 4, 1)
DECODE_NEW_LOOP_IMPL2(decode_new_intra_ylift_f4m1s3t0_sad_avx2, 1, 4, 4, 1, 3, 0, 4, 1)
DECODE_NEW_LOOP_IMPL2(decode_new_sparse_ylift_f4m1s3t0_sad_avx2, 3, 4, 4, 1, 3, 0, 4, 1)
DECODE_NEW_LOOP_IMPL2(decode_new_mixed_ylift_f4m1s3t0_sad_avx2, 0, 4, 4, 1, 3, 0, 4, 1)
DECODE_NEW_LOOP_IMPL2(decode_new_intra_ylift_f3m1s3t0_sad_avx2, 1, 4, 3, 1, 3, 0, 4, 1)
DECODE_NEW_LOOP_IMPL2(decode_new_sparse_ylift_f3m1s3t0_sad_avx2, 3, 4, 3, 1, 3, 0, 4, 1)
DECODE_NEW_LOOP_IMPL2(decode_new_mixed_ylift_f3m1s3t0_sad_avx2, 0, 4, 3, 1, 3, 0, 4, 1)
#undef intra_pred3_i16_dec_new
#undef intra_pred3_u8_dec_new
#undef ZVX_DECODE_ATTR
#define ZVX_DECODE_ATTR __attribute__((aligned(64)))
static const decode_new_fn decode_spec_ylift_sad_avx2[6][3] = {
    { decode_new_intra_ylift_f4m7s8t0_sad_avx2, decode_new_sparse_ylift_f4m7s8t0_sad_avx2, decode_new_mixed_ylift_f4m7s8t0_sad_avx2 },
    { decode_new_intra_ylift_f4m1s8t0_sad_avx2, decode_new_sparse_ylift_f4m1s8t0_sad_avx2, decode_new_mixed_ylift_f4m1s8t0_sad_avx2 },
    { decode_new_intra_ylift_f3m1s8t0_sad_avx2, decode_new_sparse_ylift_f3m1s8t0_sad_avx2, decode_new_mixed_ylift_f3m1s8t0_sad_avx2 },
    { decode_new_intra_ylift_f4m7s3t0_sad_avx2, decode_new_sparse_ylift_f4m7s3t0_sad_avx2, decode_new_mixed_ylift_f4m7s3t0_sad_avx2 },
    { decode_new_intra_ylift_f4m1s3t0_sad_avx2, decode_new_sparse_ylift_f4m1s3t0_sad_avx2, decode_new_mixed_ylift_f4m1s3t0_sad_avx2 },
    { decode_new_intra_ylift_f3m1s3t0_sad_avx2, decode_new_sparse_ylift_f3m1s3t0_sad_avx2, decode_new_mixed_ylift_f3m1s3t0_sad_avx2 },
};
#endif
#if ZVX_CODEC25
/* codec25 adaptive-flag variants (AD=2: flag only; AD=3: flag+sign):
 * generic per dom/mode plus the Ylift scheme-specialised
 * combinations, mirroring the codec24 sign variants above. */
DECODE_NEW_LOOP_IMPL2(decode_new_mixed_rgb_fad, 0, 0, -1, -1, -1, -1, 4, 2)
DECODE_NEW_LOOP_IMPL2(decode_new_intra_rgb_fad, 1, 0, -1, -1, -1, -1, 4, 2)
DECODE_NEW_LOOP_IMPL2(decode_new_inter_rgb_fad, 2, 0, -1, -1, -1, -1, 4, 2)
DECODE_NEW_LOOP_IMPL2(decode_new_sparse_rgb_fad, 3, 0, -1, -1, -1, -1, 4, 2)
DECODE_NEW_LOOP_IMPL2(decode_new_mixed_ycocg_fad, 0, 1, -1, -1, -1, -1, 4, 2)
DECODE_NEW_LOOP_IMPL2(decode_new_intra_ycocg_fad, 1, 1, -1, -1, -1, -1, 4, 2)
DECODE_NEW_LOOP_IMPL2(decode_new_inter_ycocg_fad, 2, 1, -1, -1, -1, -1, 4, 2)
DECODE_NEW_LOOP_IMPL2(decode_new_sparse_ycocg_fad, 3, 1, -1, -1, -1, -1, 4, 2)
DECODE_NEW_LOOP_IMPL2(decode_new_mixed_gdiff_fad, 0, 2, -1, -1, -1, -1, 4, 2)
DECODE_NEW_LOOP_IMPL2(decode_new_intra_gdiff_fad, 1, 2, -1, -1, -1, -1, 4, 2)
DECODE_NEW_LOOP_IMPL2(decode_new_inter_gdiff_fad, 2, 2, -1, -1, -1, -1, 4, 2)
DECODE_NEW_LOOP_IMPL2(decode_new_sparse_gdiff_fad, 3, 2, -1, -1, -1, -1, 4, 2)
DECODE_NEW_LOOP_IMPL2(decode_new_mixed_rdiff_fad, 0, 3, -1, -1, -1, -1, 4, 2)
DECODE_NEW_LOOP_IMPL2(decode_new_intra_rdiff_fad, 1, 3, -1, -1, -1, -1, 4, 2)
DECODE_NEW_LOOP_IMPL2(decode_new_inter_rdiff_fad, 2, 3, -1, -1, -1, -1, 4, 2)
DECODE_NEW_LOOP_IMPL2(decode_new_sparse_rdiff_fad, 3, 3, -1, -1, -1, -1, 4, 2)
DECODE_NEW_LOOP_IMPL2(decode_new_mixed_ylift_fad, 0, 4, -1, -1, -1, -1, 4, 2)
DECODE_NEW_LOOP_IMPL2(decode_new_intra_ylift_fad, 1, 4, -1, -1, -1, -1, 4, 2)
DECODE_NEW_LOOP_IMPL2(decode_new_inter_ylift_fad, 2, 4, -1, -1, -1, -1, 4, 2)
DECODE_NEW_LOOP_IMPL2(decode_new_sparse_ylift_fad, 3, 4, -1, -1, -1, -1, 4, 2)
DECODE_NEW_LOOP_IMPL2(decode_new_intra_ylift_f4m7s8t0_fad, 1, 4, 4, 7, 8, 0, 4, 2)
DECODE_NEW_LOOP_IMPL2(decode_new_sparse_ylift_f4m7s8t0_fad, 3, 4, 4, 7, 8, 0, 4, 2)
DECODE_NEW_LOOP_IMPL2(decode_new_mixed_ylift_f4m7s8t0_fad, 0, 4, 4, 7, 8, 0, 4, 2)
DECODE_NEW_LOOP_IMPL2(decode_new_intra_ylift_f4m1s8t0_fad, 1, 4, 4, 1, 8, 0, 4, 2)
DECODE_NEW_LOOP_IMPL2(decode_new_sparse_ylift_f4m1s8t0_fad, 3, 4, 4, 1, 8, 0, 4, 2)
DECODE_NEW_LOOP_IMPL2(decode_new_mixed_ylift_f4m1s8t0_fad, 0, 4, 4, 1, 8, 0, 4, 2)
DECODE_NEW_LOOP_IMPL2(decode_new_intra_ylift_f3m1s8t0_fad, 1, 4, 3, 1, 8, 0, 4, 2)
DECODE_NEW_LOOP_IMPL2(decode_new_sparse_ylift_f3m1s8t0_fad, 3, 4, 3, 1, 8, 0, 4, 2)
DECODE_NEW_LOOP_IMPL2(decode_new_mixed_ylift_f3m1s8t0_fad, 0, 4, 3, 1, 8, 0, 4, 2)
DECODE_NEW_LOOP_IMPL2(decode_new_intra_ylift_f4m7s3t0_fad, 1, 4, 4, 7, 3, 0, 4, 2)
DECODE_NEW_LOOP_IMPL2(decode_new_intra_ylift_f4m1s3t0_fad, 1, 4, 4, 1, 3, 0, 4, 2)
DECODE_NEW_LOOP_IMPL2(decode_new_intra_ylift_f3m1s3t0_fad, 1, 4, 3, 1, 3, 0, 4, 2)
DECODE_NEW_LOOP_IMPL2(decode_new_sparse_ylift_f4m7s3t0_fad, 3, 4, 4, 7, 3, 0, 4, 2)
DECODE_NEW_LOOP_IMPL2(decode_new_sparse_ylift_f4m1s3t0_fad, 3, 4, 4, 1, 3, 0, 4, 2)
DECODE_NEW_LOOP_IMPL2(decode_new_sparse_ylift_f3m1s3t0_fad, 3, 4, 3, 1, 3, 0, 4, 2)
DECODE_NEW_LOOP_IMPL2(decode_new_mixed_ylift_f4m7s3t0_fad, 0, 4, 4, 7, 3, 0, 4, 2)
DECODE_NEW_LOOP_IMPL2(decode_new_mixed_ylift_f4m1s3t0_fad, 0, 4, 4, 1, 3, 0, 4, 2)
DECODE_NEW_LOOP_IMPL2(decode_new_mixed_ylift_f3m1s3t0_fad, 0, 4, 3, 1, 3, 0, 4, 2)
static const decode_new_fn decode_new_table_fad[ZVX_NDOM][4] = {
    { decode_new_mixed_rgb_fad, decode_new_intra_rgb_fad, decode_new_inter_rgb_fad, decode_new_sparse_rgb_fad },
    { decode_new_mixed_ycocg_fad, decode_new_intra_ycocg_fad, decode_new_inter_ycocg_fad, decode_new_sparse_ycocg_fad },
    { decode_new_mixed_gdiff_fad, decode_new_intra_gdiff_fad, decode_new_inter_gdiff_fad, decode_new_sparse_gdiff_fad },
    { decode_new_mixed_rdiff_fad, decode_new_intra_rdiff_fad, decode_new_inter_rdiff_fad, decode_new_sparse_rdiff_fad },
    { decode_new_mixed_ylift_fad, decode_new_intra_ylift_fad, decode_new_inter_ylift_fad, decode_new_sparse_ylift_fad },
};
/* Ylift spec combos x intra/sparse/mixed:
 * f4m7s8, f4m1s8, f3m1s8, f4m7s3, f4m1s3, f3m1s3. */
static const decode_new_fn decode_spec_ylift_fad[6][3] = {
    { decode_new_intra_ylift_f4m7s8t0_fad, decode_new_sparse_ylift_f4m7s8t0_fad, decode_new_mixed_ylift_f4m7s8t0_fad },
    { decode_new_intra_ylift_f4m1s8t0_fad, decode_new_sparse_ylift_f4m1s8t0_fad, decode_new_mixed_ylift_f4m1s8t0_fad },
    { decode_new_intra_ylift_f3m1s8t0_fad, decode_new_sparse_ylift_f3m1s8t0_fad, decode_new_mixed_ylift_f3m1s8t0_fad },
    { decode_new_intra_ylift_f4m7s3t0_fad, decode_new_sparse_ylift_f4m7s3t0_fad, decode_new_mixed_ylift_f4m7s3t0_fad },
    { decode_new_intra_ylift_f4m1s3t0_fad, decode_new_sparse_ylift_f4m1s3t0_fad, decode_new_mixed_ylift_f4m1s3t0_fad },
    { decode_new_intra_ylift_f3m1s3t0_fad, decode_new_sparse_ylift_f3m1s3t0_fad, decode_new_mixed_ylift_f3m1s3t0_fad },
};
#if ZVX_HAVE_AVX2_RT
#undef ZVX_DECODE_ATTR
#define ZVX_DECODE_ATTR __attribute__((aligned(64), hot, target("avx2,bmi,bmi2")))
#define intra_pred3_i16_dec_new intra_pred3_i16_dec_new_avx2
#define intra_pred3_u8_dec_new intra_pred3_u8_dec_new_avx2
DECODE_NEW_LOOP_IMPL2(decode_new_intra_ylift_f4m7s8t0_fad_avx2, 1, 4, 4, 7, 8, 0, 4, 2)
DECODE_NEW_LOOP_IMPL2(decode_new_sparse_ylift_f4m7s8t0_fad_avx2, 3, 4, 4, 7, 8, 0, 4, 2)
DECODE_NEW_LOOP_IMPL2(decode_new_mixed_ylift_f4m7s8t0_fad_avx2, 0, 4, 4, 7, 8, 0, 4, 2)
DECODE_NEW_LOOP_IMPL2(decode_new_intra_ylift_f4m1s8t0_fad_avx2, 1, 4, 4, 1, 8, 0, 4, 2)
DECODE_NEW_LOOP_IMPL2(decode_new_sparse_ylift_f4m1s8t0_fad_avx2, 3, 4, 4, 1, 8, 0, 4, 2)
DECODE_NEW_LOOP_IMPL2(decode_new_mixed_ylift_f4m1s8t0_fad_avx2, 0, 4, 4, 1, 8, 0, 4, 2)
DECODE_NEW_LOOP_IMPL2(decode_new_intra_ylift_f3m1s8t0_fad_avx2, 1, 4, 3, 1, 8, 0, 4, 2)
DECODE_NEW_LOOP_IMPL2(decode_new_sparse_ylift_f3m1s8t0_fad_avx2, 3, 4, 3, 1, 8, 0, 4, 2)
DECODE_NEW_LOOP_IMPL2(decode_new_mixed_ylift_f3m1s8t0_fad_avx2, 0, 4, 3, 1, 8, 0, 4, 2)
DECODE_NEW_LOOP_IMPL2(decode_new_intra_ylift_f4m7s3t0_fad_avx2, 1, 4, 4, 7, 3, 0, 4, 2)
DECODE_NEW_LOOP_IMPL2(decode_new_sparse_ylift_f4m7s3t0_fad_avx2, 3, 4, 4, 7, 3, 0, 4, 2)
DECODE_NEW_LOOP_IMPL2(decode_new_mixed_ylift_f4m7s3t0_fad_avx2, 0, 4, 4, 7, 3, 0, 4, 2)
DECODE_NEW_LOOP_IMPL2(decode_new_intra_ylift_f4m1s3t0_fad_avx2, 1, 4, 4, 1, 3, 0, 4, 2)
DECODE_NEW_LOOP_IMPL2(decode_new_sparse_ylift_f4m1s3t0_fad_avx2, 3, 4, 4, 1, 3, 0, 4, 2)
DECODE_NEW_LOOP_IMPL2(decode_new_mixed_ylift_f4m1s3t0_fad_avx2, 0, 4, 4, 1, 3, 0, 4, 2)
DECODE_NEW_LOOP_IMPL2(decode_new_intra_ylift_f3m1s3t0_fad_avx2, 1, 4, 3, 1, 3, 0, 4, 2)
DECODE_NEW_LOOP_IMPL2(decode_new_sparse_ylift_f3m1s3t0_fad_avx2, 3, 4, 3, 1, 3, 0, 4, 2)
DECODE_NEW_LOOP_IMPL2(decode_new_mixed_ylift_f3m1s3t0_fad_avx2, 0, 4, 3, 1, 3, 0, 4, 2)
#undef intra_pred3_i16_dec_new
#undef intra_pred3_u8_dec_new
#undef ZVX_DECODE_ATTR
#define ZVX_DECODE_ATTR __attribute__((aligned(64)))
static const decode_new_fn decode_spec_ylift_fad_avx2[6][3] = {
    { decode_new_intra_ylift_f4m7s8t0_fad_avx2, decode_new_sparse_ylift_f4m7s8t0_fad_avx2, decode_new_mixed_ylift_f4m7s8t0_fad_avx2 },
    { decode_new_intra_ylift_f4m1s8t0_fad_avx2, decode_new_sparse_ylift_f4m1s8t0_fad_avx2, decode_new_mixed_ylift_f4m1s8t0_fad_avx2 },
    { decode_new_intra_ylift_f3m1s8t0_fad_avx2, decode_new_sparse_ylift_f3m1s8t0_fad_avx2, decode_new_mixed_ylift_f3m1s8t0_fad_avx2 },
    { decode_new_intra_ylift_f4m7s3t0_fad_avx2, decode_new_sparse_ylift_f4m7s3t0_fad_avx2, decode_new_mixed_ylift_f4m7s3t0_fad_avx2 },
    { decode_new_intra_ylift_f4m1s3t0_fad_avx2, decode_new_sparse_ylift_f4m1s3t0_fad_avx2, decode_new_mixed_ylift_f4m1s3t0_fad_avx2 },
    { decode_new_intra_ylift_f3m1s3t0_fad_avx2, decode_new_sparse_ylift_f3m1s3t0_fad_avx2, decode_new_mixed_ylift_f3m1s3t0_fad_avx2 },
};
#endif
DECODE_NEW_LOOP_IMPL2(decode_new_mixed_rgb_ad, 0, 0, -1, -1, -1, -1, 4, 3)
DECODE_NEW_LOOP_IMPL2(decode_new_intra_rgb_ad, 1, 0, -1, -1, -1, -1, 4, 3)
DECODE_NEW_LOOP_IMPL2(decode_new_inter_rgb_ad, 2, 0, -1, -1, -1, -1, 4, 3)
DECODE_NEW_LOOP_IMPL2(decode_new_sparse_rgb_ad, 3, 0, -1, -1, -1, -1, 4, 3)
DECODE_NEW_LOOP_IMPL2(decode_new_mixed_ycocg_ad, 0, 1, -1, -1, -1, -1, 4, 3)
DECODE_NEW_LOOP_IMPL2(decode_new_intra_ycocg_ad, 1, 1, -1, -1, -1, -1, 4, 3)
DECODE_NEW_LOOP_IMPL2(decode_new_inter_ycocg_ad, 2, 1, -1, -1, -1, -1, 4, 3)
DECODE_NEW_LOOP_IMPL2(decode_new_sparse_ycocg_ad, 3, 1, -1, -1, -1, -1, 4, 3)
DECODE_NEW_LOOP_IMPL2(decode_new_mixed_gdiff_ad, 0, 2, -1, -1, -1, -1, 4, 3)
DECODE_NEW_LOOP_IMPL2(decode_new_intra_gdiff_ad, 1, 2, -1, -1, -1, -1, 4, 3)
DECODE_NEW_LOOP_IMPL2(decode_new_inter_gdiff_ad, 2, 2, -1, -1, -1, -1, 4, 3)
DECODE_NEW_LOOP_IMPL2(decode_new_sparse_gdiff_ad, 3, 2, -1, -1, -1, -1, 4, 3)
DECODE_NEW_LOOP_IMPL2(decode_new_mixed_rdiff_ad, 0, 3, -1, -1, -1, -1, 4, 3)
DECODE_NEW_LOOP_IMPL2(decode_new_intra_rdiff_ad, 1, 3, -1, -1, -1, -1, 4, 3)
DECODE_NEW_LOOP_IMPL2(decode_new_inter_rdiff_ad, 2, 3, -1, -1, -1, -1, 4, 3)
DECODE_NEW_LOOP_IMPL2(decode_new_sparse_rdiff_ad, 3, 3, -1, -1, -1, -1, 4, 3)
DECODE_NEW_LOOP_IMPL2(decode_new_mixed_ylift_ad, 0, 4, -1, -1, -1, -1, 4, 3)
DECODE_NEW_LOOP_IMPL2(decode_new_intra_ylift_ad, 1, 4, -1, -1, -1, -1, 4, 3)
DECODE_NEW_LOOP_IMPL2(decode_new_inter_ylift_ad, 2, 4, -1, -1, -1, -1, 4, 3)
DECODE_NEW_LOOP_IMPL2(decode_new_sparse_ylift_ad, 3, 4, -1, -1, -1, -1, 4, 3)
DECODE_NEW_LOOP_IMPL2(decode_new_intra_ylift_f4m7s8t0_ad, 1, 4, 4, 7, 8, 0, 4, 3)
DECODE_NEW_LOOP_IMPL2(decode_new_sparse_ylift_f4m7s8t0_ad, 3, 4, 4, 7, 8, 0, 4, 3)
DECODE_NEW_LOOP_IMPL2(decode_new_mixed_ylift_f4m7s8t0_ad, 0, 4, 4, 7, 8, 0, 4, 3)
DECODE_NEW_LOOP_IMPL2(decode_new_intra_ylift_f4m1s8t0_ad, 1, 4, 4, 1, 8, 0, 4, 3)
DECODE_NEW_LOOP_IMPL2(decode_new_sparse_ylift_f4m1s8t0_ad, 3, 4, 4, 1, 8, 0, 4, 3)
DECODE_NEW_LOOP_IMPL2(decode_new_mixed_ylift_f4m1s8t0_ad, 0, 4, 4, 1, 8, 0, 4, 3)
DECODE_NEW_LOOP_IMPL2(decode_new_intra_ylift_f3m1s8t0_ad, 1, 4, 3, 1, 8, 0, 4, 3)
DECODE_NEW_LOOP_IMPL2(decode_new_sparse_ylift_f3m1s8t0_ad, 3, 4, 3, 1, 8, 0, 4, 3)
DECODE_NEW_LOOP_IMPL2(decode_new_mixed_ylift_f3m1s8t0_ad, 0, 4, 3, 1, 8, 0, 4, 3)
DECODE_NEW_LOOP_IMPL2(decode_new_intra_ylift_f4m7s3t0_ad, 1, 4, 4, 7, 3, 0, 4, 3)
DECODE_NEW_LOOP_IMPL2(decode_new_intra_ylift_f4m1s3t0_ad, 1, 4, 4, 1, 3, 0, 4, 3)
DECODE_NEW_LOOP_IMPL2(decode_new_intra_ylift_f3m1s3t0_ad, 1, 4, 3, 1, 3, 0, 4, 3)
DECODE_NEW_LOOP_IMPL2(decode_new_sparse_ylift_f4m7s3t0_ad, 3, 4, 4, 7, 3, 0, 4, 3)
DECODE_NEW_LOOP_IMPL2(decode_new_sparse_ylift_f4m1s3t0_ad, 3, 4, 4, 1, 3, 0, 4, 3)
DECODE_NEW_LOOP_IMPL2(decode_new_sparse_ylift_f3m1s3t0_ad, 3, 4, 3, 1, 3, 0, 4, 3)
DECODE_NEW_LOOP_IMPL2(decode_new_mixed_ylift_f4m7s3t0_ad, 0, 4, 4, 7, 3, 0, 4, 3)
DECODE_NEW_LOOP_IMPL2(decode_new_mixed_ylift_f4m1s3t0_ad, 0, 4, 4, 1, 3, 0, 4, 3)
DECODE_NEW_LOOP_IMPL2(decode_new_mixed_ylift_f3m1s3t0_ad, 0, 4, 3, 1, 3, 0, 4, 3)
static const decode_new_fn decode_new_table_ad[ZVX_NDOM][4] = {
    { decode_new_mixed_rgb_ad, decode_new_intra_rgb_ad, decode_new_inter_rgb_ad, decode_new_sparse_rgb_ad },
    { decode_new_mixed_ycocg_ad, decode_new_intra_ycocg_ad, decode_new_inter_ycocg_ad, decode_new_sparse_ycocg_ad },
    { decode_new_mixed_gdiff_ad, decode_new_intra_gdiff_ad, decode_new_inter_gdiff_ad, decode_new_sparse_gdiff_ad },
    { decode_new_mixed_rdiff_ad, decode_new_intra_rdiff_ad, decode_new_inter_rdiff_ad, decode_new_sparse_rdiff_ad },
    { decode_new_mixed_ylift_ad, decode_new_intra_ylift_ad, decode_new_inter_ylift_ad, decode_new_sparse_ylift_ad },
};
/* Ylift spec combos x intra/sparse/mixed:
 * f4m7s8, f4m1s8, f3m1s8, f4m7s3, f4m1s3, f3m1s3. */
static const decode_new_fn decode_spec_ylift_ad[6][3] = {
    { decode_new_intra_ylift_f4m7s8t0_ad, decode_new_sparse_ylift_f4m7s8t0_ad, decode_new_mixed_ylift_f4m7s8t0_ad },
    { decode_new_intra_ylift_f4m1s8t0_ad, decode_new_sparse_ylift_f4m1s8t0_ad, decode_new_mixed_ylift_f4m1s8t0_ad },
    { decode_new_intra_ylift_f3m1s8t0_ad, decode_new_sparse_ylift_f3m1s8t0_ad, decode_new_mixed_ylift_f3m1s8t0_ad },
    { decode_new_intra_ylift_f4m7s3t0_ad, decode_new_sparse_ylift_f4m7s3t0_ad, decode_new_mixed_ylift_f4m7s3t0_ad },
    { decode_new_intra_ylift_f4m1s3t0_ad, decode_new_sparse_ylift_f4m1s3t0_ad, decode_new_mixed_ylift_f4m1s3t0_ad },
    { decode_new_intra_ylift_f3m1s3t0_ad, decode_new_sparse_ylift_f3m1s3t0_ad, decode_new_mixed_ylift_f3m1s3t0_ad },
};
#if ZVX_HAVE_AVX2_RT
#undef ZVX_DECODE_ATTR
#define ZVX_DECODE_ATTR __attribute__((aligned(64), hot, target("avx2,bmi,bmi2")))
#define intra_pred3_i16_dec_new intra_pred3_i16_dec_new_avx2
#define intra_pred3_u8_dec_new intra_pred3_u8_dec_new_avx2
DECODE_NEW_LOOP_IMPL2(decode_new_intra_ylift_f4m7s8t0_ad_avx2, 1, 4, 4, 7, 8, 0, 4, 3)
DECODE_NEW_LOOP_IMPL2(decode_new_sparse_ylift_f4m7s8t0_ad_avx2, 3, 4, 4, 7, 8, 0, 4, 3)
DECODE_NEW_LOOP_IMPL2(decode_new_mixed_ylift_f4m7s8t0_ad_avx2, 0, 4, 4, 7, 8, 0, 4, 3)
DECODE_NEW_LOOP_IMPL2(decode_new_intra_ylift_f4m1s8t0_ad_avx2, 1, 4, 4, 1, 8, 0, 4, 3)
DECODE_NEW_LOOP_IMPL2(decode_new_sparse_ylift_f4m1s8t0_ad_avx2, 3, 4, 4, 1, 8, 0, 4, 3)
DECODE_NEW_LOOP_IMPL2(decode_new_mixed_ylift_f4m1s8t0_ad_avx2, 0, 4, 4, 1, 8, 0, 4, 3)
DECODE_NEW_LOOP_IMPL2(decode_new_intra_ylift_f3m1s8t0_ad_avx2, 1, 4, 3, 1, 8, 0, 4, 3)
DECODE_NEW_LOOP_IMPL2(decode_new_sparse_ylift_f3m1s8t0_ad_avx2, 3, 4, 3, 1, 8, 0, 4, 3)
DECODE_NEW_LOOP_IMPL2(decode_new_mixed_ylift_f3m1s8t0_ad_avx2, 0, 4, 3, 1, 8, 0, 4, 3)
DECODE_NEW_LOOP_IMPL2(decode_new_intra_ylift_f4m7s3t0_ad_avx2, 1, 4, 4, 7, 3, 0, 4, 3)
DECODE_NEW_LOOP_IMPL2(decode_new_sparse_ylift_f4m7s3t0_ad_avx2, 3, 4, 4, 7, 3, 0, 4, 3)
DECODE_NEW_LOOP_IMPL2(decode_new_mixed_ylift_f4m7s3t0_ad_avx2, 0, 4, 4, 7, 3, 0, 4, 3)
DECODE_NEW_LOOP_IMPL2(decode_new_intra_ylift_f4m1s3t0_ad_avx2, 1, 4, 4, 1, 3, 0, 4, 3)
DECODE_NEW_LOOP_IMPL2(decode_new_sparse_ylift_f4m1s3t0_ad_avx2, 3, 4, 4, 1, 3, 0, 4, 3)
DECODE_NEW_LOOP_IMPL2(decode_new_mixed_ylift_f4m1s3t0_ad_avx2, 0, 4, 4, 1, 3, 0, 4, 3)
DECODE_NEW_LOOP_IMPL2(decode_new_intra_ylift_f3m1s3t0_ad_avx2, 1, 4, 3, 1, 3, 0, 4, 3)
DECODE_NEW_LOOP_IMPL2(decode_new_sparse_ylift_f3m1s3t0_ad_avx2, 3, 4, 3, 1, 3, 0, 4, 3)
DECODE_NEW_LOOP_IMPL2(decode_new_mixed_ylift_f3m1s3t0_ad_avx2, 0, 4, 3, 1, 3, 0, 4, 3)
#undef intra_pred3_i16_dec_new
#undef intra_pred3_u8_dec_new
#undef ZVX_DECODE_ATTR
#define ZVX_DECODE_ATTR __attribute__((aligned(64)))
static const decode_new_fn decode_spec_ylift_ad_avx2[6][3] = {
    { decode_new_intra_ylift_f4m7s8t0_ad_avx2, decode_new_sparse_ylift_f4m7s8t0_ad_avx2, decode_new_mixed_ylift_f4m7s8t0_ad_avx2 },
    { decode_new_intra_ylift_f4m1s8t0_ad_avx2, decode_new_sparse_ylift_f4m1s8t0_ad_avx2, decode_new_mixed_ylift_f4m1s8t0_ad_avx2 },
    { decode_new_intra_ylift_f3m1s8t0_ad_avx2, decode_new_sparse_ylift_f3m1s8t0_ad_avx2, decode_new_mixed_ylift_f3m1s8t0_ad_avx2 },
    { decode_new_intra_ylift_f4m7s3t0_ad_avx2, decode_new_sparse_ylift_f4m7s3t0_ad_avx2, decode_new_mixed_ylift_f4m7s3t0_ad_avx2 },
    { decode_new_intra_ylift_f4m1s3t0_ad_avx2, decode_new_sparse_ylift_f4m1s3t0_ad_avx2, decode_new_mixed_ylift_f4m1s3t0_ad_avx2 },
    { decode_new_intra_ylift_f3m1s3t0_ad_avx2, decode_new_sparse_ylift_f3m1s3t0_ad_avx2, decode_new_mixed_ylift_f3m1s3t0_ad_avx2 },
};
#endif
#endif /* ZVX_CODEC25 */
#endif /* ZVX_CODEC24 */

/* v23 lane-gated variants (1/2 lanes), all tile modes. */
DECODE_NEW_LOOP_IMPL(decode_new_mixed_rgb_l1, 0, 0, -1, -1, -1, -1, 1)
DECODE_NEW_LOOP_IMPL(decode_new_mixed_ycocg_l1, 0, 1, -1, -1, -1, -1, 1)
DECODE_NEW_LOOP_IMPL(decode_new_mixed_gdiff_l1, 0, 2, -1, -1, -1, -1, 1)
DECODE_NEW_LOOP_IMPL(decode_new_mixed_rdiff_l1, 0, 3, -1, -1, -1, -1, 1)
DECODE_NEW_LOOP_IMPL(decode_new_mixed_ylift_l1, 0, 4, -1, -1, -1, -1, 1)
DECODE_NEW_LOOP_IMPL(decode_new_intra_rgb_l1, 1, 0, -1, -1, -1, -1, 1)
DECODE_NEW_LOOP_IMPL(decode_new_intra_ycocg_l1, 1, 1, -1, -1, -1, -1, 1)
DECODE_NEW_LOOP_IMPL(decode_new_intra_gdiff_l1, 1, 2, -1, -1, -1, -1, 1)
DECODE_NEW_LOOP_IMPL(decode_new_intra_rdiff_l1, 1, 3, -1, -1, -1, -1, 1)
DECODE_NEW_LOOP_IMPL(decode_new_intra_ylift_l1, 1, 4, -1, -1, -1, -1, 1)
DECODE_NEW_LOOP_IMPL(decode_new_inter_rgb_l1, 2, 0, -1, -1, -1, -1, 1)
DECODE_NEW_LOOP_IMPL(decode_new_inter_ycocg_l1, 2, 1, -1, -1, -1, -1, 1)
DECODE_NEW_LOOP_IMPL(decode_new_inter_gdiff_l1, 2, 2, -1, -1, -1, -1, 1)
DECODE_NEW_LOOP_IMPL(decode_new_inter_rdiff_l1, 2, 3, -1, -1, -1, -1, 1)
DECODE_NEW_LOOP_IMPL(decode_new_inter_ylift_l1, 2, 4, -1, -1, -1, -1, 1)
DECODE_NEW_LOOP_IMPL(decode_new_sparse_rgb_l1, 3, 0, -1, -1, -1, -1, 1)
DECODE_NEW_LOOP_IMPL(decode_new_sparse_ycocg_l1, 3, 1, -1, -1, -1, -1, 1)
DECODE_NEW_LOOP_IMPL(decode_new_sparse_gdiff_l1, 3, 2, -1, -1, -1, -1, 1)
DECODE_NEW_LOOP_IMPL(decode_new_sparse_rdiff_l1, 3, 3, -1, -1, -1, -1, 1)
DECODE_NEW_LOOP_IMPL(decode_new_sparse_ylift_l1, 3, 4, -1, -1, -1, -1, 1)
DECODE_NEW_LOOP_IMPL(decode_new_mixed_rgb_l2, 0, 0, -1, -1, -1, -1, 2)
DECODE_NEW_LOOP_IMPL(decode_new_mixed_ycocg_l2, 0, 1, -1, -1, -1, -1, 2)
DECODE_NEW_LOOP_IMPL(decode_new_mixed_gdiff_l2, 0, 2, -1, -1, -1, -1, 2)
DECODE_NEW_LOOP_IMPL(decode_new_mixed_rdiff_l2, 0, 3, -1, -1, -1, -1, 2)
DECODE_NEW_LOOP_IMPL(decode_new_mixed_ylift_l2, 0, 4, -1, -1, -1, -1, 2)
DECODE_NEW_LOOP_IMPL(decode_new_intra_rgb_l2, 1, 0, -1, -1, -1, -1, 2)
DECODE_NEW_LOOP_IMPL(decode_new_intra_ycocg_l2, 1, 1, -1, -1, -1, -1, 2)
DECODE_NEW_LOOP_IMPL(decode_new_intra_gdiff_l2, 1, 2, -1, -1, -1, -1, 2)
DECODE_NEW_LOOP_IMPL(decode_new_intra_rdiff_l2, 1, 3, -1, -1, -1, -1, 2)
DECODE_NEW_LOOP_IMPL(decode_new_intra_ylift_l2, 1, 4, -1, -1, -1, -1, 2)
DECODE_NEW_LOOP_IMPL(decode_new_inter_rgb_l2, 2, 0, -1, -1, -1, -1, 2)
DECODE_NEW_LOOP_IMPL(decode_new_inter_ycocg_l2, 2, 1, -1, -1, -1, -1, 2)
DECODE_NEW_LOOP_IMPL(decode_new_inter_gdiff_l2, 2, 2, -1, -1, -1, -1, 2)
DECODE_NEW_LOOP_IMPL(decode_new_inter_rdiff_l2, 2, 3, -1, -1, -1, -1, 2)
DECODE_NEW_LOOP_IMPL(decode_new_inter_ylift_l2, 2, 4, -1, -1, -1, -1, 2)
DECODE_NEW_LOOP_IMPL(decode_new_sparse_rgb_l2, 3, 0, -1, -1, -1, -1, 2)
DECODE_NEW_LOOP_IMPL(decode_new_sparse_ycocg_l2, 3, 1, -1, -1, -1, -1, 2)
DECODE_NEW_LOOP_IMPL(decode_new_sparse_gdiff_l2, 3, 2, -1, -1, -1, -1, 2)
DECODE_NEW_LOOP_IMPL(decode_new_sparse_rdiff_l2, 3, 3, -1, -1, -1, -1, 2)
DECODE_NEW_LOOP_IMPL(decode_new_sparse_ylift_l2, 3, 4, -1, -1, -1, -1, 2)
static const decode_new_fn
    decode_new_lanes_table[2][ZVX_NDOM][4] = {
    {
        { decode_new_mixed_rgb_l1, decode_new_intra_rgb_l1, decode_new_inter_rgb_l1, decode_new_sparse_rgb_l1 },
        { decode_new_mixed_ycocg_l1, decode_new_intra_ycocg_l1, decode_new_inter_ycocg_l1, decode_new_sparse_ycocg_l1 },
        { decode_new_mixed_gdiff_l1, decode_new_intra_gdiff_l1, decode_new_inter_gdiff_l1, decode_new_sparse_gdiff_l1 },
        { decode_new_mixed_rdiff_l1, decode_new_intra_rdiff_l1, decode_new_inter_rdiff_l1, decode_new_sparse_rdiff_l1 },
        { decode_new_mixed_ylift_l1, decode_new_intra_ylift_l1, decode_new_inter_ylift_l1, decode_new_sparse_ylift_l1 },
    },
    {
        { decode_new_mixed_rgb_l2, decode_new_intra_rgb_l2, decode_new_inter_rgb_l2, decode_new_sparse_rgb_l2 },
        { decode_new_mixed_ycocg_l2, decode_new_intra_ycocg_l2, decode_new_inter_ycocg_l2, decode_new_sparse_ycocg_l2 },
        { decode_new_mixed_gdiff_l2, decode_new_intra_gdiff_l2, decode_new_inter_gdiff_l2, decode_new_sparse_gdiff_l2 },
        { decode_new_mixed_rdiff_l2, decode_new_intra_rdiff_l2, decode_new_inter_rdiff_l2, decode_new_sparse_rdiff_l2 },
        { decode_new_mixed_ylift_l2, decode_new_intra_ylift_l2, decode_new_inter_ylift_l2, decode_new_sparse_ylift_l2 },
    },
};


/* AVX2 clones of the generic new-mode RGB loops
 * (v0.46 decode trial): same macro body, AVX2+BMI2. The
 * prediction wrappers are NOT renamed to the dec_new
 * AVX2 clone -- that clone drops auxbase bits 4/5, which
 * RGB mode-shift contexts read. */
#if ZVX_HAVE_AVX2_RT
#undef ZVX_DECODE_ATTR
#define ZVX_DECODE_ATTR \
    __attribute__((aligned(64), hot, target("avx2,bmi,bmi2")))
DECODE_NEW_LOOP_IMPL(decode_new_mixed_rgb_avx2, 0, 0, -1, -1, -1, -1, 4)
DECODE_NEW_LOOP_IMPL(decode_new_intra_rgb_avx2, 1, 0, -1, -1, -1, -1, 4)
DECODE_NEW_LOOP_IMPL(decode_new_sparse_rgb_avx2, 3, 0, -1, -1, -1, -1, 4)
DECODE_NEW_LOOP_IMPL(decode_new_mixed_rgb_l2_avx2, 0, 0, -1, -1, -1, -1, 2)
DECODE_NEW_LOOP_IMPL(decode_new_intra_rgb_l2_avx2, 1, 0, -1, -1, -1, -1, 2)
DECODE_NEW_LOOP_IMPL(decode_new_sparse_rgb_l2_avx2, 3, 0, -1, -1, -1, -1, 2)
#undef ZVX_DECODE_ATTR
#define ZVX_DECODE_ATTR __attribute__((aligned(64)))
static const decode_new_fn decode_new_rgb_avx2[4] = {
    decode_new_mixed_rgb_avx2, decode_new_intra_rgb_avx2,
    NULL, decode_new_sparse_rgb_avx2,
};
static const decode_new_fn decode_new_rgb_l2_avx2[4] = {
    decode_new_mixed_rgb_l2_avx2, decode_new_intra_rgb_l2_avx2,
    NULL, decode_new_sparse_rgb_l2_avx2,
};
#endif

#undef DECODE_NEW_LOOP
#undef DECODE_NEW_CHANNEL

MODE_SHIFT_UPDATE(mode_shift_update_dec,
                  ZVX_ALWAYS_INLINE)
#if defined(__SSE2__)
INTRA_PRED3_SSE_CORE(intra_pred3_sse_core_dec_rgb,
                     ZVX_ALWAYS_INLINE, 1)
INTRA_PRED3_SSE_CORE(intra_pred3_sse_core_dec_tr,
                     ZVX_ALWAYS_INLINE, 0)
/* New-entropy-mode decode clone of INTRA_PRED3_SSE_CORE
 * (v0.35 decode): pred/k arithmetic is the shared core's
 * verbatim; aux keeps only the bits the new-mode channel
 * loop reads (band, branch, act>32 as band>1, and the
 * grad bit at bit 8), the ctx/step vector math and the
 * old-mode-only aux bits are dropped, ctxbase3/ctxstep3
 * are untouched, and lane extraction is movq + shifts
 * instead of the tmp store/load round trip (five vector
 * stores plus fifteen scalar loads with store-forwarding
 * stalls; lanes 0..2 are the low 48 bits). */
static ZVX_ALWAYS_INLINE void intra_pred3_sse_core_dec_new(
    __m128i a, __m128i b, __m128i c,
                      __m128i ne, __m128i ww,
                      __m128i nn, __m128i nne, int is_rgb, int b01,
                      int pred3[3], int k3[3],
                      int ctxbase3[3],
                      int ctxstep3[3],
                      int auxbase3[3])
{
    __m128i one = _mm_set1_epi16(1);
    __m128i mn = _mm_min_epi16(a, b);
    __m128i mx = _mm_max_epi16(a, b);
    __m128i branch = _mm_mullo_epi16(
        pred_gt1(mx, c), _mm_add_epi16(one, pred_gt1(c, mn)));
    (void)ctxbase3;
    (void)ctxstep3;
    __m128i t = _mm_sub_epi16(_mm_add_epi16(a, b), c);
    __m128i med = _mm_min_epi16(_mm_max_epi16(t, mn), mx);
    __m128i sum1 = _mm_add_epi16(_mm_add_epi16(a, b), one);
    __m128i avg = _mm_srai_epi16(
        _mm_add_epi16(sum1, _mm_and_si128(
                                _mm_srai_epi16(sum1, 15), one)),
        1);
    __m128i is2 = _mm_cmpeq_epi16(branch, _mm_set1_epi16(2));
    /* v22 domain-split gradient branch (see grad_pred);
     * is_rgb is constant at every call site (always_inline). */
    __m128i grad;
    __m128i d_a_ww = _mm_sub_epi16(a, ww);
    if (is_rgb) {
        __m128i gx = _mm_add_epi16(
            _mm_add_epi16(_mm_add_epi16(avg, avg),
                          _mm_add_epi16(avg, t)),
            one);
        grad = PRED_TRUNC_POW2(gx, 2, 3);
        grad = _mm_add_epi16(
            grad, PRED_TRUNC_POW2(_mm_sub_epi16(ne, b), 2, 3));
        grad = _mm_add_epi16(grad, PRED_TRUNC_POW2(d_a_ww, 3, 7));
        grad = _mm_add_epi16(
            grad, PRED_TRUNC_POW2(_mm_sub_epi16(ne, nne), 4, 15));
        grad = _mm_add_epi16(
            grad, PRED_TRUNC_POW2(_mm_sub_epi16(b, c), 4, 15));
        grad = _mm_add_epi16(
            grad, PRED_TRUNC_POW2(_mm_sub_epi16(a, c), 5, 31));
        grad = _mm_min_epi16(
            _mm_max_epi16(grad,
                          _mm_sub_epi16(mn, _mm_set1_epi16(2))),
            _mm_add_epi16(mx, _mm_set1_epi16(2)));
        if (b01)
            med = _mm_add_epi16(med,
                                PRED_TRUNC_POW2(d_a_ww, 4, 15));
    } else {
        __m128i gx = _mm_add_epi16(
            _mm_add_epi16(_mm_mullo_epi16(avg, _mm_set1_epi16(13)),
                          _mm_add_epi16(_mm_add_epi16(t, t), t)),
            _mm_set1_epi16(8));
        grad = PRED_TRUNC_POW2(gx, 4, 15);
        grad = _mm_add_epi16(grad,
                             pred_div5(_mm_sub_epi16(ne, b)));
        grad = _mm_add_epi16(grad, PRED_TRUNC_POW2(d_a_ww, 3, 7));
        grad = _mm_add_epi16(
            grad, PRED_TRUNC_POW2(_mm_sub_epi16(ne, nne), 3, 7));
        grad = _mm_add_epi16(
            grad, PRED_TRUNC_POW2(_mm_sub_epi16(b, c), 4, 15));
        grad = _mm_add_epi16(
            grad, PRED_TRUNC_POW2(_mm_sub_epi16(a, c), 4, 15));
        grad = _mm_min_epi16(_mm_max_epi16(grad, mn), mx);
    }
    __m128i pred = _mm_or_si128(_mm_and_si128(is2, grad),
                                _mm_andnot_si128(is2, med));
    __m128i act = pred_abs16(_mm_sub_epi16(a, ww));
    __m128i band, sign, chv, k, aux, m;
    act = _mm_add_epi16(act, pred_abs16(_mm_sub_epi16(b, c)));
    act = _mm_add_epi16(act, pred_abs16(_mm_sub_epi16(b, ne)));
    act = _mm_add_epi16(act, pred_abs16(_mm_sub_epi16(a, c)));
    act = _mm_add_epi16(act, pred_abs16(_mm_sub_epi16(b, nn)));
    act = _mm_add_epi16(act,
                        pred_abs16(_mm_sub_epi16(ne, nne)));
    band = _mm_add_epi16(
        _mm_add_epi16(pred_gt1(act, _mm_set1_epi16(8)),
                      pred_gt1(act, _mm_set1_epi16(32))),
        pred_gt1(act, _mm_set1_epi16(128)));
    sign = _mm_or_si128(
        pred_gt1(b, ne),
        _mm_slli_epi16(
            _mm_and_si128(_mm_cmpeq_epi16(ne, b), one), 1));
    chv = _mm_set_epi16(0, 0, 0, 0, 0, 2, 1, 0);
    k = _mm_add_epi16(
        _mm_add_epi16(_mm_mullo_epi16(branch, _mm_set1_epi16(9)),
                      _mm_mullo_epi16(sign, _mm_set1_epi16(3))),
        chv);
    aux = band;
    aux = _mm_or_si128(aux, _mm_slli_epi16(branch, 2));
    /* v21: RGB mode-shift splits read bits 4/5. */
    aux = _mm_or_si128(aux, _mm_slli_epi16(pred_gt1(c, b), 4));
    aux = _mm_or_si128(aux, _mm_slli_epi16(pred_gt1(a, c), 5));
    /* act > 32 iff band > 1 (monotone thresholds). */
    aux = _mm_or_si128(aux,
                       _mm_slli_epi16(pred_gt1(band, one), 7));
    m = pred_abs16(_mm_sub_epi16(ne, b));
    m = _mm_max_epi16(m, pred_abs16(_mm_sub_epi16(b, c)));
    m = _mm_max_epi16(m, pred_abs16(_mm_sub_epi16(c, a)));
    /* grad bit (max gradient > 7) at aux bit 8. */
    aux = _mm_or_si128(
        aux, _mm_slli_epi16(pred_gt1(m, _mm_set1_epi16(7)), 8));
    /* Lane extraction: pred sign-extends from int16;
     * k/aux are small non-negative values. */
#if defined(__x86_64__)
    {
        uint64_t vp = (uint64_t)_mm_cvtsi128_si64(pred);
        uint64_t vk = (uint64_t)_mm_cvtsi128_si64(k);
        uint64_t va = (uint64_t)_mm_cvtsi128_si64(aux);
        pred3[0] = (int16_t)vp;
        pred3[1] = (int16_t)(vp >> 16);
        pred3[2] = (int16_t)(vp >> 32);
        k3[0] = (int)(vk & 0xffffu);
        k3[1] = (int)((vk >> 16) & 0xffffu);
        k3[2] = (int)((vk >> 32) & 0xffffu);
        auxbase3[0] = (int)(va & 0xffffu);
        auxbase3[1] = (int)((va >> 16) & 0xffffu);
        auxbase3[2] = (int)((va >> 32) & 0xffffu);
    }
#else
    {
        int16_t tmp[3][8];
        int ch;
        _mm_storeu_si128((__m128i *)tmp[0], pred);
        _mm_storeu_si128((__m128i *)tmp[1], k);
        _mm_storeu_si128((__m128i *)tmp[2], aux);
        for (ch = 0; ch < 3; ch++) {
            pred3[ch] = tmp[0][ch];
            k3[ch] = tmp[1][ch];
            auxbase3[ch] = tmp[2][ch];
        }
    }
#endif
}

#endif

/* New-entropy-mode decode prediction (v0.35): the new-mode
 * channel loop reads only pred3, k3 and auxbase3 (band,
 * branch, act>32, and the grad bit packed at auxbase bit
 * 8); it never materialises ctx234, so the SSE core clone
 * behind these wrappers skips the ctx/step vector math,
 * the aux bits only the old mode reads, and two of the
 * five lane extractions. ctxbase3/ctxstep3 are written
 * only on the scalar fallback (where ctxbase parity
 * supplies the grad bit) and are otherwise untouched --
 * callers must not read them. Same pred/k/aux values as
 * the wrappers above, plus auxbase bit 8. */
static ZVX_ALWAYS_INLINE void intra_pred3_i16_dec_new(
    const int16_t *p, size_t stride, int b01, int pred3[3],
    int k3[3], int ctxbase3[3], int ctxstep3[3],
    int auxbase3[3])
{
#if defined(__SSE2__)
    intra_pred3_sse_core_dec_new(
        _mm_loadu_si128((const __m128i *)(p - 3)),
        _mm_loadu_si128((const __m128i *)(p - stride)),
        _mm_loadu_si128((const __m128i *)(p - stride - 3)),
        _mm_loadu_si128((const __m128i *)(p - stride + 3)),
        _mm_loadu_si128((const __m128i *)(p - 6)),
        _mm_loadu_si128((const __m128i *)(p - 2 * stride)),
        _mm_loadu_si128((const __m128i *)(p - 2 * stride + 3)),
        0, b01, pred3, k3, ctxbase3, ctxstep3, auxbase3);
#else
    intra_pred3_i16_scalar(p, stride, 1, 0, pred3, k3, ctxbase3,
                           ctxstep3, auxbase3);
    auxbase3[0] |= (ctxbase3[0] & 1) << 8;
    auxbase3[1] |= (ctxbase3[1] & 1) << 8;
    auxbase3[2] |= (ctxbase3[2] & 1) << 8;
#endif
}
static ZVX_ALWAYS_INLINE void intra_pred3_u8_dec_new(
    const uint8_t *p, size_t stride, int sse_ok, int b01,
    int pred3[3], int k3[3], int ctxbase3[3], int ctxstep3[3],
    int auxbase3[3])
{
#if defined(__SSE2__)
    if (sse_ok) {
        __m128i zero = _mm_setzero_si128();
#define LD8DN(off) \
    _mm_unpacklo_epi8( \
        _mm_loadu_si128((const __m128i *)(p + (off))), zero)
        intra_pred3_sse_core_dec_new(
            LD8DN(-3), LD8DN(-(ptrdiff_t)stride),
            LD8DN(-(ptrdiff_t)stride - 3),
            LD8DN(-(ptrdiff_t)stride + 3), LD8DN(-6),
            LD8DN(-2 * (ptrdiff_t)stride),
            LD8DN(-2 * (ptrdiff_t)stride + 3),
            1, b01, pred3, k3, ctxbase3, ctxstep3, auxbase3);
#undef LD8DN
        return;
    }
#else
    (void)sse_ok;
#endif
    intra_pred3_u8_scalar(p, stride, 1, b01, pred3, k3, ctxbase3,
                          ctxstep3, auxbase3);
    auxbase3[0] |= (ctxbase3[0] & 1) << 8;
    auxbase3[1] |= (ctxbase3[1] & 1) << 8;
    auxbase3[2] |= (ctxbase3[2] & 1) << 8;
}


/* AVX2/SSSE3 clone of the dec_new prediction core and
 * wrappers (v0.39 decode): identical arithmetic, but
 * _mm_abs_epi16 replaces the max(d, -d) pair in the
 * activity sum. Only the f4 AVX2 tile loops call these. */
#if ZVX_HAVE_AVX2_RT
static inline __attribute__((target("avx2"), always_inline)) void
intra_pred3_sse_core_dec_new_avx2(
    __m128i a, __m128i b, __m128i c,
                      __m128i ne, __m128i ww,
                      __m128i nn, __m128i nne, int is_rgb, int b01,
                      int pred3[3], int k3[3],
                      int ctxbase3[3],
                      int ctxstep3[3],
                      int auxbase3[3])
{
    /* v0.41 decode trims vs the SSE2 dec_new core (same
     * pred/k values; auxbase bits 4/5 dropped -- only the
     * RGB mode-shift splits read them, and this clone's
     * only callers are the Ylift specialised loops, where
     * dom is a non-RGB compile-time constant): the
     * branch==2 mask comes from the two compare masks
     * branch itself is built from, the five gradient
     * differences are reused for the activity sum and the
     * grad-bit max instead of recomputed, the sign/aux
     * bit inserts AND the compare mask directly, and the
     * pred select is one blendv. */
    __m128i one = _mm_set1_epi16(1);
    __m128i mn = _mm_min_epi16(a, b);
    __m128i mx = _mm_max_epi16(a, b);
    __m128i g1 = _mm_cmpgt_epi16(mx, c);
    __m128i g2 = _mm_cmpgt_epi16(c, mn);
    __m128i branch = _mm_mullo_epi16(
        _mm_and_si128(g1, one),
        _mm_add_epi16(one, _mm_and_si128(g2, one)));
    __m128i is2 = _mm_and_si128(g1, g2);
    (void)ctxbase3;
    (void)ctxstep3;
    __m128i t = _mm_sub_epi16(_mm_add_epi16(a, b), c);
    __m128i med = _mm_min_epi16(_mm_max_epi16(t, mn), mx);
    __m128i sum1 = _mm_add_epi16(_mm_add_epi16(a, b), one);
    __m128i avg = _mm_srai_epi16(
        _mm_add_epi16(sum1, _mm_and_si128(
                                _mm_srai_epi16(sum1, 15), one)),
        1);
    __m128i d_ne_b = _mm_sub_epi16(ne, b);
    __m128i d_a_ww = _mm_sub_epi16(a, ww);
    __m128i d_ne_nne = _mm_sub_epi16(ne, nne);
    __m128i d_b_c = _mm_sub_epi16(b, c);
    __m128i d_a_c = _mm_sub_epi16(a, c);
    /* v22 domain-split gradient branch (see grad_pred);
     * is_rgb is constant at every call site. */
    __m128i grad;
    if (is_rgb) {
        __m128i gx = _mm_add_epi16(
            _mm_add_epi16(_mm_add_epi16(avg, avg),
                          _mm_add_epi16(avg, t)),
            one);
        grad = PRED_TRUNC_POW2(gx, 2, 3);
        grad = _mm_add_epi16(grad, PRED_TRUNC_POW2(d_ne_b, 2, 3));
        grad = _mm_add_epi16(grad, PRED_TRUNC_POW2(d_a_ww, 3, 7));
        grad = _mm_add_epi16(grad,
                             PRED_TRUNC_POW2(d_ne_nne, 4, 15));
        grad = _mm_add_epi16(grad, PRED_TRUNC_POW2(d_b_c, 4, 15));
        grad = _mm_add_epi16(grad, PRED_TRUNC_POW2(d_a_c, 5, 31));
        grad = _mm_min_epi16(
            _mm_max_epi16(grad,
                          _mm_sub_epi16(mn, _mm_set1_epi16(2))),
            _mm_add_epi16(mx, _mm_set1_epi16(2)));
        if (b01)
            med = _mm_add_epi16(med,
                                PRED_TRUNC_POW2(d_a_ww, 4, 15));
    } else {
        __m128i gx = _mm_add_epi16(
            _mm_add_epi16(_mm_mullo_epi16(avg, _mm_set1_epi16(13)),
                          _mm_add_epi16(_mm_add_epi16(t, t), t)),
            _mm_set1_epi16(8));
        grad = PRED_TRUNC_POW2(gx, 4, 15);
        grad = _mm_add_epi16(grad, pred_div5(d_ne_b));
        grad = _mm_add_epi16(grad, PRED_TRUNC_POW2(d_a_ww, 3, 7));
        grad = _mm_add_epi16(grad,
                             PRED_TRUNC_POW2(d_ne_nne, 3, 7));
        grad = _mm_add_epi16(grad, PRED_TRUNC_POW2(d_b_c, 4, 15));
        grad = _mm_add_epi16(grad, PRED_TRUNC_POW2(d_a_c, 4, 15));
        grad = _mm_min_epi16(_mm_max_epi16(grad, mn), mx);
    }
    __m128i pred = _mm_blendv_epi8(med, grad, is2);
    __m128i a_ne_b = _mm_abs_epi16(d_ne_b);
    __m128i a_b_c = _mm_abs_epi16(d_b_c);
    __m128i a_a_c = _mm_abs_epi16(d_a_c);
    __m128i act = _mm_add_epi16(
        _mm_add_epi16(_mm_abs_epi16(d_a_ww), a_b_c),
        _mm_add_epi16(a_ne_b, a_a_c));
    act = _mm_add_epi16(
        act, _mm_abs_epi16(_mm_sub_epi16(b, nn)));
    act = _mm_add_epi16(act, _mm_abs_epi16(d_ne_nne));
    __m128i band = _mm_add_epi16(
        _mm_add_epi16(pred_gt1(act, _mm_set1_epi16(8)),
                      pred_gt1(act, _mm_set1_epi16(32))),
        pred_gt1(act, _mm_set1_epi16(128)));
    __m128i sign = _mm_or_si128(
        pred_gt1(b, ne),
        _mm_and_si128(_mm_cmpeq_epi16(ne, b),
                      _mm_set1_epi16(2)));
    __m128i chv = _mm_set_epi16(0, 0, 0, 0, 0, 2, 1, 0);
    __m128i k = _mm_add_epi16(
        _mm_add_epi16(_mm_mullo_epi16(branch, _mm_set1_epi16(9)),
                      _mm_mullo_epi16(sign, _mm_set1_epi16(3))),
        chv);
    __m128i m = _mm_max_epi16(a_ne_b,
                              _mm_max_epi16(a_b_c, a_a_c));
    __m128i aux = band;
    aux = _mm_or_si128(aux, _mm_slli_epi16(branch, 2));
    /* act > 32 iff band > 1 (monotone thresholds). */
    aux = _mm_or_si128(
        aux, _mm_and_si128(_mm_cmpgt_epi16(band, one),
                           _mm_set1_epi16(128)));
    /* grad bit (max gradient > 7) at aux bit 8. */
    aux = _mm_or_si128(
        aux, _mm_and_si128(_mm_cmpgt_epi16(m, _mm_set1_epi16(7)),
                           _mm_set1_epi16(256)));
    /* Lane extraction: pred sign-extends from int16;
     * k/aux are small non-negative values. */
#if defined(__x86_64__)
    {
        uint64_t vp = (uint64_t)_mm_cvtsi128_si64(pred);
        uint64_t vk = (uint64_t)_mm_cvtsi128_si64(k);
        uint64_t va = (uint64_t)_mm_cvtsi128_si64(aux);
        pred3[0] = (int16_t)vp;
        pred3[1] = (int16_t)(vp >> 16);
        pred3[2] = (int16_t)(vp >> 32);
        k3[0] = (int)(vk & 0xffffu);
        k3[1] = (int)((vk >> 16) & 0xffffu);
        k3[2] = (int)((vk >> 32) & 0xffffu);
        auxbase3[0] = (int)(va & 0xffffu);
        auxbase3[1] = (int)((va >> 16) & 0xffffu);
        auxbase3[2] = (int)((va >> 32) & 0xffffu);
    }
#else
    {
        int16_t tmp[3][8];
        int ch;
        _mm_storeu_si128((__m128i *)tmp[0], pred);
        _mm_storeu_si128((__m128i *)tmp[1], k);
        _mm_storeu_si128((__m128i *)tmp[2], aux);
        for (ch = 0; ch < 3; ch++) {
            pred3[ch] = tmp[0][ch];
            k3[ch] = tmp[1][ch];
            auxbase3[ch] = tmp[2][ch];
        }
    }
#endif
}

static inline __attribute__((target("avx2"), always_inline)) void
intra_pred3_i16_dec_new_avx2(
    const int16_t *p, size_t stride, int b01, int pred3[3],
    int k3[3], int ctxbase3[3], int ctxstep3[3],
    int auxbase3[3])
{
#if defined(__SSE2__)
    intra_pred3_sse_core_dec_new_avx2(
        _mm_loadu_si128((const __m128i *)(p - 3)),
        _mm_loadu_si128((const __m128i *)(p - stride)),
        _mm_loadu_si128((const __m128i *)(p - stride - 3)),
        _mm_loadu_si128((const __m128i *)(p - stride + 3)),
        _mm_loadu_si128((const __m128i *)(p - 6)),
        _mm_loadu_si128((const __m128i *)(p - 2 * stride)),
        _mm_loadu_si128((const __m128i *)(p - 2 * stride + 3)),
        0, b01, pred3, k3, ctxbase3, ctxstep3, auxbase3);
#else
    intra_pred3_i16_scalar(p, stride, 1, 0, pred3, k3, ctxbase3,
                           ctxstep3, auxbase3);
    auxbase3[0] |= (ctxbase3[0] & 1) << 8;
    auxbase3[1] |= (ctxbase3[1] & 1) << 8;
    auxbase3[2] |= (ctxbase3[2] & 1) << 8;
#endif
}
static inline __attribute__((target("avx2"), always_inline)) void
intra_pred3_u8_dec_new_avx2(
    const uint8_t *p, size_t stride, int sse_ok, int b01,
    int pred3[3], int k3[3], int ctxbase3[3], int ctxstep3[3],
    int auxbase3[3])
{
#if defined(__SSE2__)
    if (sse_ok) {
        __m128i zero = _mm_setzero_si128();
#define LD8DN(off) \
    _mm_unpacklo_epi8( \
        _mm_loadu_si128((const __m128i *)(p + (off))), zero)
        intra_pred3_sse_core_dec_new_avx2(
            LD8DN(-3), LD8DN(-(ptrdiff_t)stride),
            LD8DN(-(ptrdiff_t)stride - 3),
            LD8DN(-(ptrdiff_t)stride + 3), LD8DN(-6),
            LD8DN(-2 * (ptrdiff_t)stride),
            LD8DN(-2 * (ptrdiff_t)stride + 3),
            1, b01, pred3, k3, ctxbase3, ctxstep3, auxbase3);
#undef LD8DN
        return;
    }
#else
    (void)sse_ok;
#endif
    intra_pred3_u8_scalar(p, stride, 1, b01, pred3, k3, ctxbase3,
                          ctxstep3, auxbase3);
    auxbase3[0] |= (ctxbase3[0] & 1) << 8;
    auxbase3[1] |= (ctxbase3[1] & 1) << 8;
    auxbase3[2] |= (ctxbase3[2] & 1) << 8;
}

#endif
#if defined(__SSE2__)
/* Two-pixel encode prediction (v0.30): lanes 0..2 are
 * pixel x's channels and lanes 3..5 pixel x+1's, because
 * every neighbour triple of x+1 is the next triple after
 * x's corresponding neighbour (W(x+1) is the current
 * pixel, N(x+1) is NE(x), NW(x+1) is N(x), and so on), so
 * the same seven vector loads the single-pixel core makes
 * at x already hold both pixels' neighbours in lanes
 * 0..5. Only the channel-index vector and the output
 * width differ. Encode-only: the decoder cannot use it
 * (W(x+1) is not decoded yet when x is predicted).
 * Callers guarantee the single-pixel interior conditions
 * for x+1 as well (lx + 2 < tw), so every load stays in
 * bounds by the single-pixel argument. */
static inline void intra_pred3_sse_core_pair(__m128i a, __m128i b,
                                        __m128i c, __m128i ne,
                                        __m128i ww, __m128i nn,
                                        __m128i nne, int is_rgb,
                                        int b01, int pred3[6],
                                        int k3[6],
                                        int ctxbase3[6],
                                        int ctxstep3[6],
                                        int auxbase3[6])
{
    __m128i one = _mm_set1_epi16(1);
    __m128i mn = _mm_min_epi16(a, b);
    __m128i mx = _mm_max_epi16(a, b);
    __m128i branch = _mm_mullo_epi16(
        pred_gt1(mx, c), _mm_add_epi16(one, pred_gt1(c, mn)));
    __m128i t = _mm_sub_epi16(_mm_add_epi16(a, b), c);
    __m128i med = _mm_min_epi16(_mm_max_epi16(t, mn), mx);
    __m128i sum1 = _mm_add_epi16(_mm_add_epi16(a, b), one);
    __m128i avg = _mm_srai_epi16(
        _mm_add_epi16(sum1, _mm_and_si128(
                                _mm_srai_epi16(sum1, 15), one)),
        1);
    __m128i is2 = _mm_cmpeq_epi16(branch, _mm_set1_epi16(2));
    /* v22 domain-split gradient branch (see grad_pred);
     * is_rgb is constant at every call site (always_inline). */
    __m128i grad;
    __m128i d_a_ww = _mm_sub_epi16(a, ww);
    if (is_rgb) {
        __m128i gx = _mm_add_epi16(
            _mm_add_epi16(_mm_add_epi16(avg, avg),
                          _mm_add_epi16(avg, t)),
            one);
        grad = PRED_TRUNC_POW2(gx, 2, 3);
        grad = _mm_add_epi16(
            grad, PRED_TRUNC_POW2(_mm_sub_epi16(ne, b), 2, 3));
        grad = _mm_add_epi16(grad, PRED_TRUNC_POW2(d_a_ww, 3, 7));
        grad = _mm_add_epi16(
            grad, PRED_TRUNC_POW2(_mm_sub_epi16(ne, nne), 4, 15));
        grad = _mm_add_epi16(
            grad, PRED_TRUNC_POW2(_mm_sub_epi16(b, c), 4, 15));
        grad = _mm_add_epi16(
            grad, PRED_TRUNC_POW2(_mm_sub_epi16(a, c), 5, 31));
        grad = _mm_min_epi16(
            _mm_max_epi16(grad,
                          _mm_sub_epi16(mn, _mm_set1_epi16(2))),
            _mm_add_epi16(mx, _mm_set1_epi16(2)));
        if (b01)
            med = _mm_add_epi16(med,
                                PRED_TRUNC_POW2(d_a_ww, 4, 15));
    } else {
        __m128i gx = _mm_add_epi16(
            _mm_add_epi16(_mm_mullo_epi16(avg, _mm_set1_epi16(13)),
                          _mm_add_epi16(_mm_add_epi16(t, t), t)),
            _mm_set1_epi16(8));
        grad = PRED_TRUNC_POW2(gx, 4, 15);
        grad = _mm_add_epi16(grad,
                             pred_div5(_mm_sub_epi16(ne, b)));
        grad = _mm_add_epi16(grad, PRED_TRUNC_POW2(d_a_ww, 3, 7));
        grad = _mm_add_epi16(
            grad, PRED_TRUNC_POW2(_mm_sub_epi16(ne, nne), 3, 7));
        grad = _mm_add_epi16(
            grad, PRED_TRUNC_POW2(_mm_sub_epi16(b, c), 4, 15));
        grad = _mm_add_epi16(
            grad, PRED_TRUNC_POW2(_mm_sub_epi16(a, c), 4, 15));
        grad = _mm_min_epi16(_mm_max_epi16(grad, mn), mx);
    }
    __m128i pred = _mm_or_si128(_mm_and_si128(is2, grad),
                                _mm_andnot_si128(is2, med));
    __m128i act = pred_abs16(_mm_sub_epi16(a, ww));
    __m128i band, sign, chv, k, aux, m, ctxlo, ctxhi, lt3, ctx;
    __m128i step;
    int16_t tmp[5][8];
    int ch;
    act = _mm_add_epi16(act, pred_abs16(_mm_sub_epi16(b, c)));
    act = _mm_add_epi16(act, pred_abs16(_mm_sub_epi16(b, ne)));
    act = _mm_add_epi16(act, pred_abs16(_mm_sub_epi16(a, c)));
    act = _mm_add_epi16(act, pred_abs16(_mm_sub_epi16(b, nn)));
    act = _mm_add_epi16(act,
                        pred_abs16(_mm_sub_epi16(ne, nne)));
    band = _mm_add_epi16(
        _mm_add_epi16(pred_gt1(act, _mm_set1_epi16(8)),
                      pred_gt1(act, _mm_set1_epi16(32))),
        pred_gt1(act, _mm_set1_epi16(128)));
    sign = _mm_or_si128(
        pred_gt1(b, ne),
        _mm_slli_epi16(
            _mm_and_si128(_mm_cmpeq_epi16(ne, b), one), 1));
    chv = _mm_set_epi16(0, 0, 2, 1, 0, 2, 1, 0);
    k = _mm_add_epi16(
        _mm_add_epi16(_mm_mullo_epi16(branch, _mm_set1_epi16(9)),
                      _mm_mullo_epi16(sign, _mm_set1_epi16(3))),
        chv);
    aux = band;
    aux = _mm_or_si128(aux, _mm_slli_epi16(branch, 2));
    aux = _mm_or_si128(aux, _mm_slli_epi16(pred_gt1(c, b), 4));
    aux = _mm_or_si128(aux, _mm_slli_epi16(pred_gt1(a, c), 5));
    aux = _mm_or_si128(
        aux, _mm_slli_epi16(
                 _mm_and_si128(_mm_cmpeq_epi16(a, c), one), 6));
    aux = _mm_or_si128(
        aux, _mm_slli_epi16(pred_gt1(act, _mm_set1_epi16(32)),
                            7));
    m = pred_abs16(_mm_sub_epi16(ne, b));
    m = _mm_max_epi16(m, pred_abs16(_mm_sub_epi16(b, c)));
    m = _mm_max_epi16(m, pred_abs16(_mm_sub_epi16(c, a)));
    ctxlo = _mm_add_epi16(
        _mm_add_epi16(_mm_mullo_epi16(band, _mm_set1_epi16(72)),
                      _mm_mullo_epi16(chv, _mm_set1_epi16(24))),
        _mm_add_epi16(_mm_slli_epi16(branch, 2),
                      _mm_add_epi16(
                          _mm_slli_epi16(pred_gt1(c, b), 1),
                          pred_gt1(m, _mm_set1_epi16(7)))));
    ctxhi = _mm_add_epi16(_mm_set1_epi16(216),
                          _mm_slli_epi16(chv, 1));
    lt3 = _mm_cmpgt_epi16(_mm_set1_epi16(3), band);
    ctx = _mm_or_si128(_mm_and_si128(lt3, ctxlo),
                       _mm_andnot_si128(lt3, ctxhi));
    step = _mm_or_si128(_mm_and_si128(lt3, _mm_set1_epi16(12)),
                        _mm_andnot_si128(lt3, one));
    _mm_storeu_si128((__m128i *)tmp[0], pred);
    _mm_storeu_si128((__m128i *)tmp[1], k);
    _mm_storeu_si128((__m128i *)tmp[2], ctx);
    _mm_storeu_si128((__m128i *)tmp[3], step);
    _mm_storeu_si128((__m128i *)tmp[4], aux);
    for (ch = 0; ch < 6; ch++) {
        pred3[ch] = tmp[0][ch];
        k3[ch] = tmp[1][ch];
        ctxbase3[ch] = tmp[2][ch];
        ctxstep3[ch] = tmp[3][ch];
        auxbase3[ch] = tmp[4][ch];
    }
}
static inline void intra_pred3_i16_sse_pair(
    const int16_t *p, size_t stride, int pred3[6], int k3[6],
    int ctxbase3[6], int ctxstep3[6], int auxbase3[6])
{
    intra_pred3_sse_core_pair(
        _mm_loadu_si128((const __m128i *)(p - 3)),
        _mm_loadu_si128((const __m128i *)(p - stride)),
        _mm_loadu_si128((const __m128i *)(p - stride - 3)),
        _mm_loadu_si128((const __m128i *)(p - stride + 3)),
        _mm_loadu_si128((const __m128i *)(p - 6)),
        _mm_loadu_si128((const __m128i *)(p - 2 * stride)),
        _mm_loadu_si128((const __m128i *)(p - 2 * stride + 3)),
        0, 0, pred3, k3, ctxbase3, ctxstep3, auxbase3);
}
static inline void intra_pred3_u8_sse_pair(
    const uint8_t *p, size_t stride, int b01, int pred3[6],
    int k3[6],
    int ctxbase3[6], int ctxstep3[6], int auxbase3[6])
{
    __m128i zero = _mm_setzero_si128();
#define LD8P(off)                                                      \
    _mm_unpacklo_epi8(                                                 \
        _mm_loadu_si128((const __m128i *)(p + (off))), zero)
    intra_pred3_sse_core_pair(
        LD8P(-3), LD8P(-(ptrdiff_t)stride),
        LD8P(-(ptrdiff_t)stride - 3),
        LD8P(-(ptrdiff_t)stride + 3), LD8P(-6),
        LD8P(-2 * (ptrdiff_t)stride),
        LD8P(-2 * (ptrdiff_t)stride + 3),
        1, b01, pred3, k3, ctxbase3, ctxstep3, auxbase3);
#undef LD8P
}
#if ZVX_HAVE_AVX2_RT
static inline __attribute__((target("avx2"), always_inline))
__m256i pred_abs16_avx2(__m256i d)
{
    return _mm256_max_epi16(
        d, _mm256_sub_epi16(_mm256_setzero_si256(), d));
}
static inline __attribute__((target("avx2"), always_inline))
__m256i pred_gt1_avx2(__m256i a, __m256i b)
{
    return _mm256_and_si256(_mm256_cmpgt_epi16(a, b),
                            _mm256_set1_epi16(1));
}

static __attribute__((target("avx2"))) void intra_pred3_avx2_core_penta(__m256i a, __m256i b,
                                        __m256i c, __m256i ne,
                                        __m256i ww, __m256i nn,
                                        __m256i nne,
                                        int pred3[16], int k3[16],
                                        int ctxbase3[16],
                                        int ctxstep3[16],
                                        int auxbase3[16])
{
    __m256i one = _mm256_set1_epi16(1);
    __m256i mn = _mm256_min_epi16(a, b);
    __m256i mx = _mm256_max_epi16(a, b);
    __m256i branch = _mm256_mullo_epi16(
        pred_gt1_avx2(mx, c), _mm256_add_epi16(one, pred_gt1_avx2(c, mn)));
    __m256i t = _mm256_sub_epi16(_mm256_add_epi16(a, b), c);
    __m256i med = _mm256_min_epi16(_mm256_max_epi16(t, mn), mx);
    __m256i sum1 = _mm256_add_epi16(_mm256_add_epi16(a, b), one);
    __m256i avg = _mm256_srai_epi16(
        _mm256_add_epi16(sum1, _mm256_and_si256(
                                _mm256_srai_epi16(sum1, 15), one)),
        1);
    __m256i is2 = _mm256_cmpeq_epi16(branch, _mm256_set1_epi16(2));
    /* v22 transformed gradient branch (see grad_pred):
     * (13*avg + 3*t + 8)/16 + (ne-b)/5 + (a-ww)/8 +
     * (ne-nne)/8 + (b-c)/16 + (a-c)/16, clamped [mn, mx]. */
#define PRED256_TRUNC_POW2(d, k, mask)                             \
    _mm256_srai_epi16(_mm256_add_epi16(                            \
                          (d), _mm256_and_si256(                   \
                                   _mm256_srai_epi16((d), 15),     \
                                   _mm256_set1_epi16(mask))),      \
                      k)
    __m256i gx = _mm256_add_epi16(
        _mm256_add_epi16(_mm256_mullo_epi16(avg,
                                            _mm256_set1_epi16(13)),
                         _mm256_add_epi16(_mm256_add_epi16(t, t),
                                          t)),
        _mm256_set1_epi16(8));
    __m256i grad = PRED256_TRUNC_POW2(gx, 4, 15);
    {
        __m256i d = _mm256_sub_epi16(ne, b);
        __m256i q = _mm256_srai_epi16(
            _mm256_mulhi_epi16(pred_abs16_avx2(d),
                               _mm256_set1_epi16(26215)),
            1);
        __m256i sgn = _mm256_srai_epi16(d, 15);
        grad = _mm256_add_epi16(
            grad, _mm256_sub_epi16(_mm256_xor_si256(q, sgn), sgn));
    }
    grad = _mm256_add_epi16(
        grad, PRED256_TRUNC_POW2(_mm256_sub_epi16(a, ww), 3, 7));
    grad = _mm256_add_epi16(
        grad, PRED256_TRUNC_POW2(_mm256_sub_epi16(ne, nne), 3, 7));
    grad = _mm256_add_epi16(
        grad, PRED256_TRUNC_POW2(_mm256_sub_epi16(b, c), 4, 15));
    grad = _mm256_add_epi16(
        grad, PRED256_TRUNC_POW2(_mm256_sub_epi16(a, c), 4, 15));
    grad = _mm256_min_epi16(_mm256_max_epi16(grad, mn), mx);
#undef PRED256_TRUNC_POW2
    __m256i pred = _mm256_or_si256(_mm256_and_si256(is2, grad),
                                _mm256_andnot_si256(is2, med));
    __m256i act = pred_abs16_avx2(_mm256_sub_epi16(a, ww));
    __m256i band, sign, chv, k, aux, m, ctxlo, ctxhi, lt3, ctx;
    __m256i step;
    int16_t tmp[5][16];
    int ch;
    act = _mm256_add_epi16(act, pred_abs16_avx2(_mm256_sub_epi16(b, c)));
    act = _mm256_add_epi16(act, pred_abs16_avx2(_mm256_sub_epi16(b, ne)));
    act = _mm256_add_epi16(act, pred_abs16_avx2(_mm256_sub_epi16(a, c)));
    act = _mm256_add_epi16(act, pred_abs16_avx2(_mm256_sub_epi16(b, nn)));
    act = _mm256_add_epi16(act,
                        pred_abs16_avx2(_mm256_sub_epi16(ne, nne)));
    band = _mm256_add_epi16(
        _mm256_add_epi16(pred_gt1_avx2(act, _mm256_set1_epi16(8)),
                      pred_gt1_avx2(act, _mm256_set1_epi16(32))),
        pred_gt1_avx2(act, _mm256_set1_epi16(128)));
    sign = _mm256_or_si256(
        pred_gt1_avx2(b, ne),
        _mm256_slli_epi16(
            _mm256_and_si256(_mm256_cmpeq_epi16(ne, b), one), 1));
    chv = _mm256_set_epi16(0, 2, 1, 0, 2, 1, 0, 2,
                               1, 0, 2, 1, 0, 2, 1, 0);
    k = _mm256_add_epi16(
        _mm256_add_epi16(_mm256_mullo_epi16(branch, _mm256_set1_epi16(9)),
                      _mm256_mullo_epi16(sign, _mm256_set1_epi16(3))),
        chv);
    aux = band;
    aux = _mm256_or_si256(aux, _mm256_slli_epi16(branch, 2));
    aux = _mm256_or_si256(aux, _mm256_slli_epi16(pred_gt1_avx2(c, b), 4));
    aux = _mm256_or_si256(aux, _mm256_slli_epi16(pred_gt1_avx2(a, c), 5));
    aux = _mm256_or_si256(
        aux, _mm256_slli_epi16(
                 _mm256_and_si256(_mm256_cmpeq_epi16(a, c), one), 6));
    aux = _mm256_or_si256(
        aux, _mm256_slli_epi16(pred_gt1_avx2(act, _mm256_set1_epi16(32)),
                            7));
    m = pred_abs16_avx2(_mm256_sub_epi16(ne, b));
    m = _mm256_max_epi16(m, pred_abs16_avx2(_mm256_sub_epi16(b, c)));
    m = _mm256_max_epi16(m, pred_abs16_avx2(_mm256_sub_epi16(c, a)));
    ctxlo = _mm256_add_epi16(
        _mm256_add_epi16(_mm256_mullo_epi16(band, _mm256_set1_epi16(72)),
                      _mm256_mullo_epi16(chv, _mm256_set1_epi16(24))),
        _mm256_add_epi16(_mm256_slli_epi16(branch, 2),
                      _mm256_add_epi16(
                          _mm256_slli_epi16(pred_gt1_avx2(c, b), 1),
                          pred_gt1_avx2(m, _mm256_set1_epi16(7)))));
    ctxhi = _mm256_add_epi16(_mm256_set1_epi16(216),
                          _mm256_slli_epi16(chv, 1));
    lt3 = _mm256_cmpgt_epi16(_mm256_set1_epi16(3), band);
    ctx = _mm256_or_si256(_mm256_and_si256(lt3, ctxlo),
                       _mm256_andnot_si256(lt3, ctxhi));
    step = _mm256_or_si256(_mm256_and_si256(lt3, _mm256_set1_epi16(12)),
                        _mm256_andnot_si256(lt3, one));
    /* Widening stores straight into the caller's int
     * arrays (sized 16; lane 15 is junk): the scalar
     * tmp-copy epilogue cost more than the vector core
     * saved (v0.31 measurement). */
    (void)tmp; (void)ch;
#define STORE15(dst, v)                                                \
    do {                                                               \
        _mm256_storeu_si256(                                           \
            (__m256i *)(dst),                                          \
            _mm256_cvtepi16_epi32(                                     \
                _mm256_castsi256_si128(v)));                           \
        _mm256_storeu_si256(                                           \
            (__m256i *)((dst) + 8),                                    \
            _mm256_cvtepi16_epi32(                                     \
                _mm256_extracti128_si256(v, 1)));                      \
    } while (0)
    STORE15(pred3, pred);
    STORE15(k3, k);
    STORE15(ctxbase3, ctx);
    STORE15(ctxstep3, step);
    STORE15(auxbase3, aux);
#undef STORE15
}
static __attribute__((target("avx2"))) void
intra_pred3_i16_avx2_penta(const int16_t *p, size_t stride,
                           int pred3[16], int k3[16],
                           int ctxbase3[16], int ctxstep3[16],
                           int auxbase3[16])
{
    intra_pred3_avx2_core_penta(
        _mm256_loadu_si256((const __m256i *)(p - 3)),
        _mm256_loadu_si256((const __m256i *)(p - stride)),
        _mm256_loadu_si256((const __m256i *)(p - stride - 3)),
        _mm256_loadu_si256((const __m256i *)(p - stride + 3)),
        _mm256_loadu_si256((const __m256i *)(p - 6)),
        _mm256_loadu_si256((const __m256i *)(p - 2 * stride)),
        _mm256_loadu_si256(
            (const __m256i *)(p - 2 * stride + 3)),
        pred3, k3, ctxbase3, ctxstep3, auxbase3);
}
#endif /* ZVX_HAVE_AVX2_RT */
#endif /* __SSE2__ */

/* The decode loop is layout-sensitive (v0.21 measurement:
 * byte-identical code at a different function alignment ran
 * 3-6% slower on footage decode, paired A/B; pinning the
 * entry to a cache line restored parity). No semantic
 * effect. (v0.22 tried optimize("align-loops=32") on top:
 * pan decode gained further but all-intra footage decode
 * did not, so it was not kept.) */
static void ZVX_DECODE_ATTR decode_tile_job(void *arg)
{
    tile_job *job = (tile_job *)arg;
    const uint8_t *data = job->data;
    size_t len = job->len;
    uint32_t tw, th, n, ly;
    uint8_t flags;

    job->result = -1;
    /* v20 tile header: 1 flags byte; tw/th come from the
     * 512 grid (job->tw/th), no longer stored per tile. */
    if (len < 1)
        return;
    tw = job->tw;
    th = job->th;
    flags = data[0];
    n = tw * th * 3;

    if (flags & 0x01) {
        /* Raw pixels (always packed RGB); the transform bits
         * and reserved bits must be zero. */
        if (flags != 0x01 || len != 1 + n)
            return;
        for (ly = 0; ly < th; ly++) {
            memcpy(job->rgb +
                       ((size_t)(job->ty0 + ly) * job->w + job->tx0) * 3,
                   data + 1 + (size_t)ly * tw * 3, (size_t)tw * 3);
        }
        job->result = 0;
        return;
    }
    /* v23 tile header bits 4..5: lane code (0 = 4 lanes,
     * 1 = 2, 2 = 1, 3 reserved); bits 6..7 reserved. */
    if (flags & 0xc0u)
        return;
    if (((flags >> 4) & 0x03u) == 3u)
        return;

    /* Coded: bits 1..3 select the transform (5..7 invalid); the body is
     * interleaved 4-state context-adaptive rANS stream(s)
     * against the frame's pooled tables for that transform
     * (parsed once by the frame decoder): one stream in the
     * old entropy mode, four length-prefixed sub-streams
     * (flag/mag/sign/tail) in the new mode. A transform
     * absent from the mask is corrupt. */
    {
        int dom = (flags >> 1) & 0x07;
        int lanes = ((flags >> 4) & 0x03u) == 0 ? 4
                    : ((flags >> 4) & 0x03u) == 1 ? 2 : 1;
        if (dom >= ZVX_NDOM)
            return;
        const uint16_t *stab = job->stab[dom];
        const uint32_t *fc = job->fc[dom];
        int16_t *trec = NULL;
        int16_t *trec_owned = NULL; /* per-tile malloc fallback */
        /* Four interleaved rANS lane states (symbol i in tile
         * raster order uses lane i & 3) sharing one forward
         * renorm byte pointer. The 16-byte header holds the
         * four final lane states; each must be in [2^23, 2^31)
         * (a lane with no symbols stores exactly 2^23). */
        uint32_t st[4];
        const uint8_t *rptr, *rend;
        rans_stream4 streams[4];
        int li, si;

        if (!job->ent_mode &&
            (stab == NULL || fc == NULL ||
             job->old_coarse[dom] == NULL))
            return;
        if (job->ent_mode &&
            (job->bin_f0[dom] == NULL ||
             job->tail_stab[dom] == NULL ||
             job->tail_fc[dom] == NULL ||
             job->mag_coarse[dom] == NULL ||
             job->mag_fc_c[dom] == NULL ||
             job->tail_coarse[dom] == NULL))
            return;
        if (job->ent_mode) {
            size_t pos2 = 1;
            for (si = 0; si < 4; si++) {
                uint32_t slen;
                if (si < 3) {
                    /* v20: uvarint lengths; the tail stream
                     * is the rest of the tile body. */
                    if (read_uvarint(data, len, &pos2,
                                     &slen) != 0)
                        return;
                } else {
                    if (pos2 > len)
                        return;
                    slen = (uint32_t)(len - pos2);
                }
                if (slen > len - pos2)
                    return;
                if ((si == 2 && job->sign_adaptive) ||
                    (si == 0 && job->flag_adaptive)) {
                    /* codec24/25: arithmetic sign/flag stream,
                     * no rANS lane-state header; 4-lane tiles
                     * only (encoder gate, rejected here). */
                    if (lanes != 4)
                        return;
                    for (li = 0; li < 4; li++)
                        streams[si].st[li] = ZVX_RANS_L;
                    streams[si].rptr = data + pos2;
                    streams[si].rend = data + pos2 + slen;
                    pos2 += slen;
                    continue;
                }
                if (slen < (uint32_t)lanes * 4)
                    return;
                for (li = 0; li < lanes; li++) {
                    streams[si].st[li] =
                        read_u32le(data + pos2 + 4 * li);
                    if (streams[si].st[li] < ZVX_RANS_L ||
                        streams[si].st[li] >= (1u << 31))
                        return;
                }
                for (; li < 4; li++)
                    streams[si].st[li] = ZVX_RANS_L;
                streams[si].rptr = data + pos2 + lanes * 4;
                streams[si].rend = data + pos2 + slen;
                pos2 += slen;
            }
            if (pos2 != len)
                return;
            rptr = rend = NULL;
            st[0] = st[1] = st[2] = st[3] = ZVX_RANS_L;
        } else {
            if (len - 1 < (size_t)lanes * 4)
                return;
            for (li = 0; li < lanes; li++) {
                st[li] = read_u32le(data + 1 + 4 * li);
                if (st[li] < ZVX_RANS_L || st[li] >= (1u << 31))
                    return;
            }
            for (; li < 4; li++)
                st[li] = ZVX_RANS_L;
            rptr = data + 1 + lanes * 4;
            rend = data + len;
        }

        /* One block-mode scan per tile (v0.23; v0.22 scanned
         * twice -- once for need_trec, once for dispatch):
         * it decides both the loop instantiation and whether
         * trec is needed (an intra pixel reads it; all-inter
         * tiles never do, keyframes are all-intra). Same
         * tile_mode and need_trec values as the two scans. */
        {
            int tile_mode = 1, rc;
            if (job->ref != NULL && job->modes != NULL) {
                uint32_t bw2 = (job->w + BLOCK_SIZE - 1) /
                               BLOCK_SIZE;
                uint32_t bx0 = job->tx0 / BLOCK_SIZE;
                uint32_t bx1 = (job->tx0 + tw - 1) / BLOCK_SIZE;
                uint32_t by0 = job->ty0 / BLOCK_SIZE;
                uint32_t by1 = (job->ty0 + th - 1) / BLOCK_SIZE;
                uint32_t bx2, by2;
                int any_inter = 0, any_intra = 0;
                uint32_t n_inter = 0, n_blocks = 0;
                for (by2 = by0; by2 <= by1; by2++)
                    for (bx2 = bx0; bx2 <= bx1; bx2++) {
                        n_blocks++;
                        if (job->modes[(size_t)by2 * bw2 + bx2] != 0) {
                            any_inter = 1;
                            n_inter++;
                        } else {
                            any_intra = 1;
                        }
                    }
                /* Mixed tiles with few inter blocks (real
                 * footage is ~99.9% intra) take the sparse
                 * loop; inter-heavy mixed tiles take the
                 * block-run loop. */
                tile_mode = !any_inter ? 1
                            : !any_intra ? 2
                            : n_inter * 4 < n_blocks ? 3
                                                     : 0;
            }
            if (dom != DOM_RGB && tile_mode != 2) {
                trec = job->trec;
                if (trec == NULL) {
                    /* No arena slot: the frame is over the
                     * arena pixel cap, or the arena trec
                     * allocation failed. Fall back to the
                     * per-tile allocation (at most one
                     * 512x512 tile), freed below. */
                    trec = (int16_t *)malloc(
                        (size_t)n * sizeof(int16_t));
                    if (trec == NULL)
                        return;
                    trec_owned = trec;
                }
            }
#if ZVX_CODEC24
            if (job->sign_adaptive || job->flag_adaptive) {
                int ad = (job->sign_adaptive ? 1 : 0) |
                         (job->flag_adaptive ? 2 : 0);
                (void)ad; /* codec24: sign only */
                if (!job->ent_mode || lanes != 4)
                    return;
                if (dom == DOM_YLIFT &&
                    (job->win_scheme[2] == 3 ||
                     job->win_scheme[2] == 8) &&
                    job->win_scheme[3] == 0 && tile_mode != 2 &&
                    ((job->win_scheme[0] == 4 &&
                      (job->win_scheme[1] == 1 ||
                       job->win_scheme[1] == 7)) ||
                     (job->win_scheme[0] == 3 &&
                      job->win_scheme[1] == 1))) {
                    int combo = (job->win_scheme[2] == 3 ? 3 : 0) +
                                (job->win_scheme[0] == 3 ? 2
                                 : job->win_scheme[1] == 7 ? 0
                                                           : 1);
                    int mi = tile_mode == 1 ? 0
                             : tile_mode == 3 ? 1
                                              : 2;
                    decode_new_fn spec =
#if ZVX_CODEC25
                        ad == 3 ?
#if ZVX_HAVE_AVX2_RT
                        zvx_cpu_avx2_bmi2()
                            ? decode_spec_ylift_ad_avx2[combo][mi]
                            :
#endif
                        decode_spec_ylift_ad[combo][mi]
                        : ad == 2 ?
#if ZVX_HAVE_AVX2_RT
                        zvx_cpu_avx2_bmi2()
                            ? decode_spec_ylift_fad_avx2[combo][mi]
                            :
#endif
                        decode_spec_ylift_fad[combo][mi]
                        :
#endif
#if ZVX_HAVE_AVX2_RT
                        zvx_cpu_avx2_bmi2()
                            ? decode_spec_ylift_sad_avx2[combo][mi]
                            :
#endif
                        decode_spec_ylift_sad[combo][mi];
                    rc = spec(job, job->bin_f0[dom], stab,
                              job->mag_fc_c[dom],
                              job->tail_stab[dom],
                              job->tail_fc[dom],
                              job->mag_coarse[dom],
                              job->tail_coarse[dom], trec, streams);
                } else {
                    rc = (
#if ZVX_CODEC25
                          ad == 3 ? decode_new_table_ad
                          : ad == 2 ? decode_new_table_fad
                          :
#endif
                          decode_new_table_sad)[dom][tile_mode](
                        job, job->bin_f0[dom], stab,
                        job->mag_fc_c[dom], job->tail_stab[dom],
                        job->tail_fc[dom], job->mag_coarse[dom],
                        job->tail_coarse[dom], trec, streams);
                }
            } else
#endif
            if (lanes == 4 && job->ent_mode && dom == DOM_YLIFT &&
                job->win_scheme[3] == 0 && tile_mode != 2 &&
                ((job->win_scheme[0] == 1 &&
                  job->win_scheme[1] == 1 &&
                  job->win_scheme[2] == 1) ||
                 (job->win_scheme[0] == 3 &&
                  job->win_scheme[1] == 1 &&
                  (job->win_scheme[2] == 3 ||
                   job->win_scheme[2] == 8)) ||
                 (job->win_scheme[0] == 4 &&
                  (job->win_scheme[1] == 1 ||
                   job->win_scheme[1] == 7) &&
                  (job->win_scheme[2] == 3 ||
                   job->win_scheme[2] == 8)))) {
                /* Scheme-specialised Ylift loop (see
                 * decode_spec_ylift): AVX2 clone when
                 * AVX2+BMI2 is present, scalar specialised
                 * loop otherwise; same arithmetic and
                 * corrupt-input exits as the generic loop. */
                int combo = job->win_scheme[0] == 1 ? 0
                            : job->win_scheme[2] == 8
                                ? (job->win_scheme[0] == 3 ? 6
                                   : job->win_scheme[1] == 7
                                       ? 4
                                       : 5)
                            : job->win_scheme[0] == 3 ? 1
                            : job->win_scheme[1] == 7 ? 3
                                                      : 2;
                int mi = tile_mode == 1 ? 0
                         : tile_mode == 3 ? 1
                                          : 2;
                decode_new_fn spec =
#if ZVX_HAVE_AVX2_RT
                    zvx_cpu_avx2_bmi2()
                        ? decode_spec_ylift_avx2[combo][mi]
                        :
#endif
                    decode_spec_ylift[combo][mi];
                rc = spec(job, job->bin_f0[dom], stab,
                          job->mag_fc_c[dom],
                          job->tail_stab[dom],
                          job->tail_fc[dom],
                          job->mag_coarse[dom],
                          job->tail_coarse[dom], trec, streams);
            }
            else if (job->ent_mode && lanes < 4)
#if ZVX_HAVE_AVX2_RT
                rc = (lanes == 2 && dom == DOM_RGB &&
                      tile_mode != 2 &&
                      (size_t)tw * th >= 100000 &&
                      zvx_cpu_avx2_bmi2()
                          ? decode_new_rgb_l2_avx2[tile_mode]
                          : decode_new_lanes_table[lanes - 1][dom]
                                                  [tile_mode])(
                    job, job->bin_f0[dom], stab, job->mag_fc_c[dom],
                    job->tail_stab[dom], job->tail_fc[dom],
                    job->mag_coarse[dom], job->tail_coarse[dom],
                    trec, streams);
#else
                rc = decode_new_lanes_table[lanes - 1][dom]
                                           [tile_mode](
                    job, job->bin_f0[dom], stab, job->mag_fc_c[dom],
                    job->tail_stab[dom], job->tail_fc[dom],
                    job->mag_coarse[dom], job->tail_coarse[dom],
                    trec, streams);
#endif
            else if (job->ent_mode)
#if ZVX_HAVE_AVX2_RT
                rc = (dom == DOM_RGB && tile_mode != 2 &&
                      (size_t)tw * th >= 100000 &&
                      zvx_cpu_avx2_bmi2()
                          ? decode_new_rgb_avx2[tile_mode]
                          : decode_new_table[dom][tile_mode])(
                    job, job->bin_f0[dom], stab, job->mag_fc_c[dom],
                    job->tail_stab[dom], job->tail_fc[dom],
                    job->mag_coarse[dom], job->tail_coarse[dom],
                    trec, streams);
#else
                rc = decode_new_table[dom][tile_mode](
                    job, job->bin_f0[dom], stab, job->mag_fc_c[dom],
                    job->tail_stab[dom], job->tail_fc[dom],
                    job->mag_coarse[dom], job->tail_coarse[dom],
                    trec, streams);
#endif
            else if (lanes < 4)
                rc = decode_coded_lanes_table[lanes - 1]
                                             [job->scheme ? 1 : 0]
                                             [dom]
                                             [tile_mode](
                    job, stab, job->old_coarse[dom], fc, trec,
                    st, &rptr, rend);
            else
                rc = decode_coded_table[job->scheme ? 1 : 0][dom]
                                       [tile_mode](
                    job, stab, job->old_coarse[dom], fc, trec,
                    st, &rptr, rend);
            if (rc != 0)
                goto coded_fail;
        }
        /* Finish: every lane back at the initial state (an
         * empty lane never left it) and every renorm byte
         * consumed; anything else is corrupt. */
        if (job->ent_mode) {
            for (si = 0; si < 4; si++) {
                if ((si == 2 && job->sign_adaptive) ||
                    (si == 0 && job->flag_adaptive)) {
                    /* Arithmetic stream: the decoder reads
                     * the 5 flush bytes as needed (unread
                     * flush bytes are normal when the last
                     * symbols are predictable); overrun past
                     * the end is corrupt. st[0] carries the
                     * overrun count from the decode loop. */
                    if (streams[si].st[0] > 5)
                        goto coded_fail;
                    continue;
                }
                if (streams[si].rptr != streams[si].rend)
                    goto coded_fail;
                for (li = 0; li < lanes; li++)
                    if (streams[si].st[li] != ZVX_RANS_L)
                        goto coded_fail;
            }
        } else if (st[0] != ZVX_RANS_L ||
                   (lanes >= 2 && st[1] != ZVX_RANS_L) ||
                   (lanes == 4 &&
                    (st[2] != ZVX_RANS_L ||
                     st[3] != ZVX_RANS_L)) ||
                   rptr != rend)
            goto coded_fail;
        free(trec_owned);
        job->result = 0;
        return;
    coded_fail:
        free(trec_owned);
        return;
    }
}

/* ------------------------------------------------------------------ */
/* Threading.                                                         */
/*                                                                    */
/* The mode decision, tile phase A, tile phase B and tile decode    */
/* are embarrassingly parallel (each job reads shared inputs and   */
/* writes only its own outputs); serial pooling/assembly keeps the  */
/* output byte-identical for any thread count. ZVX_THREADS caps    */
/* the thread count (1..64, default 16; an out-of-range or          */
/* unparsable value is ignored).                                    */
/* ------------------------------------------------------------------ */

static long thread_count(void)
{
    long max_threads = 16;
    const char *env = getenv("ZVX_THREADS");

    if (env != NULL) {
        char *end = NULL;
        long v = strtol(env, &end, 10);
        if (end != env && v >= 1 && v <= 64)
            return v;
    }
#if defined(_SC_NPROCESSORS_ONLN)
    /* Default cap at the online CPU count (v0.45 speed):
     * spawning the full 16 workers on a small machine
     * oversubscribes every phase (the calling thread also
     * works now, see parallel_jobs) and costs more in
     * contention than the extra workers earn. An explicit
     * ZVX_THREADS is honoured as before. Thread count
     * never changes output bytes. */
    {
        long ncpu = sysconf(_SC_NPROCESSORS_ONLN);
        if (ncpu >= 1 && ncpu < max_threads)
            max_threads = ncpu;
    }
#endif
    return max_threads;
}

typedef struct {
    char *jobs;
    size_t job_size;
    size_t count;
    _Atomic size_t next;
    void (*fn)(void *);
} parallel_arg;

/* Dynamic job grab (v0.45 speed): workers pull the next
 * job index from a shared counter instead of taking a
 * fixed stride, so unequal jobs (edge tiles are a
 * fraction of interior tiles; costing chunks abort at
 * different points) no longer leave one worker holding
 * the tail while the rest idle. Every parallel_jobs call
 * site's jobs are independent and their results are
 * merged in job order afterwards, so execution order
 * does not affect output bytes. */
static void parallel_run(parallel_arg *a)
{
    size_t i;
    while ((i = atomic_fetch_add_explicit(
                &a->next, 1, memory_order_relaxed)) <
           a->count)
        a->fn(a->jobs + i * a->job_size);
}

static void *parallel_thread(void *arg)
{
    parallel_run((parallel_arg *)arg);
    return NULL;
}

/* Run fn over njobs job structs of job_size bytes, threaded
 * when useful; a thread that fails to start runs its share
 * serially. */
static void parallel_jobs(void *jobs, size_t job_size, size_t njobs,
                          void (*fn)(void *))
{
    long max_threads = thread_count();
    size_t t, i;

    if (njobs <= 1 || max_threads <= 1) {
        for (i = 0; i < njobs; i++)
            fn((char *)jobs + i * job_size);
        return;
    }
    t = njobs < (size_t)max_threads ? njobs : (size_t)max_threads;
    {
        /* Stack arrays (v0.20): thread_count caps t at 64.
         * The calling thread works too (v0.45 speed): it
         * used to idle in join while t fresh workers ran,
         * wasting one core per phase; now t - 1 workers
         * are spawned and the caller grabs jobs alongside
         * them. A worker that fails to start simply means
         * fewer hands on the shared counter. */
        pthread_t threads[64];
        parallel_arg arg;
        int alive[64] = { 0 };
        arg.jobs = (char *)jobs;
        arg.job_size = job_size;
        arg.count = njobs;
        arg.fn = fn;
        atomic_init(&arg.next, 0);
        for (i = 0; i + 1 < t; i++) {
            if (pthread_create(&threads[i], NULL,
                               parallel_thread, &arg) == 0)
                alive[i] = 1;
        }
        parallel_run(&arg);
        for (i = 0; i + 1 < t; i++)
            if (alive[i])
                pthread_join(threads[i], NULL);
    }
}

static uint32_t cost_bits[4097];
static uint8_t ctxmap234[ZVX_NCTX234];

/* Per-transform exact-costing job: the old-mode 234 and 60
 * scheme costs plus the new mode's four table sets for one
 * transform. Transforms are independent (each has its own
 * pooled counts, derived-60 buffer and frequency rows), so
 * they cost in parallel; the frame sums the per-transform
 * costs in transform order afterwards, giving exactly the
 * serial totals at any thread count. */
typedef struct {
    int dom;
    int scheme60_ok;
    int abort_old; /* single-transform: quant abort */
    int failed;
    int want;               /* v0.27: -1 both, 0 old, 1 new */
    int check;              /* v0.27: sampled other mode */
    const uint32_t *pool;
    const uint32_t *pool_new;
    uint32_t *counts60;
    uint16_t *freq;
    uint16_t *freq60;
    uint16_t *freq_new;     /* NF_* winner frequencies */
    uint8_t *scheme_scratch; /* pack re-derive scratch */
    uint8_t *stream_scratch[4]; /* per-stream derive+freq */
    const uint32_t *scheme_counts[4][9];
    /* v0.43 present-row costing: per scheme, the context
     * rows with any count (bucket-sorted by row total,
     * flag 4-7 ascending for the lo/hi split), built
     * after derivation and reused by every quant pass.
     * Empty rows contribute a constant table cost and
     * are never exact-costed. Single-transform,
     * unforced frames only. */
    int present_ok;
    uint16_t *present[4][9];
    int npresent[4][9];
    int present_hi[8]; /* flag 4-7: first present row >= 4608 */
    uint16_t old_present234[234];
    uint16_t old_present60[60];
    int old_npresent234, old_npresent60;
    int force_scheme[4];    /* ZVX_SCHEME override, -1 auto */
    int win_scheme[4];      /* v17: flag/sign/mag/tail winners
                               in stream order flag/mag/sign/
                               tail (table set order) */
    int win_quant[4];       /* v19: quant index winners */
    uint64_t cost234, cost60;
    uint64_t cost234q[6][4], cost60q[6][4]; /* v22 old
                                               quant x EG */
    uint64_t table234q[6][4], table60q[6][4];
    uint64_t table234, table60, table_new;
    uint64_t cost_new;
    uint64_t scheme_cost[4][9][4];
    uint64_t scheme_table[4][9][4];
    uint64_t scheme_qent[4][9][4];
    int uni;                /* v0.41 union histogram layout */
    uint64_t qent_old_sample; /* check: sampled old qent */
    uint64_t qent_new_sample; /* check: sampled new qent */
} cost_job;

/* v17 new-mode stream descriptors in table-set order
 * (flag, mag, sign, tail). */
static const struct {
    int nc_off, union_nctx, nsyms, kind, eg_order, count_order;
    int nf_off, n_schemes;
    const int *scheme_nctx;
} new_streams[4] = {
    { NC_FLAG2_OFF, 2814, 2, TSET_BINARY, 8, 0,
      NF_FLAG_OFF, 8, flag_scheme_nctx },
    { NC_MAG1_OFF, 378, ZVX_MAG_SYMS, TSET_MAG, 8, 0,
      NF_MAG_OFF, 8, mag_scheme_nctx },
    { NC_SIGN_MEGA_OFF, SIGN_MEGA_NCTX, 2, TSET_BINARY, 9, 0,
      NF_SIGN_OFF, 9, sign_scheme_nctx },
    { NC_TAIL3_OFF, 600, ZVX_TAIL_SYMS,
      TSET_GENERIC, 3, 2, NF_TAIL_OFF, 6, tail_scheme_nctx },
};

/* Derive every scheme's counts for one stream in a single
 * structured pass over the union rows (v0.31 merge
 * clawback): the union layout is a regular nest, so the
 * scheme rows are known from the loop indices and no
 * per-row division (union_scheme_ctx) or repeated union
 * scan is needed. Counts are exactly the summation the
 * per-scheme loop computed, so scheme costs, winners and
 * frequencies are unchanged. Buffers: scheme 0 at scratch,
 * scheme 1 after it, scheme 2 after that, scheme 3 after
 * that, scheme 4 after that (largest total is mag:
 * (252 + 378 + 1764 + 3780) * 9 = 55566 u32; flag is
 * (402 + 2430 + 2814 + 2466) * 2 = 16224 u32; sign is
 * (270 + 2430 + 1620 + 2430 + 2430) * 2 = 18360 u32; all
 * inside the 61320-u32 scratch). Histogrammed in place
 * and costed with no derive or memset: tail scheme 1
 * (the union pool itself), tail 2, flag 4, mag 1 and
 * mag 4. Mag schemes 0/2/3 are summations of the mag-4
 * array and sign schemes 3/4 summations of the combined
 * sign34 array (v0.37, see the NC layout comment). When
 * force >= 0 only that scheme's buffer is filled (the
 * others are not read). out[sc] receives each scheme's
 * counts. */
static void derive_all_schemes(int si, const uint32_t *pool_new,
                               uint32_t *scratch, int force,
                               const uint32_t *out[9], int uni)
{
    int nsyms = new_streams[si].nsyms;
    uint32_t *d[9];
    int want[9], k;
    size_t off = 0;
    for (k = 0; k < 9; k++) {
        /* Clamp: streams with < 6 schemes (tail) would
         * otherwise form pointers past the scratch
         * allocation for the unused slots (never read). */
        d[k] = scratch + (off < DERIVE_SCRATCH_U32 ? off
                                                   : DERIVE_SCRATCH_U32);
        if (k < new_streams[si].n_schemes)
            off += (size_t)new_streams[si].scheme_nctx[k] *
                   (size_t)nsyms;
        want[k] = force < 0 || force == k;
        out[k] = d[k];
    }
    /* Histogrammed in place: flag 2, mag 1, tail 3/4 (and,
     * in the old layout, mag 4/6 and sign 6). */
    if (si == 0 && !uni)
        out[2] = pool_new + NC_FLAG2_OFF;
    if (si == 1) {
        if (!uni)
            out[1] = pool_new + NC_MAG1_OFF;
        out[7] = pool_new +
                 (uni ? NC_MAG7_OFF : NC_MAG7_OLD_OFF);
        if (!uni) {
            out[4] = pool_new + NC_MAG4_OLD_OFF;
            out[6] = pool_new + NC_MAG56_OLD_OFF;
        }
    }
    if (si == 2 && !uni)
        out[6] = pool_new + NC_SIGN6_OLD_OFF;
    if (si == 2 && !uni)
        /* Sign 8 (v23) is histogrammed in place on small
         * frames; uni frames derive it from the mega
         * union (v0.46). */
        out[8] = pool_new + NC_SIGN8_OLD_OFF;
    if (si == 3) {
        out[3] = pool_new +
                 (uni ? NC_TAIL3_OFF : NC_TAIL3_OLD_OFF);
        /* Tail 5 in place (the tail45 union); tail 4
         * derives by summing its nwnz bit below. */
        out[5] = pool_new +
                 (uni ? NC_TAIL4_OFF : NC_TAIL4_OLD_OFF);
    }
    if ((si == 0 && !uni && force == 2) ||
        (si == 1 &&
         (force == 7 ||
          (!uni && (force == 1 || force == 4 ||
                    force == 6)))) ||
        (si == 2 && !uni && (force == 6 || force == 8)) ||
        (si == 3 && (force == 3 || force == 5)))
        return;
    if (si == 0) {
        /* Flag union (v0.39): lo rows are flagrich x phase
         * (the shared lo rows of schemes 4 and 5), hi rows
         * are hi x wmag7 x nmag3 x phase. Schemes 0/1/3
         * sum phase (and wmag7 -> wmag3 for scheme 3 hi);
         * scheme 1 hi rows are flag 2's hi rows; schemes
         * 4/5 copy the lo rows and scatter the hi union
         * through wmag3 / wmag5. */
        const uint32_t *u = pool_new +
                            (uni ? NC_FLAG45EXT_OFF
                                 : NC_FLAG45_OFF);
        int fr, hi, w7, n3, ph;
        if (want[0])
            memset(d[0], 0, 402 * 2 * sizeof(uint32_t));
        if (want[1])
            memset(d[1], 0, 2430 * 2 * sizeof(uint32_t));
        if (uni && want[2])
            memset(d[2], 0, 2814 * 2 * sizeof(uint32_t));
        if (want[3])
            memset(d[3], 0, 2466 * 2 * sizeof(uint32_t));
        if (want[0] || want[1] || want[3] ||
            (uni && want[2])) {
            for (fr = 0; fr < 2304; fr++)
                for (w7 = 0; w7 < (uni ? 7 : 1); w7++)
                for (ph = 0; ph < 2; ph++, u += 2) {
                    uint32_t c0 = u[0], c1 = u[1];
                    if ((c0 | c1) == 0)
                        continue;
                    if (want[0]) {
                        d[0][(fr / 6) * 2] += c0;
                        d[0][(fr / 6) * 2 + 1] += c1;
                    }
                    if (want[1]) {
                        d[1][fr * 2] += c0;
                        d[1][fr * 2 + 1] += c1;
                    }
                    if (uni && want[2]) {
                        size_t r = (size_t)((fr / 6) * 7 + w7) * 2;
                        d[2][r] += c0;
                        d[2][r + 1] += c1;
                    }
                    if (want[3]) {
                        d[3][fr * 2] += c0;
                        d[3][fr * 2 + 1] += c1;
                    }
                }
            u = pool_new + NC_FLAG45_OFF + 4608 * 2;
            for (hi = 0; hi < 18; hi++)
                for (w7 = 0; w7 < 7; w7++)
                    for (n3 = 0; n3 < 3; n3++)
                        for (ph = 0; ph < 2; ph++, u += 2) {
                            uint32_t c0 = u[0], c1 = u[1];
                            if ((c0 | c1) == 0)
                                continue;
                            if (want[0]) {
                                d[0][(384 + hi) * 2] += c0;
                                d[0][(384 + hi) * 2 + 1] +=
                                    c1;
                            }
                            if (want[3]) {
                                size_t r =
                                    (size_t)(2304 + hi * 9 +
                                             wmag3_from7(w7) *
                                                 3 +
                                             n3) *
                                    2;
                                d[3][r] += c0;
                                d[3][r + 1] += c1;
                            }
                            if (uni && want[1]) {
                                size_t r =
                                    (size_t)(2304 + hi * 7 +
                                             w7) *
                                    2;
                                d[1][r] += c0;
                                d[1][r + 1] += c1;
                            }
                            if (uni && want[2]) {
                                size_t r =
                                    (size_t)(2688 + hi * 7 +
                                             w7) *
                                    2;
                                d[2][r] += c0;
                                d[2][r + 1] += c1;
                            }
                        }
            if (want[1] && !uni)
                memcpy(d[1] + 2304 * 2,
                       pool_new + NC_FLAG2_OFF + 2688 * 2,
                       126 * 2 * sizeof(uint32_t));
        }
        if (want[4] || want[5] || want[6] || want[7]) {
            const uint32_t *hu = pool_new + NC_FLAG45_OFF +
                                 4608 * 2;
            if (uni) {
                /* Lo rows sum the wmag7 split (v0.46). */
                const uint32_t *lu = pool_new +
                                     NC_FLAG45EXT_OFF;
                for (k = 4; k < 8; k++)
                    if (want[k])
                        memset(d[k], 0,
                               4608 * 2 * sizeof(uint32_t));
                for (fr = 0; fr < 2304; fr++)
                    for (w7 = 0; w7 < 7; w7++)
                        for (ph = 0; ph < 2; ph++, lu += 2) {
                            uint32_t c0 = lu[0], c1 = lu[1];
                            size_t r;
                            if ((c0 | c1) == 0)
                                continue;
                            r = (size_t)(fr * 2 + ph) * 2;
                            for (k = 4; k < 8; k++)
                                if (want[k]) {
                                    d[k][r] += c0;
                                    d[k][r + 1] += c1;
                                }
                        }
            }
            if (want[4]) {
                if (!uni)
                    memcpy(d[4], pool_new + NC_FLAG45_OFF,
                           4608 * 2 * sizeof(uint32_t));
                memset(d[4] + 4608 * 2, 0,
                       (4932 - 4608) * 2 * sizeof(uint32_t));
            }
            if (want[5]) {
                if (!uni)
                    memcpy(d[5], pool_new + NC_FLAG45_OFF,
                           4608 * 2 * sizeof(uint32_t));
                memset(d[5] + 4608 * 2, 0,
                       (5148 - 4608) * 2 * sizeof(uint32_t));
            }
            if (want[6]) {
                /* Hi rows sum the nemag5 bit of the flag-7
                 * hi rows (v0.43: flag 6 hi is no longer
                 * histogrammed). Row u of flag 7 hi is
                 * ((hi15*2+wwnz)*2+nemagbit)*2+phase; its
                 * flag-6 row is (hi15*2+wwnz)*2+phase =
                 * (u >> 1) with the phase bit kept:
                 * ((u >> 2) << 1) | (u & 1). */
                const uint32_t *u7 =
                    pool_new +
                    (uni ? NC_FLAG7HI_OFF
                         : NC_FLAG7HI_OLD_OFF);
                int u;
                if (!uni)
                    memcpy(d[6], pool_new + NC_FLAG45_OFF,
                           4608 * 2 * sizeof(uint32_t));
                if (!uni) {
                    memcpy(d[6] + 4608 * 2,
                           pool_new + NC_FLAG6HI_OLD_OFF,
                           1080 * 2 * sizeof(uint32_t));
                } else {
                memset(d[6] + 4608 * 2, 0,
                       1080 * 2 * sizeof(uint32_t));
                for (u = 0; u < 2160; u++) {
                    uint32_t c0 = u7[u * 2], c1 = u7[u * 2 + 1];
                    size_t r;
                    if ((c0 | c1) == 0)
                        continue;
                    r = (size_t)(4608 + ((u >> 2) << 1) +
                                 (u & 1)) *
                        2;
                    d[6][r] += c0;
                    d[6][r + 1] += c1;
                }
                }
            }
            if (want[7]) {
                if (!uni)
                    memcpy(d[7], pool_new + NC_FLAG45_OFF,
                           4608 * 2 * sizeof(uint32_t));
                memcpy(d[7] + 4608 * 2,
                       pool_new +
                           (uni ? NC_FLAG7HI_OFF
                                : NC_FLAG7HI_OLD_OFF),
                       2160 * 2 * sizeof(uint32_t));
            }
            for (hi = 0; (want[4] || want[5]) && hi < 18; hi++)
                for (w7 = 0; w7 < 7; w7++)
                    for (n3 = 0; n3 < 3; n3++)
                        for (ph = 0; ph < 2; ph++, hu += 2) {
                            uint32_t c0 = hu[0], c1 = hu[1];
                            if ((c0 | c1) == 0)
                                continue;
                            if (want[4]) {
                                size_t r =
                                    (size_t)((2304 + hi * 9 +
                                              wmag3_from7(w7) *
                                                  3 +
                                              n3) *
                                                 2 +
                                             ph) *
                                    2;
                                d[4][r] += c0;
                                d[4][r + 1] += c1;
                            }
                            if (want[5]) {
                                size_t r =
                                    (size_t)((2304 +
                                              hi * 15 +
                                              wmag5_from7(w7) *
                                                  3 +
                                              n3) *
                                                 2 +
                                             ph) *
                                    2;
                                d[5][r] += c0;
                                d[5][r + 1] += c1;
                            }
                        }
        }
    } else if (si == 2) {
        /* Sign mega union (v0.39, extended v0.41):
         * base(270) x ech(3) x curmag4 x nnsign3 x
         * wsign3 x (nmag5 >= 2); every scheme is a
         * summation of it. */
        const uint32_t *u = pool_new + NC_SIGN_MEGA_OFF;
        int base, ech, cm4, nn3, ws3, nmg, ww3;
        for (k = 0; k < 9; k++)
            if (want[k] && (uni || (k != 6 && k != 8)))
                memset(d[k], 0,
                       (size_t)new_streams[si].scheme_nctx[k] *
                           2 * sizeof(uint32_t));
        {
            /* Flat present-row scan (v0.46): same rows in
             * the same order, empty rows skipped in SIMD
             * blocks; indices decomposed per present row. */
            int nrows = uni ? SIGN_MEGA_NCTX : 29160;
            int uidx;
            for (uidx = next_present_row(u, nrows, 0);
                 uidx < nrows;
                 uidx = next_present_row(u, nrows, uidx + 1)) {
                uint32_t c0 = u[(size_t)uidx * 2];
                uint32_t c1 = u[(size_t)uidx * 2 + 1];
                size_t r;
                int t = uidx;
                if (uni) {
                    ww3 = t % 3; t /= 3;
                    nmg = t & 1; t >>= 1;
                } else {
                    ww3 = 0; nmg = 0;
                }
                ws3 = t % 3; t /= 3;
                nn3 = t % 3; t /= 3;
                cm4 = t & 3; t >>= 2;
                ech = t % 3;
                base = t / 3;
                            if (want[0]) {
                                d[0][base * 2] += c0;
                                d[0][base * 2 + 1] += c1;
                            }
                            if (want[1]) {
                                r = (size_t)(base * 9 +
                                             ech * 3 +
                                             curmag3_from4(
                                                 cm4)) *
                                    2;
                                d[1][r] += c0;
                                d[1][r + 1] += c1;
                            }
                            if (want[2]) {
                                r = (size_t)(base * 6 +
                                             ws3 * 2 +
                                             (cm4 == 3)) *
                                    2;
                                d[2][r] += c0;
                                d[2][r + 1] += c1;
                            }
                            if (want[3]) {
                                r = (size_t)(base * 9 +
                                             ech * 3 + nn3) *
                                    2;
                                d[3][r] += c0;
                                d[3][r + 1] += c1;
                            }
                            if (want[4] && (!uni || !want[6])) {
                                r = (size_t)(base * 9 +
                                             nn3 * 3 + ws3) *
                                    2;
                                d[4][r] += c0;
                                d[4][r + 1] += c1;
                            }
                            if (want[5] && (!uni || !want[6])) {
                                r = (size_t)((base * 9 +
                                              nn3 * 3 + ws3) *
                                                 2 +
                                             (cm4 == 3)) *
                                    2;
                                d[5][r] += c0;
                                d[5][r + 1] += c1;
                            }
                            if (want[6] && uni) {
                                r = (size_t)(((base * 9 +
                                               nn3 * 3 +
                                               ws3) *
                                                  2 +
                                              (cm4 == 3)) *
                                                 2 +
                                             nmg) *
                                    2;
                                d[6][r] += c0;
                                d[6][r + 1] += c1;
                            }
                            if (want[7] && uni) {
                                r = (size_t)((base * 9 +
                                              nn3 * 3 + ws3) *
                                                 2 +
                                             nmg) *
                                    2;
                                d[7][r] += c0;
                                d[7][r + 1] += c1;
                            }
                            if (want[8] && uni) {
                                r = (size_t)((base * 9 +
                                              ech * 3 + nn3) *
                                                 3 +
                                             ww3) *
                                    2;
                                d[8][r] += c0;
                                d[8][r + 1] += c1;
                            }
            }
        }
        if (!uni && want[7]) {
            /* Sign 7 from the sign-6 rows: ctx =
             * (u >> 2) * 2 + (u & 1). */
            const uint32_t *u6 = pool_new + NC_SIGN6_OLD_OFF;
            int c6;
            for (c6 = 0; c6 < 9720; c6++) {
                uint32_t c0 = u6[c6 * 2];
                uint32_t c1 = u6[c6 * 2 + 1];
                size_t r;
                if ((c0 | c1) == 0)
                    continue;
                r = (size_t)((c6 >> 2) * 2 + (c6 & 1)) * 2;
                d[7][r] += c0;
                d[7][r + 1] += c1;
            }
        }
        if (uni && want[6] && (want[4] || want[5])) {
            /* Scheme 5 sums the nmag5 bit of scheme 6;
             * scheme 4 sums its curmag bit. */
            int c6;
            for (c6 = 0; c6 < 9720; c6++) {
                uint32_t c0 = d[6][c6 * 2];
                uint32_t c1 = d[6][c6 * 2 + 1];
                if ((c0 | c1) == 0)
                    continue;
                if (want[5]) {
                    d[5][(c6 >> 1) * 2] += c0;
                    d[5][(c6 >> 1) * 2 + 1] += c1;
                }
                if (want[4]) {
                    d[4][(c6 >> 2) * 2] += c0;
                    d[4][(c6 >> 2) * 2 + 1] += c1;
                }
            }
        }
    } else if (si == 1) {
        /* Mag schemes 0/2/3/4/5/6 are summations of the
         * union array (v0.41): base252 (magbase x 4 + pmc)
         * x wmag7 x nemag5 x nmag3, 9 symbols. Scheme 4
         * sums nemag5, 6 sums nmag3; the rest derive from
         * those two when they are wanted (5 from 6 by the
         * nemag5 preimage of mag3, 3/2 from 4, 0 from 2),
         * else directly from the union. Every count is
         * the identical integer summation. */
        const uint32_t *u = pool_new + NC_MAGU_OFF;
        int b, w7, ne5, n3, j;
        if (want[1] && uni) {
            /* Mag 1 = phase sum of mag 7 (v0.43: mag 1 is
             * no longer histogrammed on uni frames). */
            const uint32_t *u7 =
                pool_new +
                (uni ? NC_MAG7_OFF : NC_MAG7_OLD_OFF);
            int u2;
            memset(d[1], 0,
                   (size_t)378 * ZVX_MAG_SYMS *
                       sizeof(uint32_t));
            for (u2 = 0; u2 < 756; u2++) {
                uint32_t *r =
                    d[1] + (size_t)(u2 >> 1) * ZVX_MAG_SYMS;
                const uint32_t *row =
                    u7 + (size_t)u2 * ZVX_MAG_SYMS;
                for (j = 0; j < ZVX_MAG_SYMS; j++)
                    r[j] += row[j];
            }
        }
        if (!uni) {
            /* v0.40 layout: schemes 0/2/3 summations of
             * the scheme-4 array, 5 of the scheme-56
             * array; 1/4/6 histogrammed in place. */
            const uint32_t *u4 = pool_new + NC_MAG4_OLD_OFF;
            if (!want[0] && !want[2] && !want[3] && !want[5])
                return;
            for (k = 0; k < 7; k++)
                if (k != 1 && k != 4 && k != 6 && want[k])
                    memset(d[k], 0,
                           (size_t)new_streams[si]
                                   .scheme_nctx[k] *
                               ZVX_MAG_SYMS *
                               sizeof(uint32_t));
            for (b = 0; b < 252; b++)
                for (w7 = 0; w7 < 7; w7++)
                    for (n3 = 0; n3 < 3;
                         n3++, u4 += ZVX_MAG_SYMS) {
                        uint32_t any = 0;
                        uint32_t *r;
                        for (j = 0; j < ZVX_MAG_SYMS; j++)
                            any |= u4[j];
                        if (any == 0)
                            continue;
                        if (want[0]) {
                            r = d[0] +
                                (size_t)b * ZVX_MAG_SYMS;
                            for (j = 0; j < ZVX_MAG_SYMS; j++)
                                r[j] += u4[j];
                        }
                        if (want[2]) {
                            r = d[2] +
                                (size_t)(b * 7 + w7) *
                                    ZVX_MAG_SYMS;
                            for (j = 0; j < ZVX_MAG_SYMS; j++)
                                r[j] += u4[j];
                        }
                        if (want[3]) {
                            r = d[3] +
                                (size_t)(b * 15 +
                                         wmag5_from7(w7) * 3 +
                                         n3) *
                                    ZVX_MAG_SYMS;
                            for (j = 0; j < ZVX_MAG_SYMS; j++)
                                r[j] += u4[j];
                        }
                    }
            if (want[5]) {
                const uint32_t *u56 =
                    pool_new + NC_MAG56_OLD_OFF;
                for (b = 0; b < 252; b++)
                    for (w7 = 0; w7 < 7; w7++)
                        for (ne5 = 0; ne5 < 5;
                             ne5++, u56 += ZVX_MAG_SYMS) {
                            uint32_t *r =
                                d[5] +
                                (size_t)(b * 21 + w7 * 3 +
                                         mag3_from5(ne5)) *
                                    ZVX_MAG_SYMS;
                            for (j = 0; j < ZVX_MAG_SYMS; j++)
                                r[j] += u56[j];
                        }
            }
            return;
        }
        int d5_from6 = want[5] && want[6];
        int d3_from4 = want[3] && want[4];
        int d2_from4 = want[2] && want[4];
        int d0_from2 = want[0] && (want[2] || want[4]);
        if (!want[0] && !want[2] && !want[3] && !want[4] &&
            !want[5] && !want[6])
            return;
        for (k = 0; k < 7; k++)
            if (k != 1 && want[k])
                memset(d[k], 0,
                       (size_t)new_streams[si].scheme_nctx[k] *
                           ZVX_MAG_SYMS * sizeof(uint32_t));
        if (want[0] && want[4] && !want[2])
            memset(d[2], 0,
                   (size_t)1764 * ZVX_MAG_SYMS *
                       sizeof(uint32_t));
        for (b = 0; b < 252; b++)
            for (w7 = 0; w7 < 7; w7++)
                for (ne5 = 0; ne5 < 5; ne5++)
                    for (n3 = 0; n3 < 3;
                         n3++, u += ZVX_MAG_SYMS) {
                        uint32_t any = 0;
                        uint32_t *r;
                        for (j = 0; j < ZVX_MAG_SYMS; j++)
                            any |= u[j];
                        if (any == 0)
                            continue;
                        if (want[0] && !d0_from2) {
                            r = d[0] +
                                (size_t)b * ZVX_MAG_SYMS;
                            for (j = 0; j < ZVX_MAG_SYMS; j++)
                                r[j] += u[j];
                        }
                        if (want[2] && !d2_from4) {
                            r = d[2] +
                                (size_t)(b * 7 + w7) *
                                    ZVX_MAG_SYMS;
                            for (j = 0; j < ZVX_MAG_SYMS; j++)
                                r[j] += u[j];
                        }
                        if (want[3] && !d3_from4) {
                            r = d[3] +
                                (size_t)(b * 15 +
                                         wmag5_from7(w7) * 3 +
                                         n3) *
                                    ZVX_MAG_SYMS;
                            for (j = 0; j < ZVX_MAG_SYMS; j++)
                                r[j] += u[j];
                        }
                        if (want[4]) {
                            r = d[4] +
                                (size_t)(b * 21 + w7 * 3 + n3) *
                                    ZVX_MAG_SYMS;
                            for (j = 0; j < ZVX_MAG_SYMS; j++)
                                r[j] += u[j];
                        }
                        if (want[5] && !d5_from6) {
                            r = d[5] +
                                (size_t)(b * 21 + w7 * 3 +
                                         mag3_from5(ne5)) *
                                    ZVX_MAG_SYMS;
                            for (j = 0; j < ZVX_MAG_SYMS; j++)
                                r[j] += u[j];
                        }
                        if (want[6]) {
                            r = d[6] +
                                (size_t)(b * 35 + w7 * 5 + ne5) *
                                    ZVX_MAG_SYMS;
                            for (j = 0; j < ZVX_MAG_SYMS; j++)
                                r[j] += u[j];
                        }
                    }
        if (d5_from6) {
            const uint32_t *u6 = d[6];
            for (b = 0; b < 252; b++)
                for (w7 = 0; w7 < 7; w7++)
                    for (ne5 = 0; ne5 < 5;
                         ne5++, u6 += ZVX_MAG_SYMS) {
                        uint32_t *r =
                            d[5] + (size_t)(b * 21 + w7 * 3 +
                                            mag3_from5(ne5)) *
                                       ZVX_MAG_SYMS;
                        for (j = 0; j < ZVX_MAG_SYMS; j++)
                            r[j] += u6[j];
                    }
        }
        if (d3_from4 || d2_from4 || (want[0] && want[4])) {
            const uint32_t *u4 = d[4];
            for (b = 0; b < 252; b++)
                for (w7 = 0; w7 < 7; w7++)
                    for (n3 = 0; n3 < 3;
                         n3++, u4 += ZVX_MAG_SYMS) {
                        uint32_t *r;
                        if (d3_from4) {
                            r = d[3] +
                                (size_t)(b * 15 +
                                         wmag5_from7(w7) * 3 +
                                         n3) *
                                    ZVX_MAG_SYMS;
                            for (j = 0; j < ZVX_MAG_SYMS; j++)
                                r[j] += u4[j];
                        }
                        if (d2_from4 || (want[0] && want[4])) {
                            r = d[2] +
                                (size_t)(b * 7 + w7) *
                                    ZVX_MAG_SYMS;
                            for (j = 0; j < ZVX_MAG_SYMS; j++)
                                r[j] += u4[j];
                        }
                    }
        }
        if (d0_from2) {
            const uint32_t *u2 = d[2];
            for (b = 0; b < 252; b++)
                for (w7 = 0; w7 < 7;
                     w7++, u2 += ZVX_MAG_SYMS) {
                    uint32_t *r =
                        d[0] + (size_t)b * ZVX_MAG_SYMS;
                    for (j = 0; j < ZVX_MAG_SYMS; j++)
                        r[j] += u2[j];
                }
        }
    } else {
        /* Tail schemes 0/1/2 are summations of the
         * histogrammed tail-3 array (base x grad x nmag5
         * x wmag5, 511 symbols): scheme 2 sums wmag5,
         * scheme 1 sums nmag5, scheme 0 sums both.
         * Sparse accumulation over present symbols. */
        const uint32_t *u =
            pool_new + (uni ? NC_TAIL3_OFF : NC_TAIL3_OLD_OFF);
        int base, grad, nm5, w5, j;
        if (want[4]) {
            /* Tail 4 from the tail45 union (sum nwnz). */
            const uint32_t *u45 =
                pool_new +
                (uni ? NC_TAIL4_OFF : NC_TAIL4_OLD_OFF);
            int c4;
            memset(d[4], 0,
                   (size_t)600 * ZVX_TAIL_SYMS *
                       sizeof(uint32_t));
            for (c4 = 0; c4 < 1200; c4++) {
                const uint32_t *row =
                    u45 + (size_t)c4 * ZVX_TAIL_SYMS;
                uint32_t *r4 =
                    d[4] + (size_t)(c4 >> 1) * ZVX_TAIL_SYMS;
                uint16_t present[ZVX_TAIL_SYMS];
                int npresent = present_scan(
                    row, ZVX_TAIL_SYMS, present, NULL);
                for (j = 0; j < npresent; j++)
                    r4[present[j]] += row[present[j]];
            }
        }
        if (!want[0] && !want[1] && !want[2])
            return;
        if (want[0])
            memset(d[0], 0,
                   (size_t)12 * ZVX_TAIL_SYMS *
                       sizeof(uint32_t));
        if (want[1])
            memset(d[1], 0,
                   (size_t)120 * ZVX_TAIL_SYMS *
                       sizeof(uint32_t));
        if (want[2])
            memset(d[2], 0,
                   (size_t)120 * ZVX_TAIL_SYMS *
                       sizeof(uint32_t));
        for (base = 0; base < 12; base++)
            for (grad = 0; grad < 2; grad++)
                for (nm5 = 0; nm5 < 5; nm5++)
                    for (w5 = 0; w5 < 5;
                         w5++, u += ZVX_TAIL_SYMS) {
                        uint16_t present[ZVX_TAIL_SYMS];
                        int npresent = present_scan(
                            u, ZVX_TAIL_SYMS, present, NULL);
                        uint32_t *r0 =
                            d[0] +
                            (size_t)base * ZVX_TAIL_SYMS;
                        uint32_t *r1 =
                            d[1] + (size_t)(base * 10 +
                                            grad * 5 + w5) *
                                       ZVX_TAIL_SYMS;
                        uint32_t *r2 =
                            d[2] + (size_t)(base * 10 +
                                            grad * 5 + nm5) *
                                       ZVX_TAIL_SYMS;
                        for (j = 0; j < npresent; j++) {
                            int sym = present[j];
                            if (want[0])
                                r0[sym] += u[sym];
                            if (want[1])
                                r1[sym] += u[sym];
                            if (want[2])
                                r2[sym] += u[sym];
                        }
                    }
    }
}

/* Build present-row lists for one stream (v0.43, see
 * cost_job). Rows are bucket-sorted by row-total bit
 * length descending (front-loads abort partials, as
 * build_cost_order did for mag), except flag schemes
 * 4-7 which stay ascending so the shared-lo costing can
 * take the hi suffix. Any order keeps costing exact:
 * per-context costs/frequencies are order-independent
 * and chunk sums are exact integers. */
#define DFREQ_U16 4065516 /* tail: 2652*511*3 */
#define PRESENT_U16 35910 /* sign: sum of scheme nctx */
static void build_present_lists(cost_job *job, int si)
{
    int nsyms = new_streams[si].nsyms;
    uint16_t *base = (uint16_t *)(job->stream_scratch[si] +
                                  DERIVE_SCRATCH_U32 *
                                      sizeof(uint32_t) +
                                  (size_t)DFREQ_U16 *
                                      sizeof(uint16_t));
    size_t off = 0;
    int sc;
    for (sc = 0; sc < new_streams[si].n_schemes; sc++) {
        int nctx = new_streams[si].scheme_nctx[sc];
        const uint32_t *counts = job->scheme_counts[si][sc];
        uint16_t *list = base + off;
        uint8_t bucket[9720];
        int cnt[32] = { 0 };
        int boff[32];
        int c, np = 0, b, pos;
        off += (size_t)nctx;
        job->present[si][sc] = list;
        for (c = 0; c < nctx; c++) {
            const uint32_t *row =
                counts + (size_t)c * (size_t)nsyms;
            uint64_t total = 0;
            if (nsyms == 2) {
                total = (uint64_t)row[0] + row[1];
            } else if (nsyms == ZVX_MAG_SYMS) {
                int j;
                for (j = 0; j < ZVX_MAG_SYMS; j++)
                    total += row[j];
            } else {
                uint16_t present[ZVX_TAIL_SYMS];
                (void)present_scan(row, nsyms, present,
                                   &total);
            }
            if (total == 0)
                continue;
            b = 64 - __builtin_clzll(total);
            if (b > 31)
                b = 31;
            bucket[np] = (uint8_t)b;
            list[np++] = (uint16_t)c;
            cnt[b]++;
        }
        job->npresent[si][sc] = np;
        if (si == 0 && sc >= 4) {
            int hi = 0;
            while (hi < np && list[hi] < 4608)
                hi++;
            job->present_hi[sc] = hi;
            continue; /* ascending */
        }
        if (np > 1) {
            uint16_t tmp[9720];
            pos = 0;
            for (b = 31; b >= 0; b--) {
                boff[b] = pos;
                pos += cnt[b];
            }
            for (c = 0; c < np; c++)
                tmp[boff[bucket[c]]++] = list[c];
            memcpy(list, tmp, (size_t)np * sizeof(uint16_t));
        }
    }
}

/* Exact costing, split for parallelism (v0.35 encode
 * speed): previously one job per transform costed the old
 * mode plus all four new-mode streams serially, so with a
 * single transform present (the common case) the whole
 * scheme costing ran on one thread while every other phase
 * parallelised. Now phase 1 runs the old-mode costing and
 * the four per-stream scheme derivations as independent
 * jobs, and phase 2 exact-costs context chunks of every
 * scheme as independent jobs (each chunk writes its own
 * frequency range); the frame encoder merges chunk sums in
 * scheme order. Chunk costs/tables/qents are exact integer
 * sums over disjoint context ranges, so scheme costs,
 * winners (ties to the lower scheme) and frequencies are
 * identical at any thread count. */
static int cost_old_part(cost_job *job)
{
    uint64_t c;
    if (job->want == 1 && !job->check)
        return 0;
    {
        /* Old mode full (want != 1) or sampled (check with
         * want == 1: pool holds the 1/16 sampled counts and
         * only the qent is kept, scaled by the caller). */
        int sampled = job->want == 1;
        uint64_t q234 = 0, q60 = 0;
        int aborted60 = 0;
        /* v0.39 encode speed: old-mode quant abort. On a
         * single-transform frame the (scheme, quant)
         * winner is local, so a candidate whose partial
         * cost passes the best completed candidate's cost
         * cannot win (strict >, ties complete and lose to
         * the lower quant in selection) and stops early;
         * its cost is marked absent, exactly as the
         * scheme-costing abort marks schemes. Sampled:
         * the 60 estimate aborts against the completed
         * 234 estimate in sampled units. */
        _Atomic uint64_t cap_best, cap_second;
        _Atomic int cap_sc;
        atomic_init(&cap_best, UINT64_MAX);
        atomic_init(&cap_second, UINT64_MAX);
        atomic_init(&cap_sc, -1);
        if (job->scheme60_ok)
            /* Zeroed here; the 234 costing accumulates the
             * derived 60 counts into it (v0.21). */
            memset(job->counts60, 0,
                   (size_t)ZVX_NCTX60 * 1024 * sizeof(uint32_t));
        /* v0.43 old-mode present rows: built once, reused
         * by every (quant, EG) candidate. Empty rows
         * contribute 1 table bit each. */
        uint64_t empty234 = 0, empty60 = 0;
        int have60list = 0;
        if (job->present_ok) {
            int ns = dom_nsyms(job->dom);
            uint8_t bucket[234];
            int cnt[32] = { 0 }, boff[32];
            int c2, np = 0, b, pos;
            for (c2 = 0; c2 < ZVX_NCTX234; c2++) {
                uint16_t present[1024];
                uint64_t total = 0;
                (void)present_scan(
                    job->pool + ((size_t)c2 << 10), ns,
                    present, &total);
                if (total == 0)
                    continue;
                b = 64 - __builtin_clzll(total);
                if (b > 31)
                    b = 31;
                bucket[np] = (uint8_t)b;
                job->old_present234[np++] = (uint16_t)c2;
                cnt[b]++;
            }
            job->old_npresent234 = np;
            empty234 = (uint64_t)(ZVX_NCTX234 - np) *
                       COST_SCALE;
            if (np > 1) {
                uint16_t tmp[234];
                pos = 0;
                for (b = 31; b >= 0; b--) {
                    boff[b] = pos;
                    pos += cnt[b];
                }
                for (c2 = 0; c2 < np; c2++)
                    tmp[boff[bucket[c2]]++] =
                        job->old_present234[c2];
                memcpy(job->old_present234, tmp,
                       (size_t)np * sizeof(uint16_t));
            }
        }
        {
            /* v22: joint (quant shift 0..5) x (EG delta
             * -1/0/+1, order clamped >= 0) exact costing;
             * eg index = delta + 1. Sampled: shift 0,
             * delta 0 only. */
            static const int eg_order_try[4] = { 0, -1, 1, -2 };
            int qi, nqi = sampled ? 1 : 6, egi;
            for (qi = 0; qi < 6; qi++)
                for (egi = 0; egi < 4; egi++) {
                    job->cost234q[qi][egi] = UINT64_MAX;
                    job->cost60q[qi][egi] = UINT64_MAX;
                    job->table234q[qi][egi] = 0;
                    job->table60q[qi][egi] = 0;
                }
            for (qi = 0; qi < nqi; qi++)
            for (egi = 0; egi < (sampled ? 1 : 4); egi++) {
                int egd = eg_order_try[egi];
                int qshift = old_quant_shift[qi];
                int eg_ord = 4 - qshift + egd;
                if (eg_ord < 0)
                    eg_ord = 0;
                cost_abort ab;
                cost_abort *abp = NULL;
                if (job->abort_old && !sampled &&
                    atomic_load_explicit(
                        &cap_best, memory_order_relaxed) !=
                        UINT64_MAX) {
                    atomic_init(&ab.partial_v, empty234);
                    atomic_init(&ab.partial_qent, 0);
                    atomic_init(&ab.aborted, 0);
                    ab.cap_best = &cap_best;
                    ab.cap_second = &cap_second;
                    ab.cap_best_sc = &cap_sc;
                    ab.sc = 0;
                    ab.qpass = 1;
                    ab.sampled = 0;
                    abp = &ab;
                }
                c = exact_cost_counts(
                    job->pool,
                    job->present_ok ? job->old_npresent234
                                    : ZVX_NCTX234,
                    dom_nsyms(job->dom), 1024, cost_bits,
                    sampled ? NULL
                            : job->freq +
                                  (size_t)(qi * 4 + egd + 2) *
                                      ZVX_NCTX234 *
                                      dom_nsyms(job->dom),
                    (qi == 0 && egd == 0 && job->scheme60_ok)
                        ? job->counts60
                        : NULL,
                    ctxmap234,
                    sampled ? &q234 : NULL,
                    &job->table234q[qi][egd + 2], TSET_GENERIC,
                    eg_ord, 0, qshift,
                    job->present_ok ? job->old_present234
                                    : NULL,
                    abp);
                if (job->present_ok &&
                    c != UINT64_MAX && c != COST_ABORTED) {
                    c += empty234;
                    job->table234q[qi][egd + 2] += empty234;
                }
                if (c == UINT64_MAX) {
                    /* Infeasible quant (v21 shift 3: psize
                     * 512 < present symbols in some
                     * context): candidate unavailable, not
                     * an encode failure. */
                    job->cost234q[qi][egd + 2] = UINT64_MAX;
                    job->table234q[qi][egd + 2] = 0;
                } else if (c == COST_ABORTED) {
                    job->cost234q[qi][egd + 2] = UINT64_MAX;
                    job->table234q[qi][egd + 2] = 0;
                } else {
                    job->cost234q[qi][egd + 2] = c;
                    if (!sampled &&
                        c < atomic_load_explicit(
                                &cap_best,
                                memory_order_relaxed))
                        atomic_store_explicit(
                            &cap_best, c,
                            memory_order_relaxed);
                    if (sampled)
                        atomic_store_explicit(
                            &cap_best,
                            q234 * 16 + job->table234q[qi][egd + 2],
                            memory_order_relaxed);
                }
                if (job->scheme60_ok) {
                    if (job->present_ok && !have60list) {
                        int ns = dom_nsyms(job->dom);
                        uint8_t bucket[60];
                        int cnt[32] = { 0 }, boff[32];
                        int c2, np = 0, b, pos;
                        have60list = 1;
                        for (c2 = 0; c2 < ZVX_NCTX60; c2++) {
                            uint16_t present[1024];
                            uint64_t total = 0;
                            (void)present_scan(
                                job->counts60 +
                                    ((size_t)c2 << 10),
                                ns, present, &total);
                            if (total == 0)
                                continue;
                            b = 64 - __builtin_clzll(total);
                            if (b > 31)
                                b = 31;
                            bucket[np] = (uint8_t)b;
                            job->old_present60[np++] =
                                (uint16_t)c2;
                            cnt[b]++;
                        }
                        job->old_npresent60 = np;
                        empty60 =
                            (uint64_t)(ZVX_NCTX60 - np) *
                            COST_SCALE;
                        if (np > 1) {
                            uint16_t tmp[60];
                            pos = 0;
                            for (b = 31; b >= 0; b--) {
                                boff[b] = pos;
                                pos += cnt[b];
                            }
                            for (c2 = 0; c2 < np; c2++)
                                tmp[boff[bucket[c2]]++] =
                                    job->old_present60[c2];
                            memcpy(job->old_present60, tmp,
                                   (size_t)np *
                                       sizeof(uint16_t));
                        }
                    }
                    cost_abort ab60;
                    cost_abort *ab60p = NULL;
                    if (job->abort_old &&
                        atomic_load_explicit(
                            &cap_best,
                            memory_order_relaxed) !=
                            UINT64_MAX) {
                        atomic_init(&ab60.partial_v, empty60);
                        atomic_init(&ab60.partial_qent, 0);
                        atomic_init(&ab60.aborted, 0);
                        ab60.cap_best = &cap_best;
                        ab60.cap_second = &cap_second;
                        ab60.cap_best_sc = &cap_sc;
                        ab60.sc = 0;
                        ab60.qpass = 1;
                        ab60.sampled = sampled;
                        ab60p = &ab60;
                    }
                    c = exact_cost_counts(
                        job->counts60,
                        job->present_ok
                            ? job->old_npresent60
                            : ZVX_NCTX60,
                        dom_nsyms(job->dom), 1024, cost_bits,
                        sampled ? NULL
                                : job->freq60 +
                                      (size_t)(qi * 4 + egd + 2) *
                                          ZVX_NCTX60 *
                                          dom_nsyms(job->dom),
                        NULL, NULL, sampled ? &q60 : NULL,
                        &job->table60q[qi][egd + 2],
                        TSET_GENERIC,
                        eg_ord, 0, qshift,
                        job->present_ok
                            ? job->old_present60
                            : NULL,
                        ab60p);
                    if (job->present_ok &&
                        c != UINT64_MAX &&
                        c != COST_ABORTED) {
                        c += empty60;
                        job->table60q[qi][egd + 2] += empty60;
                    }
                    if (c == UINT64_MAX) {
                        job->cost60q[qi][egd + 2] = UINT64_MAX;
                        job->table60q[qi][egd + 2] = 0;
                    } else if (c == COST_ABORTED) {
                        job->cost60q[qi][egd + 2] = UINT64_MAX;
                        job->table60q[qi][egd + 2] = 0;
                        aborted60 = 1;
                    } else {
                        job->cost60q[qi][egd + 2] = c;
                        if (!sampled &&
                            c < atomic_load_explicit(
                                    &cap_best,
                                    memory_order_relaxed))
                            atomic_store_explicit(
                                &cap_best, c,
                                memory_order_relaxed);
                    }
                }
            }
            job->cost234 = job->cost234q[0][2];
            job->cost60 = job->cost60q[0][2];
            job->table234 = job->table234q[0][2];
            job->table60 = job->table60q[0][2];
        }
        if (sampled) {
            /* Scaled estimate numerator (qent*16 + table,
             * both in COST_SCALE-bit units), best scheme.
             * The sampled table bytes replace the previous
             * frame's table size, which is stale across a
             * scene change (footage tables vs pan tables
             * differ by ~50x). */
            uint64_t e234 = q234 * 16 + job->table234;
            uint64_t e60 = aborted60
                               ? UINT64_MAX
                               : q60 * 16 + job->table60;
            job->qent_old_sample =
                job->scheme60_ok && e60 < e234 ? e60 : e234;
        }
    }
    return 0;
}

typedef struct {
    int kind; /* 0 = old-mode costing, 1 = stream derive */
    cost_job *job;
    int si;
} cost_phase1_job;

static void cost_phase1(void *arg)
{
    cost_phase1_job *pj = (cost_phase1_job *)arg;
    if (pj->kind == 0) {
        if (cost_old_part(pj->job) != 0)
            pj->job->failed = 1;
    } else {
        derive_all_schemes(
            pj->si, pj->job->pool_new,
            (uint32_t *)pj->job->stream_scratch[pj->si],
            pj->job->force_scheme[pj->si],
            pj->job->scheme_counts[pj->si], pj->job->uni);
        if (pj->job->present_ok)
            build_present_lists(pj->job, pj->si);
    }
}

/* Frequency offset of (scheme, quant) inside a stream
 * scratch's dfreq area: every costed scheme x quant
 * combination's frequencies coexist so chunks can run in
 * parallel and the local winner's frequencies are ready
 * without a pack-phase re-derive (v19 speed: the dfreq
 * area is sized for the largest stream, magnitude
 * (252+378+1764+3780+5292) * 9 * 2 quant = 206388 u16).
 * Quant position is 0 for index 0, 1 for the costed
 * nonzero index (stream_quant_idx). */
static size_t dfreq_off(int si, int sc, int qi)
{
    size_t off = 0, tot = 0;
    int k;
    for (k = 0; k < new_streams[si].n_schemes; k++) {
        if (k < sc)
            off += (size_t)new_streams[si].scheme_nctx[k];
        tot += (size_t)new_streams[si].scheme_nctx[k];
    }
    off += (size_t)qi * tot;
    return off * (size_t)new_streams[si].nsyms;
}

/* Per-scheme / per-stream costing-abort state (see
 * cost_abort). One state per (stream, scheme) of the
 * single transform being costed; order is the malloc'd
 * decreasing-row-total context permutation (NULL =
 * identity / allocation failure). */
typedef struct {
    cost_abort ab;
    _Atomic int chunks_left;
    uint16_t *order;
} scheme_cost_state;

typedef struct {
    _Atomic uint64_t best, second;
    _Atomic int best_sc;
    pthread_mutex_t lock;
} stream_cost_cap;

typedef struct {
    cost_job *job;
    int si, sc, qi, c0, nctx, sampled, failed, aborted;
    uint64_t cost, table, qent;
    scheme_cost_state *st;
    stream_cost_cap *cap;
    const uint16_t *order; /* present-row list slice */
} cost_chunk_job;

static void cost_chunk(void *arg)
{
    cost_chunk_job *cj = (cost_chunk_job *)arg;
    cost_job *job = cj->job;
    int si = cj->si, nsyms = new_streams[si].nsyms;
    int qshift = stream_quant_shift[si][cj->qi];
    uint16_t *dfreq = NULL;
    const uint16_t *order = NULL;
    const uint32_t *counts =
        job->scheme_counts[si][cj->sc] +
        (size_t)cj->c0 * (size_t)nsyms;
    if (!cj->sampled)
        dfreq = (uint16_t *)(job->stream_scratch[si] +
                             DERIVE_SCRATCH_U32 * sizeof(uint32_t)) +
                dfreq_off(si, cj->sc, cj->qi) +
                (size_t)cj->c0 * (size_t)nsyms;
    if (cj->order != NULL ||
        (cj->st != NULL && cj->st->order != NULL)) {
        /* Permuted costing: counts/freq are indexed by
         * context, the chunk covers order positions
         * [c0, c0 + nctx). */
        order = cj->order != NULL
                    ? cj->order
                    : cj->st->order + cj->c0;
        counts = job->scheme_counts[si][cj->sc];
        if (dfreq != NULL)
            dfreq -= (size_t)cj->c0 * (size_t)nsyms;
    }
    cj->qent = 0;
    cj->table = 0;
    cj->cost = exact_cost_counts(
        counts, cj->nctx, nsyms, nsyms, cost_bits, dfreq,
        NULL, NULL, &cj->qent, &cj->table,
        new_streams[si].kind,
        new_streams[si].eg_order - qshift,
        new_streams[si].count_order, qshift, order,
        cj->st != NULL ? &cj->st->ab : NULL);
    cj->failed = cj->cost == UINT64_MAX;
    cj->aborted = cj->cost == COST_ABORTED;
    if (cj->st != NULL &&
        atomic_fetch_sub_explicit(&cj->st->chunks_left, 1,
                                  memory_order_acq_rel) == 1 &&
        !atomic_load_explicit(&cj->st->ab.aborted,
                              memory_order_acquire) &&
        !cj->failed) {
        /* Last chunk of a completed scheme: publish its
         * value to the stream cap. */
        uint64_t v = atomic_load_explicit(
            &cj->st->ab.partial_v, memory_order_acquire);
        pthread_mutex_lock(&cj->cap->lock);
        if (cj->st->ab.qpass == 0) {
            uint64_t best = atomic_load_explicit(
                &cj->cap->best, memory_order_relaxed);
            uint64_t second = atomic_load_explicit(
                &cj->cap->second, memory_order_relaxed);
            if (v < best) {
                atomic_store_explicit(&cj->cap->second, best,
                                      memory_order_relaxed);
                atomic_store_explicit(&cj->cap->best, v,
                                      memory_order_relaxed);
                atomic_store_explicit(&cj->cap->best_sc,
                                      cj->sc,
                                      memory_order_relaxed);
            } else if (v < second) {
                atomic_store_explicit(&cj->cap->second, v,
                                      memory_order_relaxed);
            }
        } else {
            uint64_t best = atomic_load_explicit(
                &cj->cap->best, memory_order_relaxed);
            int best_sc = atomic_load_explicit(
                &cj->cap->best_sc, memory_order_relaxed);
            if (v < best ||
                (v == best && cj->sc < best_sc)) {
                atomic_store_explicit(&cj->cap->best, v,
                                      memory_order_relaxed);
                atomic_store_explicit(&cj->cap->best_sc,
                                      cj->sc,
                                      memory_order_relaxed);
            }
        }
        pthread_mutex_unlock(&cj->cap->lock);
    }
}

/* Build the decreasing-row-total context order for one
 * scheme (malloc'd; NULL on allocation failure, costing
 * then runs in identity order with the same abort caps).
 * Keys pack (row total, context) so one qsort orders by
 * total descending with context as tie-break. */
static uint16_t *build_cost_order(const uint32_t *counts,
                                  int nctx, int nsyms)
{
    /* v0.39: bucket by row-total bit length instead of a
     * full qsort. The order only front-loads the abort
     * partial sums; any order keeps the abort exact, and
     * bit-length buckets capture nearly all of the
     * front-loading at O(nctx) after the totals scan.
     * (The qsort version cost more than the costing it
     * saved on small frames: demo order building was
     * ~2/3 of the chunk wall time.) */
    uint16_t *order;
    uint8_t *bucket;
    int cnt[32] = { 0 };
    int off[32];
    int c, j, b, pos;
    if (nctx < 1024)
        return NULL;
    order = (uint16_t *)malloc((size_t)nctx * sizeof(uint16_t));
    bucket = (uint8_t *)malloc((size_t)nctx);
    if (order == NULL || bucket == NULL) {
        free(order);
        free(bucket);
        return NULL;
    }
    for (c = 0; c < nctx; c++) {
        const uint32_t *row = counts + (size_t)c * nsyms;
        uint64_t total = 0;
        for (j = 0; j < nsyms; j++)
            total += row[j];
        b = total ? 64 - __builtin_clzll(total) : 0;
        if (b > 31)
            b = 31;
        bucket[c] = (uint8_t)b;
        cnt[b]++;
    }
    pos = 0;
    for (b = 31; b >= 0; b--) {
        off[b] = pos;
        pos += cnt[b];
    }
    for (c = 0; c < nctx; c++)
        order[off[bucket[c]]++] = (uint16_t)c;
    free(bucket);
    return order;
}

#if ZVX_CODEC24
/* Provable lower bound on the rANS sign streams of one
 * frame (v0.57 sign skip). Returns a byte count LB with
 * LB <= sum over coded tiles of (sign length-prefix bytes
 * + sign stream bytes), or 0 when the bound cannot be
 * formed. The caller adds the exact sign table-set bytes
 * and compares against the actual adaptive total; only a
 * strict win against LB lets the encoder keep the
 * sign-skipped tile bodies, so the adaptive/rANS choice
 * (and therefore every emitted byte) is exactly the
 * unskipped exact choice. When the bound does not prove
 * the win the skipped tiles are redone unskipped and the
 * ordinary exact comparison runs.
 *
 * Proof. One rANS lane encodes symbols with frequencies
 * f_i (sum 4096 per context) in reverse. A step renorms
 * the state x by k emitted bytes to x_r = floor(x / 256^k)
 * with x_r < 2^19 f (the FUSED_STEP xmax), then sets
 * x' = 4096*floor(x_r/f) + (x_r mod f) + cum. The state
 * invariant x in [2^23, 2^31 + 4096) holds from the
 * initial state L = 2^23: if k >= 1 then x_r >= 2^11 f
 * (the last renorm shift started at >= 2^19 f), and if
 * k = 0 then x_r = x >= 2^23 >= 2048 f since f <= 4096;
 * either way x_r >= 2048 f, so floor(x_r/f) >= 2048 and
 * x' >= 2^23, while floor(x_r/f) < 2^19 gives the upper
 * end. Now
 *   x' >= 4096 (x_r/f - 1) = (4096 x_r/f)(1 - f/x_r)
 *      >= (4096 x_r/f)(1 - 1/2048),
 *   x_r > x/256^k - 1 >= (x/256^k)(1 - 1/x_r)
 *      >= (x/256^k)(1 - 1/2048)   (x_r >= 2048),
 * so with eps = -log2(1 - 1/2048) < 0.00071 bits,
 *   log2 x' >= log2 x - 8k + (12 - log2 f) - 2 eps,
 *   8k >= (12 - log2 f) - (log2 x' - log2 x) - 0.0015.
 * Summing a lane telescopes the state terms:
 * log2 x_final - log2 x_initial < 31.01 - 23 < 8.01 bits.
 * Four lanes plus the 16 stored state bytes give, per
 * tile, stream bytes >= 16 + (CE - 4*8.01 - 0.0015 nz)/8
 * where CE = sum_i (12 - log2 f_i) is the sign
 * cross-entropy in bits and nz the tile's nonzero count.
 * The code uses the integer form below with slack to
 * spare (40 bits per tile for the lane potentials,
 * nz/500 bits for the per-symbol eps and the cost_bits
 * rounding, which is at most nz * 0.5/65536 bits):
 *   LB_tile = 12 + (CE_q - 131 nz - 40*65536) / (8*65536)
 * with CE_q = sum counts * cost_bits[f] in 1/65536-bit
 * units, floored, and never below the 16-byte empty
 * stream. CE_q is summed over the pooled per-transform
 * sign counts of the winning scheme, which is the sum of
 * the per-tile cross-entropies because every coded tile
 * shares the pooled frequencies; the caller therefore
 * requires every tile coded (a raw tile's sign events are
 * in the pooled counts but in no stream, which would
 * invalidate the bound) and every coded tile skipped.
 * Length prefixes contribute at least 1 byte per tile,
 * and at least uvarint_bytes(ceil(LB/ntiles)) for the
 * largest tile. */
static size_t sign_rans_lb(const uint32_t *pool_new_dom[ZVX_NDOM],
                           uint16_t *freq_new_dom[ZVX_NDOM],
                           uint8_t *scheme_scratch_dom[ZVX_NDOM],
                           const int coded_dom[ZVX_NDOM],
                           int win_sign_scheme, int uni,
                           size_t ntiles_coded, uint64_t nz_total)
{
    uint64_t ce_q = 0, lb;
    int dom, c;
    if (ntiles_coded == 0)
        return 0;
    for (dom = 0; dom < ZVX_NDOM; dom++) {
        const uint32_t *counts[9];
        const uint16_t *frow;
        if (!coded_dom[dom])
            continue;
        if (pool_new_dom[dom] == NULL ||
            freq_new_dom[dom] == NULL ||
            scheme_scratch_dom[dom] == NULL)
            return 0;
        derive_all_schemes(2, pool_new_dom[dom],
                           (uint32_t *)scheme_scratch_dom[dom],
                           win_sign_scheme, counts, uni);
        frow = freq_new_dom[dom] + NF_SIGN_OFF;
        for (c = 0; c < sign_scheme_nctx[win_sign_scheme];
             c++) {
            uint32_t c0 = counts[win_sign_scheme][c * 2];
            uint32_t c1 = counts[win_sign_scheme][c * 2 + 1];
            if (c0 != 0) {
                if (frow[c * 2] == 0)
                    return 0;
                ce_q += (uint64_t)c0 * cost_bits[frow[c * 2]];
            }
            if (c1 != 0) {
                if (frow[c * 2 + 1] == 0)
                    return 0;
                ce_q += (uint64_t)c1 *
                        cost_bits[frow[c * 2 + 1]];
            }
        }
    }
    {
        uint64_t sub = nz_total * 131u +
                       (uint64_t)ntiles_coded * 40u * 65536u;
        uint64_t streams;
        size_t v, lb_prefix;
        if (ce_q <= sub)
            return 0;
        streams = (uint64_t)ntiles_coded * 12u +
                  (ce_q - sub) / (8u * 65536u);
        if (streams < (uint64_t)ntiles_coded * 16u)
            streams = (uint64_t)ntiles_coded * 16u;
        /* Length prefixes: >= 1 byte per tile, and the
         * largest stream needs uvarint_bytes of at least
         * ceil(streams / ntiles_coded). */
        v = (size_t)((streams + ntiles_coded - 1) /
                     ntiles_coded);
        lb_prefix = 1;
        while (v >= 128) {
            lb_prefix++;
            v >>= 7;
        }
        lb = streams + (ntiles_coded - 1) + lb_prefix;
    }
    return (size_t)lb;
}
#endif

/* Per-transform packed-fc build job (old scheme tables plus
 * the new mode's winning-scheme tables). Only present
 * symbols are written (v0.20); absent entries keep stale
 * values and are never read (phase B only looks up symbols
 * the tile emitted, qent only symbols with a count).
 * When the frame's summed scheme winner differs from this
 * transform's local winner (multi-transform frames), the
 * winner frequencies are re-derived here from the union
 * counts: derive scheme counts, exact-cost them (which
 * also produces the frequencies), pack. The re-cost is
 * exact and deterministic, so the frequencies match the
 * costing job's. */
typedef struct {
    int dom;
    int scheme;
    int win_scheme[4];      /* frame winners, stream order */
    int win_quant[4];       /* v19 quant index winners */
    int local_scheme[4];    /* this transform's winners */
    int local_quant[4];
    int eg_delta[4];
    int want;               /* v0.27: -1 both, 0 old, 1 new */
    const uint16_t *freq_used;
    uint16_t *freq_new;
    const uint32_t *pool_new;
    uint8_t *scheme_scratch;
    int uni;                /* v0.41 union histogram layout */
    uint32_t *packed_fc;
    uint32_t *pfc_new;
} pack_job;

static const struct {
    int nf_off, pfc_off, nsyms, stride;
} pack_streams[4] = {
    { NF_FLAG_OFF, PFC_FLAG_OFF, 2, 2 },
    { NF_MAG_OFF, PFC_MAG_OFF, ZVX_MAG_SYMS, 16 },
    { NF_SIGN_OFF, PFC_SIGN_OFF, 2, 2 },
    { NF_TAIL_OFF, PFC_TAIL_OFF, ZVX_TAIL_SYMS, 512 },
};

static void pack_dom_job(void *arg)
{
    pack_job *job = (pack_job *)arg;
    int nctx = job->scheme ? ZVX_NCTX234 : ZVX_NCTX60;
    int c, s2, si;

    for (c = 0; job->want != 1 && c < nctx; c++) {
        const uint16_t *frow =
            job->freq_used + (size_t)c * dom_nsyms(job->dom);
        uint32_t *pfc = job->packed_fc + ((size_t)c << 10);
        uint32_t run = 0;
        for (s2 = 0; s2 < dom_nsyms(job->dom); s2++) {
            uint16_t fv = frow[s2];
            if (fv != 0) {
                pfc[s2] = (uint32_t)fv | (run << 13);
                run += fv;
            }
        }
    }
    for (si = 0; job->want != 0 && si < 4; si++) {
        int sc = job->win_scheme[si];
        int nctx2 = new_streams[si].scheme_nctx[sc];
        int nsyms = pack_streams[si].nsyms;
        const uint16_t *fsrc =
            job->freq_new + pack_streams[si].nf_off;
        if (sc != job->local_scheme[si] ||
            job->win_quant[si] != job->local_quant[si] ||
            job->eg_delta[si] != 0) {
            /* Frame winner != local winner: re-derive. */
            uint32_t *dcounts = (uint32_t *)job->scheme_scratch;
            const uint32_t *scheme_counts[9];
            uint16_t *dfreq = (uint16_t *)(job->scheme_scratch +
                                           DERIVE_SCRATCH_U32 *
                                               sizeof(uint32_t));
            int qshift = stream_quant_shift[si][job->win_quant[si]];
            derive_all_schemes(si, job->pool_new, dcounts, sc,
                               scheme_counts, job->uni);
            if (exact_cost_counts(scheme_counts[sc], nctx2,
                                  nsyms, nsyms,
                                  cost_bits, dfreq, NULL, NULL,
                                  NULL, NULL,
                                  new_streams[si].kind,
                                  new_streams[si].eg_order -
                                      qshift + job->eg_delta[si],
                                  new_streams[si].count_order,
                                  qshift, NULL, NULL) == UINT64_MAX)
                memset(dfreq, 0,
                       (size_t)nctx2 * nsyms * sizeof(uint16_t));
            /* Keep the frame winner's frequencies for the
             * assembly table write. */
            memcpy(job->freq_new + pack_streams[si].nf_off,
                   dfreq,
                   (size_t)nctx2 * nsyms * sizeof(uint16_t));
            fsrc = job->freq_new + pack_streams[si].nf_off;
        }
        for (c = 0; c < nctx2; c++) {
            const uint16_t *frow = fsrc + (size_t)c * nsyms;
            uint32_t *pfc = job->pfc_new +
                            pack_streams[si].pfc_off +
                            (size_t)c * pack_streams[si].stride;
            uint32_t run = 0;
            for (s2 = 0; s2 < nsyms; s2++) {
                uint16_t fv = frow[s2];
                if (fv != 0) {
                    pfc[s2] = (uint32_t)fv | (run << 13);
                    run += fv;
                }
            }
        }
    }
}

/* One row band of the whole-frame YCoCg conversion for the
 * mode decision. */
typedef struct {
    const uint8_t *rgb;
    int16_t *tframe;
    uint32_t w, y0, y1;
} tframe_job;

static void tframe_band_job(void *arg)
{
    tframe_job *job = (tframe_job *)arg;
    size_t i, begin = (size_t)job->y0 * job->w;
    size_t end = (size_t)job->y1 * job->w;
#if ZVX_HAVE_AVX2_RT
    if (zvx_cpu_avx2() && job->w >= 8) {
        uint32_t y;
        for (y = job->y0; y < job->y1; y++) {
            const uint8_t *cp =
                job->rgb + (size_t)y * job->w * 3;
            int16_t *op = job->tframe + (size_t)y * job->w * 3;
            uint32_t x = 0;
            for (; x + 8 <= job->w; x += 8) {
                transform8_avx2(cp, DOM_YCOCG, op);
                cp += 24;
                op += 24;
            }
            for (; x < job->w; x++) {
                int yy, co, cg;
                ycocg_forward_i(cp[0], cp[1], cp[2], &yy, &co,
                                &cg);
                op[0] = (int16_t)yy;
                op[1] = (int16_t)co;
                op[2] = (int16_t)cg;
                cp += 3;
                op += 3;
            }
        }
        return;
    }
#endif
    for (i = begin; i < end; i++) {
        int y, co, cg;
        ycocg_forward_i(job->rgb[i * 3], job->rgb[i * 3 + 1],
                        job->rgb[i * 3 + 2], &y, &co, &cg);
        job->tframe[i * 3] = (int16_t)y;
        job->tframe[i * 3 + 1] = (int16_t)co;
        job->tframe[i * 3 + 2] = (int16_t)cg;
    }
}

/* One block's mode decision: intra vs inter, writing its own
 * modes/mvs entries. Shared by the serial and threaded paths.
 * v0.15: decided by entropy-approx cost in both colour
 * domains (block_cost_intra_y/rgb, block_cost_inter), not SAD.
 * tframe is the current frame in YCoCg, or NULL on allocation
 * failure, which falls back to the v8 SAD decision. */
/* Entry aligned(64) (v0.24), as tile_residuals/decode
 * already were: the inlined motion search + entropy
 * costing loop is layout-sensitive. No semantic effect. */
static void ZVX_ALIGNED64 mode_decide_block(const uint8_t *rgb, const uint8_t *ref,
                              const int16_t *tframe,
                              uint8_t *modes, int16_t *mvs,
                              uint32_t w, uint32_t h, uint32_t bw,
                              size_t blk)
{
    uint32_t bx = (uint32_t)(blk % bw);
    uint32_t by = (uint32_t)(blk / bw);
    uint32_t tx0 = (bx * BLOCK_SIZE / TILE_SIZE) * TILE_SIZE;
    uint32_t ty0 = (by * BLOCK_SIZE / TILE_SIZE) * TILE_SIZE;
    uint32_t tw = w - tx0 < TILE_SIZE ? w - tx0 : TILE_SIZE;
    uint32_t th = h - ty0 < TILE_SIZE ? h - ty0 : TILE_SIZE;
    int mx, my;

    modes[blk] = 0;
    mvs[blk * 2] = 0;
    mvs[blk * 2 + 1] = 0;

    if (tframe == NULL) {
        /* Allocation failure fallback: the v8 SAD decision. */
        uint32_t sad_inter = motion_search(rgb, ref, w, h, bx, by,
                                           &mx, &my);
        uint32_t sad_intra = block_sad_intra(rgb, w, h, bx, by,
                                             tx0, ty0, tw, th,
                                             sad_inter);
        if (sad_inter < sad_intra) {
            modes[blk] = 1;
            mvs[blk * 2] = (int16_t)mx;
            mvs[blk * 2 + 1] = (int16_t)my;
        }
        return;
    }

    /* Entropy decision (v0.15), exact reorder (v018-speed
     * prototype, with the skip rule and strict comparison
     * preserved exactly): cost the YCoCg intra domain only
     * first. If it is under the skip threshold the v10
     * decision (skip when min(RGB, YCoCg) <= ENT_SKIP_COST)
     * is intra. Otherwise search and cost inter against the
     * YCoCg cost: block_cost_inter is exact against its
     * limit, so if inter cannot beat YCoCg it cannot beat
     * min(RGB, YCoCg) either and the RGB intra cost is
     * skipped entirely. Only when inter beats YCoCg is RGB
     * costed, aborting above both the skip threshold and
     * the reported inter cost + lambda: past that abort the
     * block is inter for certain (RGB > skip, and RGB >
     * reported + lambda >= true inter + lambda). Below the
     * abort the RGB cost is exact; if it is at or under the
     * skip threshold the decision is intra, else the exact
     * inter min over both domains decides (rare branch --
     * block_cost_inter may overstate the true min when its
     * first domain finishes under the limit). Every outcome
     * equals costing both intra domains up front. */
    {
        uint32_t x0 = bx * BLOCK_SIZE, y0 = by * BLOCK_SIZE;
        uint32_t x1 = x0 + BLOCK_SIZE < w ? x0 + BLOCK_SIZE : w;
        uint32_t y1 = y0 + BLOCK_SIZE < ty0 + th
                          ? y0 + BLOCK_SIZE
                          : ty0 + th;
        uint32_t cost_y = block_cost_intra_y(tframe, w, x0, x1,
                                             y0, y1, tx0, ty0,
                                             UINT32_MAX);
        /* v22 mode-decision calibration (v042-size-b,
         * encoder-only): intra costs x1.025, inter x1.20,
         * lambda 20480. */
        cost_y = (uint32_t)((uint64_t)cost_y * 1025u / 1000u);
        uint32_t cost_inter, cost_rgb, rgb_limit;
        (void)tw;
        if (cost_y <= ENT_SKIP_COST)
            return;
        if (cost_y <= ENT_INTER_LAMBDA)
            return; /* inter + lambda >= lambda >= cost_y: intra
                     * wins regardless; also keeps the subtraction
                     * below from wrapping (v0.34 review) */
        (void)motion_search(rgb, ref, w, h, bx, by, &mx, &my);
        cost_inter = block_cost_inter(
            rgb, tframe, ref, w, h, bx, by, mx, my,
            cost_y - ENT_INTER_LAMBDA);
        cost_inter =
            (uint32_t)((uint64_t)cost_inter * 1200u / 1000u);
        if (cost_inter + ENT_INTER_LAMBDA >= cost_y)
            return; /* intra: min(RGB,Y) <= Y <= inter+lambda */
        rgb_limit = cost_inter + ENT_INTER_LAMBDA + 1;
        if (rgb_limit < ENT_SKIP_COST + 1)
            rgb_limit = ENT_SKIP_COST + 1;
        cost_rgb = block_cost_intra_rgb(rgb, w, x0, x1, y0, y1,
                                        tx0, ty0, rgb_limit);
        if (cost_rgb < rgb_limit)
            cost_rgb =
                (uint32_t)((uint64_t)cost_rgb * 1025u / 1000u);
        if (cost_rgb >= rgb_limit) {
            modes[blk] = 1;
            mvs[blk * 2] = (int16_t)mx;
            mvs[blk * 2 + 1] = (int16_t)my;
        } else if (cost_rgb > ENT_SKIP_COST) {
            uint32_t exact_inter = block_cost_inter_domain(
                rgb, tframe, ref, w, h, x0, x1, y0, y1, mx, my,
                0, UINT32_MAX);
            uint32_t other = block_cost_inter_domain(
                rgb, tframe, ref, w, h, x0, x1, y0, y1, mx, my,
                1, exact_inter);
            if (other < exact_inter)
                exact_inter = other;
            exact_inter = (uint32_t)((uint64_t)exact_inter *
                                     1200u / 1000u);
            if (exact_inter + ENT_INTER_LAMBDA < cost_rgb) {
                modes[blk] = 1;
                mvs[blk * 2] = (int16_t)mx;
                mvs[blk * 2 + 1] = (int16_t)my;
            }
        }
    }
}

typedef struct {
    const uint8_t *rgb;
    const uint8_t *ref;
    const int16_t *tframe;
    uint8_t *modes;
    int16_t *mvs;
    uint32_t w, h, bw;
    size_t count;
    _Atomic size_t next;
} mode_thread_arg;

/* Dynamic block grab + calling thread works (v0.45
 * speed, as parallel_jobs): blocks write disjoint
 * modes/mvs entries, so order does not affect bytes. */
static void mode_run(mode_thread_arg *a)
{
    size_t i;
    while ((i = atomic_fetch_add_explicit(
                &a->next, 1, memory_order_relaxed)) <
           a->count)
        mode_decide_block(a->rgb, a->ref, a->tframe,
                          a->modes, a->mvs, a->w, a->h,
                          a->bw, i);
}

static void *mode_thread(void *arg)
{
    mode_run((mode_thread_arg *)arg);
    return NULL;
}

/* Run the mode decision over all blocks, threaded when useful. */
static void mode_decision(const uint8_t *rgb, const uint8_t *ref,
                          const int16_t *tframe,
                          uint8_t *modes, int16_t *mvs,
                          uint32_t w, uint32_t h, uint32_t bw,
                          size_t nblocks)
{
    long max_threads = thread_count();
    size_t t, i;

    if (nblocks <= 1 || max_threads <= 1) {
        for (i = 0; i < nblocks; i++)
            mode_decide_block(rgb, ref, tframe, modes, mvs, w, h,
                          bw, i);
        return;
    }

    t = nblocks < (size_t)max_threads ? nblocks : (size_t)max_threads;
    {
        pthread_t threads[64];
        mode_thread_arg arg;
        int alive[64] = { 0 };
        arg.rgb = rgb;
        arg.ref = ref;
        arg.tframe = tframe;
        arg.modes = modes;
        arg.mvs = mvs;
        arg.w = w;
        arg.h = h;
        arg.bw = bw;
        arg.count = nblocks;
        atomic_init(&arg.next, 0);
        for (i = 0; i + 1 < t; i++) {
            if (pthread_create(&threads[i], NULL, mode_thread,
                               &arg) == 0)
                alive[i] = 1;
        }
        mode_run(&arg);
        for (i = 0; i + 1 < t; i++)
            if (alive[i])
                pthread_join(threads[i], NULL);
    }
}

/* ------------------------------------------------------------------ */
/* Frame encode / decode.                                             */
/*                                                                    */
/* Scratch reuse (v0.20): the big per-frame/per-tile buffers       */
/* (packed symbols, histograms, pooled tables, tile scratch,       */
/* decode tables, trec) used to be malloc/calloc'd and freed       */
/* every frame -- several MB of fresh mmap pages per frame,       */
/* paid for in minor faults and kernel zeroing. They now live      */
/* in a frame arena: a set of grow-only buffers retained in        */
/* thread-local storage of the calling thread and reused           */
/* across frames. Tile workers only receive pointers into the      */
/* arena, so no worker thread owns (or leaks) scratch.             */
/*                                                                    */
/* Safety rules:                                                     */
/* - A busy flag per direction makes the arena non-reentrant:      */
/*   a nested encode (or decode) on the same thread, and any       */
/*   frame over ARENA_MAX_PIXELS, falls back to a stack-local      */
/*   arena whose buffers are malloc'd and freed exactly as         */
/*   before, bounding retained memory. Buffers only grow, so      */
/*   the retained worst case sums per-buffer maxima that can      */
/*   come from different at-cap geometries (e.g. the 32-tile      */
/*   histogram slots of a 16384x128 frame): roughly 95 MB         */
/*   encode / 25 MB decode; a 720p-only thread retains roughly    */
/*   38/17 MB. Concurrent calls on different threads each have    */
/*   their own arena.                                               */
/* - Buffers only grow (free + malloc when a bigger frame          */
/*   arrives); a failed grow leaves the slot empty and the          */
/*   caller takes its existing OOM path. A cached arena is         */
/*   retained for the life of its thread and freed by a            */
/*   pthread-key destructor at thread exit -- the usual            */
/*   scratch-cache tradeoff, bounded by the pixel cap.              */
/* - Every buffer is fully rewritten or explicitly memset          */
/*   where it is read, exactly where calloc/zeroing mattered        */
/*   before, with two argued exceptions: packed_fc / fc            */
/*   entries for absent symbols keep stale values, but encode       */
/*   only reads entries for symbols it emitted (present by          */
/*   construction, freq > 0) and decode only reads fc for the       */
/*   symbol stab produced (present, or symbol 0 of an empty          */
/*   context whose fc entry is explicitly zeroed).                  */
/* ------------------------------------------------------------------ */

#define ARENA_MAX_PIXELS 2097152u /* 2048x1024 */

typedef struct {
    void *p;
    size_t cap;
} scratch_buf;

static void *scratch_get(scratch_buf *b, size_t need)
{
    if (b->cap < need) {
        free(b->p);
        b->p = malloc(need);
        b->cap = b->p != NULL ? need : 0;
    }
    return b->p;
}

typedef struct {
    int busy;
    scratch_buf tframe, modes, mvs, jobs, scratch, packed,
        aux, feat, tmp, counts, newcounts, counts60_tile;
    scratch_buf counts60[ZVX_NDOM];
    scratch_buf pool[ZVX_NDOM], freq[ZVX_NDOM],
        freq60[ZVX_NDOM], pfc[ZVX_NDOM];
    scratch_buf pool_new[ZVX_NDOM], freq_new[ZVX_NDOM],
        scheme_scratch[ZVX_NDOM], pfc_new[ZVX_NDOM];
    scratch_buf scheme_scratch_stream[ZVX_NDOM][4];
} enc_arena;

typedef struct {
    int busy;
    scratch_buf modes, mvs, jobs, trec;
    scratch_buf stab[ZVX_NDOM], fc[ZVX_NDOM];
    /* New-mode decode tables: bin_f0 holds the flag then
     * sign symbol-0 frequencies (0xffff = empty context);
     * tail_stab/tail_fc are the tail contexts (stab filled
     * only in ambiguous coarse buckets, v0.32);
     * mag_coarse/mag_fc_c are the magnitude coarse bucket
     * map + stride-16 fc (no magnitude stab at all since
     * v0.32: ambiguous buckets resolve by cumulative
     * search over the fc row). old_coarse is the old-mode
     * coarse bucket map (stab/fc then hold only the
     * ambiguous-bucket fallback / packed freqs). */
    scratch_buf bin_f0[ZVX_NDOM], tail_stab[ZVX_NDOM],
        tail_fc[ZVX_NDOM];
    scratch_buf mag_coarse[ZVX_NDOM], mag_fc_c[ZVX_NDOM],
        tail_coarse[ZVX_NDOM], old_coarse[ZVX_NDOM];
} dec_arena;

static void enc_arena_free(enc_arena *a)
{
    int dom;
    free(a->tframe.p);
    free(a->modes.p);
    free(a->mvs.p);
    free(a->jobs.p);
    free(a->scratch.p);
    free(a->packed.p);
    free(a->aux.p);
    free(a->feat.p);
    free(a->tmp.p);
    free(a->counts.p);
    free(a->newcounts.p);
    free(a->counts60_tile.p);
    for (dom = 0; dom < ZVX_NDOM; dom++)
        free(a->counts60[dom].p);
    for (dom = 0; dom < ZVX_NDOM; dom++) {
        free(a->pool[dom].p);
        free(a->freq[dom].p);
        free(a->freq60[dom].p);
        free(a->pfc[dom].p);
        free(a->pool_new[dom].p);
        free(a->freq_new[dom].p);
        free(a->scheme_scratch[dom].p);
        free(a->pfc_new[dom].p);
        {
            int si;
            for (si = 0; si < 4; si++)
                free(a->scheme_scratch_stream[dom][si].p);
        }
    }
}

static void dec_arena_free(dec_arena *a)
{
    int dom;
    free(a->modes.p);
    free(a->mvs.p);
    free(a->jobs.p);
    free(a->trec.p);
    for (dom = 0; dom < ZVX_NDOM; dom++) {
        free(a->stab[dom].p);
        free(a->fc[dom].p);
        free(a->bin_f0[dom].p);
        free(a->tail_stab[dom].p);
        free(a->tail_fc[dom].p);
        free(a->mag_coarse[dom].p);
        free(a->mag_fc_c[dom].p);
        free(a->tail_coarse[dom].p);
        free(a->old_coarse[dom].p);
    }
}

/* The cached arenas live in pthread keys with destructors
 * (not plain _Thread_local) so a thread that encoded or
 * decoded and then exits frees its arena instead of leaking
 * it -- thread pools that churn threads would otherwise leak
 * one arena per thread. The destructor runs at thread exit;
 * busy can only be set while that thread is inside a frame
 * call, so it never fires mid-frame. */
static pthread_key_t enc_arena_key;
static int enc_arena_key_ok;
static pthread_once_t enc_arena_once = PTHREAD_ONCE_INIT;
static pthread_key_t dec_arena_key;
static int dec_arena_key_ok;
static pthread_once_t dec_arena_once = PTHREAD_ONCE_INIT;

static void enc_arena_dtor(void *p)
{
    enc_arena_free((enc_arena *)p);
    free(p);
}

static void dec_arena_dtor(void *p)
{
    dec_arena_free((dec_arena *)p);
    free(p);
}

static void enc_arena_key_init(void)
{
    enc_arena_key_ok =
        pthread_key_create(&enc_arena_key, enc_arena_dtor) == 0;
}

static void dec_arena_key_init(void)
{
    dec_arena_key_ok =
        pthread_key_create(&dec_arena_key, dec_arena_dtor) == 0;
}

/* This thread's cached arena, created on first use; NULL on
 * allocation failure (caller falls back to a local arena). */
static enc_arena *enc_arena_cached(void)
{
    enc_arena *a;
    pthread_once(&enc_arena_once, enc_arena_key_init);
    if (!enc_arena_key_ok)
        return NULL; /* caller uses a local arena */
    a = (enc_arena *)pthread_getspecific(enc_arena_key);
    if (a == NULL) {
        a = (enc_arena *)calloc(1, sizeof(enc_arena));
        if (a != NULL &&
            pthread_setspecific(enc_arena_key, a) != 0) {
            free(a);
            a = NULL;
        }
    }
    return a;
}

static dec_arena *dec_arena_cached(void)
{
    dec_arena *a;
    pthread_once(&dec_arena_once, dec_arena_key_init);
    if (!dec_arena_key_ok)
        return NULL; /* caller uses a local arena */
    a = (dec_arena *)pthread_getspecific(dec_arena_key);
    if (a == NULL) {
        a = (dec_arena *)calloc(1, sizeof(dec_arena));
        if (a != NULL &&
            pthread_setspecific(dec_arena_key, a) != 0) {
            free(a);
            a = NULL;
        }
    }
    return a;
}

/* Cost table and context map, built once (v0.20: was 4096
 * log2 evaluations per encoded frame). Values identical. */
static pthread_once_t tables_once = PTHREAD_ONCE_INIT;

static void tables_init(void)
{
    int f;
    {
        int c0, c1;
        for (c1 = 0; c1 <= 63; c1++)
            for (c0 = 0; c0 <= 63; c0++)
                sad_prob_tab[c0 | (c1 << 6)] = (uint16_t)(
                    4096u - (((2u * (uint32_t)c1 + 1u) *
                              sad_inv[c0 + c1 + 1]) >> 7));
    }
    for (f = 0; f <= 4098; f++)
        fad_inv[f] = f < 2 ? 262144u
                           : (262144u + (uint32_t)f - 1u) /
                                 (uint32_t)f;
    /* bits[f] = round((12 - log2 f) * 65536). */
    cost_bits[0] = 0;
    for (f = 1; f <= 4096; f++)
        cost_bits[f] =
            (uint32_t)llround((12.0 - log2((double)f)) *
                              (double)COST_SCALE);
    build_ctx234_to_60(ctxmap234);
    {
        int qs;
        for (qs = 0; qs < 8; qs++)
            for (f = 1; (f + 1) << qs <= 4096; f++)
                cost_dbits[qs][f] =
                    (int32_t)cost_bits[f << qs] -
                    (int32_t)cost_bits[(f + 1) << qs];
    }

    for (f = 0; f <= 4096; f++) {
        eg2_tab[f] = (uint8_t)eg2_bits((uint32_t)f);
        eg3_tab[f] = (uint8_t)egk_bits((uint32_t)f, 3);
        eg4_tab[f] = (uint8_t)egk_bits((uint32_t)f, 4);
        eg8_tab[f] = (uint8_t)egk_bits((uint32_t)f, 8);
        eg6_tab[f] = (uint8_t)egk_bits((uint32_t)f, 6);
        eg1_tab[f] = (uint8_t)egk_bits((uint32_t)f, 1);
        eg5_tab[f] = (uint8_t)egk_bits((uint32_t)f, 5);
        eg7_tab[f] = (uint8_t)egk_bits((uint32_t)f, 7);
        eg9_tab[f] = (uint8_t)egk_bits((uint32_t)f, 9);
        eg0_tab[f] = (uint8_t)egk_bits((uint32_t)f, 0);
        eg10_tab[f] = (uint8_t)egk_bits((uint32_t)f, 10);
        bin_tb16_tab[f] = (uint8_t)bin_table_bits(f);
    }
    for (f = 0; f < 378; f++) {
        mag3_tab[f] = (uint16_t)(mag_s0_tab[f] * 15);
        mag4_tab[f] = (uint16_t)(mag_s0_tab[f] * 21);
        mag6_tab[f] = (uint16_t)(mag_s0_tab[f] * 35);
    }
    for (f = 0; f < 3240; f++) {
        sign3_tab[f] =
            (uint16_t)((f / 12) * 9 + ((f % 12) / 4) * 3);
        sign4_tab[f] = (uint16_t)((f / 12) * 9);
        sign5_tab[f] =
            (uint16_t)((f / 12) * 18 + ((f % 4) == 3));
        sign6_tab[f] =
            (uint16_t)((f / 12) * 36 + ((f % 4) == 3) * 2);
        sign7_tab[f] = (uint16_t)((f / 12) * 18);
    }
    for (f = 1; f < 4096; f++)
        bin_tb_tab[f] =
            (uint8_t)(1 + (2 + eg2_tab[4095 - f] +
                           eg2_tab[f - 1] + 7) /
                              8);
}

/* Entropy-mode policy (v0.27, ZVX_ENT_POLICY): check16
 * (default) reuses the previous exact frame's winner on
 * non-keyframes, histogramming/costing only that mode, plus
 * a 1/16-sampled histogram of the other mode whose scaled
 * estimate triggers an exact redo of the frame when it
 * comes within ZVX_ENT_CHECK_PCT percent (default 2) of the
 * hinted mode's exact total, plus an exact backstop every
 * 16 frames. exact exact-costs both modes every frame as
 * in v0.26; hint/hint8/hint16/check are the measured
 * variants kept for comparison. Keyframes and the first
 * frame always exact-cost. */
enum {
    ENT_POL_EXACT, ENT_POL_HINT, ENT_POL_HINT8, ENT_POL_HINT16,
    ENT_POL_CHECK, ENT_POL_CHECK16
};

static int ent_policy(void)
{
    const char *e = getenv("ZVX_ENT_POLICY");
    if (e == NULL)
        return ENT_POL_CHECK16;
    if (strcmp(e, "exact") == 0)
        return ENT_POL_EXACT;
    if (strcmp(e, "hint") == 0)
        return ENT_POL_HINT;
    if (strcmp(e, "hint8") == 0)
        return ENT_POL_HINT8;
    if (strcmp(e, "hint16") == 0)
        return ENT_POL_HINT16;
    if (strcmp(e, "check") == 0)
        return ENT_POL_CHECK;
    if (strcmp(e, "check16") == 0)
        return ENT_POL_CHECK16;
    return ENT_POL_CHECK16;
}

/* Transform policy (v0.28, ZVX_TPOLICY): auto (default)
 * decides per frame from the aggregated phase-A1 gate
 * estimates -- forced Ylift on every coded tile when
 * sum_tiles est[DOM_YLIFT] <
 * sum_tiles est[gate4 winner] * (1 - TPOLICY_MARGIN),
 * else the v13 per-tile gate4. gate/ylift force one
 * policy (kept for measurement, like the ZVX_ENT_POLICY
 * variants). A per-tile five-candidate gate is
 * deliberately not an option: it measured +0.499% on
 * bench footage because per-tile picks split across
 * pooled table sets, while forced Ylift measured -0.557%
 * there and the gate4 picks win by a wide exact margin on
 * pan/ball/demo (+85..106% forced Ylift).
 *
 * The margin is negative because the sampled estimate is
 * biased against Ylift on textured content: it is a
 * per-channel/kind histogram entropy plus a distinct
 * penalty, so it cannot see the context-model gains the
 * exact coder gets from Ylift's channels. Measured
 * est[YLIFT]/est[gate4 winner] per frame: footage
 * 1.0016..1.0056 (mean 1.0038) while exact forced Ylift
 * wins every frame, aggregate exact ratio 0.9944 (bias
 * ~0.94%); noise 1.0218..1.0299 (exact identical either
 * way, raw fallback); ball/demo >= 1.274, pan >= 1.417.
 * TPOLICY_MARGIN -0.010 puts the threshold ratio at
 * 1.010 -- the mean-bias exact crossover -- 0.44 points
 * above the worst footage frame and 1.18 points below
 * the closest other clip (noise), so a frame only takes
 * Ylift when the bias-corrected estimate says it wins.
 * Auto-Ylift additionally requires sum_gate >=
 * TPOLICY_MIN_EST estimated bytes: on tiny or near-static
 * frames the estimate is dominated by the distinct
 * penalty, the ratio sits near 1.0 whatever the exact
 * costs, and the negative margin would flip frames where
 * exact Ylift is far worse (independent review: 64x48
 * static gradient predicted frames +158%). Footage frames
 * estimate ~870 KB, so the floor does not disturb real
 * textured content. */
#define TPOLICY_MARGIN (-0.010)
#define TPOLICY_MIN_EST 8192.0
enum { TPOL_AUTO = -1, TPOL_GATE = 0, TPOL_YLIFT = 1 };

static int tpolicy_env(void)
{
    const char *e = getenv("ZVX_TPOLICY");
    if (e == NULL)
        return TPOL_AUTO;
    if (strcmp(e, "gate") == 0)
        return TPOL_GATE;
    if (strcmp(e, "ylift") == 0)
        return TPOL_YLIFT;
    return TPOL_AUTO;
}

/* Histogram pooling chunk (v0.35 encode speed): sums one
 * range of one transform's pool over its tiles; the first
 * tile is memcpy'd rather than memset+add, and ranges run
 * in parallel. Integer sums are order-independent, so the
 * pooled counts are identical at any thread count. */
typedef struct {
    tile_enc_job *jobs;
    size_t ntiles;
    int dom, which; /* 0 = old counts, 1 = new counts */
    uint32_t *dst;
    size_t begin, end;
} pool_chunk_job;

#if ZVX_HAVE_AVX2_RT
static __attribute__((target("avx2"))) void
pool_add_avx2(uint32_t *dst, const uint32_t *src,
              size_t begin, size_t end)
{
    size_t i = begin;
    for (; i + 16 <= end; i += 16) {
        _mm256_storeu_si256(
            (__m256i *)(dst + i),
            _mm256_add_epi32(
                _mm256_loadu_si256(
                    (const __m256i *)(dst + i)),
                _mm256_loadu_si256(
                    (const __m256i *)(src + i))));
        _mm256_storeu_si256(
            (__m256i *)(dst + i + 8),
            _mm256_add_epi32(
                _mm256_loadu_si256(
                    (const __m256i *)(dst + i + 8)),
                _mm256_loadu_si256(
                    (const __m256i *)(src + i + 8))));
    }
    for (; i < end; i++)
        dst[i] += src[i];
}
#endif

static void pool_chunk(void *arg)
{
    pool_chunk_job *pj = (pool_chunk_job *)arg;
    size_t t, i;
    int first = 1;
    for (t = 0; t < pj->ntiles; t++) {
        const uint32_t *src;
        if (pj->jobs[t].dom != pj->dom)
            continue;
        src = pj->which ? pj->jobs[t].newcounts
                        : pj->jobs[t].counts;
        if (first) {
            memcpy(pj->dst + pj->begin, src + pj->begin,
                   (pj->end - pj->begin) * sizeof(uint32_t));
            first = 0;
        } else {
#if ZVX_HAVE_AVX2_RT
            if (zvx_cpu_avx2()) {
                /* AVX2 histogram add (v0.45 encode speed):
                 * the pooled counts are exact integer sums
                 * either way. */
                pool_add_avx2(pj->dst, src, pj->begin,
                              pj->end);
                continue;
            }
#endif
            for (i = pj->begin; i < pj->end; i++)
                pj->dst[i] += src[i];
        }
    }
}

size_t zvx_codec23_encode_frame_hint(const uint8_t *rgb,
                                     const uint8_t *ref,
                                     int keyframe, uint32_t w,
                                     uint32_t h, uint8_t *out,
                                     size_t out_cap,
                                     zvx_codec23_ent_state *state)
{
    int predicted, scheme = 0, dom, ent_mode = 0;
    int win_scheme[4] = { 0, 0, 0, 0 };
    int win_quant[4] = { 0, 0, 0, 0 };
    int old_quant = 0; /* v20 old-mode quant index */
    int old_eg = 0;    /* v22 old-mode EG delta */
    int eg_delta[4] = { 0, 0, 0, 0 }; /* v22 new EG */
    int force_scheme[4] = { -1, -1, -1, -1 };
    uint32_t bw, bh, nblocks;
    uint8_t *modes = NULL;
    int16_t *mvs = NULL;
    size_t pos = 0, need, ntiles, t;
    uint32_t ty, tx;
    tile_enc_job *jobs = NULL;
    uint32_t *pool[ZVX_NDOM] = { NULL, NULL, NULL, NULL, NULL };
    uint16_t *freq[ZVX_NDOM] = { NULL, NULL, NULL, NULL, NULL };
    uint16_t *freq60[ZVX_NDOM] = { NULL, NULL, NULL, NULL, NULL };
    uint16_t *freq_used[ZVX_NDOM] = { NULL, NULL, NULL, NULL, NULL };
    uint32_t *packed_fc[ZVX_NDOM] = { NULL, NULL, NULL, NULL, NULL };
    uint32_t *pool_new[ZVX_NDOM] = { NULL, NULL, NULL, NULL, NULL };
    uint16_t *freq_new[ZVX_NDOM] = { NULL, NULL, NULL, NULL, NULL };
    uint8_t *scheme_scratch[ZVX_NDOM] = { NULL, NULL, NULL,
                                          NULL, NULL };
    uint32_t *pfc_new[ZVX_NDOM] = { NULL, NULL, NULL, NULL, NULL };
    uint64_t table_old[ZVX_NDOM] = { 0, 0, 0, 0, 0 };
    uint64_t table_new[ZVX_NDOM] = { 0, 0, 0, 0, 0 };
    int present[ZVX_NDOM] = { 0, 0, 0, 0, 0 };
    size_t result = 0;
    int want = -1, check = 0, policy = ent_policy();
    int tpolicy = TPOL_GATE, tpolicy_decided = 0;
    uint8_t *mode_scratch = NULL, *mode_same_of = NULL;
    int edge_variant = 1;
    int sign_adaptive = 0; /* codec24 adaptive sign frame */
    int flag_adaptive = 0; /* codec25 adaptive flag frame */
    int b01_on = 0; /* v22 RGB branch-0/1 term (ext bit 5) */
    size_t mode_coded_len = 0, mode_raw_len = 0;
    int mode_variant = 0;
    enc_arena local_arena;
    enc_arena *arena;
    int arena_cached = 0;

    if (rgb == NULL || out == NULL || !dims_valid(w, h))
        return 0;
    need = zvx_codec23_max_size(w, h);
    if (need == 0 || out_cap < need)
        return 0;

    memset(&local_arena, 0, sizeof(local_arena));
    arena = &local_arena;
    if ((size_t)w * h <= ARENA_MAX_PIXELS) {
        enc_arena *cached = enc_arena_cached();
        if (cached != NULL && !cached->busy) {
            arena = cached;
            arena->busy = 1;
            arena_cached = 1;
        }
    }
    pthread_once(&tables_once, tables_init);

    predicted = (!keyframe && ref != NULL);
    if (policy != ENT_POL_EXACT && state != NULL &&
             state->mode >= 0 && keyframe == 0 &&
             (policy == ENT_POL_HINT || policy == ENT_POL_CHECK ||
              state->since_exact + 1 <
                  (policy == ENT_POL_HINT8 ? 8 : 16))) {
        want = state->mode;
        check = policy == ENT_POL_CHECK ||
                policy == ENT_POL_CHECK16;
    }
    {
        /* ZVX_SCHEME=f,s,m,t forces the new-mode stream
         * schemes (flag, sign, mag, tail) for measurement,
         * like the ZVX_ENT_POLICY variants. */
        const char *se = getenv("ZVX_SCHEME");
        if (se != NULL) {
            int f, sg, m, t2;
            if (sscanf(se, "%d,%d,%d,%d", &f, &sg, &m, &t2) == 4 &&
                f >= 0 && f <= 7 && sg >= 0 && sg <= 8 &&
                m >= 0 && m <= 7 && t2 >= 0 && t2 <= 5) {
                force_scheme[0] = f;
                force_scheme[1] = m;
                force_scheme[2] = sg;
                force_scheme[3] = t2;
            }
        }
    }
    bw = (w + BLOCK_SIZE - 1) / BLOCK_SIZE;
    bh = (h + BLOCK_SIZE - 1) / BLOCK_SIZE;
    nblocks = bw * bh;
    ntiles = (size_t)tile_cols(w) * tile_rows(h);

    const int16_t *gate_tframe = NULL;
    if (predicted) {
        int16_t *tframe = (int16_t *)scratch_get(
            &arena->tframe, (size_t)w * h * 3 * sizeof(int16_t));
        modes = (uint8_t *)scratch_get(&arena->modes, nblocks);
        mvs = (int16_t *)scratch_get(
            &arena->mvs, (size_t)nblocks * 2 * sizeof(int16_t));
        if (modes == NULL || mvs == NULL)
            goto done;
        if (tframe != NULL) {
            /* Whole frame in YCoCg for the entropy mode
             * decision (read-only, shared by mode threads).
             * On allocation failure tframe stays NULL and the
             * decision falls back to SAD. Row bands in
             * parallel on large frames; each band writes its
             * own rows, so the result is thread-count
             * independent. */
            if ((size_t)w * h >= 262144 && h > 1) {
                tframe_job tjobs[16];
                uint32_t nb = h < 16 ? h : 16, bi;
                for (bi = 0; bi < nb; bi++) {
                    tjobs[bi].rgb = rgb;
                    tjobs[bi].tframe = tframe;
                    tjobs[bi].w = w;
                    tjobs[bi].y0 = (uint32_t)((uint64_t)h * bi /
                                              nb);
                    tjobs[bi].y1 =
                        (uint32_t)((uint64_t)h * (bi + 1) / nb);
                }
                parallel_jobs(tjobs, sizeof(tframe_job), nb,
                              tframe_band_job);
            } else {
                tframe_job tjob = { rgb, tframe, w, 0, h };
                tframe_band_job(&tjob);
            }
        }
        gate_tframe = tframe;
        mode_decision(rgb, ref, tframe, modes, mvs, w, h, bw,
                      nblocks);
        /* Keyframe flip (v20, encoder-only): a predicted
         * frame with at most two inter blocks pays the whole
         * mode/MV section (~180 B on footage, whose frames
         * are all-intra but one 1-inter frame) for those
         * blocks. When the inter blocks' estimated benefit
         * (mode-decision ent_cost, 1/256-bit units) is under
         * 16 bytes, coding the frame as a keyframe is
         * smaller: the all-intra case is exact (identical
         * tile streams, no mode section), and the benefit
         * guard bounds the loss when an inter block is
         * genuinely valuable (a static noise block copied
         * exactly). The frame flag then says keyframe; the
         * tool marks the container index from the coded
         * flag byte, so seeking stays optimal.
         * ZVX_KF_MAX_INTER overrides the block cap for
         * measurement (-1 disables). */
        {
            const char *ke = getenv("ZVX_KF_MAX_INTER");
            long kf_max = ke != NULL ? atol(ke) : 2;
            size_t bi2, ni = 0;
            uint64_t benefit = 0;
            int flip;
            for (bi2 = 0; bi2 < nblocks; bi2++)
                ni += modes[bi2] != 0;
            flip = kf_max >= 0 && ni <= (size_t)kf_max;
            if (flip && ni > 0) {
                if (tframe == NULL) {
                    flip = 0;
                } else {
                    for (bi2 = 0; bi2 < nblocks; bi2++) {
                        uint32_t bx2, by2, x0, x1, y0, y1;
                        uint32_t tx0, ty0, cy, ci;
                        if (modes[bi2] == 0)
                            continue;
                        bx2 = (uint32_t)(bi2 % bw);
                        by2 = (uint32_t)(bi2 / bw);
                        x0 = bx2 * BLOCK_SIZE;
                        y0 = by2 * BLOCK_SIZE;
                        x1 = x0 + BLOCK_SIZE < w
                                 ? x0 + BLOCK_SIZE : w;
                        y1 = y0 + BLOCK_SIZE < h
                                 ? y0 + BLOCK_SIZE : h;
                        tx0 = (x0 / TILE_SIZE) * TILE_SIZE;
                        ty0 = (y0 / TILE_SIZE) * TILE_SIZE;
                        if (y1 > ty0 + TILE_SIZE)
                            y1 = ty0 + TILE_SIZE;
                        cy = block_cost_intra_y(tframe, w, x0, x1,
                                                y0, y1, tx0, ty0,
                                                UINT32_MAX);
                        ci = block_cost_inter(rgb, tframe, ref,
                                              w, h, bx2, by2,
                                              mvs[bi2 * 2],
                                              mvs[bi2 * 2 + 1],
                                              UINT32_MAX);
                        if (cy > ci)
                            benefit += cy - ci;
                    }
                    flip = benefit <= 32768u;
                }
            }
            if (flip) {
                memset(modes, 0, nblocks);
                predicted = 0;
            }
        }
    }

    /* Phase A jobs and their arena slots. Packed-symbol
     * slots are sized by each tile's own n (the tiles
     * partition the frame, so the slots sum to w*h*3 -- a
     * largest-tile stride would nearly double this on
     * geometries like 513x4088). Scratch slots are
     * 48 + 2*n bytes (even, so the tcur overlay stays
     * int16-aligned; the rANS stream needs 9 + 2*n + 32). */
    {
        uint8_t *scratch;
        uint32_t *packed_all, *aux_all, *tmp_all, *counts_all;
        uint16_t *feat_all;
        uint32_t *newcounts_all, *counts60_all;
        size_t off = 0, poff = 0;

        jobs = (tile_enc_job *)scratch_get(
            &arena->jobs, ntiles * sizeof(tile_enc_job));
        scratch = (uint8_t *)scratch_get(
            &arena->scratch, ntiles * 96 + (size_t)w * h * 3 * 4);
        packed_all = (uint32_t *)scratch_get(
            &arena->packed,
            (size_t)w * h * 3 * sizeof(uint32_t));
        aux_all = (uint32_t *)scratch_get(
            &arena->aux, (size_t)w * h * 3 * sizeof(uint32_t));
        feat_all = (uint16_t *)scratch_get(
            &arena->feat, (size_t)w * h * 3 * sizeof(uint16_t));
        tmp_all = (uint32_t *)scratch_get(
            &arena->tmp, (size_t)w * h * 3 * sizeof(uint32_t));
        counts_all = (uint32_t *)scratch_get(
            &arena->counts, ntiles * (size_t)ZVX_NCTX234 * 1024 *
                                sizeof(uint32_t));
        newcounts_all = (uint32_t *)scratch_get(
            &arena->newcounts,
            ntiles * (size_t)NC_TOTAL * sizeof(uint32_t));
        /* The small-tile costing slot is only needed when
         * some tile is <= 8192 pixels (the corner tile has
         * both minimum dimensions). */
        {
            uint32_t min_tw = w % TILE_SIZE ? w % TILE_SIZE
                                            : TILE_SIZE;
            uint32_t min_th = h % TILE_SIZE ? h % TILE_SIZE
                                            : TILE_SIZE;
            if ((size_t)min_tw * min_th <= 8192)
                counts60_all = (uint32_t *)scratch_get(
                    &arena->counts60_tile,
                    ntiles * (size_t)ZVX_NCTX60 * 1024 *
                        sizeof(uint32_t));
            else
                counts60_all = NULL;
            if (jobs == NULL || scratch == NULL ||
                packed_all == NULL || aux_all == NULL ||
                feat_all == NULL ||
                tmp_all == NULL || counts_all == NULL ||
                newcounts_all == NULL ||
                ((size_t)min_tw * min_th <= 8192 &&
                 counts60_all == NULL))
                goto done;
        }
        memset(jobs, 0, ntiles * sizeof(tile_enc_job));
        t = 0;
        for (ty = 0; ty < tile_rows(h); ty++) {
            for (tx = 0; tx < tile_cols(w); tx++) {
                uint32_t tx0 = tx * TILE_SIZE, ty0 = ty * TILE_SIZE;
                uint32_t tw = w - tx0 < TILE_SIZE ? w - tx0
                                                  : TILE_SIZE;
                uint32_t th = h - ty0 < TILE_SIZE ? h - ty0
                                                  : TILE_SIZE;
                jobs[t].rgb = rgb;
                jobs[t].ref = ref;
                jobs[t].tframe = gate_tframe;
                jobs[t].modes = modes;
                jobs[t].mvs = mvs;
                jobs[t].w = w;
                jobs[t].h = h;
                jobs[t].tx0 = tx0;
                jobs[t].ty0 = ty0;
                jobs[t].tw = tw;
                jobs[t].th = th;
                jobs[t].uni = (size_t)w * h >= 262144;
                jobs[t].bits = cost_bits;
                jobs[t].ctxmap = ctxmap234;
                jobs[t].packed = packed_all + poff;
                jobs[t].aux = aux_all + poff;
                jobs[t].feat = feat_all + poff;
                jobs[t].tmp = tmp_all + poff;
                poff += (size_t)tw * th * 3;
                jobs[t].counts =
                    counts_all +
                    t * ((size_t)ZVX_NCTX234 * 1024);
                jobs[t].newcounts =
                    newcounts_all + t * (size_t)NC_TOTAL;
                jobs[t].counts60 =
                    counts60_all != NULL
                        ? counts60_all +
                              t * ((size_t)ZVX_NCTX60 * 1024)
                        : NULL;
                jobs[t].scratch = scratch + off;
                off += 96 + (size_t)tw * th * 3 * 4;
                t++;
            }
        }
    }
    for (;;) {
    int hist = want < 0 ? 3
               : want == 0 ? (check ? 5 : 1)
                           : (check ? 6 : 2);
    uint64_t qent_sample = 0;
    for (t = 0; t < ntiles; t++) {
        jobs[t].want = want;
        jobs[t].hist = hist;
    }
    if (!tpolicy_decided) {
        /* Phase A1 + per-frame transform policy decision.
         * The gate estimates do not depend on the entropy
         * mode, so this runs once even when the entropy
         * check below redoes the frame exact. Raw-bound
         * tiles (noise) are estimated like any other; the
         * raw fallback in phase B is policy-independent, so
         * the decision can only matter for tiles that code. */
        double sum_gate = 0.0, sum_ylift = 0.0;
        int tp = tpolicy_env();
        parallel_jobs(jobs, sizeof(tile_enc_job), ntiles,
                      tile_phase_a1);
        for (t = 0; t < ntiles; t++) {
            sum_gate += jobs[t].est[jobs[t].gate_top[0]];
            sum_ylift += jobs[t].est[DOM_YLIFT];
        }
        tpolicy = tp != TPOL_AUTO
                      ? tp
                      : (sum_gate >= TPOLICY_MIN_EST &&
                                 sum_ylift <
                                     sum_gate *
                                         (1.0 - TPOLICY_MARGIN)
                             ? TPOL_YLIFT
                             : TPOL_GATE);
        for (t = 0; t < ntiles; t++)
            jobs[t].tpolicy = tpolicy;
        /* v22: enable the RGB branch-0/1 term when the gate
         * estimate is at least 10% of the raw frame bytes
         * (v042-size-b heuristic; texture-like content). */
        b01_on = sum_gate * 100.0 >=
                 10.0 * (double)w * (double)h * 3.0;
        edge_variant = edge_choose(rgb, predicted ? modes : NULL,
                                   w, bw, jobs, ntiles, tpolicy,
                                   b01_on);
        for (t = 0; t < ntiles; t++) {
            jobs[t].edge_variant = edge_variant;
            jobs[t].b01 = b01_on;
        }
        tpolicy_decided = 1;
    }
    parallel_jobs(jobs, sizeof(tile_enc_job), ntiles,
                  tile_phase_a2);
    for (t = 0; t < ntiles; t++)
        if (jobs[t].failed)
            goto done;

    /* Pool the tile histograms per transform (only the
     * modes being costed: the hinted mode in full, plus the
     * sampled other mode under check). Full-histogram
     * pooling runs as parallel range chunks (pool_chunk);
     * sampled histogramming stays serial. */
    for (t = 0; t < ntiles; t++) {
        int d = jobs[t].dom;
        size_t total = (size_t)ZVX_NCTX234 * 1024;
        if (!present[d]) {
            present[d] = 1;
            if (want != 1 || check) {
                pool[d] = (uint32_t *)scratch_get(
                    &arena->pool[d], total * sizeof(uint32_t));
                if (pool[d] == NULL)
                    goto done;
            }
            if (want != 0 || check) {
                pool_new[d] = (uint32_t *)scratch_get(
                    &arena->pool_new[d],
                    (size_t)NC_TOTAL * sizeof(uint32_t));
                if (pool_new[d] == NULL)
                    goto done;
            }
        }
    }
    {
        pool_chunk_job pch[ZVX_NDOM * 16];
        int npch = 0;
        for (dom = 0; dom < ZVX_NDOM; dom++) {
            int which;
            if (!present[dom])
                continue;
            for (which = 0; which < 2; which++) {
                size_t total, chunk, begin;
                uint32_t *dst;
                if (which == 0 && want == 1)
                    continue;
                if (which == 1 && want == 0)
                    continue;
                total = which ? (size_t)((size_t)w * h >=
                                                 262144
                                             ? NC_TOTAL
                                             : NC_TOTAL_OLD)
                              : (size_t)ZVX_NCTX234 * 1024;
                dst = which ? pool_new[dom] : pool[dom];
                /* Chunk-major pooling re-reads each tile's
                 * counts once per chunk; that traffic only
                 * pays on new-mode-hinted frames (footage)
                 * with threads to parallelise it. Other
                 * frames (pan/ball, exact frames) measured
                 * slower chunked, so they pool in one
                 * tile-major chunk (still first-tile
                 * memcpy). */
                {
                    int nch = (want == 1 &&
                               thread_count() > 1)
                                  ? 8
                                  : 1;
                    chunk = (total + (size_t)nch - 1) /
                            (size_t)nch;
                }
                for (begin = 0; begin < total; begin += chunk) {
                    pch[npch].jobs = jobs;
                    pch[npch].ntiles = ntiles;
                    pch[npch].dom = dom;
                    pch[npch].which = which;
                    pch[npch].dst = dst;
                    pch[npch].begin = begin;
                    pch[npch].end = begin + chunk < total
                                        ? begin + chunk
                                        : total;
                    npch++;
                }
            }
        }
        parallel_jobs(pch, sizeof(pool_chunk_job), (size_t)npch,
                      pool_chunk);
    }
    if (check && want == 1) {
        for (dom = 0; dom < ZVX_NDOM; dom++)
            if (present[dom])
                memset(pool[dom], 0,
                       (size_t)ZVX_NCTX234 * 1024 *
                           sizeof(uint32_t));
        for (t = 0; t < ntiles; t++) {
            int d = jobs[t].dom;
            size_t i;
        {
            /* Sampled-old list (HIST 6) in the counts slot:
             * n/16 packed symbols, histogrammed straight
             * into the pool (identical counts). */
            size_t ns = (size_t)jobs[t].tw * jobs[t].th * 3 / 16;
            for (i = 0; i < ns; i++) {
                uint32_t pk = jobs[t].counts[i];
                pool[d][((pk >> 16) << 10) | (pk & 0xffffu)]++;
            }
        }
        }
    }
    if (check && want == 0) {
        for (dom = 0; dom < ZVX_NDOM; dom++)
            if (present[dom])
                memset(pool_new[dom], 0,
                       (size_t)((size_t)w * h >= 262144
                                    ? NC_TOTAL
                                    : NC_TOTAL_OLD) *
                           sizeof(uint32_t));
        for (t = 0; t < ntiles; t++) {
            int d = jobs[t].dom;
            size_t i;
        {
            /* Sampled-new (packed, aux) pairs (HIST 5) in
             * the aux slot; histogram the union contexts
             * exactly as new_mode_emit would have (the full
             * packed array is in the packed slot, so the W /
             * previous symbols are readable). */
            size_t ns = (size_t)jobs[t].tw * jobs[t].th * 3 / 16;
            uint32_t *nc = pool_new[d];
            for (i = 0; i < ns; i++) {
                size_t idx = i * 16 + 15;
                uint32_t pk = jobs[t].aux[2 * i];
                uint32_t aux = jobs[t].aux[2 * i + 1];
                uint32_t sym = pk & 0xffffu;
                uint32_t ctx = pk >> 16;
                int ch = (int)(idx % 3);
                uint32_t lx =
                    (uint32_t)((idx / 3) % jobs[t].tw);
                uint32_t ly =
                    (uint32_t)((idx / 3) / jobs[t].tw);
                int fr = (int)(aux & 0xfffu);
                int sr = (int)((aux >> 12) & 0xfffu);
                int wmag7, wsign3;
                int nmag3 = ly > 0
                                ? mag3_of_sym(jobs[t].packed[idx - (size_t)jobs[t].tw * 3] & 0xffffu)
                                : 0;
                int nemag5 = (lx + 1 < jobs[t].tw && ly > 0)
                                 ? mag5_of_sym(jobs[t].packed[idx + 3 - (size_t)jobs[t].tw * 3] & 0xffffu)
                                 : 0;
                int nmag5 = ly > 0
                                ? mag5_of_sym(jobs[t].packed[idx - (size_t)jobs[t].tw * 3] & 0xffffu)
                                : 0;
                int nnsign3 = ly > 1
                                  ? sign3_of_sym(jobs[t].packed[idx - (size_t)jobs[t].tw * 6] & 0xffffu)
                                  : 0;
                w_features(jobs[t].packed, idx, lx, &wmag7,
                           &wsign3);
                if ((size_t)w * h < 262144)
                    nc[NC_FLAG2_OFF +
                       (flag_base_ctx(fr) * 7 + wmag7) * 2 +
                           (sym != 0)]++;
                nc[((size_t)w * h >= 262144 && fr < 2304
                        ? NC_FLAG45EXT_OFF
                        : NC_FLAG45_OFF) +
                   (fr < 2304
                        ? ((size_t)w * h >= 262144
                               ? (fr * 7 + wmag7) * 2
                               : fr * 2) +
                              (int)((jobs[t].tx0 + lx +
                                     jobs[t].ty0 + ly) &
                                    1u)
                        : 4608 +
                              (((fr - 2304) * 7 + wmag7) * 3 +
                               nmag3) *
                                      2 +
                                  (int)((jobs[t].tx0 + lx +
                                         jobs[t].ty0 + ly) &
                                        1u)) *
                           2 +
                       (sym != 0)]++;
                if (fr >= 2304) {
                    int hi15 = (fr - 2304) * 15 +
                               wmag5_from7(wmag7) * 3 + nmag3;
                    int wwnz = lx >= 2 &&
                               (jobs[t].packed[idx - 6] &
                                0xffffu) != 0;
                    int ph = (int)((jobs[t].tx0 + lx +
                                    jobs[t].ty0 + ly) &
                                   1u);
                    if ((size_t)w * h < 262144)
                        nc[NC_FLAG6HI_OLD_OFF +
                           ((hi15 * 2 + wwnz) * 2 + ph) * 2 +
                           (sym != 0)]++;
                    nc[((size_t)w * h >= 262144
                            ? NC_FLAG7HI_OFF
                            : NC_FLAG7HI_OLD_OFF) +
                       (((hi15 * 2 + wwnz) * 2 +
                         (nemag5 > 0)) *
                            2 +
                        ph) *
                           2 +
                       (sym != 0)]++;
                }
                if (sym != 0) {
                    uint32_t mag = (sym + 1) >> 1;
                    if ((size_t)w * h < 262144)
                        nc[NC_MAG1_OFF +
                           (size_t)(mag_base_from234(ctx, ch) *
                                        6 +
                                    prevmag6_at(jobs[t].packed,
                                                idx)) *
                               ZVX_MAG_SYMS +
                           (mag < ZVX_MAG_CAP ? mag
                                              : ZVX_MAG_CAP)]++;
                    nc[((size_t)w * h >= 262144
                            ? NC_MAG7_OFF
                            : NC_MAG7_OLD_OFF) +
                       (size_t)((mag_base_from234(ctx, ch) *
                                     6 +
                                 prevmag6_at(jobs[t].packed,
                                             idx)) *
                                    2 +
                                (int)((jobs[t].tx0 + lx +
                                       jobs[t].ty0 + ly) &
                                      1u)) *
                           ZVX_MAG_SYMS +
                       (mag < ZVX_MAG_CAP ? mag
                                          : ZVX_MAG_CAP)]++;
                    if ((size_t)w * h >= 262144) {
                        nc[NC_MAGU_OFF +
                           (size_t)(((mag_base_from234(ctx, ch) *
                                          4 +
                                      (int)((aux >> 28) & 3u)) *
                                         7 +
                                     wmag7) *
                                        15 +
                                    nemag5 * 3 + nmag3) *
                               ZVX_MAG_SYMS +
                           (mag < ZVX_MAG_CAP ? mag
                                              : ZVX_MAG_CAP)]++;
                        nc[NC_SIGN_MEGA_OFF +
                           (((((sign_base_ctx(sr) * 3 +
                                ((sr % 12) / 4)) *
                                   4 +
                               (sr % 4)) *
                                  9 +
                              nnsign3 * 3 + wsign3) *
                                 2 +
                             (nmag5 >= 2)) *
                                3 +
                            (lx > 1 &&
                                     (jobs[t].packed[idx - 6] &
                                      0xffffu) != 0
                                 ? 1 +
                                       (int)(jobs[t]
                                                 .packed[idx - 6] &
                                             1u)
                                 : 0)) *
                                   2 +
                               (sym & 1u)]++;
                    } else {
                        nc[NC_MAG4_OLD_OFF +
                           (size_t)((mag_base_from234(ctx, ch) *
                                         4 +
                                     (int)((aux >> 28) & 3u)) *
                                        21 +
                                    wmag7 * 3 + nmag3) *
                               ZVX_MAG_SYMS +
                           (mag < ZVX_MAG_CAP ? mag
                                              : ZVX_MAG_CAP)]++;
                        nc[NC_MAG56_OLD_OFF +
                           (size_t)((mag_base_from234(ctx, ch) *
                                         4 +
                                     (int)((aux >> 28) & 3u)) *
                                        35 +
                                    wmag7 * 5 + nemag5) *
                               ZVX_MAG_SYMS +
                           (mag < ZVX_MAG_CAP ? mag
                                              : ZVX_MAG_CAP)]++;
                        nc[NC_SIGN_MEGA_OFF +
                           (((sign_base_ctx(sr) * 3 +
                              ((sr % 12) / 4)) *
                                 4 +
                             (sr % 4)) *
                                9 +
                            nnsign3 * 3 + wsign3) *
                                   2 +
                               (sym & 1u)]++;
                        nc[NC_SIGN6_OLD_OFF +
                           (((sign_base_ctx(sr) * 9 +
                              nnsign3 * 3 + wsign3) *
                                 2 +
                             ((sr % 4) == 3)) *
                                2 +
                            (nmag5 >= 2)) *
                               2 +
                           (sym & 1u)]++;
                    }
                    /* Sign 8 counts too (v0.45 review
                     * minor 2): without them its sampled
                     * cost was table-only and the
                     * other-mode estimate optimistic. Uni
                     * frames derive it from the mega union
                     * (v0.46), so only small frames
                     * histogram it here. */
                    if ((size_t)w * h < 262144)
                    nc[NC_SIGN8_OLD_OFF +
                       ((sign_base_ctx(sr) * 9 +
                         ((sr % 12) / 4) * 3 + nnsign3) * 3 +
                        (lx > 1 &&
                                 (jobs[t].packed[idx - 6] &
                                  0xffffu) != 0
                             ? 1 +
                                   (int)(jobs[t].packed[idx - 6] &
                                         1u)
                             : 0)) *
                               2 +
                           (sym & 1u)]++;
                    if (mag >= ZVX_MAG_CAP) {
                        nc[((size_t)w * h >= 262144
                                ? NC_TAIL3_OFF
                                : NC_TAIL3_OLD_OFF) +
                           (size_t)(((int)((aux >> 24) & 0xfu) * 10 +
                                     (ctx < 216
                                          ? (int)(ctx & 1u)
                                          : 0) *
                                         5 +
                                     nmag5) *
                                        5 +
                                    wmag5_from7(wmag7)) *
                               ZVX_TAIL_SYMS +
                           (mag - ZVX_MAG_CAP)]++;
                        nc[((size_t)w * h >= 262144
                                ? NC_TAIL4_OFF
                                : NC_TAIL4_OLD_OFF) +
                           (size_t)((((int)((aux >> 24) & 0xfu) *
                                          10 +
                                      (ctx < 216
                                           ? (int)(ctx & 1u)
                                           : 0) *
                                          5 +
                                      nemag5) *
                                         5 +
                                     wmag5_from7(wmag7)) *
                                        2 +
                                    (lx > 0 && ly > 0 &&
                                     (jobs[t].packed[idx - 3 - (size_t)jobs[t].tw * 3] &
                                      0xffffu) != 0)) *
                               ZVX_TAIL_SYMS +
                           (mag - ZVX_MAG_CAP)]++;
                    }
                }
            }
        }
        }
    }

    /* Exact pooled costing per transform, in parallel
     * (cost_phase1/cost_chunk): the old-mode scheme is
     * chosen
     * by quantized cross-entropy plus exact table bytes,
     * summed over the transforms present, ties to 60; the
     * new mode's four table sets are costed in the same job.
     * The normalized frequencies of both old schemes are
     * captured during costing (v0.20), so the winner needs
     * no second derive/normalize pass. The 60 scheme is
     * optional: if its scratch cannot be allocated, cost
     * and pick 234 only instead of failing the encode. */
    {
        cost_job cjobs[ZVX_NDOM];
        pack_job pjobs[ZVX_NDOM];
        int njobs = 0, scheme60_ok = 1, ji;
        uint64_t cost60 = 0, cost234 = 0;
        uint64_t table234[ZVX_NDOM] = { 0, 0, 0, 0, 0 };
        uint64_t table60[ZVX_NDOM] = { 0, 0, 0, 0, 0 };
        int local_scheme[ZVX_NDOM][4];
        int local_quant[ZVX_NDOM][4];
        uint64_t scheme_table_dom[ZVX_NDOM][4][9][4];
        int si2, sc2, qi2;

        for (dom = 0; dom < ZVX_NDOM; dom++) {
            if (!present[dom])
                continue;
            if (want != 1) {
                freq[dom] = (uint16_t *)scratch_get(
                    &arena->freq[dom],
                    (size_t)24 * ZVX_NCTX234 *
                        dom_nsyms(dom) * sizeof(uint16_t));
                if (freq[dom] == NULL)
                    goto done;
            }
            if (want != 0) {
                freq_new[dom] = (uint16_t *)scratch_get(
                    &arena->freq_new[dom],
                    (size_t)NF_TOTAL * sizeof(uint16_t));
                if (freq_new[dom] == NULL)
                    goto done;
            }
            if (want != 0 || check) {
                scheme_scratch[dom] = (uint8_t *)scratch_get(
                    &arena->scheme_scratch[dom],
                    (size_t)DERIVE_SCRATCH_U32 * sizeof(uint32_t) +
                                     (size_t)1200 * ZVX_TAIL_SYMS *
                                         sizeof(uint16_t));
                if (scheme_scratch[dom] == NULL)
                    goto done;
                /* Per-stream derive/freq scratch so the
                 * four streams' schemes can be derived and
                 * costed in parallel (v0.35). dfreq area
                 * holds every costed scheme x quant
                 * combination's frequencies (v19, see
                 * dfreq_off). */
                for (si2 = 0; si2 < 4; si2++) {
                    cjobs[njobs].stream_scratch[si2] =
                        (uint8_t *)scratch_get(
                            &arena->scheme_scratch_stream[dom]
                                                          [si2],
                            (size_t)DERIVE_SCRATCH_U32 * sizeof(uint32_t) +
                                (size_t)DFREQ_U16 *
                                    sizeof(uint16_t) +
                                (size_t)PRESENT_U16 *
                                    sizeof(uint16_t));
                    if (cjobs[njobs].stream_scratch[si2] ==
                        NULL)
                        goto done;
                }
            }
            if (scheme60_ok && (want != 1 || check)) {
                if (want != 1)
                    freq60[dom] = (uint16_t *)scratch_get(
                        &arena->freq60[dom],
                        (size_t)24 * ZVX_NCTX60 *
                            dom_nsyms(dom) *
                            sizeof(uint16_t));
                cjobs[njobs].counts60 =
                    (uint32_t *)scratch_get(
                        &arena->counts60[dom],
                        (size_t)ZVX_NCTX60 * 1024 *
                            sizeof(uint32_t));
                if ((want != 1 && freq60[dom] == NULL) ||
                    cjobs[njobs].counts60 == NULL)
                    scheme60_ok = 0;
            }
            cjobs[njobs].dom = dom;
            cjobs[njobs].uni = (size_t)w * h >= 262144;
            cjobs[njobs].want = want;
            cjobs[njobs].check = check;
            cjobs[njobs].pool = pool[dom];
            cjobs[njobs].pool_new = pool_new[dom];
            cjobs[njobs].freq = freq[dom];
            cjobs[njobs].freq60 = freq60[dom];
            cjobs[njobs].freq_new = freq_new[dom];
            cjobs[njobs].scheme_scratch = scheme_scratch[dom];
            for (si2 = 0; si2 < 4; si2++)
                cjobs[njobs].force_scheme[si2] =
                    force_scheme[si2];
            cjobs[njobs].cost234 = 0;
            cjobs[njobs].cost60 = 0;
            cjobs[njobs].table234 = 0;
            cjobs[njobs].table60 = 0;
            cjobs[njobs].table_new = 0;
            cjobs[njobs].cost_new = 0;
            cjobs[njobs].qent_old_sample = 0;
            cjobs[njobs].qent_new_sample = 0;
            cjobs[njobs].failed = 0;
            for (si2 = 0; si2 < 4; si2++) {
                int sc3, qi3;
                cjobs[njobs].win_scheme[si2] = 0;
                cjobs[njobs].win_quant[si2] = 0;
                for (sc3 = 0; sc3 < 9; sc3++)
                    for (qi3 = 0; qi3 < 4; qi3++) {
                        cjobs[njobs].scheme_cost[si2][sc3][qi3] =
                            UINT64_MAX;
                        cjobs[njobs].scheme_table[si2][sc3][qi3] =
                            0;
                        cjobs[njobs].scheme_qent[si2][sc3][qi3] = 0;
                    }
            }
            njobs++;
        }
        for (ji = 0; ji < njobs; ji++) {
            cjobs[ji].scheme60_ok = scheme60_ok;
            cjobs[ji].abort_old = njobs == 1;
            cjobs[ji].present_ok =
                njobs == 1 && force_scheme[0] < 0 &&
                force_scheme[1] < 0 && force_scheme[2] < 0 &&
                force_scheme[3] < 0;
        }
        {
            /* Phase 1: old-mode costing + per-stream
             * scheme derivations, all independent jobs.
             * Phase 2: exact-cost context chunks of every
             * scheme. Merged below in scheme order; chunk
             * sums are exact, so results are identical at
             * any thread count (v0.35). */
            cost_phase1_job p1[ZVX_NDOM * 5];
            cost_chunk_job chunks[2048];
            int np1 = 0, nch = 0, ci;
            for (ji = 0; ji < njobs; ji++) {
                if (want != 1 || check) {
                    p1[np1].kind = 0;
                    p1[np1].job = &cjobs[ji];
                    p1[np1].si = 0;
                    np1++;
                }
                if (want != 0 || check)
                    for (si2 = 0; si2 < 4; si2++) {
                        p1[np1].kind = 1;
                        p1[np1].job = &cjobs[ji];
                        p1[np1].si = si2;
                        np1++;
                    }
            }
            /* Parallel costing spawns two thread sets per
             * frame; only new-mode-hinted frames (footage,
             * where mag scheme costing is heavy) and
             * multi-transform frames pay for them. Old-mode
             * hinted and exact frames (pan/ball: costing
             * light or frame small) measured slower with
             * the spawns, so they run the same jobs
             * serially in the caller. */
            {
                int pi;
                if (want == 1 || njobs > 1)
                    parallel_jobs(p1, sizeof(cost_phase1_job),
                                  (size_t)np1, cost_phase1);
                else if (cjobs[0].present_ok)
                    /* Present-row chunk generation needs
                     * every stream derived (and its present
                     * list built) before the quant passes. */
                    for (pi = 0; pi < np1; pi++)
                        cost_phase1(&p1[pi]);
                else
                    /* Serial: old-mode costing now; the
                     * per-stream derivations are deferred
                     * to just before that stream's chunks
                     * below, keeping derived counts hot
                     * (the pre-v0.35 interleaving). */
                    for (pi = 0; pi < np1; pi++)
                        if (p1[pi].kind == 0)
                            cost_phase1(&p1[pi]);
            }
            if (want != 0 || check) {
                int sampled = want == 0;
                /* Two-pass quant costing (v19 speed): pass 0
                 * costs quant index 0 for every scheme; pass
                 * 1 costs the nonzero quant index only for
                 * schemes that can plausibly win with it --
                 * the top two by quant-0 cost, plus any
                 * scheme whose quant-0 qent alone is below
                 * the best quant-0 cost (quantized cost is
                 * qent + table, and quantization cannot
                 * reduce qent below the unquantized optimum
                 * by more than freq-opt heuristic slack,
                 * which the top-two rule covers). */
                int quant_selected[ZVX_NDOM][4][9] = { 0 };
                int qpass;
                /* Scheme-costing abort (v0.37, see
                 * cost_abort): single-transform frames with
                 * no forced scheme. */
                scheme_cost_state cstate[4][9];
                stream_cost_cap ccap[4];
                /* v0.39: abort on every single-transform
                 * frame, not only new-mode-hinted ones.
                 * With all quant indices exact-costed
                 * (v0.38) the sampled/exact costing on
                 * old-mode-hinted frames (ball/noise) is
                 * heavy enough that the order building
                 * repays; the abort proof is in sampled
                 * units too (see cost_abort), so sampled
                 * winners and bytes are unchanged. */
                int abort_ok = njobs == 1;
                /* v0.43 flag lo sharing: schemes 4-7 share
                 * their first 4608 context rows exactly
                 * (flagrich x phase), so that part is costed
                 * once per quant pass and seeded into each
                 * scheme's abort partials / totals; chunks
                 * cover only the hi rows. Costs, tables,
                 * qents and frequencies are the identical
                 * integer sums. */
                int flag_lo_shared = 0;
                int flag_lo_sc[8] = { 0 };
                uint64_t flag_lo_qent = 0, flag_lo_table = 0;
                /* Empty-row table cost per scheme this
                 * pass (present-row costing). */
                uint64_t empty_tab[4][9];
                int aborted_scheme[4][9] = { { 0 } };
                int aborted_pass[4][9] = { { 0 } };
                int parallel_costing = want == 1 || njobs > 1;
                for (si2 = 0; si2 < 4; si2++) {
                    if (cjobs[0].force_scheme[si2] >= 0)
                        abort_ok = 0;
                    atomic_init(&ccap[si2].best, UINT64_MAX);
                    atomic_init(&ccap[si2].second, UINT64_MAX);
                    atomic_init(&ccap[si2].best_sc, -1);
                    pthread_mutex_init(&ccap[si2].lock, NULL);
                    for (sc2 = 0; sc2 < 9; sc2++) {
                        atomic_init(
                            &cstate[si2][sc2].ab.partial_v, 0);
                        atomic_init(
                            &cstate[si2][sc2].ab.partial_qent,
                            0);
                        atomic_init(
                            &cstate[si2][sc2].ab.aborted, 0);
                        atomic_init(
                            &cstate[si2][sc2].chunks_left, 0);
                        cstate[si2][sc2].ab.cap_best =
                            &ccap[si2].best;
                        cstate[si2][sc2].ab.cap_second =
                            &ccap[si2].second;
                        cstate[si2][sc2].ab.cap_best_sc =
                            &ccap[si2].best_sc;
                        cstate[si2][sc2].order = NULL;
                    }
                }
                if (abort_ok && parallel_costing &&
                    !cjobs[0].present_ok)
                    /* Derivations already ran in phase 1;
                     * build the context orders now. The
                     * serial path builds each stream's
                     * orders after its deferred derivation
                     * below. */
                    /* Orders only for the magnitude stream
                     * (v0.39): binary rows are cheap enough
                     * that identity-order abort still cuts
                     * them, and building flag/sign orders
                     * cost more than it saved (v0.41
                     * re-measured at 720p: footage encode
                     * +1% with flag/sign orders). */
                    for (sc2 = 0;
                         sc2 < new_streams[1].n_schemes; sc2++)
                        cstate[1][sc2].order =
                            build_cost_order(
                                cjobs[0].scheme_counts[1][sc2],
                                new_streams[1].scheme_nctx[sc2],
                                new_streams[1].nsyms);
                for (qpass = 0; qpass < 4; qpass++) {
                memset(aborted_pass, 0, sizeof(aborted_pass));
                flag_lo_shared = 0;
                memset(flag_lo_sc, 0, sizeof(flag_lo_sc));
                /* Serial costing derives each stream just
                 * before its qpass-0 chunks, so the lo rows
                 * are not materialised yet on that path;
                 * share from qpass 1 there. */
                if (abort_ok &&
                    (want == 1 || njobs > 1 || qpass > 0 ||
                     cjobs[0].present_ok) &&
                    qpass < stream_nquant[0]) {
                    int sc4;
                    for (sc4 = 4; sc4 < 8; sc4++)
                        if (qpass == 0 ||
                            quant_selected[0][0][sc4])
                            flag_lo_sc[sc4] = 1;
                    if (flag_lo_sc[4] + flag_lo_sc[5] +
                            flag_lo_sc[6] + flag_lo_sc[7] >=
                        2) {
                        int qi = stream_quant_idx[0][qpass];
                        int qshift =
                            stream_quant_shift[0][qi];
                        uint16_t *dfreq_lo = NULL;
                        flag_lo_shared = 1;
                        if (!sampled) {
                            dfreq_lo =
                                (uint16_t *)(cjobs[0]
                                                 .stream_scratch[0] +
                                             DERIVE_SCRATCH_U32 *
                                                 sizeof(uint32_t)) +
                                dfreq_off(0, 4, qi);
                        }
                        if (exact_cost_counts(
                                cjobs[0].scheme_counts[0][4],
                                4608, 2, 2, cost_bits, dfreq_lo,
                                NULL, NULL, &flag_lo_qent,
                                &flag_lo_table,
                                new_streams[0].kind,
                                new_streams[0].eg_order -
                                    qshift,
                                new_streams[0].count_order,
                                qshift, NULL,
                                NULL) == UINT64_MAX)
                            cjobs[0].failed = 1;
                        if (!sampled)
                            for (sc4 = 5; sc4 < 8; sc4++)
                                memcpy((uint16_t *)(cjobs[0]
                                                        .stream_scratch[0] +
                                                    DERIVE_SCRATCH_U32 *
                                                        sizeof(uint32_t)) +
                                           dfreq_off(0, sc4, qi),
                                       dfreq_lo,
                                       (size_t)4608 * 2 *
                                           sizeof(uint16_t));
                    }
                }
                memset(empty_tab, 0, sizeof(empty_tab));
                if (cjobs[0].present_ok) {
                    int s3, c3;
                    for (s3 = 0; s3 < 4; s3++) {
                        uint64_t per =
                            (new_streams[s3].kind ==
                                     TSET_BINARY
                                 ? 2
                                 : 1) *
                            (uint64_t)COST_SCALE;
                        if (qpass >= stream_nquant[s3])
                            continue;
                        for (c3 = 0;
                             c3 < new_streams[s3].n_schemes;
                             c3++) {
                            if (qpass >= 1 &&
                                !quant_selected[0][s3][c3])
                                continue;
                            if (flag_lo_shared && s3 == 0 &&
                                c3 >= 4)
                                empty_tab[s3][c3] =
                                    (uint64_t)(
                                        (new_streams[s3]
                                             .scheme_nctx[c3] -
                                         4608) -
                                        (cjobs[0]
                                             .npresent[s3][c3] -
                                         cjobs[0]
                                             .present_hi[c3])) *
                                    per;
                            else
                                empty_tab[s3][c3] =
                                    (uint64_t)(
                                        new_streams[s3]
                                            .scheme_nctx[c3] -
                                        cjobs[0]
                                            .npresent[s3][c3]) *
                                    per;
                        }
                    }
                }
                /* Chunk generation in ascending scheme
                 * context count across streams, so cheap
                 * schemes complete (and publish abort caps)
                 * before expensive ones finish; chunk sums
                 * are exact integers, so generation order
                 * does not affect results. */
                {
                    int pair_si[32], pair_sc[32], npair = 0;
                    int a, b;
                    for (si2 = 0; si2 < 4; si2++)
                        for (sc2 = 0;
                             sc2 < new_streams[si2].n_schemes;
                             sc2++) {
                            pair_si[npair] = si2;
                            pair_sc[npair] = sc2;
                            npair++;
                        }
                    for (a = 1; a < npair; a++)
                        for (b = a; b > 0; b--) {
                            int n0 = new_streams[pair_si[b - 1]]
                                         .scheme_nctx[pair_sc[b - 1]];
                            int n1 = new_streams[pair_si[b]]
                                         .scheme_nctx[pair_sc[b]];
                            int t;
                            if (n0 <= n1)
                                break;
                            t = pair_si[b - 1];
                            pair_si[b - 1] = pair_si[b];
                            pair_si[b] = t;
                            t = pair_sc[b - 1];
                            pair_sc[b - 1] = pair_sc[b];
                            pair_sc[b] = t;
                        }
                nch = 0;
                for (ji = 0; ji < njobs; ji++)
                    for (a = 0; a < npair; a++) {
                        si2 = pair_si[a];
                        sc2 = pair_sc[a];
                        {
                        int nsyms = new_streams[si2].nsyms;
                        int target = nsyms == 2    ? 1024
                                     : nsyms == 9  ? 512
                                                   : 32;
                        {
                            int nctx =
                                new_streams[si2]
                                    .scheme_nctx[sc2];
                            int c0;
                            if (cjobs[ji]
                                        .force_scheme[si2] >=
                                    0 &&
                                sc2 != cjobs[ji]
                                           .force_scheme[si2])
                                continue;
                            if (qpass >= stream_nquant[si2])
                                continue;
                            if (qpass >= 1 &&
                                !quant_selected[ji][si2][sc2])
                                continue;
                            {
                                int qi =
                                    stream_quant_idx[si2][qpass];
                                int start_pos = 0;
                                cjobs[ji]
                                    .scheme_cost[si2][sc2][qi] =
                                    0;
                                if (cjobs[ji].present_ok) {
                                    nctx = cjobs[ji]
                                               .npresent[si2]
                                                        [sc2];
                                    if (flag_lo_shared &&
                                        si2 == 0 && sc2 >= 4)
                                        start_pos =
                                            cjobs[ji]
                                                .present_hi[sc2];
                                } else if (flag_lo_shared &&
                                           si2 == 0 && sc2 >= 4)
                                    start_pos = 4608;
                                for (c0 = start_pos;
                                     c0 < nctx;
                                     c0 += target) {
                                    chunks[nch].job =
                                        &cjobs[ji];
                                    chunks[nch].si = si2;
                                    chunks[nch].sc = sc2;
                                    chunks[nch].qi = qi;
                                    chunks[nch].c0 = c0;
                                    chunks[nch].nctx =
                                        nctx - c0 < target
                                            ? nctx - c0
                                            : target;
                                    chunks[nch].sampled =
                                        sampled;
                                    chunks[nch].failed = 0;
                                    chunks[nch].aborted = 0;
                                    chunks[nch].order =
                                        cjobs[ji].present_ok
                                            ? cjobs[ji]
                                                      .present[si2]
                                                              [sc2] +
                                                  c0
                                            : NULL;
                                    chunks[nch].st =
                                        abort_ok
                                            ? &cstate[si2][sc2]
                                            : NULL;
                                    chunks[nch].cap =
                                        abort_ok ? &ccap[si2]
                                                 : NULL;
                                    nch++;
                                }
                            }
                        }
                        }
                    }
                }
                if (abort_ok) {
                    /* Reset per-pass abort state and caps.
                     * Pass 1 seeds each stream cap with the
                     * quant-0 winner (value and scheme) so
                     * quant candidates abort against the
                     * incumbent. */
                    for (si2 = 0; si2 < 4; si2++) {
                        uint64_t cap_best = UINT64_MAX;
                        int cap_sc = -1;
                        if (qpass >= 1)
                            for (sc2 = 0;
                                 sc2 <
                                 new_streams[si2].n_schemes;
                                 sc2++) {
                                uint64_t v;
                                if (aborted_scheme[si2][sc2])
                                    continue;
                                v = sampled
                                        ? cjobs[0].scheme_qent
                                                      [si2][sc2]
                                                      [0] *
                                                  16 +
                                              cjobs[0].scheme_table
                                                  [si2][sc2][0]
                                        : cjobs[0].scheme_cost
                                              [si2][sc2][0];
                                if (v < cap_best) {
                                    cap_best = v;
                                    cap_sc = sc2;
                                }
                            }
                        atomic_store_explicit(
                            &ccap[si2].best, cap_best,
                            memory_order_relaxed);
                        atomic_store_explicit(
                            &ccap[si2].second, UINT64_MAX,
                            memory_order_relaxed);
                        atomic_store_explicit(
                            &ccap[si2].best_sc, cap_sc,
                            memory_order_relaxed);
                        for (sc2 = 0; sc2 < 9; sc2++) {
                            int cnt = 0;
                            for (ci = 0; ci < nch; ci++)
                                if (chunks[ci].si == si2 &&
                                    chunks[ci].sc == sc2)
                                    cnt++;
                            atomic_store_explicit(
                                &cstate[si2][sc2].ab.partial_v,
                                0, memory_order_relaxed);
                            atomic_store_explicit(
                                &cstate[si2][sc2]
                                     .ab.partial_qent,
                                0, memory_order_relaxed);
                            atomic_store_explicit(
                                &cstate[si2][sc2].ab.aborted, 0,
                                memory_order_relaxed);
                            atomic_store_explicit(
                                &cstate[si2][sc2].chunks_left,
                                cnt, memory_order_relaxed);
                            cstate[si2][sc2].ab.sc = sc2;
                            cstate[si2][sc2].ab.qpass = qpass;
                            cstate[si2][sc2].ab.sampled =
                                sampled;
                        }
                    }
                }
                if (flag_lo_shared && abort_ok) {
                    int sc4;
                    for (sc4 = 4; sc4 < 8; sc4++)
                        if (flag_lo_sc[sc4]) {
                            atomic_store_explicit(
                                &cstate[0][sc4].ab.partial_v,
                                sampled ? flag_lo_qent * 16 +
                                              flag_lo_table
                                        : flag_lo_qent +
                                              flag_lo_table,
                                memory_order_relaxed);
                            atomic_store_explicit(
                                &cstate[0][sc4].ab.partial_qent,
                                sampled ? flag_lo_qent * 16
                                        : flag_lo_qent,
                                memory_order_relaxed);
                        }
                }
                if (cjobs[0].present_ok && abort_ok) {
                    int s3, c3;
                    for (s3 = 0; s3 < 4; s3++)
                        for (c3 = 0; c3 < 9; c3++)
                            if (empty_tab[s3][c3] != 0)
                                atomic_fetch_add_explicit(
                                    &cstate[s3][c3]
                                         .ab.partial_v,
                                    empty_tab[s3][c3],
                                    memory_order_relaxed);
                }
                if (want == 1 || njobs > 1)
                    parallel_jobs(chunks,
                                  sizeof(cost_chunk_job),
                                  (size_t)nch, cost_chunk);
                else {
                    int pi;
                    for (si2 = 0; si2 < 4; si2++) {
                        if (qpass == 0 &&
                            !cjobs[0].present_ok) {
                            for (pi = 0; pi < np1; pi++)
                                if (p1[pi].kind == 1 &&
                                    p1[pi].si == si2)
                                    cost_phase1(&p1[pi]);
                            if (abort_ok &&
                                !cjobs[0].present_ok &&
                                (si2 == 1))
                                for (sc2 = 0;
                                     sc2 < new_streams[si2]
                                               .n_schemes;
                                     sc2++)
                                    cstate[si2][sc2].order =
                                        build_cost_order(
                                            cjobs[0]
                                                .scheme_counts[si2]
                                                              [sc2],
                                            new_streams[si2]
                                                .scheme_nctx[sc2],
                                            new_streams[si2]
                                                .nsyms);
                        }
                        for (ci = 0; ci < nch; ci++)
                            if (chunks[ci].si == si2)
                                cost_chunk(&chunks[ci]);
                    }
                }
                for (ci = 0; ci < nch; ci++) {
                    cost_job *cj = chunks[ci].job;
                    if (chunks[ci].failed)
                        cj->failed = 1;
                    if (chunks[ci].aborted) {
                        /* Aborted scheme: partial qent/table
                         * sums are kept (unused -- the
                         * scheme provably cannot win or be
                         * quant-selected), cost is marked
                         * absent below. */
                        aborted_scheme[chunks[ci].si]
                                      [chunks[ci].sc] = 1;
                        aborted_pass[chunks[ci].si]
                                    [chunks[ci].sc] = 1;
                    } else
                        cj->scheme_cost[chunks[ci].si]
                                       [chunks[ci].sc]
                                       [chunks[ci].qi] +=
                            chunks[ci].cost;
                    cj->scheme_table[chunks[ci].si]
                                    [chunks[ci].sc]
                                    [chunks[ci].qi] +=
                        chunks[ci].table;
                    cj->scheme_qent[chunks[ci].si]
                                   [chunks[ci].sc]
                                   [chunks[ci].qi] +=
                        chunks[ci].qent;
                }
                if (flag_lo_shared) {
                    int sc4;
                    int qi = stream_quant_idx[0][qpass];
                    for (sc4 = 4; sc4 < 8; sc4++)
                        if (flag_lo_sc[sc4] &&
                            !aborted_pass[0][sc4]) {
                            cjobs[0].scheme_cost[0][sc4][qi] +=
                                flag_lo_qent + flag_lo_table;
                            cjobs[0].scheme_table[0][sc4][qi] +=
                                flag_lo_table;
                            cjobs[0].scheme_qent[0][sc4][qi] +=
                                flag_lo_qent;
                        }
                }
                if (cjobs[0].present_ok) {
                    int s3, c3;
                    for (s3 = 0; s3 < 4; s3++) {
                        int qi;
                        if (qpass >= stream_nquant[s3])
                            continue;
                        qi = stream_quant_idx[s3][qpass];
                        for (c3 = 0; c3 < 9; c3++)
                            if (empty_tab[s3][c3] != 0 &&
                                !aborted_pass[s3][c3]) {
                                cjobs[0]
                                    .scheme_cost[s3][c3][qi] +=
                                    empty_tab[s3][c3];
                                cjobs[0]
                                    .scheme_table[s3][c3][qi] +=
                                    empty_tab[s3][c3];
                            }
                    }
                }
                if (abort_ok)
                    for (si2 = 0; si2 < 4; si2++)
                        for (sc2 = 0; sc2 < 9; sc2++)
                            if (aborted_pass[si2][sc2])
                                cjobs[0].scheme_cost
                                    [si2][sc2]
                                    [stream_quant_idx[si2]
                                                     [qpass]] =
                                    UINT64_MAX;
                if (qpass == 0) {
                    for (ji = 0; ji < njobs; ji++)
                        for (si2 = 0; si2 < 4; si2++) {
                            uint64_t best = UINT64_MAX;
                            uint64_t second = UINT64_MAX;
                            int nsc =
                                new_streams[si2].n_schemes;
                            for (sc2 = 0; sc2 < nsc; sc2++) {
                                uint64_t v;
                                if (abort_ok &&
                                    aborted_scheme[si2][sc2])
                                    continue;
                                v = sampled
                                        ? cjobs[ji].scheme_qent
                                                  [si2][sc2][0] *
                                                  16 +
                                              cjobs[ji].scheme_table
                                                  [si2][sc2][0]
                                        : cjobs[ji].scheme_cost
                                              [si2][sc2][0];
                                if (v < best) {
                                    second = best;
                                    best = v;
                                } else if (v < second)
                                    second = v;
                            }
                            for (sc2 = 0; sc2 < nsc; sc2++) {
                                uint64_t v =
                                    sampled
                                        ? cjobs[ji].scheme_qent
                                                  [si2][sc2][0] *
                                                  16 +
                                              cjobs[ji].scheme_table
                                                  [si2][sc2][0]
                                        : cjobs[ji].scheme_cost
                                              [si2][sc2][0];
                                uint64_t qent0 =
                                    cjobs[ji].scheme_qent
                                        [si2][sc2][0] *
                                    (sampled ? 16 : 1);
                                quant_selected[ji][si2][sc2] =
                                    !(abort_ok &&
                                      aborted_scheme[si2][sc2]) &&
                                    (v <= second ||
                                     qent0 < best);
                            }
                        }
                }
                } /* qpass */
                for (si2 = 0; si2 < 4; si2++) {
                    pthread_mutex_destroy(&ccap[si2].lock);
                    for (sc2 = 0; sc2 < 9; sc2++)
                        free(cstate[si2][sc2].order);
                }
                /* Local winners over scheme x quant (ties
                 * to the lower scheme, then lower quant)
                 * and winner frequencies. */
                for (ji = 0; ji < njobs; ji++)
                    for (si2 = 0; si2 < 4; si2++) {
                        uint64_t best = UINT64_MAX;
                        int best_scheme = 0, best_quant = 0;
                        for (sc2 = 0;
                             sc2 < new_streams[si2].n_schemes;
                             sc2++)
                            for (qi2 = 0;
                                 qi2 < stream_nquant[si2];
                                 qi2++) {
                                int qi =
                                    stream_quant_idx[si2][qi2];
                                uint64_t v;
                                if (cjobs[ji].scheme_cost[si2]
                                                         [sc2]
                                                         [qi] ==
                                    UINT64_MAX)
                                    continue;
                                v = sampled
                                        ? cjobs[ji]
                                                  .scheme_qent
                                                      [si2][sc2]
                                                      [qi] *
                                                  16 +
                                              cjobs[ji]
                                                  .scheme_table
                                                      [si2][sc2]
                                                      [qi]
                                        : cjobs[ji].scheme_cost
                                              [si2][sc2][qi];
                                if (v < best) {
                                    best = v;
                                    best_scheme = sc2;
                                    best_quant = qi;
                                }
                            }
                        cjobs[ji].win_scheme[si2] =
                            best_scheme;
                        cjobs[ji].win_quant[si2] = best_quant;
                        if (sampled)
                            cjobs[ji].qent_new_sample += best;
                        else {
                            cjobs[ji].cost_new += best;
                            cjobs[ji].table_new +=
                                cjobs[ji].scheme_table
                                    [si2][best_scheme]
                                    [best_quant];
                            memcpy(
                                cjobs[ji].freq_new +
                                    new_streams[si2].nf_off,
                                (uint16_t *)(cjobs[ji]
                                                 .stream_scratch
                                                     [si2] +
                                             DERIVE_SCRATCH_U32 *
                                                 sizeof(
                                                     uint32_t)) +
                                    dfreq_off(si2, best_scheme,
                                              best_quant),
                                (size_t)new_streams[si2]
                                        .scheme_nctx
                                            [best_scheme] *
                                    (size_t)new_streams[si2]
                                        .nsyms *
                                    sizeof(uint16_t));
                            if (cjobs[ji].present_ok) {
                                /* Empty rows were never
                                 * costed, so their dfreq
                                 * entries are stale; zero
                                 * them in the winner copy
                                 * (assembly writes the
                                 * table from freq_new). */
                                int nctx2 =
                                    new_streams[si2]
                                        .scheme_nctx
                                            [best_scheme];
                                int ns2 =
                                    new_streams[si2].nsyms;
                                uint8_t seen[9720] = { 0 };
                                uint16_t *dst =
                                    cjobs[ji].freq_new +
                                    new_streams[si2].nf_off;
                                int pi2, c3;
                                for (pi2 = 0;
                                     pi2 < cjobs[ji]
                                               .npresent[si2]
                                                        [best_scheme];
                                     pi2++)
                                    seen[cjobs[ji]
                                             .present[si2]
                                                     [best_scheme]
                                                     [pi2]] = 1;
                                for (c3 = 0; c3 < nctx2; c3++)
                                    if (!seen[c3])
                                        memset(dst +
                                                   (size_t)c3 *
                                                       ns2,
                                               0,
                                               (size_t)ns2 *
                                                   sizeof(
                                                       uint16_t));
                            }
                        }
                    }
            }
        }
        {
            /* v22 joint (scheme, quant, EG delta) winner,
             * charging the 1-byte field when quant or EG
             * is nonzero. Ties to lower quant, then EG
             * delta 0, then 60 (iteration order + strict
             * <). */
            static const int eg_try[4] = { 0, -1, 1, -2 };
            uint64_t old_best = UINT64_MAX;
            int qi3, sc3, egi3;
            /* ZVX_OLD_EG=-2..1 forces the old-mode EG
             * delta (tests/measurement, like ZVX_SCHEME). */
            const char *oe = getenv("ZVX_OLD_EG");
            int force_eg = oe != NULL ? atoi(oe) : 99;
            if (force_eg < -2 || force_eg > 1)
                force_eg = 99;
            old_quant = 0;
            old_eg = 0;
            scheme = scheme60_ok ? 0 : 1;
            for (qi3 = 0; qi3 < 6; qi3++)
                for (egi3 = 0; egi3 < 4; egi3++)
                    for (sc3 = 0; sc3 < 2; sc3++) {
                        uint64_t tot = 0;
                        int egd = eg_try[egi3];
                        if (force_eg != 99 && egd != force_eg)
                            continue;
                        if (sc3 == 0 && !scheme60_ok)
                            continue;
                        for (ji = 0; ji < njobs; ji++) {
                            uint64_t cc = sc3
                                ? cjobs[ji].cost234q[qi3]
                                                    [egd + 2]
                                : cjobs[ji].cost60q[qi3]
                                                   [egd + 2];
                            tot = (tot == UINT64_MAX ||
                                   cc == UINT64_MAX)
                                      ? UINT64_MAX
                                      : tot + cc;
                        }
                        if (tot != UINT64_MAX &&
                            (qi3 != 0 || egd != 0))
                            tot += 8 * COST_SCALE;
                        if (tot < old_best) {
                            old_best = tot;
                            old_quant = qi3;
                            old_eg = egd;
                            scheme = sc3;
                        }
                    }
            (void)cost234; (void)cost60;
        }
        for (ji = 0; ji < njobs; ji++) {
            if (cjobs[ji].failed)
                goto done;
            cost234 += cjobs[ji].cost234;
            cost60 += cjobs[ji].cost60;
            table234[cjobs[ji].dom] =
                cjobs[ji].table234q[old_quant][old_eg + 2];
            table60[cjobs[ji].dom] =
                cjobs[ji].table60q[old_quant][old_eg + 2];
            for (si2 = 0; si2 < 4; si2++) {
                local_scheme[cjobs[ji].dom][si2] =
                    cjobs[ji].win_scheme[si2];
                local_quant[cjobs[ji].dom][si2] =
                    cjobs[ji].win_quant[si2];
                for (sc2 = 0; sc2 < 9; sc2++)
                    for (qi2 = 0; qi2 < 4; qi2++)
                        scheme_table_dom[cjobs[ji].dom][si2]
                                        [sc2][qi2] =
                            cjobs[ji].scheme_table[si2][sc2]
                                                  [qi2];
            }
            qent_sample += want == 0
                               ? cjobs[ji].qent_new_sample
                               : cjobs[ji].qent_old_sample;
        }
        /* v17 frame scheme winners: cheapest scheme per
         * stream summed over the transforms present (ties
         * to the lower scheme). */
        for (si2 = 0; si2 < 4; si2++) {
            uint64_t best = UINT64_MAX;
            int nsc = new_streams[si2].n_schemes;
            win_scheme[si2] = 0;
            win_quant[si2] = 0;
            for (sc2 = 0; sc2 < nsc; sc2++)
                for (qi2 = 0; qi2 < stream_nquant[si2];
                     qi2++) {
                    int qi = stream_quant_idx[si2][qi2];
                    uint64_t tot = 0;
                    for (ji = 0; ji < njobs; ji++) {
                        uint64_t cc = cjobs[ji].scheme_cost
                            [si2][sc2][qi];
                        tot = (tot == UINT64_MAX ||
                               cc == UINT64_MAX)
                                  ? UINT64_MAX
                                  : tot + cc;
                    }
                    if (tot < best) {
                        best = tot;
                        win_scheme[si2] = sc2;
                        win_quant[si2] = qi;
                    }
                }
        }
        /* Sign 8 post-pass (v23): ext bit 6 signals it
         * (sign field = 3), so charge the ext byte and
         * the 2-byte scheme field when sign 8 is what
         * forces them (b01, tail quant / sign quant high
         * bit / tail 4/5 already force the ext byte; a
         * later EG or mode-variant adoption would too,
         * making this charge conservative). The
         * alternative is charged its own field/ext
         * forcing, so the comparison is exact. Ties go
         * to the alternative (no ext bit). */
        if (want != 0 && win_scheme[2] == 8 &&
            force_scheme[2] != 8) {
            int base_field =
                (win_scheme[0] | win_scheme[1] |
                 win_scheme[3] | win_quant[0] |
                 win_quant[1] | win_quant[3]) != 0;
            int ext8 =
                b01_on || win_quant[3] != 0 ||
                win_quant[2] >= 2 || win_scheme[3] >= 4;
            uint64_t tot8 = 0, best_alt = UINT64_MAX;
            int alt_sc = 3, alt_q = 0;
            for (ji = 0; ji < njobs; ji++) {
                uint64_t cc = cjobs[ji].scheme_cost[2][8]
                                                   [win_quant[2]];
                tot8 = (tot8 == UINT64_MAX ||
                        cc == UINT64_MAX)
                           ? UINT64_MAX
                           : tot8 + cc;
            }
            for (sc2 = 0; sc2 < 8; sc2++)
                for (qi2 = 0; qi2 < stream_nquant[2];
                     qi2++) {
                    int qi = stream_quant_idx[2][qi2];
                    uint64_t tot = 0;
                    for (ji = 0; ji < njobs; ji++) {
                        uint64_t cc =
                            cjobs[ji].scheme_cost[2][sc2]
                                                 [qi];
                        tot = (tot == UINT64_MAX ||
                               cc == UINT64_MAX)
                                  ? UINT64_MAX
                                  : tot + cc;
                    }
                    if (tot < best_alt) {
                        best_alt = tot;
                        alt_sc = sc2;
                        alt_q = qi;
                    }
                }
            {
                int field_alt =
                    base_field || alt_sc != 0 || alt_q != 0;
                int ext_alt =
                    b01_on ||
                    (field_alt &&
                     (win_quant[3] != 0 || alt_q >= 2 ||
                      win_scheme[3] >= 4));
                int64_t charge =
                    (int64_t)(ext8 - ext_alt) +
                    (int64_t)(1 - field_alt) * 2;
                if (tot8 == UINT64_MAX ||
                    (best_alt != UINT64_MAX &&
                     (int64_t)tot8 +
                            charge * 8 * (int64_t)COST_SCALE >=
                         (int64_t)best_alt)) {
                    win_scheme[2] = alt_sc;
                    win_quant[2] = alt_q;
                }
            }
        }
        /* v22 ext2 post-pass (exact frames only): tail 5
         * and the per-stream EG-order choices are charged
         * the ext2 byte (plus the ext byte when it would
         * not otherwise be written) against their exact
         * pooled gains. EG alternatives re-cost the
         * winning scheme's counts at the shifted order;
         * the pack phase then re-derives frequencies with
         * eg_delta. */
        if (want != 0) {
            int scheme_field0 =
                (win_scheme[0] | win_scheme[1] |
                 win_scheme[2] | win_scheme[3] |
                 win_quant[0] | win_quant[1] | win_quant[2] |
                 win_quant[3]) != 0;
            int ext_base0 =
                b01_on ||
                (scheme_field0 &&
                 (win_quant[3] != 0 || win_quant[2] >= 2 ||
                  win_scheme[3] == 4 || win_scheme[2] == 8));
            uint64_t charge =
                (uint64_t)(ext_base0 ? 1 : 2) * 8 * COST_SCALE;
            /* EG bits live in ext2 and require the scheme
             * field (the decoder rejects them without it),
             * so adopting a nonzero eg_delta on an
             * all-base/unquantized frame also forces the
             * 2-byte scheme field; charge it in the EG
             * decision below. Tail 5 implies scheme_field0,
             * so its charge is unchanged. */
            uint64_t eg_charge =
                charge + (scheme_field0
                              ? 0
                              : (uint64_t)2 * 8 * COST_SCALE);
            int ext2_paid = win_scheme[3] == 5 &&
                            force_scheme[3] == 5;
            if (win_scheme[3] == 5 &&
                force_scheme[3] != 5) {
                uint64_t tot5 = 0, best_alt = UINT64_MAX;
                int alt_sc = 4, alt_q = 0;
                for (ji = 0; ji < njobs; ji++) {
                    uint64_t cc = cjobs[ji].scheme_cost[3][5]
                                                       [win_quant[3]];
                    tot5 = (tot5 == UINT64_MAX ||
                            cc == UINT64_MAX)
                               ? UINT64_MAX
                               : tot5 + cc;
                }
                for (sc2 = 0; sc2 < 5; sc2++)
                    for (qi2 = 0; qi2 < stream_nquant[3];
                         qi2++) {
                        int qi = stream_quant_idx[3][qi2];
                        uint64_t tot = 0;
                        for (ji = 0; ji < njobs; ji++) {
                            uint64_t cc =
                                cjobs[ji].scheme_cost[3][sc2]
                                                     [qi];
                            tot = (tot == UINT64_MAX ||
                                   cc == UINT64_MAX)
                                      ? UINT64_MAX
                                      : tot + cc;
                        }
                        if (tot < best_alt) {
                            best_alt = tot;
                            alt_sc = sc2;
                            alt_q = qi;
                        }
                    }
                if (tot5 == UINT64_MAX ||
                    tot5 + charge >= best_alt) {
                    win_scheme[3] = alt_sc;
                    win_quant[3] = alt_q;
                } else {
                    ext2_paid = 1;
                }
            }
            {
                static const int eg_alt[4][2] = {
                    { -1, 0 }, { -1, 0 }, { 1, 0 }, { -1, 1 }
                };
                uint64_t gain_tot = 0;
                int best_delta[4] = { 0, 0, 0, 0 };
                uint64_t best_table[ZVX_NDOM][4];
                int ai;
                memset(best_table, 0, sizeof(best_table));
                for (si2 = 0; si2 < 4; si2++) {
                    int sc = win_scheme[si2];
                    int qshift =
                        stream_quant_shift[si2][win_quant[si2]];
                    uint64_t base_cost = 0, best_cost;
                    for (ji = 0; ji < njobs; ji++) {
                        uint64_t cc =
                            cjobs[ji].scheme_cost[si2][sc]
                                                 [win_quant[si2]];
                        base_cost =
                            (base_cost == UINT64_MAX ||
                             cc == UINT64_MAX)
                                ? UINT64_MAX
                                : base_cost + cc;
                    }
                    best_cost = base_cost;
                    for (ai = 0; ai < 2; ai++) {
                        int delta = eg_alt[si2][ai];
                        uint64_t tot = 0;
                        uint64_t tabs[ZVX_NDOM] = { 0, 0, 0,
                                                    0, 0 };
                        if (delta == 0)
                            continue;
                        for (ji = 0; ji < njobs; ji++) {
                            uint64_t tab = 0;
                            uint64_t cc = exact_cost_counts(
                                cjobs[ji].scheme_counts[si2]
                                                       [sc],
                                cjobs[ji].present_ok
                                    ? cjobs[ji]
                                          .npresent[si2][sc]
                                    : new_streams[si2]
                                          .scheme_nctx[sc],
                                new_streams[si2].nsyms,
                                new_streams[si2].nsyms,
                                cost_bits, NULL, NULL, NULL,
                                NULL, &tab,
                                new_streams[si2].kind,
                                new_streams[si2].eg_order -
                                    qshift + delta,
                                new_streams[si2].count_order,
                                qshift,
                                cjobs[ji].present_ok
                                    ? cjobs[ji]
                                          .present[si2][sc]
                                    : NULL,
                                NULL);
                            if (cjobs[ji].present_ok &&
                                cc != UINT64_MAX) {
                                uint64_t empty =
                                    (uint64_t)(
                                        new_streams[si2]
                                                .scheme_nctx[sc] -
                                        cjobs[ji]
                                            .npresent[si2][sc]) *
                                    (new_streams[si2].kind ==
                                             TSET_BINARY
                                         ? 2
                                         : 1) *
                                    (uint64_t)COST_SCALE;
                                cc += empty;
                                tab += empty;
                            }
                            tabs[cjobs[ji].dom] = tab;
                            tot = (tot == UINT64_MAX ||
                                   cc == UINT64_MAX)
                                      ? UINT64_MAX
                                      : tot + cc;
                        }
                        if (tot < best_cost) {
                            best_cost = tot;
                            best_delta[si2] = delta;
                            for (dom = 0; dom < ZVX_NDOM;
                                 dom++)
                                best_table[dom][si2] =
                                    tabs[dom];
                        }
                    }
                    if (best_delta[si2] != 0 &&
                        base_cost != UINT64_MAX)
                        gain_tot += base_cost - best_cost;
                }
                if (gain_tot > (ext2_paid ? 0 : eg_charge)) {
                    for (si2 = 0; si2 < 4; si2++) {
                        eg_delta[si2] = best_delta[si2];
                        if (best_delta[si2] != 0)
                            for (dom = 0; dom < ZVX_NDOM;
                                 dom++)
                                if (present[dom])
                                    scheme_table_dom
                                        [dom][si2]
                                        [win_scheme[si2]]
                                        [win_quant[si2]] =
                                        best_table[dom][si2];
                    }
                }
            }
        }
        for (dom = 0; dom < ZVX_NDOM; dom++) {
            table_old[dom] = scheme ? table234[dom]
                                    : table60[dom];
            table_new[dom] = 0;
            if (present[dom])
                for (si2 = 0; si2 < 4; si2++)
                    table_new[dom] +=
                        scheme_table_dom[dom][si2]
                                        [win_scheme[si2]]
                                        [win_quant[si2]];
        }

        /* Pack the chosen scheme's and the new mode's
         * frequencies for the rANS encode loop, per
         * transform in parallel (pack_dom_job). */
        njobs = 0;
        for (dom = 0; dom < ZVX_NDOM; dom++) {
            int nctx = scheme ? ZVX_NCTX234 : ZVX_NCTX60;
            if (!present[dom])
                continue;
            freq_used[dom] =
                (scheme ? freq[dom] : freq60[dom]) +
                (size_t)(old_quant * 4 + old_eg + 2) *
                    (size_t)(scheme ? ZVX_NCTX234
                                    : ZVX_NCTX60) *
                    dom_nsyms(dom);
            if (cjobs[0].present_ok && want != 1) {
                /* Empty old rows were never costed; zero
                 * their stale frequencies (assembly). */
                const uint16_t *plist =
                    scheme ? cjobs[0].old_present234
                           : cjobs[0].old_present60;
                int nplist = scheme
                                 ? cjobs[0].old_npresent234
                                 : cjobs[0].old_npresent60;
                uint8_t seen[234] = { 0 };
                int pi2, c3;
                for (pi2 = 0; pi2 < nplist; pi2++)
                    seen[plist[pi2]] = 1;
                for (c3 = 0; c3 < nctx; c3++)
                    if (!seen[c3])
                        memset(freq_used[dom] +
                                   (size_t)c3 *
                                       dom_nsyms(dom),
                               0,
                               (size_t)dom_nsyms(dom) *
                                   sizeof(uint16_t));
            }
            if (want != 1) {
                packed_fc[dom] = (uint32_t *)scratch_get(
                    &arena->pfc[dom],
                    (size_t)nctx * 1024 * sizeof(uint32_t));
                if (packed_fc[dom] == NULL)
                    goto done;
            }
            if (want != 0) {
                pfc_new[dom] = (uint32_t *)scratch_get(
                    &arena->pfc_new[dom],
                    (size_t)PFC_TOTAL * sizeof(uint32_t));
                if (pfc_new[dom] == NULL)
                    goto done;
            }
            pjobs[njobs].dom = dom;
            pjobs[njobs].uni = (size_t)w * h >= 262144;
            pjobs[njobs].scheme = scheme;
            for (si2 = 0; si2 < 4; si2++) {
                pjobs[njobs].win_scheme[si2] = win_scheme[si2];
                pjobs[njobs].win_quant[si2] = win_quant[si2];
                pjobs[njobs].eg_delta[si2] = eg_delta[si2];
                pjobs[njobs].local_scheme[si2] =
                    local_scheme[dom][si2];
                pjobs[njobs].local_quant[si2] =
                    local_quant[dom][si2];
            }
            pjobs[njobs].want = want;
            pjobs[njobs].freq_used = freq_used[dom];
            pjobs[njobs].freq_new = freq_new[dom];
            pjobs[njobs].pool_new = pool_new[dom];
            pjobs[njobs].scheme_scratch = scheme_scratch[dom];
            pjobs[njobs].packed_fc = packed_fc[dom];
            pjobs[njobs].pfc_new = pfc_new[dom];
            njobs++;
        }
        parallel_jobs(pjobs, sizeof(pack_job), (size_t)njobs,
                      pack_dom_job);
    }

    /* Per-tile cross-entropies under both modes, then the
     * entropy-mode choice by exact costing: tables of the
     * transforms with a coded tile under that mode, plus
     * per tile min(raw bytes, qent bytes + stream
     * overhead). Ties go to the old mode. (The 9-byte tile
     * headers, length prefixes, mask and mode/MV section
     * are common to both modes.) */
    for (t = 0; t < ntiles; t++) {
        jobs[t].packed_fc = packed_fc[jobs[t].dom];
        jobs[t].pfc_new = pfc_new[jobs[t].dom];
        jobs[t].scheme = scheme;
        jobs[t].edge_variant = edge_variant;
        {
            int si2;
            for (si2 = 0; si2 < 4; si2++)
                jobs[t].win_scheme[si2] = win_scheme[si2];
        }
    }
    parallel_jobs(jobs, sizeof(tile_enc_job), ntiles, tile_qent);
    {
        uint64_t total_old = 0, total_new = 0;
        int coded_old[ZVX_NDOM] = { 0, 0, 0, 0, 0 };
        int coded_new[ZVX_NDOM] = { 0, 0, 0, 0, 0 };
        for (t = 0; t < ntiles; t++) {
            size_t n = (size_t)jobs[t].tw * jobs[t].th * 3;
            uint64_t bo = (jobs[t].qent_old + 8 * COST_SCALE - 1) /
                              (8 * COST_SCALE) +
                          TILE_STREAM_OLD;
            uint64_t bn = (jobs[t].qent_new + 8 * COST_SCALE - 1) /
                              (8 * COST_SCALE) +
                          TILE_STREAM_NEW;
            if (!jobs[t].raw_old)
                coded_old[jobs[t].dom] = 1;
            if (!jobs[t].raw_new)
                coded_new[jobs[t].dom] = 1;
            total_old += bo < n ? bo : n;
            total_new += bn < n ? bn : n;
        }
        for (dom = 0; dom < ZVX_NDOM; dom++) {
            if (coded_old[dom])
                total_old += table_old[dom] / (8 * COST_SCALE);
            if (coded_new[dom])
                total_new += table_new[dom] / (8 * COST_SCALE);
        }
        /* v19 scheme/quant field (2 bytes, present iff any
         * scheme/quant is nonzero, or a v22 EG delta is:
         * the ext2 EG bits require the field). */
        if ((win_scheme[0] | win_scheme[1] | win_scheme[2] |
             win_scheme[3] | win_quant[0] | win_quant[1] |
             win_quant[2] | win_quant[3] |
             eg_delta[0] | eg_delta[1] | eg_delta[2] |
             eg_delta[3]) != 0)
            total_new += 2;
        if (b01_on ||
            (eg_delta[0] | eg_delta[1] | eg_delta[2] |
             eg_delta[3]) != 0 ||
            ((win_scheme[0] | win_scheme[1] | win_scheme[2] |
              win_scheme[3] | win_quant[0] | win_quant[1] |
              win_quant[2] | win_quant[3]) != 0 &&
             (win_quant[3] != 0 || win_quant[2] >= 2 ||
              win_scheme[3] >= 4 || win_scheme[2] == 8)))
            total_new += 1; /* ext byte */
        if (win_scheme[3] == 5 ||
            (eg_delta[0] | eg_delta[1] | eg_delta[2] |
             eg_delta[3]) != 0)
            total_new += 1; /* v22 ext2 byte */
        if (old_quant != 0 || old_eg != 0)
            total_old += 1; /* old quant/EG field */
        if (want >= 0) {
            uint64_t total_hint = want ? total_new : total_old;
            uint64_t est_other = 0;
            int trigger = 0;
            ent_mode = want;
            if (check && state != NULL) {
                uint64_t raw_total = 0;
                const char *pe = getenv("ZVX_ENT_CHECK_PCT");
                long pct = pe ? atol(pe) : 2;
                if (pct < 0)
                    pct = 0;
                if (pct > 50)
                    pct = 50;
                for (t = 0; t < ntiles; t++)
                    raw_total += (uint64_t)jobs[t].tw *
                                 jobs[t].th * 3;
                est_other = qent_sample / (8 * COST_SCALE) +
                    (uint64_t)ntiles *
                        (want ? TILE_STREAM_OLD : TILE_STREAM_NEW);
                /* No trigger when the estimate reaches the
                 * raw size AND the hinted total is already
                 * at/below raw: the other mode would fall
                 * back to raw tiles too (noise), so an exact
                 * redo cannot win anything. But if the
                 * hinted total exceeds raw (its pooled
                 * tables dominate on small frames) while the
                 * other mode would go raw with no tables,
                 * the redo can win -- trigger then too. */
                trigger = (est_other < raw_total &&
                           est_other * 100 <
                               total_hint *
                                   (uint64_t)(100 + pct)) ||
                          (raw_total < total_hint &&
                           est_other >= raw_total);
                if (est_other > raw_total)
                    est_other = raw_total;
            }
            if (getenv("ZVX_ENT_LOG") != NULL)
                fprintf(stderr,
                        "ent key=%d want=%d check=%d total_old=%llu "
                        "total_new=%llu est_other=%llu trigger=%d "
                        "ent=%d scheme=%d\n",
                        keyframe, want, check,
                        (unsigned long long)total_old,
                        (unsigned long long)total_new,
                        (unsigned long long)est_other, trigger,
                        ent_mode, scheme);
            if (trigger) {
                /* Sampled estimate says the other mode may
                 * win: redo the frame exact-costing both. */
                want = -1;
                check = 0;
                scheme = 0;
                for (dom = 0; dom < ZVX_NDOM; dom++) {
                    present[dom] = 0;
                    pool[dom] = NULL;
                    pool_new[dom] = NULL;
                    table_old[dom] = 0;
                    table_new[dom] = 0;
                }
                continue;
            }
        } else {
            ent_mode = total_new < total_old ? 1 : 0;
            if (getenv("ZVX_ENT_LOG") != NULL)
                fprintf(stderr,
                        "ent key=%d want=-1 check=0 total_old=%llu "
                        "total_new=%llu est_other=0 trigger=0 "
                        "ent=%d scheme=%d\n",
                        keyframe,
                        (unsigned long long)total_old,
                        (unsigned long long)total_new, ent_mode,
                        scheme);
        }
    }
    break;
    } /* redo loop */
    if (state != NULL) {
        if (want < 0) {
            state->mode = ent_mode;
            state->since_exact = 0;
        } else {
            state->since_exact++;
        }
    }

    /* Phase B: rANS encode per tile in the chosen mode.
     * Lane gate (v23, widened v0.47): a small tile
     * (<= 16384 pixels) whose estimated coded size (qent
     * bytes + stream overhead) is under 1024 bytes uses
     * 1 rANS lane, and a tile under 4096 bytes 2 lanes
     * instead of 4 (tile header bits
     * 4..5: 0 = 4 lanes, 1 = 2, 2 = 1, 3 reserved),
     * saving 8 header bytes per stream where the flush
     * dominates; larger tiles keep 4 lanes for decode
     * ILP. ZVX_LANES=1/2/4 forces the count (tests). */
    {
        const char *le = getenv("ZVX_LANES");
        int force_lanes = le != NULL ? atoi(le) : 0;
        if (force_lanes != 1 && force_lanes != 2 &&
            force_lanes != 4)
            force_lanes = 0;
        for (t = 0; t < ntiles; t++) {
            uint64_t est = ent_mode
                ? (jobs[t].qent_new + 8 * COST_SCALE - 1) /
                          (8 * COST_SCALE) +
                      TILE_STREAM_NEW
                : (jobs[t].qent_old + 8 * COST_SCALE - 1) /
                          (8 * COST_SCALE) +
                      TILE_STREAM_OLD;
            jobs[t].ent_mode = ent_mode;
            jobs[t].lanes = force_lanes != 0
                                ? force_lanes
                                : est < 1024 &&
                                          (uint64_t)jobs[t].tw *
                                                  jobs[t].th <=
                                              16384
                                      ? 1
                                : est < 4096 ? 2 : 4;
#if ZVX_CODEC24
            /* Adaptive-sign trial (codec24): new-mode frames
             * of at least 64K pixels (below that the sign
             * table is small and old mode usually wins; the
             * trial pass would cost more than it saves).
             * ZVX_SIGN_AD=0 disables, =force trials any size
             * and picks adaptive whenever representable
             * (measurement). Exact choice below keeps every
             * non-forced frame no larger than rANS sign. */
            {
                const char *sa = getenv("ZVX_SIGN_AD");
                jobs[t].sign_trial =
                    ent_mode && jobs[t].lanes == 4 &&
                    (sa == NULL
                         ? (size_t)w * h >= 65536
                         : strcmp(sa, "0") != 0);
                jobs[t].sign_ad_len = 0;
            }
#if ZVX_CODEC25
            /* Adaptive-flag trial (codec25): same gate as
             * the sign trial (new-mode, 4-lane tiles, frame
             * >= 64K pixels). ZVX_FLAG_AD=0 disables,
             * =force trials any size and picks adaptive
             * whenever representable (measurement). Exact
             * choice below keeps every non-forced frame no
             * larger than the rANS flag+sign streams. */
            {
                const char *fa = getenv("ZVX_FLAG_AD");
                jobs[t].flag_trial =
                    ent_mode && jobs[t].lanes == 4 &&
                    (fa == NULL
                         ? (size_t)w * h >= 65536
                         : strcmp(fa, "0") != 0);
                jobs[t].flag_ad_len = 0;
            }
#endif
#endif
        }
    }
#if ZVX_CODEC24
    {
        /* v0.57 sign skip speculation: only when every tile
         * is a coded, 4-lane, adaptive-trialling new-mode
         * tile (the bound's preconditions) and either the
         * previous frame's adaptive stream won (state hint),
         * adaptive is forced, or ZVX_SIGN_AD_SKIP=1 forces
         * the speculation for measurement (=0 disables it).
         * A wrong speculation costs one unskipped redo of
         * the skipped tiles; it can never change the bytes
         * (see sign_rans_lb). */
        const char *sk = getenv("ZVX_SIGN_AD_SKIP");
        const char *sa = getenv("ZVX_SIGN_AD");
        int speculate = ent_mode && ntiles > 0 &&
                        (sk == NULL || strcmp(sk, "0") != 0) &&
                        ((sk != NULL && strcmp(sk, "1") == 0) ||
                         (sa != NULL &&
                          strcmp(sa, "force") == 0) ||
                         (state != NULL &&
                          (state->sign_ad_hint == 1 ||
                           state->sign_ad_hint == 2)));
        if (speculate) {
            for (t = 0; t < ntiles; t++)
                if (!jobs[t].sign_trial ||
                    jobs[t].lanes != 4 || jobs[t].raw_new)
                    speculate = 0;
        }
        for (t = 0; t < ntiles; t++) {
            jobs[t].sign_skip = speculate;
            jobs[t].sign_skipped = 0;
        }
    }
#endif
    parallel_jobs(jobs, sizeof(tile_enc_job), ntiles, tile_phase_b);
    for (t = 0; t < ntiles; t++)
        if (jobs[t].failed)
            goto done;

#if ZVX_CODEC24
    /* Adaptive sign/flag exact choice (codec24 sign,
     * codec25 flag): compare the actual adaptive streams
     * (plus the shared ext3 signalling and any scheme/ext
     * bytes they force, charged once) against the actual
     * rANS streams plus the table set(s) they replace,
     * jointly over the four combinations (neither / sign /
     * flag / both); the cheapest strictly wins, ties keep
     * the simpler combination, so no frame regresses. A
     * stream is available only when every coded tile
     * trialled it (4 lanes, coded, stream produced); raw
     * tiles are unchanged either way. The v0.57 sign-skip
     * bound charges the full signalling to sign alone,
     * which is conservative when flag also picks adaptive
     * (the marginal signalling is then zero), so a proved
     * bound still proves sign belongs in the optimum. */
    if (ent_mode) {
        const char *sa = getenv("ZVX_SIGN_AD");
        int force_ad = sa != NULL && strcmp(sa, "force") == 0;
#if ZVX_CODEC25
        const char *fa = getenv("ZVX_FLAG_AD");
        int force_flag = fa != NULL && strcmp(fa, "force") == 0;
#else
        int force_flag = 0;
#endif
        size_t ad_total = 0, rans_total = 0;
        size_t flag_ad_total = 0, flag_rans_total = 0;
        /* Per-combo tile-length uvarint prefix totals
         * (neither/sign/flag/both): splicing can grow a
         * tile across a uvarint boundary, and that byte
         * belongs in the exact choice. */
        size_t tile_prefix[4] = { 0, 0, 0, 0 };
        int sign_bound_proved = 0;
        int sign_redid = 0;
        {
            /* v0.57: tiles that skipped the rANS sign step
             * hold a placeholder instead of a sign stream,
             * so the exact comparison below cannot run on
             * them. Keep the skip only when the provable
             * bound (sign_rans_lb + the exact sign table
             * sets, charged exactly as below) proves the
             * adaptive total strictly smaller; otherwise
             * redo the skipped tiles unskipped first. The
             * adaptive total and signalling charge here
             * must match the exact block below. */
            size_t n_skipped = 0, n_coded = 0, n_raw = 0;
            uint64_t nz_total = 0;
            int all_trialled2 = 1;
            int coded_dom2[ZVX_NDOM] = { 0, 0, 0, 0, 0 };
            for (t = 0; t < ntiles; t++) {
                if (jobs[t].raw) {
                    n_raw++;
                    continue;
                }
                n_coded++;
                nz_total += jobs[t].nz;
                coded_dom2[jobs[t].dom] = 1;
                if (jobs[t].sign_skipped)
                    n_skipped++;
                if (!jobs[t].sign_trial ||
                    jobs[t].sign_ad_len == 0)
                    all_trialled2 = 0;
            }
            if (n_skipped != 0) {
                size_t lb_total = 0;
                if (all_trialled2 && n_raw == 0 &&
                    n_skipped == n_coded) {
                    if (force_ad) {
                        sign_bound_proved = 1;
                    } else {
                        size_t ad2 = 0;
                        int scheme_base =
                            (win_scheme[0] | win_scheme[1] |
                             win_scheme[2] | win_scheme[3] |
                             win_quant[0] | win_quant[1] |
                             win_quant[2] | win_quant[3] |
                             eg_delta[0] | eg_delta[1] |
                             eg_delta[2] | eg_delta[3]) != 0;
                        int ext_base =
                            b01_on ||
                            (scheme_base &&
                             (win_quant[3] != 0 ||
                              win_quant[2] >= 2 ||
                              win_scheme[3] == 4 ||
                              win_scheme[2] == 8)) ||
                            (scheme_base &&
                             (win_scheme[3] == 5 ||
                              (eg_delta[0] | eg_delta[1] |
                               eg_delta[2] | eg_delta[3]) !=
                                  0));
                        for (t = 0; t < ntiles; t++) {
                            size_t v = jobs[t].sign_ad_len;
                            size_t lb = 1;
                            while (v >= 128) {
                                lb++;
                                v >>= 7;
                            }
                            ad2 += lb + jobs[t].sign_ad_len;
                        }
                        ad2 += 1 + (scheme_base ? 0 : 2) +
                               (ext_base ? 0 : 1);
                        lb_total = sign_rans_lb(
                            (const uint32_t **)pool_new,
                            freq_new, scheme_scratch,
                            coded_dom2, win_scheme[2],
                            (size_t)w * h >= 262144, n_coded,
                            nz_total);
                        if (lb_total != 0) {
                            for (dom = 0; dom < ZVX_NDOM;
                                 dom++) {
                                int qshift, eg_order, c;
                                size_t set_bits = 0;
                                if (!coded_dom2[dom])
                                    continue;
                                qshift =
                                    stream_quant_shift[2]
                                                      [win_quant[2]];
                                eg_order =
                                    new_streams[2].eg_order +
                                    eg_delta[2] - qshift;
                                if (eg_order < 0)
                                    eg_order = 0;
                                for (c = 0;
                                     c < sign_scheme_nctx
                                             [win_scheme[2]];
                                     c++)
                                    set_bits += table_bits(
                                        freq_new[dom] +
                                            new_streams[2]
                                                .nf_off +
                                            (size_t)c * 2,
                                        2, TSET_BINARY, eg_order,
                                        0, qshift);
                                lb_total += (set_bits + 7) / 8;
                            }
                            sign_bound_proved =
                                ad2 < lb_total;
                        }
                        if (getenv("ZVX_SIGN_AD_LOG") !=
                            NULL)
                            fprintf(stderr,
                                    "sign_skip ad=%llu "
                                    "lb=%llu proved=%d\n",
                                    (unsigned long long)ad2,
                                    (unsigned long long)
                                        lb_total,
                                    sign_bound_proved);
                    }
                }
                if (!sign_bound_proved) {
                    sign_redid = 1;
                    for (t = 0; t < ntiles; t++)
                        if (jobs[t].sign_skipped) {
                            jobs[t].sign_skip = 0;
                            tile_phase_b(&jobs[t]);
                            if (jobs[t].failed)
                                goto done;
                        }
                }
            }
            (void)sign_redid;
        }
        int any_coded_ad = 0, sign_trialled = 1;
        int flag_trialled = 1;
        int coded_dom_ad[ZVX_NDOM] = { 0, 0, 0, 0, 0 };
        for (t = 0; t < ntiles; t++) {
            size_t p2 = 1;
            uint32_t slen = 0, flen = 0;
            int si2;
            if (jobs[t].raw)
                continue;
            any_coded_ad = 1;
            coded_dom_ad[jobs[t].dom] = 1;
            if (!jobs[t].sign_trial || jobs[t].sign_ad_len == 0)
                sign_trialled = 0;
            if (!jobs[t].flag_trial || jobs[t].flag_ad_len == 0)
                flag_trialled = 0;
            for (si2 = 0; si2 < 3; si2++) {
                if (read_uvarint(jobs[t].scratch, jobs[t].len,
                                 &p2, &slen) != 0) {
                    sign_trialled = 0;
                    flag_trialled = 0;
                } else if (si2 < 2) {
                    if (si2 == 0)
                        flen = slen;
                    p2 += slen;
                }
            }
            /* slen is the sign stream, flen the flag stream */
            {
                size_t v = slen, lb = 1;
                size_t sign_rans_field, sign_ad_field;
                size_t flag_rans_field, flag_ad_field;
                ptrdiff_t d_sign, d_flag;
                int ci2;
                while (v >= 128) { lb++; v >>= 7; }
                sign_rans_field = lb + slen;
                rans_total += sign_rans_field;
                v = jobs[t].sign_ad_len; lb = 1;
                while (v >= 128) { lb++; v >>= 7; }
                sign_ad_field = lb + jobs[t].sign_ad_len;
                ad_total += sign_ad_field;
                v = flen; lb = 1;
                while (v >= 128) { lb++; v >>= 7; }
                flag_rans_field = lb + flen;
                flag_rans_total += flag_rans_field;
                v = jobs[t].flag_ad_len; lb = 1;
                while (v >= 128) { lb++; v >>= 7; }
                flag_ad_field = lb + jobs[t].flag_ad_len;
                flag_ad_total += flag_ad_field;
                d_sign = (ptrdiff_t)sign_ad_field -
                         (ptrdiff_t)sign_rans_field;
                d_flag = (ptrdiff_t)flag_ad_field -
                         (ptrdiff_t)flag_rans_field;
                for (ci2 = 0; ci2 < 4; ci2++) {
                    /* combos order: neither, sign, flag,
                     * both (matches the choice below) */
                    ptrdiff_t len2 = (ptrdiff_t)jobs[t].len +
                        ((ci2 == 1 || ci2 == 3) ? d_sign : 0) +
                        ((ci2 >= 2) ? d_flag : 0);
                    size_t vv = (size_t)len2, plb = 1;
                    while (vv >= 128) { plb++; vv >>= 7; }
                    tile_prefix[ci2] += plb;
                }
            }
        }
        if (any_coded_ad && (sign_trialled || flag_trialled)) {
            int scheme_base =
                (win_scheme[0] | win_scheme[1] | win_scheme[2] |
                 win_scheme[3] | win_quant[0] | win_quant[1] |
                 win_quant[2] | win_quant[3] | eg_delta[0] |
                 eg_delta[1] | eg_delta[2] | eg_delta[3]) != 0;
            int ext_base =
                b01_on ||
                (scheme_base &&
                 (win_quant[3] != 0 || win_quant[2] >= 2 ||
                  win_scheme[3] == 4 || win_scheme[2] == 8)) ||
                (scheme_base &&
                 (win_scheme[3] == 5 ||
                  (eg_delta[0] | eg_delta[1] | eg_delta[2] |
                   eg_delta[3]) != 0));
            /* ext3 byte + forced scheme field / ext byte,
             * charged once when either stream picks adaptive.
             * A coded mode section may also force ext via a
             * variant, which only lowers the true charge. */
            size_t signalling = 1 + (scheme_base ? 0 : 2) +
                                (ext_base ? 0 : 1);
            int si_ad;
            for (si_ad = 0; si_ad < 4; si_ad += 2) {
                /* si 0 = flag, si 2 = sign: add the table
                 * set bytes each adaptive stream replaces. */
                size_t *rans_p = si_ad == 0 ? &flag_rans_total
                                            : &rans_total;
                if (si_ad == 0 ? !flag_trialled
                               : !sign_trialled)
                    continue;
                for (dom = 0; dom < ZVX_NDOM; dom++) {
                    int qshift, eg_order, c;
                    size_t set_bits = 0;
                    if (!coded_dom_ad[dom])
                        continue;
                    qshift = stream_quant_shift[si_ad]
                                               [win_quant[si_ad]];
                    eg_order = new_streams[si_ad].eg_order +
                               eg_delta[si_ad] - qshift;
                    if (eg_order < 0)
                        eg_order = 0;
                    for (c = 0;
                         c < new_streams[si_ad].scheme_nctx
                                 [win_scheme[si_ad]];
                         c++)
                        set_bits += table_bits(
                            freq_new[dom] +
                                new_streams[si_ad].nf_off +
                                (size_t)c * 2,
                            2, TSET_BINARY, eg_order, 0, qshift);
                    *rans_p += (set_bits + 7) / 8;
                }
            }
            {
                /* Joint exact choice over the four
                 * combinations, evaluated in simplicity
                 * order with a strict improvement test.
                 * Unavailable streams contribute their rANS
                 * cost to every combination (a constant,
                 * omitted); a bound-proved or forced stream
                 * must pick adaptive. */
                static const int combos[4][2] = {
                    { 0, 0 }, { 1, 0 }, { 0, 1 }, { 1, 1 }
                };
                size_t best_cost = (size_t)-1;
                int ci;
                for (ci = 0; ci < 4; ci++) {
                    int pick_sign = combos[ci][0];
                    int pick_flag = combos[ci][1];
                    size_t cost;
                    if (pick_sign && !sign_trialled)
                        continue;
                    if (pick_flag && !flag_trialled)
                        continue;
                    if (!pick_sign &&
                        ((force_ad && sign_trialled) ||
                         sign_bound_proved))
                        continue;
                    if (!pick_flag && force_flag &&
                        flag_trialled)
                        continue;
                    cost = (pick_sign || pick_flag)
                               ? signalling
                               : 0;
                    if (sign_trialled)
                        cost += pick_sign ? ad_total
                                          : rans_total;
                    if (flag_trialled)
                        cost += pick_flag ? flag_ad_total
                                          : flag_rans_total;
                    cost += tile_prefix[ci];
                    if (cost < best_cost) {
                        best_cost = cost;
                        sign_adaptive = pick_sign;
                        flag_adaptive = pick_flag;
                    }
                }
            }
            if (state != NULL && !force_ad) {
                /* v0.57 hint state machine (see codec23.h):
                 * a bound-proved skip keeps speculating; an
                 * adaptive win after a redo means the bound
                 * is too weak for this content, so back off
                 * for 32 adaptive frames before retrying; a
                 * plain adaptive win arms the skip (unless
                 * backing off); an rANS win disarms it. */
                if (!sign_adaptive)
                    state->sign_ad_hint = 0;
                else if (sign_bound_proved)
                    state->sign_ad_hint = 1;
                else if (sign_redid)
                    state->sign_ad_hint = 34;
                else if (state->sign_ad_hint > 2)
                    state->sign_ad_hint--;
                else
                    state->sign_ad_hint = 1;
            }
            if (getenv("ZVX_SIGN_AD_LOG") != NULL ||
                getenv("ZVX_FLAG_AD_LOG") != NULL)
                fprintf(stderr,
                        "sign_ad ad=%llu rans=%llu pick=%d "
                        "flag_ad ad=%llu rans=%llu pick=%d "
                        "scheme=%d,%d,%d,%d\n",
                        (unsigned long long)ad_total,
                        (unsigned long long)rans_total,
                        sign_adaptive,
                        (unsigned long long)flag_ad_total,
                        (unsigned long long)flag_rans_total,
                        flag_adaptive, win_scheme[0],
                        win_scheme[1], win_scheme[2],
                        win_scheme[3]);
        } else if (state != NULL && sign_redid &&
                   !sign_adaptive) {
            /* Redo happened but no exact comparison could
             * run (a trial failed): do not speculate again
             * next frame. */
            state->sign_ad_hint = 0;
        }
    }
#endif

    /* Assembly: header, mode/MV section, transform mask,
     * pooled tables (only transforms with a coded tile),
     * tiles in raster order. The mode/MV section is coded
     * (v19 arithmetic stream) when that is strictly smaller
     * than the raw v18 bitmaps, raw otherwise; the choice
     * is made here so frame flag bit 4 can carry it. */
    {
        size_t blk2;
        mode_coded_len = 0;
        mode_raw_len = 0;
        if (predicted) {
            size_t ninter2 = 0, mv_bytes = 0;
            for (blk2 = 0; blk2 < nblocks; blk2++) {
                if (modes[blk2] != 0) {
                    uint32_t bx2 = (uint32_t)(blk2 % bw);
                    uint32_t by2 = (uint32_t)(blk2 / bw);
                    int pmx2, pmy2;
                    ninter2++;
                    mv_predictor(modes, mvs, bw, bx2, by2,
                                 &pmx2, &pmy2);
                    if (mvs[blk2 * 2] != pmx2 ||
                        mvs[blk2 * 2 + 1] != pmy2) {
                        uint32_t zx = zigzag(mvs[blk2 * 2] - pmx2);
                        uint32_t zy =
                            zigzag(mvs[blk2 * 2 + 1] - pmy2);
                        mv_bytes += (zx >= 128 ? 2 : 1) +
                                    (zy >= 128 ? 2 : 1);
                    }
                }
            }
            mode_raw_len = (nblocks + 7) / 8 +
                           (ninter2 + 7) / 8 + mv_bytes;
            mode_scratch = (uint8_t *)malloc(mode_raw_len + 16);
            mode_same_of = (uint8_t *)malloc(nblocks);
            if (mode_scratch != NULL && mode_same_of != NULL) {
                size_t cl = mode_section_encode_var(
                    modes, mvs, bw, bh, mode_scratch,
                    mode_raw_len, mode_same_of, 0);
                size_t prefix = 1, v = cl;
                while (v >= 128) {
                    prefix++;
                    v >>= 7;
                }
                if (cl != 0 && cl + prefix < mode_raw_len)
                    mode_coded_len = cl;
                /* Variants 1 (v21), 2a/2b (v22): exact
                 * choice, charging the ext byte (and the
                 * ext2 byte for 2a/2b) when they would not
                 * otherwise be written. */
                {
                    uint8_t *var_scratch =
                        (uint8_t *)malloc(mode_raw_len + 16);
                    if (var_scratch != NULL) {
                        int any_coded2 = 0;
                        size_t t3;
                        int ext_base, ext2_base, var;
                        size_t best_len = mode_coded_len
                                              ? mode_coded_len +
                                                    prefix
                                              : mode_raw_len;
                        for (t3 = 0; t3 < ntiles; t3++)
                            if (!jobs[t3].raw)
                                any_coded2 = 1;
                        ext2_base = any_coded2 && ent_mode &&
                            (win_scheme[3] == 5 ||
                             (eg_delta[0] | eg_delta[1] |
                              eg_delta[2] | eg_delta[3]) != 0);
                        ext_base = any_coded2 &&
                            (b01_on || ext2_base ||
                             (ent_mode &&
                              (win_scheme[0] | win_scheme[1] |
                               win_scheme[2] | win_scheme[3] |
                               win_quant[0] | win_quant[1] |
                               win_quant[2] | win_quant[3]) != 0 &&
                              (win_quant[3] != 0 ||
                               win_quant[2] >= 2 ||
                               win_scheme[3] == 4 ||
                               win_scheme[2] == 8)));
                        for (var = 1; var <= 3; var++) {
                            size_t cv = mode_section_encode_var(
                                modes, mvs, bw, bh, var_scratch,
                                mode_raw_len, mode_same_of, var);
                            size_t pv = 1, vv = cv, tot;
                            while (vv >= 128) {
                                pv++;
                                vv >>= 7;
                            }
                            tot = cv + pv +
                                  (ext_base ? 0 : 1) +
                                  (var >= 2 && !ext2_base ? 1 : 0);
                            if (cv != 0 && tot < best_len) {
                                memcpy(mode_scratch, var_scratch,
                                       cv);
                                mode_coded_len = cv;
                                mode_variant = var;
                                best_len = tot;
                            }
                        }
                        free(var_scratch);
                    }
                }
            }
        }
    }
    /* v21: frame payload starts at the flag byte; w/h come
     * from the container descriptor (was u32 w, u32 h). */
    /* Frame flag bit 3: a 2-byte scheme/quant field
     * follows (new mode with at least one non-base scheme,
     * nonzero quant, or nonzero EG delta -- the ext2 EG
     * bits are rejected without the field, so an EG-only
     * frame must still write it; the post-pass and
     * total_new charge the 2 bytes). All-base unquantized
     * new-mode frames with base EG orders omit it. */
    {
        int scheme_field =
            ent_mode &&
            (sign_adaptive || flag_adaptive ||
             win_scheme[0] | win_scheme[1] | win_scheme[2] |
             win_scheme[3] | win_quant[0] | win_quant[1] |
             win_quant[2] | win_quant[3] |
             eg_delta[0] | eg_delta[1] | eg_delta[2] |
             eg_delta[3]) != 0;
        int ext2_field =
            (scheme_field &&
             (win_scheme[3] == 5 ||
              (eg_delta[0] | eg_delta[1] | eg_delta[2] |
               eg_delta[3]) != 0)) ||
            mode_variant >= 2;
        int ext_field = (scheme_field &&
                         (win_quant[3] != 0 ||
                          win_quant[2] >= 2 ||
                          win_scheme[3] == 4 ||
                          win_scheme[2] == 8)) ||
                        mode_variant || b01_on || ext2_field ||
                        sign_adaptive || flag_adaptive;
        int old_field =
            !ent_mode && (old_quant != 0 || old_eg != 0);
        int any_coded = 0;
        {
            /* No coded tile: no tables are written, so
             * the scheme/quant field would be dead bytes
             * (noise frames); omit it. */
            size_t t2;
            for (t2 = 0; t2 < ntiles; t2++)
                if (!jobs[t2].raw)
                    any_coded = 1;
            if (!any_coded) {
                scheme_field = 0;
                ext2_field = mode_variant >= 2;
                ext_field = mode_variant != 0;
                old_field = 0;
            }
        }
        out[0] = (uint8_t)((predicted ? 0x01 : 0x00) |
                           (ent_mode ? 0x04
                                     : (scheme ? 0x02 : 0x00)) |
                           ((scheme_field || old_field)
                                ? 0x08
                                : 0x00) |
                           (mode_coded_len ? 0x10 : 0x00) |
                           (uint8_t)(edge_variant << 5) |
                           (ext_field ? 0x80 : 0x00));
        pos = 1;
        if (old_field) {
            /* v22 old field: quant index bits 0..2, EG
             * choice bits 3..4 (0 = k, 1 = k-1, 2 = k+1),
             * bits 5..7 reserved. */
            if (pos + 1 > out_cap)
                goto done;
            out[pos++] = (uint8_t)(
                (unsigned)old_quant |
                ((unsigned)(old_eg == -2 ? 3 : old_eg < 0 ? 1 : old_eg > 0 ? 2 : 0)
                 << 3));
        }
        if (scheme_field) {
            /* v19 field (little-endian): flag scheme bits
             * 0..2, sign scheme 3..5, mag scheme 6..8,
             * tail scheme 9..10, flag quant index 11..12,
             * sign quant index 13, mag quant index 14..15.
             * win_scheme/win_quant are in stream order
             * flag/mag/sign/tail. */
            unsigned field =
                (unsigned)win_scheme[0] |
                ((unsigned)(win_scheme[2] == 8 ? 3 : win_scheme[2]) << 3) |
                ((unsigned)win_scheme[1] << 6) |
                ((unsigned)(win_scheme[3] > 3 ? 3 :
                             win_scheme[3]) << 9) |
                ((unsigned)win_quant[0] << 11) |
                ((unsigned)(win_quant[2] & 1) << 13) |
                ((unsigned)win_quant[1] << 14);
            if (pos + 2 > out_cap)
                goto done;
            out[pos++] = (uint8_t)(field & 0xffu);
            out[pos++] = (uint8_t)(field >> 8);
        }
        if (ext_field) {
            /* Ext byte: tail quant index bits 0..1, sign
             * quant index high bit 2, mode variant1 bit 3,
             * tail scheme 4 bit 4, RGB branch-0/1 term
             * bit 5, sign scheme 8 bit 6, ext2 present bit 7.
             * Written after the old-quant/scheme field in
             * any mode. */
            if (pos + 1 > out_cap)
                goto done;
            out[pos++] = (uint8_t)(
                ((sign_adaptive || flag_adaptive)
                     ? 3u |
                           ((unsigned)(win_quant[2] >> 1) << 2)
                     : scheme_field
                     ? (unsigned)win_quant[3] |
                           ((unsigned)(win_quant[2] >> 1) << 2)
                     : 0u) |
                (mode_variant == 1 ? 0x08u : 0u) |
                ((scheme_field && win_scheme[3] == 4)
                     ? 0x10u
                     : 0u) |
                ((b01_on && any_coded) ? 0x20u : 0u) |
                ((scheme_field && win_scheme[2] == 8)
                     ? 0x40u
                     : 0u) |
                (ext2_field ? 0x80u : 0u));
        }
        if (sign_adaptive || flag_adaptive) {
            /* codec24/25 ext3 byte (ext tail-quant bits = 3):
             * bit 0 sign-adaptive, bits 1..2 tail quant,
             * bit 3 flag-adaptive (codec25). */
            if (pos + 1 > out_cap)
                goto done;
            out[pos++] = (uint8_t)(
                (sign_adaptive ? 1u : 0u) |
                ((unsigned)win_quant[3] << 1) |
                (flag_adaptive ? 8u : 0u));
        }
        if (ext2_field) {
            /* v22 ext2 byte: tail EG choice bits 0..1
             * (0 = k, 1 = k-1, 2 = k+1), sign EG+1 bit 2,
             * mag EG-1 bit 3, flag EG-1 bit 4, tail
             * scheme 5 bit 5, mode variant2a bit 6,
             * variant2b bit 7. */
            if (pos + 1 > out_cap)
                goto done;
            out[pos++] = (uint8_t)(
                (scheme_field
                     ? (unsigned)(eg_delta[3] < 0
                                      ? 1
                                      : eg_delta[3] > 0 ? 2 : 0) |
                           (eg_delta[2] > 0 ? 0x04u : 0u) |
                           (eg_delta[1] < 0 ? 0x08u : 0u) |
                           (eg_delta[0] < 0 ? 0x10u : 0u) |
                           (win_scheme[3] == 5 ? 0x20u : 0u)
                     : 0u) |
                (mode_variant == 2 ? 0x40u : 0u) |
                (mode_variant == 3 ? 0x80u : 0u));
        }
    }

    if (predicted && mode_coded_len != 0) {
        /* Coded mode/MV section (v19): uvarint length, then
         * the arithmetic stream. */
        if (write_uvarint(out, out_cap, &pos,
                          (uint32_t)mode_coded_len) != 0 ||
            pos + mode_coded_len > out_cap)
            goto done;
        memcpy(out + pos, mode_scratch, mode_coded_len);
        pos += mode_coded_len;
    } else if (predicted) {
        /* Raw mode/MV section, identical to v9/v10/v18. */
        size_t blk, ninter = 0, mode_bytes, same_bytes;
        for (blk = 0; blk < nblocks; blk++)
            if (modes[blk] != 0)
                ninter++;
        mode_bytes = (nblocks + 7) / 8;
        same_bytes = (ninter + 7) / 8;
        if (pos + mode_bytes + same_bytes > out_cap)
            goto done;
        memset(out + pos, 0, mode_bytes + same_bytes);
        {
            size_t inter_idx = 0;
            for (blk = 0; blk < nblocks; blk++) {
                if (modes[blk] == 0)
                    continue;
                out[pos + blk / 8] |=
                    (uint8_t)(1u << (blk % 8));
                {
                    uint32_t bx = (uint32_t)(blk % bw);
                    uint32_t by = (uint32_t)(blk / bw);
                    int pmx, pmy;
                    mv_predictor(modes, mvs, bw, bx, by, &pmx,
                                 &pmy);
                    if (mvs[blk * 2] == pmx &&
                        mvs[blk * 2 + 1] == pmy)
                        out[pos + mode_bytes + inter_idx / 8] |=
                            (uint8_t)(1u << (inter_idx % 8));
                }
                inter_idx++;
            }
        }
        pos += mode_bytes + same_bytes;
        for (blk = 0; blk < nblocks; blk++) {
            uint32_t bx, by;
            int pmx, pmy, same;
            if (modes[blk] == 0)
                continue;
            bx = (uint32_t)(blk % bw);
            by = (uint32_t)(blk / bw);
            mv_predictor(modes, mvs, bw, bx, by, &pmx, &pmy);
            same = (mvs[blk * 2] == pmx &&
                    mvs[blk * 2 + 1] == pmy);
            if (!same) {
                if (write_uvarint(out, out_cap, &pos,
                                  zigzag(mvs[blk * 2] - pmx)) != 0 ||
                    write_uvarint(out, out_cap, &pos,
                                  zigzag(mvs[blk * 2 + 1] - pmy)) != 0)
                    goto done;
            }
        }
    }

    {
        /* Pooled tables for transforms with a coded tile:
         * old mode one set of 60/234 tables, new mode the
         * flag/mag/sign/tail sets in that order. v16: each
         * set is ONE packed bitstream (byte-aligned only at
         * the end of the set); per context: binary sets the
         * esc-min code, magnitude sets empty-escape + bitmap
         * + EG8 freqs, generic sets empty-escape + EG count
         * + EG0 gaps + EGk freqs, last present freq derived
         * from the 4096 sum in all generic/magnitude sets. */
        int coded_dom[ZVX_NDOM] = { 0, 0, 0, 0, 0 };
        uint8_t mask = 0;
        size_t tables_len = 0;
        int si, nsets = ent_mode ? 4 : 1;

        for (t = 0; t < ntiles; t++)
            if (!jobs[t].raw)
                coded_dom[jobs[t].dom] = 1;
        for (dom = 0; dom < ZVX_NDOM; dom++) {
            if (!coded_dom[dom])
                continue;
            mask |= (uint8_t)(1u << dom);
            for (si = 0; si < nsets; si++) {
                if ((sign_adaptive && si == 2) ||
                    (flag_adaptive && si == 0))
                    continue; /* codec24/25: no adaptive table */
                int nctx = ent_mode
                               ? new_streams[si]
                                     .scheme_nctx[win_scheme[si]]
                               : (scheme ? ZVX_NCTX234
                                         : ZVX_NCTX60);
                int nsyms = ent_mode ? new_streams[si].nsyms
                                     : dom_nsyms(dom);
                int kind = ent_mode ? new_streams[si].kind
                                    : TSET_GENERIC;
                int qshift = ent_mode
                                 ? stream_quant_shift
                                       [si][win_quant[si]]
                                 : old_quant_shift[old_quant];
                int eg_order =
                    (ent_mode ? new_streams[si].eg_order +
                                    eg_delta[si]
                              : 4 + old_eg) -
                    qshift;
                if (eg_order < 0)
                    eg_order = 0;
                int count_order =
                    ent_mode ? new_streams[si].count_order : 0;
                const uint16_t *freqs =
                    !ent_mode ? freq_used[dom]
                              : freq_new[dom] +
                                    new_streams[si].nf_off;
                size_t set_bits = 0;
                int c;
                for (c = 0; c < nctx; c++)
                    set_bits += table_bits(
                        freqs + (size_t)c * nsyms, nsyms, kind,
                        eg_order, count_order, qshift);
                tables_len += (set_bits + 7) / 8;
            }
        }
        if (pos + 1 + tables_len > out_cap)
            goto done;
        out[pos++] = mask;
        for (dom = 0; dom < ZVX_NDOM; dom++) {
            if (!coded_dom[dom])
                continue;
            for (si = 0; si < nsets; si++) {
                if ((sign_adaptive && si == 2) ||
                    (flag_adaptive && si == 0))
                    continue; /* codec24/25: no adaptive table */
                int nctx = ent_mode
                               ? new_streams[si]
                                     .scheme_nctx[win_scheme[si]]
                               : (scheme ? ZVX_NCTX234
                                         : ZVX_NCTX60);
                int nsyms = ent_mode ? new_streams[si].nsyms
                                     : dom_nsyms(dom);
                int kind = ent_mode ? new_streams[si].kind
                                    : TSET_GENERIC;
                int qshift = ent_mode
                                 ? stream_quant_shift
                                       [si][win_quant[si]]
                                 : old_quant_shift[old_quant];
                int eg_order =
                    (ent_mode ? new_streams[si].eg_order +
                                    eg_delta[si]
                              : 4 + old_eg) -
                    qshift;
                if (eg_order < 0)
                    eg_order = 0;
                int count_order =
                    ent_mode ? new_streams[si].count_order : 0;
                const uint16_t *freqs =
                    !ent_mode ? freq_used[dom]
                              : freq_new[dom] +
                                    new_streams[si].nf_off;
                bit_writer bw2;
                int c, s2;
                bw2.buf = out + pos;
                bw2.byte_pos = 0;
                bw2.acc = 0;
                bw2.acc_bits = 0;
                for (c = 0; c < nctx; c++) {
                    const uint16_t *frow =
                        freqs + (size_t)c * nsyms;
                    uint16_t present_syms[ZVX_SYMS_YCOCG];
                    int npresent = 0, j;
                    int prev = -1;
                    for (s2 = 0; s2 < nsyms; s2++)
                        if (frow[s2] != 0)
                            present_syms[npresent++] =
                                (uint16_t)s2;
                    if (kind == TSET_BINARY) {
                        int psize = 4096 >> qshift;
                        int f1 = frow[1];
                        int f1q = f1 >> qshift;
                        int v = f1q < psize - f1q
                                    ? f1q
                                    : psize - f1q;
                        if (v == 0) {
                            bw_put_bits(&bw2, 0, 1);
                            bw_put_bits(&bw2,
                                        f1 == 4096 ? 1u : 0u, 1);
                        } else {
                            bw_put_bits(&bw2, 1, 1);
                            bw_put_egk(&bw2, (uint32_t)v - 1u,
                                       eg_order);
                            if (v != psize / 2)
                                bw_put_bits(
                                    &bw2,
                                    f1q > psize / 2 ? 1u : 0u,
                                    1);
                        }
                    } else if (npresent == 0) {
                        bw_put_bits(&bw2, 0, 1);
                    } else if (kind == TSET_MAG) {
                        uint32_t bitmap = 0;
                        bw_put_bits(&bw2, 1, 1);
                        for (j = 0; j < npresent; j++)
                            bitmap |= 1u << (present_syms[j] - 1);
                        bw_put_bits(&bw2, bitmap, 8);
                        for (j = 0; j + 1 < npresent; j++)
                            bw_put_egk(
                                &bw2,
                                ((uint32_t)
                                     frow[present_syms[j]] >>
                                 qshift) -
                                    1u,
                                eg_order);
                    } else {
                        bw_put_bits(&bw2, 1, 1);
                        bw_put_egk(&bw2,
                                   (uint32_t)npresent - 1u,
                                   count_order);
                        for (j = 0; j < npresent; j++) {
                            s2 = present_syms[j];
                            bw_put_eg(
                                &bw2,
                                (uint32_t)(s2 - prev - 1));
                            if (j + 1 < npresent)
                                bw_put_egk(
                                    &bw2,
                                    ((uint32_t)frow[s2] >>
                                     qshift) -
                                        1u,
                                    eg_order);
                            prev = s2;
                        }
                    }
                }
                pos += bw_finish(&bw2);
            }
        }
    }

    for (t = 0; t < ntiles; t++) {
        if ((sign_adaptive || flag_adaptive) &&
            !jobs[t].raw) {
            /* codec24/25: splice the adaptive flag/sign
             * stream(s) in place of the rANS stream(s);
             * the other sub-stream bytes are copied
             * verbatim. */
            size_t p2 = 1, field_off[3], stream_off[3];
            size_t tail_off, new_len;
            uint32_t slen[3] = { 0, 0, 0 };
            int si2;
            for (si2 = 0; si2 < 3; si2++) {
                field_off[si2] = p2;
                if (read_uvarint(jobs[t].scratch, jobs[t].len,
                                 &p2, &slen[si2]) != 0)
                    goto done;
                stream_off[si2] = p2;
                p2 += slen[si2];
            }
            tail_off = p2;
            new_len = 1 + (jobs[t].len - tail_off);
            for (si2 = 0; si2 < 3; si2++) {
                int ad = (si2 == 0 && flag_adaptive) ||
                         (si2 == 2 && sign_adaptive);
                if (ad) {
                    size_t v = si2 == 0
                                   ? jobs[t].flag_ad_len
                                   : jobs[t].sign_ad_len;
                    size_t lb = 1;
                    while (v >= 128) { lb++; v >>= 7; }
                    new_len += lb + (si2 == 0
                                         ? jobs[t].flag_ad_len
                                         : jobs[t].sign_ad_len);
                } else {
                    new_len += (stream_off[si2] -
                                field_off[si2]) +
                               slen[si2];
                }
            }
            if (write_uvarint(out, out_cap, &pos,
                              (uint32_t)new_len) != 0 ||
                pos + new_len > out_cap)
                goto done;
            out[pos++] = jobs[t].scratch[0];
            for (si2 = 0; si2 < 3; si2++) {
                int ad = (si2 == 0 && flag_adaptive) ||
                         (si2 == 2 && sign_adaptive);
                if (!ad) {
                    size_t seg = (stream_off[si2] -
                                  field_off[si2]) +
                                 slen[si2];
                    memcpy(out + pos,
                           jobs[t].scratch + field_off[si2],
                           seg);
                    pos += seg;
                } else if (si2 == 0) {
                    if (write_uvarint(
                            out, out_cap, &pos,
                            (uint32_t)jobs[t].flag_ad_len) != 0)
                        goto done;
                    memcpy(out + pos,
                           (uint8_t *)jobs[t].counts,
                           jobs[t].flag_ad_len);
                    pos += jobs[t].flag_ad_len;
                } else {
                    if (write_uvarint(
                            out, out_cap, &pos,
                            (uint32_t)jobs[t].sign_ad_len) != 0)
                        goto done;
                    memcpy(out + pos,
                           jobs[t].sign_skipped
                               ? jobs[t].scratch + 48 +
                                     2 * (size_t)jobs[t].tw *
                                         jobs[t].th * 3
                               : (uint8_t *)jobs[t].tmp,
                           jobs[t].sign_ad_len);
                    pos += jobs[t].sign_ad_len;
                }
            }
            memcpy(out + pos, jobs[t].scratch + tail_off,
                   jobs[t].len - tail_off);
            pos += jobs[t].len - tail_off;
            continue;
        }
        /* v20: uvarint tile length (was u32). */
        if (write_uvarint(out, out_cap, &pos,
                          (uint32_t)jobs[t].len) != 0 ||
            pos + jobs[t].len > out_cap)
            goto done;
        memcpy(out + pos, jobs[t].scratch, jobs[t].len);
        pos += jobs[t].len;
    }
    result = pos;

done:
    free(mode_scratch);
    free(mode_same_of);
    if (arena_cached)
        arena->busy = 0;
    else
        enc_arena_free(arena);
    return result;
}

size_t zvx_codec23_encode_frame(const uint8_t *rgb, const uint8_t *ref,
                               int keyframe, uint32_t w, uint32_t h,
                               uint8_t *out, size_t out_cap)
{
    return zvx_codec23_encode_frame_hint(rgb, ref, keyframe, w, h,
                                         out, out_cap, NULL);
}

int zvx_codec23_decode_frame(const uint8_t *data, size_t len,
                            const uint8_t *ref, uint8_t *rgb,
                            uint32_t w, uint32_t h)
{
    int predicted, scheme, dom, ent_mode, mode_coded = 0;
    int sign_adaptive = 0; /* codec24 adaptive sign frame */
    int flag_adaptive = 0; /* codec25 adaptive flag frame */
    int mode_variant = 0;
#if ZVX_CODEC24
    pthread_once(&tables_once, tables_init); /* sad_prob_tab */
#endif
    int b01_on = 0;
    int edge_variant = 1;
    int win_scheme[4] = { 0, 0, 0, 0 };
    int win_quant[4] = { 0, 0, 0, 0 };
    int eg_delta[4] = { 0, 0, 0, 0 };
    int old_quant = 0;
    int old_eg = 0;
    int flag_nctx = 0, sign_nctx = 0, mag_nctx = 0,
        tail_nctx = 0;
    size_t pos = 1;
    uint32_t bw, bh, nblocks;
    uint8_t *modes = NULL;
    int16_t *mvs = NULL;
    tile_job *jobs = NULL;
    uint16_t *stab[ZVX_NDOM] = { NULL, NULL, NULL, NULL, NULL };
    uint32_t *fc[ZVX_NDOM] = { NULL, NULL, NULL, NULL, NULL };
    uint16_t *bin_f0[ZVX_NDOM] = { NULL, NULL, NULL, NULL, NULL };
    uint16_t *tail_stab[ZVX_NDOM] = { NULL, NULL, NULL, NULL, NULL };
    uint32_t *tail_fc[ZVX_NDOM] = { NULL, NULL, NULL, NULL, NULL };
    uint8_t *mag_coarse[ZVX_NDOM] = { NULL, NULL, NULL, NULL, NULL };
    uint32_t *mag_fc_c[ZVX_NDOM] = { NULL, NULL, NULL, NULL, NULL };
    uint16_t *tail_coarse[ZVX_NDOM] = { NULL, NULL, NULL, NULL, NULL };
    uint16_t *old_coarse[ZVX_NDOM] = { NULL, NULL, NULL, NULL, NULL };
    size_t ntiles, t = 0;
    uint32_t ty, tx;
    int rc = -1;
    int have_trec = 0;
    dec_arena local_arena;
    dec_arena *arena;
    int arena_cached = 0;

    if (data == NULL || rgb == NULL || !dims_valid(w, h) || len < 1)
        return -1;
    /* v21 payload: flag byte first (no u32 w/h). */
    predicted = (data[0] & 0x01) != 0;
    scheme = (data[0] & 0x02) != 0;
    ent_mode = (data[0] & 0x04) != 0;
    mode_coded = (data[0] & 0x10) != 0;
    mode_variant = 0;
    edge_variant = (data[0] >> 5) & 0x03;
    if (mode_coded && !predicted)
        return -1; /* coded mode section only when predicted */
    if (ent_mode && scheme)
        return -1; /* scheme bit must be zero in new mode */
    /* v21: bit 7 = ext byte after old-quant/scheme field,
     * in any mode. */
    if (!ent_mode && (data[0] & 0x08) != 0) {
        /* v22 old field: quant index bits 0..2 (0..5),
         * EG choice bits 3..4 (0 = k, 1 = k-1, 2 = k+1,
         * 3 = k-2), bits 5..7 reserved. */
        int egc;
        if (len < 2)
            return -1;
        if ((data[1] & 0xe0) != 0)
            return -1;
        old_quant = data[1] & 0x07;
        egc = (data[1] >> 3) & 0x03;
        if (old_quant > 5)
            return -1;
        old_eg = egc == 1 ? -1 : egc == 2 ? 1 : egc == 3 ? -2 : 0;
        pos = 2;
    }
    if (ent_mode && (data[0] & 0x08) != 0) {
        /* v19 scheme/quant field (see the encoder).
         * Absent field (bit 3 clear) means all-base
         * schemes and no quantization. Reserved scheme
         * values are rejected. */
        unsigned field;
        if (len < 3)
            return -1;
        field = (unsigned)data[1] | ((unsigned)data[2] << 8);
        win_scheme[0] = (int)(field & 7u);
        win_scheme[2] = (int)((field >> 3) & 7u);
        win_scheme[1] = (int)((field >> 6) & 7u);
        win_scheme[3] = (int)((field >> 9) & 3u);
        win_quant[0] = (int)((field >> 11) & 3u);
        win_quant[2] = (int)((field >> 13) & 1u);
        win_quant[1] = (int)((field >> 14) & 3u);
        if (win_scheme[3] > 3)
            return -1;
        pos = 3;
    }
    if ((data[0] & 0x80) != 0) {
        /* Ext byte (see encoder): bit 6 = sign scheme 8,
         * bit 7 = ext2 follows; quant/tail4/sign8 bits
         * need ent mode + scheme field; tail4 (bit 4)
         * requires tail field == 3, sign8 (bit 6)
         * requires sign field == 3. */
        unsigned ext;
        int scheme_field = ent_mode && (data[0] & 0x08) != 0;
        if (pos >= len)
            return -1;
        ext = data[pos];
        if ((ext & 0x03u) > 2 && !ZVX_CODEC24)
            return -1; /* ext3 marker is codec24-only */
        b01_on = (ext & 0x20u) != 0;
        if (!scheme_field && (ext & 0x57u) != 0)
            return -1;
        if (scheme_field) {
            win_quant[3] = (int)(ext & 0x03u);
            win_quant[2] |= (int)((ext >> 2) & 1u) << 1;
            if ((ext & 0x10u) != 0) {
                if (win_scheme[3] != 3)
                    return -1;
                win_scheme[3] = 4;
            }
            if ((ext & 0x40u) != 0) {
                /* Sign 8 (v23): sign field must be 3. */
                if (win_scheme[2] != 3)
                    return -1;
                win_scheme[2] = 8;
            }
        }
        mode_variant = (ext & 0x08u) != 0;
        if (mode_variant && !mode_coded)
            return -1;
        pos++;
        if ((ext & 0x03u) == 3u) {
            /* codec24/25 ext3 byte: bit 0 sign-adaptive,
             * bits 1..2 tail quant index, bit 3
             * flag-adaptive (codec25 only; reserved and
             * rejected in codec24), rest reserved.
             * Requires new mode + scheme field. */
            unsigned ext3;
            if (!scheme_field)
                return -1;
            if (pos >= len)
                return -1;
            ext3 = data[pos++];
            if ((ext3 & (ZVX_CODEC25 ? 0xf0u : 0xf8u)) != 0 ||
                (ext3 & 0x09u) == 0 ||
                ((ext3 >> 1) & 0x03u) > 2)
                return -1;
            win_quant[3] = (int)((ext3 >> 1) & 0x03u);
            sign_adaptive = (ext3 & 0x01u) != 0;
            flag_adaptive = (ext3 & 0x08u) != 0;
        }
        if ((ext & 0x80u) != 0) {
            /* v22 ext2 byte: tail EG bits 0..1 (3
             * reserved), sign EG+1 bit 2, mag EG-1 bit
             * 3, flag EG-1 bit 4, tail5 bit 5, mode
             * variant2a bit 6, variant2b bit 7. EG/tail5
             * bits need the scheme field; tail5 requires
             * tail field == 3 and ext bit 4 clear; mode
             * variants are mutually exclusive and need a
             * coded mode section. */
            unsigned ext2;
            int tail_egc;
            if (pos >= len)
                return -1;
            ext2 = data[pos];
            tail_egc = (int)(ext2 & 0x03u);
            if (tail_egc == 3)
                return -1;
            if (!scheme_field && (ext2 & 0x3fu) != 0)
                return -1;
            if ((ext2 & 0xc0u) == 0xc0u)
                return -1;
            if ((ext2 & 0xc0u) != 0 &&
                (mode_variant || !mode_coded))
                return -1;
            if (scheme_field) {
                eg_delta[3] =
                    tail_egc == 1 ? -1 : tail_egc == 2 ? 1 : 0;
                eg_delta[2] = (ext2 & 0x04u) != 0;
                eg_delta[1] = (ext2 & 0x08u) != 0 ? -1 : 0;
                eg_delta[0] = (ext2 & 0x10u) != 0 ? -1 : 0;
                if ((ext2 & 0x20u) != 0) {
                    if (win_scheme[3] != 3 ||
                        (ext & 0x10u) != 0)
                        return -1;
                    win_scheme[3] = 5;
                }
            }
            if ((ext2 & 0x40u) != 0)
                mode_variant = 2;
            if ((ext2 & 0x80u) != 0)
                mode_variant = 3;
            pos++;
        }
    }
    if (ent_mode) {
        flag_nctx = flag_scheme_nctx[win_scheme[0]];
        mag_nctx = mag_scheme_nctx[win_scheme[1]];
        sign_nctx = sign_scheme_nctx[win_scheme[2]];
        tail_nctx = tail_scheme_nctx[win_scheme[3]];
    }
    if (predicted && ref == NULL)
        return -1;

    memset(&local_arena, 0, sizeof(local_arena));
    arena = &local_arena;
    if ((size_t)w * h <= ARENA_MAX_PIXELS) {
        dec_arena *cached = dec_arena_cached();
        if (cached != NULL && !cached->busy) {
            arena = cached;
            arena->busy = 1;
            arena_cached = 1;
        }
    }

    bw = (w + BLOCK_SIZE - 1) / BLOCK_SIZE;
    bh = (h + BLOCK_SIZE - 1) / BLOCK_SIZE;
    nblocks = bw * bh;

    if (predicted && mode_coded) {
        /* Coded mode/MV section (v19): uvarint length, then
         * the arithmetic stream. */
        uint32_t section_len;
        uint8_t *same_of;
        modes = (uint8_t *)scratch_get(&arena->modes, nblocks);
        mvs = (int16_t *)scratch_get(
            &arena->mvs, (size_t)nblocks * 2 * sizeof(int16_t));
        same_of = (uint8_t *)malloc(nblocks);
        if (modes == NULL || mvs == NULL || same_of == NULL) {
            free(same_of);
            goto done;
        }
        if (read_uvarint(data, len, &pos, &section_len) != 0 ||
            pos + section_len > len ||
            mode_section_decode_var(data + pos, section_len, bw, bh,
                                modes, mvs, same_of, mode_variant) != 0) {
            free(same_of);
            goto done;
        }
        free(same_of);
        pos += section_len;
    } else if (predicted) {
        /* Raw mode/MV section, identical to v9/v10/v18. */
        size_t blk, ninter = 0, mode_bytes, same_bytes;
        const uint8_t *mode_bits, *same_bits;
        size_t inter_idx = 0;
        modes = (uint8_t *)scratch_get(&arena->modes, nblocks);
        mvs = (int16_t *)scratch_get(
            &arena->mvs, (size_t)nblocks * 2 * sizeof(int16_t));
        if (modes == NULL || mvs == NULL)
            goto done;
        mode_bytes = (nblocks + 7) / 8;
        if (pos + mode_bytes > len)
            goto done;
        mode_bits = data + pos;
        pos += mode_bytes;
        for (blk = 0; blk < nblocks; blk++) {
            modes[blk] =
                (uint8_t)((mode_bits[blk / 8] >> (blk % 8)) & 1u);
            mvs[blk * 2] = 0;
            mvs[blk * 2 + 1] = 0;
            if (modes[blk] != 0)
                ninter++;
        }
        same_bytes = (ninter + 7) / 8;
        if (pos + same_bytes > len)
            goto done;
        same_bits = data + pos;
        pos += same_bytes;
        for (blk = 0; blk < nblocks; blk++) {
            uint32_t bx, by;
            int pmx, pmy, same;
            if (modes[blk] == 0)
                continue;
            same = (same_bits[inter_idx / 8] >>
                    (inter_idx % 8)) &
                   1u;
            inter_idx++;
            bx = (uint32_t)(blk % bw);
            by = (uint32_t)(blk / bw);
            mv_predictor(modes, mvs, bw, bx, by, &pmx, &pmy);
            if (same) {
                mvs[blk * 2] = (int16_t)pmx;
                mvs[blk * 2 + 1] = (int16_t)pmy;
            } else {
                uint32_t zx, zy;
                if (read_uvarint(data, len, &pos, &zx) != 0 ||
                    read_uvarint(data, len, &pos, &zy) != 0)
                    goto done;
                /* Legal MV and predictor are both in
                 * [-65, 65], so a legal delta is in
                 * [-130, 130] (zigzag <= 260). */
                if (zx > 260 || zy > 260)
                    goto done;
                mvs[blk * 2] = (int16_t)(pmx + unzigzag(zx));
                mvs[blk * 2 + 1] = (int16_t)(pmy + unzigzag(zy));
            }
            if (mvs[blk * 2] < -65 || mvs[blk * 2] > 65 ||
                mvs[blk * 2 + 1] < -65 || mvs[blk * 2 + 1] > 65)
                goto done;
        }
    }

    /* Transform mask + pooled tables, parsed once and shared
     * read-only across the tile threads. Old mode: coarse
     * bucket map (slot >> 4) plus a slot table filled only
     * in ambiguous buckets; fc packs freq | cum << 13 at a
     * padded stride of 1024. New mode: binary f0 arrays for
     * flag/sign; magnitude has no slot table (coarse bucket
     * map + stride-16 cumulative table + cumulative search
     * over the 9-symbol alphabet, absent symbols storing the
     * next present symbol's cum); tail keeps a slot table
     * filled only in ambiguous 4-slot buckets. All built
     * directly while parsing the table bitstreams. An empty
     * context fails cleanly on a zero frequency. */
    if (pos >= len)
        goto done;
    {
        uint8_t mask = data[pos++];
        /* Table sets to parse per transform: old mode one
         * set (60/234 contexts, dom alphabet, coarse +
         * ambiguous-bucket stab, fc at stride 1024); new
         * mode flag (binary, f0 array), mag (9 symbols,
         * coarse + stride-16 fc, no stab), sign (binary),
         * tail (511 symbols, coarse + ambiguous-bucket
         * tail_stab, tail_fc at fc stride 512). */
        int si, nsets = ent_mode ? 4 : 1;
        if (mask & (uint8_t)~0x1fu)
            goto done;
        have_trec = (mask & 0x1eu) != 0;
        for (dom = 0; dom < ZVX_NDOM; dom++) {
            if ((mask & (1u << dom)) == 0)
                continue;
            if (ent_mode) {
                bin_f0[dom] = (uint16_t *)scratch_get(
                    &arena->bin_f0[dom],
                    (size_t)(flag_nctx + sign_nctx) *
                        sizeof(uint16_t));
                tail_stab[dom] = (uint16_t *)scratch_get(
                    &arena->tail_stab[dom],
                    (size_t)tail_nctx * ZVX_RANS_PROB_SIZE *
                        sizeof(uint16_t));
                tail_fc[dom] = (uint32_t *)scratch_get(
                    &arena->tail_fc[dom],
                    (size_t)tail_nctx * 512 * sizeof(uint32_t));
                mag_coarse[dom] = (uint8_t *)scratch_get(
                    &arena->mag_coarse[dom],
                    (size_t)mag_nctx * 256);
                mag_fc_c[dom] = (uint32_t *)scratch_get(
                    &arena->mag_fc_c[dom],
                    (size_t)mag_nctx * 16 * sizeof(uint32_t));
                tail_coarse[dom] = (uint16_t *)scratch_get(
                    &arena->tail_coarse[dom],
                    (size_t)tail_nctx * 1024 * sizeof(uint16_t));
                if (bin_f0[dom] == NULL || tail_stab[dom] == NULL ||
                    tail_fc[dom] == NULL || mag_coarse[dom] == NULL ||
                    mag_fc_c[dom] == NULL || tail_coarse[dom] == NULL)
                    goto done;
            }
            if (!ent_mode) {
                old_coarse[dom] = (uint16_t *)scratch_get(
                    &arena->old_coarse[dom],
                    (size_t)(scheme ? ZVX_NCTX234
                                     : ZVX_NCTX60) *
                        256 * sizeof(uint16_t));
                if (old_coarse[dom] == NULL)
                    goto done;
            }
            if (!ent_mode) {
                /* Old-mode stab/fc. New mode needs neither:
                 * magnitude resolves through mag_coarse +
                 * mag_fc_c (v0.32). */
                stab[dom] = (uint16_t *)scratch_get(
                    &arena->stab[dom],
                    (size_t)(scheme ? ZVX_NCTX234
                                     : ZVX_NCTX60) *
                        ZVX_RANS_PROB_SIZE * sizeof(uint16_t));
                fc[dom] = (uint32_t *)scratch_get(
                    &arena->fc[dom],
                    (size_t)(scheme ? ZVX_NCTX234
                                     : ZVX_NCTX60) *
                        (dom == DOM_RGB ? 512 : 1024) *
                        sizeof(uint32_t));
                if (stab[dom] == NULL || fc[dom] == NULL)
                    goto done;
            }
            for (si = 0; si < nsets; si++) {
                int nctx, nsyms, fc_stride;
                if ((sign_adaptive && si == 2) ||
                    (flag_adaptive && si == 0))
                    continue; /* codec24/25: no adaptive table */
                int kind, eg_order, count_order;
                int qshift = ent_mode
                                 ? stream_quant_shift
                                       [si][win_quant[si]]
                                 : old_quant_shift[old_quant];
                uint16_t *set_stab = NULL;
                uint32_t *set_fc = NULL;
                uint16_t *set_f0 = NULL;
                bit_reader br;
                int c;
                if (!ent_mode) {
                    nctx = scheme ? ZVX_NCTX234 : ZVX_NCTX60;
                    nsyms = dom_nsyms(dom);
                    set_stab = stab[dom];
                    set_fc = fc[dom];
                    fc_stride = dom == DOM_RGB ? 512 : 1024;
                    kind = TSET_GENERIC;
                    eg_order = 4 + old_eg - qshift;
                    if (eg_order < 0)
                        eg_order = 0;
                    count_order = 0;
                } else if (si == 0) {
                    nctx = flag_nctx;
                    nsyms = 2;
                    set_f0 = bin_f0[dom];
                    fc_stride = 0;
                    kind = TSET_BINARY;
                    eg_order = 8 + eg_delta[0] - qshift;
                    count_order = 0;
                } else if (si == 1) {
                    nctx = mag_nctx;
                    nsyms = ZVX_MAG_SYMS;
                    set_stab = stab[dom];
                    set_fc = fc[dom];
                    fc_stride = 1024;
                    kind = TSET_MAG;
                    eg_order = 8 + eg_delta[1] - qshift;
                    count_order = 0;
                } else if (si == 2) {
                    nctx = sign_nctx;
                    nsyms = 2;
                    set_f0 = bin_f0[dom] + flag_nctx;
                    fc_stride = 0;
                    kind = TSET_BINARY;
                    eg_order = 9 + eg_delta[2] - qshift;
                    count_order = 0;
                } else {
                    nctx = tail_nctx;
                    nsyms = ZVX_TAIL_SYMS;
                    set_stab = tail_stab[dom];
                    set_fc = tail_fc[dom];
                    fc_stride = 512;
                    kind = TSET_GENERIC;
                    eg_order = 3 + eg_delta[3] - qshift;
                    count_order = 2;
                }
                br.data = data;
                br.len = len;
                br.byte_pos = pos;
                br.acc = 0;
                br.acc_bits = 0;
                for (c = 0; c < nctx; c++) {
                    uint32_t count = 0, sum = 0;
                    uint16_t syms[ZVX_SYMS_YCOCG];
                    uint32_t freqs[ZVX_SYMS_YCOCG];
                    uint16_t *stab_c =
                        set_stab != NULL
                            ? set_stab +
                                  (size_t)c * ZVX_RANS_PROB_SIZE
                            : NULL;
                    uint32_t *fc_c =
                        set_fc != NULL
                            ? set_fc + (size_t)c * fc_stride
                            : NULL;
                    if (kind == TSET_BINARY) {
                        int esc = br_get_bit(&br);
                        int f1;
                        if (esc < 0)
                            goto done;
                        if (esc == 0) {
                            int side = br_get_bit(&br);
                            if (side < 0)
                                goto done;
                            f1 = side ? 4096 : 0;
                        } else {
                            uint32_t vm1;
                            int psize = 4096 >> qshift;
                            int v, side = 0;
                            if (br_get_egk(&br, &vm1,
                                           eg_order) != 0)
                                goto done;
                            v = (int)vm1 + 1;
                            if (v > psize / 2)
                                goto done;
                            if (v != psize / 2) {
                                side = br_get_bit(&br);
                                if (side < 0)
                                    goto done;
                            }
                            f1 = (side ? psize - v : v) << qshift;
                        }
                        set_f0[c] = (uint16_t)(4096 - f1);
                        count = (f1 == 0 || f1 == 4096) ? 1 : 2;
                    } else {
                        int esc = br_get_bit(&br);
                        uint32_t e;
                        if (esc < 0)
                            goto done;
                        if (esc == 0) {
                            count = 0;
                        } else if (kind == TSET_MAG) {
                            uint32_t bitmap = 0;
                            int b2;
                            for (b2 = 0; b2 < 8; b2++) {
                                int bit = br_get_bit(&br);
                                if (bit < 0)
                                    goto done;
                                bitmap = (bitmap << 1) |
                                         (uint32_t)bit;
                            }
                            if (bitmap == 0)
                                goto done;
                            for (b2 = 0; b2 < 8; b2++)
                                if (bitmap & (1u << b2))
                                    syms[count++] =
                                        (uint16_t)(b2 + 1);
                            for (e = 0; e + 1 < count; e++) {
                                uint32_t fm1;
                                if (br_get_egk(&br, &fm1,
                                               eg_order) != 0)
                                    goto done;
                                freqs[e] = (fm1 + 1u) << qshift;
                                if (freqs[e] > ZVX_RANS_PROB_SIZE)
                                    goto done;
                                sum += freqs[e];
                                if (sum >= ZVX_RANS_PROB_SIZE)
                                    goto done;
                            }
                            freqs[count - 1] =
                                ZVX_RANS_PROB_SIZE - sum;
                            if (freqs[count - 1] <
                                (uint32_t)(1 << qshift))
                                goto done;
                        } else {
                            uint32_t cm1;
                            int prev = -1;
                            if (br_get_egk(&br, &cm1,
                                           count_order) != 0)
                                goto done;
                            count = cm1 + 1u;
                            if (count > (uint32_t)nsyms)
                                goto done;
                            for (e = 0; e < count; e++) {
                                uint32_t gap;
                                int sym;
                                if (br_get_eg(&br, &gap) != 0)
                                    goto done;
                                sym = prev + 1 + (int)gap;
                                if (sym >= nsyms)
                                    goto done;
                                syms[e] = (uint16_t)sym;
                                prev = sym;
                                if (e + 1 < count) {
                                    uint32_t fm1;
                                    if (br_get_egk(&br, &fm1,
                                                   eg_order) != 0)
                                        goto done;
                                    freqs[e] =
                                        (fm1 + 1u) << qshift;
                                    if (freqs[e] >
                                        ZVX_RANS_PROB_SIZE)
                                        goto done;
                                    sum += freqs[e];
                                    if (sum >=
                                        ZVX_RANS_PROB_SIZE)
                                        goto done;
                                }
                            }
                            freqs[count - 1] =
                                ZVX_RANS_PROB_SIZE - sum;
                            if (freqs[count - 1] <
                                (uint32_t)(1 << qshift))
                                goto done;
                        }
                        if (ent_mode && si == 1) {
                            /* Magnitude: build only the
                             * stride-16 fc row from the (sym,
                             * freq) ranges (v0.35 decode: the
                             * loop resolves magnitudes from
                             * the fc thresholds alone, so the
                             * coarse bucket map is no longer
                             * built -- 256 B of writes per
                             * context per frame saved).
                             * Absent symbols get f = 0 and the
                             * cum of the next present symbol,
                             * which makes the threshold count
                             * exact. An empty context gets an
                             * all-zero row (f = 0: decode
                             * fails on the zero frequency). */
                            uint32_t *fcc = mag_fc_c[dom] +
                                            (size_t)c * 16;
                            if (count == 0) {
                                memset(fcc, 0,
                                       16 * sizeof(uint32_t));
                            } else {
                                uint32_t run = 0;
                                int k = 1;
                                fcc[0] = 0;
                                for (e = 0; e < count; e++) {
                                    while (k < syms[e])
                                        fcc[k++] = run << 13;
                                    fcc[k++] = freqs[e] |
                                               (run << 13);
                                    run += freqs[e];
                                }
                                while (k <= 8)
                                    fcc[k++] = run << 13;
                            }
                        } else if (ent_mode && si == 3) {
                            /* Tail (v0.32): coarse bucket map
                             * from the ranges as above; the
                             * stab row is filled only in the
                             * at most two ambiguous buckets
                             * per symbol (the decode loop's
                             * fallback reads nothing else). */
                            uint16_t *co = tail_coarse[dom] +
                                           (size_t)c * 1024;
                            if (count == 0) {
                                memset(stab_c, 0,
                                       (size_t)ZVX_RANS_PROB_SIZE *
                                           sizeof(uint16_t));
                                fc_c[0] = 0;
                                memset(co, 0,
                                       1024 * sizeof(uint16_t));
                            } else {
                                uint32_t run = 0;
                                memset(co, 0xff,
                                       1024 * sizeof(uint16_t));
                                for (e = 0; e < count; e++) {
                                    uint32_t end =
                                        run + freqs[e];
                                    uint32_t b0 = (run + 3) >> 2;
                                    uint32_t b1 = end >> 2;
                                    uint32_t b, slot;
                                    fc_c[syms[e]] =
                                        freqs[e] | (run << 13);
                                    for (b = b0; b < b1; b++)
                                        co[b] = syms[e];
                                    if (run & 3u) {
                                        uint32_t lim =
                                            (run & ~3u) + 4;
                                        if (lim > end)
                                            lim = end;
                                        for (slot = run;
                                             slot < lim; slot++)
                                            stab_c[slot] =
                                                syms[e];
                                    }
                                    if ((end & 3u) &&
                                        ((end - 1) >> 2 !=
                                             run >> 2 ||
                                         !(run & 3u))) {
                                        for (slot = end & ~3u;
                                             slot < end; slot++)
                                            stab_c[slot] =
                                                syms[e];
                                    }
                                    run = end;
                                }
                            }
                        } else {
                            /* Old mode (v0.32): coarse
                             * 16-slot bucket map (256
                             * uint16 per context) from the
                             * ranges; stab filled only in
                             * ambiguous buckets, as tail. */
                            uint16_t *co = old_coarse[dom] +
                                           (size_t)c * 256;
                            if (count == 0) {
                                memset(co, 0,
                                       256 * sizeof(uint16_t));
                                fc_c[0] = 0;
                            } else {
                                uint32_t run = 0;
                                memset(co, 0xff,
                                       256 * sizeof(uint16_t));
                                for (e = 0; e < count; e++) {
                                    uint32_t end =
                                        run + freqs[e];
                                    uint32_t b0 =
                                        (run + 15) >> 4;
                                    uint32_t b1 = end >> 4;
                                    uint32_t b, slot;
                                    fc_c[syms[e]] =
                                        freqs[e] | (run << 13);
                                    for (b = b0; b < b1; b++)
                                        co[b] = syms[e];
                                    if (run & 15u) {
                                        uint32_t lim =
                                            (run & ~15u) + 16;
                                        if (lim > end)
                                            lim = end;
                                        for (slot = run;
                                             slot < lim; slot++)
                                            stab_c[slot] =
                                                syms[e];
                                    }
                                    if ((end & 15u) &&
                                        ((end - 1) >> 4 !=
                                             run >> 4 ||
                                         !(run & 15u))) {
                                        for (slot = end & ~15u;
                                             slot < end; slot++)
                                            stab_c[slot] =
                                                syms[e];
                                    }
                                    run = end;
                                }
                            }
                        }
                    }
                }
                pos = br_finish(&br);
                if (pos == 0)
                    goto done;
            }
        }
    }

    ntiles = (size_t)tile_cols(w) * tile_rows(h);
    {
        int16_t *trec_all = NULL;
        size_t toff = 0;

        jobs = (tile_job *)scratch_get(
            &arena->jobs, ntiles * sizeof(tile_job));
        if (jobs == NULL)
            goto done;
        /* trec slots only when a coded tile can be in a
         * non-RGB transform (RGB/raw tiles never touch it)
         * and the frame is at or under the arena pixel cap:
         * the mask bit alone must not trigger a frame-sized
         * allocation for a huge frame before any tile is
         * validated. Slots are sized by each tile's own n
         * (summing to w*h*3). Over the cap, or if this
         * allocation fails, trec_all stays NULL and each
         * tile that needs trec mallocs its own (the
         * pre-v0.20 behavior), so neither case fails the
         * decode here. */
        if (have_trec &&
            (size_t)w * h <= ARENA_MAX_PIXELS)
            trec_all = (int16_t *)scratch_get(
                &arena->trec,
                (size_t)w * h * 3 * sizeof(int16_t));
        memset(jobs, 0, ntiles * sizeof(tile_job));
        for (ty = 0; ty < tile_rows(h); ty++) {
            for (tx = 0; tx < tile_cols(w); tx++) {
                uint32_t tlen;
                if (read_uvarint(data, len, &pos, &tlen) != 0)
                    goto done;
                if (tlen > len - pos)
                    goto done;
                jobs[t].data = data + pos;
                jobs[t].len = tlen;
                jobs[t].ref = ref;
                jobs[t].modes = modes;
                jobs[t].mvs = mvs;
                jobs[t].rgb = rgb;
                jobs[t].w = w;
                jobs[t].h = h;
                jobs[t].tx0 = tx * TILE_SIZE;
                jobs[t].ty0 = ty * TILE_SIZE;
                jobs[t].tw = w - tx * TILE_SIZE < TILE_SIZE
                                 ? w - tx * TILE_SIZE
                                 : TILE_SIZE;
                jobs[t].th = h - ty * TILE_SIZE < TILE_SIZE
                                 ? h - ty * TILE_SIZE
                                 : TILE_SIZE;
                jobs[t].scheme = scheme;
                jobs[t].edge_variant = edge_variant;
                jobs[t].b01 = b01_on;
                {
                    int si2;
                    for (si2 = 0; si2 < 4; si2++)
                        jobs[t].win_scheme[si2] =
                            win_scheme[si2];
                }
                jobs[t].ent_mode = ent_mode;
                jobs[t].sign_adaptive = sign_adaptive;
                jobs[t].flag_adaptive = flag_adaptive;
                jobs[t].trec =
                    trec_all != NULL ? trec_all + toff : NULL;
                toff += (size_t)jobs[t].tw * jobs[t].th * 3;
                for (dom = 0; dom < ZVX_NDOM; dom++) {
                    jobs[t].stab[dom] = stab[dom];
                    jobs[t].fc[dom] = fc[dom];
                    jobs[t].bin_f0[dom] = bin_f0[dom];
                    jobs[t].tail_stab[dom] = tail_stab[dom];
                    jobs[t].tail_fc[dom] = tail_fc[dom];
                    jobs[t].mag_coarse[dom] = mag_coarse[dom];
                    jobs[t].mag_fc_c[dom] = mag_fc_c[dom];
                    jobs[t].tail_coarse[dom] = tail_coarse[dom];
                    jobs[t].old_coarse[dom] = old_coarse[dom];
                }
                jobs[t].result = -1;
                pos += tlen;
                t++;
            }
        }
    }
    if (pos != len)
        goto done;

    parallel_jobs(jobs, sizeof(tile_job), ntiles, decode_tile_job);
    rc = 0;
    for (t = 0; t < ntiles; t++)
        if (jobs[t].result != 0)
            rc = -1;

done:
    if (arena_cached)
        arena->busy = 0;
    else
        dec_arena_free(arena);
    return rc;
}

#if ZVX_HAVE_AVX2_RT
/* v0.47: AVX2 intra tile_residuals clones (see dispatch
 * comment). EOF placement shifts no existing function. */
#undef ZVX_ALIGNED64
#define ZVX_ALIGNED64 \
    __attribute__((aligned(64), hot, target("avx2")))
TILE_RESIDUALS_IMPL(tile_residuals_dom_newchk_intra_avx2, 0, 6, 1)
TILE_RESIDUALS_IMPL(tile_residuals_dom_counts_intra_avx2, 0, 3, 1)
TILE_RESIDUALS_IMPL(tile_residuals_dom_new_intra_avx2, 0, 2, 1)
#undef ZVX_ALIGNED64
#define ZVX_ALIGNED64 __attribute__((aligned(64)))
#endif
#undef TILE_RESIDUALS_IMPL

#if ZVX_HAVE_AVX2_RT
/* v0.47 EOF AVX2 clones (exact_cost_counts, fused phase B):
 * appended so no existing function layout shifts. Bodies are
 * verbatim copies of the scalar originals above. */
static uint64_t __attribute__((aligned(64), hot,
    target("avx2,bmi,bmi2"))) exact_cost_counts_avx2(const uint32_t *counts, int nctx,
                                  int nsyms, int stride,
                                  const uint32_t *bits,
                                  uint16_t *freq_out,
                                  uint32_t *derive60,
                                  const uint8_t *ctxmap,
                                  uint64_t *qent_out,
                                  uint64_t *table_out,
                                  int set_kind, int eg_order,
                                  int count_order,
                                  int quant_shift,
                                  const uint16_t *order,
                                  cost_abort *ab)
{
    /* v19: quant_shift > 0 codes every frequency as a
     * multiple of 1 << quant_shift: the allocation below
     * works in divided units (budget psize = 4096 >>
     * quant_shift, eg_order already reduced by the shift),
     * qent prices the scaled frequencies bits[f <<
     * quant_shift], and freq_out receives the scaled
     * frequencies. At shift 0 every value is the v18 one.
     * v16: table cost is in BITS (packed table bitstream),
     * scaled by COST_SCALE like qent. eg_tab is the EGk(freq-1)
     * length table for this set's freq order (3, 4 or 8); the
     * last present symbol's freq is derived, so its EG term
     * is 0. v0.35 encode speed: the normalized row is built
     * locally (one u64 division per present symbol instead of
     * the rANS normalizer's __int128 reciprocal division per
     * context -- the quotients and the sum adjustment are
     * exactly zvx_rans_normalize_freq_present's), qent_norm
     * accumulates during that build, and the freq-opt
     * objective is tracked incrementally through the snap /
     * swap moves (exact integer deltas) instead of
     * re-summing qent and table bits over the present list
     * afterwards. Binary contexts take a dedicated path that
     * reuses the candidate search's proportional split as the
     * normalized row. Every cost, winner and frequency is
     * identical to the v0.34 computation. */
    const uint8_t *eg_tab = eg_order == 0 ? eg0_tab
                            : eg_order == 1 ? eg1_tab
                            : eg_order == 2 ? eg2_tab
                            : eg_order == 3 ? eg3_tab
                            : eg_order == 5 ? eg5_tab
                            : eg_order == 6 ? eg6_tab
                            : eg_order == 7 ? eg7_tab
                            : eg_order == 8 ? eg8_tab
                            : eg_order == 9 ? eg9_tab
                            : eg_order == 10 ? eg10_tab
                                             : eg4_tab;
    const int psize = 4096 >> quant_shift;
    uint64_t qent_tot = 0, table_tot = 0;
    int c, s;
    uint16_t freq_row[ZVX_SYMS_YCOCG];
    uint16_t opt_row[ZVX_SYMS_YCOCG];
    /* Boundary-snap candidate values (largest freq with a
     * given EGk length: (1<<k) * (2^(j+1) - 1)) with their
     * qent/table terms, built once per call. */
    int snap_vals_buf[12];
    const int *snap_vals = snap_vals_buf;
    int nsnap = 0;
    int snap_bits[12], snap_eg[12], vi;
    for (vi = 0; vi < 12; vi++) {
        int v = (1 << eg_order) * ((1 << (vi + 1)) - 1);
        if (v > psize)
            break;
        snap_vals_buf[nsnap++] = v;
    }
    for (vi = 0; vi < nsnap; vi++) {
        snap_bits[vi] = (int)bits[snap_vals[vi] << quant_shift];
        snap_eg[vi] = eg_tab[snap_vals[vi] - 1];
    }
    /* Binary-split boundary candidates (v0.37): the
     * Exp-Golomb boundary splits and their qent/table
     * terms depend only on psize/eg_order, not on the
     * context counts, so they are built once per call
     * instead of per binary context. Order is the
     * original per-context order (bi ascending: b - 1,
     * b, psize - b, psize - b + 1, then 1, psize / 2,
     * psize - 1), and the fstar +- 2 candidates are
     * still evaluated first, so strict-< tie behaviour
     * and the chosen split are identical. */
    int bcand[64], nbcand = 0;
    uint32_t bcand_b0[64], bcand_b1[64];
    uint64_t bcand_tab[64];
    /* v0.41 encode speed: bin_table_bits_q(f1, psize,
     * eg_order) via the EG length table for eg_order
     * (bin_eg_tab[v - 1] is egk_bits(v - 1, eg_order))
     * instead of the clz chain per candidate/context.
     * Same values; no per-call table build (that cost
     * more than it saved on small frames). */
    const uint8_t *bin_eg_tab =
        eg_order == 10 ? eg10_tab
        : eg_order == 9 ? eg9_tab
        : eg_order == 8 ? eg8_tab
        : eg_order == 7 ? eg7_tab
        : eg_order == 6 ? eg6_tab
        : eg_order == 5 ? eg5_tab
        : eg_order == 4 ? eg4_tab
        : eg_order == 3 ? eg3_tab
        : eg_order == 2 ? eg2_tab
        : eg_order == 1 ? eg1_tab
                        : eg0_tab;
#define BIN_TB_Q(f1)                                                    \
    ((f1) == 0 || (f1) == psize                                        \
         ? 2                                                            \
         : ((f1) == psize / 2 || (f1) == psize - psize / 2 ? 0 : 1) +   \
               1 +                                                      \
               bin_eg_tab[((f1) < psize - (f1) ? (f1)                   \
                                               : psize - (f1)) -        \
                          1])
    if (nsyms == 2) {
        int bi;
        for (bi = 0; bi < 12; bi++) {
            int b = (1 << eg_order) * ((1 << bi) - 1) + 1;
            if (b > psize / 2)
                break;
            bcand[nbcand++] = b - 1;
            bcand[nbcand++] = b;
            bcand[nbcand++] = psize - b;
            bcand[nbcand++] = psize - b + 1;
        }
        bcand[nbcand++] = 1;
        bcand[nbcand++] = psize / 2;
        bcand[nbcand++] = psize - 1;
        /* v0.43: drop duplicate candidates (first
         * occurrence kept, so strict-< tie behaviour is
         * unchanged; a duplicate evaluates to the same
         * cost and can never replace the incumbent). */
        {
            int w2 = 0, r2, k2;
            for (r2 = 0; r2 < nbcand; r2++) {
                for (k2 = 0; k2 < w2; k2++)
                    if (bcand[k2] == bcand[r2])
                        break;
                if (k2 == w2)
                    bcand[w2++] = bcand[r2];
            }
            nbcand = w2;
        }
        for (bi = 0; bi < nbcand; bi++) {
            int f1 = bcand[bi];
            if (f1 < 1 || f1 > psize - 1) {
                bcand_tab[bi] = UINT64_MAX;
                bcand_b0[bi] = bcand_b1[bi] = 0;
                continue;
            }
            bcand_b0[bi] = bits[(psize - f1) << quant_shift];
            bcand_b1[bi] = bits[f1 << quant_shift];
            bcand_tab[bi] =
                (uint64_t)bin_table_bits_q(f1, psize,
                                           eg_order) *
                COST_SCALE;
        }
    }

    uint64_t ab_last_qent = 0, ab_last_table = 0;
    {
    int pos;
    for (pos = 0; pos < nctx; pos++) {
        if (ab != NULL && (pos & 31) == 0) {
            uint64_t dq = qent_tot - ab_last_qent;
            uint64_t dt = table_tot - ab_last_table;
            uint64_t pv, pq, best, second;
            int do_abort = 0;
            ab_last_qent = qent_tot;
            ab_last_table = table_tot;
            pv = atomic_fetch_add_explicit(
                     &ab->partial_v,
                     ab->sampled ? dq * 16 + dt : dq + dt,
                     memory_order_relaxed) +
                 (ab->sampled ? dq * 16 + dt : dq + dt);
            pq = atomic_fetch_add_explicit(
                     &ab->partial_qent,
                     ab->sampled ? dq * 16 : dq,
                     memory_order_relaxed) +
                 (ab->sampled ? dq * 16 : dq);
            if (atomic_load_explicit(&ab->aborted,
                                     memory_order_relaxed))
                do_abort = 1;
            else if (ab->qpass == 0) {
                best = atomic_load_explicit(
                    ab->cap_best, memory_order_relaxed);
                second = atomic_load_explicit(
                    ab->cap_second, memory_order_relaxed);
                if (second != UINT64_MAX && pv > second &&
                    pq >= best)
                    do_abort = 1;
            } else {
                /* Strict > only: the (best, best_sc) pair
                 * is published under a mutex but read
                 * lock-free here, so a stale best_sc could
                 * misjudge an exact tie; pv over the
                 * incumbent best cannot win or tie
                 * regardless. */
                best = atomic_load_explicit(
                    ab->cap_best, memory_order_relaxed);
                if (pv > best)
                    do_abort = 1;
            }
            if (do_abort) {
                atomic_store_explicit(&ab->aborted, 1,
                                      memory_order_release);
                if (qent_out != NULL)
                    *qent_out = qent_tot;
                if (table_out != NULL)
                    *table_out = table_tot;
                return COST_ABORTED;
            }
        }
        c = order != NULL ? order[pos] : pos;
        {
        const uint32_t *cc = counts + (size_t)c * stride;
        uint16_t *frow = freq_out ? freq_out + (size_t)c * nsyms
                                  : freq_row;
        if (nsyms == 2 && derive60 == NULL) {
            /* Binary context (flag/sign schemes): the whole
             * computation is the normalized split vs the
             * exact candidate search. */
            uint32_t c0 = cc[0], c1 = cc[1];
            uint64_t total = (uint64_t)c0 + c1;
            int f1_norm, f1_best, fstar;
            uint64_t qent_norm, qent_opt, best;
            size_t table_norm, table_opt;
            if (total == 0) {
                frow[0] = frow[1] = 0;
                table_tot += (uint64_t)2 * COST_SCALE;
                continue;
            }
            if (c0 == 0 || c1 == 0) {
                frow[0] = (uint16_t)(c0 ? 4096 : 0);
                frow[1] = (uint16_t)(c1 ? 4096 : 0);
                /* (single-symbol row is unquantized) */
                table_tot += (uint64_t)2 * COST_SCALE;
                continue;
            }
            {
                /* Normalized row, exactly as the generic
                 * normalizer builds it: rounded proportional
                 * freqs clamped to >= 1, sum adjusted to
                 * 4096 (decrement the largest > 1, ties to
                 * the lowest index; increment the largest). */
                /* One division for both rounded splits:
                 * with A = c1 * psize + total / 2,
                 * f1 = A / total and the c0 numerator is
                 * total * (psize + 1) - A, so
                 * f0 = psize + 1 - f1 - ((A % total != 0) ||
                 * (total & 1)): the c0 numerator is
                 * total * (psize + 1) - A - (total & 1),
                 * since both rounded splits add total / 2
                 * (floor). Identical quotients to the two
                 * div_recip evaluations this replaces
                 * (review-caught: without the odd-total term
                 * f0 was one too large when A % total == 0,
                 * changing the written row on exact cost
                 * ties). */
                uint64_t a1 = (uint64_t)c1 * (uint64_t)psize +
                              total / 2;
                /* Exact quotient via double division plus
                 * integer correction (v0.45 encode speed):
                 * a1 < 2^53 and total are exact in double,
                 * so the rounded quotient is within 1 of
                 * the true one and the two correction
                 * tests make f1 and the remainder exact
                 * for every input; a u64 division per
                 * binary context was a measurable slice of
                 * exact_cost_counts. Same f1/f0. */
                uint64_t q1 = (uint64_t)((double)a1 /
                                         (double)total);
                uint64_t r1;
                if (q1 * total > a1)
                    q1--;
                else if ((q1 + 1) * total <= a1)
                    q1++;
                r1 = a1 - q1 * total;
                int f1 = (int)q1;
                int f0 = psize + 1 - f1 -
                         (int)((r1 != 0) || (total & 1u));
                fstar = f1;
                int sum;
                if (f0 < 1)
                    f0 = 1;
                if (f1 < 1)
                    f1 = 1;
                sum = f0 + f1;
                while (sum > psize) {
                    if (f0 > 1 && f0 >= f1)
                        f0--;
                    else if (f1 > 1)
                        f1--;
                    else
                        return UINT64_MAX;
                    sum--;
                }
                if (sum < psize) {
                    if (f0 >= f1)
                        f0 += psize - sum;
                    else
                        f1 += psize - sum;
                }
                f1_norm = f1;
            }
            qent_norm =
                (uint64_t)c0 *
                    bits[(psize - f1_norm) << quant_shift] +
                (uint64_t)c1 * bits[f1_norm << quant_shift];
            table_norm = (size_t)BIN_TB_Q(f1_norm);
            {
                /* Exact binary split search (see header):
                 * the esc-min table length is constant
                 * between Exp-Golomb boundaries of
                 * v = min(f1, psize-f1) and the
                 * cross-entropy is convex in the split, so
                 * the optimum is at the proportional split
                 * or a boundary. Boundaries are the first
                 * v of each EG length: (1 << eg_order) *
                 * (2^m - 1) + 1. */
                int bi, d;
                best = UINT64_MAX;
                f1_best = f1_norm;
                for (d = -2; d <= 2; d++) {
                    int f1 = fstar + d, f0;
                    uint64_t cost;
                    if (f1 < 1 || f1 > psize - 1)
                        continue;
                    f0 = psize - f1;
                    cost = (uint64_t)c0 *
                               bits[f0 << quant_shift] +
                           (uint64_t)c1 *
                               bits[f1 << quant_shift] +
                           (uint64_t)BIN_TB_Q(f1) *
                               COST_SCALE;
                    if (cost < best) {
                        best = cost;
                        f1_best = f1;
                    }
                }
                for (bi = 0; bi < nbcand; bi++) {
                    uint64_t cost;
                    if (bcand_tab[bi] == UINT64_MAX)
                        continue;
                    /* Already evaluated in the fstar +- 2
                     * loop above (same split, same cost,
                     * strict < cannot replace). */
                    if (bcand[bi] >= fstar - 2 &&
                        bcand[bi] <= fstar + 2)
                        continue;
                    cost = (uint64_t)c0 * bcand_b0[bi] +
                           (uint64_t)c1 * bcand_b1[bi] +
                           bcand_tab[bi];
                    if (cost < best) {
                        best = cost;
                        f1_best = bcand[bi];
                    }
                }
            }
            table_opt = (size_t)BIN_TB_Q(f1_best);
            qent_opt = best - (uint64_t)table_opt * COST_SCALE;
            if (qent_opt + (uint64_t)table_opt * COST_SCALE <
                qent_norm + (uint64_t)table_norm * COST_SCALE) {
                frow[0] = (uint16_t)((psize - f1_best)
                                     << quant_shift);
                frow[1] = (uint16_t)(f1_best << quant_shift);
                qent_tot += qent_opt;
                table_tot += (uint64_t)table_opt * COST_SCALE;
            } else {
                frow[0] = (uint16_t)((psize - f1_norm)
                                     << quant_shift);
                frow[1] = (uint16_t)(f1_norm << quant_shift);
                qent_tot += qent_norm;
                table_tot += (uint64_t)table_norm * COST_SCALE;
            }
            continue;
        }
        {
        uint64_t total = 0;
        uint16_t present[ZVX_SYMS_YCOCG];
        int npresent, j;
        uint64_t qent_norm = 0, qent_opt;
        size_t table_norm, table_opt;
        uint32_t sum = 0;
        npresent = present_scan(cc, nsyms, present, &total);
        if (derive60 != NULL) {
            uint32_t *dst = derive60 + ((size_t)ctxmap[c] << 10);
            for (j = 0; j < npresent; j++)
                dst[present[j]] += cc[present[j]];
        }
        if (total == 0) {
            /* v0.43: with no freq output only present
             * entries of the stack row are ever read, so
             * the zeroing memset is skipped (sampled and
             * EG re-costing paths). */
            if (freq_out != NULL) {
                if (nsyms == 9) {
                    static const uint16_t z9[9] = { 0 };
                    memcpy(frow, z9, sizeof(z9));
                } else
                    memset(frow, 0,
                           (size_t)nsyms * sizeof(uint16_t));
            }
            table_tot += (uint64_t)(set_kind == TSET_BINARY
                                        ? 2
                                        : 1) *
                         COST_SCALE;
            continue;
        }
        if (npresent == 1) {
            /* Single present symbol (v0.37): the
             * normalized row is f = psize at that symbol
             * (the rounded quotient is exactly psize and
             * the sum needs no adjustment), qent is
             * total * bits[4096], and the table length is
             * the table_norm formula below with one
             * present symbol. Same values as the general
             * path, without the division / snap / swap
             * machinery. */
            size_t table1;
            s = present[0];
            if (freq_out != NULL) {
                if (nsyms == 9) {
                    static const uint16_t z9[9] = { 0 };
                    memcpy(frow, z9, sizeof(z9));
                } else
                    memset(frow, 0,
                           (size_t)nsyms * sizeof(uint16_t));
            }
            frow[s] = 4096;
            if (set_kind == TSET_MAG)
                table1 = 1 + 8;
            else if (set_kind == TSET_BINARY)
                table1 = (size_t)BIN_TB_Q(s == 1 ? psize : 0);
            else
                table1 = 1 +
                         (size_t)egk_bits(0, count_order) +
                         (size_t)eg_bits((uint32_t)s);
            qent_tot += (uint64_t)total * bits[4096];
            table_tot += (uint64_t)table1 * COST_SCALE;
            continue;
        }
        /* Normalized row + qent_norm in one present pass
         * (see the function header). */
        if (freq_out != NULL) {
            if (nsyms == 9) {
                static const uint16_t z9[9] = { 0 };
                memcpy(frow, z9, sizeof(z9));
            } else
                memset(frow, 0,
                       (size_t)nsyms * sizeof(uint16_t));
        }
        {
            uint64_t inv = UINT64_MAX / (uint32_t)total;
            for (j = 0; j < npresent; j++) {
                uint32_t f;
                s = present[j];
                f = div_recip((uint64_t)cc[s] *
                                      (uint64_t)psize +
                                  total / 2,
                              (uint32_t)total, inv);
                if (f == 0)
                    f = 1;
                frow[s] = (uint16_t)f;
                sum += f;
                qent_norm +=
                    (uint64_t)cc[s] * bits[f << quant_shift];
            }
        }
        while (sum > (uint32_t)psize) {
            int best = -1;
            for (j = 0; j < npresent; j++) {
                s = present[j];
                if (frow[s] > 1 &&
                    (best < 0 || frow[s] > frow[best]))
                    best = s;
            }
            if (best < 0)
                return UINT64_MAX;
            qent_norm += (uint64_t)((int64_t)cc[best] *
                                    ((int64_t)bits[(frow[best] - 1)
                                                   << quant_shift] -
                                     bits[frow[best]
                                          << quant_shift]));
            frow[best]--;
            sum--;
        }
        if (sum < (uint32_t)psize) {
            int best = -1;
            uint32_t delta = (uint32_t)psize - sum;
            for (j = 0; j < npresent; j++) {
                s = present[j];
                if (best < 0 || frow[s] > frow[best])
                    best = s;
            }
            qent_norm += (uint64_t)((int64_t)cc[best] *
                                    ((int64_t)bits[(frow[best] +
                                                    delta)
                                                   << quant_shift] -
                                     bits[frow[best]
                                          << quant_shift]));
            frow[best] = (uint16_t)(frow[best] + delta);
        }
        /* Table bits of the normalized row (table_bits_present
         * with the EGk freq terms read from eg_tab). */
        if (set_kind == TSET_MAG) {
            table_norm = 1 + 8;
            for (j = 0; j + 1 < npresent; j++)
                table_norm += eg_tab[frow[present[j]] - 1];
        } else if (set_kind == TSET_BINARY) {
            table_norm = (size_t)BIN_TB_Q(frow[1]);
        } else {
            int prev = -1;
            table_norm = 1 + (size_t)egk_bits(
                                 (uint32_t)npresent - 1u,
                                 count_order);
            for (j = 0; j < npresent; j++) {
                s = present[j];
                table_norm += (size_t)eg_bits(
                    (uint32_t)(s - prev - 1));
                if (j + 1 < npresent)
                    table_norm += eg_tab[frow[s] - 1];
                prev = s;
            }
        }
        if (npresent == 1) {
            /* opt row == normalized row; the strict <
             * comparison keeps the normalized cost. */
            if (quant_shift)
                frow[present[0]] =
                    (uint16_t)(frow[present[0]] << quant_shift);
            qent_tot += qent_norm;
            table_tot += (uint64_t)table_norm * COST_SCALE;
            continue;
        }
        for (j = 0; j < npresent; j++)
            opt_row[present[j]] = frow[present[j]];
        qent_opt = qent_norm;
        table_opt = table_norm;
        {
            /* Boundary-snap moves first: unit swaps alone
             * stick at the normalized row (freeing one unit
             * rarely pays until a symbol crosses an
             * Exp-Golomb boundary), so try snapping each
             * symbol down/up to a boundary value (1, 4, 12,
             * 28, ...: the largest freq with a given EG
             * length), moving the freed/absorbed units to
             * or from the dominant symbol, evaluated on the
             * exact objective. Repeat while improving. */
            int last_s = present[npresent - 1];
            int round, dom_s = present[0];
            for (j = 1; j < npresent; j++)
                if (opt_row[present[j]] > opt_row[dom_s])
                    dom_s = present[j];
            /* v0.43: skip a symbol whose last snap
             * evaluation saw the same dominant freq
             * (snap_ver unchanged since) and the same own
             * freq: the delta evaluation would repeat
             * exactly and not move. Any move bumps the
             * version, so symbols passed earlier in the
             * round are re-evaluated next round exactly as
             * the full scan does. Same moves, same row. */
            int snap_ver = 0;
            int eval_ver[ZVX_SYMS_YCOCG];
            int eval_fs[ZVX_SYMS_YCOCG];
            for (j = 0; j < npresent; j++)
                eval_ver[j] = -1;
            for (round = 0; round < 3; round++) {
                int moved = 0;
                for (j = 0; j < npresent; j++) {
                    int fs, fd, best_f;
                    int64_t best_delta = 0;
                    int64_t cc_s, cc_dom;
                    int bits_fs, bits_fd, eg_fs, eg_fd;
                    s = present[j];
                    if (s == dom_s)
                        continue;
                    fs = opt_row[s];
                    if (eval_ver[j] == snap_ver &&
                        eval_fs[j] == fs)
                        continue;
                    eval_ver[j] = snap_ver;
                    eval_fs[j] = fs;
                    fd = opt_row[dom_s];
                    cc_s = cc[s];
                    cc_dom = cc[dom_s];
                    bits_fs = (int)bits[fs << quant_shift];
                    bits_fd = (int)bits[fd << quant_shift];
                    eg_fs = s == last_s ? 0 : eg_tab[fs - 1];
                    eg_fd = dom_s == last_s ? 0 : eg_tab[fd - 1];
                    best_f = fs;
                    for (vi = 0; vi < nsnap; vi++) {
                        int nf = snap_vals[vi], nfd;
                        int64_t delta;
                        if (nf == fs)
                            continue;
                        nfd = fd + (fs - nf);
                        if (nfd < 1)
                            break; /* snap_vals ascending:
                                    * later candidates only
                                    * shrink nfd further */
                        if (nfd > psize)
                            continue;
                        delta =
                            cc_s * (snap_bits[vi] - bits_fs) +
                            cc_dom * ((int64_t)bits[nfd
                                                    << quant_shift] -
                                      bits_fd) +
                            (int64_t)COST_SCALE *
                                ((s == last_s
                                      ? 0
                                      : snap_eg[vi] - eg_fs) +
                                 (dom_s == last_s
                                      ? 0
                                      : eg_tab[nfd - 1] - eg_fd));
                        if (delta < best_delta) {
                            best_delta = delta;
                            best_f = nf;
                        }
                    }
                    if (best_f != fs) {
                        int nfd = fd + fs - best_f;
                        qent_opt += (uint64_t)(
                            cc_s * ((int64_t)bits[best_f
                                                  << quant_shift] -
                                    bits_fs) +
                            cc_dom * ((int64_t)bits[nfd
                                                    << quant_shift] -
                                      bits_fd));
                        table_opt = (size_t)(
                            (int64_t)table_opt +
                            (s == last_s
                                 ? 0
                                 : eg_tab[best_f - 1] - eg_fs) +
                            (dom_s == last_s
                                 ? 0
                                 : eg_tab[nfd - 1] - eg_fd));
                        opt_row[dom_s] = (uint16_t)nfd;
                        opt_row[s] = (uint16_t)best_f;
                        moved = 1;
                        snap_ver++;
                    }
                }
                if (!moved)
                    break;
            }
            /* Local-swap freq-opt (see header). Marginal
             * gain/loss of one unit, in scaled bits, table
             * EG bits included at COST_SCALE per bit.
             * gain/loss are dense in present order (v0.29)
             * so the per-iteration best/second scan is
             * sequential; scan order and tie rules are
             * unchanged, so every swap choice is identical. */
            int64_t gain[ZVX_SYMS_YCOCG], loss[ZVX_SYMS_YCOCG];
            int iter;
            for (j = 0; j < npresent; j++) {
                int f;
                s = present[j];
                f = opt_row[s];
                gain[j] = f >= psize
                              ? INT64_MIN / 4
                              : (int64_t)cc[s] *
                                        cost_dbits[quant_shift][f] -
                                    (int64_t)COST_SCALE *
                                        (s == last_s
                                             ? 0
                                             : eg_tab[f] -
                                                   eg_tab[f - 1]);
                loss[j] = f <= 1
                              ? INT64_MAX / 4
                              : (int64_t)cc[s] *
                                        cost_dbits[quant_shift]
                                                  [f - 1] +
                                    (int64_t)COST_SCALE *
                                        (s == last_s
                                             ? 0
                                             : eg_tab[f - 2] -
                                                   eg_tab[f - 1]);
            }
            for (iter = 0; iter < 96; iter++) {
                int bj = -1, bi2 = -1;
                int bj_pos = -1, bi_pos = -1;
                int sg_pos = -1, sl_pos = -1;
                int64_t best_gain = INT64_MIN / 4;
                int64_t best_loss = INT64_MAX / 4;
                int64_t second_gain = INT64_MIN / 4;
                int64_t second_loss = INT64_MAX / 4;
                /* Runner-up positions tracked during the
                 * scan (first position attaining the
                 * second value among positions other than
                 * the winner's -- exactly what the former
                 * runner-up rescan found), so the
                 * bj == bi2 case needs no second pass. */
                for (j = 0; j < npresent; j++) {
                    if (gain[j] > best_gain) {
                        second_gain = best_gain;
                        sg_pos = bj_pos;
                        best_gain = gain[j];
                        bj = present[j];
                        bj_pos = j;
                    } else if (gain[j] > second_gain) {
                        second_gain = gain[j];
                        sg_pos = j;
                    }
                    if (loss[j] < best_loss) {
                        second_loss = best_loss;
                        sl_pos = bi_pos;
                        best_loss = loss[j];
                        bi2 = present[j];
                        bi_pos = j;
                    } else if (loss[j] < second_loss) {
                        second_loss = loss[j];
                        sl_pos = j;
                    }
                }
                if (bj < 0 || bi2 < 0)
                    break;
                if (bj == bi2) {
                    /* Same symbol cannot swap with itself;
                     * take the better of the two runner-up
                     * pairings. */
                    if (best_gain - second_loss >=
                        second_gain - best_loss) {
                        best_loss = second_loss;
                        bi_pos = sl_pos;
                        bi2 = bi_pos >= 0 ? present[bi_pos]
                                          : -1;
                    } else {
                        best_gain = second_gain;
                        bj_pos = sg_pos;
                        bj = bj_pos >= 0 ? present[bj_pos]
                                         : -1;
                    }
                    if (bj < 0 || bi2 < 0)
                        break;
                }
                if (best_gain - best_loss <= 0)
                    break;
                {
                    int f_bj = opt_row[bj], f_bi = opt_row[bi2];
                    qent_opt += (uint64_t)(
                        (int64_t)cc[bj] *
                            ((int64_t)bits[(f_bj + 1)
                                           << quant_shift] -
                             bits[f_bj << quant_shift]) +
                        (int64_t)cc[bi2] *
                            ((int64_t)bits[(f_bi - 1)
                                           << quant_shift] -
                             bits[f_bi << quant_shift]));
                    table_opt = (size_t)(
                        (int64_t)table_opt +
                        (bj == last_s
                             ? 0
                             : eg_tab[f_bj] - eg_tab[f_bj - 1]) +
                        (bi2 == last_s
                             ? 0
                             : eg_tab[f_bi - 2] - eg_tab[f_bi - 1]));
                }
                opt_row[bi2]--;
                opt_row[bj]++;
                /* Refresh the two touched marginals. */
                {
                    int syms2[2] = { bi2, bj };
                    int pos2[2] = { bi_pos, bj_pos }, t2;
                    for (t2 = 0; t2 < 2; t2++) {
                        int f;
                        s = syms2[t2];
                        f = opt_row[s];
                        gain[pos2[t2]] =
                            f >= psize
                                ? INT64_MIN / 4
                                : (int64_t)cc[s] *
                                          cost_dbits[quant_shift][f] -
                                      (int64_t)COST_SCALE *
                                          (s == last_s ? 0 : eg_tab[f] - eg_tab[f - 1]);
                        loss[pos2[t2]] =
                            f <= 1
                                ? INT64_MAX / 4
                                : (int64_t)cc[s] *
                                          cost_dbits[quant_shift][f - 1] +
                                      (int64_t)COST_SCALE *
                                          (s == last_s ? 0 : eg_tab[f - 2] - eg_tab[f - 1]);
                    }
                }
            }
        }
        if (qent_opt + (uint64_t)table_opt * COST_SCALE <
            qent_norm + (uint64_t)table_norm * COST_SCALE) {
            for (j = 0; j < npresent; j++)
                frow[present[j]] = opt_row[present[j]];
            qent_tot += qent_opt;
            table_tot += (uint64_t)table_opt * COST_SCALE;
        } else {
            qent_tot += qent_norm;
            table_tot += (uint64_t)table_norm * COST_SCALE;
        }
        if (quant_shift)
            for (j = 0; j < npresent; j++)
                frow[present[j]] =
                    (uint16_t)(frow[present[j]] << quant_shift);
        }
        }
    }
    }
    if (ab != NULL) {
        uint64_t dq = qent_tot - ab_last_qent;
        uint64_t dt = table_tot - ab_last_table;
        atomic_fetch_add_explicit(
            &ab->partial_v, ab->sampled ? dq * 16 + dt : dq + dt,
            memory_order_relaxed);
        atomic_fetch_add_explicit(
            &ab->partial_qent, ab->sampled ? dq * 16 : dq,
            memory_order_relaxed);
    }
    if (qent_out != NULL)
        *qent_out = qent_tot;
    if (table_out != NULL)
        *table_out = table_tot;
    return qent_tot + table_tot;
}

static inline __attribute__((always_inline)) size_t
encode_new_fused_impl_avx2(tile_enc_job *job, size_t n,
                      uint8_t *body, const int FS,
                      const int MS, const int SS,
                      const int TS, const int SKIP_SIGN)
{
    const uint32_t *nc = job->newcounts;
    const uint32_t *pf = job->pfc_new;
    const uint64_t *inv = zvx_rans_reciprocals();
    uint8_t *tmp = (uint8_t *)job->tmp;
    size_t nz = job->nz, tailn = job->tailn, i;
    size_t cap[4], pos[4], body_pos = 0;
    uint8_t *buf[4], *wpos[4];
    uint32_t st[4][4];
    int t, li;
    size_t nz_idx, tail_idx;

    (void)nc; /* nz/tailn counted by tile_qent (v0.35) */
    cap[0] = n + 64;
    cap[1] = nz + 64;
    cap[2] = nz + 64;
    cap[3] = tailn + 64;
    if (cap[0] + cap[1] + cap[2] + cap[3] > 4 * n)
        return (size_t)-1;
    pos[0] = 0;
    for (t = 1; t < 4; t++)
        pos[t] = pos[t - 1] + cap[t - 1];
    for (t = 0; t < 4; t++) {
        buf[t] = tmp + pos[t];
        wpos[t] = buf[t] + cap[t];
        for (li = 0; li < 4; li++)
            st[t][li] = ZVX_RANS_L;
    }
    nz_idx = nz;
    tail_idx = tailn;
    /* Flag lane states in rotating locals (v0.30, as the
     * decoder's xst rotation): symbol i uses lane i & 3 and
     * the reverse loop visits lanes in strict rotation, so
     * fst0 is always the current lane; mag/sign/tail lanes
     * depend on the nonzero/escape counts and keep the
     * indexed form. Renorm bytes go through a local wpos
     * for the flag stream too. Same states, same bytes
     * (rich/base flag row selection unchanged). */
    {
        uint32_t fst0 = st[0][0], fst1 = st[0][1];
        uint32_t fst2 = st[0][2], fst3 = st[0][3];
        /* packed/aux/tw hoisted out of job (v0.33 encode
         * speed): stores through the stream buffers may
         * alias *job in the compiler's view, forcing
         * reloads per symbol. Same states, same bytes.
         * (Rotating mag/sign lane locals like the flag
         * lanes were measured and dropped: footage
         * encode +3.3% -- register pressure in the fused
         * loop outweighs the indexed lane load/store.) */
        uint8_t *fwpos = wpos[0];
        uint8_t *fbuf = buf[0];
        const uint32_t *packed = job->packed;
        const uint32_t *aux = job->aux;
        const uint16_t *feat = job->feat;
        uint32_t jtw = job->tw;
        /* Align the rotation to the first visited symbol
         * (i = n - 1): rotate left by (n - 1) & 3. */
        {
            int rot = (int)((n - 1) & 3);
            uint32_t tmp4[4] = { fst0, fst1, fst2, fst3 };
            fst0 = tmp4[rot];
            fst1 = tmp4[(rot + 3) & 3];
            fst2 = tmp4[(rot + 2) & 3];
            fst3 = tmp4[(rot + 1) & 3];
        }
    {
        /* Reverse raster position for the W features
         * (v17): symbol n-1 is channel 2 of column tw-1. */
        uint32_t lx = jtw - 1;
        uint32_t ly = job->th - 1;
        int ch = 2;
        /* Hoisted scheme ids / table bases (v0.32): job may
         * alias pf in the compiler's view, so win_scheme
         * was reloaded per symbol. */
        int fscheme = FS;
        int mscheme = MS;
        int sscheme = SS;
        int tscheme = TS;
        const uint32_t *pf_flag = pf + PFC_FLAG_OFF;
        const uint32_t *pf_mag = pf + PFC_MAG_OFF;
        const uint32_t *pf_sign = pf + PFC_SIGN_OFF;
        const uint32_t *pf_tail = pf + PFC_TAIL_OFF;
    for (i = n; i-- > 0;) {
        /* Reverse raster walk: hardware prefetchers
         * track it poorly once the pf table loads
         * interleave, so pull the packed/aux/feat lines
         * 24 symbols ahead explicitly. */
        if (i >= 24) {
            ZVX_PREFETCH(packed + i - 24);
            ZVX_PREFETCH(aux + i - 24);
            ZVX_PREFETCH(feat + i - 24);
        }
        uint32_t pk = packed[i];
        uint32_t sym = pk & 0xffffu;
        uint32_t ax = aux[i];
        int fr = (int)(ax & 0xfffu);
        uint32_t ft = feat[i];
        int wmag7 = (int)(ft & 7u);
        int wsign3 = (int)((ft >> 3) & 3u);
        int nmag3 = (int)((ft >> 5) & 3u);
        int nnsign3 = (int)((ft >> 7) & 3u);
        (void)lx; (void)ly; (void)fscheme; (void)sscheme;
        FUSED_STEP(fst0, fbuf, fwpos,
                   pf_flag[(fscheme == 3
                                ? (fr < 2304
                                       ? fr
                                       : 2304 + (fr - 2304) * 9 +
                                             flag3_hi_add[wmag7 * 3 +
                                                          nmag3])
                            : fscheme == 4
                                ? (fr < 2304
                                       ? fr
                                       : 2304 + (fr - 2304) * 9 +
                                             flag3_hi_add[wmag7 * 3 +
                                                          nmag3]) *
                                          2 +
                                      (int)((ft >> 12) & 1u)
                            : fscheme == 5
                                ? (fr < 2304
                                       ? fr
                                       : 2304 + (fr - 2304) * 15 +
                                             mag3_add[wmag7 * 3 +
                                                      nmag3]) *
                                          2 +
                                      (int)((ft >> 12) & 1u)
                            : fscheme == 6
                                ? (fr < 2304
                                       ? fr * 2 +
                                             (int)((ft >> 12) & 1u)
                                       : 4608 +
                                             (((fr - 2304) * 15 +
                                               mag3_add[wmag7 * 3 +
                                                        nmag3]) *
                                                  2 +
                                              (lx >= 2 &&
                                               (packed[i - 6] &
                                                0xffffu) != 0)) *
                                                 2 +
                                             (int)((ft >> 12) &
                                                   1u))
                                : flag_scheme_ctx_aux(
                                      fr, wmag7, nmag3,
                                      (int)((ft >> 12) & 1u),
                                      fscheme,
                                      lx >= 2 &&
                                          (packed[i - 6] &
                                           0xffffu) != 0,
                                      ((ft >> 13) & 7u) != 0)) *
                               2 +
                           (sym != 0)]);
        {
            uint32_t rot = fst0;
            fst0 = fst1;
            fst1 = fst2;
            fst2 = fst3;
            fst3 = rot;
        }
        if (ZVX_LIKELY(sym != 0)) {
            uint32_t mag = (sym + 1) >> 1;
            int sr = (int)((ax >> 12) & 0xfffu);
            nz_idx--;
            FUSED_STEP(st[1][nz_idx & 3], buf[1], wpos[1],
                       pf_mag[(mscheme == 3
                                   ? mag3_tab[mag_base_from234(
                                                  pk >> 16, ch) *
                                                  6 +
                                              ((ft >> 9) & 7u)] +
                                         mag3_add[wmag7 * 3 + nmag3]
                               : mscheme == 4
                                   ? mag4_tab[mag_base_from234(
                                                  pk >> 16, ch) *
                                                  6 +
                                              ((ft >> 9) & 7u)] +
                                         wmag7 * 3 + nmag3
                               : mscheme == 5
                                   ? mag4_tab[mag_base_from234(
                                                  pk >> 16, ch) *
                                                  6 +
                                              ((ft >> 9) & 7u)] +
                                         wmag7 * 3 +
                                         mag3_from5(
                                             (int)((ft >> 13) & 7u))
                               : mscheme == 6
                                   ? mag6_tab[mag_base_from234(
                                                  pk >> 16, ch) *
                                                  6 +
                                              ((ft >> 9) & 7u)] +
                                         wmag7 * 5 +
                                         (int)((ft >> 13) & 7u)
                                   : mag_scheme_ctx_comp(
                                         mag_base_from234(
                                             pk >> 16, ch),
                                         (int)((ft >> 9) & 7u),
                                         wmag7,
                                         mscheme == 6
                                             ? (int)((ft >> 13) & 7u)
                                         : mscheme == 5
                                             ? mag3_from5(
                                                   (int)((ft >> 13) &
                                                         7u))
                                             : nmag3,
                                         mscheme,
                                         (int)((ft >> 12) & 1u))) *
                                  16 +
                              (mag < ZVX_MAG_CAP ? mag
                                                 : ZVX_MAG_CAP)]);
            if (!SKIP_SIGN) FUSED_STEP(st[2][nz_idx & 3], buf[2], wpos[2],
                       pf_sign[(sscheme == 3
                                    ? sign3_tab[sr] + nnsign3
                                : sscheme == 4
                                    ? sign4_tab[sr] + nnsign3 * 3 +
                                          wsign3
                                : sscheme == 5
                                    ? sign5_tab[sr] + nnsign3 * 6 +
                                          wsign3 * 2
                                : sscheme == 7
                                    ? sign7_tab[sr] + nnsign3 * 6 +
                                          wsign3 * 2 +
                                          (ly > 0 &&
                                           (packed[i - (size_t)jtw *
                                                           3] &
                                            0xffffu) >= 3)
                                : sscheme == 6
                                    ? sign6_tab[sr] + nnsign3 * 12 +
                                          wsign3 * 4 +
                                          (ly > 0 &&
                                           (packed[i - (size_t)jtw *
                                                           3] &
                                            0xffffu) >= 3)
                                    : sscheme == 8
                                    ? (sign3_tab[sr] + nnsign3) * 3 +
                                          (lx >= 2 &&
                                                   (packed[i - 6] &
                                                    0xffffu) != 0
                                               ? 1 +
                                                     (int)(packed[i - 6] &
                                                           1u)
                                               : 0)
                                    : sign_scheme_ctx_aux(
                                          sr, wsign3, nnsign3,
                                          sscheme,
                                          ly > 0 &&
                                              (packed[i - (size_t)jtw * 3] &
                                               0xffffu) >= 3,
                                          0)) *
                                   2 +
                               (sym & 1u)]);
            if (mag >= ZVX_MAG_CAP) {
                tail_idx--;
                FUSED_STEP(st[3][tail_idx & 3], buf[3], wpos[3],
                           pf_tail[tail_scheme_ctx_comp(
                                       (int)((ax >> 24) & 0xfu),
                                       (pk >> 16) < 216
                                           ? (int)((pk >> 16) & 1u)
                                           : 0,
                                       wmag7,
                                       (tscheme >= 4
                                            ? (lx + 1 < jtw && ly > 0
                                                   ? mag5_of_sym(
                                                         packed[i + 3 - (size_t)jtw * 3] &
                                                         0xffffu)
                                                   : 0)
                                            : ly > 0
                                                  ? mag5_of_sym(
                                                        packed[i - (size_t)jtw * 3] &
                                                        0xffffu)
                                                  : 0),
                                       tscheme,
                                       lx > 0 && ly > 0 &&
                                           (packed[i - 3 - (size_t)jtw * 3] &
                                            0xffffu) != 0) *
                                       512 +
                                   (mag - ZVX_MAG_CAP)]);
            }
        }
        if (--ch < 0) {
            ch = 2;
            if (lx > 0)
                lx--;
            else {
                lx = jtw - 1;
                ly--;
            }
        }
    }
    }
        /* fst0..3 always hold lanes 3,2,1,0 (the rotation
         * is by symbol index, independent of n). */
        st[0][3] = fst0;
        st[0][2] = fst1;
        st[0][1] = fst2;
        st[0][0] = fst3;
        wpos[0] = fwpos;
    }
    for (t = 0; t < 4; t++) {
        size_t renorm;
        if (SKIP_SIGN && t == 2) {
            /* v0.57 sign skip: a zero-length sign section
             * placeholder; the frame assembly splices the
             * staged adaptive stream over it, or the tile
             * is redone with the rANS sign step when the
             * provable bound does not prove adaptive wins.
             * body_pos < n here (the flag/mag checks below
             * keep the running body under n), so the
             * placeholder byte is in bounds. */
            body[body_pos++] = 0;
            continue;
        }
        renorm = (size_t)(buf[t] + cap[t] - wpos[t]);
        size_t stream_len = 16 + renorm;
        /* v20: uvarint lengths for flag/mag/sign; the tail
         * length is the rest of the tile body. */
        size_t len_bytes = 0;
        if (t < 3) {
            size_t v = stream_len;
            do {
                len_bytes++;
                v >>= 7;
            } while (v != 0);
        }
        if (body_pos + len_bytes + stream_len >= n)
            return 0;
        if (t < 3) {
            size_t lp = body_pos;
            if (write_uvarint(body, n, &lp,
                              (uint32_t)stream_len) != 0)
                return 0;
            body_pos = lp;
        }
        for (li = 0; li < 4; li++)
            write_u32le(body + body_pos + 4 * li, st[t][li]);
        memcpy(body + body_pos + 16, wpos[t], renorm);
        body_pos += stream_len;
    }
    if (SKIP_SIGN &&
        ((job->qent_sign == 0 && nz != 0) ||
         body_pos - 1 + 24 +
                 (size_t)(job->qent_sign / (8 * 65536u)) +
                 nz / 4096 >=
             n))
        /* The unskipped body might reach the raw size,
         * where the pristine encoder stores the tile raw
         * (or the staged path's cumulative checks do).
         * Upper bound on the sign section, from the same
         * state-potential argument as sign_rans_lb run in
         * reverse: stream bytes <= 16 + (CE + 32 +
         * 0.0015 nz)/8 + 1, CE the tile sign cross-entropy
         * (job->qent_sign, tile_qent), plus at most 4
         * length-prefix bytes; the constants here carry
         * slack over that bound. Refuse the skip when it
         * cannot prove the unskipped body coded (or the
         * sign CE was not computed); the caller falls
         * back to the pristine path, so the raw/coded
         * decision is bit-identical. */
        return (size_t)-2;
    return body_pos;
}

/* v0.43 encode speed: scheme-constant clones of the fused
 * loop for the winner combinations real content picks
 * (footage flag4/mag7/sign3/tail0 and flag4/mag1/sign3/
 * tail0, texture flag6/mag6/sign7/tail4); the per-symbol
 * scheme branch chains and the generic ctx-comp calls
 * fold away. Any other combination takes the generic
 * instantiation. Same contexts, same bytes. */
static size_t __attribute__((aligned(64), hot,
    target("avx2,bmi,bmi2"))) encode_new_fused_avx2(tile_enc_job *job, size_t n,
                               uint8_t *body)
{
    int fs = job->win_scheme[0], ms = job->win_scheme[1];
    int ss = job->win_scheme[2], ts = job->win_scheme[3];
    if (fs == 4 && ms == 7 && ss == 3 && ts == 0)
        return encode_new_fused_impl_avx2(job, n, body, 4, 7, 3,
                                     0, 0);
    if (fs == 4 && ms == 1 && ss == 3 && ts == 0)
        return encode_new_fused_impl_avx2(job, n, body, 4, 1, 3,
                                     0, 0);
    /* v0.46: sign 8 is the footage winner on most frames
     * since v0.45, so its combinations get clones too
     * (they previously ran the generic instantiation). */
    if (fs == 4 && ms == 7 && ss == 8 && ts == 0)
        return encode_new_fused_impl_avx2(job, n, body, 4, 7, 8,
                                     0, 0);
    if (fs == 4 && ms == 1 && ss == 8 && ts == 0)
        return encode_new_fused_impl_avx2(job, n, body, 4, 1, 8,
                                     0, 0);
    if (fs == 6 && ms == 6 && ss == 7 && ts == 4)
        return encode_new_fused_impl_avx2(job, n, body, 6, 6, 7,
                                     4, 0);
    return encode_new_fused_impl_avx2(job, n, body, fs, ms, ss,
                                 ts, 0);
}

#if ZVX_CODEC24
/* v0.57: AVX2 sign-skip dispatcher (see
 * encode_new_fused_scalar_skip). */
static size_t __attribute__((aligned(64), hot,
    target("avx2,bmi,bmi2"))) encode_new_fused_avx2_skip(
    tile_enc_job *job, size_t n, uint8_t *body)
{
    int fs = job->win_scheme[0], ms = job->win_scheme[1];
    int ss = job->win_scheme[2], ts = job->win_scheme[3];
    if (fs == 4 && ms == 7 && ss == 3 && ts == 0)
        return encode_new_fused_impl_avx2(job, n, body, 4, 7,
                                          3, 0, 1);
    if (fs == 4 && ms == 1 && ss == 3 && ts == 0)
        return encode_new_fused_impl_avx2(job, n, body, 4, 1,
                                          3, 0, 1);
    if (fs == 4 && ms == 7 && ss == 8 && ts == 0)
        return encode_new_fused_impl_avx2(job, n, body, 4, 7,
                                          8, 0, 1);
    if (fs == 4 && ms == 1 && ss == 8 && ts == 0)
        return encode_new_fused_impl_avx2(job, n, body, 4, 1,
                                          8, 0, 1);
    if (fs == 6 && ms == 6 && ss == 7 && ts == 4)
        return encode_new_fused_impl_avx2(job, n, body, 6, 6,
                                          7, 4, 1);
    return encode_new_fused_impl_avx2(job, n, body, fs, ms,
                                      ss, ts, 1);
}
#endif


/* v0.48: AVX-512 present-row scans (16 counts per zmm
 * zero test, 16 binary rows per two-zmm test); present
 * order, totals and first-present row are identical to
 * the AVX2 scans above. */
static __attribute__((aligned(64), hot,
    target("avx512f,avx512bw,avx512vl"))) int
present_scan_avx512(const uint32_t *cc, int nsyms,
                    uint16_t *present, uint64_t *total_out)
{
    int npresent = 0, s2 = 0;
    uint64_t total = 0;
    __m512i zero = _mm512_setzero_si512();
    for (; s2 + 16 <= nsyms; s2 += 16) {
        __mmask16 m = _mm512_cmpeq_epi32_mask(
            _mm512_loadu_si512((const void *)(cc + s2)), zero);
        int j;
        if (m == 0xffff)
            continue;
        for (j = 0; j < 16; j++) {
            uint32_t v = cc[s2 + j];
            present[npresent] = (uint16_t)(s2 + j);
            npresent += v != 0;
            total += v;
        }
    }
    for (; s2 < nsyms; s2++) {
        uint32_t v = cc[s2];
        present[npresent] = (uint16_t)s2;
        npresent += v != 0;
        total += v;
    }
    if (total_out != NULL)
        *total_out = total;
    return npresent;
}
static __attribute__((aligned(64), hot,
    target("avx512f,avx512bw,avx512vl"))) int
next_present_row_avx512(const uint32_t *rows, int nrows, int pos)
{
    __m512i zero = _mm512_setzero_si512();
    while (pos + 16 <= nrows) {
        const uint32_t *r = rows + (size_t)pos * 2;
        __mmask16 m0 = _mm512_cmpeq_epi32_mask(
            _mm512_loadu_si512((const void *)r), zero);
        __mmask16 m1 = _mm512_cmpeq_epi32_mask(
            _mm512_loadu_si512((const void *)(r + 16)), zero);
        if (m0 == 0xffff && m1 == 0xffff) {
            pos += 16;
            continue;
        }
        break;
    }
    while (pos < nrows &&
           (rows[(size_t)pos * 2] |
            rows[(size_t)pos * 2 + 1]) == 0)
        pos++;
    return pos;
}
#endif
#undef FUSED_STEP
