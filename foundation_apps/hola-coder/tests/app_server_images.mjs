// End-to-end image input for the app server: a real `hola-coder -d` against hola_host/tests/fake_llm.mjs.
// Usage: node tests/app_server_images.mjs <hola-coder binary> <fake_llm.mjs>
// Checks that data: URLs and localImage files reach the model as image_url parts, that remote URLs are not fetched,
// that a non-image localImage is refused before a turn starts, and that a text-only model fails the turn with a clear
// message. Needs no provider and no Laya model: the plugin dir holds only core's do-nothing test plugin.
import { spawn } from "node:child_process";
import { copyFileSync, existsSync, mkdirSync, mkdtempSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { dirname, join, resolve } from "node:path";
import { fileURLToPath } from "node:url";
import { createInterface } from "node:readline";

const bin = resolve(process.argv[2]);
const llmScript = resolve(process.argv[3]);
const PNG_B64 = "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mNkYPhfDwAChwGA60e6kgAAAABJRU5ErkJggg==";
const DATA_URL = `data:image/png;base64,${PNG_B64}`;
const testPlugin = resolve(dirname(fileURLToPath(import.meta.url)), "../../../hola_core/bin/test_minimal_plugin.so");
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

// Starts a fake model and a hola-coder daemon on a fresh home; runs `body(ctx)`; always cleans up.
async function scenario(name, { noVision }, body) {
  const failures = [];
  const check = (ok, what) => { if (!ok) failures.push(what); };
  const home = mkdtempSync(join(tmpdir(), "hola-app-images-"));
  const work = join(home, "work");
  const plugins = join(home, "plugins");
  const llmLog = join(home, "llm.jsonl");
  mkdirSync(work);
  mkdirSync(plugins);
  mkdirSync(join(home, ".hola"));
  // The empty plugin dir would make hola-coder fall back to the installed plugins, and the Laya plugin starts a ~800 MB download.
  copyFileSync(testPlugin, join(plugins, "test_minimal_plugin.so"));
  const port = 20000 + Math.floor(Math.random() * 20000);
  writeFileSync(join(home, ".hola", "profiles.json"), JSON.stringify({
    default: "fake",
    profiles: { fake: { model: "fake-model", base_url: `http://127.0.0.1:${port}/v1`, api_key: "test",
      tool_call_parser: "openai", disable_thinking: true, context_length: 32000 } },
  }), { mode: 0o600 });

  const llmEnv = { ...process.env, FAKE_LLM_LOG: llmLog };
  if (noVision) llmEnv.FAKE_LLM_NO_VISION = "1";
  const llm = spawn("node", [llmScript, String(port)], { env: llmEnv, stdio: ["ignore", "ignore", "inherit"] });
  let child = null;
  const cleanup = () => {
    try { child?.kill(); } catch {}
    try { llm.kill(); } catch {}
    rmSync(home, { recursive: true, force: true });
  };
  try {
    let up = false;
    for (let i = 0; i < 100 && !up; i++) {
      try { await fetch(`http://127.0.0.1:${port}/v1/models`); up = true; } catch { await sleep(100); }
    }
    if (!up) throw new Error("the fake LLM did not start");

    child = spawn(bin, ["-d"], {
      cwd: work,
      env: { HOME: home, PATH: process.env.PATH, HOLA_PLUGIN_DIR: plugins, HOLA_REQUIRE_APPROVAL: "0" },
      stdio: ["pipe", "pipe", "pipe"],
    });
    const pending = new Map();
    const notes = [];
    createInterface({ input: child.stdout }).on("line", (line) => {
      let m; try { m = JSON.parse(line); } catch { return; }
      if (m.id !== undefined && (m.result !== undefined || m.error !== undefined) && pending.has(m.id)) {
        const resolveCall = pending.get(m.id); pending.delete(m.id); resolveCall(m);
      } else if (m.method) notes.push(m);
    });
    let nextId = 1;
    const call = (method, params) => new Promise((resolveCall) => {
      const id = nextId++;
      pending.set(id, resolveCall);
      child.stdin.write(JSON.stringify({ id, method, params }) + "\n");
    });
    const waitFor = async (pred, ms) => {
      for (let t = 0; t < ms; t += 20) { const hit = pred(); if (hit) return hit; await sleep(20); }
      return null;
    };
    const turnDone = (threadId) => (n) => n.method === "turn/completed" && n.params?.threadId === threadId;
    const requests = () => existsSync(llmLog)
      ? readFileSync(llmLog, "utf8").trim().split("\n").map((l) => JSON.parse(l)) : [];

    const init = await call("initialize", { clientInfo: { name: "images-test", version: "0" }, capabilities: { experimentalApi: true } });
    check(init.result !== undefined, "initialize answers");
    child.stdin.write(JSON.stringify({ method: "initialized", params: {} }) + "\n");
    const started = await call("thread/start", { cwd: work });
    const threadId = started.result?.thread?.id;
    check(!!threadId, "thread/start returns a thread id");
    await body({ call, check, notes, threadId, work, waitFor, turnDone, requests });
  } catch (e) {
    failures.push(`exception: ${e.stack || e}`);
  } finally {
    cleanup();
  }
  if (failures.length) {
    console.error(`app_server_images: ${name} FAILED`);
    for (const f of failures) console.error("  - " + f);
    return false;
  }
  console.log(`app_server_images: ${name} ok`);
  return true;
}

const vision = await scenario("vision model", { noVision: false }, async ({ call, check, threadId, work, waitFor, turnDone, notes, requests }) => {
  // 1. data: URL, a remote URL (noted, not fetched) and a localImage file, in one turn.
  const png = join(work, "tiny.png");
  writeFileSync(png, Buffer.from(PNG_B64, "base64"));
  const turn1 = await call("turn/start", { threadId, input: [
    { type: "text", text: "describe these" },
    { type: "image", url: DATA_URL },
    { type: "image", url: "https://example.com/remote.png" },
    { type: "localImage", path: png },
  ] });
  check(turn1.result !== undefined, `turn/start with images is accepted (${JSON.stringify(turn1.error ?? {})})`);
  const done1 = await waitFor(() => notes.find(turnDone(threadId)), 60000);
  check(done1 && done1.params.turn.status === "completed", "the image turn completes");

  const withImages = requests().flatMap((r) => r.messages ?? [])
    .find((m) => m.role === "user" && Array.isArray(m.content) && m.content.some((p) => p.type === "image_url"));
  check(!!withImages, "the model request carries a user message with image_url parts");
  if (withImages) {
    const urls = withImages.content.filter((p) => p.type === "image_url").map((p) => p.image_url.url);
    check(urls.length === 2, `two image_url parts (the data: URL and the localImage), got ${urls.length}`);
    check(urls[0] === DATA_URL, "the data: URL reaches the model unchanged");
    check(urls[1] === DATA_URL, "the localImage file reaches the model as the same PNG");
    const text = withImages.content.filter((p) => p.type === "text").map((p) => p.text).join("\n");
    check(text.includes("[image not loaded: remote URLs are not fetched]"), "the remote URL is noted, not fetched");
    check(text.includes("[image attached: tiny.png]"), "the localImage is named in the text");
    check(!/NOT visible|cannot view images/.test(text), "the text no longer claims the image is invisible");
  }

  // 2. A text file as localImage is refused before any turn starts.
  const txt = join(work, "notes.txt");
  writeFileSync(txt, "just text\n");
  const refused = await call("turn/start", { threadId, input: [
    { type: "text", text: "this should not run" },
    { type: "localImage", path: txt },
  ] });
  check(refused.error?.code === -32602, `a text file as localImage is an invalid-params error (${JSON.stringify(refused)})`);
  check(/png, jpeg, gif or webp/.test(refused.error?.message ?? ""), "the refusal says which formats are accepted");

  // 3. A text-only turn still works on the same thread afterwards.
  const turn3 = await call("turn/start", { threadId, input: [{ type: "text", text: "hello again" }] });
  check(turn3.result !== undefined, "a text-only turn is accepted after a refusal");
  const done3 = await waitFor(() => notes.filter(turnDone(threadId)).length >= 2, 60000);
  check(!!done3, "the text-only turn completes");
});

const textOnly = await scenario("text-only model", { noVision: true }, async ({ call, check, threadId, waitFor, turnDone, notes }) => {
  const turn = await call("turn/start", { threadId, input: [
    { type: "text", text: "what is this?" },
    { type: "image", url: DATA_URL },
  ] });
  check(turn.result !== undefined, "the turn is accepted (the model refuses later)");
  const done = await waitFor(() => notes.find(turnDone(threadId)), 60000);
  check(done && done.params.turn.status === "failed", `the turn fails (${JSON.stringify(done?.params?.turn ?? null)})`);
  check(done?.params?.turn?.error?.message === "This model cannot read images. Pick a vision model or remove the image.",
    "the failure says the model cannot read images");
});

if (!vision || !textOnly) process.exit(1);
