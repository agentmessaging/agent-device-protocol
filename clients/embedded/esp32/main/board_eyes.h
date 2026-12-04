// Eyes: the board's state as one line on a UART ("EYES talk\n"), for a second board that draws eyes
// (clients/embedded/esp32-eyes). Without ADP_EYES every call is a no-op.
#pragma once
#include <stdbool.h>
#include "sdkconfig.h"

#if CONFIG_ADP_EYES
void adp_eyes_init(void);
void adp_eyes_connected(bool on);
void adp_eyes_setup(bool on);
void adp_eyes_hearing(bool on, bool spoke);  // spoke: a clip goes to the agent, so the eyes think until it answers
void adp_eyes_talking(bool on);
// S007 display.expression: one "EXPR <name> <intensity 0-100> <durationMs> <look or ->" line; the eyes board draws it
int adp_eyes_express(const char *name, float intensity, int duration_ms, const char *look, void *user);
#else
static inline void adp_eyes_init(void) {}
static inline void adp_eyes_connected(bool on) { (void)on; }
static inline void adp_eyes_setup(bool on) { (void)on; }
static inline void adp_eyes_hearing(bool on, bool spoke) { (void)on; (void)spoke; }
static inline void adp_eyes_talking(bool on) { (void)on; }
#endif
