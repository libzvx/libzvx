/* codec2.h - v2 frame codec: tiled frames, inter prediction, rANS.
 *
 * Container v2 frame payload:
 *   u32 width, u32 height, u8 flags (bit 0: predicted frame)
 *   motion data (predicted frames only): per 16x16 block in raster
 *     order, u8 mode (0 intra, 1 inter); inter blocks add two
 *     zigzag LEB128 varints (motion vector, half-pel units)
 *   tiles in raster order: u32 length + tile bytes
 * Tile grid: ceil(width / 512) x ceil(height / 512); tiles are
 * independent (own predictor state and rANS table).
 * Tile bytes:
 *   u32 tile_w, u32 tile_h, u8 tile_flags (bit 0: raw)
 *   raw: tile_w*tile_h*3 packed RGB bytes
 *   coded: u16 table_count, table_count x (u16 symbol, u16 freq),
 *     then the rANS stream (u32 state + bytes)
 */
#ifndef ZVX_CODEC2_H
#define ZVX_CODEC2_H

#include <stddef.h>
#include <stdint.h>

/* Encode one frame. rgb is packed RGB24 (w*h*3). ref is the previous
 * packed frame, or NULL for a keyframe (keyframe = 1 forces intra).
 * out must hold zvx_codec2_max_size(w, h) bytes. Returns the coded
 * length, or 0 on bad parameters. */
size_t zvx_codec2_encode_frame(const uint8_t *rgb, const uint8_t *ref,
                               int keyframe, uint32_t w, uint32_t h,
                               uint8_t *out, size_t out_cap);

/* Worst-case coded size of one v2 frame. */
size_t zvx_codec2_max_size(uint32_t w, uint32_t h);

/* Decode one v2 frame payload into rgb (packed, w*h*3, caller
 * allocated). ref is the previous decoded frame, or NULL for a
 * keyframe. Returns 0 on success, -1 on corrupt input. Tiles are
 * decoded in parallel when the frame has more than one; the
 * ZVX_THREADS environment variable caps the thread count. */
int zvx_codec2_decode_frame(const uint8_t *data, size_t len,
                            const uint8_t *ref, uint8_t *rgb,
                            uint32_t w, uint32_t h);

#endif /* ZVX_CODEC2_H */
