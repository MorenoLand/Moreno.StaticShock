#include <stdarg.h>
#include <stddef.h>
/* A parsed movie as a build snapshots it: the harness writes the parsed tree once, a native build reads it back and never runs the tag parser. Included by flash.c after FlMovie. */
static const unsigned char *sn_in;
static int sn_rd;
static unsigned char *sn_stream;
static FlCode **sn_fix;
static int sn_nfix;
static size_t (*sn_dead_r)[2];
static int sn_ndead;

static void sn_dead(size_t a, size_t b) {
	sn_dead_r = (size_t(*)[2])realloc(sn_dead_r, (size_t)(sn_ndead + 1) * sizeof *sn_dead_r);
	sn_dead_r[sn_ndead][0] = a, sn_dead_r[sn_ndead++][1] = b;
}
#define SN_A(p, n) (sn_rd ? ((p) = (n) > 0 ? calloc((size_t)(n), sizeof *(p)) : NULL) : (p))

static void sn_io(void *p, size_t n) {
	if (sn_rd) memcpy(p, sn_in, n), sn_in += n;
	else fwrite(p, 1, n, sn_out);
}

#define SN_END ((size_t)-1)
static void sn_rawz(void *p, size_t n, ...) {
	va_list ap;
	size_t o;
	unsigned char *t;
	if (sn_rd) return sn_io(p, n);
	t = (unsigned char *)malloc(n);
	memcpy(t, p, n);
	va_start(ap, n);
	while ((o = va_arg(ap, size_t)) != SN_END) memset(t + o, 0, sizeof(void *));
	va_end(ap);
	fwrite(t, 1, n, sn_out);
	free(t);
}

static void sn_str(char **s) {
	int n = sn_rd ? 0 : *s ? (int)strlen(*s) + 1 : 0;
	sn_io(&n, 4);
	if (sn_rd) *s = n ? (char *)malloc((size_t)n) : NULL;
	if (n) sn_io(*s, (size_t)n);
}

static void sn_shape(FlShape **sp) {
	int has = *sp != NULL;
	FlShape *s;
	sn_io(&has, 4);
	if (!has) {
		if (sn_rd) *sp = NULL;
		return;
	}
	if (sn_rd) *sp = (FlShape *)calloc(1, sizeof **sp);
	s = *sp;
	sn_rawz(s, sizeof *s, offsetof(FlShape, groups), SN_END);
	SN_A(s->groups, s->ngroups);
	for (int i = 0; i < s->ngroups; i++) {
		FlGroup *g = &s->groups[i];
		sn_rawz(g, sizeof *g, offsetof(FlGroup, fills), offsetof(FlGroup, lines), offsetof(FlGroup, paths), offsetof(FlGroup, st), offsetof(FlGroup, ls), SN_END);
		SN_A(g->fills, g->nfills);
		for (int j = 0; j < g->nfills; j++) sn_rawz(&g->fills[j], sizeof(FlFill), offsetof(FlFill, grad), offsetof(FlFill, userImg), SN_END);
		for (int j = 0; sn_rd && j < g->nfills; j++) g->fills[j].grad = NULL, g->fills[j].userImg = NULL;
		SN_A(g->lines, g->nlines);
		if (g->nlines) sn_io(g->lines, (size_t)g->nlines * sizeof(FlLine));
		SN_A(g->paths, g->npaths);
		for (int j = 0; j < g->npaths; j++) {
			FlPath *p = &g->paths[j];
			sn_rawz(p, sizeof *p, offsetof(FlPath, e), SN_END);
			SN_A(p->e, p->ne);
			p->cap = p->ne;
			if (p->ne) sn_io(p->e, (size_t)p->ne * sizeof(FlEdge));
		}
		if (sn_rd) g->meshed = 0, g->st = NULL, g->nst = 0, g->ls = NULL, g->nls = 0;
	}
}

static void sn_code(FlCode *c, int own) {
	int has = c->code != NULL;
	sn_io(&has, 4);
	sn_rawz(c, sizeof *c, offsetof(FlCode, code), SN_END);
	if (!has) {
		if (sn_rd) c->code = NULL;
		return;
	}
	if (!own) {
		if (sn_rd) sn_fix = (FlCode **)realloc(sn_fix, (size_t)(sn_nfix + 1) * sizeof *sn_fix), sn_fix[sn_nfix++] = c;
		return;
	}
	if (sn_rd) c->code = (unsigned char *)malloc((size_t)c->len + 1);
	sn_io(c->code, (size_t)c->len);
}

