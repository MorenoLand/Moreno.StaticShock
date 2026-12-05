#!/usr/bin/env python3
"""Instruction conformance: lifted C against Unicorn, with no original binary needed.

Every case in lift_cases.py is a short x86-32 snippet. It is assembled with the MinGW assembler,
lifted by pipeline/lift.py, compiled with runtime/rt.c and the flags build.py uses, and run on random
inputs. The same bytes run in Unicorn from the same state. Registers, the flags the instruction
defines, DF, the x87 stack depth, the XMM registers and a scratch buffer must match.

A few x87 helpers are compared with the processor itself (hw_fpu.c).

usage: lift_conformance.py [--iterations N] [--filter TEXT] [--seed N] [--verbose]

needs: capstone, unicorn and a 32-bit MinGW (project.toml build.mingw32, SS_MINGW32 or SS_CC).
exit:  0 every case matches, 1 a mismatch, crash or unsupported instruction, 2 a missing tool.
"""
import argparse
import os
import random
import shutil
import struct
import subprocess
import sys
from collections import defaultdict
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT))
sys.path.insert(0, str(ROOT / "pipeline"))
sys.path.insert(0, str(ROOT / "tests"))

try:
    from unicorn import Uc, UcError, UC_ARCH_X86, UC_MODE_32
    from unicorn import x86_const as ux
    from lift import Lifter
except ImportError as error:
    print("lift conformance needs capstone and unicorn: %s" % error, file=sys.stderr)
    sys.exit(2)

import build as native
import cfg
from lift_cases import CASES

OUT = ROOT / "build" / "conformance"
CODE = 0x00401000
SLOT = 0x400
SCRATCH = 0x20000000
DATA_SIZE = 512
STACK = 0x20100000
STACK_SIZE = 0x10000
ESP0 = STACK + 0x8000
SENTINEL = 0xDEAD0000
REGS = ("eax", "ecx", "edx", "ebx", "ebp", "esi", "edi")
FLAG_BITS = {"C": 0, "P": 2, "A": 4, "Z": 6, "S": 7, "O": 11}
REC_IN = struct.Struct("<I7II128s%ds" % DATA_SIZE)
REC_OUT = struct.Struct("<II8III128s%ds" % DATA_SIZE)


class Snippets:
    """The part of pe_image.Image the lifter reads, over the assembled snippets."""

    def __init__(self, code):
        self.code = code
        self.base = CODE - 0x1000
        self.image_size = 0x1000 + len(code)

    def read(self, va, n):
        off = va - CODE
        return self.code[off:off + n] if 0 <= off < len(self.code) else b""

    def u32(self, va):
        b = self.read(va, 4)
        return struct.unpack("<I", b)[0] if len(b) == 4 else None


def toolchain():
    explicit = os.environ.get("SS_CC")
    if explicit:
        cc = Path(shutil.which(explicit) or explicit)
    else:
        root = os.environ.get("SS_MINGW32") or cfg.BUILD_CFG.get("mingw32") or ""
        cc = Path(root) / "bin" / "i686-w64-mingw32-gcc.exe"
        if not cc.is_file():
            cc = Path(shutil.which("i686-w64-mingw32-gcc") or "")
    if not cc.is_file():
        print("lift conformance needs a 32-bit MinGW gcc (build.mingw32, SS_MINGW32 or SS_CC)", file=sys.stderr)
        sys.exit(2)
    os.environ["PATH"] = str(cc.parent) + os.pathsep + os.environ.get("PATH", "")
    objcopy = cc.parent / "objcopy.exe"
    return cc, str(objcopy) if objcopy.is_file() else (shutil.which("i686-w64-mingw32-objcopy") or "objcopy")


def assemble(cc, objcopy, cases):
    lines = [".intel_syntax noprefix", ".text"]
    for k, case in enumerate(cases):
        lines.append(".org 0x%x, 0xcc" % (k * SLOT))
        lines += [part.strip() for part in case.asm.split(";") if part.strip()]
        if not case.asm.rstrip().rstrip(";").endswith("ret"):
            lines.append("ret")
    lines.append(".org 0x%x, 0xcc" % (len(cases) * SLOT))
    src, obj, raw = OUT / "snippets.s", OUT / "snippets.o", OUT / "snippets.bin"
    src.write_text("\n".join(lines) + "\n", encoding="ascii")
    subprocess.run([str(cc), "-c", str(src), "-o", str(obj)], check=True)
    subprocess.run([objcopy, "-O", "binary", "-j", ".text", str(obj), str(raw)], check=True)
    return raw.read_bytes()[:len(cases) * SLOT]


