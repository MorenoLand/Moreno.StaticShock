#!/usr/bin/env python3
"""Model Context Protocol server over stdio for target inspection, workspace creation and pipeline steps."""
import json
import subprocess
import sys
from pathlib import Path
import target

STEPS = ("doctor", "ida", "analyze", "functions", "rtti", "lift", "asm", "api", "build", "all", "manifest", "inventory", "verify", "readiness", "progress", "unknowns", "swf", "flash", "native")
TEXT = {"type": "string"}


def tool(name, description, props, required):
    return {"name": name, "description": description, "inputSchema": {"type": "object", "properties": props, "required": required}}


TOOLS = [
    tool("inspect_target", "Identify a PE or SWF file and report its route and next steps.", {"path": TEXT}, ["path"]),
    tool("init_workspace", "Create a build workspace for a target outside the toolkit.", {"target": TEXT, "dir": TEXT}, ["target", "dir"]),
    tool("run_step", "Run one pipeline step inside a workspace.", {"workspace": TEXT, "step": {"type": "string", "enum": list(STEPS)}, "args": {"type": "array", "items": TEXT}, "timeout": {"type": "integer"}}, ["workspace", "step"]),
]


def call(name, args):
    if name == "inspect_target":
        return json.dumps(target.inspect(args["path"]), indent=1), False
    if name == "init_workspace":
        return json.dumps(target.init(args["target"], args["dir"]), indent=1), False
    if name != "run_step" or args["step"] not in STEPS:
        raise ValueError("unknown tool or step")
    ws = Path(args["workspace"]).resolve()
    if ws == target.ROOT or target.ROOT in ws.parents or not (ws / "static_shock.py").is_file():
        raise ValueError("not a workspace: %s" % ws)
    r = subprocess.run([sys.executable, str(ws / "static_shock.py"), args["step"], *args.get("args", [])], cwd=ws, capture_output=True, text=True, errors="replace", stdin=subprocess.DEVNULL, timeout=args.get("timeout", 1800))
    return "exit %d\n%s" % (r.returncode, (r.stdout + r.stderr)[-20000:]), r.returncode != 0


def handle(method, params):
    if method == "initialize":
        return {"protocolVersion": params.get("protocolVersion", "2025-06-18"), "capabilities": {"tools": {}}, "serverInfo": {"name": "static-shock", "version": "1"}}
    if method == "tools/list":
        return {"tools": TOOLS}
    if method == "ping":
        return {}
    if method != "tools/call":
        return None
    try:
        text, failed = call(params["name"], params.get("arguments", {}))
    except (Exception, SystemExit) as error:
        text, failed = str(error), True
    return {"content": [{"type": "text", "text": text}], "isError": failed}


def serve():
    for line in sys.stdin:
        if not line.strip():
            continue
        msg = json.loads(line)
        if "id" not in msg:
            continue
        result = handle(msg.get("method"), msg.get("params") or {})
        reply = {"error": {"code": -32601, "message": "method not found"}} if result is None else {"result": result}
        print(json.dumps({"jsonrpc": "2.0", "id": msg["id"], **reply}), flush=True)


if __name__ == "__main__":
    serve()
