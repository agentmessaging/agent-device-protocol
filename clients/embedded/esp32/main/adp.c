#include "adp.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "sodium.h"

#define B64 sodium_base64_VARIANT_URLSAFE_NO_PADDING
// protocol/v1.md, Encoding: the signed bytes are this domain, one NUL, then the body.
static const char DOMAIN[] = "ai-maestro-device/1";
#define DOMAIN_LEN (sizeof(DOMAIN))  // includes the NUL

static void nonce(char out[ADP_HEX]) {
  unsigned char b[24];
  randombytes_buf(b, sizeof b);
  sodium_bin2hex(out, ADP_HEX, b, sizeof b);
}

static bool hex48(const cJSON *v) {
  if (!cJSON_IsString(v) || strlen(v->valuestring) != 48) return false;
  for (const char *c = v->valuestring; *c; c++)
    if (!((*c >= '0' && *c <= '9') || (*c >= 'a' && *c <= 'f'))) return false;
  return true;
}

static bool is(const cJSON *v, const char *s) { return cJSON_IsString(v) && !strcmp(v->valuestring, s); }

static const cJSON *field(const cJSON *o, const char *k) { return cJSON_GetObjectItemCaseSensitive(o, k); }

static bool alnum(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'); }

// Same shape as agentAddress() in packages/sdk/index.mjs.
static bool agent_address(const char *a) {
  size_t n = strlen(a);
  const char *at = strchr(a, '@');
  if (!n || n > 254 || !at || !alnum(a[0]) || !alnum(at[1])) return false;
  for (const char *c = a; *c; c++) {
    if (c == at) continue;
    if (!alnum(*c) && *c != '.' && *c != '-' && !(c < at && (*c == '_' || *c == '+'))) return false;
  }
  return true;
}

static int decode_key(const char *key, unsigned char pk[32]) {
  size_t n = 0;
  if (strlen(key) != 43 || sodium_base642bin(pk, 32, key, 43, NULL, &n, NULL, B64) || n != 32) return -1;
  return 0;
}

void adp_public_key(const unsigned char sk[64], char out[ADP_KEY]) {
  sodium_bin2base64(out, ADP_KEY, sk + 32, 32, B64);
}

char *adp_seal(const unsigned char sk[64], const char *body, size_t len) {
  unsigned char sig[crypto_sign_BYTES];
  unsigned char *msg = malloc(DOMAIN_LEN + len);
  size_t blen = sodium_base64_ENCODED_LEN(len, B64), slen = sodium_base64_ENCODED_LEN(sizeof sig, B64);
  char *out = malloc(blen + slen + 32);
  if (!msg || !out) {
    free(msg);
    free(out);
    return NULL;
  }
  memcpy(msg, DOMAIN, DOMAIN_LEN);
  memcpy(msg + DOMAIN_LEN, body, len);
  crypto_sign_detached(sig, NULL, msg, DOMAIN_LEN + len, sk);
  free(msg);
  // base64url needs no JSON escaping
  strcpy(out, "{\"body\":\"");
  char *p = out + strlen(out);
  sodium_bin2base64(p, blen, (const unsigned char *)body, len, B64);
  strcat(p, "\",\"signature\":\"");
  p += strlen(p);
  sodium_bin2base64(p, slen, sig, sizeof sig, B64);
  strcat(p, "\"}");
  return out;
}

static cJSON *seal_obj(adp_t *adp, cJSON *data) {
  char *body = cJSON_PrintUnformatted(data);
  cJSON_Delete(data);
  if (!body) return NULL;
  char *packet = adp_seal(adp->sk, body, strlen(body));
  free(body);
  cJSON *o = packet ? cJSON_Parse(packet) : NULL;
  free(packet);
  return o;
}

// JSON.parse keeps the last of two equal keys and cJSON the first, so a body with one would mean
// different things to this device and to a JS verifier of the same bytes: refuse it.
static bool unique_keys(const cJSON *o) {
  for (const cJSON *a = o ? o->child : NULL; a; a = a->next) {
    if (cJSON_IsObject(o))
      for (const cJSON *b = a->next; b; b = b->next)
        if (!strcmp(a->string, b->string)) return false;
    if ((cJSON_IsObject(a) || cJSON_IsArray(a)) && !unique_keys(a)) return false;
  }
  return true;
}

// The whole body is one JSON value: anything after it but whitespace is a malformed packet.
static cJSON *parse_exact(const char *text, size_t n) {
  const char *end = NULL;
  cJSON *o = cJSON_ParseWithLengthOpts(text, n, &end, false);
  if (o && end)
    while (end < text + n && (*end == ' ' || *end == '\t' || *end == '\n' || *end == '\r')) end++;
  if (!o || end != text + n || !unique_keys(o)) {
    cJSON_Delete(o);
    return NULL;
  }
  return o;
}

// Verifies the body bytes before parsing them. Returns NULL on any failure. With raw, also a malloc'd
// copy of the verified body bytes (the S003 transcript needs them exactly).
static cJSON *open_packet_raw(const cJSON *packet, const unsigned char pk[32], unsigned char **raw, size_t *raw_len) {
  const cJSON *b = field(packet, "body"), *s = field(packet, "signature");
  if (!cJSON_IsString(b) || !cJSON_IsString(s)) return NULL;
  size_t blen = strlen(b->valuestring), n = 0, slen = 0;
  unsigned char sig[crypto_sign_BYTES + 1];
  if (sodium_base642bin(sig, sizeof sig, s->valuestring, strlen(s->valuestring), NULL, &slen, NULL, B64) ||
      slen != crypto_sign_BYTES)
    return NULL;
  unsigned char *msg = malloc(DOMAIN_LEN + blen + 1);
  if (!msg) return NULL;
  memcpy(msg, DOMAIN, DOMAIN_LEN);
  cJSON *out = NULL;
  if (!sodium_base642bin(msg + DOMAIN_LEN, blen, b->valuestring, blen, NULL, &n, NULL, B64) &&
      !crypto_sign_verify_detached(sig, msg, DOMAIN_LEN + n, pk))
    out = parse_exact((const char *)msg + DOMAIN_LEN, n);
  if (out && raw) {
    *raw = malloc(n ? n : 1);
    *raw_len = n;
    if (*raw) memcpy(*raw, msg + DOMAIN_LEN, n);
    else {
      cJSON_Delete(out);
      out = NULL;
    }
  }
  free(msg);
  return out;
}

static cJSON *open_packet(const cJSON *packet, const unsigned char pk[32]) { return open_packet_raw(packet, pk, NULL, NULL); }

int adp_init(adp_t *adp, const unsigned char sk[64], const char *owner_key, const char *agent,
             const char *platform) {
  memset(adp, 0, sizeof *adp);
  if (decode_key(owner_key, adp->owner_pk) || !agent_address(agent)) return -1;
  memcpy(adp->sk, sk, 64);
  adp_public_key(sk, adp->key);
  strcpy(adp->owner_key, owner_key);
  strcpy(adp->agent, agent);
  adp->platform = platform;
  nonce(adp->boot_id);
  // shortcut: ownership comes from build config, so the revision changes only per boot; derive it from
  // stored config if this client ever supports locally approved transfers.
  nonce(adp->revision);
  return 0;
}

void adp_new_session(adp_t *adp) {
  adp->state = 0;
  adp->sec_state = 0;
  adp->sec_tx_n = adp->sec_rx_n = 0;
  adp->event_challenge[0] = adp->event_id[0] = 0;
  adp->talk_on = adp->talk_stop = false;  // S012: streaming is per connection; a broken talk is lost
  adp->talk_id[0] = 0;
  adp->play_n = 0;  // S014: a pending stream is lost with its connection
  adp->play_open = false;
  sodium_memzero(adp->sec_tx, sizeof adp->sec_tx);
  sodium_memzero(adp->sec_rx, sizeof adp->sec_rx);
}

static cJSON *error_body(const char *e) {
  cJSON *o = cJSON_CreateObject();
  cJSON_AddStringToObject(o, "error", e);
  return o;
}

static cJSON *schema(const char *text_key) {
  cJSON *s = cJSON_CreateObject(), *props = cJSON_CreateObject(), *req = cJSON_CreateArray();
  cJSON_AddStringToObject(s, "type", "object");
  if (text_key) {
    cJSON *p = cJSON_AddObjectToObject(props, text_key);
    cJSON_AddStringToObject(p, "type", "string");
    cJSON_AddNumberToObject(p, "maxLength", 4096);
    cJSON_AddItemToArray(req, cJSON_CreateString(text_key));
  }
  cJSON_AddItemToObject(s, "properties", props);
  cJSON_AddItemToObject(s, "required", req);
  cJSON_AddFalseToObject(s, "additionalProperties");
  return s;
}

static cJSON *definition(const char *activation, const char *text_key) {
  cJSON *d = cJSON_CreateObject();
  cJSON_AddStringToObject(d, "activation", activation);
  cJSON_AddItemToObject(d, "args", schema(text_key));
  return d;
}

const char *const adp_expressions[16] = {"neutral", "happy", "laughing", "excited", "love", "shy", "wink", "surprised",
                                         "curious", "confused", "skeptical", "sad", "scared", "angry", "sleepy", "bored"};
const char *const adp_looks[5] = {"center", "left", "right", "up", "down"};

static int index_of(const char *const *list, int n, const char *v) {
  for (int i = 0; i < n; i++)
    if (!strcmp(list[i], v)) return i;
  return -1;
}

// S009: the device's animations as the enum of animation, when it has any
static void add_animation(const adp_t *adp, cJSON *d) {
  if (adp->animation_count <= 0) return;
  cJSON *p = cJSON_AddObjectToObject(cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(d, "args"), "properties"), "animation");
  cJSON_AddStringToObject(p, "type", "string");
  cJSON_AddItemToObject(p, "enum", cJSON_CreateStringArray(adp->animations, adp->animation_count));
  cJSON_AddNumberToObject(p, "maxLength", 8);
}

