// The screens the eyes are drawn on and the link their lines come by: each device supplies both (here face_gc9a01.c and
// link_uart.c; clients/embedded/waveshare-lcd-349 has its own)
#pragma once
#include "draw.h"
#include "esp_err.h"
#include "sdkconfig.h"

extern const int face_left;  // which of the two looks is the eye on the left of a person facing it
extern volatile int face_lost;  // transfers whose "done" never came

void face_init(void);
void face_refresh(void);  // called every 5 s between frames
void face_fill(uint16_t color);
void face_draw(const eye_look_t e[2]);  // one frame, both eyes

extern const bool link_is_wire;  // a wire can fail, so the eyes sleep when it is quiet
esp_err_t link_start(void);
int link_read(void *to, int bytes, int ms);

void eyes_run(void *unused);  // the eyes themselves, after face_init; never returns
