# S008 — Text styles on a device's face

| Field | Value |
| --- | --- |
| Status | Accepted |
| Date | 2026-12-04 |
| Owner | Unassigned |
| Work | the toy's eyes (F013); related [S007](S007-display-expression.md) |
| Sources | Owner request, 2026-12-04: "from time to time we can use the eyes as actual screens": a number on both eyes (33%, 758), a ticker that runs across the eyes (BREAKING NEWS), and short text on both eyes (WHAT!!, OMG); numbers in a style of their own. Approved by the owner the same day. |

## Problem and evidence

`display.text` shows text and nothing more ([capabilities.md](../../../protocol/capabilities.md)). A face, such as the toy's two round eyes, can also be a screen for a moment, but text there needs a size and a layout the device chooses, a way to run text that does not fit, and a time after which the face comes back. The controller cannot draw this itself: it does not know the screens, and S007 keeps drawings on the device.

## Scope and compatibility

Included: two optional arguments of `display.text`, `style` and `durationMs`, and how a device advertises them.

Not included: fonts, colours, speeds and positions (the device's choice), markup, and pictures in text.

A device that advertises `display.text` with only `text` (the SDK's `PLAIN_TEXT`) works as before and receives neither argument. Old controllers never send them.

## Proposed behavior

| Argument | Values | Meaning |
| --- | --- | --- |
| text | string, required | Literal text, never markup. A device may advertise a smaller `maxLength` than 4096; the controller refuses longer text. |
| style | `fit`, `ticker` or `number`, optional | `fit`: short text as large as it fits; on a face with two eyes, both eyes show the same text. `ticker`: the text runs across the whole face from right to left and starts again. `number`: digits in a number style of the device's own, for example a digital counter. Default: `fit`. |
| durationMs | integer 0–600000, optional | How long the text stays. After it the device shows its face again. Default 4000. The value 0 keeps the text until the next call. |

- A device advertises the styles it draws as the enum of `style`. It advertises `durationMs` when it has a face to go back to. A controller sends `style` and `durationMs` only to a device that lists them, and a style only from its list.
- `number` text is 1 to 12 characters of digits, `-`, `.`, `,`, `:`, `%` and spaces, with at least one digit. The controller refuses other text with this style.
- A `fit` text that does not fit at a size easy to read (more than a short word) may be shown as a ticker.
- A ticker stays until it has crossed the face once, even when `durationMs` is shorter, so that it can be read. `durationMs` 0 is unchanged.
- The order of S007 applies: the capture and listening signs first, then the device's setup and no-controller states, then the text. A text replaces the current expression or text at once, and the expression does not come back after it. Calls are not queued; at most 4 a second.
- The grant is the existing local `display.text` grant.

## Acceptance

- SDK: style, durationMs and the text bound checked against the device's definition; number text checked; a plain screen refuses both. Tests on a computer.
- The reference controller tool `device_show_text` takes both, and sends them only when given.
- On the toy: each style readable on both eyes, the ticker continuous across the two eyes, the face back within 500 ms of `durationMs`. Physical-device test.

## Open decisions

- More styles (for example a countdown). Each new style is a new enum value; devices list what they draw.
