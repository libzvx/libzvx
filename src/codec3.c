/* codec3.c - v3 frame codec: HDR bit depths + alpha.
 *
 * Same structure as the v2 codec (tiles, MED intra prediction,
 * 16x16-block motion compensation, rANS), but operating on planar
 * uint16 samples at 8/10/12/16 bits with an optional 4th (alpha)
 * channel. The rANS alphabet grows with the bit depth: zigzag
 * residuals span 0..2*(2^bit_depth - 1).
 */
#include "codec3.h"
#include "rans.h"

#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <stdatomic.h>
#if defined(__unix__) || defined(__APPLE__)
#include <unistd.h>
#define ZVX_HAVE_UNISTD 1
#else
#define ZVX_HAVE_UNISTD 0
#endif

/* Default thread count (v0.76 speed): min(16, 2 * online
 * CPUs). codec23 caps at the CPU count since v0.75, but
 * these older codecs spawn and join their workers per
 * phase and their tile jobs are coarse (6 tiles at
 * 1280x720), so a strict CPU-count cap quantised the tile
 * phase and regressed 720p HDR/alpha encode wall time
 * despite saving CPU. Measured on a 4-vCPU VM against the
 * old default 16 (paired medians, dynamic grab below):
 * cap 4 -- small alpha encode wall 0.51x, 720p alpha
 * decode wall 0.91x, but 720p alpha/HDR encode wall
 * 1.13x/1.16x (CPU 0.87x/0.90x); cap 8 -- 720p alpha
 * encode wall 0.91x CPU 0.91x, small alpha encode wall
 * 0.57x, alpha decode wall 0.97x: wins everywhere, so
 * 2 * CPUs it is. Machines with >= 8 CPUs are unchanged,
 * an explicit ZVX_THREADS is honoured as before, and
 * thread count never changes output bytes.
 *
 * Job distribution in this file is a dynamic atomic grab
 * (as in codec23 since v0.45), not the old fixed stride:
 * under stride a coarse job set quantises badly (6 tiles
 * on 4 threads: workers 0/1 held two tiles, 2/3 held
 * one). Jobs are independent and merged in job order, so
 * execution order cannot change output. */
static long default_thread_count(void)
{
    long max_threads = 16;
#if ZVX_HAVE_UNISTD
    long ncpu = sysconf(_SC_NPROCESSORS_ONLN);
    if (ncpu >= 1 && 2 * ncpu < max_threads)
        max_threads = 2 * ncpu;
#endif
    return max_threads;
}

#define TILE_SIZE 512u
#define BLOCK_SIZE 16u
#define MV_RANGE 32

#define ZVX_MAX_DIM 16384u
#define ZVX_MAX_PIXELS 268435456u

/* ------------------------------------------------------------------ */
/* Small helpers.                                                     */
/* ------------------------------------------------------------------ */

static void write_u16le(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v & 0xffu);
    p[1] = (uint8_t)((v >> 8) & 0xffu);
}

static void write_u32le(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v & 0xffu);
    p[1] = (uint8_t)((v >> 8) & 0xffu);
    p[2] = (uint8_t)((v >> 16) & 0xffu);
    p[3] = (uint8_t)((v >> 24) & 0xffu);
}

