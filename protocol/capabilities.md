# Typed capabilities, owner extensions and local indicators

A signed `register` advertises `capabilities` and `capabilityDefinitions`. Each definition declares `activation` (`active` or `any`) and an `args` schema. `invoke` adds optional `args`; omission means `{}`. Unknown fields, missing required fields, wrong types and oversized arguments return signed `invalid_arguments`. A controller MUST reject undeclared operations and enforce the active-device rule before sending sensors or output.

Schemas use a bounded subset: a flat object, at most 16 properties, an explicit required list, and `additionalProperties:false`. Custom arguments may be strings with a required UTF-8 byte bound up to 4096, booleans, or finite numbers/integers with explicit minimum and maximum. A string enum contains 1–32 bounded strings. Nested objects, arrays, arbitrary schema references and code are not supported. Built-in image data has its separately specified larger bound.

| Capability | Arguments | Local grant | Activation |
| --- | --- | --- | --- |
| device.health | empty object | ownership | any |
| camera.snapshot | empty object | camera and working visible indicator | active |
| display.text | text, up to 4096 UTF-8 bytes; optional style (fit, ticker, number) and durationMs 0–600000 when the device lists them | display.text | active |
| display.image | mime (image/jpeg or image/png), standard base64 data, decoded maximum 256 KiB | display.image | active |
| display.expression | expression (one of the names the device lists), optional intensity 0–1, durationMs 0–600000, look (center, left, right, up, down), icon (one emoji the device lists) | display.expression | active |
| speaker.say | text, up to 500 UTF-8 bytes | speaker.say | active |
| speaker.play | mime (audio/wav), standard base64 data, decoded maximum 384 KiB | speaker.play | active |
| network.add | ssid (1–32 UTF-8 bytes), password (0–63 UTF-8 bytes) | network | any |
| network.remove | ssid (1–32 UTF-8 bytes) | network | any |
| network.list | empty object | network | any |

`speaker.say` makes speech on the device, so its voice depends on the device. `speaker.play` plays audio the controller made, so an agent can sound the same on every device; send long speech as several calls, one per sentence. A device plays `speaker.play` and `speaker.say` calls in the order it receives them: a call that arrives while another plays waits for it and then plays, so a controller may send the next sentence before the current one ends and there is no gap. The wait counts toward the controller's timeout for that call, so send it shortly before the current one ends, not all at once. It has its own grant: allowing spoken text does not allow arbitrary audio. Audio must have the RIFF/WAVE signature; URLs and file paths are refused.

`network.add`, `network.remove` and `network.list` give a device that travels the Wi-Fi networks of the places it goes ([S005](../docs/wiki/specs/S005-device-networks.md)). They answer `{stored:true,count}`, `{removed,count}` and `{networks:[{ssid}],current}`. A device keeps at most 8 networks; a 9th replaces the one used least recently. A device never returns, logs or shows a password, and keeps it only in encrypted storage. They are offered only over an encrypted connection (Tailscale or `/v1/secure`), never over a plain home network connection. The `network` grant is local and off by default; the local stop turns it off and a transfer erases every network. A device with none of its networks in range may open a local Bluetooth setup mode for its owner's phone (S005); it is not part of the wire protocol.

`display.expression` shows an expression on a device's face ([S007](../docs/wiki/specs/S007-display-expression.md)). The names are `neutral`, `happy`, `laughing`, `excited`, `love`, `shy`, `wink`, `surprised`, `curious`, `confused`, `skeptical`, `sad`, `scared`, `angry`, `sleepy` and `bored`. A device lists the names it can show as the enum of `expression` in its definition, always with `neutral`; a controller refuses any other name. The device draws each name itself, keeps it for `durationMs` (default 4000; 0 keeps it until the next call) and then shows `neutral`. A new call replaces the current expression; calls are not queued. The capture and listening signs always stay visible over an expression, and the device's own setup and no-controller states clear it. It answers `{shown:true}`, or `{shown:false}` when it cannot show it now. A controller sends at most 4 calls a second. With `icon`, one Unicode emoji (an RGI emoji sequence of at most 32 UTF-8 bytes), the eyes become that emoji for `durationMs`; a device lists the emoji it can draw as the enum of `icon` (at most 128, its own bound, as for image data), and a controller refuses any other icon, or any icon to a device that lists none.

