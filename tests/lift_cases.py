"""Cases for lift_conformance.py: short x86-32 snippets in Intel syntax, `;` between instructions.

esi points at the scratch buffer and edi at scratch + 0x100; the other registers and the flags are
random. `flags` lists the flags to compare: leave out the ones the Intel manual calls undefined.
`data` picks what fills the scratch buffer and the XMM registers.
"""

ALL = "ZSCOPA"
LOGIC = "ZSCOP"                     # AF undefined


class Case:
    def __init__(self, name, asm, flags=ALL, data="int", regs=None, ignore=()):
        self.name, self.asm, self.flags, self.data = name, asm, flags, data
        self.regs, self.ignore = regs or {}, ignore


CASES = []


def add(name, asm, **kw):
    CASES.append(Case(name, asm, **kw))


def small(hi):
    return (0, hi)


# ---- integer arithmetic and logic ----
SIZES = (("8", "al", "bl", "byte", "ah"), ("16", "ax", "bx", "word", "cx"), ("32", "eax", "ebx", "dword", "ecx"))
for op in ("add", "sub", "adc", "sbb", "cmp", "and", "or", "xor", "test"):
    flags = LOGIC if op in ("and", "or", "xor", "test") else ALL
    for bits, a, b, ptr, _ in SIZES:
        add("%s r%s" % (op, bits), "%s %s, %s" % (op, a, b), flags=flags)
        add("%s m%s" % (op, bits), "%s %s ptr [esi+8], %s" % (op, ptr, b), flags=flags)
    add("%s r,m" % op, "%s ecx, dword ptr [esi+12]" % op, flags=flags)
    add("%s imm8" % op, "%s edx, -3" % op, flags=flags)
for op in ("inc", "dec", "neg", "not"):
    for bits, a, b, ptr, _ in SIZES:
        add("%s r%s" % (op, bits), "%s %s" % (op, a))
        add("%s m%s" % (op, bits), "%s %s ptr [esi+8]" % (op, ptr))
add("add self", "add eax, eax")
add("mov subregs", "mov ah, bl; mov cx, dx; mov byte ptr [esi+3], ch; mov bh, byte ptr [esi+9]")
add("movzx movsx", "movzx eax, bl; movsx ecx, byte ptr [esi+1]; movzx edx, word ptr [esi+4]; movsx ebp, bx")
add("lea", "lea eax, [ebx+ecx*4-0x1234]; lea cx, [edx+2]")
add("xchg", "xchg eax, ebx; xchg cl, ch; xchg dword ptr [esi], edx")
add("cdq cwde", "cwde; cdq")
add("cbw cwd", "cbw; cwd")
add("bswap", "bswap eax")

# ---- shifts and rotates ----
for op in ("shl", "shr", "sar"):
    for bits, a, b, ptr, _ in SIZES:
        width = int(bits)
        add("%s r%s,1" % (op, bits), "%s %s, 1" % (op, a), flags="ZSCOP")
        add("%s r%s,5" % (op, bits), "%s %s, 5" % (op, a), flags="ZSCP")
        add("%s r%s,cl" % (op, bits), "%s %s, cl" % (op, "bl" if bits == "8" else b), flags="ZSCP",
            regs={"ecx": small(width - 1)})
        add("%s m%s,3" % (op, bits), "%s %s ptr [esi+8], 3" % (op, ptr), flags="ZSCP")
    add("%s zero count" % op, "%s eax, cl" % op, regs={"ecx": 32}, flags=ALL)
    add("%s OF only" % op, "%s eax, 1; seto bl; add ecx, 0" % op)
    add("%s then jl" % op, "%s eax, 1; setl bl; add ecx, 0" % op)
add("shl SF only", "shl eax, 1; sets bl; add ecx, 0")
for op in ("rol", "ror"):
    for bits, a, b, ptr, _ in SIZES:
        add("%s r%s,1" % (op, bits), "%s %s, 1" % (op, a))
        add("%s r%s,5" % (op, bits), "%s %s, 5" % (op, a), flags="ZSCPA")
        add("%s r%s,cl" % (op, bits), "%s %s, cl" % (op, "bl" if bits == "8" else b), flags="ZSCPA")
    add("%s m32,7" % op, "%s dword ptr [esi+8], 7" % op, flags="ZSCPA")
    add("%s OF only" % op, "%s eax, 1; seto bl; add ecx, 0" % op)
