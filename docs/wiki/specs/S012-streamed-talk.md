# S012 — Streaming what a person says while they talk

| Field | Value |
| --- | --- |
| Status | Draft |
| Date | 2026-12-13 |
| Owner | Unassigned |
| Work | [F016](../backlog/F016-streamed-talk.md); related [S003](S003-encrypted-home-network-connection.md), [S004](S004-wake-phrase-listening.md), [F008](../backlog/F008-esp32-eyes-and-ears.md) |
| Sources | Owner request, 2026-12-13 (a toy answers in about 4.4 s, a phone app in 1 to 2 s); timings measured that day on a XIAO ESP32-S3 Sense toy and its controller (table below); vendor documentation read 2026-12-13: [ElevenLabs realtime speech to text API](https://elevenlabs.io/docs/api-reference/speech-to-text/v-1-speech-to-text-realtime), [ElevenLabs commit strategies](https://elevenlabs.io/docs/eleven-api/guides/how-to/speech-to-text/realtime/transcripts-and-commit-strategies), [ElevenLabs Scribe v2 Realtime announcement](https://elevenlabs.io/blog/introducing-scribe-v2-realtime), [Deepgram Flux quickstart](https://developers.deepgram.com/docs/flux/quickstart), [AssemblyAI turn detection](https://www.assemblyai.com/docs/speech-to-text/universal-streaming/turn-detection) |

## Problem and evidence

Today a device sends what a person says as one `audio` event: a whole WAV clip, after the person stops ([reverse.md](../../../protocol/reverse.md#device-events-and-input)). The controller then turns the clip into text. Each step waits for the step before it.

Measured on 2026-12-13 for the sentence "Hey (agent name), how are you doing?", on a XIAO ESP32-S3 Sense toy with the reference firmware, over `/v1/secure` on a home network:

| Step | Time | On the critical path |
| --- | --- | --- |
| Device waits for silence to decide the person stopped | 1.0 s | yes |
| Device sends the clip | ~0.8 s | yes |
| Controller turns the clip into text (batch speech to text) | 0.5 s | yes |
| Controller checks if the words are for the agent | 0.8 s | no, in parallel |
| Agent makes its first sentence | 0.7 s | yes |
| Controller makes speech for it and sends it (`speaker.play`) | ~1.3 s | yes |
| **Total, end of speech to first answer audio** | **~4.4 s** | |

A phone app that turns speech into text on the phone and sends text answers in 1 to 2 s. The toy loses about 2.3 s before the agent even starts: the silence wait, the upload and the batch transcription. All three can happen while the person still talks.

Observed facts:

- The firmware records into a buffer and ends after 1 second of quiet, at a second press, or at 20 seconds (`clients/embedded/esp32/main/board_audio.c`). The board has 8 MB of PSRAM. A 20-second clip is 640 KiB.
- The outbound profile has no live audio from a device. "Live audio/video and raw PCM speaker streaming remain on the HTTP media profile" ([reverse.md](../../../protocol/reverse.md#signed-request-transport)). The HTTP media profile streams the microphone only when the controller asks, and signs every chunk ([v1.md](../../../protocol/v1.md#media-extension)).
- Each device event uses one event challenge, and the controller issues the next one only after it handles the event. A connection accepts at most 4 events per second. Audio frames every 100 ms cannot be events.
- Streaming speech-to-text services exist and accept 16 kHz, 16-bit mono PCM over a WebSocket:
  - ElevenLabs: `wss://api.elevenlabs.io/v1/speech-to-text/realtime`, models `scribe_v2_realtime` and `scribe_v3_live`, `audio_format` `pcm_16000` (the default). Commit strategies: `manual`, `vad` (`vad_silence_threshold_secs`, 0.192 to 3.0 s) and `turn_prediction` (only `scribe_v3_live`). Opus is not in the list. The vendor says chunks of 0.1 to 1 second, and claims about 150 ms latency. Its guide also says "transcript processing starts after the first 2 seconds of audio": we must measure what that means for short sentences.
  - Deepgram Flux: `wss://api.deepgram.com/v2/listen`, events `EndOfTurn`, `EagerEndOfTurn` and `TurnResumed`, `eot_threshold` (default 0.7), `eot_timeout_ms` (default 5000). It accepts `linear16` and `opus`. It recommends 80 ms chunks and claims about 260 ms end-of-turn detection.
  - AssemblyAI: `min_turn_silence` (128 ms in `balanced` mode) and `max_turn_silence` (1280 ms in `balanced` mode); `end_of_turn` on each `Turn` message.
- These are vendor claims, not our measurements.

Desired outcome: the final text is ready about 0.3 to 0.5 s after the person stops, and the first answer audio starts within 2 s.

## Scope and compatibility

Included:

- A way for a device to send what a person says as frames while they talk, inside an encrypted connection (S003).
- How the controller turns the stream on for one connection (capability negotiation).
- Who decides that the person stopped: the controller's streaming speech-to-text, the device's own silence detection, or both.
- Barge-in: a person who talks while the device speaks.
- How the answer comes back sentence by sentence (existing `speaker.play`).
- Failure cases, privacy rules, a latency budget and a test plan.

Not included:

- Speech to text on the device. A microcontroller cannot run a good model.
- Opus. See [PCM or Opus](#pcm-or-opus) and the open decisions.
- Streaming the answer audio as frames to the device. The existing `speaker.play` queue already plays one sentence while the next one is made. See the open decisions.
- Streaming over a plain connection (`/v1/connect`), over Tailscale or over the HTTP media profile.

Compatibility:

- The `audio` event does not change. It stays the default and the fallback.
- An old controller never asks for the stream, so a new device sends whole clips as today.
- A new controller asks only a device that lists the new capability, so an old device works as today.
- No existing message gets a new field. Old validators that refuse unknown fields never see the new messages.

## Proposed behavior

All wire names in this section are proposed. They reuse existing terms where the meaning is the same: `media.frame`, `media.end`, `kind`, `sequence`, `reason` and the PCM format string of the [media extension](../../../protocol/v1.md#media-extension).

### Terms

- **Talk**: what a person says to the device, by the talk button, after the wake phrase (S004), or in the answer window after a reply (S004).
- **Stream**: one talk sent as frames while the person talks. It has the `id` of the event that opened it.
- **End of turn**: the moment the controller decides the person has finished. It can come from the controller's speech-to-text or from the device.

### Negotiation: capability `audio.stream`

A device that can stream lists the capability `audio.stream` in its `register`, with this definition:

| Field | Value |
| --- | --- |
| activation | `any` |
| args | `enabled` (boolean, required); `format` (string enum of the formats the device can send, at least `audio/pcm;format=s16le;rate=16000;channels=1`) |
| local grant | `microphone` |
| value | `{enabled:true,format}` or `{enabled:false}` |

Rules:

1. A device lists `audio.stream` only on a `/v1/secure` connection, and only while the `microphone` grant is on.
2. A controller invokes it only on a `/v1/secure` connection, after a verified discovery, with `enabled:true` and a format from the enum. It decides by the path the connection came in on, not by what the device claims.
3. The setting lasts for this connection only. A new connection starts with streaming off. The controller turns it on again after its discovery.
4. The controller turns it off with `enabled:false` when it cannot stream speech to text, for example when its vendor is down. The device then sends whole clips.
5. While streaming is on, a device MAY still send a whole `audio` event, for example when it has a reason not to stream one talk.

Old controller: it does not know `audio.stream`, never invokes it, and gets `audio` events. Old device: it does not list `audio.stream`, so the controller never invokes it.

### Wire messages

All messages travel inside the S003 encrypted connection, as the plain profile's JSON. The frames and the end are not signed. The S003 channel already proves that each message comes from the device: its keys come from an exchange that both pinned keys signed, and a changed, replayed, dropped or reordered message closes the connection. The authority to send a talk comes from the signed event that opens the stream.

**1. `audio.start`** (device to controller; a signed device event)

`{type:"audio.start",id,challenge,to:controllerKey,assignedAgent,format}`

- It uses the event challenge, like every device event, and counts toward the 4 events per second.
- `format` is the format the controller chose in `audio.stream`.
- The same rule as for `audio` applies: it needs the microphone grant, the recording sign is on, and it is sent only because the person chose to talk (button, wake phrase, or answer window). A device never sends it unprompted.
- The controller answers with the usual signed `event.ack` and issues a new event challenge. The device MAY send frames before the ack arrives. If the controller refuses the event, it closes the connection, as today.

**2. `media.frame`** (device to controller; not signed)

`{type:"media.frame",id,kind:"microphone",sequence,data}`

- `id` is the `id` of the `audio.start`.
- `sequence` starts at 0 and grows by 1 for each frame.
- `data` is standard base64 of 2 to 3,200 bytes of 16 kHz mono s16le PCM, an even number of bytes. A full frame is 100 ms, the same size as a media extension microphone chunk.
- Frames are not events. They do not use event challenges and do not count toward the 4 events per second.

**3. `media.end`** (device to controller; not signed)

`{type:"media.end",id,kind:"microphone",sequence,reason}`

- `sequence` is the number of frames sent.
- `reason` is one of the media extension's reasons:
  - `completed`: the device ended the talk (silence, a second press, or the 20-second limit).
  - `stopped`: the device stopped because the controller sent `media.stop`.
  - `revoked`: the local stop, or a grant change. The controller discards the talk.
  - `hardware_unavailable`: the microphone failed. The controller discards the talk.

**4. `media.stop`** (controller to device; not signed, like `cancel`)

`{type:"media.stop",id}`

- The controller wants no more audio for this stream. The device stops recording, turns off the recording sign, and sends `media.end` with `stopped`.
- A `media.stop` for a stream that already ended is ignored. It can only stop a capture, never start one.

### Limits and checks on the controller

The controller closes the connection when one of these is false:

- Streaming is on for this connection, and a frame or end belongs to the one open stream.
- At most one stream is open per connection. A second `audio.start`, or an `audio` event, while one is open closes the connection.
- `sequence` values are in order, with no gaps, and `media.end` has the right count.
- The total PCM of a stream is at most 640,000 bytes (20 seconds), the same as the `audio` event.
- The device does not send audio faster than real time plus a 2-second lead: at any time, the PCM received is at most (time since `audio.start` + 2 s) × 32,000 bytes. The lead covers the buffered start of the talk.
- The stream ends within 25 seconds of its `audio.start`.

A device whose unsent frames grow beyond 2 seconds of audio (64,000 bytes of PCM) closes the connection, as a media extension sender closes a consumer whose backlog grows too large.

### When a stream starts

The device opens a stream only in the windows where it may record today ([S004](S004-wake-phrase-listening.md)): the talk button, the wake phrase, or the answer window after a reply. In addition:

1. It opens the stream when its own speech detection first hears speech, not at the button press or the wake phrase. If nobody talks within 5 seconds, nothing is sent, as today.
2. The first frames hold audio from at most 500 ms before the speech started, and never from earlier than 500 ms before the wake phrase detection or the button press (S004, B002). The device sends this buffered audio at once.
3. The recording sign is on for the whole stream, from before recording starts until the stream ends.

### End of turn: who decides

Both sides decide. The first one wins.

- **The controller's speech-to-text (fast path).** A streaming service reports an end of turn about 0.2 to 0.5 s after the person stops (vendor claims). The controller starts the answer at once. It does not have to stop the device for this.
- **The device's silence detection (backstop).** The device keeps its own rule (S004: a silence between 0.6 and 2 seconds; the reference firmware uses 1.0 s). It ends the stream with `media.end` `completed`. If the controller has no end of turn yet, it asks its service for the final text at once (for example a manual commit).
- **The controller stops a long stream.** The device's silence detection can fail in a loud room (TV, music) and run to 20 seconds. The controller sends `media.stop` when its service has ended the turn and has heard no new words for 1 second.

If the service ends the turn too early (the person only paused), the device still streams until its own silence ends the talk. The controller can join the later words to the turn (see the controller section).

The answer must not wait for the device's backstop. So, while a stream is open, a `speaker.play` or `speaker.say` that arrives after at least 300 ms of silence ends the stream (`media.end` `completed`) and plays. One that arrives while the person still talks gets `{played:false}`, as today ([capabilities.md](../../../protocol/capabilities.md)).

### Barge-in: the person talks while the device speaks

Today a device stops playback when a person starts talking, and returns `{played:false}` for the call that played and for every call it then receives while the person talks ([capabilities.md](../../../protocol/capabilities.md)). This spec keeps that rule. It adds only how a device notices the person:

- **Talk button.** Every device: a press stops playback and opens a stream as usual.
- **Wake phrase during playback.** Only a device with echo cancellation (S004 already says this). The detection stops playback and opens a stream.
- **Speech during playback, without the wake phrase.** Only a device with echo cancellation. This makes the S004 answer window start when playback starts, not when it ends. The recording sign is on while the device plays. The device opens a stream only when it hears speech that is not its own output. This is an amendment to S004 and needs the owner's decision (see the open decisions).

The decision to barge in is always made on the device. A device never streams during playback to let the controller decide, because that would upload the room while the device speaks and would send the agent's own voice to speech-to-text.

The controller, on `{played:false}`: stops making and sending the rest of the answer, and treats the new stream as the next talk. A device without echo cancellation, such as the reference XIAO board today, offers barge-in by the talk button only.

### The answer, sentence by sentence

No wire change. A controller sends the answer as one `speaker.play` per sentence. The device plays the calls in the order they arrive, so the controller sends the next sentence shortly before the current one ends ([capabilities.md](../../../protocol/capabilities.md)). To start sooner, a controller can:

- make speech with a streaming text-to-speech service, and send the first sentence as soon as its audio is complete;
- send the first clause of a long first sentence as its own call;
- send the audio at 16 kHz (fewer bytes to send and to decode).

These are controller choices. A speaker stream (frames to the device while speech is made) would save more, but it is a separate protocol change.

### PCM or Opus

| | 16 kHz mono s16le PCM | Opus at 16 kHz |
| --- | --- | --- |
| Data rate | 32 KB/s; about 43 KB/s as base64 in JSON (~350 kbit/s) | about 2 to 3 KB/s (16 to 24 kbit/s) |
| Device CPU | none | an encoder on the same chip as the wake phrase detector; not measured on the XIAO ESP32-S3 |
| Device memory | small: a 2-second send queue is 64 KB; 8 MB of PSRAM is enough for much more | encoder state and frames; small |
| Added delay | none | about 20 ms frames plus encoder look-ahead |
| Speech-to-text input | ElevenLabs `pcm_16000`, Deepgram `linear16`, AssemblyAI PCM: no conversion | Deepgram accepts `opus`; ElevenLabs does not, so the controller needs a decoder (a new dependency) |
| Existing protocol term | the media extension's format string `audio/pcm;format=s16le;rate=16000;channels=1` | none |

Decision proposed: PCM is the required format. A home network and a relay carry 350 kbit/s easily. Opus helps only on a slow uplink, such as a phone hotspot behind a relay ([S006](S006-public-relay.md)). A later spec can add an Opus format string to the `audio.stream` enum without other changes.

### Failure cases

| Case | Device | Controller | Person |
| --- | --- | --- | --- |
| Wi-Fi drops during the talk | The connection closes. The stream is lost. The device shows that it did not hear (for example a confused face) and reconnects with backoff. It does not resend the talk: a reconnect never resubmits a capture ([reverse.md](../../../protocol/reverse.md#authentication-and-lifecycle)). | It discards the open stream and any part of its text, and closes its speech-to-text session. It never delivers half a sentence. | Says it again. |
| Speech-to-text service down when the stream starts | Streams as usual. | It keeps the PCM of the stream in memory. At `media.end` it sends the whole clip to batch speech to text (today's path). It also turns streaming off with `audio.stream` `enabled:false` until the service is back. | Waits about as long as today, minus the upload, which already happened. |
| Service fails during the stream | Streams as usual. | Same as above: it has all the PCM, and uses batch speech to text at `media.end`. | Same. |
| Service gives no end of turn | Ends the talk at its own silence. | Asks the service for the final text at `media.end`. | Waits about as long as today, minus the upload. |
| Service ends the turn too early | Keeps streaming to its own silence. | Joins the later words (controller section). | Nothing lost. |
| Loud room, no silence | Would run to 20 s. | Sends `media.stop` (rule above). | Gets an answer. |
| Local stop during the stream | Stops at once, sends `media.end` `revoked`. | Discards the talk and its text. | Nothing is delivered. |
| Microphone fails | Sends `media.end` `hardware_unavailable`. | Discards the talk. | The device shows an error. |
| Controller closes the connection for a broken rule | Reconnects. | Logs the reason. | Says it again. |
| Old controller or old device | Sends whole `audio` clips. | Gets whole clips. | As today. |

### Privacy

- A device streams only after the talk button, after the wake phrase, or in an answer window (S004), and only from the moment it hears speech. It never streams while it only listens for the wake phrase. Continuous upload is not possible in this design.
- A stream holds at most 500 ms of audio from before the speech, and lasts at most 20 seconds of audio.
- The recording sign is on for the whole stream. The local stop ends it at once, and the controller discards it.
- The controller refuses frames that do not belong to an open stream and closes the connection.
- The controller sends the audio to the same speech-to-text service as today, while the person talks instead of after. The `hearing` field of activity updates already names that service on the device's display ([v1.md](../../../protocol/v1.md#signed-activity-updates-for-displays)).
- The controller keeps the PCM in memory only until it has the text (and its optional voice match). It does not store it unless its operator chose to store clips today.
- On a device with echo cancellation and the S004 amendment above, the microphone runs while the device speaks, and the recording sign shows it. Nothing is sent unless the device hears a person.

### Latency budget

Times from the end of the person's speech. "Before" is the measurement of 2026-12-13. "After" values are proposed targets, not measurements.

| Step | Before | After, stream only | After, stream and faster answer audio |
| --- | --- | --- | --- |
| End of speech decided | 1.0 s (device silence) | ~0.3 s (service end of turn; device backstop 1.0 s) | ~0.3 s |
| Audio upload | ~0.8 s | ~0.05 s (the last frame) | ~0.05 s |
| Final text | 0.5 s | ~0.1 s after the end of turn | ~0.1 s |
| Check if the words are for the agent | 0.8 s, in parallel | in parallel, can start on partial text | in parallel |
| First sentence from the agent | 0.7 s | 0.7 s | 0.7 s |
| Speech for it, sent and started | ~1.3 s | ~1.3 s | ~0.6 s (streaming text to speech, first clause) |
| **Total to first answer audio** | **~4.4 s** | **~2.5 s** | **~1.8 s** |
| Final text ready after end of speech | ~2.3 s | ~0.4 s | ~0.4 s |

## Acceptance and rollout

### SDK (on a computer)

- [ ] `ReverseHub` invokes `audio.stream` only on `/v1/secure`, accepts `audio.start`, `media.frame` and `media.end`, sends `media.stop`, and gives the PCM to the controller frame by frame.
- [ ] `DeviceConnection` lists `audio.stream` only on `/v1/secure`, and sends a talk as a stream when streaming is on, else as an `audio` event.
- [ ] Each limit above closes the connection: frames with no open stream, a second stream, a gap in `sequence`, too much audio, audio faster than real time plus 2 s, a stream longer than 25 s.
- [ ] An old hub (without `audio.stream`) and a new device exchange whole clips. A new hub and an old device do too.
- [ ] A dropped connection during a stream gives the controller no text.

### Physical test with the real toy

Setup: the toy (XIAO ESP32-S3 Sense with the reference firmware and the wake phrase model) 1 m from a Mac speaker, in a quiet room. The controller runs on a computer on the same network, over `/v1/secure`. A second microphone on the Mac records the room, so a script can find when the toy starts to answer.

The script, for each run:

1. Makes the sentence with `say -o talk.aiff "<wake phrase>, how are you doing?"` and plays it with `afplay`. The end of speech is the start time plus the length of the file, less its trailing silence.
2. Reads from the controller log when the final text was ready, and when the first `speaker.play` was sent.
3. Finds in the room recording when the toy's speaker started.

Cases (20 runs each where it applies; report the median and the 90th percentile):

| # | Case | Pass |
| --- | --- | --- |
| 1 | Short question, streaming off (baseline) | records today's numbers |
| 2 | Short question, streaming on | final text median ≤ 0.5 s after end of speech; first answer audio median ≤ 2.5 s (≤ 2.0 s with faster answer audio) |
| 3 | 15-second sentence with a 700 ms pause in the middle | no words lost |
| 4 | 25-second monologue | the stream ends at 20 s of audio |
| 5 | Wake phrase, then silence | no `audio.start` and no frames (controller log; count and size of encrypted messages on the wire) |
| 6 | Wi-Fi drop during the talk (block the toy at the access point) | no text delivered; the toy shows it did not hear; it reconnects |
| 7 | Speech-to-text service down (wrong key, or block its host) | the answer still comes, by batch speech to text; streaming turns off |
| 8 | Loud room (play TV audio with `afplay` behind the toy) | `media.stop` ends the stream within 2 s of the end of the question |
| 9 | Local stop during the talk | `media.end` `revoked`; nothing delivered |
| 10 | Talk button during a long answer | playback stops within 200 ms; no more sentences are sent; the new question is answered |
| 11 | Wake phrase during an answer (echo cancellation build only) | same as case 10; no wake from the toy's own voice in 20 answers |
| 12 | Old firmware with the new controller, new firmware with an old controller | whole clips, as today |
| 13 | Through a relay (S006) | same results as case 2, plus the relay's delay |

Rollout: opt-in on the controller. A device turns it on with a build option first. If streaming fails, the controller turns it off with `enabled:false`, and the device goes back to whole clips with no firmware change. When an implementation passes, the terms move to [reverse.md](../../../protocol/reverse.md) and [capabilities.md](../../../protocol/capabilities.md), and the reverse.md sentence that keeps live audio on the HTTP media profile changes.

## Controller side (AI Maestro)

This part is not protocol. It describes how one controller, AI Maestro, uses the stream. Its own spec lives in its repository.

1. After discovery, if the device lists `audio.stream`, the connection is `/v1/secure`, and a streaming speech-to-text service is set up, invoke `audio.stream` with `enabled:true` and PCM.
2. On `audio.start`, open a session with the service (for example ElevenLabs `scribe_v2_realtime` with `pcm_16000` and `commit_strategy=vad`, or `scribe_v3_live` with `turn_prediction`). Forward each frame as it arrives. Keep the PCM in memory.
3. On the service's end of turn (a committed transcript), send the text into the same input path that the text of an `audio` clip uses today. Start the check "is it for the agent?" on partial text, so it is done by then.
4. If the service commits more words before the first answer sentence plays, cancel the draft answer and send the joined text. After the first sentence plays, treat new words as a new talk.
5. Run the voice match on the stream's PCM at `media.end`, in parallel with the answer, as for a clip today.
6. If the service fails, use the batch speech to text on the stream's PCM at `media.end`, and turn streaming off until the service works again.
7. On `{played:false}`, stop making the rest of the answer. Drop a transcript that only repeats the words the agent just spoke (an echo guard for devices without echo cancellation).
8. Log the time from end of speech to final text, and to the first `speaker.play`, so the test plan can read it.
9. Faster answer audio: streaming text to speech, and the first clause as its own `speaker.play`.

## Open decisions

1. **Barge-in without the wake phrase.** Should a device with echo cancellation open its answer window when playback starts (the S004 amendment above)? It shows the recording sign while the device speaks. Blocks only case 11 and that amendment.
2. **Echo cancellation on the XIAO ESP32-S3.** Is it worth testing an echo canceller (for example Espressif's audio front end) next to the wake phrase detector? Its CPU and memory cost are not measured. Without it, barge-in is by button only.
3. **Resend after a Wi-Fi drop.** Should a device be allowed to resend a talk that broke mid-stream as one `audio` event within 10 seconds, with the stream's `id` so the controller can skip a duplicate? Today's rule says a reconnect never resubmits a capture. This spec keeps that rule.
4. **Streaming without S003.** Should Linux kiosks on Tailscale (`/v1/connect`) stream too? They would need a signature on each frame, or a decision that Tailscale's encryption is enough. This spec allows `/v1/secure` only.
5. **Opus.** Add an Opus format later for slow uplinks behind a relay? It needs a CPU measurement on the board and a decoder on the controller.
6. **Speaker stream.** Is a stream of answer audio to the device (frames while speech is made) worth a second spec, after this one is measured?
7. **Which service first.** ElevenLabs realtime (the controller already uses ElevenLabs for batch hearing) or another vendor with stronger end-of-turn detection (Deepgram Flux, AssemblyAI)? This is a controller choice, but the latency targets depend on it. The ElevenLabs note that "transcript processing starts after the first 2 seconds of audio" must be measured with short questions first.
8. **Device silence while streaming.** Should a streaming device shorten its own silence backstop (for example to 0.8 s)? It makes the backstop faster but can cut a slow speaker short. This spec keeps the S004 range.
