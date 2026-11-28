# lift.py: lift one function of the original PE (x86-32) to C.
#
# Model (see rt.h): the guest image is mapped at its own addresses in a 32-bit process, so a guest address is a host
# pointer.  Guest registers are globals (r_eax ...), the guest stack lives in guest memory, every function is
# `void f_XXXXXXXX(void)`, a call pushes the real return address and calls the C function, `ret N` pops 4+N and returns.
# Flags are local variables (fZ fS fC fO fP fA), computed only where a later instruction can read them (liveness).
import re
from capstone import Cs, CS_ARCH_X86, CS_MODE_32
from capstone.x86 import *

REG32 = ["eax", "ecx", "edx", "ebx", "esp", "ebp", "esi", "edi"]
FLAGS = "ZSCOPA"
ALLF = frozenset(FLAGS)

COND = {
    "e": "fZ", "ne": "!fZ", "a": "(!fC&&!fZ)", "ae": "!fC", "b": "fC", "be": "(fC||fZ)",
    "g": "(!fZ&&fS==fO)", "ge": "(fS==fO)", "l": "(fS!=fO)", "le": "(fZ||fS!=fO)",
    "s": "fS", "ns": "!fS", "o": "fO", "no": "!fO", "p": "fP", "np": "!fP",
}
FCMOV = {"fcmovb": "b", "fcmove": "e", "fcmovbe": "be", "fcmovu": "p",
         "fcmovnb": "ae", "fcmovne": "ne", "fcmovnbe": "a", "fcmovnu": "np"}
FCOMI = ("fcomi", "fcompi", "fucomi", "fucompi")      # Capstone spells fcomip "fcompi"
STRING_OP = re.compile(r"^(?:(?:rep|repe|repne) )?(?:movs|stos|lods|scas|cmps)[bwd]$")
COND_FLAGS = {
    "e": "Z", "ne": "Z", "a": "CZ", "ae": "C", "b": "C", "be": "CZ", "g": "ZSO", "ge": "SO", "l": "SO", "le": "ZSO",
    "s": "S", "ns": "S", "o": "O", "no": "O", "p": "P", "np": "P",
}

md = Cs(CS_ARCH_X86, CS_MODE_32)
md.detail = True


def regparts(name):
    if name in REG32:
        return name, 32, 0
    if name in ("ax", "cx", "dx", "bx", "sp", "bp", "si", "di"):
        return "e" + name, 16, 0
    if name in ("al", "cl", "dl", "bl"):
        return "e" + name[0] + "x", 8, 0
    if name in ("ah", "ch", "dh", "bh"):
        return "e" + name[0] + "x", 8, 8
    return None


class Unsupported(Exception):
    pass


class Ins:
    __slots__ = ("addr", "size", "mn", "ops", "text", "succ", "uses", "defs", "may", "live_out", "live_in", "raw")


def mask(bits):
    return {8: "0xffu", 16: "0xffffu", 32: "0xffffffffu"}[bits]


