#!/usr/bin/env python3
"""Assemble AS3 test movies with known trace output and check the headless Flash player against them."""
import struct
import subprocess
import sys
import tempfile
from pathlib import Path
ROOT = Path(__file__).resolve().parent.parent
OPS = {"getlocal0": 0xD0, "pushscope": 0x30, "returnvoid": 0x47, "returnvalue": 0x48, "pop": 0x29, "dup": 0x2A, "swap": 0x2B, "add": 0xA0, "subtract": 0xA1, "multiply": 0xA2, "divide": 0xA3, "modulo": 0xA4, "throw": 0x03, "popscope": 0x1D, "pushtrue": 0x26, "pushfalse": 0x27, "pushnull": 0x20, "pushundefined": 0x21, "not": 0x96, "negate": 0x90, "increment": 0x91, "decrement": 0x93, "equals": 0xAB, "strictequals": 0xAC, "lessthan": 0xAD, "convert_s": 0x70, "typeof": 0x95, "getlocal1": 0xD1, "getlocal2": 0xD2, "setlocal1": 0xD5, "setlocal2": 0xD6, "bitand": 0xA8, "bitor": 0xA9, "lshift": 0xA5, "urshift": 0xA7, "increment_i": 0xC0, "add_i": 0xC5}
BRANCH = {"jump": 0x10, "iftrue": 0x11, "iffalse": 0x12, "ifeq": 0x13, "ifne": 0x14, "iflt": 0x15, "ifnlt": 0x0C, "ifge": 0x18}


def u30(v):
    out = bytearray()
    while True:
        b = v & 0x7F
        v >>= 7
        out.append(b | (0x80 if v else 0))
        if not v: return bytes(out)


def asm(items):
    pos, labels, size = 0, {}, []
    for it in items:
        if it[0] == "label": labels[it[1]] = pos; size.append(0); continue
        n = 4 if it[0] in BRANCH else len(enc(it))
        size.append(n)
        pos += n
    out, pos = bytearray(), 0
    for it, n in zip(items, size):
        if it[0] == "label": continue
        if it[0] in BRANCH:
            off = labels[it[1]] - (pos + 4)
            out += bytes([BRANCH[it[0]]]) + struct.pack("<i", off)[:3]
        else: out += enc(it)
        pos += n
    return bytes(out), labels


def enc(it):
    op = it[0]
    if op in OPS: return bytes([OPS[op]])
    if op == "pushbyte": return bytes([0x24, it[1] & 255])
    if op == "pushstring": return bytes([0x2C]) + u30(it[1])
    if op in ("findpropstrict", "getlex", "getproperty", "setproperty", "initproperty", "findproperty"): return bytes([{"findpropstrict": 0x5D, "findproperty": 0x5E, "getlex": 0x60, "setproperty": 0x61, "getproperty": 0x66, "initproperty": 0x68}[op]]) + u30(it[1])
    if op in ("callpropvoid", "callproperty", "constructprop"): return bytes([{"callpropvoid": 0x4F, "callproperty": 0x46, "constructprop": 0x4A}[op]]) + u30(it[1]) + u30(it[2])
    if op == "constructsuper": return bytes([0x49]) + u30(it[1])
    if op == "getscopeobject": return bytes([0x65]) + u30(it[1])
    if op == "newclass": return bytes([0x58]) + u30(it[1])
    if op in ("getlocal", "setlocal", "inclocal", "declocal"): return bytes([{"getlocal": 0x62, "setlocal": 0x63, "inclocal": 0x92, "declocal": 0x94}[op]]) + u30(it[1])
    raise KeyError(op)


