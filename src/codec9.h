/* codec9.h - v9 frame codec: tiled frames, inter prediction,
 * MED intra prediction, 48-context rANS, per-tile reversible
 * YCoCg-R colour-transform selection, compressed frequency
 * tables, entropy-based intra/inter mode decision, bit-packed
 * mode/MV section.
 *
 * Container v9 frame payload: identical to v8 (same frame
 * header, tile grid, tile flags, raw fallback, per-tile
 * transform selection, 48-context model and Exp-Golomb
 * frequency-table coding) except for the mode/MV section of
 * predicted frames. v8 stored one mode byte per 16x16 block
 * plus two zigzag-varint motion-vector components per inter
 * block. v9 stores:
 *   - mode bits: 1 bit per block, raster order, LSB first
 *     within each byte (1 = inter, 0 = intra);
 *   - MV-same bits: 1 bit per inter block, raster order
 *     (1 = the motion vector equals its predictor, the
 *     per-component median of the left / top / top-right
 *     neighbours' MVs, with intra or out-of-frame neighbours
 *     counting as (0,0));
 *   - for each inter block whose MV differs from the
 *     predictor, the two zigzag-varint components of
 *     (mv - predictor), raster order.
 * On clean content the old section was the file-size floor
 * (70% of the pan bench clip); the v9 section is ~8x smaller
 * there and never larger than the v8 section by more than the
 * MV-same bits.
 *
 * The encoder also decides intra vs inter by estimated coded
 * size instead of SAD (see codec9.c): sum of
 * 256*log2(1+8|residual|) over the block, in both the RGB and
 * YCoCg domains, min wins. On noisy camera footage the SAD
 * decision picked inter for 41.5% of blocks even though the
 * inter residual (difference of two noisy frames) has higher
 * entropy than intra; the entropy decision picks intra there
 * and cuts the bench footage file by ~16%. This is an
 * encoder-only change: the tile bitstream is unchanged.
 */
#ifndef ZVX_CODEC9_H
#define ZVX_CODEC9_H

#include <stddef.h>
#include <stdint.h>

/* Encode one frame. rgb is packed RGB24 (w*h*3). ref is the previous
 * packed frame, or NULL for a keyframe (keyframe = 1 forces intra).
 * out must hold zvx_codec9_max_size(w, h) bytes. Returns the coded
 * length, or 0 on bad parameters. */
size_t zvx_codec9_encode_frame(const uint8_t *rgb, const uint8_t *ref,
                               int keyframe, uint32_t w, uint32_t h,
                               uint8_t *out, size_t out_cap);

/* Worst-case coded size of one v9 frame (same bound as v4-v8:
 * a tile is capped by the raw fallback at 9 + tw*th*3 bytes,
 * so the bound does not rely on table size at all; the mode/MV
 * section fits in the per-block allowance). */
size_t zvx_codec9_max_size(uint32_t w, uint32_t h);

/* Decode one v9 frame payload into rgb (packed, w*h*3, caller
 * allocated). ref is the previous decoded frame, or NULL for a
 * keyframe. Returns 0 on success, -1 on corrupt input. Tiles are
 * decoded in parallel when the frame has more than one; the
 * ZVX_THREADS environment variable caps the thread count. */
int zvx_codec9_decode_frame(const uint8_t *data, size_t len,
                            const uint8_t *ref, uint8_t *rgb,
                            uint32_t w, uint32_t h);

#endif /* ZVX_CODEC9_H */
