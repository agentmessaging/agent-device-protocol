#include "draw.h"

uint16_t eye_rgb(int r, int g, int b) {
  uint16_t c = (uint16_t)(((r & 0xf8) << 8) | ((g & 0xfc) << 3) | (b >> 3));
  return (uint16_t)((c << 8) | (c >> 8));  // SPI sends the high byte first
}

// The look, in integers: the C5 has no FPU, so floats are worked out once per call, never per pixel
typedef struct {
  int cx, cy, ir, pr, hl, lid, closed, shape;
  int slant, side;  // upper lid: rows per 1024 of (ir + side * dx); side is +1 or -1
  int lower;        // rows the lower lid rises in the middle
  uint16_t color, white, rim;
  const uint8_t *icon;
  const uint16_t *icon_palette;
  const uint16_t *picture;
  int move_dx, move_dy, move_scale, move_fade;
  uint16_t (*overlay)(const void *ctx, int eye, int x, int y);
  const void *overlay_ctx;
  int eye;
} prep_t;

static void prepare(const eye_look_t *e, prep_t *p) {
  p->cx = EYE_W / 2 + (int)(e->look_x * 40), p->cy = EYE_H / 2 + (int)(e->look_y * 40);
  p->ir = (int)e->iris, p->pr = (int)e->pupil, p->hl = p->ir / 4;
  p->lid = (int)((1.0f - e->open) * (EYE_H / 2));  // each lid covers this many rows from its edge
  p->closed = e->open <= 0.06f, p->shape = e->shape;
  float slant = e->tilt < 0 ? -e->tilt : e->tilt;  // + lowers the inner corner, - the outer one
  p->slant = (int)(slant * 0.8f * 1024), p->side = (e->tilt < 0 ? -1 : 1) * (e->inner < 0 ? -1 : 1);
  p->lower = (int)(e->lower * e->iris * 1.4f);
  p->color = e->color, p->white = eye_rgb(255, 255, 255), p->rim = eye_rgb(20, 20, 30);
  p->icon = e->icon, p->icon_palette = e->icon_palette, p->picture = e->picture;
  p->move_dx = e->move_dx, p->move_dy = e->move_dy, p->move_scale = e->move_scale > 0 ? e->move_scale : 32;
  p->move_fade = e->move_fade > 0 && e->move_fade < 256 ? e->move_fade : 256;
  p->overlay = e->overlay, p->overlay_ctx = e->overlay_ctx, p->eye = e->eye;
}

// One pixel of the upright picture
static uint16_t pixel(const prep_t *p, int x, int y) {
  const int ir = p->ir;
  if (p->overlay) return p->overlay(p->overlay_ctx, p->eye, x, y);
  if (p->picture) return p->picture[y * EYE_W + x];
  if (p->icon) {  // 120 x 120, two pixels a byte (left in the high nibble), drawn twice as big
    int i = (y >> 1) * (EYE_W / 2) + (x >> 1);
    return p->icon_palette[i & 1 ? p->icon[i >> 1] & 15 : p->icon[i >> 1] >> 4];
  }
  if (p->closed) {  // closed (asleep, or mid-blink): one solid line across the whole eye
    int ex = x - EYE_W / 2;
    return (y >= EYE_H / 2 - 4 && y < EYE_H / 2 + 4 && ex * ex < 110 * 110) ? p->color : 0;
  }
  int dx = x - p->cx, dy = y - p->cy, d2 = dx * dx + dy * dy;
  if (p->shape == EYE_ARC) {  // the top of a ring, 16 px thick: a closed, smiling eye
    int ay = y - (p->cy + ir / 2), r2 = dx * dx + ay * ay, ro = ir, ri = ir - 16;
    return ay < -ir / 3 && r2 <= ro * ro && r2 >= ri * ri ? p->color : 0;
  }
  if (d2 > ir * ir) return 0;
  // The upper lid, slanted; the lower lid, raised in a curve that is highest in the middle
  int top = p->lid + (p->slant * (ir + p->side * dx) >> 10);
  int bottom = EYE_H - p->lid - (ir ? p->lower * (ir * ir - dx * dx) / (ir * ir) : 0);
  if (y < top || y >= bottom) return 0;
  int hx = x - (p->cx - ir / 3), hy = y - (p->cy - ir / 3);  // the highlight, up and left of the pupil
  if (hx * hx + hy * hy <= p->hl * p->hl) return p->white;
  if (d2 <= p->pr * p->pr) return 0;
  return d2 >= (ir - 4) * (ir - 4) ? p->rim : p->color;
}