class Abc:
    def __init__(self):
        self.strs, self.multis, self.methods, self.bodies = [], [], [], []

    def s(self, text):
        if text not in self.strs: self.strs.append(text)
        return self.strs.index(text) + 1

    def q(self, name):
        key = (0x07, self.s(name))
        if key not in self.multis: self.multis.append(key)
        return self.multis.index(key) + 1

    def method(self, items, nparams=0, nlocal=None, exc=()):
        code, labels = asm(items)
        self.methods.append(nparams)
        self.bodies.append((len(self.methods) - 1, 8, nlocal or nparams + 2, 0, 3, code, [(labels[a], labels[b], labels[c], t) for a, b, c, t in exc]))
        return len(self.methods) - 1

    def build(self, script_init, classes):
        out = struct.pack("<HH", 16, 46) + u30(1) + u30(1) + u30(1)
        out += u30(len(self.strs) + 1) + b"".join(u30(len(t)) + t.encode() for t in self.strs)
        out += u30(2) + bytes([0x16]) + u30(0) + u30(1)
        out += u30(len(self.multis) + 1) + b"".join(bytes([k]) + u30(1) + u30(n) for k, n in self.multis)
        out += u30(len(self.methods)) + b"".join(u30(n) + u30(0) + b"".join(u30(0) for _ in range(n)) + u30(0) + bytes([0]) for n in self.methods)
        out += u30(0) + u30(len(classes))
        for c in classes:
            out += u30(c["name"]) + u30(c["super"]) + bytes([0]) + u30(0) + u30(c["iinit"]) + u30(len(c.get("traits", [])))
            for name, kind, a, b in c.get("traits", []): out += u30(name) + bytes([kind]) + (u30(a) + u30(0) + u30(0) if kind == 0 else u30(a) + u30(b))
        for c in classes: out += u30(c["cinit"]) + u30(0)
        out += u30(1) + u30(script_init) + u30(0)
        out += u30(len(self.bodies))
        for m, ms, nl, isd, msd, code, exc in self.bodies:
            out += u30(m) + u30(ms) + u30(nl) + u30(isd) + u30(msd) + u30(len(code)) + code + u30(len(exc))
            for f, t, tg, ty in exc: out += u30(f) + u30(t) + u30(tg) + u30(ty) + u30(0)
            out += u30(0)
        return out


def tag(code, body):
    return struct.pack("<HI", code << 6 | 0x3F, len(body)) + body if len(body) >= 63 else struct.pack("<H", code << 6 | len(body)) + body


def swf(abc, doc_class):
    rect = "01111" + "".join(format(v, "015b") for v in (0, 11000, 0, 8000))
    rect = bytes(int((rect + "0" * 8)[i:i + 8], 2) for i in range(0, len(rect), 8))
    body = rect + struct.pack("<HH", 24 << 8, 1)
    body += tag(69, struct.pack("<I", 8)) + tag(82, struct.pack("<I", 0) + b"\0" + abc) + tag(76, struct.pack("<HH", 1, 0) + doc_class.encode() + b"\0") + tag(1, b"") + tag(0, b"")
    return b"FWS" + bytes([9]) + struct.pack("<I", len(body) + 8) + body


def program(build_main):
    a = Abc()
    main, obj = a.q("Main"), a.q("Object")
    trace = a.q("trace")
    iinit_body, traits = build_main(a, trace)
    iinit = a.method([("getlocal0",), ("pushscope",), ("getlocal0",), ("constructsuper", 0)] + iinit_body[0] + [("returnvoid",)], nlocal=iinit_body[1], exc=iinit_body[2])
    cinit = a.method([("returnvoid",)])
    init = a.method([("getlocal0",), ("pushscope",), ("getscopeobject", 0), ("getlex", obj), ("pushscope",), ("getlex", obj), ("newclass", 0), ("popscope",), ("initproperty", main), ("returnvoid",)])
    return swf(a.build(init, [{"name": main, "super": obj, "iinit": iinit, "cinit": cinit, "traits": traits}]), "Main")


def say(a, trace, text): return [("findpropstrict", trace), ("pushstring", a.s(text)), ("callpropvoid", trace, 1)]


def case_empty(a, trace): return ([], 3, []), []


def case_hello(a, trace): return (say(a, trace, "hello"), 3, []), []


