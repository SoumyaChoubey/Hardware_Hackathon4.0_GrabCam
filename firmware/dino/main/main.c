/*
 * Glyph S3 Lucid — DINO JUMP display test (Vision Gripper Hub v2.4)
 *
 * Screen: the Glyph's own small ST7735-compatible TFT on SPI (PCBCupid Glyph S3 Lucid pinout):
 * SCK GPIO35, MOSI GPIO36, CS GPIO21, DC GPIO12, RST GPIO42, backlight GPIO41.
 * The panel is addressed in portrait (setup 3 on the board) and the picture is turned in software.
 *
 * The visible part of the controller's memory is not documented, so it is measured on the board:
 * FIT mode shows an outline with one red side; SW4 / SW5 move the red side (hold = fast), SW6 accepts
 * it and goes to the next side. After 4 sides the rectangle is saved and the game fills exactly it.
 *
 * Jump: any of the 3 buttons (GPIO39, GPIO38, GPIO40), or Space/Enter on the USB console.
 * Servo (GPIO15) is not driven; the LED ring (GPIO16) is held dark.
 */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <ctype.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "driver/spi_master.h"
#include "driver/gpio.h"
#include "driver/rmt_tx.h"
#include "driver/usb_serial_jtag.h"
#include "driver/usb_serial_jtag_vfs.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "esp_random.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "led_strip_encoder.h"
#include "game.h"
#include "palette.h"

#define PIN_SCK   35
#define PIN_MOSI  36
#define PIN_CS    21
#define PIN_DC    12
#define PIN_RST   42
#define PIN_BL    41
#define PIN_RGB   33
#define PIN_RING  16
static const int BTN_PIN[3] = { 39, 38, 40 };
static const char *BTN_NAME[3] = { "SW4 (GPIO39)", "SW5 (GPIO38)", "SW6 (GPIO40)" };

/* Controller memory, seen as a landscape canvas: X = memory row (0..159), Y = 127 - memory column (0..127).
 * This panel's controller runs in its 128 x 160 memory mode (132-wide rows wrapped into diagonal stripes),
 * so the canvas is kept inside 128 x 160. The picture shows inside the rectangle (vx, vy, vw, vh). */
#define CV_W 160
#define CV_H 128

/* ---------- settings (saved) ---------- */
typedef struct {
    int16_t vx, vy, vw, vh;          /* visible rectangle on the canvas */
    uint8_t fitted, invert, bgr, flip, bl_on;
    uint32_t hi;
} cfg_t;
static cfg_t CFG = { .vx = 0, .vy = 24, .vw = 160, .vh = 80, .fitted = 0, .invert = 1, .bgr = 1, .flip = 0, .bl_on = 1 };

