#!/usr/bin/env python3
"""Function and code-range discovery by recursive descent, for workspaces without an external analyzer."""
import os
import struct
import sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from capstone import CS_ARCH_X86, CS_MODE_32, Cs
from capstone.x86 import X86_OP_IMM, X86_OP_MEM
import cfg
from pe_image import Image


def exports(im):
    rva, size = struct.unpack_from("<II", im.d, im.opt + 96)
    if not rva:
        return []
    count, table = im.u32(im.base + rva + 20), im.u32(im.base + rva + 28)
    values = [im.u32(im.base + table + 4 * i) for i in range(count or 0)]
    return [im.base + v for v in values if v and not rva <= v < rva + size]


def entry_like(im, a, align=15):
    return im.read(a, 3) in (b"\x55\x89\xe5", b"\x55\x8b\xec") or not a & align and im.read(a - 1, 1) in (b"\x90", b"\xcc", b"\xc3", b"\x00") or not a & align and (im.read(a - 2, 1) == b"\xeb" or im.read(a - 5, 1) == b"\xe9" or im.read(a - 3, 1) == b"\xc2")


def pointers(im, inside):
    out = []
    for name, vsize, va, raw_size, raw_off in im.secs:
        if im._chars[name] & 0x20000000:
            continue
        blob = im.d[raw_off:raw_off + min(raw_size, vsize or raw_size)]
        out += [v for (v,) in struct.iter_unpack("<I", blob[:len(blob) & ~3]) if inside(v) and entry_like(im, v)]
    return out


def discover(im, lo, hi):
    md = Cs(CS_ARCH_X86, CS_MODE_32)
    md.detail = True
    inside = lambda a: lo <= a < hi
    seeds = [a for a in [cfg.PE_ENTRY, cfg.OEP, *exports(im), *pointers(im, inside)] if inside(a)]
    functions, covered, cases = {}, {}, set()
    while seeds:
        start = seeds.pop()
        if start in functions:
            continue
        work, seen, end = [start], set(), start
        while work:
            ea = work.pop()
            while inside(ea) and ea not in seen:
                ins = next(md.disasm(im.read(ea, 16), ea, 1), None)
                if not ins:
                    break
                seen.add(ea)
                covered[ea] = ins.size
                end = max(end, ea + ins.size)
                op = ins.operands[0] if ins.operands else None
                target = op.imm if op is not None and op.type == X86_OP_IMM else None
                if ins.mnemonic == "call":
                    if target is not None and inside(target):
                        seeds.append(target)
                elif ins.mnemonic == "jmp":
                    if target is not None and inside(target):
                        work.append(target)
                    elif op is not None and op.type == X86_OP_MEM and op.mem.scale == 4 and op.mem.index:
                        slot = op.mem.disp & 0xFFFFFFFF
                        while (value := im.u32(slot)) is not None and inside(value) and slot < (op.mem.disp & 0xFFFFFFFF) + 4096:
                            work.append(value)
                            cases.add(value)
                            slot += 4
                    break
                elif ins.mnemonic.startswith(("j", "loop")):
                    if target is not None and inside(target):
                        work.append(target)
                elif ins.mnemonic in ("ret", "retf", "iretd", "int3", "ud2", "hlt"):
                    break
                for other in ins.operands:
                    if ins.mnemonic in ("push", "mov") and other.type == X86_OP_IMM and inside(other.imm) and entry_like(im, other.imm, 0):
                        seeds.append(other.imm)
                ea += ins.size
        if seen:
            functions[start] = end
    return {k: v for k, v in functions.items() if k not in cases}, covered


def main():
    im = Image(cfg.game_exe())
    functions, covered = discover(im, cfg.CODE_LO, cfg.CODE_HI)
    if not functions:
        sys.exit("no code reached from the entry point; set project.entry or use an analyzer")
    out = cfg.ida_dump()
    os.makedirs(out, exist_ok=True)
    if os.path.exists(os.path.join(out, "functions.tsv")) and "--force" not in sys.argv:
        sys.exit("a function table already exists; pass --force to replace it")
    starts = sorted(functions)
    with open(os.path.join(out, "functions.tsv"), "w", encoding="utf-8") as f:
        f.write("address\tname\tsize\tlib\n")
        for i, ea in enumerate(starts):
            end = min(functions[ea], starts[i + 1]) if i + 1 < len(starts) else functions[ea]
            f.write("%08x\tsub_%X\t%d\t0\n" % (ea, ea, end - ea))
    ranges = []
    for ea in sorted(covered):
        if ranges and ea <= ranges[-1][1]:
            ranges[-1][1] = max(ranges[-1][1], ea + covered[ea])
        else:
            ranges.append([ea, ea + covered[ea]])
    with open(os.path.join(out, "code.txt"), "w", encoding="utf-8") as f:
        f.writelines("%08x %08x\n" % (a, b) for a, b in ranges)
    print("discover: %d functions, %d code bytes" % (len(functions), sum(b - a for a, b in ranges)))


if __name__ == "__main__":
    main()