static bool valid_animation(const adp_t *adp, const cJSON *k) {
  return cJSON_IsString(k) && index_of(adp->animations, adp->animation_count, k->valuestring) >= 0;
}

// The same definition as builtinCapabilities["display.expression"] in packages/sdk/capabilities.mjs, with the
// device's own lists: the expression names and, when it has any, its icons (at most 128)
static cJSON *expression_definition(const adp_t *adp) {
  cJSON *d = cJSON_Parse("{\"activation\":\"active\",\"args\":{\"type\":\"object\",\"properties\":{"
                         "\"expression\":{\"type\":\"string\",\"maxLength\":16},"
                         "\"intensity\":{\"type\":\"number\",\"minimum\":0,\"maximum\":1},"
                         "\"durationMs\":{\"type\":\"integer\",\"minimum\":0,\"maximum\":600000},"
                         "\"look\":{\"type\":\"string\",\"maxLength\":8},"
                         "\"icon\":{\"type\":\"string\",\"maxLength\":32}},"
                         "\"required\":[\"expression\"],\"additionalProperties\":false}}");
  cJSON *props = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(d, "args"), "properties");
  cJSON_AddItemToObject(cJSON_GetObjectItemCaseSensitive(props, "expression"), "enum", cJSON_CreateStringArray(adp_expressions, 16));
  cJSON_AddItemToObject(cJSON_GetObjectItemCaseSensitive(props, "look"), "enum", cJSON_CreateStringArray(adp_looks, 5));
  if (adp->icon_count > 0)
    cJSON_AddItemToObject(cJSON_GetObjectItemCaseSensitive(props, "icon"), "enum",
                          cJSON_CreateStringArray(adp->icons, adp->icon_count > 128 ? 128 : adp->icon_count));
  add_animation(adp, d);
  return d;
}

static bool valid_expression(const adp_t *adp, const cJSON *args) {
  if (!cJSON_IsObject(args)) return false;
  const cJSON *k;
  cJSON_ArrayForEach(k, args) {
    if (!strcmp(k->string, "expression")) {
      if (!cJSON_IsString(k) || index_of(adp_expressions, 16, k->valuestring) < 0) return false;
    } else if (!strcmp(k->string, "intensity")) {
      if (!cJSON_IsNumber(k) || k->valuedouble < 0 || k->valuedouble > 1) return false;
    } else if (!strcmp(k->string, "durationMs")) {
      if (!cJSON_IsNumber(k) || k->valuedouble != (double)(int)k->valuedouble || k->valuedouble < 0 || k->valuedouble > 600000)
        return false;
    } else if (!strcmp(k->string, "look")) {
      if (!cJSON_IsString(k) || index_of(adp_looks, 5, k->valuestring) < 0) return false;
    } else if (!strcmp(k->string, "icon")) {
      if (!cJSON_IsString(k) || index_of(adp->icons, adp->icon_count > 128 ? 128 : adp->icon_count, k->valuestring) < 0)
        return false;
    } else if (!strcmp(k->string, "animation")) {
      if (!valid_animation(adp, k)) return false;
    } else {
      return false;
    }
  }
  return cJSON_IsString(cJSON_GetObjectItemCaseSensitive(args, "expression"));
}

// S010: builtinCapabilities["display.image"] for a face that decodes JPEG only, and display.video
static cJSON *picture_definition(const adp_t *adp) {
  cJSON *d = cJSON_Parse("{\"activation\":\"active\",\"args\":{\"type\":\"object\",\"properties\":{"
                         "\"mime\":{\"type\":\"string\",\"enum\":[\"image/jpeg\"],\"maxLength\":16},"
                         "\"data\":{\"type\":\"string\",\"maxLength\":349528},"
                         "\"durationMs\":{\"type\":\"integer\",\"minimum\":0,\"maximum\":600000}},"
                         "\"required\":[\"mime\",\"data\"],\"additionalProperties\":false}}");
  add_animation(adp, d);
  return d;
}

static const char VIDEO_DEFINITION[] =
    "{\"activation\":\"active\",\"args\":{\"type\":\"object\",\"properties\":{"
    "\"mime\":{\"type\":\"string\",\"enum\":[\"video/x-motion-jpeg\"],\"maxLength\":24},"
    "\"data\":{\"type\":\"string\",\"maxLength\":1398104},"
    "\"fps\":{\"type\":\"integer\",\"minimum\":1,\"maximum\":30},"
    "\"loop\":{\"type\":\"boolean\"}},"
    "\"required\":[\"mime\",\"data\",\"fps\"],\"additionalProperties\":false}}";

static bool whole(const cJSON *k, int lo, int hi) {
  return cJSON_IsNumber(k) && k->valuedouble == (double)(int)k->valuedouble && k->valuedouble >= lo && k->valuedouble <= hi;
}

static bool valid_picture(const adp_t *adp, const cJSON *args) {
  if (!cJSON_IsObject(args)) return false;
  const cJSON *k;
  cJSON_ArrayForEach(k, args) {
    if (!strcmp(k->string, "mime")) {
      if (!cJSON_IsString(k) || strcmp(k->valuestring, "image/jpeg")) return false;
    } else if (!strcmp(k->string, "data")) {
      if (!cJSON_IsString(k) || strlen(k->valuestring) > 349528) return false;
    } else if (!strcmp(k->string, "durationMs")) {
      if (!whole(k, 0, 600000)) return false;
    } else if (!strcmp(k->string, "animation")) {
      if (!valid_animation(adp, k)) return false;
    } else {
      return false;
    }
  }
  return cJSON_GetObjectItemCaseSensitive(args, "mime") && cJSON_GetObjectItemCaseSensitive(args, "data");
}

static bool valid_video(const cJSON *args) {
  if (!cJSON_IsObject(args)) return false;
  const cJSON *k;
  cJSON_ArrayForEach(k, args) {
    if (!strcmp(k->string, "mime")) {
      if (!cJSON_IsString(k) || strcmp(k->valuestring, "video/x-motion-jpeg")) return false;
    } else if (!strcmp(k->string, "data")) {
      if (!cJSON_IsString(k) || strlen(k->valuestring) > 1398104) return false;
    } else if (!strcmp(k->string, "fps")) {
      if (!whole(k, 1, 30)) return false;
    } else if (!strcmp(k->string, "loop")) {
      if (!cJSON_IsBool(k)) return false;
    } else {
      return false;
    }
  }
  return cJSON_GetObjectItemCaseSensitive(args, "mime") && cJSON_GetObjectItemCaseSensitive(args, "data") &&
         cJSON_GetObjectItemCaseSensitive(args, "fps");
}

size_t adp_mjpeg_next(const unsigned char *b, size_t len, size_t at) {
  if (at + 1 >= len || b[at] != 0xff || b[at + 1] != 0xd8) return 0;
  for (size_t i = at + 2; i + 1 < len; i++) {
    if (b[i] != 0xff) continue;
    unsigned m = b[i + 1];
    if (m == 0xd9) return i + 2;
    if (m == 0 || m == 1 || m == 0xff || (m >= 0xd0 && m <= 0xd7)) continue;  // stuffing, padding, restarts
    if (i + 3 < len) i += 1 + ((size_t)b[i + 2] << 8 | b[i + 3]);  // a segment with its length
  }
  return 0;
}

