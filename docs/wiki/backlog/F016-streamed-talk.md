# F016 — Stream what a person says while they talk

| Field | Value |
| --- | --- |
| Type / priority / status | Feature / P2 / in-progress |
| Owner | Unassigned |
| GitHub | none (internal record) |
| Spec | [S012](../specs/S012-streamed-talk.md) (accepted) |
| Sources | Owner request, 2026-12-13: a toy answers in about 4.4 s, a phone app in 1 to 2 s |
| Dependencies | S003 (the stream runs only inside `/v1/secure`); S004 (when a device may record); F008 (the board) |

## Problem and scope

A device sends a whole clip after the person stops. The silence wait, the upload and the batch transcription cost about 2.3 s before the agent starts. S012 proposes a stream of PCM frames inside the encrypted connection, turned on per connection by the capability `audio.stream`, so the controller's streaming speech-to-text has the text about 0.4 s after the person stops.

In this repository: the SDK (`ReverseHub`, `DeviceConnection`), the ESP32 firmware, tests and, after acceptance, `protocol/reverse.md` and `protocol/capabilities.md`. The controller's use of a speech-to-text service is in the controller's own repository.

## Acceptance

- [x] S012 accepted by the owner (2026-12-13, decisions in the spec).
- [x] SDK checks of S012 pass on a computer, including old/new compatibility both ways (`tests/streamed-talk.test.mjs`; the ESP32 core against the SDK hub in `tests/esp32-client.test.mjs`).
- [ ] Physical test plan of S012 on the toy: cases 1 to 10, 12 and 13; case 11 only with echo cancellation.
- [ ] Protocol documents updated; rollback by `enabled:false` shown to work.

## Evidence and status history

- 2026-12-13: S012 drafted. Documentation only; no implementation.
- 2026-12-13: the owner decided S012's open questions and approved the implementation (SDK, ESP32 firmware, tests). Ready.
- 2026-12-13: implemented in the SDK (`ReverseHub`, `Talk`, `createHub({ transcribeStream })`, `DeviceConnection.talk()`) and the ESP32 client (`ADP_STREAM_TALK`). Simulated only: the SDK tests and the host-compiled ESP32 core pass, and the firmware builds with ESP-IDF 5.5 for the XIAO ESP32-S3 Sense. The physical test plan and the controller's use (AI Maestro) are pending.
