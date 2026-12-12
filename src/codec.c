/* codec.c - MED prediction + Rice coding for one RGB8 tile.
 *
 * Payload layout (all integers little-endian):
 *   u32 width, u32 height, u8 flags, then the pixel data.
 * flags bit 0: 1 = raw pixels follow, 0 = Rice-coded residuals.
 * flags bits 1..3: Rice parameter k (0..4) when coded.
 * Coded data is a bitstream, MSB-first, zero-padded to a byte.
 */
#include "codec.h"

#include <string.h>

/* Tile payload header size. */
#define TILE_HEADER_LEN 9

/* Sanity limits: no frame dimension above 16384, no frame above
 * 256 megapixels. */
#define ZVX_MAX_DIM 16384u
#define ZVX_MAX_PIXELS 268435456u

/* ------------------------------------------------------------------ */
/* MED predictor (JPEG-LS median edge detector).                      */
/* ------------------------------------------------------------------ */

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

/* Zigzag-map a signed residual in [-255, 255] to [0, 510]. */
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

/* ------------------------------------------------------------------ */
/* Bit writer (MSB-first).                                            */
/* ------------------------------------------------------------------ */

typedef struct {
    uint8_t *buf;
    size_t cap;
    size_t pos;
    uint8_t cur;
    int nbits;      /* bits already in cur */
    int failed;
} bitwriter;

static void bw_put_bit(bitwriter *w, int bit)
{
    if (w->failed)
        return;
    if (w->pos >= w->cap) {
        w->failed = 1;
        return;
    }
    w->cur = (uint8_t)((w->cur << 1) | (bit & 1));
    if (++w->nbits == 8) {
        w->buf[w->pos++] = w->cur;
        w->cur = 0;
        w->nbits = 0;
    }
}

static void bw_put_bits(bitwriter *w, uint32_t v, int n)
{
    int i;
    for (i = n - 1; i >= 0; i--)
        bw_put_bit(w, (int)((v >> i) & 1u));
}

static void bw_put_unary(bitwriter *w, uint32_t q)
{
    uint32_t i;
    for (i = 0; i < q; i++)
        bw_put_bit(w, 1);
    bw_put_bit(w, 0);
}

static size_t bw_flush(bitwriter *w)
{
    if (w->nbits > 0) {
        if (w->pos >= w->cap) {
            w->failed = 1;
            return w->pos;
        }
        w->buf[w->pos++] = (uint8_t)(w->cur << (8 - w->nbits));
        w->cur = 0;
        w->nbits = 0;
    }
    return w->pos;
}

/* ------------------------------------------------------------------ */
/* Bit reader (MSB-first).                                            */
/* ------------------------------------------------------------------ */

typedef struct {
    const uint8_t *buf;
    size_t len;
    size_t pos;
    int nbits;      /* bits remaining in cur */
    uint8_t cur;
    int failed;
} bitreader;

static int br_get_bit(bitreader *r)
{
    int bit;
    if (r->failed)
        return -1;
    if (r->nbits == 0) {
        if (r->pos >= r->len) {
            r->failed = 1;
            return -1;
        }
        r->cur = r->buf[r->pos++];
        r->nbits = 8;
    }
    bit = (r->cur >> 7) & 1;
    r->cur = (uint8_t)(r->cur << 1);
    r->nbits--;
    return bit;
}

static int br_get_bits(bitreader *r, int n, uint32_t *out)
{
    uint32_t v = 0;
    int i;
    for (i = 0; i < n; i++) {
        int bit = br_get_bit(r);
        if (bit < 0)
            return -1;
        v = (v << 1) | (uint32_t)bit;
    }
    *out = v;
    return 0;
}

/* Read a unary value (count of 1 bits before the terminating 0).
 * Returns -1 on overrun or on an absurdly long run. */
static int br_get_unary(bitreader *r, uint32_t *out)
{
    uint32_t q = 0;
    for (;;) {
        int bit = br_get_bit(r);
        if (bit < 0)
            return -1;
        if (bit == 0)
            break;
        if (++q > 4096)
            return -1;
    }
    *out = q;
    return 0;
}

/* Bits consumed so far (for the trailing-padding check). */
static size_t br_bits_used(const bitreader *r)
{
    return r->pos * 8 - (size_t)r->nbits;
}

/* ------------------------------------------------------------------ */
/* Tile encode / decode.                                              */
/* ------------------------------------------------------------------ */

