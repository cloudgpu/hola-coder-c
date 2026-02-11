#!/usr/bin/env python3
"""The ask_user tool over the app server: a real `hola-coder -d` asks the client a question and resumes with the answer.

A scripted OpenAI-style server calls ask_user with two questions. The test plays the client: it answers
`item/tool/requestUserInput` (the server request the tool sends), then checks that the answer reaches the model as a
tool result, that the turn completes (not failed) when the reply ends with a question, that no generic tool item is
drawn for ask_user, and that a dismissed question is reported as dismissed.
"""

import json
import os
import queue
import shutil
import subprocess
import sys
import tempfile
import threading
import time
import http.server
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
CODER = ROOT / "foundation_apps/hola-coder/bin/hola-coder"
CODER_TOOLS = ROOT / "foundation_apps/hola-coder/plugins/coder_tools.so"
FINAL = "Shall I continue?"
ASK_ARGS = {
    "questions": [
        {"question": "Which style should the output follow?", "header": "Style",
         "options": [{"label": "A", "description": "plain"}, {"label": "B"}, {"label": "C"}]},
        {"question": "Which checks should run on the build",
         "multi_select": True, "options": [{"label": "B"}, {"label": "C"}, {"label": "D"}]},
    ]
}
DEFAULT_HEADER = "Which checks should run"


def chunk(delta, finish=None, usage=None):
    body = {"id": "x", "object": "chat.completion.chunk", "model": "mock",
            "choices": [{"index": 0, "delta": delta, "finish_reason": finish}]}
    if usage:
        body["usage"] = usage
    return ("data: " + json.dumps(body) + "\n\n").encode()


USAGE = {"prompt_tokens": 100, "completion_tokens": 10, "total_tokens": 110}


PLAN_ARGS = {"goal": "Write the output", "tasks": [{"title": "Write the output"}]}


class ScriptedModel(http.server.BaseHTTPRequestHandler):
    """Step 1 creates a plan (an open plan is what makes an unanswered question look like an unfinished task),
    step 2 calls ask_user, and every later request answers with a question in plain text."""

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
        steps = sum(1 for m in request.get("messages", []) if m.get("role") == "tool")
        calls = [("create_plan", PLAN_ARGS), ("ask_user", self.server.ask_args)]
        if steps < len(calls):
            name, args = calls[steps]
            out.write(chunk({"role": "assistant", "content": ""}))
            out.write(chunk({"tool_calls": [{"index": 0, "id": f"call-{steps}", "type": "function",
                                             "function": {"name": name, "arguments": json.dumps(args)}}]}))
            out.write(chunk({}, "tool_calls", USAGE))
        else:
            out.write(chunk({"role": "assistant", "content": FINAL}))
            out.write(chunk({}, "stop", USAGE))
        out.write(b"data: [DONE]\n\n")
        out.flush()


def tool_text(message):
    content = message.get("content")
    if isinstance(content, list):
        return "".join(p.get("text", "") for p in content if isinstance(p, dict))
    return str(content or "")


class Daemon:
    """A `hola-coder -d` child: one reader thread sorts its stdout into responses, server requests and notifications."""

    def __init__(self, env, cwd, log):
        self.proc = subprocess.Popen([str(CODER), "-d"], cwd=cwd, env=env, stdin=subprocess.PIPE,
                                     stdout=subprocess.PIPE, stderr=log, text=True, bufsize=1)
        self.cond = threading.Condition()
        self.responses = {}
        self.server_requests = []
        self.notifications = []
        self.next_id = 1
        threading.Thread(target=self._read, daemon=True).start()

    def _read(self):
        for line in self.proc.stdout:
            try:
                msg = json.loads(line)
            except ValueError:
                continue
            with self.cond:
                if "method" in msg and "id" in msg:
                    self.server_requests.append(msg)
                elif "method" in msg:
                    self.notifications.append(msg)
                elif "id" in msg:
                    self.responses[msg["id"]] = msg
                self.cond.notify_all()

    def send(self, obj):
        self.proc.stdin.write(json.dumps(obj) + "\n")
        self.proc.stdin.flush()

    def wait(self, pred, timeout, what):
        deadline = time.monotonic() + timeout
        with self.cond:
            while True:
                hit = pred()
                if hit:
                    return hit
                left = deadline - time.monotonic()
                if left <= 0:
                    raise AssertionError(f"timed out waiting for {what}")
                self.cond.wait(left)

    def call(self, method, params):
        rid = self.next_id
        self.next_id += 1
        self.send({"id": rid, "method": method, "params": params})
        return self.wait(lambda: self.responses.get(rid), 20, f"the response to {method}")

    def kill(self):
        try:
            self.proc.stdin.close()
        except OSError:
            pass
        self.proc.kill()
        self.proc.wait()


