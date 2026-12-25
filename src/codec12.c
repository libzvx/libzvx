/* codec12.c - v12 frame codec (ZVX v0.19, speed work in
 * v0.20-v0.22): the v11 codec
 * (frame-pooled rANS frequency tables, per-frame
 * 60/234-context scheme choice, per-tile choice among RGB /
 * YCoCg-R / Gdiff / Rdiff, MED intra prediction, mode-shift
 * bias, entropy mode decision, bit-packed mode/MV section)
 * with ONLY the tile entropy stream changed: interleaved
 * 4-state rANS (symbol i uses lane i & 3, 16-byte state
 * header, one shared renorm byte stream) so the decoder's
 * four state chains can overlap. The exact frame format is
 * documented in codec12.h; the v11 encoder decisions and
 * their measurements are recorded there and in
 * hidden_files/proto-v018. codec11.c is untouched and kept
 * for decoding v11 (v0.18) files.
 *
 * Structure: mode decision (as v10, with the exact reorder
 * from hidden_files/v018-speed), then two tile phases.
 * Phase A (parallel per tile): sampled transform gate,
 * residual generation and 234-context histogramming for the
 * winning transform; the packed symbols and histogram are
 * kept. Pooling (serial): histograms merge per transform,
 * the 60-context counts derive by summation, both schemes
 * are exact-costed and the winner's pooled frequencies are
 * normalized. Phase B (parallel per tile): raw-fallback
 * decision against the tile's quantized cross-entropy under
 * the pooled frequencies, then rANS encode (or raw copy).
 * Assembly writes header, mode/MV section, pooled tables
 * (only transforms with a coded tile) and tiles in raster
 * order, so the output is byte-identical for any thread
 * count.
 *
 * Speed tricks from hidden_files/v018-speed, carried over
 * from codec11: branchless
 * MED/branch/sign in the intra predictors, the mode-shift
 * steady-state fast path, and the exact mode-decide reorder
 * (YCoCg intra cost first; RGB intra cost only when inter
 * beats it). The reorder additionally preserves the v10
 * ENT_SKIP_COST rule and the strict inter-wins comparison
 * exactly, which the prototype only held on the bench clips.
 */
#include "codec12.h"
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

#if defined(__GNUC__) || defined(__clang__)
#define ZVX_ALWAYS_INLINE inline __attribute__((always_inline))
#define ZVX_ALIGNED64 __attribute__((aligned(64)))
#else
#define ZVX_ALWAYS_INLINE inline
#define ZVX_ALIGNED64
#endif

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

/* Context schemes (see codec12.h for the exact layouts).
 * prev is whether the previous coded symbol in tile raster
 * order (channels interleaved) was nonzero, 0 at the tile
 * start; a zigzag symbol is 0 exactly when the coded
 * residual was 0. Scheme 0 is the v10 60-context model;
 * scheme 1 is the 234-context model. The encoder always
 * histograms 234 contexts and derives the 60 counts by
 * summation through ctx234_to_60. */
#define ZVX_NCTX60 60
#define ZVX_NCTX234 234

/* Colour transforms (tile_flags bits 1..2). */
enum { DOM_RGB = 0, DOM_YCOCG = 1, DOM_GDIFF = 2, DOM_RDIFF = 3 };
#define ZVX_NDOM 4

/* Zigzag symbol counts: 511 in RGB (residuals -255..255),
 * 1021 in the other transforms (channel 0 residuals
 * -255..255, channels 1..2 -510..510). */
#define ZVX_SYMS_RGB 511
#define ZVX_SYMS_YCOCG 1021

static int dom_nsyms(int dom)
{
    return dom == DOM_RGB ? ZVX_SYMS_RGB : ZVX_SYMS_YCOCG;
}

/* Forward declaration: defined below in the motion compensation
 * section; the tile helpers need it for the MC plane. */
static inline void mc_pixel(const uint8_t *ref, uint32_t w, uint32_t h,
                     int x, int y, int mx, int my, int rgb[3]);
/* Defined with the MC plane cache below. */
static inline void ycocg_forward_i(int r, int g, int b,
                                   int *y, int *co, int *cg);
static inline void ycocg_inverse_i(int y, int co, int cg,
                                   int *r, int *g, int *b);

/* Forward colour transform of one RGB pixel (definitions in
 * codec12.h). Channel 0 lands in 0..255 and channels 1..2 in
 * -255..255 for every non-RGB transform, so residuals fit
 * the 1021-symbol alphabet; RGB residuals fit 511. The
 * transform of (0,0,0) is (0,0,0) for all four, which is
 * what makes the missing-neighbour gating domain-neutral. */
static inline void dom_forward(int dom, int r, int g, int b,
                               int out[3])
{
    switch (dom) {
    case DOM_YCOCG:
        ycocg_forward_i(r, g, b, &out[0], &out[1], &out[2]);
        break;
    case DOM_GDIFF: /* G, R-G, B-G */
        out[0] = g;
        out[1] = r - g;
        out[2] = b - g;
        break;
    case DOM_RDIFF: /* R, G-R, B-R */
        out[0] = r;
        out[1] = g - r;
        out[2] = b - r;
        break;
    default: /* DOM_RGB */
        out[0] = r;
        out[1] = g;
        out[2] = b;
        break;
    }
}

/* Inverse colour transform. The caller range-checks the
 * result: channel values inside their ranges can still
 * invert outside 0..255 on corrupt input. */
static inline void dom_inverse(int dom, const int v[3], int rgb[3])
{
    switch (dom) {
    case DOM_YCOCG:
        ycocg_inverse_i(v[0], v[1], v[2], &rgb[0], &rgb[1],
                        &rgb[2]);
        break;
    case DOM_GDIFF:
        rgb[0] = v[1] + v[0];
        rgb[1] = v[0];
        rgb[2] = v[2] + v[0];
        break;
    case DOM_RDIFF:
        rgb[0] = v[0];
        rgb[1] = v[1] + v[0];
        rgb[2] = v[2] + v[0];
        break;
    default:
        rgb[0] = v[0];
        rgb[1] = v[1];
        rgb[2] = v[2];
        break;
    }
}

/* Activity (dh + dv over the seven neighbours W, N, NW, NE,
 * WW, NN, NNE) is computed inline at the inter call sites
 * (v0.22) from the MC-plane neighbours directly. */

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
    /* Branchless clamp form (v0.21), as in intra_pred3:
     * MED is clamp(a + b - c, min(a, b), max(a, b)) exactly
     * -- c >= max gives a + b - c <= min, c <= min gives
     * a + b - c >= max, and between them a + b - c is
     * strictly inside. Same value on every reachable input
     * (callers pass channel values in [-255, 255], so
     * a + b - c cannot overflow). */
    int mn = a < b ? a : b;
    int mx = a > b ? a : b;
    int t = a + b - c;
    return t < mn ? mn : (t > mx ? mx : t);
}

/* Activity band -> context. */
static int gap_ctx(int act)
{
    return (act > 8) + (act > 32) + (act > 128);
}

/* Build the 234 -> 60 context map by enumerating the context
 * components (exact layouts in codec12.h; the 60 scheme is
 * intra band < 2: ((band*3+ch)*2+prev)*3+branch, band >= 2:
 * 36+((band-2)*3+ch)*2+prev, inter:
 * 48+((act>32)*3+ch)*2+prev). Intra band < 3 splits by branch,
 * sign(N - NW) and gradient > 7 in the 234 scheme; dropping
 * the sign/gradient split (and the branch at band 2) gives
 * the 60 context. Band 3 and inter are the same split in
 * both schemes at different bases. */
