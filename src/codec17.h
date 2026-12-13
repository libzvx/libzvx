/* codec17.h - v17 frame codec (ZVX v0.31): the v16 frame
 * codec (frame-pooled packed-bitstream rANS frequency
 * tables, per-tile choice among five reversible colour
 * transforms with the per-frame Ylift policy, interleaved
 * 4-state rANS tile streams, per-frame entropy-mode choice
 * with previous-frame hint, neighbour-feature new-mode
 * contexts, gradient-branch predictor) with one format
 * change (v031-size):
 *
 * Per-stream new-mode context schemes. In new mode each of
 * the four streams (flag, magnitude, sign, tail) picks one
 * of a small set of context schemes, exact-costed per
 * frame (pooled tables + cross-entropy over the frame's
 * coded transforms, summed per stream; the choice is
 * independent per stream and includes the v15 base
 * scheme, so new mode never costs more than v16's
 * base/rich choice on the same residuals). The schemes
 * are signalled in one scheme byte after the frame flags,
 * present iff frame flag bit 3 is set (new mode with at
 * least one non-base scheme; all-base new-mode frames
 * omit it and cost exactly the v16 base size): bits 0..1
 * flag scheme, bits 2..3 sign scheme, bits 4..5 magnitude
 * scheme, bit 6 tail scheme, bit 7 reserved, must be
 * zero.
 *
 * Notation: base contexts are the v15 ones (flag 402,
 * magnitude 252 = magbase 63 x prev-mag class 4, sign
 * 270 = signbase 90 x prev-sign class 3, tail 12 =
 * band*3+ch). wmag7 = magnitude class of the W (left,
 * same channel) residual, cuts 1/2/3/4/6/8 (0 at the left
 * tile edge); wsign3 = sign class of the W residual
 * (0 zero / 1 pos / 2 neg, 0 at the left tile edge);
 * prevmag6 = previous-symbol magnitude class, cuts
 * 1/2/3/6/8; curmag classes of the current magnitude;
 * echsign = channel-0 sign class (0 for channel 0);
 * grad = gradient bit (band<3 intra only, else 0);
 * branch = predictor branch 0..3.
 *
 *   flag 0: base (402)
 *   flag 1: base<384 split by grad x branch (v16 rich lo),
 *           band3/inter base split by wmag7
 *           (2304 + 18*7 = 2430)
 *   flag 2: base split by wmag7 (402*7 = 2814)
 *   sign 0: base (270)
 *   sign 1: base x echsign x curmag3 (1 / 2-3 / >=4)
 *           (270*3*3 = 2430)
 *   sign 2: base x wsign3 x (mag>=8) (270*3*2 = 1620)
 *   mag 0: base (252)
 *   mag 1: magbase x prevmag6 (63*6 = 378)
 *   mag 2: base x wmag7 (252*7 = 1764)
 *   tail 0: base (12)
 *   tail 1: base x grad x wmag5 (12*2*5 = 120; wmag5 =
 *           wmag7 merged by [0,1,2,2,3,3,4])
 *
 * (Exact context index formulas are in codec17.c; the
 * counts above are the table row counts.)
 *
 * Container v17 frame payload (all integers little-endian):
 *
 *   u32 width, u32 height, u8 flags
 *     flags bit 0: predicted frame (mode/MV section follows)
 *     flags bit 1: old-mode context scheme (0 = 60 contexts,
 *                  1 = 234 contexts; must be 0 in new mode)
 *     flags bit 2: entropy mode (0 = old, 1 = new)
 *     flags bit 3: scheme byte follows (only valid with
 *                  bit 2 set, must be 0 in old mode)
 *     flags bits 4..7: reserved, must be zero
 *   [u8 scheme byte, iff flag bit 3 set: see above]
 *   [mode/MV section, predicted frames only: identical to
 *    v9-v16]
 *   u8 transform mask: bit d (d = 0..4) is set iff the pooled
 *     frequency tables for transform d follow; bits 5..7 must
 *     be zero. A transform with no coded tile in the frame
 *     has no tables.
 *   For each set mask bit d, in increasing d: the pooled
 *     frequency tables of transform d as packed table
 *     bitstreams (old mode: one generic set, 60 or 234
 *     contexts, alphabet 511 symbols for transform 0
 *     (RGB) and 1021 for transforms 1..4; new mode:
 *     flag/magnitude/sign/tail sets in that order, at the
 *     context counts of the signalled schemes). Each set's
 *     bitstream is zero-padded to a byte boundary at its
 *     end; nonzero padding is corrupt.
 *   Tiles in raster order over the 512x512 tile grid, each as
 *   u32 tile_len followed by tile_len bytes:
 *     u32 tile_width, u32 tile_height, u8 tile_flags
 *       tile_flags bit 0: raw tile (tile_width*tile_height*3
 *         packed RGB bytes follow; bits 1..3 must be zero)
 *       tile_flags bits 1..3: transform of a coded tile
 *         (0 RGB, 1 YCoCg-R, 2 Gdiff, 3 Rdiff, 4 Ylift;
 *         5..7 invalid); the mask bit for it must be set
 *       tile_flags bits 4..7: reserved, must be zero
 *     coded tile body: as in v15/v16 (one interleaved
 *       4-state rANS stream in old mode; flag/magnitude/
 *       sign/tail sub-streams in new mode).
 *
 * Transforms, inter/intra prediction (MED with the
 * gradient-branch predictor and the mode-shift bias) and
 * encoder decisions are as in v16, except the scheme
 * choice above. ZVX_TPOLICY=gate|ylift forces one
 * transform policy for measurement; ZVX_SCHEME=f,s,m,t
 * forces new-mode schemes (flag,sign,mag,tail) for
 * measurement. Defaults are the exact-costed decisions;
 * neither choice depends on the thread count.
 * codec16.c is untouched and kept for decoding v16 files.
 */