def check_style_questions(questions):
    assert [q["id"] for q in questions] == ["q1", "q2"], questions
    assert questions[0]["header"] == "Style", questions[0]
    assert questions[1]["header"] == DEFAULT_HEADER, questions[1]
    assert questions[0]["question"] and questions[1]["question"], questions
    assert [o["label"] for o in questions[0]["options"]] == ["A", "B", "C"], questions[0]
    assert questions[0]["options"][0]["description"] == "plain", questions[0]
    assert questions[0]["multiSelect"] is False and questions[0]["isOther"] is True, questions[0]
    assert questions[1]["multiSelect"] is True and questions[1]["isOther"] is True, questions[1]
    assert all(q.get("isSecret") is False for q in questions), questions


def check_database_question(questions):
    assert [q["id"] for q in questions] == ["q1"], questions
    assert questions[0]["header"] == "Database", questions[0]
    assert questions[0]["question"] == "Which database should I use?", questions[0]
    assert [o["label"] for o in questions[0]["options"]] == ["SQLite", "Postgres"], questions[0]
    assert all("description" not in o for o in questions[0]["options"]), questions[0]
    assert questions[0]["multiSelect"] is False and questions[0]["isOther"] is True, questions[0]


def run_case(name, ask_args, answer_result, check, check_questions=None):
    """Runs one turn in which the model calls ask_user with ask_args. With check_questions the client must receive
    the question and answer it (answer_result); with None no question may be sent and the tool result is checked."""
    home = Path(tempfile.mkdtemp(prefix="hola-ask-user-"))
    work = home / "work"
    plugins = home / "plugins"
    work.mkdir()
    plugins.mkdir()
    (home / ".hola").mkdir()
    shutil.copyfile(CODER_TOOLS, plugins / "coder_tools.so")

    model = http.server.ThreadingHTTPServer(("127.0.0.1", 0), ScriptedModel)
    model.requests = []
    model.ask_args = ask_args
    threading.Thread(target=model.serve_forever, daemon=True).start()
    env = dict(os.environ)
    env.update(HOME=str(home), HOLA_NO_CLOUD="1", HOLA_PLUGIN_DIR=str(plugins), OPENAI_API_KEY="mock",
               OPENAI_MODEL="mock-model", OPENAI_BASE_URL=f"http://127.0.0.1:{model.server_address[1]}/v1",
               HOLA_ADAPTIVE_REASONING="0", HOLA_ADAPTIVE_TOOLS="0", HOLA_REQUIRE_APPROVAL="0")
    env.pop("HOLA_ASK_USER", None)
    daemon = None
    try:
        with open(home / "stderr.log", "w") as log:
            daemon = Daemon(env, str(work), log)
            init = daemon.call("initialize", {"clientInfo": {"name": "ask-user-test", "version": "0"},
                                              "capabilities": {"experimentalApi": True}})
            assert "result" in init, init
            daemon.send({"method": "initialized", "params": {}})
            thread_id = daemon.call("thread/start", {"cwd": str(work)})["result"]["thread"]["id"]
            turn = daemon.call("turn/start", {"threadId": thread_id, "input": [
                {"type": "text", "text": "Pick the style and the checks for the build."}]})
            assert "result" in turn, turn
            turn_id = turn["result"]["turn"]["id"]

            if check_questions is not None:
                request = daemon.wait(lambda: next((m for m in daemon.server_requests
                                                    if m["method"] == "item/tool/requestUserInput"), None),
                                      20, "item/tool/requestUserInput")
                params = request["params"]
                assert params["threadId"] == thread_id and params["turnId"] == turn_id, params
                check_questions(params["questions"])
                # The ask must not be drawn as a generic tool item.
                for n in daemon.notifications:
                    item = n.get("params", {}).get("item", {})
                    assert not (item.get("type") == "mcpToolCall" and item.get("tool") == "ask_user"), n
                    assert item.get("id") != params["itemId"], n
                daemon.send({"id": request["id"], "result": answer_result})
            else:
                time.sleep(0.5)
                assert not any(m["method"] == "item/tool/requestUserInput" for m in daemon.server_requests), \
                    "an invalid ask_user call must not reach the client"

            done = daemon.wait(lambda: next((n for n in daemon.notifications
                                             if n["method"] == "turn/completed"
                                             and n["params"].get("threadId") == thread_id), None),
                               30, "turn/completed")
            status = done["params"]["turn"]["status"]
            assert status == "completed", f"turn ended as {status!r}: {done}"
            texts = [n["params"]["item"]["text"] for n in daemon.notifications
                     if n["method"] == "item/completed" and n["params"].get("item", {}).get("type") == "agentMessage"]
            assert texts and texts[-1] == FINAL, texts
            assert not any("Task incomplete" in json.dumps(n) for n in daemon.notifications)

            tool_messages = [m for m in model.requests[-1]["messages"] if m.get("role") == "tool"]
            assert tool_messages, model.requests[-1]["messages"]
            check(tool_text(tool_messages[-1]))
            assert any(t["function"]["name"] == "ask_user" for t in model.requests[0].get("tools", [])), \
                "ask_user is not offered to the model"
        print(f"{name}: ok")
    finally:
        if daemon:
            daemon.kill()
        model.shutdown()
        shutil.rmtree(home, ignore_errors=True)


