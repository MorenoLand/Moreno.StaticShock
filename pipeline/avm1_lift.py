#!/usr/bin/env python3
"""Lift the AVM1 scripts of a SWF to C: one function per script block, keyed by a hash of the block's bytes, linked into runtime/flash/avm1.c with -DFL_LIFTED_C."""
import argparse
import lzma
import re
import struct
import sys
import zlib
from pathlib import Path
ROOT = Path(__file__).resolve().parent.parent
FNV_OFF, FNV_PRIME, MASK = 0xcbf29ce484222325, 0x100000001b3, (1 << 64) - 1


def fnv(b):
    h = FNV_OFF
    for c in b:
        h = ((h ^ c) * FNV_PRIME) & MASK
    return h


def load(path):
    d = Path(path).read_bytes()
    sig = d[:3]
    if sig == b"FWS":
        return d
    if sig == b"CWS":
        return d[:8] + zlib.decompress(d[8:])
    if sig == b"ZWS":
        return d[:8] + lzma.decompress(d[12:17] + struct.pack("<Q", struct.unpack("<I", d[4:8])[0] - 8) + d[17:], format=lzma.FORMAT_ALONE)
    sys.exit("not a SWF: %s" % path)


def u16(b, i):
    return b[i] | b[i + 1] << 8


def u32(b, i):
    return u16(b, i) | u16(b, i + 2) << 16


def s16(b, i):
    v = u16(b, i)
    return v - 65536 if v & 0x8000 else v


class Bits:
    def __init__(self, b, pos):
        self.b, self.pos, self.bit = b, pos, 0

    def ub(self, n):
        v = 0
        for _ in range(n):
            v = v << 1 | (self.b[self.pos] >> (7 - self.bit) & 1)
            self.bit += 1
            if self.bit == 8:
                self.bit, self.pos = 0, self.pos + 1
        return v

    def align(self):
        if self.bit:
            self.bit, self.pos = 0, self.pos + 1


def skip_matrix(b, pos):
    r = Bits(b, pos)
    if r.ub(1):
        n = r.ub(5)
        r.ub(n), r.ub(n)
    if r.ub(1):
        n = r.ub(5)
        r.ub(n), r.ub(n)
    n = r.ub(5)
    r.ub(n), r.ub(n)
    r.align()
    return r.pos


def skip_cxform(b, pos):
    r = Bits(b, pos)
    add, mult, n = r.ub(1), r.ub(1), r.ub(4)
    for _ in range((4 if add else 0) + (4 if mult else 0)):
        r.ub(n)
    r.align()
    return r.pos


def skip_filters(b, pos):
    n = b[pos]
    pos += 1
    for _ in range(n):
        fid = b[pos]
        pos += 1
        if fid in (0, 2, 3):
            pos += {0: 23, 2: 15, 3: 27}[fid]
        elif fid in (4, 7):
            pos += 1 + 5 * b[pos] + 19
        elif fid == 1:
            pos += 9
        elif fid == 5:
            pos += 2 + 8 + 4 * b[pos] * b[pos + 1] + 5
        elif fid == 6:
            pos += 80
    return pos


def cstr(b, pos):
    return b.index(0, pos) + 1


def tags(b, pos, end):
    while pos + 2 <= end:
        hdr = u16(b, pos)
        code, ln = hdr >> 6, hdr & 63
        pos += 2
        if ln == 63:
            ln = u32(b, pos)
            pos += 4
        yield code, pos, min(pos + ln, end)
        pos += ln
        if code == 0:
            break


