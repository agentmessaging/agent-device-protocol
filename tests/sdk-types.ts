import {
  Controller,
  type ControllerSnapshot,
} from "@ai-maestro/device-sdk/controller";
import { DeviceConnection } from "@ai-maestro/device-sdk/reverse";
import { identity, call } from "@ai-maestro/device-sdk";
const c = new Controller({
  onEvent: async (event) => {
    const address: string = event.agent;
    void address;
  },
  onStateChange: (state: ControllerSnapshot) => {
    void state;
  },
});
c.addAgent({ address: "plain@host.local" });
c.addAgent({ address: "lola@host.local", identity: identity() });
c.pinDevice("lola@host.local", {
  key: identity().key,
  endpoint: { reverse: "http://127.0.0.1:23112" },
});
const hub = c.createHub();
c.createHub({ transcribe: async () => ({ text: "hi", speaker: { id: "p_1", name: "Acme", confidence: 0.8 } }) });
c.createHub({ transcribe: () => "hi" });
// S012: hear a talk while it streams, keep the whole clip as a fallback
c.createHub({
  transcribe: () => "hi",
  transcribeStream: async (talk, context) => {
    let bytes = 0;
    for await (const frame of talk) bytes += frame.length;
    if (talk.signal.aborted || !context.device) talk.stop();
    // S013: the device's claim of what opened the talk
    if (talk.openedBy === "wake_phrase" || context.openedBy === "talk_button") bytes++;
    const { reason, wav } = await talk.ended;
    return reason === "completed" ? String(bytes + wav.length) : "";
  },
});
hub.server.listen(23112, "127.0.0.1");
const snapshot: ControllerSnapshot = c.snapshot();
void snapshot;
void c.invoke("lola@host.local", identity().key, "display.text", {
  text: "hello",
});
void call({ reverse: "http://127.0.0.1:23112" }, identity(), identity().key);
const bridge = new DeviceConnection({
  origin: "http://127.0.0.1:23112",
  identity: identity(),
  getPeer: () => ({ key: identity().key, assignedAgent: "lola@host.local" }),
  adapter: async () => ({ status: 200, body: {} }),
});
void bridge.input("hello");
void bridge.input("hello", { via: "siri" });
void bridge.audio(new Uint8Array(44), { openedBy: "follow_up" });
if (bridge.talkFormat) {
  const talk = bridge.talk({ openedBy: "wake_phrase" });
  talk.on("stop", () => talk.end("stopped"));
  talk.frame(new Uint8Array(3200));
  talk.end();
}
const receiver = bridge.playback("a".repeat(48));
void receiver.ended.then((reason: "completed" | "stopped") => reason);
receiver.close();
const playback = c.playStream("lola@host.local", identity().key);
playback.write(new Uint8Array(8000));
playback.end();
void playback.result.then((r) => r.played);
void bridge.stop();
