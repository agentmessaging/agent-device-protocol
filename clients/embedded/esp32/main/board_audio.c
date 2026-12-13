// Talk control and speaker for the Seeed XIAO ESP32-S3 Sense (F008).
// Microphone: the Sense board's PDM microphone (clock GPIO42, data GPIO41) on I2S0, powered only while a
// person talks, always under the capture sign. Talk control: press the button (BOOT by default) and speak;
// recording ends after one second of quiet, at a second press, or at 20 seconds, and the clip goes to the
// controller as one audio event (protocol/reverse.md). Nothing is sent if nobody speaks within 5 seconds.
// Speaker: a MAX98357A on I2S1. speaker.play stops, with played:false, when a person starts talking.
// Listening (ADP_LISTEN, S004): the microphone runs all the time through the wake phrase detector (wake.cc)
// under the dim sign. The phrase starts the same recording as the button. After the agent's speech ends,
// the board records up to 8 seconds for an answer. No echo cancellation: detection pauses while it plays.
// Streamed talk (ADP_STREAM_TALK, S012): when the controller turns audio.stream on, a recording also goes out as
// 100 ms PCM frames from the moment the person speaks (with up to 500 ms before it), through talk.h and main.c.
// The board's own silence still ends the talk, and the whole clip is still kept until it knows the stream opened.
// Streamed playback (ADP_STREAM_PLAY, S014): speaker.stream PCM goes into a ring in PSRAM as it arrives, and a speaker
// task plays it once 250 ms is buffered. The microphone stays paused from the moment a stream is accepted.
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "driver/gpio.h"
#include "driver/i2s_pdm.h"
#include "driver/i2s_std.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/stream_buffer.h"
#include "freertos/task.h"
#include "sdkconfig.h"
#include "talk.h"
#include "vad.h"

void adp_sign_init(void);  // board_sign.c
void adp_sign_hold(void);
void adp_sign_release(int linger_ms);
void adp_sign_listening(bool on);
#include "board_eyes.h"
#include "board_lights.h"
#if CONFIG_ADP_LISTEN
bool adp_wake_init(void);  // wake.cc
void adp_wake_reset(void);
bool adp_wake_feed(const int16_t *s, int n);
int adp_wake_peak(void);
#else  // no detector built: the talk button only
static inline void adp_wake_reset(void) {}
static inline bool adp_wake_feed(const int16_t *s, int n) { return false; }
static inline int adp_wake_peak(void) { return 0; }
#endif

#define RATE 16000
#define FRAME 480  // 30 ms
#define MAX_SAMPLES (RATE * 20 - FRAME)  // under the audio event's 20 seconds
#define NOBODY_MS 5000
#define STALE_MS 10000  // a clip the controller could not take in time is dropped, never replayed
#define FOLLOWUP_MS 8000
#define PREROLL 16  // frames (480 ms) kept while listening: the detector decides after the phrase ends (S004, B002)
#define FOLLOWUP_DELAY_US 700000  // the agent's next sentence usually arrives sooner; then it plays instead

static const char *TAG = "audio";
static i2s_chan_handle_t mic, spk;
static volatile bool talking, stop_play, talk_requested, playing, listening, cancel_followup;
static volatile int64_t followup_at;  // when to open the answer window, 0 for none
static bool mic_on;
static volatile int hear_ms;  // debug: record this long while the speaker keeps playing
static volatile int volume = CONFIG_ADP_SPEAKER_VOLUME;  // percent; the debug console can change it
static portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
static unsigned char *clip;
static size_t clip_len;
static int64_t clip_at;
// S013: what started the recording in progress (read by the session for audio.start) and the one in the clip
static const char *volatile talk_opener;
static const char *clip_opener;
// S012: the talk task writes the buffer, the session task reads it; the state changes under lock
#define TALK_BUFFER (2 * RATE * 2)  // 2 s of PCM: more waiting than that and the stream gives up
static StreamBufferHandle_t talk_buf;
static volatile int talk_state, talk_reason, talk_quiet_ms;  // reason: 0 completed, 1 stopped, 2 microphone failed
static volatile bool stream_allowed, talk_overflow, talk_stop_req, talk_end_now;
static bool talk_keep = true, talk_was_lost;  // set by record() as the recording ends, read by talk_task
static void (*talk_flush)(void);

// The person's words did not reach the agent: say so on the face
static void talk_lost_face(void) {
  ESP_LOGW(TAG, "Talk: the connection dropped; the talk is lost");
#if CONFIG_ADP_EYES
  adp_eyes_express("confused", 1.0f, 2000, "", "", "", NULL);
#endif
}

