// Runs the firmware's ADP core on a computer, for tests/esp32-client.test.mjs.
//   adp_host key SEED_HEX                      print the public key
//   adp_host seal SEED_HEX < body              print the signed packet for these exact body bytes
//   adp_host bridge SEED_HEX OWNER_KEY AGENT [display] [camera] [secure]
//       one WebSocket text frame per line on stdin and stdout; display.text goes to stderr; camera answers
//       camera.snapshot with a fixed 300 KiB JPEG-shaped image; activity takes v1 activity events (stderr
//       "ACTIVITY <state>"). With secure
//       (S003), each line is "T <text>" or "B <hex>" for a text or binary message.
//       speaker answers speaker.play (stderr "PLAY <bytes>"); microphone grants the audio event:
//       with secure, the line "A <bytes>" sends a WAV of that size as one (stdout "NOAUDIO" when it cannot).
//       stream offers S012 streamed talk: "S" opens a talk, "F <bytes>" sends a frame of that much PCM, "E <reason>"
//       ends it (stdout "NOTALK" when one cannot be sent); stderr "TALKON 1|0" when the controller turns it on or
//       off and "TALKSTOP" when it stops the open talk.
//       playstream offers S014 speaker.stream (with speaker): stderr "SOPEN <talking>", "SPCM <bytes> <byte sum>",
//       "SEND", "SSTOP"; "K" toggles a person talking, "P <1|0>" finishes the oldest stream (played or not).
//   adp_host x25519 SECRET_HEX                 print the X25519 public key (S003 test vectors)
//   adp_host secure-keys SHARED_HEX HELLO_HEX ACCEPT_HEX   print both direction keys
//   adp_host secure-seal KEY_HEX < text        print the first message sealed with this key, as hex
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>

#include "../main/adp.h"
#include "../main/nets.h"
#include "sodium.h"

static void activity(const char *state, void *user) {
  (void)user;
  fprintf(stderr, "ACTIVITY %s\n", state);
}

static int show(const char *text, void *user) {
  (void)user;
  fprintf(stderr, "SHOW %s\n", text);
  return 0;
}

// SOI, APP0, filler, EOI: enough for the core's signature check, and large enough to need the big-message path
static int snapshot(unsigned char **jpeg, size_t *len, void *user) {
  (void)user;
  *len = 300 * 1024;
  if (!(*jpeg = malloc(*len))) return -1;
  for (size_t i = 0; i < *len; i++) (*jpeg)[i] = (unsigned char)(i * 7);
  memcpy(*jpeg, "\xFF\xD8\xFF\xE0", 4);
  (*jpeg)[*len - 2] = 0xFF;
  (*jpeg)[*len - 1] = 0xD9;
  return 0;
}

static int play(const unsigned char *wav, size_t len, bool *played, void *user) {
  (void)user;
  (void)wav;
  fprintf(stderr, "PLAY %zu\n", len);
  *played = true;
  return 0;
}

// S005 on the host: the board's rules in memory; stderr "NETS" lines show what was stored, passwords included,
// so the test can check the answers never carry them
static adp_nets_t nets;
static int net_add(const char *ssid, const char *password, int *count, void *user) {
  (void)user;
  *count = adp_nets_add(&nets, ssid, password);
  fprintf(stderr, "NETS add %s %s\n", ssid, password);
  return 0;
}
static int net_remove(const char *ssid, bool *removed, int *count, void *user) {
  (void)user;
  *removed = adp_nets_remove(&nets, ssid);
  *count = nets.n;
  return 0;
}
static int net_list(char names[][33], char current[33], char setup[16], void *user) {
  (void)user;
  strcpy(setup, "TEST-CODE");
  for (int i = 0; i < nets.n; i++) strcpy(names[i], nets.e[i].ssid);
  strcpy(current, nets.n ? nets.e[0].ssid : "");
  return nets.n;
}