// S008: builtinCapabilities["display.text"] in packages/sdk/capabilities.mjs, with this device's styles and bound
static cJSON *styled_definition(const adp_t *adp) {
  cJSON *d = cJSON_Parse("{\"activation\":\"active\",\"args\":{\"type\":\"object\",\"properties\":{"
                         "\"text\":{\"type\":\"string\"},"
                         "\"style\":{\"type\":\"string\",\"maxLength\":8},"
                         "\"durationMs\":{\"type\":\"integer\",\"minimum\":0,\"maximum\":600000}},"
                         "\"required\":[\"text\"],\"additionalProperties\":false}}");
  cJSON *props = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(d, "args"), "properties");
  cJSON_AddNumberToObject(cJSON_GetObjectItemCaseSensitive(props, "text"), "maxLength", adp->text_max);
  cJSON_AddItemToObject(cJSON_GetObjectItemCaseSensitive(props, "style"), "enum",
                        cJSON_CreateStringArray(adp->text_styles, adp->text_style_count));
  add_animation(adp, d);
  return d;
}

static bool valid_styled(const adp_t *adp, const cJSON *args) {
  if (!cJSON_IsObject(args)) return false;
  const cJSON *k;
  cJSON_ArrayForEach(k, args) {
    if (!strcmp(k->string, "text")) {
      if (!cJSON_IsString(k) || strlen(k->valuestring) > (size_t)adp->text_max) return false;
    } else if (!strcmp(k->string, "style")) {
      if (!cJSON_IsString(k) || index_of(adp->text_styles, adp->text_style_count, k->valuestring) < 0) return false;
    } else if (!strcmp(k->string, "durationMs")) {
      if (!cJSON_IsNumber(k) || k->valuedouble != (double)(int)k->valuedouble || k->valuedouble < 0 || k->valuedouble > 600000)
        return false;
    } else if (!strcmp(k->string, "animation")) {
      if (!valid_animation(adp, k)) return false;
    } else {
      return false;
    }
  }
  return cJSON_IsString(cJSON_GetObjectItemCaseSensitive(args, "text"));
}

// Wi-Fi passwords cross only an encrypted connection (S005)
static bool has_networks(const adp_t *adp) { return adp->secure && adp->net_add && adp->net_remove && adp->net_list; }

// S012: streamed talk needs the microphone grant and the encrypted connection
static bool has_talk(const adp_t *adp) { return adp->stream_talk && adp->microphone && adp->secure; }
// S014: streamed playback needs the speaker grant and the encrypted connection
static bool has_stream(const adp_t *adp) {
  return adp->play && adp->stream_open && adp->stream_write && adp->stream_end && adp->stream_stop && adp->secure;
}
static const char STREAM_DEFINITION[] =
    "{\"activation\":\"active\",\"args\":{\"type\":\"object\",\"properties\":{"
    "\"format\":{\"type\":\"string\",\"enum\":[\"" ADP_TALK_FORMAT "\"],\"maxLength\":64}},"
    "\"required\":[\"format\"],\"additionalProperties\":false}}";
static const char TALK_DEFINITION[] =
    "{\"activation\":\"any\",\"args\":{\"type\":\"object\",\"properties\":{"
    "\"enabled\":{\"type\":\"boolean\"},"
    "\"format\":{\"type\":\"string\",\"enum\":[\"" ADP_TALK_FORMAT "\"],\"maxLength\":64}},"
    "\"required\":[\"enabled\"],\"additionalProperties\":false}}";

// S011: what the device is, the maker's proof that it is genuine (bound to this device, controller and challenge),
// and the serial while the owner shares it. A missing part is left out, never an error.
static void identity_fields(adp_t *adp, cJSON *r) {
  if (adp->about_maker && adp->about_model) {
    cJSON *a = cJSON_AddObjectToObject(r, "about");
    cJSON_AddStringToObject(a, "maker", adp->about_maker);
    cJSON_AddStringToObject(a, "model", adp->about_model);
    if (adp->about_hardware) cJSON_AddStringToObject(a, "hardware", adp->about_hardware);
    if (adp->about_firmware) cJSON_AddStringToObject(a, "firmware", adp->about_firmware);
  }
  const cJSON *ch = cJSON_GetObjectItemCaseSensitive(r, "challenge");
  cJSON *statement = adp->batch_sk && adp->batch_statement && cJSON_IsString(ch) ? cJSON_Parse(adp->batch_statement) : NULL;
  if (statement) {
    cJSON *p = cJSON_CreateObject();
    cJSON_AddStringToObject(p, "type", "genuine");
    cJSON_AddNumberToObject(p, "version", 1);
    cJSON_AddStringToObject(p, "deviceKey", adp->key);
    cJSON_AddStringToObject(p, "controllerKey", adp->owner_key);
    cJSON_AddStringToObject(p, "challenge", ch->valuestring);
    char *body = cJSON_PrintUnformatted(p);
    cJSON_Delete(p);
    char *packet = body ? adp_seal(adp->batch_sk, body, strlen(body)) : NULL;
    free(body);
    cJSON *proof = packet ? cJSON_Parse(packet) : NULL;
    free(packet);
    if (proof) {
      cJSON *g = cJSON_AddObjectToObject(r, "genuine");
      cJSON_AddItemToObject(g, "statement", statement);
      cJSON_AddItemToObject(g, "proof", proof);
    } else {
      cJSON_Delete(statement);
    }
  }
  if (adp->serial && adp->share_serial) cJSON_AddStringToObject(r, "serial", adp->serial);
}

static cJSON *registration(adp_t *adp, cJSON *r) {
  identity_fields(adp, r);
  cJSON *caps = cJSON_CreateArray(), *defs = cJSON_CreateObject(), *perm = cJSON_CreateObject();
  cJSON_AddStringToObject(r, "type", "register");
  cJSON_AddNumberToObject(r, "version", 1);
  cJSON_AddStringToObject(r, "bootId", adp->boot_id);
  cJSON_AddStringToObject(r, "revision", adp->revision);
  cJSON_AddStringToObject(r, "assignedAgent", adp->agent);
  if (adp->on_activity) cJSON_AddItemToArray(cJSON_AddArrayToObject(r, "events"), cJSON_CreateString("activity"));
  cJSON_AddItemToArray(caps, cJSON_CreateString("device.health"));
  cJSON_AddItemToObject(defs, "device.health", definition("any", NULL));
  if (adp->show_text || adp->show_styled) {
    cJSON_AddItemToArray(caps, cJSON_CreateString("display.text"));
    cJSON_AddItemToObject(defs, "display.text", adp->show_styled ? styled_definition(adp) : definition("active", "text"));
    cJSON_AddTrueToObject(perm, "display.text");
  }
  if (adp->express) {
    cJSON_AddItemToArray(caps, cJSON_CreateString("display.expression"));
    cJSON_AddItemToObject(defs, "display.expression", expression_definition(adp));
    cJSON_AddTrueToObject(perm, "display.expression");
  }
  if (adp->snapshot) {
    cJSON_AddItemToArray(caps, cJSON_CreateString("camera.snapshot"));
    cJSON_AddItemToObject(defs, "camera.snapshot", definition("active", NULL));
    cJSON_AddTrueToObject(perm, "camera");
  }
  if (adp->show_picture) {
    cJSON_AddItemToArray(caps, cJSON_CreateString("display.image"));
    cJSON_AddItemToObject(defs, "display.image", picture_definition(adp));
    cJSON_AddTrueToObject(perm, "display.image");
  }
  if (adp->play_video) {
    cJSON_AddItemToArray(caps, cJSON_CreateString("display.video"));
    cJSON_AddItemToObject(defs, "display.video", cJSON_Parse(VIDEO_DEFINITION));
    cJSON_AddTrueToObject(perm, "display.video");
  }
  if (adp->play) {
    // capabilities.md: mime audio/wav, standard base64 data of at most 384 KiB decoded
    cJSON *d = cJSON_Parse("{\"activation\":\"active\",\"args\":{\"type\":\"object\",\"properties\":{"
                           "\"mime\":{\"type\":\"string\",\"enum\":[\"audio/wav\"],\"maxLength\":16},"
                           "\"data\":{\"type\":\"string\",\"maxLength\":524288}},"
                           "\"required\":[\"mime\",\"data\"],\"additionalProperties\":false}}");
    cJSON_AddItemToArray(caps, cJSON_CreateString("speaker.play"));
    cJSON_AddItemToObject(defs, "speaker.play", d);
    cJSON_AddTrueToObject(perm, "speaker.play");
  }
  if (has_stream(adp)) {
    cJSON_AddItemToArray(caps, cJSON_CreateString("speaker.stream"));
    cJSON_AddItemToObject(defs, "speaker.stream", cJSON_Parse(STREAM_DEFINITION));
    cJSON_AddTrueToObject(perm, "speaker.stream");
  }
  if (has_networks(adp)) {  // S005: flat arguments, passwords only ever sent to the board
    static const char *net[][2] = {
        {"network.add", "{\"activation\":\"any\",\"args\":{\"type\":\"object\",\"properties\":{"
                        "\"ssid\":{\"type\":\"string\",\"maxLength\":32},\"password\":{\"type\":\"string\",\"maxLength\":63}},"
                        "\"required\":[\"ssid\",\"password\"],\"additionalProperties\":false}}"},
        {"network.remove", "{\"activation\":\"any\",\"args\":{\"type\":\"object\",\"properties\":{"
                           "\"ssid\":{\"type\":\"string\",\"maxLength\":32}},\"required\":[\"ssid\"],\"additionalProperties\":false}}"},
        {"network.list", NULL}};
    for (int i = 0; i < 3; i++) {
      cJSON_AddItemToArray(caps, cJSON_CreateString(net[i][0]));
      cJSON_AddItemToObject(defs, net[i][0], net[i][1] ? cJSON_Parse(net[i][1]) : definition("any", NULL));
    }
    cJSON_AddTrueToObject(perm, "network");
  }
  if (has_talk(adp)) {
    cJSON_AddItemToArray(caps, cJSON_CreateString("audio.stream"));
    cJSON_AddItemToObject(defs, "audio.stream", cJSON_Parse(TALK_DEFINITION));
  }
  if (adp->microphone) cJSON_AddTrueToObject(perm, "microphone");
  if (adp->microphone && adp->wake_phrase) {  // S004: tells the agent what people say; grants nothing
    cJSON_AddTrueToObject(perm, "listen");
    cJSON_AddStringToObject(r, "wakePhrase", adp->wake_phrase);
  }
  cJSON_AddItemToObject(r, "capabilities", caps);
  cJSON_AddItemToObject(r, "capabilityDefinitions", defs);
  cJSON_AddItemToObject(r, "streams", cJSON_CreateArray());
  cJSON_AddItemToObject(r, "mediaFormats", cJSON_CreateObject());
  cJSON_AddItemToObject(r, "permissions", perm);
  return r;
}

