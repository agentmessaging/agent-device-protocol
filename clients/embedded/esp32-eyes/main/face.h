// The screens the eyes are drawn on: one file per board (face_gc9a01.c, face_axs15231b.c), chosen in menuconfig
#pragma once
#include "draw.h"
#include "sdkconfig.h"

// Which of the two looks is the eye on the left of a person facing it
#if CONFIG_EYES_BOARD_WAVESHARE_349
#define FACE_LEFT 0
#else
#define FACE_LEFT 1  // the toy, seen 2026-12-04: the ticker started mid-face
#endif

extern volatile int face_lost;  // transfers whose "done" never came

void face_init(void);
void face_refresh(void);  // called every 5 s between frames
void face_fill(uint16_t color);
void face_draw(const eye_look_t e[2]);  // one frame, both eyes
