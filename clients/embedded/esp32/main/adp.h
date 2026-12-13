// ADP device core: the outbound connection profile (protocol/reverse.md) as frame in, frame out.
// No I/O here, so the same file runs on the ESP32 and in the host test.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define ADP_HEX 49            // 24 random bytes as 48 lowercase hex characters, plus NUL
#define ADP_KEY 44            // unpadded base64url of a 32-byte Ed25519 public key, plus NUL
#define ADP_CHALLENGES 8      // outstanding request challenges; the spec allows up to 512
#ifndef ADP_MAX_FRAME
// S007: the expression names, in the protocol's order, and where the eyes may look
extern const char *const adp_expressions[16];
extern const char *const adp_looks[5];
#define ADP_MAX_FRAME 16384   // largest frame received; display.text needs about 6 KiB, speaker.play about 1 MiB
#endif
#define ADP_MAX_SNAPSHOT (1024 * 1024)  // largest JPEG sent (S003): fits the profile's 2,200,000-byte message
#define ADP_MAX_PLAY (384 * 1024)       // speaker.play WAV (capabilities.md)
#define ADP_MAX_PICTURE (256 * 1024)    // display.image (capabilities.md)
#define ADP_MAX_VIDEO (1024 * 1024)     // display.video, S010
#define ADP_MAX_VIDEO_FRAMES 900
#define ADP_MAX_AUDIO (640 * 1024)      // audio event WAV: 20 s of 16 kHz mono (reverse.md)
#define ADP_NETWORKS 8                  // Wi-Fi networks a board keeps (S005)
#define ADP_TALK_FORMAT "audio/pcm;format=s16le;rate=16000;channels=1"  // S012, the one streamed format
#define ADP_TALK_FRAME 3200             // S012: PCM bytes in a full media.frame (100 ms)
#define ADP_PLAY_FRAME 8000             // S014: most PCM bytes in a speaker media.frame (250 ms)
#define ADP_PLAY_MAX 256000             // S014: most PCM bytes in one playback stream (8 s)
#define ADP_PLAY_PENDING 2              // S014: speaker.stream calls waiting for their answer

