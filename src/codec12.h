/* codec12.h - v12 frame codec (ZVX v0.19): the v11 frame
 * codec (frame-pooled rANS frequency tables, per-frame
 * 60/234-context scheme choice, per-tile choice among four
 * reversible colour transforms) with the tile entropy stream
 * changed to interleaved 4-state rANS for decode ILP. Symbol
 * stream, contexts, tables, pooling, transform gate and mode
 * decision are unchanged from v11; only the rANS stream
 * layout inside a coded tile differs.
 *
 * Container v12 frame payload (all integers little-endian):
 *
 *   u32 width, u32 height, u8 flags
 *     flags bit 0: predicted frame (mode/MV section follows)
 *     flags bit 1: context scheme (0 = 60 contexts as in v10,
 *                  1 = 234 contexts, see below)
 *     flags bits 2..7: reserved, must be zero
 *   [mode/MV section, predicted frames only: identical to
 *    v9/v10 -- mode bits for every 16x16 block, MV-same bits
 *    for the inter blocks, then zigzag-uvarint MV differences
 *    from the median predictor for inter blocks whose MV
 *    differs]
 *   u8 transform mask: bit d (d = 0..3) is set iff the pooled
 *     frequency tables for transform d follow; bits 4..7 must
 *     be zero. A transform with no coded tile in the frame
 *     (absent, or every such tile stored raw) has no tables.
 *   For each set mask bit d, in increasing d: the pooled
 *     frequency tables of transform d -- one table per context
 *     (60 or 234 by the scheme flag), in context order. Each
 *     table is a uvarint entry count followed by that many
 *     Exp-Golomb (gap, freq - 1) pairs in symbol order, byte
 *     aligned at the end of the table (the v7 table coding).
 *     The alphabet is 511 symbols for transform 0 (RGB) and
 *     1021 for transforms 1..3. A count of 0 is an empty
 *     context; otherwise the frequencies sum to exactly 4096.
 *   Tiles in raster order over the 512x512 tile grid, each as
 *   u32 tile_len followed by tile_len bytes:
 *     u32 tile_width, u32 tile_height, u8 tile_flags
 *       tile_flags bit 0: raw tile (tile_width*tile_height*3
 *         packed RGB bytes follow; bits 1..2 must be zero)
 *       tile_flags bits 1..2: transform of a coded tile
 *         (0 RGB, 1 YCoCg-R, 2 Gdiff, 3 Rdiff); the mask bit
 *         for it must be set
 *       tile_flags bits 3..7: reserved, must be zero
 *     coded tile body: one interleaved 4-state
 *       context-adaptive rANS stream coding the tile's
 *       tw*th*3 zigzag residual symbols in raster order,
 *       channels interleaved, against the pooled tables of
 *       the tile's transform. Symbol i (0-based in tile
 *       raster order) uses lane i & 3; each lane is an
 *       independent rANS state starting at 2^23. The stream
 *       is a 16-byte header (the four final lane states,
 *       4-byte LE each, lane 0..3) followed by the shared
 *       renorm byte stream: the encoder processes symbols
 *       in reverse global order into one backward buffer,
 *       so reading forward, each symbol's renorm bytes
 *       follow that symbol's decode step, exactly as in
 *       the single-state v11 stream. Tiles carry no tables
 *       of their own.
 *
 * Transforms (per pixel, reversible; channel ranges in
 * parentheses -- the residual alphabet follows from them:
 * channel 0 residuals span -255..255, channels 1..2 of the
 * non-RGB transforms span -510..510):
 *   0 RGB:    (R, G, B)          each 0..255
 *   1 YCoCg-R:(Y, Co, Cg)        Y 0..255, Co/Cg -255..255
 *   2 Gdiff:  (G, R-G, B-G)      G 0..255, diffs -255..255
 *   3 Rdiff:  (R, G-R, B-R)      R 0..255, diffs -255..255
 * Intra prediction is MED per channel on the transformed
 * neighbours (missing neighbours at tile edges are the
 * transform of (0,0,0), i.e. (0,0,0) for every transform),
 * with the v10 mode-shift bias. Inter prediction is motion
 * compensation in RGB (half-pel averaging in RGB) followed
 * by the tile's transform, exactly as v10 defined it for
 * YCoCg-R.
 *
 * Contexts. prev is whether the previous coded symbol in
 * tile raster order was nonzero (0 at the tile start); band
 * is the activity band of the seven neighbours
 * (gap_ctx: act > 8/32/128), branch is which MED branch
 * fired. The 60-context scheme is the v10 model unchanged:
 *   intra band < 2:  ((band*3 + ch)*2 + prev)*3 + branch
 *   intra band >= 2: 36 + ((band-2)*3 + ch)*2 + prev
 *   inter:           48 + ((act > 32)*3 + ch)*2 + prev
 * The 234-context scheme splits every intra band < 3 context
 * additionally by sign(N - NW) (the neighbour triple W, N,
 * NW, NE in the transformed domain) and by whether
 * max(|NE-N|, |N-NW|, |NW-W|) > 7:
 *   intra band < 3:
 *     ((((band*3 + ch)*2 + prev)*3 + branch)*2 + (N < NW))*2
 *       + (max gradient > 7)                    (0..215)
 *   intra band 3: 216 + ch*2 + prev             (216..221)
 *   inter:        222 + ((act > 32)*3 + ch)*2 + prev
 *                                               (222..233)
 * Every 234 context maps to exactly one 60 context (drop the
 * sign/gradient split; band 2 also drops the branch), so the
 * encoder histograms 234 contexts once and derives the 60
 * counts by summation.
 *
 * Encoder decisions (not part of the format, recorded so the
 * measured gains are reproducible): the mode/MV decision is
 * the v10 entropy decision. Each tile's transform is chosen
 * by a sampled gate: residuals on a staggered stride-5 grid
 * (1/5 of pixels, every row, odd rows offset by one column
 * so column parity mixes; mode-shift ignored) are
 * histogrammed per transform, split by channel and
 * intra/inter -- the split matters, a single pooled
 * histogram cannot see that the context coder codes each
 * channel separately and mispicks on channel-correlated
 * content. Small tiles (<= 8192 pixels) are costed exactly
 * instead. Frequency tables are pooled per transform
 * over the whole frame. The context scheme is chosen per
 * frame by exact pooled costing (quantized cross-entropy
 * plus exact table bytes, summed over the transforms
 * present; ties go to 60). A tile is stored raw when its
 * quantized cross-entropy under the pooled frequencies,
 * plus the 16-byte rANS state header, reaches the raw
 * byte count.
 *
 * The 4-state stream costs 12 extra header bytes per coded
 * tile over v11 (renorm byte count shifts by at most a few
 * bytes the other way: four final states carry more bits
 * than one); in exchange the decoder's four rANS chains are
 * independent, so the CPU can overlap them instead of
 * serializing on one state dependency chain.
 *
 * The v11 measurements this builds on (hidden_files/
 * proto-v018, exact costing on the
 * real encoder's residuals): frame pooling alone is -0.58%
 * on the bench footage and -30% of pan tile payload (tables
 * were 67% of it); pooling plus the 234-context scheme is
 * -2.64% footage; the four-transform gate brings the
 * package to -3.68% on the bench footage file (34.24% ->
 * 32.98% of raw), with pan/ball protected by the per-frame
 * scheme choice (60 contexts win there) and noise unchanged
 * (raw fallback).
 */
