#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>
typedef struct GuiImage { int w, h; unsigned int *px; } GuiImage;
typedef struct { int x0, y0, x1, y1; } GuiRect;
typedef struct { GuiRect clip; int w, h, mod; unsigned m[4]; unsigned *px; } Canvas;
#include "inflate.c"
static char *gui_strdup(const char *s) { size_t n = strlen(s) + 1; char *p = (char *)malloc(n); memcpy(p, s, n); return p; }
static GuiRect rect_make(int x0, int y0, int x1, int y1) { GuiRect r = {x0, y0, x1, y1}; return r; }
static int rw(GuiRect r) { return r.x1 - r.x0; }
static int rh(GuiRect r) { return r.y1 - r.y0; }
static GuiRect rect_and(GuiRect a, GuiRect b) {
	GuiRect r = {a.x0 > b.x0 ? a.x0 : b.x0, a.y0 > b.y0 ? a.y0 : b.y0, a.x1 < b.x1 ? a.x1 : b.x1, a.y1 < b.y1 ? a.y1 : b.y1};
	if (r.x1 < r.x0) r.x1 = r.x0;
	if (r.y1 < r.y0) r.y1 = r.y0;
	return r;
}
static GuiRect cv_bounds(Canvas *c) { return rect_and(c->clip, rect_make(0, 0, c->w, c->h)); }
static unsigned blend(unsigned dst, unsigned src) {
	unsigned sa = src >> 24, ia = 255 - sa;
	if (sa == 255) return src;
	if (sa == 0) return dst;
	return (((src >> 24 & 255) + ((dst >> 24 & 255) * ia + 127) / 255) << 24) | ((((src >> 16 & 255) + ((dst >> 16 & 255) * ia + 127) / 255)) << 16) | ((((src >> 8 & 255) + ((dst >> 8 & 255) * ia + 127) / 255)) << 8) | (((src & 255) + ((dst & 255) * ia + 127) / 255));
}
static unsigned cv_modp(const Canvas *c, unsigned p) {
	unsigned a = c->m[3];
	if (!c->mod) return p;
	return (((p >> 24 & 255) * a >> 8) << 24) | (((p >> 16 & 255) * c->m[0] * a >> 16) << 16) | (((p >> 8 & 255) * c->m[1] * a >> 16) << 8) | ((p & 255) * c->m[2] * a >> 16);
}
static GuiImage *gdip_decode(const unsigned char *data, size_t len) { return NULL; }
#ifndef FL_HOST_TEXT
static void *font_get(const char *face, int size, const char *style) { return NULL; }
static void text_font(void *f) {}
static int text_width8(const char *t, int n) { return n * 7; }
static void cv_text(Canvas *c, const char *t, int n, int x, int y, unsigned col) {}
#endif
