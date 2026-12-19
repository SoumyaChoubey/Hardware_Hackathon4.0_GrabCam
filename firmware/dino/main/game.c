#include "game.h"
#include <string.h>
#include <stdio.h>

uint8_t fb[SCR_H][SCR_W];

void fb_clear(void) { memset(fb, C_SKY, sizeof fb); }

void fb_px(int x, int y, uint8_t c)
{
    if (x < 0 || x >= SCR_W || y < 0 || y >= SCR_H) return;
    fb[y][x] = c;
}

void fb_rect(int x, int y, int w, int h, uint8_t c)
{
    for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) fb_px(x + i, y + j, c);
}

/* 3x5 font: 15 chars of '0'/'1', top row first */
static const char *glyph(char c)
{
    static const char *L[26] = {
        "010101111101101","110101110101110","011100100100011","110101101101110","111100110100111",
        "111100110100100","011100101101011","101101111101101","111010010010111","001001001101010",
        "101101110101101","100100100100111","101111111101101","110101101101101","010101101101010",
        "110101110100100","010101101110011","110101110101101","011100010001110","111010010010010",
        "101101101101111","101101101101010","101101111111101","101101010101101","101101010010010",
        "111001010100111" };
    static const char *D[10] = {
        "111101101101111","010110010010111","110001010100111","110001010001110","101101111001001",
        "111100110001110","011100110101010","111001010010010","010101010101010","010101011001110" };
    if (c >= 'a' && c <= 'z') c -= 32;
    if (c >= 'A' && c <= 'Z') return L[c - 'A'];
    if (c >= '0' && c <= '9') return D[c - '0'];
    if (c == '!') return "010010010000010";
    if (c == ':') return "000010000010000";
    if (c == '-') return "000000111000000";
    return NULL;
}

int fb_text_w(const char *s, int scale) { int n = (int)strlen(s); return n ? (n * 4 - 1) * scale : 0; }

void fb_text(int x, int y, const char *s, int scale, uint8_t col)
{
    for (; *s; s++, x += 4 * scale) {
        const char *g = glyph(*s);
        if (!g) continue;
        for (int r = 0; r < 5; r++)
            for (int c = 0; c < 3; c++)
                if (g[r * 3 + c] == '1') fb_rect(x + c * scale, y + r * scale, scale, scale, col);
    }
}

static void sprite(int x, int y, const char *const *rows, int h, uint8_t col)
{
    for (int j = 0; j < h; j++)
        for (int i = 0; rows[j][i]; i++)
            if (rows[j][i] == '#') fb_px(x + i, y + j, col);
}

/* ---- art ---- */
#define DINO_W 12
#define DINO_H 12
static const char *const DINO_BODY[10] = {
    "......#####.",
    ".....##.####",
    ".....#######",
    ".....###....",
    ".....######.",
    "#...####....",
    "#..######...",
    "##########..",
    ".########...",
    "..######....",
};
static const char *const LEGS_A[2]   = { "..##...#....", "..#....##..." };
static const char *const LEGS_B[2]   = { "..#...##....", "..##....#..." };
static const char *const LEGS_AIR[2] = { "..##..##....", "..#....#...." };

#define GROUND_Y   54                        /* ground line row */
#define DINO_X     8
#define DINO_TOP   (GROUND_Y - DINO_H)        /* 42 */
#define FX(v)      ((int32_t)((v) * 256))
#define GRAVITY    FX(0.25)
#define JUMP_V     FX(-3.4)

static uint32_t rnd(game_t *g) { g->rng ^= g->rng << 13; g->rng ^= g->rng >> 17; g->rng ^= g->rng << 5; return g->rng; }

static void cactus_size(uint8_t kind, uint8_t *w, uint8_t *h)
{
    switch (kind) {
    case 0: *w = 5; *h = 8; break;     /* small with arms */
    case 1: *w = 7; *h = 11; break;    /* tall with arms */
    default: *w = 10; *h = 8; break;   /* two small */
    }
}

static int airtime_frames(void) { return (2 * -JUMP_V) / GRAVITY + 1; }

static void pick_gap(game_t *g)
{
    int min_gap = airtime_frames() * g->speed / 256 + 22;   /* always clearable */
    g->next_gap = min_gap + (int)(rnd(g) % 60) + (g->speed >> 8) * 4;
}

