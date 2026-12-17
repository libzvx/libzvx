/* rans.h - rANS entropy coder (internal).
 *
 * Classic range Asymmetric Numeral Systems over an alphabet of up to
 * 131071 symbols (enough for 16-bit zigzag residuals), with
 * frequencies normalized to sum 4096 (12 bits).
 * State lives in [2^23, 2^31); bytes are emitted while encoding in
 * reverse symbol order and stored reversed, so the decoder reads
 * them forward. The 4-byte final state is stored little-endian at
 * the start of the stream.
 */
#ifndef ZVX_RANS_H
#define ZVX_RANS_H

#include <stddef.h>
#include <stdint.h>

#define ZVX_RANS_PROB_BITS 12
#define ZVX_RANS_PROB_SIZE 4096
#define ZVX_RANS_L (1u << 23)

/* Normalize counts[0..nsyms) into freq[] summing to 4096. Symbols
 * with count 0 get freq 0; present symbols get at least 1.
 * Returns 0 on success, -1 when no symbol is present. */
int zvx_rans_normalize_freq(const uint32_t *counts, int nsyms,
                            uint16_t *freq);

/* As zvx_rans_normalize_freq, for a caller that already
 * collected the present symbols (present[0..npresent),
 * increasing, exactly the symbols with count != 0) and their
 * total count (v0.21, codec12 exact costing): skips the two
 * full-alphabet scans the plain function makes. The freq
 * row produced is identical, absent symbols 0 included.
 * Returns -1 when npresent or total is 0 (freq untouched). */
int zvx_rans_normalize_freq_present(const uint32_t *counts,
                                    int nsyms,
                                    const uint16_t *present,
                                    int npresent, uint64_t total,
                                    uint16_t *freq);

/* Build cumulative frequencies and the 4096-entry slot table from
 * freq[]. cum has nsyms entries; slot_table has 4096. */
void zvx_rans_build_tables(const uint16_t *freq, int nsyms,
                           uint16_t *cum, uint32_t *slot_table);

/* Encode n symbols into out. out must hold 2*n + 16 bytes.
 * Returns bytes written (including the 4-byte state), 0 on failure. */
size_t zvx_rans_encode(const uint32_t *syms, size_t n,
                       const uint16_t *freq, const uint16_t *cum,
                       uint8_t *out, size_t out_cap);

/* Decode n symbols from data. Returns 0 on success, -1 on corrupt
 * or truncated input. */
int zvx_rans_decode(const uint8_t *data, size_t len,
                    const uint16_t *freq, const uint16_t *cum,
                    const uint32_t *slot_table, uint32_t *syms,
                    size_t n);

/* Context-adaptive encode: each symbol carries a context in
 * [0, nctx); context c uses freqs[c*nsyms + s] and cums[c*nsyms + s].
 * Same state bounds, stream layout (4-byte LE final state + emitted
 * bytes reversed) and out_cap bound (2*n + 16) as zvx_rans_encode.
 * Returns bytes written (including the 4-byte state), 0 on failure
 * (bad parameters, a zero frequency for an emitted symbol, or
 * out_cap too small). */
size_t zvx_rans_encode_ctx(const uint32_t *syms, const uint8_t *ctxs,
                           size_t n, const uint16_t *freqs,
                           const uint16_t *cums, int nsyms, int nctx,
                           uint8_t *out, size_t out_cap);

/* Packed context-adaptive encode (v0.17, codec10): each entry
 * of packed_syms is sym | ctx << 16 with sym < 1024, and fc
 * holds freq | cum << 13 at a padded stride of 1024 per
 * context (fc[(ctx << 10) | sym]). The caller guarantees the
 * symbol/context ranges (tile_residuals produces them); a
 * zero frequency still fails. Same stream layout and out_cap
 * bound as zvx_rans_encode_ctx. */
size_t zvx_rans_encode_ctx_packed(const uint32_t *packed_syms,
                                  size_t n, const uint32_t *fc,
                                  uint8_t *out, size_t out_cap);

/* Interleaved 4-state packed context-adaptive encode (v0.19,
 * codec12): same packed symbols and fc tables as
 * zvx_rans_encode_ctx_packed, but symbol i (0-based) is coded
 * with lane i & 3, each lane an independent rANS state starting
 * at ZVX_RANS_L. Symbols are still processed in reverse global
 * order and renorm bytes go into one shared backward buffer, so
 * the reversed byte stream hands each symbol's renorm bytes to
 * the forward decoder right after that symbol -- the four
 * decode chains are independent and can overlap (ILP). Stream
 * layout: 16-byte header of the four final lane states (4-byte
 * LE each, lane 0..3), then the renorm bytes in stream order.
 * A lane with no symbols (n < 4) keeps state ZVX_RANS_L. out
 * must hold 2*n + 32 bytes. Returns bytes written (including
 * the 16-byte header), 0 on failure (bad parameters, n == 0, a
 * zero frequency for an emitted symbol, or out_cap too small).
 * There is no matching decoder here: codec12 decodes inline in
 * its reconstruction loop (four states, shared forward byte
 * pointer, finish = all states back at ZVX_RANS_L and every
 * byte consumed). */