#ifndef ZVX_CODEC17_H
#define ZVX_CODEC17_H

#include <stddef.h>
#include <stdint.h>

/* Encode one frame (v17 payload). rgb is packed RGB24 (w*h*3). ref is the previous
 * packed frame, or NULL for a keyframe (keyframe = 1 forces intra).
 * out must hold zvx_codec17_max_size(w, h) bytes. Returns the coded
 * length, or 0 on bad parameters. Output is deterministic for any
 * thread count (ZVX_THREADS caps the threads, as in codec12). */
size_t zvx_codec17_encode_frame(const uint8_t *rgb, const uint8_t *ref,
                               int keyframe, uint32_t w, uint32_t h,
                               uint8_t *out, size_t out_cap);

/* Previous-frame entropy-mode hint state (v0.27). mode is
 * the entropy mode (0 old, 1 new) chosen by the last
 * exact-costed frame, or -1 when no exact frame has run yet;
 * since_exact counts frames since that exact frame. The
 * caller owns one state per encoder stream and
 * mode=-1-initialises it. With a state, non-keyframes may
 * skip histogramming and costing the non-hinted mode
 * (policy via ZVX_ENT_POLICY, default check16: hint +
 * 1/16-sampled other-mode check + exact backstop every 16
 * frames; exact restores v0.26 behaviour); keyframes and
 * the first frame always exact-cost. Output is a valid v17
 * frame either way and does not depend on the thread
 * count. */
typedef struct {
    int mode;
    int since_exact;
} zvx_codec17_ent_state;

size_t zvx_codec17_encode_frame_hint(const uint8_t *rgb,
                                     const uint8_t *ref,
                                     int keyframe, uint32_t w,
                                     uint32_t h, uint8_t *out,
                                     size_t out_cap,
                                     zvx_codec17_ent_state *state);

/* Worst-case coded size of one v17 frame: the v15 bound
 * (conservative for the smaller packed tables), five
 * pooled transform table sets
 * (frame header + mask, mode/MV allowance, pooled-table
 * bound, every tile capped by its raw fallback). */
size_t zvx_codec17_max_size(uint32_t w, uint32_t h);

/* Decode one v16 frame payload into rgb (packed, w*h*3, caller
 * allocated). ref is the previous decoded frame, or NULL for a
 * keyframe. Returns 0 on success, -1 on corrupt input. The pooled
 * tables are parsed once and shared read-only; tiles decode in
 * parallel when the frame has more than one. */
int zvx_codec17_decode_frame(const uint8_t *data, size_t len,
                            const uint8_t *ref, uint8_t *rgb,
                            uint32_t w, uint32_t h);

#endif /* ZVX_CODEC17_H */