def lift_all(code, cases):
    starts = [CODE + k * SLOT for k in range(len(cases))]
    lf = Lifter(Snippets(code), starts, code_lo=CODE, code_hi=CODE + len(code))
    texts, errors = {}, {}
    for k, ea in enumerate(starts):
        first = len(lf.unsup)
        try:
            texts[ea] = lf.lift(ea)
        except Exception as error:                       # a lifter crash is a finding, not a harness failure
            errors[k] = "lifter raised %s: %s" % (type(error).__name__, error)
            texts[ea] = 'void f_%08x(void) { UNSUP(0x%08x, "lifter crashed"); }' % (ea, ea)
            continue
        if len(lf.unsup) > first:
            errors[k] = "unsupported: " + "; ".join(sorted({t for _, t in lf.unsup[first:]}))
    pending = sorted(c for c in lf.calls if c not in texts)
    while pending:
        for ea in pending:
            texts[ea] = lf.lift(ea)
        pending = sorted(c for c in lf.calls if c not in texts)
    return starts, texts, errors


HARNESS = r"""
#include <setjmp.h>
#include <fcntl.h>
#include <io.h>
#include <windows.h>

extern jmp_buf rt_unsup_jmp;
extern int rt_unsup_armed;
const FnEnt fn_table[] = {{0, 0}};
const unsigned fn_count = 0;
const LandEnt land_table[] = {{0, 0}};
const unsigned land_count = 0;
u32 rt_tls_start, rt_tls_end, rt_tls_zero, rt_tls_index_addr;

#pragma pack(push, 1)
typedef struct { u32 idx, reg[7], flags; u8 xmm[128], data[DATA_SIZE]; } In;
typedef struct { u32 idx, status, reg[8], flags, ftop; u8 xmm[128], data[DATA_SIZE]; } Out;
#pragma pack(pop)

static u32 current;
static LONG WINAPI on_crash(EXCEPTION_POINTERS *e)
{
    fprintf(stderr, "CRASH %u %08lx\n", current, (unsigned long)e->ExceptionRecord->ExceptionCode);
    fflush(stdout);
    ExitProcess(4);
    return EXCEPTION_EXECUTE_HANDLER;
}

int main(void)
{
    static In in;
    static Out out;
    _setmode(0, _O_BINARY);
    _setmode(1, _O_BINARY);
    if (!VirtualAlloc((void *)SCRATCH, 0x1000, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE) ||
        !VirtualAlloc((void *)STACK, STACK_SIZE, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE)) return 3;
    SetUnhandledExceptionFilter(on_crash);
    while (fread(&in, sizeof in, 1, stdin) == 1) {
        current = in.idx;
        memset((void *)STACK, 0, STACK_SIZE);
        memcpy((void *)SCRATCH, in.data, DATA_SIZE);
        memcpy(xmm, in.xmm, sizeof xmm);
        memset(fpr, 0, sizeof fpr);
        ftop = 0;
        fsw = 0;
#ifdef SS_FPU_SYNC
        rt_fpu_reset();
#else
        fcw = 0x27F;
        mxcsr = 0x1F80;
#endif
        r_eax = in.reg[0]; r_ecx = in.reg[1]; r_edx = in.reg[2]; r_ebx = in.reg[3];
        r_ebp = in.reg[4]; r_esi = in.reg[5]; r_edi = in.reg[6];
        fC = in.flags & 1; fP = (in.flags >> 2) & 1; fA = (in.flags >> 4) & 1;
        fZ = (in.flags >> 6) & 1; fS = (in.flags >> 7) & 1; fO = (in.flags >> 11) & 1;
        rt_df = 0;
        rt_eflags_extra = 0;
        r_esp = ESP0 - 4;
        W32(r_esp, SENTINEL);
        out.idx = in.idx;
        out.status = 0;
        rt_unsup_armed = 1;
        if (setjmp(rt_unsup_jmp)) out.status = 1;
        else CASE_FN[in.idx]();
        out.reg[0] = r_eax; out.reg[1] = r_ecx; out.reg[2] = r_edx; out.reg[3] = r_ebx;
        out.reg[4] = r_ebp; out.reg[5] = r_esi; out.reg[6] = r_edi; out.reg[7] = r_esp;
        out.flags = (fC & 1) | ((fP & 1) << 2) | ((fA & 1) << 4) | ((fZ & 1) << 6) | ((fS & 1) << 7) |
                    ((u32)(rt_df & 1) << 10) | ((fO & 1) << 11);
        out.ftop = (u32)ftop & 7;
#ifdef SS_FPU_SYNC
        rt_fpu_reset();                 /* the harness itself runs with the default control words */
#endif
        memcpy(out.xmm, xmm, sizeof xmm);
        memcpy(out.data, (void *)SCRATCH, DATA_SIZE);
        fwrite(&out, sizeof out, 1, stdout);
        fflush(stdout);
    }
    return 0;
}
"""