for op in ("rcl", "rcr"):
    add("%s r32,1" % op, "%s eax, 1" % op)
    add("%s r32,5" % op, "%s eax, 5" % op, flags="ZSCPA")
    add("%s r32,cl" % op, "%s eax, cl" % op, flags="ZSCPA")
    add("%s zero count" % op, "%s eax, cl" % op, regs={"ecx": 32})
    add("%s m32,1" % op, "%s dword ptr [esi+8], 1" % op)
    add("%s r8,cl" % op, "%s al, cl" % op, flags="ZSCPA")
    add("%s r16,cl" % op, "%s ax, cl" % op, flags="ZSCPA")
for op in ("shld", "shrd"):
    add("%s r32,1" % op, "%s eax, ebx, 1" % op, flags="ZSCOP")
    add("%s r32,9" % op, "%s eax, ebx, 9" % op, flags="ZSCP")
    add("%s r32,cl" % op, "%s eax, ebx, cl" % op, flags="ZSCP")
    add("%s m32,cl" % op, "%s dword ptr [esi+8], ebx, cl" % op, flags="ZSCP")
    add("%s r16,cl" % op, "%s ax, bx, cl" % op, flags="ZSCP", regs={"ecx": small(15)})

# ---- multiply and divide ----
for op in ("mul", "imul"):
    for bits, a, b, ptr, _ in SIZES:
        add("%s r%s" % (op, bits), "%s %s" % (op, b), flags="CO")
    add("%s m32" % op, "%s dword ptr [esi+4]" % op, flags="CO")
    add("%s edx" % op, "%s edx" % op, flags="CO")
add("imul r32,r32", "imul eax, ebx", flags="CO")
add("imul r16,m16", "imul ax, word ptr [esi+2]", flags="CO")
add("imul r32,r32,imm", "imul eax, ebx, -7", flags="CO")
add("imul r32,m32,imm32", "imul ecx, dword ptr [esi], 0x12345", flags="CO")
add("imul r16,r16,imm", "imul ax, bx, -300", flags="CO")
add("div r8", "div bl", flags="", regs={"eax": small(0xFFF), "ebx": (16, 255)})
add("div r16", "div bx", flags="", regs={"edx": small(15), "ebx": (16, 0xFFFF)})
add("div r32", "div ebx", flags="", regs={"edx": small(15), "ebx": (16, 0xFFFFFFFF)})
add("idiv r8", "idiv bl", flags="", regs={"eax": (-200, 200), "ebx": (2, 127)})
add("idiv r16", "idiv bx", flags="", regs={"edx": 0, "ebx": (2, 0x7FFF), "eax": small(0xFFFF)})
add("idiv r32", "cdq; idiv ebx", flags="", regs={"ebx": (2, 0x7FFFFFFF)})
add("idiv neg", "cdq; idiv ebx", flags="", regs={"ebx": (-1000, -2)})

# ---- bit instructions ----
for op in ("bt", "bts", "btr", "btc"):
    add("%s r32,r32" % op, "%s eax, ebx" % op, flags="C")
    add("%s r32,imm" % op, "%s eax, 35" % op, flags="C")
    add("%s m32,r32" % op, "%s dword ptr [esi+0x40], ebx" % op, flags="C", regs={"ebx": (-200, 200)})
    add("%s m32,imm" % op, "%s dword ptr [esi+8], 17" % op, flags="C")
    add("%s r16,r16" % op, "%s ax, bx" % op, flags="C")
    add("%s m16,r16" % op, "%s word ptr [esi+0x40], bx" % op, flags="C", regs={"ebx": (-200, 200)})
for op in ("bsf", "bsr"):
    add("%s r32" % op, "%s eax, ebx" % op, flags="Z")
    add("%s m32" % op, "%s eax, dword ptr [esi+4]" % op, flags="Z")
    add("%s r16" % op, "%s ax, bx" % op, flags="Z")
