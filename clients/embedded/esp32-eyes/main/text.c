#include "text.h"

#include <stdbool.h>
#include <string.h>

#include "draw.h"
#include "font.h"

static const char *const STYLES[] = {"fit", "ticker", "number"};
enum { WIDE = 190, SPEED = 150, FIT_MIN_SCALE = 7, FIT_ROOM = 40 };  // usable width across a round eye; ticker pixels a second

int text_style(const char *name) {
  for (int i = 0; i < 3; i++)
    if (!strcmp(STYLES[i], name)) return i;
  return -1;
}

static int glyph_of(unsigned cp) { return cp >= 32 && cp < 127 ? cp - 32 : cp >= 160 && cp < 256 ? 95 + cp - 160 : '?' - 32; }
static int number_w(const text_t *t, uint8_t c) { return c == '.' || c == ',' || c == ':' ? t->thick * 2 : c == ' ' ? t->cell / 4 : t->cell / 2 + t->thick; }
static int char_w(const text_t *t, int i) { return t->style == TEXT_NUMBER ? number_w(t, t->glyph[i]) : FONT_GLYPHS[t->glyph[i]].width * t->scale / 4; }

// The width a line of capitals h rows tall has on a round eye of radius 120, centred, less a margin
static int chord(int h) {
  int r2 = 120 * 120 - h * h / 4, w = 0;
  while ((w + 1) * (w + 1) <= r2) w++;
  return 2 * w - 24;
}
// Top row for a line whose capitals are centred on row c
static int cap_top(const text_t *t, int c) { return c - (FONT_CAP_TOP + FONT_CAP_BOTTOM) * t->scale / 8; }

static int run_w(const text_t *t, int first, int count) {
  int w = 0;
  for (int i = first; i < first + count; i++) w += char_w(t, i);
  return w;
}

static void ramp(text_t *t, int r, int g, int b) {
  for (int i = 0; i < 16; i++) t->ink[i] = eye_rgb(r * i / 15, g * i / 15, b * i / 15);
}

