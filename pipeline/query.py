#!/usr/bin/env python3
"""Per-function queries and differential verification for an x86 workspace, printed as JSON."""
import argparse
import csv
import json
import os
import re
import subprocess
import sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import cfg
import progress

DEF = re.compile(r"^void f_([0-9a-f]{8})(?:_lifted)?\(void\)[^;{\n]*\r?\n?\{", re.M)
REF = re.compile(r"\bf_([0-9a-f]{8})(?:_lifted)?\b")


def table():
    path = cfg.DATA / "functions.tsv"
    if not path.is_file():
        sys.exit("functions.tsv is missing; run: python static_shock.py functions")
    work = progress.load(progress.WORK, {}).get("functions", {})
    out = {}
    for r in csv.DictReader(open(path, encoding="utf-8"), delimiter="\t"):
        ea = int(r["ea"], 16)
        entry = work.get("0x%08x" % ea, {})
        out[ea] = {"address": "0x%08x" % ea, "name": r["name"], "size": int(r["size"]), "category": r["category"], "status": entry.get("status", "unclaimed"), "note": entry.get("note", "")}
    return out


def bodies():
    out = {}
    for path in sorted(cfg.SRC.rglob("*.c")):
        text = path.read_text(encoding="utf-8", errors="replace")
        for m in DEF.finditer(text):
            end = text.find("\n}", m.end())
            out[int(m.group(1), 16)] = (path.relative_to(cfg.ROOT).as_posix(), text[m.start():end + 2 if end >= 0 else m.end()])
    return out


def listing(ea, size):
    from capstone import CS_ARCH_X86, CS_MODE_32, Cs
    from pe_image import Image
    return ["%08x: %s %s" % (i.address, i.mnemonic, i.op_str) for i in Cs(CS_ARCH_X86, CS_MODE_32).disasm(Image(cfg.game_exe()).read(ea, size), ea)]


def show(ea):
    rows, code = table(), bodies()
    if ea not in rows:
        sys.exit("unknown function: 0x%08x" % ea)
    file, text = code.get(ea, ("", ""))
    names = lambda eas: [{"address": "0x%08x" % a, "name": rows[a]["name"] if a in rows else ""} for a in sorted(eas)]
    pseudo = next(iter(sorted((cfg.ROOT / "pseudo").glob("*%08x*.c" % ea))), None)
    return dict(rows[ea], file=file, asm=listing(ea, rows[ea]["size"])[:2000], pseudocode=pseudo.read_text(encoding="utf-8", errors="replace")[:20000] if pseudo else "", lifted=text[:40000],
                callees=names({int(a, 16) for a in REF.findall(text)} - {ea}), callers=names({a for a, (_, t) in code.items() if a != ea and "%08x" % ea in REF.findall(t)}))


def queue(match, status, limit):
    rows = list(table().values())
    counts = {s: sum(r["status"] == s for r in rows) for s in progress.STATUSES}
    hits = [r for r in rows if (not match or match.lower() in (r["address"] + " " + r["name"] + " " + r["category"]).lower()) and (not status or r["status"] == status)]
    return {"total": len(rows), "counts": counts, "matched": len(hits), "functions": sorted(hits, key=lambda r: r["size"])[:limit]}


def mark(ea, status, note):
    if ea not in table():
        sys.exit("unknown function: 0x%08x" % ea)
    data = progress.load(progress.WORK, {"schema": 1, "functions": {}})
    data.setdefault("functions", {})["0x%08x" % ea] = {"status": status, "owner": "", "note": note}
    progress.save_work(data)
    return {"address": "0x%08x" % ea, "status": status, "note": note}


def run(*args):
    r = subprocess.run([sys.executable, *map(str, args)], cwd=cfg.ROOT, capture_output=True, text=True, errors="replace")
    return r.returncode, r.stdout + r.stderr


def verify(eas, tests, build):
    if build:
        code, out = run(cfg.ROOT / "build.py", "--driver")
        if code:
            sys.exit("driver build failed:\n" + out[-4000:])
    results = []
    for ea in eas:
        args = [cfg.ROOT / "pipeline" / "difftest.py", "--funcs", "%x" % ea, "--tests", tests, "--show"]
        code, out = run(*args)
        passed = re.search(r"tests passed: (\d+); functions with a mismatch: (\d+); functions whose C hit an unsupported/unknown path: (\d+)", out)
        cases = re.search(r"unicorn produced (\d+) test cases", out)
        total = int(cases.group(1)) if cases else 0
        if code or not passed:
            state, note = "error", out[-2000:]
        elif int(passed.group(2)):
            state, note = "mismatch", out[out.find("MISMATCH"):][:4000]
        elif int(passed.group(3)):
            state, note = "unsupported", "lifted C reached an unsupported path"
        elif not total:
            reason = re.search(r"NOCASE [0-9a-f]+ (.*)", out)
            state, note = "untested", reason.group(1) if reason else "no cases"
        elif int(passed.group(1)) != total:
            state, note = "untested", "%s of %d cases compared" % (passed.group(1), total)
        else:
            state, note = "passed", "%d differential cases match%s" % (total, ", imports stubbed" if "STUBBED " in out else "")
        if state in ("passed", "mismatch", "unsupported"):
            mark(ea, "verified" if state == "passed" else "blocked", note.splitlines()[0][:300])
        results.append({"address": "0x%08x" % ea, "result": state, "detail": note})
    return {"results": results}


def main():
    ap = argparse.ArgumentParser()
    sub = ap.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("list")
    p.add_argument("--match", default="")
    p.add_argument("--status", default="")
    p.add_argument("--limit", type=int, default=50)
    sub.add_parser("show").add_argument("address")
    p = sub.add_parser("mark")
    p.add_argument("address")
    p.add_argument("status", choices=progress.STATUSES)
    p.add_argument("--note", default="")
    p = sub.add_parser("check")
    p.add_argument("address", nargs="+")
    p.add_argument("--tests", type=int, default=8)
    p.add_argument("--no-build", action="store_true")
    a = ap.parse_args()
    out = (queue(a.match, a.status, a.limit) if a.cmd == "list" else show(int(a.address, 16)) if a.cmd == "show" else
           mark(int(a.address, 16), a.status, a.note) if a.cmd == "mark" else verify([int(x, 16) for x in a.address], a.tests, not a.no_build))
    print(json.dumps(out, indent=1))


if __name__ == "__main__":
    main()
