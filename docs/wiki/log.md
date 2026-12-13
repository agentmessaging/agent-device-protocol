# Wiki change log

Append new entries; preserve prior history. Dates use America/Denver.

## [2026-11-06] ingest | Avatar planning and kiosk report

Established the repository wiki, schema, navigation and templates. Captured [issue #20](raw/2026-11-06-issue-20.md), [user request](raw/2026-11-06-avatar-planning-request.md), [reference notes](raw/2026-11-06-reference-notes.md) and [static code observations](raw/2026-11-06-display-code-observations.md).

Added proposed [S001](specs/S001-portable-agent-avatars.md), [S002](specs/S002-kiosk-memory-lifecycle.md), [D001](decisions/D001-local-avatar-rendering.md), and the [backlog](backlog/index.md). B001 is the immediate reliability priority; avatar implementation is future work. No runtime code, dependency, service, hardware permission or deployed device changed. Issue #20 is not resolved by writing this plan.

## [2026-11-06] lint | Initial documentation review

Checked all 20 Markdown files in this change, 104 local Markdown links, index coverage and whitespace. All local targets exist and each wiki page is indexed. Confirmed all changes are Markdown, proposed features remain labelled unimplemented, B001 remains open, and the implemented protocol files are unchanged. Runtime tests and a physical-device soak were not performed for this documentation-only change.

## [2026-11-06] fix | Kiosk lifecycle bounds

Measured the display page: no leak reproduced in headless Chrome on macOS. Bounded presence and control requests, skipped rendering of unchanged state, and added a six-hour idle reload as a safety net. See [B001](backlog/B001-kiosk-memory-growth.md). Issue #20 stays open for target-device evidence.

## [2026-11-06] feature | Kiosk redesign

Built the owner's approved kiosk design as the real page, with [F005](backlog/F005-kiosk-redesign.md): tap to talk that silences the agent, real levels, four grant switches, a local camera preview, and a local stop that covers every grant, including `camera`. Tested with fake hardware and in a browser against a simulated bridge; physical-device acceptance and a soak with the preview remain open. [B001](backlog/B001-kiosk-memory-growth.md) stays open.

## [2026-11-13] feature | ESP32 client

Added the ESP32 client in `clients/embedded/esp32` with [F006](backlog/F006-esp32-client.md): ESP-IDF firmware, outbound WebSocket, device key in NVS, `device.health` and optional `display.text`. Its C protocol core, compiled for the host, passes `tests/esp32-client.test.mjs` against the SDK signer and hub. No ESP-IDF toolchain was available, so the firmware was not compiled, and no board was used. Open protocol questions are in the client README; `protocol/` is unchanged.

## [2026-11-22] spec | Encrypted home network connection

Wrote [S003](specs/S003-encrypted-home-network-connection.md), proposed: a `/v1/secure` path with a signed X25519 key exchange and ChaCha20-Poly1305 messages, keyed from the pinned keys, so a board on a home network can use its camera, microphone and speaker. Added [F007](backlog/F007-encrypted-home-network-connection.md) for the SDK and [F008](backlog/F008-esp32-eyes-and-ears.md) for a XIAO ESP32-S3 Sense. Corrected an assumption: the outbound profile already carries messages up to 2,200,000 bytes, so snapshots and audio need no chunking; the 16 KiB limit is the ESP32 firmware's. Documentation only: `protocol/` and code are unchanged, and nothing was run.

## [2026-11-22] feature | Encrypted home network connection in the SDK

Implemented [S003](specs/S003-encrypted-home-network-connection.md) in the SDK with [F007](backlog/F007-encrypted-home-network-connection.md) and moved the contract into `protocol/reverse.md`. The hub now also enforces the home network limits on plain connections from private addresses, which reverse.md required but the SDK did not check. Tested on one computer with simulated home addresses; no board was used. [F008](backlog/F008-esp32-eyes-and-ears.md) (the ESP32 side) remains proposed.

## [2026-11-22] feature | S003 in the ESP32 C core

Added the S003 encrypted connection to the ESP32 C core for [F008](backlog/F008-esp32-eyes-and-ears.md): `adp_receive()`, the signed X25519 key exchange, HKDF-SHA256 keys and ChaCha20-Poly1305 messages with implicit counters, all with libsodium. The host build passes the S003 test vectors and connects to the SDK hub through `/v1/secure`. Not compiled with ESP-IDF, no board used, and the firmware does not call it yet.

## [2026-11-22] feature | S003 in the ESP32 firmware, first board

`main.c` connects through `/v1/secure` by default (`ADP_SECURE`) and passes text and binary frames to `adp_receive()` ([F008](backlog/F008-esp32-eyes-and-ears.md)). Compiled with ESP-IDF v5.5.6 for esp32s3 and flashed to a XIAO ESP32-S3 Sense: eFuse key, device key in encrypted NVS and Wi-Fi worked; the XIAO needs its external antenna to join. No session with a controller yet.

## [2026-11-22] feature | Camera snapshot on the XIAO ESP32-S3 Sense

`camera.snapshot` in the C core and the firmware ([F008](backlog/F008-esp32-eyes-and-ears.md)): offered only with the owner's camera option, the encrypted connection and a camera found at boot; the user LED is the capture sign and the camera runs only for the picture. On the board, through `/v1/secure` from a home network address to an SDK hub: discovery, health and two real 1024×768 snapshots of about 22 KB in about 2.3 s each.

## [2026-11-22] spec | S004 listening for a wake phrase

Proposed [S004](specs/S004-wake-phrase-listening.md) and [F009](backlog/F009-wake-phrase-listening.md). The owner wants a board inside a toy, and the kiosks, to work without a button. S004 adds a local `listen` grant (off by default; the controller cannot turn it on), keeps listening audio in RAM only (at most 2 s, never stored or sent), requires a listening sign that is different from the recording sign, and turns a detection into the existing `audio` event with no wire change. It also adds an 8 s follow-up window after a reply and an optional `wakePhrase` register field. Design only: nothing is implemented. Source: Meta's Muse Gadgets SDK, read 2026-11-22 (opt-in "Hey Muse", off by default).

## [2026-11-22] feature | ESP32 hardware doctor

New `ADP_DOCTOR` build option for the XIAO ESP32-S3 Sense ([F008](backlog/F008-esp32-eyes-and-ears.md)): at boot it checks chip, PSRAM, LED, Wi-Fi, the controller address, the microphone, the speaker (a tone the microphone must hear) and the camera. On the board everything passed except the speaker, whose wiring is being checked.

## [2026-11-22] feature | ESP32 talk button and speaker

The XIAO ESP32-S3 Sense records what a person says after a BOOT press and sends it as a signed `audio` event, and plays `speaker.play` on a MAX98357A ([F008](backlog/F008-esp32-eyes-and-ears.md)). On the board, the clip's speech-to-text matched the spoken sentence, and a person understood the speaker at 12% volume. The debug build sends logs over UDP and takes `talk` and `hear` from the USB console, so these tests run without a person at the board.

## [2026-11-23] backlog | Mobile toy (Bruce)

Added a "Mobile toy (Bruce)" category to the [backlog](backlog/index.md) after the first on-board tests of the wake phrase and the speaker: [B002](backlog/B002-first-words-after-wake-phrase-lost.md) (words right after the phrase are lost), [F010](backlog/F010-board-wifi-networks.md) (several networks, set up by the controller or the AI Maestro app), [F011](backlog/F011-controller-from-anywhere.md) (a public tunnel to the controller) and [F012](backlog/F012-louder-speaker-usb-board.md) (louder speech on USB power). Updated [F009](backlog/F009-wake-phrase-listening.md) with the board results and open work. Documentation only.

## [2026-11-23] spec | Mobile toy: networks, public relay, wake phrase pre-roll

Proposed [S005](specs/S005-device-networks.md) (Wi-Fi networks for a device that travels) and [S006](specs/S006-public-relay.md) (connecting through a public relay). Amended [S004](specs/S004-wake-phrase-listening.md): a recording may start up to 500 ms before the detection ([B002](backlog/B002-first-words-after-wake-phrase-lost.md)).

## [2026-12-04] spec | Expressions on a device's face

Proposed [S007](specs/S007-display-expression.md) (`display.expression`: a fixed list of names, a duration and a look direction) and added [F013](backlog/F013-expressive-eyes.md) (expressive eyes for the toy) to the Mobile toy category of the [backlog](backlog/index.md). Prior art read the same day is listed in S007's sources. Documentation only.

## [2026-12-04] implementation | display.expression in the SDK

The owner accepted [S007](specs/S007-display-expression.md). The SDK has `display.expression` with the device's own list of names, and its grant goes off with the local stop; the reference controller has the `device_express` tool. Tests on a computer only. [F013](backlog/F013-expressive-eyes.md) is in progress; no device implements it yet.

## 2026-12-04 — S008 text styles

The owner asked for the toy's eyes to work as screens for a moment (numbers, short words, a ticker) and approved [S008](specs/S008-display-text-styles.md) the same day: `display.text` takes optional `style` (`fit`, `ticker`, `number`) and `durationMs` when the device lists them. The SDK checks them against the device's definition; the Linux screen advertises text only (`PLAIN_TEXT`). Tests on a computer.

## 2026-12-04 — S009 animation

The owner asked for an optional animation on anything the face shows, or none to keep it plain. [S009](specs/S009-face-animation.md) adds `animation` to `display.expression` and `display.text`, checked against the device's own list. Tests on a computer.

## 2026-12-04 — S010 pictures and video

The owner asked for pictures and video on the toy's eyes and approved the work the same day. [S010](specs/S010-pictures-and-video-on-a-face.md) gives `display.image` an optional `durationMs` and `animation` on a face, and adds `display.video`, a short MJPEG clip of at most 1 MiB. The reference controller has `device_play_video`; `adp-device.sh play-video` makes a clip from any video with ffmpeg. Tests on a computer.

## 2026-12-04 — S011 device identity

The owner asked for a unique identity per device as part of its signature. The device key already is that identity and signs every answer. [S011](specs/S011-device-identity-and-genuine-proof.md) proposes what is missing: `about` (maker, model, hardware, firmware), `genuine` (a maker-signed batch key, shared by at least 10,000 devices, so the proof does not identify one device) and `serial` (only with the owner's local grant). [F014](backlog/F014-device-identity.md) holds the work. Documentation only.

## 2026-12-05 — S011 implemented

The owner accepted [S011](specs/S011-device-identity-and-genuine-proof.md). The SDK, the reference controller and the ESP32 client implement it; AI Maestro 0.107.65 showed the physical toy as genuine with a test maker key. [F014](backlog/F014-device-identity.md) is done.

## 2026-12-13 — S012 streamed talk

The owner asked why a toy answers in about 4.4 s when a phone app answers in 1 to 2 s. Measured that day: 1.0 s silence wait, ~0.8 s upload, 0.5 s batch transcription, 0.7 s first sentence, ~1.3 s speech back. [S012](specs/S012-streamed-talk.md) proposes streaming the talk as PCM frames inside `/v1/secure`, turned on per connection with the capability `audio.stream`, so streaming speech-to-text has the text about 0.4 s after the person stops. [F016](backlog/F016-streamed-talk.md) holds the work. Documentation only.

## 2026-12-13 — S012 accepted

The owner decided S012's open questions: button barge-in only, no echo canceller yet, no resend after a drop, `/v1/secure` only, 16 kHz PCM only, no speaker stream, the speech-to-text vendor is the controller's choice, and the device keeps its configured silence backstop. [S012](specs/S012-streamed-talk.md) is accepted; [F016](backlog/F016-streamed-talk.md) is ready for implementation.

## 2026-12-13 — S012 implemented in the SDK and ESP32 client

[F016](backlog/F016-streamed-talk.md): `audio.stream`, `audio.start` and the `media.frame`/`media.end`/`media.stop` messages inside `/v1/secure`, with the spec's limits, in the SDK hub and controller (`createHub({ transcribeStream })`) and in the ESP32 client (`ADP_STREAM_TALK`). Evidence: SDK tests and the host-compiled ESP32 core against the SDK hub; an ESP-IDF 5.5 build for the XIAO ESP32-S3 Sense. Not yet run on a board; `protocol/` changes after the physical test, as the spec says.

## 2026-12-13 — S013 what opened a talk

With streamed talk the text is ready about 0.1 s after the person stops, but the controller's check that the words are for the agent then holds the first answer audio for 0.8 to 2.7 s. The device consumes the wake phrase, so the text lacks the agent's name. The owner decided that a talk opened by the wake phrase (or the talk button) may skip the check; a follow-up talk keeps it. [S013](specs/S013-what-opened-a-talk.md) adds an optional, signed `openedBy` (`wake_phrase`, `talk_button`, `follow_up`) to `audio` and `audio.start`; missing means `follow_up`. [F017](backlog/F017-what-opened-a-talk.md) holds the work. Documentation only.

## 2026-12-13 — S013 implemented in the SDK and ESP32 client

[F017](backlog/F017-what-opened-a-talk.md): the SDK hub accepts `openedBy` on `audio` and `audio.start` and closes the connection on any other value; the controller passes it to `transcribe`/`transcribeStream` and on `device.input`; `DeviceConnection` sends it. The ESP32 client sets it from the path that started the recording. Evidence: SDK tests and the host-compiled ESP32 core against the SDK hub; an ESP-IDF 5.5 build for the XIAO ESP32-S3 Sense. Not yet run on a board.

## 2026-12-13 — S014 streamed playback

With streamed talk the text is ready about 0.1 s after the person stops; the answer audio is now the slowest part. Measured that day: end of speech to first sound 2.1 to 2.4 s, of which 1.0 to 1.4 s is making, sending and starting the first sentence's whole WAV. The owner asked for the streaming follow-up. [S014](specs/S014-streamed-playback.md) proposes `speaker.stream`: the controller's signed call opens a stream, PCM `media.frame`s (kind `speaker`) follow inside `/v1/secure`, the device starts after 250 ms buffered and answers `{played}` at the end, as `speaker.play` does. [F018](backlog/F018-streamed-playback.md) holds the work. Documentation only.

## 2026-12-13 — S014 implemented in the SDK and ESP32 client

[F018](backlog/F018-streamed-playback.md): `speaker.stream` and speaker `media.frame`/`media.end` inside `/v1/secure`, with the spec's limits, in the SDK (`Controller.playStream`, `ReverseHub.playback`, `DeviceConnection.playback`) and the ESP32 client (`ADP_STREAM_PLAY`). Evidence: SDK tests and the host-compiled ESP32 core against the SDK hub; an ESP-IDF 5.5 build for the XIAO ESP32-S3 Sense. Not yet run on a board; `protocol/` changes after the physical test, as the spec says.
