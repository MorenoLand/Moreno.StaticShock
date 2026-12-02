/* The Flash player: a SWF movie is read tag by tag
   into frames and characters (shapes, sprites, fonts, texts, edit texts,
   buttons, JPEG bitmaps), played on a display list of clips and drawn onto
   the canvas. Shapes go through the client's tessellator (trapezoids per
   fill style, joined into triangle strips) and are filled flat, with a
   gradient picture or with a bitmap; outlines are drawn as lines. Where the
   client falls short of Flash it plays as Flash does: frame scripts and
   button actions run (avm1.c), NetStream plays FLV video (flv.c),
   masks hide, lossless bitmaps show, SWF sound plays (sound.c). Included by harness.c. */

#include "sound.c"

/* Matrices: x' = a*x + b*y + tx, y' = c*x + d*y + ty. */
typedef struct {
	float a, b, tx, c, d, ty;
	int ident;
} FlMat;

static FlMat fm_id(void) {
	FlMat m = {1, 0, 0, 0, 1, 0, 1};
	return m;
}

/* m becomes m followed by o (o is applied to points first) */
static void fm_concat(FlMat *m, const FlMat *o) {
	float a = (float)((double)o->a * m->a + (double)o->c * m->b), c = (float)((double)m->d * o->c + (double)m->c * o->a);
	float b = (float)((double)o->d * m->b + (double)o->b * m->a), d = (float)((double)o->d * m->d + (double)o->b * m->c);
	float tx = (float)((double)o->ty * m->b + (double)o->tx * m->a + m->tx), ty = (float)((double)o->ty * m->d + (double)o->tx * m->c + m->ty);
	m->a = a, m->b = b, m->c = c, m->d = d, m->tx = tx, m->ty = ty;
	m->ident = 0;
}

static void fm_translate(FlMat *m, float dx, float dy) {
	m->tx = (float)((double)m->a * dx + (double)m->b * dy + m->tx);
	m->ty = (float)((double)dx * m->c + (double)dy * m->d + m->ty);
	m->ident = 0;
}

static void fm_scale(FlMat *m, float f) {
	m->a *= f, m->b *= f, m->c *= f, m->d *= f;
	m->ident = 0;
}

static FlMat fm_inverse(const FlMat *o) {
	FlMat r;
	double det = (double)o->d * o->a - (double)o->c * o->b;
	if (det == 0) {
		r.a = r.d = 1;
		r.b = r.c = 0;
		r.tx = -o->tx;
		r.ty = -o->ty;
	} else {
		double inv = (float)(1.0 / det);
		r.a = (float)(o->d * inv);
		r.d = (float)(o->a * inv);
		r.b = (float)(-o->b * inv);
		r.c = (float)(-o->c * inv);
		r.tx = (float)-((double)o->ty * r.b + (double)o->tx * r.a);
		r.ty = (float)-((double)o->ty * r.d + (double)o->tx * r.c);
	}
	r.ident = 0;
	return r;
}

static void fm_apply(const FlMat *m, float x, float y, float *ox, float *oy) {
	if (m->ident) {
		*ox = x, *oy = y;
		return;
	}
	*ox = (float)((double)m->b * y + (double)x * m->a + m->tx);
	*oy = (float)((double)m->c * x + (double)m->d * y + m->ty);
}

static void fm_rect_mapping(FlMat *m, float fx, float fy, float fw, float fh, float tx, float ty, float tw, float th) {
	if (fw <= 0 || fh <= 0) {
		*m = fm_id();
		return;
	}
	m->a = tw / fw;
	m->b = m->c = 0;
	m->d = th / fh;
	m->tx = (float)(tx - (double)fx * m->a);
	m->ty = (float)(ty - (double)fy * m->d);
	m->ident = 0;
}

/* Colour transforms: a channel (0 to 1) becomes channel * mul + add. */
typedef struct {
	float mul[4], add[4];
	int ident;
} FlCx;

static FlCx fx_id(void) {
	FlCx t = {{1, 1, 1, 1}, {0, 0, 0, 0}, 1};
	return t;
}

/* t becomes t applied after o */
static void fx_concat(FlCx *t, const FlCx *o) {
	for (int i = 0; i < 4; i++) {
		t->add[i] = o->add[i] * t->mul[i] + t->add[i];
		t->mul[i] = o->mul[i] * t->mul[i];
	}
	t->ident = 0;
}

typedef struct {
	unsigned char r, g, b, a;
} FlRgba;

/* a straight colour through a transform, as a premultiplied pixel */
static unsigned fx_pixel(const FlCx *t, FlRgba c) {
	double v[4] = {c.r / 255.0, c.g / 255.0, c.b / 255.0, c.a / 255.0};
	unsigned o[4];
	static FlCx hot, seen;
	static unsigned char lut[4][256];
	static int built, uses;
	if (t->ident) return (unsigned)c.a << 24 | (c.r * c.a / 255u) << 16 | (c.g * c.a / 255u) << 8 | c.b * c.a / 255u;
	if (built && !memcmp(hot.mul, t->mul, sizeof hot.mul) && !memcmp(hot.add, t->add, sizeof hot.add)) {
		o[0] = lut[0][c.r], o[1] = lut[1][c.g], o[2] = lut[2][c.b], o[3] = lut[3][c.a];
		return o[3] << 24 | (o[0] * o[3] / 255) << 16 | (o[1] * o[3] / 255) << 8 | o[2] * o[3] / 255;
	}
	if (memcmp(seen.mul, t->mul, sizeof seen.mul) || memcmp(seen.add, t->add, sizeof seen.add)) seen = *t, uses = 0;
	if (++uses > 256) {
		hot = *t, built = 1;
		for (int i = 0; i < 4; i++) for (int q = 0; q < 256; q++) {
			double x = (q / 255.0) * t->mul[i] + t->add[i];
			lut[i][q] = (unsigned char)(x <= 0 ? 0 : x >= 1 ? 255 : (unsigned)(x * 255 + 0.5));
		}
	}
	for (int i = 0; i < 4; i++) {
		double x = v[i] * t->mul[i] + t->add[i];
		o[i] = x <= 0 ? 0 : x >= 1 ? 255 : (unsigned)(x * 255 + 0.5);
	}
	return o[3] << 24 | (o[0] * o[3] / 255) << 16 | (o[1] * o[3] / 255) << 8 | o[2] * o[3] / 255;
}

/* Reading: bit fields most significant bit first; byte reads start at a byte. */
typedef struct {
	const unsigned char *p;
	size_t n, pos;
	unsigned bitbuf;
	int bits;
} FlRd;

static void rd_align(FlRd *r) { r->bits = 0; }

static unsigned rd_ub(FlRd *r, int n) {
	unsigned v = 0;
	while (n-- > 0) {
		if (!r->bits) {
			r->bitbuf = r->pos < r->n ? r->p[r->pos] : 0;
			r->pos++;
			r->bits = 8;
		}
		r->bits--;
		v = v << 1 | (r->bitbuf >> r->bits & 1);
	}
	return v;
}

static int rd_sb(FlRd *r, int n) {
	unsigned v = rd_ub(r, n);
	if (n > 0 && n < 32 && (v & 1u << (n - 1))) v |= 0xFFFFFFFFu << n;
	return (int)v;
}

static int rd_flag(FlRd *r) { return rd_ub(r, 1) != 0; }

static unsigned rd_bytes(FlRd *r, int n) {
	unsigned v = 0;
	rd_align(r);
	for (int i = 0; i < n; i++, r->pos++)
		if (r->pos < r->n) v |= (unsigned)r->p[r->pos] << (8 * i);
	return v;
}

static unsigned rd_u8(FlRd *r) { return rd_bytes(r, 1); }
static unsigned rd_u16(FlRd *r) { return rd_bytes(r, 2); }
static int rd_s16(FlRd *r) { return (short)rd_bytes(r, 2); }
static unsigned rd_u32(FlRd *r) { return rd_bytes(r, 4); }

static char *rd_string(FlRd *r) {
	size_t s;
	char *out;
	rd_align(r);
	s = r->pos;
	while (r->pos < r->n && r->p[r->pos]) r->pos++;
	out = (char *)malloc(r->pos - s + 1);
	memcpy(out, r->p + s, r->pos - s);
	out[r->pos - s] = 0;
	if (r->pos < r->n) r->pos++;
	return out;
}

static void rd_rect(FlRd *r, float *x, float *y, float *w, float *h) {
	int bits;
	rd_align(r);
	bits = (int)rd_ub(r, 5);
	*x = *y = *w = *h = 0;
	if (!bits) return;
	*x = (float)rd_sb(r, bits);
	*w = (float)(rd_sb(r, bits) - (double)*x);
	*y = (float)rd_sb(r, bits);
	*h = (float)(rd_sb(r, bits) - (double)*y);
	if (*w < 0) *w = 0;
	if (*h < 0) *h = 0;
}

static FlRgba rd_rgb(FlRd *r) {
	FlRgba c;
	c.r = (unsigned char)rd_u8(r);
	c.g = (unsigned char)rd_u8(r);
	c.b = (unsigned char)rd_u8(r);
	c.a = 255;
	return c;
}

static FlRgba rd_rgba(FlRd *r) {
	FlRgba c = rd_rgb(r);
	c.a = (unsigned char)rd_u8(r);
	return c;
}

static FlMat rd_matrix(FlRd *r) {
	FlMat m = fm_id();
	rd_align(r);
	if (rd_flag(r)) {
		int bits = (int)rd_ub(r, 5);
		m.a = (float)(rd_sb(r, bits) / 65536.0);
		m.d = (float)(rd_sb(r, bits) / 65536.0);
		m.ident = 0;
	}
	if (rd_flag(r)) {
		int bits = (int)rd_ub(r, 5);
		m.c = (float)(rd_sb(r, bits) / 65536.0);
		m.b = (float)(rd_sb(r, bits) / 65536.0);
		m.ident = 0;
	}
	{
		int bits = (int)rd_ub(r, 5);
		if (bits) {
			m.tx = (float)rd_sb(r, bits);
			m.ty = (float)rd_sb(r, bits);
			m.ident = 0;
		}
	}
	return m;
}

static FlCx rd_cxform(FlRd *r) {
	FlCx t = fx_id();
	int hasAdd, hasMul, bits;
	rd_align(r);
	hasAdd = rd_flag(r);
	hasMul = rd_flag(r);
	bits = (int)rd_ub(r, 4);
	if (hasMul) {
		for (int i = 0; i < 4; i++) t.mul[i] = (float)(rd_sb(r, bits) / 255.0);
		t.ident = 0;
	}
	if (hasAdd) {
		for (int i = 0; i < 4; i++) t.add[i] = (float)(rd_sb(r, bits) / 255.0);
		t.ident = 0;
	}
	return t;
}

/* Pictures: straight 0xAARRGGBB pixels. */
typedef struct {
	int w, h;
	unsigned *px;
} FlImg;

static FILE *fl_rip_out;

static unsigned long long fl_hash(unsigned long long h, const unsigned char *p, size_t n) {
	for (size_t i = 0; i < n; i++) h = (h ^ p[i]) * 1099511628211ULL;
	return h;
}

#ifdef FL_RIPPED_C
#include FL_RIPPED_C
static FlImg *fl_rip_get(unsigned long long h) {
	for (int i = 0; i < fl_nrip; i++)
		if (fl_rip[i].h == h) {
			FlImg *img = (FlImg *)malloc(sizeof *img);
			img->w = fl_rip[i].w, img->h = fl_rip[i].ht;
			img->px = (unsigned *)malloc((size_t)img->w * img->h * 4);
			memcpy(img->px, fl_rip[i].px, (size_t)img->w * img->h * 4);
			return img;
		}
	return NULL;
}
#else
static FlImg *fl_rip_get(unsigned long long h) {
	return NULL;
}
#endif

static FlImg *fl_rip_put(unsigned long long h, FlImg *img) {
	if (fl_rip_out && img) fwrite(&h, 8, 1, fl_rip_out), fwrite(&img->w, 4, 1, fl_rip_out), fwrite(&img->h, 4, 1, fl_rip_out), fwrite(img->px, 4, (size_t)img->w * img->h, fl_rip_out);
	return img;
}

static void img_free(FlImg *g) {
	if (g) free(g->px);
	free(g);
}

/* Shapes. */
typedef struct {
	int type; /* 0 solid, 0x10 linear, 0x12 radial, 0x13 focal, 0x40-0x43 bitmap, -1 none */
	FlRgba color;
	FlMat gm; /* shape coordinates to the gradient picture */
	int nstops;
	int ratio[15];
	FlRgba stop[15];
	int bitmapId;
	FlMat bm; /* shape coordinates to the bitmap */
	FlImg *grad;
	FlImg *userImg; /* a BitmapData a script filled with */
	int userTile;
} FlFill;

typedef struct {
	int width;
	FlRgba color;
} FlLine;

typedef struct {
	int curve;
	float cx, cy, ax, ay;
} FlEdge;

typedef struct {
	int left, right, line;
	float sx, sy;
	FlEdge *e;
	int ne, cap;
} FlPath;

typedef struct {
	float *p; /* x, y pairs */
	int n, cap;
} FlPts;

typedef struct {
	int style;
	FlPts *strips;
	int ns, cap, last;
} FlStripper;

typedef struct {
	int style;
	FlPts pts;
} FlLineStrip;

typedef struct {
	FlFill *fills;
	int nfills;
	FlLine *lines;
	int nlines;
	FlPath *paths;
	int npaths;
	int left, right, line;
	float penx, peny;
	int meshed;
	FlStripper *st;
	int nst;
	FlLineStrip *ls;
	int nls;
} FlGroup;

typedef struct {
	float bx, by, bw, bh;
	FlGroup *groups;
	int ngroups;
} FlShape;

static void pts_add(FlPts *p, float x, float y) {
	if (p->n == p->cap) {
		p->cap = p->cap ? p->cap * 2 : 8;
		p->p = (float *)realloc(p->p, (size_t)p->cap * 2 * sizeof(float));
	}
	p->p[p->n * 2] = x;
	p->p[p->n * 2 + 1] = y;
	p->n++;
}

static FlPath *grp_path(FlGroup *g) { return &g->paths[g->npaths - 1]; }

static void grp_new_path(FlGroup *g) {
	if (g->npaths && !grp_path(g)->ne) return;
	g->paths = (FlPath *)realloc(g->paths, (size_t)(g->npaths + 1) * sizeof(FlPath));
	memset(&g->paths[g->npaths], 0, sizeof(FlPath));
	g->paths[g->npaths].left = g->left;
	g->paths[g->npaths].right = g->right;
	g->paths[g->npaths].line = g->line;
	g->paths[g->npaths].sx = g->penx;
	g->paths[g->npaths].sy = g->peny;
	g->npaths++;
}

static void path_edge(FlPath *p, int curve, double cx, double cy, double ax, double ay) {
	if (p->ne == p->cap) {
		p->cap = p->cap ? p->cap * 2 : 8;
		p->e = (FlEdge *)realloc(p->e, (size_t)p->cap * sizeof(FlEdge));
	}
	p->e[p->ne].curve = curve;
	p->e[p->ne].cx = (float)cx;
	p->e[p->ne].cy = (float)cy;
	p->e[p->ne].ax = (float)ax;
	p->e[p->ne].ay = (float)ay;
	p->ne++;
}

static FlGroup *shape_new_group(FlShape *s) {
	s->groups = (FlGroup *)realloc(s->groups, (size_t)(s->ngroups + 1) * sizeof(FlGroup));
	memset(&s->groups[s->ngroups], 0, sizeof(FlGroup));
	s->groups[s->ngroups].left = s->groups[s->ngroups].right = s->groups[s->ngroups].line = -1;
	grp_new_path(&s->groups[s->ngroups]);
	return &s->groups[s->ngroups++];
}

static void grp_free_mesh(FlGroup *g) {
	for (int i = 0; i < g->nst; i++) {
		for (int j = 0; j < g->st[i].ns; j++) free(g->st[i].strips[j].p);
		free(g->st[i].strips);
	}
	free(g->st);
	for (int i = 0; i < g->nls; i++) free(g->ls[i].pts.p);
	free(g->ls);
	g->st = NULL;
	g->ls = NULL;
	g->nst = g->nls = 0;
	g->meshed = 0;
}

static void shape_free(FlShape *s) {
	if (!s) return;
	for (int i = 0; i < s->ngroups; i++) {
		FlGroup *g = &s->groups[i];
		for (int j = 0; j < g->nfills; j++) img_free(g->fills[j].grad);
		free(g->fills);
		free(g->lines);
		for (int j = 0; j < g->npaths; j++) free(g->paths[j].e);
		free(g->paths);
		grp_free_mesh(g);
	}
	free(s->groups);
	free(s);
}

static FlFill rd_fill(FlRd *r, int ver) {
	FlFill f;
	memset(&f, 0, sizeof f);
	f.gm = fm_id();
	f.bm = fm_id();
	f.type = (int)rd_u8(r);
	switch (f.type) {
	case 0x00:
		f.color = ver >= 3 ? rd_rgba(r) : rd_rgb(r);
		break;
	case 0x10:
	case 0x12:
	case 0x13: {
		FlMat file;
		int count;
		/* the gradient's own square (-16384..16384) onto the picture */
		if (f.type == 0x10) {
			fm_translate(&f.gm, 128, 8);
			fm_scale(&f.gm, 0.0078125f);
		} else {
			fm_translate(&f.gm, 32, 32);
			fm_scale(&f.gm, 0.001953125f);
		}
		file = rd_matrix(r);
		file = fm_inverse(&file);
		fm_concat(&f.gm, &file);
		count = (int)(rd_u8(r) & 15);
		for (int i = 0; i < count; i++) {
			f.ratio[i] = (int)rd_u8(r);
			f.stop[i] = ver >= 3 ? rd_rgba(r) : rd_rgb(r);
			if (!i) f.color = f.stop[0];
		}
		f.nstops = count;
		if (f.type == 0x13) rd_s16(r);
		break;
	}
	case 0x40:
	case 0x41:
	case 0x42:
	case 0x43:
		f.bitmapId = (int)rd_u16(r);
		f.bm = rd_matrix(r);
		f.bm = fm_inverse(&f.bm);
		break;
	}
	return f;
}

