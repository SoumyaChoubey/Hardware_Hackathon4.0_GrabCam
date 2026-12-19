/*
 * Glyph S3 Lucid integrated TFT, ST7735-compatible on SPI (PCBCupid Glyph S3 Lucid pinout).
 * Found on the board: the panel is addressed in portrait, its controller uses the 128 x 160 memory
 * mode (132-wide rows wrap into diagonal stripes), and the visible area is measured with FIT.
 * The memory is used as a landscape canvas: X = memory row (0..159), Y = 127 - memory column.
 */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "driver/spi_master.h"
#include "driver/gpio.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "esp_system.h"
#include "nvs.h"
#include "display.h"
#include "palette.h"

#define PIN_SCK   35
#define PIN_MOSI  36
#define PIN_CS    21
#define PIN_DC    12
#define PIN_RST   42
#define PIN_BL    41
static const int BTN[3] = { 39, 38, 40 };   /* SW4, SW5, SW6 */

#define CV_W 160
#define CV_H 128

typedef struct { int16_t vx, vy, vw, vh; uint8_t fitted, invert, bgr, flip, bl_on; } scr_cfg_t;
static scr_cfg_t C = { .vx = 0, .vy = 24, .vw = 160, .vh = 80, .fitted = 0, .invert = 1, .bgr = 1, .flip = 0, .bl_on = 1 };

static spi_device_handle_t lcd;
static uint16_t *buf;
static uint16_t pal565[C_NCOLOURS];
static uint32_t spi_errors;
static SemaphoreHandle_t mux;