add("popcnt r32", "popcnt eax, ebx")
for op in ("tzcnt", "lzcnt"):
    add("%s r32" % op, "%s eax, ebx" % op, flags="ZC")
    add("%s r16" % op, "%s ax, word ptr [esi+4]" % op, flags="ZC")
add("popcnt m16", "popcnt ax, word ptr [esi+4]")

# ---- exchange-and-op, locked forms ----
for bits, a, b, ptr, _ in SIZES:
    add("xadd r%s" % bits, "xadd %s, %s" % (a, b))
    add("xadd m%s" % bits, "xadd %s ptr [esi+8], %s" % (ptr, b))
    add("cmpxchg r%s" % bits, "cmpxchg %s, %s" % (b, "dl" if bits == "8" else "dx" if bits == "16" else "edx"))
    add("cmpxchg m%s" % bits, "cmpxchg %s ptr [esi+8], %s" % (ptr, "dl" if bits == "8" else "dx" if bits == "16" else "edx"))
add("cmpxchg equal", "mov eax, dword ptr [esi+8]; cmpxchg dword ptr [esi+8], edx")
add("xadd same reg", "xadd eax, eax")
add("cmpxchg8b", "cmpxchg8b qword ptr [esi+8]")
add("cmpxchg8b equal", "mov eax, dword ptr [esi+8]; mov edx, dword ptr [esi+12]; cmpxchg8b qword ptr [esi+8]")
add("lock inc", "lock inc dword ptr [esi+8]")
add("lock dec", "lock dec word ptr [esi+8]")
add("lock add", "lock add dword ptr [esi+8], ebx")
add("lock sub", "lock sub dword ptr [esi+8], 1")
add("lock or", "lock or byte ptr [esi+8], 4", flags=LOGIC)
add("lock xadd", "lock xadd dword ptr [esi+8], eax")
add("lock cmpxchg", "lock cmpxchg dword ptr [esi+8], edx")
add("lock bts", "lock bts dword ptr [esi+8], 3", flags="C")

# ---- conditions ----
for cc in ("o", "no", "b", "ae", "e", "ne", "be", "a", "s", "ns", "p", "np", "l", "ge", "le", "g"):
    add("set%s cmov%s j%s" % (cc, cc, cc),
        "cmp eax, ebx; set%s cl; mov ebp, 0; cmov%s ebp, edx; j%s 1f; inc edi; 1:" % (cc, cc, cc))
add("cmov r16", "cmp eax, ebx; cmovb cx, dx; cmovae bp, word ptr [esi+2]")
add("loop", "xor eax, eax; 1: inc eax; loop 1b", regs={"ecx": (1, 30)})
# AF is left out: the reference drops it across loope, hardware keeps the value cmp produced
add("loope", "xor eax, eax; 1: inc eax; cmp eax, ebx; loope 1b", flags="ZSCOP", regs={"ecx": (1, 30), "ebx": small(3)})
add("jecxz", "jecxz 1f; inc eax; 1:", regs={"ecx": small(1)})
add("jcxz", "jcxz 1f; inc eax; 1:", regs={"ecx": lambda r: r.choice((0, 1, 0x10000, 0x10001))})
add("flags survive mov", "add eax, ebx; mov ecx, 5; adc edx, 0")
add("adc chain", "add eax, ebx; adc ecx, edx; adc ebp, dword ptr [esi]")
add("sbb chain", "sub eax, ebx; sbb ecx, edx; sbb ebp, ebp")

# ---- flag register ----
add("sahf", "sahf")
add("lahf", "add eax, ebx; lahf")
add("clc stc cmc", "stc; cmc; adc eax, 0; clc; adc ebx, 0; cmc")
add("pushfd popfd", "add eax, ebx; pushfd; xor ecx, ecx; popfd; adc edx, 0")
add("pushfd value", "cmp eax, ebx; pushfd; pop ecx; and ecx, 0xcd5", flags=LOGIC)
add("pushfd DF", "std; pushfd; pop eax; and eax, 0xcd5; cld", flags=LOGIC)
add("popfd DF", "pushfd; std; popfd")
add("popfd sets DF", "pushfd; pop eax; or eax, 0x400; push eax; popfd", flags=ALL)
add("pushf16", "add eax, ebx; pushfw; xor ecx, ecx; popfw; adc edx, 0")