void game_init(game_t *g, uint32_t seed, uint32_t hi)
{
    memset(g, 0, sizeof *g);
    g->rng = seed ? seed : 0x1234567;
    g->hi = hi;
    g->state = G_TITLE;
    g->dino_y = FX(DINO_TOP);
    g->speed = FX(2.0);
}

static void run_reset(game_t *g)
{
    g->state = G_RUN;
    g->dino_y = FX(DINO_TOP);
    g->vy = 0;
    g->speed = FX(2.0);
    g->score = 0;
    g->frame = 0;
    g->new_hi = false;
    memset(g->cact, 0, sizeof g->cact);
    g->next_gap = 50;
}

static bool on_ground(const game_t *g) { return g->dino_y >= FX(DINO_TOP) && g->vy == 0; }

bool game_step(game_t *g, bool jump)
{
    g->frame++;
    if (g->state == G_TITLE) {
        if (jump) { run_reset(g); g->vy = JUMP_V; }
        return false;
    }
    if (g->state == G_OVER) {
        g->over_timer++;
        if (jump && g->over_timer > 15) run_reset(g);
        return false;
    }

    if (jump && on_ground(g)) g->vy = JUMP_V;
    if (g->vy != 0 || g->dino_y < FX(DINO_TOP)) {
        g->dino_y += g->vy;
        g->vy += GRAVITY;
        if (g->dino_y >= FX(DINO_TOP)) { g->dino_y = FX(DINO_TOP); g->vy = 0; }
    }

    g->score = g->frame / 3;
    int32_t sp = FX(2.0) + (int32_t)(g->score * 256 / 400);
    if (sp > FX(4.0)) sp = FX(4.0);
    g->speed = sp;
    g->scroll += sp;

    int32_t rightmost = -FX(1000);
    for (int i = 0; i < 3; i++) {
        if (!g->cact[i].w) continue;
        g->cact[i].x -= sp;
        if ((g->cact[i].x >> 8) + g->cact[i].w < 0) g->cact[i].w = 0;
        else if (g->cact[i].x > rightmost) rightmost = g->cact[i].x;
    }
    if (rightmost < FX(SCR_W - g->next_gap)) {
        for (int i = 0; i < 3; i++) if (!g->cact[i].w) {
            g->cact[i].kind = rnd(g) % 3;
            if (g->score < 50 && g->cact[i].kind == 1) g->cact[i].kind = 0;
            cactus_size(g->cact[i].kind, &g->cact[i].w, &g->cact[i].h);
            g->cact[i].x = FX(SCR_W);
            pick_gap(g);
            break;
        }
    }

    int dy = g->dino_y >> 8;
    int ax0 = DINO_X + 2, ax1 = DINO_X + 9, ay0 = dy + 2, ay1 = dy + DINO_H - 1;
    for (int i = 0; i < 3; i++) {
        if (!g->cact[i].w) continue;
        int cx = g->cact[i].x >> 8;
        int bx0 = cx + 1, bx1 = cx + g->cact[i].w - 2, by0 = GROUND_Y - g->cact[i].h + 1, by1 = GROUND_Y - 1;
        if (ax0 <= bx1 && bx0 <= ax1 && ay0 <= by1 && by0 <= ay1) {
            g->state = G_OVER;
            g->over_timer = 0;
            if (g->score > g->hi) { g->hi = g->score; g->new_hi = true; }
            return true;
        }
    }
    return false;
}

static void small_cactus(int x, int base)
{
    fb_rect(x + 1, base - 7, 3, 8, C_CACTUS);
    fb_px(x + 1, base - 7, C_SKY); fb_px(x + 3, base - 7, C_SKY);   /* round top */
    fb_rect(x, base - 5, 1, 3, C_CACTUS);
    fb_rect(x + 4, base - 6, 1, 3, C_CACTUS);
}

static void draw_cactus(int x, uint8_t kind)
{
    int base = GROUND_Y - 1;
    if (kind == 0) small_cactus(x, base);
    else if (kind == 2) { small_cactus(x, base); small_cactus(x + 5, base); }
    else {
        fb_rect(x + 2, base - 10, 3, 11, C_CACTUS);
        fb_px(x + 2, base - 10, C_SKY); fb_px(x + 4, base - 10, C_SKY);
        fb_rect(x, base - 7, 1, 4, C_CACTUS);  fb_px(x + 1, base - 4, C_CACTUS);
        fb_rect(x + 6, base - 8, 1, 4, C_CACTUS); fb_px(x + 5, base - 5, C_CACTUS);
    }
}

