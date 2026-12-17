/* rans.c - rANS entropy coder.
 *
 * The encoder keeps its state x in [2^23, 2^31). Before encoding a
 * symbol with frequency f it emits bytes while x >= 2^19 * f, then
 * sets x = (x / f) * 4096 + (x % f) + cum. Both bounds are exact:
 * after renormalization x >= 2048 * f, so the new state is at least
 * 2^23; and x / f < 2^19, so the new state stays below 2^31.
 * The decoder inverts each step and pulls bytes while x < 2^23.
 * A stream that decodes cleanly must end exactly at the initial
 * state 2^23 with every byte consumed; anything else is corrupt.
 */
#include "rans.h"

#include <pthread.h>
#include <stdlib.h>
#include <string.h>

/* Reciprocals for the exact fast division in rans_divmod:
 * inv[f] = ceil(2^32 / f) for f in 1..4096, built once.
 * For x < 2^31, q = (x * inv[f]) >> 32 equals floor(x / f) or
 * one more: inv[f] overshoots 2^32 / f by less than 1, so
 * x*inv[f]/2^32 overshoots x/f by less than x/2^32 < 0.5, and
 * the remainder check below corrects the +1 case exactly.
 * q*f never overflows: q <= x/f + 1, so q*f <= x + f < 2^32. */
static uint64_t rans_inv[4097];
static pthread_once_t rans_inv_once = PTHREAD_ONCE_INIT;

static void rans_inv_init(void)
{
    int f;

    for (f = 1; f <= 4096; f++)
        rans_inv[f] = (0x100000000ULL + (uint64_t)f - 1) / (uint64_t)f;
}

static uint32_t rans_divmod_fast(uint32_t x, uint32_t f, uint32_t *rem)
{
    uint32_t q = (uint32_t)(((uint64_t)x * rans_inv[f]) >> 32);
    uint32_t r = x - q * f;

    if (r >= f) {
        /* q was one too big (r wrapped): step back once. */
        q--;
        r += f;
    }
    *rem = r;
    return q;
}

uint32_t zvx_rans_divmod(uint32_t x, uint32_t f, uint32_t *rem)
{
    pthread_once(&rans_inv_once, rans_inv_init);
    return rans_divmod_fast(x, f, rem);
}

const uint64_t *zvx_rans_reciprocals(void)
{
    pthread_once(&rans_inv_once, rans_inv_init);
    return rans_inv;
}

int zvx_rans_normalize_freq_present(const uint32_t *counts,
                                    int nsyms,
                                    const uint16_t *present,
                                    int npresent, uint64_t total,
                                    uint16_t *freq)
{
    uint32_t sum = 0;
    int j;

    if (total == 0 || npresent == 0)
        return -1;
    /* Absent symbols get freq 0; the present loop below
     * overwrites its own entries. Same row the scanning
     * version writes symbol by symbol. */
    memset(freq, 0, (size_t)nsyms * sizeof(uint16_t));
#if defined(__SIZEOF_INT128__)
    {
        /* Exact division by reciprocal: inv = ceil(2^64 /
         * total) overshoots 2^64/total by less than 1, so
         * num*inv/2^64 overshoots num/total by less than
         * num/2^64; num = count*4096 + total/2 <= total*4096
         * and total is a frame symbol count (<< 2^52), so the
         * overshoot is far below 1 and the floor is the exact
         * quotient. One 128-bit multiply per symbol instead
         * of a 64-bit division (exact costing normalizes
         * ~100k contexts per footage encode). */
        unsigned __int128 inv =
            ((unsigned __int128)1 << 64) / total +
            ((((unsigned __int128)1 << 64) % total) != 0);
        for (j = 0; j < npresent; j++) {
            int i = present[j];
            uint64_t num = counts[i] *
                               (uint64_t)ZVX_RANS_PROB_SIZE +
                           total / 2;
            uint32_t f = (uint32_t)((num * inv) >> 64);
            freq[i] = (uint16_t)(f != 0 ? f : 1);
            sum += freq[i];
        }
    }
#else
    for (j = 0; j < npresent; j++) {
        int i = present[j];
        uint32_t f =
            (uint32_t)((counts[i] * (uint64_t)ZVX_RANS_PROB_SIZE +
                        total / 2) / total);
        freq[i] = (uint16_t)(f != 0 ? f : 1);
        sum += freq[i];
    }
#endif

    /* Adjust the sum to exactly 4096. Rounding can only miss by
     * less than the symbol count, so these loops are short.
     * Decrement: repeatedly take from the largest freq > 1,
     * ties to the lowest index (the present list is in index
     * order, so the strict > comparison keeps that). */
    while (sum > ZVX_RANS_PROB_SIZE) {
        int best = -1;
        for (j = 0; j < npresent; j++) {
            int i = present[j];
            if (freq[i] > 1 && (best < 0 || freq[i] > freq[best]))
                best = i;
        }
        if (best < 0)
            return -1;
        freq[best]--;
        sum--;
    }
    if (sum < ZVX_RANS_PROB_SIZE) {
        /* Increment: the old loop added 1 to the largest freq
         * (ties to the lowest index) repeatedly -- but after
         * the first increment that symbol is strictly the
         * largest, so every increment lands on it. One step
         * is exact (v0.17). Every present symbol has freq
         * >= 1 here, so best is always found. */
        int best = -1;
        for (j = 0; j < npresent; j++) {
            int i = present[j];
            if (best < 0 || freq[i] > freq[best])
                best = i;
        }
        freq[best] =
            (uint16_t)(freq[best] + (ZVX_RANS_PROB_SIZE - sum));
    }
    return 0;
}