// The argument checks of validateArguments() for the capabilities this client has. Omitted args mean {}.
static bool valid_args(const adp_t *adp, const char *capability, const cJSON *args) {
  bool text_cap = !strcmp(capability, "display.text");
  if (!strcmp(capability, "display.expression")) return valid_expression(adp, args);
  if (!strcmp(capability, "display.image")) return valid_picture(adp, args);
  if (!strcmp(capability, "display.video")) return valid_video(args);
  if (text_cap && adp->show_styled) return valid_styled(adp, args);
  if (!strcmp(capability, "network.add") || !strcmp(capability, "network.remove")) {
    bool add = capability[8] == 'a';
    const cJSON *ssid = field(args, "ssid"), *pw = field(args, "password");
    return cJSON_IsObject(args) && cJSON_GetArraySize(args) == (add ? 2 : 1) && cJSON_IsString(ssid) &&
           *ssid->valuestring && strlen(ssid->valuestring) <= 32 &&
           (!add || (cJSON_IsString(pw) && strlen(pw->valuestring) <= 63));
  }
  if (!strcmp(capability, "audio.stream")) {  // enabled, and the one format to turn it on
    const cJSON *on = field(args, "enabled"), *format = field(args, "format");
    return cJSON_IsObject(args) && cJSON_IsBool(on) && cJSON_GetArraySize(args) == (format ? 2 : 1) &&
           (format ? is(format, ADP_TALK_FORMAT) : !cJSON_IsTrue(on));
  }
  if (!strcmp(capability, "speaker.stream"))
    return cJSON_IsObject(args) && cJSON_GetArraySize(args) == 1 && is(field(args, "format"), ADP_TALK_FORMAT);
  if (!strcmp(capability, "speaker.play")) {
    const cJSON *mime = field(args, "mime"), *data = field(args, "data");
    return cJSON_IsObject(args) && cJSON_GetArraySize(args) == 2 && is(mime, "audio/wav") && cJSON_IsString(data) &&
           strlen(data->valuestring) <= 524288;
  }
  if (!args) return !text_cap;
  if (!cJSON_IsObject(args)) return false;
  int n = cJSON_GetArraySize(args);
  if (!text_cap) return n == 0;
  const cJSON *text = field(args, "text");
  return n == 1 && cJSON_IsString(text) && strlen(text->valuestring) <= 4096;
}

// Standard base64 WAV with the RIFF/WAVE signature, as audioBytes() in packages/sdk/capabilities.mjs checks it:
// it must decode exactly (no whitespace or trailing bytes) to 44..max bytes.
static unsigned char *base64_bytes(const char *b64, size_t max, size_t *len) {
  size_t n = strlen(b64), cap = n / 4 * 3, got = 0;
  const char *end = NULL;
  unsigned char *out = cap ? malloc(cap) : NULL;
  if (!out || sodium_base642bin(out, cap, b64, n, NULL, &got, &end, sodium_base64_VARIANT_ORIGINAL) || end != b64 + n ||
      !got || got > max) {
    free(out);
    return NULL;
  }
  *len = got;
  return out;
}

static unsigned char *wav_bytes(const char *b64, size_t max, size_t *len) {
  unsigned char *wav = base64_bytes(b64, max, len);
  if (wav && (*len < 44 || memcmp(wav, "RIFF", 4) || memcmp(wav + 8, "WAVE", 4))) free(wav), wav = NULL;
  return wav;
}

static void invalid(cJSON *r) {
  cJSON_AddFalseToObject(r, "ok");
  cJSON_AddStringToObject(r, "error", "invalid_arguments");
}

static void shown(cJSON *r, bool yes) {
  cJSON_AddTrueToObject(r, "ok");
  cJSON_AddBoolToObject(cJSON_AddObjectToObject(r, "value"), "shown", yes);
}

// S010: one whole JPEG, as imageBytes() checks it
static void picture_result(adp_t *adp, const cJSON *args, cJSON *r) {
  size_t len = 0;
  unsigned char *jpeg = base64_bytes(field(args, "data")->valuestring, ADP_MAX_PICTURE, &len);
  const cJSON *ms = field(args, "durationMs"), *anim = field(args, "animation");
  if (!jpeg || len < 4 || jpeg[0] != 0xff || jpeg[1] != 0xd8 || jpeg[len - 2] != 0xff || jpeg[len - 1] != 0xd9)
    invalid(r);
  else
    shown(r, !adp->show_picture(jpeg, len, ms ? (int)ms->valuedouble : 4000, anim ? anim->valuestring : "", adp->user));
  free(jpeg);
}

// S010: JPEG pictures one after another, nothing between, at most ADP_MAX_VIDEO_FRAMES
static void video_result(adp_t *adp, const cJSON *args, cJSON *r) {
  size_t len = 0, at = 0;
  int n = 0;
  unsigned char *clip = base64_bytes(field(args, "data")->valuestring, ADP_MAX_VIDEO, &len);
  while (clip && at < len && n <= ADP_MAX_VIDEO_FRAMES) {
    size_t end = adp_mjpeg_next(clip, len, at);
    if (!end) break;
    at = end, n++;
  }
  if (!clip || at != len || n > ADP_MAX_VIDEO_FRAMES) {
    free(clip);
    invalid(r);
    return;
  }
  const cJSON *loop = field(args, "loop");
  shown(r, !adp->play_video(clip, len, (int)field(args, "fps")->valuedouble, cJSON_IsTrue(loop), adp->user));
}

static void play_result(adp_t *adp, const cJSON *args, cJSON *r) {
  size_t len = 0;
  unsigned char *wav = wav_bytes(field(args, "data")->valuestring, ADP_MAX_PLAY, &len);
  bool played = false;
  if (!wav) {
    cJSON_AddFalseToObject(r, "ok");
    cJSON_AddStringToObject(r, "error", "invalid_arguments");
  } else if (adp->play_n) {  // S014: not while a stream is pending; the board answers streams on this task
    cJSON_AddFalseToObject(r, "ok");
    cJSON_AddStringToObject(r, "error", "denied");
  } else if (adp->play(wav, len, &played, adp->user)) {
    cJSON_AddFalseToObject(r, "ok");
    cJSON_AddStringToObject(r, "error", "hardware_unavailable");
  } else {
    cJSON_AddTrueToObject(r, "ok");
    cJSON_AddBoolToObject(cJSON_AddObjectToObject(r, "value"), "played", played);
  }
  free(wav);
}

