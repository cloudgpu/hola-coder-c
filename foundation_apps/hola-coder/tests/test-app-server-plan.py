#!/usr/bin/env python3
"""The plan tools over the app server: a real `hola-coder -d` sends `turn/plan/updated` after each plan tool.

A scripted OpenAI-style server calls create_plan with three steps, then next_task, then mark_task_done for the task
that next_task started, then answers. The test plays the client and checks that each plan tool is followed by a
turn/plan/updated notification with the plan's steps and statuses (pending, then inProgress, then completed), that the
notification comes after the tool's item/completed, and that a plan tool with no active plan sends no notification.
"""

import json
import os
import re
import shutil
import sys
import tempfile
import threading
import http.server
from pathlib import Path

from importlib.machinery import SourceFileLoader

ROOT = Path(__file__).resolve().parents[3]
CODER = ROOT / "foundation_apps/hola-coder/bin/hola-coder"
CODER_TOOLS = ROOT / "foundation_apps/hola-coder/plugins/coder_tools.so"
FINAL = "Three steps are planned; the first is done."
TITLES = ["Read the sources", "Write the draft", "Review the draft"]
CREATE_ARGS = {"goal": "Ship the draft", "tasks": [{"title": t} for t in TITLES]}
TASK_ID = re.compile(r"Task ID: (\S+)")


def chunk(delta, finish=None, usage=None):
    body = {"id": "x", "object": "chat.completion.chunk", "model": "mock",
            "choices": [{"index": 0, "delta": delta, "finish_reason": finish}]}
    if usage:
        body["usage"] = usage
    return ("data: " + json.dumps(body) + "\n\n").encode()


USAGE = {"prompt_tokens": 100, "completion_tokens": 10, "total_tokens": 110}


def tool_text(message):
    content = message.get("content")
    if isinstance(content, list):
        return "".join(p.get("text", "") for p in content if isinstance(p, dict))
    return str(content or "")


def script_steps(tool_results):
    """create_plan, then next_task and mark_task_done for each step. The run only completes once every step is
    done (the core's plan check), so the model works through all of them before it answers."""
    steps = len(tool_results)
    if steps == 0:
        return ("create_plan", CREATE_ARGS)
    if steps > 2 * len(TITLES):
        return None
    if steps % 2 == 1:
        return ("next_task", {})
    match = TASK_ID.search(tool_results[-1])
    return ("mark_task_done", {"task_id": match.group(1) if match else "missing"})


def no_plan_steps(tool_results):
    return ("next_task", {}) if not tool_results else None


class ScriptedModel(http.server.BaseHTTPRequestHandler):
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
        request = json.loads(self.rfile.read(length) or b"{}")
        if self.path != "/v1/chat/completions":
            body = b"{}"
            self.send_response(404)
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)
            return
        self.server.requests.append(request)
        self.send_response(200)
        self.send_header("Content-Type", "text/event-stream")
        self.end_headers()
        out = self.wfile
        results = [tool_text(m) for m in request.get("messages", []) if m.get("role") == "tool"]
        call = self.server.script(results)
        if call is not None:
            name, args = call
            out.write(chunk({"role": "assistant", "content": ""}))
            out.write(chunk({"tool_calls": [{"index": 0, "id": f"call-{len(results)}", "type": "function",
                                             "function": {"name": name, "arguments": json.dumps(args)}}]}))
            out.write(chunk({}, "tool_calls", USAGE))
        else:
            out.write(chunk({"role": "assistant", "content": FINAL}))
            out.write(chunk({}, "stop", USAGE))
        out.write(b"data: [DONE]\n\n")
        out.flush()


def load_daemon_class():
    """Reuse the Daemon client from the ask-user test."""
    module = SourceFileLoader("ask_user_test", str(Path(__file__).with_name("test-app-server-ask-user.py"))).load_module()
    return module.Daemon