def runtime_cflags():
    extra = getattr(native, "required_cflags", lambda: [])()
    return cfg.cflags() + extra + ["-fno-strict-aliasing", "-DSS_RECOMP_DRIVER", "-I" + str(cfg.RT)]


def hardware_check(cc):
    """The x87 helpers the reference cannot judge, compared with the processor running the test."""
    exe = OUT / "hw_fpu.exe"
    cmd = [str(cc)] + runtime_cflags() + [str(ROOT / "tests" / "hw_fpu.c"), str(cfg.RT / "rt.c"), "-o", str(exe), "-static"]
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode:
        print((r.stdout + r.stderr)[:4000], file=sys.stderr)
        sys.exit("tests/hw_fpu.c did not compile")
    return subprocess.run([str(exe)]).returncode


def compile_harness(cc, starts, texts):
    defines = "".join("#define %s 0x%xu\n" % (n, v) for n, v in (
        ("DATA_SIZE", DATA_SIZE), ("SCRATCH", SCRATCH), ("STACK", STACK), ("STACK_SIZE", STACK_SIZE),
        ("ESP0", ESP0), ("SENTINEL", SENTINEL)))
    protos = "".join("void f_%08x(void);\n" % e for e in sorted(texts))
    table = "static void (*const CASE_FN[])(void) = {%s};\n" % ", ".join("f_%08x" % e for e in starts)
    body = "\n\n".join(texts[e] for e in sorted(texts))
    path = OUT / "cases.c"
    path.write_text('#include "rt.h"\n' + defines + protos + table + body + "\n" + HARNESS, encoding="utf-8")
    exe = OUT / "conformance.exe"
    cmd = [str(cc)] + runtime_cflags() + [str(path), str(cfg.RT / "rt.c"), "-o", str(exe), "-static"]
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode:
        print((r.stdout + r.stderr)[:6000], file=sys.stderr)
        sys.exit("the lifted snippets did not compile")
    return exe


# ---- inputs ----
EDGES = (0, 1, 2, 3, 0x7F, 0x80, 0xFF, 0x100, 0x7FFF, 0x8000, 0xFFFF, 0x10000,
         0x7FFFFFFF, 0x80000000, 0x80000001, 0xFFFFFFFE, 0xFFFFFFFF)


def word(rnd):
    k = rnd.random()
    if k < 0.35:
        return rnd.choice(EDGES)
    if k < 0.45:
        return rnd.randrange(0, 40)
    return rnd.getrandbits(32)


def float_value(rnd, specials):
    k = rnd.random()
    if specials and k < 0.15:
        return rnd.choice((0.0, -0.0, 1.0, -1.0, float("inf"), float("-inf"), float("nan"), 0.5, 2.5, -2.5))
    if k < 0.35:
        return float(rnd.randrange(-9, 10))
    return rnd.uniform(-1000.0, 1000.0) * rnd.choice((1e-6, 1e-3, 1.0, 1.0, 1e4))


def extended(rnd):
    mantissa = rnd.getrandbits(64) | (1 << 63)
    sign_exp = (rnd.getrandbits(1) << 15) | (16383 + rnd.randrange(-20, 21))
    return struct.pack("<QH", mantissa, sign_exp)