class Lifter:
    def __init__(self, image, func_starts, func_names=None, iat=None, code_lo=None, code_hi=None, code_heads=None):
        self.im = image
        self.code_lo = code_lo if code_lo is not None else image.base + 0x1000
        self.code_hi = code_hi if code_hi is not None else image.base + image.image_size
        self.starts = func_starts            # sorted list of function entry addresses
        self.startset = set(func_starts)
        self.code_heads = code_heads           # instruction starts IDA knows; a jump table entry that points at data is not code
        self.names = func_names or {}
        self.iat = iat or {}                  # slot address -> import name
        self.unsup = []                       # (addr, text) of instructions emitted as UNSUP
        self.calls = set()                    # static call/tail-call targets
        self.imm_cands = set()                # code addresses used as immediate operands (function pointers: callbacks, allocators)
        self.insn_bytes = set()               # every byte that belongs to a decoded instruction; the rest of the code range is data (jump tables, padding)
        self.record = True                    # False while lifting a guessed function start (see gen.py): its bytes may be a table, so they stay data
        self.conts = set()                    # code addresses this function pushes and returns into (Delphi SEH epilogue continuations)
        self.call_returns = {}                # callee -> return addresses of its direct call sites
        self.tail_funcs = set()               # functions that end in 'jmp reg' (the register holds the caller's continuation)
        import bisect
        self._bisect = bisect

    # ---- operand helpers ----
    def rname(self, r):
        return md.reg_name(r)

    def addr_expr(self, m, with_seg=True):
        parts = []
        if m.base:
            parts.append("r_" + self.rname(m.base))
        if m.index:
            s = "r_" + self.rname(m.index)
            if m.scale != 1:
                s += "*%d" % m.scale
            parts.append(s)
        d = m.disp & 0xFFFFFFFF
        if with_seg and m.segment == X86_REG_FS:
            parts.append("TEB")
        if d or not parts:
            parts.append("0x%xu" % d)
        return "(u32)(" + "+".join(parts) + ")"

    def read(self, op, bits=None):
        bits = bits or op.size * 8
        if op.type == X86_OP_REG:
            segs = {"cs": 0x23, "ss": 0x2B, "ds": 0x2B, "es": 0x2B, "gs": 0x2B, "fs": 0x53}      # Windows user-mode selectors
            if self.rname(op.reg) in segs:
                return "0x%xu" % segs[self.rname(op.reg)]
            full, rb, sh = regparts(self.rname(op.reg))
            if rb == 32:
                return "r_" + full
            if sh:
                return "(u8)(r_%s>>8)" % full
            return "(u%d)r_%s" % (rb, full)
        if op.type == X86_OP_IMM:
            return "0x%xu" % (op.imm & ((1 << bits) - 1))
        if op.type == X86_OP_MEM:
            return "R%d(%s)" % (bits, self.addr_expr(op.mem))
        raise Unsupported("operand")

    def write(self, op, v, bits=None):
        bits = bits or op.size * 8
        if op.type == X86_OP_REG:
            parts = regparts(self.rname(op.reg))
            if parts is None:
                raise Unsupported("segment register")
            full, rb, sh = parts
            if rb == 32:
                return "r_%s = %s;" % (full, v)
            if rb == 16:
                return "r_%s = (r_%s & 0xffff0000u) | ((%s) & 0xffffu);" % (full, full, v)
            if sh:
                return "r_%s = (r_%s & 0xffff00ffu) | (((%s) & 0xffu) << 8);" % (full, full, v)
            return "r_%s = (r_%s & 0xffffff00u) | ((%s) & 0xffu);" % (full, full, v)
        if op.type == X86_OP_MEM:
            return "W%d(%s, %s);" % (bits, self.addr_expr(op.mem), v)
        raise Unsupported("write operand")

    # ---- decode (recursive descent) ----
    def decode(self, ea, extra=()):
        ins = {}
        work = [ea] + list(extra)
        tables = {}
        owner_lo = ea
        nxt = self._bisect.bisect_right(self.starts, ea)
        owner_hi = self.starts[nxt] if nxt < len(self.starts) else ea + 0x100000
        while work:
            a = work.pop()
            while a not in ins:
                b = self.im.read(a, 16)
                d = list(md.disasm(b, a, 1)) if b else []
                if not d:
                    break
                c = d[0]
                i = Ins()
                i.addr, i.size, i.mn = a, c.size, c.mnemonic
                for prefix in ("lock ", "bnd ", "notrack "):
                    # `lock`: only one guest thread runs at a time (the guest lock in api.c), so the plain
                    # operation is already atomic for guest code
                    if i.mn.startswith(prefix):
                        i.mn = i.mn[len(prefix):]
                i.ops = list(c.operands)
                i.text = "%s %s" % (c.mnemonic, c.op_str)
                if not (c.mnemonic.startswith("j") or c.mnemonic == "call"):
                    for o in c.operands:
                        if o.type == X86_OP_IMM and self.code_lo <= (o.imm & 0xFFFFFFFF) < self.code_hi:
                            self.imm_cands.add(o.imm & 0xFFFFFFFF)
                i.raw = c
                if c.mnemonic == "push" and c.operands and c.operands[0].type == X86_OP_IMM:
                    t = c.operands[0].imm & 0xFFFFFFFF
                    if ea <= t < owner_hi and t != ea and self.im.read(t, 1) == b"\xe9":
                        n = (t + 5) & 0xFFFFFFFF      # Delphi SEH handler is 'jmp @@HandleFinally' (5 bytes); the finally body follows it
                        if n < owner_hi and (self.code_heads is None or n in self.code_heads):
                            self.calls.add(n)
                i.succ = []
                ins[a] = i
                if self.record:
                    self.insn_bytes.update(range(a, a + c.size))
                nextaddr = a + c.size
                m = i.mn
                if m in ("ret", "hlt", "int3", "ud2", "retn", "repz ret", "rep ret"):
                    break
                if m == "jmp":
                    o = i.ops[0]
                    if o.type == X86_OP_IMM:
                        t = o.imm
                        if t in self.startset and t != ea:
                            i.succ = []
                            self.calls.add(t)
                        else:
                            i.succ = [t]
                            work.append(t)
                    elif o.type == X86_OP_MEM and o.mem.index and o.mem.scale == 4 and not o.mem.base:
                        tab = o.mem.disp & 0xFFFFFFFF
                        tg = self.read_table(tab, ea, owner_hi)
                        tables[a] = (tab, tg)
                        i.succ = list(dict.fromkeys(tg))
                        work.extend(tg)
                    elif o.type == X86_OP_REG:
                        self.tail_funcs.add(ea)
                    break
                if (m.startswith("j") and m != "jmp") or m in ("loop", "loope", "loopne"):
                    t = i.ops[0].imm
                    i.succ = [nextaddr, t]
                    work.append(t)
                    a = nextaddr
                    continue
                if m == "call":
                    o = i.ops[0]
                    if o.type == X86_OP_IMM:
                        self.calls.add(o.imm)
                        self.call_returns.setdefault(o.imm, set()).add(nextaddr)
                i.succ = [nextaddr]
                a = nextaddr
        self.tables = tables
        self.conts = self.find_conts(ins, ea)
        return ins

    def find_conts(self, ins, ea):
        """Addresses a function pushes and then returns into (the Delphi SEH epilogue pops the frame, pushes a
        continuation and lets `ret` jump to it). The backward walk counts pushes and pops; a pushed code address
        that is still on top at the return is a continuation."""
        order = sorted(ins)
        out = set()
        for ret in order:
            if ins[ret].mn not in ("ret", "retn", "repz ret", "rep ret"):
                continue
            idx = order.index(ret) - 1
            need = 0
            steps = 0
            consume = False
            while idx >= 0 and steps < 80:
                a = order[idx]
                i = ins[a]
                idx -= 1
                steps += 1
                m = i.mn
                if m in ("ret", "retn", "repz ret", "rep ret", "jmp"):
                    break
                if m == "call":
                    consume = True          # the pushes before the call are its arguments, already popped
                    continue
                if consume and m == "push":
                    o = i.ops[0] if i.ops else None
                    t = (o.imm & 0xFFFFFFFF) if o is not None and o.type == X86_OP_IMM else None
                    if need == 0 and t is not None and ea <= t < self.code_hi and t != ret and self.im.read(t, 1) \
                            and (self.code_heads is None or t in self.code_heads):
                        out.add(t)              # `push continuation; call cleanup; ret`: the address is not a call argument
                        break
                    continue
                consume = False
                if m == "push":
                    if need == 0:
                        o = i.ops[0] if i.ops else None
                        t = (o.imm & 0xFFFFFFFF) if o is not None and o.type == X86_OP_IMM else None
                        if t is not None and ea <= t < self.code_hi and t != ret and self.im.read(t, 1) \
                                and (self.code_heads is None or t in self.code_heads):
                            out.add(t)
                            break
                        continue                # a register or a small constant is a call argument: keep walking
                    need -= 1
                    continue
                if m == "pop":
                    need += 1
                    continue
                if m in ("add", "sub") and len(i.ops) == 2 and i.ops[0].type == X86_OP_REG and \
                        self.rname(i.ops[0].reg) == "esp" and i.ops[1].type == X86_OP_IMM:
                    slots = (i.ops[1].imm & 0xFFFFFFFF) // 4
                    need += slots if m == "add" else -slots
                    continue
                if m == "leave" or (m == "mov" and i.ops and i.ops[0].type == X86_OP_REG and
                                    self.rname(i.ops[0].reg) == "esp"):
                    break
        return out

    def read_table(self, tab, ea, hi):
        """Entries of a jump table that start at `tab`.  The index can be negative (memcpy's tail table), so entries
        before `tab` that still point into this function are included; the emitted switch dispatches on the loaded
        address, so a superset is harmless."""
        lo = self.code_lo
        code_hi = self.code_hi
        out = []

        def scan(direction, limit):
            bad = 0
            for k in range(0 if direction > 0 else 1, limit):
                v = self.im.u32(tab + direction * 4 * k)
                # a target is close to the table, or inside the function that owns the jump (large switches)
                if v is not None and lo <= v < code_hi and (abs(v - tab) <= 0x4000 or ea <= v < hi) \
                        and self.im.read(v, 1):
                    out.append(v)
                    bad = 0
                else:
                    bad += 1          # one junk entry is allowed: memcpy's table overlaps code bytes
                    if bad > 1:
                        break
        scan(1, 1024)
        scan(-1, 16)
        return out

    # ---- semantics: returns (uses, defs, may_def_only, code builder) ----
    def lift(self, ea, suffix=""):
        ins = self.decode(ea)
        extra = set()
        for _ in range(8):
            more = self.conts - set(ins) - extra
            if not more:
                break
            extra |= more
            ins = self.decode(ea, extra)
        self._ins = ins
        order = sorted(ins)
        # liveness
        for a in order:
            self.analyse(ins[a])
        for a in order:
            ins[a].live_out = set()
            ins[a].live_in = set()
        changed = True
        while changed:
            changed = False
            for a in reversed(order):
                i = ins[a]
                lo = set()
                for s in i.succ:
                    if s in ins:
                        lo |= ins[s].live_in
                li = set(i.uses) | (lo - set(i.defs))
                if lo != i.live_out or li != i.live_in:
                    i.live_out, i.live_in = lo, li
                    changed = True
        targets = set()
        for a in order:
            i = ins[a]
            for s in i.succ:
                if s != i.addr + i.size or i.mn.startswith("j"):
                    targets.add(s)
        for tab, tg in self.tables.values():
            targets.update(tg)
        targets.update(self.conts & set(ins))
        name = self.names.get(ea, "")
        out = ["void f_%08x%s(void)%s" % (ea, suffix, " /* %s */" % name if name else ""), "{",
               "    FN_ENTER(0x%08x);" % ea]
        if order and order[0] != ea:
            # code that belongs to the function lies before its entry point: start by jumping to the entry
            targets.add(ea)
            out.append("    goto L_%08x;" % ea)
        for a in order:
            i = ins[a]
            if a in targets:
                out.append("L_%08x:; BB(0x%08x);" % (a, a))
            try:
                code = self.emit(i, ea)
            except Unsupported as e:
                code = ['UNSUP(0x%08x, "%s");' % (a, i.text.replace('"', "'"))]
                self.unsup.append((a, i.text))
            out.append("    /* %08x: %s */ %s" % (a, i.text, " ".join(code)))
            # fall off the end of the decoded region without a terminator: trap
            if i.succ and i.succ[0] == a + i.size and (a + i.size) not in ins and not i.mn.startswith("j") and i.mn != "call":
                out.append("    UNSUP(0x%08x, \"falls out of decoded code\");" % (a + i.size))
            if i.mn == "call" and (a + i.size) not in ins:
                out.append("    UNSUP(0x%08x, \"call does not return\");" % (a + i.size))
        out.append("}")
        return "\n".join(out)

    # ---- flag use/def per instruction ----
    def analyse(self, i):
        m = i.mn
        u, d = set(), set()
        base = m.split()[-1] if m.startswith("rep") else m
        if m in ("loope", "loopne"):
            u = {"Z"}
        elif m.startswith("j") and m != "jmp":
            cc = m[1:]
            u = set(COND_FLAGS.get(cc, "ZSCOPA"))
        elif m.startswith("set") or (m.startswith("cmov")):
            cc = m[3:] if m.startswith("set") else m[4:]
            u = set(COND_FLAGS.get(cc, "ZSCOPA"))
        elif m in FCMOV:
            u = set(COND_FLAGS[FCMOV[m]])
        elif m in ("xadd", "cmpxchg", "popcnt"):
            d = set(ALLF)
        elif m in ("cmpxchg8b", "bsf", "bsr"):
            d = {"Z"}
        elif m in ("tzcnt", "lzcnt"):
            d = {"C", "Z"}
        elif m in FCOMI:
            d = set(ALLF)
        elif m in ("add", "sub", "cmp", "and", "or", "xor", "test", "neg"):
            d = set("ZSCOPA")
        elif m in ("inc", "dec"):
            d = set("ZSOPA")
        elif m in ("adc", "sbb"):
            u, d = {"C"}, set("ZSCOPA")
        elif m in ("shl", "shr", "sar", "rol", "ror", "shld", "shrd", "sal"):
            cnt = i.ops[-1] if m not in ("shld", "shrd") else i.ops[2]
            fl = set("ZSCOP") if m not in ("rol", "ror") else set("CO")
            if cnt.type == X86_OP_IMM and (cnt.imm & 31) != 0:
                d = fl
            else:
                u = set(fl)          # flags unchanged when the count is zero: value passes through
                d = set()
        elif m in ("mul", "imul"):
            d = set("CO")
        elif m in ("comisd", "ucomisd", "comiss", "ucomiss"):
            d = set(ALLF)
        elif m == "sahf":
            d = set("ZSCPA")
        elif m == "lahf":
            u = set("ZSCPA")
        elif m in ("cmc",):
            u, d = {"C"}, {"C"}
        elif m in ("clc", "stc"):
            d = {"C"}
        elif m in ("rcl", "rcr", "pushfd", "popfd", "pushf", "popf"):      # rcl/rcr change only C and O: all stay live
            u = set(ALLF)
            d = set(ALLF) if "pop" in m or m.startswith("rc") else set()
        elif base in ("cmpsb", "cmpsw", "cmpsd", "scasb", "scasw", "scasd"):
            u, d = set("ZSCOPA"), set("ZSCOPA")      # a zero-length scan changes no flags: the incoming ones stay live
        elif m in ("bt", "bts", "btr", "btc"):
            d = {"C"}
        elif m in ("div", "idiv"):
            d = set()
        elif m in ("call",):                                 # the callee overwrites them, like the hardware
            u, d = set(), set(ALLF)
        elif m in ("ret", "retn", "repz ret", "rep ret"):     # the caller branches on what the callee leaves
            u, d = set(ALLF), set()
        elif m.startswith("f") and m in ("fcom", "fcomp"):
            pass
        i.uses, i.defs = u, d
        if m == "call":
            i.uses = set()

    # ---- flag computation code ----
    def flagcode(self, kind, bits, live, cin=False):
        sb = bits - 1
        L = []

        def add(f, e):
            if f in live:
                L.append("f%s = %s;" % (f, e))
        add("Z", "(r == 0)")
        add("S", "((r >> %d) & 1)" % sb)
        add("P", "!__builtin_parity(r & 0xffu)")
        add("A", "(((a ^ b ^ r) & 0x10u) != 0)")
        if kind in ("add", "inc"):
            add("O", "(((a ^ r) & (b ^ r)) >> %d) & 1" % sb)
            if kind == "add":
                add("C", "(r < a)")
        elif kind in ("sub", "dec"):
            add("O", "(((a ^ b) & (a ^ r)) >> %d) & 1" % sb)
            if kind == "sub":
                add("C", "(a < b)")
        elif kind == "logic":
            add("O", "0")
            add("C", "0")
        elif kind == "adc":
            add("O", "(((a ^ r) & (b ^ r)) >> %d) & 1" % sb)
            add("C", "(unsigned)((((u64)a + b + c) >> %d) & 1)" % bits)
        elif kind == "sbb":
            add("O", "(((a ^ b) & (a ^ r)) >> %d) & 1" % sb)
            add("C", "((u64)a < (u64)b + c)")
        return " ".join(L)

    # ---- instruction emission ----
    def emit(self, i, fea):
        m = i.mn
        ops = i.ops
        live = i.live_out
        nxt = i.addr + i.size

        opsize16 = i.raw.prefix[2] == 0x66

        if m in ("nop", "wait", "fwait", "pause", "lfence", "mfence", "sfence") or m.startswith("prefetch"):
            return [";"]
        if m in ("int3", "hlt", "ud2"):
            return ['UNSUP(0x%08x, "%s");' % (i.addr, m)]
        if m == "mov":
            bits = ops[0].size * 8
            return [self.write(ops[0], self.read(ops[1], bits), bits)]
        if m in ("movzx", "movsx"):
            sbits = ops[1].size * 8
            dbits = ops[0].size * 8
            v = self.read(ops[1], sbits)
            if m == "movsx":
                v = "(u32)(i32)(i%d)%s" % (sbits, v)
            else:
                v = "(u32)%s" % v
            return [self.write(ops[0], v, dbits)]
        if m == "lea":
            return [self.write(ops[0], self.addr_expr(ops[1].mem, False), 32)]
        if m == "xchg":
            bits = ops[0].size * 8
            return ["{ u32 x = %s; u32 y = %s; %s %s }" % (self.read(ops[0], bits), self.read(ops[1], bits),
                                                           self.write(ops[0], "y", bits), self.write(ops[1], "x", bits))]
        if m == "push":
            bits = 16 if opsize16 else 32
            if ops[0].type == X86_OP_IMM:
                v = "0x%xu" % (ops[0].imm & ((1 << bits) - 1))
            else:
                v = self.read(ops[0], bits)
            return ["{ u32 v = %s; r_esp -= %d; W%d(r_esp, v); }" % (v, bits // 8, bits)]
        if m == "pop":
            bits = 16 if opsize16 else 32
            return ["{ u32 v = R%d(r_esp); r_esp += %d; %s }" % (bits, bits // 8, self.write(ops[0], "v", bits))]
        if m == "pushal":
            return ["{ u32 s = r_esp; " + " ".join("r_esp -= 4; W32(r_esp, %s);" % v for v in (
                "r_eax", "r_ecx", "r_edx", "r_ebx", "s", "r_ebp", "r_esi", "r_edi")) + " }"]
        if m == "popal":            # the saved esp (slot 3) is skipped
            return [" ".join("r_%s = R32(r_esp + %d);" % (r, 4 * k) for k, r in (
                (0, "edi"), (1, "esi"), (2, "ebp"), (4, "ebx"), (5, "edx"), (6, "ecx"), (7, "eax"))) + " r_esp += 32;"]
        if m == "enter":
            size, level = ops[0].imm & 0xFFFF, ops[1].imm & 31
            code = "r_esp -= 4; W32(r_esp, r_ebp); { u32 frame = r_esp; "
            if level:
                code += "r_ebp -= 4; r_esp -= 4; W32(r_esp, R32(r_ebp)); " * (level - 1)
                code += "r_esp -= 4; W32(r_esp, frame); "
            return [code + "r_ebp = frame; } r_esp -= %du;" % size]
        if m == "leave":
            return ["r_esp = r_ebp; r_ebp = R32(r_esp); r_esp += 4;"]
        if m in ("ret", "retn", "repz ret", "rep ret"):
            n = ops[0].imm if ops else 0
            checks = "".join("if (R32(r_esp) == 0x%xu) { r_esp += %d; goto L_%08x; } " % (c, 4 + n, c)
                             for c in sorted(self.conts) if c in self._ins)
            return [checks + "FN_RET(0x%08x); r_esp += %d; return;" % (fea, 4 + n)]
        if m == "call":
            o = ops[0]
            ret = "0x%xu" % nxt
            if o.type == X86_OP_IMM:
                return ["r_esp -= 4; W32(r_esp, %s); f_%08x();" % (ret, o.imm)]
            return ["{ u32 t = %s; r_esp -= 4; W32(r_esp, %s); call_ind(t); }" % (self.read(o, 32), ret)]
        if m == "jmp":
            o = ops[0]
            if o.type == X86_OP_IMM:
                if o.imm in self.startset and o.imm != i.addr and not i.succ:
                    return ["f_%08x(); return;" % o.imm]
                if o.imm not in self._ins:
                    return ['UNSUP(0x%08x, "jump to code that was not decoded");' % i.addr]
                return ["goto L_%08x;" % o.imm]
            if i.addr in self.tables:
                tab, tg = self.tables[i.addr]
                cases = " ".join("case 0x%xu: goto L_%08x;" % (t, t) for t in dict.fromkeys(tg))
                return ["{ u32 t = R32(%s); switch (t) { %s default: UNSUP(0x%08x, \"jump table entry is not a known target\"); } }" % (self.addr_expr(o.mem), cases, i.addr)]
            if o.type == X86_OP_REG:
                if self.jmp_is_return(i, o):
                    return ["FN_RET(0x%08x); return;" % fea]
                return ["{ u32 t = %s; jmp_ind(t); return; }" % self.read(o, 32)]
            return ["{ u32 t = %s; jmp_ind(t); return; }" % self.read(o, 32)]
        if m in ("loop", "loope", "loopne"):
            if ops[0].imm not in self._ins:
                return ['UNSUP(0x%08x, "loop target was not decoded");' % i.addr]
            cond = {"loop": "r_ecx", "loope": "r_ecx && fZ", "loopne": "r_ecx && !fZ"}[m]
            return ["r_ecx--; if (%s) goto L_%08x;" % (cond, ops[0].imm)]
        if m in ("jecxz", "jcxz"):
            if ops[0].imm not in self._ins:
                return ['UNSUP(0x%08x, "%s target was not decoded");' % (i.addr, m)]
            return ["if (!%s) goto L_%08x;" % ("r_ecx" if m == "jecxz" else "(u16)r_ecx", ops[0].imm)]
        if m.startswith("j"):
            cc = m[1:]
            if cc not in COND:
                raise Unsupported(m)
            if ops[0].imm not in self._ins:
                return ['if (%s) UNSUP(0x%08x, "branch to code that was not decoded");' % (COND[cc], i.addr)]
            return ["if (%s) goto L_%08x;" % (COND[cc], ops[0].imm)]
        if m.startswith("set"):
            cc = m[3:]
            return [self.write(ops[0], "(%s) ? 1 : 0" % COND[cc], 8)]
        if m.startswith("cmov"):
            cc = m[4:]
            bits = ops[0].size * 8
            return ["if (%s) { %s }" % (COND[cc], self.write(ops[0], self.read(ops[1], bits), bits))]
        if m == "cdq":
            return ["r_edx = (r_eax >> 31) ? 0xffffffffu : 0;"]
        if m == "cwde":
            return ["r_eax = (u32)(i32)(i16)r_eax;"]
        if m == "cwd":
            return ["r_edx = (r_edx & 0xffff0000u) | (((r_eax >> 15) & 1) ? 0xffffu : 0);"]
        if m == "cbw":
            return ["r_eax = (r_eax & 0xffff0000u) | ((u32)(i32)(i8)r_eax & 0xffffu);"]
        if m == "sahf":
            return ["{ u32 h = (r_eax >> 8) & 0xff; fS = (h >> 7) & 1; fZ = (h >> 6) & 1; fA = (h >> 4) & 1; fP = (h >> 2) & 1; fC = h & 1; }"]
        if m == "lahf":
            return ["r_eax = (r_eax & 0xffff00ffu) | ((u32)((fS << 7) | (fZ << 6) | (fA << 4) | (fP << 2) | 2 | fC) << 8);"]
        if m == "clc":
            return ["fC = 0;"]
        if m == "stc":
            return ["fC = 1;"]
        if m == "cmc":
            return ["fC = !fC;"]
        if m == "cld":
            return ["rt_df = 0;"]
        if m == "std":
            return ["rt_df = 1;"]

        if m in ("add", "sub", "cmp", "and", "or", "xor", "test", "adc", "sbb"):
            bits = ops[0].size * 8
            mk = mask(bits)
            a = self.read(ops[0], bits)
            b = self.read(ops[1], bits)
            if ops[1].type == X86_OP_IMM:
                b = "0x%xu" % (ops[1].imm & ((1 << bits) - 1))
            exprs = {"add": "a + b", "sub": "a - b", "cmp": "a - b", "and": "a & b", "or": "a | b", "xor": "a ^ b",
                     "test": "a & b", "adc": "a + b + c", "sbb": "a - b - c"}
            kind = {"add": "add", "sub": "sub", "cmp": "sub", "and": "logic", "or": "logic", "xor": "logic",
                    "test": "logic", "adc": "adc", "sbb": "sbb"}[m]
            pre = "u32 c = fC;" if m in ("adc", "sbb") else ""
            store = "" if m in ("cmp", "test") else self.write(ops[0], "r", bits)
            fc = self.flagcode(kind, bits, live)
            # memory destination: evaluate the address once through a temp when it is a read-modify-write
            if ops[0].type == X86_OP_MEM and m not in ("cmp", "test"):
                ad = self.addr_expr(ops[0].mem)
                a = "R%d(ad)" % bits
                store = "W%d(ad, r);" % bits
                return ["{ u32 ad = %s; %s u32 a = %s; u32 b = %s; u32 r = (%s) & %s; %s %s }" % (ad, pre, a, b, exprs[m], mk, store, fc)]
            return ["{ %s u32 a = %s; u32 b = %s; u32 r = (%s) & %s; %s %s }" % (pre, a, b, exprs[m], mk, store, fc)]
        if m in ("inc", "dec", "neg", "not"):
            bits = ops[0].size * 8
            mk = mask(bits)
            if m == "not":
                if ops[0].type == X86_OP_MEM:
                    ad = self.addr_expr(ops[0].mem)
                    return ["{ u32 ad = %s; W%d(ad, ~R%d(ad)); }" % (ad, bits, bits)]
                return [self.write(ops[0], "~%s" % self.read(ops[0], bits), bits)]
            if m == "neg":
                pre, aa, bb, ex, kind = "", "0u", "x", "a - b", "sub"
            elif m == "inc":
                pre, aa, bb, ex, kind = "", "x", "1u", "a + b", "inc"
            else:
                pre, aa, bb, ex, kind = "", "x", "1u", "a - b", "dec"
            fc = self.flagcode(kind, bits, live)
            if m == "neg" and "C" in live:
                fc += " fC = (b != 0);"
            if ops[0].type == X86_OP_MEM:
                ad = self.addr_expr(ops[0].mem)
                return ["{ u32 ad = %s; u32 x = R%d(ad); u32 a = %s; u32 b = %s; u32 r = (%s) & %s; W%d(ad, r); %s }" % (ad, bits, aa, bb, ex, mk, bits, fc)]
            return ["{ u32 x = %s; u32 a = %s; u32 b = %s; u32 r = (%s) & %s; %s %s }" % (self.read(ops[0], bits), aa, bb, ex, mk, self.write(ops[0], "r", bits), fc)]
        if m in ("shl", "sal", "shr", "sar", "rol", "ror"):
            return self.shift(i, m)
        if m in ("shld", "shrd"):
            return self.dshift(i, m)
        if m in ("mul", "imul", "div", "idiv"):
            return self.muldiv(i, m)
        if m in ("bt", "bts", "btr", "btc"):
            bits = ops[0].size * 8
            off = self.read(ops[1], bits) if ops[1].type != X86_OP_IMM else "0x%xu" % (ops[1].imm & (bits - 1))
            op = {"bt": "", "bts": "v |= 1u << bit;", "btr": "v &= ~(1u << bit);", "btc": "v ^= 1u << bit;"}[m]
            if ops[0].type == X86_OP_MEM:       # a register bit offset is signed and can address outside the operand
                head = "u32 bo = %s; u32 ad = %s + (u32)(((i32)(i%d)bo >> %d) * %d); u32 bit = bo & %d; u32 v = R%d(ad);" % (
                    off, self.addr_expr(ops[0].mem), bits, 5 if bits == 32 else 4, bits // 8, bits - 1, bits)
                tail = "W%d(ad, v);" % bits if op else ""
            else:
                head = "u32 bo = %s; u32 bit = bo & %d; u32 v = %s;" % (off, bits - 1, self.read(ops[0], bits))
                tail = self.write(ops[0], "v", bits) if op else ""
            return ["{ %s fC = (v >> bit) & 1; %s %s }" % (head, op, tail)]
        if m in ("bsf", "bsr", "tzcnt", "lzcnt", "popcnt"):
            return self.bitscan(i, m)
        if m in ("xadd", "cmpxchg", "cmpxchg8b"):
            return self.exchange(i, m)
        if m in ("pushfd", "pushf"):
            bits = 32 if m == "pushfd" else 16
            return ["{ u32 v = 0x202u | rt_eflags_extra | (u32)fC | ((u32)fP << 2) | ((u32)fA << 4) | ((u32)fZ << 6) | "
                    "((u32)fS << 7) | ((u32)(rt_df & 1) << 10) | ((u32)fO << 11); r_esp -= %d; W%d(r_esp, v); }" % (bits // 8, bits)]
        if m in ("popfd", "popf"):
            bits = 32 if m == "popfd" else 16
            extra = " rt_eflags_extra = v & 0x240000u;" if bits == 32 else ""
            return ["{ u32 v = R%d(r_esp); r_esp += %d; fC = v & 1; fP = (v >> 2) & 1; fA = (v >> 4) & 1; fZ = (v >> 6) & 1; "
                    "fS = (v >> 7) & 1; rt_df = (v >> 10) & 1; fO = (v >> 11) & 1;%s }" % (bits, bits // 8, extra)]
        if m == "cpuid":
            return ["{ u32 a, b, c, d; rt_cpuid(r_eax, r_ecx, &a, &b, &c, &d); r_eax = a; r_ebx = b; r_ecx = c; r_edx = d; }"]
        if m == "rdtsc":
            return ["{ u64 t = rt_rdtsc(); r_eax = (u32)t; r_edx = (u32)(t >> 32); }"]
        if m in ("rcl", "rcr"):
            return self.rotate_carry(i, m)
        if m == "bswap":
            bits = ops[0].size * 8
            v = self.read(ops[0], bits)
            if bits == 32:
                return [self.write(ops[0], "__builtin_bswap32(%s)" % v, 32)]
            if bits == 16:
                return [self.write(ops[0], "__builtin_bswap16((u16)%s)" % v, 16)]
            raise Unsupported(m)
        if m == "movnti":
            return [self.write(ops[0], self.read(ops[1], 32), 32)]
        if self.is_sse(i):
            return self.sse(i)
        if m == "xlatb" or STRING_OP.match(m):
            return self.strop(i, m)
        if m.startswith("f"):
            return self.x87(i, m)
        raise Unsupported(m)

    def jmp_is_return(self, i, o):
        """A 'jmp reg' is a return when the register was just popped: Delphi string helpers pop the return
        address into eax and jump to it. Otherwise it is a tail call to a method pointer ('jmp ebx')."""
        reg = self.rname(o.reg)
        order = [a for a in sorted(self._ins) if a < i.addr][-12:]
        for a in reversed(order):
            pre = self._ins[a]
            m = pre.mn
            if m in ("ret", "retn", "jmp", "call"):
                break
            if m.startswith("j"):
                continue
            if m == "pop" and pre.ops and pre.ops[0].type == X86_OP_REG and self.rname(pre.ops[0].reg) == reg:
                return True
            if m in ("mov", "xor", "add", "sub", "and", "or", "lea") and pre.ops and \
                    pre.ops[0].type == X86_OP_REG and self.rname(pre.ops[0].reg) == reg:
                return False
        return False

    def shift(self, i, m):
        ops = i.ops
        live = i.live_out
        bits = ops[0].size * 8
        mk = mask(bits)
        sb = bits - 1
        cnt = self.read(ops[1], 8) if ops[1].type != X86_OP_IMM else "%du" % (ops[1].imm & 31)
        a = self.read(ops[0], bits)
        pre = "u32 ad = %s; " % self.addr_expr(ops[0].mem) if ops[0].type == X86_OP_MEM else ""
        if pre:
            a = "R%d(ad)" % bits
            st = "W%d(ad, r);" % bits
        else:
            st = self.write(ops[0], "r", bits)
        F = []

        def add(f, e):
            if f in live:
                F.append("f%s = %s;" % (f, e))
        if m in ("shl", "sal"):
            body = "r = (a << c) & %s;" % mk
            carry = "((c <= %d) ? ((a >> (%d - c)) & 1) : 0)" % (bits, bits)
            add("C", carry)
            add("O", "((r >> %d) ^ %s) & 1" % (sb, carry))
        elif m == "shr":
            body = "r = (c >= %d) ? 0 : (a >> c);" % bits
            add("C", "(c <= %d) ? ((a >> (c - 1)) & 1) : 0" % bits)
            add("O", "(a >> %d) & 1" % sb)
        elif m == "sar":
            body = "r = (u32)((i%d)a >> (c > %d ? %d : c)) & %s;" % (bits, sb, sb, mk)
            add("C", "((i%d)a >> ((c > %d ? %d : c - 1))) & 1" % (bits, sb, sb))
            add("O", "0")
        elif m == "rol":
            body = "{ u32 k = c %% %d; r = k ? (((a << k) | (a >> (%d - k))) & %s) : a; }" % (bits, bits, mk)
            add("C", "r & 1")
            add("O", "((r >> %d) ^ r) & 1" % sb)
        else:
            body = "{ u32 k = c %% %d; r = k ? (((a >> k) | (a << (%d - k))) & %s) : a; }" % (bits, bits, mk)
            add("C", "(r >> %d) & 1" % sb)
            add("O", "((r >> %d) ^ (r >> %d)) & 1" % (sb, sb - 1))
        if m in ("shl", "sal", "shr", "sar"):
            if "Z" in live:
                F.append("fZ = (r == 0);")
            if "S" in live:
                F.append("fS = (r >> %d) & 1;" % sb)
            if "P" in live:
                F.append("fP = !__builtin_parity(r & 0xffu);")
        flags = " ".join(F)
        return ["{ %su32 c = (%s) & 31; u32 a = %s; u32 r = a; if (c) { %s %s %s } }" % (pre, cnt, a, body if body.startswith("{") else body, st, flags)]

    def dshift(self, i, m):
        ops = i.ops
        live = i.live_out
        bits = ops[0].size * 8
        sb = bits - 1
        cnt = self.read(ops[2], 8) if ops[2].type != X86_OP_IMM else "%du" % (ops[2].imm & 31)
        a = self.read(ops[0], bits)
        b = self.read(ops[1], bits)
        pre = ""
        store = self.write(ops[0], "r", bits)
        if ops[0].type == X86_OP_MEM:
            pre = "u32 ad = %s; " % self.addr_expr(ops[0].mem)
            a = "R%d(ad)" % bits
            store = "W%d(ad, r);" % bits
        if bits == 16:          # counts above 16 are undefined
            if m == "shld":
                body = "u64 t = (u64)((a << 16) | b) << c; r = (u32)(t >> 16) & 0xffffu; fC = (u32)(t >> 32) & 1;"
            else:
                body = "u32 t = (b << 16) | a; r = (t >> c) & 0xffffu; fC = (t >> (c - 1)) & 1;"
        elif m == "shld":
            body = "r = (a << c) | (b >> (32 - c)); fC = (a >> (32 - c)) & 1;"
        else:
            body = "r = (a >> c) | (b << (32 - c)); fC = (a >> (c - 1)) & 1;"
        fl = ""
        if "Z" in live:
            fl += " fZ = (r == 0);"
        if "S" in live:
            fl += " fS = (r >> %d) & 1;" % sb
        if "P" in live:
            fl += " fP = !__builtin_parity(r & 0xffu);"
        if "O" in live:
            fl += " fO = ((r ^ a) >> %d) & 1;" % sb
        return ["{ %su32 c = (%s) & 31; u32 a = %s; u32 b = %s; u32 r = a; if (c) { %s %s%s } }" % (
            pre, cnt, a, b, body, store, fl)]

    def rotate_carry(self, i, m):
        ops = i.ops
        bits = ops[0].size * 8
        sb = bits - 1
        cnt = self.read(ops[1], 8) if ops[1].type != X86_OP_IMM else "%du" % (ops[1].imm & 31)
        pre = ""
        a = self.read(ops[0], bits)
        store = self.write(ops[0], "a", bits)
        if ops[0].type == X86_OP_MEM:
            pre = "u32 ad = %s; " % self.addr_expr(ops[0].mem)
            a = "R%d(ad)" % bits
            store = "W%d(ad, a);" % bits
        steps = "c" if bits == 32 else "c %% %d" % (bits + 1)       # 8/16 bits rotate through bits+1 positions
        if m == "rcr":
            step = "u32 nc = a & 1; a = (a >> 1) | ((u32)fC << %d); fC = nc;" % sb
            over = "((a >> %d) ^ (a >> %d)) & 1" % (sb, sb - 1)
        else:
            step = "u32 nc = (a >> %d) & 1; a = ((a << 1) | (u32)fC) & %s; fC = nc;" % (sb, mask(bits))
            over = "((a >> %d) ^ fC) & 1" % sb
        # a masked count of zero leaves every flag alone
        return ["{ %su32 c = (%s) & 31; u32 a = %s; if (c) { u32 n = %s; while (n--) { %s } fO = %s; %s } }" % (
            pre, cnt, a, steps, step, over, store)]

    def bitscan(self, i, m):
        ops = i.ops
        bits = ops[0].size * 8
        src = self.read(ops[1], bits)
        if m in ("bsf", "bsr"):             # a zero source leaves the destination unchanged
            value = "(u32)__builtin_ctz(s)" if m == "bsf" else "31u - (u32)__builtin_clz(s)"
            return ["{ u32 s = %s; fZ = (s == 0); if (s) { u32 r = %s; %s } }" % (src, value, self.write(ops[0], "r", bits))]
        if m == "popcnt":
            return ["{ u32 s = %s; u32 r = (u32)__builtin_popcount(s); fZ = (s == 0); fS = 0; fC = 0; fO = 0; fP = 0; fA = 0; %s }" % (
                src, self.write(ops[0], "r", bits))]
        value = "(u32)__builtin_ctz(s)" if m == "tzcnt" else "(u32)__builtin_clz(s) - %du" % (32 - bits)
        return ["{ u32 s = %s; u32 r = s ? %s : %du; fC = (s == 0); fZ = (r == 0); %s }" % (
            src, value, bits, self.write(ops[0], "r", bits))]

    def exchange(self, i, m):
        ops = i.ops
        if m == "cmpxchg8b":
            return ["{ u32 ad = %s; u64 v = R64(ad); if (v == (((u64)r_edx << 32) | r_eax)) "
                    "{ W64(ad, ((u64)r_ecx << 32) | r_ebx); fZ = 1; } "
                    "else { r_eax = (u32)v; r_edx = (u32)(v >> 32); fZ = 0; } }" % self.addr_expr(ops[0].mem)]
        bits = ops[0].size * 8
        pre = ""
        dst = self.read(ops[0], bits)
        ad = None
        if ops[0].type == X86_OP_MEM:
            pre = "u32 ad = %s; " % self.addr_expr(ops[0].mem)
            dst = ad = "R%d(ad)" % bits

        def store(value):
            return "W%d(ad, %s);" % (bits, value) if ad else self.write(ops[0], value, bits)
        src = self.read(ops[1], bits)
        if m == "xadd":             # the source register is written before the destination
            return ["{ %su32 a = %s; u32 b = %s; u32 r = (a + b) & %s; %s %s %s }" % (
                pre, dst, src, mask(bits), self.write(ops[1], "a", bits), store("r"),
                self.flagcode("add", bits, i.live_out))]
        acc = {8: "r_eax & 0xffu", 16: "r_eax & 0xffffu", 32: "r_eax"}[bits]
        load_acc = {8: "r_eax = (r_eax & 0xffffff00u) | b;", 16: "r_eax = (r_eax & 0xffff0000u) | b;",
                    32: "r_eax = b;"}[bits]
        return ["{ %su32 a = %s; u32 b = %s; u32 s = %s; u32 r = (a - b) & %s; %s if (a == b) { %s } else { %s } }" % (
            pre, acc, dst, src, mask(bits), self.flagcode("sub", bits, i.live_out), store("s"), load_acc)]

    def muldiv(self, i, m):
        ops = i.ops
        if m == "imul" and len(ops) >= 2:
            if len(ops) == 2:
                d, s1, s2 = ops[0], ops[0], ops[1]
            else:
                d, s1, s2 = ops[0], ops[1], ops[2]
            bits = d.size * 8
            if bits != 32:
                a = self.read(s1, bits)
                b = self.read(s2, bits) if s2.type != X86_OP_IMM else "0x%xu" % (s2.imm & 0xFFFF)
                return ["{ i32 t = (i32)(i%d)%s * (i32)(i%d)%s; %s fC = fO = (t != (i32)(i%d)t); }" % (bits, a, bits, b, self.write(d, "(u32)t", bits), bits)]
            a = self.read(s1, 32)
            b = self.read(s2, 32) if s2.type != X86_OP_IMM else "0x%xu" % (s2.imm & 0xFFFFFFFF)
            return ["{ i64 t = (i64)(i32)%s * (i64)(i32)%s; %s fC = fO = (t != (i64)(i32)(u32)t); }" % (a, b, self.write(d, "(u32)t", 32))]
        bits = ops[0].size * 8
        s = self.read(ops[0], bits)
        if bits == 32:
            if m == "mul":
                return ["{ u64 t = (u64)r_eax * %s; r_eax = (u32)t; r_edx = (u32)(t >> 32); fC = fO = (r_edx != 0); }" % s]
            if m == "imul":
                return ["{ i64 t = (i64)(i32)r_eax * (i64)(i32)%s; r_eax = (u32)t; r_edx = (u32)((u64)t >> 32); fC = fO = (t != (i64)(i32)(u32)t); }" % s]
            if m == "div":
                return ["{ u32 d = %s; if (!d) UNSUP(0x%08x, \"divide by zero\"); { u64 n = ((u64)r_edx << 32) | r_eax; u64 q = n / d; if (q >> 32) UNSUP(0x%08x, \"divide overflow\"); r_eax = (u32)q; r_edx = (u32)(n %% d); } }" % (s, i.addr, i.addr)]
            return ["{ i32 d = (i32)%s; if (!d) UNSUP(0x%08x, \"divide by zero\"); { i64 n = (i64)(((u64)r_edx << 32) | r_eax); i64 q = n / d; if (q != (i64)(i32)q) UNSUP(0x%08x, \"divide overflow\"); r_eax = (u32)q; r_edx = (u32)(n %% d); } }" % (s, i.addr, i.addr)]
        if bits == 16:
            if m == "mul":
                return ["{ u32 t = (r_eax & 0xffffu) * %s; r_eax = (r_eax & 0xffff0000u) | (t & 0xffffu); r_edx = (r_edx & 0xffff0000u) | (t >> 16); fC = fO = ((t >> 16) != 0); }" % s]
            if m == "div":
                return ["{ u32 d = %s; if (!d) UNSUP(0x%08x, \"divide by zero\"); { u32 n = ((r_edx & 0xffffu) << 16) | (r_eax & 0xffffu); u32 q = n / d; if (q >> 16) UNSUP(0x%08x, \"divide overflow\"); r_eax = (r_eax & 0xffff0000u) | q; r_edx = (r_edx & 0xffff0000u) | (n %% d); } }" % (s, i.addr, i.addr)]
            if m == "imul":
                return ["{ i32 t = (i32)(i16)r_eax * (i32)(i16)%s; r_eax = (r_eax & 0xffff0000u) | ((u32)t & 0xffffu); r_edx = (r_edx & 0xffff0000u) | (((u32)t >> 16) & 0xffffu); fC = fO = (t != (i32)(i16)t); }" % s]
            if m == "idiv":
                return ["{ i32 d = (i16)%s; if (!d) UNSUP(0x%08x, \"divide by zero\"); { i32 n = (i32)(((r_edx & 0xffffu) << 16) | (r_eax & 0xffffu)); i32 q = n / d; if (q != (i16)q) UNSUP(0x%08x, \"divide overflow\"); r_eax = (r_eax & 0xffff0000u) | ((u32)q & 0xffffu); r_edx = (r_edx & 0xffff0000u) | ((u32)(n %% d) & 0xffffu); } }" % (s, i.addr, i.addr)]
            raise Unsupported(m + "16")
        if bits == 8:
            if m == "imul":
                return ["{ i32 t = (i32)(i8)r_eax * (i32)(i8)%s; r_eax = (r_eax & 0xffff0000u) | ((u32)t & 0xffffu); fC = fO = (t != (i32)(i8)t); }" % s]
            if m == "idiv":
                return ["{ i32 d = (i8)%s; if (!d) UNSUP(0x%08x, \"divide by zero\"); { i32 n = (i16)r_eax; i32 q = n / d; if (q != (i8)q) UNSUP(0x%08x, \"divide overflow\"); r_eax = (r_eax & 0xffff0000u) | (((u32)(n %% d) & 0xffu) << 8) | ((u32)q & 0xffu); } }" % (s, i.addr, i.addr)]
            if m == "mul":
                return ["{ u32 t = (r_eax & 0xffu) * %s; r_eax = (r_eax & 0xffff0000u) | t; fC = fO = ((t >> 8) != 0); }" % s]
            if m == "div":
                return ["{ u32 d = %s; if (!d) UNSUP(0x%08x, \"divide by zero\"); { u32 n = r_eax & 0xffffu; u32 q = n / d; if (q >> 8) UNSUP(0x%08x, \"divide overflow\"); r_eax = (r_eax & 0xffff0000u) | ((n %% d) << 8) | q; } }" % (s, i.addr, i.addr)]
            raise Unsupported(m + "8")
        raise Unsupported(m)

    def strop(self, i, m):
        live = i.live_out
        rep = m.startswith("rep")
        base = m.split()[-1]
        w = {"b": 1, "w": 2, "d": 4}[base[-1]] if base not in ("xlatb",) else 1
        bits = w * 8
        if base.startswith("movs"):
            one = "W%d(r_edi, R%d(r_esi)); r_esi += rt_df ? -%d : %d; r_edi += rt_df ? -%d : %d;" % (bits, bits, w, w, w, w)
            if rep:
                return ["while (r_ecx) { %s r_ecx--; }" % one]
            return [one]
        if base.startswith("stos"):
            val = {1: "(u8)r_eax", 2: "(u16)r_eax", 4: "r_eax"}[w]
            one = "W%d(r_edi, %s); r_edi += rt_df ? -%d : %d;" % (bits, val, w, w)
            if rep:
                return ["while (r_ecx) { %s r_ecx--; }" % one]
            return [one]
        if base.startswith("lods"):
            load = {1: "r_eax = (r_eax & 0xffffff00u) | R8(r_esi);", 2: "r_eax = (r_eax & 0xffff0000u) | R16(r_esi);",
                    4: "r_eax = R32(r_esi);"}[w]
            one = "%s r_esi += rt_df ? -%d : %d;" % (load, w, w)
            if rep:
                return ["while (r_ecx) { %s r_ecx--; }" % one]
            return [one]
        if base == "xlatb":
            return ["r_eax = (r_eax & 0xffffff00u) | R8(r_ebx + (r_eax & 0xffu));"]
        if base in ("scasb", "scasw", "scasd"):
            fl = self.flagcode("sub", bits, set(ALLF) if m.startswith("rep") else live)
            acc = {1: "r_eax & 0xffu", 2: "r_eax & 0xffffu", 4: "r_eax"}[w]
            step = "{ u32 a = %s; u32 b = R%d(r_edi); u32 r = (a - b) & %s; r_edi += rt_df ? -%d : %d; %s }" % (
                acc, bits, mask(bits), w, w, fl)
            if m.startswith("repne"):
                return ["while (r_ecx) { %s r_ecx--; if (fZ) break; }" % step]
            if m.startswith("repe") or m.startswith("rep "):
                return ["while (r_ecx) { %s r_ecx--; if (!fZ) break; }" % step]
            return [step]
        if base in ("cmpsb", "cmpsw", "cmpsd"):
            fl = self.flagcode("sub", bits, set(ALLF) if m.startswith("rep") else live)
            step = "{ u32 a = R%d(r_esi); u32 b = R%d(r_edi); u32 r = (a - b) & %s; r_esi += rt_df ? -%d : %d; r_edi += rt_df ? -%d : %d; %s }" % (
                bits, bits, mask(bits), w, w, w, w, fl)
            if m.startswith("repne"):
                return ["while (r_ecx) { %s r_ecx--; if (fZ) break; }" % step]
            if m.startswith("repe") or m.startswith("rep "):
                return ["while (r_ecx) { %s r_ecx--; if (!fZ) break; }" % step]
            return [step]
        raise Unsupported(m)

    # ---- x87 ----
    def x87(self, i, m):
        ops = i.ops
        live = i.live_out

        def isreg(o):
            return o.type == X86_OP_REG and self.rname(o.reg).startswith("st")

        def stn(o):
            n = self.rname(o.reg)
            return 0 if n == "st" else int(re.sub(r"[^0-9]", "", n))

        def mem(o):
            return o.type == X86_OP_MEM

        if m in ("fld", "fst", "fstp") and ops:
            o = ops[0]
            if mem(o):
                ad = self.addr_expr(o.mem)
                sz = o.size
                if m == "fld":
                    rd = {4: "R_F32(%s)", 8: "R_F64(%s)", 10: "R_F80(%s)"}[sz] % ad
                    return ["FPUSH(%s);" % rd]
                wr = {4: "W_F32(%s, ST(0));", 8: "W_F64(%s, ST(0));", 10: "W_F80(%s, ST(0));"}[sz] % ad
                return [wr + (" FPOP();" if m == "fstp" else "")]
            n = stn(o)
            if m == "fld":
                return ["{ long double v = ST(%d); FPUSH(v); }" % n]
            return ["ST(%d) = ST(0); FTAG(%d);%s" % (n, n, " FPOP();" if m == "fstp" else "")]
        if m == "fild":
            ad = self.addr_expr(ops[0].mem)
            t = {2: "i16", 4: "i32", 8: "i64"}[ops[0].size]
            return ["FPUSH((long double)(%s)R%d(%s));" % (t, ops[0].size * 8, ad)]
        if m in ("fist", "fistp", "fisttp"):
            ad = self.addr_expr(ops[0].mem)
            n = ops[0].size
            conv = "fx_trunc" if m == "fisttp" else "fx_int"
            return ["W%d(%s, (u%d)%s%d(ST(0)));%s" % (n * 8, ad, n * 8, conv, n * 8, " FPOP();" if m != "fist" else "")]
        # full 64-bit mantissas: a double literal would load a different value than the instruction does
        consts = {"fldz": "0.0L", "fld1": "1.0L", "fldpi": "3.14159265358979323846264338327950288L",
                  "fldln2": "0.693147180559945309417232121458176568L",
                  "fldlg2": "0.301029995663981195213738894724493027L",
                  "fldl2e": "1.44269504088896340735992468100189214L",
                  "fldl2t": "3.32192809488736234787031942948939018L"}
        if m in consts:
            return ["FPUSH(%s);" % consts[m]]
        if m == "fxch":
            n = stn(ops[-1]) if ops else 1
            return ["{ long double t = ST(0); ST(0) = ST(%d); ST(%d) = t; }" % (n, n)]
        if m == "fchs":
            return ["ST(0) = -ST(0);"]
        if m == "fabs":
            return ["ST(0) = fabsl(ST(0));"]
        if m == "fsqrt":
            return ["ST(0) = sqrtl(ST(0));"]
        if m == "frndint":
            return ["ST(0) = fx_rint(ST(0));"]
        arith = {"fadd": "+", "fsub": "-", "fsubr": "r-", "fmul": "*", "fdiv": "/", "fdivr": "r/",
                 "faddp": "+", "fsubp": "-", "fsubrp": "r-", "fmulp": "*", "fdivp": "/", "fdivrp": "r/",
                 "fiadd": "+", "fisub": "-", "fisubr": "r-", "fimul": "*", "fidiv": "/", "fidivr": "r/"}
        if m in arith:
            op = arith[m]
            pop = m.endswith("p") and m not in ("fiadd",)
            rev = op.startswith("r")
            o = op[-1]

            def comb(dst, src):
                return ("%s = %s %s %s;" % (dst, src, o, dst)) if rev else ("%s = %s %s %s;" % (dst, dst, o, src))
            if m.startswith("fi"):
                ad = self.addr_expr(ops[0].mem)
                t = {2: "i16", 4: "i32"}[ops[0].size]
                return [comb("ST(0)", "(long double)(%s)R%d(%s)" % (t, ops[0].size * 8, ad))]
            if ops and mem(ops[0]):
                ad = self.addr_expr(ops[0].mem)
                v = "R_F32(%s)" % ad if ops[0].size == 4 else "R_F64(%s)" % ad
                return [comb("ST(0)", v)]
            if len(ops) == 2:
                d, s = stn(ops[0]), stn(ops[1])
            elif len(ops) == 1:
                d, s = (stn(ops[0]), 0) if pop else (0, stn(ops[0]))
            else:
                d, s = 1, 0
            return [comb("ST(%d)" % d, "ST(%d)" % s) + (" FPOP();" if pop else "")]
        if m in ("fcom", "fcomp", "fcompp", "fucom", "fucomp", "fucompp", "ficom", "ficomp", "ftst"):
            if m == "ftst":
                other = "0.0"
            elif m in ("fcompp", "fucompp"):
                other = "ST(1)"
            elif m.startswith("fi"):
                other = "(long double)(%s)R%d(%s)" % ({2: "i16", 4: "i32"}[ops[0].size], ops[0].size * 8, self.addr_expr(ops[0].mem))
            elif ops and mem(ops[0]):
                other = ("R_F32(%s)" if ops[0].size == 4 else "R_F64(%s)") % self.addr_expr(ops[0].mem)
            elif ops:
                other = "ST(%d)" % stn(ops[0])
            else:
                other = "ST(1)"
            pops = "FPOP(); FPOP();" if m.endswith("pp") else ("FPOP();" if m.endswith("p") else "")
            return ["fx_compare(ST(0), %s); %s" % (other, pops)]
        if m in FCOMI:
            return ["fx_comi(ST(0), ST(%d));%s" % (stn(ops[-1]) if ops else 1, " FPOP();" if m.endswith("pi") else "")]
        if m in FCMOV:
            return ["if (%s) { ST(0) = ST(%d); }" % (COND[FCMOV[m]], stn(ops[-1]))]
        if m == "fnstsw":
            if ops and ops[0].type == X86_OP_REG:
                return ["r_eax = (r_eax & 0xffff0000u) | fx_sw();"]
            return ["W16(%s, fx_sw());" % self.addr_expr(ops[0].mem)]
        if m == "fnstcw":
            return ["W16(%s, fcw);" % self.addr_expr(ops[0].mem)]
        if m == "fldcw":
            return ["rt_set_fcw(R16(%s));" % self.addr_expr(ops[0].mem)]
        simple = {
            "fninit": "ftop = 0; fsw = 0; fpu_used = 0; rt_set_fcw(0x37F);",
            "fnclex": "fsw &= 0x7F00;",
            "fprem": "fx_prem(0);", "fprem1": "fx_prem(1);",
            "fscale": "fx_scale();", "fxtract": "fx_xtract();", "fxam": "fx_xam();",
            "fsin": "if (fx_trig_range(ST(0))) ST(0) = sinl(ST(0));",
            "fcos": "if (fx_trig_range(ST(0))) ST(0) = cosl(ST(0));",
            "fptan": "if (fx_trig_range(ST(0))) { ST(0) = tanl(ST(0)); FPUSH(1.0L); }",
            "fsincos": "if (fx_trig_range(ST(0))) { long double v = ST(0); ST(0) = sinl(v); FPUSH(cosl(v)); }",
            "fyl2x": "ST(1) = ST(1) * log2l(ST(0)); FPOP();",
            "fyl2xp1": "ST(1) = ST(1) * (log1pl(ST(0)) * 1.44269504088896340735992468100189214L); FPOP();",
            "fpatan": "ST(1) = atan2l(ST(1), ST(0)); FPOP();",
            "f2xm1": "ST(0) = expm1l(ST(0) * 0.693147180559945309417232121458176568L);",
            "fincstp": "ftop = (ftop + 1) & 7;", "fdecstp": "ftop = (ftop - 1) & 7;",
        }
        if m in simple:
            return [simple[m]]
        if m == "fbstp":
            return ["fx_bcd_store(%s, ST(0)); FPOP();" % self.addr_expr(ops[0].mem)]
        if m == "ffree":
            return ["FFREE(%d);" % stn(ops[0])]
        raise Unsupported(m)

    # ---- SSE / SSE2 ----
    # Instructions with the form `op xmm, xmm/mem` map one to one onto the compiler intrinsic of the same
    # instruction (rt.h includes <emmintrin.h>), so the host executes what the original executed.
    # Value: (operand view, intrinsic). Views: PS = four floats, PD = two doubles, SI = integer vector.
    SSE_BINARY = {}
    for _op in ("add", "sub", "mul", "div", "min", "max"):
        for _kind in ("ss", "ps", "sd", "pd"):
            SSE_BINARY[_op + _kind] = ("PS" if _kind[1] == "s" else "PD", "_mm_%s_%s" % (_op, _kind))
    for _pred in ("eq", "lt", "le", "unord", "neq", "nlt", "nle", "ord"):
        for _kind in ("ss", "ps", "sd", "pd"):
            SSE_BINARY["cmp" + _pred + _kind] = ("PS" if _kind[1] == "s" else "PD", "_mm_cmp%s_%s" % (_pred, _kind))
    for _op in ("and", "andn", "or", "xor"):
        _name = "andnot" if _op == "andn" else _op
        SSE_BINARY[_op + "ps"] = ("PS", "_mm_%s_ps" % _name)
        SSE_BINARY[_op + "pd"] = ("PD", "_mm_%s_pd" % _name)
        SSE_BINARY["p" + _op] = ("SI", "_mm_%s_si128" % _name)
    for _mn, _fn in (
            ("paddb", "add_epi8"), ("paddw", "add_epi16"), ("paddd", "add_epi32"), ("paddq", "add_epi64"),
            ("psubb", "sub_epi8"), ("psubw", "sub_epi16"), ("psubd", "sub_epi32"), ("psubq", "sub_epi64"),
            ("paddsb", "adds_epi8"), ("paddsw", "adds_epi16"), ("paddusb", "adds_epu8"), ("paddusw", "adds_epu16"),
            ("psubsb", "subs_epi8"), ("psubsw", "subs_epi16"), ("psubusb", "subs_epu8"), ("psubusw", "subs_epu16"),
            ("pcmpeqb", "cmpeq_epi8"), ("pcmpeqw", "cmpeq_epi16"), ("pcmpeqd", "cmpeq_epi32"),
            ("pcmpgtb", "cmpgt_epi8"), ("pcmpgtw", "cmpgt_epi16"), ("pcmpgtd", "cmpgt_epi32"),
            ("pmullw", "mullo_epi16"), ("pmulhw", "mulhi_epi16"), ("pmulhuw", "mulhi_epu16"),
            ("pmuludq", "mul_epu32"), ("pmaddwd", "madd_epi16"), ("pavgb", "avg_epu8"), ("pavgw", "avg_epu16"),
            ("psadbw", "sad_epu8"), ("pminub", "min_epu8"), ("pmaxub", "max_epu8"), ("pminsw", "min_epi16"),
            ("pmaxsw", "max_epi16"), ("packsswb", "packs_epi16"), ("packssdw", "packs_epi32"),
            ("packuswb", "packus_epi16"), ("punpcklbw", "unpacklo_epi8"), ("punpcklwd", "unpacklo_epi16"),
            ("punpckldq", "unpacklo_epi32"), ("punpcklqdq", "unpacklo_epi64"), ("punpckhbw", "unpackhi_epi8"),
            ("punpckhwd", "unpackhi_epi16"), ("punpckhdq", "unpackhi_epi32"), ("punpckhqdq", "unpackhi_epi64")):
        SSE_BINARY[_mn] = ("SI", "_mm_" + _fn)
    SSE_BINARY.update({"unpcklps": ("PS", "_mm_unpacklo_ps"), "unpckhps": ("PS", "_mm_unpackhi_ps"),
                       "unpcklpd": ("PD", "_mm_unpacklo_pd"), "unpckhpd": ("PD", "_mm_unpackhi_pd")})

    # op xmm, xmm/mem with a result taken from the source alone, or merged into the destination
    SSE_UNARY = {      # mnemonic: (destination view, source view, intrinsic, takes the destination too)
        "sqrtps": ("PS", "PS", "_mm_sqrt_ps", False), "sqrtpd": ("PD", "PD", "_mm_sqrt_pd", False),
        "cvtss2sd": ("PD", "PS", "_mm_cvtss_sd", True), "cvtsd2ss": ("PS", "PD", "_mm_cvtsd_ss", True),
        "cvtps2pd": ("PD", "PS", "_mm_cvtps_pd", False), "cvtpd2ps": ("PS", "PD", "_mm_cvtpd_ps", False),
        "cvtdq2ps": ("PS", "SI", "_mm_cvtepi32_ps", False), "cvtdq2pd": ("PD", "SI", "_mm_cvtepi32_pd", False),
        "cvtps2dq": ("SI", "PS", "_mm_cvtps_epi32", False), "cvttps2dq": ("SI", "PS", "_mm_cvttps_epi32", False),
        "cvtpd2dq": ("SI", "PD", "_mm_cvtpd_epi32", False), "cvttpd2dq": ("SI", "PD", "_mm_cvttpd_epi32", False),
    }
    SSE_SHIFT = {"psllw": "sll_epi16", "pslld": "sll_epi32", "psllq": "sll_epi64", "psrlw": "srl_epi16",
                 "psrld": "srl_epi32", "psrlq": "srl_epi64", "psraw": "sra_epi16", "psrad": "sra_epi32"}
    SSE_SHUFFLE = {"pshufd": "_mm_shuffle_epi32", "pshuflw": "_mm_shufflelo_epi16", "pshufhw": "_mm_shufflehi_epi16"}
    SSE_MOVE128 = ("movaps", "movapd", "movups", "movupd", "movdqa", "movdqu", "movntps", "movntpd", "movntdq")
    SSE_OTHER = ("movss", "movsd", "movd", "movq", "movlps", "movhps", "movlpd", "movhpd", "movlhps", "movhlps",
                 "sqrtss", "sqrtsd", "shufps", "shufpd", "pslldq", "psrldq", "pextrw", "pinsrw", "pmovmskb",
                 "movmskps", "movmskpd", "comiss", "ucomiss", "comisd", "ucomisd", "cvtsi2ss", "cvtsi2sd",
                 "cvtss2si", "cvttss2si", "cvtsd2si", "cvttsd2si", "stmxcsr", "ldmxcsr")
    SSE_MN = frozenset(SSE_BINARY) | frozenset(SSE_UNARY) | frozenset(SSE_SHIFT) | frozenset(SSE_SHUFFLE) \
        | frozenset(SSE_MOVE128) | frozenset(SSE_OTHER)

    def isx(self, o):
        return o.type == X86_OP_REG and self.rname(o.reg).startswith("xmm")

    def xi(self, o):
        return int(self.rname(o.reg)[3:])

    def is_sse(self, i):
        m = i.mn
        if m not in self.SSE_MN:
            return False
        # movsd, movd, movq and the packed integer names also exist as string or MMX instructions: require an xmm
        # operand, except for the control register moves and the conversions from memory to a general register
        if any(self.isx(o) for o in i.ops) or m in ("stmxcsr", "ldmxcsr"):
            return True
        return m in ("cvtss2si", "cvttss2si", "cvtsd2si", "cvttsd2si")

    def sse(self, i):
        m = i.mn
        ops = i.ops

        def X(o):
            return "xmm[%d]" % self.xi(o)

        def load_s(o):
            """Declare `s`, a copy of an xmm register or memory operand (zero extended to 128 bits)."""
            if self.isx(o):
                return "XMM s = %s;" % X(o)
            a = self.addr_expr(o.mem)
            if o.size == 16:
                return "XMM s; memcpy(&s, (void *)(uintptr_t)%s, 16);" % a
            if o.size == 8:
                return "XMM s; s.q[0] = R64(%s); s.q[1] = 0;" % a
            if o.size == 4:
                return "XMM s; s.q[0] = 0; s.q[1] = 0; s.d[0] = R32(%s);" % a
            raise Unsupported(m)

        d = ops[0]
        if m == "stmxcsr":
            return ["W32(%s, mxcsr);" % self.addr_expr(d.mem)]
        if m == "ldmxcsr":
            return ["rt_set_mxcsr(R32(%s));" % self.addr_expr(d.mem)]
        if m in self.SSE_BINARY:
            view, fn = self.SSE_BINARY[m]
            return ["{ %s S%s(%s, %s(X%s(%s), X%s(s))); }" % (load_s(ops[1]), view, X(d), fn, view, X(d), view)]
        if m in self.SSE_UNARY:
            dv, sv, fn, merge = self.SSE_UNARY[m]
            first = "X%s(%s), " % (dv, X(d)) if merge else ""
            return ["{ %s S%s(%s, %s(%sX%s(s))); }" % (load_s(ops[1]), dv, X(d), fn, first, sv)]
        if m == "sqrtss":
            return ["{ %s SPS(%s, _mm_move_ss(XPS(%s), _mm_sqrt_ss(XPS(s)))); }" % (load_s(ops[1]), X(d), X(d))]
        if m == "sqrtsd":
            return ["{ %s SPD(%s, _mm_sqrt_sd(XPD(%s), XPD(s))); }" % (load_s(ops[1]), X(d), X(d))]
        if m in self.SSE_MOVE128:
            if self.isx(d):
                return ["{ %s %s = s; }" % (load_s(ops[1]), X(d))]
            return ["memcpy((void *)(uintptr_t)%s, &%s, 16);" % (self.addr_expr(d.mem), X(ops[1]))]
        if m in ("movss", "movsd"):
            lane = "d[0]" if m == "movss" else "q[0]"
            width = 32 if m == "movss" else 64
            if self.isx(d) and self.isx(ops[1]):        # register to register keeps the upper lanes
                return ["%s.%s = %s.%s;" % (X(d), lane, X(ops[1]), lane)]
            if self.isx(d):                             # a load clears them
                return ["{ %s %s = s; }" % (load_s(ops[1]), X(d))]
            return ["W%d(%s, %s.%s);" % (width, self.addr_expr(d.mem), X(ops[1]), lane)]
        if m in ("movlps", "movlpd", "movhps", "movhpd"):
            lane = 1 if m.startswith("movh") else 0
            if self.isx(d):
                return ["%s.q[%d] = R64(%s);" % (X(d), lane, self.addr_expr(ops[1].mem))]
            return ["W64(%s, %s.q[%d]);" % (self.addr_expr(d.mem), X(ops[1]), lane)]
        if m in ("movlhps", "movhlps"):
            to, frm = (1, 0) if m == "movlhps" else (0, 1)
            return ["%s.q[%d] = %s.q[%d];" % (X(d), to, X(ops[1]), frm)]
        if m == "movd":
            if self.isx(d):
                return ["{ u32 v = %s; %s.d[0] = v; %s.d[1] = 0; %s.q[1] = 0; }" % (
                    self.read(ops[1], 32), X(d), X(d), X(d))]
            return [self.write(d, "%s.d[0]" % X(ops[1]), 32)]
        if m == "movq":
            if self.isx(d):
                return ["{ %s %s.q[0] = s.q[0]; %s.q[1] = 0; }" % (load_s(ops[1]), X(d), X(d))]
            return ["W64(%s, %s.q[0]);" % (self.addr_expr(d.mem), X(ops[1]))]
        if m in self.SSE_SHIFT:
            fn = self.SSE_SHIFT[m]
            if ops[1].type == X86_OP_IMM:
                return ["SSI(%s, _mm_%s(XSI(%s), _mm_cvtsi32_si128(%d)));" % (X(d), fn, X(d), ops[1].imm & 0xFF)]
            return ["{ %s SSI(%s, _mm_%s(XSI(%s), XSI(s))); }" % (load_s(ops[1]), X(d), fn, X(d))]
        if m in ("pslldq", "psrldq"):
            fn = "_mm_slli_si128" if m == "pslldq" else "_mm_srli_si128"
            return ["SSI(%s, %s(XSI(%s), %d));" % (X(d), fn, X(d), min(ops[1].imm & 0xFF, 16))]
        if m in ("shufps", "shufpd"):
            view = "PS" if m == "shufps" else "PD"
            imm = ops[2].imm & (0xFF if m == "shufps" else 3)
            return ["{ %s S%s(%s, _mm_shuffle_%s(X%s(%s), X%s(s), %d)); }" % (
                load_s(ops[1]), view, X(d), view.lower(), view, X(d), view, imm)]
        if m in self.SSE_SHUFFLE:
            return ["{ %s SSI(%s, %s(XSI(s), %d)); }" % (load_s(ops[1]), X(d), self.SSE_SHUFFLE[m], ops[2].imm & 0xFF)]
        if m == "pextrw":
            return [self.write(d, "(u32)%s.w[%d]" % (X(ops[1]), ops[2].imm & 7), 32)]
        if m == "pinsrw":
            if ops[1].type == X86_OP_MEM:
                src = "R16(%s)" % self.addr_expr(ops[1].mem)
            else:
                src = "r_" + regparts(self.rname(ops[1].reg))[0]
            return ["%s.w[%d] = (u16)(%s);" % (X(d), ops[2].imm & 7, src)]
        if m in ("pmovmskb", "movmskps", "movmskpd"):
            fn, view = {"pmovmskb": ("_mm_movemask_epi8", "SI"), "movmskps": ("_mm_movemask_ps", "PS"),
                        "movmskpd": ("_mm_movemask_pd", "PD")}[m]
            return [self.write(d, "(u32)%s(X%s(%s))" % (fn, view, X(ops[1])), 32)]
        if m in ("comiss", "ucomiss", "comisd", "ucomisd"):
            ty, lane = ("float", "((float *)&%s)[0]") if m.endswith("ss") else ("double", "%s.f[0]")
            return ["{ %s %s a = %s; %s b = %s; fO = 0; fS = 0; fA = 0; "
                    "if (a != a || b != b) { fZ = 1; fP = 1; fC = 1; } else if (a > b) { fZ = 0; fP = 0; fC = 0; } "
                    "else if (a < b) { fZ = 0; fP = 0; fC = 1; } else { fZ = 1; fP = 0; fC = 0; } }" % (
                        load_s(ops[1]), ty, lane % X(d), ty, lane % "s")]
        if m in ("cvtsi2ss", "cvtsi2sd"):
            view = "PS" if m == "cvtsi2ss" else "PD"
            fn = "_mm_cvtsi32_ss" if m == "cvtsi2ss" else "_mm_cvtsi32_sd"
            return ["S%s(%s, %s(X%s(%s), (int)(%s)));" % (view, X(d), fn, view, X(d), self.read(ops[1], 32))]
        if m in ("cvtss2si", "cvttss2si", "cvtsd2si", "cvttsd2si"):
            view = "PS" if m.endswith("ss2si") else "PD"
            if m.startswith("cvtt"):
                fn = "_mm_%s_si32" % m[:-3]
            else:                                       # rounds in the guest's MXCSR mode
                fn = "RT_%s_SI32" % m[:-3].upper()
            return ["{ %s %s }" % (load_s(ops[1]), self.write(d, "(u32)%s(X%s(s))" % (fn, view), 32))]
        raise Unsupported(m)
