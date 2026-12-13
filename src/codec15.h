/* codec15.h - v15 frame codec (ZVX v0.29): the v14 frame
 * codec (frame-pooled rANS frequency tables, per-tile
 * choice among reversible colour transforms, interleaved
 * 4-state rANS tile streams, per-frame entropy-mode
 * choice, order-2 Exp-Golomb frequency-table coding with
 * freq-opt allocation, AVG(W, N) intra predictor in the
 * MED gradient branch, previous-frame entropy-mode hint,
 * Ylift transform with per-frame policy)
 * with a fifth colour transform, Ylift, chosen by a
 * per-frame transform policy decision (encoder decision,
 * not format: the container still records each tile's
 * transform, and a frame may in principle mix them).
 * Per frame the encoder either keeps the v13 per-tile
 * gate among the original four transforms or forces Ylift
 * on every coded tile, decided from the aggregated
 * sampled gate estimates with a bias-corrected margin
 * (see TPOLICY_MARGIN in codec15.c; a per-tile
 * five-candidate gate measured +0.499% on bench footage
 * because picks split across pooled table sets, forced
 * Ylift -0.557%).
 *
 * v15 changes vs v14 (v029-size exact costing on the real
 * encoder's residuals; footage -1.87%, pan/ball/demo/noise
 * unchanged): the new entropy mode's contexts are
 * reallocated to decoder-known neighbour features --
 * flag 402 contexts ((channel, prev-nonzero) base split
 * by the W/N/NN/NE/WW/NW residual-zero pattern on
 * band < 3 intra, unsplit band 3 / inter), magnitude 252
 * ((band/channel/branch/grad base) x previous-magnitude
 * class 0 / 1-2 / 3-5 / >=6), sign 270
 * ((band/channel/branch base) x previous-symbol sign
 * class zero/pos/neg), tail 12 unchanged -- and the
 * gradient-branch intra predictor is
 * (3*AVG(W, N) + (W + N - NW)) / 4 (C truncating
 * division) instead of plain AVG, in both entropy modes.
 * Old mode, transforms, Ylift policy, mode decision and
 * table coding are unchanged. codec14.c is untouched and
 * kept for decoding v14 files.
 *
 * Container v15 frame payload (all integers little-endian):
 *
 *   u32 width, u32 height, u8 flags
 *     flags bit 0: predicted frame (mode/MV section follows)
 *     flags bit 1: old-mode context scheme (0 = 60 contexts,
 *                  1 = 234 contexts; must be 0 in new mode)
 *     flags bit 2: entropy mode (0 = old, 1 = new)
 *     flags bits 3..7: reserved, must be zero
 *   [mode/MV section, predicted frames only: identical to
 *    v9-v13]
 *   u8 transform mask: bit d (d = 0..4) is set iff the pooled
 *     frequency tables for transform d follow; bits 5..7 must
 *     be zero. A transform with no coded tile in the frame
 *     has no tables.
 *   For each set mask bit d, in increasing d: the pooled
 *     frequency tables of transform d, coded as in v13
 *     (old mode: one table per context, alphabet 511 symbols
 *     for transform 0 (RGB) and 1021 for transforms 1..4;
 *     new mode: flag/magnitude/sign/tail table sets).
 *   Tiles in raster order over the 512x512 tile grid, each as
 *   u32 tile_len followed by tile_len bytes:
 *     u32 tile_width, u32 tile_height, u8 tile_flags
 *       tile_flags bit 0: raw tile (tile_width*tile_height*3
 *         packed RGB bytes follow; bits 1..3 must be zero)
 *       tile_flags bits 1..3: transform of a coded tile
 *         (0 RGB, 1 YCoCg-R, 2 Gdiff, 3 Rdiff, 4 Ylift;
 *         5..7 invalid); the mask bit for it must be set
 *       tile_flags bits 4..7: reserved, must be zero
 *     coded tile body: as in v14 (one interleaved 4-state
 *       rANS stream in old mode; flag/magnitude/sign/tail
 *       sub-streams in new mode).
 *
 * Transforms: RGB, YCoCg-R, Gdiff and Rdiff as in v11-v13,
 * plus Ylift (transform 4):
 *   forward:  Y = G + floor((R - G + B - G) / 4),
 *             u = R - G, v = B - G
 *   inverse:  G = Y - floor((u + v) / 4), R = G + u, B = G + v
 * floor is mathematical floor division (the numerator can
 * be negative). Channel 0 lands in 0..255 and channels
 * 1..2 in -255..255, like the other non-RGB transforms,
 * and the transform of (0,0,0) is (0,0,0) (verified over
 * all 16.7M RGB triples). Ylift channels 1..2 are exactly
 * Gdiff's, which the transform gate exploits: only its
 * channel 0 needs a sampled histogram of its own.
 *
 * Inter prediction, intra prediction (MED with the
 * gradient-branch blend above and the mode-shift bias;
 * Ylift clamps like the other non-RGB transforms:
 * channel 0 lo 0, channels 1..2 lo -255), contexts and
 * encoder decisions are as in v14, except the new-mode
 * contexts above and the transform choice: the sampled gate estimates all
 * five transforms per tile, the frame aggregates the
 * estimates into the gate4-vs-forced-Ylift policy
 * decision above, and only then are residuals generated
 * (small-tile exact top-2 costing applies under gate4
 * only). ZVX_TPOLICY=gate|ylift forces one policy for
 * measurement; the default (auto, also any other value)
 * is the aggregated-estimate decision. The choice does
 * not depend on the thread count. */
#ifndef ZVX_CODEC15_H
#define ZVX_CODEC15_H

#include <stddef.h>
#include <stdint.h>

/* Encode one frame (v15 payload). rgb is packed RGB24 (w*h*3). ref is the previous
 * packed frame, or NULL for a keyframe (keyframe = 1 forces intra).
 * out must hold zvx_codec15_max_size(w, h) bytes. Returns the coded
 * length, or 0 on bad parameters. Output is deterministic for any
 * thread count (ZVX_THREADS caps the threads, as in codec12). */
size_t zvx_codec15_encode_frame(const uint8_t *rgb, const uint8_t *ref,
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
 * the first frame always exact-cost. Output is a valid v15
 * frame either way and does not depend on the thread
 * count. */
typedef struct {
    int mode;
    int since_exact;
} zvx_codec15_ent_state;

size_t zvx_codec15_encode_frame_hint(const uint8_t *rgb,
                                     const uint8_t *ref,
                                     int keyframe, uint32_t w,
                                     uint32_t h, uint8_t *out,
                                     size_t out_cap,
                                     zvx_codec15_ent_state *state);

/* Worst-case coded size of one v15 frame: the v14 bound
 * with five pooled transform table sets instead of four
 * (frame header + mask, mode/MV allowance, pooled-table
 * bound, every tile capped by its raw fallback). */
size_t zvx_codec15_max_size(uint32_t w, uint32_t h);

/* Decode one v15 frame payload into rgb (packed, w*h*3, caller
 * allocated). ref is the previous decoded frame, or NULL for a
 * keyframe. Returns 0 on success, -1 on corrupt input. The pooled
 * tables are parsed once and shared read-only; tiles decode in
 * parallel when the frame has more than one. */
int zvx_codec15_decode_frame(const uint8_t *data, size_t len,
                            const uint8_t *ref, uint8_t *rgb,
                            uint32_t w, uint32_t h);

#endif /* ZVX_CODEC15_H */
