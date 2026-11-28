/* x87 helpers of runtime/rt.c against the real FPU of the machine running the test. Unicorn computes fprem and
 * fprem1 in double precision and keeps OF/SF/AF across fcomi, so the processor is the reference here. The inline
 * assembly executes the instructions under test; nothing in the runtime or the lifted code uses it.
 * Built and run by lift_conformance.py. */
#include "rt.h"
const FnEnt fn_table[] = {{0, 0}};
const unsigned fn_count = 0;
const LandEnt land_table[] = {{0, 0}};
const unsigned land_count = 0;
u32 rt_tls_start, rt_tls_end, rt_tls_zero, rt_tls_index_addr;

static u64 seed = 0x9E3779B97F4A7C15ull;
static u64 rnd(void) { seed ^= seed << 13; seed ^= seed >> 7; seed ^= seed << 17; return seed; }

static long double make(int kind)
{
    unsigned char b[12] = {0};
    u64 m = rnd() | (1ull << 63);
    int span = kind == 2 ? 200 : 20;
    u16 e = (u16)((rnd() & 0x8000) | (16383 + (int)(rnd() % (2 * span + 1)) - span));
    if (kind == 0) m &= ~0x7FFull;                                  /* a double */
    if (kind == 3) return (long double)((int)(rnd() % 47) - 23);    /* small integers: ties, zero */
    memcpy(b, &m, 8);
    memcpy(b + 8, &e, 2);
    long double v;
    memcpy(&v, b, sizeof v);
    return v;
}

static int same(long double a, long double b) { return !memcmp(&a, &b, 10); }

static void native_prem(long double x, long double y, int ieee, long double *out, u16 *sw)
{
    u16 s;
    long double r;
    if (ieee)
        __asm__ volatile("1: fprem1; fnstsw %%ax; testw $0x400, %%ax; jnz 1b" : "=t"(r), "=a"(s) : "0"(x), "u"(y) : "cc");
    else
        __asm__ volatile("1: fprem; fnstsw %%ax; testw $0x400, %%ax; jnz 1b" : "=t"(r), "=a"(s) : "0"(x), "u"(y) : "cc");
    *out = r;
    *sw = s & 0x4700;
}

int main(void)
{
    int bad = 0, total = 0;
    static const u16 cws[] = { 0x027F, 0x037F, 0x007F, 0x0E7F };
    for (int op = 0; op < 2; ++op)
        for (int i = 0; i < 200000; ++i) {
            int kind = i & 3;
            long double x = make(kind), y = make(kind), want;
            u16 sw;
            if (y == 0) continue;
            rt_fpu_reset();
            rt_set_fcw(cws[(i >> 2) & 3]);
            native_prem(x, y, op, &want, &sw);
            ST(0) = 0; FPUSH(y); FPUSH(x);
            fx_prem(op);
            ++total;
            if (!same(ST(0), want) || (fsw & 0x4700) != sw) {
                if (bad++ < 8)
                    printf("fprem%d kind %d x=%.21Lg y=%.21Lg got %.21Lg sw %04x want %.21Lg sw %04x\n",
                           op, kind, x, y, ST(0), fsw & 0x4700, want, sw);
            }
        }
    printf("fprem/fprem1: %d of %d differ from hardware\n", bad, total);
    int bx = 0;
    for (int i = 0; i < 100000; ++i) {
        long double x = make(i & 3), e, m;
        rt_fpu_reset();
        __asm__ volatile("fxtract" : "=t"(m), "=u"(e) : "0"(x));
        FPUSH(x);
        fx_xtract();
        if (!same(ST(0), m) || !same(ST(1), e)) ++bx;
    }
    printf("fxtract: %d of 100000 differ from hardware\n", bx);
    int bc = 0;
    long double specials[] = { 0.0L, -0.0L, 1.0L, -1.0L, __builtin_infl(), -__builtin_infl(), __builtin_nanl(""), 3.5L };
    for (int i = 0; i < 8; ++i)
        for (int j = 0; j < 8; ++j) {
            unsigned f;
            rt_fpu_reset();
            __asm__ volatile("pushl $0xad7; popfl; fucomi %%st(1), %%st; pushfl; popl %0"
                             : "=r"(f) : "t"(specials[i]), "u"(specials[j]) : "cc", "memory");
            fx_comi(specials[i], specials[j]);
            unsigned mine = fC | (fP << 2) | (fA << 4) | (fZ << 6) | (fS << 7) | (fO << 11);
            if (mine != (f & 0x8D5)) ++bc;
        }
    printf("fcomi flags: %d of 64 differ from hardware\n", bc);
    return bad || bx || bc;
}
