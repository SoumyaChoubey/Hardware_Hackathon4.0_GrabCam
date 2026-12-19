/*
 * Vision Gripper Hub v2.4 — Glyph S3 Lucid (U1, ESP32-S3) firmware
 *
 * Drives the MG995 gripper servo and the 16-LED ring, talks to the camera over the
 * camera link, reads the Glyph's 3 buttons and offers a command console on the USB-C port.
 * Pins (from the v2.4 fact sheet): link RX GPIO13 / TX GPIO14, servo GPIO15, ring GPIO16,
 * on-board RGB LED GPIO33, buttons GPIO39 / GPIO38 / GPIO40, I2C (display) GPIO4 / GPIO5.
 *
 * Safety limits from the fact sheet: servo pulses held inside 1000..2000 us, moves of at most
 * ~2 degrees per 20 ms, ring capped at 30 % and dimmed while the servo moves.
 */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <ctype.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "driver/ledc.h"
#include "driver/gpio.h"
#include "driver/uart.h"
#include "driver/rmt_tx.h"
#include "driver/i2c_master.h"
#include "driver/usb_serial_jtag.h"
#include "driver/temperature_sensor.h"
#include "driver/usb_serial_jtag_vfs.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "led_strip_encoder.h"
#include "gripper_link.h"
#include "display.h"
#include "heatmodel.h"

#define FW_VERSION "1.6.2"
static const char *TAG = "glyph";

/* ---- pins (fact sheet section 2) ---- */
#define PIN_LINK_RX   13
#define PIN_LINK_TX   14
#define PIN_SERVO     15
#define PIN_RING      16
#define PIN_RGB       33
#define PIN_SW4       39   /* button beside the display: GRIP    */
#define PIN_SW5       38   /* button beside the display: RELEASE */
#define PIN_SW6       40   /* button beside the display: LEARN   */
#define PIN_SDA       4
#define PIN_SCL       5
#define LINK_UART     UART_NUM_1

/* ---- hard limits (not changeable from the console) ---- */
#define SERVO_MIN_US        1000
#define SERVO_MAX_US        2000
#define SERVO_STEP_US       11     /* per 20 ms tick: about 2 degrees on an MG995 */
#define RING_LEDS           16
#define RING_CAP_PCT        30

/* ---- settings kept in flash, changeable with "set ..." ---- */
typedef struct {
    uint16_t open_us, closed_us;   /* servo pulse for jaws fully open / fully closed */
    uint16_t jaw_px;               /* object width in camera pixels that just fills the open jaws */
    uint16_t squeeze_us;           /* how far past the measured width to close */
    uint8_t  ring_pct;             /* light level for pictures */
} settings_t;

static settings_t S = { .open_us = 1000, .closed_us = 2000, .jaw_px = 200, .squeeze_us = 40, .ring_pct = 25 };

