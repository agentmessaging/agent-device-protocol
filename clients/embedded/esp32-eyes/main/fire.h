// A fire computed on the board, for 🔥: flames that rise, flicker and lean, and smoke that leaves them and drifts up.
// Pure arithmetic, so it is tested and previewed on a computer.
#pragma once
#include <stdint.h>

#define FIRE_W 80  // drawn 3 times as big on a 240 x 240 eye
#define FIRE_H 80

typedef struct {
  uint8_t heat[FIRE_H][FIRE_W];   // 0 cold .. 255 white hot
  uint8_t smoke[FIRE_H][FIRE_W];  // 0 clear .. 255 thick
  uint8_t cool[FIRE_H][FIRE_W];   // smooth noise that scrolls up: where it is high, flames break into tongues
  uint32_t seed;
  int steps;  // how many steps it has run
} fire_t;

void fire_start(fire_t *f, uint32_t seed);
void fire_step(fire_t *f);  // one step, a 30th of a second
// The picture: 240 x 240 in the panel's colour order (eye_rgb)
void fire_draw(const fire_t *f, uint16_t *out);
