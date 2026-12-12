/* codec13.h - v13 frame codec (ZVX v0.26, speed recovery
 * in v0.27): the v12 frame codec (frame-pooled rANS
 * frequency tables, per-tile choice among four reversible
 * colour transforms, interleaved 4-state rANS tile
 * streams) with a per-frame entropy-mode choice, order-2
 * Exp-Golomb frequency-table coding with freq-opt
 * allocation, and an AVG(W, N) intra predictor in the MED
 * gradient branch. v0.27 keeps the bitstream and adds a
 * previous-frame mode hint in the encoder (exact costing
 * on keyframes/first frame, sampled check + 16-frame
 * backstop after) and compact magnitude/tail decode
 * tables. Measured in hidden_files/v026-size (exact
 * costing), v026-speed and v027-enc/v027-dec.
 *
 * Container v13 frame payload (all integers little-endian):
 *
 *   u32 width, u32 height, u8 flags
 *     flags bit 0: predicted frame (mode/MV section follows)
 *     flags bit 1: old-mode context scheme (0 = 60 contexts,
 *                  1 = 234 contexts; must be 0 in new mode)
 *     flags bit 2: entropy mode (0 = old, 1 = new)
 *     flags bits 3..7: reserved, must be zero
 *   [mode/MV section, predicted frames only: identical to
 *    v9-v12]
 *   u8 transform mask: bit d (d = 0..3) is set iff the pooled
 *     frequency tables for transform d follow; bits 4..7 must
 *     be zero. A transform with no coded tile in the frame
 *     has no tables.
 *   For each set mask bit d, in increasing d: the pooled
 *     frequency tables of transform d.
 *     Old mode: one table per context (60 or 234 by the
 *     scheme flag), alphabet 511 symbols for transform 0
 *     (RGB) and 1021 for transforms 1..3, as in v12.
 *     New mode: four table sets in order -- flag (1746
 *     contexts, alphabet 2), magnitude (234 contexts,
 *     alphabet 9), sign (336 contexts, alphabet 2), tail
 *     (12 contexts, alphabet 511).
 *     Each table is a uvarint entry count followed by that
 *     many Exp-Golomb (gap, freq - 1) pairs in symbol
 *     order, byte aligned at the end of the table: the gap
 *     is order-0 Exp-Golomb as in v7-v12, freq - 1 is
 *     order-2 (order-0 Exp-Golomb of (freq - 1) >> 2, then
 *     the low 2 bits). A count of 0 is an empty context;
 *     otherwise the frequencies sum to exactly 4096.
 *   Tiles in raster order over the 512x512 tile grid, each as
 *   u32 tile_len followed by tile_len bytes:
 *     u32 tile_width, u32 tile_height, u8 tile_flags
 *       tile_flags bit 0: raw tile (tile_width*tile_height*3
 *         packed RGB bytes follow; bits 1..2 must be zero)
 *       tile_flags bits 1..2: transform of a coded tile
 *         (0 RGB, 1 YCoCg-R, 2 Gdiff, 3 Rdiff); the mask bit
 *         for it must be set
 *       tile_flags bits 3..7: reserved, must be zero
 *     coded tile body, old mode: one interleaved 4-state
 *       rANS stream as in v12 (16-byte lane-state header +
 *       shared renorm bytes), coding the tile's tw*th*3
 *       zigzag residual symbols in raster order.
 *     coded tile body, new mode: four sub-streams in order
 *       flag, magnitude, sign, tail, each u32 length +
 *       interleaved 4-state rANS stream (16-byte header +
 *       renorm bytes; symbol i of a sub-stream uses lane
 *       i & 3). The flag stream carries one symbol per
 *       coded residual (1 iff the residual is nonzero);
 *       magnitude and sign carry one symbol per nonzero
 *       residual, in raster order; tail carries one per
 *       magnitude >= 8.
 *
 * Transforms and inter prediction are as in v12 (see
 * codec12.h). Intra prediction is MED per channel on the
 * transformed neighbours with the mode-shift bias, except
 * the MED gradient branch (NW strictly between W and N),
 * which predicts AVG(W, N) = (W + N + 1) / 2 (C truncating
 * division) in both entropy modes. Missing neighbours at
 * tile edges are the transform of (0,0,0).
 *
 * Contexts. prev is whether the previous coded symbol in
 * tile raster order was nonzero (0 at the tile start); band
 * is the activity band of the seven neighbours
 * (act > 8/32/128), branch is which MED branch fired
 * (0: NW >= max(W,N), 1: NW <= min(W,N), 2: gradient).
 * The old-mode 60/234 contexts are exactly v12's.
 * New mode, per coded residual r with neighbours W, N, NW,
 * NE in the transformed domain (for inter pixels the
 * motion-compensated neighbours):
 *   flag symbol: r != 0. Context: on band < 3 intra,
 *     ctx234 * 8 + (W residual == 0) * 4 +
 *     (N residual == 0) * 2 + (W == NW), where ctx234 is
 *     the 234-scheme context and the W/N residuals are the
 *     coded residuals of the same channel at the W/N
 *     positions (absent at tile edges counts as nonzero);
 *     on band 3 intra and inter, 1728 + (ctx234 - 216)
 *     (unsplit). 1746 contexts.
 *   magnitude symbol: |r| if |r| < 8, else escape 8.
 *     Context: ctx234. Alphabet 9 (symbol 0 unused).
 *   tail symbol: |r| - 8, coded only on escape.
 *     Context: band * 3 + channel. 12 contexts.
 *   sign symbol: 1 iff r < 0, coded only when r != 0.
 *     Context: band < 3 intra:
 *       ((band * 3 + ch) * 3 + branch) * 4 +
 *       (N < NW) * 2 + (NW < W);
 *     band 3 intra: 318 + ch * 2 + prev;
 *     inter: 324 + ((act > 32) * 3 + ch) * 2 + prev.
 *     336 contexts.
 *
 * Encoder decisions (not part of the format): mode/MV
 * decision and transform gate as in v12 (both cost with
 * MED residuals). Frequency allocation per context is
 * min(normalize, freq-opt): freq-opt hill-climbs unit
 * swaps from the normalized row on cross-entropy plus
 * table Exp-Golomb bits (exact candidate search for
 * binary contexts). The entropy mode is chosen per frame
 * by exact costing of both modes (table bytes of
 * transforms with a coded tile plus per-tile
 * min(raw, cross-entropy bytes + stream overhead), the
 * overhead being 16 bytes old mode and 80 new mode; ties
 * go to old). A tile is stored raw when its cross-entropy
 * plus overhead reaches the raw byte count, or when the
 * actual stream does.
 *
 * Measured (v026-size exact costing, then the official
 * bench): the new structure is -3.9% on the bench footage
 * with table coding, -4.2% with the AVG branch; pan/ball
 * keep the old mode and gain -2.5% / -8.2% from the table
 * coding alone. Decode of new-mode frames costs roughly
 * 2.1 rANS steps per symbol on footage (flag always,
 * magnitude+sign on nonzero, tail on escape) with
 * specialised binary steps.
 */