/* ---------- settings ---------- */
static void cfg_save(void)
{
    nvs_handle_t h;
    if (nvs_open("screen", NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_blob(h, "c", &C, sizeof C); nvs_commit(h); nvs_close(h);
}

static void cfg_load(void)
{
    nvs_handle_t h; size_t sz;
    if (nvs_open("screen", NVS_READONLY, &h) == ESP_OK) {
        scr_cfg_t t; sz = sizeof t;
        bool ok = nvs_get_blob(h, "c", &t, &sz) == ESP_OK && sz == sizeof t;
        nvs_close(h);
        if (ok) { C = t; return; }
    }
    /* first start: take the size fitted in the DINO JUMP test, if it is still there */
    typedef struct { int16_t vx, vy, vw, vh; uint8_t fitted, invert, bgr, flip, bl_on; uint32_t hi; } dino_cfg_t;
    if (nvs_open("dino4", NVS_READONLY, &h) == ESP_OK) {
        dino_cfg_t d; sz = sizeof d;
        if (nvs_get_blob(h, "c", &d, &sz) == ESP_OK && sz == sizeof d && d.fitted) {
            C.vx = d.vx; C.vy = d.vy; C.vw = d.vw; C.vh = d.vh; C.fitted = 1;
            C.invert = d.invert; C.bgr = d.bgr; C.flip = d.flip; C.bl_on = d.bl_on;
            printf("screen: using the size fitted in the DINO test (x %d y %d w %d h %d)\n", C.vx, C.vy, C.vw, C.vh);
            cfg_save();
        }
        nvs_close(h);
    }
}

/* ---------- low level ---------- */
static uint16_t sw565(uint8_t r, uint8_t g, uint8_t b)
{
    uint16_t c = ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3);
    return (uint16_t)((c >> 8) | (c << 8));
}

/* the ESP32-S3 SPI sends at most 32 KB per transaction: big writes go in 16 KB pieces */
static void lcd_send(const void *d, size_t n, int dc)
{
    const uint8_t *p = d;
    gpio_set_level(PIN_DC, dc);
    while (n) {
        size_t k = n > 16384 ? 16384 : n;
        spi_transaction_t t = { .length = k * 8, .tx_buffer = p };
        if (spi_device_polling_transmit(lcd, &t) != ESP_OK) spi_errors++;
        p += k; n -= k;
    }
}
static void lcd_cmd(uint8_t c, const uint8_t *d, size_t n) { lcd_send(&c, 1, 0); if (n) lcd_send(d, n, 1); }

static void apply_cfg(void)
{
    uint8_t mad = (C.flip ? 0xC0 : 0x00) | (C.bgr ? 0x08 : 0x00);
    lcd_cmd(0x36, &mad, 1);
    lcd_cmd(C.invert ? 0x21 : 0x20, NULL, 0);
    gpio_set_level(PIN_BL, C.bl_on);
}

static void push_rect(int x, int y, int w, int h)
{
    int c0 = (CV_H - 1) - (y + h - 1), c1 = (CV_H - 1) - y;
    uint8_t ca[4] = { 0, (uint8_t)c0, 0, (uint8_t)c1 };
    uint8_t ra[4] = { 0, (uint8_t)x, 0, (uint8_t)(x + w - 1) };
    lcd_cmd(0x2A, ca, 4);
    lcd_cmd(0x2B, ra, 4);
    lcd_cmd(0x2C, NULL, 0);
    lcd_send(buf, (size_t)w * h * 2, 1);
}
static inline int bidx(int px, int py, int h) { return px * h + (h - 1 - py); }

void display_init(void)
{
    mux = xSemaphoreCreateMutex();
    cfg_load();
    gpio_config_t o = { .pin_bit_mask = (1ULL << PIN_DC) | (1ULL << PIN_RST) | (1ULL << PIN_BL), .mode = GPIO_MODE_OUTPUT };
    gpio_config(&o);
    gpio_set_level(PIN_BL, 0);
    spi_bus_config_t bc = { .mosi_io_num = PIN_MOSI, .miso_io_num = -1, .sclk_io_num = PIN_SCK,
                            .quadwp_io_num = -1, .quadhd_io_num = -1, .max_transfer_sz = 16384 };
    ESP_ERROR_CHECK(spi_bus_initialize(SPI2_HOST, &bc, SPI_DMA_CH_AUTO));
    spi_device_interface_config_t dc = { .clock_speed_hz = 26 * 1000 * 1000, .mode = 0, .spics_io_num = PIN_CS, .queue_size = 2 };
    ESP_ERROR_CHECK(spi_bus_add_device(SPI2_HOST, &dc, &lcd));

    gpio_set_level(PIN_RST, 1); vTaskDelay(pdMS_TO_TICKS(5));
    gpio_set_level(PIN_RST, 0); vTaskDelay(pdMS_TO_TICKS(20));
    gpio_set_level(PIN_RST, 1); vTaskDelay(pdMS_TO_TICKS(120));
    lcd_cmd(0x01, NULL, 0); vTaskDelay(pdMS_TO_TICKS(150));
    lcd_cmd(0x11, NULL, 0); vTaskDelay(pdMS_TO_TICKS(255));
    static const uint8_t fr[] = { 0x01, 0x2C, 0x2D }, fr3[] = { 0x01, 0x2C, 0x2D, 0x01, 0x2C, 0x2D };
    lcd_cmd(0xB1, fr, 3); lcd_cmd(0xB2, fr, 3); lcd_cmd(0xB3, fr3, 6);
    uint8_t v;
    v = 0x07; lcd_cmd(0xB4, &v, 1);
    static const uint8_t p1[] = { 0xA2, 0x02, 0x84 }, p3[] = { 0x0A, 0x00 }, p4[] = { 0x8A, 0x2A }, p5[] = { 0x8A, 0xEE };
    lcd_cmd(0xC0, p1, 3); v = 0xC5; lcd_cmd(0xC1, &v, 1); lcd_cmd(0xC2, p3, 2); lcd_cmd(0xC3, p4, 2); lcd_cmd(0xC4, p5, 2);
    v = 0x0E; lcd_cmd(0xC5, &v, 1);
    v = 0x05; lcd_cmd(0x3A, &v, 1);
    static const uint8_t gp[] = { 0x02,0x1c,0x07,0x12,0x37,0x32,0x29,0x2d,0x29,0x25,0x2B,0x39,0x00,0x01,0x03,0x10 };
    static const uint8_t gn[] = { 0x03,0x1d,0x07,0x06,0x2E,0x2C,0x29,0x2D,0x2E,0x2E,0x37,0x3F,0x00,0x00,0x02,0x10 };
    lcd_cmd(0xE0, gp, 16); lcd_cmd(0xE1, gn, 16);
    apply_cfg();
    lcd_cmd(0x13, NULL, 0); vTaskDelay(pdMS_TO_TICKS(10));
    lcd_cmd(0x29, NULL, 0); vTaskDelay(pdMS_TO_TICKS(20));

    buf = heap_caps_malloc(CV_W * CV_H * 2, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    for (int i = 0; i < C_NCOLOURS; i++) pal565[i] = sw565(PALETTE[i][0], PALETTE[i][1], PALETTE[i][2]);
    memset(buf, 0, CV_W * CV_H * 2);
    push_rect(0, 0, CV_W, CV_H);               /* whole memory black */
    gpio_set_level(PIN_BL, C.bl_on);
}

bool display_fitted(void) { return C.fitted; }

/* Power: off = backlight off + panel display-off + controller sleep (a few uA). On = wake, 120 ms, display on. */
static bool panel_on = true;
void display_power(bool on)
{
    if (!buf || on == panel_on) return;
    xSemaphoreTake(mux, portMAX_DELAY);
    if (!on) {
        gpio_set_level(PIN_BL, 0);
        lcd_cmd(0x28, NULL, 0);                 /* DISPOFF */
        lcd_cmd(0x10, NULL, 0);                 /* SLPIN */
    } else {
        lcd_cmd(0x11, NULL, 0);                 /* SLPOUT: needs 120 ms */
        vTaskDelay(pdMS_TO_TICKS(120));
        lcd_cmd(0x29, NULL, 0);                 /* DISPON */
        gpio_set_level(PIN_BL, C.bl_on);
    }
    panel_on = on;
    xSemaphoreGive(mux);
}
bool display_is_on(void) { return panel_on; }

void display_show(void)
{
    if (!buf) return;
    xSemaphoreTake(mux, portMAX_DELAY);
    int w = C.vw, h = C.vh;
    for (int px = 0; px < w; px++) {
        int lx = px * SCR_W / w;
        for (int py = 0; py < h; py++) buf[bidx(px, py, h)] = pal565[fb[py * SCR_H / h][lx]];
    }
    push_rect(C.vx, C.vy, w, h);
    xSemaphoreGive(mux);
}

/* ---------- FIT ---------- */
static const char *SIDE[4] = { "LEFT", "RIGHT", "TOP", "BOTTOM" };

static void fit_move(int side, int d)
{
    switch (side) {
    case 0: { int r = C.vx + C.vw - 1; int nx = C.vx + d; if (nx < 0) nx = 0; if (nx > r - 40) nx = r - 40; C.vx = nx; C.vw = r - nx + 1; break; }
    case 1: { int nw = C.vw + d; if (C.vx + nw > CV_W) nw = CV_W - C.vx; if (nw < 40) nw = 40; C.vw = nw; break; }
    case 2: { int b = C.vy + C.vh - 1; int ny = C.vy + d; if (ny < 0) ny = 0; if (ny > b - 20) ny = b - 20; C.vy = ny; C.vh = b - ny + 1; break; }
    case 3: { int nh = C.vh + d; if (C.vy + nh > CV_H) nh = CV_H - C.vy; if (nh < 20) nh = 20; C.vh = nh; break; }
    }
}

static void push_fit(int side, int frame)
{
    char line[24];
    fb_clear();
    snprintf(line, sizeof line, "FIT %s", SIDE[side]);
    fb_text((SCR_W - fb_text_w(line, 3)) / 2, 6, line, 3, C_TEXT);
    fb_text((SCR_W - fb_text_w("SW4 SW5 MOVE", 2)) / 2, 28, "SW4 SW5 MOVE", 2, C_DINO);
    fb_text((SCR_W - fb_text_w("SW6 OK", 2)) / 2, 42, "SW6 OK", 2, C_DINO);
    uint16_t blk = sw565(0, 0, 0), wht = sw565(255, 255, 255);
    uint16_t red = ((frame / 6) & 1) ? sw565(255, 30, 30) : sw565(255, 140, 140);
    for (int X = 0; X < CV_W; X++)
        for (int Y = 0; Y < CV_H; Y++) {
            uint16_t c = blk;
            if (X >= C.vx && X < C.vx + C.vw && Y >= C.vy && Y < C.vy + C.vh) {
                bool L = X == C.vx, R = X == C.vx + C.vw - 1, T = Y == C.vy, B = Y == C.vy + C.vh - 1;
                bool act = (side == 0 && L) || (side == 1 && R) || (side == 2 && T) || (side == 3 && B);
                if (act) c = red;
                else if (L || R || T || B) c = wht;
                else c = pal565[fb[(Y - C.vy) * SCR_H / C.vh][(X - C.vx) * SCR_W / C.vw]];
            }
            buf[bidx(X, Y, CV_H)] = c;
        }
    push_rect(0, 0, CV_W, CV_H);
}

void display_fit_blocking(void)
{
    for (int i = 0; i < 3; i++) {
        gpio_config_t g = { .pin_bit_mask = 1ULL << BTN[i], .mode = GPIO_MODE_INPUT, .pull_up_en = GPIO_PULLUP_ENABLE };
        gpio_config(&g);
    }
    printf("screen FIT: move the red side to the screen edge with SW4/SW5 (hold = fast), SW6 = OK\n");
    /* wait until no button is held */
    while (!gpio_get_level(BTN[0]) || !gpio_get_level(BTN[1]) || !gpio_get_level(BTN[2])) vTaskDelay(pdMS_TO_TICKS(20));
    int side = 0, frame = 0, prev[3] = { 1, 1, 1 };
    int64_t next_rep[3] = { 0 };
    TickType_t last = xTaskGetTickCount();
    while (side < 4) {
        int64_t now = esp_timer_get_time();
        for (int i = 0; i < 3; i++) {
            int l = gpio_get_level(BTN[i]);
            bool press = (prev[i] == 1 && l == 0);
            bool rep = (l == 0 && i != 2 && next_rep[i] && now >= next_rep[i]);
            if (press) next_rep[i] = now + 400000;
            if (rep) next_rep[i] = now + 70000;
            if (l == 1) next_rep[i] = 0;
            prev[i] = l;
            if (!(press || rep)) continue;
            int out = (side == 0 || side == 2) ? -1 : +1;
            if (i == 1) fit_move(side, out);                 /* SW5: outwards */
            else if (i == 0) fit_move(side, -out);           /* SW4: inwards */
            else { printf("screen FIT: %s side set\n", SIDE[side]); side++; }
        }
        if (side < 4) push_fit(side, frame++);
        vTaskDelayUntil(&last, pdMS_TO_TICKS(40));
    }
    C.fitted = 1;
    cfg_save();
    printf("screen FIT saved: x %d y %d w %d h %d\n", C.vx, C.vy, C.vw, C.vh);
    memset(buf, 0, CV_W * CV_H * 2);
    push_rect(0, 0, CV_W, CV_H);
    while (!gpio_get_level(BTN[2])) vTaskDelay(pdMS_TO_TICKS(20));   /* let go of SW6 */
}

void display_status(void)
{
    printf("screen: ST7735 portrait, visible x %d y %d w %d h %d%s, invert %u, bgr %u, flip %u, spi errors %lu\n",
           C.vx, C.vy, C.vw, C.vh, C.fitted ? " (fitted)" : " (not fitted)", C.invert, C.bgr, C.flip, (unsigned long)spi_errors);
}

bool display_command(int argc, char **argv)
{
    if (argc < 2 || strcmp(argv[0], "screen")) return false;
    bool ok = true;
    xSemaphoreTake(mux, portMAX_DELAY);
    if (!strcmp(argv[1], "fit")) {
        C.fitted = 0; cfg_save();
        printf("restarting into screen FIT...\n");
        vTaskDelay(pdMS_TO_TICKS(200));
        esp_restart();
    } else if (!strcmp(argv[1], "rect") && argc >= 6) {
        C.vx = atoi(argv[2]); C.vy = atoi(argv[3]); C.vw = atoi(argv[4]); C.vh = atoi(argv[5]);
        if (C.vx < 0) C.vx = 0;
        if (C.vy < 0) C.vy = 0;
        if (C.vw < 40) C.vw = 40;
        if (C.vh < 20) C.vh = 20;
        if (C.vx + C.vw > CV_W) C.vw = CV_W - C.vx;
        if (C.vy + C.vh > CV_H) C.vh = CV_H - C.vy;
        C.fitted = 1;
        memset(buf, 0, CV_W * CV_H * 2); push_rect(0, 0, CV_W, CV_H);
    } else if (!strcmp(argv[1], "invert")) C.invert ^= 1;
    else if (!strcmp(argv[1], "bgr")) C.bgr ^= 1;
    else if (!strcmp(argv[1], "flip")) C.flip ^= 1;
    else if (!strcmp(argv[1], "bl")) C.bl_on ^= 1;
    else ok = false;
    if (ok) { apply_cfg(); cfg_save(); }
    xSemaphoreGive(mux);
    if (ok) display_status();
    return ok;
}