# ---- stack ----
add("push pop", "push eax; push 0x12345678; push -1; pop ebx; pop ecx; pop edx")
add("push mem pop mem", "push dword ptr [esi]; pop dword ptr [esi+32]")
add("push esp", "push esp; pop eax; sub eax, esp")
add("push16 pop16", "push ax; push word ptr [esi]; pop cx; pop dx")
add("push imm16", "pushw 0x1234; pop bx")
add("pushad popad", "pushad; mov eax, 1; mov ebx, 2; mov ebp, 3; popad")
add("pushad layout", "pushad; pop eax; pop ebx; pop ecx; pop edx; pop ebp; pop eax; pop ecx; pop edx")
add("enter leave", "enter 0x20, 0; mov dword ptr [ebp-4], eax; mov ecx, dword ptr [ebp-4]; leave")
add("call ret imm", "push eax; push ebx; call 1f; ret; 1: mov ecx, dword ptr [esp+4]; ret 8")
add("call pushed address", "call 1f; ret; 1: pop eax; push eax; ret")

# ---- string instructions ----
for suffix, width in (("b", 1), ("w", 2), ("d", 4)):
    for direction in ("cld", "std"):
        fix = "" if direction == "cld" else "add esi, 64; add edi, 64; "
        tail = "; cld"
        reg = {"ecx": small(12)}
        add("rep movs%s %s" % (suffix, direction), "%s%s; rep movs%s%s" % (fix, direction, suffix, tail), regs=reg)
        add("rep stos%s %s" % (suffix, direction), "%s%s; rep stos%s%s" % (fix, direction, suffix, tail), regs=reg)
        add("rep lods%s %s" % (suffix, direction), "%s%s; rep lods%s%s" % (fix, direction, suffix, tail), regs=reg)
        for prefix in ("repe", "repne"):
            add("%s cmps%s %s" % (prefix, suffix, direction), "%s%s; %s cmps%s%s" % (fix, direction, prefix, suffix, tail),
                regs=reg, data="bytes")
            add("%s scas%s %s" % (prefix, suffix, direction), "%s%s; %s scas%s%s" % (fix, direction, prefix, suffix, tail),
                regs=dict(reg, eax=lambda r: r.choice((0, 1, 0x0101, 0x01010101))), data="bytes")
    add("movs%s" % suffix, "movs%s" % suffix)
    add("stos%s" % suffix, "stos%s" % suffix)
    add("lods%s" % suffix, "lods%s" % suffix)
    add("scas%s" % suffix, "scas%s" % suffix)
    add("cmps%s" % suffix, "cmps%s" % suffix)
add("xlatb", "xlatb", regs={"ebx": 0x20000000})
add("rep movs overlap", "lea edi, [esi+1]; rep movsb", regs={"ecx": small(30)})

# ---- x87 ----
F = {"data": "f64"}
FN = {"data": "f64n"}
LOAD2 = "fld qword ptr [esi+8]; fld qword ptr [esi]; "
STORE2 = "; fstp tbyte ptr [edi]; fstp tbyte ptr [edi+16]"
for op in ("fadd", "fsub", "fsubr", "fmul", "fdiv", "fdivr"):
    add("%s st0,st1" % op, LOAD2 + "%s st, st(1)%s" % (op, STORE2), **FN)
    add("%s st1,st0" % op, LOAD2 + "%s st(1), st%s" % (op, STORE2), **FN)
    add("%sp st1" % op, LOAD2 + "%sp st(1), st; fstp tbyte ptr [edi]" % op, **FN)
    add("%s m32" % op, "fld qword ptr [esi]; %s dword ptr [esi+8]; fstp tbyte ptr [edi]" % op, data="f32n")
    add("%s m64" % op, "fld qword ptr [esi]; %s qword ptr [esi+8]; fstp tbyte ptr [edi]" % op, **FN)
    name = op[1:]
    add("fi%s m32" % name, "fld qword ptr [esi]; fi%s dword ptr [esi+0x80]; fstp tbyte ptr [edi]" % name, **FN)
    add("fi%s m16" % name, "fld qword ptr [esi]; fi%s word ptr [esi+0x80]; fstp tbyte ptr [edi]" % name, **FN)