int zvx_rans_normalize_freq(const uint32_t *counts, int nsyms,
                            uint16_t *freq)
{
    uint64_t total = 0;
    uint32_t sum = 0;
    int i, present = 0;
    /* Present-symbol indices in increasing order (v0.17): the
     * adjustment scan below only walks these instead of the
     * whole alphabet. The 8-bit codecs use at most 1021
     * symbols; the HDR codec's alphabet is larger and falls
     * back to a full scan. */
    uint16_t present_idx[1024];
    int use_list = nsyms <= 1024;

    if (use_list) {
        /* One scan collects present + total, then the
         * present-list core does the rest (v0.21); identical
         * freq row to the scanning version below. */
        for (i = 0; i < nsyms; i++) {
            present_idx[present] = (uint16_t)i;
            present += counts[i] != 0;
            total += counts[i];
        }
        return zvx_rans_normalize_freq_present(
            counts, nsyms, present_idx, present, total, freq);
    }

    for (i = 0; i < nsyms; i++)
        total += counts[i];
    if (total == 0)
        return -1;

    for (i = 0; i < nsyms; i++) {
        uint32_t f;
        if (counts[i] == 0) {
            freq[i] = 0;
            continue;
        }
        present++;
        f = (uint32_t)((counts[i] * (uint64_t)ZVX_RANS_PROB_SIZE +
                        total / 2) / total);
        freq[i] = (uint16_t)(f != 0 ? f : 1);
        sum += freq[i];
    }
    if (present == 0)
        return -1;

    while (sum > ZVX_RANS_PROB_SIZE) {
        int best = -1;
        for (i = 0; i < nsyms; i++) {
            if (freq[i] > 1 && (best < 0 || freq[i] > freq[best]))
                best = i;
        }
        if (best < 0)
            return -1;
        freq[best]--;
        sum--;
    }
    if (sum < ZVX_RANS_PROB_SIZE) {
        int best = -1;
        for (i = 0; i < nsyms; i++) {
            if (freq[i] > 0 && (best < 0 || freq[i] > freq[best]))
                best = i;
        }
        if (best < 0)
            return -1;
        freq[best] =
            (uint16_t)(freq[best] + (ZVX_RANS_PROB_SIZE - sum));
    }
    return 0;
}

void zvx_rans_build_tables(const uint16_t *freq, int nsyms,
                           uint16_t *cum, uint32_t *slot_table)
{
    uint32_t run = 0;
    int s, j;

    for (s = 0; s < nsyms; s++) {
        cum[s] = (uint16_t)run;
        if (slot_table != NULL) {
            for (j = 0; j < freq[s]; j++)
                slot_table[run + (uint32_t)j] = (uint32_t)s;
        }
        run += freq[s];
    }
}

static void write_u32le(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v & 0xffu);
    p[1] = (uint8_t)((v >> 8) & 0xffu);
    p[2] = (uint8_t)((v >> 16) & 0xffu);
    p[3] = (uint8_t)((v >> 24) & 0xffu);
}

