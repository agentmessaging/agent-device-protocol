// cc -I main test/expressions_preview.c main/expressions.c main/draw.c -lm -o /tmp/p && /tmp/p > expressions.ppm
// All 16 expressions at full intensity, both eyes, upright as a person sees the toy: a 4 x 4 grid, one PPM on stdout
#include <stdio.h>
#include "expressions.h"

static uint16_t row[EYE_W];

int main(void) {
  const int cw = EYE_W * 2 + 20, ch = EYE_H + 20, W = cw * 4, H = ch * 4;
  printf("P6 %d %d 255\n", W, H);
  for (int Y = 0; Y < H; Y++)
    for (int X = 0; X < W; X++) {
      int c = (Y / ch) * 4 + X / cw, x = X % cw, y = Y % ch - 10, eye = x >= EYE_W + 10 ? 1 : 0, ex = x - (eye ? EYE_W + 10 : 0);
      unsigned char rgb[3] = {40, 40, 40};
      if (y >= 0 && y < EYE_H && ex >= 0 && ex < EYE_W) {
        eye_target_t t;
        expression_target(c, eye, 1, &t);
        // The left display is on the person's left; its inner side (towards the other eye) is +x
        eye_look_t e = {t.look_x, t.look_y, t.open, t.iris, t.pupil, eye_rgb(t.r, t.g, t.b), t.tilt, t.lower, t.shape, eye ? -1 : 1};
        eye_draw_rows(&e, EYE_HEADER_UP, y, 1, row);
        uint16_t v = (uint16_t)((row[ex] << 8) | (row[ex] >> 8));
        rgb[0] = (v >> 11) << 3, rgb[1] = ((v >> 5) & 63) << 2, rgb[2] = (v & 31) << 3;
      }
      fwrite(rgb, 1, 3, stdout);
    }
  return 0;
}
