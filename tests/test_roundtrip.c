/* test_roundtrip.c - bit-exact round-trip tests for the v0.28 codec.
 *
 * Encodes synthetic frames with the library, decodes them back and
 * byte-compares against the source. Any single differing pixel is
 * a failure. Covers: rANS unit round-trips (plain and
 * context-adaptive), intra round-trips, inter (predicted)
 * sequences, keyframe-only mode, error paths, decoding of v0.2
 * (container v1) and v0.3 (container v2) payloads, HDR bit depths
 * (10/12/16-bit), alpha, and container v2..v14 I/O.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "zvx/zvx.h"
#include "rans.h"
#include "codec.h"
#include "../src/index.h"
#include "../src/audio.h"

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

/* GAP-clamping edge case (v0.8): row 0 is white except a black
 * pixel at x=0, row 1 is all white, plus a black pixel at (5,2).
 * Sharp edges exercise the high-activity context bands. */
static void fill_sharp_edge(uint16_t *r, uint16_t *g, uint16_t *b,
                            uint32_t w, uint32_t h)
{
    uint32_t x, y;
    for (y = 0; y < h; y++) {
        for (x = 0; x < w; x++) {
            size_t d = (size_t)y * w + x;
            uint16_t v = 255;
            if (y == 0 && x == 0)
                v = 0;
            if (y == 2 && x == 5)
                v = 0;
            r[d] = v;
            g[d] = v;
            b[d] = v;
        }
    }
}

/* One frame with a moving white square over a gradient. */
static void fill_moving(uint16_t *r, uint16_t *g, uint16_t *b,
                        uint32_t w, uint32_t h, int n)
{
    uint32_t x, y;
    int sx = 8 + n * 4;
    for (y = 0; y < h; y++) {
        for (x = 0; x < w; x++) {
            size_t d = (size_t)y * w + x;
            r[d] = (uint16_t)(x * 255 / (w - 1));
            g[d] = (uint16_t)(y * 255 / (h - 1));
            b[d] = 128;
            if (x >= (uint32_t)sx && x < (uint32_t)sx + 12 &&
                y >= 10 && y < 22) {
                r[d] = 255;
                g[d] = 255;
                b[d] = 255;
            }
        }
    }
}

/* ------------------------------------------------------------------ */
/* rANS unit tests.                                                   */
/* ------------------------------------------------------------------ */

static int rans_roundtrip(uint32_t *syms, size_t n, const char *name,
                          size_t *out_bytes)
{
    uint32_t counts[511];
    uint16_t freq[511], cum[511];
    uint32_t slot_table[4096];
    uint32_t *back;
    uint8_t *stream;
    size_t stream_len;
    int i, rc = 0;

    memset(counts, 0, sizeof(counts));
    for (i = 0; (size_t)i < n; i++)
        counts[syms[i]]++;
    if (zvx_rans_normalize_freq(counts, 511, freq) != 0)
        return 0;
    zvx_rans_build_tables(freq, 511, cum, slot_table);

    stream = (uint8_t *)malloc(2 * n + 16);
    back = (uint32_t *)malloc(n * sizeof(uint32_t));
    if (stream == NULL || back == NULL) {
        free(stream);
        free(back);
        return 0;
    }
    stream_len = zvx_rans_encode(syms, n, freq, cum, stream, 2 * n + 16);
    if (stream_len == 0)
        rc = 0;
    else if (zvx_rans_decode(stream, stream_len, freq, cum, slot_table,
                             back, n) != 0)
        rc = 0;
    else
        rc = (memcmp(syms, back, n * sizeof(uint32_t)) == 0);
    if (out_bytes != NULL)
        *out_bytes = stream_len;
    free(stream);
    free(back);
    (void)name;
    return rc;
}

static void test_rans(void)
{
    uint32_t *syms;
    size_t n = 20000, i, bytes = 0;
    uint32_t s = 987654321u;

    /* Fast exact division (v0.9): zvx_rans_divmod must match plain
     * / and % for every f in 1..4096 over edge-case x values
     * (0, 1, f-1, f, f+1, 2^31-1, 2^31-2, and a pseudo-random
     * sweep). The encoders rely on it for bit-identical output. */
    {
        uint32_t f, ok = 1;
        static const uint32_t xs[] = { 0, 1, 2, 123456789u,
                                       2147483647u, 2147483646u,
                                       1073741824u, 4096u, 4095u };
        size_t xi;
        for (f = 1; f <= 4096 && ok; f++) {
            for (xi = 0; xi < sizeof(xs) / sizeof(xs[0]) && ok; xi++) {
                uint32_t x = xs[xi], rem = 0, q;
                uint32_t xr;
                if (x >= 2147483648u)
                    continue;
                q = zvx_rans_divmod(x, f, &rem);
                if (q != x / f || rem != x % f)
                    ok = 0;
                /* x near the f boundary. */
                xr = (f > 1) ? f - 1 : 0;
                q = zvx_rans_divmod(xr, f, &rem);
                if (q != xr / f || rem != xr % f)
                    ok = 0;
                xr = f + 1;
                if (xr < 2147483648u) {
                    q = zvx_rans_divmod(xr, f, &rem);
                    if (q != xr / f || rem != xr % f)
                        ok = 0;
                }
            }
            /* Deterministic pseudo-random x sweep per f. */
            {
                uint32_t x = (f * 2654435761u) & 0x7fffffffu;
                uint32_t rem = 0, q = zvx_rans_divmod(x, f, &rem);
                if (q != x / f || rem != x % f)
                    ok = 0;
            }
        }
        CHECK(ok, "rANS divmod matches plain division (f 1..4096)");
    }

    syms = (uint32_t *)malloc(n * sizeof(uint32_t));

    /* Uniform symbols 0..510. */
    for (i = 0; i < n; i++) {
        s = s * 1664525u + 1013904223u;
        syms[i] = (uint32_t)((s >> 16) % 511);
    }
    CHECK(rans_roundtrip(syms, n, "uniform", &bytes),
          "rANS uniform round-trip");
    CHECK(bytes > 0 && bytes < n * 2, "rANS uniform stream sane");

    /* Skewed: 90% zeros, rest small. */
    for (i = 0; i < n; i++) {
        s = s * 1664525u + 1013904223u;
        if ((s % 10) < 9)
            syms[i] = 0;
        else
            syms[i] = (uint32_t)((s >> 16) % 20);
    }
    CHECK(rans_roundtrip(syms, n, "skewed", &bytes),
          "rANS skewed round-trip");
    CHECK(bytes > 0 && bytes < n / 2,
          "rANS skewed stream compresses");

    /* Single repeated symbol: almost nothing but the state. */
    for (i = 0; i < 5000; i++)
        syms[i] = 7;
    CHECK(rans_roundtrip(syms, 5000, "single", &bytes),
          "rANS single-symbol round-trip");
    CHECK(bytes > 0 && bytes <= 8,
          "rANS single-symbol stream is tiny");

    /* Truncation must fail. */
    {
        uint32_t counts[511];
        uint16_t freq[511], cum[511];
    uint32_t slot_table[4096];
        uint32_t *back = (uint32_t *)malloc(n * sizeof(uint32_t));
        uint8_t *stream = (uint8_t *)malloc(2 * n + 16);
        size_t stream_len;
        for (i = 0; i < n; i++) {
            s = s * 1664525u + 1013904223u;
            syms[i] = (uint32_t)((s >> 16) % 511);
        }
        memset(counts, 0, sizeof(counts));
        for (i = 0; i < n; i++)
            counts[syms[i]]++;
        zvx_rans_normalize_freq(counts, 511, freq);
        zvx_rans_build_tables(freq, 511, cum, slot_table);
        stream_len = zvx_rans_encode(syms, n, freq, cum, stream,
                                     2 * n + 16);
        CHECK(stream_len > 10 &&
                  zvx_rans_decode(stream, stream_len - 1, freq, cum,
                                  slot_table, back, n) != 0,
              "rANS truncated stream rejected");
        CHECK(zvx_rans_decode(stream, 3, freq, cum, slot_table, back,
                              n) != 0,
              "rANS too-short stream rejected");
        free(back);
        free(stream);
    }

    /* Context-adaptive rANS (v0.8): 4 contexts, one empty. Symbols
     * are skewed per context (ctx 0 mostly 0, ctx 1 mostly small,
     * ctx 2 uniform); ctx 3 never appears. */
    {
        uint32_t counts[4][511];
        uint16_t freqs[4 * 511], cums[4 * 511];
        uint32_t slots[4 * 4096];
        uint8_t *ctxs = (uint8_t *)malloc(n);
        uint32_t *back = (uint32_t *)malloc(n * sizeof(uint32_t));
        uint8_t *stream = (uint8_t *)malloc(2 * n + 16);
        size_t stream_len, i;
        int c, ok = 1;
        zvx_rans_decoder dec;

        memset(counts, 0, sizeof(counts));
        memset(freqs, 0, sizeof(freqs));
        memset(cums, 0, sizeof(cums));
        memset(slots, 0, sizeof(slots));
        for (i = 0; i < n; i++) {
            s = s * 1664525u + 1013904223u;
            ctxs[i] = (uint8_t)(i % 3);
            if (ctxs[i] == 0)
                syms[i] = ((s % 10) < 9) ? 0 : (uint32_t)((s >> 16) % 20);
            else if (ctxs[i] == 1)
                syms[i] = (uint32_t)((s >> 16) % 40);
            else
                syms[i] = (uint32_t)((s >> 16) % 511);
            counts[ctxs[i]][syms[i]]++;
        }
        for (c = 0; c < 4; c++) {
            if (c == 3)
                continue; /* empty context: no table */
            if (zvx_rans_normalize_freq(counts[c], 511,
                                        freqs + (size_t)c * 511) != 0)
                ok = 0;
            zvx_rans_build_tables(freqs + (size_t)c * 511, 511,
                                  cums + (size_t)c * 511,
                                  slots + (size_t)c * 4096);
        }
        CHECK(ok, "rANS ctx tables build");
        stream_len = zvx_rans_encode_ctx(syms, ctxs, n, freqs, cums,
                                         511, 4, stream, 2 * n + 16);
        CHECK(stream_len > 0, "rANS ctx encode ok");
        if (stream_len > 0) {
            CHECK(zvx_rans_decoder_init(&dec, stream, stream_len) == 0,
                  "rANS ctx decoder init");
            for (i = 0; i < n; i++) {
                uint32_t sym;
                c = ctxs[i];
                if (zvx_rans_decode_one(
                        &dec, freqs + (size_t)c * 511,
                        cums + (size_t)c * 511,
                        slots + (size_t)c * 4096, &sym) != 0) {
                    ok = 0;
                    break;
                }
                back[i] = sym;
            }
            CHECK(ok, "rANS ctx incremental decode ok");
            CHECK(ok && memcmp(syms, back, n * sizeof(uint32_t)) == 0,
                  "rANS ctx round-trip bit-exact");
            CHECK(zvx_rans_decoder_finish(&dec) == 0,
                  "rANS ctx stream ends cleanly");
            /* Decoding any symbol in the empty context must fail. */
            CHECK(zvx_rans_decoder_init(&dec, stream, stream_len) == 0,
                  "rANS ctx decoder re-init");
            {
                uint32_t sym;
                CHECK(zvx_rans_decode_one(
                          &dec, freqs + (size_t)3 * 511,
                          cums + (size_t)3 * 511,
                          slots + (size_t)3 * 4096, &sym) != 0,
                      "rANS ctx empty context rejected");
            }
            /* Truncated stream must fail (during decode or at
             * the finish check). */
            {
                int rc = zvx_rans_decoder_init(&dec, stream,
                                               stream_len - 1);
                int bad = (rc != 0);
                if (rc == 0) {
                    for (i = 0; i < n && !bad; i++) {
                        uint32_t sym;
                        c = ctxs[i];
                        if (zvx_rans_decode_one(
                                &dec, freqs + (size_t)c * 511,
                                cums + (size_t)c * 511,
                                slots + (size_t)c * 4096, &sym) != 0)
                            bad = 1;
                    }
                    if (!bad && zvx_rans_decoder_finish(&dec) != 0)
                        bad = 1;
                }
                CHECK(bad, "rANS ctx truncated stream rejected");
            }
        }
        free(ctxs);
        free(back);
        free(stream);
    }

    /* Interleaved 4-state packed rANS (v0.19): 3 contexts,
     * packed sym|ctx<<16 symbols against fc tables at stride
     * 1024, decoded by hand per the stream spec (16-byte lane
     * state header, symbol i on lane i & 3, shared forward
     * renorm bytes). Covers n < 4 (empty lanes store exactly
     * ZVX_RANS_L), odd n, a long stream, and zero-frequency
     * rejection. */
    {
        static const size_t ns[] = { 1, 2, 3, 4, 5, 7, 100, 20000 };
        uint32_t counts[3][511];
        uint16_t freqs[3 * 511], cums[3 * 511];
        uint32_t slots[3 * 4096];
        uint32_t *fc = (uint32_t *)calloc(3 * 1024, sizeof(uint32_t));
        uint32_t *packed = (uint32_t *)malloc(n * sizeof(uint32_t));
        uint8_t *stream = (uint8_t *)malloc(2 * n + 32);
        size_t ni;
        int c, ok = 1;

        memset(counts, 0, sizeof(counts));
        for (i = 0; i < n; i++) {
            s = s * 1664525u + 1013904223u;
            c = (int)(i % 3);
            if (c == 0)
                syms[i] = ((s % 10) < 9) ? 0 : (uint32_t)((s >> 16) % 20);
            else if (c == 1)
                syms[i] = (uint32_t)((s >> 16) % 40);
            else
                syms[i] = (uint32_t)((s >> 16) % 511);
            counts[c][syms[i]]++;
            packed[i] = syms[i] | ((uint32_t)c << 16);
        }
        for (c = 0; c < 3; c++) {
            uint32_t sym;
            if (zvx_rans_normalize_freq(counts[c], 511,
                                        freqs + (size_t)c * 511) != 0)
                ok = 0;
            zvx_rans_build_tables(freqs + (size_t)c * 511, 511,
                                  cums + (size_t)c * 511,
                                  slots + (size_t)c * 4096);
            for (sym = 0; sym < 511; sym++)
                fc[((size_t)c << 10) + sym] =
                    freqs[(size_t)c * 511 + sym] |
                    ((uint32_t)cums[(size_t)c * 511 + sym] << 13);
        }
        CHECK(ok && fc != NULL && packed != NULL && stream != NULL,
              "rANS packed4 tables build");
        for (ni = 0; ni < sizeof(ns) / sizeof(ns[0]) && ok; ni++) {
            size_t m = ns[ni], stream_len, j;
            uint32_t st[4];
            const uint8_t *ptr, *end;
            int lane;
            stream_len = zvx_rans_encode_ctx_packed4(packed, m, fc,
                                                     stream,
                                                     2 * m + 32);
            if (stream_len < 16) {
                ok = 0;
                break;
            }
            for (lane = 0; lane < 4; lane++) {
                st[lane] = (uint32_t)stream[4 * lane] |
                           ((uint32_t)stream[4 * lane + 1] << 8) |
                           ((uint32_t)stream[4 * lane + 2] << 16) |
                           ((uint32_t)stream[4 * lane + 3] << 24);
                if (st[lane] < ZVX_RANS_L ||
                    st[lane] >= (1u << 31))
                    ok = 0;
                /* A lane with no symbols keeps the initial state. */
                if ((size_t)lane >= m && st[lane] != ZVX_RANS_L)
                    ok = 0;
            }
            ptr = stream + 16;
            end = stream + stream_len;
            for (j = 0; j < m && ok; j++) {
                uint32_t x, slot, sym, f, cc;
                c = (int)(packed[j] >> 16);
                x = st[j & 3];
                slot = x & (ZVX_RANS_PROB_SIZE - 1);
                sym = slots[(size_t)c * 4096 + slot];
                if (sym != (packed[j] & 0xffffu))
                    ok = 0;
                f = freqs[(size_t)c * 511 + sym];
                cc = cums[(size_t)c * 511 + sym];
                if (f == 0)
                    ok = 0;
                x = f * (x >> ZVX_RANS_PROB_BITS) + (slot - cc);
                while (x < ZVX_RANS_L) {
                    if (ptr >= end) {
                        ok = 0;
                        break;
                    }
                    x = (x << 8) | *ptr++;
                }
                st[j & 3] = x;
            }
            if (st[0] != ZVX_RANS_L || st[1] != ZVX_RANS_L ||
                st[2] != ZVX_RANS_L || st[3] != ZVX_RANS_L ||
                ptr != end)
                ok = 0;
        }
        CHECK(ok, "rANS packed4 round-trip (n=1..20000, empty lanes)");
        /* Zero frequency for an emitted symbol must fail: ctx 0
         * never produced symbol 500 in the counts above (its
         * symbols are < 20), so its freq is 0. */
        {
            uint32_t bad = 500u | (0u << 16);
            CHECK((fc[500] & 0x1fffu) == 0 &&
                      zvx_rans_encode_ctx_packed4(&bad, 1, fc, stream,
                                                  34) == 0,
                  "rANS packed4 zero frequency rejected");
            CHECK(zvx_rans_encode_ctx_packed4(packed, 0, fc, stream,
                                              32) == 0,
                  "rANS packed4 n=0 rejected");
        }
        free(fc);
        free(packed);
        free(stream);
    }

    free(syms);
}

/* ------------------------------------------------------------------ */
/* Frame round-trips through the public API.                          */
/* ------------------------------------------------------------------ */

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

/* Encode a moving-square sequence: frame 0 keyframe, the rest
 * predicted. Decodes sequentially and compares every frame. */
static void test_inter_sequence(void)
{
    const uint32_t w = 64, h = 48;
    const int frames = 8;
    size_t n = (size_t)w * h, raw = n * 3;
    uint16_t *r, *g, *b;
    zvx_video_info vi;
    zvx_encoder *enc;
    zvx_decoder *dec;
    uint8_t *coded;
    size_t max_coded, key_size = 0, pred_total = 0;
    int f;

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
    if (enc == NULL || dec == NULL) {
        CHECK(0, "inter sequence setup");
        return;
    }
    /* The 8-bit frames below are v14 payloads; the decoder must be
     * told (in real use the version comes from the file header). */
    zvx_decoder_set_container_version(dec, 24);
    r = (uint16_t *)malloc(n * sizeof(uint16_t));
    g = (uint16_t *)malloc(n * sizeof(uint16_t));
    b = (uint16_t *)malloc(n * sizeof(uint16_t));
    max_coded = zvx_encode_frame_max_size(&vi);
    coded = (uint8_t *)malloc(max_coded);
    if (r == NULL || g == NULL || b == NULL || coded == NULL) {
        CHECK(0, "inter sequence setup");
        free(r);
        free(g);
        free(b);
        free(coded);
        zvx_encoder_destroy(enc);
        zvx_decoder_destroy(dec);
        return;
    }

    for (f = 0; f < frames; f++) {
        zvx_frame in, out;
        uint16_t *dr, *dg, *db;
        size_t out_len = 0;
        int rc;
        char buf[64];

        fill_moving(r, g, b, w, h, f);
        memset(&in, 0, sizeof(in));
        in.width = w;
        in.height = h;
        in.planes[0] = r;
        in.planes[1] = g;
        in.planes[2] = b;
        in.stride[0] = in.stride[1] = in.stride[2] = w;
        rc = (f == 0) ? zvx_encode_keyframe(enc, &in, coded, max_coded,
                                            &out_len)
                      : zvx_encode_frame(enc, &in, coded, max_coded,
                                         &out_len);
        snprintf(buf, sizeof(buf), "inter frame %d encode ok", f);
        CHECK(rc == ZVX_OK, buf);
        if (rc != ZVX_OK)
            break;
        if (f == 0)
            key_size = out_len;
        else
            pred_total += out_len;

        dr = (uint16_t *)malloc(n * sizeof(uint16_t));
        dg = (uint16_t *)malloc(n * sizeof(uint16_t));
        db = (uint16_t *)malloc(n * sizeof(uint16_t));
        memset(&out, 0, sizeof(out));
        out.width = w;
        out.height = h;
        out.planes[0] = dr;
        out.planes[1] = dg;
        out.planes[2] = db;
        out.stride[0] = out.stride[1] = out.stride[2] = w;
        rc = zvx_decode_frame(dec, coded, out_len, &out);
        snprintf(buf, sizeof(buf), "inter frame %d decode ok", f);
        CHECK(rc == ZVX_OK, buf);
        if (rc == ZVX_OK) {
            snprintf(buf, sizeof(buf), "inter frame %d bit-exact", f);
            CHECK(memcmp(r, dr, n * sizeof(uint16_t)) == 0 &&
                      memcmp(g, dg, n * sizeof(uint16_t)) == 0 &&
                      memcmp(b, db, n * sizeof(uint16_t)) == 0,
                  buf);
        }
        free(dr);
        free(dg);
        free(db);
    }
    CHECK(key_size > 0 && key_size < raw,
          "inter keyframe compresses below raw");
    /* On this tiny 64x48 clip the per-tile rANS table dominates,
     * so predicted frames are only moderately smaller than the
     * keyframe; the strong inter-wins check is the CLI test. */
    CHECK(pred_total > 0 &&
              pred_total < (frames - 1) * key_size,
          "predicted frames smaller than keyframe on average");
    (void)raw;

    free(r);
    free(g);
    free(b);
    free(coded);
    zvx_encoder_destroy(enc);
    zvx_decoder_destroy(dec);
}

/* A predicted frame with no reference must be rejected. */
static void test_predicted_without_ref(void)
{
    const uint32_t w = 64, h = 48;
    size_t n = (size_t)w * h;
    uint16_t *r, *g, *b;
    zvx_video_info vi;
    zvx_encoder *enc;
    zvx_decoder *dec;
    uint8_t *coded;
    size_t max_coded, out_len = 0;
    zvx_frame in, out;
    uint16_t *dr, *dg, *db;
    int rc;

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
    zvx_decoder_set_container_version(dec, 24);
    r = (uint16_t *)malloc(n * sizeof(uint16_t));
    g = (uint16_t *)malloc(n * sizeof(uint16_t));
    b = (uint16_t *)malloc(n * sizeof(uint16_t));
    max_coded = zvx_encode_frame_max_size(&vi);
    coded = (uint8_t *)malloc(max_coded);
    dr = (uint16_t *)malloc(n * sizeof(uint16_t));
    dg = (uint16_t *)malloc(n * sizeof(uint16_t));
    db = (uint16_t *)malloc(n * sizeof(uint16_t));
    if (enc == NULL || dec == NULL || r == NULL || g == NULL ||
        b == NULL || coded == NULL || dr == NULL || dg == NULL ||
        db == NULL) {
        CHECK(0, "predicted-without-ref setup");
        goto out;
    }

    fill_moving(r, g, b, w, h, 0);
    memset(&in, 0, sizeof(in));
    in.width = w;
    in.height = h;
    in.planes[0] = r;
    in.planes[1] = g;
    in.planes[2] = b;
    in.stride[0] = in.stride[1] = in.stride[2] = w;
    rc = zvx_encode_keyframe(enc, &in, coded, max_coded, &out_len);
    CHECK(rc == ZVX_OK, "predicted-without-ref keyframe encode");
    fill_moving(r, g, b, w, h, 1);
    rc = zvx_encode_frame(enc, &in, coded, max_coded, &out_len);
    CHECK(rc == ZVX_OK, "predicted-without-ref predicted encode");

    /* Fresh decoder: no reference frame yet. */
    memset(&out, 0, sizeof(out));
    out.width = w;
    out.height = h;
    out.planes[0] = dr;
    out.planes[1] = dg;
    out.planes[2] = db;
    out.stride[0] = out.stride[1] = out.stride[2] = w;
    CHECK(zvx_decode_frame(dec, coded, out_len, &out) == ZVX_ERR_CORRUPT,
          "predicted frame without reference rejected");

out:
    free(r);
    free(g);
    free(b);
    free(coded);
    free(dr);
    free(dg);
    free(db);
    zvx_encoder_destroy(enc);
    zvx_decoder_destroy(dec);
}

/* A v0.2 (container v1) payload must still decode. */
static void test_v1_compat(void)
{
    const uint32_t w = 64, h = 48;
    size_t n = (size_t)w * h;
    uint8_t *packed, *coded;
    uint16_t *r, *g, *b, *dr, *dg, *db;
    zvx_decoder *dec;
    zvx_frame frame;
    size_t coded_len;
    uint32_t x, y;

    r = (uint16_t *)malloc(n * sizeof(uint16_t));
    g = (uint16_t *)malloc(n * sizeof(uint16_t));
    b = (uint16_t *)malloc(n * sizeof(uint16_t));
    dr = (uint16_t *)malloc(n * sizeof(uint16_t));
    dg = (uint16_t *)malloc(n * sizeof(uint16_t));
    db = (uint16_t *)malloc(n * sizeof(uint16_t));
    packed = (uint8_t *)malloc(n * 3);
    coded = (uint8_t *)malloc(n * 3 + 64);
    dec = zvx_decoder_create();
    if (r == NULL || g == NULL || b == NULL || dr == NULL ||
        dg == NULL || db == NULL || packed == NULL || coded == NULL ||
        dec == NULL) {
        CHECK(0, "v1 compat setup");
        goto out;
    }
    fill_gradient(r, g, b, w, h);
    for (y = 0; y < h; y++) {
        for (x = 0; x < w; x++) {
            size_t d = (size_t)y * w + x;
            packed[d * 3 + 0] = (uint8_t)r[d];
            packed[d * 3 + 1] = (uint8_t)g[d];
            packed[d * 3 + 2] = (uint8_t)b[d];
        }
    }
    coded_len = zvx_codec_encode_tile(packed, w, h, coded, n * 3 + 64);
    CHECK(coded_len > 0, "v1 tile encodes");
    if (coded_len == 0)
        goto out;

    zvx_decoder_set_container_version(dec, 1);
    memset(&frame, 0, sizeof(frame));
    frame.width = w;
    frame.height = h;
    frame.planes[0] = dr;
    frame.planes[1] = dg;
    frame.planes[2] = db;
    frame.stride[0] = frame.stride[1] = frame.stride[2] = w;
    CHECK(zvx_decode_frame(dec, coded, coded_len, &frame) == ZVX_OK,
          "v1 payload decodes");
    CHECK(memcmp(r, dr, n * sizeof(uint16_t)) == 0 &&
              memcmp(g, dg, n * sizeof(uint16_t)) == 0 &&
              memcmp(b, db, n * sizeof(uint16_t)) == 0,
          "v1 payload bit-exact");

out:
    free(r);
    free(g);
    free(b);
    free(dr);
    free(dg);
    free(db);
    free(packed);
    free(coded);
    zvx_decoder_destroy(dec);
}

/* ------------------------------------------------------------------ */
/* v0.4: HDR bit depths + alpha + container v2/v3 compat.             */
/* ------------------------------------------------------------------ */

#include "codec2.h"
#include "codec4.h"
#include "codec5.h"
#include "codec6.h"
#include "codec7.h"
#include "codec8.h"
#include "codec9.h"
#include "codec10.h"
#include "codec11.h"
#include "codec12.h"
#include "codec13.h"
#include "codec14.h"
#include "codec16.h"
#include "codec17.h"
#include "codec18.h"
#include "codec19.h"
#include "codec20.h"
#include "codec21.h"
#include "codec22.h"
#include "codec23.h"

/* Gradient scaled to the bit depth, shifted by `shift` pixels. */
static void fill_gradient_depth(uint16_t *r, uint16_t *g, uint16_t *b,
                                uint32_t w, uint32_t h, int bit_depth,
                                int shift)
{
    uint32_t x, y;
    int maxv = (1 << bit_depth) - 1;
    for (y = 0; y < h; y++) {
        for (x = 0; x < w; x++) {
            size_t d = (size_t)y * w + x;
            uint32_t sx = (x + (uint32_t)shift) % w;
            r[d] = (uint16_t)(sx * (uint32_t)maxv / (w - 1));
            g[d] = (uint16_t)((sx + y) * (uint32_t)maxv /
                              (w + h - 2));
            b[d] = (uint16_t)(maxv - (int)(sx * (uint32_t)maxv /
                                           (w - 1)));
        }
    }
}

/* Varying alpha: gradient plus a fully transparent square. */
static void fill_alpha_grad(uint16_t *a, uint32_t w, uint32_t h,
                            int bit_depth, int shift)
{
    uint32_t x, y;
    int maxv = (1 << bit_depth) - 1;
    for (y = 0; y < h; y++) {
        for (x = 0; x < w; x++) {
            size_t d = (size_t)y * w + x;
            uint32_t sx = (x + (uint32_t)shift) % w;
            a[d] = (uint16_t)((sx * 3 + y) * (uint32_t)maxv /
                              (w * 3 + h));
            if (sx > w / 3 && sx < 2 * w / 3 && y > h / 3 &&
                y < 2 * h / 3)
                a[d] = 0;
        }
    }
}

/* Deterministic noise scaled to the bit depth. */
static void fill_noise_depth(uint16_t *r, uint16_t *g, uint16_t *b,
                             uint32_t w, uint32_t h, int bit_depth)
{
    size_t n = (size_t)w * h, i;
    uint32_t s = 987654321u;
    uint32_t mask = (uint32_t)((1 << bit_depth) - 1);
    for (i = 0; i < n; i++) {
        s = s * 1664525u + 1013904223u;
        r[i] = (uint16_t)((s >> 16) & mask);
        s = s * 1664525u + 1013904223u;
        g[i] = (uint16_t)((s >> 16) & mask);
        s = s * 1664525u + 1013904223u;
        b[i] = (uint16_t)((s >> 16) & mask);
    }
}

/* Encode + decode a short sequence at one bit depth, with or
 * without alpha; every frame must come back bit-exact. */
static void test_hdr_sequence(int bit_depth, int has_alpha)
{
    const uint32_t w = 64, h = 48;
    const int frames = 4;
    size_t n = (size_t)w * h;
    uint16_t *r, *g, *b, *a;
    zvx_video_info vi;
    zvx_encoder *enc;
    zvx_decoder *dec;
    uint8_t *coded;
    size_t max_coded, key_size = 0, pred_total = 0;
    int f;
    char name[64];

    snprintf(name, sizeof(name), "HDR %d-bit%s setup", bit_depth,
             has_alpha ? " + alpha" : "");
    memset(&vi, 0, sizeof(vi));
    vi.width = w;
    vi.height = h;
    vi.fps_num = 30;
    vi.fps_den = 1;
    vi.color = ZVX_COLOR_RGB;
    vi.bit_depth = (uint8_t)bit_depth;
    vi.transfer = ZVX_TRANSFER_SDR;
    vi.has_alpha = (uint8_t)has_alpha;
    enc = zvx_encoder_create(&vi, NULL);
    dec = zvx_decoder_create();
    /* HDR/alpha payloads are container v3, not the v5 default. */
    zvx_decoder_set_container_version(dec, 3);
    r = (uint16_t *)malloc(n * sizeof(uint16_t));
    g = (uint16_t *)malloc(n * sizeof(uint16_t));
    b = (uint16_t *)malloc(n * sizeof(uint16_t));
    a = (uint16_t *)malloc(n * sizeof(uint16_t));
    max_coded = zvx_encode_frame_max_size(&vi);
    coded = (uint8_t *)malloc(max_coded);
    CHECK(enc != NULL && dec != NULL && r != NULL && g != NULL &&
              b != NULL && a != NULL && coded != NULL,
          name);
    if (enc == NULL || dec == NULL || r == NULL || g == NULL ||
        b == NULL || a == NULL || coded == NULL) {
        free(r);
        free(g);
        free(b);
        free(a);
        free(coded);
        if (enc != NULL)
            zvx_encoder_destroy(enc);
        if (dec != NULL)
            zvx_decoder_destroy(dec);
        return;
    }

    for (f = 0; f < frames; f++) {
        zvx_frame in, out;
        uint16_t *dr, *dg, *db, *da;
        size_t out_len = 0;
        int rc, ok;
        char buf[96];

        fill_gradient_depth(r, g, b, w, h, bit_depth, f * 2);
        if (has_alpha)
            fill_alpha_grad(a, w, h, bit_depth, f * 2);
        dr = (uint16_t *)malloc(n * sizeof(uint16_t));
        dg = (uint16_t *)malloc(n * sizeof(uint16_t));
        db = (uint16_t *)malloc(n * sizeof(uint16_t));
        da = (uint16_t *)malloc(n * sizeof(uint16_t));
        if (dr == NULL || dg == NULL || db == NULL || da == NULL) {
            CHECK(0, "HDR sequence alloc");
            free(dr);
            free(dg);
            free(db);
            free(da);
            break;
        }
        memset(&in, 0, sizeof(in));
        in.width = w;
        in.height = h;
        in.planes[0] = r;
        in.planes[1] = g;
        in.planes[2] = b;
        in.planes[3] = has_alpha ? a : NULL;
        in.stride[0] = in.stride[1] = in.stride[2] = in.stride[3] = w;
        if (f == 0 && bit_depth < 16) {
            /* Out-of-range sample must be rejected, not crash
             * (pre-v0.55 this segfaulted in codec3). */
            uint16_t saved = r[0];
            size_t bad_len = 0;
            r[0] = (uint16_t)(1u << bit_depth);
            CHECK(zvx_encode_frame(enc, &in, coded, max_coded,
                                   &bad_len) == ZVX_ERR_BAD_PARAM,
                  "HDR out-of-range sample rejected");
            r[0] = saved;
        }
        rc = zvx_encode_frame(enc, &in, coded, max_coded, &out_len);
        snprintf(buf, sizeof(buf), "HDR %d-bit%s frame %d encodes",
                 bit_depth, has_alpha ? "+a" : "", f);
        CHECK(rc == ZVX_OK, buf);
        if (rc != ZVX_OK) {
            free(dr);
            free(dg);
            free(db);
            free(da);
            break;
        }
        if (f == 0)
            key_size = out_len;
        else
            pred_total += out_len;

        memset(&out, 0, sizeof(out));
        out.width = w;
        out.height = h;
        out.planes[0] = dr;
        out.planes[1] = dg;
        out.planes[2] = db;
        out.planes[3] = has_alpha ? da : NULL;
        out.stride[0] = out.stride[1] = out.stride[2] =
            out.stride[3] = w;
        rc = zvx_decode_frame(dec, coded, out_len, &out);
        snprintf(buf, sizeof(buf), "HDR %d-bit%s frame %d decodes",
                 bit_depth, has_alpha ? "+a" : "", f);
        CHECK(rc == ZVX_OK, buf);
        ok = (rc == ZVX_OK);
        if (ok) {
            ok = memcmp(r, dr, n * sizeof(uint16_t)) == 0 &&
                 memcmp(g, dg, n * sizeof(uint16_t)) == 0 &&
                 memcmp(b, db, n * sizeof(uint16_t)) == 0 &&
                 (!has_alpha ||
                  memcmp(a, da, n * sizeof(uint16_t)) == 0);
        }
        snprintf(buf, sizeof(buf), "HDR %d-bit%s frame %d bit-exact",
                 bit_depth, has_alpha ? "+a" : "", f);
        CHECK(ok, buf);
        free(dr);
        free(dg);
        free(db);
        free(da);
    }
    snprintf(name, sizeof(name),
             "HDR %d-bit%s predicted smaller than keyframes",
             bit_depth, has_alpha ? "+a" : "");
    CHECK(key_size > 0 && pred_total < key_size * (frames - 1), name);

    /* 16-bit noise must hit the raw fallback, never grow. */
    if (bit_depth == 16 && !has_alpha) {
        zvx_frame in, out;
        uint16_t *dr, *dg, *db;
        size_t out_len = 0, raw = n * 3 * 2;
        int rc;
        zvx_encoder *enc2 = zvx_encoder_create(&vi, NULL);
        zvx_decoder *dec2 = zvx_decoder_create();
        zvx_decoder_set_container_version(dec2, 3);
        fill_noise_depth(r, g, b, w, h, 16);
        memset(&in, 0, sizeof(in));
        in.width = w;
        in.height = h;
        in.planes[0] = r;
        in.planes[1] = g;
        in.planes[2] = b;
        in.stride[0] = in.stride[1] = in.stride[2] = w;
        rc = zvx_encode_frame(enc2, &in, coded, max_coded, &out_len);
        CHECK(rc == ZVX_OK, "16-bit noise encodes");
        CHECK(out_len > 0 && out_len <= raw + 512,
              "16-bit noise never exceeds raw + 512 bytes");
        dr = (uint16_t *)malloc(n * sizeof(uint16_t));
        dg = (uint16_t *)malloc(n * sizeof(uint16_t));
        db = (uint16_t *)malloc(n * sizeof(uint16_t));
        memset(&out, 0, sizeof(out));
        out.width = w;
        out.height = h;
        out.planes[0] = dr;
        out.planes[1] = dg;
        out.planes[2] = db;
        out.stride[0] = out.stride[1] = out.stride[2] = w;
        rc = zvx_decode_frame(dec2, coded, out_len, &out);
        CHECK(rc == ZVX_OK &&
                  memcmp(r, dr, n * sizeof(uint16_t)) == 0 &&
                  memcmp(g, dg, n * sizeof(uint16_t)) == 0 &&
                  memcmp(b, db, n * sizeof(uint16_t)) == 0,
              "16-bit noise bit-exact");
        free(dr);
        free(dg);
        free(db);
        zvx_encoder_destroy(enc2);
        zvx_decoder_destroy(dec2);
    }

    free(r);
    free(g);
    free(b);
    free(a);
    free(coded);
    zvx_encoder_destroy(enc);
    zvx_decoder_destroy(dec);
}

/* A v0.3 (container v2) payload must still decode bit-exact. */
static void test_v2_compat(void)
{
    const uint32_t w = 64, h = 48;
    size_t n = (size_t)w * h, i;
    uint8_t *packed, *coded;
    uint16_t *r, *g, *b, *dr, *dg, *db;
    zvx_decoder *dec;
    zvx_frame frame;
    size_t max_coded, out_len;
    int rc;

    r = (uint16_t *)malloc(n * sizeof(uint16_t));
    g = (uint16_t *)malloc(n * sizeof(uint16_t));
    b = (uint16_t *)malloc(n * sizeof(uint16_t));
    dr = (uint16_t *)malloc(n * sizeof(uint16_t));
    dg = (uint16_t *)malloc(n * sizeof(uint16_t));
    db = (uint16_t *)malloc(n * sizeof(uint16_t));
    packed = (uint8_t *)malloc(n * 3);
    max_coded = zvx_codec2_max_size(w, h);
    coded = (uint8_t *)malloc(max_coded);
    CHECK(r != NULL && g != NULL && b != NULL && dr != NULL &&
              dg != NULL && db != NULL && packed != NULL &&
              coded != NULL,
          "v2 compat setup");
    if (r == NULL || g == NULL || b == NULL || dr == NULL ||
        dg == NULL || db == NULL || packed == NULL || coded == NULL) {
        free(r);
        free(g);
        free(b);
        free(dr);
        free(dg);
        free(db);
        free(packed);
        free(coded);
        return;
    }
    fill_gradient(r, g, b, w, h);
    for (i = 0; i < n; i++) {
        packed[i * 3 + 0] = (uint8_t)r[i];
        packed[i * 3 + 1] = (uint8_t)g[i];
        packed[i * 3 + 2] = (uint8_t)b[i];
    }
    out_len = zvx_codec2_encode_frame(packed, NULL, 1, w, h, coded,
                                      max_coded);
    CHECK(out_len > 0, "v2 compat: codec2 encodes a keyframe");

    dec = zvx_decoder_create();
    zvx_decoder_set_container_version(dec, 2);
    memset(&frame, 0, sizeof(frame));
    frame.width = w;
    frame.height = h;
    frame.planes[0] = dr;
    frame.planes[1] = dg;
    frame.planes[2] = db;
    frame.stride[0] = frame.stride[1] = frame.stride[2] = w;
    rc = zvx_decode_frame(dec, coded, out_len, &frame);
    CHECK(rc == ZVX_OK, "v2 compat: v2 payload decodes");
    CHECK(rc == ZVX_OK &&
              memcmp(r, dr, n * sizeof(uint16_t)) == 0 &&
              memcmp(g, dg, n * sizeof(uint16_t)) == 0 &&
              memcmp(b, db, n * sizeof(uint16_t)) == 0,
          "v2 compat: bit-exact");
    zvx_decoder_destroy(dec);
    free(r);
    free(g);
    free(b);
    free(dr);
    free(dg);
    free(db);
    free(packed);
    free(coded);
}

/* ------------------------------------------------------------------ */
/* v0.10: codec5 — per-tile YCoCg-R transform selection.              */
/* ------------------------------------------------------------------ */

/* Brute-force YCoCg-R round-trip over ALL 256^3 RGB triples:
 * forward + inverse must be the identity on every input. */
static void test_ycocg_bruteforce(void)
{
    int r, g, b, ok = 1;

    for (r = 0; r < 256 && ok; r++) {
        for (g = 0; g < 256 && ok; g++) {
            for (b = 0; b < 256; b++) {
                int y, co, cg, r2, g2, b2;
                zvx_ycocg_forward(r, g, b, &y, &co, &cg);
                if (y < 0 || y > 255 || co < -255 || co > 255 ||
                    cg < -255 || cg > 255) {
                    ok = 0;
                    break;
                }
                zvx_ycocg_inverse(y, co, cg, &r2, &g2, &b2);
                if (r2 != r || g2 != g || b2 != b) {
                    ok = 0;
                    break;
                }
            }
        }
    }
    CHECK(ok, "YCoCg-R forward+inverse is exact on all 256^3 triples");
}

/* Pack uint16 planes (8-bit values) into packed RGB24. */
static void pack_rgb8(uint16_t *r, uint16_t *g, uint16_t *b,
                      uint8_t *packed, size_t n)
{
    size_t i;
    for (i = 0; i < n; i++) {
        packed[i * 3 + 0] = (uint8_t)r[i];
        packed[i * 3 + 1] = (uint8_t)g[i];
        packed[i * 3 + 2] = (uint8_t)b[i];
    }
}

/* Encode one packed frame with codec5, decode it back, compare
 * every byte. Returns the coded length, or 0 on failure. */
static size_t codec5_roundtrip(const uint8_t *packed,
                               const uint8_t *ref,
                               int keyframe, uint32_t w, uint32_t h,
                               uint8_t *decoded, const char *name)
{
    size_t max_coded = zvx_codec5_max_size(w, h);
    uint8_t *coded = (uint8_t *)malloc(max_coded);
    size_t len = 0;
    int rc;
    char buf[128];

    if (coded == NULL) {
        CHECK(0, name);
        return 0;
    }
    len = zvx_codec5_encode_frame(packed, ref, keyframe, w, h, coded,
                                  max_coded);
    snprintf(buf, sizeof(buf), "%s: v5 encode ok", name);
    CHECK(len > 0, buf);
    if (len == 0) {
        free(coded);
        return 0;
    }
    rc = zvx_codec5_decode_frame(coded, len, ref, decoded, w, h);
    snprintf(buf, sizeof(buf), "%s: v5 decode ok", name);
    CHECK(rc == 0, buf);
    snprintf(buf, sizeof(buf), "%s: v5 bit-exact", name);
    CHECK(rc == 0 &&
              memcmp(packed, decoded, (size_t)w * h * 3) == 0,
          buf);
    free(coded);
    return len;
}

/* Flags byte of tile 0 in a keyframe payload: 9-byte frame
 * header, u32 tile length, then u32 tw, u32 th, u8 flags. */
static int keyframe_tile0_flags(const uint8_t *coded)
{
    return coded[9 + 4 + 8];
}

/* Channel-shared texture: one high-frequency base pattern carried
 * by all three channels with small fixed offsets, so Co/Cg are
 * (near-)constant and YCoCg must win the per-tile choice. A
 * smooth gradient would NOT work here — the >>1 rounding in the
 * transform puts a +/-1 sawtooth on Y that MED cannot predict —
 * which is exactly why the choice is per tile. */
static void fill_correlated(uint16_t *r, uint16_t *g, uint16_t *b,
                            uint32_t w, uint32_t h)
{
    uint32_t x, y;
    for (y = 0; y < h; y++) {
        for (x = 0; x < w; x++) {
            size_t d = (size_t)y * w + x;
            uint32_t base =
                40 + (x * x + y * 7) % 160;
            r[d] = (uint16_t)base;
            g[d] = (uint16_t)(base + 10);
            b[d] = (uint16_t)(base - 8);
        }
    }
}

static void test_codec5_frames(void)
{
    const uint32_t w = 64, h = 48;
    size_t n = (size_t)w * h, raw = n * 3;
    uint16_t *r, *g, *b;
    uint8_t *packed, *decoded, *coded;
    size_t max_coded, len;

    r = (uint16_t *)malloc(n * sizeof(uint16_t));
    g = (uint16_t *)malloc(n * sizeof(uint16_t));
    b = (uint16_t *)malloc(n * sizeof(uint16_t));
    packed = (uint8_t *)malloc(raw);
    decoded = (uint8_t *)malloc(raw);
    max_coded = zvx_codec5_max_size(w, h);
    coded = (uint8_t *)malloc(max_coded);
    CHECK(r != NULL && g != NULL && b != NULL && packed != NULL &&
              decoded != NULL && coded != NULL,
          "v5 frames setup");
    if (r == NULL || g == NULL || b == NULL || packed == NULL ||
        decoded == NULL || coded == NULL) {
        free(r);
        free(g);
        free(b);
        free(packed);
        free(decoded);
        free(coded);
        return;
    }

    /* Smooth gradient: RGB must win (YCoCg puts a +/-1 sawtooth
     * on smooth gradients that MED cannot predict). */
    fill_gradient(r, g, b, w, h);
    pack_rgb8(r, g, b, packed, n);
    len = codec5_roundtrip(packed, NULL, 1, w, h, decoded,
                           "v5 gradient 64x48");
    CHECK(len > 0 && len < raw, "v5 gradient compresses below raw");
    CHECK(len > 0 &&
              zvx_codec5_encode_frame(packed, NULL, 1, w, h, coded,
                                      max_coded) > 0 &&
              (keyframe_tile0_flags(coded) & 0x02) == 0,
          "v5 gradient tile picks RGB");

    /* Correlated channels: YCoCg must win. */
    fill_correlated(r, g, b, w, h);
    pack_rgb8(r, g, b, packed, n);
    len = codec5_roundtrip(packed, NULL, 1, w, h, decoded,
                           "v5 correlated 64x48");
    CHECK(len > 0 && len < raw, "v5 correlated compresses below raw");
    CHECK(len > 0 &&
              zvx_codec5_encode_frame(packed, NULL, 1, w, h, coded,
                                      max_coded) > 0 &&
              (keyframe_tile0_flags(coded) & 0x02) != 0,
          "v5 correlated tile picks YCoCg");

    /* Noise: raw fallback, never grows. */
    fill_noise(r, g, b, w, h);
    pack_rgb8(r, g, b, packed, n);
    len = codec5_roundtrip(packed, NULL, 1, w, h, decoded,
                           "v5 noise 64x48");
    CHECK(len > 0 && len <= raw + 64,
          "v5 noise never exceeds raw + 64 bytes");

    /* Sharp edges: checker + hard edges, bit-exact. */
    fill_checker(r, g, b, w, h);
    pack_rgb8(r, g, b, packed, n);
    codec5_roundtrip(packed, NULL, 1, w, h, decoded,
                     "v5 checker 64x48");
    fill_sharp_edge(r, g, b, w, h);
    pack_rgb8(r, g, b, packed, n);
    codec5_roundtrip(packed, NULL, 1, w, h, decoded,
                     "v5 sharp edge 64x48");

    /* Multi-frame sequence: keyframe + predicted frames, with
     * the reference chained through the decoded frames. */
    {
        const int frames = 8;
        uint8_t *prev = (uint8_t *)malloc(raw);
        int f, ok = 1;
        if (prev == NULL) {
            CHECK(0, "v5 sequence setup");
            ok = 0;
        }
        for (f = 0; f < frames && ok; f++) {
            char name[64];
            fill_moving(r, g, b, w, h, f);
            pack_rgb8(r, g, b, packed, n);
            snprintf(name, sizeof(name), "v5 moving frame %d", f);
            len = codec5_roundtrip(packed, f == 0 ? NULL : prev,
                                   f == 0, w, h, decoded, name);
            if (len == 0)
                ok = 0;
            memcpy(prev, decoded, raw);
        }
        CHECK(ok, "v5 moving sequence bit-exact");
        free(prev);
    }

    free(r);
    free(g);
    free(b);
    free(packed);
    free(decoded);
    free(coded);
}

/* A v5 frame that picks RGB tiles must produce tile payload
 * bytes identical to the v4 encoder for the same frame. */
static void test_codec5_v4_crosscheck(void)
{
    const uint32_t w = 64, h = 48;
    size_t n = (size_t)w * h;
    uint16_t *r, *g, *b;
    uint8_t *packed, *c4, *c5;
    size_t max4, max5, len4, len5;

    r = (uint16_t *)malloc(n * sizeof(uint16_t));
    g = (uint16_t *)malloc(n * sizeof(uint16_t));
    b = (uint16_t *)malloc(n * sizeof(uint16_t));
    packed = (uint8_t *)malloc(n * 3);
    max4 = zvx_codec4_max_size(w, h);
    max5 = zvx_codec5_max_size(w, h);
    c4 = (uint8_t *)malloc(max4);
    c5 = (uint8_t *)malloc(max5);
    CHECK(r != NULL && g != NULL && b != NULL && packed != NULL &&
              c4 != NULL && c5 != NULL,
          "v5/v4 cross-check setup");
    if (r == NULL || g == NULL || b == NULL || packed == NULL ||
        c4 == NULL || c5 == NULL) {
        free(r);
        free(g);
        free(b);
        free(packed);
        free(c4);
        free(c5);
        return;
    }
    fill_gradient(r, g, b, w, h);
    pack_rgb8(r, g, b, packed, n);
    len4 = zvx_codec4_encode_frame(packed, NULL, 1, w, h, c4, max4);
    len5 = zvx_codec5_encode_frame(packed, NULL, 1, w, h, c5, max5);
    CHECK(len4 > 0 && len5 > 0, "v5/v4 cross-check encodes");
    CHECK(len4 == len5 && len4 > 0 &&
              memcmp(c4, c5, len4) == 0,
          "v5 RGB-tile frame byte-identical to v4");
    free(r);
    free(g);
    free(b);
    free(packed);
    free(c4);
    free(c5);
}


/* ------------------------------------------------------------------ */
/* v0.11: codec6 — 24-context rANS (activity x channel x mode).       */
/* ------------------------------------------------------------------ */

/* Encode one packed frame with codec6, decode it back, compare
 * every byte. Returns the coded length, or 0 on failure. */
static size_t codec6_roundtrip(const uint8_t *packed,
                               const uint8_t *ref,
                               int keyframe, uint32_t w, uint32_t h,
                               uint8_t *decoded, const char *name)
{
    size_t max_coded = zvx_codec6_max_size(w, h);
    uint8_t *coded = (uint8_t *)malloc(max_coded);
    size_t len = 0;
    int rc;
    char buf[128];

    if (coded == NULL) {
        CHECK(0, name);
        return 0;
    }
    len = zvx_codec6_encode_frame(packed, ref, keyframe, w, h, coded,
                                  max_coded);
    snprintf(buf, sizeof(buf), "%s: v6 encode ok", name);
    CHECK(len > 0, buf);
    if (len == 0) {
        free(coded);
        return 0;
    }
    rc = zvx_codec6_decode_frame(coded, len, ref, decoded, w, h);
    snprintf(buf, sizeof(buf), "%s: v6 decode ok", name);
    CHECK(rc == 0, buf);
    snprintf(buf, sizeof(buf), "%s: v6 bit-exact", name);
    CHECK(rc == 0 &&
              memcmp(packed, decoded, (size_t)w * h * 3) == 0,
          buf);
    free(coded);
    return len;
}

static void test_codec6_frames(void)
{
    const uint32_t w = 64, h = 48;
    size_t n = (size_t)w * h, raw = n * 3;
    uint16_t *r, *g, *b;
    uint8_t *packed, *decoded;
    size_t len;

    r = (uint16_t *)malloc(n * sizeof(uint16_t));
    g = (uint16_t *)malloc(n * sizeof(uint16_t));
    b = (uint16_t *)malloc(n * sizeof(uint16_t));
    packed = (uint8_t *)malloc(raw);
    decoded = (uint8_t *)malloc(raw);
    CHECK(r != NULL && g != NULL && b != NULL && packed != NULL &&
              decoded != NULL,
          "v6 frames setup");
    if (r == NULL || g == NULL || b == NULL || packed == NULL ||
        decoded == NULL) {
        free(r);
        free(g);
        free(b);
        free(packed);
        free(decoded);
        return;
    }

    fill_gradient(r, g, b, w, h);
    pack_rgb8(r, g, b, packed, n);
    len = codec6_roundtrip(packed, NULL, 1, w, h, decoded,
                           "v6 gradient 64x48");
    CHECK(len > 0 && len < raw, "v6 gradient compresses below raw");

    fill_correlated(r, g, b, w, h);
    pack_rgb8(r, g, b, packed, n);
    len = codec6_roundtrip(packed, NULL, 1, w, h, decoded,
                           "v6 correlated 64x48");
    CHECK(len > 0 && len < raw,
          "v6 correlated compresses below raw");

    /* Noise: 24 tables must not break the raw fallback bound. */
    fill_noise(r, g, b, w, h);
    pack_rgb8(r, g, b, packed, n);
    len = codec6_roundtrip(packed, NULL, 1, w, h, decoded,
                           "v6 noise 64x48");
    CHECK(len > 0 && len <= raw + 64,
          "v6 noise never exceeds raw + 64 bytes");

    fill_checker(r, g, b, w, h);
    pack_rgb8(r, g, b, packed, n);
    codec6_roundtrip(packed, NULL, 1, w, h, decoded,
                     "v6 checker 64x48");
    fill_sharp_edge(r, g, b, w, h);
    pack_rgb8(r, g, b, packed, n);
    codec6_roundtrip(packed, NULL, 1, w, h, decoded,
                     "v6 sharp edge 64x48");

    /* Flat frame: single-symbol contexts (freq 4096) in the
     * packed decode table. */
    memset(packed, 128, raw);
    codec6_roundtrip(packed, NULL, 1, w, h, decoded,
                     "v6 flat 64x48");

    free(r);
    free(g);
    free(b);
    free(packed);
    free(decoded);
}

/* The 24-context model must beat the v5 4-context model on a
 * moving sequence (intra/inter and channel splits), and a
 * multi-tile frame must round-trip. */
static void test_codec6_beats_v5(void)
{
    const uint32_t w = 320, h = 240;
    const int frames = 8;
    size_t n = (size_t)w * h, raw = n * 3;
    uint16_t *r, *g, *b;
    uint8_t *packed, *decoded, *prev, *c5, *c6;
    size_t max5 = zvx_codec5_max_size(w, h);
    size_t max6 = zvx_codec6_max_size(w, h);
    size_t total5 = 0, total6 = 0;
    int f, ok = 1;

    r = (uint16_t *)malloc(n * sizeof(uint16_t));
    g = (uint16_t *)malloc(n * sizeof(uint16_t));
    b = (uint16_t *)malloc(n * sizeof(uint16_t));
    packed = (uint8_t *)malloc(raw);
    decoded = (uint8_t *)malloc(raw);
    prev = (uint8_t *)malloc(raw);
    c5 = (uint8_t *)malloc(max5);
    c6 = (uint8_t *)malloc(max6);
    CHECK(r != NULL && g != NULL && b != NULL && packed != NULL &&
              decoded != NULL && prev != NULL && c5 != NULL &&
              c6 != NULL,
          "v6 vs v5 setup");
    if (r == NULL || g == NULL || b == NULL || packed == NULL ||
        decoded == NULL || prev == NULL || c5 == NULL || c6 == NULL) {
        ok = 0;
    }
    for (f = 0; f < frames && ok; f++) {
        size_t len5, len6;
        fill_moving(r, g, b, w, h, f);
        pack_rgb8(r, g, b, packed, n);
        len5 = zvx_codec5_encode_frame(packed, f == 0 ? NULL : prev,
                                       f == 0, w, h, c5, max5);
        len6 = zvx_codec6_encode_frame(packed, f == 0 ? NULL : prev,
                                       f == 0, w, h, c6, max6);
        if (len5 == 0 || len6 == 0 ||
            zvx_codec6_decode_frame(c6, len6,
                                    f == 0 ? NULL : prev,
                                    decoded, w, h) != 0 ||
            memcmp(packed, decoded, raw) != 0) {
            ok = 0;
            break;
        }
        total5 += len5;
        total6 += len6;
        memcpy(prev, packed, raw);
    }
    CHECK(ok, "v6 moving 320x240 sequence bit-exact");
    CHECK(ok && total6 < total5,
          "v6 24-context smaller than v5 on moving sequence");
    free(r);
    free(g);
    free(b);
    free(packed);
    free(decoded);
    free(prev);
    free(c5);
    free(c6);

    /* Multi-tile frame (600x520 crosses the 512 tile grid). */
    {
        const uint32_t mw = 600, mh = 520;
        size_t mn = (size_t)mw * mh, mraw = mn * 3;
        uint16_t *mr = (uint16_t *)malloc(mn * sizeof(uint16_t));
        uint16_t *mg = (uint16_t *)malloc(mn * sizeof(uint16_t));
        uint16_t *mb = (uint16_t *)malloc(mn * sizeof(uint16_t));
        uint8_t *mpacked = (uint8_t *)malloc(mraw);
        uint8_t *mdecoded = (uint8_t *)malloc(mraw);
        CHECK(mr != NULL && mg != NULL && mb != NULL &&
                  mpacked != NULL && mdecoded != NULL,
              "v6 multi-tile setup");
        if (mr != NULL && mg != NULL && mb != NULL &&
            mpacked != NULL && mdecoded != NULL) {
            fill_moving(mr, mg, mb, mw, mh, 3);
            pack_rgb8(mr, mg, mb, mpacked, mn);
            codec6_roundtrip(mpacked, NULL, 1, mw, mh, mdecoded,
                             "v6 multi-tile 600x520");
        }
        free(mr);
        free(mg);
        free(mb);
        free(mpacked);
        free(mdecoded);
    }
}


/* ------------------------------------------------------------------ */
/* v0.12: codec7 — Exp-Golomb bit-packed frequency tables.            */
/* ------------------------------------------------------------------ */

/* Encode one packed frame with codec7, decode it back, compare
 * every byte. Returns the coded length, or 0 on failure. */
static size_t codec7_roundtrip(const uint8_t *packed,
                               const uint8_t *ref,
                               int keyframe, uint32_t w, uint32_t h,
                               uint8_t *decoded, const char *name)
{
    size_t max_coded = zvx_codec7_max_size(w, h);
    uint8_t *coded = (uint8_t *)malloc(max_coded);
    size_t len = 0;
    int rc;
    char buf[128];

    if (coded == NULL) {
        CHECK(0, name);
        return 0;
    }
    len = zvx_codec7_encode_frame(packed, ref, keyframe, w, h, coded,
                                  max_coded);
    snprintf(buf, sizeof(buf), "%s: v7 encode ok", name);
    CHECK(len > 0, buf);
    if (len == 0) {
        free(coded);
        return 0;
    }
    rc = zvx_codec7_decode_frame(coded, len, ref, decoded, w, h);
    snprintf(buf, sizeof(buf), "%s: v7 decode ok", name);
    CHECK(rc == 0, buf);
    snprintf(buf, sizeof(buf), "%s: v7 bit-exact", name);
    CHECK(rc == 0 &&
              memcmp(packed, decoded, (size_t)w * h * 3) == 0,
          buf);
    free(coded);
    return len;
}

static void test_codec7_frames(void)
{
    const uint32_t w = 64, h = 48;
    size_t n = (size_t)w * h, raw = n * 3;
    uint16_t *r, *g, *b;
    uint8_t *packed, *decoded;
    size_t len;

    r = (uint16_t *)malloc(n * sizeof(uint16_t));
    g = (uint16_t *)malloc(n * sizeof(uint16_t));
    b = (uint16_t *)malloc(n * sizeof(uint16_t));
    packed = (uint8_t *)malloc(raw);
    decoded = (uint8_t *)malloc(raw);
    CHECK(r != NULL && g != NULL && b != NULL && packed != NULL &&
              decoded != NULL,
          "v7 frames setup");
    if (r == NULL || g == NULL || b == NULL || packed == NULL ||
        decoded == NULL) {
        free(r);
        free(g);
        free(b);
        free(packed);
        free(decoded);
        return;
    }

    fill_gradient(r, g, b, w, h);
    pack_rgb8(r, g, b, packed, n);
    len = codec7_roundtrip(packed, NULL, 1, w, h, decoded,
                           "v7 gradient 64x48");
    CHECK(len > 0 && len < raw, "v7 gradient compresses below raw");

    fill_correlated(r, g, b, w, h);
    pack_rgb8(r, g, b, packed, n);
    len = codec7_roundtrip(packed, NULL, 1, w, h, decoded,
                           "v7 correlated 64x48");
    CHECK(len > 0 && len < raw,
          "v7 correlated compresses below raw");

    /* Noise: compressed tables must not break the raw fallback. */
    fill_noise(r, g, b, w, h);
    pack_rgb8(r, g, b, packed, n);
    len = codec7_roundtrip(packed, NULL, 1, w, h, decoded,
                           "v7 noise 64x48");
    CHECK(len > 0 && len <= raw + 64,
          "v7 noise never exceeds raw + 64 bytes");

    fill_checker(r, g, b, w, h);
    pack_rgb8(r, g, b, packed, n);
    codec7_roundtrip(packed, NULL, 1, w, h, decoded,
                     "v7 checker 64x48");
    fill_sharp_edge(r, g, b, w, h);
    pack_rgb8(r, g, b, packed, n);
    codec7_roundtrip(packed, NULL, 1, w, h, decoded,
                     "v7 sharp edge 64x48");

    /* Flat frame: single-symbol contexts, freq 4096, so the
     * table code is freq - 1 = 4095 (12 leading zeros, the
     * longest legal Exp-Golomb code in a table). */
    memset(packed, 128, raw);
    codec7_roundtrip(packed, NULL, 1, w, h, decoded,
                     "v7 flat 64x48");

    /* Tiny frames: 1x1 and 3x2 (single small tile, exact
     * transform estimate path). */
    {
        uint8_t tiny[3] = { 10, 200, 90 };
        uint8_t tiny_dec[3] = { 0, 0, 0 };
        codec7_roundtrip(tiny, NULL, 1, 1, 1, tiny_dec, "v7 1x1");
    }
    {
        uint8_t tiny[18] = { 0, 0, 0, 255, 255, 255, 128, 0, 255,
                             255, 128, 0, 0, 255, 128, 90, 90, 90 };
        uint8_t tiny_dec[18];
        codec7_roundtrip(tiny, NULL, 1, 3, 2, tiny_dec, "v7 3x2");
    }

    free(r);
    free(g);
    free(b);
    free(packed);
    free(decoded);
}

/* Compressed tables must make codec7 smaller than codec6 on a
 * moving sequence (same residuals, same rANS stream, smaller
 * tables), multi-tile frames must round-trip, and corrupt
 * table data must be rejected. */
static void test_codec7_beats_v6(void)
{
    const uint32_t w = 320, h = 240;
    const int frames = 8;
    size_t n = (size_t)w * h, raw = n * 3;
    uint16_t *r, *g, *b;
    uint8_t *packed, *decoded, *prev, *c6, *c7;
    size_t max6 = zvx_codec6_max_size(w, h);
    size_t max7 = zvx_codec7_max_size(w, h);
    size_t total6 = 0, total7 = 0, len7 = 0;
    int f, ok = 1;

    r = (uint16_t *)malloc(n * sizeof(uint16_t));
    g = (uint16_t *)malloc(n * sizeof(uint16_t));
    b = (uint16_t *)malloc(n * sizeof(uint16_t));
    packed = (uint8_t *)malloc(raw);
    decoded = (uint8_t *)malloc(raw);
    prev = (uint8_t *)malloc(raw);
    c6 = (uint8_t *)malloc(max6);
    c7 = (uint8_t *)malloc(max7);
    CHECK(r != NULL && g != NULL && b != NULL && packed != NULL &&
              decoded != NULL && prev != NULL && c6 != NULL &&
              c7 != NULL,
          "v7 vs v6 setup");
    if (r == NULL || g == NULL || b == NULL || packed == NULL ||
        decoded == NULL || prev == NULL || c6 == NULL || c7 == NULL) {
        ok = 0;
    }
    for (f = 0; f < frames && ok; f++) {
        size_t len6;
        fill_moving(r, g, b, w, h, f);
        pack_rgb8(r, g, b, packed, n);
        len6 = zvx_codec6_encode_frame(packed, f == 0 ? NULL : prev,
                                       f == 0, w, h, c6, max6);
        len7 = zvx_codec7_encode_frame(packed, f == 0 ? NULL : prev,
                                       f == 0, w, h, c7, max7);
        if (len6 == 0 || len7 == 0 ||
            zvx_codec7_decode_frame(c7, len7,
                                    f == 0 ? NULL : prev,
                                    decoded, w, h) != 0 ||
            memcmp(packed, decoded, raw) != 0) {
            ok = 0;
            break;
        }
        total6 += len6;
        total7 += len7;
        memcpy(prev, packed, raw);
    }
    CHECK(ok, "v7 moving 320x240 sequence bit-exact");
    CHECK(ok && total7 < total6,
          "v7 compressed tables smaller than v6 on moving sequence");

    /* Corrupt table count: keyframe payload is 9-byte frame
     * header + u32 tile length + 9-byte tile header, then the
     * first context's count varint. Overwrite it with a huge
     * count (> nsyms) -- the decoder must reject it. Re-encode
     * frame 0 as a keyframe first so the layout is known. */
    if (ok) {
        fill_moving(r, g, b, w, h, 0);
        pack_rgb8(r, g, b, packed, n);
        len7 = zvx_codec7_encode_frame(packed, NULL, 1, w, h, c7,
                                       max7);
        CHECK(len7 > 30, "v7 corrupt-table setup encodes");
        if (len7 > 30) {
            uint8_t saved[3];
            memcpy(saved, c7 + 22, 3);
            c7[22] = 0xff;
            c7[23] = 0xff;
            c7[24] = 0x03;
            CHECK(zvx_codec7_decode_frame(c7, len7, NULL, decoded,
                                          w, h) != 0,
                  "v7 huge table count rejected");
            memcpy(c7 + 22, saved, 3);
            CHECK(zvx_codec7_decode_frame(c7, len7 - 1, NULL,
                                          decoded, w, h) != 0,
                  "v7 truncated frame rejected");
            CHECK(zvx_codec7_decode_frame(c7, len7, NULL, decoded,
                                          w, h) == 0 &&
                      memcmp(packed, decoded, raw) == 0,
                  "v7 restored frame still bit-exact");
        }
    }
    free(r);
    free(g);
    free(b);
    free(packed);
    free(decoded);
    free(prev);
    free(c6);
    free(c7);

    /* Multi-tile frame (600x520 crosses the 512 tile grid). */
    {
        const uint32_t mw = 600, mh = 520;
        size_t mn = (size_t)mw * mh, mraw = mn * 3;
        uint16_t *mr = (uint16_t *)malloc(mn * sizeof(uint16_t));
        uint16_t *mg = (uint16_t *)malloc(mn * sizeof(uint16_t));
        uint16_t *mb = (uint16_t *)malloc(mn * sizeof(uint16_t));
        uint8_t *mpacked = (uint8_t *)malloc(mraw);
        uint8_t *mdecoded = (uint8_t *)malloc(mraw);
        CHECK(mr != NULL && mg != NULL && mb != NULL &&
                  mpacked != NULL && mdecoded != NULL,
              "v7 multi-tile setup");
        if (mr != NULL && mg != NULL && mb != NULL &&
            mpacked != NULL && mdecoded != NULL) {
            fill_moving(mr, mg, mb, mw, mh, 3);
            pack_rgb8(mr, mg, mb, mpacked, mn);
            codec7_roundtrip(mpacked, NULL, 1, mw, mh, mdecoded,
                             "v7 multi-tile 600x520");
        }
        free(mr);
        free(mg);
        free(mb);
        free(mpacked);
        free(mdecoded);
    }
}

/* ------------------------------------------------------------------ */
/* v0.13: codec8 — 48-context rANS (prev-symbol-zero split).            */
/* ------------------------------------------------------------------ */

/* Encode one packed frame with codec8, decode it back, compare
 * every byte. Returns the coded length, or 0 on failure. */
static size_t codec8_roundtrip(const uint8_t *packed,
                               const uint8_t *ref,
                               int keyframe, uint32_t w, uint32_t h,
                               uint8_t *decoded, const char *name)
{
    size_t max_coded = zvx_codec8_max_size(w, h);
    uint8_t *coded = (uint8_t *)malloc(max_coded);
    size_t len = 0;
    int rc;
    char buf[128];

    if (coded == NULL) {
        CHECK(0, name);
        return 0;
    }
    len = zvx_codec8_encode_frame(packed, ref, keyframe, w, h, coded,
                                  max_coded);
    snprintf(buf, sizeof(buf), "%s: v8 encode ok", name);
    CHECK(len > 0, buf);
    if (len == 0) {
        free(coded);
        return 0;
    }
    rc = zvx_codec8_decode_frame(coded, len, ref, decoded, w, h);
    snprintf(buf, sizeof(buf), "%s: v8 decode ok", name);
    CHECK(rc == 0, buf);
    snprintf(buf, sizeof(buf), "%s: v8 bit-exact", name);
    CHECK(rc == 0 &&
              memcmp(packed, decoded, (size_t)w * h * 3) == 0,
          buf);
    free(coded);
    return len;
}

static void test_codec8_frames(void)
{
    const uint32_t w = 64, h = 48;
    size_t n = (size_t)w * h, raw = n * 3;
    uint16_t *r, *g, *b;
    uint8_t *packed, *decoded;
    size_t len;

    r = (uint16_t *)malloc(n * sizeof(uint16_t));
    g = (uint16_t *)malloc(n * sizeof(uint16_t));
    b = (uint16_t *)malloc(n * sizeof(uint16_t));
    packed = (uint8_t *)malloc(raw);
    decoded = (uint8_t *)malloc(raw);
    CHECK(r != NULL && g != NULL && b != NULL && packed != NULL &&
              decoded != NULL,
          "v8 frames setup");
    if (r == NULL || g == NULL || b == NULL || packed == NULL ||
        decoded == NULL) {
        free(r);
        free(g);
        free(b);
        free(packed);
        free(decoded);
        return;
    }

    fill_gradient(r, g, b, w, h);
    pack_rgb8(r, g, b, packed, n);
    len = codec8_roundtrip(packed, NULL, 1, w, h, decoded,
                           "v8 gradient 64x48");
    CHECK(len > 0 && len < raw, "v8 gradient compresses below raw");

    fill_correlated(r, g, b, w, h);
    pack_rgb8(r, g, b, packed, n);
    len = codec8_roundtrip(packed, NULL, 1, w, h, decoded,
                           "v8 correlated 64x48");
    CHECK(len > 0 && len < raw,
          "v8 correlated compresses below raw");

    /* Noise: compressed tables must not break the raw fallback. */
    fill_noise(r, g, b, w, h);
    pack_rgb8(r, g, b, packed, n);
    len = codec8_roundtrip(packed, NULL, 1, w, h, decoded,
                           "v8 noise 64x48");
    CHECK(len > 0 && len <= raw + 64,
          "v8 noise never exceeds raw + 64 bytes");

    fill_checker(r, g, b, w, h);
    pack_rgb8(r, g, b, packed, n);
    codec8_roundtrip(packed, NULL, 1, w, h, decoded,
                     "v8 checker 64x48");
    fill_sharp_edge(r, g, b, w, h);
    pack_rgb8(r, g, b, packed, n);
    codec8_roundtrip(packed, NULL, 1, w, h, decoded,
                     "v8 sharp edge 64x48");

    /* Flat frame: single-symbol contexts, freq 4096, so the
     * table code is freq - 1 = 4095 (12 leading zeros, the
     * longest legal Exp-Golomb code in a table). */
    memset(packed, 128, raw);
    codec8_roundtrip(packed, NULL, 1, w, h, decoded,
                     "v8 flat 64x48");

    /* Tiny frames: 1x1 and 3x2 (single small tile, exact
     * transform estimate path). */
    {
        uint8_t tiny[3] = { 10, 200, 90 };
        uint8_t tiny_dec[3] = { 0, 0, 0 };
        codec8_roundtrip(tiny, NULL, 1, 1, 1, tiny_dec, "v8 1x1");
    }
    {
        uint8_t tiny[18] = { 0, 0, 0, 255, 255, 255, 128, 0, 255,
                             255, 128, 0, 0, 255, 128, 90, 90, 90 };
        uint8_t tiny_dec[18];
        codec8_roundtrip(tiny, NULL, 1, 3, 2, tiny_dec, "v8 3x2");
    }

    free(r);
    free(g);
    free(b);
    free(packed);
    free(decoded);
}

/* Correlated channels + small deterministic texture, shifting
 * per frame: residuals are mostly small-but-nonzero, which is
 * what the prev-zero context split exploits. (The plain
 * fill_moving gradient is too deterministic: residuals are
 * near-all zero, the split gains nothing and its extra tables
 * make codec8 ~6% larger there -- measured, not hidden.) */
static void fill_textured_moving(uint16_t *r, uint16_t *g, uint16_t *b,
                                 uint32_t w, uint32_t h, int n)
{
    uint32_t x, y;
    uint32_t seed = 12345u + (uint32_t)n * 999u;
    for (y = 0; y < h; y++) {
        for (x = 0; x < w; x++) {
            size_t d = (size_t)y * w + x;
            int base = (int)((x * 3 + y * 2 + (uint32_t)n * 7) % 200) + 20;
            int t;
            seed = seed * 1664525u + 1013904223u;
            t = (int)((seed >> 16) & 15u) - 8;
            r[d] = (uint16_t)(base + t);
            g[d] = (uint16_t)(base + 10 + t / 2);
            b[d] = (uint16_t)(base + 20 - t);
        }
    }
}

/* The prev-zero context split must make codec8 smaller than
 * codec7 on a textured moving sequence, multi-tile frames must
 * round-trip, and corrupt table data must be rejected. */
static void test_codec8_beats_v7(void)
{
    const uint32_t w = 320, h = 240;
    const int frames = 8;
    size_t n = (size_t)w * h, raw = n * 3;
    uint16_t *r, *g, *b;
    uint8_t *packed, *decoded, *prev, *c7, *c8;
    size_t max7 = zvx_codec7_max_size(w, h);
    size_t max8 = zvx_codec8_max_size(w, h);
    size_t total7 = 0, total8 = 0, len8 = 0;
    int f, ok = 1;

    r = (uint16_t *)malloc(n * sizeof(uint16_t));
    g = (uint16_t *)malloc(n * sizeof(uint16_t));
    b = (uint16_t *)malloc(n * sizeof(uint16_t));
    packed = (uint8_t *)malloc(raw);
    decoded = (uint8_t *)malloc(raw);
    prev = (uint8_t *)malloc(raw);
    c7 = (uint8_t *)malloc(max7);
    c8 = (uint8_t *)malloc(max8);
    CHECK(r != NULL && g != NULL && b != NULL && packed != NULL &&
              decoded != NULL && prev != NULL && c7 != NULL &&
              c8 != NULL,
          "v8 vs v7 setup");
    if (r == NULL || g == NULL || b == NULL || packed == NULL ||
        decoded == NULL || prev == NULL || c7 == NULL || c8 == NULL) {
        ok = 0;
    }
    for (f = 0; f < frames && ok; f++) {
        size_t len7;
        fill_textured_moving(r, g, b, w, h, f);
        pack_rgb8(r, g, b, packed, n);
        len7 = zvx_codec7_encode_frame(packed, f == 0 ? NULL : prev,
                                       f == 0, w, h, c7, max7);
        len8 = zvx_codec8_encode_frame(packed, f == 0 ? NULL : prev,
                                       f == 0, w, h, c8, max8);
        if (len7 == 0 || len8 == 0 ||
            zvx_codec8_decode_frame(c8, len8,
                                    f == 0 ? NULL : prev,
                                    decoded, w, h) != 0 ||
            memcmp(packed, decoded, raw) != 0) {
            ok = 0;
            break;
        }
        total7 += len7;
        total8 += len8;
        memcpy(prev, packed, raw);
    }
    CHECK(ok, "v8 textured moving 320x240 sequence bit-exact");
    CHECK(ok && total8 < total7,
          "v8 prev-zero split smaller than v7 on textured sequence");

    /* Corrupt table count: keyframe payload is 9-byte frame
     * header + u32 tile length + 9-byte tile header, then the
     * first context's count varint. Overwrite it with a huge
     * count (> nsyms) -- the decoder must reject it. Re-encode
     * frame 0 as a keyframe first so the layout is known. */
    if (ok) {
        fill_textured_moving(r, g, b, w, h, 0);
        pack_rgb8(r, g, b, packed, n);
        len8 = zvx_codec8_encode_frame(packed, NULL, 1, w, h, c8,
                                       max8);
        CHECK(len8 > 30, "v8 corrupt-table setup encodes");
        if (len8 > 30) {
            uint8_t saved[3];
            memcpy(saved, c8 + 22, 3);
            c8[22] = 0xff;
            c8[23] = 0xff;
            c8[24] = 0x03;
            CHECK(zvx_codec8_decode_frame(c8, len8, NULL, decoded,
                                          w, h) != 0,
                  "v8 huge table count rejected");
            memcpy(c8 + 22, saved, 3);
            CHECK(zvx_codec8_decode_frame(c8, len8 - 1, NULL,
                                          decoded, w, h) != 0,
                  "v8 truncated frame rejected");
            CHECK(zvx_codec8_decode_frame(c8, len8, NULL, decoded,
                                          w, h) == 0 &&
                      memcmp(packed, decoded, raw) == 0,
                  "v8 restored frame still bit-exact");
        }
    }
    free(r);
    free(g);
    free(b);
    free(packed);
    free(decoded);
    free(prev);
    free(c7);
    free(c8);

    /* Multi-tile frame (600x520 crosses the 512 tile grid). */
    {
        const uint32_t mw = 600, mh = 520;
        size_t mn = (size_t)mw * mh, mraw = mn * 3;
        uint16_t *mr = (uint16_t *)malloc(mn * sizeof(uint16_t));
        uint16_t *mg = (uint16_t *)malloc(mn * sizeof(uint16_t));
        uint16_t *mb = (uint16_t *)malloc(mn * sizeof(uint16_t));
        uint8_t *mpacked = (uint8_t *)malloc(mraw);
        uint8_t *mdecoded = (uint8_t *)malloc(mraw);
        CHECK(mr != NULL && mg != NULL && mb != NULL &&
                  mpacked != NULL && mdecoded != NULL,
              "v8 multi-tile setup");
        if (mr != NULL && mg != NULL && mb != NULL &&
            mpacked != NULL && mdecoded != NULL) {
            fill_moving(mr, mg, mb, mw, mh, 3);
            pack_rgb8(mr, mg, mb, mpacked, mn);
            codec8_roundtrip(mpacked, NULL, 1, mw, mh, mdecoded,
                             "v8 multi-tile 600x520");
        }
        free(mr);
        free(mg);
        free(mb);
        free(mpacked);
        free(mdecoded);
    }
}


/* ------------------------------------------------------------------ */
/* v0.15: codec9 — entropy mode decision + bit-packed mode/MV.         */
/* ------------------------------------------------------------------ */

/* Encode one packed frame with codec9, decode it back, compare
 * every byte. Returns the coded length, or 0 on failure. */
static size_t codec9_roundtrip(const uint8_t *packed,
                               const uint8_t *ref,
                               int keyframe, uint32_t w, uint32_t h,
                               uint8_t *decoded, const char *name)
{
    size_t max_coded = zvx_codec9_max_size(w, h);
    uint8_t *coded = (uint8_t *)malloc(max_coded);
    size_t len = 0;
    int rc;
    char buf[128];

    if (coded == NULL) {
        CHECK(0, name);
        return 0;
    }
    len = zvx_codec9_encode_frame(packed, ref, keyframe, w, h, coded,
                                  max_coded);
    snprintf(buf, sizeof(buf), "%s: v9 encode ok", name);
    CHECK(len > 0, buf);
    if (len == 0) {
        free(coded);
        return 0;
    }
    rc = zvx_codec9_decode_frame(coded, len, ref, decoded, w, h);
    snprintf(buf, sizeof(buf), "%s: v9 decode ok", name);
    CHECK(rc == 0, buf);
    snprintf(buf, sizeof(buf), "%s: v9 bit-exact", name);
    CHECK(rc == 0 &&
              memcmp(packed, decoded, (size_t)w * h * 3) == 0,
          buf);
    free(coded);
    return len;
}

static void test_codec9_frames(void)
{
    const uint32_t w = 64, h = 48;
    size_t n = (size_t)w * h, raw = n * 3;
    uint16_t *r, *g, *b;
    uint8_t *packed, *decoded, *prev;
    size_t len;

    r = (uint16_t *)malloc(n * sizeof(uint16_t));
    g = (uint16_t *)malloc(n * sizeof(uint16_t));
    b = (uint16_t *)malloc(n * sizeof(uint16_t));
    packed = (uint8_t *)malloc(raw);
    decoded = (uint8_t *)malloc(raw);
    prev = (uint8_t *)malloc(raw);
    CHECK(r != NULL && g != NULL && b != NULL && packed != NULL &&
              decoded != NULL && prev != NULL,
          "v9 frames setup");
    if (r == NULL || g == NULL || b == NULL || packed == NULL ||
        decoded == NULL || prev == NULL) {
        free(r);
        free(g);
        free(b);
        free(packed);
        free(decoded);
        free(prev);
        return;
    }

    fill_gradient(r, g, b, w, h);
    pack_rgb8(r, g, b, packed, n);
    len = codec9_roundtrip(packed, NULL, 1, w, h, decoded,
                           "v9 gradient 64x48");
    CHECK(len > 0 && len < raw, "v9 gradient compresses below raw");

    fill_noise(r, g, b, w, h);
    pack_rgb8(r, g, b, packed, n);
    len = codec9_roundtrip(packed, NULL, 1, w, h, decoded,
                           "v9 noise 64x48");
    CHECK(len > 0 && len <= raw + 64,
          "v9 noise never exceeds raw + 64 bytes");

    /* Predicted frames: moving square over a gradient. The
     * background blocks code intra for ~nothing (entropy skip),
     * the square blocks go inter with MVs the predictor mostly
     * reproduces -- both v9 paths in one sequence. */
    {
        int f, ok = 1;
        for (f = 0; f < 6; f++) {
            fill_moving(r, g, b, w, h, f);
            pack_rgb8(r, g, b, packed, n);
            len = codec9_roundtrip(packed, f == 0 ? NULL : prev,
                                   f == 0, w, h, decoded,
                                   "v9 moving sequence");
            if (len == 0)
                ok = 0;
            memcpy(prev, packed, raw);
        }
        CHECK(ok, "v9 moving sequence frames round-trip");
    }

    /* Tiny frames (partial blocks, mode bits not byte-aligned). */
    {
        uint8_t tiny[3 * 3 * 2] = { 10, 20, 30, 40, 50, 60,
                                    70, 80, 90, 15, 25, 35,
                                    45, 55, 65, 75, 85, 95 };
        uint8_t tiny_dec[3 * 3 * 2];
        codec9_roundtrip(tiny, NULL, 1, 1, 1, tiny_dec, "v9 1x1");
        codec9_roundtrip(tiny, NULL, 1, 3, 2, tiny_dec, "v9 3x2");
        /* Predicted tiny frame: 3x2 = one partial block. */
        codec9_roundtrip(tiny, tiny, 0, 3, 2, tiny_dec,
                         "v9 3x2 predicted");
    }

    free(r);
    free(g);
    free(b);
    free(packed);
    free(decoded);
    free(prev);
}

/* Smooth scene + per-frame independent noise: the temporal
 * pattern aligns (SAD loves inter) but the inter residual is
 * the difference of two noise fields, so its entropy beats
 * intra's only in SAD's imagination. This is the bench-footage
 * situation in miniature; the entropy decision must make
 * codec9 smaller than codec8 here. */
static int noisy_cell(uint32_t cx, uint32_t cy)
{
    uint32_t v = cx * 2654435761u ^ cy * 2246822519u;
    v ^= v >> 13;
    v *= 3266489917u;
    v ^= v >> 16;
    return (int)(v & 127u);
}

static void fill_noisy_moving(uint16_t *r, uint16_t *g, uint16_t *b,
                              uint32_t w, uint32_t h, int n)
{
    uint32_t x, y;
    uint32_t seed = 777u + (uint32_t)n * 31337u;
    for (y = 0; y < h; y++) {
        for (x = 0; x < w; x++) {
            size_t d = (size_t)y * w + x;
            /* Smooth value-noise texture (8px cells, bilinear)
             * translating 2px/frame: spatially predictable and
             * temporally aligned, like camera footage. */
            uint32_t sx = x + (uint32_t)n * 2;
            uint32_t cx = sx / 8, cy = y / 8;
            int fx = (int)(sx % 8), fy = (int)(y % 8);
            int v00 = noisy_cell(cx, cy);
            int v10 = noisy_cell(cx + 1, cy);
            int v01 = noisy_cell(cx, cy + 1);
            int v11 = noisy_cell(cx + 1, cy + 1);
            int base = 60 + (v00 * (8 - fx) * (8 - fy) +
                             v10 * fx * (8 - fy) +
                             v01 * (8 - fx) * fy +
                             v11 * fx * fy) / 64;
            int t;
            seed = seed * 1664525u + 1013904223u;
            t = (int)((seed >> 16) & 15u) - 8;
            r[d] = (uint16_t)(base + t);
            g[d] = (uint16_t)(base + 30 + t / 2);
            b[d] = (uint16_t)(base + 60 - t / 2);
        }
    }
}


/* Fine-grained (3px cells) value-noise texture with +-8
 * per-pixel noise: at 1024x768 the predicted frames'
 * residuals are structured enough that the v13 new entropy
 * mode (flag/magnitude/sign/tail split) beats the old
 * structure despite its table overhead. */
static int fine_cell(uint32_t cx, uint32_t cy)
{
    uint32_t v = cx * 2654435761u ^ cy * 2246822519u;
    v ^= v >> 13;
    v *= 3266489917u;
    v ^= v >> 16;
    return (int)(v & 255u);
}

static void fill_fine_texture_moving(uint16_t *r, uint16_t *g, uint16_t *b,
                                uint32_t w, uint32_t h, int n)
{
    uint32_t x, y;
    uint32_t seed = 777u + (uint32_t)n * 31337u;
    for (y = 0; y < h; y++) {
        for (x = 0; x < w; x++) {
            size_t d = (size_t)y * w + x;
            uint32_t sx = x + (uint32_t)n * 2;
            uint32_t cx = sx / 3, cy = y / 3;
            int fx = (int)(sx % 3), fy = (int)(y % 3);
            int v00 = fine_cell(cx, cy);
            int v10 = fine_cell(cx + 1, cy);
            int v01 = fine_cell(cx, cy + 1);
            int v11 = fine_cell(cx + 1, cy + 1);
            int base = (v00 * (3 - fx) * (3 - fy) +
                        v10 * fx * (3 - fy) +
                        v01 * (3 - fx) * fy +
                        v11 * fx * fy) / 9;
            int t, vr, vg, vb;
            seed = seed * 1664525u + 1013904223u;
            t = (int)((seed >> 16) & 15u) - 8;
            vr = base + t;
            vg = base + 30 + t / 2;
            vb = base + 60 - t / 2;
            r[d] = (uint16_t)(vr < 0 ? 0 : vr > 255 ? 255 : vr);
            g[d] = (uint16_t)(vg < 0 ? 0 : vg > 255 ? 255 : vg);
            b[d] = (uint16_t)(vb < 0 ? 0 : vb > 255 ? 255 : vb);
        }
    }
}

/* codec9 must beat codec8 on (a) a noisy moving sequence
 * (entropy mode decision) and (b) a clean moving sequence
 * (bit-packed mode/MV section), multi-tile frames must
 * round-trip, and corrupt mode/MV data must be rejected. */
static void test_codec9_beats_v8(void)
{
    const uint32_t w = 320, h = 240;
    const int frames = 8;
    size_t n = (size_t)w * h, raw = n * 3;
    uint16_t *r, *g, *b;
    uint8_t *packed, *decoded, *prev, *c8, *c9;
    size_t max8 = zvx_codec8_max_size(w, h);
    size_t max9 = zvx_codec9_max_size(w, h);
    size_t total8 = 0, total9 = 0, len9 = 0;
    int f, ok = 1;

    r = (uint16_t *)malloc(n * sizeof(uint16_t));
    g = (uint16_t *)malloc(n * sizeof(uint16_t));
    b = (uint16_t *)malloc(n * sizeof(uint16_t));
    packed = (uint8_t *)malloc(raw);
    decoded = (uint8_t *)malloc(raw);
    prev = (uint8_t *)malloc(raw);
    c8 = (uint8_t *)malloc(max8);
    c9 = (uint8_t *)malloc(max9);
    CHECK(r != NULL && g != NULL && b != NULL && packed != NULL &&
              decoded != NULL && prev != NULL && c8 != NULL &&
              c9 != NULL,
          "v9 vs v8 setup");
    if (r == NULL || g == NULL || b == NULL || packed == NULL ||
        decoded == NULL || prev == NULL || c8 == NULL || c9 == NULL) {
        ok = 0;
    }
    for (f = 0; f < frames && ok; f++) {
        size_t len8;
        fill_noisy_moving(r, g, b, w, h, f);
        pack_rgb8(r, g, b, packed, n);
        len8 = zvx_codec8_encode_frame(packed, f == 0 ? NULL : prev,
                                       f == 0, w, h, c8, max8);
        len9 = zvx_codec9_encode_frame(packed, f == 0 ? NULL : prev,
                                       f == 0, w, h, c9, max9);
        if (len8 == 0 || len9 == 0 ||
            zvx_codec9_decode_frame(c9, len9,
                                    f == 0 ? NULL : prev,
                                    decoded, w, h) != 0 ||
            memcmp(packed, decoded, raw) != 0) {
            ok = 0;
            break;
        }
        total8 += len8;
        total9 += len9;
        memcpy(prev, packed, raw);
    }
    CHECK(ok, "v9 noisy moving 320x240 sequence bit-exact");
    CHECK(ok && total9 < total8,
          "v9 entropy decision smaller than v8 on noisy sequence");

    /* Clean moving sequence: inter blocks with a uniform MV,
     * so the v8 mode/MV section (1 byte + 2 varints per block)
     * dominates and the v9 bit-packed section must win big. */
    total8 = 0;
    total9 = 0;
    ok = 1;
    for (f = 0; f < frames && ok; f++) {
        size_t len8;
        fill_moving(r, g, b, w, h, f);
        pack_rgb8(r, g, b, packed, n);
        len8 = zvx_codec8_encode_frame(packed, f == 0 ? NULL : prev,
                                       f == 0, w, h, c8, max8);
        len9 = zvx_codec9_encode_frame(packed, f == 0 ? NULL : prev,
                                       f == 0, w, h, c9, max9);
        if (len8 == 0 || len9 == 0 ||
            zvx_codec9_decode_frame(c9, len9,
                                    f == 0 ? NULL : prev,
                                    decoded, w, h) != 0 ||
            memcmp(packed, decoded, raw) != 0) {
            ok = 0;
            break;
        }
        total8 += len8;
        total9 += len9;
        memcpy(prev, packed, raw);
    }
    CHECK(ok, "v9 clean moving 320x240 sequence bit-exact");
    CHECK(ok && total9 < total8,
          "v9 bit-packed mode/MV smaller than v8 on clean sequence");

    /* Corrupt mode/MV section: take a predicted frame, truncate
     * it inside the mode bits, and separately blow up an MV
     * diff varint so the reconstructed MV leaves the legal
     * range. Both must be rejected, the intact frame must
     * still decode. */
    if (ok) {
        fill_moving(r, g, b, w, h, 0);
        pack_rgb8(r, g, b, packed, n);
        memcpy(prev, packed, raw);
        fill_moving(r, g, b, w, h, 1);
        pack_rgb8(r, g, b, packed, n);
        len9 = zvx_codec9_encode_frame(packed, prev, 0, w, h, c9,
                                       max9);
        CHECK(len9 > 40, "v9 corrupt-mode setup encodes");
        if (len9 > 40) {
            CHECK(zvx_codec9_decode_frame(c9, 12, prev, decoded,
                                          w, h) != 0,
                  "v9 truncated mode section rejected");
            CHECK(zvx_codec9_decode_frame(c9, len9 - 1, prev,
                                          decoded, w, h) != 0,
                  "v9 truncated frame rejected");
            CHECK(zvx_codec9_decode_frame(c9, len9, prev, decoded,
                                          w, h) == 0 &&
                      memcmp(packed, decoded, raw) == 0,
                  "v9 intact predicted frame bit-exact");
            /* Oversized MV diff varints must be rejected, not
             * overflowed/wrapped into a legal MV. Hand-crafted
             * 32x32 predicted frame: 4 inter blocks, none with
             * predicted MV, first diff varint is corrupt. */
            {
                uint8_t bad[32];
                size_t bp;
                int trial;
                static const uint8_t huge[][5] = {
                    {0xfe, 0xff, 0xff, 0xff, 0x0f}, /* zx huge */
                    {0x80, 0x80, 0x08, 0x00, 0x00}, /* delta 65536 */
                    {0x86, 0x04, 0x00, 0x00, 0x00}, /* zx 518 > 260 */
                };
                static const size_t huge_len[] = {5, 3, 2};
                for (trial = 0; trial < 3; trial++) {
                    memset(bad, 0, sizeof(bad));
                    bad[0] = 32;
                    bad[4] = 32;
                    bad[8] = 1;     /* predicted */
                    bad[9] = 0x0f;  /* all 4 blocks inter */
                    bad[10] = 0x00; /* no MV equals prediction */
                    bp = 11;
                    memcpy(bad + bp, huge[trial], huge_len[trial]);
                    bp += huge_len[trial];
                    bad[bp++] = 0; /* zy = 0 */
                    CHECK(zvx_codec9_decode_frame(bad, bp, prev,
                                                  decoded, 32,
                                                  32) != 0,
                          "v9 oversized MV diff rejected");
                }
            }
        }
    }
    free(r);
    free(g);
    free(b);
    free(packed);
    free(decoded);
    free(prev);
    free(c8);
    free(c9);

    /* Multi-tile predicted frame (600x520 crosses the 512 tile
     * grid; mode bits span 38x33 blocks). */
    {
        const uint32_t mw = 600, mh = 520;
        size_t mn = (size_t)mw * mh, mraw = mn * 3;
        uint16_t *mr = (uint16_t *)malloc(mn * sizeof(uint16_t));
        uint16_t *mg = (uint16_t *)malloc(mn * sizeof(uint16_t));
        uint16_t *mb = (uint16_t *)malloc(mn * sizeof(uint16_t));
        uint8_t *mpacked = (uint8_t *)malloc(mraw);
        uint8_t *mprev = (uint8_t *)malloc(mraw);
        uint8_t *mdecoded = (uint8_t *)malloc(mraw);
        CHECK(mr != NULL && mg != NULL && mb != NULL &&
                  mpacked != NULL && mprev != NULL &&
                  mdecoded != NULL,
              "v9 multi-tile setup");
        if (mr != NULL && mg != NULL && mb != NULL &&
            mpacked != NULL && mprev != NULL && mdecoded != NULL) {
            fill_moving(mr, mg, mb, mw, mh, 3);
            pack_rgb8(mr, mg, mb, mprev, mn);
            fill_moving(mr, mg, mb, mw, mh, 4);
            pack_rgb8(mr, mg, mb, mpacked, mn);
            codec9_roundtrip(mpacked, mprev, 0, mw, mh, mdecoded,
                             "v9 multi-tile 600x520 predicted");
        }
        free(mr);
        free(mg);
        free(mb);
        free(mpacked);
        free(mprev);
        free(mdecoded);
    }
}


/* ------------------------------------------------------------------ */
/* v0.16: codec10 — 60-context rANS + mode-shift intra bias.          */
/* ------------------------------------------------------------------ */

/* Encode one packed frame with codec10, decode it back, compare
 * every byte. Returns the coded length, or 0 on failure. */
static size_t codec10_roundtrip(const uint8_t *packed,
                                const uint8_t *ref,
                                int keyframe, uint32_t w, uint32_t h,
                                uint8_t *decoded, const char *name)
{
    size_t max_coded = zvx_codec10_max_size(w, h);
    uint8_t *coded = (uint8_t *)malloc(max_coded);
    size_t len = 0;
    int rc;
    char buf[128];

    if (coded == NULL) {
        CHECK(0, name);
        return 0;
    }
    len = zvx_codec10_encode_frame(packed, ref, keyframe, w, h, coded,
                                   max_coded);
    snprintf(buf, sizeof(buf), "%s: v10 encode ok", name);
    CHECK(len > 0, buf);
    if (len == 0) {
        free(coded);
        return 0;
    }
    rc = zvx_codec10_decode_frame(coded, len, ref, decoded, w, h);
    snprintf(buf, sizeof(buf), "%s: v10 decode ok", name);
    CHECK(rc == 0, buf);
    snprintf(buf, sizeof(buf), "%s: v10 bit-exact", name);
    CHECK(rc == 0 &&
              memcmp(packed, decoded, (size_t)w * h * 3) == 0,
          buf);
    free(coded);
    return len;
}

static void test_codec10_frames(void)
{
    const uint32_t w = 64, h = 48;
    size_t n = (size_t)w * h, raw = n * 3;
    uint16_t *r, *g, *b;
    uint8_t *packed, *decoded, *prev;
    size_t len;

    r = (uint16_t *)malloc(n * sizeof(uint16_t));
    g = (uint16_t *)malloc(n * sizeof(uint16_t));
    b = (uint16_t *)malloc(n * sizeof(uint16_t));
    packed = (uint8_t *)malloc(raw);
    decoded = (uint8_t *)malloc(raw);
    prev = (uint8_t *)malloc(raw);
    CHECK(r != NULL && g != NULL && b != NULL && packed != NULL &&
              decoded != NULL && prev != NULL,
          "v10 frames setup");
    if (r == NULL || g == NULL || b == NULL || packed == NULL ||
        decoded == NULL || prev == NULL) {
        free(r);
        free(g);
        free(b);
        free(packed);
        free(decoded);
        free(prev);
        return;
    }

    /* Smooth gradient: systematic +/-1 MED residuals, the
     * mode-shift's home ground. */
    fill_gradient(r, g, b, w, h);
    pack_rgb8(r, g, b, packed, n);
    len = codec10_roundtrip(packed, NULL, 1, w, h, decoded,
                            "v10 gradient 64x48");
    CHECK(len > 0 && len < raw, "v10 gradient compresses below raw");

    /* Textured frame: high-activity intra contexts. */
    fill_textured_moving(r, g, b, w, h, 0);
    pack_rgb8(r, g, b, packed, n);
    len = codec10_roundtrip(packed, NULL, 1, w, h, decoded,
                            "v10 textured 64x48");
    CHECK(len > 0 && len < raw, "v10 textured compresses below raw");

    fill_checker(r, g, b, w, h);
    pack_rgb8(r, g, b, packed, n);
    codec10_roundtrip(packed, NULL, 1, w, h, decoded,
                      "v10 checker 64x48");

    fill_noise(r, g, b, w, h);
    pack_rgb8(r, g, b, packed, n);
    len = codec10_roundtrip(packed, NULL, 1, w, h, decoded,
                            "v10 noise 64x48");
    CHECK(len > 0 && len <= raw + 64,
          "v10 noise never exceeds raw + 64 bytes");

    /* Predicted frames: moving square over a gradient (intra
     * background with mode-shift, inter square blocks). */
    {
        int f, ok = 1;
        for (f = 0; f < 6; f++) {
            fill_moving(r, g, b, w, h, f);
            pack_rgb8(r, g, b, packed, n);
            len = codec10_roundtrip(packed, f == 0 ? NULL : prev,
                                    f == 0, w, h, decoded,
                                    "v10 moving sequence");
            if (len == 0)
                ok = 0;
            memcpy(prev, packed, raw);
        }
        CHECK(ok, "v10 moving sequence frames round-trip");
    }

    /* Tiny frames (partial blocks, mode bits not byte-aligned,
     * mode-shift state barely warmed up). */
    {
        uint8_t tiny[3 * 3 * 2] = { 10, 20, 30, 40, 50, 60,
                                    70, 80, 90, 15, 25, 35,
                                    45, 55, 65, 75, 85, 95 };
        uint8_t tiny_dec[3 * 3 * 2];
        codec10_roundtrip(tiny, NULL, 1, 1, 1, tiny_dec, "v10 1x1");
        codec10_roundtrip(tiny, NULL, 1, 3, 2, tiny_dec, "v10 3x2");
        codec10_roundtrip(tiny, tiny, 0, 3, 2, tiny_dec,
                          "v10 3x2 predicted");
    }

    free(r);
    free(g);
    free(b);
    free(packed);
    free(decoded);
    free(prev);
}

/* Moving square over a diagonal gradient (like the bench ball
 * clip): the blue channel's slope in both axes gives MED a
 * systematic +/-1 residual for the mode-shift to absorb.
 * (fill_moving's axis-aligned gradient is already predicted
 * exactly, so there the 60 tables only add overhead.) */
static void fill_diagonal_moving(uint16_t *r, uint16_t *g, uint16_t *b,
                                 uint32_t w, uint32_t h, int n)
{
    uint32_t x, y;
    int sx = 8 + n * 4;
    for (y = 0; y < h; y++) {
        for (x = 0; x < w; x++) {
            size_t d = (size_t)y * w + x;
            r[d] = (uint16_t)(x * 255 / (w - 1));
            g[d] = (uint16_t)(y * 255 / (h - 1));
            b[d] = (uint16_t)((x + y) * 255 / (w + h - 2));
            if (x >= (uint32_t)sx && x < (uint32_t)sx + 12 &&
                y >= 10 && y < 22) {
                r[d] = 255;
                g[d] = 255;
                b[d] = 255;
            }
        }
    }
}

/* codec10 must beat codec9 on (a) a noisy moving sequence
 * (MED-branch contexts; the bench-footage situation) and (b) a
 * clean moving sequence (mode-shift absorbing the systematic
 * +/-1 gradient residuals), multi-tile frames must round-trip,
 * and corrupt table/mode data must be rejected. */
static void test_codec10_beats_v9(void)
{
    const uint32_t w = 320, h = 240;
    const int frames = 8;
    size_t n = (size_t)w * h, raw = n * 3;
    uint16_t *r, *g, *b;
    uint8_t *packed, *decoded, *prev, *c9, *c10;
    size_t max9 = zvx_codec9_max_size(w, h);
    size_t max10 = zvx_codec10_max_size(w, h);
    size_t total9 = 0, total10 = 0, len10 = 0;
    int f, ok = 1;

    r = (uint16_t *)malloc(n * sizeof(uint16_t));
    g = (uint16_t *)malloc(n * sizeof(uint16_t));
    b = (uint16_t *)malloc(n * sizeof(uint16_t));
    packed = (uint8_t *)malloc(raw);
    decoded = (uint8_t *)malloc(raw);
    prev = (uint8_t *)malloc(raw);
    c9 = (uint8_t *)malloc(max9);
    c10 = (uint8_t *)malloc(max10);
    CHECK(r != NULL && g != NULL && b != NULL && packed != NULL &&
              decoded != NULL && prev != NULL && c9 != NULL &&
              c10 != NULL,
          "v10 vs v9 setup");
    if (r == NULL || g == NULL || b == NULL || packed == NULL ||
        decoded == NULL || prev == NULL || c9 == NULL || c10 == NULL) {
        ok = 0;
    }
    for (f = 0; f < frames && ok; f++) {
        size_t len9;
        fill_noisy_moving(r, g, b, w, h, f);
        pack_rgb8(r, g, b, packed, n);
        len9 = zvx_codec9_encode_frame(packed, f == 0 ? NULL : prev,
                                       f == 0, w, h, c9, max9);
        len10 = zvx_codec10_encode_frame(packed, f == 0 ? NULL : prev,
                                         f == 0, w, h, c10, max10);
        if (len9 == 0 || len10 == 0 ||
            zvx_codec10_decode_frame(c10, len10,
                                     f == 0 ? NULL : prev,
                                     decoded, w, h) != 0 ||
            memcmp(packed, decoded, raw) != 0) {
            ok = 0;
            break;
        }
        total9 += len9;
        total10 += len10;
        memcpy(prev, packed, raw);
    }
    CHECK(ok, "v10 noisy moving 320x240 sequence bit-exact");
    CHECK(ok && total10 < total9,
          "v10 branch contexts smaller than v9 on noisy sequence");

    /* Clean moving sequence: diagonal-gradient background
     * coded intra, where the mode-shift absorbs the
     * systematic +/-1 MED residuals and must win big. */
    total9 = 0;
    total10 = 0;
    ok = 1;
    for (f = 0; f < frames && ok; f++) {
        size_t len9;
        fill_diagonal_moving(r, g, b, w, h, f);
        pack_rgb8(r, g, b, packed, n);
        len9 = zvx_codec9_encode_frame(packed, f == 0 ? NULL : prev,
                                       f == 0, w, h, c9, max9);
        len10 = zvx_codec10_encode_frame(packed, f == 0 ? NULL : prev,
                                         f == 0, w, h, c10, max10);
        if (len9 == 0 || len10 == 0 ||
            zvx_codec10_decode_frame(c10, len10,
                                     f == 0 ? NULL : prev,
                                     decoded, w, h) != 0 ||
            memcmp(packed, decoded, raw) != 0) {
            ok = 0;
            break;
        }
        total9 += len9;
        total10 += len10;
        memcpy(prev, packed, raw);
    }
    CHECK(ok, "v10 clean moving 320x240 sequence bit-exact");
    CHECK(ok && total10 < total9,
          "v10 mode-shift smaller than v9 on clean sequence");

    /* Corrupt inputs: huge first table count (keyframe layout:
     * 9-byte frame header + u32 tile length + 9-byte tile
     * header, then the first context's count varint at offset
     * 22), truncated frames, and oversized MV diff varints
     * must all be rejected; the intact frames still decode. */
    if (ok) {
        fill_textured_moving(r, g, b, w, h, 0);
        pack_rgb8(r, g, b, packed, n);
        len10 = zvx_codec10_encode_frame(packed, NULL, 1, w, h, c10,
                                         max10);
        CHECK(len10 > 30, "v10 corrupt-table setup encodes");
        if (len10 > 30) {
            uint8_t saved[3];
            memcpy(saved, c10 + 22, 3);
            c10[22] = 0xff;
            c10[23] = 0xff;
            c10[24] = 0x03;
            CHECK(zvx_codec10_decode_frame(c10, len10, NULL, decoded,
                                           w, h) != 0,
                  "v10 huge table count rejected");
            memcpy(c10 + 22, saved, 3);
            CHECK(zvx_codec10_decode_frame(c10, len10 - 1, NULL,
                                           decoded, w, h) != 0,
                  "v10 truncated frame rejected");
            CHECK(zvx_codec10_decode_frame(c10, len10, NULL, decoded,
                                           w, h) == 0 &&
                      memcmp(packed, decoded, raw) == 0,
                  "v10 restored frame still bit-exact");
        }

        fill_moving(r, g, b, w, h, 0);
        pack_rgb8(r, g, b, packed, n);
        memcpy(prev, packed, raw);
        fill_moving(r, g, b, w, h, 1);
        pack_rgb8(r, g, b, packed, n);
        len10 = zvx_codec10_encode_frame(packed, prev, 0, w, h, c10,
                                         max10);
        CHECK(len10 > 40, "v10 corrupt-mode setup encodes");
        if (len10 > 40) {
            uint8_t bad[32];
            size_t bp;
            int trial;
            static const uint8_t huge[][5] = {
                {0xfe, 0xff, 0xff, 0xff, 0x0f}, /* zx huge */
                {0x80, 0x80, 0x08, 0x00, 0x00}, /* delta 65536 */
                {0x86, 0x04, 0x00, 0x00, 0x00}, /* zx 518 > 260 */
            };
            static const size_t huge_len[] = {5, 3, 2};
            CHECK(zvx_codec10_decode_frame(c10, 12, prev, decoded,
                                           w, h) != 0,
                  "v10 truncated mode section rejected");
            CHECK(zvx_codec10_decode_frame(c10, len10, prev, decoded,
                                           w, h) == 0 &&
                      memcmp(packed, decoded, raw) == 0,
                  "v10 intact predicted frame bit-exact");
            for (trial = 0; trial < 3; trial++) {
                memset(bad, 0, sizeof(bad));
                bad[0] = 32;
                bad[4] = 32;
                bad[8] = 1;     /* predicted */
                bad[9] = 0x0f;  /* all 4 blocks inter */
                bad[10] = 0x00; /* no MV equals prediction */
                bp = 11;
                memcpy(bad + bp, huge[trial], huge_len[trial]);
                bp += huge_len[trial];
                bad[bp++] = 0; /* zy = 0 */
                CHECK(zvx_codec10_decode_frame(bad, bp, prev,
                                               decoded, 32,
                                               32) != 0,
                      "v10 oversized MV diff rejected");
            }
        }
    }
    free(r);
    free(g);
    free(b);
    free(packed);
    free(decoded);
    free(prev);
    free(c9);
    free(c10);

    /* Multi-tile predicted frame (600x520 crosses the 512 tile
     * grid; mode-shift state resets per tile). */
    {
        const uint32_t mw = 600, mh = 520;
        size_t mn = (size_t)mw * mh, mraw = mn * 3;
        uint16_t *mr = (uint16_t *)malloc(mn * sizeof(uint16_t));
        uint16_t *mg = (uint16_t *)malloc(mn * sizeof(uint16_t));
        uint16_t *mb = (uint16_t *)malloc(mn * sizeof(uint16_t));
        uint8_t *mpacked = (uint8_t *)malloc(mraw);
        uint8_t *mprev = (uint8_t *)malloc(mraw);
        uint8_t *mdecoded = (uint8_t *)malloc(mraw);
        CHECK(mr != NULL && mg != NULL && mb != NULL &&
                  mpacked != NULL && mprev != NULL &&
                  mdecoded != NULL,
              "v10 multi-tile setup");
        if (mr != NULL && mg != NULL && mb != NULL &&
            mpacked != NULL && mprev != NULL && mdecoded != NULL) {
            fill_moving(mr, mg, mb, mw, mh, 3);
            pack_rgb8(mr, mg, mb, mprev, mn);
            fill_moving(mr, mg, mb, mw, mh, 4);
            pack_rgb8(mr, mg, mb, mpacked, mn);
            codec10_roundtrip(mpacked, mprev, 0, mw, mh, mdecoded,
                              "v10 multi-tile 600x520 predicted");
            codec10_roundtrip(mprev, NULL, 1, mw, mh, mdecoded,
                              "v10 multi-tile 600x520 keyframe");
        }
        free(mr);
        free(mg);
        free(mb);
        free(mpacked);
        free(mprev);
        free(mdecoded);
    }
}

/* ------------------------------------------------------------------ */
/* v0.18: codec11 — pooled tables, 60/234 contexts, 4 transforms.    */
/* ------------------------------------------------------------------ */

/* Encode one packed frame with codec11, decode it back, compare
 * every byte. Returns the coded length, or 0 on failure. */
static size_t codec11_roundtrip(const uint8_t *packed,
                                const uint8_t *ref,
                                int keyframe, uint32_t w, uint32_t h,
                                uint8_t *decoded, const char *name)
{
    size_t max_coded = zvx_codec11_max_size(w, h);
    uint8_t *coded = (uint8_t *)malloc(max_coded);
    size_t len = 0;
    int rc;
    char buf[128];

    if (coded == NULL) {
        CHECK(0, name);
        return 0;
    }
    len = zvx_codec11_encode_frame(packed, ref, keyframe, w, h, coded,
                                   max_coded);
    snprintf(buf, sizeof(buf), "%s: v11 encode ok", name);
    CHECK(len > 0, buf);
    if (len == 0) {
        free(coded);
        return 0;
    }
    rc = zvx_codec11_decode_frame(coded, len, ref, decoded, w, h);
    snprintf(buf, sizeof(buf), "%s: v11 decode ok", name);
    CHECK(rc == 0, buf);
    snprintf(buf, sizeof(buf), "%s: v11 bit-exact", name);
    CHECK(rc == 0 &&
              memcmp(packed, decoded, (size_t)w * h * 3) == 0,
          buf);
    free(coded);
    return len;
}

static void test_codec11_frames(void)
{
    const uint32_t w = 64, h = 48;
    size_t n = (size_t)w * h, raw = n * 3;
    uint16_t *r, *g, *b;
    uint8_t *packed, *decoded, *prev;
    size_t len;

    r = (uint16_t *)malloc(n * sizeof(uint16_t));
    g = (uint16_t *)malloc(n * sizeof(uint16_t));
    b = (uint16_t *)malloc(n * sizeof(uint16_t));
    packed = (uint8_t *)malloc(raw);
    decoded = (uint8_t *)malloc(raw);
    prev = (uint8_t *)malloc(raw);
    CHECK(r != NULL && g != NULL && b != NULL && packed != NULL &&
              decoded != NULL && prev != NULL,
          "v11 frames setup");
    if (r == NULL || g == NULL || b == NULL || packed == NULL ||
        decoded == NULL || prev == NULL) {
        free(r);
        free(g);
        free(b);
        free(packed);
        free(decoded);
        free(prev);
        return;
    }

    fill_flat(r, g, b, w, h, 128, 200, 30);
    pack_rgb8(r, g, b, packed, n);
    len = codec11_roundtrip(packed, NULL, 1, w, h, decoded,
                            "v11 flat 64x48");
    CHECK(len > 0 && len < raw, "v11 flat compresses below raw");

    fill_gradient(r, g, b, w, h);
    pack_rgb8(r, g, b, packed, n);
    len = codec11_roundtrip(packed, NULL, 1, w, h, decoded,
                            "v11 gradient 64x48");
    CHECK(len > 0 && len < raw, "v11 gradient compresses below raw");

    /* Textured frame: high-activity contexts, transform gate. */
    fill_textured_moving(r, g, b, w, h, 0);
    pack_rgb8(r, g, b, packed, n);
    len = codec11_roundtrip(packed, NULL, 1, w, h, decoded,
                            "v11 textured 64x48");
    CHECK(len > 0 && len < raw, "v11 textured compresses below raw");

    fill_checker(r, g, b, w, h);
    pack_rgb8(r, g, b, packed, n);
    codec11_roundtrip(packed, NULL, 1, w, h, decoded,
                      "v11 checker 64x48");

    /* Noise: raw fallback, no pooled tables stored. */
    fill_noise(r, g, b, w, h);
    pack_rgb8(r, g, b, packed, n);
    len = codec11_roundtrip(packed, NULL, 1, w, h, decoded,
                            "v11 noise 64x48");
    CHECK(len > 0 && len <= raw + 64,
          "v11 noise never exceeds raw + 64 bytes");

    /* Predicted frames: moving square over a gradient. */
    {
        int f, ok = 1;
        for (f = 0; f < 6; f++) {
            fill_moving(r, g, b, w, h, f);
            pack_rgb8(r, g, b, packed, n);
            len = codec11_roundtrip(packed, f == 0 ? NULL : prev,
                                    f == 0, w, h, decoded,
                                    "v11 moving sequence");
            if (len == 0)
                ok = 0;
            memcpy(prev, packed, raw);
        }
        CHECK(ok, "v11 moving sequence frames round-trip");
    }

    /* Tiny and odd-sized frames (partial blocks and tiles,
     * sampled gate on a handful of pixels). */
    {
        uint8_t tiny[3 * 3 * 2] = { 10, 20, 30, 40, 50, 60,
                                    70, 80, 90, 15, 25, 35,
                                    45, 55, 65, 75, 85, 95 };
        uint8_t tiny_dec[3 * 3 * 2];
        codec11_roundtrip(tiny, NULL, 1, 1, 1, tiny_dec, "v11 1x1");
        codec11_roundtrip(tiny, NULL, 1, 3, 2, tiny_dec, "v11 3x2");
        codec11_roundtrip(tiny, tiny, 0, 3, 2, tiny_dec,
                          "v11 3x2 predicted");
    }
    {
        const uint32_t ow = 63, oh = 47;
        size_t on = (size_t)ow * oh, oraw = on * 3;
        uint16_t *or_ = (uint16_t *)malloc(on * sizeof(uint16_t));
        uint16_t *og = (uint16_t *)malloc(on * sizeof(uint16_t));
        uint16_t *ob = (uint16_t *)malloc(on * sizeof(uint16_t));
        uint8_t *opacked = (uint8_t *)malloc(oraw);
        uint8_t *oprev = (uint8_t *)malloc(oraw);
        uint8_t *odecoded = (uint8_t *)malloc(oraw);
        CHECK(or_ != NULL && og != NULL && ob != NULL &&
                  opacked != NULL && oprev != NULL &&
                  odecoded != NULL,
              "v11 odd-size setup");
        if (or_ != NULL && og != NULL && ob != NULL &&
            opacked != NULL && oprev != NULL && odecoded != NULL) {
            fill_textured_moving(or_, og, ob, ow, oh, 0);
            pack_rgb8(or_, og, ob, oprev, on);
            fill_textured_moving(or_, og, ob, ow, oh, 1);
            pack_rgb8(or_, og, ob, opacked, on);
            codec11_roundtrip(opacked, oprev, 0, ow, oh, odecoded,
                              "v11 odd 63x47 predicted");
            codec11_roundtrip(oprev, NULL, 1, ow, oh, odecoded,
                              "v11 odd 63x47 keyframe");
        }
        free(or_);
        free(og);
        free(ob);
        free(opacked);
        free(oprev);
        free(odecoded);
    }

    free(r);
    free(g);
    free(b);
    free(packed);
    free(decoded);
    free(prev);
}

/* codec11 must beat codec10 on a textured multi-tile sequence
 * (pooled tables + 234 contexts + transform choice; on a
 * near-flat gradient the tables dominate and no win is
 * expected, so that is not the test), multi-tile frames must
 * round-trip, output must be thread-count deterministic, and
 * corrupt table/mask/mode data must be rejected. */
static void test_codec11_beats_v10(void)
{
    const uint32_t w = 640, h = 512;
    const int frames = 4;
    size_t n = (size_t)w * h, raw = n * 3;
    uint16_t *r, *g, *b;
    uint8_t *packed, *decoded, *prev, *c10, *c11;
    size_t max10 = zvx_codec10_max_size(w, h);
    size_t max11 = zvx_codec11_max_size(w, h);
    size_t total10 = 0, total11 = 0, len11 = 0;
    int f, ok = 1;

    r = (uint16_t *)malloc(n * sizeof(uint16_t));
    g = (uint16_t *)malloc(n * sizeof(uint16_t));
    b = (uint16_t *)malloc(n * sizeof(uint16_t));
    packed = (uint8_t *)malloc(raw);
    decoded = (uint8_t *)malloc(raw);
    prev = (uint8_t *)malloc(raw);
    c10 = (uint8_t *)malloc(max10);
    c11 = (uint8_t *)malloc(max11);
    CHECK(r != NULL && g != NULL && b != NULL && packed != NULL &&
              decoded != NULL && prev != NULL && c10 != NULL &&
              c11 != NULL,
          "v11 vs v10 setup");
    if (r == NULL || g == NULL || b == NULL || packed == NULL ||
        decoded == NULL || prev == NULL || c10 == NULL ||
        c11 == NULL) {
        ok = 0;
    }
    for (f = 0; f < frames && ok; f++) {
        size_t len10;
        fill_noisy_moving(r, g, b, w, h, f);
        pack_rgb8(r, g, b, packed, n);
        len10 = zvx_codec10_encode_frame(packed, f == 0 ? NULL : prev,
                                         f == 0, w, h, c10, max10);
        len11 = zvx_codec11_encode_frame(packed, f == 0 ? NULL : prev,
                                         f == 0, w, h, c11, max11);
        if (len10 == 0 || len11 == 0 ||
            zvx_codec11_decode_frame(c11, len11,
                                     f == 0 ? NULL : prev,
                                     decoded, w, h) != 0 ||
            memcmp(packed, decoded, raw) != 0) {
            ok = 0;
            break;
        }
        total10 += len10;
        total11 += len11;
        memcpy(prev, packed, raw);
    }
    CHECK(ok, "v11 noisy moving 640x512 sequence bit-exact");
    CHECK(ok && total11 < total10,
          "v11 pooled/234 smaller than v10 on textured sequence");

    /* Thread determinism: 1 thread vs 16 threads, byte-identical
     * (the CLI thread_determinism test covers the same through
     * the public encoder). */
    if (ok) {
        size_t len1, len16;
        uint8_t *c11_t1 = (uint8_t *)malloc(max11);
        fill_noisy_moving(r, g, b, w, h, 0);
        pack_rgb8(r, g, b, packed, n);
        setenv("ZVX_THREADS", "1", 1);
        len1 = c11_t1 != NULL
                   ? zvx_codec11_encode_frame(packed, NULL, 1, w, h,
                                              c11_t1, max11)
                   : 0;
        setenv("ZVX_THREADS", "16", 1);
        len16 = zvx_codec11_encode_frame(packed, NULL, 1, w, h, c11,
                                         max11);
        unsetenv("ZVX_THREADS");
        CHECK(len1 > 0 && len1 == len16 &&
                  memcmp(c11_t1, c11, len1) == 0,
              "v11 encode byte-identical at 1 and 16 threads");
        free(c11_t1);
    }

    /* Corrupt inputs: huge first pooled-table count (keyframe
     * layout: 9-byte frame header + 1-byte transform mask, then
     * the first context's count varint at offset 10), reserved
     * header/mask bits, truncated frames, and oversized MV
     * diff varints must all be rejected; the intact frames
     * still decode. */
    if (ok) {
        fill_textured_moving(r, g, b, w, h, 0);
        pack_rgb8(r, g, b, packed, n);
        len11 = zvx_codec11_encode_frame(packed, NULL, 1, w, h, c11,
                                         max11);
        CHECK(len11 > 30, "v11 corrupt-table setup encodes");
        if (len11 > 30) {
            uint8_t saved[3];
            memcpy(saved, c11 + 10, 3);
            c11[10] = 0xff;
            c11[11] = 0xff;
            c11[12] = 0x03;
            CHECK(zvx_codec11_decode_frame(c11, len11, NULL, decoded,
                                           w, h) != 0,
                  "v11 huge table count rejected");
            memcpy(c11 + 10, saved, 3);
            c11[8] |= 0x04;
            CHECK(zvx_codec11_decode_frame(c11, len11, NULL, decoded,
                                           w, h) != 0,
                  "v11 reserved header bit rejected");
            c11[8] &= (uint8_t)~0x04u;
            c11[9] |= 0x10;
            CHECK(zvx_codec11_decode_frame(c11, len11, NULL, decoded,
                                           w, h) != 0,
                  "v11 reserved mask bit rejected");
            c11[9] &= (uint8_t)~0x10u;
            CHECK(zvx_codec11_decode_frame(c11, len11 - 1, NULL,
                                           decoded, w, h) != 0,
                  "v11 truncated frame rejected");
            CHECK(zvx_codec11_decode_frame(c11, len11, NULL, decoded,
                                           w, h) == 0 &&
                      memcmp(packed, decoded, raw) == 0,
                  "v11 restored frame still bit-exact");
        }

        fill_moving(r, g, b, w, h, 0);
        pack_rgb8(r, g, b, packed, n);
        memcpy(prev, packed, raw);
        fill_moving(r, g, b, w, h, 1);
        pack_rgb8(r, g, b, packed, n);
        len11 = zvx_codec11_encode_frame(packed, prev, 0, w, h, c11,
                                         max11);
        CHECK(len11 > 40, "v11 corrupt-mode setup encodes");
        if (len11 > 40) {
            uint8_t bad[32];
            size_t bp;
            int trial;
            static const uint8_t huge[][5] = {
                {0xfe, 0xff, 0xff, 0xff, 0x0f}, /* zx huge */
                {0x80, 0x80, 0x08, 0x00, 0x00}, /* delta 65536 */
                {0x86, 0x04, 0x00, 0x00, 0x00}, /* zx 518 > 260 */
            };
            static const size_t huge_len[] = {5, 3, 2};
            CHECK(zvx_codec11_decode_frame(c11, 12, prev, decoded,
                                           w, h) != 0,
                  "v11 truncated mode section rejected");
            CHECK(zvx_codec11_decode_frame(c11, len11, prev, decoded,
                                           w, h) == 0 &&
                      memcmp(packed, decoded, raw) == 0,
                  "v11 intact predicted frame bit-exact");
            for (trial = 0; trial < 3; trial++) {
                memset(bad, 0, sizeof(bad));
                bad[0] = 32;
                bad[4] = 32;
                bad[8] = 1;     /* predicted */
                bad[9] = 0x0f;  /* all 4 blocks inter */
                bad[10] = 0x00; /* no MV equals prediction */
                bp = 11;
                memcpy(bad + bp, huge[trial], huge_len[trial]);
                bp += huge_len[trial];
                bad[bp++] = 0; /* zy = 0 */
                CHECK(zvx_codec11_decode_frame(bad, bp, prev,
                                               decoded, 32,
                                               32) != 0,
                      "v11 oversized MV diff rejected");
            }
        }
    }
    free(r);
    free(g);
    free(b);
    free(packed);
    free(decoded);
    free(prev);
    free(c10);
    free(c11);

    /* Multi-tile predicted frame (600x520 crosses the 512 tile
     * grid in both axes; pooled tables shared by 4 tiles). */
    {
        const uint32_t mw = 600, mh = 520;
        size_t mn = (size_t)mw * mh, mraw = mn * 3;
        uint16_t *mr = (uint16_t *)malloc(mn * sizeof(uint16_t));
        uint16_t *mg = (uint16_t *)malloc(mn * sizeof(uint16_t));
        uint16_t *mb = (uint16_t *)malloc(mn * sizeof(uint16_t));
        uint8_t *mpacked = (uint8_t *)malloc(mraw);
        uint8_t *mprev = (uint8_t *)malloc(mraw);
        uint8_t *mdecoded = (uint8_t *)malloc(mraw);
        CHECK(mr != NULL && mg != NULL && mb != NULL &&
                  mpacked != NULL && mprev != NULL &&
                  mdecoded != NULL,
              "v11 multi-tile setup");
        if (mr != NULL && mg != NULL && mb != NULL &&
            mpacked != NULL && mprev != NULL && mdecoded != NULL) {
            fill_noisy_moving(mr, mg, mb, mw, mh, 3);
            pack_rgb8(mr, mg, mb, mprev, mn);
            fill_noisy_moving(mr, mg, mb, mw, mh, 4);
            pack_rgb8(mr, mg, mb, mpacked, mn);
            codec11_roundtrip(mpacked, mprev, 0, mw, mh, mdecoded,
                              "v11 multi-tile 600x520 predicted");
            codec11_roundtrip(mprev, NULL, 1, mw, mh, mdecoded,
                              "v11 multi-tile 600x520 keyframe");
        }
        free(mr);
        free(mg);
        free(mb);
        free(mpacked);
        free(mprev);
        free(mdecoded);
    }
}

/* ------------------------------------------------------------------ */
/* v0.19: codec12 — v11 with interleaved 4-state rANS tile streams.  */
/* ------------------------------------------------------------------ */

/* Encode one packed frame with codec12, decode it back, compare
 * every byte. Returns the coded length, or 0 on failure. */
static size_t codec12_roundtrip(const uint8_t *packed,
                                const uint8_t *ref,
                                int keyframe, uint32_t w, uint32_t h,
                                uint8_t *decoded, const char *name)
{
    size_t max_coded = zvx_codec12_max_size(w, h);
    uint8_t *coded = (uint8_t *)malloc(max_coded);
    size_t len = 0;
    int rc;
    char buf[128];

    if (coded == NULL) {
        CHECK(0, name);
        return 0;
    }
    len = zvx_codec12_encode_frame(packed, ref, keyframe, w, h, coded,
                                   max_coded);
    snprintf(buf, sizeof(buf), "%s: v12 encode ok", name);
    CHECK(len > 0, buf);
    if (len == 0) {
        free(coded);
        return 0;
    }
    rc = zvx_codec12_decode_frame(coded, len, ref, decoded, w, h);
    snprintf(buf, sizeof(buf), "%s: v12 decode ok", name);
    CHECK(rc == 0, buf);
    snprintf(buf, sizeof(buf), "%s: v12 bit-exact", name);
    CHECK(rc == 0 &&
              memcmp(packed, decoded, (size_t)w * h * 3) == 0,
          buf);
    free(coded);
    return len;
}

static void test_codec12_frames(void)
{
    const uint32_t w = 64, h = 48;
    size_t n = (size_t)w * h, raw = n * 3;
    uint16_t *r, *g, *b;
    uint8_t *packed, *decoded, *prev;
    size_t len;

    r = (uint16_t *)malloc(n * sizeof(uint16_t));
    g = (uint16_t *)malloc(n * sizeof(uint16_t));
    b = (uint16_t *)malloc(n * sizeof(uint16_t));
    packed = (uint8_t *)malloc(raw);
    decoded = (uint8_t *)malloc(raw);
    prev = (uint8_t *)malloc(raw);
    CHECK(r != NULL && g != NULL && b != NULL && packed != NULL &&
              decoded != NULL && prev != NULL,
          "v12 frames setup");
    if (r == NULL || g == NULL || b == NULL || packed == NULL ||
        decoded == NULL || prev == NULL) {
        free(r);
        free(g);
        free(b);
        free(packed);
        free(decoded);
        free(prev);
        return;
    }

    fill_flat(r, g, b, w, h, 128, 200, 30);
    pack_rgb8(r, g, b, packed, n);
    len = codec12_roundtrip(packed, NULL, 1, w, h, decoded,
                            "v12 flat 64x48");
    CHECK(len > 0 && len < raw, "v12 flat compresses below raw");

    fill_gradient(r, g, b, w, h);
    pack_rgb8(r, g, b, packed, n);
    len = codec12_roundtrip(packed, NULL, 1, w, h, decoded,
                            "v12 gradient 64x48");
    CHECK(len > 0 && len < raw, "v12 gradient compresses below raw");

    fill_textured_moving(r, g, b, w, h, 0);
    pack_rgb8(r, g, b, packed, n);
    len = codec12_roundtrip(packed, NULL, 1, w, h, decoded,
                            "v12 textured 64x48");
    CHECK(len > 0 && len < raw, "v12 textured compresses below raw");

    fill_checker(r, g, b, w, h);
    pack_rgb8(r, g, b, packed, n);
    codec12_roundtrip(packed, NULL, 1, w, h, decoded,
                      "v12 checker 64x48");

    /* Noise: raw fallback, no pooled tables stored. */
    fill_noise(r, g, b, w, h);
    pack_rgb8(r, g, b, packed, n);
    len = codec12_roundtrip(packed, NULL, 1, w, h, decoded,
                            "v12 noise 64x48");
    CHECK(len > 0 && len <= raw + 64,
          "v12 noise never exceeds raw + 64 bytes");

    /* Predicted frames: moving square over a gradient. */
    {
        int f, ok = 1;
        for (f = 0; f < 6; f++) {
            fill_moving(r, g, b, w, h, f);
            pack_rgb8(r, g, b, packed, n);
            len = codec12_roundtrip(packed, f == 0 ? NULL : prev,
                                    f == 0, w, h, decoded,
                                    "v12 moving sequence");
            if (len == 0)
                ok = 0;
            memcpy(prev, packed, raw);
        }
        CHECK(ok, "v12 moving sequence frames round-trip");
    }

    /* Tiny and odd-sized frames. The 1x1 tile (3 symbols) and
     * other near-empty tiles take the raw fallback, exactly as
     * in v11; empty rANS lanes are covered by the packed4 unit
     * test. */
    {
        uint8_t tiny[3 * 3 * 2] = { 10, 20, 30, 40, 50, 60,
                                    70, 80, 90, 15, 25, 35,
                                    45, 55, 65, 75, 85, 95 };
        uint8_t tiny_dec[3 * 3 * 2];
        codec12_roundtrip(tiny, NULL, 1, 1, 1, tiny_dec, "v12 1x1");
        codec12_roundtrip(tiny, NULL, 1, 3, 2, tiny_dec, "v12 3x2");
        codec12_roundtrip(tiny, tiny, 0, 3, 2, tiny_dec,
                          "v12 3x2 predicted");
    }
    {
        const uint32_t ow = 63, oh = 47;
        size_t on = (size_t)ow * oh, oraw = on * 3;
        uint16_t *or_ = (uint16_t *)malloc(on * sizeof(uint16_t));
        uint16_t *og = (uint16_t *)malloc(on * sizeof(uint16_t));
        uint16_t *ob = (uint16_t *)malloc(on * sizeof(uint16_t));
        uint8_t *opacked = (uint8_t *)malloc(oraw);
        uint8_t *oprev = (uint8_t *)malloc(oraw);
        uint8_t *odecoded = (uint8_t *)malloc(oraw);
        CHECK(or_ != NULL && og != NULL && ob != NULL &&
                  opacked != NULL && oprev != NULL &&
                  odecoded != NULL,
              "v12 odd-size setup");
        if (or_ != NULL && og != NULL && ob != NULL &&
            opacked != NULL && oprev != NULL && odecoded != NULL) {
            fill_textured_moving(or_, og, ob, ow, oh, 0);
            pack_rgb8(or_, og, ob, oprev, on);
            fill_textured_moving(or_, og, ob, ow, oh, 1);
            pack_rgb8(or_, og, ob, opacked, on);
            codec12_roundtrip(opacked, oprev, 0, ow, oh, odecoded,
                              "v12 odd 63x47 predicted");
            codec12_roundtrip(oprev, NULL, 1, ow, oh, odecoded,
                              "v12 odd 63x47 keyframe");
        }
        free(or_);
        free(og);
        free(ob);
        free(opacked);
        free(oprev);
        free(odecoded);
    }

    /* Size vs v11 on the same single-tile frame: the only
     * format change is the 16-byte (was 4-byte) state header,
     * so a coded tile grows by 12 bytes, give or take the few
     * renorm bytes the four final states absorb. */
    {
        size_t max11 = zvx_codec11_max_size(w, h);
        size_t max12 = zvx_codec12_max_size(w, h);
        uint8_t *c11 = (uint8_t *)malloc(max11);
        uint8_t *c12 = (uint8_t *)malloc(max12);
        size_t len11, len12;
        fill_textured_moving(r, g, b, w, h, 0);
        pack_rgb8(r, g, b, packed, n);
        len11 = c11 != NULL
                    ? zvx_codec11_encode_frame(packed, NULL, 1, w, h,
                                               c11, max11)
                    : 0;
        len12 = c12 != NULL
                    ? zvx_codec12_encode_frame(packed, NULL, 1, w, h,
                                               c12, max12)
                    : 0;
        CHECK(len11 > 0 && len12 >= len11 + 8 &&
                  len12 <= len11 + 16,
              "v12 single tile is v11 + ~12 bytes (state header)");

        /* Corrupt lane states / trailing bytes: locate the
         * single tile (u32 tile_len, then the 9-byte tile
         * header, then the 16-byte lane state header). */
        if (len12 > 0) {
            size_t off, tile_off = 0;
            int found = 0;
            for (off = 0; off + 4 <= len12; off++) {
                uint32_t tlen = (uint32_t)c12[off] |
                                ((uint32_t)c12[off + 1] << 8) |
                                ((uint32_t)c12[off + 2] << 16) |
                                ((uint32_t)c12[off + 3] << 24);
                uint32_t tw, th;
                if (off + 4 + tlen != len12 || tlen < 9 + 16)
                    continue;
                tw = (uint32_t)c12[off + 4] |
                     ((uint32_t)c12[off + 5] << 8) |
                     ((uint32_t)c12[off + 6] << 16) |
                     ((uint32_t)c12[off + 7] << 24);
                th = (uint32_t)c12[off + 8] |
                     ((uint32_t)c12[off + 9] << 8) |
                     ((uint32_t)c12[off + 10] << 16) |
                     ((uint32_t)c12[off + 11] << 24);
                if (tw == w && th == h && !(c12[off + 12] & 0x01)) {
                    tile_off = off;
                    found = 1;
                    break;
                }
            }
            CHECK(found, "v12 corrupt-lane setup locates coded tile");
            if (found) {
                uint8_t saved[4];
                size_t stream_off = tile_off + 4 + 9;
                memcpy(saved, c12 + stream_off, 4);
                memset(c12 + stream_off, 0, 4);
                CHECK(zvx_codec12_decode_frame(c12, len12, NULL,
                                               decoded, w, h) != 0,
                      "v12 zero lane state rejected");
                memset(c12 + stream_off, 0xff, 4);
                CHECK(zvx_codec12_decode_frame(c12, len12, NULL,
                                               decoded, w, h) != 0,
                      "v12 oversized lane state rejected");
                memcpy(c12 + stream_off, saved, 4);
                CHECK(zvx_codec12_decode_frame(c12, len12 - 1, NULL,
                                               decoded, w, h) != 0,
                      "v12 truncated frame rejected");
                /* One trailing byte inside the tile: every lane
                 * ends at 2^23 but a byte is left unconsumed. */
                {
                    uint8_t *big = (uint8_t *)malloc(len12 + 1);
                    uint32_t tlen;
                    if (big != NULL) {
                        memcpy(big, c12, len12);
                        big[len12] = 0;
                        tlen = (uint32_t)big[tile_off] |
                               ((uint32_t)big[tile_off + 1] << 8) |
                               ((uint32_t)big[tile_off + 2] << 16) |
                               ((uint32_t)big[tile_off + 3] << 24);
                        tlen++;
                        big[tile_off] = (uint8_t)(tlen & 0xffu);
                        big[tile_off + 1] =
                            (uint8_t)((tlen >> 8) & 0xffu);
                        big[tile_off + 2] =
                            (uint8_t)((tlen >> 16) & 0xffu);
                        big[tile_off + 3] =
                            (uint8_t)((tlen >> 24) & 0xffu);
                        CHECK(zvx_codec12_decode_frame(
                                  big, len12 + 1, NULL, decoded, w,
                                  h) != 0,
                              "v12 trailing tile byte rejected");
                        free(big);
                    } else {
                        CHECK(0, "v12 trailing tile byte rejected");
                    }
                }
                CHECK(zvx_codec12_decode_frame(c12, len12, NULL,
                                               decoded, w, h) == 0 &&
                          memcmp(packed, decoded, raw) == 0,
                      "v12 restored frame still bit-exact");
            }
        }
        free(c11);
        free(c12);
    }

    /* Multi-tile predicted frame (600x520 crosses the 512 tile
     * grid in both axes; pooled tables shared by 4 tiles). */
    {
        const uint32_t mw = 600, mh = 520;
        size_t mn = (size_t)mw * mh, mraw = mn * 3;
        uint16_t *mr = (uint16_t *)malloc(mn * sizeof(uint16_t));
        uint16_t *mg = (uint16_t *)malloc(mn * sizeof(uint16_t));
        uint16_t *mb = (uint16_t *)malloc(mn * sizeof(uint16_t));
        uint8_t *mpacked = (uint8_t *)malloc(mraw);
        uint8_t *mprev = (uint8_t *)malloc(mraw);
        uint8_t *mdecoded = (uint8_t *)malloc(mraw);
        CHECK(mr != NULL && mg != NULL && mb != NULL &&
                  mpacked != NULL && mprev != NULL &&
                  mdecoded != NULL,
              "v12 multi-tile setup");
        if (mr != NULL && mg != NULL && mb != NULL &&
            mpacked != NULL && mprev != NULL && mdecoded != NULL) {
            fill_noisy_moving(mr, mg, mb, mw, mh, 3);
            pack_rgb8(mr, mg, mb, mprev, mn);
            fill_noisy_moving(mr, mg, mb, mw, mh, 4);
            pack_rgb8(mr, mg, mb, mpacked, mn);
            codec12_roundtrip(mpacked, mprev, 0, mw, mh, mdecoded,
                              "v12 multi-tile 600x520 predicted");
            codec12_roundtrip(mprev, NULL, 1, mw, mh, mdecoded,
                              "v12 multi-tile 600x520 keyframe");
        }
        free(mr);
        free(mg);
        free(mb);
        free(mpacked);
        free(mprev);
        free(mdecoded);
    }

    free(r);
    free(g);
    free(b);
    free(packed);
    free(decoded);
    free(prev);
}

static size_t codec13_roundtrip(const uint8_t *packed,
                                const uint8_t *ref,
                                int keyframe, uint32_t w, uint32_t h,
                                uint8_t *decoded, const char *name)
{
    size_t max_coded = zvx_codec13_max_size(w, h);
    uint8_t *coded = (uint8_t *)malloc(max_coded);
    size_t len = 0;
    int rc;
    char buf[128];

    if (coded == NULL) {
        CHECK(0, name);
        return 0;
    }
    len = zvx_codec13_encode_frame(packed, ref, keyframe, w, h, coded,
                                   max_coded);
    snprintf(buf, sizeof(buf), "%s: v13 encode ok", name);
    CHECK(len > 0, buf);
    if (len == 0) {
        free(coded);
        return 0;
    }
    rc = zvx_codec13_decode_frame(coded, len, ref, decoded, w, h);
    snprintf(buf, sizeof(buf), "%s: v13 decode ok", name);
    CHECK(rc == 0, buf);
    snprintf(buf, sizeof(buf), "%s: v13 bit-exact", name);
    CHECK(rc == 0 &&
              memcmp(packed, decoded, (size_t)w * h * 3) == 0,
          buf);
    free(coded);
    return len;
}

/* Encode one frame and return its payload flags byte (or -1). */
static int codec13_flags(const uint8_t *packed, const uint8_t *ref,
                         int keyframe, uint32_t w, uint32_t h)
{
    size_t max_coded = zvx_codec13_max_size(w, h);
    uint8_t *coded = (uint8_t *)malloc(max_coded);
    size_t len;
    int flags = -1;
    if (coded == NULL)
        return -1;
    len = zvx_codec13_encode_frame(packed, ref, keyframe, w, h, coded,
                                   max_coded);
    if (len > 8)
        flags = coded[8];
    free(coded);
    return flags;
}

static void test_codec13_frames(void)
{
    const uint32_t w = 64, h = 48;
    size_t n = (size_t)w * h, raw = n * 3;
    uint16_t *r, *g, *b;
    uint8_t *packed, *decoded, *prev;
    size_t len;

    r = (uint16_t *)malloc(n * sizeof(uint16_t));
    g = (uint16_t *)malloc(n * sizeof(uint16_t));
    b = (uint16_t *)malloc(n * sizeof(uint16_t));
    packed = (uint8_t *)malloc(raw);
    decoded = (uint8_t *)malloc(raw);
    prev = (uint8_t *)malloc(raw);
    CHECK(r != NULL && g != NULL && b != NULL && packed != NULL &&
              decoded != NULL && prev != NULL,
          "v13 frames setup");
    if (r == NULL || g == NULL || b == NULL || packed == NULL ||
        decoded == NULL || prev == NULL) {
        free(r);
        free(g);
        free(b);
        free(packed);
        free(decoded);
        free(prev);
        return;
    }

    /* Smooth content picks the old entropy mode (flags bit 2
     * clear): the new mode's table overhead cannot pay. */
    fill_flat(r, g, b, w, h, 128, 200, 30);
    pack_rgb8(r, g, b, packed, n);
    len = codec13_roundtrip(packed, NULL, 1, w, h, decoded,
                            "v13 flat 64x48");
    CHECK(len > 0 && len < raw, "v13 flat compresses below raw");
    CHECK((codec13_flags(packed, NULL, 1, w, h) & 0x04) == 0,
          "v13 flat picks old entropy mode");

    fill_gradient(r, g, b, w, h);
    pack_rgb8(r, g, b, packed, n);
    len = codec13_roundtrip(packed, NULL, 1, w, h, decoded,
                            "v13 gradient 64x48");
    CHECK(len > 0 && len < raw, "v13 gradient compresses below raw");
    CHECK((codec13_flags(packed, NULL, 1, w, h) & 0x04) == 0,
          "v13 gradient picks old entropy mode");

    fill_textured_moving(r, g, b, w, h, 0);
    pack_rgb8(r, g, b, packed, n);
    len = codec13_roundtrip(packed, NULL, 1, w, h, decoded,
                            "v13 textured 64x48");
    CHECK(len > 0 && len < raw, "v13 textured compresses below raw");

    fill_checker(r, g, b, w, h);
    pack_rgb8(r, g, b, packed, n);
    codec13_roundtrip(packed, NULL, 1, w, h, decoded,
                      "v13 checker 64x48");

    /* Noise: raw fallback under either mode. */
    fill_noise(r, g, b, w, h);
    pack_rgb8(r, g, b, packed, n);
    len = codec13_roundtrip(packed, NULL, 1, w, h, decoded,
                            "v13 noise 64x48");
    CHECK(len > 0 && len <= raw + 64,
          "v13 noise never exceeds raw + 64 bytes");

    /* Predicted frames: moving square over a gradient. */
    {
        int f, ok = 1;
        for (f = 0; f < 6; f++) {
            fill_moving(r, g, b, w, h, f);
            pack_rgb8(r, g, b, packed, n);
            len = codec13_roundtrip(packed, f == 0 ? NULL : prev,
                                    f == 0, w, h, decoded,
                                    "v13 moving sequence");
            if (len == 0)
                ok = 0;
            memcpy(prev, packed, raw);
        }
        CHECK(ok, "v13 moving sequence frames round-trip");
    }

    /* Tiny and odd-sized frames. */
    {
        uint8_t tiny[3 * 3 * 2] = { 10, 20, 30, 40, 50, 60,
                                    70, 80, 90, 15, 25, 35,
                                    45, 55, 65, 75, 85, 95 };
        uint8_t tiny_dec[3 * 3 * 2];
        codec13_roundtrip(tiny, NULL, 1, 1, 1, tiny_dec, "v13 1x1");
        codec13_roundtrip(tiny, NULL, 1, 3, 2, tiny_dec, "v13 3x2");
        codec13_roundtrip(tiny, tiny, 0, 3, 2, tiny_dec,
                          "v13 3x2 predicted");
    }
    {
        const uint32_t ow = 63, oh = 47;
        size_t on = (size_t)ow * oh, oraw = on * 3;
        uint16_t *or_ = (uint16_t *)malloc(on * sizeof(uint16_t));
        uint16_t *og = (uint16_t *)malloc(on * sizeof(uint16_t));
        uint16_t *ob = (uint16_t *)malloc(on * sizeof(uint16_t));
        uint8_t *opacked = (uint8_t *)malloc(oraw);
        uint8_t *oprev = (uint8_t *)malloc(oraw);
        uint8_t *odecoded = (uint8_t *)malloc(oraw);
        CHECK(or_ != NULL && og != NULL && ob != NULL &&
                  opacked != NULL && oprev != NULL &&
                  odecoded != NULL,
              "v13 odd-size setup");
        if (or_ != NULL && og != NULL && ob != NULL &&
            opacked != NULL && oprev != NULL && odecoded != NULL) {
            fill_textured_moving(or_, og, ob, ow, oh, 0);
            pack_rgb8(or_, og, ob, oprev, on);
            fill_textured_moving(or_, og, ob, ow, oh, 1);
            pack_rgb8(or_, og, ob, opacked, on);
            codec13_roundtrip(opacked, oprev, 0, ow, oh, odecoded,
                              "v13 odd 63x47 predicted");
            codec13_roundtrip(oprev, NULL, 1, ow, oh, odecoded,
                              "v13 odd 63x47 keyframe");
        }
        free(or_);
        free(og);
        free(ob);
        free(opacked);
        free(oprev);
        free(odecoded);
    }

    /* Textured/noisy multi-tile sequence: the new entropy
     * mode must win on at least one frame (flags bit 2), and
     * every frame round-trips. Also the corrupt-input cases
     * below run on a new-mode frame. */
    {
        const uint32_t mw = 1024, mh = 768;
        size_t mn = (size_t)mw * mh, mraw = mn * 3;
        uint16_t *mr = (uint16_t *)malloc(mn * sizeof(uint16_t));
        uint16_t *mg = (uint16_t *)malloc(mn * sizeof(uint16_t));
        uint16_t *mb = (uint16_t *)malloc(mn * sizeof(uint16_t));
        uint8_t *mpacked = (uint8_t *)malloc(mraw);
        uint8_t *mprev = (uint8_t *)malloc(mraw);
        uint8_t *mdecoded = (uint8_t *)malloc(mraw);
        int f, saw_new = 0;
        CHECK(mr != NULL && mg != NULL && mb != NULL &&
                  mpacked != NULL && mprev != NULL &&
                  mdecoded != NULL,
              "v13 multi-tile setup");
        if (mr != NULL && mg != NULL && mb != NULL &&
            mpacked != NULL && mprev != NULL && mdecoded != NULL) {
            for (f = 0; f < 4; f++) {
                int flags;
                fill_fine_texture_moving(mr, mg, mb, mw, mh, f);
                pack_rgb8(mr, mg, mb, mpacked, mn);
                flags = codec13_flags(mpacked,
                                      f == 0 ? NULL : mprev, f == 0,
                                      mw, mh);
                if (flags >= 0 && (flags & 0x04) != 0)
                    saw_new = 1;
                codec13_roundtrip(mpacked, f == 0 ? NULL : mprev,
                                  f == 0, mw, mh, mdecoded,
                                  "v13 noisy multi-tile sequence");
                memcpy(mprev, mpacked, mraw);
            }
            CHECK(saw_new,
                  "v13 noisy sequence picks new entropy mode");

            /* Corrupt v13 cases on a new-mode keyframe. */
            {
                size_t max_coded = zvx_codec13_max_size(mw, mh);
                uint8_t *coded = (uint8_t *)malloc(max_coded);
                size_t clen = 0;
                fill_fine_texture_moving(mr, mg, mb, mw, mh, 0);
                pack_rgb8(mr, mg, mb, mprev, mn);
                fill_fine_texture_moving(mr, mg, mb, mw, mh, 1);
                pack_rgb8(mr, mg, mb, mpacked, mn);
                if (coded != NULL)
                    clen = zvx_codec13_encode_frame(
                        mpacked, mprev, 0, mw, mh, coded, max_coded);
                CHECK(clen > 0 && (coded[8] & 0x04) != 0,
                      "v13 corrupt setup is a new-mode frame");
                if (clen > 0) {
                    uint8_t saved = coded[8];
                    coded[8] = (uint8_t)(saved | 0x08);
                    CHECK(zvx_codec13_decode_frame(coded, clen,
                                                   mprev, mdecoded,
                                                   mw, mh) != 0,
                          "v13 reserved flag bit rejected");
                    coded[8] = (uint8_t)(saved | 0x02);
                    CHECK(zvx_codec13_decode_frame(coded, clen,
                                                   mprev, mdecoded,
                                                   mw, mh) != 0,
                          "v13 new mode with scheme bit rejected");
                    coded[8] = saved;
                    CHECK(zvx_codec13_decode_frame(coded, clen - 1,
                                                   mprev, mdecoded,
                                                   mw, mh) != 0,
                          "v13 truncated frame rejected");
                    CHECK(zvx_codec13_decode_frame(coded, clen,
                                                   mprev, mdecoded,
                                                   mw, mh) == 0 &&
                              memcmp(mpacked, mdecoded, mraw) == 0,
                          "v13 restored frame still bit-exact");
                }
                free(coded);
            }
        }
        free(mr);
        free(mg);
        free(mb);
        free(mpacked);
        free(mprev);
        free(mdecoded);
    }

    free(r);
    free(g);
    free(b);
    free(packed);
    free(decoded);
    free(prev);
}

static size_t codec14_roundtrip(const uint8_t *packed,
                                const uint8_t *ref,
                                int keyframe, uint32_t w, uint32_t h,
                                uint8_t *decoded, const char *name)
{
    size_t max_coded = zvx_codec14_max_size(w, h);
    uint8_t *coded = (uint8_t *)malloc(max_coded);
    size_t len = 0;
    int rc;
    char buf[128];

    if (coded == NULL) {
        CHECK(0, name);
        return 0;
    }
    len = zvx_codec14_encode_frame(packed, ref, keyframe, w, h, coded,
                                   max_coded);
    snprintf(buf, sizeof(buf), "%s: v14 encode ok", name);
    CHECK(len > 0, buf);
    if (len == 0) {
        free(coded);
        return 0;
    }
    rc = zvx_codec14_decode_frame(coded, len, ref, decoded, w, h);
    snprintf(buf, sizeof(buf), "%s: v14 decode ok", name);
    CHECK(rc == 0, buf);
    snprintf(buf, sizeof(buf), "%s: v14 bit-exact", name);
    CHECK(rc == 0 &&
              memcmp(packed, decoded, (size_t)w * h * 3) == 0,
          buf);
    free(coded);
    return len;
}

/* Content built in the Ylift domain: channel 0 (Y) is a
 * smooth gradient while u = R-G and v = B-G carry a
 * high-frequency pattern (multiples of 8, so G = Y-(u+v)/4
 * is exact). Gdiff's channel 0 inherits the pattern, so
 * the per-frame policy must pick Ylift (transform 4). */
static void fill_ylift_content(uint16_t *r, uint16_t *g, uint16_t *b,
                               uint32_t w, uint32_t h, int f)
{
    uint32_t x, y;
    for (y = 0; y < h; y++) {
        for (x = 0; x < w; x++) {
            size_t d = (size_t)y * w + x;
            int yy = 90 + (int)(x / 4) + (int)(y / 8) + f;
            int u = ((int)((x * 7 + y * 13 + (uint32_t)f * 3) % 9) -
                     4) * 8;
            int v = ((int)((x * 3 + y * 11 + (uint32_t)f * 5) % 9) -
                     4) * 8;
            int gg = yy - (u + v) / 4;
            r[d] = (uint16_t)(gg + u);
            g[d] = (uint16_t)gg;
            b[d] = (uint16_t)(gg + v);
        }
    }
}

static void test_codec14_frames(void)
{
    const uint32_t w = 320, h = 240;
    size_t n = (size_t)w * h, raw = n * 3;
    uint16_t *r, *g, *b;
    uint8_t *packed, *decoded, *prev;
    size_t len;

    r = (uint16_t *)malloc(n * sizeof(uint16_t));
    g = (uint16_t *)malloc(n * sizeof(uint16_t));
    b = (uint16_t *)malloc(n * sizeof(uint16_t));
    packed = (uint8_t *)malloc(raw);
    decoded = (uint8_t *)malloc(raw);
    prev = (uint8_t *)malloc(raw);
    CHECK(r != NULL && g != NULL && b != NULL && packed != NULL &&
              decoded != NULL && prev != NULL,
          "v14 frames setup");
    if (r == NULL || g == NULL || b == NULL || packed == NULL ||
        decoded == NULL || prev == NULL) {
        free(r);
        free(g);
        free(b);
        free(packed);
        free(decoded);
        free(prev);
        return;
    }

    /* Ylift content: keyframe + predicted frame round-trip,
     * and the keyframe's transform mask (byte 9 of a keyframe
     * payload) must carry bit 4 (Ylift tables) and no
     * reserved bits. */
    fill_ylift_content(r, g, b, w, h, 0);
    pack_rgb8(r, g, b, packed, n);
    {
        size_t max_coded = zvx_codec14_max_size(w, h);
        uint8_t *coded = (uint8_t *)malloc(max_coded);
        size_t clen = 0;
        if (coded != NULL)
            clen = zvx_codec14_encode_frame(packed, NULL, 1, w, h,
                                            coded, max_coded);
        CHECK(clen > 9 && (coded[9] & 0x10) != 0,
              "v14 ylift content sets mask bit 4");
        CHECK(clen > 9 && (coded[9] & 0xe0) == 0,
              "v14 mask reserved bits zero");
        if (clen > 9) {
            uint8_t saved = coded[9];
            coded[9] = (uint8_t)(saved | 0x20);
            CHECK(zvx_codec14_decode_frame(coded, clen, NULL,
                                           decoded, w, h) != 0,
                  "v14 mask reserved bit rejected");
            coded[9] = saved;
            CHECK(zvx_codec14_decode_frame(coded, clen, NULL,
                                           decoded, w, h) == 0 &&
                      memcmp(packed, decoded, raw) == 0,
                  "v14 restored frame still bit-exact");
        }
        free(coded);
    }
    memcpy(prev, packed, raw);
    fill_ylift_content(r, g, b, w, h, 1);
    pack_rgb8(r, g, b, packed, n);
    codec14_roundtrip(packed, prev, 0, w, h, decoded,
                      "v14 ylift predicted 320x240");

    /* Ordinary content still round-trips through v14. */
    fill_gradient(r, g, b, w, h);
    pack_rgb8(r, g, b, packed, n);
    len = codec14_roundtrip(packed, NULL, 1, w, h, decoded,
                            "v14 gradient 320x240");
    CHECK(len > 0 && len < raw, "v14 gradient compresses below raw");

    fill_noise(r, g, b, w, h);
    pack_rgb8(r, g, b, packed, n);
    len = codec14_roundtrip(packed, NULL, 1, w, h, decoded,
                            "v14 noise 320x240");
    CHECK(len > 0 && len <= raw + 64,
          "v14 noise never exceeds raw + 64 bytes");

    {
        uint8_t tiny[3 * 3 * 2] = { 10, 20, 30, 40, 50, 60,
                                    70, 80, 90, 15, 25, 35,
                                    45, 55, 65, 75, 85, 95 };
        uint8_t tiny_dec[3 * 3 * 2];
        codec14_roundtrip(tiny, NULL, 1, 1, 1, tiny_dec, "v14 1x1");
        codec14_roundtrip(tiny, NULL, 1, 3, 2, tiny_dec, "v14 3x2");
        codec14_roundtrip(tiny, tiny, 0, 3, 2, tiny_dec,
                          "v14 3x2 predicted");
    }

    /* Handcrafted corrupt v14 payloads (1x1 keyframe:
     * u32 w, u32 h, u8 flags, u8 mask, then tiles as
     * u32 tile_len + u32 tw + u32 th + u8 tile_flags + body). */
    {
        uint8_t buf[64];
        uint8_t out1[3];
        size_t pos;
        int i;
        /* mask reserved bit 5, nothing after it. */
        memset(buf, 0, sizeof(buf));
        buf[0] = 1;
        buf[4] = 1;
        buf[9] = 0x20;
        CHECK(zvx_codec14_decode_frame(buf, 10, NULL, out1, 1, 1) != 0,
              "v14 mask bit 5 rejected");
        /* Mask bit 4 (Ylift) with no table bytes following. */
        buf[9] = 0x10;
        CHECK(zvx_codec14_decode_frame(buf, 10, NULL, out1, 1, 1) != 0,
              "v14 mask bit 4 without tables rejected");
        /* Tile-level cases with mask 0 (no tables). */
        for (i = 0; i < 5; i++) {
            static const uint8_t bad_flags[5] = {
                10, /* transform 5 (invalid) */
                14, /* transform 7 (invalid) */
                0x10, /* reserved bit 4 */
                8, /* transform 4 but mask bit clear */
                0x09 /* raw tile with transform bits set */
            };
            static const char *bad_names[5] = {
                "v14 tile transform 5 rejected",
                "v14 tile transform 7 rejected",
                "v14 tile_flags reserved bit rejected",
                "v14 ylift tile without mask bit rejected",
                "v14 raw tile with transform bits rejected"
            };
            memset(buf, 0, sizeof(buf));
            buf[0] = 1;
            buf[4] = 1;
            buf[9] = 0; /* mask */
            pos = 10;
            buf[pos] = 12; /* tile_len = 9 header + 3 body */
            pos += 4;
            buf[pos] = 1; /* tw */
            buf[pos + 4] = 1; /* th */
            buf[pos + 8] = bad_flags[i];
            buf[pos + 9] = 200;
            buf[pos + 10] = 100;
            buf[pos + 11] = 50;
            CHECK(zvx_codec14_decode_frame(buf, pos + 12, NULL, out1,
                                           1, 1) != 0,
                  bad_names[i]);
        }
        /* Sanity: the same handcrafted frame with a raw tile
         * decodes bit-exact, so the rejections above are the
         * flags/mask checks and not a broken harness. */
        memset(buf, 0, sizeof(buf));
        buf[0] = 1;
        buf[4] = 1;
        buf[9] = 0;
        pos = 10;
        buf[pos] = 12;
        pos += 4;
        buf[pos] = 1;
        buf[pos + 4] = 1;
        buf[pos + 8] = 0x01; /* raw */
        buf[pos + 9] = 200;
        buf[pos + 10] = 100;
        buf[pos + 11] = 50;
        CHECK(zvx_codec14_decode_frame(buf, pos + 12, NULL, out1, 1,
                                       1) == 0 &&
                  out1[0] == 200 && out1[1] == 100 && out1[2] == 50,
              "v14 handcrafted raw tile decodes bit-exact");
    }

    free(r);
    free(g);
    free(b);
    free(packed);
    free(decoded);
    free(prev);
}

/* Per-frame transform policy (v0.28): on a multi-tile frame
 * Ylift content must take the forced-Ylift policy (mask
 * exactly bit 4: every coded tile Ylift, no gate4 table
 * sets) and smooth RGB gradient content must stay on the
 * gate4 policy (mask bit 4 clear), both bit-exact. */
static void test_codec14_tpolicy(void)
{
    const uint32_t w = 1024, h = 512;
    size_t raw = (size_t)w * h * 3;
    uint8_t *packed = (uint8_t *)malloc(raw);
    uint8_t *decoded = (uint8_t *)malloc(raw);
    uint8_t *coded = (uint8_t *)malloc(zvx_codec14_max_size(w, h));
    uint32_t x, y;
    size_t len;

    CHECK(packed != NULL && decoded != NULL && coded != NULL,
          "v14 tpolicy setup");
    if (packed == NULL || decoded == NULL || coded == NULL) {
        free(packed);
        free(decoded);
        free(coded);
        return;
    }

    /* Ylift-domain content (bounded version of
     * fill_ylift_content for a 1024x512 frame). */
    for (y = 0; y < h; y++) {
        for (x = 0; x < w; x++) {
            size_t d = ((size_t)y * w + x) * 3;
            int yy = 100 + (int)((x / 4) % 60) +
                     (int)((y / 8) % 30);
            int u = ((int)((x * 7 + y * 13) % 9) - 4) * 8;
            int v = ((int)((x * 3 + y * 11) % 9) - 4) * 8;
            int gg = yy - (u + v) / 4;
            packed[d + 0] = (uint8_t)(gg + u);
            packed[d + 1] = (uint8_t)gg;
            packed[d + 2] = (uint8_t)(gg + v);
        }
    }
    len = zvx_codec14_encode_frame(packed, NULL, 1, w, h, coded,
                                   zvx_codec14_max_size(w, h));
    CHECK(len > 9 && coded[9] == 0x10,
          "v14 tpolicy ylift content mask is exactly bit 4");
    CHECK(len > 0 &&
              zvx_codec14_decode_frame(coded, len, NULL, decoded,
                                       w, h) == 0 &&
              memcmp(packed, decoded, raw) == 0,
          "v14 tpolicy ylift content bit-exact");

    /* Smooth RGB gradient: gate4 policy, no Ylift tables. */
    for (y = 0; y < h; y++) {
        for (x = 0; x < w; x++) {
            size_t d = ((size_t)y * w + x) * 3;
            packed[d + 0] = (uint8_t)(x * 255 / (w - 1));
            packed[d + 1] = (uint8_t)((x + y) * 255 / (w + h - 2));
            packed[d + 2] = (uint8_t)(255 - x * 255 / (w - 1));
        }
    }
    len = zvx_codec14_encode_frame(packed, NULL, 1, w, h, coded,
                                   zvx_codec14_max_size(w, h));
    CHECK(len > 9 && (coded[9] & 0x10) == 0,
          "v14 tpolicy gradient mask bit 4 clear");
    CHECK(len > 0 &&
              zvx_codec14_decode_frame(coded, len, NULL, decoded,
                                       w, h) == 0 &&
              memcmp(packed, decoded, raw) == 0,
          "v14 tpolicy gradient bit-exact");

    /* New entropy mode + Ylift: textured content (smooth base
     * with sparse deterministic perturbation, footage-like
     * nonzero-residual rate) under forced Ylift must pick the
     * new entropy mode (flags bit 2) with mask exactly bit 4,
     * exercising the dom-4 new-mode decode tables in ctest. */
    for (y = 0; y < h; y++) {
        for (x = 0; x < w; x++) {
            size_t d = ((size_t)y * w + x) * 3;
            uint32_t s = (x * 2654435761u) ^ (y * 40503u);
            int base = 90 + (int)(x * 60 / w) + (int)(y * 30 / h);
            int ch;
            for (ch = 0; ch < 3; ch++) {
                s = s * 1664525u + 1013904223u;
                int pert = ((s >> 16) % 4 == 0)
                               ? (int)((s >> 8) % 17) - 8
                               : 0;
                int val = base + ch * 7 + pert;
                packed[d + ch] =
                    (uint8_t)(val < 0 ? 0 : val > 255 ? 255 : val);
            }
        }
    }
    setenv("ZVX_TPOLICY", "ylift", 1);
    len = zvx_codec14_encode_frame(packed, NULL, 1, w, h, coded,
                                   zvx_codec14_max_size(w, h));
    unsetenv("ZVX_TPOLICY");
    CHECK(len > 9 && (coded[8] & 0x04) != 0 && coded[9] == 0x10,
          "v14 new entropy mode + ylift flags/mask");
    CHECK(len > 0 &&
              zvx_codec14_decode_frame(coded, len, NULL, decoded,
                                       w, h) == 0 &&
              memcmp(packed, decoded, raw) == 0,
          "v14 new entropy mode + ylift bit-exact");

    free(packed);
    free(decoded);
    free(coded);
}

/* Container v16 (v0.30): packed table bitstreams, rich
 * new-mode contexts (frame flag bit 3, exact-costed per
 * frame against the v15 base contexts), gradient-branch
 * predictor with NE correction. */
static void fill_v16_content(uint8_t *px, uint32_t w, uint32_t h,
                             int pattern, int shift)
{
    uint32_t x, y;
    for (y = 0; y < h; y++) {
        for (x = 0; x < w; x++) {
            size_t d = ((size_t)y * w + x) * 3;
            int base = 40 + (int)(x * 160 / w) / 2 +
                       (int)(y * 80 / h) / 2 + shift;
            int n0 = 0, n1 = 0, n2 = 0;
            int r, g, b;
            if (pattern) {
                n0 = (int)((x * 7 + y * 13) % 9) - 4;
                n1 = (int)((x * 3 + y * 11) % 9) - 4;
                n2 = (int)((x * 5 + y * 7) % 9) - 4;
            }
            r = base + 30 + n0;
            g = base + n1;
            b = base - 20 + n2;
            px[d] = (uint8_t)(r < 0 ? 0 : r > 255 ? 255 : r);
            px[d + 1] = (uint8_t)(g < 0 ? 0 : g > 255 ? 255 : g);
            px[d + 2] = (uint8_t)(b < 0 ? 0 : b > 255 ? 255 : b);
        }
    }
}

static size_t codec16_roundtrip(const uint8_t *packed,
                                const uint8_t *ref, int keyframe,
                                uint32_t w, uint32_t h,
                                uint8_t *decoded, const char *name)
{
    size_t max_coded = zvx_codec16_max_size(w, h);
    uint8_t *coded = (uint8_t *)malloc(max_coded);
    size_t len = 0;
    int rc;
    char buf[128];

    if (coded == NULL) {
        CHECK(0, name);
        return 0;
    }
    len = zvx_codec16_encode_frame(packed, ref, keyframe, w, h,
                                   coded, max_coded);
    snprintf(buf, sizeof(buf), "%s: v16 encode ok", name);
    CHECK(len > 0, buf);
    if (len == 0) {
        free(coded);
        return 0;
    }
    rc = zvx_codec16_decode_frame(coded, len, ref, decoded, w, h);
    snprintf(buf, sizeof(buf), "%s: v16 decode ok", name);
    CHECK(rc == 0, buf);
    snprintf(buf, sizeof(buf), "%s: v16 bit-exact", name);
    CHECK(rc == 0 &&
              memcmp(packed, decoded, (size_t)w * h * 3) == 0,
          buf);
    free(coded);
    return len;
}

static void test_codec16_frames(void)
{
    /* Regression: fused new-mode encode with tile symbol
     * count n % 4 != 0 (127x65 smooth picks new mode, flag
     * bit 2). The rotating flag-lane locals once wrote the
     * final rANS states permuted for such tiles, producing
     * an undecodable stream; bench geometries all have
     * n % 4 == 0 and never caught it. */
    {
        const uint32_t w = 127, h = 65;
        size_t raw = (size_t)w * h * 3;
        uint8_t *px = (uint8_t *)malloc(raw);
        uint8_t *prev = (uint8_t *)malloc(raw);
        uint8_t *dec = (uint8_t *)malloc(raw);
        size_t max_coded = zvx_codec16_max_size(w, h);
        uint8_t *coded = (uint8_t *)malloc(max_coded);
        size_t len = 0;
        CHECK(px != NULL && prev != NULL && dec != NULL &&
                  coded != NULL,
              "v16 127x65 setup");
        if (px != NULL && prev != NULL && dec != NULL &&
            coded != NULL) {
            fill_v16_content(px, w, h, 0, 0);
            len = zvx_codec16_encode_frame(px, NULL, 1, w, h,
                                           coded, max_coded);
            CHECK(len > 9 && (coded[8] & 0x04) != 0,
                  "v16 127x65 smooth picks new entropy mode");
            CHECK(len > 0 &&
                      zvx_codec16_decode_frame(coded, len, NULL,
                                               dec, w, h) == 0 &&
                      memcmp(px, dec, raw) == 0,
                  "v16 127x65 n%4!=0 fused bit-exact");
            memcpy(prev, px, raw);
            fill_v16_content(px, w, h, 0, 1);
            codec16_roundtrip(px, prev, 0, w, h, dec,
                              "v16 127x65 predicted");
        }
        free(px);
        free(prev);
        free(dec);
        free(coded);
    }

    /* Rich contexts: fine-pattern content must pick new
     * mode + rich scheme (flag bits 2 and 3) and round-trip;
     * reserved flag/mask bits and truncation are rejected. */
    {
        const uint32_t w = 320, h = 240;
        size_t raw = (size_t)w * h * 3;
        uint8_t *px = (uint8_t *)malloc(raw);
        uint8_t *prev = (uint8_t *)malloc(raw);
        uint8_t *dec = (uint8_t *)malloc(raw);
        size_t max_coded = zvx_codec16_max_size(w, h);
        uint8_t *coded = (uint8_t *)malloc(max_coded);
        size_t len = 0;
        CHECK(px != NULL && prev != NULL && dec != NULL &&
                  coded != NULL,
              "v16 rich setup");
        if (px != NULL && prev != NULL && dec != NULL &&
            coded != NULL) {
            fill_v16_content(px, w, h, 1, 0);
            len = zvx_codec16_encode_frame(px, NULL, 1, w, h,
                                           coded, max_coded);
            CHECK(len > 9 && (coded[8] & 0x0c) == 0x0c,
                  "v16 pattern picks new mode + rich contexts");
            CHECK(len > 0 &&
                      zvx_codec16_decode_frame(coded, len, NULL,
                                               dec, w, h) == 0 &&
                      memcmp(px, dec, raw) == 0,
                  "v16 rich keyframe bit-exact");
            if (len > 9) {
                uint8_t saved = coded[8];
                coded[8] = (uint8_t)(saved | 0x10);
                CHECK(zvx_codec16_decode_frame(coded, len, NULL,
                                               dec, w, h) != 0,
                      "v16 reserved flag bit rejected");
                coded[8] = saved;
                saved = coded[9];
                coded[9] = (uint8_t)(saved | 0x20);
                CHECK(zvx_codec16_decode_frame(coded, len, NULL,
                                               dec, w, h) != 0,
                      "v16 reserved mask bit rejected");
                coded[9] = saved;
                CHECK(zvx_codec16_decode_frame(coded, len / 2,
                                               NULL, dec, w,
                                               h) != 0,
                      "v16 truncated frame rejected");
                CHECK(zvx_codec16_decode_frame(coded, 10, NULL,
                                               dec, w, h) != 0,
                      "v16 header-only frame rejected");
            }
            memcpy(prev, px, raw);
            fill_v16_content(px, w, h, 1, 1);
            codec16_roundtrip(px, prev, 0, w, h, dec,
                              "v16 pattern predicted");
        }
        free(px);
        free(prev);
        free(dec);
        free(coded);
    }
}

/* Container v17 (v0.31): per-stream new-mode context
 * schemes exact-costed per frame, signalled in a scheme
 * byte present iff frame flag bit 3 is set. */
static void test_codec17_frames(void)
{
    /* Odd geometry, n % 4 != 0: round-trip keyframe and
     * predicted frame (the v0.30 fused-lane lesson). */
    {
        const uint32_t w = 127, h = 65;
        size_t raw = (size_t)w * h * 3;
        uint8_t *px = (uint8_t *)malloc(raw);
        uint8_t *prev = (uint8_t *)malloc(raw);
        uint8_t *dec = (uint8_t *)malloc(raw);
        size_t max_coded = zvx_codec17_max_size(w, h);
        uint8_t *coded = (uint8_t *)malloc(max_coded);
        size_t len = 0;
        CHECK(px != NULL && prev != NULL && dec != NULL &&
                  coded != NULL,
              "v17 127x65 setup");
        if (px != NULL && prev != NULL && dec != NULL &&
            coded != NULL) {
            fill_v16_content(px, w, h, 1, 0);
            len = zvx_codec17_encode_frame(px, NULL, 1, w, h,
                                           coded, max_coded);
            CHECK(len > 0 &&
                      zvx_codec17_decode_frame(coded, len, NULL,
                                               dec, w, h) == 0 &&
                      memcmp(px, dec, raw) == 0,
                  "v17 127x65 keyframe bit-exact");
            memcpy(prev, px, raw);
            fill_v16_content(px, w, h, 1, 1);
            len = zvx_codec17_encode_frame(px, prev, 0, w, h,
                                           coded, max_coded);
            CHECK(len > 0 &&
                      zvx_codec17_decode_frame(coded, len, prev,
                                               dec, w, h) == 0 &&
                      memcmp(px, dec, raw) == 0,
                  "v17 127x65 predicted bit-exact");
        }
        free(px);
        free(prev);
        free(dec);
        free(coded);
    }

    /* Fine-pattern content picks the new entropy mode with
     * a non-base scheme (flag bits 2 and 3, scheme byte at
     * offset 9); invalid scheme values, the reserved scheme
     * bit, reserved flag bits and truncation are rejected. */
    {
        const uint32_t w = 320, h = 240;
        size_t raw = (size_t)w * h * 3;
        uint8_t *px = (uint8_t *)malloc(raw);
        uint8_t *dec = (uint8_t *)malloc(raw);
        size_t max_coded = zvx_codec17_max_size(w, h);
        uint8_t *coded = (uint8_t *)malloc(max_coded);
        size_t len = 0;
        CHECK(px != NULL && dec != NULL && coded != NULL,
              "v17 scheme setup");
        if (px != NULL && dec != NULL && coded != NULL) {
            fill_v16_content(px, w, h, 1, 0);
            len = zvx_codec17_encode_frame(px, NULL, 1, w, h,
                                           coded, max_coded);
            CHECK(len > 10 && (coded[8] & 0x0c) == 0x0c,
                  "v17 pattern picks new mode + scheme byte");
            CHECK(len > 0 &&
                      zvx_codec17_decode_frame(coded, len, NULL,
                                               dec, w, h) == 0 &&
                      memcmp(px, dec, raw) == 0,
                  "v17 scheme keyframe bit-exact");
            if (len > 10 && (coded[8] & 0x08) != 0) {
                uint8_t saved = coded[9];
                coded[9] = (uint8_t)((saved & 0xfc) | 0x03);
                CHECK(zvx_codec17_decode_frame(coded, len, NULL,
                                               dec, w, h) != 0,
                      "v17 invalid flag scheme rejected");
                coded[9] = (uint8_t)(saved | 0x80);
                CHECK(zvx_codec17_decode_frame(coded, len, NULL,
                                               dec, w, h) != 0,
                      "v17 reserved scheme bit rejected");
                coded[9] = saved;
                saved = coded[8];
                coded[8] = (uint8_t)(saved | 0x10);
                CHECK(zvx_codec17_decode_frame(coded, len, NULL,
                                               dec, w, h) != 0,
                      "v17 reserved flag bit rejected");
                coded[8] = saved;
                CHECK(zvx_codec17_decode_frame(coded, len / 2,
                                               NULL, dec, w,
                                               h) != 0,
                      "v17 truncated frame rejected");
            }
        }
        free(px);
        free(dec);
        free(coded);
    }
}


/* Container v18 (v0.34): fourth flag/sign/mag context
 * scheme (2 bits per stream in the scheme byte, tail
 * 2..3 reserved), binary EG9 / magnitude EG8 table
 * orders, extra gradient-branch predictor terms and
 * Ylift cross-channel residual prediction. */
static void test_codec18_frames(void)
{
    /* Odd geometry, n % 4 != 0, new mode: keyframe and
     * predicted frame bit-exact (the v0.30 fused-lane
     * lesson, now with scheme-3 contexts in play). */
    {
        const uint32_t w = 127, h = 65;
        size_t raw = (size_t)w * h * 3;
        uint8_t *px = (uint8_t *)malloc(raw);
        uint8_t *prev = (uint8_t *)malloc(raw);
        uint8_t *dec = (uint8_t *)malloc(raw);
        size_t max_coded = zvx_codec18_max_size(w, h);
        uint8_t *coded = (uint8_t *)malloc(max_coded);
        size_t len = 0;
        CHECK(px != NULL && prev != NULL && dec != NULL &&
                  coded != NULL,
              "v18 127x65 setup");
        if (px != NULL && prev != NULL && dec != NULL &&
            coded != NULL) {
            fill_v16_content(px, w, h, 1, 0);
            len = zvx_codec18_encode_frame(px, NULL, 1, w, h,
                                           coded, max_coded);
            CHECK(len > 0 &&
                      zvx_codec18_decode_frame(coded, len, NULL,
                                               dec, w, h) == 0 &&
                      memcmp(px, dec, raw) == 0,
                  "v18 127x65 keyframe bit-exact");
            memcpy(prev, px, raw);
            fill_v16_content(px, w, h, 1, 1);
            len = zvx_codec18_encode_frame(px, prev, 0, w, h,
                                           coded, max_coded);
            CHECK(len > 0 &&
                      zvx_codec18_decode_frame(coded, len, prev,
                                               dec, w, h) == 0 &&
                      memcmp(px, dec, raw) == 0,
                  "v18 127x65 predicted bit-exact");
        }
        free(px);
        free(prev);
        free(dec);
        free(coded);
    }

    /* Fine-pattern content picks the new entropy mode with
     * a scheme byte; reserved tail scheme values (2 and 3),
     * reserved flag bits and truncation are rejected. */
    {
        const uint32_t w = 320, h = 240;
        size_t raw = (size_t)w * h * 3;
        uint8_t *px = (uint8_t *)malloc(raw);
        uint8_t *dec = (uint8_t *)malloc(raw);
        size_t max_coded = zvx_codec18_max_size(w, h);
        uint8_t *coded = (uint8_t *)malloc(max_coded);
        size_t len = 0;
        CHECK(px != NULL && dec != NULL && coded != NULL,
              "v18 scheme setup");
        if (px != NULL && dec != NULL && coded != NULL) {
            fill_v16_content(px, w, h, 1, 0);
            len = zvx_codec18_encode_frame(px, NULL, 1, w, h,
                                           coded, max_coded);
            CHECK(len > 10 && (coded[8] & 0x0c) == 0x0c,
                  "v18 pattern picks new mode + scheme byte");
            CHECK(len > 0 &&
                      zvx_codec18_decode_frame(coded, len, NULL,
                                               dec, w, h) == 0 &&
                      memcmp(px, dec, raw) == 0,
                  "v18 scheme keyframe bit-exact");
            if (len > 10 && (coded[8] & 0x08) != 0) {
                uint8_t saved = coded[9];
                coded[9] = (uint8_t)((saved & 0x3f) | 0x80);
                CHECK(zvx_codec18_decode_frame(coded, len, NULL,
                                               dec, w, h) != 0,
                      "v18 reserved tail scheme 2 rejected");
                coded[9] = (uint8_t)((saved & 0x3f) | 0xc0);
                CHECK(zvx_codec18_decode_frame(coded, len, NULL,
                                               dec, w, h) != 0,
                      "v18 reserved tail scheme 3 rejected");
                coded[9] = saved;
                saved = coded[8];
                coded[8] = (uint8_t)(saved | 0x10);
                CHECK(zvx_codec18_decode_frame(coded, len, NULL,
                                               dec, w, h) != 0,
                      "v18 reserved flag bit rejected");
                coded[8] = saved;
                CHECK(zvx_codec18_decode_frame(coded, len / 2,
                                               NULL, dec, w,
                                               h) != 0,
                      "v18 truncated frame rejected");
            }
        }
        free(px);
        free(dec);
        free(coded);
    }

    /* Forced scheme 3 on flag/sign/mag (ZVX_SCHEME): the
     * scheme byte must carry 3/3/3 and both geometries
     * round-trip, covering the N/NN feature rows in
     * encode histogram, costing, fused emit and decode. */
    {
        const uint32_t w = 321, h = 241;
        size_t raw = (size_t)w * h * 3;
        uint8_t *px = (uint8_t *)malloc(raw);
        uint8_t *prev = (uint8_t *)malloc(raw);
        uint8_t *dec = (uint8_t *)malloc(raw);
        size_t max_coded = zvx_codec18_max_size(w, h);
        uint8_t *coded = (uint8_t *)malloc(max_coded);
        size_t len = 0;
        CHECK(px != NULL && prev != NULL && dec != NULL &&
                  coded != NULL,
              "v18 forced scheme3 setup");
        if (px != NULL && prev != NULL && dec != NULL &&
            coded != NULL) {
            setenv("ZVX_SCHEME", "3,3,3,1", 1);
            fill_v16_content(px, w, h, 1, 0);
            len = zvx_codec18_encode_frame(px, NULL, 1, w, h,
                                           coded, max_coded);
            CHECK(len > 10 && (coded[8] & 0x0c) == 0x0c &&
                      coded[9] == 0x7f,
                  "v18 forced scheme byte is 3/3/3/1");
            CHECK(len > 0 &&
                      zvx_codec18_decode_frame(coded, len, NULL,
                                               dec, w, h) == 0 &&
                      memcmp(px, dec, raw) == 0,
                  "v18 forced scheme3 keyframe bit-exact");
            memcpy(prev, px, raw);
            fill_v16_content(px, w, h, 1, 1);
            len = zvx_codec18_encode_frame(px, prev, 0, w, h,
                                           coded, max_coded);
            CHECK(len > 0 &&
                      zvx_codec18_decode_frame(coded, len, prev,
                                               dec, w, h) == 0 &&
                      memcmp(px, dec, raw) == 0,
                  "v18 forced scheme3 predicted bit-exact");
            unsetenv("ZVX_SCHEME");
        }
        free(px);
        free(prev);
        free(dec);
        free(coded);
    }

    /* Ylift cross-channel prediction: forced Ylift in both
     * entropy modes (smooth content picks the old mode,
     * pattern content the new mode), keyframe + predicted. */
    {
        const uint32_t w = 320, h = 240;
        size_t raw = (size_t)w * h * 3;
        uint8_t *px = (uint8_t *)malloc(raw);
        uint8_t *prev = (uint8_t *)malloc(raw);
        uint8_t *dec = (uint8_t *)malloc(raw);
        size_t max_coded = zvx_codec18_max_size(w, h);
        uint8_t *coded = (uint8_t *)malloc(max_coded);
        size_t len = 0;
        int pattern;
        CHECK(px != NULL && prev != NULL && dec != NULL &&
                  coded != NULL,
              "v18 ylift cross setup");
        if (px != NULL && prev != NULL && dec != NULL &&
            coded != NULL) {
            setenv("ZVX_TPOLICY", "ylift", 1);
            for (pattern = 0; pattern < 2; pattern++) {
                fill_v16_content(px, w, h, pattern, 0);
                len = zvx_codec18_encode_frame(px, NULL, 1, w,
                                               h, coded,
                                               max_coded);
                CHECK(len > 0 &&
                          ((coded[8] & 0x04) != 0) == pattern &&
                          zvx_codec18_decode_frame(coded, len,
                                                   NULL, dec,
                                                   w, h) == 0 &&
                          memcmp(px, dec, raw) == 0,
                      pattern ? "v18 ylift new-mode keyframe "
                                "bit-exact"
                              : "v18 ylift old-mode keyframe "
                                "bit-exact");
                memcpy(prev, px, raw);
                fill_v16_content(px, w, h, pattern, 3);
                len = zvx_codec18_encode_frame(px, prev, 0, w,
                                               h, coded,
                                               max_coded);
                CHECK(len > 0 &&
                          zvx_codec18_decode_frame(coded, len,
                                                   prev, dec,
                                                   w, h) == 0 &&
                          memcmp(px, dec, raw) == 0,
                      pattern ? "v18 ylift new-mode predicted "
                                "bit-exact"
                              : "v18 ylift old-mode predicted "
                                "bit-exact");
            }
            unsetenv("ZVX_TPOLICY");
        }
        free(px);
        free(prev);
        free(dec);
        free(coded);
    }
}


/* Container v19 (v0.36): fifth flag/sign/mag context
 * scheme + third tail scheme (3/3/3/2 bits in the 2-byte
 * scheme/quant field, reserved values rejected) and
 * per-frame exact-costed frequency-table quantization. */
static void test_codec19_frames(void)
{
    /* Odd geometry, n % 4 != 0, new mode: keyframe and
     * predicted frame bit-exact. */
    {
        const uint32_t w = 127, h = 65;
        size_t raw = (size_t)w * h * 3;
        uint8_t *px = (uint8_t *)malloc(raw);
        uint8_t *prev = (uint8_t *)malloc(raw);
        uint8_t *dec = (uint8_t *)malloc(raw);
        size_t max_coded = zvx_codec19_max_size(w, h);
        uint8_t *coded = (uint8_t *)malloc(max_coded);
        size_t len = 0;
        CHECK(px != NULL && prev != NULL && dec != NULL &&
                  coded != NULL,
              "v19 127x65 setup");
        if (px != NULL && prev != NULL && dec != NULL &&
            coded != NULL) {
            fill_v16_content(px, w, h, 1, 0);
            len = zvx_codec19_encode_frame(px, NULL, 1, w, h,
                                           coded, max_coded);
            CHECK(len > 0 &&
                      zvx_codec19_decode_frame(coded, len, NULL,
                                               dec, w, h) == 0 &&
                      memcmp(px, dec, raw) == 0,
                  "v19 127x65 keyframe bit-exact");
            memcpy(prev, px, raw);
            fill_v16_content(px, w, h, 1, 1);
            len = zvx_codec19_encode_frame(px, prev, 0, w, h,
                                           coded, max_coded);
            CHECK(len > 0 &&
                      zvx_codec19_decode_frame(coded, len, prev,
                                               dec, w, h) == 0 &&
                      memcmp(px, dec, raw) == 0,
                  "v19 127x65 predicted bit-exact");
        }
        free(px);
        free(prev);
        free(dec);
        free(coded);
    }

    /* Fine-pattern content picks the new entropy mode with
     * a scheme/quant field; reserved scheme values,
     * reserved flag bits and truncation are rejected. */
    {
        const uint32_t w = 320, h = 240;
        size_t raw = (size_t)w * h * 3;
        uint8_t *px = (uint8_t *)malloc(raw);
        uint8_t *dec = (uint8_t *)malloc(raw);
        size_t max_coded = zvx_codec19_max_size(w, h);
        uint8_t *coded = (uint8_t *)malloc(max_coded);
        size_t len = 0;
        CHECK(px != NULL && dec != NULL && coded != NULL,
              "v19 scheme setup");
        if (px != NULL && dec != NULL && coded != NULL) {
            fill_v16_content(px, w, h, 1, 0);
            len = zvx_codec19_encode_frame(px, NULL, 1, w, h,
                                           coded, max_coded);
            CHECK(len > 11 && (coded[8] & 0x0c) == 0x0c,
                  "v19 pattern picks new mode + scheme field");
            CHECK(len > 0 &&
                      zvx_codec19_decode_frame(coded, len, NULL,
                                               dec, w, h) == 0 &&
                      memcmp(px, dec, raw) == 0,
                  "v19 scheme keyframe bit-exact");
            if (len > 11 && (coded[8] & 0x08) != 0) {
                unsigned field = (unsigned)coded[9] |
                                 ((unsigned)coded[10] << 8);
                unsigned saved = field;
                /* flag scheme 5 (reserved) */
                field = (saved & ~7u) | 5u;
                coded[9] = (uint8_t)field;
                coded[10] = (uint8_t)(field >> 8);
                CHECK(zvx_codec19_decode_frame(coded, len, NULL,
                                               dec, w, h) != 0,
                      "v19 reserved flag scheme 5 rejected");
                /* tail scheme 3 (reserved) */
                field = (saved & ~(3u << 9)) | (3u << 9);
                coded[9] = (uint8_t)field;
                coded[10] = (uint8_t)(field >> 8);
                CHECK(zvx_codec19_decode_frame(coded, len, NULL,
                                               dec, w, h) != 0,
                      "v19 reserved tail scheme 3 rejected");
                coded[9] = (uint8_t)saved;
                coded[10] = (uint8_t)(saved >> 8);
                coded[8] = (uint8_t)(coded[8] | 0x80);
                CHECK(zvx_codec19_decode_frame(coded, len, NULL,
                                               dec, w, h) != 0,
                      "v19 reserved flag bit 7 rejected");
                coded[8] = (uint8_t)(coded[8] & ~0x80);
                coded[8] = (uint8_t)(coded[8] | 0x10);
                CHECK(zvx_codec19_decode_frame(coded, len, NULL,
                                               dec, w, h) != 0,
                      "v19 coded mode section without "
                      "predicted rejected");
                coded[8] = (uint8_t)(coded[8] & ~0x10);
                CHECK(zvx_codec19_decode_frame(coded, len / 2,
                                               NULL, dec, w,
                                               h) != 0,
                      "v19 truncated frame rejected");
            }
        }
        free(px);
        free(dec);
        free(coded);
    }

    /* Forced scheme 4/4/4/2 (ZVX_SCHEME): the field must
     * carry those schemes (quant indices are exact-costed
     * and may be nonzero) and both frames round-trip,
     * covering phase/nmag5 in encode histogram, costing,
     * fused emit and decode. */
    {
        const uint32_t w = 321, h = 241;
        size_t raw = (size_t)w * h * 3;
        uint8_t *px = (uint8_t *)malloc(raw);
        uint8_t *prev = (uint8_t *)malloc(raw);
        uint8_t *dec = (uint8_t *)malloc(raw);
        size_t max_coded = zvx_codec19_max_size(w, h);
        uint8_t *coded = (uint8_t *)malloc(max_coded);
        size_t len = 0;
        CHECK(px != NULL && prev != NULL && dec != NULL &&
                  coded != NULL,
              "v19 forced scheme4 setup");
        if (px != NULL && prev != NULL && dec != NULL &&
            coded != NULL) {
            unsigned field;
            setenv("ZVX_SCHEME", "4,4,4,2", 1);
            fill_v16_content(px, w, h, 1, 0);
            len = zvx_codec19_encode_frame(px, NULL, 1, w, h,
                                           coded, max_coded);
            field = len > 11 ? (unsigned)coded[9] |
                                   ((unsigned)coded[10] << 8)
                             : 0;
            CHECK(len > 11 && (coded[8] & 0x0c) == 0x0c &&
                      (field & 7u) == 4u &&
                      ((field >> 3) & 7u) == 4u &&
                      ((field >> 6) & 7u) == 4u &&
                      ((field >> 9) & 3u) == 2u,
                  "v19 forced field schemes are 4/4/4/2");
            CHECK(len > 0 &&
                      zvx_codec19_decode_frame(coded, len, NULL,
                                               dec, w, h) == 0 &&
                      memcmp(px, dec, raw) == 0,
                  "v19 forced scheme4 keyframe bit-exact");
            memcpy(prev, px, raw);
            fill_v16_content(px, w, h, 1, 1);
            len = zvx_codec19_encode_frame(px, prev, 0, w, h,
                                           coded, max_coded);
            CHECK(len > 0 &&
                      zvx_codec19_decode_frame(coded, len, prev,
                                               dec, w, h) == 0 &&
                      memcmp(px, dec, raw) == 0,
                  "v19 forced scheme4 predicted bit-exact");
            unsetenv("ZVX_SCHEME");
        }
        free(px);
        free(prev);
        free(dec);
        free(coded);
    }
}

static void test_codec20_frames(void)
{
    /* Odd geometry, new mode: keyframe and predicted frame
     * bit-exact. */
    {
        const uint32_t w = 127, h = 65;
        size_t raw = (size_t)w * h * 3;
        uint8_t *px = (uint8_t *)malloc(raw);
        uint8_t *prev = (uint8_t *)malloc(raw);
        uint8_t *dec = (uint8_t *)malloc(raw);
        size_t max_coded = zvx_codec20_max_size(w, h);
        uint8_t *coded = (uint8_t *)malloc(max_coded);
        size_t len = 0;
        CHECK(px != NULL && prev != NULL && dec != NULL &&
                  coded != NULL,
              "v20 127x65 setup");
        if (px != NULL && prev != NULL && dec != NULL &&
            coded != NULL) {
            fill_v16_content(px, w, h, 1, 0);
            len = zvx_codec20_encode_frame(px, NULL, 1, w, h,
                                           coded, max_coded);
            CHECK(len > 0 &&
                      zvx_codec20_decode_frame(coded, len, NULL,
                                               dec, w, h) == 0 &&
                      memcmp(px, dec, raw) == 0,
                  "v20 127x65 keyframe bit-exact");
            memcpy(prev, px, raw);
            fill_v16_content(px, w, h, 1, 1);
            len = zvx_codec20_encode_frame(px, prev, 0, w, h,
                                           coded, max_coded);
            CHECK(len > 0 &&
                      zvx_codec20_decode_frame(coded, len, prev,
                                               dec, w, h) == 0 &&
                      memcmp(px, dec, raw) == 0,
                  "v20 127x65 predicted bit-exact");
        }
        free(px);
        free(prev);
        free(dec);
        free(coded);
    }

    /* Forced schemes 5/5/5/3 (ZVX_SCHEME): the field must
     * carry those schemes and both frames round-trip,
     * covering flag5 phase/wmag5, mag5 nemag3, sign5
     * curmag2 and tail3 wmag5 in histogram, costing,
     * fused emit and decode. Reserved scheme 6, reserved
     * extension bits and truncation are rejected. */
    {
        const uint32_t w = 321, h = 241;
        size_t raw = (size_t)w * h * 3;
        uint8_t *px = (uint8_t *)malloc(raw);
        uint8_t *prev = (uint8_t *)malloc(raw);
        uint8_t *dec = (uint8_t *)malloc(raw);
        size_t max_coded = zvx_codec20_max_size(w, h);
        uint8_t *coded = (uint8_t *)malloc(max_coded);
        size_t len = 0;
        CHECK(px != NULL && prev != NULL && dec != NULL &&
                  coded != NULL,
              "v20 forced scheme5 setup");
        if (px != NULL && prev != NULL && dec != NULL &&
            coded != NULL) {
            unsigned field;
            setenv("ZVX_SCHEME", "5,5,5,3", 1);
            fill_v16_content(px, w, h, 1, 0);
            len = zvx_codec20_encode_frame(px, NULL, 1, w, h,
                                           coded, max_coded);
            field = len > 11 ? (unsigned)coded[9] |
                                   ((unsigned)coded[10] << 8)
                             : 0;
            CHECK(len > 11 && (coded[8] & 0x0c) == 0x0c &&
                      (field & 7u) == 5u &&
                      ((field >> 3) & 7u) == 5u &&
                      ((field >> 6) & 7u) == 5u &&
                      ((field >> 9) & 3u) == 3u,
                  "v20 forced field schemes are 5/5/5/3");
            CHECK(len > 0 &&
                      zvx_codec20_decode_frame(coded, len, NULL,
                                               dec, w, h) == 0 &&
                      memcmp(px, dec, raw) == 0,
                  "v20 forced scheme5 keyframe bit-exact");
            memcpy(prev, px, raw);
            fill_v16_content(px, w, h, 1, 1);
            len = zvx_codec20_encode_frame(px, prev, 0, w, h,
                                           coded, max_coded);
            CHECK(len > 0 &&
                      zvx_codec20_decode_frame(coded, len, prev,
                                               dec, w, h) == 0 &&
                      memcmp(px, dec, raw) == 0,
                  "v20 forced scheme5 predicted bit-exact");
            unsetenv("ZVX_SCHEME");
            /* Reserved flag scheme 6 on the keyframe. */
            fill_v16_content(px, w, h, 1, 0);
            setenv("ZVX_SCHEME", "5,5,5,3", 1);
            len = zvx_codec20_encode_frame(px, NULL, 1, w, h,
                                           coded, max_coded);
            unsetenv("ZVX_SCHEME");
            if (len > 11 && (coded[8] & 0x08) != 0) {
                unsigned saved = (unsigned)coded[9] |
                                 ((unsigned)coded[10] << 8);
                unsigned f2 = (saved & ~7u) | 6u;
                coded[9] = (uint8_t)f2;
                coded[10] = (uint8_t)(f2 >> 8);
                CHECK(zvx_codec20_decode_frame(coded, len, NULL,
                                               dec, w, h) != 0,
                      "v20 reserved flag scheme 6 rejected");
                coded[9] = (uint8_t)saved;
                coded[10] = (uint8_t)(saved >> 8);
                if ((coded[8] & 0x80) != 0 && len > 12) {
                    uint8_t ext = coded[11];
                    coded[11] = (uint8_t)(ext | 0x08);
                    CHECK(zvx_codec20_decode_frame(
                              coded, len, NULL, dec, w, h) != 0,
                          "v20 reserved ext bit rejected");
                    coded[11] = (uint8_t)((ext & ~0x03u) | 0x03u);
                    CHECK(zvx_codec20_decode_frame(
                              coded, len, NULL, dec, w, h) != 0,
                          "v20 reserved tail quant 3 rejected");
                    coded[11] = ext;
                }
                CHECK(zvx_codec20_decode_frame(coded, len / 2,
                                               NULL, dec, w,
                                               h) != 0,
                      "v20 truncated frame rejected");
            }
        }
        free(px);
        free(prev);
        free(dec);
        free(coded);
    }

    /* Smooth content picks old mode; if the old-quant
     * field is present its reserved values are rejected,
     * and the frame round-trips either way. */
    {
        const uint32_t w = 320, h = 240;
        size_t raw = (size_t)w * h * 3;
        uint8_t *px = (uint8_t *)malloc(raw);
        uint8_t *dec = (uint8_t *)malloc(raw);
        size_t max_coded = zvx_codec20_max_size(w, h);
        uint8_t *coded = (uint8_t *)malloc(max_coded);
        size_t len = 0;
        CHECK(px != NULL && dec != NULL && coded != NULL,
              "v20 old-mode setup");
        if (px != NULL && dec != NULL && coded != NULL) {
            fill_v16_content(px, w, h, 0, 0);
            len = zvx_codec20_encode_frame(px, NULL, 1, w, h,
                                           coded, max_coded);
            CHECK(len > 9 &&
                      zvx_codec20_decode_frame(coded, len, NULL,
                                               dec, w, h) == 0 &&
                      memcmp(px, dec, raw) == 0,
                  "v20 smooth keyframe bit-exact");
            if (len > 10 && (coded[8] & 0x04) == 0 &&
                (coded[8] & 0x08) != 0) {
                uint8_t saved = coded[9];
                coded[9] = 0x03;
                CHECK(zvx_codec20_decode_frame(coded, len, NULL,
                                               dec, w, h) != 0,
                      "v20 reserved old quant 3 rejected");
                coded[9] = (uint8_t)(saved | 0x04);
                CHECK(zvx_codec20_decode_frame(coded, len, NULL,
                                               dec, w, h) != 0,
                      "v20 reserved old-field bit rejected");
                coded[9] = saved;
            }
        }
        free(px);
        free(dec);
        free(coded);
    }
}


/* Container v21 (v0.40): payload starts at the flag byte
 * (no u32 w/h), seventh schemes flag6/mag6/sign6/tail4
 * (tail4 via ext bit 4), mode/MV section variant (ext
 * bit 3), old-mode quant index 3, chroma-lift DOM_YLIFT.
 * Reserved scheme 7, reserved ext bits 5..7, reserved
 * tail quant 3 and inconsistent tail4 are rejected. */
static void test_codec21_frames(void)
{
    /* Odd geometry: keyframe and predicted bit-exact. */
    {
        const uint32_t w = 127, h = 65;
        size_t raw = (size_t)w * h * 3;
        uint8_t *px = (uint8_t *)malloc(raw);
        uint8_t *prev = (uint8_t *)malloc(raw);
        uint8_t *dec = (uint8_t *)malloc(raw);
        size_t max_coded = zvx_codec21_max_size(w, h);
        uint8_t *coded = (uint8_t *)malloc(max_coded);
        size_t len = 0;
        CHECK(px != NULL && prev != NULL && dec != NULL &&
                  coded != NULL,
              "v21 127x65 setup");
        if (px != NULL && prev != NULL && dec != NULL &&
            coded != NULL) {
            fill_v16_content(px, w, h, 1, 0);
            len = zvx_codec21_encode_frame(px, NULL, 1, w, h,
                                           coded, max_coded);
            CHECK(len > 0 &&
                      zvx_codec21_decode_frame(coded, len, NULL,
                                               dec, w, h) == 0 &&
                      memcmp(px, dec, raw) == 0,
                  "v21 127x65 keyframe bit-exact");
            memcpy(prev, px, raw);
            fill_v16_content(px, w, h, 1, 1);
            len = zvx_codec21_encode_frame(px, prev, 0, w, h,
                                           coded, max_coded);
            CHECK(len > 0 &&
                      zvx_codec21_decode_frame(coded, len, prev,
                                               dec, w, h) == 0 &&
                      memcmp(px, dec, raw) == 0,
                  "v21 127x65 predicted bit-exact");
        }
        free(px);
        free(prev);
        free(dec);
        free(coded);
    }

    /* Forced seventh schemes 6/6/6/4 (ZVX_SCHEME flag,
     * sign, mag, tail): field at coded[1..2] carries
     * 6/6/6 with tail field 3, ext byte coded[3] bit 4
     * marks tail4; both frames round-trip. */
    {
        const uint32_t w = 321, h = 241;
        size_t raw = (size_t)w * h * 3;
        uint8_t *px = (uint8_t *)malloc(raw);
        uint8_t *prev = (uint8_t *)malloc(raw);
        uint8_t *dec = (uint8_t *)malloc(raw);
        size_t max_coded = zvx_codec21_max_size(w, h);
        uint8_t *coded = (uint8_t *)malloc(max_coded);
        size_t len = 0;
        CHECK(px != NULL && prev != NULL && dec != NULL &&
                  coded != NULL,
              "v21 forced scheme6 setup");
        if (px != NULL && prev != NULL && dec != NULL &&
            coded != NULL) {
            unsigned field;
            setenv("ZVX_SCHEME", "6,6,6,4", 1);
            fill_v16_content(px, w, h, 1, 0);
            len = zvx_codec21_encode_frame(px, NULL, 1, w, h,
                                           coded, max_coded);
            field = len > 3 ? (unsigned)coded[1] |
                                  ((unsigned)coded[2] << 8)
                            : 0;
            CHECK(len > 3 && (coded[0] & 0x8c) == 0x8c &&
                      (field & 7u) == 6u &&
                      ((field >> 3) & 7u) == 6u &&
                      ((field >> 6) & 7u) == 6u &&
                      ((field >> 9) & 3u) == 3u &&
                      (coded[3] & 0x10) != 0,
                  "v21 forced field schemes are 6/6/6/4");
            CHECK(len > 0 &&
                      zvx_codec21_decode_frame(coded, len, NULL,
                                               dec, w, h) == 0 &&
                      memcmp(px, dec, raw) == 0,
                  "v21 forced scheme6 keyframe bit-exact");
            memcpy(prev, px, raw);
            fill_v16_content(px, w, h, 1, 1);
            len = zvx_codec21_encode_frame(px, prev, 0, w, h,
                                           coded, max_coded);
            CHECK(len > 0 &&
                      zvx_codec21_decode_frame(coded, len, prev,
                                               dec, w, h) == 0 &&
                      memcmp(px, dec, raw) == 0,
                  "v21 forced scheme6 predicted bit-exact");
            unsetenv("ZVX_SCHEME");
            /* Corrupt variants of the forced keyframe. */
            fill_v16_content(px, w, h, 1, 0);
            setenv("ZVX_SCHEME", "6,6,6,4", 1);
            len = zvx_codec21_encode_frame(px, NULL, 1, w, h,
                                           coded, max_coded);
            unsetenv("ZVX_SCHEME");
            if (len > 3 && (coded[0] & 0x88) == 0x88) {
                unsigned saved = (unsigned)coded[1] |
                                 ((unsigned)coded[2] << 8);
                uint8_t ext = coded[3];
                unsigned f2 = (saved & ~7u) | 7u;
                coded[1] = (uint8_t)f2;
                coded[2] = (uint8_t)(f2 >> 8);
                CHECK(zvx_codec21_decode_frame(coded, len, NULL,
                                               dec, w, h) != 0,
                      "v21 reserved flag scheme 7 rejected");
                f2 = (saved & ~(3u << 9)) | (2u << 9);
                coded[1] = (uint8_t)f2;
                coded[2] = (uint8_t)(f2 >> 8);
                CHECK(zvx_codec21_decode_frame(coded, len, NULL,
                                               dec, w, h) != 0,
                      "v21 tail4 with tail field 2 rejected");
                coded[1] = (uint8_t)saved;
                coded[2] = (uint8_t)(saved >> 8);
                coded[3] = (uint8_t)(ext | 0x20);
                CHECK(zvx_codec21_decode_frame(coded, len, NULL,
                                               dec, w, h) != 0,
                      "v21 reserved ext bit rejected");
                coded[3] = (uint8_t)((ext & ~0x03u) | 0x03u);
                CHECK(zvx_codec21_decode_frame(coded, len, NULL,
                                               dec, w, h) != 0,
                      "v21 reserved tail quant 3 rejected");
                coded[3] = (uint8_t)(ext | 0x08);
                CHECK(zvx_codec21_decode_frame(coded, len, NULL,
                                               dec, w, h) != 0,
                      "v21 mode variant without coded section "
                      "rejected");
                coded[3] = ext;
                CHECK(zvx_codec21_decode_frame(coded, len / 2,
                                               NULL, dec, w,
                                               h) != 0,
                      "v21 truncated frame rejected");
            }
        }
        free(px);
        free(prev);
        free(dec);
        free(coded);
    }

    /* Mode/MV section variant: a 1-pixel roll of pattern
     * content picks the variant (ext bit 3, coded mode
     * section flag bit 4) and round-trips. */
    {
        const uint32_t w = 320, h = 240;
        size_t raw = (size_t)w * h * 3;
        uint8_t *px = (uint8_t *)malloc(raw);
        uint8_t *prev = (uint8_t *)malloc(raw);
        uint8_t *dec = (uint8_t *)malloc(raw);
        size_t max_coded = zvx_codec21_max_size(w, h);
        uint8_t *coded = (uint8_t *)malloc(max_coded);
        size_t len = 0;
        uint32_t x, y;
        CHECK(px != NULL && prev != NULL && dec != NULL &&
                  coded != NULL,
              "v21 mode variant setup");
        if (px != NULL && prev != NULL && dec != NULL &&
            coded != NULL) {
            fill_v16_content(prev, w, h, 1, 0);
            for (y = 0; y < h; y++)
                for (x = 0; x < w; x++)
                    memcpy(px + ((size_t)y * w + x) * 3,
                           prev + ((size_t)y * w +
                                   (x + w - 1) % w) * 3,
                           3);
            len = zvx_codec21_encode_frame(px, prev, 0, w, h,
                                           coded, max_coded);
            CHECK(len > 3 && (coded[0] & 0x91) == 0x91 &&
                      (coded[3] & 0x08) != 0,
                  "v21 rolled frame picks mode variant");
            CHECK(len > 0 &&
                      zvx_codec21_decode_frame(coded, len, prev,
                                               dec, w, h) == 0 &&
                      memcmp(px, dec, raw) == 0,
                  "v21 mode variant predicted bit-exact");
        }
        free(px);
        free(prev);
        free(dec);
        free(coded);
    }

    /* Old-mode quant index 3 (shift 3): gentle gradient
     * plus +-4 noise picks old mode with quant 3; the
     * frame round-trips and reserved old-field bits are
     * rejected. */
    {
        const uint32_t w = 320, h = 240;
        size_t raw = (size_t)w * h * 3;
        uint8_t *px = (uint8_t *)malloc(raw);
        uint8_t *dec = (uint8_t *)malloc(raw);
        size_t max_coded = zvx_codec21_max_size(w, h);
        uint8_t *coded = (uint8_t *)malloc(max_coded);
        size_t len = 0;
        uint32_t x, y, s = 13u;
        CHECK(px != NULL && dec != NULL && coded != NULL,
              "v21 old quant3 setup");
        if (px != NULL && dec != NULL && coded != NULL) {
            for (y = 0; y < h; y++)
                for (x = 0; x < w; x++) {
                    size_t d = ((size_t)y * w + x) * 3;
                    int nz, base;
                    s = s * 1664525u + 1013904223u;
                    nz = (int)((s >> 16) % 9u) - 4;
                    base = 30 + (int)(x / 4) + (int)(y / 8) + nz;
                    px[d] = (uint8_t)(base + 40 > 255
                                          ? 255
                                          : base + 40);
                    px[d + 1] = (uint8_t)base;
                    px[d + 2] = (uint8_t)(base - 20 < 0
                                              ? 0
                                              : base - 20);
                }
            len = zvx_codec21_encode_frame(px, NULL, 1, w, h,
                                           coded, max_coded);
            CHECK(len > 1 && (coded[0] & 0x0c) == 0x08 &&
                      coded[1] == 0x03,
                  "v21 noisy gradient picks old quant 3");
            CHECK(len > 0 &&
                      zvx_codec21_decode_frame(coded, len, NULL,
                                               dec, w, h) == 0 &&
                      memcmp(px, dec, raw) == 0,
                  "v21 old quant3 keyframe bit-exact");
            if (len > 1 && (coded[0] & 0x08) != 0) {
                coded[1] = 0x07;
                CHECK(zvx_codec21_decode_frame(coded, len, NULL,
                                               dec, w, h) != 0,
                      "v21 reserved old-field bit rejected");
            }
        }
        free(px);
        free(dec);
        free(coded);
    }

    /* Saturated chroma (chroma-lift extremes): pure-colour
     * blocks and full-range gradients at odd geometry. */
    {
        const uint32_t w = 127, h = 65;
        size_t raw = (size_t)w * h * 3;
        uint8_t *px = (uint8_t *)malloc(raw);
        uint8_t *prev = (uint8_t *)malloc(raw);
        uint8_t *dec = (uint8_t *)malloc(raw);
        size_t max_coded = zvx_codec21_max_size(w, h);
        uint8_t *coded = (uint8_t *)malloc(max_coded);
        size_t len = 0;
        uint32_t x, y;
        CHECK(px != NULL && prev != NULL && dec != NULL &&
                  coded != NULL,
              "v21 saturated setup");
        if (px != NULL && prev != NULL && dec != NULL &&
            coded != NULL) {
            for (y = 0; y < h; y++)
                for (x = 0; x < w; x++) {
                    size_t d = ((size_t)y * w + x) * 3;
                    if ((x / 16 + y / 16) % 2 == 0) {
                        px[d] = (uint8_t)(x * 255 / (w - 1));
                        px[d + 1] = (uint8_t)(y * 255 / (h - 1));
                        px[d + 2] =
                            (uint8_t)(255 - x * 255 / (w - 1));
                    } else {
                        px[d] = (x % 3 == 0) ? 255 : 0;
                        px[d + 1] = (x % 3 == 1) ? 255 : 0;
                        px[d + 2] = (x % 3 == 2) ? 255 : 0;
                    }
                }
            len = zvx_codec21_encode_frame(px, NULL, 1, w, h,
                                           coded, max_coded);
            CHECK(len > 0 &&
                      zvx_codec21_decode_frame(coded, len, NULL,
                                               dec, w, h) == 0 &&
                      memcmp(px, dec, raw) == 0,
                  "v21 saturated keyframe bit-exact");
            memcpy(prev, px, raw);
            for (y = 0; y < h; y++)
                for (x = 0; x < w; x++) {
                    size_t d = ((size_t)y * w + x) * 3;
                    px[d] = (uint8_t)(255 - prev[d]);
                    px[d + 1] = prev[d + 2];
                    px[d + 2] = prev[d + 1];
                }
            len = zvx_codec21_encode_frame(px, prev, 0, w, h,
                                           coded, max_coded);
            CHECK(len > 0 &&
                      zvx_codec21_decode_frame(coded, len, prev,
                                               dec, w, h) == 0 &&
                      memcmp(px, dec, raw) == 0,
                  "v21 saturated predicted bit-exact");
        }
        free(px);
        free(prev);
        free(dec);
        free(coded);
    }
}

/* Backward compatibility: v0.38/v0.39 (container v20)
 * frames decode through the public decoder. */
static void test_v20_backward_compat(void)
{
    const uint32_t w = 127, h = 65;
    size_t raw = (size_t)w * h * 3;
    uint8_t *px = (uint8_t *)malloc(raw);
    uint8_t *prev = (uint8_t *)malloc(raw);
    uint8_t *coded = (uint8_t *)malloc(zvx_codec20_max_size(w, h));
    uint16_t *dr = (uint16_t *)malloc(w * h * sizeof(uint16_t));
    uint16_t *dg = (uint16_t *)malloc(w * h * sizeof(uint16_t));
    uint16_t *db = (uint16_t *)malloc(w * h * sizeof(uint16_t));
    zvx_decoder *dec = zvx_decoder_create();
    zvx_frame frame;
    size_t len;
    int rc, ok;
    uint32_t x, y;
    CHECK(px != NULL && prev != NULL && coded != NULL &&
              dr != NULL && dg != NULL && db != NULL &&
              dec != NULL,
          "v20 backward compat setup");
    if (px == NULL || prev == NULL || coded == NULL ||
        dr == NULL || dg == NULL || db == NULL || dec == NULL)
        goto out;
    zvx_decoder_set_container_version(dec, 20);
    memset(&frame, 0, sizeof(frame));
    frame.width = w;
    frame.height = h;
    frame.planes[0] = dr;
    frame.planes[1] = dg;
    frame.planes[2] = db;
    frame.stride[0] = frame.stride[1] = frame.stride[2] = w;
    fill_v16_content(px, w, h, 1, 0);
    len = zvx_codec20_encode_frame(px, NULL, 1, w, h, coded,
                                   zvx_codec20_max_size(w, h));
    rc = len > 0 ? zvx_decode_frame(dec, coded, len, &frame)
                 : ZVX_ERR_CORRUPT;
    ok = rc == ZVX_OK;
    for (y = 0; ok && y < h; y++)
        for (x = 0; x < w; x++) {
            size_t d = (size_t)y * w + x;
            if (dr[d] != px[d * 3] || dg[d] != px[d * 3 + 1] ||
                db[d] != px[d * 3 + 2])
                ok = 0;
        }
    CHECK(ok, "v20 backward compat keyframe bit-exact");
    memcpy(prev, px, raw);
    fill_v16_content(px, w, h, 1, 1);
    len = zvx_codec20_encode_frame(px, prev, 0, w, h, coded,
                                   zvx_codec20_max_size(w, h));
    rc = len > 0 ? zvx_decode_frame(dec, coded, len, &frame)
                 : ZVX_ERR_CORRUPT;
    ok = rc == ZVX_OK;
    for (y = 0; ok && y < h; y++)
        for (x = 0; x < w; x++) {
            size_t d = (size_t)y * w + x;
            if (dr[d] != px[d * 3] || dg[d] != px[d * 3 + 1] ||
                db[d] != px[d * 3 + 2])
                ok = 0;
        }
    CHECK(ok, "v20 backward compat predicted bit-exact");
out:
    free(px);
    free(prev);
    free(coded);
    free(dr);
    free(dg);
    free(db);
    zvx_decoder_destroy(dec);
}

static void test_codec19_mode_edge(void)
{
    /* Predicted frames with many inter blocks pick the
     * coded mode section and round-trip bit-exact, at odd
     * and even geometries. */
    static const uint32_t geoms[3][2] = {
        { 127, 65 }, { 320, 240 }, { 321, 241 }
    };
    int gi;
    for (gi = 0; gi < 3; gi++) {
        const uint32_t w = geoms[gi][0], h = geoms[gi][1];
        size_t raw = (size_t)w * h * 3;
        uint8_t *px = (uint8_t *)malloc(raw);
        uint8_t *prev = (uint8_t *)malloc(raw);
        uint8_t *dec = (uint8_t *)malloc(raw);
        size_t max_coded = zvx_codec19_max_size(w, h);
        uint8_t *coded = (uint8_t *)malloc(max_coded);
        size_t len = 0;
        CHECK(px != NULL && prev != NULL && dec != NULL &&
                  coded != NULL,
              "v19 setup");
        if (px == NULL || prev == NULL || dec == NULL ||
            coded == NULL) {
            free(px); free(prev); free(dec); free(coded);
            continue;
        }
        fill_v16_content(px, w, h, 0, 0);
        len = zvx_codec19_encode_frame(px, NULL, 1, w, h,
                                       coded, max_coded);
        CHECK(len > 0 && (coded[8] & 0x10) == 0 &&
                  zvx_codec19_decode_frame(coded, len, NULL,
                                           dec, w, h) == 0 &&
                  memcmp(px, dec, raw) == 0,
              "v19 keyframe bit-exact, no mode section");
        memcpy(prev, px, raw);
        fill_v16_content(px, w, h, 0, 1);
        len = zvx_codec19_encode_frame(px, prev, 0, w, h,
                                       coded, max_coded);
        CHECK(len > 0 &&
                  zvx_codec19_decode_frame(coded, len, prev,
                                           dec, w, h) == 0 &&
                  memcmp(px, dec, raw) == 0,
              "v19 predicted bit-exact");
        if (w >= 320)
            CHECK(len > 0 && (coded[8] & 0x11) == 0x11,
                  "v19 predicted picks coded mode section");
        /* Corrupt coded-section cases: reserved flag bits,
         * coded bit without predicted, truncation. */
        if (len > 12 && (coded[8] & 0x10) != 0) {
            uint8_t saved = coded[8];
            coded[8] = (uint8_t)(saved | 0x80);
            CHECK(zvx_codec19_decode_frame(coded, len, prev,
                                           dec, w, h) != 0,
                  "v19 reserved flag bit 7 rejected");
            coded[8] = (uint8_t)(saved & ~0x01);
            CHECK(zvx_codec19_decode_frame(coded, len, prev,
                                           dec, w, h) != 0,
                  "v19 coded mode section without predicted "
                  "rejected");
            coded[8] = saved;
            CHECK(zvx_codec19_decode_frame(coded, 12, prev,
                                           dec, w, h) != 0,
                  "v19 truncated coded section rejected");
        }
        free(px); free(prev); free(dec); free(coded);
    }

    /* Static predicted frame (all intra decisions): the
     * coded section is a few bytes and round-trips. */
    {
        const uint32_t w = 320, h = 240;
        size_t raw = (size_t)w * h * 3;
        uint8_t *px = (uint8_t *)malloc(raw);
        uint8_t *dec = (uint8_t *)malloc(raw);
        size_t max_coded = zvx_codec19_max_size(w, h);
        uint8_t *coded = (uint8_t *)malloc(max_coded);
        size_t len = 0;
        CHECK(px != NULL && dec != NULL && coded != NULL,
              "v19 static setup");
        if (px != NULL && dec != NULL && coded != NULL) {
            fill_v16_content(px, w, h, 1, 0);
            len = zvx_codec19_encode_frame(px, px, 0, w, h,
                                           coded, max_coded);
            CHECK(len > 0 &&
                      zvx_codec19_decode_frame(coded, len, px,
                                               dec, w, h) == 0 &&
                      memcmp(px, dec, raw) == 0,
                  "v19 static predicted bit-exact");
        }
        free(px); free(dec); free(coded);
    }

    /* Ylift cross-channel with the v19 coefficient, both
     * entropy modes, plus edge replication at a geometry
     * with partial tiles. */
    {
        const uint32_t w = 513, h = 129;
        size_t raw = (size_t)w * h * 3;
        uint8_t *px = (uint8_t *)malloc(raw);
        uint8_t *prev = (uint8_t *)malloc(raw);
        uint8_t *dec = (uint8_t *)malloc(raw);
        size_t max_coded = zvx_codec19_max_size(w, h);
        uint8_t *coded = (uint8_t *)malloc(max_coded);
        size_t len = 0;
        int pattern;
        CHECK(px != NULL && prev != NULL && dec != NULL &&
                  coded != NULL,
              "v19 ylift setup");
        if (px != NULL && prev != NULL && dec != NULL &&
            coded != NULL) {
            setenv("ZVX_TPOLICY", "ylift", 1);
            for (pattern = 0; pattern < 2; pattern++) {
                fill_v16_content(px, w, h, pattern, 0);
                len = zvx_codec19_encode_frame(px, NULL, 1, w,
                                               h, coded,
                                               max_coded);
                CHECK(len > 0 &&
                          zvx_codec19_decode_frame(coded, len,
                                                   NULL, dec,
                                                   w, h) == 0 &&
                          memcmp(px, dec, raw) == 0,
                      pattern ? "v19 ylift new-mode keyframe "
                                "bit-exact"
                              : "v19 ylift old-mode keyframe "
                                "bit-exact");
                memcpy(prev, px, raw);
                fill_v16_content(px, w, h, pattern, 3);
                len = zvx_codec19_encode_frame(px, prev, 0, w,
                                               h, coded,
                                               max_coded);
                CHECK(len > 0 &&
                          zvx_codec19_decode_frame(coded, len,
                                                   prev, dec,
                                                   w, h) == 0 &&
                          memcmp(px, dec, raw) == 0,
                      pattern ? "v19 ylift new-mode predicted "
                                "bit-exact"
                              : "v19 ylift old-mode predicted "
                                "bit-exact");
            }
            unsetenv("ZVX_TPOLICY");
        }
        free(px); free(prev); free(dec); free(coded);
    }
}


/* Container v19 tile-edge variants: every forced variant
 * round-trips at a partial-tile geometry, the flag bits
 * carry the variant, and scheme-4 forcing combines with
 * an edge variant + predicted frame. */
static void test_codec19_edge_variants(void)
{
    const uint32_t w = 513, h = 129;
    size_t raw = (size_t)w * h * 3;
    uint8_t *px = (uint8_t *)malloc(raw);
    uint8_t *prev = (uint8_t *)malloc(raw);
    uint8_t *dec = (uint8_t *)malloc(raw);
    size_t max_coded = zvx_codec19_max_size(w, h);
    uint8_t *coded = (uint8_t *)malloc(max_coded);
    int v;
    CHECK(px != NULL && prev != NULL && dec != NULL &&
              coded != NULL,
          "v19 edge setup");
    if (px == NULL || prev == NULL || dec == NULL ||
        coded == NULL) {
        free(px); free(prev); free(dec); free(coded);
        return;
    }
    for (v = 0; v < 4; v++) {
        char val[2] = { (char)('0' + v), '\0' };
        size_t len;
        setenv("ZVX_EDGE_FORCE", val, 1);
        fill_v16_content(px, w, h, 1, 0);
        len = zvx_codec19_encode_frame(px, NULL, 1, w, h,
                                       coded, max_coded);
        CHECK(len > 0 && ((coded[8] >> 5) & 3) == v &&
                  zvx_codec19_decode_frame(coded, len, NULL,
                                           dec, w, h) == 0 &&
                  memcmp(px, dec, raw) == 0,
              "v19 forced edge variant keyframe bit-exact");
        memcpy(prev, px, raw);
        fill_v16_content(px, w, h, 1, 1);
        len = zvx_codec19_encode_frame(px, prev, 0, w, h,
                                       coded, max_coded);
        CHECK(len > 0 && ((coded[8] >> 5) & 3) == v &&
                  zvx_codec19_decode_frame(coded, len, prev,
                                           dec, w, h) == 0 &&
                  memcmp(px, dec, raw) == 0,
              "v19 forced edge variant predicted bit-exact");
    }
    /* Combined: forced schemes 4/4/4/2 + edge variant 3. */
    setenv("ZVX_EDGE_FORCE", "3", 1);
    setenv("ZVX_SCHEME", "4,4,4,2", 1);
    fill_v16_content(px, w, h, 1, 0);
    {
        size_t len = zvx_codec19_encode_frame(px, NULL, 1, w, h,
                                              coded, max_coded);
        unsigned field = len > 11
            ? (unsigned)coded[9] | ((unsigned)coded[10] << 8)
            : 0;
        CHECK(len > 11 && (coded[8] & 0x0c) == 0x0c &&
                  ((coded[8] >> 5) & 3) == 3 &&
                  (field & 7u) == 4u &&
                  ((field >> 3) & 7u) == 4u &&
                  ((field >> 6) & 7u) == 4u &&
                  ((field >> 9) & 3u) == 2u &&
                  zvx_codec19_decode_frame(coded, len, NULL,
                                           dec, w, h) == 0 &&
                  memcmp(px, dec, raw) == 0,
              "v19 scheme4 + edge3 combined bit-exact");
    }
    unsetenv("ZVX_SCHEME");
    unsetenv("ZVX_EDGE_FORCE");
    free(px); free(prev); free(dec); free(coded);
}

/* Backward compatibility: v0.34/v0.35 (container v18)
 * payloads still decode through the public decoder. */
/* Container v20 keyframe flip (v0.38, encoder-only):
 * see codec20.h point 6. */
static void test_codec20_flip(void)
{
    /* Keyframe flip: a predicted frame with (near-)all-intra
     * decisions (brightness jump: intra is cheap, inter
     * gains nothing) is coded as a keyframe (predicted bit
     * clear, decodes with no ref); a frame that motion
     * compensation explains (rolled texture) stays
     * predicted. */
    {
        const uint32_t w = 320, h = 240;
        size_t raw = (size_t)w * h * 3;
        uint8_t *px = (uint8_t *)malloc(raw);
        uint8_t *prev = (uint8_t *)malloc(raw);
        uint8_t *dec = (uint8_t *)malloc(raw);
        size_t max_coded = zvx_codec20_max_size(w, h);
        uint8_t *coded = (uint8_t *)malloc(max_coded);
        size_t len = 0;
        uint32_t x, y;
        CHECK(px != NULL && prev != NULL && dec != NULL &&
                  coded != NULL,
              "v20 keyframe-flip setup");
        if (px != NULL && prev != NULL && dec != NULL &&
            coded != NULL) {
            fill_v16_content(prev, w, h, 0, 0);
            fill_v16_content(px, w, h, 0, 40);
            len = zvx_codec20_encode_frame(px, prev, 0, w, h,
                                           coded, max_coded);
            CHECK(len > 9 && (coded[8] & 0x01) == 0,
                  "v20 all-intra predicted flips to keyframe");
            CHECK(len > 0 &&
                      zvx_codec20_decode_frame(coded, len, NULL,
                                               dec, w, h) == 0 &&
                      memcmp(px, dec, raw) == 0,
                  "v20 flipped keyframe bit-exact");
            fill_v16_content(prev, w, h, 1, 0);
            for (y = 0; y < h; y++)
                for (x = 0; x < w; x++)
                    memcpy(px + ((size_t)y * w + x) * 3,
                           prev + ((size_t)y * w +
                                   (x + w - 8) % w) * 3,
                           3);
            len = zvx_codec20_encode_frame(px, prev, 0, w, h,
                                           coded, max_coded);
            CHECK(len > 9 && (coded[8] & 0x01) != 0,
                  "v20 motion-compensated frame stays predicted");
            CHECK(len > 0 &&
                      zvx_codec20_decode_frame(coded, len, prev,
                                               dec, w, h) == 0 &&
                      memcmp(px, dec, raw) == 0,
                  "v20 predicted bit-exact");
        }
        free(px);
        free(prev);
        free(dec);
        free(coded);
    }
}

/* Backward compatibility: v0.36/v0.37 (container v19)
 * frames decode through the public decoder. */
static void test_v19_backward_compat(void)
{
    const uint32_t w = 127, h = 65;
    size_t raw = (size_t)w * h * 3;
    uint8_t *px = (uint8_t *)malloc(raw);
    uint8_t *prev = (uint8_t *)malloc(raw);
    uint8_t *coded = (uint8_t *)malloc(zvx_codec19_max_size(w, h));
    uint16_t *dr = (uint16_t *)malloc(w * h * sizeof(uint16_t));
    uint16_t *dg = (uint16_t *)malloc(w * h * sizeof(uint16_t));
    uint16_t *db = (uint16_t *)malloc(w * h * sizeof(uint16_t));
    zvx_decoder *dec = zvx_decoder_create();
    zvx_frame frame;
    size_t len;
    int rc, ok;
    uint32_t x, y;
    CHECK(px != NULL && prev != NULL && coded != NULL &&
              dr != NULL && dg != NULL && db != NULL &&
              dec != NULL,
          "v19 backward compat setup");
    if (px == NULL || prev == NULL || coded == NULL ||
        dr == NULL || dg == NULL || db == NULL || dec == NULL)
        goto out;
    zvx_decoder_set_container_version(dec, 19);
    memset(&frame, 0, sizeof(frame));
    frame.width = w;
    frame.height = h;
    frame.planes[0] = dr;
    frame.planes[1] = dg;
    frame.planes[2] = db;
    frame.stride[0] = frame.stride[1] = frame.stride[2] = w;
    fill_v16_content(px, w, h, 1, 0);
    len = zvx_codec19_encode_frame(px, NULL, 1, w, h, coded,
                                   zvx_codec19_max_size(w, h));
    rc = len > 0 ? zvx_decode_frame(dec, coded, len, &frame)
                 : ZVX_ERR_CORRUPT;
    ok = rc == ZVX_OK;
    for (y = 0; ok && y < h; y++)
        for (x = 0; x < w; x++) {
            size_t d = (size_t)y * w + x;
            if (dr[d] != px[d * 3] || dg[d] != px[d * 3 + 1] ||
                db[d] != px[d * 3 + 2])
                ok = 0;
        }
    CHECK(ok, "v19 backward compat keyframe bit-exact");
    memcpy(prev, px, raw);
    fill_v16_content(px, w, h, 1, 1);
    len = zvx_codec19_encode_frame(px, prev, 0, w, h, coded,
                                   zvx_codec19_max_size(w, h));
    rc = len > 0 ? zvx_decode_frame(dec, coded, len, &frame)
                 : ZVX_ERR_CORRUPT;
    ok = rc == ZVX_OK;
    for (y = 0; ok && y < h; y++)
        for (x = 0; x < w; x++) {
            size_t d = (size_t)y * w + x;
            if (dr[d] != px[d * 3] || dg[d] != px[d * 3 + 1] ||
                db[d] != px[d * 3 + 2])
                ok = 0;
        }
    CHECK(ok, "v19 backward compat predicted bit-exact");
out:
    free(px);
    free(prev);
    free(coded);
    free(dr);
    free(dg);
    free(db);
    zvx_decoder_destroy(dec);
}
static void test_v18_backward_compat(void)
{
    const uint32_t w = 127, h = 65;
    size_t n = (size_t)w * h, raw = n * 3;
    uint16_t *r, *g, *b, *dr, *dg, *db;
    uint8_t *packed, *prev, *coded;
    size_t max_coded = zvx_codec18_max_size(w, h);
    zvx_decoder *dec;
    zvx_frame frame;
    size_t len;
    int rc;

    r = (uint16_t *)malloc(n * sizeof(uint16_t));
    g = (uint16_t *)malloc(n * sizeof(uint16_t));
    b = (uint16_t *)malloc(n * sizeof(uint16_t));
    dr = (uint16_t *)malloc(n * sizeof(uint16_t));
    dg = (uint16_t *)malloc(n * sizeof(uint16_t));
    db = (uint16_t *)malloc(n * sizeof(uint16_t));
    packed = (uint8_t *)malloc(raw);
    prev = (uint8_t *)malloc(raw);
    coded = (uint8_t *)malloc(max_coded);
    dec = zvx_decoder_create();
    CHECK(r != NULL && g != NULL && b != NULL && dr != NULL &&
              dg != NULL && db != NULL && packed != NULL &&
              prev != NULL && coded != NULL && dec != NULL,
          "v18 backward compat setup");
    if (r == NULL || g == NULL || b == NULL || dr == NULL ||
        dg == NULL || db == NULL || packed == NULL ||
        prev == NULL || coded == NULL || dec == NULL)
        goto out;
    zvx_decoder_set_container_version(dec, 18);
    memset(&frame, 0, sizeof(frame));
    frame.width = w;
    frame.height = h;
    frame.planes[0] = dr;
    frame.planes[1] = dg;
    frame.planes[2] = db;
    frame.stride[0] = frame.stride[1] = frame.stride[2] = w;

    fill_v16_content(packed, w, h, 1, 0);
    len = zvx_codec18_encode_frame(packed, NULL, 1, w, h, coded,
                                   max_coded);
    rc = len > 0 ? zvx_decode_frame(dec, coded, len, &frame)
                 : ZVX_ERR_CORRUPT;
    CHECK(rc == ZVX_OK, "v18 backward compat keyframe decodes");
    {
        uint32_t x, y;
        int ok = rc == ZVX_OK;
        for (y = 0; ok && y < h; y++)
            for (x = 0; x < w; x++) {
                size_t d = (size_t)y * w + x;
                if (dr[d] != packed[d * 3] ||
                    dg[d] != packed[d * 3 + 1] ||
                    db[d] != packed[d * 3 + 2])
                    ok = 0;
            }
        CHECK(ok, "v18 backward compat keyframe bit-exact");
    }
    memcpy(prev, packed, raw);
    fill_v16_content(packed, w, h, 1, 1);
    len = zvx_codec18_encode_frame(packed, prev, 0, w, h, coded,
                                   max_coded);
    rc = len > 0 ? zvx_decode_frame(dec, coded, len, &frame)
                 : ZVX_ERR_CORRUPT;
    {
        uint32_t x, y;
        int ok = rc == ZVX_OK;
        for (y = 0; ok && y < h; y++)
            for (x = 0; x < w; x++) {
                size_t d = (size_t)y * w + x;
                if (dr[d] != packed[d * 3] ||
                    dg[d] != packed[d * 3 + 1] ||
                    db[d] != packed[d * 3 + 2])
                    ok = 0;
            }
        CHECK(ok, "v18 backward compat predicted bit-exact");
    }
out:
    free(r);
    free(g);
    free(b);
    free(dr);
    free(dg);
    free(db);
    free(packed);
    free(prev);
    free(coded);
    zvx_decoder_destroy(dec);
}

/* Backward compatibility: v0.31-v0.33 (container v17)
 * payloads still decode through the public decoder. */
static void test_v17_backward_compat(void)
{
    const uint32_t w = 127, h = 65;
    size_t n = (size_t)w * h, raw = n * 3;
    uint16_t *r, *g, *b, *dr, *dg, *db;
    uint8_t *packed, *prev, *coded;
    size_t max_coded = zvx_codec17_max_size(w, h);
    zvx_decoder *dec;
    int f, ok = 1;

    r = (uint16_t *)malloc(n * sizeof(uint16_t));
    g = (uint16_t *)malloc(n * sizeof(uint16_t));
    b = (uint16_t *)malloc(n * sizeof(uint16_t));
    dr = (uint16_t *)malloc(n * sizeof(uint16_t));
    dg = (uint16_t *)malloc(n * sizeof(uint16_t));
    db = (uint16_t *)malloc(n * sizeof(uint16_t));
    packed = (uint8_t *)malloc(raw);
    prev = (uint8_t *)malloc(raw);
    coded = (uint8_t *)malloc(max_coded);
    dec = zvx_decoder_create();
    CHECK(r != NULL && g != NULL && b != NULL && dr != NULL &&
              dg != NULL && db != NULL && packed != NULL &&
              prev != NULL && coded != NULL && dec != NULL,
          "v17 compat setup");
    if (r == NULL || g == NULL || b == NULL || dr == NULL ||
        dg == NULL || db == NULL || packed == NULL || prev == NULL ||
        coded == NULL || dec == NULL) {
        ok = 0;
    } else {
        zvx_decoder_set_container_version(dec, 17);
        for (f = 0; f < 3 && ok; f++) {
            zvx_frame frame;
            size_t len;
            fill_v16_content(packed, w, h, 1, f);
            len = zvx_codec17_encode_frame(
                packed, f == 0 ? NULL : prev, f == 0, w, h, coded,
                max_coded);
            memset(&frame, 0, sizeof(frame));
            frame.width = w;
            frame.height = h;
            frame.planes[0] = dr;
            frame.planes[1] = dg;
            frame.planes[2] = db;
            frame.stride[0] = frame.stride[1] = frame.stride[2] = w;
            if (len == 0 ||
                zvx_decode_frame(dec, coded, len, &frame) != ZVX_OK)
                ok = 0;
            else {
                size_t i;
                for (i = 0; i < n && ok; i++)
                    if (dr[i] != packed[i * 3] ||
                        dg[i] != packed[i * 3 + 1] ||
                        db[i] != packed[i * 3 + 2])
                        ok = 0;
            }
            memcpy(prev, packed, raw);
        }
    }
    CHECK(ok, "v17 payloads decode bit-exact via public decoder");
    zvx_decoder_destroy(dec);
    free(r);
    free(g);
    free(b);
    free(dr);
    free(dg);
    free(db);
    free(packed);
    free(prev);
    free(coded);
}

/* Backward compatibility: v0.26/v0.27 (container v13) payloads
 * still decode through the public decoder. */
static void test_v13_backward_compat(void)
{
    const uint32_t w = 64, h = 48;
    size_t n = (size_t)w * h, raw = n * 3;
    uint16_t *r, *g, *b, *dr, *dg, *db;
    uint8_t *packed, *prev, *coded;
    size_t max_coded = zvx_codec13_max_size(w, h);
    zvx_decoder *dec;
    int f, ok = 1;

    r = (uint16_t *)malloc(n * sizeof(uint16_t));
    g = (uint16_t *)malloc(n * sizeof(uint16_t));
    b = (uint16_t *)malloc(n * sizeof(uint16_t));
    dr = (uint16_t *)malloc(n * sizeof(uint16_t));
    dg = (uint16_t *)malloc(n * sizeof(uint16_t));
    db = (uint16_t *)malloc(n * sizeof(uint16_t));
    packed = (uint8_t *)malloc(raw);
    prev = (uint8_t *)malloc(raw);
    coded = (uint8_t *)malloc(max_coded);
    dec = zvx_decoder_create();
    CHECK(r != NULL && g != NULL && b != NULL && dr != NULL &&
              dg != NULL && db != NULL && packed != NULL &&
              prev != NULL && coded != NULL && dec != NULL,
          "v13 compat setup");
    if (r == NULL || g == NULL || b == NULL || dr == NULL ||
        dg == NULL || db == NULL || packed == NULL || prev == NULL ||
        coded == NULL || dec == NULL) {
        ok = 0;
    } else {
        zvx_decoder_set_container_version(dec, 13);
        for (f = 0; f < 4 && ok; f++) {
            zvx_frame frame;
            size_t len;
            fill_moving(r, g, b, w, h, f);
            pack_rgb8(r, g, b, packed, n);
            len = zvx_codec13_encode_frame(
                packed, f == 0 ? NULL : prev, f == 0, w, h, coded,
                max_coded);
            memset(&frame, 0, sizeof(frame));
            frame.width = w;
            frame.height = h;
            frame.planes[0] = dr;
            frame.planes[1] = dg;
            frame.planes[2] = db;
            frame.stride[0] = frame.stride[1] = frame.stride[2] = w;
            if (len == 0 ||
                zvx_decode_frame(dec, coded, len, &frame) != ZVX_OK ||
                memcmp(r, dr, n * sizeof(uint16_t)) != 0 ||
                memcmp(g, dg, n * sizeof(uint16_t)) != 0 ||
                memcmp(b, db, n * sizeof(uint16_t)) != 0)
                ok = 0;
            memcpy(prev, packed, raw);
        }
    }
    CHECK(ok, "v13 payloads decode bit-exact via public decoder");
    zvx_decoder_destroy(dec);
    free(r);
    free(g);
    free(b);
    free(dr);
    free(dg);
    free(db);
    free(packed);
    free(prev);
    free(coded);
}

/* Backward compatibility: v0.19-v0.25 (container v12) payloads
 * still decode through the public decoder. */
static void test_v12_backward_compat(void)
{
    const uint32_t w = 64, h = 48;
    size_t n = (size_t)w * h, raw = n * 3;
    uint16_t *r, *g, *b, *dr, *dg, *db;
    uint8_t *packed, *prev, *coded;
    size_t max_coded = zvx_codec12_max_size(w, h);
    zvx_decoder *dec;
    int f, ok = 1;

    r = (uint16_t *)malloc(n * sizeof(uint16_t));
    g = (uint16_t *)malloc(n * sizeof(uint16_t));
    b = (uint16_t *)malloc(n * sizeof(uint16_t));
    dr = (uint16_t *)malloc(n * sizeof(uint16_t));
    dg = (uint16_t *)malloc(n * sizeof(uint16_t));
    db = (uint16_t *)malloc(n * sizeof(uint16_t));
    packed = (uint8_t *)malloc(raw);
    prev = (uint8_t *)malloc(raw);
    coded = (uint8_t *)malloc(max_coded);
    dec = zvx_decoder_create();
    CHECK(r != NULL && g != NULL && b != NULL && dr != NULL &&
              dg != NULL && db != NULL && packed != NULL &&
              prev != NULL && coded != NULL && dec != NULL,
          "v12 compat setup");
    if (r == NULL || g == NULL || b == NULL || dr == NULL ||
        dg == NULL || db == NULL || packed == NULL || prev == NULL ||
        coded == NULL || dec == NULL) {
        ok = 0;
    } else {
        zvx_decoder_set_container_version(dec, 12);
        for (f = 0; f < 4 && ok; f++) {
            zvx_frame frame;
            size_t len;
            fill_moving(r, g, b, w, h, f);
            pack_rgb8(r, g, b, packed, n);
            len = zvx_codec12_encode_frame(
                packed, f == 0 ? NULL : prev, f == 0, w, h, coded,
                max_coded);
            memset(&frame, 0, sizeof(frame));
            frame.width = w;
            frame.height = h;
            frame.planes[0] = dr;
            frame.planes[1] = dg;
            frame.planes[2] = db;
            frame.stride[0] = frame.stride[1] = frame.stride[2] = w;
            if (len == 0 ||
                zvx_decode_frame(dec, coded, len, &frame) != ZVX_OK ||
                memcmp(r, dr, n * sizeof(uint16_t)) != 0 ||
                memcmp(g, dg, n * sizeof(uint16_t)) != 0 ||
                memcmp(b, db, n * sizeof(uint16_t)) != 0)
                ok = 0;
            memcpy(prev, packed, raw);
        }
    }
    CHECK(ok, "v12 payloads decode bit-exact via public decoder");
    zvx_decoder_destroy(dec);
    free(r);
    free(g);
    free(b);
    free(dr);
    free(dg);
    free(db);
    free(packed);
    free(prev);
    free(coded);
}

/* Backward compatibility: v0.18 (container v11) payloads still
 * decode through the public decoder. */
static void test_v11_backward_compat(void)
{
    const uint32_t w = 64, h = 48;
    size_t n = (size_t)w * h, raw = n * 3;
    uint16_t *r, *g, *b, *dr, *dg, *db;
    uint8_t *packed, *prev, *coded;
    size_t max_coded = zvx_codec11_max_size(w, h);
    zvx_decoder *dec;
    int f, ok = 1;

    r = (uint16_t *)malloc(n * sizeof(uint16_t));
    g = (uint16_t *)malloc(n * sizeof(uint16_t));
    b = (uint16_t *)malloc(n * sizeof(uint16_t));
    dr = (uint16_t *)malloc(n * sizeof(uint16_t));
    dg = (uint16_t *)malloc(n * sizeof(uint16_t));
    db = (uint16_t *)malloc(n * sizeof(uint16_t));
    packed = (uint8_t *)malloc(raw);
    prev = (uint8_t *)malloc(raw);
    coded = (uint8_t *)malloc(max_coded);
    dec = zvx_decoder_create();
    CHECK(r != NULL && g != NULL && b != NULL && dr != NULL &&
              dg != NULL && db != NULL && packed != NULL &&
              prev != NULL && coded != NULL && dec != NULL,
          "v11 compat setup");
    if (r == NULL || g == NULL || b == NULL || dr == NULL ||
        dg == NULL || db == NULL || packed == NULL || prev == NULL ||
        coded == NULL || dec == NULL) {
        ok = 0;
    } else {
        zvx_decoder_set_container_version(dec, 11);
        for (f = 0; f < 4 && ok; f++) {
            zvx_frame frame;
            size_t len;
            fill_moving(r, g, b, w, h, f);
            pack_rgb8(r, g, b, packed, n);
            len = zvx_codec11_encode_frame(
                packed, f == 0 ? NULL : prev, f == 0, w, h, coded,
                max_coded);
            memset(&frame, 0, sizeof(frame));
            frame.width = w;
            frame.height = h;
            frame.planes[0] = dr;
            frame.planes[1] = dg;
            frame.planes[2] = db;
            frame.stride[0] = frame.stride[1] = frame.stride[2] = w;
            if (len == 0 ||
                zvx_decode_frame(dec, coded, len, &frame) != ZVX_OK ||
                memcmp(r, dr, n * sizeof(uint16_t)) != 0 ||
                memcmp(g, dg, n * sizeof(uint16_t)) != 0 ||
                memcmp(b, db, n * sizeof(uint16_t)) != 0)
                ok = 0;
            memcpy(prev, packed, raw);
        }
    }
    CHECK(ok, "v11 payloads decode bit-exact via public decoder");
    zvx_decoder_destroy(dec);
    free(r);
    free(g);
    free(b);
    free(dr);
    free(dg);
    free(db);
    free(packed);
    free(prev);
    free(coded);
}

/* Backward compatibility: v0.16/v0.17 (container v10) payloads
 * still decode through the public decoder. */
static void test_v10_backward_compat(void)
{
    const uint32_t w = 64, h = 48;
    size_t n = (size_t)w * h, raw = n * 3;
    uint16_t *r, *g, *b, *dr, *dg, *db;
    uint8_t *packed, *prev, *coded;
    size_t max_coded = zvx_codec10_max_size(w, h);
    zvx_decoder *dec;
    int f, ok = 1;

    r = (uint16_t *)malloc(n * sizeof(uint16_t));
    g = (uint16_t *)malloc(n * sizeof(uint16_t));
    b = (uint16_t *)malloc(n * sizeof(uint16_t));
    dr = (uint16_t *)malloc(n * sizeof(uint16_t));
    dg = (uint16_t *)malloc(n * sizeof(uint16_t));
    db = (uint16_t *)malloc(n * sizeof(uint16_t));
    packed = (uint8_t *)malloc(raw);
    prev = (uint8_t *)malloc(raw);
    coded = (uint8_t *)malloc(max_coded);
    dec = zvx_decoder_create();
    CHECK(r != NULL && g != NULL && b != NULL && dr != NULL &&
              dg != NULL && db != NULL && packed != NULL &&
              prev != NULL && coded != NULL && dec != NULL,
          "v10 compat setup");
    if (r == NULL || g == NULL || b == NULL || dr == NULL ||
        dg == NULL || db == NULL || packed == NULL || prev == NULL ||
        coded == NULL || dec == NULL) {
        ok = 0;
    } else {
        zvx_decoder_set_container_version(dec, 10);
        for (f = 0; f < 4 && ok; f++) {
            zvx_frame frame;
            size_t len;
            fill_moving(r, g, b, w, h, f);
            pack_rgb8(r, g, b, packed, n);
            len = zvx_codec10_encode_frame(
                packed, f == 0 ? NULL : prev, f == 0, w, h, coded,
                max_coded);
            memset(&frame, 0, sizeof(frame));
            frame.width = w;
            frame.height = h;
            frame.planes[0] = dr;
            frame.planes[1] = dg;
            frame.planes[2] = db;
            frame.stride[0] = frame.stride[1] = frame.stride[2] = w;
            if (len == 0 ||
                zvx_decode_frame(dec, coded, len, &frame) != ZVX_OK ||
                memcmp(r, dr, n * sizeof(uint16_t)) != 0 ||
                memcmp(g, dg, n * sizeof(uint16_t)) != 0 ||
                memcmp(b, db, n * sizeof(uint16_t)) != 0)
                ok = 0;
            memcpy(prev, packed, raw);
        }
    }
    CHECK(ok, "v10 payloads decode bit-exact via public decoder");
    zvx_decoder_destroy(dec);
    free(r);
    free(g);
    free(b);
    free(dr);
    free(dg);
    free(db);
    free(packed);
    free(prev);
    free(coded);
}

/* Backward compatibility: v0.15 (container v9) payloads still
 * decode through the public decoder. */
static void test_v9_backward_compat(void)
{
    const uint32_t w = 64, h = 48;
    size_t n = (size_t)w * h, raw = n * 3;
    uint16_t *r, *g, *b, *dr, *dg, *db;
    uint8_t *packed, *prev, *coded;
    size_t max_coded = zvx_codec9_max_size(w, h);
    zvx_decoder *dec;
    int f, ok = 1;

    r = (uint16_t *)malloc(n * sizeof(uint16_t));
    g = (uint16_t *)malloc(n * sizeof(uint16_t));
    b = (uint16_t *)malloc(n * sizeof(uint16_t));
    dr = (uint16_t *)malloc(n * sizeof(uint16_t));
    dg = (uint16_t *)malloc(n * sizeof(uint16_t));
    db = (uint16_t *)malloc(n * sizeof(uint16_t));
    packed = (uint8_t *)malloc(raw);
    prev = (uint8_t *)malloc(raw);
    coded = (uint8_t *)malloc(max_coded);
    dec = zvx_decoder_create();
    CHECK(r != NULL && g != NULL && b != NULL && dr != NULL &&
              dg != NULL && db != NULL && packed != NULL &&
              prev != NULL && coded != NULL && dec != NULL,
          "v9 compat setup");
    if (r == NULL || g == NULL || b == NULL || dr == NULL ||
        dg == NULL || db == NULL || packed == NULL || prev == NULL ||
        coded == NULL || dec == NULL) {
        ok = 0;
    } else {
        zvx_decoder_set_container_version(dec, 9);
        for (f = 0; f < 4 && ok; f++) {
            zvx_frame frame;
            size_t len;
            fill_moving(r, g, b, w, h, f);
            pack_rgb8(r, g, b, packed, n);
            len = zvx_codec9_encode_frame(
                packed, f == 0 ? NULL : prev, f == 0, w, h, coded,
                max_coded);
            memset(&frame, 0, sizeof(frame));
            frame.width = w;
            frame.height = h;
            frame.planes[0] = dr;
            frame.planes[1] = dg;
            frame.planes[2] = db;
            frame.stride[0] = frame.stride[1] = frame.stride[2] = w;
            if (len == 0 ||
                zvx_decode_frame(dec, coded, len, &frame) != ZVX_OK ||
                memcmp(r, dr, n * sizeof(uint16_t)) != 0 ||
                memcmp(g, dg, n * sizeof(uint16_t)) != 0 ||
                memcmp(b, db, n * sizeof(uint16_t)) != 0)
                ok = 0;
            memcpy(prev, packed, raw);
        }
    }
    CHECK(ok, "v9 payloads decode bit-exact via public decoder");
    zvx_decoder_destroy(dec);
    free(r);
    free(g);
    free(b);
    free(dr);
    free(dg);
    free(db);
    free(packed);
    free(prev);
    free(coded);
}

/* Backward compatibility: v0.13/v0.14 (container v8) payloads
 * still decode through the public decoder. */
static void test_v8_backward_compat(void)
{
    const uint32_t w = 64, h = 48;
    size_t n = (size_t)w * h, raw = n * 3;
    uint16_t *r, *g, *b, *dr, *dg, *db;
    uint8_t *packed, *prev, *coded;
    size_t max_coded = zvx_codec8_max_size(w, h);
    zvx_decoder *dec;
    int f, ok = 1;

    r = (uint16_t *)malloc(n * sizeof(uint16_t));
    g = (uint16_t *)malloc(n * sizeof(uint16_t));
    b = (uint16_t *)malloc(n * sizeof(uint16_t));
    dr = (uint16_t *)malloc(n * sizeof(uint16_t));
    dg = (uint16_t *)malloc(n * sizeof(uint16_t));
    db = (uint16_t *)malloc(n * sizeof(uint16_t));
    packed = (uint8_t *)malloc(raw);
    prev = (uint8_t *)malloc(raw);
    coded = (uint8_t *)malloc(max_coded);
    dec = zvx_decoder_create();
    CHECK(r != NULL && g != NULL && b != NULL && dr != NULL &&
              dg != NULL && db != NULL && packed != NULL &&
              prev != NULL && coded != NULL && dec != NULL,
          "v8 compat setup");
    if (r == NULL || g == NULL || b == NULL || dr == NULL ||
        dg == NULL || db == NULL || packed == NULL || prev == NULL ||
        coded == NULL || dec == NULL) {
        ok = 0;
    } else {
        zvx_decoder_set_container_version(dec, 8);
        for (f = 0; f < 4 && ok; f++) {
            zvx_frame frame;
            size_t len;
            fill_moving(r, g, b, w, h, f);
            pack_rgb8(r, g, b, packed, n);
            len = zvx_codec8_encode_frame(
                packed, f == 0 ? NULL : prev, f == 0, w, h, coded,
                max_coded);
            memset(&frame, 0, sizeof(frame));
            frame.width = w;
            frame.height = h;
            frame.planes[0] = dr;
            frame.planes[1] = dg;
            frame.planes[2] = db;
            frame.stride[0] = frame.stride[1] = frame.stride[2] = w;
            if (len == 0 ||
                zvx_decode_frame(dec, coded, len, &frame) != ZVX_OK ||
                memcmp(r, dr, n * sizeof(uint16_t)) != 0 ||
                memcmp(g, dg, n * sizeof(uint16_t)) != 0 ||
                memcmp(b, db, n * sizeof(uint16_t)) != 0)
                ok = 0;
            memcpy(prev, packed, raw);
        }
    }
    CHECK(ok, "v8 payloads decode bit-exact via public decoder");
    zvx_decoder_destroy(dec);
    free(r);
    free(g);
    free(b);
    free(dr);
    free(dg);
    free(db);
    free(packed);
    free(prev);
    free(coded);
}

/* Backward compatibility: v0.10 (container v5) payloads still
 * decode through the public decoder. */
static void test_v5_backward_compat(void)
{
    const uint32_t w = 64, h = 48;
    size_t n = (size_t)w * h, raw = n * 3;
    uint16_t *r, *g, *b, *dr, *dg, *db;
    uint8_t *packed, *prev, *coded;
    size_t max_coded = zvx_codec5_max_size(w, h);
    zvx_decoder *dec;
    int f, ok = 1;

    r = (uint16_t *)malloc(n * sizeof(uint16_t));
    g = (uint16_t *)malloc(n * sizeof(uint16_t));
    b = (uint16_t *)malloc(n * sizeof(uint16_t));
    dr = (uint16_t *)malloc(n * sizeof(uint16_t));
    dg = (uint16_t *)malloc(n * sizeof(uint16_t));
    db = (uint16_t *)malloc(n * sizeof(uint16_t));
    packed = (uint8_t *)malloc(raw);
    prev = (uint8_t *)malloc(raw);
    coded = (uint8_t *)malloc(max_coded);
    dec = zvx_decoder_create();
    CHECK(r != NULL && g != NULL && b != NULL && dr != NULL &&
              dg != NULL && db != NULL && packed != NULL &&
              prev != NULL && coded != NULL && dec != NULL,
          "v5 compat setup");
    if (r == NULL || g == NULL || b == NULL || dr == NULL ||
        dg == NULL || db == NULL || packed == NULL || prev == NULL ||
        coded == NULL || dec == NULL) {
        ok = 0;
    } else {
        zvx_decoder_set_container_version(dec, 5);
        for (f = 0; f < 4 && ok; f++) {
            zvx_frame frame;
            size_t len;
            fill_moving(r, g, b, w, h, f);
            pack_rgb8(r, g, b, packed, n);
            len = zvx_codec5_encode_frame(
                packed, f == 0 ? NULL : prev, f == 0, w, h, coded,
                max_coded);
            memset(&frame, 0, sizeof(frame));
            frame.width = w;
            frame.height = h;
            frame.planes[0] = dr;
            frame.planes[1] = dg;
            frame.planes[2] = db;
            frame.stride[0] = frame.stride[1] = frame.stride[2] = w;
            if (len == 0 ||
                zvx_decode_frame(dec, coded, len, &frame) != ZVX_OK ||
                memcmp(r, dr, n * sizeof(uint16_t)) != 0 ||
                memcmp(g, dg, n * sizeof(uint16_t)) != 0 ||
                memcmp(b, db, n * sizeof(uint16_t)) != 0)
                ok = 0;
            memcpy(prev, packed, raw);
        }
    }
    CHECK(ok, "v5 payloads decode bit-exact via public decoder");
    zvx_decoder_destroy(dec);
    free(r);
    free(g);
    free(b);
    free(dr);
    free(dg);
    free(db);
    free(packed);
    free(prev);
    free(coded);
}

/* Backward compatibility: v0.11 (container v6) payloads still
 * decode through the public decoder. */
static void test_v6_backward_compat(void)
{
    const uint32_t w = 64, h = 48;
    size_t n = (size_t)w * h, raw = n * 3;
    uint16_t *r, *g, *b, *dr, *dg, *db;
    uint8_t *packed, *prev, *coded;
    size_t max_coded = zvx_codec6_max_size(w, h);
    zvx_decoder *dec;
    int f, ok = 1;

    r = (uint16_t *)malloc(n * sizeof(uint16_t));
    g = (uint16_t *)malloc(n * sizeof(uint16_t));
    b = (uint16_t *)malloc(n * sizeof(uint16_t));
    dr = (uint16_t *)malloc(n * sizeof(uint16_t));
    dg = (uint16_t *)malloc(n * sizeof(uint16_t));
    db = (uint16_t *)malloc(n * sizeof(uint16_t));
    packed = (uint8_t *)malloc(raw);
    prev = (uint8_t *)malloc(raw);
    coded = (uint8_t *)malloc(max_coded);
    dec = zvx_decoder_create();
    CHECK(r != NULL && g != NULL && b != NULL && dr != NULL &&
              dg != NULL && db != NULL && packed != NULL &&
              prev != NULL && coded != NULL && dec != NULL,
          "v6 compat setup");
    if (r == NULL || g == NULL || b == NULL || dr == NULL ||
        dg == NULL || db == NULL || packed == NULL || prev == NULL ||
        coded == NULL || dec == NULL) {
        ok = 0;
    } else {
        zvx_decoder_set_container_version(dec, 6);
        for (f = 0; f < 4 && ok; f++) {
            zvx_frame frame;
            size_t len;
            fill_moving(r, g, b, w, h, f);
            pack_rgb8(r, g, b, packed, n);
            len = zvx_codec6_encode_frame(
                packed, f == 0 ? NULL : prev, f == 0, w, h, coded,
                max_coded);
            memset(&frame, 0, sizeof(frame));
            frame.width = w;
            frame.height = h;
            frame.planes[0] = dr;
            frame.planes[1] = dg;
            frame.planes[2] = db;
            frame.stride[0] = frame.stride[1] = frame.stride[2] = w;
            if (len == 0 ||
                zvx_decode_frame(dec, coded, len, &frame) != ZVX_OK ||
                memcmp(r, dr, n * sizeof(uint16_t)) != 0 ||
                memcmp(g, dg, n * sizeof(uint16_t)) != 0 ||
                memcmp(b, db, n * sizeof(uint16_t)) != 0)
                ok = 0;
            memcpy(prev, packed, raw);
        }
    }
    CHECK(ok, "v6 payloads decode bit-exact via public decoder");
    zvx_decoder_destroy(dec);
    free(r);
    free(g);
    free(b);
    free(dr);
    free(dg);
    free(db);
    free(packed);
    free(prev);
    free(coded);
}

/* Backward compatibility: v0.12 (container v7) payloads still
 * decode through the public decoder. */
static void test_v7_backward_compat(void)
{
    const uint32_t w = 64, h = 48;
    size_t n = (size_t)w * h, raw = n * 3;
    uint16_t *r, *g, *b, *dr, *dg, *db;
    uint8_t *packed, *prev, *coded;
    size_t max_coded = zvx_codec7_max_size(w, h);
    zvx_decoder *dec;
    int f, ok = 1;

    r = (uint16_t *)malloc(n * sizeof(uint16_t));
    g = (uint16_t *)malloc(n * sizeof(uint16_t));
    b = (uint16_t *)malloc(n * sizeof(uint16_t));
    dr = (uint16_t *)malloc(n * sizeof(uint16_t));
    dg = (uint16_t *)malloc(n * sizeof(uint16_t));
    db = (uint16_t *)malloc(n * sizeof(uint16_t));
    packed = (uint8_t *)malloc(raw);
    prev = (uint8_t *)malloc(raw);
    coded = (uint8_t *)malloc(max_coded);
    dec = zvx_decoder_create();
    CHECK(r != NULL && g != NULL && b != NULL && dr != NULL &&
              dg != NULL && db != NULL && packed != NULL &&
              prev != NULL && coded != NULL && dec != NULL,
          "v7 compat setup");
    if (r == NULL || g == NULL || b == NULL || dr == NULL ||
        dg == NULL || db == NULL || packed == NULL || prev == NULL ||
        coded == NULL || dec == NULL) {
        ok = 0;
    } else {
        zvx_decoder_set_container_version(dec, 7);
        for (f = 0; f < 4 && ok; f++) {
            zvx_frame frame;
            size_t len;
            fill_moving(r, g, b, w, h, f);
            pack_rgb8(r, g, b, packed, n);
            len = zvx_codec7_encode_frame(
                packed, f == 0 ? NULL : prev, f == 0, w, h, coded,
                max_coded);
            memset(&frame, 0, sizeof(frame));
            frame.width = w;
            frame.height = h;
            frame.planes[0] = dr;
            frame.planes[1] = dg;
            frame.planes[2] = db;
            frame.stride[0] = frame.stride[1] = frame.stride[2] = w;
            if (len == 0 ||
                zvx_decode_frame(dec, coded, len, &frame) != ZVX_OK ||
                memcmp(r, dr, n * sizeof(uint16_t)) != 0 ||
                memcmp(g, dg, n * sizeof(uint16_t)) != 0 ||
                memcmp(b, db, n * sizeof(uint16_t)) != 0)
                ok = 0;
            memcpy(prev, packed, raw);
        }
    }
    CHECK(ok, "v7 payloads decode bit-exact via public decoder");
    zvx_decoder_destroy(dec);
    free(r);
    free(g);
    free(b);
    free(dr);
    free(dg);
    free(db);
    free(packed);
    free(prev);
    free(coded);
}

/* Container round-trip: a 10-bit file is written as version 3, an
 * 8-bit file as version 23; both read back and decode. */
static void test_container_io(void)
{
    const uint32_t w = 64, h = 48;
    size_t n = (size_t)w * h;
    uint16_t *r, *g, *b, *dr, *dg, *db;
    zvx_video_info vi, vi2;
    zvx_encoder *enc;
    zvx_decoder *dec;
    uint8_t *coded;
    size_t max_coded, out_len = 0;
    FILE *f;
    int has_audio, version, rc;
    uint8_t type;
    uint32_t frame_no;
    uint8_t *payload = NULL;
    size_t payload_len = 0;
    zvx_frame frame;

    r = (uint16_t *)malloc(n * sizeof(uint16_t));
    g = (uint16_t *)malloc(n * sizeof(uint16_t));
    b = (uint16_t *)malloc(n * sizeof(uint16_t));
    dr = (uint16_t *)malloc(n * sizeof(uint16_t));
    dg = (uint16_t *)malloc(n * sizeof(uint16_t));
    db = (uint16_t *)malloc(n * sizeof(uint16_t));
    CHECK(r != NULL && g != NULL && b != NULL && dr != NULL &&
              dg != NULL && db != NULL,
          "container io setup");
    if (r == NULL || g == NULL || b == NULL || dr == NULL ||
        dg == NULL || db == NULL) {
        free(r);
        free(g);
        free(b);
        free(dr);
        free(dg);
        free(db);
        return;
    }

    /* 10-bit -> container v3. */
    memset(&vi, 0, sizeof(vi));
    vi.width = w;
    vi.height = h;
    vi.fps_num = 30;
    vi.fps_den = 1;
    vi.color = ZVX_COLOR_RGB;
    vi.bit_depth = 10;
    vi.transfer = ZVX_TRANSFER_SDR;
    enc = zvx_encoder_create(&vi, NULL);
    max_coded = zvx_encode_frame_max_size(&vi);
    coded = (uint8_t *)malloc(max_coded);
    fill_gradient_depth(r, g, b, w, h, 10, 0);
    memset(&frame, 0, sizeof(frame));
    frame.width = w;
    frame.height = h;
    frame.planes[0] = r;
    frame.planes[1] = g;
    frame.planes[2] = b;
    frame.stride[0] = frame.stride[1] = frame.stride[2] = w;
    rc = zvx_encode_frame(enc, &frame, coded, max_coded, &out_len);
    CHECK(rc == ZVX_OK, "container io: 10-bit frame encodes");
    f = tmpfile();
    CHECK(f != NULL, "container io: tmpfile");
    if (f == NULL) {
        free(coded);
        zvx_encoder_destroy(enc);
        goto out;
    }
    CHECK(zvx_write_header(f, &vi, NULL) == ZVX_OK,
          "container io: v3 header written");
    CHECK(zvx_write_frame_header(f, 'V', 0, (uint32_t)out_len) ==
              ZVX_OK,
          "container io: v3 frame header written");
    CHECK(fwrite(coded, 1, out_len, f) == out_len,
          "container io: v3 payload written");
    rewind(f);
    rc = zvx_read_header_ex(f, &vi2, NULL, &has_audio, &version);
    CHECK(rc == ZVX_OK && version == 3 && !has_audio,
          "container io: 10-bit file reads back as version 3");
    rc = zvx_read_frame(f, &type, &frame_no, &payload, &payload_len);
    CHECK(rc == ZVX_OK && type == 'V' && frame_no == 0 &&
              payload_len == out_len,
          "container io: v3 frame read back");
    dec = zvx_decoder_create();
    zvx_decoder_set_container_version(dec, 3);
    memset(&frame, 0, sizeof(frame));
    frame.width = w;
    frame.height = h;
    frame.planes[0] = dr;
    frame.planes[1] = dg;
    frame.planes[2] = db;
    frame.stride[0] = frame.stride[1] = frame.stride[2] = w;
    rc = zvx_decode_frame(dec, payload, payload_len, &frame);
    CHECK(rc == ZVX_OK &&
              memcmp(r, dr, n * sizeof(uint16_t)) == 0 &&
              memcmp(g, dg, n * sizeof(uint16_t)) == 0 &&
              memcmp(b, db, n * sizeof(uint16_t)) == 0,
          "container io: v3 frame bit-exact");
    zvx_decoder_destroy(dec);
    free(payload);
    payload = NULL;
    fclose(f);
    free(coded);
    zvx_encoder_destroy(enc);

    /* 8-bit -> container v24 (v23 payload codec, packed
     * framing). */
    vi.bit_depth = 8;
    enc = zvx_encoder_create(&vi, NULL);
    max_coded = zvx_encode_frame_max_size(&vi);
    coded = (uint8_t *)malloc(max_coded);
    fill_gradient(r, g, b, w, h);
    memset(&frame, 0, sizeof(frame));
    frame.width = w;
    frame.height = h;
    frame.planes[0] = r;
    frame.planes[1] = g;
    frame.planes[2] = b;
    frame.stride[0] = frame.stride[1] = frame.stride[2] = w;
    rc = zvx_encode_frame(enc, &frame, coded, max_coded, &out_len);
    CHECK(rc == ZVX_OK, "container io: 8-bit frame encodes");
    f = tmpfile();
    CHECK(f != NULL, "container io: tmpfile 2");
    if (f == NULL) {
        free(coded);
        zvx_encoder_destroy(enc);
        goto out;
    }
    CHECK(zvx_write_header(f, &vi, NULL) == ZVX_OK,
          "container io: v24 header written");
    {
        zvx_container_state ws;
        zvx_container_state_init(&ws, 32);
        CHECK(zvx_write_frame_header_ex(f, &ws, 'V', 0,
                                        (uint32_t)out_len) == ZVX_OK,
              "container io: v24 frame header written");
    }
    CHECK(fwrite(coded, 1, out_len, f) == out_len,
          "container io: v23 payload written");
    rewind(f);
    rc = zvx_read_header_ex(f, &vi2, NULL, &has_audio, &version);
    CHECK(rc == ZVX_OK && version == 32,
          "container io: 8-bit file reads back as version 32");
    {
        zvx_container_state rs;
        zvx_container_state_init(&rs, version);
        rc = zvx_read_frame_ex(f, &rs, &type, &frame_no, &payload,
                               &payload_len);
    }
    CHECK(rc == ZVX_OK && type == 'V' && frame_no == 0,
          "container io: v24 frame read back");
    dec = zvx_decoder_create();
    zvx_decoder_set_container_version(dec, 24);
    memset(&frame, 0, sizeof(frame));
    frame.width = w;
    frame.height = h;
    frame.planes[0] = dr;
    frame.planes[1] = dg;
    frame.planes[2] = db;
    frame.stride[0] = frame.stride[1] = frame.stride[2] = w;
    rc = zvx_decode_frame(dec, payload, payload_len, &frame);
    CHECK(rc == ZVX_OK &&
              memcmp(r, dr, n * sizeof(uint16_t)) == 0 &&
              memcmp(g, dg, n * sizeof(uint16_t)) == 0 &&
              memcmp(b, db, n * sizeof(uint16_t)) == 0,
          "container io: v24 frame bit-exact");
    zvx_decoder_destroy(dec);
    free(payload);
    fclose(f);
    free(coded);
    zvx_encoder_destroy(enc);

out:
    free(r);
    free(g);
    free(b);
    free(dr);
    free(dg);
    free(db);
}

/* Container v23 framing: implicit/explicit frame numbers with
 * interleaved audio, a hand-built legacy v22 file carrying the
 * same payload, legacy-API rejection on v23, and corrupt v23
 * headers. Payloads here are dummy bytes except where noted;
 * the codec payload itself is unchanged from v22. */
/* Hand-built legacy (<= v23) header + descriptors, for
 * testing old-container reading now that zvx_write_header
 * writes v24 for 8-bit RGB. Returns 0 on success. */
static int write_legacy_header(FILE *f, int ver,
                               const zvx_video_info *vi,
                               const zvx_audio_info *ai)
{
    uint8_t hdr[40];
    memset(hdr, 0, sizeof(hdr));
    memcpy(hdr, "ZVX1", 4);
    hdr[4] = (uint8_t)ver;
    hdr[5] = (uint8_t)((ai != NULL ? 0x01 : 0) |
                       (vi->has_alpha ? 0x02 : 0));
    hdr[6] = 8;
    hdr[8] = (uint8_t)vi->width;
    hdr[9] = (uint8_t)(vi->width >> 8);
    hdr[12] = (uint8_t)vi->height;
    hdr[13] = (uint8_t)(vi->height >> 8);
    hdr[16] = (uint8_t)vi->fps_num;
    hdr[17] = (uint8_t)(vi->fps_num >> 8);
    hdr[20] = (uint8_t)vi->fps_den;
    hdr[24] = (uint8_t)vi->color;
    hdr[25] = vi->bit_depth;
    hdr[26] = (uint8_t)vi->transfer;
    hdr[27] = vi->has_alpha ? 1 : 0;
    if (fwrite(hdr, 1, 32, f) != 32)
        return -1;
    if (ai != NULL) {
        uint8_t adesc[8];
        memset(adesc, 0, sizeof(adesc));
        adesc[0] = (uint8_t)ai->sample_rate;
        adesc[1] = (uint8_t)(ai->sample_rate >> 8);
        adesc[2] = (uint8_t)(ai->sample_rate >> 16);
        adesc[4] = (uint8_t)ai->channels;
        adesc[5] = (uint8_t)(ai->channels >> 8);
        adesc[6] = ai->bits_per_sample;
        if (fwrite(adesc, 1, 8, f) != 8)
            return -1;
    }
    return 0;
}

static FILE *v23_file_with_frame_bytes(const uint8_t *bytes, size_t len)
{
    zvx_video_info vi;
    FILE *f = tmpfile();
    if (f == NULL)
        return NULL;
    memset(&vi, 0, sizeof(vi));
    vi.width = 64;
    vi.height = 48;
    vi.fps_num = 30;
    vi.fps_den = 1;
    vi.color = ZVX_COLOR_RGB;
    vi.bit_depth = 8;
    if (write_legacy_header(f, 23, &vi, NULL) != 0 ||
        (len > 0 && fwrite(bytes, 1, len, f) != len)) {
        fclose(f);
        return NULL;
    }
    rewind(f);
    return f;
}

static void test_container_v23(void)
{
    zvx_video_info vi, vi2;
    zvx_audio_info ai;
    zvx_container_state ws, rs;
    FILE *f;
    int has_audio, version, rc, i;
    /* Sequence: V0, A0, V1, A5 (explicit gap), V7 (explicit
     * gap), V8 (implicit again). */
    static const struct {
        uint8_t type;
        uint32_t frame_no;
        const char *payload;
    } seq[] = {
        { 'V', 0, "video-zero" }, { 'A', 0, "audio-zero" },
        { 'V', 1, "video-one" },  { 'A', 5, "audio-five" },
        { 'V', 7, "video-seven" }, { 'V', 8, "video-eight" },
    };

    memset(&vi, 0, sizeof(vi));
    vi.width = 64;
    vi.height = 48;
    vi.fps_num = 30;
    vi.fps_den = 1;
    vi.color = ZVX_COLOR_RGB;
    vi.bit_depth = 8;
    memset(&ai, 0, sizeof(ai));
    ai.sample_rate = 8000;
    ai.channels = 1;
    ai.bits_per_sample = 16;
    CHECK(zvx_container_version_for(&vi) == 32,
          "v32: 8-bit RGB maps to container 32");
    vi.bit_depth = 10;
    CHECK(zvx_container_version_for(&vi) == 3,
          "v24: HDR still maps to container 3");
    vi.bit_depth = 8;
    vi.has_alpha = 1;
    CHECK(zvx_container_version_for(&vi) == 3,
          "v24: alpha still maps to container 3");
    vi.has_alpha = 0;

    f = tmpfile();
    CHECK(f != NULL, "v23: tmpfile");
    if (f == NULL)
        return;
    CHECK(write_legacy_header(f, 23, &vi, &ai) == 0,
          "v23: header with audio written");
    zvx_container_state_init(&ws, 23);
    for (i = 0; i < 6; i++) {
        size_t plen = strlen(seq[i].payload);
        rc = zvx_write_frame_header_ex(f, &ws, seq[i].type,
                                       seq[i].frame_no,
                                       (uint32_t)plen);
        CHECK(rc == ZVX_OK &&
                  fwrite(seq[i].payload, 1, plen, f) == plen,
              "v23: interleaved frame written");
    }
    /* The legacy writer must refuse to corrupt a v23 file. */
    CHECK(zvx_write_frame_header(f, 'V', 9, 0) == ZVX_ERR_BAD_PARAM,
          "v23: legacy frame writer rejected");
    /* ... and on a write-only stream, where it cannot peek the
     * header to tell v23 from legacy (review fix). */
    {
        FILE *wf = fopen("zvx-v23-writeonly.tmp", "wb");
        CHECK(wf != NULL, "v23: write-only tmp opened");
        if (wf != NULL) {
            CHECK(zvx_write_header(wf, &vi, NULL) == ZVX_OK,
                  "v23: write-only header written");
            CHECK(zvx_write_frame_header(wf, 'V', 0, 0) ==
                      ZVX_ERR_BAD_PARAM,
                  "v23: legacy writer rejected on write-only stream");
            fclose(wf);
            remove("zvx-v23-writeonly.tmp");
        }
    }
    rewind(f);
    rc = zvx_read_header_ex(f, &vi2, &ai, &has_audio, &version);
    CHECK(rc == ZVX_OK && version == 23 && has_audio,
          "v23: header reads back as version 23 with audio");
    /* The legacy reader must refuse a v23 file too. */
    {
        uint8_t type;
        uint32_t frame_no;
        uint8_t *payload = NULL;
        size_t payload_len = 0;
        long pos = ftell(f);
        CHECK(zvx_read_frame(f, &type, &frame_no, &payload,
                             &payload_len) == ZVX_ERR_BAD_PARAM &&
                  ftell(f) == pos,
              "v23: legacy frame reader rejected, position kept");
    }
    zvx_container_state_init(&rs, version);
    for (i = 0; i < 6; i++) {
        uint8_t type;
        uint32_t frame_no;
        uint8_t *payload = NULL;
        size_t payload_len = 0;
        rc = zvx_read_frame_ex(f, &rs, &type, &frame_no, &payload,
                               &payload_len);
        CHECK(rc == ZVX_OK && type == seq[i].type &&
                  frame_no == seq[i].frame_no &&
                  payload_len == strlen(seq[i].payload) &&
                  memcmp(payload, seq[i].payload, payload_len) == 0,
              "v23: interleaved frame read back exact");
        free(payload);
    }
    {
        uint8_t type;
        uint32_t frame_no;
        uint8_t *payload = NULL;
        size_t payload_len = 0;
        CHECK(zvx_read_frame_ex(f, &rs, &type, &frame_no, &payload,
                                &payload_len) == ZVX_ERR_EOF,
              "v23: clean EOF after last frame");
    }
    fclose(f);

    /* Corrupt v23 frame headers are rejected, never crash. */
    {
        static const struct {
            const char *name;
            uint8_t bytes[8];
            size_t len;
        } bad[] = {
            { "bad tag", { 'X', 0x00 }, 2 },
            { "non-canonical payload_len", { 'V', 0x80, 0x00 }, 3 },
            { "overflowing payload_len",
              { 'V', 0xff, 0xff, 0xff, 0xff, 0xff, 0x01 }, 7 },
            { "truncated payload", { 'V', 0x0a, 'a', 'b', 'c' }, 5 },
            { "truncated explicit frame_no", { 'v', 0x80 }, 2 },
            { "non-canonical frame_no",
              { 'v', 0x80, 0x00, 0x00 }, 4 },
            /* payload_len = 512 MiB + 1, over the cap */
            { "payload over cap",
              { 'V', 0x81, 0x80, 0x80, 0x80, 0x02 }, 5 },
        };
        for (i = 0; i < 7; i++) {
            uint8_t type;
            uint32_t frame_no;
            uint8_t *payload = NULL;
            size_t payload_len = 0;
            char name[80];
            f = v23_file_with_frame_bytes(bad[i].bytes, bad[i].len);
            snprintf(name, sizeof(name), "v23 corrupt: %s", bad[i].name);
            if (f == NULL) {
                CHECK(0, name);
                continue;
            }
            rc = zvx_read_header_ex(f, &vi2, NULL, &has_audio,
                                    &version);
            zvx_container_state_init(&rs, 23);
            rc = rc == ZVX_OK
                     ? zvx_read_frame_ex(f, &rs, &type, &frame_no,
                                         &payload, &payload_len)
                     : rc;
            CHECK(rc == ZVX_ERR_CORRUPT && payload == NULL, name);
            free(payload);
            fclose(f);
        }
    }

    /* Corrupt v23 file headers: unknown version, reserved flag,
     * reserved descriptor field, HDR depth in a v23 file. */
    {
        static const struct {
            const char *name;
            long offset;
            int byte;
        } patch[] = {
            { "version 25", 4, 25 },
            { "reserved flag bit", 5, 0x04 },
            { "reserved descriptor byte", 28, 1 },
            { "10-bit depth", 25, 10 },
            { "alpha byte 2", 27, 2 },
        };
        for (i = 0; i < 5; i++) {
            char name[80];
            f = v23_file_with_frame_bytes(NULL, 0);
            snprintf(name, sizeof(name), "v23 corrupt header: %s",
                     patch[i].name);
            if (f == NULL) {
                CHECK(0, name);
                continue;
            }
            if (fseek(f, patch[i].offset, SEEK_SET) != 0 ||
                fputc(patch[i].byte, f) == EOF) {
                CHECK(0, name);
                fclose(f);
                continue;
            }
            rewind(f);
            rc = zvx_read_header_ex(f, &vi2, NULL, &has_audio,
                                    &version);
            CHECK(rc == ZVX_ERR_CORRUPT, name);
            fclose(f);
        }
    }

    /* The same encoded payload in a hand-built legacy v22 file
     * and a v23 file: payloads byte-identical, both decode
     * bit-exact (decoder versions 22 and 23). */
    {
        const uint32_t w = 64, h = 48;
        size_t n = (size_t)w * h;
        uint16_t *r = (uint16_t *)malloc(n * sizeof(uint16_t));
        uint16_t *g = (uint16_t *)malloc(n * sizeof(uint16_t));
        uint16_t *b = (uint16_t *)malloc(n * sizeof(uint16_t));
        uint16_t *dr = (uint16_t *)malloc(n * sizeof(uint16_t));
        uint16_t *dg = (uint16_t *)malloc(n * sizeof(uint16_t));
        uint16_t *db = (uint16_t *)malloc(n * sizeof(uint16_t));
        zvx_encoder *enc;
        uint8_t *coded;
        size_t out_len = 0;
        int ver;
        CHECK(r != NULL && g != NULL && b != NULL && dr != NULL &&
                  dg != NULL && db != NULL,
              "v23/v22 payload: setup");
        if (r == NULL || g == NULL || b == NULL || dr == NULL ||
            dg == NULL || db == NULL) {
            free(r); free(g); free(b);
            free(dr); free(dg); free(db);
            return;
        }
        fill_gradient(r, g, b, w, h);
        enc = NULL;
        coded = (uint8_t *)malloc(zvx_codec22_max_size(w, h));
        {
            /* A genuine v22 payload from codec22 directly
             * (the public encoder writes v23 payloads now). */
            uint8_t *px = (uint8_t *)malloc(n * 3);
            size_t i2;
            CHECK(px != NULL && coded != NULL,
                  "v23/v22 payload: packed setup");
            if (px != NULL && coded != NULL) {
                for (i2 = 0; i2 < n; i2++) {
                    px[i2 * 3] = (uint8_t)r[i2];
                    px[i2 * 3 + 1] = (uint8_t)g[i2];
                    px[i2 * 3 + 2] = (uint8_t)b[i2];
                }
                out_len = zvx_codec22_encode_frame(
                    px, NULL, 1, w, h, coded,
                    zvx_codec22_max_size(w, h));
            }
            free(px);
            rc = out_len > 0 ? ZVX_OK : ZVX_ERR_CORRUPT;
        }
        CHECK(rc == ZVX_OK && out_len > 0, "v23/v22 payload: encodes");
        for (ver = 22; ver <= 23; ver++) {
            uint8_t type;
            uint32_t frame_no;
            uint8_t *payload = NULL;
            size_t payload_len = 0;
            zvx_decoder *dec;
            zvx_frame frame;
            char name[80];
            f = tmpfile();
            if (f == NULL) {
                CHECK(0, "v23/v22 payload: tmpfile");
                continue;
            }
            write_legacy_header(f, ver, &vi, NULL);
            if (ver == 22) {
                rc = zvx_write_frame_header(f, 'V', 0,
                                            (uint32_t)out_len);
            } else {
                zvx_container_state_init(&ws, 23);
                rc = zvx_write_frame_header_ex(f, &ws, 'V', 0,
                                               (uint32_t)out_len);
            }
            snprintf(name, sizeof(name),
                     "v%d file: frame header written", ver);
            CHECK(rc == ZVX_OK &&
                      fwrite(coded, 1, out_len, f) == out_len,
                  name);
            rewind(f);
            rc = zvx_read_header_ex(f, &vi2, NULL, &has_audio,
                                    &version);
            snprintf(name, sizeof(name),
                     "v%d file: header version", ver);
            CHECK(rc == ZVX_OK && version == ver, name);
            if (ver == 22) {
                rc = zvx_read_frame(f, &type, &frame_no, &payload,
                                    &payload_len);
            } else {
                zvx_container_state_init(&rs, 23);
                rc = zvx_read_frame_ex(f, &rs, &type, &frame_no,
                                       &payload, &payload_len);
            }
            snprintf(name, sizeof(name),
                     "v%d file: payload byte-identical", ver);
            CHECK(rc == ZVX_OK && payload_len == out_len &&
                      memcmp(payload, coded, out_len) == 0,
                  name);
            dec = zvx_decoder_create();
            zvx_decoder_set_container_version(dec, ver);
            memset(&frame, 0, sizeof(frame));
            frame.width = w;
            frame.height = h;
            frame.planes[0] = dr;
            frame.planes[1] = dg;
            frame.planes[2] = db;
            frame.stride[0] = frame.stride[1] = frame.stride[2] = w;
            rc = zvx_decode_frame(dec, payload, payload_len, &frame);
            snprintf(name, sizeof(name),
                     "v%d file: decode bit-exact", ver);
            CHECK(rc == ZVX_OK &&
                      memcmp(r, dr, n * sizeof(uint16_t)) == 0 &&
                      memcmp(g, dg, n * sizeof(uint16_t)) == 0 &&
                      memcmp(b, db, n * sizeof(uint16_t)) == 0,
                  name);
            zvx_decoder_destroy(dec);
            free(payload);
            fclose(f);
        }
        free(coded);
        zvx_encoder_destroy(enc);
        free(r); free(g); free(b);
        free(dr); free(dg); free(db);
    }
}

/* Correlated-noise regression (v0.39): channels derived
 * from one random value (r = v, g = v + x, b = 255 - v + y)
 * drive the Ylift cross-channel term past the residual
 * alphabet (|coded r2| > 510); before the residual-wrap
 * fix the 64x48 frame encoded to an undecodable file and
 * the 320x240 frame failed encode with ZVX_ERR_BUFFER. */
static void test_correlated_noise(void)
{
    static const uint32_t dims[2][2] = { { 64, 48 }, { 320, 240 } };
    int t;
    for (t = 0; t < 2; t++) {
        uint32_t w = dims[t][0], h = dims[t][1], x, y;
        size_t n = (size_t)w * h;
        uint16_t *r = (uint16_t *)malloc(n * sizeof(uint16_t));
        uint16_t *g = (uint16_t *)malloc(n * sizeof(uint16_t));
        uint16_t *b = (uint16_t *)malloc(n * sizeof(uint16_t));
        zvx_video_info vi;
        zvx_encoder *enc;
        zvx_decoder *dec;
        uint32_t s = 13u;
        char name[64];
        CHECK(r != NULL && g != NULL && b != NULL,
              "correlated noise setup");
        if (r == NULL || g == NULL || b == NULL) {
            free(r);
            free(g);
            free(b);
            return;
        }
        for (y = 0; y < h; y++) {
            for (x = 0; x < w; x++) {
                size_t d = (size_t)y * w + x;
                uint32_t v;
                s = s * 1664525u + 1013904223u;
                v = (s >> 16) & 0xffu;
                r[d] = (uint16_t)v;
                g[d] = (uint16_t)((v + x) & 0xffu);
                b[d] = (uint16_t)((255u - v + y) & 0xffu);
            }
        }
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
        if (dec != NULL)
            zvx_decoder_set_container_version(dec, 32);
        CHECK(enc != NULL && dec != NULL,
              "correlated noise contexts");
        if (enc != NULL && dec != NULL) {
            snprintf(name, sizeof(name),
                     "correlated noise %ux%u", w, h);
            roundtrip_once(enc, dec, r, g, b, w, h, name);
        }
        zvx_encoder_destroy(enc);
        zvx_decoder_destroy(dec);
        free(r);
        free(g);
        free(b);
    }
}


/* Container v22 (v0.42): eighth schemes flag7/sign7/mag7
 * (scheme field value 7), tail5 + EG-order choices + mode
 * variants 2a/2b via the ext2 byte (ext bit 7), old-mode
 * quant shifts 4-5 + EG choice in the old field, RGB
 * branch-0/1 term (ext bit 5). Reserved ext bit 6,
 * reserved tail EG choice 3, tail5+tail4 together and
 * variant2a+2b together are rejected. */
static void test_codec22_frames(void)
{
    /* Odd geometry: keyframe and predicted bit-exact. */
    {
        const uint32_t w = 127, h = 65;
        size_t raw = (size_t)w * h * 3;
        uint8_t *px = (uint8_t *)malloc(raw);
        uint8_t *prev = (uint8_t *)malloc(raw);
        uint8_t *dec = (uint8_t *)malloc(raw);
        size_t max_coded = zvx_codec22_max_size(w, h);
        uint8_t *coded = (uint8_t *)malloc(max_coded);
        size_t len = 0;
        CHECK(px != NULL && prev != NULL && dec != NULL &&
                  coded != NULL,
              "v22 127x65 setup");
        if (px != NULL && prev != NULL && dec != NULL &&
            coded != NULL) {
            fill_v16_content(px, w, h, 1, 0);
            len = zvx_codec22_encode_frame(px, NULL, 1, w, h,
                                           coded, max_coded);
            CHECK(len > 0 &&
                      zvx_codec22_decode_frame(coded, len, NULL,
                                               dec, w, h) == 0 &&
                      memcmp(px, dec, raw) == 0,
                  "v22 127x65 keyframe bit-exact");
            memcpy(prev, px, raw);
            fill_v16_content(px, w, h, 1, 1);
            len = zvx_codec22_encode_frame(px, prev, 0, w, h,
                                           coded, max_coded);
            CHECK(len > 0 &&
                      zvx_codec22_decode_frame(coded, len, prev,
                                               dec, w, h) == 0 &&
                      memcmp(px, dec, raw) == 0,
                  "v22 127x65 predicted bit-exact");
        }
        free(px);
        free(prev);
        free(dec);
        free(coded);
    }

    /* Forced eighth schemes 7/7/7/5: field carries 7/7/7
     * with tail field 3, ext bit 7 marks ext2, ext2 bit 5
     * marks tail5; both frames round-trip. */
    {
        const uint32_t w = 321, h = 241;
        size_t raw = (size_t)w * h * 3;
        uint8_t *px = (uint8_t *)malloc(raw);
        uint8_t *prev = (uint8_t *)malloc(raw);
        uint8_t *dec = (uint8_t *)malloc(raw);
        size_t max_coded = zvx_codec22_max_size(w, h);
        uint8_t *coded = (uint8_t *)malloc(max_coded);
        size_t len = 0;
        CHECK(px != NULL && prev != NULL && dec != NULL &&
                  coded != NULL,
              "v22 forced scheme7 setup");
        if (px != NULL && prev != NULL && dec != NULL &&
            coded != NULL) {
            unsigned field;
            uint32_t xs, ys, sd;
            setenv("ZVX_SCHEME", "7,7,7,5", 1);
            /* Textured content: new mode wins even with
             * the eighth schemes forced. */
            sd = 12345u;
            for (ys = 0; ys < h; ys++)
                for (xs = 0; xs < w; xs++) {
                    size_t d = ((size_t)ys * w + xs) * 3;
                    sd = sd * 1664525u + 1013904223u;
                    px[d] = (uint8_t)((sd >> 24) % 64 +
                                      ((xs + ys) % 2) * 100);
                    sd = sd * 1664525u + 1013904223u;
                    px[d + 1] = (uint8_t)((sd >> 24) % 64 +
                                          ((xs / 8) % 2) * 80);
                    sd = sd * 1664525u + 1013904223u;
                    px[d + 2] = (uint8_t)((sd >> 24) % 64 +
                                          ((ys / 8) % 2) * 80);
                }
            len = zvx_codec22_encode_frame(px, NULL, 1, w, h,
                                           coded, max_coded);
            field = len > 4 ? (unsigned)coded[1] |
                                  ((unsigned)coded[2] << 8)
                            : 0;
            CHECK(len > 4 && (coded[0] & 0x8c) == 0x8c &&
                      (field & 7u) == 7u &&
                      ((field >> 3) & 7u) == 7u &&
                      ((field >> 6) & 7u) == 7u &&
                      ((field >> 9) & 3u) == 3u &&
                      (coded[3] & 0x80) != 0 &&
                      (coded[3] & 0x10) == 0 &&
                      (coded[4] & 0x20) != 0,
                  "v22 forced field schemes are 7/7/7/5");
            CHECK(len > 0 &&
                      zvx_codec22_decode_frame(coded, len, NULL,
                                               dec, w, h) == 0 &&
                      memcmp(px, dec, raw) == 0,
                  "v22 forced scheme7 keyframe bit-exact");
            memcpy(prev, px, raw);
            px[0] ^= 1;
            len = zvx_codec22_encode_frame(px, prev, 0, w, h,
                                           coded, max_coded);
            CHECK(len > 0 &&
                      zvx_codec22_decode_frame(coded, len, prev,
                                               dec, w, h) == 0 &&
                      memcmp(px, dec, raw) == 0,
                  "v22 forced scheme7 predicted bit-exact");
            unsetenv("ZVX_SCHEME");
            /* Corrupt variants of the forced keyframe. */
            memcpy(px, prev, raw);
            setenv("ZVX_SCHEME", "7,7,7,5", 1);
            len = zvx_codec22_encode_frame(px, NULL, 1, w, h,
                                           coded, max_coded);
            unsetenv("ZVX_SCHEME");
            if (len > 4 && (coded[0] & 0x88) == 0x88 &&
                (coded[3] & 0x80) != 0) {
                uint8_t ext = coded[3], ext2 = coded[4];
                coded[3] = (uint8_t)(ext | 0x40);
                CHECK(zvx_codec22_decode_frame(coded, len, NULL,
                                               dec, w, h) != 0,
                      "v22 reserved ext bit 6 rejected");
                coded[3] = ext;
                coded[4] = (uint8_t)((ext2 & ~0x03u) | 0x03u);
                CHECK(zvx_codec22_decode_frame(coded, len, NULL,
                                               dec, w, h) != 0,
                      "v22 reserved tail EG choice 3 rejected");
                coded[4] = ext2;
                coded[3] = (uint8_t)(ext | 0x10);
                CHECK(zvx_codec22_decode_frame(coded, len, NULL,
                                               dec, w, h) != 0,
                      "v22 tail5 with tail4 rejected");
                coded[3] = ext;
                coded[4] = (uint8_t)(ext2 | 0xc0);
                CHECK(zvx_codec22_decode_frame(coded, len, NULL,
                                               dec, w, h) != 0,
                      "v22 variant2a+2b rejected");
                coded[4] = (uint8_t)(ext2 | 0x40);
                CHECK(zvx_codec22_decode_frame(coded, len, NULL,
                                               dec, w, h) != 0,
                      "v22 variant2a without coded section "
                      "rejected");
                coded[4] = ext2;
                CHECK(zvx_codec22_decode_frame(coded, len / 2,
                                               NULL, dec, w,
                                               h) != 0,
                      "v22 truncated frame rejected");
            }
        }
        free(px);
        free(prev);
        free(dec);
        free(coded);
    }

    /* Regression (v0.42 review): mag scheme 5 reads the
     * NE residual magnitude class, but the decoder only
     * stored that feature for tail >= 2 / mag 6 / sign >= 6
     * / flag 7, so a flag0/sign2/mag5/tail1 frame (the
     * auto choice on texture-like 128x96 content) decoded
     * with a zero NE feature and desynchronised. Force
     * that combination on texture-like content (value
     * noise + checker detail; at 256x192 new mode wins
     * with it forced and b01 on), assert the header
     * really carries it in new mode, and round-trip; then
     * the same content auto-schemed at a small crop grid
     * of geometries including 128x96. */
    {
        static const uint32_t grid[][2] = {
            { 128, 96 }, { 160, 120 }, { 96, 96 },
            { 192, 144 }, { 127, 65 }, { 256, 192 },
        };
        size_t gi;
        for (gi = 0; gi < sizeof(grid) / sizeof(grid[0]);
             gi++) {
            const uint32_t w = grid[gi][0], h = grid[gi][1];
            size_t raw = (size_t)w * h * 3;
            uint8_t *px = (uint8_t *)malloc(raw);
            uint8_t *prev = (uint8_t *)malloc(raw);
            uint8_t *dec = (uint8_t *)malloc(raw);
            size_t max_coded = zvx_codec22_max_size(w, h);
            uint8_t *coded = (uint8_t *)malloc(max_coded);
            size_t len = 0;
            uint32_t xs, ys, sd;
            char msg[96];
            CHECK(px != NULL && prev != NULL && dec != NULL &&
                      coded != NULL,
                  "v22 mag5 grid setup");
            if (px == NULL || prev == NULL || dec == NULL ||
                coded == NULL) {
                free(px);
                free(prev);
                free(dec);
                free(coded);
                continue;
            }
            {
                /* Bilinear value noise (8px cells) + small
                 * noise + checker detail. */
                uint32_t gw = w / 8 + 2, gh = h / 8 + 2;
                uint8_t *gridpx =
                    (uint8_t *)malloc((size_t)gw * gh * 3);
                size_t i2;
                CHECK(gridpx != NULL, "v22 mag5 grid noise");
                if (gridpx == NULL) {
                    free(px);
                    free(prev);
                    free(dec);
                    free(coded);
                    continue;
                }
                sd = 42u + (uint32_t)gi * 7919u;
                for (i2 = 0; i2 < (size_t)gw * gh * 3; i2++) {
                    sd = sd * 1664525u + 1013904223u;
                    gridpx[i2] = (uint8_t)(sd >> 24);
                }
                for (ys = 0; ys < h; ys++)
                    for (xs = 0; xs < w; xs++) {
                        size_t d = ((size_t)ys * w + xs) * 3;
                        uint32_t ix = xs / 8, iy = ys / 8;
                        int fx = (int)(xs % 8) * 32;
                        int fy = (int)(ys % 8) * 32;
                        int ch;
                        for (ch = 0; ch < 3; ch++) {
                            int g00 = gridpx[((size_t)iy * gw +
                                              ix) *
                                                 3 +
                                             ch];
                            int g10 = gridpx[((size_t)iy * gw +
                                              ix + 1) *
                                                 3 +
                                             ch];
                            int g01 =
                                gridpx[((size_t)(iy + 1) * gw +
                                        ix) *
                                           3 +
                                       ch];
                            int g11 =
                                gridpx[((size_t)(iy + 1) * gw +
                                        ix + 1) *
                                           3 +
                                       ch];
                            int v = (g00 * (256 - fx) *
                                         (256 - fy) +
                                     g10 * fx * (256 - fy) +
                                     g01 * (256 - fx) * fy +
                                     g11 * fx * fy) /
                                    65536;
                            sd = sd * 1664525u + 1013904223u;
                            v += (int)((sd >> 24) % 9) - 4 +
                                 (((xs + ys) % 2) ? 12 : -12);
                            px[d + ch] = (uint8_t)(v < 0 ? 0
                                                   : v > 255
                                                       ? 255
                                                       : v);
                        }
                    }
                free(gridpx);
            }
            if (w == 256 && h == 192) {
                unsigned field;
                setenv("ZVX_SCHEME", "0,2,5,1", 1);
                len = zvx_codec22_encode_frame(px, NULL, 1, w,
                                               h, coded,
                                               max_coded);
                unsetenv("ZVX_SCHEME");
                field = len > 4 ? (unsigned)coded[1] |
                                      ((unsigned)coded[2] << 8)
                                : 0;
                CHECK(len > 4 && (coded[0] & 0x0c) == 0x0c &&
                          (field & 7u) == 0u &&
                          ((field >> 3) & 7u) == 2u &&
                          ((field >> 6) & 7u) == 5u &&
                          ((field >> 9) & 3u) == 1u,
                      "v22 forced field schemes are 0/2/5/1");
                CHECK(len > 0 &&
                          zvx_codec22_decode_frame(coded, len,
                                                   NULL, dec, w,
                                                   h) == 0 &&
                          memcmp(px, dec, raw) == 0,
                      "v22 forced mag5 256x192 bit-exact");
                /* EG signalling invariant: with all schemes
                 * forced to base, a nonzero EG delta must
                 * still write the scheme field (ext2 EG
                 * bits are rejected without it). */
                setenv("ZVX_SCHEME", "0,0,0,0", 1);
                len = zvx_codec22_encode_frame(px, NULL, 1, w,
                                               h, coded,
                                               max_coded);
                unsetenv("ZVX_SCHEME");
                if (len > 1 && (coded[0] & 0x80) != 0) {
                    size_t q = 1;
                    int have_field = (coded[0] & 0x08) != 0;
                    if (have_field)
                        q += (coded[0] & 0x04) ? 2 : 1;
                    if (q < len && (coded[q] & 0x80) != 0 &&
                        q + 1 < len)
                        CHECK((coded[q + 1] & 0x1f) == 0 ||
                                  (have_field &&
                                   (coded[0] & 0x04) != 0),
                              "v22 EG bits imply scheme field");
                }
                CHECK(len > 0 &&
                          zvx_codec22_decode_frame(coded, len,
                                                   NULL, dec, w,
                                                   h) == 0 &&
                          memcmp(px, dec, raw) == 0,
                      "v22 forced base schemes bit-exact");
            }
            len = zvx_codec22_encode_frame(px, NULL, 1, w, h,
                                           coded, max_coded);
            snprintf(msg, sizeof(msg),
                     "v22 textured %ux%u keyframe bit-exact", w,
                     h);
            CHECK(len > 0 &&
                      zvx_codec22_decode_frame(coded, len, NULL,
                                               dec, w, h) == 0 &&
                      memcmp(px, dec, raw) == 0,
                  msg);
            memcpy(prev, px, raw);
            px[0] ^= 1;
            px[raw / 2] ^= 1;
            len = zvx_codec22_encode_frame(px, prev, 0, w, h,
                                           coded, max_coded);
            snprintf(msg, sizeof(msg),
                     "v22 textured %ux%u predicted bit-exact", w,
                     h);
            CHECK(len > 0 &&
                      zvx_codec22_decode_frame(coded, len, prev,
                                               dec, w, h) == 0 &&
                      memcmp(px, dec, raw) == 0,
                  msg);
            free(px);
            free(prev);
            free(dec);
            free(coded);
        }
    }

    /* Rolled predicted frame (mode-section variants and
     * motion multistart territory) round-trips. */
    {
        const uint32_t w = 320, h = 240;
        size_t raw = (size_t)w * h * 3;
        uint8_t *px = (uint8_t *)malloc(raw);
        uint8_t *prev = (uint8_t *)malloc(raw);
        uint8_t *dec = (uint8_t *)malloc(raw);
        size_t max_coded = zvx_codec22_max_size(w, h);
        uint8_t *coded = (uint8_t *)malloc(max_coded);
        size_t len = 0;
        uint32_t x, y;
        CHECK(px != NULL && prev != NULL && dec != NULL &&
                  coded != NULL,
              "v22 rolled setup");
        if (px != NULL && prev != NULL && dec != NULL &&
            coded != NULL) {
            fill_v16_content(prev, w, h, 1, 0);
            for (y = 0; y < h; y++)
                for (x = 0; x < w; x++)
                    memcpy(px + ((size_t)y * w + x) * 3,
                           prev + ((size_t)y * w +
                                   (x + w - 1) % w) * 3,
                           3);
            len = zvx_codec22_encode_frame(px, prev, 0, w, h,
                                           coded, max_coded);
            CHECK(len > 0 &&
                      zvx_codec22_decode_frame(coded, len, prev,
                                               dec, w, h) == 0 &&
                      memcmp(px, dec, raw) == 0,
                  "v22 rolled predicted bit-exact");
        }
        free(px);
        free(prev);
        free(dec);
        free(coded);
    }
}


/* Container v24 framing: packed header/descriptors (incl.
 * the >63-channel audio escape), packed frame headers with
 * implicit/explicit numbers, legacy-API rejection, corrupt
 * packed headers/descriptors. */
static void test_container_v24(void)
{
    zvx_video_info vi, vi2;
    zvx_audio_info ai, ai2;
    zvx_container_state ws, rs;
    FILE *f;
    int has_audio, version, rc, i;
    static const struct {
        uint8_t type;
        uint32_t frame_no;
        const char *payload;
    } seq[] = {
        { 'V', 0, "video-zero" }, { 'A', 0, "audio-zero" },
        { 'V', 1, "video-one" },  { 'A', 5, "audio-five" },
        { 'V', 7, "video-seven" }, { 'V', 8, "video-eight" },
    };

    memset(&vi, 0, sizeof(vi));
    vi.width = 64;
    vi.height = 48;
    vi.fps_num = 30;
    vi.fps_den = 1;
    vi.color = ZVX_COLOR_RGB;
    vi.bit_depth = 8;
    memset(&ai, 0, sizeof(ai));
    ai.sample_rate = 44100;
    ai.channels = 100; /* escape form */
    ai.bits_per_sample = 24;

    f = tmpfile();
    CHECK(f != NULL, "v24: tmpfile");
    if (f == NULL)
        return;
    CHECK(zvx_write_header(f, &vi, &ai) == ZVX_OK,
          "v24: header with audio escape written");
    CHECK(ftell(f) == 16, "v24: packed header is 16 bytes");
    zvx_container_state_init(&ws, 45);
    for (i = 0; i < 6; i++) {
        size_t plen = strlen(seq[i].payload);
        rc = zvx_write_frame_header_ex(f, &ws, seq[i].type,
                                       seq[i].frame_no,
                                       (uint32_t)plen);
        CHECK(rc == ZVX_OK &&
                  fwrite(seq[i].payload, 1, plen, f) == plen,
              "v24: interleaved frame written");
    }
    CHECK(zvx_write_frame_header(f, 'V', 9, 0) == ZVX_ERR_BAD_PARAM,
          "v24: legacy frame writer rejected");
    rewind(f);
    rc = zvx_read_header_ex(f, &vi2, &ai2, &has_audio, &version);
    CHECK(rc == ZVX_OK && version == 45 && has_audio &&
              vi2.width == 64 && vi2.height == 48 &&
              vi2.fps_num == 30 && vi2.fps_den == 1 &&
              ai2.sample_rate == 44100 && ai2.channels == 100 &&
              ai2.bits_per_sample == 24,
          "v24: header reads back exact (audio escape)");
    {
        uint8_t type;
        uint32_t frame_no;
        uint8_t *payload = NULL;
        size_t payload_len = 0;
        long pos = ftell(f);
        CHECK(zvx_read_frame(f, &type, &frame_no, &payload,
                             &payload_len) == ZVX_ERR_BAD_PARAM &&
                  ftell(f) == pos,
              "v24: legacy frame reader rejected, position kept");
    }
    zvx_container_state_init(&rs, version);
    for (i = 0; i < 6; i++) {
        uint8_t type;
        uint32_t frame_no;
        uint8_t *payload = NULL;
        size_t payload_len = 0;
        rc = zvx_read_frame_ex(f, &rs, &type, &frame_no, &payload,
                               &payload_len);
        CHECK(rc == ZVX_OK && type == seq[i].type &&
                  frame_no == seq[i].frame_no &&
                  payload_len == strlen(seq[i].payload) &&
                  memcmp(payload, seq[i].payload, payload_len) == 0,
              "v24: interleaved frame read back exact");
        free(payload);
    }
    {
        uint8_t type;
        uint32_t frame_no;
        uint8_t *payload = NULL;
        size_t payload_len = 0;
        CHECK(zvx_read_frame_ex(f, &rs, &type, &frame_no, &payload,
                                &payload_len) == ZVX_ERR_EOF,
              "v24: clean EOF after last frame");
    }
    fclose(f);

    /* Direct channel counts (<= 63) round-trip too. */
    ai.channels = 63;
    ai.bits_per_sample = 16;
    f = tmpfile();
    if (f != NULL) {
        CHECK(zvx_write_header(f, &vi, &ai) == ZVX_OK,
              "v24: direct-channel header written");
        rewind(f);
        rc = zvx_read_header_ex(f, &vi2, &ai2, &has_audio,
                                &version);
        CHECK(rc == ZVX_OK && ai2.channels == 63 &&
                  ai2.bits_per_sample == 16,
              "v24: direct channels read back");
        fclose(f);
    }

    /* Corrupt packed frame headers. */
    {
        static const struct {
            const char *name;
            uint8_t bytes[8];
            size_t len;
        } bad[] = {
            { "non-canonical packed len", { 0x80, 0x00 }, 2 },
            { "overflowing packed len",
              { 0xff, 0xff, 0xff, 0xff, 0xff, 0x01 }, 6 },
            { "truncated payload", { 40, 'a', 'b', 'c' }, 4 },
            { "truncated explicit frame_no", { 0x02, 0x80 }, 2 },
            { "non-canonical frame_no",
              { 0x02, 0x80, 0x00, 0x00 }, 4 },
            /* payload_len = 512 MiB + 1, over the cap */
            { "payload over cap",
              { 0x84, 0x80, 0x80, 0x80, 0x08 }, 5 },
        };
        for (i = 0; i < 6; i++) {
            uint8_t type;
            uint32_t frame_no;
            uint8_t *payload = NULL;
            size_t payload_len = 0;
            char name[80];
            f = tmpfile();
            snprintf(name, sizeof(name), "v24 corrupt: %s",
                     bad[i].name);
            if (f == NULL ||
                zvx_write_header(f, &vi, NULL) != ZVX_OK ||
                fwrite(bad[i].bytes, 1, bad[i].len, f) !=
                    bad[i].len) {
                CHECK(0, name);
                if (f != NULL)
                    fclose(f);
                continue;
            }
            rewind(f);
            rc = zvx_read_header_ex(f, &vi2, NULL, &has_audio,
                                    &version);
            zvx_container_state_init(&rs, 24);
            rc = rc == ZVX_OK
                     ? zvx_read_frame_ex(f, &rs, &type, &frame_no,
                                         &payload, &payload_len)
                     : rc;
            CHECK(rc == ZVX_ERR_CORRUPT && payload == NULL, name);
            free(payload);
            fclose(f);
        }
    }

    /* Corrupt packed descriptors: patch one byte of a valid
     * no-audio header (packed video byte at offset 10). */
    {
        static const struct {
            const char *name;
            long offset;
            int byte;
        } patch[] = {
            { "reserved flag bit", 5, 0x02 },
            { "packed reserved bit", 10, 0x80 },
            { "transfer 3", 10, 0x30 },
            { "10-bit depth index", 10, 0x04 },
            { "alpha bit", 10, 0x40 },
            { "YCbCr colour", 10, 0x01 },
        };
        for (i = 0; i < 6; i++) {
            char name[80];
            f = tmpfile();
            snprintf(name, sizeof(name), "v24 corrupt header: %s",
                     patch[i].name);
            if (f == NULL ||
                zvx_write_header(f, &vi, NULL) != ZVX_OK ||
                fseek(f, patch[i].offset, SEEK_SET) != 0 ||
                fputc(patch[i].byte, f) == EOF) {
                CHECK(0, name);
                if (f != NULL)
                    fclose(f);
                continue;
            }
            rewind(f);
            rc = zvx_read_header_ex(f, &vi2, NULL, &has_audio,
                                    &version);
            CHECK(rc == ZVX_ERR_CORRUPT, name);
            fclose(f);
        }
    }
}

/* v23 payload codec: lane gate, sign scheme 8, old-mode
 * EG dk=-2. */
static void test_codec23_frames(void)
{
    /* Odd geometry, keyframe + predicted. */
    {
        const uint32_t w = 127, h = 65;
        size_t raw = (size_t)w * h * 3;
        uint8_t *px = (uint8_t *)malloc(raw);
        uint8_t *prev = (uint8_t *)malloc(raw);
        uint8_t *dec = (uint8_t *)malloc(raw);
        size_t max_coded = zvx_codec23_max_size(w, h);
        uint8_t *coded = (uint8_t *)malloc(max_coded);
        size_t len = 0;
        CHECK(px != NULL && prev != NULL && dec != NULL &&
                  coded != NULL,
              "v23 127x65 setup");
        if (px != NULL && prev != NULL && dec != NULL &&
            coded != NULL) {
            fill_v16_content(px, w, h, 1, 0);
            len = zvx_codec23_encode_frame(px, NULL, 1, w, h,
                                           coded, max_coded);
            CHECK(len > 0 &&
                      zvx_codec23_decode_frame(coded, len, NULL,
                                               dec, w, h) == 0 &&
                      memcmp(px, dec, raw) == 0,
                  "v23 127x65 keyframe bit-exact");
            memcpy(prev, px, raw);
            fill_v16_content(px, w, h, 1, 1);
            len = zvx_codec23_encode_frame(px, prev, 0, w, h,
                                           coded, max_coded);
            CHECK(len > 0 &&
                      zvx_codec23_decode_frame(coded, len, prev,
                                               dec, w, h) == 0 &&
                      memcmp(px, dec, raw) == 0,
                  "v23 127x65 predicted bit-exact");
        }
        free(px);
        free(prev);
        free(dec);
        free(coded);
    }

    /* Forced lane counts round-trip (1/2/4), smooth and
     * textured content. */
    {
        static const char *lane_env[] = { "1", "2", "4" };
        const uint32_t w = 320, h = 240;
        size_t raw = (size_t)w * h * 3;
        uint8_t *px = (uint8_t *)malloc(raw);
        uint8_t *prev = (uint8_t *)malloc(raw);
        uint8_t *dec = (uint8_t *)malloc(raw);
        size_t max_coded = zvx_codec23_max_size(w, h);
        uint8_t *coded = (uint8_t *)malloc(max_coded);
        size_t li;
        CHECK(px != NULL && prev != NULL && dec != NULL &&
                  coded != NULL,
              "v23 lanes setup");
        if (px != NULL && prev != NULL && dec != NULL &&
            coded != NULL) {
            for (li = 0; li < 3; li++) {
                size_t len;
                char name[80];
                setenv("ZVX_LANES", lane_env[li], 1);
                fill_v16_content(px, w, h, 1, 0);
                len = zvx_codec23_encode_frame(px, NULL, 1, w, h,
                                               coded, max_coded);
                snprintf(name, sizeof(name),
                         "v23 forced %s lane(s) keyframe bit-exact",
                         lane_env[li]);
                CHECK(len > 0 &&
                          zvx_codec23_decode_frame(coded, len, NULL,
                                                   dec, w, h) == 0 &&
                          memcmp(px, dec, raw) == 0,
                      name);
                memcpy(prev, px, raw);
                fill_v16_content(px, w, h, 1, 2);
                len = zvx_codec23_encode_frame(px, prev, 0, w, h,
                                               coded, max_coded);
                snprintf(name, sizeof(name),
                         "v23 forced %s lane(s) predicted bit-exact",
                         lane_env[li]);
                CHECK(len > 0 &&
                          zvx_codec23_decode_frame(coded, len, prev,
                                                   dec, w, h) == 0 &&
                          memcmp(px, dec, raw) == 0,
                      name);
            }
            unsetenv("ZVX_LANES");
        }
        free(px);
        free(prev);
        free(dec);
        free(coded);
    }

    /* Forced sign scheme 8: scheme-field sign bits = 3 and
     * ext bit 6 set; round-trips; ext bit 6 with another
     * sign field is rejected. */
    {
        const uint32_t w = 321, h = 241;
        size_t raw = (size_t)w * h * 3;
        uint8_t *px = (uint8_t *)malloc(raw);
        uint8_t *prev = (uint8_t *)malloc(raw);
        uint8_t *dec = (uint8_t *)malloc(raw);
        size_t max_coded = zvx_codec23_max_size(w, h);
        uint8_t *coded = (uint8_t *)malloc(max_coded);
        size_t len = 0;
        CHECK(px != NULL && prev != NULL && dec != NULL &&
                  coded != NULL,
              "v23 sign8 setup");
        if (px != NULL && prev != NULL && dec != NULL &&
            coded != NULL) {
            unsigned field;
            uint32_t xs, ys, sd;
            sd = 12345u;
            for (ys = 0; ys < h; ys++)
                for (xs = 0; xs < w; xs++) {
                    size_t d = ((size_t)ys * w + xs) * 3;
                    sd = sd * 1664525u + 1013904223u;
                    px[d] = (uint8_t)((sd >> 24) % 64 +
                                      ((xs + ys) % 2) * 100);
                    sd = sd * 1664525u + 1013904223u;
                    px[d + 1] = (uint8_t)((sd >> 24) % 64 +
                                          ((xs / 8) % 2) * 80);
                    sd = sd * 1664525u + 1013904223u;
                    px[d + 2] = (uint8_t)((sd >> 24) % 64 +
                                          ((ys / 8) % 2) * 80);
                }
            setenv("ZVX_SCHEME", "4,8,7,0", 1);
            len = zvx_codec23_encode_frame(px, NULL, 1, w, h,
                                           coded, max_coded);
            field = len > 4 ? (unsigned)coded[1] |
                                  ((unsigned)coded[2] << 8)
                            : 0;
            CHECK(len > 4 && (coded[0] & 0x8c) == 0x8c &&
                      (field & 7u) == 4u &&
                      ((field >> 3) & 7u) == 3u &&
                      ((field >> 6) & 7u) == 7u &&
                      (coded[3] & 0x40) != 0,
                  "v23 forced sign8 field + ext bit 6");
            CHECK(len > 0 &&
                      zvx_codec23_decode_frame(coded, len, NULL,
                                               dec, w, h) == 0 &&
                      memcmp(px, dec, raw) == 0,
                  "v23 forced sign8 keyframe bit-exact");
            memcpy(prev, px, raw);
            px[0] ^= 1;
            len = zvx_codec23_encode_frame(px, prev, 0, w, h,
                                           coded, max_coded);
            CHECK(len > 0 &&
                      zvx_codec23_decode_frame(coded, len, prev,
                                               dec, w, h) == 0 &&
                      memcmp(px, dec, raw) == 0,
                  "v23 forced sign8 predicted bit-exact");
            unsetenv("ZVX_SCHEME");
            /* ext bit 6 with sign field != 3 is corrupt. */
            memcpy(px, prev, raw);
            setenv("ZVX_SCHEME", "4,8,7,0", 1);
            len = zvx_codec23_encode_frame(px, NULL, 1, w, h,
                                           coded, max_coded);
            unsetenv("ZVX_SCHEME");
            if (len > 4 && (coded[3] & 0x40) != 0) {
                coded[1] = (uint8_t)((coded[1] & ~0x38u) |
                                     (2u << 3));
                CHECK(zvx_codec23_decode_frame(coded, len, NULL,
                                               dec, w, h) != 0,
                      "v23 ext bit 6 with sign field 2 rejected");
            }
        }
        free(px);
        free(prev);
        free(dec);
        free(coded);
    }

    /* Old-mode EG dk=-2 (old-field EG choice 3) is chosen
     * by exact costing on smooth predicted content and
     * round-trips. */
    {
        const uint32_t w = 320, h = 240;
        size_t raw = (size_t)w * h * 3;
        uint8_t *px = (uint8_t *)malloc(raw);
        uint8_t *prev = (uint8_t *)malloc(raw);
        uint8_t *dec = (uint8_t *)malloc(raw);
        size_t max_coded = zvx_codec23_max_size(w, h);
        uint8_t *coded = (uint8_t *)malloc(max_coded);
        int f, eg_m2 = 0, old_frames = 0, ok = 1;
        CHECK(px != NULL && prev != NULL && dec != NULL &&
                  coded != NULL,
              "v23 old EG setup");
        if (px != NULL && prev != NULL && dec != NULL &&
            coded != NULL) {
            fill_v16_content(prev, w, h, 0, 0);
            setenv("ZVX_OLD_EG", "-2", 1);
            for (f = 0; f < 30; f++) {
                size_t len;
                fill_v16_content(px, w, h, 0, f);
                len = zvx_codec23_encode_frame(
                    px, f == 0 ? NULL : prev, f == 0, w, h,
                    coded, max_coded);
                if (len == 0 ||
                    zvx_codec23_decode_frame(
                        coded, len, f == 0 ? NULL : prev, dec,
                        w, h) != 0 ||
                    memcmp(px, dec, raw) != 0)
                    ok = 0;
                if (len > 1 && (coded[0] & 0x04) == 0) {
                    old_frames++;
                    if ((coded[0] & 0x08) != 0 &&
                        ((coded[1] >> 3) & 0x03) == 3)
                        eg_m2++;
                }
                memcpy(prev, px, raw);
            }
            unsetenv("ZVX_OLD_EG");
            CHECK(ok, "v23 smooth sequence bit-exact");
            CHECK(old_frames > 0, "v23 smooth sequence old mode");
            CHECK(eg_m2 > 0,
                  "v23 old EG dk=-2 field written + decoded");
        }
        free(px);
        free(prev);
        free(dec);
        free(coded);
    }
}


/* Container v25 coded audio: exact-choice coded vs PCM frames,
 * index round-trip with coded flag, bit-exact expansion. */
static void test_coded_audio(void)
{
    zvx_video_info vi, vi2;
    zvx_audio_info ai, ai2;
    zvx_container_state ws, rs;
    zvx_index_entry entries[3];
    zvx_index_entry *back = NULL;
    zvx_chapter *chapters = NULL;
    size_t nback = 0, nch = 0;
    FILE *f;
    int has_audio, version, rc, coded = -1, i;
    uint32_t plen = 0;
    static uint8_t sine_pcm[4096 * 4];
    static uint8_t noise_pcm[4096 * 4];
    unsigned rng = 999;

    memset(&vi, 0, sizeof(vi));
    vi.width = 64; vi.height = 48; vi.fps_num = 30; vi.fps_den = 1;
    vi.color = ZVX_COLOR_RGB; vi.bit_depth = 8;
    memset(&ai, 0, sizeof(ai));
    ai.sample_rate = 44100; ai.channels = 2; ai.bits_per_sample = 16;
    for (i = 0; i < 4096; i++) {
        int v = (int)(12000 * ((i % 100) - 50) / 50);
        sine_pcm[i * 4] = (uint8_t)v;
        sine_pcm[i * 4 + 1] = (uint8_t)(v >> 8);
        sine_pcm[i * 4 + 2] = (uint8_t)v;
        sine_pcm[i * 4 + 3] = (uint8_t)(v >> 8);
    }
    for (i = 0; i < 4096 * 4; i++) {
        rng = rng * 1664525u + 1013904223u;
        noise_pcm[i] = (uint8_t)(rng >> 24);
    }
    f = tmpfile();
    CHECK(f != NULL, "v25 audio: tmpfile");
    if (f == NULL)
        return;
    CHECK(zvx_write_header(f, &vi, &ai) == ZVX_OK,
          "v25 audio: header written");
    zvx_container_state_init(&ws, 45);
    entries[0].frame_no = 0;
    entries[0].offset = (uint64_t)ftell(f);
    entries[0].type = 'V'; entries[0].keyframe = 1;
    entries[0].coded = 0;
    rc = zvx_write_frame_header_ex(f, &ws, 'V', 0, 3);
    CHECK(rc == ZVX_OK && fwrite("vid", 1, 3, f) == 3,
          "v25 audio: video frame written");
    entries[0].payload_len = 3;
    entries[1].frame_no = 0;
    entries[1].offset = (uint64_t)ftell(f);
    entries[1].type = 'A'; entries[1].keyframe = 0;
    rc = zvx_write_audio_frame(f, &ws, &ai, 0, sine_pcm,
                               sizeof(sine_pcm), &coded, &plen);
    CHECK(rc == ZVX_OK && coded == 1 && plen < sizeof(sine_pcm),
          "v25 audio: smooth frame coded smaller");
    entries[1].payload_len = plen;
    entries[1].coded = (uint8_t)coded;
    entries[2].frame_no = 1;
    entries[2].offset = (uint64_t)ftell(f);
    entries[2].type = 'A'; entries[2].keyframe = 0;
    rc = zvx_write_audio_frame(f, &ws, &ai, 1, noise_pcm,
                               sizeof(noise_pcm), &coded, &plen);
    CHECK(rc == ZVX_OK && plen <= sizeof(noise_pcm),
          "v25 audio: noise frame never regresses");
    entries[2].payload_len = plen;
    entries[2].coded = (uint8_t)coded;
    CHECK(zvx_write_index_ex(f, entries, 3, NULL, 0, 45) == 0,
          "v25 audio: packed index written");
    rewind(f);
    rc = zvx_read_header_ex(f, &vi2, &ai2, &has_audio, &version);
    CHECK(rc == ZVX_OK && version == 45 && has_audio,
          "v25 audio: header reads back");
    zvx_container_state_init(&rs, version);
    for (i = 0; i < 3; i++) {
        uint8_t type;
        uint32_t frame_no;
        uint8_t *payload = NULL;
        size_t payload_len = 0;
        rc = zvx_read_frame_ex(f, &rs, &type, &frame_no,
                               &payload, &payload_len);
        CHECK(rc == ZVX_OK && type == entries[i].type &&
                  frame_no == entries[i].frame_no &&
                  payload_len == entries[i].payload_len &&
                  rs.last_audio_coded == entries[i].coded,
              "v25 audio: frame header round-trip");
        if (type == 'A' && rs.last_audio_coded) {
            static uint8_t pcm_out[4096 * 4];
            size_t pcm_len = 0;
            rc = zvx_decode_audio_payload(payload, payload_len,
                                          &ai2, pcm_out,
                                          sizeof(pcm_out),
                                          &pcm_len);
            CHECK(rc == ZVX_OK && pcm_len == sizeof(sine_pcm) &&
                      memcmp(pcm_out, sine_pcm, pcm_len) == 0,
                  "v25 audio: coded payload bit-exact");
            payload[2] ^= 0xff;
            rc = zvx_decode_audio_payload(payload, payload_len,
                                          &ai2, pcm_out,
                                          sizeof(pcm_out),
                                          &pcm_len);
            CHECK(rc != ZVX_OK ||
                      memcmp(pcm_out, sine_pcm,
                             sizeof(sine_pcm)) != 0,
                  "v25 audio: corrupt payload handled");
        }
        free(payload);
    }
    CHECK(zvx_read_index(f, &back, &nback, &chapters, &nch) == 0 &&
              nback == 3 && back[1].coded == 1 &&
              back[1].type == 'A' && back[0].coded == 0,
          "v25 audio: index coded flag round-trip");
    free(back);
    fclose(f);

    /* Regression (review F1): quiet-then-loud mono frame. The
     * loud partition's optimal Rice k exceeds 15; partition ks
     * are stored as nibbles, so the search must cap at 15 or
     * the coded frame is written undecodable. */
    {
        static uint8_t ql_pcm[4096 * 2];
        static uint8_t ql_out[4096 * 2];
        zvx_audio_info mai;
        uint8_t *payload = NULL;
        size_t payload_len = 0, pcm_len = 0;
        uint8_t type;
        uint32_t frame_no;
        memset(&mai, 0, sizeof(mai));
        mai.sample_rate = 44100; mai.channels = 1;
        mai.bits_per_sample = 16;
        for (i = 0; i < 2048; i++) {
            int v = (int)(30 * ((i % 100) - 50) / 50);
            ql_pcm[i * 2] = (uint8_t)v;
            ql_pcm[i * 2 + 1] = (uint8_t)(v >> 8);
        }
        for (i = 2048; i < 4096; i++) {
            rng = rng * 1664525u + 1013904223u;
            ql_pcm[i * 2] = (uint8_t)(rng >> 16);
            ql_pcm[i * 2 + 1] = (uint8_t)(rng >> 24);
        }
        f = tmpfile();
        CHECK(f != NULL, "v25 audio ql: tmpfile");
        if (f == NULL)
            return;
        CHECK(zvx_write_header(f, &vi, &mai) == ZVX_OK,
              "v25 audio ql: header");
        zvx_container_state_init(&ws, 45);
        rc = zvx_write_audio_frame(f, &ws, &mai, 0, ql_pcm,
                                   sizeof(ql_pcm), &coded, &plen);
        CHECK(rc == ZVX_OK && plen <= sizeof(ql_pcm),
              "v25 audio ql: written, never regresses");
        rewind(f);
        rc = zvx_read_header_ex(f, &vi2, &ai2, &has_audio,
                                &version);
        CHECK(rc == ZVX_OK && version == 45,
              "v25 audio ql: header back");
        zvx_container_state_init(&rs, version);
        rc = zvx_read_frame_ex(f, &rs, &type, &frame_no,
                               &payload, &payload_len);
        CHECK(rc == ZVX_OK && type == 'A' &&
                  rs.last_audio_coded == coded,
              "v25 audio ql: frame back");
        if (rc == ZVX_OK && rs.last_audio_coded) {
            rc = zvx_decode_audio_payload(payload, payload_len,
                                          &ai2, ql_out,
                                          sizeof(ql_out),
                                          &pcm_len);
            CHECK(rc == ZVX_OK && pcm_len == sizeof(ql_pcm) &&
                      memcmp(ql_out, ql_pcm, pcm_len) == 0,
                  "v25 audio ql: coded payload bit-exact");
        } else if (rc == ZVX_OK) {
            CHECK(payload_len == sizeof(ql_pcm) &&
                      memcmp(payload, ql_pcm, payload_len) == 0,
                  "v25 audio ql: PCM payload bit-exact");
        }
        free(payload);
        fclose(f);
    }
}



/* Container v26 (v0.49): coded audio payload v2 (left/side,
 * right/side, context Rice) and packed framing + coded audio
 * for HDR/alpha. Video-only and zvx_write_header files keep
 * the v25/v3 form. */
static void v26_put_sample(uint8_t *pcm, size_t idx, int chans,
                           int bps, int c, int32_t v)
{
    uint8_t *p = pcm + (idx * (size_t)chans + (size_t)c) * (size_t)bps;
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    if (bps == 3)
        p[2] = (uint8_t)(v >> 16);
}

/* Write one v26 file (dummy video payload) with one audio
 * frame, read it back, expand and compare bit-exact. */
static void v26_audio_roundtrip(const char *name,
                                const zvx_audio_info *ai,
                                const uint8_t *pcm, size_t pcm_len,
                                int expect_coded)
{
    zvx_video_info vi, vi2;
    zvx_audio_info ai2;
    zvx_container_state ws, rs;
    zvx_index_entry entries[2];
    zvx_index_entry *back = NULL;
    zvx_chapter *chapters = NULL;
    size_t nback = 0, nch = 0;
    FILE *f;
    int has_audio, version, rc, coded = -1;
    uint32_t plen = 0;
    uint8_t type, *payload = NULL;
    uint32_t frame_no;
    size_t payload_len = 0;
    char label[128];

    memset(&vi, 0, sizeof(vi));
    vi.width = 64; vi.height = 48; vi.fps_num = 30; vi.fps_den = 1;
    vi.color = ZVX_COLOR_RGB; vi.bit_depth = 8;
    f = tmpfile();
    snprintf(label, sizeof(label), "v26 %s: tmpfile", name);
    CHECK(f != NULL, label);
    if (f == NULL)
        return;
    snprintf(label, sizeof(label), "v26 %s: header", name);
    CHECK(zvx_write_header_ex(f, &vi, ai, 26) == ZVX_OK, label);
    zvx_container_state_init(&ws, 26);
    entries[0].frame_no = 0;
    entries[0].offset = (uint64_t)ftell(f);
    entries[0].type = 'V'; entries[0].keyframe = 1;
    entries[0].coded = 0; entries[0].payload_len = 3;
    rc = zvx_write_frame_header_ex(f, &ws, 'V', 0, 3);
    if (rc == ZVX_OK && fwrite("vid", 1, 3, f) != 3)
        rc = -1;
    entries[1].frame_no = 0;
    entries[1].offset = (uint64_t)ftell(f);
    entries[1].type = 'A'; entries[1].keyframe = 0;
    rc = zvx_write_audio_frame(f, &ws, ai, 0, pcm, pcm_len,
                               &coded, &plen);
    snprintf(label, sizeof(label), "v26 %s: audio written", name);
    CHECK(rc == ZVX_OK, label);
    if (expect_coded >= 0) {
        snprintf(label, sizeof(label), "v26 %s: coded=%d", name,
                 expect_coded);
        CHECK(coded == expect_coded, label);
    }
    snprintf(label, sizeof(label), "v26 %s: never regresses", name);
    CHECK(plen <= pcm_len, label);
    entries[1].payload_len = plen;
    entries[1].coded = (uint8_t)coded;
    snprintf(label, sizeof(label), "v26 %s: packed index", name);
    CHECK(zvx_write_index_ex(f, entries, 2, NULL, 0, 26) == 0,
          label);
    rewind(f);
    rc = zvx_read_header_ex(f, &vi2, &ai2, &has_audio, &version);
    snprintf(label, sizeof(label), "v26 %s: header back", name);
    CHECK(rc == ZVX_OK && version == 26 && has_audio &&
              ai2.channels == ai->channels &&
              ai2.bits_per_sample == ai->bits_per_sample,
          label);
    zvx_container_state_init(&rs, version);
    rc = zvx_read_frame_ex(f, &rs, &type, &frame_no, &payload,
                           &payload_len);
    free(payload);
    payload = NULL;
    rc = zvx_read_frame_ex(f, &rs, &type, &frame_no, &payload,
                           &payload_len);
    snprintf(label, sizeof(label), "v26 %s: frame back", name);
    CHECK(rc == ZVX_OK && type == 'A' &&
              rs.last_audio_coded == coded &&
              payload_len == plen,
          label);
    if (rc == ZVX_OK && rs.last_audio_coded) {
        uint8_t *out = (uint8_t *)malloc(pcm_len);
        size_t out_len = 0;
        rc = zvx_decode_audio_payload(payload, payload_len, &ai2,
                                      out, pcm_len, &out_len);
        snprintf(label, sizeof(label), "v26 %s: bit-exact", name);
        CHECK(rc == ZVX_OK && out_len == pcm_len &&
                  memcmp(out, pcm, pcm_len) == 0,
              label);
        free(out);
    } else if (rc == ZVX_OK) {
        snprintf(label, sizeof(label), "v26 %s: PCM bit-exact",
                 name);
        CHECK(payload_len == pcm_len &&
                  memcmp(payload, pcm, pcm_len) == 0,
              label);
    }
    free(payload);
    snprintf(label, sizeof(label), "v26 %s: index coded flag",
             name);
    CHECK(zvx_read_index(f, &back, &nback, &chapters, &nch) == 0 &&
              nback == 2 && back[1].coded == coded &&
              back[1].type == 'A',
          label);
    free(back);
    fclose(f);
}


/* Payload v3 adaptive arithmetic (encode level 2): round-trip
 * through the internal audio API, never larger than the
 * level-1 payload, and corrupt v3 headers rejected. The
 * container wiring for v3 is the caller's job; here the
 * payload itself is exercised. */
static void test_audio_v3(void)
{
    zvx_audio_info ai;
    static uint8_t pcm[16384 * 3 * 3];
    static uint8_t out1[sizeof(pcm) + 4096];
    static uint8_t out2[sizeof(pcm) + 4096];
    static uint8_t out3[sizeof(pcm) + 4096];
    static uint8_t out4[sizeof(pcm) + 4096];
    static uint8_t dec[sizeof(pcm)];
    unsigned rng = 777;
    int i, c, cfg;
    static const struct { int chans, bits, n, kind; } cfgs[] = {
        { 2, 16, 16384, 0 }, /* smooth correlated stereo */
        { 2, 16, 4096, 1 },  /* quiet then loud */
        { 1, 16, 4096, 0 },  /* mono smooth */
        { 3, 16, 4096, 0 },  /* 3-channel smooth */
        { 2, 24, 4096, 0 },  /* 24-bit smooth */
        { 2, 16, 4096, 2 },  /* noise: must not regress */
        { 2, 16, 7, 0 },     /* tiny */
        { 2, 16, 1, 3 },     /* single sample extremes */
        { 2, 16, 4096, 4 },  /* constant */
    };
    memset(&ai, 0, sizeof(ai));
    ai.sample_rate = 44100;
    for (cfg = 0; cfg < (int)(sizeof(cfgs) / sizeof(cfgs[0]));
         cfg++) {
        size_t plen, w1, w2, w3, w4, need;
        char name[64];
        ai.channels = (uint16_t)cfgs[cfg].chans;
        ai.bits_per_sample = (uint8_t)cfgs[cfg].bits;
        plen = (size_t)cfgs[cfg].n * cfgs[cfg].chans *
               (cfgs[cfg].bits / 8);
        for (i = 0; i < cfgs[cfg].n; i++)
            for (c = 0; c < cfgs[cfg].chans; c++) {
                int32_t v;
                int scale = cfgs[cfg].bits == 24 ? 256 : 1;
                switch (cfgs[cfg].kind) {
                case 0:
                    v = (int32_t)((9000 - c * 1000) *
                                  ((i % 200) - 100) / 100) +
                        (int32_t)(2000 * ((i % 57) - 28) / 28);
                    break;
                case 1:
                    if (i < cfgs[cfg].n / 2) {
                        v = (int32_t)(30 * ((i % 100) - 50) / 50);
                    } else {
                        rng = rng * 1664525u + 1013904223u;
                        v = (int32_t)(rng >> 16) - 32768;
                    }
                    break;
                case 2:
                    rng = rng * 1664525u + 1013904223u;
                    v = (int32_t)(rng >> 16) - 32768;
                    break;
                case 3:
                    v = c == 0 ? -32768 : 32767;
                    break;
                default:
                    v = 1000 - c * 500;
                    break;
                }
                v26_put_sample(pcm, (size_t)i, cfgs[cfg].chans,
                               cfgs[cfg].bits / 8, c, v * scale);
            }
        w1 = zvx_audio_encode_ex(pcm, plen, &ai, out1,
                                 sizeof(out1), 1);
        w2 = zvx_audio_encode_ex(pcm, plen, &ai, out2,
                                 sizeof(out2), 2);
        snprintf(name, sizeof(name), "v3 cfg%d no-regress", cfg);
        CHECK(w2 != 0 && (w1 == 0 || w2 <= w1), name);
        /* Payload v4 (level 3): never larger than level 2,
         * round-trips bit-exact. */
        w3 = zvx_audio_encode_ex(pcm, plen, &ai, out3,
                                 sizeof(out3), 3);
        snprintf(name, sizeof(name), "v4 cfg%d no-regress", cfg);
        CHECK(w3 != 0 && w3 <= w2, name);
        need = zvx_audio_decoded_size(out3, w3, &ai);
        snprintf(name, sizeof(name), "v4 cfg%d roundtrip", cfg);
        CHECK(need == plen &&
                  zvx_audio_decode(out3, w3, &ai, dec, need) == 0 &&
                  memcmp(dec, pcm, plen) == 0,
              name);
        /* Payload v5 (level 4): never larger than level 3,
         * round-trips bit-exact. */
        w4 = zvx_audio_encode_ex(pcm, plen, &ai, out4,
                                 sizeof(out4), 4);
        snprintf(name, sizeof(name), "v5 cfg%d no-regress", cfg);
        CHECK(w4 != 0 && w4 <= w3, name);
        need = zvx_audio_decoded_size(out4, w4, &ai);
        snprintf(name, sizeof(name), "v5 cfg%d roundtrip", cfg);
        CHECK(need == plen &&
                  zvx_audio_decode(out4, w4, &ai, dec, need) == 0 &&
                  memcmp(dec, pcm, plen) == 0,
              name);
        need = zvx_audio_decoded_size(out2, w2, &ai);
        snprintf(name, sizeof(name), "v3 cfg%d roundtrip", cfg);
        CHECK(need == plen &&
                  zvx_audio_decode(out2, w2, &ai, dec, need) == 0 &&
                  memcmp(dec, pcm, plen) == 0,
              name);
        if (cfg == 0) {
            /* Smooth stereo must actually pick payload v3
             * and beat the v2 payload by a wide margin. */
            CHECK(w2 > 0 && (out2[0] & 0xc0u) == 0xc0u &&
                      ((out2[0] >> 4) & 3u) == 2u,
                  "v3: adaptive header emitted");
            CHECK(w1 > 0 && w2 < w1 * 3 / 4,
                  "v3: adaptive beats v2 payload");
            /* Corrupt v3 headers: entropy != 2, p != 0,
             * entropy 2 without bit 6, truncated stream. */
            {
                uint8_t save = out2[0];
                out2[0] = (uint8_t)((save & 0xcfu) | (1u << 4));
                CHECK(zvx_audio_decode(out2, w2, &ai, dec,
                                       plen) != 0,
                      "v3: entropy 1 with bit6 rejected");
                out2[0] = (uint8_t)(save | (1u << 2));
                CHECK(zvx_audio_decode(out2, w2, &ai, dec,
                                       plen) != 0,
                      "v3: partition order rejected");
                out2[0] = (uint8_t)(save & ~0x40u);
                CHECK(zvx_audio_decode(out2, w2, &ai, dec,
                                       plen) != 0,
                      "v3: entropy 2 without bit6 rejected");
                out2[0] = save;
                CHECK(zvx_audio_decode(out2, w2 - 1, &ai, dec,
                                       plen) != 0,
                      "v3: truncated payload rejected");
            }
            /* Small out_cap sweep at level 2: fail cleanly
             * (0) or return a payload that fits and
             * decodes; never write past the cap. */
            {
                static uint8_t small[512];
                size_t cap;
                int ok = 1;
                for (cap = 0; cap <= sizeof(small); cap++) {
                    size_t w = zvx_audio_encode_ex(
                        pcm, plen, &ai, small, cap, 2);
                    if (w > cap)
                        ok = 0;
                    if (w != 0 &&
                        (zvx_audio_decoded_size(small, w,
                                                &ai) != plen ||
                         zvx_audio_decode(small, w, &ai, dec,
                                          plen) != 0 ||
                         memcmp(dec, pcm, plen) != 0))
                        ok = 0;
                }
                CHECK(ok, "v3: small-cap sweep clean");
            }
            /* Payload v4 on smooth stereo: refined contexts
             * must win and emit entropy mode 3; corrupt
             * mode-3 headers rejected; level-3 small-cap
             * sweep clean. */
            CHECK(w3 > 0 && (out3[0] & 0xc0u) == 0xc0u &&
                      ((out3[0] >> 4) & 3u) == 3u &&
                      ((out3[0] >> 2) & 3u) == 0u,
                  "v4: refined header emitted");
            CHECK(w3 < w2, "v4: refined beats v3 payload");
            {
                uint8_t save = out3[0];
                out3[0] = (uint8_t)(save & ~0x40u);
                CHECK(zvx_audio_decode(out3, w3, &ai, dec,
                                       plen) != 0,
                      "v4: entropy 3 without bit6 rejected");
                out3[0] = (uint8_t)(save | (1u << 2));
                CHECK(zvx_audio_decode(out3, w3, &ai, dec,
                                       plen) != 0,
                      "v4: partition order rejected");
                out3[0] = save;
                CHECK(zvx_audio_decode(out3, w3 - 1, &ai, dec,
                                       plen) != 0,
                      "v4: truncated payload rejected");
            }
            {
                /* Sweep caps around the real payload size
                 * (w3 is ~2.4 KB here, so a 0..512 sweep
                 * would never succeed) with a canary past
                 * the cap. */
                static uint8_t small[8192];
                size_t cap;
                int ok = 1;
                for (cap = w3 > 600 ? w3 - 600 : 0;
                     cap <= w3 + 8 && cap + 64 <= sizeof(small);
                     cap += cap < w3 - 8 ? 7 : 1) {
                    size_t w, j;
                    memset(small, 0xa5, sizeof(small));
                    w = zvx_audio_encode_ex(pcm, plen, &ai,
                                            small, cap, 3);
                    if (w > cap)
                        ok = 0;
                    for (j = cap; j < cap + 64; j++)
                        if (small[j] != 0xa5)
                            ok = 0;
                    if (w != 0 &&
                        (zvx_audio_decoded_size(small, w,
                                                &ai) != plen ||
                         zvx_audio_decode(small, w, &ai, dec,
                                          plen) != 0 ||
                         memcmp(dec, pcm, plen) != 0))
                        ok = 0;
                }
                CHECK(ok, "v4: small-cap sweep clean");
            }
            /* Payload v5 on smooth stereo: mode 4 must win
             * and emit the v5 header (bits 7+6, partition
             * field 1, entropy field 3); corrupt v5 headers
             * rejected; level-4 small-cap sweep clean. */
            CHECK(w4 > 0 && (out4[0] & 0xc0u) == 0xc0u &&
                      ((out4[0] >> 2) & 3u) == 1u &&
                      ((out4[0] >> 4) & 3u) == 3u,
                  "v5: mode-4 header emitted");
            CHECK(w4 < w3, "v5: mode 4 beats v4 payload");
            {
                uint8_t save = out4[0];
                out4[0] = (uint8_t)((save & 0xf3u) | (2u << 2));
                CHECK(zvx_audio_decode(out4, w4, &ai, dec,
                                       plen) != 0,
                      "v5: partition field 2 rejected");
                out4[0] = (uint8_t)((save & 0xcfu) | (2u << 4));
                CHECK(zvx_audio_decode(out4, w4, &ai, dec,
                                       plen) != 0,
                      "v5: entropy 2 with p=1 rejected");
                out4[0] = (uint8_t)(save & ~0x40u);
                CHECK(zvx_audio_decode(out4, w4, &ai, dec,
                                       plen) != 0,
                      "v5: header without bit6 rejected");
                out4[0] = save;
                CHECK(zvx_audio_decode(out4, w4 - 1, &ai, dec,
                                       plen) != 0,
                      "v5: truncated payload rejected");
            }
            {
                static uint8_t small[8192];
                size_t cap;
                int ok = 1;
                for (cap = w4 > 600 ? w4 - 600 : 0;
                     cap <= w4 + 8 && cap + 64 <= sizeof(small);
                     cap += cap < w4 - 8 ? 7 : 1) {
                    size_t w, j;
                    memset(small, 0xa5, sizeof(small));
                    w = zvx_audio_encode_ex(pcm, plen, &ai,
                                            small, cap, 4);
                    if (w > cap)
                        ok = 0;
                    for (j = cap; j < cap + 64; j++)
                        if (small[j] != 0xa5)
                            ok = 0;
                    if (w != 0 &&
                        (zvx_audio_decoded_size(small, w,
                                                &ai) != plen ||
                         zvx_audio_decode(small, w, &ai, dec,
                                          plen) != 0 ||
                         memcmp(dec, pcm, plen) != 0))
                        ok = 0;
                }
                CHECK(ok, "v5: small-cap sweep clean");
            }
            /* Corrupt type-6 (long LPC) payloads, mono:
             * header 0xf4 = v5, 16 samples. Order/shift out
             * of range, k != 0, type 6 outside mode 4 and
             * truncated coefficients must all reject. */
            {
                static const uint8_t bad[][9] = {
                    { 0xf4,16,6,64,13,0,0,0,0 },  /* order 65 */
                    { 0xf4,16,6,0,7,0,0,0,0 },    /* shift 7 */
                    { 0xf4,16,6,0,16,0,0,0,0 },   /* shift 16 */
                    { 0xf4,16,0x0e,0,13,0,0,0,0 },/* k != 0 */
                    { 0xe0,16,6,0,13,0,0,0,0 },   /* mode 3 */
                    { 0xf4,16,6,15,13,0,0,0,0 },  /* trunc. */
                    { 0xf8,16,0,0,0,0,0,0,0 },    /* p = 2 */
                };
                zvx_audio_info mai;
                uint8_t mout[64];
                size_t bi;
                int ok = 1;
                memset(&mai, 0, sizeof(mai));
                mai.sample_rate = 44100; mai.channels = 1;
                mai.bits_per_sample = 16;
                for (bi = 0; bi < sizeof(bad) / sizeof(bad[0]);
                     bi++)
                    if (zvx_audio_decode(bad[bi], 9, &mai, mout,
                                         sizeof(mout)) == 0)
                        ok = 0;
                CHECK(ok, "v5: corrupt type-6 rejected");
            }
        }
    }
}

static void test_v26_audio(void)
{
    zvx_video_info vi;
    zvx_audio_info ai;
    static uint8_t pcm[8192 * 3 * 3];
    uint32_t plen27 = 0, plen28 = 0;
    unsigned rng = 4242;
    int i, c;

    memset(&vi, 0, sizeof(vi));
    vi.width = 64; vi.height = 48; vi.fps_num = 30; vi.fps_den = 1;
    vi.color = ZVX_COLOR_RGB; vi.bit_depth = 8;
    memset(&ai, 0, sizeof(ai));
    ai.sample_rate = 44100; ai.channels = 2;
    ai.bits_per_sample = 16;

    /* Version selection: 45 with audio for every video
     * type, video-only 32 (8-bit RGB) / 3 (HDR/alpha). */
    CHECK(zvx_container_version_for_stream(&vi, &ai) == 45,
          "v45: version_for_stream RGB+audio");
    CHECK(zvx_container_version_for_stream(&vi, NULL) == 32,
          "v45: version_for_stream RGB only");
    vi.bit_depth = 10;
    CHECK(zvx_container_version_for_stream(&vi, &ai) == 45,
          "v45: version_for_stream HDR+audio");
    CHECK(zvx_container_version_for_stream(&vi, NULL) == 3,
          "v45: version_for_stream HDR only");
    CHECK(zvx_container_version_for(&vi) == 3,
          "v45: version_for unchanged HDR");
    vi.bit_depth = 8;
    vi.has_alpha = 1;
    CHECK(zvx_container_version_for_stream(&vi, &ai) == 45,
          "v45: version_for_stream alpha+audio");
    CHECK(zvx_container_version_for_stream(&vi, NULL) == 3,
          "v45: version_for_stream alpha only");
    vi.has_alpha = 0;
    {
        FILE *f = tmpfile();
        CHECK(f != NULL &&
                  zvx_write_header_ex(f, &vi, &ai, 24) != ZVX_OK &&
                  zvx_write_header_ex(f, &vi, &ai, 46) != ZVX_OK,
              "v45: write_header_ex rejects other versions");
        if (f != NULL)
            fclose(f);
    }

    /* Correlated stereo: R = L + small wiggle (left/side). */
    for (i = 0; i < 4096; i++) {
        int32_t l = (int32_t)(9000 * ((i % 200) - 100) / 100) +
                    (int32_t)(4000 * ((i % 57) - 28) / 28);
        v26_put_sample(pcm, (size_t)i, 2, 2, 0, l);
        v26_put_sample(pcm, (size_t)i, 2, 2, 1,
                       l + (int32_t)(300 * ((i % 31) - 15) / 15));
    }
    v26_audio_roundtrip("corr stereo", &ai, pcm, 4096 * 4, 1);

    /* Container v27: same stream, payload v3 exact choice --
     * coded, never larger than PCM, header/index/read back. */
    {
        FILE *f = tmpfile();
        zvx_container_state ws, rs;
        zvx_video_info vi2;
        zvx_audio_info ai2;
        zvx_index_entry entries[2];
        int coded = 0, has_audio = 0, version = 0, rc;
        uint32_t plen = 0, frame_no = 0;
        uint8_t type = 0, *payload = NULL;
        size_t payload_len = 0;
        memset(entries, 0, sizeof(entries));
        zvx_container_state_init(&ws, 27);
        rc = f != NULL ? zvx_write_header_ex(f, &vi, &ai, 27)
                       : ZVX_ERR_IO;
        entries[0].frame_no = 0;
        entries[0].offset = f != NULL ? (uint64_t)ftell(f) : 0;
        entries[0].type = 'V'; entries[0].keyframe = 1;
        entries[0].payload_len = 3;
        if (rc == ZVX_OK)
            rc = zvx_write_frame_header_ex(f, &ws, 'V', 0, 3);
        if (rc == ZVX_OK && fwrite("vid", 1, 3, f) != 3)
            rc = -1;
        entries[1].frame_no = 0;
        entries[1].offset = f != NULL ? (uint64_t)ftell(f) : 0;
        entries[1].type = 'A';
        if (rc == ZVX_OK)
            rc = zvx_write_audio_frame(f, &ws, &ai, 0, pcm,
                                       4096 * 4, &coded, &plen);
        CHECK(rc == ZVX_OK && coded == 1 && plen <= 4096 * 4,
              "v27: audio coded, never regresses");
        plen27 = plen;
        entries[1].payload_len = plen;
        entries[1].coded = (uint8_t)coded;
        CHECK(f != NULL &&
                  zvx_write_index_ex(f, entries, 2, NULL, 0,
                                     27) == 0,
              "v27: packed index");
        if (f != NULL) {
            uint8_t *out = (uint8_t *)malloc(4096 * 4);
            size_t out_len = 0;
            rewind(f);
            rc = zvx_read_header_ex(f, &vi2, &ai2, &has_audio,
                                    &version);
            CHECK(rc == ZVX_OK && version == 27 && has_audio,
                  "v27: header back");
            zvx_container_state_init(&rs, version);
            rc = zvx_read_frame_ex(f, &rs, &type, &frame_no,
                                   &payload, &payload_len);
            free(payload);
            payload = NULL;
            rc = zvx_read_frame_ex(f, &rs, &type, &frame_no,
                                   &payload, &payload_len);
            CHECK(rc == ZVX_OK && type == 'A' &&
                      rs.last_audio_coded == 1 &&
                      payload_len == plen,
                  "v27: frame back");
            rc = zvx_decode_audio_payload(payload, payload_len,
                                          &ai2, out, 4096 * 4,
                                          &out_len);
            CHECK(rc == ZVX_OK && out_len == 4096 * 4 &&
                      memcmp(out, pcm, 4096 * 4) == 0,
                  "v27: bit-exact");
            free(out);
            free(payload);
            fclose(f);
        }
    }

    /* Container v28: same stream, payload v4 exact choice --
     * coded, never larger than PCM, header/index/read back. */
    {
        FILE *f = tmpfile();
        zvx_container_state ws, rs;
        zvx_video_info vi2;
        zvx_audio_info ai2;
        zvx_index_entry entries[2];
        int coded = 0, has_audio = 0, version = 0, rc;
        uint32_t plen = 0, frame_no = 0;
        uint8_t type = 0, *payload = NULL;
        size_t payload_len = 0;
        memset(entries, 0, sizeof(entries));
        zvx_container_state_init(&ws, 28);
        rc = f != NULL ? zvx_write_header_ex(f, &vi, &ai, 28)
                       : ZVX_ERR_IO;
        entries[0].frame_no = 0;
        entries[0].offset = f != NULL ? (uint64_t)ftell(f) : 0;
        entries[0].type = 'V'; entries[0].keyframe = 1;
        entries[0].payload_len = 3;
        if (rc == ZVX_OK)
            rc = zvx_write_frame_header_ex(f, &ws, 'V', 0, 3);
        if (rc == ZVX_OK && fwrite("vid", 1, 3, f) != 3)
            rc = -1;
        entries[1].frame_no = 0;
        entries[1].offset = f != NULL ? (uint64_t)ftell(f) : 0;
        entries[1].type = 'A';
        if (rc == ZVX_OK)
            rc = zvx_write_audio_frame(f, &ws, &ai, 0, pcm,
                                       4096 * 4, &coded, &plen);
        CHECK(rc == ZVX_OK && coded == 1 && plen <= 4096 * 4 &&
                  plen <= plen27,
              "v28: audio coded, never regresses vs v27");
        plen28 = plen;
        entries[1].payload_len = plen;
        entries[1].coded = (uint8_t)coded;
        CHECK(f != NULL &&
                  zvx_write_index_ex(f, entries, 2, NULL, 0,
                                     28) == 0,
              "v28: packed index");
        if (f != NULL) {
            uint8_t *out = (uint8_t *)malloc(4096 * 4);
            size_t out_len = 0;
            rewind(f);
            rc = zvx_read_header_ex(f, &vi2, &ai2, &has_audio,
                                    &version);
            CHECK(rc == ZVX_OK && version == 28 && has_audio,
                  "v28: header back");
            zvx_container_state_init(&rs, version);
            rc = zvx_read_frame_ex(f, &rs, &type, &frame_no,
                                   &payload, &payload_len);
            free(payload);
            payload = NULL;
            rc = zvx_read_frame_ex(f, &rs, &type, &frame_no,
                                   &payload, &payload_len);
            CHECK(rc == ZVX_OK && type == 'A' &&
                      rs.last_audio_coded == 1 &&
                      payload_len == plen &&
                      payload_len > 0 &&
                      ((payload[0] >> 4) & 3u) == 3u &&
                      ((payload[0] >> 2) & 3u) == 0u,
                  "v28: frame back, payload v4 header");
            rc = zvx_decode_audio_payload(payload, payload_len,
                                          &ai2, out, 4096 * 4,
                                          &out_len);
            CHECK(rc == ZVX_OK && out_len == 4096 * 4 &&
                      memcmp(out, pcm, 4096 * 4) == 0,
                  "v28: bit-exact");
            free(out);
            free(payload);
            fclose(f);
        }
    }

    /* Container v29: same stream, payload v5 exact choice --
     * coded, never larger than PCM, header/index/read back. */
    {
        FILE *f = tmpfile();
        zvx_container_state ws, rs;
        zvx_video_info vi2;
        zvx_audio_info ai2;
        zvx_index_entry entries[2];
        int coded = 0, has_audio = 0, version = 0, rc;
        uint32_t plen = 0, frame_no = 0;
        uint8_t type = 0, *payload = NULL;
        size_t payload_len = 0;
        memset(entries, 0, sizeof(entries));
        zvx_container_state_init(&ws, 29);
        rc = f != NULL ? zvx_write_header_ex(f, &vi, &ai, 29)
                       : ZVX_ERR_IO;
        entries[0].frame_no = 0;
        entries[0].offset = f != NULL ? (uint64_t)ftell(f) : 0;
        entries[0].type = 'V'; entries[0].keyframe = 1;
        entries[0].payload_len = 3;
        if (rc == ZVX_OK)
            rc = zvx_write_frame_header_ex(f, &ws, 'V', 0, 3);
        if (rc == ZVX_OK && fwrite("vid", 1, 3, f) != 3)
            rc = -1;
        entries[1].frame_no = 0;
        entries[1].offset = f != NULL ? (uint64_t)ftell(f) : 0;
        entries[1].type = 'A';
        if (rc == ZVX_OK)
            rc = zvx_write_audio_frame(f, &ws, &ai, 0, pcm,
                                       4096 * 4, &coded, &plen);
        CHECK(rc == ZVX_OK && coded == 1 && plen <= 4096 * 4 &&
                  plen <= plen28,
              "v29: audio coded, never regresses vs v28");
        entries[1].payload_len = plen;
        entries[1].coded = (uint8_t)coded;
        CHECK(f != NULL &&
                  zvx_write_index_ex(f, entries, 2, NULL, 0,
                                     29) == 0,
              "v29: packed index");
        if (f != NULL) {
            uint8_t *out = (uint8_t *)malloc(4096 * 4);
            size_t out_len = 0;
            rewind(f);
            rc = zvx_read_header_ex(f, &vi2, &ai2, &has_audio,
                                    &version);
            CHECK(rc == ZVX_OK && version == 29 && has_audio,
                  "v29: header back");
            zvx_container_state_init(&rs, version);
            rc = zvx_read_frame_ex(f, &rs, &type, &frame_no,
                                   &payload, &payload_len);
            free(payload);
            payload = NULL;
            rc = zvx_read_frame_ex(f, &rs, &type, &frame_no,
                                   &payload, &payload_len);
            CHECK(rc == ZVX_OK && type == 'A' &&
                      rs.last_audio_coded == 1 &&
                      payload_len == plen &&
                      payload_len > 0 &&
                      ((payload[0] >> 4) & 3u) == 3u &&
                      ((payload[0] >> 2) & 3u) == 1u,
                  "v29: frame back, payload v5 header");
            rc = zvx_decode_audio_payload(payload, payload_len,
                                          &ai2, out, 4096 * 4,
                                          &out_len);
            CHECK(rc == ZVX_OK && out_len == 4096 * 4 &&
                      memcmp(out, pcm, 4096 * 4) == 0,
                  "v29: bit-exact");
            free(out);
            free(payload);
            fclose(f);
        }
    }

    /* Anti-phase stereo (right/side / mid-side territory). */
    for (i = 0; i < 4096; i++) {
        int32_t l = (int32_t)(9000 * ((i % 200) - 100) / 100);
        v26_put_sample(pcm, (size_t)i, 2, 2, 0, l);
        v26_put_sample(pcm, (size_t)i, 2, 2, 1, -l * 4 / 5);
    }
    v26_audio_roundtrip("anti stereo", &ai, pcm, 4096 * 4, 1);

    /* Quiet then loud (context/partition k-cap edge). */
    for (i = 0; i < 4096; i++) {
        int32_t v;
        if (i < 2048) {
            v = (int32_t)(30 * ((i % 100) - 50) / 50);
        } else {
            rng = rng * 1664525u + 1013904223u;
            v = (int32_t)(rng >> 16) - 32768;
        }
        v26_put_sample(pcm, (size_t)i, 2, 2, 0, v);
        v26_put_sample(pcm, (size_t)i, 2, 2, 1, v / 2);
    }
    v26_audio_roundtrip("quiet-loud stereo", &ai, pcm, 4096 * 4,
                        -1);

    /* Noise never regresses; silence codes tiny. */
    for (i = 0; i < 4096 * 4; i++) {
        rng = rng * 1664525u + 1013904223u;
        pcm[i] = (uint8_t)(rng >> 24);
    }
    v26_audio_roundtrip("noise stereo", &ai, pcm, 4096 * 4, -1);
    memset(pcm, 0, 4096 * 4);
    v26_audio_roundtrip("silence stereo", &ai, pcm, 4096 * 4, 1);

    /* Mono, 3-channel, 24-bit, tiny frames. */
    ai.channels = 1;
    for (i = 0; i < 4096; i++)
        v26_put_sample(pcm, (size_t)i, 1, 2, 0,
                       (int32_t)(12000 * ((i % 100) - 50) / 50));
    v26_audio_roundtrip("mono", &ai, pcm, 4096 * 2, 1);
    ai.channels = 3;
    for (i = 0; i < 2048; i++)
        for (c = 0; c < 3; c++)
            v26_put_sample(pcm, (size_t)i, 3, 2, c,
                           (int32_t)((8000 - c * 2000) *
                                     ((i % (90 + c * 17)) - 45) /
                                     45));
    v26_audio_roundtrip("3ch", &ai, pcm, 2048 * 6, 1);
    ai.channels = 2;
    ai.bits_per_sample = 24;
    for (i = 0; i < 4096; i++) {
        int32_t l = (int32_t)(2000000 * ((i % 200) - 100) / 100);
        v26_put_sample(pcm, (size_t)i, 2, 3, 0, l);
        v26_put_sample(pcm, (size_t)i, 2, 3, 1, l + 1000);
    }
    v26_audio_roundtrip("24bit stereo", &ai, pcm, 4096 * 6, 1);
    ai.bits_per_sample = 16;
    for (i = 0; i < 7; i++) {
        v26_put_sample(pcm, (size_t)i, 2, 2, 0, i * 100 - 300);
        v26_put_sample(pcm, (size_t)i, 2, 2, 1, 300 - i * 100);
    }
    v26_audio_roundtrip("tiny 7 samples", &ai, pcm, 7 * 4, -1);
    v26_put_sample(pcm, 0, 2, 2, 0, -32768);
    v26_put_sample(pcm, 0, 2, 2, 1, 32767);
    v26_audio_roundtrip("1 sample extremes", &ai, pcm, 4, -1);

    /* Corrupt payload v2 headers are rejected. */
    {
        static const struct {
            uint8_t bytes[8];
            size_t len;
            int channels;
            const char *name;
        } bad[] = {
            { { 0xa0, 4, 0, 0, 0, 0, 0, 0 }, 4, 2,
              "entropy mode 2" },
            { { 0x94, 4, 0, 0, 0, 0, 0, 0 }, 4, 2,
              "context Rice with partitions" },
            { { 0xc0, 4, 0, 0, 0, 0, 0, 0 }, 4, 2,
              "reserved bit 6" },
            { { 0x82, 4, 0, 0, 0, 0, 0, 0 }, 4, 1,
              "coupling with mono" },
            { { 0x90, 16, 0x01, 0x00, 0, 0, 0, 0 }, 4, 2,
              "truncated context nibbles" },
            { { 0x90, 16, 0x09, 0x00, 0x00, 0, 0, 0 }, 5, 2,
              "k field set in context mode" },
            { { 0x83, 4, 0, 0, 0, 0, 0, 0 }, 4, 3,
              "coupling with 3 channels" },
        };
        size_t b;
        for (b = 0; b < sizeof(bad) / sizeof(bad[0]); b++) {
            zvx_audio_info bai;
            uint8_t out[256];
            size_t out_len = 0;
            char label[128];
            memset(&bai, 0, sizeof(bai));
            bai.sample_rate = 44100;
            bai.channels = (uint16_t)bad[b].channels;
            bai.bits_per_sample = 16;
            snprintf(label, sizeof(label),
                     "v26 corrupt: %s rejected", bad[b].name);
            CHECK(zvx_decode_audio_payload(
                      bad[b].bytes, bad[b].len, &bai, out,
                      sizeof(out), &out_len) != ZVX_OK,
                  label);
        }
    }

    /* HDR / alpha video + coded audio in one v26 file, real
     * video payload round-trip (decoder version 3 payload). */
    {
        static const struct {
            int depth, alpha;
            const char *name;
        } combos[] = {
            { 10, 0, "HDR10" }, { 8, 1, "alpha8" },
            { 16, 1, "HDR16+alpha" }, { 12, 0, "HDR12" },
        };
        size_t ci;
        for (ci = 0; ci < sizeof(combos) / sizeof(combos[0]);
             ci++) {
            zvx_video_info hvi, hvi2;
            zvx_audio_info hai, hai2;
            zvx_encoder *enc;
            zvx_decoder *dec;
            zvx_container_state ws, rs;
            zvx_index_entry entries[2];
            zvx_index_entry *back = NULL;
            zvx_chapter *chapters = NULL;
            size_t nback = 0, nch = 0, out_len = 0;
            uint16_t *planes[4] = { NULL, NULL, NULL, NULL };
            uint16_t *dplanes[4] = { NULL, NULL, NULL, NULL };
            uint8_t *coded_buf;
            size_t coded_cap;
            FILE *f;
            int has_audio, version, rc, coded = -1, ch;
            uint32_t plen = 0;
            char label[128];
            int maxv = (1 << combos[ci].depth) - 1;

            memset(&hvi, 0, sizeof(hvi));
            hvi.width = 64; hvi.height = 48;
            hvi.fps_num = 30; hvi.fps_den = 1;
            hvi.color = ZVX_COLOR_RGB;
            hvi.bit_depth = (uint8_t)combos[ci].depth;
            hvi.transfer = combos[ci].depth > 8
                               ? ZVX_TRANSFER_PQ
                               : ZVX_TRANSFER_SDR;
            hvi.has_alpha = (uint8_t)combos[ci].alpha;
            memset(&hai, 0, sizeof(hai));
            hai.sample_rate = 48000; hai.channels = 2;
            hai.bits_per_sample = 16;
            for (ch = 0; ch < 4; ch++) {
                planes[ch] = (uint16_t *)malloc(
                    64 * 48 * sizeof(uint16_t));
                dplanes[ch] = (uint16_t *)malloc(
                    64 * 48 * sizeof(uint16_t));
                for (i = 0; i < 64 * 48; i++)
                    planes[ch][i] = (uint16_t)(
                        (i * (ch + 3)) % (maxv + 1));
            }
            for (i = 0; i < 4096; i++) {
                int32_t l =
                    (int32_t)(9000 * ((i % 200) - 100) / 100);
                v26_put_sample(pcm, (size_t)i, 2, 2, 0, l);
                v26_put_sample(pcm, (size_t)i, 2, 2, 1, l + 50);
            }
            enc = zvx_encoder_create(&hvi, &hai);
            coded_cap = zvx_encode_frame_max_size(&hvi);
            coded_buf = (uint8_t *)malloc(coded_cap);
            f = tmpfile();
            snprintf(label, sizeof(label), "v26 %s+audio: setup",
                     combos[ci].name);
            CHECK(enc != NULL && coded_buf != NULL && f != NULL,
                  label);
            if (enc == NULL || coded_buf == NULL || f == NULL) {
                fclose(f);
                continue;
            }
            {
                zvx_frame frame;
                memset(&frame, 0, sizeof(frame));
                frame.width = 64; frame.height = 48;
                for (ch = 0; ch < 4; ch++) {
                    frame.planes[ch] = planes[ch];
                    frame.stride[ch] = 64;
                }
                rc = zvx_encode_keyframe(enc, &frame, coded_buf,
                                         coded_cap, &out_len);
            }
            snprintf(label, sizeof(label),
                     "v26 %s+audio: header+frames",
                     combos[ci].name);
            CHECK(rc == ZVX_OK &&
                      zvx_write_header_ex(f, &hvi, &hai, 26) ==
                          ZVX_OK,
                  label);
            zvx_container_state_init(&ws, 26);
            entries[0].frame_no = 0;
            entries[0].offset = (uint64_t)ftell(f);
            entries[0].type = 'V'; entries[0].keyframe = 1;
            entries[0].coded = 0;
            entries[0].payload_len = (uint32_t)out_len;
            rc = zvx_write_frame_header_ex(f, &ws, 'V', 0,
                                           (uint32_t)out_len);
            if (rc == ZVX_OK &&
                fwrite(coded_buf, 1, out_len, f) != out_len)
                rc = -1;
            entries[1].frame_no = 0;
            entries[1].offset = (uint64_t)ftell(f);
            entries[1].type = 'A'; entries[1].keyframe = 0;
            rc = zvx_write_audio_frame(f, &ws, &hai, 0, pcm,
                                       4096 * 4, &coded, &plen);
            entries[1].payload_len = plen;
            entries[1].coded = (uint8_t)coded;
            snprintf(label, sizeof(label),
                     "v26 %s+audio: audio coded", combos[ci].name);
            CHECK(rc == ZVX_OK && coded == 1 &&
                      plen < 4096 * 4,
                  label);
            snprintf(label, sizeof(label),
                     "v26 %s+audio: packed index",
                     combos[ci].name);
            CHECK(zvx_write_index_ex(f, entries, 2, NULL, 0,
                                     26) == 0,
                  label);
            rewind(f);
            rc = zvx_read_header_ex(f, &hvi2, &hai2, &has_audio,
                                    &version);
            snprintf(label, sizeof(label),
                     "v26 %s+audio: header back", combos[ci].name);
            CHECK(rc == ZVX_OK && version == 26 && has_audio &&
                      hvi2.bit_depth == hvi.bit_depth &&
                      hvi2.has_alpha == hvi.has_alpha &&
                      hvi2.transfer == hvi.transfer,
                  label);
            zvx_container_state_init(&rs, version);
            dec = zvx_decoder_create();
            zvx_decoder_set_container_version(dec, 3);
            {
                uint8_t type, *payload = NULL;
                uint32_t frame_no;
                size_t payload_len = 0;
                zvx_frame dframe;
                rc = zvx_read_frame_ex(f, &rs, &type, &frame_no,
                                       &payload, &payload_len);
                memset(&dframe, 0, sizeof(dframe));
                dframe.width = 64; dframe.height = 48;
                for (ch = 0; ch < 4; ch++) {
                    dframe.planes[ch] = dplanes[ch];
                    dframe.stride[ch] = 64;
                }
                if (rc == ZVX_OK)
                    rc = zvx_decode_frame(dec, payload,
                                          payload_len, &dframe);
                snprintf(label, sizeof(label),
                         "v26 %s+audio: video bit-exact",
                         combos[ci].name);
                {
                    int same = rc == ZVX_OK;
                    int nch2 = combos[ci].alpha ? 4 : 3;
                    for (ch = 0; ch < nch2 && same; ch++)
                        if (memcmp(planes[ch], dplanes[ch],
                                   64 * 48 * sizeof(uint16_t)) != 0)
                            same = 0;
                    CHECK(same, label);
                }
                free(payload);
                payload = NULL;
                rc = zvx_read_frame_ex(f, &rs, &type, &frame_no,
                                       &payload, &payload_len);
                snprintf(label, sizeof(label),
                         "v26 %s+audio: audio bit-exact",
                         combos[ci].name);
                {
                    static uint8_t out[4096 * 4];
                    size_t out_len2 = 0;
                    int ok = rc == ZVX_OK && type == 'A' &&
                             rs.last_audio_coded == 1 &&
                             zvx_decode_audio_payload(
                                 payload, payload_len, &hai2, out,
                                 sizeof(out), &out_len2) == ZVX_OK &&
                             out_len2 == 4096 * 4 &&
                             memcmp(out, pcm, 4096 * 4) == 0;
                    CHECK(ok, label);
                }
                free(payload);
            }
            snprintf(label, sizeof(label),
                     "v26 %s+audio: index back", combos[ci].name);
            CHECK(zvx_read_index(f, &back, &nback, &chapters,
                                 &nch) == 0 &&
                      nback == 2 && back[1].coded == 1,
                  label);
            free(back);
            zvx_decoder_destroy(dec);
            zvx_encoder_destroy(enc);
            free(coded_buf);
            for (ch = 0; ch < 4; ch++) {
                free(planes[ch]);
                free(dplanes[ch]);
            }
            fclose(f);
        }
    }
}

/* Container v30 / codec24 adaptive sign stream: force the
 * adaptive sign stream (ZVX_SIGN_AD=force) on a textured
 * 320x240 frame, check the ext3 signalling, bit-exact v30
 * decode, rejection by the v29 (codec23) decoder, and
 * corrupt ext3 / truncated payload rejection. */
static void test_codec24_sign_adaptive(void)
{
    const uint32_t w = 320, h = 240;
    size_t n = (size_t)w * h, i;
    uint16_t *r = (uint16_t *)malloc(n * 2);
    uint16_t *g = (uint16_t *)malloc(n * 2);
    uint16_t *b = (uint16_t *)malloc(n * 2);
    uint16_t *dr = (uint16_t *)malloc(n * 2);
    uint16_t *dg = (uint16_t *)malloc(n * 2);
    uint16_t *db = (uint16_t *)malloc(n * 2);
    zvx_video_info vi;
    zvx_encoder *enc;
    zvx_decoder *dec;
    uint8_t *coded, *mut;
    size_t max_coded, out_len = 0;
    uint32_t s = 99u, x, y;
    zvx_frame in, out;
    int rc;

    if (r == NULL || g == NULL || b == NULL || dr == NULL ||
        dg == NULL || db == NULL) {
        CHECK(0, "v30 sign-adaptive setup");
        return;
    }
    for (y = 0; y < h; y++)
        for (x = 0; x < w; x++) {
            size_t d = (size_t)y * w + x;
            int base = (int)((x * 3 + y * 5) & 0xff);
            s = s * 1664525u + 1013904223u;
            r[d] = (uint16_t)((base + (int)(s >> 27)) & 0xff);
            g[d] = (uint16_t)((base + 40 + (int)(s >> 24)) & 0xff);
            b[d] = (uint16_t)((255 - base + (int)(s >> 21)) & 0xff);
        }
    memset(&vi, 0, sizeof(vi));
    vi.width = w; vi.height = h; vi.fps_num = 30; vi.fps_den = 1;
    vi.color = ZVX_COLOR_RGB; vi.bit_depth = 8;
    vi.transfer = ZVX_TRANSFER_SDR;
    enc = zvx_encoder_create(&vi, NULL);
    max_coded = zvx_encode_frame_max_size(&vi);
    coded = (uint8_t *)malloc(max_coded);
    mut = (uint8_t *)malloc(max_coded);
    if (enc == NULL || coded == NULL || mut == NULL) {
        CHECK(0, "v30 sign-adaptive setup");
        return;
    }
    memset(&in, 0, sizeof(in));
    in.width = w; in.height = h;
    in.planes[0] = r; in.planes[1] = g; in.planes[2] = b;
    in.stride[0] = in.stride[1] = in.stride[2] = w;
    setenv("ZVX_SIGN_AD", "force", 1);
    setenv("ZVX_FLAG_AD", "0", 1);
    rc = zvx_encode_frame(enc, &in, coded, max_coded, &out_len);
    unsetenv("ZVX_SIGN_AD");
    unsetenv("ZVX_FLAG_AD");
    CHECK(rc == ZVX_OK && out_len > 4, "v30 sign-adaptive encode");
    /* flag: new mode + scheme field + ext; ext tail-quant
     * bits = 3 (ext3 marker); ext3 bit 0 set. */
    CHECK((coded[0] & 0x8cu) == 0x8cu && (coded[3] & 0x03u) == 3u &&
              (coded[4] & 0x01u) == 1u,
          "v30 sign-adaptive ext3 signalling");
    memset(&out, 0, sizeof(out));
    out.width = w; out.height = h;
    out.planes[0] = dr; out.planes[1] = dg; out.planes[2] = db;
    out.stride[0] = out.stride[1] = out.stride[2] = w;
    dec = zvx_decoder_create();
    zvx_decoder_set_container_version(dec, 30);
    rc = zvx_decode_frame(dec, coded, out_len, &out);
    CHECK(rc == ZVX_OK &&
              memcmp(r, dr, n * 2) == 0 &&
              memcmp(g, dg, n * 2) == 0 &&
              memcmp(b, db, n * 2) == 0,
          "v30 sign-adaptive decode bit-exact");
    zvx_decoder_destroy(dec);
    /* The v29 decoder (codec23) must reject the ext3 marker. */
    dec = zvx_decoder_create();
    zvx_decoder_set_container_version(dec, 29);
    rc = zvx_decode_frame(dec, coded, out_len, &out);
    CHECK(rc != ZVX_OK, "v30 sign-adaptive rejected as v29");
    zvx_decoder_destroy(dec);
    dec = zvx_decoder_create();
    zvx_decoder_set_container_version(dec, 30);
    memcpy(mut, coded, out_len);
    mut[4] |= 0x80u; /* ext3 reserved bit */
    rc = zvx_decode_frame(dec, mut, out_len, &out);
    CHECK(rc != ZVX_OK, "v30 corrupt ext3 rejected");
    memcpy(mut, coded, out_len);
    mut[4] &= (uint8_t)~0x01u; /* ext3 adaptive bit clear */
    rc = zvx_decode_frame(dec, mut, out_len, &out);
    CHECK(rc != ZVX_OK, "v30 ext3 without adaptive bit rejected");
    rc = zvx_decode_frame(dec, coded, out_len / 2, &out);
    CHECK(rc != ZVX_OK, "v30 truncated sign-adaptive rejected");
    zvx_decoder_destroy(dec);
    (void)i;
    free(r); free(g); free(b); free(dr); free(dg); free(db);
    free(coded); free(mut);
    zvx_encoder_destroy(enc);
}


/* Container v32 / codec25 adaptive flag stream: force the
 * adaptive flag stream (ZVX_FLAG_AD=force, sign disabled)
 * on a textured 320x240 frame, check the ext3 signalling
 * (bit 3 set, bit 0 clear), bit-exact v32 decode,
 * rejection by the v30 (codec24) decoder, and corrupt
 * ext3 / truncated payload rejection. Then force both
 * adaptive streams and check bits 0+3 together. */
static void test_codec25_flag_adaptive(void)
{
    const uint32_t w = 320, h = 240;
    size_t n = (size_t)w * h;
    uint16_t *r = (uint16_t *)malloc(n * 2);
    uint16_t *g = (uint16_t *)malloc(n * 2);
    uint16_t *b = (uint16_t *)malloc(n * 2);
    uint16_t *dr = (uint16_t *)malloc(n * 2);
    uint16_t *dg = (uint16_t *)malloc(n * 2);
    uint16_t *db = (uint16_t *)malloc(n * 2);
    zvx_video_info vi;
    zvx_encoder *enc;
    zvx_decoder *dec;
    uint8_t *coded, *mut;
    size_t max_coded, out_len = 0;
    uint32_t s = 99u, x, y;
    zvx_frame in, out;
    int rc;

    if (r == NULL || g == NULL || b == NULL || dr == NULL ||
        dg == NULL || db == NULL) {
        CHECK(0, "v32 flag-adaptive setup");
        return;
    }
    for (y = 0; y < h; y++)
        for (x = 0; x < w; x++) {
            size_t d = (size_t)y * w + x;
            int base = (int)((x * 3 + y * 5) & 0xff);
            s = s * 1664525u + 1013904223u;
            r[d] = (uint16_t)((base + (int)(s >> 27)) & 0xff);
            g[d] = (uint16_t)((base + 40 + (int)(s >> 24)) & 0xff);
            b[d] = (uint16_t)((255 - base + (int)(s >> 21)) & 0xff);
        }
    memset(&vi, 0, sizeof(vi));
    vi.width = w; vi.height = h; vi.fps_num = 30; vi.fps_den = 1;
    vi.color = ZVX_COLOR_RGB; vi.bit_depth = 8;
    vi.transfer = ZVX_TRANSFER_SDR;
    enc = zvx_encoder_create(&vi, NULL);
    max_coded = zvx_encode_frame_max_size(&vi);
    coded = (uint8_t *)malloc(max_coded);
    mut = (uint8_t *)malloc(max_coded);
    if (enc == NULL || coded == NULL || mut == NULL) {
        CHECK(0, "v32 flag-adaptive setup");
        return;
    }
    memset(&in, 0, sizeof(in));
    in.width = w; in.height = h;
    in.planes[0] = r; in.planes[1] = g; in.planes[2] = b;
    in.stride[0] = in.stride[1] = in.stride[2] = w;
    memset(&out, 0, sizeof(out));
    out.width = w; out.height = h;
    out.planes[0] = dr; out.planes[1] = dg; out.planes[2] = db;
    out.stride[0] = out.stride[1] = out.stride[2] = w;
    setenv("ZVX_FLAG_AD", "force", 1);
    setenv("ZVX_SIGN_AD", "0", 1);
    rc = zvx_encode_frame(enc, &in, coded, max_coded, &out_len);
    unsetenv("ZVX_FLAG_AD");
    unsetenv("ZVX_SIGN_AD");
    CHECK(rc == ZVX_OK && out_len > 4, "v32 flag-adaptive encode");
    /* flag: new mode + scheme field + ext; ext tail-quant
     * bits = 3 (ext3 marker); ext3 bit 3 set, bit 0 clear. */
    CHECK((coded[0] & 0x8cu) == 0x8cu && (coded[3] & 0x03u) == 3u &&
              (coded[4] & 0x09u) == 0x08u,
          "v32 flag-adaptive ext3 signalling");
    dec = zvx_decoder_create();
    zvx_decoder_set_container_version(dec, 32);
    rc = zvx_decode_frame(dec, coded, out_len, &out);
    CHECK(rc == ZVX_OK &&
              memcmp(r, dr, n * 2) == 0 &&
              memcmp(g, dg, n * 2) == 0 &&
              memcmp(b, db, n * 2) == 0,
          "v32 flag-adaptive decode bit-exact");
    zvx_decoder_destroy(dec);
    /* The v30 decoder (codec24) must reject ext3 bit 3. */
    dec = zvx_decoder_create();
    zvx_decoder_set_container_version(dec, 30);
    rc = zvx_decode_frame(dec, coded, out_len, &out);
    CHECK(rc != ZVX_OK, "v32 flag-adaptive rejected as v30");
    zvx_decoder_destroy(dec);
    dec = zvx_decoder_create();
    zvx_decoder_set_container_version(dec, 32);
    memcpy(mut, coded, out_len);
    mut[4] |= 0x80u; /* ext3 reserved bit */
    rc = zvx_decode_frame(dec, mut, out_len, &out);
    CHECK(rc != ZVX_OK, "v32 corrupt ext3 rejected");
    memcpy(mut, coded, out_len);
    mut[4] &= (uint8_t)~0x08u; /* ext3 flag bit clear */
    rc = zvx_decode_frame(dec, mut, out_len, &out);
    CHECK(rc != ZVX_OK, "v32 ext3 without adaptive bit rejected");
    rc = zvx_decode_frame(dec, coded, out_len / 2, &out);
    CHECK(rc != ZVX_OK, "v32 truncated flag-adaptive rejected");
    zvx_decoder_destroy(dec);
    /* Both adaptive streams forced: ext3 bits 0+3.
     * Fresh encoder so the frame is a keyframe (the
     * decoder below has no reference). */
    zvx_encoder_destroy(enc);
    enc = zvx_encoder_create(&vi, NULL);
    setenv("ZVX_FLAG_AD", "force", 1);
    setenv("ZVX_SIGN_AD", "force", 1);
    rc = zvx_encode_frame(enc, &in, coded, max_coded, &out_len);
    unsetenv("ZVX_FLAG_AD");
    unsetenv("ZVX_SIGN_AD");
    CHECK(rc == ZVX_OK && out_len > 4 &&
              (coded[4] & 0x09u) == 0x09u,
          "v32 flag+sign ext3 signalling");
    dec = zvx_decoder_create();
    zvx_decoder_set_container_version(dec, 32);
    rc = zvx_decode_frame(dec, coded, out_len, &out);
    CHECK(rc == ZVX_OK &&
              memcmp(r, dr, n * 2) == 0 &&
              memcmp(g, dg, n * 2) == 0 &&
              memcmp(b, db, n * 2) == 0,
          "v32 flag+sign decode bit-exact");
    zvx_decoder_destroy(dec);
    dec = zvx_decoder_create();
    zvx_decoder_set_container_version(dec, 30);
    rc = zvx_decode_frame(dec, coded, out_len, &out);
    CHECK(rc != ZVX_OK, "v32 flag+sign rejected as v30");
    zvx_decoder_destroy(dec);
    free(r); free(g); free(b); free(dr); free(dg); free(db);
    free(coded); free(mut);
    zvx_encoder_destroy(enc);
}


/* Payload v7 / entropy mode 6 (v0.59): segmented Rice.
 * Speech-like bursts whose spectrum changes every 4096
 * samples: level 6 must beat level 5 (per-segment
 * predictor refresh), emit the v7 header, round-trip
 * bit-exact, and reject corrupt segment headers. */
static void test_audio_v7(void)
{
    static uint8_t pcm[16384 * 3];
    static uint8_t out5[16384 * 3 + 1024];
    static uint8_t out6[16384 * 3 + 1024];
    static uint8_t dec[16384 * 3];
    zvx_audio_info ai;
    unsigned rng = 777;
    size_t w5, w6, need;
    int i, blk;
    memset(&ai, 0, sizeof(ai));
    ai.sample_rate = 44100; ai.channels = 1;
    ai.bits_per_sample = 24;
    for (blk = 0; blk < 4; blk++) {
        int period = 40 + blk * 37;
        for (i = 0; i < 4096; i++) {
            int idx = blk * 4096 + i;
            int32_t v;
            rng = rng * 1664525u + 1013904223u;
            if (blk % 2 == 0)
                v = (int32_t)(3000000 * ((i % period) -
                                         period / 2) / period) +
                    (int32_t)((rng >> 16) & 0x3fff) - 8192;
            else
                v = (int32_t)((rng >> 16) & 0x3ffff) - 131072;
            v26_put_sample(pcm, (size_t)idx, 1, 3, 0, v);
        }
    }
    w5 = zvx_audio_encode_ex(pcm, sizeof(pcm), &ai, out5,
                             sizeof(out5), 5);
    w6 = zvx_audio_encode_ex(pcm, sizeof(pcm), &ai, out6,
                             sizeof(out6), 6);
    CHECK(w5 != 0 && w6 != 0 && w6 < w5,
          "v7: segmented Rice beats level 5");
    CHECK(w6 > 0 && (out6[0] & 0xc0u) == 0xc0u &&
              ((out6[0] >> 4) & 3u) == 3u &&
              ((out6[0] >> 2) & 3u) == 3u,
          "v7: payload v7 header emitted");
    need = zvx_audio_decoded_size(out6, w6, &ai);
    CHECK(need == sizeof(pcm) &&
              zvx_audio_decode(out6, w6, &ai, dec, need) == 0 &&
              memcmp(dec, pcm, sizeof(pcm)) == 0,
          "v7: roundtrip bit-exact");
    if (w6 > 16) {
        /* Substream starts after header + uvarint(16384). */
        uint8_t save = out6[4];
        CHECK((save & 7u) == 7u, "v7: segmented substream");
        out6[4] = (uint8_t)(7u | (7u << 3)); /* seg code 7 */
        CHECK(zvx_audio_decode(out6, w6, &ai, dec,
                               sizeof(pcm)) != 0,
              "v7: segment code 7 rejected");
        /* Wasted-bits form with waste >= depth rejected:
         * code 6, waste-1 = 23 (waste 24 = depth). */
        out6[4] = (uint8_t)(7u | (6u << 3));
        out6[5] = 23;
        CHECK(zvx_audio_decode(out6, w6, &ai, dec,
                               sizeof(pcm)) != 0,
              "v7: waste >= depth rejected");
        out6[4] = (uint8_t)(4u | (save & 0xf8u));
        CHECK(zvx_audio_decode(out6, w6, &ai, dec,
                               sizeof(pcm)) != 0,
              "v7: non-segmented type rejected");
        out6[4] = save;
        CHECK(zvx_audio_decode(out6, w6 / 2, &ai, dec,
                               sizeof(pcm)) != 0,
              "v7: truncated payload rejected");
        /* Corrupt segment headers, hand-built: v7 header,
         * 8192 samples, seg code 2 (4096), then a segment
         * header with type 5 / reserved bits / k > 31. */
        {
            static const uint8_t bad[][8] = {
                { 0xfc, 0x80, 0x40, 0x17, 5, 0, 0, 0 },
                { 0xfc, 0x80, 0x40, 0x17, 0x21, 0, 0, 0 },
                { 0xfc, 0x80, 0x40, 0x17, 1, 32, 0, 0 },
                { 0xfc, 0x80, 0x40, 0x17, 7, 0, 0, 0 },
            };
            size_t bi;
            int ok = 1;
            for (bi = 0; bi < sizeof(bad) / sizeof(bad[0]); bi++)
                if (zvx_audio_decode(bad[bi], 8, &ai, dec,
                                     8192 * 3) == 0)
                    ok = 0;
            CHECK(ok, "v7: corrupt segment headers rejected");
        }
    }
    /* Wasted bits: 16-bit material in a 24-bit stream
     * (every sample a multiple of 256). Level 6 must
     * shift it back and land near the 16-bit size, far
     * below level 5, which pays 8 bits per sample. */
    {
        static uint8_t pcm16[16384 * 2];
        zvx_audio_info ai16;
        size_t w16;
        memset(&ai16, 0, sizeof(ai16));
        ai16.sample_rate = 44100; ai16.channels = 1;
        ai16.bits_per_sample = 16;
        rng = 4242;
        for (i = 0; i < 16384; i++) {
            int32_t v;
            rng = rng * 1664525u + 1013904223u;
            v = (int32_t)(20000 * ((i % 61) - 30) / 61) +
                (int32_t)((rng >> 16) & 0x7fff) - 16384;
            v26_put_sample(pcm, (size_t)i, 1, 3, 0, v << 8);
            v26_put_sample(pcm16, (size_t)i, 1, 2, 0, v);
        }
        w5 = zvx_audio_encode_ex(pcm, sizeof(pcm), &ai, out5,
                                 sizeof(out5), 5);
        w6 = zvx_audio_encode_ex(pcm, sizeof(pcm), &ai, out6,
                                 sizeof(out6), 6);
        w16 = zvx_audio_encode_ex(pcm16, sizeof(pcm16), &ai16,
                                  out5, sizeof(out5), 6);
        CHECK(w6 != 0 && w5 != 0 && w6 * 4 < w5 * 3,
              "v7: wasted-bits form far below level 5");
        CHECK(w16 != 0 && w6 <= w16 + 64,
              "v7: wasted-bits size near 16-bit size");
        CHECK(w6 > 5 && (out6[4] & 7u) == 7u &&
                  (out6[4] >> 3) == 6u &&
                  (out6[5] & 31u) == 7u,
              "v7: wasted-bits substream emitted (waste 8)");
        need = zvx_audio_decoded_size(out6, w6, &ai);
        CHECK(need == sizeof(pcm) &&
                  zvx_audio_decode(out6, w6, &ai, dec, need) == 0 &&
                  memcmp(dec, pcm, sizeof(pcm)) == 0,
              "v7: wasted-bits roundtrip bit-exact");
    }
}


/* Payload v8 / entropy mode 7 (v0.61): wasted-bits
 * adaptive. Tonal 16-in-24-bit stereo: level 7 must beat
 * level 6 (segmented Rice cannot match adaptive context
 * modelling once the wasted bits are shifted out), emit
 * the v8 header with a waste-8 prefix byte, and
 * round-trip bit-exact. Non-wasted material must stay
 * byte-identical to level 6. Also covers the segment-
 * boundary quotient regression: decaying bursts whose
 * onset lands on a segment boundary emit a unary
 * quotient above the old decoder cap at level 6 and
 * must still round-trip. */
static void test_audio_v8(void)
{
    static uint8_t pcm[16384 * 2 * 3];
    static uint8_t out6[16384 * 2 * 3 + 1024];
    static uint8_t out7[16384 * 2 * 3 + 1024];
    static uint8_t dec[16384 * 2 * 3];
    zvx_audio_info ai;
    size_t w6, w7, need;
    int i, c;
    memset(&ai, 0, sizeof(ai));
    ai.sample_rate = 44100; ai.channels = 2;
    ai.bits_per_sample = 24;
    for (i = 0; i < 16384; i++) {
        for (c = 0; c < 2; c++) {
            int blk = i / 4096;
            int per = 97 + blk * 31 + c * 13;
            int ph = i % per;
            int tri = ph < per / 2 ? ph * 2 - per / 2
                                   : per / 2 - (ph - per / 2) * 2;
            int env = 4096 - (i % 4096);
            int32_t v = (int32_t)(tri * env / 16) +
                        (int32_t)((i % (per / 3 + 1)) * env / 64);
            v26_put_sample(pcm, (size_t)i, 2, 3, c, v << 8);
        }
    }
    w6 = zvx_audio_encode_ex(pcm, sizeof(pcm), &ai, out6,
                             sizeof(out6), 6);
    w7 = zvx_audio_encode_ex(pcm, sizeof(pcm), &ai, out7,
                             sizeof(out7), 7);
    CHECK(w6 != 0 && w7 != 0 && w7 < w6,
          "v8: wasted-bits adaptive beats level 6");
    CHECK(w7 > 4 && (out7[0] & 0xfcu) == 0xd0u,
          "v8: payload v8 header emitted");
    CHECK(w7 > 4 && out7[4] == 8,
          "v8: waste-8 prefix byte emitted");
    need = zvx_audio_decoded_size(out7, w7, &ai);
    CHECK(need == sizeof(pcm) &&
              zvx_audio_decode(out7, w7, &ai, dec, need) == 0 &&
              memcmp(dec, pcm, sizeof(pcm)) == 0,
          "v8: roundtrip bit-exact");
    if (w7 > 8) {
        uint8_t save = out7[4];
        out7[4] = 24; /* waste >= depth */
        CHECK(zvx_audio_decode(out7, w7, &ai, dec,
                               sizeof(pcm)) != 0,
              "v8: waste >= depth rejected");
        out7[4] = save;
        CHECK(zvx_audio_decode(out7, w7 / 2, &ai, dec,
                               sizeof(pcm)) != 0,
              "v8: truncated payload rejected");
    }
    /* Non-wasted noise: level 7 is byte-identical to
     * level 6 (the mode 7 trial is gated on waste). */
    {
        unsigned rng = 99;
        for (i = 0; i < 16384 * 2; i++) {
            int32_t v;
            rng = rng * 1664525u + 1013904223u;
            v = (int32_t)((rng >> 16) & 0xffffffu) - 8388608;
            v26_put_sample(pcm, (size_t)(i / 2), 2, 3, i % 2, v);
        }
        w6 = zvx_audio_encode_ex(pcm, sizeof(pcm), &ai, out6,
                                 sizeof(out6), 6);
        w7 = zvx_audio_encode_ex(pcm, sizeof(pcm), &ai, out7,
                                 sizeof(out7), 7);
        CHECK(w6 != 0 && w7 == w6 &&
                  memcmp(out6, out7, w6) == 0,
              "v8: non-wasted level 7 identical to level 6");
    }
    /* Segment-boundary quotient regression (mono):
     * decaying sine bursts, onset at segment boundaries. */
    {
        static const int sine32[32] = {
            0, 6393, 12540, 18205, 23170, 27246, 30274,
            32138, 32767, 32138, 30274, 27246, 23170,
            18205, 12540, 6393, 0, -6393, -12540, -18205,
            -23170, -27246, -30274, -32138, -32767, -32138,
            -30274, -27246, -23170, -18205, -12540, -6393
        };
        ai.channels = 1;
        for (i = 0; i < 16384; i++) {
            int env = 4096 - (i % 4096);
            int32_t v = (int32_t)(sine32[i % 32] * env / 16) &
                        ~255;
            v26_put_sample(pcm, (size_t)i, 1, 3, 0, v);
        }
        w6 = zvx_audio_encode_ex(pcm, 16384 * 3, &ai, out6,
                                 sizeof(out6), 6);
        CHECK(w6 != 0 && (out6[0] & 0xfcu) == 0xfcu,
              "v8: boundary bursts use segmented Rice at L6");
        need = zvx_audio_decoded_size(out6, w6, &ai);
        CHECK(need == 16384 * 3 &&
                  zvx_audio_decode(out6, w6, &ai, dec, need) == 0 &&
                  memcmp(dec, pcm, 16384 * 3) == 0,
              "v8: segment-boundary quotient roundtrips");
    }
}

/* Payload v9 / entropy mode 8 (v0.63): wasted-bits
 * adaptive with mode 4 contexts. Noisy tonal 16-in-24-bit
 * stereo: level 8 must beat level 7 (the mode 5 context
 * refinement dilutes its counts on shifted material),
 * emit the v9 header with a waste-8 prefix byte, and
 * round-trip bit-exact. Non-wasted material must stay
 * byte-identical to level 7. */
static void test_audio_v9(void)
{
    static uint8_t pcm[16384 * 2 * 3];
    static uint8_t out7[16384 * 2 * 3 + 1024];
    static uint8_t out8[16384 * 2 * 3 + 1024];
    static uint8_t dec[16384 * 2 * 3];
    zvx_audio_info ai;
    size_t w7, w8, need;
    int i, c;
    uint64_t st = 12345;
    memset(&ai, 0, sizeof(ai));
    ai.sample_rate = 44100; ai.channels = 2;
    ai.bits_per_sample = 24;
    for (i = 0; i < 16384; i++) {
        for (c = 0; c < 2; c++) {
            int32_t noise, v;
            st = st * 6364136223846793005ull +
                 1442695040888963407ull;
            noise = (int32_t)((st >> 33) % 8192) - 4096;
            v = (int32_t)(3000000 * sin(i * 0.05 + c) *
                          exp(-(i % 4096) / 2000.0)) +
                (int32_t)(1500000 * sin(i * 0.013 + c * 2)) +
                noise * 64;
            v26_put_sample(pcm, (size_t)i, 2, 3, c, v & ~255);
        }
    }
    w7 = zvx_audio_encode_ex(pcm, sizeof(pcm), &ai, out7,
                             sizeof(out7), 7);
    w8 = zvx_audio_encode_ex(pcm, sizeof(pcm), &ai, out8,
                             sizeof(out8), 8);
    CHECK(w7 != 0 && w8 != 0 && w8 < w7,
          "v9: mode-4-context wasted adaptive beats level 7");
    CHECK(w8 > 4 && (out8[0] & 0xfcu) == 0xc0u,
          "v9: payload v9 header emitted");
    CHECK(w8 > 4 && out8[4] == 8,
          "v9: waste-8 prefix byte emitted");
    need = zvx_audio_decoded_size(out8, w8, &ai);
    CHECK(need == sizeof(pcm) &&
              zvx_audio_decode(out8, w8, &ai, dec, need) == 0 &&
              memcmp(dec, pcm, sizeof(pcm)) == 0,
          "v9: roundtrip bit-exact");
    if (w8 > 8) {
        uint8_t save = out8[4];
        out8[4] = 24; /* waste >= depth */
        CHECK(zvx_audio_decode(out8, w8, &ai, dec,
                               sizeof(pcm)) != 0,
              "v9: waste >= depth rejected");
        out8[4] = save;
        CHECK(zvx_audio_decode(out8, w8 / 2, &ai, dec,
                               sizeof(pcm)) != 0,
              "v9: truncated payload rejected");
    }
    /* Non-wasted noise: level 8 is byte-identical to
     * level 7 (the mode 8 trial is gated on waste). */
    {
        unsigned rng = 99;
        for (i = 0; i < 16384 * 2; i++) {
            int32_t v;
            rng = rng * 1664525u + 1013904223u;
            v = (int32_t)((rng >> 16) & 0xffffffu) - 8388608;
            v26_put_sample(pcm, (size_t)(i / 2), 2, 3, i % 2, v);
        }
        w7 = zvx_audio_encode_ex(pcm, sizeof(pcm), &ai, out7,
                                 sizeof(out7), 7);
        w8 = zvx_audio_encode_ex(pcm, sizeof(pcm), &ai, out8,
                                 sizeof(out8), 8);
        CHECK(w7 != 0 && w8 == w7 &&
                  memcmp(out7, out8, w7) == 0,
              "v9: non-wasted level 8 identical to level 7");
    }
}

/* Payload v10 / entropy modes 9/10 (v0.66): wasted-bits
 * adaptive with the standard predictor candidates
 * costed on the shifted stream. Quiet 8-in-16-bit
 * stereo (shifted depth 8): level 9 must beat level 8,
 * emit the v10 header with a waste-8 prefix byte, and
 * round-trip bit-exact. Material whose shifted depth is
 * above 8 must stay byte-identical to level 8. */
static void test_audio_v10(void)
{
    static uint8_t pcm[16384 * 2 * 2];
    static uint8_t out8[16384 * 2 * 2 + 1024];
    static uint8_t out9[16384 * 2 * 2 + 1024];
    static uint8_t dec[16384 * 2 * 2];
    static double buf[2][16384];
    static const double notes[8] = { 220, 262, 330, 262,
                                     196, 247, 294, 392 };
    zvx_audio_info ai;
    size_t w8, w9, need;
    int i, c, h;
    uint64_t st = 4242;
    memset(&ai, 0, sizeof(ai));
    ai.sample_rate = 44100; ai.channels = 2;
    ai.bits_per_sample = 16;
    memset(buf, 0, sizeof(buf));
    for (i = 0; i < 16384; i++) {
        for (c = 0; c < 2; c++) {
            int seg = i / 2048;
            double lt = (i % 2048) / 44100.0;
            double f0 = notes[seg] * (c ? 1.003 : 1.0);
            double v = 0;
            double env = exp(-lt * 3.0) * (1 - exp(-lt * 300));
            int32_t x;
            for (h = 1; h <= 12; h++) {
                v += sin(6.283185307 * f0 * h *
                         (1 + 0.0004 * h * h) * lt + h * 1.3 +
                         seg) /
                     pow(h, 1.4);
                v += 0.6 * sin(6.283185307 * f0 * 1.5 * h * lt +
                               h * 0.7 + c * 2) /
                     pow(h, 1.2);
            }
            v *= env * 1000;
            if (i % 2048 < 600) {
                st = st * 6364136223846793005ull +
                     1442695040888963407ull;
                v += ((int32_t)((st >> 33) % 8192) - 4096) /
                     4096.0 * 2500 * exp(-(i % 2048) / 150.0);
            }
            st = st * 6364136223846793005ull +
                 1442695040888963407ull;
            v += ((int32_t)((st >> 33) % 8192) - 4096) /
                 4096.0 * 150;
            if (i > 2500)
                v += 0.2 * buf[c][i - 2500];
            if (i > 6100)
                v += 0.2 * 0.55 * buf[c][i - 6100];
            buf[c][i] = v;
            x = (int32_t)v & ~255;
            if (x > 32767)
                x = 32767;
            if (x < -32768)
                x = -32768;
            v26_put_sample(pcm, (size_t)i, 2, 2, c, x);
        }
    }
    w8 = zvx_audio_encode_ex(pcm, sizeof(pcm), &ai, out8,
                             sizeof(out8), 8);
    w9 = zvx_audio_encode_ex(pcm, sizeof(pcm), &ai, out9,
                             sizeof(out9), 9);
    CHECK(w8 != 0 && w9 != 0 && w9 < w8,
          "v10: shifted-pool wasted adaptive beats level 8");
    CHECK(w9 > 4 && (out9[0] & 0xccu) == 0xc4u,
          "v10: payload v10 header emitted");
    CHECK(w9 > 4 && out9[4] == 8,
          "v10: waste-8 prefix byte emitted");
    need = zvx_audio_decoded_size(out9, w9, &ai);
    CHECK(need == sizeof(pcm) &&
              zvx_audio_decode(out9, w9, &ai, dec, need) == 0 &&
              memcmp(dec, pcm, sizeof(pcm)) == 0,
          "v10: roundtrip bit-exact");
    if (w9 > 8) {
        uint8_t save = out9[4];
        out9[4] = 16; /* waste >= depth */
        CHECK(zvx_audio_decode(out9, w9, &ai, dec,
                               sizeof(pcm)) != 0,
              "v10: waste >= depth rejected");
        out9[4] = save;
        CHECK(zvx_audio_decode(out9, w9 / 2, &ai, dec,
                               sizeof(pcm)) != 0,
              "v10: truncated payload rejected");
    }
    /* Waste 4 in 16 bits (shifted depth 12): the mode
     * 9/10 trials are gated off, so level 9 is
     * byte-identical to level 8. */
    {
        unsigned rng = 77;
        for (i = 0; i < 16384 * 2; i++) {
            int32_t v;
            rng = rng * 1664525u + 1013904223u;
            v = ((int32_t)((rng >> 16) & 0xffffu) - 32768) &
                ~15;
            v26_put_sample(pcm, (size_t)(i / 2), 2, 2, i % 2,
                           v);
        }
        w8 = zvx_audio_encode_ex(pcm, sizeof(pcm), &ai, out8,
                                 sizeof(out8), 8);
        w9 = zvx_audio_encode_ex(pcm, sizeof(pcm), &ai, out9,
                                 sizeof(out9), 9);
        CHECK(w8 != 0 && w9 == w8 &&
                  memcmp(out8, out9, w8) == 0,
              "v10: shifted depth 12 level 9 identical to 8");
    }
}

/* Payload v11 / entropy mode 11 (v0.68): segmented-
 * adaptive. Nonstationary mono 16-bit (spectrum and
 * envelope change every 4096 samples): level 10 must
 * beat level 9, emit the v11 header, and round-trip
 * bit-exact; corrupt segment-size code, waste byte and
 * segment-header fields must be rejected. */
static void test_audio_v11(void)
{
    static uint8_t pcm[32768 * 2];
    static uint8_t out9[32768 * 2 + 1024];
    static uint8_t out10[32768 * 2 + 1024];
    static uint8_t bad[32768 * 2 + 1024];
    static uint8_t dec[32768 * 2];
    zvx_audio_info ai;
    size_t w9, w10, need;
    int i;
    unsigned rng = 12345;
    memset(&ai, 0, sizeof(ai));
    ai.sample_rate = 44100; ai.channels = 1;
    ai.bits_per_sample = 16;
    for (i = 0; i < 32768; i++) {
        int blk = i / 4096;
        double t = i / 44100.0;
        double f = 180 + blk * 140;
        double env = blk % 3 == 0 ? 0.25
                     : blk % 3 == 1 ? 1.0 : 0.55;
        double s = sin(6.283185307 * f * t) +
                   0.6 * sin(6.283185307 * f * 2.7 * t + blk) +
                   0.3 * sin(6.283185307 * f * 5.1 * t);
        int32_t noise, v;
        rng = rng * 1664525u + 1013904223u;
        noise = (int32_t)((rng >> 16) & 0x3ffu) - 512;
        v = (int32_t)(s * env * 9000) + noise * 4;
        if (v > 32767)
            v = 32767;
        if (v < -32768)
            v = -32768;
        v26_put_sample(pcm, (size_t)i, 1, 2, 0, v);
    }
    w9 = zvx_audio_encode_ex(pcm, sizeof(pcm), &ai, out9,
                             sizeof(out9), 9);
    w10 = zvx_audio_encode_ex(pcm, sizeof(pcm), &ai, out10,
                              sizeof(out10), 10);
    CHECK(w9 != 0 && w10 != 0 && w10 < w9,
          "v11: segmented-adaptive beats level 9");
    CHECK(w10 > 5 && (out10[0] & 0xfcu) == 0xe8u,
          "v11: payload v11 header emitted");
    /* Mono, 32768 samples: header + 3-byte uvarint, then
     * the substream byte (type 7, segment-size code in
     * bits 3..5, bit 6 clear = mode 4 contexts, bit 7
     * clear = no wasted-bits form on this material),
     * then the first segment header. */
    CHECK(w10 > 5 && (out10[4] & 7u) == 7u &&
              (out10[4] & 0xc0u) == 0,
          "v11: segmented substream byte emitted");
    need = zvx_audio_decoded_size(out10, w10, &ai);
    CHECK(need == sizeof(pcm) &&
              zvx_audio_decode(out10, w10, &ai, dec, need) == 0 &&
              memcmp(dec, pcm, sizeof(pcm)) == 0,
          "v11: roundtrip bit-exact");
    if (w10 > 8) {
        /* Bad segment-size codes (only 0..5 are valid). */
        memcpy(bad, out10, w10);
        bad[4] = (uint8_t)(7u | (6u << 3));
        CHECK(zvx_audio_decode(bad, w10, &ai, dec,
                               sizeof(pcm)) != 0,
              "v11: segment-size code 6 rejected");
        bad[4] = (uint8_t)(7u | (7u << 3));
        CHECK(zvx_audio_decode(bad, w10, &ai, dec,
                               sizeof(pcm)) != 0,
              "v11: segment-size code 7 rejected");
        /* Wasted-bits form with an invalid waste byte:
         * splice bit 7 + a waste byte into the payload. */
        memcpy(bad, out10, 5);
        bad[4] = (uint8_t)(out10[4] | 0x80u);
        memcpy(bad + 6, out10 + 5, w10 - 5);
        bad[5] = 0; /* waste 0 with bit 7 set */
        CHECK(zvx_audio_decode(bad, w10 + 1, &ai, dec,
                               sizeof(pcm)) != 0,
              "v11: waste 0 with bit 7 set rejected");
        bad[5] = 16; /* waste >= depth */
        CHECK(zvx_audio_decode(bad, w10 + 1, &ai, dec,
                               sizeof(pcm)) != 0,
              "v11: waste >= depth rejected");
        /* Bad first segment-header fields. */
        memcpy(bad, out10, w10);
        bad[5] = 5; /* constant predictor: not in segments */
        CHECK(zvx_audio_decode(bad, w10, &ai, dec,
                               sizeof(pcm)) != 0,
              "v11: segment type 5 rejected");
        bad[5] = 7;
        CHECK(zvx_audio_decode(bad, w10, &ai, dec,
                               sizeof(pcm)) != 0,
              "v11: segment type 7 rejected");
        bad[5] = 0x08; /* reserved bits 3..7 set */
        CHECK(zvx_audio_decode(bad, w10, &ai, dec,
                               sizeof(pcm)) != 0,
              "v11: segment header reserved bits rejected");
        bad[5] = 6; /* long LPC, order 65 > 64 */
        bad[6] = 64;
        bad[7] = 12;
        CHECK(zvx_audio_decode(bad, w10, &ai, dec,
                               sizeof(pcm)) != 0,
              "v11: segment LPC order 65 rejected");
        bad[6] = 0; /* order 1, shift 7 < 8 */
        bad[7] = 7;
        CHECK(zvx_audio_decode(bad, w10, &ai, dec,
                               sizeof(pcm)) != 0,
              "v11: segment LPC shift 7 rejected");
        /* Coupling bits set on a mono stream. */
        memcpy(bad, out10, w10);
        bad[0] = (uint8_t)(out10[0] | 1u);
        CHECK(zvx_audio_decode(bad, w10, &ai, dec,
                               sizeof(pcm)) != 0,
              "v11: coupling on mono rejected");
        CHECK(zvx_audio_decode(out10, w10 / 2, &ai, dec,
                               sizeof(pcm)) != 0,
              "v11: truncated payload rejected");
    }
}


static void test_audio_v12(void)
{
    static uint8_t pcm[16384 * 2];
    static uint8_t out10[16384 * 2 + 1024];
    static uint8_t out11[16384 * 2 + 1024];
    static uint8_t bad[16384 * 2 + 1024];
    static uint8_t dec[16384 * 2];
    static double y[16384];
    zvx_audio_info ai;
    size_t w10, w11, need, pos;
    int i, seg;
    unsigned rng = 4242;
    memset(&ai, 0, sizeof(ai));
    ai.sample_rate = 44100; ai.channels = 1;
    ai.bits_per_sample = 16;
    /* Echo signal: y[i] = noise + 0.82 * y[i-317], a
     * long-term periodicity no LPC order <= 64 reaches. */
    for (i = 0; i < 16384; i++) {
        double n, env;
        int32_t v;
        rng = rng * 1664525u + 1013904223u;
        n = ((int32_t)((rng >> 16) & 0xfffu) - 2048) * 2.0;
        env = 0.6 + 0.4 * sin(6.283185307 * 2 * i / 44100.0);
        y[i] = n * env + (i >= 317 ? 0.82 * y[i - 317] : 0);
        v = (int32_t)y[i];
        if (v > 32767)
            v = 32767;
        if (v < -32768)
            v = -32768;
        v26_put_sample(pcm, (size_t)i, 1, 2, 0, v);
    }
    w10 = zvx_audio_encode_ex(pcm, sizeof(pcm), &ai, out10,
                              sizeof(out10), 10);
    w11 = zvx_audio_encode_ex(pcm, sizeof(pcm), &ai, out11,
                              sizeof(out11), 11);
    CHECK(w10 != 0 && w11 != 0 && w11 < w10,
          "v12: pitch-adaptive beats level 10");
    CHECK(w11 > 5 && (out11[0] & 0xfcu) == 0xecu,
          "v12: payload v12 header emitted");
    need = zvx_audio_decoded_size(out11, w11, &ai);
    CHECK(need == sizeof(pcm) &&
              zvx_audio_decode(out11, w11, &ai, dec, need) == 0 &&
              memcmp(dec, pcm, sizeof(pcm)) == 0,
          "v12: roundtrip bit-exact");
    if (w11 > 16) {
        /* Mono, 16384 samples: header + 3-byte uvarint,
         * waste byte at 4, then 4 segment lag/gain pairs. */
        CHECK(out11[4] == 0, "v12: waste byte emitted");
        memcpy(bad, out11, w11);
        bad[4] = 16; /* waste >= depth */
        CHECK(zvx_audio_decode(bad, w11, &ai, dec,
                               sizeof(pcm)) != 0,
              "v12: waste >= depth rejected");
        /* Walk the segment parameters to the substream. */
        pos = 5;
        for (seg = 0; seg < 4; seg++) {
            uint32_t lag = 0;
            int shift = 0;
            size_t lag_pos = pos;
            for (;;) {
                uint8_t b = out11[pos++];
                lag |= (uint32_t)(b & 0x7fu) << shift;
                shift += 7;
                if ((b & 0x80u) == 0)
                    break;
            }
            if (lag > 0) {
                if (seg == 0) {
                    memcpy(bad, out11, w11);
                    bad[pos] = 0; /* gain 0 */
                    CHECK(zvx_audio_decode(bad, w11, &ai, dec,
                                           sizeof(pcm)) != 0,
                          "v12: gain 0 rejected");
                    bad[pos] = 32; /* gain > 31 */
                    CHECK(zvx_audio_decode(bad, w11, &ai, dec,
                                           sizeof(pcm)) != 0,
                          "v12: gain 32 rejected");
                    /* Lag 4097 (uvarint 81 a0 00 needs one
                     * more byte than a 2-byte lag): splice. */
                    memcpy(bad, out11, lag_pos);
                    bad[lag_pos] = 0x81;
                    bad[lag_pos + 1] = 0xa0;
                    bad[lag_pos + 2] = 0x00;
                    memcpy(bad + lag_pos + 3, out11 + pos,
                           w11 - pos);
                    CHECK(zvx_audio_decode(
                              bad, w11 - (pos - lag_pos) + 3,
                              &ai, dec, sizeof(pcm)) != 0,
                          "v12: lag > 4096 rejected");
                }
                pos++; /* gain byte */
            }
        }
        /* Constant predictor type 5 is not allowed. */
        memcpy(bad, out11, w11);
        bad[pos] = 5;
        CHECK(zvx_audio_decode(bad, w11, &ai, dec,
                               sizeof(pcm)) != 0,
              "v12: predictor type 5 rejected");
        memcpy(bad, out11, w11);
        bad[0] = (uint8_t)(out11[0] | 1u);
        CHECK(zvx_audio_decode(bad, w11, &ai, dec,
                               sizeof(pcm)) != 0,
              "v12: coupling on mono rejected");
        CHECK(zvx_audio_decode(out11, w11 / 2, &ai, dec,
                               sizeof(pcm)) != 0,
              "v12: truncated payload rejected");
    }
}

static void test_audio_v13(void)
{
    static uint8_t pcm[16384 * 2];
    static uint8_t out11[16384 * 2 + 1024];
    static uint8_t out12[16384 * 2 + 1024];
    static uint8_t bad[16384 * 2 + 1024];
    static uint8_t dec[16384 * 2];
    static double y[16384];
    zvx_audio_info ai;
    size_t w11, w12, need, pos;
    int i, seg, nseg3 = 0;
    unsigned rng = 777;
    memset(&ai, 0, sizeof(ai));
    ai.sample_rate = 44100; ai.channels = 1;
    ai.bits_per_sample = 16;
    /* Fractional-lag echo: the periodicity sits between
     * samples 316..318, so a 3-tap pitch predictor fits
     * it better than any single tap. */
    for (i = 0; i < 16384; i++) {
        double n, env;
        int32_t v;
        rng = rng * 1664525u + 1013904223u;
        n = ((int32_t)((rng >> 16) & 0xfffu) - 2048) * 2.0;
        env = 0.6 + 0.4 * sin(6.283185307 * 2 * i / 44100.0);
        y[i] = n * env + (i >= 318 ? 0.30 * y[i - 316] +
                                     0.35 * y[i - 317] +
                                     0.20 * y[i - 318]
                                   : 0);
        v = (int32_t)y[i];
        if (v > 32767)
            v = 32767;
        if (v < -32768)
            v = -32768;
        v26_put_sample(pcm, (size_t)i, 1, 2, 0, v);
    }
    w11 = zvx_audio_encode_ex(pcm, sizeof(pcm), &ai, out11,
                              sizeof(out11), 11);
    w12 = zvx_audio_encode_ex(pcm, sizeof(pcm), &ai, out12,
                              sizeof(out12), 12);
    CHECK(w11 != 0 && w12 != 0 && w12 < w11,
          "v13: 3-tap pitch-adaptive beats level 11");
    CHECK(w12 > 5 && (out12[0] & 0xfcu) == 0xdcu,
          "v13: payload v13 header emitted");
    need = zvx_audio_decoded_size(out12, w12, &ai);
    CHECK(need == sizeof(pcm) &&
              zvx_audio_decode(out12, w12, &ai, dec, need) == 0 &&
              memcmp(dec, pcm, sizeof(pcm)) == 0,
          "v13: roundtrip bit-exact");
    if (w12 > 16) {
        /* Mono, 16384 samples: header + 3-byte uvarint,
         * waste byte at 4, then 4 segment headers
         * (uvarint 2*lag + 3-tap flag, then 1 or 3 gain
         * bytes). */
        CHECK(out12[4] == 0, "v13: waste byte emitted");
        memcpy(bad, out12, w12);
        bad[4] = 16; /* waste >= depth */
        CHECK(zvx_audio_decode(bad, w12, &ai, dec,
                               sizeof(pcm)) != 0,
              "v13: waste >= depth rejected");
        pos = 5;
        for (seg = 0; seg < 4; seg++) {
            uint32_t v = 0;
            int shift = 0, taps3, ng;
            size_t lag_pos = pos;
            for (;;) {
                uint8_t b = out12[pos++];
                v |= (uint32_t)(b & 0x7fu) << shift;
                shift += 7;
                if ((b & 0x80u) == 0)
                    break;
            }
            taps3 = (int)(v & 1u);
            ng = v == 0 ? 0 : taps3 ? 3 : 1;
            if (taps3)
                nseg3++;
            if (taps3 && nseg3 == 1) {
                memcpy(bad, out12, w12);
                bad[pos] = 0; bad[pos + 1] = 0;
                bad[pos + 2] = 0; /* all-zero gains */
                CHECK(zvx_audio_decode(bad, w12, &ai, dec,
                                       sizeof(pcm)) != 0,
                      "v13: zero 3-tap gains rejected");
                memcpy(bad, out12, w12);
                bad[pos] = 31; bad[pos + 1] = 31;
                bad[pos + 2] = 0; /* |q| sum 62 > 31 */
                CHECK(zvx_audio_decode(bad, w12, &ai, dec,
                                       sizeof(pcm)) != 0,
                      "v13: gain sum > 31 rejected");
                memcpy(bad, out12, w12);
                bad[pos] = 32; /* gain > 31 */
                CHECK(zvx_audio_decode(bad, w12, &ai, dec,
                                       sizeof(pcm)) != 0,
                      "v13: gain 32 rejected");
                /* Lag 4097 3-tap: v = 8195, uvarint
                 * 83 40; splice over the segment header. */
                memcpy(bad, out12, lag_pos);
                bad[lag_pos] = 0x83;
                bad[lag_pos + 1] = 0x40;
                memcpy(bad + lag_pos + 2, out12 + pos,
                       w12 - pos);
                CHECK(zvx_audio_decode(
                          bad, w12 - (pos - lag_pos) + 2,
                          &ai, dec, sizeof(pcm)) != 0,
                      "v13: lag > 4096 rejected");
                /* 3-tap lag 1: v = 3. */
                memcpy(bad, out12, lag_pos);
                bad[lag_pos] = 3;
                memcpy(bad + lag_pos + 1, out12 + pos,
                       w12 - pos);
                CHECK(zvx_audio_decode(
                          bad, w12 - (pos - lag_pos) + 1,
                          &ai, dec, sizeof(pcm)) != 0,
                      "v13: 3-tap lag 1 rejected");
            }
            pos += (size_t)ng;
        }
        CHECK(nseg3 >= 1, "v13: 3-tap segment emitted");
        /* Constant predictor type 5 is not allowed. */
        memcpy(bad, out12, w12);
        bad[pos] = 5;
        CHECK(zvx_audio_decode(bad, w12, &ai, dec,
                               sizeof(pcm)) != 0,
              "v13: predictor type 5 rejected");
        memcpy(bad, out12, w12);
        bad[0] = (uint8_t)(out12[0] | 1u);
        CHECK(zvx_audio_decode(bad, w12, &ai, dec,
                               sizeof(pcm)) != 0,
              "v13: coupling on mono rejected");
        CHECK(zvx_audio_decode(out12, w12 / 2, &ai, dec,
                               sizeof(pcm)) != 0,
              "v13: truncated payload rejected");
    }
}

static void test_audio_v14(void)
{
    static uint8_t pcm[16384 * 4];
    static uint8_t out12[16384 * 4 + 1024];
    static uint8_t out13[16384 * 4 + 1024];
    static uint8_t bad[16384 * 4 + 1024];
    static uint8_t dec[16384 * 4];
    static double y[16384];
    zvx_audio_info ai;
    size_t w12, w13, need;
    int i;
    unsigned rng = 12345;
    memset(&ai, 0, sizeof(ai));
    ai.sample_rate = 44100; ai.channels = 2;
    ai.bits_per_sample = 16;
    /* Weighted coupling: R is a quarter of L plus small
     * independent noise, so (L, R - floor(8*L/32)) beats
     * every fixed coupling. */
    for (i = 0; i < 16384; i++) {
        double n, m;
        rng = rng * 1664525u + 1013904223u;
        n = ((int32_t)((rng >> 16) & 0xfffu) - 2048) * 3.0;
        y[i] = n + (i >= 200 ? 0.5 * y[i - 200] : 0);
        rng = rng * 1664525u + 1013904223u;
        m = ((int32_t)((rng >> 16) & 0xfffu) - 2048) * 0.7;
        v26_put_sample(pcm, (size_t)i, 2, 2, 0, (int32_t)y[i]);
        v26_put_sample(pcm, (size_t)i, 2, 2, 1,
                       (int32_t)(0.25 * y[i] + m));
    }
    w12 = zvx_audio_encode_ex(pcm, sizeof(pcm), &ai, out12,
                              sizeof(out12), 12);
    w13 = zvx_audio_encode_ex(pcm, sizeof(pcm), &ai, out13,
                              sizeof(out13), 13);
    CHECK(w12 != 0 && w13 != 0 && w13 < w12,
          "v14: weighted coupling beats level 12");
    CHECK(w13 > 6 && (out13[0] & 0xfcu) == 0xd8u,
          "v14: mode 15 header emitted");
    need = zvx_audio_decoded_size(out13, w13, &ai);
    CHECK(need == sizeof(pcm) &&
              zvx_audio_decode(out13, w13, &ai, dec, need) == 0 &&
              memcmp(dec, pcm, sizeof(pcm)) == 0,
          "v14: weighted roundtrip bit-exact");
    if (w13 > 6) {
        /* Header + 3-byte uvarint, form/gain at 4, inner
         * mode at 5. */
        memcpy(bad, out13, w13);
        bad[5] = 6; /* inner mode not allowed */
        CHECK(zvx_audio_decode(bad, w13, &ai, dec,
                               sizeof(pcm)) != 0,
              "v14: bad inner mode rejected");
        memcpy(bad, out13, w13);
        bad[0] = (uint8_t)(out13[0] | 1u);
        CHECK(zvx_audio_decode(bad, w13, &ai, dec,
                               sizeof(pcm)) != 0,
              "v14: coupling bits with mode 15 rejected");
        ai.channels = 1;
        CHECK(zvx_audio_decode(out13, w13, &ai, dec,
                               sizeof(pcm) / 2) != 0,
              "v14: mode 15 on mono rejected");
        ai.channels = 2;
        CHECK(zvx_audio_decode(out13, 5, &ai, dec,
                               sizeof(pcm)) != 0,
              "v14: truncated mode 15 header rejected");
    }
    /* Segmented pitch: predictor character changes per
     * 4096-sample segment and an echo at lag 300 sits on
     * the residuals. */
    ai.channels = 1;
    rng = 777;
    for (i = 0; i < 16384; i++) {
        double f = 200.0 + 300.0 * (i / 4096), n;
        rng = rng * 1664525u + 1013904223u;
        n = ((int32_t)((rng >> 16) & 0xfffu) - 2048) * 1.5;
        y[i] = 6000.0 * sin(6.283185307 * f * i / 44100.0) + n +
               (i >= 300 ? 0.45 * y[i - 300] : 0);
        v26_put_sample(pcm, (size_t)i, 1, 2, 0, (int32_t)y[i]);
    }
    w12 = zvx_audio_encode_ex(pcm, 16384 * 2, &ai, out12,
                              sizeof(out12), 12);
    w13 = zvx_audio_encode_ex(pcm, 16384 * 2, &ai, out13,
                              sizeof(out13), 13);
    CHECK(w12 != 0 && w13 != 0 && w13 < w12,
          "v14: segmented pitch beats level 12");
    CHECK(w13 > 5 && (out13[0] & 0xfcu) == 0xc8u,
          "v14: mode 14 header emitted");
    need = zvx_audio_decoded_size(out13, w13, &ai);
    CHECK(need == 16384 * 2 &&
              zvx_audio_decode(out13, w13, &ai, dec, need) == 0 &&
              memcmp(dec, pcm, 16384 * 2) == 0,
          "v14: segmented pitch roundtrip bit-exact");
    if (w13 > 16) {
        /* Mono, 16384 samples: header + 3-byte uvarint,
         * waste byte at 4. */
        memcpy(bad, out13, w13);
        bad[4] = 16; /* waste >= depth */
        CHECK(zvx_audio_decode(bad, w13, &ai, dec,
                               16384 * 2) != 0,
              "v14: waste >= depth rejected");
        memcpy(bad, out13, w13);
        bad[5] = 5; /* segment predictor type 5 */
        CHECK(zvx_audio_decode(bad, w13, &ai, dec,
                               16384 * 2) != 0,
              "v14: segment predictor type 5 rejected");
        CHECK(zvx_audio_decode(out13, w13 / 2, &ai, dec,
                               16384 * 2) != 0,
              "v14: truncated mode 14 rejected");
    }
    /* Weighted-coupling side-range regression: with
     * |a| > 32 the side channel is coded at depth+1
     * but an opposite-extreme outlier pushes
     * other - floor(a*base/32) outside that range; the
     * encoder must skip that form instead of emitting
     * a payload its own decoder rejects. Cases: a ~ 63
     * and a ~ -64, outlier mid-frame and in the warmup
     * (i = 0), 16- and 24-bit. */
    {
        static uint8_t pcm_big[16384 * 6];
        static uint8_t dec_big[16384 * 6];
        static uint8_t out_big12[16384 * 6 + 1024];
        static uint8_t out_big13[16384 * 6 + 1024];
        int bits, kind;
        for (bits = 16; bits <= 24; bits += 8) {
            for (kind = 0; kind < 3; kind++) {
                int32_t full = (1 << (bits - 1)) - 1;
                size_t plen = (size_t)16384 * 2 * (bits / 8);
                char label[96];
                ai.channels = 2;
                ai.bits_per_sample = bits;
                rng = 4242 + (unsigned)bits * 10u +
                      (unsigned)kind;
                for (i = 0; i < 16384; i++) {
                    double base = 0.30 * full *
                                      sin(i * 0.017) +
                                  0.05 * full *
                                      sin(i * 0.11);
                    int32_t l, r;
                    rng = rng * 1664525u + 1013904223u;
                    r = (int32_t)base;
                    l = (int32_t)((kind == 1 ? -2.0
                                             : 63.0 / 32.0) *
                                      base +
                                  (int)((rng >> 16) % 17u) -
                                  8);
                    if (l > full)
                        l = full;
                    if (l < -full - 1)
                        l = -full - 1;
                    if (kind == 1 && i == 8000) {
                        r = full;
                        l = full;
                    } else if (kind != 1 &&
                               i == (kind == 2 ? 0 : 8000)) {
                        r = -full - 1;
                        l = full;
                    }
                    v26_put_sample(pcm_big, (size_t)i, 2,
                                   bits / 8, 0, l);
                    v26_put_sample(pcm_big, (size_t)i, 2,
                                   bits / 8, 1, r);
                }
                w12 = zvx_audio_encode_ex(
                    pcm_big, plen, &ai, out_big12,
                    sizeof(out_big12), 12);
                w13 = zvx_audio_encode_ex(
                    pcm_big, plen, &ai, out_big13,
                    sizeof(out_big13), 13);
                snprintf(label, sizeof(label),
                         "v14: outlier kind %d %d-bit "
                         "L13 <= L12",
                         kind, bits);
                CHECK(w12 != 0 && w13 != 0 && w13 <= w12,
                      label);
                need = zvx_audio_decoded_size(out_big13,
                                              w13, &ai);
                snprintf(label, sizeof(label),
                         "v14: outlier kind %d %d-bit "
                         "roundtrip bit-exact",
                         kind, bits);
                CHECK(need == plen &&
                          zvx_audio_decode(out_big13, w13,
                                           &ai, dec_big,
                                           need) == 0 &&
                          memcmp(dec_big, pcm_big,
                                 plen) == 0,
                      label);
                if (w13 > 6 &&
                    (out_big13[0] & 0xfcu) == 0xd8u) {
                    /* Mode 15 emitted: its side channel
                     * must fit depth+1 for every sample
                     * (form/gain byte at offset 4). */
                    int form = out_big13[4] >> 7;
                    int a = (out_big13[4] & 0x7fu) - 64;
                    int64_t lo = -((int64_t)1 << bits);
                    int ok = 1;
                    for (i = 0; i < 16384 && ok; i++) {
                        int32_t s[2];
                        int c;
                        for (c = 0; c < 2; c++) {
                            const uint8_t *q =
                                pcm_big +
                                ((size_t)i * 2 + c) *
                                    (bits / 8);
                            int32_t v = q[0] |
                                        (q[1] << 8);
                            if (bits == 24)
                                v |= q[2] << 16;
                            if (v > full)
                                v -= 1 << bits;
                            s[c] = v;
                        }
                        {
                            int64_t base_s =
                                form ? s[0] : s[1];
                            int64_t oth_s =
                                form ? s[1] : s[0];
                            int64_t prod =
                                (int64_t)a * base_s;
                            int64_t side =
                                oth_s -
                                (prod >= 0
                                     ? prod / 32
                                     : -((-prod + 31) /
                                         32));
                            if (side < lo || side > -lo - 1)
                                ok = 0;
                        }
                    }
                    snprintf(label, sizeof(label),
                             "v14: outlier kind %d %d-bit "
                             "mode 15 side in range",
                             kind, bits);
                    CHECK(ok, label);
                }
            }
        }
    }
}


/* Payload v15 (v0.75): mode 16 pitch segment/lag
 * variants exact-chosen at level 14. */
static void test_audio_v15(void)
{
    static uint8_t pcm[16384 * 4];
    static uint8_t out13[16384 * 4 + 1024];
    static uint8_t out14[16384 * 4 + 1024];
    static uint8_t bad[16384 * 4 + 1024];
    static uint8_t dec[16384 * 4];
    static double y[16384];
    zvx_audio_info ai;
    size_t w13, w14, need;
    int i;
    unsigned rng = 999;
    memset(&ai, 0, sizeof(ai));
    ai.sample_rate = 44100; ai.channels = 1;
    ai.bits_per_sample = 16;
    /* Echo at lag 1500 (beyond mode 13's lag search) on a
     * slowly varying tone: variant 1 (lag <= 2048) or the
     * 2048-sample segments should beat level 13. */
    for (i = 0; i < 16384; i++) {
        double n;
        rng = rng * 1664525u + 1013904223u;
        n = ((int32_t)((rng >> 16) & 0xfffu) - 2048) * 1.2;
        y[i] = 5000.0 * sin(6.283185307 * 440.0 * i / 44100.0) +
               n + (i >= 1500 ? 0.55 * y[i - 1500] : 0);
        v26_put_sample(pcm, (size_t)i, 1, 2, 0, (int32_t)y[i]);
    }
    w13 = zvx_audio_encode_ex(pcm, 16384 * 2, &ai, out13,
                              sizeof(out13), 13);
    w14 = zvx_audio_encode_ex(pcm, 16384 * 2, &ai, out14,
                              sizeof(out14), 14);
    CHECK(w13 != 0 && w14 != 0 && w14 <= w13,
          "v15: level 14 never regresses vs level 13");
    need = zvx_audio_decoded_size(out14, w14, &ai);
    CHECK(need == 16384 * 2 &&
              zvx_audio_decode(out14, w14, &ai, dec, need) == 0 &&
              memcmp(dec, pcm, 16384 * 2) == 0,
          "v15: roundtrip bit-exact");
    if (w14 > 8 && (out14[0] & 0xfcu) == 0xccu) {
        /* Mono 16384: header + 3-byte uvarint, waste at 4,
         * variant at 5. */
        CHECK(out14[5] <= 1, "v15: variant byte in range");
        memcpy(bad, out14, w14);
        bad[5] = 2;
        CHECK(zvx_audio_decode(bad, w14, &ai, dec,
                               16384 * 2) != 0,
              "v15: bad variant byte rejected");
        memcpy(bad, out14, w14);
        bad[4] = 16; /* waste >= depth */
        CHECK(zvx_audio_decode(bad, w14, &ai, dec,
                               16384 * 2) != 0,
              "v15: waste >= depth rejected");
        CHECK(zvx_audio_decode(out14, w14 / 2, &ai, dec,
                               16384 * 2) != 0,
              "v15: truncated mode 16 rejected");
    } else {
        CHECK(0, "v15: mode 16 header emitted");
    }
    /* Stereo weighted coupling with inner mode 16 must
     * roundtrip and never regress (inner byte 16). */
    ai.channels = 2;
    rng = 31337;
    for (i = 0; i < 16384; i++) {
        double n, m;
        rng = rng * 1664525u + 1013904223u;
        n = ((int32_t)((rng >> 16) & 0xfffu) - 2048) * 3.0;
        y[i] = n + (i >= 1500 ? 0.5 * y[i - 1500] : 0);
        rng = rng * 1664525u + 1013904223u;
        m = ((int32_t)((rng >> 16) & 0xfffu) - 2048) * 0.7;
        v26_put_sample(pcm, (size_t)i, 2, 2, 0, (int32_t)y[i]);
        v26_put_sample(pcm, (size_t)i, 2, 2, 1,
                       (int32_t)(0.25 * y[i] + m));
    }
    w13 = zvx_audio_encode_ex(pcm, sizeof(pcm), &ai, out13,
                              sizeof(out13), 13);
    w14 = zvx_audio_encode_ex(pcm, sizeof(pcm), &ai, out14,
                              sizeof(out14), 14);
    CHECK(w13 != 0 && w14 != 0 && w14 <= w13,
          "v15: stereo level 14 never regresses");
    need = zvx_audio_decoded_size(out14, w14, &ai);
    CHECK(need == sizeof(pcm) &&
              zvx_audio_decode(out14, w14, &ai, dec, need) == 0 &&
              memcmp(dec, pcm, sizeof(pcm)) == 0,
          "v15: stereo roundtrip bit-exact");
    if (w14 > 6 && (out14[0] & 0xfcu) == 0xd8u) {
        memcpy(bad, out14, w14);
        bad[5] = 17; /* inner mode not allowed */
        CHECK(zvx_audio_decode(bad, w14, &ai, dec,
                               sizeof(pcm)) != 0,
              "v15: bad inner mode 17 rejected");
    }
}

/* Payload v16 (mode 17, fine-gain weighted coupling):
 * stereo 24-bit with a channel ratio the /32 gain grid
 * cannot represent (0.731) must beat level 14, roundtrip
 * bit-exact, and reject corrupt form/gain/inner bytes. */
static void test_audio_v16(void)
{
    static uint8_t pcm[16384 * 6];
    static uint8_t out14[16384 * 6 + 1024];
    static uint8_t out15[16384 * 6 + 1024];
    static uint8_t bad[16384 * 6 + 1024];
    static uint8_t dec[16384 * 6];
    static double y[16384];
    zvx_audio_info ai;
    size_t w14, w15, need;
    int i;
    unsigned rng = 4242;
    memset(&ai, 0, sizeof(ai));
    ai.sample_rate = 44100; ai.channels = 2;
    ai.bits_per_sample = 24;
    for (i = 0; i < 16384; i++) {
        double n, m;
        rng = rng * 1664525u + 1013904223u;
        n = ((int32_t)((rng >> 16) & 0xfffu) - 2048) * 900.0;
        y[i] = n + (i >= 211 ? 0.5 * y[i - 211] : 0);
        rng = rng * 1664525u + 1013904223u;
        m = ((int32_t)((rng >> 16) & 0xfffu) - 2048) * 8.0;
        v26_put_sample(pcm, (size_t)i, 2, 3, 0, (int32_t)y[i]);
        v26_put_sample(pcm, (size_t)i, 2, 3, 1,
                       (int32_t)(0.731 * y[i] + m));
    }
    w14 = zvx_audio_encode_ex(pcm, sizeof(pcm), &ai, out14,
                              sizeof(out14), 14);
    w15 = zvx_audio_encode_ex(pcm, sizeof(pcm), &ai, out15,
                              sizeof(out15), 15);
    CHECK(w14 != 0 && w15 != 0 && w15 < w14,
          "v16: level 15 beats level 14 on fine-gain ratio");
    need = zvx_audio_decoded_size(out15, w15, &ai);
    CHECK(need == sizeof(pcm) &&
              zvx_audio_decode(out15, w15, &ai, dec, need) == 0 &&
              memcmp(dec, pcm, sizeof(pcm)) == 0,
          "v16: roundtrip bit-exact");
    if (w15 > 8 && (out15[0] & 0xfcu) == 0xe4u) {
        /* Header + 3-byte uvarint: form at 4, gain i16 LE
         * at 5..6, inner mode at 7. */
        CHECK(out15[4] <= 1, "v16: form byte in range");
        memcpy(bad, out15, w15);
        bad[4] = 2;
        CHECK(zvx_audio_decode(bad, w15, &ai, dec,
                               sizeof(pcm)) != 0,
              "v16: bad form byte rejected");
        memcpy(bad, out15, w15);
        bad[5] = 0x00; bad[6] = 0x02; /* gain 512 > 255 */
        CHECK(zvx_audio_decode(bad, w15, &ai, dec,
                               sizeof(pcm)) != 0,
              "v16: out-of-range gain rejected");
        memcpy(bad, out15, w15);
        bad[7] = 17; /* inner mode not allowed */
        CHECK(zvx_audio_decode(bad, w15, &ai, dec,
                               sizeof(pcm)) != 0,
              "v16: bad inner mode rejected");
        CHECK(zvx_audio_decode(out15, w15 / 2, &ai, dec,
                               sizeof(pcm)) != 0,
              "v16: truncated mode 17 rejected");
    } else {
        CHECK(0, "v16: mode 17 header emitted");
    }
    /* Mono and 16-bit stereo never regress at level 15. */
    ai.channels = 1;
    w14 = zvx_audio_encode_ex(pcm, 16384 * 3, &ai, out14,
                              sizeof(out14), 14);
    w15 = zvx_audio_encode_ex(pcm, 16384 * 3, &ai, out15,
                              sizeof(out15), 15);
    CHECK(w14 != 0 && w15 == w14 &&
              memcmp(out14, out15, w14) == 0,
          "v16: mono level 15 identical to level 14");
}


/* Payload v17 (mode 18, FIR weighted coupling): stereo
 * 24-bit where one channel is a 3-tap FIR of the other
 * (0.55*y[i] + 0.28*y[i-1] - 0.12*y[i+1]) must beat
 * level 15, roundtrip bit-exact, and reject corrupt
 * coupling-bits/gain/inner bytes. Mode 18 reuses the
 * mode 15 header combination with coupling bits 1/2
 * (form 0/1); coupling bits 3 are reserved. */
static void test_audio_v17(void)
{
    static uint8_t pcm[16384 * 6];
    static uint8_t out15[16384 * 6 + 1024];
    static uint8_t out16[16384 * 6 + 1024];
    static uint8_t bad[16384 * 6 + 1024];
    static uint8_t dec[16384 * 6];
    static double y[16384];
    zvx_audio_info ai;
    size_t w15, w16, need;
    int i;
    unsigned rng = 4242;
    memset(&ai, 0, sizeof(ai));
    ai.sample_rate = 44100; ai.channels = 2;
    ai.bits_per_sample = 24;
    for (i = 0; i < 16384; i++) {
        double n;
        rng = rng * 1664525u + 1013904223u;
        n = ((int32_t)((rng >> 16) & 0xfffu) - 2048) * 900.0;
        y[i] = n + (i >= 211 ? 0.5 * y[i - 211] : 0);
    }
    for (i = 0; i < 16384; i++) {
        double m, yp = i > 0 ? y[i - 1] : 0;
        double yn = i + 1 < 16384 ? y[i + 1] : 0;
        rng = rng * 1664525u + 1013904223u;
        m = ((int32_t)((rng >> 16) & 0xfffu) - 2048) * 8.0;
        v26_put_sample(pcm, (size_t)i, 2, 3, 0, (int32_t)y[i]);
        v26_put_sample(pcm, (size_t)i, 2, 3, 1,
                       (int32_t)(0.55 * y[i] + 0.28 * yp -
                                 0.12 * yn + m));
    }
    w15 = zvx_audio_encode_ex(pcm, sizeof(pcm), &ai, out15,
                              sizeof(out15), 15);
    w16 = zvx_audio_encode_ex(pcm, sizeof(pcm), &ai, out16,
                              sizeof(out16), 16);
    CHECK(w15 != 0 && w16 != 0 && w16 < w15,
          "v17: level 16 beats level 15 on FIR coupling");
    need = zvx_audio_decoded_size(out16, w16, &ai);
    CHECK(need == sizeof(pcm) &&
              zvx_audio_decode(out16, w16, &ai, dec, need) == 0 &&
              memcmp(dec, pcm, sizeof(pcm)) == 0,
          "v17: roundtrip bit-exact");
    if (w16 > 12 && (out16[0] & 0xfcu) == 0xd8u &&
        (out16[0] & 0x03u) != 0) {
        /* Header + 3-byte uvarint: gains a/b/c i16 LE at
         * 4..9, inner mode at 10. */
        CHECK((out16[0] & 0x03u) <= 2,
              "v17: form coupling bits in range");
        memcpy(bad, out16, w16);
        bad[0] = (uint8_t)((bad[0] & 0xfcu) | 3u);
        CHECK(zvx_audio_decode(bad, w16, &ai, dec,
                               sizeof(pcm)) != 0,
              "v17: reserved coupling bits 3 rejected");
        memcpy(bad, out16, w16);
        bad[4] = 0x00; bad[5] = 0x02; /* gain a = 512 > 511 */
        CHECK(zvx_audio_decode(bad, w16, &ai, dec,
                               sizeof(pcm)) != 0,
              "v17: out-of-range gain a rejected");
        memcpy(bad, out16, w16);
        bad[6] = 0xff; bad[7] = 0xfd; /* gain b = -513 */
        CHECK(zvx_audio_decode(bad, w16, &ai, dec,
                               sizeof(pcm)) != 0,
              "v17: out-of-range gain b rejected");
        memcpy(bad, out16, w16);
        bad[10] = 18; /* inner mode not allowed */
        CHECK(zvx_audio_decode(bad, w16, &ai, dec,
                               sizeof(pcm)) != 0,
              "v17: bad inner mode rejected");
        CHECK(zvx_audio_decode(out16, w16 / 2, &ai, dec,
                               sizeof(pcm)) != 0,
              "v17: truncated mode 18 rejected");
    } else {
        CHECK(0, "v17: mode 18 header emitted");
    }
    /* Mono never regresses at level 16 (identical bytes). */
    ai.channels = 1;
    w15 = zvx_audio_encode_ex(pcm, 16384 * 3, &ai, out15,
                              sizeof(out15), 15);
    w16 = zvx_audio_encode_ex(pcm, 16384 * 3, &ai, out16,
                              sizeof(out16), 16);
    CHECK(w15 != 0 && w16 == w15 &&
              memcmp(out15, out16, w15) == 0,
          "v17: mono level 16 identical to level 15");
}

/* Payload v18 (mode 19, segmented FIR weighted
 * coupling): stereo 24-bit where one channel is a
 * 3-tap FIR of the other with gains drifting per
 * 4096-sample segment must beat level 16, roundtrip
 * bit-exact, and reject corrupt coupling-bits/gain/
 * inner bytes. Mode 19 reuses the mode 17 header
 * combination with coupling bits 1/2 (form 0/1);
 * coupling bits 3 are reserved. */
static void test_audio_v18(void)
{
    static uint8_t pcm[16384 * 6];
    static uint8_t out16[16384 * 6 + 1024];
    static uint8_t out17[16384 * 6 + 1024];
    static uint8_t bad[16384 * 6 + 1024];
    static uint8_t dec[16384 * 6];
    static double y[16384];
    zvx_audio_info ai;
    size_t w16, w17, need;
    int i;
    unsigned rng = 4242;
    memset(&ai, 0, sizeof(ai));
    ai.sample_rate = 44100; ai.channels = 2;
    ai.bits_per_sample = 24;
    for (i = 0; i < 16384; i++) {
        double n;
        rng = rng * 1664525u + 1013904223u;
        n = ((int32_t)((rng >> 16) & 0xfffu) - 2048) * 900.0;
        y[i] = n + (i >= 211 ? 0.5 * y[i - 211] : 0);
    }
    for (i = 0; i < 16384; i++) {
        int seg = i / 4096;
        double a = 0.48 + 0.05 * seg;
        double b = 0.34 - 0.04 * seg;
        double c = -0.16 + 0.03 * seg;
        double m, yp = i > 0 ? y[i - 1] : 0;
        double yn = i + 1 < 16384 ? y[i + 1] : 0;
        rng = rng * 1664525u + 1013904223u;
        m = ((int32_t)((rng >> 16) & 0xfffu) - 2048) * 8.0;
        v26_put_sample(pcm, (size_t)i, 2, 3, 0, (int32_t)y[i]);
        v26_put_sample(pcm, (size_t)i, 2, 3, 1,
                       (int32_t)(a * y[i] + b * yp + c * yn + m));
    }
    w16 = zvx_audio_encode_ex(pcm, sizeof(pcm), &ai, out16,
                              sizeof(out16), 16);
    w17 = zvx_audio_encode_ex(pcm, sizeof(pcm), &ai, out17,
                              sizeof(out17), 17);
    CHECK(w16 != 0 && w17 != 0 && w17 < w16,
          "v18: level 17 beats level 16 on segmented FIR");
    need = zvx_audio_decoded_size(out17, w17, &ai);
    CHECK(need == sizeof(pcm) &&
              zvx_audio_decode(out17, w17, &ai, dec, need) == 0 &&
              memcmp(dec, pcm, sizeof(pcm)) == 0,
          "v18: roundtrip bit-exact");
    if (w17 > 30 && (out17[0] & 0xfcu) == 0xe4u &&
        (out17[0] & 0x03u) != 0) {
        /* Header + 3-byte uvarint: 4 segments of i16 LE
         * gains a/b/c at 4..27, inner mode at 28. */
        CHECK((out17[0] & 0x03u) <= 2,
              "v18: form coupling bits in range");
        memcpy(bad, out17, w17);
        bad[0] = (uint8_t)((bad[0] & 0xfcu) | 3u);
        CHECK(zvx_audio_decode(bad, w17, &ai, dec,
                               sizeof(pcm)) != 0,
              "v18: reserved coupling bits 3 rejected");
        memcpy(bad, out17, w17);
        bad[4] = 0x00; bad[5] = 0x02; /* seg 0 gain a = 512 */
        CHECK(zvx_audio_decode(bad, w17, &ai, dec,
                               sizeof(pcm)) != 0,
              "v18: out-of-range gain a rejected");
        memcpy(bad, out17, w17);
        bad[24] = 0xff; bad[25] = 0xfd; /* seg 3 gain b = -513 */
        CHECK(zvx_audio_decode(bad, w17, &ai, dec,
                               sizeof(pcm)) != 0,
              "v18: out-of-range gain b rejected");
        memcpy(bad, out17, w17);
        bad[28] = 19; /* inner mode not allowed */
        CHECK(zvx_audio_decode(bad, w17, &ai, dec,
                               sizeof(pcm)) != 0,
              "v18: bad inner mode rejected");
        CHECK(zvx_audio_decode(out17, w17 / 2, &ai, dec,
                               sizeof(pcm)) != 0,
              "v18: truncated mode 19 rejected");
        CHECK(zvx_audio_decode(out17, 20, &ai, dec,
                               sizeof(pcm)) != 0,
              "v18: short gain header rejected");
    } else {
        CHECK(0, "v18: mode 19 header emitted");
    }
    /* Mono never regresses at level 17 (identical bytes). */
    ai.channels = 1;
    w16 = zvx_audio_encode_ex(pcm, 16384 * 3, &ai, out16,
                              sizeof(out16), 16);
    w17 = zvx_audio_encode_ex(pcm, 16384 * 3, &ai, out17,
                              sizeof(out17), 17);
    CHECK(w16 != 0 && w17 == w16 &&
              memcmp(out16, out17, w16) == 0,
          "v18: mono level 17 identical to level 16");
}

/* Encode level 19 (v0.90, encoder-only): lowered FIR
 * proxy trial gate, exact-chosen against level 18, so
 * level 19 never exceeds level 18, round-trips
 * bit-exact, and mono is identical bytes. No format
 * change (payload v19, container v45). */
static void test_audio_level19(void)
{
    static uint8_t pcm[16384 * 6];
    static uint8_t out18[16384 * 6 + 1024];
    static uint8_t out19[16384 * 6 + 1024];
    static uint8_t dec[16384 * 6];
    static double y[16384];
    zvx_audio_info ai;
    size_t w18, w19, need;
    int i;
    unsigned rng = 4242;
    memset(&ai, 0, sizeof(ai));
    ai.sample_rate = 44100; ai.channels = 2;
    ai.bits_per_sample = 24;
    for (i = 0; i < 16384; i++) {
        double n;
        rng = rng * 1664525u + 1013904223u;
        n = ((int32_t)((rng >> 16) & 0xfffu) - 2048) * 900.0;
        y[i] = n + (i >= 211 ? 0.5 * y[i - 211] : 0);
    }
    for (i = 0; i < 16384; i++) {
        int seg = i / 4096;
        double a = 0.48 + 0.05 * seg;
        double b = 0.34 - 0.04 * seg;
        double c = -0.16 + 0.03 * seg;
        double m, yp = i > 0 ? y[i - 1] : 0;
        double yn = i + 1 < 16384 ? y[i + 1] : 0;
        rng = rng * 1664525u + 1013904223u;
        m = ((int32_t)((rng >> 16) & 0xfffu) - 2048) * 8.0;
        v26_put_sample(pcm, (size_t)i, 2, 3, 0, (int32_t)y[i]);
        v26_put_sample(pcm, (size_t)i, 2, 3, 1,
                       (int32_t)(a * y[i] + b * yp + c * yn + m));
    }
    w18 = zvx_audio_encode_ex(pcm, sizeof(pcm), &ai, out18,
                              sizeof(out18), 18);
    w19 = zvx_audio_encode_ex(pcm, sizeof(pcm), &ai, out19,
                              sizeof(out19), 19);
    CHECK(w18 != 0 && w19 != 0 && w19 <= w18,
          "level19: never exceeds level 18");
    need = zvx_audio_decoded_size(out19, w19, &ai);
    CHECK(need == sizeof(pcm) &&
              zvx_audio_decode(out19, w19, &ai, dec, need) == 0 &&
              memcmp(dec, pcm, sizeof(pcm)) == 0,
          "level19: roundtrip bit-exact");
    ai.channels = 1;
    w18 = zvx_audio_encode_ex(pcm, 16384 * 3, &ai, out18,
                              sizeof(out18), 18);
    w19 = zvx_audio_encode_ex(pcm, 16384 * 3, &ai, out19,
                              sizeof(out19), 19);
    CHECK(w18 != 0 && w19 == w18 &&
              memcmp(out18, out19, w18) == 0,
          "level19: mono identical to level 18");
}

/* Container v31 (v0.56): written only for streams with
 * audio, every video type (v24 payload codec for 8-bit
 * RGB, v3 payload codec for HDR/alpha, coded audio
 * payload v6 exact-chosen). Round-trips below cover
 * RGB/HDR/alpha + audio at the default version, v30/v29
 * compatibility writing/decoding, and corrupt v31
 * header rejection. */
static uint32_t v31_roundtrip(const char *name, int depth,
                              int alpha, int write_version,
                              int expect_version)
{
    zvx_video_info vi, vi2;
    zvx_audio_info ai, ai2;
    zvx_encoder *enc;
    zvx_decoder *dec;
    zvx_container_state ws, rs;
    zvx_index_entry entries[3];
    zvx_index_entry *back = NULL;
    zvx_chapter *chapters = NULL;
    size_t nback = 0, nch = 0;
    uint16_t *planes[4], *dplanes[4];
    static uint8_t pcm[4096 * 4];
    uint8_t *coded_buf;
    size_t coded_cap, out_len = 0;
    FILE *f;
    int has_audio = 0, version = 0, rc, coded = -1, ch, i;
    int maxv = (1 << depth) - 1;
    uint32_t plen = 0;
    char label[128];

    memset(&vi, 0, sizeof(vi));
    vi.width = 64; vi.height = 48; vi.fps_num = 30;
    vi.fps_den = 1; vi.color = ZVX_COLOR_RGB;
    vi.bit_depth = (uint8_t)depth;
    vi.transfer = depth > 8 ? ZVX_TRANSFER_PQ
                            : ZVX_TRANSFER_SDR;
    vi.has_alpha = (uint8_t)alpha;
    memset(&ai, 0, sizeof(ai));
    ai.sample_rate = 44100; ai.channels = 2;
    ai.bits_per_sample = 16;
    for (ch = 0; ch < 4; ch++) {
        planes[ch] = (uint16_t *)malloc(64 * 48 * 2);
        dplanes[ch] = (uint16_t *)malloc(64 * 48 * 2);
        for (i = 0; i < 64 * 48; i++)
            planes[ch][i] = (uint16_t)(
                ((i % 64) * 3 + (i / 64) * 5 + ch * 37) %
                (maxv + 1));
    }
    for (i = 0; i < 4096; i++) {
        int32_t l = (int32_t)(9000 * ((i % 200) - 100) / 100) +
                    (int32_t)(4000 * ((i % 57) - 28) / 28);
        v26_put_sample(pcm, (size_t)i, 2, 2, 0, l);
        v26_put_sample(pcm, (size_t)i, 2, 2, 1,
                       l + (int32_t)(300 * ((i % 31) - 15) / 15));
    }
    enc = zvx_encoder_create(&vi, &ai);
    coded_cap = zvx_encode_frame_max_size(&vi);
    coded_buf = (uint8_t *)malloc(coded_cap);
    f = tmpfile();
    snprintf(label, sizeof(label), "v31 %s: setup", name);
    CHECK(enc != NULL && coded_buf != NULL && f != NULL, label);
    if (enc == NULL || coded_buf == NULL || f == NULL) {
        if (f != NULL)
            fclose(f);
        return 0;
    }
    memset(entries, 0, sizeof(entries));
    rc = write_version > 0
             ? zvx_write_header_ex(f, &vi, &ai, write_version)
             : zvx_write_header(f, &vi, &ai);
    zvx_container_state_init(&ws, expect_version);
    /* Keyframe, audio, predicted frame (planes nudged). */
    {
        zvx_frame frame;
        int fr;
        for (fr = 0; fr < 2 && rc == ZVX_OK; fr++) {
            memset(&frame, 0, sizeof(frame));
            frame.width = 64; frame.height = 48;
            for (ch = 0; ch < 4; ch++) {
                frame.planes[ch] = planes[ch];
                frame.stride[ch] = 64;
            }
            rc = fr == 0
                     ? zvx_encode_keyframe(enc, &frame, coded_buf,
                                           coded_cap, &out_len)
                     : zvx_encode_frame(enc, &frame, coded_buf,
                                        coded_cap, &out_len);
            if (rc != ZVX_OK)
                break;
            entries[fr * 2].frame_no = (uint32_t)fr;
            entries[fr * 2].offset = (uint64_t)ftell(f);
            entries[fr * 2].type = 'V';
            entries[fr * 2].keyframe = fr == 0;
            entries[fr * 2].payload_len = (uint32_t)out_len;
            rc = zvx_write_frame_header_ex(f, &ws, 'V',
                                           (uint32_t)fr,
                                           (uint32_t)out_len);
            if (rc == ZVX_OK &&
                fwrite(coded_buf, 1, out_len, f) != out_len)
                rc = -1;
            if (fr == 0 && rc == ZVX_OK) {
                entries[1].frame_no = 0;
                entries[1].offset = (uint64_t)ftell(f);
                entries[1].type = 'A';
                rc = zvx_write_audio_frame(f, &ws, &ai, 0, pcm,
                                           sizeof(pcm), &coded,
                                           &plen);
                entries[1].payload_len = plen;
                entries[1].coded = (uint8_t)coded;
                for (ch = 0; ch < 4; ch++)
                    for (i = 0; i < 64 * 48; i++)
                        planes[ch][i] = (uint16_t)(
                            (planes[ch][i] + 1) % (maxv + 1));
            }
        }
    }
    snprintf(label, sizeof(label), "v31 %s: written coded",
             name);
    CHECK(rc == ZVX_OK && coded == 1 && plen < sizeof(pcm),
          label);
    snprintf(label, sizeof(label), "v31 %s: packed index",
             name);
    CHECK(zvx_write_index_ex(f, entries, 3, NULL, 0,
                             expect_version) == 0,
          label);
    rewind(f);
    rc = zvx_read_header_ex(f, &vi2, &ai2, &has_audio,
                            &version);
    snprintf(label, sizeof(label), "v31 %s: header back v%d",
             name, expect_version);
    CHECK(rc == ZVX_OK && version == expect_version &&
              has_audio && vi2.bit_depth == vi.bit_depth &&
              vi2.has_alpha == vi.has_alpha,
          label);
    zvx_container_state_init(&rs, version);
    dec = zvx_decoder_create();
    zvx_decoder_set_container_version(dec, version);
    zvx_decoder_set_video_info(dec, &vi2);
    for (i = 0; i < 3; i++) {
        uint8_t type = 0, *payload = NULL;
        uint32_t frame_no = 0;
        size_t payload_len = 0;
        rc = zvx_read_frame_ex(f, &rs, &type, &frame_no,
                               &payload, &payload_len);
        if (rc == ZVX_OK && type == 'V') {
            zvx_frame dframe;
            memset(&dframe, 0, sizeof(dframe));
            dframe.width = 64; dframe.height = 48;
            for (ch = 0; ch < 4; ch++) {
                dframe.planes[ch] =
                    ch == 3 && !alpha ? NULL : dplanes[ch];
                dframe.stride[ch] = 64;
            }
            rc = zvx_decode_frame(dec, payload, payload_len,
                                  &dframe);
            snprintf(label, sizeof(label),
                     "v31 %s: video %u bit-exact", name,
                     frame_no);
            {
                int same = rc == ZVX_OK;
                int nch2 = alpha ? 4 : 3;
                for (ch = 0; ch < nch2 && same; ch++)
                    if (memcmp(planes[ch], dplanes[ch],
                               64 * 48 * 2) != 0)
                        same = 0;
                /* Frame 0 was the pre-nudge planes. */
                if (frame_no == 0) {
                    same = rc == ZVX_OK;
                    for (ch = 0; ch < nch2 && same; ch++) {
                        int j;
                        for (j = 0; j < 64 * 48; j++)
                            if (dplanes[ch][j] !=
                                (uint16_t)((planes[ch][j] +
                                            maxv) %
                                           (maxv + 1)))
                                same = 0;
                    }
                }
                CHECK(same, label);
            }
        } else if (rc == ZVX_OK && type == 'A') {
            static uint8_t out[4096 * 4];
            size_t out_len2 = 0;
            /* Payload v11 / mode 11 header (bits 7+6 set,
             * partition field 2, entropy field 2) may only
             * appear in container v37+, payload v12 /
             * mode 12 (partition field 3, entropy field 2)
             * only in container v38+, and payload v13 /
             * mode 13 (partition field 3, entropy field 1)
             * only in container v39, and payload v14 /
             * modes 14/15 (partition field 2, entropy
             * field 0/1) only in container v40. */
            snprintf(label, sizeof(label),
                     "v31 %s: mode 11 only in v37+", name);
            CHECK(payload_len == 0 ||
                      (payload[0] & 0xfc) != 0xe8 ||
                      expect_version >= 37,
                  label);
            snprintf(label, sizeof(label),
                     "v31 %s: mode 12 only in v38+", name);
            CHECK(payload_len == 0 ||
                      (payload[0] & 0xfc) != 0xec ||
                      expect_version >= 38,
                  label);
            snprintf(label, sizeof(label),
                     "v31 %s: mode 13 only in v39+", name);
            CHECK(payload_len == 0 ||
                      (payload[0] & 0xfc) != 0xdc ||
                      expect_version >= 39,
                  label);
            snprintf(label, sizeof(label),
                     "v31 %s: modes 14/15 only in v40+", name);
            CHECK(payload_len == 0 ||
                      ((payload[0] & 0xfc) != 0xc8 &&
                       !((payload[0] & 0xfc) == 0xd8 &&
                         (payload[0] & 0x03) == 0)) ||
                      expect_version >= 40,
                  label);
            snprintf(label, sizeof(label),
                     "v31 %s: mode 18 only in v43", name);
            CHECK(payload_len == 0 ||
                      !((payload[0] & 0xfc) == 0xd8 &&
                        (payload[0] & 0x03) != 0) ||
                      expect_version >= 43,
                  label);
            snprintf(label, sizeof(label),
                     "v31 %s: mode 16 only in v41+", name);
            CHECK(payload_len == 0 ||
                      (payload[0] & 0xfc) != 0xcc ||
                      expect_version >= 41,
                  label);
            snprintf(label, sizeof(label),
                     "v31 %s: mode 17 only in v42+", name);
            CHECK(payload_len == 0 ||
                      !((payload[0] & 0xfc) == 0xe4 &&
                        (payload[0] & 0x03) == 0) ||
                      expect_version >= 42,
                  label);
            snprintf(label, sizeof(label),
                     "v31 %s: mode 19 only in v44", name);
            CHECK(payload_len == 0 ||
                      !((payload[0] & 0xfc) == 0xe4 &&
                        (payload[0] & 0x03) != 0) ||
                      expect_version >= 44,
                  label);
            snprintf(label, sizeof(label),
                     "v31 %s: mode 20 only in v45", name);
            CHECK(payload_len == 0 ||
                      (payload[0] & 0xc0) != 0x40 ||
                      expect_version >= 45,
                  label);
            snprintf(label, sizeof(label),
                     "v31 %s: audio bit-exact", name);
            CHECK(rs.last_audio_coded == 1 &&
                      zvx_decode_audio_payload(
                          payload, payload_len, &ai2, out,
                          sizeof(out), &out_len2) == ZVX_OK &&
                      out_len2 == sizeof(pcm) &&
                      memcmp(out, pcm, sizeof(pcm)) == 0,
                  label);
        } else {
            snprintf(label, sizeof(label),
                     "v31 %s: frame %d readable", name, i);
            CHECK(0, label);
        }
        free(payload);
    }
    snprintf(label, sizeof(label), "v31 %s: index back", name);
    CHECK(zvx_read_index(f, &back, &nback, &chapters, &nch) ==
                  0 &&
              nback == 3 && back[1].coded == 1,
          label);
    free(back);
    zvx_decoder_destroy(dec);
    zvx_encoder_destroy(enc);
    free(coded_buf);
    for (ch = 0; ch < 4; ch++) {
        free(planes[ch]);
        free(dplanes[ch]);
    }
    fclose(f);
    return plen;
}

static void test_container_v31(void)
{
    uint32_t plen31, plen39, plen38, plen37, plen36, plen30,
        plen29;
    zvx_video_info vi;
    zvx_audio_info ai;
    int i;

    plen31 = v31_roundtrip("RGB+audio", 8, 0, 0, 45);
    v31_roundtrip("HDR10+audio", 10, 0, 0, 45);
    v31_roundtrip("alpha+audio", 8, 1, 0, 45);
    v31_roundtrip("HDR12+alpha+audio", 12, 1, 0, 45);
    /* Compatibility: v44 writing and decoding still work,
     * and v45 audio never regresses against it. */
    {
        uint32_t plen44 = v31_roundtrip(
            "RGB+audio v44 compat", 8, 0, 44, 44);
        v31_roundtrip("HDR10+audio v44 compat", 10, 0, 44,
                      44);
        v31_roundtrip("alpha+audio v44 compat", 8, 1, 44,
                      44);
        CHECK(plen31 > 0 && plen31 <= plen44,
              "v45: audio payload never regresses vs v44");
        plen31 = plen44;
    }
    /* Compatibility: v43 writing and decoding still work,
     * and v44 audio never regresses against it. */
    {
        uint32_t plen43 = v31_roundtrip(
            "RGB+audio v43 compat", 8, 0, 43, 43);
        v31_roundtrip("HDR10+audio v43 compat", 10, 0, 43,
                      43);
        v31_roundtrip("alpha+audio v43 compat", 8, 1, 43,
                      43);
        CHECK(plen31 > 0 && plen31 <= plen43,
              "v44: audio payload never regresses vs v43");
        plen31 = plen43;
    }
    /* Compatibility: v42 writing and decoding still work,
     * and v43 audio never regresses against it. */
    {
        uint32_t plen42 = v31_roundtrip(
            "RGB+audio v42 compat", 8, 0, 42, 42);
        v31_roundtrip("HDR10+audio v42 compat", 10, 0, 42,
                      42);
        v31_roundtrip("alpha+audio v42 compat", 8, 1, 42,
                      42);
        CHECK(plen31 > 0 && plen31 <= plen42,
              "v43: audio payload never regresses vs v42");
        plen31 = plen42;
    }
    /* Compatibility: v41 writing and decoding still work,
     * and v42 audio never regresses against it. */
    {
        uint32_t plen41 = v31_roundtrip(
            "RGB+audio v41 compat", 8, 0, 41, 41);
        v31_roundtrip("HDR10+audio v41 compat", 10, 0, 41,
                      41);
        v31_roundtrip("alpha+audio v41 compat", 8, 1, 41,
                      41);
        CHECK(plen31 > 0 && plen31 <= plen41,
              "v42: audio payload never regresses vs v41");
        plen31 = plen41;
    }
    /* Compatibility: v40 writing and decoding still work,
     * and v41 audio never regresses against it. */
    {
        uint32_t plen40 = v31_roundtrip(
            "RGB+audio v40 compat", 8, 0, 40, 40);
        v31_roundtrip("HDR10+audio v40 compat", 10, 0, 40,
                      40);
        v31_roundtrip("alpha+audio v40 compat", 8, 1, 40,
                      40);
        CHECK(plen31 > 0 && plen31 <= plen40,
              "v41: audio payload never regresses vs v40");
        plen31 = plen40;
    }
    /* Compatibility: v39 writing and decoding still work,
     * and v40 audio never regresses against it. */
    plen39 = v31_roundtrip("RGB+audio v39 compat", 8, 0, 39,
                           39);
    v31_roundtrip("HDR10+audio v39 compat", 10, 0, 39, 39);
    v31_roundtrip("alpha+audio v39 compat", 8, 1, 39, 39);
    CHECK(plen31 > 0 && plen31 <= plen39,
          "v40: audio payload never regresses vs v39");
    /* Compatibility: v38 writing and decoding still work,
     * and v39 audio never regresses against it. */
    plen38 = v31_roundtrip("RGB+audio v38 compat", 8, 0, 38,
                           38);
    v31_roundtrip("HDR10+audio v38 compat", 10, 0, 38, 38);
    v31_roundtrip("alpha+audio v38 compat", 8, 1, 38, 38);
    CHECK(plen39 > 0 && plen39 <= plen38,
          "v39: audio payload never regresses vs v38");
    /* Compatibility: v37 writing and decoding still work,
     * and v38 audio never regresses against it. */
    plen37 = v31_roundtrip("RGB+audio v37 compat", 8, 0, 37,
                           37);
    v31_roundtrip("HDR10+audio v37 compat", 10, 0, 37, 37);
    v31_roundtrip("alpha+audio v37 compat", 8, 1, 37, 37);
    CHECK(plen38 > 0 && plen38 <= plen37,
          "v38: audio payload never regresses vs v37");
    /* Compatibility: v36 writing and decoding still work,
     * and v37 audio never regresses against it. */
    plen36 = v31_roundtrip("RGB+audio v36 compat", 8, 0, 36,
                           36);
    v31_roundtrip("HDR10+audio v36 compat", 10, 0, 36, 36);
    v31_roundtrip("alpha+audio v36 compat", 8, 1, 36, 36);
    CHECK(plen37 > 0 && plen37 <= plen36,
          "v37: audio payload never regresses vs v36");
    /* Compatibility: v32 (RGB) / v31 (HDR, alpha) writing
     * and decoding still work. */
    v31_roundtrip("RGB+audio v32 compat", 8, 0, 32, 32);
    v31_roundtrip("HDR10+audio v31 compat", 10, 0, 31, 31);
    v31_roundtrip("alpha+audio v31 compat", 8, 1, 31, 31);
    /* Compatibility: v30 (RGB) / v29 (HDR, alpha) writing
     * and decoding still work, and v31 audio never
     * regresses against them on the same PCM. */
    plen30 = v31_roundtrip("RGB+audio v30 compat", 8, 0, 30,
                           30);
    plen29 = v31_roundtrip("HDR10+audio v29 compat", 10, 0,
                           29, 29);
    v31_roundtrip("alpha+audio v29 compat", 8, 1, 29, 29);
    CHECK(plen31 > 0 && plen31 <= plen30 && plen31 <= plen29,
          "v31: audio payload never regresses vs v30/v29");

    /* Corrupt v31 headers are rejected; a v31 header with
     * an HDR depth index is valid (unlike v30). */
    memset(&vi, 0, sizeof(vi));
    vi.width = 64; vi.height = 48; vi.fps_num = 30;
    vi.fps_den = 1; vi.color = ZVX_COLOR_RGB;
    vi.bit_depth = 10; vi.transfer = ZVX_TRANSFER_PQ;
    memset(&ai, 0, sizeof(ai));
    ai.sample_rate = 44100; ai.channels = 2;
    ai.bits_per_sample = 16;
    {
        static const struct {
            const char *name;
            long offset;
            int byte;
        } patch[] = {
            { "version 32 HDR", 4, 32 },
            { "reserved flag bit", 5, 0x02 },
            { "packed reserved bit", 10, 0x80 },
            { "transfer 3", 10, 0x34 },
            { "YCbCr colour", 10, 0x15 },
        };
        for (i = 0; i < 5; i++) {
            zvx_video_info vi2;
            zvx_audio_info ai2;
            int has_audio, version, rc;
            char name[80];
            FILE *f = tmpfile();
            snprintf(name, sizeof(name),
                     "v31 corrupt header: %s", patch[i].name);
            if (f == NULL ||
                zvx_write_header(f, &vi, &ai) != ZVX_OK ||
                fseek(f, patch[i].offset, SEEK_SET) != 0 ||
                fputc(patch[i].byte, f) == EOF) {
                CHECK(0, name);
                if (f != NULL)
                    fclose(f);
                continue;
            }
            rewind(f);
            rc = zvx_read_header_ex(f, &vi2, &ai2, &has_audio,
                                    &version);
            CHECK(rc == ZVX_ERR_CORRUPT, name);
            fclose(f);
        }
    }
    /* write_header_ex: v31 accepts HDR, v30/v25 reject it. */
    {
        FILE *f = tmpfile();
        CHECK(f != NULL &&
                  zvx_write_header_ex(f, &vi, &ai, 31) == ZVX_OK,
              "v31: write_header_ex accepts HDR");
        if (f != NULL)
            fclose(f);
        f = tmpfile();
        CHECK(f != NULL &&
                  zvx_write_header_ex(f, &vi, &ai, 30) != ZVX_OK &&
                  zvx_write_header_ex(f, &vi, &ai, 32) != ZVX_OK &&
                  zvx_write_header_ex(f, &vi, &ai, 25) != ZVX_OK,
              "v32: v30/v32/v25 still reject HDR");
        if (f != NULL)
            fclose(f);
    }
}


/* Regression (v0.69 review): audio frames just over
 * 262144 samples kept seg_len 4096 under floor division,
 * giving 65 segments into 64-entry arrays (OOB). Levels
 * 9/10 (segmented trials) must roundtrip bit-exact. */
static void test_audio_big_frame(void)
{
    const size_t n = 262145;
    uint8_t *pcm = (uint8_t *)malloc(n * 2);
    uint8_t *out = (uint8_t *)malloc(n * 2 + 4096);
    uint8_t *dec = (uint8_t *)malloc(n * 2);
    zvx_audio_info ai;
    size_t i, w, need;
    int level;
    CHECK(pcm != NULL && out != NULL && dec != NULL,
          "big-frame: alloc");
    if (pcm == NULL || out == NULL || dec == NULL) {
        free(pcm); free(out); free(dec);
        return;
    }
    memset(&ai, 0, sizeof(ai));
    ai.sample_rate = 44100; ai.channels = 1;
    ai.bits_per_sample = 16;
    for (i = 0; i < n; i++) {
        double t = (double)i / 44100.0;
        double f = 180 + (double)((i / 4096) % 8) * 140;
        int32_t v = (int32_t)(sin(6.283185307 * f * t) *
                              12000);
        v26_put_sample(pcm, i, 1, 2, 0, v);
    }
    for (level = 9; level <= 10; level++) {
        w = zvx_audio_encode_ex(pcm, n * 2, &ai, out,
                                n * 2 + 4096, level);
        need = w ? zvx_audio_decoded_size(out, w, &ai) : 0;
        CHECK(w != 0 && need == n * 2 &&
                  zvx_audio_decode(out, w, &ai, dec,
                                   need) == 0 &&
                  memcmp(dec, pcm, n * 2) == 0,
              "big-frame: 262145-sample roundtrip");
    }
    free(pcm); free(out); free(dec);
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

    /* Version string must match the ZVX_VERSION_* macros in zvx.h. */
    {
        char expect[16];
        snprintf(expect, sizeof(expect), "%d.%d.%d",
                 ZVX_VERSION_MAJOR, ZVX_VERSION_MINOR,
                 ZVX_VERSION_PATCH);
        CHECK(strcmp(zvx_version_string(), expect) == 0,
              "version string matches header macros");
    }
    CHECK(zvx_check_magic(good, 4) == ZVX_OK, "good magic accepted");
    CHECK(zvx_check_magic(bad, 4) == ZVX_ERR_BAD_MAGIC,
          "bad magic rejected");
    CHECK(zvx_check_magic(good, 3) == ZVX_ERR_BAD_PARAM,
          "short input rejected");

    test_rans();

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
    /* The 8-bit frames below are v14 payloads; the decoder must be
     * told (in real use the version comes from the file header). */
    zvx_decoder_set_container_version(dec, 24);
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
    CHECK(coded_noise > 0 && coded_noise <= raw + 64,
          "noise frame never exceeds raw + 64 bytes");

    /* Sharp-edge frame (v0.8): white with black pixels at
     * (0,0) and (5,2); exercises the high-activity contexts. */
    fill_sharp_edge(r, g, b, w, h);
    roundtrip_once(enc, dec, r, g, b, w, h, "sharp edge 64x48");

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
        /* YCbCr is not supported by the v0.3 codec. */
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
                  "YCbCr frame rejected by encoder");
            zvx_encoder_destroy(ency);
        }
    }

    free(r);
    free(g);
    free(b);
    zvx_encoder_destroy(enc);
    zvx_decoder_destroy(dec);

    test_inter_sequence();
    test_predicted_without_ref();
    test_v1_compat();
    test_v2_compat();
    test_ycocg_bruteforce();
    test_codec5_frames();
    test_codec5_v4_crosscheck();
    test_codec6_frames();
    test_codec6_beats_v5();
    test_codec7_frames();
    test_codec7_beats_v6();
    test_codec8_frames();
    test_codec8_beats_v7();
    test_codec9_frames();
    test_codec9_beats_v8();
    test_codec10_frames();
    test_codec10_beats_v9();
    test_codec11_frames();
    test_codec11_beats_v10();
    test_codec12_frames();
    test_codec13_frames();
    test_codec14_frames();
    test_codec14_tpolicy();
    test_codec16_frames();
    test_codec17_frames();
    test_codec18_frames();
    test_codec19_frames();
    test_codec20_frames();
    test_codec20_flip();
    test_codec21_frames();
    test_codec22_frames();
    test_codec23_frames();
    test_codec24_sign_adaptive();
    test_codec25_flag_adaptive();
    test_audio_v7();
    test_audio_v8();
    test_audio_v9();
    test_audio_v10();
    test_audio_v11();
    test_audio_v12();
    test_audio_v13();
    test_audio_v14();
    test_audio_v15();
    test_audio_v16();
    test_audio_v17();
    test_audio_v18();
    test_audio_level19();
    test_audio_big_frame();
    test_container_v31();
    test_v20_backward_compat();
    test_correlated_noise();
    test_v19_backward_compat();
    test_codec19_mode_edge();
    test_codec19_edge_variants();
    test_v18_backward_compat();
    test_v17_backward_compat();
    test_v13_backward_compat();
    test_v12_backward_compat();
    test_v11_backward_compat();
    test_v10_backward_compat();
    test_v9_backward_compat();
    test_v8_backward_compat();
    test_v5_backward_compat();
    test_v6_backward_compat();
    test_v7_backward_compat();
    test_container_io();
    test_container_v23();
    test_container_v24();
    test_coded_audio();
    test_v26_audio();
    test_audio_v3();
    test_hdr_sequence(10, 0);
    test_hdr_sequence(12, 0);
    test_hdr_sequence(16, 0);
    test_hdr_sequence(8, 1);
    test_hdr_sequence(10, 1);

    if (failures == 0) {
        printf("all tests passed\n");
        return 0;
    }
    printf("%d test(s) failed\n", failures);
    return 1;
}
