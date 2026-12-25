/* codec10.c - v10 frame codec: tiles, inter prediction, MED,
 * 60-context rANS, per-tile YCoCg-R transform selection,
 * compressed frequency tables, entropy-based mode decision,
 * bit-packed mode/MV section, mode-shift intra bias.
 *
 * Identical to the v9 codec (codec9.c) in frame layout, mode
 * decision, mode/MV section, transform selection and table
 * coding. Two tile-bitstream changes (measured in
 * hidden_files/proto-v016):
 *
 * (1) 60 rANS contexts instead of 48. Low-activity intra
 * contexts (activity bands 0-1) split by which MED branch
 * fired (see intra_pred3); high-band intra keeps the v8/v9
 * band x channel x prev-symbol split; inter contexts shrink
 * to (act > 32) x channel x prev-symbol, since inter
 * residuals are rare on the content where the mode decision
 * picks inter and the old 24 inter tables were mostly empty
 * overhead on predicted tiles. See ctx_index for the layout.
 *
 * (2) Mode-shift bias on intra symbols. Per tile, counts of
 * the original MED residual being -1/0/+1 are kept per
 * (MED branch, sign(NE - N), channel); when +1 (or -1) is
 * strictly more frequent than 0, the prediction shifts by
 * +1 (or -1), clamped to the channel range, before the
 * residual is taken. On noisy content 0 wins and nothing
 * shifts (a mean bias, JPEG-LS style, measured +4.6% on the
 * bench footage: it destroys P(residual = 0)); on smooth
 * gradients the systematic +/-1 MED residual is absorbed.
 * The decoder recomputes the same counts from decoded
 * values, so no side information is stored.
 *
 * v0.17 is a speed-only release over this codec: SSE2 SAD
 * (PSADBW + exact half-pel averaging), interior neighbour
 * fast paths with fused MED/branch/activity/context-base,
 * split-domain entropy costing with early abort, flat
 * mode-shift state with cached shifts, packed symbol stream
 * and packed rANS tables. Output is byte-identical to v0.16
 * (verified on every bench clip and the demo clip).
 */
#include "codec10.h"
#include "codec5.h" /* YCoCg-R */
#include "rans.h"

#include <math.h>
#include <pthread.h>
#if defined(__SSE2__)
#include <emmintrin.h>
#endif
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

/* Number of rANS contexts (v10 layout, see ctx_index):
 * 36 low-band intra (2 bands x 3 channels x prev x MED
 * branch) + 12 high-band intra (2 bands x 3 channels x prev)
 * + 12 inter ((act > 32) x 3 channels x prev). prev is
 * whether the previous coded symbol in tile raster order
 * (channels interleaved) was nonzero, 0 at the tile start; a
 * zigzag symbol is 0 exactly when the coded residual was 0. */
#define ZVX_NCTX 60

/* Zigzag symbol counts: 511 in RGB (residuals -255..255),
 * 1021 in YCoCg (Y residuals -255..255, Co/Cg -510..510). */
#define ZVX_SYMS_RGB 511
#define ZVX_SYMS_YCOCG 1021

/* Forward declaration: defined below in the motion compensation
 * section; the tile helpers need it for the MC plane. */
static inline void mc_pixel(const uint8_t *ref, uint32_t w, uint32_t h,
                     int x, int y, int mx, int my, int rgb[3]);
/* Defined with the MC plane cache below. */
static inline void ycocg_forward_i(int r, int g, int b,
                                   int *y, int *co, int *cg);

/* Gradients of the seven neighbours. nb holds W, N, NW, NE,
 * WW, NN, NNE in that order. */
static void gap_gradients(const int nb[7], int *dh, int *dv)
{
    *dh = abs(nb[0] - nb[4]) + abs(nb[1] - nb[2]) + abs(nb[1] - nb[3]);
    *dv = abs(nb[0] - nb[2]) + abs(nb[1] - nb[5]) + abs(nb[3] - nb[6]);
}

/* MED (median edge detector) predictor from JPEG-LS, on the
 * first three neighbours (W, N, NW). Always in [0, 255] when the
 * neighbours are, so no clamping is needed. (v0.8 experiment:
 * the GAP predictor was tried first and REJECTED — its
 * truncating blend has a systematic +/-1 bias on smooth linear
 * gradients, where MED is exact: on the ball clip GAP cost
 * +42% entropy vs MED. GAP is only ~1.4% better on real
 * footage, so MED stays. See CYCLE.md.) */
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

/* Activity band -> context. */
static int gap_ctx(int act)
{
    return (act > 8) + (act > 32) + (act > 128);
}

/* v10 context index. prev2 is whether the previous coded
 * symbol in tile raster order was nonzero; branch is the MED
 * branch (intra only, ignored for inter). Layout:
 *   intra, band < 2:  ((band*3 + ch)*2 + prev2)*3 + branch
 *                     (0..35)
 *   intra, band >= 2: 36 + ((band-2)*3 + ch)*2 + prev2
 *                     (36..47)
 *   inter:            48 + ((act > 32)*3 + ch)*2 + prev2
 *                     (48..59)
 * band is gap_ctx(act) (thresholds 8/32/128). */
static int ctx_index(int inter, int act, int ch, int prev2,
                     int branch)
{
    int band;
    if (inter)
        return 48 + (((act > 32) * 3 + ch) * 2 + prev2);
    band = gap_ctx(act);
    if (band < 2)
        return ((band * 3 + ch) * 2 + prev2) * 3 + branch;
    return 36 + ((band - 2) * 3 + ch) * 2 + prev2;
}

/* Mode-shift bias state for one tile: counts per
 * (branch, sign, channel) bias context
 * [r + 1] counts original intra residuals r in {-1, 0, +1},
 * where r = value - unshifted MED prediction and sign is
 * sign(NE - N) as 0 (>), 1 (<) or 2 (=). Reset per tile, so
 * tiles stay independently decodable. Encoder and decoder
 * update it identically after each intra symbol. */
typedef struct {
    /* Flat bias-context index k = branch*9 + sign*3 + ch
     * (v0.17), computed once per pixel-channel by intra_pred3
     * instead of in both the get and the update. */
    uint32_t cnt[27][3];
    /* Cached shift per bias context, recomputed by
     * mode_shift_update whenever a count changes (v0.17): the
     * per-symbol read is then one load instead of three loads
     * and two comparisons. Identical values to recomputing
     * from the counts on every symbol. */
    int8_t shift[27];
} mode_shift_state;

static inline int mode_shift_get(const mode_shift_state *st, int k)
{
    return st->shift[k];
}

static inline void mode_shift_update(mode_shift_state *st, int k,
                                     int r)
{
    if (r >= -1 && r <= 1) {
        uint32_t *c = st->cnt[k];
        c[r + 1]++;
        /* Shift for the next symbol in this bias context: +1
         * when residual +1 is strictly more frequent than 0
         * (and at least as frequent as -1), -1 when -1 is
         * strictly more frequent than both, else 0. */
        st->shift[k] =
            (int8_t)(c[2] > c[1] && c[2] >= c[0]
                         ? 1
                         : (c[0] > c[1] && c[0] > c[2] ? -1 : 0));
    }
}

/* Whether shifting pred by shift would clamp to the channel
 * range (0..255 for RGB/Y, -255..255 for Co/Cg). When it
 * clamps, the shifted prediction equals pred itself
 * (pred == 255 with shift +1, or pred == lo with shift -1),
 * so the coded residual is the unshifted residual r0; when it
 * does not, the coded residual is r0 - shift. The call sites
 * use that algebra instead of materialising the shifted
 * prediction (v0.17); values are identical. */
static inline int mode_shift_clamps(int pred, int shift, int ycocg,
                                    int ch)
{
    int lo = (ycocg && ch > 0) ? -255 : 0;
    return (shift > 0 && pred >= 255) || (shift < 0 && pred <= lo);
}

/* Neighbour offsets (W, N, NW, NE, WW, NN, NNE), shared by the
 * intra neighbour loader and the motion-compensated plane. */
static const int NB_OFF[7][2] = { { -1, 0 }, { 0, -1 }, { -1, -1 },
                                  { 1, -1 }, { -2, 0 }, { 0, -2 },
                                  { 1, -2 } };

/* Gather the seven neighbours of tile pixel (lx, ly) at frame
 * position (x, y) from a frame buffer; missing neighbours are 0.
 * nb[k][ch] holds neighbour k's RGB triple (W, N, NW, NE, WW, NN,
 * NNE in that order). Loading triples once per pixel replaces
 * three per-channel pixel_at calls with the same values. */
static void intra_neighbors3(const uint8_t *rgb, uint32_t w,
                             uint32_t x, uint32_t y,
                             uint32_t lx, uint32_t ly,
                             uint32_t tw, uint32_t th,
                             int nb[7][3])
{
    int k, ch;

    (void)th; /* ly < th always inside the tile; only tw gates NE. */
    for (k = 0; k < 7; k++) {
        int nx = (int)x + NB_OFF[k][0], ny = (int)y + NB_OFF[k][1];
        int ok;
        switch (k) {
        case 0: ok = (lx > 0); break;
        case 1: ok = (ly > 0); break;
        case 2: ok = (lx > 0 && ly > 0); break;
        case 3: ok = (lx + 1 < tw && ly > 0); break;
        case 4: ok = (lx > 1); break;
        case 5: ok = (ly > 1); break;
        default: ok = (lx + 1 < tw && ly > 1); break;
        }
        if (ok) {
            const uint8_t *p =
                rgb + ((size_t)ny * w + (uint32_t)nx) * 3;
            for (ch = 0; ch < 3; ch++)
                nb[k][ch] = p[ch];
        } else {
            for (ch = 0; ch < 3; ch++)
                nb[k][ch] = 0;
        }
    }
}

/* Transformed-domain counterpart of intra_neighbors3: gathers
 * the seven neighbours of tile pixel (lx, ly) from a tile-local
 * int16 YCoCg buffer (stride tw). Same gating, same neighbour
 * order; neighbours stop at tile edges exactly as in the RGB
 * version. */
static void intra_neighbors3_t(const int16_t *t, uint32_t lx,
                               uint32_t ly, uint32_t tw, uint32_t th,
                               int nb[7][3])
{
    int k, ch;

    (void)th; /* ly < th always inside the tile; only tw gates NE. */
    for (k = 0; k < 7; k++) {
        int nx = (int)lx + NB_OFF[k][0], ny = (int)ly + NB_OFF[k][1];
        int ok;
        switch (k) {
        case 0: ok = (lx > 0); break;
        case 1: ok = (ly > 0); break;
        case 2: ok = (lx > 0 && ly > 0); break;
        case 3: ok = (lx + 1 < tw && ly > 0); break;
        case 4: ok = (lx > 1); break;
        case 5: ok = (ly > 1); break;
        default: ok = (lx + 1 < tw && ly > 1); break;
        }
        if (ok) {
            const int16_t *p =
                t + ((size_t)ny * tw + (uint32_t)nx) * 3;
            for (ch = 0; ch < 3; ch++)
                nb[k][ch] = p[ch];
        } else {
            for (ch = 0; ch < 3; ch++)
                nb[k][ch] = 0;
        }
    }
}

/* Fused per-channel intra prediction data (v0.17): MED
 * prediction, MED branch (0 when NW >= max(W, N), prediction
 * min(W, N); 1 when NW <= min(W, N), prediction max(W, N);
 * 2 otherwise, prediction W + N - NW), activity (dh + dv)
 * and mode-shift
 * sign from the seven neighbours, in one pass. Values are
 * identical to med_predict, the MED branch, gap_gradients and
 * sign(NE - N) computed separately (the old code recomputed
 * min/max for the branch and transposed nb[k][ch] into a
 * per-channel array for the gradients). */
static inline void intra_pred3(const int nb[7][3], int pred3[3],
                               int act3[3], int k3[3],
                               int ctxbase3[3], int ctxstep3[3])
{
    int ch;
    for (ch = 0; ch < 3; ch++) {
        int a = nb[0][ch], b = nb[1][ch], c = nb[2][ch];
        int mn = a < b ? a : b;
        int mx = a > b ? a : b;
        int act, band, branch, sign;
        if (c >= mx) {
            pred3[ch] = mn;
            branch = 0;
        } else if (c <= mn) {
            pred3[ch] = mx;
            branch = 1;
        } else {
            pred3[ch] = a + b - c;
            branch = 2;
        }
        act = abs(a - nb[4][ch]) + abs(b - c) +
              abs(b - nb[3][ch]) + abs(a - c) +
              abs(b - nb[5][ch]) + abs(nb[3][ch] - nb[6][ch]);
        act3[ch] = act;
        sign = nb[3][ch] > b ? 0 : (nb[3][ch] < b ? 1 : 2);
        k3[ch] = branch * 9 + sign * 3 + ch;
        /* Context index split as base + prev2 * step (v0.17),
         * so the per-symbol loop needs no ctx_index call:
         * low band ((band*3+ch)*2+prev2)*3+branch, high band
         * 36+((band-2)*3+ch)*2+prev2. */
        band = gap_ctx(act);
        if (band < 2) {
            ctxbase3[ch] = ((band * 3 + ch) * 2) * 3 + branch;
            ctxstep3[ch] = 3;
        } else {
            ctxbase3[ch] = 36 + ((band - 2) * 3 + ch) * 2;
            ctxstep3[ch] = 1;
        }
    }
}

/* Interior intra prediction (v0.17): when lx >= 2, ly >= 2
 * and lx + 1 < tw every neighbour exists inside the tile, so
 * the gating switch in intra_neighbors3 is dead and the seven
 * triples sit at fixed offsets from the pixel pointer (stride
 * = elements per row). Reading them straight into the
 * prediction computation avoids materialising nb[7][3] on the
 * stack per pixel. Same values as intra_pred3 on the gathered
 * neighbours. */