static void talk_set(int from, int to) {
  portENTER_CRITICAL(&lock);
  if (talk_state == from) talk_state = to;
  portEXIT_CRITICAL(&lock);
}

// Frames for the stream, at the recording's gain, which within a talk only comes down. False when it stops streaming.
static bool talk_push(const int16_t *s, int count, float *gain) {
  int16_t out[FRAME];
  for (int at = 0; at < count; at += FRAME) {
    int k = count - at < FRAME ? count - at : FRAME, peak = 1;
    for (int i = 0; i < k; i++) peak = abs(s[at + i]) > peak ? abs(s[at + i]) : peak;
    *gain = fminf(*gain, 23000.0f / peak);
    for (int i = 0; i < k; i++) out[i] = (int16_t)fmaxf(-32768, fminf(32767, s[at + i] * *gain));
    if (xStreamBufferSpacesAvailable(talk_buf) < (size_t)k * 2) {
      portENTER_CRITICAL(&lock);
      if (talk_state == ADP_TALK_WANTED) talk_state = ADP_TALK_IDLE;  // never opened: the whole clip goes instead
      else talk_overflow = true;  // opened: the connection closes (S012)
      portEXIT_CRITICAL(&lock);
      ESP_LOGW(TAG, "Talk: the stream fell 2 s behind");
      return false;
    }
    xStreamBufferSend(talk_buf, out, k * 2, 0);
  }
  return true;
}

static void wav_header(unsigned char *h, uint32_t samples) {
  uint32_t data = samples * 2, v;
  memcpy(h, "RIFF", 4);
  v = 36 + data;
  memcpy(h + 4, &v, 4);
  memcpy(h + 8, "WAVEfmt ", 8);
  v = 16;
  memcpy(h + 16, &v, 4);
  uint16_t fmt[] = {1, 1};  // PCM, mono
  memcpy(h + 20, fmt, 4);
  v = RATE;
  memcpy(h + 24, &v, 4);
  v = RATE * 2;
  memcpy(h + 28, &v, 4);
  uint16_t align[] = {2, 16};
  memcpy(h + 32, align, 4);
  memcpy(h + 36, "data", 4);
  memcpy(h + 40, &data, 4);
}

static bool button_down(void) { return gpio_get_level(CONFIG_ADP_TALK_GPIO) == 0; }

