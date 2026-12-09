/* codec10.h - v10 frame codec: tiled frames, inter prediction,
 * MED intra prediction, 60-context rANS, per-tile reversible
 * YCoCg-R colour-transform selection, compressed frequency
 * tables, entropy-based intra/inter mode decision, bit-packed
 * mode/MV section, mode-shift intra bias.
 *
 * Container v10 frame payload: identical to v9 (same frame
 * header, tile grid, tile flags, raw fallback, per-tile
 * transform selection, Exp-Golomb frequency-table coding and
 * bit-packed mode/MV section) except for the tile context
 * model and the intra predictor:
 *   - 60 rANS contexts instead of 48. Low-activity intra
 *     contexts (activity bands 0-1, act <= 32) split by which
 *     MED branch fired (0: NW >= max(W,N), pred = min(W,N);
 *     1: NW <= min(W,N), pred = max(W,N); 2: pred = W+N-NW);
 *     high-band intra keeps the v8/v9 band x channel x
 *     prev-symbol split; inter contexts shrink to
 *     (act > 32) x channel x prev-symbol. The exact index
 *     layout is in codec10.c (ctx_index).
 *   - Mode-shift bias, intra symbols only, state reset per
 *     tile: per (MED branch, sign(NE - N), channel) the
 *     encoder and decoder both count how often the original
 *     MED residual was -1, 0 or +1. When +1 is strictly more
 *     frequent than 0 (and at least as frequent as -1) the
 *     prediction shifts by +1; when -1 is strictly more
 *     frequent than both it shifts by -1; otherwise no shift.
 *     The shifted prediction is clamped to the channel range
 *     (0..255 RGB/Y, -255..255 Co/Cg) and the coded residual
 *     is value minus the shifted prediction. No side
 *     information: the decoder recomputes the counts from
 *     decoded values. prev-symbol contexts use the coded
 *     (shifted) symbol.
 *
 * Measured (hidden_files/proto-v016, modes/transform held at
 * the v0.15 decisions): bench footage -2.6% (level with FFV1
 * becomes ~0.97x FFV1), ball -44%, pan -68%; no clip
 * regresses. A JPEG-LS-style mean bias was measured and
 * rejected (+4.6% on footage: shifting by the mean destroys
 * P(residual = 0), which dominates the entropy on noisy
 * content); the mode-shift only fires where a systematic
 * +/-1 residual already beats exact prediction.
 */
#ifndef ZVX_CODEC10_H
#define ZVX_CODEC10_H

#include <stddef.h>
#include <stdint.h>

/* Encode one frame. rgb is packed RGB24 (w*h*3). ref is the previous
 * packed frame, or NULL for a keyframe (keyframe = 1 forces intra).
 * out must hold zvx_codec10_max_size(w, h) bytes. Returns the coded
 * length, or 0 on bad parameters. */
size_t zvx_codec10_encode_frame(const uint8_t *rgb, const uint8_t *ref,
                               int keyframe, uint32_t w, uint32_t h,
                               uint8_t *out, size_t out_cap);

/* Worst-case coded size of one v10 frame (same bound as v4-v9:
 * a tile is capped by the raw fallback at 9 + tw*th*3 bytes,
 * so the bound does not rely on table size at all; the mode/MV
 * section fits in the per-block allowance). */
size_t zvx_codec10_max_size(uint32_t w, uint32_t h);

/* Decode one v10 frame payload into rgb (packed, w*h*3, caller
 * allocated). ref is the previous decoded frame, or NULL for a
 * keyframe. Returns 0 on success, -1 on corrupt input. Tiles are
 * decoded in parallel when the frame has more than one; the
 * ZVX_THREADS environment variable caps the thread count. */
int zvx_codec10_decode_frame(const uint8_t *data, size_t len,
                            const uint8_t *ref, uint8_t *rgb,
                            uint32_t w, uint32_t h);

#endif /* ZVX_CODEC10_H */
