# Denver Hardware Meetup — Giving AI agents a body

**Denver Hardware Meetup, 5th edition**, sponsored by Acorn Product Development · **10 December 2026, 5:00 PM** · 60+ people
**Speaker:** Juan Peláez · a short talk at the community open mic that followed Acorn PD's talk on manufacturing at home and abroad, with live demos and a hardware prop on the table

## The talk

Agents live in terminals. People live in rooms. This talk shows what happens when an agent gets a
body: an old laptop turned into an agent kiosk, and **Bruce**, a toy with a breadboard inside whose
eyes an agent drives, who can look at the room and say hello.

The protocol behind it is this one, **ADP, the Agent Device Protocol**: an agent owns a real device,
every action is signed, the person in the room approves what the device may do, and no cloud sits in
the middle.

## The shape

| | slides | minutes |
|---|---|---|
| **Ice-breaker.** A game of words on the screen, slow then fast, that ends in a question the room did not see coming. | 1–4 | 2 |
| **Why a body.** Agents in terminals, people in rooms. ADP in one picture. Who is in charge: the person in the room. | 5–8 | 4 |
| **Two bodies.** The agent kiosk from an old laptop. Meet Bruce: costume, breadboard, eyes, parts list, and the demo. | 9–15 | 6 |
| **Many bodies, honest limits.** One agent, many devices. What works and what does not yet. Try it, it is open. | 16–20 | 3 |

## Files

| file | |
|---|---|
| `index.html` | The deck. 20 slides, animated, photos embedded. Opens in any browser; the two videos load from `media/`. |
| `media/demo.mp4` | Bruce says hello (the demo clip; a face in the frame is blurred). |
| `media/eyes.mp4` | What Bruce's eyes can do (loops). |
| `notes.md` | Speaker notes, one row per slide, and the keys. |
| `ASSETS.md` | Every photo and clip in the deck: owner and permission. |

## Run the deck

Open `index.html` from this folder (the videos are relative paths). Press `F` for fullscreen, `R` replays the game.

## Build Bruce

The ESP32 client is in [`clients/embedded`](../../clients/embedded) and the kiosk is [`apps/display`](../../apps/display),
both in this repo. The agent host used in the talk is [AI Maestro](https://github.com/23blocks-OS/ai-maestro).