typedef struct {
  unsigned char sk[64];  // libsodium secret key: seed then public key
  char key[ADP_KEY];
  unsigned char owner_pk[32];
  char owner_key[ADP_KEY];
  char agent[256];
  char boot_id[ADP_HEX];
  char revision[ADP_HEX];
  const char *platform;
  // display.text, advertised only when set. Returns 0 when shown.
  int (*show_text)(const char *text, void *user);
  // S008 display.text with styles, in place of show_text when set: the styles it draws (text_styles), its own text
  // bound in bytes (text_max, at most 4096) and durationMs. style is "fit" and duration_ms 4000 when not given.
  int (*show_styled)(const char *text, const char *style, int duration_ms, const char *animation, void *user);
  const char *const *text_styles;
  int text_style_count, text_max;
  // S009: the animations the face draws, advertised on display.expression and styled display.text; none when 0
  const char *const *animations;
  int animation_count;
  // S007 display.expression, advertised only when set, with every name in adp_expressions: the owner's grant.
  // intensity 0..1, duration_ms 0..600000 (0 holds it), look and icon "" when not given. Returns 0 when shown.
  // animation "" when not given (S009)
  int (*express)(const char *name, float intensity, int duration_ms, const char *look, const char *icon,
                 const char *animation, void *user);
  // S007 icons: the emoji (UTF-8) the face can become, advertised as the enum of icon; none when icon_count is 0
  const char *const *icons;
  int icon_count;
  // camera.snapshot, advertised only when set: the owner's camera grant and a working capture sign.
  // Shows the sign, takes one JPEG (*jpeg malloc'd, at most ADP_MAX_SNAPSHOT bytes) and returns 0.
  int (*snapshot)(unsigned char **jpeg, size_t *len, void *user);
  // S010 display.image on a face, advertised only when set: one JPEG (FFD8..FFD9 checked, at most 256 KiB), shown
  // for duration_ms (0 holds it) with the animation ("" when not given). Returns 0 when shown.
  int (*show_picture)(const unsigned char *jpeg, size_t len, int duration_ms, const char *animation, void *user);
  // S010 display.video, advertised only when set: an MJPEG clip, checked picture by picture (adp_mjpeg_next). The
  // board owns clip and frees it. Returns 0 when the clip starts.
  int (*play_video)(unsigned char *clip, size_t len, int fps, bool loop, void *user);
  // speaker.play, advertised only when set: the owner's speaker grant. Plays one WAV (RIFF/WAVE checked,
  // at most ADP_MAX_PLAY bytes) to the end and returns 0, with *played false when it played nothing
  // because a person is talking at the device.
  int (*play)(const unsigned char *wav, size_t len, bool *played, void *user);
  // S014 speaker.stream, offered with play and all four of these on an encrypted connection (the speaker grant).
  // stream_open: a new stream; 0 accepted, 1 a person is talking (answered played:false at once), -1 failed.
  // stream_write: PCM for the newest stream; false when the board cannot take it (the connection closes).
  // stream_end: the newest stream has all its audio. stream_stop: silence now; every pending stream ends.
  // The board tells the session when the oldest pending stream finished; the session answers it with adp_stream_done.
  int (*stream_open)(void *user);
  bool (*stream_write)(const unsigned char *pcm, size_t len, void *user);
  void (*stream_end)(void *user);
  void (*stream_stop)(void *user);
  // The owner's microphone grant: advertised, and needed for adp_audio().
  bool microphone;
  // S012: the board can stream a talk. audio.stream is offered with the microphone grant on an encrypted connection.
  bool stream_talk;
  // S005 network.add, network.remove and network.list: the owner's network grant. Offered only when all three
  // are set and the connection is encrypted. A password never leaves the board. Each returns 0, or -1
  // (hardware_unavailable); *count is how many networks are stored afterwards.
  int (*net_add)(const char *ssid, const char *password, int *count, void *user);
  int (*net_remove)(const char *ssid, bool *removed, int *count, void *user);
  // Up to ADP_NETWORKS names, the one in use ("" for none) and the Bluetooth setup code ("" without a setup mode),
  // which only the owner's controller may read (S005). Returns how many networks, or -1.
  int (*net_list)(char names[][33], char current[33], char setup[16], void *user);
  const char *wake_phrase;  // set while the owner's listen grant is on (S004); needs microphone
  // S011: what the device is (maker and model needed, the rest optional); sent when maker and model are set
  const char *about_maker, *about_model, *about_hardware, *about_firmware;
  // S011: the batch key (libsodium secret key) and the maker's signed statement for it ({"body":..,"signature":..});
  // with both, every registration carries genuine.proof, bound to this device, controller and challenge
  const unsigned char *batch_sk;
  const char *batch_statement;
  // S011: the serial number, sent only while the owner's local grant shares it
  const char *serial;
  bool share_serial;
  // v1 activity events: the assigned agent's state ("working", "waiting", "idle", "unknown"), pushed by the controller
  // about every 3 s. Advertised as events:["activity"] and accepted only when set; called in the order the
  // challenges were issued (a superseded event gets 409).
  void (*on_activity)(const char *state, void *user);
  void *user;
  // S003: connect through /v1/secure and refuse anything that is not encrypted
  bool secure;
  // session
  int state;  // 0 waiting for hello, 1 connect sent, 2 authenticated
  char hs_id[ADP_HEX], hs_challenge[ADP_HEX], hs_device_challenge[ADP_HEX];
  struct {
    char value[ADP_HEX];
    int64_t until;
    uint32_t order;  // issue order, for activity events
  } challenges[ADP_CHALLENGES];
  uint32_t challenge_order, activity_order;
  // S003 session: 0 waiting for secure.hello, 1 encrypted
  int sec_state;
  unsigned char sec_tx[32], sec_rx[32];  // device-to-controller and controller-to-device keys
  uint64_t sec_tx_n, sec_rx_n;            // implicit per-direction message counters
  // device events (reverse.md): the controller's one-use challenge, and the event waiting for its ack
  char event_challenge[ADP_HEX];
  char event_id[ADP_HEX];
  // S012, per connection: the controller turned audio.stream on; the open stream ("" for none), its next frame
  // number, and whether the controller sent media.stop for it
  bool talk_on;
  char talk_id[ADP_HEX];
  uint32_t talk_seq;
  bool talk_stop;
  // S014, per connection: pending speaker.stream calls, oldest first, each with what its signed answer needs; the
  // newest receives frames while play_open
  struct {
    char id[ADP_HEX], challenge[ADP_HEX], rpc[ADP_HEX];
  } pend[ADP_PLAY_PENDING];
  int play_n;
  bool play_open;
  uint32_t play_seq, play_bytes;
  const char *rpc_id;  // while an rpc is handled
  bool rpc_deferred;   // its answer comes later
} adp_t;

