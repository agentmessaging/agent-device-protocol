# S013 — What opened a talk

| Field | Value |
| --- | --- |
| Status | Accepted (owner, 2026-12-13); implemented in the SDK and the ESP32 client (F017), physical test pending |
| Date | 2026-12-13 |
| Owner | Unassigned |
| Work | [F017](../backlog/F017-what-opened-a-talk.md); related [S004](S004-wake-phrase-listening.md), [S012](S012-streamed-talk.md) |
| Sources | Owner decision, 2026-12-13: a talk opened by the wake phrase may skip the controller's check that the words are for the agent. Timings measured that day on a XIAO ESP32-S3 Sense toy with streamed talk (S012) and its controller (below). |

## Problem and evidence

A controller can check that what a person said is for the agent before the agent answers. People near a device talk to each other, and the follow-up window after a reply (S004) records without the wake phrase. One controller does this check with a small language model.

Measured on 2026-12-13, with streamed talk (S012): the text is ready about 0.1 s after the person stops, and then the check holds the first answer audio for 0.8 to 2.7 s.

The device consumes the wake phrase. The text the controller gets ("How are you doing?") does not contain the agent's name. So the controller cannot tell a talk the person opened on purpose (wake phrase, talk button) from one the device recorded in the follow-up window. Today it must check every talk.

Desired outcome: the controller knows what opened the talk, and can skip its check when the person opened the talk on purpose.

## Scope and compatibility

Included: one optional field on the two signed events that carry a talk, `audio` ([reverse.md](../../../protocol/reverse.md#device-events-and-input)) and `audio.start` (S012); how the SDK checks it and gives it to the controller's host.

Not included: what a controller does with it. The check, and the choice to skip it, belong to each controller.

Compatibility:

- The field is optional. An old device does not send it, and the controller treats the talk as `follow_up` (below), as it treats every talk today.
- A controller whose validator refuses unknown fields closes the connection when a new device sends it. So a device sends it only to a controller that accepts it. For the SDK hub, that is every hub that has this spec. Old SDK hubs and new devices: see [Acceptance and rollout](#acceptance-and-rollout).

## Proposed behavior

### The field `openedBy`

`audio` and `audio.start` take an optional `openedBy`, one of:

| Value | The talk started because |
| --- | --- |
| `wake_phrase` | the device heard its wake phrase (S004) |
| `talk_button` | the person pressed the talk control |
| `follow_up` | the device recorded in the follow-up window after a reply (S004), without the wake phrase |

The names reuse the terms of S004 and S012. The event bodies become:

- `{type:"audio",id,challenge,to:controllerKey,assignedAgent,data}`, optionally with `openedBy`
- `{type:"audio.start",id,challenge,to:controllerKey,assignedAgent,format}`, optionally with `openedBy`

Rules:

1. The device signs the field with the rest of the event. It names the path that started this recording, not a later one.
2. A value outside the list closes the connection, as any invalid event does.
3. A missing field means `follow_up`: the controller does what it does today. This is the safe default, because a controller that skips a check skips it only on a claim it received.
4. The SDK hub gives the field to its host with the talk: on the streamed `Talk`, on a whole clip, in the context of the speech-to-text call, and on the `device.input` that carries the words.

### Trust

`openedBy` is the device's claim, like `via` and like the text. It is not proof, and it grants nothing. A paired device is already trusted to send what a person says. A device that lies can only make its agent answer words that were not for it. A paired device can already do that today, by sending text that names the agent. It cannot add a recipient, a privilege or an instruction.

A controller MAY skip its addressee check for `wake_phrase` and `talk_button`. It SHOULD keep the check for `follow_up` and for a missing field.

## Acceptance and rollout

On a computer:

- [x] The SDK hub accepts `openedBy` on `audio` and `audio.start`, closes the connection on any other value, and gives the value to the host on the `Talk`, the clip, the speech-to-text context and `device.input`.
- [x] A talk without the field reaches the host without `openedBy`.
- [x] `DeviceConnection.audio()` and `DeviceConnection.talk()` send it when asked, and refuse a value outside the list.
- [x] The ESP32 client sends `wake_phrase`, `talk_button` or `follow_up` from the path that started the recording, on both the whole clip and the stream.

On the toy (physical test, after the controller uses the field): a wake-phrase talk answers without the check; a follow-up talk keeps it.

Rollout: an old SDK hub refuses the unknown field and closes the connection. Update the controller before the firmware. A device firmware that must work with old hubs can leave the field out.

When an implementation passes the physical test, the field moves to [reverse.md](../../../protocol/reverse.md).

## Decisions

1. **Skip the check for a wake-phrase talk: yes** (owner, 2026-12-13). The same for the talk button: a press is explicit. A follow-up talk keeps the check.
2. **Missing or unknown means follow-up.** The safe default keeps today's behavior.