#ifndef ZVX_CODEC12_H
#define ZVX_CODEC12_H

#include <stddef.h>
#include <stdint.h>

/* Encode one frame (v12 payload). rgb is packed RGB24 (w*h*3). ref is the previous
 * packed frame, or NULL for a keyframe (keyframe = 1 forces intra).
 * out must hold zvx_codec12_max_size(w, h) bytes. Returns the coded
 * length, or 0 on bad parameters. Output is deterministic for any
 * thread count (ZVX_THREADS caps the threads, as in codec10). */
size_t zvx_codec12_encode_frame(const uint8_t *rgb, const uint8_t *ref,
                               int keyframe, uint32_t w, uint32_t h,
                               uint8_t *out, size_t out_cap);

/* Worst-case coded size of one v12 frame: frame header + mask,
 * the mode/MV allowance, the pooled-table bound (four transforms
 * x 234 contexts of Exp-Golomb tables), and every tile capped by
 * its raw fallback at 9 + tw*th*3 bytes plus its length prefix
 * (plus a conservative 12 bytes per tile for the larger rANS
 * state header). */
size_t zvx_codec12_max_size(uint32_t w, uint32_t h);

/* Decode one v12 frame payload into rgb (packed, w*h*3, caller
 * allocated). ref is the previous decoded frame, or NULL for a
 * keyframe. Returns 0 on success, -1 on corrupt input. The pooled
 * tables are parsed once and shared read-only; tiles decode in
 * parallel when the frame has more than one. */
int zvx_codec12_decode_frame(const uint8_t *data, size_t len,
                            const uint8_t *ref, uint8_t *rgb,
                            uint32_t w, uint32_t h);

#endif /* ZVX_CODEC12_H */
