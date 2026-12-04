// The fire: hot at the bottom, cooler going up, smoke above the flames; and a preview of a few moments (PPM to stdout)
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

#include "draw.h"
#include "fire.h"

static fire_t f;
static uint16_t px[EYE_W * EYE_H];

int main(void) {
  fire_start(&f, 7);
  for (int i = 0; i < 300; i++) fire_step(&f);
  long low = 0, high = 0, smoke_top = 0, smoke_low = 0;
  for (int x = 0; x < FIRE_W; x++) {
    low += f.heat[FIRE_H - 5][x], high += f.heat[10][x];
    for (int y = 0; y < FIRE_H / 2; y++) smoke_top += f.smoke[y][x];
  }
  for (int x = 0; x < FIRE_W; x++) smoke_low += f.smoke[FIRE_H - 3][x];
  assert(low > high * 3);       // the flames burn at the bottom
  assert(smoke_top > 0);        // smoke rises above them
  assert(smoke_top > smoke_low);
  // Preview: four moments side by side, 960 x 240
  printf("P6 960 240 255\n");
  static uint8_t img[240][960][3];
  for (int k = 0; k < 4; k++) {
    for (int i = 0; i < 9; i++) fire_step(&f);
    fire_draw(&f, px);
    for (int y = 0; y < 240; y++)
      for (int x = 0; x < 240; x++) {
        uint16_t v = px[y * 240 + x];
        v = (uint16_t)((v << 8) | (v >> 8));
        img[y][k * 240 + x][0] = (uint8_t)((v >> 11) << 3), img[y][k * 240 + x][1] = (uint8_t)(((v >> 5) & 63) << 2),
        img[y][k * 240 + x][2] = (uint8_t)((v & 31) << 3);
      }
  }
  fwrite(img, 1, sizeof img, stdout);
  fprintf(stderr, "fire ok\n");
}