def buffer(rnd, kind, size):
    out = bytearray()
    while len(out) < size:
        if kind == "f32":
            out += struct.pack("<f", float_value(rnd, True))
        elif kind == "f64":
            out += struct.pack("<d", float_value(rnd, True))
        elif kind == "f32n":                             # finite values only
            out += struct.pack("<f", float_value(rnd, False))
        elif kind == "f64n":
            out += struct.pack("<d", float_value(rnd, False))
        elif kind == "f64s":                             # fits a 16-bit integer
            out += struct.pack("<d", rnd.uniform(-30000.0, 30000.0))
        elif kind == "tiny16":                           # small non-zero 16-bit integers
            out += struct.pack("<h", rnd.choice((-1, 1)) * rnd.randrange(1, 24))
        elif kind == "f80":
            out += extended(rnd) + bytes(6)              # one value every 16 bytes
        elif kind == "bytes":                            # few distinct values: string compares find matches
            out += bytes((rnd.choice((0, 1, 1, 2, 0x41)),))
        else:
            out += struct.pack("<I", word(rnd))
    return bytes(out[:size])


def make_input(rnd, case):
    regs = {name: word(rnd) for name in REGS}
    regs["esi"] = SCRATCH
    regs["edi"] = SCRATCH + 0x100
    for name, spec in case.regs.items():
        if callable(spec):
            regs[name] = spec(rnd) & 0xFFFFFFFF
        elif isinstance(spec, tuple):
            regs[name] = rnd.randrange(spec[0], spec[1] + 1) & 0xFFFFFFFF
        else:
            regs[name] = spec & 0xFFFFFFFF
    flags = 0
    for bit in FLAG_BITS.values():
        flags |= rnd.getrandbits(1) << bit
    return [regs[n] for n in REGS], flags, buffer(rnd, case.data, 128), buffer(rnd, case.data, DATA_SIZE)


class Reference:
    def __init__(self, code):
        self.uc = uc = Uc(UC_ARCH_X86, UC_MODE_32)
        uc.mem_map(CODE, (len(code) + 0xFFF) & ~0xFFF)
        uc.mem_write(CODE, code)
        uc.mem_map(SCRATCH, 0x1000)
        uc.mem_map(STACK, STACK_SIZE)
        uc.mem_map(SENTINEL, 0x1000)

    def run(self, ea, regs, flags, xmm, data):
        uc = self.uc
        uc.mem_write(SCRATCH, data)
        uc.mem_write(STACK, bytes(STACK_SIZE))
        uc.mem_write(ESP0 - 4, struct.pack("<I", SENTINEL))
        for name, value in zip(REGS, regs):
            uc.reg_write(getattr(ux, "UC_X86_REG_" + name.upper()), value)
        uc.reg_write(ux.UC_X86_REG_ESP, ESP0 - 4)
        uc.reg_write(ux.UC_X86_REG_EFLAGS, 0x202 | flags)          # IF is always set in user mode
        uc.reg_write(ux.UC_X86_REG_FPCW, 0x27F)
        uc.reg_write(ux.UC_X86_REG_FPSW, 0)
        uc.reg_write(ux.UC_X86_REG_FPTAG, 0xFFFF)
        uc.reg_write(ux.UC_X86_REG_MXCSR, 0x1F80)
        for k in range(8):
            uc.reg_write(ux.UC_X86_REG_XMM0 + k, int.from_bytes(xmm[16 * k:16 * k + 16], "little"))
        try:
            uc.emu_start(ea, SENTINEL, count=200000)
        except UcError:
            return None
        if uc.reg_read(ux.UC_X86_REG_EIP) != SENTINEL:
            return None
        out = [uc.reg_read(getattr(ux, "UC_X86_REG_" + n.upper())) for n in REGS]
        out.append(uc.reg_read(ux.UC_X86_REG_ESP))
        eflags = uc.reg_read(ux.UC_X86_REG_EFLAGS)
        ftop = (uc.reg_read(ux.UC_X86_REG_FPSW) >> 11) & 7
        xout = b"".join(uc.reg_read(ux.UC_X86_REG_XMM0 + k).to_bytes(16, "little") for k in range(8))
        return out, eflags, ftop, xout, bytes(uc.mem_read(SCRATCH, DATA_SIZE))


