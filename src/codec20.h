/* codec20.h - v20 frame codec (ZVX v0.38, merged): the
 * v19 frame codec (see codec19.h) with entropy-structure
 * changes measured by exact costing on the real
 * encoder's residuals in hidden_files/v038-size-a, plus
 * signalling trims and a keyframe flip from
 * hidden_files/v038-size-b (its variable tile geometry
 * was deferred: tiles stay 512x512, so tile dimensions
 * are never stored). Prediction, transforms and mode
 * decision are otherwise unchanged from v19.
 *
 * 1. A sixth context scheme for the flag/sign/magnitude
 *    streams and a fourth tail scheme, exact-costed per
 *    frame like the existing schemes; counts are
 *    histogrammed in their own NC_* arrays:
 *      flag 5: flag 4 with the band3/inter rows split by
 *              wmag5 instead of wmag3 (5148):
 *              hi ctx = 2304 + hi*15 + wmag5*3 + nmag3,
 *              then x2 + phase as flag 4.
 *      mag 5:  mag 4 with nemag3 (NE magnitude class 3)
 *              in place of nmag3 (5292):
 *              ctx = base*21 + wmag7*3 + nemag3.
 *      sign 5: sign 4 split by (mag>=8) (4860):
 *              ctx = (base*9 + nnsign3*3 + wsign3)*2
 *                    + (mag>=8).
 *      tail 3: tail 2 split by wmag5 (600):
 *              ctx = (base*10 + grad*5 + nmag5)*5 + wmag5.
 *    Flag/magnitude/sign schemes 6..7 are reserved and
 *    rejected on decode; all tail values 0..3 are used.
 * 2. Every quantization index is exact-costed (v19 costed
 *    only {0, max}): flag shifts {0,2,3,4}, magnitude
 *    {0,2,4,5}, sign {0,3,5,6} (was {0,4}), tail
 *    {0,1,2} (was unquantized). Table coding is as v19
 *    (divided frequencies, Exp-Golomb order reduced by
 *    the shift: binary EG(9-shift), magnitude
 *    EG(8-shift), tail EG(3-shift)).
 * 3. Old-mode table quantization, exact-costed jointly
 *    with the 60/234 scheme choice: shifts {0,1,2},
 *    generic EG(4-shift). Signalled by frame flag bit 3
 *    in old mode plus a 1-byte field (bits 0..1 quant
 *    index, 3 reserved, bits 2..7 reserved/rejected);
 *    absent (bit 3 clear) means shift 0. The field is
 *    omitted when no tile is coded.
 * 4. Signalling for 2: the 2-byte scheme/quant field is
 *    as v19 (bits 0..2 flag scheme, 3..5 sign scheme,
 *    6..8 magnitude scheme, 9..10 tail scheme, 11..12
 *    flag quant index, 13 sign quant index low bit,
 *    14..15 magnitude quant index; present iff bit 3 in
 *    new mode). Frame flag bit 7 now signals a 1-byte
 *    extension field after the 2-byte field (before the
 *    mode/MV section): bits 0..1 tail quant index
 *    (3 reserved), bit 2 sign quant index high bit,
 *    bits 3..7 reserved. The extension is written only
 *    when tail quant != 0 or sign quant >= 2; bit 7
 *    without new mode + bit 3, reserved bits and
 *    reserved values are rejected on decode.
 *
 * 5. Signalling trims (v038-size-b): the tile header is
 *    1 flags byte (was u32 tw, u32 th, u8 flags;
 *    dimensions come from the 512 grid): bit 0 raw,
 *    bits 1..3 transform (5..7 invalid), bits 4..7
 *    reserved/rejected; a raw tile is exactly
 *    0x01 + tw*th*3 packed RGB bytes. Tile lengths in
 *    the frame are unsigned LEB128 uvarints (was u32).
 *    In new mode the flag/magnitude/sign sub-streams
 *    carry uvarint lengths (was u32 each) and the tail
 *    sub-stream length is derived from the tile body
 *    (no length stored); each sub-stream still starts
 *    with its 16-byte lane-state header. Old-mode tile
 *    bodies are unchanged apart from the 1-byte header.
 * 6. Keyframe flip (encoder-only, no format change): a
 *    predicted frame with <= 2 inter blocks whose total
 *    estimated benefit is <= 16 bytes is coded as a
 *    keyframe (flag bit 0 clear, no mode/MV section).
 *    ZVX_KF_MAX_INTER overrides the cap (-1 disables).
 *    The tool marks the container index from the coded
 *    flag byte, so flipped frames index as keyframes.
 *
 * Frame flag bits: 0 predicted, 1 old-mode scheme,
 * 2 new entropy mode, 3 scheme/quant (new) or old-quant
 * field present, 4 entropy-coded mode/MV section,
 * 5..6 tile-edge variant, 7 extension field present
 * (new mode only). Frame payload order: u32 w, u32 h,
 * u8 flags, [old-quant byte | 2-byte scheme/quant field
 * [+ ext byte]], [mode/MV section], pooled tables,
 * then per tile: uvarint length + tile payload.
 * ZVX_SCHEME=f,s,m,t forces new-mode schemes (flag
 * 0..5, sign 0..5, mag 0..5, tail 0..3) for
 * measurement; quantization stays exact-costed.
 * codec19.c is untouched and kept for decoding v19
 * files; older containers decode as before.
 */
#ifndef ZVX_CODEC20_H
#define ZVX_CODEC20_H

#include <stddef.h>
#include <stdint.h>

/* Encode one frame (v20 payload). rgb is packed RGB24 (w*h*3). ref is the previous
 * packed frame, or NULL for a keyframe (keyframe = 1 forces intra).
 * out must hold zvx_codec20_max_size(w, h) bytes. Returns the coded
 * length, or 0 on bad parameters. Output is deterministic for any
 * thread count (ZVX_THREADS caps the threads, as in codec12). */
size_t zvx_codec20_encode_frame(const uint8_t *rgb, const uint8_t *ref,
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
 * the first frame always exact-cost. Output is a valid v20
 * frame either way and does not depend on the thread
 * count. */
typedef struct {
    int mode;
    int since_exact;
} zvx_codec20_ent_state;

size_t zvx_codec20_encode_frame_hint(const uint8_t *rgb,
                                     const uint8_t *ref,
                                     int keyframe, uint32_t w,
                                     uint32_t h, uint8_t *out,
                                     size_t out_cap,
                                     zvx_codec20_ent_state *state);

/* Worst-case coded size of one v20 frame: the v15 bound
 * (conservative for the smaller packed tables), five
 * pooled transform table sets
 * (frame header + mask, mode/MV allowance, pooled-table
 * bound, every tile capped by its raw fallback). */
size_t zvx_codec20_max_size(uint32_t w, uint32_t h);

/* Decode one v20 frame payload into rgb (packed, w*h*3, caller
 * allocated). ref is the previous decoded frame, or NULL for a
 * keyframe. Returns 0 on success, -1 on corrupt input. The pooled
 * tables are parsed once and shared read-only; tiles decode in
 * parallel when the frame has more than one. */
int zvx_codec20_decode_frame(const uint8_t *data, size_t len,
                            const uint8_t *ref, uint8_t *rgb,
                            uint32_t w, uint32_t h);

#endif /* ZVX_CODEC20_H */
