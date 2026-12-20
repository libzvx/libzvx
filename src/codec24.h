/* codec24.h - v24 frame codec (ZVX v0.55, container v30):
 * the v23 frame codec (see codec23.h) plus an exact-chosen
 * per-frame adaptive-arithmetic sign stream for new-mode
 * frames: per-tile-reset capped-count parent-mixed model
 * over the winning sign scheme's contexts, replacing the pooled sign table
 * + rANS sign streams when (and only when) the actual bytes
 * are smaller, signalling included. Flag/mag/tail streams,
 * old mode, transforms and prediction are unchanged; frames
 * that do not pick the adaptive stream are byte-identical
 * v23 payloads. Signalling: ext byte tail-quant bits = 3
 * (reserved in v23) + an ext3 byte (bit 0 = sign-adaptive,
 * bits 1..2 = tail quant index). The implementation shares
 * codec23.c (codec24.c includes it with ZVX_CODEC24=1 and
 * the public symbols renamed), so the v23 decoder kept for
 * containers <= v29 is literally the same source with the
 * adaptive paths compiled out. HDR/alpha stay on codec3;
 * container v30 is written only for 8-bit RGB (with coded
 * audio payload v5 when audio is present, as v29). */
#ifndef ZVX_CODEC24_H
#define ZVX_CODEC24_H

#include "codec23.h"

typedef zvx_codec23_ent_state zvx_codec24_ent_state;

size_t zvx_codec24_encode_frame(const uint8_t *rgb,
                                const uint8_t *ref, int keyframe,
                                uint32_t w, uint32_t h,
                                uint8_t *out, size_t out_cap);
size_t zvx_codec24_encode_frame_hint(const uint8_t *rgb,
                                     const uint8_t *ref,
                                     int keyframe, uint32_t w,
                                     uint32_t h, uint8_t *out,
                                     size_t out_cap,
                                     zvx_codec24_ent_state *state);
size_t zvx_codec24_max_size(uint32_t w, uint32_t h);
int zvx_codec24_decode_frame(const uint8_t *data, size_t len,
                             const uint8_t *ref, uint8_t *rgb,
                             uint32_t w, uint32_t h);

#endif /* ZVX_CODEC24_H */