// S014: opens a playback stream. Its answer comes when it played or stopped (adp_stream_done), unless refused now.
static void stream_result(adp_t *adp, const cJSON *msg, cJSON *r) {
  int rc = adp->play_open || adp->play_n >= ADP_PLAY_PENDING || !adp->rpc_id ? 2 : adp->stream_open(adp->user);
  if (rc == 0) {
    strcpy(adp->pend[adp->play_n].id, field(msg, "id")->valuestring);
    strcpy(adp->pend[adp->play_n].challenge, field(msg, "challenge")->valuestring);
    strcpy(adp->pend[adp->play_n].rpc, adp->rpc_id);
    adp->play_n++;
    adp->play_open = true;
    adp->play_seq = adp->play_bytes = 0;
    adp->rpc_deferred = true;
  } else if (rc == 1) {  // a person is talking, as speaker.play
    cJSON_AddTrueToObject(r, "ok");
    cJSON_AddFalseToObject(cJSON_AddObjectToObject(r, "value"), "played");
  } else {
    cJSON_AddFalseToObject(r, "ok");
    cJSON_AddStringToObject(r, "error", rc == 2 ? "denied" : "hardware_unavailable");
  }
}

// {mime:"image/jpeg",data:"<standard base64>"} as protocol/v1.md defines it, or hardware_unavailable
static void snapshot_result(adp_t *adp, cJSON *r) {
  unsigned char *jpeg = NULL;
  size_t len = 0;
  char *b64 = NULL;
  bool ok = !adp->snapshot(&jpeg, &len, adp->user) && jpeg && len >= 4 && len <= ADP_MAX_SNAPSHOT &&
            jpeg[0] == 0xFF && jpeg[1] == 0xD8 && jpeg[2] == 0xFF;
  size_t b64_len = ok ? sodium_base64_ENCODED_LEN(len, sodium_base64_VARIANT_ORIGINAL) : 0;
  if (ok && (b64 = malloc(b64_len))) sodium_bin2base64(b64, b64_len, jpeg, len, sodium_base64_VARIANT_ORIGINAL);
  free(jpeg);
  cJSON *v = b64 ? cJSON_CreateObject() : NULL;
  if (v && cJSON_AddStringToObject(v, "mime", "image/jpeg") && cJSON_AddStringToObject(v, "data", b64)) {
    cJSON_AddTrueToObject(r, "ok");
    cJSON_AddItemToObject(r, "value", v);
  } else {
    cJSON_Delete(v);
    cJSON_AddFalseToObject(r, "ok");
    cJSON_AddStringToObject(r, "error", "hardware_unavailable");
  }
  free(b64);
}

// network.add, network.remove, network.list (S005). The answer never holds a password.
static void network_result(adp_t *adp, const char *action, const cJSON *args, cJSON *r) {
  int count = 0, rc;
  bool removed = false;
  char names[ADP_NETWORKS][33], current[33] = "", setup[16] = "";
  if (!strcmp(action, "add"))
    rc = adp->net_add(field(args, "ssid")->valuestring, field(args, "password")->valuestring, &count, adp->user);
  else if (!strcmp(action, "remove"))
    rc = adp->net_remove(field(args, "ssid")->valuestring, &removed, &count, adp->user);
  else
    rc = count = adp->net_list(names, current, setup, adp->user);
  if (rc < 0 || count > ADP_NETWORKS) {
    cJSON_AddFalseToObject(r, "ok");
    cJSON_AddStringToObject(r, "error", "hardware_unavailable");
    return;
  }
  cJSON_AddTrueToObject(r, "ok");
  cJSON *v = cJSON_AddObjectToObject(r, "value");
  if (!strcmp(action, "list")) {
    cJSON *list = cJSON_AddArrayToObject(v, "networks");
    for (int i = 0; i < count; i++) {
      cJSON *n = cJSON_CreateObject();
      cJSON_AddStringToObject(n, "ssid", names[i]);
      cJSON_AddItemToArray(list, n);
    }
    if (*current)
      cJSON_AddStringToObject(v, "current", current);
    else
      cJSON_AddNullToObject(v, "current");
    if (*setup) cJSON_AddStringToObject(v, "setupCode", setup);  // only ever over the encrypted connection
    sodium_memzero(setup, sizeof setup);
    return;
  }
  if (*action == 'a')
    cJSON_AddTrueToObject(v, "stored");
  else
    cJSON_AddBoolToObject(v, "removed", removed);
  cJSON_AddNumberToObject(v, "count", count);
}

static cJSON *invoke(adp_t *adp, const cJSON *msg, cJSON *r) {
  static const char *allowed[] = {"to", "id", "challenge", "type", "capability", "args"};
  const cJSON *cap = field(msg, "capability"), *args = field(msg, "args"), *k;
  bool ok = cJSON_IsString(cap) &&
            (!strcmp(cap->valuestring, "device.health") || ((adp->show_text || adp->show_styled) && !strcmp(cap->valuestring, "display.text")) ||
             (adp->snapshot && !strcmp(cap->valuestring, "camera.snapshot")) ||
             (adp->play && !strcmp(cap->valuestring, "speaker.play")) ||
             (has_stream(adp) && !strcmp(cap->valuestring, "speaker.stream")) ||
             (adp->express && !strcmp(cap->valuestring, "display.expression")) ||
             (has_talk(adp) && !strcmp(cap->valuestring, "audio.stream")) ||
             (adp->show_picture && !strcmp(cap->valuestring, "display.image")) ||
             (adp->play_video && !strcmp(cap->valuestring, "display.video")) ||
             (has_networks(adp) && (!strcmp(cap->valuestring, "network.add") || !strcmp(cap->valuestring, "network.remove") ||
                                    !strcmp(cap->valuestring, "network.list"))));
  cJSON_ArrayForEach(k, msg) {
    bool known = false;
    for (size_t i = 0; i < sizeof allowed / sizeof *allowed; i++) known |= !strcmp(k->string, allowed[i]);
    ok &= known;
  }
  cJSON_AddStringToObject(r, "type", "result");
  if (!ok) {
    cJSON_AddFalseToObject(r, "ok");
    cJSON_AddStringToObject(r, "error", "denied");
  } else if (!valid_args(adp, cap->valuestring, args)) {
    cJSON_AddFalseToObject(r, "ok");
    cJSON_AddStringToObject(r, "error", "invalid_arguments");
  } else if (!strcmp(cap->valuestring, "device.health")) {
    cJSON_AddTrueToObject(r, "ok");
    cJSON *v = cJSON_AddObjectToObject(r, "value");
    cJSON_AddStringToObject(v, "status", "ok");
    cJSON_AddStringToObject(v, "platform", adp->platform);
  } else if (!strcmp(cap->valuestring, "camera.snapshot")) {
    snapshot_result(adp, r);
  } else if (!strcmp(cap->valuestring, "speaker.play")) {
    play_result(adp, args, r);
  } else if (!strcmp(cap->valuestring, "speaker.stream")) {
    stream_result(adp, msg, r);
  } else if (!strcmp(cap->valuestring, "audio.stream")) {
    adp->talk_on = cJSON_IsTrue(field(args, "enabled"));  // for this connection only; an open stream finishes
    cJSON_AddTrueToObject(r, "ok");
    cJSON *v = cJSON_AddObjectToObject(r, "value");
    cJSON_AddBoolToObject(v, "enabled", adp->talk_on);
    if (adp->talk_on) cJSON_AddStringToObject(v, "format", ADP_TALK_FORMAT);
  } else if (!strcmp(cap->valuestring, "display.image")) {
    picture_result(adp, args, r);
  } else if (!strcmp(cap->valuestring, "display.video")) {
    video_result(adp, args, r);
  } else if (!strcmp(cap->valuestring, "display.expression")) {
    const cJSON *in = field(args, "intensity"), *ms = field(args, "durationMs"), *look = field(args, "look"),
                *icon = field(args, "icon");
    int rc = adp->express(field(args, "expression")->valuestring, in ? (float)in->valuedouble : 1.0f,
                          ms ? (int)ms->valuedouble : 4000, look ? look->valuestring : "", icon ? icon->valuestring : "",
                          field(args, "animation") ? field(args, "animation")->valuestring : "", adp->user);
    cJSON_AddTrueToObject(r, "ok");
    cJSON_AddBoolToObject(cJSON_AddObjectToObject(r, "value"), "shown", rc == 0);
  } else if (!strncmp(cap->valuestring, "network.", 8)) {
    network_result(adp, cap->valuestring + 8, args, r);
  } else if (adp->show_styled ? adp->show_styled(field(args, "text")->valuestring,
                                                  field(args, "style") ? field(args, "style")->valuestring : "fit",
                                                  field(args, "durationMs") ? (int)field(args, "durationMs")->valuedouble : 4000,
                                                  field(args, "animation") ? field(args, "animation")->valuestring : "",
                                                  adp->user)
                              : adp->show_text(field(args, "text")->valuestring, adp->user)) {
    cJSON_AddFalseToObject(r, "ok");
    cJSON_AddStringToObject(r, "error", "hardware_unavailable");
  } else {
    cJSON_AddTrueToObject(r, "ok");
    cJSON_AddTrueToObject(cJSON_AddObjectToObject(r, "value"), "shown");
  }
  return r;
}

