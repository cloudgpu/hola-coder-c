#!/usr/bin/env python3
"""One-shot prompt-engine modes (--image, --video) use only the engine prompt.

A real `hola-coder` runs with HOLA_SYSTEM_PROMPT (the hosted persona), a SOUL.md in HOME and an AGENTS.md in the
project. A mock OpenAI-style server records the request. The test checks that the system message is the engine
prompt alone (no persona, no SOUL.md, no project context) and that no tool schemas are sent.
"""

import json
import os
import shutil
import subprocess
import sys
import tempfile
import threading
import http.server
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
CODER = ROOT / "foundation_apps/hola-coder/bin/hola-coder"
PERSONA = "You are the CloudGPU workspace persona PERSONA-MARKER-7731. Creating images: call upload_reference."
SOUL = "SOUL-MARKER-4412 hosted persona."
AGENTS = "AGENTS-MARKER-9058 project instructions."
ENGINE_ANSWER = ("Prompt: A cinematic photograph of a red fox standing in fresh snow at dawn, soft "
                 "blue light, shallow depth of field.")


class Model(http.server.BaseHTTPRequestHandler):
    def log_message(self, *_args):
        pass

    def do_POST(self):
        length = int(self.headers.get("Content-Length", "0"))
        request = json.loads(self.rfile.read(length) or b"{}")
        self.server.requests.append(request)
        if request.get("stream"):
            body = self.stream_body()
            ctype = "text/event-stream"
        else:
            body = json.dumps({
                "id": "x", "object": "chat.completion", "model": "mock",
                "choices": [{"index": 0, "finish_reason": "stop",
                             "message": {"role": "assistant", "content": ENGINE_ANSWER}}],
                "usage": {"prompt_tokens": 10, "completion_tokens": 10, "total_tokens": 20},
            }).encode()
            ctype = "application/json"
        self.send_response(200)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def stream_body(self):
        def chunk(delta, finish=None):
            return ("data: " + json.dumps({"id": "x", "object": "chat.completion.chunk", "model": "mock",
                                           "choices": [{"index": 0, "delta": delta,
                                                        "finish_reason": finish}]}) + "\n\n")
        text = (chunk({"role": "assistant", "content": ENGINE_ANSWER}) + chunk({}, "stop") +
                "data: [DONE]\n\n")
        return text.encode()


def run_engine_mode(flag):
    home = Path(tempfile.mkdtemp(prefix="hola-persona-"))
    work = home / "work"
    plugins = home / "plugins"
    work.mkdir()
    plugins.mkdir()
    (home / ".hola").mkdir()
    (home / ".hola" / "SOUL.md").write_text(SOUL + "\n")
    (work / "AGENTS.md").write_text(AGENTS + "\n")
    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Model)
    server.requests = []
    threading.Thread(target=server.serve_forever, daemon=True).start()
    env = dict(os.environ)
    env.update(HOME=str(home), HOLA_NO_CLOUD="1", HOLA_PLUGIN_DIR=str(plugins), OPENAI_API_KEY="mock",
               OPENAI_MODEL="mock-model", OPENAI_BASE_URL=f"http://127.0.0.1:{server.server_address[1]}/v1",
               HOLA_SYSTEM_PROMPT=PERSONA, HOLA_ADAPTIVE_REASONING="0", HOLA_ADAPTIVE_TOOLS="0",
               HOLA_REQUIRE_APPROVAL="0")
    env.pop("HOLA_PROJECT_ROOT", None)
    brief = "a red fox in snow"
    try:
        proc = subprocess.run([str(CODER), flag, brief], cwd=str(work), env=env, capture_output=True,
                              text=True, timeout=120)
    finally:
        server.shutdown()
        server.server_close()
    assert proc.returncode == 0, (flag, proc.returncode, proc.stderr[-2000:])
    # The first request is the provider probe (no messages); the model call is the one with messages.
    chats = [r for r in server.requests if r.get("messages")]
    assert len(chats) == 1, (flag, len(server.requests), [len(r.get("messages", [])) for r in server.requests])
    req = chats[0]
    messages = req.get("messages", [])
    system = [m for m in messages if m.get("role") == "system"]
    assert len(system) == 1, (flag, messages)
    text = system[0].get("content")
    text = text if isinstance(text, str) else "".join(p.get("text", "") for p in text if isinstance(p, dict))
    for marker in ("PERSONA-MARKER", "SOUL-MARKER", "AGENTS-MARKER", "upload_reference"):
        assert marker not in text, (flag, marker, text[:400])
    assert "image" in text.lower() or "video" in text.lower(), (flag, text[:400])
    assert not req.get("tools"), (flag, "tool schemas were sent")
    user = " ".join(str(m.get("content")) for m in messages if m.get("role") == "user")
    assert brief in user, (flag, user[:400])
    assert ENGINE_ANSWER.split(": ", 1)[1][:30] in proc.stdout or "fox" in proc.stdout, proc.stdout[-500:]
    shutil.rmtree(home, ignore_errors=True)


def main():
    if not CODER.exists():
        print(f"skip: {CODER} is not built")
        return 0
    for flag in ("--image", "--video"):
        run_engine_mode(flag)
    print("persona isolation: ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())