static void rd_fills(FlRd *r, FlGroup *g, int ver) {
	int count = (int)rd_u8(r);
	if (ver > 1 && count == 255) count = (int)rd_u16(r);
	g->fills = (FlFill *)realloc(g->fills, (size_t)(g->nfills + count + 1) * sizeof(FlFill));
	for (int i = 0; i < count; i++) g->fills[g->nfills++] = rd_fill(r, ver);
}

static void rd_lines(FlRd *r, FlGroup *g, int ver) {
	int count = (int)rd_u8(r);
	if (count == 255) count = (int)rd_u16(r);
	g->lines = (FlLine *)realloc(g->lines, (size_t)(g->nlines + count + 1) * sizeof(FlLine));
	for (int i = 0; i < count; i++) {
		FlLine l;
		l.width = (int)rd_u16(r);
		if (ver >= 5) {
			int join, hasFill;
			rd_ub(r, 2);
			join = (int)rd_ub(r, 2);
			hasFill = rd_flag(r);
			rd_ub(r, 11);
			if (join == 2) rd_u16(r);
			if (hasFill) {
				FlFill f = rd_fill(r, ver);
				l.color = f.color;
			} else l.color = rd_rgba(r);
		} else l.color = ver >= 3 ? rd_rgba(r) : rd_rgb(r);
		g->lines[g->nlines++] = l;
	}
}

static FlShape *rd_shape(FlRd *r, int ver, int withStyles) {
	FlShape *s = (FlShape *)calloc(1, sizeof *s);
	FlGroup *g = shape_new_group(s);
	int fillBits, lineBits;
	if (withStyles) {
		rd_rect(r, &s->bx, &s->by, &s->bw, &s->bh);
		if (ver >= 4) {
			float x, y, w, h;
			rd_rect(r, &x, &y, &w, &h);
			rd_u8(r);
		}
		rd_fills(r, g, ver);
		rd_lines(r, g, ver);
	}
	fillBits = (int)rd_ub(r, 4);
	lineBits = (int)rd_ub(r, 4);
	for (;;) {
		unsigned flags;
		g = &s->groups[s->ngroups - 1];
		if (rd_flag(r)) {
			if (rd_flag(r)) {
				int bits = (int)rd_ub(r, 4) + 2, dx = 0, dy = 0;
				if (rd_flag(r)) {
					dx = rd_sb(r, bits);
					dy = rd_sb(r, bits);
				} else if (rd_flag(r)) dy = rd_sb(r, bits);
				else dx = rd_sb(r, bits);
				path_edge(grp_path(g), 0, 0, 0, (double)g->penx + dx, (double)dy + g->peny);
				g->penx = (float)((double)g->penx + dx);
				g->peny = (float)((double)dy + g->peny);
			} else {
				int bits = (int)rd_ub(r, 4) + 2;
				int cdx = rd_sb(r, bits), cdy = rd_sb(r, bits), adx = rd_sb(r, bits), ady = rd_sb(r, bits);
				double cy = cdy + (double)g->peny, cx = cdx + (double)g->penx;
				path_edge(grp_path(g), 1, cx, cy, adx + cx, ady + cy);
				g->penx = (float)(cdx + adx + (double)g->penx);
				g->peny = (float)(cdy + ady + (double)g->peny);
			}
			continue;
		}
		flags = rd_ub(r, 5);
		if (!flags) break;
		if (flags & 1) {
			int bits = (int)rd_ub(r, 5), x = rd_sb(r, bits), y = rd_sb(r, bits);
			grp_new_path(g);
			g->penx = (float)x;
			g->peny = (float)y;
			grp_path(g)->sx = g->penx;
			grp_path(g)->sy = g->peny;
		}
		if ((flags & 2) && fillBits > 0) {
			grp_new_path(g);
			g->left = grp_path(g)->left = (int)rd_ub(r, fillBits) - 1;
		}
		if ((flags & 4) && fillBits > 0) {
			grp_new_path(g);
			g->right = grp_path(g)->right = (int)rd_ub(r, fillBits) - 1;
		}
		if ((flags & 8) && lineBits > 0) {
			grp_new_path(g);
			g->line = grp_path(g)->line = (int)rd_ub(r, lineBits) - 1;
		}
		if ((flags & 16) && ver >= 2) {
			g = shape_new_group(s);
			rd_fills(r, g, ver);
			rd_lines(r, g, ver);
			fillBits = (int)rd_ub(r, 4);
			lineBits = (int)rd_ub(r, 4);
		}
	}
	return s;
}

/* The tessellator: edges cut into trapezoids between the y values where
   edges start, the area between neighbours filled with the style on their
   left (or right). */
typedef struct {
	float x0, y0, x1, y1;
	int left, right, line;
} FlSeg;

typedef struct {
	float flat;
	FlGroup *out;
	FlSeg *seg;
	int nseg, capseg;
	FlPts path;
	float lx, ly;
	int left, right, line, hasFill;
} FlTess;

static void tess_add_seg(FlTess *t, float x0, float y0, float x1, float y1) {
	FlSeg s = {x0, y0, x1, y1, t->left, t->right, t->line};
	if (y1 < y0) {
		s.x0 = x1, s.x1 = x0, s.y0 = y1, s.y1 = y0;
		s.left = t->right, s.right = t->left;
	}
	if (t->nseg == t->capseg) {
		t->capseg = t->capseg ? t->capseg * 2 : 64;
		t->seg = (FlSeg *)realloc(t->seg, (size_t)t->capseg * sizeof(FlSeg));
	}
	t->seg[t->nseg++] = s;
}

static void tess_line(FlTess *t, float x, float y) {
	tess_add_seg(t, t->lx, t->ly, x, y);
	t->lx = x;
	t->ly = y;
	pts_add(&t->path, x, y);
}

static void tess_curve(FlTess *t, float sx, float sy, float cx, float cy, float ex, float ey) {
	float mx = (float)(((double)sx + ex) * 0.5), my = (float)(((double)sy + ey) * 0.5);
	float px = (float)(((double)cx + mx) * 0.5), py = (float)(((double)cy + my) * 0.5);
	float dx = (float)((double)mx - px), dy = (float)((double)my - py);
	if (t->flat > (float)((double)fabsf(dy) + fabsf(dx))) {
		tess_line(t, ex, ey);
		return;
	}
	tess_curve(t, sx, sy, (float)(((double)sx + cx) * 0.5), (float)(((double)sy + cy) * 0.5), px, py);
	tess_curve(t, px, py, (float)(((double)cx + ex) * 0.5), (float)(((double)cy + ey) * 0.5), ex, ey);
}

static FlStripper *mesh_stripper(FlGroup *g, int style) {
	for (int i = 0; i < g->nst; i++)
		if (g->st[i].style == style) return &g->st[i];
	g->st = (FlStripper *)realloc(g->st, (size_t)(g->nst + 1) * sizeof(FlStripper));
	memset(&g->st[g->nst], 0, sizeof(FlStripper));
	g->st[g->nst].style = style;
	g->st[g->nst].last = -1;
	return &g->st[g->nst++];
}

/* a trapezoid joins the strip that ends at its top edge, or starts one */
static void strip_add_trap(FlStripper *s, const float *t) {
	float ty = t[0], by = t[1], tlx = t[2], blx = t[3], trx = t[4], brx = t[5];
	FlPts *n;
	if (s->ns > 0 && tlx != trx && s->last >= -1 && s->last < s->ns) {
		for (int tried = 0; tried < s->ns; tried++) {
			int i = (s->last + tried + 1) % s->ns;
			FlPts *p = &s->strips[i];
			if (p->n >= 3 && p->p[(p->n - 2) * 2] == tlx && p->p[(p->n - 2) * 2 + 1] == ty && p->p[(p->n - 1) * 2] == trx && p->p[(p->n - 1) * 2 + 1] == ty) {
				pts_add(p, blx, by);
				pts_add(p, brx, by);
				s->last = i;
				return;
			}
		}
	}
	if (s->ns == s->cap) {
		s->cap = s->cap ? s->cap * 2 : 8;
		s->strips = (FlPts *)realloc(s->strips, (size_t)s->cap * sizeof(FlPts));
	}
	n = &s->strips[s->ns++];
	memset(n, 0, sizeof *n);
	pts_add(n, tlx, ty);
	if (tlx != trx) pts_add(n, trx, ty);
	pts_add(n, blx, by);
	pts_add(n, brx, by);
}

static int seg_by_top(const void *pa, const void *pb) {
	const FlSeg *a = (const FlSeg *)pa, *b = (const FlSeg *)pb;
	float ha, hb;
	if (b->y0 > a->y0) return -1;
	if (b->y0 < a->y0) return 1;
	ha = a->y1 - a->y0, hb = b->y1 - b->y0;
	return hb > ha ? -1 : hb < ha ? 1 : 0;
}

static int seg_by_left(const void *pa, const void *pb) {
	const FlSeg *a = (const FlSeg *)pa, *b = (const FlSeg *)pb;
	if (b->x0 > a->x0) return -1;
	if (b->x0 < a->x0) return 1;
	return b->x1 > a->x1 ? -1 : b->x1 < a->x1 ? 1 : 0;
}

static void tess_cut(FlTess *t, int first, int last, float top, float cut) {
	FlSeg *pieces;
	int n = last - first;
	if (cut == top || n <= 0) return;
	pieces = (FlSeg *)malloc((size_t)n * sizeof(FlSeg));
	for (int i = first; i < last; i++) {
		FlSeg *s = &t->seg[i];
		float h = (float)((double)s->y1 - s->y0), f = 1, x;
		if (h > 0) f = (float)(((double)cut - s->y0) / h);
		x = (float)(((double)s->x1 - s->x0) * f + s->x0);
		pieces[i - first] = *s;
		pieces[i - first].x1 = x;
		pieces[i - first].y1 = cut;
		s->x0 = x;
		s->y0 = cut;
	}
	qsort(pieces, (size_t)n, sizeof(FlSeg), seg_by_left);
	{
		int useLeft = pieces[0].left >= 0 || pieces[0].right < 0;
		for (int i = 0; i < n - 1; i++) {
			int style = useLeft ? pieces[i].left : pieces[i].right;
			if (style >= 0) {
				float tr[6] = {pieces[i].y0, pieces[i].y1, pieces[i].x0, pieces[i].x1, pieces[i + 1].x0, pieces[i + 1].x1};
				strip_add_trap(mesh_stripper(t->out, style), tr);
			}
		}
	}
	free(pieces);
}

static void tess_trapezoids(FlTess *t) {
	int cur = 0;
	if (!t->hasFill) return;
	qsort(t->seg, (size_t)t->nseg, sizeof(FlSeg), seg_by_top);
	while (cur < t->nseg) {
		float top = t->seg[cur].y0;
		int next = cur + 1;
		while (next != t->nseg && !(top < t->seg[next].y0)) next++;
		qsort(t->seg + cur, (size_t)(next - cur), sizeof(FlSeg), seg_by_top);
		if (next >= t->nseg || t->seg[next].y0 >= t->seg[cur].y1) {
			float cut = t->seg[cur].y1;
			tess_cut(t, cur, next, top, cut);
			while (cur < t->nseg && !(cut < t->seg[cur].y1)) cur++;
		} else tess_cut(t, cur, next, top, t->seg[next].y0);
	}
}

/* the group's triangle strips and outlines, made once */
static void grp_mesh(FlGroup *g, float flat) {
	FlTess t;
	if (g->meshed) return;
	g->meshed = 1;
	memset(&t, 0, sizeof t);
	t.flat = flat > 0 ? flat : 1;
	t.out = g;
	for (int i = 0; i < g->npaths; i++) {
		FlPath *p = &g->paths[i];
		if (!p->ne) continue;
		t.left = p->left;
		t.right = p->right;
		t.line = p->line;
		t.lx = p->sx;
		t.ly = p->sy;
		t.path.n = 0;
		pts_add(&t.path, t.lx, t.ly);
		if (p->left != -1 || p->right != p->left) t.hasFill = 1;
		for (int j = 0; j < p->ne; j++) {
			if (p->e[j].curve) tess_curve(&t, t.lx, t.ly, p->e[j].cx, p->e[j].cy, p->e[j].ax, p->e[j].ay);
			else tess_line(&t, p->e[j].ax, p->e[j].ay);
		}
		if (t.line >= 0 && t.path.n > 1) {
			g->ls = (FlLineStrip *)realloc(g->ls, (size_t)(g->nls + 1) * sizeof(FlLineStrip));
			g->ls[g->nls].style = t.line;
			memset(&g->ls[g->nls].pts, 0, sizeof(FlPts));
			for (int k = 0; k < t.path.n; k++) pts_add(&g->ls[g->nls].pts, t.path.p[k * 2], t.path.p[k * 2 + 1]);
			g->nls++;
		}
	}
	tess_trapezoids(&t);
	free(t.seg);
	free(t.path.p);
}

/* Gradients are drawn from a picture: 256 by 16 for a linear one, 64 by 64 for a radial one. */
static FlRgba fill_sample(const FlFill *f, int index) {
	FlRgba z = {0, 0, 0, 0};
	int i = 0;
	if (index > 255 || f->nstops <= 0) return z;
	while (i < f->nstops && f->ratio[i] < index) i++;
	if (i == f->nstops) return f->stop[f->nstops - 1];
	if (!i) return f->stop[0];
	{
		FlRgba a = f->stop[i - 1], b = f->stop[i], c;
		float t = f->ratio[i - 1] != f->ratio[i] ? (float)((double)(index - f->ratio[i - 1]) / (f->ratio[i] - f->ratio[i - 1])) : 0;
		c.r = (unsigned char)(a.r + (b.r - a.r) * t);
		c.g = (unsigned char)(a.g + (b.g - a.g) * t);
		c.b = (unsigned char)(a.b + (b.b - a.b) * t);
		c.a = (unsigned char)(a.a + (b.a - a.a) * t);
		return c;
	}
}

static unsigned rgba_px(FlRgba c) { return (unsigned)c.a << 24 | (unsigned)c.r << 16 | (unsigned)c.g << 8 | c.b; }

static FlImg *fill_gradient(FlFill *f) {
	FlImg *g;
	if (f->grad) return f->grad;
	if (f->nstops <= 1 || (f->type != 0x10 && f->type != 0x12)) return NULL;
	g = (FlImg *)malloc(sizeof *g);
	if (f->type == 0x10) {
		g->w = 256, g->h = 16;
		g->px = (unsigned *)malloc(256 * 16 * 4);
		for (int x = 0; x < 256; x++) {
			unsigned c = rgba_px(fill_sample(f, x));
			for (int y = 0; y < 16; y++) g->px[y * 256 + x] = c;
		}
	} else {
		double centre = (float)(63 * 0.5);
		g->w = g->h = 64;
		g->px = (unsigned *)malloc(64 * 64 * 4);
		for (int y = 0; y < 64; y++) {
			float ny = (float)((y - centre) / centre);
			for (int x = 0; x < 64; x++) {
				float nx = (float)((x - centre) / centre), sum = (float)((double)nx * nx + (double)ny * ny);
				int index = (int)((sum >= 0 ? sqrtf(sum) : 0) * 255.5);
				g->px[y * 64 + x] = rgba_px(fill_sample(f, index > 255 ? 255 : index));
			}
		}
	}
	f->grad = g;
	return g;
}

/* Movies and their characters. */
enum { FLC_SHAPE = 1, FLC_SPRITE, FLC_TEXT, FLC_EDIT, FLC_BUTTON, FLC_VIDEO };

/* ActionScript byte code (a copy of the tag's records up to the end action) */
typedef struct {
	unsigned char *code;
	int len;
	int lead, avail;
} FlCode;
static size_t fl_stream_total;
#define CODE_AT(c, base, pos) ((c).code = (unsigned char *)(base) + (pos), (c).lead = (int)(pos), (c).avail = (int)(fl_stream_total - (pos)))

/* a button's actions and the mouse transitions (bits of cond) that run them */
typedef struct {
	int cond;
	FlCode code;
} FlButtonCond;

typedef struct {
	int fontId;
	FlRgba color;
	float height;
	int hasX, hasY;
	float x, y;
	unsigned *glyph;
	float *advance;
	int n;
} FlTextRec;

typedef struct {
	int id;
	unsigned color;
	float blurX, blurY, angle, dist, str;
	int flags;
} FlFilt;

typedef struct {
	int hit, down, over, up;
	int charId, depth;
	FlMat m;
	FlCx cx;
	FlFilt *filt;
	int nfilt;
} FlButtonRec;

typedef struct FlMovie FlMovie;

