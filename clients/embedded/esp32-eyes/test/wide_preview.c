// The faces as the 640x172 screen shows them, one under the other, as a PPM:
// cc -I main test/wide_preview.c main/{draw,expressions,text,font,icons}.c -lm -o /tmp/wide && /tmp/wide > /tmp/wide.ppm
#include <stdio.h>
#include <string.h>
#include "draw.h"
#include "expressions.h"
#include "icons.h"
#include "text.h"

static uint16_t px[640 * 172];

static void show(const eye_look_t e[2]) {
  eye_draw_wide(&e[0], &e[1], 640, 172, 386, 0, 640, false, px);
  for (int y = 0; y < 172; y++)
    for (int x = 0; x < 640; x++) {
      uint16_t c = px[x * 172 + 171 - y];
      c = (uint16_t)(c << 8 | c >> 8);
      putchar(c >> 11 << 3), putchar((c >> 5 & 63) << 2), putchar((c & 31) << 3);
    }
  for (int k = 0; k < 640 * 4 * 3; k++) putchar(90);
}

int main(void) {
  printf("P6 640 %d 255\n", 176 * (EXPRESSIONS + 3));
  for (int n = 0; n < EXPRESSIONS; n++) {
    eye_look_t e[2] = {{.inner = 1}, {.inner = -1, .eye = 1}};
    for (int i = 0; i < 2; i++) {
      eye_target_t g;
      expression_target(n, i, 1, &g);
      e[i].open = g.open, e[i].tilt = g.tilt, e[i].lower = g.lower, e[i].iris = g.iris, e[i].pupil = g.pupil;
      e[i].shape = g.shape, e[i].color = eye_rgb(g.r, g.g, g.b);
      if (g.has_look) e[i].look_x = g.look_x, e[i].look_y = g.look_y;
    }
    show(e);
  }
  eye_look_t icon[2] = {{.icon = ICONS[0].px, .icon_palette = ICONS[0].palette}, {.icon = ICONS[0].px, .icon_palette = ICONS[0].palette}};
  show(icon);
  static text_t t;
  const char *words[2] = {"HELLO", "42"};
  for (int k = 0; k < 2; k++) {
    text_set(&t, k ? text_style("number") : text_style("fit"), words[k], 0);
    text_frame(&t, 1500000);
    eye_look_t e[2] = {{.overlay = text_pixel, .overlay_ctx = &t}, {.overlay = text_pixel, .overlay_ctx = &t, .eye = 1}};
    show(e);
  }
  return 0;
}
