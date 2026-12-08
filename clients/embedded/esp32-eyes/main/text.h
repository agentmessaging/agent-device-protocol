// S008 text on the eyes: fit (both eyes show the same words, as large as they fit), ticker (one line running
// right to left across both eyes, round and round) and number (a digital counter). Pure arithmetic, so the
// same code draws on the board and in test/text_preview.c.
#pragma once
#include <stdint.h>

enum { TEXT_FIT, TEXT_TICKER, TEXT_NUMBER, TEXT_LABEL };  // label: the board's own still notices, never sent
#define TEXT_MAX 200  // bytes of UTF-8 the eyes take (the main board advertises this bound)
#define TEXT_GAP 60   // pixels between the two eyes, for the ticker

typedef struct {
  int style, n;
  uint8_t glyph[TEXT_MAX];  // font glyph index, or for numbers the character itself
  // layout
  int scale, lines, first[2], count[2], width[2], top[2];  // scale in quarters (4 = 1x); per line: first glyph,
                                                           // glyphs, width in pixels, top row
  int cell, thick;                                         // number: digit height and segment thickness
  int64_t start;                                           // ticker: when it started, in µs
  // this frame: for each eye, line and column, the glyph there (-1 none) and the column inside it
  int16_t at[2][2][240];
  uint8_t gx[2][2][240];
  uint16_t ink[16], dim;
} text_t;

int text_style(const char *name);  // -1 when unknown
// Lays out UTF-8 text (characters outside Latin-1 become '?'). A fit text that is not one large line becomes a ticker.
void text_set(text_t *t, int style, const char *utf8, int64_t now);
// How long text set for ms stays: a ticker at least one whole pass across both eyes (0 stays 0)
int text_read_ms(const text_t *t, int ms);
void text_frame(text_t *t, int64_t now);  // before each frame: where the ticker is
// The colour of upright pixel (x, y) of eye 0 (the person's left) or 1, as eye_rgb() gives it
uint16_t text_pixel(const void *t, int eye, int x, int y);