typedef struct {
	int id, type;
	char *className;
	FlShape *shape;
	FlMovie *sprite;
	/* texts */
	float bx, by, bw, bh;
	FlMat m;
	FlTextRec *recs;
	int nrecs;
	/* edit texts */
	char *variable, *initial;
	FlRgba textColor;
	int fontId, fontHeight, align;
	/* buttons */
	FlButtonRec *brecs;
	int nbrecs;
	FlButtonCond *conds;
	int nconds;
	/* videos: the size in pixels */
	int vw, vh;
} FlChar;

/* an action of a clip event (PlaceObject's clip actions: onClipEvent) */
typedef struct {
	unsigned flags;
	FlCode code;
} FlClipAct;

typedef struct {
	int kind; /* 1 place, 2 remove, 3 background, 4 actions, 5 init actions, 6 start sound, 7 sound stream block */
	FlCode code;
	FlClipAct *acts;
	int nacts;
	int sndFlags, sndLoops, ran;
	unsigned sndIn;
	int depth, charId, placeKind;
	int hasM, hasCx, hasRatio, hasName, hasClipDepth;
	FlMat m;
	FlCx cx;
	float ratio;
	char *name;
	int clipDepth;
	FlFilt *filt;
	int nfilt, hasFilt;
	FlRgba color;
} FlTag;

typedef struct {
	char *label;
	FlTag *tags;
	int ntags;
} FlFrame;

typedef struct {
	int id;
	FlShape **glyphs;
	int n;
	float em;
} FlFont;

typedef struct {
	int id;
	FlImg *img;
} FlBitmap;

typedef struct {
	char *name;
	int id;
} FlExport;

typedef struct {
	int id;
	SndClip *clip;
	int voice; /* the voice StartSound last started */
} FlSound;

struct FlMovie {
	unsigned char *stream; /* the whole decompressed file: script jumps may leave their own tag */
	FlMovie *parent;
	int err, version, compressed;
	float fx, fy, fw, fh, rate;
	FlFrame *frames;
	int nframes, cur;
	FlChar **chars;
	int nchars;
	FlFont *fonts;
	int nfonts;
	FlBitmap *bitmaps;
	int nbitmaps;
	FlExport *exports;
	int nexports;
	unsigned char *jpegTables;
	size_t jpegTablesLen;
	FlSound *sounds; /* DefineSound: the sounds of the movie by id */
	int nsounds;
	int streamFmt, streamRate, streamIs16, streamStereo, streamId; /* SoundStreamHead: the stream the frames carry */
	FlMovie **owned; /* sprite movies, freed with this one */
	int nowned;
	unsigned char **abc; /* DoABC: the ABC files of the movie, run by avm2.c */
	size_t *abcLen;
	int nabc;
	char *docClass; /* SymbolClass: the class of character 0, the document class */
};

static void movie_free(FlMovie *m);

static FlChar *movie_char(FlMovie *m, int id) {
	for (; m; m = m->parent)
		for (int i = 0; i < m->nchars; i++)
			if (m->chars[i]->id == id) return m->chars[i];
	return NULL;
}

static FlImg *movie_bitmap(FlMovie *m, int id) {
	for (; m; m = m->parent)
		for (int i = 0; i < m->nbitmaps; i++)
			if (m->bitmaps[i].id == id) return m->bitmaps[i].img;
	return NULL;
}

static FlFont *movie_font(FlMovie *m, int id) {
	for (; m; m = m->parent)
		for (int i = 0; i < m->nfonts; i++)
			if (m->fonts[i].id == id) return &m->fonts[i];
	return NULL;
}

static FlSound *movie_sound(FlMovie *m, int id) {
	for (; m; m = m->parent)
		for (int i = 0; i < m->nsounds; i++)
			if (m->sounds[i].id == id) return &m->sounds[i];
	return NULL;
}

static int movie_export_id(FlMovie *m, const char *name) {
	for (; m; m = m->parent)
		for (int i = 0; i < m->nexports; i++)
			if (!strcmp(m->exports[i].name, name)) return m->exports[i].id;
	return 0;
}

static FlChar *movie_exported(FlMovie *m, const char *name) {
	for (; m; m = m->parent)
		for (int i = 0; i < m->nexports; i++)
			if (!_stricmp(m->exports[i].name, name)) return movie_char(m, m->exports[i].id);
	return NULL;
}

static void movie_add_char(FlMovie *m, FlChar *c) {
	m->chars = (FlChar **)realloc(m->chars, (size_t)(m->nchars + 1) * sizeof(FlChar *));
	m->chars[m->nchars++] = c;
}

static FlChar *char_new(int id, int type) {
	FlChar *c = (FlChar *)calloc(1, sizeof *c);
	c->id = id;
	c->type = type;
	c->m = fm_id();
	return c;
}

static void movie_add_named(FlMovie *m, const char *name, int id) {
	for (int i = 0; i < m->nexports; i++)
		if (!_stricmp(m->exports[i].name, name) && !strcmp(m->exports[i].name, name)) return;
	m->exports = (FlExport *)realloc(m->exports, (size_t)(m->nexports + 1) * sizeof(FlExport));
	m->exports[m->nexports].name = gui_strdup(name);
	m->exports[m->nexports++].id = id;
}

static void movie_set_frames(FlMovie *m, unsigned count) {
	if (count > 10000) return;
	if ((int)count > m->nframes) {
		m->frames = (FlFrame *)realloc(m->frames, (size_t)count * sizeof(FlFrame));
		memset(m->frames + m->nframes, 0, (size_t)(count - m->nframes) * sizeof(FlFrame));
		m->nframes = (int)count;
	}
	if (m->nframes <= 0) m->cur = -1;
	else if (m->cur < 0) m->cur = 0;
}

/* a tag that stays in the frame being read */
static void movie_add_tag(FlMovie *m, FlTag *t) {
	FlFrame *f;
	if (m->cur < 0) {
		free(t->name);
		if (t->kind == 7) free(t->code.code);
		free(t->acts);
		return;
	}
	f = &m->frames[m->cur];
	f->tags = (FlTag *)realloc(f->tags, (size_t)(f->ntags + 1) * sizeof(FlTag));
	f->tags[f->ntags++] = *t;
}

/* The values an ActionPush record pushes, as text (strings, numbers, booleans). */
static int push_values(const unsigned char *d, int len, char out[][128], int max) {
	int i = 0, n = 0;
	while (i < len && n < max) {
		int type = (signed char)d[i++];
		unsigned w;
		switch (type) {
		case 0: {
			int e = i;
			while (e < len && d[e]) e++;
			snprintf(out[n++], 128, "%.*s", e - i, (const char *)d + i);
			i = e + 1;
			break;
		}
		case 1:
			w = i + 3 < len ? (unsigned)d[i] | (unsigned)d[i + 1] << 8 | (unsigned)d[i + 2] << 16 | (unsigned)d[i + 3] << 24 : 0;
			{
				float f;
				memcpy(&f, &w, 4);
				snprintf(out[n++], 128, "%g", f);
			}
			i += 4;
			break;
		case 2:
		case 3:
			break;
		case 4:
		case 8:
			out[n++][0] = 0;
			i += 1;
			break;
		case 9:
			out[n++][0] = 0;
			i += 2;
			break;
		case 5:
			snprintf(out[n++], 128, "%d", i < len ? d[i] : 0);
			i += 1;
			break;
		case 7:
			w = i + 3 < len ? (unsigned)d[i] | (unsigned)d[i + 1] << 8 | (unsigned)d[i + 2] << 16 | (unsigned)d[i + 3] << 24 : 0;
			snprintf(out[n++], 128, "%d", (int)w);
			i += 4;
			break;
		case 6: {
			unsigned long long bits = 0;
			double v;
			for (int k = 0; k < 4 && i + k < len; k++) bits |= (unsigned long long)d[i + k] << (32 + 8 * k);
			for (int k = 0; k < 4 && i + 4 + k < len; k++) bits |= (unsigned long long)d[i + 4 + k] << (8 * k);
			memcpy(&v, &bits, 8);
			snprintf(out[n++], 128, "%g", v);
			i += 8;
			break;
		}
		default:
			break;
		}
	}
	return n;
}

/* DoAction / DoInitAction: the records are kept for the interpreter (avm1.c);
   Object.registerClass in the client's shape names a character's class. */
static void rd_actions(FlRd *r, FlMovie *m, int kind) {
	int codes[6], ncodes = 0;
	const unsigned char *data[6] = {0};
	int lens[6] = {0};
	int code;
	size_t start = r->pos;
	do {
		int len = 0;
		code = (int)rd_u8(r);
		if (code & 0x80) {
			len = (int)rd_u16(r);
			rd_align(r);
			if (ncodes < 6) {
				data[ncodes] = r->p + (r->pos < r->n ? r->pos : r->n);
				lens[ncodes] = r->pos + len <= r->n ? len : (int)(r->n - (r->pos < r->n ? r->pos : r->n));
			}
			r->pos += (size_t)len;
		}
		if (ncodes < 6) codes[ncodes] = code;
		ncodes++;
	} while (r->pos < r->n);
	if (ncodes >= 6 && codes[0] == 0x96 && codes[1] == 0x1C && codes[2] == 0x96 && codes[3] == 0x1C && codes[4] == 0x96 && codes[5] == 0x52) {
		char a[4][128], b[4][128], c[4][128];
		int na = push_values(data[0], lens[0], a, 4), nb = push_values(data[2], lens[2], b, 4), nc = push_values(data[4], lens[4], c, 4);
		if (na == 1 && nb == 3 && !strcmp(b[1], "2") && !strcmp(b[2], "Object") && nc == 1 && !strcmp(c[0], "registerClass")) {
			FlChar *ch = movie_exported(m, b[0]);
			if (ch) {
				free(ch->className);
				ch->className = gui_strdup(a[0]);
			}
		}
	}
	if (kind) {
		FlTag t;
		size_t end = r->pos < r->n ? r->pos : r->n;
		memset(&t, 0, sizeof t);
		t.kind = kind;
		t.code.len = (int)(end > start ? end - start : 0);
		CODE_AT(t.code, r->p, start);
		movie_add_tag(m, &t);
	}
}

/* The marker segments of JPEG data (tables, frame header) up to the scan, without
   start and end markers; with the scan when scan is set. Returns the bytes added. */
static size_t jpeg_segments(const unsigned char *d, size_t n, unsigned char *out, int scan) {
	size_t i = 0, len = 0;
	while (i + 1 < n) {
		int mk;
		size_t seg;
		if (d[i] != 0xFF) {
			i++;
			continue;
		}
		mk = d[i + 1];
		if (mk == 0xFF) {
			i++;
			continue;
		}
		if (mk == 0xD8 || mk == 0xD9 || mk == 0x01 || (mk >= 0xD0 && mk <= 0xD7)) {
			i += 2;
			continue;
		}
		if (i + 3 >= n) break;
		seg = 2 + ((size_t)d[i + 2] << 8 | d[i + 3]);
		if (i + seg > n) seg = n - i;
		if (mk == 0xDA) {
			/* the scan runs to the end of the picture */
			if (scan) {
				memcpy(out + len, d + i, n - i);
				len += n - i;
			}
			return len;
		}
		memcpy(out + len, d + i, seg);
		len += seg;
		i += seg;
	}
	return len;
}

/* JPEG pictures as SWF stores them, possibly with the "erroneous" header FF D9
   FF D8 or tables and picture as two streams, made into one JPEG. */
static FlImg *jpeg_decode(const unsigned char *tables, size_t tlen, const unsigned char *d, size_t n) {
	unsigned char *buf = (unsigned char *)malloc(tlen + n + 8);
	size_t len = 2;
	GuiImage *g;
	FlImg *img = NULL;
	unsigned long long key = fl_hash(fl_hash(14695981039346656037ULL, tables, tables ? tlen : 0), d, n);
	if ((img = fl_rip_get(key))) return free(buf), img;
	buf[0] = 0xFF;
	buf[1] = 0xD8;
	for (size_t q = 0; tables && q + 1 < n; q++) if (d[q] == 0xFF && d[q + 1] == 0xDB) tables = NULL;
	if (tables) len += jpeg_segments(tables, tlen, buf + len, 0);
	len += jpeg_segments(d, n, buf + len, 1);
	if (len < 4 || buf[len - 2] != 0xFF || buf[len - 1] != 0xD9) {
		buf[len++] = 0xFF;
		buf[len++] = 0xD9;
	}
	g = gdip_decode(buf, len);
	free(buf);
	if (g) {
		img = (FlImg *)malloc(sizeof *img);
		img->w = g->w;
		img->h = g->h;
		img->px = g->px;
		for (int k = 0; k < img->w * img->h; k++) img->px[k] |= 0xFF000000u;
		free(g);
	}
	return fl_rip_put(key, img);
}

static void movie_add_bitmap(FlMovie *m, int id, FlImg *img) {
	m->bitmaps = (FlBitmap *)realloc(m->bitmaps, (size_t)(m->nbitmaps + 1) * sizeof(FlBitmap));
	m->bitmaps[m->nbitmaps].id = id;
	m->bitmaps[m->nbitmaps++].img = img;
}

static void rd_glyphs(FlRd *r, FlFont *f, const unsigned *offs, int n, size_t table, int ver) {
	f->glyphs = (FlShape **)calloc((size_t)(n ? n : 1), sizeof(FlShape *));
	for (int i = 0; i < n; i++) {
		rd_align(r);
		r->pos = offs[i] + table;
		f->glyphs[i] = rd_shape(r, ver, 0);
	}
	f->n = n;
}

static int movie_read_tag(FlMovie *m, FlRd *r);

/* the drop shadow and glow filters of a list are kept; the others are read over */
static int rd_filters(FlRd *r, FlFilt **out) {
	int count = (int)rd_u8(r), kept = 0;
	*out = NULL;
	for (int i = 0; i < count; i++) {
		int id = (int)rd_u8(r);
		if (id == 0 || id == 2 || id == 3 || id == 4 || id == 7) {
			FlFilt f;
			int colors = 1;
			FlRgba c;
			memset(&f, 0, sizeof f);
			if (id == 4 || id == 7) colors = (int)rd_u8(r);
			c = rd_rgba(r);
			f.id = id, f.color = (unsigned)c.a << 24 | (unsigned)c.r << 16 | (unsigned)c.g << 8 | c.b;
			if (id == 3) rd_rgba(r);
			else if ((id == 4 || id == 7) && colors > 0)
				for (int k = 0; k < colors; k++) rd_u8(r);
			f.blurX = (float)((int)rd_u32(r) / 65536.0), f.blurY = (float)((int)rd_u32(r) / 65536.0);
			if (id != 2) f.angle = (float)((int)rd_u32(r) / 65536.0), f.dist = (float)((int)rd_u32(r) / 65536.0);
			f.str = (float)(rd_u16(r) / 256.0);
			f.flags = (int)rd_u8(r);
			if (id == 0 || id == 2) {
				*out = (FlFilt *)realloc(*out, (size_t)(kept + 1) * sizeof(FlFilt));
				(*out)[kept++] = f;
			}
		} else if (id == 1) {
			rd_u32(r), rd_u32(r), rd_u8(r);
		} else if (id == 5) {
			int cols = (int)rd_u8(r), rows = (int)rd_u8(r);
			rd_u16(r), rd_u16(r);
			for (int k = 0; k < cols * rows; k++) rd_u16(r);
			rd_rgba(r);
			rd_u8(r);
		} else if (id == 6) {
			for (int k = 0; k < 20; k++) rd_u16(r);
		}
	}
	return kept;
}

static void rd_place(FlMovie *m, FlRd *r, int ver) {
	FlTag t;
	int hasActions, hasChar, hasMove, flags = 0;
	memset(&t, 0, sizeof t);
	t.kind = 1;
	t.m = fm_id();
	t.cx = fx_id();
	hasActions = rd_flag(r);
	t.hasClipDepth = rd_flag(r);
	t.hasName = rd_flag(r);
	t.hasRatio = rd_flag(r);
	t.hasCx = rd_flag(r);
	t.hasM = rd_flag(r);
	hasChar = rd_flag(r);
	hasMove = rd_flag(r);
	if (ver >= 3) flags = (int)rd_u8(r);
	t.depth = (int)rd_u16(r);
	if (hasChar) t.charId = (int)rd_u16(r);
	if ((flags & 8) || ((flags & 16) && hasChar)) free(rd_string(r));
	if (t.hasM) t.m = rd_matrix(r);
	if (t.hasCx) t.cx = rd_cxform(r);
	if (t.hasRatio) t.ratio = (float)(rd_u16(r) / 65535.0);
	if (t.hasName) t.name = rd_string(r);
	if (t.hasClipDepth) t.clipDepth = (int)rd_u16(r);
	if (flags & 1) t.nfilt = rd_filters(r, &t.filt), t.hasFilt = 1;
	if (flags & 2) rd_u8(r);
	if (flags & 4) rd_u8(r);
	if (hasActions) {
		rd_u16(r); /* reserved */
		if (m->version >= 6) rd_u32(r);
		else rd_u16(r); /* all the events of the records */
		for (;;) {
			unsigned fl = m->version >= 6 ? rd_u32(r) : rd_u16(r), size;
			FlClipAct act;
			if (!fl || r->pos >= r->n) break;
			size = rd_u32(r);
			if (fl & (1u << 17)) {
				rd_u8(r); /* the key code */
				if (size) size--;
			}
			if (r->pos + size > r->n) size = (unsigned)(r->n - r->pos);
			act.flags = fl;
			act.code.len = (int)size;
			CODE_AT(act.code, r->p, r->pos);
			r->pos += size;
			t.acts = (FlClipAct *)realloc(t.acts, (size_t)(t.nacts + 1) * sizeof(FlClipAct));
			t.acts[t.nacts++] = act;
		}
	}
	t.placeKind = hasChar ? (hasMove ? 2 : 0) : hasMove ? 1 : -1;
	if (t.hasName && t.charId > 0) movie_add_named(m, t.name, t.charId);
	movie_add_tag(m, &t);
}

