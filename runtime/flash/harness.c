#include "host.h"
#include "flash.c"
int main(int argc, char **argv) {
	FILE *f;
	unsigned char *buf;
	long n;
	int frames = argc > 2 ? atoi(argv[2]) : 100;
	FlPlayer *p;
	long long now = 1000;
	double frame;
	Canvas cv;
	unsigned long long h = 1469598103934665603ULL;
	if (argc < 2 || !(f = fopen(argv[1], "rb"))) return fprintf(stderr, "usage: flashrun movie.swf [frames]\n"), 2;
	fseek(f, 0, SEEK_END), n = ftell(f), fseek(f, 0, SEEK_SET);
	buf = (unsigned char *)malloc(n);
	if (fread(buf, 1, n, f) != (size_t)n) return fprintf(stderr, "read failed\n"), 2;
	fclose(f);
	if (!(p = flash_player_open(buf, (size_t)n, argv[1], now))) return fprintf(stderr, "movie_load failed\n"), 1;
	for (int i = 0; i < p->movie->nabc; i++) {
		A2Abc *a = a2_parse(p->movie->abc[i], p->movie->abcLen[i]);
		if (!a) fprintf(stdout, "abc %d: parse failed\n", i);
		else if (argc > 3 && !strcmp(argv[3], "--abc")) a2_dump(a, stdout);
		else a2_start(a, p->movie->docClass);
	}
	frame = 1000.0 / (p->movie->rate > 0 ? p->movie->rate : 12);
	for (int i = 1; i <= frames; i++) flash_player_tick(p, now + (long long)(i * frame + 1), 1);
	memset(&cv, 0, sizeof cv);
	cv.w = (int)(p->movie->fw > 0 ? p->movie->fw / 20 : 550), cv.h = (int)(p->movie->fh > 0 ? p->movie->fh / 20 : 400);
	cv.px = (unsigned *)calloc((size_t)cv.w * cv.h, 4);
	cv.clip = rect_make(0, 0, cv.w, cv.h);
	flash_player_draw(p, &cv, cv.clip);
	for (size_t i = 0; i < (size_t)cv.w * cv.h; i++) h = (h ^ cv.px[i]) * 1099511628211ULL;
	fprintf(stderr, "frames=%d size=%dx%d fnv1a=%016llx\n", frames, cv.w, cv.h, h);
	flash_player_free(p);
	return 0;
}