def differences(case, expect, got):
    regs, eflags, ftop, xmm, data = expect
    out = []
    for name, want, have in zip(REGS + ("esp",), regs, got[2:10]):
        if want != have and name not in case.ignore:
            out.append("%s %08x, expected %08x" % (name, have, want))
    for f in case.flags:
        bit = FLAG_BITS[f]
        if (eflags >> bit) & 1 != (got[10] >> bit) & 1:
            out.append("%sF %d, expected %d" % (f, (got[10] >> bit) & 1, (eflags >> bit) & 1))
    if (eflags >> 10) & 1 != (got[10] >> 10) & 1:
        out.append("DF %d, expected %d" % ((got[10] >> 10) & 1, (eflags >> 10) & 1))
    if ftop != got[11]:
        out.append("x87 top %d, expected %d" % (got[11], ftop))
    for k in range(8):
        a, b = got[12][16 * k:16 * k + 16], xmm[16 * k:16 * k + 16]
        if a != b:
            out.append("xmm%d %s, expected %s" % (k, a[::-1].hex(), b[::-1].hex()))
    if data != got[13]:
        at = next(i for i in range(DATA_SIZE) if data[i] != got[13][i])
        out.append("memory +0x%x: %s, expected %s" % (at, got[13][at:at + 12].hex(), data[at:at + 12].hex()))
    return out


def run_batch(exe, records):
    """Run every input; a crash costs only the input that caused it."""
    results, start = [], 0
    while start < len(records):
        p = subprocess.run([str(exe)], input=b"".join(records[start:]), capture_output=True, timeout=600)
        done = len(p.stdout) // REC_OUT.size
        results += [REC_OUT.unpack_from(p.stdout, i * REC_OUT.size) for i in range(done)]
        start += done
        if p.returncode == 0 and start == len(records):
            break
        if p.returncode == 3:
            sys.exit("the harness could not map its scratch memory")
        if start < len(records):
            results.append(None)
            start += 1
    return results


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--iterations", type=int, default=200, help="random inputs per case")
    ap.add_argument("--filter", default="", help="run the cases whose name contains this text")
    ap.add_argument("--seed", type=int, default=1)
    ap.add_argument("--verbose", action="store_true", help="show up to five differing inputs per case")
    args = ap.parse_args()

    cases = [c for c in CASES if args.filter in c.name]
    if not cases:
        sys.exit("no case matches %r" % args.filter)
    cc, objcopy = toolchain()
    OUT.mkdir(parents=True, exist_ok=True)
    code = assemble(cc, objcopy, cases)
    starts, texts, errors = lift_all(code, cases)
    exe = compile_harness(cc, starts, texts)
    ref = Reference(code)

    rnd = random.Random(args.seed)
    records, expects, owner = [], [], []
    for k, case in enumerate(cases):
        if k in errors:
            continue
        for _ in range(args.iterations):
            regs, flags, xmm, data = make_input(rnd, case)
            expect = ref.run(starts[k], regs, flags, xmm, data)
            if expect is None:                           # the original faults on this input
                continue
            records.append(REC_IN.pack(k, *regs, flags, xmm, data))
            expects.append(expect)
            owner.append(k)
    results = run_batch(exe, records)

    failed = defaultdict(list)
    for k, expect, got, record in zip(owner, expects, results, records):
        if got is None:
            failed[k].append(("the lifted code crashed", record))
        elif got[1]:
            failed[k].append(("the lifted code stopped in UNSUP", record))
        else:
            diff = differences(cases[k], expect, got)
            if diff:
                failed[k].append((", ".join(diff[:4]), record))
    tested = set(owner)
    for k, case in enumerate(cases):
        if k in errors:
            print("UNSUP     %-28s %s" % (case.name, errors[k]))
        elif k in failed:
            print("MISMATCH  %-28s %d inputs: %s" % (case.name, len(failed[k]), failed[k][0][0]))
            if args.verbose:
                for text, record in failed[k][:5]:
                    f = REC_IN.unpack(record)
                    print("          in %s flags=%03x\n             %s" % (
                        " ".join("%s=%08x" % (n, v) for n, v in zip(REGS, f[1:8])), f[8], text))
        elif k not in tested:
            print("NOINPUT   %-28s the reference faulted on every input" % case.name)
    bad = len(failed)
    skipped = len(cases) - len(tested) - len(errors)
    print("\n%d cases: %d match, %d mismatch, %d unsupported, %d without input (%d inputs compared)" % (
        len(cases), len(cases) - bad - len(errors) - skipped, bad, len(errors), skipped, len(records)))
    sys.stdout.flush()
    hardware = 0 if args.filter else hardware_check(cc)
    return 1 if bad or errors or skipped or hardware else 0


if __name__ == "__main__":
    sys.exit(main())
