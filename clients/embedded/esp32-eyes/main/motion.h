// How an icon moves while it is shown: a heart beats and breathes, a gift bounces, a star twinkles. The device
// picks the motion from the emoji (S007: the device gives the drawing). Pure arithmetic, tested on a computer.
#pragma once
#include <stdint.h>

typedef struct {
  int dx, dy;  // pixels from the centre, upright
  int scale;   // sixteenths of a screen pixel per icon pixel; 32 is the normal size
  int fade;    // brightness, 0..256
} motion_t;

// ms: how long the icon has been shown. Every icon pops in over its first 250 ms.
void icon_motion(const char *emoji, int ms, motion_t *m);
