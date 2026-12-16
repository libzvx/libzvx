/* codec21.h - v21 frame codec (ZVX v0.40): the v20 frame
 * codec (see codec20.h) with the merged Track A + Track B
 * size work measured by exact costing on the real
 * encoder's residuals (hidden_files/v040-size-a/-b).
 * Prediction, tiles and mode decision are otherwise as
 * v20. HDR/alpha stay container v3; v1-v20 decode
 * bit-exact through their own codec paths.
 *
 * 1. Payload starts at the frame flag byte: the u32 w /
 *    u32 h prefix is dropped (-8 bytes/frame; dimensions
 *    come from the container descriptor). Tools read the
 *    flag byte at payload[0] for v21, payload[8] for
 *    v2-v20.
 * 2. Chroma-lift DOM_YLIFT: c0 = G + floor(((R-G)+(B-G))/4)
 *    and c1 = R-G as before, but
 *    c2 = (B-G) - floor(5*(R-G)/16). The intra
 *    cross-channel term is round(4*r1/16) for |r1| < 16
 *    and round(9*r1/16) for |r1| >= 16; the transform
 *    gate histograms the lifted channel-2 residual
 *    itself (only channel 1 aliases the Gdiff estimate).
 * 3. RGB-only mode-shift bias splits: the bias context
 *    gains (NW < W) on every RGB tile and (N < NW) on
 *    all-intra RGB tiles (sparse tiles count as mixed on
 *    decode, mirroring the encoder). Non-RGB transforms
 *    keep the v20 contexts.
 * 4. Predictor: the MED gradient branch gains
 *    trunc((N-NW)/16) + trunc((W-NW)/32).
 * 5. Mode/MV section variant, exact-costed per frame
 *    against the base coded section and the raw bitmaps
 *    (the ext byte is charged when it would not
 *    otherwise be written): mode contexts split by
 *    left/top neighbour mode and tile edge (same-bit
 *    contexts only renumbered), MV-difference contexts
 *    split by
 *    axis with retuned stage priors. Signalled by ext
 *    bit 3; rejected without a coded mode section.
 * 6. Quantization sets: old-mode shifts {0,1,2,3} (index
 *    3 now used; a shift whose divided budget cannot
 *    give every present symbol a frequency is simply
 *    not a candidate), magnitude shifts {0,3,4,5}, sign
 *    shifts {0,3,5,7}. Flag table EG order is the
 *    constant EG(8-shift) (was EG(9-shift)); measured
 *    no-regression on every bench clip, so the reserved
 *    ext bits 5..7 stay reserved rather than signalling
 *    a per-frame EG choice.
 * 7. Seventh context schemes, exact-costed per frame
 *    like the existing schemes:
 *      flag 6: flag 5 lo rows; hi rows split further by
 *              (WW residual magnitude > 0) (5688):
 *              hi ctx = 4608 + ((hi*15 + wmag5*3 +
 *              nmag3)*2 + wwnz)*2 + phase.
 *      mag 6:  mag 5 with nemag5 (NE magnitude class 5,
 *              cuts 1/2/4/8) in place of nemag3 (8820):
 *              ctx = base*35 + wmag7*5 + nemag5. The
 *              mag56 histogram (base x wmag7 x nemag5)
 *              also derives mag 5 by summation.
 *      sign 6: sign 5 split by (N residual magnitude
 *              >= 2) (9720):
 *              ctx = sign5ctx*2 + (nmag >= 2).
 *      tail 4: tail 3 with nemag5 in place of nmag5
 *              (600):
 *              ctx = (base*10 + grad*5 + nemag5)*5 +
 *              wmag5. Signalled by ext bit 4 with the
 *              field tail bits = 3; any other tail field
 *              with bit 4 set is rejected.
 *    Flag/magnitude/sign scheme 7 is reserved and
 *    rejected on decode.
 * 8. Ext byte generalisation: frame flag bit 7 signals
 *    a 1-byte extension after the old-quant/scheme
 *    field, in any mode: bits 0..1 tail quant index
 *    (3 reserved), bit 2 sign quant index high bit,
 *    bit 3 mode-section variant, bit 4 tail scheme 4,
 *    bits 5..7 reserved/rejected. Quant/tail4 bits
 *    require new mode + scheme field.
 *
 * Frame flag bits: 0 predicted, 1 old-mode scheme,
 * 2 new entropy mode, 3 scheme/quant (new) or old-quant
 * field present, 4 entropy-coded mode/MV section,
 * 5..6 tile-edge variant, 7 extension field present.
 * Frame payload order: u8 flags, [old-quant byte |
 * 2-byte scheme/quant field] [+ ext byte], [mode/MV
 * section], pooled tables, then per tile: uvarint
 * length + tile payload.
 * ZVX_SCHEME=f,s,m,t forces new-mode schemes (flag
 * 0..6, sign 0..6, mag 0..6, tail 0..4) for
 * measurement; quantization stays exact-costed.
 * codec20.c is untouched and kept for decoding v20
 * files; older containers decode as before.
 */
#ifndef ZVX_CODEC21_H
#define ZVX_CODEC21_H

#include <stddef.h>
#include <stdint.h>

/* Encode one frame (v21 payload). rgb is packed RGB24 (w*h*3). ref is the previous
 * packed frame, or NULL for a keyframe (keyframe = 1 forces intra).
 * out must hold zvx_codec21_max_size(w, h) bytes. Returns the coded
 * length, or 0 on bad parameters. Output is deterministic for any
 * thread count (ZVX_THREADS caps the threads, as in codec12). */
size_t zvx_codec21_encode_frame(const uint8_t *rgb, const uint8_t *ref,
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
 * the first frame always exact-cost. Output is a valid v21
 * frame either way and does not depend on the thread
 * count. */
typedef struct {
    int mode;
    int since_exact;
} zvx_codec21_ent_state;

size_t zvx_codec21_encode_frame_hint(const uint8_t *rgb,
                                     const uint8_t *ref,
                                     int keyframe, uint32_t w,
                                     uint32_t h, uint8_t *out,
                                     size_t out_cap,
                                     zvx_codec21_ent_state *state);

/* Worst-case coded size of one v21 frame: the v15 bound
 * (conservative for the smaller packed tables), five
 * pooled transform table sets
 * (frame header + mask, mode/MV allowance, pooled-table
 * bound, every tile capped by its raw fallback). */
size_t zvx_codec21_max_size(uint32_t w, uint32_t h);

/* Decode one v21 frame payload into rgb (packed, w*h*3, caller
 * allocated). ref is the previous decoded frame, or NULL for a
 * keyframe. Returns 0 on success, -1 on corrupt input. The pooled
 * tables are parsed once and shared read-only; tiles decode in
 * parallel when the frame has more than one. */
int zvx_codec21_decode_frame(const uint8_t *data, size_t len,
                            const uint8_t *ref, uint8_t *rgb,
                            uint32_t w, uint32_t h);

#endif /* ZVX_CODEC21_H */
