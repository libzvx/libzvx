/* codec25.h - v25 frame codec (ZVX v0.58, container v32):
 * the v24 frame codec (see codec24.h) plus an exact-chosen
 * per-frame adaptive-arithmetic flag stream for new-mode
 * frames, analogous to the v24 adaptive sign stream:
 * per-tile-reset KT (alpha=1, count cap 4096) model over
 * the winning flag scheme's contexts, replacing the pooled
 * flag table + rANS flag streams when (and only when) the
 * actual bytes are smaller, signalling included. The flag
 * and sign adaptive streams are exact-chosen jointly over
 * the four combinations (neither / sign / flag / both), so
 * no frame regresses and the shared ext3 signalling byte
 * is charged once. Signalling: ext byte tail-quant bits
 * = 3 (ext3 marker, as v24) + an ext3 byte (bit 0 =
 * sign-adaptive, bits 1..2 = tail quant index, bit 3 =
 * flag-adaptive, bits 4..7 reserved). The implementation
 * shares codec23.c (codec25.c includes it with
 * ZVX_CODEC24=1 and ZVX_CODEC25=1 and the public symbols
 * renamed), so the v24 decoder kept for containers
 * v30/v31 is the same source with the flag-adaptive paths
 * compiled out and rejects the ext3 flag bit as reserved.
 * HDR/alpha stay on codec3; container v32 is written only
 * for 8-bit RGB (with coded audio payload v6 when audio
 * is present, as v31; HDR/alpha keep v31 with audio and
 * v3 video-only). */
#ifndef ZVX_CODEC25_H
#define ZVX_CODEC25_H

#include "codec23.h"

typedef zvx_codec23_ent_state zvx_codec25_ent_state;

size_t zvx_codec25_encode_frame(const uint8_t *rgb,
                                const uint8_t *ref, int keyframe,
                                uint32_t w, uint32_t h,
                                uint8_t *out, size_t out_cap);
size_t zvx_codec25_encode_frame_hint(const uint8_t *rgb,
                                     const uint8_t *ref,
                                     int keyframe, uint32_t w,
                                     uint32_t h, uint8_t *out,
                                     size_t out_cap,
                                     zvx_codec25_ent_state *state);
size_t zvx_codec25_max_size(uint32_t w, uint32_t h);
int zvx_codec25_decode_frame(const uint8_t *data, size_t len,
                             const uint8_t *ref, uint8_t *rgb,
                             uint32_t w, uint32_t h);

#endif /* ZVX_CODEC25_H */