def script_starts(b, version):
    out = []

    def walk(pos, end):
        for code, p, e in tags(b, pos, end):
            if code == 12:
                out.append((p, e))
            elif code == 59:
                out.append((p + 2, e))
            elif code == 39:
                walk(p + 4, e)
            elif code == 34:
                off = u16(b, p + 3)
                q = p + 3 + off if off else e
                while off and q + 4 <= e:
                    nxt = u16(b, q)
                    stop = q + nxt if nxt else e
                    if stop > e or stop <= q + 4:
                        stop = e
                    out.append((q + 4, stop))
                    if not nxt:
                        break
                    q += nxt
            elif code in (26, 70):
                f = b[p]
                q = p + 1
                flags = 0
                if code == 70:
                    flags = b[q]
                    q += 1
                q += 2
                has_char = f >> 1 & 1
                if has_char:
                    q += 2
                if flags & 8 or (flags & 16 and has_char):
                    q = cstr(b, q)
                if f >> 2 & 1:
                    q = skip_matrix(b, q)
                if f >> 3 & 1:
                    q = skip_cxform(b, q)
                if f >> 4 & 1:
                    q += 2
                if f >> 5 & 1:
                    q = cstr(b, q)
                if f >> 6 & 1:
                    q += 2
                if flags & 1:
                    q = skip_filters(b, q)
                if flags & 2:
                    q += 1
                if flags & 4:
                    q += 1
                if flags & 32:
                    q += 1
                if flags & 64:
                    q += 4
                if f >> 7 & 1:
                    q += 2
                    q += 4 if version >= 6 else 2
                    while q < e:
                        fl = u32(b, q) if version >= 6 else u16(b, q)
                        q += 4 if version >= 6 else 2
                        if not fl or q >= e:
                            break
                        size = u32(b, q)
                        q += 4
                        if fl & (1 << 17):
                            q += 1
                            size = size - 1 if size else 0
                        size = min(size, e - q)
                        out.append((q, q + size))
                        q += size

    walk(8 + (5 + 4 * (b[8] >> 3) + 7) // 8 + 4, len(b))
    return out


def block_end(b, start, bound):
    ip = start
    while ip < bound:
        op = b[ip]
        ip += 1
        if not op:
            return ip
        if op & 0x80:
            if ip + 2 > bound:
                return bound
            ip += 2 + u16(b, ip)
            if ip > bound:
                return bound
    return min(ip, bound)


def structure(b, ip, op, ilen, bound):
    base, d = ip + ilen, ip + 3
    if op in (0x9B, 0x8E) and ilen >= 3:
        i = cstr(b, d)
        np = u16(b, i)
        i += 2 + (3 if op == 0x8E else 0)
        for _ in range(np):
            i += 1 if op == 0x8E else 0
            i = cstr(b, i)
        body = u16(b, i)
        return base + body, ([(base, base + body)] if i + 2 <= base and base + body <= bound else [])
    if op == 0x8F and ilen >= 10:
        ts, cs, fs = u16(b, d + 1), u16(b, d + 3), u16(b, d + 5)
        ok = base + ts + cs + fs <= bound
        return base + ts + cs + fs, ([(o, o + s) for o, s in ((base, ts), (base + ts, cs), (base + ts + cs, fs)) if s] if ok else [])
    if op == 0x94 and ilen >= 5:
        sz = u16(b, d)
        return base + sz, ([(base, base + sz)] if sz and base + sz <= bound else [])
    return base, []


def cstr_lit(raw):
    return '"' + "".join(chr(c) if 32 <= c < 127 and chr(c) not in '\\"?' else "\\%03o" % c for c in raw) + '"'


def native_push(b, d, dl):
    out, i = [], 0
    while i < dl:
        t = b[d + i]
        i += 1
        if t == 0:
            e = i
            while e < dl and b[d + e]:
                e += 1
            if e >= dl:
                return None
            out.append("st_push(&st, av_str(%s));" % cstr_lit(b[d + i:d + e]))
            i = e + 1
        elif t == 1:
            if i + 4 > dl:
                return None
            f = struct.unpack("<f", b[d + i:d + i + 4])[0]
            if f != f or f in (float("inf"), float("-inf")):
                return None
            out.append("st_push(&st, av_num((double)%s));" % float(f).hex())
            i += 4
        elif t == 2:
            out.append("{ AvVal v_ = av_undef(); v_.t = AV_NULL; st_push(&st, v_); }")
        elif t == 3:
            out.append("st_push(&st, av_undef());")
        elif t == 4:
            if i + 1 > dl:
                return None
            out.append("st_push(&st, av_copy(regs[%d]));" % b[d + i])
            i += 1
        elif t == 5:
            if i + 1 > dl:
                return None
            out.append("st_push(&st, av_bool(%d));" % b[d + i])
            i += 1
        elif t == 6:
            if i + 8 > dl:
                return None
            bits = (struct.unpack("<I", b[d + i:d + i + 4])[0] << 32) | struct.unpack("<I", b[d + i + 4:d + i + 8])[0]
            v = struct.unpack("<d", struct.pack("<Q", bits))[0]
            if v != v or v in (float("inf"), float("-inf")):
                return None
            out.append("st_push(&st, av_num(%s));" % v.hex())
            i += 8
        elif t == 7:
            if i + 4 > dl:
                return None
            out.append("st_push(&st, av_num((double)%d));" % struct.unpack("<i", b[d + i:d + i + 4])[0])
            i += 4
        elif t == 8:
            if i + 1 > dl:
                return None
            out.append('st_push(&st, av_str(%d < npool ? pool[%d] : ""));' % (b[d + i], b[d + i]))
            i += 1
        elif t == 9:
            if i + 2 > dl:
                return None
            k = u16(b, d + i)
            out.append('st_push(&st, av_str(%d < npool ? pool[%d] : ""));' % (k, k))
            i += 2
        else:
            return None
    return " ".join(out) if out else None


def native_op(b, ip, op, ilen):
    d, dl = ip + 3, ilen - 3
    if op == 0x96:
        return native_push(b, d, dl)
    if op == 0x17 and ilen == 1:
        return "{ AvVal a_ = st_pop(&st); av_drop(&a_); }"
    if op == 0x4C and ilen == 1:
        return "{ AvVal a_ = st.n ? st.v[st.n - 1] : av_undef(); st_push(&st, av_copy(a_)); }"
    if op == 0x4D and ilen == 1:
        return "if (st.n >= 2) { AvVal t_ = st.v[st.n - 1]; st.v[st.n - 1] = st.v[st.n - 2]; st.v[st.n - 2] = t_; }"
    if op == 0x87 and dl >= 1:
        return "av_drop(&regs[%d]); regs[%d] = st.n ? av_copy(st.v[st.n - 1]) : av_undef();" % (b[d], b[d])
    return None


def decode(b, start, bound):
    ins, ip = [], start
    while ip < bound:
        op = b[ip]
        ilen = 1
        if op & 0x80:
            if ip + 3 > bound:
                ins.append((ip, op, 0, bound - ip))
                break
            ilen = 3 + u16(b, ip + 1)
        ins.append((ip, op, ilen, 0))
        ip = structure(b, ip, op, ilen, bound)[0]
        if not op:
            break
    return ins


class Lifter:
    def __init__(self, b):
        self.b, self.blocks, self.funcs, self.pending = b, {}, [], []

    def lift(self, start, bound):
        end = block_end(self.b, start, bound)
        key = (fnv(self.b[start:end]), end - start)
        if key in self.blocks:
            return
        self.blocks[key] = None
        ins = decode(self.b, start, bound)
        offs = {i[0] for i in ins}
        lines = []
        targets = {ip + ilen + s16(self.b, ip + 3) for ip, op, ilen, trunc in ins if op in (0x99, 0x9D) and ilen >= 5 and not trunc}
        for ip, op, ilen, trunc in ins:
            rel = ip - start
            pre = "L%d:" % rel if ip in targets else ""
            lab = pre + "AV_STEP();"
            if trunc:
                lines.append("%s AV_AT(%d); return;" % (lab, ip - start))
                continue
            base = ip + ilen
            d = ip + 3
            if not op:
                lines.append("%s return;" % lab)
            elif op in (0x99, 0x9D) and ilen >= 5:
                tgt = base + s16(self.b, d)
                if tgt not in offs and 0 <= tgt < len(self.b):
                    self.pending.append(tgt)
                go = "goto L%d;" % (tgt - start) if tgt in offs else "{ AV_AT(%d); return; }" % (tgt - start)
                if op == 0x99:
                    lines.append("%s %s" % (lab, go))
                else:
                    lines.append("%s { AvVal a_ = st_pop(&st); int c_ = av_tobool(p, a_); av_drop(&a_); if (c_) %s }" % (lab, go))
            else:
                succ, bodies = structure(self.b, ip, op, ilen, bound)
                for off, end2 in bodies:
                    self.lift(off, end2)
                nat = native_op(self.b, ip, op, ilen) if succ == base and len(ins) <= 2000 else None
                lines.append(pre + "AV_STEP(); " + nat if nat else ("R", rel, succ - start, pre))
        last = ins[-1] if ins else None
        if not last or last[1]:
            lines.append("AV_AT(%d); return;" % (end - start))
        merged = []
        for l in lines:
            if isinstance(l, tuple):
                if merged and isinstance(merged[-1], tuple) and not l[3] and merged[-1][2] == l[1]:
                    merged[-1] = ("R", merged[-1][1], l[2], merged[-1][3])
                    continue
            merged.append(l)
        lines = ["%sAV_R(%d, %d)" % (l[3], l[1], l[2]) if isinstance(l, tuple) else l for l in merged]
        self.blocks[key] = lines
        self.funcs.append(key)


SHRINK = [(re.compile(p), r) for p, r in (
    (r'st_push\(&st, av_str\((\d+) < npool \? pool\[\d+\] : ""\)\);', r"lf_pool(F, \1);"),
    (r'st_push\(&st, av_str\(("(?:\\.|[^"\\])*")\)\);', r"lf_str(F, \1);"),
    (r"st_push\(&st, av_num\(((?:\(double\))?-?(?:\d+|0x[0-9a-f.]+p[+-]\d+))\)\);", r"lf_num(F, \1);"),
    (r"st_push\(&st, av_copy\(regs\[(\d+)\]\)\);", r"lf_reg(F, \1);"),
    (r"\{ AvVal a_ = st_pop\(&st\); int c_ = av_tobool\(p, a_\); av_drop\(&a_\); if \(c_\) (.*) \}$", r"if (lf_cond(F)) \1"),
    (r"\{ AvVal a_ = st_pop\(&st\); av_drop\(&a_\); \}", r"lf_drop(F);"))]


def shrink(line):
    for p, r in SHRINK:
        line = p.sub(r, line)
    return line


def emit(lf, out):
    keys = sorted(lf.blocks)
    names = {k: "lifted_%016x_%d" % k for k in keys}
    with open(out, "w", encoding="utf-8", newline="\n") as f:
        f.write("/* generated by pipeline/avm1_lift.py */\n")
        for k in keys:
            f.write("AV_LIFTFN %s(AvFrame *F, const unsigned char *code, int len, int depth) {\n\tFlPlayer *p = F->p;\n" % names[k])
            for l in lf.blocks[k]:
                f.write("\t%s\n" % shrink(l))
            f.write("}\n")
        f.write("static const AvLiftEnt av_lift_tab[] = {\n")
        for k in keys:
            f.write("\t{0x%016xULL, %d, %s},\n" % (k[0], k[1], names[k]))
        f.write("\t{0, 0, 0}\n};\nstatic const int av_lift_n = %d;\n" % len(keys))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("swf")
    ap.add_argument("--out", required=True)
    ap.add_argument("--embed")
    a = ap.parse_args()
    if a.embed:
        raw = Path(a.swf).read_bytes()
        with open(a.embed, "w", encoding="utf-8", newline="\n") as f:
            f.write("static const unsigned char fl_embed_swf[] = {\n")
            for i in range(0, len(raw), 32):
                f.write(",".join(str(c) for c in raw[i:i + 32]) + ",\n")
            f.write("};\n")
    b = load(a.swf)
    lf = Lifter(b)
    top = script_starts(b, b[3])
    for start, bound in top:
        lf.lift(start, bound)
    while lf.pending:
        lf.lift(lf.pending.pop(), len(b))
    emit(lf, a.out)
    print("avm1: %d top-level scripts, %d lifted blocks" % (len(top), len(lf.blocks)))


if __name__ == "__main__":
    main()
