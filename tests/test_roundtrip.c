/* test_roundtrip.c - bit-exact round-trip tests for the v0.2 codec.
 *
 * Encodes synthetic frames with the library, decodes them back and
 * byte-compares against the source. Any single differing pixel is
 * a failure. Also checks error paths and the compression behaviour
 * the codec promises: smooth frames shrink, noisy frames never
 * grow beyond raw + the 9-byte tile header (raw fallback).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "zvx/zvx.h"

static int failures = 0;

#define CHECK(cond, name) do { \
    if (cond) { printf("PASS %s\n", name); } \
    else { printf("FAIL %s\n", name); failures++; } \
} while (0)

/* Fill planes with a flat colour. */
static void fill_flat(uint16_t *r, uint16_t *g, uint16_t *b,
                      uint32_t w, uint32_t h,
                      uint16_t cr, uint16_t cg, uint16_t cb)
{
    size_t n = (size_t)w * h, i;
    for (i = 0; i < n; i++) {
        r[i] = cr;
        g[i] = cg;
        b[i] = cb;
    }
}

/* Horizontal gradient, 0..255 across the width. */
static void fill_gradient(uint16_t *r, uint16_t *g, uint16_t *b,
                          uint32_t w, uint32_t h)
{
    uint32_t x, y;
    for (y = 0; y < h; y++) {
        for (x = 0; x < w; x++) {
            size_t d = (size_t)y * w + x;
            r[d] = (uint16_t)(x * 255 / (w - 1));
            g[d] = (uint16_t)((x + y) * 255 / (w + h - 2));
            b[d] = (uint16_t)(255 - x * 255 / (w - 1));
        }
    }
}

/* 8x8 checkerboard. */
static void fill_checker(uint16_t *r, uint16_t *g, uint16_t *b,
                         uint32_t w, uint32_t h)
{
    uint32_t x, y;
    for (y = 0; y < h; y++) {
        for (x = 0; x < w; x++) {
            size_t d = (size_t)y * w + x;
            uint16_t v = (((x / 8) + (y / 8)) % 2) ? 255 : 0;
            r[d] = v;
            g[d] = (uint16_t)(255 - v);
            b[d] = 128;
        }
    }
}

/* Deterministic pseudo-random noise (LCG, fixed seed). */
static void fill_noise(uint16_t *r, uint16_t *g, uint16_t *b,
                       uint32_t w, uint32_t h)
{
    size_t n = (size_t)w * h, i;
    uint32_t s = 123456789u;
    for (i = 0; i < n; i++) {
        s = s * 1664525u + 1013904223u;
        r[i] = (uint16_t)((s >> 16) & 0xffu);
        s = s * 1664525u + 1013904223u;
        g[i] = (uint16_t)((s >> 16) & 0xffu);
        s = s * 1664525u + 1013904223u;
        b[i] = (uint16_t)((s >> 16) & 0xffu);
    }
}

/* Encode the planes and decode back, comparing every sample.
 * Returns the coded size, or 0 on failure (and counts a CHECK). */
