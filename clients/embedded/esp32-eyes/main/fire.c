// Each step every cell takes the average of the cells below it, less a cooling noise that scrolls up with the
// flames, so the heat rises in tongues that break off (Hugo Elias's fire). Where a tongue dies, smoke appears; it
// rises more slowly, spreads and thins.
#include "fire.h"

#include <string.h>

#include "draw.h"

static uint32_t rnd(fire_t *f) {  // xorshift: quick, and the same on every board
  f->seed ^= f->seed << 13, f->seed ^= f->seed >> 17, f->seed ^= f->seed << 5;
  return f->seed;
}

void fire_start(fire_t *f, uint32_t seed) {
  memset(f, 0, sizeof *f);
  f->seed = seed ? seed : 1;
  static uint8_t t[FIRE_H][FIRE_W];
  for (int y = 0; y < FIRE_H; y++)
    for (int x = 0; x < FIRE_W; x++) f->cool[y][x] = (uint8_t)(rnd(f) % 255);
  for (int pass = 0; pass < 6; pass++) {  // smooth it, wrapping round, so it scrolls without a seam
    for (int y = 0; y < FIRE_H; y++)
      for (int x = 0; x < FIRE_W; x++)
        t[y][x] = (uint8_t)((f->cool[y][(x + FIRE_W - 1) % FIRE_W] + f->cool[y][(x + 1) % FIRE_W] +
                             f->cool[(y + FIRE_H - 1) % FIRE_H][x] + f->cool[(y + 1) % FIRE_H][x]) / 4);
    memcpy(f->cool, t, sizeof t);
  }
  for (int y = 0; y < FIRE_H; y++)  // spread it to 1..16: the flames reach about two thirds up
    for (int x = 0; x < FIRE_W; x++) {
      int c = 1 + (f->cool[y][x] - 104) * 16 / 48;
      f->cool[y][x] = (uint8_t)(c < 1 ? 1 : c > 16 ? 16 : c);
    }
}

void fire_step(fire_t *f) {
  f->steps++;
  // The fuel: a bed of embers in the middle, hot spots that come and go
  for (int x = 0; x < FIRE_W; x++) {
    int d = x - FIRE_W / 2, R = FIRE_W * 3 / 10, edge = d < 0 ? -d : d;  // hottest in the middle, weaker at the edges
    for (int y = FIRE_H - 2; y < FIRE_H; y++)
      f->heat[y][x] = edge >= R ? 0 : (int)(rnd(f) % R) >= edge ? 255 : (uint8_t)(rnd(f) % 140);
  }
  // A slow wind: now and then a row is taken a cell to the side, so the flames lean a little and straighten
  int phase = f->steps % 300, wind = phase < 100 ? 0 : phase < 200 ? 1 : -1;
  int off = f->steps % FIRE_H;
  for (int y = 0; y < FIRE_H - 2; y++) {
    int w = wind && rnd(f) % 5 == 0 ? wind : 0;
    for (int x = 1; x < FIRE_W - 1; x++) {
      int sx = x + w < 1 ? 1 : x + w > FIRE_W - 2 ? FIRE_W - 2 : x + w;
      int h = (f->heat[y + 1][sx - 1] + f->heat[y + 1][sx + 1] + f->heat[y + 2][sx] + f->heat[y + 1][sx]) / 4;
      int nh = h - f->cool[(y + off) % FIRE_H][x] - (y < FIRE_H / 3 ? 2 : 0);
      if (nh < 0) nh = 0;
      // Smoke from the tips of the flames, and from the smoke below, every other step
      int s = f->smoke[y][x];
      if (f->steps % 2 == 0) s = (f->smoke[y + 1][sx - 1] + 2 * f->smoke[y + 1][sx] + f->smoke[y + 1][sx + 1]) * 15 / 64;
      if (h > 8 && h < 70 && nh < h) s += (70 - h) / 10;
      s -= (int)(rnd(f) % 2);  // it thins
      f->heat[y][x] = (uint8_t)nh;
      f->smoke[y][x] = (uint8_t)(s < 0 ? 0 : s > 255 ? 255 : s);
    }
  }
}

// Black, deep red, orange, yellow, white: the colour of hot gas
static void flame(int h, int *r, int *g, int *b) {
  *r = h < 85 ? h * 3 : 255;
  *g = h < 85 ? 0 : h < 170 ? (h - 85) * 3 : 255;
  *b = h < 170 ? 0 : (h - 170) * 3;
}

void fire_draw(const fire_t *f, uint16_t *out) {
  for (int y = 0; y < FIRE_H; y++)
    for (int x = 0; x < FIRE_W; x++) {
      int fy = y < FIRE_H - 2 ? y : FIRE_H - 3;  // the fuel rows stay hidden under the flames
      int r, g, b, h = f->heat[fy][x], s = f->smoke[fy][x];
      flame(h, &r, &g, &b);
      if (h < 90 && s) {  // smoke shows where the flame is weak: grey, lighter as it climbs
        int a = s * 4 > 170 ? 170 : s * 4, grey = 140 - y / 2;
        r = (r * (255 - a) + grey * a) / 255, g = (g * (255 - a) + (grey - 6) * a) / 255, b = (b * (255 - a) + (grey - 10) * a) / 255;
      }
      uint16_t c = eye_rgb(r, g, b);
      for (int dy = 0; dy < 3; dy++)
        for (int dx = 0; dx < 3; dx++) out[(y * 3 + dy) * EYE_W + x * 3 + dx] = c;
    }
}
