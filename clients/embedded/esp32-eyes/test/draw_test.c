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
  // Turned display (mirrored back): upright (180, 120), inside the slit, is panel (xp = 120, yp = 180); upright
  // (120, 10), a lid, is panel (10, 120)
  eye_look_t s = {.open = 0.2f, .iris = 80, .pupil = 34, .color = eye_rgb(0, 200, 255)};
  static uint16_t band[EYE_W * EYE_H];
  eye_draw_rows(&s, EYE_HEADER_RIGHT, 0, EYE_H, band);
  assert(band[180 * EYE_W + 120] == s.color);
  assert(band[120 * EYE_W + 10] == 0);
  // A band of upright rows lands where the whole picture has it, for every mount: both eyes change the same rows
  static uint16_t whole[EYE_W * EYE_H], part[EYE_W * 24];
  eye_look_t b = {.open = 0.7f, .iris = 80, .pupil = 34, .color = eye_rgb(0, 200, 255), .tilt = 0.5f, .inner = 1};
  for (eye_mount_t m = EYE_HEADER_UP; m <= EYE_HEADER_LEFT; m++) {
    eye_draw_rows(&b, m, 0, EYE_H, whole);
    for (int y0 = 0; y0 < EYE_H; y0 += 24) {
      int r[4];
      eye_draw_band(&b, m, y0, 24, part, r);
      assert((r[2] - r[0]) * (r[3] - r[1]) == EYE_W * 24);
      for (int yp = r[1]; yp < r[3]; yp++)
        for (int xp = r[0]; xp < r[2]; xp++) assert(part[(yp - r[1]) * (r[2] - r[0]) + xp - r[0]] == whole[yp * EYE_W + xp]);
    }
  }
  // S007: an arc is open in the middle
  eye_look_t a = {.open = 1, .iris = 80, .pupil = 34, .color = eye_rgb(0, 200, 255), .shape = EYE_ARC};
  assert(px(&a, 120, 120) == 0 && px(&a, 120, 160 - 80 + 8) == a.color);
  // Angry: the inner corner of the upper lid is lower than the outer one
  eye_look_t g = {.open = 1, .iris = 80, .pupil = 34, .color = eye_rgb(255, 40, 30), .tilt = 1, .inner = 1};
  assert(px(&g, 160, 70) == 0 && px(&g, 80, 70) == g.color);
  g.tilt = -1;  // sad: the outer corner is the lower one
  assert(px(&g, 160, 70) == g.color && px(&g, 80, 70) == 0);
  // Smiling: the lower lid covers the bottom of the iris in the middle, not at its sides
  eye_look_t m = {.open = 1, .iris = 80, .pupil = 34, .color = eye_rgb(0, 200, 255), .lower = 0.6f};
  assert(px(&m, 120, 120 + 70) == 0 && px(&m, 120 + 75, 125) == m.color);
  // One wide screen: its rows are the face's columns, from the bottom up. The pupils sit 120 px each side of the middle
  static uint16_t wide[640 * 172], turned[640 * 172];
  eye_look_t l = {.open = 1, .iris = 80, .pupil = 34, .color = eye_rgb(0, 200, 255), .tilt = 1, .inner = 1}, r = l;
  r.inner = -1;
  eye_draw_wide(&l, &r, 640, 172, 240, 0, 640, false, wide);
#define WIDE(x, y) wide[(x) * 172 + 171 - (y)]
  assert(WIDE(200, 86) == 0 && WIDE(440, 86) == 0 && WIDE(320, 86) == 0 && WIDE(200 - 50, 86) == l.color);
  assert(WIDE(200 + 40, 50) == 0 && WIDE(200 - 40, 50) == l.color);  // angry: both inner corners are the lower ones
  assert(WIDE(440 - 40, 50) == 0 && WIDE(440 + 40, 50) == l.color);
  eye_draw_wide(&l, &r, 640, 172, 240, 0, 640, true, turned);
  for (int k = 0; k < 640 * 172; k++) assert(turned[k] == wide[640 * 172 - 1 - k]);  // flip is a half turn
  for (int x = 0; x < 640; x += 32) {  // strips join into the whole
    eye_draw_wide(&l, &r, 640, 172, 240, x, 32, false, turned);
    for (int k = 0; k < 32 * 172; k++) assert(turned[k] == wide[x * 172 + k]);
  }
  puts("draw ok");
  return 0;
}