static int64_t now_ms(void) {
  struct timeval tv;
  gettimeofday(&tv, NULL);
  return (int64_t)tv.tv_sec * 1000 + tv.tv_usec / 1000;
}

static const char *const host_icons[] = {"\xf0\x9f\x8d\x95", "\xe2\x9d\xa4\xef\xb8\x8f"};  // 🍕 ❤️

static const char *const host_animations[] = {"none", "pulse", "bounce", "fade", "shake", "float", "rise"};

static int express(const char *name, float intensity, int duration_ms, const char *look, const char *icon,
                   const char *animation, void *user) {
  fprintf(stderr, "EXPR %s %d %d %s %s %s\n", name, (int)(intensity * 100 + 0.5f), duration_ms, *look ? look : "-",
          *icon ? icon : "-", *animation ? animation : "-");
  return 0;
}

static const char *const host_styles[] = {"fit", "ticker", "number"};

static int styled(const char *text, const char *style, int duration_ms, const char *animation, void *user) {
  fprintf(stderr, "TEXT %s %d %s %s\n", style, duration_ms, *animation ? animation : "-", text);
  return 0;
}

static int picture(const unsigned char *jpeg, size_t len, int duration_ms, const char *animation, void *user) {
  fprintf(stderr, "JPEG %d %s %zu\n", duration_ms, *animation ? animation : "-", len);
  return 0;
}

static int video(unsigned char *clip, size_t len, int fps, bool loop, void *user) {
  int n = 0;
  for (size_t at = 0; at < len; n++) at = adp_mjpeg_next(clip, len, at);
  fprintf(stderr, "VIDEO %d %s %d pictures\n", fps, loop ? "loop" : "once", n);
  free(clip);
  return 0;
}

// S014: the board's side of streamed playback, as lines on stderr
static bool host_talking;
static int stream_open(void *user) {
  fprintf(stderr, "SOPEN %d\n", host_talking);
  return host_talking ? 1 : 0;
}
static bool stream_write(const unsigned char *pcm, size_t len, void *user) {
  unsigned sum = 0;
  for (size_t i = 0; i < len; i++) sum += pcm[i];
  fprintf(stderr, "SPCM %zu %u\n", len, sum);
  return true;
}
static void stream_end(void *user) { fprintf(stderr, "SEND\n"); }
static void stream_stop(void *user) { fprintf(stderr, "SSTOP\n"); }