static void rd_text(FlMovie *m, FlRd *r, int ver) {
	FlChar *c = char_new((int)rd_u16(r), FLC_TEXT);
	FlTextRec style;
	int glyphBits, advBits, code, isGlyph = 0;
	memset(&style, 0, sizeof style);
	style.fontId = -1;
	style.height = 1;
	rd_rect(r, &c->bx, &c->by, &c->bw, &c->bh);
	c->m = rd_matrix(r);
	glyphBits = (int)rd_u8(r);
	advBits = (int)rd_u8(r);
	code = (int)rd_u8(r);
	while (code && r->pos <= r->n) {
		if (!isGlyph) {
			int hasX = code & 1, hasY = code >> 1 & 1, hasColor = code >> 2 & 1, hasFont = code >> 3 & 1;
			if (hasFont) style.fontId = (int)rd_u16(r);
			if (hasColor) style.color = ver >= 2 ? rd_rgba(r) : rd_rgb(r);
			style.hasX = hasX;
			style.x = hasX ? (float)rd_s16(r) : 0;
			style.hasY = hasY;
			style.y = hasY ? (float)rd_s16(r) : 0;
			if (hasFont) style.height = (float)rd_u16(r);
		} else {
			FlTextRec rec = style;
			rec.n = code;
			rec.glyph = (unsigned *)malloc((size_t)code * sizeof(unsigned));
			rec.advance = (float *)malloc((size_t)code * sizeof(float));
			for (int i = 0; i < code; i++) {
				rec.glyph[i] = rd_ub(r, glyphBits);
				rec.advance[i] = (float)rd_sb(r, advBits);
			}
			c->recs = (FlTextRec *)realloc(c->recs, (size_t)(c->nrecs + 1) * sizeof(FlTextRec));
			c->recs[c->nrecs++] = rec;
		}
		isGlyph = !isGlyph;
		code = (int)rd_u8(r);
	}
	movie_add_char(m, c);
}

/* Lossless bitmaps: zlib data with a colour table (format 3), 15-bit pixels
   (4) or 32-bit pixels (5); the alpha of version 2 is premultiplied in the file. */
static void rd_lossless(FlMovie *m, FlRd *r, size_t end, int alpha) {
	int id = (int)rd_u16(r), format = (int)rd_u8(r), w = (int)rd_u16(r), h = (int)rd_u16(r), ncolors = 0;
	size_t want, pitch;
	unsigned char *raw;
	FlImg *img;
	if (format == 3) ncolors = (int)rd_u8(r) + 1;
	unsigned long long key;
	if (w <= 0 || h <= 0 || r->pos >= end) return;
	key = fl_hash(14695981039346656037ULL ^ ((unsigned long long)format << 40 | (unsigned long long)alpha << 32 | (unsigned long long)w << 16 | (unsigned long long)h), r->p + r->pos, end - r->pos);
	if ((img = fl_rip_get(key))) return movie_add_bitmap(m, id, img);
	pitch = format == 3 ? ((size_t)w + 3) & ~(size_t)3 : format == 4 ? ((size_t)w * 2 + 3) & ~(size_t)3 : (size_t)w * 4;
	want = (size_t)ncolors * (alpha ? 4 : 3) + pitch * h;
	raw = (unsigned char *)calloc(want ? want : 1, 1);
	inflate_lenient = 1;
	inflate_zlib(r->p + r->pos, end - r->pos, raw, want);
	inflate_lenient = 0;
	img = (FlImg *)malloc(sizeof *img);
	img->w = w;
	img->h = h;
	img->px = (unsigned *)calloc((size_t)w * h, 4);
	for (int y = 0; y < h; y++)
		for (int x = 0; x < w; x++) {
			unsigned a = 255, cr = 0, cg = 0, cb = 0;
			if (format == 3) {
				int k = raw[(size_t)ncolors * (alpha ? 4 : 3) + pitch * y + x];
				if (k < ncolors) {
					const unsigned char *c = raw + (size_t)k * (alpha ? 4 : 3);
					cr = c[0], cg = c[1], cb = c[2];
					if (alpha) a = c[3];
				} else a = 0;
			} else if (format == 4) {
				const unsigned char *q = raw + pitch * y + (size_t)x * 2;
				unsigned v = (unsigned)q[0] << 8 | q[1];
				cr = (v >> 10 & 31) * 255 / 31, cg = (v >> 5 & 31) * 255 / 31, cb = (v & 31) * 255 / 31;
			} else {
				const unsigned char *q = raw + pitch * y + (size_t)x * 4;
				if (alpha) a = q[0];
				cr = q[1], cg = q[2], cb = q[3];
			}
			if (alpha && a && a < 255) {
				cr = cr * 255 / a, cg = cg * 255 / a, cb = cb * 255 / a;
				cr = cr > 255 ? 255 : cr, cg = cg > 255 ? 255 : cg, cb = cb > 255 ? 255 : cb;
			}
			img->px[(size_t)y * w + x] = a << 24 | cr << 16 | cg << 8 | cb;
		}
	free(raw);
	movie_add_bitmap(m, id, fl_rip_put(key, img));
}

static int movie_read_tag(FlMovie *m, FlRd *r) {
	unsigned hdr;
	int type, len;
	size_t end;
	if (m->err || r->pos + 2 > r->n) return 0;
	hdr = rd_u16(r);
	len = (int)(hdr & 0x3F);
	type = (int)(hdr >> 6);
	if (len == 0x3F) {
		if (r->pos + 4 > r->n) return 0;
		len = (int)rd_u32(r);
		if (len < 0) return 0;
	}
	end = r->pos + (size_t)len;
	if (end > r->n) return 0;
	size_t tagWhole = r->n;
	r->n = end;
	switch (type) {
	case 1: /* ShowFrame */
		m->cur = m->cur < 0 || m->cur >= m->nframes - 1 ? -1 : m->cur + 1;
		break;
	case 2:
	case 22:
	case 32:
	case 83: { /* DefineShape 1 to 4 (4 read as version 5) */
		FlChar *c = char_new((int)rd_u16(r), FLC_SHAPE);
		c->shape = rd_shape(r, type == 2 ? 1 : type == 22 ? 2 : type == 32 ? 3 : 5, 1);
		movie_add_char(m, c);
		break;
	}
	case 6: { /* DefineBits: the picture after the movie's JPEG tables */
		int id = (int)rd_u16(r);
		if (m->jpegTables) movie_add_bitmap(m, id, jpeg_decode(m->jpegTables, m->jpegTablesLen, r->p + r->pos, end - r->pos));
		break;
	}
	case 8: /* JPEGTables */
		free(m->jpegTables);
		m->jpegTablesLen = end - r->pos;
		m->jpegTables = (unsigned char *)malloc(m->jpegTablesLen + 1);
		memcpy(m->jpegTables, r->p + r->pos, m->jpegTablesLen);
		break;
	case 9: { /* SetBackgroundColor */
		FlTag t;
		memset(&t, 0, sizeof t);
		t.kind = 3;
		t.color = rd_rgb(r);
		movie_add_tag(m, &t);
		break;
	}
	case 10: { /* DefineFont */
		FlFont f;
		unsigned *offs;
		int n;
		size_t table;
		memset(&f, 0, sizeof f);
		f.id = (int)rd_u16(r);
		table = r->pos;
		offs = (unsigned *)malloc(sizeof(unsigned));
		offs[0] = rd_u16(r);
		n = (int)offs[0] / 2;
		offs = (unsigned *)realloc(offs, (size_t)(n ? n : 1) * sizeof(unsigned));
		for (int i = 1; i < n; i++) offs[i] = rd_u16(r);
		rd_glyphs(r, &f, offs, n, table, 1);
		free(offs);
		m->fonts = (FlFont *)realloc(m->fonts, (size_t)(m->nfonts + 1) * sizeof(FlFont));
		m->fonts[m->nfonts++] = f;
		break;
	}
	case 11:
	case 33:
		rd_text(m, r, type == 11 ? 1 : 2);
		break;
	case 12:
		rd_actions(r, m, 4);
		break;
	case 21:
	case 35: { /* DefineBitsJPEG2 and 3 (with zlib alpha) */
		int id = (int)rd_u16(r);
		size_t jl = end - r->pos;
		FlImg *img;
		if (type == 35) {
			jl = rd_u32(r);
			if (r->pos + jl > end) jl = end - r->pos;
		}
		img = jpeg_decode(NULL, 0, r->p + r->pos, jl);
		if (img && type == 35) {
			size_t at = r->pos + jl, count = (size_t)img->w * img->h;
			unsigned char *alpha = (unsigned char *)calloc(count ? count : 1, 1);
			if (at < end && !inflate_zlib(r->p + at, end - at, alpha, count))
				for (size_t k = 0; k < count; k++) img->px[k] = (img->px[k] & 0xFFFFFF) | (unsigned)alpha[k] << 24;
			free(alpha);
		}
		movie_add_bitmap(m, id, img);
		break;
	}
	case 20:
	case 36: /* DefineBitsLossless and 2, which the client does not read (as Flash shows them) */
		rd_lossless(m, r, end, type == 36);
		break;
	case 26:
	case 70:
		rd_place(m, r, type == 26 ? 2 : 3);
		break;
	case 28: { /* RemoveObject2 */
		FlTag t;
		memset(&t, 0, sizeof t);
		t.kind = 2;
		t.depth = (int)rd_u16(r);
		movie_add_tag(m, &t);
		break;
	}
	case 34: { /* DefineButton2 */
		FlChar *c = char_new((int)rd_u16(r), FLC_BUTTON);
		int flags;
		size_t at;
		unsigned off;
		rd_u8(r);
		at = r->pos;
		off = rd_u16(r);
		if (off) {
			/* the actions, each with the mouse transitions that run them (the client reads over them) */
			size_t p = at + off;
			while (p + 4 <= end) {
				unsigned next = (unsigned)r->p[p] | (unsigned)r->p[p + 1] << 8;
				size_t stop = next ? p + next : end;
				FlButtonCond bc;
				if (stop > end || stop <= p + 4) stop = end;
				bc.cond = (int)((unsigned)r->p[p + 2] | (unsigned)r->p[p + 3] << 8);
				bc.code.len = (int)(stop - p - 4);
				CODE_AT(bc.code, r->p, p + 4);
				c->conds = (FlButtonCond *)realloc(c->conds, (size_t)(c->nconds + 1) * sizeof(FlButtonCond));
				c->conds[c->nconds++] = bc;
				if (!next) break;
				p += next;
			}
		}
		flags = (int)rd_u8(r);
		while (flags && r->pos < end) {
			FlButtonRec b;
			b.hit = flags >> 3 & 1;
			b.down = flags >> 2 & 1;
			b.over = flags >> 1 & 1;
			b.up = flags & 1;
			b.charId = (int)rd_u16(r);
			b.depth = (int)rd_u16(r);
			b.m = rd_matrix(r);
			b.cx = rd_cxform(r);
			if (flags & 16) b.nfilt = rd_filters(r, &b.filt);
			else b.filt = NULL, b.nfilt = 0;
			if (flags & 32) rd_u8(r);
			c->brecs = (FlButtonRec *)realloc(c->brecs, (size_t)(c->nbrecs + 1) * sizeof(FlButtonRec));
			c->brecs[c->nbrecs++] = b;
			flags = (int)rd_u8(r);
		}
		movie_add_char(m, c);
		break;
	}
	case 37: { /* DefineEditText */
		FlChar *c = char_new((int)rd_u16(r), FLC_EDIT);
		int f1, hasLayout;
		rd_rect(r, &c->bx, &c->by, &c->bw, &c->bh);
		f1 = (int)rd_u8(r);
		hasLayout = (int)(rd_u8(r) >> 5 & 1);
		c->textColor.a = 255;
		if (f1 & 1) {
			c->fontId = (int)rd_u16(r);
			c->fontHeight = (int)rd_u16(r);
		}
		if (f1 & 4) c->textColor = rd_rgba(r);
		if (f1 & 2) rd_u16(r);
		if (hasLayout) {
			c->align = (int)rd_u8(r);
			rd_u16(r), rd_u16(r), rd_s16(r), rd_s16(r);
		}
		c->variable = rd_string(r);
		c->initial = f1 & 0x80 ? rd_string(r) : gui_strdup("");
		movie_add_char(m, c);
		break;
	}
	case 60: { /* DefineVideoStream: frames come from a NetStream (avm1.c) */
		FlChar *c = char_new((int)rd_u16(r), FLC_VIDEO);
		rd_u16(r);
		c->vw = (int)rd_u16(r);
		c->vh = (int)rd_u16(r);
		c->bw = (float)c->vw * 20;
		c->bh = (float)c->vh * 20;
		movie_add_char(m, c);
		break;
	}
	case 39: { /* DefineSprite: its tags go into its own movie */
		FlChar *c = char_new((int)rd_u16(r), FLC_SPRITE);
		FlMovie *s = (FlMovie *)calloc(1, sizeof *s);
		int frames = (int)rd_u16(r);
		s->parent = m;
		s->cur = -1;
		s->version = m->version;
		movie_set_frames(s, (unsigned)(frames > 0 ? frames : 1));
		rd_align(r);
		{
			size_t whole = r->n;
			r->n = end;
			while (r->pos < end) {
				if (!movie_read_tag(s, r)) break;
				rd_align(r);
			}
			r->n = whole;
		}
		c->sprite = s;
		m->owned = (FlMovie **)realloc(m->owned, (size_t)(m->nowned + 1) * sizeof(FlMovie *));
		m->owned[m->nowned++] = s;
		movie_add_char(m, c);
		break;
	}
	case 14: { /* DefineSound */
		int id = (int)rd_u16(r), fl = (int)rd_u8(r), fmt = fl >> 4, rate = fl >> 2 & 3, is16 = fl >> 1 & 1, stereo = fl & 1;
		unsigned samples = rd_u32(r);
		FlSound s;
		s.id = id;
		s.voice = 0;
		s.clip = snd_decode(fmt, rate, is16, stereo, r->p + r->pos, end > r->pos ? end - r->pos : 0, samples);
		m->sounds = (FlSound *)realloc(m->sounds, (size_t)(m->nsounds + 1) * sizeof(FlSound));
		m->sounds[m->nsounds++] = s;
		break;
	}
	case 15: { /* StartSound */
		FlTag t;
		int fl;
		memset(&t, 0, sizeof t);
		t.kind = 6;
		t.charId = (int)rd_u16(r);
		fl = (int)rd_u8(r);
		t.sndFlags = fl;
		if (fl & 1) t.sndIn = rd_u32(r);
		if (fl & 2) rd_u32(r);
		t.sndLoops = fl & 4 ? (int)rd_u16(r) : 1;
		movie_add_tag(m, &t);
		break;
	}
	case 18:
	case 45: { /* SoundStreamHead: the format the stream blocks of the frames are in */
		(void)rd_u8(r); /* the rate and size the file suggests for playback */
		int sf = (int)rd_u8(r);
		m->streamFmt = sf >> 4;
		m->streamRate = sf >> 2 & 3;
		m->streamIs16 = sf >> 1 & 1;
		m->streamStereo = sf & 1;
		break;
	}
	case 19: { /* SoundStreamBlock */
		FlTag t;
		memset(&t, 0, sizeof t);
		t.kind = 7;
		t.code.len = (int)(end > r->pos ? end - r->pos : 0);
		t.code.code = (unsigned char *)malloc((size_t)t.code.len + 1);
		memcpy(t.code.code, r->p + r->pos, (size_t)t.code.len);
		movie_add_tag(m, &t);
		break;
	}
	case 43: { /* FrameLabel */
		char *label = rd_string(r);
		if (m->cur >= 0) {
			free(m->frames[m->cur].label);
			m->frames[m->cur].label = label;
		} else free(label);
		break;
	}
	case 48:
	case 75: { /* DefineFont2 and 3 */
		FlFont f;
		int wide, n;
		unsigned *offs;
		size_t table;
		memset(&f, 0, sizeof f);
		f.em = type == 75 ? 20480.0f : 1024.0f;
		f.id = (int)rd_u16(r);
		wide = (int)(rd_u8(r) >> 3 & 1);
		rd_u8(r);
		{
			unsigned nl = rd_u8(r);
			r->pos += nl;
		}
		n = (int)rd_u16(r);
		table = r->pos;
		offs = (unsigned *)malloc((size_t)(n ? n : 1) * sizeof(unsigned));
		for (int i = 0; i < n; i++) offs[i] = wide ? rd_u32(r) : rd_u16(r);
		if (wide) rd_u32(r);
		else rd_u16(r);
		rd_glyphs(r, &f, offs, n, table, 2);
		free(offs);
		m->fonts = (FlFont *)realloc(m->fonts, (size_t)(m->nfonts + 1) * sizeof(FlFont));
		m->fonts[m->nfonts++] = f;
		break;
	}
	case 56: { /* ExportAssets */
		int count = (int)rd_u16(r);
		for (int i = 0; i < count; i++) {
			int id = (int)rd_u16(r);
			char *name = rd_string(r);
			movie_add_named(m, name, id);
			free(name);
		}
		break;
	}
	case 72:
	case 82: { /* DoABC2 and DoABC: an ABC file, flags and name first in DoABC2 */
		size_t body;
		if (type == 82) {
			rd_u32(r);
			free(rd_string(r));
		}
		body = end > r->pos ? end - r->pos : 0;
		m->abc = (unsigned char **)realloc(m->abc, (size_t)(m->nabc + 1) * sizeof(unsigned char *));
		m->abcLen = (size_t *)realloc(m->abcLen, (size_t)(m->nabc + 1) * sizeof(size_t));
		m->abc[m->nabc] = (unsigned char *)malloc(body ? body : 1);
		memcpy(m->abc[m->nabc], r->p + r->pos, body);
		m->abcLen[m->nabc++] = body;
		break;
	}
	case 76: { /* SymbolClass: character 0 names the document class */
		int count = (int)rd_u16(r);
		for (int i = 0; i < count && r->pos < end; i++) {
			int id = (int)rd_u16(r);
			char *name = rd_string(r);
			if (id == 0 && !m->docClass) m->docClass = name;
			else free(name);
		}
		break;
	}
	case 59: /* DoInitAction: looked at once, not kept */
		rd_u16(r);
		rd_actions(r, m, 5);
		break;
	default:
		break;
	}
	rd_align(r);
	r->n = tagWhole;
	r->pos = end;
	return 1;
}

