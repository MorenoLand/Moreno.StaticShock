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
	sn_io(s, sizeof *s);
	SN_A(s->groups, s->ngroups);
	for (int i = 0; i < s->ngroups; i++) {
		FlGroup *g = &s->groups[i];
		sn_io(g, sizeof *g);
		SN_A(g->fills, g->nfills);
		if (g->nfills) sn_io(g->fills, (size_t)g->nfills * sizeof(FlFill));
		for (int j = 0; sn_rd && j < g->nfills; j++) g->fills[j].grad = NULL, g->fills[j].userImg = NULL;
		SN_A(g->lines, g->nlines);
		if (g->nlines) sn_io(g->lines, (size_t)g->nlines * sizeof(FlLine));
		SN_A(g->paths, g->npaths);
		for (int j = 0; j < g->npaths; j++) {
			FlPath *p = &g->paths[j];
			sn_io(p, sizeof *p);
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
	sn_io(c, sizeof *c);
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
	sn_io(m, sizeof *m);
	m->parent = parent;
	if (sn_rd) m->streamId = 0, m->stream = NULL;
	SN_A(m->owned, m->nowned);
	for (int i = 0; i < m->nowned; i++) m->owned[i] = sn_movie(m->owned[i], m);
	SN_A(m->frames, m->nframes);
	for (int i = 0; i < m->nframes; i++) {
		FlFrame *f = &m->frames[i];
		sn_io(f, sizeof *f);
		sn_str(&f->label);
		SN_A(f->tags, f->ntags);
		for (int j = 0; j < f->ntags; j++) {
			FlTag *t = &f->tags[j];
			sn_io(t, sizeof *t);
			sn_code(&t->code, t->kind == 7);
			SN_A(t->acts, t->nacts);
			for (int k = 0; k < t->nacts; k++) sn_io(&t->acts[k], sizeof(FlClipAct)), sn_code(&t->acts[k].code, 0);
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
		sn_io(c, sizeof *c);
		sn_io(&idx, 4);
		if (sn_rd) c->sprite = idx >= 0 ? m->owned[idx] : NULL;
		sn_str(&c->className);
		sn_shape(&c->shape);
		SN_A(c->recs, c->nrecs);
		for (int k = 0; k < c->nrecs; k++) {
			FlTextRec *r = &c->recs[k];
			sn_io(r, sizeof *r);
			SN_A(r->glyph, r->n);
			SN_A(r->advance, r->n);
			if (r->n) sn_io(r->glyph, (size_t)r->n * sizeof(unsigned)), sn_io(r->advance, (size_t)r->n * sizeof(float));
		}
		sn_str(&c->variable);
		sn_str(&c->initial);
		SN_A(c->brecs, c->nbrecs);
		for (int k = 0; k < c->nbrecs; k++) sn_io(&c->brecs[k], sizeof(FlButtonRec)), sn_filt(&c->brecs[k].filt, &c->brecs[k].nfilt);
		SN_A(c->conds, c->nconds);
		for (int k = 0; k < c->nconds; k++) sn_io(&c->conds[k], sizeof(FlButtonCond)), sn_code(&c->conds[k].code, 0);
	}
	SN_A(m->fonts, m->nfonts);
	for (int i = 0; i < m->nfonts; i++) {
		FlFont *f = &m->fonts[i];
		sn_io(f, sizeof *f);
		SN_A(f->glyphs, f->n);
		for (int j = 0; j < f->n; j++) sn_shape(&f->glyphs[j]);
	}
	SN_A(m->bitmaps, m->nbitmaps);
	for (int i = 0; i < m->nbitmaps; i++) {
		FlBitmap *b = &m->bitmaps[i];
		int has = b->img != NULL;
		sn_io(b, sizeof *b);
		sn_io(&has, 4);
		if (!has) {
			b->img = NULL;
			continue;
		}
		if (sn_rd) b->img = (FlImg *)calloc(1, sizeof(FlImg));
		sn_io(b->img, sizeof(FlImg));
		if (sn_rd) b->img->px = (unsigned *)malloc((size_t)b->img->w * b->img->h * 4 + 4);
		sn_io(b->img->px, (size_t)b->img->w * b->img->h * 4);
	}
	SN_A(m->exports, m->nexports);
	for (int i = 0; i < m->nexports; i++) sn_io(&m->exports[i], sizeof(FlExport)), sn_str(&m->exports[i].name);
	if (sn_rd) m->jpegTables = NULL, m->jpegTablesLen = 0;
	SN_A(m->sounds, m->nsounds);
	for (int i = 0; i < m->nsounds; i++) {
		FlSound *s = &m->sounds[i];
		int has = s->clip != NULL;
		sn_io(s, sizeof *s);
		sn_io(&has, 4);
		if (sn_rd) s->voice = 0;
		if (!has) {
			s->clip = NULL;
			continue;
		}
		if (sn_rd) s->clip = (SndClip *)calloc(1, sizeof(SndClip));
		sn_io(s->clip, sizeof(SndClip));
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
