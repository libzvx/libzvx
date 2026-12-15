/* codec19.h - v19 frame codec (ZVX v0.36): the v18 frame
 * codec (frame-pooled packed-bitstream rANS frequency
 * tables, per-tile choice among five reversible colour
 * transforms with the per-frame Ylift policy, interleaved
 * 4-state rANS tile streams, per-frame entropy-mode choice
 * with previous-frame hint, neighbour-feature new-mode
 * contexts, gradient-branch predictor, per-stream new-mode
 * context schemes) with six format changes (1-3 measured by exact
 * costing on the real encoder's residuals in
 * hidden_files/v036-size-a, 4-6 in v036-size-b):
 *
 * 1. A fifth context scheme for the flag/sign/magnitude
 *    streams and a third tail scheme (below), exact-costed
 *    per frame like the existing schemes. Scheme 4 counts
 *    are histogrammed in their own NC_* arrays, as the
 *    v18 scheme-3 counts are.
 * 2. Per-frame frequency-table quantization for the flag,
 *    sign and magnitude streams, exact-costed jointly with
 *    the scheme choice: every coded frequency is a
 *    multiple of 2^quant_shift (flag shifts {0,2,3,4},
 *    sign {0,4}, magnitude {0,2,4,5}; tail and old mode
 *    unquantized), the table bitstream codes the divided
 *    frequencies with the Exp-Golomb order reduced by the
 *    shift (binary EG(9-shift), magnitude EG(8-shift)),
 *    and the rANS frequencies are the divided values
 *    scaled back to the 4096 budget. With hundreds of
 *    symbols per context the 12-bit probability precision
 *    costs more table bits than the quantization loses in
 *    cross-entropy, most of all on the flag stream.
 * 3. The v18 scheme byte becomes a 2-byte little-endian
 *    scheme/quant field (present iff frame flag bit 3 is
 *    set, new mode only; absent means all-base schemes
 *    and no quantization):
 *      bits 0..2 flag scheme, 3..5 sign scheme,
 *      6..8 magnitude scheme, 9..10 tail scheme,
 *      11..12 flag quant index, 13 sign quant index,
 *      14..15 magnitude quant index.
 *    Flag/magnitude schemes 5..7, sign schemes 5..7 and
 *    tail scheme 3 are reserved and rejected on decode.
 *
 * 4. Entropy-coded mode/MV section. The v18 section was
 *    raw bitmaps (1 bit/block mode, 1 bit/inter-block
 *    same-as-predictor, two uvarints per non-same block).
 *    In v19 the encoder may instead write the section as
 *    one adaptive binary arithmetic stream (mode/same/MV
 *    differences in raster order, left/top contexts,
 *    count-based probabilities with priors, no stored
 *    table), signalled by frame flag bit 4 plus a uvarint
 *    length prefix, immediately after the scheme/quant
 *    field when present. The coded form is written only
 *    when strictly smaller than the raw form, so no frame
 *    regresses; bit 4 without the predicted bit is
 *    rejected.
 * 5. Cross-channel coefficient: the Ylift-intra coded
 *    channel-2 residual is r2 - round(9*r1/16), or
 *    r2 - round(14*r1/16) when |r1| >= 16 (was
 *    r2 - round(2*r1/8) in v18). Rounding is
 *    (k*r1 + (r1>=0 ? 8 : -8)) / 16 truncating.
 * 6. Per-frame tile-edge neighbour rule, signalled in
 *    frame flag bits 5..6 (bit 7 stays reserved and is
 *    rejected): a missing neighbour (W/N/NW/NE/WW/NN/NNE
 *    at a tile edge) is 0 or replicates the nearest
 *    existing neighbour -- 0 = all zero (the v18 rule),
 *    1 = all replicate, 2 = far neighbours only
 *    (WW/NN/NE/NNE), 3 = all but NE/NNE. The encoder
 *    picks per frame by edge-residual smoothness with a
 *    simulated mode-shift cost guardrail (see edge_choose
 *    in codec19.c); interior pixels and the SIMD
 *    prediction cores are unaffected. ZVX_EDGE_FORCE=0..3
 *    forces a variant for measurement.
 *
 * Notation as in codec18.h, plus: phase = (x + y) & 1 of
 * the pixel (global frame coordinates; tiles are 512-wide
 * so tile-local parity is the same), nmag5 = magnitude
 * class (cuts 1/2/4/8) of the N coded residual (0 above
 * the tile), wsign3/nnsign3 as in codec18.h.
 *
 *   flag 0: base (402)
 *   flag 1: rich lo + band3/inter x wmag7 (2430)
 *   flag 2: base x wmag7 (2814)
 *   flag 3: rich lo + band3/inter x wmag3 x nmag3 (2466)
 *   flag 4: flag 3 split by checkerboard phase (4932):
 *           ctx = flag3ctx * 2 + phase. (The zero-residual
 *           rate alternates strongly with phase on
 *           4:2:0-sourced RGB, whose chroma is upsampled
 *           from a 2x2 grid.)
 *   sign 0: base (270)
 *   sign 1: base x echsign x curmag3 (2430)
 *   sign 2: base x wsign3 x (mag>=8) (1620)
 *   sign 3: base x echsign x nnsign3 (2430)
 *   sign 4: base x nnsign3 x wsign3 (2430):
 *           ctx = base*9 + nnsign3*3 + wsign3
 *   mag 0: base (252)
 *   mag 1: magbase x prevmag6 (378)
 *   mag 2: base x wmag7 (1764)
 *   mag 3: base x wmag5 x nmag3 (3780)
 *   mag 4: base x wmag7 x nmag3 (5292):
 *           ctx = base*21 + wmag7*3 + nmag3
 *   tail 0: base (12)
 *   tail 1: base x grad x wmag5 (120)
 *   tail 2: base x grad x nmag5 (120):
 *           ctx = base*10 + grad*5 + nmag5
 *   tail 3: reserved, rejected
 *
 * (Exact context index formulas are in codec19.c; the
 * counts above are the table row counts.)
 *
 * Container v19 frame payload: as v18 (see codec18.h)
 * except the scheme/quant field, the scheme sets, the
 * table quantization, the mode/MV section, the
 * cross-channel coefficient and the tile-edge neighbours
 * above. Frame flag bits: 0 predicted, 1 old-mode scheme,
 * 2 new entropy mode, 3 scheme/quant field present,
 * 4 entropy-coded mode/MV section, 5..6 tile-edge
 * variant, 7 reserved (rejected).
 * ZVX_TPOLICY=gate|ylift forces one transform policy for
 * measurement; ZVX_SCHEME=f,s,m,t forces new-mode schemes
 * (flag,sign,mag,tail) for measurement (quantization is
 * still exact-costed); ZVX_EDGE_FORCE=0..3 forces the
 * tile-edge variant. Defaults are the exact-costed /
 * heuristic decisions; no choice depends on the thread
 * count. codec18.c is untouched and kept for decoding
 * v18 files.
 */
