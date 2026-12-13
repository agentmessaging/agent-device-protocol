// S012 streamed talk on the board: the talk task (board_audio.c) records and writes PCM into a 2-second buffer;
// the session task (main.c) opens the stream, sends the frames and ends it. They meet only through these calls.
#pragma once
#include <stdbool.h>
#include <stddef.h>

enum {
  ADP_TALK_IDLE,     // no streamed talk
  ADP_TALK_WANTED,   // the person speaks: the session should open a stream (else the whole clip goes)
  ADP_TALK_OPEN,     // audio.start sent: frames go as they come
  ADP_TALK_ENDING,   // recording ended: send what is left, then media.end
  ADP_TALK_LOST,     // the connection dropped during the stream: the talk is dropped, never resent
};

bool adp_board_talk_init(void);              // the 2-second buffer, in PSRAM; false when it cannot stream
void adp_board_talk_allow(bool on);          // the controller turned audio.stream on for this connection
int adp_board_talk_state(void);
bool adp_board_talk_claim(void);             // WANTED -> OPEN, just before audio.start goes
// Up to max buffered bytes: whole frames while recording, the rest once ENDING. *ended: ENDING and nothing left.
size_t adp_board_talk_read(unsigned char *pcm, size_t max, bool *ended);
const char *adp_board_talk_reason(void);     // why it ended, once ENDING
const char *adp_board_talk_opened_by(void);  // S013: "wake_phrase", "talk_button" or "follow_up" for this talk
void adp_board_talk_done(void);              // ENDING -> IDLE, after media.end
void adp_board_talk_stop(void);              // the controller sent media.stop
void adp_board_talk_lost(void);              // the connection closed
bool adp_board_talk_overflow(void);          // more than 2 s waited to be sent: the connection must close
void adp_board_talk_flush_with(void (*flush)(void));  // main.c: sends the rest before the board plays speech