def check_invalid(result):
    assert "must be an array" in result, result
    assert "A correct call looks like this" in result, result
    assert '{"questions":[{"question":"Which database should I use?"' in result, result
    assert "Do not continue with the task until the user has answered; fix the call and ask again." in result, result


def check_answered(result):
    assert "- Style: A\n" in result, result
    assert "- Which checks should run: B, C\n" in result, result


def check_answered_db(result):
    assert "- Database: SQLite\n" in result, result


def check_dismissed(result):
    assert "dismissed the question without answering" in result, result


def main():
    if not CODER.exists():
        print("test-app-server-ask-user: hola-coder binary not built; skipped")
        return 0
    if not CODER_TOOLS.exists():
        print("test-app-server-ask-user: coder_tools.so not built; skipped")
        return 0
    run_case("answered", ASK_ARGS, {"answers": {"q1": {"answers": ["A"]}, "q2": {"answers": ["B", "C"]}}},
             check_answered, check_style_questions)
    run_case("dismissed", ASK_ARGS, {"answers": {}}, check_dismissed, check_style_questions)
    # The model sends `questions` as a JSON string with surrounding newlines.
    run_case("stringified array", {"questions": "\n" + json.dumps(ASK_ARGS["questions"], indent=2) + "\n"},
             {"answers": {"q1": {"answers": ["A"]}, "q2": {"answers": ["B", "C"]}}},
             check_answered, check_style_questions)
    # A single question object instead of an array, with plain-string options.
    single = {"questions": {"question": "Which database should I use?", "header": "Database",
                            "options": ["SQLite", "Postgres"]}}
    run_case("single object, string options", single, {"answers": {"q1": {"answers": ["SQLite"]}}},
             lambda r: check_answered_db(r), check_database_question)
    run_case("string options in array", {"questions": [{"question": "Which database should I use?",
                                                       "header": "Database", "options": ["SQLite", "Postgres"]}]},
             {"answers": {"q1": {"answers": ["SQLite"]}}}, check_answered_db, check_database_question)
    # Invalid arguments: no question reaches the client; the tool result carries the example.
    run_case("invalid questions", {"questions": "not json ["}, None, check_invalid)
    print("test-app-server-ask-user: all checks passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
