#!/usr/bin/env python3
"""Tool calls in `hola-coder -i` are drawn as cards, and HOLA_CARDS=0 restores the transcript lines.

A scripted OpenAI-style server answers one turn with two tool calls (run_command, then list_dir) and a final message.
The REPL runs in a real pseudo-terminal, so the colour and card paths are the ones a user sees.
"""

import http.server
import json
import os
import pty
import re
import select
import signal
import tempfile
import threading
import time
from pathlib import Path


ROOT = Path(__file__).resolve().parents[3]
CODER = ROOT / "foundation_apps/hola-coder/bin/hola-coder"
PLUGINS = ROOT / "foundation_apps/hola-coder/plugins"
PROMPT_SYMBOL_ENV = ("PROMPT", "PS1")
FINAL = "All done."
STEPS = [
    ("run_command", {"command": "echo card-ok"}),
    ("list_dir", {"path": "."}),
]
ANSI = re.compile(r"\x1b\[[0-9;?]*[ -/]*[@-~]|\x1b\][^\x07\x1b]*(?:\x07|\x1b\\)")


def chunk(delta, finish=None, usage=None):
    body = {"id": "x", "object": "chat.completion.chunk", "model": "mock",
            "choices": [{"index": 0, "delta": delta, "finish_reason": finish}]}
    if usage:
        body["usage"] = usage
    return ("data: " + json.dumps(body) + "\n\n").encode()


USAGE = {"prompt_tokens": 100, "completion_tokens": 10, "total_tokens": 110}


class ScriptedProvider(http.server.BaseHTTPRequestHandler):
    """Stateless: the number of tool results already in the request picks the step."""

    def log_message(self, *_args):
        pass

    def do_POST(self):
        length = int(self.headers.get("Content-Length", "0"))
        request = json.loads(self.rfile.read(length) or b"{}")
        done = sum(1 for m in request.get("messages", []) if m.get("role") == "tool")
        self.send_response(200)
        self.send_header("Content-Type", "text/event-stream")
        self.end_headers()
        out = self.wfile
        if done < len(STEPS):
            name, args = STEPS[done]
            out.write(chunk({"role": "assistant", "content": ""}))
            out.write(chunk({"tool_calls": [{"index": 0, "id": f"call{done}", "type": "function",
                                             "function": {"name": name, "arguments": json.dumps(args)}}]}))
            out.write(chunk({}, "tool_calls", USAGE))
        else:
            out.write(chunk({"role": "assistant", "content": FINAL}))
            out.write(chunk({}, "stop", USAGE))
        out.write(b"data: [DONE]\n\n")
        out.flush()


def plain(raw):
    """The screen as a user reads it: escapes dropped, and each line keeps only what follows its last carriage return
    (the phase line is overwritten in place)."""
    text = ANSI.sub("", raw.decode("utf-8", "replace"))
    return "\n".join(line.rstrip("\r").split("\r")[-1] for line in text.split("\n"))


def run_turn(port, work, home, cards):
    env = os.environ.copy()
    for key in PROMPT_SYMBOL_ENV:
        env.pop(key, None)
    env.update(HOME=str(home), HOLA_NO_CLOUD="1", HOLA_PLUGIN_DIR=str(PLUGINS), OPENAI_API_KEY="mock",
               OPENAI_MODEL="mock-model", OPENAI_BASE_URL=f"http://127.0.0.1:{port}/v1",
               HOLA_ADAPTIVE_REASONING="0", HOLA_ADAPTIVE_TOOLS="0")
    if cards:
        env.pop("HOLA_CARDS", None)
    else:
        env["HOLA_CARDS"] = "0"
    pid, fd = pty.fork()
    if pid == 0:
        os.chdir(work)
        os.execve(str(CODER), [str(CODER), "--new", "-i"], env)
    output = bytearray()
    try:
        deadline = time.monotonic() + 20
        os.write(fd, b"show the echo card-ok output and the listing\n")
        while time.monotonic() < deadline:
            ready, _, _ = select.select([fd], [], [], 0.1)
            if ready:
                try:
                    data = os.read(fd, 65536)
                except OSError:
                    break
                if not data:
                    break
                output.extend(data)
                text = bytes(output)
                if FINAL.encode() in text and "╰─".encode() in text.split(FINAL.encode(), 1)[1]:
                    drain_until = time.monotonic() + 0.5
                    while time.monotonic() < drain_until:
                        ready, _, _ = select.select([fd], [], [], 0.1)
                        if ready:
                            try:
                                more = os.read(fd, 65536)
                            except OSError:
                                break
                            if not more:
                                break
                            output.extend(more)
                    return plain(bytes(output))
        raise AssertionError(f"timed out waiting for the turn: {plain(bytes(output))[-1500:]!r}")
    finally:
        try:
            os.kill(pid, signal.SIGKILL)
        except ProcessLookupError:
            pass
        try:
            os.waitpid(pid, 0)
        except ChildProcessError:
            pass
        os.close(fd)


def check_cards(text):
    lines = text.split("\n")
    header = next((i for i, l in enumerate(lines) if "┌─ run · echo card-ok" in l), None)
    assert header is not None, text[-2000:]
    body = next((i for i, l in enumerate(lines) if l.startswith("│ │ $ echo card-ok")), None)
    assert body is not None and body > header, text[-2000:]
    footer = next((i for i, l in enumerate(lines) if i > body and l.startswith("│ └─ ✓")), None)
    assert footer is not None and footer > body, text[-2000:]
    assert any(l.startswith("│ ┌─ list") for l in lines), text[-2000:]
    assert "All done." in text, text[-2000:]


def check_plain(text):
    assert "┌─" not in text, text[-2000:]
    assert "$ echo card-ok" in text, text[-2000:]


def main():
    if os.name != "posix" or not hasattr(pty, "fork"):
        print("skip: no pty on this platform")
        return
    try:
        os.openpty()
    except OSError:
        print("skip: no pty available")
        return
    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), ScriptedProvider)
    thread = threading.Thread(target=server.serve_forever, daemon=True)
    thread.start()
    try:
        with tempfile.TemporaryDirectory(prefix="hola-tool-cards-") as temp:
            root = Path(temp)
            for label, cards in (("cards", True), ("HOLA_CARDS=0", False)):
                home, work = root / f"home-{label}", root / f"work-{label}"
                home.mkdir()
                work.mkdir()
                (work / "notes.txt").write_text("hello\n")
                text = run_turn(server.server_port, work, home, cards)
                if cards:
                    check_cards(text)
                else:
                    check_plain(text)
    finally:
        server.shutdown()
        server.server_close()
    print("ok: tool calls draw as cards; HOLA_CARDS=0 keeps the transcript lines")


if __name__ == "__main__":
    main()
