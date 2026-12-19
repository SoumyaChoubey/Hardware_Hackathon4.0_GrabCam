#pragma once
#include <stdint.h>
#include <stdbool.h>

/* Logical game screen. The ST7735 driver scales it x1.25 to the 160x80 panel. */
#define SCR_W 128
#define SCR_H 64

/* colour classes (the display maps them to RGB) */
enum { C_SKY = 0, C_TEXT, C_DINO, C_CACTUS, C_GROUND, C_CLOUD, C_BOX, C_SAND, C_EYE, C_NCOLOURS };

extern uint8_t fb[SCR_H][SCR_W];

void fb_clear(void);
void fb_px(int x, int y, uint8_t c);
void fb_rect(int x, int y, int w, int h, uint8_t c);
void fb_text(int x, int y, const char *s, int scale, uint8_t c);   /* 3x5 font, 4 px advance */
int  fb_text_w(const char *s, int scale);

typedef enum { G_TITLE, G_RUN, G_OVER } gstate_t;

typedef struct {
    gstate_t state;
    int32_t  dino_y, vy, speed, scroll;      /* 8.8 fixed */
    struct { int32_t x; uint8_t w, h, kind; } cact[3];
    int      next_gap;
    uint32_t frame, score, hi, rng;
    bool     new_hi;
    int      over_timer;
} game_t;

void game_init(game_t *g, uint32_t seed, uint32_t hi);
bool game_step(game_t *g, bool jump);     /* 30 fps; returns true on the frame the dino crashes */
void game_draw(const game_t *g);
