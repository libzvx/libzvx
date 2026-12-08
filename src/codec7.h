/* codec7.h - v7 frame codec: tiled frames, inter prediction,
 * MED intra prediction, 24-context rANS, per-tile reversible
 * YCoCg-R colour-transform selection, compressed frequency
 * tables.
 *
 * Container v7 frame payload: identical to v6 (same frame
 * header, motion data, tile grid, tile flags, raw fallback,
 * per-tile transform selection and 24-context model
 * ctx = band*6 + inter*3 + ch) except for how each tile stores
 * its 24 rANS frequency tables. v6 stored a u16 count plus
 * count x (u16 symbol, u16 freq) per context -- 4 bytes per
 * entry. v7 stores a uvarint count, then the entries bit-packed
 * MSB-first, byte-aligned per context: for each entry in
 * increasing symbol order, an Exp-Golomb code of the symbol gap
 * (sym - prev_sym - 1, prev starts at -1) and an Exp-Golomb
 * code of freq - 1. Exp-Golomb here is the order-0 code: value
 * v is written as floor(log2(v+1)) zero bits followed by v+1 in
 * binary. The final byte is zero-padded. Empty contexts are a
 * single zero count byte and no bitstream.
 *
 * Why: on the bench footage the v6 tables were 1.37 MB of the
 * 37.0 MB file (341,290 entries); 85% of gaps are 0 (consecutive
 * symbols) and a third of frequencies are 1, so the fixed
 * 4-byte entry was mostly zeros. Bit-packing the same tables
 * costs ~0.33 MB. Alternatives measured on the exact v6 tables:
 * delta+varint 0.71 MB, bitmap+varint freq 0.90 MB, run-length
 * + Exp-Golomb freq 0.31 MB on footage but worse than plain
 * Exp-Golomb on the demo clip, so plain Exp-Golomb gap+freq
 * was picked (simple, no trained tables, wins everywhere).
 */
#ifndef ZVX_CODEC7_H
#define ZVX_CODEC7_H

#include <stddef.h>
#include <stdint.h>

/* Encode one frame. rgb is packed RGB24 (w*h*3). ref is the previous
 * packed frame, or NULL for a keyframe (keyframe = 1 forces intra).
 * out must hold zvx_codec7_max_size(w, h) bytes. Returns the coded
 * length, or 0 on bad parameters. */
size_t zvx_codec7_encode_frame(const uint8_t *rgb, const uint8_t *ref,
                               int keyframe, uint32_t w, uint32_t h,
                               uint8_t *out, size_t out_cap);

/* Worst-case coded size of one v7 frame (same bound as v4-v6:
 * a tile is capped by the raw fallback at 9 + tw*th*3 bytes,
 * so the bound does not rely on table size at all). */
size_t zvx_codec7_max_size(uint32_t w, uint32_t h);

/* Decode one v7 frame payload into rgb (packed, w*h*3, caller
 * allocated). ref is the previous decoded frame, or NULL for a
 * keyframe. Returns 0 on success, -1 on corrupt input. Tiles are
 * decoded in parallel when the frame has more than one; the
 * ZVX_THREADS environment variable caps the thread count. */
int zvx_codec7_decode_frame(const uint8_t *data, size_t len,
                            const uint8_t *ref, uint8_t *rgb,
                            uint32_t w, uint32_t h);

#endif /* ZVX_CODEC7_H */
