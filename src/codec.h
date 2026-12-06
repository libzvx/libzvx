/* codec.h - internal tile codec: MED prediction + Rice coding.
 *
 * v0.2 uses a simple, honest scheme: per-pixel MED prediction
 * (JPEG-LS style) on each RGB channel, zigzag-mapped residuals,
 * Golomb-Rice coded with the best parameter k (0..4) per frame.
 * If the coded form is larger than the raw pixels, the frame is
 * stored raw instead, so a frame never grows beyond raw + 9 bytes.
 * rANS replaces Rice in v0.3.
 */
#ifndef ZVX_CODEC_H
#define ZVX_CODEC_H

#include <stddef.h>
#include <stdint.h>

/* Encode one RGB8 tile (packed RGB24, w*h*3 bytes) into out.
 * out must hold zvx_codec_max_size(w, h) bytes. Returns the coded
 * length, or 0 on bad parameters. */
size_t zvx_codec_encode_tile(const uint8_t *rgb, uint32_t w, uint32_t h,
                             uint8_t *out, size_t out_cap);

/* Worst-case coded size for a tile (raw fallback + 9-byte header). */
size_t zvx_codec_max_size(uint32_t w, uint32_t h);

/* Decode one tile payload into rgb (w*h*3 bytes, caller-allocated).
 * w and h are the expected dimensions from the stream descriptor.
 * Returns 0 on success, -1 on corrupt or truncated input. */
int zvx_codec_decode_tile(const uint8_t *data, size_t len,
                          uint8_t *rgb, uint32_t w, uint32_t h);

#endif /* ZVX_CODEC_H */
