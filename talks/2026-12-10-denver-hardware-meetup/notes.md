# Speaker notes — Giving AI agents a body

Denver Hardware Meetup, 5th edition, 10 December 2026. One row per slide: what is on it and what Juan says.
Keys in the deck: Space or → next reveal, ← back, F fullscreen, R replays the ice-breaker game.

| # | slide | notes |
|---|---|---|
| 1 | Survey / game | Start here. Tell the room: a quick game before we start. |
| 2 | Pay attention | Next key starts the words. Slow at first, then fast, then a stop after 'that'. Say each word as it appears. R replays. |
| 3 | (no title) | Say each word as it appears: slow to 'to', then fast to 'that', where it stops. Press once for 'English is not my first language?'. Press again to move on. R replays. |
| 4 | Hands up | Ask for hands: who knew by word three? By word eight? Keep them physically in it. |
| 5 | Brains are flexible.Humans want to connect | Deliver the joke, pause. Then move on. |
| 6 | Not neurolinguistics tonight.AI in hardware | I am not here to talk about neurolinguistics, but about AI in hardware. Let's dive right in. |
| 7 | Giving AI agents a body | Open with the toy on the table as a prop. One line: agents live in terminals; tonight we give one a body. Everything shown is open source and experimental. |
| 8 | Agents live in terminals. We do not | The gap: agents are useful but bodiless. A screen in the kitchen, a camera, a toy: that is where people meet them. We wanted a way to connect the two without handing the agent the keys to the house. |
| 9 | ADP in one picture | Agent Device Protocol. The controller signs each request and sends it straight to the device. The device checks the signature, that the request comes from its owner, and its local permissions before it does anything. Say open and experimental, not standard or production ready. |
| 10 | Who is in charge? You are | The agent owns the device, but the person owns the room. Four rules: keys, grants, the light, fixed capabilities. One line to remember: ADP gives an agent a presence in the physical world without handing it the keys to your home. |
| 11 | Old laptop, new life: the agent kiosk | The kiosk is an ADP device. An old laptop becomes an agent's home. Runs on laptops as old as 2010. Not to be mixed with the signals board (a status wall screen, part of AI Maestro, not an ADP device) or with the public AI Kiosk on a Jetson, which does not use ADP yet. |
| 12 | Meet Bruce | Bruce can see, hear, speak and show feelings with two round eyes. The toy is the body; the agent's thinking runs on a computer. No tiny AI inside the toy. Honest maker story: without the small antenna, Wi-Fi never joined. |
| 13 | Under the costume: a breadboard | Breadboard prototype: too little USB power has frozen the eyes, and the wire between the boards has had noise. Two USB supplies now. |
| 14 | What Bruce's eyes can do | Plays by itself, muted, in a loop: talk over it and move on when you like. About 4 frames a second: expressive, not smooth. |
| 15 | (no title) | Same label, same wire. Two USB supplies, 5V_A and 5V_B, share ground and are never joined. The eyes share one SPI bus. The link between the boards is a 1 Mbit/s serial wire; at 2 Mbit/s it lost whole minutes on the breadboard. The C5 eyes showed nothing with fast DMA transfers and worked with slower ones; we still do not know why. |
| 16 | What is in Bruce | Twelve lines in the bill of materials, grouped in four. No prices on record. Everything is off the shelf; the firmware is open source. |
| 17 | Bruce says hello | Press P or click play. Twelve seconds: Bruce introduces himself and says his voice comes from the little speaker on his board. Without the file, the slide shows the four demo steps: eyes, button, LED and picture, answer. The toy reaches its agent only from the home network, so there is no live demo at the venue. Keep the toy on the table as a prop. |
| 18 | One agent, many bodies | The device is a body; the agent stays the same. Jump: one active device at a time. An agent can own many devices or none; a device has one owner or none. |
| 19 | What works, and what does not yet | Maker stories for the room: without the small antenna, Wi-Fi never joined. The C5 eyes showed nothing with fast DMA transfers and worked with slower ones; we still do not know why; ask if someone does. The serial wire at 2 Mbit/s lost whole minutes on a breadboard; 1 Mbit/s is what we run now. Say 'on your own network, the controller and the device talk directly', not 'no cloud at all'. |
| 20 | Try it. It is open | Close: everything is MIT or Apache 2.0 and public. Ask the room for help with the DMA fault. Invite people to come and see Bruce after. |