// Panel (xp, yp) -> upright picture (x, y). A turned display also shows the picture mirrored left to right (seen on
// the toy: ✅ was backwards), so the turned mounts mirror x back.
static void upright(eye_mount_t mount, int xp, int yp, int *x, int *y) {
  *x = xp, *y = yp;
  if (mount == EYE_HEADER_RIGHT) *x = yp, *y = xp;
  else if (mount == EYE_HEADER_LEFT) *x = EYE_W - 1 - yp, *y = EYE_H - 1 - xp;
}

// S009: the picture moved by (dx, dy), scaled about its centre and faded
static int unscale(int v, int c, int d, int k) {  // the source coordinate of v, rounding down
  int r = (v - c - d) * 32;
  return c + (r >= 0 ? r / k : -((-r + k - 1) / k));
}

static uint16_t moved(const prep_t *p, int x, int y) {
  int sx = p->move_scale == 32 ? x - p->move_dx : unscale(x, EYE_W / 2, p->move_dx, p->move_scale);
  int sy = p->move_scale == 32 ? y - p->move_dy : unscale(y, EYE_H / 2, p->move_dy, p->move_scale);
  if (sx < 0 || sx >= EYE_W || sy < 0 || sy >= EYE_H) return 0;
  uint16_t c = pixel(p, sx, sy);
  if (p->move_fade == 256 || !c) return c;
  uint16_t v = (uint16_t)((c << 8) | (c >> 8));
  int f = p->move_fade;
  return eye_rgb(((v >> 11) << 3) * f >> 8, (((v >> 5) & 63) << 2) * f >> 8, ((v & 31) << 3) * f >> 8);
}

void eye_draw_rows(const eye_look_t *e, eye_mount_t mount, int y0, int rows, uint16_t *out) {
  prep_t pr;
  prepare(e, &pr);
  for (int yp = y0; yp < y0 + rows; yp++) {
    uint16_t *p = out + (yp - y0) * EYE_W;
    for (int xp = 0; xp < EYE_W; xp++) {
      int x, y;
      upright(mount, xp, yp, &x, &y);
      p[xp] = moved(&pr, x, y);
    }
  }
}

// Upright rows [y0, y0 + rows) of the picture, as the panel rectangle that holds them: a band across the panel when
// the header is up, a band down it when the display is turned. Both eyes then change the same part of the picture
// at the same moment, whichever way each display is mounted.
void eye_draw_band(const eye_look_t *e, eye_mount_t mount, int y0, int rows, uint16_t *out, int rect[4]) {
  prep_t pr;
  prepare(e, &pr);
  int x0 = 0, w = EYE_W, ty = y0, h = rows;  // the panel rectangle
  if (mount == EYE_HEADER_RIGHT) x0 = y0, w = rows, ty = 0, h = EYE_H;  // upright y = xp
  else if (mount == EYE_HEADER_LEFT) x0 = EYE_H - y0 - rows, w = rows, ty = 0, h = EYE_H;  // upright y = H-1-xp
  for (int yp = ty; yp < ty + h; yp++)
    for (int xp = x0; xp < x0 + w; xp++) {
      int x, y;
      upright(mount, xp, yp, &x, &y);
      out[(yp - ty) * w + (xp - x0)] = moved(&pr, x, y);
    }
  rect[0] = x0, rect[1] = ty, rect[2] = x0 + w, rect[3] = ty + h;
}

// Both eyes on one wide screen, w x h upright. An eye's 240 x 240 picture is made to fit: 200 px for a plain eye (its
// empty edges fall outside the screen), the whole height for a picture or an icon. Text runs on from one half to the other.
void eye_draw_wide(const eye_look_t *left, const eye_look_t *right, int w, int h, int apart, int x0, int cols, bool flip, uint16_t *out) {
  prep_t pr[2];
  prepare(left, &pr[0]);
  prepare(right, &pr[1]);
  for (int c = 0; c < cols; c++, out += h) {
    int x = flip ? w - 1 - (x0 + c) : x0 + c, i = x >= w / 2;
    const prep_t *p = &pr[i];
    int size = p->overlay || p->picture || p->icon ? h : 200;
    int centre = w / 2 + (i ? 1 : -1) * (p->overlay ? size / 2 : apart / 2);
    int step = (EYE_W << 16) / size, sx = ((x - centre) * step >> 16) + EYE_W / 2;
    for (int r = 0; r < h; r++) {
      int y = flip ? r : h - 1 - r, sy = ((y - h / 2) * step >> 16) + EYE_H / 2;
      out[r] = sx < 0 || sx >= EYE_W || sy < 0 || sy >= EYE_H ? 0 : moved(p, sx, sy);
    }
  }
}