size_t zvx_codec_max_size(uint32_t w, uint32_t h)
{
    if (w == 0 || h == 0 || w > ZVX_MAX_DIM || h > ZVX_MAX_DIM)
        return 0;
    if ((uint64_t)w * h > ZVX_MAX_PIXELS)
        return 0;
    return TILE_HEADER_LEN + (size_t)w * h * 3;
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

/* Compute the pixel value at (x, y, ch) from packed RGB. */
static int pixel_at(const uint8_t *rgb, uint32_t w, uint32_t x,
                    uint32_t y, int ch)
{
    return rgb[((size_t)y * w + x) * 3 + (size_t)ch];
}

size_t zvx_codec_encode_tile(const uint8_t *rgb, uint32_t w, uint32_t h,
                             uint8_t *out, size_t out_cap)
{
    uint64_t bits_for_k[5];
    uint64_t raw_bits;
    uint32_t x, y;
    int ch, k, best_k;
    uint64_t best_bits;
    bitwriter bw;
    size_t raw_len;

    if (rgb == NULL || out == NULL || zvx_codec_max_size(w, h) == 0)
        return 0;
    raw_len = (size_t)w * h * 3;
    if (out_cap < TILE_HEADER_LEN + raw_len)
        return 0;

    /* Pass 1: count Rice bits for k = 0..4. */
    for (k = 0; k < 5; k++)
        bits_for_k[k] = 0;
    for (y = 0; y < h; y++) {
        for (x = 0; x < w; x++) {
            for (ch = 0; ch < 3; ch++) {
                int a = x > 0 ? pixel_at(rgb, w, x - 1, y, ch) : 0;
                int b = y > 0 ? pixel_at(rgb, w, x, y - 1, ch) : 0;
                int c = (x > 0 && y > 0)
                            ? pixel_at(rgb, w, x - 1, y - 1, ch)
                            : 0;
                int r = pixel_at(rgb, w, x, y, ch) -
                        med_predict(a, b, c);
                uint32_t z = zigzag(r);
                for (k = 0; k < 5; k++)
                    bits_for_k[k] += (uint64_t)(z >> k) + 1 + (uint64_t)k;
            }
        }
    }

    best_k = 0;
    best_bits = bits_for_k[0];
    for (k = 1; k < 5; k++) {
        if (bits_for_k[k] < best_bits) {
            best_bits = bits_for_k[k];
            best_k = k;
        }
    }
    raw_bits = (uint64_t)raw_len * 8;

    write_u32le(out, w);
    write_u32le(out + 4, h);

    if (best_bits >= raw_bits) {
        /* Raw fallback: never store a frame larger than raw. */
        out[8] = 0x01;
        memcpy(out + TILE_HEADER_LEN, rgb, raw_len);
        return TILE_HEADER_LEN + raw_len;
    }

    out[8] = (uint8_t)((best_k << 1) & 0x0eu);
    bw.buf = out + TILE_HEADER_LEN;
    bw.cap = raw_len;
    bw.pos = 0;
    bw.cur = 0;
    bw.nbits = 0;
    bw.failed = 0;

    /* Pass 2: write the residuals with the best k. */
    for (y = 0; y < h; y++) {
        for (x = 0; x < w; x++) {
            for (ch = 0; ch < 3; ch++) {
                int a = x > 0 ? pixel_at(rgb, w, x - 1, y, ch) : 0;
                int b = y > 0 ? pixel_at(rgb, w, x, y - 1, ch) : 0;
                int c = (x > 0 && y > 0)
                            ? pixel_at(rgb, w, x - 1, y - 1, ch)
                            : 0;
                int r = pixel_at(rgb, w, x, y, ch) -
                        med_predict(a, b, c);
                uint32_t z = zigzag(r);
                bw_put_unary(&bw, z >> best_k);
                if (best_k > 0)
                    bw_put_bits(&bw, z & ((1u << best_k) - 1u), best_k);
            }
        }
    }
    if (bw.failed)
        return 0;
    return TILE_HEADER_LEN + bw_flush(&bw);
}

int zvx_codec_decode_tile(const uint8_t *data, size_t len,
                          uint8_t *rgb, uint32_t w, uint32_t h)
{
    uint32_t pw, ph;
    uint8_t flags;
    int k;
    uint32_t x, y;
    int ch;
    size_t raw_len;
    bitreader br;

    if (data == NULL || rgb == NULL || len < TILE_HEADER_LEN)
        return -1;
    pw = read_u32le(data);
    ph = read_u32le(data + 4);
    if (pw != w || ph != h)
        return -1;
    if (zvx_codec_max_size(w, h) == 0)
        return -1;
    raw_len = (size_t)w * h * 3;
    flags = data[8];

    if (flags & 0x01) {
        /* Raw pixels. */
        if (len != TILE_HEADER_LEN + raw_len)
            return -1;
        memcpy(rgb, data + TILE_HEADER_LEN, raw_len);
        return 0;
    }

    k = (flags >> 1) & 0x07;
    if (k > 4)
        return -1;
    if (flags & 0xf0)
        return -1;

    br.buf = data + TILE_HEADER_LEN;
    br.len = len - TILE_HEADER_LEN;
    br.pos = 0;
    br.nbits = 0;
    br.cur = 0;
    br.failed = 0;

    for (y = 0; y < h; y++) {
        for (x = 0; x < w; x++) {
            for (ch = 0; ch < 3; ch++) {
                int a = x > 0 ? pixel_at(rgb, w, x - 1, y, ch) : 0;
                int b = y > 0 ? pixel_at(rgb, w, x, y - 1, ch) : 0;
                int c = (x > 0 && y > 0)
                            ? pixel_at(rgb, w, x - 1, y - 1, ch)
                            : 0;
                uint32_t q, low = 0, z;
                int r, px;
                if (br_get_unary(&br, &q) != 0)
                    return -1;
                if (k > 0 && br_get_bits(&br, k, &low) != 0)
                    return -1;
                z = (q << k) | low;
                if (z > 510)
                    return -1;
                r = unzigzag(z);
                px = med_predict(a, b, c) + r;
                if (px < 0 || px > 255)
                    return -1;
                rgb[((size_t)y * w + x) * 3 + (size_t)ch] = (uint8_t)px;
            }
        }
    }

    /* Only zero padding may remain, and less than one byte of it. */
    if (br.failed)
        return -1;
    if (len * 8 - (TILE_HEADER_LEN * 8 + br_bits_used(&br)) >= 8)
        return -1;
    return 0;
}
