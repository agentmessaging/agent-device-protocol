#include "motion.h"

#include <string.h>

enum { FLOAT = ANIM_FLOAT, BEAT = ANIM_PULSE, BOUNCE = ANIM_BOUNCE, TWINKLE = ANIM_FADE, SHAKE = ANIM_SHAKE, RISE = ANIM_RISE };

const char *const animation_names[ANIMATIONS] = {"none", "pulse", "bounce", "fade", "shake", "float", "rise"};

int animation_index(const char *name) {
  for (int i = 0; i < ANIMATIONS; i++)
    if (!strcmp(animation_names[i], name)) return i;
  return -1;
}

// Emoji (UTF-8) by motion; any other floats gently
static const struct {
  int kind;
  const char *emoji;
} KINDS[] = {
    {BEAT, "\xe2\x9d\xa4\xef\xb8\x8f"},  // ❤️
    {BEAT, "\xf0\x9f\x92\xaa"},          // 💪
    {BOUNCE, "\xf0\x9f\x8e\x81"},        // 🎁
    {BOUNCE, "\xf0\x9f\x8e\x89"},        // 🎉
    {BOUNCE, "\xf0\x9f\xa5\xb3"},        // 🥳
    {BOUNCE, "\xf0\x9f\x91\x8d"},        // 👍
    {BOUNCE, "\xf0\x9f\x91\x8f"},        // 👏
    {BOUNCE, "\xe2\x9d\x93"},            // ❓
    {BOUNCE, "\xe2\x9d\x97"},            // ❗
    {BOUNCE, "\xe2\x9a\xbd"},            // ⚽
    {BOUNCE, "\xf0\x9f\x8f\x86"},        // 🏆
    {BOUNCE, "\xf0\x9f\x8e\x82"},        // 🎂
    {BOUNCE, "\xf0\x9f\x92\xaf"},        // 💯
    {BOUNCE, "\xf0\x9f\x90\xb6"},        // 🐶
    {TWINKLE, "\xe2\xad\x90"},           // ⭐
    {TWINKLE, "\xe2\x9c\xa8"},           // ✨
    {TWINKLE, "\xf0\x9f\x92\xa1"},       // 💡
    {TWINKLE, "\xf0\x9f\x8c\x99"},       // 🌙
    {TWINKLE, "\xe2\x9c\x85"},           // ✅
    {SHAKE, "\xf0\x9f\x94\xa5"},         // 🔥
    {SHAKE, "\xe2\x9a\xa1"},             // ⚡
    {SHAKE, "\xf0\x9f\x98\x82"},         // 😂
    {SHAKE, "\xf0\x9f\xa4\xaf"},         // 🤯
    {SHAKE, "\xf0\x9f\x98\xb1"},         // 😱
    {SHAKE, "\xf0\x9f\x91\x8b"},         // 👋
    {SHAKE, "\xf0\x9f\x98\xad"},         // 😭
    {RISE, "\xf0\x9f\x9a\x80"},          // 🚀
    {RISE, "\xe2\x9c\x88\xef\xb8\x8f"},  // ✈️
    {RISE, "\xf0\x9f\x92\xa4"},          // 💤
};

// 0..1000..0 over one period
static int tri(int ms, int period) {
  int p = ms % period * 2000 / period;
  return p < 1000 ? p : 2000 - p;
}

int icon_animation(const char *emoji) {
  for (unsigned i = 0; i < sizeof KINDS / sizeof *KINDS; i++)
    if (!strcmp(KINDS[i].emoji, emoji)) return KINDS[i].kind;
  return FLOAT;
}

void animation_at(int kind, int ms, motion_t *m) {
  *m = (motion_t){0, 0, 32, 256};
  switch (kind) {
    case ANIM_NONE: return;
    case BEAT: {  // two quick beats a second, and a slow fade in and out
      int p = ms % 1000;
      m->scale = p < 150 || (p >= 280 && p < 430) ? 37 : 32;
      m->fade = 150 + tri(ms, 2400) * 106 / 1000;
      break;
    }
    case BOUNCE: {  // jumps up and lands, squashing a little on the ground
      int p = ms % 800;
      m->dy = -(p * (800 - p)) * 36 / (400 * 400);
      if (p < 60 || p > 740) m->scale = 30;
      break;
    }
    case TWINKLE: m->fade = 70 + tri(ms, 1200) * 186 / 1000; break;
    case SHAKE: m->dx = (ms / 200) % 2 ? 7 : -7; break;
    case RISE: m->dy = 20 - tri(ms, 3000) * 40 / 1000; m->dx = -m->dy / 3; break;
    default: m->dy = tri(ms, 2400) * 14 / 1000 - 7;  // float
  }
  if (ms < 250) m->scale = m->scale * (8 + ms * 8 / 250) / 16;  // pop in from half size
}
