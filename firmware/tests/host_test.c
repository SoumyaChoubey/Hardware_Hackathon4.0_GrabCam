#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gripper_link.h"
#include "vision.h"

static int fails = 0;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL: " __VA_ARGS__); printf("\n"); } } while (0)

static void scene(uint8_t *bg, uint8_t *im, int w, int h, int axis, int x0, int x1, int obj, int shift, int noise)
{
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            int base = 90 + ((x * 7 + y * 3) % 23);      /* textured background */
            bg[y * w + x] = base;
            int pos = axis ? y : x;
            int v = base + shift + (noise ? (rand() % (2 * noise + 1)) - noise : 0);
            if (pos >= x0 && pos < x1) v = obj + (rand() % 9) - 4;
            im[y * w + x] = v < 0 ? 0 : v > 255 ? 255 : v;
        }
}

int main(void)
{
    /* ---- link protocol ---- */
    uint8_t buf[64], pl[LINK_MAX_PAYLOAD];
    for (int i = 0; i < 40; i++) pl[i] = i * 7;
    link_parser_t p; link_parser_reset(&p);
    uint8_t junk[] = {0x00, 0xFF, 0xA5, 0x12, 0xA5, 0x80, 0x33}; /* boot noise incl. false SOFs */
    int got = 0;
    for (size_t i = 0; i < sizeof junk; i++) got += link_feed(&p, junk[i]);
    size_t n = link_build(buf, RSP_RESULT, 9, pl, 9);
    for (size_t i = 0; i < n; i++) got += link_feed(&p, buf[i]);
    CHECK(got == 1 && p.f.type == RSP_RESULT && p.f.seq == 9 && p.f.len == 9 && !memcmp(p.f.payload, pl, 9), "frame after junk");

    n = link_build(buf, CMD_PING, 1, NULL, 0); got = 0;
    for (size_t i = 0; i < n; i++) got += link_feed(&p, buf[i]);
    CHECK(got == 1 && p.f.type == CMD_PING && p.f.len == 0, "empty frame");

    n = link_build(buf, CMD_SET, 2, pl, 3); buf[5] ^= 1; got = 0;   /* corrupt */
    for (size_t i = 0; i < n; i++) got += link_feed(&p, buf[i]);
    CHECK(got == 0, "corrupt frame rejected");
    n = link_build(buf, CMD_SET, 3, pl, 3); got = 0;
    for (size_t i = 0; i < n; i++) got += link_feed(&p, buf[i]);
    CHECK(got == 1 && p.f.seq == 3, "recovers after corrupt frame");

    n = link_build(buf, RSP_PREVIEW, 4, pl, 33); got = 0;
    for (size_t i = 0; i < n; i++) got += link_feed(&p, buf[i]);
    CHECK(got == 1 && p.f.len == 33, "33-byte preview row");
    CHECK(link_build(buf, 1, 1, pl, 41) == 0, "oversize refused");

    /* ---- vision ---- */
    const int W = 320, H = 240;
    uint8_t *bg = malloc(W * H), *im = malloc(W * H);
    vision_cfg_t cfg = {.axis = 0, .threshold = 28, .min_frac = 30, .min_width = 6, .max_gap = 3};
    vision_result_t r;
    srand(1);

    scene(bg, im, W, H, 0, 0, 0, 0, 0, 0);
    vision_measure(im, bg, W, H, &cfg, &r);
    CHECK(r.status == ST_NO_OBJECT, "empty -> no object");

    scene(bg, im, W, H, 0, 100, 160, 30, 0, 6);
    vision_measure(im, bg, W, H, &cfg, &r);
    CHECK(r.status == ST_OK && abs(r.width_px - 60) <= 1 && abs(r.center_px - 130) <= 1, "dark object 60px (got %d @%d)", r.width_px, r.center_px);

    scene(bg, im, W, H, 0, 40, 250, 220, 18, 6);   /* bright, wide, exposure shifted +18 */
    vision_measure(im, bg, W, H, &cfg, &r);
    CHECK(r.status == ST_OK && abs(r.width_px - 210) <= 1, "bright wide object w/ exposure shift (got %d)", r.width_px);

    scene(bg, im, W, H, 0, 0, 0, 0, 25, 8);         /* only exposure change + noise */
    vision_measure(im, bg, W, H, &cfg, &r);
    CHECK(r.status == ST_NO_OBJECT, "exposure change alone is not an object (got %d)", r.width_px);

    cfg.axis = 1;
    scene(bg, im, W, H, 1, 50, 130, 20, 0, 6);
    vision_measure(im, bg, W, H, &cfg, &r);
    CHECK(r.status == ST_OK && abs(r.width_px - 80) <= 1 && r.span_px == H, "vertical axis 80px (got %d)", r.width_px);

    /* two objects, a small gap bridged, a big gap not */
    cfg.axis = 0;
    scene(bg, im, W, H, 0, 60, 90, 20, 0, 4);
    for (int y = 0; y < H; y++) for (int x = 92; x < 120; x++) im[y * W + x] = 20;  /* gap of 2 -> bridged: 60..119 */
    for (int y = 0; y < H; y++) for (int x = 200; x < 220; x++) im[y * W + x] = 20;
    vision_measure(im, bg, W, H, &cfg, &r);
    CHECK(r.status == ST_OK && abs(r.width_px - 60) <= 1, "gap bridging (got %d)", r.width_px);

    uint8_t th[PREVIEW_W * PREVIEW_H];
    vision_thumb(bg, W, H, th, PREVIEW_W, PREVIEW_H);
    CHECK(th[0] > 80 && th[0] < 120, "thumbnail value");

    free(bg); free(im);
    printf(fails ? "%d FAILED\n" : "all host tests passed\n", fails);
    return fails != 0;
}
