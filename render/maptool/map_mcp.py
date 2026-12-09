#!/usr/bin/env python3
"""map_mcp.py: the map tool (moho64map) as an MCP server, so that a language model can steer it.

    py -I map_mcp.py <moho64map.exe> --work <folder> [the program's other options]
    py -I map_mcp.py <moho64map.exe> --work <folder> ... --call <command> ['{"x":512}']     one command, its answer printed

As an MCP server it talks over stdin and stdout (one JSON-RPC message a line) and offers the program's own list of commands
as tools. The program is started with the options given here when a command comes and it does not run; one that runs
already with the same --work folder is used as it is. A picture comes back as a picture. Python's own library only.
"""
import base64
import json
import os
import socket
import subprocess
import sys
import time

START_SECONDS = 180


class Tool:
    def __init__(self, exe, options):
        self.exe, self.options = exe, options
        self.work = options[options.index("--work") + 1]
        self.link = self.lines = None
        self.key, self.number = "", 0

    def _connect(self):
        with open(os.path.join(self.work, "session.json"), encoding="utf-8") as f:
            session = json.load(f)
        self.link = socket.create_connection(("127.0.0.1", session["port"]), timeout=5)
        self.link.settimeout(600)
        self.lines, self.key = self.link.makefile("r", encoding="utf-8"), session["key"]

    def _ready(self):
        if self.link:
            return
        try:
            return self._connect()
        except (OSError, ValueError, KeyError):
            pass  # not running: start it
        os.makedirs(self.work, exist_ok=True)
        with open(os.path.join(self.work, "log.txt"), "w", encoding="utf-8") as log:
            program = subprocess.Popen([self.exe, *self.options, "--behind"], stdin=subprocess.DEVNULL, stdout=log, stderr=log)
        end = time.time() + START_SECONDS
        while time.time() < end:
            time.sleep(0.3)
            if program.poll() is not None:
                raise RuntimeError("the map tool ended at once; see " + os.path.join(self.work, "log.txt"))
            try:
                return self._connect()
            except (OSError, ValueError, KeyError):
                pass
        raise RuntimeError("the map tool did not answer within %d seconds" % START_SECONDS)

    def call(self, command, values):
        self._ready()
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


def content_of(result):
    out = [{"type": "text", "text": json.dumps(result)}]
    for picture in result.get("pictures", []):
        with open(picture["file"], "rb") as f:
            data = base64.b64encode(f.read()).decode("ascii")
        out.append({"type": "image", "data": data, "mimeType": "image/png" if picture["file"].endswith(".png") else "image/jpeg"})
    return out


def serve(tool):
    listed = json.loads(subprocess.run([tool.exe, "--commands"], capture_output=True, check=True).stdout)
    tools = [{"name": c["name"], "description": c["what"], "inputSchema": schema_of(c["values"], listed["camera"])}
             for c in listed["commands"] if c["name"] != "help"]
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
                answer["result"] = {"content": content_of(tool.call(values.get("name", ""), values.get("arguments")))}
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
    tool = Tool(given[0], given[1:])
    if call is None:
        return serve(tool)
    try:
        print(json.dumps(tool.call(call[0], json.loads(call[1]) if len(call) > 1 else {}), indent=1))
    except (RuntimeError, ValueError) as e:
        sys.exit("map tool: " + str(e))


if __name__ == "__main__":
    main()