void text_set(text_t *t, int style, const char *utf8, int64_t now) {
  memset(t, 0, sizeof *t);
  t->style = style, t->start = now;
  for (const unsigned char *p = (const unsigned char *)utf8; *p && t->n < TEXT_MAX;) {
    unsigned cp = *p++;
    if (cp >= 0xc0) {  // a multi-byte character: decode, keep it only if it is Latin-1
      int more = cp >= 0xf0 ? 3 : cp >= 0xe0 ? 2 : 1;
      cp &= 0x3f >> more;
      for (; more && (*p & 0xc0) == 0x80; more--) cp = cp << 6 | (*p++ & 0x3f);
    } else if (cp >= 0x80) {
      cp = '?';
    }
    if (cp == '\n' || cp == '\t') cp = ' ';
    t->glyph[t->n++] = style == TEXT_NUMBER ? (uint8_t)cp : (uint8_t)glyph_of(cp);
  }
  if (style == TEXT_NUMBER) {  // the largest digits that fit, at most 150 px tall
    ramp(t, 0, 200, 255);  // the eyes' own blue: one colour for the toy
    t->dim = eye_rgb(0, 34, 26);  // the unlit segments, as on a real display
    for (t->cell = 150; t->cell > 30; t->cell -= 6) {
      t->thick = t->cell / 8;
      if (run_w(t, 0, t->n) <= WIDE - 10) break;
    }
    t->lines = 1, t->count[0] = t->n, t->width[0] = run_w(t, 0, t->n), t->top[0] = 120 - t->cell / 2;
    return;
  }
  // fit: one line, large (3.5x down to 2x), for a short word such as "WHAT!!"; longer text runs as a ticker, so a
  // person can read it. A label (the board's own still notices) may shrink to 1x and take two lines instead.
  if (style == TEXT_FIT || style == TEXT_LABEL) {
    bool label = style == TEXT_LABEL;
    t->style = TEXT_FIT;
    ramp(t, 255, 255, 255);
    int caps = FONT_CAP_BOTTOM - FONT_CAP_TOP;
    // Up to 3x; the height checked against the circle is the capitals plus room above and below, so tall marks
    // such as "!" at either end are not cut by the round edge (seen 2026-12-04 on "WHAT!!")
    for (t->scale = 12; t->scale >= (label ? 4 : FIT_MIN_SCALE); t->scale--)
      if (run_w(t, 0, t->n) <= chord(caps * t->scale / 4 + FIT_ROOM)) {
        t->lines = 1, t->count[0] = t->n, t->width[0] = run_w(t, 0, t->n), t->top[0] = cap_top(t, 120);
        return;
      }
    int best = -1, best_w = 1 << 30;
    for (t->scale = 8; label && t->scale >= 4 && best < 0; t->scale--)
      for (int i = 0; i < t->n; i++)
        if (t->glyph[i] == 0) {  // a space
          int a = run_w(t, 0, i), b = run_w(t, i + 1, t->n - i - 1), w = a > b ? a : b;
          if (w <= chord(caps * t->scale / 2 + 40) && w < best_w) best = i, best_w = w;
        }
    if (best >= 0) {
      t->scale++;  // the loop stepped once past the size that fitted
      int gap = caps * t->scale / 4 + 12;  // capitals' height plus a little, between the two lines' centres
      t->lines = 2;
      t->count[0] = best, t->first[1] = best + 1, t->count[1] = t->n - best - 1;
      for (int l = 0; l < 2; l++) t->width[l] = run_w(t, t->first[l], t->count[l]), t->top[l] = cap_top(t, 120 + (l ? gap : -gap) / 2);
      return;
    }
    t->style = TEXT_TICKER;  // too long: it runs instead
  }
  ramp(t, 0, 200, 255);
  t->scale = 9, t->lines = 1, t->count[0] = t->n, t->width[0] = run_w(t, 0, t->n), t->top[0] = cap_top(t, 120);
}

// Fills at[eye][line] for upright columns 0..239, where the line's left edge is at column x0 of the eye
static void columns(text_t *t, int eye, int l, int x0) {
  int i = t->first[l], end = t->first[l] + t->count[l], left = x0;  // glyph i spans [left, left + char_w)
  for (int x = 0; x < 240; x++) {
    while (i < end && x >= left + char_w(t, i)) left += char_w(t, i++);
    bool in = i < end && x >= left;
    t->at[eye][l][x] = in ? i : -1;
    t->gx[eye][l][x] = in ? (uint8_t)(t->style == TEXT_NUMBER ? x - left : (x - left) * 4 / t->scale) : 0;
  }
}

// The ticker: copies of the text one after another, TEXT_GAP apart, moving left across both eyes as one row
// (the left eye, the gap between the eyes, the right eye). The first copy enters at the right edge of the right eye.
static void ticker_columns(text_t *t, int eye, int64_t moved) {
  int span = 240 * 2 + TEXT_GAP, period = t->width[0] + TEXT_GAP * 2, base = span - (int)moved;
  for (int x = 0; x < 240; x++) {
    int d = x + (eye ? 240 + TEXT_GAP : 0) - base;  // from the first copy's left edge
    int i = -1, gx = 0;
    if (d >= 0 && d % period < t->width[0]) {
      int left = 0, local = d % period;
      for (i = 0; i < t->n && local >= left + char_w(t, i); i++) left += char_w(t, i);
      gx = (local - left) * 4 / t->scale;
    }
    t->at[eye][0][x] = i < t->n ? i : -1;
    t->gx[eye][0][x] = (uint8_t)gx;
  }
}

int text_read_ms(const text_t *t, int ms) {
  if (ms == 0 || t->style != TEXT_TICKER) return ms;
  // A running line stays until its last letter has crossed both eyes once, and a moment more
  int pass = (240 * 2 + TEXT_GAP + t->width[0]) * 1000 / SPEED + 500;
  return ms > pass ? ms : pass;
}

