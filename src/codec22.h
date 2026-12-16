/* codec22.h - v22 frame codec (ZVX v0.42): the v21 frame
 * codec (see codec21.h) with the merged Track A + Track B
 * size work (hidden_files/v042-size-a/-b). Tiles and the
 * mode decision shape are otherwise as v21. HDR/alpha
 * stay container v3; v1-v21 decode bit-exact through
 * their own codec paths.
 *
 * Prediction / transform (Track B):
 * 1. Ylift c2 coefficient floor(5*(R-G)/16) ->
 *    floor(85*(R-G)/256) (scalar, SSE and AVX2 paths).
 * 2. Gradient-branch predictor retune, split by domain
 *    (all SIMD cores ported; scalar and SIMD agree):
 *    transformed tiles blend (13*avg + 3*t + 8)/16
 *    truncating, plus trunc((NE-N)/5) +
 *    trunc((W-WW)/8) + trunc((NE-NNE)/8) +
 *    trunc((N-NW)/16) + trunc((W-NW)/16), hard-clamped
 *    to [min(W,N), max(W,N)]; RGB tiles keep the
 *    (3*avg + t + 1)/4 blend plus trunc((NE-N)/4) +
 *    trunc((W-WW)/8) + trunc((NE-NNE)/16) +
 *    trunc((N-NW)/16) + trunc((W-NW)/32), clamped to
 *    [min-2, max+2].
 * 3. RGB branch-0/1 term += trunc((W-WW)/16), enabled
 *    per frame by an encoder heuristic (aggregated gate
 *    estimate) and signalled by ext bit 5.
 * 4. Encoder-only mode decision: inter lambda 20480,
 *    intra cost x1.025, inter cost x1.20; motion search
 *    multistart seeds at (+-16,0)/(0,+-16)/(+-16,+-16)
 *    before the diamond search.
 *
 * Entropy (Track A, exact-costed per frame):
 * 5. Eighth context schemes (scheme field value 7):
 *      flag 7: flag 6 hi rows split further by
 *              (NE residual magnitude > 0) (6768):
 *              hi ctx = 4608 + (((hi*15 + wmag5*3 +
 *              nmag3)*2 + wwnz)*2 + nenez)*2 + phase.
 *      sign 7: sign 4 split by (N magnitude >= 2)
 *              (4860): ctx = sign4ctx*2 + (nmag >= 2).
 *      mag 7:  mag 1 split by checkerboard phase
 *              (756): ctx = (magbase*6 + prevmag6)*2 +
 *              phase.
 *      tail 5: tail 4 split by (NW magnitude > 0)
 *              (1200): ctx = tail4ctx*2 + nwnz.
 *              Signalled by ext2 bit 5 with the field
 *              tail bits = 3 and ext bit 4 clear.
 * 6. Old mode: quant shifts {0,1,2,3,4,5} jointly
 *    exact-costed with an EG-order delta {-1,0,+1}
 *    (order max(0, 4-shift+delta)); the old field byte
 *    carries quant index bits 0..2 and EG choice bits
 *    3..4 (0 = k, 1 = k-1, 2 = k+1, 3 reserved), bits
 *    5..7 reserved/rejected. Quant index > 5 rejected.
 * 7. New-mode EG-order choice via ext2: flag EG-1,
 *    mag EG-1, sign EG+1, tail EG-1/k/EG+1, exact-
 *    costed including the ext2 byte (and the ext byte
 *    and the 2-byte scheme field when they would not
 *    otherwise be written: EG bits require the field,
 *    so an all-base/unquantized frame adopting an EG
 *    delta writes the field too).
 * 8. Mode/MV section variants 2a/2b via ext2 bits
 *    6/7, exact-costed against raw/base/variant1 with
 *    the ext/ext2 bytes charged: 2a splits the variant1
 *    mode context by the NE neighbour mode (halving
 *    threshold 4096); 2b splits MV stage contexts by
 *    the previous coded diff class per axis and value-
 *    bit contexts by whether higher bits are nonzero.
 *    Variants are mutually exclusive and rejected
 *    without a coded mode section.
 *
 * Ext byte: bits 0..1 tail quant index (3 reserved),
 * bit 2 sign quant high bit, bit 3 mode variant1,
 * bit 4 tail scheme 4, bit 5 RGB branch-0/1 term,
 * bit 6 reserved/rejected, bit 7 ext2 present.
 * Ext2 byte: bits 0..1 tail EG choice (3 reserved),
 * bit 2 sign EG+1, bit 3 mag EG-1, bit 4 flag EG-1,
 * bit 5 tail scheme 5, bit 6 mode variant2a, bit 7
 * mode variant2b. EG/tail5 bits require new mode +
 * scheme field.
 *
 * Frame flag bits: 0 predicted, 1 old-mode scheme,
 * 2 new entropy mode, 3 scheme/quant (new) or old
 * quant/EG field present, 4 entropy-coded mode/MV
 * section, 5..6 tile-edge variant, 7 ext present.
 * Frame payload order: u8 flags, [old field byte |
 * 2-byte scheme/quant field] [+ ext byte [+ ext2
 * byte]], [mode/MV section], pooled tables, then per
 * tile: uvarint length + tile payload.
 * ZVX_SCHEME=f,s,m,t forces new-mode schemes (flag
 * 0..7, sign 0..7, mag 0..7, tail 0..5) for
 * measurement; quantization and EG stay exact-costed.
 * codec21.c is untouched and kept for decoding v21
 * files; older containers decode as before.
 */
#ifndef ZVX_CODEC22_H
#define ZVX_CODEC22_H

#include <stddef.h>
#include <stdint.h>

/* Encode one frame (v22 payload). rgb is packed RGB24 (w*h*3). ref is the previous
 * packed frame, or NULL for a keyframe (keyframe = 1 forces intra).
 * out must hold zvx_codec22_max_size(w, h) bytes. Returns the coded
 * length, or 0 on bad parameters. Output is deterministic for any
 * thread count (ZVX_THREADS caps the threads, as in codec12). */
size_t zvx_codec22_encode_frame(const uint8_t *rgb, const uint8_t *ref,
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
 * the first frame always exact-cost. Output is a valid v22
 * frame either way and does not depend on the thread
 * count. */
typedef struct {
    int mode;
    int since_exact;
} zvx_codec22_ent_state;

size_t zvx_codec22_encode_frame_hint(const uint8_t *rgb,
                                     const uint8_t *ref,
                                     int keyframe, uint32_t w,
                                     uint32_t h, uint8_t *out,
                                     size_t out_cap,
                                     zvx_codec22_ent_state *state);

/* Worst-case coded size of one v22 frame: the v15 bound
 * (conservative for the smaller packed tables), five
 * pooled transform table sets
 * (frame header + mask, mode/MV allowance, pooled-table
 * bound, every tile capped by its raw fallback). */
size_t zvx_codec22_max_size(uint32_t w, uint32_t h);

/* Decode one v22 frame payload into rgb (packed, w*h*3, caller
 * allocated). ref is the previous decoded frame, or NULL for a
 * keyframe. Returns 0 on success, -1 on corrupt input. The pooled
 * tables are parsed once and shared read-only; tiles decode in
 * parallel when the frame has more than one. */
int zvx_codec22_decode_frame(const uint8_t *data, size_t len,
                            const uint8_t *ref, uint8_t *rgb,
                            uint32_t w, uint32_t h);

#endif /* ZVX_CODEC22_H */
