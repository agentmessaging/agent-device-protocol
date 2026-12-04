// S010 pictures: a baseline JPEG of any size shown on a 240 x 240 eye, covering it and centred.
#pragma once
#include <stddef.h>
#include <stdint.h>

#define PICTURE_MAX (300 * 1024)  // the largest JPEG the link carries (a 1024 x 768 camera photo is about 100 KB)

// The decoder's scale: 1/2^n, the smallest picture whose short side still covers 240 (0..3)
int picture_scale(int width, int height);
// Decodes into out (240 x 240, the panel's colour order, as eye_rgb). 0 when shown; else below 0 (a damaged or progressive JPEG): -TJpgDec's
// code from preparing, -10 - its code from decoding.
int picture_decode(const uint8_t *jpeg, size_t len, uint16_t *out);