add("precision 53", "fld qword ptr [esi]; fdiv qword ptr [esi+8]; fstp tbyte ptr [edi]", **FN)
add("precision 24", "fnstcw word ptr [edi+32]; mov word ptr [edi+34], 0x007f; fldcw word ptr [edi+34]; "
    "fld qword ptr [esi]; fdiv qword ptr [esi+8]; fstp tbyte ptr [edi]; fldcw word ptr [edi+32]", **FN)
add("precision 64", "mov word ptr [edi+34], 0x037f; fldcw word ptr [edi+34]; "
    "fld qword ptr [esi]; fdiv qword ptr [esi+8]; fstp tbyte ptr [edi]", **FN)
for name, cw in (("down", 0x067F), ("up", 0x0A7F), ("zero", 0x0E7F)):
    add("round %s" % name, "mov word ptr [edi+34], 0x%x; fldcw word ptr [edi+34]; fld qword ptr [esi]; "
        "fdiv qword ptr [esi+8]; fst qword ptr [edi]; fmul qword ptr [esi+16]; fst dword ptr [edi+8]; "
        "fistp dword ptr [edi+12]" % cw, **FN)
add("fld fst widths", "fld dword ptr [esi]; fld qword ptr [esi+8]; fld st(1); fstp qword ptr [edi]; "
    "fstp dword ptr [edi+8]; fstp tbyte ptr [edi+16]", **F)
add("fld m80", "fld tbyte ptr [esi]; fld tbyte ptr [esi+16]; fxch; fstp tbyte ptr [edi]; fstp tbyte ptr [edi+16]",
    data="f80")
add("fild fist", "fild word ptr [esi]; fild dword ptr [esi+4]; fild qword ptr [esi+8]; fistp qword ptr [edi]; "
    "fist dword ptr [edi+8]; fistp word ptr [edi+12]")
add("fistp rounding", "fld qword ptr [esi]; fist dword ptr [edi]; fist word ptr [edi+4]; fistp qword ptr [edi+8]", **F)
# in range only: the reference saturates on overflow, hardware stores the integer indefinite value
add("fisttp", "fld qword ptr [esi]; fld st; fld st; fisttp qword ptr [edi]; fisttp dword ptr [edi+8]; "
    "fisttp word ptr [edi+12]", data="f64s")
for const in ("fldz", "fld1", "fldpi", "fldln2", "fldlg2", "fldl2e", "fldl2t"):
    add(const, "mov word ptr [edi+34], 0x037f; fldcw word ptr [edi+34]; %s; fstp tbyte ptr [edi]" % const)
add("fchs fabs", "fld qword ptr [esi]; fchs; fld qword ptr [esi+8]; fabs" + STORE2, **F)
add("fsqrt", "fld qword ptr [esi]; fabs; fsqrt; fstp tbyte ptr [edi]", **FN)
add("frndint", "fld qword ptr [esi]; frndint; fstp tbyte ptr [edi]", **FN)
add("fxch st3", "fld1; fldz; fld qword ptr [esi]; fld qword ptr [esi+8]; fxch st(3); fstp qword ptr [edi]; "
    "fstp qword ptr [edi+8]; fstp qword ptr [edi+16]; fstp qword ptr [edi+24]", **F)
add("fst sti", "fldz; fld qword ptr [esi]; fst st(1)" + STORE2, **F)
for op in ("fcom", "fucom"):
    add("%s st1" % op, LOAD2 + "%s st(1); fnstsw ax; and eax, 0x4500" % op + STORE2, **F)
    add("%sp st1" % op, LOAD2 + "%sp st(1); fnstsw ax; and eax, 0x4500; fstp tbyte ptr [edi]" % op, **F)
    add("%spp" % op, LOAD2 + "%spp; fnstsw ax; and eax, 0x4500" % op, **F)
