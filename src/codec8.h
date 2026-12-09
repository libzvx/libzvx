/* codec8.h - v8 frame codec: tiled frames, inter prediction,
 * MED intra prediction, 48-context rANS, per-tile reversible
 * YCoCg-R colour-transform selection, compressed frequency
 * tables.
 *
 * Container v8 frame payload: identical to v7 (same frame
 * header, motion data, tile grid, tile flags, raw fallback,
 * per-tile transform selection and Exp-Golomb frequency-table
 * coding) except for the context model. v7 used 24 contexts,
 * ctx = band*6 + inter*3 + ch (4 activity bands x intra/inter
 * x channel). v8 splits each of those by whether the previous
 * symbol in tile raster order (channels interleaved, reset to
 * zero at the tile start) was zero or not:
 *   ctx = (band*6 + inter*3 + ch)*2 + (prev_symbol != 0)
 * for 48 contexts. The decoder knows the previous symbol, so
 * the split costs nothing to signal.
 *
 * Why: measured on the exact v0.12 encoder residuals with exact
 * Exp-Golomb table costing (hidden_files/proto-v013), the
 * prev-zero split is worth -2.75% on the real bench footage,
 * -21.5% on ball and -4.1% on pan (tile payload; pan frame
 * level ~-1.4% because mode/MV bytes dominate there). Finer
 * prev-magnitude classes (3/4), 8 activity bands, same-channel
 * prev and direction splits were all measured and lost to
 * this one on footage: almost all the gain is zero-vs-nonzero,
 * and extra contexts eat it back in table bytes. In v0.11 this
 * idea was rejected on table overhead -- that was an artifact
 * of the old 4-byte table entries; v0.12's Exp-Golomb tables
 * made it pay.
 */
#ifndef ZVX_CODEC8_H
#define ZVX_CODEC8_H

#include <stddef.h>
#include <stdint.h>

/* Encode one frame. rgb is packed RGB24 (w*h*3). ref is the previous
 * packed frame, or NULL for a keyframe (keyframe = 1 forces intra).
 * out must hold zvx_codec8_max_size(w, h) bytes. Returns the coded
 * length, or 0 on bad parameters. */
size_t zvx_codec8_encode_frame(const uint8_t *rgb, const uint8_t *ref,
                               int keyframe, uint32_t w, uint32_t h,
                               uint8_t *out, size_t out_cap);

/* Worst-case coded size of one v8 frame (same bound as v4-v7:
 * a tile is capped by the raw fallback at 9 + tw*th*3 bytes,
 * so the bound does not rely on table size at all). */
size_t zvx_codec8_max_size(uint32_t w, uint32_t h);

/* Decode one v8 frame payload into rgb (packed, w*h*3, caller
 * allocated). ref is the previous decoded frame, or NULL for a
 * keyframe. Returns 0 on success, -1 on corrupt input. Tiles are
 * decoded in parallel when the frame has more than one; the
 * ZVX_THREADS environment variable caps the thread count. */
int zvx_codec8_decode_frame(const uint8_t *data, size_t len,
                            const uint8_t *ref, uint8_t *rgb,
                            uint32_t w, uint32_t h);

#endif /* ZVX_CODEC8_H */
