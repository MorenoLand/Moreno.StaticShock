#!/usr/bin/env python3
"""Export a SWF's ActionScript with the FFDec CLI and register every function in swf_inventory.json and swf_work.json."""
import hashlib
import json
import os
import re
import subprocess
import sys
import tomllib
from pathlib import Path
ROOT = Path(__file__).resolve().parent.parent
DATA = ROOT / "recomp" / "data"
FUNC = re.compile(r"^[ \t]*(?:(?:public|private|protected|internal|static|final|override|native|dynamic)\s+)*function\s+(?:(get|set)\s+)?([\w$]+)\s*\(", re.M)
ANON = re.compile(r"^[ \t]*([^\n]*?)=[ \t]*function[ \t]*\(", re.M)
STATUSES =("unclaimed", "in_progress", "lifted", "verified", "blocked")


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def settings():
    s = tomllib.loads((ROOT / "project.toml").read_text(encoding="utf-8")).get("swf", {})
    swf = ROOT / (os.environ.get("SS_SWF") or s.get("swf") or "")
    ffdec = ROOT / (os.environ.get("SS_FFDEC") or s.get("ffdec") or "")
    if not swf.is_file():
        sys.exit("SWF not found; set [swf].swf in project.toml or SS_SWF")
    if not ffdec.is_file():
        sys.exit("FFDec not found; set [swf].ffdec in project.toml or SS_FFDEC")
    want = s.get("ffdec_sha256", "").lower()
    if want and sha256(ffdec) != want:
        sys.exit("FFDec sha256 mismatch: %s" % ffdec)
    out = ROOT / s.get("out", "swf")
    return swf, ffdec, out, int(s.get("timeout", 300))


def export(swf, ffdec, out, timeout):
    base = ["java", "-Djava.awt.headless=true", "-jar", str(ffdec)] if ffdec.suffix == ".jar" else [str(ffdec)]
    out.mkdir(parents=True, exist_ok=True)
    cmd = base + ["-timeout", str(timeout), "-onerror", "ignore", "-export", "script", str(out), str(swf)]
    print("+ " + " ".join(cmd))
    r = subprocess.run(cmd, cwd=str(ffdec.parent), timeout=timeout + 60)
    if r.returncode:
        sys.exit(r.returncode)


def body_end(text, i):
    n, depth, started, paren = len(text), 0, False, 1
    while i < n:
        c = text[i]
        if text.startswith("//", i):
            i = text.find("\n", i)
            i = n if i < 0 else i
            continue
        if text.startswith("/*", i):
            i = text.find("*/", i + 2)
            i = n if i < 0 else i + 2
            continue
        if c in "\"'":
            i += 1
            while i < n and text[i] != c:
                i += 2 if text[i] == "\\" else 1
        elif c == "(" and not started:
            paren += 1
        elif c == ")" and not started:
            paren -= 1
        elif c == ";" and not started and paren == 0:
            return i + 1
        elif c == "{":
            depth += 1
            started = True
        elif c == "}" and started:
            depth -= 1
            if depth == 0:
                return i + 1
        i += 1
    return n


def scan(out):
    funcs = []
    for path in sorted(out.rglob("*.as")):
        text = path.read_text(encoding="utf-8", errors="replace")
        rel = path.relative_to(out).as_posix()
        cls = re.sub(r"^scripts/", "", rel)[:-3].replace("/", ".")
        for m in FUNC.finditer(text):
            end = body_end(text, m.end())
            body = text[m.start():end]
            line = text.count("\n", 0, m.start()) + 1
            funcs.append({"id": "%s:%d" % (rel, line), "class": cls, "name": m.group(2), "kind": m.group(1) or "method", "file": rel, "line": line, "lines": body.count("\n") + 1, "sha256": hashlib.sha256(body.encode("utf-8")).hexdigest()})
        for m in ANON.finditer(text):
            end = body_end(text, m.end())
            body = text[m.start():end]
            line = text.count("\n", 0, m.start()) + 1
            target = m.group(1).strip().rstrip("=").strip()
            seg = re.findall(r"\[([^\[\]]*(?:\([^()]*\))?[^\[\]]*)\]\s*$|\.([\w$]+)\s*$|([\w$]+)\s*$", target)
            name = next((g for g in (seg[0] if seg else ()) if g), target[-40:] or "anonymous")
            funcs.append({"id": "%s:%d" % (rel, line), "class": cls, "name": name, "kind": "anon", "file": rel, "line": line, "lines": body.count("\n") + 1, "sha256": hashlib.sha256(body.encode("utf-8")).hexdigest()})
    seen = {}
    for f in funcs:
        seen[f["id"]] = seen.get(f["id"], 0) + 1
        if seen[f["id"]] > 1: f["id"] += "#%d" % seen[f["id"]]
    return funcs


def main():
    swf, ffdec, out, timeout = settings()
    export(swf, ffdec, out, timeout)
    funcs = scan(out)
    DATA.mkdir(parents=True, exist_ok=True)
    work_path = DATA / "swf_work.json"
    old = json.loads(work_path.read_text(encoding="utf-8")) if work_path.exists() else {}
    work = {f["id"]: old.get(f["id"], "unclaimed") for f in funcs}
    (DATA / "swf_inventory.json").write_text(json.dumps({"swf": swf.name, "swf_sha256": sha256(swf), "ffdec": ffdec.name, "functions": funcs}, indent=1) + "\n", encoding="utf-8")
    work_path.write_text(json.dumps(work, indent=1) + "\n", encoding="utf-8")
    print("swf: %d functions in %d classes" % (len(funcs), len({f["class"] for f in funcs})))


if __name__ == "__main__":
    main()
