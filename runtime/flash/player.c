#include "host.h"
#include "flash.c"
#ifdef FL_EMBED_SWF
#include FL_EMBED_SWF
#endif
#ifndef FL_TITLE
#define FL_TITLE "Flash"
#endif
static FlPlayer *pl;
static Canvas cv;
static BITMAPINFO bmi;
static void cv_size(int w, int h) {
	free(cv.px);
	memset(&cv, 0, sizeof cv);
	cv.w = w > 0 ? w : 1, cv.h = h > 0 ? h : 1;
	cv.px = (unsigned *)malloc((size_t)cv.w * cv.h * 4);
	cv.clip = rect_make(0, 0, cv.w, cv.h);
	memset(&bmi, 0, sizeof bmi);
	bmi.bmiHeader.biSize = sizeof bmi.bmiHeader, bmi.bmiHeader.biWidth = cv.w, bmi.bmiHeader.biHeight = -cv.h, bmi.bmiHeader.biPlanes = 1, bmi.bmiHeader.biBitCount = 32, bmi.bmiHeader.biCompression = BI_RGB;
}
static LRESULT CALLBACK wnd(HWND h, UINT m, WPARAM w, LPARAM l) {
	int x = (short)LOWORD(l), y = (short)HIWORD(l);
	switch (m) {
	case WM_SIZE: if (w != SIZE_MINIMIZED) cv_size(LOWORD(l), HIWORD(l)); return 0;
	case WM_ERASEBKGND: return 1;
	case WM_MOUSEMOVE: if (pl) flash_player_mouse(pl, 0, x, y); return 0;
	case WM_LBUTTONDOWN: SetCapture(h); if (pl) flash_player_mouse(pl, 1, x, y); return 0;
	case WM_LBUTTONUP: ReleaseCapture(); if (pl) flash_player_mouse(pl, 2, x, y); return 0;
	case WM_DESTROY: PostQuitMessage(0); return 0;
	}
	return DefWindowProcA(h, m, w, l);
}
int WINAPI WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmd, int show) {
	const unsigned char *buf = NULL;
	size_t n = 0;
	unsigned char *file = NULL;
	WNDCLASSA wc;
	RECT rc;
	HWND hw;
	MSG msg;
	ULONGLONG t0;
	int w, h, quit = 0;
#ifdef FL_EMBED_SWF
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
	av_epoch = (double)time(NULL) * 1000.0;
	t0 = GetTickCount64();
	if (!(pl = flash_player_open(buf, n, "", 1000))) return MessageBoxA(NULL, "movie_load failed", FL_TITLE, MB_OK), 1;
	for (int i = 0; i < pl->movie->nabc; i++) {
		A2Abc *a = a2_parse(pl->movie->abc[i], pl->movie->abcLen[i]);
		if (a) a2_start(a, pl->movie->docClass);
	}
	av_sim_on = 0;
	w = (int)(pl->movie->fw > 0 ? pl->movie->fw / 20 : 550), h = (int)(pl->movie->fh > 0 ? pl->movie->fh / 20 : 400);
	memset(&wc, 0, sizeof wc);
	wc.lpfnWndProc = wnd, wc.hInstance = inst, wc.hCursor = LoadCursorA(NULL, IDC_ARROW), wc.lpszClassName = "FlashPlayer";
	RegisterClassA(&wc);
	rc.left = rc.top = 0, rc.right = w, rc.bottom = h;
	AdjustWindowRect(&rc, WS_OVERLAPPEDWINDOW, FALSE);
	hw = CreateWindowA("FlashPlayer", FL_TITLE, WS_OVERLAPPEDWINDOW | WS_VISIBLE, CW_USEDEFAULT, CW_USEDEFAULT, rc.right - rc.left, rc.bottom - rc.top, NULL, NULL, inst, NULL);
	if (!cv.px) cv_size(w, h);
	while (!quit) {
		HDC dc;
		while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) { if (msg.message == WM_QUIT) quit = 1; TranslateMessage(&msg), DispatchMessageA(&msg); }
		if (quit) break;
		flash_player_tick(pl, 1000 + (long long)(GetTickCount64() - t0), 1);
		for (size_t i = 0, e = (size_t)cv.w * cv.h; i < e; i++) cv.px[i] = 0xFFFFFFFFu;
		flash_player_draw(pl, &cv, cv.clip);
		dc = GetDC(hw);
		SetDIBitsToDevice(dc, 0, 0, cv.w, cv.h, 0, 0, 0, cv.h, cv.px, &bmi, DIB_RGB_COLORS);
		ReleaseDC(hw, dc);
		Sleep(4);
	}
	flash_player_free(pl);
	free(file);
	return 0;
}
