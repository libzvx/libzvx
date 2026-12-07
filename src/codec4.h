/* codec4.h - v4 frame codec: tiled frames, inter prediction,
 * MED intra prediction, context-adaptive rANS.
 *
 * Container v4 frame payload (same frame header and motion data
 * as v2):
 *   u32 width, u32 height, u8 flags (bit 0: predicted frame)
 *   motion data (predicted frames only): per 16x16 block in raster
 *     order, u8 mode (0 intra, 1 inter); inter blocks add two
 *     zigzag LEB128 varints (motion vector, half-pel units)
 *   tiles in raster order: u32 length + tile bytes
 * Tile grid: ceil(width / 512) x ceil(height / 512); tiles are
 * independent (own predictor state and rANS tables).
 * Tile bytes:
 *   u32 tile_w, u32 tile_h, u8 tile_flags (bit 0: raw)
 *   raw: tile_w*tile_h*3 packed RGB bytes
 *   coded: for ctx 0..3, u16 table_count, table_count x
 *     (u16 symbol, u16 freq), then ONE context-adaptive rANS
 *     stream (u32 state + bytes) holding all tw*th*3 symbols.
 *     An empty context has table_count 0 and no table entries.
 * Residuals are zigzag values over 511 symbols. Intra pixels use
 * the MED predictor (same as v2/v3); inter pixels use
 * motion compensation. Each symbol's context (0..3) is picked
 * from the local activity act = dh + dv of its seven neighbours:
 * act <= 8 -> 0, <= 32 -> 1, <= 128 -> 2, else 3. Each context
 * has its own frequency table, normalized to sum 4096.
 */
#ifndef ZVX_CODEC4_H
#define ZVX_CODEC4_H

#include <stddef.h>
#include <stdint.h>

/* Encode one frame. rgb is packed RGB24 (w*h*3). ref is the previous
 * packed frame, or NULL for a keyframe (keyframe = 1 forces intra).
 * out must hold zvx_codec4_max_size(w, h) bytes. Returns the coded
 * length, or 0 on bad parameters. */
size_t zvx_codec4_encode_frame(const uint8_t *rgb, const uint8_t *ref,
                               int keyframe, uint32_t w, uint32_t h,
                               uint8_t *out, size_t out_cap);

/* Worst-case coded size of one v4 frame (same bound as v2: a tile
 * is still capped by the raw fallback at 9 + tw*th*3 bytes). */
size_t zvx_codec4_max_size(uint32_t w, uint32_t h);

/* Decode one v4 frame payload into rgb (packed, w*h*3, caller
 * allocated). ref is the previous decoded frame, or NULL for a
 * keyframe. Returns 0 on success, -1 on corrupt input. Tiles are
 * decoded in parallel when the frame has more than one; the
 * ZVX_THREADS environment variable caps the thread count. */
int zvx_codec4_decode_frame(const uint8_t *data, size_t len,
                            const uint8_t *ref, uint8_t *rgb,
                            uint32_t w, uint32_t h);

#endif /* ZVX_CODEC4_H */