static FlMovie *movie_load(const unsigned char *data, size_t n) {
	FlMovie *m;
	FlRd r;
	unsigned char *body = NULL;
	unsigned fileLen;
	if (n < 21 || (data[0] != 'F' && data[0] != 'C') || data[1] != 'W' || data[2] != 'S') return NULL;
	m = (FlMovie *)calloc(1, sizeof *m);
	m->cur = -1;
	m->compressed = data[0] == 'C';
	m->version = (signed char)data[3];
	fileLen = (unsigned)data[4] | (unsigned)data[5] << 8 | (unsigned)data[6] << 16 | (unsigned)data[7] << 24;
	memset(&r, 0, sizeof r);
	r.p = data;
	r.n = n;
	r.pos = 8;
	if (m->compressed) {
		size_t want = fileLen > 8 ? fileLen - 8 : 0;
		body = (unsigned char *)malloc(want ? want : 1);
		inflate_produced = 0;
		if (!want || inflate_zlib(data + 8, n - 8, body, want) || inflate_produced != want) {
			free(body);
			m->err = 2;
			return m;
		}
		r.p = body;
		r.n = want;
		r.pos = 0;
	} else {
		body = (unsigned char *)malloc(n);
		memcpy(body, data, n);
		r.p = body;
	}
	m->stream = body;
	fl_stream_total = r.n;
	rd_rect(&r, &m->fx, &m->fy, &m->fw, &m->fh);
	m->rate = (float)(rd_u16(&r) / 256.0);
	movie_set_frames(m, rd_u16(&r));
	while (movie_read_tag(m, &r)) {
	}
	return m;
}

static void movie_free(FlMovie *m) {
	if (!m) return;
	free(m->stream);
	for (int i = 0; i < m->nabc; i++) free(m->abc[i]);
	free(m->abc), free(m->abcLen), free(m->docClass);
	for (int i = 0; i < m->nframes; i++) {
		for (int j = 0; j < m->frames[i].ntags; j++) {
			FlTag *tg = &m->frames[i].tags[j];
			free(tg->name);
			if (tg->kind == 7) free(tg->code.code);
			free(tg->acts);
		}
		free(m->frames[i].tags);
		free(m->frames[i].label);
	}
	free(m->frames);
	for (int i = 0; i < m->nchars; i++) {
		FlChar *c = m->chars[i];
		shape_free(c->shape);
		for (int j = 0; j < c->nrecs; j++) free(c->recs[j].glyph), free(c->recs[j].advance);
		free(c->recs);
		free(c->brecs);
		free(c->conds);
		free(c->variable);
		free(c->initial);
		free(c->className);
		free(c);
	}
	free(m->chars);
	for (int i = 0; i < m->nfonts; i++) {
		for (int j = 0; j < m->fonts[i].n; j++) shape_free(m->fonts[i].glyphs[j]);
		free(m->fonts[i].glyphs);
	}
	free(m->fonts);
	for (int i = 0; i < m->nbitmaps; i++) img_free(m->bitmaps[i].img);
	free(m->bitmaps);
	for (int i = 0; i < m->nexports; i++) free(m->exports[i].name);
	free(m->exports);
	free(m->jpegTables);
	for (int i = 0; i < m->nsounds; i++) {
		snd_stop_clip(m->sounds[i].clip);
		snd_free(m->sounds[i].clip);
	}
	free(m->sounds);
	if (m->streamId) snd_stream_close(m->streamId);
	for (int i = 0; i < m->nowned; i++) movie_free(m->owned[i]);
	free(m->owned);
	free(m);
}

/* Clips: the display list of a movie, a character placed at a depth, or a sprite's timeline. */
typedef struct FlClip FlClip;

typedef struct FlPlayer FlPlayer;

typedef struct {
	FlChar *ch;
	FlClip *owner;
	FlClip *spriteClip; /* a sprite in a button */
	void **recInst;     /* a button's records: FlInst * each */
	int nrec;
	void *stream; /* a video: the NetStream attached (an AvObj of avm1.c) */
} FlInst;

struct FlClip {
	FlMovie *movie; /* the timeline: the root's movie or a sprite's */
	int charId;
	FlInst *inst;
	FlClip *parent;
	int depth;
	FlCx cx;
	FlMat m;
	float ratio;
	int clipDepth;
	FlClip **list;
	int nlist;
	FlRgba bg;
	int cur, playing, looping, visible, stopPending;
	int fOn, fHide;
	FlFilt *filt;
	int nfilt, fBusy;
	float fDist, fAngle, fAlpha, fBlurX, fBlurY, fStr;
	unsigned fColor;
	char *name;
	int root;
	FlClip *under; /* the root's: the button clip under the mouse, and the button held */
	int mdown;
	FlPlayer *player; /* the root's player */
	void *obj;        /* the script object of the clip (avm1.c), made when a script reaches it */
	int bstate;       /* a button: 0 idle, 1 over, 2 down, 3 down with the mouse outside */
	int scripted;     /* a script moved, scaled, turned or coloured the clip: the timeline no longer does */
	int fresh;        /* placed during this frame: it moves on from the next one */
	FlShape *draw;    /* what scripts drew with the drawing API */
	FlImg *bmp;       /* attachBitmap: a BitmapData shown at the clip origin */
	int drawFill, drawLine;
	float fillSx, fillSy;
	FlClipAct *acts;  /* onClipEvent actions of the placing (owned by the tag) */
	FlChar *ownChar; /* the character of a text field a script made */
	int nacts;
};

static void clip_free(FlClip *c);
static void clip_goto(FlClip *c, int frame);
static FlClip *clip_timeline(FlClip *c);
static void clip_rewind(FlClip *c, int frame, int raise);
static void av_clip_gone(FlClip *c);
static void av_queue(FlClip *c, FlCode *code);

/* the events of a clip's actions (the flag bits of PlaceObject's clip events) */
enum { CE_LOAD = 1, CE_ENTER = 2, CE_UNLOAD = 4, CE_MMOVE = 8, CE_MDOWN = 16, CE_MUP = 32, CE_KDOWN = 64, CE_KUP = 128, CE_DATA = 256, CE_INIT = 512, CE_PRESS = 1024, CE_RELEASE = 2048, CE_RELOUT = 4096, CE_ROLLOVER = 8192, CE_ROLLOUT = 16384, CE_DRAGOVER = 32768, CE_DRAGOUT = 65536 };

static unsigned fl_ngen;
static FlClip *clip_new(void) {
	fl_ngen++;
	FlClip *c = (FlClip *)calloc(1, sizeof *c);
	c->depth = -1;
	c->cur = -1;
	c->playing = c->looping = c->visible = 1;
	c->cx = fx_id();
	c->m = fm_id();
	return c;
}

static FlClip *clip_root(FlClip *c) {
	while (c->parent) c = c->parent;
	return c;
}

static void inst_free(FlInst *i) {
	if (!i) return;
	clip_free(i->spriteClip);
	for (int k = 0; k < i->nrec; k++) inst_free((FlInst *)i->recInst[k]);
	free(i->recInst);
	free(i);
}

static void list_clear(FlClip *c) {
	for (int i = 0; i < c->nlist; i++) clip_free(c->list[i]);
	free(c->list);
	c->list = NULL;
	c->nlist = 0;
	c->bg.r = c->bg.g = c->bg.b = c->bg.a = 255;
}

static void clip_free(FlClip *c) {
	fl_ngen++;
	if (!c) return;
	av_clip_gone(c);
	shape_free(c->draw);
	if (c->ownChar) {
		free(c->ownChar->initial);
		free(c->ownChar->variable);
		free(c->ownChar);
	}
	inst_free(c->inst);
	list_clear(c);
	free(c->name);
	free(c);
}

static FlClip *list_at(FlClip *c, int depth, int create) {
	fl_ngen++;
	if ((unsigned)depth > 0x1FFFF || (!create && depth >= c->nlist)) return NULL;
	if (depth >= c->nlist) {
		c->list = (FlClip **)realloc(c->list, (size_t)(depth + 1) * sizeof(FlClip *));
		memset(c->list + c->nlist, 0, (size_t)(depth + 1 - c->nlist) * sizeof(FlClip *));
		c->nlist = depth + 1;
	}
	if (!c->list[depth] && create) {
		c->list[depth] = clip_new();
		c->list[depth]->depth = depth;
		c->list[depth]->parent = c;
	}
	return c->list[depth];
}

static FlInst *inst_new(FlChar *ch, FlClip *owner) {
	FlInst *i;
	if (!ch) return NULL;
	i = (FlInst *)calloc(1, sizeof *i);
	i->ch = ch;
	i->owner = owner;
	return i;
}

/* a button's record characters, made once */
static void button_records(FlInst *b, FlMovie *movie) {
	if (b->nrec || !movie) return;
	b->nrec = b->ch->nbrecs;
	b->recInst = (void **)calloc((size_t)(b->nrec ? b->nrec : 1), sizeof(void *));
	for (int k = 0; k < b->nrec; k++) {
		FlChar *ch = movie_char(movie, b->ch->brecs[k].charId);
		if (ch) b->recInst[k] = inst_new(ch, b->owner);
	}
}

/* the character of a placed clip: a sprite becomes the clip's own timeline */
static FlChar *clip_char(FlClip *c) {
	FlChar *ch = NULL;
	if (!c->charId) return NULL;
	for (FlClip *q = c->parent; q && !ch; q = q->parent)
		if (q->movie) ch = movie_char(q->movie, c->charId);
	return ch;
}

static void clip_instantiate(FlClip *c) {
	FlMovie *movie;
	FlChar *ch;
	if (c->movie) {
		if (clip_root(c) != c) return;
		movie = c->movie;
	} else {
		if (!c->parent) return;
		movie = c->parent->movie;
		for (FlClip *q = c->parent; q && !movie; q = q->parent) movie = q->movie;
	}
	if (!movie || c->inst || c->charId <= 0) return;
	ch = movie_char(movie, c->charId);
	if (!ch && clip_root(c)->movie) ch = movie_char(clip_root(c)->movie, c->charId);
	if (getenv("FLASH_DBG") && c->charId == 195) fprintf(stderr, "inst 195 ch=%p type=%d\n", (void *)ch, ch ? ch->type : -1);
	if (!ch) return;
	if (ch->type == FLC_SPRITE) {
		c->movie = ch->sprite;
		c->playing = 1;
		c->fresh = 1;
		clip_goto(c, 0);
		return;
	}
	c->inst = inst_new(ch, c);
	if (c->inst && ch->type == FLC_BUTTON) button_records(c->inst, movie);
}

static void clip_set_char(FlClip *c, int id) {
	if (c->movie && !id && clip_root(c) != c) {
		c->movie = NULL;
		c->cur = -1;
	}
	c->charId = id;
	inst_free(c->inst);
	c->inst = NULL;
	clip_instantiate(c);
}

static void clip_reset(FlClip *c) {
	fl_ngen++;
	clip_set_char(c, 0);
	free(c->name);
	c->name = NULL;
	c->ratio = 0;
	c->visible = 1;
	c->clipDepth = 0;
	c->filt = NULL;
	c->nfilt = 0;
	c->m = fm_id();
	c->cx = fx_id();
}

static void av_instantiate(FlClip *c);
static void av_run_inits(FlClip *c);
static void tag_execute(FlTag *t, FlClip *list, int raise) {
	switch (t->kind) {
	case 1: {
		int isNew = t->placeKind == 0 || t->placeKind == 2;
		FlClip *c = list_at(list, t->depth, 1);
		if (!c) break;
		if (isNew) {
			FlMat om = c->m;
			FlCx ocx = c->cx;
			int keep = t->placeKind == 2 && c->charId > 0 && !c->scripted;
			clip_reset(c);
			if (keep) c->m = om, c->cx = ocx;
			c->scripted = 0;
			c->acts = t->acts;
			c->nacts = t->nacts;
		}
		if (t->hasM && !c->scripted) c->m = t->m;
		if (t->hasCx && !c->scripted) c->cx = t->cx;
		if (t->hasRatio) c->ratio = t->ratio;
		if (t->hasClipDepth) c->clipDepth = t->clipDepth;
			if (t->hasFilt) c->filt = t->filt, c->nfilt = t->nfilt;
		if (t->hasName) {
			free(c->name);
			c->name = gui_strdup(t->name), fl_ngen++;
		}
		if (isNew) {
			clip_set_char(c, t->charId);
			if (raise) av_instantiate(c);
			/* load and initialize actions run once the frame is in place */
			if (raise)
				for (int i = 0; i < c->nacts; i++)
					if (c->acts[i].flags & (CE_LOAD | CE_INIT)) av_queue(c, &c->acts[i].code);
		}
		break;
	}
	case 2:
		if (t->depth >= 0 && t->depth < list->nlist && list->list[t->depth]) {
			clip_free(list->list[t->depth]);
			list->list[t->depth] = NULL, fl_ngen++;
		}
		break;
	case 3:
		list->bg = t->color;
		break;
	case 4:
	case 5:
		/* the frame's script runs once the frame is in place (avm1.c); the
		   frames a jump passes over run none; init actions run once */
		if (t->kind == 5 && t->ran) break;
		if (raise) t->ran = t->kind == 5, av_queue(list, &t->code);
		break;
	case 6: { /* StartSound */
		FlSound *s = raise ? movie_sound(list->movie, t->charId) : NULL;
		if (!s || !s->clip) break;
		if (t->sndFlags & 0x20) {
			snd_stop_clip(s->clip);
			break;
		}
		if ((t->sndFlags & 0x10) && s->voice && snd_playing(s->voice)) break;
		s->voice = snd_play(s->clip, t->sndIn / 44100.0, t->sndLoops, 1.0, 0.0);
		break;
	}
	case 7: { /* SoundStreamBlock: the stream plays as the frames come */
		FlMovie *m = list->movie;
		const unsigned char *d = t->code.code;
		int n = t->code.len;
		if (!raise || !m || n <= 0) break;
		if (!m->streamId) m->streamId = snd_stream_open(m->streamFmt, m->streamRate, m->streamIs16, m->streamStereo);
		if (m->streamFmt == 2) {
			/* the sample count and the seek that start the block */
			if (n <= 4) break;
			d += 4, n -= 4;
		}
		if (m->streamId) snd_stream_push(m->streamId, d, (size_t)n);
		break;
	}
	}
}

static void clip_advance(FlClip *c, int raise, int children) {
	FlMovie *m = c->movie;
	if (m && m->nframes > 0) {
		int prev = c->cur;
		if (c->playing) {
			c->cur = prev + 1;
			if (c->cur >= m->nframes) {
				if (c->looping) c->cur = 0;
				else c->playing = 0;
			}
			if (c->playing && c->cur != prev) {
				/* back at the start the display list is what the first frame has, as a
				   jump to it makes it in Flash */
				if (prev >= 0 && c->cur < prev) clip_rewind(c, c->cur, raise);
				else if (c->cur >= 0 && c->cur < m->nframes) {
					if (prev < 0) list_clear(c);
					FlFrame *f = &m->frames[c->cur];
					for (int i = 0; i < f->ntags; i++) if (f->tags[i].kind == 5) tag_execute(&f->tags[i], c, 1);
					if (raise) av_run_inits(c);
					for (int i = 0; i < f->ntags; i++) if (f->tags[i].kind != 5) tag_execute(&f->tags[i], c, raise);
				}
			}
		}
	}
	if (children)
		for (int i = 0; i < c->nlist; i++)
			if (c->list[i]) {
				if (c->list[i]->fresh) c->list[i]->fresh = 0;
				else clip_advance(c->list[i], 1, 1);
			}
}

static FlClip *clip_timeline(FlClip *c) { return !c->movie && c->parent ? c->parent : c; }

/* A jump back: the display list becomes what the timeline has at the frame,
   keeping the clips that are still there with the same character (and what
   scripts did to them), as Flash does, then the frame's script runs. */
typedef struct {
	int used, charId, clipDepth;
	FlMat m;
	FlCx cx;
	float ratio;
	const char *name;
	FlClipAct *acts;
	int nacts;
} FlPlaced;

