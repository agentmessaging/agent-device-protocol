// S008 text: Bangers glyphs, FONT_H rows tall, 4-bit (16 levels of ink), from main/font.c (tools/make_font.py)
#pragma once
#include <stdint.h>

#define FONT_H 56
#define FONT_GLYPHS_N 191  // Latin-1: 32..126, then 160..255

typedef struct {
  uint32_t offset;  // into FONT_DATA; FONT_H rows of (width + 1) / 2 bytes, two pixels a byte, left in the high nibble
  uint8_t width;    // advance, in pixels
} font_glyph_t;

extern const uint8_t FONT_DATA[];
extern const font_glyph_t FONT_GLYPHS[FONT_GLYPHS_N];
extern const int FONT_CAP_TOP, FONT_CAP_BOTTOM;  // the rows a capital letter fills
