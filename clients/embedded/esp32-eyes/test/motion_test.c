// cc -I main test/motion_test.c main/motion.c -o /tmp/m && /tmp/m
#include <assert.h>
#include <stdio.h>
#include "motion.h"

int main(void) {
  motion_t m;
#define icon_motion(e, ms, m) animation_at(icon_animation(e), ms, m)
  assert(animation_index("bounce") == ANIM_BOUNCE && animation_index("spin") == -1);
  animation_at(ANIM_NONE, 100, &m);  // none: still, full size, not even popping in
  assert(m.dx == 0 && m.dy == 0 && m.scale == 32 && m.fade == 256);
  icon_motion("\xf0\x9f\x8e\x81", 0, &m);  // 🎁 pops in at half size
  assert(m.scale <= 16);
  icon_motion("\xf0\x9f\x8e\x81", 400 + 800, &m);  // and is at the top of its jump halfway through one
  assert(m.dy == -36 && m.scale == 32);
  icon_motion("\xe2\x9d\xa4\xef\xb8\x8f", 1100, &m);  // ❤️ beats: bigger on the beat
  assert(m.scale == 37 && m.fade >= 150 && m.fade <= 256);
  icon_motion("\xe2\x9d\xa4\xef\xb8\x8f", 1200, &m);
  assert(m.scale == 32);
  icon_motion("\xf0\x9f\x8d\x95", 1000, &m);  // 🍕 floats, unscaled
  assert(m.scale == 32 && m.dx == 0 && m.dy >= -7 && m.dy <= 7);
  puts("motion ok");
  return 0;
}