static void settings_load(void)
{
    nvs_handle_t h;
    if (nvs_open("glyph", NVS_READONLY, &h) != ESP_OK) return;
    settings_t t; size_t sz = sizeof t;
    if (nvs_get_blob(h, "s", &t, &sz) == ESP_OK && sz == sizeof t) S = t;
    nvs_close(h);
}
/* names of the taught objects (slot 0 = the wire cutter) */
static char obj_name[TAUGHT_SLOTS][12] = { "WIRE CUTTER", "OBJECT 2", "OBJECT 3", "OBJECT 4" };
static void names_load(void)
{
    nvs_handle_t h; size_t sz = sizeof obj_name;
    if (nvs_open("glyph", NVS_READONLY, &h) != ESP_OK) return;
    char t[TAUGHT_SLOTS][12];
    if (nvs_get_blob(h, "names", t, &sz) == ESP_OK && sz == sizeof obj_name) memcpy(obj_name, t, sizeof t);
    nvs_close(h);
}
static void names_save(void)
{
    nvs_handle_t h;
    if (nvs_open("glyph", NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_blob(h, "names", obj_name, sizeof obj_name); nvs_commit(h); nvs_close(h);
}

static void settings_save(void)
{
    nvs_handle_t h;
    if (nvs_open("glyph", NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_blob(h, "s", &S, sizeof S); nvs_commit(h); nvs_close(h);
}

static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

/* ======================= power: activity / idle ======================= */
/* Anything a person does (button, console command, gripper action, a warning) counts as activity.
   With no activity for scr_idle_s the screen and backlight sleep and the status LED dims;
   the next activity wakes them at once. */
static volatile int64_t last_activity;
static uint16_t scr_idle_s = 60;               /* 0 = screen never sleeps */
static uint8_t  scr_enabled = 0;               /* screen disabled by default (saves power); "screen on" enables */
static TaskHandle_t display_th, servo_th;
static void activity(void)
{
    last_activity = esp_timer_get_time();
    if (display_th) xTaskNotifyGive(display_th);
}
static void scr_idle_load(void)
{
    nvs_handle_t h; uint16_t v;
    if (nvs_open("glyph", NVS_READONLY, &h) != ESP_OK) return;
    if (nvs_get_u16(h, "scr_idle", &v) == ESP_OK && v <= 3600) scr_idle_s = v;
    uint8_t en;
    if (nvs_get_u8(h, "scr_on", &en) == ESP_OK) scr_enabled = en ? 1 : 0;
    nvs_close(h);
}
static void scr_idle_save(void)
{
    nvs_handle_t h;
    if (nvs_open("glyph", NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_u16(h, "scr_idle", scr_idle_s); nvs_set_u8(h, "scr_on", scr_enabled); nvs_commit(h); nvs_close(h);
}

/* ======================= thermal ======================= */
/* Chip temperature steps: 0 OK, 1 WARM (ring dimmer), 2 HOT (ring dim, screen warns),
   3 TOO HOT (no new grips / teach / learn until it cools; opening is always allowed).
   5 C hysteresis so it does not flicker between steps. */
#define TH_WARM_C   55
#define TH_HOT_C    65
#define TH_STOP_C   75
static temperature_sensor_handle_t tsens;
static volatile float chip_c = 0;
static volatile int th_level = 0;
static const char *const th_name[] = { "OK", "WARM", "HOT", "TOO HOT" };

/* ---- learning heat model ---- */
static heat_model_t hm;
static volatile float pred60 = 0;          /* predicted chip temperature in 60 s at the current load */
static volatile bool link_busy;            /* camera link in use (camera work) */
static volatile int ring_now_pct;          /* last ring level sent */
static volatile bool servo_limp;           /* servo pulses stopped (no holding force) */
static int level_of(float c) { return c >= TH_STOP_C ? 3 : c >= TH_HOT_C ? 2 : c >= TH_WARM_C ? 1 : 0; }

static void heat_weights_load(void)
{
    nvs_handle_t h; float w[HM_N]; size_t sz = sizeof w;
    if (nvs_open("glyph", NVS_READONLY, &h) != ESP_OK) return;
    if (nvs_get_blob(h, "heat", w, &sz) == ESP_OK && sz == sizeof w) { hm_set_weights(&hm, w); hm.updates = 20; printf("heat model: loaded what it learned before\n"); }
    nvs_close(h);
}
static void heat_weights_save(void)
{
    nvs_handle_t h; float w[HM_N];
    hm_get_weights(&hm, w);
    if (nvs_open("glyph", NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_blob(h, "heat", w, sizeof w); nvs_commit(h); nvs_close(h);
}

static void current_loads(float l[HM_LOADS]);

/* once a second: read the chip, teach the model, predict a minute ahead, set the heat level */
static void thermal_poll(void)
{
    float c, l[HM_LOADS];
    if (!tsens || temperature_sensor_get_celsius(tsens, &c) != ESP_OK) return;
    chip_c = c;
    current_loads(l);
    hm_sample(&hm, c, l);
    pred60 = hm_predict(&hm, l, 60);
    /* now: real temperature with 5 C hysteresis. ahead: once the model is trusted, a predicted WARM / HOT
       starts dimming early (never the full stop - that only comes from the real temperature) */
    int up = level_of(c), down = level_of(c + 5);
    if (hm_ready(&hm)) { int ahead = level_of(pred60); if (ahead > 2) ahead = 2; if (ahead > up) up = ahead; if (ahead > down) down = ahead; }
    int lv = th_level;
    if (up > lv) lv = up; else if (down < lv) lv = down;
    if (lv != th_level) { printf("thermal: chip %.0f C, in 1 min %.0f C -> %s\n", c, pred60, th_name[lv]); th_level = lv; activity(); }
}

static void heat_task(void *arg)
{
    TickType_t last = xTaskGetTickCount(); int n = 0;
    for (;;) {
        thermal_poll();
        if (++n % 300 == 0 && hm_ready(&hm)) heat_weights_save();      /* keep what it learned, every 5 min */
        vTaskDelayUntil(&last, pdMS_TO_TICKS(1000));
    }
}

/* Would gripping now push the chip past the stop temperature within a minute? */
static bool grip_would_overheat(float *pred)
{
    float l[HM_LOADS] = { 1.0f, 0, 0 };
    *pred = hm_predict(&hm, l, 60);
    return hm_ready(&hm) && chip_c >= TH_HOT_C - 5 && *pred >= TH_STOP_C;
}

static void thermal_init(void)
{
    temperature_sensor_config_t c = TEMPERATURE_SENSOR_CONFIG_DEFAULT(20, 100);
    if (temperature_sensor_install(&c, &tsens) != ESP_OK || temperature_sensor_enable(tsens) != ESP_OK) {
        tsens = NULL; printf("thermal: chip temperature sensor not available\n"); return;
    }
    hm_init(&hm);
    heat_weights_load();
    xTaskCreate(heat_task, "heat", 4096, NULL, 3, NULL);
}

/* ring brightness limit for the current temperature */
static int ring_cap(void) { return th_level >= 2 ? 8 : th_level == 1 ? 15 : 30; }

/* ======================= servo ======================= */
static volatile int servo_target_us, servo_now_us;

static void servo_write(int us)
{
    uint32_t duty = (uint32_t)us * 16384u / 20000u;   /* 14-bit, 20 ms period */
    ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, duty);
    ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0);
}

static void servo_start(int us)
{
    ledc_timer_config_t t = { .speed_mode = LEDC_LOW_SPEED_MODE, .duty_resolution = LEDC_TIMER_14_BIT,
                              .timer_num = LEDC_TIMER_0, .freq_hz = 50, .clk_cfg = LEDC_AUTO_CLK };
    ledc_timer_config(&t);
    us = clampi(us, SERVO_MIN_US, SERVO_MAX_US);
    ledc_channel_config_t c = { .gpio_num = PIN_SERVO, .speed_mode = LEDC_LOW_SPEED_MODE, .channel = LEDC_CHANNEL_0,
                                .timer_sel = LEDC_TIMER_0, .duty = (uint32_t)us * 16384u / 20000u, .hpoint = 0 };
    ledc_channel_config(&c);
    servo_now_us = servo_target_us = us;
}

static void servo_task(void *arg)
{
    TickType_t last = xTaskGetTickCount();
    bool limp = false; int64_t still_since = esp_timer_get_time();
    for (;;) {
        int now = servo_now_us, tgt = servo_target_us;
        if (now != tgt) {
            now += clampi(tgt - now, -SERVO_STEP_US, SERVO_STEP_US);
            servo_now_us = now;
            servo_write(now);
            limp = false; servo_limp = false; still_since = esp_timer_get_time();
            vTaskDelayUntil(&last, pdMS_TO_TICKS(20));     /* moving: one step every 20 ms */
            continue;
        }
        if (!limp && now == S.open_us && esp_timer_get_time() - still_since > 10000000) {
            /* open jaws need no holding force - stop the pulses so the servo stops buzzing and warming */
            servo_write(0);
            limp = true; servo_limp = true;
        }
        /* not moving: sleep until servo_go() wakes us (or 1 s to time the 10 s limp) */
        ulTaskNotifyTake(pdTRUE, limp ? portMAX_DELAY : pdMS_TO_TICKS(1000));
        last = xTaskGetTickCount();
    }
}

static void servo_go(int us) { servo_target_us = clampi(us, SERVO_MIN_US, SERVO_MAX_US); if (servo_th) xTaskNotifyGive(servo_th); }
static bool servo_moving(void) { return servo_now_us != servo_target_us; }

/* ======================= LEDs (ring + on-board RGB) ======================= */
static rmt_channel_handle_t ring_ch, rgb_ch;
static rmt_encoder_handle_t ring_enc, rgb_enc;
static const rmt_transmit_config_t tx_cfg = { .loop_count = 0 };
static SemaphoreHandle_t led_mux;

static void leds_init(void)
{
    led_mux = xSemaphoreCreateMutex();
    rmt_tx_channel_config_t c = { .clk_src = RMT_CLK_SRC_DEFAULT, .resolution_hz = 10000000,
                                  .mem_block_symbols = 48, .trans_queue_depth = 2, .gpio_num = PIN_RING };
    ESP_ERROR_CHECK(rmt_new_tx_channel(&c, &ring_ch));
    c.gpio_num = PIN_RGB;
    ESP_ERROR_CHECK(rmt_new_tx_channel(&c, &rgb_ch));
    led_strip_encoder_config_t ec = { .resolution = 10000000 };
    ESP_ERROR_CHECK(rmt_new_led_strip_encoder(&ec, &ring_enc));
    ESP_ERROR_CHECK(rmt_new_led_strip_encoder(&ec, &rgb_enc));
    ESP_ERROR_CHECK(rmt_enable(ring_ch));
    ESP_ERROR_CHECK(rmt_enable(rgb_ch));
}

/* pct = 0..100 of full brightness, capped at RING_CAP_PCT */
static void ring_pixels(const uint8_t rgb[RING_LEDS][3], int pct)
{
    static uint8_t grb[RING_LEDS * 3];
    pct = clampi(pct, 0, ring_cap());
    int lit = 0;
    for (int i = 0; i < RING_LEDS; i++) if (rgb[i][0] | rgb[i][1] | rgb[i][2]) lit++;
    ring_now_pct = lit ? pct * lit / RING_LEDS : 0;
    xSemaphoreTake(led_mux, portMAX_DELAY);
    for (int i = 0; i < RING_LEDS; i++) {
        grb[i * 3 + 0] = rgb[i][1] * pct / 100;
        grb[i * 3 + 1] = rgb[i][0] * pct / 100;
        grb[i * 3 + 2] = rgb[i][2] * pct / 100;
    }
    rmt_transmit(ring_ch, ring_enc, grb, sizeof grb, &tx_cfg);
    rmt_tx_wait_all_done(ring_ch, 50);
    xSemaphoreGive(led_mux);
}

static void ring_fill(uint8_t r, uint8_t g, uint8_t b, int pct)
{
    uint8_t px[RING_LEDS][3];
    for (int i = 0; i < RING_LEDS; i++) { px[i][0] = r; px[i][1] = g; px[i][2] = b; }
    ring_pixels(px, pct);
}
static void ring_off(void) { ring_fill(0, 0, 0, 0); }

static uint8_t rgb_last[3];
static bool rgb_dim;
static void rgb_set(uint8_t r, uint8_t g, uint8_t b)
{
    rgb_last[0] = r; rgb_last[1] = g; rgb_last[2] = b;
    if (rgb_dim) { r = r ? (r + 3) / 4 : 0; g = g ? (g + 3) / 4 : 0; b = b ? (b + 3) / 4 : 0; }   /* idle: a quarter */
    uint8_t grb[3] = { g, r, b };
    xSemaphoreTake(led_mux, portMAX_DELAY);
    rmt_transmit(rgb_ch, rgb_enc, grb, 3, &tx_cfg);
    rmt_tx_wait_all_done(rgb_ch, 50);
    xSemaphoreGive(led_mux);
}
/* status colours on the Glyph's own LED, kept dim */
#define RGB_BOOT()    rgb_set(0, 0, 12)
#define RGB_READY()   rgb_set(0, 12, 0)
#define RGB_BUSY()    rgb_set(0, 8, 12)
#define RGB_NOCAM()   rgb_set(14, 8, 0)
#define RGB_ERROR()   rgb_set(16, 0, 0)

static void ring_spin(uint8_t r, uint8_t g, uint8_t b, int laps)
{
    uint8_t px[RING_LEDS][3];
    for (int step = 0; step < laps * RING_LEDS; step++) {
        for (int i = 0; i < RING_LEDS; i++) {
            int d = (step - i + RING_LEDS) % RING_LEDS;
            int k = d == 0 ? 255 : d == 1 ? 90 : d == 2 ? 25 : 0;
            px[i][0] = r * k / 255; px[i][1] = g * k / 255; px[i][2] = b * k / 255;
        }
        ring_pixels(px, 20);
        vTaskDelay(pdMS_TO_TICKS(30));
    }
    ring_off();
}

static void ring_blink(uint8_t r, uint8_t g, uint8_t b, int times)
{
    for (int i = 0; i < times; i++) {
        ring_fill(r, g, b, 10); vTaskDelay(pdMS_TO_TICKS(150));
        ring_off();             vTaskDelay(pdMS_TO_TICKS(150));
    }
}

/* ======================= camera link ======================= */
static QueueHandle_t rx_q;
static SemaphoreHandle_t link_mux;
static uint8_t link_seq;
static bool cam_online, cam_ok, cam_has_bg;

static volatile uint32_t link_rx_bytes;   /* wire check: bytes received from the camera since start */

static void link_rx_task(void *arg)
{
    link_parser_t p; link_parser_reset(&p);
    uint8_t b[64];
    for (;;) {
        /* sleep until a byte arrives, then take whatever else is waiting */
        int n = uart_read_bytes(LINK_UART, b, 1, portMAX_DELAY);
        if (n == 1) {
            size_t av = 0;
            uart_get_buffered_data_len(LINK_UART, &av);
            if (av > sizeof b - 1) av = sizeof b - 1;
            if (av) { int m = uart_read_bytes(LINK_UART, b + 1, av, 0); if (m > 0) n += m; }
        }
        if (n > 0) link_rx_bytes += n;
        for (int i = 0; i < n; i++) {
            if (link_feed(&p, b[i])) xQueueSend(rx_q, &p.f, 0);
        }
    }
}

/* The link pins can be swapped in software: if the TX/RX wires are crossed the other way round,
 * the Glyph still finds the camera. The TX pin uses the weakest drive, so a moment of both sides
 * driving the same wire while trying the swapped setting stays harmless. */
static bool link_swapped;
static void link_apply_pins(void)
{
    int tx = link_swapped ? PIN_LINK_RX : PIN_LINK_TX, rx = link_swapped ? PIN_LINK_TX : PIN_LINK_RX;
    /* release both pins first: uart_set_pin does not unhook a pin that was TX before */
    gpio_reset_pin(PIN_LINK_TX);
    gpio_reset_pin(PIN_LINK_RX);
    uart_set_pin(LINK_UART, tx, rx, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
    gpio_set_drive_capability(tx, GPIO_DRIVE_CAP_0);
    gpio_pullup_en(rx);
    /* no uart_flush_input() here: it waits for the receive task's lock, and that higher-priority task
       takes the lock straight back, so the caller would wait forever. Stray bytes fail the CRC anyway. */
}

static void link_init(void)
{
    uart_config_t uc = { .baud_rate = LINK_BAUD, .data_bits = UART_DATA_8_BITS, .parity = UART_PARITY_DISABLE,
                         .stop_bits = UART_STOP_BITS_1, .flow_ctrl = UART_HW_FLOWCTRL_DISABLE, .source_clk = UART_SCLK_DEFAULT };
    ESP_ERROR_CHECK(uart_driver_install(LINK_UART, 2048, 512, 0, NULL, 0));
    ESP_ERROR_CHECK(uart_param_config(LINK_UART, &uc));
    link_apply_pins();
    rx_q = xQueueCreate(32, sizeof(link_frame_t));
    link_mux = xSemaphoreCreateRecursiveMutex();
    xTaskCreate(link_rx_task, "link_rx", 3072, NULL, 6, NULL);
}

/* Send a command and wait for the reply with the same seq. Returns true if one arrived. */
static bool link_request(uint8_t cmd, const uint8_t *pl, uint8_t len, link_frame_t *reply, int timeout_ms)
{
    uint8_t out[LINK_MAX_PAYLOAD + 5];
    link_frame_t f;
    xSemaphoreTakeRecursive(link_mux, portMAX_DELAY);
    if (cmd != CMD_PING) link_busy = true;
    while (xQueueReceive(rx_q, &f, 0) == pdTRUE) {}       /* drop stale replies */
    uint8_t seq = ++link_seq;
    size_t n = link_build(out, cmd, seq, pl, len);
    uart_write_bytes(LINK_UART, out, n);
    bool ok = false;
    int64_t deadline = esp_timer_get_time() + (int64_t)timeout_ms * 1000;
    while (!ok) {
        int64_t left = deadline - esp_timer_get_time();
        if (left <= 0) break;
        if (xQueueReceive(rx_q, &f, pdMS_TO_TICKS(left / 1000 + 1)) != pdTRUE) break;
        if (f.seq == seq && (f.type & 0x80)) { *reply = f; ok = true; }
    }
    cam_online = ok;
    link_busy = false;
    xSemaphoreGiveRecursive(link_mux);
    return ok;
}

static bool cam_ping(bool verbose)
{
    link_frame_t r;
    if (!link_request(CMD_PING, NULL, 0, &r, 300) || r.type != RSP_PONG || r.len < 9) {
        cam_online = false;
        if (verbose) printf("camera: no answer on the camera link (tried D14->IO13 / D13<-IO14 both ways round). "
                            "Bytes received from the camera so far: %lu%s. Check: camera on 5 V, GND to GND, camera red LED blinking\n",
                            (unsigned long)link_rx_bytes, link_rx_bytes ? "" : " (none: check camera IO14 -> Glyph D13 and GND)");
        return false;
    }
    cam_ok = r.payload[1]; cam_has_bg = r.payload[2];
    if (verbose)
        printf("camera: online%s, protocol v%u, sensor %s, background %s, PSRAM %u KB, picture %ux%u\n",
               link_swapped ? " (data wires crossed the other way: Glyph is using D13 as TX, D14 as RX)" : "",
               r.payload[0], cam_ok ? "OK" : "FAILED", cam_has_bg ? "learned" : "not learned",
               get_u16(&r.payload[3]), get_u16(&r.payload[5]), get_u16(&r.payload[7]));
    return true;
}

/* Ping; if nothing answers, try once with TX and RX swapped. Keeps whichever setting worked. */
static bool cam_find(bool verbose)
{
    if (cam_ping(false)) { if (verbose) cam_ping(true); return true; }
    xSemaphoreTakeRecursive(link_mux, portMAX_DELAY);
    link_swapped = !link_swapped; link_apply_pins();
    bool ok = cam_ping(false);
    if (!ok) { link_swapped = !link_swapped; link_apply_pins(); }
    else printf("camera link: found the camera with TX/RX swapped - using D13 as TX, D14 as RX\n");
    xSemaphoreGiveRecursive(link_mux);
    if (verbose) cam_ping(true);
    return ok;
}

static const char *status_text(uint8_t st)
{
    switch (st) {
    case ST_OK: return "ok";
    case ST_NO_OBJECT: return "no object between the jaws";
    case ST_NO_BG: return "background not learned yet (press LEARN with the jaws empty)";
    case ST_CAM_ERROR: return "camera error";
    case ST_BAD_REQUEST: return "camera refused the request";
    }
    return "unknown";
}

static void current_loads(float l[HM_LOADS])
{
    l[HM_SERVO] = (!servo_limp && (servo_moving() || servo_now_us != S.open_us)) ? 1.0f : 0.0f;
    l[HM_RING] = ring_now_pct / 30.0f;
    l[HM_CAM] = link_busy ? 1.0f : 0.0f;
}

/* ======================= screen UI ======================= */
static const char *volatile ui_state = "STARTING";
static volatile uint8_t ui_col = C_TEXT;
static void ui(const char *state, uint8_t col) { if (state != ui_state || col != ui_col) activity(); ui_state = state; ui_col = col; }

static uint16_t last_width_px, last_width_mm10;

static void ui_draw(void)
{
    char b[24];
    fb_clear();
    fb_text(3, 3, "GRIPPER", 2, C_TEXT);
    bool cam = cam_online && cam_ok;
    const char *cs = cam ? "CAM" : cam_online ? "CAM ?" : "NO CAM";
    fb_text(SCR_W - fb_text_w(cs, 2) - 3, 3, cs, 2, cam ? C_DINO : C_EYE);
    const char *st = ui_state;
    int sc = fb_text_w(st, 3) <= SCR_W - 4 ? 3 : 2;
    fb_text((SCR_W - fb_text_w(st, sc)) / 2, sc == 3 ? 18 : 21, st, sc, ui_col);
    if (last_width_mm10) snprintf(b, sizeof b, "W %u.%u MM", last_width_mm10 / 10, last_width_mm10 % 10);
    else if (last_width_px) snprintf(b, sizeof b, "W %u PX", last_width_px);
    else snprintf(b, sizeof b, "W -");
    fb_text((SCR_W - fb_text_w(b, 2)) / 2, 38, b, 2, C_CLOUD);
    const char *hint = ((esp_timer_get_time() / 3000000) & 1) ? "HOLD 4 = TEACH" : "4GRIP 5OPEN 6LRN";
    uint8_t hc = C_GROUND;
    if (th_level >= 1) {   /* warm or worse: show the temperature instead */
        if (hm_ready(&hm) && (int)pred60 != (int)chip_c)
            snprintf(b, sizeof b, "%s %dC>%dC", th_level >= 3 ? "COOL" : th_name[th_level], (int)chip_c, (int)pred60);
        else
            snprintf(b, sizeof b, "%s %dC", th_level >= 3 ? "COOLING" : th_name[th_level], (int)chip_c);
        hint = b; hc = th_level >= 2 ? C_EYE : C_CLOUD;
    }
    fb_text((SCR_W - fb_text_w(hint, 2)) / 2, 52, hint, 2, hc);
}

static void cam_show_state(void)
{
    if (cam_online && cam_ok) { RGB_READY(); ui("READY", C_DINO); }
    else if (cam_online)      { RGB_ERROR(); ui("CAM FAULT", C_EYE); }
    else                      { RGB_NOCAM(); ui("NO LINK", C_EYE); }
}

static volatile uint32_t frames_pushed;
static void display_task(void *arg)
{
    static uint8_t shown[SCR_H][SCR_W];
    bool have = false;
    for (;;) {
        bool want = scr_enabled &&
                    (scr_idle_s == 0 || th_level >= 2 || esp_timer_get_time() - last_activity < (int64_t)scr_idle_s * 1000000);
        if (want != display_is_on()) {
            display_power(want);
            have = false;                                  /* redraw everything after waking */
        }
        /* status LED: a quarter brightness only while an enabled screen sleeps; with the screen disabled it is
           the main indicator, so it stays normal */
        bool dim = scr_enabled && !want;
        if (dim != rgb_dim) { rgb_dim = dim; rgb_set(rgb_last[0], rgb_last[1], rgb_last[2]); }
        if (want) {
            ui_draw();                                     /* cheap: draws into RAM */
            if (!have || memcmp(shown, fb, sizeof shown)) {    /* only send to the screen when something changed */
                display_show();
                memcpy(shown, fb, sizeof shown); have = true; frames_pushed++;
            }
        }
        /* awake: look again in 100 ms; asleep: sleep until activity() wakes us (or 1 s) */
        ulTaskNotifyTake(pdTRUE, want ? pdMS_TO_TICKS(100) : scr_enabled ? pdMS_TO_TICKS(1000) : portMAX_DELAY);
    }
}

/* ======================= gripper actions ======================= */
static SemaphoreHandle_t action_mux;

/* The ring is kept off while the servo moves (fact sheet: dim the ring during moves,
 * so the servo has the 2 A supply to itself). */
static bool servo_wait(int timeout_ms)
{
    ring_off();
    int64_t end = esp_timer_get_time() + (int64_t)timeout_ms * 1000;
    while (servo_moving()) {
        if (esp_timer_get_time() > end) return false;
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    return true;
}

static void move_and_wait(int us)
{
    servo_go(us);
    servo_wait(10000);
}

static bool act_learn(void)
{
    link_frame_t r;
    RGB_BUSY();
    printf("learn: opening the jaws, then taking the empty-jaw picture\n");
    ui("LEARNING", C_TEXT);
    move_and_wait(S.open_us);
    ring_fill(255, 255, 255, S.ring_pct);
    vTaskDelay(pdMS_TO_TICKS(400));
    bool ok = link_request(CMD_LEARN_BG, NULL, 0, &r, 6000) && r.type == RSP_ACK && r.payload[0] == ST_OK;
    ring_off();
    if (ok) { cam_has_bg = true; printf("learn: done\n"); ui("LEARNED", C_DINO); ring_blink(0, 255, 0, 1); RGB_READY(); }
    else {
        ui(cam_online ? "CAM ERROR" : "NO CAMERA", C_EYE); printf("learn: failed (%s)\n", cam_online ? status_text(r.payload[0]) : "camera not answering"); ring_blink(255, 0, 0, 2); RGB_ERROR(); }
    return ok;
}

/* Measure with the ring lit. Returns camera status, or 0xFF if the camera did not answer. */
static uint8_t act_measure(bool verbose)
{
    link_frame_t r;
    ui("MEASURING", C_TEXT);
    ring_fill(255, 255, 255, S.ring_pct);
    vTaskDelay(pdMS_TO_TICKS(400));
    bool got = link_request(CMD_MEASURE, NULL, 0, &r, 6000) && r.type == RSP_RESULT && r.len >= 9;
    ring_off();
    if (!got) { if (verbose) printf("measure: camera not answering\n"); ui("NO CAMERA", C_EYE); return 0xFF; }
    uint8_t st = r.payload[0];
    last_width_px = get_u16(&r.payload[1]);
    last_width_mm10 = get_u16(&r.payload[7]);
    if (st != ST_OK) { last_width_px = 0; last_width_mm10 = 0; }
    ui(st == ST_OK ? "MEASURED" : st == ST_NO_OBJECT ? "NO OBJECT" : st == ST_NO_BG ? "LEARN 1ST" : "CAM ERROR",
       st == ST_OK ? C_DINO : C_EYE);
    if (verbose) {
        if (st == ST_OK) {
            printf("measure: width %u px", last_width_px);
            if (last_width_mm10) printf(" = %u.%u mm", last_width_mm10 / 10, last_width_mm10 % 10);
            printf(", centre %u of %u\n", get_u16(&r.payload[3]), get_u16(&r.payload[5]));
        } else printf("measure: %s\n", status_text(st));
    }
    return st;
}

static char ui_msg[24];

/* Ask the camera to measure and recognise. Returns false if it did not answer; *old_cam set when the
 * camera runs firmware without recognition (then fall back to measuring only). */
static bool identify(link_frame_t *r, bool *old_cam)
{
    *old_cam = false;
    ui("LOOKING", C_TEXT);
    ring_fill(255, 255, 255, S.ring_pct);
    vTaskDelay(pdMS_TO_TICKS(400));
    bool got = link_request(CMD_IDENTIFY, NULL, 0, r, 7000);
    ring_off();
    if (got && r->type == RSP_ACK) { *old_cam = true; return true; }
    return got && r->type == RSP_IDENTIFY && r->len >= 14;
}

static bool act_grip(void)
{
    link_frame_t r; bool old_cam;
    RGB_BUSY();
    if (servo_now_us != S.open_us || servo_moving()) { printf("grip: opening first\n"); ui("OPENING", C_TEXT); move_and_wait(S.open_us); }
    if (!identify(&r, &old_cam)) { printf("grip: camera not answering\n"); ui("NO CAMERA", C_EYE); ring_blink(255, 0, 0, 2); RGB_ERROR(); return false; }
    const char *name = NULL;
    if (old_cam) {
        printf("grip: camera firmware has no recognition - measuring only\n");
        if (act_measure(true) != ST_OK) { ring_blink(255, 0, 0, 2); RGB_ERROR(); return false; }
    } else {
        uint8_t st = r.payload[0], slot = r.payload[1], score = r.payload[2], mask = r.payload[3];
        last_width_px = get_u16(&r.payload[4]);
        last_width_mm10 = get_u16(&r.payload[10]);
        if (st != ST_OK) {
            last_width_px = last_width_mm10 = 0;
            printf("grip: %s\n", status_text(st));
            ui(st == ST_NO_OBJECT ? "NO OBJECT" : st == ST_NO_BG ? "LEARN 1ST" : "CAM ERROR", C_EYE);
            ring_blink(255, 0, 0, 2); RGB_ERROR(); return false;
        }
        if (mask) {
            if (slot == NO_MATCH) {
                int taught = 0, only = 0;
                for (int i = 0; i < TAUGHT_SLOTS; i++) if (mask & (1 << i)) { taught++; only = i; }
                if (taught == 1) snprintf(ui_msg, sizeof ui_msg, "NOT %s", obj_name[only]);
                else snprintf(ui_msg, sizeof ui_msg, "UNKNOWN");
                printf("grip: not recognised (best score %u, needs the camera's match level) - not gripping\n", score);
                ui(ui_msg, C_EYE);
                ring_blink(255, 0, 0, 3); RGB_ERROR(); return false;
            }
            name = obj_name[slot];
            printf("grip: recognised %s (score %u), width %u px\n", name, score, last_width_px);
            ui(name, C_DINO);
            ring_blink(0, 255, 0, 1);
            vTaskDelay(pdMS_TO_TICKS(500));
        } else {
            printf("grip: nothing taught yet - gripping whatever is there (hold SW4 2 s with the wire cutter in to teach it)\n");
        }
    }
    if (last_width_px > S.jaw_px) {
        printf("grip: object (%u px) is wider than the open jaws (jaw = %u px); not closing\n", last_width_px, S.jaw_px);
        ui("TOO WIDE", C_EYE);
        ring_blink(255, 80, 0, 3); RGB_ERROR(); return false;
    }
    int span = (int)S.closed_us - (int)S.open_us;               /* signed: direction of closing */
    int target = S.closed_us - span * (int)last_width_px / (int)S.jaw_px;
    target += (span > 0 ? 1 : -1) * S.squeeze_us;
    int lo = S.open_us < S.closed_us ? S.open_us : S.closed_us;
    int hi = S.open_us < S.closed_us ? S.closed_us : S.open_us;
    target = clampi(target, lo, hi);
    printf("grip: closing to %d us (open %u, closed %u)\n", target, S.open_us, S.closed_us);
    ui("CLOSING", C_TEXT);
    move_and_wait(target);
    /* thermal: after the jaws bite, back off half the squeeze - still holds, but the servo stalls less hard */
    vTaskDelay(pdMS_TO_TICKS(800));
    servo_go(target - (span > 0 ? 1 : -1) * (int)S.squeeze_us / 2);
    ui(name ? name : "HOLDING", C_DINO);
    ring_blink(0, 255, 0, 2);
    RGB_READY();
    return true;
}

/* Teach the object between the open jaws as taught object 'slot'. */
static bool act_teach(int slot)
{
    link_frame_t r; uint8_t p[1] = { (uint8_t)slot };
    RGB_BUSY();
    if (servo_now_us != S.open_us || servo_moving()) move_and_wait(S.open_us);
    snprintf(ui_msg, sizeof ui_msg, "TEACH %d", slot + 1);
    ui("TEACHING", C_TEXT);
    ring_fill(255, 255, 255, S.ring_pct);
    vTaskDelay(pdMS_TO_TICKS(400));
    bool got = link_request(CMD_TEACH, p, 1, &r, 7000);
    ring_off();
    if (!got) { printf("teach: camera not answering\n"); ui("NO CAMERA", C_EYE); ring_blink(255, 0, 0, 2); RGB_ERROR(); return false; }
    if (r.type != RSP_TEACH) { printf("teach: the camera firmware is too old - flash camera v1.2.0\n"); ui("CAM FW OLD", C_EYE); ring_blink(255, 0, 0, 2); RGB_ERROR(); return false; }
    uint8_t st = r.payload[0];
    if (st != ST_OK) {
        printf("teach: %s\n", status_text(st));
        ui(st == ST_NO_OBJECT ? "NO OBJECT" : st == ST_NO_BG ? "LEARN 1ST" : "CAM ERROR", C_EYE);
        ring_blink(255, 0, 0, 2); RGB_ERROR(); return false;
    }
    printf("teach: learned %s (length %u px, width %u px)\n", obj_name[slot], get_u16(&r.payload[2]), get_u16(&r.payload[4]));
    snprintf(ui_msg, sizeof ui_msg, "%s OK", obj_name[slot]);
    ui(ui_msg, C_DINO);
    ring_spin(0, 255, 80, 1);
    RGB_READY();
    return true;
}

static void act_release(void)
{
    RGB_BUSY();
    printf("release: opening\n");
    ui("OPENING", C_TEXT);
    move_and_wait(S.open_us);
    ui("OPEN", C_DINO);
    RGB_READY();
}

static void act_preview(void)
{
    link_frame_t f;
    static const char ramp[] = " .:-=+*#%@";
    ring_fill(255, 255, 255, S.ring_pct);
    vTaskDelay(pdMS_TO_TICKS(400));
    xSemaphoreTakeRecursive(link_mux, portMAX_DELAY);
    while (xQueueReceive(rx_q, &f, 0) == pdTRUE) {}
    uint8_t out[8]; uint8_t seq = ++link_seq;
    uart_write_bytes(LINK_UART, out, link_build(out, CMD_PREVIEW, seq, NULL, 0));
    char rows[PREVIEW_H][PREVIEW_W * 2 + 1];
    memset(rows, 0, sizeof rows);
    int got = 0;
    while (got < PREVIEW_H && xQueueReceive(rx_q, &f, pdMS_TO_TICKS(got ? 2000 : 5000)) == pdTRUE) {
        if (f.seq != seq || f.type != RSP_PREVIEW || f.len != PREVIEW_W + 1 || f.payload[0] >= PREVIEW_H) continue;
        char *row = rows[f.payload[0]];
        for (int x = 0; x < PREVIEW_W; x++) row[2 * x] = row[2 * x + 1] = ramp[f.payload[1 + x] * 10 / 256];
        got++;
    }
    xSemaphoreGiveRecursive(link_mux);
    ring_off();
    if (got < PREVIEW_H) { printf("preview: camera sent %d of %d rows\n", got, PREVIEW_H); return; }
    printf("camera preview, top of the picture first (cam axis 0 measures left-right, 1 up-down):\n+");
    for (int x = 0; x < PREVIEW_W * 2; x++) putchar('-');
    printf("+\n");
    for (int y = 0; y < PREVIEW_H; y++) printf("|%s|\n", rows[y]);
    putchar('+'); for (int x = 0; x < PREVIEW_W * 2; x++) putchar('-'); printf("+\n");
}

/* ======================= buttons ======================= */
typedef enum { A_GRIP, A_RELEASE, A_LEARN, A_TEACH } action_t;
static QueueHandle_t action_q;
static const struct { int pin; action_t act; const char *name; } BTN[3] = {
    { PIN_SW4, A_GRIP, "SW4 (GPIO39) GRIP" },
    { PIN_SW5, A_RELEASE, "SW5 (GPIO38) RELEASE" },
    { PIN_SW6, A_LEARN, "SW6 (GPIO40) LEARN" },
};
static bool btn_enabled[3];
static TaskHandle_t buttons_th;
static void IRAM_ATTR btn_isr(void *arg)
{
    BaseType_t hp = pdFALSE;
    if (buttons_th) vTaskNotifyGiveFromISR(buttons_th, &hp);
    if (hp) portYIELD_FROM_ISR();
}

static void buttons_task(void *arg)
{
    int stable[3], count[3] = {0};
    int64_t down_at = 0; bool teach_fired = false;
    buttons_th = xTaskGetCurrentTaskHandle();
    esp_err_t ie = gpio_install_isr_service(0);
    bool use_irq = ie == ESP_OK || ie == ESP_ERR_INVALID_STATE;
    for (int i = 0; i < 3; i++) {
        gpio_config_t g = { .pin_bit_mask = 1ULL << BTN[i].pin, .mode = GPIO_MODE_INPUT, .pull_up_en = GPIO_PULLUP_ENABLE,
                            .intr_type = use_irq ? GPIO_INTR_ANYEDGE : GPIO_INTR_DISABLE };
        gpio_config(&g);
        if (use_irq) gpio_isr_handler_add(BTN[i].pin, btn_isr, NULL);
    }
    if (!use_irq) printf("buttons: no interrupt service, checking every 10 ms instead\n");
    vTaskDelay(pdMS_TO_TICKS(50));
    for (int i = 0; i < 3; i++) {
        stable[i] = gpio_get_level(BTN[i].pin);
        btn_enabled[i] = stable[i] == 1;   /* a button that reads pressed at boot is ignored */
        if (!btn_enabled[i]) ESP_LOGW(TAG, "%s reads LOW at boot: ignored until it reads HIGH", BTN[i].name);
    }
    for (;;) {
        for (int i = 0; i < 3; i++) {
            int lvl = gpio_get_level(BTN[i].pin);
            if (lvl != stable[i]) {
                if (++count[i] >= 3) {         /* 30 ms debounce */
                    stable[i] = lvl; count[i] = 0;
                    if (lvl == 1 && !btn_enabled[i]) { btn_enabled[i] = true; ESP_LOGI(TAG, "%s now usable", BTN[i].name); }
                    else if (lvl == 0 && btn_enabled[i]) {
                        printf("button %s pressed\n", BTN[i].name);
                        activity();
                        if (i == 0) { down_at = esp_timer_get_time(); teach_fired = false; }   /* SW4: decide on release / hold */
                        else { action_t a = BTN[i].act; xQueueSend(action_q, &a, 0); }
                    } else if (lvl == 1 && i == 0 && btn_enabled[i] && down_at) {
                        if (!teach_fired) { action_t a = A_GRIP; xQueueSend(action_q, &a, 0); }
                        down_at = 0;
                    }
                }
            } else count[i] = 0;
        }
        /* SW4 held 1.5 s = teach the object between the jaws as the wire cutter */
        if (down_at && !teach_fired && stable[0] == 0 && esp_timer_get_time() - down_at > 1500000) {
            teach_fired = true;
            printf("button SW4 held: teaching %s\n", obj_name[0]);
            ring_fill(255, 255, 255, 10);
            action_t a = A_TEACH; xQueueSend(action_q, &a, 0);
        }
        /* nothing changing and no SW4 hold being timed: sleep until a button edge */
        bool busy = down_at != 0;
        for (int i = 0; i < 3; i++) if (count[i] || gpio_get_level(BTN[i].pin) != stable[i]) busy = true;
        if (use_irq && !busy) ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        else vTaskDelay(pdMS_TO_TICKS(10));
    }
}

static void action_task(void *arg)
{
    action_t a;
    /* first look for the camera: it boots in about 2 s; ignore its boot noise and wait for an answer */
    xSemaphoreTake(action_mux, portMAX_DELAY);
    for (int i = 0; i < 12 && !cam_find(false); i++) vTaskDelay(pdMS_TO_TICKS(250));
    cam_find(true);
    cam_show_state();
    xSemaphoreGive(action_mux);
    int64_t last_ping = esp_timer_get_time(), last_temp = 0;
    for (;;) {
        static int was_level;
        if (esp_timer_get_time() - last_temp > 1000000) {
            last_temp = esp_timer_get_time();
            if (was_level == 3 && th_level < 3 && xSemaphoreTake(action_mux, 0) == pdTRUE) { cam_show_state(); xSemaphoreGive(action_mux); }
            was_level = th_level;
        }
        if (xQueueReceive(action_q, &a, pdMS_TO_TICKS(500)) == pdTRUE) {
            activity();
            if (th_level >= 3 && a != A_RELEASE) {
                printf("thermal: chip %.0f C - too hot, waiting to cool below %d C (SW5 still opens)\n", chip_c, TH_STOP_C - 5);
                ui("TOO HOT", C_EYE); ring_off(); RGB_ERROR();
                while (xQueueReceive(action_q, &a, 0) == pdTRUE) {}
                continue;
            }
            float pg;
            if (a == A_GRIP && grip_would_overheat(&pg)) {
                printf("thermal: chip %.0f C - holding a grip would reach about %.0f C in a minute; let it cool first\n", chip_c, pg);
                ui("COOL FIRST", C_EYE); ring_blink(255, 80, 0, 2); RGB_ERROR();
                while (xQueueReceive(action_q, &a, 0) == pdTRUE) {}
                continue;
            }
            xSemaphoreTake(action_mux, portMAX_DELAY);
            if (a == A_GRIP) act_grip();
            else if (a == A_RELEASE) act_release();
            else if (a == A_TEACH) act_teach(0);
            else act_learn();
            xSemaphoreGive(action_mux);
            while (xQueueReceive(action_q, &a, 0) == pdTRUE) {}   /* drop presses made while busy */
        } else if (esp_timer_get_time() - last_ping > ((cam_online && cam_ok) ? 30000000 : 1000000)) {
            last_ping = esp_timer_get_time();
            if (xSemaphoreTake(action_mux, 0) == pdTRUE) {
                bool was_on = cam_online, was_ok = cam_ok;
                cam_find(false);
                if (was_on != cam_online || was_ok != cam_ok) {
                    printf("camera %s\n", !cam_online ? "lost" : cam_ok ? "connected" : "answers but its sensor failed");
                    cam_show_state();
                }
                xSemaphoreGive(action_mux);
            }
        }
    }
}

/* ======================= I2C scan (integrated display) ======================= */
static i2c_master_bus_handle_t i2c_bus;
static uint8_t i2c_found[16]; static int i2c_nfound;

static void i2c_scan(bool verbose)
{
    if (!i2c_bus) {
        i2c_master_bus_config_t bc = { .i2c_port = I2C_NUM_0, .sda_io_num = PIN_SDA, .scl_io_num = PIN_SCL,
                                       .clk_source = I2C_CLK_SRC_DEFAULT, .glitch_ignore_cnt = 7,
                                       .flags.enable_internal_pullup = true };
        if (i2c_new_master_bus(&bc, &i2c_bus) != ESP_OK) { printf("i2c: could not start the bus on GPIO4/5\n"); return; }
    }
    esp_log_level_t old = esp_log_level_get("i2c.master");
    esp_log_level_set("i2c.master", ESP_LOG_NONE);
    i2c_nfound = 0;
    for (int a = 0x08; a <= 0x77; a++)
        if (i2c_master_probe(i2c_bus, a, 20) == ESP_OK && i2c_nfound < 16) i2c_found[i2c_nfound++] = a;
    esp_log_level_set("i2c.master", old);
    if (verbose) {
        printf("i2c scan on SDA GPIO4 / SCL GPIO5 (Glink; the screen is on SPI): ");
        if (!i2c_nfound) printf("nothing answered\n");
        for (int i = 0; i < i2c_nfound; i++) printf("0x%02X%s", i2c_found[i], i + 1 < i2c_nfound ? ", " : "\n");
    }
}

/* ======================= power report ======================= */
static void power_report(void)
{
    enum { MAXT = 24 };
    static TaskStatus_t a[MAXT], b[MAXT];
    configRUN_TIME_COUNTER_TYPE ta, tb;
    uint32_t f0 = frames_pushed;
    UBaseType_t na = uxTaskGetSystemState(a, MAXT, &ta);
    vTaskDelay(pdMS_TO_TICKS(2000));
    UBaseType_t nb = uxTaskGetSystemState(b, MAXT, &tb);
    uint64_t span = (uint64_t)(configRUN_TIME_COUNTER_TYPE)(tb - ta) * portNUM_PROCESSORS;     /* both cores */
    printf("power - CPU use over the last 2 s (both cores = 100%%), %d MHz\n", CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ);
    double idle = 0;
    for (UBaseType_t i = 0; i < nb; i++) {
        configRUN_TIME_COUNTER_TYPE prev = b[i].ulRunTimeCounter;     /* task started during the 2 s: count 0 */
        for (UBaseType_t j = 0; j < na; j++) if (a[j].xHandle == b[i].xHandle) prev = a[j].ulRunTimeCounter;
        configRUN_TIME_COUNTER_TYPE used = b[i].ulRunTimeCounter - prev;  /* wraps correctly */
        double pct = span ? 100.0 * (double)used / (double)span : 0;
        if (!strncmp(b[i].pcTaskName, "IDLE", 4)) { idle += pct; continue; }
        if (pct >= 0.05) printf("  %-10s %5.1f %%\n", b[i].pcTaskName, pct);
    }
    printf("  (all other tasks under 0.05 %%)\n  busy %.1f %%, idle %.1f %%\n", 100.0 - idle, idle);
    int64_t idle_for = (esp_timer_get_time() - last_activity) / 1000000;
    printf("screen: %s, %u redraws in 2 s, sleeps after %u s idle (idle now %lld s)\n",
           !scr_enabled ? "DISABLED" : display_is_on() ? "on" : "asleep", (unsigned)(frames_pushed - f0), scr_idle_s, (long long)idle_for);
    printf("servo: %s | ring: %d %% | status LED: %s\n",
           servo_moving() ? "moving" : servo_limp ? "off (no pulses, jaws open)" : servo_now_us == S.open_us ? "holding open" : "holding a grip",
           ring_now_pct, rgb_dim ? "dimmed" : "normal");
    printf("camera ping: every %d s | chip %.1f C (%s), in 1 min %.1f C\n",
           (cam_online && cam_ok) ? 30 : 1, chip_c, th_name[th_level], pred60);
}

/* ======================= USB console ======================= */
static void print_help(void)
{
    printf(
        "\nGripper commands (type and press Enter):\n"
        "  grip              measure the object, then close on it      (button SW4)\n"
        "  release           open the jaws                              (button SW5)\n"
        "  learn             remember the EMPTY jaws picture            (button SW6)\n"
        "  measure           measure only, no movement\n"
        "  preview           show a small picture from the camera\n"
        "  status            show settings and state\n"
        "  open | close      move fully open / fully closed (slowly)\n"
        "  pos <us>          move to a servo pulse, %d..%d us\n"
        "  ring <pct>        test the LED ring (0 = off, max %d)\n"
        "  ping              check the camera link\n"
        "  scan              list I2C devices (the display)\n"
        "  set open <us>     servo pulse for fully open\n"
        "  set closed <us>   servo pulse for fully closed\n"
        "  set jaw <px>      camera width (px) of an object that just fills the open jaws\n"
        "  set squeeze <us>  extra closing past the measured width\n"
        "  set ring <pct>    ring light level for pictures\n"
        "  cam axis <0|1>    measure left-right (0) or up-down (1) in the picture\n"
        "  cam mmpx <n>      millimetres per pixel x1000 (0 = off)\n"
        "  cam thresh <n>    object detection threshold (5..120)\n"
        "  cam vflip <0|1> / cam hmirror <0|1>   flip the picture\n"
        "  screen fit        fit the Glyph screen again (restarts)\n"
        "  teach [n]         teach object n (1 = WIRE CUTTER) - same as holding SW4 2 s\n"
        "  identify          what is between the jaws? (no movement)\n"
        "  forget [n|all]    forget taught object(s)\n"
        "  name <n> <text>   rename object n (max 11 letters)\n"
        "  cam match <0..100>  how sure the camera must be (default 70)\n"
        "  cam sleep <s>     camera sensor sleeps after s idle seconds (0 = never, default 10)\n"
        "  temp              chip temperature and heat level\n"
        "  heat              heat tracking: prediction, what heats the chip, where it settles\n"
        "  heatreset         forget what the heat model learned\n"
        "  power             what is awake, CPU use per task, screen / servo / LED state\n"
        "  screen on | off   enable / disable the screen (default off, saved)\n"
        "  screen idle <s>   screen sleeps after s idle seconds (0 = never, default 60)\n"
        "  screen rect x y w h | screen invert | screen bgr | screen flip\n\n",
        SERVO_MIN_US, SERVO_MAX_US, RING_CAP_PCT);
}

static void print_status(void)
{
    printf("Glyph firmware %s | servo now %d us, target %d us\n", FW_VERSION, servo_now_us, servo_target_us);
    printf("settings: open %u us, closed %u us, jaw %u px, squeeze %u us, ring %u %%\n",
           S.open_us, S.closed_us, S.jaw_px, S.squeeze_us, S.ring_pct);
    printf("buttons: SW4 %s, SW5 %s, SW6 %s (1 = released)\n",
           gpio_get_level(PIN_SW4) ? "1" : "0", gpio_get_level(PIN_SW5) ? "1" : "0", gpio_get_level(PIN_SW6) ? "1" : "0");
    printf("thermal: chip %.0f C, in 1 min %.0f C (%s; warm %d, hot %d, stop %d C), ring limit %d %%  - type 'heat' for more\n",
           chip_c, pred60, th_name[th_level], TH_WARM_C, TH_HOT_C, TH_STOP_C, ring_cap());
    printf("last measure: %u px", last_width_px);
    if (last_width_mm10) printf(" (%u.%u mm)", last_width_mm10 / 10, last_width_mm10 % 10);
    printf("\n");
    cam_ping(true);
}

static void cam_set(uint8_t key, long v)
{
    link_frame_t r; uint8_t p[3] = { key };
    if (v < 0 || v > 65535) { printf("value out of range\n"); return; }
    put_u16(&p[1], (uint16_t)v);
    if (!link_request(CMD_SET, p, 3, &r, 500) || r.type != RSP_SET) { printf("camera not answering\n"); return; }
    printf(r.payload[0] == ST_OK ? "camera saved it\n" : "camera refused that value\n");
    if (r.payload[0] == ST_OK && (key == KEY_VFLIP || key == KEY_HMIRROR)) printf("picture changed: run 'learn' again\n");
}

static void run_command(char *line)
{
    char *argv[7] = {0}; int argc = 0;
    for (char *t = strtok(line, " \t"); t && argc < 7; t = strtok(NULL, " \t")) argv[argc++] = t;
    if (!argc) return;
    for (char *c = argv[0]; *c; c++) *c = tolower((unsigned char)*c);
    long n1 = argc > 1 ? strtol(argv[1], NULL, 0) : -1;
    long n2 = argc > 2 ? strtol(argv[2], NULL, 0) : -1;

    xSemaphoreTake(action_mux, portMAX_DELAY);
    if (!strcmp(argv[0], "help") || !strcmp(argv[0], "?")) print_help();
    else if (!strcmp(argv[0], "status")) { print_status(); display_status(); }
    else if (!strcmp(argv[0], "screen") && argc == 2 && (!strcmp(argv[1], "on") || !strcmp(argv[1], "off"))) {
        scr_enabled = !strcmp(argv[1], "on"); scr_idle_save();
        printf("screen %s (saved)\n", scr_enabled ? "enabled" : "disabled - backlight off, panel asleep");
        if (scr_enabled && !display_fitted()) printf("the screen was never fitted: type 'screen fit'\n");
        activity();
    }
    else if (!strcmp(argv[0], "screen") && !(argc >= 2 && (!strcmp(argv[1], "idle") || !strcmp(argv[1], "on") || !strcmp(argv[1], "off")))) { if (!display_command(argc, argv)) printf("screen fit | screen rect x y w h | screen invert | screen bgr | screen flip | screen bl\n"); }
    else if (!strcmp(argv[0], "grip")) act_grip();
    else if (!strcmp(argv[0], "release")) act_release();
    else if (!strcmp(argv[0], "learn")) act_learn();
    else if (!strcmp(argv[0], "measure")) act_measure(true);
    else if (!strcmp(argv[0], "preview")) act_preview();
    else if (!strcmp(argv[0], "ping")) cam_find(true);
    else if (!strcmp(argv[0], "teach")) {
        int slot = argc > 1 ? atoi(argv[1]) - 1 : 0;
        if (slot < 0 || slot >= TAUGHT_SLOTS) printf("teach 1..%d\n", TAUGHT_SLOTS); else act_teach(slot);
    }
    else if (!strcmp(argv[0], "identify")) {
        link_frame_t r; bool old_cam;
        if (!identify(&r, &old_cam)) printf("camera not answering\n");
        else if (old_cam) printf("the camera firmware has no recognition - flash camera v1.2.0\n");
        else {
            uint8_t st = r.payload[0], slot = r.payload[1];
            printf("identify: %s, %s (best score %u), width %u px, length %u px\n", status_text(st),
                   slot == NO_MATCH ? "no match" : obj_name[slot], r.payload[2], get_u16(&r.payload[4]), get_u16(&r.payload[12]));
            ui(slot == NO_MATCH ? "UNKNOWN" : obj_name[slot], slot == NO_MATCH ? C_EYE : C_DINO);
        }
    }
    else if (!strcmp(argv[0], "forget")) {
        link_frame_t r; uint8_t p[1] = { NO_MATCH };
        if (argc > 1 && strcmp(argv[1], "all")) p[0] = (uint8_t)(atoi(argv[1]) - 1);
        printf(link_request(CMD_FORGET, p, 1, &r, 1000) && r.payload[0] == ST_OK ? "forgotten\n" : "camera refused or not answering\n");
    }
    else if (!strcmp(argv[0], "name") && argc >= 3) {
        int slot = atoi(argv[1]) - 1;
        if (slot < 0 || slot >= TAUGHT_SLOTS) printf("name 1..%d <text>\n", TAUGHT_SLOTS);
        else {
            char t[12] = {0}; int k = 0;
            for (int a = 2; a < argc && k < 11; a++) {
                if (a > 2 && k < 11) t[k++] = ' ';
                for (char *c = argv[a]; *c && k < 11; c++) t[k++] = toupper((unsigned char)*c);
            }
            memcpy(obj_name[slot], t, sizeof t); names_save();
            printf("object %d is now called %s\n", slot + 1, obj_name[slot]);
        }
    }
    else if (!strcmp(argv[0], "scan")) i2c_scan(true);
    else if (!strcmp(argv[0], "temp")) printf("chip %.1f C - %s (ring limit %d %%)\n", chip_c, th_name[th_level], ring_cap());
    else if (!strcmp(argv[0], "heat")) {
        float l[HM_LOADS], idle[HM_LOADS] = {0, 0, 0}, grip[HM_LOADS] = {1, 0, 0};
        current_loads(l);
        printf("heat tracking (learning model, %s, %d learning steps, rate error %.3f C/s)\n",
               hm_ready(&hm) ? "trusted" : "still learning", hm.updates, hm.err);
        printf("  chip now %.1f C, changing %+.1f C/min\n", hm.t_smooth, hm.rate * 60);
        printf("  in 1 min: %.1f C as it is now, %.1f C if it holds a grip\n", pred60, hm_predict(&hm, grip, 60));
        printf("  would settle at: %.1f C idle, %.1f C holding a grip\n", hm_settle(&hm, idle), hm_settle(&hm, grip));
        printf("  learned extra heat: servo %.1f, ring light %.1f, camera work %.1f C/min (ring and camera usually run together)\n",
               hm_load_heat_per_min(&hm, HM_SERVO), hm_load_heat_per_min(&hm, HM_RING), hm_load_heat_per_min(&hm, HM_CAM));
        printf("  load now: servo %.0f, ring %.0f %%, camera %.0f\n", l[HM_SERVO], l[HM_RING] * 100, l[HM_CAM]);
    }
    else if (!strcmp(argv[0], "power")) power_report();
    else if (!strcmp(argv[0], "screen") && argc == 3 && !strcmp(argv[1], "idle")) {
        if (n2 >= 0 && n2 <= 3600) { scr_idle_s = n2; scr_idle_save(); printf("screen sleeps after %u s idle%s\n", scr_idle_s, scr_idle_s ? "" : " (never)"); }
        else printf("screen idle <0..3600 s> (0 = never)\n");
    }
    else if (!strcmp(argv[0], "heatreset")) { hm_init(&hm); heat_weights_save(); printf("heat model reset to its starting guess\n"); }
    else if (!strcmp(argv[0], "open")) { printf("opening to %u us\n", S.open_us); move_and_wait(S.open_us); }
    else if (!strcmp(argv[0], "close")) { printf("closing to %u us\n", S.closed_us); move_and_wait(S.closed_us); }
    else if (!strcmp(argv[0], "pos") && argc == 2) {
        if (n1 < SERVO_MIN_US || n1 > SERVO_MAX_US) printf("pos must be %d..%d\n", SERVO_MIN_US, SERVO_MAX_US);
        else { printf("moving to %ld us\n", n1); move_and_wait((int)n1); }
    }
    else if (!strcmp(argv[0], "ring") && argc == 2) {
        if (n1 <= 0) ring_off(); else ring_fill(255, 255, 255, (int)n1);
        printf("ring %ld %% (capped at %d)\n", n1 < 0 ? 0 : n1, RING_CAP_PCT);
    }
    else if (!strcmp(argv[0], "set") && argc == 3) {
        bool ok = true;
        if (!strcmp(argv[1], "open") && n2 >= SERVO_MIN_US && n2 <= SERVO_MAX_US) S.open_us = n2;
        else if (!strcmp(argv[1], "closed") && n2 >= SERVO_MIN_US && n2 <= SERVO_MAX_US) S.closed_us = n2;
        else if (!strcmp(argv[1], "jaw") && n2 >= 10 && n2 <= 640) S.jaw_px = n2;
        else if (!strcmp(argv[1], "squeeze") && n2 >= 0 && n2 <= 200) S.squeeze_us = n2;
        else if (!strcmp(argv[1], "ring") && n2 >= 1 && n2 <= RING_CAP_PCT) S.ring_pct = n2;
        else ok = false;
        if (ok) { settings_save(); printf("saved\n"); }
        else printf("not a valid setting or value (type 'help')\n");
    }
    else if (!strcmp(argv[0], "cam") && argc == 3) {
        if (!strcmp(argv[1], "axis")) cam_set(KEY_AXIS, n2);
        else if (!strcmp(argv[1], "mmpx")) cam_set(KEY_MM_PER_PX, n2);
        else if (!strcmp(argv[1], "thresh")) cam_set(KEY_THRESHOLD, n2);
        else if (!strcmp(argv[1], "vflip")) cam_set(KEY_VFLIP, n2);
        else if (!strcmp(argv[1], "hmirror")) cam_set(KEY_HMIRROR, n2);
        else if (!strcmp(argv[1], "match")) cam_set(KEY_MATCH, n2);
        else if (!strcmp(argv[1], "sleep")) cam_set(KEY_SLEEP, n2);
        else printf("unknown camera setting\n");
    }
    else printf("unknown command '%s' (type 'help')\n", argv[0]);
    xSemaphoreGive(action_mux);
}

static void console_task(void *arg)
{
    usb_serial_jtag_driver_config_t uc = USB_SERIAL_JTAG_DRIVER_CONFIG_DEFAULT();
    usb_serial_jtag_driver_install(&uc);
    usb_serial_jtag_vfs_use_driver();
    setvbuf(stdin, NULL, _IONBF, 0);
    char line[96]; int len = 0;
    printf("> ");
    fflush(stdout);
    for (;;) {
        uint8_t ch;
        if (usb_serial_jtag_read_bytes(&ch, 1, portMAX_DELAY) != 1) continue;   /* sleeps until a key arrives */
        int c = ch;
        if (c == '\r' || c == '\n') {
            if (len) { printf("\n"); line[len] = 0; activity(); run_command(line); len = 0; }
            printf("> "); fflush(stdout);
        } else if ((c == 8 || c == 127) && len) { len--; printf("\b \b"); fflush(stdout); }
        else if (isprint(c) && len < (int)sizeof line - 1) { line[len++] = c; putchar(c); fflush(stdout); }
    }
}

/* ======================= startup ======================= */
void app_main(void)
{
    /* NVS first (a few ms) so the servo starts at the saved "open" pulse, then the servo at once */
    esp_err_t e = nvs_flash_init();
    if (e == ESP_ERR_NVS_NO_FREE_PAGES || e == ESP_ERR_NVS_NEW_VERSION_FOUND) { nvs_flash_erase(); nvs_flash_init(); }
    settings_load();
    names_load();
    servo_start(S.open_us);
    xTaskCreate(servo_task, "servo", 2048, NULL, 10, &servo_th);

    leds_init();
    thermal_init();
    ring_off();
    RGB_BOOT();

    /* the Glyph's own screen: fit it once if its visible size is not known yet */
    scr_idle_load();
    display_init();
    if (!scr_enabled) display_power(false);                 /* screen disabled: backlight off, panel asleep */
    else if (!display_fitted()) display_fit_blocking();
    last_activity = esp_timer_get_time();
    xTaskCreate(display_task, "display", 4096, NULL, 2, &display_th);

    ESP_LOGI(TAG, "Vision Gripper Hub v2.4 Glyph firmware %s", FW_VERSION);

    action_mux = xSemaphoreCreateMutex();
    action_q = xQueueCreate(4, sizeof(action_t));
    link_init();

    i2c_scan(true);
    ring_spin(0, 120, 255, 1);    /* hello */

    ui("SEARCHING", C_TEXT);
    xTaskCreate(console_task, "console", 6144, NULL, 3, NULL);
    xTaskCreate(buttons_task, "buttons", 3072, NULL, 5, NULL);
    xTaskCreate(action_task, "action", 8192, NULL, 4, NULL);
    printf("\nGlyph %s started. Looking for the camera... SW4 = grip, SW5 = release, SW6 = learn. Type 'help'.\n", FW_VERSION);
}
