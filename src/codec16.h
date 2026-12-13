/* codec16.h - v16 frame codec (ZVX v0.30): the v15 frame
 * codec (frame-pooled rANS frequency tables, per-tile
 * choice among five reversible colour transforms with the
 * per-frame Ylift policy, interleaved 4-state rANS tile
 * streams, per-frame entropy-mode choice with
 * previous-frame hint, neighbour-feature new-mode
 * contexts) with three format changes (v030-size):
 *
 * 1. Packed table bitstreams: each (transform, set) pooled
 *    frequency table set is one bitstream, byte-aligned
 *    only at the end of the set. Binary (flag/sign)
 *    contexts: esc-min code, v = min(f1, 4096 - f1);
 *    v = 0 (including empty) = 2 bits (escape + side),
 *    else 1 escape bit + EG4(v - 1) + side bit (side
 *    omitted at v = 2048). Magnitude contexts: 1-bit
 *    empty escape, else 1 + 8-bit bitmap over symbols
 *    1..8 + EG4(freq - 1) for present symbols except the
 *    last (derived from the 4096 sum). Generic (tail /
 *    old-mode) contexts: 1-bit empty escape, else 1 +
 *    EG_count(count - 1) + EG0 gaps + EGk(freq - 1)
 *    except the last present symbol (derived); tail
 *    k = 3, count_k = 2, old mode k = 4, count_k = 0.
 *    Empty contexts: binary 2 bits, magnitude/generic
 *    1 bit.
 * 2. Rich new-mode contexts, exact-costed per frame
 *    against the v15 base contexts (frame flag bit 3):
 *    flag base<384 split by grad x branch (384*6 + 18 =
 *    2322), sign base split by channel-0 sign class x
 *    current-magnitude class (270*12 = 3240);
 *    magnitude 252 and tail 12 unchanged.
 * 3. Gradient-branch intra predictor
 *    (3*AVG(W, N) + (W + N - NW) + 1) / 4 + (NE - N) / 8,
 *    AVG = (W + N + 1) / 2, C truncating division, in both
 *    entropy modes.
 *
 * Measured vs v0.29 (v030-size prototype): footage
 * -1.140%, pan -6.05%, ball -13.68%, demo -13.52%,
 * noise unchanged. codec15.c is untouched and kept for
 * decoding v15 files.
 *
 * Container v16 frame payload (all integers little-endian):
 *
 *   u32 width, u32 height, u8 flags
 *     flags bit 0: predicted frame (mode/MV section follows)
 *     flags bit 1: old-mode context scheme (0 = 60 contexts,
 *                  1 = 234 contexts; must be 0 in new mode)
 *     flags bit 2: entropy mode (0 = old, 1 = new)
 *     flags bit 3: rich new-mode contexts (2322 flag /
 *                  3240 sign instead of 402 / 270; only
 *                  valid with bit 2 set, must be 0 in
 *                  old mode)
 *     flags bits 4..7: reserved, must be zero
 *   [mode/MV section, predicted frames only: identical to
 *    v9-v15]
 *   u8 transform mask: bit d (d = 0..4) is set iff the pooled
 *     frequency tables for transform d follow; bits 5..7 must
 *     be zero. A transform with no coded tile in the frame
 *     has no tables.
 *   For each set mask bit d, in increasing d: the pooled
 *     frequency tables of transform d as packed table
 *     bitstreams (old mode: one generic set, 60 or 234
 *     contexts, alphabet 511 symbols for transform 0
 *     (RGB) and 1021 for transforms 1..4; new mode:
 *     flag/magnitude/sign/tail sets in that order, flag
 *     and sign at rich or base context counts per flag
 *     bit 3). Each set's bitstream is zero-padded to a
 *     byte boundary at its end; nonzero padding is
 *     corrupt.
 *   Tiles in raster order over the 512x512 tile grid, each as
 *   u32 tile_len followed by tile_len bytes:
 *     u32 tile_width, u32 tile_height, u8 tile_flags
 *       tile_flags bit 0: raw tile (tile_width*tile_height*3
 *         packed RGB bytes follow; bits 1..3 must be zero)
 *       tile_flags bits 1..3: transform of a coded tile
 *         (0 RGB, 1 YCoCg-R, 2 Gdiff, 3 Rdiff, 4 Ylift;
 *         5..7 invalid); the mask bit for it must be set
 *       tile_flags bits 4..7: reserved, must be zero
 *     coded tile body: as in v15 (one interleaved 4-state
 *       rANS stream in old mode; flag/magnitude/sign/tail
 *       sub-streams in new mode).
 *
 * Transforms: RGB, YCoCg-R, Gdiff, Rdiff and Ylift as in
 * v15 (Ylift forward Y = G + floor((R - G + B - G) / 4),
 * u = R - G, v = B - G; inverse G = Y - floor((u + v) / 4),
 * R = G + u, B = G + v; channel 0 in 0..255, channels
 * 1..2 in -255..255).
 *
 * Inter prediction, intra prediction (MED with the
 * gradient-branch predictor above and the mode-shift
 * bias), contexts and encoder decisions are as in v15,
 * except the packed tables, rich contexts and predictor
 * above. ZVX_TPOLICY=gate|ylift forces one transform
 * policy for measurement; the default (auto, also any
 * other value) is the aggregated-estimate decision. The
 * choice does not depend on the thread count. */
#ifndef ZVX_CODEC16_H
#define ZVX_CODEC16_H

#include <stddef.h>
#include <stdint.h>

/* Encode one frame (v16 payload). rgb is packed RGB24 (w*h*3). ref is the previous
 * packed frame, or NULL for a keyframe (keyframe = 1 forces intra).
 * out must hold zvx_codec16_max_size(w, h) bytes. Returns the coded
 * length, or 0 on bad parameters. Output is deterministic for any
 * thread count (ZVX_THREADS caps the threads, as in codec12). */
size_t zvx_codec16_encode_frame(const uint8_t *rgb, const uint8_t *ref,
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
 * the first frame always exact-cost. Output is a valid v16
 * frame either way and does not depend on the thread
 * count. */
typedef struct {
    int mode;
    int since_exact;
} zvx_codec16_ent_state;

size_t zvx_codec16_encode_frame_hint(const uint8_t *rgb,
                                     const uint8_t *ref,
                                     int keyframe, uint32_t w,
                                     uint32_t h, uint8_t *out,
                                     size_t out_cap,
                                     zvx_codec16_ent_state *state);

/* Worst-case coded size of one v16 frame: the v15 bound
 * (conservative for the smaller packed tables), five
 * pooled transform table sets
 * (frame header + mask, mode/MV allowance, pooled-table
 * bound, every tile capped by its raw fallback). */
size_t zvx_codec16_max_size(uint32_t w, uint32_t h);

/* Decode one v16 frame payload into rgb (packed, w*h*3, caller
 * allocated). ref is the previous decoded frame, or NULL for a
 * keyframe. Returns 0 on success, -1 on corrupt input. The pooled
 * tables are parsed once and shared read-only; tiles decode in
 * parallel when the frame has more than one. */
int zvx_codec16_decode_frame(const uint8_t *data, size_t len,
                            const uint8_t *ref, uint8_t *rgb,
                            uint32_t w, uint32_t h);

#endif /* ZVX_CODEC16_H */
