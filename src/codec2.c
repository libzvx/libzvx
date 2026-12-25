/* codec2.c - v2 frame codec: tiles, inter prediction, rANS.
 *
 * A frame is split into independent 512x512 tiles. Each tile codes
 * its residuals (MED intra prediction, or motion-compensated
 * prediction for inter blocks) with rANS over the 511 zigzag
 * residuals, using a per-tile frequency table. A tile whose coded
 * form is not smaller than raw is stored raw instead.
 */
#include "codec2.h"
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

/* Same sanity limits as the v1 codec. */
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

/* Unsigned LEB128. Returns 0 on success, -1 when out of space. */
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

static int pixel_at(const uint8_t *rgb, uint32_t w, uint32_t x,
                    uint32_t y, int ch)
{
    return rgb[((size_t)y * w + x) * 3 + (size_t)ch];
}

/* Tile grid helpers. */
static uint32_t tile_cols(uint32_t w)
{
    return (w + TILE_SIZE - 1) / TILE_SIZE;
}

static uint32_t tile_rows(uint32_t h)
{
    return (h + TILE_SIZE - 1) / TILE_SIZE;
}

static int dims_valid(uint32_t w, uint32_t h)
{
    if (w == 0 || h == 0 || w > ZVX_MAX_DIM || h > ZVX_MAX_DIM)
        return 0;
    if ((uint64_t)w * h > ZVX_MAX_PIXELS)
        return 0;
    return 1;
}

size_t zvx_codec2_max_size(uint32_t w, uint32_t h)
{
    uint64_t blocks, tiles, total;

    if (!dims_valid(w, h))
        return 0;
    blocks = (uint64_t)((w + BLOCK_SIZE - 1) / BLOCK_SIZE) *
             ((h + BLOCK_SIZE - 1) / BLOCK_SIZE);
    tiles = (uint64_t)tile_cols(w) * tile_rows(h);
    total = 9 + blocks * 5 + tiles * (4 + 9) + (uint64_t)w * h * 3;
    if (total > (uint64_t)SIZE_MAX)
        return 0;
    return (size_t)total;
}

/* ------------------------------------------------------------------ */
/* Motion compensation.                                               */
/* ------------------------------------------------------------------ */

/* Reference sample with edge clamping. */
static int ref_sample(const uint8_t *ref, uint32_t w, uint32_t h,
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
    return ref[((size_t)y * w + (uint32_t)x) * 3 + (size_t)ch];
}

/* Motion-compensated sample: mx, my are in half-pel units. */
static int mc_sample(const uint8_t *ref, uint32_t w, uint32_t h,
                     int x, int y, int mx, int my, int ch)
{
    int ix = mx >> 1, iy = my >> 1;
    int fx = mx & 1, fy = my & 1;
    int a = ref_sample(ref, w, h, x + ix, y + iy, ch);

    if (!fx && !fy)
        return a;
    if (fx && !fy) {
        int b = ref_sample(ref, w, h, x + ix + 1, y + iy, ch);
        return (a + b + 1) / 2;
    }
    if (!fx && fy) {
        int b = ref_sample(ref, w, h, x + ix, y + iy + 1, ch);
        return (a + b + 1) / 2;
    }
    {
        int b = ref_sample(ref, w, h, x + ix + 1, y + iy, ch);
        int c = ref_sample(ref, w, h, x + ix, y + iy + 1, ch);
        int d = ref_sample(ref, w, h, x + ix + 1, y + iy + 1, ch);
        return (a + b + c + d + 2) / 4;
    }
}

/* SAD of one block between the current frame and the reference
 * shifted by integer (dx, dy). Only in-frame pixels count. */
