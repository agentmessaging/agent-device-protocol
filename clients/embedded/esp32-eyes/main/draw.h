// The eye picture, as a pure function of the look: no I/O, so it is the same on the board and in a test.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define EYE_W 240
#define EYE_H 240

typedef struct {
  float look_x, look_y;  // -1..1: where the pupil points
  float open;            // 0 closed .. 1 open
  float iris;            // iris radius in pixels
  float pupil;           // pupil radius in pixels
  uint16_t color;        // iris colour, RGB565
  // S007 expressions
  float tilt;            // -1..1 slant of the upper lid: + lowers the inner corner (angry), - the outer one (sad)
  float lower;           // 0..1 the lower lid raised in a curve (smiling eyes)
  int shape;             // EYE_ROUND or EYE_ARC (closed and smiling, like ^)
  int inner;             // +1 when the side towards the other eye is +x in the upright picture, -1 when it is -x
  // S007 icon: when set, the eye is this 120 x 120 picture drawn twice as big (see icons.h)
  const uint8_t *icon;
  const uint16_t *icon_palette;
  // S008 text: when set, every pixel comes from overlay (eye 0 is the person's left)
  uint16_t (*overlay)(const void *ctx, int eye, int x, int y);
  const void *overlay_ctx;
  int eye;
  // S009: the whole picture moved, scaled (32 = normal; 0 means 32) and faded (0..256; 0 means 256)
  int move_dx, move_dy, move_scale, move_fade;
  const uint16_t *picture;  // S010: 240 x 240 in the panel's colour order, upright, in place of the eye; NULL none
} eye_look_t;

enum { EYE_ROUND, EYE_ARC };

// How a display is mounted: its pin header up, or turned so the header points right or left
typedef enum { EYE_HEADER_UP, EYE_HEADER_RIGHT, EYE_HEADER_LEFT } eye_mount_t;

// Fills panel rows [y0, y0 + rows) of one eye, RGB565 in the panel's byte order (high byte first),
// turned so the picture is upright for the way the display is mounted
void eye_draw_rows(const eye_look_t *e, eye_mount_t mount, int y0, int rows, uint16_t *out);
// The upright rows [y0, y0 + rows) into the panel rectangle rect = {x0, y0, x1, y1} that holds them
void eye_draw_band(const eye_look_t *e, eye_mount_t mount, int y0, int rows, uint16_t *out, int rect[4]);
// Both eyes on one wide screen (w x h upright) whose own rows are the picture's columns: columns [x0, x0 + cols),
// h pixels each, from the bottom up; flip turns the picture 180 degrees; apart: pixels between the
// eyes' centres (text fills the middle whatever it is)
void eye_draw_wide(const eye_look_t *left, const eye_look_t *right, int w, int h, int apart, int x0, int cols, bool flip, uint16_t *out);
uint16_t eye_rgb(int r, int g, int b);