void text_frame(text_t *t, int64_t now) {
  if (t->style == TEXT_TICKER) {
    int64_t moved = (now - t->start) * SPEED / 1000000;
    ticker_columns(t, 0, moved);
    ticker_columns(t, 1, moved);
    return;
  }
  for (int l = 0; l < t->lines; l++) {
    columns(t, 0, l, (240 - t->width[l]) / 2);
    memcpy(t->at[1][l], t->at[0][l], sizeof t->at[0][l]);
    memcpy(t->gx[1][l], t->gx[0][l], sizeof t->gx[0][l]);
  }
}

// Seven segments, a..g, for one digit cell of w x h with segments k thick: 0 off, 1 unlit, 2 lit
static int segment(uint8_t c, int x, int y, int w, int h, int k) {
  static const uint8_t DIGITS[10] = {0x3f, 0x06, 0x5b, 0x4f, 0x66, 0x6d, 0x7d, 0x07, 0x7f, 0x6f};
  int mask = c >= '0' && c <= '9' ? DIGITS[c - '0'] : c == '-' ? 0x40 : 0, m = h / 2, g = 2;  // g: the gap between segments
  int hit = 0;
  if (y < k && x >= k + g && x < w - k - g) hit = 0x01;                                 // a
  else if (x >= w - k && y >= k + g && y < m - g) hit = 0x02;                             // b
  else if (x >= w - k && y >= m + g && y < h - k - g) hit = 0x04;                         // c
  else if (y >= h - k && x >= k + g && x < w - k - g) hit = 0x08;                         // d
  else if (x < k && y >= m + g && y < h - k - g) hit = 0x10;                              // e
  else if (x < k && y >= k + g && y < m - g) hit = 0x20;                                  // f
  else if (y >= m - k / 2 && y < m + k - k / 2 && x >= k + g && x < w - k - g) hit = 0x40;  // g
  return !hit ? 0 : mask & hit ? 2 : 1;
}

static int number_ink(uint8_t c, int x, int y, int cell, int k) {
  int w = cell / 2;
  if (c == '.' || c == ',') return x < k && y >= cell - k ? 2 : 0;
  if (c == ':') return x < k && ((y >= cell / 3 - k / 2 && y < cell / 3 + k / 2) || (y >= cell * 2 / 3 - k / 2 && y < cell * 2 / 3 + k / 2)) ? 2 : 0;
  if (c == '%') {  // two small squares and a slash
    if ((x < k * 2 && y < k * 2) || (x >= w - k * 2 && x < w && y >= cell - k * 2)) return 2;
    int d = x * cell + y * w - w * cell;  // 0 on the line from (w, 0) to (0, cell)
    return x < w && (d < 0 ? -d : d) <= k * w * 3 / 4 ? 2 : 0;
  }
  return x < w ? segment(c, x, y, w, cell, k) : 0;
}

uint16_t text_pixel(const void *ctx, int eye, int x, int y) {
  const text_t *t = ctx;
  for (int l = 0; l < t->lines; l++) {
    int h = t->style == TEXT_NUMBER ? t->cell : FONT_H * t->scale / 4, dy = y - t->top[l];
    if (dy < 0 || dy >= h) continue;
    int i = t->at[eye][l][x];
    if (i < 0) return 0;
    if (t->style == TEXT_NUMBER) {
      int v = number_ink(t->glyph[i], t->gx[eye][l][x], dy, t->cell, t->thick);
      return v == 2 ? t->ink[15] : v == 1 ? t->dim : 0;
    }
    const font_glyph_t *f = &FONT_GLYPHS[t->glyph[i]];
    int gx = t->gx[eye][l][x], gy = dy * 4 / t->scale;
    if (gx >= f->width) gx = f->width - 1;
    uint8_t b = FONT_DATA[f->offset + gy * ((f->width + 1) / 2) + gx / 2];
    return t->ink[gx & 1 ? b & 15 : b >> 4];
  }
  return 0;
}
