#!/usr/bin/env python3
"""Assemble AS3 test movies with known trace output and check the headless Flash player against them."""
import struct
import subprocess
import sys
import tempfile
from pathlib import Path
ROOT = Path(__file__).resolve().parent.parent


def u30(v):
    out = bytearray()
    while True:
        b = v & 0x7F
        v >>= 7
        out.append(b | (0x80 if v else 0))
        if not v: return bytes(out)


class Abc:
    def __init__(self):
        self.strs, self.multis, self.methods, self.bodies, self.classes = [], [], [], [], []

    def s(self, text):
        if text not in self.strs: self.strs.append(text)
        return self.strs.index(text) + 1

    def qname(self, name):
        key = (0x07, self.s(name))
        if key not in self.multis: self.multis.append(key)
        return self.multis.index(key) + 1

    def method(self, code, nparams=0, max_stack=4, nlocal=1, scope=1):
        self.methods.append(nparams)
        self.bodies.append((len(self.methods) - 1, max_stack, nlocal, 0, scope, code))
        return len(self.methods) - 1

    def build(self, script_init, classes):
        out = struct.pack("<HH", 16, 46) + u30(1) + u30(1) + u30(1)
        out += u30(len(self.strs) + 1) + b"".join(u30(len(t)) + t.encode() for t in self.strs)
        out += u30(2) + bytes([0x16]) + u30(0)
        out += u30(1)
        out += u30(len(self.multis) + 1) + b"".join(bytes([k]) + u30(1) + u30(n) for k, n in self.multis)
        out += u30(len(self.methods)) + b"".join(u30(n) + u30(0) + b"".join(u30(0) for _ in range(n)) + u30(0) + bytes([0]) for n in self.methods)
        out += u30(0) + u30(len(classes))
        for name, super_name, iinit, _ in classes: out += u30(name) + u30(super_name) + bytes([0]) + u30(0) + u30(iinit) + u30(0)
        for _, _, _, cinit in classes: out += u30(cinit) + u30(0)
        out += u30(1) + u30(script_init) + u30(0)
        out += u30(len(self.bodies))
        for m, ms, nl, isd, msd, code in self.bodies: out += u30(m) + u30(ms) + u30(nl) + u30(isd) + u30(msd) + u30(len(code)) + code + u30(0) + u30(0)
        return out


def tag(code, body):
    return struct.pack("<H", code << 6 | 0x3F) + struct.pack("<I", len(body)) + body if len(body) >= 63 else struct.pack("<H", code << 6 | len(body)) + body


def swf(abc, doc_class):
    rect = "01111" + "".join(format(v, "015b") for v in (0, 11000, 0, 8000))
    rect = bytes(int((rect + "0" * 8)[i:i + 8], 2) for i in range(0, len(rect), 8))
    body = rect + struct.pack("<HH", 24 << 8, 1)
    body += tag(69, struct.pack("<I", 8)) + tag(82, struct.pack("<I", 0) + b"\0" + abc) + tag(76, struct.pack("<H", 1) + struct.pack("<H", 0) + doc_class.encode() + b"\0") + tag(1, b"") + tag(0, b"")
    return b"FWS" + bytes([9]) + struct.pack("<I", len(body) + 8) + body


def empty_class_swf():
    a = Abc()
    main, obj = a.qname("Main"), a.qname("Object")
    iinit = a.method(bytes([0xD0, 0x30, 0xD0, 0x49, 0x00, 0x47]))
    cinit = a.method(bytes([0x47]))
    init = a.method(bytes([0xD0, 0x30, 0x47]))
    return swf(a.build(init, [(main, obj, iinit, cinit)]), "Main"), "class Main: 0 instance traits, 0 static traits"


def run(case):
    data, expect = case
    with tempfile.TemporaryDirectory(dir=ROOT / "build") as d:
        path = Path(d) / "case.swf"
        path.write_bytes(data)
        r = subprocess.run([sys.executable, str(ROOT / "static_shock.py"), "flash", str(path), "1"], capture_output=True, text=True, cwd=str(ROOT))
    return expect in r.stdout, r.stdout + r.stderr


def main():
    (ROOT / "build").mkdir(exist_ok=True)
    bad = 0
    for name, case in (("empty_class", empty_class_swf()),):
        ok, out = run(case)
        print("%-24s %s" % (name, "pass" if ok else "FAIL"))
        if not ok:
            bad += 1
            print(out)
    sys.exit(1 if bad else 0)


if __name__ == "__main__":
    main()