def run_case(name, script, check):
    Daemon = load_daemon_class()
    home = Path(tempfile.mkdtemp(prefix="hola-plan-"))
    work = home / "work"
    plugins = home / "plugins"
    work.mkdir()
    plugins.mkdir()
    (home / ".hola").mkdir()
    shutil.copyfile(CODER_TOOLS, plugins / "coder_tools.so")

    model = http.server.ThreadingHTTPServer(("127.0.0.1", 0), ScriptedModel)
    model.requests = []
    model.script = script
    threading.Thread(target=model.serve_forever, daemon=True).start()
    env = dict(os.environ)
    env.update(HOME=str(home), HOLA_NO_CLOUD="1", HOLA_PLUGIN_DIR=str(plugins), OPENAI_API_KEY="mock",
               OPENAI_MODEL="mock-model", OPENAI_BASE_URL=f"http://127.0.0.1:{model.server_address[1]}/v1",
               HOLA_ADAPTIVE_REASONING="0", HOLA_ADAPTIVE_TOOLS="0", HOLA_REQUIRE_APPROVAL="0")
    env.pop("HOLA_PROJECT_ROOT", None)
    daemon = None
    try:
        with open(home / "stderr.log", "w") as log:
            daemon = Daemon(env, str(work), log)
            init = daemon.call("initialize", {"clientInfo": {"name": "plan-test", "version": "0"},
                                              "capabilities": {"experimentalApi": True}})
            assert "result" in init, init
            daemon.send({"method": "initialized", "params": {}})
            thread_id = daemon.call("thread/start", {"cwd": str(work)})["result"]["thread"]["id"]
            turn = daemon.call("turn/start", {"threadId": thread_id, "input": [
                {"type": "text", "text": "Plan the draft and start on it."}]})
            assert "result" in turn, turn
            turn_id = turn["result"]["turn"]["id"]
            done = daemon.wait(lambda: next((n for n in daemon.notifications
                                             if n["method"] == "turn/completed"
                                             and n["params"].get("threadId") == thread_id), None),
                               30, "turn/completed")
            status = done["params"]["turn"]["status"]
            assert status == "completed", f"turn ended as {status!r}: {done}"
            check(daemon.notifications, thread_id, turn_id)
        print(f"{name}: ok")
    finally:
        if daemon:
            daemon.kill()
        model.shutdown()
        shutil.rmtree(home, ignore_errors=True)


def ordered_events(notifications, thread_id):
    """A flat list of ("tool", name, status) for each finished tool item and ("plan", steps) for each plan update."""
    events = []
    for n in notifications:
        params = n.get("params", {})
        if params.get("threadId") != thread_id:
            continue
        if n["method"] == "item/completed" and params["item"].get("type") == "mcpToolCall":
            events.append(("tool", params["item"]["tool"], params["item"]["status"]))
        elif n["method"] == "turn/plan/updated":
            events.append(("plan", [(s["step"], s["status"]) for s in params["plan"]]))
    return events


def snapshot(active, done):
    """The plan as the client should see it: done steps completed, the active one inProgress, the rest pending."""
    return [(t, "completed" if i < done else "inProgress" if i == active else "pending")
            for i, t in enumerate(TITLES)]


def check_plan(notifications, thread_id, turn_id):
    events = ordered_events(notifications, thread_id)
    plans = [n for n in notifications if n["method"] == "turn/plan/updated"]
    assert all(n["params"]["turnId"] == turn_id for n in plans), plans
    expected = [("tool", "create_plan", "completed"), ("plan", snapshot(None, 0))]
    for i in range(len(TITLES)):
        expected += [("tool", "next_task", "completed"), ("plan", snapshot(i, i)),
                     ("tool", "mark_task_done", "completed"), ("plan", snapshot(None, i + 1))]
    assert events == expected, f"events were {events}"
    # The plan is a whole-list snapshot whose items carry the shape Paseo reads: step and status only.
    for n in plans:
        for s in n["params"]["plan"]:
            assert set(s) == {"step", "status"}, s


def check_no_plan(notifications, thread_id, turn_id):
    events = ordered_events(notifications, thread_id)
    assert [e for e in events if e[0] == "plan"] == [], f"unexpected plan update: {events}"
    assert ("tool", "next_task", "completed") in events, events


def main():
    if not CODER.exists():
        print("test-app-server-plan: hola-coder binary not built; skipped")
        return 0
    if not CODER_TOOLS.exists():
        print("test-app-server-plan: coder_tools.so not built; skipped")
        return 0
    run_case("create-next-done", script_steps, check_plan)
    run_case("no-active-plan", no_plan_steps, check_no_plan)
    print("test-app-server-plan: all checks passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
