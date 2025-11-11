#!/usr/bin/env python3
"""Exercise Ctrl-C and Escape through a real terminal while a provider hangs."""

import http.server
import os
import pty
import select
import signal
import tempfile
import threading
import time
from pathlib import Path


ROOT = Path(__file__).resolve().parents[3]
CODER = ROOT / "foundation_apps/hola-coder/bin/hola-coder"
PROMPT = "❯".encode()


class SlowProvider(http.server.BaseHTTPRequestHandler):
    calls = 0
    lock = threading.Lock()

    def log_message(self, *_args):
        pass

    def do_POST(self):
        length = int(self.headers.get("Content-Length", "0"))
        self.rfile.read(length)
        with self.lock:
            type(self).calls += 1
        time.sleep(5)
        body = (b'{"id":"mock","object":"chat.completion","choices":'
                b'[{"index":0,"message":{"role":"assistant","content":"Done."},'
                b'"finish_reason":"stop"}],"usage":{"prompt_tokens":1,'
                b'"completion_tokens":1}}')
        try:
            self.send_response(200)
            self.send_header("Content-Type", "application/json")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)
        except (BrokenPipeError, ConnectionResetError):
            pass


def read_until(fd, predicate, timeout=8):
    output = bytearray()
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        ready, _, _ = select.select([fd], [], [], min(0.1, deadline - time.monotonic()))
        if not ready:
            continue
        try:
            data = os.read(fd, 65536)
        except OSError:
            break
        if not data:
            break
        output.extend(data)
        if predicate(output):
            return bytes(output)
    raise AssertionError(f"timed out waiting for REPL output: {output[-1500:]!r}")


def wait_for_call(previous):
    deadline = time.monotonic() + 8
    while time.monotonic() < deadline:
        with SlowProvider.lock:
            if SlowProvider.calls > previous:
                return
        time.sleep(0.02)
    raise AssertionError("provider request did not start")


def run_case(key, port, work, home):
    env = os.environ.copy()
    env.update(HOME=str(home), HOLA_NO_CLOUD="1", HOLA_PLUGIN_DIR="", OPENAI_API_KEY="mock",
               OPENAI_MODEL="mock-model", HOLA_ADAPTIVE_REASONING="0",
               OPENAI_BASE_URL=f"http://127.0.0.1:{port}/v1")
    pid, fd = pty.fork()
    if pid == 0:
        os.chdir(work)
        os.execve(str(CODER), [str(CODER), "--new", "-i"], env)
    try:
        read_until(fd, lambda out: PROMPT in out)
        with SlowProvider.lock:
            previous = SlowProvider.calls
        os.write(fd, b"hello\n")
        wait_for_call(previous)
        os.write(fd, b"\x1b[A")
        ready, _, _ = select.select([fd], [], [], 0.2)
        if ready:
            output = os.read(fd, 65536)
            assert b"Interrupted." not in output, output[-1500:]
        started = time.monotonic()
        os.write(fd, key)
        output = read_until(fd, lambda out: b"Interrupted." in out and PROMPT in out)
        assert time.monotonic() - started < 3, output[-1500:]
        # Ctrl-C at an idle prompt must exit, rather than leave fgets blocked.
        os.write(fd, b"\x03")
        deadline = time.monotonic() + 3
        while time.monotonic() < deadline:
            done, _ = os.waitpid(pid, os.WNOHANG)
            if done == pid:
                return
            time.sleep(0.05)
        raise AssertionError("Ctrl-C did not exit the idle REPL")
    finally:
        try:
            os.kill(pid, signal.SIGKILL)
        except ProcessLookupError:
            pass
        try:
            os.waitpid(pid, os.WNOHANG)
        except ChildProcessError:
            pass
        os.close(fd)


def main():
    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), SlowProvider)
    thread = threading.Thread(target=server.serve_forever, daemon=True)
    thread.start()
    try:
        with tempfile.TemporaryDirectory(prefix="hola-repl-cancel-") as temp:
            root = Path(temp)
            home, work = root / "home", root / "work"
            home.mkdir()
            work.mkdir()
            run_case(b"\x1b", server.server_port, work, home)
            run_case(b"\x03", server.server_port, work, home)
    finally:
        server.shutdown()
        server.server_close()
    print("ok: Escape and Ctrl-C cancel active turns; Ctrl-C exits idle REPL")


if __name__ == "__main__":
    main()