static void clip_rewind(FlClip *c, int frame, int raise) {
	FlMovie *m = c->movie;
	FlPlaced *s = NULL;
	int ns = 0;
	for (int f = 0; f <= frame; f++)
		for (int i = 0; i < m->frames[f].ntags; i++) {
			FlTag *t = &m->frames[f].tags[i];
			FlPlaced *e;
			if ((t->kind != 1 && t->kind != 2) || t->depth < 0 || t->depth > 0x1FFFF) continue;
			if (t->depth >= ns) {
				s = (FlPlaced *)realloc(s, (size_t)(t->depth + 1) * sizeof(FlPlaced));
				memset(s + ns, 0, (size_t)(t->depth + 1 - ns) * sizeof(FlPlaced));
				ns = t->depth + 1;
			}
			e = &s[t->depth];
			if (t->kind == 2) {
				e->used = 0;
				continue;
			}
			if (t->placeKind == 0 || t->placeKind == 2) {
				FlMat om = e->m;
				FlCx ocx = e->cx;
				int keep = t->placeKind == 2 && e->used;
				memset(e, 0, sizeof *e);
				e->used = 1;
				e->charId = t->charId;
				e->m = keep ? om : fm_id();
				e->cx = keep ? ocx : fx_id();
				e->acts = t->acts;
				e->nacts = t->nacts;
			} else if (!e->used) continue;
			if (t->hasM) e->m = t->m;
			if (t->hasCx) e->cx = t->cx;
			if (t->hasRatio) e->ratio = t->ratio;
			if (t->hasClipDepth) e->clipDepth = t->clipDepth;
			if (t->hasName) e->name = t->name;
		}
	for (int d = 0; d < (ns > c->nlist ? ns : c->nlist); d++) {
		FlPlaced *e = d < ns ? &s[d] : NULL;
		FlClip *k = d < c->nlist ? c->list[d] : NULL;
		if (!e || !e->used) {
			if (k) {
				clip_free(k);
				c->list[d] = NULL, fl_ngen++;
			}
			continue;
		}
		if (!k || k->charId != e->charId) {
			if (k) {
				clip_free(k);
				c->list[d] = NULL, fl_ngen++;
			}
			k = list_at(c, d, 1);
			k->m = e->m;
			k->cx = e->cx;
			k->ratio = e->ratio;
			k->clipDepth = e->clipDepth;
			k->name = e->name ? gui_strdup(e->name) : NULL, fl_ngen++;
			k->acts = e->acts;
			k->nacts = e->nacts;
			clip_set_char(k, e->charId);
			if (raise) av_instantiate(k);
		} else if (!k->scripted) {
			k->m = e->m;
			k->cx = e->cx;
		}
	}
	free(s);
	c->cur = frame;
	for (int i = 0; i < m->frames[frame].ntags; i++)
		if (m->frames[frame].tags[i].kind == 4 || m->frames[frame].tags[i].kind == 5) tag_execute(&m->frames[frame].tags[i], c, raise);
}

static void clip_goto(FlClip *c, int frame) {
	FlMovie *m = c->movie;
	if (!m) return;
	if (frame < 0 || frame > m->nframes) {
		c->cur = -1;
		return;
	}
	if (frame < c->cur && frame < m->nframes) {
		clip_rewind(c, frame, 1);
		return;
	}
	if (frame != c->cur) {
		int was = c->playing, target = frame - 1;
		c->playing = 1;
		while (c->cur < target) {
			int before = c->cur;
			c->playing = 1;
			clip_advance(c, 0, 0);
			if (c->cur <= before) break;
		}
		c->playing = 1;
		clip_advance(c, 1, 0);
		c->playing = was;
		c->cur = frame;
	}
}

static int button_active(FlInst *b, int hitFirst);

static void fl_draw_clip_to_image(FlClip *c, FlImg *im, FlMat m, FlMovie *movie);
#include "avm1.c"
#include "avm2.c"
#include "avm2vm.c"
#include "flv.c"

/* Drawing. */
typedef struct {
	Canvas *cv;
	FlMat m;
	FlCx cx;
	FlMovie *movie;
	int glyphs; /* a text is drawn: shapes without fill styles take glyphColor */
	FlRgba glyphColor;
	/* masks (a clip with clipDepth hides the clips above it outside its shape,
	   as Flash does; the client draws a mask as a plain shape): pixels are drawn
	   only where mask is set, and while a mask is made its shape goes into maskOut */
	unsigned char *mask, *maskOut;
} FlCtx;

static void fl_put(FlCtx *x, int px, int py, unsigned p) {
	Canvas *cv = x->cv;
	size_t i = (size_t)py * cv->w + px;
	if (x->mask && !x->mask[i]) return;
	if (x->maskOut) {
		/* a mask is its shape, whatever the colour or alpha of its fill */
		x->maskOut[i] = 255;
		return;
	}
	p = cv_modp(cv, p);
	cv->px[i] = p >> 24 == 255 ? p : blend(cv->px[i], p);
}

/* A triangle with whole-number corners: the pixels whose centres are inside;
   each pixel gets a colour, or the texel of tex at inv(screen) mapped by tm. */
/* a texel, or the four around the position mixed (smoothed fills); a repeating fill wraps, the others take the edge */
static unsigned fl_sample(const FlImg *tex, double u, double v, int tflags) {
	int repeat = tflags & 2;
	if (!(tflags & 1)) {
		int iu = (int)u - (u < (int)u), iv = (int)v - (v < (int)v);
		if (repeat) {
			iu %= tex->w, iv %= tex->h;
			if (iu < 0) iu += tex->w;
			if (iv < 0) iv += tex->h;
		} else {
			iu = iu < 0 ? 0 : iu >= tex->w ? tex->w - 1 : iu;
			iv = iv < 0 ? 0 : iv >= tex->h ? tex->h - 1 : iv;
		}
		return tex->px[iv * tex->w + iu];
	} else {
		double fu = u - 0.5, fv = v - 0.5, fx, fy, wsum = 0, a = 0, r = 0, g = 0, b = 0;
		int x0 = (int)fu - (fu < (int)fu), y0 = (int)fv - (fv < (int)fv);
		fx = fu - x0, fy = fv - y0;
		if (fx == 0 && fy == 0) {
			int xi = x0, yi = y0;
			unsigned p;
			if (repeat) {
				xi %= tex->w, yi %= tex->h;
				if (xi < 0) xi += tex->w;
				if (yi < 0) yi += tex->h;
			} else {
				xi = xi < 0 ? 0 : xi >= tex->w ? tex->w - 1 : xi;
				yi = yi < 0 ? 0 : yi >= tex->h ? tex->h - 1 : yi;
			}
			p = tex->px[yi * tex->w + xi];
			return p >> 24 ? p : 0;
		}
		if (x0 >= 0 && y0 >= 0 && x0 + 1 < tex->w && y0 + 1 < tex->h) {
			const unsigned *q = tex->px + (size_t)y0 * tex->w + x0;
			unsigned pp[4] = {q[0], q[1], q[tex->w], q[tex->w + 1]};
			for (int k = 0; k < 4; k++) {
				double w = (k & 1 ? fx : 1 - fx) * (k >> 1 ? fy : 1 - fy), pa = (pp[k] >> 24) * w;
				a += pa;
				r += (pp[k] >> 16 & 255) * pa;
				g += (pp[k] >> 8 & 255) * pa;
				b += (pp[k] & 255) * pa;
			}
			if (a <= 0) return 0;
			return (unsigned)(a + 0.5) << 24 | (unsigned)(r / a + 0.5) << 16 | (unsigned)(g / a + 0.5) << 8 | (unsigned)(b / a + 0.5);
		}
		for (int k = 0; k < 4; k++) {
			int xi = x0 + (k & 1), yi = y0 + (k >> 1);
			double w = (k & 1 ? fx : 1 - fx) * (k >> 1 ? fy : 1 - fy);
			unsigned p;
			double pa;
			if (repeat) {
				xi %= tex->w, yi %= tex->h;
				if (xi < 0) xi += tex->w;
				if (yi < 0) yi += tex->h;
			} else {
				xi = xi < 0 ? 0 : xi >= tex->w ? tex->w - 1 : xi;
				yi = yi < 0 ? 0 : yi >= tex->h ? tex->h - 1 : yi;
			}
			p = tex->px[yi * tex->w + xi];
			pa = (p >> 24) * w;
			a += pa;
			r += (p >> 16 & 255) * pa;
			g += (p >> 8 & 255) * pa;
			b += (p & 255) * pa;
			wsum += w;
		}
		(void)wsum;
		if (a <= 0) return 0;
		return (unsigned)(a + 0.5) << 24 | (unsigned)(r / a + 0.5) << 16 | (unsigned)(g / a + 0.5) << 8 | (unsigned)(b / a + 0.5);
	}
}

static void fl_triangle(FlCtx *x, int x0, int y0, int x1, int y1, int x2, int y2, unsigned flat, FlImg *tex, const FlMat *tm, int tflags) {
	GuiRect b = cv_bounds(x->cv);
	int top, bot;
	if (y1 < y0) {
		int t = x0;
		x0 = x1, x1 = t, t = y0, y0 = y1, y1 = t;
	}
	if (y2 < y0) {
		int t = x0;
		x0 = x2, x2 = t, t = y0, y0 = y2, y2 = t;
	}
	if (y2 < y1) {
		int t = x1;
		x1 = x2, x2 = t, t = y1, y1 = y2, y2 = t;
	}
	if (y2 == y0) return;
	top = y0 > b.y0 ? y0 : b.y0;
	bot = y2 < b.y1 ? y2 : b.y1;
	for (int y = top; y < bot; y++) {
		double cy = y + 0.5, xa, xb;
		int s, e;
		xa = x0 + (x2 - x0) * (cy - y0) / (y2 - y0);
		if (cy < y1) xb = y1 == y0 ? x1 : x0 + (x1 - x0) * (cy - y0) / (y1 - y0);
		else xb = y2 == y1 ? x1 : x1 + (x2 - x1) * (cy - y1) / (y2 - y1);
		if (xb < xa) {
			double t = xa;
			xa = xb, xb = t;
		}
		s = (int)ceil(xa - 0.5);
		e = (int)ceil(xb - 0.5);
		if (s < b.x0) s = b.x0;
		if (e > b.x1) e = b.x1;
		if (!tex) {
			if (!x->mask && !x->maskOut && !x->cv->mod) {
				unsigned *row = x->cv->px + (size_t)y * x->cv->w;
				if (flat >> 24 == 255) for (int px = s; px < e; px++) row[px] = flat;
				else for (int px = s; px < e; px++) row[px] = blend(row[px], flat);
			} else for (int px = s; px < e; px++) fl_put(x, px, y, flat);
			continue;
		}
		{
			/* the texture position steps along the row */
			double u, v;
			float fu, fv;
			fm_apply(tm, (float)(s + 0.5), (float)cy, &fu, &fv);
			u = fu, v = fv;
			for (int px = s; px < e; px++, u += tm->a, v += tm->c) {
				unsigned t = fl_sample(tex, u, v, tflags);
				if (x->cx.ident && t >> 24 == 255 && !x->cv->mod && !x->mask && !x->maskOut) x->cv->px[y * x->cv->w + px] = t;
				else {
					FlRgba c;
					c.a = (unsigned char)(t >> 24), c.r = (unsigned char)(t >> 16), c.g = (unsigned char)(t >> 8), c.b = (unsigned char)t;
					fl_put(x, px, y, fx_pixel(&x->cx, c));
				}
			}
		}
	}
}

static void fl_whole(const FlMat *m, float x, float y, int *ox, int *oy) {
	float tx, ty;
	fm_apply(m, x, y, &tx, &ty);
	*ox = (int)tx;
	*oy = (int)ty;
}

static void fl_strips(FlCtx *x, FlGroup *g) {
	for (int i = 0; i < g->nst; i++) {
		FlStripper *s = &g->st[i];
		FlFill *f = s->style >= 0 && s->style < g->nfills ? &g->fills[s->style] : NULL;
		FlFill glyph;
		FlImg *tex = NULL;
		FlMat tm = fm_id(), inv;
		unsigned flat = 0;
		int tflags = 1; /* smoothed: gradients, and bitmaps of fill types 0x40 and 0x41 */
		if (!f) {
			if (!x->glyphs) continue;
			memset(&glyph, 0, sizeof glyph);
			glyph.type = -1;
			glyph.color = x->glyphColor;
			f = &glyph;
		}
		if (f->bitmapId || f->userImg) {
			tex = f->userImg ? f->userImg : movie_bitmap(x->movie, f->bitmapId);
			tm = f->bm;
			/* 0x40 repeating and 0x41 clipped are smoothed; 0x42 and 0x43 are not; 0x40 and 0x42 repeat */
			tflags = f->userImg ? 1 | (f->userTile ? 2 : 0) : (f->type == 0x40 || f->type == 0x41 ? 1 : 0) | (f->type == 0x40 || f->type == 0x42 ? 2 : 0);
		} else {
			tex = fill_gradient(f);
			tm = f->gm;
		}
		if (tex) {
			inv = fm_inverse(&x->m);
			fm_concat(&tm, &inv);
		} else if (f->bitmapId) {
			/* a bitmap the movie does not have: white */
			FlRgba white = {255, 255, 255, 255};
			flat = fx_pixel(&x->cx, white);
		} else flat = fx_pixel(&x->cx, f->color);
		for (int k = 0; k < s->ns; k++) {
			FlPts *p = &s->strips[k];
			int ax, ay, bx, by;
			if (p->n < 3) continue;
			fl_whole(&x->m, p->p[0], p->p[1], &ax, &ay);
			fl_whole(&x->m, p->p[2], p->p[3], &bx, &by);
			for (int j = 2; j < p->n; j++) {
				int cx, cy;
				fl_whole(&x->m, p->p[j * 2], p->p[j * 2 + 1], &cx, &cy);
				fl_triangle(x, ax, ay, bx, by, cx, cy, flat, tex, &tm, tflags);
				ax = bx, ay = by, bx = cx, by = cy;
			}
		}
	}
}

/* a line of a width in pixels between two points of the shape */
static void fl_line(FlCtx *x, float x0, float y0, float x1, float y1, float width, unsigned col) {
	float ax, ay, bx, by, dx, dy, len, nx, ny, h = width < 1 ? 0.5f : width / 2;
	int p[8];
	fm_apply(&x->m, x0, y0, &ax, &ay);
	fm_apply(&x->m, x1, y1, &bx, &by);
	dx = bx - ax, dy = by - ay;
	len = sqrtf(dx * dx + dy * dy);
	if (len <= 0) return;
	nx = -dy / len * h, ny = dx / len * h;
	p[0] = (int)floorf(ax + nx + 0.5f), p[1] = (int)floorf(ay + ny + 0.5f);
	p[2] = (int)floorf(bx + nx + 0.5f), p[3] = (int)floorf(by + ny + 0.5f);
	p[4] = (int)floorf(bx - nx + 0.5f), p[5] = (int)floorf(by - ny + 0.5f);
	p[6] = (int)floorf(ax - nx + 0.5f), p[7] = (int)floorf(ay - ny + 0.5f);
	fl_triangle(x, p[0], p[1], p[2], p[3], p[4], p[5], col, NULL, NULL, 0);
	fl_triangle(x, p[0], p[1], p[4], p[5], p[6], p[7], col, NULL, NULL, 0);
}

static void fl_group(FlCtx *x, FlGroup *g) {
	grp_mesh(g, 10.0f);
	fl_strips(x, g);
	for (int i = 0; i < g->nls; i++) {
		FlLineStrip *l = &g->ls[i];
		FlLine *st = l->style >= 0 && l->style < g->nlines ? &g->lines[l->style] : NULL;
		unsigned col;
		if (!st || l->pts.n < 2) continue;
		col = fx_pixel(&x->cx, st->color);
		for (int k = 1; k < l->pts.n; k++) fl_line(x, l->pts.p[(k - 1) * 2], l->pts.p[(k - 1) * 2 + 1], l->pts.p[k * 2], l->pts.p[k * 2 + 1], (float)(st->width / 20.0) * sqrtf(fabsf(x->m.a * x->m.d - x->m.b * x->m.c)) * 20, col);
	}
}

static void fl_shape(FlCtx *x, FlShape *s) {
	for (int i = 0; i < s->ngroups; i++) fl_group(x, &s->groups[i]);
}

static int fl_aa;