#define INTRA_PRED3_DIRECT(TYPE, NAME)                             \
    static inline void NAME(const TYPE *p, size_t stride,          \
                            int pred3[3], int act3[3], int k3[3],  \
                            int ctxbase3[3], int ctxstep3[3])      \
    {                                                              \
        const TYPE *wp = p - 3;                                    \
        const TYPE *np = p - stride;                               \
        const TYPE *nwp = np - 3;                                  \
        const TYPE *nep = np + 3;                                  \
        const TYPE *wwp = p - 6;                                   \
        const TYPE *nnp = p - 2 * stride;                          \
        const TYPE *nnep = nnp + 3;                                \
        int ch;                                                    \
        for (ch = 0; ch < 3; ch++) {                               \
            int a = wp[ch], b = np[ch], c = nwp[ch];               \
            int mn = a < b ? a : b;                                \
            int mx = a > b ? a : b;                                \
            int act, band, branch, sign;                           \
            if (c >= mx) {                                         \
                pred3[ch] = mn;                                    \
                branch = 0;                                        \
            } else if (c <= mn) {                                  \
                pred3[ch] = mx;                                    \
                branch = 1;                                        \
            } else {                                               \
                pred3[ch] = a + b - c;                             \
                branch = 2;                                        \
            }                                                      \
            act = abs(a - wwp[ch]) + abs(b - c) +                  \
                  abs(b - nep[ch]) + abs(a - c) +                  \
                  abs(b - nnp[ch]) + abs(nep[ch] - nnep[ch]);      \
            act3[ch] = act;                                        \
            sign = nep[ch] > b ? 0 : (nep[ch] < b ? 1 : 2);        \
            k3[ch] = branch * 9 + sign * 3 + ch;                   \
            band = gap_ctx(act);                                   \
            if (band < 2) {                                        \
                ctxbase3[ch] =                                     \
                    ((band * 3 + ch) * 2) * 3 + branch;            \
                ctxstep3[ch] = 3;                                  \
            } else {                                               \
                ctxbase3[ch] = 36 + ((band - 2) * 3 + ch) * 2;     \
                ctxstep3[ch] = 1;                                  \
            }                                                      \
        }                                                          \
    }

INTRA_PRED3_DIRECT(uint8_t, intra_pred3_u8)
INTRA_PRED3_DIRECT(int16_t, intra_pred3_i16)

#undef INTRA_PRED3_DIRECT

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

/* The reversible YCoCg-R transform: shared definitions in
 * codec5 (zvx_ycocg_forward / zvx_ycocg_inverse, codec5.h);
 * codec8 inlines identical copies (ycocg_forward_i /
 * ycocg_inverse_i below) since v0.14. */

/* Transform one tile of the current frame into a tile-local
 * int16 YCoCg buffer (stride tw). */
