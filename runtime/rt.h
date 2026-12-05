/* rt.h: runtime model shared by all lifted functions (see lift.py). 32-bit build: a guest address is a host pointer. */
#ifndef RT_H
#define RT_H
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <emmintrin.h>               /* lifted SSE code calls the intrinsic of each instruction (wasm: -msimd128 -msse2) */

typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef uint64_t u64;
typedef int8_t i8; typedef int16_t i16; typedef int32_t i32; typedef int64_t i64;

/* recomp links no API/override implementation. Give its fallbacks ordinary
 * definitions: PE/COFF weak externals do not satisfy other objects' strong
 * references. Client and calltest builds still allow the real overrides. */
#if defined(SS_RECOMP_DRIVER)
#define RT_FALLBACK
#else
#define RT_FALLBACK __attribute__((weak))
#endif

extern u32 r_eax, r_ecx, r_edx, r_ebx, r_esp, r_ebp, r_esi, r_edi;
extern u32 fZ, fS, fC, fO, fP, fA;              /* the guest's EFLAGS bits: shared by every lifted function like the registers */
extern long double fpr[8];
extern int ftop;
extern u16 fsw, fcw;
extern u8 fpu_used;                              /* the x87 tag word: bit n is set while physical register n holds a value */

extern u32 rt_teb;
#define TEB rt_teb
#define R8(a)  (*(u8 *)(uintptr_t)(a))
#define R16(a) (*(u16 *)(uintptr_t)(a))
#define R32(a) (*(u32 *)(uintptr_t)(a))
#define R64(a) (*(u64 *)(uintptr_t)(a))
#define W64(a, v) (*(u64 *)(uintptr_t)(a) = (u64)(v))
#define W8(a, v)  (*(u8 *)(uintptr_t)(a) = (u8)(v))
#define W16(a, v) (*(u16 *)(uintptr_t)(a) = (u16)(v))
extern u32 rt_watch_lo, rt_watch_hi;                 /* debugging: report 32-bit writes into [lo, hi) (build with -DRT_WATCH) */
void rt_watch_hit(u32 addr, u32 value, const char *fn);
#ifdef RT_WATCH
#define W32(a, v) do { u32 w_a_ = (u32)(a), w_v_ = (u32)(v); if (w_a_ - rt_watch_lo < rt_watch_hi - rt_watch_lo) rt_watch_hit(w_a_, w_v_, __func__); *(u32 *)(uintptr_t)w_a_ = w_v_; } while (0)
#else
#define W32(a, v) (*(u32 *)(uintptr_t)(a) = (u32)(v))
#endif
#define R_F32(a) ((long double)*(float *)(uintptr_t)(a))
#define R_F64(a) ((long double)*(double *)(uintptr_t)(a))
#define W_F32(a, v) (*(float *)(uintptr_t)(a) = (float)(v))
#define W_F64(a, v) (*(double *)(uintptr_t)(a) = (v))
long double rt_r_f80(u32 a);
void rt_w_f80(u32 a, long double v);
#define R_F80(a) rt_r_f80(a)
#define W_F80(a, v) rt_w_f80((a), (v))

#define ST(i) fpr[(ftop + (i)) & 7]
#define FTAG(i) (fpu_used |= (u8)(1u << ((ftop + (i)) & 7)))
#define FFREE(i) (fpu_used &= (u8)~(1u << ((ftop + (i)) & 7)))
#define FPUSH(x) do { long double fpv_ = (x); ftop = (ftop - 1) & 7; fpr[ftop] = fpv_; FTAG(0); } while (0)
#define FPOP() (FFREE(0), ftop = (ftop + 1) & 7)

/* The guest's x87 control word (precision, rounding) and MXCSR (rounding, flush-to-zero) are loaded into the host
 * unit as well, so host arithmetic rounds the way the original did. Exceptions stay masked in the host. wasm has
 * neither unit: there the values are only stored. */
#define SS_FPU_SYNC 1
void rt_set_fcw(u16 v);                          /* the guest's fldcw / fninit */
void rt_set_mxcsr(u32 v);                        /* the guest's ldmxcsr */
void rt_fpu_apply(void);                         /* load fcw and mxcsr into the calling thread (after a context switch) */
void rt_fpu_reset(void);                         /* the state of a new Windows thread: empty stack, 53-bit precision */
u64 rt_fpu_host(void);                           /* the calling thread's control state, in guest layout (mxcsr << 32 | cw) */
void rt_fpu_host_restore(u64 state);             /* put that state back into the host unit only */
void rt_fpu_adopt(u64 state);                    /* take over control changes a host DLL made (_controlfp) */

long double fx_rint(long double v);
i16 fx_int16(long double v);
i32 fx_int32(long double v);
i64 fx_int64(long double v);
i16 fx_trunc16(long double v);                   /* fisttp */
i32 fx_trunc32(long double v);
i64 fx_trunc64(long double v);
void fx_comi(long double a, long double b);      /* fcomi/fucomi: the result goes to fZ, fP, fC */
void fx_prem(int ieee);                          /* fprem (0) and fprem1 (1) */
void fx_scale(void);
void fx_xtract(void);
void fx_xam(void);
int fx_trig_range(long double v);                /* fsin and friends: 0 (and C2 set) when the operand is out of range */
void fx_compare(long double a, long double b);
double fx_rint_mx(double v);
void fx_bcd_store(u32 addr, long double v);
u16 fx_sw(void);

