// S007 expressions for the toy's eyes: each name as targets for the two eyes. Pure data and arithmetic, so the
// same table draws on the board and in test/expressions_preview.c.
#pragma once
#include <stdbool.h>
#include "draw.h"

#define EXPRESSIONS 16
extern const char *const expression_names[EXPRESSIONS];  // the protocol's order; 0 is neutral

typedef struct {
  float open, tilt, lower, iris, pupil;
  int r, g, b;
  int shape;
  float look_x, look_y;  // used when the expression sets where the eyes look (has_look)
  bool has_look;
} eye_target_t;

int expression_index(const char *name);  // -1 when unknown
// The target of eye 0 (the left display) or 1, at intensity k (0 neutral .. 1 full)
void expression_target(int index, int eye, float k, eye_target_t *out);