// Records one utterance under the sign. Returns the number of samples kept in pcm, 0 when nobody spoke.
// A follow-up recording gives way to the agent's next sentence until the person starts talking.
static int record(int16_t *pcm, int nobody_ms, bool followup, const adp_vad_t *room, const int16_t *pre, int pre_frames) {
  int fixed = hear_ms;
  hear_ms = 0;
  talking = !fixed;
  stop_play = !fixed;  // the microphone must not pick up the agent (except in the debug speaker check)
  cancel_followup = false;
  adp_sign_hold();
  adp_lights_recording(true);
  adp_eyes_hearing(true, false);
  esp_err_t err = ESP_OK;
  size_t got;
  if (!mic_on) {
    if ((err = i2s_channel_enable(mic))) ESP_LOGW(TAG, "Microphone did not start: %s", esp_err_to_name(err));
    int16_t frame[FRAME];
    for (int i = 0; i < 12; i++) i2s_channel_read(mic, frame, sizeof frame, &got, 200);  // the PDM start click lasts ~300 ms
  }
  adp_vad_t vad;
  if (room) {
    vad = *room;  // the room level from listening: speech right after the phrase cannot count as the room
    adp_vad_restart(&vad);
  } else {
    adp_vad_init(&vad);
  }
  int n = 0, end = ADP_VAD_GOING;
  // Audio from just before the detection: kept in the clip, but it only teaches the room level, so the phrase
  // alone ("hey bruce" and nothing more) is still "nobody spoke"
  for (int i = 0; i < pre_frames; i++, n += FRAME) {
    memcpy(pcm + n, pre + i * FRAME, FRAME * 2);
    adp_vad_highpass(&vad, pcm + n, FRAME);
    adp_vad_frame(&vad, pcm + n, nobody_ms);
  }
  if (pre_frames) adp_vad_restart(&vad);
  vad.min_speech = followup ? ADP_VAD_MIN_ANSWER : 0;
  bool released = false;
  // S012: stream only a talk that starts with nothing else streaming, from the first speech on
  bool streaming = !fixed && stream_allowed && talk_buf && talk_state == ADP_TALK_IDLE;
  int sent = -1;
  float talk_gain = 16.0f;
  talk_reason = talk_quiet_ms = 0;
  talk_overflow = talk_stop_req = talk_end_now = false;
  if (streaming) xStreamBufferReset(talk_buf);
  while (n < MAX_SAMPLES && (fixed ? n < fixed * (RATE / 1000) : end == ADP_VAD_GOING)) {
    if ((err = i2s_channel_read(mic, pcm + n, FRAME * 2, &got, 200)) || got != FRAME * 2) {
      ESP_LOGW(TAG, "Microphone read failed after %d ms: %s, %u bytes", n * 1000 / RATE, esp_err_to_name(err), (unsigned)got);
      talk_reason = 2;
      break;
    }
    adp_vad_highpass(&vad, pcm + n, FRAME);
    end = adp_vad_frame(&vad, pcm + n, nobody_ms);
    if (streaming) {
      talk_quiet_ms = vad.quiet_ms;
      if (sent < 0 && vad.spoke) {  // a person speaks: the stream starts 500 ms before their speech
        sent = adp_vad_stream_from(&vad, n + FRAME);
        talk_set(ADP_TALK_IDLE, ADP_TALK_WANTED);
      }
      if (sent >= 0) {
        streaming = talk_push(pcm + sent, n + FRAME - sent, &talk_gain);
        sent = n + FRAME;
      }
    }
    n += FRAME;
    if (talk_state == ADP_TALK_LOST) break;  // the connection dropped: this talk is lost
    if (talk_stop_req) {  // the controller has heard enough
      talk_reason = 1;
      break;
    }
    if (talk_end_now) break;  // the agent's answer is here and the person has paused
    if (followup && cancel_followup && !vad.spoke) break;
    if (!button_down()) released = true;
    if (released && button_down()) break;  // a second press ends it
  }
  // S012: the stream ends now, before talking goes false, so a speaker.play waiting on it sends media.end first
  talk_keep = true;
  talk_was_lost = false;
  portENTER_CRITICAL(&lock);
  if (talk_state == ADP_TALK_OPEN) {
    talk_state = ADP_TALK_ENDING;
    talk_keep = false;  // a streamed talk is not sent again as a clip
  } else if (talk_state == ADP_TALK_WANTED) {
    talk_state = ADP_TALK_IDLE;  // never opened: the whole clip goes instead
  } else if (talk_state == ADP_TALK_LOST) {
    talk_state = ADP_TALK_IDLE;
    talk_keep = false;  // and a lost one never
    talk_was_lost = true;
  }
  portEXIT_CRITICAL(&lock);
  bool spoke = vad.spoke || fixed;
  float floor_db = vad.quiet_db;
  if (!mic_on) i2s_channel_disable(mic);
  adp_sign_release(500);
  adp_lights_recording(false);
  adp_eyes_hearing(false, spoke && !fixed);
  ESP_LOGI(TAG, "Talk: %d ms heard, speech %s, room %.1f dBFS", n * 1000 / RATE, spoke ? "yes" : "no", floor_db);
  talking = false;
  if (!spoke) return 0;
  // The PDM level is low (a quiet room is about -44 dBFS): bring the loudest sample near -3 dBFS
  int peak = 1;
  for (int i = 0; i < n; i++) peak = abs(pcm[i]) > peak ? abs(pcm[i]) : peak;
  float gain = fminf(16.0f, 23000.0f / peak);
  for (int i = 0; i < n; i++) pcm[i] = (int16_t)fmaxf(-32768, fminf(32767, pcm[i] * gain));
  return n;
}