// A short label for people (activity label and hearing): 1 to 64 characters, no control characters
static bool short_label(const cJSON *v) {
  if (!cJSON_IsString(v)) return false;
  size_t n = strlen(v->valuestring), chars = 0;
  for (size_t i = 0; i < n; i++) {
    unsigned char c = (unsigned char)v->valuestring[i];
    if (c < 0x20 || c == 0x7f) return false;
    if ((c & 0xc0) != 0x80) chars++;
  }
  return chars >= 1 && chars <= 64;
}

// The state of a valid activity event for this device's assigned agent, or NULL (as clients/linux/server.mjs checks it)
static const char *activity_state(adp_t *adp, const cJSON *msg) {
  static const char *const states[] = {"working", "waiting", "idle", "unknown"};
  static const char *const keys[] = {"type", "id", "challenge", "to", "assignedAgent", "state", "active", "label", "hearing"};
  for (const cJSON *k = msg ? msg->child : NULL; k; k = k->next) {
    bool known = false;
    for (size_t i = 0; i < sizeof keys / sizeof *keys; i++) known |= !strcmp(k->string, keys[i]);
    if (!known) return NULL;
  }
  const cJSON *active = field(msg, "active"), *label = field(msg, "label"), *hearing = field(msg, "hearing");
  if (!is(field(msg, "assignedAgent"), adp->agent) || (active && !cJSON_IsBool(active)) ||
      (label && !short_label(label)) || (hearing && !short_label(hearing)))
    return NULL;
  for (size_t i = 0; i < sizeof states / sizeof *states; i++)
    if (is(field(msg, "state"), states[i])) return states[i];
  return NULL;
}

// One signed v1 request, as clients/linux/server.mjs answers it on POST /v1/request.
static cJSON *request(adp_t *adp, const cJSON *packet, int64_t now, int *status) {
  cJSON *msg = packet ? open_packet(packet, adp->owner_pk) : NULL;
  const cJSON *id = field(msg, "id"), *ch = field(msg, "challenge"), *type = field(msg, "type");
  int slot = -1;
  for (int i = 0; msg && hex48(ch) && i < ADP_CHALLENGES; i++)
    if (adp->challenges[i].until > now && !strcmp(adp->challenges[i].value, ch->valuestring)) slot = i;
  if (!is(field(msg, "to"), adp->key) || !hex48(id) || slot < 0) {
    cJSON_Delete(msg);
    *status = 403;
    return error_body("invalid_request");
  }
  adp->challenges[slot].until = 0;  // one use, consumed before dispatch
  uint32_t order = adp->challenges[slot].order;
  cJSON *r = cJSON_CreateObject();
  cJSON_AddStringToObject(r, "to", adp->owner_key);
  cJSON_AddStringToObject(r, "id", id->valuestring);
  cJSON_AddStringToObject(r, "challenge", ch->valuestring);
  if (is(type, "discover"))
    registration(adp, r);
  else if (is(type, "invoke"))
    invoke(adp, msg, r);
  else if (is(type, "activity") && adp->on_activity) {
    const char *state = activity_state(adp, msg);
    if (!state || order <= adp->activity_order) {
      cJSON_Delete(r);
      cJSON_Delete(msg);
      *status = state ? 409 : 400;
      return error_body(state ? "superseded" : "invalid_activity");
    }
    adp->activity_order = order;
    adp->on_activity(state, adp->user);
    cJSON_AddStringToObject(r, "type", "activity.ack");
  } else {  // activity, proposal, media and speaker are not offered by this client
    cJSON_AddStringToObject(r, "type", "result");
    cJSON_AddFalseToObject(r, "ok");
    cJSON_AddStringToObject(r, "error", "denied");
  }
  cJSON_Delete(msg);
  *status = 200;
  return seal_obj(adp, r);
}

static cJSON *challenge(adp_t *adp, int64_t now, int *status) {
  for (int i = 0; i < ADP_CHALLENGES; i++) {
    if (adp->challenges[i].until > now) continue;
    nonce(adp->challenges[i].value);
    adp->challenges[i].until = now + 30000;
    adp->challenges[i].order = ++adp->challenge_order;
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "challenge", adp->challenges[i].value);
    *status = 200;
    return o;
  }
  *status = 429;
  return error_body("busy");
}

static char *print(cJSON *o) {
  char *s = o ? cJSON_PrintUnformatted(o) : NULL;
  cJSON_Delete(o);
  return s;
}

// S014: a frame or the end of the open playback stream. Another id is a stream already answered or refused: ignored.
static int stream_message(adp_t *adp, const cJSON *m) {
  bool frame = is(field(m, "type"), "media.frame");
  const cJSON *id = field(m, "id"), *seq = field(m, "sequence"), *v = field(m, frame ? "data" : "reason");
  if (cJSON_GetArraySize(m) != 5 || !hex48(id) || !cJSON_IsNumber(seq) || !cJSON_IsString(v)) return -1;
  if (!adp->play_open || strcmp(id->valuestring, adp->pend[adp->play_n - 1].id)) return 0;
  if (seq->valuedouble != (double)adp->play_seq) return -1;
  if (!frame) {
    adp->play_open = false;
    if (!strcmp(v->valuestring, "completed"))
      adp->stream_end(adp->user);
    else if (!strcmp(v->valuestring, "stopped"))
      adp->stream_stop(adp->user);
    else
      return -1;
    return 0;
  }
  static unsigned char pcm[ADP_PLAY_FRAME];  // the session task only
  size_t n = 0, b64 = strlen(v->valuestring);
  // Exact standard base64 (padding and zero bits checked), whole PCM samples, within the stream's total
  if (b64 > sodium_base64_ENCODED_LEN(ADP_PLAY_FRAME, sodium_base64_VARIANT_ORIGINAL) - 1 ||
      sodium_base642bin(pcm, sizeof pcm, v->valuestring, b64, NULL, &n, NULL, sodium_base64_VARIANT_ORIGINAL) || n < 2 ||
      n % 2 || adp->play_bytes + n > ADP_PLAY_MAX)
    return -1;
  adp->play_bytes += n;
  adp->play_seq++;
  return adp->stream_write(pcm, n, adp->user) ? 0 : -1;
}

int adp_handle(adp_t *adp, const char *frame, size_t len, int64_t now, char **out) {
  *out = NULL;
  if (len > ADP_MAX_FRAME) return -1;
  cJSON *m = cJSON_ParseWithLength(frame, len);
  if (!cJSON_IsObject(m)) {
    cJSON_Delete(m);
    return -1;
  }
  const cJSON *type = field(m, "type");
  int rc = -1;
  if (adp->state == 0) {
    if (is(type, "hello") && hex48(field(m, "challenge"))) {
      nonce(adp->hs_id);
      nonce(adp->hs_device_challenge);
      strcpy(adp->hs_challenge, field(m, "challenge")->valuestring);
      cJSON *p = cJSON_CreateObject();
      cJSON_AddStringToObject(p, "type", "connect");
      cJSON_AddStringToObject(p, "id", adp->hs_id);
      cJSON_AddStringToObject(p, "challenge", adp->hs_challenge);
      cJSON_AddStringToObject(p, "to", adp->owner_key);
      cJSON_AddStringToObject(p, "deviceChallenge", adp->hs_device_challenge);
      cJSON_AddStringToObject(p, "assignedAgent", adp->agent);
      *out = print(seal_obj(adp, p));
      adp->state = 1;
      rc = *out ? 0 : -1;
    }
  } else if (adp->state == 1) {
    cJSON *a = open_packet(m, adp->owner_pk);
    if (is(field(a, "type"), "connected") && is(field(a, "id"), adp->hs_id) &&
        is(field(a, "challenge"), adp->hs_challenge) && is(field(a, "deviceChallenge"), adp->hs_device_challenge) &&
        is(field(a, "to"), adp->key)) {
      adp->state = 2;
      rc = 0;
    }
    cJSON_Delete(a);
  } else if (field(m, "body") && field(m, "signature")) {
    // An event.ack: only for the event waiting for one. A forged, replayed or unexpected packet ends the connection.
    cJSON *a = open_packet(m, adp->owner_pk);
    rc = *adp->event_id && is(field(a, "type"), "event.ack") && is(field(a, "to"), adp->key) &&
                 is(field(a, "id"), adp->event_id) && cJSON_IsTrue(field(a, "accepted"))
             ? 0
             : -1;
    if (!rc) adp->event_id[0] = 0;
    cJSON_Delete(a);
  } else if (is(type, "event.challenge")) {
    rc = hex48(field(m, "challenge")) ? 0 : -1;
    if (!rc) strcpy(adp->event_challenge, field(m, "challenge")->valuestring);
  } else if (is(type, "cancel")) {
    // Calls are answered before the next frame, except a playback stream (S014): the controller gave up, silence
    rc = 0;
    for (int i = 0; i < adp->play_n; i++)
      if (is(field(m, "id"), adp->pend[i].rpc)) {
        adp->play_open = false;
        adp->stream_stop(adp->user);
        break;
      }
  } else if ((is(type, "media.frame") || is(type, "media.end")) && is(field(m, "kind"), "speaker")) {
    rc = stream_message(adp, m);
  } else if (is(type, "media.stop")) {
    // S012: stops only the open stream; one that already ended is ignored
    rc = hex48(field(m, "id")) && cJSON_GetArraySize(m) == 2 ? 0 : -1;
    if (!rc && *adp->talk_id && is(field(m, "id"), adp->talk_id)) adp->talk_stop = true;
  } else if (is(type, "rpc") && hex48(field(m, "id"))) {
    const cJSON *method = field(m, "method");
    int status = 0;
    adp->rpc_id = field(m, "id")->valuestring;
    adp->rpc_deferred = false;
    cJSON *body = is(method, "challenge") ? challenge(adp, now, &status)
                  : is(method, "request") ? request(adp, field(m, "body"), now, &status)
                                          : NULL;
    adp->rpc_id = NULL;
    if (adp->rpc_deferred) {  // S014: a playback stream answers when it played or stopped
      adp->rpc_deferred = false;
      cJSON_Delete(body);
      body = NULL;
      status = 0;
      rc = 0;
    }
    if (status && !body) status = 503;
    if (status) {
      cJSON *r = cJSON_CreateObject();
      cJSON_AddStringToObject(r, "type", "rpc.result");
      cJSON_AddStringToObject(r, "id", field(m, "id")->valuestring);
      cJSON_AddNumberToObject(r, "status", status);
      cJSON_AddItemToObject(r, "body", body ? body : error_body("adapter_failed"));
      *out = print(r);
      rc = *out ? 0 : -1;
    }
  }
  cJSON_Delete(m);
  return rc;
}