static void sn_filt(FlFilt **f, int *n) {
	SN_A(*f, *n);
	if (*n) sn_io(*f, (size_t)*n * sizeof(FlFilt));
}

static FlMovie *sn_movie(FlMovie *m, FlMovie *parent) {
	if (sn_rd) m = (FlMovie *)calloc(1, sizeof *m);
	sn_rawz(m, sizeof *m, offsetof(FlMovie, stream), offsetof(FlMovie, parent), offsetof(FlMovie, frames), offsetof(FlMovie, chars), offsetof(FlMovie, fonts), offsetof(FlMovie, bitmaps), offsetof(FlMovie, exports), offsetof(FlMovie, jpegTables), offsetof(FlMovie, sounds), offsetof(FlMovie, owned), offsetof(FlMovie, abc), offsetof(FlMovie, abcLen), offsetof(FlMovie, docClass), SN_END);
	m->parent = parent;
	if (sn_rd) m->streamId = 0, m->stream = NULL;
	SN_A(m->owned, m->nowned);
	for (int i = 0; i < m->nowned; i++) m->owned[i] = sn_movie(m->owned[i], m);
	SN_A(m->frames, m->nframes);
	for (int i = 0; i < m->nframes; i++) {
		FlFrame *f = &m->frames[i];
		sn_rawz(f, sizeof *f, offsetof(FlFrame, label), offsetof(FlFrame, tags), SN_END);
		sn_str(&f->label);
		SN_A(f->tags, f->ntags);
		for (int j = 0; j < f->ntags; j++) {
			FlTag *t = &f->tags[j];
			sn_rawz(t, sizeof *t, offsetof(FlTag, code) + offsetof(FlCode, code), offsetof(FlTag, acts), offsetof(FlTag, name), offsetof(FlTag, filt), SN_END);
			sn_code(&t->code, t->kind == 7);
			SN_A(t->acts, t->nacts);
			for (int k = 0; k < t->nacts; k++) sn_rawz(&t->acts[k], sizeof(FlClipAct), offsetof(FlClipAct, code) + offsetof(FlCode, code), SN_END), sn_code(&t->acts[k].code, 0);
			sn_str(&t->name);
			sn_filt(&t->filt, &t->nfilt);
		}
	}
	SN_A(m->chars, m->nchars);
	for (int i = 0; i < m->nchars; i++) {
		FlChar *c;
		int idx = -1;
		if (sn_rd) m->chars[i] = (FlChar *)calloc(1, sizeof(FlChar));
		c = m->chars[i];
		for (int k = 0; !sn_rd && c->sprite && k < m->nowned; k++) if (m->owned[k] == c->sprite) idx = k;
		sn_rawz(c, sizeof *c, offsetof(FlChar, className), offsetof(FlChar, shape), offsetof(FlChar, sprite), offsetof(FlChar, recs), offsetof(FlChar, variable), offsetof(FlChar, initial), offsetof(FlChar, brecs), offsetof(FlChar, conds), SN_END);
		sn_io(&idx, 4);
		if (sn_rd) c->sprite = idx >= 0 ? m->owned[idx] : NULL;
		sn_str(&c->className);
		sn_shape(&c->shape);
		SN_A(c->recs, c->nrecs);
		for (int k = 0; k < c->nrecs; k++) {
			FlTextRec *r = &c->recs[k];
			sn_rawz(r, sizeof *r, offsetof(FlTextRec, glyph), offsetof(FlTextRec, advance), SN_END);
			SN_A(r->glyph, r->n);
			SN_A(r->advance, r->n);
			if (r->n) sn_io(r->glyph, (size_t)r->n * sizeof(unsigned)), sn_io(r->advance, (size_t)r->n * sizeof(float));
		}
		sn_str(&c->variable);
		sn_str(&c->initial);
		SN_A(c->brecs, c->nbrecs);
		for (int k = 0; k < c->nbrecs; k++) sn_rawz(&c->brecs[k], sizeof(FlButtonRec), offsetof(FlButtonRec, filt), SN_END), sn_filt(&c->brecs[k].filt, &c->brecs[k].nfilt);
		SN_A(c->conds, c->nconds);
		for (int k = 0; k < c->nconds; k++) sn_rawz(&c->conds[k], sizeof(FlButtonCond), offsetof(FlButtonCond, code) + offsetof(FlCode, code), SN_END), sn_code(&c->conds[k].code, 0);
	}
	SN_A(m->fonts, m->nfonts);
	for (int i = 0; i < m->nfonts; i++) {
		FlFont *f = &m->fonts[i];
		sn_rawz(f, sizeof *f, offsetof(FlFont, glyphs), SN_END);
		SN_A(f->glyphs, f->n);
		for (int j = 0; j < f->n; j++) sn_shape(&f->glyphs[j]);
	}
	SN_A(m->bitmaps, m->nbitmaps);
	for (int i = 0; i < m->nbitmaps; i++) {
		FlBitmap *b = &m->bitmaps[i];
		int has = b->img != NULL;
		sn_rawz(b, sizeof *b, offsetof(FlBitmap, img), SN_END);
		sn_io(&has, 4);
		if (!has) {
			b->img = NULL;
			continue;
		}
		if (sn_rd) b->img = (FlImg *)calloc(1, sizeof(FlImg));
		sn_rawz(b->img, sizeof(FlImg), offsetof(FlImg, px), SN_END);
		if (sn_rd) b->img->px = (unsigned *)malloc((size_t)b->img->w * b->img->h * 4 + 4);
		sn_io(b->img->px, (size_t)b->img->w * b->img->h * 4);
	}
	SN_A(m->exports, m->nexports);
	for (int i = 0; i < m->nexports; i++) sn_rawz(&m->exports[i], sizeof(FlExport), offsetof(FlExport, name), SN_END), sn_str(&m->exports[i].name);
	if (sn_rd) m->jpegTables = NULL, m->jpegTablesLen = 0;
	SN_A(m->sounds, m->nsounds);
	for (int i = 0; i < m->nsounds; i++) {
		FlSound *s = &m->sounds[i];
		int has = s->clip != NULL;
		sn_rawz(s, sizeof *s, offsetof(FlSound, clip), SN_END);
		sn_io(&has, 4);
		if (sn_rd) s->voice = 0;
		if (!has) {
			s->clip = NULL;
			continue;
		}
		if (sn_rd) s->clip = (SndClip *)calloc(1, sizeof(SndClip));
		sn_rawz(s->clip, sizeof(SndClip), offsetof(SndClip, pcm), SN_END);
		if (sn_rd) s->clip->pcm = (short *)malloc(s->clip->frames * 4 + 4);
		sn_io(s->clip->pcm, s->clip->frames * 4);
	}
	SN_A(m->abc, m->nabc);
	SN_A(m->abcLen, m->nabc);
	for (int i = 0; i < m->nabc; i++) {
		sn_io(&m->abcLen[i], sizeof(size_t));
		if (sn_rd) m->abc[i] = (unsigned char *)malloc(m->abcLen[i] + 1);
		sn_io(m->abc[i], m->abcLen[i]);
	}
	sn_str(&m->docClass);
	return m;
}

