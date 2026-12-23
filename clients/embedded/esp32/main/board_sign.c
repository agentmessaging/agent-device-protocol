// The capture sign (a light, or a mark on a screen: device.c), shared by the camera and
// the microphone (protocol/capabilities.md, visible capture). Each capture holds the sign while it runs and
// may keep it lit for a while after it ends; the LED is off only when no capture holds it and every linger
// has passed.
#include <stdbool.h>

#include "device.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"

#define FULL 255
#define DIM 12  // S004 listening sign: clearly different from the full recording sign

static portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
static int holders;
static int64_t until;  // microseconds
static bool listening, setup, blink;
static esp_timer_handle_t timer;

static void apply(void) {
  int64_t now = esp_timer_get_time();
  portENTER_CRITICAL(&lock);
  int duty = holders > 0 || now < until ? FULL : setup ? (blink ? FULL / 4 : 0) : listening ? DIM : 0;
  int64_t left = holders > 0 ? 0 : until - now;
  portEXIT_CRITICAL(&lock);
  device_sign(duty);
  if (left > 0) {
    esp_timer_stop(timer);
    esp_timer_start_once(timer, left);
  }
}

static void expired(void *arg) { apply(); }

void adp_sign_init(void) {
  static bool done;
  if (done) return;
  done = true;
  device_sign_init();
  esp_timer_create_args_t a = {.callback = expired, .name = "capture-sign"};
  esp_timer_create(&a, &timer);
}

// Lit before it returns, so a capture that starts after this call is always under the sign
void adp_sign_hold(void) {
  portENTER_CRITICAL(&lock);
  holders++;
  portEXIT_CRITICAL(&lock);
  apply();
  device_sign_wait();
}

void adp_sign_release(int linger_ms) {
  int64_t end = esp_timer_get_time() + (int64_t)linger_ms * 1000;
  portENTER_CRITICAL(&lock);
  if (holders > 0) holders--;
  if (end > until) until = end;
  portEXIT_CRITICAL(&lock);
  apply();
}

// S005 setup mode: a slow blink, unlike the steady dim (listening) and steady bright (recording) signs
static esp_timer_handle_t blinker;
static void toggle(void *arg) {
  blink = !blink;
  apply();
}
#include "board_eyes.h"
void adp_sign_setup(bool on) {
  adp_eyes_setup(on);
  if (!blinker) {
    esp_timer_create_args_t a = {.callback = toggle, .name = "setup-sign"};
    esp_timer_create(&a, &blinker);
  }
  setup = on;
  esp_timer_stop(blinker);
  if (on) esp_timer_start_periodic(blinker, 700 * 1000);
  apply();
}

void adp_sign_listening(bool on) {
  portENTER_CRITICAL(&lock);
  listening = on;
  portEXIT_CRITICAL(&lock);
  apply();
}
