# S014 — Streamed playback: the answer plays while it is made

| Field | Value |
| --- | --- |
| Status | Proposed; the owner asked for the work on 2026-12-13 ("do the streaming improve"). Implemented in the SDK and the ESP32 client (F018); physical test pending. Wire names are proposed until an implementation passes it. |
| Date | 2026-12-13 |
| Owner | Unassigned |
| Work | [F018](../backlog/F018-streamed-playback.md); follows [S012](S012-streamed-talk.md) (its decision 6, "speaker stream: not now"); related [S003](S003-encrypted-home-network-connection.md), [S004](S004-wake-phrase-listening.md), [F008](../backlog/F008-esp32-eyes-and-ears.md) |
| Sources | Timings measured on 2026-12-13 on a XIAO ESP32-S3 Sense toy with the reference firmware, streamed talk (S012) and a controller that makes speech with a cloud text-to-speech service (below) |

## Problem and evidence

With streamed talk (S012) the text is ready about 0.1 s after the person stops. The answer audio is now the slowest part. Today a controller makes the speech for a whole sentence, sends it as one `speaker.play` WAV, and the device plays it after the whole WAV arrived ([capabilities.md](../../../protocol/capabilities.md)).

Measured on 2026-12-13, end of speech to first sound: 2.1 to 2.4 s.

| Step | Time |
| --- | --- |
| Final text (streamed speech to text) | 0.08 s |
| Agent makes its first sentence | ~0.95 s |
| Controller makes the speech for the whole sentence, sends it, device starts to play | 1.0 to 1.4 s |

The device log for one sentence: `Received 66691 bytes in 43 ms`, then `speaker.play: 16000 Hz, 1 ch, 1.2 s` about 0.3 s later. The transfer is fast. The time goes to waiting for the whole sentence's speech before anything is sent, then to receiving, decoding and checking one large message before the first sample plays.

Streaming text-to-speech services send the first audio bytes a short time after the request, then the rest faster than real time. If the device plays those bytes as they arrive, the first sound comes about when the first bytes come, not when the last bytes come.

Desired outcome: the first sound starts at most about 0.5 s after the controller asks for the first sentence's speech, so end of speech to first sound is about 1.5 s.

## Scope and compatibility

Included:

- A way for a controller to send answer audio to a device as PCM frames inside `/v1/secure`, while the speech is made.
- Negotiation by a capability the device lists, `speaker.stream`.
- What the device does with the frames: a buffer, when to start, what to do when frames come late, limits, and interruption.
- How the answer window, the echo rule (the microphone is paused while the device speaks) and barge-in stay correct.
- Failure cases, privacy, a latency budget and a test plan.

Not included:

