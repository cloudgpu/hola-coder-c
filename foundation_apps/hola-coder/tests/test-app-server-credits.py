#!/usr/bin/env python3
"""A model call refused with HTTP 402 (out of credits on the CloudGPU gateway) over the app server.

The scripted OpenAI-style server answers every request with the guc gateway's 402 body. The agent must stop at once
(a 402 is a billing stop, not something to retry) and the failed turn must carry the provider's own message in
turn.error.message, which is what lets the web client show an "out of credits" notice instead of a generic failure.
"""

import http.server
import importlib.util
import json
import os
import shutil
import sys
import tempfile
import threading
from pathlib import Path

HERE = Path(__file__).resolve().parent
spec = importlib.util.spec_from_file_location("ask_user_test", HERE / "test-app-server-ask-user.py")
base = importlib.util.module_from_spec(spec)
spec.loader.exec_module(base)

MESSAGE = "No credits. Free tier is disabled — subscribe or load pay-as-you-go tokens to generate."


class Refusing(http.server.BaseHTTPRequestHandler):
    def log_message(self, *_args):
        pass

    def do_GET(self):
        body = b'{"data":[]}'
        self.send_response(200)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_POST(self):
        length = int(self.headers.get("Content-Length", "0"))
        raw = self.rfile.read(length)
        if self.path.endswith("/chat/completions"):   # not the capability probe some local-model servers get
            self.server.hits += 1
            self.server.bodies.append(raw[:160])
        body = json.dumps({"error": {"message": MESSAGE, "type": "invalid_request_error",
                                     "code": "insufficient_credits"}}).encode()
        self.send_response(402)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)


def main():
    if not base.CODER.exists():
        print("test-app-server-credits: hola-coder binary not built; skipped")
        return 0
    home = Path(tempfile.mkdtemp(prefix="hola-credits-"))
    work = home / "work"
    work.mkdir()
    (home / ".hola").mkdir()
    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Refusing)
    server.hits = 0
    server.bodies = []
    threading.Thread(target=server.serve_forever, daemon=True).start()
    env = dict(os.environ)
    env.update(HOME=str(home), HOLA_NO_CLOUD="1", HOLA_PLUGIN_DIR=str(home / "plugins"), OPENAI_API_KEY="mock",
               OPENAI_MODEL="mock-model", OPENAI_BASE_URL=f"http://127.0.0.1:{server.server_address[1]}/v1",
               HOLA_ADAPTIVE_REASONING="0", HOLA_ADAPTIVE_TOOLS="0")
    daemon = None
    try:
        with open(home / "stderr.log", "w") as log:
            daemon = base.Daemon(env, str(work), log)
            init = daemon.call("initialize", {"clientInfo": {"name": "credits-test", "version": "0"},
                                              "capabilities": {"experimentalApi": True}})
            assert "result" in init, init
            daemon.send({"method": "initialized", "params": {}})
            thread_id = daemon.call("thread/start", {"cwd": str(work)})["result"]["thread"]["id"]
            turn = daemon.call("turn/start", {"threadId": thread_id, "input": [{"type": "text", "text": "hello"}]})
            assert "result" in turn, turn
            done = daemon.wait(lambda: next((n for n in daemon.notifications if n["method"] == "turn/completed"
                                             and n["params"].get("threadId") == thread_id), None),
                               60, "turn/completed")
            t = done["params"]["turn"]
            assert t["status"] == "failed", done
            error = (t.get("error") or {}).get("message", "")
            assert "No credits" in error, f"turn.error.message does not carry the provider message: {t}"
            assert "Hola agent turn failed" not in error, error
            assert server.hits == 1, f"a 402 must not be retried; the chat endpoint was called {server.hits} times: {server.bodies}"
        print("credits: ok (402 stops at once, turn.error.message carries the provider message)")
    finally:
        if daemon:
            daemon.kill()
        server.shutdown()
        shutil.rmtree(home, ignore_errors=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
