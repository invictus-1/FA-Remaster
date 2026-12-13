#!/usr/bin/env python3
"""map_mcp.py: the map tool (moho64map) as an MCP server, so that a language model can steer it.

    py -I map_mcp.py <moho64map.exe> --work <folder> [the program's other options]
    py -I map_mcp.py <moho64map.exe> --work <folder> ... --call <command> ['{"x":512}']     one command, its answer printed

As an MCP server it talks over stdin and stdout (one JSON-RPC message a line) and offers the program's own list of commands
as tools. The program is started with the options given here when a command comes and it does not run; one that runs
already with the same --work folder is used as it is. A picture comes back as a picture. Python's own library only.
"""
import base64
import ctypes
import json
import os
import socket
import subprocess
import sys
import time

START_SECONDS = 180

# [viewer] (with --viewer and --models <folder>) this script's own tool, not one of the program's
MODELS_LOAD = {
    "name": "models_load",
    "description": "Reads the models on trial again, after a file of theirs was changed or a new one added; or shows ours in their place, to compare. "
                   "The program starts anew for it (some ten seconds); the map, the light, the units and the view set by commands are put back.",
    "inputSchema": {"type": "object", "additionalProperties": False, "properties": {
        "show": {"type": "string", "enum": ["trial", "ours"], "description": "trial: the models on trial (as when left out); ours: the lab's own models"}}},
}


class Tool:
    def __init__(self, exe, options):
        self.exe, self.options = exe, options
        self.work = options[options.index("--work") + 1]
        self.link = self.lines = None
        self.key, self.number = "", 0
        self.program, self.shown = None, []  # [viewer] shown: the commands that made what is seen, in their order
        self.looking = "--viewer" in options
        self.with_trial, self.with_ours = options, None
        if self.looking and "--models" in options:
            at = options.index("--models")
            self.with_ours = options[:at] + options[at + 2:]

    def _connect(self):
        with open(os.path.join(self.work, "session.json"), encoding="utf-8") as f:
            session = json.load(f)
        if self.looking and not runs(session["pid"], self.exe):  # (one that ended badly leaves the file, and its port free for others)
            raise ValueError("the program of session.json does not run")
        self.link = socket.create_connection(("127.0.0.1", session["port"]), timeout=5)
        self.link.settimeout(600)
        self.lines, self.key = self.link.makefile("r", encoding="utf-8"), session["key"]
        if self.looking:  # (one opened on this folder by hand may be able to do everything)
            mode = self._ask("status", {}).get("guest")
            if mode != ("shaping" if "--shape-maps" in self.options else "looking"):
                self.link = None
                raise RuntimeError("another map tool is open on this folder, with other rights: close it (its window) first")

    def _ready(self):
        if self.link:
            return
        try:
            return self._connect()
        except (OSError, ValueError, KeyError):
            pass  # not running: start it
        os.makedirs(self.work, exist_ok=True)
        with open(os.path.join(self.work, "log.txt"), "w", encoding="utf-8") as log:
            program = self.program = subprocess.Popen([self.exe, *self.options, "--behind"], stdin=subprocess.DEVNULL, stdout=log, stderr=log)
        end = time.time() + START_SECONDS
        closing = time.time() + 20
        while time.time() < end:
            time.sleep(0.3)
            if program.poll() == 3 and time.time() < closing:  # (one with this folder is still closing)
                with open(os.path.join(self.work, "log.txt"), "a", encoding="utf-8") as log:
                    program = self.program = subprocess.Popen([self.exe, *self.options, "--behind"], stdin=subprocess.DEVNULL, stdout=log, stderr=log)
            elif program.poll() is not None:
                raise RuntimeError("the map tool ended at once; see " + os.path.join(self.work, "log.txt"))
            try:
                return self._connect()
            except (OSError, ValueError, KeyError):
                pass
        raise RuntimeError("the map tool did not answer within %d seconds" % START_SECONDS)

    def call(self, command, values):
        self._ready()
        result = self._ask(command, values)
        if self.with_ours:
            self._remember(command, values or {})
        return result

    def _ask(self, command, values):
        self.number += 1
        line = self.key + " " + json.dumps({"id": self.number, "command": command, "values": values or {}}) + "\n"
        try:
            self.link.sendall(line.encode("utf-8"))
            answer = self.lines.readline()
        except OSError:
            answer = ""
        if not answer:
            self.link = None
            raise RuntimeError("the map tool was closed before it answered; call again to start it anew")
        answer = json.loads(answer)
        if not answer["ok"]:
            raise ValueError(answer["error"])
        return answer["result"]

    def _remember(self, command, values):
        views = ("view_set", "view_whole")
        if command == "map_new":  # (it is open now, and is there when the program starts anew)
            command, values = "map_open", {"map": values["name"]}
        if command == "map_open":
            self.shown = [s for s in self.shown if s[0] in ("light_set", "looks_set")]
        elif command == "unit_show" and values.get("unit", "").lower() != next((s[1].get("unit", "").lower() for s in reversed(self.shown) if s[0] == "unit_show"), None):
            self.shown = [s for s in self.shown if s[0] not in ("unit_show", *views)]  # (another unit: the view goes to it anew)
        elif command == "view_whole":
            self.shown = [s for s in self.shown if s[0] not in views]
        elif command == "unit_clear":
            self.shown = [s for s in self.shown if s[0] not in ("unit_show", "unit_place")]
            return
        if command in ("map_open", "light_set", "looks_set", "unit_show", "unit_place", *views):
            self.shown.append((command, values))

    def load_models(self, show):  # the program closed and started anew, with the models on trial or with ours
        if show not in ("trial", "ours"):
            raise ValueError("show is trial or ours")
        again, session = self.shown, os.path.join(self.work, "session.json")
        ended = False
        try:
            self.call("quit", {})  # (says no while something is not saved)
        except RuntimeError:
            if self.link:
                raise
            ended = True  # (by itself: a model on trial, or the window closed)
        self.link = None
        end = time.time() + 30
        while (self.program and self.program.poll() is None) or (not self.program and os.path.exists(session)):
            if time.time() > end:
                raise RuntimeError("the map tool did not close")
            time.sleep(0.2)
        self.options = self.with_trial if show == "trial" else self.with_ours
        failed = []
        try:
            self.shown = []
            for command, values in again:
                try:
                    self.call(command, values)
                except ValueError as e:
                    failed.append(str(e))
            on_trial = self.call("status", {}).get("models_on_trial", [])
        except RuntimeError as e:
            self.shown = again  # (so that the other models can still be looked at the same way)
            raise RuntimeError(str(e) + (". A model on trial may be what ends it: models_load with show ours goes on without them" if show == "trial" else ""))
        result = {"show": show, "models_on_trial": on_trial, "not_put_back": failed}
        if ended:
            result["note"] = "the program had ended by itself before this: changes of a map since the last overlay_save are lost"
        return result


