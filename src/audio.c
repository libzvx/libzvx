/* audio.c - lossless coded audio payload (container v25).
 * See audio.h for the format. */
#include "audio.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define AUDIO_MAX_NSAMPLES (64u * 1024u * 1024u)
#define AUDIO_LPC_SHIFT 12
#define AUDIO_MAX_ORDER 32
/* Encoder never emits a unary quotient above this; the
 * decoder rejects larger ones as corrupt. */
#define AUDIO_MAX_QUOTIENT 4096u

static int audio_params_valid(const zvx_audio_info *ai)
{
    return ai != NULL && ai->channels >= 1 && ai->channels <= 1024 &&
           (ai->bits_per_sample == 16 || ai->bits_per_sample == 24);
}

static int32_t load_sample(const uint8_t *p, int bps)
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

static void store_sample(uint8_t *p, int bps, int32_t v)
{
    uint32_t u = (uint32_t)v;
    p[0] = (uint8_t)u;
    p[1] = (uint8_t)(u >> 8);
    if (bps == 24)
        p[2] = (uint8_t)(u >> 16);
}

static uint64_t zigzag64(int64_t v)
{
    return v >= 0 ? (uint64_t)v * 2u : (uint64_t)(-(v + 1)) * 2u + 1u;
}

static int64_t unzigzag64(uint64_t u)
{
    return (u & 1u) ? -(int64_t)((u >> 1) + 1u) : (int64_t)(u >> 1);
}

/* floor(sum / 4096) for possibly negative sum. */
static int64_t floor_shift(int64_t v, int shift)
{
    return v >= 0 ? v >> shift
                  : -(((-v) + ((1ll << shift) - 1)) >> shift);
}

static int64_t predict(const int32_t *x, size_t i, int type,
                       const int16_t *coef, int order, int shift)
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
        int64_t sum = 0;
        int j;
        for (j = 0; j < order; j++)
            sum += (int64_t)coef[j] * x[i - 1 - (size_t)j];
        return floor_shift(sum, shift);
    }
    }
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
    uint64_t bits;      /* bitstream bits (warmup + residuals) */
    size_t header_bytes;
} chan_choice;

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

static int ctz64(uint64_t v)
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

static void seg_hist_init(seg_hist *h, size_t n)
{
    memset(h, 0, sizeof(*h));
    h->n = n;
}

static void seg_hist_add(seg_hist *h, uint64_t v)
{
    if (v > h->maxzz)
        h->maxzz = v;
    while (v != 0) {
        h->cnt[ctz64(v)]++;
        v &= v - 1;
    }
}

static void seg_hist_finish(seg_hist *h)
{
    uint64_t m = h->maxzz;
    int b = 0;
    while (m != 0) {
        b++;
        m >>= 1;
    }
    h->nbits = b;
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
} audio_ws;

static void lpc_analyze(const int32_t *x, size_t n, double *xw,
                        const double *win, lpc_all *out)
{
    double r[AUDIO_MAX_ORDER + 1];
    double a[AUDIO_MAX_ORDER], a_prev[AUDIO_MAX_ORDER];
    int max_order = 0, i, j, oi;
    size_t t;
    memset(out, 0, sizeof(*out));
    for (oi = 0; oi < 6; oi++)
        if (n > (size_t)lpc_orders[oi])
            max_order = lpc_orders[oi];
    if (max_order == 0)
        return;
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
    for (i = 0; i <= max_order; i++)
        r[i] = 0;
    for (t = 0; t < n; t++) {
        int lim = t < (size_t)max_order ? (int)t : max_order;
        double xt = xw[t];
        for (i = 0; i <= lim; i++)
            r[i] += xt * xw[t - (size_t)i];
    }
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
 * finest-segment histograms seg[0..nseg). Residuals are the
 * same values predict() produces sample by sample. */
static void fixed_hist(const int32_t *x, size_t n, int type,
                       int nseg, seg_hist *seg)
{
    size_t rn = n - (size_t)type;
    int s;
    for (s = 0; s < nseg; s++) {
        size_t i, start = seg_start(rn, s, nseg);
        size_t end = seg_start(rn, s + 1, nseg);
        seg_hist *h = &seg[s];
        seg_hist_init(h, end - start);
        switch (type) {
        case 0:
            for (i = start; i < end; i++)
                seg_hist_add(h, zigzag64(x[i]));
            break;
        case 1:
            for (i = start; i < end; i++)
                seg_hist_add(h, zigzag64((int64_t)x[i + 1] - x[i]));
            break;
        case 2:
            for (i = start; i < end; i++)
                seg_hist_add(h, zigzag64((int64_t)x[i + 2] -
                                         2 * (int64_t)x[i + 1] +
                                         x[i]));
            break;
        default: /* 3 */
            for (i = start; i < end; i++)
                seg_hist_add(h, zigzag64((int64_t)x[i + 3] -
                                         3 * (int64_t)x[i + 2] +
                                         3 * (int64_t)x[i + 1] -
                                         x[i]));
            break;
        }
        seg_hist_finish(h);
    }
}

/* Fold the residuals of nv (1..3) shift variants of one LPC
 * order into seg[v][0..nseg), sharing the sample loads. */
#define LPC_HIST_BODY(NV)                                            \
    do {                                                             \
        for (s = 0; s < nseg; s++) {                                \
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
                for (v = 0; v < NV; v++)                             \
                    seg_hist_add(&seg[v][s],                         \
                                 zigzag64((int64_t)*xp -             \
                                          floor_shift(sum[v],        \
                                                      shift[v])));   \
            }                                                        \
            for (v = 0; v < NV; v++)                                 \
                seg_hist_finish(&seg[v][s]);                         \
        }                                                            \
    } while (0)