static void build_ctx234_to_60(uint8_t map[ZVX_NCTX234])
{
    int band, ch, prev2, branch, sign, grad, acthi;
    for (band = 0; band < 3; band++)
        for (ch = 0; ch < 3; ch++)
            for (prev2 = 0; prev2 < 2; prev2++)
                for (branch = 0; branch < 3; branch++)
                    for (sign = 0; sign < 2; sign++)
                        for (grad = 0; grad < 2; grad++) {
                            int c234 =
                                ((((band * 3 + ch) * 2 + prev2) *
                                      3 +
                                  branch) *
                                     2 +
                                 sign) *
                                    2 +
                                grad;
                            map[c234] = (uint8_t)(
                                band < 2
                                    ? ((band * 3 + ch) * 2 + prev2) *
                                              3 +
                                          branch
                                    : 36 + (ch * 2 + prev2));
                        }
    for (ch = 0; ch < 3; ch++)
        for (prev2 = 0; prev2 < 2; prev2++)
            map[216 + ch * 2 + prev2] =
                (uint8_t)(42 + ch * 2 + prev2);
    for (acthi = 0; acthi < 2; acthi++)
        for (ch = 0; ch < 3; ch++)
            for (prev2 = 0; prev2 < 2; prev2++)
                map[222 + ((acthi * 3 + ch) * 2 + prev2)] =
                    (uint8_t)(48 + ((acthi * 3 + ch) * 2 + prev2));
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
        /* Steady-state fast path (v018-speed prototype):
         * incrementing the count that already determines
         * the shift cannot change it -- r == 0 with shift 0
         * (both strict-> conditions only get harder), r ==
         * +1 with shift +1, r == -1 with shift -1. */
        if (st->shift[k] == r) {
            c[r + 1]++;
            return;
        }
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
 * range (0..255 for RGB and channel 0 of the other
 * transforms, -255..255 for their channels 1..2). When it
 * clamps, the shifted prediction equals pred itself
 * (pred == 255 with shift +1, or pred == lo with shift -1),
 * so the coded residual is the unshifted residual r0; when it
 * does not, the coded residual is r0 - shift. The call sites
 * use that algebra instead of materialising the shifted
 * prediction (v0.17); values are identical. */
static inline int mode_shift_clamps(int pred, int shift, int dom,
                                    int ch)
{
    int lo = (dom != DOM_RGB && ch > 0) ? -255 : 0;
    return (shift > 0 && pred >= 255) || (shift < 0 && pred <= lo);
}

/* Same test with the channel's lo bound precomputed by the
 * caller (v0.22: lo depends only on dom/ch, both fixed per
 * tile/channel, so the hot loops hoist it into lo3[3]). */
static inline int mode_shift_clamps_lo(int pred, int shift, int lo)
{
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
 * int16 transformed buffer (stride tw). Same gating, same neighbour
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

/* Fused per-channel intra prediction data: MED prediction,
 * MED branch (0 when NW >= max(W, N), prediction min(W, N);
 * 1 when NW <= min(W, N), prediction max(W, N); 2 otherwise,
 * prediction W + N - NW), activity (dh + dv), mode-shift
 * sign, and the context index split as base + prev2 * step
 * for the frame's context scheme (0 = 60, 1 = 234; see
 * codec12.h). Branchless MED/branch/sign (v018-speed
 * prototype): MED is clamp(W + N - NW, min, max) exactly,
 * branch = (NW < max) * (1 + (NW > min)), and the
 * mode-shift sign (NE > N ? 0 : NE < N ? 1 : 2) is
 * (NE < N) | ((NE == N) << 1). The 234 scheme additionally
 * reads sign(N - NW) and max(|NE-N|, |N-NW|, |NW-W|) > 7.
 * The scheme branch is per channel but perfectly predicted
 * within a frame. */
static inline void intra_pred3(const int nb[7][3], int scheme,
                               int pred3[3],
                               int k3[3], int ctxbase3[3],
                               int ctxstep3[3])
{
    int ch;
    for (ch = 0; ch < 3; ch++) {
        int a = nb[0][ch], b = nb[1][ch], c = nb[2][ch];
        int mn = a < b ? a : b;
        int mx = a > b ? a : b;
        int t = a + b - c;
        int act, band, branch, sign;
        /* Context base formulas are the nested ones expanded
         * (v0.22): ((((band*3+ch)*2)*3+branch)*2+sign)*2+grad
         * is band*72+ch*24+branch*4+sign*2+grad, and
         * ((band*3+ch)*2)*3+branch is band*18+ch*6+branch.
         * (Storing the three activity differences for reuse
         * in the gradient term was measured and rejected:
         * register pressure in the decode loop cost more on
         * footage than the recomputation.) */
        pred3[ch] = t < mn ? mn : (t > mx ? mx : t);
        branch = (c < mx) * (1 + (c > mn));
        act = abs(a - nb[4][ch]) + abs(b - c) +
              abs(b - nb[3][ch]) + abs(a - c) +
              abs(b - nb[5][ch]) + abs(nb[3][ch] - nb[6][ch]);
        sign = (nb[3][ch] < b) | ((nb[3][ch] == b) << 1);
        k3[ch] = branch * 9 + sign * 3 + ch;
        band = gap_ctx(act);
        if (scheme == 0) {
            if (band < 2) {
                ctxbase3[ch] = band * 18 + ch * 6 + branch;
                ctxstep3[ch] = 3;
            } else {
                ctxbase3[ch] = 36 + ((band - 2) * 3 + ch) * 2;
                ctxstep3[ch] = 1;
            }
        } else if (band < 3) {
            int d1 = nb[3][ch] - b, d2 = b - c, d3 = c - a;
            int m = abs(d1);
            if (abs(d2) > m)
                m = abs(d2);
            if (abs(d3) > m)
                m = abs(d3);
            ctxbase3[ch] = band * 72 + ch * 24 + branch * 4 +
                           (d2 < 0) * 2 + (m > 7);
            ctxstep3[ch] = 12;
        } else {
            ctxbase3[ch] = 216 + ch * 2;
            ctxstep3[ch] = 1;
        }
    }
}

/* Interior intra prediction (v0.17; v0.22 expanded context
 * formulas as in intra_pred3 above): when lx >= 2, ly >= 2
 * and lx + 1 < tw every neighbour exists inside the tile, so
 * the gating switch in intra_neighbors3 is dead and the seven
 * triples sit at fixed offsets from the pixel pointer (stride
 * = elements per row). Reading them straight into the
 * prediction computation avoids materialising nb[7][3] on the
 * stack per pixel. Same values as intra_pred3 on the gathered
 * neighbours. */
#define INTRA_PRED3_DIRECT(TYPE, NAME)                             \
    static inline void NAME(const TYPE *p, size_t stride,          \
                            int scheme, int pred3[3],              \
                            int k3[3],                             \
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
            int t = a + b - c;                                     \
            int act, band, branch, sign;                           \
            pred3[ch] = t < mn ? mn : (t > mx ? mx : t);           \
            branch = (c < mx) * (1 + (c > mn));                    \
            act = abs(a - wwp[ch]) + abs(b - c) +                  \
                  abs(b - nep[ch]) + abs(a - c) +                  \
                  abs(b - nnp[ch]) + abs(nep[ch] - nnep[ch]);      \
            sign = (nep[ch] < b) | ((nep[ch] == b) << 1);          \
            k3[ch] = branch * 9 + sign * 3 + ch;                   \
            band = gap_ctx(act);                                   \
            if (scheme == 0) {                                     \
                if (band < 2) {                                    \
                    ctxbase3[ch] = band * 18 + ch * 6 + branch;    \
                    ctxstep3[ch] = 3;                              \
                } else {                                           \
                    ctxbase3[ch] =                                 \
                        36 + ((band - 2) * 3 + ch) * 2;            \
                    ctxstep3[ch] = 1;                              \
                }                                                  \
            } else if (band < 3) {                                 \
                int d1 = nep[ch] - b, d2 = b - c, d3 = c - a;      \
                int m = abs(d1);                                   \
                if (abs(d2) > m)                                   \
                    m = abs(d2);                                   \
                if (abs(d3) > m)                                   \
                    m = abs(d3);                                   \
                ctxbase3[ch] = band * 72 + ch * 24 +               \
                               branch * 4 + (d2 < 0) * 2 +         \
                               (m > 7);                            \
                ctxstep3[ch] = 12;                                 \
            } else {                                               \
                ctxbase3[ch] = 216 + ch * 2;                       \
                ctxstep3[ch] = 1;                                  \
            }                                                      \
        }                                                          \
    }

INTRA_PRED3_DIRECT(uint8_t, intra_pred3_u8)
INTRA_PRED3_DIRECT(int16_t, intra_pred3_i16)

#undef INTRA_PRED3_DIRECT

static uint32_t zigzag(int r)
{
    /* 0, -1, 1, -2, 2, ... -> 0, 1, 2, 3, 4, ... Branchless
     * form (v0.22): (r << 1) ^ (r >> 31) computed on the
     * unsigned bit pattern, exact for every r this codec
     * passes (|r| <= 510 residuals, small MV diffs). */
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
 * identical inlined copies (ycocg_forward_i /
 * ycocg_inverse_i) are defined below. */

/* Transform one tile of the current frame into a tile-local
 * int16 buffer in transform dom (stride tw). Only called
 * for dom != DOM_RGB; RGB residuals read the frame directly.
 * Templated on dom (v0.23) so dom_forward's switch folds and
 * the pointers advance; same values per pixel. */
#define TRANSFORM_TILE_DOM(NAME, DOM)                              \
    static void NAME(const uint8_t *rgb, uint32_t w,               \
                     uint32_t tx0, uint32_t ty0,                   \
                     uint32_t tw, uint32_t th, int16_t *out)       \
    {                                                              \
        uint32_t ly, lx;                                           \
        int16_t *op = out;                                         \
        for (ly = 0; ly < th; ly++) {                              \
            const uint8_t *cp =                                    \
                rgb + ((size_t)(ty0 + ly) * w + tx0) * 3;          \
            for (lx = 0; lx < tw; lx++) {                          \
                int v[3];                                          \
                dom_forward(DOM, cp[0], cp[1], cp[2], v);          \
                op[0] = (int16_t)v[0];                             \
                op[1] = (int16_t)v[1];                             \
                op[2] = (int16_t)v[2];                             \
                cp += 3;                                           \
                op += 3;                                           \
            }                                                      \
        }                                                          \
    }

TRANSFORM_TILE_DOM(transform_tile_ycocg, DOM_YCOCG)
TRANSFORM_TILE_DOM(transform_tile_gdiff, DOM_GDIFF)
TRANSFORM_TILE_DOM(transform_tile_rdiff, DOM_RDIFF)

#undef TRANSFORM_TILE_DOM

static void transform_tile_dom(const uint8_t *rgb, uint32_t w,
                               uint32_t tx0, uint32_t ty0,
                               uint32_t tw, uint32_t th, int dom,
                               int16_t *out)
{
    if (dom == DOM_YCOCG)
        transform_tile_ycocg(rgb, w, tx0, ty0, tw, th, out);
    else if (dom == DOM_GDIFF)
        transform_tile_gdiff(rgb, w, tx0, ty0, tw, th, out);
    else if (dom == DOM_RDIFF)
        transform_tile_rdiff(rgb, w, tx0, ty0, tw, th, out);
    /* DOM_RGB never reaches here (caller skips the transform);
     * anything else is a no-op rather than a silent Rdiff. */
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

/* floor(log2(v + 1)) via clz (v0.20; callers pass table
 * gaps/frequencies, always far from UINT32_MAX, but keep the
 * old wrap-to-zero behaviour exact rather than clz(0)). */
static inline int eg_lz(uint32_t v)
{
    uint32_t code = v + 1;
    if (code == 0)
        return 0;
#if defined(__GNUC__) || defined(__clang__)
    return 31 - __builtin_clz(code);
#else
    {
        int lz = 0;
        while (code >>= 1)
            lz++;
        return lz;
    }
#endif
}

static int eg_bits(uint32_t v)
{
    return 2 * eg_lz(v) + 1;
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

/* table_coded_len over a present-symbol list (increasing
 * symbol order, freq[s] != 0 for each): same value, no scan
 * over absent symbols (v0.20). */
static size_t table_coded_len_present(const uint16_t *freq,
                                      const uint16_t *present,
                                      int npresent)
{
    size_t bits = 0;
    int prev = -1, j;
    for (j = 0; j < npresent; j++) {
        int s = present[j];
        bits += (size_t)eg_bits((uint32_t)(s - prev - 1)) +
                (size_t)eg_bits((uint32_t)freq[s] - 1u);
        prev = s;
    }
    return uvarint_len((uint32_t)npresent) + (bits + 7) / 8;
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
    int lz = eg_lz(v);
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
 * (a real position is always > 0 here: the frame header
 * alone is 9 bytes). */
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

size_t zvx_codec12_max_size(uint32_t w, uint32_t h)
{
    uint64_t blocks, tiles, total;

    if (!dims_valid(w, h))
        return 0;
    blocks = (uint64_t)((w + BLOCK_SIZE - 1) / BLOCK_SIZE) *
             ((h + BLOCK_SIZE - 1) / BLOCK_SIZE);
    tiles = (uint64_t)tile_cols(w) * tile_rows(h);
    /* 9 header + 1 mask + mode/MV allowance + pooled tables
     * + tiles. One pooled table holds at most 1021 entries;
     * each entry costs at most 44 Exp-Golomb bits (gap <=
     * 1020 is 19 bits, freq - 1 <= 4095 is 25 bits) plus a
     * 2-byte count varint, so a context table is at most
     * 2 + ceil(1021 * 44 / 8) = 5618 bytes and the pooled
     * section at most 4 * 234 * 5618 bytes. A tile never
     * exceeds its raw fallback (9 + tw*th*3) plus the
     * 4-byte length prefix; the extra 12 bytes per tile
     * cover the 16-byte (was 4-byte) rANS state header
     * conservatively. */
    total = 10 + blocks * 5 +
            (uint64_t)ZVX_NDOM * ZVX_NCTX234 * 5618 +
            tiles * (4 + 9 + 12) + (uint64_t)w * h * 3;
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
 * px -2..16, py -2..15, per channel, in the tile's transform
 * domain. Tiles are at most TILE_SIZE wide, so at most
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
                                   int dom)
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
                if (dom != DOM_RGB) {
                    int v[3];
                    dom_forward(dom, t[0], t[1], t[2], v);
                    t[0] = v[0];
                    t[1] = v[1];
                    t[2] = v[2];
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
            if (dom != DOM_RGB) {
                int v[3];
                dom_forward(dom, t[0], t[1], t[2], v);
                t[0] = v[0];
                t[1] = v[1];
                t[2] = v[2];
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
    /* The two 16-bit lane sums sit in epi32 lanes 0 and 2
     * (v0.22): one shuffle+add+movd replaces two
     * extract_epi16. Same integer total. */
    s = _mm_add_epi32(s, _mm_shuffle_epi32(s, _MM_SHUFFLE(0, 0, 0, 2)));
    return (uint32_t)_mm_cvtsi128_si32(s);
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
/* always_inline (v0.23): 4.04M calls on footage encode, one
 * caller (motion_search); inlining removes call/argument
 * setup per candidate. Same arithmetic and abort points. */
static ZVX_ALWAYS_INLINE uint32_t block_sad(const uint8_t *cur, const uint8_t *ref,
                          uint32_t w, uint32_t h,
                          uint32_t x0, uint32_t x1,
                          uint32_t y0, uint32_t y1, int dx, int dy,
                          uint32_t limit)
{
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
            const uint8_t *cp = cur + ((size_t)y0 * w + x0) * 3;
            const uint8_t *rp =
                ref + ((size_t)((int)y0 + dy) * w +
                       (uint32_t)((int)x0 + dx)) * 3;
            for (y = y0; y < y1; y++) {
                sad += sad48(cp, rp);
                cp += (size_t)w * 3;
                rp += (size_t)w * 3;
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
static ZVX_ALWAYS_INLINE uint32_t block_sad_hp(const uint8_t *cur, const uint8_t *ref,
                             uint32_t w, uint32_t h,
                             uint32_t x0, uint32_t x1,
                             uint32_t y0, uint32_t y1, int mx, int my,
                             uint32_t limit)
{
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
        if (x1 - x0 == BLOCK_SIZE) {
            /* _mm_avg_epu8 is exactly (a + b + 1) / 2; the
             * diagonal case widens to 16 bits so
             * (a+b+c+d+2)/4 keeps its exact rounding, as in
             * block_sad_hp (v0.24: fill_mc_row previously
             * fell back to the scalar loop for fx && fy). */
            int j;
            for (j = 0; j < 3; j++) {
                __m128i a = _mm_loadu_si128(
                    (const __m128i *)(r0 + 16 * j));
                if (fx && fy) {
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
                    a = _mm_packus_epi16(
                        _mm_srli_epi16(_mm_add_epi16(lo, two), 2),
                        _mm_srli_epi16(_mm_add_epi16(hi, two), 2));
                } else if (fx)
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
static ZVX_ALWAYS_INLINE uint32_t motion_search(const uint8_t *cur, const uint8_t *ref,
                              uint32_t w, uint32_t h,
                              uint32_t bx, uint32_t by,
                              int *out_mx, int *out_my)
{
    int dx = 0, dy = 0, step = MV_RANGE / 2;
    /* Block geometry computed once for all candidates (v0.22);
     * identical values to the per-call computation it replaces. */
    uint32_t x0 = bx * BLOCK_SIZE, y0 = by * BLOCK_SIZE;
    uint32_t x1 = x0 + BLOCK_SIZE < w ? x0 + BLOCK_SIZE : w;
    uint32_t y1 = y0 + BLOCK_SIZE < h ? y0 + BLOCK_SIZE : h;
    uint32_t best = block_sad(cur, ref, w, h, x0, x1, y0, y1,
                              0, 0, UINT32_MAX);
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

    /* Zero SAD cannot be beaten (winning needs s < best),
     * so once best hits 0 the remaining candidates and the
     * half-pel refinement cannot change the vector or the
     * returned minimum (v0.21). Clean-background blocks hit
     * this at the (0,0) candidate. */
    while (step >= 1 && best != 0) {
        int improved = 0;
        for (i = 0; i < 8 && best != 0; i++) {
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
            s = block_sad(cur, ref, w, h, x0, x1, y0, y1, ndx, ndy,
                          best);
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
    for (i = 0; i < 8 && best != 0; i++) {
        int mx = dx * 2 + nb[i][0];
        int my = dy * 2 + nb[i][1];
        uint32_t s;
        if (mx < -(MV_RANGE * 2 + 1) || mx > MV_RANGE * 2 + 1 ||
            my < -(MV_RANGE * 2 + 1) || my > MV_RANGE * 2 + 1)
            continue;
        s = block_sad_hp(cur, ref, w, h, x0, x1, y0, y1, mx, my,
                         best);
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

/* Compute the residual symbols of one tile in transform
 * dom, plus each symbol's 234-scheme context, packed as
 * sym | ctx << 16. packed must hold tw*th*3 entries.
 * modes/mvs cover the whole frame; ref is NULL for keyframes
 * (all intra). Intra pixels use the MED predictor on the
 * transformed neighbours (tcur is the tile's transformed
 * buffer for dom != DOM_RGB, NULL for RGB) with the
 * mode-shift bias; neighbours stop at tile edges. Inter
 * pixels predict from the motion-compensated plane: motion
 * compensation in RGB, then the tile's transform (the v10
 * predictor definition, generalised from YCoCg-R to all
 * four transforms). Contexts are always the 234 scheme
 * here; the 60 counts derive by summation and, when the
 * frame picks 60, the phase-B rANS encode maps the packed
 * contexts through the 234 -> 60 map.
 * prev_nz (previous coded symbol nonzero in tile raster order,
 * reset per tile) feeds both schemes' prev split.
 * When counts is non-NULL (v0.21, single-candidate tiles)
 * the 234-context histogram is accumulated here, at emit
 * time, instead of in a second pass over the packed stream
 * in tile_phase_a: the increments are the same ones, in the
 * same order, into the same caller-zeroed table -- only the
 * re-read of the packed symbols (4 bytes per symbol) and
 * the extra loop are gone. */
/* Templated on (dom == DOM_RGB) and (counts != NULL) (v0.22)
 * so the per-pixel dom/counts branches fold away; the four
 * instantiations run identical arithmetic in identical order
 * -- only branch removal and the pointer/run tracking below
 * differ from the v0.21 loop:
 *  - cur/packed pointers advance instead of recomputing
 *    ((ly*tw+lx)*3 / idx) per pixel;
 *  - the block run end is tracked (next block boundary in lx)
 *    instead of dividing x by BLOCK_SIZE per pixel;
 *  - the inter MC-plane channel pointers advance with lx
 *    instead of recomputing (ch*H+lby+2)*W+lbx+2 per channel;
 *  - mode-shift lo bounds are hoisted into lo3[3].
 * Entry aligned(64) (v0.23): the loop is layout-sensitive,
 * as decode was in v0.21.
 * Symbol order, contexts, prev_nz and mode-shift updates are
 * unchanged, so the packed stream and histogram are identical. */
#define TILE_RESIDUALS_IMPL(NAME, IS_RGB, WITH_COUNTS, MODE)                 \
    static void ZVX_ALIGNED64 NAME(const uint8_t *rgb, const uint8_t *ref,           \
                     const int16_t *tcur, int dom,                     \
                     const uint8_t *modes, const int16_t *mvs,         \
                     uint32_t w, uint32_t h,                           \
                     uint32_t tx0, uint32_t ty0,                       \
                     uint32_t tw, uint32_t th,                         \
                     uint32_t *packed, uint32_t *counts)               \
    {                                                                  \
        uint32_t bw = (w + BLOCK_SIZE - 1) / BLOCK_SIZE;               \
        uint32_t lx, ly;                                               \
        uint32_t *pp = packed;                                         \
        int ch;                                                        \
        int prev_nz = 0; /* previous symbol != 0 (v0.23) */            \
        int lo3[3];                                                    \
        mode_shift_state ms;                                           \
        mc_row_cache mc_cache;                                         \
        (void)dom;                                                     \
        if (!WITH_COUNTS)                                              \
            (void)counts;                                              \
        lo3[0] = 0;                                                    \
        lo3[1] = lo3[2] = IS_RGB ? 0 : -255;                           \
        if (MODE != 2)                                                 \
            memset(&ms, 0, sizeof(ms));                                \
        if (MODE != 1)                                                 \
            mc_row_cache_init(&mc_cache);                              \
        for (ly = 0; ly < th; ly++) {                                  \
            uint32_t y = ty0 + ly;                                     \
            uint32_t by = y / BLOCK_SIZE;                              \
            size_t blk_row = (size_t)by * bw;                          \
            int lby = (int)(y - by * BLOCK_SIZE);                      \
            int row_interior = ly >= 2;                                \
            uint32_t bx = tx0 / BLOCK_SIZE;                            \
            uint32_t run_end = (bx + 1) * BLOCK_SIZE - tx0;            \
            int inter = MODE == 2;                                     \
            const int16_t *pl = NULL;                                  \
            const int16_t *pc0 = NULL;                                 \
            const uint8_t *cp =                                        \
                rgb + ((size_t)y * w + tx0) * 3;                       \
            const int16_t *tp =                                        \
                IS_RGB ? NULL : tcur + (size_t)ly * tw * 3;            \
            if (run_end > tw)                                          \
                run_end = tw;                                          \
            for (lx = 0; lx < tw; lx++) {                              \
                uint32_t x = tx0 + lx;                                 \
                int cur3[3];                                           \
                if (MODE != 1 && (lx == 0 || lx >= run_end)) {         \
                    size_t blk;                                        \
                    if (lx != 0) {                                     \
                        bx++;                                          \
                        run_end = (bx + 1) * BLOCK_SIZE - tx0;         \
                        if (run_end > tw)                              \
                            run_end = tw;                              \
                    }                                                  \
                    blk = blk_row + bx;                                \
                    inter = MODE == 2 ||                               \
                            (ref != NULL && modes != NULL &&           \
                             modes[blk] != 0);                         \
                    pl = inter ? mc_row_plane(                         \
                                     &mc_cache, ref, w, h, bx,         \
                                     by, bx - tx0 / BLOCK_SIZE,        \
                                     mvs[blk * 2],                     \
                                     mvs[blk * 2 + 1], dom)            \
                               : NULL;                                 \
                    if (inter)                                         \
                        pc0 = pl + (lby + 2) * MC_PLANE_W +            \
                              (int)(x - bx * BLOCK_SIZE) + 2;          \
                }                                                      \
                if (IS_RGB) {                                          \
                    cur3[0] = cp[0];                                   \
                    cur3[1] = cp[1];                                   \
                    cur3[2] = cp[2];                                   \
                } else {                                               \
                    cur3[0] = tp[0];                                   \
                    cur3[1] = tp[1];                                   \
                    cur3[2] = tp[2];                                   \
                }                                                      \
                if (inter) {                                           \
                    for (ch = 0; ch < 3; ch++) {                       \
                        const int16_t *pc =                            \
                            pc0 + ch * (MC_PLANE_H * MC_PLANE_W);      \
                        int nb0 = pc[-1], nb1 = pc[-MC_PLANE_W];       \
                        int nb2 = pc[-MC_PLANE_W - 1];                 \
                        int nb3 = pc[-MC_PLANE_W + 1];                 \
                        int nb4 = pc[-2];                              \
                        int nb5 = pc[-2 * MC_PLANE_W];                 \
                        int nb6 = pc[-2 * MC_PLANE_W + 1];             \
                        int act = abs(nb0 - nb4) +                     \
                                  abs(nb1 - nb2) +                     \
                                  abs(nb1 - nb3) +                     \
                                  abs(nb0 - nb2) +                     \
                                  abs(nb1 - nb5) +                     \
                                  abs(nb3 - nb6);                      \
                        int r = cur3[ch] - pc[0];                      \
                        uint32_t sym = zigzag(r);                      \
                        uint32_t ctx =                                 \
                            222 +                                      \
                            (((act > 32) * 3 + ch) * 2 +               \
                             prev_nz);                         \
                        *pp++ = sym | (ctx << 16);                     \
                        if (WITH_COUNTS)                               \
                            counts[(ctx << 10) | sym]++;               \
                        prev_nz = sym != 0;                                \
                    }                                                  \
                    pc0++;                                             \
                } else {                                               \
                    int pred3[3], k3[3];                               \
                    int ctxbase3[3], ctxstep3[3];                      \
                    if (row_interior && lx >= 2 && lx + 1 < tw) {      \
                        if (IS_RGB)                                    \
                            intra_pred3_u8(cp, (size_t)w * 3, 1,       \
                                           pred3, k3,                  \
                                           ctxbase3, ctxstep3);        \
                        else                                           \
                            intra_pred3_i16(tp, (size_t)tw * 3,        \
                                            1, pred3, k3,              \
                                            ctxbase3, ctxstep3);       \
                    } else {                                           \
                        int nb[7][3];                                  \
                        if (IS_RGB)                                    \
                            intra_neighbors3(rgb, w, x, y, lx,         \
                                             ly, tw, th, nb);          \
                        else                                           \
                            intra_neighbors3_t(tcur, lx, ly, tw,       \
                                               th, nb);                \
                        intra_pred3(nb, 1, pred3, k3,                  \
                                    ctxbase3, ctxstep3);               \
                    }                                                  \
                    for (ch = 0; ch < 3; ch++) {                       \
                        int r0 = cur3[ch] - pred3[ch];                 \
                        int shift = mode_shift_get(&ms, k3[ch]);       \
                        int r = mode_shift_clamps_lo(                  \
                                    pred3[ch], shift, lo3[ch])         \
                                    ? r0                               \
                                    : r0 - shift;                      \
                        uint32_t sym = zigzag(r);                      \
                        uint32_t ctx =                                 \
                            (uint32_t)(ctxbase3[ch] +                  \
                                       prev_nz *               \
                                           ctxstep3[ch]);              \
                        *pp++ = sym | (ctx << 16);                     \
                        if (WITH_COUNTS)                               \
                            counts[(ctx << 10) | sym]++;               \
                        prev_nz = sym != 0;                                \
                        mode_shift_update(&ms, k3[ch], r0);            \
                    }                                                  \
                }                                                      \
                cp += 3;                                               \
                if (!IS_RGB)                                           \
                    tp += 3;                                           \
            }                                                          \
        }                                                              \
    }

TILE_RESIDUALS_IMPL(tile_residuals_rgb_counts, 1, 1, 0)
TILE_RESIDUALS_IMPL(tile_residuals_rgb_counts_intra, 1, 1, 1)
TILE_RESIDUALS_IMPL(tile_residuals_rgb_counts_inter, 1, 1, 2)
TILE_RESIDUALS_IMPL(tile_residuals_rgb, 1, 0, 0)
TILE_RESIDUALS_IMPL(tile_residuals_rgb_intra, 1, 0, 1)
TILE_RESIDUALS_IMPL(tile_residuals_rgb_inter, 1, 0, 2)
TILE_RESIDUALS_IMPL(tile_residuals_dom_counts, 0, 1, 0)
TILE_RESIDUALS_IMPL(tile_residuals_dom_counts_intra, 0, 1, 1)
TILE_RESIDUALS_IMPL(tile_residuals_dom_counts_inter, 0, 1, 2)
TILE_RESIDUALS_IMPL(tile_residuals_dom, 0, 0, 0)
TILE_RESIDUALS_IMPL(tile_residuals_dom_intra, 0, 0, 1)
TILE_RESIDUALS_IMPL(tile_residuals_dom_inter, 0, 0, 2)

#undef TILE_RESIDUALS_IMPL

/* Tile mode mix for the encode dispatch (v0.23, mirroring
 * the v0.22 decode dispatch): 1 = all intra blocks (also
 * keyframes), 2 = all inter, 0 = mixed. One scan of the
 * tile's blocks (at most 32x32), shared by gate_sample and
 * tile_residuals via tile_phase_a. */
static int tile_mode_of(const uint8_t *ref, const uint8_t *modes,
                        uint32_t w, uint32_t tx0, uint32_t ty0,
                        uint32_t tw, uint32_t th)
{
    uint32_t bw, bx0, bx1, by0, by1, bx, by;
    int any_inter = 0, any_intra = 0;
    if (ref == NULL || modes == NULL)
        return 1;
    bw = (w + BLOCK_SIZE - 1) / BLOCK_SIZE;
    bx0 = tx0 / BLOCK_SIZE;
    bx1 = (tx0 + tw - 1) / BLOCK_SIZE;
    by0 = ty0 / BLOCK_SIZE;
    by1 = (ty0 + th - 1) / BLOCK_SIZE;
    for (by = by0; by <= by1; by++)
        for (bx = bx0; bx <= bx1; bx++) {
            if (modes[(size_t)by * bw + bx] != 0)
                any_inter = 1;
            else
                any_intra = 1;
        }
    return !any_inter ? 1 : !any_intra ? 2 : 0;
}

static void tile_residuals(const uint8_t *rgb, const uint8_t *ref,
                           const int16_t *tcur, int dom,
                           const uint8_t *modes, const int16_t *mvs,
                           uint32_t w, uint32_t h,
                           uint32_t tx0, uint32_t ty0,
                           uint32_t tw, uint32_t th,
                           uint32_t *packed, uint32_t *counts,
                           int mode)
{
#define TR_CALL(BASE)                                                  \
    do {                                                               \
        if (mode == 1)                                                 \
            BASE##_intra(rgb, ref, tcur, dom, modes, mvs, w, h,        \
                         tx0, ty0, tw, th, packed, counts);            \
        else if (mode == 2)                                            \
            BASE##_inter(rgb, ref, tcur, dom, modes, mvs, w, h,        \
                         tx0, ty0, tw, th, packed, counts);            \
        else                                                           \
            BASE(rgb, ref, tcur, dom, modes, mvs, w, h, tx0, ty0,      \
                 tw, th, packed, counts);                              \
    } while (0)
    if (counts != NULL) {
        if (dom == DOM_RGB)
            TR_CALL(tile_residuals_rgb_counts);
        else
            TR_CALL(tile_residuals_dom_counts);
    } else if (dom == DOM_RGB) {
        TR_CALL(tile_residuals_rgb);
    } else {
        TR_CALL(tile_residuals_dom);
    }
#undef TR_CALL
}

/* ------------------------------------------------------------------ */
/* Exact costing, transform gate, tile encode phases.                 */
/*                                                                    */
/* Costs are integers in units of 1/65536 bit: bits[f] is             */
/* round((12 - log2 f) * 65536) for a normalized frequency f, so a    */
/* quantized cross-entropy sum is exact to well under a byte per      */
/* tile and comparisons are deterministic for any thread count.       */
/* ------------------------------------------------------------------ */

#define COST_SCALE 65536u

/* Exact cost of counts[nctx][stride 1024] over nsyms symbols:
 * quantized cross-entropy under the exact
 * zvx_rans_normalize_freq frequencies, plus the exact
 * Exp-Golomb table bytes (table_coded_len; an empty context
 * costs its 1-byte zero count). This is the proto-v018
 * cost_counts definition. When freq_out is non-NULL it
 * receives the normalized frequencies at stride nsyms.
 * Returns UINT64_MAX on normalization failure (cannot happen
 * for nsyms <= 1021: at most 1021 present symbols share the
 * 4096 budget).
 * When derive60 is non-NULL (v0.21; only for the 234-context
 * pooled costing, with ctxmap the 234 -> 60 map) the
 * 60-context counts are accumulated into the caller-zeroed
 * derive60[60][stride 1024] during the present-symbol cost
 * loop, replacing the separate derive_counts60 scan of all
 * 234 * nsyms entries (mostly zeros): each present
 * (ctx, sym) adds its count to derive60[ctxmap[ctx]][sym],
 * in increasing ctx order -- the same additions the old
 * scan made, so the derived table is identical. On a
 * normalization failure return derive60 may be partial;
 * the caller aborts the encode either way. */
static uint64_t exact_cost_counts(const uint32_t *counts, int nctx,
                                  int nsyms, const uint32_t *bits,
                                  uint16_t *freq_out,
                                  uint32_t *derive60,
                                  const uint8_t *ctxmap)
{
    uint64_t cost = 0;
    int c, s;
    uint16_t freq_row[ZVX_SYMS_YCOCG];

    for (c = 0; c < nctx; c++) {
        const uint32_t *cc = counts + ((size_t)c << 10);
        uint64_t total = 0;
        uint16_t *frow = freq_out ? freq_out + (size_t)c * nsyms
                                  : freq_row;
        /* One scan collects the present symbols (v0.20); the
         * cost and table-length passes then walk only those.
         * Normalization gives every present symbol freq >= 1
         * and absent symbols 0, so the present list of the
         * counts is exactly the present list of the freq row.
         * nsyms <= 1021 in this codec. */
        uint16_t present[ZVX_SYMS_YCOCG];
        int npresent = 0, j;
        for (s = 0; s < nsyms; s++) {
            /* Branchless: present[] is overwritten until a
             * symbol is actually present. */
            present[npresent] = (uint16_t)s;
            npresent += cc[s] != 0;
            total += cc[s];
        }
        if (total == 0) {
            memset(frow, 0, (size_t)nsyms * sizeof(uint16_t));
            cost += (uint64_t)8 * COST_SCALE; /* 1 table byte */
            continue;
        }
        /* Present-list normalization (v0.21): the scan above
         * already collected present + total, so normalization
         * does not rescan the alphabet twice more. Identical
         * freq row (see rans.h). */
        if (zvx_rans_normalize_freq_present(cc, nsyms, present,
                                            npresent, total,
                                            frow) != 0)
            return UINT64_MAX;
        if (derive60 != NULL) {
            uint32_t *dst = derive60 + ((size_t)ctxmap[c] << 10);
            for (j = 0; j < npresent; j++) {
                s = present[j];
                cost += (uint64_t)cc[s] * bits[frow[s]];
                dst[s] += cc[s];
            }
        } else {
            for (j = 0; j < npresent; j++) {
                s = present[j];
                cost += (uint64_t)cc[s] * bits[frow[s]];
            }
        }
        cost += (uint64_t)table_coded_len_present(frow, present,
                                                  npresent) *
                8 * COST_SCALE;
    }
    return cost;
}

/* Transform gate (proto-v018 sampled estimate): histogram the
 * residuals of a subsampled grid of pixels in each of the four
 * transforms -- predictors exactly as coded (MED intra on
 * transformed neighbours, RGB motion compensation then
 * transform), mode-shift ignored -- split by channel and by
 * intra/inter, and estimate each transform's coded size as
 * the sampled histogram entropy scaled to the full tile plus
 * 8 bytes per distinct sampled symbol. The channel/inter
 * split is essential: a single mixed histogram cannot see
 * that the context coder codes each channel separately, and
 * on correlated-channel content it confidently picks a
 * transform that codes several percent larger (measured on
 * the textured test sequence, where the split estimate
 * matches the exact-cost choice). The four transforms share
 * the neighbour loads and part of the residual arithmetic:
 * Gdiff channel 0 is the RGB green residual and Rdiff channel 0 the RGB red residual in
 * both modes, and for inter pixels the Gdiff/Rdiff residuals
 * are plain differences of the RGB residuals (the predictor
 * is the transform of the motion-compensated RGB pixel).
 * Sampling is incremental: gate_sample adds one subgrid
 * (lx = ox mod sx, ly = oy mod sy) to the histograms, so a
 * coarse pass can be densified later without resampling. */
typedef struct {
    /* [dom][inter][ch][sym] */
    uint32_t hist[ZVX_NDOM][2][3][ZVX_SYMS_YCOCG];
    uint64_t sampled; /* pixels */
} gate_state;

#define GATE_SAMPLE_IMPL(NAME, MODE) \
        static void NAME(const uint8_t *rgb, const uint8_t *ref, \
                            const uint8_t *modes, const int16_t *mvs, \
                            uint32_t w, uint32_t h, uint32_t tx0, \
                            uint32_t ty0, uint32_t tw, uint32_t th, \
                            uint32_t sx, uint32_t sy, uint32_t ox, \
                            uint32_t oy, gate_state *gs) \
    { \
        uint32_t bw = (w + BLOCK_SIZE - 1) / BLOCK_SIZE; \
        uint32_t lx, ly; \
        uint32_t (*h_rgb)[3][ZVX_SYMS_YCOCG] = gs->hist[DOM_RGB]; \
        uint32_t (*h_y)[3][ZVX_SYMS_YCOCG] = gs->hist[DOM_YCOCG]; \
        uint32_t (*h_g)[3][ZVX_SYMS_YCOCG] = gs->hist[DOM_GDIFF]; \
        uint32_t (*h_r)[3][ZVX_SYMS_YCOCG] = gs->hist[DOM_RDIFF]; \
 \
        for (ly = oy; ly < th; ly += sy) { \
            uint32_t y = ty0 + ly; \
            const uint8_t *row = rgb + (size_t)y * w * 3; \
            for (lx = ox; lx < tw; lx += sx) { \
                uint32_t x = tx0 + lx; \
                const uint8_t *cp = row + (size_t)x * 3; \
                int cr = cp[0], cg = cp[1], cb = cp[2]; \
                int r_r, r_g, r_b; /* RGB residuals */ \
                int g1, g2;        /* Gdiff channels 1..2 */ \
                int d1, d2;        /* Rdiff channels 1..2 */ \
                int y0, y1, y2;    /* YCoCg residuals */ \
                size_t blk = (size_t)(y / BLOCK_SIZE) * bw + \
                             x / BLOCK_SIZE; \
                /* MODE folds kind (v0.24; it was unused in \
                 * v0.23, so every sample re-read modes[blk] \
                 * even in single-mode tiles): tile_mode_of \
                 * guarantees MODE 1 tiles have no inter \
                 * block and MODE 2 tiles no intra block, \
                 * and MODE 0 keeps the per-sample test. \
                 * Same kind value at every sample. */ \
                int kind = MODE == 2 ? 1 \
                           : MODE == 1 ? 0 \
                                       : (ref != NULL && \
                                          modes != NULL && \
                                          modes[blk] != 0); \
                if (kind) { \
                    int pr[3], cy[3], py[3]; \
                    mc_pixel(ref, w, h, (int)x, (int)y, \
                             mvs[blk * 2], mvs[blk * 2 + 1], pr); \
                    r_r = cr - pr[0]; \
                    r_g = cg - pr[1]; \
                    r_b = cb - pr[2]; \
                    g1 = r_r - r_g; \
                    g2 = r_b - r_g; \
                    d1 = -g1; /* = r_g - r_r exactly */ \
                    d2 = r_b - r_r; \
                    ycocg_forward_i(cr, cg, cb, &cy[0], &cy[1], \
                                    &cy[2]); \
                    ycocg_forward_i(pr[0], pr[1], pr[2], &py[0], \
                                    &py[1], &py[2]); \
                    y0 = cy[0] - py[0]; \
                    y1 = cy[1] - py[1]; \
                    y2 = cy[2] - py[2]; \
                } else { \
                    /* W, N, NW neighbours, tile-gated, missing = \
                     * (0,0,0) (transforms to (0,0,0) in every \
                     * domain, matching the coded gating). */ \
                    int wr = 0, wg = 0, wb = 0; \
                    int nr = 0, ng = 0, nb = 0; \
                    int xr = 0, xg = 0, xb = 0; \
                    int cy[3], wy[3], ny[3], xy[3]; \
                    if (lx > 0) { \
                        wr = cp[-3]; \
                        wg = cp[-2]; \
                        wb = cp[-1]; \
                    } \
                    if (ly > 0) { \
                        const uint8_t *np = cp - (size_t)w * 3; \
                        nr = np[0]; \
                        ng = np[1]; \
                        nb = np[2]; \
                        if (lx > 0) { \
                            xr = np[-3]; \
                            xg = np[-2]; \
                            xb = np[-1]; \
                        } \
                    } \
                    r_r = cr - med_predict(wr, nr, xr); \
                    r_g = cg - med_predict(wg, ng, xg); \
                    r_b = cb - med_predict(wb, nb, xb); \
                    g1 = (cr - cg) - \
                         med_predict(wr - wg, nr - ng, xr - xg); \
                    g2 = (cb - cg) - \
                         med_predict(wb - wg, nb - ng, xb - xg); \
                    d1 = -g1; /* (cg-cr) - med(wg-wr, ng-nr, \
                               * xg-xr) == -g1 exactly, since \
                               * med(-a,-b,-c) = -med(a,b,c) \
                               * (v0.24; the inter form already \
                               * used this identity in v0.23) */ \
                    d2 = (cb - cr) - \
                         med_predict(wb - wr, nb - nr, xb - xr); \
                    ycocg_forward_i(cr, cg, cb, &cy[0], &cy[1], \
                                    &cy[2]); \
                    ycocg_forward_i(wr, wg, wb, &wy[0], &wy[1], \
                                    &wy[2]); \
                    ycocg_forward_i(nr, ng, nb, &ny[0], &ny[1], \
                                    &ny[2]); \
                    ycocg_forward_i(xr, xg, xb, &xy[0], &xy[1], \
                                    &xy[2]); \
                    y0 = cy[0] - med_predict(wy[0], ny[0], xy[0]); \
                    y1 = cy[1] - med_predict(wy[1], ny[1], xy[1]); \
                    y2 = cy[2] - med_predict(wy[2], ny[2], xy[2]); \
                } \
                h_rgb[kind][0][zigzag(r_r)]++; \
                h_rgb[kind][1][zigzag(r_g)]++; \
                h_rgb[kind][2][zigzag(r_b)]++; \
                h_y[kind][0][zigzag(y0)]++; \
                h_y[kind][1][zigzag(y1)]++; \
                h_y[kind][2][zigzag(y2)]++; \
                /* Gdiff channel 0 is the RGB green residual and \
                 * Rdiff channel 0 the RGB red residual (both \
                 * modes), so their histograms are exactly the \
                 * RGB ones already incremented above: v0.22 does \
                 * not increment the duplicates, and \
                 * gate_estimates reads the RGB histogram for \
                 * those two channels. Same counts, same \
                 * estimates, two fewer random-access increments \
                 * per sampled pixel. */ \
                h_g[kind][1][zigzag(g1)]++; \
                h_g[kind][2][zigzag(g2)]++; \
                h_r[kind][1][zigzag(d1)]++; \
                h_r[kind][2][zigzag(d2)]++; \
                gs->sampled++; \
            } \
        } \
    }

GATE_SAMPLE_IMPL(gate_sample_mixed, 0)
GATE_SAMPLE_IMPL(gate_sample_intra, 1)
GATE_SAMPLE_IMPL(gate_sample_inter, 2)

#undef GATE_SAMPLE_IMPL

static void gate_sample(const uint8_t *rgb, const uint8_t *ref,
                        const uint8_t *modes, const int16_t *mvs,
                        uint32_t w, uint32_t h, uint32_t tx0,
                        uint32_t ty0, uint32_t tw, uint32_t th,
                        uint32_t sx, uint32_t sy, uint32_t ox,
                        uint32_t oy, gate_state *gs, int mode)
{
    if (mode == 1)
        gate_sample_intra(rgb, ref, modes, mvs, w, h, tx0, ty0,
                          tw, th, sx, sy, ox, oy, gs);
    else if (mode == 2)
        gate_sample_inter(rgb, ref, modes, mvs, w, h, tx0, ty0,
                          tw, th, sx, sy, ox, oy, gs);
    else
        gate_sample_mixed(rgb, ref, modes, mvs, w, h, tx0, ty0,
                          tw, th, sx, sy, ox, oy, gs);
}

/* Rank the transforms by estimated coded bytes from the
 * sampled histograms; top[0]/top[1] receive the best and
 * second-best transform indices (ties to the lower index). */
static void gate_estimates(const gate_state *gs, uint32_t tw,
                           uint32_t th, int top[2])
{
    double scale = (double)tw * (double)th / (double)gs->sampled;
    double est[ZVX_NDOM];
    int dom, kind, ch;
    for (dom = 0; dom < ZVX_NDOM; dom++) {
        double bits = 0.0;
        int distinct = 0;
        for (kind = 0; kind < 2; kind++) {
            for (ch = 0; ch < 3; ch++) {
                /* Aliased channels (see gate_sample): Gdiff
                 * ch0 = RGB ch1 histogram, Rdiff ch0 = RGB
                 * ch0. Entries above the RGB alphabet are
                 * zero in the aliased array, so scanning
                 * dom_nsyms(dom) entries reads the same
                 * counts the duplicate histogram held. */
                const uint32_t *hh =
                    (dom == DOM_GDIFF && ch == 0)
                        ? gs->hist[DOM_RGB][kind][1]
                        : (dom == DOM_RDIFF && ch == 0)
                              ? gs->hist[DOM_RGB][kind][0]
                              : gs->hist[dom][kind][ch];
                double total = 0.0;
                int s2, j, npresent = 0;
                /* Present list from the total scan (v0.23):
                 * the entropy sum then walks only present
                 * symbols, in the same ascending order with
                 * the same terms, so bits/distinct are
                 * bit-identical. */
                uint16_t present[ZVX_SYMS_YCOCG];
                for (s2 = 0; s2 < dom_nsyms(dom); s2++) {
                    present[npresent] = (uint16_t)s2;
                    npresent += hh[s2] != 0;
                    total += hh[s2];
                }
                if (total == 0.0)
                    continue;
                for (j = 0; j < npresent; j++) {
                    s2 = present[j];
                    distinct++;
                    bits -= (double)hh[s2] *
                            log2((double)hh[s2] / total);
                }
            }
        }
        est[dom] = bits * scale / 8.0 + 8.0 * distinct;
    }
    top[0] = 0;
    for (dom = 1; dom < ZVX_NDOM; dom++)
        if (est[dom] < est[top[0]])
            top[0] = dom;
    top[1] = top[0] == 0 ? 1 : 0;
    for (dom = 0; dom < ZVX_NDOM; dom++)
        if (dom != top[0] && est[dom] < est[top[1]])
            top[1] = dom;
}

/* One tile encode job, carried through phase A (gate +
 * residuals + histogram), pooling, and phase B (raw decision
 * + rANS encode into scratch). All buffers are frame-arena
 * slots owned by the frame encoder (v0.20 scratch reuse;
 * see the arena comment at the frame functions) -- phases
 * never allocate or free. scratch holds 9 + 2*tw*th*3 + 32
 * bytes: phase A overlays the transformed tile (tcur, 2
 * bytes per symbol) on it, phase B rANS-encodes directly
 * into scratch + 9 (the stream is at most 16 + 2*n bytes
 * and only kept when under the raw size n, so the tile
 * itself still never exceeds 9 + n). packed is this tile's
 * packed-symbol slot; counts its 234-context histogram slot
 * (phase A also overlays the small-tile second candidate's
 * packed symbols on it; single-candidate tiles histogram
 * fused into tile_residuals, small tiles after the winner
 * is known); counts60 is the small-tile costing
 * histogram slot. */
typedef struct {
    const uint8_t *rgb;
    const uint8_t *ref;
    const uint8_t *modes;
    const int16_t *mvs;
    uint32_t w, h;
    uint32_t tx0, ty0, tw, th;
    const uint32_t *bits;   /* cost table, frame-shared */
    const uint8_t *ctxmap;  /* 234 -> 60 map, frame-shared */
    int dom;                /* winning transform (phase A) */
    int failed;
    uint32_t *packed;       /* packed-symbol slot (winner) */
    uint32_t *counts;       /* 234-context counts slot */
    uint32_t *counts60;     /* small-tile 60-context slot */
    uint8_t *scratch;
    size_t len;             /* tile length (phase B) */
    int raw;                /* stored raw (phase B) */
    const uint32_t *packed_fc; /* pooled freq|cum, phase B */
    int scheme;             /* frame context scheme, phase B */
} tile_enc_job;

/* Phase A: transform gate + winner residuals. The gate
 * samples a staggered 1/5 of the tile's pixels (every fifth
 * column, offset by one on odd rows, all rows sampled) and
 * the sampled winner's residuals are generated directly.
 * The grid shape matters more than its density: sampling
 * every row with an odd column step mixes column parities
 * and row content, and on the bench footage this grid with
 * the split estimate picks transforms better than the
 * original two-stage gate (1/2-pixel sampling plus exact
 * costing of the top two) at a fraction of the encode cost
 * -- denser grids, margin-triggered densification and
 * margin-triggered exact costing were all measured and none
 * beat it (the exact 60-context tile cost is not the pooled
 * 234-context cost actually paid, so exacting near-ties
 * buys nothing).
 * Small tiles (<= 8192 pixels, where the dual pass is cheap
 * and the sample count is low) still exact-cost the top two
 * (full residuals + 60-context quantized cross-entropy +
 * exact table bytes, the proto-v018 tile cost; ties to the
 * sampled runner-up as in the prototype). The winner's
 * packed symbols (234 contexts) and 234-context histogram
 * are kept for pooling; the loser's buffers are freed. */
static void tile_phase_a(void *arg)
{
    tile_enc_job *job = (tile_enc_job *)arg;
    size_t n = (size_t)job->tw * job->th * 3;
    int top[2], k, ncand, win;
    gate_state gs;
    /* Arena slots (see tile_enc_job): candidate 0 packs into
     * the packed slot, candidate 1 (small tiles only, n <=
     * 24576 symbols) overlays the counts slot, the transformed
     * tile overlays scratch, and the costing histogram has
     * its own slot. Nothing here allocates. */
    uint32_t *packed[2] = { job->packed, job->counts };
    int16_t *tcur = (int16_t *)job->scratch;
    uint64_t cost[2] = { UINT64_MAX, UINT64_MAX };
    size_t i;

    int tile_mode = tile_mode_of(job->ref, job->modes, job->w,
                                 job->tx0, job->ty0, job->tw,
                                 job->th);
    job->failed = 1;
    memset(&gs, 0, sizeof(gs));
    gate_sample(job->rgb, job->ref, job->modes, job->mvs,
                job->w, job->h, job->tx0, job->ty0, job->tw,
                job->th, 5, 2, 0, 0, &gs, tile_mode);
    gate_sample(job->rgb, job->ref, job->modes, job->mvs,
                job->w, job->h, job->tx0, job->ty0, job->tw,
                job->th, 5, 2, 1, 1, &gs, tile_mode);
    gate_estimates(&gs, job->tw, job->th, top);
    ncand = (size_t)job->tw * job->th <= 8192 ? 2 : 1;
    if (ncand == 1)
        /* The winner is known up front, so its histogram is
         * accumulated inside tile_residuals (v0.21) and the
         * counts slot is zeroed here instead of after the
         * residual pass. Small tiles keep the old shape: the
         * counts slot is overlaid by candidate 1's packed
         * symbols, so the winner is histogrammed below. */
        memset(job->counts, 0,
               (size_t)ZVX_NCTX234 * 1024 * sizeof(uint32_t));
    for (k = 0; k < ncand; k++) {
        int dom = top[k];
        if (dom != DOM_RGB)
            transform_tile_dom(job->rgb, job->w, job->tx0,
                               job->ty0, job->tw, job->th, dom,
                               tcur);
        tile_residuals(job->rgb, job->ref,
                       dom != DOM_RGB ? tcur : NULL, dom,
                       job->modes, job->mvs, job->w, job->h,
                       job->tx0, job->ty0, job->tw, job->th,
                       packed[k],
                       ncand == 1 ? job->counts : NULL, tile_mode);
        if (ncand == 2) {
            /* Histogram straight into the 60 contexts (through
             * the map) for the exact cost: the 60 table is a
             * quarter the size of the 234 table, and only the
             * winner needs its 234 histogram for pooling. The
             * counts are exactly the derived 60 counts. */
            memset(job->counts60, 0,
                   (size_t)ZVX_NCTX60 * 1024 * sizeof(uint32_t));
            for (i = 0; i < n; i++) {
                uint32_t pk = packed[k][i];
                job->counts60[((uint32_t)job->ctxmap[pk >> 16]
                               << 10) |
                              (pk & 0xffffu)]++;
            }
            cost[k] = exact_cost_counts(job->counts60,
                                        ZVX_NCTX60,
                                        dom_nsyms(dom),
                                        job->bits, NULL, NULL,
                                        NULL);
            if (cost[k] == UINT64_MAX)
                return;
        }
    }
    win = ncand == 2 ? (cost[0] < cost[1] ? 0 : 1) : 0;
    job->dom = top[win];
    if (ncand == 2) {
        if (win == 1)
            /* Winner was packed over the counts slot; move it
             * to the packed slot before histogramming (small
             * tile, at most 96 KiB). */
            memcpy(job->packed, job->counts,
                   n * sizeof(uint32_t));
        memset(job->counts, 0,
               (size_t)ZVX_NCTX234 * 1024 * sizeof(uint32_t));
        for (i = 0; i < n; i++) {
            uint32_t pk = job->packed[i];
            job->counts[((pk >> 16) << 10) | (pk & 0xffffu)]++;
        }
    }
    job->failed = 0;
}

/* Phase B: raw-fallback decision against the tile's
 * quantized cross-entropy under the pooled frequencies
 * (plus the 16-byte rANS state header; the 9-byte tile
 * header is
 * common to both), then rANS-encode into scratch or copy
 * the raw pixels. A coded tile whose actual rANS stream
 * still reaches the raw size (cross-entropy is an estimate
 * of it to within a few bytes) falls back to raw as well,
 * so a tile never exceeds 9 + tw*th*3 bytes.
 *
 * v0.21: the cross-entropy is summed from the tile's
 * 234-context histogram (kept in the counts slot since
 * phase A) instead of by walking every packed symbol:
 * qent = sum over (ctx, sym) of counts[ctx][sym] *
 * bits[freq[ctx'][sym]], ctx' being ctx under scheme 234
 * and ctxmap[ctx] under scheme 60. That is the same set of
 * integer terms the per-symbol loop added (each occurrence
 * of a symbol contributes bits[freq] once), so the total --
 * and with it the raw decision -- is bit-identical; only
 * the order of additions changes. A symbol present in the
 * tile is present in the pool, so its pooled freq is >= 1
 * and the packed_fc entry read here is the same one the
 * per-symbol loop read. The histogram scan is
 * 234 * nsyms sequential reads, which only pays when the
 * tile is much larger than that; small tiles keep the
 * per-symbol loop. Either way the packed stream is no
 * longer remapped in place for scheme 60: the rANS encode
 * maps contexts through ctxmap itself
 * (zvx_rans_encode_ctx_packed4_map), producing the same
 * stream the remapped symbols produced. */
static void tile_phase_b(void *arg)
{
    tile_enc_job *job = (tile_enc_job *)arg;
    size_t n = (size_t)job->tw * job->th * 3;
    uint64_t qent = 0;
    size_t qent_bytes, i;
    int raw;

    job->failed = 1;
    job->len = 0;
    if (n >= 65536) {
        int nsyms = dom_nsyms(job->dom);
        int c, s;
        for (c = 0; c < ZVX_NCTX234; c++) {
            const uint32_t *cc = job->counts + ((size_t)c << 10);
            const uint32_t *pfc =
                job->packed_fc +
                ((size_t)(job->scheme ? c : job->ctxmap[c])
                 << 10);
            /* Present symbols of this context, one scan
             * (branchless, as in exact_cost_counts). */
            uint16_t present[ZVX_SYMS_YCOCG];
            int npresent = 0, j;
            for (s = 0; s < nsyms; s++) {
                present[npresent] = (uint16_t)s;
                npresent += cc[s] != 0;
            }
            for (j = 0; j < npresent; j++) {
                s = present[j];
                qent += (uint64_t)cc[s] *
                        job->bits[pfc[s] & 0x1fffu];
            }
        }
    } else {
        for (i = 0; i < n; i++) {
            uint32_t pk = job->packed[i];
            uint32_t ctx = pk >> 16;
            uint32_t f;
            if (job->scheme == 0)
                ctx = job->ctxmap[ctx];
            f = job->packed_fc[(ctx << 10) | (pk & 0xffffu)] &
                0x1fffu;
            qent += job->bits[f];
        }
    }
    qent_bytes = (size_t)((qent + 8 * COST_SCALE - 1) /
                          (8 * COST_SCALE));
    raw = qent_bytes + 16 >= n;
    if (!raw) {
        /* Encode straight into the scratch slot (v0.20: no
         * rans_out buffer, no copy; the slot holds 9 + 2*n +
         * 32 bytes and the stream is at most 16 + 2*n). */
        size_t rans_len = zvx_rans_encode_ctx_packed4_map(
            job->packed, n, job->packed_fc,
            job->scheme == 0 ? job->ctxmap : NULL,
            job->scratch + 9, 2 * n + 32);
        if (rans_len == 0)
            return;
        if (rans_len < n) {
            write_u32le(job->scratch, job->tw);
            write_u32le(job->scratch + 4, job->th);
            job->scratch[8] = (uint8_t)(job->dom << 1);
            job->len = 9 + rans_len;
            job->raw = 0;
            job->failed = 0;
            return;
        }
        raw = 1;
    }
    if (raw) {
        uint32_t ly;
        write_u32le(job->scratch, job->tw);
        write_u32le(job->scratch + 4, job->th);
        job->scratch[8] = 0x01;
        for (ly = 0; ly < job->th; ly++)
            memcpy(job->scratch + 9 + (size_t)ly * job->tw * 3,
                   job->rgb +
                       ((size_t)(job->ty0 + ly) * job->w +
                        job->tx0) * 3,
                   (size_t)job->tw * 3);
        job->len = 9 + n;
        job->raw = 1;
        job->failed = 0;
    }
}

/* One tile decode job (shared by the serial and threaded paths).
 * stab/fc are the frame's pooled decode tables per transform
 * (NULL for transforms absent from the mask), shared
 * read-only across tile threads. */
typedef struct {
    const uint8_t *data;
    size_t len;
    const uint8_t *ref;
    const uint8_t *modes;
    const int16_t *mvs;
    uint8_t *rgb;
    uint32_t w, h;
    uint32_t tx0, ty0, tw, th;
    int scheme;
    const uint16_t *stab[ZVX_NDOM];
    const uint32_t *fc[ZVX_NDOM];
    int16_t *trec; /* arena slot, tw*th*3 int16 (v0.20);
                    * NULL over the arena cap / on arena OOM,
                    * then the tile mallocs its own */
    int result;
} tile_job;

/* Decode and reconstruct one coded tile in raster order:
 * the context of each symbol comes from neighbours already
 * reconstructed (intra) or motion-compensated (inter).
 * Templated on the tile's mode mix and the frame's
 * context scheme (v0.22): MODE 1 = all
 * intra blocks, MODE 2 = all inter, MODE 0 = mixed,
 * MODE 3 = mixed but mostly intra (sparse inter). The
 * instantiations run identical arithmetic; in the
 * single-mode ones the dead branch (and its live variables:
 * MC plane pointers in intra tiles, mode-shift state in
 * inter tiles) folds away. Measured motivation: the mixed
 * loop's register pressure cost ~7-9% on all-intra footage
 * decode while the block-run/MC-plane hoist gained ~17% on
 * all-inter pan decode -- per-tile dispatch keeps both.
 * Returns 0 on success (st/rptr updated), -1 on corrupt
 * input, exactly the old loop's goto coded_fail exits. */
#if defined(__GNUC__) && !defined(__clang__)
#define ZVX_DECODE_ATTR \
    __attribute__((aligned(64)))
#elif defined(__clang__)
#define ZVX_DECODE_ATTR __attribute__((aligned(64)))
#else
#define ZVX_DECODE_ATTR
#endif

/* One channel of the decode pixel loop (v0.23): CH is a
 * compile-time constant and XVAR the rANS lane state local
 * for this channel (see the lane rotation in
 * DECODE_CODED_LOOP), so ctxbase3/k3/px3 indexing, the
 * channel range bound and the mode-shift clamp bound all
 * fold to constants. Identical arithmetic and corrupt-input
 * exits to the v0.22 ch loop. */
#define DECODE_CHANNEL(CH, XVAR)                                       \
    do {                                                               \
        int ctx = ctxbase3[CH] + prev_nz * ctxstep3[CH];               \
        uint32_t sym, slot, f, c, packed_fc;                            \
        int px;                                                        \
        slot = (XVAR) & (ZVX_RANS_PROB_SIZE - 1);                      \
        sym = stab[(size_t)ctx * ZVX_RANS_PROB_SIZE + slot];           \
        packed_fc = fc[((size_t)ctx << 10) + sym];                     \
        f = packed_fc & 0x1fffu;                                       \
        c = packed_fc >> 13;                                           \
        if (f == 0)                                                    \
            return -1;                                                 \
        prev_nz = sym != 0;                                            \
        (XVAR) = f * ((XVAR) >> ZVX_RANS_PROB_BITS) + (slot - c);      \
        while ((XVAR) < ZVX_RANS_L) {                                  \
            if (rptr >= rend)                                          \
                return -1;                                             \
            (XVAR) = ((XVAR) << 8) | *rptr++;                          \
        }                                                              \
        {                                                              \
            int unz = unzigzag(sym);                                   \
            if (inter) {                                               \
                px = pred3[CH] + unz;                                  \
            } else {                                                   \
                int shift = mode_shift_get(&ms, k3[CH]);               \
                px = pred3[CH] + unz +                                 \
                     (mode_shift_clamps(pred3[CH], shift, dom, CH)     \
                          ? 0                                          \
                          : shift);                                    \
            }                                                          \
        }                                                              \
        if (px < (dom != DOM_RGB && CH > 0 ? -255 : 0) || px > 255)    \
            return -1;                                                 \
        px3[CH] = px;                                                  \
        if (tp != NULL)                                                \
            tp[CH] = (int16_t)px;                                      \
        if (!inter)                                                    \
            mode_shift_update(&ms, k3[CH], px - pred3[CH]);            \
    } while (0)

#define DECODE_CODED_LOOP(NAME, MODE, SCHEME, DOM)                     \
    static int ZVX_DECODE_ATTR NAME(                                   \
        tile_job *job, const uint16_t *stab,                           \
        const uint32_t *fc, int16_t *trec, uint32_t st[4],             \
        const uint8_t **rptr_io, const uint8_t *rend)                  \
    {                                                                  \
        uint32_t tw = job->tw, th = job->th, lx, ly;                   \
        int ch;                                                        \
        const uint8_t *rptr = *rptr_io;                                \
        /* Lane states in four locals (v0.23; v0.22 used a             \
         * local array indexed by a rotating lane counter,             \
         * which forced a stack load/store per symbol). The            \
         * three channels of a pixel always run on lanes               \
         * l, l+1, l+2 (mod 4) and the next pixel starts at            \
         * l+3, so after each pixel the locals rotate by one           \
         * position (xst0 takes the spare lane) and channel            \
         * CH always uses xstCH. The rotation is undone at            \
         * write-back from the pixel count; on failure the             \
         * caller discards the tile either way, as before. */          \
        uint32_t xst0 = st[0], xst1 = st[1];                           \
        uint32_t xst2 = st[2], xst3 = st[3];                           \
        /* Job fields cached in locals (v0.22): stores                 \
         * through op/tp may alias *job, so the compiler               \
         * otherwise reloads job->scheme/w/tx0 per pixel. */           \
        uint32_t jw = job->w, jh = job->h;                             \
        uint32_t jtx0 = job->tx0, jty0 = job->ty0;                     \
        int jscheme = SCHEME;                                          \
        const int dom = DOM; /* v0.23: per-tile transform is           \
         * a compile-time constant in each instantiation, so           \
         * the dom branches (pred source, clamp/range bounds,          \
         * inverse transform) fold away */                             \
        const uint8_t *jref = job->ref;                                \
        const uint8_t *jmodes = job->modes;                            \
        const int16_t *jmvs = job->mvs;                                \
        uint8_t *jrgb = job->rgb;                                      \
        uint32_t bw = (jw + BLOCK_SIZE - 1) / BLOCK_SIZE;              \
        mc_row_cache mc_cache;                                         \
        if (MODE != 1) /* dead in all-intra tiles (v0.23) */           \
            mc_row_cache_init(&mc_cache);                              \
        int prev_nz = 0; /* previous symbol != 0 (v0.23: the        \
         * full symbol is never read, only its zeroness) */            \
        mode_shift_state ms;                                           \
        /* v0.22 decode trims, mirroring tile_residuals:               \
         * block-run tracking instead of per-pixel bx/blk              \
         * recomputation and mc_row_plane calls, advancing             \
         * output/trec/MC-plane pointers and hoisted                   \
         * inter context base. Same contexts, same rANS                \
         * steps, same checks. (A hoisted lo3[3] bound                 \
         * array was tried and reverted: stack loads per               \
         * channel cost more than the dom/ch branches                  \
         * they replaced.) */                                          \
        int inter_ctx_base = jscheme ? 222 : 48;                       \
        if (MODE != 2) /* dead in all-inter tiles (v0.23) */           \
            memset(&ms, 0, sizeof(ms));                                \
        for (ly = 0; ly < th; ly++) {                                  \
            uint32_t y = jty0 + ly;                                    \
            uint32_t by = y / BLOCK_SIZE;                              \
            size_t blk_row = (size_t)by * bw;                          \
            int lby = (int)(y - by * BLOCK_SIZE);                      \
            int row_interior = ly >= 2;                                \
            uint32_t bx = jtx0 / BLOCK_SIZE;                           \
            uint32_t run_end =                                         \
                (bx + 1) * BLOCK_SIZE - jtx0;                          \
            int inter = MODE == 2;                                             \
            const int16_t *pc0 = NULL;                                 \
            (void)blk_row; (void)lby; (void)pc0; (void)bx;             \
            uint8_t *op = jrgb +                                       \
                          ((size_t)y * jw + jtx0) * 3;                 \
            int16_t *tp =                                              \
                (DOM != DOM_RGB && trec != NULL)                       \
                    ? trec + (size_t)ly * tw * 3                       \
                    : NULL;                                            \
            if (run_end > tw)                                          \
                run_end = tw;                                          \
            for (lx = 0; lx < tw; lx++) {                              \
                uint32_t x = jtx0 + lx;                                \
                if (MODE != 1 && MODE != 3 && (lx == 0 || lx >= run_end)) { \
                    size_t blk;                                        \
                    if (lx != 0) {                                     \
                        bx++;                                          \
                        run_end = (bx + 1) * BLOCK_SIZE -              \
                                  jtx0;                                \
                        if (run_end > tw)                              \
                            run_end = tw;                              \
                    }                                                  \
                    blk = blk_row + bx;                                \
                    inter = MODE == 1 ? 0                              \
                                    : MODE == 2 ? 1                    \
                                                : (jref != NULL &&     \
                                                   jmodes != NULL &&   \
                                                   jmodes[blk] != 0);  \
                    if (inter) {                                       \
                        const int16_t *pl = mc_row_plane(              \
                            &mc_cache, jref, jw,                       \
                            jh, bx, by,                                \
                            bx - jtx0 / BLOCK_SIZE,                    \
                            jmvs[blk * 2],                             \
                            jmvs[blk * 2 + 1], dom);                   \
                        pc0 = pl + (lby + 2) * MC_PLANE_W +            \
                              (int)(x - bx * BLOCK_SIZE) + 2;          \
                    }                                                  \
                }                                                      \
                /* MODE 3 (mostly-intra tile): resolve inter           \
                 * per pixel, the pre-v0.22 loop shape. The            \
                 * block-run tracking variables stay dead,             \
                 * which is what the all-intra footage path            \
                 * needs; inter pixels are rare here, so the           \
                 * per-pixel mc_row_plane call is cheap. */            \
                if (MODE == 3) {                                       \
                    size_t blk;                                        \
                    bx = x / BLOCK_SIZE;                               \
                    blk = blk_row + bx;                                \
                    inter = (jref != NULL && jmodes != NULL &&         \
                             jmodes[blk] != 0);                        \
                    if (inter) {                                       \
                        const int16_t *pl = mc_row_plane(              \
                            &mc_cache, jref, jw, jh, bx, by,           \
                            bx - jtx0 / BLOCK_SIZE,                    \
                            jmvs[blk * 2], jmvs[blk * 2 + 1], dom);    \
                        pc0 = pl + (lby + 2) * MC_PLANE_W +            \
                              (int)(x - bx * BLOCK_SIZE) + 2;          \
                    }                                                  \
                }                                                      \
                int pred3[3], act3[3];                                 \
                int k3[3] = { 0, 0, 0 };                               \
                int ctxbase3[3] = { 0, 0, 0 };                         \
                int ctxstep3[3] = { 1, 1, 1 };                         \
                int px3[3];                                            \
                if (inter) {                                           \
                    for (ch = 0; ch < 3; ch++) {                       \
                        const int16_t *pc =                            \
                            pc0 + ch * (MC_PLANE_H *                   \
                                        MC_PLANE_W);                   \
                        int nb0 = pc[-1];                              \
                        int nb1 = pc[-MC_PLANE_W];                     \
                        int nb2 = pc[-MC_PLANE_W - 1];                 \
                        int nb3 = pc[-MC_PLANE_W + 1];                 \
                        int nb4 = pc[-2];                              \
                        int nb5 = pc[-2 * MC_PLANE_W];                 \
                        int nb6 = pc[-2 * MC_PLANE_W + 1];             \
                        act3[ch] = abs(nb0 - nb4) +                    \
                                   abs(nb1 - nb2) +                    \
                                   abs(nb1 - nb3) +                    \
                                   abs(nb0 - nb2) +                    \
                                   abs(nb1 - nb5) +                    \
                                   abs(nb3 - nb6);                     \
                        pred3[ch] = pc[0];                             \
                        ctxbase3[ch] =                                 \
                            inter_ctx_base +                           \
                            (((act3[ch] > 32) * 3 + ch) * 2);          \
                        ctxstep3[ch] = 1;                              \
                    }                                                  \
                    pc0++;                                             \
                } else {                                               \
                    if (row_interior && lx >= 2 &&                     \
                        lx + 1 < tw) {                                 \
                        /* Interior: every neighbour exists            \
                         * and is already reconstructed.               \
                         * trec is non-NULL here when                  \
                         * dom != DOM_RGB: an intra pixel              \
                         * means need_trec. */                         \
                        if (dom != DOM_RGB)                            \
                            intra_pred3_i16(                           \
                                tp, (size_t)tw * 3,                    \
                                jscheme, pred3, k3,                    \
                                ctxbase3, ctxstep3);                   \
                        else                                           \
                            intra_pred3_u8(                            \
                                op, (size_t)jw * 3,                    \
                                jscheme, pred3, k3,                    \
                                ctxbase3, ctxstep3);                   \
                    } else {                                           \
                        int nb[7][3];                                  \
                        if (dom != DOM_RGB)                            \
                            intra_neighbors3_t(trec, lx, ly,           \
                                               tw, th,                 \
                                               nb);                    \
                        else                                           \
                            intra_neighbors3(jrgb, jw,                 \
                                             x, y, lx, ly,             \
                                             tw, th,                   \
                                             nb);                      \
                        intra_pred3(nb, jscheme, pred3,                \
                                    k3, ctxbase3,                      \
                                    ctxstep3);                         \
                    }                                                  \
                }                                                      \
                /* rANS step comment (v0.22, unchanged): no             \
                 * x >= 2^31 check is needed -- every lane's           \
                 * initial state is validated < 2^31, every            \
                 * table freq is <= 4096, so                            \
                 * f*(x>>12)+(slot-c) < 2^31, and the renorm           \
                 * shift only runs while x < 2^23, keeping              \
                 * (x<<8)|byte < 2^31. Each lane state stays            \
                 * in [2^23, 2^31) after every step. */                 \
                DECODE_CHANNEL(0, xst0);                               \
                DECODE_CHANNEL(1, xst1);                               \
                DECODE_CHANNEL(2, xst2);                               \
                {                                                      \
                    uint32_t rot = xst0;                               \
                    xst0 = xst3;                                       \
                    xst3 = xst2;                                       \
                    xst2 = xst1;                                       \
                    xst1 = rot;                                        \
                }                                                      \
                if (dom != DOM_RGB) {                                  \
                    int rgb3[3];                                       \
                    dom_inverse(dom, px3, rgb3);                       \
                    /* In-range channels can still invert              \
                     * outside 0..255 on corrupt input. */             \
                    if (rgb3[0] < 0 || rgb3[0] > 255 ||                \
                        rgb3[1] < 0 || rgb3[1] > 255 ||                \
                        rgb3[2] < 0 || rgb3[2] > 255)                  \
                        return -1;                                     \
                    op[0] = (uint8_t)rgb3[0];                          \
                    op[1] = (uint8_t)rgb3[1];                          \
                    op[2] = (uint8_t)rgb3[2];                          \
                } else {                                               \
                    op[0] = (uint8_t)px3[0];                           \
                    op[1] = (uint8_t)px3[1];                           \
                    op[2] = (uint8_t)px3[2];                           \
                }                                                      \
                op += 3;                                               \
                if (tp != NULL)                                        \
                    tp += 3;                                           \
            }                                                          \
        }                                                              \
        {                                                              \
            /* Undo the per-pixel lane rotation: after P               \
             * pixels xst0 holds lane (3P mod 4)'s state. */           \
            int rot = (int)(((size_t)tw * th * 3) & 3);                \
            st[rot] = xst0;                                            \
            st[(rot + 1) & 3] = xst1;                                  \
            st[(rot + 2) & 3] = xst2;                                  \
            st[(rot + 3) & 3] = xst3;                                  \
        }                                                              \
        *rptr_io = rptr;                                               \
        return 0;                                                      \
    }

DECODE_CODED_LOOP(decode_coded_mixed60_rgb, 0, 0, 0)
DECODE_CODED_LOOP(decode_coded_mixed60_ycocg, 0, 0, 1)
DECODE_CODED_LOOP(decode_coded_mixed60_gdiff, 0, 0, 2)
DECODE_CODED_LOOP(decode_coded_mixed60_rdiff, 0, 0, 3)
DECODE_CODED_LOOP(decode_coded_intra60_rgb, 1, 0, 0)
DECODE_CODED_LOOP(decode_coded_intra60_ycocg, 1, 0, 1)
DECODE_CODED_LOOP(decode_coded_intra60_gdiff, 1, 0, 2)
DECODE_CODED_LOOP(decode_coded_intra60_rdiff, 1, 0, 3)
DECODE_CODED_LOOP(decode_coded_inter60_rgb, 2, 0, 0)
DECODE_CODED_LOOP(decode_coded_inter60_ycocg, 2, 0, 1)
DECODE_CODED_LOOP(decode_coded_inter60_gdiff, 2, 0, 2)
DECODE_CODED_LOOP(decode_coded_inter60_rdiff, 2, 0, 3)
DECODE_CODED_LOOP(decode_coded_sparse60_rgb, 3, 0, 0)
DECODE_CODED_LOOP(decode_coded_sparse60_ycocg, 3, 0, 1)
DECODE_CODED_LOOP(decode_coded_sparse60_gdiff, 3, 0, 2)
DECODE_CODED_LOOP(decode_coded_sparse60_rdiff, 3, 0, 3)
DECODE_CODED_LOOP(decode_coded_mixed234_rgb, 0, 1, 0)
DECODE_CODED_LOOP(decode_coded_mixed234_ycocg, 0, 1, 1)
DECODE_CODED_LOOP(decode_coded_mixed234_gdiff, 0, 1, 2)
DECODE_CODED_LOOP(decode_coded_mixed234_rdiff, 0, 1, 3)
DECODE_CODED_LOOP(decode_coded_intra234_rgb, 1, 1, 0)
DECODE_CODED_LOOP(decode_coded_intra234_ycocg, 1, 1, 1)
DECODE_CODED_LOOP(decode_coded_intra234_gdiff, 1, 1, 2)
DECODE_CODED_LOOP(decode_coded_intra234_rdiff, 1, 1, 3)
DECODE_CODED_LOOP(decode_coded_inter234_rgb, 2, 1, 0)
DECODE_CODED_LOOP(decode_coded_inter234_ycocg, 2, 1, 1)
DECODE_CODED_LOOP(decode_coded_inter234_gdiff, 2, 1, 2)
DECODE_CODED_LOOP(decode_coded_inter234_rdiff, 2, 1, 3)
DECODE_CODED_LOOP(decode_coded_sparse234_rgb, 3, 1, 0)
DECODE_CODED_LOOP(decode_coded_sparse234_ycocg, 3, 1, 1)
DECODE_CODED_LOOP(decode_coded_sparse234_gdiff, 3, 1, 2)
DECODE_CODED_LOOP(decode_coded_sparse234_rdiff, 3, 1, 3)

/* Dispatch table [scheme][dom][mode] (v0.23): mode numbers
 * match the MODE template values (0 mixed, 1 intra, 2 inter,
 * 3 sparse). One indirect call per tile. */
typedef int (*decode_coded_fn)(tile_job *, const uint16_t *,
                               const uint32_t *, int16_t *,
                               uint32_t[4], const uint8_t **,
                               const uint8_t *);
static const decode_coded_fn decode_coded_table[2][4][4] = {
    {
        { decode_coded_mixed60_rgb, decode_coded_intra60_rgb, decode_coded_inter60_rgb, decode_coded_sparse60_rgb },
        { decode_coded_mixed60_ycocg, decode_coded_intra60_ycocg, decode_coded_inter60_ycocg, decode_coded_sparse60_ycocg },
        { decode_coded_mixed60_gdiff, decode_coded_intra60_gdiff, decode_coded_inter60_gdiff, decode_coded_sparse60_gdiff },
        { decode_coded_mixed60_rdiff, decode_coded_intra60_rdiff, decode_coded_inter60_rdiff, decode_coded_sparse60_rdiff },
    },
    {
        { decode_coded_mixed234_rgb, decode_coded_intra234_rgb, decode_coded_inter234_rgb, decode_coded_sparse234_rgb },
        { decode_coded_mixed234_ycocg, decode_coded_intra234_ycocg, decode_coded_inter234_ycocg, decode_coded_sparse234_ycocg },
        { decode_coded_mixed234_gdiff, decode_coded_intra234_gdiff, decode_coded_inter234_gdiff, decode_coded_sparse234_gdiff },
        { decode_coded_mixed234_rdiff, decode_coded_intra234_rdiff, decode_coded_inter234_rdiff, decode_coded_sparse234_rdiff },
    },
};

#undef DECODE_CODED_LOOP
#undef DECODE_CHANNEL

/* The decode loop is layout-sensitive (v0.21 measurement:
 * byte-identical code at a different function alignment ran
 * 3-6% slower on footage decode, paired A/B; pinning the
 * entry to a cache line restored parity). No semantic
 * effect. (v0.22 tried optimize("align-loops=32") on top:
 * pan decode gained further but all-intra footage decode
 * did not, so it was not kept.) */
static void ZVX_DECODE_ATTR decode_tile_job(void *arg)
{
    tile_job *job = (tile_job *)arg;
    const uint8_t *data = job->data;
    size_t len = job->len;
    uint32_t tw, th, n, ly;
    uint8_t flags;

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
        /* Raw pixels (always packed RGB); the transform bits
         * and reserved bits must be zero. */
        if (flags != 0x01 || len != 9 + n)
            return;
        for (ly = 0; ly < th; ly++) {
            memcpy(job->rgb +
                       ((size_t)(job->ty0 + ly) * job->w + job->tx0) * 3,
                   data + 9 + (size_t)ly * tw * 3, (size_t)tw * 3);
        }
        job->result = 0;
        return;
    }
    if (flags & (uint8_t)~0x06u)
        return;

    /* Coded: bits 1..2 select the transform; the body is one
     * interleaved 4-state context-adaptive rANS stream
     * against the frame's pooled tables for that transform
     * (parsed once by the frame decoder). A transform absent
     * from the mask is corrupt. */
    {
        int dom = (flags >> 1) & 0x03;
        const uint16_t *stab = job->stab[dom];
        const uint32_t *fc = job->fc[dom];
        int16_t *trec = NULL;
        int16_t *trec_owned = NULL; /* per-tile malloc fallback */
        /* Four interleaved rANS lane states (symbol i in tile
         * raster order uses lane i & 3) sharing one forward
         * renorm byte pointer. The 16-byte header holds the
         * four final lane states; each must be in [2^23, 2^31)
         * (a lane with no symbols stores exactly 2^23). */
        uint32_t st[4];
        const uint8_t *rptr, *rend;
        int li;

        if (stab == NULL || fc == NULL)
            return;
        if (len - 9 < 16)
            return;
        for (li = 0; li < 4; li++) {
            st[li] = read_u32le(data + 9 + 4 * li);
            if (st[li] < ZVX_RANS_L || st[li] >= (1u << 31))
                return;
        }
        rptr = data + 9 + 16;
        rend = data + len;

        /* One block-mode scan per tile (v0.23; v0.22 scanned
         * twice -- once for need_trec, once for dispatch):
         * it decides both the loop instantiation and whether
         * trec is needed (an intra pixel reads it; all-inter
         * tiles never do, keyframes are all-intra). Same
         * tile_mode and need_trec values as the two scans. */
        {
            int tile_mode = 1, rc;
            if (job->ref != NULL && job->modes != NULL) {
                uint32_t bw2 = (job->w + BLOCK_SIZE - 1) /
                               BLOCK_SIZE;
                uint32_t bx0 = job->tx0 / BLOCK_SIZE;
                uint32_t bx1 = (job->tx0 + tw - 1) / BLOCK_SIZE;
                uint32_t by0 = job->ty0 / BLOCK_SIZE;
                uint32_t by1 = (job->ty0 + th - 1) / BLOCK_SIZE;
                uint32_t bx2, by2;
                int any_inter = 0, any_intra = 0;
                uint32_t n_inter = 0, n_blocks = 0;
                for (by2 = by0; by2 <= by1; by2++)
                    for (bx2 = bx0; bx2 <= bx1; bx2++) {
                        n_blocks++;
                        if (job->modes[(size_t)by2 * bw2 + bx2] != 0) {
                            any_inter = 1;
                            n_inter++;
                        } else {
                            any_intra = 1;
                        }
                    }
                /* Mixed tiles with few inter blocks (real
                 * footage is ~99.9% intra) take the sparse
                 * loop; inter-heavy mixed tiles take the
                 * block-run loop. */
                tile_mode = !any_inter ? 1
                            : !any_intra ? 2
                            : n_inter * 4 < n_blocks ? 3
                                                     : 0;
            }
            if (dom != DOM_RGB && tile_mode != 2) {
                trec = job->trec;
                if (trec == NULL) {
                    /* No arena slot: the frame is over the
                     * arena pixel cap, or the arena trec
                     * allocation failed. Fall back to the
                     * per-tile allocation (at most one
                     * 512x512 tile), freed below. */
                    trec = (int16_t *)malloc(
                        (size_t)n * sizeof(int16_t));
                    if (trec == NULL)
                        return;
                    trec_owned = trec;
                }
            }
            rc = decode_coded_table[job->scheme ? 1 : 0][dom]
                                   [tile_mode](
                job, stab, fc, trec, st, &rptr, rend);
            if (rc != 0)
                goto coded_fail;
        }
        /* Finish: every lane back at the initial state (an
         * empty lane never left it) and every renorm byte
         * consumed; anything else is corrupt. */
        if (st[0] != ZVX_RANS_L || st[1] != ZVX_RANS_L ||
            st[2] != ZVX_RANS_L || st[3] != ZVX_RANS_L ||
            rptr != rend)
            goto coded_fail;
        free(trec_owned);
        job->result = 0;
        return;
    coded_fail:
        free(trec_owned);
        return;
    }
}

/* ------------------------------------------------------------------ */
/* Threading.                                                         */
/*                                                                    */
/* The mode decision, tile phase A, tile phase B and tile decode    */
/* are embarrassingly parallel (each job reads shared inputs and   */
/* writes only its own outputs); serial pooling/assembly keeps the  */
/* output byte-identical for any thread count. ZVX_THREADS caps    */
/* the thread count (1..64, default min(16, 2 * online CPUs); */
/* an out-of-range or          */
/* unparsable value is ignored).                                    */
/* ------------------------------------------------------------------ */

static long thread_count(void)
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

typedef struct {
    char *jobs;
    size_t job_size;
    size_t count;
    _Atomic size_t *next;
    void (*fn)(void *);
} parallel_arg;

static void *parallel_thread(void *arg)
{
    parallel_arg *a = (parallel_arg *)arg;
    size_t i;
    while ((i = atomic_fetch_add_explicit(a->next, 1,
                                          memory_order_relaxed)) <
           a->count)
        a->fn(a->jobs + i * a->job_size);
    return NULL;
}

/* Run fn over njobs job structs of job_size bytes, threaded
 * when useful; a thread that fails to start runs its share
 * serially. */
static void parallel_jobs(void *jobs, size_t job_size, size_t njobs,
                          void (*fn)(void *))
{
    long max_threads = thread_count();
    size_t t, i;

    if (njobs <= 1 || max_threads <= 1) {
        for (i = 0; i < njobs; i++)
            fn((char *)jobs + i * job_size);
        return;
    }
    t = njobs < (size_t)max_threads ? njobs : (size_t)max_threads;
    _Atomic size_t next = 0;
    {
        /* Stack arrays (v0.20): thread_count caps t at 64. */
        pthread_t threads[64];
        parallel_arg args[64];
        int alive[64] = { 0 };
        for (i = 0; i < t; i++) {
            args[i].jobs = (char *)jobs;
            args[i].job_size = job_size;
            args[i].next = &next;
            args[i].count = njobs;
            args[i].fn = fn;
            if (pthread_create(&threads[i], NULL, parallel_thread,
                               &args[i]) == 0)
                alive[i] = 1;
        }
        for (i = 0; i < t; i++) {
            if (alive[i]) {
                pthread_join(threads[i], NULL);
            } else {
                size_t j;
                while ((j = atomic_fetch_add_explicit(
                        &next, 1,
                        memory_order_relaxed)) < njobs)
                    fn((char *)jobs + j * job_size);
            }
        }
    }
}

/* One block's mode decision: intra vs inter, writing its own
 * modes/mvs entries. Shared by the serial and threaded paths.
 * v0.15: decided by entropy-approx cost in both colour
 * domains (block_cost_intra_y/rgb, block_cost_inter), not SAD.
 * tframe is the current frame in YCoCg, or NULL on allocation
 * failure, which falls back to the v8 SAD decision. */
/* Entry aligned(64) (v0.24), as tile_residuals/decode
 * already were: the inlined motion search + entropy
 * costing loop is layout-sensitive. No semantic effect. */
static void ZVX_ALIGNED64 mode_decide_block(const uint8_t *rgb, const uint8_t *ref,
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

    /* Entropy decision (v0.15), exact reorder (v018-speed
     * prototype, with the skip rule and strict comparison
     * preserved exactly): cost the YCoCg intra domain only
     * first. If it is under the skip threshold the v10
     * decision (skip when min(RGB, YCoCg) <= ENT_SKIP_COST)
     * is intra. Otherwise search and cost inter against the
     * YCoCg cost: block_cost_inter is exact against its
     * limit, so if inter cannot beat YCoCg it cannot beat
     * min(RGB, YCoCg) either and the RGB intra cost is
     * skipped entirely. Only when inter beats YCoCg is RGB
     * costed, aborting above both the skip threshold and
     * the reported inter cost + lambda: past that abort the
     * block is inter for certain (RGB > skip, and RGB >
     * reported + lambda >= true inter + lambda). Below the
     * abort the RGB cost is exact; if it is at or under the
     * skip threshold the decision is intra, else the exact
     * inter min over both domains decides (rare branch --
     * block_cost_inter may overstate the true min when its
     * first domain finishes under the limit). Every outcome
     * equals costing both intra domains up front. */
    {
        uint32_t x0 = bx * BLOCK_SIZE, y0 = by * BLOCK_SIZE;
        uint32_t x1 = x0 + BLOCK_SIZE < w ? x0 + BLOCK_SIZE : w;
        uint32_t y1 = y0 + BLOCK_SIZE < ty0 + th
                          ? y0 + BLOCK_SIZE
                          : ty0 + th;
        uint32_t cost_y = block_cost_intra_y(tframe, w, x0, x1,
                                             y0, y1, tx0, ty0,
                                             UINT32_MAX);
        uint32_t cost_inter, cost_rgb, rgb_limit;
        (void)tw;
        if (cost_y <= ENT_SKIP_COST)
            return;
        (void)motion_search(rgb, ref, w, h, bx, by, &mx, &my);
        cost_inter = block_cost_inter(
            rgb, tframe, ref, w, h, bx, by, mx, my,
            cost_y - ENT_INTER_LAMBDA);
        if (cost_inter + ENT_INTER_LAMBDA >= cost_y)
            return; /* intra: min(RGB,Y) <= Y <= inter+lambda */
        rgb_limit = cost_inter + ENT_INTER_LAMBDA + 1;
        if (rgb_limit < ENT_SKIP_COST + 1)
            rgb_limit = ENT_SKIP_COST + 1;
        cost_rgb = block_cost_intra_rgb(rgb, w, x0, x1, y0, y1,
                                        tx0, ty0, rgb_limit);
        if (cost_rgb >= rgb_limit) {
            modes[blk] = 1;
            mvs[blk * 2] = (int16_t)mx;
            mvs[blk * 2 + 1] = (int16_t)my;
        } else if (cost_rgb > ENT_SKIP_COST) {
            uint32_t exact_inter = block_cost_inter_domain(
                rgb, tframe, ref, w, h, x0, x1, y0, y1, mx, my,
                0, UINT32_MAX);
            uint32_t other = block_cost_inter_domain(
                rgb, tframe, ref, w, h, x0, x1, y0, y1, mx, my,
                1, exact_inter);
            if (other < exact_inter)
                exact_inter = other;
            if (exact_inter + ENT_INTER_LAMBDA < cost_rgb) {
                modes[blk] = 1;
                mvs[blk * 2] = (int16_t)mx;
                mvs[blk * 2 + 1] = (int16_t)my;
            }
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
    long max_threads = thread_count();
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
        /* Stack arrays (v0.20): thread_count caps t at 64. */
        pthread_t threads[64];
        mode_thread_arg args[64];
        int alive[64] = { 0 };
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
    }
}

/* ------------------------------------------------------------------ */
/* Frame encode / decode.                                             */
/*                                                                    */
/* Scratch reuse (v0.20): the big per-frame/per-tile buffers       */
/* (packed symbols, histograms, pooled tables, tile scratch,       */
/* decode tables, trec) used to be malloc/calloc'd and freed       */
/* every frame -- several MB of fresh mmap pages per frame,       */
/* paid for in minor faults and kernel zeroing. They now live      */
/* in a frame arena: a set of grow-only buffers retained in        */
/* thread-local storage of the calling thread and reused           */
/* across frames. Tile workers only receive pointers into the      */
/* arena, so no worker thread owns (or leaks) scratch.             */
/*                                                                    */
/* Safety rules:                                                     */
/* - A busy flag per direction makes the arena non-reentrant:      */
/*   a nested encode (or decode) on the same thread, and any       */
/*   frame over ARENA_MAX_PIXELS, falls back to a stack-local      */
/*   arena whose buffers are malloc'd and freed exactly as         */
/*   before, bounding retained memory. Buffers only grow, so      */
/*   the retained worst case sums per-buffer maxima that can      */
/*   come from different at-cap geometries (e.g. the 32-tile      */
/*   histogram slots of a 16384x128 frame): roughly 95 MB         */
/*   encode / 25 MB decode; a 720p-only thread retains roughly    */
/*   38/17 MB. Concurrent calls on different threads each have    */
/*   their own arena.                                               */
/* - Buffers only grow (free + malloc when a bigger frame          */
/*   arrives); a failed grow leaves the slot empty and the          */
/*   caller takes its existing OOM path. A cached arena is         */
/*   retained for the life of its thread and freed by a            */
/*   pthread-key destructor at thread exit -- the usual            */
/*   scratch-cache tradeoff, bounded by the pixel cap.              */
/* - Every buffer is fully rewritten or explicitly memset          */
/*   where it is read, exactly where calloc/zeroing mattered        */
/*   before, with two argued exceptions: packed_fc / fc            */
/*   entries for absent symbols keep stale values, but encode       */
/*   only reads entries for symbols it emitted (present by          */
/*   construction, freq > 0) and decode only reads fc for the       */
/*   symbol stab produced (present, or symbol 0 of an empty          */
/*   context whose fc entry is explicitly zeroed).                  */
/* ------------------------------------------------------------------ */

#define ARENA_MAX_PIXELS 2097152u /* 2048x1024 */

typedef struct {
    void *p;
    size_t cap;
} scratch_buf;

static void *scratch_get(scratch_buf *b, size_t need)
{
    if (b->cap < need) {
        free(b->p);
        b->p = malloc(need);
        b->cap = b->p != NULL ? need : 0;
    }
    return b->p;
}

typedef struct {
    int busy;
    scratch_buf tframe, modes, mvs, jobs, scratch, packed,
        counts, counts60_tile, counts60;
    scratch_buf pool[ZVX_NDOM], freq[ZVX_NDOM],
        freq60[ZVX_NDOM], pfc[ZVX_NDOM];
} enc_arena;

typedef struct {
    int busy;
    scratch_buf modes, mvs, jobs, trec;
    scratch_buf stab[ZVX_NDOM], fc[ZVX_NDOM];
} dec_arena;

static void enc_arena_free(enc_arena *a)
{
    int dom;
    free(a->tframe.p);
    free(a->modes.p);
    free(a->mvs.p);
    free(a->jobs.p);
    free(a->scratch.p);
    free(a->packed.p);
    free(a->counts.p);
    free(a->counts60_tile.p);
    free(a->counts60.p);
    for (dom = 0; dom < ZVX_NDOM; dom++) {
        free(a->pool[dom].p);
        free(a->freq[dom].p);
        free(a->freq60[dom].p);
        free(a->pfc[dom].p);
    }
}

static void dec_arena_free(dec_arena *a)
{
    int dom;
    free(a->modes.p);
    free(a->mvs.p);
    free(a->jobs.p);
    free(a->trec.p);
    for (dom = 0; dom < ZVX_NDOM; dom++) {
        free(a->stab[dom].p);
        free(a->fc[dom].p);
    }
}

/* The cached arenas live in pthread keys with destructors
 * (not plain _Thread_local) so a thread that encoded or
 * decoded and then exits frees its arena instead of leaking
 * it -- thread pools that churn threads would otherwise leak
 * one arena per thread. The destructor runs at thread exit;
 * busy can only be set while that thread is inside a frame
 * call, so it never fires mid-frame. */
static pthread_key_t enc_arena_key;
static int enc_arena_key_ok;
static pthread_once_t enc_arena_once = PTHREAD_ONCE_INIT;
static pthread_key_t dec_arena_key;
static int dec_arena_key_ok;
static pthread_once_t dec_arena_once = PTHREAD_ONCE_INIT;

static void enc_arena_dtor(void *p)
{
    enc_arena_free((enc_arena *)p);
    free(p);
}

static void dec_arena_dtor(void *p)
{
    dec_arena_free((dec_arena *)p);
    free(p);
}

static void enc_arena_key_init(void)
{
    enc_arena_key_ok =
        pthread_key_create(&enc_arena_key, enc_arena_dtor) == 0;
}

static void dec_arena_key_init(void)
{
    dec_arena_key_ok =
        pthread_key_create(&dec_arena_key, dec_arena_dtor) == 0;
}

/* This thread's cached arena, created on first use; NULL on
 * allocation failure (caller falls back to a local arena). */
static enc_arena *enc_arena_cached(void)
{
    enc_arena *a;
    pthread_once(&enc_arena_once, enc_arena_key_init);
    if (!enc_arena_key_ok)
        return NULL; /* caller uses a local arena */
    a = (enc_arena *)pthread_getspecific(enc_arena_key);
    if (a == NULL) {
        a = (enc_arena *)calloc(1, sizeof(enc_arena));
        if (a != NULL &&
            pthread_setspecific(enc_arena_key, a) != 0) {
            free(a);
            a = NULL;
        }
    }
    return a;
}

static dec_arena *dec_arena_cached(void)
{
    dec_arena *a;
    pthread_once(&dec_arena_once, dec_arena_key_init);
    if (!dec_arena_key_ok)
        return NULL; /* caller uses a local arena */
    a = (dec_arena *)pthread_getspecific(dec_arena_key);
    if (a == NULL) {
        a = (dec_arena *)calloc(1, sizeof(dec_arena));
        if (a != NULL &&
            pthread_setspecific(dec_arena_key, a) != 0) {
            free(a);
            a = NULL;
        }
    }
    return a;
}

/* Cost table and context map, built once (v0.20: was 4096
 * log2 evaluations per encoded frame). Values identical. */
static uint32_t cost_bits[4097];
static uint8_t ctxmap234[ZVX_NCTX234];
static pthread_once_t tables_once = PTHREAD_ONCE_INIT;

static void tables_init(void)
{
    int f;
    /* bits[f] = round((12 - log2 f) * 65536). */
    cost_bits[0] = 0;
    for (f = 1; f <= 4096; f++)
        cost_bits[f] =
            (uint32_t)llround((12.0 - log2((double)f)) *
                              (double)COST_SCALE);
    build_ctx234_to_60(ctxmap234);
}

size_t zvx_codec12_encode_frame(const uint8_t *rgb, const uint8_t *ref,
                               int keyframe, uint32_t w, uint32_t h,
                               uint8_t *out, size_t out_cap)
{
    int predicted, scheme = 0, dom;
    uint32_t bw, bh, nblocks;
    uint8_t *modes = NULL;
    int16_t *mvs = NULL;
    size_t pos = 0, need, ntiles, t;
    uint32_t ty, tx;
    tile_enc_job *jobs = NULL;
    uint32_t *pool[ZVX_NDOM] = { NULL, NULL, NULL, NULL };
    uint16_t *freq[ZVX_NDOM] = { NULL, NULL, NULL, NULL };
    uint16_t *freq60[ZVX_NDOM] = { NULL, NULL, NULL, NULL };
    uint16_t *freq_used[ZVX_NDOM] = { NULL, NULL, NULL, NULL };
    uint32_t *packed_fc[ZVX_NDOM] = { NULL, NULL, NULL, NULL };
    int present[ZVX_NDOM] = { 0, 0, 0, 0 };
    size_t result = 0;
    enc_arena local_arena;
    enc_arena *arena;
    int arena_cached = 0;

    if (rgb == NULL || out == NULL || !dims_valid(w, h))
        return 0;
    need = zvx_codec12_max_size(w, h);
    if (need == 0 || out_cap < need)
        return 0;

    memset(&local_arena, 0, sizeof(local_arena));
    arena = &local_arena;
    if ((size_t)w * h <= ARENA_MAX_PIXELS) {
        enc_arena *cached = enc_arena_cached();
        if (cached != NULL && !cached->busy) {
            arena = cached;
            arena->busy = 1;
            arena_cached = 1;
        }
    }
    pthread_once(&tables_once, tables_init);

    predicted = (!keyframe && ref != NULL);
    bw = (w + BLOCK_SIZE - 1) / BLOCK_SIZE;
    bh = (h + BLOCK_SIZE - 1) / BLOCK_SIZE;
    nblocks = bw * bh;
    ntiles = (size_t)tile_cols(w) * tile_rows(h);

    if (predicted) {
        int16_t *tframe = (int16_t *)scratch_get(
            &arena->tframe, (size_t)w * h * 3 * sizeof(int16_t));
        modes = (uint8_t *)scratch_get(&arena->modes, nblocks);
        mvs = (int16_t *)scratch_get(
            &arena->mvs, (size_t)nblocks * 2 * sizeof(int16_t));
        if (modes == NULL || mvs == NULL)
            goto done;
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
    }

    /* Phase A jobs and their arena slots. Packed-symbol
     * slots are sized by each tile's own n (the tiles
     * partition the frame, so the slots sum to w*h*3 -- a
     * largest-tile stride would nearly double this on
     * geometries like 513x4088). Scratch slots are
     * 48 + 2*n bytes (even, so the tcur overlay stays
     * int16-aligned; the rANS stream needs 9 + 2*n + 32). */
    {
        uint8_t *scratch;
        uint32_t *packed_all, *counts_all, *counts60_all;
        size_t off = 0, poff = 0;

        jobs = (tile_enc_job *)scratch_get(
            &arena->jobs, ntiles * sizeof(tile_enc_job));
        scratch = (uint8_t *)scratch_get(
            &arena->scratch, ntiles * 48 + (size_t)w * h * 3 * 2);
        packed_all = (uint32_t *)scratch_get(
            &arena->packed,
            (size_t)w * h * 3 * sizeof(uint32_t));
        counts_all = (uint32_t *)scratch_get(
            &arena->counts, ntiles * (size_t)ZVX_NCTX234 * 1024 *
                                sizeof(uint32_t));
        /* The small-tile costing slot is only needed when
         * some tile is <= 8192 pixels (the corner tile has
         * both minimum dimensions). */
        {
            uint32_t min_tw = w % TILE_SIZE ? w % TILE_SIZE
                                            : TILE_SIZE;
            uint32_t min_th = h % TILE_SIZE ? h % TILE_SIZE
                                            : TILE_SIZE;
            if ((size_t)min_tw * min_th <= 8192)
                counts60_all = (uint32_t *)scratch_get(
                    &arena->counts60_tile,
                    ntiles * (size_t)ZVX_NCTX60 * 1024 *
                        sizeof(uint32_t));
            else
                counts60_all = NULL;
            if (jobs == NULL || scratch == NULL ||
                packed_all == NULL || counts_all == NULL ||
                ((size_t)min_tw * min_th <= 8192 &&
                 counts60_all == NULL))
                goto done;
        }
        memset(jobs, 0, ntiles * sizeof(tile_enc_job));
        t = 0;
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
                jobs[t].bits = cost_bits;
                jobs[t].ctxmap = ctxmap234;
                jobs[t].packed = packed_all + poff;
                poff += (size_t)tw * th * 3;
                jobs[t].counts =
                    counts_all +
                    t * ((size_t)ZVX_NCTX234 * 1024);
                jobs[t].counts60 =
                    counts60_all != NULL
                        ? counts60_all +
                              t * ((size_t)ZVX_NCTX60 * 1024)
                        : NULL;
                jobs[t].scratch = scratch + off;
                off += 48 + (size_t)tw * th * 3 * 2;
                t++;
            }
        }
    }
    parallel_jobs(jobs, sizeof(tile_enc_job), ntiles, tile_phase_a);
    for (t = 0; t < ntiles; t++)
        if (jobs[t].failed)
            goto done;

    /* Pool the tile histograms per transform. */
    for (t = 0; t < ntiles; t++) {
        int d = jobs[t].dom;
        size_t i, total = (size_t)ZVX_NCTX234 * 1024;
        if (pool[d] == NULL) {
            pool[d] = (uint32_t *)scratch_get(
                &arena->pool[d], total * sizeof(uint32_t));
            if (pool[d] == NULL)
                goto done;
            memset(pool[d], 0, total * sizeof(uint32_t));
            present[d] = 1;
        }
        for (i = 0; i < total; i++)
            pool[d][i] += jobs[t].counts[i];
    }

    /* Choose the context scheme by exact pooled costing:
     * quantized cross-entropy plus exact table bytes, summed
     * over the transforms present; ties go to 60. The
     * normalized frequencies of BOTH schemes are captured
     * during costing (v0.20), so the winner needs no second
     * derive/normalize pass -- the values are the same ones
     * the old normalize phase recomputed. */
    {
        uint64_t cost60 = 0, cost234 = 0;
        /* The 60 scheme is optional: if its scratch cannot
         * be allocated, cost and pick 234 only instead of
         * failing the encode. */
        int scheme60_ok = 1;
        uint32_t *counts60 = (uint32_t *)scratch_get(
            &arena->counts60,
            (size_t)ZVX_NCTX60 * 1024 * sizeof(uint32_t));
        if (counts60 == NULL)
            scheme60_ok = 0;
        for (dom = 0; dom < ZVX_NDOM; dom++) {
            uint64_t c;
            if (!present[dom])
                continue;
            freq[dom] = (uint16_t *)scratch_get(
                &arena->freq[dom],
                (size_t)ZVX_NCTX234 * dom_nsyms(dom) *
                    sizeof(uint16_t));
            if (freq[dom] == NULL)
                goto done;
            if (scheme60_ok) {
                freq60[dom] = (uint16_t *)scratch_get(
                    &arena->freq60[dom],
                    (size_t)ZVX_NCTX60 * dom_nsyms(dom) *
                        sizeof(uint16_t));
                if (freq60[dom] == NULL)
                    scheme60_ok = 0;
            }
            if (scheme60_ok)
                /* Zeroed here; the 234 costing accumulates
                 * the derived 60 counts into it (v0.21). */
                memset(counts60, 0,
                       (size_t)ZVX_NCTX60 * 1024 *
                           sizeof(uint32_t));
            c = exact_cost_counts(
                pool[dom], ZVX_NCTX234, dom_nsyms(dom),
                cost_bits, freq[dom],
                scheme60_ok ? counts60 : NULL, ctxmap234);
            if (c == UINT64_MAX)
                goto done;
            cost234 += c;
            if (!scheme60_ok)
                continue;
            c = exact_cost_counts(counts60, ZVX_NCTX60,
                                  dom_nsyms(dom), cost_bits,
                                  freq60[dom], NULL, NULL);
            if (c == UINT64_MAX)
                goto done;
            cost60 += c;
        }
        scheme = (!scheme60_ok || cost234 < cost60) ? 1 : 0;
    }

    /* Pack the chosen scheme's frequencies for the rANS
     * encode loop. Only present symbols are written (v0.20);
     * absent entries keep stale values and are never read
     * (phase B only looks up symbols the tile emitted). */
    {
        int nctx = scheme ? ZVX_NCTX234 : ZVX_NCTX60;
        for (dom = 0; dom < ZVX_NDOM; dom++) {
            int c, s;
            if (!present[dom])
                continue;
            freq_used[dom] = scheme ? freq[dom] : freq60[dom];
            packed_fc[dom] = (uint32_t *)scratch_get(
                &arena->pfc[dom],
                (size_t)nctx * 1024 * sizeof(uint32_t));
            if (packed_fc[dom] == NULL)
                goto done;
            for (c = 0; c < nctx; c++) {
                const uint16_t *frow =
                    freq_used[dom] + (size_t)c * dom_nsyms(dom);
                uint32_t *pfc = packed_fc[dom] + ((size_t)c << 10);
                uint32_t run = 0;
                for (s = 0; s < dom_nsyms(dom); s++) {
                    uint16_t fv = frow[s];
                    if (fv != 0) {
                        pfc[s] = (uint32_t)fv | (run << 13);
                        run += fv;
                    }
                }
            }
        }
    }

    /* Phase B: raw decision + rANS encode per tile. */
    for (t = 0; t < ntiles; t++) {
        jobs[t].packed_fc = packed_fc[jobs[t].dom];
        jobs[t].scheme = scheme;
    }
    parallel_jobs(jobs, sizeof(tile_enc_job), ntiles, tile_phase_b);
    for (t = 0; t < ntiles; t++)
        if (jobs[t].failed)
            goto done;

    /* Assembly: header, mode/MV section, transform mask,
     * pooled tables (only transforms with a coded tile),
     * tiles in raster order. */
    write_u32le(out, w);
    write_u32le(out + 4, h);
    out[8] = (uint8_t)((predicted ? 0x01 : 0x00) |
                       (scheme ? 0x02 : 0x00));
    pos = 9;

    if (predicted) {
        /* Mode/MV section, identical to v9/v10. */
        size_t blk, ninter = 0, mode_bytes, same_bytes;
        for (blk = 0; blk < nblocks; blk++)
            if (modes[blk] != 0)
                ninter++;
        mode_bytes = (nblocks + 7) / 8;
        same_bytes = (ninter + 7) / 8;
        if (pos + mode_bytes + same_bytes > out_cap)
            goto done;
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
        for (blk = 0; blk < nblocks; blk++) {
            uint32_t bx, by;
            int pmx, pmy, same;
            if (modes[blk] == 0)
                continue;
            bx = (uint32_t)(blk % bw);
            by = (uint32_t)(blk / bw);
            mv_predictor(modes, mvs, bw, bx, by, &pmx, &pmy);
            same = (mvs[blk * 2] == pmx &&
                    mvs[blk * 2 + 1] == pmy);
            if (!same) {
                if (write_uvarint(out, out_cap, &pos,
                                  zigzag(mvs[blk * 2] - pmx)) != 0 ||
                    write_uvarint(out, out_cap, &pos,
                                  zigzag(mvs[blk * 2 + 1] - pmy)) != 0)
                    goto done;
            }
        }
    }

    {
        int nctx = scheme ? ZVX_NCTX234 : ZVX_NCTX60;
        int coded_dom[ZVX_NDOM] = { 0, 0, 0, 0 };
        uint8_t mask = 0;
        size_t tables_len = 0;
        int c, s;

        for (t = 0; t < ntiles; t++)
            if (!jobs[t].raw)
                coded_dom[jobs[t].dom] = 1;
        for (dom = 0; dom < ZVX_NDOM; dom++) {
            if (!coded_dom[dom])
                continue;
            mask |= (uint8_t)(1u << dom);
            for (c = 0; c < nctx; c++)
                tables_len += table_coded_len(
                    freq_used[dom] + (size_t)c * dom_nsyms(dom),
                    dom_nsyms(dom));
        }
        if (pos + 1 + tables_len > out_cap)
            goto done;
        out[pos++] = mask;
        for (dom = 0; dom < ZVX_NDOM; dom++) {
            if (!coded_dom[dom])
                continue;
            for (c = 0; c < nctx; c++) {
                const uint16_t *frow =
                    freq_used[dom] + (size_t)c * dom_nsyms(dom);
                /* Present-symbol list in one scan (v0.20):
                 * count and entries come from the same pass. */
                uint16_t present_syms[ZVX_SYMS_YCOCG];
                int npresent = 0, j;
                int prev = -1;
                bit_writer bw2;
                for (s = 0; s < dom_nsyms(dom); s++)
                    if (frow[s] != 0)
                        present_syms[npresent++] = (uint16_t)s;
                if (write_uvarint(out, out_cap, &pos,
                                  (uint32_t)npresent) != 0)
                    goto done;
                bw2.buf = out + pos;
                bw2.byte_pos = 0;
                bw2.acc = 0;
                bw2.acc_bits = 0;
                for (j = 0; j < npresent; j++) {
                    s = present_syms[j];
                    bw_put_eg(&bw2, (uint32_t)(s - prev - 1));
                    bw_put_eg(&bw2, (uint32_t)frow[s] - 1u);
                    prev = s;
                }
                pos += bw_finish(&bw2);
            }
        }
    }

    for (t = 0; t < ntiles; t++) {
        if (pos + 4 + jobs[t].len > out_cap)
            goto done;
        write_u32le(out + pos, (uint32_t)jobs[t].len);
        memcpy(out + pos + 4, jobs[t].scratch, jobs[t].len);
        pos += 4 + jobs[t].len;
    }
    result = pos;

done:
    if (arena_cached)
        arena->busy = 0;
    else
        enc_arena_free(arena);
    return result;
}

int zvx_codec12_decode_frame(const uint8_t *data, size_t len,
                            const uint8_t *ref, uint8_t *rgb,
                            uint32_t w, uint32_t h)
{
    uint32_t pw, ph;
    int predicted, scheme, dom;
    size_t pos = 9;
    uint32_t bw, bh, nblocks;
    uint8_t *modes = NULL;
    int16_t *mvs = NULL;
    tile_job *jobs = NULL;
    uint16_t *stab[ZVX_NDOM] = { NULL, NULL, NULL, NULL };
    uint32_t *fc[ZVX_NDOM] = { NULL, NULL, NULL, NULL };
    size_t ntiles, t = 0;
    uint32_t ty, tx;
    int rc = -1;
    int have_trec = 0;
    dec_arena local_arena;
    dec_arena *arena;
    int arena_cached = 0;

    if (data == NULL || rgb == NULL || !dims_valid(w, h) || len < 9)
        return -1;
    pw = read_u32le(data);
    ph = read_u32le(data + 4);
    if (pw != w || ph != h)
        return -1;
    predicted = (data[8] & 0x01) != 0;
    scheme = (data[8] & 0x02) != 0;
    if ((data[8] & 0xfc) != 0)
        return -1;
    if (predicted && ref == NULL)
        return -1;

    memset(&local_arena, 0, sizeof(local_arena));
    arena = &local_arena;
    if ((size_t)w * h <= ARENA_MAX_PIXELS) {
        dec_arena *cached = dec_arena_cached();
        if (cached != NULL && !cached->busy) {
            arena = cached;
            arena->busy = 1;
            arena_cached = 1;
        }
    }

    bw = (w + BLOCK_SIZE - 1) / BLOCK_SIZE;
    bh = (h + BLOCK_SIZE - 1) / BLOCK_SIZE;
    nblocks = bw * bh;

    if (predicted) {
        /* Mode/MV section, identical to v9/v10. */
        size_t blk, ninter = 0, mode_bytes, same_bytes;
        const uint8_t *mode_bits, *same_bits;
        size_t inter_idx = 0;
        modes = (uint8_t *)scratch_get(&arena->modes, nblocks);
        mvs = (int16_t *)scratch_get(
            &arena->mvs, (size_t)nblocks * 2 * sizeof(int16_t));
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
                 * [-130, 130] (zigzag <= 260). */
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

    /* Transform mask + pooled tables, parsed once and shared
     * read-only across the tile threads. stab maps (ctx,
     * slot) -> symbol; fc packs freq | cum << 13 at a padded
     * stride of 1024. Both are built directly while parsing
     * the Exp-Golomb entries (symbol order, so cum is the
     * running sum). An empty context gets a zeroed stab row
     * and fc[..][0] = 0, so decoding from it fails on the
     * zero frequency. fc entries for absent symbols keep
     * stale arena values and are never read: stab only
     * yields present symbols (or 0 in an empty context). */
    if (pos >= len)
        goto done;
    {
        uint8_t mask = data[pos++];
        int nctx = scheme ? ZVX_NCTX234 : ZVX_NCTX60;
        int c, e;
        if (mask & (uint8_t)~0x0fu)
            goto done;
        have_trec = (mask & 0x0eu) != 0;
        for (dom = 0; dom < ZVX_NDOM; dom++) {
            int nsyms;
            if ((mask & (1u << dom)) == 0)
                continue;
            nsyms = dom_nsyms(dom);
            stab[dom] = (uint16_t *)scratch_get(
                &arena->stab[dom],
                (size_t)nctx * ZVX_RANS_PROB_SIZE *
                    sizeof(uint16_t));
            fc[dom] = (uint32_t *)scratch_get(
                &arena->fc[dom],
                (size_t)nctx * 1024 * sizeof(uint32_t));
            if (stab[dom] == NULL || fc[dom] == NULL)
                goto done;
            for (c = 0; c < nctx; c++) {
                uint32_t count, sum = 0;
                int prev = -1;
                bit_reader br;
                uint16_t *stab_c =
                    stab[dom] + (size_t)c * ZVX_RANS_PROB_SIZE;
                uint32_t *fc_c = fc[dom] + ((size_t)c << 10);
                if (read_uvarint(data, len, &pos, &count) != 0)
                    goto done;
                if (count > (uint32_t)nsyms)
                    goto done;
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
                        goto done;
                    sym = prev + 1 + (int)gap;
                    f = fm1 + 1u;
                    if (sym >= nsyms || f > ZVX_RANS_PROB_SIZE)
                        goto done;
                    if (sum + f > ZVX_RANS_PROB_SIZE)
                        goto done;
                    fc_c[sym] = f | (sum << 13);
                    for (slot = sum; slot < sum + f; slot++)
                        stab_c[slot] = (uint16_t)sym;
                    sum += f;
                    prev = sym;
                }
                pos = br_finish(&br);
                if (pos == 0)
                    goto done;
                if (count > 0) {
                    if (sum != ZVX_RANS_PROB_SIZE)
                        goto done;
                } else {
                    memset(stab_c, 0,
                           (size_t)ZVX_RANS_PROB_SIZE *
                               sizeof(uint16_t));
                    fc_c[0] = 0;
                }
            }
        }
    }

    ntiles = (size_t)tile_cols(w) * tile_rows(h);
    {
        int16_t *trec_all = NULL;
        size_t toff = 0;

        jobs = (tile_job *)scratch_get(
            &arena->jobs, ntiles * sizeof(tile_job));
        if (jobs == NULL)
            goto done;
        /* trec slots only when a coded tile can be in a
         * non-RGB transform (RGB/raw tiles never touch it)
         * and the frame is at or under the arena pixel cap:
         * the mask bit alone must not trigger a frame-sized
         * allocation for a huge frame before any tile is
         * validated. Slots are sized by each tile's own n
         * (summing to w*h*3). Over the cap, or if this
         * allocation fails, trec_all stays NULL and each
         * tile that needs trec mallocs its own (the
         * pre-v0.20 behavior), so neither case fails the
         * decode here. */
        if (have_trec &&
            (size_t)w * h <= ARENA_MAX_PIXELS)
            trec_all = (int16_t *)scratch_get(
                &arena->trec,
                (size_t)w * h * 3 * sizeof(int16_t));
        memset(jobs, 0, ntiles * sizeof(tile_job));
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
                jobs[t].scheme = scheme;
                jobs[t].trec =
                    trec_all != NULL ? trec_all + toff : NULL;
                toff += (size_t)jobs[t].tw * jobs[t].th * 3;
                for (dom = 0; dom < ZVX_NDOM; dom++) {
                    jobs[t].stab[dom] = stab[dom];
                    jobs[t].fc[dom] = fc[dom];
                }
                jobs[t].result = -1;
                pos += tlen;
                t++;
            }
        }
    }
    if (pos != len)
        goto done;

    parallel_jobs(jobs, sizeof(tile_job), ntiles, decode_tile_job);
    rc = 0;
    for (t = 0; t < ntiles; t++)
        if (jobs[t].result != 0)
            rc = -1;

done:
    if (arena_cached)
        arena->busy = 0;
    else
        dec_arena_free(arena);
    return rc;
}
