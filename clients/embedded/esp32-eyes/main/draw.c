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
  int icon_dx, icon_dy, icon_scale;
  uint16_t faded[16];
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
  p->icon = e->icon, p->icon_palette = e->icon_palette;
  p->icon_dx = e->icon_dx, p->icon_dy = e->icon_dy, p->icon_scale = e->icon_scale > 0 ? e->icon_scale : 32;
  int fade = e->icon_fade > 0 ? e->icon_fade : 256;
  for (int i = 0; p->icon && i < 16; i++) {  // the palette at this brightness
    uint16_t v = (uint16_t)((e->icon_palette[i] << 8) | (e->icon_palette[i] >> 8));
    p->faded[i] = eye_rgb(((v >> 11) << 3) * fade >> 8, (((v >> 5) & 63) << 2) * fade >> 8, ((v & 31) << 3) * fade >> 8);
  }
  p->overlay = e->overlay, p->overlay_ctx = e->overlay_ctx, p->eye = e->eye;
}

// One pixel of the upright picture
static uint16_t pixel(const prep_t *p, int x, int y) {
  const int ir = p->ir;
  if (p->overlay) return p->overlay(p->overlay_ctx, p->eye, x, y);
  if (p->icon) {  // 120 x 120, two pixels a byte (left in the high nibble), scale/16 screen pixels each, moved
    int ix = 60 + (x - EYE_W / 2 - p->icon_dx) * 16 / p->icon_scale, iy = 60 + (y - EYE_H / 2 - p->icon_dy) * 16 / p->icon_scale;
    if (x - EYE_W / 2 - p->icon_dx < 0) ix--;  // division rounds towards zero; keep the left half from doubling
    if (y - EYE_H / 2 - p->icon_dy < 0) iy--;
    if (ix < 0 || ix >= 120 || iy < 0 || iy >= 120) return 0;
    int i = iy * 120 + ix;
    return p->faded[i & 1 ? p->icon[i >> 1] & 15 : p->icon[i >> 1] >> 4];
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

void eye_draw_rows(const eye_look_t *e, eye_mount_t mount, int y0, int rows, uint16_t *out) {
  prep_t pr;
  prepare(e, &pr);
  for (int yp = y0; yp < y0 + rows; yp++) {
    uint16_t *p = out + (yp - y0) * EYE_W;
    for (int xp = 0; xp < EYE_W; xp++) {
      int x, y;
      upright(mount, xp, yp, &x, &y);
      p[xp] = pixel(&pr, x, y);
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
      out[(yp - ty) * w + (xp - x0)] = pixel(&pr, x, y);
    }
  rect[0] = x0, rect[1] = ty, rect[2] = x0 + w, rect[3] = ty + h;
}