static void talk_task(void *arg) {
  bool reset = true;
  int16_t *pre = listening ? heap_caps_malloc(PREROLL * FRAME * 2, MALLOC_CAP_SPIRAM) : NULL;
  int pre_at = 0, pre_n = 0;  // ring of the last PREROLL listening frames, RAM only, never sent unless detected
  static adp_vad_t room;
  adp_vad_init(&room);
  if (listening) {
    mic_on = i2s_channel_enable(mic) == ESP_OK;
    adp_sign_listening(mic_on);
    if (!mic_on) ESP_LOGE(TAG, "Microphone did not start: not listening");
  }
  for (;;) {
    int nobody = NOBODY_MS;
    bool go = false, followup = false;
    if (mic_on) {
      int16_t frame[FRAME];
      size_t got;
      if (i2s_channel_read(mic, frame, sizeof frame, &got, 200) || got != sizeof frame) continue;
      if (playing) {
        reset = true;  // it would hear the agent
        if (button_down() || talk_requested) goto pressed;  // the talk button still cuts the answer off
        continue;
      }
      if (reset) {
        adp_wake_reset();
        pre_n = 0;
      }
      reset = false;
      if (pre) {
        memcpy(pre + pre_at * FRAME, frame, sizeof frame);
        pre_at = (pre_at + 1) % PREROLL;
        if (pre_n < PREROLL) pre_n++;
      }
      // The detector hears what a recording sends: the PDM level is about 24 dB below the clips the model
      // was checked on, so it gets the same low cut and the recording's maximum gain
      static adp_vad_t cut;
      int16_t loud[FRAME];
      memcpy(loud, frame, sizeof loud);
      adp_vad_highpass(&cut, loud, FRAME);
      for (int i = 0; i < FRAME; i++) loud[i] = (int16_t)(loud[i] > 2047 ? 32767 : loud[i] < -2048 ? -32768 : loud[i] * 16);
      go = adp_wake_feed(loud, FRAME);
#if CONFIG_ADP_DOCTOR && CONFIG_ADP_LISTEN
      static int frames;
      if (++frames % 100 == 0) {  // every 3 s: how close the detector came, never audio
        int p = adp_wake_peak();
        if (p >= 5) ESP_LOGI(TAG, "Wake: best score %d%% (cutoff %d%%)", p, CONFIG_ADP_WAKE_CUTOFF);
      }
#endif
      adp_vad_highpass(&room, frame, FRAME);
      adp_vad_frame(&room, frame, 0);
      int64_t at = followup_at;
      if (!go && at && esp_timer_get_time() >= at) {
        followup_at = 0;
        go = followup = true;
        nobody = FOLLOWUP_MS;
        ESP_LOGI(TAG, "Talk: waiting for an answer");
      }
    } else {
      vTaskDelay(pdMS_TO_TICKS(20));
    }
  pressed:
    if (!go && !button_down() && !talk_requested) continue;
    talk_requested = false;
    followup_at = 0;
    reset = true;
    unsigned char *wav = heap_caps_malloc(44 + MAX_SAMPLES * 2, MALLOC_CAP_SPIRAM);
    if (!wav) continue;
    // The debug console's test press counts as the button
    talk_opener = followup ? "follow_up" : go ? "wake_phrase" : "talk_button";
    ESP_LOGI(TAG, "Talk: recording (%s)", talk_opener);
    int16_t *ordered = NULL;
    int pre_frames = 0;
    if (go && !followup && pre && pre_n) {  // oldest first
      ordered = heap_caps_malloc(pre_n * FRAME * 2, MALLOC_CAP_SPIRAM);
      for (int i = 0; ordered && i < pre_n; i++)
        memcpy(ordered + i * FRAME, pre + ((pre_at - pre_n + i + PREROLL) % PREROLL) * FRAME, FRAME * 2);
      if (ordered) pre_frames = pre_n;
    }
    int n = record((int16_t *)(wav + 44), nobody, followup, mic_on ? &room : NULL, ordered, pre_frames);
    free(ordered);
#if CONFIG_ADP_DOCTOR
    ESP_LOGI(TAG, "Talk task: %u bytes of stack never used", (unsigned)uxTaskGetStackHighWaterMark(NULL));
#endif
    if (!talk_keep) {
      free(wav);
      if (talk_was_lost)
        talk_lost_face();
      else
        ESP_LOGI(TAG, "Talk: %d ms streamed", n * 1000 / RATE);
    } else if (n) {
      wav_header(wav, n);
      portENTER_CRITICAL(&lock);
      unsigned char *old = clip;
      clip = wav;
      clip_len = 44 + n * 2;
      clip_at = esp_timer_get_time();
      clip_opener = talk_opener;
      portEXIT_CRITICAL(&lock);
      free(old);
      ESP_LOGI(TAG, "Talk: %d ms recorded", n * 1000 / RATE);
    } else {
      free(wav);
      ESP_LOGI(TAG, "Talk: nobody spoke, nothing sent");
    }
    while (button_down()) vTaskDelay(pdMS_TO_TICKS(20));
  }
}

bool adp_board_listening(void) { return listening; }

