// cc -I main test/text_preview.c main/text.c main/font.c main/draw.c -o /tmp/t && /tmp/t > text.ppm
// Each sample on both eyes, upright, one row per sample: one PPM on stdout. Also checks the layout.
#include <assert.h>
#include <stdio.h>
#include "draw.h"
#include "text.h"

static const struct { int style; const char *text; int64_t at; } SAMPLES[] = {
    {TEXT_NUMBER, "33%", 0}, {TEXT_NUMBER, "758", 0}, {TEXT_NUMBER, "12:30", 0}, {TEXT_FIT, "WHAT!!", 0},
    {TEXT_FIT, "OMG", 0}, {TEXT_FIT, "\xc2\xa1Hola Juan!", 0}, {TEXT_FIT, "BREAKING NEWS", 0}, {TEXT_TICKER, "BREAKING NEWS", 1500000},
    {TEXT_TICKER, "BREAKING NEWS", 3200000}};
enum { N = sizeof SAMPLES / sizeof *SAMPLES };
static text_t t;

int main(void) {
  // Short words are one large line; a long sentence runs as a ticker
  text_set(&t, TEXT_FIT, "OMG", 0);
  assert(t.style == TEXT_FIT && t.lines == 1 && t.scale >= 10);
  text_set(&t, TEXT_FIT, "this sentence is far too long for two lines on a small round eye", 0);
  assert(t.style == TEXT_TICKER);
  // Longer than a short word: it runs, and stays until it has crossed both eyes once
  text_set(&t, TEXT_FIT, "BREAKING NEWS", 0);
  assert(t.style == TEXT_TICKER && text_read_ms(&t, 4000) > 4000 && text_read_ms(&t, 60000) == 60000 && text_read_ms(&t, 0) == 0);
  text_set(&t, TEXT_FIT, "WHAT!!", 0);
  assert(t.style == TEXT_FIT && t.scale >= 7 && text_read_ms(&t, 4000) == 4000);
  // A still word stays inside the round eye, with a margin: no letter or "!" is cut by the edge
  const char *words[] = {"WHAT!!", "OMG", "Hi", "Hello", "Yes!"};
  for (unsigned w = 0; w < sizeof words / sizeof *words; w++) {
    text_set(&t, TEXT_FIT, words[w], 0);
    text_frame(&t, 0);
    for (int y = 0; y < 240; y++)
      for (int x = 0; x < 240; x++)
        if (text_pixel(&t, 0, x, y)) assert((x - 120) * (x - 120) + (y - 120) * (y - 120) <= 100 * 100);  // the glass shows less than the 120 px circle
  }
  // The board's own notice is drawn once: it never runs
  text_set(&t, TEXT_LABEL, "RESTART x3", 0);
  assert(t.style == TEXT_FIT && t.lines >= 1);
  assert(text_style("label") < 0);
  text_set(&t, TEXT_FIT, "\xe2\x9c\x85", 0);  // ✅, outside Latin-1: one '?'
  assert(t.n == 1 && t.glyph[0] == '?' - 32);
  // The ticker loops: long after the first copy has gone, the face still shows text, and both eyes do
  text_set(&t, TEXT_TICKER, "BREAKING NEWS", 0);
  for (int64_t at = 3000000; at <= 60000000; at += 1700000) {
    text_frame(&t, at);
    int lit = 0;
    for (int e = 0; e < 2; e++)
      for (int x = 0; x < 240; x++) lit += t.at[e][0][x] >= 0;
    assert(lit > 0);
  }
  const int W = (EYE_W * 2 + TEXT_GAP), H = N * (EYE_H + 10);
  printf("P6 %d %d 255\n", W, H);
  for (int Y = 0; Y < H; Y++) {
    int k = Y / (EYE_H + 10), y = Y % (EYE_H + 10);
    if (!(Y % (EYE_H + 10)) && k < N) text_set(&t, SAMPLES[k].style, SAMPLES[k].text, 0), text_frame(&t, SAMPLES[k].at);
    for (int X = 0; X < W; X++) {
      int eye = X >= EYE_W + TEXT_GAP, x = X - (eye ? EYE_W + TEXT_GAP : 0), dx = x - 120, dy = y - 120;
      unsigned char rgb[3] = {40, 40, 40};
      if (x >= 0 && x < EYE_W && y < EYE_H && dx * dx + dy * dy < 120 * 120) {
        uint16_t v = text_pixel(&t, eye, x, y);
        v = (uint16_t)((v << 8) | (v >> 8));
        rgb[0] = (v >> 11) << 3, rgb[1] = ((v >> 5) & 63) << 2, rgb[2] = (v & 31) << 3;
      }
      fwrite(rgb, 1, 3, stdout);
    }
  }
  return 0;
}
