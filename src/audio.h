/* audio.h - lossless coded audio payload (container
 * v25 payload v1, v26 payload v2, v27 payload v3,
 * v28 payload v4, v29 payload v5, v31 payload v6,
 * v33 payload v7, v34 payload v8, v35 payload v9,
 * v36 payload v10 at encode level 9, v37 payload v11
 * (segmented-adaptive) at encode level 10, v38 payload
 * v12 (pitch-adaptive) at encode level 11, v39 payload
 * v13 (3-tap pitch-adaptive) at encode level 12, v40
 * payload v14 (segmented pitch-adaptive and weighted
 * coupling) at encode level 13, v41 payload v15
 * (pitch segment/lag variants) at encode level 14, v42
 * payload v16 (fine-gain weighted coupling) at encode
 * level 15, v43 payload v17 (FIR weighted coupling) at
 * encode level 16, v44 payload v18 (segmented FIR
 * weighted coupling) at encode level 17, v45 payload
 * v19 (entropy mode 20, pc-to-11 contexts, below) at
 * encode level 18; encode levels 19, 20 and 21 are
 * encoder-only (same payload v19: level 19 trials
 * FIR weighted-coupling forms from a lower proxy
 * gate, level 20 trials a fourth extra LPC
 * predictor candidate, level 21 selects the extra
 * candidates from a widened analysis pool (more
 * LPC orders, shifts and windows; still four
 * trialled), each exact-chosen against the
 * previous level (levels 20/21 no-regress is
 * empirical -- verified on the suite and
 * differentials, not proven by construction);
 * earlier decoders read level-19/20/21 payloads
 * unchanged).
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
 *   u8 header, payload v3 (container v27; bit 7 and bit 6
 *     set; a v2
 *     decoder rejects bit 6 as reserved): bits 0..1
 *     coupling mode as v2, bits 2..3 partition order
 *     (must be 0), bits 4..5 entropy mode (must be 2 =
 *     adaptive arithmetic, below). Payload v4 (container
 *     v28) is identical except entropy mode 3 (refined
 *     adaptive contexts, below), which a v3 decoder
 *     rejects because it requires mode 2 when bit 6 is
 *     set. Payload v5 (container v29) is bits 7+6 set,
 *     partition-order field 1, entropy field 3 (entropy
 *     mode 4, below); a v4 decoder rejects it because it
 *     requires partition order 0 when bit 6 is set.
 *     Payload v6 is bits 7+6 set, partition-order field 2,
 *     entropy field 3 (entropy mode 5, below); a v5 decoder
 *     rejects it because it requires partition-order field
 *     0 or 1 when bit 6 is set. Payload v7 (container v33)
 *     is bits 7+6 set, partition-order field 3, entropy
 *     field 3 (entropy mode 6 segmented Rice, below); a v6
 *     decoder rejects it because it requires partition-
 *     order field 0, 1 or 2 when bit 6 is set. Payload
 *     v8 (container v34) is bits 7+6 set, partition-order
 *     field 0, entropy field 1 (entropy mode 7,
 *     wasted-bits adaptive, below); a v7 decoder rejects
 *     it because with bit 6 set at partition-order field
 *     0 it requires entropy field 2 or 3. Payload v9
 *     (container v35) is bits 7+6 set, partition-order
 *     field 0, entropy field 0 (entropy mode 8,
 *     wasted-bits adaptive with mode 4 contexts, below);
 *     a v8 decoder rejects it because with bit 6 set at
 *     partition-order field 0 it requires entropy field
 *     1, 2 or 3. Payload v10 is bits 7+6 set,
 *     partition-order field 1, entropy field 1 (entropy
 *     mode 9, wasted-bits adaptive with mode 5 contexts
 *     and shifted-stream standard candidates, below) or
 *     entropy field 0 (entropy mode 10, the same with
 *     mode 4 contexts); a v9 decoder rejects each because
 *     at partition-order field 1 it requires entropy
 *     field 3. Payload v11 is bits 7+6 set,
 *     partition-order field 2, entropy field 2 (entropy
 *     mode 11, segmented-adaptive, below); a v10 decoder
 *     rejects it because at partition-order field 2 it
 *     requires entropy field 3. Payload v12 is bits 7+6
 *     set, partition-order field 3, entropy field 2
 *     (entropy mode 12, pitch-adaptive, below); a v11
 *     decoder rejects it because at partition-order
 *     field 3 it requires entropy field 3. Payload v13
 *     is bits 7+6 set, partition-order field 3, entropy
 *     field 1 (entropy mode 13, 3-tap pitch-adaptive,
 *     below); a v12 decoder rejects it because at
 *     partition-order field 3 it requires entropy field
 *     2 or 3. Payload
 *     v14 (container v40) is bits 7+6 set, partition-order
 *     field 2, entropy field 0 (entropy mode 14, segmented
 *     pitch-adaptive, below) or entropy field 1 (entropy
 *     mode 15, weighted coupling, below; coupling bits
 *     must be 0, 2 channels); a v13 decoder rejects each
 *     because at partition-order field 2 it requires
 *     entropy field 2 or 3. Payload v15 (container v41)
 *     is bits 7+6 set, partition-order field 3, entropy
 *     field 0 (entropy mode 16, pitch variants, below);
 *     a v14 decoder rejects it because at
 *     partition-order field 3 it requires entropy field
 *     1, 2 or 3. Payload v16 (container v42) is bits
 *     7+6 set, partition-order field 1, entropy field 2
 *     (entropy mode 17, fine-gain weighted coupling,
 *     below); a v15 decoder rejects it because at
 *     partition-order field 1 it requires entropy field
 *     0, 1 or 3. This was the last free (partition-order,
 *     entropy) field combination. Payload v17 (container
 *     v43) therefore reuses the payload v14 mode 15
 *     combination (partition-order field 2, entropy field
 *     1) with nonzero coupling bits: coupling bits 1/2
 *     select entropy mode 18 (FIR weighted coupling,
 *     below) form 0/1, coupling bits 3 are reserved, and
 *     coupling bits 0 remain mode 15; a v16 decoder
 *     rejects mode 15 with nonzero coupling bits, so the
 *     escape is unambiguous. Payload v18 (container
 *     v44) likewise reuses the payload v16 mode 17
 *     combination (partition-order field 1, entropy
 *     field 2) with nonzero coupling bits: coupling
 *     bits 1/2 select entropy mode 19 (segmented FIR
 *     weighted coupling, below) form 0/1, coupling
 *     bits 3 are reserved, and coupling bits 0 remain
 *     mode 17; a v17 decoder rejects mode 17 with
 *     nonzero coupling bits, so the escape is
 *     unambiguous. This was the last reserved escape
 *     of this kind: both weighted-coupling combinations
 *     now use nonzero coupling bits for their FIR
 *     extensions. Payload v19 (container v45) therefore
 *     uses an extended header: byte 0 is 0x40 | coupling
 *     (bit 7 clear, bit 6 set, bits 2..5 reserved zero),
 *     byte 1 is the entropy mode (20), byte 2 is a
 *     sub-mode (below), then the uvarint nsamples and
 *     the sub-mode's gains/inner byte/substreams exactly
 *     as in the sub-mode's own payload. Every earlier
 *     decoder rejects byte 0 (bit 7 clear with reserved
 *     bits 3..6 set), so the escape is unambiguous.
 *     Payloads v3/v4/v5/v6/v7/v8/v9/v10/v11/v12/v13/v14/v15/v16/v17/v18/v19 must only be written
 *     into a container version that postdates them; the
 *     caller gates them via the encode level.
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
 *       2^shift), except in entropy modes 4/5 where it is
 *       round-to-nearest, floor((sum + 2^(shift-1)) /
 *       2^shift)), 5 = constant (every sample equals the
 *       first; no k nibbles in any mode), 6 = long LPC
 *       (entropy modes 4/5 only; next bytes are order-1,
 *       order 1..64, and shift 8..15, then order int16 LE
 *       coefficients; prediction as type 4 in modes 4/5)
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
 *     Entropy modes 2 and 3 replace the k nibbles and Rice
 *       bitstream with: uvarint arithmetic-stream length,
 *       the warmup samples bit-packed as above and
 *       zero-padded to a byte boundary (type 5: the single
 *       sample, length 0), then a binary arithmetic stream
 *       (Witten-Neal-Cleary, 12-bit adaptive probabilities,
 *       no transmitted tables) coding each residual as
 *       zero flag / sign / magnitude class (unary
 *       bitlen(|r|)-1) / magnitude lower bits, every binary
 *       symbol contexted on the previous residual's
 *       magnitude class min(bitlen(prev_zz), 7) plus
 *       symbol-specific features (previous zero/sign,
 *       class position, lower-bit distance from the MSB
 *       and the bit above); mode 3 refines the contexts
 *       with the recent residual history (below). The k
 *       field of the type byte
 *       is zero in this mode. Exact coder (normative):
 *       32-bit low/high, split = low + ((range *
 *       (4096 - p1)) >> 12), bit 0 takes [low, split),
 *       bit 1 [split, high]; p1 is a 12-bit adaptive
 *       probability per context, updated after each bit
 *       by p += (4096-p)>>rate (bit 1) or p -= p>>rate
 *       (bit 0), clamped to [16, 4080]; initial p1 = 2048
 *       except magnitude-class contexts, which start at
 *       1536/1024/768/512 by class position 0/1/2/>=3.
 *       Mode 2 rate is fixed at 5. Contexts (pc =
 *       min(bitlen(prev_zz), 7)): zero flag pc*2 +
 *       (prev_r == 0); sign 16 + pc*3 + (prev_r < 0 ? 0 :
 *       prev_r == 0 ? 1 : 2), bit = (r > 0); magnitude
 *       class 64 + pc*12 + min(position, 11), unary ones
 *       then a zero; lower bits 160 + (pc*7 +
 *       min(distance from the MSB, 6))*2 + bit above.
 *       Mode 3 (784 contexts): zero flag pc*16 + the
 *       zero/nonzero pattern of the previous four
 *       residuals as bits 8/4/2/1 (newest first); sign
 *       128 + ((pc*3 + s(prev)) * 3 + s(prev2)) * 3 +
 *       s(prev3), where s() is the sign class 0 negative,
 *       1 zero, 2 positive; magnitude class 352 + pc*12 +
 *       min(position, 11); lower bits 448 + ((pc*7 +
 *       min(distance, 6))*2 + bit above)*3 + min(bit
 *       position, 2). Residuals before the first are zero.
 *       Mode 3 rate depends on how many symbols the
 *       context has coded: shift 1, 2, 3, 4, 5 for counts
 *       0, 1-2, 3-6, 7-14, 15-62, then 6 (count capped
 *       at 255). Mode 4 (1122 contexts) keeps the mode 3
 *       layout with pc = min(bitlen(|prev_r|), 7) and
 *       lower bits 448 + ((pc*7 + min(distance, 6))*2 +
 *       bit above)*5 + min(bit position, 4) ([448, 1008)),
 *       and mixes each context probability with a coarser
 *       parent context in [1008, 1122) (flag: pc; sign:
 *       pc and prev sign class; class: position; lower:
 *       distance, bit above and position class):
 *       p_used = (4*p_ctx + p_parent) / 5 (integer
 *       division). Mode 4 rate by count: shift 1, 2, 3,
 *       4, 5 for counts 0, 1-2, 3-8, 9-24, 25-94, then 6,
 *       with lower-bit contexts one shift slower; the
 *       context update has a minimum step of 1 (p +=
 *       ((4096-p)>>rate)+1 or p -= (p>>rate)+1, same
 *       clamps); parent probabilities adapt with the same
 *       schedule but no lower offset and no minimum step.
 *       Mode 4 flag contexts start at p1 = 3000, 2200,
 *       1400, 900, 600, 450, 350, 300 by pc 0..7; parent
 *       class contexts start like class contexts; all
 *       other initial probabilities as above. Mode 5
 *       (1650 contexts) keeps mode 4's decomposition,
 *       pc, rate schedule, minimum step and rounded LPC,
 *       and refines the contexts with pc2 = pc of the
 *       residual before the previous one (0 initially):
 *       flag (pc*16 + zero pattern)*2 + (pc2 >= 3)
 *       [0, 256); sign 256 + ((pc*3 + s(prev))*3 +
 *       s(prev2))*3 + s(prev3))*2 + (pc2 >= 2) [256, 688);
 *       class 688 + (pc*12 + min(position, 11))*3 + trend
 *       [688, 976), trend = 2/1/0 for pc2 >/= /< pc;
 *       lower 976 + pc*70 + (min(distance, 6)*2 + bit
 *       above)*5 + min(bit position, 4) [976, 1536);
 *       parent bank [1536, 1650) as mode 4 (flag: pc;
 *       sign: pc and prev sign class; class: position;
 *       lower: distance, bit above, position class),
 *       mixed count-dependently: p_used = (k*p_ctx +
 *       p_parent)/(k+1), k = 2/4/12 for context counts
 *       <4 / <16 / otherwise. Initial probabilities as
 *       mode 4 (flag by pc, class and parent class by
 *       position, else 2048).
 *       Renormalisation and
 *       flush are the standard WNC E1/E2/E3 rules with
 *       pending-bit counting; the stream is zero-padded
 *       to a byte. Decoders accept trailing slack in
 *       the stated stream length (malleability only:
 *       the decoded samples are unaffected).
 * Coupling: mid/side mid = floor((L+R)/2), side = L-R;
 * left/side (L, R-L); right/side (R, L-R).
 * Entropy mode 6 (payload v7) is segmented Rice: the
 * channel substream is a u8 with predictor-type field 7
 * and a segment-size code in bits 3..7 (segment length
 * 1024 << code samples, code 0..5; code 6 is the
 * wasted-bits form -- a second u8, waste-1 in bits 0..4
 * and the segment-size code in bits 5..7, segments coding
 * x >> waste at depth - waste), one predictor header
 * per segment (u8 predictor type 0..4 or 6 -- type 5
 * constant is not used in segments -- with the Rice
 * partition order p in bits 3..4 and bits 5..7 zero,
 * the LPC header as above for types 4/6, then the Rice
 * parameter byte at p = 0 or the partition k nibbles),
 * then one continuous MSB-first bitstream: the warmup
 * samples (the first segment's predictor order, raw
 * two's-complement bits at the channel depth, side
 * channel depth+1), then each segment's Rice-coded
 * zigzag residuals (unary quotient, then k remainder
 * bits; partition boundaries split the segment's
 * residual count as in payload v1), zero-padded to a
 * byte boundary. Prediction history runs across segment
 * boundaries; only the first segment has warmup. The
 * encoder trials 4096- and 8192-sample segments (doubled
 * while a frame would exceed 64 segments), each also on
 * wasted-bits-shifted samples when the channel has
 * waste >= 1, with each
 * segment's predictor and Rice parameters chosen by the
 * exact Rice costing of that segment, exact-chosen per
 * channel substream against the other modes.
 *
 * Entropy mode 7 (payload v8) is wasted-bits adaptive:
 * each channel substream is a u8 waste (0 <= waste <
 * depth; the encoder caps it at depth - 2) followed by a
 * mode 5 adaptive substream coding x >> waste at depth -
 * waste (waste 0 is a plain mode 5 substream). The
 * encoder trials it at encode level 7 only when some
 * channel of the coupling has waste >= 1, reusing the
 * mode 5 candidate pool from the unshifted costing
 * (LPC coefficients are scale-invariant; costing or
 * generating candidates on the shifted stream was
 * measured and rejected at shifted depth 16 -- no size
 * gain, more CPU; at shifted depth <= 8 the shifted
 * standard candidates do win, see modes 9/10),
 * exact-chosen per frame against the
 * level 6 result, so a level-7 frame never regresses
 * against level 6. This is the adaptive counterpart of
 * mode 6's wasted-bits form: on upconverted material
 * (e.g. 16-bit audio in a 24-bit container) the adaptive
 * coder otherwise pays for the zero low bits it cannot
 * model, while segmented Rice cannot match the adaptive
 * coder's context modelling once they are shifted out.
 * Entropy mode 8 (payload v9) is the same waste byte
 * followed by a mode 4 adaptive substream instead: on
 * shifted material the mode 5 context refinement (pc2
 * splits) dilutes its counts and the coarser mode 4
 * contexts code smaller. The encoder trials it at
 * encode level 8 after mode 7, same waste gate and
 * candidate pool, exact-chosen per frame against the
 * level 7 result, so a level-8 frame never regresses
 * against level 7.
 * Entropy modes 9 and 10 (payload v10) are the mode 7
 * and mode 8 substreams with one encoder-side change:
 * for a channel whose shifted depth (depth - waste) is
 * at most 8, the two standard predictor candidates are
 * the best context-Rice and best partitioned-Rice
 * predictors costed on the shifted stream x >> waste
 * instead of the unshifted stream (the extra candidates
 * stay the unshifted ones; other channels keep the
 * unshifted pool). At shifted depth <= 8 the unshifted
 * Rice costing ranks predictors badly -- measured
 * -6..-7% on 8-in-16-bit material from the shifted
 * standard candidates, ~0 at shifted depth 10 and
 * above, where the modes are not trialled -- while at
 * larger shifted depths the unshifted pool is as good
 * (see mode 7). The encoder trials mode 9 then mode 10
 * at encode level 9, only for couplings where some
 * channel has waste >= 1 at shifted depth <= 8,
 * exact-chosen per frame against the level 8 result, so
 * a level-9 frame never regresses against level 8. The
 * substream format is identical to modes 7/8; only the
 * header field values differ.
 * Entropy mode 11 (payload v11) is segmented-adaptive:
 * each channel substream is a u8 (type field 7,
 * segment-size code 1024 << code samples in bits 3..5,
 * bit 6 set for mode 5 contexts -- the encoder emits
 * mode 4 contexts -- bit 7 set for the wasted-bits
 * form, where a waste byte follows and segments code
 * x >> waste at depth - waste), one predictor header
 * per segment (u8 type 0..4/6, bits 3..7 zero, LPC
 * header as in the adaptive substream, no Rice
 * parameters), then a uvarint arithmetic-stream
 * length, the first segment's warmup samples
 * bit-packed and padded, and one continuous adaptive
 * arithmetic stream coding every segment's residuals
 * (prediction history and context state run across
 * segment boundaries). The per-segment predictors are
 * the mode 6 segment candidates (chosen per segment
 * by exact Rice costing); the encoder trials 4096-
 * and 8192-sample segments, each also wasted-bits-
 * shifted when the channel has waste >= 1, at encode
 * level 10, exact-chosen per frame against the level
 * 9 result, so a level-10 frame never regresses.
 * Payload v11 is bits 7+6 set, partition-order field
 * 2, entropy field 2; a v10 decoder rejects it
 * because at partition-order field 2 it requires
 * entropy field 3.
 *
 * Entropy mode 12 (payload v12) is pitch-adaptive:
 * each channel substream is a u8 waste (0 <= waste <
 * depth), then per 4096-sample segment a uvarint pitch
 * lag (0 = no pitch in this segment, else 1..4096)
 * plus an i8 gain q (-31..31, nonzero) when lag > 0,
 * then a mode 4 adaptive substream (predictor type
 * 0..4/6, not 5) coding the pitch-filtered residuals
 * f[i] = e[i] - floor(q * f[i-lag] / 32) on x >> waste
 * at depth - waste, where e is the base predictor
 * residual, i indexes residuals (segment of residual i
 * is (order + i) / 4096) and f history runs across
 * segments with f[<0] = 0. The encoder trials the best
 * standard candidate and the first extra candidate
 * from the mode 4 pool (shifted-stream standard
 * candidates at shifted depth <= 8, as in mode 10),
 * with lags searched once per channel stream by
 * normalised autocorrelation of the first candidate's
 * clipped residuals (lags 20..1024) and gains refit
 * per candidate and segment, only for frames of
 * 2048..262144 samples, exact-chosen per frame against
 * the level 10 result, so a level-11 frame never
 * regresses.
 *
 * Entropy mode 13 (payload v13) is 3-tap pitch-adaptive:
 * as mode 12, but the per-segment header is a uvarint
 * v (0 = no pitch; else lag = v >> 1, 1..4096, and
 * v & 1 selects the form). The 1-tap form (v even) is
 * one i8 gain q as mode 12. The 3-tap form (v odd,
 * lag >= 2) is three i8 gains q0 q1 q2 with
 * |q0|+|q1|+|q2| <= 31, not all zero, coding
 * f[i] = e[i] - floor((q0*f[i-lag+1] + q1*f[i-lag] +
 * q2*f[i-lag-1]) / 32) for i > lag and f[i] = e[i]
 * before that. The encoder fits the three gains per
 * segment by least squares on the unfiltered residuals
 * (rounded to /32, sum capped at 31) and keeps the
 * 3-tap form only when its residual proxy beats the
 * unfiltered segment by its header and the best 1-tap
 * segment by the two extra gain bytes; lags, candidate
 * pool and frame-size gate are as mode 12, exact-chosen
 * per frame against the level 11 result at encode
 * level 12, so a level-12 frame never regresses.
 *
 * Entropy mode 14 (payload v14) is segmented
 * pitch-adaptive: mode 11's per-4096-segment predictor
 * headers (one per segment, after the waste byte) are
 * followed by one mode 13 pitch header per segment
 * (uvarint v, gain bytes as mode 13; lag 1..4096 in
 * any segment), then the repeated segment-0 predictor
 * header and one continuous mode 4 adaptive stream
 * coding the pitch-filtered residuals of every segment
 * (segment 0's warmup is its predictor order; later
 * segments warm up from the previous segment's last
 * samples, and the pitch history is the filtered
 * residual stream). The encoder trials the mode 11
 * candidate variants (unshifted and wasted-shifted) with
 * per-segment pitch fitted as mode 13 and exact-chooses
 * against the level 12 result at encode level 13.
 *
 * Entropy mode 15 (payload v14) is weighted coupling
 * (stereo only, coupling bits 0): after the header and
 * nsamples, a form/gain byte (bit 7 = form, bits 0..6 =
 * a + 64 for a in -64..63) and an inner entropy-mode byte (4, 5, 8,
 * 11, 12, 13, 14 or 16), then two channel substreams in the
 * inner mode's format coding (base, side) at the
 * channel depth and depth+1. Form 0 is base = R,
 * side = L - floor(a*R/32); form 1 is base = L,
 * side = R - floor(a*L/32); reconstruction is exact.
 * The encoder picks a per form by a first-difference
 * residual proxy over a in -64..63, trials both forms
 * with inner modes 4, 11 and 13 (skipped when both
 * channels have wasted low bits; a form is also
 * skipped when any side sample falls outside the
 * depth+1 range, which |a| > 32 plus an
 * opposite-extreme outlier can cause) and
 * exact-chooses against the
 * level 12 result at encode level 13, so a level-13
 * frame never regresses.
 *
 * Entropy mode 16 (payload v15) is pitch-adaptive with
 * segment/lag variants: as mode 13, but the substream
 * is waste byte, variant byte, per-segment mode 13
 * pitch headers, then the mode 4 adaptive substream.
 * Variant 0 uses 2048-sample segments with lag
 * 1..1024; variant 1 uses 4096-sample segments with
 * lag 1..2048 (other variant bytes are corrupt). The
 * encoder trials both variants over the full predictor
 * candidate pool (modes 12/13 trial only the best
 * standard and first extra candidate), choosing the
 * variant per channel substream, and also trials
 * weighted coupling with inner modes 5, 8, 12, 14 and
 * 16; everything is exact-chosen against the level 13
 * result at encode level 14, so a level-14 frame never
 * regresses.
 *
 * Entropy mode 17 (payload v16) is fine-gain weighted
 * coupling (stereo only, coupling bits 0): after the
 * header and nsamples, a form byte (0 or 1), an i16 LE
 * gain a in -256..255, and an inner entropy-mode byte
 * (4, 5, 8, 11, 12, 13, 14 or 16), then two channel
 * substreams in the inner mode's format coding (base,
 * side) at the channel depth and depth+1. Form 0 is
 * base = R, side = L - floor(a*R/128); form 1 is
 * base = L, side = R - floor(a*L/128); reconstruction
 * is exact. It is mode 15 with the gain grid refined
 * from /32 to /128: at 24-bit depths the /32 grid is
 * coarse next to the side residual of a highly
 * correlated pair. The encoder picks a per form by the
 * same first-difference residual proxy as mode 15 over
 * a in -256..255, trials both forms with the same inner
 * modes as mode 15 at level 14 (skipped when both
 * channels have wasted low bits; a form is also skipped
 * when any side sample falls outside the depth+1 range,
 * which |a| > 128 plus an opposite-extreme outlier can
 * cause) and exact-chooses against the level 14 result
 * at encode level 15, so a level-15 frame never
 * regresses.
 *
 * Entropy mode 18 (payload v17) is FIR weighted
 * coupling (stereo only; form in the header coupling
 * bits, 1 = form 0, 2 = form 1): after the header and
 * nsamples, three i16 LE gains a, b, c (each
 * -512..511) and an inner entropy-mode byte (4, 5, 8,
 * 11, 12, 13, 14 or 16), then two channel substreams
 * in the inner mode's format coding (base, side) at
 * the channel depth and depth+1. Form 0 is base = R,
 * side = L - floor((c*R[i+1] + a*R[i] + b*R[i-1]) /
 * 128); form 1 is base = L, side = R - floor((c*L[i+1]
 * + a*L[i] + b*L[i-1]) / 128); base[-1] = base[n] = 0
 * (the decoder has the whole base channel, so the c
 * tap is noncausal); reconstruction is exact. It is
 * mode 17 with the single gain extended to a 3-tap
 * cross-channel FIR, absorbing the interchannel phase
 * / delay a single gain cannot. The encoder searches
 * (a, b, c) per form by the same first-difference
 * residual proxy as mode 15 (a within 16 of the mode
 * 17 gain, b in -96..96, c in -64..64, coarse grid
 * then refinement), keeps two refinement local optima
 * per form and exact-trials each whose proxy gain over
 * the mode 17 gain is at least 1024 units (skipped
 * when both channels have wasted low bits, as mode
 * 15/17; a form is also skipped when any side sample
 * falls outside the depth+1 range), exact-choosing
 * against the level 15 result at encode level 16, so
 * a level-16 frame never regresses against level 15.
 *
 * Entropy mode 19 (payload v18) is segmented FIR
 * weighted coupling (stereo only; form in the header
 * coupling bits, 1 = form 0, 2 = form 1): after the
 * header and nsamples, three i16 LE gains a, b, c
 * (each -512..511) per 4096-sample segment
 * (nseg = ceil(nsamples/4096), derived from nsamples),
 * then an inner entropy-mode byte (4, 5, 8, 11, 12,
 * 13, 14 or 16), then two channel substreams in the
 * inner mode's format coding (base, side) at the
 * channel depth and depth+1. Form 0 is base = R,
 * side = L - floor((c*R[i+1] + a*R[i] + b*R[i-1]) /
 * 128) with the segment's taps; form 1 mirrored;
 * base[-1] = base[n] = 0 and segment-boundary taps
 * read the true neighbours; reconstruction is exact.
 * It is mode 18 with the FIR taps re-fit per segment,
 * tracking a drifting interchannel gain/delay. The
 * encoder seeds two candidates per form at the two
 * mode 18 local optima, coordinate-refines each
 * segment's taps on the first-difference side proxy
 * clamped to +/-8 of the seed (unconstrained
 * per-segment taps overfit the proxy and lost every
 * suite frame measured), gates trials on a full-frame
 * proxy gain of at least 2048 units against the
 * mode 17 gain (skipped when both channels have
 * wasted low bits, as modes 15/17/18; a form is also
 * skipped when any side sample falls outside the
 * depth+1 range; trialled only for
 * 4096 < nsamples <= 32768, the format itself being
 * general in nseg), and exact-chooses against the
 * level 16 result at encode level 17, so a level-17
 * frame never regresses against level 16.
 *
 * Entropy mode 20 (payload v19) is the extended-header
 * form above: the sub-mode byte names an existing
 * adaptive format -- plain sub-modes 4, 5, 8, 11, 12,
 * 13, 14, 16 (byte 0 coupling bits are the plain
 * coupling 0..3), weighted sub-modes 15, 17 (coupling
 * bits must be 0, 2 channels) and FIR weighted
 * sub-modes 18, 19 (coupling bits 1/2 are the form, as
 * in modes 18/19; 3 is reserved) -- and the payload
 * after the three header bytes is byte-for-byte the
 * sub-mode's payload (uvarint nsamples, then its
 * gains/inner byte/substreams; the weighted inner byte
 * keeps its allowed set 4, 5, 8, 11, 12, 13, 14, 16),
 * except that every adaptive context bank uses
 * pc = min(bitlen(|prev_r|), 11) instead of 7 (pc2
 * likewise): the mode 5 layout becomes 2434 contexts
 * (flag [0,384), sign [384,1032), class [1032,1464),
 * lower [1464,2304), parents [2304,2434) in flag/sign/
 * class/lower order 12/36/12/70; sub-mode 5, and
 * segmented-adaptive sub/inner mode 11 with its
 * header bit 6 set) and the mode 4 layout becomes
 * 1630 contexts (flag [0,192), sign [192,516), class
 * [516,660), lower [660,1500), parents [1500,1630);
 * every other sub/inner mode, and mode 11 with bit 6
 * clear). Context formulas, parent mixing, rate
 * schedules and initial probabilities are the mode
 * 5/4 ones, with flag initial probabilities extended
 * by pc: 3000, 2200, 1400, 900, 600, 450, 350, 300,
 * 250, 220, 200, 180 for pc 0..11. The wider pc split
 * separates the large-residual regime the pc cap of 7
 * merged (measured on 24-bit piano and rock; on other
 * material the extra contexts dilute counts and lose,
 * which the exact choice rejects). The encoder trials
 * sub-modes 4, 5, 11, 13, 14, 16 plain and weighted
 * sub-modes 15, 17, 18, 19 with inner modes 4, 11,
 * 13, 5, 14, 16 (sub-modes 8/12 are defined but not
 * trialled: wasted-shifted residuals rarely reach
 * pc > 7, and sub-modes 13/16 cover 12) in a second
 * pass over the couplings after the level 17 trials,
 * exact-chosen against the level 17 result at encode
 * level 18 (the two extra header bytes are charged),
 * so a level-18 frame never regresses against
 * level 17.
 *
 * The encoder exact-costs every predictor (fixed 0..3, LPC
 * orders 4/8/12/16/24/32 at shifts 11/13/15, constant), the
 * Rice parameter(s), the partition order, the coupling mode
 * and (payload v2) the entropy mode, and the caller writes
 * the coded form only when it is strictly smaller than the
 * PCM form including frame-header signalling, so coded
 * audio never regresses a frame. A v2-capable encode still
 * emits the v1 header when the winner is representable in
 * v1 (coupling 0/1, entropy 0). At encode level 2 the
 * adaptive mode is actually encoded for the best predictor
 * candidates of each coupling and emitted only when the
 * finished payload is strictly smaller than the best
 * v1/v2 payload, so it cannot regress a frame either.
 * At encode level 3 both adaptive modes are trialled
 * (mode 3 with extra predictor candidates from coarser
 * partition orders, gated to Rice totals within 1.5x of
 * the context-Rice best) and the smallest finished
 * payload wins, so a level-3 frame never regresses
 * against payload v3 either. At encode level 4 the
 * level-3 trials run first, then mode 4 is trialled
 * (best context-Rice + best partitioned-Rice candidates
 * plus extra LPC candidates from Hann/rectangular/
 * Welch-window analyses at orders up to 64, proxy-gated;
 * the coarser-partition candidates are mode-3-only) and
 * exact-chosen, so a
 * level-4 frame never regresses against level 3. At
 * encode level 5 mode 5 is trialled after mode 4 with
 * the same candidate pool and exact-chosen, so a
 * level-5 frame never regresses against level 4. At
 * encode level 6 the segmented-Rice mode 6 is trialled
 * after mode 5 (4096- and 8192-sample segment variants,
 * per channel substream) and exact-chosen, so a level-6
 * frame never regresses against level 5. At encode level
 * 7 the wasted-bits adaptive mode 7 is trialled after
 * mode 6 and exact-chosen, so a level-7 frame never
 * regresses against level 6. At encode level 8 the
 * mode-4-context wasted-bits mode 8 is trialled after
 * mode 7 and exact-chosen, so a level-8 frame never
 * regresses against level 7. At encode level 9 the
 * shifted-pool wasted-bits modes 9 and 10 are trialled
 * after mode 8 and exact-chosen, so a level-9 frame
 * never regresses against level 8. At encode level 10
 * the segmented-adaptive mode 11 is trialled after
 * mode 10 and exact-chosen, so a level-10 frame never
 * regresses against level 9. At encode level 11 the
 * pitch-adaptive mode 12 is trialled after mode 11
 * and exact-chosen, so a level-11 frame never
 * regresses against level 10. At encode level 12 the
 * 3-tap pitch-adaptive mode 13 is trialled after
 * mode 12 and exact-chosen, so a level-12 frame never
 * regresses against level 11. At encode level 13 the
 * segmented pitch-adaptive mode 14 and the weighted-
 * coupling mode 15 are trialled after mode 13 and
 * exact-chosen, so a level-13 frame never regresses
 * against level 12. At encode level 14 the mode 16
 * pitch variants and the extra weighted inner modes
 * are trialled after mode 14 and exact-chosen, so a
 * level-14 frame never regresses against level 13. At
 * encode level 15 the fine-gain weighted coupling
 * mode 17 is trialled after the mode 15 couplings and
 * exact-chosen, so a level-15 frame never regresses
 * against level 14. At encode level 16 the FIR
 * weighted coupling mode 18 is trialled after the
 * mode 17 couplings and exact-chosen against the
 * level 15 result, so a level-16 frame never
 * regresses against level 15. At encode level 17
 * the segmented FIR weighted coupling mode 19 is
 * trialled after the mode 18 couplings and
 * exact-chosen against the level 16 result, so a
 * level-17 frame never regresses against level 16. At
 * encode level 18 the mode 20 (pc-to-11) trials run
 * after the level 17 trials and are exact-chosen
 * against the level 17 result, so a level-18 frame
 * never regresses against level 17. At encode level
 * 19 the FIR weighted-coupling proxy trial gate
 * drops from 1024/2048 to 256/512 units and
 * exact-chooses against the level 18 result, so a
 * level-19 frame never regresses against level 18;
 * the payload format is unchanged. Levels 0-18
 * output is byte-identical to v0.89. */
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
 * v0.48). _ex takes an encode level: 0 = payload v1,
 * 1 = payload v2 allowed (coupling modes, context Rice),
 * 2 = payload v3 allowed (adaptive arithmetic),
 * 3 = payload v4 allowed (refined adaptive contexts;
 * both adaptive modes trialled, exact choice),
 * 4 = payload v5 allowed (mode 4 contexts, rounded LPC,
 * extra predictor candidates; exact choice against
 * level 3), 5 = payload v6 allowed (mode 5 contexts;
 * exact choice against level 4), 6 = payload v7 allowed
 * (mode 6 segmented Rice; exact choice against level
 * 5), 7 = payload v8 allowed (mode 7 wasted-bits
 * adaptive; exact choice against level 6), 8 = payload
 * v9 allowed (mode 8 wasted-bits adaptive with mode 4
 * contexts; exact choice against level 7), 9 = payload
 * v10 allowed (modes 9/10 shifted-pool wasted-bits
 * adaptive; exact choice against level 8), 10 =
 * payload v11 allowed (mode 11 segmented-adaptive;
 * exact choice against level 9), 11 = payload v12
 * allowed (mode 12 pitch-adaptive; exact choice
 * against level 10), 12 = payload v13 allowed
 * (mode 13 3-tap pitch-adaptive; exact choice
 * against level 11), 13 = payload v14 allowed
 * (modes 14 segmented pitch-adaptive and 15 weighted
 * coupling; exact choice against level 12), 14 =
 * payload v15 allowed (mode 16 pitch variants and
 * extra weighted inner modes; exact choice against
 * level 13), 15 = payload v16 allowed (mode 17
 * fine-gain weighted coupling; exact choice against
 * level 14), 16 = payload v17 allowed (mode 18 FIR
 * weighted coupling; exact choice against level 15),
 * 17 = payload v18 allowed (mode 19 segmented FIR
 * weighted coupling; exact choice against level 16),
 * 18 = payload v19 allowed (mode 20 pc-to-11 contexts
 * over the adaptive sub-modes; exact choice against
 * level 17), 19 = payload v19 with the lowered FIR
 * proxy trial gate above (exact choice against
 * level 18; no format change), 20 = payload v19
 * with four extra LPC predictor candidates trialled
 * instead of three at the same proxy gate (exact
 * choice against level 19; no format change),
 * 21 = payload v19 with the extra candidates
 * selected from the widened analysis pool above
 * (exact choice against level 20; no format
 * change). Levels 0-20 output is byte-identical
 * to v0.94. The
 * caller
 * must
 * pass the
 * level its container
 * version supports. */
size_t zvx_audio_encode(const uint8_t *pcm, size_t pcm_len,
                        const zvx_audio_info *ai, uint8_t *out,
                        size_t out_cap);
size_t zvx_audio_encode_ex(const uint8_t *pcm, size_t pcm_len,
                           const zvx_audio_info *ai, uint8_t *out,
                           size_t out_cap, int allow_level);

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
