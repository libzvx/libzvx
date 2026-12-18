/* audio.h - lossless coded audio payload (container v25/v26).
 *
 * A coded audio frame payload replaces raw interleaved PCM
 * (16/24-bit little-endian, as in the audio descriptor) with:
 *   u8 header, payload v1: bit 0 = mid/side channel coupling
 *     (2 channels only), bits 1..2 = Rice partition order
 *     p (0..3), bits 3..7 reserved (zero)
 *   u8 header, payload v2 (container v26; bit 7 set, which a
 *     v1 decoder rejects as reserved): bits 0..1 coupling
 *     mode (0 independent, 1 mid/side, 2 left/side,
 *     3 right/side; nonzero needs 2 channels), bits 2..3
 *     partition order p, bits 4..5 entropy mode (0 = Rice
 *     partitions as v1, 1 = context Rice, which requires
 *     p = 0), bit 6 reserved (zero)
 *   uvarint nsamples (samples per channel, >= 1)
 *   one byte-aligned substream per channel:
 *     u8: bits 0..2 predictor type, bits 3..7 Rice parameter
 *       k (0..31; zero when p > 0 or entropy mode 1, where
 *       the per-partition / per-context k values follow as
 *       packed nibbles)
 *       predictor types: 0..3 = fixed predictors of that
 *       order (0, x[i-1], 2x[i-1]-x[i-2],
 *       3x[i-1]-3x[i-2]+x[i-3]), 4 = LPC (next byte is
 *       order-1 in bits 0..4, order 1..32, shift-8 in
 *       bits 5..7, then order int16 LE coefficients;
 *       prediction is floor(sum(coef[j]*x[i-1-j]) /
 *       2^shift)), 5 = constant (every sample equals the
 *       first; no k nibbles in any mode)
 *     [partition k nibbles, ceil(2^p / 2) bytes, p > 0]
 *     [context k nibbles, 2 bytes, entropy mode 1: k for
 *       contexts 0..3, high nibble first. The context of a
 *       residual is min(bitlen(prev_zz) / 2, 3) where
 *       prev_zz is the previous zigzag residual in the
 *       channel (0 before the first, bitlen(0) = 0)]
 *     MSB-first bitstream: warmup samples (the first
 *       `order` samples, raw two's-complement bits at the
 *       channel bit depth; the side channel of a coupled
 *       pair uses depth+1), then Rice-coded zigzag
 *       residuals (unary quotient, then k remainder bits),
 *       zero-padded to a byte boundary. Type 5 stores only
 *       the first sample.
 * Coupling: mid/side mid = floor((L+R)/2), side = L-R;
 * left/side (L, R-L); right/side (R, L-R).
 *
 * The encoder exact-costs every predictor (fixed 0..3, LPC
 * orders 4/8/12/16/24/32 at shifts 11/13/15, constant), the
 * Rice parameter(s), the partition order, the coupling mode
 * and (payload v2) the entropy mode, and the caller writes
 * the coded form only when it is strictly smaller than the
 * PCM form including frame-header signalling, so coded
 * audio never regresses a frame. A v2-capable encode still
 * emits the v1 header when the winner is representable in
 * v1 (coupling 0/1, entropy 0). */
#ifndef ZVX_AUDIO_H
#define ZVX_AUDIO_H

#include <stddef.h>
#include <stdint.h>

#include "zvx/zvx.h"

/* Encode interleaved PCM into a coded payload. out must hold
 * pcm_len + 64 + 32*channels bytes. Returns the coded length,
 * or 0 on bad parameters / allocation failure. The result may
 * be larger than pcm_len; the caller exact-chooses.
 * zvx_audio_encode emits payload v1 only (byte-identical to
 * v0.48); _ex with allow_v2 also exact-costs the v2 coupling
 * modes and context Rice. */
size_t zvx_audio_encode(const uint8_t *pcm, size_t pcm_len,
                        const zvx_audio_info *ai, uint8_t *out,
                        size_t out_cap);
size_t zvx_audio_encode_ex(const uint8_t *pcm, size_t pcm_len,
                           const zvx_audio_info *ai, uint8_t *out,
                           size_t out_cap, int allow_v2);

/* PCM length a coded payload expands to, or 0 when the
 * payload header is invalid. */
size_t zvx_audio_decoded_size(const uint8_t *data, size_t len,
                              const zvx_audio_info *ai);

/* Decode a coded payload into interleaved PCM (pcm_cap must
 * be zvx_audio_decoded_size). Returns 0 on success, -1 on
 * corrupt input. */
int zvx_audio_decode(const uint8_t *data, size_t len,
                     const zvx_audio_info *ai, uint8_t *pcm,
                     size_t pcm_cap);

#endif /* ZVX_AUDIO_H */
