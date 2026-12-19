#pragma once
#include <stdbool.h>
#include "gfx.h"

/* Glyph S3 Lucid integrated 0.91" TFT (ST7735-compatible, SPI): SCK 35, MOSI 36, CS 21, DC 12, RST 42, BL 41.
 * Draw into fb (128x64 colour classes, see gfx.h) and call display_show(). */
void display_init(void);
bool display_fitted(void);
void display_fit_blocking(void);              /* SW4/SW5 move the red side, SW6 accepts; 4 sides, then saved */
void display_show(void);
void display_power(bool on);                   /* false: backlight + panel asleep; true: wake */
bool display_is_on(void);
void display_status(void);                    /* prints the screen settings */
/* console: "screen fit" (refit after restart), "screen rect x y w h", "screen invert|bgr|flip|bl". Returns false if unknown. */
bool display_command(int argc, char **argv);