static void transform_tile_ycocg(const uint8_t *rgb, uint32_t w,
                                 uint32_t tx0, uint32_t ty0,
                                 uint32_t tw, uint32_t th,
                                 int16_t *out)
{
    uint32_t ly, lx;
    for (ly = 0; ly < th; ly++) {
        for (lx = 0; lx < tw; lx++) {
            const uint8_t *p =
                rgb + ((size_t)(ty0 + ly) * w + tx0 + lx) * 3;
            int y, co, cg;
            size_t d = ((size_t)ly * tw + lx) * 3;
            ycocg_forward_i(p[0], p[1], p[2], &y, &co, &cg);
            out[d + 0] = (int16_t)y;
            out[d + 1] = (int16_t)co;
            out[d + 2] = (int16_t)cg;
        }
    }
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

/* ------------------------------------------------------------------ */
/* Exp-Golomb table coding (v7).                                      */
/*                                                                    */
/* Order-0 Exp-Golomb: value v >= 0 is written as                     */
/* floor(log2(v + 1)) zero bits followed by v + 1 in binary           */
/* (MSB first), for a total of 2*floor(log2(v + 1)) + 1 bits.         */
/* v = 0 costs 1 bit, which is the common case for both table         */
/* fields: most symbol gaps are 0 (consecutive symbols) and a         */
/* third of frequencies are 1 (freq - 1 = 0).                         */
/* ------------------------------------------------------------------ */

static int eg_bits(uint32_t v)
{
    uint32_t code = v + 1;
    int lz = 0;
    while (code >>= 1)
        lz++;
    return 2 * lz + 1;
}

static size_t uvarint_len(uint32_t v)
{
    size_t n = 1;
    while (v >= 128) {
        v >>= 7;
        n++;
    }
    return n;
}

/* Coded size in bytes of one context's frequency table: the
 * uvarint entry count plus the byte-aligned Exp-Golomb
 * bitstream of (gap, freq - 1) pairs in symbol order. */
static size_t table_coded_len(const uint16_t *freq, int nsyms)
{
    size_t bits = 0;
    uint32_t count = 0;
    int prev = -1, s;
    for (s = 0; s < nsyms; s++) {
        if (freq[s] == 0)
            continue;
        bits += (size_t)eg_bits((uint32_t)(s - prev - 1)) +
                (size_t)eg_bits((uint32_t)freq[s] - 1u);
        prev = s;
        count++;
    }
    return uvarint_len(count) + (bits + 7) / 8;
}

typedef struct {
    uint8_t *buf;
    size_t byte_pos;
    uint32_t acc;   /* pending bits, low acc_bits of acc */
    int acc_bits;   /* 0..7 between writes */
} bit_writer;

static void bw_put_bits(bit_writer *bw, uint32_t v, int n)
{
    bw->acc = (bw->acc << n) | v;
    bw->acc_bits += n;
    while (bw->acc_bits >= 8) {
        bw->acc_bits -= 8;
        bw->buf[bw->byte_pos++] =
            (uint8_t)(bw->acc >> bw->acc_bits);
    }
    if (bw->acc_bits > 0)
        bw->acc &= (1u << bw->acc_bits) - 1u;
    else
        bw->acc = 0;
}

static void bw_put_eg(bit_writer *bw, uint32_t v)
{
    uint32_t code = v + 1;
    int lz = 0;
    uint32_t t = code;
    while (t >>= 1)
        lz++;
    if (lz > 0)
        bw_put_bits(bw, 0, lz);
    bw_put_bits(bw, code, lz + 1);
}

/* Pad the final byte with zero bits. Returns bytes written. */
static size_t bw_finish(bit_writer *bw)
{
    if (bw->acc_bits > 0) {
        bw->buf[bw->byte_pos++] =
            (uint8_t)(bw->acc << (8 - bw->acc_bits));
        bw->acc = 0;
        bw->acc_bits = 0;
    }
    return bw->byte_pos;
}

typedef struct {
    const uint8_t *data;
    size_t len;
    size_t byte_pos; /* next byte to load */
    uint32_t acc;    /* current byte; low acc_bits are unread */
    int acc_bits;    /* 0..8 */
} bit_reader;

static int br_get_bit(bit_reader *br)
{
    if (br->acc_bits == 0) {
        if (br->byte_pos >= br->len)
            return -1;
        br->acc = br->data[br->byte_pos++];
        br->acc_bits = 8;
    }
    br->acc_bits--;
    return (int)((br->acc >> br->acc_bits) & 1u);
}

/* Read one Exp-Golomb value. Leading zeros are capped at 12:
 * the largest legal table value is freq - 1 = 4095 (code 4096,
 * 12 leading zeros); gaps are at most 1020. Anything longer is
 * corrupt, and the cap also bounds the shift below. */
static int br_get_eg(bit_reader *br, uint32_t *v)
{
    int lz = 0, i, bit;
    uint32_t suffix = 0;
    for (;;) {
        bit = br_get_bit(br);
        if (bit < 0)
            return -1;
        if (bit == 1)
            break;
        if (++lz > 12)
            return -1;
    }
    for (i = 0; i < lz; i++) {
        bit = br_get_bit(br);
        if (bit < 0)
            return -1;
        suffix = (suffix << 1) | (uint32_t)bit;
    }
    *v = ((1u << lz) | suffix) - 1u;
    return 0;
}

/* After a context's entries: the unread bits of the final byte
 * must be the zero padding the encoder wrote. Returns the byte
 * position just past the bitstream, or 0 on corrupt padding
 * (a real position is always > 0 here: the tile header alone
 * is 9 bytes). */
static size_t br_finish(bit_reader *br)
{
    if (br->acc_bits > 0 &&
        (br->acc & ((1u << br->acc_bits) - 1u)) != 0)
        return 0;
    return br->byte_pos;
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

size_t zvx_codec10_max_size(uint32_t w, uint32_t h)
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

/* Reference RGB triple with edge clamping. Loads all three
 * channels at once: the old per-channel ref_sample recomputed
 * the same index and bounds checks three times per pixel. */
static inline void ref_pixel(const uint8_t *ref, uint32_t w, uint32_t h,
                      int x, int y, int rgb[3])
{
    const uint8_t *p;

    if (x < 0)
        x = 0;
    if (x >= (int)w)
        x = (int)w - 1;
    if (y < 0)
        y = 0;
    if (y >= (int)h)
        y = (int)h - 1;
    p = ref + ((size_t)y * w + (uint32_t)x) * 3;
    rgb[0] = p[0];
    rgb[1] = p[1];
    rgb[2] = p[2];
}

/* Motion-compensated RGB triple: mx, my are in half-pel units.
 * The up-to-four reference triples are loaded once and blended
 * per channel (the old mc_sample did the same four loads
 * separately for each channel). Values are identical to the old
 * per-channel version: same clamping, same rounding. */
static inline void mc_pixel(const uint8_t *ref, uint32_t w, uint32_t h,
                     int x, int y, int mx, int my, int rgb[3])
{
    int ix = mx >> 1, iy = my >> 1;
    int fx = mx & 1, fy = my & 1;
    int a[3], b[3], c[3], d[3];
    int ch;

    ref_pixel(ref, w, h, x + ix, y + iy, a);
    if (!fx && !fy) {
        for (ch = 0; ch < 3; ch++)
            rgb[ch] = a[ch];
        return;
    }
    if (fx && !fy) {
        ref_pixel(ref, w, h, x + ix + 1, y + iy, b);
        for (ch = 0; ch < 3; ch++)
            rgb[ch] = (a[ch] + b[ch] + 1) / 2;
        return;
    }
    if (!fx && fy) {
        ref_pixel(ref, w, h, x + ix, y + iy + 1, c);
        for (ch = 0; ch < 3; ch++)
            rgb[ch] = (a[ch] + c[ch] + 1) / 2;
        return;
    }
    ref_pixel(ref, w, h, x + ix + 1, y + iy, b);
    ref_pixel(ref, w, h, x + ix, y + iy + 1, c);
    ref_pixel(ref, w, h, x + ix + 1, y + iy + 1, d);
    for (ch = 0; ch < 3; ch++)
        rgb[ch] = (a[ch] + b[ch] + c[ch] + d[ch] + 2) / 4;
}

/* YCoCg-R transform, inlined (identical arithmetic to
 * zvx_ycocg_forward / zvx_ycocg_inverse in codec5.c, which stay
 * the shared definitions for the older codecs; the brute-force
 * transform test plus the byte-identical output check pin the
 * equivalence). The out-of-line calls cost a measurable share
 * of encode/decode at ~83M symbols per footage clip. */
static inline int floor_div2_i(int x)
{
    return (x - (x & 1)) / 2;
}

static inline void ycocg_forward_i(int r, int g, int b,
                                   int *y, int *co, int *cg)
{
    int c_o = r - b;
    int t = b + floor_div2_i(c_o);
    int c_g = g - t;
    *y = t + floor_div2_i(c_g);
    *co = c_o;
    *cg = c_g;
}

static inline void ycocg_inverse_i(int y, int co, int cg,
                                   int *r, int *g, int *b)
{
    int t = y - floor_div2_i(cg);
    int gg = cg + t;
    int bb = t - floor_div2_i(co);
    *r = bb + co;
    *g = gg;
    *b = bb;
}

/* Motion-compensated plane cache for one block row of a tile.
 * A plane holds the MC pixels of one 16x16 block plus the
 * neighbour halo the context model reads: block-local coords
 * px -2..16, py -2..15, per channel, in the tile's domain
 * (RGB or YCoCg). Tiles are at most TILE_SIZE wide, so at most
 * 32 block columns; the whole cache is 32*3*18*19 int16 =
 * ~66 KiB on the stack. Raster-order coding revisits each
 * block on 16 pixel rows interleaved with its row neighbours,
 * so caching only the last block (the pre-v0.14 code) rebuilt
 * every plane 16 times. Values are identical either way: same
 * mc_pixel arithmetic, same clamping, same transform. */
#define MC_PLANE_W 19
#define MC_PLANE_H 18
#define MC_MAX_COLS (TILE_SIZE / BLOCK_SIZE)

typedef struct {
    int16_t plane[MC_MAX_COLS][3][MC_PLANE_H][MC_PLANE_W];
    uint8_t valid[MC_MAX_COLS];
    uint32_t by; /* block row the valid flags belong to */
} mc_row_cache;

static void mc_row_cache_init(mc_row_cache *cache)
{
    memset(cache->valid, 0, sizeof(cache->valid));
    cache->by = 0xffffffffu;
}

/* Build (or fetch) the MC plane of block (bx, by), which sits
 * at tile-local block column `col`. Returns a pointer to
 * [3][MC_PLANE_H][MC_PLANE_W] int16 values. */
static const int16_t *mc_row_plane(mc_row_cache *cache,
                                   const uint8_t *ref,
                                   uint32_t w, uint32_t h,
                                   uint32_t bx, uint32_t by,
                                   uint32_t col, int mx, int my,
                                   int ycocg)
{
    int16_t *pl = &cache->plane[col][0][0][0];
    int ix, iy, fx, fy, x0, y0, py, px, ch;

    if (cache->by != by) {
        memset(cache->valid, 0, sizeof(cache->valid));
        cache->by = by;
    }
    if (cache->valid[col])
        return pl;
    cache->valid[col] = 1;

    ix = mx >> 1;
    iy = my >> 1;
    fx = mx & 1;
    fy = my & 1;
    x0 = (int)bx * (int)BLOCK_SIZE - 2 + ix;
    y0 = (int)by * (int)BLOCK_SIZE - 2 + iy;
    /* Fast path: every half-pel tap of the whole plane is
     * in-frame, so the clamps in mc_pixel are dead. Taps span
     * x0..x0+18+fx and y0..y0+17+fy. */
    if (x0 >= 0 && x0 + MC_PLANE_W - 1 + fx < (int)w &&
        y0 >= 0 && y0 + MC_PLANE_H - 1 + fy < (int)h) {
        for (py = 0; py < MC_PLANE_H; py++) {
            const uint8_t *rp =
                ref + ((size_t)(y0 + py) * w + (uint32_t)x0) * 3;
            const uint8_t *rp1 = fy ? rp + (size_t)w * 3 : rp;
            for (px = 0; px < MC_PLANE_W; px++) {
                int t[3];
                if (!fx && !fy) {
                    t[0] = rp[0];
                    t[1] = rp[1];
                    t[2] = rp[2];
                } else if (fx && !fy) {
                    t[0] = (rp[0] + rp[3] + 1) / 2;
                    t[1] = (rp[1] + rp[4] + 1) / 2;
                    t[2] = (rp[2] + rp[5] + 1) / 2;
                } else if (!fx && fy) {
                    t[0] = (rp[0] + rp1[0] + 1) / 2;
                    t[1] = (rp[1] + rp1[1] + 1) / 2;
                    t[2] = (rp[2] + rp1[2] + 1) / 2;
                } else {
                    t[0] = (rp[0] + rp[3] + rp1[0] + rp1[3] + 2) / 4;
                    t[1] = (rp[1] + rp[4] + rp1[1] + rp1[4] + 2) / 4;
                    t[2] = (rp[2] + rp[5] + rp1[2] + rp1[5] + 2) / 4;
                }
                if (ycocg) {
                    int yv, co, cg;
                    ycocg_forward_i(t[0], t[1], t[2], &yv, &co, &cg);
                    t[0] = yv;
                    t[1] = co;
                    t[2] = cg;
                }
                for (ch = 0; ch < 3; ch++)
                    pl[(ch * MC_PLANE_H + py) * MC_PLANE_W + px] =
                        (int16_t)t[ch];
                rp += 3;
                rp1 += 3;
            }
        }
        return pl;
    }
    for (py = -2; py < MC_PLANE_H - 2; py++) {
        for (px = -2; px < MC_PLANE_W - 2; px++) {
            int t[3];
            mc_pixel(ref, w, h,
                     (int)bx * (int)BLOCK_SIZE + px,
                     (int)by * (int)BLOCK_SIZE + py, mx, my, t);
            if (ycocg) {
                int yv, co, cg;
                ycocg_forward_i(t[0], t[1], t[2], &yv, &co, &cg);
                t[0] = yv;
                t[1] = co;
                t[2] = cg;
            }
            for (ch = 0; ch < 3; ch++)
                pl[(ch * MC_PLANE_H + py + 2) * MC_PLANE_W + px + 2] =
                    (int16_t)t[ch];
        }
    }
    return pl;
}

#if defined(__SSE2__)
/* Sum of |cp[i] - pred[i]| over one 48-byte block row (16 RGB
 * pixels), pred given as three 16-byte vectors. PSADBW sums
 * eight byte differences per 64-bit lane; the row total is
 * the same integer the scalar loop computes. */
static inline uint32_t sad48_vec(const uint8_t *cp, __m128i p0,
                                 __m128i p1, __m128i p2)
{
    __m128i s = _mm_sad_epu8(
        _mm_loadu_si128((const __m128i *)cp), p0);
    s = _mm_add_epi32(s, _mm_sad_epu8(
        _mm_loadu_si128((const __m128i *)(cp + 16)), p1));
    s = _mm_add_epi32(s, _mm_sad_epu8(
        _mm_loadu_si128((const __m128i *)(cp + 32)), p2));
    return (uint32_t)_mm_extract_epi16(s, 0) +
           (uint32_t)_mm_extract_epi16(s, 4);
}

static inline uint32_t sad48(const uint8_t *cp, const uint8_t *rp)
{
    return sad48_vec(
        cp, _mm_loadu_si128((const __m128i *)rp),
        _mm_loadu_si128((const __m128i *)(rp + 16)),
        _mm_loadu_si128((const __m128i *)(rp + 32)));
}
#endif

/* SAD of one block between the current frame and the reference
 * shifted by integer (dx, dy). The reference is clamped at the
 * frame edges, as before.
 * limit: stop early and return the partial sum once it exceeds
 * limit. Callers only ever compare the result against a best
 * that is <= limit, so a partial sum > limit can never win and
 * the early return cannot change the outcome; when the sum stays
 * at or below limit the exact SAD is returned. The abort is
 * strict (>) on purpose: a partial sum merely equal to limit
 * proves nothing — the true sum may still exceed it — and the
 * mode decision puts this result on the right side of a strict
 * comparison (sad_inter < sad_intra), where returning limit
 * instead of a larger true sum would flip inter blocks to
 * intra. (v0.9 bug, caught by the byte-identical check: with >=
 * and a zero inter SAD every background block went intra.) */
static uint32_t block_sad(const uint8_t *cur, const uint8_t *ref,
                          uint32_t w, uint32_t h,
                          uint32_t bx, uint32_t by, int dx, int dy,
                          uint32_t limit)
{
    uint32_t x0 = bx * BLOCK_SIZE, y0 = by * BLOCK_SIZE;
    uint32_t x1 = x0 + BLOCK_SIZE < w ? x0 + BLOCK_SIZE : w;
    uint32_t y1 = y0 + BLOCK_SIZE < h ? y0 + BLOCK_SIZE : h;
    uint32_t x, y, sad = 0;

    /* Fast path: the whole reference window is in-frame, so the
     * per-sample clamps are dead. Both paths load each pixel's
     * RGB triple once (the old code called ref_sample once per
     * channel, redoing the index and the four bounds checks). */
    if ((int)x0 + dx >= 0 && (int)x1 + dx <= (int)w &&
        (int)y0 + dy >= 0 && (int)y1 + dy <= (int)h) {
#if defined(__SSE2__)
        if (x1 - x0 == BLOCK_SIZE) {
            /* Full-width block: one PSADBW row sum per row,
             * same row-granular abort as the scalar path. */
            for (y = y0; y < y1; y++) {
                sad += sad48(cur + ((size_t)y * w + x0) * 3,
                             ref + ((size_t)((int)y + dy) * w +
                                    (uint32_t)((int)x0 + dx)) * 3);
                if (sad > limit)
                    return sad;
            }
            return sad;
        }
#endif
        for (y = y0; y < y1; y++) {
            const uint8_t *cp = cur + ((size_t)y * w + x0) * 3;
            const uint8_t *rp =
                ref + ((size_t)((int)y + dy) * w +
                       (uint32_t)((int)x0 + dx)) * 3;
            for (x = x0; x < x1; x++) {
                sad += (uint32_t)(abs(cp[0] - rp[0]) +
                                  abs(cp[1] - rp[1]) +
                                  abs(cp[2] - rp[2]));
                cp += 3;
                rp += 3;
            }
            /* Row-granular abort (v0.14): a partial sum already
             * over limit stays over limit, so checking once per
             * row preserves every caller decision and lets the
             * inner loop vectorise. */
            if (sad > limit)
                return sad;
        }
        return sad;
    }
    for (y = y0; y < y1; y++) {
        const uint8_t *cp = cur + ((size_t)y * w + x0) * 3;
        for (x = x0; x < x1; x++) {
            int t[3];
            ref_pixel(ref, w, h, (int)x + dx, (int)y + dy, t);
            sad += (uint32_t)(abs(cp[0] - t[0]) + abs(cp[1] - t[1]) +
                              abs(cp[2] - t[2]));
            cp += 3;
            if (sad > limit)
                return sad;
        }
    }
    return sad;
}

/* SAD with a half-pel motion vector (mx, my in half-pel units).
 * Same early-abort contract as block_sad. */
static uint32_t block_sad_hp(const uint8_t *cur, const uint8_t *ref,
                             uint32_t w, uint32_t h,
                             uint32_t bx, uint32_t by, int mx, int my,
                             uint32_t limit)
{
    uint32_t x0 = bx * BLOCK_SIZE, y0 = by * BLOCK_SIZE;
    uint32_t x1 = x0 + BLOCK_SIZE < w ? x0 + BLOCK_SIZE : w;
    uint32_t y1 = y0 + BLOCK_SIZE < h ? y0 + BLOCK_SIZE : h;
    uint32_t x, y, sad = 0;
    int ix = mx >> 1, iy = my >> 1;
    int fx = mx & 1, fy = my & 1;

    /* Fast path: all four half-pel taps are in-frame for the whole
     * block, so the clamps in mc_pixel are dead. Taps span
     * x0+ix .. x1+ix and y0+iy .. y1+iy. */
    if ((int)x0 + ix >= 0 && (int)x1 + ix < (int)w &&
        (int)y0 + iy >= 0 && (int)y1 + iy < (int)h) {
#if defined(__SSE2__)
        if (x1 - x0 == BLOCK_SIZE) {
            /* Half-pel row prediction with SSE2: _mm_avg_epu8
             * is exactly (a + b + 1) / 2 per byte; the diagonal
             * case widens to 16 bits so (a+b+c+d+2)/4 keeps
             * its exact rounding (avg of avgs would not). */
            for (y = y0; y < y1; y++) {
                const uint8_t *cp = cur + ((size_t)y * w + x0) * 3;
                const uint8_t *r0 =
                    ref + ((size_t)((int)y + iy) * w +
                           (uint32_t)((int)x0 + ix)) * 3;
                const uint8_t *r1 = r0 + (size_t)w * 3;
                __m128i pv[3];
                int j;
                for (j = 0; j < 3; j++) {
                    __m128i a = _mm_loadu_si128(
                        (const __m128i *)(r0 + 16 * j));
                    if (!fx && !fy) {
                        pv[j] = a;
                    } else if (fx && !fy) {
                        pv[j] = _mm_avg_epu8(a, _mm_loadu_si128(
                            (const __m128i *)(r0 + 16 * j + 3)));
                    } else if (!fx && fy) {
                        pv[j] = _mm_avg_epu8(a, _mm_loadu_si128(
                            (const __m128i *)(r1 + 16 * j)));
                    } else {
                        __m128i b = _mm_loadu_si128(
                            (const __m128i *)(r0 + 16 * j + 3));
                        __m128i c = _mm_loadu_si128(
                            (const __m128i *)(r1 + 16 * j));
                        __m128i d = _mm_loadu_si128(
                            (const __m128i *)(r1 + 16 * j + 3));
                        __m128i zero = _mm_setzero_si128();
                        __m128i two = _mm_set1_epi16(2);
                        __m128i lo = _mm_add_epi16(
                            _mm_add_epi16(
                                _mm_unpacklo_epi8(a, zero),
                                _mm_unpacklo_epi8(b, zero)),
                            _mm_add_epi16(
                                _mm_unpacklo_epi8(c, zero),
                                _mm_unpacklo_epi8(d, zero)));
                        __m128i hi = _mm_add_epi16(
                            _mm_add_epi16(
                                _mm_unpackhi_epi8(a, zero),
                                _mm_unpackhi_epi8(b, zero)),
                            _mm_add_epi16(
                                _mm_unpackhi_epi8(c, zero),
                                _mm_unpackhi_epi8(d, zero)));
                        pv[j] = _mm_packus_epi16(
                            _mm_srli_epi16(_mm_add_epi16(lo, two),
                                           2),
                            _mm_srli_epi16(_mm_add_epi16(hi, two),
                                           2));
                    }
                }
                sad += sad48_vec(cp, pv[0], pv[1], pv[2]);
                if (sad > limit)
                    return sad;
            }
            return sad;
        }
#endif
        for (y = y0; y < y1; y++) {
            const uint8_t *cp = cur + ((size_t)y * w + x0) * 3;
            const uint8_t *r0 =
                ref + ((size_t)((int)y + iy) * w +
                       (uint32_t)((int)x0 + ix)) * 3;
            const uint8_t *r1 = r0 + (size_t)w * 3;
            for (x = x0; x < x1; x++) {
                int d0, d1, d2;
                if (!fx && !fy) {
                    d0 = cp[0] - r0[0];
                    d1 = cp[1] - r0[1];
                    d2 = cp[2] - r0[2];
                } else if (fx && !fy) {
                    d0 = cp[0] - (r0[0] + r0[3] + 1) / 2;
                    d1 = cp[1] - (r0[1] + r0[4] + 1) / 2;
                    d2 = cp[2] - (r0[2] + r0[5] + 1) / 2;
                } else if (!fx && fy) {
                    d0 = cp[0] - (r0[0] + r1[0] + 1) / 2;
                    d1 = cp[1] - (r0[1] + r1[1] + 1) / 2;
                    d2 = cp[2] - (r0[2] + r1[2] + 1) / 2;
                } else {
                    d0 = cp[0] - (r0[0] + r0[3] + r1[0] + r1[3] + 2) / 4;
                    d1 = cp[1] - (r0[1] + r0[4] + r1[1] + r1[4] + 2) / 4;
                    d2 = cp[2] - (r0[2] + r0[5] + r1[2] + r1[5] + 2) / 4;
                }
                sad += (uint32_t)(abs(d0) + abs(d1) + abs(d2));
                cp += 3;
                r0 += 3;
                r1 += 3;
            }
            if (sad > limit)
                return sad;
        }
        return sad;
    }
    for (y = y0; y < y1; y++) {
        const uint8_t *cp = cur + ((size_t)y * w + x0) * 3;
        for (x = x0; x < x1; x++) {
            int t[3];
            mc_pixel(ref, w, h, (int)x, (int)y, mx, my, t);
            sad += (uint32_t)(abs(cp[0] - t[0]) + abs(cp[1] - t[1]) +
                              abs(cp[2] - t[2]));
            cp += 3;
            if (sad > limit)
                return sad;
        }
    }
    return sad;
}

/* SAD of MED intra prediction for one block, with neighbours
 * limited to the tile (tx0, ty0, tw, th). Same early-abort
 * contract as block_sad. Neighbour triples are loaded once per
 * pixel instead of once per channel. */
static uint32_t block_sad_intra(const uint8_t *cur, uint32_t w,
                                uint32_t h, uint32_t bx, uint32_t by,
                                uint32_t tx0, uint32_t ty0,
                                uint32_t tw, uint32_t th,
                                uint32_t limit)
{
    uint32_t x0 = bx * BLOCK_SIZE, y0 = by * BLOCK_SIZE;
    uint32_t x1 = x0 + BLOCK_SIZE < w ? x0 + BLOCK_SIZE : w;
    uint32_t y1 = y0 + BLOCK_SIZE < h ? y0 + BLOCK_SIZE : h;
    uint32_t x, y, sad = 0;
    int ch;

    for (y = y0; y < y1; y++) {
        const uint8_t *cp = cur + ((size_t)y * w + x0) * 3;
        for (x = x0; x < x1; x++) {
            int nb[7][3];
            intra_neighbors3(cur, w, x, y, x - tx0, y - ty0,
                             tw, th, nb);
            for (ch = 0; ch < 3; ch++) {
                int pred = med_predict(nb[0][ch], nb[1][ch],
                                       nb[2][ch]);
                sad += (uint32_t)abs(cp[ch] - pred);
            }
            cp += 3;
            if (sad > limit)
                return sad;
        }
    }
    return sad;
}


/* ------------------------------------------------------------------ */
/* Entropy-approx block costs for the mode decision (v0.15).          */
/*                                                                    */
/* Cost of a residual r is 256*log2(1+8|r|) (1/256-bit units):       */
/* zero is free, |r|=1 costs ~3.2 bits, and the tail is logarithmic.  */
/* The steep near-zero shape is the point -- coded size is dominated  */
/* by P(0) and the prev-zero context, which SAD cannot see. The       */
/* shape constant (8) was swept in prototyping (K = 1/8 in            */
/* log2(1+|r|/K)); K=0.125 and K=0.0625 were within 0.003% on         */
/* footage, flatter shapes (K>=0.5, sqrt) were worse.                 */
/* ------------------------------------------------------------------ */

static const uint16_t ent_cost[511] = {
    0, 812, 1046, 1189, 1291, 1372, 1437, 1493, 1542, 1585, 1623, 1658,
    1690, 1719, 1746, 1771, 1795, 1817, 1838, 1858, 1877, 1895, 1912, 1928,
    1944, 1959, 1973, 1987, 2000, 2013, 2026, 2038, 2049, 2061, 2072, 2082,
    2093, 2103, 2113, 2122, 2132, 2141, 2150, 2158, 2167, 2175, 2183, 2191,
    2199, 2206, 2214, 2221, 2228, 2235, 2242, 2249, 2256, 2262, 2268, 2275,
    2281, 2287, 2293, 2299, 2305, 2310, 2316, 2322, 2327, 2332, 2338, 2343,
    2348, 2353, 2358, 2363, 2368, 2373, 2378, 2382, 2387, 2392, 2396, 2401,
    2405, 2409, 2414, 2418, 2422, 2426, 2430, 2435, 2439, 2443, 2446, 2450,
    2454, 2458, 2462, 2466, 2469, 2473, 2477, 2480, 2484, 2487, 2491, 2494,
    2498, 2501, 2504, 2508, 2511, 2514, 2518, 2521, 2524, 2527, 2530, 2533,
    2537, 2540, 2543, 2546, 2549, 2552, 2555, 2557, 2560, 2563, 2566, 2569,
    2572, 2574, 2577, 2580, 2583, 2585, 2588, 2591, 2593, 2596, 2599, 2601,
    2604, 2606, 2609, 2611, 2614, 2616, 2619, 2621, 2624, 2626, 2629, 2631,
    2633, 2636, 2638, 2640, 2643, 2645, 2647, 2650, 2652, 2654, 2656, 2659,
    2661, 2663, 2665, 2667, 2669, 2672, 2674, 2676, 2678, 2680, 2682, 2684,
    2686, 2688, 2690, 2692, 2694, 2696, 2698, 2700, 2702, 2704, 2706, 2708,
    2710, 2712, 2714, 2716, 2718, 2719, 2721, 2723, 2725, 2727, 2729, 2731,
    2732, 2734, 2736, 2738, 2740, 2741, 2743, 2745, 2747, 2748, 2750, 2752,
    2753, 2755, 2757, 2759, 2760, 2762, 2764, 2765, 2767, 2769, 2770, 2772,
    2773, 2775, 2777, 2778, 2780, 2781, 2783, 2785, 2786, 2788, 2789, 2791,
    2792, 2794, 2795, 2797, 2798, 2800, 2801, 2803, 2804, 2806, 2807, 2809,
    2810, 2812, 2813, 2815, 2816, 2818, 2819, 2820, 2822, 2823, 2825, 2826,
    2828, 2829, 2830, 2832, 2833, 2834, 2836, 2837, 2839, 2840, 2841, 2843,
    2844, 2845, 2847, 2848, 2849, 2851, 2852, 2853, 2854, 2856, 2857, 2858,
    2860, 2861, 2862, 2863, 2865, 2866, 2867, 2869, 2870, 2871, 2872, 2873,
    2875, 2876, 2877, 2878, 2880, 2881, 2882, 2883, 2884, 2886, 2887, 2888,
    2889, 2890, 2892, 2893, 2894, 2895, 2896, 2897, 2899, 2900, 2901, 2902,
    2903, 2904, 2905, 2907, 2908, 2909, 2910, 2911, 2912, 2913, 2914, 2915,
    2917, 2918, 2919, 2920, 2921, 2922, 2923, 2924, 2925, 2926, 2927, 2928,
    2930, 2931, 2932, 2933, 2934, 2935, 2936, 2937, 2938, 2939, 2940, 2941,
    2942, 2943, 2944, 2945, 2946, 2947, 2948, 2949, 2950, 2951, 2952, 2953,
    2954, 2955, 2956, 2957, 2958, 2959, 2960, 2961, 2962, 2963, 2964, 2965,
    2966, 2967, 2968, 2969, 2970, 2971, 2972, 2973, 2973, 2974, 2975, 2976,
    2977, 2978, 2979, 2980, 2981, 2982, 2983, 2984, 2985, 2986, 2986, 2987,
    2988, 2989, 2990, 2991, 2992, 2993, 2994, 2995, 2995, 2996, 2997, 2998,
    2999, 3000, 3001, 3002, 3002, 3003, 3004, 3005, 3006, 3007, 3008, 3009,
    3009, 3010, 3011, 3012, 3013, 3014, 3014, 3015, 3016, 3017, 3018, 3019,
    3019, 3020, 3021, 3022, 3023, 3024, 3024, 3025, 3026, 3027, 3028, 3029,
    3029, 3030, 3031, 3032, 3033, 3033, 3034, 3035, 3036, 3037, 3037, 3038,
    3039, 3040, 3040, 3041, 3042, 3043, 3044, 3044, 3045, 3046, 3047, 3047,
    3048, 3049, 3050, 3051, 3051, 3052, 3053, 3054, 3054, 3055, 3056, 3057,
    3057, 3058, 3059, 3060, 3060, 3061, 3062, 3063, 3063, 3064, 3065, 3066,
    3066, 3067, 3068, 3068, 3069, 3070, 3071,
};

/* Blocks whose intra cost is at most this (16 bits) skip motion
 * search and code intra: inter could save at most the intra
 * cost, and it would pay MV bits to do it. On clean content
 * (gradient backgrounds) this skips most searches. */
#define ENT_SKIP_COST 4096u
/* Inter pays mode/MV bits intra does not; charge it ~2 bits. */
#define ENT_INTER_LAMBDA 512u

/* Intra cost of one block in one domain: MED residuals,
 * summed ent_cost. Aborts per row and returns a partial sum
 * >= limit as soon as it reaches limit (terms are
 * non-negative, so the exact cost is then >= limit too).
 * Neighbours stop at tile edges exactly as in tile_residuals
 * (missing neighbour = 0). */
#define BLOCK_COST_INTRA_DOMAIN(TYPE, NAME)                        \
    static uint32_t NAME(const TYPE *frame, uint32_t w,            \
                         uint32_t x0, uint32_t x1, uint32_t y0,    \
                         uint32_t y1, uint32_t tx0, uint32_t ty0,  \
                         uint32_t limit)                           \
    {                                                              \
        uint32_t x, y, cost = 0;                                   \
        int ch;                                                    \
        if (x0 > tx0 && y0 > ty0) {                                \
            /* Interior block: W/N/NW exist for every pixel     \
             * (blocks never cross tile edges). */              \
            for (y = y0; y < y1; y++) {                            \
                const TYPE *cp = frame + ((size_t)y * w + x0) * 3; \
                const TYPE *wp = cp - 3;                           \
                const TYPE *np = cp - (size_t)w * 3;               \
                const TYPE *nwp = np - 3;                          \
                for (x = x0; x < x1; x++) {                        \
                    for (ch = 0; ch < 3; ch++)                     \
                        cost += ent_cost[abs(                      \
                            cp[ch] -                               \
                            med_predict(wp[ch], np[ch],            \
                                        nwp[ch]))];                \
                    cp += 3;                                       \
                    wp += 3;                                       \
                    np += 3;                                       \
                    nwp += 3;                                      \
                }                                                  \
                if (cost >= limit)                                 \
                    return cost;                                   \
            }                                                      \
            return cost;                                           \
        }                                                          \
        for (y = y0; y < y1; y++) {                                \
            uint32_t ly = y - ty0;                                 \
            for (x = x0; x < x1; x++) {                            \
                uint32_t lx = x - tx0;                             \
                const TYPE *cp = frame + ((size_t)y * w + x) * 3;  \
                const TYPE *wp = lx > 0 ? cp - 3 : NULL;           \
                const TYPE *np =                                   \
                    ly > 0 ? cp - (size_t)w * 3 : NULL;            \
                const TYPE *nwp = (lx > 0 && ly > 0)               \
                                      ? cp - (size_t)w * 3 - 3     \
                                      : NULL;                      \
                for (ch = 0; ch < 3; ch++)                         \
                    cost += ent_cost[abs(                          \
                        cp[ch] -                                   \
                        med_predict(wp ? wp[ch] : 0,               \
                                    np ? np[ch] : 0,               \
                                    nwp ? nwp[ch] : 0))];          \
            }                                                      \
            if (cost >= limit)                                     \
                return cost;                                       \
        }                                                          \
        return cost;                                               \
    }

BLOCK_COST_INTRA_DOMAIN(uint8_t, block_cost_intra_rgb)
BLOCK_COST_INTRA_DOMAIN(int16_t, block_cost_intra_y)

#undef BLOCK_COST_INTRA_DOMAIN

/* Intra cost of one block: MED residuals in both domains, min
 * wins (exact). tframe is the whole current frame in YCoCg
 * (int16, stride w), read-only and shared by the mode
 * threads. v0.17: the domains are costed one at a time, the
 * second aborting as soon as it cannot beat the first -- the
 * old code always paid for both. A thread-local hint (last
 * winning domain) picks the order; order cannot change the
 * exact min, so threaded output stays byte-identical. */
static uint32_t block_cost_intra(const uint8_t *cur,
                                 const int16_t *tframe, uint32_t w,
                                 uint32_t bx, uint32_t by,
                                 uint32_t tx0, uint32_t ty0,
                                 uint32_t tw, uint32_t th)
{
    uint32_t x0 = bx * BLOCK_SIZE, y0 = by * BLOCK_SIZE;
    uint32_t x1 = x0 + BLOCK_SIZE < w ? x0 + BLOCK_SIZE : w;
    uint32_t y1 = y0 + BLOCK_SIZE < ty0 + th ? y0 + BLOCK_SIZE
                                             : ty0 + th;
    static _Thread_local int y_first = 1;
    uint32_t first, second;
    (void)tw;

    if (y_first) {
        first = block_cost_intra_y(tframe, w, x0, x1, y0, y1, tx0,
                                   ty0, UINT32_MAX);
        second = block_cost_intra_rgb(cur, w, x0, x1, y0, y1, tx0,
                                      ty0, first);
        if (second < first) {
            y_first = 0;
            return second;
        }
        return first;
    }
    first = block_cost_intra_rgb(cur, w, x0, x1, y0, y1, tx0, ty0,
                                 UINT32_MAX);
    second = block_cost_intra_y(tframe, w, x0, x1, y0, y1, tx0,
                                ty0, first);
    if (second < first) {
        y_first = 1;
        return second;
    }
    return first;
}

/* Fill one block row of motion-compensated RGB pixels
 * (prow, (x1-x0)*3 bytes) at motion vector (mx, my). Same
 * arithmetic as mc_pixel; the fast path has every half-pel
 * tap in-frame. */
static void fill_mc_row(const uint8_t *ref, uint32_t w, uint32_t h,
                        uint32_t x0, uint32_t x1, uint32_t y,
                        int mx, int my, int fast, int ix, int iy,
                        int fx, int fy, uint8_t *prow)
{
    uint32_t x;
    if (!fast) {
        for (x = x0; x < x1; x++) {
            int t[3];
            mc_pixel(ref, w, h, (int)x, (int)y, mx, my, t);
            prow[0] = (uint8_t)t[0];
            prow[1] = (uint8_t)t[1];
            prow[2] = (uint8_t)t[2];
            prow += 3;
        }
        return;
    }
    {
        const uint8_t *r0 =
            ref + ((size_t)((int)y + iy) * w +
                   (uint32_t)((int)x0 + ix)) * 3;
        const uint8_t *r1 = r0 + (size_t)w * 3;
#if defined(__SSE2__)
        if (x1 - x0 == BLOCK_SIZE && !(fx && fy)) {
            /* _mm_avg_epu8 is exactly (a + b + 1) / 2. */
            int j;
            for (j = 0; j < 3; j++) {
                __m128i a = _mm_loadu_si128(
                    (const __m128i *)(r0 + 16 * j));
                if (fx)
                    a = _mm_avg_epu8(a, _mm_loadu_si128(
                        (const __m128i *)(r0 + 16 * j + 3)));
                else if (fy)
                    a = _mm_avg_epu8(a, _mm_loadu_si128(
                        (const __m128i *)(r1 + 16 * j)));
                _mm_storeu_si128((__m128i *)(prow + 16 * j), a);
            }
            return;
        }
#endif
        for (x = x0; x < x1; x++) {
            if (!fx && !fy) {
                prow[0] = r0[0];
                prow[1] = r0[1];
                prow[2] = r0[2];
            } else if (fx && !fy) {
                prow[0] = (uint8_t)((r0[0] + r0[3] + 1) / 2);
                prow[1] = (uint8_t)((r0[1] + r0[4] + 1) / 2);
                prow[2] = (uint8_t)((r0[2] + r0[5] + 1) / 2);
            } else if (!fx && fy) {
                prow[0] = (uint8_t)((r0[0] + r1[0] + 1) / 2);
                prow[1] = (uint8_t)((r0[1] + r1[1] + 1) / 2);
                prow[2] = (uint8_t)((r0[2] + r1[2] + 1) / 2);
            } else {
                prow[0] = (uint8_t)(
                    (r0[0] + r0[3] + r1[0] + r1[3] + 2) / 4);
                prow[1] = (uint8_t)(
                    (r0[1] + r0[4] + r1[1] + r1[4] + 2) / 4);
                prow[2] = (uint8_t)(
                    (r0[2] + r0[5] + r1[2] + r1[5] + 2) / 4);
            }
            prow += 3;
            r0 += 3;
            r1 += 3;
        }
    }
}

/* Inter cost of one block in one domain, aborting per row at
 * limit (partial sum >= limit returned). */
static uint32_t block_cost_inter_domain(
    const uint8_t *cur, const int16_t *tframe, const uint8_t *ref,
    uint32_t w, uint32_t h, uint32_t x0, uint32_t x1, uint32_t y0,
    uint32_t y1, int mx, int my, int ycocg, uint32_t limit)
{
    int ix = mx >> 1, iy = my >> 1;
    int fx = mx & 1, fy = my & 1;
    int fast = ((int)x0 + ix >= 0 && (int)x1 + ix < (int)w &&
                (int)y0 + iy >= 0 && (int)y1 + iy < (int)h);
    uint32_t y, cost = 0;

    for (y = y0; y < y1; y++) {
        uint8_t prow[BLOCK_SIZE * 3];
        uint32_t i, nbytes = (x1 - x0) * 3;
        fill_mc_row(ref, w, h, x0, x1, y, mx, my, fast, ix, iy,
                    fx, fy, prow);
        if (!ycocg) {
            const uint8_t *cp = cur + ((size_t)y * w + x0) * 3;
            for (i = 0; i < nbytes; i++)
                cost += ent_cost[abs(cp[i] - prow[i])];
        } else {
            const int16_t *tp = tframe + ((size_t)y * w + x0) * 3;
            for (i = 0; i < nbytes; i += 3) {
                int ty[3], ch;
                ycocg_forward_i(prow[i], prow[i + 1], prow[i + 2],
                                &ty[0], &ty[1], &ty[2]);
                for (ch = 0; ch < 3; ch++)
                    cost += ent_cost[abs(tp[i + ch] - ty[ch])];
            }
        }
        if (cost >= limit)
            return cost;
    }
    return cost;
}

/* Inter cost of one block at motion vector (mx, my), both
 * domains, min wins. The caller only compares the result
 * against limit (inter wins iff cost < limit), so v0.17
 * costs one domain first (thread-local winner hint): if it
 * finishes under limit the min is under limit and the other
 * domain -- and its per-pixel YCoCg transform -- is skipped;
 * if it aborts, the other domain decides. The returned value
 * is < limit exactly when the true min is, which is all the
 * mode decision reads. */
static uint32_t block_cost_inter(const uint8_t *cur,
                                 const int16_t *tframe,
                                 const uint8_t *ref,
                                 uint32_t w, uint32_t h,
                                 uint32_t bx, uint32_t by,
                                 int mx, int my, uint32_t limit)
{
    uint32_t x0 = bx * BLOCK_SIZE, y0 = by * BLOCK_SIZE;
    uint32_t x1 = x0 + BLOCK_SIZE < w ? x0 + BLOCK_SIZE : w;
    uint32_t y1 = y0 + BLOCK_SIZE < h ? y0 + BLOCK_SIZE : h;
    static _Thread_local int y_first = 1;
    uint32_t cost;

    cost = block_cost_inter_domain(cur, tframe, ref, w, h, x0, x1,
                                   y0, y1, mx, my, y_first, limit);
    if (cost < limit)
        return cost;
    cost = block_cost_inter_domain(cur, tframe, ref, w, h, x0, x1,
                                   y0, y1, mx, my, !y_first, limit);
    if (cost < limit)
        y_first = !y_first;
    return cost;
}

/* Motion-vector predictor: per-component median of the left,
 * top and top-right neighbours' MVs; intra or out-of-frame
 * neighbours count as (0,0). Shared by the v9 mode/MV section
 * writer and reader; all three neighbours precede the block
 * in raster order, so the decoder knows them. */
static void mv_predictor(const uint8_t *modes, const int16_t *mvs,
                         uint32_t bw, uint32_t bx, uint32_t by,
                         int *pmx, int *pmy)
{
    static const int off[3][2] = { { -1, 0 }, { 0, -1 }, { 1, -1 } };
    int cand[3][2];
    int k, ch;

    for (k = 0; k < 3; k++) {
        int nx = (int)bx + off[k][0];
        int ny = (int)by + off[k][1];
        cand[k][0] = 0;
        cand[k][1] = 0;
        if (nx >= 0 && ny >= 0 && nx < (int)bw) {
            size_t nb = (size_t)ny * bw + (uint32_t)nx;
            if (modes[nb] != 0) {
                cand[k][0] = mvs[nb * 2];
                cand[k][1] = mvs[nb * 2 + 1];
            }
        }
    }
    for (ch = 0; ch < 2; ch++) {
        int a = cand[0][ch], b = cand[1][ch], c = cand[2][ch];
        int mn = a < b ? (a < c ? a : c) : (b < c ? b : c);
        int mx = a > b ? (a > c ? a : c) : (b > c ? b : c);
        int med = a + b + c - mn - mx;
        if (ch == 0)
            *pmx = med;
        else
            *pmy = med;
    }
}

/* Diamond-style search for the best integer motion vector of a
 * block, then half-pel refinement. Returns the best SAD.
 * Candidates abort early against the running best (see
 * block_sad): a candidate that cannot beat the best is dropped
 * as soon as its partial sum exceeds it, which cannot change
 * which vector wins or the returned minimum. */
static uint32_t motion_search(const uint8_t *cur, const uint8_t *ref,
                              uint32_t w, uint32_t h,
                              uint32_t bx, uint32_t by,
                              int *out_mx, int *out_my)
{
    int dx = 0, dy = 0, step = MV_RANGE / 2;
    uint32_t best = block_sad(cur, ref, w, h, bx, by, 0, 0,
                              UINT32_MAX);
    /* Candidates already evaluated (v0.14): the diamond walk
     * revisits positions after the centre moves. Skipping a
     * repeat cannot change the outcome — best only decreases,
     * so a candidate that lost (s >= best then) or aborted
     * (partial sum > best then) still cannot win now, where
     * winning needs s < best. */
    /* Thread-local stamp array instead of a 1 KiB memset per
     * block (v0.17): a candidate counts as visited when its
     * stamp equals this search's generation. Same skip
     * semantics as the bitset it replaces. */
    static _Thread_local uint32_t
        visited_stamp[2 * MV_RANGE + 1][2 * MV_RANGE + 1];
    static _Thread_local uint32_t visited_gen = 0;
    uint32_t gen = ++visited_gen;
    if (gen == 0) {
        memset(visited_stamp, 0, sizeof(visited_stamp));
        gen = ++visited_gen;
    }
    visited_stamp[MV_RANGE][MV_RANGE] = gen;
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
            if (visited_stamp[ndy + MV_RANGE][ndx + MV_RANGE] ==
                gen)
                continue;
            visited_stamp[ndy + MV_RANGE][ndx + MV_RANGE] = gen;
            s = block_sad(cur, ref, w, h, bx, by, ndx, ndy, best);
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
        s = block_sad_hp(cur, ref, w, h, bx, by, mx, my, best);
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

/* Compute the residual symbols of one tile, plus each symbol's
 * context, packed as sym | ctx << 16 (v0.17). packed must
 * hold tw*th*3 entries.
 * modes/mvs cover the whole frame; ref is NULL for keyframes
 * (all intra). Intra pixels use the MED predictor; the context
 * comes from the activity dh + dv of the seven neighbours
 * (intra) or the motion-compensated neighbours (inter).
 * Neighbours stop at tile edges.
 *
 * Each context also splits on whether the previous coded
 * symbol in tile raster order was zero (prev_sym, reset per
 * tile); low-band intra contexts split by MED branch too
 * (ctx_index). Intra residuals are taken against the
 * mode-shifted prediction (mode_shift_state, reset per
 * tile); prev_sym tracks the coded (shifted) symbol.
 *
 * With ycocg set, residuals are computed in the YCoCg-R domain:
 * the current pixel and its neighbours come from the tile's
 * transformed buffer tcur, and each motion-compensated plane
 * pixel is the YCoCg-R transform of the RGB motion-compensated
 * pixel (half-pel averaging happens in RGB, then the transform
 * is applied -- this is the v5/v6 predictor definition, shared
 * exactly by the decoder). With ycocg clear this is exactly
 * the v4
 * computation on the RGB frame. Motion search and the
 * per-block modes are decided in the RGB domain in both cases
 * (motion vectors are geometric; reusing them for YCoCg tiles
 * only affects size, never correctness).
 *
 * Speed (v0.9, cache fixed in v0.14): neighbours are loaded
 * as triples once per pixel instead of once per channel, and
 * inter pixels read their neighbours from a motion-compensated
 * plane (block-local coords -2..16) cached per block column
 * for the whole block row — the old code spent 8 mc_sample
 * calls per pixel-channel, and the v0.9 single-block cache
 * still rebuilt each plane 16 times. All values are identical
 * to the old per-pixel calls (same mc_pixel arithmetic, same
 * clamping, same MED/context). */
static void tile_residuals(const uint8_t *rgb, const uint8_t *ref,
                           const int16_t *tcur, int ycocg,
                           const uint8_t *modes, const int16_t *mvs,
                           uint32_t w, uint32_t h,
                           uint32_t tx0, uint32_t ty0,
                           uint32_t tw, uint32_t th,
                           uint32_t *packed)
{
    uint32_t bw = (w + BLOCK_SIZE - 1) / BLOCK_SIZE;
    uint32_t lx, ly;
    size_t idx = 0;
    int ch;
    uint32_t prev_sym = 0; /* previous symbol, tile raster order */
    mode_shift_state ms;
    memset(&ms, 0, sizeof(ms));

    /* Motion-compensated planes for the current block row
     * (v0.14: caching only the last block rebuilt each plane
     * on every one of its 16 pixel rows). */
    mc_row_cache mc_cache;
    mc_row_cache_init(&mc_cache);

    for (ly = 0; ly < th; ly++) {
        for (lx = 0; lx < tw; lx++) {
            uint32_t x = tx0 + lx, y = ty0 + ly;
            uint32_t bx = x / BLOCK_SIZE, by = y / BLOCK_SIZE;
            size_t blk = (size_t)by * bw + bx;
            int inter = (ref != NULL && modes != NULL &&
                         modes[blk] != 0);
            int cur3[3];
            if (ycocg) {
                const int16_t *tp =
                    tcur + ((size_t)ly * tw + lx) * 3;
                for (ch = 0; ch < 3; ch++)
                    cur3[ch] = tp[ch];
            } else {
                const uint8_t *cp = rgb + ((size_t)y * w + x) * 3;
                for (ch = 0; ch < 3; ch++)
                    cur3[ch] = cp[ch];
            }
            if (inter) {
                int lbx = (int)(x - bx * BLOCK_SIZE);
                int lby = (int)(y - by * BLOCK_SIZE);
                int k;
                const int16_t *pl = mc_row_plane(
                    &mc_cache, ref, w, h, bx, by,
                    bx - tx0 / BLOCK_SIZE, mvs[blk * 2],
                    mvs[blk * 2 + 1], ycocg);
                for (ch = 0; ch < 3; ch++) {
                    int nb7[7], dh, dv, act, pred, r;
                    const int16_t *pc =
                        pl + (ch * MC_PLANE_H + lby + 2) *
                                 MC_PLANE_W +
                             lbx + 2;
                    for (k = 0; k < 7; k++)
                        nb7[k] = pc[NB_OFF[k][1] * MC_PLANE_W +
                                    NB_OFF[k][0]];
                    gap_gradients(nb7, &dh, &dv);
                    act = dh + dv;
                    pred = pc[0];
                    r = cur3[ch] - pred;
                    {
                        uint32_t sym = zigzag(r);
                        /* Packed symbol stream (v0.17): symbol
                         * in the low 16 bits, context above
                         * it, one store per symbol instead of
                         * two. */
                        packed[idx++] =
                            sym |
                            ((uint32_t)ctx_index(
                                 1, act, ch, prev_sym != 0, 0)
                             << 16);
                        prev_sym = sym;
                    }
                }
            } else {
                int pred3[3], act3[3], k3[3];
                int ctxbase3[3], ctxstep3[3];
                if (lx >= 2 && ly >= 2 && lx + 1 < tw) {
                    /* Interior: every neighbour exists (v0.17). */
                    if (ycocg)
                        intra_pred3_i16(
                            tcur + ((size_t)ly * tw + lx) * 3,
                            (size_t)tw * 3, pred3, act3, k3,
                            ctxbase3, ctxstep3);
                    else
                        intra_pred3_u8(
                            rgb + ((size_t)y * w + x) * 3,
                            (size_t)w * 3, pred3, act3, k3,
                            ctxbase3, ctxstep3);
                } else {
                    int nb[7][3];
                    if (ycocg)
                        intra_neighbors3_t(tcur, lx, ly, tw, th,
                                           nb);
                    else
                        intra_neighbors3(rgb, w, x, y, lx, ly, tw,
                                         th, nb);
                    intra_pred3(nb, pred3, act3, k3, ctxbase3,
                                ctxstep3);
                }
                for (ch = 0; ch < 3; ch++) {
                    int r0 = cur3[ch] - pred3[ch];
                    int shift = mode_shift_get(&ms, k3[ch]);
                    int r = mode_shift_clamps(pred3[ch], shift,
                                              ycocg, ch)
                                ? r0
                                : r0 - shift;
                    {
                        uint32_t sym = zigzag(r);
                        packed[idx++] =
                            sym |
                            ((uint32_t)(ctxbase3[ch] +
                                        (prev_sym != 0) *
                                            ctxstep3[ch])
                             << 16);
                        prev_sym = sym;
                    }
                    mode_shift_update(&ms, k3[ch], r0);
                }
            }
        }
    }
}

/* Estimated coded size (bytes) of one transform's residuals:
 * the sum over the 60 contexts of the Shannon entropy of the
 * per-context symbol histogram, plus table overhead priced
 * with the v7 Exp-Golomb table coding (1 byte for the count
 * varint + the exact gap codes + freq codes at the
 * approximately normalized frequency). The rANS stream's
 * 4-byte state and the 9-byte tile
 * header are identical for both transforms and are left out —
 * they cannot change which one wins. counts is indexed
 * [ctx][symbol] with nsyms symbols per context and `stride`
 * entries per row. */
static double tile_estimate(const uint32_t *counts, int nsyms,
                            int stride)
{
    double bytes = 0.0;
    int c, s;

    for (c = 0; c < ZVX_NCTX; c++) {
        const uint32_t *cc = counts + (size_t)c * (size_t)stride;
        uint32_t total = 0;
        double bits = 0.0;
        for (s = 0; s < nsyms; s++)
            total += cc[s];
        if (total == 0) {
            /* Empty context: only the 1-byte zero count. */
            bytes += 1.0;
            continue;
        }
        {
            int prev = -1;
            double table_bits = 0.0;
            for (s = 0; s < nsyms; s++) {
                uint32_t cnt = cc[s];
                if (cnt != 0) {
                    /* Approximately normalized frequency, as
                     * zvx_rans_normalize_freq would produce. */
                    uint32_t af = (uint32_t)(
                        4096.0 * (double)cnt / (double)total + 0.5);
                    if (af < 1)
                        af = 1;
                    if (af > 4096)
                        af = 4096;
                    table_bits += (double)eg_bits(
                                      (uint32_t)(s - prev - 1)) +
                                  (double)eg_bits(af - 1u);
                    prev = s;
                    bits -= (double)cnt *
                            log2((double)cnt / (double)total);
                }
            }
            bytes += bits / 8.0 + 1.0 + table_bits / 8.0;
        }
    }
    return bytes;
}


/* Sampled transform gate: estimate each domain's coded size
 * from residuals at a subsampled grid of pixels (every 4th
 * column, every 2nd row on large tiles -- ~1/8 of pixels, still
 * thousands of samples per tile) and return 1 for YCoCg, 0 for
 * RGB. The estimate is the Shannon entropy of the sampled
 * residual histogram (one histogram per domain, contexts
 * ignored), scaled to the full tile, plus a table-overhead
 * allowance of 8 bytes per distinct sampled symbol (the
 * Exp-Golomb tables hold ~1-2 bytes per distinct symbol per
 * context; at 60 contexts a symbol typically appears in
 * about four of them -- double the v7 allowance).
 * Sampling
 * error can only flip the decision when the two domains are
 * near-tied, in which case picking either costs about the
 * same size; on natural footage YCoCg wins by ~18%, far above
 * sampling noise. Predictors at sampled pixels are exactly the
 * coded predictors (MED intra, RGB motion compensation with
 * the YCoCg predictor defined as its transform), so the gate
 * measures the real residual distributions. The sampled gate
 * deliberately ignores the mode-shift bias (it only flips
 * near-tied decisions); the exact small-tile evaluation runs
 * tile_residuals in both domains, mode-shift included. */
static int tile_gate_ycocg(const uint8_t *rgb, const uint8_t *ref,
                           const uint8_t *modes, const int16_t *mvs,
                           uint32_t w, uint32_t h,
                           uint32_t tx0, uint32_t ty0,
                           uint32_t tw, uint32_t th)
{
    uint32_t counts_rgb[ZVX_SYMS_RGB];
    uint32_t counts_y[ZVX_SYMS_YCOCG];
    uint32_t bw = (w + BLOCK_SIZE - 1) / BLOCK_SIZE;
    uint32_t sx = tw > 128 ? 4 : 2;
    uint32_t sy = th > 128 ? 2 : 1;
    uint32_t lx, ly;
    uint64_t sampled = 0;
    double est_rgb, est_y, scale;
    int ch;

    memset(counts_rgb, 0, sizeof(counts_rgb));
    memset(counts_y, 0, sizeof(counts_y));
    for (ly = 0; ly < th; ly += sy) {
        for (lx = 0; lx < tw; lx += sx) {
            uint32_t x = tx0 + lx, y = ty0 + ly;
            uint32_t bx = x / BLOCK_SIZE, by = y / BLOCK_SIZE;
            size_t blk = (size_t)by * bw + bx;
            int inter = (ref != NULL && modes != NULL &&
                         modes[blk] != 0);
            const uint8_t *cp = rgb + ((size_t)y * w + x) * 3;
            int cur_rgb[3], cur_y[3], pred_rgb[3], pred_y[3];
            for (ch = 0; ch < 3; ch++)
                cur_rgb[ch] = cp[ch];
            ycocg_forward_i(cur_rgb[0], cur_rgb[1], cur_rgb[2],
                              &cur_y[0], &cur_y[1], &cur_y[2]);
            if (inter) {
                mc_pixel(ref, w, h, (int)x, (int)y,
                         mvs[blk * 2], mvs[blk * 2 + 1], pred_rgb);
                ycocg_forward_i(pred_rgb[0], pred_rgb[1],
                                  pred_rgb[2], &pred_y[0],
                                  &pred_y[1], &pred_y[2]);
            } else {
                /* W, N, NW neighbours, tile-gated, missing = 0
                 * (transform of (0,0,0) is (0,0,0), matching the
                 * YCoCg intra gating). */
                int nb_rgb[3][3], nb_y[3][3], k;
                static const int off[3][2] = { { -1, 0 }, { 0, -1 },
                                               { -1, -1 } };
                for (k = 0; k < 3; k++) {
                    int ok = (k == 0 && lx > 0) ||
                             (k == 1 && ly > 0) ||
                             (k == 2 && lx > 0 && ly > 0);
                    if (ok) {
                        const uint8_t *np =
                            rgb + ((size_t)(y + off[k][1]) * w +
                                   (uint32_t)(x + off[k][0])) * 3;
                        for (ch = 0; ch < 3; ch++)
                            nb_rgb[k][ch] = np[ch];
                    } else {
                        for (ch = 0; ch < 3; ch++)
                            nb_rgb[k][ch] = 0;
                    }
                    ycocg_forward_i(nb_rgb[k][0], nb_rgb[k][1],
                                      nb_rgb[k][2], &nb_y[k][0],
                                      &nb_y[k][1], &nb_y[k][2]);
                }
                for (ch = 0; ch < 3; ch++) {
                    pred_rgb[ch] = med_predict(nb_rgb[0][ch],
                                               nb_rgb[1][ch],
                                               nb_rgb[2][ch]);
                    pred_y[ch] = med_predict(nb_y[0][ch],
                                             nb_y[1][ch],
                                             nb_y[2][ch]);
                }
            }
            for (ch = 0; ch < 3; ch++) {
                counts_rgb[zigzag(cur_rgb[ch] - pred_rgb[ch])]++;
                counts_y[zigzag(cur_y[ch] - pred_y[ch])]++;
            }
            sampled++;
        }
    }
    scale = (double)tw * (double)th / (double)sampled;
    {
        /* Entropy estimate reusing tile_estimate's shape: one
         * pseudo-context row, overhead 8 bytes/distinct symbol
         * (see comment above). */
        double bits_rgb = 0.0, bits_y = 0.0;
        int distinct_rgb = 0, distinct_y = 0, s2;
        double total = (double)sampled * 3.0;
        for (s2 = 0; s2 < ZVX_SYMS_RGB; s2++) {
            if (counts_rgb[s2] != 0) {
                distinct_rgb++;
                bits_rgb -= (double)counts_rgb[s2] *
                            log2((double)counts_rgb[s2] / total);
            }
        }
        for (s2 = 0; s2 < ZVX_SYMS_YCOCG; s2++) {
            if (counts_y[s2] != 0) {
                distinct_y++;
                bits_y -= (double)counts_y[s2] *
                          log2((double)counts_y[s2] / total);
            }
        }
        est_rgb = bits_rgb * scale / 8.0 + 8.0 * distinct_rgb;
        est_y = bits_y * scale / 8.0 + 8.0 * distinct_y;
    }
    return est_y < est_rgb;
}

/* Encode one tile. out must hold 9 + tw*th*3 bytes (the raw size).
 * Returns the tile length, or 0 on failure. Coded layout: u32 tw,
 * u32 th, u8 flags (0x00 RGB, 0x02 YCoCg), then per context 0..59
 * a uvarint table count plus the Exp-Golomb bit-packed
 * (gap, freq - 1) entries, then the single context-adaptive
 * rANS stream. Large tiles pick
 * their transform with the sampled gate (tile_gate_ycocg) and
 * run only the winner's residual pass; small tiles (<= 8192
 * pixels, where the dual pass is cheap and table overhead
 * dominates the estimate) are evaluated exactly in both
 * domains and the smaller tile_estimate wins. */
static size_t tile_encode(const uint8_t *rgb, const uint8_t *ref,
                          const uint8_t *modes, const int16_t *mvs,
                          uint32_t w, uint32_t h,
                          uint32_t tx0, uint32_t ty0,
                          uint32_t tw, uint32_t th,
                          uint8_t *out, size_t out_cap)
{
    size_t n = (size_t)tw * th * 3;
    size_t raw_len = 9 + n;
    uint32_t *packed_rgb = NULL, *packed_y = NULL;
    /* Counts at a padded stride of 1024 (v0.17) so the
     * histogram index is (ctx << 10) | sym. 60 contexts make
     * these ~490 KiB together: heap, not stack. */
    uint32_t *counts_rgb = NULL, *counts_y = NULL;
    uint16_t *freq = NULL;
    /* Packed freq | cum << 13 at stride 1024 for the rANS
     * encode loop (v0.17), same packing as decode's fc. */
    uint32_t *packed_fc = NULL;
    uint8_t *rans_out;
    size_t rans_len, coded_len, i;
    int c, s, nsyms, ycocg;
    uint32_t ly;
    uint32_t *packed;
    int16_t *tcur = NULL;
    int exact = ((size_t)tw * th <= 8192);

    if (out_cap < raw_len)
        return 0;
    /* -1: undecided (exact dual evaluation); else the gate's
     * pick and only that domain's buffers are allocated. */
    ycocg = exact ? -1
                  : tile_gate_ycocg(rgb, ref, modes, mvs, w, h,
                                    tx0, ty0, tw, th);
    if (ycocg != 1)
        packed_rgb = (uint32_t *)malloc(n * sizeof(uint32_t));
    if (ycocg != 0) {
        packed_y = (uint32_t *)malloc(n * sizeof(uint32_t));
        tcur = (int16_t *)malloc(n * sizeof(int16_t));
    }
    if (ycocg != 1)
        counts_rgb = (uint32_t *)malloc(
            (size_t)ZVX_NCTX * 1024 * sizeof(uint32_t));
    if (ycocg != 0)
        counts_y = (uint32_t *)malloc(
            (size_t)ZVX_NCTX * 1024 * sizeof(uint32_t));
    freq = (uint16_t *)malloc((size_t)ZVX_NCTX * ZVX_SYMS_YCOCG *
                              sizeof(uint16_t));
    packed_fc = (uint32_t *)malloc((size_t)ZVX_NCTX * 1024 *
                                   sizeof(uint32_t));
    if ((ycocg != 1 && (packed_rgb == NULL ||
                        counts_rgb == NULL)) ||
        (ycocg != 0 && (packed_y == NULL || tcur == NULL ||
                        counts_y == NULL)) ||
        freq == NULL || packed_fc == NULL) {
        free(packed_rgb);
        free(packed_y);
        free(tcur);
        free(counts_rgb);
        free(counts_y);
        free(freq);
        free(packed_fc);
        return 0;
    }

    if (ycocg != 1) {
        /* RGB residuals (v5 predictors, v10 contexts). */
        tile_residuals(rgb, ref, NULL, 0, modes, mvs, w, h,
                       tx0, ty0, tw, th, packed_rgb);
        memset(counts_rgb, 0,
               (size_t)ZVX_NCTX * 1024 * sizeof(uint32_t));
        for (i = 0; i < n; i++) {
            uint32_t pk = packed_rgb[i];
            counts_rgb[((pk >> 16) << 10) | (pk & 0xffffu)]++;
        }
    }
    if (ycocg != 0) {
        /* YCoCg residuals on the transformed tile. */
        transform_tile_ycocg(rgb, w, tx0, ty0, tw, th, tcur);
        tile_residuals(rgb, ref, tcur, 1, modes, mvs, w, h,
                       tx0, ty0, tw, th, packed_y);
        memset(counts_y, 0,
               (size_t)ZVX_NCTX * 1024 * sizeof(uint32_t));
        for (i = 0; i < n; i++) {
            uint32_t pk = packed_y[i];
            counts_y[((pk >> 16) << 10) | (pk & 0xffffu)]++;
        }
    }
    free(tcur);

    if (ycocg < 0) {
        /* Exact selection for small tiles: the smaller
         * estimated coded size wins; ties go to RGB. */
        ycocg = (tile_estimate(counts_y, ZVX_SYMS_YCOCG, 1024) <
                 tile_estimate(counts_rgb, ZVX_SYMS_RGB, 1024));
    }
    nsyms = ycocg ? ZVX_SYMS_YCOCG : ZVX_SYMS_RGB;
    packed = ycocg ? packed_y : packed_rgb;
    free(ycocg ? packed_rgb : packed_y);

    for (c = 0; c < ZVX_NCTX; c++) {
        const uint32_t *cc = (ycocg ? counts_y : counts_rgb) +
                             ((size_t)c << 10);
        uint32_t total = 0;
        for (s = 0; s < nsyms; s++)
            total += cc[s];
        if (total == 0) {
            /* Empty context: no table, never encoded from. */
            memset(freq + (size_t)c * nsyms, 0,
                   (size_t)nsyms * sizeof(uint16_t));
            memset(packed_fc + ((size_t)c << 10), 0,
                   (size_t)nsyms * sizeof(uint32_t));
            continue;
        }
        if (zvx_rans_normalize_freq(cc, nsyms,
                                    freq + (size_t)c * nsyms) != 0) {
            free(packed);
            free(counts_rgb);
            free(counts_y);
            free(freq);
            free(packed_fc);
            return 0;
        }
        {
            /* Packed freq | cum << 13 (cum = running sum). */
            const uint16_t *frow = freq + (size_t)c * nsyms;
            uint32_t *pfc = packed_fc + ((size_t)c << 10);
            uint32_t run = 0;
            for (s = 0; s < nsyms; s++) {
                pfc[s] = (uint32_t)frow[s] | (run << 13);
                run += frow[s];
            }
        }
    }

    free(counts_rgb);
    free(counts_y);
    rans_out = (uint8_t *)malloc(2 * n + 16);
    if (rans_out == NULL) {
        free(packed);
        free(freq);
        free(packed_fc);
        return 0;
    }
    rans_len = zvx_rans_encode_ctx_packed(packed, n, packed_fc,
                                          rans_out, 2 * n + 16);
    free(packed);
    if (rans_len == 0) {
        free(rans_out);
        free(freq);
        free(packed_fc);
        return 0;
    }
    coded_len = 9 + rans_len;
    for (c = 0; c < ZVX_NCTX; c++)
        coded_len += table_coded_len(freq + (size_t)c * nsyms,
                                     nsyms);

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
        free(freq);
        free(packed_fc);
        return raw_len;
    }

    out[8] = ycocg ? 0x02 : 0x00;
    {
        size_t pos = 9;
        for (c = 0; c < ZVX_NCTX; c++) {
            const uint16_t *frow = freq + (size_t)c * nsyms;
            uint32_t count = 0;
            int prev = -1;
            bit_writer bw;
            for (s = 0; s < nsyms; s++)
                if (frow[s] != 0)
                    count++;
            /* coded_len < raw_len <= out_cap, and table_coded_len
             * priced this context exactly, so the writes below
             * stay inside out_cap. */
            if (write_uvarint(out, out_cap, &pos, count) != 0) {
                free(rans_out);
                free(freq);
                free(packed_fc);
                return 0;
            }
            bw.buf = out + pos;
            bw.byte_pos = 0;
            bw.acc = 0;
            bw.acc_bits = 0;
            for (s = 0; s < nsyms; s++) {
                uint16_t f = frow[s];
                if (f == 0)
                    continue;
                bw_put_eg(&bw, (uint32_t)(s - prev - 1));
                bw_put_eg(&bw, (uint32_t)f - 1u);
                prev = s;
            }
            pos += bw_finish(&bw);
        }
        if (pos + rans_len != coded_len) {
            /* table_coded_len and the writer disagree: never
             * write past the priced length. */
            free(rans_out);
            free(freq);
            free(packed_fc);
            return 0;
        }
        memcpy(out + pos, rans_out, rans_len);
    }
    free(rans_out);
    free(freq);
    free(packed_fc);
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
        /* Raw pixels (always packed RGB). */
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
    if (flags & (uint8_t)~0x02u)
        return;

    /* Coded: 60 per-context frequency tables (uvarint count +
     * Exp-Golomb bit-packed entries, as v7) + one
     * context-adaptive rANS stream. Bit 1 of the flags selects
     * the YCoCg transform (1021 symbols); without it the tile
     * is RGB (511 symbols, as in v4/v5). */
    {
        int ycocg = (flags & 0x02) != 0;
        int nsyms = ycocg ? ZVX_SYMS_YCOCG : ZVX_SYMS_RGB;
        /* Decode tables: stab maps (ctx, slot) -> symbol
         * (uint16, 480 KiB for 60 contexts) and fc packs each
         * symbol's freq | cum<<13 into one uint32 (freq needs
         * 13 bits: it can be 4096), at a padded stride of
         * 1024 so the per-symbol index is a shift. The v5
         * codec used a single uint64 per slot (one load per
         * symbol), but at 60 contexts that table is 1.9 MiB
         * and thrashes cache; two smaller dependent loads are
         * faster here. Heap, not stack.
         *
         * v0.14: stab/fc are built directly while parsing the
         * Exp-Golomb entries (they arrive in symbol order, so
         * cum is the running sum). The old code materialised
         * freq+cum arrays, memset/calloc'd ~612 KiB per tile
         * and scanned all 60*nsyms entries twice more. fc
         * entries for absent symbols are never read (stab
         * only points at present symbols); an empty context
         * gets a zeroed stab row and fc[..][0] = 0, so any
         * decode from it still fails on the zero frequency. */
        uint16_t *stab = (uint16_t *)malloc(
            (size_t)ZVX_NCTX * ZVX_RANS_PROB_SIZE * sizeof(uint16_t));
        uint32_t *fc = (uint32_t *)malloc(
            (size_t)ZVX_NCTX * 1024 * sizeof(uint32_t));
        int16_t *trec = NULL;
        zvx_rans_decoder dec;
        const uint8_t *rans_data;
        size_t rans_len, pos = 9;
        int c, e;
        /* trec: YCoCg tiles are reconstructed into this
         * tile-local transformed buffer first (intra neighbours
         * read it), then inverse-transformed pixel by pixel into
         * the RGB output as each pixel's three channels land. */
        if (stab == NULL || fc == NULL)
            goto coded_fail;

        for (c = 0; c < ZVX_NCTX; c++) {
            uint32_t count, sum = 0;
            int prev = -1;
            bit_reader br;
            uint16_t *stab_c =
                stab + (size_t)c * ZVX_RANS_PROB_SIZE;
            uint32_t *fc_c = fc + ((size_t)c << 10);
            if (read_uvarint(data, len, &pos, &count) != 0)
                goto coded_fail;
            if (count > (uint32_t)nsyms)
                goto coded_fail;
            br.data = data;
            br.len = len;
            br.byte_pos = pos;
            br.acc = 0;
            br.acc_bits = 0;
            for (e = 0; e < (int)count; e++) {
                uint32_t gap, fm1, f, slot;
                int sym;
                if (br_get_eg(&br, &gap) != 0 ||
                    br_get_eg(&br, &fm1) != 0)
                    goto coded_fail;
                sym = prev + 1 + (int)gap;
                f = fm1 + 1u;
                if (sym >= nsyms || f > ZVX_RANS_PROB_SIZE)
                    goto coded_fail;
                if (sum + f > ZVX_RANS_PROB_SIZE)
                    goto coded_fail;
                fc_c[sym] = f | (sum << 13);
                for (slot = sum; slot < sum + f; slot++)
                    stab_c[slot] = (uint16_t)sym;
                sum += f;
                prev = sym;
            }
            pos = br_finish(&br);
            if (pos == 0)
                goto coded_fail;
            if (count > 0) {
                if (sum != ZVX_RANS_PROB_SIZE)
                    goto coded_fail;
            } else {
                memset(stab_c, 0,
                       (size_t)ZVX_RANS_PROB_SIZE *
                           sizeof(uint16_t));
                fc_c[0] = 0;
            }
        }

        rans_data = data + pos;
        rans_len = len - pos;
        if (zvx_rans_decoder_init(&dec, rans_data, rans_len) != 0)
            goto coded_fail;

        if (ycocg) {
            /* trec is only read by intra pixels (their
             * neighbours). A predicted tile whose blocks are
             * all inter never reads it, so skip the allocation
             * and the per-pixel writes there. Keyframes are
             * all-intra and always need it. */
            int need_trec = (job->ref == NULL || job->modes == NULL);
            if (!need_trec) {
                uint32_t bw2 = (job->w + BLOCK_SIZE - 1) /
                               BLOCK_SIZE;
                uint32_t bx0 = job->tx0 / BLOCK_SIZE;
                uint32_t bx1 = (job->tx0 + tw - 1) / BLOCK_SIZE;
                uint32_t by0 = job->ty0 / BLOCK_SIZE;
                uint32_t by1 = (job->ty0 + th - 1) / BLOCK_SIZE;
                uint32_t bx2, by2;
                for (by2 = by0; by2 <= by1 && !need_trec; by2++)
                    for (bx2 = bx0; bx2 <= bx1; bx2++)
                        if (job->modes[(size_t)by2 * bw2 + bx2] == 0)
                            need_trec = 1;
            }
            if (need_trec) {
                trec = (int16_t *)malloc(n * sizeof(int16_t));
                if (trec == NULL)
                    goto coded_fail;
            }
        }

        /* Decode and reconstruct in one raster-order loop: the
         * context of each symbol comes from neighbours already
         * reconstructed (intra) or motion-compensated (inter). */
        {
            uint32_t bw = (job->w + BLOCK_SIZE - 1) / BLOCK_SIZE;
            /* Motion-compensated planes for the current block
             * row (same layout and values as tile_residuals;
             * v0.14 row cache, see mc_row_cache). */
            mc_row_cache mc_cache;
            mc_row_cache_init(&mc_cache);
            uint32_t prev_sym = 0; /* previous decoded symbol */
            mode_shift_state ms;
            memset(&ms, 0, sizeof(ms));
            for (ly = 0; ly < th; ly++) {
                uint32_t y = job->ty0 + ly;
                uint32_t by = y / BLOCK_SIZE;
                size_t blk_row = (size_t)by * bw;
                uint8_t *rowp = job->rgb +
                                ((size_t)y * job->w + job->tx0) * 3;
                for (lx = 0; lx < tw; lx++) {
                    uint32_t x = job->tx0 + lx;
                    uint32_t bx = x / BLOCK_SIZE;
                    size_t blk = blk_row + bx;
                    int inter = (job->ref != NULL &&
                                 job->modes != NULL &&
                                 job->modes[blk] != 0);
                    uint8_t *op = rowp + (size_t)lx * 3;
                    int pred3[3], act3[3];
                    int k3[3] = { 0, 0, 0 };
                    int ctxbase3[3] = { 0, 0, 0 };
                    int ctxstep3[3] = { 1, 1, 1 };
                    if (inter) {
                        int lbx = (int)(x & (BLOCK_SIZE - 1));
                        int lby = (int)(y & (BLOCK_SIZE - 1));
                        int k;
                        const int16_t *pl = mc_row_plane(
                            &mc_cache, job->ref, job->w, job->h,
                            bx, by, bx - job->tx0 / BLOCK_SIZE,
                            job->mvs[blk * 2],
                            job->mvs[blk * 2 + 1], ycocg);
                        for (ch = 0; ch < 3; ch++) {
                            int nb7[7], dh, dv;
                            const int16_t *pc =
                                pl + (ch * MC_PLANE_H + lby + 2) *
                                         MC_PLANE_W +
                                     lbx + 2;
                            for (k = 0; k < 7; k++)
                                nb7[k] =
                                    pc[NB_OFF[k][1] * MC_PLANE_W +
                                       NB_OFF[k][0]];
                            gap_gradients(nb7, &dh, &dv);
                            act3[ch] = dh + dv;
                            pred3[ch] = pc[0];
                            ctxbase3[ch] =
                                48 + (((act3[ch] > 32) * 3 + ch) *
                                      2);
                            ctxstep3[ch] = 1;
                        }
                    } else {
                        if (lx >= 2 && ly >= 2 && lx + 1 < tw) {
                            /* Interior: every neighbour exists
                             * and is already reconstructed
                             * (v0.17). trec is non-NULL here:
                             * an intra pixel means need_trec. */
                            if (ycocg)
                                intra_pred3_i16(
                                    trec + ((size_t)ly * tw + lx) *
                                               3,
                                    (size_t)tw * 3, pred3, act3, k3,
                                    ctxbase3, ctxstep3);
                            else
                                intra_pred3_u8(
                                    job->rgb +
                                        ((size_t)y * job->w + x) * 3,
                                    (size_t)job->w * 3, pred3, act3,
                                    k3, ctxbase3, ctxstep3);
                        } else {
                            int nb[7][3];
                            if (ycocg)
                                intra_neighbors3_t(trec, lx, ly,
                                                   job->tw, job->th,
                                                   nb);
                            else
                                intra_neighbors3(job->rgb, job->w,
                                                 x, y, lx, ly,
                                                 job->tw, job->th,
                                                 nb);
                            intra_pred3(nb, pred3, act3, k3,
                                        ctxbase3, ctxstep3);
                        }
                    }
                    {
                        int px3[3];
                    for (ch = 0; ch < 3; ch++) {
                        int ctx = ctxbase3[ch] +
                                  (prev_sym != 0) * ctxstep3[ch];
                        uint32_t sym, slot, s, f, c;
                        int px;
                        /* One rANS step, inlined here (same
                         * arithmetic and checks as
                         * zvx_rans_decode_one): the call plus
                         * its null checks cost a measurable
                         * share of decode at ~83M symbols. */
                        uint32_t packed_fc;
                        slot = dec.x & (ZVX_RANS_PROB_SIZE - 1);
                        s = stab[(size_t)ctx *
                                     ZVX_RANS_PROB_SIZE +
                                 slot];
                        packed_fc = fc[((size_t)ctx << 10) + s];
                        f = packed_fc & 0x1fffu;
                        c = packed_fc >> 13;
                        if (f == 0) {
                            goto coded_fail;
                        }
                        sym = s;
                        prev_sym = sym;
                        dec.x = f * (dec.x >> ZVX_RANS_PROB_BITS) +
                                (slot - c);
                        while (dec.x < ZVX_RANS_L) {
                            if (dec.ptr >= dec.end) {
                                goto coded_fail;
                            }
                            dec.x = (dec.x << 8) | *dec.ptr++;
                        }
                        /* No dec.x >= 2^31 check (v0.17): the
                         * initial state is validated < 2^31,
                         * every table freq is <= 4096, so
                         * f*(x>>12)+(slot-c) < 2^31, and the
                         * renorm shift only runs while
                         * x < 2^23, keeping (x<<8)|byte < 2^31.
                         * The check could never fire. */
                        {
                            int unz = unzigzag(sym);
                            if (inter) {
                                px = pred3[ch] + unz;
                            } else {
                                int shift =
                                    mode_shift_get(&ms, k3[ch]);
                                /* Coded residual is r0 or
                                 * r0 - shift (see
                                 * mode_shift_clamps), so
                                 * px - pred is unz or
                                 * unz + shift. */
                                px = pred3[ch] + unz +
                                     (mode_shift_clamps(
                                          pred3[ch], shift, ycocg,
                                          ch)
                                          ? 0
                                          : shift);
                            }
                        }
                        if (ycocg) {
                            if (ch == 0) {
                                if (px < 0 || px > 255) {
                                    goto coded_fail;
                                }
                            } else if (px < -255 || px > 255) {
                                goto coded_fail;
                            }
                            px3[ch] = px;
                            if (trec != NULL)
                                trec[((size_t)ly * tw + lx) * 3 +
                                     ch] = (int16_t)px;
                        } else {
                            if (px < 0 || px > 255) {
                                goto coded_fail;
                            }
                            op[ch] = (uint8_t)px;
                        }
                        if (!inter)
                            mode_shift_update(&ms, k3[ch],
                                              px - pred3[ch]);
                    }
                    if (ycocg) {
                        int r, g, b;
                        ycocg_inverse_i(px3[0], px3[1], px3[2],
                                          &r, &g, &b);
                        op[0] = (uint8_t)r;
                        op[1] = (uint8_t)g;
                        op[2] = (uint8_t)b;
                    }
                    }
                }
            }
        }
        if (zvx_rans_decoder_finish(&dec) != 0)
            goto coded_fail;
        free(trec);
        free(stab);
        free(fc);
        job->result = 0;
        return;
    coded_fail:
        free(trec);
        free(stab);
        free(fc);
        return;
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
 * modes/mvs entries. Shared by the serial and threaded paths.
 * v0.15: decided by entropy-approx cost in both colour
 * domains (see block_cost_intra / block_cost_inter), not SAD.
 * tframe is the current frame in YCoCg, or NULL on allocation
 * failure, which falls back to the v8 SAD decision. */
static void mode_decide_block(const uint8_t *rgb, const uint8_t *ref,
                              const int16_t *tframe,
                              uint8_t *modes, int16_t *mvs,
                              uint32_t w, uint32_t h, uint32_t bw,
                              size_t blk)
{
    uint32_t bx = (uint32_t)(blk % bw);
    uint32_t by = (uint32_t)(blk / bw);
    uint32_t tx0 = (bx * BLOCK_SIZE / TILE_SIZE) * TILE_SIZE;
    uint32_t ty0 = (by * BLOCK_SIZE / TILE_SIZE) * TILE_SIZE;
    uint32_t tw = w - tx0 < TILE_SIZE ? w - tx0 : TILE_SIZE;
    uint32_t th = h - ty0 < TILE_SIZE ? h - ty0 : TILE_SIZE;
    int mx, my;

    modes[blk] = 0;
    mvs[blk * 2] = 0;
    mvs[blk * 2 + 1] = 0;

    if (tframe == NULL) {
        /* Allocation failure fallback: the v8 SAD decision. */
        uint32_t sad_inter = motion_search(rgb, ref, w, h, bx, by,
                                           &mx, &my);
        uint32_t sad_intra = block_sad_intra(rgb, w, h, bx, by,
                                             tx0, ty0, tw, th,
                                             sad_inter);
        if (sad_inter < sad_intra) {
            modes[blk] = 1;
            mvs[blk * 2] = (int16_t)mx;
            mvs[blk * 2 + 1] = (int16_t)my;
        }
        return;
    }

    /* Entropy decision (v0.15): intra cost first; a block that
     * already codes for almost nothing intra never pays for a
     * motion search. Otherwise search, then cost the inter
     * residual with an abort limit at the intra cost. */
    {
        uint32_t cost_intra = block_cost_intra(rgb, tframe, w, bx,
                                               by, tx0, ty0, tw,
                                               th);
        uint32_t cost_inter;
        if (cost_intra <= ENT_SKIP_COST)
            return;
        (void)motion_search(rgb, ref, w, h, bx, by, &mx, &my);
        cost_inter = block_cost_inter(
            rgb, tframe, ref, w, h, bx, by, mx, my,
            cost_intra > ENT_INTER_LAMBDA
                ? cost_intra - ENT_INTER_LAMBDA
                : 0);
        if (cost_inter + ENT_INTER_LAMBDA < cost_intra) {
            modes[blk] = 1;
            mvs[blk * 2] = (int16_t)mx;
            mvs[blk * 2 + 1] = (int16_t)my;
        }
    }
}

typedef struct {
    const uint8_t *rgb;
    const uint8_t *ref;
    const int16_t *tframe;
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
        mode_decide_block(a->rgb, a->ref, a->tframe, a->modes,
                          a->mvs, a->w, a->h, a->bw, i);
    return NULL;
}

/* Run the mode decision over all blocks, threaded when useful. */
static void mode_decision(const uint8_t *rgb, const uint8_t *ref,
                          const int16_t *tframe,
                          uint8_t *modes, int16_t *mvs,
                          uint32_t w, uint32_t h, uint32_t bw,
                          size_t nblocks)
{
    long max_threads = encode_thread_count();
    size_t t, i;

    if (nblocks <= 1 || max_threads <= 1) {
        for (i = 0; i < nblocks; i++)
            mode_decide_block(rgb, ref, tframe, modes, mvs, w, h,
                          bw, i);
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
                mode_decide_block(rgb, ref, tframe, modes, mvs, w, h,
                          bw, i);
            return;
        }
        for (i = 0; i < t; i++) {
            args[i].rgb = rgb;
            args[i].ref = ref;
            args[i].tframe = tframe;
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
                    mode_decide_block(rgb, ref, tframe, modes, mvs, w,
                                  h, bw, j);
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

    job->len = tile_encode(job->rgb, job->ref, job->modes,
                           job->mvs, job->w, job->h, job->tx0,
                           job->ty0, job->tw, job->th, job->scratch,
                           raw_len);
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

size_t zvx_codec10_encode_frame(const uint8_t *rgb, const uint8_t *ref,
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
    need = zvx_codec10_max_size(w, h);
    if (need == 0 || out_cap < need)
        return 0;

    predicted = (!keyframe && ref != NULL);
    bw = (w + BLOCK_SIZE - 1) / BLOCK_SIZE;
    bh = (h + BLOCK_SIZE - 1) / BLOCK_SIZE;
    nblocks = bw * bh;

    if (predicted) {
        int16_t *tframe = (int16_t *)malloc((size_t)w * h * 3 *
                                            sizeof(int16_t));
        modes = (uint8_t *)malloc(nblocks);
        mvs = (int16_t *)malloc(nblocks * 2 * sizeof(int16_t));
        if (modes == NULL || mvs == NULL) {
            free(tframe);
            free(modes);
            free(mvs);
            return 0;
        }
        if (tframe != NULL) {
            /* Whole frame in YCoCg for the entropy mode
             * decision (read-only, shared by mode threads).
             * On allocation failure tframe stays NULL and the
             * decision falls back to SAD. */
            size_t i, npix = (size_t)w * h;
            for (i = 0; i < npix; i++) {
                int y, co, cg;
                ycocg_forward_i(rgb[i * 3], rgb[i * 3 + 1],
                                rgb[i * 3 + 2], &y, &co, &cg);
                tframe[i * 3] = (int16_t)y;
                tframe[i * 3 + 1] = (int16_t)co;
                tframe[i * 3 + 2] = (int16_t)cg;
            }
        }
        mode_decision(rgb, ref, tframe, modes, mvs, w, h, bw,
                      nblocks);
        free(tframe);
    }

    write_u32le(out, w);
    write_u32le(out + 4, h);
    out[8] = predicted ? 0x01 : 0x00;
    pos = 9;

    if (predicted) {
        /* v9/v10 mode/MV section (see codec10.h): mode bits,
         * MV-same bits, then zigzag diff varints for inter
         * blocks whose MV differs from its predictor. */
        size_t blk, ninter = 0, mode_bytes, same_bytes;
        for (blk = 0; blk < nblocks; blk++)
            if (modes[blk] != 0)
                ninter++;
        mode_bytes = (nblocks + 7) / 8;
        same_bytes = (ninter + 7) / 8;
        if (pos + mode_bytes + same_bytes > out_cap)
            goto fail;
        memset(out + pos, 0, mode_bytes + same_bytes);
        {
            size_t inter_idx = 0;
            for (blk = 0; blk < nblocks; blk++) {
                if (modes[blk] == 0)
                    continue;
                out[pos + blk / 8] |=
                    (uint8_t)(1u << (blk % 8));
                {
                    uint32_t bx = (uint32_t)(blk % bw);
                    uint32_t by = (uint32_t)(blk / bw);
                    int pmx, pmy;
                    mv_predictor(modes, mvs, bw, bx, by, &pmx,
                                 &pmy);
                    if (mvs[blk * 2] == pmx &&
                        mvs[blk * 2 + 1] == pmy)
                        out[pos + mode_bytes + inter_idx / 8] |=
                            (uint8_t)(1u << (inter_idx % 8));
                }
                inter_idx++;
            }
        }
        pos += mode_bytes + same_bytes;
        {
            size_t inter_idx = 0;
            for (blk = 0; blk < nblocks; blk++) {
                uint32_t bx, by;
                int pmx, pmy, same;
                if (modes[blk] == 0)
                    continue;
                /* The same bit was written above; recompute
                 * the predictor to decide on the diff. */
                bx = (uint32_t)(blk % bw);
                by = (uint32_t)(blk / bw);
                mv_predictor(modes, mvs, bw, bx, by, &pmx, &pmy);
                same = (mvs[blk * 2] == pmx &&
                        mvs[blk * 2 + 1] == pmy);
                (void)inter_idx;
                inter_idx++;
                if (!same) {
                    if (write_uvarint(
                            out, out_cap, &pos,
                            zigzag(mvs[blk * 2] - pmx)) != 0 ||
                        write_uvarint(
                            out, out_cap, &pos,
                            zigzag(mvs[blk * 2 + 1] - pmy)) != 0)
                        goto fail;
                }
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
                    tlen = tile_encode(rgb, ref, modes, mvs,
                                       w, h, tx0, ty0, tw, th,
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

int zvx_codec10_decode_frame(const uint8_t *data, size_t len,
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
        /* v9/v10 mode/MV section (see codec10.h): mode bits,
         * MV-same bits, zigzag diff varints. */
        size_t blk, ninter = 0, mode_bytes, same_bytes;
        const uint8_t *mode_bits, *same_bits;
        size_t inter_idx = 0;
        modes = (uint8_t *)malloc(nblocks);
        mvs = (int16_t *)malloc(nblocks * 2 * sizeof(int16_t));
        if (modes == NULL || mvs == NULL)
            goto done;
        mode_bytes = (nblocks + 7) / 8;
        if (pos + mode_bytes > len)
            goto done;
        mode_bits = data + pos;
        pos += mode_bytes;
        for (blk = 0; blk < nblocks; blk++) {
            modes[blk] =
                (uint8_t)((mode_bits[blk / 8] >> (blk % 8)) & 1u);
            mvs[blk * 2] = 0;
            mvs[blk * 2 + 1] = 0;
            if (modes[blk] != 0)
                ninter++;
        }
        same_bytes = (ninter + 7) / 8;
        if (pos + same_bytes > len)
            goto done;
        same_bits = data + pos;
        pos += same_bytes;
        for (blk = 0; blk < nblocks; blk++) {
            uint32_t bx, by;
            int pmx, pmy, same;
            if (modes[blk] == 0)
                continue;
            same = (same_bits[inter_idx / 8] >>
                    (inter_idx % 8)) &
                   1u;
            inter_idx++;
            bx = (uint32_t)(blk % bw);
            by = (uint32_t)(blk / bw);
            mv_predictor(modes, mvs, bw, bx, by, &pmx, &pmy);
            if (same) {
                mvs[blk * 2] = (int16_t)pmx;
                mvs[blk * 2 + 1] = (int16_t)pmy;
            } else {
                uint32_t zx, zy;
                if (read_uvarint(data, len, &pos, &zx) != 0 ||
                    read_uvarint(data, len, &pos, &zy) != 0)
                    goto done;
                /* Legal MV and predictor are both in
                 * [-65, 65], so a legal delta is in
                 * [-130, 130] (zigzag <= 260). Reject larger
                 * varints first: pmx + unzigzag(zx) would
                 * overflow int on corrupt input, and the
                 * int16 cast would wrap huge deltas into
                 * the legal range. */
                if (zx > 260 || zy > 260)
                    goto done;
                mvs[blk * 2] = (int16_t)(pmx + unzigzag(zx));
                mvs[blk * 2 + 1] = (int16_t)(pmy + unzigzag(zy));
            }
            if (mvs[blk * 2] < -65 || mvs[blk * 2] > 65 ||
                mvs[blk * 2 + 1] < -65 || mvs[blk * 2 + 1] > 65)
                goto done;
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