def runs(pid, exe):
    """[viewer] Whether the process `pid` is this very program."""
    system = ctypes.WinDLL("kernel32", use_last_error=True)
    system.OpenProcess.restype = ctypes.c_void_p
    process = system.OpenProcess(0x1000, False, int(pid))  # (PROCESS_QUERY_LIMITED_INFORMATION)
    if not process:
        return False
    name, size = ctypes.create_unicode_buffer(32768), ctypes.c_ulong(32768)
    ended = ctypes.c_ulong(0)
    fine = (system.QueryFullProcessImageNameW(ctypes.c_void_p(process), 0, name, ctypes.byref(size))
            and system.GetExitCodeProcess(ctypes.c_void_p(process), ctypes.byref(ended)) and ended.value == 259)  # (still running)
    system.CloseHandle(ctypes.c_void_p(process))
    return bool(fine) and os.path.normcase(os.path.realpath(name.value)) == os.path.normcase(os.path.realpath(exe))


def schema_of(values, camera):
    kinds = {"number": "number", "text": "string", "yesno": "boolean"}
    made = {"type": "object", "properties": {}, "additionalProperties": False}
    for v in values:
        if v["type"] == "views":
            p = {"type": "array", "minItems": 1, "maxItems": 12, "items": schema_of(camera, [])}
        elif v["type"] in ("colour", "place"):
            p = {"type": "array", "minItems": 3, "maxItems": 3, "items": {"type": "number", "minimum": v["low"], "maximum": v["high"]}}
        elif v["type"] in ("points", "places"):
            each = 2 if v["type"] == "points" else 3
            pair = {"type": "array", "minItems": each, "maxItems": each, "items": {"type": "number", "minimum": v["low"], "maximum": v["high"]}}
            p = {"type": "array", "minItems": 1, "maxItems": 200, "items": pair}
        elif v["type"] == "names":
            p = {"anyOf": [{"type": "string"}, {"type": "array", "minItems": 1, "maxItems": 50, "items": {"type": "string"}}]}
        elif v["type"] == "sections":
            p = {"type": "array", "minItems": 1, "maxItems": 40, "items": {"type": "object"}}
        else:
            p = {"type": kinds[v["type"]]}
            if "low" in v:
                p["minimum"], p["maximum"] = v["low"], v["high"]
        p["description"] = v["what"]
        made["properties"][v["name"]] = p
    needed = [v["name"] for v in values if v["needed"]]
    if needed:
        made["required"] = needed
    return made


