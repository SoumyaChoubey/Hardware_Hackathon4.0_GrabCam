#include "gfx.h"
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
    if (c == '.') return "000000000000010";
    if (c == '=') return "000111000111000";
    if (c == '?') return "110001010000010";
    if (c == '>') return "100010001010100";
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