// ---- S012, for the session task (talk.h)
bool adp_board_talk_init(void) {
  if (!talk_buf) talk_buf = xStreamBufferCreateWithCaps(TALK_BUFFER, 1, MALLOC_CAP_SPIRAM);
  return talk_buf;
}
void adp_board_talk_allow(bool on) { stream_allowed = on; }
int adp_board_talk_state(void) { return talk_state; }
bool adp_board_talk_claim(void) {
  portENTER_CRITICAL(&lock);
  bool ok = talk_state == ADP_TALK_WANTED;
  if (ok) talk_state = ADP_TALK_OPEN;
  portEXIT_CRITICAL(&lock);
  return ok;
}
size_t adp_board_talk_read(unsigned char *pcm, size_t max, bool *ended) {
  bool ending = talk_state == ADP_TALK_ENDING;  // read first: by then every frame is in the buffer
  size_t have = xStreamBufferBytesAvailable(talk_buf), n = 0;
  if (have >= max || (ending && have)) n = xStreamBufferReceive(talk_buf, pcm, have < max ? have : max, 0);
  *ended = ending && n == have;
  return n;
}
const char *adp_board_talk_opened_by(void) { return talk_opener; }
const char *adp_board_talk_reason(void) {
  static const char *const reasons[] = {"completed", "stopped", "hardware_unavailable"};
  return reasons[talk_reason];
}
void adp_board_talk_done(void) { talk_set(ADP_TALK_ENDING, ADP_TALK_IDLE); }
void adp_board_talk_stop(void) {
  if (talk_state == ADP_TALK_OPEN) talk_stop_req = true;
}
void adp_board_talk_lost(void) {
  stream_allowed = false;
  portENTER_CRITICAL(&lock);
  int was = talk_state;
  if (was == ADP_TALK_OPEN) talk_state = ADP_TALK_LOST;  // the talk task drops it
  else if (was == ADP_TALK_ENDING) talk_state = ADP_TALK_IDLE;
  portEXIT_CRITICAL(&lock);
  if (was == ADP_TALK_ENDING) talk_lost_face();  // recorded, but its end never reached the controller
}
bool adp_board_talk_overflow(void) { return talk_overflow; }
void adp_board_talk_flush_with(void (*flush)(void)) { talk_flush = flush; }

// A test press from the debug console (board_debug.c)
void adp_board_talk_now(void) { talk_requested = true; }
void adp_board_volume(int percent) { volume = percent < 1 ? 1 : percent > 100 ? 100 : percent; }
void adp_board_hear_now(int ms) {
  hear_ms = ms;
  talk_requested = true;
}

// The latest clip for the controller, once. Returns false when there is none, or it waited too long.
bool adp_board_take_talk(unsigned char **wav, size_t *len, const char **opened_by) {
  portENTER_CRITICAL(&lock);
  unsigned char *c = clip;
  size_t l = clip_len;
  const char *o = clip_opener;
  bool fresh = c && esp_timer_get_time() - clip_at < STALE_MS * 1000LL;
  clip = NULL;
  portEXIT_CRITICAL(&lock);
  if (c && !fresh) {
    ESP_LOGW(TAG, "Talk: the controller was not ready; the clip is dropped");
    free(c);
  }
  if (!fresh) return false;
  *wav = c;
  *len = l;
  *opened_by = o;
  return true;
}

static const unsigned char *chunk(const unsigned char *wav, size_t len, const char *id, uint32_t *size) {
  for (size_t at = 12; at + 8 <= len;) {
    uint32_t n;
    memcpy(&n, wav + at + 4, 4);
    if (n > len - at - 8) return NULL;
    if (!memcmp(wav + at, id, 4)) {
      *size = n;
      return wav + at + 8;
    }
    at += 8 + n + (n & 1);
  }
  return NULL;
}

// A talk in progress gives way to the agent's answer only after a pause. False: a person is talking.
static bool talk_yields(void) {
  if (!talking) return true;
  cancel_followup = true;  // an answer window nobody has spoken in yet gives way to the agent
  // S012: a streamed talk the person paused in for 300 ms ends, so the answer need not wait for the silence rule
  if (talk_state == ADP_TALK_OPEN && talk_quiet_ms >= 300) talk_end_now = true;
  for (int i = 0; talking && i < 20; i++) vTaskDelay(pdMS_TO_TICKS(10));
  if (talking) return false;
  if (talk_state == ADP_TALK_ENDING && talk_flush) talk_flush();  // media.end before the answer plays
  return true;
}

// Stereo frames with each sample on both channels, as Meta's Muse firmware drives a MAX98357A (Waveshare S3 1.9): the
// amplifier's channel strap (SD) then never changes what plays
static int speaker_start(uint32_t rate) {
  i2s_std_clk_config_t clk = I2S_STD_CLK_DEFAULT_CONFIG(rate);
  i2s_std_slot_config_t slot = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO);
  return i2s_channel_reconfig_std_clock(spk, &clk) || i2s_channel_reconfig_std_slot(spk, &slot) || i2s_channel_enable(spk) ? -1 : 0;
}
static void speaker_stop(void) {
  static const int16_t silence[256];
  size_t w;
  i2s_channel_write(spk, silence, sizeof silence, &w, 100);
  i2s_channel_disable(spk);
}

