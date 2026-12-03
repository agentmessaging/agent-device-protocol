// cc -I main test/draw_test.c main/draw.c -o /tmp/draw_test && /tmp/draw_test
#include <assert.h>
#include <stdio.h>
#include "draw.h"

static uint16_t px(const eye_look_t *e, int x, int y) {
  static uint16_t row[EYE_W];
  eye_draw_rows(e, EYE_HEADER_UP, y, 1, row);
  return row[x];
}

int main(void) {
  eye_look_t e = {.open = 1, .iris = 80, .pupil = 34, .color = eye_rgb(0, 200, 255)};
  assert(px(&e, 120, 120) == 0);               // the pupil, in the middle
  assert(px(&e, 120 + 60, 120) == e.color);    // the iris, to the right of the pupil
  assert(px(&e, 2, 2) == 0);                   // outside the eye
  e.look_x = 1;                                 // looking right moves the pupil 40 px
  assert(px(&e, 160, 120) == 0 && px(&e, 120 - 30, 120) == e.color);
  e.look_x = 0; e.open = 0.05f;                 // closed: the lids cover the iris
  assert(px(&e, 120 + 60, 60) == 0);
  assert(px(&e, 120, 120) == e.color && px(&e, 20, 120) == e.color);  // one unbroken line, pupil included
  // Turned display: upright (180, 120), inside the slit, is panel (xp = 120, yp = 59); upright (120, 10) is a lid
  eye_look_t s = {.open = 0.2f, .iris = 80, .pupil = 34, .color = eye_rgb(0, 200, 255)};
  static uint16_t band[EYE_W * EYE_H];
  eye_draw_rows(&s, EYE_HEADER_RIGHT, 0, EYE_H, band);
  assert(band[59 * EYE_W + 120] == s.color);
  assert(band[(EYE_W - 1 - 120) * EYE_W + 10] == 0);
  puts("draw ok");
  return 0;
}
