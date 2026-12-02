#define FL_HOST_TEXT 1
#include "host.h"
static HDC tdc;
static HFONT tcur;
static void *font_get(const char *face, int size, const char *style) {
	static struct { char key[96]; HFONT f; } cache[48];
	static int n;
	char key[96];
	snprintf(key, sizeof key, "%s|%d|%s", face && *face ? face : "Arial", size, style);
	for (int i = 0; i < n; i++) if (!strcmp(cache[i].key, key)) return cache[i].f;
	if (n == 48) return cache[0].f;
	strcpy(cache[n].key, key);
	cache[n].f = CreateFontA(-size, 0, 0, 0, strchr(style, 'b') ? 700 : 400, strchr(style, 'i') != NULL, 0, 0, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH, face && *face ? face : "Arial");
	return cache[n++].f;
}
static void text_font(void *f) {
	if (!tdc) tdc = CreateCompatibleDC(NULL);
	tcur = (HFONT)f;
	if (f) SelectObject(tdc, tcur);
}
static int text_width8(const char *t, int n) {
	SIZE sz;
	if (!tdc) tdc = CreateCompatibleDC(NULL);
	return GetTextExtentPoint32A(tdc, t, n, &sz) ? (int)sz.cx : n * 7;
}
static void cv_text(Canvas *c, const char *t, int n, int x, int y, unsigned col) {
	SIZE sz;
	BITMAPINFO bi;
	unsigned *bits = NULL;
	HBITMAP bm, old;
	if (!tdc || !tcur || !GetTextExtentPoint32A(tdc, t, n, &sz) || sz.cx <= 0 || sz.cy <= 0) return;
	memset(&bi, 0, sizeof bi);
	bi.bmiHeader.biSize = sizeof bi.bmiHeader, bi.bmiHeader.biWidth = sz.cx, bi.bmiHeader.biHeight = -sz.cy, bi.bmiHeader.biPlanes = 1, bi.bmiHeader.biBitCount = 32, bi.bmiHeader.biCompression = BI_RGB;
	bm = CreateDIBSection(tdc, &bi, DIB_RGB_COLORS, (void **)&bits, NULL, 0);
	if (!bm) return;
	old = (HBITMAP)SelectObject(tdc, bm);
	SetBkMode(tdc, TRANSPARENT), SetTextColor(tdc, RGB(255, 255, 255));
	TextOutA(tdc, 0, 0, t, n);
	GdiFlush();
	for (int j = 0; j < sz.cy; j++) for (int i = 0; i < sz.cx; i++) {
		int X = x + i, Y = y + j;
		unsigned v = bits[j * sz.cx + i], a = (v >> 8 & 255) * (col >> 24) / 255, src;
		if (!a || X < c->clip.x0 || Y < c->clip.y0 || X >= c->clip.x1 || Y >= c->clip.y1 || X >= c->w || Y >= c->h || X < 0 || Y < 0) continue;
		src = a << 24 | ((col >> 16 & 255) * a / 255) << 16 | ((col >> 8 & 255) * a / 255) << 8 | (col & 255) * a / 255;
		c->px[(size_t)Y * c->w + X] = blend(c->px[(size_t)Y * c->w + X], src);
	}
	SelectObject(tdc, old);
	DeleteObject(bm);
	SelectObject(tdc, tcur);
}
#include "flash.c"
#if defined(FL_EMBED_SWF) && !defined(FL_SNAP_C)
#include FL_EMBED_SWF
#endif
#ifndef FL_TITLE
#define FL_TITLE "Flash"
#endif
static FlPlayer *pl;
static Canvas cv;
static BITMAPINFO bmi;
static CRITICAL_SECTION lock;
static HWND hw;
static volatile int running = 1;
static void cv_size(int w, int h) {
	free(cv.px);
	memset(&cv, 0, sizeof cv);
	cv.w = w > 0 ? w : 1, cv.h = h > 0 ? h : 1;
	cv.px = (unsigned *)malloc((size_t)cv.w * cv.h * 4);
	memset(cv.px, 255, (size_t)cv.w * cv.h * 4);
	cv.clip = rect_make(0, 0, cv.w, cv.h);
	memset(&bmi, 0, sizeof bmi);
	bmi.bmiHeader.biSize = sizeof bmi.bmiHeader, bmi.bmiHeader.biWidth = cv.w, bmi.bmiHeader.biHeight = -cv.h, bmi.bmiHeader.biPlanes = 1, bmi.bmiHeader.biBitCount = 32, bmi.bmiHeader.biCompression = BI_RGB;
}
static LRESULT CALLBACK wnd(HWND h, UINT m, WPARAM w, LPARAM l) {
	int x = (short)LOWORD(l), y = (short)HIWORD(l);
	switch (m) {
	case WM_SIZE: if (w != SIZE_MINIMIZED) EnterCriticalSection(&lock), cv_size(LOWORD(l), HIWORD(l)), LeaveCriticalSection(&lock); return 0;
	case WM_ERASEBKGND: return 1;
	case WM_PAINT: {
		PAINTSTRUCT ps;
		HDC dc = BeginPaint(h, &ps);
		EnterCriticalSection(&lock);
		SetDIBitsToDevice(dc, 0, 0, cv.w, cv.h, 0, 0, 0, cv.h, cv.px, &bmi, DIB_RGB_COLORS);
		LeaveCriticalSection(&lock);
		EndPaint(h, &ps);
		return 0;
	}
	case WM_MOUSEMOVE: EnterCriticalSection(&lock), flash_player_mouse(pl, 0, x, y), LeaveCriticalSection(&lock); return 0;
	case WM_LBUTTONDOWN: SetCapture(h); EnterCriticalSection(&lock), flash_player_mouse(pl, 1, x, y), LeaveCriticalSection(&lock); return 0;
	case WM_LBUTTONUP: ReleaseCapture(); EnterCriticalSection(&lock), flash_player_mouse(pl, 2, x, y), LeaveCriticalSection(&lock); return 0;
	case WM_DESTROY: running = 0; PostQuitMessage(0); return 0;
	}
	return DefWindowProcA(h, m, w, l);
}
static DWORD WINAPI worker(LPVOID arg) {
	ULONGLONG t0 = GetTickCount64(), lastDraw = 0;
	while (running) {
		ULONGLONG now = GetTickCount64() - t0;
		long long before;
		int drew = 0;
		EnterCriticalSection(&lock);
		before = pl->last;
		flash_player_tick(pl, 1000 + (long long)now, 1);
		if (pl->last != before || now - lastDraw >= 33) {
			for (size_t i = 0, e = (size_t)cv.w * cv.h; i < e; i++) cv.px[i] = 0xFFFFFFFFu;
			flash_player_draw(pl, &cv, cv.clip);
			lastDraw = now, drew = 1;
		}
		LeaveCriticalSection(&lock);
		if (drew) InvalidateRect(hw, NULL, FALSE);
		else Sleep(1);
	}
	return 0;
}
int WINAPI WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmd, int show) {
	const unsigned char *buf = NULL;
	size_t n = 0;
	unsigned char *file = NULL;
	WNDCLASSA wc;
	RECT rc;
	MSG msg;
	HANDLE th;
	int w, h;
#ifdef FL_SNAP_C
	buf = NULL, n = 0;
#elif defined(FL_EMBED_SWF)
	buf = fl_embed_swf, n = sizeof fl_embed_swf;
#else
	{
		FILE *f = __argc > 1 ? fopen(__argv[1], "rb") : NULL;
		if (!f) return MessageBoxA(NULL, "usage: player movie.swf", FL_TITLE, MB_OK), 2;
		fseek(f, 0, SEEK_END), n = (size_t)ftell(f), fseek(f, 0, SEEK_SET);
		file = (unsigned char *)malloc(n);
		if (fread(file, 1, n, f) != n) return 2;
		fclose(f), buf = file;
	}
#endif
	InitializeCriticalSection(&lock);
	av_epoch = (double)time(NULL) * 1000.0;
	if (!(pl = flash_player_open(buf, n, "", 1000))) return MessageBoxA(NULL, "movie_load failed", FL_TITLE, MB_OK), 1;
	for (int i = 0; i < pl->movie->nabc; i++) {
		A2Abc *a = a2_parse(pl->movie->abc[i], pl->movie->abcLen[i]);
		if (a) a2_start(a, pl->movie->docClass);
	}
	av_sim_on = 0;
	w = (int)(pl->movie->fw > 0 ? pl->movie->fw / 20 : 550), h = (int)(pl->movie->fh > 0 ? pl->movie->fh / 20 : 400);
	cv_size(w, h);
	memset(&wc, 0, sizeof wc);
	wc.lpfnWndProc = wnd, wc.hInstance = inst, wc.hCursor = LoadCursorA(NULL, IDC_ARROW), wc.lpszClassName = "FlashPlayer";
	RegisterClassA(&wc);
	rc.left = rc.top = 0, rc.right = w, rc.bottom = h;
	AdjustWindowRect(&rc, WS_OVERLAPPEDWINDOW, FALSE);
	hw = CreateWindowA("FlashPlayer", FL_TITLE, WS_OVERLAPPEDWINDOW | WS_VISIBLE, CW_USEDEFAULT, CW_USEDEFAULT, rc.right - rc.left, rc.bottom - rc.top, NULL, NULL, inst, NULL);
	th = CreateThread(NULL, 0, worker, NULL, 0, NULL);
	while (GetMessageA(&msg, NULL, 0, 0) > 0) TranslateMessage(&msg), DispatchMessageA(&msg);
	running = 0;
	WaitForSingleObject(th, 3000);
	flash_player_free(pl);
	free(file);
	return 0;
}
