#pragma once
#include <stdint.h>
#include "gfx.h"
/* RGB colours for each colour class */
static const uint8_t PALETTE[C_NCOLOURS][3] = {
    [C_SKY]    = { 20,  28,  60},
    [C_TEXT]   = {255, 255, 255},
    [C_DINO]   = {150, 235, 110},
    [C_CACTUS] = { 30, 170,  70},
    [C_GROUND] = {200, 150,  80},
    [C_CLOUD]  = {100, 125, 175},
    [C_BOX]    = { 50,  40, 110},
    [C_SAND]   = {105,  75,  45},
    [C_EYE]    = {255,  60,  60},   /* also used as 'error red' */
};
#define PANEL_W 160
#define PANEL_H 80
