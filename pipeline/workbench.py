#!/usr/bin/env python3
"""Local function workbench: browse x86 and Flash functions, read original and lifted source side by side, and set status and notes."""
import argparse
import http.server
import json
import re
import sys
import tomllib
from pathlib import Path
from urllib.parse import parse_qs, urlparse
ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "pipeline"))
import progress
DATA = ROOT / "recomp" / "data"
CAP = 60000
DEF = re.compile(r"^[A-Za-z_][\w \t\*]*?\b([A-Za-z_]\w*)\s*\([^;{]*\)\s*\{?\s*$", re.M)
_lifted = {}


def read(path):
    return path.read_text(encoding="utf-8", errors="replace")[:CAP] if path.is_file() else ""


def load(path, default):
    return json.loads(path.read_text(encoding="utf-8")) if path.is_file() else default


def swf_out():
    return ROOT / tomllib.loads((ROOT / "project.toml").read_text(encoding="utf-8")).get("swf", {}).get("out", "swf")


def rows():
    swf, work = load(DATA / "swf_inventory.json", {"functions": []}), load(DATA / "swf_work.json", {})
    try:
        x86 = progress.rows()
    except SystemExit:
        x86 = []
    return {"x86": [{"id": r["address"], "name": r["name"], "group": r["category"], "size": r["size"], "status": r["status"], "owner": r["owner"], "note": r["note"]} for r in x86],
            "flash": [{"id": f["id"], "name": f["name"], "group": f["class"], "size": f["lines"], "status": work.get(f["id"], "unclaimed") if isinstance(work.get(f["id"]), str) else work.get(f["id"], {}).get("status", "unclaimed"), "owner": "", "note": work.get(f["id"], {}).get("note", "") if isinstance(work.get(f["id"]), dict) else ""} for f in swf["functions"]]}


def lifted_index():
    if not _lifted:
        for path in sorted((ROOT / "src").glob("*.c")):
            text = path.read_text(encoding="utf-8", errors="replace")
            for m in DEF.finditer(text):
                end = text.find("\n}\n", m.end())
                _lifted.setdefault(m.group(1), (path.name, text[m.start():end + 3 if end >= 0 else m.end()]))
    return _lifted


def panes(view, fid):
    if view == "flash":
        f = next((x for x in load(DATA / "swf_inventory.json", {"functions": []})["functions"] if x["id"] == fid), None)
        if not f: return []
        lines = read(swf_out() / f["file"]).splitlines()
        return [{"label": "ActionScript " + f["file"], "text": "\n".join(lines[f["line"] - 1:f["line"] - 1 + f["lines"]])}]
    rec = next((r for r in rows()["x86"] if r["id"] == fid), None)
    if not rec: return []
    bare = fid[2:] if fid.startswith("0x") else fid
    pseudo = next(iter(sorted((ROOT / "pseudo").glob(fid + "_*.c")) + sorted((ROOT / "pseudo").glob(bare + "_*.c"))), None)
    hit = lifted_index().get(rec["name"])
    return [{"label": "Pseudocode", "text": read(pseudo) if pseudo else ""}, {"label": "Lifted C" + (" " + hit[0] if hit else ""), "text": hit[1][:CAP] if hit else ""}]


def set_status(view, fid, status, note):
    if status not in progress.STATUSES: return False
    if view == "x86":
        progress.set_status(fid, status, "", note)
        return True
    p = DATA / "swf_work.json"
    work = load(p, {})
    work[fid] = {"status": status, "note": note}
    p.write_text(json.dumps(work, indent=1) + "\n", encoding="utf-8")
    return True


class Handler(http.server.BaseHTTPRequestHandler):
    def send(self, code, body, ctype="application/json"):
        data = body if isinstance(body, bytes) else body.encode("utf-8")
        self.send_response(code)
        self.send_header("Content-Type", ctype + "; charset=utf-8")
        self.send_header("Cache-Control", "no-store")
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)

    def do_GET(self):
        u = urlparse(self.path)
        q = {k: v[0] for k, v in parse_qs(u.query).items()}
        if u.path == "/": self.send(200, (ROOT / "pipeline" / "workbench.html").read_text(encoding="utf-8"), "text/html")
        elif u.path == "/api/rows": self.send(200, json.dumps({"statuses": progress.STATUSES, "rows": rows()}))
        elif u.path == "/api/fn": self.send(200, json.dumps(panes(q.get("view", ""), q.get("id", ""))))
        else: self.send(404, "{}")

    def do_POST(self):
        if urlparse(self.path).path != "/api/status": return self.send(404, "{}")
        try:
            d = json.loads(self.rfile.read(int(self.headers.get("Content-Length", 0))))
            ok = set_status(d["view"], d["id"], d["status"], d.get("note", ""))
        except (SystemExit, KeyError, ValueError) as e:
            return self.send(400, json.dumps({"ok": False, "error": str(e)}))
        self.send(200 if ok else 400, json.dumps({"ok": ok}))

    def log_message(self, fmt, *args):
        pass


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", type=int, default=8090)
    port = ap.parse_args().port
    with http.server.ThreadingHTTPServer(("127.0.0.1", port), Handler) as srv:
        print("workbench on http://127.0.0.1:%d/" % port)
        srv.serve_forever()


if __name__ == "__main__":
    main()