// ---- S014 streamed playback. The session task writes each stream's PCM into one ring, in order; the speaker task
// plays the oldest unfinished stream. Pending streams are ps_head..ps_tail-1 (at most 2), all state under lock.
#define PLAY_RING (2 * 256000 + 64000)  // two pending streams, and room for audio of stopped ones not yet dropped
#define PLAY_START (RATE * 2 / 4)       // 250 ms buffered before a stream starts on an idle speaker, or after an underrun
#define PLAY_STALL_MS 5000              // a stream that gets no audio for this long stops
typedef struct {
  size_t in, out;  // PCM bytes written into the ring, and played
  bool ended, finished, played;
} play_stream_t;
static StreamBufferHandle_t play_buf;
static play_stream_t ps[2];
static uint32_t ps_head, ps_tail;
static size_t ps_discard;  // bytes at the front of the ring that belong to stopped streams
static bool ps_busy;       // a stream was accepted; cleared once the speaker task is idle again
static bool ps_played;     // the last stream played to the end: only then the answer window opens
#define PSTREAM(seq) ps[(seq) % 2]
static bool stream_pending(void) {
  portENTER_CRITICAL(&lock);
  bool busy = ps_busy;
  portEXIT_CRITICAL(&lock);
  return busy;
}

// Silence now: every pending stream ends unplayed, and its audio in the ring is dropped
static void stream_stop_all(void) {
  portENTER_CRITICAL(&lock);
  for (uint32_t s = ps_head; s < ps_tail; s++)
    if (!PSTREAM(s).finished) {
      ps_discard += PSTREAM(s).in - PSTREAM(s).out;
      PSTREAM(s).out = PSTREAM(s).in;
      PSTREAM(s).finished = true;
      PSTREAM(s).played = false;
    }
  ps_played = false;
  portEXIT_CRITICAL(&lock);
}

static void play_finish(uint32_t s) {
  portENTER_CRITICAL(&lock);
  if (s >= ps_head && s < ps_tail && !PSTREAM(s).finished) PSTREAM(s).finished = PSTREAM(s).played = ps_played = true;
  portEXIT_CRITICAL(&lock);
}

static void play_task(void *arg) {
  static int16_t pcm[256], out[512];
  bool on = false, hold = false;
  uint32_t cur = UINT32_MAX;
  int underruns = 0;
  int64_t waiting = 0;
  for (;;) {
    portENTER_CRITICAL(&lock);
    size_t drop = ps_discard;
    uint32_t s = ps_head;
    while (s < ps_tail && PSTREAM(s).finished) s++;
    bool have = s < ps_tail, ended = have && PSTREAM(s).ended, idle = !have && ps_busy;
    size_t avail = have ? PSTREAM(s).in - PSTREAM(s).out : 0;
    portEXIT_CRITICAL(&lock);
    if (idle) {  // every stream finished: the speaker goes off before speaker.play may use it
      if (on) speaker_stop();
      if (on) adp_eyes_talking(false);
      on = false;
      if (underruns) ESP_LOGW(TAG, "speaker.stream: %d underruns", underruns);
      underruns = 0;
      cur = UINT32_MAX;
      portENTER_CRITICAL(&lock);
      bool answered = ps_head == ps_tail;
      if (answered) {
        ps_busy = playing = false;
        if (listening && ps_played) followup_at = esp_timer_get_time() + FOLLOWUP_DELAY_US;
      }
      portEXIT_CRITICAL(&lock);
      if (!answered) {  // the session task has not answered them yet
        vTaskDelay(pdMS_TO_TICKS(10));
        continue;
      }
#if CONFIG_ADP_DOCTOR
      ESP_LOGI(TAG, "Speaker task: %u bytes of stack never used", (unsigned)uxTaskGetStackHighWaterMark(NULL));
#endif
      continue;
    }
    if (drop) {  // stopped audio goes first: it is at the front of the ring
      size_t got = xStreamBufferReceive(play_buf, pcm, drop < sizeof pcm ? drop : sizeof pcm, 0);
      portENTER_CRITICAL(&lock);
      ps_discard -= got;
      portEXIT_CRITICAL(&lock);
      if (!got) vTaskDelay(1);
      continue;
    }
    if (!have) {
      vTaskDelay(pdMS_TO_TICKS(10));
      continue;
    }
    if (s != cur) {
      if (underruns) ESP_LOGW(TAG, "speaker.stream: %d underruns", underruns);
      cur = s;
      underruns = 0;
      waiting = 0;
      hold = !on;  // a stream behind another plays on with no threshold
    }
    if (stop_play) {  // a person talks: the microphone must not pick up the agent
      stream_stop_all();
      continue;
    }
    if (!avail && ended) {
      play_finish(s);
      continue;
    }
    if (hold) {
      if (avail < PLAY_START && !ended) {
        int64_t now = esp_timer_get_time();
        if (!waiting) {
          waiting = now;
        } else if (now - waiting > PLAY_STALL_MS * 1000LL) {
          ESP_LOGW(TAG, "speaker.stream: no audio for %d s; stopped", PLAY_STALL_MS / 1000);
          stream_stop_all();
        }
        vTaskDelay(pdMS_TO_TICKS(10));
        continue;
      }
      waiting = 0;
      hold = false;
      if (!on) {
        if (speaker_start(RATE)) {
          ESP_LOGW(TAG, "speaker.stream: the speaker output failed");
          stream_stop_all();
          continue;
        }
        on = true;
        adp_eyes_talking(true);
        ESP_LOGI(TAG, "speaker.stream: playing, %u ms buffered", (unsigned)(avail * 1000 / (RATE * 2)));
      }
    }
    if (!avail) {  // underrun: the amplifier gets zeros (auto_clear) until 250 ms is buffered again
      hold = true;
      underruns++;
      continue;
    }
    size_t got = xStreamBufferReceive(play_buf, pcm, avail < sizeof pcm ? avail : sizeof pcm, 0);
    portENTER_CRITICAL(&lock);
    bool keep = s >= ps_head && !PSTREAM(s).finished;
    if (keep)
      PSTREAM(s).out += got;
    else
      ps_discard -= got;  // stopped while it was read: stream_stop_all counted these bytes as dropped
    portEXIT_CRITICAL(&lock);
    if (!keep) continue;
    int n = got / 2;
    for (int i = 0; i < n; i++) out[2 * i] = out[2 * i + 1] = pcm[i] * volume / 100;
    size_t w;
    i2s_channel_write(spk, out, n * 2 * sizeof *out, &w, 1000);
  }
}

