// The ROM's TJpgDec (ESP32-C5 and ESP32-S3 alike) decodes block by block, so only the 240 x 240 picture is kept,
// whatever the photo's size
#include "picture.h"

#include <string.h>

#include "draw.h"

int picture_scale(int width, int height) {
  int s = 0;
  while (s < 3 && (width >> (s + 1)) >= EYE_W && (height >> (s + 1)) >= EYE_H) s++;
  return s;
}

#ifdef ESP_PLATFORM
#include "rom/tjpgd.h"

typedef struct {
  const uint8_t *src;
  size_t len, at;
  uint16_t *out;
  int x0, y0;  // the crop's corner in the scaled picture (negative: the picture is smaller, centred on black)
} job_t;

static UINT input(JDEC *jd, BYTE *buf, UINT n) {
  job_t *j = jd->device;
  if (n > j->len - j->at) n = j->len - j->at;
  if (buf) memcpy(buf, j->src + j->at, n);
  j->at += n;
  return n;
}

static UINT output(JDEC *jd, void *bitmap, JRECT *r) {
  job_t *j = jd->device;
  const BYTE *p = bitmap;  // RGB888, the block's rows one after another
  for (int y = r->top; y <= r->bottom; y++)
    for (int x = r->left; x <= r->right; x++, p += 3) {
      int ox = x - j->x0, oy = y - j->y0;
      if (ox >= 0 && ox < EYE_W && oy >= 0 && oy < EYE_H) j->out[oy * EYE_W + ox] = eye_rgb(p[0], p[1], p[2]);
    }
  return 1;
}

int picture_decode(const uint8_t *jpeg, size_t len, uint16_t *out) {
  static uint8_t pool[8192];  // TJpgDec's tables and work area
  JDEC jd;
  job_t j = {jpeg, len, 0, out, 0, 0};
  JRESULT rc = jd_prepare(&jd, input, pool, sizeof pool, &j);
  if (rc != JDR_OK) return -(int)rc;
  int s = picture_scale(jd.width, jd.height);
  j.x0 = ((int)(jd.width >> s) - EYE_W) / 2, j.y0 = ((int)(jd.height >> s) - EYE_H) / 2;
  memset(out, 0, EYE_W * EYE_H * 2);
  rc = jd_decomp(&jd, output, s);
  return rc == JDR_OK ? 0 : -10 - (int)rc;
}
#endif
