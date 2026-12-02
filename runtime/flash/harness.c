#define SND_NULL 1
#include "host.h"
#include "flash.c"
static unsigned crc32b(unsigned crc, const unsigned char *p, size_t n) {
	crc = ~crc;
	while (n--) { crc ^= *p++; for (int k = 0; k < 8; k++) crc = crc >> 1 ^ (0xEDB88320u & -(crc & 1)); }
	return ~crc;
}
static void png_chunk(FILE *f, const char *type, const unsigned char *d, size_t n) {
	unsigned char b[4] = {(unsigned char)(n >> 24), (unsigned char)(n >> 16), (unsigned char)(n >> 8), (unsigned char)n};
	unsigned c = crc32b(0, (const unsigned char *)type, 4);
	fwrite(b, 1, 4, f), fwrite(type, 1, 4, f), fwrite(d, 1, n, f);
	c = crc32b(c, d, n);
	b[0] = (unsigned char)(c >> 24), b[1] = (unsigned char)(c >> 16), b[2] = (unsigned char)(c >> 8), b[3] = (unsigned char)c;
	fwrite(b, 1, 4, f);
}
static void png_write(const char *path, int w, int h, const unsigned *px) {
	size_t raw = (size_t)h * (1 + (size_t)w * 3), pos = 0, z = 0;
	unsigned char *rows = (unsigned char *)malloc(raw), *out = (unsigned char *)malloc(raw + raw / 65535 * 5 + 64), hdr[13];
	unsigned a = 1, b = 0;
	FILE *f = fopen(path, "wb");
	for (int y = 0; y < h; y++) {
		rows[pos++] = 0;
		for (int x = 0; x < w; x++) {
			unsigned p = px[(size_t)y * w + x], ia = 255 - (p >> 24);
			rows[pos++] = (unsigned char)(p >> 16 & 255) + ia > 255 ? 255 : (unsigned char)((p >> 16 & 255) + ia);
			rows[pos++] = (unsigned char)(p >> 8 & 255) + ia > 255 ? 255 : (unsigned char)((p >> 8 & 255) + ia);
			rows[pos++] = (unsigned char)(p & 255) + ia > 255 ? 255 : (unsigned char)((p & 255) + ia);
		}
	}
	out[z++] = 0x78, out[z++] = 0x01;
	for (size_t i = 0; i < raw; i += 65535) {
		size_t n = raw - i < 65535 ? raw - i : 65535;
		out[z++] = i + n >= raw, out[z++] = (unsigned char)n, out[z++] = (unsigned char)(n >> 8), out[z++] = (unsigned char)~n, out[z++] = (unsigned char)(~n >> 8);
		memcpy(out + z, rows + i, n), z += n;
	}
	for (size_t i = 0; i < raw; i++) { a = (a + rows[i]) % 65521; b = (b + a) % 65521; }
	out[z++] = (unsigned char)(b >> 8), out[z++] = (unsigned char)b, out[z++] = (unsigned char)(a >> 8), out[z++] = (unsigned char)a;
	hdr[0] = (unsigned char)(w >> 24), hdr[1] = (unsigned char)(w >> 16), hdr[2] = (unsigned char)(w >> 8), hdr[3] = (unsigned char)w;
	hdr[4] = (unsigned char)(h >> 24), hdr[5] = (unsigned char)(h >> 16), hdr[6] = (unsigned char)(h >> 8), hdr[7] = (unsigned char)h;
	hdr[8] = 8, hdr[9] = 2, hdr[10] = hdr[11] = hdr[12] = 0;
	fwrite("\x89PNG\r\n\x1a\n", 1, 8, f);
	png_chunk(f, "IHDR", hdr, 13), png_chunk(f, "IDAT", out, z), png_chunk(f, "IEND", out, 0);
	fclose(f), free(rows), free(out);
}
static void clip_stats(FlClip *c, int *n, int *vis, int *draw, int *bmp, int *alpha0) {
	(*n)++;
	if (c->visible) (*vis)++;
	if (c->draw) (*draw)++, fprintf(stderr, "drawn clip %s depth=%d visible=%d m=%g,%g,%g,%g,%g,%g mul=%g,%g,%g,%g nfills=%d npaths=%d\n", c->name ? c->name : "-", c->depth, c->visible, c->m.a, c->m.b, c->m.c, c->m.d, c->m.tx, c->m.ty, c->cx.mul[0], c->cx.mul[1], c->cx.mul[2], c->cx.mul[3], c->draw->ngroups, (int)c->draw->bw);
	if (c->bmp) (*bmp)++;
	if (c->cx.mul[3] == 0) (*alpha0)++;
	for (int i = 0; i < c->nlist; i++) if (c->list[i]) clip_stats(c->list[i], n, vis, draw, bmp, alpha0);
}
static FlPlayer *p0;
static void obj_dump(FlClip *c, const char *want) {
	if (c->name && !strcmp(c->name, want) && c->obj) {
		AvObj *o = (AvObj *)c->obj;
		for (AvObj *q = o->proto; q; q = q->proto) for (int i = 0; i < q->np; i++) fprintf(stderr, "proto %s t=%d kind=%d\n", q->p[i].name, q->p[i].v.t, q->kind);
		for (int i = 0; i < o->np; i++) { AvVal v = o->p[i].v; fprintf(stderr, "prop %s t=%d", o->p[i].name, v.t); if (v.t == AV_NUM) fprintf(stderr, " %g", v.n); else if (v.t == AV_STR) fprintf(stderr, " %s", v.s); else if (v.t == AV_BOOL) fprintf(stderr, " %d", (int)v.n); else if (v.t == AV_OBJ) fprintf(stderr, " kind=%d len=%d np=%d", v.o->kind, v.o->kind == AVK_ARRAY ? av_arr_len(p0, v.o) : -1, v.o->np); if (v.t == AV_OBJ && !strcmp(o->p[i].name, "mScreen_Transition")) for (int j = 0; j < v.o->np; j++) { AvVal f = v.o->p[j].v; fprintf(stderr, " {%s t%d %g}", v.o->p[j].name, f.t, f.t == AV_NUM ? f.n : 0); } if (v.o->kind == AVK_ARRAY) for (int k = 0; k < av_arr_len(p0, v.o); k++) { AvVal e = av_arr_get(v.o, k); fprintf(stderr, " [%d]t=%d", k, e.t); if (e.t == AV_OBJ) { fprintf(stderr, "{"); for (int j = 0; j < e.o->np; j++) { AvVal f = e.o->p[j].v; fprintf(stderr, "%s=", e.o->p[j].name); if (f.t == AV_NUM) fprintf(stderr, "%g ", f.n); else if (f.t == AV_STR) fprintf(stderr, "%s ", f.s); else fprintf(stderr, "t%d ", f.t); } fprintf(stderr, "}"); } else if (e.t == AV_STR) fprintf(stderr, "=%s", e.s); else if (e.t == AV_NUM) fprintf(stderr, "=%g", e.n); } fprintf(stderr, "\n"); }
	}
	for (int i = 0; i < c->nlist; i++) if (c->list[i]) obj_dump(c->list[i], want);
}
static void clip_dump(FlClip *c, int depth) {
	if (av_has_handler(c)) fprintf(stderr, "HANDLER ");
	fprintf(stderr, "%*s%s char=%d frame=%d/%d playing=%d visible=%d children=%d tx=%g ty=%g a=%g alpha=%g\n", depth * 2, "", c->name ? c->name : "(unnamed)", c->charId, c->cur, c->movie ? c->movie->nframes : 0, c->playing, c->visible, c->nlist, c->m.tx, c->m.ty, c->m.a, c->cx.mul[3]);
	if (depth < 6) for (int i = 0; i < c->nlist; i++) if (c->list[i]) clip_dump(c->list[i], depth + 1);
}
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
	fl_rip_out = getenv("FLASH_RIP") ? fopen(getenv("FLASH_RIP"), "wb") : NULL;
	av_diag = getenv("FLASH_DIAG") ? atoi(getenv("FLASH_DIAG")) : 0;
	av_epoch = getenv("FLASH_EPOCH_MS") ? atof(getenv("FLASH_EPOCH_MS")) : 1700000000000.0;
	if (!(p = flash_player_open(buf, (size_t)n, argv[1], now))) return fprintf(stderr, "movie_load failed\n"), 1;
	for (int i = 0; i < p->movie->nabc; i++) {
		A2Abc *a = a2_parse(p->movie->abc[i], p->movie->abcLen[i]);
		if (!a) fprintf(stdout, "abc %d: parse failed\n", i);
		else if (argc > 3 && !strcmp(argv[3], "--abc")) a2_dump(a, stdout);
		else a2_start(a, p->movie->docClass);
	}
	frame = 1000.0 / (p->movie->rate > 0 ? p->movie->rate : 12);
	av_sim_on = 1;
	memset(&cv, 0, sizeof cv);
	cv.w = (int)(p->movie->fw > 0 ? p->movie->fw / 20 : 550), cv.h = (int)(p->movie->fh > 0 ? p->movie->fh / 20 : 400);
	cv.px = (unsigned *)calloc((size_t)cv.w * cv.h, 4);
	cv.clip = rect_make(0, 0, cv.w, cv.h);
	flash_player_draw(p, &cv, cv.clip);
	free(cv.px);
	for (int i = 1, lc = -2, lp = -1; i <= frames; i++) {
		av_trace_on = getenv("FLASH_TRACE_FROM") && i >= atoi(getenv("FLASH_TRACE_FROM")) && i < atoi(getenv("FLASH_TRACE_FROM")) + (getenv("FLASH_TRACE_N") ? atoi(getenv("FLASH_TRACE_N")) : 2);
		for (const char *s = getenv("FLASH_INPUT"); s && *s;) {
			int t = 0, a = 0, b = 0, c = 0, used = 0;
			if (sscanf(s, "%d:%d:%d:%d%n", &t, &a, &b, &c, &used) < 4) break;
			if (t == i) { if (a == 0) av_sim_keys[b & 255] = (unsigned char)c; else flash_player_mouse(p, a - 1, b, c); }
			s += used;
			while (*s == ',') s++;
		}
		flash_player_tick(p, now + (long long)(i * frame + 1), 1);
		if (getenv("FLASH_OPS")) { static unsigned long long last; if (av_ops - last > (getenv("FLASH_OPS_MIN") ? (unsigned long long)atoll(getenv("FLASH_OPS_MIN")) : 1000000ULL)) fprintf(stderr, "heavy tick %d ops %llu\n", i, av_ops - last); last = av_ops; }
		if (av_diag > 1 && (p->root->cur != lc || p->root->playing != lp)) fprintf(stderr, "root: tick %d frame %d playing %d\n", i, p->root->cur, p->root->playing), lc = p->root->cur, lp = p->root->playing;
	}
	memset(&cv, 0, sizeof cv);
	cv.w = (int)(p->movie->fw > 0 ? p->movie->fw / 20 : 550), cv.h = (int)(p->movie->fh > 0 ? p->movie->fh / 20 : 400);
	cv.px = (unsigned *)calloc((size_t)cv.w * cv.h, 4);
	cv.clip = rect_make(0, 0, cv.w, cv.h);
	if (av_diag > 1) fprintf(stderr, "root before draw: frame %d playing %d\n", p->root->cur, p->root->playing);
	flash_player_draw(p, &cv, cv.clip);
	if (av_diag > 1) fprintf(stderr, "root after draw: frame %d playing %d\n", p->root->cur, p->root->playing);
	for (size_t i = 0; i < (size_t)cv.w * cv.h; i++) h = (h ^ cv.px[i]) * 1099511628211ULL;
	fprintf(stderr, "frames=%d size=%dx%d fnv1a=%016llx\n", frames, cv.w, cv.h, h);
	for (int i = 1; i < argc; i++) if (!strcmp(argv[i], "--info")) fprintf(stderr, "version=%d rate=%g err=%d\n", p->movie->version, p->movie->rate, p->movie->err), clip_dump(p->root, 0);
	p0 = p;
	if (getenv("FLASH_OBJ")) obj_dump(p->root, getenv("FLASH_OBJ"));
	for (int i = 1, n = 0, v = 0, d = 0, b = 0, a = 0; i < argc; i++) if (!strcmp(argv[i], "--info")) clip_stats(p->root, &n, &v, &d, &b, &a), fprintf(stderr, "clips=%d visible=%d drawn=%d bitmaps=%d alpha0=%d\n", n, v, d, b, a);
	for (int i = 1; i + 1 < argc; i++) if (!strcmp(argv[i], "--png")) png_write(argv[i + 1], cv.w, cv.h, cv.px);
	if (getenv("FLASH_LIFTSTAT")) fprintf(stderr, "lift hits=%llu interpreted=%llu\n", av_lift_hits, av_lift_miss);
	flash_player_free(p);
	return 0;
}
