# S007 — Expressions on a device's face

| Field | Value |
| --- | --- |
| Status | Accepted (owner, 2026-12-04); SDK and reference controller implemented, devices pending |
| Date | 2026-12-04 |
| Owner | Unassigned |
| Work | [F013](../backlog/F013-expressive-eyes.md); related [F008](../backlog/F008-esp32-eyes-and-ears.md), [S001](S001-portable-agent-avatars.md) |
| Sources | Owner request, 2026-12-04: the toy's eyes must show the emotions of the conversation between the agent and the person, including icons such as hearts, and the agent decides them. Prior art read 2026-12-04: [espp expressive_eyes](https://components.espressif.com/components/espp/expressive_eyes/examples/example) (neutral, happy, sad, angry, surprised and a look direction, for ESP-IDF); [FluxGarage RoboEyes](https://www.arduinolibraries.info/libraries/flux-garage-robo-eyes) (moods such as happy, tired and angry; GPL-3.0, studied and not copied); Adafruit Uncanny Eyes, through [TeensyEyes](https://github.com/MichaelMeissner/TeensyEyes) (eyelids, gaze and blinks on round GC9A01 displays) |

## Problem and evidence

A device can show text (`display.text`) and a picture (`display.image`) ([capabilities.md](../../../protocol/capabilities.md)). It cannot show an expression.

The toy board (F008) has two round displays as eyes. Today the eyes follow only the board's own state: asleep, setting up, listening, thinking and talking. These are technical states. They do not show what the conversation feels like: a joke, a kind word, a question the agent does not understand. The agent knows these things, the device does not.

A picture is not a good carrier for an expression. A JPEG for each change is large and slow, and the device cannot animate it: no blinking, no looking around, no smooth change from one expression to the next.

Observed facts:

- Open eye libraries agree on a small set of named expressions (neutral, happy, sad, angry, surprised, tired) plus a look direction. They animate the change between two expressions on the device.
- On the toy, the eyes board draws about 4 frames a second (no SPI DMA on the XIAO ESP32-C5, see F008). Smooth expressions need more; that is a hardware matter for F013, not for this specification.

## Scope and compatibility

Included: a typed capability `display.expression`, its arguments, its grant, how long an expression stays, and how it combines with the device's own states and signs.

Not included: how a controller chooses an expression (that is the controller's design), pictures or animations sent by the controller, any code on the device, and reports from the device about the person's emotions. A device never sends a guess about a person's emotion.

Old controllers do not know the capability and never call it. A device that has no face does not advertise it. Nothing else changes.

## Proposed behavior

### The capability

| Capability | Arguments | Local grant | Activation |
| --- | --- | --- | --- |
| display.expression | expression (enum, required); intensity (number 0–1, optional); durationMs (integer 0–600000, optional); look (enum, optional); icon (one emoji, optional) | display.expression | active |

- `expression` names the expression. The protocol list is: `neutral`, `happy`, `laughing`, `excited`, `love`, `shy`, `wink`, `surprised`, `curious`, `confused`, `skeptical`, `sad`, `scared`, `angry`, `sleepy`, `bored`.
- A device advertises in its `capabilityDefinitions` only the names it can show, as the enum of `expression`. It always includes `neutral`. A controller sends only advertised names; any other value is `invalid_arguments`, as for every typed capability.
- `intensity` is how strong the expression is, from 0 (barely) to 1 (full). Default 1. A device that cannot show degrees shows any value above 0 as full.
- `durationMs` is how long the expression stays. After it, the device changes back to `neutral`. Default 4000. The value 0 keeps the expression until the next call.
- `look` is where the eyes look: `center`, `left`, `right`, `up` or `down`. Default: the device chooses, and keeps its own small eye movements.
- `icon` is one Unicode emoji, for strong emphasis: the eyes become the emoji (for example 🍕, ✈️ or ❤️) for `durationMs`, then the device shows `neutral`. It is a fully qualified RGI emoji sequence as Unicode defines it, at most 32 UTF-8 bytes. Unicode names the icons, so this protocol keeps no list of its own. A device advertises the emoji it can draw as the enum of `icon`, at most 128; a device without that enum shows no icons, and a controller sends none to it. `expression` stays required with an icon: it is the feeling the icon carries, for a device that shows anything besides the icon, and for the logs. `intensity` and `look` do not apply to an icon.
- The device answers `{shown:true}`. It answers `{shown:false}` when it cannot show the expression now (see the order below), and the call is not an error.

### Each name

The protocol gives the meaning, the device gives the drawing. `love` shows hearts or the device's equivalent. With `icon`, the device draws that emoji from its own artwork, for example an open emoji set such as Noto Emoji (Apache 2.0). `wink` closes one eye. `laughing` may close the eyes into arcs. `sleepy` half-closes them. A device may draw icons, such as hearts or stars, when the name asks for them; the controller never sends the drawing.

### Order with the device's own states

The device shows, from the most important:

1. The visible capture and listening signs ([capabilities.md](../../../protocol/capabilities.md#visible-capture-indication), [S004](S004-wake-phrase-listening.md)). An expression never hides, covers or replaces them.
2. Setup and no-controller states. When the controller is gone, the device clears the expression and shows its own state.
3. The expression from the controller.
4. The device's reflexes: blinking and small eye movements. They continue during an expression unless the expression itself sets the eyes, as `wink` or `love` do.

When a person starts to talk, the device may show attention (for example, wide eyes looking ahead) over the expression, and goes back to the expression after.

### Rate, grants and reset

- A new call replaces the current expression at once. Expressions are never queued, unlike `speaker.play`.
- A controller sends at most 4 calls a second. A device may ignore calls above this rate and answer `{shown:false}`.
- The grant `display.expression` is local and off by default, like the other outputs. The local stop turns it off and clears the expression. A transfer resets it. An assignment or grant change clears the expression.
- Expressions are not captures. They need no capture sign.
- The device never runs controller code, never fetches a resource for an expression or an icon, and never accepts a drawing in this call. An icon is a name for a drawing the device already has.

## Acceptance and rollout

Proposed budgets, not measured results:

- The SDK validates the arguments with the existing schema rules, and refuses names the device did not advertise. Tests on a computer.
- The reference controller offers the capability to an agent as a tool with the advertised names.
- On the toy (F013): every advertised name is shown within 200 ms of the call, a timed expression changes back to `neutral` within 500 ms of `durationMs`, the local stop clears it within one second, and the listening sign stays visible during every expression. Physical-device test, recorded on video.
- Rollout: opt in per device by the owner's grant. Rollback: turn the grant off; the device shows only its own states, as today.

## Open decisions

- The final list of names (16 here). Owner: the project owner. It blocks F013's eyes firmware.
- Whether `intensity` is needed, or the list alone is enough.
- Icons (added 2026-12-04, owner request: "the eyes can become the emoticon when trying to do a lot of emphasis"): which emoji a toy draws is the device's choice; the first toy set is about 60 (faces, symbols, food, travel, weather, animals, activities).
- Whether an S001 avatar package can bring its own clips for these names, so a kiosk avatar shows the same expressions. Owner: S001.
