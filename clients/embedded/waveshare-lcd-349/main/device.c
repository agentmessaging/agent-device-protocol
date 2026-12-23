// The hardware of the Waveshare ESP32-S3-Touch-LCD-3.49 (device.h): two microphones through an ES7210, the speaker
// through an ES8311, the capture sign as a dot on the screen, and the eyes in this same program. Microphones and speaker
// share one I2S bus: both run all the time at 16 kHz, so neither can change the clock under the other.
// The I2C bus is the face's (face.c), which also switches the speaker's amplifier on, so the face starts first.
#include "device.h"

#include "driver/i2c_master.h"
#include "driver/i2s_std.h"
#include "es7210_adc.h"
#include "es8311_codec.h"
#include "esp_check.h"
#include "esp_codec_dev_defaults.h"
#include "esp_heap_caps.h"
#include "face.h"
#include "face_sign.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/stream_buffer.h"
#include "freertos/task.h"

#define RATE 16000
#define FRAME 480

static const char *TAG = "device";
static i2s_chan_handle_t rx, tx;

static const audio_codec_ctrl_if_t *control(i2c_master_bus_handle_t bus, uint8_t addr) {
  audio_codec_i2c_cfg_t c = {.port = I2C_NUM_0, .addr = addr, .bus_handle = bus};
  return audio_codec_new_i2c_ctrl(&c);
}

esp_err_t device_sound_init(bool microphone, bool speaker) {
  static bool ready;  // the hardware check starts it first
  if (!ready) {
    i2c_master_bus_handle_t bus;
    ESP_RETURN_ON_ERROR(i2c_master_get_bus_handle(I2C_NUM_0, &bus), TAG, "the face did not start the I2C bus");
    i2s_chan_config_t cc = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    cc.auto_clear = true;
    cc.dma_frame_num = FRAME;  // 180 ms: the recorder waits for the capture sign to be on the screen
    i2s_std_config_t sc = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(RATE),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO),
        .gpio_cfg = {.mclk = 7, .bclk = 15, .ws = 46, .dout = 45, .din = 6},
    };
    ESP_RETURN_ON_ERROR(i2s_new_channel(&cc, &tx, &rx), TAG, "I2S");
    ESP_RETURN_ON_ERROR(i2s_channel_init_std_mode(tx, &sc), TAG, "I2S out");
    ESP_RETURN_ON_ERROR(i2s_channel_init_std_mode(rx, &sc), TAG, "I2S in");
    ESP_RETURN_ON_ERROR(i2s_channel_enable(tx), TAG, "I2S out");
    ESP_RETURN_ON_ERROR(i2s_channel_enable(rx), TAG, "I2S in");
    // The codecs need the clock, so they come after it
    es8311_codec_cfg_t out = {.ctrl_if = control(bus, ES8311_CODEC_DEFAULT_ADDR), .codec_mode = ESP_CODEC_DEV_WORK_MODE_DAC,
                              .pa_pin = -1, .use_mclk = true};
    es7210_codec_cfg_t in = {.ctrl_if = control(bus, ES7210_CODEC_DEFAULT_ADDR), .mic_selected = ES7210_SEL_MIC1 | ES7210_SEL_MIC2};
    const audio_codec_if_t *dac = es8311_codec_new(&out), *adc = es7210_codec_new(&in);
    ESP_RETURN_ON_FALSE(dac && adc, ESP_FAIL, TAG, "a codec does not answer: speaker %d, microphones %d", !!dac, !!adc);
    esp_codec_dev_sample_info_t fs = {.bits_per_sample = 16, .channel = 2, .sample_rate = RATE};
    int bad = dac->set_fs(dac, &fs) || dac->enable(dac, true) || dac->set_vol(dac, 0) || dac->mute(dac, false) ||
              adc->set_fs(adc, &fs) || adc->enable(adc, true) || adc->set_mic_gain(adc, CONFIG_ADP_MIC_GAIN_DB);
    ESP_RETURN_ON_FALSE(!bad, ESP_FAIL, TAG, "a codec refused its settings");
    ready = true;
  }
  return ESP_OK;
}

esp_err_t device_mic_start(void) { return ESP_OK; }
void device_mic_stop(void) {}
// Both microphones, averaged. One reader
esp_err_t device_mic_read(int16_t *frame) {
  static int16_t both[2 * FRAME];
  size_t got;
  esp_err_t err = i2s_channel_read(rx, both, sizeof both, &got, 200);
  if (!err && got != sizeof both) err = ESP_ERR_TIMEOUT;
  if (err) return err;
  for (int i = 0; i < FRAME; i++) frame[i] = (both[2 * i] + both[2 * i + 1]) / 2;
  return ESP_OK;
}

uint32_t device_speaker_rate(uint32_t rate) { return RATE; }
int device_speaker_start(uint32_t rate) { return 0; }
void device_speaker_write(const int16_t *stereo, int values) {
  size_t w;
  i2s_channel_write(tx, stereo, values * sizeof *stereo, &w, 1000);
}
void device_speaker_stop(void) {}  // silence goes out by itself (auto_clear)

void device_sign_init(void) {}
void device_sign(int level) { face_sign(level == 255 ? 2 : level ? 1 : 0); }
void device_sign_wait(void) {  // the frame that has it takes up to two frames' time to be on the screen
  for (int i = 0; i < 15 && face_sign_shown() != 2; i++) vTaskDelay(pdMS_TO_TICKS(10));
}

// The eyes run here: their lines go through memory instead of a wire
static StreamBufferHandle_t lines;
const bool link_is_wire = false;
esp_err_t link_start(void) { return ESP_OK; }
int link_read(void *to, int bytes, int ms) { return xStreamBufferReceive(lines, to, bytes, pdMS_TO_TICKS(ms)); }
void device_eyes_write(const void *bytes, int len) {
  for (int at = 0; at < len;) at += xStreamBufferSend(lines, (const char *)bytes + at, len - at, portMAX_DELAY);
}
bool device_eyes_start(void) {
  lines = xStreamBufferCreateWithCaps(16384, 1, MALLOC_CAP_SPIRAM);
  if (!lines) return false;
  face_init();
  // Below the sound and the session, on the core Wi-Fi does not use
  return xTaskCreatePinnedToCore(eyes_run, "face", 6144, NULL, 2, NULL, 1) == pdPASS;
}
