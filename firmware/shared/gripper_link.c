#include "gripper_link.h"
#include <string.h>

uint8_t link_crc8(const uint8_t *d, size_t n, uint8_t crc)
{
    while (n--) {
        crc ^= *d++;
        for (int i = 0; i < 8; i++) crc = (crc & 0x80) ? (uint8_t)((crc << 1) ^ 0x07) : (uint8_t)(crc << 1);
    }
    return crc;
}

enum { S_SOF, S_TYPE, S_SEQ, S_LEN, S_DATA, S_CRC };

void link_parser_reset(link_parser_t *p) { memset(p, 0, sizeof(*p)); }

int link_feed(link_parser_t *p, uint8_t b)
{
    switch (p->state) {
    case S_SOF:
        if (b == LINK_SOF) p->state = S_TYPE;
        return 0;
    case S_TYPE:
        p->f.type = b; p->crc = link_crc8(&b, 1, 0); p->state = S_SEQ;
        return 0;
    case S_SEQ:
        p->f.seq = b; p->crc = link_crc8(&b, 1, p->crc); p->state = S_LEN;
        return 0;
    case S_LEN:
        if (b > LINK_MAX_PAYLOAD) { p->state = (b == LINK_SOF) ? S_TYPE : S_SOF; return 0; }
        p->f.len = b; p->crc = link_crc8(&b, 1, p->crc); p->idx = 0;
        p->state = b ? S_DATA : S_CRC;
        return 0;
    case S_DATA:
        p->f.payload[p->idx++] = b; p->crc = link_crc8(&b, 1, p->crc);
        if (p->idx >= p->f.len) p->state = S_CRC;
        return 0;
    case S_CRC:
        if (b == p->crc) { p->state = S_SOF; return 1; }
        /* bad frame: the byte may itself start the next frame */
        p->state = (b == LINK_SOF) ? S_TYPE : S_SOF;
        return 0;
    }
    p->state = S_SOF;
    return 0;
}

size_t link_build(uint8_t *out, uint8_t type, uint8_t seq, const uint8_t *payload, uint8_t len)
{
    if (len > LINK_MAX_PAYLOAD) return 0;
    out[0] = LINK_SOF; out[1] = type; out[2] = seq; out[3] = len;
    if (len) memcpy(&out[4], payload, len);
    out[4 + len] = link_crc8(&out[1], 3 + len, 0);
    return 5 + len;
}
