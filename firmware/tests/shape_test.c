#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "shape.h"
#define W 320
#define H 240
static uint8_t bg[W*H], im[W*H];
typedef struct { float x, y; } pt;

static int inside(const pt *p, int n, float x, float y)
{ int c = 0; for (int i = 0, j = n - 1; i < n; j = i++)
    if (((p[i].y > y) != (p[j].y > y)) && (x < (p[j].x - p[i].x) * (y - p[i].y) / (p[j].y - p[i].y) + p[i].x)) c = !c;
  return c; }
static void poly(const pt *src, int n, float cx, float cy, float ang, int val)
{ pt p[64]; float c = cosf(ang), s = sinf(ang);
  for (int i = 0; i < n; i++) { p[i].x = cx + src[i].x * c - src[i].y * s; p[i].y = cy + src[i].x * s + src[i].y * c; }
  for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) if (inside(p, n, x + .5f, y + .5f)) im[y * W + x] = val + (rand() % 9) - 4; }
static void circle(float cx, float cy, float r, int val)
{ for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) if ((x - cx) * (x - cx) + (y - cy) * (y - cy) < r * r) im[y * W + x] = val + (rand() % 9) - 4; }

static void scene_bg(int shift, int noise)
{ for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {
    int b = 120 + ((x * 7 + y * 3) % 23) - 11; bg[y * W + x] = b;
    int v = b + shift + (noise ? rand() % (2 * noise + 1) - noise : 0); im[y * W + x] = v < 0 ? 0 : v > 255 ? 255 : v; } }

/* wire cutter, about 150 px long: short tapered jaws, round head, two handles in a V */
static void wire_cutter(float cx, float cy, float ang, float spread)
{ pt jaws[] = {{-75,0},{-52,-9},{-40,-11},{-40,11},{-52,9}};
  float hs = spread;
  pt h1[] = {{-30,-6},{75,-6 - hs},{75,-6 - hs - 9},{-30,-15}};
  pt h2[] = {{-30,6},{75,6 + hs},{75,6 + hs + 9},{-30,15}};
  poly(jaws, 5, cx, cy, ang, 35); poly(h1, 4, cx, cy, ang, 35); poly(h2, 4, cx, cy, ang, 35);
  float c = cosf(ang), s = sinf(ang); circle(cx + (-35) * c, cy + (-35) * s, 15, 35); }
static void pliers(float cx, float cy, float ang)   /* long straight nose, narrow handles */
{ pt nose[] = {{-80,-4},{-30,-9},{-30,9},{-80,4}};
  pt h1[] = {{-25,-5},{75,-12},{75,-19},{-25,-12}}; pt h2[] = {{-25,5},{75,12},{75,19},{-25,12}};
  poly(nose, 4, cx, cy, ang, 35); poly(h1, 4, cx, cy, ang, 35); poly(h2, 4, cx, cy, ang, 35);
  float c = cosf(ang), s = sinf(ang); circle(cx + (-28) * c, cy + (-28) * s, 12, 35); }
static void screwdriver(float cx, float cy, float ang)
{ pt shaft[] = {{-80,-3},{0,-3},{0,3},{-80,3}}; pt handle[] = {{0,-12},{75,-12},{75,12},{0,12}};
  poly(shaft, 4, cx, cy, ang, 35); poly(handle, 4, cx, cy, ang, 35); }
static void block(float cx, float cy, float ang) { pt r[] = {{-75,-22},{75,-22},{75,22},{-75,22}}; poly(r, 4, cx, cy, ang, 35); }

static void save(const char *name)
{ FILE *f = fopen(name, "wb"); fprintf(f, "P5\n%d %d\n255\n", W, H); fwrite(im, 1, W * H, f); fclose(f); }

int main(void)
{
    srand(3);
    const int THR = 28;
    shape_sig_t ref, s;
    scene_bg(0, 0);
    if (shape_signature(bg, bg, W, H, THR, &s) == 0) { printf("FAIL: empty scene found an object\n"); return 1; }
    scene_bg(0, 4); wire_cutter(160, 120, 0.3f, 14); save("/tmp/shape/teach.pgm");
    if (shape_signature(im, bg, W, H, THR, &ref)) { printf("FAIL: taught object not found\n"); return 1; }
    printf("taught: len %u wid %u area %u\n  ext ", ref.len, ref.wid, ref.area);
    for (int b = 0; b < SIG_BINS; b++) printf("%3u ", ref.ext[b]); printf("\n  fill");
    for (int b = 0; b < SIG_BINS; b++) printf("%3u ", ref.fill[b]); printf("\n");

    int minw = 100, maxo = 0;
    printf("wire cutter at 12 turns, moved, noise + exposure shift:\n ");
    for (int k = 0; k < 12; k++) {
        scene_bg((k % 3) * 10 - 10, 6);
        wire_cutter(150 + (k % 4) * 8, 115 + (k % 3) * 6, k * (float)M_PI / 6, 12 + (k % 3) * 2);
        if (k == 4) save("/tmp/shape/cutter_rot4.pgm");
        int sc = shape_signature(im, bg, W, H, THR, &s) ? -1 : shape_match(&s, &ref);
        printf(" %d", sc); if (sc < minw) minw = sc;
    }
    printf("\n");
    const char *names[] = {"pliers", "screwdriver", "block", "ball"};
    for (int o = 0; o < 4; o++) {
        int mx = 0;
        for (int k = 0; k < 6; k++) {
            scene_bg(0, 6); float a = k * (float)M_PI / 3;
            if (o == 0) pliers(160, 120, a); else if (o == 1) screwdriver(160, 120, a); else if (o == 2) block(160, 120, a); else circle(160, 120, 45, 35);
            if (k == 1) { char n[64]; sprintf(n, "/tmp/shape/%s.pgm", names[o]); save(n); }
            int sc = shape_signature(im, bg, W, H, THR, &s) ? -1 : shape_match(&s, &ref);
            if (sc > mx) mx = sc;
        }
        printf("  %-11s best score over 6 turns: %d\n", names[o], mx);
        if (mx > maxo) maxo = mx;
    }
    printf("\nlowest wire-cutter score %d, highest other-object score %d -> %s\n", minw, maxo,
           minw - maxo >= 15 ? "clear gap" : "TOO CLOSE");
    return 0;
}