add("fcom m32", "fld qword ptr [esi]; fcom dword ptr [esi]; fnstsw ax; and eax, 0x4500; fstp st", data="f32")
add("fcomp m64", "fld qword ptr [esi]; fcomp qword ptr [esi+8]; fnstsw ax; sahf", **F)
add("ficomp", "fld qword ptr [esi]; ficomp word ptr [esi+0x80]; fnstsw word ptr [edi]; and word ptr [edi], 0x4500", **FN)
add("ftst", "fld qword ptr [esi]; ftst; fnstsw ax; and eax, 0x4500; fstp st", **F)
for op in ("fcomi", "fucomi"):      # OF, SF, AF are left out: hardware clears them (hw_fpu.c), the reference does not
    add("%s" % op, LOAD2 + "%s st, st(1)" % op + STORE2, flags="ZPC", **F)
    add("%sp" % op, LOAD2 + "%sp st, st(1); fstp tbyte ptr [edi]" % op, flags="ZPC", **F)
for cc in ("b", "e", "be", "u", "nb", "ne", "nbe", "nu"):
    add("fcmov%s" % cc, LOAD2 + "cmp eax, ebx; fcmov%s st, st(1)" % cc + STORE2, **F)
add("fxam", "fld qword ptr [esi]; fxam; fnstsw ax; and eax, 0x4700; fstp st", **F)
add("fxam empty", "fxam; fnstsw ax; and eax, 0x4500")
add("fxam zero", "fldz; fchs; fxam; fnstsw ax; and eax, 0x4700; fstp st")
# fprem and fprem1 are compared with the processor itself in hw_fpu.c: the reference computes them in double
add("fscale", "fild word ptr [esi+0x80]; fld qword ptr [esi]; fscale" + STORE2,
    data="f64n")
add("fxtract", "fld qword ptr [esi]; fxtract" + STORE2, **FN)
add("fxtract m80", "fld tbyte ptr [esi]; fxtract" + STORE2, data="f80")
# transcendental results are compared as floats: the reference and the host libraries differ in the last bits
add("fsin fcos", "fld qword ptr [esi]; fsin; fstp dword ptr [edi]; fld qword ptr [esi+8]; fcos; "
    "fstp dword ptr [edi+4]", **FN)
add("fsincos", "fld qword ptr [esi]; fsincos; fstp dword ptr [edi]; fstp dword ptr [edi+4]", **FN)
add("fptan", "fld1; fld1; faddp; fld1; fdivrp; fptan; fstp dword ptr [edi]; fstp dword ptr [edi+4]")
add("fpatan", "fld qword ptr [esi]; fld qword ptr [esi+8]; fpatan; fstp dword ptr [edi]", **FN)
# x >= 1: the reference does not pop for x <= 0, unlike the hardware
add("fyl2x", "fld qword ptr [esi]; fld qword ptr [esi+8]; fabs; fld1; faddp; fyl2x; fstp dword ptr [edi]", **FN)
add("fyl2xp1", "fld qword ptr [esi]; fld1; fld1; fld1; faddp; faddp; fld1; fdivrp; fyl2xp1; fstp dword ptr [edi]", **FN)
add("f2xm1", "fld1; fld1; faddp; fld1; fdivrp; f2xm1; fstp dword ptr [edi]")
add("fincstp fdecstp", "fld1; fldz; fincstp; fdecstp; fstp qword ptr [edi]; fstp qword ptr [edi+8]")
add("fninit", "fld1; fld1; fninit; fnstcw word ptr [edi]; fnstsw ax")
add("fnclex fwait", "fld1; fnclex; fwait; fstp qword ptr [edi]")

# ---- SSE and SSE2 ----
PS = {"data": "f32"}
PD = {"data": "f64"}
for op in ("add", "sub", "mul", "div", "min", "max"):
    for kind, data, ptr in (("ss", PS, "dword"), ("sd", PD, "qword"), ("ps", PS, "xmmword"), ("pd", PD, "xmmword")):
        add("%s%s" % (op, kind), "%s%s xmm0, xmm1" % (op, kind), **data)
        add("%s%s m" % (op, kind), "%s%s xmm2, %s ptr [esi+16]" % (op, kind, ptr), **data)
