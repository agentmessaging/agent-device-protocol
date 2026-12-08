# S010 — Pictures and video on a device's face

| Field | Value |
| --- | --- |
| Status | Accepted |
| Date | 2026-12-04 |
| Owner | Unassigned |
| Work | the toy's eyes (F013); extends [S008](S008-display-text-styles.md) and [S009](S009-face-animation.md) |
| Sources | Owner request, 2026-12-04: use the eyes to show pictures ("what are you seeing right now", "the last place I left my keys") and video ("a video of my cat playing"). Approved the same day ("lets do the work, including the video"). |

## Problem and evidence

`display.image` shows a JPEG or PNG until the next call. On a face (S007), a picture must give the face back after a while, as text does (S008). No capability carries moving pictures to a device; a controller can only receive video from one (`camera` streams).

## Scope and compatibility

Included: optional `durationMs` and `animation` (S009) on `display.image`, for a device that lists them; a new capability `display.video` for a short silent clip.

Not included: sound with the video (send `speaker.play` with it), live streams to a device, and how a controller finds a picture (for example, from its memory of camera snapshots).

A plain screen advertises `display.image` without the new arguments (the SDK's `PLAIN_IMAGE`) and never receives them. Old devices do not advertise `display.video`.

## Proposed behavior

### display.image on a face

| Argument | Values | Meaning |
| --- | --- | --- |
| durationMs | integer 0–600000, optional | How long the picture stays; then the face comes back. Default 4000; 0 keeps it until the next call. |
| animation | as S009, optional | How the picture moves. |

A face with two eyes shows the picture on each eye, cropped to the screen. The order of S007 applies, as for text.

### display.video

| Argument | Values | Meaning |
| --- | --- | --- |
| mime | `video/x-motion-jpeg`, required | MJPEG: baseline JPEG pictures one after another, nothing between them. |
| data | standard base64, required | At most 1 MiB decoded, 1 to 900 pictures. |
| fps | integer 1–30, required | Pictures a second. |
| loop | boolean, optional | Repeat until the next call. Default: play once. |

- Activation `active`; a local grant `display.video`, off by default and turned off by the local stop, which also stops the clip.
- The device answers `{shown:true}` when the clip starts, or `{shown:false}` when it cannot show it now. A device that cannot keep up shows fewer pictures, never slower ones: the clip keeps its length.
- A clip replaces what the face shows; when it ends, the face comes back. A new call stops it. The capture and listening signs stay first (S007).
- The SDK refuses data that is not exact base64, over 1 MiB, or not JPEG pictures one after another (an FFD9 inside a marker segment, such as a thumbnail, does not end a picture).

## Acceptance

- SDK: both checked; a plain screen refuses `durationMs`; the reference controller has `device_play_video`; `adp-device.sh play-video` turns any video into a clip with ffmpeg. Tests on a computer.
- On the toy: a camera snapshot shown on both eyes and the face back after `durationMs`; a clip played at its length.

## Open decisions

- Live video to a device (a stream rather than a clip). It needs a controller-to-device stream, which the protocol does not have yet.
