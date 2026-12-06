// Status lights (board_lights.h). The two LEDs use LEDC timer 2, channels 2-3 (the camera's clock uses timer 0, the
// capture sign timer 1), each from its pin through a 220-330 Ohm resistor to ground. The ring is WS2812 on RMT.
#include "board_lights.h"

#include <math.h>
#include <string.h>

#include "driver/ledc.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#if CONFIG_ADP_LIGHT_RING
#include "led_strip.h"
#endif

#define CAMERA LEDC_CHANNEL_2
#define RECORDING LEDC_CHANNEL_3
#define STATUS LEDC_CHANNEL_4  // the plain status LED, when there is no ring
#define RING_LEDS 7
#define LINGER_US 3000000  // the camera light stays 3 s after the camera stops
#define STALE_US 15000000  // no activity for 15 s: the controller is gone (v1 activity)
// Brightest a ring channel goes: 7 LEDs at full white draw about 420 mA from the shared 5 V
#define RING_MAX 48

typedef struct {
  uint8_t r, g, b;
  float low, period_s;  // breath from low to full; period 0 is steady at full
} look_t;

// Ring: working amber breathing; waiting (needs you) magenta, a faster pulse; idle (ready) soft steady green;
// unknown, or no word from the controller, dim blue, slow. A plain LED shows the same by how it glows only.
#if CONFIG_ADP_LIGHT_RING
static const look_t WORKING = {255, 120, 0, 0.15f, 2.4f}, WAITING = {255, 0, 160, 0.10f, 1.0f},
                    IDLE = {0, 255, 60, 0.35f, 0}, GONE = {0, 40, 255, 0.0f, 4.0f};
static led_strip_handle_t ring;
#else
static const look_t WORKING = {255, 255, 255, 0.2f, 2.4f}, WAITING = {255, 255, 255, 0.0f, 0.6f},
                    IDLE = {255, 255, 255, 0.45f, 0}, GONE = {255, 255, 255, 0.0f, 0};
#endif
static volatile bool camera;
static volatile int64_t camera_until, activity_at;
static const look_t *volatile look = &GONE;
static volatile int64_t test_until;  // a debug-console test holds the LEDs as set

static void set(ledc_channel_t ch, int duty) {
  ledc_set_duty(LEDC_LOW_SPEED_MODE, ch, duty);
  ledc_update_duty(LEDC_LOW_SPEED_MODE, ch);
}

// Every 40 ms: the camera linger, and the ring's breath
static void step(void *arg) {
  (void)arg;
  int64_t now = esp_timer_get_time();
  if (now < test_until) return;
  set(CAMERA, camera || now < camera_until ? 255 : 0);
  const look_t *l = activity_at && now - activity_at < STALE_US ? look : &GONE;
  float k = 1.0f;
  if (l->period_s > 0) {
    int64_t p = (int64_t)(l->period_s * 1e6f);
    k = l->low + (1.0f - l->low) * (0.5f - 0.5f * cosf(2.0f * (float)M_PI * (float)(now % p) / (float)p));
  } else {
    k = l->low;
  }
#if CONFIG_ADP_LIGHT_RING
  float s = k * RING_MAX / 255.0f;
  for (int i = 0; i < RING_LEDS; i++) led_strip_set_pixel(ring, i, (uint32_t)(l->r * s), (uint32_t)(l->g * s), (uint32_t)(l->b * s));
  led_strip_refresh(ring);
#else
  if (l == &GONE) k = now % 4000000 < 300000 ? 0.6f : 0.0f;  // no word: a short blink every 4 s
  set(STATUS, (int)(255 * k * k));  // squared: the eye sees brightness on a curve
#endif
}

static void channel(ledc_channel_t ch, int gpio) {
  ledc_channel_config_t c = {.gpio_num = gpio, .speed_mode = LEDC_LOW_SPEED_MODE, .channel = ch,
                             .timer_sel = LEDC_TIMER_2, .duty = 0};
  esp_err_t e = ledc_channel_config(&c);
  if (e) ESP_LOGW("lights", "LED on GPIO%d did not start: %s", gpio, esp_err_to_name(e));
}

void adp_lights_init(void) {
  ledc_timer_config_t t = {.speed_mode = LEDC_LOW_SPEED_MODE, .duty_resolution = LEDC_TIMER_8_BIT,
                           .timer_num = LEDC_TIMER_2, .freq_hz = 5000, .clk_cfg = LEDC_USE_APB_CLK};
  // APB, as the camera's clock timer: on the S3 every LEDC timer must share one clock source, or this one fails
  esp_err_t e = ledc_timer_config(&t);
  if (e) ESP_LOGW("lights", "LED timer did not start: %s", esp_err_to_name(e));
  channel(CAMERA, CONFIG_ADP_LIGHT_CAMERA_GPIO);
  channel(RECORDING, CONFIG_ADP_LIGHT_RECORDING_GPIO);
#if CONFIG_ADP_LIGHT_RING
  led_strip_config_t sc = {.strip_gpio_num = CONFIG_ADP_LIGHT_RING_GPIO, .max_leds = RING_LEDS,
                           .led_model = LED_MODEL_WS2812, .color_component_format = LED_STRIP_COLOR_COMPONENT_FMT_GRB};
  led_strip_rmt_config_t rc = {.clk_src = RMT_CLK_SRC_DEFAULT, .resolution_hz = 10 * 1000 * 1000};
  if (led_strip_new_rmt_device(&sc, &rc, &ring) != ESP_OK) return;  // no ring: the two LEDs still work
#else
  channel(STATUS, CONFIG_ADP_LIGHT_RING_GPIO);
#endif
  // Power-on check: each LED full for one second (camera, recording, status), so the wiring shows at every start
  int pins[] = {CAMERA, RECORDING};
  for (int i = 0; i < 2; i++) { set(pins[i], 255); vTaskDelay(pdMS_TO_TICKS(1000)); set(pins[i], 0); }
#if !CONFIG_ADP_LIGHT_RING
  set(STATUS, 255); vTaskDelay(pdMS_TO_TICKS(1000)); set(STATUS, 0);
#endif
  esp_timer_create_args_t a = {.callback = step, .name = "status-lights"};
  esp_timer_handle_t tick;
  esp_timer_create(&a, &tick);
  esp_timer_start_periodic(tick, 40000);
}

void adp_lights_camera(bool on) {
  if (!on) camera_until = esp_timer_get_time() + LINGER_US;
  camera = on;
  if (on) set(CAMERA, 255);  // lit before the sensor starts
}

// Debug console "led NAME 0-255": hold one LED at that brightness for 10 s (NAME camera, recording or status)
bool adp_lights_test(const char *name, int duty) {
  ledc_channel_t ch = !strcmp(name, "camera") ? CAMERA : !strcmp(name, "recording") ? RECORDING : STATUS;
  if (strcmp(name, "camera") && strcmp(name, "recording") && strcmp(name, "status")) return false;
  test_until = esp_timer_get_time() + 10000000;
  set(ch, duty < 0 ? 0 : duty > 255 ? 255 : duty);
  return true;
}

void adp_lights_recording(bool on) { set(RECORDING, on ? 255 : 0); }

void adp_lights_activity(const char *state, void *user) {
  (void)user;
  look = !strcmp(state, "working") ? &WORKING : !strcmp(state, "waiting") ? &WAITING : !strcmp(state, "idle") ? &IDLE : &GONE;
  activity_at = esp_timer_get_time();
}
