/*
 * Vision Gripper Hub v2.4 — ESP32S-CAM (U2) firmware
 *
 * Works with the OV3660 or the GC2145 (RHYX-M21-45 module): both are read as YUV422 and the
 * brightness bytes (Y) are used as the grey picture, since the GC2145 has no grey or JPEG mode.
 * Takes grey pictures, measures the object between the gripper jaws
 * against a learned empty-jaw picture, and answers the Glyph over the camera link.
 * Pins (from the v2.4 fact sheet): link RX GPIO13, link TX GPIO14, console UART0 GPIO1/3,
 * camera on the AI-Thinker pin set, red LED GPIO33 (low = on), flash LED GPIO4 (kept off).
 * No Wi-Fi, no microSD.
 */
#include <string.h>
#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/uart.h"
#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "esp_psram.h"
#include "esp_timer.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "esp_camera.h"
#include "gripper_link.h"
#include "vision.h"
#include "shape.h"

#define FW_VERSION      "1.3.1"
static const char *TAG = "gripcam";

/* ---- pins (fact sheet sections 2a / 2b) ---- */
#define LINK_UART       UART_NUM_1
#define PIN_LINK_RX     13
#define PIN_LINK_TX     14
#define PIN_RED_LED     33   /* low = on */
#define PIN_FLASH_LED   4    /* high = on; kept off */

#define FRAME_W 320
#define FRAME_H 240

/* ---- settings kept in flash ---- */
typedef struct {
    uint8_t  axis;
    uint16_t mm_per_px_x1000;
    uint8_t  threshold;
    uint8_t  vflip, hmirror;
} cam_settings_t;

static cam_settings_t S = { .axis = 0, .mm_per_px_x1000 = 0, .threshold = 28, .vflip = 0, .hmirror = 0 };

static bool     cam_ok = false;
static bool     has_bg = false;     /* a background picture has been learned since boot */
static uint8_t *bg = NULL;          /* learned empty-jaw picture */
static uint8_t *work = NULL;        /* averaged current picture */
static volatile int64_t led_pulse_until = 0;
static int y_phase = 0;             /* which byte of each YUV422 pair holds brightness (0 or 1) */
static const char *sensor_name = "none";

/* ---- thermal: the sensor and its picture stream are the main heat source, so power them down when idle ---- */
static bool     cam_asleep = false;
static bool     cam_psram = false;
static uint16_t sleep_s = 10;               /* 0 = never sleep */
static int64_t  last_use = 0;