static void fl_glyph(FlCtx *x, FlShape *s) {
	float lx = 1e30f, ly = 1e30f, hx = -1e30f, hy = -1e30f, px[4], py[4];
	int X0 = 1 << 30, Y0 = 1 << 30, X1 = -(1 << 30), Y1 = -(1 << 30), w, h;
	GuiRect cb;
	Canvas tc;
	FlCtx t;
	unsigned *acc;
	if (!fl_aa || x->maskOut || x->cv->mod) return fl_shape(x, s);
	for (int i = 0; i < s->ngroups; i++)
		for (int j = 0; j < s->groups[i].npaths; j++) {
			FlPath *q = &s->groups[i].paths[j];
			if (q->sx < lx) lx = q->sx;
			if (q->sx > hx) hx = q->sx;
			if (q->sy < ly) ly = q->sy;
			if (q->sy > hy) hy = q->sy;
			for (int k = 0; k < q->ne; k++) {
				float xs[3] = {q->e[k].ax, q->e[k].cx, q->e[k].ax}, ys[3] = {q->e[k].ay, q->e[k].cy, q->e[k].ay};
				for (int m = 0; m < 3; m++) {
					if (xs[m] < lx) lx = xs[m];
					if (xs[m] > hx) hx = xs[m];
					if (ys[m] < ly) ly = ys[m];
					if (ys[m] > hy) hy = ys[m];
				}
			}
		}
	if (lx > hx) return;
	fm_apply(&x->m, lx, ly, &px[0], &py[0]), fm_apply(&x->m, hx, ly, &px[1], &py[1]), fm_apply(&x->m, hx, hy, &px[2], &py[2]), fm_apply(&x->m, lx, hy, &px[3], &py[3]);
	for (int k = 0; k < 4; k++) {
		int fx0 = (int)floorf(px[k]) - 1, fy0 = (int)floorf(py[k]) - 1, fx1 = (int)ceilf(px[k]) + 1, fy1 = (int)ceilf(py[k]) + 1;
		if (fx0 < X0) X0 = fx0;
		if (fy0 < Y0) Y0 = fy0;
		if (fx1 > X1) X1 = fx1;
		if (fy1 > Y1) Y1 = fy1;
	}
	cb = cv_bounds(x->cv);
	if (X0 < cb.x0) X0 = cb.x0;
	if (Y0 < cb.y0) Y0 = cb.y0;
	if (X1 > cb.x1) X1 = cb.x1;
	if (Y1 > cb.y1) Y1 = cb.y1;
	w = X1 - X0, h = Y1 - Y0;
	if (w <= 0 || h <= 0) return;
	if ((long long)w * h > 40000) return fl_shape(x, s);
	memset(&tc, 0, sizeof tc);
	tc.w = w * 4, tc.h = h * 4;
	tc.px = (unsigned *)calloc((size_t)tc.w * tc.h, 4);
	tc.clip = rect_make(0, 0, tc.w, tc.h);
	t = *x;
	t.cv = &tc, t.mask = NULL, t.maskOut = NULL;
	t.m.a *= 4, t.m.b *= 4, t.m.c *= 4, t.m.d *= 4;
	t.m.tx = (x->m.tx - X0) * 4, t.m.ty = (x->m.ty - Y0) * 4;
	fl_shape(&t, s);
	acc = tc.px;
	for (int j = 0; j < h; j++)
		for (int i = 0; i < w; i++) {
			unsigned sa = 0, sr = 0, sg = 0, sb = 0, o;
			size_t di = (size_t)(Y0 + j) * x->cv->w + X0 + i;
			if (x->mask && !x->mask[di]) continue;
			for (int v = 0; v < 4; v++)
				for (int u = 0; u < 4; u++) {
					unsigned c = acc[(size_t)(j * 4 + v) * tc.w + i * 4 + u];
					sa += c >> 24, sr += c >> 16 & 255, sg += c >> 8 & 255, sb += c & 255;
				}
			if (!sa) continue;
			o = (sa / 16) << 24 | (sr / 16) << 16 | (sg / 16) << 8 | sb / 16;
			x->cv->px[di] = blend(x->cv->px[di], o);
		}
	free(tc.px);
}

static void clip_render(FlClip *c, FlCtx x);

/* the active record of a button: down while pressed, over under the mouse,
   else up, as Flash shows them (the client needs script handlers on the clip
   before the mouse counts); the hit area first when asked */
static int button_active(FlInst *b, int hitFirst) {
	FlClip *root = b->owner ? clip_root(b->owner) : NULL;
	int over = root && root->under == b->owner, down = over && root->mdown, up = !over;
	if (hitFirst)
		for (int k = 0; k < b->nrec; k++) {
			FlButtonRec *r = &b->ch->brecs[k];
			if (r->hit && b->recInst[k]) return k;
		}
	for (int pass = 0; pass < 2; pass++)
		for (int k = 0; k < b->nrec; k++) {
			FlButtonRec *r = &b->ch->brecs[k];
			int want = pass ? r->up : down ? r->down : over ? r->over : up && r->up;
			if (want && b->recInst[k]) return k;
		}
	return -1;
}

/* Placed filters: the object is drawn into a buffer of its own size, its shadow or glow is made from the
   alpha of that, and the layers go under the object. */
static void fl_blur_pass(const float *src, float *dst, int w, int h, int r, int horiz) {
	int n = horiz ? w : h, lines = horiz ? h : w, step = horiz ? 1 : w, adv = horiz ? w : 1;
	for (int l = 0; l < lines; l++) {
		const float *s0 = src + (size_t)l * adv;
		float *d0 = dst + (size_t)l * adv;
		double acc = 0;
		for (int k = -r; k <= r; k++) if (k >= 0 && k < n) acc += s0[(size_t)k * step];
		for (int k = 0; k < n; k++) {
			int add = k + r + 1, drop = k - r;
			d0[(size_t)k * step] = (float)(acc / (2 * r + 1));
			if (add < n) acc += s0[(size_t)add * step];
			if (drop >= 0) acc -= s0[(size_t)drop * step];
		}
	}
}

typedef void (*FlDrawFn)(void *arg, FlCtx x);
static void fl_filtered(FlCtx x, const FlFilt *fl, int nf, float bx0, float by0, float bx1, float by1, FlDrawFn fn, void *arg) {
	float xs[4], ys[4], sx0, sy0, sx1, sy1, sc = sqrtf(fabsf(x.m.a * x.m.d - x.m.b * x.m.c)) * 20;
	int pad = 0, w, h, rx0, ry0, rx1, ry1;
	Canvas tcv = *x.cv;
	FlCtx tx = x;
	float *a0, *a1, *a2;
	size_t n;
	fm_apply(&x.m, bx0, by0, &xs[0], &ys[0]);
	fm_apply(&x.m, bx1, by0, &xs[1], &ys[1]);
	fm_apply(&x.m, bx0, by1, &xs[2], &ys[2]);
	fm_apply(&x.m, bx1, by1, &xs[3], &ys[3]);
	sx0 = sx1 = xs[0], sy0 = sy1 = ys[0];
	for (int q = 1; q < 4; q++) {
		if (xs[q] < sx0) sx0 = xs[q];
		if (xs[q] > sx1) sx1 = xs[q];
		if (ys[q] < sy0) sy0 = ys[q];
		if (ys[q] > sy1) sy1 = ys[q];
	}
	for (int k = 0; k < nf; k++) {
		int ps = fl[k].flags & 31 ? fl[k].flags & 31 : 1, e = (int)((fl[k].blurX > fl[k].blurY ? fl[k].blurX : fl[k].blurY) * sc / 2 + 0.5f) * ps + (int)(fabsf(fl[k].dist) * sc + 1);
		if (e > pad) pad = e;
	}
	pad += 2;
	rx0 = (int)floorf(sx0) - pad, ry0 = (int)floorf(sy0) - pad, rx1 = (int)ceilf(sx1) + pad, ry1 = (int)ceilf(sy1) + pad;
	{
		GuiRect b = cv_bounds(x.cv);
		if (rx0 < b.x0) rx0 = b.x0;
		if (ry0 < b.y0) ry0 = b.y0;
		if (rx1 > b.x1) rx1 = b.x1;
		if (ry1 > b.y1) ry1 = b.y1;
	}
	w = rx1 - rx0, h = ry1 - ry0;
	if (w <= 0 || h <= 0) return;
	n = (size_t)w * h;
	tcv.w = w, tcv.h = h, tcv.mod = 0;
	tcv.clip = rect_make(0, 0, w, h);
	tcv.px = (unsigned *)calloc(n + 1, 4);
	tx.cv = &tcv, tx.mask = NULL, tx.maskOut = NULL;
	tx.m.tx -= (float)rx0, tx.m.ty -= (float)ry0;
	fn(arg, tx);
	a0 = (float *)malloc((n + 1) * sizeof(float)), a1 = (float *)malloc((n + 1) * sizeof(float)), a2 = (float *)malloc((n + 1) * sizeof(float));
	for (size_t i = 0; i < n; i++) a0[i] = (tcv.px[i] >> 24) / 255.0f;
	for (int k = 0; k < nf; k++) {
		const FlFilt *f = &fl[k];
		int ps = f->flags & 31 ? f->flags & 31 : 1, rx = (int)(f->blurX * sc / 2 + 0.5f), ry = (int)(f->blurY * sc / 2 + 0.5f);
		int ox = f->id == 0 ? (int)lroundf(cosf(f->angle) * f->dist * sc) : 0, oy = f->id == 0 ? (int)lroundf(sinf(f->angle) * f->dist * sc) : 0;
		float ca = (f->color >> 24) / 255.0f;
		if (f->flags & 0xC0) continue;
		memcpy(a1, a0, n * sizeof(float));
		for (int q = 0; q < ps; q++) {
			fl_blur_pass(a1, a2, w, h, rx, 1);
			fl_blur_pass(a2, a1, w, h, ry, 0);
		}
		for (int j = 0; j < h; j++) {
			int Y = ry0 + j, sy = j - oy;
			if (sy < 0 || sy >= h) continue;
			for (int i = 0; i < w; i++) {
				int X = rx0 + i, sx = i - ox;
				float ea;
				size_t di;
				unsigned al, src;
				if (sx < 0 || sx >= w) continue;
				ea = a1[(size_t)sy * w + sx] * f->str * ca;
				if (ea <= 0) continue;
				al = (unsigned)((ea > 1 ? 1 : ea) * 255 + 0.5f);
				if (!al) continue;
				di = (size_t)Y * x.cv->w + X;
				if (x.mask && !x.mask[di]) continue;
				src = al << 24 | ((f->color >> 16 & 255) * al / 255) << 16 | ((f->color >> 8 & 255) * al / 255) << 8 | (f->color & 255) * al / 255;
				x.cv->px[di] = blend(x.cv->px[di], src);
			}
		}
	}
	for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) {
		unsigned p = tcv.px[(size_t)j * w + i];
		size_t di = (size_t)(ry0 + j) * x.cv->w + rx0 + i;
		if (!(p >> 24) || (x.mask && !x.mask[di])) continue;
		x.cv->px[di] = p >> 24 == 255 ? p : blend(x.cv->px[di], p);
	}
	free(tcv.px), free(a0), free(a1), free(a2);
}

static void fl_clip_cb(void *arg, FlCtx tx) { clip_render((FlClip *)arg, tx); }
typedef struct { FlInst *i; FlButtonRec *r; } FlRecArg;
static void inst_draw(FlInst *i, FlCtx x);
static void fl_rec_cb(void *arg, FlCtx tx) {
	FlRecArg *a = (FlRecArg *)arg;
	if (!a->r->m.ident) fm_concat(&tx.m, &a->r->m);
	if (!a->r->cx.ident) fx_concat(&tx.cx, &a->r->cx);
	inst_draw(a->i, tx);
}

static void inst_draw(FlInst *i, FlCtx x) {
	FlChar *ch = i->ch;
	switch (ch->type) {
	case FLC_SHAPE:
		if (ch->shape) fl_shape(&x, ch->shape);
		break;
	case FLC_TEXT: {
		float penx = 0, peny = 0;
		x.glyphs = 1;
		/* the matrix of the text itself, as DefineText gives it */
		if (!ch->m.ident) fm_concat(&x.m, &ch->m);
		for (int r = 0; r < ch->nrecs; r++) {
			FlTextRec *rec = &ch->recs[r];
			FlFont *font = movie_font(x.movie, rec->fontId);
			if (!font) continue;
			float scale = (float)(rec->height / (font->em > 0 ? font->em : 1024.0));
			if (rec->hasX) penx = rec->x;
			if (rec->hasY) peny = rec->y;
			x.glyphColor = rec->color;
			for (int k = 0; k < rec->n; k++) {
				int gi = (int)rec->glyph[k];
				FlCtx gx = x;
				FlMat gm = fm_id();
				if (gi < 0 || gi >= font->n || !font->glyphs[gi]) continue;
				fm_translate(&gm, penx, peny);
				fm_scale(&gm, scale);
				fm_concat(&gx.m, &gm);
				fl_glyph(&gx, font->glyphs[gi]);
				penx = (float)(rec->advance[k] + (double)penx);
			}
		}
		break;
	}
	case FLC_EDIT: {
		/* An edit field shows its variable, text a script set, or the text of the
		   file, in the font height, colour, alignment and font of the field, a
		   TextFormat a script gave it, from its top-left corner inside a two-pixel
		   margin, with the border and background scripts asked for (the client
		   draws the file's text in Arial 24 through a scale of 16, ignoring all
		   of that). */
		AvEditStyle st;
		char *text;
		const char *t;
		int size, line;
		float sx, sy, ex, ey, scale;
		unsigned col;
		if (x.maskOut) break;
		av_edit_style(i->owner, ch, &st);
		if (st.background || st.border) {
			int q[8];
			fl_whole(&x.m, ch->bx, ch->by, &q[0], &q[1]);
			fl_whole(&x.m, ch->bx + ch->bw, ch->by, &q[2], &q[3]);
			fl_whole(&x.m, ch->bx + ch->bw, ch->by + ch->bh, &q[4], &q[5]);
			fl_whole(&x.m, ch->bx, ch->by + ch->bh, &q[6], &q[7]);
			if (st.background) {
				FlRgba bg = {(unsigned char)(st.backgroundColor >> 16), (unsigned char)(st.backgroundColor >> 8), (unsigned char)st.backgroundColor, 255};
				unsigned px = fx_pixel(&x.cx, bg);
				fl_triangle(&x, q[0], q[1], q[2], q[3], q[4], q[5], px, NULL, NULL, 0);
				fl_triangle(&x, q[0], q[1], q[4], q[5], q[6], q[7], px, NULL, NULL, 0);
			}
			if (st.border) {
				FlRgba bc = {(unsigned char)(st.borderColor >> 16), (unsigned char)(st.borderColor >> 8), (unsigned char)st.borderColor, 255};
				unsigned px = fx_pixel(&x.cx, bc);
				fl_line(&x, ch->bx, ch->by, ch->bx + ch->bw, ch->by, 1, px);
				fl_line(&x, ch->bx + ch->bw, ch->by, ch->bx + ch->bw, ch->by + ch->bh, 1, px);
				fl_line(&x, ch->bx + ch->bw, ch->by + ch->bh, ch->bx, ch->by + ch->bh, 1, px);
				fl_line(&x, ch->bx, ch->by + ch->bh, ch->bx, ch->by, 1, px);
			}
		}
		text = av_edit_text(i->owner, ch);
		t = text;
		scale = sqrtf(x.m.c * x.m.c + x.m.d * x.m.d);
		size = (int)(st.height * scale + 0.5);
		if (size < 1 || !*t) {
			free(text);
			break;
		}
		col = 0xFF000000u | (st.color & 0xFFFFFF);
		if (!st.useColor) col = (unsigned)ch->textColor.a << 24 | (unsigned)ch->textColor.r << 16 | (unsigned)ch->textColor.g << 8 | ch->textColor.b;
		text_font(font_get(st.face, size, st.bold && st.italic ? "bi" : st.bold ? "b" : st.italic ? "i" : ""));
		line = 0;
		while (*t) {
			const char *e = t;
			int n;
			while (*e && *e != '\r' && *e != '\n') e++;
			n = (int)(e - t);
			if (n == 0) line++;
			while (n > 0) {
				/* a word-wrapped line breaks at the last space that fits */
				int take = n, shown, w, left;
				float room;
				fm_apply(&x.m, ch->bx + 40, ch->by + 40 + (float)line * st.height * 1.15f, &sx, &sy);
				fm_apply(&x.m, ch->bx + ch->bw - 40, ch->by, &ex, &ey);
				room = ex - sx;
				if (st.wrap && text_width8(t, n) > room) {
					int cut = -1;
					for (int k = 1; k <= n; k++)
						if (t[k - 1] == ' ' && text_width8(t, k - 1) <= room) cut = k;
					if (cut > 0) take = cut;
				}
				shown = take;
				while (shown > 0 && t[shown - 1] == ' ') shown--;
				w = text_width8(t, shown);
				left = st.align == 1 ? (int)ex - w : st.align == 2 ? (int)((sx + ex - w) / 2) : (int)sx;
				if (shown > 0) cv_text(x.cv, t, shown, left, (int)sy - 1, col);
				t += take;
				n -= take;
				line++;
			}
			t = *e == '\r' && e[1] == '\n' ? e + 2 : *e ? e + 1 : e;
		}
		text_font(NULL);
		free(text);
		break;
	}
	case FLC_VIDEO: {
		/* the frame of the NetStream attached, over the video's rectangle */
		AvObj *ns = (AvObj *)i->stream;
		FlImg *img = ns && ns->stream ? ns->stream->img : NULL;
		int p[8];
		FlMat tm, inv;
		if (!img || ch->vw <= 0 || ch->vh <= 0) break;
		fl_whole(&x.m, 0, 0, &p[0], &p[1]);
		fl_whole(&x.m, (float)ch->vw * 20, 0, &p[2], &p[3]);
		fl_whole(&x.m, (float)ch->vw * 20, (float)ch->vh * 20, &p[4], &p[5]);
		fl_whole(&x.m, 0, (float)ch->vh * 20, &p[6], &p[7]);
		tm = fm_id();
		tm.a = (float)img->w / (ch->vw * 20.0f);
		tm.d = (float)img->h / (ch->vh * 20.0f);
		tm.ident = 0;
		inv = fm_inverse(&x.m);
		fm_concat(&tm, &inv);
		fl_triangle(&x, p[0], p[1], p[2], p[3], p[4], p[5], 0, img, &tm, 1);
		fl_triangle(&x, p[0], p[1], p[4], p[5], p[6], p[7], 0, img, &tm, 1);
		break;
	}
	case FLC_BUTTON: {
		int n = 0, ord[64];
		FlClip *root = i->owner ? clip_root(i->owner) : NULL;
		int over = root && root->under == i->owner, down = over && root->mdown;
		button_records(i, x.movie);
		for (int pass = 0; pass < 2 && !n; pass++)
			for (int k = 0; k < i->nrec && n < 64; k++) if ((pass ? ch->brecs[k].up : down ? ch->brecs[k].down : over ? ch->brecs[k].over : ch->brecs[k].up) && i->recInst[k]) ord[n++] = k;
		for (int a = 1; a < n; a++) for (int b = a; b > 0 && ch->brecs[ord[b]].depth < ch->brecs[ord[b - 1]].depth; b--) { int t = ord[b]; ord[b] = ord[b - 1]; ord[b - 1] = t; }
		for (int a = 0; a < n; a++) {
			FlCtx y = x;
			FlButtonRec *r = &ch->brecs[ord[a]];
				if (r->nfilt && !x.maskOut) {
					float lx0, ly0, lx1, ly1;
					FlInst *ri = (FlInst *)i->recInst[ord[a]];
					if (inst_bounds(ri, &lx0, &ly0, &lx1, &ly1)) {
						FlRecArg ra;
						float xs[4], ys[4], mx0, my0, mx1, my1;
						ra.i = ri, ra.r = r;
						fm_apply(&r->m, lx0, ly0, &xs[0], &ys[0]), fm_apply(&r->m, lx1, ly0, &xs[1], &ys[1]), fm_apply(&r->m, lx0, ly1, &xs[2], &ys[2]), fm_apply(&r->m, lx1, ly1, &xs[3], &ys[3]);
						mx0 = mx1 = xs[0], my0 = my1 = ys[0];
						for (int q = 1; q < 4; q++) {
							if (xs[q] < mx0) mx0 = xs[q];
							if (xs[q] > mx1) mx1 = xs[q];
							if (ys[q] < my0) my0 = ys[q];
							if (ys[q] > my1) my1 = ys[q];
						}
						fl_filtered(x, r->filt, r->nfilt, mx0, my0, mx1, my1, fl_rec_cb, &ra);
						continue;
					}
				}
			if (!r->m.ident) fm_concat(&y.m, &r->m);
			if (!r->cx.ident) fx_concat(&y.cx, &r->cx);
			inst_draw((FlInst *)i->recInst[ord[a]], y);
		}
		break;
	}
	case FLC_SPRITE:
		/* a sprite in a button plays from its first frame in a clip of its own */
		if (!i->spriteClip && ch->sprite) {
			i->spriteClip = clip_new();
			i->spriteClip->movie = ch->sprite;
			i->spriteClip->parent = i->owner;
			clip_goto(i->spriteClip, 0);
			i->spriteClip->playing = 1;
		}
		if (i->spriteClip) clip_render(i->spriteClip, x);
		break;
	}
}

