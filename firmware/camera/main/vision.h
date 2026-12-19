#pragma once
#include <stdint.h>

typedef struct {
    uint8_t  axis;        /* 0: width runs along x (columns), 1: along y (rows) */
    uint8_t  threshold;   /* grey difference counted as "object" */
    uint8_t  min_frac;    /* % of band pixels in a line that must differ */
    uint16_t min_width;   /* runs narrower than this are noise */
    uint8_t  max_gap;     /* gaps up to this many lines are bridged */
} vision_cfg_t;

typedef struct {
    uint8_t  status;      /* ST_OK or ST_NO_OBJECT */
    uint16_t width_px;    /* object width across the jaws */
    uint16_t center_px;   /* centre of the object along the same axis */
    uint16_t span_px;     /* size of the picture along that axis */
} vision_result_t;

/* img and bg are 8-bit grey frames, w x h. Measures the widest object in the middle third of the picture. */
void vision_measure(const uint8_t *img, const uint8_t *bg, int w, int h,
                    const vision_cfg_t *cfg, vision_result_t *out);

/* Box-average a grey frame down to ow x oh. */
void vision_thumb(const uint8_t *img, int w, int h, uint8_t *out, int ow, int oh);