static void cfg_load(void)
{
    nvs_handle_t h; cfg_t t; size_t sz = sizeof t;
    if (nvs_open("dino4", NVS_READONLY, &h) != ESP_OK) return;
    if (nvs_get_blob(h, "c", &t, &sz) == ESP_OK && sz == sizeof t) CFG = t;
    nvs_close(h);
}
static void cfg_save(void)
{
    nvs_handle_t h;
    if (nvs_open("dino4", NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_blob(h, "c", &CFG, sizeof CFG); nvs_commit(h); nvs_close(h);
}

/* ---------- RGB status LED ---------- */
static rmt_channel_handle_t rgb_ch;
static rmt_encoder_handle_t rgb_enc;
static void rgb(uint8_t r, uint8_t g, uint8_t b)
{
    static const rmt_transmit_config_t tc = { .loop_count = 0 };
    uint8_t grb[3] = { g, r, b };
    rmt_transmit(rgb_ch, rgb_enc, grb, 3, &tc);
    rmt_tx_wait_all_done(rgb_ch, 20);
}
static void rgb_init(void)
{
    rmt_tx_channel_config_t c = { .clk_src = RMT_CLK_SRC_DEFAULT, .resolution_hz = 10000000,
                                  .mem_block_symbols = 48, .trans_queue_depth = 2, .gpio_num = PIN_RGB };
    rmt_new_tx_channel(&c, &rgb_ch);
    led_strip_encoder_config_t ec = { .resolution = 10000000 };
    rmt_new_led_strip_encoder(&ec, &rgb_enc);
    rmt_enable(rgb_ch);
}

/* ---------- ST7735 ---------- */
static spi_device_handle_t lcd;
static uint16_t *buf;                       /* outgoing pixels in memory order, DMA-capable, up to CV_W*CV_H */
static uint16_t pal565[C_NCOLOURS];
static SemaphoreHandle_t lcd_mux;

static uint16_t sw565(uint8_t r, uint8_t g, uint8_t b)
{
    uint16_t c = ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3);
    return (uint16_t)((c >> 8) | (c << 8));
}

static uint32_t spi_errors;

/* The ESP32-S3 SPI sends at most 32 KB per transaction, so big writes go in 16 KB pieces. */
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
static void lcd_cmd(uint8_t c, const uint8_t *d, size_t n) { lcd_send(&c, 1, 0); lcd_send(d, n, 1); }

static void lcd_apply_cfg(void)
{
    uint8_t mad = (CFG.flip ? 0xC0 : 0x00) | (CFG.bgr ? 0x08 : 0x00);   /* portrait; flip = 180 degrees */
    lcd_cmd(0x36, &mad, 1);
    lcd_cmd(CFG.invert ? 0x21 : 0x20, NULL, 0);
    gpio_set_level(PIN_BL, CFG.bl_on);
}

static void lcd_init(void)
{
    gpio_config_t o = { .pin_bit_mask = (1ULL << PIN_DC) | (1ULL << PIN_RST) | (1ULL << PIN_BL), .mode = GPIO_MODE_OUTPUT };
    gpio_config(&o);
    gpio_set_level(PIN_BL, 0);
    spi_bus_config_t bc = { .mosi_io_num = PIN_MOSI, .miso_io_num = -1, .sclk_io_num = PIN_SCK,
                            .quadwp_io_num = -1, .quadhd_io_num = -1, .max_transfer_sz = CV_W * CV_H * 2 };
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
    lcd_apply_cfg();
    lcd_cmd(0x13, NULL, 0); vTaskDelay(pdMS_TO_TICKS(10));
    lcd_cmd(0x29, NULL, 0); vTaskDelay(pdMS_TO_TICKS(20));
    gpio_set_level(PIN_BL, CFG.bl_on);

    buf = heap_caps_malloc(CV_W * CV_H * 2, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    for (int i = 0; i < C_NCOLOURS; i++) pal565[i] = sw565(PALETTE[i][0], PALETTE[i][1], PALETTE[i][2]);
}

/* Send canvas rectangle (x, y, w, h) whose pixels are already in buf in memory order:
 * for each canvas column X (= memory row), canvas Y from bottom to top (= memory columns rising). */
static void lcd_push_rect(int x, int y, int w, int h)
{
    int c0 = (CV_H - 1) - (y + h - 1), c1 = (CV_H - 1) - y;
    uint8_t ca[4] = { 0, (uint8_t)c0, 0, (uint8_t)c1 };
    uint8_t ra[4] = { 0, (uint8_t)x, 0, (uint8_t)(x + w - 1) };
    lcd_cmd(0x2A, ca, 4);
    lcd_cmd(0x2B, ra, 4);
    lcd_cmd(0x2C, NULL, 0);
    lcd_send(buf, (size_t)w * h * 2, 1);
}
/* index into buf for pixel (px, py) of a w x h rectangle */
static inline int bidx(int px, int py, int h) { return px * h + (h - 1 - py); }

/* game (128x64 logical) scaled into the visible rectangle */
static void push_game(void)
{
    int w = CFG.vw, h = CFG.vh;
    for (int px = 0; px < w; px++) {
        int lx = px * SCR_W / w;
        for (int py = 0; py < h; py++) buf[bidx(px, py, h)] = pal565[fb[py * SCR_H / h][lx]];
    }
    lcd_push_rect(CFG.vx, CFG.vy, w, h);
}

/* ---------- FIT mode ---------- */
static volatile bool fitting;
static int fit_side;                         /* 0 left, 1 right, 2 top, 3 bottom */
static const char *SIDE_NAME[4] = { "LEFT", "RIGHT", "TOP", "BOTTOM" };

static void fit_move(int d)
{
    int16_t *x = &CFG.vx, *y = &CFG.vy, *w = &CFG.vw, *h = &CFG.vh;
    switch (fit_side) {
    case 0: { int r = *x + *w - 1; int nx = *x + d; if (nx < 0) nx = 0; if (nx > r - 40) nx = r - 40; *x = nx; *w = r - nx + 1; break; }
    case 1: { int nw = *w + d; if (*x + nw > CV_W) nw = CV_W - *x; if (nw < 40) nw = 40; *w = nw; break; }
    case 2: { int b = *y + *h - 1; int ny = *y + d; if (ny < 0) ny = 0; if (ny > b - 20) ny = b - 20; *y = ny; *h = b - ny + 1; break; }
    case 3: { int nh = *h + d; if (*y + nh > CV_H) nh = CV_H - *y; if (nh < 20) nh = 20; *h = nh; break; }
    }
}

static void push_fit(int frame)
{
    /* the whole controller memory: black, text inside the rectangle, outline with the active side red */
    char line[24];
    fb_clear();
    snprintf(line, sizeof line, "FIT %s", SIDE_NAME[fit_side]);
    fb_text((SCR_W - fb_text_w(line, 3)) / 2, 6, line, 3, C_TEXT);
    fb_text((SCR_W - fb_text_w("SW4 SW5 MOVE", 2)) / 2, 28, "SW4 SW5 MOVE", 2, C_DINO);
    fb_text((SCR_W - fb_text_w("SW6 OK", 2)) / 2, 42, "SW6 OK", 2, C_DINO);

    uint16_t blk = sw565(0, 0, 0), wht = sw565(255, 255, 255), red = sw565(255, 30, 30);
    for (int X = 0; X < CV_W; X++)
        for (int Y = 0; Y < CV_H; Y++) {
            uint16_t c = blk;
            int in = X >= CFG.vx && X < CFG.vx + CFG.vw && Y >= CFG.vy && Y < CFG.vy + CFG.vh;
            if (in) {
                bool L = X == CFG.vx, R = X == CFG.vx + CFG.vw - 1, T = Y == CFG.vy, B = Y == CFG.vy + CFG.vh - 1;
                bool act = (fit_side == 0 && L) || (fit_side == 1 && R) || (fit_side == 2 && T) || (fit_side == 3 && B);
                if (act) c = ((frame / 6) & 1) ? red : sw565(255, 140, 140);
                else if (L || R || T || B) c = wht;
                else c = pal565[fb[(Y - CFG.vy) * SCR_H / CFG.vh][(X - CFG.vx) * SCR_W / CFG.vw]];
            }
            buf[bidx(X, Y, CV_H)] = c;
        }
    lcd_push_rect(0, 0, CV_W, CV_H);
}

/* ---------- inputs ---------- */
static volatile bool jump_req;
static volatile int btn_event = -1;          /* index of a pressed (or auto-repeating) button */
static uint32_t press_count[3];

static void print_status(void)
{
    printf("DINO-TEST: ST7735 portrait | visible rect x %d y %d w %d h %d%s | invert %u | bgr %u | flip %u | backlight %s"
           " | spi errors %lu | presses SW4 %lu, SW5 %lu, SW6 %lu\n",
           CFG.vx, CFG.vy, CFG.vw, CFG.vh, fitting ? " (fitting)" : (CFG.fitted ? " (fitted)" : ""),
           CFG.invert, CFG.bgr, CFG.flip, CFG.bl_on ? "high" : "low", (unsigned long)spi_errors,
           (unsigned long)press_count[0], (unsigned long)press_count[1], (unsigned long)press_count[2]);
}

static void buttons_task(void *arg)
{
    bool usable[3]; int stable[3], cnt[3] = {0}; int64_t down_at[3] = {0}, next_rep[3] = {0};
    for (int i = 0; i < 3; i++) {
        gpio_config_t g = { .pin_bit_mask = 1ULL << BTN_PIN[i], .mode = GPIO_MODE_INPUT, .pull_up_en = GPIO_PULLUP_ENABLE };
        gpio_config(&g);
    }
    vTaskDelay(pdMS_TO_TICKS(30));
    for (int i = 0; i < 3; i++) { stable[i] = gpio_get_level(BTN_PIN[i]); usable[i] = stable[i]; }
    for (;;) {
        int64_t now = esp_timer_get_time();
        for (int i = 0; i < 3; i++) {
            int l = gpio_get_level(BTN_PIN[i]);
            if (l != stable[i]) {
                if (++cnt[i] >= 2) {
                    stable[i] = l; cnt[i] = 0;
                    if (l) usable[i] = true;
                    else if (usable[i]) {
                        jump_req = true; btn_event = i; press_count[i]++;
                        down_at[i] = now; next_rep[i] = now + 400000;
                        printf("button %s pressed\n", BTN_NAME[i]);
                    }
                }
            } else {
                cnt[i] = 0;
                /* hold to repeat (only used while fitting, for SW4 / SW5) */
                if (!l && usable[i] && fitting && i != 2 && down_at[i] && now >= next_rep[i]) { btn_event = i; next_rep[i] = now + 70000; }
            }
        }
        vTaskDelay(pdMS_TO_TICKS(8));
    }
}

static void help(void)
{
    printf("\nDINO JUMP. Space or Enter = jump. Screen (saved):\n"
           "  fit              fit the picture to the screen again (SW4/SW5 move the red side, SW6 OK)\n"
           "  rect <x> <y> <w> <h>   set the visible rectangle directly (now %d %d %d %d)\n"
           "  invert | bgr | flip | bl   colours inverted / red-blue swapped / upside-down / backlight\n"
           "  status           show the settings\n\n", CFG.vx, CFG.vy, CFG.vw, CFG.vh);
}

static void start_fit(void) { fit_side = 0; fitting = true; printf("FIT: move the red LEFT side to the screen edge (SW4/SW5), SW6 = OK\n"); }

static void console_task(void *arg)
{
    usb_serial_jtag_driver_config_t uc = USB_SERIAL_JTAG_DRIVER_CONFIG_DEFAULT();
    usb_serial_jtag_driver_install(&uc);
    usb_serial_jtag_vfs_use_driver();
    setvbuf(stdin, NULL, _IONBF, 0);
    char line[48]; int len = 0;
    for (;;) {
        int c = fgetc(stdin);
        if (c == EOF) { vTaskDelay(pdMS_TO_TICKS(10)); continue; }
        if (c == ' ' && len == 0) { jump_req = true; continue; }
        if (c != '\r' && c != '\n') { if (isprint(c) && len < (int)sizeof line - 1) line[len++] = c; continue; }
        line[len] = 0; len = 0;
        char *a = strtok(line, " ");
        if (!a) { jump_req = true; continue; }
        xSemaphoreTake(lcd_mux, portMAX_DELAY);
        bool changed = true;
        if (!strcmp(a, "invert")) CFG.invert ^= 1;
        else if (!strcmp(a, "bgr")) CFG.bgr ^= 1;
        else if (!strcmp(a, "flip")) CFG.flip ^= 1;
        else if (!strcmp(a, "bl")) CFG.bl_on ^= 1;
        else if (!strcmp(a, "rect")) {
            char *p[4]; for (int i = 0; i < 4; i++) p[i] = strtok(NULL, " ");
            if (p[3]) { CFG.vx = atoi(p[0]); CFG.vy = atoi(p[1]); CFG.vw = atoi(p[2]); CFG.vh = atoi(p[3]); CFG.fitted = 1; }
        } else changed = false;
        if (changed) {
            if (CFG.vx < 0) CFG.vx = 0;
            if (CFG.vy < 0) CFG.vy = 0;
            if (CFG.vw < 40) CFG.vw = 40;
            if (CFG.vh < 20) CFG.vh = 20;
            if (CFG.vx + CFG.vw > CV_W) CFG.vw = CV_W - CFG.vx;
            if (CFG.vy + CFG.vh > CV_H) CFG.vh = CV_H - CFG.vy;
            lcd_apply_cfg(); cfg_save(); print_status();
        }
        xSemaphoreGive(lcd_mux);
        if (!changed) {
            if (!strcmp(a, "fit")) start_fit();
            else if (!strcmp(a, "status")) print_status();
            else if (!strcmp(a, "help") || !strcmp(a, "?")) help();
            else jump_req = true;
        }
    }
}

/* ---------- main ---------- */
void app_main(void)
{
    gpio_reset_pin(PIN_RING); gpio_set_direction(PIN_RING, GPIO_MODE_OUTPUT); gpio_set_level(PIN_RING, 0);

    esp_err_t e = nvs_flash_init();
    if (e == ESP_ERR_NVS_NO_FREE_PAGES || e == ESP_ERR_NVS_NEW_VERSION_FOUND) { nvs_flash_erase(); nvs_flash_init(); }
    cfg_load();

    rgb_init();
    rgb(0, 0, 10);
    lcd_mux = xSemaphoreCreateMutex();
    lcd_init();
    if (!CFG.fitted) start_fit();
    rgb(0, 12, 0);

    xTaskCreate(buttons_task, "btn", 3072, NULL, 6, NULL);
    xTaskCreate(console_task, "con", 4096, NULL, 4, NULL);

    game_t g;
    game_init(&g, esp_random(), CFG.hi);
    TickType_t last = xTaskGetTickCount();
    int64_t next_status = 0;
    int frame = 0;
    bool was_fitting = false;
    for (;;) {
        bool j = jump_req; jump_req = false;
        int btn = btn_event; btn_event = -1;
        frame++;
        xSemaphoreTake(lcd_mux, portMAX_DELAY);
        if (fitting) {
            was_fitting = true;
            /* SW5 moves the red side outwards (bigger picture), SW4 inwards */
            int out = (fit_side == 0 || fit_side == 2) ? -1 : +1;
            if (btn == 1) fit_move(out);
            else if (btn == 0) fit_move(-out);
            else if (btn == 2) {
                printf("FIT: %s side set\n", SIDE_NAME[fit_side]);
                if (++fit_side == 4) {
                    fitting = false; CFG.fitted = 1; cfg_save();
                    printf("FIT done and saved: x %d y %d w %d h %d\n", CFG.vx, CFG.vy, CFG.vw, CFG.vh);
                } else printf("FIT: now move the red %s side (SW4/SW5), SW6 = OK\n", SIDE_NAME[fit_side]);
            }
            if (fitting) push_fit(frame);
        }
        if (!fitting) {
            if (was_fitting) {                          /* clear leftovers outside the rectangle, then start fresh */
                memset(buf, 0, CV_W * CV_H * 2); lcd_push_rect(0, 0, CV_W, CV_H);
                game_init(&g, esp_random(), CFG.hi); j = false; was_fitting = false;
            }
            bool over = game_step(&g, j);
            if (j) rgb(0, 4, 14); else if ((g.frame & 7) == 0) rgb(0, 12, 0);
            if (over) {
                printf("game over: score %lu, hi %lu\n", (unsigned long)g.score, (unsigned long)g.hi);
                if (g.new_hi) { CFG.hi = g.hi; cfg_save(); }
            }
            game_draw(&g);
            push_game();
        }
        xSemaphoreGive(lcd_mux);
        int64_t now = esp_timer_get_time();
        if (now > next_status && now < 120000000) { print_status(); next_status = now + 3000000; }
        vTaskDelayUntil(&last, pdMS_TO_TICKS(33));
    }
}