static FlMovie *sn_top(FlMovie *m) {
	size_t total = fl_stream_total;
	if (sn_rd) {
		FlMovie *r;
		int n;
		sn_io(&total, sizeof total);
		sn_stream = (unsigned char *)calloc(total + 16, 1);
		fl_stream_total = total;
		r = sn_movie(NULL, NULL);
		sn_io(&n, 4);
		for (int i = 0; i < n; i++) {
			int lead, len;
			sn_io(&lead, 4), sn_io(&len, 4);
			sn_io(sn_stream + lead, (size_t)len);
		}
		for (int i = 0; i < sn_nfix; i++) sn_fix[i]->code = sn_stream + sn_fix[i]->lead;
		r->stream = sn_stream;
		return r;
	}
	sn_io(&total, sizeof total);
	sn_movie(m, NULL);
	{
		size_t pos = 0;
		int n = 0;
		for (int i = 0; i <= sn_ndead; i++) {
			size_t a = i < sn_ndead ? sn_dead_r[i][0] : total;
			if (a > pos) n++;
			if (i < sn_ndead && sn_dead_r[i][1] > pos) pos = sn_dead_r[i][1];
		}
		sn_io(&n, 4);
		for (int i = 0, pos = 0; i <= sn_ndead; i++) {
			int a = i < sn_ndead ? (int)sn_dead_r[i][0] : (int)total, len = a - pos;
			if (len > 0) sn_io(&pos, 4), sn_io(&len, 4), sn_io(m->stream + pos, (size_t)len);
			if (i < sn_ndead && (int)sn_dead_r[i][1] > pos) pos = (int)sn_dead_r[i][1];
		}
	}
	return m;
}