Text is literal text, never HTML or markup. Images must have the declared PNG/JPEG signature; SVG, URLs and file paths are refused. Output grants default off. The display retains output for up to sixty seconds and clears it on assignment/grant revision changes. The reference screen keeps the agent's last words on its line after that, until the person starts again or the Screen grant goes off. Speech uses the optional fixed Linux `/usr/bin/espeak-ng --stdin` adapter, with a ten-second bound; unsupported speech hardware is not advertised. Transfer resets all output and custom grants. A controller cannot install, change or remove a handler through this protocol.

While a person is talking at the device, `speaker.play` and `speaker.say` succeed with `{played:false}` and play nothing, and audio already playing stops with the same result. The microphone must not pick up the agent.

Animation ([S009](../docs/wiki/specs/S009-face-animation.md)): `display.expression` and `display.text` take an optional `animation`, one of `none` (still), `pulse`, `bounce`, `fade`, `shake`, `float` and `rise`, for everything the call shows. A device lists the values it draws as the enum of `animation`; a controller sends only those, and never sends the argument to a device without the list. Without it the device chooses.

`display.text` styles ([S008](../docs/wiki/specs/S008-display-text-styles.md)): a device with a face lists `style` (`fit`, `ticker`, `number`) and `durationMs` in its definition, and may set a smaller `maxLength` for `text`. `fit` shows short text as large as it fits, `ticker` runs it across the face, `number` shows 1–12 characters of digits, `-`, `.`, `,`, `:`, `%` and spaces in the device's number style. After `durationMs` (default 4000; 0 keeps it) the face comes back. A controller sends neither argument to a device that does not list it, and refuses a style or a length the device does not offer. A screen without styles advertises text only.

The reference screen shows `display.text` that starts with exactly `You said: ` as what the person said, without the prefix, and all other text as the agent's words. This is a convention of that screen, not a typed field.

## Owner-defined capabilities

Names have the form `custom.OWNER.ACTION`, with lowercase letter-first namespace/action segments of up to 32 letters, digits, underscores or hyphens. They cannot collide with protocol capabilities. Each local definition declares name, description (up to 256 UTF-8 bytes), a boolean sensor classification, activation, bounded args, a 100–10,000 ms timeout and a locally selected handler. Sensors MUST require active selection. Other owner actions declare whether activation is required.

The reference Linux loader reads JSON definitions and `.mjs` handler modules from `ADP_HOME/capabilities`. Both files and their directory must belong to the device's OS user and must not be symlinks or group/world writable. Modules export `handle(args)`. Only a basename is permitted in the local module field. The module path is never accepted from a network invocation. A child process runs the fixed installed handler, with bounded validated input, a 32 KiB JSON result limit, cancellation and a timeout that terminates its process group. At most four handlers run concurrently. These are trusted programs installed by the device owner, not a code sandbox; owners must write fixed actions and must not interpret argument strings as shell commands.

Every custom capability has an explicit local grant, off by default. Unsafe or invalid definitions are not advertised. Custom camera/microphone handlers must satisfy the indicator requirement below; declaring a custom namespace does not waive it.

## Visible capture indication

A device with a camera or microphone MUST show a device-driven sign visible to people nearby whenever it captures or streams. A hardware light tied to sensor power is preferred; a visible local screen sign is the minimum. A bridge that cannot establish a working indicator MUST NOT advertise or invoke the affected capture capability. A controller cannot disable or acknowledge that sign remotely.

For snapshots, the sign MUST appear before capture and remain for at least three seconds after its display acknowledgment. Streaming indication lasts throughout capture, with at least the same initial minimum. Local grants and the local stop control remain authoritative regardless of controller deployment or active-device state.

The local stop covers every grant: `camera`, `video`, `microphone`, `speaker`, all five outputs and every custom grant go off in one write, and everything running stops. After it, `camera.snapshot` is denied like any capture. The screen's Camera switch controls `camera` and `video` together, so a person who turns the camera off also stops still pictures.

The Linux screen sends same-origin, token-protected visibility/paint acknowledgments. The bridge waits for the rendered sign before starting capture. The browser must be visible and continue acknowledging; a hidden, closed or unresponsive screen removes capture availability and cancels capture within approximately 1.1 seconds (one-second freshness bound plus a 100 ms check). The camera's own hardware light is used naturally where the driver powers it, but the reference bridge does not assume an undetectable light is working. Keep the screen open and visible when testing camera or microphone.

The Linux screen also shows the person their own picture: a low-rate local preview served on loopback only. It never goes to a controller or an agent and is not a capture for them; the picture itself and its label are its sign. It runs only while the Camera switch is on and the screen is visible and acknowledging, on the same freshness bound as above, and it gives up the camera before a snapshot or a video session opens it. `ADP_PREVIEW=off` turns it off and leaves snapshots working.