static uint32_t block_sad(const uint8_t *cur, const uint8_t *ref,
                          uint32_t w, uint32_t h,
                          uint32_t bx, uint32_t by, int dx, int dy)
{
    uint32_t x0 = bx * BLOCK_SIZE, y0 = by * BLOCK_SIZE;
    uint32_t x1 = x0 + BLOCK_SIZE < w ? x0 + BLOCK_SIZE : w;
    uint32_t y1 = y0 + BLOCK_SIZE < h ? y0 + BLOCK_SIZE : h;
    uint32_t x, y, sad = 0;
    int ch;

    for (y = y0; y < y1; y++) {
        for (x = x0; x < x1; x++) {
            for (ch = 0; ch < 3; ch++) {
                int d = pixel_at(cur, w, x, y, ch) -
                        ref_sample(ref, w, h, (int)x + dx, (int)y + dy,
                                   ch);
                sad += (uint32_t)(d < 0 ? -d : d);
            }
        }
    }
    return sad;
}

/* SAD with a half-pel motion vector (mx, my in half-pel units). */
static uint32_t block_sad_hp(const uint8_t *cur, const uint8_t *ref,
                             uint32_t w, uint32_t h,
                             uint32_t bx, uint32_t by, int mx, int my)
{
    uint32_t x0 = bx * BLOCK_SIZE, y0 = by * BLOCK_SIZE;
    uint32_t x1 = x0 + BLOCK_SIZE < w ? x0 + BLOCK_SIZE : w;
    uint32_t y1 = y0 + BLOCK_SIZE < h ? y0 + BLOCK_SIZE : h;
    uint32_t x, y, sad = 0;
    int ch;

    for (y = y0; y < y1; y++) {
        for (x = x0; x < x1; x++) {
            for (ch = 0; ch < 3; ch++) {
                int d = pixel_at(cur, w, x, y, ch) -
                        mc_sample(ref, w, h, (int)x, (int)y, mx, my, ch);
                sad += (uint32_t)(d < 0 ? -d : d);
            }
        }
    }
    return sad;
}

/* SAD of MED intra prediction for one block, with neighbours
 * limited to the tile (tx0, ty0, tw, th). */
static uint32_t block_sad_intra(const uint8_t *cur, uint32_t w,
                                uint32_t h, uint32_t bx, uint32_t by,
                                uint32_t tx0, uint32_t ty0,
                                uint32_t tw, uint32_t th)
{
    uint32_t x0 = bx * BLOCK_SIZE, y0 = by * BLOCK_SIZE;
    uint32_t x1 = x0 + BLOCK_SIZE < w ? x0 + BLOCK_SIZE : w;
    uint32_t y1 = y0 + BLOCK_SIZE < h ? y0 + BLOCK_SIZE : h;
    uint32_t x, y, sad = 0;
    int ch;

    for (y = y0; y < y1; y++) {
        for (x = x0; x < x1; x++) {
            for (ch = 0; ch < 3; ch++) {
                int a = (x > tx0) ? pixel_at(cur, w, x - 1, y, ch) : 0;
                int b = (y > ty0) ? pixel_at(cur, w, x, y - 1, ch) : 0;
                int c = (x > tx0 && y > ty0)
                            ? pixel_at(cur, w, x - 1, y - 1, ch)
                            : 0;
                int d = pixel_at(cur, w, x, y, ch) -
                        med_predict(a, b, c);
                sad += (uint32_t)(d < 0 ? -d : d);
            }
        }
    }
    (void)tw;
    (void)th;
    return sad;
}

/* Diamond-style search for the best integer motion vector of a
 * block, then half-pel refinement. Returns the best SAD. */