static void lpc_hist(const int32_t *x, size_t n, int order,
                     int nv, const int16_t coef[3][AUDIO_MAX_ORDER],
                     const int shift[3], int nseg,
                     seg_hist seg[3][8])
{
    size_t rn = n - (size_t)order;
    int s;
    if (nv == 3)
        LPC_HIST_BODY(3);
    else if (nv == 2)
        LPC_HIST_BODY(2);
    else
        LPC_HIST_BODY(1);
}

typedef struct {
    chan_choice best[4];      /* per partition order p */
    uint64_t best_total[4];   /* bits + header_bytes * 8 */
    int have[4];
} chan_costs;

/* Score one candidate (already histogrammed at the finest
 * partition) at every p = 0..pmax, updating cc with the same
 * strict-< rule as v0.47. */
static void score_candidate(chan_costs *cc, int pmax, int nseg,
                            const seg_hist *seg, int type,
                            int order, int shift,
                            const int16_t *coef, int depth)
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
        if (!cc->have[p] || bits + hdr * 8 < cc->best_total[p]) {
            cc->have[p] = 1;
            cc->best_total[p] = bits + hdr * 8;
            cc->best[p].type = type;
            cc->best[p].order = order;
            cc->best[p].shift = shift;
            memcpy(cc->best[p].coef, coef,
                   AUDIO_MAX_ORDER * sizeof(int16_t));
            cc->best[p].k = ks[0];
            memcpy(cc->best[p].part_k, ks, sizeof(ks));
            cc->best[p].bits = bits;
            cc->best[p].header_bytes = hdr;
        }
    }
}

/* Cost one channel at every partition order 0..pmax with the
 * best predictor each; fills *cc. Returns 0 on success, -1 on
 * allocation failure. Candidates are scored in the v0.47
 * order 0..21. */