// Returns 0, or -1 for a bad owner key or agent address. Needs sodium_init() first.
int adp_init(adp_t *adp, const unsigned char sk[64], const char *owner_key, const char *agent,
             const char *platform);
// Call before every new connection: a reconnect is a new handshake.
void adp_new_session(adp_t *adp);
// Handles one text frame. *out is NULL or a malloc'd frame to send. Returns -1 when the
// connection must be closed, as the SDK's DeviceConnection does on any invalid message.
int adp_handle(adp_t *adp, const char *frame, size_t len, int64_t now_ms, char **out);
// Signs body bytes as {"body","signature"}. Returns a malloc'd string or NULL.
char *adp_seal(const unsigned char sk[64], const char *body, size_t len);
// Unpadded base64url of the public key in sk.
void adp_public_key(const unsigned char sk[64], char out[ADP_KEY]);
// One WebSocket message in, text or binary. Without adp->secure it is adp_handle(). With it, the first
// message must be the text secure.hello and every later one binary (S003). *out is NULL or a malloc'd
// message to send, with its length and kind. Returns -1 when the connection must be closed.
int adp_receive(adp_t *adp, const unsigned char *data, size_t len, bool binary, int64_t now_ms,
                unsigned char **out, size_t *out_len, bool *out_binary);
// True when an event can be sent now: authenticated, a fresh event challenge, nothing waiting for an ack.
bool adp_event_ready(const adp_t *adp);
// What a person said, as the signed audio event (reverse.md): a WAV of 44 to ADP_MAX_AUDIO bytes. Needs
// the microphone grant and an encrypted connection (a plain home network connection may not carry it), and no open
// streamed talk (S012). opened_by (S013): "wake_phrase", "talk_button", "follow_up", or NULL to leave it out.
// *out is the message to send, encrypted when secure. Returns -1 when it cannot be sent now.
int adp_audio(adp_t *adp, const unsigned char *wav, size_t len, const char *opened_by, unsigned char **out,
              size_t *out_len, bool *out_binary);
// S012 streamed talk, each message encrypted into *out. adp_talk_start sends the signed audio.start (needs
// talk_on, the microphone grant, adp_event_ready() and no open stream); adp_talk_frame one media.frame of 2 to
// ADP_TALK_FRAME bytes of PCM (an even number); adp_talk_end the media.end with "completed", "stopped",
// "revoked" or "hardware_unavailable". Each returns -1 when it cannot be sent.
int adp_talk_start(adp_t *adp, const char *opened_by, unsigned char **out, size_t *out_len);
int adp_talk_frame(adp_t *adp, const unsigned char *pcm, size_t len, unsigned char **out, size_t *out_len);
int adp_talk_end(adp_t *adp, const char *reason, unsigned char **out, size_t *out_len);
// S014: the board finished the oldest pending playback stream, played to the end or not. *out is the signed answer to
// its speaker.stream call ({played}), encrypted. Returns -1 when no call is pending.
int adp_stream_done(adp_t *adp, bool played, unsigned char **out, size_t *out_len);
// S003 key schedule: both direction keys from the X25519 result and the decoded hello and accept bodies.
void adp_secure_keys(const unsigned char shared[32], const unsigned char *hello, size_t hello_len,
                     const unsigned char *accept, size_t accept_len, unsigned char controller_to_device[32],
                     unsigned char device_to_controller[32]);
// Encrypts one message with the next sending counter: ciphertext then 16-byte tag, malloc'd.
int adp_secure_seal(adp_t *adp, const unsigned char *in, size_t len, unsigned char **out, size_t *out_len);

// S010: the end of the JPEG picture that starts at clip[at] (FFD8), or 0 when there is none. An FFD9 inside a marker
// segment (a thumbnail) does not end it, as videoBytes() in packages/sdk/capabilities.mjs reads it.
size_t adp_mjpeg_next(const unsigned char *clip, size_t len, size_t at);