int main(int argc, char **argv) {
  unsigned char seed[32], pk[32], sk[64];
  size_t n = 0;
  if (sodium_init() < 0 || argc < 3 || sodium_hex2bin(seed, 32, argv[2], strlen(argv[2]), NULL, &n, NULL) || n != 32)
    return 2;
  crypto_sign_seed_keypair(pk, sk, seed);
  // Big enough for a hex binary message of the largest frame
  static char line[2 * (ADP_MAX_FRAME + 16) + 8];
  if (!strcmp(argv[1], "x25519")) {
    unsigned char x[32];
    char key[ADP_KEY];
    crypto_scalarmult_base(x, seed);
    sodium_bin2base64(key, ADP_KEY, x, 32, sodium_base64_VARIANT_URLSAFE_NO_PADDING);
    puts(key);
    return 0;
  }
  if (!strcmp(argv[1], "secure-keys") && argc == 5) {
    size_t hl = strlen(argv[3]) / 2, al = strlen(argv[4]) / 2;
    unsigned char *h = malloc(hl + 1), *a = malloc(al + 1), c2d[32], d2c[32];
    if (!h || !a || sodium_hex2bin(h, hl, argv[3], strlen(argv[3]), NULL, &hl, NULL) ||
        sodium_hex2bin(a, al, argv[4], strlen(argv[4]), NULL, &al, NULL))
      return 2;
    adp_secure_keys(seed, h, hl, a, al, c2d, d2c);
    char hc[65], hd[65];
    printf("%s %s\n", sodium_bin2hex(hc, sizeof hc, c2d, 32), sodium_bin2hex(hd, sizeof hd, d2c, 32));
    free(h);
    free(a);
    return 0;
  }
  if (!strcmp(argv[1], "secure-seal")) {
    adp_t s = {0};
    unsigned char *c;
    size_t clen, len = fread(line, 1, sizeof line, stdin);
    memcpy(s.sec_tx, seed, 32);
    if (adp_secure_seal(&s, (unsigned char *)line, len, &c, &clen)) return 2;
    for (size_t i = 0; i < clen; i++) printf("%02x", c[i]);
    puts("");
    free(c);
    return 0;
  }
  if (!strcmp(argv[1], "key")) {
    char key[ADP_KEY];
    adp_public_key(sk, key);
    puts(key);
    return 0;
  }
  if (!strcmp(argv[1], "seal")) {
    size_t len = fread(line, 1, sizeof line, stdin);
    char *p = adp_seal(sk, line, len);
    puts(p);
    free(p);
    return 0;
  }
  if (strcmp(argv[1], "bridge") || argc < 5) return 2;
  adp_t adp;
  if (adp_init(&adp, sk, argv[3], argv[4], "host")) return 3;
  for (int i = 5; i < argc; i++) {
    if (!strcmp(argv[i], "display")) adp.show_text = show;
    if (!strcmp(argv[i], "camera")) adp.snapshot = snapshot;
    if (!strcmp(argv[i], "activity")) adp.on_activity = activity;
    if (!strcmp(argv[i], "styled")) adp.show_styled = styled, adp.text_styles = host_styles, adp.text_style_count = 3, adp.text_max = 200;
    if (!strcmp(argv[i], "expression")) adp.express = express, adp.icons = host_icons, adp.icon_count = 2;
    if (!strcmp(argv[i], "expression") || !strcmp(argv[i], "styled")) adp.animations = host_animations, adp.animation_count = 7;
    if (!strcmp(argv[i], "secure")) adp.secure = true;
    if (!strcmp(argv[i], "speaker")) adp.play = play;
    if (!strcmp(argv[i], "playstream"))
      adp.stream_open = stream_open, adp.stream_write = stream_write, adp.stream_end = stream_end, adp.stream_stop = stream_stop;
    if (!strcmp(argv[i], "picture")) adp.show_picture = picture, adp.play_video = video, adp.animations = host_animations, adp.animation_count = 7;
    if (!strcmp(argv[i], "microphone")) adp.microphone = true;
    if (!strcmp(argv[i], "stream")) adp.stream_talk = true;
    if (!strcmp(argv[i], "listen")) adp.wake_phrase = "hey bruce";
    // S011: what it is; a batch key (hex seed) with the maker's statement from ADP_BATCH_STATEMENT; a shared serial
    if (!strcmp(argv[i], "about")) adp.about_maker = "Acme", adp.about_model = "Bear 1", adp.about_hardware = "rev B", adp.about_firmware = "1.2.0";
    if (!strncmp(argv[i], "batch=", 6)) {
      static unsigned char batch_sk[64], batch_pk[32], seed[32];
      if (sodium_hex2bin(seed, 32, argv[i] + 6, 64, NULL, NULL, NULL)) return 2;
      crypto_sign_seed_keypair(batch_pk, batch_sk, seed);
      adp.batch_sk = batch_sk, adp.batch_statement = getenv("ADP_BATCH_STATEMENT");
    }
    if (!strcmp(argv[i], "serial")) adp.serial = "SN-0001", adp.share_serial = true;
    if (!strcmp(argv[i], "network")) {
      adp.net_add = net_add;
      adp.net_remove = net_remove;
      adp.net_list = net_list;
    }
  }
  adp_new_session(&adp);
  setvbuf(stdout, NULL, _IOLBF, 0);
  static unsigned char bin[ADP_MAX_FRAME + 16 + 1];
  while (fgets(line, sizeof line, stdin)) {
    size_t len = strcspn(line, "\n");
    const unsigned char *data = (unsigned char *)line;
    bool binary = false;
    if (line[0] == 'A' && line[1] == ' ') {  // the person talked: send a WAV of this many bytes, then what opened it
      line[len] = 0;
      char *rest;
      size_t n = strtoul(line + 2, &rest, 10);
      const char *opened_by = *rest == ' ' ? rest + 1 : NULL;
      unsigned char *wav = calloc(1, n > 44 ? n : 44), *out;
      size_t out_len;
      bool out_binary;
      memcpy(wav, "RIFF", 4);
      memcpy(wav + 8, "WAVE", 4);
      if (adp_audio(&adp, wav, n, opened_by, &out, &out_len, &out_binary)) {
        puts("NOAUDIO");
      } else {
        putchar('B');
        putchar(' ');
        for (size_t i = 0; i < out_len; i++) printf("%02x", out[i]);
        putchar('\n');
        free(out);
      }
      free(wav);
      continue;
    }
    if (line[0] == 'K' && line[1] == '\n') {  // S014: a person starts or stops talking
      host_talking = !host_talking;
      continue;
    }
    if (line[0] == 'P' && line[1] == ' ') {  // S014: the board finished the oldest stream, played to the end (1) or not
      unsigned char *out = NULL;
      size_t out_len = 0;
      if (adp_stream_done(&adp, line[2] == '1', &out, &out_len)) {
        puts("NOSTREAM");
      } else {
        putchar('B');
        putchar(' ');
        for (size_t i = 0; i < out_len; i++) printf("%02x", out[i]);
        putchar('\n');
      }
      free(out);
      continue;
    }
    if ((line[0] == 'S' || line[0] == 'F' || line[0] == 'E') && (line[1] == ' ' || line[1] == '\n')) {  // S012
      line[len] = 0;
      unsigned char *out = NULL, pcm[ADP_TALK_FRAME + 2];
      size_t out_len = 0, n = line[0] == 'F' ? strtoul(line + 2, NULL, 10) : 0;
      for (size_t i = 0; i < sizeof pcm; i++) pcm[i] = (unsigned char)i;
      int rc = line[0] == 'S'   ? adp_talk_start(&adp, line[1] == ' ' ? line + 2 : NULL, &out, &out_len)
               : line[0] == 'F' ? adp_talk_frame(&adp, pcm, n > sizeof pcm ? sizeof pcm : n, &out, &out_len)
                                : adp_talk_end(&adp, line + 2, &out, &out_len);
      if (rc) {
        puts("NOTALK");
      } else {
        putchar('B');
        putchar(' ');
        for (size_t i = 0; i < out_len; i++) printf("%02x", out[i]);
        putchar('\n');
      }
      free(out);
      continue;
    }
    if (adp.secure) {  // "T <text>" or "B <hex>"
      if (len < 2 || line[1] != ' ' || (line[0] != 'T' && line[0] != 'B')) return 1;
      binary = line[0] == 'B';
      data += 2;
      len -= 2;
      if (binary && (sodium_hex2bin(bin, sizeof bin, line + 2, len, NULL, &len, NULL))) return 1;
      if (binary) data = bin;
    }
    unsigned char *out;
    size_t out_len;
    bool out_binary;
    bool was_on = adp.talk_on, was_stopped = adp.talk_stop;
    if (adp_receive(&adp, data, len, binary, now_ms(), &out, &out_len, &out_binary)) return 1;  // the device closes
    if (adp.talk_on != was_on) fprintf(stderr, "TALKON %d\n", adp.talk_on);
    if (adp.talk_stop && !was_stopped) fprintf(stderr, "TALKSTOP\n");
    if (out && !adp.secure) puts((char *)out);
    else if (out && !out_binary) printf("T %.*s\n", (int)out_len, out);
    else if (out) {
      putchar('B');
      putchar(' ');
      for (size_t i = 0; i < out_len; i++) printf("%02x", out[i]);
      putchar('\n');
    }
    free(out);
  }
  return 0;
}