static size_t roundtrip_once(zvx_encoder *enc, zvx_decoder *dec,
                             uint16_t *r, uint16_t *g, uint16_t *b,
                             uint32_t w, uint32_t h, const char *name)
{
    zvx_frame in, out;
    uint8_t *coded;
    uint16_t *dr, *dg, *db;
    size_t max_coded, out_len = 0, n = (size_t)w * h;
    int rc;
    char buf[128];

    max_coded = zvx_encode_frame_max_size(
        &(zvx_video_info){ .width = w, .height = h, .fps_num = 30,
                           .fps_den = 1, .color = ZVX_COLOR_RGB,
                           .bit_depth = 8, .transfer = ZVX_TRANSFER_SDR });
    coded = (uint8_t *)malloc(max_coded);
    dr = (uint16_t *)malloc(n * sizeof(uint16_t));
    dg = (uint16_t *)malloc(n * sizeof(uint16_t));
    db = (uint16_t *)malloc(n * sizeof(uint16_t));
    if (coded == NULL || dr == NULL || dg == NULL || db == NULL) {
        free(coded);
        free(dr);
        free(dg);
        free(db);
        CHECK(0, name);
        return 0;
    }

    memset(&in, 0, sizeof(in));
    in.width = w;
    in.height = h;
    in.planes[0] = r;
    in.planes[1] = g;
    in.planes[2] = b;
    in.stride[0] = in.stride[1] = in.stride[2] = w;
    rc = zvx_encode_frame(enc, &in, coded, max_coded, &out_len);
    snprintf(buf, sizeof(buf), "%s: encode ok", name);
    CHECK(rc == ZVX_OK, buf);
    if (rc != ZVX_OK) {
        free(coded);
        free(dr);
        free(dg);
        free(db);
        return 0;
    }

    memset(&out, 0, sizeof(out));
    out.width = w;
    out.height = h;
    out.planes[0] = dr;
    out.planes[1] = dg;
    out.planes[2] = db;
    out.stride[0] = out.stride[1] = out.stride[2] = w;
    rc = zvx_decode_frame(dec, coded, out_len, &out);
    snprintf(buf, sizeof(buf), "%s: decode ok", name);
    CHECK(rc == ZVX_OK, buf);
    if (rc != ZVX_OK) {
        free(coded);
        free(dr);
        free(dg);
        free(db);
        return 0;
    }
    snprintf(buf, sizeof(buf), "%s: bit-exact", name);
    CHECK(memcmp(r, dr, n * sizeof(uint16_t)) == 0 &&
              memcmp(g, dg, n * sizeof(uint16_t)) == 0 &&
              memcmp(b, db, n * sizeof(uint16_t)) == 0,
          buf);

    free(coded);
    free(dr);
    free(dg);
    free(db);
    return out_len;
}