bool adp_board_stream_init(void) {
  if (!spk) return false;
  if (!play_buf && (play_buf = xStreamBufferCreateWithCaps(PLAY_RING, 1, MALLOC_CAP_SPIRAM)))
    xTaskCreate(play_task, "play", 3072, NULL, 6, NULL);
  return play_buf;
}

int adp_board_stream_open(void *user) {
  followup_at = 0;
  if (!talk_yields()) return 1;
  portENTER_CRITICAL(&lock);
  int rc = talking ? 1 : ps_tail - ps_head >= 2 ? -1 : 0;
  if (!rc) {
    PSTREAM(ps_tail) = (play_stream_t){0};
    ps_tail++;
    ps_busy = playing = true;  // no echo cancellation: the microphone pauses from now
    stop_play = false;
  }
  portEXIT_CRITICAL(&lock);
  return rc;
}

bool adp_board_stream_write(const unsigned char *pcm, size_t len, void *user) {
  // The session task is the only writer, so the space it sees only grows
  if (xStreamBufferSpacesAvailable(play_buf) < len) {
    ESP_LOGW(TAG, "speaker.stream: the buffer is full");
    return false;
  }
  xStreamBufferSend(play_buf, pcm, len, 0);
  portENTER_CRITICAL(&lock);
  play_stream_t *s = ps_tail > ps_head ? &PSTREAM(ps_tail - 1) : NULL;
  if (s && !s->finished)
    s->in += len;
  else
    ps_discard += len;  // the board stopped it already
  portEXIT_CRITICAL(&lock);
  return true;
}

void adp_board_stream_end(void *user) {
  portENTER_CRITICAL(&lock);
  if (ps_tail > ps_head) PSTREAM(ps_tail - 1).ended = true;
  portEXIT_CRITICAL(&lock);
}

void adp_board_stream_stop(void *user) { stream_stop_all(); }

bool adp_board_stream_finished(bool *played) {
  portENTER_CRITICAL(&lock);
  bool done = ps_tail > ps_head && PSTREAM(ps_head).finished;
  if (done) *played = PSTREAM(ps_head).played, ps_head++;
  portEXIT_CRITICAL(&lock);
  return done;
}

void adp_board_stream_reset(void) {
  stream_stop_all();
  portENTER_CRITICAL(&lock);
  ps_head = ps_tail;
  portEXIT_CRITICAL(&lock);
}