size_t zvx_rans_encode_ctx_packed4(const uint32_t *packed_syms,
                                   size_t n, const uint32_t *fc,
                                   uint8_t *out, size_t out_cap);

/* As zvx_rans_encode_ctx_packed4, but each packed context is
 * first mapped through ctxmap (ctx -> ctxmap[ctx]) when
 * ctxmap is non-NULL (v0.21, codec12 scheme 60: the packed
 * stream stays in 234 contexts and the 60-context remap
 * happens here instead of in a separate pass over the packed
 * symbols). The byte stream is identical to remapping the
 * packed symbols first and calling the plain function. */
size_t zvx_rans_encode_ctx_packed4_map(const uint32_t *packed_syms,
                                       size_t n, const uint32_t *fc,
                                       const uint8_t *ctxmap,
                                       uint8_t *out, size_t out_cap);

/* As zvx_rans_encode_ctx_packed4, but fc rows are
 * 1 << fc_shift entries (fc[(ctx << fc_shift) | sym],
 * fc_shift in 0..10) instead of the padded 1024 (v0.26,
 * codec13 small-alphabet streams). The caller guarantees
 * sym < (1 << fc_shift). Same stream layout and out_cap
 * bound; n == 0 fails. */
size_t zvx_rans_encode_ctx_packed4_stride(
    const uint32_t *packed_syms, size_t n, const uint32_t *fc,
    int fc_shift, uint8_t *out, size_t out_cap);

/* Lane-count variant (v0.45, codec23 small-tile gate):
 * lanes is 1, 2 or 4; symbol i uses lane i & (lanes - 1)
 * and the header is lanes final states (4-byte LE each)
 * instead of four, so a 2-lane stream saves 8 header bytes
 * against packed4 at some renorm cost. ctxmap (when
 * non-NULL) remaps packed contexts as in the _map variant;
 * fc rows are 1 << fc_shift entries as in the _stride
 * variant. Same per-symbol arithmetic and out_cap bound
 * (2*n + 16); n == 0 fails. With lanes == 4 the output is
 * byte-identical to the packed4 variants. */
size_t zvx_rans_encode_ctx_packed_lanes(
    const uint32_t *packed_syms, size_t n, const uint32_t *fc,
    const uint8_t *ctxmap, int fc_shift, int lanes,
    uint8_t *out, size_t out_cap);

/* Streaming decoder: one rANS step at a time, so the caller can pick
 * a different frequency table per symbol (context-adaptive decode).
 * init reads the 4-byte LE state; the state must be in
 * [2^23, 2^31), else -1. decode_one performs one step of the
 * zvx_rans_decode loop with the given context's tables and returns
 * -1 on a zero frequency, truncated input, or a state leaving
 * [2^23, 2^31). finish returns 0 iff the state is back at 2^23
 * and every byte was consumed, else -1. */
typedef struct {
    uint32_t x;
    const uint8_t *ptr;
    const uint8_t *end;
} zvx_rans_decoder;

/* Exact division helper used by the encoders' hot loops (v0.9):
 * returns x / f and stores x % f in *rem. Only valid for
 * 1 <= f <= 4096 and x < 2^31 (the rANS state range); anything
 * else is a caller error. It replaces the per-symbol hardware
 * division with a multiply by a precomputed reciprocal plus a
 * one-step correction, and is verified against plain / and %
 * by the test suite over the full f range. */
uint32_t zvx_rans_divmod(uint32_t x, uint32_t f, uint32_t *rem);

/* Reciprocal table for the exact fast division above:
 * inv[f] = ceil(2^32 / f) for f in 1..4096 (index 0 unused).
 * Lets a specialised encoder inline the divmod step without
 * a call per symbol: q = (x * inv[f]) >> 32, r = x - q*f,
 * corrected once if r >= f (see rans.c). */
const uint64_t *zvx_rans_reciprocals(void);

int zvx_rans_decoder_init(zvx_rans_decoder *d, const uint8_t *data,
                          size_t len);
int zvx_rans_decode_one(zvx_rans_decoder *d, const uint16_t *freq,
                        const uint16_t *cum,
                        const uint32_t *slot_table, uint32_t *sym);
int zvx_rans_decoder_finish(const zvx_rans_decoder *d);

#endif /* ZVX_RANS_H */
