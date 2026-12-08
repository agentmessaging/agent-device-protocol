// S008: display.text styles (fit, ticker, number) and durationMs, only for a device that lists them
import test from "node:test";
import assert from "node:assert/strict";
import { builtinCapabilities, validateSchema, validateArguments, checkText, PLAIN_TEXT, TEXT_STYLES } from "../packages/sdk/capabilities.mjs";
import { executeTool } from "../apps/controller/tools.mjs";

const args = builtinCapabilities["display.text"].args;
const face = { args: { ...args, properties: { ...args.properties, text: { type: "string", maxLength: 200 } } } };

test("the definitions stay inside the bounded schema subset", () => {
  assert.doesNotThrow(() => validateSchema(args));
  assert.doesNotThrow(() => validateSchema(PLAIN_TEXT.args));
  assert.deepEqual(TEXT_STYLES, ["fit", "ticker", "number"]);
  assert.deepEqual(args.required, ["text"]);
});

test("styles go only to a device that lists them, from its list, within its text bound", () => {
  assert.doesNotThrow(() => validateArguments(args, { text: "WHAT!!", style: "fit", durationMs: 3000 }));
  assert.throws(() => validateArguments(args, { text: "hi", style: "marquee" }));
  assert.doesNotThrow(() => checkText(face, { text: "BREAKING NEWS", style: "ticker" }));
  assert.throws(() => checkText(PLAIN_TEXT, { text: "OMG", style: "fit" }), /not offered/);
  assert.throws(() => checkText(PLAIN_TEXT, { text: "OMG", durationMs: 1000 }), /not offered/);
  assert.doesNotThrow(() => checkText(PLAIN_TEXT, { text: "Welcome to Acme" }));
  const fitOnly = { args: { ...args, properties: { ...args.properties, style: { ...args.properties.style, enum: ["fit"] } } } };
  assert.throws(() => checkText(fitOnly, { text: "news", style: "ticker" }), /not offered/);
  assert.throws(() => checkText(face, { text: "x".repeat(201) }), /longer/);
  assert.doesNotThrow(() => checkText(undefined, { text: "OMG", style: "fit" }));
});

test("a number is digits with - . , : % and spaces", () => {
  for (const ok of ["33%", "758", "-4.5", "12:30", "1,000"]) assert.doesNotThrow(() => checkText(face, { text: ok, style: "number" }), ok);
  for (const bad of ["", "%", "abc", "33 apples", "1234567890123"]) assert.throws(() => checkText(face, { text: bad, style: "number" }), /Number/, bad);
});

test("device_show_text sends the style only when given, and refuses it for a plain screen", async () => {
  const sent = [];
  let definition = face;
  const deps = {
    config: () => ({ agent: "lola@mini.local", devices: { toy: { origin: "http://127.0.0.1", key: "key" } } }),
    self: () => ({}),
    call: async () => ({ assignedAgent: "lola@mini.local", capabilities: ["display.text"], capabilityDefinitions: { "display.text": definition }, streams: [] }),
    exchange: async (_o, _i, _k, body) => (sent.push(body), { ok: true, value: { shown: true } }),
    state: { guard: () => ({ signal: undefined, check() {}, close() {} }), clearIfActive() {}, active: () => ({}) },
  };
  await executeTool("device_show_text", { device: "toy", text: "33%", style: "number", durationMs: 2000 }, undefined, deps);
  await executeTool("device_show_text", { device: "toy", text: "hello" }, undefined, deps);
  assert.deepEqual(sent.map((b) => b.args), [{ text: "33%", style: "number", durationMs: 2000 }, { text: "hello" }]);
  definition = PLAIN_TEXT;
  await assert.rejects(executeTool("device_show_text", { device: "toy", text: "OMG", style: "fit" }, undefined, deps), /not offered/);
  assert.equal(sent.length, 2);
});