int adp_board_play(const unsigned char *wav, size_t len, bool *played, void *user) {
  (void)user;
  *played = false;
  followup_at = 0;
  if (!talk_yields()) return 0;
  while (stream_pending()) vTaskDelay(pdMS_TO_TICKS(10));  // S014: calls play in order; streams end or stall
  uint32_t fmt_len, data_len;
  const unsigned char *fmt = chunk(wav, len, "fmt ", &fmt_len), *data = chunk(wav, len, "data", &data_len);
  uint16_t format, channels, bits;
  uint32_t rate;
  if (!fmt || !data || fmt_len < 16) return -1;
  memcpy(&format, fmt, 2);
  memcpy(&channels, fmt + 2, 2);
  memcpy(&rate, fmt + 4, 4);
  memcpy(&bits, fmt + 14, 2);
  if (format != 1 || bits != 16 || channels < 1 || channels > 2 || rate < 8000 || rate > 48000) {
    ESP_LOGW(TAG, "speaker.play: only 16-bit PCM, 1 or 2 channels, 8 to 48 kHz");
    return -1;
  }
  // Volume: speech at full scale through the amplifier's 9 dB gain was noise on a USB-powered XIAO with jumper
  // wires; 12% was clean.
  if (speaker_start(rate)) return -1;
  stop_play = false;
  playing = true;
  adp_eyes_talking(true);
  bool stopped = false;
  ESP_LOGI(TAG, "speaker.play: %u Hz, %u ch, %.1f s", (unsigned)rate, channels, data_len / 2.0f / channels / rate);
  static int16_t out[512];  // 256 stereo frames
  size_t samples = data_len / 2;
  for (size_t at = 0; at < samples && !stopped;) {
    if (stop_play) {
      stopped = true;
      break;
    }
    int k = 0;
    for (; k < 512 && at < samples; k += 2) {
      int16_t l, r;
      memcpy(&l, data + 2 * at++, 2);  // a WAV chunk may start at an odd offset
      r = l;
      if (channels == 2 && at < samples) memcpy(&r, data + 2 * at++, 2);
      l = l * volume / 100;
      r = r * volume / 100;
      out[k] = l;
      out[k + 1] = r;
    }
    size_t w;
    i2s_channel_write(spk, out, k * sizeof *out, &w, 1000);
  }
  speaker_stop();
  playing = false;
  adp_eyes_talking(false);
  *played = !stopped;
  if (listening && !stopped) followup_at = esp_timer_get_time() + FOLLOWUP_DELAY_US;
  return 0;
}

// The debug console's "beep": one second of 1 kHz through the agent's own speech path, at the current volume
void adp_board_beep(void) {
  const int n = RATE;
  unsigned char *w = malloc(44 + n * 2);
  if (!w) return;
  wav_header(w, n);
  int16_t *s = (int16_t *)(w + 44);
  for (int i = 0; i < n; i++) s[i] = (int16_t)(16000 * sinf(2 * (float)M_PI * 1000 * i / RATE));
  bool played = false;
  int rc = adp_board_play(w, 44 + n * 2, &played, NULL);
  ESP_LOGI(TAG, "beep: %s", rc ? "the speaker output failed" : played ? "played" : "not played (busy)");
  free(w);
}

int adp_board_audio_init(bool microphone, bool speaker) {
  adp_sign_init();
  if (speaker) {
    i2s_chan_config_t tc = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_1, I2S_ROLE_MASTER);
    tc.auto_clear = true;
    i2s_std_config_t sc = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(RATE),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_MONO),
        .gpio_cfg = {.mclk = I2S_GPIO_UNUSED, .bclk = CONFIG_ADP_SPEAKER_BCLK, .ws = CONFIG_ADP_SPEAKER_WS,
                     .dout = CONFIG_ADP_SPEAKER_DOUT, .din = I2S_GPIO_UNUSED},
    };
    if (i2s_new_channel(&tc, &spk, NULL) || i2s_channel_init_std_mode(spk, &sc)) {
      ESP_LOGE(TAG, "No speaker output: speaker.play is not offered");
      return -1;
    }
  }
  if (microphone) {
    i2s_chan_config_t rc = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);  // PDM input is I2S0 only
    i2s_pdm_rx_config_t pc = {
        .clk_cfg = I2S_PDM_RX_CLK_DEFAULT_CONFIG(RATE),
        .slot_cfg = I2S_PDM_RX_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_MONO),
        .gpio_cfg = {.clk = GPIO_NUM_42, .din = GPIO_NUM_41},
    };
    if (i2s_new_channel(&rc, NULL, &mic) || i2s_channel_init_pdm_rx_mode(mic, &pc)) {
      ESP_LOGE(TAG, "No microphone: the talk control is off");
      return -1;
    }
    gpio_config_t b = {.pin_bit_mask = 1ULL << CONFIG_ADP_TALK_GPIO, .mode = GPIO_MODE_INPUT, .pull_up_en = 1};
    gpio_config(&b);
#if CONFIG_ADP_LISTEN
    listening = adp_wake_init();
    if (!listening) ESP_LOGE(TAG, "The wake phrase model did not load: talk button only");
#endif
    xTaskCreate(talk_task, "talk", listening ? 8192 : 6144, NULL, 5, NULL);
  }
  return 0;
}
