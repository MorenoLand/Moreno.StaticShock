/* Mark and sweep of script objects, run between ticks when no script is on the stack. Roots are found conservatively: every writable section of the image, this thread's stack and every busy heap block except the objects and their property arrays. Included by flash.c. */
#include <winnt.h>
typedef struct { uintptr_t k; int v; } GcEnt;
static GcEnt *gc_tab;
static size_t gc_mask;
static AvObj **gc_obj;
static unsigned char *gc_mark_bits;
static int *gc_todo, gc_ntodo;
static int gc_live;

static void *gc_pages(size_t n) { return VirtualAlloc(NULL, n ? n : 1, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE); }

static GcEnt *gc_slot(uintptr_t k) {
	size_t i = (size_t)((k >> 4) * 0x9E3779B97F4A7C15ULL >> 20) & gc_mask;
	while (gc_tab[i].k && gc_tab[i].k != k) i = (i + 1) & gc_mask;
	return &gc_tab[i];
}

static void gc_scan(const void *at, size_t bytes, uintptr_t lo, uintptr_t hi) {
	const uintptr_t *w = (const uintptr_t *)(((uintptr_t)at + 7) & ~(uintptr_t)7), *e = (const uintptr_t *)(((uintptr_t)at + bytes) & ~(uintptr_t)7);
	for (; w < e; w++) {
		GcEnt *s;
		if (*w < lo || *w > hi) continue;
		s = gc_slot(*w);
		if (s->k && s->v >= 0 && !gc_mark_bits[s->v]) gc_mark_bits[s->v] = 1, gc_todo[gc_ntodo++] = s->v;
	}
}

static void av_gc(FlPlayer *p) {
	int n = 0, i = 0;
	size_t cap = 1024;
	uintptr_t lo = ~(uintptr_t)0, hi = 0;
	HANDLE heaps[64];
	DWORD nheaps;
	IMAGE_NT_HEADERS *nt;
	IMAGE_SECTION_HEADER *sec;
	unsigned char *base = (unsigned char *)GetModuleHandleA(NULL);
	AvObj **link;
	volatile uintptr_t here = 0;
	for (AvObj *o = p->objs; o; o = o->next) n++;
	while (cap < (size_t)n * 4) cap <<= 1;
	gc_mask = cap - 1;
	gc_tab = (GcEnt *)gc_pages(cap * sizeof *gc_tab);
	gc_obj = (AvObj **)gc_pages((size_t)n * sizeof *gc_obj);
	gc_mark_bits = (unsigned char *)gc_pages((size_t)n);
	gc_todo = (int *)gc_pages((size_t)n * sizeof *gc_todo);
	gc_ntodo = 0;
	if (!gc_tab || !gc_obj || !gc_mark_bits || !gc_todo) {
		if (gc_tab) VirtualFree(gc_tab, 0, MEM_RELEASE);
		if (gc_obj) VirtualFree(gc_obj, 0, MEM_RELEASE);
		if (gc_mark_bits) VirtualFree(gc_mark_bits, 0, MEM_RELEASE);
		if (gc_todo) VirtualFree(gc_todo, 0, MEM_RELEASE);
		return;
	}
	for (AvObj *o = p->objs; o; o = o->next, i++) {
		GcEnt *s = gc_slot((uintptr_t)o);
		s->k = (uintptr_t)o, s->v = i, gc_obj[i] = o;
		if ((uintptr_t)o < lo) lo = (uintptr_t)o;
		if ((uintptr_t)o > hi) hi = (uintptr_t)o;
	}
	for (i = 0; i < n; i++)
		if (gc_obj[i]->p) {
			GcEnt *s = gc_slot((uintptr_t)gc_obj[i]->p);
			s->k = (uintptr_t)gc_obj[i]->p, s->v = -1;
		}
	for (i = 0; i < n; i++)
		if (gc_obj[i]->clip || gc_obj[i]->stream || gc_obj[i]->bmp || gc_obj[i]->soundClip) gc_mark_bits[i] = 1, gc_todo[gc_ntodo++] = i;
	nt = (IMAGE_NT_HEADERS *)(base + ((IMAGE_DOS_HEADER *)base)->e_lfanew);
	sec = IMAGE_FIRST_SECTION(nt);
	for (i = 0; i < nt->FileHeader.NumberOfSections; i++)
		if (sec[i].Characteristics & IMAGE_SCN_MEM_WRITE) gc_scan(base + sec[i].VirtualAddress, sec[i].Misc.VirtualSize, lo, hi);
	gc_scan((const void *)&here, (size_t)((char *)((NT_TIB *)NtCurrentTeb())->StackBase - (char *)&here), lo, hi);
	nheaps = GetProcessHeaps(64, heaps);
	for (DWORD h = 0; h < nheaps && h < 64; h++) {
		PROCESS_HEAP_ENTRY en;
		memset(&en, 0, sizeof en);
		HeapLock(heaps[h]);
		while (HeapWalk(heaps[h], &en))
			if ((en.wFlags & PROCESS_HEAP_ENTRY_BUSY) && !gc_slot((uintptr_t)en.lpData)->k) gc_scan(en.lpData, en.cbData, lo, hi);
		HeapUnlock(heaps[h]);
	}
	while (gc_ntodo) {
		AvObj *o = gc_obj[gc_todo[--gc_ntodo]];
		size_t at = offsetof(AvObj, next);
		gc_scan(o, at, lo, hi);
		gc_scan((char *)o + at + sizeof o->next, sizeof *o - at - sizeof o->next, lo, hi);
		if (o->p) gc_scan(o->p, (size_t)o->np * sizeof(AvProp), lo, hi);
	}
	gc_live = 0;
	for (link = &p->objs, i = 0; *link; i++) {
		AvObj *o = *link;
		if (gc_mark_bits[i]) {
			link = &o->next, gc_live++;
			continue;
		}
		*link = o->next;
		for (int k = 0; k < o->np; k++) free(o->p[k].name), av_drop(&o->p[k].v);
		for (int k = 0; k < o->nparams; k++) free(o->params[k]);
		free(o->p), free(o->params), free(o->paramRegs), free(o->native), free(o);
	}
	if (getenv("FLASH_GCLOG")) fprintf(stderr, "gc %d -> %d\n", n, gc_live);
	VirtualFree(gc_tab, 0, MEM_RELEASE), VirtualFree(gc_obj, 0, MEM_RELEASE), VirtualFree(gc_mark_bits, 0, MEM_RELEASE), VirtualFree(gc_todo, 0, MEM_RELEASE);
}