#ifndef ZVX_CODEC13_H
#define ZVX_CODEC13_H

#include <stddef.h>
#include <stdint.h>

/* Encode one frame (v13 payload). rgb is packed RGB24 (w*h*3). ref is the previous
 * packed frame, or NULL for a keyframe (keyframe = 1 forces intra).
 * out must hold zvx_codec13_max_size(w, h) bytes. Returns the coded
 * length, or 0 on bad parameters. Output is deterministic for any
 * thread count (ZVX_THREADS caps the threads, as in codec12). */
size_t zvx_codec13_encode_frame(const uint8_t *rgb, const uint8_t *ref,
                               int keyframe, uint32_t w, uint32_t h,
                               uint8_t *out, size_t out_cap);

/* Previous-frame entropy-mode hint state (v0.27). mode is
 * the entropy mode (0 old, 1 new) chosen by the last
 * exact-costed frame, or -1 when no exact frame has run yet;
 * since_exact counts frames since that exact frame. The
 * caller owns one state per encoder stream and
 * mode=-1-initialises it. With a state, non-keyframes may
 * skip histogramming and costing the non-hinted mode
 * (policy via ZVX_ENT_POLICY, default check16: hint +
 * 1/16-sampled other-mode check + exact backstop every 16
 * frames; exact restores v0.26 behaviour); keyframes and
 * the first frame always exact-cost. Output is a valid v13
 * frame either way and does not depend on the thread
 * count. */
typedef struct {
    int mode;
    int since_exact;
} zvx_codec13_ent_state;

size_t zvx_codec13_encode_frame_hint(const uint8_t *rgb,
                                     const uint8_t *ref,
                                     int keyframe, uint32_t w,
                                     uint32_t h, uint8_t *out,
                                     size_t out_cap,
                                     zvx_codec13_ent_state *state);

/* Worst-case coded size of one v13 frame: the v12 bound
 * (frame header + mask, mode/MV allowance, pooled-table
 * bound, every tile capped by its raw fallback) still
 * holds: order-2 freq fields are no longer than order-0
 * at the maximum frequency, and the new mode's table sets
 * are smaller than the old bound. */
size_t zvx_codec13_max_size(uint32_t w, uint32_t h);

/* Decode one v13 frame payload into rgb (packed, w*h*3, caller
 * allocated). ref is the previous decoded frame, or NULL for a
 * keyframe. Returns 0 on success, -1 on corrupt input. The pooled
 * tables are parsed once and shared read-only; tiles decode in
 * parallel when the frame has more than one. */
int zvx_codec13_decode_frame(const uint8_t *data, size_t len,
                            const uint8_t *ref, uint8_t *rgb,
                            uint32_t w, uint32_t h);

#endif /* ZVX_CODEC13_H */