for kind, data, ptr in (("ss", PS, "dword"), ("sd", PD, "qword"), ("ps", PS, "xmmword"), ("pd", PD, "xmmword")):
    add("sqrt%s" % kind, "sqrt%s xmm0, xmm1" % kind, **data)
    add("sqrt%s m" % kind, "sqrt%s xmm2, %s ptr [esi+16]" % (kind, ptr), **data)
    for pred in ("eq", "lt", "le", "unord", "neq", "nlt", "nle", "ord"):
        add("cmp%s%s" % (pred, kind), "cmp%s%s xmm0, xmm1; cmp%s%s xmm2, xmm2" % (pred, kind, pred, kind), **data)
    add("cmp%s m" % kind, "cmpeq%s xmm0, %s ptr [esi+16]" % (kind, ptr), **data)
for op in ("comiss", "ucomiss"):
    add(op, "%s xmm0, xmm1" % op, **PS)
    add(op + " m", "%s xmm0, dword ptr [esi+16]" % op, **PS)
    add(op + " same", "%s xmm0, xmm0" % op, **PS)
for op in ("comisd", "ucomisd"):
    add(op, "%s xmm0, xmm1" % op, **PD)
    add(op + " same", "%s xmm0, xmm0" % op, **PD)
for op in ("andps", "andnps", "orps", "xorps", "andpd", "andnpd", "orpd", "xorpd"):
    add(op, "%s xmm0, xmm1; %s xmm2, xmmword ptr [esi+16]" % (op, op))
for op in ("pand", "pandn", "por", "pxor", "paddb", "paddw", "paddd", "paddq", "psubb", "psubw", "psubd", "psubq",
           "paddsb", "paddsw", "paddusb", "paddusw", "psubsb", "psubsw", "psubusb", "psubusw",
           "pcmpeqb", "pcmpeqw", "pcmpeqd", "pcmpgtb", "pcmpgtw", "pcmpgtd",
           "pmullw", "pmulhw", "pmulhuw", "pmuludq", "pmaddwd", "pavgb", "pavgw", "psadbw",
           "pminub", "pmaxub", "pminsw", "pmaxsw", "packsswb", "packssdw", "packuswb",
           "punpcklbw", "punpcklwd", "punpckldq", "punpcklqdq", "punpckhbw", "punpckhwd", "punpckhdq", "punpckhqdq",
           "unpcklps", "unpckhps", "unpcklpd", "unpckhpd", "movss", "movsd"):
    if op in ("movss", "movsd"):
        add(op + " r,r", "%s xmm0, xmm1" % op)
        continue
    add(op, "%s xmm0, xmm1; %s xmm2, xmm2" % (op, op))
    add(op + " m", "%s xmm3, xmmword ptr [esi+16]" % op)
for op in ("psllw", "pslld", "psllq", "psrlw", "psrld", "psrlq", "psraw", "psrad"):
    add(op + " imm", "%s xmm0, 3; %s xmm1, 70" % (op, op))
    add(op + " r", "movd xmm1, eax; %s xmm0, xmm1" % op, regs={"eax": small(70)})
    add(op + " m", "%s xmm0, xmmword ptr [esi+16]" % op)
add("pslldq psrldq", "pslldq xmm0, 5; psrldq xmm1, 11; pslldq xmm2, 17; psrldq xmm3, 0")
for op in ("shufps", "shufpd"):
    add(op, "%s xmm0, xmm1, 0x1b; %s xmm2, xmmword ptr [esi+16], 0x72; %s xmm3, xmm3, 1" % (op, op, op))
for op in ("pshufd", "pshuflw", "pshufhw"):
    add(op, "%s xmm0, xmm1, 0x1b; %s xmm2, xmmword ptr [esi+16], 0x72; %s xmm3, xmm3, 0x4e" % (op, op, op))
for op in ("movaps", "movapd", "movups", "movupd", "movdqa", "movdqu"):
    add(op, "%s xmm0, xmm1; %s xmm2, xmmword ptr [esi+16]; %s xmmword ptr [edi], xmm3" % (op, op, op))
