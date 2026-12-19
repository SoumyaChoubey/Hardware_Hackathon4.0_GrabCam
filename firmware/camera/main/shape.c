#include "shape.h"
#include <stdlib.h>
#include <string.h>
#include <math.h>

#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
static void *big_alloc(size_t n)
{
    void *p = heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    return p ? p : malloc(n);
}
#else
static void *big_alloc(size_t n) { return malloc(n); }
#endif

/* working buffers at half resolution, allocated once */
static uint8_t  *mask, *keep;
static uint32_t *stack;
static int cap;

static int ensure(int n)
{
    if (n <= cap) return 1;
    mask = big_alloc(n); keep = big_alloc(n); stack = big_alloc((size_t)n * sizeof(uint32_t));
    if (!mask || !keep || !stack) return 0;
    cap = n;
    return 1;
}

int shape_signature(const uint8_t *img, const uint8_t *bg, int w, int h, int thr, shape_sig_t *sig)
{
    const int W = w / 2, H = h / 2, N = W * H;
    memset(sig, 0, sizeof(*sig));
    if (!ensure(N)) return 1;

    /* 1. difference at half resolution; the most common difference is the exposure drift */
    static uint32_t hist[511];
    memset(hist, 0, sizeof hist);
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            const uint8_t *a = img + (2 * y) * w + 2 * x, *b = bg + (2 * y) * w + 2 * x;
            int d = ((a[0] + a[1] + a[w] + a[w + 1]) - (b[0] + b[1] + b[w] + b[w + 1])) / 4;
            hist[d + 255]++;
        }
    int mode = 0; uint32_t best = 0;
    for (int i = 0; i < 511; i++) if (hist[i] > best) { best = hist[i]; mode = i - 255; }

    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            const uint8_t *a = img + (2 * y) * w + 2 * x, *b = bg + (2 * y) * w + 2 * x;
            int d = ((a[0] + a[1] + a[w] + a[w + 1]) - (b[0] + b[1] + b[w] + b[w + 1])) / 4 - mode;
            mask[y * W + x] = (d > thr || d < -thr) ? 1 : 0;
        }

    /* 2. drop specks: keep a pixel only if at least 3 of its 8 neighbours are object too */
    memset(keep, 0, N);
    for (int y = 1; y < H - 1; y++)
        for (int x = 1; x < W - 1; x++) {
            int i = y * W + x;
            if (!mask[i]) continue;
            int n = mask[i - W - 1] + mask[i - W] + mask[i - W + 1] + mask[i - 1] + mask[i + 1]
                  + mask[i + W - 1] + mask[i + W] + mask[i + W + 1];
            keep[i] = n >= 3;
        }

    /* 3. biggest connected blob (8-neighbour); mark it with 2 in keep */
    int best_seed = -1, best_size = 0;
    for (int s = 0; s < N; s++) {
        if (keep[s] != 1) continue;
        int top = 0, size = 0;
        stack[top++] = s; keep[s] = 3;                      /* 3 = visited, in this blob */
        while (top) {
            int i = stack[--top]; size++;
            int x = i % W, y = i / W;
            for (int dy = -1; dy <= 1; dy++)
                for (int dx = -1; dx <= 1; dx++) {
                    int nx = x + dx, ny = y + dy;
                    if (nx < 0 || ny < 0 || nx >= W || ny >= H) continue;
                    int j = ny * W + nx;
                    if (keep[j] == 1) { keep[j] = 3; stack[top++] = j; }
                }
        }
        if (size > best_size) { best_size = size; best_seed = s; }
        /* turn this blob's 3s into 4s (visited, not chosen yet) */
        for (int i = 0; i < N; i++) if (keep[i] == 3) keep[i] = 4;
    }
    if (best_seed < 0 || best_size < 40) return 1;

    /* re-flood the winner as 2 */
    {
        int top = 0;
        stack[top++] = best_seed; keep[best_seed] = 2;
        while (top) {
            int i = stack[--top];
            int x = i % W, y = i / W;
            for (int dy = -1; dy <= 1; dy++)
                for (int dx = -1; dx <= 1; dx++) {
                    int nx = x + dx, ny = y + dy;
                    if (nx < 0 || ny < 0 || nx >= W || ny >= H) continue;
                    int j = ny * W + nx;
                    if (keep[j] == 4) { keep[j] = 2; stack[top++] = j; }
                }
        }
    }

    /* 4. main axis from the blob's second moments */
    double sx = 0, sy = 0, n = 0;
    for (int i = 0; i < N; i++) if (keep[i] == 2) { sx += i % W; sy += i / W; n++; }
    double cx = sx / n, cy = sy / n, mxx = 0, myy = 0, mxy = 0;
    for (int i = 0; i < N; i++) if (keep[i] == 2) {
        double dx = i % W - cx, dy = i / W - cy;
        mxx += dx * dx; myy += dy * dy; mxy += dx * dy;
    }
    double th = 0.5 * atan2(2 * mxy, mxx - myy), c = cos(th), s = sin(th);

    double umin = 1e9, umax = -1e9, vmin = 1e9, vmax = -1e9;
    for (int i = 0; i < N; i++) if (keep[i] == 2) {
        double dx = i % W - cx, dy = i / W - cy, u = dx * c + dy * s, v = -dx * s + dy * c;
        if (u < umin) umin = u;
        if (u > umax) umax = u;
        if (v < vmin) vmin = v;
        if (v > vmax) vmax = v;
    }

    /* 5. per slice along the axis: outline spread and amount of material */
    float bmin[SIG_BINS], bmax[SIG_BINS]; uint32_t cnt[SIG_BINS];
    for (int b = 0; b < SIG_BINS; b++) { bmin[b] = 1e9f; bmax[b] = -1e9f; cnt[b] = 0; }
    double L = umax - umin + 1;
    for (int i = 0; i < N; i++) if (keep[i] == 2) {
        double dx = i % W - cx, dy = i / W - cy, u = dx * c + dy * s, v = -dx * s + dy * c;
        int b = (int)((u - umin) * SIG_BINS / L);
        if (b < 0) b = 0;
        if (b >= SIG_BINS) b = SIG_BINS - 1;
        if (v < bmin[b]) bmin[b] = (float)v;
        if (v > bmax[b]) bmax[b] = (float)v;
        cnt[b]++;
    }
    float emax = 0; uint32_t fmax = 0;
    float e[SIG_BINS];
    for (int b = 0; b < SIG_BINS; b++) {
        e[b] = cnt[b] ? bmax[b] - bmin[b] + 1 : 0;
        if (e[b] > emax) emax = e[b];
        if (cnt[b] > fmax) fmax = cnt[b];
    }
    for (int b = 0; b < SIG_BINS; b++) {
        sig->ext[b]  = emax > 0 ? (uint8_t)(e[b] * 255 / emax + 0.5f) : 0;
        sig->fill[b] = fmax ? (uint8_t)(cnt[b] * 255 / fmax) : 0;
    }
    sig->len  = (uint16_t)(L * 2 + 0.5);
    sig->wid  = (uint16_t)((vmax - vmin + 1) * 2 + 0.5);
    sig->area = (uint32_t)(n * 4);
    return 0;
}

static double rel(double a, double b) { double m = b > 1 ? b : 1; double d = fabs(a - b) / m; return d > 1 ? 1 : d; }

int shape_match(const shape_sig_t *a, const shape_sig_t *ref)
{
    if (!ref->len || !a->len) return 0;
    /* profiles may run either way (object turned round) - use the better direction */
    double best = 1e9;
    for (int flip = 0; flip < 2; flip++) {
        double de = 0, df = 0;
        for (int b = 0; b < SIG_BINS; b++) {
            int r = flip ? SIG_BINS - 1 - b : b;
            de += abs((int)a->ext[b] - (int)ref->ext[r]);
            df += abs((int)a->fill[b] - (int)ref->fill[r]);
        }
        de /= SIG_BINS * 255.0; df /= SIG_BINS * 255.0;
        double d = 0.30 * rel(a->len, ref->len) + 0.15 * rel(a->wid, ref->wid) + 0.15 * rel(a->area, ref->area)
                 + 0.25 * de * 2 + 0.15 * df * 2;
        if (d < best) best = d;
    }
    int score = (int)(100.0 * (1.0 - best * 3.0) + 0.5);
    return score < 0 ? 0 : score > 100 ? 100 : score;
}
