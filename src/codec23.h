/* codec23.h - v23 frame codec (ZVX v0.45, container v24):
 * the v22 frame codec (see codec22.h for the prediction,
 * transform, scheme and table layouts it inherits) with:
 *
 * 1. Lane-gated rANS tiles: tile header bits 4..5 carry a
 *    lane code (0 = 4 lanes, 1 = 2, 2 = 1, 3 reserved/
 *    rejected; bits 6..7 reserved, raw tiles are exactly
 *    0x01). The encoder writes 2 lanes for a coded tile
 *    whose estimated coded size is under 4096 bytes (the
 *    per-stream state header halves from 16 to 8 bytes
 *    where the flush dominates) and 4 lanes otherwise;
 *    the decoder also accepts 1 lane. ZVX_LANES=1/2/4
 *    forces the encoder lane count (tests/measurement).
 * 2. Sign scheme 8 = sign 3 x WW-sign class (7290
 *    contexts: ctx = sign3ctx*3 + wwsign3, where wwsign3
 *    is the sign class of the same channel's WW residual,
 *    0 when WW is zero or absent). Signalled by ext bit 6
 *    with the scheme-field sign bits = 3; ext bit 6 with
 *    any other sign field (or without new mode + scheme
 *    field) is rejected. Exact-costed including the ext
 *    byte when it would not otherwise be written.
 * 3. Old-mode EG dk=-2 via old-field EG choice value 3
 *    (0 = k, 1 = k-1, 2 = k+1, 3 = k-2), jointly
 *    exact-costed with the quant shift as before.
 * 4. Encode speed (byte-identical intent): always_inline
 *    new-mode emit, calling thread joins the pool with
 *    dynamic job grabbing and a default cap at the online
 *    CPU count, exact-division binary costing, AVX2
 *    present-scan / histogram clones.
 *
 * Ext byte: bits 0..1 tail quant index (3 reserved),
 * bit 2 sign quant high bit, bit 3 mode variant1,
 * bit 4 tail scheme 4, bit 5 RGB branch-0/1 term,
 * bit 6 sign scheme 8, bit 7 ext2 present. Ext2 and the
 * frame flag bits are as v22 (codec22.h).
 * ZVX_SCHEME=f,s,m,t forces new-mode schemes (flag
 * 0..7, sign 0..8, mag 0..7, tail 0..5) for
 * measurement; quantization and EG stay exact-costed.
 * HDR/alpha stay container v3; v1-v23 files decode
 * bit-exact through their own codec paths (codec22.c is
 * untouched and kept for v22/v23 containers).
 */
#ifndef ZVX_CODEC23_H
#define ZVX_CODEC23_H

#include <stddef.h>
#include <stdint.h>

/* Encode one frame (v23 payload). rgb is packed RGB24 (w*h*3). ref is the previous
 * packed frame, or NULL for a keyframe (keyframe = 1 forces intra).
 * out must hold zvx_codec23_max_size(w, h) bytes. Returns the coded
 * length, or 0 on bad parameters. Output is deterministic for any
 * thread count (ZVX_THREADS caps the threads, as in codec12). */
size_t zvx_codec23_encode_frame(const uint8_t *rgb, const uint8_t *ref,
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
 * the first frame always exact-cost. Output is a valid v23
 * frame either way and does not depend on the thread
 * count. */
typedef struct {
    int mode;
    int since_exact;
    /* codec24 adaptive-sign speculation hint (v0.57):
     * 0 = do not skip the fused rANS sign step, 1 = skip
     * it (previous frame's adaptive stream provably won),
     * 2 = skip-retry, >2 = adaptive wins but the provable
     * bound was too weak; count down one per adaptive
     * frame, retrying the skip at 2. Zero-initialised
     * (the encoder context is calloc'd); the hint only
     * ever affects speed, never the emitted bytes. */
    int sign_ad_hint;
    /* codec25 adaptive-flag speculation hint (v0.59):
     * same state machine as sign_ad_hint, for skipping
     * the fused rANS flag step. Speed only, never bytes. */
    int flag_ad_hint;
} zvx_codec23_ent_state;

size_t zvx_codec23_encode_frame_hint(const uint8_t *rgb,
                                     const uint8_t *ref,
                                     int keyframe, uint32_t w,
                                     uint32_t h, uint8_t *out,
                                     size_t out_cap,
                                     zvx_codec23_ent_state *state);

/* Worst-case coded size of one v23 frame: the v15 bound
 * (conservative for the smaller packed tables), five
 * pooled transform table sets
 * (frame header + mask, mode/MV allowance, pooled-table
 * bound, every tile capped by its raw fallback). */
size_t zvx_codec23_max_size(uint32_t w, uint32_t h);

/* Decode one v23 frame payload into rgb (packed, w*h*3, caller
 * allocated). ref is the previous decoded frame, or NULL for a
 * keyframe. Returns 0 on success, -1 on corrupt input. The pooled
 * tables are parsed once and shared read-only; tiles decode in
 * parallel when the frame has more than one. */
int zvx_codec23_decode_frame(const uint8_t *data, size_t len,
                            const uint8_t *ref, uint8_t *rgb,
                            uint32_t w, uint32_t h);

#endif /* ZVX_CODEC23_H */
