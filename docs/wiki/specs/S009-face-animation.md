# S009 — Animation of what a face shows

| Field | Value |
| --- | --- |
| Status | Accepted |
| Date | 2026-12-04 |
| Owner | Unassigned |
| Work | the toy's eyes (F013); extends [S007](S007-display-expression.md) and [S008](S008-display-text-styles.md) |
| Sources | Owner request, 2026-12-04: "to any message, text, number, emoticon we can send an additional parameter to animate it, or no and keep it plain". |

## Problem and evidence

S007 and S008 let a controller choose what a face shows: an expression, an emoji, words, a ticker or a number. How it moves is the device's choice alone. The toy already moves its emoji (a heart beats, a gift bounces), but the agent cannot ask for a motion, or ask for none.

## Scope and compatibility

Included: one optional argument, `animation`, on `display.expression` and on `display.text`.

Not included: the exact motion (sizes, speeds, timing), sequences of motions, and animations sent as drawings. The protocol names the motion; the device draws it (S007).

A device that does not list `animation` never receives it. Old controllers never send it.

## Proposed behavior

| Value | Meaning |
| --- | --- |
| `none` | Keep it still. |
| `pulse` | Grow and shrink a little, like a heartbeat. |
| `bounce` | Jump and land. |
| `fade` | Fade out and in. |
| `shake` | Shake from side to side. |
| `float` | Drift gently up and down. |
| `rise` | Rise and drift away, and come back. |

- `animation` applies to everything the call shows: the eyes of an expression, its icon, or the text.
- Without `animation`, the device chooses: for example a motion that fits the emoji, and still text.
- A device lists the values it draws as the enum of `animation` in each definition. A controller sends only listed values. A device without the enum never receives the argument.
- The order of S007 and the timing of `durationMs` do not change. The motion stops when what it moves goes away.

## Acceptance

- SDK: values checked against the device's list for both capabilities; a plain screen refuses them; the tools pass the argument only when given. Tests on a computer.
- On the toy: every value visible on an expression, an icon, fit text, a ticker and a number; `none` still.
