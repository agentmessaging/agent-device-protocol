#include "expressions.h"

#include <string.h>

const char *const expression_names[EXPRESSIONS] = {"neutral", "happy", "laughing", "excited", "love", "shy", "wink",
                                                   "surprised", "curious", "confused", "skeptical", "sad", "scared",
                                                   "angry", "sleepy", "bored"};

// Per expression: both eyes, or [left, right] where they differ. The eyes are always the same blue: the shape says
// the feeling. Only angry is red (Juan, 2026-12-05: a colour that changes for reasons a person cannot read is confusing)
typedef struct {
  eye_target_t eye[2];
} expression_t;

#define E(o, t, l, i, p, r, g, b, s) {o, t, l, i, p, r, g, b, s, 0, 0, false}
#define EL(o, t, l, i, p, r, g, b, s, x, y) {o, t, l, i, p, r, g, b, s, x, y, true}
static const expression_t TABLE[EXPRESSIONS] = {
    {{E(1, 0, 0, 80, 34, 0, 200, 255, EYE_ROUND), E(1, 0, 0, 80, 34, 0, 200, 255, EYE_ROUND)}},                                 // neutral
    {{E(1, 0, 0.85f, 80, 30, 0, 200, 255, EYE_ROUND), E(1, 0, 0.85f, 80, 30, 0, 200, 255, EYE_ROUND)}},          // happy
    {{E(1, 0, 0, 80, 30, 0, 200, 255, EYE_ARC), E(1, 0, 0, 80, 30, 0, 200, 255, EYE_ARC)}},                      // laughing
    {{E(1, 0, 0.25f, 96, 42, 0, 200, 255, EYE_ROUND), E(1, 0, 0.25f, 96, 42, 0, 200, 255, EYE_ROUND)}},          // excited
    {{E(1, 0, 0.3f, 84, 40, 0, 200, 255, EYE_ROUND), E(1, 0, 0.3f, 84, 40, 0, 200, 255, EYE_ROUND)}},          // love: the ❤️ icon
    {{EL(0.7f, -0.25f, 0.45f, 74, 30, 0, 200, 255, EYE_ROUND, 0.4f, 0.6f),
      EL(0.7f, -0.25f, 0.45f, 74, 30, 0, 200, 255, EYE_ROUND, 0.4f, 0.6f)}},                                    // shy
    {{E(1, 0, 0.45f, 80, 30, 0, 200, 255, EYE_ROUND), E(0.03f, 0, 0, 80, 30, 0, 200, 255, EYE_ROUND)}},          // wink: closed as a line
    {{EL(1, 0, 0, 100, 20, 0, 200, 255, EYE_ROUND, 0, 0), EL(1, 0, 0, 100, 20, 0, 200, 255, EYE_ROUND, 0, 0)}},  // surprised
    {{EL(1, 0, 0, 92, 36, 0, 200, 255, EYE_ROUND, 0.5f, -0.3f),
      EL(1, 0, 0, 92, 36, 0, 200, 255, EYE_ROUND, 0.5f, -0.3f)}},                                        // curious
    {{EL(0.85f, -0.35f, 0, 80, 28, 0, 200, 255, EYE_ROUND, 0.3f, -0.5f),
      EL(0.85f, -0.35f, 0, 80, 28, 0, 200, 255, EYE_ROUND, 0.3f, -0.5f)}},                                        // confused
    {{EL(0.5f, 0.35f, 0.2f, 80, 30, 0, 200, 255, EYE_ROUND, 0.5f, 0), EL(0.5f, 0.35f, 0.2f, 80, 30, 0, 200, 255, EYE_ROUND, 0.5f, 0)}},     // skeptical
    {{EL(0.9f, -0.8f, 0, 80, 36, 0, 200, 255, EYE_ROUND, 0, 0.25f),
      EL(0.9f, -0.8f, 0, 80, 36, 0, 200, 255, EYE_ROUND, 0, 0.25f)}},                                             // sad
    {{EL(1, -0.35f, 0, 96, 14, 0, 200, 255, EYE_ROUND, 0, 0), EL(1, -0.35f, 0, 96, 14, 0, 200, 255, EYE_ROUND, 0, 0)}},  // scared
    {{EL(0.85f, 0.65f, 0.15f, 78, 24, 255, 40, 30, EYE_ROUND, 0, 0.1f),
      EL(0.85f, 0.65f, 0.15f, 78, 24, 255, 40, 30, EYE_ROUND, 0, 0.1f)}},                                          // angry
    {{EL(0.3f, -0.2f, 0, 80, 34, 0, 200, 255, EYE_ROUND, 0, 0.3f),
      EL(0.3f, -0.2f, 0, 80, 34, 0, 200, 255, EYE_ROUND, 0, 0.3f)}},                                             // sleepy
    {{EL(0.5f, 0, 0.1f, 80, 30, 0, 200, 255, EYE_ROUND, 0.6f, 0.3f),
      EL(0.5f, 0, 0.1f, 80, 30, 0, 200, 255, EYE_ROUND, 0.6f, 0.3f)}},                                            // bored
};

int expression_index(const char *name) {
  for (int i = 0; i < EXPRESSIONS; i++)
    if (!strcmp(expression_names[i], name)) return i;
  return -1;
}

static float mix(float a, float b, float k) { return a + (b - a) * k; }

void expression_target(int index, int eye, float k, eye_target_t *out) {
  const eye_target_t *n = &TABLE[0].eye[eye], *x = &TABLE[index < 0 || index >= EXPRESSIONS ? 0 : index].eye[eye];
  k = k < 0 ? 0 : k > 1 ? 1 : k;
  *out = (eye_target_t){mix(n->open, x->open, k), mix(n->tilt, x->tilt, k), mix(n->lower, x->lower, k),
                        mix(n->iris, x->iris, k), mix(n->pupil, x->pupil, k), (int)mix(n->r, x->r, k),
                        (int)mix(n->g, x->g, k), (int)mix(n->b, x->b, k), k >= 0.5f ? x->shape : n->shape,
                        x->look_x * k, x->look_y * k, x->has_look};
}