static int cost_channel_all(const int32_t *x, size_t n,
                            int depth, int pmax, audio_ws *ws,
                            chan_costs *cc)
{
    int cand, p, nseg = 1 << pmax;
    lpc_all la;
    int have_lpc = 0;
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
            }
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
        lpc_analyze(x, n, ws->xw, ws->win, &la);
        have_lpc = 1;
    }
    for (cand = 0; cand < 4; cand++) {
        seg_hist seg[8];
        int16_t coef[AUDIO_MAX_ORDER] = { 0 };
        if (n <= (size_t)cand)
            continue;
        fixed_hist(x, n, cand, nseg, seg);
        score_candidate(cc, pmax, nseg, seg, cand, cand,
                        AUDIO_LPC_SHIFT, coef, depth);
    }
    if (have_lpc) {
        int oi;
        for (oi = 0; oi < 6; oi++) {
            int order = lpc_orders[oi];
            int16_t coef[3][AUDIO_MAX_ORDER];
            int shift[3], src[3], nv = 0, v;
            seg_hist seg[3][8];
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
            lpc_hist(x, n, order, nv,
                     (const int16_t (*)[AUDIO_MAX_ORDER])coef,
                     shift, nseg, seg);
            for (v = 0; v < nv; v++)
                score_candidate(cc, pmax, nseg, seg[v], 4, order,
                                lpc_shifts[src[v]], coef[v],
                                depth);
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

static void bw_put(bit_writer *bw, uint64_t v, int bits)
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

static void bw_flush(bit_writer *bw)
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
    out[pos++] = (uint8_t)(ch->type | ((p > 0 ? 0 : ch->k) << 3));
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

size_t zvx_audio_encode(const uint8_t *pcm, size_t pcm_len,
                        const zvx_audio_info *ai, uint8_t *out,
                        size_t out_cap)
{
    size_t frame_bytes, n, i;
    int ch_count, bps, coupling, best_coupling = 0, best_p = 0;
    int pmax;
    int32_t *chan = NULL;   /* channels * n samples */
    int32_t *work = NULL;   /* coupling-transformed copy */
    chan_costs *costs = NULL; /* per channel, all p */
    chan_choice *best_choices = NULL;
    audio_ws ws;
    size_t best_total = 0, pos;
    int have_best = 0;

    if (pcm == NULL || out == NULL || !audio_params_valid(ai))
        return 0;
    bps = ai->bits_per_sample / 8;
    ch_count = ai->channels;
    frame_bytes = (size_t)ch_count * (size_t)bps;
    if (pcm_len == 0 || pcm_len % frame_bytes != 0)
        return 0;
    n = pcm_len / frame_bytes;
    if (n > AUDIO_MAX_NSAMPLES)
        return 0;
    /* Partitioning only pays on longer frames. */
    pmax = n < 1024 ? 0 : 3;
    chan = (int32_t *)malloc((size_t)ch_count * n * sizeof(int32_t));
    work = (int32_t *)malloc((size_t)ch_count * n * sizeof(int32_t));
    costs = (chan_costs *)malloc((size_t)ch_count *
                                 sizeof(chan_costs));
    best_choices = (chan_choice *)malloc((size_t)ch_count *
                                         sizeof(chan_choice));
    memset(&ws, 0, sizeof(ws));
    if (!chan || !work || !costs || !best_choices)
        goto fail;
    {
        int c;
        for (c = 0; c < ch_count; c++)
            for (i = 0; i < n; i++)
                chan[(size_t)c * n + i] =
                    load_sample(pcm + (i * (size_t)ch_count + c) *
                                          (size_t)bps,
                                ai->bits_per_sample);
    }
    for (coupling = 0; coupling <= (ch_count == 2 ? 1 : 0);
         coupling++) {
        int p, c;
        memcpy(work, chan, (size_t)ch_count * n * sizeof(int32_t));
        if (coupling) {
            for (i = 0; i < n; i++) {
                int32_t l = chan[i], r = chan[n + i];
                int32_t sum = l + r;
                work[i] = sum >= 0 ? sum / 2 : -((-sum + 1) / 2);
                work[n + i] = l - r;
            }
        }
        for (c = 0; c < ch_count; c++) {
            int depth = ai->bits_per_sample +
                        (coupling && c == 1 ? 1 : 0);
            if (cost_channel_all(work + (size_t)c * n, n, depth,
                                 pmax, &ws, &costs[c]) != 0)
                goto fail;
        }
        /* Same (coupling, p) visit order and strict-< total
         * comparison as v0.47. */
        for (p = 0; p <= pmax; p++) {
            size_t total = 1 + uvarint_len((uint32_t)n);
            int ok = 1;
            for (c = 0; c < ch_count; c++) {
                if (!costs[c].have[p]) {
                    ok = 0;
                    break;
                }
                total += costs[c].best[p].header_bytes +
                         (size_t)((costs[c].best[p].bits + 7) / 8);
            }
            if (ok && (!have_best || total < best_total)) {
                have_best = 1;
                best_total = total;
                best_coupling = coupling;
                best_p = p;
                for (c = 0; c < ch_count; c++)
                    best_choices[c] = costs[c].best[p];
            }
        }
    }
    if (!have_best || best_total > out_cap)
        goto fail;
    memcpy(work, chan, (size_t)ch_count * n * sizeof(int32_t));
    if (best_coupling) {
        for (i = 0; i < n; i++) {
            int32_t l = chan[i], r = chan[n + i];
            int32_t sum = l + r;
            work[i] = sum >= 0 ? sum / 2 : -((-sum + 1) / 2);
            work[n + i] = l - r;
        }
    }
    out[0] = (uint8_t)(best_coupling | (best_p << 1));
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
    free(work);
    free(costs);
    free(best_choices);
    free(ws.xw);
    free(ws.win);
    return pos;
fail:
    free(chan);
    free(work);
    free(costs);
    free(best_choices);
    free(ws.xw);
    free(ws.win);
    return 0;
}

/* Parse payload header; returns header length or 0. */
static size_t parse_header(const uint8_t *data, size_t len,
                           const zvx_audio_info *ai, int *coupling,
                           int *p, uint32_t *nsamples)
{
    size_t pos = 1;
    uint32_t v = 0;
    int shift = 0, count = 0;
    if (data == NULL || !audio_params_valid(ai) || len < 2)
        return 0;
    if (data[0] & 0xf8u)
        return 0;
    *coupling = data[0] & 1u;
    *p = (data[0] >> 1) & 3u;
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
    int coupling, p;
    uint32_t n;
    if (parse_header(data, len, ai, &coupling, &p, &n) == 0)
        return 0;
    return (size_t)n * (size_t)ai->channels *
           (size_t)(ai->bits_per_sample / 8);
}

typedef struct {
    const uint8_t *data;
    size_t len;
    size_t pos; /* byte position */
    uint32_t acc;
    int nbits;
} bit_reader;

static int br_get(bit_reader *br, int bits, uint64_t *out)
{
    uint64_t v = 0;
    while (bits > 0) {
        int take;
        if (br->nbits == 0) {
            if (br->pos >= br->len)
                return -1;
            br->acc = br->data[br->pos++];
            br->nbits = 8;
        }
        take = bits < br->nbits ? bits : br->nbits;
        v = (v << take) |
            ((br->acc >> (br->nbits - take)) &
             ((1u << take) - 1u));
        br->nbits -= take;
        bits -= take;
    }
    *out = v;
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
    int coupling, p, c;
    uint32_t n32;
    size_t pos, n, i;
    int32_t *chan = NULL;
    int rc = -1;

    pos = parse_header(data, len, ai, &coupling, &p, &n32);
    if (pos == 0 || pcm == NULL)
        return -1;
    n = n32;
    if (pcm_cap != n * (size_t)ai->channels *
                       (size_t)(ai->bits_per_sample / 8))
        return -1;
    chan = (int32_t *)malloc((size_t)ai->channels * n *
                             sizeof(int32_t));
    if (chan == NULL)
        return -1;
    for (c = 0; c < ai->channels; c++) {
        int depth = ai->bits_per_sample + (coupling && c == 1);
        int32_t *x = chan + (size_t)c * n;
        int type, order = 0, k = 0, part, npart = 1 << p;
        int shift = AUDIO_LPC_SHIFT;
        int part_k[8] = { 0 };
        int16_t coef[AUDIO_MAX_ORDER] = { 0 };
        bit_reader br;
        int32_t lo = -(1 << (depth - 1));
        int32_t hi = (1 << (depth - 1)) - 1;
        if (pos >= len)
            goto done;
        type = data[pos] & 7u;
        k = data[pos] >> 3;
        pos++;
        if (type > 5)
            goto done;
        if (type == 4) {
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
        br.data = data;
        br.len = len;
        br.pos = pos;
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
            for (part = 0; part < npart; part++) {
                size_t start = rn * (size_t)part / (size_t)npart;
                size_t end = rn * (size_t)(part + 1) / (size_t)npart;
                int pk = p > 0 ? part_k[part] : k;
                for (i = start; i < end; i++) {
                    size_t idx = (size_t)order + i;
                    uint64_t q = 0, rem = 0, bit;
                    int64_t val;
                    for (;;) {
                        if (br_get(&br, 1, &bit) != 0)
                            goto done;
                        if (bit == 0)
                            break;
                        q++;
                        if (q > AUDIO_MAX_QUOTIENT)
                            goto done;
                    }
                    if (pk > 0 && br_get(&br, pk, &rem) != 0)
                        goto done;
                    val = predict(x, idx, type, coef, order, shift) +
                          unzigzag64((q << pk) | rem);
                    if (val < lo || val > hi)
                        goto done;
                    x[idx] = (int32_t)val;
                }
            }
        }
        /* Padding bits to the byte boundary must be zero. */
        if (br.nbits > 0 &&
            (br.acc & ((1u << br.nbits) - 1u)) != 0)
            goto done;
        pos = br.pos;
    }
    if (pos != len)
        goto done;
    if (coupling) {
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
    free(chan);
    return rc;
}