static void clip_render(FlClip *c, FlCtx x);
static void clip_render_shadow(FlClip *c, FlCtx x) {
	Canvas tcv = *x.cv;
	FlCtx tx = x;
	size_t n = (size_t)x.cv->w * x.cv->h;
	int rx = (int)(c->fBlurX / 2 + 0.5f), ry = (int)(c->fBlurY / 2 + 0.5f), ox = (int)(c->fDist * cosf(c->fAngle * 3.14159265f / 180) + (c->fDist < 0 ? -0.5f : 0.5f)), oy = (int)(c->fDist * sinf(c->fAngle * 3.14159265f / 180) + (c->fDist < 0 ? -0.5f : 0.5f));
	float *a0 = (float *)calloc(n + 1, sizeof(float)), *a1 = (float *)calloc(n + 1, sizeof(float));
	tcv.px = (unsigned *)calloc(n + 1, 4);
	tx.cv = &tcv, tx.mask = NULL;
	c->fOn = 0;
	clip_render(c, tx);
	c->fOn = 1;
	for (size_t i = 0; i < n; i++) a0[i] = (tcv.px[i] >> 24) / 255.0f;
	for (int y = 0; y < x.cv->h; y++)
		for (int px = 0; px < x.cv->w; px++) {
			float t = 0;
			for (int k = -rx; k <= rx; k++) if (px + k >= 0 && px + k < x.cv->w) t += a0[(size_t)y * x.cv->w + px + k];
			a1[(size_t)y * x.cv->w + px] = t / (2 * rx + 1);
		}
	for (int y = 0; y < x.cv->h; y++)
		for (int px = 0; px < x.cv->w; px++) {
			float t = 0;
			int sx = px - ox, sy = y - oy;
			for (int k = -ry; k <= ry; k++) if (sy + k >= 0 && sy + k < x.cv->h && sx >= 0 && sx < x.cv->w) t += a1[(size_t)(sy + k) * x.cv->w + sx];
			t = t / (2 * ry + 1) * c->fStr * c->fAlpha;
			if (t > 0 && (!x.mask || x.mask[(size_t)y * x.cv->w + px])) {
				size_t i = (size_t)y * x.cv->w + px;
				x.cv->px[i] = blend(x.cv->px[i], ((unsigned)((t > 1 ? 1 : t) * 255) << 24) | (c->fColor & 0xFFFFFF));
			}
		}
	if (!c->fHide)
		for (size_t i = 0; i < n; i++) if (tcv.px[i] >> 24 && (!x.mask || x.mask[i])) x.cv->px[i] = blend(x.cv->px[i], tcv.px[i]);
	free(a0), free(a1), free(tcv.px);
}

static void clip_render(FlClip *c, FlCtx x) {
	if (!c->visible) return;
	if (c->fOn && !x.maskOut) return clip_render_shadow(c, x);
	if (c->nfilt && !c->fBusy && !x.maskOut) {
		float bx0, by0, bx1, by1;
		if (clip_bounds(c, &bx0, &by0, &bx1, &by1)) {
			c->fBusy = 1;
			fl_filtered(x, c->filt, c->nfilt, bx0, by0, bx1, by1, fl_clip_cb, c);
			c->fBusy = 0;
			return;
		}
	}
	if (!c->cx.ident) fx_concat(&x.cx, &c->cx);
	if (!c->m.ident) fm_concat(&x.m, &c->m);
	/* fonts and bitmaps are looked up in the timeline's movie and the ones it is in */
	if (c->movie) x.movie = c->movie;
	if (c->draw) fl_shape(&x, c->draw);
	if (c->bmp) {
		FlMat tm = fm_id(), inv = fm_inverse(&x.m);
		int ax, ay, bx, by, cx, cy, dx, dy;
		tm.a = tm.d = 0.05f, tm.ident = 0;
		fm_concat(&tm, &inv);
		fl_whole(&x.m, 0, 0, &ax, &ay), fl_whole(&x.m, c->bmp->w * 20.0f, 0, &bx, &by), fl_whole(&x.m, c->bmp->w * 20.0f, c->bmp->h * 20.0f, &cx, &cy), fl_whole(&x.m, 0, c->bmp->h * 20.0f, &dx, &dy);
		fl_triangle(&x, ax, ay, bx, by, cx, cy, 0, c->bmp, &tm, 1);
		fl_triangle(&x, ax, ay, cx, cy, dx, dy, 0, c->bmp, &tm, 1);
	}
	if (c->inst) inst_draw(c->inst, x);
	else if (c->cur >= 0) {
		for (int i = 0; i < c->nlist; i++) {
			FlClip *k = c->list[i];
			if (!k) continue;
			if (k->clipDepth > 0) {
				/* a mask: its shape, then the clips up to its clip depth inside it */
				unsigned char *mk;
				FlCtx mx = x, in = x;
				if (x.maskOut) continue;
				mk = (unsigned char *)calloc((size_t)x.cv->w * x.cv->h, 1);
				mx.maskOut = mk;
				clip_render(k, mx);
				in.mask = mk;
				while (i + 1 < c->nlist && i + 1 <= k->clipDepth) {
					i++;
					if (c->list[i]) clip_render(c->list[i], in);
				}
				free(mk);
			} else clip_render(k, x);
		}
	}
}

static void fl_draw_clip_to_image(FlClip *c, FlImg *im, FlMat m, FlMovie *movie) {
	Canvas cv;
	FlCtx x;
	FlMat keep = c->m, s = fm_id();
	s.a = s.d = 0.05f, s.ident = 0;
	memset(&cv, 0, sizeof cv);
	cv.w = im->w, cv.h = im->h, cv.px = im->px, cv.clip.x1 = im->w, cv.clip.y1 = im->h;
	memset(&x, 0, sizeof x);
	x.cv = &cv, x.cx = fx_id(), x.movie = c->movie ? c->movie : movie, x.m = m;
	fm_concat(&x.m, &s);
	{
		int vis = c->visible;
		c->visible = 1;
		c->m = fm_id();
		clip_render(c, x);
		c->m = keep;
		c->visible = vis;
	}
}

/* the button clip under a point of the screen, topmost first; m is what the
   clip's parent is drawn through */
static FlClip *clip_hit(FlClip *c, FlMat m, float px, float py) {
	if (!c->visible) return NULL;
	if (!c->m.ident) fm_concat(&m, &c->m);
	if (c->inst && c->inst->ch->type == FLC_BUTTON) {
		FlInst *b = c->inst;
		int k;
		FlInst *ri;
		FlMat rm = m, inv;
		float lx, ly;
		button_records(b, c->parent ? c->parent->movie : NULL);
		k = button_active(b, 1);
		if (k < 0) return NULL;
		ri = (FlInst *)b->recInst[k];
		if (!b->ch->brecs[k].m.ident) fm_concat(&rm, &b->ch->brecs[k].m);
		if (rm.a * rm.d - rm.b * rm.c > -1e-9f && rm.a * rm.d - rm.b * rm.c < 1e-9f) return NULL;
		inv = fm_inverse(&rm);
		fm_apply(&inv, px, py, &lx, &ly);
		if (ri->ch->type == FLC_SHAPE && ri->ch->shape) {
			FlShape *s = ri->ch->shape;
			if (av_diag > 2) fprintf(stderr, "btn %s l=%g,%g b=%g,%g,%g,%g rec=%g,%g,%g,%g,%g,%g m=%g,%g,%g,%g,%g,%g\n", c->name ? c->name : "-", lx, ly, s->bx, s->by, s->bw, s->bh, b->ch->brecs[k].m.a, b->ch->brecs[k].m.b, b->ch->brecs[k].m.c, b->ch->brecs[k].m.d, b->ch->brecs[k].m.tx, b->ch->brecs[k].m.ty, m.a, m.b, m.c, m.d, m.tx, m.ty);
			if (lx >= s->bx && lx < s->bx + s->bw && ly >= s->by && ly < s->by + s->bh) return c;
		}
		return NULL;
	}
	if (!c->inst && c->cur >= 0)
		for (int i = c->nlist - 1; i >= 0; i--) {
			FlClip *hit = c->list[i] ? clip_hit(c->list[i], m, px, py) : NULL;
			if (hit) return hit;
		}
	if (av_has_handler(c)) {
		/* a clip with onPress and the like is hit inside its bounds */
		float x0, y0, x1, y1, lx, ly;
		FlMat inv = fm_inverse(&m);
		fm_apply(&inv, px, py, &lx, &ly);
		if (av_diag > 2) { int ok = clip_local_bounds(c, &x0, &y0, &x1, &y1); fprintf(stderr, "hit? %s ok=%d l=%g,%g b=%g,%g,%g,%g\n", c->name ? c->name : "-", ok, lx, ly, x0, y0, x1, y1); }
		if (clip_local_bounds(c, &x0, &y0, &x1, &y1) && lx >= x0 && lx < x1 && ly >= y0 && ly < y1) return c;
	}
	return NULL;
}

/* The player: the root clip with the movie, its scripts and
   streams. path is the movie's file, with FlashVars after a ?; they become
   variables of the root, as a page's movie url gives them. */
static FlPlayer *flash_player_open(const unsigned char *data, size_t n, const char *path, long long now) {
	FlPlayer *p;
	FlMovie *m = movie_load(data, n);
	const char *q = strchr(path, '?'), *slash = NULL;
	if (!m) return NULL;
	p = (FlPlayer *)calloc(1, sizeof *p);
	p->movie = m;
	p->now = now;
	p->map = fm_id();
	for (const char *s = path; *s && s != q; s++)
		if (*s == '/' || *s == '\\') slash = s;
	if (slash) snprintf(p->base, sizeof p->base, "%.*s", (int)(slash - path + 1), path);
	p->global = av_new(p, AVK_OBJECT);
	av_init_globals(p);
	p->root = clip_new();
	p->root->root = 1;
	p->root->player = p;
	p->root->movie = m;
	if (q) {
		/* name=value&name=value, url-decoded */
		const char *s = q + 1;
		while (*s) {
			const char *e = strchr(s, '&'), *eq;
			char name[256], value[1024];
			size_t len = e ? (size_t)(e - s) : strlen(s), k = 0;
			eq = memchr(s, '=', len);
			snprintf(name, sizeof name, "%.*s", eq ? (int)(eq - s) : (int)len, s);
			if (eq)
				for (const char *v = eq + 1; v < s + len && k < sizeof value - 1; v++) {
					if (*v == '%' && v + 2 < s + len) {
						char hex[3] = {v[1], v[2], 0};
						value[k++] = (char)strtol(hex, NULL, 16);
						v += 2;
					} else value[k++] = *v == '+' ? ' ' : *v;
				}
			value[k] = 0;
			if (*name) {
				AvVal v = av_str(value);
				av_set_prop(av_clip_obj(p->root), name, v);
				av_drop(&v);
			}
			s += len + (e ? 1 : 0);
		}
	}
	clip_goto(p->root, 0);
	p->root->playing = 1;
	av_run_queue(p);
	return p;
}

static void flash_player_free(FlPlayer *p) {
	if (!p) return;
	clip_free(p->root);
	av_free_all(p);
	movie_free(p->movie);
	for (int i = 0; i < p->nloaded; i++) movie_free(p->loaded[i]);
	free(p->loaded);
	free(p->jobs);
	free(p);
}

/* the movie moves on at its own frame rate, as Flash plays it (the client
   moves it a frame for every frame it draws); scripts run after each frame,
   streams keep their own time */
static void flash_player_tick(FlPlayer *p, long long now, int playing) {
	double rate = p->movie->rate > 0 ? p->movie->rate : 12, frame = 1000.0 / rate;
	long long step = p->now ? now - p->now : 0;
	int steps;
	p->now = now;
	av_sim_ms = (double)now;
	if (!p->last) p->last = now;
	flv_tick_all(p, step);
	av_run_intervals(p);
	av_poll_keys(p);
	av_run_queue(p);
	steps = (int)((now - p->last) / frame);
	if (steps <= 0) return;
	p->last += (long long)(steps * frame);
	if (steps > 4) steps = 4;
	while (playing && steps-- > 0) {
		clip_advance(p->root, 1, 1);
		av_run_queue(p);
		av_enter_frame(p, p->root);
		av_run_queue(p);
	}
}

/* The movie's frame in the rectangle, as large as fits without changing its
   shape and centred (Flash's "show all"; the client stretches it), and
   nothing drawn outside the rectangle. */
static void flash_player_draw(FlPlayer *p, Canvas *cv, GuiRect r) {
	FlCtx x;
	GuiRect keep = cv->clip;
	FlMovie *m = p->movie;
	float s, w, h;
	if (m->fw <= 0 || m->fh <= 0) return;
	memset(&x, 0, sizeof x);
	x.cv = cv;
	x.cx = fx_id();
	x.movie = m;
	s = (float)rw(r) / m->fw < (float)rh(r) / m->fh ? (float)rw(r) / m->fw : (float)rh(r) / m->fh;
	w = m->fw * s, h = m->fh * s;
	fm_rect_mapping(&x.m, m->fx, m->fy, m->fw, m->fh, r.x0 + (rw(r) - w) / 2, r.y0 + (rh(r) - h) / 2, w, h);
	p->map = x.m;
	cv->clip = rect_and(cv->clip, r);
	clip_render(p->root, x);
	cv->clip = keep;
}

/* The mouse at a point of the screen: 0 move, 1 press, 2 release. Buttons
   change state and run their actions; a dragged clip follows. */
static void flash_player_mouse(FlPlayer *p, int kind, int x, int y) {
	FlMat inv = fm_inverse(&p->map);
	fm_apply(&inv, (float)x, (float)y, &p->mx, &p->my);
	p->root->under = clip_hit(p->root, p->map, (float)x, (float)y);
	if (av_diag > 1) fprintf(stderr, "mouse kind=%d x=%d y=%d under=%s char=%d\n", kind, x, y, p->root->under && p->root->under->name ? p->root->under->name : "-", p->root->under ? p->root->under->charId : -1);
	if (kind == 1) {
		p->root->mdown = 1;
		p->pressed = p->root->under;
	}
	if (kind == 2) p->root->mdown = 0;
	/* the mouse events every listening clip and object hears */
	av_listeners_call(p, "Mouse", kind == 1 ? "onMouseDown" : kind == 2 ? "onMouseUp" : "onMouseMove", NULL, 0);
	av_broadcast(p, p->root, kind == 1 ? CE_MDOWN : kind == 2 ? CE_MUP : CE_MMOVE, kind == 1 ? "onMouseDown" : kind == 2 ? "onMouseUp" : "onMouseMove");
	if (p->drag && p->drag->parent) {
		FlMat g = clip_global(p->drag->parent, &p->map), gi = fm_inverse(&g);
		float lx, ly;
		fm_apply(&gi, (float)x, (float)y, &lx, &ly);
		p->drag->m.tx = lx + p->dragDx;
		p->drag->m.ty = ly + p->dragDy;
		p->drag->m.ident = 0;
	}
	av_buttons(p, p->root);
	if (kind == 2) p->pressed = NULL;
	av_run_queue(p);
}