#ifndef ZVX_CODEC19_H
#define ZVX_CODEC19_H

#include <stddef.h>
#include <stdint.h>

/* Encode one frame (v19 payload). rgb is packed RGB24 (w*h*3). ref is the previous
 * packed frame, or NULL for a keyframe (keyframe = 1 forces intra).
 * out must hold zvx_codec19_max_size(w, h) bytes. Returns the coded
 * length, or 0 on bad parameters. Output is deterministic for any
 * thread count (ZVX_THREADS caps the threads, as in codec12). */
size_t zvx_codec19_encode_frame(const uint8_t *rgb, const uint8_t *ref,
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
 * the first frame always exact-cost. Output is a valid v19
 * frame either way and does not depend on the thread
 * count. */
typedef struct {
    int mode;
    int since_exact;
} zvx_codec19_ent_state;

size_t zvx_codec19_encode_frame_hint(const uint8_t *rgb,
                                     const uint8_t *ref,
                                     int keyframe, uint32_t w,
                                     uint32_t h, uint8_t *out,
                                     size_t out_cap,
                                     zvx_codec19_ent_state *state);

/* Worst-case coded size of one v19 frame: the v15 bound
 * (conservative for the smaller packed tables), five
 * pooled transform table sets
 * (frame header + mask, mode/MV allowance, pooled-table
 * bound, every tile capped by its raw fallback). */
size_t zvx_codec19_max_size(uint32_t w, uint32_t h);

/* Decode one v19 frame payload into rgb (packed, w*h*3, caller
 * allocated). ref is the previous decoded frame, or NULL for a
 * keyframe. Returns 0 on success, -1 on corrupt input. The pooled
 * tables are parsed once and shared read-only; tiles decode in
 * parallel when the frame has more than one. */
int zvx_codec19_decode_frame(const uint8_t *data, size_t len,
                            const uint8_t *ref, uint8_t *rgb,
                            uint32_t w, uint32_t h);

#endif /* ZVX_CODEC19_H */