- Compressed formats (Opus, MP3). The reference device has no decoder, and the services the controller uses offer 16 kHz PCM. A later spec can add a format string to the enum.
- Streams over `/v1/connect`, Tailscale or the HTTP media profile.
- One stream for a whole multi-sentence answer. See [Decisions](#decisions).

Compatibility:

- `speaker.play` and `speaker.say` do not change. They stay the default and the fallback.
- An old controller never invokes `speaker.stream`, so a new device gets whole clips as today.
- A new controller invokes it only on a device that lists it, so an old device gets whole clips as today.
- No existing message gets a new field. The messages reuse the names of S012 and of the [media extension](../../../protocol/v1.md#media-extension) (`media.frame`, `media.end`, `kind`, `sequence`, `reason`, the PCM format string) with a new `kind`, `speaker`.

## Proposed behavior

All wire names here are proposed.

### Terms

- **Playback stream**: the audio of one `speaker.stream` call, sent as frames.
- **Open**: the device accepted the call and is still receiving its frames.
- **Pending**: the device accepted the call and has not answered it yet (it receives, waits or plays).

### Capability `speaker.stream`

A device that can play a stream lists `speaker.stream` in its `register`:

| Field | Value |
| --- | --- |
| activation | `active` (as `speaker.play`) |
| args | `format` (string enum, required): at least `audio/pcm;format=s16le;rate=16000;channels=1` |
| local grant | `speaker` (the same grant as `speaker.play`) |
| value | `{played:true}` when the whole stream played, `{played:false}` when it stopped early or did not play |

Rules:

1. A device lists `speaker.stream` only on a `/v1/secure` connection, and only while the `speaker` grant is on.
2. A controller invokes it only on a `/v1/secure` connection, decided by the path the connection came in on. The SDK hub refuses it on any other path (`secure_only`), as it refuses `audio.stream`.
3. The stream's `id` is the `id` of the signed `invoke` request. The controller signs that request; its signature and challenge are the authority to play.
4. The device answers the call when the stream ends: after the last sample played, or when it stopped. So the call takes as long as `speaker.play` for the same audio, and its result means the same thing.

### Wire messages

All travel inside the S003 encrypted connection as plain-profile JSON. The frames and the end are not signed, for the reason S012 gives: the S003 channel already proves the sender, and a changed, replayed, dropped or reordered message closes the connection.

**1. The call** (controller to device; signed, as every `invoke`)

`{type:"invoke",id,challenge,to,capability:"speaker.stream",args:{format}}`

The device checks it like `speaker.play` (grant, active device, arguments). Then:

- A person is talking at the device: it answers at once with `{played:false}`, the `speaker.play` rule ([capabilities.md](../../../protocol/capabilities.md)), including the S012 rule that a talk with at least 300 ms of silence ends and the answer plays.
- Another playback stream is still open (its `media.end` has not arrived), or two calls are already pending: it answers `denied`.
- Otherwise the stream is open. The device answers later (rule 4).

**2. `media.frame`** (controller to device; not signed)

`{type:"media.frame",id,kind:"speaker",sequence,data}`

- `id` is the call's `id`. `sequence` starts at 0 and grows by 1.
- `data` is standard base64 of 2 to 8,000 bytes of PCM in the call's format, an even number of bytes. 8,000 bytes is 250 ms at 16 kHz; larger frames than S012's mean fewer messages for a small device to take while the speech arrives faster than real time.
- The controller sends frames right after the call, on the same connection, without waiting for an answer (the answer comes at the end). The hub sends them after it forwarded the call, so they arrive in order.

**3. `media.end`** (controller to device; not signed)

`{type:"media.end",id,kind:"speaker",sequence,reason}`

- `sequence` is the number of frames sent.
- `reason`:
  - `completed`: no more audio. The device plays what it has, then answers `{played:true}`.
  - `stopped`: the controller wants silence now. The device stops playback at once, drops the audio it has not played, and answers `{played:false}` for this stream and for every earlier stream still pending.

The device sends nothing new. Its only answer is the signed result of the call.

### Checks on the device

The device closes the connection when one of these is false, for a frame or end with the `id` of the open stream:

- The fields are exactly the ones above, `kind` is `speaker`, and `sequence` is the next one.
- `data` is valid standard base64 of 2 to 8,000 bytes, an even number.
- The stream's total PCM is at most 256,000 bytes (8 s at 16 kHz). A controller with more audio ends the stream and opens the next one.

A frame or end with any other `id` is ignored: it belongs to a stream the device already answered (a person talked, the controller stopped it) or refused, and the controller could not know yet. It never starts anything.

Other limits:

- At most 2 pending calls, and only the newest may be open. So the device holds at most two streams: one playing and one arriving behind it, about 16 s of audio.
- While any stream is pending (open, or ended and not yet answered), the device answers `speaker.play` and `speaker.say` with `denied`. A controller that falls back to `speaker.play` waits for the stream's answer first. (A call that waited behind a pending stream would hold the task that answers it on a small device.)
- A stream that gets no new audio for 5 s, and has not ended, stops (`{played:false}`), so a controller that broke off does not hold the speaker.
- A `cancel` for a pending call (the controller gave up on it) stops playback like `stopped`.

### When playback starts, and late frames

- **Start threshold.** A stream that finds the speaker idle starts when 250 ms of audio (8,000 bytes) is buffered, or when its `media.end` `completed` arrived with less. This absorbs uneven arrival of the first frames.
- **A stream behind another** plays right after it, with no gap and no threshold, if its audio is there.
- **Underrun.** When the buffer runs dry before the stream's end, the speaker plays silence and the device waits until 250 ms is buffered again or the end arrives. An underrun counts as speaking: the microphone stays paused and no answer window opens. The device logs how many underruns a stream had.
- **Pacing.** The two-stream limit bounds what the device holds, but the queue wait counts toward the call's timeout (15 s in the reference hub). So the controller opens the next stream at most about 6 s before the current one ends, and best shortly before, as it sends the next `speaker.play` today. A call that times out is cancelled, and a `cancel` stops every pending stream.

### The answer window, echo and barge-in

These keep the S004 and S012 rules, with "playing" meaning "a playback stream is pending":

- **Talk ends before playback.** Checked when the call arrives, as for `speaker.play` (above).
- **The microphone is paused while the device speaks.** On a device without echo cancellation the wake phrase detector does not listen from the moment a stream is accepted until the last pending stream finished, underruns included.
- **Answer window.** It opens after the last pending stream played to the end (the reference firmware waits 700 ms, as after `speaker.play`). A stream that arrives first cancels it, as a `speaker.play` does today.
- **Barge-in.** The talk button (every device), or the wake phrase on a device with echo cancellation, stops playback at once: every pending stream answers `{played:false}`. The controller stops making the rest of the answer, as on `{played:false}` today.

### Device memory

The reference ESP32 keeps one ring buffer in PSRAM for the pending streams: 2 × 256,000 bytes plus a margin for audio of stopped streams it has not discarded yet. Frames are written into it by the task that reads the connection and read by a separate speaker task. The connection task never waits for the speaker, so pings, the talk stream (S012) and answers keep flowing.

### Failure cases

| Case | Device | Controller | Person |
| --- | --- | --- | --- |
| Connection drops during a stream | Stops playback, drops every pending stream | Its pending calls fail; it stops making speech | Hears the answer cut off |
| Text-to-speech service fails mid-sentence | Plays what came; stops after 5 s without audio if nothing else comes | Sends `media.end` `stopped` (or `completed` with what it had), then falls back to its other speech path for the rest | A short cut, then the rest |
| Frames come late (slow network or service) | Underrun: silence, then plays on after 250 ms buffered | Nothing | A short pause |
| A person presses the talk button | Stops; every pending stream `{played:false}` | Stops the answer; the new talk is the next question | Is heard |
| Controller stops the answer | `stopped`: silence at once | Its calls answer `{played:false}` | Silence |
| Old device or old controller | Whole clips | Whole clips | As today |

### Privacy and trust

- Playing needs the owner's `speaker` grant and the controller's signed call. The frames carry only audio for a call the device accepted; they cannot start anything, change a setting or reach another capability.
- The device plays the PCM and keeps nothing. No URL or file path is ever taken.
- The local stop turns the `speaker` grant off and stops every pending stream.
- Nothing about the stream changes the microphone rules: the microphone is paused while the device speaks, and S012 decides what is recorded.

### Latency budget

Times from the moment the controller asks for the first sentence's speech. "After" values are targets, not measurements.

| Step | Before (`speaker.play`) | After (`speaker.stream`) |
| --- | --- | --- |
| Service sends the first audio bytes | not used | ~0.15 to 0.3 s (vendor claims; to be measured) |
| Whole sentence made | ~0.6 to 1.0 s | in the background |
| Sent and checked on the device | ~0.1 to 0.3 s | per frame, a few ms |
| Device buffer before the first sound | the whole clip | 250 ms of audio, which a faster-than-real-time service fills in less than 250 ms |
| **First sound** | **1.0 to 1.4 s** | **~0.3 to 0.5 s** |

## Acceptance and rollout

### SDK (on a computer)

- [ ] The hub refuses `speaker.stream` on a path other than `/v1/secure`, sends a stream's frames only after it forwarded the call, and drops the stream when the call is answered or the connection closes.
- [ ] A controller can open a stream, write PCM as it comes, end or stop it, and read `{played}`.
- [ ] Each device check closes the connection: wrong `kind`, a gap in `sequence`, a frame over 8,000 bytes or odd, more than 256,000 bytes.
- [ ] Frames for an answered or refused stream are ignored, not fatal.
- [ ] An old device (no `speaker.stream`) gets `speaker.play`; an old hub never invokes `speaker.stream`.

### Physical test with the real toy

Setup as in S012: the toy 1 m from a Mac microphone that records the room, the controller on the same network over `/v1/secure`.

| # | Case | Pass |
| --- | --- | --- |
| 1 | Short question, `speaker.play` (baseline) | records today's numbers |
| 2 | Short question, `speaker.stream` | first sound median ≤ 0.5 s after the controller asked for speech; end of speech to first sound median ≤ 1.6 s |
| 3 | Three-sentence answer | no gap longer than today's between sentences; no underrun on a home network |
| 4 | Slow network (throttle at the access point) | underruns are short pauses; the answer finishes |
| 5 | Talk button during the answer | silence within 200 ms; every pending call `{played:false}`; the new question is answered |
| 6 | Wi-Fi drop during the answer | playback stops; the toy reconnects |
| 7 | Answer window after a streamed answer | opens after the last sentence; no wake or talk from the toy's own voice in 20 answers |
| 8 | Old firmware with the new controller, new firmware with an old controller | whole clips, as today |
| 9 | The toy's volume | unchanged: the stream plays at the device's own volume setting |

Rollout: opt-in on the device with a build option, then on the controller when the device lists the capability. Rollback: a controller stops invoking `speaker.stream` and sends whole clips; no firmware change is needed. When an implementation passes, the terms move to [capabilities.md](../../../protocol/capabilities.md) and [reverse.md](../../../protocol/reverse.md), and the reverse.md sentence that keeps raw PCM speaker streaming on the HTTP media profile changes.

## Controller side (AI Maestro)

Not protocol; the controller's own repository holds its design.

1. If the device lists `speaker.stream` and the connection is `/v1/secure`, make each sentence with a streaming text-to-speech request in the device format (16 kHz PCM), open a stream, and write each chunk as it arrives.
2. Keep the sentence-by-sentence behaviour: one stream per sentence (or group of sentences), opened shortly before the previous one ends; at 256,000 bytes end the stream and open the next.
3. Any loudness change must work chunk by chunk (no look at the whole clip) and must never make the audio louder than the whole-clip path did.
4. On `{played:false}` stop making the rest of the answer. If the service fails, stop the stream and finish with the whole-clip path.
5. Log the time from asking for speech to the first chunk sent.

## Decisions

Design choices made in this spec, open for the owner to change:

1. **One stream per sentence, not per answer.** The call's result keeps `speaker.play`'s meaning and timeout; the device holds at most 16 s; the controller's sentence pipeline does not change shape.
2. **The device answers at the end, signed.** No new device-to-controller message: `{played}` comes in the signed result, as for `speaker.play`.
3. **16 kHz mono PCM only.** No decoder on the device.
4. **250 ms start threshold.** A guess to be checked on the toy (case 3 and 4); the device may change it without a protocol change.