static uint32_t motion_search(const uint8_t *cur, const uint8_t *ref,
                              uint32_t w, uint32_t h,
                              uint32_t bx, uint32_t by,
                              int *out_mx, int *out_my)
{
    int dx = 0, dy = 0, step = MV_RANGE / 2;
    uint32_t best = block_sad(cur, ref, w, h, bx, by, 0, 0);
    static const int nb[8][2] = { { -1, -1 }, { 0, -1 }, { 1, -1 },
                                  { -1, 0 },  { 1, 0 },
                                  { -1, 1 },  { 0, 1 },  { 1, 1 } };
    int i;

    while (step >= 1) {
        int improved = 0;
        for (i = 0; i < 8; i++) {
            int ndx = dx + nb[i][0] * step;
            int ndy = dy + nb[i][1] * step;
            uint32_t s;
            if (ndx < -MV_RANGE || ndx > MV_RANGE ||
                ndy < -MV_RANGE || ndy > MV_RANGE)
                continue;
            s = block_sad(cur, ref, w, h, bx, by, ndx, ndy);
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

    /* Half-pel refinement around the integer best. */
    *out_mx = dx * 2;
    *out_my = dy * 2;
    for (i = 0; i < 8; i++) {
        int mx = dx * 2 + nb[i][0];
        int my = dy * 2 + nb[i][1];
        uint32_t s;
        if (mx < -(MV_RANGE * 2 + 1) || mx > MV_RANGE * 2 + 1 ||
            my < -(MV_RANGE * 2 + 1) || my > MV_RANGE * 2 + 1)
            continue;
        s = block_sad_hp(cur, ref, w, h, bx, by, mx, my);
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

/* Compute the residual symbols of one tile. symbols must hold
 * tw*th*3 entries. modes/mvs cover the whole frame; ref is NULL
 * for keyframes (all intra). MED neighbours stop at tile edges. */
static void tile_residuals(const uint8_t *rgb, const uint8_t *ref,
                           const uint8_t *modes, const int16_t *mvs,
                           uint32_t w, uint32_t h,
                           uint32_t tx0, uint32_t ty0,
                           uint32_t tw, uint32_t th, uint32_t *symbols)
{
    uint32_t bw = (w + BLOCK_SIZE - 1) / BLOCK_SIZE;
    uint32_t lx, ly;
    size_t idx = 0;
    int ch;

    for (ly = 0; ly < th; ly++) {
        for (lx = 0; lx < tw; lx++) {
            uint32_t x = tx0 + lx, y = ty0 + ly;
            uint32_t bx = x / BLOCK_SIZE, by = y / BLOCK_SIZE;
            size_t blk = (size_t)by * bw + bx;
            int inter = (ref != NULL && modes != NULL &&
                         modes[blk] != 0);
            for (ch = 0; ch < 3; ch++) {
                int pred, r;
                if (inter) {
                    pred = mc_sample(ref, w, h, (int)x, (int)y,
                                     mvs[blk * 2], mvs[blk * 2 + 1],
                                     ch);
                } else {
                    int a = (lx > 0)
                                ? pixel_at(rgb, w, x - 1, y, ch)
                                : 0;
                    int b = (ly > 0)
                                ? pixel_at(rgb, w, x, y - 1, ch)
                                : 0;
                    int c = (lx > 0 && ly > 0)
                                ? pixel_at(rgb, w, x - 1, y - 1, ch)
                                : 0;
                    pred = med_predict(a, b, c);
                }
                r = pixel_at(rgb, w, x, y, ch) - pred;
                symbols[idx++] = zigzag(r);
            }
        }
    }
}

/* Encode one tile. out must hold 9 + tw*th*3 bytes (the raw size).
 * Returns the tile length, or 0 on failure. */
static size_t tile_encode(const uint8_t *rgb, const uint8_t *ref,
                          const uint8_t *modes, const int16_t *mvs,
                          uint32_t w, uint32_t h,
                          uint32_t tx0, uint32_t ty0,
                          uint32_t tw, uint32_t th,
                          uint8_t *out, size_t out_cap)
{
    size_t n = (size_t)tw * th * 3;
    size_t raw_len = 9 + n;
    uint32_t *symbols;
    uint32_t counts[511];
    uint16_t freq[511], cum[511];
    uint8_t *rans_out;
    size_t rans_len, coded_len, i;
    int count = 0, s;
    uint32_t ly;

    if (out_cap < raw_len)
        return 0;
    symbols = (uint32_t *)malloc(n * sizeof(uint32_t));
    if (symbols == NULL)
        return 0;
    tile_residuals(rgb, ref, modes, mvs, w, h, tx0, ty0, tw, th,
                   symbols);

    memset(counts, 0, sizeof(counts));
    for (i = 0; i < n; i++)
        counts[symbols[i]]++;
    if (zvx_rans_normalize_freq(counts, 511, freq) != 0) {
        free(symbols);
        return 0;
    }
    zvx_rans_build_tables(freq, 511, cum, NULL);

    rans_out = (uint8_t *)malloc(2 * n + 16);
    if (rans_out == NULL) {
        free(symbols);
        return 0;
    }
    rans_len = zvx_rans_encode(symbols, n, freq, cum, rans_out,
                               2 * n + 16);
    free(symbols);
    if (rans_len == 0) {
        free(rans_out);
        return 0;
    }
    for (s = 0; s < 511; s++) {
        if (freq[s] != 0)
            count++;
    }
    coded_len = 9 + 2 + (size_t)count * 4 + rans_len;

    write_u32le(out, tw);
    write_u32le(out + 4, th);
    if (coded_len >= raw_len) {
        /* Raw fallback: never store a tile larger than raw. */
        out[8] = 0x01;
        for (ly = 0; ly < th; ly++) {
            memcpy(out + 9 + (size_t)ly * tw * 3,
                   rgb + ((size_t)(ty0 + ly) * w + tx0) * 3,
                   (size_t)tw * 3);
        }
        free(rans_out);
        return raw_len;
    }

    out[8] = 0x00;
    write_u16le(out + 9, (uint16_t)count);
    {
        size_t pos = 11;
        for (s = 0; s < 511; s++) {
            if (freq[s] == 0)
                continue;
            write_u16le(out + pos, (uint16_t)s);
            write_u16le(out + pos + 2, freq[s]);
            pos += 4;
        }
        memcpy(out + pos, rans_out, rans_len);
    }
    free(rans_out);
    return coded_len;
}

/* One tile decode job (shared by the serial and threaded paths). */
typedef struct {
    const uint8_t *data;
    size_t len;
    const uint8_t *ref;
    const uint8_t *modes;
    const int16_t *mvs;
    uint8_t *rgb;
    uint32_t w, h;
    uint32_t tx0, ty0, tw, th;
    int result;
} tile_job;

static void decode_tile_job(tile_job *job)
{
    const uint8_t *data = job->data;
    size_t len = job->len;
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
    n = tw * th * 3;

    if (flags & 0x01) {
        /* Raw pixels. */
        if (len != 9 + n)
            return;
        for (ly = 0; ly < th; ly++) {
            memcpy(job->rgb +
                       ((size_t)(job->ty0 + ly) * job->w + job->tx0) * 3,
                   data + 9 + (size_t)ly * tw * 3, (size_t)tw * 3);
        }
        job->result = 0;
        return;
    }
    if (flags != 0x00)
        return;

    /* Coded: frequency table + rANS stream. */
    {
        uint16_t freq[511], cum[511];
        uint32_t slot_table[ZVX_RANS_PROB_SIZE];
        uint32_t *symbols;
        const uint8_t *rans_data;
        size_t rans_len, idx = 0;
        int count, s, e;
        uint32_t sum = 0;

        if (len < 11)
            return;
        count = read_u16le(data + 9);
        if (count <= 0 || count > 511)
            return;
        if (len < 11 + (size_t)count * 4)
            return;
        memset(freq, 0, sizeof(freq));
        for (e = 0; e < count; e++) {
            int sym = read_u16le(data + 11 + (size_t)e * 4);
            uint16_t f = read_u16le(data + 11 + (size_t)e * 4 + 2);
            if (sym >= 511 || f == 0 || freq[sym] != 0)
                return;
            freq[sym] = f;
            sum += f;
        }
        if (sum != ZVX_RANS_PROB_SIZE)
            return;
        zvx_rans_build_tables(freq, 511, cum, slot_table);

        rans_data = data + 11 + (size_t)count * 4;
        rans_len = len - (11 + (size_t)count * 4);
        symbols = (uint32_t *)malloc(n * sizeof(uint32_t));
        if (symbols == NULL)
            return;
        if (zvx_rans_decode(rans_data, rans_len, freq, cum,
                            slot_table, symbols, n) != 0) {
            free(symbols);
            return;
        }

        /* Reconstruct the tile pixels. */
        {
            uint32_t bw = (job->w + BLOCK_SIZE - 1) / BLOCK_SIZE;
            for (ly = 0; ly < th; ly++) {
                for (lx = 0; lx < tw; lx++) {
                    uint32_t x = job->tx0 + lx, y = job->ty0 + ly;
                    uint32_t bx = x / BLOCK_SIZE, by = y / BLOCK_SIZE;
                    size_t blk = (size_t)by * bw + bx;
                    int inter = (job->ref != NULL &&
                                 job->modes != NULL &&
                                 job->modes[blk] != 0);
                    for (ch = 0; ch < 3; ch++) {
                        int pred, px;
                        if (inter) {
                            pred = mc_sample(job->ref, job->w, job->h,
                                             (int)x, (int)y,
                                             job->mvs[blk * 2],
                                             job->mvs[blk * 2 + 1], ch);
                        } else {
                            int a = (lx > 0)
                                        ? pixel_at(job->rgb, job->w,
                                                   x - 1, y, ch)
                                        : 0;
                            int b = (ly > 0)
                                        ? pixel_at(job->rgb, job->w,
                                                   x, y - 1, ch)
                                        : 0;
                            int c = (lx > 0 && ly > 0)
                                        ? pixel_at(job->rgb, job->w,
                                                   x - 1, y - 1, ch)
                                        : 0;
                            pred = med_predict(a, b, c);
                        }
                        px = pred + unzigzag(symbols[idx++]);
                        if (px < 0 || px > 255) {
                            free(symbols);
                            return;
                        }
                        job->rgb[((size_t)y * job->w + x) * 3 +
                                 (size_t)ch] = (uint8_t)px;
                    }
                }
            }
        }
        (void)s;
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
    size_t t, i, started = 0;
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
                               &args[i]) == 0) {
                alive[i] = 1;
                started++;
            }
        }
        for (i = 0; i < t; i++) {
            if (alive[i])
                pthread_join(threads[i], NULL);
            else {
                /* Thread failed to start: run its tiles serially. */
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
        (void)started;
    }
    for (i = 0; i < ntiles; i++) {
        if (jobs[i].result != 0)
            rc = -1;
    }
    return rc;
}

/* ------------------------------------------------------------------ */
/* Threaded frame encoding.                                           */
/*                                                                    */
/* Two parts of the encoder run in parallel: the per-block mode       */
/* decision and the per-tile encode. Both are embarrassingly          */
/* parallel (a block reads cur/ref only and writes its own modes/    */
/* mvs entries; a tile writes its own scratch buffer), and the        */
/* serial assembly keeps the output byte-identical to the serial     */
/* encoder for any thread count.                                      */
/* ------------------------------------------------------------------ */

/* ZVX_THREADS parsing, same rules as decode_tiles: 1..64,
 * default min(16, 2 * online CPUs); an out-of-range or
 * unparsable value is ignored. */
static long encode_thread_count(void)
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

/* One block's mode decision: intra vs inter, writing its own
 * modes/mvs entries. Shared by the serial and threaded paths. */
static void mode_decide_block(const uint8_t *rgb, const uint8_t *ref,
                              uint8_t *modes, int16_t *mvs,
                              uint32_t w, uint32_t h, uint32_t bw,
                              size_t blk)
{
    uint32_t bx = (uint32_t)(blk % bw);
    uint32_t by = (uint32_t)(blk / bw);
    uint32_t tx0 = (bx * BLOCK_SIZE / TILE_SIZE) * TILE_SIZE;
    uint32_t ty0 = (by * BLOCK_SIZE / TILE_SIZE) * TILE_SIZE;
    uint32_t sad_intra = block_sad_intra(rgb, w, h, bx, by,
                                         tx0, ty0, 0, 0);
    int mx, my;
    uint32_t sad_inter = motion_search(rgb, ref, w, h, bx, by,
                                       &mx, &my);

    if (sad_inter < sad_intra) {
        modes[blk] = 1;
        mvs[blk * 2] = (int16_t)mx;
        mvs[blk * 2 + 1] = (int16_t)my;
    } else {
        modes[blk] = 0;
        mvs[blk * 2] = 0;
        mvs[blk * 2 + 1] = 0;
    }
}

typedef struct {
    const uint8_t *rgb;
    const uint8_t *ref;
    uint8_t *modes;
    int16_t *mvs;
    uint32_t w, h, bw;
    size_t count;
    _Atomic size_t *next;
} mode_thread_arg;

static void *mode_thread(void *arg)
{
    mode_thread_arg *a = (mode_thread_arg *)arg;
    size_t i;

    while ((i = atomic_fetch_add_explicit(a->next, 1,
                                          memory_order_relaxed)) <
           a->count)
        mode_decide_block(a->rgb, a->ref, a->modes, a->mvs,
                          a->w, a->h, a->bw, i);
    return NULL;
}

/* Run the mode decision over all blocks, threaded when useful. */
static void mode_decision(const uint8_t *rgb, const uint8_t *ref,
                          uint8_t *modes, int16_t *mvs,
                          uint32_t w, uint32_t h, uint32_t bw,
                          size_t nblocks)
{
    long max_threads = encode_thread_count();
    size_t t, i;

    if (nblocks <= 1 || max_threads <= 1) {
        for (i = 0; i < nblocks; i++)
            mode_decide_block(rgb, ref, modes, mvs, w, h, bw, i);
        return;
    }

    t = nblocks < (size_t)max_threads ? nblocks : (size_t)max_threads;
    _Atomic size_t next = 0;
    {
        pthread_t *threads = (pthread_t *)malloc(t * sizeof(pthread_t));
        mode_thread_arg *args =
            (mode_thread_arg *)malloc(t * sizeof(mode_thread_arg));
        int *alive = (int *)calloc(t, sizeof(int));
        if (threads == NULL || args == NULL || alive == NULL) {
            free(threads);
            free(args);
            free(alive);
            for (i = 0; i < nblocks; i++)
                mode_decide_block(rgb, ref, modes, mvs, w, h, bw, i);
            return;
        }
        for (i = 0; i < t; i++) {
            args[i].rgb = rgb;
            args[i].ref = ref;
            args[i].modes = modes;
            args[i].mvs = mvs;
            args[i].w = w;
            args[i].h = h;
            args[i].bw = bw;
            args[i].next = &next;
            args[i].count = nblocks;
            if (pthread_create(&threads[i], NULL, mode_thread,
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
                        memory_order_relaxed)) < nblocks)
                    mode_decide_block(rgb, ref, modes, mvs, w, h, bw,
                                      j);
            }
        }
        free(threads);
        free(args);
        free(alive);
    }
}

/* One tile encode job: the tile is coded into its own scratch
 * buffer (raw tile size: 9 + tw*th*3 bytes, the largest a tile
 * can ever be), then assembled serially in tile order. */
typedef struct {
    const uint8_t *rgb;
    const uint8_t *ref;
    const uint8_t *modes;
    const int16_t *mvs;
    uint32_t w, h;
    uint32_t tx0, ty0, tw, th;
    uint8_t *scratch;
    size_t len; /* 0 on failure */
} tile_enc_job;

static void encode_tile_job(tile_enc_job *job)
{
    size_t raw_len = 9 + (size_t)job->tw * job->th * 3;

    job->len = tile_encode(job->rgb, job->ref, job->modes, job->mvs,
                           job->w, job->h, job->tx0, job->ty0,
                           job->tw, job->th, job->scratch, raw_len);
}

typedef struct {
    tile_enc_job *jobs;
    size_t count;
    _Atomic size_t *next;
} tile_enc_thread_arg;

static void *tile_enc_thread(void *arg)
{
    tile_enc_thread_arg *a = (tile_enc_thread_arg *)arg;
    size_t i;

    while ((i = atomic_fetch_add_explicit(a->next, 1,
                                          memory_order_relaxed)) <
           a->count)
        encode_tile_job(&a->jobs[i]);
    return NULL;
}

/* Encode all tiles into their scratch buffers, threaded when
 * useful. Returns 0 on success, -1 if any tile failed. */
static int encode_tiles_threaded(tile_enc_job *jobs, size_t ntiles)
{
    long max_threads = encode_thread_count();
    size_t t, i;
    int rc = 0;

    if (ntiles <= 1 || max_threads <= 1) {
        for (i = 0; i < ntiles; i++) {
            encode_tile_job(&jobs[i]);
            if (jobs[i].len == 0)
                rc = -1;
        }
        return rc;
    }

    t = ntiles < (size_t)max_threads ? ntiles : (size_t)max_threads;
    _Atomic size_t next = 0;
    {
        pthread_t *threads = (pthread_t *)malloc(t * sizeof(pthread_t));
        tile_enc_thread_arg *args = (tile_enc_thread_arg *)malloc(
            t * sizeof(tile_enc_thread_arg));
        int *alive = (int *)calloc(t, sizeof(int));
        if (threads == NULL || args == NULL || alive == NULL) {
            free(threads);
            free(args);
            free(alive);
            for (i = 0; i < ntiles; i++) {
                encode_tile_job(&jobs[i]);
                if (jobs[i].len == 0)
                    rc = -1;
            }
            return rc;
        }
        for (i = 0; i < t; i++) {
            args[i].jobs = jobs;
            args[i].next = &next;
            args[i].count = ntiles;
            if (pthread_create(&threads[i], NULL, tile_enc_thread,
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
                    encode_tile_job(&jobs[j]);
            }
        }
        free(threads);
        free(args);
        free(alive);
    }
    for (i = 0; i < ntiles; i++) {
        if (jobs[i].len == 0)
            rc = -1;
    }
    return rc;
}

/* ------------------------------------------------------------------ */
/* Frame encode / decode.                                             */
/* ------------------------------------------------------------------ */

size_t zvx_codec2_encode_frame(const uint8_t *rgb, const uint8_t *ref,
                               int keyframe, uint32_t w, uint32_t h,
                               uint8_t *out, size_t out_cap)
{
    int predicted;
    uint32_t bw, bh, nblocks;
    uint8_t *modes = NULL;
    int16_t *mvs = NULL;
    size_t pos = 0, need;
    uint32_t ty, tx;

    if (rgb == NULL || out == NULL || !dims_valid(w, h))
        return 0;
    need = zvx_codec2_max_size(w, h);
    if (need == 0 || out_cap < need)
        return 0;

    predicted = (!keyframe && ref != NULL);
    bw = (w + BLOCK_SIZE - 1) / BLOCK_SIZE;
    bh = (h + BLOCK_SIZE - 1) / BLOCK_SIZE;
    nblocks = bw * bh;

    if (predicted) {
        modes = (uint8_t *)malloc(nblocks);
        mvs = (int16_t *)malloc(nblocks * 2 * sizeof(int16_t));
        if (modes == NULL || mvs == NULL) {
            free(modes);
            free(mvs);
            return 0;
        }
        mode_decision(rgb, ref, modes, mvs, w, h, bw, nblocks);
    }

    write_u32le(out, w);
    write_u32le(out + 4, h);
    out[8] = predicted ? 0x01 : 0x00;
    pos = 9;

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
        size_t scratch_total = ntiles * 9 + (size_t)w * h * 3;
        tile_enc_job *jobs =
            (tile_enc_job *)malloc(ntiles * sizeof(tile_enc_job));
        uint8_t *scratch = (uint8_t *)malloc(scratch_total);
        if (jobs == NULL || scratch == NULL) {
            /* Allocation failure: fall back to the serial loop,
             * encoding straight into `out` as before. */
            free(jobs);
            free(scratch);
            for (ty = 0; ty < tile_rows(h); ty++) {
                for (tx = 0; tx < tile_cols(w); tx++) {
                    uint32_t tx0 = tx * TILE_SIZE, ty0 = ty * TILE_SIZE;
                    uint32_t tw = w - tx0 < TILE_SIZE ? w - tx0
                                                      : TILE_SIZE;
                    uint32_t th = h - ty0 < TILE_SIZE ? h - ty0
                                                      : TILE_SIZE;
                    size_t tlen;
                    if (pos + 4 > out_cap)
                        goto fail;
                    tlen = tile_encode(rgb, ref, modes, mvs, w, h,
                                       tx0, ty0, tw, th,
                                       out + pos + 4,
                                       out_cap - (pos + 4));
                    if (tlen == 0)
                        goto fail;
                    write_u32le(out + pos, (uint32_t)tlen);
                    pos += 4 + tlen;
                }
            }
        } else {
            size_t t = 0, off = 0;
            for (ty = 0; ty < tile_rows(h); ty++) {
                for (tx = 0; tx < tile_cols(w); tx++) {
                    uint32_t tx0 = tx * TILE_SIZE, ty0 = ty * TILE_SIZE;
                    uint32_t tw = w - tx0 < TILE_SIZE ? w - tx0
                                                      : TILE_SIZE;
                    uint32_t th = h - ty0 < TILE_SIZE ? h - ty0
                                                      : TILE_SIZE;
                    jobs[t].rgb = rgb;
                    jobs[t].ref = ref;
                    jobs[t].modes = modes;
                    jobs[t].mvs = mvs;
                    jobs[t].w = w;
                    jobs[t].h = h;
                    jobs[t].tx0 = tx0;
                    jobs[t].ty0 = ty0;
                    jobs[t].tw = tw;
                    jobs[t].th = th;
                    jobs[t].scratch = scratch + off;
                    jobs[t].len = 0;
                    off += 9 + (size_t)tw * th * 3;
                    t++;
                }
            }
            if (encode_tiles_threaded(jobs, ntiles) != 0) {
                free(jobs);
                free(scratch);
                goto fail;
            }
            /* Assemble serially in tile order: length prefix plus
             * the tile bytes, exactly as the serial loop did. */
            for (t = 0; t < ntiles; t++) {
                if (pos + 4 + jobs[t].len > out_cap) {
                    free(jobs);
                    free(scratch);
                    goto fail;
                }
                write_u32le(out + pos, (uint32_t)jobs[t].len);
                memcpy(out + pos + 4, jobs[t].scratch, jobs[t].len);
                pos += 4 + jobs[t].len;
            }
            free(jobs);
            free(scratch);
        }
    }

    free(modes);
    free(mvs);
    return pos;

fail:
    free(modes);
    free(mvs);
    return 0;
}

int zvx_codec2_decode_frame(const uint8_t *data, size_t len,
                            const uint8_t *ref, uint8_t *rgb,
                            uint32_t w, uint32_t h)
{
    uint32_t pw, ph;
    int predicted;
    size_t pos = 9;
    uint32_t bw, bh, nblocks;
    uint8_t *modes = NULL;
    int16_t *mvs = NULL;
    tile_job *jobs = NULL;
    size_t ntiles, t = 0;
    uint32_t ty, tx;
    int rc = -1;

    if (data == NULL || rgb == NULL || !dims_valid(w, h) || len < 9)
        return -1;
    pw = read_u32le(data);
    ph = read_u32le(data + 4);
    if (pw != w || ph != h)
        return -1;
    predicted = (data[8] & 0x01) != 0;
    if ((data[8] & 0xfe) != 0)
        return -1;
    if (predicted && ref == NULL)
        return -1;

    bw = (w + BLOCK_SIZE - 1) / BLOCK_SIZE;
    bh = (h + BLOCK_SIZE - 1) / BLOCK_SIZE;
    nblocks = bw * bh;

    if (predicted) {
        size_t blk;
        modes = (uint8_t *)malloc(nblocks);
        mvs = (int16_t *)malloc(nblocks * 2 * sizeof(int16_t));
        if (modes == NULL || mvs == NULL)
            goto done;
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
            jobs[t].ref = ref;
            jobs[t].modes = modes;
            jobs[t].mvs = mvs;
            jobs[t].rgb = rgb;
            jobs[t].w = w;
            jobs[t].h = h;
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
