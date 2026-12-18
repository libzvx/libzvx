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

/* Exact Rice bit count for residuals res[0..n), or UINT64_MAX
 * when a quotient would exceed the cap at this k. */
static uint64_t rice_bits(const uint64_t *zz, size_t n, int k)
{
    uint64_t bits = 0;
    size_t i;
    for (i = 0; i < n; i++) {
        uint64_t q = zz[i] >> k;
        if (q > AUDIO_MAX_QUOTIENT)
            return UINT64_MAX;
        bits += q + 1u + (uint64_t)k;
    }
    return bits;
}

static int best_k(const uint64_t *zz, size_t n, int max_k,
                  uint64_t *bits_out)
{
    int k, bk = 0;
    uint64_t best = UINT64_MAX;
    for (k = 0; k <= max_k; k++) {
        uint64_t b = rice_bits(zz, n, k);
        if (b < best) {
            best = b;
            bk = k;
        }
    }
    *bits_out = best;
    return bk;
}

/* Levinson-Durbin LPC of the given order on a Hann-windowed
 * copy; coefficients quantized to int16 at the given shift.
 * Returns 0 on success. */
static int lpc_coefs(const int32_t *x, size_t n, int order,
                     int shift, int16_t *coef_out)
{
    double *r, *a, *a_prev;
    int i, j, rc = -1;
    if (n <= (size_t)order)
        return -1;
    r = (double *)calloc((size_t)order + 1, sizeof(double));
    a = (double *)calloc((size_t)order, sizeof(double));
    a_prev = (double *)calloc((size_t)order, sizeof(double));
    if (r == NULL || a == NULL || a_prev == NULL)
        goto done;
    {
        double *xw = (double *)malloc(n * sizeof(double));
        size_t t;
        if (xw == NULL)
            goto done;
        for (t = 0; t < n; t++) {
            double w = 0.5 - 0.5 * cos(6.283185307179586 *
                                       (double)t / (double)(n - 1));
            xw[t] = (double)x[t] * w;
        }
        for (i = 0; i <= order; i++) {
            double s = 0;
            for (t = (size_t)i; t < n; t++)
                s += xw[t] * xw[t - (size_t)i];
            r[i] = s;
        }
        free(xw);
    }
    if (r[0] == 0)
        goto done;
    {
        double err = r[0];
        for (i = 0; i < order; i++) {
            double acc = r[i + 1], lambda;
            for (j = 0; j < i; j++)
                acc -= a[j] * r[i - j];
            lambda = acc / err;
            a_prev[i] = lambda;
            for (j = 0; j < i; j++)
                a_prev[j] = a[j] - lambda * a[i - 1 - j];
            memcpy(a, a_prev, (size_t)(i + 1) * sizeof(double));
            err *= 1.0 - lambda * lambda;
            if (err <= 0)
                goto done;
        }
    }
    for (i = 0; i < order; i++) {
        double q = a[i] * (double)(1 << shift);
        long v = q >= 0 ? (long)(q + 0.5) : -(long)(-q + 0.5);
        if (v < -32768 || v > 32767)
            goto done;
        coef_out[i] = (int16_t)v;
    }
    rc = 0;
done:
    free(r);
    free(a);
    free(a_prev);
    return rc;
}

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

/* Cost one channel at partition order p with the best
 * predictor; fills *ch. Returns 0 on success. */