add("movss", "movss xmm0, dword ptr [esi+4]; movss dword ptr [edi], xmm1")
add("movsd mem", "movsd xmm0, qword ptr [esi+8]; movsd qword ptr [edi], xmm1")
add("movd", "movd xmm0, eax; movd xmm1, dword ptr [esi]; movd ebx, xmm2; movd dword ptr [edi], xmm3")
add("movq", "movq xmm0, xmm1; movq xmm2, qword ptr [esi+8]; movq qword ptr [edi], xmm3")
add("movlps movhps", "movlps xmm0, qword ptr [esi+8]; movhps xmm1, qword ptr [esi+16]; movlps qword ptr [edi], xmm2; "
    "movhps qword ptr [edi+8], xmm3")
add("movlpd movhpd", "movlpd xmm0, qword ptr [esi+8]; movhpd xmm1, qword ptr [esi+16]; movlpd qword ptr [edi], xmm2; "
    "movhpd qword ptr [edi+8], xmm3")
add("movlhps movhlps", "movlhps xmm0, xmm1; movhlps xmm2, xmm3")
add("movnt", "movntps xmmword ptr [edi], xmm0; movntpd xmmword ptr [edi+16], xmm1; movntdq xmmword ptr [edi+32], xmm2; "
    "movnti dword ptr [edi+48], eax; sfence")
add("prefetch fences", "prefetchnta byte ptr [esi]; prefetcht0 byte ptr [esi]; prefetcht1 byte ptr [esi]; "
    "prefetcht2 byte ptr [esi]; lfence; mfence; sfence; pause")
add("movmskps pd", "movmskps eax, xmm0; movmskpd ebx, xmm1; pmovmskb ecx, xmm2")
add("pextrw pinsrw", "pextrw eax, xmm0, 5; pinsrw xmm1, ebx, 3; pinsrw xmm2, word ptr [esi+2], 7")
add("cvtsi2ss", "cvtsi2ss xmm0, eax; cvtsi2ss xmm1, dword ptr [esi]")
add("cvtsi2sd", "cvtsi2sd xmm0, eax; cvtsi2sd xmm1, dword ptr [esi]")
add("cvtss2si", "cvtss2si eax, xmm0; cvttss2si ebx, xmm1; cvtss2si ecx, dword ptr [esi]; cvttss2si edx, dword ptr [esi+4]", **PS)
add("cvtsd2si", "cvtsd2si eax, xmm0; cvttsd2si ebx, xmm1; cvtsd2si ecx, qword ptr [esi]; cvttsd2si edx, qword ptr [esi+8]", **PD)
add("cvtss2sd", "cvtss2sd xmm0, xmm1; cvtss2sd xmm2, dword ptr [esi]", **PS)
add("cvtsd2ss", "cvtsd2ss xmm0, xmm1; cvtsd2ss xmm2, qword ptr [esi]", **PD)
add("cvtps2pd", "cvtps2pd xmm0, xmm1; cvtps2pd xmm2, qword ptr [esi]", **PS)
add("cvtpd2ps", "cvtpd2ps xmm0, xmm1; cvtpd2ps xmm2, xmmword ptr [esi]", **PD)
add("cvtdq2ps", "cvtdq2ps xmm0, xmm1; cvtdq2ps xmm2, xmmword ptr [esi]")
add("cvtdq2pd", "cvtdq2pd xmm0, xmm1; cvtdq2pd xmm2, qword ptr [esi]")
add("cvtps2dq", "cvtps2dq xmm0, xmm1; cvttps2dq xmm2, xmmword ptr [esi]", **PS)
add("cvtpd2dq", "cvtpd2dq xmm0, xmm1; cvttpd2dq xmm2, xmmword ptr [esi]", **PD)
add("mxcsr round", "mov dword ptr [edi+32], 0x7f80; ldmxcsr dword ptr [edi+32]; divsd xmm0, xmm1; divss xmm2, xmm3; "
    "cvtsd2si eax, xmm4; stmxcsr dword ptr [edi+36]; and dword ptr [edi+36], 0xffc0", **PD)
add("sd precision under x87 24", "mov word ptr [edi+34], 0x007f; fldcw word ptr [edi+34]; divsd xmm0, xmm1; "
    "mulsd xmm2, xmm3", **PD)
