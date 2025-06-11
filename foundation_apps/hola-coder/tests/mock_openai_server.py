#!/usr/bin/env python3
"""
Minimal OpenAI-compatible chat-completions mock for shell-level hola-coder
tests that need a real REPL turn without a real model provider.

Every request gets a fixed, final, tool-free response (configurable via
MOCK_REPLY env var) and appends the request count to $CALL_LOG_FILE (one
line per call) so the test can tell how many turns actually ran.
"""
import http.server
import json
import os
import sys

REPLY = os.environ.get("MOCK_REPLY", "Status looks fine. Nothing more to do right now.")
CALL_LOG = os.environ.get("CALL_LOG_FILE")
REQUEST_LOG = os.environ.get("REQUEST_LOG_FILE")


class Handler(http.server.BaseHTTPRequestHandler):
    def log_message(self, *a):
        pass  # keep test output quiet

    def do_POST(self):
        length = int(self.headers.get("Content-Length", 0))
        request_body = self.rfile.read(length)

        if REQUEST_LOG:
            with open(REQUEST_LOG, "ab") as f:
                f.write(request_body + b"\n")

        if CALL_LOG:
            with open(CALL_LOG, "a") as f:
                f.write("call\n")

        body = json.dumps({
            "id": "mock-1",
            "object": "chat.completion",
            "choices": [{
                "index": 0,
                "message": {"role": "assistant", "content": REPLY},
                "finish_reason": "stop",
            }],
            "usage": {"prompt_tokens": 1, "completion_tokens": 1},
        }).encode()

        self.send_response(200)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        # /v1/models or similar preflight some code paths probe for.
        self.send_response(200)
        self.send_header("Content-Type", "application/json")
        body = b'{"data":[{"id":"mock-model"}]}'
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)


if __name__ == "__main__":
    port = int(sys.argv[1]) if len(sys.argv) > 1 else 0
    server = http.server.HTTPServer(("127.0.0.1", port), Handler)
    print(server.server_port, flush=True)  # first stdout line = bound port
    server.serve_forever()