static uint16_t read_u16le(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t read_u32le(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static int med_predict(int a, int b, int c)
{
    int mn = a < b ? a : b;
    int mx = a > b ? a : b;
    if (c >= mx)
        return mn;
    if (c <= mn)
        return mx;
    return a + b - c;
}

static uint32_t zigzag(int r)
{
    return ((uint32_t)r << 1) ^ (r < 0 ? 0xffffffffu : 0u);
}

static int unzigzag(uint32_t z)
{
    /* Via memcpy: converting a uint32_t above INT_MAX to int
     * is implementation-defined; this is exact for every z
     * and compiles to the same xor as the old cast form. */
    uint32_t v = (z >> 1) ^ (0u - (z & 1u));
    int32_t r;
    memcpy(&r, &v, sizeof r);
    return r;
}

static int write_uvarint(uint8_t *out, size_t cap, size_t *pos,
                         uint32_t v)
{
    do {
        uint8_t b;
        if (*pos >= cap)
            return -1;
        b = (uint8_t)(v & 0x7fu);
        v >>= 7;
        if (v != 0)
            b |= 0x80u;
        out[(*pos)++] = b;
    } while (v != 0);
    return 0;
}

static int read_uvarint(const uint8_t *data, size_t len, size_t *pos,
                        uint32_t *v)
{
    uint32_t r = 0;
    int shift = 0;

    for (;;) {
        uint8_t b;
        if (*pos >= len)
            return -1;
        b = data[(*pos)++];
        r |= (uint32_t)(b & 0x7fu) << shift;
        if ((b & 0x80u) == 0)
            break;
        shift += 7;
        if (shift > 28)
            return -1;
    }
    *v = r;
    return 0;
}

static int channels_of(int has_alpha)
{
    return has_alpha ? 4 : 3;
}

static int nsyms_of(int bit_depth)
{
    return 2 * ((1 << bit_depth) - 1) + 1;
}

static int sample_bytes_of(int bit_depth)
{
    return bit_depth == 8 ? 1 : 2;
}

static int dims_valid(uint32_t w, uint32_t h)
{
    if (w == 0 || h == 0 || w > ZVX_MAX_DIM || h > ZVX_MAX_DIM)
        return 0;
    if ((uint64_t)w * h > ZVX_MAX_PIXELS)
        return 0;
    return 1;
}

static int depth_valid(int bit_depth)
{
    return bit_depth == 8 || bit_depth == 10 || bit_depth == 12 ||
           bit_depth == 16;
}

static uint32_t tile_cols(uint32_t w)
{
    return (w + TILE_SIZE - 1) / TILE_SIZE;
}

static uint32_t tile_rows(uint32_t h)
{
    return (h + TILE_SIZE - 1) / TILE_SIZE;
}

size_t zvx_codec3_max_size(uint32_t w, uint32_t h, int has_alpha)
{
    uint64_t blocks, tiles, total;
    int ch = channels_of(has_alpha);

    if (!dims_valid(w, h))
        return 0;
    blocks = (uint64_t)((w + BLOCK_SIZE - 1) / BLOCK_SIZE) *
             ((h + BLOCK_SIZE - 1) / BLOCK_SIZE);
    tiles = (uint64_t)tile_cols(w) * tile_rows(h);
    total = 12 + blocks * 5 + tiles * (4 + 9) +
            (uint64_t)w * h * ch * 2;
    if (total > (uint64_t)SIZE_MAX)
        return 0;
    return (size_t)total;
}

/* Planar sample access. */
static int px_at(const uint16_t * const planes[4], const uint32_t strides[4],
                 uint32_t x, uint32_t y, int ch)
{
    return planes[ch][(size_t)y * strides[ch] + x];
}

/* ------------------------------------------------------------------ */
/* Motion compensation (planar uint16).                               */
/* ------------------------------------------------------------------ */

static int ref_sample(const uint16_t * const planes[4],
                      const uint32_t strides[4],
                      uint32_t w, uint32_t h,
                      int x, int y, int ch)
{
    if (x < 0)
        x = 0;
    if (x >= (int)w)
        x = (int)w - 1;
    if (y < 0)
        y = 0;
    if (y >= (int)h)
        y = (int)h - 1;
    return planes[ch][(size_t)y * strides[ch] + (uint32_t)x];
}

static int mc_sample(const uint16_t * const planes[4],
                     const uint32_t strides[4],
                     uint32_t w, uint32_t h,
                     int x, int y, int mx, int my, int ch)
{
    int ix = mx >> 1, iy = my >> 1;
    int fx = mx & 1, fy = my & 1;
    int a = ref_sample(planes, strides, w, h, x + ix, y + iy, ch);

    if (!fx && !fy)
        return a;
    if (fx && !fy) {
        int b = ref_sample(planes, strides, w, h, x + ix + 1, y + iy, ch);
        return (a + b + 1) / 2;
    }
    if (!fx && fy) {
        int b = ref_sample(planes, strides, w, h, x + ix, y + iy + 1, ch);
        return (a + b + 1) / 2;
    }
    {
        int b = ref_sample(planes, strides, w, h, x + ix + 1, y + iy, ch);
        int c = ref_sample(planes, strides, w, h, x + ix, y + iy + 1, ch);
        int d = ref_sample(planes, strides, w, h, x + ix + 1, y + iy + 1, ch);
        return (a + b + c + d + 2) / 4;
    }
}

static uint32_t block_sad(const uint16_t * const planes[4],
                          const uint32_t strides[4],
                          const uint16_t * const ref[4],
                          const uint32_t ref_strides[4],
                          uint32_t w, uint32_t h, int nch,
                          uint32_t bx, uint32_t by, int dx, int dy)
{
    uint32_t x0 = bx * BLOCK_SIZE, y0 = by * BLOCK_SIZE;
    uint32_t x1 = x0 + BLOCK_SIZE < w ? x0 + BLOCK_SIZE : w;
    uint32_t y1 = y0 + BLOCK_SIZE < h ? y0 + BLOCK_SIZE : h;
    uint32_t x, y, sad = 0;
    int ch;

    for (y = y0; y < y1; y++) {
        for (x = x0; x < x1; x++) {
            for (ch = 0; ch < nch; ch++) {
                int d = px_at(planes, strides, x, y, ch) -
                        ref_sample(ref, ref_strides, w, h,
                                   (int)x + dx, (int)y + dy, ch);
                sad += (uint32_t)(d < 0 ? -d : d);
            }
        }
    }
    return sad;
}

static uint32_t block_sad_hp(const uint16_t * const planes[4],
                             const uint32_t strides[4],
                             const uint16_t * const ref[4],
                             const uint32_t ref_strides[4],
                             uint32_t w, uint32_t h, int nch,
                             uint32_t bx, uint32_t by, int mx, int my)
{
    uint32_t x0 = bx * BLOCK_SIZE, y0 = by * BLOCK_SIZE;
    uint32_t x1 = x0 + BLOCK_SIZE < w ? x0 + BLOCK_SIZE : w;
    uint32_t y1 = y0 + BLOCK_SIZE < h ? y0 + BLOCK_SIZE : h;
    uint32_t x, y, sad = 0;
    int ch;

    for (y = y0; y < y1; y++) {
        for (x = x0; x < x1; x++) {
            for (ch = 0; ch < nch; ch++) {
                int d = px_at(planes, strides, x, y, ch) -
                        mc_sample(ref, ref_strides, w, h, (int)x,
                                  (int)y, mx, my, ch);
                sad += (uint32_t)(d < 0 ? -d : d);
            }
        }
    }
    return sad;
}

static uint32_t block_sad_intra(const uint16_t * const planes[4],
                                const uint32_t strides[4],
                                uint32_t w, uint32_t h, int nch,
                                uint32_t bx, uint32_t by,
                                uint32_t tx0, uint32_t ty0)
{
    uint32_t x0 = bx * BLOCK_SIZE, y0 = by * BLOCK_SIZE;
    uint32_t x1 = x0 + BLOCK_SIZE < w ? x0 + BLOCK_SIZE : w;
    uint32_t y1 = y0 + BLOCK_SIZE < h ? y0 + BLOCK_SIZE : h;
    uint32_t x, y, sad = 0;
    int ch;

    for (y = y0; y < y1; y++) {
        for (x = x0; x < x1; x++) {
            for (ch = 0; ch < nch; ch++) {
                int a = (x > tx0) ? px_at(planes, strides, x - 1, y, ch) : 0;
                int b = (y > ty0) ? px_at(planes, strides, x, y - 1, ch) : 0;
                int c = (x > tx0 && y > ty0)
                            ? px_at(planes, strides, x - 1, y - 1, ch)
                            : 0;
                int d = px_at(planes, strides, x, y, ch) -
                        med_predict(a, b, c);
                sad += (uint32_t)(d < 0 ? -d : d);
            }
        }
    }
    return sad;
}

static uint32_t motion_search(const uint16_t * const planes[4],
                              const uint32_t strides[4],
                              const uint16_t * const ref[4],
                              const uint32_t ref_strides[4],
                              uint32_t w, uint32_t h, int nch,
                              uint32_t bx, uint32_t by,
                              int *out_mx, int *out_my)
{
    int dx = 0, dy = 0, step = MV_RANGE / 2;
    uint32_t best;
    static const int nb[8][2] = { { -1, -1 }, { 0, -1 }, { 1, -1 },
                                  { -1, 0 },  { 1, 0 },
                                  { -1, 1 },  { 0, 1 },  { 1, 1 } };
    int i;

    best = block_sad(planes, strides, ref, ref_strides, w, h, nch,
                     bx, by, 0, 0);
    while (step >= 1) {
        int improved = 0;
        for (i = 0; i < 8; i++) {
            int ndx = dx + nb[i][0] * step;
            int ndy = dy + nb[i][1] * step;
            uint32_t s;
            if (ndx < -MV_RANGE || ndx > MV_RANGE ||
                ndy < -MV_RANGE || ndy > MV_RANGE)
                continue;
            s = block_sad(planes, strides, ref, ref_strides, w, h,
                          nch, bx, by, ndx, ndy);
            if (s < best) {
                best = s;
                dx = ndx;
                dy = ndy;
                improved = 1;
            }
        }
        if (!improved)
            step /= 2;
    }

    *out_mx = dx * 2;
    *out_my = dy * 2;
    for (i = 0; i < 8; i++) {
        int mx = dx * 2 + nb[i][0];
        int my = dy * 2 + nb[i][1];
        uint32_t s;
        if (mx < -(MV_RANGE * 2 + 1) || mx > MV_RANGE * 2 + 1 ||
            my < -(MV_RANGE * 2 + 1) || my > MV_RANGE * 2 + 1)
            continue;
        s = block_sad_hp(planes, strides, ref, ref_strides, w, h,
                         nch, bx, by, mx, my);
        if (s < best) {
            best = s;
            *out_mx = mx;
            *out_my = my;
        }
    }
    return best;
}

/* ------------------------------------------------------------------ */
/* Tile encode / decode.                                              */
/* ------------------------------------------------------------------ */

typedef struct {
    const uint16_t *planes[4];
    uint32_t strides[4];
    const uint16_t *ref[4];
    uint32_t ref_strides[4];
    const uint8_t *modes;
    const int16_t *mvs;
    uint32_t w, h;
    int nch;
    int bit_depth;
} frame_ctx;

static void tile_residuals(const frame_ctx *ctx,
                           uint32_t tx0, uint32_t ty0,
                           uint32_t tw, uint32_t th,
                           uint32_t *symbols)
{
    uint32_t bw = (ctx->w + BLOCK_SIZE - 1) / BLOCK_SIZE;
    uint32_t lx, ly;
    size_t idx = 0;
    int ch;

    for (ly = 0; ly < th; ly++) {
        for (lx = 0; lx < tw; lx++) {
            uint32_t x = tx0 + lx, y = ty0 + ly;
            uint32_t bx = x / BLOCK_SIZE, by = y / BLOCK_SIZE;
            size_t blk = (size_t)by * bw + bx;
            int inter = (ctx->ref[0] != NULL && ctx->modes != NULL &&
                         ctx->modes[blk] != 0);
            for (ch = 0; ch < ctx->nch; ch++) {
                int pred, r;
                if (inter) {
                    pred = mc_sample(ctx->ref, ctx->ref_strides,
                                     ctx->w, ctx->h, (int)x, (int)y,
                                     ctx->mvs[blk * 2],
                                     ctx->mvs[blk * 2 + 1], ch);
                } else {
                    int a = (lx > 0)
                                ? px_at(ctx->planes, ctx->strides,
                                        x - 1, y, ch)
                                : 0;
                    int b = (ly > 0)
                                ? px_at(ctx->planes, ctx->strides,
                                        x, y - 1, ch)
                                : 0;
                    int c = (lx > 0 && ly > 0)
                                ? px_at(ctx->planes, ctx->strides,
                                        x - 1, y - 1, ch)
                                : 0;
                    pred = med_predict(a, b, c);
                }
                r = px_at(ctx->planes, ctx->strides, x, y, ch) - pred;
                symbols[idx++] = zigzag(r);
            }
        }
    }
}

/* Write a tile's raw samples (header + samples). out must hold
 * 9 + tw*th*nch*sample_bytes bytes. */
static void write_raw_tile(const frame_ctx *ctx,
                           uint32_t tx0, uint32_t ty0,
                           uint32_t tw, uint32_t th, uint8_t *out)
{
    int nch = ctx->nch;
    int sb = sample_bytes_of(ctx->bit_depth);
    uint32_t ly;
    int ch;

    write_u32le(out, tw);
    write_u32le(out + 4, th);
    out[8] = 0x01;
    if (sb == 1) {
        for (ly = 0; ly < th; ly++) {
            for (ch = 0; ch < nch; ch++) {
                uint32_t lx;
                for (lx = 0; lx < tw; lx++) {
                    out[9 + ((size_t)ly * tw + lx) * (size_t)nch +
                        (size_t)ch] =
                        (uint8_t)px_at(ctx->planes, ctx->strides,
                                       tx0 + lx, ty0 + ly, ch);
                }
            }
        }
    } else {
        for (ly = 0; ly < th; ly++) {
            for (ch = 0; ch < nch; ch++) {
                uint32_t lx;
                for (lx = 0; lx < tw; lx++) {
                    size_t d = 9 + (((size_t)ly * tw + lx) *
                                    (size_t)nch + (size_t)ch) * 2;
                    write_u16le(out + d,
                                (uint16_t)px_at(ctx->planes,
                                                ctx->strides,
                                                tx0 + lx, ty0 + ly,
                                                ch));
                }
            }
        }
    }
}

/* Encode one tile. out must hold the raw tile size
 * (9 + tw*th*nch*sample_bytes). Returns the tile length, or 0. */
static size_t tile_encode(const frame_ctx *ctx,
                          uint32_t tx0, uint32_t ty0,
                          uint32_t tw, uint32_t th,
                          uint8_t *out, size_t out_cap)
{
    int nch = ctx->nch;
    int sb = sample_bytes_of(ctx->bit_depth);
    int nsyms = nsyms_of(ctx->bit_depth);
    size_t n = (size_t)tw * th * (size_t)nch;
    size_t raw_len = 9 + n * (size_t)sb;
    uint32_t *symbols;
    uint32_t *counts;
    uint16_t *freq, *cum;
    uint8_t *rans_out;
    size_t rans_len, coded_len, i;
    int count = 0, s;

    if (out_cap < raw_len)
        return 0;
    symbols = (uint32_t *)malloc(n * sizeof(uint32_t));
    counts = (uint32_t *)calloc((size_t)nsyms, sizeof(uint32_t));
    freq = (uint16_t *)malloc((size_t)nsyms * sizeof(uint16_t));
    cum = (uint16_t *)malloc((size_t)nsyms * sizeof(uint16_t));
    if (symbols == NULL || counts == NULL || freq == NULL ||
        cum == NULL) {
        free(symbols);
        free(counts);
        free(freq);
        free(cum);
        return 0;
    }
    tile_residuals(ctx, tx0, ty0, tw, th, symbols);

    for (i = 0; i < n; i++)
        counts[symbols[i]]++;
    /* rANS needs one frequency slot per distinct symbol and the
     * total is 4096, so more than 4096 distinct symbols cannot be
     * coded at all: store the tile raw. (16-bit noise hits this.) */
    for (s = 0; s < nsyms; s++) {
        if (counts[s] != 0)
            count++;
    }
    if (count > ZVX_RANS_PROB_SIZE) {
        write_raw_tile(ctx, tx0, ty0, tw, th, out);
        free(symbols);
        free(counts);
        free(freq);
        free(cum);
        return raw_len;
    }
    count = 0;
    if (zvx_rans_normalize_freq(counts, nsyms, freq) != 0) {
        write_raw_tile(ctx, tx0, ty0, tw, th, out);
        free(symbols);
        free(counts);
        free(freq);
        free(cum);
        return raw_len;
    }
    zvx_rans_build_tables(freq, nsyms, cum, NULL);

    rans_out = (uint8_t *)malloc(2 * n + 16);
    if (rans_out == NULL) {
        free(symbols);
        free(counts);
        free(freq);
        free(cum);
        return 0;
    }
    rans_len = zvx_rans_encode(symbols, n, freq, cum, rans_out,
                               2 * n + 16);
    free(symbols);
    if (rans_len == 0) {
        free(counts);
        free(freq);
        free(cum);
        free(rans_out);
        return 0;
    }
    for (s = 0; s < nsyms; s++) {
        if (freq[s] != 0)
            count++;
    }
    coded_len = 9 + 2 + (size_t)count * 6 + rans_len;

    if (coded_len >= raw_len) {
        /* Raw fallback: never store a tile larger than raw. */
        write_raw_tile(ctx, tx0, ty0, tw, th, out);
        free(counts);
        free(freq);
        free(cum);
        free(rans_out);
        return raw_len;
    }

    write_u32le(out, tw);
    write_u32le(out + 4, th);
    out[8] = 0x00;
    write_u16le(out + 9, (uint16_t)count);
    {
        size_t pos = 11;
        for (s = 0; s < nsyms; s++) {
            if (freq[s] == 0)
                continue;
            write_u32le(out + pos, (uint32_t)s);
            write_u16le(out + pos + 4, freq[s]);
            pos += 6;
        }
        memcpy(out + pos, rans_out, rans_len);
    }
    free(counts);
    free(freq);
    free(cum);
    free(rans_out);
    return coded_len;
}

/* One tile decode job (shared by the serial and threaded paths). */
typedef struct {
    const uint8_t *data;
    size_t len;
    frame_ctx ctx;              /* planes are the OUTPUT planes */
    uint32_t tx0, ty0, tw, th;
    int result;
} tile_job;

static void decode_tile_job(tile_job *job)
{
    const uint8_t *data = job->data;
    size_t len = job->len;
    frame_ctx *ctx = &job->ctx;
    uint32_t tw, th, n, lx, ly;
    uint8_t flags;
    int ch;

    job->result = -1;
    if (len < 9)
        return;
    tw = read_u32le(data);
    th = read_u32le(data + 4);
    if (tw != job->tw || th != job->th)
        return;
    flags = data[8];
    n = tw * th * (uint32_t)ctx->nch;

    if (flags & 0x01) {
        /* Raw samples. */
        int sb = sample_bytes_of(ctx->bit_depth);
        if (len != 9 + n * (size_t)sb)
            return;
        for (ly = 0; ly < th; ly++) {
            for (lx = 0; lx < tw; lx++) {
                for (ch = 0; ch < ctx->nch; ch++) {
                    size_t src = 9 + (((size_t)ly * tw + lx) *
                                      (size_t)ctx->nch +
                                      (size_t)ch) * (size_t)sb;
                    uint16_t v = sb == 1
                                     ? data[src]
                                     : read_u16le(data + src);
                    ((uint16_t *)ctx->planes[ch])
                        [(size_t)(job->ty0 + ly) *
                             ctx->strides[ch] +
                         job->tx0 + lx] = v;
                }
            }
        }
        job->result = 0;
        return;
    }
    if (flags != 0x00)
        return;

    /* Coded: frequency table + rANS stream. */
    {
        int nsyms = nsyms_of(ctx->bit_depth);
        uint16_t *freq, *cum;
        uint32_t *slot_table, *symbols;
        const uint8_t *rans_data;
        size_t rans_len, idx = 0;
        int count, e;
        uint32_t sum = 0;

        if (len < 11)
            return;
        count = read_u16le(data + 9);
        if (count <= 0 || len < 11 + (size_t)count * 6)
            return;
        freq = (uint16_t *)calloc((size_t)nsyms, sizeof(uint16_t));
        cum = (uint16_t *)malloc((size_t)nsyms * sizeof(uint16_t));
        slot_table = (uint32_t *)malloc(ZVX_RANS_PROB_SIZE *
                                        sizeof(uint32_t));
        if (freq == NULL || cum == NULL || slot_table == NULL) {
            free(freq);
            free(cum);
            free(slot_table);
            return;
        }
        for (e = 0; e < count; e++) {
            uint32_t sym = read_u32le(data + 11 + (size_t)e * 6);
            uint16_t f = read_u16le(data + 11 + (size_t)e * 6 + 4);
            if (sym >= (uint32_t)nsyms || f == 0 || freq[sym] != 0) {
                free(freq);
                free(cum);
                free(slot_table);
                return;
            }
            freq[sym] = f;
            sum += f;
        }
        if (sum != ZVX_RANS_PROB_SIZE) {
            free(freq);
            free(cum);
            free(slot_table);
            return;
        }
        zvx_rans_build_tables(freq, nsyms, cum, slot_table);

        rans_data = data + 11 + (size_t)count * 6;
        rans_len = len - (11 + (size_t)count * 6);
        symbols = (uint32_t *)malloc(n * sizeof(uint32_t));
        if (symbols == NULL) {
            free(freq);
            free(cum);
            free(slot_table);
            return;
        }
        if (zvx_rans_decode(rans_data, rans_len, freq, cum,
                            slot_table, symbols, n) != 0) {
            free(freq);
            free(cum);
            free(slot_table);
            free(symbols);
            return;
        }
        free(freq);
        free(cum);
        free(slot_table);

        /* Reconstruct the tile pixels. */
        {
            uint32_t bw = (ctx->w + BLOCK_SIZE - 1) / BLOCK_SIZE;
            int max_val = (1 << ctx->bit_depth) - 1;
            for (ly = 0; ly < th; ly++) {
                for (lx = 0; lx < tw; lx++) {
                    uint32_t x = job->tx0 + lx, y = job->ty0 + ly;
                    uint32_t bx = x / BLOCK_SIZE, by = y / BLOCK_SIZE;
                    size_t blk = (size_t)by * bw + bx;
                    int inter = (ctx->ref[0] != NULL &&
                                 ctx->modes != NULL &&
                                 ctx->modes[blk] != 0);
                    for (ch = 0; ch < ctx->nch; ch++) {
                        int pred, v;
                        if (inter) {
                            pred = mc_sample(ctx->ref, ctx->ref_strides,
                                             ctx->w, ctx->h, (int)x,
                                             (int)y, ctx->mvs[blk * 2],
                                             ctx->mvs[blk * 2 + 1], ch);
                        } else {
                            int a = (lx > 0)
                                        ? px_at(ctx->planes, ctx->strides,
                                                x - 1, y, ch)
                                        : 0;
                            int b = (ly > 0)
                                        ? px_at(ctx->planes, ctx->strides,
                                                x, y - 1, ch)
                                        : 0;
                            int c = (lx > 0 && ly > 0)
                                        ? px_at(ctx->planes, ctx->strides,
                                                x - 1, y - 1, ch)
                                        : 0;
                            pred = med_predict(a, b, c);
                        }
                        v = pred + unzigzag(symbols[idx++]);
                        if (v < 0 || v > max_val) {
                            free(symbols);
                            return;
                        }
                        ((uint16_t *)ctx->planes[ch])
                            [(size_t)y * ctx->strides[ch] + x] =
                            (uint16_t)v;
                    }
                }
            }
        }
        free(symbols);
    }
    job->result = 0;
}

/* Threaded tile decoding. */

typedef struct {
    tile_job *jobs;
    size_t count;
    _Atomic size_t *next;
} thread_arg;

static void *decode_thread(void *arg)
{
    thread_arg *a = (thread_arg *)arg;
    size_t i;
    while ((i = atomic_fetch_add_explicit(a->next, 1,
                                          memory_order_relaxed)) <
           a->count)
        decode_tile_job(&a->jobs[i]);
    return NULL;
}

static int decode_tiles(tile_job *jobs, size_t ntiles)
{
    long max_threads = default_thread_count();
    const char *env = getenv("ZVX_THREADS");
    size_t t, i;
    int rc = 0;

    if (env != NULL) {
        char *end = NULL;
        long v = strtol(env, &end, 10);
        if (end != env && v >= 1 && v <= 64)
            max_threads = v;
    }
    if (ntiles <= 1 || max_threads <= 1) {
        for (i = 0; i < ntiles; i++) {
            decode_tile_job(&jobs[i]);
            if (jobs[i].result != 0)
                rc = -1;
        }
        return rc;
    }

    t = ntiles < (size_t)max_threads ? ntiles : (size_t)max_threads;
    _Atomic size_t next = 0;
    {
        pthread_t *threads = (pthread_t *)malloc(t * sizeof(pthread_t));
        thread_arg *args = (thread_arg *)malloc(t * sizeof(thread_arg));
        int *alive = (int *)calloc(t, sizeof(int));
        if (threads == NULL || args == NULL || alive == NULL) {
            free(threads);
            free(args);
            free(alive);
            for (i = 0; i < ntiles; i++) {
                decode_tile_job(&jobs[i]);
                if (jobs[i].result != 0)
                    rc = -1;
            }
            return rc;
        }
        for (i = 0; i < t; i++) {
            args[i].jobs = jobs;
            args[i].next = &next;
            args[i].count = ntiles;
            if (pthread_create(&threads[i], NULL, decode_thread,
                               &args[i]) == 0)
                alive[i] = 1;
        }
        for (i = 0; i < t; i++) {
            if (alive[i])
                pthread_join(threads[i], NULL);
            else {
                size_t j;
                while ((j = atomic_fetch_add_explicit(
                        &next, 1,
                        memory_order_relaxed)) < ntiles)
                    decode_tile_job(&jobs[j]);
            }
        }
        free(threads);
        free(args);
        free(alive);
    }
    for (i = 0; i < ntiles; i++) {
        if (jobs[i].result != 0)
            rc = -1;
    }
    return rc;
}

/* ------------------------------------------------------------------ */
/* Threaded encode helpers.                                           */
/*                                                                    */
/* Both encode stages are embarrassingly parallel and deterministic:  */
/* every block/tile reads the (read-only) planes and reference and    */
/* writes only its own output, so running them on several threads    */
/* yields byte-identical output for any thread count. The pattern    */
/* mirrors decode_tiles above: dynamic job grab, serial fallback  */
/* when threads == 1, a single item, allocation failure, or a failed  */
/* pthread_create (that worker's items then run serially).            */
/* ------------------------------------------------------------------ */

static long env_thread_count(void)
{
    long max_threads = default_thread_count();
    const char *env = getenv("ZVX_THREADS");

    if (env != NULL) {
        char *end = NULL;
        long v = strtol(env, &end, 10);
        if (end != env && v >= 1 && v <= 64)
            max_threads = v;
    }
    return max_threads;
}

typedef void (*work_fn)(void *ctx, size_t idx);

typedef struct {
    void *ctx;
    work_fn fn;
    size_t count;
    _Atomic size_t *next;
} stride_arg;

static void *stride_thread(void *arg)
{
    stride_arg *a = (stride_arg *)arg;
    size_t i;
    while ((i = atomic_fetch_add_explicit(a->next, 1,
                                          memory_order_relaxed)) <
           a->count)
        a->fn(a->ctx, i);
    return NULL;
}

/* Run fn(ctx, i) for i in [0, count) across worker threads. */
static void run_parallel(void *ctx, work_fn fn, size_t count)
{
    long max_threads = env_thread_count();
    size_t t, i;

    if (count <= 1 || max_threads <= 1) {
        for (i = 0; i < count; i++)
            fn(ctx, i);
        return;
    }

    t = count < (size_t)max_threads ? count : (size_t)max_threads;
    _Atomic size_t next = 0;
    {
        pthread_t *threads = (pthread_t *)malloc(t * sizeof(pthread_t));
        stride_arg *args = (stride_arg *)malloc(t * sizeof(stride_arg));
        int *alive = (int *)calloc(t, sizeof(int));
        if (threads == NULL || args == NULL || alive == NULL) {
            free(threads);
            free(args);
            free(alive);
            for (i = 0; i < count; i++)
                fn(ctx, i);
            return;
        }
        for (i = 0; i < t; i++) {
            args[i].ctx = ctx;
            args[i].fn = fn;
            args[i].next = &next;
            args[i].count = count;
            if (pthread_create(&threads[i], NULL, stride_thread,
                               &args[i]) == 0)
                alive[i] = 1;
        }
        for (i = 0; i < t; i++) {
            if (alive[i])
                pthread_join(threads[i], NULL);
            else {
                size_t j;
                while ((j = atomic_fetch_add_explicit(
                        &next, 1,
                        memory_order_relaxed)) < count)
                    fn(ctx, j);
            }
        }
        free(threads);
        free(args);
        free(alive);
    }
}

/* Mode-decision job: one 16x16 block. */
typedef struct {
    const uint16_t *planes[4];
    uint32_t strides[4];
    const uint16_t *ref[4];
    uint32_t ref_strides[4];
    uint8_t *modes;
    int16_t *mvs;
    uint32_t w, h;
    int nch;
    uint32_t bw, bh;
} mode_ctx;

static void mode_decision_fn(void *vctx, size_t blk)
{
    mode_ctx *a = (mode_ctx *)vctx;
    uint32_t bx = (uint32_t)(blk % a->bw);
    uint32_t by = (uint32_t)(blk / a->bw);
    uint32_t tx0 = (bx * BLOCK_SIZE / TILE_SIZE) * TILE_SIZE;
    uint32_t ty0 = (by * BLOCK_SIZE / TILE_SIZE) * TILE_SIZE;
    uint32_t sad_intra = block_sad_intra(a->planes, a->strides, a->w,
                                         a->h, a->nch, bx, by, tx0, ty0);
    int mx, my;
    uint32_t sad_inter = motion_search(a->planes, a->strides, a->ref,
                                       a->ref_strides, a->w, a->h, a->nch,
                                       bx, by, &mx, &my);
    if (sad_inter < sad_intra) {
        a->modes[blk] = 1;
        a->mvs[blk * 2] = (int16_t)mx;
        a->mvs[blk * 2 + 1] = (int16_t)my;
    } else {
        a->modes[blk] = 0;
        a->mvs[blk * 2] = 0;
        a->mvs[blk * 2 + 1] = 0;
    }
}

/* Tile-encode job: one tile, coded into its own scratch buffer. */
typedef struct {
    frame_ctx ctx;
    uint32_t tx0, ty0, tw, th;
    uint8_t *scratch;
    size_t scratch_cap;
    size_t result;
} tile_enc_job;

static void tile_encode_fn(void *vctx, size_t idx)
{
    tile_enc_job *jobs = (tile_enc_job *)vctx;
    tile_enc_job *job = &jobs[idx];
    job->result = tile_encode(&job->ctx, job->tx0, job->ty0, job->tw,
                              job->th, job->scratch, job->scratch_cap);
}

/* ------------------------------------------------------------------ */
/* Frame encode / decode.                                             */
/* ------------------------------------------------------------------ */

size_t zvx_codec3_encode_frame(const uint16_t *planes[4],
                               const uint32_t strides[4],
                               const uint16_t *ref_planes[4],
                               int keyframe, uint32_t w, uint32_t h,
                               int bit_depth, int has_alpha,
                               uint8_t *out, size_t out_cap)
{
    int predicted;
    uint32_t bw, bh, nblocks;
    uint8_t *modes = NULL;
    int16_t *mvs = NULL;
    size_t pos = 0, need;
    frame_ctx ctx;
    int nch;

    if (planes == NULL || planes[0] == NULL || planes[1] == NULL ||
        planes[2] == NULL || out == NULL || !dims_valid(w, h) ||
        !depth_valid(bit_depth))
        return 0;
    if (has_alpha && planes[3] == NULL)
        return 0;
    if (strides[0] < w || strides[1] < w || strides[2] < w)
        return 0;
    if (has_alpha && strides[3] < w)
        return 0;
    need = zvx_codec3_max_size(w, h, has_alpha);
    if (need == 0 || out_cap < need)
        return 0;

    nch = channels_of(has_alpha);
    predicted = (!keyframe && ref_planes != NULL && ref_planes[0] != NULL);
    bw = (w + BLOCK_SIZE - 1) / BLOCK_SIZE;
    bh = (h + BLOCK_SIZE - 1) / BLOCK_SIZE;
    nblocks = bw * bh;

    memset(&ctx, 0, sizeof(ctx));
    ctx.planes[0] = planes[0];
    ctx.planes[1] = planes[1];
    ctx.planes[2] = planes[2];
    ctx.planes[3] = planes[3];
    ctx.strides[0] = strides[0];
    ctx.strides[1] = strides[1];
    ctx.strides[2] = strides[2];
    ctx.strides[3] = strides[3];
    ctx.w = w;
    ctx.h = h;
    ctx.nch = nch;
    ctx.bit_depth = bit_depth;

    if (predicted) {
        modes = (uint8_t *)malloc(nblocks);
        mvs = (int16_t *)malloc(nblocks * 2 * sizeof(int16_t));
        if (modes == NULL || mvs == NULL) {
            free(modes);
            free(mvs);
            return 0;
        }
        ctx.ref[0] = ref_planes[0];
        ctx.ref[1] = ref_planes[1];
        ctx.ref[2] = ref_planes[2];
        ctx.ref[3] = ref_planes[3];
        ctx.ref_strides[0] = strides[0];
        ctx.ref_strides[1] = strides[1];
        ctx.ref_strides[2] = strides[2];
        ctx.ref_strides[3] = strides[3];
        ctx.modes = modes;
        ctx.mvs = mvs;
        {
            mode_ctx mc;
            mc.planes[0] = planes[0];
            mc.planes[1] = planes[1];
            mc.planes[2] = planes[2];
            mc.planes[3] = planes[3];
            mc.strides[0] = strides[0];
            mc.strides[1] = strides[1];
            mc.strides[2] = strides[2];
            mc.strides[3] = strides[3];
            mc.ref[0] = ref_planes[0];
            mc.ref[1] = ref_planes[1];
            mc.ref[2] = ref_planes[2];
            mc.ref[3] = ref_planes[3];
            mc.ref_strides[0] = strides[0];
            mc.ref_strides[1] = strides[1];
            mc.ref_strides[2] = strides[2];
            mc.ref_strides[3] = strides[3];
            mc.modes = modes;
            mc.mvs = mvs;
            mc.w = w;
            mc.h = h;
            mc.nch = nch;
            mc.bw = bw;
            mc.bh = bh;
            run_parallel(&mc, mode_decision_fn, nblocks);
        }
    }

    write_u32le(out, w);
    write_u32le(out + 4, h);
    out[8] = predicted ? 0x01 : 0x00;
    out[9] = (uint8_t)bit_depth;
    out[10] = has_alpha ? 0x01 : 0x00;
    out[11] = 0;
    pos = 12;

    if (predicted) {
        size_t blk;
        for (blk = 0; blk < nblocks; blk++) {
            if (pos >= out_cap)
                goto fail;
            out[pos++] = modes[blk];
            if (modes[blk] != 0) {
                if (write_uvarint(out, out_cap, &pos,
                                  zigzag(mvs[blk * 2])) != 0 ||
                    write_uvarint(out, out_cap, &pos,
                                  zigzag(mvs[blk * 2 + 1])) != 0)
                    goto fail;
            }
        }
    }

    {
        size_t ntiles = (size_t)tile_cols(w) * tile_rows(h);
        size_t t;
        tile_enc_job *jobs =
            (tile_enc_job *)malloc(ntiles * sizeof(tile_enc_job));
        if (jobs == NULL)
            goto fail;
        for (t = 0; t < ntiles; t++) {
            uint32_t tx = (uint32_t)(t % tile_cols(w));
            uint32_t ty = (uint32_t)(t / tile_cols(w));
            uint32_t tx0 = tx * TILE_SIZE, ty0 = ty * TILE_SIZE;
            uint32_t tw = w - tx0 < TILE_SIZE ? w - tx0 : TILE_SIZE;
            uint32_t th = h - ty0 < TILE_SIZE ? h - ty0 : TILE_SIZE;
            size_t raw_len = 9 + (size_t)tw * th * (size_t)nch *
                             (size_t)sample_bytes_of(bit_depth);
            jobs[t].ctx = ctx;
            jobs[t].tx0 = tx0;
            jobs[t].ty0 = ty0;
            jobs[t].tw = tw;
            jobs[t].th = th;
            jobs[t].scratch = (uint8_t *)malloc(raw_len);
            jobs[t].scratch_cap = raw_len;
            jobs[t].result = 0;
            if (jobs[t].scratch == NULL) {
                size_t u;
                for (u = 0; u < t; u++)
                    free(jobs[u].scratch);
                free(jobs);
                goto fail;
            }
        }
        /* Tiles code in parallel into their scratch buffers; the
         * length-prefixed assembly below stays serial and in tile
         * order, so the frame bytes are identical to the serial
         * encoder. */
        run_parallel(jobs, tile_encode_fn, ntiles);
        for (t = 0; t < ntiles; t++) {
            size_t tlen = jobs[t].result;
            if (tlen == 0 || pos + 4 + tlen > out_cap) {
                size_t u;
                for (u = 0; u < ntiles; u++)
                    free(jobs[u].scratch);
                free(jobs);
                goto fail;
            }
            write_u32le(out + pos, (uint32_t)tlen);
            memcpy(out + pos + 4, jobs[t].scratch, tlen);
            pos += 4 + tlen;
        }
        for (t = 0; t < ntiles; t++)
            free(jobs[t].scratch);
        free(jobs);
    }

    free(modes);
    free(mvs);
    return pos;

fail:
    free(modes);
    free(mvs);
    return 0;
}

int zvx_codec3_decode_frame(const uint8_t *data, size_t len,
                            const uint16_t *ref_planes[4],
                            uint16_t *planes[4],
                            const uint32_t strides[4],
                            uint32_t w, uint32_t h,
                            int bit_depth, int has_alpha)
{
    uint32_t pw, ph;
    int predicted;
    size_t pos = 12;
    uint32_t bw, bh, nblocks;
    uint8_t *modes = NULL;
    int16_t *mvs = NULL;
    tile_job *jobs = NULL;
    size_t ntiles, t = 0;
    uint32_t ty, tx;
    frame_ctx ctx;
    int rc = -1;

    if (data == NULL || planes == NULL || planes[0] == NULL ||
        planes[1] == NULL || planes[2] == NULL ||
        !dims_valid(w, h) || !depth_valid(bit_depth) || len < 12)
        return -1;
    if (has_alpha && planes[3] == NULL)
        return -1;
    if (strides[0] < w || strides[1] < w || strides[2] < w)
        return -1;
    if (has_alpha && strides[3] < w)
        return -1;
    pw = read_u32le(data);
    ph = read_u32le(data + 4);
    if (pw != w || ph != h)
        return -1;
    predicted = (data[8] & 0x01) != 0;
    if ((data[8] & 0xfe) != 0)
        return -1;
    if (data[9] != (uint8_t)bit_depth)
        return -1;
    if (data[10] != (has_alpha ? 0x01 : 0x00))
        return -1;
    if (data[11] != 0)
        return -1;
    if (predicted && (ref_planes == NULL || ref_planes[0] == NULL))
        return -1;

    memset(&ctx, 0, sizeof(ctx));
    ctx.planes[0] = planes[0];
    ctx.planes[1] = planes[1];
    ctx.planes[2] = planes[2];
    ctx.planes[3] = planes[3];
    ctx.strides[0] = strides[0];
    ctx.strides[1] = strides[1];
    ctx.strides[2] = strides[2];
    ctx.strides[3] = strides[3];
    ctx.w = w;
    ctx.h = h;
    ctx.nch = channels_of(has_alpha);
    ctx.bit_depth = bit_depth;

    bw = (w + BLOCK_SIZE - 1) / BLOCK_SIZE;
    bh = (h + BLOCK_SIZE - 1) / BLOCK_SIZE;
    nblocks = bw * bh;

    if (predicted) {
        size_t blk;
        modes = (uint8_t *)malloc(nblocks);
        mvs = (int16_t *)malloc(nblocks * 2 * sizeof(int16_t));
        if (modes == NULL || mvs == NULL)
            goto done;
        ctx.ref[0] = ref_planes[0];
        ctx.ref[1] = ref_planes[1];
        ctx.ref[2] = ref_planes[2];
        ctx.ref[3] = ref_planes[3];
        ctx.ref_strides[0] = strides[0];
        ctx.ref_strides[1] = strides[1];
        ctx.ref_strides[2] = strides[2];
        ctx.ref_strides[3] = strides[3];
        ctx.modes = modes;
        ctx.mvs = mvs;
        for (blk = 0; blk < nblocks; blk++) {
            uint32_t zx, zy;
            if (pos >= len)
                goto done;
            modes[blk] = data[pos++];
            if (modes[blk] > 1)
                goto done;
            if (modes[blk] != 0) {
                if (read_uvarint(data, len, &pos, &zx) != 0 ||
                    read_uvarint(data, len, &pos, &zy) != 0)
                    goto done;
                /* Reject before the int16 cast: a huge varint
                 * would wrap into the legal range. Legal MVs
                 * are in [-65, 65], so zigzag values <= 130. */
                if (zx > 130 || zy > 130)
                    goto done;
                mvs[blk * 2] = (int16_t)unzigzag(zx);
                mvs[blk * 2 + 1] = (int16_t)unzigzag(zy);
                if (mvs[blk * 2] < -65 || mvs[blk * 2] > 65 ||
                    mvs[blk * 2 + 1] < -65 || mvs[blk * 2 + 1] > 65)
                    goto done;
            } else {
                mvs[blk * 2] = 0;
                mvs[blk * 2 + 1] = 0;
            }
        }
    }

    ntiles = (size_t)tile_cols(w) * tile_rows(h);
    jobs = (tile_job *)malloc(ntiles * sizeof(tile_job));
    if (jobs == NULL)
        goto done;
    for (ty = 0; ty < tile_rows(h); ty++) {
        for (tx = 0; tx < tile_cols(w); tx++) {
            uint32_t tlen;
            if (pos + 4 > len)
                goto done;
            tlen = read_u32le(data + pos);
            pos += 4;
            if (tlen > len - pos)
                goto done;
            jobs[t].data = data + pos;
            jobs[t].len = tlen;
            jobs[t].ctx = ctx;
            jobs[t].tx0 = tx * TILE_SIZE;
            jobs[t].ty0 = ty * TILE_SIZE;
            jobs[t].tw = w - tx * TILE_SIZE < TILE_SIZE
                             ? w - tx * TILE_SIZE
                             : TILE_SIZE;
            jobs[t].th = h - ty * TILE_SIZE < TILE_SIZE
                             ? h - ty * TILE_SIZE
                             : TILE_SIZE;
            jobs[t].result = -1;
            pos += tlen;
            t++;
        }
    }
    if (pos != len)
        goto done;

    rc = decode_tiles(jobs, ntiles);

done:
    free(jobs);
    free(modes);
    free(mvs);
    return rc;
}
