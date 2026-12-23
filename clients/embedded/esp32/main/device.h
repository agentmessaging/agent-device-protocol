// What a device's own hardware does: each device has its own device.c (this folder's is the XIAO ESP32-S3 Sense toy;
// clients/embedded/waveshare-lcd-349 has another). The shared code never asks which device it runs on.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

// Sound: 16 kHz microphone frames of 480 samples, stereo 16-bit to the speaker
esp_err_t device_sound_init(bool microphone, bool speaker);
esp_err_t device_mic_start(void);
void device_mic_stop(void);
esp_err_t device_mic_read(int16_t *frame);           // ESP_OK: a whole frame
uint32_t device_speaker_rate(uint32_t rate);         // the rate it will really play sound of this rate at
int device_speaker_start(uint32_t rate);             // 0 when it plays
void device_speaker_write(const int16_t *stereo, int values);
void device_speaker_stop(void);                      // after what was written has gone out

// The capture sign: 0 off .. 255 full
void device_sign_init(void);
void device_sign(int level);
void device_sign_wait(void);  // returns once a full sign can be seen

// The link to the eyes (board_eyes.c): their lines and pictures, in order
bool device_eyes_start(void);
void device_eyes_write(const void *bytes, int len);
