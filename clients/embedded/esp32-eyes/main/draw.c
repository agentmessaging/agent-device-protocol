#include "draw.h"

uint16_t eye_rgb(int r, int g, int b) {
  uint16_t c = (uint16_t)(((r & 0xf8) << 8) | ((g & 0xfc) << 3) | (b >> 3));
  return (uint16_t)((c << 8) | (c >> 8));  // SPI sends the high byte first
}

void eye_draw_rows(const eye_look_t *e, int y0, int rows, uint16_t *out) {
  const int cx = EYE_W / 2 + (int)(e->look_x * 40), cy = EYE_H / 2 + (int)(e->look_y * 40);
  const int ir = (int)e->iris, pr = (int)e->pupil, hl = ir / 4;
  const int hx = cx - ir / 3, hy = cy - ir / 3;  // the highlight, up and left of the pupil
  const int lid = (int)((1.0f - e->open) * (EYE_H / 2));  // each lid covers this many rows from its edge
  const uint16_t black = 0, white = eye_rgb(255, 255, 255), ring = eye_rgb(20, 20, 30);
  for (int y = y0; y < y0 + rows; y++) {
    uint16_t *p = out + (y - y0) * EYE_W;
    if (y < lid || y >= EYE_H - lid) {
      for (int x = 0; x < EYE_W; x++) p[x] = black;
      continue;
    }
    int dy = y - cy, hdy = y - hy;
    for (int x = 0; x < EYE_W; x++) {
      int dx = x - cx, d2 = dx * dx + dy * dy, hdx = x - hx;
      uint16_t c = black;
      if (d2 <= ir * ir) {
        c = d2 <= pr * pr ? black : d2 >= (ir - 4) * (ir - 4) ? ring : e->color;
        if (hdx * hdx + hdy * hdy <= hl * hl) c = white;
      }
      p[x] = c;
    }
  }
}
