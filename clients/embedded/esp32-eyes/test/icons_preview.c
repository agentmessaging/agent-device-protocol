// cc -I main test/icons_preview.c main/icons.c main/draw.c -o /tmp/i && /tmp/i > icons.ppm
// Every icon as the eye draws it, upright, a 10 x 6 grid of 240 px eyes: one PPM on stdout
#include <stdio.h>
#include "icons.h"
#include "draw.h"

static uint16_t row[EYE_W];

int main(void) {
  const int cols = 10, rows = (ICON_COUNT + cols - 1) / cols, W = cols * EYE_W, H = rows * EYE_H;
  printf("P6 %d %d 255\n", W, H);
  for (int Y = 0; Y < H; Y++)
    for (int X = 0; X < W; X++) {
      int c = (Y / EYE_H) * cols + X / EYE_W, x = X % EYE_W, y = Y % EYE_H, dx = x - 120, dy = y - 120;
      unsigned char rgb[3] = {40, 40, 40};
      if (c < ICON_COUNT && dx * dx + dy * dy < 120 * 120) {  // the round screen
        eye_look_t e = {.open = 1, .icon = ICONS[c].px, .icon_palette = ICONS[c].palette};
        eye_draw_rows(&e, EYE_HEADER_UP, y, 1, row);
        uint16_t v = (uint16_t)((row[x] << 8) | (row[x] >> 8));
        rgb[0] = (v >> 11) << 3, rgb[1] = ((v >> 5) & 63) << 2, rgb[2] = (v & 31) << 3;
      }
      fwrite(rgb, 1, 3, stdout);
    }
  return 0;
}
