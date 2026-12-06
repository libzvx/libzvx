/* codec3.h - v3 frame codec: HDR bit depths (10/12/16-bit) + alpha.
 *
 * Container v3 frame payload:
 *   u32 width, u32 height, u8 flags (bit 0: predicted frame),
 *   u8 bit_depth (8/10/12/16), u8 has_alpha, u8 reserved
 *   motion data (predicted frames only): per 16x16 block in raster
 *     order, u8 mode (0 intra, 1 inter); inter blocks add two
 *     zigzag LEB128 varints (motion vector, half-pel units)
 *   tiles in raster order: u32 length + tile bytes
 * Tile grid: ceil(width / 512) x ceil(height / 512); tiles are
 * independent (own predictor state and rANS table).
 * Tile bytes:
 *   u32 tile_w, u32 tile_h, u8 tile_flags (bit 0: raw)
 *   raw: tile_w*tile_h*channels samples, 1 byte each at 8-bit,
 *     2 bytes (little-endian uint16) at 10/12/16-bit, channels in
 *     R,G,B,A order, raster order within the tile
 *   coded: u16 table_count, table_count x (u32 symbol, u16 freq),
 *     then the rANS stream (u32 state + bytes)
 * Residuals are zigzag values 0..2*(2^bit_depth - 1), coded with
 * rANS over that alphabet (see rans.h). Frames are planar uint16.
 */
#ifndef ZVX_CODEC3_H
#define ZVX_CODEC3_H

#include <stddef.h>
#include <stdint.h>

/* Encode one frame. planes[0..2] are R,G,B; planes[3] is alpha when
 * has_alpha is set (NULL otherwise). strides are samples per row.
 * ref_planes is the previous frame in the same layout, or NULL for
 * a keyframe (keyframe = 1 forces intra). out must hold
 * zvx_codec3_max_size(w, h, has_alpha) bytes. Returns the coded
 * length, or 0 on bad parameters. */
size_t zvx_codec3_encode_frame(const uint16_t *planes[4],
                               const uint32_t strides[4],
                               const uint16_t *ref_planes[4],
                               int keyframe, uint32_t w, uint32_t h,
                               int bit_depth, int has_alpha,
                               uint8_t *out, size_t out_cap);

/* Worst-case coded size of one v3 frame. */
size_t zvx_codec3_max_size(uint32_t w, uint32_t h, int has_alpha);

/* Decode one v3 frame payload into planes (caller allocated).
 * ref_planes is the previous decoded frame, or NULL for a keyframe.
 * Returns 0 on success, -1 on corrupt input. Tiles are decoded in
 * parallel when the frame has more than one; the ZVX_THREADS
 * environment variable caps the thread count. */
int zvx_codec3_decode_frame(const uint8_t *data, size_t len,
                            const uint16_t *ref_planes[4],
                            uint16_t *planes[4],
                            const uint32_t strides[4],
                            uint32_t w, uint32_t h,
                            int bit_depth, int has_alpha);

#endif /* ZVX_CODEC3_H */
