/*
 * Gripper link protocol v1 — camera (ESP32S-CAM) <-> Glyph (ESP32-S3)
 * UART 115200 8N1, Glyph GPIO14 TX -> camera GPIO13 RX, camera GPIO14 TX -> Glyph GPIO13 RX.
 *
 * Frame:  0xA5 | type | seq | len | payload[len] | crc8
 *         crc8 = CRC-8 (poly 0x07, init 0x00) over type, seq, len and payload.
 *
 * The Glyph always starts an exchange. The camera answers with type | 0x80 and the same seq.
 * Bytes that do not form a valid frame (boot noise, glitches) are dropped.
 *
 * This file is identical in both firmwares. Change it in both or neither.
 */
#pragma once
#include <stdint.h>
#include <stddef.h>

#define LINK_BAUD          115200
#define LINK_SOF           0xA5
#define LINK_MAX_PAYLOAD   40
#define LINK_PROTO_VERSION 2   /* v2 adds TEACH / IDENTIFY / FORGET */

/* Glyph -> camera */
enum {
    CMD_PING     = 0x01, /* no payload */
    CMD_MEASURE  = 0x02, /* no payload: take a picture, measure the object between the jaws */
    CMD_LEARN_BG = 0x03, /* no payload: remember the empty-jaw picture */
    CMD_SET      = 0x05, /* key u8, value u16 LE: camera stores it */
    CMD_PREVIEW  = 0x06, /* no payload: camera sends a 32x24 grey thumbnail as 24 PREVIEW_ROW replies */
    CMD_TEACH    = 0x07, /* slot u8: remember the object between the jaws as taught object 'slot' */
    CMD_IDENTIFY = 0x08, /* no payload: measure AND compare the object with the taught ones */
    CMD_FORGET   = 0x09, /* slot u8 (0xFF = all) */
};

/* camera -> Glyph (type | 0x80) */
enum {
    RSP_PONG     = 0x81, /* proto u8, cam_ok u8, has_bg u8, psram_kb u16, frame_w u16, frame_h u16 */
    RSP_RESULT   = 0x82, /* status u8, width_px u16, center_px u16, span_px u16, width_mm_x10 u16 */
    RSP_ACK      = 0x83, /* status u8 */
    RSP_SET      = 0x85, /* status u8, key u8, value u16 */
    RSP_PREVIEW  = 0x86, /* row u8, 32 grey bytes */
    RSP_TEACH    = 0x87, /* status u8, slot u8, len u16, wid u16 */
    RSP_IDENTIFY = 0x88, /* status u8, slot u8 (0xFF = no match), score u8, taught mask u8,
                            width_px u16, center_px u16, span_px u16, width_mm_x10 u16, len_px u16 */
};

/* status codes */
enum {
    ST_OK          = 0,
    ST_NO_OBJECT   = 1,
    ST_NO_BG       = 2,
    ST_CAM_ERROR   = 3,
    ST_BAD_REQUEST = 4,
};

/* CMD_SET keys (camera settings, kept in the camera's flash) */
enum {
    KEY_AXIS       = 1, /* 0 = measure across picture columns (left-right), 1 = across rows (up-down) */
    KEY_MM_PER_PX  = 2, /* millimetres per pixel x1000; 0 = not calibrated, width_mm_x10 is then 0 */
    KEY_THRESHOLD  = 3, /* grey difference that counts as "object", 5..120 */
    KEY_VFLIP      = 4, /* 0/1 */
    KEY_HMIRROR    = 5, /* 0/1 */
    KEY_MATCH      = 6, /* lowest score (0..100) that counts as "this is the taught object", default 70 */
    KEY_SLEEP      = 7, /* camera: seconds without work before the sensor powers down (cooler); 0 = never, default 30 */
};

#define TAUGHT_SLOTS 4
#define NO_MATCH     0xFF

#define PREVIEW_W 32
#define PREVIEW_H 24

typedef struct {
    uint8_t type, seq, len;
    uint8_t payload[LINK_MAX_PAYLOAD];
} link_frame_t;

typedef struct {
    uint8_t state, idx, crc;
    link_frame_t f;
} link_parser_t;

uint8_t link_crc8(const uint8_t *d, size_t n, uint8_t crc);
void    link_parser_reset(link_parser_t *p);
/* Feed one received byte. Returns 1 when a complete, valid frame is in p->f. */
int     link_feed(link_parser_t *p, uint8_t b);
/* Build a frame into out (needs len + 5 bytes). Returns bytes written, 0 if len too long. */
size_t  link_build(uint8_t *out, uint8_t type, uint8_t seq, const uint8_t *payload, uint8_t len);

static inline void     put_u16(uint8_t *p, uint16_t v) { p[0] = v & 0xFF; p[1] = v >> 8; }
static inline uint16_t get_u16(const uint8_t *p)       { return (uint16_t)(p[0] | (p[1] << 8)); }
