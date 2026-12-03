// The eye picture, as a pure function of the look: no I/O, so it is the same on the board and in a test.
#pragma once
#include <stdint.h>

#define EYE_W 240
#define EYE_H 240

typedef struct {
  float look_x, look_y;  // -1..1: where the pupil points
  float open;            // 0 closed .. 1 open
  float iris;            // iris radius in pixels
  float pupil;           // pupil radius in pixels
  uint16_t color;        // iris colour, RGB565
} eye_look_t;

// How a display is mounted: its pin header up, or turned so the header points right or left
typedef enum { EYE_HEADER_UP, EYE_HEADER_RIGHT, EYE_HEADER_LEFT } eye_mount_t;

// Fills panel rows [y0, y0 + rows) of one eye, RGB565 in the panel's byte order (high byte first),
// turned so the picture is upright for the way the display is mounted
void eye_draw_rows(const eye_look_t *e, eye_mount_t mount, int y0, int rows, uint16_t *out);
uint16_t eye_rgb(int r, int g, int b);
