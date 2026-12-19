#pragma once
#include <stdint.h>
#include <stdbool.h>

/* Logical screen (128x64 colour classes), scaled by the display driver to the visible rectangle. */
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