__attribute__((noreturn)) void rt_unsup(u32 addr, const char *msg);
#define UNSUP(a, msg) rt_unsup((a), (msg))
void call_ind(u32 target);
void jmp_ind(u32 target);                       /* indirect jmp: a landing resumes its owner, otherwise a tail call */
int rt_is_thunk(u32 target);                    /* Delphi MakeObjectInstance thunk (guest heap): E8 rel32 / 59 E9 rel32 */

/* Delphi exception landings: try/except pushes {next, handler, ebp} on fs:[0]; the RTL unwinds and
 * jumps into the middle of the function that owns the frame. The generator wraps that function: the
 * wrapper records itself here and setjmps; jmp_ind finds the innermost active owner and longjmps. */
/* The compiler builtins where they exist; emcc has none, so wasm uses the C library's setjmp. */
#if defined(__EMSCRIPTEN__)
#include <setjmp.h>
typedef jmp_buf rt_land_buf;
#define RT_LAND_SETJMP(b) setjmp(b)
#define RT_LAND_LONGJMP(b) longjmp((b), 1)
#else
typedef void *rt_land_buf[5];
#define RT_LAND_SETJMP(b) __builtin_setjmp(b)
#define RT_LAND_LONGJMP(b) __builtin_longjmp((b), 1)
#endif
typedef struct LandRec {
    rt_land_buf jb;
    struct LandRec *prev;
    u32 owner;
    u32 esp;
} LandRec;
typedef struct { u32 addr; u32 owner; } LandEnt;
extern const LandEnt land_table[];
extern const unsigned land_count;
extern __thread u32 rt_land_target;              /* per thread: every guest thread unwinds its own frames */
extern __thread LandRec *rt_land_top;
void rt_land_enter(LandRec *r, u32 owner);
void rt_land_leave(LandRec *r);
void rt_reraise(void);
u32 gcall(u32 addr, u32 ecx_value, int cdecl_, int n, ...);   /* api.c: call the guest function at addr from native code; ecx for a thiscall, cdecl_ = 1 when the caller removes the n 32-bit arguments; returns eax.
                                                                  Declared here and not in api.h, which includes <windows.h> on Windows: the host bridges (src/host) must not. */
extern const char *rt_last_api;                 /* crash reports: the last import dispatched */

typedef struct { u32 addr; void (*fn)(void); } FnEnt;
extern const FnEnt fn_table[];
extern const unsigned fn_count;
void rt_shadow_dump(void);                           /* crash report: the guest call stack of a profile build */
void rt_prof_dump(void);                             /* prints the per-function call counts of a profile build; does nothing otherwise */
#ifdef RT_PROFILE
void rt_prof(u32 addr);                              /* debugging: log every function the first time it runs (build with -DRT_PROFILE) */
u32 rt_fn_addr(const void *f);                       /* the guest address of a function given the function (or the address itself) */
#define FN_ENTER(a) rt_prof(rt_fn_addr((const void *)(a)))
void rt_bb(u32 addr);                                 /* debugging: RECOMP_BBLOG=lo-hi (hex) prints every labelled block reached in that address range */
#define BB(a) rt_bb(a)
void rt_fn_ret(u32 fea);                             /* debugging: RECOMP_RETLOG=hex,hex prints eax when those functions return */
#define FN_RET(a) rt_fn_ret(rt_fn_addr((const void *)(a)))
#else
#define FN_ENTER(a) ((void)0)
#define BB(a) ((void)0)
#define FN_RET(a) ((void)0)
#endif
extern u32 rt_eflags_extra;
extern int rt_df;                                    /* direction flag */
void rt_cpuid(u32 leaf, u32 sub, u32 *a, u32 *b, u32 *c, u32 *d);
u64 rt_rdtsc(void);
typedef union { u8 b[16]; u16 w[8]; u32 d[4]; u64 q[2]; double f[2]; } XMM;
extern XMM xmm[8];
extern u32 mxcsr;
#define XPS(x) _mm_loadu_ps((const float *)&(x))
#define XPD(x) _mm_loadu_pd((const double *)&(x))
#define XSI(x) _mm_loadu_si128((const __m128i *)&(x))
#define SPS(x, v) _mm_storeu_ps((float *)&(x), (v))
#define SPD(x, v) _mm_storeu_pd((double *)&(x), (v))
#define SSI(x, v) _mm_storeu_si128((__m128i *)&(x), (v))
/* float to integer in the MXCSR rounding mode.  wasm has no MXCSR, so its intrinsics cannot follow ldmxcsr. */
#if defined(__EMSCRIPTEN__)
static inline int rt_round_si32(double v)
{
    double r = fx_rint_mx(v);
    return (r >= -2147483648.0 && r < 2147483648.0) ? (int)r : (int)0x80000000u;
}
#define RT_CVTSS_SI32(x) rt_round_si32(_mm_cvtss_f32(x))
#define RT_CVTSD_SI32(x) rt_round_si32(_mm_cvtsd_f64(x))
#else
#define RT_CVTSS_SI32(x) _mm_cvtss_si32(x)
#define RT_CVTSD_SI32(x) _mm_cvtsd_si32(x)
#endif
#endif
