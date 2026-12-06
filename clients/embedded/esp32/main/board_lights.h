// Status lights of the toy's own, on wires, placed anywhere (2026-12-05): a recording LED (the microphone records for
// the agent), a camera LED (the camera captures) and a status light that always
// glows with the agent's status: a WS2812 ring (ADP_LIGHT_RING, colour by status) or one plain LED (by how it glows).
// Without ADP_LIGHTS every call is a no-op. The capture sign on the board's own LED (board_sign.c) stays as it is.
#pragma once
#include <stdbool.h>
#include "sdkconfig.h"

#if CONFIG_ADP_LIGHTS
void adp_lights_init(void);
void adp_lights_camera(bool on);     // the camera runs; off 3 s after it stops, as the capture sign
void adp_lights_recording(bool on);  // the microphone records for the agent
void adp_lights_activity(const char *state, void *user);  // adp_t.on_activity: the status light
#else
static inline void adp_lights_init(void) {}
static inline void adp_lights_camera(bool on) { (void)on; }
static inline void adp_lights_recording(bool on) { (void)on; }
#endif
