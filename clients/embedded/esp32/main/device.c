// The toy's hardware (device.h): a Seeed XIAO ESP32-S3 Sense with its PDM microphone (clock GPIO42, data GPIO41) on
// I2S0, a MAX98357A amplifier on I2S1, the user LED (GPIO21, on at low level) as the capture sign, and the eyes board
// on a UART at 1 Mbit/s, ADP_EYES_TX only.
#include "device.h"

#include "sdkconfig.h"
#if CONFIG_ADP_MICROPHONE || CONFIG_ADP_SPEAKER
#include "driver/i2s_pdm.h"
#include "driver/i2s_std.h"

#define RATE 16000
#define FRAME 480
static i2s_chan_handle_t mic, spk;

esp_err_t device_sound_init(bool microphone, bool speaker) {
  esp_err_t err = ESP_OK;
  if (speaker) {
    i2s_chan_config_t tc = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_1, I2S_ROLE_MASTER);
    tc.auto_clear = true;
    i2s_std_config_t sc = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(RATE),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_MONO),
        .gpio_cfg = {.mclk = I2S_GPIO_UNUSED, .bclk = CONFIG_ADP_SPEAKER_BCLK, .ws = CONFIG_ADP_SPEAKER_WS,
                     .dout = CONFIG_ADP_SPEAKER_DOUT, .din = I2S_GPIO_UNUSED},
    };
    if ((err = i2s_new_channel(&tc, &spk, NULL)) || (err = i2s_channel_init_std_mode(spk, &sc))) return err;
  }
  if (microphone) {
    i2s_chan_config_t rc = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);  // PDM input is I2S0 only
    i2s_pdm_rx_config_t pc = {
        .clk_cfg = I2S_PDM_RX_CLK_DEFAULT_CONFIG(RATE),
        .slot_cfg = I2S_PDM_RX_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_MONO),
        .gpio_cfg = {.clk = GPIO_NUM_42, .din = GPIO_NUM_41},
    };
    if ((err = i2s_new_channel(&rc, NULL, &mic)) || (err = i2s_channel_init_pdm_rx_mode(mic, &pc))) return err;
  }
  return ESP_OK;
}

esp_err_t device_mic_start(void) { return i2s_channel_enable(mic); }
void device_mic_stop(void) { i2s_channel_disable(mic); }
esp_err_t device_mic_read(int16_t *frame) {
  size_t got;
  esp_err_t err = i2s_channel_read(mic, frame, FRAME * 2, &got, 200);
  return !err && got != FRAME * 2 ? ESP_ERR_TIMEOUT : err;
}

// Stereo frames with each sample on both channels, as Meta's Muse firmware drives a MAX98357A (Waveshare S3 1.9): the
// amplifier's channel strap (SD) then never changes what plays
uint32_t device_speaker_rate(uint32_t rate) { return rate; }
int device_speaker_start(uint32_t rate) {
  i2s_std_clk_config_t clk = I2S_STD_CLK_DEFAULT_CONFIG(rate);
  i2s_std_slot_config_t slot = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO);
  return i2s_channel_reconfig_std_clock(spk, &clk) || i2s_channel_reconfig_std_slot(spk, &slot) || i2s_channel_enable(spk) ? -1 : 0;
}
void device_speaker_write(const int16_t *stereo, int values) {
  size_t w;
  i2s_channel_write(spk, stereo, values * sizeof *stereo, &w, 1000);
}
void device_speaker_stop(void) {
  static const int16_t silence[256];
  size_t w;
  i2s_channel_write(spk, silence, sizeof silence, &w, 100);
  i2s_channel_disable(spk);
}
#endif

// ---- The capture sign: LEDC timer 1, channel 1 (the camera's clock uses timer 0, channel 0)
#include "driver/ledc.h"
#define LED 21
void device_sign_init(void) {
  ledc_timer_config_t t = {.speed_mode = LEDC_LOW_SPEED_MODE, .duty_resolution = LEDC_TIMER_8_BIT,
                           .timer_num = LEDC_TIMER_1, .freq_hz = 5000, .clk_cfg = LEDC_AUTO_CLK};
  ledc_timer_config(&t);
  ledc_channel_config_t c = {.gpio_num = LED, .speed_mode = LEDC_LOW_SPEED_MODE, .channel = LEDC_CHANNEL_1,
                             .timer_sel = LEDC_TIMER_1, .duty = 0, .flags.output_invert = 1};
  ledc_channel_config(&c);
}
void device_sign(int level) {
  // the pin is active low, so the output is inverted in the channel config
  ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_1, level);
  ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_1);
}
void device_sign_wait(void) {}  // the light is on at once

#if CONFIG_ADP_EYES
#include "driver/uart.h"
#if CONFIG_ESP_CONSOLE_UART && CONFIG_ESP_CONSOLE_UART_NUM == 0 && CONFIG_ADP_EYES_TX == 43
#error "ADP_EYES_TX 43 is the console's pin: set the console to USB Serial/JTAG (CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG)"
#endif

#define PORT UART_NUM_1
#define BAUD 1000000  // the eyes board's LINK_BAUD
bool device_eyes_start(void) {
  uart_config_t c = {.baud_rate = BAUD, .data_bits = UART_DATA_8_BITS, .parity = UART_PARITY_DISABLE,
                     .stop_bits = UART_STOP_BITS_1, .flow_ctrl = UART_HW_FLOWCTRL_DISABLE, .source_clk = UART_SCLK_DEFAULT};
  // Small buffers: internal RAM is short, and the camera needs a 16 KB block of it (2026-12-04)
  return !(uart_driver_install(PORT, 256, 256, 0, NULL, 0) || uart_param_config(PORT, &c) ||
           uart_set_pin(PORT, CONFIG_ADP_EYES_TX, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE));
}
void device_eyes_write(const void *bytes, int len) { uart_write_bytes(PORT, bytes, len); }
#endif
