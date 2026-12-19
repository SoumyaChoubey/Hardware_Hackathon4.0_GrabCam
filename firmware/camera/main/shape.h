#pragma once
#include <stdint.h>

/* Teach-by-showing object recognition.
 * The object is found as the biggest blob that differs from the learned empty-jaw picture.
 * Its outline is described along its own longest direction, so the signature does not depend
 * on where the object lies or which way it is turned. */

#define SIG_BINS 12

typedef struct {
    uint16_t len;              /* length along the main axis, full-resolution pixels */
    uint16_t wid;              /* width across it */
    uint32_t area;             /* pixels (full resolution) */
    uint8_t  ext[SIG_BINS];    /* outline spread across the axis, per slice along it (0..255 of max) */
    uint8_t  fill[SIG_BINS];   /* material per slice (0..255 of max) */
} shape_sig_t;

/* Returns 0 and fills sig, or 1 when no object is found. thr = grey difference that counts as object. */
int shape_signature(const uint8_t *img, const uint8_t *bg, int w, int h, int thr, shape_sig_t *sig);

/* 0..100: how well 'a' matches the taught 'ref'. */
int shape_match(const shape_sig_t *a, const shape_sig_t *ref);
