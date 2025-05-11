#!/usr/bin/env python3
"""
Mock OpenAI-compatible SSE streaming server for testing schedule_next_check.
hola-coder's -i REPL always requests stream:true, so this must emit real
SSE delta chunks (the plain single-JSON-body mock in mock_openai_server.py
only works there by accident - its response gets silently unparsed by the
streaming client, which happens not to matter for what that test checks).

Call #1 streams a tool_call for schedule_next_check; every call after that
streams plain final text, so the REPL goes idle again and relies on
auto-resume.
"""
import http.server
import json
import os
import sys

CALL_LOG = os.environ.get("CALL_LOG_FILE")
SCHEDULE_SECONDS = int(os.environ.get("SCHEDULE_SECONDS", "2"))

calls = [0]


def sse(obj):
    return ("data: " + json.dumps(obj) + "\n\n").encode()


class Handler(http.server.BaseHTTPRequestHandler):
    def log_message(self, *a):
        pass

    def do_POST(self):
        length = int(self.headers.get("Content-Length", 0))
        self.rfile.read(length)
        calls[0] += 1
        if CALL_LOG:
            with open(CALL_LOG, "a") as f:
                f.write("call\n")

        self.send_response(200)
        self.send_header("Content-Type", "text/event-stream")
        self.end_headers()

        if calls[0] == 1:
            self.wfile.write(sse({"choices": [{"delta": {"tool_calls": [{
                "index": 0, "id": "call_1", "type": "function",
                "function": {
                    "name": "schedule_next_check",
                    "arguments": json.dumps({
                        "seconds": SCHEDULE_SECONDS,
                        "reason": "test override",
                    }),
                },
            }]}}]}))
            self.wfile.write(sse({"choices": [{"delta": {}, "finish_reason": "tool_calls"}]}))
        else:
            self.wfile.write(sse({"choices": [{"delta": {
                "content": "Nothing more to do right now."}}]}))
            self.wfile.write(sse({"choices": [{"delta": {}, "finish_reason": "stop"}]}))
        self.wfile.write(b"data: [DONE]\n\n")

    def do_GET(self):
        self.send_response(200)
        self.send_header("Content-Type", "application/json")
        body = b'{"data":[{"id":"mock-model"}]}'
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)


if __name__ == "__main__":
    port = int(sys.argv[1]) if len(sys.argv) > 1 else 0
    server = http.server.HTTPServer(("127.0.0.1", port), Handler)
    print(server.server_port, flush=True)
    server.serve_forever()