// ---- S003, encrypted home network connection (docs/wiki/specs/S003-encrypted-home-network-connection.md)

static const char SECURE_LABEL[] = "adp-secure/1";  // the transcript hashes it with its NUL
#define SECURE_TAG crypto_aead_chacha20poly1305_ietf_ABYTES
#define SECURE_MAX_COUNTER (1ULL << 32)

static void hmac(unsigned char out[32], const unsigned char *key, size_t key_len, const unsigned char *a, size_t a_len,
                 const unsigned char *b, size_t b_len) {
  crypto_auth_hmacsha256_state st;
  crypto_auth_hmacsha256_init(&st, key, key_len);
  crypto_auth_hmacsha256_update(&st, a, a_len);
  if (b_len) crypto_auth_hmacsha256_update(&st, b, b_len);
  crypto_auth_hmacsha256_final(&st, out);
  sodium_memzero(&st, sizeof st);
}

void adp_secure_keys(const unsigned char shared[32], const unsigned char *hello, size_t hello_len,
                     const unsigned char *accept, size_t accept_len, unsigned char c2d[32], unsigned char d2c[32]) {
  unsigned char transcript[32], prk[32];
  crypto_hash_sha256_state h;
  crypto_hash_sha256_init(&h);
  crypto_hash_sha256_update(&h, (const unsigned char *)SECURE_LABEL, sizeof SECURE_LABEL);
  crypto_hash_sha256_update(&h, hello, hello_len);
  crypto_hash_sha256_update(&h, accept, accept_len);
  crypto_hash_sha256_final(&h, transcript);
  // HKDF-SHA256 (RFC 5869): extract with the transcript as salt, then one 32-byte expand block per direction
  hmac(prk, transcript, 32, shared, 32, NULL, 0);
  static const unsigned char one = 1;
  static const char c2d_info[] = "adp-secure/1 controller-to-device", d2c_info[] = "adp-secure/1 device-to-controller";
  hmac(c2d, prk, 32, (const unsigned char *)c2d_info, sizeof c2d_info - 1, &one, 1);
  hmac(d2c, prk, 32, (const unsigned char *)d2c_info, sizeof d2c_info - 1, &one, 1);
  sodium_memzero(prk, sizeof prk);
}

static void secure_nonce(unsigned char n[crypto_aead_chacha20poly1305_ietf_NPUBBYTES], uint64_t counter) {
  memset(n, 0, 4);
  for (int i = 0; i < 8; i++) n[4 + i] = (unsigned char)(counter >> (56 - 8 * i));
}

int adp_secure_seal(adp_t *adp, const unsigned char *in, size_t len, unsigned char **out, size_t *out_len) {
  unsigned char n[crypto_aead_chacha20poly1305_ietf_NPUBBYTES];
  unsigned long long clen = 0;
  *out = NULL;
  // After 2^32 messages the sender closes; the device reconnects with a new key exchange
  if (adp->sec_tx_n >= SECURE_MAX_COUNTER || !(*out = malloc(len + SECURE_TAG))) return -1;
  secure_nonce(n, adp->sec_tx_n++);
  crypto_aead_chacha20poly1305_ietf_encrypt(*out, &clen, in, len, NULL, 0, NULL, n, adp->sec_tx);
  *out_len = (size_t)clen;
  return 0;
}

// Decrypts with the next expected counter, so a changed, replayed, dropped or reordered message fails.
static int secure_open(adp_t *adp, const unsigned char *in, size_t len, char **out, size_t *out_len) {
  unsigned char n[crypto_aead_chacha20poly1305_ietf_NPUBBYTES];
  unsigned long long mlen = 0;
  *out = NULL;
  // The device's frame limit (ADP_MAX_FRAME) is below the profile's 2,200,000 bytes, so it also bounds this
  if (len < SECURE_TAG || len - SECURE_TAG > ADP_MAX_FRAME || adp->sec_rx_n >= SECURE_MAX_COUNTER) return -1;
  if (!(*out = malloc(len - SECURE_TAG + 1))) return -1;
  secure_nonce(n, adp->sec_rx_n);
  if (crypto_aead_chacha20poly1305_ietf_decrypt((unsigned char *)*out, &mlen, NULL, in, len, NULL, 0, n, adp->sec_rx)) {
    free(*out);
    *out = NULL;
    return -1;
  }
  adp->sec_rx_n++;
  (*out)[mlen] = 0;
  *out_len = (size_t)mlen;
  return 0;
}

// S003 step 2: verify the controller's signed secure.hello with the pinned key, answer with a signed
// secure.accept carrying a new X25519 key, and derive both direction keys.
static int secure_accept(adp_t *adp, const char *frame, size_t len, char **out) {
  *out = NULL;
  if (len > ADP_MAX_FRAME) return -1;
  int rc = -1;
  unsigned char *hello = NULL, peer[32], sk[32], pk[32], shared[32];
  size_t hello_len = 0;
  cJSON *packet = cJSON_ParseWithLength(frame, len);
  cJSON *m = cJSON_IsObject(packet) ? open_packet_raw(packet, adp->owner_pk, &hello, &hello_len) : NULL;
  const cJSON *v = field(m, "version"), *eph = field(m, "ephemeral");
  if (cJSON_IsObject(m) && cJSON_GetArraySize(m) == 6 && is(field(m, "type"), "secure.hello") && cJSON_IsNumber(v) &&
      v->valuedouble == 1 && is(field(m, "to"), adp->key) && hex48(field(m, "id")) && hex48(field(m, "challenge")) &&
      cJSON_IsString(eph) && !decode_key(eph->valuestring, peer)) {
    char mine[ADP_KEY];
    randombytes_buf(sk, sizeof sk);
    crypto_scalarmult_base(pk, sk);
    sodium_bin2base64(mine, ADP_KEY, pk, 32, B64);
    cJSON *a = cJSON_CreateObject();
    cJSON_AddStringToObject(a, "type", "secure.accept");
    cJSON_AddNumberToObject(a, "version", 1);
    cJSON_AddStringToObject(a, "id", field(m, "id")->valuestring);
    cJSON_AddStringToObject(a, "challenge", field(m, "challenge")->valuestring);
    cJSON_AddStringToObject(a, "to", adp->owner_key);
    cJSON_AddStringToObject(a, "assignedAgent", adp->agent);
    cJSON_AddStringToObject(a, "ephemeral", mine);
    cJSON_AddStringToObject(a, "peerEphemeral", eph->valuestring);
    char *body = cJSON_PrintUnformatted(a);
    cJSON_Delete(a);
    // crypto_scalarmult fails on an all-zero result, which closes the connection
    if (body && !crypto_scalarmult(shared, sk, peer) && (*out = adp_seal(adp->sk, body, strlen(body)))) {
      adp_secure_keys(shared, hello, hello_len, (const unsigned char *)body, strlen(body), adp->sec_rx, adp->sec_tx);
      adp->sec_tx_n = adp->sec_rx_n = 0;
      adp->sec_state = 1;
      rc = 0;
    }
    free(body);
    sodium_memzero(sk, sizeof sk);
    sodium_memzero(shared, sizeof shared);
  }
  free(hello);
  cJSON_Delete(m);
  cJSON_Delete(packet);
  return rc;
}

