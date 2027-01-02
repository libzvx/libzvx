/* audio.c - lossless coded audio payload (container
 * v25 payload v1, v26 payload v2, v27 payload v3,
 * v28 payload v4, v29 payload v5, v31 payload v6,
 * v33 payload v7, v34 payload v8, v35 payload v9,
 * v36 payload v10, v37 payload v11 segmented-adaptive,
 * v38 payload v12 pitch-adaptive,
 * v39 payload v13 3-tap pitch-adaptive,
 * v40 payload v14 segmented pitch-adaptive +
 * weighted coupling, v41 payload v15 pitch variants,
 * v42 payload v16 fine-gain weighted coupling,
 * v43 payload v17 FIR weighted coupling,
 * v44 payload v18 segmented FIR weighted coupling).
 * See audio.h for the format. */
#include "audio.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>
#if (defined(__x86_64__) || defined(__i386__)) && \
    (defined(__GNUC__) || defined(__clang__))
#include <cpuid.h>
#include <immintrin.h>
#define AUDIO_HAVE_AVX2_RT 1
#else
#define AUDIO_HAVE_AVX2_RT 0
#endif
#if defined(__GNUC__) || defined(__clang__)
#define AUDIO_ALWAYS_INLINE inline __attribute__((always_inline))
#define AUDIO_NOINLINE __attribute__((noinline))
#else
#define AUDIO_ALWAYS_INLINE inline
#define AUDIO_NOINLINE
#endif

#define AUDIO_MAX_NSAMPLES (64u * 1024u * 1024u)
#define AUDIO_LPC_SHIFT 12
#define AUDIO_MAX_ORDER 32
/* Rice k selection keeps costed quotients at or below
 * this. The decoder cap is far larger: segmented-Rice
 * segment costing histograms a segment in isolation, so
 * the first `order` residuals of segments after the
 * first -- coded against the previous segment's history
 * -- are not in the histogram, and a transient exactly
 * at a segment boundary can legitimately emit a quotient
 * above AUDIO_MAX_QUOTIENT when k is small (found
 * v0.61: v0.59/v0.60 level-6 payloads with a burst onset
 * at a segment boundary were rejected by their own
 * decoder). The unary run is bounded by the input
 * length, and the cap keeps (q << k), k <= 31, inside
 * uint64 and the unzigzagged residual inside int64. */
#define AUDIO_MAX_QUOTIENT 4096u
#define AUDIO_MAX_QUOTIENT_DEC (1ull << 31)

static int audio_params_valid(const zvx_audio_info *ai)
{
    return ai != NULL && ai->channels >= 1 && ai->channels <= 1024 &&
           (ai->bits_per_sample == 16 || ai->bits_per_sample == 24);
}

static AUDIO_ALWAYS_INLINE int32_t load_sample(const uint8_t *p, int bps)
{
    if (bps == 16) {
        int32_t v = (int32_t)((uint32_t)p[0] | ((uint32_t)p[1] << 8));
        return v >= 32768 ? v - 65536 : v;
    }
    {
        int32_t v = (int32_t)((uint32_t)p[0] | ((uint32_t)p[1] << 8) |
                              ((uint32_t)p[2] << 16));
        return v >= 8388608 ? v - 16777216 : v;
    }
}

static AUDIO_ALWAYS_INLINE void store_sample(uint8_t *p, int bps, int32_t v)
{
    uint32_t u = (uint32_t)v;
    p[0] = (uint8_t)u;
    p[1] = (uint8_t)(u >> 8);
    if (bps == 24)
        p[2] = (uint8_t)(u >> 16);
}

static AUDIO_ALWAYS_INLINE uint64_t zigzag64(int64_t v)
{
    return v >= 0 ? (uint64_t)v * 2u : (uint64_t)(-(v + 1)) * 2u + 1u;
}

static int64_t unzigzag64(uint64_t u)
{
    return (u & 1u) ? -(int64_t)((u >> 1) + 1u) : (int64_t)(u >> 1);
}

/* floor(sum / 4096) for possibly negative sum. */
static AUDIO_ALWAYS_INLINE int64_t floor_shift(int64_t v, int shift)
{
    return v >= 0 ? v >> shift
                  : -(((-v) + ((1ll << shift) - 1)) >> shift);
}

static AUDIO_ALWAYS_INLINE int64_t predict_r(const int32_t *x, size_t i, int type,
                         const int16_t *coef, int order, int shift,
                         int round_lpc)
{
    switch (type) {
    case 0:
        return 0;
    case 1:
        return x[i - 1];
    case 2:
        return 2 * (int64_t)x[i - 1] - x[i - 2];
    case 3:
        return 3 * (int64_t)x[i - 1] - 3 * (int64_t)x[i - 2] +
               x[i - 3];
    default: { /* LPC */
        /* Four partial sums: integer addition is exact and
         * associative here (|sum| < 2^45), so the result is
         * identical; the split only breaks the add chain. */
        int64_t s0 = 0, s1 = 0, s2 = 0, s3 = 0, sum;
        int j = 0;
        for (; j + 4 <= order; j += 4) {
            s0 += (int64_t)coef[j] * x[i - 1 - (size_t)j];
            s1 += (int64_t)coef[j + 1] * x[i - 2 - (size_t)j];
            s2 += (int64_t)coef[j + 2] * x[i - 3 - (size_t)j];
            s3 += (int64_t)coef[j + 3] * x[i - 4 - (size_t)j];
        }
        sum = (s0 + s1) + (s2 + s3);
        for (; j < order; j++)
            sum += (int64_t)coef[j] * x[i - 1 - (size_t)j];
        if (round_lpc && shift > 0)
            sum += 1ll << (shift - 1);
        return floor_shift(sum, shift);
    }
    }
}

/* Unrounded and rounded LPC predictions from one sum
 * (fixed predictors: both are the same). Exactly
 * predict_r(...,0) and predict_r(...,1). */
static AUDIO_ALWAYS_INLINE int64_t predict_both(
    const int32_t *x, size_t i, int type, const int16_t *coef,
    int order, int shift, int64_t *rounded_out)
{
    if (type < 4) {
        int64_t v = predict_r(x, i, type, coef, order, shift, 0);
        *rounded_out = v;
        return v;
    }
    {
        int64_t s0 = 0, s1 = 0, s2 = 0, s3 = 0, sum;
        int j = 0;
        for (; j + 4 <= order; j += 4) {
            s0 += (int64_t)coef[j] * x[i - 1 - (size_t)j];
            s1 += (int64_t)coef[j + 1] * x[i - 2 - (size_t)j];
            s2 += (int64_t)coef[j + 2] * x[i - 3 - (size_t)j];
            s3 += (int64_t)coef[j + 3] * x[i - 4 - (size_t)j];
        }
        sum = (s0 + s1) + (s2 + s3);
        for (; j < order; j++)
            sum += (int64_t)coef[j] * x[i - 1 - (size_t)j];
        *rounded_out = floor_shift(
            shift > 0 ? sum + (1ll << (shift - 1)) : sum, shift);
        return floor_shift(sum, shift);
    }
}

static int64_t predict(const int32_t *x, size_t i, int type,
                       const int16_t *coef, int order, int shift)
{
    return predict_r(x, i, type, coef, order, shift, 0);
}

/* ---- Exact fast costing (v0.48, encode speed only) ----
 *
 * The v0.47 encoder re-costed every candidate for every
 * (coupling, partition order) pair: Hann window + autocorrelation
 * + Levinson-Durbin + residuals + a Rice scan per k, up to
 * 8 times per channel. None of that depends on the partition
 * order, so this version computes, per (coupling, channel):
 *   - the LPC analysis once (one Hann window, one autocorrelation
 *     to lag 32, one Levinson-Durbin run whose intermediate
 *     solutions are exactly the lower-order solutions),
 *   - each candidate's residuals once, folded straight into
 *     bit-count histograms of the finest partition segments,
 *     from which the exact Rice bit count for every k and
 *     every coarser partition order follows in integer
 *     arithmetic.
 * Candidate order, strict-< tie-breaking, the quotient cap and
 * all header/bit accounting are unchanged, so the output is
 * byte-identical to v0.47 for every input. */

typedef struct {
    int type; /* 0..5 */
    int order;
    int16_t coef[AUDIO_MAX_ORDER];
    int k;              /* partition order 0 */
    int shift;          /* LPC coefficient shift */
    int part_k[8];      /* partition order > 0 */
    int entropy;        /* 0 = Rice partitions, 1 = context Rice */
    int ctx_k[4];       /* entropy 1: Rice k per context */
    uint64_t bits;      /* bitstream bits (warmup + residuals) */
    size_t header_bytes;
} chan_choice;

/* Adaptive-trial predictor candidate. Wider than
 * chan_choice: mode 4 also trials long LPC (type 6,
 * order up to 64) from extra analyses. */
#define AUDIO_MAX_ORDER4 64
typedef struct {
    int type; /* 0..6 (6 = long LPC, mode 4 only) */
    int order;
    int shift;
    int16_t coef[AUDIO_MAX_ORDER4];
} adapt_cand;

/* Rice costing summary of one residual segment: cnt[j] counts
 * the zigzag values with bit j set. With S(k) = sum(zz >> k),
 * S(0) = sum(cnt[j] << j) and S(k+1) = (S(k) - cnt[k]) / 2
 * exactly, so every k is costed in O(1) after one pass.
 * Residuals are bounded: |x| <= 2^24-1 (side channel), LPC
 * prediction |sum| < 2^44 at shift >= 11 gives |pred| <= 2^33,
 * hence zz < 2^35 and S(0) <= n * 2^35 < 2^61 for
 * n <= AUDIO_MAX_NSAMPLES. Counts fit uint32 (n < 2^32). */
#define SEG_CNT_BITS 40
typedef struct {
    uint32_t cnt[SEG_CNT_BITS];
    uint64_t maxzz;
    size_t n;
    int nbits; /* bit length of maxzz */
} seg_hist;

static AUDIO_ALWAYS_INLINE int ctz64(uint64_t v)
{
#if defined(__GNUC__) || defined(__clang__)
    return __builtin_ctzll((unsigned long long)v);
#else
    int j = 0;
    while ((v & 1u) == 0) {
        v >>= 1;
        j++;
    }
    return j;
#endif
}

static AUDIO_ALWAYS_INLINE int bitlen64(uint64_t v)
{
#if defined(__GNUC__) || defined(__clang__)
    return v ? 64 - __builtin_clzll((unsigned long long)v) : 0;
#else
    int b = 0;
    while (v != 0) {
        b++;
        v >>= 1;
    }
    return b;
#endif
}

static AUDIO_ALWAYS_INLINE void seg_hist_init(seg_hist *h, size_t n)
{
    memset(h, 0, sizeof(*h));
    h->n = n;
}

#if AUDIO_HAVE_AVX2_RT
/* Packed PDEP histograms (v0.102, encode speed only).
 * hist_add1/hist_add2 add each zz bit into cnt[j] with
 * up to 16 memory RMWs per histogram; the _hp clones of
 * the histogram loops below (fixed_hist, fixed_hist_prune,
 * lpc_hist_avx2, lpc_hist_avx2_prune) instead accumulate
 * four 16-bit counters per 64-bit word with PDEP (bit j
 * of zz deposited at field j%4 of word j/4) and flush
 * the packed words into cnt[] once per 256-residual
 * block (a block adds at most 256 to any counter, far
 * below the 16-bit field limit). Counts, maxzz, excess,
 * context chains and every prune decision are identical,
 * so output is byte-identical at every level. Needs BMI2
 * at runtime; other CPUs keep the v0.101 path. AMD Zen1/
 * Zen2 (family 0x17) also keep the v0.101 path: PDEP is
 * microcoded there and would regress encode.
 * ZVX_V102_HISTPACK=0 disables it. */
static int v102_histpack(void)
{
    static _Thread_local int tog = -1;
    if (tog < 0) {
        const char *e = getenv("ZVX_V102_HISTPACK");
        tog = !(e != NULL && e[0] == '0') &&
              __builtin_cpu_supports("bmi2");
        if (tog) {
            unsigned int eax, ebx, ecx, edx;
            if (__get_cpuid(0, &eax, &ebx, &ecx, &edx) &&
                ebx == 0x68747541u && edx == 0x69746e65u &&
                ecx == 0x444d4163u && eax >= 1 &&
                __get_cpuid(1, &eax, &ebx, &ecx, &edx)) {
                unsigned int fam = (eax >> 8) & 0xfu;
                if (fam == 0xfu)
                    fam += (eax >> 20) & 0xffu;
                if (fam == 0x17u)
                    tog = 0;
            }
        }
    }
    return tog;
}
typedef struct {
    uint64_t w[9]; /* counters 4w..4w+3 in 16-bit fields */
    uint64_t maxzz;
} histpack;
static AUDIO_ALWAYS_INLINE __attribute__((target("bmi2"))) void
histpack_add(histpack *p, uint64_t zz)
{
    if (zz > p->maxzz)
        p->maxzz = zz;
    p->w[0] += _pdep_u64(zz, 0x0001000100010001ull);
    if (zz >= 16) {
        p->w[1] += _pdep_u64(zz >> 4, 0x0001000100010001ull);
        if (zz >= 256) {
            p->w[2] += _pdep_u64(zz >> 8, 0x0001000100010001ull);
            p->w[3] += _pdep_u64(zz >> 12, 0x0001000100010001ull);
            if (zz >= 65536) {
                int w;
                for (w = 4; w < 9; w++)
                    p->w[w] += _pdep_u64(
                        zz >> (4 * w), 0x0001000100010001ull);
            }
        }
    }
}
/* Merge packed counters into h and reset. Callers flush
 * at least every 65535 adds (the 16-bit field limit);
 * the loops below flush every 256 residuals. */
static AUDIO_ALWAYS_INLINE void histpack_flush(histpack *p,
                                               seg_hist *h)
{
    int words = (bitlen64(p->maxzz) + 3) / 4;
    int w, f;
    if (p->maxzz > h->maxzz)
        h->maxzz = p->maxzz;
    for (w = 0; w < words; w++) {
        uint64_t pw = p->w[w];
        for (f = 0; f < 4; f++)
            h->cnt[4 * w + f] +=
                (uint32_t)(pw >> (16 * f)) & 0xffffu;
    }
    memset(p, 0, sizeof(*p));
}
#endif

/* Add zz to a segment histogram and a context histogram in
 * one set-bit pass (the two histograms always receive the
 * same residual). Counts are identical to two seg_hist_add
 * calls. */
/* Branchless histogram adds (v0.98, encode speed only):
 * for v < 2^16 the per-bit counts are added unrolled
 * instead of walking set bits with ctz; the counts (and
 * maxzz, and hist_add1's bitlen return) are identical.
 * ZVX_V098_HIST=0 restores the set-bit loop (A/B toggle;
 * read once per thread). */
static int v098_hist(void)
{
    static _Thread_local int tog = -1;
    if (tog < 0) {
        const char *e = getenv("ZVX_V098_HIST");
        tog = !(e != NULL && e[0] == '0');
    }
    return tog;
}

/* v0.99 speed recovery toggles (encode speed only, each
 * restores the v0.98 path when set to 0; read once per
 * thread): pc<7 flag/sign parent sharing in the fused
 * costing walks, unrolled pitch proxy walks, and the
 * pending==0 fast emit in ae_bit. */
static int v099_parshare7(void)
{
    static _Thread_local int tog = -1;
    if (tog < 0) {
        const char *e = getenv("ZVX_V099_PARSHARE7");
        tog = !(e != NULL && e[0] == '0');
    }
    return tog;
}

/* Shared contexts in fused costing (v0.101, encode speed
 * only). In a pc7 + pc11 pair (modes 4+7 or 5+6, and
 * the quad walk's 4+7 / 5+6 halves) a residual with
 * pc < 7 has pc_hi == pc_lo, and every context row it
 * visits (flag/sign/class/lower rows pc < 7) is visited
 * by the two modes on exactly the same residuals: row
 * r < 7 is entered iff the previous residual's bitlen
 * was r, under either cap. Initial values match on
 * those rows (flag_init / flag_init5 by pc, class init
 * by position, 2048 elsewhere), the parent probability
 * pp is already shared (v0.99), the mix is the same
 * within each pair ((4p+pp)/5 for 4/7, adapt5_mix for
 * 5/6; the pc2 features agree too: pc2 >= 3, pc2 >= 2
 * and the class trend pc2 vs pc are cap-independent
 * when pc < 7), and the update rule is the same, so
 * the two modes' states on rows pc < 7 are identical
 * at every such residual and the ideal-length term is
 * the same. The walk therefore steps the low mode's
 * state once and adds the term to both accumulators;
 * the high mode's rows pc < 7 are never read. The
 * shared state is stepped whenever either mode of the
 * pair is live (a dead mode never revives, and rows
 * pc >= 7 do not touch rows pc < 7), so aborts do not
 * disturb the invariant. Every returned interval,
 * result code and resid4 fill is identical, so output
 * is byte-identical at every level. Only the v098
 * (register-accumulator) clones take this path.
 * ZVX_V101_CTXSHARE=0 disables it (A/B toggle). */
static int v101_ctxshare(void)
{
    static _Thread_local int tog = -1;
    if (tog < 0) {
        const char *e = getenv("ZVX_V101_CTXSHARE");
        tog = !(e != NULL && e[0] == '0');
    }
    return tog;
}
/* Single-add shared accumulators in fused costing
 * (v0.105, encode speed only): in a ctxsh pair walk the
 * shared ideal-length term was added to both mode
 * accumulators (two 64-bit adds and two live branches
 * per coded bit). The walk now adds it once to the low
 * mode's accumulator and keeps diff = accb - acca,
 * updated only on non-shared bits (where the modes step
 * separately); accb is materialised as acca + diff at
 * the 32-residual abort checks and at the end, the only
 * places it is read. The invariant holds while mode B
 * is live (a dead mode's accumulator is never read
 * again); when mode A is dead its accumulator keeps
 * absorbing the shared terms so the invariant survives.
 * The quad walk does the same for its 4+7 and 5+6
 * halves. Every accumulator value at every read is
 * identical, so intervals and output are byte-identical.
 * ZVX_V105_ACCDIFF=0 restores the two-add form. */
static int v105_accdiff(void)
{
    static _Thread_local int tog = -1;
    if (tog < 0) {
        const char *e = getenv("ZVX_V105_ACCDIFF");
        tog = !(e != NULL && e[0] == '0');
    }
    return tog;
}
/* Compile-time-specialised fused costing clones and
 * per-mode encode/cost loop functions (v0.103, encode
 * speed only). The pair/quad/segmented-pair costing
 * walks branch per coded bit on the sharing flags
 * (share/share_fs/share7/share7ctx), which are fixed
 * for the whole walk by the v0.96/v0.99/v0.101 toggles;
 * the _fast clones instantiate the same macros with
 * those flags as compile-time constants, so the dead
 * sharing paths and their branches are gone. The
 * dispatchers take a _fast clone exactly when the
 * runtime flags would have selected the same sharing
 * form in the _new walk, so every interval, result
 * code and resid4 fill is identical. Likewise
 * encode_channel_adaptive and cost_channel_adaptive
 * each contained all six ADAPT_LOOP mode expansions in
 * one ~93 KB function; the per-mode loop functions
 * below run the identical macro body with its own
 * register allocation. Output is byte-identical at
 * every level. ZVX_V103_SHARECLONE=0 disables the
 * clones, ZVX_V103_LOOPSPLIT=0 restores the combined
 * encode/cost functions (A/B toggles). */
static int v103_shareclone(void)
{
    static _Thread_local int tog = -1;
    if (tog < 0) {
        const char *e = getenv("ZVX_V103_SHARECLONE");
        tog = !(e != NULL && e[0] == '0');
    }
    return tog;
}
static int v103_loopsplit(void)
{
    static _Thread_local int tog = -1;
    if (tog < 0) {
        const char *e = getenv("ZVX_V103_LOOPSPLIT");
        tog = !(e != NULL && e[0] == '0');
    }
    return tog;
}
static int v099_pitchwalk(void)
{
    static _Thread_local int tog = -1;
    if (tog < 0) {
        const char *e = getenv("ZVX_V099_PITCHWALK");
        tog = !(e != NULL && e[0] == '0');
    }
    return tog;
}
static int v099_aeemit(void)
{
    static _Thread_local int tog = -1;
    if (tog < 0) {
        const char *e = getenv("ZVX_V099_AEEMIT");
        tog = !(e != NULL && e[0] == '0');
    }
    return tog;
}

static AUDIO_ALWAYS_INLINE void hist_add2(seg_hist *h, seg_hist *ch, uint64_t v)
{
    if (v > h->maxzz)
        h->maxzz = v;
    if (v > ch->maxzz)
        ch->maxzz = v;
    if (v < 65536 && v098_hist()) {
        int j, nj = v < 256 ? 8 : 16;
        for (j = 0; j < nj; j++) {
            uint32_t b = (uint32_t)((v >> j) & 1u);
            h->cnt[j] += b;
            ch->cnt[j] += b;
        }
        return;
    }
    while (v != 0) {
        int j = ctz64(v);
        h->cnt[j]++;
        ch->cnt[j]++;
        v &= v - 1;
    }
}

/* Single-histogram variant for segment costing, where the
 * context histograms are never read (allow_ctx = 0).
 * Returns bitlen(v); the counts added are exactly the
 * seg[0] counts hist_add2 would add. */
static AUDIO_ALWAYS_INLINE int hist_add1(seg_hist *h, uint64_t v)
{
    int bl = 0;
    if (v > h->maxzz)
        h->maxzz = v;
    if (v < 8) {
        h->cnt[0] += (uint32_t)(v & 1u);
        h->cnt[1] += (uint32_t)((v >> 1) & 1u);
        h->cnt[2] += (uint32_t)((v >> 2) & 1u);
        return v < 2 ? (int)v : v < 4 ? 2 : 3;
    }
    if (v < 65536 && v098_hist()) {
        int j, nj = v < 256 ? 8 : 16;
        for (j = 0; j < nj; j++)
            h->cnt[j] += (uint32_t)((v >> j) & 1u);
        return bitlen64(v);
    }
    while (v != 0) {
        int j = ctz64(v);
        h->cnt[j]++;
        bl = j + 1;
        v &= v - 1;
    }
    return bl;
}

static AUDIO_ALWAYS_INLINE void seg_hist_finish(seg_hist *h)
{
    h->nbits = bitlen64(h->maxzz);
}

/* Context Rice (payload v2, entropy mode 1): the Rice
 * parameter for a residual is chosen by the magnitude class
 * of the previous zigzag residual in the same channel:
 * ctx = min(bitlen(prev_zz) / 2, 3), with bitlen(0) = 0 and
 * prev_zz = 0 before the first residual. Four ks are stored
 * as nibbles. Scouted v0.49: -3 to -4% on sine/speech/music/
 * quiet/transient vs partitioned Rice on the same residuals;
 * escape Rice and adaptive-k measured worse, rejected. */
static AUDIO_ALWAYS_INLINE int ctx_of(uint64_t prev_zz)
{
#if defined(__GNUC__) || defined(__clang__)
    int b = prev_zz ? 64 - __builtin_clzll(
                               (unsigned long long)prev_zz)
                     : 0;
#else
    int b = 0;
    while (prev_zz != 0) {
        b++;
        prev_zz >>= 1;
    }
#endif
    b >>= 1;
    return b > 3 ? 3 : b;
}

/* Exact equivalent of scanning rice_bits() for k = 0..max_k:
 * smallest k wins ties; k is invalid when some quotient would
 * exceed AUDIO_MAX_QUOTIENT (iff maxzz >> k does); all invalid
 * gives bits = UINT64_MAX and k = 0. */
static int best_k_hist(const seg_hist *h, int max_k,
                       uint64_t *bits_out)
{
    uint64_t s = 0, best = UINT64_MAX;
    int j, k, bk = 0;
    for (j = h->nbits - 1; j >= 0; j--)
        s = (s << 1) + h->cnt[j];
    for (k = 0; k <= max_k; k++) {
        if ((h->maxzz >> k) <= AUDIO_MAX_QUOTIENT) {
            uint64_t b = s + (uint64_t)h->n * (uint64_t)(1 + k);
            if (b < best) {
                best = b;
                bk = k;
            }
        }
        s = (s - h->cnt[k]) >> 1;
    }
    *bits_out = best;
    return bk;
}

/* LPC solutions for all candidate orders from one analysis.
 * valid[oi] mirrors the v0.47 per-order lpc_coefs() success
 * before coefficient quantization: n > order, r[0] != 0, and
 * Levinson-Durbin error stays positive through that order. */
static const int lpc_orders[6] = { 4, 8, 12, 16, 24, 32 };
static const int lpc_shifts[3] = { 11, 13, 15 };

typedef struct {
    int valid[6];
    double a[6][AUDIO_MAX_ORDER];
} lpc_all;

/* Hann window cache bound: above this many samples the window
 * is recomputed per channel instead of cached (identical
 * values either way; bounds extra memory to 32 MiB). */
#define AUDIO_WIN_CACHE_MAX (4u * 1024u * 1024u)

typedef struct {
    double *xw;  /* n doubles, allocated on first LPC use */
    double *win; /* cached Hann window, or NULL */
    int win_tried;
    /* Level 4: Hann autocorrelation to lag 64 from the last
     * lpc_analyze, for gen_extra_candidates (which would
     * otherwise recompute the Hann windowed signal and
     * lags 0..64). hann_r_valid only when the caller has
     * matched it to the channel stream being costed. */
    double hann_r[65];
    int hann_r_valid;
    int want_hann64;
} audio_ws;

static void lpc_analyze(const int32_t *x, size_t n, double *xw,
                        const double *win, lpc_all *out,
                        double *hann_r64)
{
    double r[AUDIO_MAX_ORDER4 + 1];
    int max_lag;
    double a[AUDIO_MAX_ORDER], a_prev[AUDIO_MAX_ORDER];
    int max_order = 0, i, j, oi;
    size_t t;
    memset(out, 0, sizeof(*out));
    for (oi = 0; oi < 6; oi++)
        if (n > (size_t)lpc_orders[oi])
            max_order = lpc_orders[oi];
    if (max_order == 0)
        return;
    max_lag = hann_r64 != NULL ? AUDIO_MAX_ORDER4 : max_order;
    if (win != NULL) {
        for (t = 0; t < n; t++)
            xw[t] = (double)x[t] * win[t];
    } else {
        for (t = 0; t < n; t++) {
            double w = 0.5 - 0.5 * cos(6.283185307179586 *
                                       (double)t /
                                       (double)(n - 1));
            xw[t] = (double)x[t] * w;
        }
    }
    /* Autocorrelation with lags interleaved: each r[i] still
     * accumulates xw[t] * xw[t-i] for t = i..n-1 in ascending
     * order, exactly as the per-order v0.47 loops did, so
     * every lag is bit-identical; interleaving only exposes
     * independent addition chains. */
    for (i = 0; i <= max_lag; i++)
        r[i] = 0;
    for (t = 0; t < n && t < (size_t)max_lag; t++) {
        double xt = xw[t];
        for (i = 0; i <= (int)t; i++)
            r[i] += xt * xw[t - (size_t)i];
    }
    for (; t < n; t++) {
        double xt = xw[t];
        for (i = 0; i <= max_lag; i++)
            r[i] += xt * xw[t - (size_t)i];
    }
    if (hann_r64 != NULL)
        memcpy(hann_r64, r, 65 * sizeof(double));
    if (r[0] == 0)
        return;
    {
        double err = r[0];
        for (i = 0; i < max_order; i++) {
            double acc = r[i + 1], lambda;
            for (j = 0; j < i; j++)
                acc -= a[j] * r[i - j];
            lambda = acc / err;
            a_prev[i] = lambda;
            for (j = 0; j < i; j++)
                a_prev[j] = a[j] - lambda * a[i - 1 - j];
            memcpy(a, a_prev, (size_t)(i + 1) * sizeof(double));
            /* The order-(i+1) solution is final here; the
             * v0.47 run for that order stops with exactly
             * these coefficients. */
            for (oi = 0; oi < 6; oi++)
                if (lpc_orders[oi] == i + 1) {
                    memcpy(out->a[oi], a,
                           (size_t)(i + 1) * sizeof(double));
                    out->valid[oi] = 1;
                }
            err *= 1.0 - lambda * lambda;
            if (err <= 0) {
                /* v0.47 fails every order whose loop reaches
                 * this step, i.e. every order > i. */
                for (oi = 0; oi < 6; oi++)
                    if (lpc_orders[oi] > i)
                        out->valid[oi] = 0;
                break;
            }
        }
    }
}

/* Quantize one order's coefficients at one shift; identical
 * rounding and int16 range check to v0.47. Returns 0 on
 * success. */
static int lpc_quantize(const lpc_all *la, int oi, int shift,
                        int16_t *coef_out)
{
    int i, order = lpc_orders[oi];
    if (!la->valid[oi])
        return -1;
    for (i = 0; i < order; i++) {
        double q = la->a[oi][i] * (double)(1 << shift);
        long v = q >= 0 ? (long)(q + 0.5) : -(long)(-q + 0.5);
        if (v < -32768 || v > 32767)
            return -1;
        coef_out[i] = (int16_t)v;
    }
    return 0;
}

/* Segment boundaries of the finest partition (nseg segments
 * over rn residuals); every coarser partition is a union of
 * consecutive finest segments because the rn*part/npart
 * boundaries coincide. */
static size_t seg_start(size_t rn, int s, int nseg)
{
    return rn * (size_t)s / (size_t)nseg;
}

/* Fold one fixed-predictor candidate's residuals into the
 * finest-segment histograms seg[0..nseg) and the context
 * histograms ctx[0..4). Residuals are the same values
 * predict() produces sample by sample, in raster order, so
 * the previous-residual context chain is exact. */
#if AUDIO_HAVE_AVX2_RT
static void fixed_hist_hp(const int32_t *x, size_t n, int type,
                          int nseg, seg_hist *seg,
                          seg_hist ctx[4]);
static int fixed_hist_prune_hp(const int32_t *x, size_t n,
                               int type, int nseg,
                               seg_hist *seg,
                               uint64_t excess_limit,
                               uint64_t hist_limit);
#endif
static void fixed_hist(const int32_t *x, size_t n, int type,
                       int nseg, seg_hist *seg, seg_hist ctx[4])
{
    size_t rn = n - (size_t)type;
#if AUDIO_HAVE_AVX2_RT
    if (v102_histpack()) {
        fixed_hist_hp(x, n, type, nseg, seg, ctx);
        return;
    }
#endif
    int prev_ctx = 0; /* ctx_of(0) */
    int s, c;
    for (c = 0; c < 4; c++)
        seg_hist_init(&ctx[c], 0);
    for (s = 0; s < nseg; s++) {
        size_t i, start = seg_start(rn, s, nseg);
        size_t end = seg_start(rn, s + 1, nseg);
        seg_hist *h = &seg[s];
        seg_hist_init(h, end - start);
        for (i = start; i < end; i++) {
            uint64_t zz;
            switch (type) {
            case 0:
                zz = zigzag64(x[i]);
                break;
            case 1:
                zz = zigzag64((int64_t)x[i + 1] - x[i]);
                break;
            case 2:
                zz = zigzag64((int64_t)x[i + 2] -
                              2 * (int64_t)x[i + 1] + x[i]);
                break;
            default: /* 3 */
                zz = zigzag64((int64_t)x[i + 3] -
                              3 * (int64_t)x[i + 2] +
                              3 * (int64_t)x[i + 1] - x[i]);
                break;
            }
            hist_add2(h, &ctx[prev_ctx], zz);
            ctx[prev_ctx].n++;
            prev_ctx = bitlen64(zz) >> 1;
            if (prev_ctx > 3)
                prev_ctx = 3;
        }
        seg_hist_finish(h);
    }
    for (c = 0; c < 4; c++)
        seg_hist_finish(&ctx[c]);
}

/* Minimum Rice bit count of a histogram over all k >= 0:
 * min_k S(k) + n * (1 + k), S(k) = sum(zz >> k). A lower
 * bound on what these residuals cost under any partition
 * assignment, since each finest segment's residuals share
 * their partition's k. */
static uint64_t hist_min_bits(const seg_hist *h)
{
    uint64_t s = 0, best = UINT64_MAX;
    int j, k;
    for (j = h->nbits - 1; j >= 0; j--)
        s = (s << 1) + h->cnt[j];
    for (k = 0; k < SEG_CNT_BITS; k++) {
        uint64_t b = s + (uint64_t)h->n * (uint64_t)(1 + k);
        if (b < best)
            best = b;
        if (s == 0)
            break;
        s = (s - h->cnt[k]) >> 1;
    }
    return best;
}

/* Segment-costing fixed histogram with provable candidate
 * pruning (v0.60, encode speed only). A Rice-coded residual
 * zz costs (zz >> k) + 1 + k bits for some k >= 0, which is
 * at least bitlen(zz) + 1 (zz > 0) or 1 (zz = 0): the
 * minimum over k of (zz >> k) + k is bitlen(zz). So with
 * excess = sum of bitlen(zz) over the residuals, every
 * partition order's total for this candidate is at least
 * hdr_min * 8 + order * depth + rn + excess, where hdr_min
 * is the smallest possible header (partition order 0).
 * The caller passes excess_limit = threshold - that base;
 * once the partial excess reaches it the candidate provably
 * cannot beat (or tie-win against) the incumbent segment
 * pick, so histogramming stops and 1 is returned. The
 * candidate is then not scored, which cannot change the
 * pick. Context histograms are skipped entirely. A second,
 * tighter bound is checked at finest-segment boundaries:
 * completed segments contribute hist_min_bits each and the
 * remaining residuals at least 1 bit each; pruning when
 * that reaches hist_limit (= threshold - hdr_min * 8 -
 * order * depth) is likewise exact. */
static int fixed_hist_prune(const int32_t *x, size_t n, int type,
                            int nseg, seg_hist *seg,
                            uint64_t excess_limit,
                            uint64_t hist_limit)
{
    size_t rn = n - (size_t)type;
#if AUDIO_HAVE_AVX2_RT
    if (v102_histpack())
        return fixed_hist_prune_hp(x, n, type, nseg, seg,
                                   excess_limit, hist_limit);
#endif
    uint64_t excess = 0, seg_lb = 0;
    int s;
    for (s = 0; s < nseg; s++) {
        size_t i, start = seg_start(rn, s, nseg);
        size_t end = seg_start(rn, s + 1, nseg);
        seg_hist *h = &seg[s];
        seg_hist_init(h, end - start);
        for (i = start; i < end; i++) {
            uint64_t zz;
            switch (type) {
            case 0:
                zz = zigzag64(x[i]);
                break;
            case 1:
                zz = zigzag64((int64_t)x[i + 1] - x[i]);
                break;
            case 2:
                zz = zigzag64((int64_t)x[i + 2] -
                              2 * (int64_t)x[i + 1] + x[i]);
                break;
            default: /* 3 */
                zz = zigzag64((int64_t)x[i + 3] -
                              3 * (int64_t)x[i + 2] +
                              3 * (int64_t)x[i + 1] - x[i]);
                break;
            }
            excess += (uint64_t)hist_add1(h, zz);
            if ((i & 255) == 255 && excess >= excess_limit)
                return 1;
        }
        seg_hist_finish(h);
        if (excess >= excess_limit)
            return 1;
        seg_lb += hist_min_bits(h);
        if (seg_lb + (uint64_t)(rn - end) >= hist_limit)
            return 1;
    }
    return 0;
}


#if AUDIO_HAVE_AVX2_RT
/* Packed-histogram clones of fixed_hist/fixed_hist_prune
 * (see v102_histpack); residual sequence, context chain,
 * excess and prune checks at the same residuals. */
#define FIXED_ZZ(TYPE, I)                                             \
    ((TYPE) == 0   ? zigzag64(x[I])                                   \
     : (TYPE) == 1 ? zigzag64((int64_t)x[(I) + 1] - x[I])             \
     : (TYPE) == 2 ? zigzag64((int64_t)x[(I) + 2] -                   \
                              2 * (int64_t)x[(I) + 1] + x[I])         \
                   : zigzag64((int64_t)x[(I) + 3] -                   \
                              3 * (int64_t)x[(I) + 2] +               \
                              3 * (int64_t)x[(I) + 1] - x[I]))
static __attribute__((target("bmi2"))) void
fixed_hist_hp(const int32_t *x, size_t n, int type, int nseg,
              seg_hist *seg, seg_hist ctx[4])
{
    size_t rn = n - (size_t)type;
    int prev_ctx = 0;
    int s, c;
    histpack hpctx[4] = { { { 0 }, 0 } };
    for (c = 0; c < 4; c++)
        seg_hist_init(&ctx[c], 0);
    for (s = 0; s < nseg; s++) {
        size_t start = seg_start(rn, s, nseg);
        size_t end = seg_start(rn, s + 1, nseg);
        size_t bs;
        seg_hist *h = &seg[s];
        histpack hp = { { 0 }, 0 };
        seg_hist_init(h, end - start);
        for (bs = start; bs < end; bs += 256) {
            size_t be = bs + 256 < end ? bs + 256 : end;
            size_t i;
            for (i = bs; i < be; i++) {
                uint64_t zz = FIXED_ZZ(type, i);
                histpack_add(&hp, zz);
                histpack_add(&hpctx[prev_ctx], zz);
                ctx[prev_ctx].n++;
                prev_ctx = bitlen64(zz) >> 1;
                if (prev_ctx > 3)
                    prev_ctx = 3;
            }
            histpack_flush(&hp, h);
            for (c = 0; c < 4; c++)
                histpack_flush(&hpctx[c], &ctx[c]);
        }
        seg_hist_finish(h);
    }
    for (c = 0; c < 4; c++)
        seg_hist_finish(&ctx[c]);
}
static __attribute__((target("bmi2"))) int
fixed_hist_prune_hp(const int32_t *x, size_t n, int type,
                    int nseg, seg_hist *seg,
                    uint64_t excess_limit, uint64_t hist_limit)
{
    size_t rn = n - (size_t)type;
    uint64_t excess = 0, seg_lb = 0;
    int s;
    for (s = 0; s < nseg; s++) {
        size_t start = seg_start(rn, s, nseg);
        size_t end = seg_start(rn, s + 1, nseg);
        size_t bs;
        seg_hist *h = &seg[s];
        histpack hp = { { 0 }, 0 };
        seg_hist_init(h, end - start);
        for (bs = start; bs < end; bs += 256) {
            size_t be = bs + 256 < end ? bs + 256 : end;
            size_t i;
            for (i = bs; i < be; i++) {
                uint64_t zz = FIXED_ZZ(type, i);
                histpack_add(&hp, zz);
                excess += (uint64_t)bitlen64(zz);
                if ((i & 255) == 255 && excess >= excess_limit)
                    return 1;
            }
            histpack_flush(&hp, h);
        }
        seg_hist_finish(h);
        if (excess >= excess_limit)
            return 1;
        seg_lb += hist_min_bits(h);
        if (seg_lb + (uint64_t)(rn - end) >= hist_limit)
            return 1;
    }
    return 0;
}
#undef FIXED_ZZ
#endif

/* Fold the residuals of nv (1..3) shift variants of one LPC
 * order into seg[v][0..nseg) and ctx[v][0..4), sharing the
 * sample loads. */
#define LPC_HIST_BODY(NV)                                            \
    do {                                                             \
        int prev_ctx[NV] = { 0 };                                   \
        int c;                                                       \
        for (v = 0; v < NV; v++)                                     \
            for (c = 0; c < 4; c++)                                  \
                seg_hist_init(&ctx[v][c], 0);                        \
        for (s = 0; s < nseg; s++) {                                 \
            size_t i, start = seg_start(rn, s, nseg);                \
            size_t end = seg_start(rn, s + 1, nseg);                 \
            int v;                                                   \
            for (v = 0; v < NV; v++)                                 \
                seg_hist_init(&seg[v][s], end - start);              \
            for (i = start; i < end; i++) {                          \
                const int32_t *xp = x + (size_t)order + i;           \
                int64_t sum[NV] = { 0 };                             \
                int j;                                               \
                for (j = 0; j < order; j++) {                        \
                    int64_t xv = xp[-1 - j];                         \
                    for (v = 0; v < NV; v++)                         \
                        sum[v] += (int64_t)coef[v][j] * xv;          \
                }                                                    \
                for (v = 0; v < NV; v++) {                           \
                    uint64_t zz =                                    \
                        zigzag64((int64_t)*xp -                      \
                                 floor_shift(sum[v], shift[v]));     \
                    hist_add2(&seg[v][s], &ctx[v][prev_ctx[v]], zz); \
                    ctx[v][prev_ctx[v]].n++;                         \
                    prev_ctx[v] = bitlen64(zz) >> 1;                 \
                    if (prev_ctx[v] > 3)                             \
                        prev_ctx[v] = 3;                             \
                }                                                    \
            }                                                        \
            for (v = 0; v < NV; v++)                                 \
                seg_hist_finish(&seg[v][s]);                         \
        }                                                            \
        for (v = 0; v < NV; v++)                                     \
            for (c = 0; c < 4; c++)                                  \
                seg_hist_finish(&ctx[v][c]);                         \
    } while (0)

#if AUDIO_HAVE_AVX2_RT
static inline int audio_cpu_avx2_fma(void)
{
    static _Thread_local int cached = -1;
    if (cached < 0)
        cached = __builtin_cpu_supports("avx2") &&
                 __builtin_cpu_supports("fma");
    return cached;
}
static inline int audio_cpu_avx512f(void)
{
    static _Thread_local int cached = -1;
    if (cached < 0)
        cached = __builtin_cpu_supports("avx512f");
    return cached;
}



/* Register-blocked LPC prediction-sum blocks (v0.97,
 * encode speed only). sums[i] = sum_j coef[j] * xb[i - j]
 * for i in [0, bn), where xb points at the sample before
 * the first residual of the block. The per-element FMA
 * sequence (j ascending, starting from 0) is exactly the
 * one the previous memory-resident sums loops ran, and
 * every partial sum is an exact integer in double (see
 * lpc_hist_avx2 below), so every sum -- hence every
 * residual, histogram and output byte -- is identical.
 * Blocking keeps 16 accumulators in registers instead
 * of loading/storing sums[] per tap. (An AVX-512 form
 * was measured in v0.97 and was slower in situ despite
 * winning an isolated microbenchmark, so it is not
 * shipped.) The scalar tail
 * runs the same ascending-j sequence. ZVX_V097_LPCSUM=0
 * restores the previous loops (A/B toggle). */
static AUDIO_ALWAYS_INLINE __attribute__((target("avx2,fma"))) void
lpc_sums_avx2(const int32_t *xb, size_t bn,
              const int16_t *coef, int order, double *sums)
{
    size_t i = 0;
    int j;
    for (; i + 16 <= bn; i += 16) {
        __m256d a0 = _mm256_setzero_pd(), a1 = a0, a2 = a0,
                a3 = a0;
        for (j = 0; j < order; j++) {
            __m256d cd = _mm256_set1_pd((double)coef[j]);
            const int32_t *xp = xb + i - (size_t)j;
            a0 = _mm256_fmadd_pd(
                cd,
                _mm256_cvtepi32_pd(_mm_loadu_si128(
                    (const __m128i *)xp)),
                a0);
            a1 = _mm256_fmadd_pd(
                cd,
                _mm256_cvtepi32_pd(_mm_loadu_si128(
                    (const __m128i *)(xp + 4))),
                a1);
            a2 = _mm256_fmadd_pd(
                cd,
                _mm256_cvtepi32_pd(_mm_loadu_si128(
                    (const __m128i *)(xp + 8))),
                a2);
            a3 = _mm256_fmadd_pd(
                cd,
                _mm256_cvtepi32_pd(_mm_loadu_si128(
                    (const __m128i *)(xp + 12))),
                a3);
        }
        _mm256_storeu_pd(sums + i, a0);
        _mm256_storeu_pd(sums + i + 4, a1);
        _mm256_storeu_pd(sums + i + 8, a2);
        _mm256_storeu_pd(sums + i + 12, a3);
    }
    for (; i + 4 <= bn; i += 4) {
        __m256d a0 = _mm256_setzero_pd();
        for (j = 0; j < order; j++) {
            __m256d cd = _mm256_set1_pd((double)coef[j]);
            a0 = _mm256_fmadd_pd(
                cd,
                _mm256_cvtepi32_pd(_mm_loadu_si128(
                    (const __m128i *)(xb + i - (size_t)j))),
                a0);
        }
        _mm256_storeu_pd(sums + i, a0);
    }
    for (; i < bn; i++) {
        double acc = 0;
        for (j = 0; j < order; j++)
            acc += (double)coef[j] * (double)xb[(ptrdiff_t)i - j];
        sums[i] = acc;
    }
}

/* Previous memory-resident form, kept for the toggle. */
static AUDIO_ALWAYS_INLINE __attribute__((target("avx2,fma"))) void
lpc_sums_old_avx2(const int32_t *xb, size_t bn,
                  const int16_t *coef, int order, double *sums)
{
    size_t i;
    int j;
    for (i = 0; i < bn; i++)
        sums[i] = 0;
    for (j = 0; j < order; j++) {
        __m256d cd = _mm256_set1_pd((double)coef[j]);
        const int32_t *xp = xb - (size_t)j;
        i = 0;
        for (; i + 4 <= bn; i += 4)
            _mm256_storeu_pd(
                sums + i,
                _mm256_fmadd_pd(
                    cd,
                    _mm256_cvtepi32_pd(_mm_loadu_si128(
                        (const __m128i *)(xp + i))),
                    _mm256_loadu_pd(sums + i)));
        for (; i < bn; i++)
            sums[i] += (double)coef[j] * (double)xp[i];
    }
}

static AUDIO_ALWAYS_INLINE __attribute__((target("avx2,fma"))) void
lpc_sums_block(const int32_t *xb, size_t bn,
               const int16_t *coef, int order, double *sums)
{
    static _Thread_local int tog = -1;
    if (tog < 0) {
        const char *e = getenv("ZVX_V097_LPCSUM");
        tog = !(e != NULL && e[0] == '0');
    }
    if (!tog)
        lpc_sums_old_avx2(xb, bn, coef, order, sums);
    else
        lpc_sums_avx2(xb, bn, coef, order, sums);
}

/* AVX2/FMA clone of the LPC histogram below. Prediction
 * sums are accumulated in double over blocks of residuals:
 * every product coef*x is an integer below 2^39 in
 * magnitude and every partial sum an integer below 2^44,
 * so each FMA is exact and the converted int64 sum is
 * identical to the scalar integer sum. Residuals,
 * histograms and context chains are then exactly the
 * scalar ones. */
static __attribute__((target("avx2,fma"))) void
lpc_hist_avx2(const int32_t *x, size_t n, int order, int nv,
              const int16_t coef[3][AUDIO_MAX_ORDER],
              const int shift[3], int nseg, seg_hist seg[3][8],
              seg_hist ctx[3][4])
{
    size_t rn = n - (size_t)order;
    int prev_ctx[3] = { 0, 0, 0 };
    int s, v, c;
    for (v = 0; v < nv; v++)
        for (c = 0; c < 4; c++)
            seg_hist_init(&ctx[v][c], 0);
    for (s = 0; s < nseg; s++) {
        size_t start = seg_start(rn, s, nseg);
        size_t end = seg_start(rn, s + 1, nseg);
        size_t bs;
        for (v = 0; v < nv; v++)
            seg_hist_init(&seg[v][s], end - start);
        for (bs = start; bs < end; bs += 256) {
            double sums[3][256];
            size_t be = bs + 256 < end ? bs + 256 : end;
            size_t bn = be - bs, i;
            for (v = 0; v < nv; v++)
                lpc_sums_block(x + (size_t)order + bs - 1, bn,
                               coef[v], order, sums[v]);
            for (i = 0; i < bn; i++) {
                int64_t xv = x[(size_t)order + bs + i];
                for (v = 0; v < nv; v++) {
                    uint64_t zz = zigzag64(
                        xv - floor_shift((int64_t)sums[v][i],
                                         shift[v]));
                    hist_add2(&seg[v][s], &ctx[v][prev_ctx[v]],
                              zz);
                    ctx[v][prev_ctx[v]].n++;
                    prev_ctx[v] = bitlen64(zz) >> 1;
                    if (prev_ctx[v] > 3)
                        prev_ctx[v] = 3;
                }
            }
        }
        for (v = 0; v < nv; v++)
            seg_hist_finish(&seg[v][s]);
    }
    for (v = 0; v < nv; v++)
        for (c = 0; c < 4; c++)
            seg_hist_finish(&ctx[v][c]);
}

static __attribute__((target("avx2,fma,bmi2"))) void
lpc_hist_avx2_hp(const int32_t *x, size_t n, int order, int nv,
                 const int16_t coef[3][AUDIO_MAX_ORDER],
                 const int shift[3], int nseg,
                 seg_hist seg[3][8], seg_hist ctx[3][4])
{
    size_t rn = n - (size_t)order;
    int prev_ctx[3] = { 0, 0, 0 };
    int s, v, c;
    histpack hpctx[3][4] = { { { { 0 }, 0 } } };
    for (v = 0; v < nv; v++)
        for (c = 0; c < 4; c++)
            seg_hist_init(&ctx[v][c], 0);
    for (s = 0; s < nseg; s++) {
        size_t start = seg_start(rn, s, nseg);
        size_t end = seg_start(rn, s + 1, nseg);
        size_t bs;
        for (v = 0; v < nv; v++)
            seg_hist_init(&seg[v][s], end - start);
        for (bs = start; bs < end; bs += 256) {
            double sums[3][256];
            histpack hp[3] = { { { 0 }, 0 } };
            size_t be = bs + 256 < end ? bs + 256 : end;
            size_t bn = be - bs, i;
            for (v = 0; v < nv; v++)
                lpc_sums_block(x + (size_t)order + bs - 1, bn,
                               coef[v], order, sums[v]);
            for (i = 0; i < bn; i++) {
                int64_t xv = x[(size_t)order + bs + i];
                for (v = 0; v < nv; v++) {
                    uint64_t zz = zigzag64(
                        xv - floor_shift((int64_t)sums[v][i],
                                         shift[v]));
                    histpack_add(&hp[v], zz);
                    histpack_add(&hpctx[v][prev_ctx[v]], zz);
                    ctx[v][prev_ctx[v]].n++;
                    prev_ctx[v] = bitlen64(zz) >> 1;
                    if (prev_ctx[v] > 3)
                        prev_ctx[v] = 3;
                }
            }
            for (v = 0; v < nv; v++) {
                histpack_flush(&hp[v], &seg[v][s]);
                for (c = 0; c < 4; c++)
                    histpack_flush(&hpctx[v][c], &ctx[v][c]);
            }
        }
        for (v = 0; v < nv; v++)
            seg_hist_finish(&seg[v][s]);
    }
    for (v = 0; v < nv; v++)
        for (c = 0; c < 4; c++)
            seg_hist_finish(&ctx[v][c]);
}
#endif

static void lpc_hist(const int32_t *x, size_t n, int order,
                     int nv, const int16_t coef[3][AUDIO_MAX_ORDER],
                     const int shift[3], int nseg,
                     seg_hist seg[3][8], seg_hist ctx[3][4])
{
    size_t rn = n - (size_t)order;
    int s, v;
#if AUDIO_HAVE_AVX2_RT
    if (audio_cpu_avx2_fma()) {
        if (v102_histpack())
            lpc_hist_avx2_hp(x, n, order, nv, coef, shift,
                             nseg, seg, ctx);
        else
            lpc_hist_avx2(x, n, order, nv, coef, shift, nseg,
                          seg, ctx);
        return;
    }
#endif
    if (nv == 3)
        LPC_HIST_BODY(3);
    else if (nv == 2)
        LPC_HIST_BODY(2);
    else
        LPC_HIST_BODY(1);
}

/* Segment-costing LPC histogram with the same provable
 * pruning as fixed_hist_prune: per shift variant, excess
 * accumulates bitlen(zz); a variant whose excess reaches
 * its limit is dead (pruned_out[v] = 1, not scored) and
 * its remaining prediction sums are skipped. Variants with
 * excess_limit 0 start dead. Surviving variants' histograms
 * are exactly the seg histograms lpc_hist would build. */
#define LPC_HIST_BODY_PRUNE(NV)                                      \
    do {                                                             \
        uint64_t excess[NV] = { 0 };                                 \
        uint64_t seg_lb[NV] = { 0 };                                 \
        int dead[NV];                                               \
        int alive = 0;                                               \
        for (v = 0; v < NV; v++) {                                   \
            dead[v] = excess_limit[v] == 0;                          \
            alive += !dead[v];                                       \
        }                                                            \
        for (s = 0; s < nseg && alive > 0; s++) {                    \
            size_t i, start = seg_start(rn, s, nseg);                \
            size_t end = seg_start(rn, s + 1, nseg);                 \
            int v;                                                   \
            for (v = 0; v < NV; v++)                                 \
                seg_hist_init(&seg[v][s], end - start);              \
            for (i = start; i < end; i++) {                          \
                const int32_t *xp = x + (size_t)order + i;           \
                int64_t sum[NV] = { 0 };                             \
                int j;                                               \
                for (j = 0; j < order; j++) {                        \
                    int64_t xv = xp[-1 - j];                         \
                    for (v = 0; v < NV; v++)                         \
                        if (!dead[v])                                \
                            sum[v] += (int64_t)coef[v][j] * xv;      \
                }                                                    \
                for (v = 0; v < NV; v++) {                           \
                    uint64_t zz;                                     \
                    if (dead[v])                                     \
                        continue;                                    \
                    zz = zigzag64((int64_t)*xp -                     \
                                  floor_shift(sum[v], shift[v]));    \
                    excess[v] +=                                     \
                        (uint64_t)hist_add1(&seg[v][s], zz);         \
                }                                                    \
                if ((i & 255) == 255) {                              \
                    for (v = 0; v < NV; v++)                         \
                        if (!dead[v] &&                              \
                            excess[v] >= excess_limit[v]) {          \
                            dead[v] = 1;                             \
                            alive--;                                 \
                        }                                            \
                    if (alive == 0)                                  \
                        break;                                       \
                }                                                    \
            }                                                        \
            for (v = 0; v < NV; v++)                                 \
                seg_hist_finish(&seg[v][s]);                         \
            for (v = 0; v < NV; v++)                                 \
                if (!dead[v] &&                                      \
                    (excess[v] >= excess_limit[v] ||                 \
                     (seg_lb[v] += hist_min_bits(&seg[v][s])) +      \
                             (uint64_t)(rn - end) >=                 \
                         hist_limit[v])) {                           \
                    dead[v] = 1;                                     \
                    alive--;                                         \
                }                                                    \
        }                                                            \
        for (v = 0; v < NV; v++)                                     \
            pruned_out[v] = dead[v];                                 \
    } while (0)

#if AUDIO_HAVE_AVX2_RT
/* AVX2/FMA clone of the pruning LPC histogram; prediction
 * sums are exact integers in double, as in lpc_hist_avx2. */
static __attribute__((target("avx2,fma"))) void
lpc_hist_avx2_prune(const int32_t *x, size_t n, int order, int nv,
                    const int16_t coef[3][AUDIO_MAX_ORDER],
                    const int shift[3], int nseg,
                    seg_hist seg[3][8],
                    const uint64_t excess_limit[3],
                    const uint64_t hist_limit[3],
                    int pruned_out[3])
{
    size_t rn = n - (size_t)order;
    uint64_t excess[3] = { 0, 0, 0 };
    uint64_t seg_lb[3] = { 0, 0, 0 };
    int dead[3] = { 0, 0, 0 };
    int alive = 0;
    int s, v;
    for (v = 0; v < nv; v++) {
        dead[v] = excess_limit[v] == 0;
        alive += !dead[v];
    }
    for (s = 0; s < nseg && alive > 0; s++) {
        size_t start = seg_start(rn, s, nseg);
        size_t end = seg_start(rn, s + 1, nseg);
        size_t bs;
        for (v = 0; v < nv; v++)
            seg_hist_init(&seg[v][s], end - start);
        for (bs = start; bs < end && alive > 0; bs += 256) {
            double sums[3][256];
            size_t be = bs + 256 < end ? bs + 256 : end;
            size_t bn = be - bs, i;
            for (v = 0; v < nv; v++) {
                if (dead[v])
                    continue;
                lpc_sums_block(x + (size_t)order + bs - 1, bn,
                               coef[v], order, sums[v]);
            }
            for (i = 0; i < bn; i++) {
                int64_t xv = x[(size_t)order + bs + i];
                for (v = 0; v < nv; v++) {
                    uint64_t zz;
                    if (dead[v])
                        continue;
                    zz = zigzag64(
                        xv - floor_shift((int64_t)sums[v][i],
                                         shift[v]));
                    excess[v] +=
                        (uint64_t)hist_add1(&seg[v][s], zz);
                }
            }
            for (v = 0; v < nv; v++)
                if (!dead[v] && excess[v] >= excess_limit[v]) {
                    dead[v] = 1;
                    alive--;
                }
        }
        for (v = 0; v < nv; v++)
            seg_hist_finish(&seg[v][s]);
        for (v = 0; v < nv; v++)
            if (!dead[v] &&
                (seg_lb[v] += hist_min_bits(&seg[v][s])) +
                        (uint64_t)(rn - end) >=
                    hist_limit[v]) {
                dead[v] = 1;
                alive--;
            }
    }
    for (v = 0; v < nv; v++)
        pruned_out[v] = dead[v];
}

static int v104_histnv3(void)
{
    static _Thread_local int tog = -1;
    if (tog < 0) {
        const char *e = getenv("ZVX_V104_HISTNV3");
        tog = !(e != NULL && e[0] == '0');
    }
    return tog;
}
/* AVX-512 residual zigzag for the LPC histogram
 * (v0.105, encode speed only): eight prediction sums
 * converted, floor-shifted (arithmetic shift is floor
 * division by 2^shift), subtracted and zigzagged per
 * vector instead of scalar cvttsd2si/shift/zigzag per
 * residual. The sums are exact integers in double, so
 * truncation conversion gives the identical int64 the
 * scalar cast gives; every zz is identical, hence the
 * histograms, excess sums and prune decisions are too.
 * Runtime-gated on AVX-512F+DQ; other CPUs keep the
 * scalar form. ZVX_V105_ZZ512=0 disables it. */
static int v105_zz512(void)
{
#if AUDIO_HAVE_AVX2_RT
    static _Thread_local int tog = -1;
    if (tog < 0) {
        const char *e = getenv("ZVX_V105_ZZ512");
        tog = !(e != NULL && e[0] == '0') &&
              __builtin_cpu_supports("avx512f") &&
              __builtin_cpu_supports("avx512dq");
    }
    return tog;
#else
    return 0;
#endif
}
#if AUDIO_HAVE_AVX2_RT
static __attribute__((target("avx512f,avx512dq"))) void
lpc_zz_block_avx512(const int32_t *xp, const double *sums,
                    int shift, size_t bn, uint64_t *zz)
{
    size_t i = 0;
    __m512i sh = _mm512_set1_epi64(shift);
    for (; i + 8 <= bn; i += 8) {
        __m512i si = _mm512_cvttpd_epi64(
            _mm512_loadu_pd(sums + i));
        __m512i xv = _mm512_cvtepi32_epi64(
            _mm256_loadu_si256(
                (const __m256i *)(xp + i)));
        __m512i r = _mm512_sub_epi64(
            xv, _mm512_srav_epi64(si, sh));
        _mm512_storeu_si512(
            zz + i,
            _mm512_xor_si512(_mm512_slli_epi64(r, 1),
                             _mm512_srai_epi64(r, 63)));
    }
    for (; i < bn; i++)
        zz[i] = zigzag64((int64_t)xp[i] -
                         floor_shift((int64_t)sums[i],
                                     shift));
}
#endif
static __attribute__((target("avx2,fma,bmi2"))) void
lpc_hist_avx2_prune_hp(const int32_t *x, size_t n, int order,
                       int nv,
                       const int16_t coef[3][AUDIO_MAX_ORDER],
                       const int shift[3], int nseg,
                       seg_hist seg[3][8],
                       const uint64_t excess_limit[3],
                       const uint64_t hist_limit[3],
                       int pruned_out[3])
{
    size_t rn = n - (size_t)order;
    uint64_t excess[3] = { 0, 0, 0 };
    uint64_t seg_lb[3] = { 0, 0, 0 };
    int dead[3] = { 0, 0, 0 };
    int alive = 0;
    int s, v;
    for (v = 0; v < nv; v++) {
        dead[v] = excess_limit[v] == 0;
        alive += !dead[v];
    }
    for (s = 0; s < nseg && alive > 0; s++) {
        size_t start = seg_start(rn, s, nseg);
        size_t end = seg_start(rn, s + 1, nseg);
        size_t bs;
        for (v = 0; v < nv; v++)
            seg_hist_init(&seg[v][s], end - start);
        for (bs = start; bs < end && alive > 0; bs += 256) {
            double sums[3][256];
            histpack hp[3] = { { { 0 }, 0 } };
            size_t be = bs + 256 < end ? bs + 256 : end;
            size_t bn = be - bs, i;
            for (v = 0; v < nv; v++) {
                if (dead[v])
                    continue;
                lpc_sums_block(x + (size_t)order + bs - 1, bn,
                               coef[v], order, sums[v]);
            }
            if (nv == 3 && alive == 3 && v105_zz512()) {
                __attribute__((aligned(64)))
                uint64_t zzbuf[3][256];
                const int32_t *xp =
                    x + (size_t)order + bs;
                lpc_zz_block_avx512(xp, sums[0], shift[0],
                                    bn, zzbuf[0]);
                lpc_zz_block_avx512(xp, sums[1], shift[1],
                                    bn, zzbuf[1]);
                lpc_zz_block_avx512(xp, sums[2], shift[2],
                                    bn, zzbuf[2]);
                for (i = 0; i < bn; i++) {
                    histpack_add(&hp[0], zzbuf[0][i]);
                    excess[0] += (uint64_t)bitlen64(zzbuf[0][i]);
                    histpack_add(&hp[1], zzbuf[1][i]);
                    excess[1] += (uint64_t)bitlen64(zzbuf[1][i]);
                    histpack_add(&hp[2], zzbuf[2][i]);
                    excess[2] += (uint64_t)bitlen64(zzbuf[2][i]);
                }
            } else if (nv == 3 && alive == 3 && v104_histnv3()) {
                /* Unrolled three-variant form (v0.104,
                 * encode speed only): identical residuals,
                 * histogram adds and excess sums as the
                 * generic loop below when no variant is
                 * dead (dead only changes at block
                 * boundaries, so the check is exact for
                 * the whole block). ZVX_V104_HISTNV3=0
                 * disables it (A/B toggle). */
                for (i = 0; i < bn; i++) {
                    int64_t xv = x[(size_t)order + bs + i];
                    uint64_t zz0 = zigzag64(
                        xv - floor_shift((int64_t)sums[0][i],
                                         shift[0]));
                    uint64_t zz1 = zigzag64(
                        xv - floor_shift((int64_t)sums[1][i],
                                         shift[1]));
                    uint64_t zz2 = zigzag64(
                        xv - floor_shift((int64_t)sums[2][i],
                                         shift[2]));
                    histpack_add(&hp[0], zz0);
                    excess[0] += (uint64_t)bitlen64(zz0);
                    histpack_add(&hp[1], zz1);
                    excess[1] += (uint64_t)bitlen64(zz1);
                    histpack_add(&hp[2], zz2);
                    excess[2] += (uint64_t)bitlen64(zz2);
                }
            } else
            for (i = 0; i < bn; i++) {
                int64_t xv = x[(size_t)order + bs + i];
                for (v = 0; v < nv; v++) {
                    uint64_t zz;
                    if (dead[v])
                        continue;
                    zz = zigzag64(
                        xv - floor_shift((int64_t)sums[v][i],
                                         shift[v]));
                    histpack_add(&hp[v], zz);
                    excess[v] += (uint64_t)bitlen64(zz);
                }
            }
            for (v = 0; v < nv; v++)
                if (!dead[v])
                    histpack_flush(&hp[v], &seg[v][s]);
            for (v = 0; v < nv; v++)
                if (!dead[v] && excess[v] >= excess_limit[v]) {
                    dead[v] = 1;
                    alive--;
                }
        }
        for (v = 0; v < nv; v++)
            seg_hist_finish(&seg[v][s]);
        for (v = 0; v < nv; v++)
            if (!dead[v] &&
                (seg_lb[v] += hist_min_bits(&seg[v][s])) +
                        (uint64_t)(rn - end) >=
                    hist_limit[v]) {
                dead[v] = 1;
                alive--;
            }
    }
    for (v = 0; v < nv; v++)
        pruned_out[v] = dead[v];
}
#endif

static void lpc_hist_prune(const int32_t *x, size_t n, int order,
                           int nv,
                           const int16_t coef[3][AUDIO_MAX_ORDER],
                           const int shift[3], int nseg,
                           seg_hist seg[3][8],
                           const uint64_t excess_limit[3],
                           const uint64_t hist_limit[3],
                           int pruned_out[3])
{
    size_t rn = n - (size_t)order;
    int s, v;
#if AUDIO_HAVE_AVX2_RT
    if (audio_cpu_avx2_fma()) {
        if (v102_histpack())
            lpc_hist_avx2_prune_hp(x, n, order, nv, coef,
                                   shift, nseg, seg,
                                   excess_limit, hist_limit,
                                   pruned_out);
        else
            lpc_hist_avx2_prune(x, n, order, nv, coef, shift,
                                nseg, seg, excess_limit,
                                hist_limit, pruned_out);
        return;
    }
#endif
    if (nv == 3)
        LPC_HIST_BODY_PRUNE(3);
    else if (nv == 2)
        LPC_HIST_BODY_PRUNE(2);
    else
        LPC_HIST_BODY_PRUNE(1);
}

typedef struct {
    chan_choice best[4];      /* per partition order p, entropy 0 */
    uint64_t best_total[4];   /* bits + header_bytes * 8 */
    int have[4];
    chan_choice best_ctx;     /* entropy 1 (context Rice) */
    uint64_t best_ctx_total;
    int have_ctx;
    /* Original candidate indices (fixed 0..3, LPC
     * 4 + oi * 3 + shift index) of the incumbents, for
     * tie-breaking when segment costing evaluates
     * candidates out of order (v0.60). */
    int best_idx[4];
    int best_ctx_idx;
} chan_costs;

/* Score one candidate (already histogrammed at the finest
 * partition) at every p = 0..pmax. The winner per slot is
 * the smallest total, ties broken by the smaller original
 * candidate index: in the v0.47 evaluation order (whole
 * channel) that is exactly the old strict-< rule, and in
 * segment costing's best-first order it reproduces the
 * same winners. */
static void score_candidate(chan_costs *cc, int pmax, int nseg,
                            const seg_hist *seg,
                            const seg_hist ctx[4], int allow_ctx,
                            int type, int order, int shift,
                            const int16_t *coef, int depth,
                            int cand_idx)
{
    int p;
    for (p = 0; p <= pmax; p++) {
        int npart = 1 << p, part, group = nseg / npart;
        int ks[8] = { 0 };
        uint64_t bits = (uint64_t)order * (uint64_t)depth;
        size_t hdr;
        for (part = 0; part < npart; part++) {
            seg_hist merged;
            uint64_t pb;
            int g, j;
            if (group == 1) {
                merged = seg[part];
            } else {
                memset(&merged, 0, sizeof(merged));
                for (g = 0; g < group; g++) {
                    const seg_hist *h = &seg[part * group + g];
                    merged.n += h->n;
                    if (h->maxzz > merged.maxzz)
                        merged.maxzz = h->maxzz;
                    if (h->nbits > merged.nbits)
                        merged.nbits = h->nbits;
                    for (j = 0; j < h->nbits; j++)
                        merged.cnt[j] += h->cnt[j];
                }
            }
            /* Partition ks are stored as nibbles: cap at 15
             * when partitioned (p > 0), else a quiet-then-loud
             * frame truncates k and becomes undecodable. */
            ks[part] = best_k_hist(&merged, p > 0 ? 15 : 31, &pb);
            if (pb == UINT64_MAX) {
                bits = UINT64_MAX;
                break;
            }
            bits += pb;
        }
        if (bits == UINT64_MAX)
            continue;
        hdr = 1 + (type == 4 ? 1 + 2 * (size_t)order : 0) +
              (p > 0 ? (size_t)(npart + 1) / 2 : 0);
        if (!cc->have[p] || bits + hdr * 8 < cc->best_total[p] ||
            (bits + hdr * 8 == cc->best_total[p] &&
             cand_idx < cc->best_idx[p])) {
            cc->have[p] = 1;
            cc->best_idx[p] = cand_idx;
            cc->best_total[p] = bits + hdr * 8;
            cc->best[p].type = type;
            cc->best[p].order = order;
            cc->best[p].shift = shift;
            memcpy(cc->best[p].coef, coef,
                   AUDIO_MAX_ORDER * sizeof(int16_t));
            cc->best[p].k = ks[0];
            memcpy(cc->best[p].part_k, ks, sizeof(ks));
            cc->best[p].entropy = 0;
            cc->best[p].bits = bits;
            cc->best[p].header_bytes = hdr;
        }
    }
    if (allow_ctx) {
        /* Context Rice: one k nibble per context (2 bytes),
         * no partitions. ks are capped at 15 (nibbles); a
         * context whose quotients would exceed the cap at
         * k = 15 makes the candidate invalid here, and the
         * partitioned form remains available. */
        int ks[4] = { 0 }, c;
        uint64_t bits = (uint64_t)order * (uint64_t)depth;
        size_t hdr;
        for (c = 0; c < 4; c++) {
            uint64_t pb;
            ks[c] = best_k_hist(&ctx[c], 15, &pb);
            if (pb == UINT64_MAX) {
                bits = UINT64_MAX;
                break;
            }
            bits += pb;
        }
        if (bits != UINT64_MAX) {
            hdr = 1 + (type == 4 ? 1 + 2 * (size_t)order : 0) + 2;
            if (!cc->have_ctx ||
                bits + hdr * 8 < cc->best_ctx_total ||
                (bits + hdr * 8 == cc->best_ctx_total &&
                 cand_idx < cc->best_ctx_idx)) {
                cc->have_ctx = 1;
                cc->best_ctx_idx = cand_idx;
                cc->best_ctx_total = bits + hdr * 8;
                cc->best_ctx.type = type;
                cc->best_ctx.order = order;
                cc->best_ctx.shift = shift;
                memcpy(cc->best_ctx.coef, coef,
                       AUDIO_MAX_ORDER * sizeof(int16_t));
                cc->best_ctx.k = 0;
                cc->best_ctx.entropy = 1;
                memcpy(cc->best_ctx.ctx_k, ks, sizeof(ks));
                cc->best_ctx.bits = bits;
                cc->best_ctx.header_bytes = hdr;
            }
        }
    }
}

/* Excess limit for pruning one segment-costing candidate
 * against the incumbent segment pick (the smallest
 * best_total over p, first p on ties, as gen_seg_candidates
 * picks). The candidate's total at every p is at least
 * base + excess (see fixed_hist_prune). It can change the
 * pick only if its minimum total is below the incumbent
 * minimum, or equal to it at a partition order the pick
 * would then prefer: a tie at p = 0 displaces only a
 * larger-index incumbent there, and when the incumbent
 * minimum is at p = 0 a tie at p > 0 never changes the
 * pick. Returns the excess at which histogramming may
 * stop, 0 to prune without histogramming, or UINT64_MAX
 * when there is no incumbent yet. */
static void seg_prune_limits(const chan_costs *cc, int pmax,
                             int cand_idx, size_t hdr_min,
                             int order, int depth, size_t rn,
                             uint64_t *excess_limit,
                             uint64_t *hist_limit)
{
    uint64_t best_min = UINT64_MAX, threshold, base;
    int bp = -1, p;
    for (p = 0; p <= pmax; p++)
        if (cc->have[p] && cc->best_total[p] < best_min) {
            best_min = cc->best_total[p];
            bp = p;
        }
    if (bp < 0) {
        *excess_limit = UINT64_MAX;
        *hist_limit = UINT64_MAX;
        return;
    }
    threshold = best_min +
                ((bp == 0 && cand_idx > cc->best_idx[0]) ? 0 : 1);
    base = (uint64_t)hdr_min * 8 +
           (uint64_t)order * (uint64_t)depth;
    if (base + (uint64_t)rn >= threshold) {
        *excess_limit = 0;
        *hist_limit = 0;
        return;
    }
    *hist_limit = threshold - base;
    *excess_limit = threshold - base - (uint64_t)rn;
}

/* Cost one channel at every partition order 0..pmax with the
 * best predictor each; fills *cc. Returns 0 on success, -1 on
 * allocation failure. Whole-channel costing (seg_mode = 0)
 * scores candidates in the v0.47 order 0..21. Segment
 * costing (seg_mode = 1, allow_ctx = 0; only the minimum
 * over p is used, as the segment pick) evaluates the likely
 * winners first -- LPC orders 16/24/12/32/8/4, then fixed
 * 1/2/3/0 -- with provable pruning of candidates that
 * cannot change the pick and no context histograms; the
 * index tie-break makes the pick identical either way. */
static int cost_channel_all(const int32_t *x, size_t n,
                            int depth, int pmax, int allow_ctx,
                            audio_ws *ws, chan_costs *cc,
                            int seg_mode)
{
    int p, nseg = 1 << pmax, phase;
    lpc_all la;
    int have_lpc = 0;
    ws->hann_r_valid = 0;
    memset(cc, 0, sizeof(*cc));
    /* Constant candidate. */
    {
        size_t i;
        int constant = 1;
        for (i = 1; i < n; i++)
            if (x[i] != x[0]) {
                constant = 0;
                break;
            }
        if (constant) {
            for (p = 0; p <= pmax; p++) {
                cc->best[p].type = 5;
                cc->best[p].order = 0;
                cc->best[p].k = 0;
                cc->best[p].bits = (uint64_t)depth;
                cc->best[p].header_bytes = 1;
                cc->best_total[p] = (uint64_t)depth + 8;
                cc->have[p] = 1;
                cc->best_idx[p] = -1;
            }
            /* Constant under context Rice: same substream
             * (no k nibbles for type 5), so a frame whose
             * other channel wins with entropy 1 can still
             * carry this channel. */
            cc->best_ctx = cc->best[0];
            cc->best_ctx.entropy = 1;
            cc->best_ctx_total = (uint64_t)depth + 8;
            cc->have_ctx = 1;
            cc->best_ctx_idx = -1;
            return 0;
        }
    }
    if (n > 4) {
        if (ws->xw == NULL) {
            ws->xw = (double *)malloc(n * sizeof(double));
            if (ws->xw == NULL)
                return -1;
        }
        if (!ws->win_tried) {
            ws->win_tried = 1;
            if (n <= AUDIO_WIN_CACHE_MAX) {
                ws->win = (double *)malloc(n * sizeof(double));
                if (ws->win != NULL) {
                    size_t t;
                    for (t = 0; t < n; t++)
                        ws->win[t] =
                            0.5 - 0.5 * cos(6.283185307179586 *
                                            (double)t /
                                            (double)(n - 1));
                }
            }
        }
        ws->hann_r_valid = 0;
        lpc_analyze(x, n, ws->xw, ws->win, &la,
                    ws->want_hann64 && n >= 1024 ? ws->hann_r
                                                 : NULL);
        ws->hann_r_valid = ws->want_hann64 && n >= 1024;
        have_lpc = 1;
    }
    for (phase = 0; phase < 2; phase++) {
        int do_lpc = seg_mode ? phase == 0 : phase == 1;
        if (!do_lpc) {
            static const int fixed_seq[4] = { 1, 2, 3, 0 };
            int ci;
            for (ci = 0; ci < 4; ci++) {
                int cand = seg_mode ? fixed_seq[ci] : ci;
                seg_hist seg[8], ctx[4];
                int16_t coef[AUDIO_MAX_ORDER] = { 0 };
                if (n <= (size_t)cand)
                    continue;
                if (seg_mode) {
                    uint64_t lim, hlim;
                    memset(ctx, 0, sizeof(ctx));
                    seg_prune_limits(cc, pmax, cand, 1, cand,
                                     depth, n - (size_t)cand,
                                     &lim, &hlim);
                    if (lim == 0 ||
                        fixed_hist_prune(x, n, cand, nseg, seg,
                                         lim, hlim))
                        continue;
                } else {
                    fixed_hist(x, n, cand, nseg, seg, ctx);
                }
                score_candidate(cc, pmax, nseg, seg, ctx,
                                allow_ctx, cand, cand,
                                AUDIO_LPC_SHIFT, coef, depth,
                                cand);
            }
        } else if (have_lpc) {
            static const int oi_seq[6] = { 3, 4, 2, 5, 1, 0 };
            int oii;
            for (oii = 0; oii < 6; oii++) {
                int oi = seg_mode ? oi_seq[oii] : oii;
                int order = lpc_orders[oi];
                int16_t coef[3][AUDIO_MAX_ORDER];
                int shift[3], src[3], nv = 0, v;
                seg_hist seg[3][8], ctx[3][4];
                if (n <= (size_t)order)
                    continue;
                for (v = 0; v < 3; v++) {
                    memset(coef[nv], 0, sizeof(coef[nv]));
                    if (lpc_quantize(&la, oi, lpc_shifts[v],
                                     coef[nv]) == 0) {
                        shift[nv] = lpc_shifts[v];
                        src[nv] = v;
                        nv++;
                    }
                }
                if (nv == 0)
                    continue;
                if (seg_mode) {
                    uint64_t lim[3], hlim[3];
                    memset(ctx, 0, sizeof(ctx));
                    int pruned[3] = { 0, 0, 0 };
                    int any = 0;
                    for (v = 0; v < nv; v++) {
                        seg_prune_limits(
                            cc, pmax, 4 + oi * 3 + src[v],
                            2 + 2 * (size_t)order, order, depth,
                            n - (size_t)order, &lim[v],
                            &hlim[v]);
                        any += lim[v] != 0;
                    }
                    if (!any)
                        continue;
                    lpc_hist_prune(
                        x, n, order, nv,
                        (const int16_t (*)[AUDIO_MAX_ORDER])coef,
                        shift, nseg, seg, lim, hlim, pruned);
                    for (v = 0; v < nv; v++)
                        if (!pruned[v])
                            score_candidate(
                                cc, pmax, nseg, seg[v], ctx[v],
                                allow_ctx, 4, order,
                                lpc_shifts[src[v]], coef[v],
                                depth, 4 + oi * 3 + src[v]);
                } else {
                    lpc_hist(x, n, order, nv,
                             (const int16_t (*)[AUDIO_MAX_ORDER])
                                 coef,
                             shift, nseg, seg, ctx);
                    for (v = 0; v < nv; v++)
                        score_candidate(cc, pmax, nseg, seg[v],
                                        ctx[v], allow_ctx, 4,
                                        order, lpc_shifts[src[v]],
                                        coef[v], depth,
                                        4 + oi * 3 + src[v]);
                }
            }
        }
    }
    return 0;
}

typedef struct {
    uint8_t *out;
    size_t cap;
    size_t pos; /* byte position */
    uint64_t acc;
    int nbits; /* bits buffered in acc (low bits) */
    int err;
} bit_writer;

static AUDIO_ALWAYS_INLINE void bw_put(bit_writer *bw, uint64_t v, int bits)
{
    /* v must fit in bits (bits <= 32). */
    bw->acc = (bw->acc << bits) | (uint32_t)v;
    bw->nbits += bits;
    while (bw->nbits >= 8) {
        int shift = bw->nbits - 8;
        if (bw->pos >= bw->cap) {
            bw->err = 1;
            return;
        }
        bw->out[bw->pos++] = (uint8_t)(bw->acc >> shift);
        bw->nbits -= 8;
        bw->acc &= bw->nbits ? ((1ull << bw->nbits) - 1ull) : 0ull;
    }
}

static AUDIO_ALWAYS_INLINE void bw_flush(bit_writer *bw)
{
    if (bw->nbits > 0) {
        if (bw->pos >= bw->cap) {
            bw->err = 1;
            return;
        }
        bw->out[bw->pos++] =
            (uint8_t)(bw->acc << (8 - bw->nbits));
        bw->acc = 0;
        bw->nbits = 0;
    }
}

/* One Rice code (q ones, a zero, k low bits) in a single
 * bw_put when it fits in 32 bits; identical bit sequence
 * to the quotient loop plus low-bits put. */
static AUDIO_ALWAYS_INLINE void bw_put_rice(bit_writer *bw,
                                            uint64_t zz, int k)
{
    uint64_t q = zz >> k;
    if (q + 1 + (uint64_t)k <= 32) {
        uint64_t code = (((1ull << q) - 1ull) << (k + 1)) |
                        (k ? zz & ((1ull << k) - 1ull) : 0);
        bw_put(bw, code, (int)q + 1 + k);
        return;
    }
    while (q >= 32) {
        bw_put(bw, 0xffffffffu, 32);
        q -= 32;
    }
    bw_put(bw, (uint32_t)(((1ull << q) - 1ull) << 1),
           (int)q + 1);
    if (k > 0)
        bw_put(bw, zz & ((1ull << k) - 1ull), k > 32 ? 32 : k);
}

static size_t write_uvarint(uint8_t *out, uint32_t v)
{
    size_t n = 0;
    do {
        uint8_t b = (uint8_t)(v & 0x7fu);
        v >>= 7;
        out[n++] = (uint8_t)(b | (v ? 0x80u : 0u));
    } while (v);
    return n;
}

static size_t uvarint_len(uint32_t v)
{
    size_t n = 1;
    while (v >= 0x80u) {
        v >>= 7;
        n++;
    }
    return n;
}

/* Encode one channel substream at partition order p using a
 * costed choice. Returns bytes written or 0 on error. */
static size_t encode_channel(const int32_t *x, size_t n, int depth,
                             int p, const chan_choice *ch,
                             uint8_t *out, size_t cap)
{
    size_t pos = 0, i, rn;
    int part, npart = 1 << p;
    bit_writer bw;
    if (cap < ch->header_bytes)
        return 0;
    out[pos++] = (uint8_t)(ch->type |
                           ((p > 0 || ch->entropy ? 0 : ch->k) << 3));
    if (ch->type == 4) {
        int j;
        out[pos++] = (uint8_t)((ch->order - 1) |
                               ((ch->shift - 8) << 5));
        for (j = 0; j < ch->order; j++) {
            uint16_t u = (uint16_t)ch->coef[j];
            out[pos++] = (uint8_t)u;
            out[pos++] = (uint8_t)(u >> 8);
        }
    }
    if (p > 0 && ch->type != 5) {
        int j;
        for (j = 0; j < npart; j += 2) {
            int hi = ch->part_k[j];
            int lo = j + 1 < npart ? ch->part_k[j + 1] : 0;
            out[pos++] = (uint8_t)((hi << 4) | lo);
        }
    }
    if (ch->entropy == 1 && ch->type != 5) {
        out[pos++] = (uint8_t)((ch->ctx_k[0] << 4) | ch->ctx_k[1]);
        out[pos++] = (uint8_t)((ch->ctx_k[2] << 4) | ch->ctx_k[3]);
    }
    bw.out = out;
    bw.cap = cap;
    bw.pos = pos;
    bw.acc = 0;
    bw.nbits = 0;
    bw.err = 0;
    if (ch->type == 5) {
        bw_put(&bw, (uint32_t)x[0] & ((1u << depth) - 1u), depth);
        bw_flush(&bw);
        return bw.err ? 0 : bw.pos;
    }
    for (i = 0; i < (size_t)ch->order; i++)
        bw_put(&bw, (uint32_t)x[i] & ((1u << depth) - 1u), depth);
    rn = n - (size_t)ch->order;
    if (ch->entropy == 1) {
        uint64_t prev = 0;
        for (i = 0; i < rn; i++) {
            size_t idx = (size_t)ch->order + i;
            uint64_t zz = zigzag64((int64_t)x[idx] -
                                   predict(x, idx, ch->type,
                                           ch->coef, ch->order,
                                           ch->shift));
            int k = ch->ctx_k[ctx_of(prev)];
            uint64_t q = zz >> k;
            prev = zz;
            while (q >= 32) {
                bw_put(&bw, 0xffffffffu, 32);
                q -= 32;
            }
            bw_put(&bw, (uint32_t)(((1ull << q) - 1ull) << 1),
                   (int)q + 1);
            if (k > 0)
                bw_put(&bw, zz & ((1ull << k) - 1ull), k);
            if (bw.err)
                return 0;
        }
        bw_flush(&bw);
        return bw.err ? 0 : bw.pos;
    }
    for (part = 0; part < npart; part++) {
        size_t start = rn * (size_t)part / (size_t)npart;
        size_t end = rn * (size_t)(part + 1) / (size_t)npart;
        int k = p > 0 ? ch->part_k[part] : ch->k;
        for (i = start; i < end; i++) {
            size_t idx = (size_t)ch->order + i;
            uint64_t zz = zigzag64((int64_t)x[idx] -
                                   predict(x, idx, ch->type,
                                           ch->coef, ch->order,
                                           ch->shift));
            uint64_t q = zz >> k;
            /* Unary quotient in bulk puts; same bit sequence
             * as one bw_put(1, 1) per one plus the zero. */
            while (q >= 32) {
                bw_put(&bw, 0xffffffffu, 32);
                q -= 32;
            }
            bw_put(&bw, (uint32_t)(((1ull << q) - 1ull) << 1),
                   (int)q + 1);
            if (k > 0)
                bw_put(&bw, zz & ((1ull << k) - 1ull), k > 32 ? 32 : k);
            if (bw.err)
                return 0;
        }
    }
    bw_flush(&bw);
    return bw.err ? 0 : bw.pos;
}

/* ---- Segmented Rice (entropy mode 6, payload v7) ----
 *
 * Scouted v0.59: the 24-bit gap against FLAC was not the
 * entropy coder but predictor refresh. FLAC's default
 * 4096-sample blocks re-fit the LPC predictor per block;
 * a ZVX 16384-sample frame fits one predictor per channel
 * (the adaptive contexts track scale, not spectrum), and
 * on speech-like material that costs ~1%: at equal
 * 16384-sample frames ZVX level 5 and FLAC-12 tie on
 * 24-bit speech, while 4096-sample ZVX frames (all
 * partitioned Rice) beat both. A split-residual adaptive
 * variant (raw-packed bottom magnitude bits, the original
 * wasted-bits direction) measured only -0.03% there and
 * zero on music, so mode 6 is segmented Rice instead:
 * the channel is split into segments of 4096 or 8192
 * samples (exact-chosen per channel substream), each
 * segment carries its own predictor header and Rice
 * partition parameters, and one continuous bitstream
 * codes the warmup samples (first segment's order) and
 * every segment's residuals. Prediction history runs
 * across segment boundaries, so there is no per-segment
 * warmup. Exact choice against level 5 bounds the
 * downside at zero per frame.
 *
 * Substream: u8 type field 7 with the segment-size code
 * in bits 3..7 (seg_len = 1024 << code, code 0..5; code
 * 6 is the wasted-bits form: a second u8 with waste-1 in
 * bits 0..4 and the segment-size code in bits 5..7, and
 * the segments code x >> waste at depth - waste, for
 * upconverted material whose low bits are all zero --
 * without it Rice pays the waste in bits per sample and
 * FLAC, which detects wasted bits, wins ~2x on
 * 16-in-24-bit audio), one
 * predictor header per segment (u8 predictor type with
 * the Rice partition order p in bits 3..4 and bits 5..7
 * zero, LPC header as in the other modes, then the Rice
 * parameter byte at p = 0 or the partition k nibbles),
 * then the MSB-first bitstream zero-padded to a byte.
 * Predictor type 5 (constant) is not used in segments;
 * a constant segment is coded with type 1. */
#define AUDIO_SEG_MAX 64

/* Hann windows by segment length, shared across the
 * segment generations of one frame encode (v0.60):
 * segment costing previously recomputed cos() for every
 * sample of every segment because lengths differ between
 * variants. Cached values are the identical doubles the
 * per-sample expression produces. */
typedef struct {
    size_t len[8];
    double *win[8];
    int n;
} seg_win_cache;

static const double *seg_window(seg_win_cache *cache, size_t n)
{
    int i;
    double *win;
    size_t t;
    if (cache == NULL || n <= 4 || n > AUDIO_WIN_CACHE_MAX)
        return NULL;
    for (i = 0; i < cache->n; i++)
        if (cache->len[i] == n)
            return cache->win[i];
    if (cache->n >= 8)
        return NULL;
    win = (double *)malloc(n * sizeof(double));
    if (win == NULL)
        return NULL;
    for (t = 0; t < n; t++)
        win[t] = 0.5 - 0.5 * cos(6.283185307179586 *
                                 (double)t / (double)(n - 1));
    cache->len[cache->n] = n;
    cache->win[cache->n] = win;
    cache->n++;
    return win;
}

static void free_seg_win_cache(seg_win_cache *cache)
{
    int i;
    for (i = 0; i < cache->n; i++)
        free(cache->win[i]);
    cache->n = 0;
}

typedef struct {
    adapt_cand cand[AUDIO_SEG_MAX];
    int p[AUDIO_SEG_MAX];
    int k[AUDIO_SEG_MAX][8];
    size_t seg_len;
    int done;
} seg_cands;

/* Choose each segment's predictor and Rice parameters by
 * the exact Rice costing of the segment in isolation
 * (the same candidate pool and scoring as a whole
 * channel; the segment's first `order` residuals are
 * costed as warmup there but coded against the running
 * history here, a small conservative difference). */
static int gen_seg_candidates(const int32_t *x, size_t n,
                              int depth, size_t seg_len,
                              seg_cands *out,
                              seg_win_cache *wins)
{
    size_t off;
    int segi = 0;
    audio_ws seg_ws;
    memset(out, 0, sizeof(*out));
    out->seg_len = seg_len;
    memset(&seg_ws, 0, sizeof(seg_ws));
    seg_ws.win_tried = 1; /* window comes from the shared
                             segment-length cache below */
    for (off = 0; off < n; off += seg_len, segi++) {
        size_t seg_n = n - off < seg_len ? n - off : seg_len;
        chan_costs seg_costs;
        const chan_choice *pick;
        int pp, bp = 0;
        seg_ws.win = (double *)seg_window(wins, seg_n);
        if (cost_channel_all(x + off, seg_n, depth, 3, 0,
                             &seg_ws, &seg_costs, 1) != 0) {
            free(seg_ws.xw);
            return -1;
        }
        for (pp = 1; pp <= 3; pp++)
            if (seg_costs.have[pp] &&
                seg_costs.best_total[pp] <
                    seg_costs.best_total[bp])
                bp = pp;
        pick = &seg_costs.best[bp];
        out->p[segi] = bp;
        out->cand[segi].type = pick->type;
        out->cand[segi].order = pick->order;
        out->cand[segi].shift = pick->shift;
        memcpy(out->cand[segi].coef, pick->coef,
               sizeof(pick->coef));
        memcpy(out->k[segi], pick->part_k,
               sizeof(pick->part_k));
        if (bp == 0)
            out->k[segi][0] = pick->k;
        if (out->cand[segi].type == 5) {
            /* Constant segment: type 1 codes the boundary
             * residual then zeros. */
            out->cand[segi].type = 1;
            out->cand[segi].order = 1;
            out->p[segi] = 0;
            out->k[segi][0] = 0;
        }
    }
    free(seg_ws.xw);
    out->done = 1;
    return 0;
}

#if AUDIO_HAVE_AVX2_RT
/* AVX2/FMA block prediction for one LPC segment of the
 * segmented-Rice trial encode (v0.60): prediction sums are
 * exact integers in double (|sum| < 2^44), so residuals and
 * the emitted bitstream are identical to the scalar
 * predict() loop. Returns 0 on success, -1 when the
 * substream provably exceeds w_max (same contract as the
 * scalar loop's bw.pos check). */
static __attribute__((target("avx2,fma"))) int
seg_rice_lpc_avx2(bit_writer *bw, const int32_t *x,
                  size_t first_idx, size_t rn_seg, int pp,
                  const int ks[8], const adapt_cand *sc,
                  size_t w_max)
{
    int npart = 1 << pp, part;
    for (part = 0; part < npart; part++) {
        size_t start = rn_seg * (size_t)part / (size_t)npart;
        size_t end = rn_seg * (size_t)(part + 1) /
                     (size_t)npart;
        int k = ks[part];
        size_t bs;
        for (bs = start; bs < end; bs += 256) {
            double sums[256];
            size_t be = bs + 256 < end ? bs + 256 : end;
            size_t bn = be - bs, i;
            lpc_sums_block(x + first_idx + bs - 1, bn,
                           sc->coef, sc->order, sums);
            for (i = 0; i < bn; i++) {
                size_t idx = first_idx + bs + i;
                uint64_t zz = zigzag64(
                    (int64_t)x[idx] -
                    floor_shift((int64_t)sums[i], sc->shift));
                bw_put_rice(bw, zz, k);
                if (bw->err)
                    return -1;
            }
            if (bw->pos > w_max)
                return -1;
        }
    }
    return 0;
}
#endif

/* Encode one segmented-Rice channel substream. Returns
 * bytes written, or 0 when the finished substream would
 * exceed cap (the caller passes cap = w_max + 4, so 0
 * proves the length exceeds w_max). */
static size_t encode_channel_seg_rice(const int32_t *x,
                                      size_t n, int depth,
                                      const seg_cands *seg,
                                      int waste, uint8_t *out,
                                      size_t cap, size_t w_max)
{
    size_t pos = 0, i, si2;
    size_t seg_len = seg->seg_len;
    size_t nseg = (n + seg_len - 1) / seg_len;
    bit_writer bw;
    int seg_code = 0;
    while ((1024u << seg_code) < seg_len)
        seg_code++;
    if (cap < (waste > 0 ? 2u : 1u))
        return 0;
    if (waste > 0) {
        out[pos++] = (uint8_t)(7 | (6 << 3));
        out[pos++] = (uint8_t)((waste - 1) | (seg_code << 5));
    } else {
        out[pos++] = (uint8_t)(7 | (seg_code << 3));
    }
    for (si2 = 0; si2 < nseg; si2++) {
        const adapt_cand *sc = &seg->cand[si2];
        int pp = seg->p[si2], j;
        size_t hdr = 1 + (sc->type == 4
                              ? 1 + 2 * (size_t)sc->order
                              : sc->type == 6
                                    ? 2 + 2 * (size_t)sc->order
                                    : 0) +
                     (pp == 0 ? 1 : (size_t)((1 << pp) + 1) / 2);
        if (pos + hdr > cap)
            return 0;
        out[pos++] = (uint8_t)(sc->type | (pp << 3));
        if (sc->type == 4) {
            out[pos++] = (uint8_t)((sc->order - 1) |
                                   ((sc->shift - 8) << 5));
        } else if (sc->type == 6) {
            out[pos++] = (uint8_t)(sc->order - 1);
            out[pos++] = (uint8_t)sc->shift;
        }
        if (sc->type == 4 || sc->type == 6)
            for (j = 0; j < sc->order; j++) {
                uint16_t u = (uint16_t)sc->coef[j];
                out[pos++] = (uint8_t)u;
                out[pos++] = (uint8_t)(u >> 8);
            }
        if (pp == 0) {
            out[pos++] = (uint8_t)seg->k[si2][0];
        } else {
            int npart = 1 << pp;
            for (j = 0; j < npart; j += 2) {
                int hi = seg->k[si2][j];
                int lo = j + 1 < npart ? seg->k[si2][j + 1] : 0;
                out[pos++] = (uint8_t)((hi << 4) | lo);
            }
        }
    }
    bw.out = out;
    bw.cap = cap;
    bw.pos = pos;
    bw.acc = 0;
    bw.nbits = 0;
    bw.err = 0;
    for (i = 0; i < (size_t)seg->cand[0].order; i++)
        bw_put(&bw, (uint32_t)x[i] & ((1u << depth) - 1u), depth);
    for (si2 = 0; si2 < nseg; si2++) {
        const adapt_cand *sc = &seg->cand[si2];
        size_t seg_start = si2 * seg_len;
        size_t seg_end = seg_start + seg_len < n
                             ? seg_start + seg_len
                             : n;
        size_t rn_seg = seg_end - seg_start;
        size_t base = si2 == 0 ? (size_t)sc->order : 0;
        int pp = seg->p[si2], npart = 1 << pp, part;
        if (si2 == 0)
            rn_seg -= (size_t)sc->order;
#if AUDIO_HAVE_AVX2_RT
        if (sc->type == 4 && audio_cpu_avx2_fma()) {
            if (seg_rice_lpc_avx2(&bw, x, seg_start + base,
                                  rn_seg, pp, seg->k[si2], sc,
                                  w_max) != 0)
                return 0;
            continue;
        }
#endif
        for (part = 0; part < npart; part++) {
            size_t start = rn_seg * (size_t)part / (size_t)npart;
            size_t end = rn_seg * (size_t)(part + 1) /
                         (size_t)npart;
            int k = seg->k[si2][part];
            for (i = start; i < end; i++) {
                size_t idx = seg_start + base + i;
                uint64_t zz = zigzag64(
                    (int64_t)x[idx] -
                    predict(x, idx, sc->type, sc->coef,
                            sc->order, sc->shift));
                bw_put_rice(&bw, zz, k);
                if (bw.err)
                    return 0;
            }
            if (bw.pos > w_max)
                return 0;
        }
    }
    bw_flush(&bw);
    return bw.err ? 0 : bw.pos;
}


/* ---- Adaptive entropy modes (payload v3 mode 2,
 * payload v4 mode 3) ----
 *
 * Scouted v0.50: on the established synthetic signals the
 * residual distribution is far from the geometric shape Rice
 * assumes (LPC residuals are tiny and strongly nonstationary:
 * ideal context entropy is 20-45% below the v0.49 payload on
 * sine/speech/music/quiet/corr, and a context-adaptive model
 * that tracks the local scale does better still). Mode 2
 * codes each residual with a binary arithmetic coder
 * (Witten-Neal-Cleary, 32-bit interval, 12-bit adaptive
 * probabilities, no transmitted tables) over a
 * flag/sign/magnitude decomposition:
 *   zero flag, sign (nonzero only), magnitude class
 *   (unary bitlen(|r|)-1), then the magnitude's lower bits.
 * Every binary symbol's context includes the previous
 * residual's magnitude class pc = min(bitlen(prev_zz), 7);
 * the flag also sees whether the previous residual was zero,
 * the sign sees the previous sign class, the class unary
 * sees its position, and a lower bit sees its distance from
 * the magnitude MSB and the bit above it. Probabilities
 * adapt per context (fixed rate in mode 2, count-based
 * rate and history-refined contexts in mode 3; see the
 * context layout below); encoder and decoder adapt
 * identically, so nothing is signalled.
 *
 * Channel substream: type byte (k field zero), LPC header
 * if any, uvarint arithmetic-stream length, warmup samples
 * bit-packed and zero-padded to a byte boundary (type 5:
 * the single sample, length 0), then the arithmetic stream.
 * The encoder actually encodes these modes for the best
 * predictor candidates of every coupling and emits the
 * result only when the finished payload is strictly
 * smaller than the best v1/v2 payload, so no frame can
 * regress. */

#define ADAPT_RATE 5
/* Entropy mode 2 (payload v3) contexts, pc =
 * min(bitlen(prev_zz), 7):
 *   flag:  pc*2 + prev_zero                     [0, 16)
 *   sign:  16 + pc*3 + prev_sign_class          [16, 40)
 *   class: 64 + pc*12 + min(pos, 11)            [64, 160)
 *   lower: 160 + (pc*7 + min(dist, 6))*2 + hi   [160, 272)
 * Entropy mode 3 (payload v4, scouted v0.51) refines the
 * contexts with the recent residual history and adapts
 * faster while a context is young:
 *   flag:  pc*16 + zero pattern of the previous four
 *          residuals (bits 8/4/2/1, newest first) [0, 128)
 *   sign:  128 + ((pc*3 + sign class of prev) * 3 +
 *          sign class of prev2) * 3 + sign class of
 *          prev3                                  [128, 344)
 *   class: 352 + pc*12 + min(pos, 11)           [352, 448)
 *   lower: 448 + ((pc*7 + min(dist, 6))*2 + hi)*3 +
 *          min(bit position, 2)                 [448, 784)
 * Sign classes are 0 negative, 1 zero, 2 positive; the
 * residuals before the first are zero. Mode 3 adaptation
 * rate (shift) by per-context symbol count: 1, 2, 3, 4, 5
 * for counts 0, 1-2, 3-6, 7-14, 15-62, then 6. Measured
 * v0.51 (pure mode 3 vs mode 2, 44.1 kHz stereo 16-bit
 * 1 s): music -5.8%, transient -20%, quiet -11%, piano
 * -1.3% (more with the extra trial predictors below),
 * speech2 -1.1%, music2 -4.3%; speech +0.4% and 24-bit
 * piano +0.8% regress, so the encoder trials both modes
 * and exact-chooses (see zvx_audio_encode_ex). */
/* Entropy mode 4 (payload v5, scouted v0.53) keeps the
 * mode 3 decomposition with: pc = min(bitlen(|prev_r|), 7)
 * (finer at small magnitudes), lower-bit position class
 * min(j, 4) (lower contexts [448, 1008)), parent-context
 * mixing p_used = (4*p_ctx + p_parent)/5 with a coarser
 * parent bank [1008, 1122) (flag: pc; sign: pc + prev sign
 * class; class: position; lower: distance/bit-above/
 * position), a slower count-based rate schedule (shift
 * 1,2,3,4,5 for counts 0, 1-2, 3-8, 9-24, 25-94, then 6;
 * lower-bit contexts one shift slower still), a minimum
 * probability step of 1, flag probabilities initialised
 * by pc, and round-to-nearest LPC prediction. Parent
 * probabilities adapt with the same schedule (no lower
 * offset, no minimum step). Measured v0.53 scouting on
 * the realistic generated suite: each piece -0.03..-0.18%,
 * combined -0.86% (contexts) before extra predictor
 * candidates; exact choice against modes 3/2 bounds the
 * downside at zero per frame. */
/* Entropy mode 5 (payload v6, scouted v0.56) refines the
 * mode 4 contexts with pc2 (pc of the residual before the
 * previous one): flag split by pc2 >= 3 [0, 256), sign
 * split by pc2 >= 2 [256, 688), class split by the pc
 * trend pc2 vs pc (falling/flat/rising) [688, 976), lower
 * bits as mode 4 shifted [976, 1536), same 114 parents
 * [1536, 1650) but mixed count-dependently (k = 2/4/12
 * by context count <4/<16/else; young contexts trust the
 * parent more, mature ones less than mode 4's fixed
 * 4:1). Measured v0.56 scouting, realistic generated
 * suite stereo 16-bit: dynamic mix alone -0.14%, flag/
 * sign splits -0.18%, class trend -0.42% cumulative,
 * final -0.55% vs level 4; lower-bit split by prev sign
 * and stronger fixed mixes measured worse, rejected.
 * Exact choice against mode 4 bounds downside at zero. */
#define ADAPT_NCTX 1122
#define ADAPT_PARENT_BASE 1008

typedef struct {
    /* Packed per-context state: low 16 bits probability,
     * high 16 bits adaptation count (capped at 255). One
     * load/store per update instead of two arrays. */
    uint32_t pc[2434]; /* mode 6: 2304 + 130 parents */
    int mode;                 /* entropy mode 2, 3, 4 or 5 */
    int64_t prev_r, prev2_r, prev3_r, prev4_r;
    uint64_t prev_zz;
} adapt_state;

#define ADAPT5_PARENT_BASE 1536
#define ADAPT6_PARENT_BASE 2304
#define ADAPT7_PARENT_BASE 1500
/* Parent contexts (modes 4/5): a coarser bank of 114
 * contexts after the mode's own (base 1008 in mode 4,
 * 1536 in mode 5): flag base + pc, sign base + 8 + pc * 3
 * + prev sign class, class base + 32 + min(pos, 11),
 * lower base + 44 + (min(dist, 6) * 2 + hi) * 5 +
 * min(bit pos, 4). The encode/cost/decode loops pass
 * these closed forms from their call sites (v0.67 speed
 * only; the values are exactly the tabulated parents
 * used before, checked entry by entry, so output is
 * byte-identical). */
static void adapt_init(adapt_state *st, int mode)
{
    /* Only the contexts the mode can reach are initialised:
     * mode 2 uses [0,272), mode 3 [0,784), mode 4
     * [0,1122), mode 5 [0,1650), mode 6 [0,2434),
     * mode 7 [0,1630). Modes 6/7 (payload v19) are the
     * mode 5/4 context layouts with pc = min(bitlen of
     * the previous residual, 11) instead of 7: flag
     * [0,384)/[0,192), sign [384,1032)/[192,516), class
     * [1032,1464)/[516,660), lower [1464,2304)/
     * [660,1500), parents [2304,2434)/[1500,1630) in
     * flag/sign/class/lower order as modes 5/4. Mix,
     * rate schedule and initial probabilities are the
     * mode 5/4 ones (flag init extended by pc). */
    int i, pc, pos;
    int nctx = mode == 2 ? 272 : mode == 3 ? 784
               : mode == 4 ? ADAPT_NCTX
               : mode == 5 ? ADAPT5_PARENT_BASE + 114
               : mode == 6 ? ADAPT6_PARENT_BASE + 130
                           : ADAPT7_PARENT_BASE + 130;
    int npc = mode >= 6 ? 12 : 8;
    st->mode = mode;
    st->prev_r = st->prev2_r = st->prev3_r = st->prev4_r = 0;
    st->prev_zz = 0;
    for (i = 0; i < nctx; i++)
        st->pc[i] = 2048;
    if (mode == 5 || mode == 6) {
        static const int flag_init5[12] = {
            3000, 2200, 1400, 900, 600, 450,
            350, 300, 250, 220, 200, 180
        };
        int cbase = mode == 5 ? 688 : 1032;
        int pbase = mode == 5 ? ADAPT5_PARENT_BASE
                               : ADAPT6_PARENT_BASE;
        int q, z;
        for (q = 0; q < npc; q++)
            for (z = 0; z < 32; z++)
                st->pc[q * 32 + z] = (uint32_t)flag_init5[q];
        for (pc = 0; pc < npc; pc++)
            for (pos = 0; pos < 12; pos++) {
                int v = pos == 0 ? 1536 : pos == 1 ? 1024 :
                        pos == 2 ? 768 : 512;
                st->pc[cbase + (pc * 12 + pos) * 3] =
                    (uint32_t)v;
                st->pc[cbase + (pc * 12 + pos) * 3 + 1] =
                    (uint32_t)v;
                st->pc[cbase + (pc * 12 + pos) * 3 + 2] =
                    (uint32_t)v;
            }
        for (q = 0; q < 12; q++)
            st->pc[pbase + (mode == 5 ? 32 : 48) + q] =
                (uint32_t)(q == 0 ? 1536 : q == 1 ? 1024 :
                           q == 2 ? 768 : 512);
        return;
    }
    {
        int base = mode == 2 ? 64 : mode == 7 ? 516 : 352;
        for (pc = 0; pc < npc; pc++)
            for (pos = 0; pos < 12; pos++)
                st->pc[base + pc * 12 + pos] =
                    (uint32_t)(pos == 0 ? 1536 :
                               pos == 1 ? 1024 :
                               pos == 2 ? 768 : 512);
    }
    if (mode == 4 || mode == 7) {
        static const int flag_init[12] = {
            3000, 2200, 1400, 900, 600, 450,
            350, 300, 250, 220, 200, 180
        };
        int pbase = mode == 4 ? ADAPT_PARENT_BASE
                               : ADAPT7_PARENT_BASE;
        int q, z;
        for (q = 0; q < npc; q++)
            for (z = 0; z < 16; z++)
                st->pc[q * 16 + z] = (uint32_t)flag_init[q];
        for (q = 0; q < 12; q++)
            st->pc[pbase + (mode == 4 ? 32 : 48) + q] =
                (uint32_t)(q == 0 ? 1536 :
                           q == 1 ? 1024 :
                           q == 2 ? 768 : 512);
    }
}

typedef struct {
    uint32_t low, high;
    uint64_t pending;
    uint8_t *out;
    size_t cap, pos;
    uint64_t acc; /* bits accumulated MSB-first, flushed
                     32 at a time (encode speed only; the
                     emitted byte stream is unchanged) */
    int nbits;
    int err;
} arith_enc;

static AUDIO_ALWAYS_INLINE void ae_emit(arith_enc *ae, int bit)
{
    ae->acc = (ae->acc << 1) | (uint64_t)bit;
    if (++ae->nbits == 32) {
        if (ae->pos + 4 > ae->cap) {
            ae->err = 1;
        } else {
            ae->out[ae->pos++] = (uint8_t)(ae->acc >> 24);
            ae->out[ae->pos++] = (uint8_t)(ae->acc >> 16);
            ae->out[ae->pos++] = (uint8_t)(ae->acc >> 8);
            ae->out[ae->pos++] = (uint8_t)ae->acc;
        }
        ae->acc = 0;
        ae->nbits = 0;
    }
}

static AUDIO_ALWAYS_INLINE void ae_emit_pending(arith_enc *ae, int bit)
{
    /* Emit `bit` then `pending` copies of its opposite,
     * batched into the 32-bit accumulator: the bit sequence
     * and the 32-bit flush points (hence every emitted byte
     * and the err behaviour at the cap) are exactly the
     * per-bit ae_emit sequence's. */
    uint64_t total = ae->pending + 1;
    int first = 1;
    ae->pending = 0;
    while (total > 0) {
        int room = 32 - ae->nbits;
        uint64_t take = total < (uint64_t)room ? total
                                               : (uint64_t)room;
        uint64_t bits;
        if (bit) {
            /* 1 followed by zeros, or all zeros. */
            bits = first ? (1ull << (take - 1)) : 0;
        } else {
            /* 0 followed by ones, or all ones. */
            bits = first ? ((1ull << (take - 1)) - 1)
                         : ((take == 64) ? ~0ull
                                         : ((1ull << take) - 1));
        }
        ae->acc = (ae->acc << take) | bits;
        ae->nbits += (int)take;
        total -= take;
        first = 0;
        if (ae->nbits == 32) {
            if (ae->pos + 4 > ae->cap) {
                ae->err = 1;
            } else {
                ae->out[ae->pos++] = (uint8_t)(ae->acc >> 24);
                ae->out[ae->pos++] = (uint8_t)(ae->acc >> 16);
                ae->out[ae->pos++] = (uint8_t)(ae->acc >> 8);
                ae->out[ae->pos++] = (uint8_t)ae->acc;
            }
            ae->acc = 0;
            ae->nbits = 0;
            if (ae->err)
                return;
        }
    }
}

/* Mode 4 adaptation rate by count (slower schedule). */
static const uint8_t adapt_rate4[256] = { 1, 2, 2, 3, 3, 3, 3, 3, 3, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6 };

/* Mode 3 adaptation rate by per-context symbol count
 * (the mode-3 rate thresholds, tabulated). */
static const uint8_t adapt_rate3[256] = { 1, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 4, 4, 4, 4, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6 };

static AUDIO_ALWAYS_INLINE int adapt5_mix(int p, int pp, int c)
{
    /* Same k = 2/4/12 by count as the format defines, but
     * with the divisor a compile-time constant in each arm
     * (v0.57 speed only): (k*p+pp)/(k+1) with runtime k
     * emitted a hardware divide per coded bit. Integer
     * division by 3/5/13 here is exact, so the mixed
     * probability -- and every output byte -- is unchanged. */
    return c < 4 ? (2 * p + pp) / 3
           : c < 16 ? (4 * p + pp) / 5
                    : (12 * p + pp) / 13;
}

/* Encoder-side ae_bit, specialised per entropy mode: the
 * probability update is exactly the format's (fixed
 * rate 5 in mode 2, count-based rate in mode 3, same
 * clamps); the decoder's ad_bit2/3/4 below apply
 * the same updates. */
/* The caller passes the parent context and the lower-bit
 * rate bump explicitly: both are closed forms of the
 * call site's history variables (flag parent = base + pc,
 * sign = base + 8 + pc * 3 + prev sign class, class =
 * base + 32 + min(pos, 11), lower = base + 44 +
 * (min(dist, 6) * 2 + hi) * 5 + min(bit pos, 4), with
 * base 1008 in mode 4 and 1536 in mode 5; the bump is 1
 * exactly at the lower-bit call site, whose contexts are
 * the [448, 1008) / [976, 1536) ranges). That removes
 * the parent table load and the context-range test from
 * every coded bit; the values are identical to the
 * tabulated parents and the range test used before
 * (checked entry by entry against both tables), so the
 * emitted bytes are unchanged. Modes 2/3 ignore both. */
#define AE_BIT_FN(NAME, MODE)                                         \
    static AUDIO_ALWAYS_INLINE uint32_t NAME(arith_enc *ae, adapt_state *st, int ctx,     \
                     int par, int bump, int bit, int v098)            \
    {                                                                 \
        uint64_t range = (uint64_t)ae->high - ae->low + 1;            \
        uint32_t w = st->pc[ctx];                                     \
        int p = (int)(w & 0xffffu);                                   \
        int c = (int)(w >> 16);                                       \
        uint32_t wp = MODE >= 4 ? st->pc[par] : 0;                    \
        int mp = MODE == 5 || MODE == 6 ? adapt5_mix(p, (int)(wp & 0xffffu), c) \
                 : MODE == 4 || MODE == 7                                          \
                     ? (p * 4 + (int)(wp & 0xffffu)) / 5              \
                     : p;                                             \
        uint32_t split = ae->low +                                    \
            (uint32_t)((range * (uint64_t)(4096 - mp)) >> 12);        \
        if (bit == 0)                                                 \
            ae->high = split - 1;                                     \
        else                                                          \
            ae->low = split;                                          \
        if (MODE >= 4) {                                              \
            int rate = adapt_rate4[c] + bump;                        \
            if (bit)                                                  \
                p += ((4096 - p) >> rate) + 1;                        \
            else                                                      \
                p -= (p >> rate) + 1;                                 \
        } else if (MODE == 3) {                                       \
            int rate = adapt_rate3[c];                                \
            if (bit)                                                  \
                p += (4096 - p) >> rate;                              \
            else                                                      \
                p -= p >> rate;                                       \
        } else if (bit) {                                             \
            p += (4096 - p) >> ADAPT_RATE;                            \
        } else {                                                      \
            p -= p >> ADAPT_RATE;                                     \
        }                                                             \
        if (p < 16)                                                   \
            p = 16;                                                   \
        if (p > 4080)                                                 \
            p = 4080;                                                 \
        st->pc[ctx] = (uint32_t)p |                                   \
                      ((uint32_t)(MODE == 2 ? c                       \
                                   : c < 255 ? c + 1 : 255)           \
                       << 16);                                        \
        if (MODE >= 4) {                                              \
            int c2 = (int)(wp >> 16);                                 \
            int p2 = (int)(wp & 0xffffu);                             \
            if (bit)                                                  \
                p2 += (4096 - p2) >> adapt_rate4[c2];                 \
            else                                                      \
                p2 -= p2 >> adapt_rate4[c2];                          \
            if (p2 < 16)                                              \
                p2 = 16;                                              \
            if (p2 > 4080)                                            \
                p2 = 4080;                                            \
            st->pc[par] = (uint32_t)p2 |                              \
                          ((uint32_t)(c2 < 255 ? c2 + 1 : 255)        \
                           << 16);                                    \
        }                                                             \
        for (;;) {                                                    \
            if (ae->high < 0x80000000u) {                             \
                if (v098 && ae->pending == 0)                         \
                    ae_emit(ae, 0);                                   \
                else                                                  \
                    ae_emit_pending(ae, 0);                           \
            } else if (ae->low >= 0x80000000u) {                      \
                if (v098 && ae->pending == 0)                         \
                    ae_emit(ae, 1);                                   \
                else                                                  \
                    ae_emit_pending(ae, 1);                           \
                ae->low -= 0x80000000u;                               \
                ae->high -= 0x80000000u;                              \
            } else if (ae->low >= 0x40000000u &&                      \
                       ae->high < 0xc0000000u) {                      \
                ae->pending++;                                        \
                ae->low -= 0x40000000u;                               \
                ae->high -= 0x40000000u;                              \
            } else {                                                  \
                break;                                                \
            }                                                         \
            ae->low <<= 1;                                            \
            ae->high = (ae->high << 1) | 1u;                          \
        }                                                             \
        (void)v098;                                                   \
        return 0;                                                     \
    }
AE_BIT_FN(ae_bit2, 2)
AE_BIT_FN(ae_bit3, 3)
AE_BIT_FN(ae_bit4, 4)
AE_BIT_FN(ae_bit5, 5)
AE_BIT_FN(ae_bit6, 6)
AE_BIT_FN(ae_bit7, 7)
#undef AE_BIT_FN

/* ---- Exact adaptive trial costing (v0.62, encode speed
 * only) ----
 * A trial encode of every predictor candidate is the
 * dominant encode cost at levels 2-7, yet only the
 * winning candidate's bytes are ever used. The costing
 * pass below runs the identical residual/context/
 * probability-update sequence as encode_channel_adaptive
 * but accumulates the ideal code length
 * B = sum(-log2(q_bit)) in fixed point (scale 2^20,
 * table below) instead of running the arithmetic coder.
 * The finished arithmetic length L in bits satisfies
 * B_true < L <= B_true + 2 (the interval width after
 * renormalisation is the product of the split
 * probabilities times 2^(emitted+pending bits), and
 * the flush adds pending + 2 bits); the code below
 * uses a 4-bit margin. B_true uses the split
 * probabilities
 * q0 = floor(range*(4096-mp)/4096)/range, q1 = 1-q0,
 * and range > 2^30 after renormalisation, so
 * |q - mp/4096| <= 2^-30 and each term of B differs
 * from -log2(mp/4096) by at most 2^-30*256/ln2
 * < 0.4 fixed-point units; table rounding adds at most
 * 0.5 units per bit, so B is within one unit per coded
 * bit of B_true). That gives a proven interval
 * [lo, hi] for the finished substream length (header +
 * length uvarint + warmup + ceil(L/8)), a few bytes
 * wide. The caller costs every candidate, then encodes
 * only candidates that could still win given the
 * intervals and the exact lengths seen so far, applying
 * the same acceptance rules (win bound, write-through
 * delta rejection, strict-< with earliest candidate on
 * ties) as the encode-everything path, so the emitted
 * payload is byte-identical. Costed-but-not-encoded
 * candidates contribute a proven lower bound lo-1 to
 * the adaptive cache. Costing aborts early once a lower
 * bound on the finished length exceeds the caller's
 * limit, exactly like the trial encode's win-bound
 * abort. */
static const uint32_t adapt_logtab[4097] = {
    0, 12582912, 11534336, 10920958, 10485760, 10148194, 9872382, 9639187, 9437184, 9259005, 9099618, 8955435,
    8823806, 8702720, 8590611, 8486240, 8388608, 8296897, 8210429, 8128637, 8051042, 7977233, 7906859, 7839613,
    7775230, 7713476, 7654144, 7597051, 7542035, 7488950, 7437664, 7388061, 7340032, 7293481, 7248321, 7204469,
    7161853, 7120404, 7080061, 7040766, 7002466, 6965112, 6928657, 6893061, 6858283, 6824287, 6791037, 6758503,
    6726654, 6695462, 6664900, 6634943, 6605568, 6576752, 6548475, 6520717, 6493459, 6466684, 6440374, 6414514,
    6389088, 6364083, 6339485, 6315280, 6291456, 6268002, 6244905, 6222156, 6199745, 6177660, 6155893, 6134435,
    6113277, 6092411, 6071828, 6051522, 6031485, 6011710, 5992190, 5972919, 5953890, 5935097, 5916536, 5898199,
    5880081, 5862178, 5844485, 5826996, 5809707, 5792613, 5775711, 5758995, 5742461, 5726107, 5709927, 5693919,
    5678078, 5662402, 5646886, 5631528, 5616324, 5601271, 5586367, 5571608, 5556992, 5542515, 5528176, 5513972,
    5499899, 5485956, 5472141, 5458451, 5444883, 5431436, 5418108, 5404895, 5391798, 5378812, 5365938, 5353172,
    5340512, 5327958, 5315507, 5303158, 5290909, 5278758, 5266704, 5254745, 5242880, 5231107, 5219426, 5207833,
    5196329, 5184912, 5173580, 5162333, 5151169, 5140086, 5129084, 5118161, 5107317, 5096550, 5085859, 5075243,
    5064701, 5054232, 5043835, 5033508, 5023252, 5013065, 5002946, 4992895, 4982909, 4972989, 4963134, 4953343,
    4943614, 4933948, 4924343, 4914798, 4905314, 4895889, 4886521, 4877212, 4867960, 4858763, 4849623, 4840537,
    4831505, 4822527, 4813602, 4804730, 4795909, 4787139, 4778420, 4769751, 4761131, 4752560, 4744037, 4735562,
    4727135, 4718754, 4710419, 4702130, 4693885, 4685686, 4677531, 4669420, 4661351, 4653326, 4645343, 4637402,
    4629502, 4621644, 4613826, 4606048, 4598310, 4590611, 4582952, 4575331, 4567748, 4560203, 4552695, 4545225,
    4537791, 4530393, 4523032, 4515706, 4508416, 4501160, 4493939, 4486753, 4479600, 4472481, 4465396, 4458343,
    4451323, 4444336, 4437380, 4430457, 4423565, 4416704, 4409875, 4403076, 4396307, 4389569, 4382860, 4376181,
    4369532, 4362911, 4356319, 4349756, 4343222, 4336715, 4330236, 4323785, 4317362, 4310965, 4304596, 4298253,
    4291936, 4285646, 4279382, 4273144, 4266931, 4260744, 4254582, 4248445, 4242333, 4236245, 4230182, 4224143,
    4218128, 4212137, 4206169, 4200225, 4194304, 4188406, 4182531, 4176679, 4170850, 4165042, 4159257, 4153494,
    4147753, 4142034, 4136336, 4130660, 4125004, 4119370, 4113757, 4108164, 4102593, 4097041, 4091510, 4085999,
    4080508, 4075037, 4069585, 4064153, 4058741, 4053348, 4047974, 4042619, 4037283, 4031965, 4026667, 4021387,
    4016125, 4010881, 4005656, 4000448, 3995259, 3990087, 3984932, 3979796, 3974676, 3969574, 3964489, 3959421,
    3954370, 3949336, 3944319, 3939318, 3934333, 3929365, 3924413, 3919478, 3914558, 3909654, 3904767, 3899895,
    3895038, 3890197, 3885372, 3880562, 3875767, 3870987, 3866222, 3861473, 3856738, 3852018, 3847313, 3842622,
    3837945, 3833284, 3828636, 3824003, 3819384, 3814778, 3810187, 3805610, 3801047, 3796497, 3791961, 3787438,
    3782929, 3778434, 3773951, 3769482, 3765026, 3760584, 3756154, 3751737, 3747333, 3742942, 3738563, 3734197,
    3729844, 3725503, 3721175, 3716859, 3712555, 3708263, 3703984, 3699717, 3695461, 3691218, 3686986, 3682767,
    3678559, 3674362, 3670178, 3666004, 3661843, 3657692, 3653554, 3649426, 3645309, 3641204, 3637110, 3633027,
    3628955, 3624894, 3620844, 3616804, 3612775, 3608757, 3604750, 3600753, 3596767, 3592791, 3588826, 3584871,
    3580926, 3576992, 3573068, 3569154, 3565250, 3561356, 3557472, 3553598, 3549734, 3545880, 3542035, 3538201,
    3534376, 3530560, 3526755, 3522959, 3519172, 3515395, 3511627, 3507868, 3504119, 3500379, 3496649, 3492927,
    3489215, 3485512, 3481817, 3478132, 3474456, 3470789, 3467130, 3463481, 3459840, 3456208, 3452584, 3448969,
    3445363, 3441766, 3438177, 3434596, 3431024, 3427460, 3423905, 3420358, 3416820, 3413289, 3409767, 3406253,
    3402747, 3399249, 3395760, 3392278, 3388804, 3385339, 3381881, 3378431, 3374989, 3371555, 3368128, 3364710,
    3361299, 3357895, 3354500, 3351112, 3347731, 3344358, 3340993, 3337635, 3334284, 3330941, 3327605, 3324277,
    3320956, 3317642, 3314335, 3311036, 3307743, 3304458, 3301180, 3297910, 3294646, 3291389, 3288139, 3284896,
    3281660, 3278431, 3275209, 3271994, 3268786, 3265584, 3262389, 3259201, 3256020, 3252845, 3249677, 3246515,
    3243360, 3240212, 3237070, 3233935, 3230806, 3227684, 3224568, 3221458, 3218355, 3215258, 3212168, 3209084,
    3206006, 3202934, 3199869, 3196810, 3193757, 3190710, 3187669, 3184634, 3181606, 3178583, 3175567, 3172556,
    3169552, 3166553, 3163561, 3160574, 3157593, 3154618, 3151649, 3148686, 3145728, 3142776, 3139830, 3136890,
    3133955, 3131026, 3128103, 3125186, 3122274, 3119367, 3116466, 3113571, 3110681, 3107797, 3104918, 3102045,
    3099177, 3096315, 3093458, 3090606, 3087760, 3084919, 3082084, 3079253, 3076428, 3073609, 3070794, 3067985,
    3065181, 3062382, 3059588, 3056800, 3054017, 3051238, 3048465, 3045697, 3042934, 3040176, 3037423, 3034675,
    3031932, 3029194, 3026461, 3023733, 3021009, 3018291, 3015577, 3012869, 3010165, 3007466, 3004772, 3002082,
    2999398, 2996718, 2994043, 2991372, 2988707, 2986046, 2983389, 2980738, 2978091, 2975448, 2972811, 2970177,
    2967549, 2964925, 2962305, 2959690, 2957080, 2954474, 2951872, 2949275, 2946683, 2944094, 2941511, 2938931,
    2936356, 2933786, 2931220, 2928658, 2926100, 2923547, 2920998, 2918453, 2915913, 2913377, 2910845, 2908318,
    2905794, 2903275, 2900760, 2898249, 2895743, 2893240, 2890742, 2888247, 2885757, 2883271, 2880789, 2878311,
    2875837, 2873367, 2870902, 2868440, 2865982, 2863528, 2861078, 2858633, 2856191, 2853753, 2851319, 2848888,
    2846462, 2844040, 2841621, 2839207, 2836796, 2834389, 2831986, 2829586, 2827191, 2824799, 2822411, 2820027,
    2817646, 2815270, 2812897, 2810527, 2808162, 2805800, 2803442, 2801087, 2798737, 2796389, 2794046, 2791706,
    2789369, 2787037, 2784708, 2782382, 2780060, 2777742, 2775427, 2773115, 2770808, 2768503, 2766202, 2763905,
    2761611, 2759321, 2757034, 2754751, 2752471, 2750194, 2747921, 2745651, 2743385, 2741122, 2738862, 2736606,
    2734353, 2732104, 2729858, 2727615, 2725375, 2723139, 2720906, 2718677, 2716450, 2714227, 2712008, 2709791,
    2707578, 2705368, 2703161, 2700957, 2698757, 2696560, 2694366, 2692175, 2689987, 2687803, 2685621, 2683443,
    2681268, 2679096, 2676927, 2674762, 2672599, 2670439, 2668283, 2666129, 2663979, 2661832, 2659687, 2657546,
    2655408, 2653273, 2651141, 2649012, 2646885, 2644762, 2642642, 2640525, 2638410, 2636299, 2634191, 2632085,
    2629983, 2627883, 2625786, 2623693, 2621602, 2619514, 2617428, 2615346, 2613267, 2611190, 2609116, 2607046,
    2604978, 2602912, 2600850, 2598790, 2596733, 2594679, 2592628, 2590580, 2588534, 2586491, 2584451, 2582414,
    2580379, 2578347, 2576318, 2574291, 2572268, 2570247, 2568228, 2566212, 2564199, 2562189, 2560181, 2558176,
    2556174, 2554174, 2552177, 2550183, 2548191, 2546202, 2544215, 2542231, 2540250, 2538271, 2536295, 2534321,
    2532350, 2530382, 2528416, 2526453, 2524492, 2522533, 2520578, 2518625, 2516674, 2514726, 2512780, 2510837,
    2508896, 2506958, 2505022, 2503089, 2501158, 2499230, 2497304, 2495380, 2493459, 2491541, 2489625, 2487711,
    2485800, 2483891, 2481984, 2480080, 2478179, 2476279, 2474383, 2472488, 2470596, 2468706, 2466819, 2464934,
    2463051, 2461170, 2459292, 2457417, 2455543, 2453672, 2451803, 2449937, 2448073, 2446211, 2444351, 2442494,
    2440639, 2438786, 2436936, 2435087, 2433241, 2431398, 2429556, 2427717, 2425880, 2424045, 2422213, 2420382,
    2418554, 2416728, 2414905, 2413083, 2411264, 2409447, 2407632, 2405819, 2404008, 2402200, 2400393, 2398589,
    2396787, 2394987, 2393190, 2391394, 2389601, 2387809, 2386020, 2384233, 2382448, 2380665, 2378884, 2377106,
    2375329, 2373555, 2371782, 2370012, 2368244, 2366477, 2364713, 2362951, 2361191, 2359433, 2357677, 2355923,
    2354171, 2352421, 2350673, 2348927, 2347184, 2345442, 2343702, 2341964, 2340228, 2338495, 2336763, 2335033,
    2333305, 2331579, 2329855, 2328133, 2326413, 2324695, 2322979, 2321265, 2319552, 2317842, 2316134, 2314427,
    2312723, 2311020, 2309319, 2307620, 2305924, 2304229, 2302536, 2300844, 2299155, 2297468, 2295782, 2294098,
    2292417, 2290737, 2289059, 2287382, 2285708, 2284036, 2282365, 2280696, 2279029, 2277364, 2275701, 2274039,
    2272380, 2270722, 2269066, 2267411, 2265759, 2264108, 2262460, 2260813, 2259167, 2257524, 2255882, 2254242,
    2252604, 2250968, 2249334, 2247701, 2246070, 2244440, 2242813, 2241187, 2239563, 2237941, 2236320, 2234702,
    2233084, 2231469, 2229855, 2228244, 2226633, 2225025, 2223418, 2221813, 2220210, 2218608, 2217008, 2215410,
    2213813, 2212218, 2210625, 2209033, 2207444, 2205855, 2204269, 2202684, 2201101, 2199519, 2197939, 2196361,
    2194784, 2193209, 2191636, 2190064, 2188494, 2186926, 2185359, 2183794, 2182230, 2180668, 2179108, 2177549,
    2175992, 2174436, 2172882, 2171330, 2169779, 2168230, 2166682, 2165136, 2163592, 2162049, 2160508, 2158968,
    2157430, 2155893, 2154358, 2152825, 2151293, 2149763, 2148234, 2146706, 2145181, 2143656, 2142134, 2140613,
    2139093, 2137575, 2136058, 2134543, 2133030, 2131518, 2130007, 2128498, 2126991, 2125485, 2123980, 2122477,
    2120976, 2119476, 2117977, 2116480, 2114985, 2113490, 2111998, 2110507, 2109017, 2107529, 2106042, 2104557,
    2103073, 2101590, 2100110, 2098630, 2097152, 2095675, 2094200, 2092727, 2091254, 2089783, 2088314, 2086846,
    2085379, 2083914, 2082450, 2080988, 2079527, 2078068, 2076610, 2075153, 2073698, 2072244, 2070791, 2069340,
    2067890, 2066442, 2064995, 2063550, 2062105, 2060663, 2059221, 2057781, 2056342, 2054905, 2053469, 2052035,
    2050601, 2049170, 2047739, 2046310, 2044882, 2043456, 2042030, 2040607, 2039184, 2037763, 2036343, 2034925,
    2033508, 2032092, 2030677, 2029264, 2027852, 2026442, 2025033, 2023625, 2022218, 2020813, 2019409, 2018006,
    2016605, 2015205, 2013806, 2012409, 2011012, 2009618, 2008224, 2006832, 2005441, 2004051, 2002662, 2001275,
    1999889, 1998504, 1997121, 1995739, 1994358, 1992978, 1991600, 1990223, 1988847, 1987472, 1986099, 1984727,
    1983356, 1981986, 1980618, 1979251, 1977885, 1976520, 1975157, 1973794, 1972433, 1971073, 1969715, 1968358,
    1967001, 1965646, 1964293, 1962940, 1961589, 1960239, 1958890, 1957542, 1956196, 1954850, 1953506, 1952164,
    1950822, 1949481, 1948142, 1946804, 1945467, 1944131, 1942796, 1941463, 1940131, 1938800, 1937470, 1936141,
    1934813, 1933487, 1932162, 1930838, 1929515, 1928193, 1926872, 1925553, 1924235, 1922917, 1921601, 1920286,
    1918973, 1917660, 1916349, 1915038, 1913729, 1912421, 1911114, 1909808, 1908504, 1907200, 1905898, 1904596,
    1903296, 1901997, 1900699, 1899402, 1898107, 1896812, 1895518, 1894226, 1892935, 1891644, 1890355, 1889067,
    1887780, 1886495, 1885210, 1883926, 1882644, 1881362, 1880082, 1878802, 1877524, 1876247, 1874971, 1873696,
    1872422, 1871149, 1869877, 1868607, 1867337, 1866069, 1864801, 1863535, 1862269, 1861005, 1859742, 1858479,
    1857218, 1855958, 1854699, 1853441, 1852184, 1850928, 1849673, 1848419, 1847167, 1845915, 1844664, 1843414,
    1842166, 1840918, 1839671, 1838426, 1837181, 1835938, 1834695, 1833454, 1832213, 1830974, 1829735, 1828498,
    1827261, 1826026, 1824791, 1823558, 1822326, 1821094, 1819864, 1818634, 1817406, 1816179, 1814952, 1813727,
    1812502, 1811279, 1810057, 1808835, 1807615, 1806395, 1805177, 1803959, 1802743, 1801527, 1800312, 1799099,
    1797886, 1796674, 1795464, 1794254, 1793045, 1791837, 1790631, 1789425, 1788220, 1787016, 1785813, 1784611,
    1783410, 1782210, 1781010, 1779812, 1778615, 1777418, 1776223, 1775029, 1773835, 1772643, 1771451, 1770260,
    1769070, 1767882, 1766694, 1765507, 1764321, 1763136, 1761951, 1760768, 1759586, 1758405, 1757224, 1756045,
    1754866, 1753688, 1752511, 1751335, 1750161, 1748986, 1747813, 1746641, 1745470, 1744299, 1743130, 1741961,
    1740793, 1739627, 1738461, 1737296, 1736132, 1734968, 1733806, 1732645, 1731484, 1730324, 1729166, 1728008,
    1726851, 1725695, 1724539, 1723385, 1722232, 1721079, 1719927, 1718776, 1717626, 1716477, 1715329, 1714182,
    1713035, 1711890, 1710745, 1709601, 1708458, 1707316, 1706175, 1705034, 1703895, 1702756, 1701618, 1700481,
    1699345, 1698210, 1697075, 1695942, 1694809, 1693677, 1692546, 1691416, 1690286, 1689158, 1688030, 1686903,
    1685777, 1684652, 1683528, 1682404, 1681282, 1680160, 1679039, 1677919, 1676799, 1675681, 1674563, 1673446,
    1672330, 1671215, 1670101, 1668987, 1667874, 1666763, 1665651, 1664541, 1663432, 1662323, 1661215, 1660108,
    1659002, 1657896, 1656792, 1655688, 1654585, 1653483, 1652381, 1651281, 1650181, 1649082, 1647984, 1646886,
    1645790, 1644694, 1643599, 1642505, 1641411, 1640319, 1639227, 1638136, 1637045, 1635956, 1634867, 1633779,
    1632692, 1631606, 1630520, 1629435, 1628351, 1627268, 1626186, 1625104, 1624023, 1622943, 1621863, 1620785,
    1619707, 1618630, 1617553, 1616478, 1615403, 1614329, 1613256, 1612183, 1611111, 1610040, 1608970, 1607901,
    1606832, 1605764, 1604697, 1603630, 1602565, 1601500, 1600436, 1599372, 1598309, 1597247, 1596186, 1595126,
    1594066, 1593007, 1591949, 1590891, 1589834, 1588778, 1587723, 1586668, 1585615, 1584562, 1583509, 1582458,
    1581407, 1580356, 1579307, 1578258, 1577210, 1576163, 1575117, 1574071, 1573026, 1571981, 1570938, 1569895,
    1568852, 1567811, 1566770, 1565730, 1564691, 1563652, 1562614, 1561577, 1560540, 1559505, 1558470, 1557435,
    1556402, 1555369, 1554336, 1553305, 1552274, 1551244, 1550214, 1549186, 1548157, 1547130, 1546103, 1545078,
    1544052, 1543028, 1542004, 1540981, 1539958, 1538936, 1537915, 1536895, 1535875, 1534856, 1533838, 1532820,
    1531803, 1530787, 1529771, 1528756, 1527742, 1526728, 1525715, 1524703, 1523692, 1522681, 1521671, 1520661,
    1519652, 1518644, 1517636, 1516630, 1515623, 1514618, 1513613, 1512609, 1511605, 1510603, 1509600, 1508599,
    1507598, 1506598, 1505598, 1504600, 1503601, 1502604, 1501607, 1500611, 1499615, 1498620, 1497626, 1496632,
    1495639, 1494647, 1493655, 1492664, 1491674, 1490684, 1489695, 1488707, 1487719, 1486732, 1485745, 1484760,
    1483774, 1482790, 1481806, 1480823, 1479840, 1478858, 1477877, 1476896, 1475916, 1474936, 1473957, 1472979,
    1472002, 1471025, 1470049, 1469073, 1468098, 1467123, 1466150, 1465176, 1464204, 1463232, 1462261, 1461290,
    1460320, 1459351, 1458382, 1457414, 1456446, 1455479, 1454513, 1453547, 1452582, 1451618, 1450654, 1449690,
    1448728, 1447766, 1446804, 1445844, 1444883, 1443924, 1442965, 1442006, 1441049, 1440092, 1439135, 1438179,
    1437224, 1436269, 1435315, 1434361, 1433408, 1432456, 1431504, 1430553, 1429603, 1428653, 1427703, 1426755,
    1425807, 1424859, 1423912, 1422966, 1422020, 1421075, 1420130, 1419186, 1418243, 1417300, 1416358, 1415416,
    1414475, 1413534, 1412594, 1411655, 1410716, 1409778, 1408841, 1407904, 1406967, 1406031, 1405096, 1404161,
    1403227, 1402294, 1401361, 1400429, 1399497, 1398566, 1397635, 1396705, 1395775, 1394846, 1393918, 1392990,
    1392063, 1391136, 1390210, 1389285, 1388360, 1387435, 1386511, 1385588, 1384665, 1383743, 1382822, 1381901,
    1380980, 1380060, 1379141, 1378222, 1377304, 1376386, 1375469, 1374553, 1373637, 1372721, 1371806, 1370892,
    1369978, 1369065, 1368152, 1367240, 1366329, 1365418, 1364507, 1363597, 1362688, 1361779, 1360871, 1359963,
    1359056, 1358149, 1357243, 1356337, 1355432, 1354528, 1353624, 1352720, 1351817, 1350915, 1350013, 1349112,
    1348211, 1347311, 1346411, 1345512, 1344614, 1343716, 1342818, 1341921, 1341025, 1340129, 1339233, 1338339,
    1337444, 1336550, 1335657, 1334764, 1333872, 1332980, 1332089, 1331199, 1330308, 1329419, 1328530, 1327641,
    1326753, 1325866, 1324979, 1324092, 1323206, 1322321, 1321436, 1320551, 1319668, 1318784, 1317901, 1317019,
    1316137, 1315256, 1314375, 1313495, 1312615, 1311736, 1310857, 1309979, 1309101, 1308224, 1307347, 1306471,
    1305595, 1304720, 1303845, 1302971, 1302097, 1301224, 1300351, 1299479, 1298608, 1297736, 1296866, 1295996,
    1295126, 1294257, 1293388, 1292520, 1291652, 1290785, 1289919, 1289052, 1288187, 1287321, 1286457, 1285593,
    1284729, 1283866, 1283003, 1282141, 1281279, 1280418, 1279557, 1278697, 1277837, 1276978, 1276119, 1275261,
    1274403, 1273545, 1272689, 1271832, 1270976, 1270121, 1269266, 1268412, 1267558, 1266704, 1265851, 1264999,
    1264147, 1263295, 1262444, 1261593, 1260743, 1259894, 1259044, 1258196, 1257348, 1256500, 1255653, 1254806,
    1253960, 1253114, 1252268, 1251423, 1250579, 1249735, 1248892, 1248049, 1247206, 1246364, 1245522, 1244681,
    1243841, 1243000, 1242161, 1241321, 1240483, 1239644, 1238806, 1237969, 1237132, 1236296, 1235460, 1234624,
    1233789, 1232954, 1232120, 1231286, 1230453, 1229620, 1228788, 1227956, 1227125, 1226294, 1225463, 1224633,
    1223804, 1222974, 1222146, 1221317, 1220490, 1219662, 1218835, 1218009, 1217183, 1216358, 1215532, 1214708,
    1213884, 1213060, 1212237, 1211414, 1210591, 1209769, 1208948, 1208127, 1207306, 1206486, 1205666, 1204847,
    1204028, 1203210, 1202392, 1201575, 1200758, 1199941, 1199125, 1198309, 1197494, 1196679, 1195864, 1195050,
    1194237, 1193424, 1192611, 1191799, 1190987, 1190176, 1189365, 1188554, 1187744, 1186935, 1186126, 1185317,
    1184508, 1183701, 1182893, 1182086, 1181279, 1180473, 1179668, 1178862, 1178057, 1177253, 1176449, 1175645,
    1174842, 1174039, 1173237, 1172435, 1171634, 1170833, 1170032, 1169232, 1168432, 1167633, 1166834, 1166035,
    1165237, 1164439, 1163642, 1162845, 1162049, 1161253, 1160457, 1159662, 1158868, 1158073, 1157279, 1156486,
    1155693, 1154900, 1154108, 1153316, 1152525, 1151734, 1150943, 1150153, 1149363, 1148574, 1147785, 1146996,
    1146208, 1145421, 1144633, 1143846, 1143060, 1142274, 1141488, 1140703, 1139918, 1139134, 1138350, 1137566,
    1136783, 1136000, 1135218, 1134436, 1133654, 1132873, 1132092, 1131312, 1130532, 1129752, 1128973, 1128194,
    1127416, 1126638, 1125860, 1125083, 1124306, 1123530, 1122754, 1121978, 1121203, 1120428, 1119654, 1118880,
    1118106, 1117333, 1116560, 1115788, 1115016, 1114244, 1113473, 1112702, 1111932, 1111162, 1110392, 1109623,
    1108854, 1108085, 1107317, 1106550, 1105782, 1105015, 1104249, 1103483, 1102717, 1101952, 1101187, 1100422,
    1099658, 1098894, 1098130, 1097367, 1096605, 1095842, 1095080, 1094319, 1093558, 1092797, 1092037, 1091277,
    1090517, 1089758, 1088999, 1088240, 1087482, 1086725, 1085967, 1085210, 1084454, 1083698, 1082942, 1082186,
    1081431, 1080677, 1079922, 1079168, 1078415, 1077662, 1076909, 1076156, 1075404, 1074653, 1073901, 1073150,
    1072400, 1071650, 1070900, 1070150, 1069401, 1068652, 1067904, 1067156, 1066409, 1065661, 1064914, 1064168,
    1063422, 1062676, 1061931, 1061186, 1060441, 1059697, 1058953, 1058209, 1057466, 1056723, 1055981, 1055239,
    1054497, 1053755, 1053014, 1052274, 1051534, 1050794, 1050054, 1049315, 1048576, 1047838, 1047099, 1046362,
    1045624, 1044887, 1044151, 1043414, 1042678, 1041943, 1041207, 1040472, 1039738, 1039004, 1038270, 1037536,
    1036803, 1036071, 1035338, 1034606, 1033874, 1033143, 1032412, 1031682, 1030951, 1030221, 1029492, 1028763,
    1028034, 1027305, 1026577, 1025849, 1025122, 1024395, 1023668, 1022941, 1022215, 1021490, 1020764, 1020039,
    1019314, 1018590, 1017866, 1017142, 1016419, 1015696, 1014974, 1014251, 1013529, 1012808, 1012087, 1011366,
    1010645, 1009925, 1009205, 1008486, 1007766, 1007048, 1006329, 1005611, 1004893, 1004176, 1003459, 1002742,
    1002025, 1001309, 1000594, 999878, 999163, 998448, 997734, 997020, 996306, 995593, 994880, 994167,
    993454, 992742, 992031, 991319, 990608, 989897, 989187, 988477, 987767, 987058, 986349, 985640,
    984932, 984224, 983516, 982809, 982101, 981395, 980688, 979982, 979276, 978571, 977866, 977161,
    976457, 975753, 975049, 974345, 973642, 972939, 972237, 971535, 970833, 970132, 969430, 968730,
    968029, 967329, 966629, 965929, 965230, 964531, 963833, 963134, 962436, 961739, 961042, 960345,
    959648, 958952, 958256, 957560, 956865, 956170, 955475, 954780, 954086, 953393, 952699, 952006,
    951313, 950621, 949928, 949237, 948545, 947854, 947163, 946472, 945782, 945092, 944402, 943713,
    943024, 942335, 941647, 940959, 940271, 939583, 938896, 938209, 937523, 936837, 936151, 935465,
    934780, 934095, 933410, 932726, 932042, 931358, 930675, 929992, 929309, 928626, 927944, 927262,
    926581, 925899, 925218, 924538, 923857, 923177, 922497, 921818, 921139, 920460, 919782, 919103,
    918425, 917748, 917070, 916393, 915717, 915040, 914364, 913688, 913013, 912338, 911663, 910988,
    910314, 909640, 908966, 908293, 907620, 906947, 906274, 905602, 904930, 904259, 903588, 902917,
    902246, 901575, 900905, 900235, 899566, 898897, 898228, 897559, 896891, 896223, 895555, 894888,
    894220, 893554, 892887, 892221, 891555, 890889, 890224, 889559, 888894, 888229, 887565, 886901,
    886237, 885574, 884911, 884248, 883586, 882924, 882262, 881600, 880939, 880278, 879617, 878957,
    878296, 877636, 876977, 876318, 875659, 875000, 874341, 873683, 873025, 872368, 871710, 871053,
    870397, 869740, 869084, 868428, 867773, 867117, 866462, 865808, 865153, 864499, 863845, 863191,
    862538, 861885, 861232, 860580, 859928, 859276, 858624, 857973, 857322, 856671, 856020, 855370,
    854720, 854070, 853421, 852772, 852123, 851475, 850826, 850178, 849531, 848883, 848236, 847589,
    846942, 846296, 845650, 845004, 844359, 843713, 843068, 842424, 841779, 841135, 840491, 839848,
    839204, 838561, 837919, 837276, 836634, 835992, 835350, 834709, 834068, 833427, 832786, 832146,
    831506, 830866, 830226, 829587, 828948, 828310, 827671, 827033, 826395, 825757, 825120, 824483,
    823846, 823210, 822573, 821937, 821301, 820666, 820031, 819396, 818761, 818127, 817493, 816859,
    816225, 815592, 814959, 814326, 813693, 813061, 812429, 811797, 811166, 810534, 809903, 809273,
    808642, 808012, 807382, 806752, 806123, 805494, 804865, 804236, 803608, 802980, 802352, 801724,
    801097, 800470, 799843, 799217, 798591, 797964, 797339, 796713, 796088, 795463, 794838, 794214,
    793590, 792966, 792342, 791719, 791095, 790472, 789850, 789227, 788605, 787983, 787362, 786740,
    786119, 785498, 784878, 784257, 783637, 783017, 782398, 781778, 781159, 780540, 779922, 779303,
    778685, 778067, 777450, 776833, 776215, 775599, 774982, 774366, 773750, 773134, 772518, 771903,
    771288, 770673, 770058, 769444, 768830, 768216, 767603, 766989, 766376, 765763, 765151, 764538,
    763926, 763315, 762703, 762092, 761481, 760870, 760259, 759649, 759039, 758429, 757819, 757210,
    756601, 755992, 755383, 754775, 754167, 753559, 752951, 752344, 751736, 751129, 750523, 749916,
    749310, 748704, 748098, 747493, 746888, 746283, 745678, 745073, 744469, 743865, 743261, 742658,
    742055, 741451, 740849, 740246, 739644, 739042, 738440, 737838, 737237, 736636, 736035, 735434,
    734834, 734233, 733634, 733034, 732434, 731835, 731236, 730637, 730039, 729441, 728842, 728245,
    727647, 727050, 726453, 725856, 725259, 724663, 724067, 723471, 722875, 722279, 721684, 721089,
    720494, 719900, 719306, 718712, 718118, 717524, 716931, 716338, 715745, 715152, 714560, 713967,
    713375, 712784, 712192, 711601, 711010, 710419, 709829, 709238, 708648, 708058, 707469, 706879,
    706290, 705701, 705112, 704524, 703935, 703347, 702759, 702172, 701585, 700997, 700410, 699824,
    699237, 698651, 698065, 697479, 696894, 696308, 695723, 695138, 694554, 693969, 693385, 692801,
    692217, 691634, 691051, 690468, 689885, 689302, 688720, 688138, 687556, 686974, 686392, 685811,
    685230, 684649, 684069, 683488, 682908, 682328, 681748, 681169, 680590, 680011, 679432, 678853,
    678275, 677697, 677119, 676541, 675963, 675386, 674809, 674232, 673656, 673079, 672503, 671927,
    671351, 670776, 670200, 669625, 669050, 668476, 667901, 667327, 666753, 666179, 665606, 665032,
    664459, 663886, 663314, 662741, 662169, 661597, 661025, 660453, 659882, 659311, 658740, 658169,
    657599, 657028, 656458, 655888, 655319, 654749, 654180, 653611, 653042, 652473, 651905, 651337,
    650769, 650201, 649634, 649066, 648499, 647932, 647366, 646799, 646233, 645667, 645101, 644535,
    643970, 643405, 642840, 642275, 641710, 641146, 640582, 640018, 639454, 638891, 638327, 637764,
    637201, 636639, 636076, 635514, 634952, 634390, 633828, 633267, 632706, 632145, 631584, 631023,
    630463, 629903, 629343, 628783, 628223, 627664, 627105, 626546, 625987, 625429, 624870, 624312,
    623754, 623197, 622639, 622082, 621525, 620968, 620411, 619855, 619298, 618742, 618187, 617631,
    617075, 616520, 615965, 615410, 614856, 614301, 613747, 613193, 612639, 612086, 611532, 610979,
    610426, 609873, 609320, 608768, 608216, 607664, 607112, 606560, 606009, 605458, 604907, 604356,
    603805, 603255, 602705, 602155, 601605, 601055, 600506, 599957, 599408, 598859, 598310, 597762,
    597214, 596666, 596118, 595570, 595023, 594476, 593929, 593382, 592835, 592289, 591743, 591197,
    590651, 590105, 589560, 589014, 588469, 587925, 587380, 586835, 586291, 585747, 585203, 584660,
    584116, 583573, 583030, 582487, 581944, 581402, 580859, 580317, 579775, 579234, 578692, 578151,
    577610, 577069, 576528, 575987, 575447, 574907, 574367, 573827, 573287, 572748, 572209, 571670,
    571131, 570592, 570054, 569515, 568977, 568440, 567902, 567364, 566827, 566290, 565753, 565216,
    564680, 564143, 563607, 563071, 562535, 562000, 561464, 560929, 560394, 559859, 559325, 558790,
    558256, 557722, 557188, 556654, 556121, 555588, 555054, 554521, 553989, 553456, 552924, 552392,
    551860, 551328, 550796, 550265, 549733, 549202, 548671, 548141, 547610, 547080, 546550, 546020,
    545490, 544960, 544431, 543902, 543373, 542844, 542315, 541787, 541258, 540730, 540202, 539675,
    539147, 538620, 538092, 537565, 537039, 536512, 535986, 535459, 534933, 534407, 533882, 533356,
    532831, 532305, 531780, 531256, 530731, 530207, 529682, 529158, 528634, 528111, 527587, 527064,
    526541, 526018, 525495, 524972, 524450, 523927, 523405, 522883, 522362, 521840, 521319, 520797,
    520276, 519756, 519235, 518714, 518194, 517674, 517154, 516634, 516115, 515595, 515076, 514557,
    514038, 513519, 513001, 512483, 511964, 511446, 510929, 510411, 509894, 509376, 508859, 508342,
    507826, 507309, 506793, 506276, 505760, 505244, 504729, 504213, 503698, 503183, 502668, 502153,
    501638, 501124, 500610, 500095, 499581, 499068, 498554, 498041, 497527, 497014, 496502, 495989,
    495476, 494964, 494452, 493940, 493428, 492916, 492405, 491893, 491382, 490871, 490360, 489850,
    489339, 488829, 488319, 487809, 487299, 486789, 486280, 485771, 485262, 484753, 484244, 483735,
    483227, 482719, 482211, 481703, 481195, 480688, 480180, 479673, 479166, 478659, 478152, 477646,
    477139, 476633, 476127, 475621, 475116, 474610, 474105, 473600, 473095, 472590, 472085, 471580,
    471076, 470572, 470068, 469564, 469060, 468557, 468054, 467550, 467047, 466545, 466042, 465539,
    465037, 464535, 464033, 463531, 463029, 462528, 462027, 461525, 461024, 460524, 460023, 459522,
    459022, 458522, 458022, 457522, 457022, 456523, 456024, 455524, 455025, 454526, 454028, 453529,
    453031, 452533, 452035, 451537, 451039, 450542, 450044, 449547, 449050, 448553, 448056, 447560,
    447063, 446567, 446071, 445575, 445079, 444584, 444088, 443593, 443098, 442603, 442108, 441614,
    441119, 440625, 440131, 439637, 439143, 438649, 438156, 437663, 437169, 436676, 436184, 435691,
    435198, 434706, 434214, 433722, 433230, 432738, 432247, 431755, 431264, 430773, 430282, 429791,
    429301, 428810, 428320, 427830, 427340, 426850, 426360, 425871, 425381, 424892, 424403, 423914,
    423426, 422937, 422449, 421961, 421473, 420985, 420497, 420009, 419522, 419035, 418547, 418060,
    417574, 417087, 416600, 416114, 415628, 415142, 414656, 414170, 413685, 413199, 412714, 412229,
    411744, 411259, 410775, 410290, 409806, 409322, 408838, 408354, 407870, 407387, 406903, 406420,
    405937, 405454, 404971, 404488, 404006, 403524, 403042, 402560, 402078, 401596, 401114, 400633,
    400152, 399671, 399190, 398709, 398228, 397748, 397268, 396787, 396307, 395828, 395348, 394868,
    394389, 393910, 393430, 392952, 392473, 391994, 391516, 391037, 390559, 390081, 389603, 389125,
    388648, 388170, 387693, 387216, 386739, 386262, 385785, 385309, 384832, 384356, 383880, 383404,
    382928, 382453, 381977, 381502, 381027, 380552, 380077, 379602, 379127, 378653, 378179, 377705,
    377231, 376757, 376283, 375809, 375336, 374863, 374390, 373917, 373444, 372971, 372499, 372026,
    371554, 371082, 370610, 370138, 369667, 369195, 368724, 368253, 367782, 367311, 366840, 366369,
    365899, 365429, 364958, 364488, 364018, 363549, 363079, 362610, 362140, 361671, 361202, 360733,
    360265, 359796, 359328, 358859, 358391, 357923, 357455, 356988, 356520, 356053, 355585, 355118,
    354651, 354185, 353718, 353251, 352785, 352319, 351853, 351387, 350921, 350455, 349990, 349524,
    349059, 348594, 348129, 347664, 347199, 346735, 346270, 345806, 345342, 344878, 344414, 343950,
    343487, 343024, 342560, 342097, 341634, 341171, 340709, 340246, 339784, 339321, 338859, 338397,
    337935, 337474, 337012, 336551, 336089, 335628, 335167, 334706, 334246, 333785, 333325, 332864,
    332404, 331944, 331484, 331025, 330565, 330106, 329646, 329187, 328728, 328269, 327810, 327352,
    326893, 326435, 325977, 325519, 325061, 324603, 324145, 323688, 323230, 322773, 322316, 321859,
    321402, 320946, 320489, 320033, 319576, 319120, 318664, 318208, 317753, 317297, 316842, 316386,
    315931, 315476, 315021, 314566, 314112, 313657, 313203, 312749, 312295, 311841, 311387, 310933,
    310480, 310026, 309573, 309120, 308667, 308214, 307761, 307309, 306856, 306404, 305952, 305500,
    305048, 304596, 304144, 303693, 303241, 302790, 302339, 301888, 301437, 300987, 300536, 300086,
    299635, 299185, 298735, 298285, 297835, 297386, 296936, 296487, 296038, 295589, 295140, 294691,
    294242, 293794, 293345, 292897, 292449, 292001, 291553, 291105, 290657, 290210, 289763, 289315,
    288868, 288421, 287974, 287528, 287081, 286635, 286188, 285742, 285296, 284850, 284404, 283959,
    283513, 283068, 282623, 282177, 281732, 281288, 280843, 280398, 279954, 279509, 279065, 278621,
    278177, 277733, 277290, 276846, 276403, 275959, 275516, 275073, 274630, 274187, 273745, 273302,
    272860, 272418, 271975, 271533, 271092, 270650, 270208, 269767, 269325, 268884, 268443, 268002,
    267561, 267120, 266680, 266239, 265799, 265359, 264919, 264479, 264039, 263599, 263160, 262720,
    262281, 261842, 261403, 260964, 260525, 260086, 259648, 259209, 258771, 258333, 257895, 257457,
    257019, 256581, 256144, 255706, 255269, 254832, 254395, 253958, 253521, 253085, 252648, 252212,
    251775, 251339, 250903, 250467, 250032, 249596, 249160, 248725, 248290, 247855, 247420, 246985,
    246550, 246115, 245681, 245246, 244812, 244378, 243944, 243510, 243076, 242643, 242209, 241776,
    241343, 240909, 240476, 240043, 239611, 239178, 238745, 238313, 237881, 237449, 237017, 236585,
    236153, 235721, 235290, 234858, 234427, 233996, 233565, 233134, 232703, 232272, 231842, 231411,
    230981, 230551, 230121, 229691, 229261, 228831, 228402, 227972, 227543, 227114, 226685, 226256,
    225827, 225398, 224969, 224541, 224113, 223684, 223256, 222828, 222400, 221973, 221545, 221117,
    220690, 220263, 219836, 219408, 218982, 218555, 218128, 217702, 217275, 216849, 216423, 215997,
    215571, 215145, 214719, 214293, 213868, 213443, 213017, 212592, 212167, 211742, 211318, 210893,
    210468, 210044, 209620, 209196, 208772, 208348, 207924, 207500, 207077, 206653, 206230, 205807,
    205384, 204961, 204538, 204115, 203692, 203270, 202847, 202425, 202003, 201581, 201159, 200737,
    200316, 199894, 199473, 199051, 198630, 198209, 197788, 197367, 196946, 196526, 196105, 195685,
    195265, 194844, 194424, 194004, 193585, 193165, 192745, 192326, 191907, 191487, 191068, 190649,
    190230, 189812, 189393, 188974, 188556, 188138, 187720, 187301, 186884, 186466, 186048, 185630,
    185213, 184795, 184378, 183961, 183544, 183127, 182710, 182294, 181877, 181461, 181044, 180628,
    180212, 179796, 179380, 178964, 178549, 178133, 177718, 177302, 176887, 176472, 176057, 175642,
    175228, 174813, 174398, 173984, 173570, 173156, 172741, 172327, 171914, 171500, 171086, 170673,
    170259, 169846, 169433, 169020, 168607, 168194, 167782, 167369, 166956, 166544, 166132, 165720,
    165308, 164896, 164484, 164072, 163661, 163249, 162838, 162427, 162015, 161604, 161193, 160783,
    160372, 159961, 159551, 159141, 158730, 158320, 157910, 157500, 157090, 156681, 156271, 155862,
    155452, 155043, 154634, 154225, 153816, 153407, 152999, 152590, 152182, 151773, 151365, 150957,
    150549, 150141, 149733, 149325, 148918, 148510, 148103, 147696, 147288, 146881, 146474, 146068,
    145661, 145254, 144848, 144441, 144035, 143629, 143223, 142817, 142411, 142005, 141600, 141194,
    140789, 140384, 139978, 139573, 139168, 138763, 138359, 137954, 137550, 137145, 136741, 136337,
    135932, 135528, 135125, 134721, 134317, 133914, 133510, 133107, 132703, 132300, 131897, 131494,
    131092, 130689, 130286, 129884, 129481, 129079, 128677, 128275, 127873, 127471, 127069, 126668,
    126266, 125865, 125463, 125062, 124661, 124260, 123859, 123458, 123058, 122657, 122257, 121856,
    121456, 121056, 120656, 120256, 119856, 119456, 119057, 118657, 118258, 117858, 117459, 117060,
    116661, 116262, 115863, 115465, 115066, 114668, 114269, 113871, 113473, 113075, 112677, 112279,
    111881, 111484, 111086, 110689, 110292, 109894, 109497, 109100, 108703, 108307, 107910, 107513,
    107117, 106720, 106324, 105928, 105532, 105136, 104740, 104344, 103949, 103553, 103158, 102762,
    102367, 101972, 101577, 101182, 100787, 100392, 99998, 99603, 99209, 98815, 98420, 98026,
    97632, 97238, 96845, 96451, 96057, 95664, 95270, 94877, 94484, 94091, 93698, 93305,
    92912, 92520, 92127, 91735, 91342, 90950, 90558, 90166, 89774, 89382, 88990, 88598,
    88207, 87815, 87424, 87033, 86642, 86251, 85860, 85469, 85078, 84687, 84297, 83906,
    83516, 83126, 82736, 82346, 81956, 81566, 81176, 80786, 80397, 80008, 79618, 79229,
    78840, 78451, 78062, 77673, 77284, 76896, 76507, 76119, 75730, 75342, 74954, 74566,
    74178, 73790, 73402, 73015, 72627, 72240, 71852, 71465, 71078, 70691, 70304, 69917,
    69530, 69144, 68757, 68371, 67984, 67598, 67212, 66826, 66440, 66054, 65668, 65283,
    64897, 64512, 64126, 63741, 63356, 62971, 62586, 62201, 61816, 61431, 61047, 60662,
    60278, 59894, 59509, 59125, 58741, 58357, 57974, 57590, 57206, 56823, 56439, 56056,
    55673, 55290, 54907, 54524, 54141, 53758, 53376, 52993, 52611, 52228, 51846, 51464,
    51082, 50700, 50318, 49936, 49554, 49173, 48791, 48410, 48029, 47647, 47266, 46885,
    46504, 46124, 45743, 45362, 44982, 44601, 44221, 43841, 43461, 43081, 42701, 42321,
    41941, 41561, 41182, 40802, 40423, 40044, 39664, 39285, 38906, 38527, 38149, 37770,
    37391, 37013, 36634, 36256, 35878, 35500, 35122, 34744, 34366, 33988, 33610, 33233,
    32855, 32478, 32101, 31723, 31346, 30969, 30592, 30215, 29839, 29462, 29086, 28709,
    28333, 27956, 27580, 27204, 26828, 26452, 26077, 25701, 25325, 24950, 24574, 24199,
    23824, 23449, 23074, 22699, 22324, 21949, 21574, 21200, 20825, 20451, 20076, 19702,
    19328, 18954, 18580, 18206, 17833, 17459, 17085, 16712, 16338, 15965, 15592, 15219,
    14846, 14473, 14100, 13727, 13355, 12982, 12610, 12237, 11865, 11493, 11121, 10749,
    10377, 10005, 9633, 9262, 8890, 8519, 8147, 7776, 7405, 7034, 6663, 6292,
    5921, 5550, 5179, 4809, 4438, 4068, 3698, 3328, 2958, 2588, 2218, 1848,
    1478, 1108, 739, 369, 0,
};

#define COST_BIT_FN(NAME, MODE)                                      \
    static AUDIO_ALWAYS_INLINE uint32_t NAME(arith_enc *ae,          \
                                         adapt_state *st, int ctx,   \
                                         int par, int bump,          \
                                         int bit, int v098)          \
    {                                                                \
        uint32_t w = st->pc[ctx];                                    \
        int p = (int)(w & 0xffffu);                                  \
        int c = (int)(w >> 16);                                      \
        uint32_t wp = MODE >= 4 ? st->pc[par] : 0;                   \
        int mp = MODE == 5 || MODE == 6 ? adapt5_mix(p, (int)(wp & 0xffffu), c) \
                 : MODE == 4 || MODE == 7                                         \
                     ? (p * 4 + (int)(wp & 0xffffu)) / 5             \
                     : p;                                            \
        uint32_t lg = adapt_logtab[bit ? mp : 4096 - mp];            \
        if (!v098) {                                                 \
            ae->acc += lg;                                           \
            ae->pending++;                                           \
        }                                                            \
        if (MODE >= 4) {                                             \
            int rate = adapt_rate4[c] + bump;                        \
            if (bit)                                                 \
                p += ((4096 - p) >> rate) + 1;                       \
            else                                                     \
                p -= (p >> rate) + 1;                                \
        } else if (MODE == 3) {                                      \
            int rate = adapt_rate3[c];                               \
            if (bit)                                                 \
                p += (4096 - p) >> rate;                             \
            else                                                     \
                p -= p >> rate;                                      \
        } else if (bit) {                                            \
            p += (4096 - p) >> ADAPT_RATE;                           \
        } else {                                                     \
            p -= p >> ADAPT_RATE;                                    \
        }                                                            \
        if (p < 16)                                                  \
            p = 16;                                                  \
        if (p > 4080)                                                \
            p = 4080;                                                \
        st->pc[ctx] = (uint32_t)p |                                  \
                      ((uint32_t)(MODE == 2 ? c                      \
                                   : c < 255 ? c + 1 : 255)          \
                       << 16);                                       \
        if (MODE >= 4) {                                             \
            int c2 = (int)(wp >> 16);                                \
            int p2 = (int)(wp & 0xffffu);                            \
            if (bit)                                                 \
                p2 += (4096 - p2) >> adapt_rate4[c2];                \
            else                                                     \
                p2 -= p2 >> adapt_rate4[c2];                         \
            if (p2 < 16)                                             \
                p2 = 16;                                             \
            if (p2 > 4080)                                           \
                p2 = 4080;                                           \
            st->pc[par] = (uint32_t)p2 |                             \
                          ((uint32_t)(c2 < 255 ? c2 + 1 : 255)       \
                           << 16);                                    \
        }                                                             \
        return v098 ? lg : 0;                                        \
    }
COST_BIT_FN(cost_bit2, 2)
COST_BIT_FN(cost_bit3, 3)
COST_BIT_FN(cost_bit4, 4)
COST_BIT_FN(cost_bit5, 5)
COST_BIT_FN(cost_bit6, 6)
COST_BIT_FN(cost_bit7, 7)
#undef COST_BIT_FN

/* Shared parent banks for fused costing (v0.96, encode
 * speed only). In a fused pair/quad walk every mode
 * sees the same residual sequence, and the parent
 * update rule is the same for modes 4-7 (rate
 * adapt_rate4[count], no bump, no minimum step, same
 * clamps), so parent entries whose index depends only
 * on quantities the modes share evolve identically in
 * every mode that is still live:
 *   class parent (index cpos) and lower parent (lctx):
 *     identical in modes 4, 5, 7 and 6;
 *   flag parent (pc) and sign parent (pc, s1):
 *     identical in modes 4+5 (pc cap 7) and in 7+6
 *     (pc cap 11).
 * Initial values also match (2048, except the class
 * parents' 1536/1024/768/512). A fused walk therefore
 * keeps one shared copy of each such parent bank,
 * steps it once per coded bit instead of once per
 * mode, and passes the pre-update parent probability
 * pp to cost_bit_np below, which performs exactly the
 * context update and ideal-length accumulation of
 * cost_bit. A mode that aborts never reads its parent
 * bank again, so the shared bank continuing for the
 * live modes is exact; a mode dead from the start
 * likewise never reads it. Every returned interval,
 * result code and resid4 fill is identical to the
 * unfused/shared-bank-free walk, so output is
 * byte-identical at every level.
 * ZVX_V096_PARSHARE=0 disables sharing (A/B toggle). */
static int v096_parshare(void)
{
    const char *e = getenv("ZVX_V096_PARSHARE");
    return !(e != NULL && e[0] == '0');
}

/* Register-resident costing accumulators (v0.98, encode
 * speed only). cost_bit/cost_bit_np used to accumulate
 * the ideal length into ae->acc and count coded bits in
 * ae->pending: two memory read-modify-writes per coded
 * bit, in every fused costing walk. With v098 set they
 * return the ideal-length term instead and the walks
 * accumulate into locals; the coded-bit count is added
 * once per residual (1 for a zero residual, 2*bl+1 for a
 * nonzero one -- exactly the number of cost_bit calls
 * that residual makes, flag/sign/class/lower). The
 * accumulated sums, the abort checks (same residuals,
 * same values) and every returned interval are therefore
 * identical, so output is byte-identical at every level.
 * ZVX_V098_COSTACC=0 restores the memory accumulation
 * (A/B toggle; read once per thread). */
static int v098_costacc(void)
{
    static _Thread_local int tog = -1;
    if (tog < 0) {
        const char *e = getenv("ZVX_V098_COSTACC");
        tog = !(e != NULL && e[0] == '0');
    }
    return tog;
}

/* Pitch fast paths for every coupling (v0.98, encode
 * speed only). The exact integer proxy walks and the
 * AVX-512 dot/q0/LS forms (v0.87) were gated to the
 * segmented couplings >= 12 that cycle targeted; their
 * exactness arguments (integer proxy = 8x the double
 * proxy, exact-integer dot, runtime-bounded exact
 * double sums) do not depend on the coupling, so every
 * pitch trial now takes them. ZVX_V098_PITCHFAST=0
 * restores the coupling >= 12 gate (A/B toggle; read
 * once per thread). */
static int v098_pitchfast(void)
{
    static _Thread_local int tog = -1;
    if (tog < 0) {
        const char *e = getenv("ZVX_V098_PITCHFAST");
        tog = !(e != NULL && e[0] == '0');
    }
    return tog;
}

/* Step one shared parent entry for bit; returns the
 * parent probability before the update (the pp the
 * modes mix with for this bit). */
static AUDIO_ALWAYS_INLINE int cost_par_step(uint32_t *e,
                                             int bit)
{
    uint32_t w = *e;
    int p = (int)(w & 0xffffu);
    int c = (int)(w >> 16);
    int p2 = p;
    if (bit)
        p2 += (4096 - p2) >> adapt_rate4[c];
    else
        p2 -= p2 >> adapt_rate4[c];
    if (p2 < 16)
        p2 = 16;
    if (p2 > 4080)
        p2 = 4080;
    *e = (uint32_t)p2 |
         ((uint32_t)(c < 255 ? c + 1 : 255) << 16);
    return p;
}

/* Shared banks: flag/sign for one pc cap (flag [0,8)
 * or [0,12), sign after it) and class/lower (class
 * [0,12), lower [12,82)). */
static void cost_par_init_fs(uint32_t *par, int n)
{
    int i;
    for (i = 0; i < n; i++)
        par[i] = 2048;
}
static void cost_par_init_cl(uint32_t *par)
{
    int i;
    for (i = 0; i < 12; i++)
        par[i] = (uint32_t)(i == 0 ? 1536 : i == 1 ? 1024
                            : i == 2 ? 768 : 512);
    for (i = 12; i < 82; i++)
        par[i] = 2048;
}

#define COST_BIT_NP_FN(NAME, MODE)                                  \
    static AUDIO_ALWAYS_INLINE uint32_t NAME(arith_enc *ae,         \
                                         adapt_state *st, int ctx,  \
                                         int pp, int bump, int bit, \
                                         int v098)                  \
    {                                                               \
        uint32_t w = st->pc[ctx];                                   \
        int p = (int)(w & 0xffffu);                                 \
        int c = (int)(w >> 16);                                     \
        int mp = MODE == 5 || MODE == 6                             \
                     ? adapt5_mix(p, pp, c)                         \
                     : (p * 4 + pp) / 5;                            \
        uint32_t lg = adapt_logtab[bit ? mp : 4096 - mp];           \
        if (!v098) {                                                \
            ae->acc += lg;                                          \
            ae->pending++;                                          \
        }                                                           \
        {                                                           \
            int rate = adapt_rate4[c] + bump;                       \
            if (bit)                                                \
                p += ((4096 - p) >> rate) + 1;                      \
            else                                                    \
                p -= (p >> rate) + 1;                               \
        }                                                           \
        if (p < 16)                                                 \
            p = 16;                                                 \
        if (p > 4080)                                               \
            p = 4080;                                               \
        st->pc[ctx] = (uint32_t)p |                                 \
                      ((uint32_t)(c < 255 ? c + 1 : 255) << 16);    \
        return v098 ? lg : 0;                                       \
    }
COST_BIT_NP_FN(cost_bit4_np, 4)
COST_BIT_NP_FN(cost_bit5_np, 5)
COST_BIT_NP_FN(cost_bit6_np, 6)
COST_BIT_NP_FN(cost_bit7_np, 7)
#undef COST_BIT_NP_FN

static size_t ae_finish(arith_enc *ae)
{
    ae->pending++;
    if (ae->low < 0x40000000u)
        ae_emit_pending(ae, 0);
    else
        ae_emit_pending(ae, 1);
    if (ae->err)
        return 0;
    if (ae->nbits > 0) {
        int bytes = (ae->nbits + 7) / 8, k;
        if (ae->pos + (size_t)bytes > ae->cap) {
            ae->err = 1;
            return 0;
        }
        ae->acc <<= bytes * 8 - ae->nbits;
        for (k = bytes - 1; k >= 0; k--)
            ae->out[ae->pos++] = (uint8_t)(ae->acc >> (8 * k));
        ae->acc = 0;
        ae->nbits = 0;
    }
    return ae->pos;
}

typedef struct {
    const uint8_t *data;
    size_t len;      /* arithmetic stream length */
    size_t bitpos;   /* next bit to read (may exceed len*8) */
    uint32_t low, high, value;
    uint64_t bitbuf; /* upcoming bits, MSB first */
    int bitcnt;      /* valid bits in bitbuf (incl. padding) */
    size_t bytepos;  /* next byte to load into bitbuf */
} arith_dec;

/* Same bit sequence as reading data[bitpos] MSB-first with
 * zero padding past the end; bits are buffered 64 at a
 * time (padding bytes past len load as zero). */
static AUDIO_ALWAYS_INLINE int ad_next_bit(arith_dec *ad)
{
    int bit;
    if (ad->bitcnt == 0) {
        uint64_t buf = 0;
        int k;
        for (k = 0; k < 8; k++) {
            buf <<= 8;
            if (ad->bytepos < ad->len)
                buf |= ad->data[ad->bytepos];
            ad->bytepos++;
        }
        ad->bitbuf = buf;
        ad->bitcnt = 64;
    }
    bit = (int)(ad->bitbuf >> 63);
    ad->bitbuf <<= 1;
    ad->bitcnt--;
    ad->bitpos++;
    return bit;
}

static void ad_init(arith_dec *ad, const uint8_t *data, size_t len)
{
    int i;
    ad->data = data;
    ad->len = len;
    ad->bitpos = 0;
    ad->low = 0;
    ad->high = 0xffffffffu;
    ad->value = 0;
    ad->bitbuf = 0;
    ad->bitcnt = 0;
    ad->bytepos = 0;
    for (i = 0; i < 32; i++)
        ad->value = (ad->value << 1) | (uint32_t)ad_next_bit(ad);
}

#if AUDIO_HAVE_AVX2_RT
/* AVX2/FMA LPC prediction for the adaptive decode loop
 * (v0.64 decode speed only). coef_rev[i] = coef[order-1-i]
 * as double, so tap blocks load x and coef in the same
 * order. Every product coef*x is an integer below 2^39 in
 * magnitude (int16 coef, |x| < 2^25) and every partial sum
 * an integer below 2^45, so each FMA and the horizontal
 * sum are exact in double and the int64 result is
 * identical to predict_r's integer sum (same argument as
 * lpc_hist_avx2). */
static __attribute__((target("avx2,fma"))) int64_t
predict_lpc_avx2(const int32_t *x, size_t idx,
                 const double *coef_rev, int order, int shift,
                 int round_lpc)
{
    __m256d acc0 = _mm256_setzero_pd();
    __m256d acc1 = _mm256_setzero_pd();
    __m256d acc2 = _mm256_setzero_pd();
    __m256d acc3 = _mm256_setzero_pd();
    int j = 0;
    for (; j + 16 <= order; j += 16) {
        const int32_t *xp = x + idx - 4 - (size_t)j;
        const double *cp = coef_rev + (order - j - 4);
        acc0 = _mm256_fmadd_pd(
            _mm256_cvtepi32_pd(_mm_loadu_si128(
                (const __m128i *)xp)),
            _mm256_loadu_pd(cp), acc0);
        acc1 = _mm256_fmadd_pd(
            _mm256_cvtepi32_pd(_mm_loadu_si128(
                (const __m128i *)(xp - 4))),
            _mm256_loadu_pd(cp - 4), acc1);
        acc2 = _mm256_fmadd_pd(
            _mm256_cvtepi32_pd(_mm_loadu_si128(
                (const __m128i *)(xp - 8))),
            _mm256_loadu_pd(cp - 8), acc2);
        acc3 = _mm256_fmadd_pd(
            _mm256_cvtepi32_pd(_mm_loadu_si128(
                (const __m128i *)(xp - 12))),
            _mm256_loadu_pd(cp - 12), acc3);
    }
    for (; j + 4 <= order; j += 4) {
        acc0 = _mm256_fmadd_pd(
            _mm256_cvtepi32_pd(_mm_loadu_si128(
                (const __m128i *)(x + idx - 4 - (size_t)j))),
            _mm256_loadu_pd(coef_rev + (order - j - 4)), acc0);
    }
    {
        __m256d acc = _mm256_add_pd(_mm256_add_pd(acc0, acc1),
                                    _mm256_add_pd(acc2, acc3));
        __m128d lo = _mm256_castpd256_pd128(acc);
        __m128d hi = _mm256_extractf128_pd(acc, 1);
        __m128d s2 = _mm_add_pd(lo, hi);
        double sum = _mm_cvtsd_f64(s2) +
                     _mm_cvtsd_f64(_mm_shuffle_pd(s2, s2, 1));
        int64_t isum = (int64_t)sum;
        for (; j < order; j++)
            isum += (int64_t)coef_rev[order - 1 - j] *
                    x[idx - 1 - (size_t)j];
        if (round_lpc && shift > 0)
            isum += 1ll << (shift - 1);
        return floor_shift(isum, shift);
    }
}
#else
static int64_t predict_lpc_avx2(const int32_t *x, size_t idx,
                                const double *coef_rev, int order,
                                int shift, int round_lpc)
{
    (void)x; (void)idx; (void)coef_rev; (void)order;
    (void)shift; (void)round_lpc;
    return 0; /* never called: setup returns 0 */
}
#endif

/* Fill coef_rev (reversed LPC coefficients as double) and
 * return 1 when the AVX2/FMA prediction above may be used
 * for this channel, else 0 (scalar predict_r). */
static int adapt_coef_rev_setup(const int16_t *coef, int order,
                                int type, double *coef_rev)
{
#if AUDIO_HAVE_AVX2_RT
    if (type >= 4 && order >= 8 && audio_cpu_avx2_fma()) {
        int j;
        for (j = 0; j < order; j++)
            coef_rev[j] = coef[order - 1 - j];
        return 1;
    }
#else
    (void)coef;
    (void)order;
    (void)type;
    (void)coef_rev;
#endif
    return 0;
}

/* Adaptive residual decode loop, one noinline function per
 * entropy mode (v0.64 decode speed only). This loop used to
 * be inlined into zvx_audio_decode for all four modes at
 * once: the parent index was tabulated and the mode 4
 * mix (4*p + p_parent)/5 already compiled to a magic-
 * multiply, but the combined function spilled the
 * arithmetic-decoder state and context history to the
 * stack on every coded bit. Here the decoder state and
 * the context array live in locals for the whole channel,
 * the parent context and lower-bit rate bump come from
 * the call site's closed forms (as in ae_bit/cost_bit;
 * exact even on corrupt streams, where the class/lower
 * walks cap at the same positions the tables encode),
 * renormalisation shifts a single 64-bit window (value +
 * next stream bits; E1/E2 need no subtraction, the shift
 * discards the common top bit), the class context walks
 * incrementally, and LPC prediction uses the exact
 * AVX2/FMA form above when available; the bit sequence,
 * probability updates, renormalisation and every corrupt-
 * input verdict (including ad->bitpos, written back on
 * both exits) are exactly the old loop's. Returns 0, or
 * -1 on a corrupt stream (class run > 33 or a sample out
 * of range), where the old loop jumped to `done`. */
#define AD_BIT_LOCAL(MODE, CTX, PAR, BUMP, OUT)                                  \
    do {                                                              \
        int ctx_ = (CTX);                                             \
        uint64_t range_ = (uint64_t)d_high - d_low + 1;               \
        uint32_t w_ = pcarr[ctx_];                                    \
        int p_ = (int)(w_ & 0xffffu);                                 \
        int c_ = (int)(w_ >> 16);                                     \
        int par_ = (PAR);                                             \
        uint32_t wp_ = MODE >= 4 ? pcarr[par_] : 0;                   \
        int mp_ = MODE == 5 || MODE == 6                              \
                      ? adapt5_mix(p_, (int)(wp_ & 0xffffu), c_)      \
                  : MODE == 4 || MODE == 7                                         \
                      ? (p_ * 4 + (int)(wp_ & 0xffffu)) / 5           \
                      : p_;                                           \
        uint32_t split_ = d_low +                                     \
            (uint32_t)((range_ * (uint64_t)(4096 - mp_)) >> 12);      \
        int bit_;                                                     \
        if ((uint32_t)(d_win >> 32) < split_) {                                       \
            bit_ = 0;                                                 \
            d_high = split_ - 1;                                      \
        } else {                                                      \
            bit_ = 1;                                                 \
            d_low = split_;                                           \
        }                                                             \
        if (MODE >= 4) {                                              \
            int rate_ = adapt_rate4[c_] + (BUMP);                       \
            if (bit_)                                                 \
                p_ += ((4096 - p_) >> rate_) + 1;                     \
            else                                                      \
                p_ -= (p_ >> rate_) + 1;                              \
        } else if (MODE == 3) {                                       \
            int rate_ = adapt_rate3[c_];                              \
            if (bit_)                                                 \
                p_ += (4096 - p_) >> rate_;                           \
            else                                                      \
                p_ -= p_ >> rate_;                                    \
        } else if (bit_) {                                            \
            p_ += (4096 - p_) >> ADAPT_RATE;                          \
        } else {                                                      \
            p_ -= p_ >> ADAPT_RATE;                                   \
        }                                                             \
        if (p_ < 16)                                                  \
            p_ = 16;                                                  \
        if (p_ > 4080)                                                \
            p_ = 4080;                                                \
        pcarr[ctx_] = (uint32_t)p_ |                                  \
                      ((uint32_t)(MODE == 2 ? c_                      \
                                   : c_ < 255 ? c_ + 1 : 255)         \
                       << 16);                                        \
        if (MODE >= 4) {                                              \
            int c2_ = (int)(wp_ >> 16);                               \
            int p2_ = (int)(wp_ & 0xffffu);                           \
            if (bit_)                                                 \
                p2_ += (4096 - p2_) >> adapt_rate4[c2_];              \
            else                                                      \
                p2_ -= p2_ >> adapt_rate4[c2_];                       \
            if (p2_ < 16)                                             \
                p2_ = 16;                                             \
            if (p2_ > 4080)                                           \
                p2_ = 4080;                                           \
            pcarr[par_] = (uint32_t)p2_ |                             \
                          ((uint32_t)(c2_ < 255 ? c2_ + 1 : 255)      \
                           << 16);                                    \
        }                                                             \
        for (;;) {                                                    \
            /* E1/E2 (same half) need no subtraction: the 32-bit       \
             * shifts discard the common top bit, exactly the old     \
             * subtract-then-shift. E3 subtracts the quarter. */      \
            if ((d_low ^ d_high) < 0x80000000u) {                     \
            } else if (d_low >= 0x40000000u &&                        \
                       d_high < 0xc0000000u) {                        \
                d_low -= 0x40000000u;                                 \
                d_high -= 0x40000000u;                                \
                d_win -= 0x40000000ull << 32;                         \
            } else {                                                  \
                break;                                                \
            }                                                         \
            d_low <<= 1;                                              \
            d_high = (d_high << 1) | 1u;                              \
            d_win <<= 1;                                              \
            if (--d_bitcnt == 0) {                                    \
                uint32_t buf_ = 0;                                    \
                int k_;                                               \
                for (k_ = 0; k_ < 4; k_++) {                          \
                    buf_ <<= 8;                                       \
                    if (d_bytepos < d_len)                            \
                        buf_ |= d_data[d_bytepos];                    \
                    d_bytepos++;                                      \
                }                                                     \
                d_win |= buf_;                                        \
                d_bitcnt = 32;                                        \
            }                                                         \
        }                                                             \
        (OUT) = bit_;                                                 \
    } while (0)

#define ADAPT_DEC_FN(NAME, MODE, PITCH)                               \
    static AUDIO_NOINLINE int NAME(arith_dec *ad, adapt_state *st,    \
                                   int32_t *x, size_t rn, int order,  \
                                   int type, const int16_t *coef,     \
                                   int shift, int32_t lo, int32_t hi, \
                                   const int *pitch_lag,              \
                                   const int *pitch_gain,             \
                                   int pitch_seg_shift)               \
    {                                                                 \
        uint32_t *pcarr = st->pc;                                     \
        const uint8_t *d_data = ad->data;                             \
        size_t d_len = ad->len;                                       \
        size_t d_bitpos = ad->bitpos;                                 \
        size_t d_bytepos = ad->bytepos;                               \
        uint32_t d_low = ad->low, d_high = ad->high;                  \
        /* 64-bit window: high 32 bits are the decoder value,        \
         * low 32 the next stream bits; a renormalisation shift      \
         * is one 64-bit shift. d_bitcnt counts valid bits in        \
         * the low half (ad_init left 32 buffered bits, which        \
         * become the low half; bitpos is recovered at the end      \
         * as bytepos*8 - bitcnt, exactly the old count). */         \
        uint64_t d_win = ((uint64_t)ad->value << 32) |                \
                         (uint32_t)(ad->bitbuf >> 32);                \
        int d_bitcnt = ad->bitcnt;                                    \
        int pc = 0, pc2 = 0, zpat = 15, s1 = 1, s2 = 1, s3 = 1;       \
        size_t i;                                                     \
        double coef_rev[AUDIO_MAX_ORDER4];                            \
        int use_avx2 = adapt_coef_rev_setup(coef, order, type,        \
                                            coef_rev);                \
        int rc = 0;                                                   \
        int64_t fhist[PITCH ? 8192 : 1];                              \
        (void)pitch_lag; (void)pitch_gain;                            \
        for (i = 0; i < rn; i++) {                                    \
            size_t idx = (size_t)order + i;                           \
            int64_t r;                                                \
            int pc_next = 0;                                          \
            int flag_bit;                                             \
            AD_BIT_LOCAL(MODE,                                        \
                         MODE == 2 ? pc * 2 + ((zpat >> 3) & 1)       \
                         : MODE == 5 || MODE == 6                     \
                             ? (pc * 16 + zpat) * 2 + (pc2 >= 3)      \
                                   : pc * 16 + zpat,                  \
                         (MODE == 6 ? 2304 : MODE == 5 ? 1536 : MODE == 7 ? 1500 : 1008) + pc, 0,           \
                         flag_bit);                                   \
            if (flag_bit) {                                           \
                r = 0;                                                \
            } else {                                                  \
                int sign, blm1 = 0, j;                                \
                uint64_t m;                                           \
                int cbase = MODE == 5 || MODE == 6                     \
                    ? (MODE == 6 ? 1032 : 688) + (pc * 12) * 3 + (pc2 > pc ? 2 : pc2 < pc ? 0 : 1) \
                    : (MODE == 2 ? 64 : MODE == 7 ? 516 : 352) + pc * 12;               \
                int cstep = MODE == 5 || MODE == 6 ? 3 : 1;                        \
                int lbase = MODE == 6 ? 1464 + pc * 70                \
                            : MODE == 5 ? 976 + pc * 70                 \
                            : MODE == 2 ? 160 + pc * 14               \
                            : MODE == 7 ? 660 + pc * 70               \
                            : MODE >= 4 ? 448 + pc * 70               \
                                        : 448 + pc * 42;              \
                AD_BIT_LOCAL(MODE,                                    \
                             MODE == 2 ? 16 + pc * 3 + s1             \
                             : MODE == 5 || MODE == 6                     \
                                 ? (MODE == 6 ? 384 : 256) + (((pc * 3 + s1) * 3 + s2) * 3 + s3) * 2 + (pc2 >= 2) \
                                 : (MODE == 7 ? 192 : 128) + ((pc * 3 + s1) * 3 + s2) * 3 \
                                       + s3,                          \
                             (MODE == 6 ? 2316 : MODE == 5 ? 1544 : MODE == 7 ? 1512 : 1016) + pc * 3 + s1, \
                             0, sign);                                \
                {                                                     \
                    int class_ctx = cbase, cpos = 0;                  \
                for (;;) {                                            \
                    int class_bit;                                    \
                    AD_BIT_LOCAL(MODE, class_ctx,                     \
                                 (MODE == 6 ? 2352 : MODE == 5 ? 1568 : MODE == 7 ? 1548 : 1040) + cpos,    \
                                 0, class_bit);                       \
                    if (!class_bit)                                   \
                        break;                                        \
                    blm1++;                                           \
                    if (blm1 <= 11) {                                 \
                        class_ctx += cstep;                           \
                        cpos++;                                       \
                    }                                                 \
                    if (blm1 > 33) {                                  \
                        rc = -1;                                      \
                        goto out;                                     \
                    }                                                 \
                }                                                     \
                }                                                     \
                pc_next = blm1 + 1 > (MODE >= 6 ? 11 : 7) ? (MODE >= 6 ? 11 : 7) : blm1 + 1;                \
                m = 1ull << blm1;                                     \
                for (j = blm1 - 1; j >= 0; j--) {                     \
                    int dist = blm1 - 1 - j;                          \
                    int hi_bit = (int)((m >> (j + 1)) & 1u);          \
                    int b;                                            \
                    if (dist > 6)                                     \
                        dist = 6;                                     \
                    AD_BIT_LOCAL(MODE,                                \
                                 MODE == 2                            \
                                     ? lbase + (dist * 2 + hi_bit)    \
                                 : MODE >= 4                          \
                                     ? lbase + ((dist * 2 + hi_bit) * \
                                                5 + (j > 4 ? 4 : j))  \
                                     : lbase + (dist * 2 + hi_bit) *  \
                                               3 + (j > 2 ? 2 : j),   \
                                 (MODE == 6 ? 2364 : MODE == 5 ? 1580 : MODE == 7 ? 1560 : 1052) +          \
                                     (dist * 2 + hi_bit) * 5 +        \
                                     (j > 4 ? 4 : j),                 \
                                 1, b);                               \
                    if (b)                                            \
                        m |= 1ull << j;                               \
                }                                                     \
                r = sign ? (int64_t)m : -(int64_t)m;                  \
            }                                                         \
            {                                                         \
                int64_t e = r;                                        \
                int64_t val;                                          \
                if (PITCH) {                                          \
                    /* pitch_gain holds 3 gains per segment       \
                     * (f[i-lag+1], f[i-lag], f[i-lag-1]); a       \
                     * negative lag marks the 3-tap form (mode     \
                     * 13), which applies only for i > lag so      \
                     * all three history taps exist. Mode 12       \
                     * segments have only the centre gain. */       \
                    int lag = pitch_lag[idx >> pitch_seg_shift];     \
                    if (lag > 0) {                                    \
                        if (i >= (size_t)lag)                         \
                            e += floor_shift(                         \
                                (int64_t)pitch_gain[                  \
                                    (idx >> pitch_seg_shift) * 3 + 1] * \
                                    fhist[(i - (size_t)lag) &         \
                                          8191], 5);                  \
                    } else if (lag < 0) {                             \
                        size_t lg = (size_t)(-lag);                   \
                        if (i > lg) {                                 \
                            const int *g = pitch_gain +               \
                                           (idx >> pitch_seg_shift) * 3; \
                            e += floor_shift(                         \
                                (int64_t)g[0] *                       \
                                    fhist[(i - lg + 1) & 8191] +      \
                                (int64_t)g[1] *                       \
                                    fhist[(i - lg) & 8191] +          \
                                (int64_t)g[2] *                       \
                                    fhist[(i - lg - 1) & 8191], 5);   \
                        }                                             \
                    }                                                 \
                    fhist[i & 8191] = r;                              \
                }                                                     \
                val = (use_avx2                                       \
                           ? predict_lpc_avx2(                        \
                                 x, idx, coef_rev, order,             \
                                 shift, MODE >= 4)                    \
                           : predict_r(x, idx,                        \
                                       type == 6 ? 4 : type,          \
                                       coef, order, shift,            \
                                       MODE >= 4)) + e;               \
                if (val < lo || val > hi) {                           \
                    rc = -1;                                          \
                    goto out;                                         \
                }                                                     \
                x[idx] = (int32_t)val;                                \
            }                                                         \
            if (MODE >= 4) {                                          \
                pc2 = pc;                                             \
                pc = pc_next;                                         \
            } else {                                                  \
                int b = bitlen64(zigzag64(r));                        \
                pc = b > 7 ? 7 : b;                                   \
            }                                                         \
            zpat = (r == 0 ? 8 : 0) | (zpat >> 1);                    \
            s3 = s2;                                                  \
            s2 = s1;                                                  \
            s1 = r < 0 ? 0 : r == 0 ? 1 : 2;                          \
        }                                                             \
    out:                                                              \
        (void)d_bitpos;                                               \
        ad->bitpos = d_bytepos * 8 - (size_t)d_bitcnt;                \
        ad->bytepos = d_bytepos;                                      \
        ad->low = d_low;                                              \
        ad->high = d_high;                                            \
        ad->value = (uint32_t)(d_win >> 32);                          \
        ad->bitbuf = (uint64_t)(uint32_t)d_win << 32;                 \
        ad->bitcnt = d_bitcnt;                                        \
        return rc;                                                    \
    }
ADAPT_DEC_FN(adapt_dec2, 2, 0)
ADAPT_DEC_FN(adapt_dec3, 3, 0)
ADAPT_DEC_FN(adapt_dec4, 4, 0)
ADAPT_DEC_FN(adapt_dec5, 5, 0)
ADAPT_DEC_FN(adapt_dec6, 6, 0)
ADAPT_DEC_FN(adapt_dec7, 7, 0)
ADAPT_DEC_FN(adapt_dec_pitch4, 4, 1)
ADAPT_DEC_FN(adapt_dec_pitch7, 7, 1)
#undef ADAPT_DEC_FN

/* Segmented-adaptive decode (entropy mode 11, payload
 * v11): the mode 4/5 residual loop with the predictor
 * switching per segment (history runs across segment
 * boundaries; only the first segment has warmup, already
 * in x[0..order0)). Context state is continuous across
 * segments. Scalar prediction: segment predictors are
 * order <= 32 from the segment costing pool. */
#define ADAPT_DEC_SEG_FN(NAME, MODE, PITCH) \
    static AUDIO_NOINLINE int NAME(arith_dec *ad, adapt_state *st,    \
                                   int32_t *x, size_t n,              \
                                   size_t seg_len,                    \
                                   const adapt_cand *seg_cands,       \
                                   int32_t lo, int32_t hi, \
                                   const int *pitch_lag, \
                                   const int *pitch_gain) \
    {                                                                 \
        uint32_t *pcarr = st->pc;                                     \
        const uint8_t *d_data = ad->data;                             \
        size_t d_len = ad->len;                                       \
        size_t d_bitpos = ad->bitpos;                                 \
        size_t d_bytepos = ad->bytepos;                               \
        uint32_t d_low = ad->low, d_high = ad->high;                  \
        uint64_t d_win = ((uint64_t)ad->value << 32) |                \
                         (uint32_t)(ad->bitbuf >> 32);                \
        int d_bitcnt = ad->bitcnt;                                    \
        int pc = 0, pc2 = 0, zpat = 15, s1 = 1, s2 = 1, s3 = 1;       \
        size_t idx, cur_si = 0, seg_end = seg_len;                    \
        double coef_rev[AUDIO_MAX_ORDER4];                            \
        int use_avx2;                                                 \
        int rc = 0;                                                   \
        int64_t fhist[PITCH ? 8192 : 1]; \
        (void)pitch_lag; (void)pitch_gain; \
        use_avx2 = adapt_coef_rev_setup(seg_cands[0].coef,            \
                                        seg_cands[0].order,           \
                                        seg_cands[0].type, coef_rev); \
        for (idx = (size_t)seg_cands[0].order; idx < n; idx++) {      \
            const adapt_cand *sc;                                     \
            if (idx >= seg_end) {                                     \
                cur_si = idx / seg_len;                               \
                seg_end = (cur_si + 1) * seg_len;                     \
                sc = &seg_cands[cur_si];                              \
                use_avx2 = adapt_coef_rev_setup(sc->coef, sc->order,  \
                                                sc->type, coef_rev);  \
            }                                                         \
            sc = &seg_cands[cur_si];                                  \
            int64_t r;                                                \
            int pc_next = 0;                                          \
            int flag_bit;                                             \
            AD_BIT_LOCAL(MODE,                                        \
                         MODE == 5 || MODE == 6                     \
                             ? (pc * 16 + zpat) * 2 + (pc2 >= 3)      \
                                 : pc * 16 + zpat,                    \
                         (MODE == 6 ? 2304 : MODE == 5 ? 1536 : MODE == 7 ? 1500 : 1008) + pc, 0,           \
                         flag_bit);                                   \
            if (flag_bit) {                                           \
                r = 0;                                                \
            } else {                                                  \
                int sign, blm1 = 0, j;                                \
                uint64_t m;                                           \
                int cbase = MODE == 5 || MODE == 6                     \
                    ? (MODE == 6 ? 1032 : 688) + (pc * 12) * 3 + (pc2 > pc ? 2 : pc2 < pc ? 0 : 1) \
                    : (MODE == 7 ? 516 : 352) + pc * 12;                                  \
                int cstep = MODE == 5 || MODE == 6 ? 3 : 1;                        \
                int lbase = MODE == 6 ? 1464 + pc * 70                \
                            : MODE == 5 ? 976 + pc * 70                 \
                            : MODE == 7 ? 660 + pc * 70               \
                                      : 448 + pc * 70;                \
                AD_BIT_LOCAL(MODE,                                    \
                             MODE == 5 || MODE == 6                     \
                                 ? (MODE == 6 ? 384 : 256) + (((pc * 3 + s1) * 3 + s2) * 3 + s3) * 2 + (pc2 >= 2) \
                                 : (MODE == 7 ? 192 : 128) + ((pc * 3 + s1) * 3 + s2) * 3 \
                                       + s3,                          \
                             (MODE == 6 ? 2316 : MODE == 5 ? 1544 : MODE == 7 ? 1512 : 1016) + pc * 3 + s1, \
                             0, sign);                                \
                {                                                     \
                    int class_ctx = cbase, cpos = 0;                  \
                for (;;) {                                            \
                    int class_bit;                                    \
                    AD_BIT_LOCAL(MODE, class_ctx,                     \
                                 (MODE == 6 ? 2352 : MODE == 5 ? 1568 : MODE == 7 ? 1548 : 1040) + cpos,    \
                                 0, class_bit);                       \
                    if (!class_bit)                                   \
                        break;                                        \
                    blm1++;                                           \
                    if (blm1 <= 11) {                                 \
                        class_ctx += cstep;                           \
                        cpos++;                                       \
                    }                                                 \
                    if (blm1 > 33) {                                  \
                        rc = -1;                                      \
                        goto out;                                     \
                    }                                                 \
                }                                                     \
                }                                                     \
                pc_next = blm1 + 1 > (MODE >= 6 ? 11 : 7) ? (MODE >= 6 ? 11 : 7) : blm1 + 1;                \
                m = 1ull << blm1;                                     \
                for (j = blm1 - 1; j >= 0; j--) {                     \
                    int dist = blm1 - 1 - j;                          \
                    int hi_bit = (int)((m >> (j + 1)) & 1u);          \
                    int b;                                            \
                    if (dist > 6)                                     \
                        dist = 6;                                     \
                    AD_BIT_LOCAL(MODE,                                \
                                 lbase + ((dist * 2 + hi_bit) *       \
                                          5 + (j > 4 ? 4 : j)),       \
                                 (MODE == 6 ? 2364 : MODE == 5 ? 1580 : MODE == 7 ? 1560 : 1052) +          \
                                     (dist * 2 + hi_bit) * 5 +        \
                                     (j > 4 ? 4 : j),                 \
                                 1, b);                               \
                    if (b)                                            \
                        m |= 1ull << j;                               \
                }                                                     \
                r = sign ? (int64_t)m : -(int64_t)m;                  \
            }                                                         \
            {                                                         \
                int64_t e = r; \
                int64_t val; \
                if (PITCH) { \
                    size_t i = idx - \
                               (size_t)seg_cands[0].order; \
                    int lag = pitch_lag[idx >> 12]; \
                    if (lag > 0) { \
                        if (i >= (size_t)lag) \
                            e += floor_shift( \
                                (int64_t)pitch_gain[ \
                                    (idx >> 12) * 3 + 1] * \
                                    fhist[(i - (size_t)lag) & \
                                          8191], 5); \
                    } else if (lag < 0) { \
                        size_t lg = (size_t)(-lag); \
                        if (i > lg) { \
                            const int *g = pitch_gain + \
                                           (idx >> 12) * 3; \
                            e += floor_shift( \
                                (int64_t)g[0] * \
                                    fhist[(i - lg + 1) & 8191] + \
                                (int64_t)g[1] * \
                                    fhist[(i - lg) & 8191] + \
                                (int64_t)g[2] * \
                                    fhist[(i - lg - 1) & 8191], 5); \
                        } \
                    } \
                    fhist[i & 8191] = r; \
                } \
                val = (use_avx2 \
                                   ? predict_lpc_avx2(                \
                                         x, idx, coef_rev, sc->order, \
                                         sc->shift, 1)                \
                                   : predict_r(x, idx, sc->type,      \
                                               sc->coef, sc->order,   \
                                       sc->shift, 1)) + e; \
                if (val < lo || val > hi) {                           \
                    rc = -1;                                          \
                    goto out;                                         \
                }                                                     \
                x[idx] = (int32_t)val;                                \
            }                                                         \
            pc2 = pc;                                                 \
            pc = pc_next;                                             \
            zpat = (r == 0 ? 8 : 0) | (zpat >> 1);                    \
            s3 = s2;                                                  \
            s2 = s1;                                                  \
            s1 = r < 0 ? 0 : r == 0 ? 1 : 2;                          \
        }                                                             \
    out:                                                              \
        (void)d_bitpos;                                               \
        ad->bitpos = d_bytepos * 8 - (size_t)d_bitcnt;                \
        ad->bytepos = d_bytepos;                                      \
        ad->low = d_low;                                              \
        ad->high = d_high;                                            \
        ad->value = (uint32_t)(d_win >> 32);                          \
        ad->bitbuf = (uint64_t)(uint32_t)d_win << 32;                 \
        ad->bitcnt = d_bitcnt;                                        \
        return rc;                                                    \
    }
ADAPT_DEC_SEG_FN(adapt_dec_seg4, 4, 0)
ADAPT_DEC_SEG_FN(adapt_dec_seg5, 5, 0)
ADAPT_DEC_SEG_FN(adapt_dec_seg6, 6, 0)
ADAPT_DEC_SEG_FN(adapt_dec_seg7, 7, 0)
ADAPT_DEC_SEG_FN(adapt_dec_seg_pitch4, 4, 1)
ADAPT_DEC_SEG_FN(adapt_dec_seg_pitch7, 7, 1)
#undef ADAPT_DEC_SEG_FN
#undef AD_BIT_LOCAL



#if AUDIO_HAVE_AVX2_RT
/* AVX2/FMA block residuals for the adaptive encode/costing
 * trial loops (v0.65 encode speed only). Fills prim[0..bn)
 * with residuals x[idx] - pred(idx) for idx = first_idx..,
 * pred rounded iff round_prim, and, when sec is non-NULL,
 * sec[0..bn) with the rounded residuals (the mode >= 4
 * cache when prim holds the unrounded mode < 4 residuals,
 * or a second copy of the rounded residuals). Prediction
 * sums are exact integers in double (int16 coef, |x| < 2^25,
 * order <= 64: every product below 2^39 and every partial
 * sum below 2^45), so each residual is identical to the
 * scalar predict_r / predict_both result, as in
 * lpc_hist_avx2. Blocks bound the waste when a trial
 * aborts early: at most one block of residuals past the
 * abort point is computed, into the same cache arrays the
 * scalar loop would have filled (done flags are only set
 * after a complete loop, exactly as before). */
static __attribute__((target("avx2,fma"))) void
adapt_resid_block_avx2(const int32_t *x, size_t first_idx,
                       size_t bn, const int16_t *coef, int order,
                       int shift, int round_prim, int64_t *prim,
                       int64_t *sec)
{
    double sums[256];
    size_t i;
    lpc_sums_block(x + first_idx - 1, bn, coef, order, sums);
    for (i = 0; i < bn; i++) {
        int64_t sum = (int64_t)sums[i];
        int64_t xv = x[first_idx + i];
        int64_t rr = xv - floor_shift(
            shift > 0 ? sum + (1ll << (shift - 1)) : sum,
            shift);
        prim[i] = round_prim ? rr
                             : xv - floor_shift(sum, shift);
        if (sec != NULL)
            sec[i] = rr;
    }
}
static int adapt_resid_avx_ok(int type, int order)
{
    return type >= 4 && order >= 8 && audio_cpu_avx2_fma();
}
#else
static int adapt_resid_avx_ok(int type, int order)
{
    (void)type;
    (void)order;
    return 0;
}
static void adapt_resid_block_avx2(const int32_t *x,
                                   size_t first_idx, size_t bn,
                                   const int16_t *coef, int order,
                                   int shift, int round_prim,
                                   int64_t *prim, int64_t *sec)
{
    (void)x; (void)first_idx; (void)bn; (void)coef;
    (void)order; (void)shift; (void)round_prim;
    (void)prim; (void)sec; /* never called: gate is AVX2-only */
}
#endif

/* Encode one channel substream in entropy mode 2, 3 or 4
 * using a predictor candidate. Returns bytes written
 * or 0. w_max is a provable win bound from the caller:
 * a finished substream longer than w_max cannot be part
 * of a winning payload, so the trial may abort as soon
 * as a lower bound on its final length exceeds w_max
 * (returning 0 then proves the true length exceeds
 * w_max). cap must be at least w_max + 4 so that any
 * substream of length <= w_max still fits through the
 * reserved 5-byte length uvarint (the finished length
 * is the write-through length minus 5 plus the actual
 * uvarint length, 1..5). resid, when non-NULL, caches
 * the residuals across the mode-3/mode-2 trials of the
 * same candidate: *resid_done set means resid[0..rn)
 * holds them; otherwise they are computed and stored,
 * and *resid_done is set only if the whole loop ran.
 * On success *delta_out is the write-through excess
 * (5 - length-uvarint bytes, 4 for type 5): v0.51
 * capped each trial substream at trial_cap - tpos
 * write-through bytes, so a substream with
 * tpos + w + delta > trial_cap was rejected there
 * even when the finished payload would have won; the
 * caller reapplies that exact rejection. */
#define ADAPT_LOOP(MODE, AE_BIT, COST)                                     \
    do {                                                             \
        int pc = 0, pc2 = 0, zpat = 15, s1 = 1, s2 = 1, s3 = 1;              \
        int use_resid = resid != NULL && *resid_done;                \
        int use_resid4 = MODE >= 4 && resid4 != NULL &&              \
                         *resid4_done;                               \
        int fill4 = MODE < 4 && resid4 != NULL && !*resid4_done &&   \
                    !use_resid;                                      \
        int64_t rbuf[256];                                           \
        int64_t *prim = resid != NULL ? resid                        \
                        : MODE >= 4 && resid4 != NULL ? resid4       \
                                                      : rbuf;        \
        int64_t *sec = fill4 ? resid4                                \
                       : MODE >= 4 && resid != NULL &&               \
                                 resid4 != NULL                      \
                             ? resid4                                \
                             : NULL;                                 \
        int use_avx = !use_resid && !use_resid4 &&                   \
                      adapt_resid_avx_ok(ch->type, ch->order);       \
        size_t bs;                                                   \
        for (bs = 0; bs < rn; bs += 256) {                           \
          size_t be = bs + 256 < rn ? bs + 256 : rn;                 \
          if (use_avx)                                               \
            adapt_resid_block_avx2(                                  \
                x, (size_t)ch->order + bs, be - bs, ch->coef,        \
                ch->order, ch->shift, MODE >= 4,                     \
                prim == rbuf ? rbuf : prim + bs,                     \
                sec != NULL ? sec + bs : NULL);                      \
          for (i = bs; i < be; i++) {                                \
            int64_t r;                                               \
            int pc_next = 0;                                         \
            if (use_resid4) {                                        \
                r = resid4[i];                                       \
            } else if (use_resid) {                                  \
                r = resid[i];                                        \
            } else if (use_avx) {                                    \
                r = prim == rbuf ? rbuf[i - bs] : prim[i];           \
            } else {                                                 \
                size_t idx = (size_t)ch->order + i;                  \
                if (fill4) {                                         \
                    int64_t pr;                                      \
                    r = (int64_t)x[idx] -                            \
                        predict_both(x, idx, ch->type, ch->coef,     \
                                     ch->order, ch->shift, &pr);     \
                    resid4[i] = (int64_t)x[idx] - pr;                \
                } else {                                             \
                    r = (int64_t)x[idx] -                            \
                        predict_r(x, idx, ch->type, ch->coef,        \
                                  ch->order, ch->shift, MODE >= 4);  \
                    if (MODE >= 4 && resid4 != NULL)                 \
                        resid4[i] = r;                               \
                }                                                    \
                if (resid != NULL)                                   \
                    resid[i] = r;                                    \
            }                                                        \
            if (r == 0) {                                            \
                if (COST && v098) cost_pend++;                       \
                if (COST) cost_acc += AE_BIT(&ae, &st,                                     \
                       MODE == 2 ? pc * 2 + ((zpat >> 3) & 1)        \
                       : MODE == 5 || MODE == 6         \
                           ? (pc * 16 + zpat) * 2 + (pc2 >= 3)       \
                                 : pc * 16 + zpat,                   \
                       (MODE == 6 ? 2304 : MODE == 5 ? 1536 : MODE == 7 ? 1500 : 1008) + pc, 0, 1, v098); else AE_BIT(&ae, &st,                                     \
                       MODE == 2 ? pc * 2 + ((zpat >> 3) & 1)        \
                       : MODE == 5 || MODE == 6         \
                           ? (pc * 16 + zpat) * 2 + (pc2 >= 3)       \
                                 : pc * 16 + zpat,                   \
                       (MODE == 6 ? 2304 : MODE == 5 ? 1536 : MODE == 7 ? 1500 : 1008) + pc, 0, 1, v098);        \
            } else {                                                 \
                uint64_t m = r > 0 ? (uint64_t)r : (uint64_t)(-r);   \
                int bl = bitlen64(m), j;                             \
                int cbase = MODE == 5 || MODE == 6 ? (MODE == 6 ? 1032 : 688) + (pc * 12) * 3 + (pc2 > pc ? 2 : pc2 < pc ? 0 : 1) \
                                : (MODE == 2 ? 64 : MODE == 7 ? 516 : 352) + pc * 12;  \
                int cstep = MODE == 5 || MODE == 6 ? 3 : 1;          \
                int lbase = MODE == 6 ? 1464 + pc * 70 \
                            : MODE == 5 ? 976 + pc * 70 \
                            : MODE == 2 ? 160 + pc * 14              \
                            : MODE == 7 ? 660 + pc * 70              \
                            : MODE >= 4 ? 448 + pc * 70              \
                                        : 448 + pc * 42;             \
                pc_next = bl > (MODE >= 6 ? 11 : 7) ? (MODE >= 6 ? 11 : 7) : bl;                           \
                if (COST && v098) cost_pend += 2 * bl + 1;           \
                if (COST) cost_acc += AE_BIT(&ae, &st,                                     \
                       MODE == 2 ? pc * 2 + ((zpat >> 3) & 1)        \
                       : MODE == 5 || MODE == 6         \
                           ? (pc * 16 + zpat) * 2 + (pc2 >= 3)       \
                                 : pc * 16 + zpat,                   \
                       (MODE == 6 ? 2304 : MODE == 5 ? 1536 : MODE == 7 ? 1500 : 1008) + pc, 0, 0, v098); else AE_BIT(&ae, &st,                                     \
                       MODE == 2 ? pc * 2 + ((zpat >> 3) & 1)        \
                       : MODE == 5 || MODE == 6         \
                           ? (pc * 16 + zpat) * 2 + (pc2 >= 3)       \
                                 : pc * 16 + zpat,                   \
                       (MODE == 6 ? 2304 : MODE == 5 ? 1536 : MODE == 7 ? 1500 : 1008) + pc, 0, 0, v098);        \
                if (COST) cost_acc += AE_BIT(&ae, &st,                                     \
                       MODE == 2 ? 16 + pc * 3 + s1                  \
                       : MODE == 5 || MODE == 6         \
                           ? (MODE == 6 ? 384 : 256) + (((pc * 3 + s1) * 3 + s2) * 3 + s3) * 2 + (pc2 >= 2) \
                                 : (MODE == 7 ? 192 : 128) + ((pc * 3 + s1) * 3 + s2) * 3 \
                                       + s3,                         \
                       (MODE == 6 ? 2316 : MODE == 5 ? 1544 : MODE == 7 ? 1512 : 1016) + pc * 3 + s1, 0,   \
                       r > 0, v098); else AE_BIT(&ae, &st,                                     \
                       MODE == 2 ? 16 + pc * 3 + s1                  \
                       : MODE == 5 || MODE == 6         \
                           ? (MODE == 6 ? 384 : 256) + (((pc * 3 + s1) * 3 + s2) * 3 + s3) * 2 + (pc2 >= 2) \
                                 : (MODE == 7 ? 192 : 128) + ((pc * 3 + s1) * 3 + s2) * 3 \
                                       + s3,                         \
                       (MODE == 6 ? 2316 : MODE == 5 ? 1544 : MODE == 7 ? 1512 : 1016) + pc * 3 + s1, 0,   \
                       r > 0, v098);                                       \
                {                                                    \
                    int cctx = cbase, dist = 0, cpos = 0;            \
                    for (j = 0; j < bl - 1; j++) {                   \
                        if (COST) cost_acc += AE_BIT(&ae, &st, cctx,                       \
                               (MODE == 6 ? 2352 : MODE == 5 ? 1568 : MODE == 7 ? 1548 : 1040) + cpos,     \
                               0, 1, v098); else AE_BIT(&ae, &st, cctx,                       \
                               (MODE == 6 ? 2352 : MODE == 5 ? 1568 : MODE == 7 ? 1548 : 1040) + cpos,     \
                               0, 1, v098);                                \
                        if (j < 11) {                                \
                            cctx += cstep;                           \
                            cpos++;                                  \
                        }                                            \
                    }                                                \
                    if (COST) cost_acc += AE_BIT(&ae, &st, cctx,                           \
                           (MODE == 6 ? 2352 : MODE == 5 ? 1568 : MODE == 7 ? 1548 : 1040) + cpos, 0, 0, v098); else AE_BIT(&ae, &st, cctx,                           \
                           (MODE == 6 ? 2352 : MODE == 5 ? 1568 : MODE == 7 ? 1548 : 1040) + cpos, 0, 0, v098);  \
                    for (j = bl - 2; j >= 0; j--) {                  \
                        int hi = (int)((m >> (j + 1)) & 1u);         \
                        if (COST) cost_acc += AE_BIT(&ae, &st,                             \
                               MODE == 2                             \
                                   ? lbase + (dist * 2 + hi)         \
                                   : MODE >= 4                       \
                                   ? lbase + ((dist * 2 + hi) * 5 +  \
                                              (j > 4 ? 4 : j))       \
                                   : lbase + (dist * 2 + hi) * 3     \
                                         + (j > 2 ? 2 : j),          \
                               (MODE == 6 ? 2364 : MODE == 5 ? 1580 : MODE == 7 ? 1560 : 1052) +           \
                                   (dist * 2 + hi) * 5 +             \
                                   (j > 4 ? 4 : j),                  \
                               1, (int)((m >> j) & 1u), v098); else AE_BIT(&ae, &st,                             \
                               MODE == 2                             \
                                   ? lbase + (dist * 2 + hi)         \
                                   : MODE >= 4                       \
                                   ? lbase + ((dist * 2 + hi) * 5 +  \
                                              (j > 4 ? 4 : j))       \
                                   : lbase + (dist * 2 + hi) * 3     \
                                         + (j > 2 ? 2 : j),          \
                               (MODE == 6 ? 2364 : MODE == 5 ? 1580 : MODE == 7 ? 1560 : 1052) +           \
                                   (dist * 2 + hi) * 5 +             \
                                   (j > 4 ? 4 : j),                  \
                               1, (int)((m >> j) & 1u), v098);             \
                        if (dist < 6)                                \
                            dist++;                                  \
                    }                                                \
                }                                                    \
            }                                                        \
            if (ae.err)                                              \
                return 0;                                            \
            if ((i & 31) == 31) {                                    \
                if (COST) {                                          \
                    uint64_t acc_lo;                                 \
                    if (!v098) {                                     \
                        cost_acc = ae.acc;                           \
                        cost_pend = ae.pending;                      \
                    }                                                \
                    acc_lo = cost_acc > cost_pend                    \
                                 ? cost_acc - cost_pend : 0;         \
                    size_t alen_lb;                                  \
                    acc_lo = acc_lo > (4ull << 20)                  \
                                 ? acc_lo - (4ull << 20)            \
                                 : 0;                                \
                    alen_lb = (size_t)((acc_lo + (8ull << 20) - 1) / \
                                       (8ull << 20));                \
                    if (prefix + len_pos + 1 + warm_bytes +          \
                            alen_lb >                                \
                        w_max) {                                     \
                        /* Partial proven lo (v0.82): the    \
                         * ideal length only grows from here, \
                         * so the finished length is at       \
                         * least this; hi unknown (huge),     \
                         * delta 0..4. Callers cache it with  \
                         * the bound: a later bound below lo  \
                         * skips re-costing, a bound at or     \
                         * above lo enters interval-first     \
                         * selection and is exact-checked on  \
                         * encode, as with a full interval. */ \
                        *lo_out = prefix + len_pos + 1 +      \
                                  warm_bytes + alen_lb;       \
                        *hi_out = (size_t)-1 / 4;             \
                        *delta_lo_out = 0;                    \
                        *delta_hi_out = 4;                    \
                        return 0;                                    \
                    }                                                \
                } else {                                             \
                    size_t alen_lb =                                 \
                        (size_t)((8 * (ae.pos - bw.pos) +            \
                                  (size_t)ae.nbits +                 \
                                  (size_t)ae.pending + 2 + 7) /      \
                                 8);                                 \
                    if (len_pos + uvarint_len((uint32_t)alen_lb) +   \
                            warm_bytes + alen_lb >                   \
                        w_max)                                       \
                        return 0;                                    \
                }                                                    \
            }                                                        \
            if (MODE >= 4) {                                         \
                pc2 = pc;                                            \
                pc = pc_next;                                        \
            } else {                                                 \
                int b = bitlen64(zigzag64(r));                       \
                pc = b > 7 ? 7 : b;                                  \
            }                                                        \
            zpat = (r == 0 ? 8 : 0) | (zpat >> 1);                   \
            s3 = s2;                                                 \
            s2 = s1;                                                 \
            s1 = r < 0 ? 0 : r == 0 ? 1 : 2;                         \
        }                                                            \
        }                                                            \
        filled4 = fill4 || MODE >= 4;                                \
    } while (0)

#define ENC_LOOP_FN(NAME, MODE, AE_BIT)                                    \
    static AUDIO_NOINLINE int NAME(                                        \
        const int32_t *x, const adapt_cand *ch, size_t rn,                 \
        arith_enc *aep, adapt_state *stp, size_t bw_pos,                   \
        size_t len_pos, size_t warm_bytes, size_t w_max,                   \
        int64_t *resid, int *resid_done, int64_t *resid4,                  \
        int *resid4_done, int v098)                                        \
    {                                                                      \
        size_t i, prefix = 0;                                              \
        size_t dummy_lo, dummy_hi;                                         \
        int dummy_dlo, dummy_dhi;                                          \
        size_t *lo_out = &dummy_lo, *hi_out = &dummy_hi;                   \
        int *delta_lo_out = &dummy_dlo;                                    \
        int *delta_hi_out = &dummy_dhi;                                    \
        uint64_t cost_acc = 0, cost_pend = 0;                              \
        int filled4 = 0;                                                   \
        bit_writer bw;                                                     \
        bw.pos = bw_pos;                                                   \
        (void)prefix; (void)lo_out; (void)hi_out;                           \
        (void)delta_lo_out; (void)delta_hi_out;                            \
        (void)cost_acc; (void)cost_pend;                                   \
        ADAPT_LOOP(MODE, AE_BIT, 0);                                       \
        return filled4 + 1;                                                \
    }
#define ae (*aep)
#define st (*stp)
ENC_LOOP_FN(enc_loop2, 2, ae_bit2)
ENC_LOOP_FN(enc_loop3, 3, ae_bit3)
ENC_LOOP_FN(enc_loop4, 4, ae_bit4)
ENC_LOOP_FN(enc_loop5, 5, ae_bit5)
ENC_LOOP_FN(enc_loop6, 6, ae_bit6)
ENC_LOOP_FN(enc_loop7, 7, ae_bit7)
#undef ae
#undef st
#undef ENC_LOOP_FN
#define COST_LOOP_FN(NAME, MODE, AE_BIT)                                   \
    static AUDIO_NOINLINE int NAME(                                        \
        const int32_t *x, const adapt_cand *ch, size_t rn,                 \
        arith_enc *aep, adapt_state *stp, size_t bw_pos,                   \
        size_t prefix, size_t len_pos, size_t warm_bytes,                  \
        size_t w_max, int64_t *resid, int *resid_done,                     \
        int64_t *resid4, int *resid4_done, int v098,                       \
        size_t *lo_out, size_t *hi_out, int *delta_lo_out,                 \
        int *delta_hi_out, uint64_t *acc_out,                              \
        uint64_t *pend_out)                                                \
    {                                                                      \
        size_t i;                                                          \
        uint64_t cost_acc = 0, cost_pend = 0;                              \
        int filled4 = 0;                                                   \
        bit_writer bw;                                                     \
        bw.pos = bw_pos;                                                   \
        ADAPT_LOOP(MODE, AE_BIT, 1);                                       \
        *acc_out = cost_acc;                                               \
        *pend_out = cost_pend;                                             \
        return filled4 + 1;                                                \
    }
#define ae (*aep)
#define st (*stp)
COST_LOOP_FN(cost_loop2, 2, cost_bit2)
COST_LOOP_FN(cost_loop3, 3, cost_bit3)
COST_LOOP_FN(cost_loop4, 4, cost_bit4)
COST_LOOP_FN(cost_loop5, 5, cost_bit5)
COST_LOOP_FN(cost_loop6, 6, cost_bit6)
COST_LOOP_FN(cost_loop7, 7, cost_bit7)
#undef ae
#undef st
#undef COST_LOOP_FN

static size_t encode_channel_adaptive(const int32_t *x, size_t n,
                                      int depth,
                                      const adapt_cand *ch,
                                      uint8_t *out, size_t cap,
                                      int mode, size_t w_max,
                                      int64_t *resid,
                                      int *resid_done,
                                      int64_t *resid4,
                                      int *resid4_done,
                                      int *delta_out)
{
    size_t pos = 0, i, rn, warm_bytes, len_pos;
    size_t prefix = 0; /* costing macro parameter, unused */
    size_t dummy_lo, dummy_hi;
    int dummy_dlo, dummy_dhi;
    size_t *lo_out = &dummy_lo, *hi_out = &dummy_hi;
    int *delta_lo_out = &dummy_dlo;
    int *delta_hi_out = &dummy_dhi;
    adapt_state st;
    arith_enc ae;
    bit_writer bw;
    uint64_t cost_acc = 0, cost_pend = 0; /* ADAPT_LOOP dummies */
    int v098 = v099_aeemit(); /* ae_bit fast-emit flag */
    /* Header (type byte + LPC order/shift + coefficients)
     * must fit before anything is written: at small caps
     * fail cleanly like the Rice paths. */
    if (cap < 1 + (ch->type == 4 ? 1 + 2 * (size_t)ch->order
                   : ch->type == 6 ? 2 + 2 * (size_t)ch->order
                                   : 0))
        return 0;
    out[pos++] = (uint8_t)ch->type; /* k field zero */
    if (ch->type == 4 || ch->type == 6) {
        int j;
        if (ch->type == 4) {
            out[pos++] = (uint8_t)((ch->order - 1) |
                                   ((ch->shift - 8) << 5));
        } else {
            /* Long LPC: order-1 byte, shift byte. */
            out[pos++] = (uint8_t)(ch->order - 1);
            out[pos++] = (uint8_t)ch->shift;
        }
        for (j = 0; j < ch->order; j++) {
            uint16_t u = (uint16_t)ch->coef[j];
            out[pos++] = (uint8_t)u;
            out[pos++] = (uint8_t)(u >> 8);
        }
    }
    if (pos + 5 > cap)
        return 0;
    len_pos = pos;
    pos += 5; /* uvarint length, backpatched (may shrink) */
    bw.out = out;
    bw.cap = cap;
    bw.pos = pos;
    bw.acc = 0;
    bw.nbits = 0;
    bw.err = 0;
    if (ch->type == 5) {
        bw_put(&bw, (uint32_t)x[0] & ((1u << depth) - 1u), depth);
        bw_flush(&bw);
        if (bw.err)
            return 0;
        /* length 0: single-byte uvarint, shift substream up */
        memmove(out + len_pos + 1, out + pos, bw.pos - pos);
        out[len_pos] = 0;
        *delta_out = 4;
        return bw.pos - 4;
    }
    for (i = 0; i < (size_t)ch->order; i++)
        bw_put(&bw, (uint32_t)x[i] & ((1u << depth) - 1u), depth);
    bw_flush(&bw);
    if (bw.err)
        return 0;
    warm_bytes = bw.pos - pos;
    {
        int filled4 = 0;
    adapt_init(&st, mode);
    ae.low = 0;
    ae.high = 0xffffffffu;
    ae.pending = 0;
    ae.out = out;
    ae.cap = cap;
    ae.pos = bw.pos;
    ae.acc = 0;
    ae.nbits = 0;
    ae.err = 0;
    rn = n - (size_t)ch->order;
    (void)lo_out; (void)hi_out;
    (void)delta_lo_out; (void)delta_hi_out;
    /* Residual loop specialised per mode. The context
     * inputs (pc, zero pattern, sign classes) are hoisted
     * into locals updated once per residual; the context
     * numbers follow the format's context formulas for
     * the same history (residuals before the first are
     * zero: pc 0, pattern 1111, sign class 1). Early abort: the finished arithmetic length is
     * at least the bits already emitted plus the pending
     * E3 bits plus the flush (pending + 2 bits in total:
     * the resolving bit and its pending opposites, or
     * the flush's pending + 2), so once that lower bound
     * puts the substream past w_max the trial cannot win
     * and stops; checked every 32 residuals. */
    if (v103_loopsplit()) {
        int rc;
        if (mode == 2)
            rc = enc_loop2(x, ch, rn, &ae, &st, bw.pos, len_pos,
                           warm_bytes, w_max, resid, resid_done,
                           resid4, resid4_done, v098);
        else if (mode == 3)
            rc = enc_loop3(x, ch, rn, &ae, &st, bw.pos, len_pos,
                           warm_bytes, w_max, resid, resid_done,
                           resid4, resid4_done, v098);
        else if (mode == 4)
            rc = enc_loop4(x, ch, rn, &ae, &st, bw.pos, len_pos,
                           warm_bytes, w_max, resid, resid_done,
                           resid4, resid4_done, v098);
        else if (mode == 6)
            rc = enc_loop6(x, ch, rn, &ae, &st, bw.pos, len_pos,
                           warm_bytes, w_max, resid, resid_done,
                           resid4, resid4_done, v098);
        else if (mode == 7)
            rc = enc_loop7(x, ch, rn, &ae, &st, bw.pos, len_pos,
                           warm_bytes, w_max, resid, resid_done,
                           resid4, resid4_done, v098);
        else
            rc = enc_loop5(x, ch, rn, &ae, &st, bw.pos, len_pos,
                           warm_bytes, w_max, resid, resid_done,
                           resid4, resid4_done, v098);
        if (rc == 0)
            return 0;
        filled4 = rc - 1;
    } else if (mode == 2)
        ADAPT_LOOP(2, ae_bit2, 0);
    else if (mode == 3)
        ADAPT_LOOP(3, ae_bit3, 0);
    else if (mode == 4)
        ADAPT_LOOP(4, ae_bit4, 0);
    else if (mode == 6)
        ADAPT_LOOP(6, ae_bit6, 0);
    else if (mode == 7)
        ADAPT_LOOP(7, ae_bit7, 0);
    else
        ADAPT_LOOP(5, ae_bit5, 0);
    if (resid != NULL)
        *resid_done = 1;
    if (resid4 != NULL && filled4)
        *resid4_done = 1;
    }
    if (ae_finish(&ae) == 0)
        return 0;
    /* Backpatch the arithmetic length as a uvarint, shifting
     * the warmup + stream down over the 5 reserved bytes. */
    {
        size_t alen = ae.pos - bw.pos;
        size_t llen = uvarint_len((uint32_t)alen);
        size_t total = ae.pos - len_pos - 5 + llen;
        memmove(out + len_pos + llen, out + len_pos + 5,
                ae.pos - (len_pos + 5));
        write_uvarint(out + len_pos, (uint32_t)alen);
        *delta_out = (int)(5 - llen);
        return len_pos + total;
    }
}


/* Cost one channel substream (see adapt_logtab above).
 * prefix is extra bytes before the substream (modes
 * 7/8's waste byte) counted in lo/hi and in the limit
 * w_max.
 * Returns 1 with a proven finished-length interval
 * [lo, hi] (prefix included) and the write-through
 * delta range, 0 when the finished length provably
 * exceeds w_max, or -1 when costing does not apply
 * (caller falls back to trial encodes). Residual cache
 * semantics mirror encode_channel_adaptive exactly. */
static int cost_channel_adaptive(const int32_t *x, size_t n,
                                 int depth,
                                 const adapt_cand *ch,
                                 int mode, size_t w_max,
                                 size_t prefix,
                                 int64_t *resid, int *resid_done,
                                 int64_t *resid4,
                                 int *resid4_done,
                                 size_t *lo_out, size_t *hi_out,
                                 int *delta_lo_out,
                                 int *delta_hi_out)
{
    size_t i, rn, warm_bytes, len_pos;
    adapt_state st;
    arith_enc ae;
    bit_writer bw;
    uint64_t cost_acc = 0, cost_pend = 0;
    int v098 = v098_costacc();
    uint64_t acc_lo, acc_hi;
    size_t alen_lo, alen_hi;
    if ((size_t)ch->order > n)
        return -1;
    if (ch->type == 5) {
        size_t w = prefix + 2 + ((size_t)depth + 7) / 8;
        /* Exact length known even above w_max (v0.82):
         * callers caching the interval on a zero return
         * can skip re-costing this candidate later. */
        *lo_out = *hi_out = w;
        *delta_lo_out = *delta_hi_out = 4;
        if (w > w_max)
            return 0;
        return 1;
    }
    len_pos = 1 + (ch->type == 4 ? 1 + 2 * (size_t)ch->order
                   : ch->type == 6 ? 2 + 2 * (size_t)ch->order
                                   : 0);
    warm_bytes = ((size_t)ch->order * (size_t)depth + 7) / 8;
    if (prefix + len_pos + 1 + warm_bytes + 1 > w_max) {
        *lo_out = prefix + len_pos + warm_bytes + 2;
        *hi_out = (size_t)-1 / 4;
        *delta_lo_out = 0;
        *delta_hi_out = 4;
        return 0;
    }
    bw.pos = len_pos + 5 + warm_bytes; /* macro dummy */
    {
        int filled4 = 0;
        adapt_init(&st, mode);
        ae.low = 0;
        ae.high = 0xffffffffu;
        ae.pending = 0; /* coded-bit count while costing */
        ae.out = NULL;
        ae.cap = 0;
        ae.pos = bw.pos;
        ae.acc = 0; /* fixed-point ideal length */
        ae.nbits = 0;
        ae.err = 0;
        rn = n - (size_t)ch->order;
        if (v103_loopsplit()) {
            int rc;
            if (mode == 2)
                rc = cost_loop2(x, ch, rn, &ae, &st, bw.pos,
                                prefix, len_pos, warm_bytes,
                                w_max, resid, resid_done, resid4,
                                resid4_done, v098, lo_out, hi_out,
                                delta_lo_out, delta_hi_out,
                                &cost_acc, &cost_pend);
            else if (mode == 3)
                rc = cost_loop3(x, ch, rn, &ae, &st, bw.pos,
                                prefix, len_pos, warm_bytes,
                                w_max, resid, resid_done, resid4,
                                resid4_done, v098, lo_out, hi_out,
                                delta_lo_out, delta_hi_out,
                                &cost_acc, &cost_pend);
            else if (mode == 4)
                rc = cost_loop4(x, ch, rn, &ae, &st, bw.pos,
                                prefix, len_pos, warm_bytes,
                                w_max, resid, resid_done, resid4,
                                resid4_done, v098, lo_out, hi_out,
                                delta_lo_out, delta_hi_out,
                                &cost_acc, &cost_pend);
            else if (mode == 6)
                rc = cost_loop6(x, ch, rn, &ae, &st, bw.pos,
                                prefix, len_pos, warm_bytes,
                                w_max, resid, resid_done, resid4,
                                resid4_done, v098, lo_out, hi_out,
                                delta_lo_out, delta_hi_out,
                                &cost_acc, &cost_pend);
            else if (mode == 7)
                rc = cost_loop7(x, ch, rn, &ae, &st, bw.pos,
                                prefix, len_pos, warm_bytes,
                                w_max, resid, resid_done, resid4,
                                resid4_done, v098, lo_out, hi_out,
                                delta_lo_out, delta_hi_out,
                                &cost_acc, &cost_pend);
            else
                rc = cost_loop5(x, ch, rn, &ae, &st, bw.pos,
                                prefix, len_pos, warm_bytes,
                                w_max, resid, resid_done, resid4,
                                resid4_done, v098, lo_out, hi_out,
                                delta_lo_out, delta_hi_out,
                                &cost_acc, &cost_pend);
            if (rc == 0)
                return 0;
            filled4 = rc - 1;
        } else if (mode == 2)
            ADAPT_LOOP(2, cost_bit2, 1);
        else if (mode == 3)
            ADAPT_LOOP(3, cost_bit3, 1);
        else if (mode == 4)
            ADAPT_LOOP(4, cost_bit4, 1);
        else if (mode == 6)
            ADAPT_LOOP(6, cost_bit6, 1);
        else if (mode == 7)
            ADAPT_LOOP(7, cost_bit7, 1);
        else
            ADAPT_LOOP(5, cost_bit5, 1);
        if (resid != NULL)
            *resid_done = 1;
        if (resid4 != NULL && filled4)
            *resid4_done = 1;
    }
    if (!v098) {
        cost_acc = ae.acc;
        cost_pend = ae.pending;
    }
    acc_lo = cost_acc > cost_pend ? cost_acc - cost_pend : 0;
    acc_lo = acc_lo > (4ull << 20) ? acc_lo - (4ull << 20) : 0;
    acc_hi = cost_acc + cost_pend + (4ull << 20);
    alen_lo = (size_t)((acc_lo + (8ull << 20) - 1) / (8ull << 20));
    if (alen_lo < 1)
        alen_lo = 1;
    alen_hi = (size_t)((acc_hi + (8ull << 20) - 1) / (8ull << 20));
    if (alen_hi < 1)
        alen_hi = 1;
    *lo_out = prefix + len_pos + uvarint_len((uint32_t)alen_lo) +
              warm_bytes + alen_lo;
    *hi_out = prefix + len_pos + uvarint_len((uint32_t)alen_hi) +
              warm_bytes + alen_hi;
    *delta_lo_out = 5 - (int)uvarint_len((uint32_t)alen_hi);
    *delta_hi_out = 5 - (int)uvarint_len((uint32_t)alen_lo);
    if (*lo_out > w_max)
        return 0;
    return 1;
}
#undef ADAPT_LOOP

/* Fused pair costing (v0.87 mode 4 + mode 5; v0.89
 * generalised to the pc7 + pc11 pairs 4+7 and 5+6 for
 * level 18, encode speed only): one residual walk
 * computing both modes' proven ideal-length intervals,
 * exactly as two cost_channel_adaptive calls with
 * prefix 0 and no resid cache would (each mode with
 * its own w_max abort limit). The residual sequence
 * and the context features (zpat/sign classes) are the
 * same for both modes; pc/pc2 differ only by the cap
 * (7 in modes 4/5, 11 in modes 6/7) and are tracked
 * per mode. Each mode keeps its own adapt_state and
 * accumulator, so both intervals -- including the
 * partial-lo interval when a mode's proven lower bound
 * passes its w_max at a 32-residual check -- are
 * identical to the unfused calls. A mode that aborts
 * stops updating its state; the walk continues for
 * the other. resid4 semantics mirror
 * cost_channel_adaptive: filled during the walk and
 * marked done only when the walk runs to completion.
 * Returns the first mode's result (1 interval, 0 above
 * w_max, -1 not applicable); the second mode's result
 * is in *rcb_out with its interval in the lob/hib/
 * dlob/dhib outputs. */
/* One coded bit in a fused pair walk (v0.101): with
 * ctxsh set the two modes share the context state (see
 * v101_ctxshare above), so step mode A's state once
 * and credit both accumulators; otherwise step each
 * live mode as before. Uses the walk's locals. */
#define PAIR_COST2(MODEA, MODEB, CTXA, CTXB, PPA, PPB, BUMP, BIT) \
    do { \
        if (ctxsh) { \
            uint32_t lg_ = cost_bit##MODEA##_np( \
                &aea, &sta, CTXA, PPA, BUMP, BIT, v098); \
            if (accdiff) \
                acca += lg_; \
            else { \
                if (livea) \
                    acca += lg_; \
                if (liveb) \
                    accb += lg_; \
            } \
        } else { \
            uint32_t lga_ = 0; \
            if (livea) { \
                lga_ = cost_bit##MODEA##_np( \
                    &aea, &sta, CTXA, PPA, BUMP, BIT, v098); \
                acca += lga_; \
            } \
            if (liveb) { \
                uint32_t lgb_ = cost_bit##MODEB##_np( \
                    &aeb, &stb, CTXB, PPB, BUMP, BIT, v098); \
                accb += lgb_; \
                if (accdiff) \
                    accdiff_v += (int64_t)lgb_ - (int64_t)lga_; \
            } \
        } \
    } while (0)
/* Segmented pair (modes 4+7) form of PAIR_COST2. */
#define SEG_COST2(CTXA, CTXB, PPA, PPB, BUMP, BIT) \
    PAIR_COST2(4, 7, CTXA, CTXB, PPA, PPB, BUMP, BIT)
/* Quad walk form: modes 4+7 share st4, modes 5+6
 * share st5, when ctxsh is set. */
#define QUAD_COST4(CTX4, CTX5, CTX7, CTX6, PPLO, PPHI, BUMP, BIT) \
    do { \
        if (ctxsh) { \
            if (live4 || live7) { \
                uint32_t lg_ = cost_bit4_np( \
                    &ae4, &st4, CTX4, PPLO, BUMP, BIT, v098); \
                if (accdiff) \
                    acc4 += lg_; \
                else { \
                    if (live4) \
                        acc4 += lg_; \
                    if (live7) \
                        acc7 += lg_; \
                } \
            } \
            if (live5 || live6) { \
                uint32_t lg_ = cost_bit5_np( \
                    &ae5, &st5, CTX5, PPLO, BUMP, BIT, v098); \
                if (accdiff) \
                    acc5 += lg_; \
                else { \
                    if (live5) \
                        acc5 += lg_; \
                    if (live6) \
                        acc6 += lg_; \
                } \
            } \
        } else { \
            uint32_t lg4_ = 0, lg5_ = 0; \
            if (live4) { \
                lg4_ = cost_bit4_np(&ae4, &st4, CTX4, PPLO, \
                                    BUMP, BIT, v098); \
                acc4 += lg4_; \
            } \
            if (live5) { \
                lg5_ = cost_bit5_np(&ae5, &st5, CTX5, PPLO, \
                                    BUMP, BIT, v098); \
                acc5 += lg5_; \
            } \
            if (live7) { \
                uint32_t lg7_ = cost_bit7_np( \
                    &ae7, &st7, CTX7, PPHI, BUMP, BIT, v098); \
                acc7 += lg7_; \
                if (accdiff) \
                    accdiff74 += (int64_t)lg7_ - (int64_t)lg4_; \
            } \
            if (live6) { \
                uint32_t lg6_ = cost_bit6_np( \
                    &ae6, &st6, CTX6, PPHI, BUMP, BIT, v098); \
                acc6 += lg6_; \
                if (accdiff) \
                    accdiff65 += (int64_t)lg6_ - (int64_t)lg5_; \
            } \
        } \
    } while (0)
#define PAIR_FLAG_CTX(MODE, PC, PC2)                              \
    ((MODE) == 5 || (MODE) == 6                                   \
         ? ((PC) * 16 + zpat) * 2 + ((PC2) >= 3)                  \
         : (PC) * 16 + zpat)
#define PAIR_FLAG_PAR(MODE, PC)                                   \
    (((MODE) == 6 ? 2304 : (MODE) == 5 ? 1536                     \
                  : (MODE) == 7 ? 1500 : 1008) + (PC))
#define PAIR_SIGN_CTX(MODE, PC, PC2)                              \
    ((MODE) == 5 || (MODE) == 6                                   \
         ? ((MODE) == 6 ? 384 : 256) +                            \
               ((((PC) * 3 + s1) * 3 + s2) * 3 + s3) * 2 +        \
               ((PC2) >= 2)                                       \
         : ((MODE) == 7 ? 192 : 128) +                            \
               (((PC) * 3 + s1) * 3 + s2) * 3 + s3)
#define PAIR_SIGN_PAR(MODE, PC)                                   \
    (((MODE) == 6 ? 2316 : (MODE) == 5 ? 1544                     \
                  : (MODE) == 7 ? 1512 : 1016) +                  \
     (PC) * 3 + s1)
#define PAIR_CLASS_BASE(MODE, PC, PC2)                            \
    ((MODE) == 5 || (MODE) == 6                                   \
         ? ((MODE) == 6 ? 1032 : 688) + ((PC) * 12) * 3 +         \
               ((PC2) > (PC) ? 2 : (PC2) < (PC) ? 0 : 1)          \
         : ((MODE) == 7 ? 516 : 352) + (PC) * 12)
#define PAIR_CLASS_PAR(MODE, CPOS)                                \
    (((MODE) == 6 ? 2352 : (MODE) == 5 ? 1568                     \
                  : (MODE) == 7 ? 1548 : 1040) + (CPOS))
#define PAIR_LOWER_BASE(MODE, PC)                                 \
    (((MODE) == 6 ? 1464 : (MODE) == 5 ? 976                      \
                  : (MODE) == 7 ? 660 : 448) + (PC) * 70)
#define PAIR_LOWER_PAR(MODE, LCTX)                                \
    (((MODE) == 6 ? 2364 : (MODE) == 5 ? 1580                     \
                  : (MODE) == 7 ? 1560 : 1052) + (LCTX))
#define COST_PAIR_FN(NAME, MODEA, MODEB, V098, SHAREMODE)                          \
static int NAME(const int32_t *x, size_t n, int depth,            \
                const adapt_cand *ch, size_t w_max_a,             \
                size_t w_max_b, int64_t *resid4,                  \
                int *resid4_done, size_t *loa, size_t *hia,       \
                int *dloa, int *dhia, size_t *lob, size_t *hib,   \
                int *dlob, int *dhib, int *rcb_out)               \
{                                                                 \
    size_t i, rn, warm_bytes, len_pos, bs;                        \
    adapt_state sta, stb;                                         \
    arith_enc aea, aeb;                                           \
    int livea = 1, liveb = 1, rca = 1, rcb = 1;                  \
    int use_resid4, use_avx;                                      \
    int pca = 0, pc2a = 0, pcb = 0, pc2b = 0;                    \
    int zpat = 15, s1 = 1, s2 = 1, s3 = 1;                       \
    int64_t rbuf[256];                                            \
    int share = SHAREMODE ? 1 : v096_parshare();                  \
    int v098 = V098;                                    \
    uint64_t acca = 0, accb = 0, pend = 0; \
    int64_t accdiff_v = 0; \
    int accdiff = SHAREMODE == 1 && v105_accdiff();            \
    int share_fs = SHAREMODE == 2 ? 1                             \
                   : SHAREMODE == 1 ? 0                           \
                                    : share && MODEA == 4 &&      \
                                          MODEB == 5;             \
    int share7 = SHAREMODE == 1 ? 1                               \
                 : SHAREMODE == 2 ? 0                             \
                                  : share && v099_parshare7() &&  \
                                        ((MODEA == 4 &&           \
                                          MODEB == 7) ||          \
                                         (MODEA == 5 &&           \
                                          MODEB == 6));           \
    int share7ctx = SHAREMODE == 1 ? 1                            \
                    : SHAREMODE == 2 ? 0                          \
                                     : share7 && V098 &&          \
                                           v101_ctxshare();       \
    uint32_t par_fs[64], par_cl[82];                              \
    if ((size_t)ch->order > n) {                                  \
        *rcb_out = -1;                                            \
        return -1;                                                \
    }                                                             \
    if (ch->type == 5) {                                          \
        size_t w = 2 + ((size_t)depth + 7) / 8;                   \
        *loa = *hia = *lob = *hib = w;                           \
        *dloa = *dhia = *dlob = *dhib = 4;                       \
        rca = w > w_max_a ? 0 : 1;                               \
        rcb = w > w_max_b ? 0 : 1;                               \
        *rcb_out = rcb;                                           \
        return rca;                                               \
    }                                                             \
    len_pos = 1 + (ch->type == 4 ? 1 + 2 * (size_t)ch->order      \
                   : ch->type == 6 ? 2 + 2 * (size_t)ch->order    \
                                   : 0);                          \
    warm_bytes = ((size_t)ch->order * (size_t)depth + 7) / 8;     \
    if (len_pos + 1 + warm_bytes + 1 > w_max_a) {                 \
        *loa = len_pos + warm_bytes + 2;                          \
        *hia = (size_t)-1 / 4;                                    \
        *dloa = 0;                                                \
        *dhia = 4;                                                \
        livea = 0;                                                \
        rca = 0;                                                  \
    }                                                             \
    if (len_pos + 1 + warm_bytes + 1 > w_max_b) {                 \
        *lob = len_pos + warm_bytes + 2;                          \
        *hib = (size_t)-1 / 4;                                    \
        *dlob = 0;                                                \
        *dhib = 4;                                                \
        liveb = 0;                                                \
        rcb = 0;                                                  \
    }                                                             \
    adapt_init(&sta, MODEA);                                      \
    adapt_init(&stb, MODEB);                                      \
    if (share) {                                                  \
        cost_par_init_cl(par_cl);                                 \
        if (share_fs)                                             \
            cost_par_init_fs(par_fs, 32);                         \
        else if (share7)                                          \
            cost_par_init_fs(par_fs, 64);                         \
    }                                                             \
    aea.acc = aeb.acc = 0;                                        \
    aea.pending = aeb.pending = 0;                                \
    rn = n - (size_t)ch->order;                                   \
    use_resid4 = resid4 != NULL && *resid4_done;                  \
    use_avx = !use_resid4 &&                                      \
              adapt_resid_avx_ok(ch->type, ch->order);            \
    for (bs = 0; bs < rn && (livea || liveb); bs += 256) {        \
        size_t be = bs + 256 < rn ? bs + 256 : rn;                \
        if (use_avx)                                              \
            adapt_resid_block_avx2(                               \
                x, (size_t)ch->order + bs, be - bs, ch->coef,     \
                ch->order, ch->shift, 1,                          \
                resid4 != NULL ? resid4 + bs : rbuf, NULL);       \
        for (i = bs; i < be; i++) {                               \
            int64_t r;                                            \
            int pcnexta = 0, pcnextb = 0;                         \
            int ctxsh = share7ctx && pca < 7;                     \
            if (use_resid4) {                                     \
                r = resid4[i];                                    \
            } else if (use_avx) {                                 \
                r = resid4 != NULL ? resid4[i] : rbuf[i - bs];    \
            } else {                                              \
                size_t idx = (size_t)ch->order + i;               \
                r = (int64_t)x[idx] -                             \
                    predict_r(x, idx, ch->type, ch->coef,         \
                              ch->order, ch->shift, 1);           \
                if (resid4 != NULL)                               \
                    resid4[i] = r;                                \
            }                                                     \
            if (r == 0) {                                         \
                if (v098)                                         \
                    pend++;                                       \
                if (share_fs) {                                   \
                    int pp = cost_par_step(&par_fs[pca], 1);      \
                    PAIR_COST2(MODEA, MODEB, PAIR_FLAG_CTX(MODEA, pca, pc2a), PAIR_FLAG_CTX(MODEB, pcb, pc2b), pp, pp, 0, 1); \
                } else if (share7) {                              \
                    /* pc<7 flag/sign parents (v0.99): pca<7     \
                     * means the previous bitlen was pca, so     \
                     * pcb == pca and both modes visit this      \
                     * parent entry on exactly the same          \
                     * residuals; one shared step is exact.      \
                     * pca==7 implies pcb>=7, and the modes'     \
                     * entries then live apart (par_fs[7] vs      \
                     * par_fs[8+pcb-7], sign par_fs[37+s1] vs     \
                     * par_fs[40+(pcb-7)*3+s1]). */               \
                    int ppa, ppb;                                 \
                    if (pca < 7)                                  \
                        ppa = ppb = cost_par_step(                \
                            &par_fs[pca], 1);                     \
                    else {                                        \
                        ppa = livea ? cost_par_step(              \
                                          &par_fs[7], 1)          \
                                    : 0;                          \
                        ppb = liveb ? cost_par_step(              \
                                          &par_fs[1 + pcb], 1)    \
                                    : 0;                          \
                    }                                             \
                    PAIR_COST2(MODEA, MODEB, PAIR_FLAG_CTX(MODEA, pca, pc2a), PAIR_FLAG_CTX(MODEB, pcb, pc2b), ppa, ppb, 0, 1); \
                } else {                                          \
                    if (livea)                                    \
                        acca += cost_bit##MODEA(&aea, &sta,               \
                            PAIR_FLAG_CTX(MODEA, pca, pc2a),      \
                            PAIR_FLAG_PAR(MODEA, pca), 0, 1, v098);     \
                    if (liveb)                                    \
                        accb += cost_bit##MODEB(&aeb, &stb,               \
                            PAIR_FLAG_CTX(MODEB, pcb, pc2b),      \
                            PAIR_FLAG_PAR(MODEB, pcb), 0, 1, v098);     \
                }                                                 \
            } else {                                              \
                uint64_t m = r > 0 ? (uint64_t)r                  \
                                   : (uint64_t)(-r);              \
                int bl = bitlen64(m), j;                          \
                int cctxa = PAIR_CLASS_BASE(MODEA, pca, pc2a);    \
                int cctxb = PAIR_CLASS_BASE(MODEB, pcb, pc2b);    \
                int lbasea = PAIR_LOWER_BASE(MODEA, pca);         \
                int lbaseb = PAIR_LOWER_BASE(MODEB, pcb);         \
                int dist = 0, cpos = 0;                           \
                if (v098)                                         \
                    pend += 2 * bl + 1;                           \
                pcnexta = bl > (MODEA >= 6 ? 11 : 7)              \
                              ? (MODEA >= 6 ? 11 : 7) : bl;       \
                pcnextb = bl > (MODEB >= 6 ? 11 : 7)              \
                              ? (MODEB >= 6 ? 11 : 7) : bl;       \
                if (share_fs) {                                   \
                    int pp = cost_par_step(&par_fs[pca], 0);      \
                    PAIR_COST2(MODEA, MODEB, PAIR_FLAG_CTX(MODEA, pca, pc2a), PAIR_FLAG_CTX(MODEB, pcb, pc2b), pp, pp, 0, 0); \
                    pp = cost_par_step(                           \
                        &par_fs[8 + pca * 3 + s1], r > 0);        \
                    PAIR_COST2(MODEA, MODEB, PAIR_SIGN_CTX(MODEA, pca, pc2a), PAIR_SIGN_CTX(MODEB, pcb, pc2b), pp, pp, 0, r > 0); \
                } else if (share7) {                              \
                    int ppa, ppb;                                 \
                    if (pca < 7)                                  \
                        ppa = ppb = cost_par_step(                \
                            &par_fs[pca], 0);                     \
                    else {                                        \
                        ppa = livea ? cost_par_step(              \
                                          &par_fs[7], 0)          \
                                    : 0;                          \
                        ppb = liveb ? cost_par_step(              \
                                          &par_fs[1 + pcb], 0)    \
                                    : 0;                          \
                    }                                             \
                    PAIR_COST2(MODEA, MODEB, PAIR_FLAG_CTX(MODEA, pca, pc2a), PAIR_FLAG_CTX(MODEB, pcb, pc2b), ppa, ppb, 0, 0); \
                    if (pca < 7)                                  \
                        ppa = ppb = cost_par_step(                \
                            &par_fs[16 + pca * 3 + s1], r > 0);   \
                    else {                                        \
                        ppa = livea ? cost_par_step(              \
                                          &par_fs[37 + s1],       \
                                          r > 0)                  \
                                    : 0;                          \
                        ppb = liveb ? cost_par_step(              \
                                          &par_fs[40 +            \
                                                  (pcb - 7) * 3 + \
                                                  s1],            \
                                          r > 0)                  \
                                    : 0;                          \
                    }                                             \
                    PAIR_COST2(MODEA, MODEB, PAIR_SIGN_CTX(MODEA, pca, pc2a), PAIR_SIGN_CTX(MODEB, pcb, pc2b), ppa, ppb, 0, r > 0); \
                } else {                                          \
                    if (livea) {                                  \
                        acca += cost_bit##MODEA(&aea, &sta,               \
                            PAIR_FLAG_CTX(MODEA, pca, pc2a),      \
                            PAIR_FLAG_PAR(MODEA, pca), 0, 0, v098);     \
                        acca += cost_bit##MODEA(&aea, &sta,               \
                            PAIR_SIGN_CTX(MODEA, pca, pc2a),      \
                            PAIR_SIGN_PAR(MODEA, pca), 0,         \
                            r > 0, v098);                               \
                    }                                             \
                    if (liveb) {                                  \
                        accb += cost_bit##MODEB(&aeb, &stb,               \
                            PAIR_FLAG_CTX(MODEB, pcb, pc2b),      \
                            PAIR_FLAG_PAR(MODEB, pcb), 0, 0, v098);     \
                        accb += cost_bit##MODEB(&aeb, &stb,               \
                            PAIR_SIGN_CTX(MODEB, pcb, pc2b),      \
                            PAIR_SIGN_PAR(MODEB, pcb), 0,         \
                            r > 0, v098);                               \
                    }                                             \
                }                                                 \
                for (j = 0; j < bl - 1; j++) {                    \
                    if (share) {                                  \
                        int pp = cost_par_step(&par_cl[cpos], 1); \
                        PAIR_COST2(MODEA, MODEB, cctxa, cctxb, pp, pp, 0, 1); \
                    } else {                                      \
                        if (livea)                                \
                            acca += cost_bit##MODEA(&aea, &sta, cctxa,    \
                                PAIR_CLASS_PAR(MODEA, cpos), 0,   \
                                1, v098);                               \
                        if (liveb)                                \
                            accb += cost_bit##MODEB(&aeb, &stb, cctxb,    \
                                PAIR_CLASS_PAR(MODEB, cpos), 0,   \
                                1, v098);                               \
                    }                                             \
                    if (j < 11) {                                 \
                        cctxa += MODEA == 5 || MODEA == 6 ? 3 : 1; \
                        cctxb += MODEB == 5 || MODEB == 6 ? 3 : 1; \
                        cpos++;                                   \
                    }                                             \
                }                                                 \
                if (share) {                                      \
                    int pp = cost_par_step(&par_cl[cpos], 0);     \
                    PAIR_COST2(MODEA, MODEB, cctxa, cctxb, pp, pp, 0, 0); \
                } else {                                          \
                    if (livea)                                    \
                        acca += cost_bit##MODEA(&aea, &sta, cctxa,        \
                            PAIR_CLASS_PAR(MODEA, cpos), 0, 0, v098);   \
                    if (liveb)                                    \
                        accb += cost_bit##MODEB(&aeb, &stb, cctxb,        \
                            PAIR_CLASS_PAR(MODEB, cpos), 0, 0, v098);   \
                }                                                 \
                for (j = bl - 2; j >= 0; j--) {                   \
                    int hi = (int)((m >> (j + 1)) & 1u);          \
                    int lctx = ((dist * 2 + hi) * 5 +             \
                                (j > 4 ? 4 : j));                 \
                    if (share) {                                  \
                        int bit = (int)((m >> j) & 1u);           \
                        int pp = cost_par_step(                   \
                            &par_cl[12 + lctx], bit);             \
                        PAIR_COST2(MODEA, MODEB, lbasea + lctx, lbaseb + lctx, pp, pp, 1, bit); \
                    } else {                                      \
                        if (livea)                                \
                            acca += cost_bit##MODEA(&aea, &sta,           \
                                lbasea + lctx,                    \
                                PAIR_LOWER_PAR(MODEA, lctx), 1,   \
                                (int)((m >> j) & 1u), v098);            \
                        if (liveb)                                \
                            accb += cost_bit##MODEB(&aeb, &stb,           \
                                lbaseb + lctx,                    \
                                PAIR_LOWER_PAR(MODEB, lctx), 1,   \
                                (int)((m >> j) & 1u), v098);            \
                    }                                             \
                    if (dist < 6)                                 \
                        dist++;                                   \
                }                                                 \
            }                                                     \
            if ((i & 31) == 31) {                                 \
                if (!v098) {                                      \
                    acca = aea.acc;                               \
                    accb = aeb.acc;                               \
                    pend = aea.pending > aeb.pending              \
                               ? aea.pending : aeb.pending;       \
                } else if (accdiff) \
                    accb = acca + (uint64_t)accdiff_v; \
                if (livea) {                                      \
                    uint64_t acc_lo =                             \
                        acca > pend           \
                            ? acca - pend : 0;          \
                    size_t alen_lb;                               \
                    acc_lo = acc_lo > (4ull << 20)                \
                                 ? acc_lo - (4ull << 20) : 0;     \
                    alen_lb = (size_t)((acc_lo +                  \
                                        (8ull << 20) - 1) /       \
                                       (8ull << 20));             \
                    if (len_pos + 1 + warm_bytes + alen_lb >      \
                        w_max_a) {                                \
                        *loa = len_pos + 1 + warm_bytes +         \
                               alen_lb;                           \
                        *hia = (size_t)-1 / 4;                    \
                        *dloa = 0;                                \
                        *dhia = 4;                                \
                        livea = 0;                                \
                        rca = 0;                                  \
                    }                                             \
                }                                                 \
                if (liveb) {                                      \
                    uint64_t acc_lo =                             \
                        accb > pend           \
                            ? accb - pend : 0;          \
                    size_t alen_lb;                               \
                    acc_lo = acc_lo > (4ull << 20)                \
                                 ? acc_lo - (4ull << 20) : 0;     \
                    alen_lb = (size_t)((acc_lo +                  \
                                        (8ull << 20) - 1) /       \
                                       (8ull << 20));             \
                    if (len_pos + 1 + warm_bytes + alen_lb >      \
                        w_max_b) {                                \
                        *lob = len_pos + 1 + warm_bytes +         \
                               alen_lb;                           \
                        *hib = (size_t)-1 / 4;                    \
                        *dlob = 0;                                \
                        *dhib = 4;                                \
                        liveb = 0;                                \
                        rcb = 0;                                  \
                    }                                             \
                }                                                 \
                if (!livea && !liveb)                             \
                    break;                                        \
            }                                                     \
            pc2a = pca;                                           \
            pca = pcnexta;                                        \
            pc2b = pcb;                                           \
            pcb = pcnextb;                                        \
            zpat = (r == 0 ? 8 : 0) | (zpat >> 1);                \
            s3 = s2;                                              \
            s2 = s1;                                              \
            s1 = r < 0 ? 0 : r == 0 ? 1 : 2;                      \
        }                                                         \
    }                                                             \
    if (livea || liveb) {                                         \
        /* Walk ran to completion (at least one mode              \
         * live): resid4 is fully filled, as in                   \
         * cost_channel_adaptive. */                              \
        if (resid4 != NULL)                                       \
            *resid4_done = 1;                                     \
    }                                                             \
    if (!v098) {                                                  \
        acca = aea.acc;                                           \
        accb = aeb.acc;                                           \
        pend = aea.pending > aeb.pending ? aea.pending             \
                                          : aeb.pending;          \
    } else if (accdiff) \
        accb = acca + (uint64_t)accdiff_v; \
    if (livea) {                                                  \
        uint64_t acc_lo = acca > pend          \
                              ? acca - pend : 0;         \
        uint64_t acc_hi = acca + pend +                 \
                          (4ull << 20);                           \
        size_t alen_lo, alen_hi;                                  \
        acc_lo = acc_lo > (4ull << 20)                            \
                     ? acc_lo - (4ull << 20) : 0;                 \
        alen_lo = (size_t)((acc_lo + (8ull << 20) - 1) /          \
                           (8ull << 20));                         \
        if (alen_lo < 1)                                          \
            alen_lo = 1;                                         \
        alen_hi = (size_t)((acc_hi + (8ull << 20) - 1) /          \
                           (8ull << 20));                         \
        if (alen_hi < 1)                                          \
            alen_hi = 1;                                         \
        *loa = len_pos + uvarint_len((uint32_t)alen_lo) +         \
               warm_bytes + alen_lo;                              \
        *hia = len_pos + uvarint_len((uint32_t)alen_hi) +         \
               warm_bytes + alen_hi;                              \
        *dloa = 5 - (int)uvarint_len((uint32_t)alen_hi);          \
        *dhia = 5 - (int)uvarint_len((uint32_t)alen_lo);          \
        if (*loa > w_max_a)                                       \
            rca = 0;                                              \
    }                                                             \
    if (liveb) {                                                  \
        uint64_t acc_lo = accb > pend          \
                              ? accb - pend : 0;         \
        uint64_t acc_hi = accb + pend +                 \
                          (4ull << 20);                           \
        size_t alen_lo, alen_hi;                                  \
        acc_lo = acc_lo > (4ull << 20)                            \
                     ? acc_lo - (4ull << 20) : 0;                 \
        alen_lo = (size_t)((acc_lo + (8ull << 20) - 1) /          \
                           (8ull << 20));                         \
        if (alen_lo < 1)                                          \
            alen_lo = 1;                                         \
        alen_hi = (size_t)((acc_hi + (8ull << 20) - 1) /          \
                           (8ull << 20));                         \
        if (alen_hi < 1)                                          \
            alen_hi = 1;                                         \
        *lob = len_pos + uvarint_len((uint32_t)alen_lo) +         \
               warm_bytes + alen_lo;                              \
        *hib = len_pos + uvarint_len((uint32_t)alen_hi) +         \
               warm_bytes + alen_hi;                              \
        *dlob = 5 - (int)uvarint_len((uint32_t)alen_hi);          \
        *dhib = 5 - (int)uvarint_len((uint32_t)alen_lo);          \
        if (*lob > w_max_b)                                       \
            rcb = 0;                                              \
    }                                                             \
    *rcb_out = rcb;                                               \
    return rca;                                                   \
}
static int v103_share_fast(void)
{
    return v103_shareclone() && v098_costacc() &&
           v096_parshare() && v099_parshare7() &&
           v101_ctxshare();
}
COST_PAIR_FN(cost_channel_adaptive45_old, 4, 5, 0, 0)
COST_PAIR_FN(cost_channel_adaptive45_new, 4, 5, 1, 0)
COST_PAIR_FN(cost_channel_adaptive45_fast, 4, 5, 1, 2)
static int cost_channel_adaptive45(const int32_t *x, size_t n, int depth,
                const adapt_cand *ch, size_t w_max_a,
                size_t w_max_b, int64_t *resid4,
                int *resid4_done, size_t *loa, size_t *hia,
                int *dloa, int *dhia, size_t *lob, size_t *hib,
                int *dlob, int *dhib, int *rcb_out)
{
    if (v103_shareclone() && v098_costacc() &&
            v096_parshare())
        return cost_channel_adaptive45_fast(x, n, depth, ch, w_max_a, w_max_b, resid4,
                resid4_done, loa, hia, dloa, dhia, lob,
                hib, dlob, dhib, rcb_out);
    return v098_costacc()
               ? cost_channel_adaptive45_new(x, n, depth, ch, w_max_a, w_max_b, resid4,
                resid4_done, loa, hia, dloa, dhia, lob,
                hib, dlob, dhib, rcb_out)
               : cost_channel_adaptive45_old(x, n, depth, ch, w_max_a, w_max_b, resid4,
                resid4_done, loa, hia, dloa, dhia, lob,
                hib, dlob, dhib, rcb_out);
}
COST_PAIR_FN(cost_pair47_old, 4, 7, 0, 0)
COST_PAIR_FN(cost_pair47_new, 4, 7, 1, 0)
COST_PAIR_FN(cost_pair47_fast, 4, 7, 1, 1)
static int cost_pair47(const int32_t *x, size_t n, int depth,
                const adapt_cand *ch, size_t w_max_a,
                size_t w_max_b, int64_t *resid4,
                int *resid4_done, size_t *loa, size_t *hia,
                int *dloa, int *dhia, size_t *lob, size_t *hib,
                int *dlob, int *dhib, int *rcb_out)
{
    if (v103_share_fast())
        return cost_pair47_fast(x, n, depth, ch, w_max_a, w_max_b, resid4,
                resid4_done, loa, hia, dloa, dhia, lob,
                hib, dlob, dhib, rcb_out);
    return v098_costacc()
               ? cost_pair47_new(x, n, depth, ch, w_max_a, w_max_b, resid4,
                resid4_done, loa, hia, dloa, dhia, lob,
                hib, dlob, dhib, rcb_out)
               : cost_pair47_old(x, n, depth, ch, w_max_a, w_max_b, resid4,
                resid4_done, loa, hia, dloa, dhia, lob,
                hib, dlob, dhib, rcb_out);
}
COST_PAIR_FN(cost_pair56_old, 5, 6, 0, 0)
COST_PAIR_FN(cost_pair56_new, 5, 6, 1, 0)
COST_PAIR_FN(cost_pair56_fast, 5, 6, 1, 1)
static int cost_pair56(const int32_t *x, size_t n, int depth,
                const adapt_cand *ch, size_t w_max_a,
                size_t w_max_b, int64_t *resid4,
                int *resid4_done, size_t *loa, size_t *hia,
                int *dloa, int *dhia, size_t *lob, size_t *hib,
                int *dlob, int *dhib, int *rcb_out)
{
    if (v103_share_fast())
        return cost_pair56_fast(x, n, depth, ch, w_max_a, w_max_b, resid4,
                resid4_done, loa, hia, dloa, dhia, lob,
                hib, dlob, dhib, rcb_out);
    return v098_costacc()
               ? cost_pair56_new(x, n, depth, ch, w_max_a, w_max_b, resid4,
                resid4_done, loa, hia, dloa, dhia, lob,
                hib, dlob, dhib, rcb_out)
               : cost_pair56_old(x, n, depth, ch, w_max_a, w_max_b, resid4,
                resid4_done, loa, hia, dloa, dhia, lob,
                hib, dlob, dhib, rcb_out);
}

/* Four-way fused costing (v0.93, encode speed only):
 * one residual walk computing the proven intervals of
 * modes 4, 5, 7 and 6 for the same candidate, exactly
 * as cost_pair47 + cost_pair56 (or, below level 18,
 * two single costings) would: each mode keeps its own
 * adapt_state, accumulator and w_max abort limit, so
 * every interval -- including a partial-lo interval
 * when a mode's proven lower bound passes its w_max
 * at a 32-residual check -- is identical to the
 * unfused call. Modes 4/5 share the pc cap 7 and
 * modes 7/6 the cap 11, so two pc/pc2 pairs suffice.
 * A mode that aborts stops updating its state; the
 * walk continues for the rest. resid4 semantics
 * mirror cost_channel_adaptive. Returns mode 4's
 * result; the other results are in the rc*_out
 * outputs. */
#define QUAD_ABORT(LIVE, ACC, PEND, WMAX, LO, HI, DLO, DHI, RC)   \
    if (LIVE) {                                                   \
        uint64_t acc_lo = (ACC) > (PEND) ? (ACC) - (PEND) : 0;    \
        size_t alen_lb;                                           \
        acc_lo = acc_lo > (4ull << 20)                            \
                     ? acc_lo - (4ull << 20) : 0;                 \
        alen_lb = (size_t)((acc_lo + (8ull << 20) - 1) /          \
                           (8ull << 20));                         \
        if (len_pos + 1 + warm_bytes + alen_lb > (WMAX)) {        \
            *(LO) = len_pos + 1 + warm_bytes + alen_lb;           \
            *(HI) = (size_t)-1 / 4;                               \
            *(DLO) = 0;                                           \
            *(DHI) = 4;                                           \
            LIVE = 0;                                             \
            RC = 0;                                               \
        }                                                         \
    }
#define QUAD_FIN(LIVE, ACC, PEND, WMAX, LO, HI, DLO, DHI, RC)     \
    if (LIVE) {                                                   \
        uint64_t acc_lo = (ACC) > (PEND) ? (ACC) - (PEND) : 0;    \
        uint64_t acc_hi = (ACC) + (PEND) + (4ull << 20);          \
        size_t alen_lo, alen_hi;                                  \
        acc_lo = acc_lo > (4ull << 20)                            \
                     ? acc_lo - (4ull << 20) : 0;                 \
        alen_lo = (size_t)((acc_lo + (8ull << 20) - 1) /          \
                           (8ull << 20));                         \
        if (alen_lo < 1)                                          \
            alen_lo = 1;                                         \
        alen_hi = (size_t)((acc_hi + (8ull << 20) - 1) /          \
                           (8ull << 20));                         \
        if (alen_hi < 1)                                          \
            alen_hi = 1;                                         \
        *(LO) = len_pos + uvarint_len((uint32_t)alen_lo) +        \
                warm_bytes + alen_lo;                             \
        *(HI) = len_pos + uvarint_len((uint32_t)alen_hi) +        \
                warm_bytes + alen_hi;                             \
        *(DLO) = 5 - (int)uvarint_len((uint32_t)alen_hi);         \
        *(DHI) = 5 - (int)uvarint_len((uint32_t)alen_lo);         \
        if (*(LO) > (WMAX))                                       \
            RC = 0;                                               \
    }
#define QUAD_PRE(LIVE, WMAX, LO, HI, DLO, DHI, RC)                \
    if (len_pos + 1 + warm_bytes + 1 > (WMAX)) {                  \
        *(LO) = len_pos + warm_bytes + 2;                         \
        *(HI) = (size_t)-1 / 4;                                   \
        *(DLO) = 0;                                               \
        *(DHI) = 4;                                               \
        LIVE = 0;                                                 \
        RC = 0;                                                   \
    }
#define COST_QUAD_FN(NAME, V098, SHAREMODE) \
static int NAME(const int32_t *x, size_t n, int depth, \
                         const adapt_cand *ch, size_t w_max4, \
                         size_t w_max5, size_t w_max7, \
                         size_t w_max6, int64_t *resid4, \
                         int *resid4_done, size_t *lo4, \
                         size_t *hi4, int *dlo4, int *dhi4, \
                         size_t *lo5, size_t *hi5, int *dlo5, \
                         int *dhi5, size_t *lo7, size_t *hi7, \
                         int *dlo7, int *dhi7, size_t *lo6, \
                         size_t *hi6, int *dlo6, int *dhi6, \
                         int *rc5_out, int *rc7_out, \
                         int *rc6_out) \
{ \
    size_t i, rn, warm_bytes, len_pos, bs; \
    adapt_state st4, st5, st7, st6; \
    arith_enc ae4, ae5, ae7, ae6; \
    int live4 = 1, live5 = 1, live7 = 1, live6 = 1; \
    int rc4 = 1, rc5 = 1, rc7 = 1, rc6 = 1; \
    int use_resid4, use_avx; \
    int pc_lo = 0, pc2_lo = 0, pc_hi = 0, pc2_hi = 0; \
    int zpat = 15, s1 = 1, s2 = 1, s3 = 1; \
    int64_t rbuf[256]; \
    int share = SHAREMODE ? 1 : v096_parshare(); \
    int share7 = SHAREMODE ? 1 : share && v099_parshare7(); \
    int share7ctx = SHAREMODE ? 1 \
                    : share7 && V098 && v101_ctxshare(); \
    int v098 = V098; \
    uint64_t acc4 = 0, acc5 = 0, acc7 = 0, acc6 = 0; \
    int64_t accdiff74 = 0, accdiff65 = 0; \
    int accdiff = SHAREMODE == 1 && v105_accdiff(); \
    uint64_t pend = 0; \
    uint32_t par_lo[32], par_hi[48], par_cl[82]; \
    if ((size_t)ch->order > n) { \
        *rc5_out = *rc7_out = *rc6_out = -1; \
        return -1; \
    } \
    if (ch->type == 5) { \
        size_t w = 2 + ((size_t)depth + 7) / 8; \
        *lo4 = *hi4 = *lo5 = *hi5 = *lo7 = *hi7 = *lo6 = \
            *hi6 = w; \
        *dlo4 = *dhi4 = *dlo5 = *dhi5 = *dlo7 = *dhi7 = \
            *dlo6 = *dhi6 = 4; \
        *rc5_out = w > w_max5 ? 0 : 1; \
        *rc7_out = w > w_max7 ? 0 : 1; \
        *rc6_out = w > w_max6 ? 0 : 1; \
        return w > w_max4 ? 0 : 1; \
    } \
    len_pos = 1 + (ch->type == 4 ? 1 + 2 * (size_t)ch->order \
                   : ch->type == 6 ? 2 + 2 * (size_t)ch->order \
                                   : 0); \
    warm_bytes = ((size_t)ch->order * (size_t)depth + 7) / 8; \
    QUAD_PRE(live4, w_max4, lo4, hi4, dlo4, dhi4, rc4) \
    QUAD_PRE(live5, w_max5, lo5, hi5, dlo5, dhi5, rc5) \
    QUAD_PRE(live7, w_max7, lo7, hi7, dlo7, dhi7, rc7) \
    QUAD_PRE(live6, w_max6, lo6, hi6, dlo6, dhi6, rc6) \
    adapt_init(&st4, 4); \
    adapt_init(&st5, 5); \
    adapt_init(&st7, 7); \
    adapt_init(&st6, 6); \
    if (share) { \
        cost_par_init_fs(par_lo, 32); \
        cost_par_init_fs(par_hi, 48); \
        cost_par_init_cl(par_cl); \
    } \
    ae4.acc = ae5.acc = ae7.acc = ae6.acc = 0; \
    ae4.pending = ae5.pending = ae7.pending = ae6.pending = 0; \
    rn = n - (size_t)ch->order; \
    use_resid4 = resid4 != NULL && *resid4_done; \
    use_avx = !use_resid4 && \
              adapt_resid_avx_ok(ch->type, ch->order); \
    for (bs = 0; bs < rn && (live4 || live5 || live7 || live6); \
         bs += 256) { \
        size_t be = bs + 256 < rn ? bs + 256 : rn; \
        if (use_avx) \
            adapt_resid_block_avx2( \
                x, (size_t)ch->order + bs, be - bs, ch->coef, \
                ch->order, ch->shift, 1, \
                resid4 != NULL ? resid4 + bs : rbuf, NULL); \
        for (i = bs; i < be; i++) { \
            int64_t r; \
            int pcnext_lo = 0, pcnext_hi = 0; \
            int ctxsh = share7ctx && pc_lo < 7; \
            if (use_resid4) { \
                r = resid4[i]; \
            } else if (use_avx) { \
                r = resid4 != NULL ? resid4[i] : rbuf[i - bs]; \
            } else { \
                size_t idx = (size_t)ch->order + i; \
                r = (int64_t)x[idx] - \
                    predict_r(x, idx, ch->type, ch->coef, \
                              ch->order, ch->shift, 1); \
                if (resid4 != NULL) \
                    resid4[i] = r; \
            } \
            if (r == 0) { \
                if (v098) \
                    pend++; \
                if (share) { \
                    int pp_lo = 0, pp_hi = 0; \
                    if (share7 && pc_lo < 7) { \
                        /* pc_lo<7 => pc_hi == pc_lo and all \
                         * four modes visit this flag parent \
                         * together (v0.99); par_hi[pc_hi] is \
                         * then never used. */ \
                        if (live4 || live5 || live7 || live6) \
                            pp_lo = pp_hi = cost_par_step( \
                                &par_lo[pc_lo], 1); \
                    } else { \
                        if (live4 || live5) \
                            pp_lo = cost_par_step( \
                                &par_lo[pc_lo], 1); \
                        if (live7 || live6) \
                            pp_hi = cost_par_step( \
                                &par_hi[pc_hi], 1); \
                    } \
                    QUAD_COST4(PAIR_FLAG_CTX(4, pc_lo, pc2_lo), PAIR_FLAG_CTX(5, pc_lo, pc2_lo), PAIR_FLAG_CTX(7, pc_hi, pc2_hi), PAIR_FLAG_CTX(6, pc_hi, pc2_hi), pp_lo, pp_hi, 0, 1); \
                } else { \
                    if (live4) \
                        acc4 += cost_bit4(&ae4, &st4, \
                                  PAIR_FLAG_CTX(4, pc_lo, pc2_lo), \
                                  PAIR_FLAG_PAR(4, pc_lo), 0, 1, v098); \
                    if (live5) \
                        acc5 += cost_bit5(&ae5, &st5, \
                                  PAIR_FLAG_CTX(5, pc_lo, pc2_lo), \
                                  PAIR_FLAG_PAR(5, pc_lo), 0, 1, v098); \
                    if (live7) \
                        acc7 += cost_bit7(&ae7, &st7, \
                                  PAIR_FLAG_CTX(7, pc_hi, pc2_hi), \
                                  PAIR_FLAG_PAR(7, pc_hi), 0, 1, v098); \
                    if (live6) \
                        acc6 += cost_bit6(&ae6, &st6, \
                                  PAIR_FLAG_CTX(6, pc_hi, pc2_hi), \
                                  PAIR_FLAG_PAR(6, pc_hi), 0, 1, v098); \
                } \
            } else { \
                uint64_t m = r > 0 ? (uint64_t)r \
                                   : (uint64_t)(-r); \
                int bl = bitlen64(m), j; \
                int cctx4 = PAIR_CLASS_BASE(4, pc_lo, pc2_lo); \
                int cctx5 = PAIR_CLASS_BASE(5, pc_lo, pc2_lo); \
                int cctx7 = PAIR_CLASS_BASE(7, pc_hi, pc2_hi); \
                int cctx6 = PAIR_CLASS_BASE(6, pc_hi, pc2_hi); \
                int lbase4 = PAIR_LOWER_BASE(4, pc_lo); \
                int lbase5 = PAIR_LOWER_BASE(5, pc_lo); \
                int lbase7 = PAIR_LOWER_BASE(7, pc_hi); \
                int lbase6 = PAIR_LOWER_BASE(6, pc_hi); \
                int dist = 0, cpos = 0; \
                if (v098) \
                    pend += 2 * bl + 1; \
                pcnext_lo = bl > 7 ? 7 : bl; \
                pcnext_hi = bl > 11 ? 11 : bl; \
                if (share) { \
                    int pp_lo = 0, pp_hi = 0; \
                    if (share7 && pc_lo < 7) { \
                        if (live4 || live5 || live7 || live6) \
                            pp_lo = pp_hi = cost_par_step( \
                                &par_lo[pc_lo], 0); \
                    } else { \
                        if (live4 || live5) \
                            pp_lo = cost_par_step( \
                                &par_lo[pc_lo], 0); \
                        if (live7 || live6) \
                            pp_hi = cost_par_step( \
                                &par_hi[pc_hi], 0); \
                    } \
                    QUAD_COST4(PAIR_FLAG_CTX(4, pc_lo, pc2_lo), PAIR_FLAG_CTX(5, pc_lo, pc2_lo), PAIR_FLAG_CTX(7, pc_hi, pc2_hi), PAIR_FLAG_CTX(6, pc_hi, pc2_hi), pp_lo, pp_hi, 0, 0); \
                    if (share7 && pc_lo < 7) { \
                        if (live4 || live5 || live7 || live6) \
                            pp_lo = pp_hi = cost_par_step( \
                                &par_lo[8 + pc_lo * 3 + s1], \
                                r > 0); \
                    } else { \
                        if (live4 || live5) \
                            pp_lo = cost_par_step( \
                                &par_lo[8 + pc_lo * 3 + s1], \
                                r > 0); \
                        if (live7 || live6) \
                            pp_hi = cost_par_step( \
                                &par_hi[12 + pc_hi * 3 + s1], \
                                r > 0); \
                    } \
                    QUAD_COST4(PAIR_SIGN_CTX(4, pc_lo, pc2_lo), PAIR_SIGN_CTX(5, pc_lo, pc2_lo), PAIR_SIGN_CTX(7, pc_hi, pc2_hi), PAIR_SIGN_CTX(6, pc_hi, pc2_hi), pp_lo, pp_hi, 0, r > 0); \
                } else { \
                    if (live4) { \
                        acc4 += cost_bit4(&ae4, &st4, \
                                  PAIR_FLAG_CTX(4, pc_lo, pc2_lo), \
                                  PAIR_FLAG_PAR(4, pc_lo), 0, 0, v098); \
                        acc4 += cost_bit4(&ae4, &st4, \
                                  PAIR_SIGN_CTX(4, pc_lo, pc2_lo), \
                                  PAIR_SIGN_PAR(4, pc_lo), 0, \
                                  r > 0, v098); \
                    } \
                    if (live5) { \
                        acc5 += cost_bit5(&ae5, &st5, \
                                  PAIR_FLAG_CTX(5, pc_lo, pc2_lo), \
                                  PAIR_FLAG_PAR(5, pc_lo), 0, 0, v098); \
                        acc5 += cost_bit5(&ae5, &st5, \
                                  PAIR_SIGN_CTX(5, pc_lo, pc2_lo), \
                                  PAIR_SIGN_PAR(5, pc_lo), 0, \
                                  r > 0, v098); \
                    } \
                    if (live7) { \
                        acc7 += cost_bit7(&ae7, &st7, \
                                  PAIR_FLAG_CTX(7, pc_hi, pc2_hi), \
                                  PAIR_FLAG_PAR(7, pc_hi), 0, 0, v098); \
                        acc7 += cost_bit7(&ae7, &st7, \
                                  PAIR_SIGN_CTX(7, pc_hi, pc2_hi), \
                                  PAIR_SIGN_PAR(7, pc_hi), 0, \
                                  r > 0, v098); \
                    } \
                    if (live6) { \
                        acc6 += cost_bit6(&ae6, &st6, \
                                  PAIR_FLAG_CTX(6, pc_hi, pc2_hi), \
                                  PAIR_FLAG_PAR(6, pc_hi), 0, 0, v098); \
                        acc6 += cost_bit6(&ae6, &st6, \
                                  PAIR_SIGN_CTX(6, pc_hi, pc2_hi), \
                                  PAIR_SIGN_PAR(6, pc_hi), 0, \
                                  r > 0, v098); \
                    } \
                } \
                for (j = 0; j < bl - 1; j++) { \
                    if (share) { \
                        int pp = cost_par_step(&par_cl[cpos], 1); \
                        QUAD_COST4(cctx4, cctx5, cctx7, cctx6, pp, pp, 0, 1); \
                    } else { \
                        if (live4) \
                            acc4 += cost_bit4(&ae4, &st4, cctx4, \
                                      PAIR_CLASS_PAR(4, cpos), 0, \
                                      1, v098); \
                        if (live5) \
                            acc5 += cost_bit5(&ae5, &st5, cctx5, \
                                      PAIR_CLASS_PAR(5, cpos), 0, \
                                      1, v098); \
                        if (live7) \
                            acc7 += cost_bit7(&ae7, &st7, cctx7, \
                                      PAIR_CLASS_PAR(7, cpos), 0, \
                                      1, v098); \
                        if (live6) \
                            acc6 += cost_bit6(&ae6, &st6, cctx6, \
                                      PAIR_CLASS_PAR(6, cpos), 0, \
                                      1, v098); \
                    } \
                    if (j < 11) { \
                        cctx4 += 1; \
                        cctx5 += 3; \
                        cctx7 += 1; \
                        cctx6 += 3; \
                        cpos++; \
                    } \
                } \
                if (share) { \
                    int pp = cost_par_step(&par_cl[cpos], 0); \
                    QUAD_COST4(cctx4, cctx5, cctx7, cctx6, pp, pp, 0, 0); \
                } else { \
                    if (live4) \
                        acc4 += cost_bit4(&ae4, &st4, cctx4, \
                                  PAIR_CLASS_PAR(4, cpos), 0, 0, v098); \
                    if (live5) \
                        acc5 += cost_bit5(&ae5, &st5, cctx5, \
                                  PAIR_CLASS_PAR(5, cpos), 0, 0, v098); \
                    if (live7) \
                        acc7 += cost_bit7(&ae7, &st7, cctx7, \
                                  PAIR_CLASS_PAR(7, cpos), 0, 0, v098); \
                    if (live6) \
                        acc6 += cost_bit6(&ae6, &st6, cctx6, \
                                  PAIR_CLASS_PAR(6, cpos), 0, 0, v098); \
                } \
                for (j = bl - 2; j >= 0; j--) { \
                    int hi = (int)((m >> (j + 1)) & 1u); \
                    int lctx = ((dist * 2 + hi) * 5 + \
                                (j > 4 ? 4 : j)); \
                    if (share) { \
                        int bit = (int)((m >> j) & 1u); \
                        int pp = cost_par_step( \
                            &par_cl[12 + lctx], bit); \
                        QUAD_COST4(lbase4 + lctx, lbase5 + lctx, lbase7 + lctx, lbase6 + lctx, pp, pp, 1, bit); \
                    } else { \
                        if (live4) \
                            acc4 += cost_bit4(&ae4, &st4, lbase4 + lctx, \
                                      PAIR_LOWER_PAR(4, lctx), 1, \
                                      (int)((m >> j) & 1u), v098); \
                        if (live5) \
                            acc5 += cost_bit5(&ae5, &st5, lbase5 + lctx, \
                                      PAIR_LOWER_PAR(5, lctx), 1, \
                                      (int)((m >> j) & 1u), v098); \
                        if (live7) \
                            acc7 += cost_bit7(&ae7, &st7, lbase7 + lctx, \
                                      PAIR_LOWER_PAR(7, lctx), 1, \
                                      (int)((m >> j) & 1u), v098); \
                        if (live6) \
                            acc6 += cost_bit6(&ae6, &st6, lbase6 + lctx, \
                                      PAIR_LOWER_PAR(6, lctx), 1, \
                                      (int)((m >> j) & 1u), v098); \
                    } \
                    if (dist < 6) \
                        dist++; \
                } \
            } \
            if ((i & 31) == 31) { \
                if (!v098) { \
                    acc4 = ae4.acc; \
                    acc5 = ae5.acc; \
                    acc7 = ae7.acc; \
                    acc6 = ae6.acc; \
                    pend = ae4.pending; \
                    if (ae5.pending > pend) pend = ae5.pending; \
                    if (ae7.pending > pend) pend = ae7.pending; \
                    if (ae6.pending > pend) pend = ae6.pending; \
                } else if (accdiff) { \
                    acc7 = acc4 + (uint64_t)accdiff74; \
                    acc6 = acc5 + (uint64_t)accdiff65; \
                } \
                QUAD_ABORT(live4, acc4, pend, w_max4, lo4, hi4, dlo4, \
                           dhi4, rc4) \
                QUAD_ABORT(live5, acc5, pend, w_max5, lo5, hi5, dlo5, \
                           dhi5, rc5) \
                QUAD_ABORT(live7, acc7, pend, w_max7, lo7, hi7, dlo7, \
                           dhi7, rc7) \
                QUAD_ABORT(live6, acc6, pend, w_max6, lo6, hi6, dlo6, \
                           dhi6, rc6) \
                if (!live4 && !live5 && !live7 && !live6) \
                    break; \
            } \
            pc2_lo = pc_lo; \
            pc_lo = pcnext_lo; \
            pc2_hi = pc_hi; \
            pc_hi = pcnext_hi; \
            zpat = (r == 0 ? 8 : 0) | (zpat >> 1); \
            s3 = s2; \
            s2 = s1; \
            s1 = r < 0 ? 0 : r == 0 ? 1 : 2; \
        } \
    } \
    if (live4 || live5 || live7 || live6) { \
        if (resid4 != NULL) \
            *resid4_done = 1; \
    } \
    if (!v098) { \
        acc4 = ae4.acc; \
        acc5 = ae5.acc; \
        acc7 = ae7.acc; \
        acc6 = ae6.acc; \
        pend = ae4.pending; \
        if (ae5.pending > pend) pend = ae5.pending; \
        if (ae7.pending > pend) pend = ae7.pending; \
        if (ae6.pending > pend) pend = ae6.pending; \
    } else if (accdiff) { \
        acc7 = acc4 + (uint64_t)accdiff74; \
        acc6 = acc5 + (uint64_t)accdiff65; \
    } \
    QUAD_FIN(live4, acc4, pend, w_max4, lo4, hi4, dlo4, dhi4, rc4) \
    QUAD_FIN(live5, acc5, pend, w_max5, lo5, hi5, dlo5, dhi5, rc5) \
    QUAD_FIN(live7, acc7, pend, w_max7, lo7, hi7, dlo7, dhi7, rc7) \
    QUAD_FIN(live6, acc6, pend, w_max6, lo6, hi6, dlo6, dhi6, rc6) \
    *rc5_out = rc5; \
    *rc7_out = rc7; \
    *rc6_out = rc6; \
    return rc4; \
}
COST_QUAD_FN(cost_quad4576_old, 0, 0)
COST_QUAD_FN(cost_quad4576_new, 1, 0)
COST_QUAD_FN(cost_quad4576_fast, 1, 1)
static int cost_quad4576(const int32_t *x, size_t n, int depth,
                         const adapt_cand *ch, size_t w_max4,
                         size_t w_max5, size_t w_max7,
                         size_t w_max6, int64_t *resid4,
                         int *resid4_done, size_t *lo4,
                         size_t *hi4, int *dlo4, int *dhi4,
                         size_t *lo5, size_t *hi5, int *dlo5,
                         int *dhi5, size_t *lo7, size_t *hi7,
                         int *dlo7, int *dhi7, size_t *lo6,
                         size_t *hi6, int *dlo6, int *dhi6,
                         int *rc5_out, int *rc7_out,
                         int *rc6_out)
{
    if (v103_share_fast())
        return cost_quad4576_fast(x, n, depth, ch, w_max4, w_max5, w_max7, w_max6,
                resid4, resid4_done, lo4, hi4, dlo4, dhi4,
                lo5, hi5, dlo5, dhi5, lo7, hi7, dlo7, dhi7,
                lo6, hi6, dlo6, dhi6, rc5_out, rc7_out,
                rc6_out);
    return v098_costacc()
               ? cost_quad4576_new(x, n, depth, ch, w_max4, w_max5, w_max7, w_max6,
                resid4, resid4_done, lo4, hi4, dlo4, dhi4,
                lo5, hi5, dlo5, dhi5, lo7, hi7, dlo7, dhi7,
                lo6, hi6, dlo6, dhi6, rc5_out, rc7_out,
                rc6_out)
               : cost_quad4576_old(x, n, depth, ch, w_max4, w_max5, w_max7, w_max6,
                resid4, resid4_done, lo4, hi4, dlo4, dhi4,
                lo5, hi5, dlo5, dhi5, lo7, hi7, dlo7, dhi7,
                lo6, hi6, dlo6, dhi6, rc5_out, rc7_out,
                rc6_out);
}
#undef QUAD_PRE
#undef QUAD_ABORT
#undef QUAD_FIN
#undef COST_PAIR_FN
#undef PAIR_FLAG_CTX
#undef PAIR_FLAG_PAR
#undef PAIR_SIGN_CTX
#undef PAIR_SIGN_PAR
#undef PAIR_CLASS_BASE
#undef PAIR_CLASS_PAR
#undef PAIR_LOWER_BASE
#undef PAIR_LOWER_PAR

/* Entropy mode 11 (payload v11, encode level 10):
 * segmented-adaptive. The mode 6 segment predictor
 * candidates (chosen per segment by exact Rice costing,
 * cached and shared with the mode 6 trial) with the
 * residuals coded by one continuous mode 4 (or mode 5)
 * adaptive arithmetic stream instead of per-segment
 * Rice: predictor refresh for nonstationary frames
 * without giving up context modelling. Substream:
 *   u8: type field 7, segment-size code (1024 << code
 *     samples) in bits 3..5, bit 6 set for mode 5
 *     contexts (clear for mode 4), bit 7 set for the
 *     wasted-bits form (a waste byte follows; segments
 *     code x >> waste at depth - waste, as in mode 6)
 *   one predictor header per segment: u8 type 0..4/6
 *     (bits 3..7 zero), LPC header as in the adaptive
 *     substream for types 4/6; no Rice parameters
 *   uvarint arithmetic-stream length, warmup (first
 *     segment's order samples) bit-packed and padded,
 *     then the arithmetic stream; prediction history
 *     and context state run across segment boundaries.
 * Trialled at level 10 with 4096- and 8192-sample
 * segments, each also on wasted-bits-shifted samples
 * when the channel has waste >= 1, exact-chosen per
 * frame against the level 9 result, so a level-10
 * frame never regresses. */
static size_t encode_channel_seg_adaptive(const int32_t *x,
                                          size_t n, int depth,
                                          const seg_cands *seg,
                                          int ctx_mode, int waste,
                                          uint8_t *out, size_t cap,
                                          size_t w_max,
                                          int *delta_out)
{
    size_t pos = 0, i, si2, len_pos, warm_bytes;
    size_t dummy_lo, dummy_hi;
    int dummy_dlo, dummy_dhi;
    size_t *lo_out = &dummy_lo, *hi_out = &dummy_hi;
    int *delta_lo_out = &dummy_dlo;
    int *delta_hi_out = &dummy_dhi;
    size_t seg_len = seg->seg_len;
    size_t nseg = (n + seg_len - 1) / seg_len;
    int seg_code = 0;
    adapt_state st;
    arith_enc ae;
    bit_writer bw;
    uint64_t cost_acc = 0, cost_pend = 0; /* SEG loop dummies */
    int v098 = v099_aeemit(); /* ae_bit fast-emit flag */
    while ((1024u << seg_code) < seg_len)
        seg_code++;
    if (cap < 1)
        return 0;
    out[pos++] = (uint8_t)(7 | (seg_code << 3) |
                           (ctx_mode == 5 || ctx_mode == 6 ? 0x40u : 0u) |
                           (waste > 0 ? 0x80u : 0u));
    if (waste > 0) {
        if (pos + 1 > cap)
            return 0;
        out[pos++] = (uint8_t)waste;
    }
    for (si2 = 0; si2 < nseg; si2++) {
        const adapt_cand *sc = &seg->cand[si2];
        int j;
        size_t hdr = 1 + (sc->type == 4
                              ? 1 + 2 * (size_t)sc->order
                              : sc->type == 6
                                    ? 2 + 2 * (size_t)sc->order
                                    : 0);
        if (pos + hdr > cap)
            return 0;
        out[pos++] = (uint8_t)sc->type;
        if (sc->type == 4) {
            out[pos++] = (uint8_t)((sc->order - 1) |
                                   ((sc->shift - 8) << 5));
        } else if (sc->type == 6) {
            out[pos++] = (uint8_t)(sc->order - 1);
            out[pos++] = (uint8_t)sc->shift;
        }
        if (sc->type == 4 || sc->type == 6)
            for (j = 0; j < sc->order; j++) {
                uint16_t u = (uint16_t)sc->coef[j];
                out[pos++] = (uint8_t)u;
                out[pos++] = (uint8_t)(u >> 8);
            }
    }
    if (pos + 5 > cap)
        return 0;
    len_pos = pos;
    pos += 5; /* uvarint length, backpatched (may shrink) */
    bw.out = out;
    bw.cap = cap;
    bw.pos = pos;
    bw.acc = 0;
    bw.nbits = 0;
    bw.err = 0;
    for (i = 0; i < (size_t)seg->cand[0].order; i++)
        bw_put(&bw, (uint32_t)x[i] & ((1u << depth) - 1u), depth);
    bw_flush(&bw);
    if (bw.err)
        return 0;
    warm_bytes = bw.pos - pos;
    adapt_init(&st, ctx_mode);
    ae.low = 0;
    ae.high = 0xffffffffu;
    ae.pending = 0;
    ae.out = out;
    ae.cap = cap;
    ae.pos = bw.pos;
    ae.acc = 0;
    ae.nbits = 0;
    ae.err = 0;
    (void)lo_out; (void)hi_out;
    (void)delta_lo_out; (void)delta_hi_out;
#define SEG_ADAPT_LOOP(MODE, AE_BIT, COST)                                  \
    do {                                                              \
        int pc = 0, pc2 = 0, zpat = 15, s1 = 1, s2 = 1, s3 = 1;      \
        size_t si3, bs, idx;                                          \
        int64_t rbuf[256];                                            \
        for (si3 = 0; si3 < nseg; si3++) {                            \
          const adapt_cand *sc = &seg->cand[si3];                     \
          size_t seg_start = si3 * seg_len;                           \
          size_t seg_end = seg_start + seg_len < n                    \
                               ? seg_start + seg_len                  \
                               : n;                                   \
          int use_avx = adapt_resid_avx_ok(sc->type, sc->order);      \
          if (seg_start < (size_t)seg->cand[0].order)                 \
              seg_start = (size_t)seg->cand[0].order;                 \
          for (bs = seg_start; bs < seg_end; bs += 256) {             \
            size_t be = bs + 256 < seg_end ? bs + 256 : seg_end;      \
            if (use_avx)                                              \
                adapt_resid_block_avx2(x, bs, be - bs, sc->coef,      \
                                       sc->order, sc->shift, 1,       \
                                       rbuf, NULL);                   \
            for (idx = bs; idx < be; idx++) {                         \
            int64_t r = use_avx                                       \
                            ? rbuf[idx - bs]                          \
                            : (int64_t)x[idx] -                       \
                                  predict_r(x, idx, sc->type,         \
                                            sc->coef, sc->order,      \
                                            sc->shift, 1);            \
            int pc_next = 0;                                          \
            if (r == 0) {                                             \
                if (COST && v098) cost_pend++;                        \
                if (COST) cost_acc += AE_BIT(&ae, &st,                                      \
                       MODE == 5 || MODE == 6                     \
                           ? (pc * 16 + zpat) * 2 + (pc2 >= 3)        \
                                 : pc * 16 + zpat,                    \
                       (MODE == 6 ? 2304 : MODE == 5 ? 1536 : MODE == 7 ? 1500 : 1008) + pc, 0, 1, v098); else AE_BIT(&ae, &st,                                      \
                       MODE == 5 || MODE == 6                     \
                           ? (pc * 16 + zpat) * 2 + (pc2 >= 3)        \
                                 : pc * 16 + zpat,                    \
                       (MODE == 6 ? 2304 : MODE == 5 ? 1536 : MODE == 7 ? 1500 : 1008) + pc, 0, 1, v098);         \
            } else {                                                  \
                uint64_t m = r > 0 ? (uint64_t)r : (uint64_t)(-r);    \
                int bl = bitlen64(m), j;                              \
                int cbase = MODE == 5 || MODE == 6                     \
                    ? (MODE == 6 ? 1032 : 688) + (pc * 12) * 3 + (pc2 > pc ? 2 : pc2 < pc ? 0 : 1) \
                    : (MODE == 7 ? 516 : 352) + pc * 12;                                  \
                int cstep = MODE == 5 || MODE == 6 ? 3 : 1;                        \
                int lbase = MODE == 6 ? 1464 + pc * 70                \
                            : MODE == 5 ? 976 + pc * 70                 \
                            : MODE == 7 ? 660 + pc * 70               \
                                      : 448 + pc * 70;                \
                pc_next = bl > (MODE >= 6 ? 11 : 7) ? (MODE >= 6 ? 11 : 7) : bl;                            \
                if (COST && v098) cost_pend += 2 * bl + 1;            \
                if (COST) cost_acc += AE_BIT(&ae, &st,                                      \
                       MODE == 5 || MODE == 6                     \
                           ? (pc * 16 + zpat) * 2 + (pc2 >= 3)        \
                                 : pc * 16 + zpat,                    \
                       (MODE == 6 ? 2304 : MODE == 5 ? 1536 : MODE == 7 ? 1500 : 1008) + pc, 0, 0, v098); else AE_BIT(&ae, &st,                                      \
                       MODE == 5 || MODE == 6                     \
                           ? (pc * 16 + zpat) * 2 + (pc2 >= 3)        \
                                 : pc * 16 + zpat,                    \
                       (MODE == 6 ? 2304 : MODE == 5 ? 1536 : MODE == 7 ? 1500 : 1008) + pc, 0, 0, v098);         \
                if (COST) cost_acc += AE_BIT(&ae, &st,                                      \
                       MODE == 5 || MODE == 6                     \
                           ? (MODE == 6 ? 384 : 256) + (((pc * 3 + s1) * 3 + s2) * 3 + s3) * 2 + (pc2 >= 2) \
                                 : (MODE == 7 ? 192 : 128) + ((pc * 3 + s1) * 3 + s2) * 3 \
                                       + s3,                          \
                       (MODE == 6 ? 2316 : MODE == 5 ? 1544 : MODE == 7 ? 1512 : 1016) + pc * 3 + s1, 0,    \
                       r > 0, v098); else AE_BIT(&ae, &st,                                      \
                       MODE == 5 || MODE == 6                     \
                           ? (MODE == 6 ? 384 : 256) + (((pc * 3 + s1) * 3 + s2) * 3 + s3) * 2 + (pc2 >= 2) \
                                 : (MODE == 7 ? 192 : 128) + ((pc * 3 + s1) * 3 + s2) * 3 \
                                       + s3,                          \
                       (MODE == 6 ? 2316 : MODE == 5 ? 1544 : MODE == 7 ? 1512 : 1016) + pc * 3 + s1, 0,    \
                       r > 0, v098);                                        \
                {                                                     \
                    int cctx = cbase, dist = 0, cpos = 0;             \
                    for (j = 0; j < bl - 1; j++) {                    \
                        if (COST) cost_acc += AE_BIT(&ae, &st, cctx,                        \
                               (MODE == 6 ? 2352 : MODE == 5 ? 1568 : MODE == 7 ? 1548 : 1040) + cpos,      \
                               0, 1, v098); else AE_BIT(&ae, &st, cctx,                        \
                               (MODE == 6 ? 2352 : MODE == 5 ? 1568 : MODE == 7 ? 1548 : 1040) + cpos,      \
                               0, 1, v098);                                 \
                        if (j < 11) {                                 \
                            cctx += cstep;                            \
                            cpos++;                                   \
                        }                                             \
                    }                                                 \
                    if (COST) cost_acc += AE_BIT(&ae, &st, cctx,                            \
                           (MODE == 6 ? 2352 : MODE == 5 ? 1568 : MODE == 7 ? 1548 : 1040) + cpos, 0, 0, v098); else AE_BIT(&ae, &st, cctx,                            \
                           (MODE == 6 ? 2352 : MODE == 5 ? 1568 : MODE == 7 ? 1548 : 1040) + cpos, 0, 0, v098);   \
                    for (j = bl - 2; j >= 0; j--) {                   \
                        int hi = (int)((m >> (j + 1)) & 1u);          \
                        if (COST) cost_acc += AE_BIT(&ae, &st,                              \
                               lbase + ((dist * 2 + hi) * 5 +         \
                                        (j > 4 ? 4 : j)),             \
                               (MODE == 6 ? 2364 : MODE == 5 ? 1580 : MODE == 7 ? 1560 : 1052) +            \
                                   (dist * 2 + hi) * 5 +              \
                                   (j > 4 ? 4 : j),                   \
                               1, (int)((m >> j) & 1u), v098); else AE_BIT(&ae, &st,                              \
                               lbase + ((dist * 2 + hi) * 5 +         \
                                        (j > 4 ? 4 : j)),             \
                               (MODE == 6 ? 2364 : MODE == 5 ? 1580 : MODE == 7 ? 1560 : 1052) +            \
                                   (dist * 2 + hi) * 5 +              \
                                   (j > 4 ? 4 : j),                   \
                               1, (int)((m >> j) & 1u), v098);              \
                        if (dist < 6)                                 \
                            dist++;                                   \
                    }                                                 \
                }                                                     \
            }                                                         \
            if (ae.err)                                               \
                return 0;                                             \
            if ((idx & 31) == 31) {                                   \
                size_t alen_lb;                                       \
                if (COST) {                                           \
                    uint64_t acc_lo;                                  \
                    if (!v098) {                                      \
                        cost_acc = ae.acc;                            \
                        cost_pend = ae.pending;                       \
                    }                                                 \
                    acc_lo = cost_acc > cost_pend                     \
                                 ? cost_acc - cost_pend : 0;          \
                    acc_lo = acc_lo > (4ull << 20)                    \
                                 ? acc_lo - (4ull << 20)              \
                                 : 0;                                 \
                    alen_lb = (size_t)((acc_lo + (8ull << 20) - 1) /  \
                                       (8ull << 20));                 \
                    if (len_pos + 1 + warm_bytes + alen_lb > w_max) { \
                        *lo_out = len_pos + 1 + warm_bytes +  \
                                  alen_lb;                    \
                        *hi_out = (size_t)-1 / 4;             \
                        *delta_lo_out = 0;                    \
                        *delta_hi_out = 4;                    \
                        return 0;                                     \
                    }                                         \
                } else {                                              \
                    alen_lb =                                         \
                        (size_t)((8 * (ae.pos - bw.pos) +             \
                                  (size_t)ae.nbits +                  \
                                  (size_t)ae.pending + 2 + 7) /       \
                                 8);                                  \
                    if (len_pos + uvarint_len((uint32_t)alen_lb) +    \
                            warm_bytes + alen_lb >                    \
                        w_max)                                        \
                        return 0;                                     \
                }                                                     \
            }                                                         \
            pc2 = pc;                                                 \
            pc = pc_next;                                             \
            zpat = (r == 0 ? 8 : 0) | (zpat >> 1);                    \
            s3 = s2;                                                  \
            s2 = s1;                                                  \
            s1 = r < 0 ? 0 : r == 0 ? 1 : 2;                          \
            }                                                         \
          }                                                           \
        }                                                             \
    } while (0)
    if (ctx_mode == 5)
        SEG_ADAPT_LOOP(5, ae_bit5, 0);
    else if (ctx_mode == 6)
        SEG_ADAPT_LOOP(6, ae_bit6, 0);
    else if (ctx_mode == 7)
        SEG_ADAPT_LOOP(7, ae_bit7, 0);
    else
        SEG_ADAPT_LOOP(4, ae_bit4, 0);
    if (ae_finish(&ae) == 0)
        return 0;
    {
        size_t alen = ae.pos - bw.pos;
        size_t llen = uvarint_len((uint32_t)alen);
        size_t total = ae.pos - len_pos - 5 + llen;
        memmove(out + len_pos + llen, out + len_pos + 5,
                ae.pos - (len_pos + 5));
        write_uvarint(out + len_pos, (uint32_t)alen);
        *delta_out = (int)(5 - llen);
        return len_pos + total;
    }
}

/* Cost one segmented-adaptive substream (v0.69, encode
 * speed only): the identical residual/context/probability
 * sequence as encode_channel_seg_adaptive (same
 * SEG_ADAPT_LOOP macro) accumulating the ideal code
 * length instead of running the arithmetic coder, giving
 * the proven finished-length interval of the v0.62
 * costing (see adapt_logtab) for the mode 11 substream
 * layout: len_pos covers the type/waste bytes and the
 * per-segment predictor headers. Returns 1 with the
 * interval and delta range, 0 when the finished length
 * provably exceeds w_max, or -1 when costing does not
 * apply (caller falls back to trial encodes). */
static int cost_channel_seg_adaptive(const int32_t *x,
                                     size_t n, int depth,
                                     const seg_cands *seg,
                                     int ctx_mode, int waste,
                                     size_t w_max,
                                     size_t *lo_out,
                                     size_t *hi_out,
                                     int *delta_lo_out,
                                     int *delta_hi_out)
{
    size_t si2, len_pos, warm_bytes;
    size_t seg_len = seg->seg_len;
    size_t nseg = (n + seg_len - 1) / seg_len;
    adapt_state st;
    arith_enc ae;
    bit_writer bw;
    uint64_t cost_acc = 0, cost_pend = 0;
    int v098 = v098_costacc();
    uint64_t acc_lo, acc_hi;
    size_t alen_lo, alen_hi;
    if ((size_t)seg->cand[0].order > n)
        return -1;
    len_pos = 1 + (waste > 0 ? 1 : 0);
    for (si2 = 0; si2 < nseg; si2++) {
        const adapt_cand *sc = &seg->cand[si2];
        len_pos += 1 + (sc->type == 4
                            ? 1 + 2 * (size_t)sc->order
                            : sc->type == 6
                                  ? 2 + 2 * (size_t)sc->order
                                  : 0);
    }
    warm_bytes = ((size_t)seg->cand[0].order *
                      (size_t)depth +
                  7) /
                 8;
    if (len_pos + 1 + warm_bytes + 1 > w_max) {
        *lo_out = len_pos + warm_bytes + 2;
        *hi_out = (size_t)-1 / 4;
        *delta_lo_out = 0;
        *delta_hi_out = 4;
        return 0;
    }
    bw.pos = len_pos + 5 + warm_bytes; /* macro dummy */
    adapt_init(&st, ctx_mode);
    ae.low = 0;
    ae.high = 0xffffffffu;
    ae.pending = 0; /* coded-bit count while costing */
    ae.out = NULL;
    ae.cap = 0;
    ae.pos = bw.pos;
    ae.acc = 0; /* fixed-point ideal length */
    ae.nbits = 0;
    ae.err = 0;
    if (ctx_mode == 5)
        SEG_ADAPT_LOOP(5, cost_bit5, 1);
    else if (ctx_mode == 6)
        SEG_ADAPT_LOOP(6, cost_bit6, 1);
    else if (ctx_mode == 7)
        SEG_ADAPT_LOOP(7, cost_bit7, 1);
    else
        SEG_ADAPT_LOOP(4, cost_bit4, 1);
    if (!v098) {
        cost_acc = ae.acc;
        cost_pend = ae.pending;
    }
    acc_lo = cost_acc > cost_pend ? cost_acc - cost_pend : 0;
    acc_lo = acc_lo > (4ull << 20) ? acc_lo - (4ull << 20) : 0;
    acc_hi = cost_acc + cost_pend + (4ull << 20);
    alen_lo = (size_t)((acc_lo + (8ull << 20) - 1) / (8ull << 20));
    if (alen_lo < 1)
        alen_lo = 1;
    alen_hi = (size_t)((acc_hi + (8ull << 20) - 1) / (8ull << 20));
    if (alen_hi < 1)
        alen_hi = 1;
    *lo_out = len_pos + uvarint_len((uint32_t)alen_lo) +
              warm_bytes + alen_lo;
    *hi_out = len_pos + uvarint_len((uint32_t)alen_hi) +
              warm_bytes + alen_hi;
    *delta_lo_out = 5 - (int)uvarint_len((uint32_t)alen_hi);
    *delta_hi_out = 5 - (int)uvarint_len((uint32_t)alen_lo);
    if (*lo_out > w_max)
        return 0;
    return 1;
}

/* Fused segmented-adaptive pair costing (v0.89, encode
 * speed only): one residual walk computing the proven
 * intervals of the ctx-mode 4 and ctx-mode 7 segmented
 * substreams, exactly as two cost_channel_seg_adaptive
 * calls with their own w_max limits would (the mode 11
 * pass-0 / pass-20 pair at level 18). Residuals and
 * context features are shared; pc/pc2 are tracked per
 * mode (caps 7 and 11). Returns the ctx-4 result; the
 * ctx-7 result is in *rcb_out. */
#define COST_SEG_PAIR_FN(NAME, V098, SHAREMODE) \
static int NAME(const int32_t *x, size_t n, \
                           int depth, const seg_cands *seg, \
                           int waste, size_t w_max_a, \
                           size_t w_max_b, size_t *loa, \
                           size_t *hia, int *dloa, int *dhia, \
                           size_t *lob, size_t *hib, \
                           int *dlob, int *dhib, int *rcb_out) \
{ \
    size_t si2, len_pos, warm_bytes, si3, bs, idx; \
    size_t seg_len = seg->seg_len; \
    size_t nseg = (n + seg_len - 1) / seg_len; \
    adapt_state sta, stb; \
    arith_enc aea, aeb; \
    int livea = 1, liveb = 1, rca = 1, rcb = 1; \
    int pca = 0, pcb = 0; \
    int zpat = 15, s1 = 1, s2 = 1, s3 = 1; \
    int64_t rbuf[256]; \
    int share = SHAREMODE ? 1 : v096_parshare(); \
    int share7 = SHAREMODE ? 1 : share && v099_parshare7(); \
    int share7ctx = SHAREMODE ? 1 \
                    : share7 && V098 && v101_ctxshare(); \
    int v098 = V098; \
    uint64_t acca = 0, accb = 0, pend = 0; \
    int64_t accdiff_v = 0; \
    int accdiff = SHAREMODE == 1 && v105_accdiff(); \
    uint32_t par_cl[82], par_fs[64]; \
    if ((size_t)seg->cand[0].order > n) { \
        *rcb_out = -1; \
        return -1; \
    } \
    len_pos = 1 + (waste > 0 ? 1 : 0); \
    for (si2 = 0; si2 < nseg; si2++) { \
        const adapt_cand *sc = &seg->cand[si2]; \
        len_pos += 1 + (sc->type == 4 \
                            ? 1 + 2 * (size_t)sc->order \
                            : sc->type == 6 \
                                  ? 2 + 2 * (size_t)sc->order \
                                  : 0); \
    } \
    warm_bytes = ((size_t)seg->cand[0].order * \
                      (size_t)depth + \
                  7) / \
                 8; \
    if (len_pos + 1 + warm_bytes + 1 > w_max_a) { \
        *loa = len_pos + warm_bytes + 2; \
        *hia = (size_t)-1 / 4; \
        *dloa = 0; \
        *dhia = 4; \
        livea = 0; \
        rca = 0; \
    } \
    if (len_pos + 1 + warm_bytes + 1 > w_max_b) { \
        *lob = len_pos + warm_bytes + 2; \
        *hib = (size_t)-1 / 4; \
        *dlob = 0; \
        *dhib = 4; \
        liveb = 0; \
        rcb = 0; \
    } \
    adapt_init(&sta, 4); \
    adapt_init(&stb, 7); \
    if (share) { \
        cost_par_init_cl(par_cl); \
        if (share7) \
            cost_par_init_fs(par_fs, 64); \
    } \
    aea.acc = aeb.acc = 0; \
    aea.pending = aeb.pending = 0; \
    for (si3 = 0; si3 < nseg && (livea || liveb); si3++) { \
        const adapt_cand *sc = &seg->cand[si3]; \
        size_t seg_start = si3 * seg_len; \
        size_t seg_end = seg_start + seg_len < n \
                             ? seg_start + seg_len \
                             : n; \
        int use_avx = adapt_resid_avx_ok(sc->type, sc->order); \
        if (seg_start < (size_t)seg->cand[0].order) \
            seg_start = (size_t)seg->cand[0].order; \
        for (bs = seg_start; bs < seg_end && (livea || liveb); \
             bs += 256) { \
            size_t be = bs + 256 < seg_end ? bs + 256 : seg_end; \
            if (use_avx) \
                adapt_resid_block_avx2(x, bs, be - bs, \
                                       sc->coef, sc->order, \
                                       sc->shift, 1, rbuf, \
                                       NULL); \
            for (idx = bs; idx < be; idx++) { \
                int64_t r = use_avx \
                                ? rbuf[idx - bs] \
                                : (int64_t)x[idx] - \
                                      predict_r(x, idx, \
                                                sc->type, \
                                                sc->coef, \
                                                sc->order, \
                                                sc->shift, 1); \
                int pcnexta = 0, pcnextb = 0; \
                int ctxsh = share7ctx && pca < 7; \
                if (r == 0) { \
                    if (v098) \
                        pend++; \
                    if (share7) { \
                        int ppa, ppb; \
                        if (pca < 7) \
                            ppa = ppb = cost_par_step( \
                                &par_fs[pca], 1); \
                        else { \
                            ppa = livea ? cost_par_step( \
                                              &par_fs[7], 1) \
                                        : 0; \
                            ppb = liveb ? cost_par_step( \
                                              &par_fs[1 + pcb], \
                                              1) \
                                        : 0; \
                        } \
                        SEG_COST2(pca * 16 + zpat, pcb * 16 + zpat, ppa, ppb, 0, 1); \
                    } else { \
                        if (livea) \
                            acca += cost_bit4(&aea, &sta, pca * 16 + zpat, \
                                      1008 + pca, 0, 1, v098); \
                        if (liveb) \
                            accb += cost_bit7(&aeb, &stb, pcb * 16 + zpat, \
                                      1500 + pcb, 0, 1, v098); \
                    } \
                } else { \
                    uint64_t m = r > 0 ? (uint64_t)r \
                                       : (uint64_t)(-r); \
                    int bl = bitlen64(m), j; \
                    int cctxa = 352 + pca * 12; \
                    int cctxb = 516 + pcb * 12; \
                    int lbasea = 448 + pca * 70; \
                    int lbaseb = 660 + pcb * 70; \
                    int dist = 0, cpos = 0; \
                    if (v098) \
                        pend += 2 * bl + 1; \
                    pcnexta = bl > 7 ? 7 : bl; \
                    pcnextb = bl > 11 ? 11 : bl; \
                    if (share7) { \
                        int ppa, ppb; \
                        if (pca < 7) \
                            ppa = ppb = cost_par_step( \
                                &par_fs[pca], 0); \
                        else { \
                            ppa = livea ? cost_par_step( \
                                              &par_fs[7], 0) \
                                        : 0; \
                            ppb = liveb ? cost_par_step( \
                                              &par_fs[1 + pcb], \
                                              0) \
                                        : 0; \
                        } \
                        SEG_COST2(pca * 16 + zpat, pcb * 16 + zpat, ppa, ppb, 0, 0); \
                        if (pca < 7) \
                            ppa = ppb = cost_par_step( \
                                &par_fs[16 + pca * 3 + s1], \
                                r > 0); \
                        else { \
                            ppa = livea ? cost_par_step( \
                                              &par_fs[37 + s1], \
                                              r > 0) \
                                        : 0; \
                            ppb = liveb ? cost_par_step( \
                                              &par_fs[40 + \
                                                      (pcb - 7) * \
                                                          3 + \
                                                      s1], \
                                              r > 0) \
                                        : 0; \
                        } \
                        SEG_COST2(128 + ((pca * 3 + s1) * 3 + s2) * 3 + s3, 192 + ((pcb * 3 + s1) * 3 + s2) * 3 + s3, ppa, ppb, 0, r > 0); \
                    } else { \
                        if (livea) { \
                            acca += cost_bit4(&aea, &sta, pca * 16 + zpat, \
                                      1008 + pca, 0, 0, v098); \
                            acca += cost_bit4(&aea, &sta, \
                                      128 + ((pca * 3 + s1) * 3 + \
                                             s2) * 3 + s3, \
                                      1016 + pca * 3 + s1, 0, \
                                      r > 0, v098); \
                        } \
                        if (liveb) { \
                            accb += cost_bit7(&aeb, &stb, pcb * 16 + zpat, \
                                      1500 + pcb, 0, 0, v098); \
                            accb += cost_bit7(&aeb, &stb, \
                                      192 + ((pcb * 3 + s1) * 3 + \
                                             s2) * 3 + s3, \
                                      1512 + pcb * 3 + s1, 0, \
                                      r > 0, v098); \
                        } \
                    } \
                    for (j = 0; j < bl - 1; j++) { \
                        if (share) { \
                            int pp = cost_par_step( \
                                &par_cl[cpos], 1); \
                            SEG_COST2(cctxa, cctxb, pp, pp, 0, 1); \
                        } else { \
                            if (livea) \
                                acca += cost_bit4(&aea, &sta, cctxa, \
                                          1040 + cpos, 0, 1, v098); \
                            if (liveb) \
                                accb += cost_bit7(&aeb, &stb, cctxb, \
                                          1548 + cpos, 0, 1, v098); \
                        } \
                        if (j < 11) { \
                            cctxa++; \
                            cctxb++; \
                            cpos++; \
                        } \
                    } \
                    if (share) { \
                        int pp = cost_par_step(&par_cl[cpos], 0); \
                        SEG_COST2(cctxa, cctxb, pp, pp, 0, 0); \
                    } else { \
                        if (livea) \
                            acca += cost_bit4(&aea, &sta, cctxa, \
                                      1040 + cpos, 0, 0, v098); \
                        if (liveb) \
                            accb += cost_bit7(&aeb, &stb, cctxb, \
                                      1548 + cpos, 0, 0, v098); \
                    } \
                    for (j = bl - 2; j >= 0; j--) { \
                        int hi = (int)((m >> (j + 1)) & 1u); \
                        int lctx = ((dist * 2 + hi) * 5 + \
                                    (j > 4 ? 4 : j)); \
                        if (share) { \
                            int bit = (int)((m >> j) & 1u); \
                            int pp = cost_par_step( \
                                &par_cl[12 + lctx], bit); \
                            SEG_COST2(lbasea + lctx, lbaseb + lctx, pp, pp, 1, bit); \
                        } else { \
                            if (livea) \
                                acca += cost_bit4(&aea, &sta, \
                                          lbasea + lctx, \
                                          1052 + lctx, 1, \
                                          (int)((m >> j) & 1u), v098); \
                            if (liveb) \
                                accb += cost_bit7(&aeb, &stb, \
                                          lbaseb + lctx, \
                                          1560 + lctx, 1, \
                                          (int)((m >> j) & 1u), v098); \
                        } \
                        if (dist < 6) \
                            dist++; \
                    } \
                } \
                if ((idx & 31) == 31) { \
                    if (!v098) { \
                        acca = aea.acc; \
                        accb = aeb.acc; \
                        pend = aea.pending > aeb.pending \
                                   ? aea.pending : aeb.pending; \
                    } else if (accdiff) \
                        accb = acca + (uint64_t)accdiff_v; \
                    if (livea) { \
                        uint64_t acc_lo = \
                            acca > pend \
                                ? acca - pend : 0; \
                        size_t alen_lb; \
                        acc_lo = acc_lo > (4ull << 20) \
                                     ? acc_lo - (4ull << 20) \
                                     : 0; \
                        alen_lb = (size_t)((acc_lo + \
                                            (8ull << 20) - 1) / \
                                           (8ull << 20)); \
                        if (len_pos + 1 + warm_bytes + \
                                alen_lb > \
                            w_max_a) { \
                            *loa = len_pos + 1 + warm_bytes + \
                                   alen_lb; \
                            *hia = (size_t)-1 / 4; \
                            *dloa = 0; \
                            *dhia = 4; \
                            livea = 0; \
                            rca = 0; \
                        } \
                    } \
                    if (liveb) { \
                        uint64_t acc_lo = \
                            accb > pend \
                                ? accb - pend : 0; \
                        size_t alen_lb; \
                        acc_lo = acc_lo > (4ull << 20) \
                                     ? acc_lo - (4ull << 20) \
                                     : 0; \
                        alen_lb = (size_t)((acc_lo + \
                                            (8ull << 20) - 1) / \
                                           (8ull << 20)); \
                        if (len_pos + 1 + warm_bytes + \
                                alen_lb > \
                            w_max_b) { \
                            *lob = len_pos + 1 + warm_bytes + \
                                   alen_lb; \
                            *hib = (size_t)-1 / 4; \
                            *dlob = 0; \
                            *dhib = 4; \
                            liveb = 0; \
                            rcb = 0; \
                        } \
                    } \
                    if (!livea && !liveb) \
                        break; \
                } \
                pca = pcnexta; \
                pcb = pcnextb; \
                zpat = (r == 0 ? 8 : 0) | (zpat >> 1); \
                s3 = s2; \
                s2 = s1; \
                s1 = r < 0 ? 0 : r == 0 ? 1 : 2; \
            } \
        } \
    } \
    if (!v098) { \
        acca = aea.acc; \
        accb = aeb.acc; \
        pend = aea.pending > aeb.pending ? aea.pending \
                                          : aeb.pending; \
    } else if (accdiff) \
        accb = acca + (uint64_t)accdiff_v; \
    if (livea) { \
        uint64_t acc_lo = acca > pend \
                              ? acca - pend : 0; \
        uint64_t acc_hi = acca + pend + \
                          (4ull << 20); \
        size_t alen_lo, alen_hi; \
        acc_lo = acc_lo > (4ull << 20) \
                     ? acc_lo - (4ull << 20) : 0; \
        alen_lo = (size_t)((acc_lo + (8ull << 20) - 1) / \
                           (8ull << 20)); \
        if (alen_lo < 1) \
            alen_lo = 1; \
        alen_hi = (size_t)((acc_hi + (8ull << 20) - 1) / \
                           (8ull << 20)); \
        if (alen_hi < 1) \
            alen_hi = 1; \
        *loa = len_pos + uvarint_len((uint32_t)alen_lo) + \
               warm_bytes + alen_lo; \
        *hia = len_pos + uvarint_len((uint32_t)alen_hi) + \
               warm_bytes + alen_hi; \
        *dloa = 5 - (int)uvarint_len((uint32_t)alen_hi); \
        *dhia = 5 - (int)uvarint_len((uint32_t)alen_lo); \
        if (*loa > w_max_a) \
            rca = 0; \
    } \
    if (liveb) { \
        uint64_t acc_lo = accb > pend \
                              ? accb - pend : 0; \
        uint64_t acc_hi = accb + pend + \
                          (4ull << 20); \
        size_t alen_lo, alen_hi; \
        acc_lo = acc_lo > (4ull << 20) \
                     ? acc_lo - (4ull << 20) : 0; \
        alen_lo = (size_t)((acc_lo + (8ull << 20) - 1) / \
                           (8ull << 20)); \
        if (alen_lo < 1) \
            alen_lo = 1; \
        alen_hi = (size_t)((acc_hi + (8ull << 20) - 1) / \
                           (8ull << 20)); \
        if (alen_hi < 1) \
            alen_hi = 1; \
        *lob = len_pos + uvarint_len((uint32_t)alen_lo) + \
               warm_bytes + alen_lo; \
        *hib = len_pos + uvarint_len((uint32_t)alen_hi) + \
               warm_bytes + alen_hi; \
        *dlob = 5 - (int)uvarint_len((uint32_t)alen_hi); \
        *dhib = 5 - (int)uvarint_len((uint32_t)alen_lo); \
        if (*lob > w_max_b) \
            rcb = 0; \
    } \
    *rcb_out = rcb; \
    return rca; \
}
COST_SEG_PAIR_FN(cost_seg_pair47_old, 0, 0)
COST_SEG_PAIR_FN(cost_seg_pair47_new, 1, 0)
COST_SEG_PAIR_FN(cost_seg_pair47_fast, 1, 1)
static int cost_seg_pair47(const int32_t *x, size_t n,
                           int depth, const seg_cands *seg,
                           int waste, size_t w_max_a,
                           size_t w_max_b, size_t *loa,
                           size_t *hia, int *dloa, int *dhia,
                           size_t *lob, size_t *hib,
                           int *dlob, int *dhib, int *rcb_out)
{
    if (v103_share_fast())
        return cost_seg_pair47_fast(x, n, depth, seg, waste, w_max_a, w_max_b, loa,
                hia, dloa, dhia, lob, hib, dlob, dhib,
                rcb_out);
    return v098_costacc()
               ? cost_seg_pair47_new(x, n, depth, seg, waste, w_max_a, w_max_b, loa,
                hia, dloa, dhia, lob, hib, dlob, dhib,
                rcb_out)
               : cost_seg_pair47_old(x, n, depth, seg, waste, w_max_a, w_max_b, loa,
                hia, dloa, dhia, lob, hib, dlob, dhib,
                rcb_out);
}
#undef SEG_ADAPT_LOOP

/* Coupling modes (2 channels): 0 = independent, 1 = mid/side
 * (mid = floor((L+R)/2), side = L-R), 2 = left/side
 * (L, R-L), 3 = right/side (R, L-R). The side channel uses
 * depth+1 bits. Modes 2/3 are payload v2; scouted v0.49 they
 * win big on correlated stereo (left/side -13% on the corr
 * probe) where mid's parity noise hurts, and exact costing
 * keeps them from ever regressing a frame. */
static void apply_coupling(const int32_t *chan, int32_t *work,
                           size_t n, int coupling, int wa,
                           int wb, int wc,
                           const int *seg_taps)
{
    size_t i;
    if (coupling == 0) {
        memcpy(work, chan, 2 * n * sizeof(int32_t));
        return;
    }
    /* Couplings 1..3 overwrite both channels below. */
    for (i = 0; i < n; i++) {
        int32_t l = chan[i], r = chan[n + i];
        if (coupling == 1) {
            int32_t sum = l + r;
            work[i] = sum >= 0 ? sum / 2 : -((-sum + 1) / 2);
            work[n + i] = l - r;
        } else if (coupling == 2) {
            work[i] = l;
            work[n + i] = r - l;
        } else if (coupling == 4 || coupling == 6) {
            /* Weighted: (R, L - floor(a*R/32)) mode 15,
             * (R, L - floor(a*R/128)) mode 17. */
            work[i] = r;
            work[n + i] = (int32_t)((int64_t)l -
                                    floor_shift((int64_t)wa * r,
                                                coupling == 6
                                                    ? 7 : 5));
        } else if (coupling == 5 || coupling == 7) {
            /* Weighted: (L, R - floor(a*L/32)) mode 15,
             * (L, R - floor(a*L/128)) mode 17. */
            work[i] = l;
            work[n + i] = (int32_t)((int64_t)r -
                                    floor_shift((int64_t)wa * l,
                                                coupling == 7
                                                    ? 7 : 5));
        } else if (coupling >= 12) {
            /* Segmented FIR weighted (mode 19): as mode
             * 18, but the (a, b, c) taps change every
             * 4096 samples (seg_taps[3 * (i / 4096)]),
             * tracking the interchannel phase/gain drift
             * a single tap set cannot. Form 0 (coupling
             * 12) is base R, form 1 (13) base L;
             * base[-1] = base[n] = 0, segment-boundary
             * taps read the true neighbours. */
            int32_t base = (coupling & 1) == 0 ? r : l;
            int32_t oth = (coupling & 1) == 0 ? l : r;
            int32_t base_prev = i == 0 ? 0
                                : (coupling & 1) == 0
                                      ? chan[n + i - 1]
                                      : chan[i - 1];
            int32_t base_next = i + 1 == n ? 0
                                : (coupling & 1) == 0
                                      ? chan[n + i + 1]
                                      : chan[i + 1];
            const int *tp = seg_taps + 3 * (i >> 12);
            work[i] = base;
            work[n + i] = (int32_t)((int64_t)oth -
                                    floor_shift((int64_t)tp[0] *
                                                        base +
                                                    (int64_t)tp[1] *
                                                        base_prev +
                                                    (int64_t)tp[2] *
                                                        base_next,
                                                7));
        } else if (coupling >= 8) {
            /* FIR weighted (mode 18): (R, L - floor((c*R[i+1]
             * + a*R[i] + b*R[i-1]) / 128)) form 0, (L, R -
             * floor((c*L[i+1] + a*L[i] + b*L[i-1]) / 128))
             * form 1, base[-1] = base[n] = 0 (the decoder
             * has the whole base channel, so the c tap is
             * noncausal). The b/c taps absorb the
             * interchannel phase / delay a single gain
             * cannot (scouted v0.84: first-difference side
             * proxy -0.05..-0.15% on every suite signal,
             * vs -0.005% for a /256 gain grid and
             * -0.04..-0.12% for the b tap alone). */
            int32_t base = (coupling & 1) == 0 ? r : l;
            int32_t oth = (coupling & 1) == 0 ? l : r;
            int32_t base_prev = i == 0 ? 0
                                : (coupling & 1) == 0
                                      ? chan[n + i - 1]
                                      : chan[i - 1];
            int32_t base_next = i + 1 == n ? 0
                                : (coupling & 1) == 0
                                      ? chan[n + i + 1]
                                      : chan[i + 1];
            work[i] = base;
            work[n + i] = (int32_t)((int64_t)oth -
                                    floor_shift((int64_t)wa * base +
                                                    (int64_t)wb *
                                                        base_prev +
                                                    (int64_t)wc *
                                                        base_next,
                                                7));
        } else {
            work[i] = r;
            work[n + i] = l - r;
        }
    }
}

/* Stereo channel-data identities across couplings: the
 * four couplings' eight channel slots hold only five
 * distinct data streams at consistent depths --
 * coupling 0: (L, R), 1: (mid, L-R), 2: (L, R-L),
 * 3: (R, L-R) -- so per-channel costing and finished
 * adaptive substreams for a repeated stream are exact
 * duplicates and are cached instead of recomputed
 * (encode speed only; every cached value is the value
 * the uncached path would produce). The weighted
 * couplings 4/5 (mode 15) are (R, side) and (L, side):
 * their base channel is exactly the R/L stream at the
 * same depth already costed and trialled under
 * couplings 0-3, so it reuses ids 1/0 and every cache
 * keyed by data_id (costing, Hann autocorrelation,
 * extra candidates, segment candidates, waste/shift
 * costing, finished adaptive substreams and proven
 * lower bounds) hits instead of
 * regenerating the same candidates and re-encoding the
 * same substreams for the inner modes 4/11 (the mode
 * 13 pitch trial keeps ids 5/7 for its caches; see
 * the trial loop). Only the side channels are new
 * streams (ids 6 and 8). A cache hit is exact for the
 * same reason as couplings 0-3: candidate pools are
 * functions of the stream, its depth and the cached
 * costing, and every cached substream/lower bound is
 * checked against the current trial bound before use,
 * so the emitted payload is byte-identical. */
static int stereo_data_id(int coupling, int c)
{
    static const int ids[4][2] = { { 0, 1 }, { 2, 3 },
                                   { 0, 4 }, { 1, 3 } };
    if (coupling == 4)
        return c == 0 ? 1 : 6;
    if (coupling == 5)
        return c == 0 ? 0 : 8;
    /* Couplings 6/7 (mode 17, fine-gain weighted) share
     * the base ids the same way; their side streams are
     * new (ids 9 and 10). */
    if (coupling == 6)
        return c == 0 ? 1 : 9;
    if (coupling == 7)
        return c == 0 ? 0 : 10;
    /* Couplings 8/9 (mode 18, FIR weighted) likewise;
     * side ids 11/12. */
    if (coupling == 8)
        return c == 0 ? 1 : 11;
    if (coupling == 9)
        return c == 0 ? 0 : 12;
    if (coupling == 10)
        return c == 0 ? 1 : 13;
    if (coupling == 11)
        return c == 0 ? 0 : 14;
    /* Couplings 12/13 (mode 19, segmented FIR weighted)
     * likewise; side ids 15/16. */
    if (coupling == 12)
        return c == 0 ? 1 : 15;
    if (coupling == 13)
        return c == 0 ? 0 : 16;
    if (coupling == 14)
        return c == 0 ? 1 : 17;
    if (coupling == 15)
        return c == 0 ? 0 : 18;
    return ids[coupling][c];
}

/* Wasted low bits of a channel stream: the largest w such
 * that every sample is a multiple of 2^w, capped at
 * depth - 2 (the cap modes 6/7/8/9/10 signal). */
static int channel_waste(const int32_t *x, size_t n, int depth)
{
    int waste = depth - 2;
    size_t i;
    for (i = 0; i < n && waste > 0; i++) {
        uint32_t u = x[i] < 0 ? (uint32_t)-x[i]
                              : (uint32_t)x[i];
        int tz = u == 0 ? depth : ctz64(u);
        if (tz < waste)
            waste = tz;
    }
    return waste;
}

typedef struct {
    int data_id, mode, type, order, shift;
    int variant; /* mode 6 segment-size variant, else 0 */
    int16_t coef[AUDIO_MAX_ORDER4];
    size_t w;     /* exact substream length, 0 if unknown */
    int delta;    /* write-through excess when w is exact */
    size_t lb;    /* proven lower bound: true length > lb */
    size_t lb_alt; /* pitch extra candidate only: bound
                    * proven with lags searched on the
                    * extra candidate's own residuals,
                    * where lb is the bound with lags
                    * searched on candidate 0's residuals.
                    * The two lag sources can produce
                    * different substreams, so a bound
                    * from one must not skip a trial
                    * using the other. */
    size_t clo, chi; /* proven length interval, 0 if none */
    int cdelta_lo, cdelta_hi;
    uint8_t *bytes;
} adapt_cache_entry;

/* v0.91: the adaptive and pitch trial caches were
 * sized 64/256 entries when there were far fewer
 * couplings and trial modes; at levels 18-19 a stereo
 * frame creates several hundred distinct exact trial
 * results (16 couplings x up to 8 inner modes x
 * candidate pools, two passes), so the caches filled
 * during the plain couplings and every weighted
 * coupling re-costed and re-encoded substreams --
 * notably the shared base channel -- whose exact
 * length, proven interval or proven lower bound was
 * already known (ambient16 level 19: 782 adaptive-
 * cache-full and 30 pitch-cache-full rejections over
 * 3 frames). Entries are exact for their
 * (data_id, mode, candidate) key and selection is
 * interval-first exact whether a value is recomputed
 * or recalled, so retaining more of them only skips
 * redundant work: output is byte-identical at every
 * level. The caps scale down on huge frames to bound
 * retained substream bytes (at a given n <= 32768 the
 * worst case is up to 8x the old cap's; entries are
 * freed per frame, allocation failure degrades to
 * recomputation, and the n limits at the allocation
 * sites are unchanged).
 * ZVX_V091_BIGCACHE=0 restores the 64/256 caps
 * (same-binary A/B control).
 *
 * v0.92: level 20 trials a fourth extra candidate in
 * every coupling/mode, which creates still more
 * distinct trial results; at the 512/1024 caps the
 * caches filled before pass 20 and a level-19 winning
 * substream could be lost to a cache-full miss plus a
 * pitch lag-source lower-bound skip (music_mix16
 * frame 25 regressed by 1 byte at pool 4 with the old
 * caps). Level 20 therefore doubles the caps to
 * 1024/2048 (scaled down on huge frames as above);
 * levels 0-19 keep the v0.91 caps exactly, so their
 * output is byte-identical. The allocation sizes are
 * the level-20 caps; the cap functions gate by the
 * encode level recorded at encode start. */
#define ADAPT_CACHE_MAX 1024
static int v091_bigcache(void)
{
    static _Thread_local int cached = -1;
    if (cached < 0) {
        const char *e = getenv("ZVX_V091_BIGCACHE");
        cached = !(e != NULL && e[0] == '0');
    }
    return cached;
}
static _Thread_local size_t v091_frame_n;
static _Thread_local int v092_level;
static int adapt_cache_cap(void)
{
    if (!v091_bigcache())
        return 64;
    if (v092_level >= 20)
        return v091_frame_n <= 32768 ? ADAPT_CACHE_MAX
               : v091_frame_n <= 131072 ? 384
                                        : 128;
    return v091_frame_n <= 32768 ? 512
           : v091_frame_n <= 131072 ? 192
                                    : 64;
}

static void free_seg_caches(seg_cands *seg_cache[19][4])
{
    int i, j;
    for (i = 0; i < 19; i++)
        for (j = 0; j < 4; j++)
            free(seg_cache[i][j]);
}


/* Find or create the adaptive-cache entry for a trial,
 * or NULL when the cache is full. */
static adapt_cache_entry *adapt_cache_entry_for(
    adapt_cache_entry *acache, int *nacache, int data_id,
    int mode, const adapt_cand *cand)
{
    int ei;
    adapt_cache_entry *ce;
    for (ei = 0; ei < *nacache; ei++) {
        ce = &acache[ei];
        if (ce->data_id == data_id && ce->mode == mode &&
            ce->variant == 0 && ce->type == cand->type &&
            ce->order == cand->order &&
            ce->shift == cand->shift &&
            memcmp(ce->coef, cand->coef, sizeof(ce->coef)) == 0)
            return ce;
    }
    if (*nacache >= adapt_cache_cap())
        return NULL;
    ce = &acache[(*nacache)++];
    ce->data_id = data_id;
    ce->mode = mode;
    ce->variant = 0;
    ce->type = cand->type;
    ce->order = cand->order;
    ce->shift = cand->shift;
    memcpy(ce->coef, cand->coef, sizeof(ce->coef));
    ce->w = 0;
    ce->delta = 0;
    ce->lb = 0;
    ce->lb_alt = 0;
    ce->clo = ce->chi = 0;
    ce->cdelta_lo = ce->cdelta_hi = 0;
    ce->bytes = NULL;
    return ce;
}

/* Record a proven lower bound (true length > lb). */
static void adapt_cache_store_lb(adapt_cache_entry *acache,
                                 int *nacache, int data_id,
                                 int mode,
                                 const adapt_cand *cand,
                                 size_t lb)
{
    adapt_cache_entry *ce = adapt_cache_entry_for(
        acache, nacache, data_id, mode, cand);
    if (ce != NULL && ce->w == 0 && lb > ce->lb)
        ce->lb = lb;
}

/* Record a finished substream. */
static void adapt_cache_store_exact(adapt_cache_entry *acache,
                                    int *nacache, int data_id,
                                    int mode,
                                    const adapt_cand *cand,
                                    const uint8_t *bytes,
                                    size_t w, int delta)
{
    adapt_cache_entry *ce = adapt_cache_entry_for(
        acache, nacache, data_id, mode, cand);
    if (ce == NULL || ce->w != 0)
        return;
    ce->bytes = (uint8_t *)malloc(w);
    if (ce->bytes != NULL) {
        memcpy(ce->bytes, bytes, w);
        ce->w = w;
        ce->delta = delta;
    } else if (w > 0 && w - 1 > ce->lb) {
        ce->lb = w - 1;
    }
}

/* Variant-keyed adaptive-cache entry (mode 6/11 segment
 * variants): find, or create when create is set. */
static adapt_cache_entry *adapt_cache_entry_variant(
    adapt_cache_entry *acache, int *nacache, int data_id,
    int mode, int variant, const adapt_cand *cand, int create)
{
    int ei;
    adapt_cache_entry *ce;
    for (ei = 0; ei < *nacache; ei++) {
        ce = &acache[ei];
        if (ce->data_id == data_id && ce->mode == mode &&
            ce->variant == variant && ce->type == cand->type &&
            ce->order == cand->order &&
            ce->shift == cand->shift &&
            memcmp(ce->coef, cand->coef, sizeof(ce->coef)) == 0)
            return ce;
    }
    if (!create || *nacache >= adapt_cache_cap())
        return NULL;
    ce = &acache[(*nacache)++];
    ce->data_id = data_id;
    ce->mode = mode;
    ce->variant = variant;
    ce->type = cand->type;
    ce->order = cand->order;
    ce->shift = cand->shift;
    memcpy(ce->coef, cand->coef, sizeof(ce->coef));
    ce->w = 0;
    ce->delta = 0;
    ce->lb = 0;
    ce->lb_alt = 0;
    ce->clo = ce->chi = 0;
    ce->cdelta_lo = ce->cdelta_hi = 0;
    ce->bytes = NULL;
    return ce;
}

/* Pitch-trial result cache (v0.76, encode speed only).
 * A pitch substream (modes 12/13/16) is a deterministic
 * function of the channel stream, its depth/waste, the
 * predictor candidate, the mode/variant, and the lags --
 * and the lags are a function of the candidate whose
 * residuals they were searched on (the first candidate
 * trialled for that channel/mode/variant, reused for the
 * rest). Keying entries by that lag-source candidate as
 * well as the trialled candidate makes a cached exact
 * substream or proven lower bound exact for any later
 * trial that establishes the same lags, whatever coupling
 * it appears in: plain couplings repeat three of their
 * eight channel streams, and the weighted couplings'
 * base channel is the plain L/R stream. Mode 16 was
 * previously excluded from the adaptive cache entirely
 * (its lag provenance did not fit the lb/lb_alt scheme),
 * so every repeated stream re-ran the full candidate x
 * variant trial family; modes 12/13 under the weighted
 * couplings likewise re-ran under separate ids 5/7.
 * Lookups happen for mode 16 everywhere, for modes
 * 12/13 under the weighted couplings (v0.76), and in
 * the interval-first path for plain couplings too
 * (v0.83): in a repeated plain coupling candidate 0
 * may be skipped by the adaptive cache, making the
 * extra candidate the lag source there; that trial
 * still runs exactly as before unless the lag cache
 * holds the extra candidate's own lags, in which case
 * establishing them from the cache is what the
 * uncached trial does before costing, and the
 * lag-source key matches the entry it would hit.
 * A lookup hit on the
 * first candidate of a channel trial still establishes
 * the lags from the lag cache before skipping, so later
 * candidates see the same lags the uncached trial would
 * have searched; if the lag cache does not hold them
 * under that candidate, the trial runs normally. */
typedef struct {
    int data_id; /* plain stream id, 9 for mono */
    int mode;    /* 12, 13 or 16 */
    int variant; /* mode 16 variant 0/1, else -1 */
    adapt_cand cand;
    adapt_cand lag_src;
    size_t w;    /* exact substream length, 0 if unknown */
    int delta;
    size_t lb;   /* proven lower bound: true length > lb */
    size_t clo, chi; /* proven length interval, 0 if none */
    int cdlo, cdhi;  /* write-through delta range */
    uint8_t *bytes;
} pitch_cache_entry;

#define PITCH_CACHE_MAX 2048
static int pitch_cache_cap(void)
{
    if (!v091_bigcache())
        return 256;
    if (v092_level >= 20)
        return v091_frame_n <= 32768 ? PITCH_CACHE_MAX
               : v091_frame_n <= 131072 ? 768
                                        : 512;
    return v091_frame_n <= 32768 ? 1024
           : v091_frame_n <= 131072 ? 384
                                    : 256;
}

static int adapt_cand_eq(const adapt_cand *a,
                         const adapt_cand *b)
{
    return a->type == b->type && a->order == b->order &&
           a->shift == b->shift &&
           memcmp(a->coef, b->coef, sizeof(a->coef)) == 0;
}

static pitch_cache_entry *pitch_cache_find(
    pitch_cache_entry *pcache, int *npcache, int data_id,
    int mode, int variant, const adapt_cand *cand,
    const adapt_cand *lag_src, int create)
{
    int ei;
    pitch_cache_entry *ce;
    for (ei = 0; ei < *npcache; ei++) {
        ce = &pcache[ei];
        if (ce->data_id == data_id && ce->mode == mode &&
            ce->variant == variant &&
            adapt_cand_eq(&ce->cand, cand) &&
            adapt_cand_eq(&ce->lag_src, lag_src))
            return ce;
    }
    if (!create || *npcache >= pitch_cache_cap())
        return NULL;
    ce = &pcache[(*npcache)++];
    memset(ce, 0, sizeof(*ce));
    ce->data_id = data_id;
    ce->mode = mode;
    ce->variant = variant;
    ce->cand = *cand;
    ce->lag_src = *lag_src;
    return ce;
}

static void free_pitch_cache(pitch_cache_entry *pcache,
                             int npcache)
{
    int i;
    if (pcache != NULL) {
        for (i = 0; i < npcache; i++)
            free(pcache[i].bytes);
        free(pcache);
    }
}

static void free_encode_caches(adapt_cache_entry *acache,
                               int nacache,
                               int64_t **resid_cache, int nslots,
                               int64_t **resid4_cache)
{
    int i;
    if (acache != NULL) {
        for (i = 0; i < nacache; i++)
            free(acache[i].bytes);
        free(acache);
    }
    if (resid_cache != NULL) {
        for (i = 0; i < nslots; i++)
            free(resid_cache[i]);
        free(resid_cache);
    }
    if (resid4_cache != NULL) {
        for (i = 0; i < nslots; i++)
            free(resid4_cache[i]);
        free(resid4_cache);
    }
}


/* ---- Mode 4 extra predictor candidates (scouted v0.53) ----
 * The Rice-costed candidate pool only ever sees Hann-window
 * LPC at orders 4/8/12/16/24/32 and shifts 11/13/15. On the
 * realistic generated suite, extra analyses (rectangular /
 * Welch windows, orders up to 64, shifts 12/14) exact-chosen
 * in the adaptive trial were worth up to -8% on piano-like
 * material and -0.6..-1.3% aggregate at 4096-sample frames
 * (less at 44100, where the standard pool is already good).
 * Candidates are generated per distinct channel stream,
 * ranked by a subsampled residual-size proxy, and at most
 * three are trialled (four at encode level 20, see
 * gen_extra_candidates), only when their proxy beats the best
 * standard candidate's proxy by any margin (x1.01 slack for
 * context effects the proxy cannot see). Order > 32 uses
 * substream type 6; the rest are ordinary type 4. This is
 * encoder-side only except for type 6 signalling. */
#define ADAPT_EXTRA_MAX 4
typedef struct {
    adapt_cand cand[ADAPT_EXTRA_MAX];
    int n;
    int done;
} extra_cands;

/* Subsampled residual-size proxy. With a finite limit the
 * scan may stop early and return a value above the limit:
 * every remaining term is non-negative and floating-point
 * addition of non-negative terms is monotone, so once the
 * partial sum plus the (exact) overhead term exceeds the
 * limit the finished score would too. Callers only use
 * such a result to prove the candidate cannot be selected,
 * so the selection is unchanged. */

/* Entropy mode 12 (payload v12, encode level 11):
 * pitch-adaptive. The mode 4 candidate pool (standard +
 * extras, shifted pool at shifted depth <= 8 as in mode
 * 10) with a long-term pitch predictor on the residuals:
 * per 4096-sample segment a lag (20..1024) and gain
 * q/32 (|q| <= 31) filter the coded residual f[i] =
 * e[i] - floor(q * f[i-lag] / 32), where e is the base
 * predictor residual and f history runs across segments
 * (f[<0] = 0, so the first lag residuals are unfiltered).
 * Substream: u8 waste, per segment a uvarint lag (0 = no
 * pitch in this segment) plus an i8 gain when lag > 0,
 * then a mode 4 adaptive substream coding f (on
 * x >> waste at depth - waste when waste > 0). Lags are
 * searched once per channel stream on the first
 * candidate's residuals (normalised autocorrelation of
 * the clipped residual, coarse step 2 + refinement) and
 * shared across candidates; the gain is refit per
 * candidate and segment and kept only when a residual
 * proxy beats the unfiltered segment by a margin.
 * Exact-chosen per frame against the level 10 result, so
 * a level-11 frame never regresses. Trialled only for
 * 2048 <= n <= 262144 (segment count <= 128).
 *
 * Entropy mode 13 (payload v13, encode level 12) is the
 * 3-tap form: per segment the encoder may instead use
 * f[i] = e[i] - floor((q0*f[i-lag+1] + q1*f[i-lag] +
 * q2*f[i-lag-1]) / 32) for i > lag (f[i] = e[i] before),
 * |q0|+|q1|+|q2| <= 31, fitted per segment by least
 * squares on the unfiltered residuals and kept only when
 * its proxy beats both the unfiltered segment and the
 * best 1-tap segment by the extra header bytes. The
 * segment header is a uvarint v: 0 = no pitch, else
 * lag = v >> 1 (1..4096) and v & 1 selects the 3-tap
 * form (three i8 gains q0 q1 q2, lag >= 2) over the
 * 1-tap form (one i8 gain). Exact-chosen per frame
 * against the level 11 result, so a level-12 frame
 * never regresses. */
#define PITCH_SEG 4096
#define PITCH_LAG_MIN 20
#define PITCH_LAG_MAX 1024
static double pitch_proxy(int64_t r)
{
    uint64_t m = r > 0 ? (uint64_t)r : (uint64_t)(-r);
    int bl;
    if (m == 0)
        return 0.5;
    bl = bitlen64(m);
    return bl + (double)(m >> (bl > 3 ? bl - 3 : 0)) / 8.0;
}

/* Exact integer form of pitch_proxy (v0.87, encode
 * speed only): pitch_proxy(r) is a multiple of 1/8 and
 * 8 * pitch_proxy(r) is 4 for r == 0 and 8 * bitlen(|r|)
 * + (|r| >> max(bitlen - 3, 0)) otherwise, so sums and
 * comparisons of the integer form are exactly those of
 * the double form (segment sums stay far below 2^53/8,
 * so the double sums are exact too). The walks below
 * reproduce the gain-search / 3-tap proxy walks of
 * pitch_trial_cost and pitch_seg_trial_channel,
 * including the early break once the partial sum reaches
 * the incumbent (the partial value is then only used
 * for the >= comparison, as in the double walks; f past
 * the break point is stale in both forms and is always
 * overwritten before it is read, since the recurrence
 * reads f[i - lag] with lag >= 20 and the kept walk
 * rewrites the whole segment). */
static AUDIO_ALWAYS_INLINE uint64_t pitch_proxy8(int64_t r)
{
    uint64_t m = r > 0 ? (uint64_t)r : (uint64_t)(-r);
    int bl;
    if (m == 0)
        return 4;
    bl = bitlen64(m);
    return (uint64_t)(8 * bl) + (m >> (bl > 3 ? bl - 3 : 0));
}

/* AVX-512 pitch proxy walks (v0.100, encode speed only).
 * The three pitch walks below (base proxy, 1-tap gain
 * walk, 3-tap walk) are exact integer recurrences; with
 * lag >= 8 (gain) / lag >= 9 (3-tap) a block of 8
 * residuals reads only f entries before the block, so
 * the block vectorises lane-wise with identical f
 * values. floor_shift(v, 5) is exactly the arithmetic
 * v >> 5 (floor division by 32), which is vpsraq.
 * pitch_proxy8 vectorises as 8*bl + (m >> max(bl-3,0))
 * with bl = 64 - lzcnt(m), plus 4 where m == 0 (bl = 0
 * there, so the formula gives 0 + 4). The early break
 * is checked once per 16 residuals instead of per
 * residual (v0.99 checked per 4): proxy terms are
 * positive, so a block-end sum below the incumbent
 * means no scalar break would have fired inside the
 * block either, a completing walk returns the exact
 * sum, and a breaking walk returns a larger partial
 * sum that callers use only for the >= incumbent
 * comparison, with the extra f entries correct and
 * overwritten before they are read. Output is
 * byte-identical at every level.
 * ZVX_V100_PITCHVEC=0 restores the v0.99 walks (A/B
 * toggle; read once per thread). */
static int v100_pitchvec(void)
{
    static _Thread_local int tog = -1;
    if (tog < 0) {
        const char *e = getenv("ZVX_V100_PITCHVEC");
        tog = !(e != NULL && e[0] == '0');
#if AUDIO_HAVE_AVX2_RT
        if (tog)
            tog = __builtin_cpu_supports("avx512f") &&
                  __builtin_cpu_supports("avx512dq") &&
                  __builtin_cpu_supports("avx512cd");
#else
        tog = 0;
#endif
    }
    return tog;
}
#if AUDIO_HAVE_AVX2_RT
static AUDIO_ALWAYS_INLINE
    __attribute__((target("avx512f,avx512dq,avx512cd")))
    __m512i pitch_proxy8_vec(__m512i r)
{
    __m512i m = _mm512_abs_epi64(r);
    __m512i bl = _mm512_sub_epi64(_mm512_set1_epi64(64),
                                  _mm512_lzcnt_epi64(m));
    __m512i sh = _mm512_max_epi64(
        _mm512_sub_epi64(bl, _mm512_set1_epi64(3)),
        _mm512_setzero_si512());
    __m512i p = _mm512_add_epi64(
        _mm512_slli_epi64(bl, 3), _mm512_srlv_epi64(m, sh));
    return _mm512_mask_add_epi64(
        p, _mm512_cmpeq_epi64_mask(m, _mm512_setzero_si512()),
        p, _mm512_set1_epi64(4));
}
static __attribute__((target("avx512f,avx512dq,avx512cd")))
uint64_t pitch_base_proxy8_vec(const int64_t *e, size_t rs,
                               size_t re)
{
    __m512i acc = _mm512_setzero_si512();
    uint64_t sum;
    size_t i = rs;
    for (; i + 16 <= re; i += 16) {
        acc = _mm512_add_epi64(
            acc, pitch_proxy8_vec(_mm512_loadu_si512(e + i)));
        acc = _mm512_add_epi64(
            acc,
            pitch_proxy8_vec(_mm512_loadu_si512(e + i + 8)));
    }
    for (; i + 8 <= re; i += 8)
        acc = _mm512_add_epi64(
            acc, pitch_proxy8_vec(_mm512_loadu_si512(e + i)));
    sum = (uint64_t)_mm512_reduce_add_epi64(acc);
    for (; i < re; i++)
        sum += pitch_proxy8(e[i]);
    return sum;
}
static __attribute__((target("avx512f,avx512dq,avx512cd")))
uint64_t pitch_gain_walk8_vec(const int64_t *e, int64_t *f,
                              size_t rs, size_t re, int lag,
                              int q, uint64_t best8)
{
    uint64_t proxy = 0;
    size_t i;
    size_t head = re < (size_t)lag ? re : (size_t)lag;
    __m512i acc = _mm512_setzero_si512();
    __m512i qv = _mm512_set1_epi64(q);
    if (head < rs)
        head = rs;
    for (i = rs; i < head; i++) {
        f[i] = e[i];
        proxy += pitch_proxy8(e[i]);
        if (proxy >= best8)
            return proxy;
    }
    for (; i + 16 <= re; i += 16) {
        __m512i fv = _mm512_sub_epi64(
            _mm512_loadu_si512(e + i),
            _mm512_srai_epi64(
                _mm512_mullo_epi64(
                    qv, _mm512_loadu_si512(
                            f + i - (size_t)lag)),
                5));
        _mm512_storeu_si512(f + i, fv);
        acc = _mm512_add_epi64(acc, pitch_proxy8_vec(fv));
        fv = _mm512_sub_epi64(
            _mm512_loadu_si512(e + i + 8),
            _mm512_srai_epi64(
                _mm512_mullo_epi64(
                    qv, _mm512_loadu_si512(
                            f + i + 8 - (size_t)lag)),
                5));
        _mm512_storeu_si512(f + i + 8, fv);
        acc = _mm512_add_epi64(acc, pitch_proxy8_vec(fv));
        if (proxy + (uint64_t)_mm512_reduce_add_epi64(acc) >=
            best8)
            return proxy +
                   (uint64_t)_mm512_reduce_add_epi64(acc);
    }
    if (i + 8 <= re) {
        __m512i fv = _mm512_sub_epi64(
            _mm512_loadu_si512(e + i),
            _mm512_srai_epi64(
                _mm512_mullo_epi64(
                    qv, _mm512_loadu_si512(
                            f + i - (size_t)lag)),
                5));
        _mm512_storeu_si512(f + i, fv);
        acc = _mm512_add_epi64(acc, pitch_proxy8_vec(fv));
        i += 8;
        if (proxy + (uint64_t)_mm512_reduce_add_epi64(acc) >=
            best8)
            return proxy +
                   (uint64_t)_mm512_reduce_add_epi64(acc);
    }
    proxy += (uint64_t)_mm512_reduce_add_epi64(acc);
    for (; i < re; i++) {
        int64_t fv = e[i] - floor_shift(
            (int64_t)q * f[i - (size_t)lag], 5);
        f[i] = fv;
        proxy += pitch_proxy8(fv);
        if (proxy >= best8)
            break;
    }
    return proxy;
}
static __attribute__((target("avx512f,avx512dq,avx512cd")))
uint64_t pitch_proxy3_walk8_vec(const int64_t *e, int64_t *f,
                                size_t rs, size_t re, int lag,
                                const int q3[3], uint64_t base8)
{
    uint64_t proxy = 0;
    size_t i;
    size_t head = re < (size_t)lag + 1 ? re : (size_t)lag + 1;
    __m512i acc = _mm512_setzero_si512();
    __m512i q0 = _mm512_set1_epi64(q3[0]);
    __m512i q1 = _mm512_set1_epi64(q3[1]);
    __m512i q2 = _mm512_set1_epi64(q3[2]);
    if (head < rs)
        head = rs;
    for (i = rs; i < head; i++) {
        f[i] = e[i];
        proxy += pitch_proxy8(e[i]);
        if (proxy >= base8)
            return proxy;
    }
    for (; i + 8 <= re; i += 8) {
        __m512i s = _mm512_add_epi64(
            _mm512_add_epi64(
                _mm512_mullo_epi64(
                    q0, _mm512_loadu_si512(
                            f + i - (size_t)lag + 1)),
                _mm512_mullo_epi64(
                    q1, _mm512_loadu_si512(
                            f + i - (size_t)lag))),
            _mm512_mullo_epi64(
                q2, _mm512_loadu_si512(
                        f + i - (size_t)lag - 1)));
        __m512i fv = _mm512_sub_epi64(
            _mm512_loadu_si512(e + i),
            _mm512_srai_epi64(s, 5));
        _mm512_storeu_si512(f + i, fv);
        acc = _mm512_add_epi64(acc, pitch_proxy8_vec(fv));
        if (proxy + (uint64_t)_mm512_reduce_add_epi64(acc) >=
            base8)
            return proxy +
                   (uint64_t)_mm512_reduce_add_epi64(acc);
    }
    proxy += (uint64_t)_mm512_reduce_add_epi64(acc);
    for (; i < re; i++) {
        int64_t fv = e[i] - floor_shift(
            (int64_t)q3[0] * f[i - (size_t)lag + 1] +
                (int64_t)q3[1] * f[i - (size_t)lag] +
                (int64_t)q3[2] * f[i - (size_t)lag - 1],
            5);
        f[i] = fv;
        proxy += pitch_proxy8(fv);
        if (proxy >= base8)
            break;
    }
    return proxy;
}
#endif
static uint64_t pitch_base_proxy8(const int64_t *e, size_t rs,
                                  size_t re)
{
    uint64_t sum = 0;
    size_t i;
#if AUDIO_HAVE_AVX2_RT
    if (v100_pitchvec() && re - rs >= 8)
        return pitch_base_proxy8_vec(e, rs, re);
#endif
    if (v099_pitchwalk()) {
        /* Four independent accumulators (v0.99): integer
         * addition is exact and associative, so the sum is
         * identical; only the add chain is split. */
        uint64_t s0 = 0, s1 = 0, s2 = 0, s3 = 0;
        for (i = rs; i + 4 <= re; i += 4) {
            s0 += pitch_proxy8(e[i]);
            s1 += pitch_proxy8(e[i + 1]);
            s2 += pitch_proxy8(e[i + 2]);
            s3 += pitch_proxy8(e[i + 3]);
        }
        sum = (s0 + s1) + (s2 + s3);
        for (; i < re; i++)
            sum += pitch_proxy8(e[i]);
        return sum;
    }
    for (i = rs; i < re; i++)
        sum += pitch_proxy8(e[i]);
    return sum;
}
static uint64_t pitch_gain_walk8(const int64_t *e, int64_t *f,
                                 size_t rs, size_t re, int lag,
                                 int q, uint64_t best8)
{
    uint64_t proxy = 0;
    size_t i;
#if AUDIO_HAVE_AVX2_RT
    if (v100_pitchvec() && lag >= 8 && re - rs >= 16)
        return pitch_gain_walk8_vec(e, f, rs, re, lag, q,
                                    best8);
#endif
    if (v099_pitchwalk()) {
        /* Head/main split + 4-wide unroll (v0.99). The
         * recurrence values written to f are the same;
         * the early break is checked once per 4 residuals
         * instead of per residual, so a breaking walk may
         * write up to 3 further (correct) f entries and
         * return a larger partial sum -- the caller only
         * uses a breaking return for the >= best8
         * comparison, and f past a break is overwritten
         * before it is read (see pitch_proxy8 comment).
         * A completing walk returns the exact sum. */
        size_t head = re < (size_t)lag ? re : (size_t)lag;
        uint64_t p0 = 0, p1 = 0, p2 = 0, p3 = 0;
        if (head < rs)
            head = rs;
        for (i = rs; i < head; i++) {
            f[i] = e[i];
            proxy += pitch_proxy8(e[i]);
            if (proxy >= best8)
                return proxy;
        }
        for (; i + 4 <= re; i += 4) {
            int64_t f0 = e[i] - floor_shift(
                (int64_t)q * f[i - (size_t)lag], 5);
            int64_t f1 = e[i + 1] - floor_shift(
                (int64_t)q * f[i + 1 - (size_t)lag], 5);
            int64_t f2 = e[i + 2] - floor_shift(
                (int64_t)q * f[i + 2 - (size_t)lag], 5);
            int64_t f3 = e[i + 3] - floor_shift(
                (int64_t)q * f[i + 3 - (size_t)lag], 5);
            f[i] = f0;
            f[i + 1] = f1;
            f[i + 2] = f2;
            f[i + 3] = f3;
            p0 += pitch_proxy8(f0);
            p1 += pitch_proxy8(f1);
            p2 += pitch_proxy8(f2);
            p3 += pitch_proxy8(f3);
            if (proxy + (p0 + p1) + (p2 + p3) >= best8)
                return proxy + (p0 + p1) + (p2 + p3);
        }
        proxy += (p0 + p1) + (p2 + p3);
        for (; i < re; i++) {
            int64_t fv = e[i] - floor_shift(
                (int64_t)q * f[i - (size_t)lag], 5);
            f[i] = fv;
            proxy += pitch_proxy8(fv);
            if (proxy >= best8)
                break;
        }
        return proxy;
    }
    for (i = rs; i < re; i++) {
        int64_t fv = e[i];
        if (i >= (size_t)lag)
            fv -= floor_shift((int64_t)q *
                              f[i - (size_t)lag], 5);
        f[i] = fv;
        proxy += pitch_proxy8(fv);
        if (proxy >= best8)
            break;
    }
    return proxy;
}
static uint64_t pitch_proxy3_walk8(const int64_t *e, int64_t *f,
                                   size_t rs, size_t re,
                                   int lag, const int q3[3],
                                   uint64_t base8)
{
    uint64_t proxy = 0;
    size_t i;
#if AUDIO_HAVE_AVX2_RT
    if (v100_pitchvec() && lag >= 9 && re - rs >= 16)
        return pitch_proxy3_walk8_vec(e, f, rs, re, lag, q3,
                                      base8);
#endif
    if (v099_pitchwalk()) {
        /* As pitch_gain_walk8 (v0.99): head/main split +
         * 4-wide unroll, break checked per 4 residuals;
         * a breaking return is only used for the
         * >= base8 comparison. */
        size_t head = re < (size_t)lag + 1 ? re
                                           : (size_t)lag + 1;
        uint64_t p0 = 0, p1 = 0, p2 = 0, p3 = 0;
        if (head < rs)
            head = rs;
        for (i = rs; i < head; i++) {
            f[i] = e[i];
            proxy += pitch_proxy8(e[i]);
            if (proxy >= base8)
                return proxy;
        }
        for (; i + 4 <= re; i += 4) {
            int64_t f0 = e[i] - floor_shift(
                (int64_t)q3[0] * f[i - (size_t)lag + 1] +
                    (int64_t)q3[1] * f[i - (size_t)lag] +
                    (int64_t)q3[2] * f[i - (size_t)lag - 1],
                5);
            f[i] = f0; /* lag may be < 4: store before use */
            int64_t f1 = e[i + 1] - floor_shift(
                (int64_t)q3[0] * f[i + 2 - (size_t)lag] +
                    (int64_t)q3[1] * f[i + 1 - (size_t)lag] +
                    (int64_t)q3[2] * f[i - (size_t)lag],
                5);
            f[i + 1] = f1;
            int64_t f2 = e[i + 2] - floor_shift(
                (int64_t)q3[0] * f[i + 3 - (size_t)lag] +
                    (int64_t)q3[1] * f[i + 2 - (size_t)lag] +
                    (int64_t)q3[2] * f[i + 1 - (size_t)lag],
                5);
            f[i + 2] = f2;
            int64_t f3 = e[i + 3] - floor_shift(
                (int64_t)q3[0] * f[i + 4 - (size_t)lag] +
                    (int64_t)q3[1] * f[i + 3 - (size_t)lag] +
                    (int64_t)q3[2] * f[i + 2 - (size_t)lag],
                5);
            f[i + 3] = f3;
            p0 += pitch_proxy8(f0);
            p1 += pitch_proxy8(f1);
            p2 += pitch_proxy8(f2);
            p3 += pitch_proxy8(f3);
            if (proxy + (p0 + p1) + (p2 + p3) >= base8)
                return proxy + (p0 + p1) + (p2 + p3);
        }
        proxy += (p0 + p1) + (p2 + p3);
        for (; i < re; i++) {
            int64_t fv = e[i] - floor_shift(
                (int64_t)q3[0] * f[i - (size_t)lag + 1] +
                    (int64_t)q3[1] * f[i - (size_t)lag] +
                    (int64_t)q3[2] * f[i - (size_t)lag - 1],
                5);
            f[i] = fv;
            proxy += pitch_proxy8(fv);
            if (proxy >= base8)
                break;
        }
        return proxy;
    }
    for (i = rs; i < re; i++) {
        int64_t fv = e[i];
        if (i > (size_t)lag)
            fv -= floor_shift((int64_t)q3[0] *
                                  f[i - (size_t)lag + 1] +
                              (int64_t)q3[1] *
                                  f[i - (size_t)lag] +
                              (int64_t)q3[2] *
                                  f[i - (size_t)lag - 1],
                              5);
        f[i] = fv;
        proxy += pitch_proxy8(fv);
        if (proxy >= base8)
            break;
    }
    return proxy;
}

#if AUDIO_HAVE_AVX2_RT
static inline int audio_cpu_avx512dq(void)
{
    static _Thread_local int cached = -1;
    if (cached < 0)
        cached = __builtin_cpu_supports("avx512f") &&
                 __builtin_cpu_supports("avx512dq") &&
                 __builtin_cpu_supports("fma");
    return cached;
}
/* Exact AVX-512 forms of the pitch q0 fit and 3-tap
 * least-squares accumulation (v0.87, encode speed only,
 * segmented couplings). The scalar forms accumulate
 * double sums of products e[i] * e[j]; when every |e| in
 * range is at most 2^p with len * 2^(2p) <= 2^53, every
 * product and every partial sum is an integer at most
 * 2^53 in magnitude, hence exact in double in any
 * accumulation order -- lane-wise FMA accumulation and
 * the final lane reduction then give bit-identical sums
 * to the scalar loops. The bound is checked at runtime;
 * on failure the caller runs the scalar loop unchanged.
 * Returns 1 when the sums were computed. */
static __attribute__((target("avx512f,avx512dq,fma"))) int
pitch_e_bound_ok(const int64_t *e, size_t lo, size_t hi,
                 size_t len)
{
    __m512i mx = _mm512_setzero_si512();
    /* aligned: GCC ASan stack frames fault on
     * unaligned 64-byte stores to plain arrays */
    __attribute__((aligned(64))) int64_t buf[8];
    int64_t maxabs = 0;
    size_t i = lo;
    int bits = 0, p;
    while (((len - 1) >> bits) > 0)
        bits++;
    /* len <= 2^bits, so len * 2^(2p) <= 2^53 for
     * p = (53 - bits) / 2. */
    p = (53 - bits) / 2;
    {
        int64_t limit = (int64_t)1 << p;
        for (; i + 8 <= hi; i += 8) {
            __m512i v = _mm512_loadu_si512(e + i);
            mx = _mm512_max_epi64(mx, _mm512_abs_epi64(v));
        }
        _mm512_store_si512(buf, mx);
        for (i = 0; i < 8; i++) {
            /* abs(INT64_MIN) wraps negative in the vector
             * lane; treat any negative lane as out of
             * bound (scalar fallback). */
            if (buf[i] < 0)
                return 0;
            if (buf[i] > maxabs)
                maxabs = buf[i];
        }
        for (i = lo + ((hi - lo) & ~(size_t)7); i < hi; i++) {
            int64_t v;
            if (e[i] == INT64_MIN)
                return 0;
            v = e[i] < 0 ? -e[i] : e[i];
            if (v > maxabs)
                maxabs = v;
        }
        return maxabs <= limit;
    }
}
static __attribute__((target("avx512f,avx512dq,fma"))) int
pitch_q0_avx512(const int64_t *e, size_t rs, size_t re,
                int lag, double *num_out, double *den_out)
{
    size_t lo = rs > (size_t)lag ? rs : (size_t)lag;
    size_t i;
    __m512d num = _mm512_setzero_pd();
    __m512d den = _mm512_setzero_pd();
    __attribute__((aligned(64))) double nb[8], db[8];
    double ns = 0, ds = 0;
    if (lo >= re)
        return 0;
    if (!pitch_e_bound_ok(e, lo - (size_t)lag, re, re - lo))
        return 0;
    for (i = lo; i + 8 <= re; i += 8) {
        __m512d a = _mm512_cvtepi64_pd(
            _mm512_loadu_si512(e + i));
        __m512d b = _mm512_cvtepi64_pd(
            _mm512_loadu_si512(e + i - (size_t)lag));
        num = _mm512_fmadd_pd(a, b, num);
        den = _mm512_fmadd_pd(b, b, den);
    }
    _mm512_store_pd(nb, num);
    _mm512_store_pd(db, den);
    for (i = 0; i < 8; i++) {
        ns += nb[i];
        ds += db[i];
    }
    for (i = lo + ((re - lo) & ~(size_t)7); i < re; i++) {
        ns += (double)e[i] * (double)e[i - (size_t)lag];
        ds += (double)e[i - (size_t)lag] *
              (double)e[i - (size_t)lag];
    }
    *num_out = ns;
    *den_out = ds;
    return 1;
}
static __attribute__((target("avx512f,avx512dq,fma"))) int
pitch_ls_avx512(const int64_t *e, size_t is, size_t re,
                int lag, double m[3][4])
{
    __m512d acc[3][4];
    size_t i;
    int a, b;
    if (is >= re)
        return 0;
    if (!pitch_e_bound_ok(e, is - (size_t)lag - 1, re,
                          re - is))
        return 0;
    for (a = 0; a < 3; a++)
        for (b = 0; b < 4; b++)
            acc[a][b] = _mm512_setzero_pd();
    for (i = is; i + 8 <= re; i += 8) {
        __m512d v[3], y;
        v[0] = _mm512_cvtepi64_pd(
            _mm512_loadu_si512(e + i - (size_t)lag + 1));
        v[1] = _mm512_cvtepi64_pd(
            _mm512_loadu_si512(e + i - (size_t)lag));
        v[2] = _mm512_cvtepi64_pd(
            _mm512_loadu_si512(e + i - (size_t)lag - 1));
        y = _mm512_cvtepi64_pd(_mm512_loadu_si512(e + i));
        for (a = 0; a < 3; a++) {
            for (b = 0; b < 3; b++)
                acc[a][b] =
                    _mm512_fmadd_pd(v[a], v[b], acc[a][b]);
            acc[a][3] = _mm512_fmadd_pd(v[a], y, acc[a][3]);
        }
    }
    for (a = 0; a < 3; a++)
        for (b = 0; b < 4; b++) {
            __attribute__((aligned(64))) double buf[8];
            double s = 0;
            int k;
            _mm512_store_pd(buf, acc[a][b]);
            for (k = 0; k < 8; k++)
                s += buf[k];
            m[a][b] = s;
        }
    for (i = is + ((re - is) & ~(size_t)7); i < re; i++) {
        double v[3];
        v[0] = (double)e[i - (size_t)lag + 1];
        v[1] = (double)e[i - (size_t)lag];
        v[2] = (double)e[i - (size_t)lag - 1];
        for (a = 0; a < 3; a++) {
            for (b = 0; b < 3; b++)
                m[a][b] += v[a] * v[b];
            m[a][3] += v[a] * (double)e[i];
        }
    }
    return 1;
}
#endif
/* Exact integer dot product for the lag search below:
 * clip values are bounded by 2^20, so each product is
 * below 2^40 and the 2048-term sum below 2^51; the AVX2
 * form accumulates the same products in 64-bit lanes
 * (pmuldq on even/odd 32-bit lanes), so the result is
 * bit-identical to the scalar sum at every level. */
#if AUDIO_HAVE_AVX2_RT
static __attribute__((target("avx2"))) int64_t
pitch_dot_avx2(const int32_t *a, const int32_t *b, size_t n)
{
    __m256i acc = _mm256_setzero_si256();
    int64_t buf[4], dot;
    size_t i = 0;
    for (; i + 8 <= n; i += 8) {
        __m256i av = _mm256_loadu_si256(
            (const __m256i *)(a + i));
        __m256i bv = _mm256_loadu_si256(
            (const __m256i *)(b + i));
        acc = _mm256_add_epi64(acc,
                               _mm256_mul_epi32(av, bv));
        acc = _mm256_add_epi64(
            acc,
            _mm256_mul_epi32(_mm256_srli_epi64(av, 32),
                             _mm256_srli_epi64(bv, 32)));
    }
    _mm256_storeu_si256((__m256i *)buf, acc);
    dot = buf[0] + buf[1] + buf[2] + buf[3];
    for (; i < n; i++)
        dot += (int64_t)a[i] * (int64_t)b[i];
    return dot;
}
/* AVX-512 form of the same exact integer dot (v0.87,
 * encode speed only, segmented couplings): 16 int32
 * lanes per step, products accumulated in 64-bit lanes
 * exactly as the AVX2 form, so the result is
 * bit-identical at every level. */
static __attribute__((target("avx512f"))) int64_t
pitch_dot_avx512(const int32_t *a, const int32_t *b, size_t n)
{
    __m512i acc = _mm512_setzero_si512();
    __attribute__((aligned(64))) int64_t buf[8];
    int64_t dot;
    size_t i = 0;
    for (; i + 16 <= n; i += 16) {
        __m512i av = _mm512_loadu_si512(a + i);
        __m512i bv = _mm512_loadu_si512(b + i);
        acc = _mm512_add_epi64(acc,
                               _mm512_mul_epi32(av, bv));
        acc = _mm512_add_epi64(
            acc,
            _mm512_mul_epi32(_mm512_srli_epi64(av, 32),
                             _mm512_srli_epi64(bv, 32)));
    }
    _mm512_store_si512(buf, acc);
    dot = buf[0] + buf[1] + buf[2] + buf[3] + buf[4] +
          buf[5] + buf[6] + buf[7];
    for (; i < n; i++)
        dot += (int64_t)a[i] * (int64_t)b[i];
    return dot;
}
#endif
static int64_t pitch_dot(const int32_t *a, const int32_t *b,
                         size_t n)
{
    int64_t dot = 0;
    size_t i;
#if AUDIO_HAVE_AVX2_RT
    if (audio_cpu_avx2_fma())
        return pitch_dot_avx2(a, b, n);
#endif
    for (i = 0; i < n; i++)
        dot += (int64_t)a[i] * (int64_t)b[i];
    return dot;
}
static int64_t pitch_dot_fast(const int32_t *a,
                              const int32_t *b, size_t n,
                              int fast)
{
#if AUDIO_HAVE_AVX2_RT
    if (fast && audio_cpu_avx512f())
        return pitch_dot_avx512(a, b, n);
#endif
    return pitch_dot(a, b, n);
}

/* Returns 0, or -1 on allocation failure (lags left
 * zeroed, as before; callers must not cache a proven
 * lower bound from a trial that failed this way). */
static int pitch_search_lags(const int64_t *e, size_t rn,
                              int order, size_t n, int *lags,
                              size_t seg_len, int lag_max,
                              size_t search_win, int search_step,
                              int fast)
{
    size_t nseg = (n + seg_len - 1) / seg_len, s;
    int32_t *clip = (int32_t *)malloc(seg_len *
                                      sizeof(int32_t));
    double *prefix = (double *)malloc((seg_len + 1) *
                                      sizeof(double));
    for (s = 0; s < nseg; s++)
        lags[s] = 0;
    if (clip == NULL || prefix == NULL) {
        free(clip);
        free(prefix);
        return -1;
    }
    for (s = 0; s < nseg; s++) {
        size_t rs = s * seg_len > (size_t)order
                        ? s * seg_len - (size_t)order : 0;
        size_t re = (s + 1) * seg_len - (size_t)order;
        size_t ws, we, i;
        int lag, best_lag = 0;
        double best_score = 0, etgt;
        if (re > rn)
            re = rn;
        if (re <= rs + lag_max + 512)
            continue;
        ws = rs + lag_max;
        we = ws + search_win;
        if (we > re)
            we = re;
        for (i = rs; i < re; i++) {
            int64_t v = e[i];
            if (v > (1 << 20))
                v = 1 << 20;
            else if (v < -(1 << 20))
                v = -(1 << 20);
            clip[i - rs] = (int32_t)v;
        }
        prefix[0] = 0;
        for (i = rs; i < re; i++)
            prefix[i - rs + 1] = prefix[i - rs] +
                (double)clip[i - rs] * clip[i - rs];
        etgt = prefix[we - rs] - prefix[ws - rs];
        if (etgt <= 0)
            continue;
        /* Coarse step, then refine the neighbours of the
         * best few coarse lags. */
        {
            int top_lag[4] = { 0, 0, 0, 0 };
            double top_score[4] = { 0, 0, 0, 0 };
            int ti, pass;
            for (pass = 0; pass < 2; pass++) {
                int lo = pass == 0 ? PITCH_LAG_MIN : 0;
                int hi = pass == 0 ? lag_max : 3;
                for (ti = lo; ti <= hi; ti++) {
                    int cand[6], nc = 0, ci2;
                    if (pass == 0) {
                        cand[nc++] = ti;
                        ti += search_step - 1;
                    } else if (top_lag[ti] > 0) {
                        int off;
                        for (off = 1; off < search_step;
                             off++) {
                            cand[nc++] = top_lag[ti] - off;
                            cand[nc++] = top_lag[ti] + off;
                        }
                    }
                    for (ci2 = 0; ci2 < nc; ci2++) {
                        int64_t dot = 0;
                        double esrc, score;
                        lag = cand[ci2];
                        if (lag < PITCH_LAG_MIN ||
                            lag > lag_max)
                            continue;
                        dot = pitch_dot_fast(
                            clip + (ws - rs),
                            clip + (ws - (size_t)lag - rs),
                            we - ws, fast);
                        esrc = prefix[we - (size_t)lag - rs] -
                               prefix[ws - (size_t)lag - rs];
                        if (esrc <= 0)
                            continue;
                        score = (double)(dot < 0 ? -dot : dot) /
                                sqrt(esrc * etgt);
                        if (pass == 0) {
                            int pos = 3;
                            while (pos > 0 &&
                                   top_score[pos - 1] < score) {
                                top_score[pos] =
                                    top_score[pos - 1];
                                top_lag[pos] = top_lag[pos - 1];
                                pos--;
                            }
                            if (score > top_score[pos]) {
                                top_score[pos] = score;
                                top_lag[pos] = lag;
                            }
                        }
                        if (score > best_score) {
                            best_score = score;
                            best_lag = lag;
                        }
                    }
                }
            }
        }
        if (best_score > 0.05)
            lags[s] = best_lag;
    }
    free(clip);
    free(prefix);
    return 0;
}
/* Shared pitch-trial preparation (v0.72, encode speed
 * only): the mode 12 and mode 13 trials of one channel
 * stream with one candidate recompute the same base
 * residuals, per-segment base proxies, 1-tap gain fits
 * and (mode 13) 3-tap least-squares fits, and the 1-tap
 * gain search itself whenever the filtered history so
 * far is the mode 12 history (always true in mode 12;
 * in mode 13 until the first 3-tap segment is kept).
 * All cached values are exactly the recomputed ones --
 * the segment decisions, gates and emitted bytes are
 * unchanged at every level. Lag-dependent entries are
 * invalidated if a trial arrives with different lags
 * (the lag search may have run on the other candidate);
 * residuals and base proxies do not depend on the lags.
 * Slots are keyed by channel stream (data_id, mono = 5)
 * and candidate role (best standard / first extra) and
 * validated against the full candidate, waste, depth
 * and frame length before use. */
typedef struct {
    adapt_cand key;
    int valid;
    int waste, depth;
    size_t n, rn, seg_len;
    int64_t *e, *f;
    int lags[128];
    int lags_valid;
    double base_proxy[128];
    int base_done[128];
    int q0[128];
    int q0_done[128];
    int q3[128][3];
    int ok3[128];
    int ls_done[128];
    int best_q[128];
    double best_proxy[128];
    int seg_done[128];
    /* Finished mode 12 substream for this stream and
     * candidate, when a mode 12 trial encoded one. A
     * mode 13 trial that keeps no 3-tap segment has the
     * identical filtered residuals and gains, so its
     * substream is this one with the segment headers
     * rewritten in the mode 13 form; splicing it skips
     * the costing and encode passes exactly. */
    uint8_t *bytes12;
    size_t w12, prefix12;
    int delta12;
    int gains12[128][3];
    int have12;
} pitch_prep;
static void free_pitch_preps(pitch_prep *preps[20][12])
{
    int a, b;
    for (a = 0; a < 20; a++)
        for (b = 0; b < 12; b++)
            if (preps[a][b] != NULL) {
                free(preps[a][b]->e);
                free(preps[a][b]->f);
                free(preps[a][b]->bytes12);
                free(preps[a][b]);
            }
}

/* Interval-first pitch selection (v0.77, encode speed
 * only): a pitch trial split into a costing phase
 * (preparation + proven ideal-length interval, exactly
 * the work pitch_trial_channel did before its arithmetic
 * encode) and an encode phase. The caller costs every
 * candidate/variant in the original trial order -- so
 * lag establishment and cache-skip behaviour are the
 * sequential ones -- then encodes only candidates whose
 * interval could still beat the best exact length seen,
 * in interval order with the original tie rules. A
 * costed-but-not-encoded candidate contributes the proven
 * bound lo - 1 to the caches. The filtered residuals are
 * copied out of the prep slot (later candidates may reuse
 * the slot) only when the interval passes. */
typedef struct {
    int kind; /* 0 fail, 1 costed, 2 exact bytes */
    size_t lb; /* kind 0: proven bound, as *lb_out before */
    size_t lo, hi; /* kind 1/2: proven length interval */
    int dlo, dhi;  /* write-through delta range */
    size_t lo7, hi7; /* v0.93: pc11 (ctx 7) interval
                        costed alongside ctx 4, 0 if none */
    int dlo7, dhi7;
    size_t w;      /* kind 2: exact length */
    int delta;     /* kind 2: exact delta */
    uint8_t *bytes; /* kind 2: owned exact substream */
    int64_t *f;     /* kind 1: filtered residuals */
    int f_owned;    /* free f in pitch_trial_state_clear */
    size_t prefix, nseg;
    int waste, depth, taps3, variant_byte, ctx_mode;
    int lags[128];
    int gains[128][3];
    int seg3[128];
    const adapt_cand *cand;
    pitch_prep *prep;
} pitch_trial_state;

static void pitch_trial_state_clear(pitch_trial_state *st)
{
    free(st->bytes);
    if (st->f_owned)
        free(st->f);
    st->bytes = NULL;
    st->f = NULL;
}

/* Emit the substream for a costed trial: the tail of the
 * original pitch_trial_channel, unchanged. w_max is the
 * win bound the arithmetic encode aborts past. */
static size_t pitch_trial_emit(pitch_trial_state *st,
                               const int32_t *x, size_t n,
                               uint8_t *out, size_t w_max,
                               int *delta_out)
{
    size_t s, w;
    int done_flag = 1;
    if (w_max < st->prefix + 1)
        return 0;
    out[0] = (uint8_t)st->waste;
    if (st->variant_byte >= 0)
        out[1] = (uint8_t)st->variant_byte;
    {
        size_t pos = st->variant_byte >= 0 ? 2 : 1;
        for (s = 0; s < st->nseg; s++) {
            int have = st->gains[s][0] || st->gains[s][1] ||
                       st->gains[s][2];
            uint32_t v = !have ? 0
                         : st->taps3
                               ? (uint32_t)(2 * st->lags[s] +
                                            st->seg3[s])
                               : (uint32_t)st->lags[s];
            pos += write_uvarint(out + pos, v);
            if (have) {
                if (st->seg3[s]) {
                    out[pos++] =
                        (uint8_t)(int8_t)st->gains[s][0];
                    out[pos++] =
                        (uint8_t)(int8_t)st->gains[s][1];
                    out[pos++] =
                        (uint8_t)(int8_t)st->gains[s][2];
                } else {
                    out[pos++] =
                        (uint8_t)(int8_t)st->gains[s][1];
                }
            }
        }
    }
    w = encode_channel_adaptive(x, n, st->depth, st->cand,
                                out + st->prefix,
                                w_max + 4 - st->prefix,
                                st->ctx_mode,
                                w_max - st->prefix, st->f,
                                &done_flag, NULL, NULL,
                                delta_out);
    if (!st->taps3 && st->ctx_mode == 4 &&
        st->prep != NULL && w != 0) {
        uint8_t *copy = (uint8_t *)malloc(st->prefix + w);
        if (copy != NULL) {
            memcpy(copy, out, st->prefix + w);
            free(st->prep->bytes12);
            st->prep->bytes12 = copy;
            st->prep->w12 = st->prefix + w;
            st->prep->prefix12 = st->prefix;
            st->prep->delta12 = *delta_out;
            memcpy(st->prep->gains12, st->gains,
                   sizeof(st->gains));
            st->prep->have12 = 1;
        }
    }
    return w ? st->prefix + w : 0;
}

/* On a zero return, *lb_out is a proven lower bound
 * (true finished length > *lb_out; SIZE_MAX when the
 * trial deterministically never emits for this stream
 * and candidate, whatever w_max), or 0 when the failure
 * proves nothing (allocation failure, or w_max < 8).
 * The caller caches it in the adaptive cache so a
 * repeated stream skips the trial exactly; see the
 * trial loop for the candidate-0 lag-state exception. */
static int pitch_trial_cost(const int32_t *x, size_t n,
                            int depth, int waste,
                            const adapt_cand *cand,
                            size_t w_max,
                            int *lags, int *lags_done,
                            int taps3,
                            pitch_prep *prep,
                            size_t seg_len, int lag_max,
                            int variant_byte, int copy_f,
                            size_t known_lo, size_t known_hi,
                            int known_dlo, int known_dhi,
                            int fast, int ctx_mode,
                            int cost_pc11,
                            pitch_trial_state *st)
{
    size_t rn, nseg, s, i, prefix;
    int64_t *e, *f;
    int gains[128][3];
    int seg3[128];
    int any = 0, done_flag = 1;
    double tot_base = 0, tot_best = 0;
    size_t lo = 0, hi = 0, w;
    int dlo = 0, dhi = 0, rc;
    int hist12 = 1; /* filtered history == mode 12's */
    memset(st, 0, sizeof(*st));
    st->waste = waste;
    st->depth = depth;
    st->taps3 = taps3;
    st->variant_byte = variant_byte;
    st->ctx_mode = ctx_mode;
    st->cand = cand;
    st->prep = prep;
    if (cand->type == 5 || (size_t)cand->order >= n ||
        n < 2048 || n > 262144 || w_max < 8) {
        if (w_max >= 8)
            st->lb = (size_t)-1;
        return 0;
    }
    rn = n - (size_t)cand->order;
    nseg = (n + seg_len - 1) / seg_len;
    if (prep != NULL &&
        (!prep->valid || prep->waste != waste ||
         prep->depth != depth || prep->n != n ||
         prep->seg_len != seg_len ||
         prep->rn != rn || prep->key.type != cand->type ||
         prep->key.order != cand->order ||
         prep->key.shift != cand->shift ||
         memcmp(prep->key.coef, cand->coef,
                sizeof(prep->key.coef)) != 0)) {
        free(prep->e);
        free(prep->f);
        free(prep->bytes12);
        memset(prep, 0, sizeof(*prep));
        prep->key = *cand;
        prep->waste = waste;
        prep->depth = depth;
        prep->n = n;
        prep->rn = rn;
        prep->seg_len = seg_len;
        prep->valid = 1;
    }
    e = prep != NULL ? prep->e : NULL;
    f = prep != NULL ? prep->f : NULL;
    if (e == NULL)
        e = (int64_t *)malloc(rn * sizeof(int64_t));
    if (f == NULL)
        f = (int64_t *)malloc(rn * sizeof(int64_t));
    if (e == NULL || f == NULL) {
        if (prep == NULL || prep->e != e)
            free(e);
        if (prep == NULL || prep->f != f)
            free(f);
        return 0;
    }
    if (prep != NULL && prep->e == NULL) {
        prep->e = e;
        prep->f = f;
    } else if (prep != NULL && prep->e == e &&
               prep->f == NULL) {
        prep->f = f;
    }
    if (prep != NULL && prep->e == e && prep->base_done[0])
        goto have_e;
    if (adapt_resid_avx_ok(cand->type, cand->order)) {
        size_t bs;
        for (bs = 0; bs < rn; bs += 256) {
            size_t bn = bs + 256 < rn ? 256 : rn - bs;
            adapt_resid_block_avx2(x,
                                   (size_t)cand->order + bs, bn,
                                   cand->coef, cand->order,
                                   cand->shift, 1, e + bs, NULL);
        }
    } else {
        for (i = 0; i < rn; i++) {
            size_t idx = (size_t)cand->order + i;
            e[i] = (int64_t)x[idx] -
                   predict_r(x, idx,
                             cand->type == 6 ? 4 : cand->type,
                             cand->coef, cand->order,
                             cand->shift, 1);
        }
    }
have_e:
    if (!*lags_done) {
        if (pitch_search_lags(e, rn, cand->order, n,
                              lags, seg_len, lag_max,
                              2048, 2, fast) != 0) {
            /* Allocation failure: lags stay zeroed and
             * lags_done set, exactly as before, but no
             * lower bound is proven. */
            *lags_done = 1;
            if (prep == NULL) {
                free(e);
                free(f);
            }
            return 0;
        }
        *lags_done = 1;
    }
    if (prep != NULL) {
        if (!prep->lags_valid ||
            memcmp(prep->lags, lags,
                   nseg * sizeof(int)) != 0) {
            memcpy(prep->lags, lags, nseg * sizeof(int));
            prep->lags_valid = 1;
            memset(prep->q0_done, 0, sizeof(prep->q0_done));
            memset(prep->ls_done, 0, sizeof(prep->ls_done));
            memset(prep->seg_done, 0,
                   sizeof(prep->seg_done));
            prep->have12 = 0;
        }
    }
    for (s = 0; s < nseg; s++) {
        size_t rs = s * seg_len > (size_t)cand->order
                        ? s * seg_len - (size_t)cand->order : 0;
        size_t re = (s + 1) * seg_len - (size_t)cand->order;
        int lag = lags[s], q0 = 0, best_q = 0, dq;
        double best_proxy = 0, base_proxy = 0;
        if (re > rn)
            re = rn;
        gains[s][0] = gains[s][1] = gains[s][2] = 0;
        seg3[s] = 0;
        if (prep != NULL && prep->base_done[s]) {
            base_proxy = prep->base_proxy[s];
        } else if (fast) {
            /* Integer proxy walk (see pitch_proxy8):
             * identical sum, stored as the same double. */
            base_proxy =
                (double)pitch_base_proxy8(e, rs, re) / 8.0;
            if (prep != NULL) {
                prep->base_proxy[s] = base_proxy;
                prep->base_done[s] = 1;
            }
        } else {
            for (i = rs; i < re; i++)
                base_proxy += pitch_proxy(e[i]);
            if (prep != NULL) {
                prep->base_proxy[s] = base_proxy;
                prep->base_done[s] = 1;
            }
        }
        tot_base += base_proxy;
        tot_best += base_proxy;
        if (lag <= 0) {
            for (i = rs; i < re; i++)
                f[i] = e[i];
            continue;
        }
        if (prep != NULL && prep->q0_done[s]) {
            q0 = prep->q0[s];
        } else {
            double num = 0, den = 0;
#if AUDIO_HAVE_AVX2_RT
            if (!(fast && audio_cpu_avx512dq() &&
                  pitch_q0_avx512(e, rs, re, lag, &num,
                                  &den)))
#endif
            for (i = rs; i < re; i++) {
                if (i >= (size_t)lag) {
                    num += (double)e[i] * (double)e[i - lag];
                    den += (double)e[i - lag] *
                           (double)e[i - lag];
                }
            }
            if (den > 0) {
                double g = num / den * 32.0;
                /* clamp before casting: num/den can be huge
                 * when den is near zero, and casting an
                 * out-of-range double to int is UB */
                q0 = g > 31.0 ? 31
                     : g < -31.0 ? -31
                     : (int)(g >= 0 ? g + 0.5 : g - 0.5);
            }
            if (prep != NULL) {
                prep->q0[s] = q0;
                prep->q0_done[s] = 1;
            }
        }
        best_proxy = base_proxy;
        /* q0 is fit on e[i-lag]; the recurrence optimum is
         * typically larger, so search upward as well. The
         * try writes f sequentially so the proxy sees the
         * true recurrence history. */
        if (prep != NULL && hist12 && prep->seg_done[s]) {
            best_q = prep->best_q[s];
            best_proxy = prep->best_proxy[s];
        } else if (fast) {
            uint64_t best8 =
                (uint64_t)(best_proxy * 8.0 + 0.5);
            for (dq = -2; dq <= 12; dq += dq < 2 ? 1 : 2) {
                int q = q0 + dq;
                uint64_t proxy8;
                if (q == 0 || q < -31 || q > 31)
                    continue;
                proxy8 = pitch_gain_walk8(e, f, rs, re, lag,
                                          q, best8);
                if (proxy8 < best8) {
                    best8 = proxy8;
                    best_proxy = (double)best8 / 8.0;
                    best_q = q;
                }
            }
        } else
        for (dq = -2; dq <= 12; dq += dq < 2 ? 1 : 2) {
            int q = q0 + dq;
            double proxy = 0;
            if (q == 0 || q < -31 || q > 31)
                continue;
            for (i = rs; i < re; i++) {
                int64_t fv = e[i];
                if (i >= (size_t)lag)
                    fv -= floor_shift((int64_t)q *
                                      f[i - (size_t)lag], 5);
                f[i] = fv;
                proxy += pitch_proxy(fv);
                if (proxy >= best_proxy)
                    break;
            }
            if (proxy < best_proxy) {
                best_proxy = proxy;
                best_q = q;
            }
        }
        if (prep != NULL && hist12 && !prep->seg_done[s]) {
            prep->best_q[s] = best_q;
            prep->best_proxy[s] = best_proxy;
            prep->seg_done[s] = 1;
        }
        if (taps3 && lag >= 2) {
            /* 3-tap fit: least squares of e[i] on
             * (e[i-lag+1], e[i-lag], e[i-lag-1]) over the
             * segment, gains rounded to /32 with
             * |q0|+|q1|+|q2| <= 31 (the recurrence then
             * contracts like the 1-tap form), scored by
             * the true recurrence proxy. Kept only when
             * it beats the unfiltered segment by its
             * header (lag + 3 gains) and the best 1-tap
             * segment by the two extra gain bytes. */
            double m[3][4];
            int q3[3] = { 0, 0, 0 }, a, b, ok3 = 1;
            double proxy3 = 0;
            size_t is = rs > (size_t)lag ? rs
                                         : (size_t)lag + 1;
            if (prep != NULL && prep->ls_done[s]) {
                q3[0] = prep->q3[s][0];
                q3[1] = prep->q3[s][1];
                q3[2] = prep->q3[s][2];
                ok3 = prep->ok3[s];
                goto have_ls;
            }
#if AUDIO_HAVE_AVX2_RT
            if (!(fast && audio_cpu_avx512dq() &&
                  pitch_ls_avx512(e, is, re, lag, m)))
#endif
            {
            for (a = 0; a < 3; a++)
                for (b = 0; b < 4; b++)
                    m[a][b] = 0;
            for (i = is; i < re; i++) {
                double v[3];
                v[0] = (double)e[i - (size_t)lag + 1];
                v[1] = (double)e[i - (size_t)lag];
                v[2] = (double)e[i - (size_t)lag - 1];
                for (a = 0; a < 3; a++) {
                    for (b = 0; b < 3; b++)
                        m[a][b] += v[a] * v[b];
                    m[a][3] += v[a] * (double)e[i];
                }
            }
            }
            for (a = 0; a < 3 && ok3; a++) {
                int piv = a;
                for (b = a + 1; b < 3; b++)
                    if (fabs(m[b][a]) > fabs(m[piv][a]))
                        piv = b;
                if (fabs(m[piv][a]) <= 0)
                    ok3 = 0;
                else {
                    if (piv != a)
                        for (b = a; b < 4; b++) {
                            double t = m[a][b];
                            m[a][b] = m[piv][b];
                            m[piv][b] = t;
                        }
                    for (b = a + 1; b < 3; b++) {
                        double fct = m[b][a] / m[a][a];
                        int cc;
                        for (cc = a; cc < 4; cc++)
                            m[b][cc] -= fct * m[a][cc];
                    }
                }
            }
            if (ok3) {
                double sol[3];
                int sumabs = 0;
                for (a = 2; a >= 0; a--) {
                    double acc = m[a][3];
                    for (b = a + 1; b < 3; b++)
                        acc -= m[a][b] * sol[b];
                    sol[a] = acc / m[a][a];
                }
                for (a = 0; a < 3; a++)
                    if (!isfinite(sol[a]))
                        ok3 = 0;
                for (a = 0; a < 3 && ok3; a++) {
                    double g = sol[a] * 32.0;
                    /* clamp before casting (see q0) */
                    q3[a] = g > 31.0 ? 31
                            : g < -31.0 ? -31
                            : (int)(g >= 0 ? g + 0.5
                                           : g - 0.5);
                    sumabs += q3[a] < 0 ? -q3[a] : q3[a];
                }
                if (sumabs > 31) {
                    /* rescale the rounded gains */
                    {
                        int sa = sumabs;
                        sumabs = 0;
                        for (a = 0; a < 3; a++) {
                            double g = (double)q3[a] * 31.0 /
                                       (double)sa;
                            q3[a] = (int)(g >= 0 ? g + 0.5
                                                 : g - 0.5);
                            sumabs += q3[a] < 0 ? -q3[a]
                                                : q3[a];
                        }
                        while (sumabs > 31) {
                            int big = 0;
                            for (a = 1; a < 3; a++)
                                if ((q3[a] < 0 ? -q3[a]
                                               : q3[a]) >
                                    (q3[big] < 0 ? -q3[big]
                                                 : q3[big]))
                                    big = a;
                            q3[big] += q3[big] > 0 ? -1 : 1;
                            sumabs--;
                        }
                    }
                }
                if (q3[0] == 0 && q3[1] == 0 && q3[2] == 0)
                    ok3 = 0;
            }
            if (prep != NULL) {
                prep->q3[s][0] = q3[0];
                prep->q3[s][1] = q3[1];
                prep->q3[s][2] = q3[2];
                prep->ok3[s] = ok3;
                prep->ls_done[s] = 1;
            }
        have_ls:
            if (ok3) {
                if (fast) {
                    proxy3 = (double)pitch_proxy3_walk8(
                                 e, f, rs, re, lag, q3,
                                 (uint64_t)(base_proxy * 8.0 +
                                            0.5)) /
                             8.0;
                } else
                for (i = rs; i < re; i++) {
                    int64_t fv = e[i];
                    if (i > (size_t)lag)
                        fv -= floor_shift(
                            (int64_t)q3[0] *
                                f[i - (size_t)lag + 1] +
                            (int64_t)q3[1] *
                                f[i - (size_t)lag] +
                            (int64_t)q3[2] *
                                f[i - (size_t)lag - 1], 5);
                    f[i] = fv;
                    proxy3 += pitch_proxy(fv);
                    if (proxy3 >= base_proxy)
                        break;
                }
                if ((best_q != 0 &&
                     best_proxy + 32.0 < base_proxy)
                        ? proxy3 + 16.0 < best_proxy
                        : proxy3 + 48.0 < base_proxy) {
                    tot_best -= base_proxy - proxy3;
                    gains[s][0] = q3[0];
                    gains[s][1] = q3[1];
                    gains[s][2] = q3[2];
                    seg3[s] = 1;
                    any = 1;
                    hist12 = 0;
                    continue;
                }
            }
        }
        /* Header (lag uvarint + gain) plus proxy slack:
         * keep pitch only on a clear proxy win. */
        if (best_q != 0 && best_proxy + 32.0 < base_proxy) {
            tot_best -= base_proxy - best_proxy;
            gains[s][1] = best_q;
            any = 1;
            for (i = rs; i < re; i++) {
                int64_t fv = e[i];
                if (i >= (size_t)lag)
                    fv -= floor_shift((int64_t)best_q *
                                      f[i - (size_t)lag], 5);
                f[i] = fv;
            }
        } else {
            for (i = rs; i < re; i++)
                f[i] = e[i];
        }
    }
    if (!any || tot_best > tot_base * 0.9985) {
        /* Deterministic in the stream/candidate/lags:
         * this trial never emits, whatever w_max. */
        st->lb = (size_t)-1;
        if (prep == NULL) {
            free(e);
            free(f);
        }
        return 0;
    }
    prefix = variant_byte >= 0 ? 2 : 1;
    for (s = 0; s < nseg; s++) {
        int have = gains[s][0] || gains[s][1] || gains[s][2];
        uint32_t v = !have ? 0
                     : taps3 ? (uint32_t)(2 * lags[s] +
                                          seg3[s])
                             : (uint32_t)lags[s];
        prefix += uvarint_len(v) +
                  (have ? (seg3[s] ? 3 : 1) : 0);
    }
    if (prefix + 3 > w_max) {
        /* Finished length is prefix plus an adaptive
         * substream of at least 3 bytes. Record that
         * proven lo (hi unknown, hence huge; delta is
         * 0..4 as for any adaptive substream) so a
         * later trial with a bound below it can skip
         * re-costing (v0.82). */
        st->lo = prefix + 3;
        st->hi = (size_t)-1 / 4;
        st->dlo = 0;
        st->dhi = 4;
        if (cost_pc11) {
            st->lo7 = st->lo;
            st->hi7 = st->hi;
            st->dlo7 = 0;
            st->dhi7 = 4;
        }
        st->lb = prefix + 2 > w_max ? prefix + 2 : w_max;
        if (prep == NULL) {
            free(e);
            free(f);
        }
        return 0;
    }
    if (taps3 && variant_byte < 0 && ctx_mode == 4 &&
        prep != NULL && prep->have12) {
        int same = 1;
        for (s = 0; s < nseg; s++)
            if (seg3[s] ||
                memcmp(gains[s], prep->gains12[s],
                       sizeof(gains[s])) != 0)
                same = 0;
        if (same) {
            size_t w13 = prep->w12 + prefix - prep->prefix12;
            size_t pos = 1;
            /* The unspliced trial writes through at most
             * w_max + 4 and may return a finished length
             * above w_max (the caller then rejects it but
             * caches it); mirror that bound exactly. */
            if (w13 > w_max + 4) {
                /* Exact finished length already known
                 * (v0.82): record it as the interval so
                 * a later trial can enter interval-first
                 * selection (or skip) without re-costing
                 * the gain search. */
                st->lo = st->hi = w13;
                st->dlo = st->dhi = prep->delta12;
                st->lb = w13 - 1;
                return 0;
            }
            st->bytes = (uint8_t *)malloc(w13);
            if (st->bytes != NULL) {
                uint8_t *out = st->bytes;
                out[0] = (uint8_t)waste;
                for (s = 0; s < nseg; s++) {
                    int have = gains[s][0] || gains[s][1] ||
                               gains[s][2];
                    uint32_t v = !have
                                     ? 0
                                     : (uint32_t)(2 * lags[s]);
                    pos += write_uvarint(out + pos, v);
                    if (have)
                        out[pos++] =
                            (uint8_t)(int8_t)gains[s][1];
                }
                memcpy(out + prefix,
                       prep->bytes12 + prep->prefix12,
                       prep->w12 - prep->prefix12);
                st->kind = 2;
                st->w = st->lo = st->hi = w13;
                st->delta = st->dlo = st->dhi =
                    prep->delta12;
                return 2;
            }
            /* OOM: fall through to costing + encode,
             * which produces the identical substream. */
        }
    }
    if (known_lo != 0 && known_lo <= w_max) {
        /* Interval proven by an earlier trial of this
         * stream/candidate/mode/variant with the same
         * lag source (v0.82), full or partial (hi
         * huge): the costing pass is side-effect free
         * here (it only reads the filtered residuals)
         * and selection exact-checks the encode
         * against w_max, so skip it. The
         * gains/residuals above are rebuilt exactly
         * as before. */
        lo = known_lo;
        hi = known_hi;
        dlo = known_dlo;
        dhi = known_dhi;
        rc = 1;
    } else if (cost_pc11 && ctx_mode == 4) {
        /* Cost the pc11 counterpart in the same walk
         * (v0.93): pair47 intervals are the single
         * costings' intervals with prefix 0, so adding
         * prefix back reproduces the ctx 4 interval
         * exactly and gives the ctx 7 interval the
         * pass-20 trial of this stream/candidate/lag
         * source would prove; the caller parks it in
         * the pitch cache under the pass-20 mode, so
         * pass 20 enters interval-first selection and
         * defers the gain search instead of redoing
         * it. The ctx 7 state aborts at w_max - 2
         * (pass-20 header is 2 bytes longer and its
         * bound never exceeds this one), as in the
         * plain v0.89 fusion. */
        size_t lo7 = 0, hi7 = 0;
        int dlo7 = 0, dhi7 = 0, rcb;
        rc = cost_pair47(x, n, depth, cand,
                         w_max - prefix,
                         w_max - prefix - 2, f, &done_flag,
                         &lo, &hi, &dlo, &dhi, &lo7, &hi7,
                         &dlo7, &dhi7, &rcb);
        lo += prefix;
        hi += prefix;
        if (rcb >= 0 && lo7 != 0) {
            st->lo7 = lo7 + prefix;
            st->hi7 = hi7 + prefix;
            st->dlo7 = dlo7;
            st->dhi7 = dhi7;
        }
    } else
        rc = cost_channel_adaptive(x, n, depth, cand,
                                   ctx_mode,
                                   w_max, prefix, f,
                                   &done_flag, NULL, NULL,
                                   &lo, &hi, &dlo, &dhi);
    if (rc <= 0) {
        /* rc == 0: proven ideal-length interval lies
         * above w_max. rc < 0 proves nothing. Keep
         * the interval when costing produced one
         * (full, or partial with hi huge from the
         * early abort) so the caller can cache it
         * (v0.82): a later trial whose bound is still
         * below lo then skips this whole costing. */
        if (rc == 0) {
            st->lb = lo > 0 && lo - 1 > w_max ? lo - 1
                                              : w_max;
            if (lo != 0) {
                st->lo = lo;
                st->hi = hi;
                st->dlo = dlo;
                st->dhi = dhi;
            }
        }
        if (prep == NULL) {
            free(e);
            free(f);
        }
        return 0;
    }
    st->lo = lo;
    st->hi = hi;
    st->dlo = dlo;
    st->dhi = dhi;
    st->prefix = prefix;
    st->nseg = nseg;
    memcpy(st->lags, lags, nseg * sizeof(int));
    memcpy(st->gains, gains, sizeof(gains));
    memcpy(st->seg3, seg3, sizeof(seg3));
    if (!copy_f) {
        /* The caller guarantees no later trial in this
         * channel reuses the prep slot (or prep is NULL
         * and ownership transfers), so the residuals can
         * be borrowed instead of copied. */
        st->f = f;
        st->f_owned = prep == NULL;
        if (prep == NULL)
            free(e);
        st->kind = 1;
        return 1;
    }
    st->f = (int64_t *)malloc(rn * sizeof(int64_t));
    st->f_owned = 1;
    if (st->f != NULL) {
        memcpy(st->f, f, rn * sizeof(int64_t));
        if (prep == NULL) {
            free(e);
            free(f);
        }
        st->kind = 1;
        return 1;
    }
    /* OOM copying the residuals: encode now, exactly as
     * the unsplit trial did, and keep the exact bytes. */
    st->bytes = (uint8_t *)malloc(w_max + 8);
    if (st->bytes == NULL) {
        if (prep == NULL) {
            free(e);
            free(f);
        }
        return 0;
    }
    st->f = f;
    st->f_owned = 0;
    w = pitch_trial_emit(st, x, n, st->bytes, w_max,
                         &st->delta);
    st->f = NULL;
    if (prep == NULL) {
        free(e);
        free(f);
    }
    if (w == 0) {
        free(st->bytes);
        st->bytes = NULL;
        st->lb = w_max; /* encode abort past the cap */
        return 0;
    }
    st->kind = 2;
    st->w = st->lo = st->hi = w;
    st->dlo = st->dhi = st->delta;
    return 2;
}

/* Encode phase for a costed trial. On a zero return
 * *lb_out is the proven bound w_max, as before. */
static size_t pitch_trial_encode(pitch_trial_state *st,
                                 const int32_t *x, size_t n,
                                 uint8_t *out, size_t w_max,
                                 int *delta_out,
                                 size_t *lb_out)
{
    size_t w = pitch_trial_emit(st, x, n, out, w_max,
                                delta_out);
    if (w == 0)
        *lb_out = w_max;
    return w;
}

/* The unsplit trial, for callers outside the
 * interval-first path: cost, then encode at once. */
static size_t pitch_trial_channel(const int32_t *x, size_t n,
                                  int depth, int waste,
                                  const adapt_cand *cand,
                                  size_t w_max, uint8_t *out,
                                  int *lags, int *lags_done,
                                  int taps3, int *delta_out,
                                  pitch_prep *prep,
                                  size_t *lb_out,
                                  size_t seg_len, int lag_max,
                                  int variant_byte,
                                  size_t *lo_out,
                                  size_t *hi_out,
                                  int *dlo_out, int *dhi_out,
                                  int fast, int ctx_mode)
{
    pitch_trial_state st;
    int kind = pitch_trial_cost(x, n, depth, waste, cand,
                                w_max, lags, lags_done,
                                taps3, prep, seg_len,
                                lag_max, variant_byte, 0,
                                0, 0, 0, 0, fast, ctx_mode,
                                0, &st);
    size_t w = 0;
    *lb_out = st.lb;
    *lo_out = st.lo;
    *hi_out = st.hi;
    *dlo_out = st.dlo;
    *dhi_out = st.dhi;
    if (kind == 2) {
        memcpy(out, st.bytes, st.w);
        *delta_out = st.delta;
        w = st.w;
    } else if (kind == 1) {
        w = pitch_trial_encode(&st, x, n, out, w_max,
                               delta_out, lb_out);
    }
    pitch_trial_state_clear(&st);
    return w;
}

/* Entropy mode 14 (payload v14, encode level 13):
 * segmented pitch-adaptive -- mode 11 segment predictors
 * (4096-sample segments) with the mode 13 3-tap pitch
 * filter on their residuals, one continuous mode 4
 * adaptive stream. Substream: u8 waste, one predictor
 * header per segment (as mode 11), per segment a pitch
 * header (as mode 13), then a mode 4 adaptive substream
 * whose predictor header repeats segment 0's predictor
 * (warmup is segment 0's order samples) coding the
 * pitch-filtered residuals. Exact-chosen per frame
 * against the level 12 result. */
/* *lb_out as in pitch_trial_channel. */
static size_t pitch_seg_trial_channel(const int32_t *x, size_t n,
                                      int depth, int waste,
                                      const seg_cands *seg,
                                      size_t w_max, uint8_t *out,
                                      int *delta_out,
                                      size_t *lb_out,
                                      size_t known_lo,
                                      size_t known_hi,
                                      int known_dlo,
                                      int known_dhi,
                                      size_t *lo_out,
                                      size_t *hi_out,
                                      int *dlo_out,
                                      int *dhi_out, int fast,
                                      int ctx_mode,
                                      int cost_pc11,
                                      size_t *lo7_out,
                                      size_t *hi7_out,
                                      int *dlo7_out,
                                      int *dhi7_out)
{
    size_t rn, nseg, s, i, prefix, pos;
    int order0 = seg->cand[0].order;
    int64_t *e, *f;
    int lags[64] = { 0 };
    int gains[64][3];
    int seg3[64];
    int any = 0, done_flag = 1;
    double tot_base = 0, tot_best = 0;
    size_t w;
    *lb_out = 0;
    *lo_out = *hi_out = 0;
    *dlo_out = *dhi_out = 0;
    *lo7_out = *hi7_out = 0;
    *dlo7_out = *dhi7_out = 0;
    if (seg->seg_len != PITCH_SEG || (size_t)order0 >= n ||
        n < 2048 || n > 262144 || w_max < 8) {
        if (w_max >= 8)
            *lb_out = (size_t)-1;
        return 0;
    }
    rn = n - (size_t)order0;
    nseg = (n + PITCH_SEG - 1) / PITCH_SEG;
    e = (int64_t *)malloc(rn * sizeof(int64_t));
    f = (int64_t *)malloc(rn * sizeof(int64_t));
    if (e == NULL || f == NULL) {
        free(e);
        free(f);
        return 0;
    }
    for (i = 0; i < rn; i++) {
        size_t idx = (size_t)order0 + i;
        const adapt_cand *sc = &seg->cand[idx >> 12];
        e[i] = (int64_t)x[idx] -
               predict_r(x, idx, sc->type, sc->coef, sc->order,
                         sc->shift, 1);
    }
    if (pitch_search_lags(e, rn, order0, n, lags,
                          PITCH_SEG, PITCH_LAG_MAX,
                          2048, 2, fast) != 0) {
        free(e);
        free(f);
        return 0; /* allocation failure: nothing proven */
    }
    for (s = 0; s < nseg; s++) {
        size_t rs = s * PITCH_SEG > (size_t)order0
                        ? s * PITCH_SEG - (size_t)order0 : 0;
        size_t re = (s + 1) * PITCH_SEG - (size_t)order0;
        int lag = lags[s], q0 = 0, best_q = 0, dq;
        double best_proxy = 0, base_proxy = 0;
        if (re > rn)
            re = rn;
        gains[s][0] = gains[s][1] = gains[s][2] = 0;
        seg3[s] = 0;
        if (fast)
            base_proxy =
                (double)pitch_base_proxy8(e, rs, re) / 8.0;
        else
            for (i = rs; i < re; i++)
                base_proxy += pitch_proxy(e[i]);
        tot_base += base_proxy;
        tot_best += base_proxy;
        if (lag <= 0) {
            for (i = rs; i < re; i++)
                f[i] = e[i];
            continue;
        }
        {
            double num = 0, den = 0;
#if AUDIO_HAVE_AVX2_RT
            if (!(fast && audio_cpu_avx512dq() &&
                  pitch_q0_avx512(e, rs, re, lag, &num,
                                  &den)))
#endif
            for (i = rs; i < re; i++) {
                if (i >= (size_t)lag) {
                    num += (double)e[i] * (double)e[i - lag];
                    den += (double)e[i - lag] *
                           (double)e[i - lag];
                }
            }
            if (den > 0) {
                double g = num / den * 32.0;
                q0 = g > 31.0 ? 31
                     : g < -31.0 ? -31
                     : (int)(g >= 0 ? g + 0.5 : g - 0.5);
            }
        }
        best_proxy = base_proxy;
        if (fast) {
            uint64_t best8 =
                (uint64_t)(best_proxy * 8.0 + 0.5);
            for (dq = -2; dq <= 12; dq += dq < 2 ? 1 : 2) {
                int q = q0 + dq;
                uint64_t proxy8;
                if (q == 0 || q < -31 || q > 31)
                    continue;
                proxy8 = pitch_gain_walk8(e, f, rs, re, lag,
                                          q, best8);
                if (proxy8 < best8) {
                    best8 = proxy8;
                    best_proxy = (double)best8 / 8.0;
                    best_q = q;
                }
            }
        } else
        for (dq = -2; dq <= 12; dq += dq < 2 ? 1 : 2) {
            int q = q0 + dq;
            double proxy = 0;
            if (q == 0 || q < -31 || q > 31)
                continue;
            for (i = rs; i < re; i++) {
                int64_t fv = e[i];
                if (i >= (size_t)lag)
                    fv -= floor_shift((int64_t)q *
                                      f[i - (size_t)lag], 5);
                f[i] = fv;
                proxy += pitch_proxy(fv);
                if (proxy >= best_proxy)
                    break;
            }
            if (proxy < best_proxy) {
                best_proxy = proxy;
                best_q = q;
            }
        }
        if (lag >= 2) {
            double m[3][4];
            int q3[3] = { 0, 0, 0 }, a, b, ok3 = 1;
            double proxy3 = 0;
            size_t is = rs > (size_t)lag ? rs
                                         : (size_t)lag + 1;
#if AUDIO_HAVE_AVX2_RT
            if (!(fast && audio_cpu_avx512dq() &&
                  pitch_ls_avx512(e, is, re, lag, m)))
#endif
            {
            for (a = 0; a < 3; a++)
                for (b = 0; b < 4; b++)
                    m[a][b] = 0;
            for (i = is; i < re; i++) {
                double v[3];
                v[0] = (double)e[i - (size_t)lag + 1];
                v[1] = (double)e[i - (size_t)lag];
                v[2] = (double)e[i - (size_t)lag - 1];
                for (a = 0; a < 3; a++) {
                    for (b = 0; b < 3; b++)
                        m[a][b] += v[a] * v[b];
                    m[a][3] += v[a] * (double)e[i];
                }
            }
            }
            for (a = 0; a < 3 && ok3; a++) {
                int piv = a;
                for (b = a + 1; b < 3; b++)
                    if (fabs(m[b][a]) > fabs(m[piv][a]))
                        piv = b;
                if (fabs(m[piv][a]) <= 0)
                    ok3 = 0;
                else {
                    if (piv != a)
                        for (b = a; b < 4; b++) {
                            double t = m[a][b];
                            m[a][b] = m[piv][b];
                            m[piv][b] = t;
                        }
                    for (b = a + 1; b < 3; b++) {
                        double fct = m[b][a] / m[a][a];
                        int cc;
                        for (cc = a; cc < 4; cc++)
                            m[b][cc] -= fct * m[a][cc];
                    }
                }
            }
            if (ok3) {
                double sol[3];
                int sumabs = 0;
                for (a = 2; a >= 0; a--) {
                    double acc = m[a][3];
                    for (b = a + 1; b < 3; b++)
                        acc -= m[a][b] * sol[b];
                    sol[a] = acc / m[a][a];
                }
                for (a = 0; a < 3; a++)
                    if (!isfinite(sol[a]))
                        ok3 = 0;
                for (a = 0; a < 3 && ok3; a++) {
                    double g = sol[a] * 32.0;
                    q3[a] = g > 31.0 ? 31
                            : g < -31.0 ? -31
                            : (int)(g >= 0 ? g + 0.5
                                           : g - 0.5);
                    sumabs += q3[a] < 0 ? -q3[a] : q3[a];
                }
                if (sumabs > 31) {
                    int sa = sumabs;
                    sumabs = 0;
                    for (a = 0; a < 3; a++) {
                        double g = (double)q3[a] * 31.0 /
                                   (double)sa;
                        q3[a] = (int)(g >= 0 ? g + 0.5
                                             : g - 0.5);
                        sumabs += q3[a] < 0 ? -q3[a]
                                            : q3[a];
                    }
                    while (sumabs > 31) {
                        int big = 0;
                        for (a = 1; a < 3; a++)
                            if ((q3[a] < 0 ? -q3[a]
                                           : q3[a]) >
                                (q3[big] < 0 ? -q3[big]
                                             : q3[big]))
                                big = a;
                        q3[big] += q3[big] > 0 ? -1 : 1;
                        sumabs--;
                    }
                }
                if (q3[0] == 0 && q3[1] == 0 && q3[2] == 0)
                    ok3 = 0;
            }
            if (ok3) {
                if (fast) {
                    proxy3 = (double)pitch_proxy3_walk8(
                                 e, f, rs, re, lag, q3,
                                 (uint64_t)(base_proxy * 8.0 +
                                            0.5)) /
                             8.0;
                } else
                for (i = rs; i < re; i++) {
                    int64_t fv = e[i];
                    if (i > (size_t)lag)
                        fv -= floor_shift(
                            (int64_t)q3[0] *
                                f[i - (size_t)lag + 1] +
                            (int64_t)q3[1] *
                                f[i - (size_t)lag] +
                            (int64_t)q3[2] *
                                f[i - (size_t)lag - 1], 5);
                    f[i] = fv;
                    proxy3 += pitch_proxy(fv);
                    if (proxy3 >= base_proxy)
                        break;
                }
                if ((best_q != 0 &&
                     best_proxy + 32.0 < base_proxy)
                        ? proxy3 + 16.0 < best_proxy
                        : proxy3 + 48.0 < base_proxy) {
                    tot_best -= base_proxy - proxy3;
                    gains[s][0] = q3[0];
                    gains[s][1] = q3[1];
                    gains[s][2] = q3[2];
                    seg3[s] = 1;
                    any = 1;
                    continue;
                }
            }
        }
        if (best_q != 0 && best_proxy + 32.0 < base_proxy) {
            tot_best -= base_proxy - best_proxy;
            gains[s][1] = best_q;
            any = 1;
            for (i = rs; i < re; i++) {
                int64_t fv = e[i];
                if (i >= (size_t)lag)
                    fv -= floor_shift((int64_t)best_q *
                                      f[i - (size_t)lag], 5);
                f[i] = fv;
            }
        } else {
            for (i = rs; i < re; i++)
                f[i] = e[i];
        }
    }
    if (!any || tot_best > tot_base * 0.9985) {
        *lb_out = (size_t)-1; /* never emits, see above */
        if (cost_pc11) {
            /* The lag/gain search is context-free, so
             * the pc11 (pass-20) trial of this stream
             * never emits either (v0.94 parking). */
            *lo7_out = *hi7_out = (size_t)-1 / 4;
            *dlo7_out = 0;
            *dhi7_out = 4;
        }
        free(e);
        free(f);
        return 0;
    }
    prefix = 1;
    for (s = 0; s < nseg; s++) {
        const adapt_cand *sc = &seg->cand[s];
        int have = gains[s][0] || gains[s][1] || gains[s][2];
        uint32_t v = !have ? 0
                     : (uint32_t)(2 * lags[s] + seg3[s]);
        prefix += 1 + (sc->type == 4
                           ? 1 + 2 * (size_t)sc->order
                           : sc->type == 6
                                 ? 2 + 2 * (size_t)sc->order
                                 : 0);
        prefix += uvarint_len(v) +
                  (have ? (seg3[s] ? 3 : 1) : 0);
    }
    if (prefix + 3 > w_max) {
        /* Proven lo, unknown hi (see pitch_trial_cost). */
        *lo_out = prefix + 3;
        *hi_out = (size_t)-1 / 4;
        *dlo_out = 0;
        *dhi_out = 4;
        if (cost_pc11) {
            *lo7_out = prefix + 3;
            *hi7_out = (size_t)-1 / 4;
            *dlo7_out = 0;
            *dhi7_out = 4;
        }
        *lb_out = prefix + 2 > w_max ? prefix + 2 : w_max;
        free(e);
        free(f);
        return 0;
    }
    if (known_lo != 0 && known_lo <= w_max) {
        /* Interval proven by an earlier trial of this
         * stream/variant (v0.82), full or partial:
         * the costing pass only reads the filtered
         * residuals and the encode below exact-checks
         * against w_max, so skip it; residuals/gains
         * above are rebuilt exactly as before. */
        *lo_out = known_lo;
        *hi_out = known_hi;
        *dlo_out = known_dlo;
        *dhi_out = known_dhi;
    } else {
        /* Ideal-length interval first, as in
         * pitch_trial_channel: a trial whose proven
         * interval lies above w_max skips the
         * arithmetic encode entirely (the interval is
         * about a byte wide, so this is nearly always
         * decisive for a losing trial). The interval
         * is returned even on that zero return so the
         * caller can cache it (v0.82). */
        size_t lo = 0, hi = 0;
        int dlo = 0, dhi = 0, rc;
        if (cost_pc11 && ctx_mode == 4) {
            /* Cost the pc11 counterpart in the same
             * walk (v0.94, as pitch_trial_cost v0.93):
             * pair47 intervals are the single costings'
             * with prefix 0, so adding prefix back
             * reproduces the ctx 4 interval exactly and
             * gives the ctx 7 interval the pass-20
             * mode-14 trial of this stream would prove;
             * the caller parks it so pass 20 can skip
             * the lag/gain search when it cannot win,
             * or skip its costing walk when it can.
             * The ctx 7 state aborts at w_max - 2
             * (pass-20 header is 2 bytes longer and its
             * bound never exceeds this one). */
            size_t lo7 = 0, hi7 = 0;
            int dlo7 = 0, dhi7 = 0, rcb;
            rc = cost_pair47(x, n, depth, &seg->cand[0],
                             w_max - prefix,
                             w_max - prefix - 2, f,
                             &done_flag, &lo, &hi, &dlo,
                             &dhi, &lo7, &hi7, &dlo7,
                             &dhi7, &rcb);
            lo += prefix;
            hi += prefix;
            if (rcb >= 0 && lo7 != 0) {
                *lo7_out = lo7 + prefix;
                *hi7_out = hi7 + prefix;
                *dlo7_out = dlo7;
                *dhi7_out = dhi7;
            }
        } else
            rc = cost_channel_adaptive(
                x, n, depth, &seg->cand[0], ctx_mode,
                w_max, prefix, f, &done_flag, NULL, NULL,
                &lo, &hi, &dlo, &dhi);
        if (lo != 0) {
            *lo_out = lo;
            *hi_out = hi;
            *dlo_out = dlo;
            *dhi_out = dhi;
        }
        if (rc <= 0) {
            if (rc == 0)
                *lb_out = lo > 0 && lo - 1 > w_max
                              ? lo - 1 : w_max;
            free(e);
            free(f);
            return 0;
        }
    }
    out[0] = (uint8_t)waste;
    pos = 1;
    for (s = 0; s < nseg; s++) {
        const adapt_cand *sc = &seg->cand[s];
        int j;
        out[pos++] = (uint8_t)sc->type;
        if (sc->type == 4) {
            out[pos++] = (uint8_t)((sc->order - 1) |
                                   ((sc->shift - 8) << 5));
        } else if (sc->type == 6) {
            out[pos++] = (uint8_t)(sc->order - 1);
            out[pos++] = (uint8_t)sc->shift;
        }
        if (sc->type == 4 || sc->type == 6)
            for (j = 0; j < sc->order; j++) {
                uint16_t u = (uint16_t)sc->coef[j];
                out[pos++] = (uint8_t)u;
                out[pos++] = (uint8_t)(u >> 8);
            }
    }
    for (s = 0; s < nseg; s++) {
        int have = gains[s][0] || gains[s][1] || gains[s][2];
        uint32_t v = !have ? 0
                     : (uint32_t)(2 * lags[s] + seg3[s]);
        pos += write_uvarint(out + pos, v);
        if (have) {
            if (seg3[s]) {
                out[pos++] = (uint8_t)(int8_t)gains[s][0];
                out[pos++] = (uint8_t)(int8_t)gains[s][1];
                out[pos++] = (uint8_t)(int8_t)gains[s][2];
            } else {
                out[pos++] = (uint8_t)(int8_t)gains[s][1];
            }
        }
    }
    w = encode_channel_adaptive(x, n, depth, &seg->cand[0],
                                out + prefix, w_max + 4 - prefix,
                                ctx_mode, w_max - prefix, f,
                                &done_flag,
                                NULL, NULL, delta_out);
    free(e);
    free(f);
    if (w == 0)
        *lb_out = w_max; /* encode abort past the cap */
    return w ? prefix + w : 0;
}

#if AUDIO_HAVE_AVX2_RT
/* AVX2/FMA form of cand_proxy_lim for LPC candidates
 * (v0.97, encode speed only): the sampled prediction
 * sum_j coef[j] * x[t-1-j] is an exact integer in
 * double (as in lpc_hist_avx2), so the reversed-
 * coefficient dot product below -- any accumulation
 * order -- gives the identical sum, residual, score
 * and limit-abort point as the scalar predict_r loop.
 * ZVX_V097_CANDPROXY=0 restores the scalar loop. */
static __attribute__((target("avx2,fma"))) double
cand_proxy_lim_avx2(const int32_t *x, size_t n,
                    const adapt_cand *cd, int depth,
                    double limit)
{
    size_t step = n > 8192 ? 8 : 4;
    size_t t;
    double score = 0;
    double overhead = (2.0 * cd->order + 4 +
                       (double)cd->order * depth / 8.0) *
                      8.0 / (double)step;
    double rcd[AUDIO_MAX_ORDER4];
    int since_check = 0, k;
    for (k = 0; k < cd->order; k++)
        rcd[k] = (double)cd->coef[cd->order - 1 - k];
    for (t = (size_t)cd->order; t < n; t += step) {
        const int32_t *xp = x + t - (size_t)cd->order;
        __m256d acc = _mm256_setzero_pd();
        double sum;
        int64_t r;
        uint64_t m;
        for (k = 0; k + 4 <= cd->order; k += 4)
            acc = _mm256_fmadd_pd(
                _mm256_loadu_pd(rcd + k),
                _mm256_cvtepi32_pd(_mm_loadu_si128(
                    (const __m128i *)(xp + k))),
                acc);
        {
            __m128d lo = _mm256_castpd256_pd128(acc);
            __m128d hi = _mm256_extractf128_pd(acc, 1);
            __m128d pair = _mm_add_pd(lo, hi);
            sum = _mm_cvtsd_f64(pair) +
                  _mm_cvtsd_f64(_mm_shuffle_pd(pair, pair, 1));
        }
        for (; k < cd->order; k++)
            sum += rcd[k] * (double)xp[k];
        r = (int64_t)x[t] -
            floor_shift((int64_t)sum +
                            (cd->shift > 0
                                 ? (1ll << (cd->shift - 1))
                                 : 0),
                        cd->shift);
        m = r > 0 ? (uint64_t)r : (uint64_t)(-r);
        if (m) {
            int bl = bitlen64(m);
            score += bl + (double)(m >> (bl > 3 ? bl - 3 : 0)) / 8.0;
        } else {
            score += 0.5;
        }
        if (++since_check == 64) {
            since_check = 0;
            if (score + overhead > limit)
                return limit + 1.0;
        }
    }
    score += overhead;
    return score;
}
/* AVX-512 form of cand_proxy_lim_avx2 (v0.104, encode
 * speed only): eight doubles per FMA instead of four.
 * The sampled prediction sum is an exact integer in
 * double (see cand_proxy_lim_avx2), so the wider
 * accumulation order gives the identical sum, residual,
 * score and limit-abort point. Runtime-gated on
 * AVX-512F+DQ+FMA (audio_cpu_avx512dq); other CPUs run
 * the AVX2 form. ZVX_V104_CANDPROXY512=0 disables it
 * (A/B toggle). */
static __attribute__((target("avx512f,fma"))) double
cand_proxy_lim_avx512(const int32_t *x, size_t n,
                      const adapt_cand *cd, int depth,
                      double limit)
{
    size_t step = n > 8192 ? 8 : 4;
    size_t t;
    double score = 0;
    double overhead = (2.0 * cd->order + 4 +
                       (double)cd->order * depth / 8.0) *
                      8.0 / (double)step;
    double rcd[AUDIO_MAX_ORDER4];
    int since_check = 0, k;
    for (k = 0; k < cd->order; k++)
        rcd[k] = (double)cd->coef[cd->order - 1 - k];
    for (t = (size_t)cd->order; t < n; t += step) {
        const int32_t *xp = x + t - (size_t)cd->order;
        __m512d acc = _mm512_setzero_pd();
        double sum;
        int64_t r;
        uint64_t m;
        for (k = 0; k + 8 <= cd->order; k += 8)
            acc = _mm512_fmadd_pd(
                _mm512_loadu_pd(rcd + k),
                _mm512_cvtepi32_pd(_mm256_loadu_si256(
                    (const __m256i *)(xp + k))),
                acc);
        {
            __m256d lo = _mm512_castpd512_pd256(acc);
            __m256d hi = _mm512_extractf64x4_pd(acc, 1);
            __m256d pair = _mm256_add_pd(lo, hi);
            __m128d plo = _mm256_castpd256_pd128(pair);
            __m128d phi = _mm256_extractf128_pd(pair, 1);
            __m128d ps = _mm_add_pd(plo, phi);
            sum = _mm_cvtsd_f64(ps) +
                  _mm_cvtsd_f64(_mm_shuffle_pd(ps, ps, 1));
        }
        for (; k < cd->order; k++)
            sum += rcd[k] * (double)xp[k];
        r = (int64_t)x[t] -
            floor_shift((int64_t)sum +
                            (cd->shift > 0
                                 ? (1ll << (cd->shift - 1))
                                 : 0),
                        cd->shift);
        m = r > 0 ? (uint64_t)r : (uint64_t)(-r);
        if (m) {
            int bl = bitlen64(m);
            score += bl + (double)(m >> (bl > 3 ? bl - 3 : 0)) / 8.0;
        } else {
            score += 0.5;
        }
        if (++since_check == 64) {
            since_check = 0;
            if (score + overhead > limit)
                return limit + 1.0;
        }
    }
    score += overhead;
    return score;
}
#endif

static double cand_proxy_lim(const int32_t *x, size_t n,
                             const adapt_cand *cd, int depth,
                             double limit)
{
#if AUDIO_HAVE_AVX2_RT
    if ((cd->type == 4 || cd->type == 6) && cd->order >= 8 &&
        audio_cpu_avx2_fma()) {
        static _Thread_local int tog = -1;
        if (tog < 0) {
            const char *e = getenv("ZVX_V097_CANDPROXY");
            tog = !(e != NULL && e[0] == '0');
        }
        if (tog) {
            static _Thread_local int tog512 = -1;
            if (tog512 < 0) {
                const char *e =
                    getenv("ZVX_V104_CANDPROXY512");
                tog512 = !(e != NULL && e[0] == '0');
            }
            if (tog512 && audio_cpu_avx512dq())
                return cand_proxy_lim_avx512(x, n, cd, depth,
                                             limit);
            return cand_proxy_lim_avx2(x, n, cd, depth, limit);
        }
    }
#endif
    size_t step = n > 8192 ? 8 : 4;
    size_t t;
    double score = 0;
    double overhead = (2.0 * cd->order + 4 +
                       (double)cd->order * depth / 8.0) *
                      8.0 / (double)step;
    int since_check = 0;
    for (t = (size_t)cd->order; t < n; t += step) {
        int64_t r = (int64_t)x[t] -
                    predict_r(x, t, cd->type == 6 ? 4 : cd->type,
                              cd->coef, cd->order, cd->shift, 1);
        uint64_t m = r > 0 ? (uint64_t)r : (uint64_t)(-r);
        /* approx bits: bitlen + fractional top bits */
        if (m) {
            int bl = bitlen64(m);
            score += bl + (double)(m >> (bl > 3 ? bl - 3 : 0)) / 8.0;
        } else {
            score += 0.5;
        }
        if (++since_check == 64) {
            since_check = 0;
            if (score + overhead > limit)
                return limit + 1.0;
        }
    }
    score += overhead;
    return score;
}

static double cand_proxy(const int32_t *x, size_t n,
                         const adapt_cand *cd, int depth)
{
    return cand_proxy_lim(x, n, cd, depth, 1e100);
}

static void gen_extra_candidates(const int32_t *x, size_t n,
                                 int depth,
                                 const adapt_cand *best_std,
                                 const double *hann_win,
                                 const double *hann_r,
                                 int extra_max, int expanded,
                                 extra_cands *out)
{
    /* Level 21 (expanded) widens the analysis pool
     * the extra candidates are selected from: orders
     * 12/20/40/56 join 16/24/32/48/64, every order
     * gets shifts 12/13/14 (only order 32 had all
     * three), and a Blackman window joins Hann /
     * rectangular / Welch. The number trialled and
     * the 1.01 proxy gate are unchanged (four, as at
     * level 20), so a better-ranked analysis can
     * displace a level-20 candidate from the list;
     * every trial is exact-chosen, but as at level
     * 20 no-regress is empirical, not proven by
     * construction (displacement plus trial-cache
     * occupancy). The payload format is unchanged,
     * so container v45 and every earlier decoder are
     * unaffected. With expanded = 0 the pool,
     * scoring and selection are exactly the earlier
     * ones, so levels 0-20 are byte-identical. */
    static const int orders5[] = { 16, 24, 32, 48, 64 };
    static const int orders9[] = { 12, 16, 20, 24, 32,
                                   40, 48, 56, 64 };
    const int *orders = expanded ? orders9 : orders5;
    const int norders = expanded ? 9 : 5;
    double *xw;
    adapt_cand pool[108];
    double score[108];
    int npool = 0, wt, oi, i, j;
    double best_score;
    out->n = 0;
    out->done = 1;
    if (n < 1024)
        return;
    xw = (double *)malloc(n * sizeof(double));
    if (xw == NULL)
        return;
    for (wt = 0; wt < (expanded ? 4 : 3); wt++) {
        double r[65], a[64], ap[64], err;
        double coefs[9][64];
        int valid[9] = { 0 };
        size_t t;
        if (wt == 0 && hann_r != NULL) {
            /* Autocorrelation reused from costing: lags
             * accumulated in the same ascending-t order
             * over the same Hann-windowed signal, so every
             * r[i] is bit-identical. */
            memcpy(r, hann_r, 65 * sizeof(double));
            goto have_r;
        }
        /* Per-window loops; every xw[t] value is exactly the
         * one the combined loop computed (rectangular is
         * x * 1.0, Hann/Welch use the same expressions). */
        if (wt == 0 && hann_win != NULL) {
            for (t = 0; t < n; t++)
                xw[t] = (double)x[t] * hann_win[t];
        } else if (wt == 1) {
            for (t = 0; t < n; t++)
                xw[t] = (double)x[t];
        } else {
            for (t = 0; t < n; t++) {
                double ph = (double)t / (double)(n - 1);
                double w = wt == 0
                               ? 0.5 - 0.5 * cos(6.283185307179586 * ph)
                           : wt == 3
                               ? 0.42 -
                                     0.5 * cos(6.283185307179586 * ph) +
                                     0.08 * cos(12.566370614359172 * ph)
                               : 1.0 - (2 * ph - 1) * (2 * ph - 1);
                xw[t] = (double)x[t] * w;
            }
        }
        for (i = 0; i <= 64; i++)
            r[i] = 0;
        /* Each r[i] accumulates in ascending t exactly as
         * before; splitting at t = 64 only fixes the inner
         * trip count. */
        for (t = 0; t < n && t < 64; t++) {
            double xt = xw[t];
            for (i = 0; i <= (int)t; i++)
                r[i] += xt * xw[t - (size_t)i];
        }
        for (; t < n; t++) {
            double xt = xw[t];
            for (i = 0; i <= 64; i++)
                r[i] += xt * xw[t - (size_t)i];
        }
    have_r:
        if (r[0] == 0)
            continue;
        err = r[0];
        for (i = 0; i < 64; i++) {
            double acc = r[i + 1], lambda;
            for (j = 0; j < i; j++)
                acc -= a[j] * r[i - j];
            lambda = acc / err;
            ap[i] = lambda;
            for (j = 0; j < i; j++)
                ap[j] = a[j] - lambda * a[i - 1 - j];
            memcpy(a, ap, (size_t)(i + 1) * sizeof(double));
            for (oi = 0; oi < norders; oi++)
                if (orders[oi] == i + 1) {
                    memcpy(coefs[oi], a,
                           (size_t)(i + 1) * sizeof(double));
                    valid[oi] = 1;
                }
            err *= 1.0 - lambda * lambda;
            if (err <= 0)
                break;
        }
        for (oi = 0; oi < norders; oi++) {
            int order = orders[oi];
            int shifts[3] = { 13, 12, 14 };
            int ns = expanded || order == 32 ? 3 : 1;
            int si;
            if (!valid[oi] || (size_t)order >= n)
                continue;
            for (si = 0; si < ns; si++) {
                adapt_cand *cd;
                int okq = 1;
                if (npool >= 108)
                    break;
                cd = &pool[npool];
                memset(cd, 0, sizeof(*cd));
                cd->type = order > 32 ? 6 : 4;
                cd->order = order;
                cd->shift = shifts[si];
                for (j = 0; j < order; j++) {
                    double q = coefs[oi][j] * (double)(1 << cd->shift);
                    long v = q >= 0 ? (long)(q + 0.5)
                                    : -(long)(-q + 0.5);
                    if (v < -32768 || v > 32767) {
                        okq = 0;
                        break;
                    }
                    cd->coef[j] = (int16_t)v;
                }
                if (!okq)
                    continue;
                npool++;
            }
        }
    }
    free(xw);
    if (npool == 0 || best_std == NULL)
        return;
    best_score = cand_proxy(x, n, best_std, depth);
    /* Score the pool with a provable selection bound: a
     * candidate is selected only if its score is at most
     * 1.01 * best_score and among the extra_max smallest,
     * so once extra_max exact scores are known any
     * candidate whose partial proxy already exceeds
     * min(gate, extra_max-th best) cannot be selected
     * (extra_max strictly smaller scores exist, or the
     * gate fails) and its scan aborts. Larger orders are
     * scored first only to tighten the bound sooner;
     * scores and selection are unchanged. Level 20
     * (extra_max 4) trials one more candidate than
     * level 19 (extra_max 3) at the same 1.01 gate: the
     * proxy ranking is imperfect, and the 4th candidate
     * occasionally wins the finished trial (v0.92 scout:
     * suite -169 B at pool 4; pool 5 measured the same
     * 6-frame gain at ~1.30x encode vs ~1.12x for pool
     * 4, so the 5th candidate is not trialled). The
     * widened list is a superset of the level-19 list
     * in the same order (same proxy scores, same gate,
     * one more slot) and every trial is exact-chosen;
     * unlike appended-trial levels this does not by
     * itself prove no frame regresses, because the
     * extra trials change trial-cache occupancy and
     * pitch lag-establishment order, which can lose a
     * level-19 winner (observed: music_mix16 frame 25,
     * +1 B at the old cache caps). Level 20 therefore
     * also doubles the trial-cache caps (see
     * adapt_cache_cap), after which no suite or
     * differential frame regressed. The payload format
     * is unchanged, so container v45 and every earlier
     * decoder are unaffected. */
    {
        int idx[108], a, b, n_exact = 0;
        double top[ADAPT_EXTRA_MAX];
        double gate = best_score * 1.01;
        for (a = 0; a < npool; a++)
            idx[a] = a;
        for (a = 1; a < npool; a++) {
            int v = idx[a];
            for (b = a - 1;
                 b >= 0 && pool[idx[b]].order < pool[v].order;
                 b--)
                idx[b + 1] = idx[b];
            idx[b + 1] = v;
        }
        for (a = 0; a < npool; a++) {
            int pi = idx[a];
            double limit = gate;
            double sc;
            if (n_exact >= extra_max &&
                top[extra_max - 1] < limit)
                limit = top[extra_max - 1];
            sc = cand_proxy_lim(x, n, &pool[pi], depth, limit);
            score[pi] = sc;
            if (sc <= limit) {
                /* Insert into the extra_max smallest exact
                 * scores seen so far. */
                int pos = n_exact < extra_max
                              ? n_exact++
                              : extra_max - 1;
                while (pos > 0 && top[pos - 1] > sc) {
                    top[pos] = top[pos - 1];
                    pos--;
                }
                top[pos] = sc;
            }
        }
    }
    /* Select up to extra_max best by proxy, gated
     * against the best standard candidate. */
    for (i = 0; i < extra_max; i++) {
        int bi = -1;
        for (j = 0; j < npool; j++)
            if (score[j] > 0 && (bi < 0 || score[j] < score[bi]))
                bi = j;
        if (bi < 0 || score[bi] > best_score * 1.01)
            break;
        out->cand[out->n++] = pool[bi];
        score[bi] = -1;
    }
}

/* Weighted-coupling gain proxy scan (v0.79, encode speed
 * only; the chosen gain is exactly the v0.78 one).
 * proxy(a) = sum_{i=1}^{n-1} f(r_i) with
 * r_i = doth[i] - (t_i - t_{i-1}),
 * t_i = floor(a * base[i] / 2^gshift), doth the first
 * difference of the other channel, and f(0) = 4,
 * f(r) = 8 * bitlen(|r|) + (|r| >> max(bitlen-3, 0)).
 * Writing a = a1 * 2^gshift + a0 with 0 <= a0 < 2^gshift
 * gives t_i = a1 * base[i] + ((a0 * base[i]) >> gshift)
 * (arithmetic shift), all in int32: |base| <= 2^23
 * (16/24-bit samples), a0 <= 127, |a1| <= 2.
 * The scan aborts once the partial sum plus the minimum
 * possible remainder (4 per remaining term) proves the
 * gain cannot replace the incumbent (best, besta) under
 * the smallest-a tie rule; *lb_out then holds that
 * proven lower bound on proxy(a). */
static uint64_t wa_proxy_block_scalar(const int32_t *base,
                                      const int32_t *doth,
                                      size_t start, size_t end,
                                      int a1, int a0, int gshift)
{
    uint64_t proxy = 0;
    size_t i;
    int32_t tprev = a1 * base[start - 1] +
                    ((a0 * base[start - 1]) >> gshift);
    for (i = start; i < end; i++) {
        int32_t t = a1 * base[i] + ((a0 * base[i]) >> gshift);
        int32_t r = doth[i] - (t - tprev);
        uint32_t m = r > 0 ? (uint32_t)r : (uint32_t)(-r);
        tprev = t;
        if (m == 0) {
            proxy += 4;
        } else {
            int bl = bitlen64(m);
            proxy += (uint64_t)(8 * bl) +
                     (m >> (bl > 3 ? bl - 3 : 0));
        }
    }
    return proxy;
}

static uint64_t wa_proxy_scan_scalar(const int32_t *base,
                                     const int32_t *doth,
                                     size_t n, int a, int gshift,
                                     uint64_t best, int besta,
                                     int *aborted,
                                     uint64_t *lb_out)
{
    int a1 = a >= 0 ? a >> gshift
                    : -((-a + (1 << gshift) - 1) >> gshift);
    int a0 = a - a1 * (1 << gshift);
    uint64_t proxy = 0;
    size_t i = 1;
    *aborted = 0;
    while (i < n) {
        size_t end = i + 256 < n ? i + 256 : n;
        proxy += wa_proxy_block_scalar(base, doth, i, end,
                                       a1, a0, gshift);
        i = end;
        if (i < n && best != (uint64_t)-1) {
            uint64_t floor_sum = proxy + 4 * (uint64_t)(n - i);
            if (a > besta ? floor_sum >= best
                          : floor_sum > best) {
                *aborted = 1;
                *lb_out = floor_sum;
                return proxy;
            }
        }
    }
    return proxy;
}

#if AUDIO_HAVE_AVX2_RT
/* AVX-512 forms of the weighted-coupling proxy scans
 * below (v0.104, encode speed only): sixteen int32
 * lanes instead of eight, identical integer terms, so
 * proxy values, abort lower bounds and tap selection
 * are unchanged. Runtime-gated on AVX-512F; other CPUs
 * run the AVX2 forms. ZVX_V104_WAPROXY512=0 disables
 * them (A/B toggle). */
static int v104_waproxy512(void)
{
    static _Thread_local int tog = -1;
    if (tog < 0) {
        const char *e = getenv("ZVX_V104_WAPROXY512");
        tog = !(e != NULL && e[0] == '0');
    }
    return tog;
}
/* AVX2 form of the scan above: identical integer terms.
 * bitlen(m) for m >= 1 comes from the float exponent
 * (bl = exponent - 126); conversion rounding can push
 * m just below a power of two up to that power, which
 * the pow2 comparison detects and corrects. m == 0
 * blends in the term 4. */
static __attribute__((target("avx2"))) uint64_t
wa_proxy_scan_avx2(const int32_t *base, const int32_t *doth,
                   size_t n, int a, int gshift, uint64_t best,
                   int besta, int *aborted, uint64_t *lb_out)
{
    int a1 = a >= 0 ? a >> gshift
                    : -((-a + (1 << gshift) - 1) >> gshift);
    int a0 = a - a1 * (1 << gshift);
    const __m256i va0 = _mm256_set1_epi32(a0);
    const __m256i va1 = _mm256_set1_epi32(a1);
    const __m256i vzero = _mm256_setzero_si256();
    const __m256i vone = _mm256_set1_epi32(1);
    const __m256i vthree = _mm256_set1_epi32(3);
    const __m256i vfour = _mm256_set1_epi32(4);
    uint64_t proxy = 0;
    size_t i = 1;
    *aborted = 0;
    while (i < n) {
        size_t end = i + 256 < n ? i + 256 : n;
        __m256i sum = vzero;
        size_t j = i;
        for (; j + 8 <= end; j += 8) {
            __m256i b = _mm256_loadu_si256(
                (const __m256i *)(base + j));
            __m256i bp = _mm256_loadu_si256(
                (const __m256i *)(base + j - 1));
            __m256i d = _mm256_loadu_si256(
                (const __m256i *)(doth + j));
            __m256i t = _mm256_add_epi32(
                _mm256_mullo_epi32(va1, b),
                gshift == 5
                    ? _mm256_srai_epi32(
                          _mm256_mullo_epi32(va0, b), 5)
                    : _mm256_srai_epi32(
                          _mm256_mullo_epi32(va0, b), 7));
            __m256i tp = _mm256_add_epi32(
                _mm256_mullo_epi32(va1, bp),
                gshift == 5
                    ? _mm256_srai_epi32(
                          _mm256_mullo_epi32(va0, bp), 5)
                    : _mm256_srai_epi32(
                          _mm256_mullo_epi32(va0, bp), 7));
            __m256i r = _mm256_sub_epi32(
                d, _mm256_sub_epi32(t, tp));
            __m256i m = _mm256_abs_epi32(r);
            __m256i e = _mm256_and_si256(
                _mm256_srli_epi32(
                    _mm256_castps_si256(
                        _mm256_cvtepi32_ps(m)),
                    23),
                _mm256_set1_epi32(255));
            __m256i bl = _mm256_sub_epi32(
                e, _mm256_set1_epi32(126));
            __m256i pow2 = _mm256_sllv_epi32(
                vone, _mm256_sub_epi32(bl, vone));
            bl = _mm256_sub_epi32(
                bl, _mm256_and_si256(
                        _mm256_cmpgt_epi32(pow2, m), vone));
            __m256i sh = _mm256_max_epi32(
                _mm256_sub_epi32(bl, vthree), vzero);
            __m256i term = _mm256_add_epi32(
                _mm256_slli_epi32(bl, 3),
                _mm256_srlv_epi32(m, sh));
            term = _mm256_blendv_epi8(
                term, vfour, _mm256_cmpeq_epi32(m, vzero));
            sum = _mm256_add_epi32(sum, term);
        }
        {
            int32_t lanes[8];
            int k;
            _mm256_storeu_si256((__m256i *)lanes, sum);
            for (k = 0; k < 8; k++)
                proxy += (uint32_t)lanes[k];
        }
        if (j < end)
            proxy += wa_proxy_block_scalar(base, doth, j, end,
                                           a1, a0, gshift);
        i = end;
        if (i < n && best != (uint64_t)-1) {
            uint64_t floor_sum = proxy + 4 * (uint64_t)(n - i);
            if (a > besta ? floor_sum >= best
                          : floor_sum > best) {
                *aborted = 1;
                *lb_out = floor_sum;
                return proxy;
            }
        }
    }
    return proxy;
}

static __attribute__((target("avx512f"))) uint64_t
wa_proxy_scan_avx512(const int32_t *base, const int32_t *doth,
                     size_t n, int a, int gshift, uint64_t best,
                     int besta, int *aborted, uint64_t *lb_out)
{
    int a1 = a >= 0 ? a >> gshift
                    : -((-a + (1 << gshift) - 1) >> gshift);
    int a0 = a - a1 * (1 << gshift);
    const __m512i va0 = _mm512_set1_epi32(a0);
    const __m512i va1 = _mm512_set1_epi32(a1);
    const __m512i vzero = _mm512_setzero_si512();
    const __m512i vone = _mm512_set1_epi32(1);
    const __m512i vthree = _mm512_set1_epi32(3);
    const __m512i vfour = _mm512_set1_epi32(4);
    uint64_t proxy = 0;
    size_t i = 1;
    *aborted = 0;
    while (i < n) {
        size_t end = i + 256 < n ? i + 256 : n;
        __m512i sum = vzero;
        size_t j = i;
        for (; j + 16 <= end; j += 16) {
            __m512i b = _mm512_loadu_si512(base + j);
            __m512i bp = _mm512_loadu_si512(base + j - 1);
            __m512i d = _mm512_loadu_si512(doth + j);
            __m512i t = _mm512_add_epi32(
                _mm512_mullo_epi32(va1, b),
                gshift == 5
                    ? _mm512_srai_epi32(
                          _mm512_mullo_epi32(va0, b), 5)
                    : _mm512_srai_epi32(
                          _mm512_mullo_epi32(va0, b), 7));
            __m512i tp = _mm512_add_epi32(
                _mm512_mullo_epi32(va1, bp),
                gshift == 5
                    ? _mm512_srai_epi32(
                          _mm512_mullo_epi32(va0, bp), 5)
                    : _mm512_srai_epi32(
                          _mm512_mullo_epi32(va0, bp), 7));
            __m512i r = _mm512_sub_epi32(
                d, _mm512_sub_epi32(t, tp));
            __m512i m = _mm512_abs_epi32(r);
            __m512i e = _mm512_and_si512(
                _mm512_srli_epi32(
                    _mm512_castps_si512(
                        _mm512_cvtepi32_ps(m)),
                    23),
                _mm512_set1_epi32(255));
            __m512i bl = _mm512_sub_epi32(
                e, _mm512_set1_epi32(126));
            __m512i pow2 = _mm512_sllv_epi32(
                vone, _mm512_sub_epi32(bl, vone));
            bl = _mm512_mask_sub_epi32(
                bl, _mm512_cmpgt_epi32_mask(pow2, m), bl,
                vone);
            __m512i sh = _mm512_max_epi32(
                _mm512_sub_epi32(bl, vthree), vzero);
            __m512i term = _mm512_add_epi32(
                _mm512_slli_epi32(bl, 3),
                _mm512_srlv_epi32(m, sh));
            term = _mm512_mask_blend_epi32(
                _mm512_cmpeq_epi32_mask(m, vzero), term,
                vfour);
            sum = _mm512_add_epi32(sum, term);
        }
        {
            /* aligned: GCC ASan stack frames fault on
             * unaligned 64-byte stores to plain arrays */
            __attribute__((aligned(64))) int32_t lanes[16];
            int k;
            _mm512_store_si512(lanes, sum);
            for (k = 0; k < 16; k++)
                proxy += (uint32_t)lanes[k];
        }
        if (j < end)
            proxy += wa_proxy_block_scalar(base, doth, j, end,
                                           a1, a0, gshift);
        i = end;
        if (i < n && best != (uint64_t)-1) {
            uint64_t floor_sum = proxy + 4 * (uint64_t)(n - i);
            if (a > besta ? floor_sum >= best
                          : floor_sum > best) {
                *aborted = 1;
                *lb_out = floor_sum;
                return proxy;
            }
        }
    }
    return proxy;
}
#endif

static uint64_t wa_proxy_scan(const int32_t *base,
                              const int32_t *doth, size_t n,
                              int a, int gshift, uint64_t best,
                              int besta, int *aborted,
                              uint64_t *lb_out)
{
#if AUDIO_HAVE_AVX2_RT
    if (n >= 64 && v104_waproxy512() && audio_cpu_avx512f())
        return wa_proxy_scan_avx512(base, doth, n, a, gshift,
                                    best, besta, aborted,
                                    lb_out);
    if (n >= 64 && audio_cpu_avx2_fma())
        return wa_proxy_scan_avx2(base, doth, n, a, gshift,
                                  best, besta, aborted,
                                  lb_out);
#endif
    return wa_proxy_scan_scalar(base, doth, n, a, gshift,
                                best, besta, aborted, lb_out);
}

/* Mode 18 FIR gain proxy: the wa_proxy_scan sum for
 * side[i] = oth[i] - floor((a*base[i] + b*base[i-1] +
 * c*base[i+1]) / 128) (base[-1] = base[n] = 0), i.e.
 * r_i = doth[i] - (t_i - t_{i-1}) with t_i that floor
 * term. Aborts (returning a proven lower bound >= best,
 * exactness unneeded) once the partial sum plus 4 per
 * remaining term proves the triple cannot strictly beat
 * the incumbent best; the abort checks happen after
 * terms 256, 512, ... exactly as in v0.84, and every
 * path below sums identical integer terms, so proxy
 * values, lower bounds and tap selection are unchanged.
 * tap_limit bounds |a|+|b|+|c| for the exact int32
 * paths: the caller sets it to INT32_MAX / max|base|
 * (at least the v0.84 bound 255, since |base| <= 2^23),
 * so each tap product and every partial sum stays
 * inside int32 and arithmetic >> 7 is floor division
 * by 128. At 16-bit depths this admits every searched
 * triple; at 24 bits it admits more than the fixed
 * 255 whenever the base channel does not use full
 * scale. */
static uint64_t wa_fir_term(const int32_t *base,
                            const int32_t *doth, size_t n,
                            size_t i, int a, int b, int c,
                            int32_t *tprev_io)
{
    int32_t t = (a * base[i] + b * base[i - 1] +
                 c * (i + 1 < n ? base[i + 1] : 0)) >>
                7;
    int32_t r = doth[i] - (t - *tprev_io);
    uint32_t m = r > 0 ? (uint32_t)r : (uint32_t)(-r);
    *tprev_io = t;
    if (m == 0)
        return 4;
    {
        int bl = bitlen64(m);
        return (uint64_t)(8 * bl) +
               (m >> (bl > 3 ? bl - 3 : 0));
    }
}

#if AUDIO_HAVE_AVX2_RT
/* AVX2 form of the int32 scan: identical integer terms
 * (term computation as in wa_proxy_scan_avx2). Vector
 * lanes cover i with i >= 2 (t_{i-1} needs base[i-2])
 * and i + 1 < n (the c tap reads base[i+1], never
 * base[n]); the head and tail terms use wa_fir_term. */
static __attribute__((target("avx2"))) uint64_t
wa_fir_proxy_avx2(const int32_t *base, const int32_t *doth,
                  size_t n, int a, int b, int c,
                  uint64_t best)
{
    const __m256i va = _mm256_set1_epi32(a);
    const __m256i vb = _mm256_set1_epi32(b);
    const __m256i vc = _mm256_set1_epi32(c);
    const __m256i vzero = _mm256_setzero_si256();
    const __m256i vone = _mm256_set1_epi32(1);
    const __m256i vthree = _mm256_set1_epi32(3);
    const __m256i vfour = _mm256_set1_epi32(4);
    uint64_t proxy = 0;
    size_t start = 1;
    int32_t tprev = (a * base[0] +
                     c * (n > 1 ? base[1] : 0)) >>
                    7;
    while (start < n) {
        size_t end = start + 256 < n ? start + 256 : n;
        size_t j = start;
        __m256i sum = vzero;
        while (j < end && j < 2)
            proxy += wa_fir_term(base, doth, n, j++, a, b, c,
                                 &tprev);
        for (; j + 8 <= end && j + 9 <= n; j += 8) {
            __m256i b1 = _mm256_loadu_si256(
                (const __m256i *)(base + j));
            __m256i b0 = _mm256_loadu_si256(
                (const __m256i *)(base + j - 1));
            __m256i bm = _mm256_loadu_si256(
                (const __m256i *)(base + j - 2));
            __m256i b2 = _mm256_loadu_si256(
                (const __m256i *)(base + j + 1));
            __m256i d = _mm256_loadu_si256(
                (const __m256i *)(doth + j));
            __m256i t = _mm256_srai_epi32(
                _mm256_add_epi32(
                    _mm256_add_epi32(
                        _mm256_mullo_epi32(va, b1),
                        _mm256_mullo_epi32(vb, b0)),
                    _mm256_mullo_epi32(vc, b2)),
                7);
            __m256i tp = _mm256_srai_epi32(
                _mm256_add_epi32(
                    _mm256_add_epi32(
                        _mm256_mullo_epi32(va, b0),
                        _mm256_mullo_epi32(vb, bm)),
                    _mm256_mullo_epi32(vc, b1)),
                7);
            __m256i r = _mm256_sub_epi32(
                d, _mm256_sub_epi32(t, tp));
            __m256i m = _mm256_abs_epi32(r);
            __m256i e = _mm256_and_si256(
                _mm256_srli_epi32(
                    _mm256_castps_si256(
                        _mm256_cvtepi32_ps(m)),
                    23),
                _mm256_set1_epi32(255));
            __m256i bl = _mm256_sub_epi32(
                e, _mm256_set1_epi32(126));
            __m256i pow2 = _mm256_sllv_epi32(
                vone, _mm256_sub_epi32(bl, vone));
            bl = _mm256_sub_epi32(
                bl, _mm256_and_si256(
                        _mm256_cmpgt_epi32(pow2, m), vone));
            __m256i sh = _mm256_max_epi32(
                _mm256_sub_epi32(bl, vthree), vzero);
            __m256i term = _mm256_add_epi32(
                _mm256_slli_epi32(bl, 3),
                _mm256_srlv_epi32(m, sh));
            term = _mm256_blendv_epi8(
                term, vfour, _mm256_cmpeq_epi32(m, vzero));
            sum = _mm256_add_epi32(sum, term);
        }
        {
            int32_t lanes[8];
            int k;
            _mm256_storeu_si256((__m256i *)lanes, sum);
            for (k = 0; k < 8; k++)
                proxy += (uint32_t)lanes[k];
        }
        if (j > start && j < end) {
            /* Resync the scalar tprev to t_{j-1} for the
             * tail terms (the vector lanes do not track
             * it). */
            tprev = (a * base[j - 1] + b * base[j - 2] +
                     c * base[j]) >>
                    7;
        }
        while (j < end)
            proxy += wa_fir_term(base, doth, n, j++, a, b, c,
                                 &tprev);
        if (end < n) {
            /* tprev for the next block's scalar terms,
             * whether or not this block ended in vector
             * lanes. */
            tprev = (a * base[end - 1] +
                     b * (end >= 2 ? base[end - 2] : 0) +
                     c * base[end]) >>
                    7;
        }
        if (end < n &&
            proxy + 4 * (uint64_t)(n - end) >= best)
            return proxy + 4 * (uint64_t)(n - end);
        start = end;
    }
    return proxy;
}

static __attribute__((target("avx512f"))) uint64_t
wa_fir_proxy_avx512(const int32_t *base, const int32_t *doth,
                    size_t n, int a, int b, int c,
                    uint64_t best)
{
    const __m512i va = _mm512_set1_epi32(a);
    const __m512i vb = _mm512_set1_epi32(b);
    const __m512i vc = _mm512_set1_epi32(c);
    const __m512i vzero = _mm512_setzero_si512();
    const __m512i vone = _mm512_set1_epi32(1);
    const __m512i vthree = _mm512_set1_epi32(3);
    const __m512i vfour = _mm512_set1_epi32(4);
    uint64_t proxy = 0;
    size_t start = 1;
    int32_t tprev = (a * base[0] +
                     c * (n > 1 ? base[1] : 0)) >>
                    7;
    while (start < n) {
        size_t end = start + 256 < n ? start + 256 : n;
        size_t j = start;
        __m512i sum = vzero;
        while (j < end && j < 2)
            proxy += wa_fir_term(base, doth, n, j++, a, b, c,
                                 &tprev);
        for (; j + 16 <= end && j + 17 <= n; j += 16) {
            __m512i b1 = _mm512_loadu_si512(base + j);
            __m512i b0 = _mm512_loadu_si512(base + j - 1);
            __m512i bm = _mm512_loadu_si512(base + j - 2);
            __m512i b2 = _mm512_loadu_si512(base + j + 1);
            __m512i d = _mm512_loadu_si512(doth + j);
            __m512i t = _mm512_srai_epi32(
                _mm512_add_epi32(
                    _mm512_add_epi32(
                        _mm512_mullo_epi32(va, b1),
                        _mm512_mullo_epi32(vb, b0)),
                    _mm512_mullo_epi32(vc, b2)),
                7);
            __m512i tp = _mm512_srai_epi32(
                _mm512_add_epi32(
                    _mm512_add_epi32(
                        _mm512_mullo_epi32(va, b0),
                        _mm512_mullo_epi32(vb, bm)),
                    _mm512_mullo_epi32(vc, b1)),
                7);
            __m512i r = _mm512_sub_epi32(
                d, _mm512_sub_epi32(t, tp));
            __m512i m = _mm512_abs_epi32(r);
            __m512i e = _mm512_and_si512(
                _mm512_srli_epi32(
                    _mm512_castps_si512(
                        _mm512_cvtepi32_ps(m)),
                    23),
                _mm512_set1_epi32(255));
            __m512i bl = _mm512_sub_epi32(
                e, _mm512_set1_epi32(126));
            __m512i pow2 = _mm512_sllv_epi32(
                vone, _mm512_sub_epi32(bl, vone));
            bl = _mm512_mask_sub_epi32(
                bl, _mm512_cmpgt_epi32_mask(pow2, m), bl,
                vone);
            __m512i sh = _mm512_max_epi32(
                _mm512_sub_epi32(bl, vthree), vzero);
            __m512i term = _mm512_add_epi32(
                _mm512_slli_epi32(bl, 3),
                _mm512_srlv_epi32(m, sh));
            term = _mm512_mask_blend_epi32(
                _mm512_cmpeq_epi32_mask(m, vzero), term,
                vfour);
            sum = _mm512_add_epi32(sum, term);
        }
        {
            /* aligned: GCC ASan stack frames fault on
             * unaligned 64-byte stores to plain arrays */
            __attribute__((aligned(64))) int32_t lanes[16];
            int k;
            _mm512_store_si512(lanes, sum);
            for (k = 0; k < 16; k++)
                proxy += (uint32_t)lanes[k];
        }
        if (j > start && j < end) {
            tprev = (a * base[j - 1] + b * base[j - 2] +
                     c * base[j]) >>
                    7;
        }
        while (j < end)
            proxy += wa_fir_term(base, doth, n, j++, a, b, c,
                                 &tprev);
        if (end < n) {
            tprev = (a * base[end - 1] +
                     b * (end >= 2 ? base[end - 2] : 0) +
                     c * base[end]) >>
                    7;
        }
        if (end < n &&
            proxy + 4 * (uint64_t)(n - end) >= best)
            return proxy + 4 * (uint64_t)(n - end);
        start = end;
    }
    return proxy;
}
#endif

static uint64_t wa_fir_proxy(const int32_t *base,
                             const int32_t *doth, size_t n,
                             int a, int b, int c, uint64_t best,
                             int tap_limit)
{
    uint64_t proxy = 0;
    size_t i;
    if ((a < 0 ? -a : a) + (b < 0 ? -b : b) +
            (c < 0 ? -c : c) <=
        tap_limit) {
#if AUDIO_HAVE_AVX2_RT
        if (n >= 64 && v104_waproxy512() &&
            audio_cpu_avx512f())
            return wa_fir_proxy_avx512(base, doth, n, a, b, c,
                                       best);
        if (n >= 64 && audio_cpu_avx2_fma())
            return wa_fir_proxy_avx2(base, doth, n, a, b, c,
                                     best);
#endif
        {
            int32_t tprev = (a * base[0] +
                             c * (n > 1 ? base[1] : 0)) >>
                            7;
            for (i = 1; i < n; i++) {
                proxy += wa_fir_term(base, doth, n, i, a, b,
                                     c, &tprev);
                if ((i & 255) == 0 &&
                    proxy + 4 * (uint64_t)(n - 1 - i) >= best)
                    return proxy +
                           4 * (uint64_t)(n - 1 - i);
            }
            return proxy;
        }
    }
    {
        int64_t tprev = floor_shift((int64_t)a * base[0] +
                                        (int64_t)c *
                                            (n > 1 ? base[1] : 0),
                                    7);
        for (i = 1; i < n; i++) {
            int64_t t = floor_shift((int64_t)a * base[i] +
                                        (int64_t)b * base[i - 1] +
                                        (int64_t)c *
                                            (i + 1 < n
                                                 ? base[i + 1]
                                                 : 0),
                                    7);
            int64_t r = (int64_t)doth[i] - (t - tprev);
            uint64_t m = r > 0 ? (uint64_t)r : (uint64_t)(-r);
            tprev = t;
            if (m == 0) {
                proxy += 4;
            } else {
                int bl = bitlen64(m);
                proxy += (uint64_t)(8 * bl) +
                         (m >> (bl > 3 ? bl - 3 : 0));
            }
            if ((i & 255) == 0 &&
                proxy + 4 * (uint64_t)(n - 1 - i) >= best)
                return proxy + 4 * (uint64_t)(n - 1 - i);
        }
        return proxy;
    }
}

/* Mode 19 segmented FIR proxy: the wa_fir_proxy sum with
 * taps changing every 4096 samples (taps[3 * (i / 4096)]),
 * over the full frame so the delta against the mode 17
 * proxy counts the same difference terms. One evaluation
 * per candidate/form, after the per-segment search has
 * picked the taps with wa_fir_proxy on each segment;
 * aborts returning a proven lower bound >= best. When
 * every segment's tap sum is within tap_limit (the exact
 * int32 bound of wa_fir_proxy), the int32 term walk is
 * identical to the int64 one (v0.87). */
static uint64_t wa_fir_seg_proxy(const int32_t *base,
                                 const int32_t *doth, size_t n,
                                 const int *taps, uint64_t best,
                                 int tap_limit)
{
    uint64_t proxy = 0;
    size_t i, nseg = (n + 4095) / 4096, sg;
    int fits = 1;
    for (sg = 0; sg < nseg; sg++) {
        const int *tp = taps + 3 * sg;
        if ((tp[0] < 0 ? -tp[0] : tp[0]) +
                (tp[1] < 0 ? -tp[1] : tp[1]) +
                (tp[2] < 0 ? -tp[2] : tp[2]) >
            tap_limit)
            fits = 0;
    }
    if (fits) {
        int32_t tprev = (taps[0] * base[0] +
                         taps[2] * (n > 1 ? base[1] : 0)) >>
                        7;
        for (i = 1; i < n; i++) {
            const int *tp = taps + 3 * (i >> 12);
            proxy += wa_fir_term(base, doth, n, i, tp[0],
                                 tp[1], tp[2], &tprev);
            if ((i & 255) == 0 &&
                proxy + 4 * (uint64_t)(n - 1 - i) >= best)
                return proxy + 4 * (uint64_t)(n - 1 - i);
        }
        return proxy;
    }
    int64_t tprev = floor_shift((int64_t)taps[0] * base[0] +
                                    (int64_t)taps[2] *
                                        (n > 1 ? base[1] : 0),
                                7);
    for (i = 1; i < n; i++) {
        const int *tp = taps + 3 * (i >> 12);
        int64_t t = floor_shift((int64_t)tp[0] * base[i] +
                                    (int64_t)tp[1] * base[i - 1] +
                                    (int64_t)tp[2] *
                                        (i + 1 < n ? base[i + 1]
                                                   : 0),
                                7);
        int64_t r = (int64_t)doth[i] - (t - tprev);
        uint64_t m = r > 0 ? (uint64_t)r : (uint64_t)(-r);
        tprev = t;
        if (m == 0) {
            proxy += 4;
        } else {
            int bl = bitlen64(m);
            proxy += (uint64_t)(8 * bl) +
                     (m >> (bl > 3 ? bl - 3 : 0));
        }
        if ((i & 255) == 0 &&
            proxy + 4 * (uint64_t)(n - 1 - i) >= best)
            return proxy + 4 * (uint64_t)(n - 1 - i);
    }
    return proxy;
}

size_t zvx_audio_encode_ex(const uint8_t *pcm, size_t pcm_len,
                           const zvx_audio_info *ai, uint8_t *out,
                           size_t out_cap, int allow_level)
{
    size_t frame_bytes, n, i;
    int ch_count, bps, coupling, best_coupling = 0, best_p = 0;
    int wa_form[12] = { 10000, 10000, 10000, 10000, 10000,
                        10000, 10000, 10000, 10000, 10000,
                        10000, 10000 };
    int wa_b[4] = { 0, 0, 0, 0 }; /* mode 18 FIR b taps */
    int wa_c[4] = { 0, 0, 0, 0 }; /* mode 18 FIR c taps */
    uint64_t wa_delta[8] = { 0, 0, 0, 0, 0, 0, 0, 0 };
    /* Mode 19 segmented FIR taps per candidate/form
     * (two candidates seeded at the two mode 18 local
     * optima, as there; up to 8 4096-sample segments
     * trialled); wa_form[8..11] is the 0/10000 usable
     * sentinel, wa_delta[4..7] the proxy gain against
     * the mode 17 gain. */
    int wa_seg[4][24];
    /* Pre-costed mode 5 intervals (v0.87 for the
     * segmented couplings' side channel; v0.93 for
     * every plain mode 4 trial whose mode 5 trial
     * follows): the mode 4 trial of a candidate costs
     * mode 5 in the same residual walk
     * (cost_channel_adaptive45, or cost_quad4576 at
     * level 18+) and parks the proven interval here;
     * the mode 5 trial of the same stream/candidate
     * then enters interval-first selection with it
     * instead of walking the residuals again. A
     * dedicated store because the adaptive cache
     * (ADAPT_CACHE_MAX entries) is already full by the
     * weighted couplings. Keyed by stream (data_id, -1
     * for mono) and the full candidate; values are
     * proven intervals for that stream/candidate/mode,
     * so selection is exactly the re-costed one (as
     * with an adaptive-cache interval hit).
     * ZVX_V093_QUAD=0 disables the v0.93 fusion
     * (same-binary A/B control; segmented parking
     * then applies, keyed by stream in this store). */
    struct {
        int data_id;
        adapt_cand cand;
        size_t lo, hi;
        int dlo, dhi;
    } mode5_iv[192];
    int nmode5_iv = 0;
    /* Parked pc11 intervals for level 18 (v0.89): the
     * pass-0 mode 4/5 plain costing of a candidate also
     * costs its pc11 counterpart (mode 7/6) in the same
     * residual walk (cost_pair47/cost_pair56) and parks
     * the proven interval here, keyed by stream
     * (data_id, -1 for mono), acache mode (20 + trial
     * mode) and the full candidate; the pass-20 trial
     * then enters interval-first selection with it
     * instead of walking the residuals again. A
     * dedicated store for the same reason as mode5_iv.
     * The pc11 walk aborts at w_max_bound - 2, an upper
     * bound on the pass-20 per-channel win bound (the
     * pass-20 bound never exceeds the current bound --
     * best_total/adapt_total only shrink -- and its
     * header is 2 bytes longer), so a parked partial-lo
     * interval still proves the candidate cannot win
     * in pass 20, and a full interval is exact at any
     * bound: selection is exactly the re-costed one, as
     * with an adaptive-cache interval hit, and the
     * emitted payload is byte-identical.
     * ZVX_V089_FUSE=0 disables the fusion (same-binary
     * A/B control). */
    struct {
        int data_id;
        int mode;
        int variant; /* 0 plain, ci + 1 segmented */
        adapt_cand cand;
        size_t lo, hi;
        int dlo, dhi;
    } pc11_iv[512];
    int npc11_iv = 0;
    const char *v089_fuse_env = getenv("ZVX_V089_FUSE");
    int v089_fuse = !(v089_fuse_env != NULL &&
                      v089_fuse_env[0] == '0');
    const char *v093_quad_env = getenv("ZVX_V093_QUAD");
    int v093_quad = !(v093_quad_env != NULL &&
                      v093_quad_env[0] == '0');
    /* Parked pc11 intervals for mode 14 (v0.94): the
     * pass-0 segmented-pitch trial also costs its pc11
     * counterpart (cost_pair47 in
     * pitch_seg_trial_channel) and parks the proven
     * interval here, keyed by stream (data_id, -1 for
     * mono) and segment variant ci -- the same key the
     * adaptive cache uses for mode 14, whose trial is
     * deterministic in the stream and segment
     * candidates. The pass-20 mode-14 trial then skips
     * the whole lag/gain search when the parked lo
     * exceeds its win bound, and otherwise enters with
     * the parked interval as its known interval,
     * skipping its costing walk. A dedicated store
     * (not the adaptive cache) so mono is covered and
     * cache occupancy is untouched.
     * ZVX_V094_SEG14PARK=0 disables parking and its
     * use (same-binary A/B control). */
    struct {
        int data_id;
        int ci;
        size_t lo, hi;
        int dlo, dhi;
    } seg14_iv[64];
    int nseg14_iv = 0;
    const char *v094_s14_env = getenv("ZVX_V094_SEG14PARK");
    int v094_seg14park = !(v094_s14_env != NULL &&
                           v094_s14_env[0] == '0');
    const char *v093_pp_env = getenv("ZVX_V093_PITCHPARK");
    int v093_pitchpark = !(v093_pp_env != NULL &&
                           v093_pp_env[0] == '0');
    /* Retained mode-15 side streams (forms 0/1), for the
     * exact coupling 6/7 skip below; NULL/!valid disables
     * it (allocation failure keeps the v0.78 path). */
    int32_t *wa_side15 = NULL;
    int wa_side15_valid[2] = { 0, 0 };
    int best_entropy = 0, max_coupling, pass20;
    int pmax;
    int32_t *chan = NULL;   /* channels * n samples */
    int32_t *work = NULL;   /* coupling-transformed copy */
    chan_costs *costs = NULL; /* per channel, all p */
    chan_choice *best_choices = NULL;
    audio_ws ws;
    size_t best_total = 0, pos;
    int have_best = 0;
    int allow_v2 = allow_level >= 1;
    /* Adaptive trials (allow_level >= 2): the best finished
     * adaptive payload seen so far. It is emitted only when
     * strictly smaller than the best v1/v2 payload, so the
     * adaptive modes can never regress a frame whatever
     * predictor the trial picks. At allow_level >= 3 both
     * entropy modes are trialled (mode 3 first), so the
     * result also never regresses against payload v3. */
    uint8_t *adapt_best = NULL, *adapt_trial = NULL;
    uint8_t *adapt_chan = NULL;
    size_t adapt_total = 0;
    /* Encode-speed caches (all exact; see stereo_data_id
     * and encode_channel_adaptive). */
    chan_costs cost_cache[19];
    int cost_cached[19] = { 0 };
    double hann_r_cache[19][65];
    int hann_r_cached[19] = { 0 };
    adapt_cache_entry *acache = NULL;
    int nacache = 0;
    pitch_cache_entry *pcache = NULL;
    int npcache = 0;
    int64_t **resid_cache = NULL;
    int *resid_done = NULL;
    int64_t **resid4_cache = NULL;
    int *resid4_done = NULL;
    extra_cands extra_cache[19];
    /* Shifted-stream standard-candidate costing for the
     * mode 9/10 trials (level 9), cached per distinct
     * channel stream like the unshifted costing; the
     * channel waste each entry was costed at is a function
     * of the stream, so the data_id key is enough. The
     * waste cache also serves the mode 7/8 trials. */
    chan_costs shift_cost_cache[19];
    int shift_cost_cached[19] = { 0 };
    int waste_cache[19] = { -1, -1, -1, -1, -1, -1, -1, -1,
                            -1, -1, -1, -1, -1, -1, -1, -1,
                            -1, -1, -1 };
    chan_costs mono_shift_costs;
    int mono_shift_cached = 0;
    int mono_waste = -1;
    /* Segmented-Rice candidates per distinct channel
     * stream and variant (0/1 = 4096/8192-sample segments,
     * doubled while segments exceed AUDIO_SEG_MAX;
     * 2/3 = the same on wasted-bits-shifted samples). */
    /* Pitch lag search cache (v0.71): lags depend only on
     * the channel stream and the candidate whose residuals
     * were searched, both of which repeat across couplings
     * and across the mode 12/13 trials. Keyed by data_id
     * (mono: one slot) plus the full candidate; a hit
     * reproduces the searched lags exactly, so levels
     * 0-11 output is byte-identical. */
    int pitch_lag_cache[19][64];
    int pitch_lag_cached[19] = { 0 };
    adapt_cand pitch_lag_key[19];
    int mono_pitch_lags[64];
    int mono_pitch_cached = 0;
    adapt_cand mono_pitch_key;
    /* Mode 16 variant lag caches, as above per variant. */
    int pitch_lag_cache16[2][19][128];
    int pitch_lag_cached16[2][19] = { { 0 }, { 0 } };
    adapt_cand pitch_lag_key16[2][19];
    int mono_pitch_lags16[2][128];
    int mono_pitch_cached16[2] = { 0, 0 };
    adapt_cand mono_pitch_key16[2];
    /* Shared pitch-trial preparation slots (v0.72):
     * [data_id or 9 for mono][standard/extra role]. */
    pitch_prep *pitch_preps[20][12];
    memset(pitch_preps, 0, sizeof(pitch_preps));
    seg_cands *seg_cache[19][4];
    seg_cands mono_seg[4];
    seg_win_cache seg_wins;
    memset(pitch_lag_key, 0, sizeof(pitch_lag_key));
    memset(&mono_pitch_key, 0, sizeof(mono_pitch_key));
    memset(pitch_lag_key16, 0, sizeof(pitch_lag_key16));
    memset(mono_pitch_key16, 0, sizeof(mono_pitch_key16));
    memset(seg_cache, 0, sizeof(seg_cache));
    memset(mono_seg, 0, sizeof(mono_seg));
    memset(&seg_wins, 0, sizeof(seg_wins));
    /* Mono has no data_id cache slot: cache its extra
     * candidates across the mode 4/5 trials instead of
     * regenerating them (v0.57, byte-identical; keyed on
     * the standard candidate they were generated from). */
    extra_cands mono_extra;
    adapt_cand mono_extra_key;
    memset(extra_cache, 0, sizeof(extra_cache));
    memset(&mono_extra, 0, sizeof(mono_extra));
    memset(&mono_extra_key, 0, sizeof(mono_extra_key));
    adapt_cand *resid_key = NULL;
    int nresid_slots = 0;

    if (pcm == NULL || out == NULL || !audio_params_valid(ai))
        return 0;
    bps = ai->bits_per_sample / 8;
    ch_count = ai->channels;
    /* v0.89 fused pc11 intervals are keyed by stereo data_id;
     * with >2 channels data_id is -1 for every channel and
     * keys would collide across channels, so fuse only
     * mono/stereo (review fix; output stays byte-identical). */
    if (ch_count > 2) {
        v089_fuse = 0;
        v093_quad = 0;
        v094_seg14park = 0;
    }
    frame_bytes = (size_t)ch_count * (size_t)bps;
    if (pcm_len == 0 || pcm_len % frame_bytes != 0)
        return 0;
    n = pcm_len / frame_bytes;
    if (n > AUDIO_MAX_NSAMPLES)
        return 0;
    v091_frame_n = n; /* v0.91 cache-cap scaling */
    v092_level = allow_level; /* v0.92 level-20 cache caps */
    /* Partitioning only pays on longer frames. */
    pmax = n < 1024 ? 0 : 3;
    chan = (int32_t *)malloc((size_t)ch_count * n * sizeof(int32_t));
    work = (int32_t *)malloc((size_t)ch_count * n * sizeof(int32_t));
    costs = (chan_costs *)malloc((size_t)ch_count *
                                 sizeof(chan_costs));
    best_choices = (chan_choice *)malloc((size_t)ch_count *
                                         sizeof(chan_choice));
    memset(&ws, 0, sizeof(ws));
    if (allow_level >= 2 && out_cap > 0) {
        /* +16: a trial substream may write through up to
         * 4 bytes past its win bound (reserved length
         * uvarint) before being rejected on length.
         * trial_cap never exceeds pcm_len, so capping the
         * allocation there is provably enough and avoids
         * an out_cap + 16 wrap for absurd out_cap. */
        size_t adapt_cap = out_cap < pcm_len ? out_cap : pcm_len;
        adapt_best = (uint8_t *)malloc(adapt_cap + 16);
        adapt_trial = (uint8_t *)malloc(adapt_cap + 16);
        adapt_chan = (uint8_t *)malloc(adapt_cap + 16);
        if (!adapt_best || !adapt_trial || !adapt_chan) {
            /* Trial buffers are an optimisation: on OOM
             * fall back to the v1/v2 payload instead of
             * failing the whole encode. */
            free(adapt_best);
            free(adapt_trial);
            free(adapt_chan);
            adapt_best = adapt_trial = adapt_chan = NULL;
        } else {
            /* Optional caches; allocation failure just
             * disables them. Bounds keep worst-case cache
             * memory modest on huge frames. */
            if (ch_count == 2 && n <= 1048576)
                acache = (adapt_cache_entry *)malloc(
                    ADAPT_CACHE_MAX * sizeof(adapt_cache_entry));
            if (allow_level >= 11 && ch_count <= 2 &&
                n <= 262144)
                pcache = (pitch_cache_entry *)malloc(
                    PITCH_CACHE_MAX *
                    sizeof(pitch_cache_entry));
            if (n <= 262144) {
                nresid_slots = ch_count * 5;
                resid_cache = (int64_t **)calloc(
                    (size_t)nresid_slots, sizeof(int64_t *));
                resid_done = (int *)calloc((size_t)nresid_slots,
                                           sizeof(int));
                resid_key = (adapt_cand *)calloc(1,
                    (size_t)nresid_slots * sizeof(adapt_cand));
                if (!resid_cache || !resid_done || !resid_key) {
                    free(resid_cache);
                    free(resid_done);
        free(resid4_done);
                    free(resid_key);
                    resid_cache = NULL;
                    resid_done = NULL;
                    resid_key = NULL;
                    nresid_slots = 0;
                } else if (allow_level >= 4) {
                    resid4_cache = (int64_t **)calloc(
                        (size_t)nresid_slots, sizeof(int64_t *));
                    resid4_done = (int *)calloc(
                        (size_t)nresid_slots, sizeof(int));
                    if (!resid4_cache || !resid4_done) {
                        free(resid4_cache);
                        free(resid4_done);
                        resid4_cache = NULL;
                        resid4_done = NULL;
                    }
                }
            }
        }
    }
    if (!chan || !work || !costs || !best_choices)
        goto fail;
    if (ch_count == 2 && bps == 2) {
        for (i = 0; i < n; i++) {
            const uint8_t *q = pcm + i * 4;
            chan[i] = (int16_t)((uint16_t)q[0] |
                                ((uint16_t)q[1] << 8));
            chan[n + i] = (int16_t)((uint16_t)q[2] |
                                    ((uint16_t)q[3] << 8));
        }
    } else if (ch_count == 1 && bps == 2) {
        for (i = 0; i < n; i++) {
            const uint8_t *q = pcm + i * 2;
            chan[i] = (int16_t)((uint16_t)q[0] |
                                ((uint16_t)q[1] << 8));
        }
    } else if (ch_count == 2 && bps == 3) {
        for (i = 0; i < n; i++) {
            const uint8_t *q = pcm + i * 6;
            chan[i] = load_sample(q, 24);
            chan[n + i] = load_sample(q + 3, 24);
        }
    } else {
        int c;
        for (c = 0; c < ch_count; c++)
            for (i = 0; i < n; i++)
                chan[(size_t)c * n + i] =
                    load_sample(pcm + (i * (size_t)ch_count + c) *
                                          (size_t)bps,
                                ai->bits_per_sample);
    }
    if (ch_count == 2 && allow_level >= 13 && n >= 2 &&
        !(channel_waste(chan, n, ai->bits_per_sample) >= 1 &&
          channel_waste(chan + n, n,
                        ai->bits_per_sample) >= 1)) {
        /* Weighted coupling gains (mode 15, level 13):
         * per form the a/32 minimising a first-difference
         * residual proxy of the side channel. Skipped
         * when both channels have wasted low bits: an
         * odd gain destroys the waste the wasted-bits
         * modes exploit, and measured gains there were
         * zero. */
        int form;
        /* First-difference correlation, used only to
         * order the gain evaluations below (the result
         * is independent of the order; see there), and
         * the channel first differences the proxy scans
         * consume (work is unused until the coupling
         * loop). */
        double s_ll = 0, s_rr = 0, s_lr = 0;
        int32_t *diff_l = work, *diff_r = work + n;
        /* Per-form proxy minimum and minimiser before the
         * side-range gate, and for forms 0/1 the exact
         * proxy (or proven lower bound, when the scan
         * aborted) of every gain: form 2/3 gain 4k has
         * the identical side stream and proxy as form
         * 0/1 gain k, so those values seed and prune the
         * fine search exactly (v0.79). */
        uint64_t wa_best_proxy[4] = { 0, 0, 0, 0 };
        int wa_raw[4] = { 0, 0, 0, 0 };
        uint64_t gain_lb[2][128];
        unsigned char gain_exact[2][128];
        memset(gain_lb, 0, sizeof(gain_lb));
        memset(gain_exact, 0, sizeof(gain_exact));
        diff_l[0] = diff_r[0] = 0;
        for (i = 1; i < n; i++) {
            double dl = (double)chan[i] - (double)chan[i - 1];
            double dr = (double)chan[n + i] -
                        (double)chan[n + i - 1];
            s_ll += dl * dl;
            s_rr += dr * dr;
            s_lr += dl * dr;
            diff_l[i] = chan[i] - chan[i - 1];
            diff_r[i] = chan[n + i] - chan[n + i - 1];
        }
        for (form = 0; form < (allow_level >= 15 ? 4 : 2);
             form++) {
            /* Forms 0/1 are the mode 15 gains a/32; forms
             * 2/3 (level 15, mode 17) repeat the search at
             * a/128: at 24-bit depths the /32 grid is
             * coarse next to the side residual of a
             * highly correlated pair (measured -0.33% on
             * piano24, v0.78 scout), while /256 measured
             * worse than /128 (the proxy overfits). */
            int gshift = form >= 2 ? 7 : 5;
            int gamax = form >= 2 ? 256 : 64;
            const int32_t *base = chan + ((form & 1) ? 0 : n);
            const int32_t *oth = chan + ((form & 1) ? n : 0);
            const int32_t *doth = (form & 1) ? diff_r : diff_l;
            /* Exact integer form of the proxy sum:
             * pitch_proxy(r) is a multiple of 1/8, and
             * 8 * pitch_proxy(r) is 4 for r == 0 and
             * 8 * bitlen(|r|) + (|r| >> max(bitlen-3, 0))
             * otherwise, so ordering and ties of the
             * integer sum are exactly those of the
             * double sum. Gains are evaluated starting
             * from the correlation estimate and expanding
             * outward, with the original tie rule (the
             * smallest a among minimisers wins) applied
             * explicitly; wa_proxy_scan aborts a gain
             * once its proven lower bound cannot replace
             * the incumbent. Forms 2/3 start from the
             * coarse optimum (gain 4 * wa_raw, proxy
             * wa_best_proxy of the matching form 0/1):
             * that gain is in the fine grid, so the seed
             * is an evaluated incumbent and every abort
             * and skip below is against a bound at least
             * as tight as the unseeded search would
             * reach. A fine gain that is a multiple of 4
             * reuses the coarse exact proxy when known,
             * and is skipped when the coarse lower bound
             * already proves it cannot replace the
             * incumbent (same tie rule). */
            uint64_t best = form >= 2
                                ? wa_best_proxy[form - 2]
                                : (uint64_t)-1;
            int besta = form >= 2 ? 4 * wa_raw[form - 2] : 32;
            int d, aest;
            double den = (form & 1) ? s_ll : s_rr;
            double est = den > 0 ? (double)(1 << gshift) * s_lr / den : 0;
            aest = est >= 0 ? (int)(est + 0.5)
                            : -(int)(-est + 0.5);
            if (aest < -gamax)
                aest = -gamax;
            if (aest > gamax - 1)
                aest = gamax - 1;
            for (d = 0; d <= 2 * gamax - 1; d++) {
                int cand_a[2], ncand_a = 0, ai2;
                cand_a[ncand_a++] = aest + d;
                if (d > 0)
                    cand_a[ncand_a++] = aest - d;
                for (ai2 = 0; ai2 < ncand_a; ai2++) {
                    int a = cand_a[ai2];
                    uint64_t proxy, lb = 0;
                    int aborted = 0;
                    if (a < -gamax || a > gamax - 1)
                        continue;
                    if (form >= 2 && (a & 3) == 0) {
                        int k = a / 4 + 64;
                        if (gain_exact[form - 2][k]) {
                            proxy = gain_lb[form - 2][k];
                            if (proxy < best ||
                                (proxy == best && a < besta)) {
                                best = proxy;
                                besta = a;
                            }
                            continue;
                        }
                        lb = gain_lb[form - 2][k];
                        if (lb > best ||
                            (lb == best && a > besta))
                            continue;
                    }
                    proxy = wa_proxy_scan(base, doth, n, a,
                                          gshift, best, besta,
                                          &aborted, &lb);
                    if (form < 2) {
                        gain_lb[form][a + 64] =
                            aborted ? lb : proxy;
                        gain_exact[form][a + 64] =
                            (unsigned char)!aborted;
                    }
                    if (!aborted &&
                        (proxy < best ||
                         (proxy == best && a < besta))) {
                        best = proxy;
                        besta = a;
                    }
                }
            }
            wa_best_proxy[form] = best;
            wa_raw[form] = besta;
            /* Side-range gate: the side is coded at
             * depth+1, range [-(1<<bps), (1<<bps)-1], but
             * for |a| > 32 an opposite-extreme outlier can
             * push other - floor(a*base/32) to about
             * 3 * 2^(bps-1), outside that range, and the
             * decoder would reject the payload. Skip this
             * form entirely then (wa_form stays at the
             * 1000 sentinel); the other form and every
             * level-12 candidate still compete, so the
             * frame cannot regress. |a| <= 32 always fits
             * (side is then bounded by other -/+ base), so
             * the scan runs only for large gains: one pass
             * against the 128 proxy passes above. */
            if (besta > (1 << gshift) || besta < -(1 << gshift)) {
                int64_t lo = -((int64_t)1 <<
                               ai->bits_per_sample);
                int64_t hi = -lo - 1;
                for (i = 0; i < n; i++) {
                    int64_t side = (int64_t)oth[i] -
                        floor_shift((int64_t)besta * base[i],
                                    gshift);
                    if (side < lo || side > hi) {
                        besta = 10000;
                        break;
                    }
                }
            }
            wa_form[form] = besta;
        }
        if (allow_level >= 16) {
            /* FIR weighted gains (mode 18, level 16): per
             * form, (a, b) minimising the same first-
             * difference side proxy over a in a128-16..
             * a128+16 and b in -96..96 (coarse step 4, then
             * step-1 refinement around the coarse winner;
             * the seed (a128, 0) is the mode 17 gain, so
             * the proxy never worsens and a form that
             * cannot improve on it is skipped exactly in
             * the coupling loop). The b tap is what a
             * finer single-gain grid cannot express: a
             * /256 grid scouted -0.005% of side proxy,
             * the FIR tap -0.04..-0.12% (v0.84 scout). */
            int fform;
            for (fform = 0; fform < 2; fform++) {
                const int32_t *base =
                    chan + ((fform & 1) ? 0 : n);
                const int32_t *oth =
                    chan + ((fform & 1) ? n : 0);
                const int32_t *doth =
                    (fform & 1) ? diff_r : diff_l;
                int a0 = wa_form[2 + fform];
                int tap_limit;
                uint64_t best;
                int besta, bestb = 0, bestc = 0, a, b, c, pass;
                if (a0 > 255)
                    continue;
                {
                    /* Exact int32 bound for wa_fir_proxy
                     * (see there): one scan of the base
                     * channel against ~1400 proxy scans. */
                    uint32_t maxabs = 0;
                    size_t mi;
                    for (mi = 0; mi < n; mi++) {
                        uint32_t v = base[mi] < 0
                                         ? (uint32_t)-base[mi]
                                         : (uint32_t)base[mi];
                        if (v > maxabs)
                            maxabs = v;
                    }
                    tap_limit = maxabs
                                    ? (int)(2147483647u /
                                            maxabs)
                                    : 1 << 20;
                    if (tap_limit > (1 << 20))
                        tap_limit = 1 << 20;
                }
                best = wa_best_proxy[2 + fform];
                besta = a0;
                /* Coarse grid (b step 4, a step 4; then c
                 * step 4, a step 4), then coordinate
                 * refinement at step 1: ~650 proxy
                 * evaluations per form, most aborting
                 * early against the incumbent. (Step-8
                 * grids were measured to lose the
                 * live-room win: tap granularity matters
                 * at the payload level, not just proxy.) */
                for (pass = 0; pass < 2; pass++) {
                    int alo = pass ? besta - 8 : a0 - 16;
                    int ahi = pass ? besta + 8 : a0 + 16;
                    int blo = pass ? bestb : -96;
                    int bhi = pass ? bestb : 96;
                    int clo = pass ? -64 : 0;
                    int chi = pass ? 64 : 0;
                    for (c = clo; c <= chi; c += 4)
                        for (b = blo; b <= bhi; b += 4)
                            for (a = alo; a <= ahi; a += 4) {
                                uint64_t proxy;
                                if (a == besta && b == bestb &&
                                    c == bestc)
                                    continue;
                                proxy = wa_fir_proxy(
                                    base, doth, n, a, b, c,
                                    best, tap_limit);
                                if (proxy < best) {
                                    best = proxy;
                                    besta = a;
                                    bestb = b;
                                    bestc = c;
                                }
                            }
                }
                /* Two refinement candidates per form,
                 * exact-trialled as separate couplings:
                 * the proxy landscape is flat and the
                 * inner LPC/pitch coding picks a
                 * different local optimum than the
                 * first-difference proxy (measured
                 * v0.84: coordinate refinement wins
                 * piano24 frame 0 by 1349 bytes where
                 * cube refinement wins nothing, cube
                 * wins live-room where coordinate wins
                 * nothing), so both local optima are
                 * kept, like the extra LPC candidates.
                 * Candidate 0: coordinate refinement.
                 * Candidate 1: full step-1 cube around
                 * the coarse winner. */
                {
                    int ca = besta, cb = bestb, cc = bestc;
                    uint64_t cbest = best;
                    int cand;
                    for (cand = 0; cand < 2; cand++) {
                        besta = ca;
                        bestb = cb;
                        bestc = cc;
                        best = cbest;
                        if (cand == 0) {
                            for (pass = 0; pass < 2;
                                 pass++) {
                                int *tap[3] = { &besta,
                                                &bestb,
                                                &bestc };
                                int ti, d;
                                for (ti = 0; ti < 3; ti++)
                                    for (d = -4; d <= 4;
                                         d++) {
                                        int saved =
                                            *tap[ti];
                                        uint64_t proxy;
                                        if (d == 0)
                                            continue;
                                        *tap[ti] =
                                            saved + d;
                                        proxy =
                                            wa_fir_proxy(
                                                base, doth,
                                                n, besta,
                                                bestb, bestc,
                                                best,
                                                tap_limit);
                                        if (proxy < best)
                                            best = proxy;
                                        else
                                            *tap[ti] =
                                                saved;
                                    }
                            }
                        } else {
                            for (c = cc - 4; c <= cc + 4;
                                 c++)
                                for (b = cb - 4;
                                     b <= cb + 4; b++)
                                    for (a = ca - 4;
                                         a <= ca + 4;
                                         a++) {
                                        uint64_t proxy;
                                        if (a == besta &&
                                            b == bestb &&
                                            c == bestc)
                                            continue;
                                        proxy =
                                            wa_fir_proxy(
                                                base, doth,
                                                n, a, b, c,
                                                best,
                                                tap_limit);
                                        if (proxy < best) {
                                            best = proxy;
                                            besta = a;
                                            bestb = b;
                                            bestc = c;
                                        }
                                    }
                        }
                        /* Side-range gate as for forms
                         * 0-3: only needed when |a| +
                         * |b| + |c| > 128. */
                        if ((besta < 0 ? -besta : besta) +
                                (bestb < 0 ? -bestb
                                           : bestb) +
                                (bestc < 0 ? -bestc
                                           : bestc) >
                            128) {
                            int64_t lo =
                                -((int64_t)1 <<
                                  ai->bits_per_sample);
                            int64_t hi = -lo - 1;
                            for (i = 0; i < n; i++) {
                                int64_t side =
                                    (int64_t)oth[i] -
                                    floor_shift(
                                        (int64_t)besta *
                                                base[i] +
                                            (int64_t)bestb *
                                                (i == 0
                                                     ? 0
                                                     : base[i -
                                                            1]) +
                                            (int64_t)bestc *
                                                (i + 1 == n
                                                     ? 0
                                                     : base[i +
                                                            1]),
                                        7);
                                if (side < lo ||
                                    side > hi) {
                                    besta = 10000;
                                    break;
                                }
                            }
                        }
                        wa_form[4 + cand * 2 + fform] =
                            besta;
                        wa_b[cand * 2 + fform] = bestb;
                        wa_c[cand * 2 + fform] = bestc;
                        wa_delta[cand * 2 + fform] =
                            wa_best_proxy[2 + fform] -
                            best;
                    }
                }
            }
        }
        if (allow_level >= 17 && n > 4096 && n <= 32768) {
            /* Segmented FIR gains (mode 19, level 17):
             * per form and 4096-sample segment, (a, b, c)
             * minimising the same first-difference side
             * proxy on that segment, seeded at the mode
             * 18 candidate-0 taps (or the mode 17 gain)
             * and coordinate-refined at steps 16..1.
             * Scouted v0.86: per-segment taps cut the
             * side proxy a further 0.2-0.8% past mode 18
             * (5/7-tap FIR only 0.0-0.37%, a /256 grid
             * ~0.005%); the inner segmented modes adapt
             * the predictor, not the coupling, so the
             * gain drift is otherwise uncaptured. The
             * trial gate below (proxy gain >= 2048 units,
             * 512 at level 19, against the mode 17 gain,
             * covering the 18-byte-longer header than
             * mode 18) keeps
             * the inner-mode trials off frames that
             * cannot repay them; exact choice against
             * the level-16 result is kept. */
            int fform, cand;
            size_t nseg = (n + 4095) / 4096, sg;
            for (cand = 0; cand < 2; cand++)
            for (fform = 0; fform < 2; fform++) {
                const int32_t *base =
                    chan + ((fform & 1) ? 0 : n);
                const int32_t *oth =
                    chan + ((fform & 1) ? n : 0);
                const int32_t *doth =
                    (fform & 1) ? diff_r : diff_l;
                int seed[3], tap_limit, ok = 1;
                uint64_t seg_proxy;
                if (wa_form[4 + cand * 2 + fform] <= 255) {
                    seed[0] = wa_form[4 + cand * 2 + fform];
                    seed[1] = wa_b[cand * 2 + fform];
                    seed[2] = wa_c[cand * 2 + fform];
                } else if (wa_form[2 + fform] <= 255) {
                    seed[0] = wa_form[2 + fform];
                    seed[1] = 0;
                    seed[2] = 0;
                } else {
                    continue;
                }
                {
                    uint32_t maxabs = 0;
                    size_t mi;
                    for (mi = 0; mi < n; mi++) {
                        uint32_t v = base[mi] < 0
                                         ? (uint32_t)-base[mi]
                                         : (uint32_t)base[mi];
                        if (v > maxabs)
                            maxabs = v;
                    }
                    tap_limit = maxabs
                                    ? (int)(2147483647u /
                                            maxabs)
                                    : 1 << 20;
                    if (tap_limit > (1 << 20))
                        tap_limit = 1 << 20;
                }
                for (sg = 0; sg < nseg; sg++) {
                    size_t off = sg * 4096;
                    size_t slen = n - off < 4096 ? n - off
                                                 : 4096;
                    int taps[3] = { seed[0], seed[1],
                                    seed[2] };
                    uint64_t best = wa_fir_proxy(
                        base + off, doth + off, slen, taps[0],
                        taps[1], taps[2], (uint64_t)-1,
                        tap_limit);
                    int step;
                    for (step = 16; step >= 1; step >>= 1) {
                        int improved = 1;
                        while (improved) {
                            int ti, dir;
                            improved = 0;
                            for (ti = 0; ti < 3; ti++)
                                for (dir = -1; dir <= 1;
                                     dir += 2) {
                                    int saved = taps[ti];
                                    uint64_t proxy;
                                    taps[ti] =
                                        saved + dir * step;
                                    /* Clamp to +-8 of the
                                     * seed: unconstrained
                                     * per-segment taps overfit
                                     * the first-difference
                                     * proxy and lost every
                                     * suite frame measured;
                                     * +-8 wins (v0.86 scout:
                                     * piano24 -788 B/6f,
                                     * +-4 only -62, +-12
                                     * -789 but live-room
                                     * worse). */
                                    if (taps[ti] < seed[ti] - 8 ||
                                        taps[ti] > seed[ti] + 8) {
                                        taps[ti] = saved;
                                        continue;
                                    }
                                    proxy = wa_fir_proxy(
                                        base + off, doth + off,
                                        slen, taps[0], taps[1],
                                        taps[2], best,
                                        tap_limit);
                                    if (proxy < best) {
                                        best = proxy;
                                        improved = 1;
                                    } else {
                                        taps[ti] = saved;
                                    }
                                }
                        }
                    }
                    wa_seg[cand * 2 + fform][sg * 3] = taps[0];
                    wa_seg[cand * 2 + fform][sg * 3 + 1] = taps[1];
                    wa_seg[cand * 2 + fform][sg * 3 + 2] = taps[2];
                }
                /* Side-range gate as for mode 18, per
                 * segment tap set. */
                for (i = 0; i < n && ok; i++) {
                    const int *tp =
                        wa_seg[cand * 2 + fform] + 3 * (i >> 12);
                    if ((tp[0] < 0 ? -tp[0] : tp[0]) +
                            (tp[1] < 0 ? -tp[1] : tp[1]) +
                            (tp[2] < 0 ? -tp[2] : tp[2]) >
                        128) {
                        int64_t lo =
                            -((int64_t)1 <<
                              ai->bits_per_sample);
                        int64_t hi = -lo - 1;
                        int64_t side =
                            (int64_t)oth[i] -
                            floor_shift(
                                (int64_t)tp[0] * base[i] +
                                    (int64_t)tp[1] *
                                        (i == 0 ? 0
                                                : base[i - 1]) +
                                    (int64_t)tp[2] *
                                        (i + 1 == n
                                             ? 0
                                             : base[i + 1]),
                                7);
                        if (side < lo || side > hi)
                            ok = 0;
                    }
                }
                if (!ok)
                    continue;
                seg_proxy = wa_fir_seg_proxy(
                    base, doth, n, wa_seg[cand * 2 + fform],
                    wa_best_proxy[2 + fform], tap_limit);
                if (seg_proxy < wa_best_proxy[2 + fform]) {
                    wa_delta[4 + cand * 2 + fform] =
                        wa_best_proxy[2 + fform] - seg_proxy;
                    wa_form[8 + cand * 2 + fform] = 0;
                }
            }
        }
        if (allow_level >= 15)
            wa_side15 = (int32_t *)malloc(
                2 * n * sizeof(int32_t));
    }
    max_coupling = ch_count == 2
                       ? (allow_level >= 17 &&
                                  (wa_form[8] <= 255 ||
                                   wa_form[9] <= 255 ||
                                   wa_form[10] <= 255 ||
                                   wa_form[11] <= 255)
                              ? 15
                          : allow_level >= 16 &&
                                  (wa_form[4] <= 255 ||
                                   wa_form[5] <= 255 ||
                                   wa_form[6] <= 255 ||
                                   wa_form[7] <= 255)
                              ? 11
                          : allow_level >= 15 &&
                                  (wa_form[2] <= 255 ||
                                   wa_form[3] <= 255)
                              ? 7
                          : (wa_form[0] <= 64 ||
                             wa_form[1] <= 64) &&
                                    allow_level >= 13 && n >= 2
                              ? 5
                              : allow_v2 ? 3 : 1)
                       : 0;
    /* Level 18 (payload v19, entropy mode 20): a second
     * pass over the couplings trialling the same
     * substream formats with pc-to-11 contexts (mode 6
     * for the mode 5 layout, mode 7 for mode 4), exact-
     * chosen against the level-17 result of the first
     * pass, so a level-18 frame never regresses against
     * level 17 and levels 0-17 are byte-identical. The
     * extended header (0x40 | coupling, mode byte 20,
     * sub-mode byte) is two bytes longer; trial bounds
     * account for it through tpos. Caches keyed by
     * acache_mode (20 + trial mode in this pass) keep
     * the pc11 intervals/bytes apart from the pc7 ones;
     * residual, extra-candidate, segment-candidate and
     * pitch-lag/prep caches are context-independent. */
    for (pass20 = 0; pass20 < (allow_level >= 18 ? 2 : 1);
         pass20++)
    for (coupling = 0; coupling <= max_coupling; coupling++) {
        /* Per-form gate: a weighted form whose side
         * channel fell outside depth+1 (see above) is
         * not trialled at all. */
        if (coupling >= 4 &&
            wa_form[coupling - 4] > (coupling >= 6 ? 255 : 64))
            continue;
        /* Exact skip (v0.79): when the fine-gain side
         * stream is identical to the mode-15 side stream
         * of the same form (always when the fine gain is
         * 4x the coarse gain; also when the base channel
         * is small enough that the floors agree), every
         * inner-mode payload of coupling 6/7 is the
         * corresponding coupling 4/5 payload plus the
         * 2 extra header bytes (form + i16 gain against
         * i8 gain), with the same base and side
         * substreams. Coupling 4/5 was trialled earlier
         * under a trial_cap and adapt_total at least as
         * large as the current ones (best_total is fixed
         * after coupling 3 and adapt_total only shrinks),
         * so each such payload either already set
         * adapt_total at most its coupling-4/5 length,
         * or failed to beat the then-current bound; the
         * 2-bytes-longer coupling-6/7 payload therefore
         * cannot strictly beat the current adapt_total
         * or trial_cap, and skipping it leaves the
         * emitted payload byte-identical. Caches the
         * skipped trials would have populated hold exact
         * per-stream values and are regenerated
         * identically if a later coupling needs them. */
        if (coupling >= 6 && coupling <= 7 &&
            wa_side15_valid[coupling - 6] &&
            wa_form[coupling - 4] ==
                4 * wa_form[coupling - 6])
            continue;
        /* Exact skip (mode 18): a FIR form whose search
         * kept (a128, 0) has the mode 17 side stream and
         * a 1-byte-longer header, so it cannot strictly
         * beat the coupling 6/7 payload already trialled
         * (same argument as the skip above). */
        if (coupling >= 8 && coupling <= 11 &&
            wa_b[coupling - 8] == 0 &&
            wa_c[coupling - 8] == 0 &&
            wa_form[coupling - 4] ==
                wa_form[2 + ((coupling - 8) & 1)])
            continue;
        /* Exact skip: candidate 1 with candidate 0's
         * taps has the identical side stream and header
         * length, trialled earlier. */
        if (coupling >= 10 && coupling <= 11 &&
            wa_form[coupling - 4] ==
                wa_form[coupling - 6] &&
            wa_b[coupling - 8] == wa_b[coupling - 10] &&
            wa_c[coupling - 8] == wa_c[coupling - 10])
            continue;
        /* Mode 18 trial gate (encode cost only; exact
         * choice against the level-15 result is kept, so
         * a gated-out form can only forgo a win): trial
         * a FIR form only when its proxy gain is at
         * least 1024 units (~16 estimated bytes; 256
         * at level 19, see the gate below). A
         * weighted-proximity gate was measured and
         * rejected: the winning live-room frames had
         * no recorded mode 15/17 total (their trials
         * aborted on the adapt_total + 16 cap), so
         * proximity is unobservable exactly where the
         * FIR form leapfrogs. */
        /* Exact skip: segmented candidate 1 with
         * candidate 0's taps has the identical side
         * stream and header length, trialled earlier. */
        if (coupling >= 14 &&
            wa_form[coupling - 6] <= 255 &&
            memcmp(wa_seg[coupling - 12],
                   wa_seg[coupling - 14],
                   ((n + 4095) / 4096) * 3 * sizeof(int)) ==
                0)
            continue;
        /* Level 19 lowers the FIR proxy trial gate to
         * 256/512 units: the first-difference proxy
         * underestimates the finished-payload gain on
         * some frames (v0.90 scout: piano24 6-frame
         * slice -426 B and live_room -40 B from forms
         * the 1024/2048 gate skipped, all of it already
         * captured at 256/512; removing the gate
         * entirely gained nothing more on those
         * slices). Exact choice against the level-18
         * result is kept, so a level-19 frame never
         * regresses; levels 0-18 keep the old gate and
         * are byte-identical. The payload format is
         * unchanged (modes 18/19/20 already defined),
         * so container v45 and every earlier decoder
         * are unaffected. */
        if (coupling >= 8 &&
            wa_delta[coupling - 8] <
                (allow_level >= 19
                     ? (coupling >= 12 ? 512 : 256)
                     : (coupling >= 12 ? 2048 : 1024)))
            continue;
        int p, c, combo;
        size_t coupling_best = 0;
        if (ch_count == 2) {
            apply_coupling(chan, work, n, coupling,
                           coupling >= 4 && coupling <= 11
                               ? wa_form[coupling - 4]
                               : 32,
                           coupling >= 8 && coupling <= 11
                               ? wa_b[coupling - 8]
                               : 0,
                           coupling >= 8 && coupling <= 11
                               ? wa_c[coupling - 8]
                               : 0,
                           coupling >= 12
                               ? wa_seg[coupling - 12]
                               : NULL);
            if ((coupling == 4 || coupling == 5) &&
                wa_side15 != NULL) {
                memcpy(wa_side15 + (size_t)(coupling - 4) * n,
                       work + n, n * sizeof(int32_t));
                wa_side15_valid[coupling - 4] = 1;
            } else if (coupling >= 6 && coupling <= 7 &&
                       wa_side15_valid[coupling - 6] &&
                       memcmp(work + n,
                              wa_side15 +
                                  (size_t)(coupling - 6) * n,
                              n * sizeof(int32_t)) == 0) {
                continue;
            }
        } else {
            memcpy(work, chan,
                   (size_t)ch_count * n * sizeof(int32_t));
        }
        if (resid_done != NULL)
            memset(resid_done, 0,
                   (size_t)nresid_slots * sizeof(int));
        if (resid4_done != NULL)
            memset(resid4_done, 0,
                   (size_t)nresid_slots * sizeof(int));
        for (c = 0; c < ch_count; c++) {
            int depth = ai->bits_per_sample +
                        (coupling && c == 1 ? 1 : 0);
            int data_id = ch_count == 2
                              ? stereo_data_id(coupling, c)
                              : -1;
            if (data_id >= 0 && cost_cached[data_id]) {
                costs[c] = cost_cache[data_id];
                continue;
            }
            ws.want_hann64 = allow_level >= 4;
            if (cost_channel_all(work + (size_t)c * n, n, depth,
                                 pmax, allow_v2, &ws,
                                 &costs[c], 0) != 0)
                goto fail;
            if (data_id >= 0) {
                cost_cache[data_id] = costs[c];
                cost_cached[data_id] = 1;
                if (ws.hann_r_valid) {
                    memcpy(hann_r_cache[data_id], ws.hann_r,
                           sizeof(ws.hann_r));
                    hann_r_cached[data_id] = 1;
                }
            }
        }
        /* Visit order: coupling, then partition orders, then
         * context Rice; strict-< keeps the earliest on ties,
         * so with allow_v2 = 0 this is exactly the v0.47
         * choice and output. */
        for (combo = 0; combo <= pmax + (allow_v2 ? 1 : 0);
             combo++) {
            size_t total = 1 + uvarint_len((uint32_t)n);
            int ok = 1, entropy = combo > pmax ? 1 : 0;
            p = entropy ? 0 : combo;
            for (c = 0; c < ch_count; c++) {
                const chan_choice *ch =
                    entropy ? &costs[c].best_ctx
                            : &costs[c].best[p];
                if (entropy ? !costs[c].have_ctx
                            : !costs[c].have[p]) {
                    ok = 0;
                    break;
                }
                total += ch->header_bytes +
                         (size_t)((ch->bits + 7) / 8);
            }
            if (ok && (coupling_best == 0 || total < coupling_best))
                coupling_best = total;
            if (ok && coupling <= 3 &&
                (!have_best || total < best_total)) {
                have_best = 1;
                best_total = total;
                best_coupling = coupling;
                best_p = p;
                best_entropy = entropy;
                for (c = 0; c < ch_count; c++)
                    best_choices[c] =
                        entropy ? costs[c].best_ctx
                                : costs[c].best[p];
            }
        }
        /* Skip the trial when this coupling's best v1/v2
         * total is more than twice the overall best: the
         * adaptive mode's largest measured gain is ~50%
         * (transient), so it cannot win from there, and
         * skipping saves the trial encodes on losing
         * couplings. This only ever forgoes a possible
         * adaptive win; the emitted payload is still the
         * exact best of everything actually encoded. */
        /* Trial order: at level 4 the mode 3 and mode 2
         * trials run first exactly as at level 3 (so their
         * result is reproduced bit-for-bit), then mode 4
         * exact-chooses against it; a level-4 frame can
         * therefore never regress against level 3. Levels
         * 5 and 6 append the mode 5 and mode 6
         * (segmented Rice) trials the same way; levels
         * 7 and 8 append the wasted-bits adaptive modes
         * 7 (mode 5 contexts) and 8 (mode 4 contexts);
         * level 9 appends modes 9 (mode 5 contexts) and
         * 10 (mode 4 contexts), the same wasted-bits
         * substreams with the standard predictor
         * candidates costed on the shifted stream. */
        int trial_modes[20];
        int ntrial_modes = 0, tmi;
        if (pass20) {
            /* Mode 20 sub-modes trialled: the adaptive
             * formats whose contexts pc11 refines. Modes
             * 8/12 are defined by the format but not
             * trialled (wasted-shifted residuals rarely
             * reach pc > 7; mode 13/16 cover mode 12). */
            if (coupling >= 4) {
                trial_modes[ntrial_modes++] = 4;
                trial_modes[ntrial_modes++] = 11;
                trial_modes[ntrial_modes++] = 13;
                trial_modes[ntrial_modes++] = 5;
                trial_modes[ntrial_modes++] = 14;
                trial_modes[ntrial_modes++] = 16;
            } else {
                trial_modes[ntrial_modes++] = 4;
                trial_modes[ntrial_modes++] = 5;
                trial_modes[ntrial_modes++] = 11;
                trial_modes[ntrial_modes++] = 13;
                trial_modes[ntrial_modes++] = 14;
                trial_modes[ntrial_modes++] = 16;
            }
        } else if (coupling >= 4) {
            trial_modes[ntrial_modes++] = 4;
            trial_modes[ntrial_modes++] = 11;
            trial_modes[ntrial_modes++] = 13;
            if (allow_level >= 14) {
                /* Inner mode 16 pitch variants. The
                 * other inner modes the format allows
                 * (5/8/12/14) measured only ~43 suite
                 * bytes at v0.73 alone, but they also
                 * cover weighted frames where mode 16
                 * loses; exact-chosen, so no regression. */
                trial_modes[ntrial_modes++] = 5;
                trial_modes[ntrial_modes++] = 8;
                trial_modes[ntrial_modes++] = 12;
                trial_modes[ntrial_modes++] = 14;
                trial_modes[ntrial_modes++] = 16;
            }
        } else {
        if (allow_level >= 3)
            trial_modes[ntrial_modes++] = 3;
        trial_modes[ntrial_modes++] = 2;
        if (allow_level >= 4)
            trial_modes[ntrial_modes++] = 4;
        if (allow_level >= 5)
            trial_modes[ntrial_modes++] = 5;
        if (allow_level >= 6)
            trial_modes[ntrial_modes++] = 6;
        if (allow_level >= 7)
            trial_modes[ntrial_modes++] = 7;
        if (allow_level >= 8)
            trial_modes[ntrial_modes++] = 8;
        if (allow_level >= 9) {
            trial_modes[ntrial_modes++] = 9;
            trial_modes[ntrial_modes++] = 10;
        }
        if (allow_level >= 10)
            trial_modes[ntrial_modes++] = 11;
        if (allow_level >= 11)
            trial_modes[ntrial_modes++] = 12;
        if (allow_level >= 12)
            trial_modes[ntrial_modes++] = 13;
        if (allow_level >= 13)
            trial_modes[ntrial_modes++] = 14;
        if (allow_level >= 14) {
            trial_modes[ntrial_modes++] = 16;
        }
        }
        for (tmi = 0; tmi < ntrial_modes; tmi++)
        if (1) {
            int trial_mode = trial_modes[tmi];
            int acache_mode = pass20 ? 20 + trial_mode
                              : trial_mode == 9 ? 7
                              : trial_mode == 10 ? 8
                                                 : trial_mode;
        if (allow_level >= 2 && adapt_trial != NULL &&
            have_best && coupling_best <= best_total * 2) {
            /* Trial the adaptive mode for this coupling with
             * each channel's best context-Rice and best
             * partitioned-Rice predictors (deduplicated),
             * keeping the smaller finished substream per
             * channel. The trial is capped at the best v1/v2
             * total so far: anything not below it can never
             * win, and the arithmetic encoder aborts on the
             * cap instead of coding a losing frame in full. */
            size_t tpos = 1 + (pass20 ? 2 : 0) +
                          uvarint_len((uint32_t)n) +
                          (coupling >= 12
                               ? 6 * ((n + 4095) / 4096) + 1
                           : coupling >= 8 ? 7
                           : coupling >= 6 ? 4
                           : coupling >= 4 ? 2 : 0);
            /* An adaptive payload at or above the PCM size
             * is never chosen by the caller, so cap the
             * trial there too (noise-like frames abort the
             * trial at the PCM bound instead of coding a
             * losing frame in full). */
            size_t trial_cap = best_total < out_cap ? best_total
                                                    : out_cap;
            if (trial_cap > pcm_len)
                trial_cap = pcm_len;
            /* Only a strictly smaller adaptive payload can
             * replace the best one so far, so cap the trial
             * near there too: a losing trial aborts on the
             * cap instead of coding the frame in full. The
             * +4 per channel is the headroom
             * encode_channel_adaptive needs for its reserved
             * length uvarint (the finished substream is up
             * to 4 bytes shorter than the space it writes
             * through), so a trial that would finish below
             * adapt_total still fits; acceptance below
             * still requires tpos < adapt_total. */
            if (adapt_total != 0 &&
                trial_cap > adapt_total + 4 * (size_t)ch_count)
                trial_cap = adapt_total + 4 * (size_t)ch_count;
            /* A winning trial must finish strictly below
             * trial_cap and strictly below adapt_total (if
             * set); bound is that strict limit. */
            size_t bound = trial_cap;
            if (adapt_total != 0 && adapt_total < bound)
                bound = adapt_total;
            /* Each remaining channel substream is at
             * least 3 bytes (the rem_min invariant
             * below), so a trial that cannot finish
             * strictly below bound even at that minimum
             * is skipped before any candidate-pool
             * generation. The uncached path would skip
             * every candidate on its win bound and fail
             * the trial; the only state it could have
             * populated is deterministic per-stream
             * caches (extras, waste, shifted costing),
             * regenerated identically when next needed,
             * so the payload is byte-identical. */
            int ok = bound > tpos + 3 * (size_t)ch_count;
            if (ok) {
                /* Payload v5 (mode 4): partition-order field
                 * 1 with entropy field 3; payload v6 (mode
                 * 5): field 2; payload v7 (mode 6): field
                 * 3. Older decoders reject each because they
                 * require a smaller field when bit 6 is
                 * set. Payload v8 (mode 7): field 0 with
                 * entropy field 1; payload v9 (mode 8):
                 * field 0 with entropy field 0; older
                 * decoders reject each because at field 0
                 * they require a larger entropy field.
                 * Payload v10 (modes 9/10): partition-order
                 * field 1 with entropy field 1 (mode 9) or
                 * 0 (mode 10); a v9 decoder rejects each
                 * because at field 1 it requires entropy
                 * field 3. Payload v11 (mode 11,
                 * segmented-adaptive): partition-order
                 * field 2 with entropy field 2; a v10
                 * decoder rejects it because at field 2
                 * it requires entropy field 3. */
                if (pass20) {
                    adapt_trial[0] = (uint8_t)(
                        0x40u |
                        (coupling >= 8
                             ? (unsigned)(coupling & 1) + 1u
                         : coupling >= 4 ? 0u
                                         : (unsigned)coupling));
                    adapt_trial[1] = 20;
                    adapt_trial[2] = (uint8_t)(
                        coupling >= 12 ? 19
                        : coupling >= 8 ? 18
                        : coupling >= 6 ? 17
                        : coupling >= 4 ? 15
                                        : trial_mode);
                } else
                adapt_trial[0] =
                    coupling >= 12
                        ? (uint8_t)((((coupling - 12) & 1) +
                                     1) |
                                    (1u << 2) | (2u << 4) |
                                    0xc0u)
                    : coupling >= 8
                        ? (uint8_t)((((coupling - 8) & 1) + 1) |
                                    (2u << 2) | (1u << 4) |
                                    0xc0u)
                    : coupling >= 6
                        ? (uint8_t)((1u << 2) | (2u << 4) |
                                    0xc0u)
                    : coupling >= 4
                        ? (uint8_t)((2u << 2) | (1u << 4) |
                                    0xc0u)
                    : trial_mode >= 16
                        ? (uint8_t)(coupling | (3u << 2) |
                                    0xc0u)
                    : trial_mode == 14
                        ? (uint8_t)(coupling | (2u << 2) |
                                    0xc0u)
                    : trial_mode == 13
                        ? (uint8_t)(coupling | (3u << 2) |
                                    (1u << 4) | 0xc0u)
                    : trial_mode == 12
                        ? (uint8_t)(coupling | (3u << 2) |
                                    (2u << 4) | 0xc0u)
                    : trial_mode == 11
                        ? (uint8_t)(coupling | (2u << 2) |
                                    (2u << 4) | 0xc0u)
                    : trial_mode == 10
                        ? (uint8_t)(coupling | (1u << 2) |
                                    0xc0u)
                    : trial_mode == 9
                        ? (uint8_t)(coupling | (1u << 2) |
                                    (1u << 4) | 0xc0u)
                    : trial_mode == 8
                        ? (uint8_t)(coupling | 0xc0u)
                    : trial_mode == 7
                        ? (uint8_t)(coupling | (1u << 4) | 0xc0u)
                    : trial_mode >= 4
                        ? (uint8_t)(coupling |
                                    ((unsigned)(trial_mode - 3) << 2) |
                                    (3u << 4) | 0xc0u)
                        : (uint8_t)(coupling |
                                    ((unsigned)trial_mode << 4) |
                                    0xc0u);
                write_uvarint(adapt_trial + 1 +
                              (pass20 ? 2 : 0), (uint32_t)n);
                if (coupling >= 12) {
                    /* Mode 19: i16 LE gains a, b, c per
                     * 4096-sample segment (form in the
                     * header coupling bits), inner mode
                     * byte. */
                    size_t hp = 1 + (pass20 ? 2 : 0) +
                                uvarint_len((uint32_t)n);
                    size_t nseg = (n + 4095) / 4096, sg;
                    int ti;
                    for (sg = 0; sg < nseg; sg++)
                        for (ti = 0; ti < 3; ti++) {
                            int g = wa_seg[coupling - 12]
                                          [sg * 3 + ti];
                            adapt_trial[hp] = (uint8_t)g;
                            adapt_trial[hp + 1] =
                                (uint8_t)((unsigned)g >> 8);
                            hp += 2;
                        }
                    adapt_trial[hp] =
                        (uint8_t)(trial_mode >= 16 ? 16
                                                   : trial_mode);
                } else if (coupling >= 8) {
                    /* Mode 18: i16 LE gains a, b, c (form
                     * in the header coupling bits), inner
                     * mode byte. */
                    size_t hp = 1 + (pass20 ? 2 : 0) +
                                uvarint_len((uint32_t)n);
                    int wa = wa_form[coupling - 4];
                    int wb = wa_b[coupling - 8];
                    int wc = wa_c[coupling - 8];
                    adapt_trial[hp] = (uint8_t)wa;
                    adapt_trial[hp + 1] =
                        (uint8_t)((unsigned)wa >> 8);
                    adapt_trial[hp + 2] = (uint8_t)wb;
                    adapt_trial[hp + 3] =
                        (uint8_t)((unsigned)wb >> 8);
                    adapt_trial[hp + 4] = (uint8_t)wc;
                    adapt_trial[hp + 5] =
                        (uint8_t)((unsigned)wc >> 8);
                    adapt_trial[hp + 6] =
                        (uint8_t)(trial_mode >= 16 ? 16
                                                   : trial_mode);
                } else if (coupling >= 6) {
                    /* Mode 17: form byte, i16 LE gain
                     * a/128, inner mode byte. */
                    size_t hp = 1 + (pass20 ? 2 : 0) +
                                uvarint_len((uint32_t)n);
                    int wa = wa_form[coupling - 4];
                    adapt_trial[hp] = (uint8_t)(coupling - 6);
                    adapt_trial[hp + 1] = (uint8_t)wa;
                    adapt_trial[hp + 2] =
                        (uint8_t)((unsigned)wa >> 8);
                    adapt_trial[hp + 3] =
                        (uint8_t)(trial_mode >= 16 ? 16
                                                   : trial_mode);
                } else if (coupling >= 4) {
                    size_t hp = 1 + (pass20 ? 2 : 0) +
                                uvarint_len((uint32_t)n);
                    adapt_trial[hp] = (uint8_t)(
                        ((coupling - 4) << 7) |
                        (wa_form[coupling - 4] + 64));
                    adapt_trial[hp + 1] =
                        (uint8_t)(trial_mode >= 16 ? 16
                                                   : trial_mode);
                }
            }
            if (ok && trial_mode >= 7 && trial_mode <= 10) {
                /* Modes 7/8 (wasted-bits adaptive) can only
                 * beat the earlier-mode result when some
                 * channel of this coupling actually has
                 * wasted low bits; with waste 0 everywhere
                 * they are mode 5/4 plus a prefix byte per
                 * channel. Modes 9/10 additionally need a
                 * channel whose shifted depth is at most 8:
                 * that is where costing the standard
                 * candidates on the unshifted stream picks
                 * badly (measured v0.66: -6..-7% on
                 * 8-in-16 material from the shifted pool,
                 * ~0 at shifted depth 10 and above), and
                 * gating there keeps the extra shifted
                 * costing off material it cannot help.
                 * Waste values are cached per distinct
                 * channel stream; the uncached mode 7/8
                 * scan exits on the first odd sample, so
                 * non-wasted material usually fails fast. */
                int any_waste = 0, cc;
                for (cc = 0; cc < ch_count && !any_waste; cc++) {
                    const int32_t *cx = work + (size_t)cc * n;
                    int cdepth = ai->bits_per_sample +
                                 (coupling && cc == 1 ? 1 : 0);
                    int data_id = ch_count == 2
                                      ? stereo_data_id(coupling,
                                                       cc)
                                      : -1;
                    /* The mono cache slot is only valid for
                     * a single channel; wider channel counts
                     * have no data_id and compute directly. */
                    int cw = data_id >= 0
                                 ? waste_cache[data_id]
                             : ch_count == 1 ? mono_waste
                                             : -1;
                    if (cw < 0 && trial_mode >= 9) {
                        cw = channel_waste(cx, n, cdepth);
                        if (data_id >= 0)
                            waste_cache[data_id] = cw;
                        else if (ch_count == 1)
                            mono_waste = cw;
                    }
                    if (cw >= 0) {
                        any_waste = trial_mode >= 9
                                        ? (cw >= 1 &&
                                           cdepth - cw <= 8)
                                        : cw >= 1;
                    } else {
                        size_t ii;
                        int odd = 0;
                        for (ii = 0; ii < n; ii++) {
                            if (cx[ii] & 1) {
                                odd = 1;
                                break;
                            }
                        }
                        any_waste = !odd;
                    }
                }
                if (!any_waste)
                    ok = 0;
            }
            for (c = 0; c < ch_count && ok; c++) {
                if (tpos + 3 * (size_t)(ch_count - c) >=
                    bound) {
                    ok = 0;
                    break;
                }
                int depth = ai->bits_per_sample +
                            (coupling && c == 1 ? 1 : 0);
                /* Modes 9/10: standard candidates costed on
                 * the shifted stream for channels whose
                 * shifted depth is at most 8 (see the gate
                 * above); other channels keep the unshifted
                 * pool, exactly as modes 7/8. The extra
                 * candidates stay the unshifted ones in
                 * both cases (measured v0.66: they carry
                 * none of the shifted-pool gain). On any
                 * allocation/costing failure the unshifted
                 * pool is used; exact choice against the
                 * level-8 result still protects the frame. */
                const chan_costs *std_costs = &costs[c];
                chan_costs local_shift_costs;
                int local_shift_cached = 0;
                int shift_pool = 0;
                /* Mode 11 discards the shifted costing
                 * (its candidates are the segment variants
                 * below), so gate the pool to modes 9/10;
                 * byte-identical, it only skips the work. */
                if ((trial_mode >= 9 && trial_mode <= 10) ||
                    trial_mode >= 12) {
                    int data_id = ch_count == 2
                                      ? stereo_data_id(coupling,
                                                       c)
                                      : -1;
                    int cw = data_id >= 0
                                 ? waste_cache[data_id]
                             : ch_count == 1 ? mono_waste
                                             : -1;
                    if (cw < 0) {
                        cw = channel_waste(work + (size_t)c * n,
                                           n, depth);
                        if (data_id >= 0)
                            waste_cache[data_id] = cw;
                        else if (ch_count == 1)
                            mono_waste = cw;
                    }
                    if (cw >= 1 && depth - cw <= 8) {
                        chan_costs *cache =
                            data_id >= 0
                                ? &shift_cost_cache[data_id]
                            : ch_count == 1
                                ? &mono_shift_costs
                                : &local_shift_costs;
                        int *cached =
                            data_id >= 0
                                ? &shift_cost_cached[data_id]
                            : ch_count == 1
                                ? &mono_shift_cached
                                : &local_shift_cached;
                        if (!*cached) {
                            int32_t *shifted =
                                (int32_t *)malloc(
                                    n * sizeof(int32_t));
                            if (shifted != NULL) {
                                size_t ii;
                                int hann_valid =
                                    ws.hann_r_valid;
                                for (ii = 0; ii < n; ii++)
                                    shifted[ii] =
                                        work[(size_t)c * n +
                                             ii] >>
                                        cw;
                                ws.want_hann64 = 0;
                                if (cost_channel_all(
                                        shifted, n,
                                        depth - cw, pmax, 1,
                                        &ws, cache, 0) == 0)
                                    *cached = 1;
                                ws.hann_r_valid = hann_valid;
                                free(shifted);
                            }
                        }
                        if (*cached) {
                            std_costs = cache;
                            shift_pool = 1;
                        }
                    }
                }
                adapt_cand candv[12];
                const adapt_cand *cand[12];
                size_t best_w = 0;
                int ci, ncand = 0;
                {
                    const chan_choice *std_cand[5];
                    int nstd = 0, si;
                    std_cand[nstd++] = std_costs->have_ctx
                                           ? &std_costs->best_ctx
                                           : NULL;
                /* Noise-like coupling (best v1/v2 at or
                 * above PCM): one trial predictor is
                 * enough to tell whether the adaptive mode
                 * can beat PCM at all. */
                    std_cand[nstd++] =
                        ((coupling_best < pcm_len ||
                          (trial_mode >= 7 &&
                           adapt_total != 0 &&
                           adapt_total < pcm_len)) &&
                         std_costs->have[pmax])
                            ? &std_costs->best[pmax]
                            : NULL;
                /* Mode 3 also trials the best predictor of
                 * each coarser partition order whose Rice
                 * total is within 1.5x of the context-Rice
                 * best: the Rice-optimal predictor is not
                 * always adaptive-optimal (measured v0.51:
                 * piano -3.2% at 44.1k from a coarser-
                 * partition predictor, most other signals
                 * unchanged after deduplication). Mode 2
                 * keeps the original two candidates, so a
                 * level-3 encode's mode-2 trial reproduces
                 * the payload-v3 result exactly. */
                    if (coupling_best < pcm_len &&
                        trial_mode == 3) {
                        int pp;
                        for (pp = 0; pp < pmax; pp++)
                            std_cand[nstd++] =
                                (costs[c].have[pp] &&
                                 costs[c].have_ctx &&
                                 costs[c].best_total[pp] * 2 <=
                                     costs[c].best_ctx_total * 3)
                                    ? &costs[c].best[pp]
                                    : NULL;
                    }
                    for (si = 0; si < nstd; si++) {
                        if (std_cand[si] == NULL) {
                            cand[ncand++] = NULL;
                            continue;
                        }
                        memset(&candv[ncand], 0,
                               sizeof(candv[ncand]));
                        candv[ncand].type = std_cand[si]->type;
                        candv[ncand].order = std_cand[si]->order;
                        candv[ncand].shift = std_cand[si]->shift;
                        memcpy(candv[ncand].coef,
                               std_cand[si]->coef,
                               sizeof(std_cand[si]->coef));
                        cand[ncand] = &candv[ncand];
                        ncand++;
                    }
                    /* Mode 4 extra predictor candidates.
                     * For modes 9/10 the extras are the
                     * unshifted ones, generated and gated
                     * against the unshifted standard
                     * candidate exactly as in modes 4/5/7/8,
                     * so the cached sets are shared. When
                     * the shifted pool is on but there is no
                     * unshifted context-Rice candidate to
                     * gate against, the extras are skipped
                     * rather than gating them against the
                     * shifted candidate and caching that set
                     * under the unshifted key (the stereo
                     * cache is keyed by stream only): modes
                     * 4/5/7/8 trial no extras at all in that
                     * case, since cand[0] is NULL there. With
                     * the current depths that case cannot
                     * arise -- the fixed type-0 candidate
                     * always yields a valid context-Rice
                     * costing (max zigzag <= 2^25 against
                     * the 4096 quotient cap at k = 15) -- so
                     * this only keeps the pool definition
                     * consistent if the depth range ever
                     * grows, and output is byte-identical. */
                    adapt_cand extra_std_v;
                    const adapt_cand *extra_std = cand[0];
                    if (shift_pool && costs[c].have_ctx) {
                        memset(&extra_std_v, 0,
                               sizeof(extra_std_v));
                        extra_std_v.type =
                            costs[c].best_ctx.type;
                        extra_std_v.order =
                            costs[c].best_ctx.order;
                        extra_std_v.shift =
                            costs[c].best_ctx.shift;
                        memcpy(extra_std_v.coef,
                               costs[c].best_ctx.coef,
                               sizeof(costs[c].best_ctx.coef));
                        extra_std = &extra_std_v;
                    }
                    if ((trial_mode >= 4 && trial_mode != 6 &&
                         trial_mode != 11 &&
                         trial_mode != 14) &&
                        (coupling_best < pcm_len ||
                         (trial_mode >= 7 &&
                          adapt_total != 0 &&
                          adapt_total < pcm_len)) &&
                        ncand > 0 &&
                        cand[0] != NULL &&
                        (!shift_pool || costs[c].have_ctx)) {
                        int data_id0 = ch_count == 2
                                           ? stereo_data_id(
                                                 coupling, c)
                                           : -1;
                        extra_cands local_extra;
                        const extra_cands *ec;
                        if (data_id0 >= 0) {
                            if (!extra_cache[data_id0].done)
                                gen_extra_candidates(
                                    work + (size_t)c * n, n,
                                    depth, extra_std, ws.win,
                                    hann_r_cached[data_id0]
                                        ? hann_r_cache[data_id0]
                                        : NULL,
                                    allow_level >= 20 ? 4 : 3,
                                allow_level >= 21,
                                    &extra_cache[data_id0]);
                            ec = &extra_cache[data_id0];
                        } else if (ch_count == 1) {
                            if (!mono_extra.done ||
                                mono_extra_key.type !=
                                    extra_std->type ||
                                mono_extra_key.order !=
                                    extra_std->order ||
                                mono_extra_key.shift !=
                                    extra_std->shift ||
                                memcmp(mono_extra_key.coef,
                                       extra_std->coef,
                                       sizeof(extra_std->coef)) !=
                                    0) {
                                memset(&mono_extra, 0,
                                       sizeof(mono_extra));
                                gen_extra_candidates(
                                    work + (size_t)c * n, n,
                                    depth, extra_std, ws.win,
                                    ws.hann_r_valid ? ws.hann_r
                                                    : NULL,
                                    allow_level >= 20 ? 4 : 3,
                                allow_level >= 21,
                                    &mono_extra);
                                mono_extra_key = *extra_std;
                            }
                            ec = &mono_extra;
                        } else {
                            memset(&local_extra, 0,
                                   sizeof(local_extra));
                            gen_extra_candidates(
                                work + (size_t)c * n, n, depth,
                                extra_std, ws.win,
                                NULL,
                                allow_level >= 20 ? 4 : 3,
                                allow_level >= 21,
                                &local_extra);
                            ec = &local_extra;
                        }
                        for (si = 0; si < ec->n; si++) {
                            candv[ncand] = ec->cand[si];
                            cand[ncand] = &candv[ncand];
                            ncand++;
                        }
                    }
                }
                /* Mode 6 trials segmented-Rice variants
                 * instead of predictor candidates; ci is
                 * the variant: 0/1 = 4096/8192-sample
                 * segments, 2/3 = the same on samples
                 * shifted right by the channel's wasted
                 * low bits (only when every sample is a
                 * multiple of 2^waste, waste >= 1; the
                 * shifted depth is depth - waste). The
                 * wasted variants also run when the
                 * unshifted best is at or above PCM --
                 * that is exactly the upconverted case
                 * they exist for -- and at any frame size
                 * (one segment is plain Rice). Segment
                 * candidates are generated lazily on a
                 * cache miss and cached per distinct
                 * channel stream. */
                size_t seg_len_v[4] = { 4096, 8192, 4096,
                                        8192 };
                int pitch_lags[64] = { 0 };
                int pitch_lags_done = 0;
                /* Mode 16 variant lag state (per channel
                 * trial): variant 0 = 2048-sample
                 * segments, lag <= 1024; variant 1 =
                 * 4096-sample segments, lag <= 2048.
                 * Candidate 0 searches, the rest reuse,
                 * as modes 12/13. */
                int pitch_lags16[2][128] = { { 0 }, { 0 } };
                int pitch_lags16_done[2] = { 0, 0 };
                /* Candidate whose residuals the lags
                 * above were searched on (pitch cache
                 * key); set when the lags are
                 * established, by search or lag-cache
                 * copy. */
                const adapt_cand *lag_src_pitch = NULL;
                const adapt_cand *lag_src16[2] = { NULL,
                                                   NULL };
                seg_cands seg_local[4];
                int seg_valid[4] = { 0, 0, 0, 0 };
                int seg_waste = 0;
                int32_t *seg_shifted = NULL;
                int adapt_waste = 0;
                int32_t *adapt_shifted = NULL;
                if (trial_mode == 6 || trial_mode == 11 ||
                    trial_mode == 14) {
                    int v;
                    const int32_t *cx = work + (size_t)c * n;
                    size_t ii;
                    seg_waste = depth - 2;
                    for (ii = 0; ii < n && seg_waste > 0;
                         ii++) {
                        uint32_t u = cx[ii] < 0
                                         ? (uint32_t)-cx[ii]
                                         : (uint32_t)cx[ii];
                        int tz = u == 0 ? depth
                                        : ctz64(u);
                        if (tz < seg_waste)
                            seg_waste = tz;
                    }
                    memset(&candv[10], 0, sizeof(candv[10]));
                    candv[10].type = 7;
                    cand[0] = &candv[10];
                    cand[1] = &candv[10];
                    cand[2] = &candv[10];
                    cand[3] = &candv[10];
                    ncand = 4;
                    for (v = 0; v < 4; v++) {
                        /* Segment count is ceil(n / seg_len);
                         * floor division let n = 262145 keep
                         * seg_len 4096 -> 65 segments into
                         * 64-entry arrays (pre-existing OOB,
                         * fixed v0.69; output changes only
                         * where it previously crashed). */
                        while ((n + seg_len_v[v] - 1) /
                                   seg_len_v[v] >
                               AUDIO_SEG_MAX)
                            seg_len_v[v] *= 2;
                        if (v < 2)
                            seg_valid[v] =
                                seg_len_v[v] < n &&
                                coupling_best < pcm_len &&
                                (v == 0 ||
                                 seg_len_v[v] !=
                                     seg_len_v[0]);
                        else
                            seg_valid[v] =
                                seg_waste >= 1 &&
                                (v == 2 ||
                                 (seg_len_v[v] !=
                                      seg_len_v[2] &&
                                  seg_len_v[2] < n));
                    }
                }
                if ((trial_mode >= 7 && trial_mode <= 10) ||
                    trial_mode >= 12) {
                    /* Channel waste (capped at depth - 2 as
                     * in the mode 6 wasted form) and the
                     * shifted samples the adaptive coder
                     * runs on. Predictor candidates are the
                     * mode 5 pool from the unshifted costing
                     * (modes 9/10 replace the standard
                     * candidates with shifted-costed ones at
                     * shifted depth <= 8; see above). */
                    const int32_t *cx = work + (size_t)c * n;
                    size_t ii;
                    int data_id = ch_count == 2
                                      ? stereo_data_id(coupling,
                                                       c)
                                      : -1;
                    adapt_waste = data_id >= 0
                                      ? waste_cache[data_id]
                                  : ch_count == 1 ? mono_waste
                                                  : -1;
                    if (adapt_waste < 0) {
                        adapt_waste =
                            channel_waste(cx, n, depth);
                        if (data_id >= 0)
                            waste_cache[data_id] =
                                adapt_waste;
                        else if (ch_count == 1)
                            mono_waste = adapt_waste;
                    }
                    if (adapt_waste > 0) {
                        adapt_shifted = (int32_t *)malloc(
                            n * sizeof(int32_t));
                        if (adapt_shifted == NULL) {
                            ok = 0;
                            ncand = 0;
                        }
                        else
                            for (ii = 0; ii < n; ii++)
                                adapt_shifted[ii] =
                                    cx[ii] >> adapt_waste;
                    }
                }
                /* Exact trial costing (v0.62): cost every
                 * candidate's ideal length, then encode
                 * only candidates that could still win
                 * (see adapt_logtab). Selection rules are
                 * the encode-everything ones: finished
                 * length below bound (w_max_bound here),
                 * write-through delta rejection against
                 * trial_cap, strictly smallest wins with
                 * the earliest candidate on ties. */
                int costed_done = 0;
                if (trial_mode != 6 && trial_mode != 11 &&
                    trial_mode != 14 && trial_mode < 12 &&
                    n <= 262144) {
                    size_t clo[12], chi[12], cw_exact[12];
                    int cdelta_lo[12], cdelta_hi[12];
                    int cdelta_exact[12], cstate[12];
                    int clo_known[12];
                    adapt_cache_entry *cce[12];
                    int64_t *cresid[12], *cresid4[12];
                    int *crdone[12], *cr4done[12];
                    int data_id = ch_count == 2
                                      ? stereo_data_id(coupling,
                                                       c)
                                      : -1;
                    size_t rem_min =
                        3 * (size_t)(ch_count - c - 1);
                    size_t w_max_bound = 0;
                    size_t gbest_hi = 0;
                    int gbest_ci = -1;
                    const int32_t *cx_in =
                        trial_mode >= 7 && adapt_waste > 0
                            ? adapt_shifted
                            : work + (size_t)c * n;
                    int cdepth = trial_mode >= 7
                                     ? depth - adapt_waste
                                     : depth;
                    int cmode = pass20
                                    ? (trial_mode == 5 ? 6 : 7)
                                : trial_mode == 7 ||
                                        trial_mode == 9
                                    ? 5
                                : trial_mode >= 7 ? 4
                                                  : trial_mode;
                    size_t cprefix = trial_mode >= 7 ? 1 : 0;
                    int fallback = 0;
                    costed_done = 1;
                    if (bound >= tpos + rem_min + 4)
                        w_max_bound =
                            bound - 1 - tpos - rem_min;
                    if (w_max_bound < 3)
                        ncand = 0; /* no candidate can win */
                    for (ci = 0; ci < ncand && !fallback; ci++) {
                        int dup = 0, cj;
                        size_t limit;
                        int rc;
                        clo[ci] = chi[ci] = cw_exact[ci] = 0;
                        cdelta_lo[ci] = cdelta_hi[ci] = 0;
                        cdelta_exact[ci] = 0;
                        cstate[ci] = 0;
                        clo_known[ci] = 0;
                        cce[ci] = NULL;
                        cresid[ci] = NULL;
                        cresid4[ci] = NULL;
                        crdone[ci] = NULL;
                        cr4done[ci] = NULL;
                        if (cand[ci] == NULL)
                            continue;
                        for (cj = 0; cj < ci; cj++)
                            if (cand[cj] != NULL &&
                                cand[ci]->type ==
                                    cand[cj]->type &&
                                cand[ci]->order ==
                                    cand[cj]->order &&
                                cand[ci]->shift ==
                                    cand[cj]->shift &&
                                memcmp(cand[ci]->coef,
                                       cand[cj]->coef,
                                       sizeof(cand[0]->coef)) ==
                                    0)
                                dup = 1;
                        if (dup)
                            continue;
                        if (acache != NULL && data_id >= 0) {
                            int ei;
                            for (ei = 0; ei < nacache; ei++) {
                                adapt_cache_entry *e =
                                    &acache[ei];
                                if (e->data_id == data_id &&
                                    e->mode == acache_mode &&
                                    e->variant == 0 &&
                                    e->type == cand[ci]->type &&
                                    e->order ==
                                        cand[ci]->order &&
                                    e->shift ==
                                        cand[ci]->shift &&
                                    memcmp(e->coef,
                                           cand[ci]->coef,
                                           sizeof(e->coef)) ==
                                        0) {
                                    cce[ci] = e;
                                    break;
                                }
                            }
                            if (cce[ci] != NULL &&
                                cce[ci]->w != 0) {
                                clo[ci] = chi[ci] =
                                    cw_exact[ci] = cce[ci]->w;
                                cdelta_lo[ci] =
                                    cdelta_hi[ci] =
                                        cdelta_exact[ci] =
                                            cce[ci]->delta;
                                clo_known[ci] = 1;
                                cstate[ci] =
                                    cw_exact[ci] <= w_max_bound
                                        ? 2
                                        : 0;
                                goto have_interval;
                            }
                            if (cce[ci] != NULL &&
                                w_max_bound <= cce[ci]->lb)
                                continue;
                            if (cce[ci] != NULL &&
                                cce[ci]->clo != 0) {
                                /* Interval proven for this
                                 * stream/candidate/mode in an
                                 * earlier coupling (v0.80,
                                 * encode speed only): the
                                 * interval brackets the true
                                 * length of this stream/
                                 * candidate/mode (all fixed
                                 * by the cache key); a
                                 * partial-lo interval (v0.82)
                                 * depends on the abort bound
                                 * that produced it, but
                                 * selection only needs
                                 * lo <= true <= hi. Selection
                                 * below is
                                 * the interval-first selection
                                 * the re-costed candidate would
                                 * have entered; a candidate the
                                 * old path would have aborted
                                 * on the gbest limit provably
                                 * cannot win (its lo exceeds
                                 * that limit) and the encode
                                 * loop's exact check excludes
                                 * it the same way. Residual
                                 * caches are left unset, so a
                                 * picked candidate re-derives
                                 * its residuals in the trial
                                 * encode, byte-identically. */
                                clo[ci] = cce[ci]->clo;
                                chi[ci] = cce[ci]->chi;
                                cdelta_lo[ci] =
                                    cce[ci]->cdelta_lo;
                                cdelta_hi[ci] =
                                    cce[ci]->cdelta_hi;
                                clo_known[ci] = 1;
                                /* A hit whose lo exceeds
                                 * the gbest limit cannot
                                 * win (v0.83): its true
                                 * length is at least
                                 * gbest_hi, the gbest
                                 * entry is earlier and
                                 * cap-accepted by its
                                 * gbest update check, so
                                 * encoding this entry in
                                 * the pick loop (as
                                 * before) only wasted
                                 * work; re-costing it
                                 * would have aborted on
                                 * that limit. */
                                cstate[ci] =
                                    clo[ci] <= w_max_bound &&
                                            (gbest_ci < 0 ||
                                             clo[ci] < gbest_hi)
                                        ? 1
                                        : 0;
                                goto have_interval;
                            }
                        }
                        /* Residual caches, as in the encode
                         * loop below. */
                        if (resid_cache != NULL && ci < 5 &&
                            trial_mode < 6 &&
                            (trial_mode >= 4 ||
                             cand[ci]->type == 4)) {
                            int slot = c * 5 + ci;
                            if (resid_cache[slot] == NULL)
                                resid_cache[slot] =
                                    (int64_t *)malloc(
                                        n * sizeof(int64_t));
                            if (resid_cache[slot] != NULL) {
                                if (resid_key[slot].type !=
                                        cand[ci]->type ||
                                    resid_key[slot].order !=
                                        cand[ci]->order ||
                                    resid_key[slot].shift !=
                                        cand[ci]->shift ||
                                    memcmp(resid_key[slot].coef,
                                           cand[ci]->coef,
                                           sizeof(resid_key[slot]
                                                      .coef)) !=
                                        0) {
                                    memset(&resid_key[slot], 0,
                                           sizeof(resid_key[slot]));
                                    resid_key[slot].type =
                                        cand[ci]->type;
                                    resid_key[slot].order =
                                        cand[ci]->order;
                                    resid_key[slot].shift =
                                        cand[ci]->shift;
                                    memcpy(resid_key[slot].coef,
                                           cand[ci]->coef,
                                           sizeof(resid_key[slot]
                                                      .coef));
                                    resid_done[slot] = 0;
                                    if (resid4_done != NULL)
                                        resid4_done[slot] = 0;
                                }
                                if (trial_mode < 4) {
                                    cresid[ci] =
                                        resid_cache[slot];
                                    crdone[ci] =
                                        &resid_done[slot];
                                }
                                if (resid4_cache != NULL) {
                                    if (resid4_cache[slot] ==
                                        NULL)
                                        resid4_cache[slot] =
                                            (int64_t *)malloc(
                                                n *
                                                sizeof(int64_t));
                                    if (resid4_cache[slot] !=
                                        NULL) {
                                        cresid4[ci] =
                                            resid4_cache[slot];
                                        cr4done[ci] =
                                            &resid4_done[slot];
                                    }
                                }
                            }
                        }
                        limit = w_max_bound;
                        if (gbest_ci >= 0) {
                            size_t glimit =
                                gbest_hi -
                                (ci > gbest_ci ? 1 : 0);
                            if (glimit < limit)
                                limit = glimit;
                        }
                        if (limit < 3)
                            continue;
                        if (pass20 && v089_fuse &&
                            (trial_mode == 4 ||
                             trial_mode == 5)) {
                            /* Parked pc11 interval from
                             * the pass-0 fused costing
                             * (v0.89, see pc11_iv): enter
                             * interval-first selection
                             * exactly as an adaptive-cache
                             * interval hit above. */
                            int ei11;
                            for (ei11 = 0; ei11 < npc11_iv;
                                 ei11++) {
                                if (pc11_iv[ei11].data_id ==
                                        data_id &&
                                    pc11_iv[ei11].mode ==
                                        acache_mode &&
                                    pc11_iv[ei11].cand.type ==
                                        cand[ci]->type &&
                                    pc11_iv[ei11].cand.order ==
                                        cand[ci]->order &&
                                    pc11_iv[ei11].cand.shift ==
                                        cand[ci]->shift &&
                                    memcmp(pc11_iv[ei11]
                                               .cand.coef,
                                           cand[ci]->coef,
                                           sizeof(cand[ci]
                                                      ->coef)) ==
                                        0) {
                                    clo[ci] =
                                        pc11_iv[ei11].lo;
                                    chi[ci] =
                                        pc11_iv[ei11].hi;
                                    cdelta_lo[ci] =
                                        pc11_iv[ei11].dlo;
                                    cdelta_hi[ci] =
                                        pc11_iv[ei11].dhi;
                                    clo_known[ci] = 1;
                                    cstate[ci] =
                                        clo[ci] <=
                                                    w_max_bound &&
                                                (gbest_ci < 0 ||
                                                 clo[ci] <
                                                     gbest_hi)
                                            ? 1
                                            : 0;
                                    goto have_interval;
                                }
                            }
                        }
                        if (!pass20 && v093_quad &&
                            trial_mode == 5 &&
                            (allow_level >= 18 ||
                             (coupling >= 12 && c == 1))) {
                            /* Interval pre-costed during
                             * the mode 4 trial (v0.93,
                             * see mode5_iv): enter
                             * interval-first selection
                             * exactly as an adaptive-cache
                             * interval hit above, and
                             * store the interval in the
                             * adaptive cache as the
                             * costing path would. */
                            int ei5;
                            for (ei5 = 0; ei5 < nmode5_iv;
                                 ei5++) {
                                if (mode5_iv[ei5].data_id ==
                                        data_id &&
                                    mode5_iv[ei5].cand.type ==
                                        cand[ci]->type &&
                                    mode5_iv[ei5].cand.order ==
                                        cand[ci]->order &&
                                    mode5_iv[ei5].cand.shift ==
                                        cand[ci]->shift &&
                                    memcmp(mode5_iv[ei5]
                                               .cand.coef,
                                           cand[ci]->coef,
                                           sizeof(cand[ci]
                                                      ->coef)) ==
                                        0) {
                                    clo[ci] =
                                        mode5_iv[ei5].lo;
                                    chi[ci] =
                                        mode5_iv[ei5].hi;
                                    cdelta_lo[ci] =
                                        mode5_iv[ei5].dlo;
                                    cdelta_hi[ci] =
                                        mode5_iv[ei5].dhi;
                                    clo_known[ci] = 1;
                                    cstate[ci] =
                                        clo[ci] <=
                                                    w_max_bound &&
                                                (gbest_ci < 0 ||
                                                 clo[ci] <
                                                     gbest_hi)
                                            ? 1
                                            : 0;
                                    if (allow_level >= 18 &&
                                        acache != NULL &&
                                        data_id >= 0) {
                                        adapt_cache_entry *ce =
                                            adapt_cache_entry_for(
                                                acache, &nacache,
                                                data_id,
                                                acache_mode,
                                                cand[ci]);
                                        if (ce != NULL &&
                                            ce->clo == 0 &&
                                            ce->w == 0) {
                                            ce->clo = clo[ci];
                                            ce->chi = chi[ci];
                                            ce->cdelta_lo =
                                                cdelta_lo[ci];
                                            ce->cdelta_hi =
                                                cdelta_hi[ci];
                                        }
                                    }
                                    goto have_interval;
                                }
                            }
                        }
                        if (!pass20 && !v093_quad &&
                            coupling >= 12 &&
                            c == 1 && trial_mode == 5) {
                            /* Interval pre-costed during
                             * this coupling's mode 4
                             * trial (v0.87, see mode5_iv):
                             * enter interval-first
                             * selection exactly as an
                             * adaptive-cache interval hit
                             * above. */
                            int ei5;
                            rc = -2;
                            for (ei5 = 0; ei5 < nmode5_iv;
                                 ei5++) {
                                if (mode5_iv[ei5].data_id ==
                                        data_id &&
                                    mode5_iv[ei5].cand.type ==
                                        cand[ci]->type &&
                                    mode5_iv[ei5].cand.order ==
                                        cand[ci]->order &&
                                    mode5_iv[ei5].cand.shift ==
                                        cand[ci]->shift &&
                                    memcmp(mode5_iv[ei5]
                                               .cand.coef,
                                           cand[ci]->coef,
                                           sizeof(cand[ci]
                                                      ->coef)) ==
                                        0) {
                                    clo[ci] =
                                        mode5_iv[ei5].lo;
                                    chi[ci] =
                                        mode5_iv[ei5].hi;
                                    cdelta_lo[ci] =
                                        mode5_iv[ei5].dlo;
                                    cdelta_hi[ci] =
                                        mode5_iv[ei5].dhi;
                                    clo_known[ci] = 1;
                                    cstate[ci] =
                                        clo[ci] <=
                                                    w_max_bound &&
                                                (gbest_ci < 0 ||
                                                 clo[ci] <
                                                     gbest_hi)
                                            ? 1
                                            : 0;
                                    goto have_interval;
                                }
                            }
                        }
                        if (!pass20 && v093_quad &&
                            trial_mode == 4 &&
                            cresid[ci] == NULL &&
                            allow_level >= 18 &&
                            w_max_bound * 2 >= n) {
                            /* Cost mode 5 (and, at level
                             * 18+, the pc11 modes 7/6) in
                             * the same walk and park their
                             * proven intervals (v0.93, see
                             * mode5_iv / pc11_iv). The mode
                             * 5 candidate pool of this
                             * coupling is this same pool
                             * (same std/extras conditions
                             * for modes 4 and 5), and
                             * interval-first selection is
                             * exact for any proven interval
                             * whatever limit the later
                             * trial runs at, so parking is
                             * exact. Gated on a loose win
                             * bound (w_max_bound >= n/2):
                             * with a tight bound the later
                             * trials abort or skip cheaply
                             * and the extra states do not
                             * pay (rock16 measured +4-7%
                             * ungated); the gate is exact
                             * either way. Below level 18
                             * the pair45 form measured
                             * slower than the separate
                             * walks (level 5 1.040x, level
                             * 14 1.012x suite totals), so
                             * fusion is level 18+ only.
                             * The pc11 states abort
                             * at w_max_bound - 2, as in the
                             * v0.89 pair fusion. */
                            size_t lo5, hi5;
                            int dlo5, dhi5, rc5;
                            if (allow_level >= 18 &&
                                v089_fuse) {
                                size_t lo7, hi7, lo6, hi6;
                                int dlo7, dhi7, dlo6, dhi6;
                                int rc7, rc6, ei11;
                                size_t w_max_b =
                                    w_max_bound > 2
                                        ? w_max_bound - 2
                                        : 0;
                                rc = cost_quad4576(
                                    cx_in, n, cdepth,
                                    cand[ci], limit, limit,
                                    w_max_b, w_max_b,
                                    cresid4[ci], cr4done[ci],
                                    &clo[ci], &chi[ci],
                                    &cdelta_lo[ci],
                                    &cdelta_hi[ci], &lo5, &hi5,
                                    &dlo5, &dhi5, &lo7, &hi7,
                                    &dlo7, &dhi7, &lo6, &hi6,
                                    &dlo6, &dhi6, &rc5, &rc7,
                                    &rc6);
                                if (rc7 >= 0 && lo7 != 0) {
                                    int slot = -1;
                                    for (ei11 = 0;
                                         ei11 < npc11_iv;
                                         ei11++)
                                        if (pc11_iv[ei11]
                                                    .data_id ==
                                                data_id &&
                                            pc11_iv[ei11].mode ==
                                                24 &&
                                            pc11_iv[ei11]
                                                    .cand.type ==
                                                cand[ci]->type &&
                                            pc11_iv[ei11]
                                                    .cand.order ==
                                                cand[ci]->order &&
                                            pc11_iv[ei11]
                                                    .cand.shift ==
                                                cand[ci]->shift &&
                                            memcmp(pc11_iv[ei11]
                                                       .cand.coef,
                                                   cand[ci]->coef,
                                                   sizeof(cand[ci]
                                                              ->coef)) ==
                                                0) {
                                            slot = ei11;
                                            break;
                                        }
                                    if (slot < 0 &&
                                        npc11_iv < 512) {
                                        slot = npc11_iv++;
                                        pc11_iv[slot].lo = 0;
                                        pc11_iv[slot].hi =
                                            (size_t)-1 / 4;
                                    }
                                    if (slot >= 0 &&
                                        (pc11_iv[slot].lo == 0 ||
                                         hi7 <
                                             pc11_iv[slot].hi ||
                                         (hi7 ==
                                              pc11_iv[slot].hi &&
                                          lo7 >
                                              pc11_iv[slot]
                                                  .lo))) {
                                        pc11_iv[slot].data_id =
                                            data_id;
                                        pc11_iv[slot].mode = 24;
                                        pc11_iv[slot].variant = 0;
                                        pc11_iv[slot].cand =
                                            *cand[ci];
                                        pc11_iv[slot].lo = lo7;
                                        pc11_iv[slot].hi = hi7;
                                        pc11_iv[slot].dlo = dlo7;
                                        pc11_iv[slot].dhi = dhi7;
                                    }
                                }
                                if (rc6 >= 0 && lo6 != 0) {
                                    int slot = -1;
                                    for (ei11 = 0;
                                         ei11 < npc11_iv;
                                         ei11++)
                                        if (pc11_iv[ei11]
                                                    .data_id ==
                                                data_id &&
                                            pc11_iv[ei11].mode ==
                                                25 &&
                                            pc11_iv[ei11]
                                                    .cand.type ==
                                                cand[ci]->type &&
                                            pc11_iv[ei11]
                                                    .cand.order ==
                                                cand[ci]->order &&
                                            pc11_iv[ei11]
                                                    .cand.shift ==
                                                cand[ci]->shift &&
                                            memcmp(pc11_iv[ei11]
                                                       .cand.coef,
                                                   cand[ci]->coef,
                                                   sizeof(cand[ci]
                                                              ->coef)) ==
                                                0) {
                                            slot = ei11;
                                            break;
                                        }
                                    if (slot < 0 &&
                                        npc11_iv < 512) {
                                        slot = npc11_iv++;
                                        pc11_iv[slot].lo = 0;
                                        pc11_iv[slot].hi =
                                            (size_t)-1 / 4;
                                    }
                                    if (slot >= 0 &&
                                        (pc11_iv[slot].lo == 0 ||
                                         hi6 <
                                             pc11_iv[slot].hi ||
                                         (hi6 ==
                                              pc11_iv[slot].hi &&
                                          lo6 >
                                              pc11_iv[slot]
                                                  .lo))) {
                                        pc11_iv[slot].data_id =
                                            data_id;
                                        pc11_iv[slot].mode = 25;
                                        pc11_iv[slot].variant = 0;
                                        pc11_iv[slot].cand =
                                            *cand[ci];
                                        pc11_iv[slot].lo = lo6;
                                        pc11_iv[slot].hi = hi6;
                                        pc11_iv[slot].dlo = dlo6;
                                        pc11_iv[slot].dhi = dhi6;
                                    }
                                }
                            } else {
                                rc = cost_channel_adaptive45(
                                    cx_in, n, cdepth,
                                    cand[ci], limit, limit,
                                    cresid4[ci], cr4done[ci],
                                    &clo[ci], &chi[ci],
                                    &cdelta_lo[ci],
                                    &cdelta_hi[ci], &lo5, &hi5,
                                    &dlo5, &dhi5, &rc5);
                            }
                            if (rc5 >= 0 && lo5 != 0) {
                                int slot = -1, ei5;
                                for (ei5 = 0; ei5 < nmode5_iv;
                                     ei5++)
                                    if (mode5_iv[ei5].data_id ==
                                            data_id &&
                                        mode5_iv[ei5].cand.type ==
                                            cand[ci]->type &&
                                        mode5_iv[ei5].cand.order ==
                                            cand[ci]->order &&
                                        mode5_iv[ei5].cand.shift ==
                                            cand[ci]->shift &&
                                        memcmp(mode5_iv[ei5]
                                                   .cand.coef,
                                               cand[ci]->coef,
                                               sizeof(cand[ci]
                                                          ->coef)) ==
                                            0) {
                                        slot = ei5;
                                        break;
                                    }
                                if (slot < 0 &&
                                    nmode5_iv < 192) {
                                    slot = nmode5_iv++;
                                    mode5_iv[slot].lo = 0;
                                    mode5_iv[slot].hi =
                                        (size_t)-1 / 4;
                                }
                                if (slot >= 0 &&
                                    (mode5_iv[slot].lo == 0 ||
                                     hi5 < mode5_iv[slot].hi ||
                                     (hi5 == mode5_iv[slot].hi &&
                                      lo5 > mode5_iv[slot].lo))) {
                                    mode5_iv[slot].data_id =
                                        data_id;
                                    mode5_iv[slot].cand =
                                        *cand[ci];
                                    mode5_iv[slot].lo = lo5;
                                    mode5_iv[slot].hi = hi5;
                                    mode5_iv[slot].dlo = dlo5;
                                    mode5_iv[slot].dhi = dhi5;
                                }
                            }
                        } else if (!pass20 &&
                            coupling >= 12 &&
                            c == 1 && trial_mode == 4 &&
                            cresid[ci] == NULL) {
                            /* Cost mode 5 in the same
                             * walk and park its proven
                             * interval for this
                             * coupling's mode 5 trial
                             * (v0.87, see mode5_iv). The
                             * mode 5 candidate pool of
                             * this coupling is this same
                             * pool (same std/extras
                             * conditions for modes 4 and
                             * 5), and the interval is
                             * proven at this limit.
                             * Interval-first selection is
                             * exact for any proven
                             * interval whatever limit the
                             * mode 5 trial later runs at
                             * (its bound need not be
                             * <= this limit), so parking
                             * it is exact. */
                            size_t lo5, hi5;
                            int dlo5, dhi5, rc5;
                            rc = cost_channel_adaptive45(
                                cx_in, n, cdepth, cand[ci],
                                limit, limit, cresid4[ci],
                                cr4done[ci], &clo[ci],
                                &chi[ci], &cdelta_lo[ci],
                                &cdelta_hi[ci], &lo5, &hi5,
                                &dlo5, &dhi5, &rc5);
                            if (rc5 >= 0 && lo5 != 0 &&
                                nmode5_iv < 192) {
                                mode5_iv[nmode5_iv].data_id =
                                    data_id;
                                mode5_iv[nmode5_iv].cand =
                                    *cand[ci];
                                mode5_iv[nmode5_iv].lo = lo5;
                                mode5_iv[nmode5_iv].hi = hi5;
                                mode5_iv[nmode5_iv].dlo =
                                    dlo5;
                                mode5_iv[nmode5_iv].dhi =
                                    dhi5;
                                nmode5_iv++;
                            }
                        } else if (!pass20 && v089_fuse &&
                                   allow_level >= 18 &&
                                   (trial_mode == 4 ||
                                    trial_mode == 5) &&
                                   cresid[ci] == NULL) {
                            /* Cost the pc11 counterpart
                             * in the same walk and park
                             * its proven interval for
                             * pass 20 (v0.89, see
                             * pc11_iv). Skipped when a
                             * full interval is already
                             * parked for this stream/
                             * candidate. */
                            size_t lob, hib;
                            int dlob, dhib, rcb, ei11;
                            int parked_full = 0;
                            for (ei11 = 0; ei11 < npc11_iv;
                                 ei11++)
                                if (pc11_iv[ei11].data_id ==
                                        data_id &&
                                    pc11_iv[ei11].mode ==
                                        20 + trial_mode &&
                                    pc11_iv[ei11].cand.type ==
                                        cand[ci]->type &&
                                    pc11_iv[ei11].cand.order ==
                                        cand[ci]->order &&
                                    pc11_iv[ei11].cand.shift ==
                                        cand[ci]->shift &&
                                    pc11_iv[ei11].hi <
                                        (size_t)-1 / 8 &&
                                    memcmp(pc11_iv[ei11]
                                               .cand.coef,
                                           cand[ci]->coef,
                                           sizeof(cand[ci]
                                                      ->coef)) ==
                                        0) {
                                    parked_full = 1;
                                    break;
                                }
                            if (parked_full) {
                                rc = cost_channel_adaptive(
                                    cx_in, n, cdepth,
                                    cand[ci], cmode, limit,
                                    cprefix, cresid[ci],
                                    crdone[ci], cresid4[ci],
                                    cr4done[ci], &clo[ci],
                                    &chi[ci], &cdelta_lo[ci],
                                    &cdelta_hi[ci]);
                            } else {
                                size_t w_max_b =
                                    w_max_bound > 2
                                        ? w_max_bound - 2
                                        : 0;
                                rc = trial_mode == 4
                                    ? cost_pair47(
                                          cx_in, n, cdepth,
                                          cand[ci], limit,
                                          w_max_b, cresid4[ci],
                                          cr4done[ci], &clo[ci],
                                          &chi[ci],
                                          &cdelta_lo[ci],
                                          &cdelta_hi[ci], &lob,
                                          &hib, &dlob, &dhib,
                                          &rcb)
                                    : cost_pair56(
                                          cx_in, n, cdepth,
                                          cand[ci], limit,
                                          w_max_b, cresid4[ci],
                                          cr4done[ci], &clo[ci],
                                          &chi[ci],
                                          &cdelta_lo[ci],
                                          &cdelta_hi[ci], &lob,
                                          &hib, &dlob, &dhib,
                                          &rcb);
                                if (rcb >= 0 && lob != 0) {
                                    int slot = -1;
                                    for (ei11 = 0;
                                         ei11 < npc11_iv;
                                         ei11++)
                                        if (pc11_iv[ei11]
                                                    .data_id ==
                                                data_id &&
                                            pc11_iv[ei11].mode ==
                                                20 + trial_mode &&
                                            pc11_iv[ei11]
                                                    .cand.type ==
                                                cand[ci]->type &&
                                            pc11_iv[ei11]
                                                    .cand.order ==
                                                cand[ci]->order &&
                                            pc11_iv[ei11]
                                                    .cand.shift ==
                                                cand[ci]->shift &&
                                            memcmp(pc11_iv[ei11]
                                                       .cand.coef,
                                                   cand[ci]->coef,
                                                   sizeof(cand[ci]
                                                              ->coef)) ==
                                                0) {
                                            slot = ei11;
                                            break;
                                        }
                                    if (slot < 0 &&
                                        npc11_iv < 512) {
                                        slot = npc11_iv++;
                                        pc11_iv[slot].lo = 0;
                                        pc11_iv[slot].hi =
                                            (size_t)-1 / 4;
                                    }
                                    if (slot >= 0 &&
                                        (pc11_iv[slot].lo == 0 ||
                                         hib <
                                             pc11_iv[slot].hi ||
                                         (hib ==
                                              pc11_iv[slot].hi &&
                                          lob >
                                              pc11_iv[slot]
                                                  .lo))) {
                                        pc11_iv[slot].data_id =
                                            data_id;
                                        pc11_iv[slot].mode =
                                            20 + trial_mode;
                                        pc11_iv[slot].variant =
                                            0;
                                        pc11_iv[slot].cand =
                                            *cand[ci];
                                        pc11_iv[slot].lo = lob;
                                        pc11_iv[slot].hi = hib;
                                        pc11_iv[slot].dlo = dlob;
                                        pc11_iv[slot].dhi = dhib;
                                    }
                                }
                            }
                        } else
                        rc = cost_channel_adaptive(
                            cx_in, n, cdepth, cand[ci], cmode,
                            limit, cprefix, cresid[ci],
                            crdone[ci], cresid4[ci],
                            cr4done[ci], &clo[ci], &chi[ci],
                            &cdelta_lo[ci], &cdelta_hi[ci]);
                        if (rc < 0) {
                            fallback = 1;
                            break;
                        }
                        if (rc == 0) {
                            /* Proven interval above the
                             * (possibly gbest-tightened)
                             * limit (v0.82): cache it
                             * with the bound, in the same
                             * entry the bound store would
                             * create, so a later coupling
                             * whose bound is still below
                             * clo skips re-costing via the
                             * interval hit above instead
                             * of only learning lb = limit.
                             * clo is zero when costing
                             * returned early without an
                             * interval. Skipping this
                             * candidate now is exact: its
                             * true length is at least clo,
                             * above the limit, so it cannot
                             * displace the gbest entry. */
                            if (acache != NULL && data_id >= 0) {
                                adapt_cache_entry *ce =
                                    adapt_cache_entry_for(
                                        acache, &nacache,
                                        data_id, acache_mode,
                                        cand[ci]);
                                if (ce != NULL && ce->w == 0) {
                                    if (limit > ce->lb)
                                        ce->lb = limit;
                                    if (clo[ci] > 0 &&
                                        clo[ci] - 1 > ce->lb)
                                        ce->lb = clo[ci] - 1;
                                    if (clo[ci] != 0 &&
                                        (ce->clo == 0 ||
                                         (ce->chi >=
                                              (size_t)-1 / 8 &&
                                          clo[ci] > ce->clo))) {
                                        ce->clo = clo[ci];
                                        ce->chi = chi[ci];
                                        ce->cdelta_lo =
                                            cdelta_lo[ci];
                                        ce->cdelta_hi =
                                            cdelta_hi[ci];
                                    }
                                }
                            }
                            continue;
                        }
                        clo_known[ci] = 1;
                        cstate[ci] = 1;
                        if (acache != NULL && data_id >= 0) {
                            adapt_cache_entry *ce =
                                cce[ci] != NULL
                                    ? cce[ci]
                                    : adapt_cache_entry_for(
                                          acache, &nacache,
                                          data_id, acache_mode,
                                          cand[ci]);
                            if (ce != NULL && ce->clo == 0) {
                                ce->clo = clo[ci];
                                ce->chi = chi[ci];
                                ce->cdelta_lo =
                                    cdelta_lo[ci];
                                ce->cdelta_hi =
                                    cdelta_hi[ci];
                            }
                        }
                    have_interval:
                        if (tpos + clo[ci] +
                                (size_t)cdelta_lo[ci] >
                            trial_cap)
                            cstate[ci] = 0;
                        if (cstate[ci] != 0 &&
                            chi[ci] <= w_max_bound &&
                            tpos + chi[ci] +
                                    (size_t)cdelta_hi[ci] <=
                                trial_cap &&
                            (gbest_ci < 0 || chi[ci] < gbest_hi ||
                             (chi[ci] == gbest_hi &&
                              ci < gbest_ci))) {
                            gbest_hi = chi[ci];
                            gbest_ci = ci;
                        }
                    }
                    if (fallback) {
                        costed_done = 0;
                    } else {
                        size_t best_exact = 0;
                        int best_exact_ci = -1;
                        for (;;) {
                            int pick = -1;
                            size_t w;
                            int delta = 0;
                            for (ci = 0; ci < ncand; ci++) {
                                if (cstate[ci] != 1 &&
                                    cstate[ci] != 2)
                                    continue;
                                if (best_exact != 0 &&
                                    !(clo[ci] < best_exact ||
                                      (clo[ci] == best_exact &&
                                       ci < best_exact_ci)))
                                    continue;
                                if (pick < 0 ||
                                    clo[ci] < clo[pick] ||
                                    (clo[ci] == clo[pick] &&
                                     ci < pick))
                                    pick = ci;
                            }
                            if (pick < 0)
                                break;
                            ci = pick;
                            if (cstate[ci] == 2) {
                                w = cw_exact[ci];
                                delta = cdelta_exact[ci];
                                cstate[ci] = 3;
                                if (w <= w_max_bound &&
                                    tpos + w + (size_t)delta <=
                                        trial_cap &&
                                    (best_exact == 0 ||
                                     w < best_exact ||
                                     (w == best_exact &&
                                      ci < best_exact_ci))) {
                                    memcpy(adapt_trial + tpos,
                                           cce[ci]->bytes, w);
                                    best_exact = w;
                                    best_exact_ci = ci;
                                }
                                continue;
                            }
                            if (trial_mode >= 7) {
                                adapt_chan[0] =
                                    (uint8_t)adapt_waste;
                                w = encode_channel_adaptive(
                                    cx_in, n, cdepth, cand[ci],
                                    adapt_chan + 1,
                                    w_max_bound + 3, cmode,
                                    w_max_bound - 1, NULL, NULL,
                                    NULL, NULL, &delta);
                                if (w != 0)
                                    w += 1;
                            } else {
                                w = encode_channel_adaptive(
                                    work + (size_t)c * n, n,
                                    depth, cand[ci], adapt_chan,
                                    w_max_bound + 4, cmode,
                                    w_max_bound, cresid[ci],
                                    crdone[ci], cresid4[ci],
                                    cr4done[ci], &delta);
                            }
                            cstate[ci] = 3;
                            if (w == 0) {
                                if (acache != NULL &&
                                    data_id >= 0)
                                    adapt_cache_store_lb(
                                        acache, &nacache,
                                        data_id, acache_mode,
                                        cand[ci], w_max_bound);
                                continue;
                            }
                            cw_exact[ci] = w;
                            cdelta_exact[ci] = delta;
                            if (acache != NULL && data_id >= 0)
                                adapt_cache_store_exact(
                                    acache, &nacache, data_id,
                                    acache_mode, cand[ci],
                                    adapt_chan, w, delta);
                            if (tpos + w + (size_t)delta <=
                                    trial_cap &&
                                (best_exact == 0 ||
                                 w < best_exact ||
                                 (w == best_exact &&
                                  ci < best_exact_ci))) {
                                memcpy(adapt_trial + tpos,
                                       adapt_chan, w);
                                best_exact = w;
                                best_exact_ci = ci;
                            }
                        }
                        best_w = best_exact;
                        if (acache != NULL && data_id >= 0)
                            for (ci = 0; ci < ncand; ci++)
                                if (clo_known[ci] &&
                                    cstate[ci] != 3 &&
                                    clo[ci] > 0 &&
                                    cand[ci] != NULL)
                                    adapt_cache_store_lb(
                                        acache, &nacache,
                                        data_id, acache_mode,
                                        cand[ci], clo[ci] - 1);
                    }
                }
                /* Exact trial costing for mode 11 (v0.69):
                 * cost every segment variant's ideal length,
                 * then encode only variants that could still
                 * win (see cost_channel_seg_adaptive).
                 * Selection rules are the encode-everything
                 * ones below: finished length below bound
                 * (w_max_bound here), write-through delta
                 * rejection against trial_cap, strictly
                 * smallest wins with the earliest variant on
                 * ties, so the payload is byte-identical.
                 * Segment candidate generation is the same
                 * cached generation the encode loop uses. */
                if (trial_mode == 11 && n <= 262144) {
                    size_t slo[4], shi[4], sw_exact[4];
                    int sdelta_lo[4], sdelta_hi[4];
                    int sdelta_exact[4], sstate[4];
                    int slo_known[4], sgen_failed[4];
                    seg_cands *sentry[4];
                    adapt_cache_entry *sce[4];
                    int data_id = ch_count == 2
                                      ? stereo_data_id(coupling,
                                                       c)
                                      : -1;
                    size_t rem_min =
                        3 * (size_t)(ch_count - c - 1);
                    size_t w_max_bound = 0;
                    size_t gbest_hi = 0;
                    int gbest_ci = -1;
                    int fallback = 0;
                    costed_done = 1;
                    if (bound >= tpos + rem_min + 4)
                        w_max_bound =
                            bound - 1 - tpos - rem_min;
                    for (ci = 0; ci < ncand && !fallback; ci++) {
                        size_t limit;
                        int rc, waste;
                        const int32_t *sx;
                        int sdepth;
                        slo[ci] = shi[ci] = sw_exact[ci] = 0;
                        sdelta_lo[ci] = sdelta_hi[ci] = 0;
                        sdelta_exact[ci] = 0;
                        sstate[ci] = 0;
                        slo_known[ci] = 0;
                        sgen_failed[ci] = 0;
                        sentry[ci] = NULL;
                        sce[ci] = NULL;
                        if (!seg_valid[ci] || w_max_bound < 3)
                            continue;
                        if (acache != NULL && data_id >= 0) {
                            sce[ci] =
                                adapt_cache_entry_variant(
                                    acache, &nacache, data_id,
                                    acache_mode, ci, cand[ci],
                                    0);
                            if (sce[ci] != NULL &&
                                sce[ci]->w != 0) {
                                slo[ci] = shi[ci] =
                                    sw_exact[ci] = sce[ci]->w;
                                sdelta_lo[ci] =
                                    sdelta_hi[ci] =
                                        sdelta_exact[ci] =
                                            sce[ci]->delta;
                                slo_known[ci] = 1;
                                sstate[ci] =
                                    sw_exact[ci] <= w_max_bound
                                        ? 2
                                        : 0;
                                goto seg_have_interval;
                            }
                            if (sce[ci] != NULL &&
                                w_max_bound <= sce[ci]->lb)
                                continue;
                            if (sce[ci] != NULL &&
                                sce[ci]->clo != 0) {
                                /* Interval proven for this
                                 * stream in an earlier
                                 * coupling; segment
                                 * candidates are generated
                                 * only if this variant is
                                 * picked for encoding. */
                                slo[ci] = sce[ci]->clo;
                                shi[ci] = sce[ci]->chi;
                                sdelta_lo[ci] =
                                    sce[ci]->cdelta_lo;
                                sdelta_hi[ci] =
                                    sce[ci]->cdelta_hi;
                                slo_known[ci] = 1;
                                /* gbest-limit exclusion
                                 * as in the plain
                                 * interval hit (v0.83). */
                                sstate[ci] =
                                    slo[ci] <= w_max_bound &&
                                            (gbest_ci < 0 ||
                                             slo[ci] < gbest_hi)
                                        ? 1
                                        : 0;
                                goto seg_have_interval;
                            }
                        }
                        if (pass20 && v089_fuse) {
                            /* Parked pc11 segmented
                             * interval from the pass-0
                             * fused costing (v0.89, see
                             * pc11_iv; mode 31, variant
                             * ci + 1): interval-first
                             * selection as with an
                             * adaptive-cache hit, and
                             * segment candidates are
                             * generated only if picked. */
                            int ei11;
                            for (ei11 = 0; ei11 < npc11_iv;
                                 ei11++) {
                                if (pc11_iv[ei11].data_id ==
                                        data_id &&
                                    pc11_iv[ei11].mode == 31 &&
                                    pc11_iv[ei11].variant ==
                                        ci + 1 &&
                                    pc11_iv[ei11].cand.type ==
                                        cand[ci]->type &&
                                    pc11_iv[ei11].cand.order ==
                                        cand[ci]->order &&
                                    pc11_iv[ei11].cand.shift ==
                                        cand[ci]->shift &&
                                    memcmp(pc11_iv[ei11]
                                               .cand.coef,
                                           cand[ci]->coef,
                                           sizeof(cand[ci]
                                                      ->coef)) ==
                                        0) {
                                    slo[ci] =
                                        pc11_iv[ei11].lo;
                                    shi[ci] =
                                        pc11_iv[ei11].hi;
                                    sdelta_lo[ci] =
                                        pc11_iv[ei11].dlo;
                                    sdelta_hi[ci] =
                                        pc11_iv[ei11].dhi;
                                    slo_known[ci] = 1;
                                    sstate[ci] =
                                        slo[ci] <=
                                                    w_max_bound &&
                                                (gbest_ci < 0 ||
                                                 slo[ci] <
                                                     gbest_hi)
                                            ? 1
                                            : 0;
                                    goto seg_have_interval;
                                }
                            }
                        }
                        /* Segment candidates, as in the
                         * encode loop below. */
                        if (data_id >= 0) {
                            if (seg_cache[data_id][ci] == NULL)
                                seg_cache[data_id][ci] =
                                    (seg_cands *)calloc(
                                        1, sizeof(seg_cands));
                            sentry[ci] =
                                seg_cache[data_id][ci];
                        } else if (ch_count == 1) {
                            sentry[ci] = &mono_seg[ci];
                        } else {
                            sentry[ci] = &seg_local[ci];
                            sentry[ci]->done = 0;
                        }
                        sx = work + (size_t)c * n;
                        sdepth = depth;
                        waste = ci >= 2 ? seg_waste : 0;
                        if (waste > 0) {
                            size_t ii;
                            if (seg_shifted == NULL)
                                seg_shifted =
                                    (int32_t *)malloc(
                                        n * sizeof(int32_t));
                            if (seg_shifted == NULL) {
                                sgen_failed[ci] = 1;
                            } else {
                                for (ii = 0; ii < n; ii++)
                                    seg_shifted[ii] =
                                        sx[ii] >> waste;
                                sx = seg_shifted;
                                sdepth = depth - waste;
                            }
                        }
                        if (sentry[ci] == NULL ||
                            (!sgen_failed[ci] &&
                             !sentry[ci]->done &&
                             gen_seg_candidates(
                                 sx, n, sdepth,
                                 seg_len_v[ci], sentry[ci],
                                 &seg_wins) != 0))
                            sgen_failed[ci] = 1;
                        if (sgen_failed[ci])
                            continue;
                        limit = w_max_bound;
                        if (gbest_ci >= 0) {
                            size_t glimit =
                                gbest_hi -
                                (ci > gbest_ci ? 1 : 0);
                            if (glimit < limit)
                                limit = glimit;
                        }
                        if (limit < 3)
                            continue;
                        if (!pass20 && v089_fuse &&
                            allow_level >= 18) {
                            /* Cost the ctx-7 segmented
                             * counterpart in the same
                             * walk and park its interval
                             * for pass 20 (v0.89). */
                            size_t lob, hib;
                            int dlob, dhib, rcb, ei11;
                            int parked_full = 0;
                            for (ei11 = 0; ei11 < npc11_iv;
                                 ei11++)
                                if (pc11_iv[ei11].data_id ==
                                        data_id &&
                                    pc11_iv[ei11].mode == 31 &&
                                    pc11_iv[ei11].variant ==
                                        ci + 1 &&
                                    pc11_iv[ei11].cand.type ==
                                        cand[ci]->type &&
                                    pc11_iv[ei11].cand.order ==
                                        cand[ci]->order &&
                                    pc11_iv[ei11].cand.shift ==
                                        cand[ci]->shift &&
                                    pc11_iv[ei11].hi <
                                        (size_t)-1 / 8 &&
                                    memcmp(pc11_iv[ei11]
                                               .cand.coef,
                                           cand[ci]->coef,
                                           sizeof(cand[ci]
                                                      ->coef)) ==
                                        0) {
                                    parked_full = 1;
                                    break;
                                }
                            if (parked_full) {
                                rc = cost_channel_seg_adaptive(
                                    sx, n, sdepth,
                                    sentry[ci], 4, waste,
                                    limit, &slo[ci],
                                    &shi[ci], &sdelta_lo[ci],
                                    &sdelta_hi[ci]);
                            } else {
                                size_t w_max_b =
                                    w_max_bound > 2
                                        ? w_max_bound - 2
                                        : 0;
                                rc = cost_seg_pair47(
                                    sx, n, sdepth,
                                    sentry[ci], waste,
                                    limit, w_max_b, &slo[ci],
                                    &shi[ci], &sdelta_lo[ci],
                                    &sdelta_hi[ci], &lob,
                                    &hib, &dlob, &dhib,
                                    &rcb);
                                if (rcb >= 0 && lob != 0) {
                                    int slot = -1;
                                    for (ei11 = 0;
                                         ei11 < npc11_iv;
                                         ei11++)
                                        if (pc11_iv[ei11]
                                                    .data_id ==
                                                data_id &&
                                            pc11_iv[ei11].mode ==
                                                31 &&
                                            pc11_iv[ei11]
                                                    .variant ==
                                                ci + 1 &&
                                            pc11_iv[ei11]
                                                    .cand.type ==
                                                cand[ci]->type &&
                                            pc11_iv[ei11]
                                                    .cand.order ==
                                                cand[ci]->order &&
                                            pc11_iv[ei11]
                                                    .cand.shift ==
                                                cand[ci]->shift &&
                                            memcmp(pc11_iv[ei11]
                                                       .cand.coef,
                                                   cand[ci]->coef,
                                                   sizeof(cand[ci]
                                                              ->coef)) ==
                                                0) {
                                            slot = ei11;
                                            break;
                                        }
                                    if (slot < 0 &&
                                        npc11_iv < 512) {
                                        slot = npc11_iv++;
                                        pc11_iv[slot].lo = 0;
                                        pc11_iv[slot].hi =
                                            (size_t)-1 / 4;
                                    }
                                    if (slot >= 0 &&
                                        (pc11_iv[slot].lo == 0 ||
                                         hib <
                                             pc11_iv[slot].hi ||
                                         (hib ==
                                              pc11_iv[slot].hi &&
                                          lob >
                                              pc11_iv[slot]
                                                  .lo))) {
                                        pc11_iv[slot].data_id =
                                            data_id;
                                        pc11_iv[slot].mode = 31;
                                        pc11_iv[slot].variant =
                                            ci + 1;
                                        pc11_iv[slot].cand =
                                            *cand[ci];
                                        pc11_iv[slot].lo = lob;
                                        pc11_iv[slot].hi = hib;
                                        pc11_iv[slot].dlo = dlob;
                                        pc11_iv[slot].dhi = dhib;
                                    }
                                }
                            }
                        } else
                        rc = cost_channel_seg_adaptive(
                            sx, n, sdepth, sentry[ci],
                            pass20 ? 7 : 4,
                            waste, limit, &slo[ci],
                            &shi[ci], &sdelta_lo[ci],
                            &sdelta_hi[ci]);
                        if (rc < 0) {
                            fallback = 1;
                            break;
                        }
                        if (rc == 0) {
                            /* Cache the proven interval
                             * with the bound (v0.82, as
                             * in the plain path above):
                             * a later coupling still
                             * below slo then hits the
                             * interval instead of
                             * re-costing. */
                            if (acache != NULL &&
                                data_id >= 0) {
                                adapt_cache_entry *ce =
                                    adapt_cache_entry_variant(
                                        acache, &nacache,
                                        data_id, acache_mode,
                                        ci, cand[ci], 1);
                                if (ce != NULL && ce->w == 0) {
                                    if (limit > ce->lb)
                                        ce->lb = limit;
                                    if (slo[ci] > 0 &&
                                        slo[ci] - 1 > ce->lb)
                                        ce->lb = slo[ci] - 1;
                                    if (slo[ci] != 0 &&
                                        (ce->clo == 0 ||
                                         (ce->chi >=
                                              (size_t)-1 / 8 &&
                                          slo[ci] > ce->clo))) {
                                        ce->clo = slo[ci];
                                        ce->chi = shi[ci];
                                        ce->cdelta_lo =
                                            sdelta_lo[ci];
                                        ce->cdelta_hi =
                                            sdelta_hi[ci];
                                    }
                                }
                            }
                            continue;
                        }
                        slo_known[ci] = 1;
                        sstate[ci] = 1;
                        if (acache != NULL && data_id >= 0) {
                            adapt_cache_entry *ce =
                                adapt_cache_entry_variant(
                                    acache, &nacache, data_id,
                                    acache_mode, ci, cand[ci],
                                    1);
                            if (ce != NULL && ce->clo == 0) {
                                ce->clo = slo[ci];
                                ce->chi = shi[ci];
                                ce->cdelta_lo = sdelta_lo[ci];
                                ce->cdelta_hi = sdelta_hi[ci];
                            }
                        }
                    seg_have_interval:
                        if (tpos + slo[ci] +
                                (size_t)sdelta_lo[ci] >
                            trial_cap)
                            sstate[ci] = 0;
                        if (sstate[ci] != 0 &&
                            shi[ci] <= w_max_bound &&
                            tpos + shi[ci] +
                                    (size_t)sdelta_hi[ci] <=
                                trial_cap &&
                            (gbest_ci < 0 ||
                             shi[ci] < gbest_hi ||
                             (shi[ci] == gbest_hi &&
                              ci < gbest_ci))) {
                            gbest_hi = shi[ci];
                            gbest_ci = ci;
                        }
                    }
                    if (fallback) {
                        costed_done = 0;
                    } else {
                        size_t best_exact = 0;
                        int best_exact_ci = -1;
                        for (;;) {
                            int pick = -1;
                            size_t w;
                            int delta = 0;
                            int gen_ok = 0;
                            for (ci = 0; ci < ncand; ci++) {
                                if (sstate[ci] != 1 &&
                                    sstate[ci] != 2)
                                    continue;
                                if (best_exact != 0 &&
                                    !(slo[ci] < best_exact ||
                                      (slo[ci] == best_exact &&
                                       ci < best_exact_ci)))
                                    continue;
                                if (pick < 0 ||
                                    slo[ci] < slo[pick] ||
                                    (slo[ci] == slo[pick] &&
                                     ci < pick))
                                    pick = ci;
                            }
                            if (pick < 0)
                                break;
                            ci = pick;
                            if (sstate[ci] == 2) {
                                w = sw_exact[ci];
                                delta = sdelta_exact[ci];
                                sstate[ci] = 3;
                                if (w <= w_max_bound &&
                                    tpos + w + (size_t)delta <=
                                        trial_cap &&
                                    (best_exact == 0 ||
                                     w < best_exact ||
                                     (w == best_exact &&
                                      ci < best_exact_ci))) {
                                    memcpy(adapt_trial + tpos,
                                           sce[ci]->bytes, w);
                                    best_exact = w;
                                    best_exact_ci = ci;
                                }
                                continue;
                            }
                            {
                                const int32_t *sx =
                                    work + (size_t)c * n;
                                int sdepth = depth;
                                int waste = ci >= 2
                                                ? seg_waste
                                                : 0;
                                if (waste > 0) {
                                    size_t ii;
                                    if (seg_shifted == NULL)
                                        seg_shifted =
                                            (int32_t *)malloc(
                                                n *
                                                sizeof(int32_t));
                                    if (seg_shifted != NULL) {
                                        for (ii = 0; ii < n;
                                             ii++)
                                            seg_shifted[ii] =
                                                sx[ii] >> waste;
                                        sx = seg_shifted;
                                    }
                                    sdepth = depth - waste;
                                }
                                if (sentry[ci] == NULL &&
                                    data_id >= 0) {
                                    /* Cached interval: segment
                                     * candidates not yet
                                     * generated for this
                                     * channel. */
                                    if (seg_cache[data_id][ci] ==
                                        NULL)
                                        seg_cache[data_id][ci] =
                                            (seg_cands *)calloc(
                                                1,
                                                sizeof(seg_cands));
                                    sentry[ci] =
                                        seg_cache[data_id][ci];
                                    if (sentry[ci] != NULL &&
                                        (waste == 0 ||
                                         seg_shifted != NULL) &&
                                        !sentry[ci]->done &&
                                        gen_seg_candidates(
                                            sx, n, sdepth,
                                            seg_len_v[ci],
                                            sentry[ci],
                                            &seg_wins) != 0)
                                        sentry[ci] = NULL;
                                }
                                gen_ok = sentry[ci] != NULL &&
                                         (waste == 0 ||
                                          seg_shifted != NULL);
                                w = !gen_ok
                                        ? 0
                                        : encode_channel_seg_adaptive(
                                    sx, n, sdepth,
                                    sentry[ci], pass20 ? 7 : 4,
                                    waste,
                                    adapt_chan,
                                    w_max_bound + 4,
                                    w_max_bound, &delta);
                            }
                            sstate[ci] = 3;
                            if (w == 0) {
                                /* Only a genuine encode abort
                                 * proves the lb bound; a
                                 * generation/OOM failure does
                                 * not (matches the old loop's
                                 * !gen_failed guard). */
                                if (gen_ok &&
                                    acache != NULL &&
                                    data_id >= 0) {
                                    adapt_cache_entry *ce =
                                        adapt_cache_entry_variant(
                                            acache, &nacache,
                                            data_id,
                                            acache_mode, ci,
                                            cand[ci], 1);
                                    if (ce != NULL &&
                                        ce->w == 0) {
                                        if (w_max_bound >
                                            ce->lb)
                                            ce->lb =
                                                w_max_bound;
                                        /* Partial-lo
                                         * refinement as in
                                         * the pitch pick
                                         * loop (v0.83). */
                                        if (ce->clo != 0 &&
                                            ce->chi >=
                                                (size_t)-1 / 8 &&
                                            w_max_bound + 1 >
                                                ce->clo)
                                            ce->clo =
                                                w_max_bound + 1;
                                    }
                                }
                                continue;
                            }
                            sw_exact[ci] = w;
                            sdelta_exact[ci] = delta;
                            if (acache != NULL &&
                                data_id >= 0) {
                                adapt_cache_entry *ce =
                                    adapt_cache_entry_variant(
                                        acache, &nacache,
                                        data_id, acache_mode,
                                        ci, cand[ci], 1);
                                if (ce != NULL && ce->w == 0) {
                                    ce->bytes =
                                        (uint8_t *)malloc(w);
                                    if (ce->bytes != NULL) {
                                        memcpy(ce->bytes,
                                               adapt_chan, w);
                                        ce->w = w;
                                        ce->delta = delta;
                                    } else if (w > 0 &&
                                               w - 1 > ce->lb) {
                                        ce->lb = w - 1;
                                    }
                                }
                            }
                            if (tpos + w + (size_t)delta <=
                                    trial_cap &&
                                (best_exact == 0 ||
                                 w < best_exact ||
                                 (w == best_exact &&
                                  ci < best_exact_ci))) {
                                memcpy(adapt_trial + tpos,
                                       adapt_chan, w);
                                best_exact = w;
                                best_exact_ci = ci;
                            }
                        }
                        best_w = best_exact;
                        if (acache != NULL && data_id >= 0)
                            for (ci = 0; ci < ncand; ci++)
                                if (slo_known[ci] &&
                                    sstate[ci] != 3 &&
                                    slo[ci] > 0) {
                                    adapt_cache_entry *ce =
                                        adapt_cache_entry_variant(
                                            acache, &nacache,
                                            data_id,
                                            acache_mode, ci,
                                            cand[ci], 1);
                                    if (ce != NULL &&
                                        ce->w == 0 &&
                                        slo[ci] - 1 > ce->lb)
                                        ce->lb = slo[ci] - 1;
                                }
                    }
                }
                /* Interval-first pitch selection (v0.77):
                 * cost every pitch candidate/variant in
                 * the sequential trial order (lag
                 * establishment and cache skips exactly as
                 * the loop below, at the untightened win
                 * bound), then encode only entries whose
                 * proven interval could still beat the
                 * best exact length, smallest interval
                 * first, earliest entry on ties -- the
                 * mode 11 costing pattern applied to
                 * modes 12/13/16. An entry the sequential
                 * loop would have skipped on a cache bound
                 * tightened by an earlier exact length,
                 * but which is costed here, has true
                 * length above that bound, so it cannot
                 * displace the earlier exact winner (a
                 * tie would go to the earlier entry);
                 * candidate 0's cache decisions use the
                 * untightened bound in both loops, so
                 * which candidate establishes the lags is
                 * unchanged. Costed-but-not-encoded
                 * entries cache the proven bound lo - 1
                 * (never in the adaptive cache for
                 * candidate 0, as below). */
                if (trial_mode >= 12 && trial_mode != 14 &&
                    n >= 2048 && n <= 262144) {
                    pitch_trial_state pst[24];
                    const uint8_t *pbytes[24];
                    adapt_cache_entry *pce_ac[24];
                    pitch_cache_entry *pce_pc[24];
                    size_t plo[24], phi[24];
                    int pdlo[24], pdhi[24], pstate[24];
                    int pci[24], pvar[24], plag_alt[24];
                    int pdefer[24];
                    int pinit[24];
                    int nent = 0, ei, nv = trial_mode >= 16
                                               ? 2 : 1;
                    size_t rem_min =
                        3 * (size_t)(ch_count - c - 1);
                    size_t w_max_bound = 0, gbest_hi = 0;
                    int gbest_ei = -1;
                    costed_done = 1;
                    if (bound >= tpos + rem_min + 4)
                        w_max_bound =
                            bound - 1 - tpos - rem_min;
                    for (ei = 0; ei < 24; ei++) {
                        pinit[ei] = 0;
                        pbytes[ei] = NULL;
                        pce_ac[ei] = NULL;
                        pce_pc[ei] = NULL;
                        plo[ei] = phi[ei] = 0;
                        pdlo[ei] = pdhi[ei] = 0;
                        pstate[ei] = 0;
                        pci[ei] = pvar[ei] = -1;
                        plag_alt[ei] = 0;
                        pdefer[ei] = 0;
                    }
                    if (w_max_bound >= 8)
                    for (ci = 0; ci < ncand; ci++) {
                        int dup = 0, cj, v16;
                        int data_id = ch_count == 2
                                          ? stereo_data_id(
                                                coupling, c)
                                          : -1;
                        int pitch_id = ch_count == 2
                                           ? stereo_data_id(
                                                 coupling, c)
                                       : ch_count == 1 ? 9
                                                       : -1;
                        if (cand[ci] == NULL)
                            continue;
                        for (cj = 0; cj < ci; cj++)
                            if (cand[cj] != NULL &&
                                adapt_cand_eq(cand[ci],
                                              cand[cj]))
                                dup = 1;
                        if (dup)
                            continue;
                        if (coupling >= 4 && c == 0)
                            data_id = (coupling & 1) == 0
                                      ? 5 : 7;
                        for (v16 = 0; v16 < nv; v16++) {
                            int variant16 =
                                trial_mode >= 16 ? v16 : -1;
                            int restricted =
                                trial_mode < 16 && ci != 0 &&
                                ci != 2;
                            adapt_cache_entry *ce = NULL;
                            pitch_cache_entry *pce = NULL;
                            size_t limit = w_max_bound;
                            if (gbest_ei >= 0) {
                                size_t glimit =
                                    gbest_hi -
                                    (nent > gbest_ei ? 1 : 0);
                                if (glimit < limit)
                                    limit = glimit;
                            }
                            if (nent >= 24)
                                break;
                            ei = nent;
                            pci[ei] = ci;
                            pvar[ei] = variant16;
                            nent++;
                            /* Adaptive cache (modes
                             * 12/13), as in the loop
                             * below at w_max_bound. */
                            if (acache != NULL &&
                                data_id >= 0 &&
                                trial_mode < 16) {
                                int ai3;
                                for (ai3 = 0; ai3 < nacache;
                                     ai3++) {
                                    adapt_cache_entry *e =
                                        &acache[ai3];
                                    if (e->data_id ==
                                            data_id &&
                                        e->mode == acache_mode &&
                                        e->variant == 0 &&
                                        e->type ==
                                            cand[ci]->type &&
                                        e->order ==
                                            cand[ci]->order &&
                                        e->shift ==
                                            cand[ci]->shift &&
                                        memcmp(e->coef,
                                               cand[ci]->coef,
                                               sizeof(e->coef)) ==
                                            0) {
                                        ce = e;
                                        break;
                                    }
                                }
                                if (ce != NULL &&
                                    ce->w != 0) {
                                    if (ce->w <=
                                        w_max_bound) {
                                        pstate[ei] = 2;
                                        plo[ei] = phi[ei] =
                                            ce->w;
                                        pdlo[ei] = pdhi[ei] =
                                            ce->delta;
                                        pbytes[ei] = ce->bytes;
                                    }
                                    pce_ac[ei] = ce;
                                    goto pitch_ent_done;
                                }
                                if (ce != NULL &&
                                    limit <=
                                        (trial_mode >= 12 &&
                                                 ci > 0 &&
                                                 !(trial_mode >=
                                                           16
                                                       ? pitch_lags16_done
                                                             [0]
                                                       : pitch_lags_done)
                                             ? ce->lb_alt
                                             : ce->lb)) {
                                    pce_ac[ei] = ce;
                                    goto pitch_ent_done;
                                }
                            }
                            if (restricted) {
                                /* No pitch trial for this
                                 * candidate (only a cached
                                 * exact substream above can
                                 * win); the loop below
                                 * still creates its cache
                                 * entry. */
                                if (acache != NULL &&
                                    data_id >= 0 &&
                                    trial_mode < 16 &&
                                    ce == NULL &&
                                    nacache <
                                        adapt_cache_cap()) {
                                    ce = &acache[nacache++];
                                    ce->data_id = data_id;
                                    ce->mode = acache_mode;
                                    ce->variant = 0;
                                    ce->type = cand[ci]->type;
                                    ce->order =
                                        cand[ci]->order;
                                    ce->shift =
                                        cand[ci]->shift;
                                    memcpy(ce->coef,
                                           cand[ci]->coef,
                                           sizeof(ce->coef));
                                    ce->w = 0;
                                    ce->delta = 0;
                                    ce->lb = 0;
                                    ce->lb_alt = 0;
                                    ce->clo = ce->chi = 0;
                                    ce->cdelta_lo =
                                        ce->cdelta_hi = 0;
                                    ce->bytes = NULL;
                                }
                                pce_ac[ei] = ce;
                                goto pitch_ent_done;
                            }
                            /* A costing limit below 8
                             * would skip the trial (and
                             * its lag establishment)
                             * where the sequential loop,
                             * with a larger bound, runs
                             * it; cost at 8 instead --
                             * the interval still decides
                             * selection exactly. */
                            if (limit < 8)
                                limit = 8;
                            {
                            int pcache_use =
                                pcache != NULL &&
                                pitch_id >= 0 &&
                                cand[ci]->type != 5 &&
                                (size_t)cand[ci]->order < n;
                            /* Pitch-cache lookup also
                             * for plain couplings
                             * (v0.83, encode speed
                             * only): entries are keyed
                             * by lag source, and a hit
                             * is used only when the
                             * lags it was proven under
                             * are the lags this trial
                             * establishes -- already
                             * done (lag_src is their
                             * source), or established
                             * from the lag cache under
                             * this candidate below,
                             * exactly as the uncached
                             * trial establishes them
                             * before costing. When the
                             * lag cache holds different
                             * lags (candidate 0 was
                             * adaptive-cache-skipped,
                             * so the extra candidate
                             * would search its own),
                             * establish fails and the
                             * trial runs normally.
                             * Exact/lb/interval hits
                             * then enter selection
                             * with proven values only,
                             * as under the weighted
                             * couplings since v0.76/
                             * v0.81. */
                            int pcache_lookup = 1;
                            int cache_done = 0;
                            int *lags_ptr =
                                variant16 >= 0
                                    ? pitch_lags16[variant16]
                                    : pitch_lags;
                            int *lags_done_ptr =
                                variant16 >= 0
                                    ? &pitch_lags16_done
                                          [variant16]
                                    : &pitch_lags_done;
                            size_t lags_bytes =
                                variant16 >= 0
                                    ? sizeof(pitch_lags16[0])
                                    : sizeof(pitch_lags);
                            int lags_were_done =
                                *lags_done_ptr;
                            const adapt_cand *lag_src =
                                lags_were_done
                                    ? (variant16 >= 0
                                           ? lag_src16
                                                 [variant16]
                                           : lag_src_pitch)
                                    : cand[ci];
                            plag_alt[ei] = !lags_were_done;
                            if (pcache_use && pcache_lookup &&
                                lag_src != NULL) {
                                pce = pitch_cache_find(
                                    pcache, &npcache,
                                    pitch_id, acache_mode,
                                    variant16, cand[ci],
                                    lag_src, 0);
                                if (pce != NULL &&
                                    (pce->w != 0 ||
                                     limit <= pce->lb ||
                                     pce->clo != 0)) {
                                    int establish = 1;
                                    if (!lags_were_done) {
                                        const adapt_cand
                                            *key =
                                            ch_count == 2
                                                ? (variant16 >=
                                                           0
                                                       ? &pitch_lag_key16
                                                             [variant16]
                                                             [pitch_id]
                                                       : &pitch_lag_key
                                                             [pitch_id])
                                            : ch_count == 1
                                                ? (variant16 >=
                                                           0
                                                       ? &mono_pitch_key16
                                                             [variant16]
                                                       : &mono_pitch_key)
                                                : NULL;
                                        int cached =
                                            ch_count == 2
                                                ? (variant16 >=
                                                           0
                                                       ? pitch_lag_cached16
                                                             [variant16]
                                                             [pitch_id]
                                                       : pitch_lag_cached
                                                             [pitch_id])
                                            : ch_count == 1
                                                ? (variant16 >=
                                                           0
                                                       ? mono_pitch_cached16
                                                             [variant16]
                                                       : mono_pitch_cached)
                                                : 0;
                                        establish = 0;
                                        if (cached &&
                                            key != NULL &&
                                            adapt_cand_eq(
                                                key,
                                                cand[ci])) {
                                            memcpy(
                                                lags_ptr,
                                                ch_count == 2
                                                    ? (variant16 >=
                                                               0
                                                           ? pitch_lag_cache16
                                                                 [variant16]
                                                                 [pitch_id]
                                                           : pitch_lag_cache
                                                                 [pitch_id])
                                                    : (variant16 >=
                                                               0
                                                           ? mono_pitch_lags16
                                                                 [variant16]
                                                           : mono_pitch_lags),
                                                lags_bytes);
                                            *lags_done_ptr = 1;
                                            lags_were_done = 1;
                                            if (variant16 >= 0)
                                                lag_src16
                                                    [variant16] =
                                                    cand[ci];
                                            else
                                                lag_src_pitch =
                                                    cand[ci];
                                            establish = 1;
                                        }
                                    }
                                    if (establish) {
                                        cache_done = 1;
                                        if (pce->w != 0 &&
                                            pce->w <=
                                                w_max_bound) {
                                            pstate[ei] = 2;
                                            plo[ei] = phi[ei] =
                                                pce->w;
                                            pdlo[ei] =
                                                pdhi[ei] =
                                                pce->delta;
                                            pbytes[ei] =
                                                pce->bytes;
                                        } else if (
                                            pce->w == 0 &&
                                            limit > pce->lb &&
                                            pce->clo != 0) {
                                            /* Interval hit
                                             * (v0.81, encode
                                             * speed only): a
                                             * previous trial of
                                             * this stream/
                                             * candidate/mode/
                                             * variant with the
                                             * same lag source
                                             * proved [clo, chi]
                                             * bracketing the true
                                             * length for that key
                                             * (depth/waste fixed
                                             * per pitch_id, lags
                                             * fixed by the lag
                                             * source and
                                             * established above
                                             * as for an exact/lb
                                             * hit); a partial-lo
                                             * interval depends on
                                             * its abort bound, but
                                             * selection only needs
                                             * lo <= true <= hi.
                                             * Enter interval-
                                             * first selection
                                             * with the cached
                                             * interval; defer
                                             * building the
                                             * trial state until
                                             * the encode phase
                                             * picks this entry,
                                             * then reconstruction
                                             * reruns
                                             * pitch_trial_cost
                                             * at w_max_bound
                                             * (prep caches hold
                                             * only deterministic
                                             * values; a mode 13
                                             * splice that has
                                             * become available
                                             * emits the
                                             * identical
                                             * substream). A
                                             * candidate re-
                                             * costing would have
                                             * aborted on the
                                             * gbest limit has
                                             * clo above it and
                                             * cannot be picked
                                             * over the gbest
                                             * entry, as in the
                                             * plain adaptive
                                             * interval cache.
                                             * The proven bound
                                             * clo - 1 is stored
                                             * at once. */
                                            plo[ei] = pce->clo;
                                            phi[ei] = pce->chi;
                                            pdlo[ei] =
                                                pce->cdlo;
                                            pdhi[ei] =
                                                pce->cdhi;
                                            /* gbest-limit
                                             * exclusion as
                                             * in the plain
                                             * interval hit
                                             * (v0.83): limit
                                             * is the
                                             * gbest-tightened
                                             * bound, and a
                                             * hit above it
                                             * would only be
                                             * defer-encoded
                                             * to lose. */
                                            pstate[ei] =
                                                plo[ei] <= limit
                                                    ? 1
                                                    : 0;
                                            pdefer[ei] = 1;
                                            if (plo[ei] > 0 &&
                                                plo[ei] - 1 >
                                                    pce->lb)
                                                pce->lb =
                                                    plo[ei] - 1;
                                            if (acache != NULL &&
                                                data_id >= 0 &&
                                                trial_mode < 16 &&
                                                ce == NULL &&
                                                nacache <
                                                    adapt_cache_cap()) {
                                                ce = &acache
                                                         [nacache++];
                                                ce->data_id =
                                                    data_id;
                                                ce->mode =
                                                    acache_mode;
                                                ce->variant = 0;
                                                ce->type =
                                                    cand[ci]->type;
                                                ce->order =
                                                    cand[ci]->order;
                                                ce->shift =
                                                    cand[ci]->shift;
                                                memcpy(
                                                    ce->coef,
                                                    cand[ci]->coef,
                                                    sizeof(
                                                        ce->coef));
                                                ce->w = 0;
                                                ce->delta = 0;
                                                ce->lb = 0;
                                                ce->lb_alt = 0;
                                                ce->clo =
                                                    ce->chi = 0;
                                                ce->cdelta_lo =
                                                    ce->cdelta_hi =
                                                        0;
                                                ce->bytes = NULL;
                                            }
                                            if (ce != NULL &&
                                                ci > 0 &&
                                                plo[ei] > 0) {
                                                size_t *lbp =
                                                    plag_alt[ei]
                                                        ? &ce->lb_alt
                                                        : &ce->lb;
                                                if (plo[ei] - 1 >
                                                    *lbp)
                                                    *lbp =
                                                        plo[ei] - 1;
                                            }
                                        }
                                    }
                                }
                            }
                            if (!cache_done) {
                                pitch_prep *prep = NULL;
                                int kind;
                                if (!*lags_done_ptr) {
                                    const adapt_cand *key =
                                        ch_count == 2
                                            ? (variant16 >= 0
                                                   ? &pitch_lag_key16
                                                         [variant16]
                                                         [pitch_id]
                                                   : &pitch_lag_key
                                                         [pitch_id])
                                        : ch_count == 1
                                            ? (variant16 >= 0
                                                   ? &mono_pitch_key16
                                                         [variant16]
                                                   : &mono_pitch_key)
                                            : NULL;
                                    int cached =
                                        ch_count == 2
                                            ? (variant16 >= 0
                                                   ? pitch_lag_cached16
                                                         [variant16]
                                                         [pitch_id]
                                                   : pitch_lag_cached
                                                         [pitch_id])
                                        : ch_count == 1
                                            ? (variant16 >= 0
                                                   ? mono_pitch_cached16
                                                         [variant16]
                                                   : mono_pitch_cached)
                                            : 0;
                                    if (cached && key != NULL &&
                                        adapt_cand_eq(
                                            key, cand[ci])) {
                                        memcpy(
                                            lags_ptr,
                                            ch_count == 2
                                                ? (variant16 >= 0
                                                       ? pitch_lag_cache16
                                                             [variant16]
                                                             [pitch_id]
                                                       : pitch_lag_cache
                                                             [pitch_id])
                                                : (variant16 >= 0
                                                       ? mono_pitch_lags16
                                                             [variant16]
                                                       : mono_pitch_lags),
                                            lags_bytes);
                                        *lags_done_ptr = 1;
                                        lags_were_done = 1;
                                        if (variant16 >= 0)
                                            lag_src16
                                                [variant16] =
                                                cand[ci];
                                        else
                                            lag_src_pitch =
                                                cand[ci];
                                    }
                                }
                                if (pitch_id >= 0 &&
                                    n <= 65536) {
                                    int role =
                                        variant16 >= 0
                                            ? 2 +
                                                  variant16 * 5 +
                                                  (ci < 4 ? ci
                                                          : 4)
                                            : ci == 0 ? 0 : 1;
                                    if (pitch_preps[pitch_id]
                                                   [role] ==
                                        NULL)
                                        pitch_preps[pitch_id]
                                                   [role] =
                                            (pitch_prep *)calloc(
                                                1,
                                                sizeof(
                                                    pitch_prep));
                                    prep =
                                        pitch_preps[pitch_id]
                                                   [role];
                                }
                                pinit[ei] = 1;
                                kind = pitch_trial_cost(
                                    adapt_waste > 0
                                        ? adapt_shifted
                                        : work + (size_t)c * n,
                                    n, depth - adapt_waste,
                                    adapt_waste, cand[ci],
                                    limit, lags_ptr,
                                    lags_done_ptr,
                                    trial_mode == 13 ||
                                        variant16 >= 0,
                                    prep,
                                    variant16 == 0 ? 2048
                                                   : PITCH_SEG,
                                    variant16 == 1
                                        ? 2048
                                        : PITCH_LAG_MAX,
                                    variant16,
                                    /* Prep roles are
                                     * distinct per entry
                                     * unless two candidates
                                     * share the ci >= 4 role;
                                     * only then must the
                                     * residuals be copied. */
                                    trial_mode >= 16 &&
                                        ncand >= 6,
                                    0, 0, 0, 0, coupling >= 12 || v098_pitchfast(),
                                    pass20 ? 7 : 4,
                                    !pass20 &&
                                        allow_level >= 18 &&
                                        v093_quad &&
                                        v093_pitchpark &&
                                        w_max_bound * 2 >= n,
                                    &pst[ei]);
                                if (*lags_done_ptr &&
                                    (variant16 >= 0
                                         ? lag_src16
                                               [variant16]
                                         : lag_src_pitch) ==
                                        NULL) {
                                    if (variant16 >= 0)
                                        lag_src16[variant16] =
                                            cand[ci];
                                    else
                                        lag_src_pitch =
                                            cand[ci];
                                }
                                if (!lags_were_done &&
                                    *lags_done_ptr &&
                                    ch_count <= 2) {
                                    if (ch_count == 2) {
                                        if (variant16 >= 0) {
                                            memcpy(
                                                pitch_lag_cache16
                                                    [variant16]
                                                    [pitch_id],
                                                lags_ptr,
                                                lags_bytes);
                                            pitch_lag_key16
                                                [variant16]
                                                [pitch_id] =
                                                *cand[ci];
                                            pitch_lag_cached16
                                                [variant16]
                                                [pitch_id] = 1;
                                        } else {
                                            memcpy(
                                                pitch_lag_cache
                                                    [pitch_id],
                                                lags_ptr,
                                                lags_bytes);
                                            pitch_lag_key
                                                [pitch_id] =
                                                *cand[ci];
                                            pitch_lag_cached
                                                [pitch_id] = 1;
                                        }
                                    } else if (variant16 >=
                                               0) {
                                        memcpy(
                                            mono_pitch_lags16
                                                [variant16],
                                            lags_ptr,
                                            lags_bytes);
                                        mono_pitch_key16
                                            [variant16] =
                                            *cand[ci];
                                        mono_pitch_cached16
                                            [variant16] = 1;
                                    } else {
                                        memcpy(mono_pitch_lags,
                                               lags_ptr,
                                               lags_bytes);
                                        mono_pitch_key =
                                            *cand[ci];
                                        mono_pitch_cached = 1;
                                    }
                                }
                                if (pcache_use &&
                                    lag_src != NULL)
                                    pce = pitch_cache_find(
                                        pcache, &npcache,
                                        pitch_id, acache_mode,
                                        variant16, cand[ci],
                                        lag_src, 1);
                                if (kind == 2) {
                                    pstate[ei] = 2;
                                    plo[ei] = phi[ei] =
                                        pst[ei].w;
                                    pdlo[ei] = pdhi[ei] =
                                        pst[ei].delta;
                                    pbytes[ei] =
                                        pst[ei].bytes;
                                } else if (kind == 1) {
                                    pstate[ei] = 1;
                                    plo[ei] = pst[ei].lo;
                                    phi[ei] = pst[ei].hi;
                                    pdlo[ei] = pst[ei].dlo;
                                    pdhi[ei] = pst[ei].dhi;
                                }
                                if (!pass20 &&
                                    allow_level >= 18 &&
                                    v093_quad &&
                                    v093_pitchpark &&
                                    pcache_use &&
                                    lag_src != NULL &&
                                    (pst[ei].lo7 != 0 ||
                                     pst[ei].lb ==
                                         (size_t)-1)) {
                                    /* Park the pc11
                                     * interval (or the
                                     * never-emits bound,
                                     * which is ctx-
                                     * independent) in the
                                     * pitch cache under the
                                     * pass-20 mode (v0.93,
                                     * see pitch_trial_cost):
                                     * the pass-20 trial of
                                     * this stream/candidate/
                                     * variant/lag source
                                     * then hits the existing
                                     * interval-hit path and
                                     * defers the gain search
                                     * until picked. */
                                    pitch_cache_entry *pce7 =
                                        pitch_cache_find(
                                            pcache, &npcache,
                                            pitch_id,
                                            20 + trial_mode,
                                            variant16, cand[ci],
                                            lag_src, 1);
                                    if (pce7 != NULL &&
                                        pce7->w == 0) {
                                        if (pst[ei].lb ==
                                            (size_t)-1)
                                            pce7->lb =
                                                (size_t)-1 - 1;
                                        if (pst[ei].lo7 != 0 &&
                                            (pce7->clo == 0 ||
                                             (pce7->chi >=
                                                  (size_t)-1 /
                                                      8 &&
                                              pst[ei].lo7 >
                                                  pce7->clo) ||
                                             pst[ei].hi7 <
                                                 pce7->chi)) {
                                            pce7->clo =
                                                pst[ei].lo7;
                                            pce7->chi =
                                                pst[ei].hi7;
                                            pce7->cdlo =
                                                pst[ei].dlo7;
                                            pce7->cdhi =
                                                pst[ei].dhi7;
                                        }
                                    }
                                }
                                /* Cache stores the
                                 * sequential loop made at
                                 * once; a costed entry's
                                 * store waits for the
                                 * encode phase. */
                                if (pce != NULL && kind == 1 &&
                                    pce->clo == 0) {
                                    pce->clo = plo[ei];
                                    pce->chi = phi[ei];
                                    pce->cdlo = pdlo[ei];
                                    pce->cdhi = pdhi[ei];
                                }
                                if (pce != NULL &&
                                    kind != 1) {
                                    if (kind == 2 &&
                                        pce->w == 0) {
                                        pce->bytes =
                                            (uint8_t *)malloc(
                                                pst[ei].w);
                                        if (pce->bytes !=
                                            NULL) {
                                            memcpy(
                                                pce->bytes,
                                                pst[ei].bytes,
                                                pst[ei].w);
                                            pce->w =
                                                pst[ei].w;
                                            pce->delta =
                                                pst[ei].delta;
                                        } else if (pst[ei].w >
                                                       0 &&
                                                   pst[ei].w -
                                                           1 >
                                                       pce->lb) {
                                            pce->lb =
                                                pst[ei].w - 1;
                                        }
                                    } else if (kind == 0) {
                                        if (pst[ei].lb >
                                            pce->lb)
                                            pce->lb =
                                                pst[ei].lb;
                                        /* Kind-0 interval
                                         * (v0.82): splice
                                         * exact length,
                                         * costing interval
                                         * above the limit,
                                         * or prefix lo.
                                         * Later lookups
                                         * enter interval-
                                         * first selection
                                         * with it (the
                                         * v0.81 hit path)
                                         * instead of
                                         * re-running the
                                         * gain search. */
                                        if (pst[ei].lo != 0 &&
                                            (pce->clo == 0 ||
                                             (pce->chi >=
                                                  (size_t)-1 / 8 &&
                                              pst[ei].lo >
                                                  pce->clo))) {
                                            pce->clo =
                                                pst[ei].lo;
                                            pce->chi =
                                                pst[ei].hi;
                                            pce->cdlo =
                                                pst[ei].dlo;
                                            pce->cdhi =
                                                pst[ei].dhi;
                                        }
                                    }
                                }
                                if (acache != NULL &&
                                    data_id >= 0 &&
                                    trial_mode < 16) {
                                    if (ce == NULL &&
                                        nacache <
                                            adapt_cache_cap()) {
                                        ce =
                                            &acache[nacache++];
                                        ce->data_id = data_id;
                                        ce->mode =
                                            acache_mode;
                                        ce->variant = 0;
                                        ce->type =
                                            cand[ci]->type;
                                        ce->order =
                                            cand[ci]->order;
                                        ce->shift =
                                            cand[ci]->shift;
                                        memcpy(ce->coef,
                                               cand[ci]->coef,
                                               sizeof(
                                                   ce->coef));
                                        ce->w = 0;
                                        ce->delta = 0;
                                        ce->lb = 0;
                                        ce->lb_alt = 0;
                                        ce->clo = ce->chi = 0;
                                        ce->cdelta_lo =
                                            ce->cdelta_hi = 0;
                                        ce->bytes = NULL;
                                    }
                                    if (ce != NULL &&
                                        kind == 2 &&
                                        ce->w == 0) {
                                        ce->bytes =
                                            (uint8_t *)malloc(
                                                pst[ei].w);
                                        if (ce->bytes !=
                                            NULL) {
                                            memcpy(
                                                ce->bytes,
                                                pst[ei].bytes,
                                                pst[ei].w);
                                            ce->w = pst[ei].w;
                                            ce->delta =
                                                pst[ei].delta;
                                        }
                                    } else if (ce != NULL &&
                                               kind == 0 &&
                                               ci > 0 &&
                                               pst[ei].lb !=
                                                   0) {
                                        size_t *lbp =
                                            plag_alt[ei]
                                                ? &ce->lb_alt
                                                : &ce->lb;
                                        if (pst[ei].lb > *lbp)
                                            *lbp = pst[ei].lb;
                                    }
                                }
                            }
                            pce_pc[ei] = pce;
                            }
                        pitch_ent_done:
                            if (pce_ac[ei] == NULL)
                                pce_ac[ei] = ce;
                            if (pstate[ei] != 0 &&
                                (plo[ei] > w_max_bound ||
                                 tpos + plo[ei] +
                                         (size_t)pdlo[ei] >
                                     trial_cap))
                                pstate[ei] = 0;
                            if (pstate[ei] != 0 &&
                                phi[ei] <= w_max_bound &&
                                tpos + phi[ei] +
                                        (size_t)pdhi[ei] <=
                                    trial_cap &&
                                (gbest_ei < 0 ||
                                 phi[ei] < gbest_hi ||
                                 (phi[ei] == gbest_hi &&
                                  ei < gbest_ei))) {
                                gbest_hi = phi[ei];
                                gbest_ei = ei;
                            }
                        }
                    }
                    {
                        size_t best_exact = 0;
                        int best_ei = -1;
                        for (;;) {
                            int pick = -1;
                            size_t w;
                            int delta = 0;
                            for (ei = 0; ei < nent; ei++) {
                                if (pstate[ei] != 1 &&
                                    pstate[ei] != 2)
                                    continue;
                                if (best_exact != 0 &&
                                    !(plo[ei] < best_exact ||
                                      (plo[ei] ==
                                           best_exact &&
                                       ei < best_ei)))
                                    continue;
                                if (pick < 0 ||
                                    plo[ei] < plo[pick] ||
                                    (plo[ei] == plo[pick] &&
                                     ei < pick))
                                    pick = ei;
                            }
                            if (pick < 0)
                                break;
                            ei = pick;
                            if (pstate[ei] == 2) {
                                w = plo[ei];
                                delta = pdlo[ei];
                                pstate[ei] = 3;
                                if (tpos + w +
                                            (size_t)delta <=
                                        trial_cap &&
                                    (best_exact == 0 ||
                                     w < best_exact ||
                                     (w == best_exact &&
                                      ei < best_ei))) {
                                    memcpy(adapt_trial + tpos,
                                           pbytes[ei], w);
                                    best_exact = w;
                                    best_ei = ei;
                                }
                                continue;
                            }
                            {
                                size_t elb = 0;
                                if (pdefer[ei]) {
                                    /* Deferred interval
                                     * hit picked for
                                     * encoding: rebuild
                                     * the trial state
                                     * now (see the
                                     * interval-hit
                                     * comment above).
                                     * w_max_bound >=
                                     * plo[ei] here, so
                                     * costing reproduces
                                     * kind 1 (or a
                                     * splice kind 2 with
                                     * the identical
                                     * substream); kind 0
                                     * is only an OOM
                                     * path. */
                                    int dci = pci[ei];
                                    int dvar = pvar[ei];
                                    int pitch_id =
                                        ch_count == 2
                                            ? stereo_data_id(
                                                  coupling, c)
                                        : ch_count == 1
                                            ? 9
                                            : -1;
                                    pitch_prep *prep = NULL;
                                    int *lags_ptr =
                                        dvar >= 0
                                            ? pitch_lags16[dvar]
                                            : pitch_lags;
                                    int *lags_done_ptr =
                                        dvar >= 0
                                            ? &pitch_lags16_done
                                                  [dvar]
                                            : &pitch_lags_done;
                                    int dkind;
                                    if (pitch_id >= 0 &&
                                        n <= 65536) {
                                        int role =
                                            dvar >= 0
                                                ? 2 + dvar * 5 +
                                                      (dci < 4
                                                           ? dci
                                                           : 4)
                                                : dci == 0 ? 0
                                                           : 1;
                                        if (pitch_preps
                                                [pitch_id]
                                                [role] == NULL)
                                            pitch_preps
                                                [pitch_id]
                                                [role] =
                                                (pitch_prep *)
                                                    calloc(
                                                        1,
                                                        sizeof(
                                                            pitch_prep));
                                        prep = pitch_preps
                                                   [pitch_id]
                                                   [role];
                                    }
                                    pinit[ei] = 1;
                                    dkind =
                                        pitch_trial_cost(
                                            adapt_waste > 0
                                                ? adapt_shifted
                                                : work +
                                                      (size_t)c *
                                                          n,
                                            n,
                                            depth -
                                                adapt_waste,
                                            adapt_waste,
                                            cand[dci],
                                            w_max_bound,
                                            lags_ptr,
                                            lags_done_ptr,
                                            trial_mode == 13 ||
                                                dvar >= 0,
                                            prep,
                                            dvar == 0
                                                ? 2048
                                                : PITCH_SEG,
                                            dvar == 1
                                                ? 2048
                                                : PITCH_LAG_MAX,
                                            dvar,
                                            trial_mode >= 16 &&
                                                ncand >= 6,
                                            plo[ei], phi[ei],
                                            pdlo[ei], pdhi[ei],
                                            coupling >= 12 || v098_pitchfast(),
                                            pass20 ? 7 : 4, 0,
                                            &pst[ei]);
                                    if (dkind == 2) {
                                        w = pst[ei].w;
                                        delta =
                                            pst[ei].delta;
                                        memcpy(adapt_chan,
                                               pst[ei].bytes,
                                               w);
                                    } else if (dkind == 1) {
                                        w =
                                            pitch_trial_encode(
                                                &pst[ei],
                                                adapt_waste > 0
                                                    ? adapt_shifted
                                                    : work +
                                                          (size_t)c *
                                                              n,
                                                n, adapt_chan,
                                                w_max_bound,
                                                &delta, &elb);
                                    } else {
                                        w = 0;
                                        elb = pst[ei].lb;
                                    }
                                } else {
                                    w = pitch_trial_encode(
                                        &pst[ei],
                                        adapt_waste > 0
                                            ? adapt_shifted
                                            : work +
                                                  (size_t)c * n,
                                        n, adapt_chan,
                                        w_max_bound, &delta,
                                        &elb);
                                }
                                pstate[ei] = 3;
                                if (pce_pc[ei] != NULL) {
                                    pitch_cache_entry *pce =
                                        pce_pc[ei];
                                    if (w != 0 &&
                                        pce->w == 0) {
                                        pce->bytes =
                                            (uint8_t *)malloc(
                                                w);
                                        if (pce->bytes !=
                                            NULL) {
                                            memcpy(pce->bytes,
                                                   adapt_chan,
                                                   w);
                                            pce->w = w;
                                            pce->delta = delta;
                                        } else if (w - 1 >
                                                   pce->lb) {
                                            pce->lb = w - 1;
                                        }
                                    } else if (w == 0) {
                                        if (elb > pce->lb)
                                            pce->lb = elb;
                                        /* Refine a partial
                                         * interval's lo with
                                         * the proven abort
                                         * bound (v0.83), so a
                                         * later repeat skips
                                         * or excludes on the
                                         * raised lo instead of
                                         * defer-encoding to
                                         * lose again. */
                                        if (pce->clo != 0 &&
                                            pce->chi >=
                                                (size_t)-1 / 8 &&
                                            elb < (size_t)-1 / 4 &&
                                            elb + 1 > pce->clo)
                                            pce->clo = elb + 1;
                                    }
                                }
                                if (pce_ac[ei] != NULL) {
                                    adapt_cache_entry *ce =
                                        pce_ac[ei];
                                    if (w != 0 &&
                                        ce->w == 0) {
                                        ce->bytes =
                                            (uint8_t *)malloc(
                                                w);
                                        if (ce->bytes !=
                                            NULL) {
                                            memcpy(ce->bytes,
                                                   adapt_chan,
                                                   w);
                                            ce->w = w;
                                            ce->delta = delta;
                                        }
                                    } else if (w == 0 &&
                                               pci[ei] > 0) {
                                        size_t *lbp =
                                            plag_alt[ei]
                                                ? &ce->lb_alt
                                                : &ce->lb;
                                        if (elb > *lbp)
                                            *lbp = elb;
                                    }
                                }
                            }
                            if (w != 0 &&
                                tpos + w + (size_t)delta <=
                                    trial_cap &&
                                (best_exact == 0 ||
                                 w < best_exact ||
                                 (w == best_exact &&
                                  ei < best_ei))) {
                                memcpy(adapt_trial + tpos,
                                       adapt_chan, w);
                                best_exact = w;
                                best_ei = ei;
                            }
                        }
                        /* Costed but never encoded: the
                         * proven bound lo - 1. */
                        for (ei = 0; ei < nent; ei++) {
                            if (!pinit[ei] ||
                                pst[ei].kind != 1 ||
                                pstate[ei] == 3)
                                continue;
                            if (pce_pc[ei] != NULL &&
                                plo[ei] > 0 &&
                                plo[ei] - 1 >
                                    pce_pc[ei]->lb)
                                pce_pc[ei]->lb = plo[ei] - 1;
                            if (pce_ac[ei] != NULL &&
                                pci[ei] > 0 && plo[ei] > 0) {
                                size_t *lbp =
                                    plag_alt[ei]
                                        ? &pce_ac[ei]->lb_alt
                                        : &pce_ac[ei]->lb;
                                if (plo[ei] - 1 > *lbp)
                                    *lbp = plo[ei] - 1;
                            }
                        }
                        best_w = best_exact;
                    }
                    for (ei = 0; ei < nent; ei++)
                        if (pinit[ei])
                            pitch_trial_state_clear(&pst[ei]);
                }
                if (!costed_done)
                for (ci = 0; ci < ncand; ci++) {
                    size_t w, w_max, rem_min;
                    int variant = trial_mode == 6 ||
                                          trial_mode == 11 ||
                                          trial_mode == 14
                                      ? ci
                                      : 0;
                    int gen_failed = 0;
                    size_t trial_lb = 0;
                    size_t trial_lo = 0, trial_hi = 0;
                    int trial_dlo = 0, trial_dhi = 0;
                    size_t trial_lo7 = 0, trial_hi7 = 0;
                    int trial_dlo7 = 0, trial_dhi7 = 0;
                    size_t park_lo = 0, park_hi = 0;
                    int park_dlo = 0, park_dhi = 0;
                    int trial_lag_alt = 0;
                    int dup = 0, cj;
                    int data_id = ch_count == 2
                                      ? stereo_data_id(coupling,
                                                       c)
                                      : -1;
                    /* Weighted base channel, pitch trial:
                     * keep the original weighted ids (5/7)
                     * for the adaptive cache only (v0.76:
                     * pitch lag cache, pitch prep and the
                     * pitch-result cache use pitch_id, the
                     * plain stream id, below). Pitch lags are
                     * searched on candidate 0's residuals
                     * and reused for the extra candidate,
                     * so a cache hit on candidate 0 would
                     * change which residuals the extra
                     * candidate's lags come from (and a
                     * cached extra-candidate substream may
                     * have been produced with lags searched
                     * on its own residuals in an earlier
                     * coupling where candidate 0 hit).
                     * Running the base pitch trial exactly
                     * as before the data_id remap keeps
                     * the payload byte-identical; the
                     * costing/extra/segment/mode-4/mode-11
                     * sharing above is unaffected. */
                    if (coupling >= 4 && c == 0 &&
                        trial_mode >= 12 && trial_mode != 14)
                        data_id = (coupling & 1) == 0
                                      ? 5 : 7;
                    /* Mode 14 (v0.76): the segmented
                     * pitch trial is deterministic in the
                     * stream and segment candidates (its
                     * lags are searched inside the trial,
                     * no shared lag state), so the
                     * weighted base channel shares the
                     * plain stream's segment-candidate
                     * and adaptive caches instead of
                     * regenerating/re-trialling under
                     * ids 5/7. Exact/lower-bound entries
                     * are checked against the current
                     * win bound before use, as for the
                     * plain repeat streams. */
                    adapt_cache_entry *ce = NULL;
                    int64_t *resid = NULL;
                    int *rdone = NULL;
                    int64_t *resid4 = NULL;
                    int *r4done = NULL;
                    int delta = 0;
                    if (cand[ci] == NULL)
                        continue;
                    if ((trial_mode == 6 || trial_mode == 11 ||
                         trial_mode == 14) &&
                        !seg_valid[ci])
                        continue;
                    for (cj = 0; trial_mode != 6 &&
                                 trial_mode != 11 &&
                                 trial_mode != 14 && cj < ci;
                         cj++)
                        if (cand[cj] != NULL &&
                            cand[ci]->type == cand[cj]->type &&
                            cand[ci]->order == cand[cj]->order &&
                            cand[ci]->shift == cand[cj]->shift &&
                            memcmp(cand[ci]->coef, cand[cj]->coef,
                                   sizeof(cand[0]->coef)) == 0)
                            dup = 1;
                    if (dup)
                        continue;
                    /* Provable win bound for this candidate:
                     * the finished payload must stay below
                     * bound, each remaining channel's
                     * substream is at least 3 bytes (type +
                     * length uvarint + arithmetic stream),
                     * and only a strictly smaller substream
                     * displaces best_w. A candidate that
                     * cannot meet w_max cannot change the
                     * outcome, so it is skipped or aborted
                     * early inside the trial. */
                    rem_min = 3 * (size_t)(ch_count - c - 1);
                    if (bound < tpos + rem_min + 4)
                        continue;
                    w_max = bound - 1 - tpos - rem_min;
                    if (best_w != 0 && best_w - 1 < w_max)
                        w_max = best_w - 1;
                    if (w_max < 3)
                        continue;
                    if (acache != NULL && data_id >= 0 &&
                        trial_mode < 16) {
                        int ei;
                        for (ei = 0; ei < nacache; ei++) {
                            adapt_cache_entry *e = &acache[ei];
                            if (e->data_id == data_id &&
                                e->mode == acache_mode &&
                                e->variant == variant &&
                                e->type == cand[ci]->type &&
                                e->order == cand[ci]->order &&
                                e->shift == cand[ci]->shift &&
                                memcmp(e->coef, cand[ci]->coef,
                                       sizeof(e->coef)) == 0) {
                                ce = e;
                                break;
                            }
                        }
                        if (ce != NULL && ce->w != 0) {
                            if (ce->w > w_max)
                                continue;
                            memcpy(adapt_chan, ce->bytes, ce->w);
                            w = ce->w;
                            delta = ce->delta;
                            goto have_w;
                        }
                        if (ce != NULL &&
                            w_max <= (trial_mode >= 12 &&
                                              ci > 0 &&
                                              !(trial_mode >= 16
                                                    ? pitch_lags16_done[0]
                                                    : pitch_lags_done)
                                          ? ce->lb_alt
                                          : ce->lb))
                            continue;
                        /* Mode 14 interval (v0.82): the
                         * segmented pitch trial is
                         * deterministic in the stream and
                         * segment candidates (no shared
                         * lag state), so a cached proven
                         * lo above w_max skips the whole
                         * trial, segment generation
                         * included, exactly as the lb
                         * skip above. */
                        if (trial_mode == 14 && ce != NULL &&
                            ce->clo != 0 && ce->clo > w_max)
                            continue;
                    }
                    if (trial_mode == 14 && pass20 &&
                        v094_seg14park) {
                        int ei14;
                        for (ei14 = 0; ei14 < nseg14_iv;
                             ei14++)
                            if (seg14_iv[ei14].data_id ==
                                    data_id &&
                                seg14_iv[ei14].ci == ci) {
                                park_lo =
                                    seg14_iv[ei14].lo;
                                park_hi =
                                    seg14_iv[ei14].hi;
                                park_dlo =
                                    seg14_iv[ei14].dlo;
                                park_dhi =
                                    seg14_iv[ei14].dhi;
                                break;
                            }
                        /* Parked lo above the win bound:
                         * the pc11 trial cannot win, so
                         * skip its lag/gain search and
                         * costing entirely (v0.94). The
                         * only state the unskipped trial
                         * could have populated is the
                         * deterministic segment/adaptive
                         * caches, regenerated identically
                         * when next needed. */
                        if (park_lo > w_max)
                            continue;
                    }
                    /* Residual caches (v0.57: extended to the
                     * mode 4/5 extra candidates ci >= 2, incl.
                     * long-LPC type 6 -- the key is a full
                     * adapt_cand so all 64 coefficients compare.
                     * Mode 5 reuses the rounded residuals mode 4
                     * computed for the same candidate instead of
                     * re-running the predictor; cached values are
                     * exactly the recomputed ones, so output is
                     * byte-identical. Modes < 4 keep the v0.56
                     * condition exactly. */
                    if (resid_cache != NULL && ci < 5 &&
                        trial_mode < 6 &&
                        (trial_mode >= 4 ||
                         cand[ci]->type == 4)) {
                        int slot = c * 5 + ci;
                        if (resid_cache[slot] == NULL)
                            resid_cache[slot] =
                                (int64_t *)malloc(
                                    n * sizeof(int64_t));
                        if (resid_cache[slot] != NULL) {
                            if (resid_key[slot].type !=
                                    cand[ci]->type ||
                                resid_key[slot].order !=
                                    cand[ci]->order ||
                                resid_key[slot].shift !=
                                    cand[ci]->shift ||
                                memcmp(resid_key[slot].coef,
                                       cand[ci]->coef,
                                       sizeof(resid_key[slot]
                                                  .coef)) !=
                                    0) {
                                memset(&resid_key[slot], 0,
                                       sizeof(resid_key[slot]));
                                resid_key[slot].type =
                                    cand[ci]->type;
                                resid_key[slot].order =
                                    cand[ci]->order;
                                resid_key[slot].shift =
                                    cand[ci]->shift;
                                memcpy(resid_key[slot].coef,
                                       cand[ci]->coef,
                                       sizeof(resid_key[slot]
                                                  .coef));
                                resid_done[slot] = 0;
                                if (resid4_done != NULL)
                                    resid4_done[slot] = 0;
                            }
                            if (trial_mode < 4) {
                                resid = resid_cache[slot];
                                rdone = &resid_done[slot];
                            }
                            if (resid4_cache != NULL) {
                                if (resid4_cache[slot] == NULL)
                                    resid4_cache[slot] =
                                        (int64_t *)malloc(
                                            n * sizeof(int64_t));
                                if (resid4_cache[slot] != NULL) {
                                    resid4 = resid4_cache[slot];
                                    r4done =
                                        &resid4_done[slot];
                                }
                            }
                        }
                    }
                    if (trial_mode == 6 || trial_mode == 11 ||
                        trial_mode == 14) {
                        seg_cands *entry;
                        if (data_id >= 0) {
                            if (seg_cache[data_id][ci] == NULL)
                                seg_cache[data_id][ci] =
                                    (seg_cands *)calloc(
                                        1, sizeof(seg_cands));
                            entry = seg_cache[data_id][ci];
                        } else if (ch_count == 1) {
                            entry = &mono_seg[ci];
                        } else {
                            entry = &seg_local[ci];
                            entry->done = 0;
                        }
                        if (entry == NULL) {
                            w = 0;
                            gen_failed = 1;
                        } else {
                            const int32_t *sx =
                                work + (size_t)c * n;
                            int sdepth = depth;
                            int waste = ci >= 2 ? seg_waste
                                                : 0;
                            if (waste > 0) {
                                size_t ii;
                                if (seg_shifted == NULL)
                                    seg_shifted =
                                        (int32_t *)malloc(
                                            n * sizeof(int32_t));
                                if (seg_shifted == NULL) {
                                    gen_failed = 1;
                                } else {
                                    for (ii = 0; ii < n; ii++)
                                        seg_shifted[ii] =
                                            sx[ii] >> waste;
                                    sx = seg_shifted;
                                    sdepth = depth - waste;
                                }
                            }
                            if (!gen_failed && !entry->done &&
                                gen_seg_candidates(
                                    sx, n, sdepth,
                                    seg_len_v[ci], entry,
                                    &seg_wins) != 0)
                                gen_failed = 1;
                            if (gen_failed) {
                                w = 0;
                            } else if (trial_mode == 14) {
                                if (ci == 1 || ci == 3) {
                                    w = 0;
                                    gen_failed = 1;
                                } else {
                                    w = pitch_seg_trial_channel(
                                        sx, n, sdepth, waste,
                                        entry, w_max, adapt_chan,
                                        &delta, &trial_lb,
                                        ce != NULL &&
                                                ce->clo != 0
                                            ? ce->clo
                                            : park_lo,
                                        ce != NULL &&
                                                ce->clo != 0
                                            ? ce->chi
                                            : park_hi,
                                        ce != NULL &&
                                                ce->clo != 0
                                            ? ce->cdelta_lo
                                            : park_dlo,
                                        ce != NULL &&
                                                ce->clo != 0
                                            ? ce->cdelta_hi
                                            : park_dhi,
                                        &trial_lo, &trial_hi,
                                        &trial_dlo,
                                        &trial_dhi,
                                        coupling >= 12 || v098_pitchfast(),
                                        pass20 ? 7 : 4,
                                        !pass20 &&
                                            allow_level >= 18 &&
                                            v094_seg14park,
                                        &trial_lo7,
                                        &trial_hi7,
                                        &trial_dlo7,
                                        &trial_dhi7);
                                    if (w == 0 && trial_lb == 0)
                                        gen_failed = 1;
                                    if (trial_lo7 != 0) {
                                        int slot = -1, ei14;
                                        for (ei14 = 0;
                                             ei14 < nseg14_iv;
                                             ei14++)
                                            if (seg14_iv[ei14]
                                                        .data_id ==
                                                    data_id &&
                                                seg14_iv[ei14]
                                                        .ci ==
                                                    ci) {
                                                slot = ei14;
                                                break;
                                            }
                                        if (slot < 0 &&
                                            nseg14_iv < 64) {
                                            slot =
                                                nseg14_iv++;
                                            seg14_iv[slot]
                                                .lo = 0;
                                            seg14_iv[slot]
                                                .hi =
                                                (size_t)-1 / 4;
                                        }
                                        if (slot >= 0 &&
                                            (seg14_iv[slot]
                                                     .lo == 0 ||
                                             trial_hi7 <
                                                 seg14_iv[slot]
                                                     .hi ||
                                             (trial_hi7 ==
                                                  seg14_iv[slot]
                                                      .hi &&
                                              trial_lo7 >
                                                  seg14_iv[slot]
                                                      .lo))) {
                                            seg14_iv[slot]
                                                .data_id =
                                                data_id;
                                            seg14_iv[slot].ci =
                                                ci;
                                            seg14_iv[slot].lo =
                                                trial_lo7;
                                            seg14_iv[slot].hi =
                                                trial_hi7;
                                            seg14_iv[slot]
                                                .dlo =
                                                trial_dlo7;
                                            seg14_iv[slot]
                                                .dhi =
                                                trial_dhi7;
                                        }
                                    }
                                }
                            } else if (trial_mode == 11) {
                                w = encode_channel_seg_adaptive(
                                    sx, n, sdepth, entry,
                                    pass20 ? 7 : 4, waste,
                                    adapt_chan,
                                    w_max + 4, w_max, &delta);
                            } else {
                                w = encode_channel_seg_rice(
                                    sx, n, sdepth, entry,
                                    waste, adapt_chan,
                                    w_max + 4, w_max);
                                delta = 0;
                            }
                        }
                    } else if (trial_mode >= 12 &&
                               trial_mode < 16 && ci != 0 &&
                               ci != 2) {
                        /* Pitch trials only the best
                         * standard candidate and the first
                         * extra: measured to keep nearly
                         * all of the gain at much lower
                         * encode cost than the full pool. */
                        w = 0;
                        gen_failed = 1;
                    } else if (trial_mode >= 12) {
                        /* Pitch trials. Modes 12/13: 4096
                         * segments, lag <= 1024, candidates
                         * 0 and 2. Mode 16 (payload v15,
                         * level 14): 3-tap pitch over the full
                         * candidate pool, variant 0 =
                         * 2048-sample segments lag <= 1024,
                         * variant 1 = 4096-sample segments
                         * lag <= 2048, variant byte in the
                         * substream. Lags are searched on
                         * the first trialled candidate's
                         * residuals and reused for the rest
                         * (per variant), cached across
                         * couplings per stream+candidate. */
                        /* Variants are chosen per channel
                         * substream (the variant byte is in
                         * the substream), so both variants
                         * are trialled for this candidate
                         * and the smaller substream kept;
                         * mixing variants across channels
                         * measured materially better than
                         * one variant per frame. */
                        {
                        uint8_t *tmp16 = trial_mode >= 16
                            ? (uint8_t *)malloc(w_max + 8)
                            : NULL;
                        size_t best16_w = 0;
                        int best16_delta = 0, v16, variant16;
                        int nv16 = trial_mode >= 16 ? (tmp16 ? 2 : 0) : 1;
                        /* Plain stream id for the pitch
                         * caches (lag, prep, result): the
                         * weighted base channel is the
                         * plain L/R stream, so it shares
                         * them (v0.76; the adaptive cache
                         * above keeps ids 5/7 for modes
                         * 12/13, whose candidate-0 skip in
                         * repeated plain couplings is what
                         * the separate ids protected --
                         * the result cache's lag-source
                         * key protects it here instead).
                         * Mono uses slot 9, as the prep
                         * slots do. */
                        int pitch_id = ch_count == 2
                                           ? stereo_data_id(
                                                 coupling, c)
                                       : ch_count == 1 ? 9
                                                       : -1;
                        int pcache_use =
                            pcache != NULL && pitch_id >= 0 &&
                            n >= 2048 && n <= 262144 &&
                            cand[ci]->type != 5 &&
                            (size_t)cand[ci]->order < n;
                        int pcache_lookup =
                            trial_mode >= 16 || coupling >= 4;
                        w = 0;
                        for (v16 = 0; v16 < nv16; v16++) {
                        size_t w_max_v = w_max;
                        size_t variant_lb = 0;
                        int cache_done = 0;
                        variant16 = trial_mode >= 16 ? v16 : -1;
                        if (best16_w != 0 &&
                            best16_w - 1 < w_max_v)
                            w_max_v = best16_w - 1;
                        if (w_max_v < 8)
                            continue;
                        int *lags_ptr = variant16 >= 0
                                            ? pitch_lags16[variant16]
                                            : pitch_lags;
                        int *lags_done_ptr =
                            variant16 >= 0
                                ? &pitch_lags16_done[variant16]
                                : &pitch_lags_done;
                        size_t lags_bytes =
                            variant16 >= 0
                                ? sizeof(pitch_lags16[0])
                                : sizeof(pitch_lags);
                        int lags_were_done = *lags_done_ptr;
                        const adapt_cand *lag_src =
                            lags_were_done
                                ? (variant16 >= 0
                                       ? lag_src16[variant16]
                                       : lag_src_pitch)
                                : cand[ci];
                        trial_lag_alt = !lags_were_done;
                        if (pcache_use && pcache_lookup &&
                            lag_src != NULL) {
                            pitch_cache_entry *pce =
                                pitch_cache_find(
                                    pcache, &npcache,
                                    pitch_id, acache_mode,
                                    variant16, cand[ci],
                                    lag_src, 0);
                            if (pce != NULL &&
                                (pce->w != 0 ||
                                 w_max_v <= pce->lb)) {
                                int establish = 1;
                                if (!lags_were_done) {
                                    /* Establish the lags
                                     * from the lag cache
                                     * before skipping, so
                                     * later candidates
                                     * reuse the same lags
                                     * the uncached first
                                     * trial would have
                                     * searched. Without a
                                     * lag-cache hit under
                                     * this candidate the
                                     * trial runs normally
                                     * (and searches). */
                                    const adapt_cand *key =
                                        ch_count == 2
                                            ? (variant16 >= 0
                                                   ? &pitch_lag_key16
                                                         [variant16]
                                                         [pitch_id]
                                                   : &pitch_lag_key
                                                         [pitch_id])
                                        : ch_count == 1
                                            ? (variant16 >= 0
                                                   ? &mono_pitch_key16
                                                         [variant16]
                                                   : &mono_pitch_key)
                                            : NULL;
                                    int cached =
                                        ch_count == 2
                                            ? (variant16 >= 0
                                                   ? pitch_lag_cached16
                                                         [variant16]
                                                         [pitch_id]
                                                   : pitch_lag_cached
                                                         [pitch_id])
                                        : ch_count == 1
                                            ? (variant16 >= 0
                                                   ? mono_pitch_cached16
                                                         [variant16]
                                                   : mono_pitch_cached)
                                            : 0;
                                    establish = 0;
                                    if (cached && key != NULL &&
                                        adapt_cand_eq(
                                            key, cand[ci])) {
                                        memcpy(
                                            lags_ptr,
                                            ch_count == 2
                                                ? (variant16 >= 0
                                                       ? pitch_lag_cache16
                                                             [variant16]
                                                             [pitch_id]
                                                       : pitch_lag_cache
                                                             [pitch_id])
                                                : (variant16 >= 0
                                                       ? mono_pitch_lags16
                                                             [variant16]
                                                       : mono_pitch_lags),
                                            lags_bytes);
                                        *lags_done_ptr = 1;
                                        lags_were_done = 1;
                                        if (variant16 >= 0)
                                            lag_src16
                                                [variant16] =
                                                cand[ci];
                                        else
                                            lag_src_pitch =
                                                cand[ci];
                                        establish = 1;
                                    }
                                }
                                if (establish) {
                                    cache_done = 1;
                                    if (pce->w != 0 &&
                                        pce->w <= w_max_v) {
                                        memcpy(adapt_chan,
                                               pce->bytes,
                                               pce->w);
                                        w = pce->w;
                                        delta = pce->delta;
                                    } else {
                                        w = 0;
                                        variant_lb =
                                            pce->w != 0
                                                ? pce->w - 1
                                                : pce->lb;
                                    }
                                }
                            }
                        }
                        if (!cache_done) {
                        if (!*lags_done_ptr) {
                            const adapt_cand *key =
                                ch_count == 2
                                    ? (variant16 >= 0
                                           ? &pitch_lag_key16
                                                 [variant16]
                                                 [pitch_id]
                                           : &pitch_lag_key
                                                 [pitch_id])
                                : ch_count == 1
                                    ? (variant16 >= 0
                                           ? &mono_pitch_key16
                                                 [variant16]
                                           : &mono_pitch_key)
                                    : NULL;
                            int cached =
                                ch_count == 2
                                    ? (variant16 >= 0
                                           ? pitch_lag_cached16
                                                 [variant16]
                                                 [pitch_id]
                                           : pitch_lag_cached
                                                 [pitch_id])
                                : ch_count == 1
                                    ? (variant16 >= 0
                                           ? mono_pitch_cached16
                                                 [variant16]
                                           : mono_pitch_cached)
                                    : 0;
                            if (cached && key != NULL &&
                                adapt_cand_eq(key,
                                              cand[ci])) {
                                memcpy(lags_ptr,
                                       ch_count == 2
                                           ? (variant16 >= 0
                                                  ? pitch_lag_cache16
                                                        [variant16]
                                                        [pitch_id]
                                                  : pitch_lag_cache
                                                        [pitch_id])
                                           : (variant16 >= 0
                                                  ? mono_pitch_lags16
                                                        [variant16]
                                                  : mono_pitch_lags),
                                       lags_bytes);
                                *lags_done_ptr = 1;
                                lags_were_done = 1;
                                if (variant16 >= 0)
                                    lag_src16[variant16] =
                                        cand[ci];
                                else
                                    lag_src_pitch = cand[ci];
                            }
                        }
                        {
                            pitch_prep *prep = NULL;
                            if (pitch_id >= 0 && n <= 65536) {
                                int role = variant16 >= 0
                                               ? 2 + variant16 * 5 +
                                                     (ci < 4 ? ci : 4)
                                               : ci == 0 ? 0 : 1;
                                if (pitch_preps[pitch_id]
                                               [role] == NULL)
                                    pitch_preps[pitch_id]
                                               [role] =
                                        (pitch_prep *)calloc(
                                            1,
                                            sizeof(pitch_prep));
                                prep =
                                    pitch_preps[pitch_id][role];
                            }
                            w = pitch_trial_channel(
                                adapt_waste > 0
                                    ? adapt_shifted
                                    : work + (size_t)c * n,
                                n, depth - adapt_waste,
                                adapt_waste, cand[ci], w_max_v,
                                adapt_chan, lags_ptr,
                                lags_done_ptr,
                                trial_mode == 13 ||
                                    variant16 >= 0,
                                &delta, prep, &variant_lb,
                                variant16 == 0 ? 2048
                                                : PITCH_SEG,
                                variant16 == 1 ? 2048
                                                : PITCH_LAG_MAX,
                                variant16, &trial_lo,
                                &trial_hi, &trial_dlo,
                                &trial_dhi, coupling >= 12 || v098_pitchfast(),
                                pass20 ? 7 : 4);
                        }
                        if (*lags_done_ptr &&
                            (variant16 >= 0
                                 ? lag_src16[variant16]
                                 : lag_src_pitch) == NULL) {
                            if (variant16 >= 0)
                                lag_src16[variant16] =
                                    cand[ci];
                            else
                                lag_src_pitch = cand[ci];
                        }
                        if (!lags_were_done &&
                            *lags_done_ptr &&
                            ch_count <= 2) {
                            if (ch_count == 2) {
                                if (variant16 >= 0) {
                                    memcpy(pitch_lag_cache16
                                               [variant16]
                                               [pitch_id],
                                           lags_ptr, lags_bytes);
                                    pitch_lag_key16[variant16]
                                                   [pitch_id] =
                                        *cand[ci];
                                    pitch_lag_cached16
                                        [variant16][pitch_id] = 1;
                                } else {
                                    memcpy(pitch_lag_cache
                                               [pitch_id],
                                           lags_ptr, lags_bytes);
                                    pitch_lag_key[pitch_id] =
                                        *cand[ci];
                                    pitch_lag_cached[pitch_id] =
                                        1;
                                }
                            } else if (variant16 >= 0) {
                                memcpy(mono_pitch_lags16
                                           [variant16],
                                       lags_ptr, lags_bytes);
                                mono_pitch_key16[variant16] =
                                    *cand[ci];
                                mono_pitch_cached16[variant16] =
                                    1;
                            } else {
                                memcpy(mono_pitch_lags,
                                       lags_ptr, lags_bytes);
                                mono_pitch_key = *cand[ci];
                                mono_pitch_cached = 1;
                            }
                        }
                        if (pcache_use && lag_src != NULL) {
                            pitch_cache_entry *pce =
                                pitch_cache_find(
                                    pcache, &npcache,
                                    pitch_id, acache_mode,
                                    variant16, cand[ci],
                                    lag_src, 1);
                            if (pce != NULL) {
                                if (w != 0 &&
                                    pce->w == 0) {
                                    pce->bytes =
                                        (uint8_t *)malloc(w);
                                    if (pce->bytes != NULL) {
                                        memcpy(pce->bytes,
                                               adapt_chan, w);
                                        pce->w = w;
                                        pce->delta = delta;
                                    } else if (w - 1 >
                                               pce->lb) {
                                        pce->lb = w - 1;
                                    }
                                } else if (w == 0) {
                                    if (variant_lb > pce->lb)
                                        pce->lb = variant_lb;
                                    if (trial_lo != 0 &&
                                        pce->clo == 0) {
                                        pce->clo = trial_lo;
                                        pce->chi = trial_hi;
                                        pce->cdlo = trial_dlo;
                                        pce->cdhi = trial_dhi;
                                    }
                                }
                            }
                        }
                        }
                        trial_lb = variant_lb;
                        /* Cache the proven lower bound
                         * only for candidates after the
                         * first: candidate 0's trial also
                         * sets the pitch lags the rest
                         * reuse, so skipping a repeated
                         * candidate-0 trial on a cached
                         * bound would change which
                         * residuals the lags come from and
                         * could change the payload.
                         * (Mode 14 variants above have no
                         * such shared state and cache
                         * their bound for every variant.) */
                        if (w == 0 &&
                            (trial_lb == 0 || ci == 0))
                            gen_failed = 1;
                        if (w != 0 &&
                            (best16_w == 0 || w < best16_w)) {
                            if (tmp16 != NULL)
                                memcpy(tmp16, adapt_chan, w);
                            best16_w = w;
                            best16_delta = delta;
                        }
                        }
                        if (best16_w != 0 && tmp16 != NULL)
                            memcpy(adapt_chan, tmp16,
                                   best16_w);
                        w = best16_w;
                        delta = best16_delta;
                        if (trial_mode >= 16)
                            gen_failed = w == 0;
                        free(tmp16);
                        }
                    } else if (trial_mode >= 7) {
                        /* Wasted-bits adaptive: one prefix
                         * byte with the channel waste, then
                         * the mode 5 adaptive substream of
                         * the shifted samples at depth -
                         * waste (waste 0: plain mode 5
                         * substream). The prefix consumes
                         * one byte of the win bound and of
                         * the write-through cap; delta keeps
                         * its meaning for the whole
                         * substream. */
                        adapt_chan[0] = (uint8_t)adapt_waste;
                        w = encode_channel_adaptive(
                            adapt_waste > 0
                                ? adapt_shifted
                                : work + (size_t)c * n,
                            n, depth - adapt_waste,
                            cand[ci], adapt_chan + 1,
                            w_max + 3,
                            pass20
                                ? (trial_mode == 7 ||
                                           trial_mode == 9
                                       ? 6
                                       : 7)
                            : trial_mode == 7 ||
                                    trial_mode == 9
                                ? 5
                                : 4,
                            w_max - 1,
                            NULL, NULL, NULL, NULL, &delta);
                        if (w != 0)
                            w += 1;
                    } else {
                        w = encode_channel_adaptive(
                            work + (size_t)c * n, n, depth,
                            cand[ci], adapt_chan, w_max + 4,
                            pass20 ? (trial_mode == 5 ? 6 : 7)
                                   : trial_mode,
                            w_max, resid, rdone,
                            resid4, r4done, &delta);
                    }
                    if (acache != NULL && data_id >= 0 &&
                        trial_mode < 16) {
                        if (ce == NULL &&
                            nacache < adapt_cache_cap()) {
                            ce = &acache[nacache++];
                            ce->data_id = data_id;
                            ce->mode = acache_mode;
                            ce->variant = variant;
                            ce->type = cand[ci]->type;
                            ce->order = cand[ci]->order;
                            ce->shift = cand[ci]->shift;
                            memcpy(ce->coef, cand[ci]->coef,
                                   sizeof(ce->coef));
                            ce->w = 0;
                            ce->delta = 0;
                            ce->lb = 0;
                            ce->lb_alt = 0;
                            ce->clo = ce->chi = 0;
                            ce->cdelta_lo = ce->cdelta_hi = 0;
                            ce->bytes = NULL;
                        }
                        if (ce != NULL) {
                            if (w != 0) {
                                if (ce->w == 0) {
                                    ce->bytes = (uint8_t *)malloc(w);
                                    if (ce->bytes != NULL) {
                                        memcpy(ce->bytes,
                                               adapt_chan, w);
                                        ce->w = w;
                                        ce->delta = delta;
                                    }
                                }
                            } else if (!gen_failed) {
                                /* Aborted trial: the true
                                 * length exceeds w_max, or
                                 * the stronger bound the
                                 * pitch trials prove
                                 * (SIZE_MAX when the trial
                                 * deterministically never
                                 * emits for this stream). */
                                size_t lb = trial_lb != 0
                                                ? trial_lb
                                                : w_max;
                                size_t *lbp =
                                    trial_mode >= 12 &&
                                            ci > 0 &&
                                            trial_lag_alt
                                        ? &ce->lb_alt
                                        : &ce->lb;
                                if (lb > *lbp)
                                    *lbp = lb;
                                /* Mode 14: cache the proven
                                 * interval with the bound
                                 * (v0.82). Only mode 14
                                 * sets trial_lo here; its
                                 * interval is lag-state
                                 * free, unlike modes
                                 * 12/13/16 above. */
                                if (trial_mode == 14 &&
                                    trial_lo != 0 &&
                                    (ce->clo == 0 ||
                                     (ce->chi >= (size_t)-1 / 8 &&
                                      trial_lo > ce->clo))) {
                                    ce->clo = trial_lo;
                                    ce->chi = trial_hi;
                                    ce->cdelta_lo = trial_dlo;
                                    ce->cdelta_hi = trial_dhi;
                                }
                            }
                        }
                    }
                have_w:
                    /* v0.51's write-through cap rejection
                     * (see encode_channel_adaptive). */
                    if (w != 0 && tpos + w + (size_t)delta >
                                      trial_cap)
                        w = 0;
                    if (w != 0 && (best_w == 0 || w < best_w)) {
                        memcpy(adapt_trial + tpos, adapt_chan, w);
                        best_w = w;
                    }
                }
                free(seg_shifted);
                free(adapt_shifted);
                if (best_w == 0)
                    ok = 0;
                else
                    tpos += best_w;
            }
            if (ok && tpos < trial_cap &&
                (adapt_total == 0 || tpos < adapt_total)) {
                memcpy(adapt_best, adapt_trial, tpos);
                adapt_total = tpos;
            }
        }
        }
    }
    if (!have_best ||
        (best_total > out_cap && adapt_total == 0))
        goto fail;
    if (adapt_total != 0 && adapt_total < best_total) {
        memcpy(out, adapt_best, adapt_total);
        free(chan);
        free(wa_side15);
        free(work);
        free(costs);
        free(best_choices);
        free(ws.xw);
        free(ws.win);
        free(adapt_best);
        free(adapt_trial);
        free(adapt_chan);
        free_seg_caches(seg_cache);
        free_pitch_preps(pitch_preps);
        free_pitch_cache(pcache, npcache);
        free_seg_win_cache(&seg_wins);
        free_encode_caches(acache, nacache, resid_cache,
                           nresid_slots, resid4_cache);
        free(resid_done);
        free(resid4_done);
        free(resid_key);
        return adapt_total;
    }
    if (ch_count == 2) {
        apply_coupling(chan, work, n, best_coupling, 32, 0,
                       0, NULL);
    } else {
        memcpy(work, chan, (size_t)ch_count * n * sizeof(int32_t));
    }
    /* Payload v1 header when representable (coupling 0/1,
     * entropy 0), else v2: bits 0..1 coupling, 2..3
     * partition order, 4..5 entropy mode, bit 6 reserved
     * zero, bit 7 set (a v1 decoder rejects it as reserved). */
    if (best_coupling <= 1 && best_entropy == 0)
        out[0] = (uint8_t)(best_coupling | (best_p << 1));
    else
        out[0] = (uint8_t)(best_coupling | (best_p << 2) |
                           (best_entropy << 4) | 0x80u);
    pos = 1 + write_uvarint(out + 1, (uint32_t)n);
    {
        int c;
        for (c = 0; c < ch_count; c++) {
            int depth = ai->bits_per_sample +
                        (best_coupling && c == 1 ? 1 : 0);
            size_t w = encode_channel(work + (size_t)c * n, n, depth,
                                      best_p, &best_choices[c],
                                      out + pos, out_cap - pos);
            if (w == 0)
                goto fail;
            pos += w;
        }
    }
    free(chan);
    free(wa_side15);
    free(work);
    free(costs);
    free(best_choices);
    free(ws.xw);
    free(ws.win);
    free(adapt_best);
    free(adapt_trial);
    free(adapt_chan);
    free_seg_caches(seg_cache);
    free_pitch_preps(pitch_preps);
    free_pitch_cache(pcache, npcache);
    free_seg_win_cache(&seg_wins);
    free_encode_caches(acache, nacache, resid_cache,
                       nresid_slots, resid4_cache);
    free(resid_done);
        free(resid4_done);
    free(resid_key);
    return pos;
fail:
    free(chan);
    free(wa_side15);
    free(work);
    free(costs);
    free(best_choices);
    free(ws.xw);
    free(ws.win);
    free(adapt_best);
    free(adapt_trial);
    free(adapt_chan);
    free_seg_caches(seg_cache);
    free_pitch_preps(pitch_preps);
    free_pitch_cache(pcache, npcache);
    free_seg_win_cache(&seg_wins);
    free_encode_caches(acache, nacache, resid_cache,
                       nresid_slots, resid4_cache);
    free(resid_done);
        free(resid4_done);
    free(resid_key);
    return 0;
}

size_t zvx_audio_encode(const uint8_t *pcm, size_t pcm_len,
                        const zvx_audio_info *ai, uint8_t *out,
                        size_t out_cap)
{
    return zvx_audio_encode_ex(pcm, pcm_len, ai, out, out_cap, 0);
}

/* Parse payload header; returns header length or 0. */
static size_t parse_header(const uint8_t *data, size_t len,
                           const zvx_audio_info *ai, int *coupling,
                           int *p, int *entropy, int *submode,
                           uint32_t *nsamples)
{
    size_t pos = 1;
    uint32_t v = 0;
    int shift = 0, count = 0;
    if (data == NULL || !audio_params_valid(ai) || len < 2)
        return 0;
    *submode = 0;
    if (data[0] & 0x80u) {
        /* Payload v2: bits 0..1 coupling, 2..3 partition
         * order, 4..5 entropy mode, bit 6 reserved zero.
         * Payload v3 sets bit 6 (a v2 decoder rejects it
         * as reserved) and requires entropy mode 2
         * (adaptive arithmetic) with partition order 0;
         * payload v4 is the same with entropy mode 3
         * (refined contexts), which a v3 decoder rejects
         * because it requires mode 2 there. */
        *coupling = data[0] & 3u;
        *p = (data[0] >> 2) & 3u;
        *entropy = (data[0] >> 4) & 3u;
        if (data[0] & 0x40u) {
            /* Payload v5/v6/v7 (entropy mode 4/5/6):
             * partition-order field 1/2/3, entropy
             * field 3. */
            if ((*p == 1 || *p == 2 || *p == 3) &&
                *entropy == 3) {
                *entropy = 3 + *p;
                *p = 0;
            } else if (*p == 0 && *entropy == 1) {
                /* Payload v8 (entropy mode 7, wasted-bits
                 * adaptive, below); a v7 decoder rejects it
                 * because with bit 6 set it requires
                 * entropy field 2 or 3 at p field 0. */
                *entropy = 7;
            } else if (*p == 0 && *entropy == 0) {
                /* Payload v9 (entropy mode 8, wasted-bits
                 * adaptive with mode 4 contexts, below); a
                 * v8 decoder rejects it because with bit 6
                 * set at p field 0 it requires entropy
                 * field 1, 2 or 3. */
                *entropy = 8;
            } else if (*p == 1 && *entropy == 1) {
                /* Payload v10 (entropy mode 9, wasted-bits
                 * adaptive with mode 5 contexts and
                 * shifted-stream standard candidates,
                 * below); a v9 decoder rejects it because
                 * at p field 1 it requires entropy field
                 * 3. */
                *entropy = 9;
                *p = 0;
            } else if (*p == 1 && *entropy == 0) {
                /* Payload v10 (entropy mode 10, as mode 9
                 * with mode 4 contexts); rejected by a v9
                 * decoder the same way. */
                *entropy = 10;
                *p = 0;
            } else if (*p == 2 && *entropy == 2) {
                /* Payload v11 (entropy mode 11,
                 * segmented-adaptive, below); a v10
                 * decoder rejects it because at p field 2
                 * it requires entropy field 3. */
                *entropy = 11;
                *p = 0;
            } else if (*p == 3 && *entropy == 2) {
                /* Payload v12 (entropy mode 12,
                 * pitch-adaptive, below); a v11 decoder
                 * rejects it because at p field 3 it
                 * requires entropy field 3. */
                *entropy = 12;
                *p = 0;
            } else if (*p == 3 && *entropy == 1) {
                /* Payload v13 (entropy mode 13, 3-tap
                 * pitch-adaptive, below); a v12 decoder
                 * rejects it because at p field 3 it
                 * requires entropy field 2 or 3. */
                *entropy = 13;
                *p = 0;
            } else if (*p == 2 && *entropy == 0) {
                *entropy = 14;
                *p = 0;
            } else if (*p == 2 && *entropy == 1) {
                /* Payload v17 (entropy mode 18, FIR
                 * weighted coupling) reuses this field
                 * combination with nonzero coupling bits
                 * (1/2 = form 0/1; 3 reserved): the
                 * (p, entropy) combinations were exhausted
                 * at payload v16, and a v16 decoder rejects
                 * mode 15 with nonzero coupling bits, so
                 * the escape is unambiguous. */
                if (*coupling == 3)
                    return 0;
                *entropy = *coupling ? 18 : 15;
                *p = 0;
            } else if (*p == 3 && *entropy == 0) {
                /* Payload v15 (entropy mode 16, pitch
                 * variants); a v14 decoder rejects it
                 * because at p field 3 it requires
                 * entropy field 1, 2 or 3. */
                *entropy = 16;
                *p = 0;
            } else if (*p == 1 && *entropy == 2) {
                /* Payload v16 (entropy mode 17, fine-gain
                 * weighted coupling); a v15 decoder
                 * rejects it because at p field 1 it
                 * requires entropy field 0, 1 or 3. This
                 * was the last free (p, entropy) field
                 * combination. Payload v18 (entropy mode
                 * 19, segmented FIR weighted coupling)
                 * reuses this combination with nonzero
                 * coupling bits (1/2 = form 0/1; 3
                 * reserved), as mode 18 reused the mode
                 * 15 combination; a v17 decoder rejects
                 * mode 17 with nonzero coupling bits, so
                 * the escape is unambiguous. */
                if (*coupling == 3)
                    return 0;
                *entropy = *coupling ? 19 : 17;
                *p = 0;
            } else if ((*entropy != 2 && *entropy != 3) ||
                       *p != 0) {
                return 0;
            }
        } else {
            if (*entropy > 1)
                return 0;
            if (*entropy == 1 && *p != 0)
                return 0; /* context Rice: no partitions */
        }
    } else if ((data[0] & 0xc0u) == 0x40u) {
        /* Payload v19 extended header (entropy mode 20):
         * byte 0 is 0x40 | coupling (bits 2..5 reserved
         * zero), byte 1 the entropy mode (20), byte 2 the
         * sub-mode whose substream format is used with
         * pc-to-11 contexts. Every earlier decoder
         * rejects byte 0 (bit 7 clear with reserved bits
         * 3..6 set), so the escape is unambiguous; the
         * (p, entropy, coupling) combinations and both
         * weighted-coupling coupling-bit escapes were
         * exhausted at payload v18. Sub-modes 4/5/8/11/
         * 12/13/14/16 take coupling bits 0..3 as the
         * plain coupling; 15/17 (weighted) require
         * coupling bits 0; 18/19 (FIR weighted) take
         * coupling bits 1/2 as the form, as modes 18/19. */
        if (data[0] & 0x3cu)
            return 0;
        if (len < 4 || data[1] != 20)
            return 0;
        *coupling = data[0] & 3u;
        *p = 0;
        *entropy = 20;
        *submode = data[2];
        pos = 3;
        if (*submode == 15 || *submode == 17) {
            if (*coupling != 0 || ai->channels != 2)
                return 0;
        } else if (*submode == 18 || *submode == 19) {
            if ((*coupling != 1 && *coupling != 2) ||
                ai->channels != 2)
                return 0;
        } else if (*submode != 4 && *submode != 5 &&
                   *submode != 8 && *submode != 11 &&
                   *submode != 12 && *submode != 13 &&
                   *submode != 14 && *submode != 16) {
            return 0;
        }
    } else {
        if (data[0] & 0xf8u)
            return 0;
        *coupling = data[0] & 1u;
        *p = (data[0] >> 1) & 3u;
        *entropy = 0;
    }
    if (*coupling && ai->channels != 2)
        return 0;
    for (;;) {
        uint8_t b;
        if (pos >= len || count == 5)
            return 0;
        b = data[pos++];
        count++;
        if (count == 5 && (b & 0x7fu) > 0x0fu)
            return 0;
        v |= (uint32_t)(b & 0x7fu) << shift;
        if ((b & 0x80u) == 0) {
            if (count > 1 && (b & 0x7fu) == 0)
                return 0; /* non-canonical */
            break;
        }
        shift += 7;
    }
    if (v == 0 || v > AUDIO_MAX_NSAMPLES)
        return 0;
    *nsamples = v;
    return pos;
}

size_t zvx_audio_decoded_size(const uint8_t *data, size_t len,
                              const zvx_audio_info *ai)
{
    int coupling, p, entropy, submode;
    uint32_t n;
    if (parse_header(data, len, ai, &coupling, &p, &entropy,
                     &submode, &n) == 0)
        return 0;
    return (size_t)n * (size_t)ai->channels *
           (size_t)(ai->bits_per_sample / 8);
}

/* v0.49 decode speed: 64-bit MSB-first bit accumulator.
 * acc holds the next nbits stream bits left-aligned (bits
 * below them are zero); pos is the next byte to load, which
 * may run ahead of the logical stream position into the
 * following channel's bytes. The logical position is
 * recovered exactly at the channel end (br_finish): bits
 * consumed = (pos - start) * 8 - nbits, the channel ends at
 * start + ceil(consumed / 8), and the padding check reads
 * the low bits of that last byte -- the same byte, mask and
 * verdict as the old byte-at-a-time reader. Reads that run
 * past len fail exactly as before (a failed read's partial
 * consumption is unobservable: decode returns -1). */
typedef struct {
    const uint8_t *data;
    size_t len;
    size_t pos;   /* next byte to load */
    size_t start; /* first byte of this channel stream */
    uint64_t acc;
    int nbits;
} bit_reader;

static void br_refill(bit_reader *br)
{
    while (br->nbits <= 56 && br->pos < br->len) {
        br->acc |= (uint64_t)br->data[br->pos++]
                   << (56 - br->nbits);
        br->nbits += 8;
    }
}

/* Read bits (1..32) MSB-first. */
static int br_get(bit_reader *br, int bits, uint64_t *out)
{
    if (br->nbits < bits) {
        br_refill(br);
        if (br->nbits < bits)
            return -1;
    }
    *out = br->acc >> (64 - bits);
    br->acc <<= bits;
    br->nbits -= bits;
    return 0;
}

/* Read a unary quotient: q one-bits then a zero bit.
 * Fails on EOF or q > AUDIO_MAX_QUOTIENT_DEC, as the old
 * bit-at-a-time loop did. */
static int br_unary(bit_reader *br, uint64_t *out)
{
    uint64_t q = 0;
    for (;;) {
        int run;
        if (br->nbits == 0) {
            br_refill(br);
            if (br->nbits == 0)
                return -1;
        }
#if defined(__GNUC__) || defined(__clang__)
        run = br->acc == ~(uint64_t)0
                  ? 64
                  : __builtin_clzll(~br->acc);
#else
        run = 0;
        while (run < br->nbits &&
               (br->acc >> (63 - run)) & 1u)
            run++;
#endif
        if (run < br->nbits) {
            q += (uint64_t)run;
            if (q > AUDIO_MAX_QUOTIENT_DEC)
                return -1;
            br->acc = run + 1 >= 64 ? 0
                                    : br->acc << (run + 1);
            br->nbits -= run + 1;
            *out = q;
            return 0;
        }
        q += (uint64_t)br->nbits;
        if (q > AUDIO_MAX_QUOTIENT_DEC)
            return -1;
        br->acc = 0;
        br->nbits = 0;
    }
}

/* Byte position just past this channel stream, with the
 * zero-padding check; -1 on nonzero padding. */
static int br_finish(bit_reader *br, size_t *pos_out)
{
    size_t consumed = (br->pos - br->start) * 8 -
                      (size_t)br->nbits;
    size_t end = br->start + (consumed + 7) / 8;
    if (consumed % 8 != 0) {
        int pad = 8 - (int)(consumed % 8);
        if ((br->data[end - 1] & ((1u << pad) - 1u)) != 0)
            return -1;
    }
    *pos_out = end;
    return 0;
}

static int32_t sign_extend(uint64_t v, int depth)
{
    uint64_t sign = 1ull << (depth - 1);
    if (v & sign)
        return (int32_t)((int64_t)v - (int64_t)(1ull << depth));
    return (int32_t)v;
}

int zvx_audio_decode(const uint8_t *data, size_t len,
                     const zvx_audio_info *ai, uint8_t *pcm,
                     size_t pcm_cap)
{
    int coupling, p, entropy, submode, ctx20 = 0, c;
    uint32_t n32;
    size_t pos, n, i;
    int32_t *chan = NULL;
    int *pitch_lag = NULL, *pitch_gain = NULL;
    adapt_cand *seg14_cands = NULL;
    int weighted_form = -1, weighted_a = 32, weighted_b = 0;
    int weighted_c = 0;
    int *weighted_seg = NULL; /* mode 19 taps, 3 per segment */
    int weighted_shift = 5;
    int pitch_seg_shift = 12;
    int rc = -1;

    pos = parse_header(data, len, ai, &coupling, &p, &entropy,
                       &submode, &n32);
    if (pos == 0 || pcm == NULL)
        return -1;
    if (entropy == 20) {
        /* Mode 20: sub-mode format, pc-to-11 contexts
         * (context mode 6 for the mode 5 layout, 7 for
         * mode 4; the weighted inner byte likewise). */
        ctx20 = 1;
        entropy = submode;
    }
    if (entropy == 15 || entropy == 17 || entropy == 18 ||
        entropy == 19) {
        /* Weighted coupling: form/gain + inner entropy
         * mode byte, then the inner mode's channel
         * substreams on (base, side) at depth/depth+1.
         * Mode 15 packs form and a/32 gain into one byte;
         * mode 17 is a form byte (0/1), an i16 LE gain
         * a/128 in -256..255, then the inner byte. */
        int inner;
        if (ai->channels != 2 ||
            (entropy >= 18 ? (coupling != 1 && coupling != 2)
                           : coupling != 0))
            return -1;
        if (entropy == 19) {
            /* Mode 19: form in the coupling bits (1/2),
             * i16 LE gains a, b, c per 4096-sample
             * segment, inner mode byte. The segment
             * count is derived from nsamples; the header
             * length check bounds the allocation. */
            size_t nseg = ((size_t)n32 + 4095) / 4096, sg;
            int ti;
            if (nseg > (len - pos) / 6 ||
                len - pos < 6 * nseg + 1)
                return -1;
            weighted_seg =
                (int *)malloc(3 * nseg * sizeof(int));
            if (weighted_seg == NULL)
                return -1;
            weighted_form = coupling - 1;
            for (sg = 0; sg < nseg; sg++)
                for (ti = 0; ti < 3; ti++) {
                    int g = (int)(int16_t)(
                        (uint16_t)data[pos] |
                        ((uint16_t)data[pos + 1] << 8));
                    pos += 2;
                    if (g < -512 || g > 511) {
                        free(weighted_seg);
                        return -1;
                    }
                    weighted_seg[sg * 3 + ti] = g;
                }
            weighted_shift = 7;
            inner = data[pos];
            pos += 1;
        } else if (entropy == 18) {
            /* Mode 18: form in the coupling bits (1/2),
             * i16 LE gains a, b, c, inner mode byte. */
            if (len - pos < 7)
                return -1;
            weighted_form = coupling - 1;
            weighted_a = (int)(int16_t)((uint16_t)data[pos] |
                                        ((uint16_t)data[pos + 1]
                                         << 8));
            weighted_b = (int)(int16_t)(
                (uint16_t)data[pos + 2] |
                ((uint16_t)data[pos + 3] << 8));
            weighted_c = (int)(int16_t)(
                (uint16_t)data[pos + 4] |
                ((uint16_t)data[pos + 5] << 8));
            if (weighted_a < -512 || weighted_a > 511 ||
                weighted_b < -512 || weighted_b > 511 ||
                weighted_c < -512 || weighted_c > 511)
                return -1;
            weighted_shift = 7;
            inner = data[pos + 6];
            pos += 7;
        } else if (entropy == 17) {
            if (len - pos < 4 || data[pos] > 1)
                return -1;
            weighted_form = data[pos];
            weighted_a = (int)(int16_t)((uint16_t)data[pos + 1] |
                                        ((uint16_t)data[pos + 2]
                                         << 8));
            if (weighted_a < -256 || weighted_a > 255)
                return -1;
            weighted_shift = 7;
            inner = data[pos + 3];
            pos += 4;
        } else {
            if (len - pos < 2)
                return -1;
            weighted_form = data[pos] >> 7;
            weighted_a = (data[pos] & 0x7fu) - 64;
            inner = data[pos + 1];
            pos += 2;
        }
        if (inner != 4 && inner != 5 && inner != 8 &&
            inner != 11 && inner != 12 && inner != 13 &&
            inner != 14 && inner != 16) {
            free(weighted_seg);
            return -1;
        }
        entropy = inner;
        coupling = 2; /* side channel depth + 1 */
    }
    n = n32;
    if (pcm_cap != n * (size_t)ai->channels *
                       (size_t)(ai->bits_per_sample / 8)) {
        free(weighted_seg);
        return -1;
    }
    chan = (int32_t *)malloc((size_t)ai->channels * n *
                             sizeof(int32_t));
    if (chan == NULL) {
        free(weighted_seg);
        return -1;
    }
    for (c = 0; c < ai->channels; c++) {
        int depth = ai->bits_per_sample + (coupling && c == 1);
        int32_t *x = chan + (size_t)c * n;
        int type, order = 0, k = 0, part, npart = 1 << p;
        int shift = AUDIO_LPC_SHIFT;
        int part_k[8] = { 0 };
        int ctx_k[4] = { 0 };
        int16_t coef[AUDIO_MAX_ORDER4] = { 0 };
        bit_reader br;
        int32_t lo = -(1 << (depth - 1));
        int32_t hi = (1 << (depth - 1)) - 1;
        int waste7 = 0;
        free(pitch_lag);
        free(pitch_gain);
        free(seg14_cands);
        pitch_lag = NULL;
        pitch_gain = NULL;
        seg14_cands = NULL;
        if (entropy == 12 || entropy == 13 ||
            entropy == 16) {
            /* Pitch-adaptive: waste byte, per-4096-sample
             * segment lag uvarint (0 = no pitch, else
             * 1..4096) plus i8 gain (-31..31, nonzero)
             * when lag > 0, then a mode 4 adaptive
             * substream of the pitch-filtered residuals
             * on x >> waste at depth - waste. Mode 16
             * adds a variant byte after the waste byte:
             * 0 = 2048-sample segments, lag <= 1024;
             * 1 = 4096-sample segments, lag <= 2048;
             * segment headers are the mode 13 form. */
            size_t seg_len = PITCH_SEG, nseg, si2;
            int lag_max = PITCH_SEG;
            pitch_seg_shift = 12;
            if (pos >= len)
                goto done;
            waste7 = data[pos++];
            if (waste7 >= depth)
                goto done;
            if (entropy == 16) {
                int variant;
                if (pos >= len)
                    goto done;
                variant = data[pos++];
                if (variant > 1)
                    goto done;
                seg_len = variant ? 4096 : 2048;
                lag_max = variant ? 2048 : 1024;
                pitch_seg_shift = variant ? 12 : 11;
            }
            nseg = (n + seg_len - 1) / seg_len;
            depth -= waste7;
            lo = -(1 << (depth - 1));
            hi = (1 << (depth - 1)) - 1;
            if (nseg > len - pos)
                goto done;
            pitch_lag = (int *)calloc(nseg, sizeof(int));
            pitch_gain = (int *)calloc(3 * nseg, sizeof(int));
            if (pitch_lag == NULL || pitch_gain == NULL)
                goto done;
            for (si2 = 0; si2 < nseg; si2++) {
                uint32_t lag = 0;
                int ush = 0, ucnt = 0;
                for (;;) {
                    uint8_t b;
                    if (pos >= len || ucnt == 5)
                        goto done;
                    b = data[pos++];
                    ucnt++;
                    if (ucnt == 5 && (b & 0x7fu) > 0x0fu)
                        goto done;
                    lag |= (uint32_t)(b & 0x7fu) << ush;
                    if ((b & 0x80u) == 0) {
                        if (ucnt > 1 && (b & 0x7fu) == 0)
                            goto done;
                        break;
                    }
                    ush += 7;
                }
                if (entropy == 13 || entropy == 16) {
                    /* v = 2*lag + (3-tap flag); lag
                     * 1..4096, 3-tap needs lag >= 2. */
                    int taps3 = (int)(lag & 1u);
                    int ng = taps3 ? 3 : 1, gi, sumabs = 0;
                    lag >>= 1;
                    if (lag > (uint32_t)lag_max ||
                        (taps3 && lag < 2))
                        goto done;
                    pitch_lag[si2] = taps3 ? -(int)lag
                                           : (int)lag;
                    if (lag > 0) {
                        if (len - pos < (size_t)ng)
                            goto done;
                        for (gi = 0; gi < ng; gi++) {
                            int g = (int8_t)data[pos++];
                            if (g < -31 || g > 31)
                                goto done;
                            sumabs += g < 0 ? -g : g;
                            pitch_gain[si2 * 3 +
                                       (taps3 ? gi : 1)] = g;
                        }
                        if (sumabs == 0 || sumabs > 31)
                            goto done;
                    }
                } else {
                    if (lag > PITCH_SEG)
                        goto done;
                    pitch_lag[si2] = (int)lag;
                    if (lag > 0) {
                        int g;
                        if (pos >= len)
                            goto done;
                        g = (int8_t)data[pos++];
                        if (g == 0 || g < -31 || g > 31)
                            goto done;
                        pitch_gain[si2 * 3 + 1] = g;
                    }
                }
            }
        }
        if (entropy == 14) {
            /* Segmented pitch-adaptive: waste byte, one
             * predictor header per 4096-sample segment,
             * per-segment pitch header (mode 13 form),
             * then a mode 4 adaptive substream repeating
             * segment 0's predictor header. */
            size_t nseg = (n + PITCH_SEG - 1) / PITCH_SEG, si2;
            if (pos >= len)
                goto done;
            waste7 = data[pos++];
            if (waste7 >= depth)
                goto done;
            depth -= waste7;
            lo = -(1 << (depth - 1));
            hi = (1 << (depth - 1)) - 1;
            if (nseg > len - pos)
                goto done;
            seg14_cands = (adapt_cand *)calloc(
                nseg, sizeof(adapt_cand));
            pitch_lag = (int *)calloc(nseg, sizeof(int));
            pitch_gain = (int *)calloc(3 * nseg, sizeof(int));
            if (seg14_cands == NULL || pitch_lag == NULL ||
                pitch_gain == NULL)
                goto done;
            for (si2 = 0; si2 < nseg; si2++) {
                adapt_cand *sc = &seg14_cands[si2];
                int j;
                if (pos >= len)
                    goto done;
                sc->type = data[pos] & 7u;
                if ((data[pos] >> 3) != 0)
                    goto done;
                pos++;
                if (sc->type == 5 || sc->type == 7)
                    goto done;
                if (sc->type == 6) {
                    if (len - pos < 2)
                        goto done;
                    sc->order = data[pos] + 1;
                    sc->shift = data[pos + 1];
                    pos += 2;
                    if (sc->order > AUDIO_MAX_ORDER4 ||
                        sc->shift < 8 || sc->shift > 15)
                        goto done;
                } else if (sc->type == 4) {
                    if (pos >= len)
                        goto done;
                    sc->order = (data[pos] & 31u) + 1;
                    sc->shift = 8 + (data[pos] >> 5);
                    pos++;
                    if (sc->order > AUDIO_MAX_ORDER)
                        goto done;
                } else {
                    sc->order = sc->type;
                }
                if (sc->type == 4 || sc->type == 6) {
                    if (len - pos < 2 * (size_t)sc->order)
                        goto done;
                    for (j = 0; j < sc->order; j++) {
                        sc->coef[j] = (int16_t)(
                            (uint16_t)data[pos] |
                            ((uint16_t)data[pos + 1] << 8));
                        pos += 2;
                    }
                }
            }
            if ((size_t)seg14_cands[0].order > n)
                goto done;
            for (si2 = 0; si2 < nseg; si2++) {
                uint32_t lag = 0;
                int ush = 0, ucnt = 0, taps3, ng, gi;
                int sumabs = 0;
                for (;;) {
                    uint8_t b;
                    if (pos >= len || ucnt == 5)
                        goto done;
                    b = data[pos++];
                    ucnt++;
                    if (ucnt == 5 && (b & 0x7fu) > 0x0fu)
                        goto done;
                    lag |= (uint32_t)(b & 0x7fu) << ush;
                    if ((b & 0x80u) == 0) {
                        if (ucnt > 1 && (b & 0x7fu) == 0)
                            goto done;
                        break;
                    }
                    ush += 7;
                }
                taps3 = (int)(lag & 1u);
                ng = taps3 ? 3 : 1;
                lag >>= 1;
                if (lag > PITCH_SEG || (taps3 && lag < 2))
                    goto done;
                pitch_lag[si2] = taps3 ? -(int)lag : (int)lag;
                if (lag > 0) {
                    if (len - pos < (size_t)ng)
                        goto done;
                    for (gi = 0; gi < ng; gi++) {
                        int g = (int8_t)data[pos++];
                        if (g < -31 || g > 31)
                            goto done;
                        sumabs += g < 0 ? -g : g;
                        pitch_gain[si2 * 3 +
                                   (taps3 ? gi : 1)] = g;
                    }
                    if (sumabs == 0 || sumabs > 31)
                        goto done;
                }
            }
        }
        if (entropy >= 7 && entropy <= 10) {
            /* Wasted-bits adaptive: prefix byte with the
             * channel waste, then a mode 5 (modes 7/9) or
             * mode 4 (modes 8/10) adaptive substream of
             * x >> waste at depth - waste. */
            if (pos >= len)
                goto done;
            waste7 = data[pos++];
            if (waste7 >= depth)
                goto done;
            depth -= waste7;
            lo = -(1 << (depth - 1));
            hi = (1 << (depth - 1)) - 1;
        }
        if (pos >= len)
            goto done;
        type = data[pos] & 7u;
        k = data[pos] >> 3;
        pos++;
        if (entropy == 11) {
            /* Segmented-adaptive: type field 7,
             * segment-size code in bits 3..5, bit 6 set
             * for mode 5 contexts (clear: mode 4), bit 7
             * set for the wasted-bits form (waste byte
             * follows); one predictor header per segment
             * (type byte bits 3..7 zero, LPC header as
             * in the adaptive substream), then uvarint
             * arithmetic-stream length, warmup, and the
             * arithmetic stream. */
            size_t seg_len, nseg, si2;
            adapt_cand *seg_cands = NULL;
            bit_reader br2;
            int bad = 0;
            int ctx_mode = ctx20 ? ((k & 8) ? 6 : 7)
                                 : ((k & 8) ? 5 : 4);
            int waste = 0;
            uint32_t alen = 0;
            int ush = 0, ucnt = 0;
            adapt_state st;
            arith_dec ad;
            size_t rn;
            if (type != 7 || (k & 7) > 5)
                goto done;
            if (k & 16) {
                if (pos >= len)
                    goto done;
                waste = data[pos++];
                if (waste < 1 || waste >= depth)
                    goto done;
                depth -= waste;
                lo = -(1 << (depth - 1));
                hi = (1 << (depth - 1)) - 1;
            }
            seg_len = 1024u << (k & 7);
            nseg = (n + seg_len - 1) / seg_len;
            if (nseg > len - pos)
                goto done;
            seg_cands = (adapt_cand *)malloc(
                nseg * sizeof(adapt_cand));
            if (seg_cands == NULL)
                goto done;
            for (si2 = 0; si2 < nseg && !bad; si2++) {
                adapt_cand *sc = &seg_cands[si2];
                int j;
                memset(sc, 0, sizeof(*sc));
                if (pos >= len) {
                    bad = 1;
                    break;
                }
                sc->type = data[pos] & 7u;
                if ((data[pos] >> 3) != 0)
                    bad = 1;
                pos++;
                if (sc->type == 5 || sc->type == 7)
                    bad = 1;
                else if (sc->type == 6) {
                    if (len - pos < 2) {
                        bad = 1;
                        break;
                    }
                    sc->order = data[pos] + 1;
                    sc->shift = data[pos + 1];
                    pos += 2;
                    if (sc->order > AUDIO_MAX_ORDER4 ||
                        sc->shift < 8 || sc->shift > 15)
                        bad = 1;
                } else if (sc->type == 4) {
                    if (pos >= len) {
                        bad = 1;
                        break;
                    }
                    sc->order = (data[pos] & 31u) + 1;
                    sc->shift = 8 + (data[pos] >> 5);
                    pos++;
                    if (sc->order > AUDIO_MAX_ORDER)
                        bad = 1;
                } else {
                    sc->order = sc->type;
                }
                if (!bad && (sc->type == 4 || sc->type == 6)) {
                    if (len - pos < 2 * (size_t)sc->order) {
                        bad = 1;
                        break;
                    }
                    for (j = 0; j < sc->order; j++) {
                        sc->coef[j] = (int16_t)(
                            (uint16_t)data[pos] |
                            ((uint16_t)data[pos + 1] << 8));
                        pos += 2;
                    }
                }
            }
            if (bad || (size_t)seg_cands[0].order > n) {
                free(seg_cands);
                goto done;
            }
            for (;;) {
                uint8_t b;
                if (pos >= len || ucnt == 5) {
                    free(seg_cands);
                    goto done;
                }
                b = data[pos++];
                ucnt++;
                if (ucnt == 5 && (b & 0x7fu) > 0x0fu) {
                    free(seg_cands);
                    goto done;
                }
                alen |= (uint32_t)(b & 0x7fu) << ush;
                if ((b & 0x80u) == 0) {
                    if (ucnt > 1 && (b & 0x7fu) == 0) {
                        free(seg_cands);
                        goto done;
                    }
                    break;
                }
                ush += 7;
            }
            rn = n - (size_t)seg_cands[0].order;
            if (alen == 0 && rn > 0) {
                free(seg_cands);
                goto done;
            }
            if ((uint64_t)alen > (uint64_t)rn * 72u + 64u) {
                free(seg_cands);
                goto done;
            }
            br2.data = data;
            br2.len = len;
            br2.pos = pos;
            br2.start = pos;
            br2.acc = 0;
            br2.nbits = 0;
            for (i = 0; i < (size_t)seg_cands[0].order && !bad;
                 i++) {
                uint64_t v;
                if (br_get(&br2, depth, &v) != 0)
                    bad = 1;
                else
                    x[i] = sign_extend(v, depth);
            }
            if (bad || br_finish(&br2, &pos) != 0 ||
                len - pos < alen) {
                free(seg_cands);
                goto done;
            }
            adapt_init(&st, ctx_mode);
            ad_init(&ad, data + pos, alen);
            if ((ctx_mode == 6
                     ? adapt_dec_seg6(&ad, &st, x, n, seg_len,
                                      seg_cands, lo, hi,
                                      NULL, NULL)
                 : ctx_mode == 7
                     ? adapt_dec_seg7(&ad, &st, x, n, seg_len,
                                      seg_cands, lo, hi,
                                      NULL, NULL)
                 : ctx_mode == 5
                     ? adapt_dec_seg5(&ad, &st, x, n, seg_len,
                                      seg_cands, lo, hi,
                                      NULL, NULL)
                     : adapt_dec_seg4(&ad, &st, x, n, seg_len,
                                      seg_cands, lo, hi,
                                      NULL, NULL)) != 0 ||
                ad.bitpos > (size_t)alen * 8 + 32) {
                free(seg_cands);
                goto done;
            }
            pos += alen;
            if (waste > 0)
                for (i = 0; i < n; i++)
                    x[i] = (int32_t)((uint32_t)x[i] << waste);
            free(seg_cands);
            continue;
        }
        if (entropy == 6) {
            /* Segmented Rice: type field 7, segment-size
             * code in bits 3..7 (seg_len = 1024 << code),
             * one predictor header per segment, then one
             * continuous bitstream (warmup, then each
             * segment's Rice residuals; prediction history
             * runs across segments). */
            size_t seg_len, nseg, si2;
            adapt_cand *seg_cands = NULL;
            int *seg_p = NULL;
            int (*seg_k)[8] = NULL;
            bit_reader br2;
            int bad = 0;
            int waste = 0;
            if (type != 7 || k > 6)
                goto done;
            if (k == 6) {
                /* Wasted-bits form: second byte is
                 * waste-1 in bits 0..4, segment-size
                 * code in bits 5..7; segments code
                 * x >> waste at depth - waste. */
                if (pos >= len)
                    goto done;
                waste = (data[pos] & 31u) + 1;
                k = data[pos] >> 5;
                pos++;
                if (k > 5 || waste >= depth)
                    goto done;
                depth -= waste;
                lo = -(1 << (depth - 1));
                hi = (1 << (depth - 1)) - 1;
            }
            seg_len = 1024u << k;
            nseg = (n + seg_len - 1) / seg_len;
            if (nseg > len - pos)
                goto done;
            seg_cands = (adapt_cand *)malloc(
                nseg * sizeof(adapt_cand));
            seg_p = (int *)malloc(nseg * sizeof(int));
            seg_k = (int (*)[8])malloc(nseg * sizeof(*seg_k));
            if (seg_cands == NULL || seg_p == NULL ||
                seg_k == NULL) {
                free(seg_cands);
                free(seg_p);
                free(seg_k);
                goto done;
            }
            for (si2 = 0; si2 < nseg && !bad; si2++) {
                adapt_cand *sc = &seg_cands[si2];
                int j, pp;
                memset(sc, 0, sizeof(*sc));
                memset(seg_k[si2], 0, sizeof(seg_k[si2]));
                if (pos >= len) {
                    bad = 1;
                    break;
                }
                sc->type = data[pos] & 7u;
                pp = (data[pos] >> 3) & 3u;
                if ((data[pos] >> 5) != 0)
                    bad = 1;
                seg_p[si2] = pp;
                pos++;
                if (sc->type == 5 || sc->type == 7)
                    bad = 1;
                else if (sc->type == 6) {
                    if (len - pos < 2) {
                        bad = 1;
                        break;
                    }
                    sc->order = data[pos] + 1;
                    sc->shift = data[pos + 1];
                    pos += 2;
                    if (sc->order > AUDIO_MAX_ORDER4 ||
                        sc->shift < 8 || sc->shift > 15)
                        bad = 1;
                } else if (sc->type == 4) {
                    if (pos >= len) {
                        bad = 1;
                        break;
                    }
                    sc->order = (data[pos] & 31u) + 1;
                    sc->shift = 8 + (data[pos] >> 5);
                    pos++;
                    if (sc->order > AUDIO_MAX_ORDER)
                        bad = 1;
                } else {
                    sc->order = sc->type;
                }
                if (!bad && (sc->type == 4 || sc->type == 6)) {
                    if (len - pos < 2 * (size_t)sc->order) {
                        bad = 1;
                        break;
                    }
                    for (j = 0; j < sc->order; j++) {
                        sc->coef[j] = (int16_t)(
                            (uint16_t)data[pos] |
                            ((uint16_t)data[pos + 1] << 8));
                        pos += 2;
                    }
                }
                if (bad)
                    break;
                if (pp == 0) {
                    if (pos >= len || data[pos] > 31) {
                        bad = 1;
                        break;
                    }
                    seg_k[si2][0] = data[pos++];
                } else {
                    int npart = 1 << pp;
                    if (len - pos < (size_t)(npart + 1) / 2) {
                        bad = 1;
                        break;
                    }
                    for (j = 0; j < npart; j++) {
                        uint8_t b = data[pos + (size_t)j / 2];
                        seg_k[si2][j] =
                            (j % 2 == 0) ? (b >> 4) : (b & 15u);
                    }
                    pos += (size_t)(npart + 1) / 2;
                }
            }
            if (bad || (size_t)seg_cands[0].order > n) {
                free(seg_cands);
                free(seg_p);
                free(seg_k);
                goto done;
            }
            br2.data = data;
            br2.len = len;
            br2.pos = pos;
            br2.start = pos;
            br2.acc = 0;
            br2.nbits = 0;
            for (i = 0; i < (size_t)seg_cands[0].order && !bad;
                 i++) {
                uint64_t v;
                if (br_get(&br2, depth, &v) != 0)
                    bad = 1;
                else
                    x[i] = sign_extend(v, depth);
            }
            for (si2 = 0; si2 < nseg && !bad; si2++) {
                const adapt_cand *sc = &seg_cands[si2];
                size_t seg_start = si2 * seg_len;
                size_t seg_end = seg_start + seg_len < n
                                     ? seg_start + seg_len
                                     : n;
                size_t rn_seg = seg_end - seg_start;
                size_t base = si2 == 0 ? (size_t)sc->order : 0;
                int pp = seg_p[si2], npart = 1 << pp, part;
                if (si2 == 0)
                    rn_seg -= (size_t)sc->order;
                for (part = 0; part < npart && !bad; part++) {
                    size_t start = rn_seg * (size_t)part /
                                   (size_t)npart;
                    size_t end = rn_seg * (size_t)(part + 1) /
                                 (size_t)npart;
                    int kk = seg_k[si2][part];
                    size_t ii;
                    for (ii = start; ii < end; ii++) {
                        size_t idx = seg_start + base + ii;
                        uint64_t q = 0, rem = 0, zz;
                        int64_t val;
                        if (br_unary(&br2, &q) != 0) {
                            bad = 1;
                            break;
                        }
                        if (kk > 0 &&
                            br_get(&br2, kk, &rem) != 0) {
                            bad = 1;
                            break;
                        }
                        zz = (q << kk) | rem;
                        val = predict(x, idx, sc->type, sc->coef,
                                      sc->order, sc->shift) +
                              unzigzag64(zz);
                        if (val < lo || val > hi) {
                            bad = 1;
                            break;
                        }
                        x[idx] = (int32_t)val;
                    }
                }
            }
            if (bad || br_finish(&br2, &pos) != 0) {
                free(seg_cands);
                free(seg_p);
                free(seg_k);
                goto done;
            }
            if (waste > 0)
                for (i = 0; i < n; i++)
                    x[i] = (int32_t)((uint32_t)x[i] << waste);
            free(seg_cands);
            free(seg_p);
            free(seg_k);
            continue;
        }
        if (type > 6)
            goto done;
        if (type == 6) {
            /* Long LPC (payload v5/v6 only): order-1 byte,
             * shift byte, coefficients. */
            int j;
            if (entropy < 4 || k != 0)
                goto done;
            if (len - pos < 2)
                goto done;
            order = data[pos] + 1;
            shift = data[pos + 1];
            pos += 2;
            if (order > AUDIO_MAX_ORDER4 || shift < 8 ||
                shift > 15)
                goto done;
            if (len - pos < 2 * (size_t)order)
                goto done;
            for (j = 0; j < order; j++) {
                coef[j] = (int16_t)((uint16_t)data[pos] |
                                    ((uint16_t)data[pos + 1] << 8));
                pos += 2;
            }
        } else if (type == 4) {
            int j;
            if (pos >= len)
                goto done;
            order = (data[pos] & 31u) + 1;
            shift = 8 + (data[pos] >> 5);
            pos++;
            if (order > AUDIO_MAX_ORDER)
                goto done;
            if (len - pos < 2 * (size_t)order)
                goto done;
            for (j = 0; j < order; j++) {
                coef[j] = (int16_t)((uint16_t)data[pos] |
                                    ((uint16_t)data[pos + 1] << 8));
                pos += 2;
            }
        } else if (type < 4) {
            order = type;
        }
        if (p > 0 && type != 5) {
            int j;
            if (k != 0)
                goto done;
            if (len - pos < (size_t)(npart + 1) / 2)
                goto done;
            for (j = 0; j < npart; j++) {
                uint8_t b = data[pos + (size_t)j / 2];
                part_k[j] = (j % 2 == 0) ? (b >> 4) : (b & 15u);
            }
            pos += (size_t)(npart + 1) / 2;
        }
        if (entropy == 1 && type != 5) {
            if (k != 0)
                goto done;
            if (len - pos < 2)
                goto done;
            ctx_k[0] = data[pos] >> 4;
            ctx_k[1] = data[pos] & 15u;
            ctx_k[2] = data[pos + 1] >> 4;
            ctx_k[3] = data[pos + 1] & 15u;
            pos += 2;
        }
        if (entropy >= 2) {
            /* Adaptive arithmetic substream: uvarint stream
             * length, warmup bits padded to a byte, then
             * the arithmetic stream. All lengths bounded
             * against the remaining payload; magnitude
             * class and sample range bounded as in the
             * Rice paths. */
            uint32_t alen = 0;
            int ush = 0, ucnt = 0;
            adapt_state st;
            arith_dec ad;
            size_t rn;
            if (k != 0)
                goto done;
            for (;;) {
                uint8_t b;
                if (pos >= len || ucnt == 5)
                    goto done;
                b = data[pos++];
                ucnt++;
                if (ucnt == 5 && (b & 0x7fu) > 0x0fu)
                    goto done;
                alen |= (uint32_t)(b & 0x7fu) << ush;
                if ((b & 0x80u) == 0) {
                    if (ucnt > 1 && (b & 0x7fu) == 0)
                        goto done; /* non-canonical */
                    break;
                }
                ush += 7;
            }
            br.data = data;
            br.len = len;
            br.pos = pos;
            br.start = pos;
            br.acc = 0;
            br.nbits = 0;
            if (type == 5) {
                uint64_t v;
                if (entropy >= 12)
                    goto done;
                if (alen != 0)
                    goto done;
                if (br_get(&br, depth, &v) != 0)
                    goto done;
                for (i = 0; i < n; i++)
                    x[i] = sign_extend(v, depth);
                if (br_finish(&br, &pos) != 0)
                    goto done;
                if (waste7 > 0)
                    for (i = 0; i < n; i++)
                        x[i] = (int32_t)((uint32_t)x[i]
                                         << waste7);
                continue;
            }
            if ((size_t)order > n)
                goto done;
            rn = n - (size_t)order;
            /* A residual is at most ~70 binary symbols at
             * <= 8 bits each (probability clamp), so a
             * longer stream is corrupt. */
            if (alen == 0 && rn > 0)
                goto done;
            if ((uint64_t)alen > (uint64_t)rn * 72u + 64u)
                goto done;
            for (i = 0; i < (size_t)order; i++) {
                uint64_t v;
                if (br_get(&br, depth, &v) != 0)
                    goto done;
                x[i] = sign_extend(v, depth);
            }
            if (br_finish(&br, &pos) != 0)
                goto done;
            if (len - pos < alen)
                goto done;
            if (entropy == 14 &&
                (type != seg14_cands[0].type ||
                 order != seg14_cands[0].order ||
                 ((type == 4 || type == 6) &&
                  (shift != seg14_cands[0].shift ||
                   memcmp(coef, seg14_cands[0].coef,
                          sizeof(coef)) != 0))))
                goto done;
            adapt_init(&st, ctx20 ? (entropy == 5 ? 6 : 7)
                            : entropy == 7 || entropy == 9
                                ? 5
                            : entropy >= 7 ? 4
                                           : entropy);
            ad_init(&ad, data + pos, alen);
            /* Residual loop specialised per mode in
             * adapt_dec2/3/4/5 above (v0.64: extracted
             * from this function so the arithmetic state
             * stays in registers; identical verdicts). */
            if ((entropy == 2
                     ? adapt_dec2(&ad, &st, x, rn, order, type,
                                  coef, shift, lo, hi, NULL,
                                  NULL, 12)
                 : entropy == 3
                     ? adapt_dec3(&ad, &st, x, rn, order, type,
                                  coef, shift, lo, hi, NULL,
                                  NULL, 12)
                 : entropy == 14 && ctx20
                     ? adapt_dec_seg_pitch7(&ad, &st, x, n,
                                            PITCH_SEG,
                                            seg14_cands, lo, hi,
                                            pitch_lag,
                                            pitch_gain)
                 : entropy == 14
                     ? adapt_dec_seg_pitch4(&ad, &st, x, n,
                                            PITCH_SEG,
                                            seg14_cands, lo, hi,
                                            pitch_lag,
                                            pitch_gain)
                 : (entropy == 12 || entropy == 13 ||
                    entropy == 16) && ctx20
                     ? adapt_dec_pitch7(&ad, &st, x, rn, order,
                                        type, coef, shift, lo,
                                        hi, pitch_lag,
                                        pitch_gain,
                                        pitch_seg_shift)
                 : entropy == 12 || entropy == 13 ||
                           entropy == 16
                     ? adapt_dec_pitch4(&ad, &st, x, rn, order,
                                        type, coef, shift, lo,
                                        hi, pitch_lag,
                                        pitch_gain,
                                        pitch_seg_shift)
                 : ctx20 && entropy == 5
                     ? adapt_dec6(&ad, &st, x, rn, order, type,
                                  coef, shift, lo, hi, NULL,
                                  NULL, 12)
                 : ctx20
                     ? adapt_dec7(&ad, &st, x, rn, order, type,
                                  coef, shift, lo, hi, NULL,
                                  NULL, 12)
                 : entropy == 4 || entropy == 8 ||
                           entropy == 10
                     ? adapt_dec4(&ad, &st, x, rn, order, type,
                                  coef, shift, lo, hi, NULL,
                                  NULL, 12)
                     : adapt_dec5(&ad, &st, x, rn, order, type,
                                  coef, shift, lo, hi, NULL,
                                  NULL, 12)) != 0)
                goto done;
            /* The decoder reads 32 lookahead bits plus one
             * per renormalisation shift; the encoder emits
             * at least the shifts plus flush bits, so a
             * valid stream satisfies this bound. */
            if (ad.bitpos > (size_t)alen * 8 + 32)
                goto done;
            pos += alen;
            if (waste7 > 0)
                for (i = 0; i < n; i++)
                    x[i] = (int32_t)((uint32_t)x[i] << waste7);
            continue;
        }
        br.data = data;
        br.len = len;
        br.pos = pos;
        br.start = pos;
        br.acc = 0;
        br.nbits = 0;
        if (type == 5) {
            uint64_t v;
            if (br_get(&br, depth, &v) != 0)
                goto done;
            for (i = 0; i < n; i++)
                x[i] = sign_extend(v, depth);
        } else {
            size_t rn;
            if ((size_t)order > n)
                goto done;
            for (i = 0; i < (size_t)order; i++) {
                uint64_t v;
                if (br_get(&br, depth, &v) != 0)
                    goto done;
                x[i] = sign_extend(v, depth);
            }
            rn = n - (size_t)order;
            {
                uint64_t prev = 0;
            for (part = 0; part < npart; part++) {
                size_t start = rn * (size_t)part / (size_t)npart;
                size_t end = rn * (size_t)(part + 1) / (size_t)npart;
                int pk = p > 0 ? part_k[part] : k;
                for (i = start; i < end; i++) {
                    size_t idx = (size_t)order + i;
                    uint64_t q = 0, rem = 0, zz;
                    int64_t val;
                    if (entropy == 1)
                        pk = ctx_k[ctx_of(prev)];
                    if (br_unary(&br, &q) != 0)
                        goto done;
                    if (pk > 0 && br_get(&br, pk, &rem) != 0)
                        goto done;
                    zz = (q << pk) | rem;
                    prev = zz;
                    val = predict(x, idx, type, coef, order, shift) +
                          unzigzag64(zz);
                    if (val < lo || val > hi)
                        goto done;
                    x[idx] = (int32_t)val;
                }
            }
            }
        }
        /* Padding bits to the byte boundary must be zero. */
        if (br_finish(&br, &pos) != 0)
            goto done;
    }
    if (pos != len)
        goto done;
    if (weighted_form >= 0) {
        int32_t base_prev = 0;
        for (i = 0; i < n; i++) {
            int32_t base = chan[i], side = chan[n + i];
            const int *tp = weighted_seg != NULL
                                ? weighted_seg + 3 * (i >> 12)
                                : NULL;
            int64_t oth64 = (int64_t)side +
                floor_shift((int64_t)(tp ? tp[0]
                                         : weighted_a) *
                                    base +
                                (int64_t)(tp ? tp[1]
                                             : weighted_b) *
                                    base_prev +
                                (int64_t)(tp ? tp[2]
                                             : weighted_c) *
                                    (i + 1 == n ? 0
                                                : chan[i + 1]),
                            weighted_shift);
            base_prev = base;
            int32_t oth;
            if (oth64 < -(1 << (ai->bits_per_sample - 1)) ||
                oth64 > (1 << (ai->bits_per_sample - 1)) - 1)
                goto done;
            oth = (int32_t)oth64;
            if (weighted_form == 0) {
                chan[i] = oth;
                chan[n + i] = base;
            } else {
                chan[n + i] = oth;
            }
        }
    } else if (coupling == 1) {
        for (i = 0; i < n; i++) {
            int32_t mid = chan[i], side = chan[n + i];
            int32_t l, r;
            if (side % 2 == 0) {
                l = mid + side / 2;
                r = mid - side / 2;
            } else {
                l = mid + (side + 1) / 2;
                r = mid - (side - 1) / 2;
            }
            chan[i] = l;
            chan[n + i] = r;
        }
    } else if (coupling == 2) {
        /* left/side: chan = (L, R-L) */
        for (i = 0; i < n; i++)
            chan[n + i] += chan[i];
    } else if (coupling == 3) {
        /* right/side: chan = (R, L-R) */
        for (i = 0; i < n; i++) {
            int32_t r = chan[i];
            chan[i] = r + chan[n + i];
            chan[n + i] = r;
        }
    }
    {
        int bps = ai->bits_per_sample / 8;
        int32_t lo = -(1 << (ai->bits_per_sample - 1));
        int32_t hi = (1 << (ai->bits_per_sample - 1)) - 1;
        for (c = 0; c < ai->channels; c++)
            for (i = 0; i < n; i++) {
                int32_t v = chan[(size_t)c * n + i];
                if (v < lo || v > hi)
                    goto done;
                store_sample(pcm + (i * (size_t)ai->channels + c) *
                                       (size_t)bps,
                             ai->bits_per_sample, v);
            }
    }
    rc = 0;
done:
    free(pitch_lag);
    free(pitch_gain);
    free(seg14_cands);
    free(weighted_seg);
    free(chan);
    return rc;
}
