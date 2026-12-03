#include "draw.h"

uint16_t eye_rgb(int r, int g, int b) {
  uint16_t c = (uint16_t)(((r & 0xf8) << 8) | ((g & 0xfc) << 3) | (b >> 3));
  return (uint16_t)((c << 8) | (c >> 8));  // SPI sends the high byte first
}

// One pixel of the upright picture
static uint16_t pixel(const eye_look_t *e, int x, int y) {
  const int cx = EYE_W / 2 + (int)(e->look_x * 40), cy = EYE_H / 2 + (int)(e->look_y * 40);
  const int ir = (int)e->iris, pr = (int)e->pupil, hl = ir / 4;
  const int lid = (int)((1.0f - e->open) * (EYE_H / 2));  // each lid covers this many rows from its edge
  if (e->open <= 0.06f) {  // closed (asleep, or mid-blink): one solid line across the whole eye
    int ex = x - EYE_W / 2;
    return (y >= EYE_H / 2 - 4 && y < EYE_H / 2 + 4 && ex * ex < 110 * 110) ? e->color : 0;
  }
  if (y < lid || y >= EYE_H - lid) return 0;
  int dx = x - cx, dy = y - cy, d2 = dx * dx + dy * dy;
  if (d2 > ir * ir) return 0;
  int hx = x - (cx - ir / 3), hy = y - (cy - ir / 3);  // the highlight, up and left of the pupil
  if (hx * hx + hy * hy <= hl * hl) return eye_rgb(255, 255, 255);
  if (d2 <= pr * pr) return 0;
  return d2 >= (ir - 4) * (ir - 4) ? eye_rgb(20, 20, 30) : e->color;
}

void eye_draw_rows(const eye_look_t *e, eye_mount_t mount, int y0, int rows, uint16_t *out) {
  for (int yp = y0; yp < y0 + rows; yp++) {
    uint16_t *p = out + (yp - y0) * EYE_W;
    for (int xp = 0; xp < EYE_W; xp++) {
      int x = xp, y = yp;  // panel (xp, yp) -> upright picture (x, y)
      if (mount == EYE_HEADER_RIGHT) { x = EYE_W - 1 - yp; y = xp; }
      else if (mount == EYE_HEADER_LEFT) { x = yp; y = EYE_H - 1 - xp; }
      p[xp] = pixel(e, x, y);
    }
  }
}