int adp_receive(adp_t *adp, const unsigned char *data, size_t len, bool binary, int64_t now, unsigned char **out,
                size_t *out_len, bool *out_binary) {
  char *text = NULL, *reply = NULL;
  size_t text_len = 0;
  *out = NULL;
  *out_len = 0;
  *out_binary = adp->secure;
  if (!adp->secure) {
    if (binary || adp_handle(adp, (const char *)data, len, now, &reply)) return -1;
    if (reply) *out_len = strlen(reply);
    *out = (unsigned char *)reply;
    return 0;
  }
  if (adp->sec_state == 0) {
    // The key exchange is the only plain message; the accept goes back as text
    if (binary || secure_accept(adp, (const char *)data, len, &reply)) return -1;
    *out_binary = false;
    *out_len = strlen(reply);
    *out = (unsigned char *)reply;
    return 0;
  }
  if (!binary || secure_open(adp, data, len, &text, &text_len)) return -1;
  int rc = adp_handle(adp, text, text_len, now, &reply);
  free(text);
  if (!rc && reply) rc = adp_secure_seal(adp, (const unsigned char *)reply, strlen(reply), out, out_len);
  free(reply);
  return rc;
}

// ---- device events (protocol/reverse.md, Device events and input)

bool adp_event_ready(const adp_t *adp) {
  return adp->state == 2 && (!adp->secure || adp->sec_state == 1) && *adp->event_challenge && !*adp->event_id;
}

// S013: what started the talk; anything else is left out (a missing field means follow_up)
static void add_opened_by(cJSON *e, const char *opened_by) {
  if (opened_by && (!strcmp(opened_by, "wake_phrase") || !strcmp(opened_by, "talk_button") || !strcmp(opened_by, "follow_up")))
    cJSON_AddStringToObject(e, "openedBy", opened_by);
}

int adp_audio(adp_t *adp, const unsigned char *wav, size_t len, const char *opened_by, unsigned char **out,
              size_t *out_len, bool *out_binary) {
  *out = NULL;
  *out_len = 0;
  *out_binary = adp->secure;
  // reverse.md: what a person says never crosses a plain home network connection
  // S012: never while a streamed talk is open
  if (!adp->microphone || !adp->secure || !adp_event_ready(adp) || *adp->talk_id || len < 44 || len > ADP_MAX_AUDIO ||
      memcmp(wav, "RIFF", 4) || memcmp(wav + 8, "WAVE", 4))
    return -1;
  size_t b64_len = sodium_base64_ENCODED_LEN(len, sodium_base64_VARIANT_ORIGINAL);
  char *b64 = malloc(b64_len);
  if (!b64) return -1;
  sodium_bin2base64(b64, b64_len, wav, len, sodium_base64_VARIANT_ORIGINAL);
  char id[ADP_HEX];
  nonce(id);
  cJSON *e = cJSON_CreateObject();
  cJSON_AddStringToObject(e, "type", "audio");
  cJSON_AddStringToObject(e, "id", id);
  cJSON_AddStringToObject(e, "challenge", adp->event_challenge);
  cJSON_AddStringToObject(e, "to", adp->owner_key);
  cJSON_AddStringToObject(e, "assignedAgent", adp->agent);
  cJSON_AddStringToObject(e, "data", b64);
  free(b64);
  add_opened_by(e, opened_by);
  char *packet = print(seal_obj(adp, e));
  if (!packet) return -1;
  int rc = adp_secure_seal(adp, (const unsigned char *)packet, strlen(packet), out, out_len);
  free(packet);
  if (rc) return -1;
  adp->event_challenge[0] = 0;  // one event per challenge
  strcpy(adp->event_id, id);
  return 0;
}

// ---- S012 streamed talk (docs/wiki/specs/S012-streamed-talk.md)

static int seal_json(adp_t *adp, cJSON *o, unsigned char **out, size_t *out_len) {
  char *text = print(o);
  int rc = text ? adp_secure_seal(adp, (const unsigned char *)text, strlen(text), out, out_len) : -1;
  free(text);
  return rc;
}

int adp_talk_start(adp_t *adp, const char *opened_by, unsigned char **out, size_t *out_len) {
  *out = NULL;
  if (!has_talk(adp) || !adp->talk_on || *adp->talk_id || !adp_event_ready(adp)) return -1;
  char id[ADP_HEX];
  nonce(id);
  cJSON *e = cJSON_CreateObject();
  cJSON_AddStringToObject(e, "type", "audio.start");
  cJSON_AddStringToObject(e, "id", id);
  cJSON_AddStringToObject(e, "challenge", adp->event_challenge);
  cJSON_AddStringToObject(e, "to", adp->owner_key);
  cJSON_AddStringToObject(e, "assignedAgent", adp->agent);
  cJSON_AddStringToObject(e, "format", ADP_TALK_FORMAT);
  add_opened_by(e, opened_by);
  if (seal_json(adp, seal_obj(adp, e), out, out_len)) return -1;
  adp->event_challenge[0] = 0;  // an event like any other: one per challenge, then the ack
  strcpy(adp->event_id, id);
  strcpy(adp->talk_id, id);
  adp->talk_seq = 0;
  adp->talk_stop = false;
  return 0;
}

static cJSON *talk_message(adp_t *adp, const char *type) {
  cJSON *m = cJSON_CreateObject();
  cJSON_AddStringToObject(m, "type", type);
  cJSON_AddStringToObject(m, "id", adp->talk_id);
  cJSON_AddStringToObject(m, "kind", "microphone");
  cJSON_AddNumberToObject(m, "sequence", adp->talk_seq);
  return m;
}

int adp_talk_frame(adp_t *adp, const unsigned char *pcm, size_t len, unsigned char **out, size_t *out_len) {
  *out = NULL;
  if (!*adp->talk_id || len < 2 || len > ADP_TALK_FRAME || len % 2) return -1;
  size_t b64_len = sodium_base64_ENCODED_LEN(len, sodium_base64_VARIANT_ORIGINAL);
  char *b64 = malloc(b64_len);  // not on the session task's stack
  if (!b64) return -1;
  sodium_bin2base64(b64, b64_len, pcm, len, sodium_base64_VARIANT_ORIGINAL);
  cJSON *m = talk_message(adp, "media.frame");
  cJSON_AddStringToObject(m, "data", b64);
  free(b64);
  if (seal_json(adp, m, out, out_len)) return -1;
  adp->talk_seq++;
  return 0;
}

int adp_talk_end(adp_t *adp, const char *reason, unsigned char **out, size_t *out_len) {
  static const char *const reasons[] = {"completed", "stopped", "revoked", "hardware_unavailable"};
  *out = NULL;
  if (!*adp->talk_id || index_of(reasons, 4, reason) < 0) return -1;
  cJSON *m = talk_message(adp, "media.end");
  cJSON_AddStringToObject(m, "reason", reason);
  int rc = seal_json(adp, m, out, out_len);
  adp->talk_id[0] = 0;
  adp->talk_stop = false;
  return rc;
}

// ---- S014 streamed playback (docs/wiki/specs/S014-streamed-playback.md)

int adp_stream_done(adp_t *adp, bool played, unsigned char **out, size_t *out_len) {
  *out = NULL;
  if (!adp->play_n || !adp->secure) return -1;
  cJSON *r = cJSON_CreateObject();
  cJSON_AddStringToObject(r, "to", adp->owner_key);
  cJSON_AddStringToObject(r, "id", adp->pend[0].id);
  cJSON_AddStringToObject(r, "challenge", adp->pend[0].challenge);
  cJSON_AddStringToObject(r, "type", "result");
  cJSON_AddTrueToObject(r, "ok");
  cJSON_AddBoolToObject(cJSON_AddObjectToObject(r, "value"), "played", played);
  cJSON *w = cJSON_CreateObject();
  cJSON_AddStringToObject(w, "type", "rpc.result");
  cJSON_AddStringToObject(w, "id", adp->pend[0].rpc);
  cJSON_AddNumberToObject(w, "status", 200);
  cJSON_AddItemToObject(w, "body", seal_obj(adp, r));
  if (adp->play_n == 1) adp->play_open = false;  // the board ended the stream that still received (it stopped)
  memmove(adp->pend, adp->pend + 1, sizeof adp->pend[0] * (ADP_PLAY_PENDING - 1));
  adp->play_n--;
  return seal_json(adp, w, out, out_len);
}
