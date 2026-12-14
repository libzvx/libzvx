/* codec18.h - v18 frame codec (ZVX v0.34): the v17 frame
 * codec (frame-pooled packed-bitstream rANS frequency
 * tables, per-tile choice among five reversible colour
 * transforms with the per-frame Ylift policy, interleaved
 * 4-state rANS tile streams, per-frame entropy-mode choice
 * with previous-frame hint, neighbour-feature new-mode
 * contexts, gradient-branch predictor, per-stream new-mode
 * context schemes) with five format changes (measured in
 * hidden_files/v034-size-a and v034-size-b):
 *
 * 1. A fourth context scheme for the flag/sign/magnitude
 *    streams (below). The scheme byte is now 2 bits per
 *    stream (flag bits 0..1, sign 2..3, mag 4..5, tail
 *    6..7); tail keeps schemes {0, 1} and tail values
 *    2..3 are reserved and rejected on decode.
 * 2. Table Exp-Golomb orders: binary (flag/sign) table
 *    freqs EG9 (was EG4), magnitude table freqs EG8 (was
 *    EG4). Tail EG3 and old-mode EG4 unchanged.
 * 3. Gradient-branch predictor:
 *    grad_pred = (3*AVG(W,N) + (W+N-NW) + 1)/4 + (NE-N)/8
 *                + trunc((W-WW)/8) + trunc((NE-NNE)/8)
 *    with AVG = (W+N+1)/2 and C truncating division
 *    throughout, in both entropy modes.
 * 4. Cross-channel residual prediction, Ylift intra
 *    pixels only (both entropy modes): the coded
 *    channel-2 residual is r2 - round(2*r1/8), where r1
 *    is the coded (mode-shift-adjusted) channel-1
 *    residual and round(x/8) is (2*r1 + (r1>=0 ? 4 : -4))
 *    / 8 with truncating division. The decoder adds the
 *    same term back before the mode-shift inverse.
 *    Neighbour-context features use coded residuals.
 * 5. Encoder-only: the intra/inter mode-decision lambda
 *    is 16384 (was 512); no bitstream change.
 *
 * Notation as in codec17.h, plus: wmag3/nmag3 = magnitude
 * class (cuts 1/3: 0 / 1-2 / >=3) of the W / N coded
 * residual (0 outside the tile); nnsign3 = sign class
 * (0 zero / 1 pos / 2 neg) of the same-channel coded
 * residual two rows up (0 above the tile's second row).
 *
 *   flag 0: base (402)
 *   flag 1: base<384 split by grad x branch (v16 rich lo),
 *           band3/inter base split by wmag7
 *           (2304 + 18*7 = 2430)
 *   flag 2: base split by wmag7 (402*7 = 2814)
 *   flag 3: rich lo as flag 1, band3/inter base split by
 *           wmag3 x nmag3 (2304 + 18*9 = 2466):
 *           ctx = flagbase<384 ? rich
 *                 : 2304 + (flagbase-384)*9 + wmag3*3 + nmag3
 *   sign 0: base (270)
 *   sign 1: base x echsign x curmag3 (270*3*3 = 2430)
 *   sign 2: base x wsign3 x (mag>=8) (270*3*2 = 1620)
 *   sign 3: base x echsign x nnsign3 (270*3*3 = 2430):
 *           ctx = base*9 + echsign*3 + nnsign3
 *   mag 0: base (252)
 *   mag 1: magbase x prevmag6 (63*6 = 378)
 *   mag 2: base x wmag7 (252*7 = 1764)
 *   mag 3: base x wmag5 x nmag3 (252*5*3 = 3780):
 *           ctx = base*15 + wmag5*3 + nmag3
 *   tail 0: base (12)
 *   tail 1: base x grad x wmag5 (12*2*5 = 120)
 *   tail 2..3: reserved, rejected
 *
 * (Exact context index formulas are in codec18.c; the
 * counts above are the table row counts.)
 *
 * Container v18 frame payload: as v17 (see codec17.h)
 * except the scheme byte layout and table EG orders
 * above. Transforms, inter/intra prediction (MED with
 * the gradient-branch predictor, the mode-shift bias and
 * the Ylift cross-channel term) and encoder decisions are
 * as in v17, except the scheme set and mode lambda.
 * ZVX_TPOLICY=gate|ylift forces one transform policy for
 * measurement; ZVX_SCHEME=f,s,m,t forces new-mode schemes
 * (flag,sign,mag,tail) for measurement. Defaults are the
 * exact-costed decisions; neither choice depends on the
 * thread count. codec17.c is untouched and kept for
 * decoding v17 files.
 */
#ifndef ZVX_CODEC18_H
#define ZVX_CODEC18_H

#include <stddef.h>
#include <stdint.h>

/* Encode one frame (v18 payload). rgb is packed RGB24 (w*h*3). ref is the previous
 * packed frame, or NULL for a keyframe (keyframe = 1 forces intra).
 * out must hold zvx_codec18_max_size(w, h) bytes. Returns the coded
 * length, or 0 on bad parameters. Output is deterministic for any
 * thread count (ZVX_THREADS caps the threads, as in codec12). */
size_t zvx_codec18_encode_frame(const uint8_t *rgb, const uint8_t *ref,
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
 * the first frame always exact-cost. Output is a valid v18
 * frame either way and does not depend on the thread
 * count. */
typedef struct {
    int mode;
    int since_exact;
} zvx_codec18_ent_state;

size_t zvx_codec18_encode_frame_hint(const uint8_t *rgb,
                                     const uint8_t *ref,
                                     int keyframe, uint32_t w,
                                     uint32_t h, uint8_t *out,
                                     size_t out_cap,
                                     zvx_codec18_ent_state *state);

/* Worst-case coded size of one v18 frame: the v15 bound
 * (conservative for the smaller packed tables), five
 * pooled transform table sets
 * (frame header + mask, mode/MV allowance, pooled-table
 * bound, every tile capped by its raw fallback). */
size_t zvx_codec18_max_size(uint32_t w, uint32_t h);

/* Decode one v18 frame payload into rgb (packed, w*h*3, caller
 * allocated). ref is the previous decoded frame, or NULL for a
 * keyframe. Returns 0 on success, -1 on corrupt input. The pooled
 * tables are parsed once and shared read-only; tiles decode in
 * parallel when the frame has more than one. */
int zvx_codec18_decode_frame(const uint8_t *data, size_t len,
                            const uint8_t *ref, uint8_t *rgb,
                            uint32_t w, uint32_t h);

#endif /* ZVX_CODEC18_H */
