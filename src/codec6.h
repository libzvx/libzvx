/* codec6.h - v6 frame codec: tiled frames, inter prediction,
 * MED intra prediction, 24-context rANS, per-tile reversible
 * YCoCg-R colour-transform selection.
 *
 * Container v6 frame payload: identical to v5 (same frame
 * header, motion data, tile grid, tile flags, raw fallback and
 * per-tile transform selection) except for the rANS context
 * model. v5 coded every symbol with one of four activity-band
 * tables shared across channels and prediction modes; v6 splits
 * those tables by channel and by intra/inter, for 24 contexts
 * per tile:
 *   ctx = band*6 + inter*3 + ch
 * where the band comes from the local activity act = dh + dv of
 * the symbol's seven neighbours (act <= 8 -> 0, <= 32 -> 1,
 * <= 128 -> 2, else 3), exactly as in v4/v5. Channel and mode
 * are known to the decoder before each symbol, so the split
 * costs no signalling; the tile stores 24 frequency tables
 * (ctx 0..23, each a u16 count plus count x (u16 symbol, u16
 * freq), empty contexts count 0) before the single
 * context-adaptive rANS stream.
 *
 * Measured against the v5 model on the bench clips (exact
 * encoder residuals, table overhead included): footage -5.9%,
 * ball -37%, pan -32% of coded tile bytes. Finer activity
 * bands and previous-residual contexts were measured and
 * rejected: their table overhead ate the entropy gain.
 */
#ifndef ZVX_CODEC6_H
#define ZVX_CODEC6_H

#include <stddef.h>
#include <stdint.h>

/* Encode one frame. rgb is packed RGB24 (w*h*3). ref is the previous
 * packed frame, or NULL for a keyframe (keyframe = 1 forces intra).
 * out must hold zvx_codec6_max_size(w, h) bytes. Returns the coded
 * length, or 0 on bad parameters. */
size_t zvx_codec6_encode_frame(const uint8_t *rgb, const uint8_t *ref,
                               int keyframe, uint32_t w, uint32_t h,
                               uint8_t *out, size_t out_cap);

/* Worst-case coded size of one v6 frame (same bound as v4/v5: a
 * tile is still capped by the raw fallback at 9 + tw*th*3 bytes). */
size_t zvx_codec6_max_size(uint32_t w, uint32_t h);

/* Decode one v6 frame payload into rgb (packed, w*h*3, caller
 * allocated). ref is the previous decoded frame, or NULL for a
 * keyframe. Returns 0 on success, -1 on corrupt input. Tiles are
 * decoded in parallel when the frame has more than one; the
 * ZVX_THREADS environment variable caps the thread count. */
int zvx_codec6_decode_frame(const uint8_t *data, size_t len,
                            const uint8_t *ref, uint8_t *rgb,
                            uint32_t w, uint32_t h);

#endif /* ZVX_CODEC6_H */