static int cost_channel(const int32_t *x, size_t n, int depth,
                        int p, uint64_t *zz, chan_choice *ch)
{
    static const int lpc_orders[6] = { 4, 8, 12, 16, 24, 32 };
    static const int lpc_shifts[3] = { 11, 13, 15 };
    int cand, npart = 1 << p;
    uint64_t best_total = UINT64_MAX;
    int have = 0;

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
            ch->type = 5;
            ch->order = 0;
            ch->k = 0;
            ch->bits = (uint64_t)depth;
            ch->header_bytes = 1;
            return 0;
        }
    }
    for (cand = 0; cand < 22; cand++) {
        int type, order, part, shift = AUDIO_LPC_SHIFT;
        int16_t coef[AUDIO_MAX_ORDER] = { 0 };
        uint64_t bits;
        size_t i, rn;
        int ks[8];
        size_t hdr;
        if (cand < 4) {
            type = cand;
            order = cand;
        } else {
            type = 4;
            order = lpc_orders[(cand - 4) / 3];
            shift = lpc_shifts[(cand - 4) % 3];
            if (lpc_coefs(x, n, order, shift, coef) != 0)
                continue;
        }
        if (n <= (size_t)order)
            continue;
        rn = n - (size_t)order;
        for (i = 0; i < rn; i++)
            zz[i] = zigzag64((int64_t)x[order + (int)i] -
                             predict(x, (size_t)order + i, type,
                                     coef, order, shift));
        bits = (uint64_t)order * (uint64_t)depth;
        for (part = 0; part < npart; part++) {
            size_t start = rn * (size_t)part / (size_t)npart;
            size_t end = rn * (size_t)(part + 1) / (size_t)npart;
            uint64_t pb;
            /* Partition ks are stored as nibbles: cap at 15
             * when partitioned (p > 0), else a quiet-then-loud
             * frame truncates k and becomes undecodable. */
            ks[part] = best_k(zz + start, end - start,
                              p > 0 ? 15 : 31, &pb);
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
        if (!have || bits + hdr * 8 < best_total) {
            have = 1;
            best_total = bits + hdr * 8;
            ch->type = type;
            ch->order = order;
            ch->shift = shift;
            memcpy(ch->coef, coef, sizeof(coef));
            ch->k = ks[0];
            memcpy(ch->part_k, ks, sizeof(ks));
            ch->bits = bits;
            ch->header_bytes = hdr;
        }
    }
    return have ? 0 : -1;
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
            uint64_t t;
            for (t = 0; t < q; t++)
                bw_put(&bw, 1, 1);
            bw_put(&bw, 0, 1);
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
    int32_t *chan = NULL;   /* channels * n samples */
    int32_t *work = NULL;   /* coupling-transformed copy */
    uint64_t *zz = NULL;
    chan_choice *choices = NULL, *best_choices = NULL;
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
    chan = (int32_t *)malloc((size_t)ch_count * n * sizeof(int32_t));
    work = (int32_t *)malloc((size_t)ch_count * n * sizeof(int32_t));
    zz = (uint64_t *)malloc(n * sizeof(uint64_t));
    choices = (chan_choice *)malloc((size_t)ch_count *
                                    sizeof(chan_choice));
    best_choices = (chan_choice *)malloc((size_t)ch_count *
                                         sizeof(chan_choice));
    if (!chan || !work || !zz || !choices || !best_choices)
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
        int p;
        memcpy(work, chan, (size_t)ch_count * n * sizeof(int32_t));
        if (coupling) {
            for (i = 0; i < n; i++) {
                int32_t l = chan[i], r = chan[n + i];
                int32_t sum = l + r;
                work[i] = sum >= 0 ? sum / 2 : -((-sum + 1) / 2);
                work[n + i] = l - r;
            }
        }
        for (p = 0; p <= 3; p++) {
            size_t total = 1 + uvarint_len((uint32_t)n);
            int c, ok = 1;
            /* Partitioning only pays on longer frames. */
            if (p > 0 && n < 1024)
                continue;
            for (c = 0; c < ch_count; c++) {
                int depth = ai->bits_per_sample +
                            (coupling && c == 1 ? 1 : 0);
                if (cost_channel(work + (size_t)c * n, n, depth, p,
                                 zz, &choices[c]) != 0) {
                    ok = 0;
                    break;
                }
                total += choices[c].header_bytes +
                         (size_t)((choices[c].bits + 7) / 8);
            }
            if (ok && (!have_best || total < best_total)) {
                have_best = 1;
                best_total = total;
                best_coupling = coupling;
                best_p = p;
                memcpy(best_choices, choices,
                       (size_t)ch_count * sizeof(chan_choice));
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
    free(zz);
    free(choices);
    free(best_choices);
    return pos;
fail:
    free(chan);
    free(work);
    free(zz);
    free(choices);
    free(best_choices);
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
