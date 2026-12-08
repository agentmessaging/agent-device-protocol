// S009 animation: how what the eyes show moves. The names are the protocol's; a heart's own motion is pulse, a
// gift's bounce. Pure arithmetic, tested on a computer.
#pragma once
#include <stdint.h>

enum { ANIM_NONE, ANIM_PULSE, ANIM_BOUNCE, ANIM_FADE, ANIM_SHAKE, ANIM_FLOAT, ANIM_RISE, ANIMATIONS };
extern const char *const animation_names[ANIMATIONS];

typedef struct {
  int dx, dy;  // pixels from the centre, upright
  int scale;   // 32 is the normal size; 37 is 37/32 as big
  int fade;    // brightness, 0..256
} motion_t;

int animation_index(const char *name);  // -1 when unknown
int icon_animation(const char *emoji);   // the motion that suits an emoji, when the controller names none
// ms: how long it has been shown. Anything that moves pops in over its first 250 ms.
void animation_at(int kind, int ms, motion_t *m);