int main(void)
{
    const uint8_t good[4] = { 'Z', 'V', 'X', '1' };
    const uint8_t bad[4] = { 'M', 'P', '4', ' ' };
    zvx_video_info vi;
    zvx_encoder *enc;
    zvx_decoder *dec;
    uint32_t w = 64, h = 48;
    size_t n = (size_t)w * h, raw;
    uint16_t *r, *g, *b;
    size_t coded_flat, coded_grad, coded_noise;

    CHECK(strcmp(zvx_version_string(), "0.2.0") == 0,
          "version string is 0.2.0");
    CHECK(zvx_check_magic(good, 4) == ZVX_OK, "good magic accepted");
    CHECK(zvx_check_magic(bad, 4) == ZVX_ERR_BAD_MAGIC,
          "bad magic rejected");
    CHECK(zvx_check_magic(good, 3) == ZVX_ERR_BAD_PARAM,
          "short input rejected");

    memset(&vi, 0, sizeof(vi));
    vi.width = w;
    vi.height = h;
    vi.fps_num = 30;
    vi.fps_den = 1;
    vi.color = ZVX_COLOR_RGB;
    vi.bit_depth = 8;
    vi.transfer = ZVX_TRANSFER_SDR;
    enc = zvx_encoder_create(&vi, NULL);
    dec = zvx_decoder_create();
    CHECK(enc != NULL, "encoder context created");
    CHECK(dec != NULL, "decoder context created");
    if (enc == NULL || dec == NULL)
        return 1;

    r = (uint16_t *)malloc(n * sizeof(uint16_t));
    g = (uint16_t *)malloc(n * sizeof(uint16_t));
    b = (uint16_t *)malloc(n * sizeof(uint16_t));
    if (r == NULL || g == NULL || b == NULL)
        return 1;
    raw = n * 3;

    fill_flat(r, g, b, w, h, 128, 200, 30);
    coded_flat = roundtrip_once(enc, dec, r, g, b, w, h, "flat 64x48");
    CHECK(coded_flat > 0 && coded_flat < raw,
          "flat frame compresses below raw size");

    fill_gradient(r, g, b, w, h);
    coded_grad = roundtrip_once(enc, dec, r, g, b, w, h,
                                "gradient 64x48");
    CHECK(coded_grad > 0 && coded_grad < raw,
          "gradient frame compresses below raw size");

    fill_checker(r, g, b, w, h);
    roundtrip_once(enc, dec, r, g, b, w, h, "checker 64x48");

    fill_noise(r, g, b, w, h);
    coded_noise = roundtrip_once(enc, dec, r, g, b, w, h, "noise 64x48");
    CHECK(coded_noise > 0 && coded_noise <= raw + 9,
          "noise frame never exceeds raw + 9 bytes");

    /* 1x1 and a larger frame. */
    free(r);
    free(g);
    free(b);
    w = 1;
    h = 1;
    n = 1;
    r = (uint16_t *)malloc(sizeof(uint16_t));
    g = (uint16_t *)malloc(sizeof(uint16_t));
    b = (uint16_t *)malloc(sizeof(uint16_t));
    fill_flat(r, g, b, w, h, 7, 250, 99);
    {
        zvx_video_info vi1 = vi;
        zvx_encoder *enc1;
        vi1.width = 1;
        vi1.height = 1;
        enc1 = zvx_encoder_create(&vi1, NULL);
        CHECK(enc1 != NULL, "1x1 encoder created");
        if (enc1 != NULL) {
            roundtrip_once(enc1, dec, r, g, b, w, h, "flat 1x1");
            zvx_encoder_destroy(enc1);
        }
    }

    /* Error paths. */
    {
        zvx_frame frame;
        uint8_t coded[64];
        size_t out_len = 0;
        memset(&frame, 0, sizeof(frame));
        frame.width = w;
        frame.height = h;
        frame.planes[0] = r;
        frame.planes[1] = g;
        frame.planes[2] = b;
        frame.stride[0] = frame.stride[1] = frame.stride[2] = w;
        CHECK(zvx_encode_frame(enc, &frame, coded, sizeof(coded),
                               &out_len) == ZVX_ERR_BAD_PARAM,
              "frame with wrong dimensions rejected");
        CHECK(zvx_encode_frame(NULL, &frame, coded, sizeof(coded),
                               &out_len) == ZVX_ERR_BAD_PARAM,
              "NULL encoder rejected");
        CHECK(zvx_decode_frame(dec, coded, 3, &frame) == ZVX_ERR_CORRUPT,
              "truncated payload rejected");
        CHECK(zvx_decode_frame(dec, NULL, 0, &frame) == ZVX_ERR_BAD_PARAM,
              "NULL payload rejected");
    }
    {
        /* YCbCr is not supported by the v0.2 codec. */
        zvx_video_info viy = vi;
        zvx_encoder *ency;
        viy.color = ZVX_COLOR_YCBCR444;
        ency = zvx_encoder_create(&viy, NULL);
        CHECK(ency != NULL, "YCbCr encoder context created");
        if (ency != NULL) {
            zvx_frame frame;
            uint8_t coded[64];
            size_t out_len = 0;
            memset(&frame, 0, sizeof(frame));
            frame.width = w;
            frame.height = h;
            frame.planes[0] = r;
            frame.planes[1] = g;
            frame.planes[2] = b;
            frame.stride[0] = frame.stride[1] = frame.stride[2] = w;
            CHECK(zvx_encode_frame(ency, &frame, coded, sizeof(coded),
                                   &out_len) == ZVX_ERR_BAD_PARAM,
                  "YCbCr frame rejected by v0.2 codec");
            zvx_encoder_destroy(ency);
        }
    }

    free(r);
    free(g);
    free(b);
    zvx_encoder_destroy(enc);
    zvx_decoder_destroy(dec);

    if (failures == 0) {
        printf("all tests passed\n");
        return 0;
    }
    printf("%d test(s) failed\n", failures);
    return 1;
}
