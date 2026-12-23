// The hardware check at start (ADP_DOCTOR): the microphones' level, and a quiet 1 kHz tone the microphones must hear, so
// speaker, amplifier and microphones are proved without a person. Under the capture sign; nothing leaves the board.
#include <math.h>
#include <stdlib.h>

#include "device.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/task.h"

#define RATE 16000
#define FRAME 480
#define TONE_HZ 1000

void adp_sign_init(void);  // board_sign.c
void adp_sign_hold(void);
void adp_sign_release(int linger_ms);

static const char *TAG = "check";
static volatile bool tone_on;

static void tone(void *arg) {
  static int16_t buf[2 * FRAME];  // 30 whole periods: every pass starts at zero
  for (int i = 0; i < 2 * FRAME; i++) buf[i] = (int16_t)(1500 * sin(2 * M_PI * TONE_HZ * (i / 2) / RATE));
  while (tone_on) device_speaker_write(buf, 2 * FRAME);
  vTaskDelete(NULL);
}

// One second: the level in dBFS, and the power at the tone's frequency (Goertzel)
static bool measure(double *dbfs, double *power) {
  static int16_t s[FRAME];
  double k = 2 * cos(2 * M_PI * TONE_HZ / RATE), a = 0, b = 0, sum = 0;
  const int n = RATE / FRAME * FRAME;
  for (int at = 0; at < n; at += FRAME) {
    if (device_mic_read(s)) return false;
    for (int i = 0; i < FRAME; i++) {
      double c = s[i] + k * a - b;
      b = a, a = c, sum += (double)s[i] * s[i];
    }
  }
  *dbfs = 20 * log10(sqrt(sum / n) / 32768 + 1e-9);
  *power = (a * a + b * b - k * a * b) / n;
  return true;
}

void adp_board_doctor(EventGroupHandle_t wifi, const char *url) {
  (void)wifi, (void)url;
  adp_sign_init();
  ESP_LOGI(TAG, "free: %u KB internal, %u KB PSRAM", (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) >> 10),
           (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) >> 10));
  if (device_sound_init(true, true)) {
    ESP_LOGE(TAG, "sound FAIL: the codecs did not start");
    return;
  }
  adp_sign_hold();
  double room, before, loud, during;
  int16_t skip[FRAME];
  for (int i = 0; i < 20; i++) device_mic_read(skip);  // the codec settles
  bool ok = measure(&room, &before);
  tone_on = true;
  xTaskCreate(tone, "tone", 3072, NULL, 5, NULL);
  for (int i = 0; i < 12; i++) device_mic_read(skip);
  ok = ok && measure(&loud, &during);
  tone_on = false;
  adp_sign_release(0);
  double gain = ok ? 10 * log10((during + 1) / (before + 1)) : 0;
  if (!ok)
    ESP_LOGE(TAG, "microphones FAIL: no samples");
  else
    ESP_LOGI(TAG, "microphones %s: room %.1f dBFS; speaker %s: the tone is %.1f dB above the room", room > -90 ? "PASS" : "FAIL", room,
             gain > 20 ? "PASS" : "FAIL", gain);
}