static uint32_t read_u32le(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

size_t zvx_rans_encode(const uint32_t *syms, size_t n,
                       const uint16_t *freq, const uint16_t *cum,
                       uint8_t *out, size_t out_cap)
{
    uint8_t *tmp;
    size_t tcap = 2 * n + 8, tpos = tcap, i;
    uint32_t x = ZVX_RANS_L;

    if (syms == NULL || freq == NULL || cum == NULL || out == NULL)
        return 0;
    if (n == 0)
        return 0;
    pthread_once(&rans_inv_once, rans_inv_init);
    tmp = (uint8_t *)malloc(tcap);
    if (tmp == NULL)
        return 0;

    /* Renorm bytes are emitted backward from the end of tmp
     * (v0.17): the stream stores them reversed, so the segment
     * tmp[tpos..tcap) is already in stream order and the final
     * copy is a forward memcpy instead of a scalar reversal. */
    for (i = n; i-- > 0;) {
        uint32_t f = freq[syms[i]];
        uint32_t c = cum[syms[i]];
        uint32_t x_max = ((ZVX_RANS_L >> ZVX_RANS_PROB_BITS) << 8) * f;
        uint32_t rem;
        if (f == 0) {
            free(tmp);
            return 0;
        }
        while (x >= x_max) {
            tmp[--tpos] = (uint8_t)(x & 0xffu);
            x >>= 8;
        }
        x = ((rans_divmod_fast(x, f, &rem)) << ZVX_RANS_PROB_BITS) +
            rem + c;
    }

    if (out_cap < 4 + (tcap - tpos)) {
        free(tmp);
        return 0;
    }
    write_u32le(out, x);
    memcpy(out + 4, tmp + tpos, tcap - tpos);
    free(tmp);
    return 4 + (tcap - tpos);
}

int zvx_rans_decode(const uint8_t *data, size_t len,
                    const uint16_t *freq, const uint16_t *cum,
                    const uint32_t *slot_table, uint32_t *syms,
                    size_t n)
{
    uint32_t x;
    const uint8_t *ptr, *end;
    size_t i;

    if (data == NULL || freq == NULL || cum == NULL ||
        slot_table == NULL || syms == NULL)
        return -1;
    if (len < 4 || n == 0)
        return -1;
    x = read_u32le(data);
    if (x < ZVX_RANS_L || x >= (1u << 31))
        return -1;
    ptr = data + 4;
    end = data + len;

    for (i = 0; i < n; i++) {
        uint32_t slot = x & (ZVX_RANS_PROB_SIZE - 1);
        uint32_t s = slot_table[slot];
        uint32_t f = freq[s];
        uint32_t c = cum[s];
        syms[i] = s;
        x = f * (x >> ZVX_RANS_PROB_BITS) + (slot - c);
        while (x < ZVX_RANS_L) {
            if (ptr >= end)
                return -1;
            x = (x << 8) | *ptr++;
        }
        if (x >= (1u << 31))
            return -1;
    }
    if (x != ZVX_RANS_L)
        return -1;
    if (ptr != end)
        return -1;
    return 0;
}

size_t zvx_rans_encode_ctx(const uint32_t *syms, const uint8_t *ctxs,
                           size_t n, const uint16_t *freqs,
                           const uint16_t *cums, int nsyms, int nctx,
                           uint8_t *out, size_t out_cap)
{
    uint8_t *tmp;
    size_t tcap = 2 * n + 8, tpos = tcap, i;
    uint32_t x = ZVX_RANS_L;

    if (syms == NULL || ctxs == NULL || freqs == NULL || cums == NULL ||
        out == NULL)
        return 0;
    if (n == 0 || nsyms <= 0 || nctx <= 0)
        return 0;
    pthread_once(&rans_inv_once, rans_inv_init);
    tmp = (uint8_t *)malloc(tcap);
    if (tmp == NULL)
        return 0;

    for (i = n; i-- > 0;) {
        uint32_t s = syms[i];
        int c = ctxs[i];
        uint32_t f, cc, x_max, rem;
        if (c < 0 || c >= nctx || s >= (uint32_t)nsyms) {
            free(tmp);
            return 0;
        }
        f = freqs[(size_t)c * (size_t)nsyms + s];
        cc = cums[(size_t)c * (size_t)nsyms + s];
        x_max = ((ZVX_RANS_L >> ZVX_RANS_PROB_BITS) << 8) * f;
        if (f == 0) {
            free(tmp);
            return 0;
        }
        while (x >= x_max) {
            tmp[--tpos] = (uint8_t)(x & 0xffu);
            x >>= 8;
        }
        x = ((rans_divmod_fast(x, f, &rem)) << ZVX_RANS_PROB_BITS) +
            rem + cc;
    }

    if (out_cap < 4 + (tcap - tpos)) {
        free(tmp);
        return 0;
    }
    write_u32le(out, x);
    memcpy(out + 4, tmp + tpos, tcap - tpos);
    free(tmp);
    return 4 + (tcap - tpos);
}

size_t zvx_rans_encode_ctx_packed(const uint32_t *packed_syms,
                                  size_t n, const uint32_t *fc,
                                  uint8_t *out, size_t out_cap)
{
    uint8_t *tmp;
    size_t tcap = 2 * n + 8, tpos = tcap, i;
    uint32_t x = ZVX_RANS_L;

    if (packed_syms == NULL || fc == NULL || out == NULL || n == 0)
        return 0;
    pthread_once(&rans_inv_once, rans_inv_init);
    tmp = (uint8_t *)malloc(tcap);
    if (tmp == NULL)
        return 0;

    /* One packed load per symbol (freq | cum << 13 at stride
     * 1024), no per-symbol range checks: the caller guarantees
     * sym < 1024 and ctx in range (see rans.h). Byte stream
     * identical to zvx_rans_encode_ctx on the same symbols. */
    for (i = n; i-- > 0;) {
        uint32_t pk = packed_syms[i];
        uint32_t packed_fc =
            fc[((pk >> 16) << 10) | (pk & 0xffffu)];
        uint32_t f = packed_fc & 0x1fffu;
        uint32_t cc = packed_fc >> 13;
        uint32_t x_max =
            ((ZVX_RANS_L >> ZVX_RANS_PROB_BITS) << 8) * f;
        uint32_t rem;
        if (f == 0) {
            free(tmp);
            return 0;
        }
        while (x >= x_max) {
            tmp[--tpos] = (uint8_t)(x & 0xffu);
            x >>= 8;
        }
        x = ((rans_divmod_fast(x, f, &rem)) << ZVX_RANS_PROB_BITS) +
            rem + cc;
    }

    if (out_cap < 4 + (tcap - tpos)) {
        free(tmp);
        return 0;
    }
    write_u32le(out, x);
    memcpy(out + 4, tmp + tpos, tcap - tpos);
    free(tmp);
    return 4 + (tcap - tpos);
}

/* Shared core of the packed4 encoders; ctxmap NULL means the
 * packed contexts index fc directly. The map branch is
 * outside the symbol loop (two copies of it via the macro),
 * so the identity path pays nothing for the map's existence
 * and both paths run identical per-symbol arithmetic on the
 * mapped context. */
/* One symbol step on lane state XVAR (v0.22). The loop below
 * unrolls four symbols at a time with the four lane states in
 * locals: the steps still run in strict reverse symbol order
 * (so the renorm byte emission order, and hence the stream,
 * is unchanged), but the four independent lane chains -- fc
 * load, reciprocal multiply, renorm test -- can overlap in
 * the CPU instead of serialising through x[i & 3] array
 * accesses. The tail (n % 4 symbols, processed first in
 * reverse order) uses the array form. */
#define RANS4_STEP(IDX, XVAR, CTX_OF_PK)                           \
    do {                                                           \
        uint32_t pk = packed_syms[IDX];                            \
        uint32_t packed_fc =                                       \
            fc[((CTX_OF_PK) << fc_shift) | (pk & 0xffffu)];             \
        uint32_t f = packed_fc & 0x1fffu;                          \
        uint32_t cc = packed_fc >> 13;                             \
        uint32_t x_max =                                           \
            ((ZVX_RANS_L >> ZVX_RANS_PROB_BITS) << 8) * f;         \
        uint32_t rem, st;                                          \
        if (f == 0)                                                \
            return 0;                                              \
        st = (XVAR);                                               \
        while (st >= x_max) {                                      \
            out[--tpos] = (uint8_t)(st & 0xffu);                   \
            st >>= 8;                                              \
        }                                                          \
        (XVAR) = ((rans_divmod_fast(st, f, &rem))                  \
                  << ZVX_RANS_PROB_BITS) +                         \
                 rem + cc;                                         \
    } while (0)

#define RANS4_LOOP(CTX_OF_PK)                                      \
    do {                                                           \
        uint32_t x0, x1, x2, x3;                                   \
        for (i = n; i > (n & ~(size_t)3);) {                       \
            i--;                                                   \
            RANS4_STEP(i, x[i & 3], CTX_OF_PK);                    \
        }                                                          \
        x0 = x[0];                                                 \
        x1 = x[1];                                                 \
        x2 = x[2];                                                 \
        x3 = x[3];                                                 \
        for (; i > 0; i -= 4) {                                    \
            RANS4_STEP(i - 1, x3, CTX_OF_PK);                      \
            RANS4_STEP(i - 2, x2, CTX_OF_PK);                      \
            RANS4_STEP(i - 3, x1, CTX_OF_PK);                      \
            RANS4_STEP(i - 4, x0, CTX_OF_PK);                      \
        }                                                          \
        x[0] = x0;                                                 \
        x[1] = x1;                                                 \
        x[2] = x2;                                                 \
        x[3] = x3;                                                 \
    } while (0)

static size_t rans_encode_ctx_packed4_core(
    const uint32_t *packed_syms, size_t n, const uint32_t *fc,
    const uint8_t *ctxmap, uint8_t *out, size_t out_cap)
{
    size_t tpos, i;
    uint32_t x[4] = { ZVX_RANS_L, ZVX_RANS_L, ZVX_RANS_L,
                      ZVX_RANS_L };
    int lane;
    const int fc_shift = 10;

    if (packed_syms == NULL || fc == NULL || out == NULL || n == 0)
        return 0;
    /* The documented contract (rans.h) is that out holds
     * 2*n + 32 bytes; enforce enough of it up front because
     * the renorm bytes are now emitted backward from the end
     * of out itself (v0.20: no tmp allocation, no second
     * buffer -- one memmove at the end instead of a malloc
     * plus a memcpy). At most 2 renorm bytes per symbol (the
     * state is < 2^31 and x_max >= 2^19, so two shifts always
     * bring it under x_max), so 16 + 2*n bytes always suffice
     * and the backward writes stay inside out. On failure
     * (zero frequency) out may hold partial renorm bytes in
     * its tail; callers must not read it, as before. */
    if (out_cap < 2 * n + 16)
        return 0;
    pthread_once(&rans_inv_once, rans_inv_init);
    tpos = out_cap;

    /* Four interleaved lanes (symbol i uses lane i & 3), one
     * shared backward renorm buffer. Processing in reverse
     * global order means the emission sequence is, per symbol
     * from last to first, that symbol's renorm bytes low-first;
     * stored reversed (the backward buffer), the stream is per
     * symbol from first to last its renorm bytes in the order
     * the decoder shifts them in -- exactly as the single-state
     * stream, just with the state chosen by lane. Each lane's
     * subsequence is an ordinary rANS stream starting and
     * ending at ZVX_RANS_L, so a lane with no symbols (n < 4)
     * simply stores ZVX_RANS_L. Same per-symbol arithmetic and
     * caller guarantees as zvx_rans_encode_ctx_packed. */
    if (ctxmap != NULL) {
        RANS4_LOOP((uint32_t)ctxmap[pk >> 16]);
    } else {
        RANS4_LOOP(pk >> 16);
    }

    memmove(out + 16, out + tpos, out_cap - tpos);
    for (lane = 0; lane < 4; lane++)
        write_u32le(out + 4 * lane, x[lane]);
    return 16 + (out_cap - tpos);
}


size_t zvx_rans_encode_ctx_packed4(const uint32_t *packed_syms,
                                   size_t n, const uint32_t *fc,
                                   uint8_t *out, size_t out_cap)
{
    return rans_encode_ctx_packed4_core(packed_syms, n, fc, NULL,
                                        out, out_cap);
}

size_t zvx_rans_encode_ctx_packed4_map(const uint32_t *packed_syms,
                                       size_t n, const uint32_t *fc,
                                       const uint8_t *ctxmap,
                                       uint8_t *out, size_t out_cap)
{
    return rans_encode_ctx_packed4_core(packed_syms, n, fc, ctxmap,
                                        out, out_cap);
}

/* Stride variant (v0.26, codec13 new entropy mode): fc rows
 * are 1 << fc_shift entries instead of the padded 1024, so
 * the small-alphabet streams (binary flag/sign, 9-symbol
 * magnitude) keep compact, cache-resident fc tables. Same
 * stream layout and per-symbol arithmetic; n == 0 is
 * rejected as in the core (callers write the empty 16-byte
 * header themselves). */
size_t zvx_rans_encode_ctx_packed4_stride(
    const uint32_t *packed_syms, size_t n, const uint32_t *fc,
    int fc_shift, uint8_t *out, size_t out_cap)
{
    size_t tpos, i;
    uint32_t x[4] = { ZVX_RANS_L, ZVX_RANS_L, ZVX_RANS_L,
                      ZVX_RANS_L };
    int lane;

    if (packed_syms == NULL || fc == NULL || out == NULL ||
        n == 0 || fc_shift < 0 || fc_shift > 10)
        return 0;
    if (out_cap < 2 * n + 16)
        return 0;
    pthread_once(&rans_inv_once, rans_inv_init);
    tpos = out_cap;
    RANS4_LOOP(pk >> 16);
    memmove(out + 16, out + tpos, out_cap - tpos);
    for (lane = 0; lane < 4; lane++)
        write_u32le(out + 4 * lane, x[lane]);
    return 16 + (out_cap - tpos);
}

#undef RANS4_LOOP
#undef RANS4_STEP

/* Lane-count variant (see rans.h): the generic reverse loop
 * with the lane chosen by i & (lanes - 1); used for the
 * 1/2-lane small-tile streams, where the unrolled packed4
 * loop's ILP does not matter. Same renorm emission order
 * (shared backward buffer), so the stream is exactly the
 * packed4 layout with fewer header states. */
size_t zvx_rans_encode_ctx_packed_lanes(
    const uint32_t *packed_syms, size_t n, const uint32_t *fc,
    const uint8_t *ctxmap, int fc_shift, int lanes,
    uint8_t *out, size_t out_cap)
{
    size_t tpos, i;
    uint32_t x[4] = { ZVX_RANS_L, ZVX_RANS_L, ZVX_RANS_L,
                      ZVX_RANS_L };
    int lane;
    size_t hdr;

    if (packed_syms == NULL || fc == NULL || out == NULL ||
        n == 0 || fc_shift < 0 || fc_shift > 10 ||
        (lanes != 1 && lanes != 2 && lanes != 4))
        return 0;
    if (out_cap < 2 * n + 16)
        return 0;
    pthread_once(&rans_inv_once, rans_inv_init);
    tpos = out_cap;
    hdr = (size_t)lanes * 4;
    for (i = n; i-- > 0;) {
        uint32_t pk = packed_syms[i];
        uint32_t ctx = ctxmap != NULL
                           ? (uint32_t)ctxmap[pk >> 16]
                           : pk >> 16;
        uint32_t packed_fc =
            fc[(ctx << fc_shift) | (pk & 0xffffu)];
        uint32_t f = packed_fc & 0x1fffu;
        uint32_t cc = packed_fc >> 13;
        uint32_t x_max =
            ((ZVX_RANS_L >> ZVX_RANS_PROB_BITS) << 8) * f;
        uint32_t rem, st;
        int li = (int)(i & (size_t)(lanes - 1));
        if (f == 0)
            return 0;
        st = x[li];
        while (st >= x_max) {
            out[--tpos] = (uint8_t)(st & 0xffu);
            st >>= 8;
        }
        x[li] = (rans_divmod_fast(st, f, &rem)
                 << ZVX_RANS_PROB_BITS) +
                rem + cc;
    }
    memmove(out + hdr, out + tpos, out_cap - tpos);
    for (lane = 0; lane < lanes; lane++)
        write_u32le(out + 4 * lane, x[lane]);
    return hdr + (out_cap - tpos);
}

int zvx_rans_decoder_init(zvx_rans_decoder *d, const uint8_t *data,
                          size_t len)
{
    if (d == NULL || data == NULL || len < 4)
        return -1;
    d->x = read_u32le(data);
    if (d->x < ZVX_RANS_L || d->x >= (1u << 31))
        return -1;
    d->ptr = data + 4;
    d->end = data + len;
    return 0;
}

int zvx_rans_decode_one(zvx_rans_decoder *d, const uint16_t *freq,
                        const uint16_t *cum,
                        const uint32_t *slot_table, uint32_t *sym)
{
    uint32_t slot, s, f, c;

    if (d == NULL || freq == NULL || cum == NULL ||
        slot_table == NULL || sym == NULL)
        return -1;
    slot = d->x & (ZVX_RANS_PROB_SIZE - 1);
    s = slot_table[slot];
    f = freq[s];
    c = cum[s];
    if (f == 0)
        return -1;
    *sym = s;
    d->x = f * (d->x >> ZVX_RANS_PROB_BITS) + (slot - c);
    while (d->x < ZVX_RANS_L) {
        if (d->ptr >= d->end)
            return -1;
        d->x = (d->x << 8) | *d->ptr++;
    }
    if (d->x >= (1u << 31))
        return -1;
    return 0;
}

int zvx_rans_decoder_finish(const zvx_rans_decoder *d)
{
    if (d == NULL)
        return -1;
    return (d->x == ZVX_RANS_L && d->ptr == d->end) ? 0 : -1;
}