def content_of(result, work):
    out = [{"type": "text", "text": json.dumps(result)}]
    shots = os.path.normcase(os.path.realpath(os.path.join(work, "shots"))) + os.sep
    for picture in result.get("pictures", []):
        if not isinstance(picture, dict):  # (paint_save: the names of what it wrote)
            continue
        if not os.path.normcase(os.path.realpath(picture["file"])).startswith(shots):  # (only what the program drew)
            raise ValueError("that picture does not lie in the folder of the pictures")
        with open(picture["file"], "rb") as f:
            data = base64.b64encode(f.read()).decode("ascii")
        out.append({"type": "image", "data": data, "mimeType": "image/png" if picture["file"].endswith(".png") else "image/jpeg"})
    return out


def serve(tool):
    looking = [o for o in ("--viewer", "--shape-maps") if tool.looking and o in tool.options]
    listed = json.loads(subprocess.run([tool.exe, "--commands", *looking], capture_output=True, check=True).stdout)
    tools = [{"name": c["name"], "description": c["what"], "inputSchema": schema_of(c["values"], listed["camera"])}
             for c in listed["commands"] if c["name"] != "help"] + [MODELS_LOAD] * bool(tool.with_ours)
    names = {t["name"] for t in tools}
    for line in sys.stdin.buffer:
        if not line.strip():
            continue
        message = json.loads(line)
        if "id" not in message or "method" not in message:
            continue  # a notification
        method, values, answer = message["method"], message.get("params") or {}, {}
        if method == "initialize":
            answer["result"] = {"protocolVersion": values.get("protocolVersion", "2024-11-05"), "capabilities": {"tools": {}},
                                "serverInfo": {"name": "fa-remastered-map-tool", "version": "1"},
                                "instructions": "Steers the FA Remastered map tool: map_open first, then look with view_shot."}
        elif method == "ping":
            answer["result"] = {}
        elif method == "tools/list":
            answer["result"] = {"tools": tools}
        elif method == "tools/call":
            try:
                name, given = values.get("name", ""), values.get("arguments") or {}
                if tool.looking and name not in names:
                    raise ValueError("there is no command \"%s\" here" % name)
                done = tool.load_models(given.get("show", "trial")) if tool.with_ours and name == "models_load" else tool.call(name, given)
                answer["result"] = {"content": content_of(done, tool.work)}
            except Exception as e:  # (the model reads what was wrong)
                answer["result"] = {"content": [{"type": "text", "text": str(e)}], "isError": True}
        else:
            answer["error"] = {"code": -32601, "message": "no such method: " + method}
        sys.stdout.buffer.write(json.dumps({"jsonrpc": "2.0", "id": message["id"], **answer}).encode("utf-8") + b"\n")
        sys.stdout.buffer.flush()


def main():
    given = sys.argv[1:]
    call = None
    if "--call" in given:
        at = given.index("--call")
        given, call = given[:at], given[at + 1:]
    if len(given) < 3 or "--work" not in given[:-1] or call == []:
        sys.exit(__doc__)
    if "--shape-maps" in given and "--viewer" not in given:
        sys.exit("--shape-maps goes with --viewer")
    tool = Tool(given[0], given[1:])
    if call is None:
        return serve(tool)
    try:
        print(json.dumps(tool.call(call[0], json.loads(call[1]) if len(call) > 1 else {}), indent=1))
    except (RuntimeError, ValueError) as e:
        sys.exit("map tool: " + str(e))


if __name__ == "__main__":
    main()