static void sleep_load(void)
{
    nvs_handle_t h; uint16_t v;
    if (nvs_open("gripcam", NVS_READONLY, &h) != ESP_OK) return;
    if (nvs_get_u16(h, "sleep", &v) == ESP_OK && v <= 3600) sleep_s = v;
    nvs_close(h);
}
static void sleep_save(void)
{
    nvs_handle_t h;
    if (nvs_open("gripcam", NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_u16(h, "sleep", sleep_s); nvs_commit(h); nvs_close(h);
}

/* ---- taught objects (teach by showing), kept in flash ---- */
static shape_sig_t taught[TAUGHT_SLOTS];
static uint8_t taught_mask;          /* bit n set = slot n taught */
static uint8_t match_min = 70;       /* lowest score that counts as a match */

static void taught_load(void)
{
    nvs_handle_t h;
    if (nvs_open("gripcam", NVS_READONLY, &h) != ESP_OK) return;
    for (int i = 0; i < TAUGHT_SLOTS; i++) {
        char key[8]; snprintf(key, sizeof key, "sig%d", i);
        size_t sz = sizeof(shape_sig_t);
        if (nvs_get_blob(h, key, &taught[i], &sz) == ESP_OK && sz == sizeof(shape_sig_t)) taught_mask |= 1 << i;
    }
    uint8_t m;
    if (nvs_get_u8(h, "match", &m) == ESP_OK && m <= 100) match_min = m;
    nvs_close(h);
}

static void taught_save(int slot, bool erase)
{
    nvs_handle_t h;
    if (nvs_open("gripcam", NVS_READWRITE, &h) != ESP_OK) return;
    char key[8]; snprintf(key, sizeof key, "sig%d", slot);
    if (erase) nvs_erase_key(h, key); else nvs_set_blob(h, key, &taught[slot], sizeof(shape_sig_t));
    nvs_set_u8(h, "match", match_min);
    nvs_commit(h); nvs_close(h);
}

static void settings_load(void)
{
    nvs_handle_t h;
    if (nvs_open("gripcam", NVS_READONLY, &h) != ESP_OK) return;
    size_t sz = sizeof(S);
    cam_settings_t tmp;
    if (nvs_get_blob(h, "s", &tmp, &sz) == ESP_OK && sz == sizeof(S)) S = tmp;
    nvs_close(h);
}

static void settings_save(void)
{
    nvs_handle_t h;
    if (nvs_open("gripcam", NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_blob(h, "s", &S, sizeof(S));
    nvs_commit(h);
    nvs_close(h);
}

/* ---- camera ---- */
static void apply_orientation(void)
{
    sensor_t *s = esp_camera_sensor_get();
    if (!s) return;
    if (s->set_vflip) s->set_vflip(s, S.vflip);
    if (s->set_hmirror) s->set_hmirror(s, S.hmirror);
}

static bool camera_start(bool psram)
{
    camera_config_t c = {
        .pin_pwdn = 32, .pin_reset = -1, .pin_xclk = 0,
        .pin_sccb_sda = 26, .pin_sccb_scl = 27,
        .pin_d7 = 35, .pin_d6 = 34, .pin_d5 = 39, .pin_d4 = 36,
        .pin_d3 = 21, .pin_d2 = 19, .pin_d1 = 18, .pin_d0 = 5,
        .pin_vsync = 25, .pin_href = 23, .pin_pclk = 22,
        .xclk_freq_hz = 10000000,          /* half the usual clock: sensor and picture stream run cooler */
        .ledc_timer = LEDC_TIMER_0, .ledc_channel = LEDC_CHANNEL_0,
        .pixel_format = PIXFORMAT_YUV422,        /* both OV3660 and GC2145 support it */
        .frame_size = FRAMESIZE_QVGA,
        .jpeg_quality = 12,
        .fb_count = psram ? 2 : 1,
        .fb_location = psram ? CAMERA_FB_IN_PSRAM : CAMERA_FB_IN_DRAM,
        .grab_mode = psram ? CAMERA_GRAB_LATEST : CAMERA_GRAB_WHEN_EMPTY,
    };
    for (int attempt = 1; attempt <= 2; attempt++) {
        esp_err_t err = esp_camera_init(&c);
        if (err == ESP_OK) break;
        ESP_LOGE(TAG, "camera init failed (0x%x), attempt %d", err, attempt);
        if (attempt == 2) return false;
        esp_camera_deinit();
        vTaskDelay(pdMS_TO_TICKS(300));
    }
    sensor_t *s = esp_camera_sensor_get();
    if (!s) return false;
    sensor_name = s->id.PID == OV3660_PID ? "OV3660" : s->id.PID == GC2145_PID ? "GC2145 (RHYX-M21-45)" : "other";
    ESP_LOGI(TAG, "camera sensor: %s, PID 0x%04x", sensor_name, s->id.PID);
    apply_orientation();
    /* let auto exposure settle */
    for (int i = 0; i < 8; i++) { camera_fb_t *fb = esp_camera_fb_get(); if (fb) esp_camera_fb_return(fb); }
    /* brightness bytes vary with the picture, colour bytes stay near 128: pick the busier phase */
    camera_fb_t *fb = esp_camera_fb_get();
    if (fb && fb->len >= FRAME_W * FRAME_H * 2) {
        uint64_t var[2] = {0, 0}; uint32_t sum[2] = {0, 0}; int n = 0;
        for (int i = 0; i < FRAME_W * FRAME_H * 2; i += 2 * 37) { sum[0] += fb->buf[i]; sum[1] += fb->buf[i + 1]; n++; }
        for (int i = 0; i < FRAME_W * FRAME_H * 2; i += 2 * 37)
            for (int k = 0; k < 2; k++) { int d = fb->buf[i + k] - (int)(sum[k] / n); var[k] += d * d; }
        y_phase = var[1] > 2 * var[0] ? 1 : 0;   /* only switch when clearly busier; drivers send Y first */
        ESP_LOGI(TAG, "YUV422 brightness on byte %d of each pair (spread %llu vs %llu)", y_phase,
                 (unsigned long long)var[y_phase], (unsigned long long)var[!y_phase]);
    }
    if (fb) esp_camera_fb_return(fb);
    return true;
}

static void cam_sleep(void)
{
    if (cam_asleep || !cam_ok) return;
    esp_camera_deinit();                       /* stops the clock to the sensor and the picture stream */
    gpio_reset_pin(32);
    gpio_set_direction(32, GPIO_MODE_OUTPUT);
    gpio_set_level(32, 1);                     /* PWDN high: sensor powered down */
    cam_asleep = true;
    ESP_LOGI(TAG, "thermal: camera sensor asleep (idle %u s). It wakes on the next grip / learn / teach.", sleep_s);
}

/* Call before any picture. Returns false if the camera could not wake. */
static bool cam_wake(void)
{
    last_use = esp_timer_get_time();
    if (!cam_asleep) return cam_ok;
    int64_t t0 = esp_timer_get_time();
    cam_ok = camera_start(cam_psram);
    cam_asleep = false;
    /* give auto exposure a little longer after power-down */
    for (int i = 0; cam_ok && i < 6; i++) { camera_fb_t *fb = esp_camera_fb_get(); if (fb) esp_camera_fb_return(fb); }
    ESP_LOGI(TAG, "thermal: camera woke in %d ms (%s)", (int)((esp_timer_get_time() - t0) / 1000), cam_ok ? "ok" : "FAILED");
    last_use = esp_timer_get_time();
    return cam_ok;
}

/* Average n fresh frames into dst. Returns false on camera error. */
static bool grab_average(uint8_t *dst, int n)
{
    /* throw away frames taken before the request (old light, old jaw position) */
    for (int i = 0; i < 2; i++) { camera_fb_t *fb = esp_camera_fb_get(); if (fb) esp_camera_fb_return(fb); }
    static uint16_t *acc = NULL;
    if (!acc) acc = heap_caps_malloc(FRAME_W * FRAME_H * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!acc) acc = heap_caps_malloc(FRAME_W * FRAME_H * 2, MALLOC_CAP_8BIT);
    if (!acc) return false;
    memset(acc, 0, FRAME_W * FRAME_H * 2);
    for (int k = 0; k < n; k++) {
        camera_fb_t *fb = esp_camera_fb_get();
        if (!fb) return false;
        if (fb->format != PIXFORMAT_YUV422 || fb->width != FRAME_W || fb->height != FRAME_H || fb->len < FRAME_W * FRAME_H * 2) {
            ESP_LOGE(TAG, "unexpected frame %dx%d fmt %d len %u", fb->width, fb->height, fb->format, (unsigned)fb->len);
            esp_camera_fb_return(fb);
            return false;
        }
        const uint8_t *yb = fb->buf + y_phase;
        for (int i = 0; i < FRAME_W * FRAME_H; i++) acc[i] += yb[2 * i];
        esp_camera_fb_return(fb);
    }
    for (int i = 0; i < FRAME_W * FRAME_H; i++) dst[i] = (uint8_t)(acc[i] / n);
    return true;
}

/* ---- link ---- */
static void send(uint8_t type, uint8_t seq, const uint8_t *p, uint8_t len)
{
    uint8_t out[LINK_MAX_PAYLOAD + 5];
    size_t n = link_build(out, type, seq, p, len);
    if (n) uart_write_bytes(LINK_UART, out, n);
}

static void handle(const link_frame_t *f)
{
    uint8_t p[LINK_MAX_PAYLOAD];
    led_pulse_until = esp_timer_get_time() + 40000;

    switch (f->type) {
    case CMD_PING: {
        uint32_t kb = esp_psram_is_initialized() ? esp_psram_get_size() / 1024 : 0;
        p[0] = LINK_PROTO_VERSION; p[1] = cam_ok; p[2] = has_bg;
        put_u16(&p[3], (uint16_t)(kb > 65535 ? 65535 : kb));
        put_u16(&p[5], FRAME_W); put_u16(&p[7], FRAME_H);
        send(RSP_PONG, f->seq, p, 9);
        break;
    }
    case CMD_LEARN_BG: {
        cam_wake();
        uint8_t st = ST_OK;
        if (!cam_ok) st = ST_CAM_ERROR;
        else if (!grab_average(bg, 4)) st = ST_CAM_ERROR;
        else has_bg = true;
        ESP_LOGI(TAG, "learn background: %s", st == ST_OK ? "ok" : "camera error");
        p[0] = st;
        send(RSP_ACK, f->seq, p, 1);
        break;
    }
    case CMD_MEASURE: {
        cam_wake();
        vision_result_t r = { .status = ST_CAM_ERROR };
        if (!cam_ok) r.status = ST_CAM_ERROR;
        else if (!has_bg) r.status = ST_NO_BG;
        else if (!grab_average(work, 2)) r.status = ST_CAM_ERROR;
        else {
            vision_cfg_t vc = { .axis = S.axis, .threshold = S.threshold, .min_frac = 30, .min_width = 6, .max_gap = 3 };
            vision_measure(work, bg, FRAME_W, FRAME_H, &vc, &r);
        }
        uint16_t mm10 = 0;
        if (r.status == ST_OK && S.mm_per_px_x1000)
            mm10 = (uint16_t)(((uint32_t)r.width_px * S.mm_per_px_x1000 + 50) / 100);
        ESP_LOGI(TAG, "measure: status %d width %u px (%u.%u mm) centre %u of %u",
                 r.status, r.width_px, mm10 / 10, mm10 % 10, r.center_px, r.span_px);
        p[0] = r.status;
        put_u16(&p[1], r.width_px); put_u16(&p[3], r.center_px);
        put_u16(&p[5], r.span_px);  put_u16(&p[7], mm10);
        send(RSP_RESULT, f->seq, p, 9);
        break;
    }
    case CMD_SET: {
        uint8_t st = ST_OK;
        if (f->len != 3) { st = ST_BAD_REQUEST; p[1] = 0; put_u16(&p[2], 0); }
        else {
            uint8_t key = f->payload[0]; uint16_t v = get_u16(&f->payload[1]);
            switch (key) {
            case KEY_AXIS:      if (v <= 1) S.axis = v; else st = ST_BAD_REQUEST; break;
            case KEY_MM_PER_PX: S.mm_per_px_x1000 = v; break;
            case KEY_THRESHOLD: if (v >= 5 && v <= 120) S.threshold = v; else st = ST_BAD_REQUEST; break;
            case KEY_VFLIP:     if (v <= 1) { S.vflip = v; apply_orientation(); } else st = ST_BAD_REQUEST; break;
            case KEY_HMIRROR:   if (v <= 1) { S.hmirror = v; apply_orientation(); } else st = ST_BAD_REQUEST; break;
            case KEY_MATCH:     if (v <= 100) { match_min = v; taught_save(0, !(taught_mask & 1)); } else st = ST_BAD_REQUEST; break;
            case KEY_SLEEP:     if (v <= 3600) { sleep_s = v; sleep_save(); last_use = esp_timer_get_time(); } else st = ST_BAD_REQUEST; break;
            default: st = ST_BAD_REQUEST;
            }
            if (st == ST_OK) settings_save();
            if (st == ST_OK && (key == KEY_VFLIP || key == KEY_HMIRROR)) has_bg = false; /* picture changed */
            p[1] = key; put_u16(&p[2], v);
            ESP_LOGI(TAG, "set key %u = %u: %s", key, v, st == ST_OK ? "saved" : "rejected");
        }
        p[0] = st;
        send(RSP_SET, f->seq, p, 4);
        break;
    }
    case CMD_TEACH: {
        cam_wake();
        uint8_t slot = f->len >= 1 ? f->payload[0] : 0;
        uint8_t st = ST_OK; shape_sig_t sg = {0};
        if (slot >= TAUGHT_SLOTS) st = ST_BAD_REQUEST;
        else if (!cam_ok) st = ST_CAM_ERROR;
        else if (!has_bg) st = ST_NO_BG;
        else if (!grab_average(work, 3)) st = ST_CAM_ERROR;
        else if (shape_signature(work, bg, FRAME_W, FRAME_H, S.threshold, &sg)) st = ST_NO_OBJECT;
        else { taught[slot] = sg; taught_mask |= 1 << slot; taught_save(slot, false); }
        ESP_LOGI(TAG, "teach slot %u: %s (length %u px, width %u px)", slot, st == ST_OK ? "saved" : "failed", sg.len, sg.wid);
        p[0] = st; p[1] = slot; put_u16(&p[2], sg.len); put_u16(&p[4], sg.wid);
        send(RSP_TEACH, f->seq, p, 6);
        break;
    }
    case CMD_IDENTIFY: {
        cam_wake();
        vision_result_t r = { .status = ST_CAM_ERROR };
        uint8_t best_slot = NO_MATCH; int best = 0; shape_sig_t sg = {0};
        if (!cam_ok) r.status = ST_CAM_ERROR;
        else if (!has_bg) r.status = ST_NO_BG;
        else if (!grab_average(work, 2)) r.status = ST_CAM_ERROR;
        else {
            vision_cfg_t vc = { .axis = S.axis, .threshold = S.threshold, .min_frac = 30, .min_width = 6, .max_gap = 3 };
            vision_measure(work, bg, FRAME_W, FRAME_H, &vc, &r);
            if (shape_signature(work, bg, FRAME_W, FRAME_H, S.threshold, &sg) == 0) {
                for (int i = 0; i < TAUGHT_SLOTS; i++) {
                    if (!(taught_mask & (1 << i))) continue;
                    int sc = shape_match(&sg, &taught[i]);
                    ESP_LOGI(TAG, "identify: slot %d score %d", i, sc);
                    if (sc > best) { best = sc; if (sc >= match_min) best_slot = i; }
                }
            } else if (r.status == ST_OK) r.status = ST_NO_OBJECT;
        }
        uint16_t mm10 = 0;
        if (r.status == ST_OK && S.mm_per_px_x1000)
            mm10 = (uint16_t)(((uint32_t)r.width_px * S.mm_per_px_x1000 + 50) / 100);
        ESP_LOGI(TAG, "identify: status %d, best slot %d score %d (needs %u), width %u px", r.status,
                 best_slot == NO_MATCH ? -1 : best_slot, best, match_min, r.width_px);
        p[0] = r.status; p[1] = best_slot; p[2] = (uint8_t)best; p[3] = taught_mask;
        put_u16(&p[4], r.width_px); put_u16(&p[6], r.center_px); put_u16(&p[8], r.span_px);
        put_u16(&p[10], mm10); put_u16(&p[12], sg.len);
        send(RSP_IDENTIFY, f->seq, p, 14);
        break;
    }
    case CMD_FORGET: {
        uint8_t slot = f->len >= 1 ? f->payload[0] : NO_MATCH;
        for (int i = 0; i < TAUGHT_SLOTS; i++)
            if ((slot == NO_MATCH || slot == i) && (taught_mask & (1 << i))) { taught_mask &= ~(1 << i); taught_save(i, true); }
        p[0] = (slot == NO_MATCH || slot < TAUGHT_SLOTS) ? ST_OK : ST_BAD_REQUEST;
        send(RSP_ACK, f->seq, p, 1);
        break;
    }
    case CMD_PREVIEW: {
        cam_wake();
        uint8_t th[PREVIEW_W * PREVIEW_H];
        if (!cam_ok || !grab_average(work, 1)) { p[0] = ST_CAM_ERROR; send(RSP_ACK, f->seq, p, 1); break; }
        vision_thumb(work, FRAME_W, FRAME_H, th, PREVIEW_W, PREVIEW_H);
        for (int row = 0; row < PREVIEW_H; row++) {
            p[0] = row;
            memcpy(&p[1], &th[row * PREVIEW_W], PREVIEW_W);
            send(RSP_PREVIEW, f->seq, p, PREVIEW_W + 1);
        }
        break;
    }
    default:
        p[0] = ST_BAD_REQUEST;
        send(RSP_ACK, f->seq, p, 1);
    }
}

static void led_task(void *arg)
{
    /* healthy: one short blink every 2 s. camera error: fast blink. */
    int t = 0;
    for (;;) {
        bool on;
        if (esp_timer_get_time() < led_pulse_until) on = true;
        else if (!cam_ok) on = (t % 200) < 100;
        else on = (t % 2000) < 60;
        gpio_set_level(PIN_RED_LED, on ? 0 : 1);
        vTaskDelay(pdMS_TO_TICKS(20));
        t += 20;
    }
}

void app_main(void)
{
    /* flash LED off, red LED off */
    gpio_reset_pin(PIN_FLASH_LED);
    gpio_set_direction(PIN_FLASH_LED, GPIO_MODE_OUTPUT);
    gpio_set_level(PIN_FLASH_LED, 0);
    gpio_reset_pin(PIN_RED_LED);
    gpio_set_direction(PIN_RED_LED, GPIO_MODE_OUTPUT);
    gpio_set_level(PIN_RED_LED, 1);

    ESP_LOGI(TAG, "Vision Gripper Hub v2.4 camera firmware %s", FW_VERSION);

    esp_err_t e = nvs_flash_init();
    if (e == ESP_ERR_NVS_NO_FREE_PAGES || e == ESP_ERR_NVS_NEW_VERSION_FOUND) { nvs_flash_erase(); nvs_flash_init(); }
    settings_load();
    taught_load();
    sleep_load();
    ESP_LOGI(TAG, "taught objects: mask 0x%x, match needs %u", taught_mask, match_min);
    ESP_LOGI(TAG, "settings: axis %u, threshold %u, mm/px x1000 %u, vflip %u, hmirror %u",
             S.axis, S.threshold, S.mm_per_px_x1000, S.vflip, S.hmirror);

    bool psram = esp_psram_is_initialized();
    ESP_LOGI(TAG, "PSRAM: %s (%u KB). Flash chip size: see boot log above.", psram ? "found" : "NOT found",
             psram ? (unsigned)(esp_psram_get_size() / 1024) : 0);

    uint32_t caps = psram ? (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) : MALLOC_CAP_8BIT;
    bg = heap_caps_malloc(FRAME_W * FRAME_H, caps);
    work = heap_caps_malloc(FRAME_W * FRAME_H, caps);

    /* link UART: pins set explicitly (default pins would hit PSRAM / flash) */
    uart_config_t uc = { .baud_rate = LINK_BAUD, .data_bits = UART_DATA_8_BITS, .parity = UART_PARITY_DISABLE,
                         .stop_bits = UART_STOP_BITS_1, .flow_ctrl = UART_HW_FLOWCTRL_DISABLE, .source_clk = UART_SCLK_DEFAULT };
    ESP_ERROR_CHECK(uart_driver_install(LINK_UART, 1024, 2048, 0, NULL, 0));
    ESP_ERROR_CHECK(uart_param_config(LINK_UART, &uc));
    ESP_ERROR_CHECK(uart_set_pin(LINK_UART, PIN_LINK_TX, PIN_LINK_RX, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE));
    gpio_pullup_en(PIN_LINK_RX);

    xTaskCreate(led_task, "led", 2048, NULL, 2, NULL);

    if (!psram) ESP_LOGE(TAG, "the camera needs PSRAM for its picture buffers (YUV422 320x240)");
    cam_psram = psram;
    cam_ok = psram && bg && work && camera_start(psram);
    last_use = esp_timer_get_time();
    ESP_LOGI(TAG, "camera %s (%s). Waiting for the Glyph on the camera link (115200 8N1).", cam_ok ? "ready" : "FAILED - check the ribbon; red LED blinks fast", sensor_name);

    link_parser_t lp;
    link_parser_reset(&lp);
    uint8_t rx[64];
    uint32_t bytes = 0, frames = 0; int64_t next_log = esp_timer_get_time() + 5000000;
    for (;;) {
        int n = uart_read_bytes(LINK_UART, rx, sizeof rx, pdMS_TO_TICKS(50));
        if (n > 0) bytes += n;
        for (int i = 0; i < n; i++)
            if (link_feed(&lp, rx[i])) { frames++; handle(&lp.f); }
        if (!cam_asleep && cam_ok && sleep_s && esp_timer_get_time() - last_use > (int64_t)sleep_s * 1000000) cam_sleep();
        if (esp_timer_get_time() > next_log) {
            /* wire check: the Glyph sends a ping at least every 1-5 s */
            ESP_LOGI(TAG, "link check: %u bytes, %u good messages from the Glyph in the last 5 s (sensor %s)%s", (unsigned)bytes, (unsigned)frames, cam_asleep ? "asleep" : "awake",
                     bytes == 0 ? " - NOTHING arrives on IO13: check the Glyph D14 -> camera IO13 wire and GND" :
                     frames == 0 ? " - bytes but no valid message: noise, wrong baud, or wires swapped" : "");
            bytes = frames = 0; next_log = esp_timer_get_time() + 5000000;
        }
    }
}