static void draw_dino(const game_t *g, bool dead)
{
    int y = g->dino_y >> 8;
    sprite(DINO_X, y, DINO_BODY, 10, C_DINO);
    const char *const *legs = !on_ground(g) ? LEGS_AIR : ((g->frame / 3) & 1) ? LEGS_A : LEGS_B;
    if (g->state == G_TITLE) legs = ((g->frame / 8) & 1) ? LEGS_A : LEGS_B;
    sprite(DINO_X, y + 10, legs, 2, C_DINO);
    if (dead) {                                   /* X eye */
        fb_px(DINO_X + 6, y + 0, C_EYE); fb_px(DINO_X + 8, y + 0, C_EYE);
        fb_px(DINO_X + 7, y + 1, C_EYE);
        fb_px(DINO_X + 6, y + 2, C_EYE); fb_px(DINO_X + 8, y + 2, C_EYE);
    }
}

static void draw_ground(const game_t *g)
{
    int off = g->scroll >> 8;
    fb_rect(0, GROUND_Y + 1, SCR_W, SCR_H - GROUND_Y - 1, C_SAND);
    for (int x = 0; x < SCR_W; x++) {
        fb_px(x, GROUND_Y, C_GROUND);
        uint32_t h = (uint32_t)(x + off) * 2654435761u;
        if ((h >> 27) == 3) fb_px(x, GROUND_Y + 3, C_GROUND);
        if ((h >> 27) == 17) fb_rect(x, GROUND_Y + 6, 2, 1, C_GROUND);
        if ((h >> 26) == 9) fb_px(x, GROUND_Y + 1, C_GROUND);
    }
}

static void draw_cloud(int x, int y)
{
    fb_rect(x + 3, y, 6, 1, C_CLOUD);
    fb_rect(x + 1, y + 1, 10, 1, C_CLOUD);
    fb_rect(x, y + 2, 13, 2, C_CLOUD);
}

void game_draw(const game_t *g)
{
    char buf[24];
    fb_clear();

    if (g->state == G_TITLE) {
        draw_cloud(104, 34);
        draw_ground(g);
        draw_dino(g, false);
        fb_text((SCR_W - fb_text_w("DINO JUMP", 3)) / 2, 3, "DINO JUMP", 3, C_TEXT);
        if ((g->frame / 15) & 1) fb_text((SCR_W - fb_text_w("PRESS A KEY", 2)) / 2, 22, "PRESS A KEY", 2, C_DINO);
        if (g->hi) { snprintf(buf, sizeof buf, "HI %lu", (unsigned long)g->hi); fb_text(SCR_W - fb_text_w(buf, 2) - 3, 42, buf, 2, C_CLOUD); }
        return;
    }

    int sc = g->scroll >> 10;     /* clouds at 1/4 speed */
    draw_cloud(140 - (sc % 170), 18);
    draw_cloud(140 - ((sc + 85) % 170), 28);
    draw_ground(g);
    for (int i = 0; i < 3; i++) if (g->cact[i].w) draw_cactus(g->cact[i].x >> 8, g->cact[i].kind);
    draw_dino(g, g->state == G_OVER);

    snprintf(buf, sizeof buf, "%lu", (unsigned long)g->score);
    fb_text(SCR_W - fb_text_w(buf, 2) - 3, 3, buf, 2, C_TEXT);

    if (g->state == G_OVER) {
        const char *l2;
        if (g->new_hi) l2 = ((g->frame / 8) & 1) ? "NEW HI!" : "";
        else { snprintf(buf, sizeof buf, "HI %lu", (unsigned long)g->hi); l2 = buf; }
        int w = fb_text_w("GAME OVER", 2) + 12, h = 30;
        int x = (SCR_W - w) / 2, y = 14;
        fb_rect(x, y, w, h, C_BOX);
        fb_rect(x, y, w, 1, C_TEXT); fb_rect(x, y + h - 1, w, 1, C_TEXT);
        fb_rect(x, y, 1, h, C_TEXT); fb_rect(x + w - 1, y, 1, h, C_TEXT);
        fb_text(x + 6, y + 4, "GAME OVER", 2, C_TEXT);
        fb_text(x + (w - fb_text_w(l2, 2)) / 2, y + 17, l2, 2, g->new_hi ? C_EYE : C_DINO);
    }
}
