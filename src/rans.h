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

#endif /* ZVX_RANS_H */