def case_arith(a, trace):
    t = lambda body: [("findpropstrict", trace)] + body + [("callpropvoid", trace, 1)]
    body = t([("pushbyte", 2), ("pushbyte", 3), ("pushbyte", 4), ("multiply",), ("add",)]) + t([("pushbyte", 3), ("pushbyte", 2), ("divide",)]) + t([("pushstring", a.s("a")), ("pushstring", a.s("b")), ("add",)]) + t([("pushbyte", 7), ("pushbyte", 2), ("modulo",)]) + t([("pushbyte", 1), ("pushbyte", 4), ("lshift",)]) + t([("pushbyte", 5), ("typeof",)]) + t([("pushbyte", 1), ("pushbyte", 1), ("equals",)]) + t([("pushbyte", 1), ("pushstring", a.s("1")), ("strictequals",)])
    return (body, 3, []), []


def case_loop(a, trace):
    body = [("pushbyte", 0), ("setlocal1",), ("pushbyte", 0), ("setlocal2",), ("label", "top"), ("getlocal1",), ("pushbyte", 5), ("ifnlt", "end"), ("getlocal2",), ("getlocal1",), ("add",), ("setlocal2",), ("getlocal1",), ("increment",), ("setlocal1",), ("jump", "top"), ("label", "end"), ("findpropstrict", trace), ("getlocal2",), ("callpropvoid", trace, 1)]
    return (body, 4, []), []


def case_method(a, trace):
    greet, x = a.q("greet"), a.q("x")
    m = a.method([("getlocal0",), ("pushscope",)] + say(a, trace, "from method") + [("getlocal0",), ("getproperty", x), ("convert_s",), ("pushstring", a.s("!")), ("add",), ("returnvalue",)])
    body = [("getlocal0",), ("pushbyte", 7), ("setproperty", x), ("getlocal0",), ("callproperty", greet, 0), ("setlocal1",), ("findpropstrict", trace), ("getlocal1",), ("callpropvoid", trace, 1)]
    return (body, 4, []), [(greet, 1, 0, m), (x, 0, 1, 0)]


def case_catch(a, trace):
    body = [("label", "from"), ("pushstring", a.s("boom")), ("throw",), ("label", "to"), ("label", "catch"), ("setlocal1",), ("findpropstrict", trace), ("pushstring", a.s("caught")), ("getlocal1",), ("callpropvoid", trace, 2)]
    return (body, 4, [("from", "to", "catch", 0)]), []


CASES = [("empty_class", case_empty, "", "--abc", "class Main: 0 instance traits, 0 static traits\n"), ("hello", case_hello, "", "", "hello\n"), ("arith", case_arith, "", "", "14\n1.5\nab\n1\n16\nnumber\ntrue\nfalse\n"), ("loop", case_loop, "", "", "10\n"), ("method", case_method, "", "", "from method\n7!\n"), ("catch", case_catch, "", "", "caught boom\n")]


def run(build, flag):
    with tempfile.TemporaryDirectory(dir=ROOT / "build") as d:
        path = Path(d) / "case.swf"
        path.write_bytes(program(build))
        r = subprocess.run([sys.executable, str(ROOT / "static_shock.py"), "flash", str(path), "1"] + ([flag] if flag else []), capture_output=True, text=True, cwd=str(ROOT))
    return "\n".join(l for l in r.stdout.splitlines() if not l.startswith("+") and not l.startswith("frames=")) + "\n", r.stderr


def main():
    (ROOT / "build").mkdir(exist_ok=True)
    bad = 0
    for name, build, _, flag, want in CASES:
        got, err = run(build, flag)
        ok = want in got if flag else got == want
        print("%-14s %s" % (name, "pass" if ok else "FAIL"))
        if not ok:
            bad += 1
            print("  want %r\n  got  %r\n  %s" % (want, got, err[-300:]))
    sys.exit(1 if bad else 0)


if __name__ == "__main__":
    main()
