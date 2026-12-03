/* ActionScript 1 and 2 (AVM1) for the Flash player of flash.c, which the
   client does not have: frame scripts, button actions, timeline control,
   variables, clip properties (_x, _width, _alpha, ...) and methods
   (gotoAndStop, loadMovie, startDrag, ...), plain objects, NetConnection,
   NetStream and Video (the FLV and its VP6 frames come from flv.c). Values
   follow Flash Player's conversions; names compare without case, as in SWF
   files before version 7. Included by flash.c. */

enum { AV_UNDEF, AV_NULL, AV_BOOL, AV_NUM, AV_STR, AV_OBJ };
enum {
	AVK_OBJECT,
	AVK_CLIP,
	AVK_NETCONN,
	AVK_NETSTREAM,
	AVK_FUNC,
	AVK_ARRAY,
	AVK_MATH,
	AVK_KEY,
	AVK_MOUSE,
	AVK_STAGE,
	AVK_STRINGCLS, /* String, for String.fromCharCode */
	AVK_DATE,
	AVK_LOADVARS,
	AVK_XML, /* an XML document or node */
	AVK_SOUND,
	AVK_COLOR,
	AVK_BITMAP, /* a BitmapData */
	AVK_NATIVE, /* a built-in constructor named by a global: Object, Array, ... */
	AVK_SUPER   /* the super of a method: calls go to the parent class on the same this */
};

typedef struct AvObj AvObj;

typedef struct {
	int t;
	double n; /* numbers and booleans */
	char *s;  /* strings, owned */
	AvObj *o;
} AvVal;

typedef struct {
	char *name;
	AvVal v;
} AvProp;

typedef struct FlStream FlStream;

struct AvObj {
	int kind;
	FlClip *clip; /* a clip's object: the clip while it lives */
	AvProp *p;
	int np, cap;
	AvObj *next; /* every object of the player, freed with it */
	FlStream *stream;
	FlCode fn; /* a function: its body */
	char **params;
	unsigned char *paramRegs; /* DefineFunction2: the register of each parameter (0: a named local) */
	int nparams, fnRegs, fnFlags, fn2;
	FlClip *fnTarget;
	const char **fnPool; /* the constant pool the function was defined under */
	int fnNPool;
	AvObj *proto;  /* __proto__ */
	AvObj *parent; /* an XML node's parent */
	FlClip *colorClip; /* a Color object's clip */
	FlImg *bmp;        /* a BitmapData's pixels */
	int bmpAlpha;
	double date;      /* a Date: milliseconds since 1970 */
	int sound;        /* a Sound: the voice it plays (sound.c) */
	void *soundClip;  /* and the sound it was given (attachSound) */
	char *native;     /* AVK_NATIVE: which constructor */
	AvVal superThis;  /* AVK_SUPER: the object the method runs on */
};

typedef struct {
	FlClip *target;
	FlCode code; /* not owned */
	AvObj *fn;   /* or an object whose member event is called with arg */
	char *event;
	AvVal arg;
} AvJob;

/* setInterval: a function (or an object's method) called every ms milliseconds */
typedef struct {
	int id;
	long long due;
	int ms;
	AvObj *fn, *obj;
	char *method;
	AvVal args[8];
	int nargs;
} AvInterval;

struct FlPlayer {
	FlMovie *movie;
	FlClip *root;
	long long last;
	FlMat map; /* the movie onto the screen, as last drawn */
	AvObj *objs, *global;
	AvJob *jobs;
	int njobs, capjobs, running;
	char base[MAX_PATH]; /* the folder of the movie, for loadMovie and NetStream */
	FlMovie **loaded;    /* movies loaded into clips */
	int nloaded;
	FlClip *pressed; /* the button the mouse went down on */
	FlClip *drag;    /* startDrag: the clip, its lock to the centre and the grab offset */
	int dragLock;
	float dragDx, dragDy;
	float mx, my; /* the mouse in movie coordinates */
	long long now;
	AvObj *objectProto, *arrayProto, *functionProto; /* Object.prototype and the others */
	AvInterval *intervals;
	int nintervals, nextInterval;
	int throwing; /* a script threw and no handler has taken it */
	AvVal thrown;
	FlClip *evClip; /* the clip an event is running on, cleared if it goes away meanwhile */
	AvObj *movieClipProto;
	int lastKeys[256], lastKey;
};

static FlImg *av_bmp_of(AvVal v);
static FlMat av_matrix_of(FlPlayer *p, AvVal v);
static const char **av_in_pool;
static int av_in_npool, av_in_lead;
static AvVal av_call(FlPlayer *p, AvVal fn, AvVal thisv, AvVal *args, int n, int depth);
static AvObj *av_fn_prototype(FlPlayer *p, AvObj *f);
static AvObj *av_native_proto(FlPlayer *p, AvObj *o);
static char *av_edit_text(FlClip *owner, FlChar *ch);
static char *av_join(FlPlayer *p, AvObj *a, const char *sep);
static char *av_xml_tostring(FlPlayer *p, AvObj *o);
static AvObj *av_array(FlPlayer *p);
static void av_arr_set(FlPlayer *p, AvObj *a, int i, AvVal v);

/* Values. */

static AvVal av_undef(void) {
	AvVal v;
	memset(&v, 0, sizeof v);
	return v;
}

static AvVal av_num(double n) {
	AvVal v = av_undef();
	v.t = AV_NUM;
	v.n = n;
	return v;
}

static AvVal av_bool(int b) {
	AvVal v = av_undef();
	v.t = AV_BOOL;
	v.n = b != 0;
	return v;
}

static AvVal av_str(const char *s) {
	AvVal v = av_undef();
	v.t = AV_STR;
	v.s = gui_strdup(s ? s : "");
	return v;
}

static AvVal av_obj(AvObj *o) {
	AvVal v = av_undef();
	v.t = o ? AV_OBJ : AV_UNDEF;
	v.o = o;
	return v;
}

static AvVal av_copy(AvVal v) {
	if (v.t == AV_STR) v.s = gui_strdup(v.s);
	return v;
}

static void av_drop(AvVal *v) {
	if (v->t == AV_STR) free(v->s);
	*v = av_undef();
}

static int av_diag, av_trace_on;
static void av_esc(const char *what, const char *s) {
	fputs(what, stderr);
	for (; *s; s++) if ((unsigned char)*s < 32 || (unsigned char)*s > 126) fprintf(stderr, "\\x%02X", (unsigned char)*s);
	else fputc(*s, stderr);
	fputc('\n', stderr);
}
static int av_version(FlPlayer *p) { return p && p->movie ? p->movie->version : 6; }

static char *av_numstr(double n, char *buf, size_t cap) {
	if (n != n) snprintf(buf, cap, "NaN");
	else if (n == HUGE_VAL) snprintf(buf, cap, "Infinity");
	else if (n == -HUGE_VAL) snprintf(buf, cap, "-Infinity");
	else if (n == floor(n) && fabs(n) < 1e15) snprintf(buf, cap, "%.0f", n);
	else snprintf(buf, cap, "%.15g", n);
	return buf;
}

static char *av_clip_path(FlClip *c);

/* the text of a value (malloc'd) */
static char *av_tostr(FlPlayer *p, AvVal v) {
	char buf[64];
	switch (v.t) {
	case AV_NULL:
		return gui_strdup("null");
	case AV_BOOL:
		return gui_strdup(v.n ? "true" : "false");
	case AV_NUM:
		return gui_strdup(av_numstr(v.n, buf, sizeof buf));
	case AV_STR:
		return gui_strdup(v.s);
	case AV_OBJ:
		if (v.o->kind == AVK_ARRAY) {
			char *s = av_join(p, v.o, ",");
			return s;
		}
		if (v.o->kind == AVK_XML) return av_xml_tostring(p, v.o);
		if (v.o->kind == AVK_CLIP) return v.o->clip ? av_clip_path(v.o->clip) : gui_strdup("");
		return gui_strdup(v.o->kind == AVK_FUNC ? "[type Function]" : "[object Object]");
	}
	return gui_strdup(av_version(p) >= 7 ? "undefined" : "");
}

static double av_tonum(FlPlayer *p, AvVal v) {
	switch (v.t) {
	case AV_BOOL:
	case AV_NUM:
		return v.n;
	case AV_STR: {
		char *end;
		double d;
		const char *s = v.s;
		while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n') s++;
		if (!*s) return av_version(p) >= 5 ? 0 : 0;
		if ((s[0] == '0' && (s[1] == 'x' || s[1] == 'X'))) return (double)strtol(s + 2, NULL, 16);
		d = strtod(s, &end);
		while (*end == ' ' || *end == '\t' || *end == '\r' || *end == '\n') end++;
		return *end ? NAN : d;
	}
	case AV_UNDEF:
	case AV_NULL:
		return av_version(p) >= 7 ? NAN : 0;
	}
	return NAN;
}

static int av_tobool(FlPlayer *p, AvVal v) {
	switch (v.t) {
	case AV_BOOL:
	case AV_NUM:
		return v.n != 0 && v.n == v.n;
	case AV_STR:
		if (av_version(p) >= 7) return v.s[0] != 0;
		{
			double d = av_tonum(p, v);
			return d != 0 && d == d;
		}
	case AV_OBJ:
		return 1;
	}
	return 0;
}

static int av_toint(FlPlayer *p, AvVal v) {
	double d = av_tonum(p, v);
	if (d != d || d == HUGE_VAL || d == -HUGE_VAL) return 0;
	return (int)(long long)d;
}

/* Objects. */

static int av_nalloc;
static AvObj *av_new(FlPlayer *p, int kind) {
	av_nalloc++;
	AvObj *o = (AvObj *)calloc(1, sizeof *o);
	o->kind = kind;
	o->next = p->objs;
	p->objs = o;
	/* plain objects and arrays inherit from Object.prototype and Array.prototype */
	o->proto = kind == AVK_ARRAY ? p->arrayProto : kind == AVK_FUNC ? p->functionProto : kind == AVK_OBJECT ? p->objectProto : NULL;
	return o;
}

static int av_acc_any;
static unsigned long long av_ops;
static int av_cs;
static AvProp *av_find(AvObj *o, const char *name) {
	if (o->kind == AVK_ARRAY && name[0] >= '0' && name[0] <= '9') {
		int idx = atoi(name);
		for (int g = idx; g <= idx + 1; g++) if (g >= 0 && g < o->np && !strcmp(o->p[g].name, name)) return &o->p[g];
		if (o->np > 64 && idx + 1 >= o->np && !strcmp(o->p[o->np - 1].name, "length") == 0 && atoi(o->p[o->np - 1].name) == idx - 1) return NULL;
	}
	for (int i = 0; i < o->np; i++)
		if (!(av_cs ? strcmp(o->p[i].name, name) : _stricmp(o->p[i].name, name))) return &o->p[i];
	return NULL;
}

static void av_set_prop(AvObj *o, const char *name, AvVal v) {
	AvProp *pr = av_find(o, name);
	if (name[0] == '_' && name[1] == '_' && (name[2] == 'g' || name[2] == 's') && name[3] == 'e' && name[4] == 't' && name[5] == '_' && name[6] == '_') av_acc_any = 1;
	if (av_diag > 4 && name[0] == 'C') fprintf(stderr, "set %s kind=%d\n", name, o->kind);
	if (pr) {
		av_drop(&pr->v);
		pr->v = av_copy(v);
		return;
	}
	if (o->np == o->cap) {
		o->cap = o->cap ? o->cap * 2 : 8;
		o->p = (AvProp *)realloc(o->p, (size_t)o->cap * sizeof(AvProp));
	}
	o->p[o->np].name = gui_strdup(name);
	o->p[o->np++].v = av_copy(v);
}

static void av_del_prop(AvObj *o, const char *name) {
	for (int i = 0; i < o->np; i++)
		if (!_stricmp(o->p[i].name, name)) {
			free(o->p[i].name);
			av_drop(&o->p[i].v);
			memmove(o->p + i, o->p + i + 1, (size_t)(o->np - i - 1) * sizeof(AvProp));
			o->np--;
			return;
		}
}

static void flv_stream_free(FlStream *s);
static double flv_stream_time(FlStream *s);

static AvObj *av_sounding[SND_MAX_VOICES];
static void av_free_all(FlPlayer *p) {
	memset(av_sounding, 0, sizeof av_sounding);
	while (p->objs) {
		AvObj *o = p->objs;
		p->objs = o->next;
		for (int i = 0; i < o->np; i++) {
			free(o->p[i].name);
			av_drop(&o->p[i].v);
		}
		free(o->p);
		if (o->clip) o->clip->obj = NULL;
		flv_stream_free(o->stream);
		for (int i = 0; i < o->nparams; i++) free(o->params[i]);
		free(o->params);
		free(o->paramRegs);
		free(o->native);
		free(o);
	}
	for (int i = 0; i < p->nintervals; i++) {
		free(p->intervals[i].method);
		for (int k = 0; k < p->intervals[i].nargs; k++) av_drop(&p->intervals[i].args[k]);
	}
	free(p->intervals);
	av_drop(&p->thrown);
	for (int i = 0; i < p->njobs; i++) free(p->jobs[i].event);
}

static void av_set_member(FlPlayer *p, AvVal obj, const char *name, AvVal v);
static FlClip *av_init_clip;
static AvObj *av_init_obj;
/* a clip's object, made when a script first reaches the clip */
static AvObj *av_clip_obj(FlClip *c) {
	FlPlayer *p;
	AvObj *o;
	if (!c) return NULL;
	if (c->obj) return (AvObj *)c->obj;
	p = clip_root(c)->player;
	if (!p) return NULL;
	o = av_new(p, AVK_CLIP);
	o->clip = c;
	o->proto = p->movieClipProto;
	c->obj = o;
	if (c == av_init_clip && av_init_obj) for (int i = 0; i < av_init_obj->np; i++) av_set_member(p, av_obj(o), av_init_obj->p[i].name, av_init_obj->p[i].v);
	{
		/* a class registered for the clip's character (registerClass): its prototype, and its constructor runs on the clip */
		FlChar *ch = clip_char(c);
		char ckey[200];
		AvProp *cls = NULL;
		if (ch && ch->className && *ch->className) snprintf(ckey, sizeof ckey, "class:%s", ch->className), cls = av_find(p->global, ckey);
		if (ch && ch->className && *ch->className && !cls) cls = av_find(p->global, ch->className);
		if (cls && cls->v.t == AV_OBJ && cls->v.o->kind == AVK_FUNC) {
			AvVal fn = av_copy(cls->v), r;
			o->proto = av_fn_prototype(p, fn.o);
			r = av_call(p, fn, av_obj(o), NULL, 0, 1);
			av_drop(&r), av_drop(&fn);
		}
	}
	return o;
}

/* a clip of a registered class is made when it is placed, its constructor running then */
static void av_instantiate(FlClip *c) {
	FlChar *ch = clip_char(c);
	if (av_diag > 1) fprintf(stderr, "place char=%d cls=%s\n", c->charId, ch && ch->className ? ch->className : "-");
	if (ch && ch->className && *ch->className) av_clip_obj(c);
}

static void av_run_queue(FlPlayer *p);
static void av_run_inits(FlClip *c) {
	FlPlayer *p = clip_root(c)->player;
	if (p) av_run_queue(p);
}

/* the clip went away: its object stays, but names nothing */
static void av_clip_gone(FlClip *c) {
	FlPlayer *p;
	if (c->obj) ((AvObj *)c->obj)->clip = NULL;
	c->obj = NULL;
	p = clip_root(c)->player;
	if (p && p->evClip == c) p->evClip = NULL;
	if (p && p->drag == c) p->drag = NULL;
	if (p && p->pressed == c) p->pressed = NULL;
	if (p && p->root && p->root->under == c) p->root->under = NULL;
	if (p)
		for (int i = 0; i < p->njobs; i++)
			if (p->jobs[i].target == c) p->jobs[i].target = NULL;
}

static FlClip *av_child(FlClip *c, const char *name) {
	static struct { FlClip *c, *r; unsigned gen; unsigned long long h; } memo[512];
	unsigned long long h = 14695981039346656037ULL;
	int k;
	if (!c || !name || !*name) return NULL;
	for (const char *q = name; *q; q++) h = (h ^ (unsigned char)tolower((unsigned char)*q)) * 1099511628211ULL;
	k = (int)((h ^ ((unsigned long long)(size_t)c >> 4)) & 511);
	if (memo[k].c == c && memo[k].h == h && memo[k].gen == fl_ngen) return memo[k].r;
	memo[k].c = c, memo[k].h = h, memo[k].gen = fl_ngen, memo[k].r = NULL;
	for (int i = 0; i < c->nlist; i++)
		if (c->list[i] && c->list[i]->name && !_stricmp(c->list[i]->name, name)) return memo[k].r = c->list[i];
	return NULL;
}

static char *av_clip_path(FlClip *c) {
	char buf[1024] = "", part[256];
	FlClip *k;
	if (!c->parent) return gui_strdup("_level0");
	for (k = c; k->parent; k = k->parent) {
		char depth[16];
		snprintf(depth, sizeof depth, "instance%d", k->depth);
		snprintf(part, sizeof part, ".%s%s", k->name ? k->name : depth, buf);
		snprintf(buf, sizeof buf, "%s", part);
	}
	snprintf(part, sizeof part, "_level0%s", buf);
	return gui_strdup(part);
}

/* Geometry of clips, in the coordinates of the clip's parent (twips). */

static float fm_scale_x(const FlMat *m) {
	float r = m->b == 0 ? m->a : sqrtf(m->b * m->b + m->a * m->a);
	return (m->d * m->a - m->c * m->b) < 0 ? -r : r;
}

static float fm_scale_y(const FlMat *m) { return m->c == 0 ? m->d : sqrtf(m->d * m->d + m->c * m->c); }

static float fm_rotation(const FlMat *m) { return atan2f(m->c, (m->d * m->a - m->c * m->b) < 0 ? -m->a : m->a); }

static void fm_set_scale_rot(FlMat *m, float sx, float sy, float angle) {
	float c = cosf(angle), s = sinf(angle);
	m->a = c * sx;
	m->b = -s * sx;
	m->c = s * sy;
	m->d = c * sy;
	m->ident = 0;
}

static int av_button_record(FlInst *b);

/* the bounds of what a clip shows, in its own coordinates; 0 when empty */
static int clip_local_bounds(FlClip *c, float *x0, float *y0, float *x1, float *y1);

static int inst_bounds(FlInst *i, float *x0, float *y0, float *x1, float *y1) {
	FlChar *ch = i->ch;
	switch (ch->type) {
	case FLC_SHAPE:
		if (!ch->shape || ch->shape->bw <= 0 || ch->shape->bh <= 0) return 0;
		*x0 = ch->shape->bx, *y0 = ch->shape->by, *x1 = ch->shape->bx + ch->shape->bw, *y1 = ch->shape->by + ch->shape->bh;
		return 1;
	case FLC_TEXT:
	case FLC_EDIT:
	case FLC_VIDEO:
		if (ch->bw <= 0 || ch->bh <= 0) return 0;
		*x0 = ch->bx, *y0 = ch->by, *x1 = ch->bx + ch->bw, *y1 = ch->by + ch->bh;
		return 1;
	case FLC_BUTTON: {
		int k = av_button_record(i);
		FlInst *ri;
		float a, b, c2, d;
		if (k < 0) return 0;
		ri = (FlInst *)i->recInst[k];
		if (!inst_bounds(ri, &a, &b, &c2, &d)) return 0;
		{
			FlMat *m = &ch->brecs[k].m;
			float xs[4], ys[4];
			fm_apply(m, a, b, &xs[0], &ys[0]);
			fm_apply(m, c2, b, &xs[1], &ys[1]);
			fm_apply(m, a, d, &xs[2], &ys[2]);
			fm_apply(m, c2, d, &xs[3], &ys[3]);
			*x0 = *x1 = xs[0], *y0 = *y1 = ys[0];
			for (int q = 1; q < 4; q++) {
				if (xs[q] < *x0) *x0 = xs[q];
				if (xs[q] > *x1) *x1 = xs[q];
				if (ys[q] < *y0) *y0 = ys[q];
				if (ys[q] > *y1) *y1 = ys[q];
			}
		}
		return 1;
	}
	case FLC_SPRITE:
		return i->spriteClip ? clip_local_bounds(i->spriteClip, x0, y0, x1, y1) : 0;
	}
	return 0;
}

/* the clip's bounds through its matrix */
static int clip_bounds(FlClip *c, float *x0, float *y0, float *x1, float *y1) {
	float a, b, c2, d, xs[4], ys[4];
	if (!clip_local_bounds(c, &a, &b, &c2, &d)) return 0;
	fm_apply(&c->m, a, b, &xs[0], &ys[0]);
	fm_apply(&c->m, c2, b, &xs[1], &ys[1]);
	fm_apply(&c->m, a, d, &xs[2], &ys[2]);
	fm_apply(&c->m, c2, d, &xs[3], &ys[3]);
	*x0 = *x1 = xs[0], *y0 = *y1 = ys[0];
	for (int q = 1; q < 4; q++) {
		if (xs[q] < *x0) *x0 = xs[q];
		if (xs[q] > *x1) *x1 = xs[q];
		if (ys[q] < *y0) *y0 = ys[q];
		if (ys[q] > *y1) *y1 = ys[q];
	}
	return 1;
}

static int clip_local_bounds(FlClip *c, float *x0, float *y0, float *x1, float *y1) {
	int any = 0;
	if (c->inst) return inst_bounds(c->inst, x0, y0, x1, y1);
	if (c->draw) {
		/* what the script drew: the extent of its edges */
		for (int gi = 0, pi = 0; gi < c->draw->ngroups; gi++, pi = 0) for (; pi < c->draw->groups[gi].npaths; pi++) {
			FlPath *pt = &c->draw->groups[gi].paths[pi];
			for (int ei = -1; ei < pt->ne; ei++) {
				float ex = ei < 0 ? pt->sx : pt->e[ei].ax, ey = ei < 0 ? pt->sy : pt->e[ei].ay;
				if (!pt->ne) break;
				if (!any) *x0 = *x1 = ex, *y0 = *y1 = ey, any = 1;
				else {
					if (ex < *x0) *x0 = ex;
					if (ex > *x1) *x1 = ex;
					if (ey < *y0) *y0 = ey;
					if (ey > *y1) *y1 = ey;
				}
			}
		}
	}
	for (int i = 0; i < c->nlist; i++) {
		float a, b, c2, d;
		if (!c->list[i] || !clip_bounds(c->list[i], &a, &b, &c2, &d)) continue;
		if (!any) *x0 = a, *y0 = b, *x1 = c2, *y1 = d, any = 1;
		else {
			if (a < *x0) *x0 = a;
			if (b < *y0) *y0 = b;
			if (c2 > *x1) *x1 = c2;
			if (d > *y1) *y1 = d;
		}
	}
	return any;
}

/* the clip's matrix onto the screen */
static FlMat clip_global(FlClip *c, const FlMat *map) {
	FlMat m;
	if (!c->parent) {
		m = *map;
		if (!c->m.ident) fm_concat(&m, &c->m);
		return m;
	}
	m = clip_global(c->parent, map);
	if (!c->m.ident) fm_concat(&m, &c->m);
	return m;
}

/* Clip properties, by name or by GetProperty number. */

static const char *av_prop_names[] = {"_x", "_y", "_xscale", "_yscale", "_currentframe", "_totalframes", "_alpha", "_visible", "_width", "_height", "_rotation",
                                      "_target", "_framesloaded", "_name", "_droptarget", "_url", "_highquality", "_focusrect", "_soundbuftime", "_quality", "_xmouse", "_ymouse"};

static int av_prop_index(const char *name) {
	for (int i = 0; i < (int)(sizeof av_prop_names / sizeof av_prop_names[0]); i++)
		if (!_stricmp(av_prop_names[i], name)) return i;
	return -1;
}

static void clip_dirty(FlClip *c) { c->m.ident = 0; }

static AvVal av_get_clip_prop(FlPlayer *p, FlClip *c, int k) {
	float x0, y0, x1, y1;
	switch (k) {
	case 0:
		return av_num(c->m.tx / 20.0);
	case 1:
		return av_num(c->m.ty / 20.0);
	case 2:
		return av_num(fm_scale_x(&c->m) * 100.0);
	case 3:
		return av_num(fm_scale_y(&c->m) * 100.0);
	case 4: {
		FlClip *t = clip_timeline(c);
		return av_num(t->cur + 1);
	}
	case 5:
	case 12: {
		FlClip *t = clip_timeline(c);
		return av_num(t->movie ? t->movie->nframes : 1);
	}
	case 6:
		return av_num(c->cx.mul[3] * 100.0);
	case 7:
		return av_bool(c->visible);
	case 8:
		return av_num(clip_bounds(c, &x0, &y0, &x1, &y1) ? (x1 - x0) / 20.0 : 0);
	case 9:
		return av_num(clip_bounds(c, &x0, &y0, &x1, &y1) ? (y1 - y0) / 20.0 : 0);
	case 10:
		return av_num(fm_rotation(&c->m) * 180.0 / 3.14159265358979);
	case 11: {
		char *path = av_clip_path(c), *q;
		AvVal v;
		for (q = path; *q; q++)
			if (*q == '.') *q = '/';
		v = av_str(!strncmp(path, "_level0", 7) ? (path[7] ? path + 7 : "/") : path);
		free(path);
		return v;
	}
	case 13:
		return av_str(c->name ? c->name : "");
	case 15:
		return av_str(p->base);
	case 20:
	case 21: {
		FlMat g = clip_global(c, &p->map), inv = fm_inverse(&g);
		float lx, ly, sx, sy;
		fm_apply(&p->map, p->mx, p->my, &sx, &sy);
		fm_apply(&inv, sx, sy, &lx, &ly);
		return av_num((k == 20 ? lx : ly) / 20.0);
	}
	}
	return av_undef();
}

static void av_set_clip_prop(FlPlayer *p, FlClip *c, int k, AvVal v) {
	double d = av_tonum(p, v);
	float x0, y0, x1, y1;
	if (d != d && k != 7 && k != 13) return;
	/* from now on the timeline leaves the clip's position, size and colour to scripts */
	if (k <= 3 || k == 6 || k == 8 || k == 9 || k == 10) c->scripted = 1;
	switch (k) {
	case 0:
		c->m.tx = (float)(d * 20);
		clip_dirty(c);
		break;
	case 1:
		c->m.ty = (float)(d * 20);
		clip_dirty(c);
		break;
	case 2:
		fm_set_scale_rot(&c->m, (float)(d / 100), fm_scale_y(&c->m), fm_rotation(&c->m));
		break;
	case 3:
		fm_set_scale_rot(&c->m, fm_scale_x(&c->m), (float)(d / 100), fm_rotation(&c->m));
		break;
	case 6:
		c->cx.mul[3] = (float)(d / 100);
		c->cx.ident = 0;
		break;
	case 7:
		c->visible = av_tobool(p, v);
		break;
	case 8:
	case 9:
		/* a width or height: the scale that gives it */
		if (clip_local_bounds(c, &x0, &y0, &x1, &y1)) {
			float size = k == 8 ? x1 - x0 : y1 - y0;
			if (size > 0) {
				float s = (float)(d * 20 / size);
				if (k == 8) fm_set_scale_rot(&c->m, s, fm_scale_y(&c->m), fm_rotation(&c->m));
				else fm_set_scale_rot(&c->m, fm_scale_x(&c->m), s, fm_rotation(&c->m));
			}
		}
		break;
	case 10:
		fm_set_scale_rot(&c->m, fm_scale_x(&c->m), fm_scale_y(&c->m), (float)(d * 3.14159265358979 / 180));
		break;
	case 13: {
		char *s = av_tostr(p, v);
		free(c->name);
		c->name = s, fl_ngen++;
		break;
	}
	}
}

/* Names: this, _root, _parent, _global, a variable of the timeline, a child
   clip by name, or a global; paths with dots or slashes and colons. */

typedef struct {
	FlPlayer *p;
	FlClip *target, *orig;
	AvObj *locals; /* a function's */
	AvObj *with, *withOuter; /* the innermost with and the one around it */
} AvScope;

static AvVal av_get_member(FlPlayer *p, AvVal obj, const char *name);
static void av_set_member(FlPlayer *p, AvVal obj, const char *name, AvVal v);

static AvVal av_lookup(AvScope *sc, const char *name) {
	FlPlayer *p = sc->p;
	FlClip *t = sc->target;
	AvProp *pr;
	if (!_stricmp(name, "this")) {
		/* inside a function, the object it was called on */
		if (sc->locals && (pr = av_find(sc->locals, "this")) != NULL) return av_copy(pr->v);
		return t ? av_obj(av_clip_obj(t)) : av_undef();
	}
	if (!_stricmp(name, "NaN")) return av_num(NAN);
	if (!_stricmp(name, "Infinity")) return av_num(HUGE_VAL);
	if (!_stricmp(name, "_root") || !_stricmp(name, "_level0")) return av_obj(av_clip_obj(p->root));
	if (!_stricmp(name, "_parent")) return t && t->parent ? av_obj(av_clip_obj(t->parent)) : av_undef();
	if (!_stricmp(name, "_global")) return av_obj(p->global);
	for (AvObj *w = sc->with; w; w = w == sc->with ? sc->withOuter : NULL) {
		AvVal v = av_get_member(p, av_obj(w), name);
		if (v.t != AV_UNDEF) return v;
	}
	if (sc->locals && (pr = av_find(sc->locals, name)) != NULL) return av_copy(pr->v);
	if (t) {
		AvVal v = av_get_member(p, av_obj(av_clip_obj(t)), name);
		if (v.t != AV_UNDEF) return v;
	}
	if ((pr = av_find(p->global, name)) != NULL) return av_copy(pr->v);
	return av_undef();
}

/* a slash path to a clip: /a/b, ../x, a/b; NULL when it names none */
static FlClip *av_slash_clip(AvScope *sc, const char *path) {
	FlClip *c = sc->target;
	char part[256];
	if (*path == '/') {
		c = sc->p->root;
		path++;
	}
	while (*path && c) {
		const char *e = strchr(path, '/');
		size_t n = e ? (size_t)(e - path) : strlen(path);
		snprintf(part, sizeof part, "%.*s", (int)n, path);
		if (!strcmp(part, "..")) c = c->parent;
		else if (*part && strcmp(part, ".")) {
			if (!_stricmp(part, "_root") || !_stricmp(part, "_level0")) c = sc->p->root;
			else if (!_stricmp(part, "_parent")) c = c->parent;
			else c = av_child(c, part);
		}
		path += n + (e ? 1 : 0);
	}
	return c;
}

static AvVal av_get_var(AvScope *sc, const char *name) {
	const char *colon = strrchr(name, ':'), *dot;
	if (colon) {
		/* /path:variable */
		char path[256];
		FlClip *c;
		snprintf(path, sizeof path, "%.*s", (int)(colon - name), name);
		c = av_slash_clip(sc, path);
		return c ? av_get_member(sc->p, av_obj(av_clip_obj(c)), colon + 1) : av_undef();
	}
	if (strchr(name, '/')) {
		FlClip *c = av_slash_clip(sc, name);
		return c ? av_obj(av_clip_obj(c)) : av_undef();
	}
	if ((dot = strchr(name, '.')) != NULL) {
		/* a.b.c */
		char part[256];
		AvVal v;
		snprintf(part, sizeof part, "%.*s", (int)(dot - name), name);
		v = av_lookup(sc, part);
		while (dot && v.t != AV_UNDEF) {
			const char *next = strchr(dot + 1, '.');
			AvVal w;
			snprintf(part, sizeof part, "%.*s", next ? (int)(next - dot - 1) : (int)strlen(dot + 1), dot + 1);
			w = av_get_member(sc->p, v, part);
			av_drop(&v);
			v = w;
			dot = next;
		}
		return v;
	}
	return av_lookup(sc, name);
}

static void av_set_var(AvScope *sc, const char *name, AvVal v) {
	const char *colon = strrchr(name, ':'), *dot = strrchr(name, '.');
	if (colon || dot) {
		char path[256];
		const char *sep = colon ? colon : dot;
		AvVal holder;
		snprintf(path, sizeof path, "%.*s", (int)(sep - name), name);
		if (colon) {
			FlClip *c = av_slash_clip(sc, path);
			holder = c ? av_obj(av_clip_obj(c)) : av_undef();
		} else holder = av_get_var(sc, path);
		if (holder.t == AV_OBJ) av_set_member(sc->p, holder, sep + 1, v);
		av_drop(&holder);
		return;
	}
	for (AvObj *w = sc->with; w; w = w == sc->with ? sc->withOuter : NULL) {
		AvVal cur = av_get_member(sc->p, av_obj(w), name);
		int has = cur.t != AV_UNDEF;
		av_drop(&cur);
		if (has) {
			av_set_member(sc->p, av_obj(w), name, v);
			return;
		}
	}
	if (sc->locals && av_find(sc->locals, name)) {
		av_set_prop(sc->locals, name, v);
		return;
	}
	if (sc->target) av_set_member(sc->p, av_obj(av_clip_obj(sc->target)), name, v);
}

/* Members of objects: a clip's properties, its children by name and its variables. */

static AvVal av_xml_member(FlPlayer *p, AvObj *o, const char *name);
static int av_xml_set(FlPlayer *p, AvObj *o, const char *name, AvVal v);

/* a function's prototype object, made when first asked for */
static AvObj *av_fn_prototype(FlPlayer *p, AvObj *f) {
	AvProp *pr = av_find(f, "prototype");
	AvObj *proto;
	if (pr && pr->v.t == AV_OBJ) return pr->v.o;
	proto = av_new(p, AVK_OBJECT);
	av_set_prop(f, "prototype", av_obj(proto));
	av_set_prop(proto, "constructor", av_obj(f));
	return proto;
}

static double av_member_num(FlPlayer *p, AvVal obj, const char *name, double dflt);

/* what a built-in object has: Math.PI, Stage.width, Key.LEFT, ... */
static int av_builtin_member(FlPlayer *p, AvObj *o, const char *name, AvVal *out) {
	static const struct {
		const char *n;
		double v;
	} math[] = {{"PI", 3.141592653589793}, {"E", 2.718281828459045}, {"LN2", 0.6931471805599453}, {"LN10", 2.302585092994046}, {"LOG2E", 1.4426950408889634}, {"LOG10E", 0.4342944819032518}, {"SQRT2", 1.4142135623730951}, {"SQRT1_2", 0.7071067811865476}},
	  keys[] = {{"BACKSPACE", 8}, {"TAB", 9}, {"ENTER", 13}, {"SHIFT", 16}, {"CONTROL", 17}, {"CAPSLOCK", 20}, {"ESCAPE", 27}, {"SPACE", 32}, {"PGUP", 33}, {"PGDN", 34}, {"END", 35}, {"HOME", 36}, {"LEFT", 37}, {"UP", 38}, {"RIGHT", 39}, {"DOWN", 40}, {"INSERT", 45}, {"DELETEKEY", 46}};
	if (o->kind == AVK_MATH)
		for (size_t i = 0; i < sizeof math / sizeof math[0]; i++)
			if (!strcmp(math[i].n, name)) return *out = av_num(math[i].v), 1;
	if (o->kind == AVK_KEY)
		for (size_t i = 0; i < sizeof keys / sizeof keys[0]; i++)
			if (!_stricmp(keys[i].n, name)) return *out = av_num(keys[i].v), 1;
	if (o->kind == AVK_STAGE) {
		if (!_stricmp(name, "width")) return *out = av_num(p->movie->fw / 20.0), 1;
		if (!_stricmp(name, "height")) return *out = av_num(p->movie->fh / 20.0), 1;
		if (!_stricmp(name, "scaleMode")) return *out = av_str("showAll"), 1;
	}
	if (o->kind == AVK_OBJECT && !strcmp(name, "length") && av_find(o, "x") && av_find(o, "y") && !av_find(o, "width") && !av_find(o, "tx")) return *out = av_num(hypot(av_member_num(p, av_obj(o), "x", 0), av_member_num(p, av_obj(o), "y", 0))), 1;
	if (o->kind == AVK_NETSTREAM && !_stricmp(name, "time")) return *out = av_num(o->stream ? flv_stream_time(o->stream) : 0), 1;
	if (o->kind == AVK_SOUND) {
		if (!_stricmp(name, "duration")) return *out = av_num(o->soundClip ? snd_length((SndClip *)o->soundClip) * 1000 : 0), 1;
		if (!_stricmp(name, "position")) return *out = av_num(snd_position(o->sound)), 1;
	}
	if (o->kind == AVK_NATIVE && !_stricmp(name, "prototype")) {
		AvObj *np = av_native_proto(p, o);
		if (np) return *out = av_obj(np), 1;
	}
	if (o->kind == AVK_XML) {
		*out = av_xml_member(p, o, name);
		return out->t != AV_UNDEF;
	}
	return 0;
}

static int av_is_rect(AvObj *o) { return o->kind == AVK_OBJECT && av_find(o, "width") && av_find(o, "height") && av_find(o, "x") && av_find(o, "y"); }
static int av_rect_edge(const char *n) { return !_stricmp(n, "left") ? 1 : !_stricmp(n, "top") ? 2 : !_stricmp(n, "right") ? 3 : !_stricmp(n, "bottom") ? 4 : 0; }
static AvVal av_call(FlPlayer *p, AvVal fn, AvVal thisv, AvVal *args, int n, int depth);
static int av_accessor(FlPlayer *p, AvObj *o, const char *prefix, const char *name, AvVal *args, int n, AvVal *out) {
	char key[160];
	if (!av_acc_any) return 0;
	snprintf(key, sizeof key, "%s%s", prefix, name);
	for (AvObj *q = o; q; q = q->proto) {
		AvProp *pr = av_find(q, key);
		if (pr && pr->v.t == AV_OBJ && pr->v.o->kind == AVK_FUNC) {
			*out = av_call(p, pr->v, av_obj(o), args, n, 1);
			return 1;
		}
	}
	return 0;
}

static AvVal av_get_member(FlPlayer *p, AvVal obj, const char *name) {
	AvObj *o;
	AvProp *pr;
	AvVal out;
	if (obj.t != AV_OBJ) {
		if (obj.t == AV_STR && !_stricmp(name, "length")) return av_num((double)strlen(obj.s));
		return av_undef();
	}
	o = obj.o;
	if (o->kind == AVK_BITMAP && o->bmp) {
		if (!_stricmp(name, "width")) return av_num(o->bmp->w);
		if (!_stricmp(name, "height")) return av_num(o->bmp->h);
		if (!_stricmp(name, "transparent")) return av_bool(o->bmpAlpha);
		if (!_stricmp(name, "rectangle")) { AvObj *r = av_new(p, AVK_OBJECT); r->proto = p->objectProto; av_set_prop(r, "x", av_num(0)), av_set_prop(r, "y", av_num(0)), av_set_prop(r, "width", av_num(o->bmp->w)), av_set_prop(r, "height", av_num(o->bmp->h)); return av_obj(r); }
	}
	if (o->kind == AVK_CLIP) {
		FlClip *c = o->clip, *k;
		int idx;
		if (!c) return av_undef();
		if ((idx = av_prop_index(name)) >= 0) return av_get_clip_prop(p, c, idx);
		if (!_stricmp(name, "_parent")) return c->parent ? av_obj(av_clip_obj(c->parent)) : av_undef();
		if (!_stricmp(name, "_root")) return av_obj(av_clip_obj(p->root));
		if ((pr = av_find(o, name)) != NULL) return av_copy(pr->v);
		/* a child clip of a sprite's timeline */
		if (!c->inst && (k = av_child(c, name)) != NULL) return av_obj(av_clip_obj(k));
		if (c->inst && c->inst->ch->type == FLC_EDIT && !_stricmp(name, "text")) {
			char *s = av_edit_text(c, c->inst->ch);
			AvVal v = av_str(s);
			free(s);
			return v;
		}
		/* the class a clip is of (registerClass, or __proto__ a script set) */
		for (AvObj *q = o->proto; q; q = q->proto)
			if ((pr = av_find(q, name)) != NULL) return av_copy(pr->v);
		if (av_accessor(p, o, "__get__", name, NULL, 0, &out)) return out;
		return av_undef();
	}
	if ((pr = av_find(o, name)) != NULL) return av_copy(pr->v);
	if (o->kind == AVK_OBJECT && (!_stricmp(name, "size") || !_stricmp(name, "topLeft") || !_stricmp(name, "bottomRight")) && av_is_rect(o)) {
		double x = av_find(o, "x")->v.n, y = av_find(o, "y")->v.n, w = av_find(o, "width")->v.n, h = av_find(o, "height")->v.n;
		AvObj *r = av_new(p, AVK_OBJECT);
		int s = !_stricmp(name, "size"), b = !_stricmp(name, "bottomRight");
		r->proto = p->objectProto;
		av_set_prop(r, "x", av_num(s ? w : b ? x + w : x)), av_set_prop(r, "y", av_num(s ? h : b ? y + h : y));
		return av_obj(r);
	}
	if (o->kind == AVK_OBJECT && av_rect_edge(name) && av_is_rect(o)) {
		int e = av_rect_edge(name);
		double x = av_find(o, "x")->v.n, y = av_find(o, "y")->v.n, w = av_find(o, "width")->v.n, h = av_find(o, "height")->v.n;
		return av_num(e == 1 ? x : e == 2 ? y : e == 3 ? x + w : y + h);
	}
	if (!_stricmp(name, "__proto__")) return o->proto ? av_obj(o->proto) : av_undef();
	if (o->kind == AVK_FUNC && !_stricmp(name, "prototype")) return av_obj(av_fn_prototype(p, o));
	if (av_builtin_member(p, o, name, &out)) return out;
	for (AvObj *q = o->proto; q; q = q->proto)
		if ((pr = av_find(q, name)) != NULL) return av_copy(pr->v);
	if (av_accessor(p, o, "__get__", name, NULL, 0, &out)) return out;
	return av_undef();
}

static int av_arr_len(FlPlayer *p, AvObj *a);
static AvVal av_arr_get(AvObj *a, int i);
static void av_set_member(FlPlayer *p, AvVal obj, const char *name, AvVal v) {
	AvObj *o;
	if (obj.t != AV_OBJ) return;
	o = obj.o;
	if (!_stricmp(name, "__proto__")) {
		o->proto = v.t == AV_OBJ ? v.o : NULL;
		return;
	}
	if (o->kind == AVK_CLIP) {
		int idx;
		if (!o->clip) return;
		if (!_stricmp(name, "filters")) {
			FlClip *fc = o->clip;
			fc->fOn = 0;
			for (int q = 0; v.t == AV_OBJ && q < av_arr_len(p, v.o); q++) {
				AvVal fv = av_arr_get(v.o, q), fk = fv.t == AV_OBJ ? av_get_member(p, fv, "filterKind") : av_undef();
				if (fk.t != AV_STR || _stricmp(fk.s, "DropShadowFilter")) continue;
				fc->fOn = 1, fc->fHide = av_tobool(p, av_get_member(p, fv, "hideObject"));
				fc->fDist = (float)av_tonum(p, av_get_member(p, fv, "distance")), fc->fAngle = (float)av_tonum(p, av_get_member(p, fv, "angle")), fc->fAlpha = (float)av_tonum(p, av_get_member(p, fv, "alpha"));
				fc->fBlurX = (float)av_tonum(p, av_get_member(p, fv, "blurX")), fc->fBlurY = (float)av_tonum(p, av_get_member(p, fv, "blurY")), fc->fStr = (float)av_tonum(p, av_get_member(p, fv, "strength"));
				fc->fColor = (unsigned)av_toint(p, av_get_member(p, fv, "color"));
				break;
			}
			return;
		}
		if ((idx = av_prop_index(name)) >= 0) {
			av_set_clip_prop(p, o->clip, idx, v);
			return;
		}
	}
	if (o->kind == AVK_XML && av_xml_set(p, o, name, v)) return;
	if (o->kind == AVK_ARRAY) {
		char *end;
		long i = strtol(name, &end, 10);
		if (!_stricmp(name, "length")) {
			/* a shorter length drops the elements past it */
			int n = av_toint(p, v);
			AvProp *len = av_find(o, "length");
			int old = len ? av_toint(p, len->v) : 0;
			for (int k = n; k < old; k++) {
				char key[16];
				snprintf(key, sizeof key, "%d", k);
				av_del_prop(o, key);
			}
			av_set_prop(o, "length", av_num(n < 0 ? 0 : n));
			return;
		}
		if (*name && !*end && i >= 0) {
			AvProp *len = av_find(o, "length");
			if (!len || av_toint(p, len->v) <= i) av_set_prop(o, "length", av_num((double)i + 1));
		}
	}
	if (o->kind == AVK_OBJECT && av_rect_edge(name) && av_is_rect(o)) {
		int e = av_rect_edge(name);
		double nv = av_tonum(p, v), x = av_find(o, "x")->v.n, y = av_find(o, "y")->v.n, w = av_find(o, "width")->v.n, h = av_find(o, "height")->v.n;
		if (e == 1) av_set_prop(o, "x", av_num(nv)), av_set_prop(o, "width", av_num(w + x - nv));
		else if (e == 2) av_set_prop(o, "y", av_num(nv)), av_set_prop(o, "height", av_num(h + y - nv));
		else if (e == 3) av_set_prop(o, "width", av_num(nv - x));
		else av_set_prop(o, "height", av_num(nv - y));
		return;
	}
	if (o->kind != AVK_ARRAY && !av_find(o, name)) {
		AvVal ign;
		if (av_accessor(p, o, "__set__", name, &v, 1, &ign)) { av_drop(&ign); return; }
	}
	av_set_prop(o, name, v);
}

/* The text an edit field shows: its variable (on the timeline it is in),
   then text set by a script, then the text of the file. */
/* the look of a text field: what the file says, then what scripts set (a TextFormat, textColor, border, ...) */
typedef struct {
	int height; /* twips */
	unsigned color;
	int useColor, align, bold, italic, wrap, border, background;
	unsigned borderColor, backgroundColor;
	char face[64];
} AvEditStyle;

static double av_prop_num(FlPlayer *p, AvObj *o, const char *name, double def) {
	AvProp *pr = o ? av_find(o, name) : NULL;
	return pr && pr->v.t != AV_UNDEF ? av_tonum(p, pr->v) : def;
}

static void av_edit_style(FlClip *owner, FlChar *ch, AvEditStyle *st) {
	FlPlayer *p = owner ? clip_root(owner)->player : NULL;
	AvObj *o = owner ? (AvObj *)owner->obj : NULL, *fmt = NULL;
	AvProp *pr;
	memset(st, 0, sizeof *st);
	st->height = ch->fontHeight ? ch->fontHeight : 240;
	st->align = ch->align;
	snprintf(st->face, sizeof st->face, "Arial");
	if (!p || !o) return;
	if ((pr = av_find(o, "__fmt")) != NULL && pr->v.t == AV_OBJ) fmt = pr->v.o;
	if (fmt) {
		double sz = av_prop_num(p, fmt, "size", 0), col = av_prop_num(p, fmt, "color", -1);
		if (sz > 0) st->height = (int)(sz * 20);
		if (col >= 0) st->color = (unsigned)col, st->useColor = 1;
		st->bold = av_prop_num(p, fmt, "bold", 0) != 0;
		st->italic = av_prop_num(p, fmt, "italic", 0) != 0;
		if ((pr = av_find(fmt, "align")) != NULL && pr->v.t == AV_STR) st->align = !_stricmp(pr->v.s, "right") ? 1 : !_stricmp(pr->v.s, "center") ? 2 : 0;
		if ((pr = av_find(fmt, "font")) != NULL && pr->v.t == AV_STR && *pr->v.s) snprintf(st->face, sizeof st->face, "%s", pr->v.s);
	}
	if ((pr = av_find(o, "textColor")) != NULL) st->color = (unsigned)av_tonum(p, pr->v), st->useColor = 1;
	st->wrap = av_prop_num(p, o, "wordWrap", 0) != 0;
	st->border = av_prop_num(p, o, "border", 0) != 0;
	st->background = av_prop_num(p, o, "background", 0) != 0;
	st->borderColor = (unsigned)av_prop_num(p, o, "borderColor", 0);
	st->backgroundColor = (unsigned)av_prop_num(p, o, "backgroundColor", 0xFFFFFF);
}

/* htmlText as plain text: tags dropped, <br> and <p> as line breaks, the usual entities */
static char *av_strip_html(const char *s) {
	char *o = (char *)malloc(strlen(s) + 1), *q = o;
	while (*s) {
		if (*s == '<') {
			const char *e = strchr(s, '>');
			if (!_strnicmp(s, "<br", 3) || !_strnicmp(s, "</p", 4)) *q++ = '\n';
			s = e ? e + 1 : s + strlen(s);
		} else if (*s == '&') {
			static const struct {
				const char *e;
				char c;
			} ents[] = {{"&lt;", '<'}, {"&gt;", '>'}, {"&amp;", '&'}, {"&quot;", '"'}, {"&nbsp;", ' '}};
			int done = 0;
			for (int k = 0; k < 5 && !done; k++)
				if (!strncmp(s, ents[k].e, strlen(ents[k].e))) {
					*q++ = ents[k].c;
					s += strlen(ents[k].e);
					done = 1;
				}
			if (!done) *q++ = *s++;
		} else *q++ = *s++;
	}
	*q = 0;
	return o;
}

static char *av_edit_text(FlClip *owner, FlChar *ch) {
	FlPlayer *p = owner ? clip_root(owner)->player : NULL;
	if (p && ch->variable && *ch->variable && owner->parent) {
		AvScope sc;
		AvVal v;
		memset(&sc, 0, sizeof sc);
		sc.p = p;
		sc.target = owner->parent;
		v = av_get_var(&sc, ch->variable);
		if (v.t != AV_UNDEF) {
			char *s = av_tostr(p, v);
			av_drop(&v);
			return s;
		}
	}
	if (owner && owner->obj) {
		AvProp *pr = av_find((AvObj *)owner->obj, "htmlText");
		if (pr) {
			char *raw = av_tostr(p, pr->v), *plain = av_strip_html(raw);
			free(raw);
			return plain;
		}
		pr = av_find((AvObj *)owner->obj, "text");
		if (pr) return av_tostr(p, pr->v);
	}
	return gui_strdup(ch->initial ? ch->initial : "");
}

/* The queue of scripts: a frame's script runs once the frame is in place, in
   the order the frames were reached. */
static void av_queue(FlClip *c, FlCode *code) {
	FlPlayer *p = clip_root(c)->player;
	if (!p || !code->len) return;
	if (p->njobs == p->capjobs) {
		p->capjobs = p->capjobs ? p->capjobs * 2 : 16;
		p->jobs = (AvJob *)realloc(p->jobs, (size_t)p->capjobs * sizeof(AvJob));
	}
	memset(&p->jobs[p->njobs], 0, sizeof(AvJob));
	p->jobs[p->njobs].target = c;
	p->jobs[p->njobs++].code = *code;
}

static AvVal av_exec(FlPlayer *p, FlClip *target, const unsigned char *code, int len, AvObj *locals, AvVal *regsIn, int nregs, int depth);

static void av_run_queue(FlPlayer *p) {
	int guard = 0;
	if (p->running) return;
	p->running = 1;
	while (p->njobs && guard++ < 10000) {
		AvJob j = p->jobs[0];
		memmove(p->jobs, p->jobs + 1, (size_t)(p->njobs - 1) * sizeof(AvJob));
		p->njobs--;
		if (j.fn) {
			/* an object's handler: obj.event(arg) */
			AvVal fn = av_get_member(p, av_obj(j.fn), j.event), r;
			if (fn.t == AV_OBJ && fn.o->kind == AVK_FUNC) {
				r = av_call(p, fn, av_obj(j.fn), &j.arg, 1, 0);
				av_drop(&r);
			}
			av_drop(&fn), av_drop(&j.arg);
			free(j.event);
		} else if (j.target) {
			if (av_diag > 1) fprintf(stderr, "avm1: job len=%d\n", j.code.len);
			if (getenv("FLASH_TRACE_JOB")) av_trace_on = atoi(getenv("FLASH_TRACE_JOB")) == j.code.len;
			av_in_lead = j.code.lead;
				AvVal r = av_exec(p, j.target, j.code.code, j.code.avail ? j.code.avail : j.code.len, NULL, NULL, 0, 0);
			av_drop(&r);
			if (getenv("FLASH_TRACE_JOB")) av_trace_on = 0;
			if (getenv("FLASH_WATCH")) { static int had; AvProp *w = av_find(p->global, "World"), *in = w && w->v.t == AV_OBJ ? av_find(w->v.o, "Init") : NULL, *cs = in && in->v.t == AV_OBJ ? av_find(in->v.o, "CWorld_Init_CollisionSolid") : NULL; int now = cs != NULL; if (now != had) fprintf(stderr, "WATCH after job len=%d present=%d worldKind=%d\n", j.code.len, now, w && w->v.t == AV_OBJ ? w->v.o->kind : -1); had = now; }
		}
		if (p->throwing) {
			/* nothing caught it */
			av_diag && fprintf(stderr, "avm1: uncaught throw\n");
			p->throwing = 0;
			av_drop(&p->thrown);
		}
	}
	p->running = 0;
}

/* Timeline control of a clip (the timeline a placed shape belongs to). */

static void av_goto(FlPlayer *p, FlClip *c, AvVal frame, int play) {
	FlClip *t = clip_timeline(c);
	int f = -1;
	if (!t->movie) return;
	if (frame.t == AV_STR) {
		char *end;
		long n = strtol(frame.s, &end, 10);
		if (*frame.s && !*end) f = (int)n - 1;
		else
			for (int i = 0; i < t->movie->nframes; i++)
				if (t->movie->frames[i].label && !_stricmp(t->movie->frames[i].label, frame.s)) f = i;
	} else f = av_toint(p, frame) - 1;
	if (f < 0) f = 0;
	if (f >= t->movie->nframes) f = t->movie->nframes - 1;
	if (av_diag > 1) { char *sp = av_clip_path(t); fprintf(stderr, "avm1: goto %s frame %d play=%d\n", sp, f, play); free(sp); }
	clip_goto(t, f);
	t->playing = play;
}

static int flv_open(FlPlayer *p, AvObj *ns, const char *url);
static void flv_set_paused(FlStream *s, int paused);
static void flv_close(AvObj *ns);

/* loadMovie(url): the movie of a file in the movie's folder plays in the clip */
static void av_load_movie(FlPlayer *p, FlClip *c, const char *url) {
	char path[MAX_PATH * 2], file[MAX_PATH * 2];
	const char *q = strchr(url, '?');
	FILE *f;
	unsigned char *data;
	long n;
	FlMovie *m;
	if (!c || !*url || strstr(url, "://")) return;
	snprintf(file, sizeof file, "%.*s", q ? (int)(q - url) : (int)strlen(url), url);
	snprintf(path, sizeof path, "%s%s", p->base, file);
	f = fopen(path, "rb");
	if (!f) f = fopen(file, "rb");
	if (!f) return;
	fseek(f, 0, SEEK_END);
	n = ftell(f);
	fseek(f, 0, SEEK_SET);
	data = (unsigned char *)malloc(n > 0 ? (size_t)n : 1);
	if (n <= 0 || fread(data, 1, (size_t)n, f) != (size_t)n) {
		fclose(f);
		free(data);
		return;
	}
	fclose(f);
	m = movie_load(data, (size_t)n);
	free(data);
	if (!m) return;
	p->loaded = (FlMovie **)realloc(p->loaded, (size_t)(p->nloaded + 1) * sizeof(FlMovie *));
	p->loaded[p->nloaded++] = m;
	inst_free(c->inst);
	c->inst = NULL;
	c->charId = 0;
	list_clear(c);
	c->movie = m;
	c->cur = -1;
	c->playing = 1;
	clip_goto(c, 0);
}

/* The drawing API: a clip's own shape is built from the calls and drawn under its children. */

static void av_draw_clear(FlClip *c) {
	shape_free(c->draw);
	c->draw = NULL;
	c->drawFill = c->drawLine = -1;
}

static FlGroup *av_draw_group(FlClip *c) {
	if (!c->draw) {
		c->draw = (FlShape *)calloc(1, sizeof(FlShape));
		shape_new_group(c->draw);
		c->drawFill = c->drawLine = -1;
	}
	return &c->draw->groups[c->draw->ngroups - 1];
}

static void av_draw_edge(FlGroup *g, int curve, double cx, double cy, double ax, double ay) {
	path_edge(grp_path(g), curve, cx, cy, ax, ay);
	g->penx = (float)ax;
	g->peny = (float)ay;
	grp_free_mesh(g); /* the picture changed: tessellated again when drawn */
}

static void av_draw(FlPlayer *p, FlClip *c, const char *name, AvVal *args, int n) {
	FlGroup *g = av_draw_group(c);
	double v[4] = {0, 0, 0, 0};
	for (int i = 0; i < n && i < 4; i++) v[i] = av_tonum(p, args[i]);
	if (!_stricmp(name, "lineStyle")) {
		if (n < 1 || args[0].t == AV_UNDEF || v[0] <= 0) {
			c->drawLine = -1;
		} else {
			unsigned rgb = n > 1 ? (unsigned)av_toint(p, args[1]) : 0;
			double alpha = n > 2 ? av_tonum(p, args[2]) : 100;
			FlLine l;
			l.width = (int)(v[0] * 20);
			l.color.r = (unsigned char)(rgb >> 16);
			l.color.g = (unsigned char)(rgb >> 8);
			l.color.b = (unsigned char)rgb;
			l.color.a = (unsigned char)(alpha <= 0 ? 0 : alpha >= 100 ? 255 : alpha * 2.55);
			g->lines = (FlLine *)realloc(g->lines, (size_t)(g->nlines + 1) * sizeof(FlLine));
			g->lines[g->nlines] = l;
			c->drawLine = g->nlines++;
		}
		grp_new_path(g);
		g->line = grp_path(g)->line = c->drawLine;
	} else if (!_stricmp(name, "beginFill")) {
		if (n < 1) c->drawFill = -1;
		else {
			if (g->nfills > 0) {
				FlLine *keep = g->lines;
				int nkeep = g->nlines;
				float px = g->penx, py = g->peny;
				g = shape_new_group(c->draw);
				g->lines = (FlLine *)malloc((size_t)(nkeep + 1) * sizeof(FlLine));
				memcpy(g->lines, keep, (size_t)nkeep * sizeof(FlLine));
				g->nlines = nkeep, g->penx = px, g->peny = py, g->line = c->drawLine;
			}
			unsigned rgb = (unsigned)av_toint(p, args[0]);
			double alpha = n > 1 ? av_tonum(p, args[1]) : 100;
			FlFill f;
			memset(&f, 0, sizeof f);
			f.gm = f.bm = fm_id();
			f.color.r = (unsigned char)(rgb >> 16);
			f.color.g = (unsigned char)(rgb >> 8);
			f.color.b = (unsigned char)rgb;
			f.color.a = (unsigned char)(alpha <= 0 ? 0 : alpha >= 100 ? 255 : alpha * 2.55);
			g->fills = (FlFill *)realloc(g->fills, (size_t)(g->nfills + 1) * sizeof(FlFill));
			g->fills[g->nfills] = f;
			c->drawFill = g->nfills++;
			c->fillSx = g->penx;
			c->fillSy = g->peny;
		}
		grp_new_path(g);
		g->left = grp_path(g)->left = c->drawFill;
	} else if (!_stricmp(name, "endFill")) {
		/* a fill that is not closed is closed with a line back to where it began */
		if (c->drawFill >= 0 && (g->penx != c->fillSx || g->peny != c->fillSy)) av_draw_edge(g, 0, 0, 0, c->fillSx, c->fillSy);
		c->drawFill = -1;
		grp_new_path(g);
		g->left = grp_path(g)->left = -1;
	} else if (!_stricmp(name, "moveTo")) {
		grp_new_path(g);
		g->penx = (float)(v[0] * 20);
		g->peny = (float)(v[1] * 20);
		grp_path(g)->sx = g->penx;
		grp_path(g)->sy = g->peny;
		if (c->drawFill >= 0) c->fillSx = g->penx, c->fillSy = g->peny;
	} else if (!_stricmp(name, "lineTo")) {
		av_draw_edge(g, 0, 0, 0, v[0] * 20, v[1] * 20);
	} else if (!_stricmp(name, "curveTo")) {
		av_draw_edge(g, 1, v[0] * 20, v[1] * 20, v[2] * 20, v[3] * 20);
	}
}

/* methods of clips; 0 when the name is not one */
static int av_clip_method(FlPlayer *p, FlClip *c, const char *name, AvVal *args, int n, AvVal *ret) {
	AvVal a0 = n > 0 ? args[0] : av_undef();
	FlClip *t = clip_timeline(c);
	*ret = av_undef();
	if (!_stricmp(name, "play")) t->playing = 1;
	else if (!_stricmp(name, "stop")) t->playing = 0;
	else if (!_stricmp(name, "gotoAndStop")) av_goto(p, c, a0, 0);
	else if (!_stricmp(name, "gotoAndPlay")) av_goto(p, c, a0, 1);
	else if (!_stricmp(name, "nextFrame")) {
		if (t->movie && t->cur + 1 < t->movie->nframes) clip_goto(t, t->cur + 1);
		t->playing = 0;
	} else if (!_stricmp(name, "prevFrame")) {
		if (t->cur > 0) clip_goto(t, t->cur - 1);
		t->playing = 0;
	} else if (!_stricmp(name, "getBytesLoaded") || !_stricmp(name, "getBytesTotal")) *ret = av_num(1000);
	else if (!_stricmp(name, "startDrag")) {
		FlMat g = clip_global(c->parent ? c->parent : c, &p->map), inv = fm_inverse(&g);
		float sx, sy, lx, ly;
		fm_apply(&p->map, p->mx, p->my, &sx, &sy);
		fm_apply(&inv, sx, sy, &lx, &ly);
		p->drag = c;
		p->dragLock = n > 0 && av_tobool(p, a0);
		p->dragDx = p->dragLock ? 0 : c->m.tx - lx;
		p->dragDy = p->dragLock ? 0 : c->m.ty - ly;
	} else if (!_stricmp(name, "stopDrag")) p->drag = NULL;
	else if (!_stricmp(name, "loadMovie")) {
		char *url = av_tostr(p, a0);
		av_load_movie(p, c, url);
		free(url);
	} else if (!_stricmp(name, "unloadMovie")) {
		list_clear(c);
		c->movie = NULL;
		c->cur = -1;
	} else if (!_stricmp(name, "getDepth")) *ret = av_num(c->depth - 16384);
	else if (!_stricmp(name, "hitTest")) {
		float x0, y0, x1, y1;
		FlMat g = clip_global(c, &p->map);
		*ret = av_bool(0);
		if (n >= 2 && clip_local_bounds(c, &x0, &y0, &x1, &y1)) {
			FlMat inv = fm_inverse(&g), root = p->map;
			float sx, sy, lx, ly;
			fm_apply(&root, (float)(av_tonum(p, args[0]) * 20), (float)(av_tonum(p, args[1]) * 20), &sx, &sy);
			fm_apply(&inv, sx, sy, &lx, &ly);
			*ret = av_bool(lx >= x0 && lx < x1 && ly >= y0 && ly < y1);
		}
	} else if (!_stricmp(name, "attachVideo")) {
		if (c->inst && c->inst->ch->type == FLC_VIDEO) c->inst->stream = a0.t == AV_OBJ && a0.o->kind == AVK_NETSTREAM ? a0.o : NULL;
	} else if (!_stricmp(name, "attachBitmap") && n > 1 && av_bmp_of(a0)) {
		char nm[48];
		AvVal cargs[2], made;
		snprintf(nm, sizeof nm, "__bitmap%d", av_toint(p, args[1]));
		cargs[0] = av_str(gui_strdup(nm)), cargs[1] = args[1];
		if (av_clip_method(p, c, "createEmptyMovieClip", cargs, 2, &made) && made.t == AV_OBJ && made.o->clip) made.o->clip->bmp = av_bmp_of(a0);
		av_drop(&cargs[0]);
	} else if (!_stricmp(name, "beginBitmapFill") && n > 0 && av_bmp_of(a0)) {
		AvVal fa[2];
		FlGroup *g;
		FlFill *f;
		FlMat mm = n > 1 ? av_matrix_of(p, args[1]) : fm_id(), s = fm_id();
		fa[0] = av_num(0), fa[1] = av_num(100);
		av_draw(p, c, "beginFill", fa, 2);
		g = av_draw_group(c);
		f = &g->fills[g->nfills - 1];
		f->userImg = av_bmp_of(a0), f->userTile = n > 2 ? av_tobool(p, args[2]) : 1;
		s.a = s.d = 0.05f, s.ident = 0;
		f->bm = fm_inverse(&mm);
		fm_concat(&f->bm, &s);
	} else if (!_stricmp(name, "clear")) {
		if (c->inst && c->inst->ch->type == FLC_VIDEO) c->inst->stream = NULL;
		av_draw_clear(c);
	} else if (!_stricmp(name, "beginFill") || !_stricmp(name, "endFill") || !_stricmp(name, "lineStyle") || !_stricmp(name, "moveTo") || !_stricmp(name, "lineTo") || !_stricmp(name, "curveTo")) {
		av_draw(p, c, name, args, n);
	} else if (!_stricmp(name, "createEmptyMovieClip") || !_stricmp(name, "createTextField") || !_stricmp(name, "attachMovie") || !_stricmp(name, "duplicateMovieClip")) {
		/* a clip made by a script: depths of scripts start at 16384 in the display list */
		int attach = name[0] == 'a' || name[0] == 'A', dup = name[0] == 'd' || name[0] == 'D';
		AvVal nm = n > (attach ? 1 : 0) ? args[attach ? 1 : 0] : av_undef(), dv = n > (attach ? 2 : 1) ? args[attach ? 2 : 1] : av_undef();
		FlClip *list = dup ? c->parent : c, *k;
		FlChar *ch = NULL;
		char *cname = av_tostr(p, nm);
		int depth = av_toint(p, dv) + 16384;
		if (!list || depth < 0 || depth > 0x1FFFF) {
			free(cname);
			return 1;
		}
		if (attach) {
			char *link = av_tostr(p, a0);
			FlMovie *mv = clip_timeline(c)->movie ? clip_timeline(c)->movie : p->movie;
			ch = movie_exported(mv, link);
			if (!ch && mv != p->movie) ch = movie_exported(p->movie, link);
			if (av_diag > 1) fprintf(stderr, "attachMovie %s %s depth=%d found=%d\n", link, cname, depth - 16384, ch != NULL);
			free(link);
			if (!ch) {
				free(cname);
				return 1;
			}
		}
		if (depth < list->nlist && list->list[depth]) {
			clip_free(list->list[depth]);
			list->list[depth] = NULL, fl_ngen++;
		}
		k = list_at(list, depth, 1);
		k->name = cname, fl_ngen++;
		if (dup) {
			k->m = c->m;
			k->cx = c->cx;
			clip_set_char(k, c->charId);
		} else if (attach) {
			av_init_clip = k, av_init_obj = n > 3 && args[3].t == AV_OBJ ? args[3].o : NULL;
			clip_set_char(k, ch->id);
		}
		else if (name[6] == 'T' || name[6] == 't') {
			/* a text field: a character of its own with the size the script gave, text from the clip's text */
			FlChar *tc = (FlChar *)calloc(1, sizeof *tc);
			tc->type = FLC_EDIT;
			tc->fontHeight = 240;
			tc->textColor.a = 255;
			tc->initial = gui_strdup("");
			tc->bw = n > 4 ? (float)(av_tonum(p, args[4]) * 20) : 1000;
			tc->bh = n > 5 ? (float)(av_tonum(p, args[5]) * 20) : 400;
			k->ownChar = tc;
			k->inst = inst_new(tc, k);
			if (n > 2) k->m.tx = (float)(av_tonum(p, args[2]) * 20);
			if (n > 3) k->m.ty = (float)(av_tonum(p, args[3]) * 20);
			k->m.ident = 0;
			k->scripted = 1;
		} else {
			/* an empty timeline: one frame, nothing in it */
			static FlMovie empty;
			if (!empty.nframes) {
				empty.nframes = 1;
				empty.frames = (FlFrame *)calloc(1, sizeof(FlFrame));
				empty.rate = 12;
			}
			k->movie = &empty;
			k->cur = 0;
			k->playing = 0;
		}
		{
			/* attachMovie(id, name, depth, init): the init object's members */
			AvVal init = attach && n > 3 ? args[3] : av_undef();
			AvObj *ko = av_clip_obj(k);
			av_init_clip = NULL, av_init_obj = NULL;
			if (init.t == AV_OBJ)
				for (int i = 0; i < init.o->np; i++) av_set_member(p, av_obj(ko), init.o->p[i].name, init.o->p[i].v);
			*ret = av_obj(ko);
		}
	} else if (!_stricmp(name, "setTextFormat") || !_stricmp(name, "setNewTextFormat")) {
		if (a0.t == AV_OBJ) av_set_prop(av_clip_obj(c), "__fmt", a0);
	} else if (!_stricmp(name, "getTextFormat")) {
		AvProp *pr = av_find(av_clip_obj(c), "__fmt");
		if (pr) *ret = av_copy(pr->v);
	} else if (!_stricmp(name, "removeMovieClip")) {
		if (c->parent && c->depth >= 16384 && c->depth < c->parent->nlist && c->parent->list[c->depth] == c) {
			FlClip *par = c->parent;
			int d = c->depth;
			clip_free(c);
			par->list[d] = NULL, fl_ngen++;
		}
	} else if (!_stricmp(name, "swapDepths")) {
		FlClip *par = c->parent;
		int to = -1;
		if (!par) return 1;
		if (a0.t == AV_OBJ && a0.o->kind == AVK_CLIP && a0.o->clip && a0.o->clip->parent == par) to = a0.o->clip->depth;
		else if (a0.t != AV_UNDEF) to = av_toint(p, a0) + 16384;
		if (to >= 0 && to <= 0x1FFFF && to != c->depth) {
			FlClip *other;
			int from = c->depth;
			list_at(par, to, 0);
			if (to >= par->nlist) list_at(par, to, 1), clip_free(par->list[to]), par->list[to] = NULL;
			other = par->list[to];
			par->list[to] = c, fl_ngen++;
			par->list[from] = other, fl_ngen++;
			c->depth = to;
			if (other) other->depth = from;
			c->scripted = 1;
		}
	} else if (!_stricmp(name, "getNextHighestDepth")) {
		int d = 0;
		for (int i = 0; i < c->nlist; i++)
			if (c->list[i]) d = i + 1;
		*ret = av_num(d > 16384 ? d - 16384 : 0);
	} else if (!_stricmp(name, "getBounds") || !_stricmp(name, "getRect")) {
		float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
		AvObj *b = av_new(p, AVK_OBJECT);
		if (clip_local_bounds(c, &x0, &y0, &x1, &y1) && a0.t == AV_OBJ && a0.o->kind == AVK_CLIP && a0.o->clip && a0.o->clip != c) {
			/* in the coordinates of another clip */
			FlMat g = clip_global(c, &p->map), h = clip_global(a0.o->clip, &p->map), hi = fm_inverse(&h);
			float ax, ay, bx, by;
			fm_apply(&g, x0, y0, &ax, &ay);
			fm_apply(&g, x1, y1, &bx, &by);
			fm_apply(&hi, ax, ay, &x0, &y0);
			fm_apply(&hi, bx, by, &x1, &y1);
		}
		av_set_prop(b, "xMin", av_num(x0 / 20.0));
		av_set_prop(b, "yMin", av_num(y0 / 20.0));
		av_set_prop(b, "xMax", av_num(x1 / 20.0));
		av_set_prop(b, "yMax", av_num(y1 / 20.0));
		*ret = av_obj(b);
	} else if (!_stricmp(name, "localToGlobal") || !_stricmp(name, "globalToLocal")) {
		/* the point object's x and y, in place */
		if (a0.t == AV_OBJ) {
			FlMat g = clip_global(c, &p->map), root = clip_global(p->root, &p->map), m;
			AvVal xv = av_get_member(p, a0, "x"), yv = av_get_member(p, a0, "y");
			float x = (float)(av_tonum(p, xv) * 20), y = (float)(av_tonum(p, yv) * 20), sx, sy;
			if (name[0] == 'l' || name[0] == 'L') {
				m = fm_inverse(&root);
				fm_apply(&g, x, y, &sx, &sy);
			} else {
				m = fm_inverse(&g);
				fm_apply(&root, x, y, &sx, &sy);
			}
			fm_apply(&m, sx, sy, &x, &y);
			av_set_member(p, a0, "x", av_num(x / 20.0));
			av_set_member(p, a0, "y", av_num(y / 20.0));
			av_drop(&xv), av_drop(&yv);
		}
	} else if (!_stricmp(name, "setMask") || !_stricmp(name, "getURL") || !_stricmp(name, "useHandCursor")) {
		/* masks set by scripts are not drawn */
	} else return 0;
	return 1;
}

static AvVal av_call(FlPlayer *p, AvVal fn, AvVal thisv, AvVal *args, int n, int depth);
static AvVal av_exec(FlPlayer *p, FlClip *target, const unsigned char *code, int len, AvObj *locals, AvVal *regs, int nregs, int depth);
static AvVal av_construct(FlPlayer *p, AvVal ctor, const char *name, AvVal *args, int n, int depth);

/* Arrays: elements under "0", "1", ... and a length. */

static int av_arr_len(FlPlayer *p, AvObj *a) {
	AvProp *len = av_find(a, "length");
	return len ? av_toint(p, len->v) : 0;
}

static AvVal av_arr_get(AvObj *a, int i) {
	char k[16];
	AvProp *pr;
	snprintf(k, sizeof k, "%d", i);
	pr = av_find(a, k);
	return pr ? av_copy(pr->v) : av_undef();
}

static void av_arr_set(FlPlayer *p, AvObj *a, int i, AvVal v) {
	char k[16];
	snprintf(k, sizeof k, "%d", i);
	av_set_member(p, av_obj(a), k, v);
}

static AvObj *av_array(FlPlayer *p) {
	AvObj *a = av_new(p, AVK_ARRAY);
	av_set_prop(a, "length", av_num(0));
	return a;
}

static char *av_join(FlPlayer *p, AvObj *a, const char *sep) {
	size_t cap = 64, len = 0;
	char *out = (char *)malloc(cap);
	int n = av_arr_len(p, a);
	out[0] = 0;
	for (int i = 0; i < n; i++) {
		AvVal v = av_arr_get(a, i);
		char *s = v.t == AV_UNDEF || v.t == AV_NULL ? gui_strdup("") : av_tostr(p, v);
		size_t need = len + strlen(s) + strlen(sep) + 1;
		if (need > cap) {
			while (cap < need) cap *= 2;
			out = (char *)realloc(out, cap);
		}
		if (i) strcpy(out + len, sep), len += strlen(sep);
		strcpy(out + len, s);
		len += strlen(s);
		free(s);
		av_drop(&v);
	}
	return out;
}

static int av_cmp_values(FlPlayer *p, AvVal a, AvVal b, int numeric) {
	if (numeric || (a.t == AV_NUM && b.t == AV_NUM)) {
		double x = av_tonum(p, a), y = av_tonum(p, b);
		return x < y ? -1 : x > y;
	}
	{
		char *x = av_tostr(p, a), *y = av_tostr(p, b);
		int r = strcmp(x, y);
		free(x), free(y);
		return r;
	}
}

/* Array methods; 0 when the name is not one */
static int av_array_method(FlPlayer *p, AvObj *a, const char *name, AvVal *args, int n, AvVal *ret, int depth) {
	int len = av_arr_len(p, a);
	if (!_stricmp(name, "push")) {
		for (int i = 0; i < n; i++) av_arr_set(p, a, len + i, args[i]);
		*ret = av_num(len + n);
	} else if (!_stricmp(name, "pop")) {
		if (len > 0) {
			*ret = av_arr_get(a, len - 1);
			av_set_member(p, av_obj(a), "length", av_num(len - 1));
		}
	} else if (!_stricmp(name, "shift") || !_stricmp(name, "unshift")) {
		AvVal *all = (AvVal *)calloc((size_t)len + (size_t)n + 1, sizeof(AvVal));
		int m = 0;
		if (name[0] == 'u' || name[0] == 'U')
			for (int i = 0; i < n; i++) all[m++] = av_copy(args[i]);
		for (int i = 0; i < len; i++) all[m++] = av_arr_get(a, i);
		if (name[0] == 's' || name[0] == 'S') {
			*ret = m ? all[0] : av_undef();
			av_set_member(p, av_obj(a), "length", av_num(0));
			for (int i = 1; i < m; i++) av_arr_set(p, a, i - 1, all[i]), av_drop(&all[i]);
		} else {
			av_set_member(p, av_obj(a), "length", av_num(0));
			for (int i = 0; i < m; i++) av_arr_set(p, a, i, all[i]), av_drop(&all[i]);
			*ret = av_num(m);
		}
		free(all);
	} else if (!_stricmp(name, "join") || !_stricmp(name, "toString")) {
		char *sep = n > 0 && args[0].t != AV_UNDEF ? av_tostr(p, args[0]) : gui_strdup(","), *s = av_join(p, a, sep);
		*ret = av_str(s);
		free(s), free(sep);
	} else if (!_stricmp(name, "reverse")) {
		for (int i = 0; i < len / 2; i++) {
			AvVal x = av_arr_get(a, i), y = av_arr_get(a, len - 1 - i);
			av_arr_set(p, a, i, y);
			av_arr_set(p, a, len - 1 - i, x);
			av_drop(&x), av_drop(&y);
		}
		*ret = av_obj(a);
	} else if (!_stricmp(name, "slice") || !_stricmp(name, "concat") || !_stricmp(name, "splice")) {
		AvObj *r = av_array(p);
		int c = name[1] == 'o' || name[1] == 'O';
		if (c) {
			int k = 0;
			for (int i = 0; i < len; i++) {
				AvVal v = av_arr_get(a, i);
				av_arr_set(p, r, k++, v);
				av_drop(&v);
			}
			for (int i = 0; i < n; i++) {
				if (args[i].t == AV_OBJ && args[i].o->kind == AVK_ARRAY)
					for (int j = 0; j < av_arr_len(p, args[i].o); j++) {
						AvVal v = av_arr_get(args[i].o, j);
						av_arr_set(p, r, k++, v);
						av_drop(&v);
					}
				else av_arr_set(p, r, k++, args[i]);
			}
		} else {
			int from = n > 0 ? av_toint(p, args[0]) : 0, to;
			if (from < 0) from += len;
			if (from < 0) from = 0;
			if (from > len) from = len;
			if (name[1] == 'l' || name[1] == 'L') {
				to = n > 1 ? av_toint(p, args[1]) : len;
				if (to < 0) to += len;
				if (to > len) to = len;
				for (int i = from; i < to; i++) {
					AvVal v = av_arr_get(a, i);
					av_arr_set(p, r, i - from, v);
					av_drop(&v);
				}
			} else {
				/* splice(start, count, items...): the removed ones are returned */
				int count = n > 1 ? av_toint(p, args[1]) : len - from, m = 0;
				AvVal *rest;
				if (count < 0) count = 0;
				if (from + count > len) count = len - from;
				rest = (AvVal *)calloc((size_t)len + (size_t)n + 1, sizeof(AvVal));
				for (int i = 0; i < from; i++) rest[m++] = av_arr_get(a, i);
				for (int i = 0; i < count; i++) {
					AvVal v = av_arr_get(a, from + i);
					av_arr_set(p, r, i, v);
					av_drop(&v);
				}
				for (int i = 2; i < n; i++) rest[m++] = av_copy(args[i]);
				for (int i = from + count; i < len; i++) rest[m++] = av_arr_get(a, i);
				av_set_member(p, av_obj(a), "length", av_num(0));
				for (int i = 0; i < m; i++) av_arr_set(p, a, i, rest[i]), av_drop(&rest[i]);
				free(rest);
			}
		}
		*ret = av_obj(r);
	} else if (!_stricmp(name, "sort") || !_stricmp(name, "sortOn")) {
		/* insertion sort, by a compare function, a field (sortOn) or as text; option 16 is numeric, 2 descending */
		AvVal *v = (AvVal *)calloc((size_t)len + 1, sizeof(AvVal));
		AvVal fn = av_undef();
		char *field = NULL;
		int opts = 0, i;
		for (i = 0; i < len; i++) v[i] = av_arr_get(a, i);
		if (name[4]) {
			field = n > 0 ? av_tostr(p, args[0]) : gui_strdup("");
			if (n > 1) opts = av_toint(p, args[1]);
		} else if (n > 0 && args[0].t == AV_OBJ && args[0].o->kind == AVK_FUNC) {
			fn = args[0];
			if (n > 1) opts = av_toint(p, args[1]);
		} else if (n > 0) opts = av_toint(p, args[0]);
		for (i = 1; i < len; i++) {
			AvVal x = v[i];
			int j = i;
			while (j > 0) {
				int c;
				if (fn.t == AV_OBJ) {
					AvVal pair[2] = {v[j - 1], x}, r = av_call(p, fn, av_undef(), pair, 2, depth);
					c = (int)av_tonum(p, r);
					av_drop(&r);
				} else if (field) {
					AvVal fa = av_get_member(p, v[j - 1], field), fb = av_get_member(p, x, field);
					c = av_cmp_values(p, fa, fb, opts & 16);
					av_drop(&fa), av_drop(&fb);
				} else c = av_cmp_values(p, v[j - 1], x, opts & 16);
				if (opts & 2) c = -c;
				if (c <= 0) break;
				v[j] = v[j - 1];
				j--;
			}
			v[j] = x;
		}
		for (i = 0; i < len; i++) av_arr_set(p, a, i, v[i]), av_drop(&v[i]);
		free(v);
		free(field);
		*ret = av_obj(a);
	} else return 0;
	return 1;
}

/* String methods */
static int av_string_method(FlPlayer *p, const char *s, const char *name, AvVal *args, int n, AvVal *ret) {
	int len = (int)strlen(s);
	if (!_stricmp(name, "toUpperCase") || !_stricmp(name, "toLowerCase")) {
		char *u = gui_strdup(s);
		for (char *q = u; *q; q++) *q = (char)(name[2] == 'U' || name[2] == 'u' ? toupper((unsigned char)*q) : tolower((unsigned char)*q));
		*ret = av_str(u);
		free(u);
	} else if (!_stricmp(name, "charAt")) {
		int i = n > 0 ? av_toint(p, args[0]) : 0;
		char b[2] = {i >= 0 && i < len ? s[i] : 0, 0};
		*ret = av_str(b);
	} else if (!_stricmp(name, "charCodeAt")) {
		int i = n > 0 ? av_toint(p, args[0]) : 0;
		*ret = i >= 0 && i < len ? av_num((unsigned char)s[i]) : av_num(NAN);
	} else if (!_stricmp(name, "indexOf") || !_stricmp(name, "lastIndexOf")) {
		char *needle = n > 0 ? av_tostr(p, args[0]) : gui_strdup("");
		int from = n > 1 ? av_toint(p, args[1]) : (name[0] == 'i' || name[0] == 'I' ? 0 : len), found = -1, nl = (int)strlen(needle);
		if (name[0] == 'i' || name[0] == 'I') {
			const char *f = from >= 0 && from <= len ? strstr(s + from, needle) : NULL;
			found = f ? (int)(f - s) : -1;
		} else
			for (int i = from < len - nl ? from : len - nl; i >= 0; i--)
				if (!strncmp(s + i, needle, (size_t)nl)) {
					found = i;
					break;
				}
		*ret = av_num(found);
		free(needle);
	} else if (!_stricmp(name, "substr") || !_stricmp(name, "substring") || !_stricmp(name, "slice")) {
		int a = n > 0 ? av_toint(p, args[0]) : 0, b;
		char *u;
		if (!_stricmp(name, "substr")) {
			if (a < 0) a += len;
			b = a + (n > 1 ? av_toint(p, args[1]) : len - a);
		} else if (!_stricmp(name, "slice")) {
			if (a < 0) a += len;
			b = n > 1 ? av_toint(p, args[1]) : len;
			if (b < 0) b += len;
		} else {
			b = n > 1 ? av_toint(p, args[1]) : len;
			if (a < 0) a = 0;
			if (b < 0) b = 0;
			if (b < a) {
				int t = a;
				a = b, b = t;
			}
		}
		if (a < 0) a = 0;
		if (a > len) a = len;
		if (b > len) b = len;
		if (b < a) b = a;
		u = (char *)malloc((size_t)(b - a) + 1);
		memcpy(u, s + a, (size_t)(b - a));
		u[b - a] = 0;
		*ret = av_str(u);
		free(u);
	} else if (!_stricmp(name, "split")) {
		AvObj *r = av_array(p);
		char *sep = n > 0 && args[0].t != AV_UNDEF ? av_tostr(p, args[0]) : NULL;
		int k = 0;
		if (!sep) {
			AvVal v = av_str(s);
			av_arr_set(p, r, 0, v);
			av_drop(&v);
		} else if (!*sep)
			for (int i = 0; i < len; i++) {
				char b[2] = {s[i], 0};
				AvVal v = av_str(b);
				av_arr_set(p, r, k++, v);
				av_drop(&v);
			}
		else {
			const char *at = s;
			for (;;) {
				const char *f = strstr(at, sep);
				char *part = (char *)malloc((f ? (size_t)(f - at) : strlen(at)) + 1);
				AvVal v;
				memcpy(part, at, f ? (size_t)(f - at) : strlen(at));
				part[f ? (size_t)(f - at) : strlen(at)] = 0;
				v = av_str(part);
				av_arr_set(p, r, k++, v);
				av_drop(&v);
				free(part);
				if (!f) break;
				at = f + strlen(sep);
			}
		}
		free(sep);
		*ret = av_obj(r);
	} else if (!_stricmp(name, "concat")) {
		size_t cap = (size_t)len + 1;
		char *out = (char *)malloc(cap);
		strcpy(out, s);
		for (int i = 0; i < n; i++) {
			char *x = av_tostr(p, args[i]);
			cap += strlen(x);
			out = (char *)realloc(out, cap);
			strcat(out, x);
			free(x);
		}
		*ret = av_str(out);
		free(out);
	} else if (!_stricmp(name, "toString") || !_stricmp(name, "valueOf")) *ret = av_str(s);
	else return 0;
	return 1;
}

static double av_epoch, av_sim_ms;
static int av_nstreams;
static double av_now_ms(void) {
	FILETIME ft;
	ULARGE_INTEGER u;
	if (av_epoch > 0) return av_epoch + av_sim_ms + (double)(av_ops / 20000);
	GetSystemTimeAsFileTime(&ft);
	u.LowPart = ft.dwLowDateTime;
	u.HighPart = ft.dwHighDateTime;
	return (double)(u.QuadPart / 10000ULL) - 11644473600000.0;
}

/* Date: local time of the date's milliseconds */
static int av_date_method(FlPlayer *p, AvObj *o, const char *name, AvVal *args, int n, AvVal *ret) {
	time_t t = (time_t)(o->date / 1000);
	struct tm tm, *lt = localtime(&t);
	if (!lt) return 0;
	tm = *lt;
	if (!_stricmp(name, "getTime") || !_stricmp(name, "valueOf")) *ret = av_num(o->date);
	else if (!_stricmp(name, "getFullYear")) *ret = av_num(tm.tm_year + 1900);
	else if (!_stricmp(name, "getYear")) *ret = av_num(tm.tm_year);
	else if (!_stricmp(name, "getMonth")) *ret = av_num(tm.tm_mon);
	else if (!_stricmp(name, "getDate")) *ret = av_num(tm.tm_mday);
	else if (!_stricmp(name, "getDay")) *ret = av_num(tm.tm_wday);
	else if (!_stricmp(name, "getHours")) *ret = av_num(tm.tm_hour);
	else if (!_stricmp(name, "getMinutes")) *ret = av_num(tm.tm_min);
	else if (!_stricmp(name, "getSeconds")) *ret = av_num(tm.tm_sec);
	else if (!_stricmp(name, "getMilliseconds")) *ret = av_num(fmod(o->date, 1000));
	else if (!_stricmp(name, "setTime") && n > 0) o->date = av_tonum(p, args[0]);
	else if (!_stricmp(name, "toString")) {
		char b[64];
		strftime(b, sizeof b, "%a %b %d %H:%M:%S %Y", &tm);
		*ret = av_str(b);
	} else return 0;
	return 1;
}

/* Color(clip): setRGB and setTransform set the clip's colour transform */

static FlImg *av_bmp_of(AvVal v) { return v.t == AV_OBJ && v.o->kind == AVK_BITMAP ? v.o->bmp : NULL; }
static AvVal av_bmp_new(FlPlayer *p, int w, int h, int alpha, unsigned fill) {
	AvObj *o = av_new(p, AVK_BITMAP);
	if (av_diag > 1) fprintf(stderr, "bmpnew %dx%d\n", w, h);
	o->proto = p->objectProto;
	o->bmp = (FlImg *)calloc(1, sizeof(FlImg));
	o->bmp->w = w > 0 ? w : 1, o->bmp->h = h > 0 ? h : 1;
	o->bmp->px = (unsigned *)malloc((size_t)o->bmp->w * o->bmp->h * 4);
	o->bmpAlpha = alpha;
	for (size_t i = 0; i < (size_t)o->bmp->w * o->bmp->h; i++) o->bmp->px[i] = alpha ? fill : fill | 0xFF000000u;
	return av_obj(o);
}
static unsigned av_over(unsigned d, unsigned s) {
	unsigned sa = s >> 24, da = d >> 24, oa, c[3];
	if (sa == 255) return s;
	if (!sa) return d;
	oa = sa + da * (255 - sa) / 255;
	for (int k = 0; k < 3; k++) {
		unsigned sh = 16 - 8 * k, sv = s >> sh & 255, dv = d >> sh & 255;
		c[k] = oa ? (sv * sa + dv * da * (255 - sa) / 255) / oa : 0;
		if (c[k] > 255) c[k] = 255;
	}
	return oa << 24 | c[0] << 16 | c[1] << 8 | c[2];
}
static int av_member_int(FlPlayer *p, AvVal v, const char *k) {
	AvVal m = av_get_member(p, v, k);
	int r = av_toint(p, m);
	av_drop(&m);
	return r;
}
static double av_member_num(FlPlayer *p, AvVal v, const char *k, double def) {
	AvVal m = av_get_member(p, v, k);
	double r = m.t == AV_UNDEF ? def : av_tonum(p, m);
	av_drop(&m);
	return r;
}
static FlMat av_matrix_of(FlPlayer *p, AvVal v) {
	FlMat m = fm_id();
	if (v.t != AV_OBJ) return m;
	m.a = (float)av_member_num(p, v, "a", 1), m.b = (float)av_member_num(p, v, "c", 0), m.c = (float)av_member_num(p, v, "b", 0), m.d = (float)av_member_num(p, v, "d", 1);
	m.tx = (float)av_member_num(p, v, "tx", 0), m.ty = (float)av_member_num(p, v, "ty", 0);
	m.ident = 0;
	return m;
}
static void av_bmp_blit(FlImg *dst, FlImg *src, int sx, int sy, int sw, int sh, const FlMat *m, int blend) {
	FlMat inv = fm_inverse(m);
	double xs[4] = {sx, sx + sw, sx, sx + sw}, ys[4] = {sy, sy, sy + sh, sy + sh};
	float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
	for (int k = 0; k < 4; k++) {
		float X = m->a * (float)xs[k] + m->b * (float)ys[k] + m->tx, Y = m->c * (float)xs[k] + m->d * (float)ys[k] + m->ty;
		if (X < x0) x0 = X;
		if (X > x1) x1 = X;
		if (Y < y0) y0 = Y;
		if (Y > y1) y1 = Y;
	}
	for (int y = (int)floorf(y0) < 0 ? 0 : (int)floorf(y0); y < (int)ceilf(y1) && y < dst->h; y++)
		for (int x = (int)floorf(x0) < 0 ? 0 : (int)floorf(x0); x < (int)ceilf(x1) && x < dst->w; x++) {
			float u = inv.a * (x + 0.5f) + inv.b * (y + 0.5f) + inv.tx, v = inv.c * (x + 0.5f) + inv.d * (y + 0.5f) + inv.ty;
			int iu = (int)floorf(u), iv = (int)floorf(v);
			if (iu < sx || iv < sy || iu >= sx + sw || iv >= sy + sh || iu >= src->w || iv >= src->h || iu < 0 || iv < 0) continue;
			dst->px[(size_t)y * dst->w + x] = blend ? av_over(dst->px[(size_t)y * dst->w + x], src->px[(size_t)iv * src->w + iu]) : src->px[(size_t)iv * src->w + iu];
		}
}
static int av_bitmap_method(FlPlayer *p, AvObj *o, const char *name, AvVal *args, int n, AvVal *ret) {
	FlImg *im = o->bmp;
	if (!im) return 1;
	if (!_stricmp(name, "fillRect") && n > 1) {
		int rx = av_member_int(p, args[0], "x"), ry = av_member_int(p, args[0], "y"), rw_ = av_member_int(p, args[0], "width"), rh_ = av_member_int(p, args[0], "height");
		unsigned col = (unsigned)(long long)av_tonum(p, args[1]);
		if (!o->bmpAlpha) col |= 0xFF000000u;
		for (int y = ry < 0 ? 0 : ry; y < ry + rh_ && y < im->h; y++)
			for (int x = rx < 0 ? 0 : rx; x < rx + rw_ && x < im->w; x++) im->px[(size_t)y * im->w + x] = col;
	} else if ((!_stricmp(name, "setPixel") || !_stricmp(name, "setPixel32")) && n > 2) {
		int x = av_toint(p, args[0]), y = av_toint(p, args[1]);
		unsigned col = (unsigned)(long long)av_tonum(p, args[2]);
		if (x >= 0 && y >= 0 && x < im->w && y < im->h) im->px[(size_t)y * im->w + x] = !_stricmp(name, "setPixel") || !o->bmpAlpha ? 0xFF000000u | (col & 0xFFFFFF) : col;
	} else if ((!_stricmp(name, "getPixel") || !_stricmp(name, "getPixel32")) && n > 1) {
		int x = av_toint(p, args[0]), y = av_toint(p, args[1]);
		unsigned v = x >= 0 && y >= 0 && x < im->w && y < im->h ? im->px[(size_t)y * im->w + x] : 0;
		*ret = av_num(!_stricmp(name, "getPixel") ? (double)(v & 0xFFFFFF) : (double)v);
	} else if (!_stricmp(name, "copyPixels") && n > 2) {
		FlImg *src = av_bmp_of(args[0]);
		int sx = av_member_int(p, args[1], "x"), sy = av_member_int(p, args[1], "y"), sw = av_member_int(p, args[1], "width"), sh = av_member_int(p, args[1], "height"), dx = av_member_int(p, args[2], "x"), dy = av_member_int(p, args[2], "y");
		if (getenv("FLASH_DRAWDBG") && src) fprintf(stderr, "COPY src=%dx%d rect=%d,%d,%d,%d dst=%dx%d at %d,%d%c", src->w, src->h, sx, sy, sw, sh, im->w, im->h, dx, dy, 10);
		if (src)
			for (int y = 0; y < sh; y++)
				for (int x = 0; x < sw; x++) {
					int X = sx + x, Y = sy + y, DX = dx + x, DY = dy + y;
					if (X < 0 || Y < 0 || X >= src->w || Y >= src->h || DX < 0 || DY < 0 || DX >= im->w || DY >= im->h) continue;
					im->px[(size_t)DY * im->w + DX] = av_over(im->px[(size_t)DY * im->w + DX], src->px[(size_t)Y * src->w + X]);
				}
	} else if (!_stricmp(name, "draw") && n > 0) {
		FlMat m = n > 1 ? av_matrix_of(p, args[1]) : fm_id();
		FlImg *src = av_bmp_of(args[0]), *real = im, tmp;
		int ct = n > 2 && args[2].t == AV_OBJ && av_find(args[2].o, "alphaMultiplier") != NULL;
		if (ct) memset(&tmp, 0, sizeof tmp), tmp.w = im->w, tmp.h = im->h, tmp.px = (unsigned *)calloc((size_t)im->w * im->h + 1, 4), im = &tmp;
		if (src) av_bmp_blit(im, src, 0, 0, src->w, src->h, &m, 1);
		else if (args[0].t == AV_OBJ && args[0].o->kind == AVK_CLIP && args[0].o->clip) {
			if ((long)im->w * im->h <= 90000) {
					FlImg big;
					FlMat m2 = m;
					memset(&big, 0, sizeof big);
					big.w = im->w * 2, big.h = im->h * 2, big.px = (unsigned *)calloc((size_t)big.w * big.h + 1, 4);
					m2.a *= 2, m2.b *= 2, m2.c *= 2, m2.d *= 2, m2.tx *= 2, m2.ty *= 2, m2.ident = 0;
					fl_draw_clip_to_image(args[0].o->clip, &big, m2, p->movie);
					for (int y = 0; y < im->h; y++)
						for (int x = 0; x < im->w; x++) {
							unsigned asum = 0, rs = 0, gs = 0, bs = 0;
							for (int k = 0; k < 4; k++) {
								unsigned v = big.px[(size_t)(y * 2 + k / 2) * big.w + x * 2 + k % 2], a = v >> 24;
								asum += a, rs += (v >> 16 & 255) * a, gs += (v >> 8 & 255) * a, bs += (v & 255) * a;
							}
							if (asum) im->px[(size_t)y * im->w + x] = av_over(im->px[(size_t)y * im->w + x], (asum / 4) << 24 | (rs / asum) << 16 | (gs / asum) << 8 | bs / asum);
						}
					free(big.px);
				} else fl_draw_clip_to_image(args[0].o->clip, im, m, p->movie);
			if (getenv("FLASH_DRAWDBG")) { long cnt = 0; for (long q = 0; q < (long)im->w * im->h; q++) cnt += im->px[q] >> 24 != 0; FlClip *dc = args[0].o->clip; fprintf(stderr, "DRAW %dx%d opaque=%ld children=%d vis=%d m=%g,%g,%g,%g,%g,%g%c", im->w, im->h, cnt, dc->nlist, dc->visible, m.a, m.b, m.c, m.d, m.tx, m.ty, 10); }
		}
		if (ct) {
			static const char *mk[4] = {"redMultiplier", "greenMultiplier", "blueMultiplier", "alphaMultiplier"}, *ak[4] = {"redOffset", "greenOffset", "blueOffset", "alphaOffset"};
			double mu[4], ad[4];
			for (int q = 0; q < 4; q++) mu[q] = av_tonum(p, av_get_member(p, args[2], mk[q])), ad[q] = av_tonum(p, av_get_member(p, args[2], ak[q]));
			for (long q = 0; q < (long)tmp.w * tmp.h; q++) {
				unsigned v = tmp.px[q], c[4] = {v >> 16 & 255, v >> 8 & 255, v & 255, v >> 24};
				if (!c[3]) continue;
				for (int z = 0; z < 4; z++) { double r = c[z] * mu[z] + ad[z]; c[z] = r < 0 ? 0 : r > 255 ? 255 : (unsigned)r; }
				real->px[q] = av_over(real->px[q], c[3] << 24 | c[0] << 16 | c[1] << 8 | c[2]);
			}
			free(tmp.px);
		}
	} else if (!_stricmp(name, "applyFilter") && n > 3 && args[3].t == AV_OBJ) {
		FlImg *src = av_bmp_of(args[0]);
		AvProp *fk = av_find(args[3].o, "filterKind");
		if (src && fk && fk->v.t == AV_STR && !_stricmp(fk->v.s, "GlowFilter")) {
			int sx = av_member_int(p, args[1], "x"), sy = av_member_int(p, args[1], "y"), sw = av_member_int(p, args[1], "width"), sh = av_member_int(p, args[1], "height"), dx = av_member_int(p, args[2], "x"), dy = av_member_int(p, args[2], "y");
			unsigned col = (unsigned)av_toint(p, av_get_member(p, args[3], "color"));
			double ga = av_tonum(p, av_get_member(p, args[3], "alpha")), st = av_tonum(p, av_get_member(p, args[3], "strength"));
			int rx = (int)(av_tonum(p, av_get_member(p, args[3], "blurX")) / 2 + 0.5), ry = (int)(av_tonum(p, av_get_member(p, args[3], "blurY")) / 2 + 0.5);
			size_t cnt = (size_t)(sw > 0 ? sw : 0) * (sh > 0 ? sh : 0);
			float *a0 = (float *)calloc(cnt + 1, sizeof(float)), *a1 = (float *)calloc(cnt + 1, sizeof(float));
			unsigned *snap = (unsigned *)malloc(cnt * 4 + 4);
			for (int y = 0; y < sh; y++) for (int x = 0; x < sw; x++) { int X = sx + x, Y = sy + y; unsigned v = X >= 0 && Y >= 0 && X < src->w && Y < src->h ? src->px[(size_t)Y * src->w + X] : 0; snap[(size_t)y * sw + x] = v; a0[(size_t)y * sw + x] = (v >> 24) / 255.0f; }
			for (int y = 0; y < sh; y++) for (int x = 0; x < sw; x++) { float t = 0; for (int k = -rx; k <= rx; k++) { int xx = x + k; if (xx >= 0 && xx < sw) t += a0[(size_t)y * sw + xx]; } a1[(size_t)y * sw + x] = t / (2 * rx + 1); }
			for (int y = 0; y < sh; y++) for (int x = 0; x < sw; x++) { float t = 0; for (int k = -ry; k <= ry; k++) { int yy = y + k; if (yy >= 0 && yy < sh) t += a1[(size_t)yy * sw + x]; } a0[(size_t)y * sw + x] = t / (2 * ry + 1); }
			for (int y = 0; y < sh; y++) for (int x = 0; x < sw; x++) {
				int DX = dx + x, DY = dy + y;
				double ea = a0[(size_t)y * sw + x] * st * ga;
				unsigned g, v = snap[(size_t)y * sw + x];
				if (DX < 0 || DY < 0 || DX >= im->w || DY >= im->h) continue;
				ea = ea > 1 ? 1 : ea;
				g = ((unsigned)(ea * 255) << 24) | (col & 0xFFFFFF);
				im->px[(size_t)DY * im->w + DX] = av_over(g, v);
			}
			free(a0), free(a1), free(snap);
		}
	if (src && fk && fk->v.t == AV_STR && !_stricmp(fk->v.s, "ColorMatrixFilter")) {
		int sx = av_member_int(p, args[1], "x"), sy = av_member_int(p, args[1], "y"), sw = av_member_int(p, args[1], "width"), sh = av_member_int(p, args[1], "height"), dx = av_member_int(p, args[2], "x"), dy = av_member_int(p, args[2], "y");
		AvVal mv = av_get_member(p, args[3], "matrix");
		double mt[20];
		for (int q = 0; q < 20; q++) { char kn[8]; sprintf(kn, "%d", q); mt[q] = mv.t == AV_OBJ ? av_tonum(p, av_get_member(p, mv, kn)) : (q % 6 == 0 && q < 19); }
		for (int y = 0; y < sh; y++) for (int x = 0; x < sw; x++) {
			int X = sx + x, Y = sy + y, DX = dx + x, DY = dy + y;
			unsigned v, a;
			double c[4], r[4];
			if (X < 0 || Y < 0 || X >= src->w || Y >= src->h || DX < 0 || DY < 0 || DX >= im->w || DY >= im->h) continue;
			v = src->px[(size_t)Y * src->w + X], a = v >> 24;
			c[0] = a ? (v >> 16 & 255) * 255.0 / a : 0, c[1] = a ? (v >> 8 & 255) * 255.0 / a : 0, c[2] = a ? (v & 255) * 255.0 / a : 0, c[3] = a;
			for (int q = 0; q < 4; q++) { r[q] = mt[q * 5] * c[0] + mt[q * 5 + 1] * c[1] + mt[q * 5 + 2] * c[2] + mt[q * 5 + 3] * c[3] + mt[q * 5 + 4]; r[q] = r[q] < 0 ? 0 : r[q] > 255 ? 255 : r[q]; }
			im->px[(size_t)DY * im->w + DX] = (unsigned)(r[3] + 0.5) << 24 | (unsigned)(r[0] * r[3] / 255 + 0.5) << 16 | (unsigned)(r[1] * r[3] / 255 + 0.5) << 8 | (unsigned)(r[2] * r[3] / 255 + 0.5);
		}
	}
	} else if (!_stricmp(name, "clone")) {
		*ret = av_bmp_new(p, im->w, im->h, o->bmpAlpha, 0);
		memcpy(ret->o->bmp->px, im->px, (size_t)im->w * im->h * 4);
	} else if (!_stricmp(name, "dispose")) {
		free(im->px), im->px = (unsigned *)calloc(1, 4), im->w = im->h = 1;
	} else if (!_stricmp(name, "hitTest") || !_stricmp(name, "getColorBoundsRect")) *ret = av_bool(0);
	return 1;
}
static int av_color_method(FlPlayer *p, AvObj *o, const char *name, AvVal *args, int n, AvVal *ret) {
	FlClip *c = o->colorClip;
	if (!c) return 1;
	if (!_stricmp(name, "setRGB") && n > 0) {
		unsigned rgb = (unsigned)av_toint(p, args[0]);
		c->cx.mul[0] = c->cx.mul[1] = c->cx.mul[2] = 0;
		c->cx.add[0] = (rgb >> 16 & 255) / 255.0f;
		c->cx.add[1] = (rgb >> 8 & 255) / 255.0f;
		c->cx.add[2] = (rgb & 255) / 255.0f;
		c->cx.ident = 0;
		c->scripted = 1;
	} else if (!_stricmp(name, "getRGB")) {
		*ret = av_num((double)((int)(c->cx.add[0] * 255) << 16 | (int)(c->cx.add[1] * 255) << 8 | (int)(c->cx.add[2] * 255)));
	} else if (!_stricmp(name, "setTransform") && n > 0 && args[0].t == AV_OBJ) {
		static const char *mk[4] = {"ra", "ga", "ba", "aa"}, *ak[4] = {"rb", "gb", "bb", "ab"};
		for (int i = 0; i < 4; i++) {
			AvProp *m = av_find(args[0].o, mk[i]), *a = av_find(args[0].o, ak[i]);
			if (m) c->cx.mul[i] = (float)(av_tonum(p, m->v) / 100);
			if (a) c->cx.add[i] = (float)(av_tonum(p, a->v) / 255);
		}
		c->cx.ident = 0;
		c->scripted = 1;
	} else if (!_stricmp(name, "getTransform")) {
		AvObj *t = av_new(p, AVK_OBJECT);
		static const char *mk[4] = {"ra", "ga", "ba", "aa"}, *ak[4] = {"rb", "gb", "bb", "ab"};
		for (int i = 0; i < 4; i++) {
			av_set_prop(t, mk[i], av_num(c->cx.mul[i] * 100));
			av_set_prop(t, ak[i], av_num(c->cx.add[i] * 255));
		}
		*ret = av_obj(t);
	} else return 0;
	return 1;
}

static int av_load_text(FlPlayer *p, const char *url, char **out);
static void av_parse_vars(FlPlayer *p, AvObj *o, const char *s);
static void av_xml_parse(FlPlayer *p, AvObj *doc, const char *s);
static void av_queue_call(FlPlayer *p, AvObj *obj, const char *event, AvVal arg);
static int av_sound_method(FlPlayer *p, AvObj *o, const char *name, AvVal *args, int n, AvVal *ret);
static int av_xml_method(FlPlayer *p, AvObj *o, const char *name, AvVal *args, int n, AvVal *ret);
static int av_key_down(int k);
static void av_listener_add(FlPlayer *p, AvObj *o, AvVal l);
static void av_listener_remove(FlPlayer *p, AvObj *o, AvVal l);
static AvObj *av_native_proto(FlPlayer *p, AvObj *o);

/* obj.name(args) */
static AvVal av_call_method(FlPlayer *p, AvVal obj, const char *name, AvVal *args, int n, int depth) {
	AvVal ret = av_undef(), fn;
	if (obj.t == AV_OBJ) {
		AvObj *o = obj.o;
		if (o->kind == AVK_SUPER) {
			/* super.method(): the method of the parent class, on this */
			AvVal m = av_get_member(p, av_obj(o->proto), name);
			ret = av_call(p, m, o->superThis, args, n, depth);
			av_drop(&m);
			return ret;
		}
		if (o->kind == AVK_ARRAY && (!_stricmp(name, "push") || !_stricmp(name, "pop") || !_stricmp(name, "shift") || !_stricmp(name, "unshift") || !_stricmp(name, "splice") || !_stricmp(name, "slice") || !_stricmp(name, "concat") || !_stricmp(name, "join") || !_stricmp(name, "sort") || !_stricmp(name, "reverse") || !_stricmp(name, "indexOf") || !_stricmp(name, "sortOn"))) fn = av_undef();
		else fn = av_get_member(p, obj, name);
		if (fn.t == AV_OBJ && fn.o->kind == AVK_FUNC) {
			if (getenv("FLASH_AREA") && !strcmp(name, "GetCellList_Area")) { static int cnt; if (cnt == 0) av_trace_on = 1; if (cnt++ < 6) for (int q = 0; q < n; q++) { fprintf(stderr, "AREA arg%d t=%d n=%g", q, args[q].t, args[q].n); if (args[q].t == AV_OBJ) for (int k2 = 0; k2 < args[q].o->np && k2 < 12; k2++) fprintf(stderr, " %s=%g", args[q].o->p[k2].name, args[q].o->p[k2].v.n); fprintf(stderr, "%c", 10); } }
			ret = av_call(p, fn, obj, args, n, depth);
			av_drop(&fn);
			return ret;
		}
		av_drop(&fn);
		if (o->kind == AVK_FUNC) {
			/* Function.call(this, args...) and apply(this, array) */
			if (!_stricmp(name, "call")) return av_call(p, obj, n > 0 ? args[0] : av_undef(), args + (n > 0), n > 0 ? n - 1 : 0, depth);
			if (!_stricmp(name, "apply")) {
				AvVal list[32];
				int m = 0;
				if (n > 1 && args[1].t == AV_OBJ)
					for (; m < av_arr_len(p, args[1].o) && m < 32; m++) list[m] = av_arr_get(args[1].o, m);
				ret = av_call(p, obj, n > 0 ? args[0] : av_undef(), list, m, depth);
				for (int i = 0; i < m; i++) av_drop(&list[i]);
				return ret;
			}
		}
		if (o->kind == AVK_NATIVE && !_stricmp(o->native, "SharedObject") && !_stricmp(name, "getLocal")) {
			AvObj *so = av_new(p, AVK_OBJECT);
			so->proto = p->objectProto;
			av_set_prop(so, "data", av_obj(av_new(p, AVK_OBJECT)));
			((AvObj *)so->p[0].v.o)->proto = p->objectProto;
			return av_obj(so);
		}
		if (o->kind == AVK_OBJECT && !_stricmp(name, "flush") && av_find(o, "data")) return av_bool(1);
		if (o->kind == AVK_CLIP && o->clip && av_clip_method(p, o->clip, name, args, n, &ret)) return ret;
		if (o->kind == AVK_ARRAY && av_array_method(p, o, name, args, n, &ret, depth)) return ret;
		if (o->kind == AVK_DATE && av_date_method(p, o, name, args, n, &ret)) return ret;
		if (o->kind == AVK_COLOR && av_color_method(p, o, name, args, n, &ret)) return ret;
		if (o->kind == AVK_BITMAP && av_bitmap_method(p, o, name, args, n, &ret)) return ret;
		if (o->kind == AVK_SOUND && av_sound_method(p, o, name, args, n, &ret)) return ret;
		if (o->kind == AVK_XML && av_xml_method(p, o, name, args, n, &ret)) return ret;
		if (o->kind == AVK_NETCONN && !_stricmp(name, "connect")) return av_bool(1);
		if (o->kind == AVK_OBJECT && av_find(o, "__native")) {
			if (!_stricmp(name, "connect") || !_stricmp(name, "send")) return av_bool(1);
			if (!_stricmp(name, "close") || !_stricmp(name, "allowDomain") || !_stricmp(name, "allowInsecureDomain") || !_stricmp(name, "hideBuiltInItems")) return av_undef();
			if (!_stricmp(name, "domain")) return av_str("localhost");
		}
		if (o->kind == AVK_NETSTREAM) {
			if (!_stricmp(name, "play") && n > 0) {
				char *url = av_tostr(p, args[0]);
				flv_open(p, o, url);
				free(url);
			} else if (!_stricmp(name, "pause") && o->stream) flv_set_paused(o->stream, n > 0 ? av_tobool(p, args[0]) : -1);
			else if (!_stricmp(name, "close")) flv_close(o);
			return ret;
		}
		if (o->kind == AVK_LOADVARS || o->kind == AVK_XML) {
			if (!_stricmp(name, "load") || !_stricmp(name, "sendAndLoad")) {
				/* a file of the movie's folder, read at once; onLoad(success) follows */
				char *url = av_tostr(p, n > 0 ? args[0] : av_undef()), *text = NULL;
				int ok = av_load_text(p, url, &text);
				if (ok && o->kind == AVK_LOADVARS) av_parse_vars(p, o, text);
				if (ok && o->kind == AVK_XML) av_xml_parse(p, o, text);
				av_set_prop(o, "loaded", av_bool(ok));
				av_queue_call(p, o, "onLoad", av_bool(ok));
				free(text);
				free(url);
				return av_bool(1);
			}
			if (o->kind == AVK_LOADVARS && (!_stricmp(name, "decode"))) {
				char *s = av_tostr(p, n > 0 ? args[0] : av_undef());
				av_parse_vars(p, o, s);
				free(s);
				return ret;
			}
			if (!_stricmp(name, "getBytesLoaded") || !_stricmp(name, "getBytesTotal")) return av_num(1000);
		}
		if (o->kind == AVK_MATH) {
			double a = n > 0 ? av_tonum(p, args[0]) : NAN, b = n > 1 ? av_tonum(p, args[1]) : NAN;
			if (!_stricmp(name, "abs")) return av_num(fabs(a));
			if (!_stricmp(name, "floor")) return av_num(floor(a));
			if (!_stricmp(name, "ceil")) return av_num(ceil(a));
			if (!_stricmp(name, "round")) return av_num(floor(a + 0.5));
			if (!_stricmp(name, "sqrt")) return av_num(sqrt(a));
			if (!_stricmp(name, "sin")) return av_num(sin(a));
			if (!_stricmp(name, "cos")) return av_num(cos(a));
			if (!_stricmp(name, "tan")) return av_num(tan(a));
			if (!_stricmp(name, "asin")) return av_num(asin(a));
			if (!_stricmp(name, "acos")) return av_num(acos(a));
			if (!_stricmp(name, "atan")) return av_num(atan(a));
			if (!_stricmp(name, "atan2")) return av_num(atan2(a, b));
			if (!_stricmp(name, "exp")) return av_num(exp(a));
			if (!_stricmp(name, "log")) return av_num(log(a));
			if (!_stricmp(name, "pow")) return av_num(pow(a, b));
			if (!_stricmp(name, "min")) return av_num(n == 0 ? HUGE_VAL : n == 1 ? a : a < b ? a : b);
			if (!_stricmp(name, "max")) return av_num(n == 0 ? -HUGE_VAL : n == 1 ? a : a > b ? a : b);
			if (!_stricmp(name, "random")) return av_num(rand() / ((double)RAND_MAX + 1));
		}
		if (o->kind == AVK_KEY) {
			/* the keyboard of the machine: Flash's key codes are Windows' virtual keys */
			if (!_stricmp(name, "isDown")) {
				int k = n > 0 ? av_toint(p, args[0]) : 0;
				return av_bool(k > 0 && k < 256 && av_key_down(k));
			}
			if (!_stricmp(name, "isToggled")) return av_bool(n > 0 && (GetKeyState(av_toint(p, args[0])) & 1));
			if (!_stricmp(name, "getCode") || !_stricmp(name, "getAscii")) return av_num(p->lastKey);
			if (!_stricmp(name, "addListener") && n > 0) av_listener_add(p, o, args[0]);
			if (!_stricmp(name, "removeListener") && n > 0) av_listener_remove(p, o, args[0]);
			if (!_stricmp(name, "addListener") || !_stricmp(name, "removeListener")) return av_bool(1);
		}
		if (o->kind == AVK_MOUSE) {
			if (!_stricmp(name, "hide")) {
				ShowCursor(FALSE);
				return av_num(1);
			}
			if (!_stricmp(name, "show")) {
				ShowCursor(TRUE);
				return av_num(0);
			}
			if (!_stricmp(name, "addListener") && n > 0) av_listener_add(p, o, args[0]);
			if (!_stricmp(name, "removeListener") && n > 0) av_listener_remove(p, o, args[0]);
			if (!_stricmp(name, "addListener") || !_stricmp(name, "removeListener")) return av_bool(1);
		}
		if (o->kind == AVK_STRINGCLS && !_stricmp(name, "fromCharCode")) {
			char *s = (char *)malloc((size_t)n + 1);
			for (int i = 0; i < n; i++) s[i] = (char)av_toint(p, args[i]);
			s[n] = 0;
			ret = av_str(s);
			free(s);
			return ret;
		}
		if (o->kind == AVK_NATIVE && !_stricmp(o->native, "Object") && !_stricmp(name, "registerClass") && n > 1) {
			/* Object.registerClass(linkage, Class): clips of the exported character are of the class */
			char *link = av_tostr(p, args[0]);
			if (av_diag > 1 && args[1].t == AV_UNDEF) { AvProp *w = av_find(p->global, "World"); AvProp *in = w && w->v.t == AV_OBJ ? av_find(w->v.o, "Init") : NULL; if (in && in->v.t == AV_OBJ) for (int q = 0; q < in->v.o->np; q++) fprintf(stderr, "World.Init has %s\n", in->v.o->p[q].name); }
			if (av_diag > 1) fprintf(stderr, "registerClass %s found=%d type=%d\n", link, movie_exported(p->movie, link) != NULL, args[1].t);
			FlChar *ch = movie_exported(p->movie, link);
			if (ch) {
				char ckey[200];
				snprintf(ckey, sizeof ckey, "class:%s", link);
				av_set_prop(p->global, ckey, args[1]), free(ch->className), ch->className = gui_strdup(link);
			}
			free(link);
			return av_bool(ch != NULL);
		}
		if (!_stricmp(name, "hasOwnProperty")) {
			char *k = av_tostr(p, n > 0 ? args[0] : av_undef());
			ret = av_bool(av_find(o, k) != NULL);
			free(k);
			return ret;
		}
		if (!_stricmp(name, "toString")) {
			char *s = av_tostr(p, obj);
			ret = av_str(s);
			free(s);
			return ret;
		}
		if (!_stricmp(name, "valueOf")) return av_copy(obj);
		if (!_stricmp(name, "addProperty") || !_stricmp(name, "watch") || !_stricmp(name, "unwatch")) return av_bool(0);
	}
	if (obj.t == AV_OBJ && obj.o->kind == AVK_OBJECT && av_find(obj.o, "tx") && av_find(obj.o, "a")) {
		AvObj *m = obj.o;
		double a = av_member_num(p, obj, "a", 1), b = av_member_num(p, obj, "b", 0), c = av_member_num(p, obj, "c", 0), d = av_member_num(p, obj, "d", 1), tx = av_member_num(p, obj, "tx", 0), ty = av_member_num(p, obj, "ty", 0);
		double x = n > 0 ? av_tonum(p, args[0]) : 0, y = n > 1 ? av_tonum(p, args[1]) : x;
		if (!_stricmp(name, "scale")) a *= x, b *= x, tx *= x, c *= y, d *= y, ty *= y;
		else if (!_stricmp(name, "translate")) tx += x, ty += y;
		else if (!_stricmp(name, "identity")) a = d = 1, b = c = tx = ty = 0;
		else if (!_stricmp(name, "rotate")) {
			double cs = cos(x), sn = sin(x), na = a * cs - c * sn, nb = b * cs - d * sn, nc = a * sn + c * cs, nd = b * sn + d * cs, ntx = tx * cs - ty * sn, nty = tx * sn + ty * cs;
			a = na, b = nb, c = nc, d = nd, tx = ntx, ty = nty;
		} else if (!_stricmp(name, "concat") && n > 0) {
			double oa = av_member_num(p, args[0], "a", 1), ob = av_member_num(p, args[0], "b", 0), oc = av_member_num(p, args[0], "c", 0), od = av_member_num(p, args[0], "d", 1), otx = av_member_num(p, args[0], "tx", 0), oty = av_member_num(p, args[0], "ty", 0);
			double na = a * oa + c * ob, nb = b * oa + d * ob, nc = a * oc + c * od, nd = b * oc + d * od, ntx = tx * oa + ty * ob + otx, nty = tx * oc + ty * od + oty;
			a = na, b = nb, c = nc, d = nd, tx = ntx, ty = nty;
		} else if (!_stricmp(name, "clone")) {
			AvObj *r = av_new(p, AVK_OBJECT);
			r->proto = p->objectProto;
			av_set_prop(r, "a", av_num(a)), av_set_prop(r, "b", av_num(b)), av_set_prop(r, "c", av_num(c)), av_set_prop(r, "d", av_num(d)), av_set_prop(r, "tx", av_num(tx)), av_set_prop(r, "ty", av_num(ty));
			return av_obj(r);
		} else if (!_stricmp(name, "transformPoint") && n > 0) {
			double px = av_member_num(p, args[0], "x", 0), py = av_member_num(p, args[0], "y", 0);
			AvObj *r = av_new(p, AVK_OBJECT);
			r->proto = p->objectProto;
			av_set_prop(r, "x", av_num(a * px + c * py + tx)), av_set_prop(r, "y", av_num(b * px + d * py + ty));
			return av_obj(r);
		} else goto matrix_done;
		av_set_prop(m, "a", av_num(a)), av_set_prop(m, "b", av_num(b)), av_set_prop(m, "c", av_num(c)), av_set_prop(m, "d", av_num(d)), av_set_prop(m, "tx", av_num(tx)), av_set_prop(m, "ty", av_num(ty));
		return av_undef();
	}
matrix_done:
	if (obj.t == AV_OBJ && obj.o->kind == AVK_OBJECT && av_find(obj.o, "width") && av_find(obj.o, "height") && av_find(obj.o, "x")) {
		double x = av_member_num(p, obj, "x", 0), y = av_member_num(p, obj, "y", 0), w = av_member_num(p, obj, "width", 0), h = av_member_num(p, obj, "height", 0);
		double dx = n > 0 ? av_tonum(p, args[0]) : 0, dy = n > 1 ? av_tonum(p, args[1]) : 0;
		if (!_stricmp(name, "inflate")) {
			av_set_prop(obj.o, "x", av_num(x - dx)), av_set_prop(obj.o, "y", av_num(y - dy)), av_set_prop(obj.o, "width", av_num(w + 2 * dx)), av_set_prop(obj.o, "height", av_num(h + 2 * dy));
			return av_undef();
		}
		if (!_stricmp(name, "offset")) {
			av_set_prop(obj.o, "x", av_num(x + dx)), av_set_prop(obj.o, "y", av_num(y + dy));
			return av_undef();
		}
		if (!_stricmp(name, "clone")) {
			AvObj *r = av_new(p, AVK_OBJECT);
			r->proto = p->objectProto;
			av_set_prop(r, "x", av_num(x)), av_set_prop(r, "y", av_num(y)), av_set_prop(r, "width", av_num(w)), av_set_prop(r, "height", av_num(h));
			return av_obj(r);
		}
		if (!_stricmp(name, "contains")) return av_bool(dx >= x && dy >= y && dx < x + w && dy < y + h);
		if (!_stricmp(name, "isEmpty")) return av_bool(w <= 0 || h <= 0);
	}
	if (obj.t == AV_OBJ && obj.o->kind == AVK_OBJECT && av_find(obj.o, "x") && av_find(obj.o, "y") && !av_find(obj.o, "width") && !av_find(obj.o, "tx")) {
		double x = av_member_num(p, obj, "x", 0), y = av_member_num(p, obj, "y", 0);
		double ox = n > 0 ? av_member_num(p, args[0], "x", 0) : 0, oy = n > 0 ? av_member_num(p, args[0], "y", 0) : 0;
		AvObj *r = NULL;
		if (!_stricmp(name, "clone")) r = av_new(p, AVK_OBJECT), av_set_prop(r, "x", av_num(x)), av_set_prop(r, "y", av_num(y));
		else if (!_stricmp(name, "add")) r = av_new(p, AVK_OBJECT), av_set_prop(r, "x", av_num(x + ox)), av_set_prop(r, "y", av_num(y + oy));
		else if (!_stricmp(name, "subtract")) r = av_new(p, AVK_OBJECT), av_set_prop(r, "x", av_num(x - ox)), av_set_prop(r, "y", av_num(y - oy));
		else if (!_stricmp(name, "offset")) {
			av_set_prop(obj.o, "x", av_num(x + (n > 0 ? av_tonum(p, args[0]) : 0))), av_set_prop(obj.o, "y", av_num(y + (n > 1 ? av_tonum(p, args[1]) : 0)));
			return av_undef();
		} else if (!_stricmp(name, "equals")) return av_bool(n > 0 && ox == x && oy == y);
		else if (!_stricmp(name, "normalize")) {
			double len = sqrt(x * x + y * y), want = n > 0 ? av_tonum(p, args[0]) : 1;
			if (len > 0) av_set_prop(obj.o, "x", av_num(x / len * want)), av_set_prop(obj.o, "y", av_num(y / len * want));
			return av_undef();
		}
		if (r) {
			r->proto = p->objectProto;
			return av_obj(r);
		}
	}
	if (obj.t == AV_OBJ && av_diag > 1) { AvVal cid = av_get_member(p, obj, "_CLASSID_"); fprintf(stderr, "avm1: method %s not found kind=%d cls=%s np=%d proto=%d\n", name, obj.o->kind, cid.t == AV_STR ? cid.s : "?", obj.o->np, obj.o->proto != NULL); for (AvObj *q = obj.o->proto; q; q = q->proto) { AvProp *cp = av_find(q, "_CLASSID_"); fprintf(stderr, "  chain %s np=%d\n", cp && cp->v.t == AV_STR ? cp->v.s : "?", q->np); } }
	if (obj.t == AV_STR) av_string_method(p, obj.s, name, args, n, &ret);
	else if (obj.t == AV_NUM && !_stricmp(name, "toString")) {
		char b[80];
		int radix = n > 0 ? av_toint(p, args[0]) : 10;
		if (radix == 16 || radix == 2 || radix == 8) {
			long long v = (long long)obj.n;
			char tmp[80];
			int k = 0, neg = v < 0;
			if (neg) v = -v;
			do tmp[k++] = "0123456789abcdef"[v % radix], v /= radix;
			while (v && k < 70);
			if (neg) tmp[k++] = '-';
			for (int i = 0; i < k; i++) b[i] = tmp[k - 1 - i];
			b[k] = 0;
		} else av_numstr(obj.n, b, sizeof b);
		ret = av_str(b);
	}
	return ret;
}

/* A call of a function: its parameters as locals (DefineFunction2 puts them
   and this, arguments, super, _root, _parent, _global in registers as its
   flags say), on the clip it is a method of, or the one it was defined on. */
static AvVal av_call(FlPlayer *p, AvVal fn, AvVal thisv, AvVal *args, int n, int depth) {
	AvObj *f, *locals, *argsObj;
	FlClip *target;
	AvVal regs[256], r;
	int nregs = 0;
	if (fn.t == AV_OBJ && fn.o->kind == AVK_SUPER && depth <= 64) {
		/* super(args): the constructor of the parent class on the same object */
		AvProp *c = av_find(fn.o, "constructor");
		if (c && c->v.t == AV_OBJ && c->v.o->kind == AVK_FUNC) return av_call(p, c->v, fn.o->superThis, args, n, depth + 1);
		return av_undef();
	}
	if (fn.t != AV_OBJ || fn.o->kind != AVK_FUNC || depth > 64) return av_undef();
	f = fn.o;
	locals = av_new(p, AVK_OBJECT);
	p->objs = locals->next, av_nalloc--;
	argsObj = !f->fn2 || f->fnFlags & 0x04 || !(f->fnFlags & 0x08) ? av_array(p) : NULL;
	for (int i = 0; argsObj && i < n; i++) av_arr_set(p, argsObj, i, args[i]);
	target = thisv.t == AV_OBJ && thisv.o->kind == AVK_CLIP && thisv.o->clip ? thisv.o->clip : f->fnTarget;
	for (int i = 0; i < 256; i++) regs[i] = av_undef();
	if (f->fn2) {
		int k = 1, fl = f->fnFlags;
		AvObj *sup = NULL;
		if (fl & 0x10 || !(fl & 0x20)) {
			/* super: the class this one extends, through the prototype of this */
			AvObj *home = thisv.t == AV_OBJ ? thisv.o->proto : NULL, *q, *own = NULL;
			AvProp *fp = av_find(f, "prototype"), *cp;
			if (fp && fp->v.t == AV_OBJ) own = fp->v.o;
			for (q = thisv.t == AV_OBJ ? thisv.o->proto : NULL; q; q = q->proto) {
				int hit = q == own;
				for (int i = 0; !hit && i < q->np; i++) hit = q->p[i].v.t == AV_OBJ && q->p[i].v.o == f && strcmp(q->p[i].name, "constructor") && strcmp(q->p[i].name, "__constructor__");
				if (hit) { home = q; break; }
			}
			sup = av_new(p, AVK_SUPER);
			sup->proto = home ? home->proto : NULL;
			cp = home ? av_find(home, "constructor") : NULL;
			if (cp && cp->v.t == AV_OBJ && cp->v.o != f) av_set_prop(sup, "constructor", cp->v);
			sup->superThis = av_copy(thisv);
		}
		nregs = f->fnRegs;
		if (fl & 0x01) regs[k++] = av_copy(thisv);
		if (fl & 0x04) regs[k++] = av_obj(argsObj);
		if (fl & 0x10) regs[k++] = av_obj(sup);
		if (fl & 0x40) regs[k++] = av_obj(av_clip_obj(p->root));
		if (fl & 0x80) regs[k++] = target && target->parent ? av_obj(av_clip_obj(target->parent)) : av_undef();
		if (fl & 0x100) regs[k++] = av_obj(p->global);
		if (!(fl & 0x02)) av_set_prop(locals, "this", thisv);
		if (!(fl & 0x08)) av_set_prop(locals, "arguments", av_obj(argsObj));
		if (!(fl & 0x20) && sup) av_set_prop(locals, "super", av_obj(sup));
		for (int i = 0; i < f->nparams; i++) {
			AvVal v = i < n ? args[i] : av_undef();
			if (f->paramRegs[i]) {
				av_drop(&regs[f->paramRegs[i]]);
				regs[f->paramRegs[i]] = av_copy(v);
			} else av_set_prop(locals, f->params[i], v);
		}
	} else {
		for (int i = 0; i < f->nparams; i++) av_set_prop(locals, f->params[i], i < n ? args[i] : av_undef());
		av_set_prop(locals, "this", thisv);
		av_set_prop(locals, "arguments", av_obj(argsObj));
		nregs = 4;
	}
	av_in_pool = f->fnPool, av_in_npool = f->fnNPool;
	r = av_exec(p, target, f->fn.code, f->fn.len, locals, regs, nregs, depth + 1);
	for (int i = 0; i < 256; i++) av_drop(&regs[i]);
	for (int i = 0; i < locals->np; i++) free(locals->p[i].name), av_drop(&locals->p[i].v);
	free(locals->p), free(locals);
	return r;
}

/* new Name(args) or new ctor(args): built-in classes, or a function whose
   prototype the new object gets and which runs on it */
static AvVal av_construct(FlPlayer *p, AvVal ctor, const char *name, AvVal *args, int n, int depth) {
	AvObj *o;
	if (ctor.t == AV_OBJ && ctor.o->kind == AVK_FUNC) {
		AvVal r;
		o = av_new(p, AVK_OBJECT);
		o->proto = av_fn_prototype(p, ctor.o);
		av_set_prop(o, "__constructor__", ctor);
		r = av_call(p, ctor, av_obj(o), args, n, depth);
		if (r.t == AV_OBJ) return r;
		av_drop(&r);
		return av_obj(o);
	}
	if (ctor.t == AV_OBJ && ctor.o->kind == AVK_NATIVE) name = ctor.o->native;
	if (!name) return av_obj(av_new(p, AVK_OBJECT));
	{
		static const struct { const char *cls, *keys[8]; double def[8]; } shapes[] = {{"Point", {"x", "y"}, {0, 0}}, {"Rectangle", {"x", "y", "width", "height"}, {0, 0, 0, 0}}, {"Matrix", {"a", "b", "c", "d", "tx", "ty"}, {1, 0, 0, 1, 0, 0}}, {"ColorTransform", {"redMultiplier", "greenMultiplier", "blueMultiplier", "alphaMultiplier", "redOffset", "greenOffset", "blueOffset", "alphaOffset"}, {1, 1, 1, 1, 0, 0, 0, 0}}};
		for (size_t s = 0; s < sizeof shapes / sizeof shapes[0]; s++) {
			if (_stricmp(name, shapes[s].cls)) continue;
			o = av_new(p, AVK_OBJECT);
			o->proto = p->objectProto;
			for (int k = 0; k < 8 && shapes[s].keys[k]; k++) av_set_prop(o, shapes[s].keys[k], av_num(k < n && args[k].t != AV_UNDEF ? av_tonum(p, args[k]) : shapes[s].def[k]));
			return av_obj(o);
		}
	}
	if (!_stricmp(name, "LocalConnection") || !_stricmp(name, "ContextMenu")) {
		o = av_new(p, AVK_OBJECT);
		o->proto = p->objectProto;
		av_set_prop(o, "__native", av_str(name));
		return av_obj(o);
	}
	if (!_stricmp(name, "GlowFilter") || !_stricmp(name, "DropShadowFilter") || !_stricmp(name, "BlurFilter")) {
		static const char *gk[6] = {"color", "alpha", "blurX", "blurY", "strength", "quality"}, *dk[11] = {"distance", "angle", "color", "alpha", "blurX", "blurY", "strength", "quality", "inner", "knockout", "hideObject"};
		static const double gd[6] = {16711680, 1, 6, 6, 2, 1}, dd[11] = {4, 45, 0, 1, 4, 4, 1, 1, 0, 0, 0};
		int shadow = !_stricmp(name, "DropShadowFilter");
		o = av_new(p, AVK_OBJECT);
		o->proto = p->objectProto;
		av_set_prop(o, "filterKind", av_str(name));
		for (int q = 0; q < (shadow ? 11 : 6); q++) av_set_prop(o, shadow ? dk[q] : gk[q], av_num(q < n && args[q].t != AV_UNDEF ? av_tonum(p, args[q]) : shadow ? dd[q] : gd[q]));
		return av_obj(o);
	}
	if (!_stricmp(name, "ColorMatrixFilter")) {
		o = av_new(p, AVK_OBJECT);
		o->proto = p->objectProto;
		av_set_prop(o, "filterKind", av_str(name));
		if (n > 0) av_set_prop(o, "matrix", args[0]);
		return av_obj(o);
	}
	if (!_stricmp(name, "BitmapData")) return av_bmp_new(p, n > 0 ? av_toint(p, args[0]) : 1, n > 1 ? av_toint(p, args[1]) : 1, n > 2 ? av_tobool(p, args[2]) : 1, n > 3 ? (unsigned)(long long)av_tonum(p, args[3]) : 0xFFFFFFFFu);
	if (!_stricmp(name, "NetConnection")) return av_obj(av_new(p, AVK_NETCONN));
	if (!_stricmp(name, "NetStream")) return av_nstreams++, av_obj(av_new(p, AVK_NETSTREAM));
	if (!_stricmp(name, "LoadVars")) return av_obj(av_new(p, AVK_LOADVARS));
	if (!_stricmp(name, "XML")) {
		o = av_new(p, AVK_XML);
		if (n > 0 && args[0].t != AV_UNDEF) {
			char *s = av_tostr(p, args[0]);
			av_xml_parse(p, o, s);
			free(s);
		}
		return av_obj(o);
	}
	if (!_stricmp(name, "Sound")) {
		o = av_new(p, AVK_SOUND);
		o->colorClip = n > 0 && args[0].t == AV_OBJ && args[0].o->kind == AVK_CLIP ? args[0].o->clip : NULL;
		return av_obj(o);
	}
	if (!_stricmp(name, "Color")) {
		o = av_new(p, AVK_COLOR);
		if (n > 0) {
			AvVal t = args[0];
			if (t.t == AV_OBJ && t.o->kind == AVK_CLIP) o->colorClip = t.o->clip;
		}
		return av_obj(o);
	}
	if (!_stricmp(name, "Date")) {
		o = av_new(p, AVK_DATE);
		o->date = n == 1 ? av_tonum(p, args[0]) : av_now_ms();
		if (n >= 2) {
			struct tm tm;
			memset(&tm, 0, sizeof tm);
			tm.tm_year = av_toint(p, args[0]) - 1900;
			tm.tm_mon = av_toint(p, args[1]);
			tm.tm_mday = n > 2 ? av_toint(p, args[2]) : 1;
			tm.tm_hour = n > 3 ? av_toint(p, args[3]) : 0;
			tm.tm_min = n > 4 ? av_toint(p, args[4]) : 0;
			tm.tm_sec = n > 5 ? av_toint(p, args[5]) : 0;
			tm.tm_isdst = -1;
			o->date = (double)mktime(&tm) * 1000;
		}
		return av_obj(o);
	}
	if (!_stricmp(name, "Array")) {
		o = av_array(p);
		if (n == 1 && args[0].t == AV_NUM) av_set_prop(o, "length", av_num(av_toint(p, args[0])));
		else
			for (int i = 0; i < n; i++) av_arr_set(p, o, i, args[i]);
		return av_obj(o);
	}
	if (!_stricmp(name, "TextFormat")) {
		/* TextFormat(font, size, color, bold, italic, underline, url, target, align) */
		static const char *keys[] = {"font", "size", "color", "bold", "italic", "underline", "url", "target", "align"};
		o = av_new(p, AVK_OBJECT);
		for (int i = 0; i < n && i < 9; i++)
			if (args[i].t != AV_UNDEF && args[i].t != AV_NULL) av_set_prop(o, keys[i], args[i]);
		return av_obj(o);
	}
	return av_obj(av_new(p, AVK_OBJECT));
}

/* setInterval(fn, ms, args...) or setInterval(obj, "method", ms, args...) */
static int av_set_interval(FlPlayer *p, AvVal *args, int n) {
	AvInterval iv;
	int at = 0;
	memset(&iv, 0, sizeof iv);
	if (n >= 2 && args[0].t == AV_OBJ && args[0].o->kind == AVK_FUNC) {
		iv.fn = args[0].o;
		at = 1;
	} else if (n >= 3 && args[0].t == AV_OBJ) {
		iv.obj = args[0].o;
		iv.method = av_tostr(p, args[1]);
		at = 2;
	} else return 0;
	iv.ms = av_toint(p, args[at]);
	if (iv.ms < 1) iv.ms = 1;
	iv.due = p->now + iv.ms;
	for (int i = at + 1; i < n && iv.nargs < 8; i++) iv.args[iv.nargs++] = av_copy(args[i]);
	iv.id = ++p->nextInterval;
	p->intervals = (AvInterval *)realloc(p->intervals, (size_t)(p->nintervals + 1) * sizeof(AvInterval));
	p->intervals[p->nintervals++] = iv;
	return iv.id;
}

static void av_clear_interval(FlPlayer *p, int id) {
	for (int i = 0; i < p->nintervals; i++)
		if (p->intervals[i].id == id) {
			free(p->intervals[i].method);
			for (int k = 0; k < p->intervals[i].nargs; k++) av_drop(&p->intervals[i].args[k]);
			memmove(p->intervals + i, p->intervals + i + 1, (size_t)(p->nintervals - i - 1) * sizeof(AvInterval));
			p->nintervals--;
			return;
		}
}

/* the intervals that are due run */
static void av_sound_events(FlPlayer *p) {
	for (int i = 0; i < SND_MAX_VOICES; i++) {
		AvObj *o = av_sounding[i];
		if (!o || (o->sound && snd_playing(o->sound))) continue;
		av_sounding[i] = NULL;
		if (!o->sound) continue;
		o->sound = 0;
		AvVal r = av_call_method(p, av_obj(o), "onSoundComplete", NULL, 0, 0);
		av_drop(&r);
	}
}

static void av_run_intervals(FlPlayer *p) {
	for (int i = 0; i < p->nintervals; i++) {
		AvInterval *iv = &p->intervals[i];
		int id = iv->id, guard = 0;
		while (iv->due <= p->now && guard++ < 4) {
			AvVal r;
			iv->due += iv->ms;
			if (iv->fn) r = av_call(p, av_obj(iv->fn), av_undef(), iv->args, iv->nargs, 0);
			else r = av_call_method(p, av_obj(iv->obj), iv->method, iv->args, iv->nargs, 0);
			av_drop(&r);
			/* the call may have cleared it */
			if (i >= p->nintervals || p->intervals[i].id != id) break;
			iv = &p->intervals[i];
		}
		if (i < p->nintervals && p->intervals[i].id == id && iv->due <= p->now) iv->due = p->now + iv->ms;
	}
}

/* global functions a script calls by name */
static int av_global_function(FlPlayer *p, AvScope *sc, const char *name, AvVal *args, int n, AvVal *ret) {
	*ret = av_undef();
	if (!_stricmp(name, "Number")) *ret = av_num(n ? av_tonum(p, args[0]) : 0);
	else if (!_stricmp(name, "String")) {
		char *s = n ? av_tostr(p, args[0]) : gui_strdup("");
		*ret = av_str(s);
		free(s);
	} else if (!_stricmp(name, "Boolean")) *ret = av_bool(n && av_tobool(p, args[0]));
	else if (!_stricmp(name, "ASSetPropFlags")) *ret = av_undef();
	else if (!_stricmp(name, "parseInt")) {
		char *s = n ? av_tostr(p, args[0]) : gui_strdup("");
		char *end;
		long v = strtol(s, &end, n > 1 ? av_toint(p, args[1]) : 0);
		*ret = end == s ? av_num(NAN) : av_num(v);
		free(s);
	} else if (!_stricmp(name, "parseFloat")) {
		char *s = n ? av_tostr(p, args[0]) : gui_strdup("");
		char *end;
		double v = strtod(s, &end);
		*ret = end == s ? av_num(NAN) : av_num(v);
		free(s);
	} else if (!_stricmp(name, "isNaN")) *ret = av_bool(n ? av_tonum(p, args[0]) != av_tonum(p, args[0]) : 1);
	else if (!_stricmp(name, "isFinite")) {
		double d = n ? av_tonum(p, args[0]) : NAN;
		*ret = av_bool(d == d && d != HUGE_VAL && d != -HUGE_VAL);
	} else if (!_stricmp(name, "getTimer")) *ret = av_num((double)p->now + (av_epoch > 0 ? (double)(av_ops / 20000) : 0));
	else if (!_stricmp(name, "setInterval")) *ret = av_num(av_set_interval(p, args, n));
	else if (!_stricmp(name, "clearInterval")) {
		if (n) av_clear_interval(p, av_toint(p, args[0]));
	} else if (!_stricmp(name, "escape") || !_stricmp(name, "unescape")) {
		char *s = n ? av_tostr(p, args[0]) : gui_strdup(""), *o = (char *)malloc(strlen(s) * 3 + 1), *q = o;
		if (name[0] == 'e' || name[0] == 'E') {
			for (const unsigned char *c = (const unsigned char *)s; *c; c++)
				if (isalnum(*c) || strchr("@*_+-./", *c)) *q++ = (char)*c;
				else q += sprintf(q, "%%%02X", *c);
		} else
			for (const char *c = s; *c; c++)
				if (*c == '%' && c[1] && c[2]) {
					char hex[3] = {c[1], c[2], 0};
					*q++ = (char)strtol(hex, NULL, 16);
					c += 2;
				} else *q++ = *c;
		*q = 0;
		*ret = av_str(o);
		free(s), free(o);
	} else if (!_stricmp(name, "trace") || !_stricmp(name, "fscommand") || !_stricmp(name, "updateAfterEvent")) {
	} else if (sc->target && av_clip_method(p, sc->target, name, args, n, ret)) {
		/* getBytesLoaded() and the like: methods of the timeline */
	} else return 0;
	return 1;
}

/* The interpreter. */

typedef struct {
	AvVal *v;
	int n, cap;
} AvStack;

static void st_push(AvStack *s, AvVal v) {
	if (s->n == s->cap) {
		s->cap = s->cap ? s->cap * 2 : 64;
		s->v = (AvVal *)realloc(s->v, (size_t)s->cap * sizeof(AvVal));
	}
	s->v[s->n++] = v;
}

static AvVal st_pop(AvStack *s) { return s->n ? s->v[--s->n] : av_undef(); }

static int av_equals(FlPlayer *p, AvVal a, AvVal b) {
	if ((a.t == AV_UNDEF || a.t == AV_NULL) && (b.t == AV_UNDEF || b.t == AV_NULL)) return 1;
	if (a.t == AV_UNDEF || a.t == AV_NULL || b.t == AV_UNDEF || b.t == AV_NULL) return 0;
	if (a.t == AV_STR && b.t == AV_STR) return !strcmp(a.s, b.s);
	if (a.t == AV_OBJ && b.t == AV_OBJ) return a.o == b.o || (a.o->kind == AVK_CLIP && b.o->kind == AVK_CLIP && a.o->clip == b.o->clip);
	if (a.t == AV_OBJ || b.t == AV_OBJ) {
		char *x = av_tostr(p, a), *y = av_tostr(p, b);
		int r = !strcmp(x, y);
		free(x), free(y);
		return r;
	}
	return av_tonum(p, a) == av_tonum(p, b);
}

static void av_push_less(FlPlayer *p, AvStack *s, AvVal a, AvVal b) {
	if (a.t == AV_STR && b.t == AV_STR) st_push(s, av_bool(strcmp(a.s, b.s) < 0));
	else {
		double x = av_tonum(p, a), y = av_tonum(p, b);
		if (x != x || y != y) st_push(s, av_undef());
		else st_push(s, av_bool(x < y));
	}
}

static int rd16(const unsigned char *d) { return d[0] | d[1] << 8; }

/* One run of a function or script: its stack, registers, constant pool and scope.
   Blocks (try, with) run on the same frame, so av_run takes a range of code. */
typedef struct {
	FlPlayer *p;
	AvStack st;
	AvScope sc;
	const char *pool[1024];
	int lead;
	int npool, steps, done;
	AvVal regs[256], ret;
} AvFrame;

static void av_run(AvFrame *F, const unsigned char *code, int len, int depth);

#define st (F->st)
#define sc (F->sc)
#define pool (F->pool)
#define npool (F->npool)
#define regs (F->regs)
#define ret (F->ret)

static AvVal av_enum_names(FlPlayer *p, AvVal obj, AvStack *out);
static void av_run_code_block(FlPlayer *p, FlClip *t, const FlCode *c);

#define AV_END 0x7FFFFFFF
static int av_one(AvFrame *F, const unsigned char *code, int len, int ip, int depth) {
	FlPlayer *p = F->p;
	{
		int op = code[ip++], dl = 0;
		const unsigned char *d = code + ip;
		AvVal a, b;
		if ((av_trace_on && getenv("FLASH_TRACE_ALL")) || av_diag > 3 && (av_diag < 6 || (av_trace_on && (av_diag == 7 || op == 0x4E || op == 0x4F || op == 0x52 || op == 0x34 || op == 0x43)))) {
			fprintf(stderr, "op %02X ip=%d len=%d depth=%d sp=%d", op, ip - 1, len, depth, st.n);
			if (st.n) {
				AvVal tv = st.v[st.n - 1];
				if (tv.t == AV_NUM) fprintf(stderr, " top=%g", tv.n);
				else if (tv.t == AV_STR) av_esc(" top=", tv.s), ip += 0;
				else if (tv.t == AV_BOOL) fprintf(stderr, " top=%s", tv.n ? "true" : "false");
				else fprintf(stderr, " top=t%d", tv.t);
			}
			if (!(st.n && st.v[st.n - 1].t == AV_STR)) fputc('\n', stderr);
		}
		if (!op) return AV_END;
		if (op & 0x80) {
			if (ip + 2 > len) return AV_END;
			dl = rd16(code + ip);
			d = code + ip + 2;
			ip += 2 + dl;
			if (ip > len) return AV_END;
		}
		switch (op) {
		/* the timeline */
		case 0x04: /* NextFrame */
		case 0x05: { /* PrevFrame */
			AvVal r;
			if (sc.target) av_clip_method(p, sc.target, op == 4 ? "nextFrame" : "prevFrame", NULL, 0, &r);
			break;
		}
		case 0x06:
			if (sc.target) clip_timeline(sc.target)->playing = 1;
			break;
		case 0x07:
			if (av_diag > 1 && sc.target) { char *sp = av_clip_path(clip_timeline(sc.target)); fprintf(stderr, "avm1: stop %s at frame %d\n", sp, clip_timeline(sc.target)->cur); free(sp); }
			if (sc.target) clip_timeline(sc.target)->playing = 0;
			break;
		case 0x08: /* ToggleQuality */
		case 0x09: /* StopSounds */
			break;
		case 0x81: /* GotoFrame */
			if (sc.target && dl >= 2) {
				FlClip *t = clip_timeline(sc.target);
				int f = rd16(d);
				if (av_diag > 1) fprintf(stderr, "avm1: GotoFrame %d (clip frame %d)\n", f, t->cur);
				if (t->movie && f < t->movie->nframes) clip_goto(t, f);
				t->playing = 0;
			}
			break;
		case 0x8C: /* GoToLabel */
			if (sc.target) {
				AvVal l = av_str((const char *)d);
				av_goto(p, sc.target, l, 0);
				av_drop(&l);
			}
			break;
		case 0x9F: /* GotoFrame2 */
			a = st_pop(&st);
			if (sc.target) {
				if (a.t != AV_STR && (d[0] & 2) && dl >= 3) {
					double f = av_tonum(p, a) + rd16(d + 1);
					av_drop(&a);
					a = av_num(f);
				}
				av_goto(p, sc.target, a, d[0] & 1);
			}
			av_drop(&a);
			break;
		case 0x8B: /* SetTarget */
			sc.target = *d ? av_slash_clip(&sc, (const char *)d) : sc.orig;
			if (!sc.target && *d) {
				AvVal v = av_get_var(&sc, (const char *)d);
				if (v.t == AV_OBJ && v.o->kind == AVK_CLIP) sc.target = v.o->clip;
				av_drop(&v);
			}
			break;
		case 0x20: /* SetTarget2 */
			a = st_pop(&st);
			if (a.t == AV_OBJ && a.o->kind == AVK_CLIP) sc.target = a.o->clip;
			else if (a.t == AV_STR && *a.s) {
				AvVal v = av_get_var(&sc, a.s);
				sc.target = v.t == AV_OBJ && v.o->kind == AVK_CLIP ? v.o->clip : av_slash_clip(&sc, a.s);
				av_drop(&v);
			} else sc.target = sc.orig;
			av_drop(&a);
			break;
		case 0x83: /* GetURL: a page or a level; loads into a level are taken as loadMovie */
			break;
		case 0x9A: { /* GetURL2 */
			AvVal t = st_pop(&st), u = st_pop(&st);
			if ((d[0] & 0x40) && t.t != AV_UNDEF) {
				AvVal tv = t.t == AV_STR ? av_get_var(&sc, t.s) : av_copy(t);
				char *url = av_tostr(p, u);
				if (tv.t == AV_OBJ && tv.o->kind == AVK_CLIP) av_load_movie(p, tv.o->clip, url);
				free(url);
				av_drop(&tv);
			}
			av_drop(&t), av_drop(&u);
			break;
		}
		/* the stack */
		case 0x96: { /* Push */
			int i = 0;
			while (i < dl) {
				int type = d[i++];
				switch (type) {
				case 0: {
					int e = i;
					while (e < dl && d[e]) e++;
					st_push(&st, av_str((const char *)d + i));
					i = e + 1;
					break;
				}
				case 1: {
					float f;
					unsigned w = (unsigned)d[i] | (unsigned)d[i + 1] << 8 | (unsigned)d[i + 2] << 16 | (unsigned)d[i + 3] << 24;
					memcpy(&f, &w, 4);
					st_push(&st, av_num(f));
					i += 4;
					break;
				}
				case 2: {
					AvVal v = av_undef();
					v.t = AV_NULL;
					st_push(&st, v);
					break;
				}
				case 3:
					st_push(&st, av_undef());
					break;
				case 4:
					st_push(&st, av_copy(regs[d[i]]));
					i++;
					break;
				case 5:
					st_push(&st, av_bool(d[i]));
					i++;
					break;
				case 6: {
					unsigned long long bits = 0;
					double v;
					for (int k = 0; k < 4; k++) bits |= (unsigned long long)d[i + k] << (32 + 8 * k);
					for (int k = 0; k < 4; k++) bits |= (unsigned long long)d[i + 4 + k] << (8 * k);
					memcpy(&v, &bits, 8);
					st_push(&st, av_num(v));
					i += 8;
					break;
				}
				case 7: {
					int w = (int)((unsigned)d[i] | (unsigned)d[i + 1] << 8 | (unsigned)d[i + 2] << 16 | (unsigned)d[i + 3] << 24);
					st_push(&st, av_num(w));
					i += 4;
					break;
				}
				case 8:
					st_push(&st, av_str(d[i] < npool ? pool[d[i]] : ""));
					i++;
					break;
				case 9: {
					int k = rd16(d + i);
					st_push(&st, av_str(k < npool ? pool[k] : ""));
					i += 2;
					break;
				}
				default:
					i = dl;
					break;
				}
			}
			break;
		}
		case 0x17:
			a = st_pop(&st);
			av_drop(&a);
			break;
		case 0x4C: /* PushDuplicate */
			a = st.n ? st.v[st.n - 1] : av_undef();
			st_push(&st, av_copy(a));
			break;
		case 0x4D: /* StackSwap */
			if (st.n >= 2) {
				AvVal t = st.v[st.n - 1];
				st.v[st.n - 1] = st.v[st.n - 2];
				st.v[st.n - 2] = t;
			}
			break;
		case 0x88: { /* ConstantPool */
			int count = rd16(d), i = 2;
			npool = 0;
			while (npool < count && npool < 1024 && i < dl) {
				pool[npool++] = (const char *)d + i;
				while (i < dl && d[i]) i++;
				i++;
			}
			break;
		}
		case 0x87: /* StoreRegister */
			av_drop(&regs[d[0]]);
			regs[d[0]] = st.n ? av_copy(st.v[st.n - 1]) : av_undef();
			break;
		/* arithmetic */
		case 0x0A:
		case 0x0B:
		case 0x0C:
		case 0x0D:
		case 0x3F: { /* Add Subtract Multiply Divide Modulo */
			double y, x;
			b = st_pop(&st), a = st_pop(&st);
			y = av_tonum(p, b), x = av_tonum(p, a);
			av_drop(&a), av_drop(&b);
			st_push(&st, av_num(op == 0x0A ? x + y : op == 0x0B ? x - y : op == 0x0C ? x * y : op == 0x0D ? (y == 0 && av_version(p) < 5 ? NAN : x / y) : fmod(x, y)));
			break;
		}
		case 0x47: /* Add2 */
			b = st_pop(&st), a = st_pop(&st);
			if (a.t == AV_STR || b.t == AV_STR) {
				char *x = av_tostr(p, a), *y = av_tostr(p, b), *z = (char *)malloc(strlen(x) + strlen(y) + 1);
				strcpy(z, x);
				strcat(z, y);
				st_push(&st, av_str(z));
				free(x), free(y), free(z);
			} else st_push(&st, av_num(av_tonum(p, a) + av_tonum(p, b)));
			av_drop(&a), av_drop(&b);
			break;
		case 0x50:
		case 0x51: /* Increment Decrement */
			a = st_pop(&st);
			st_push(&st, av_num(av_tonum(p, a) + (op == 0x50 ? 1 : -1)));
			av_drop(&a);
			break;
		case 0x18: /* ToInteger */
			a = st_pop(&st);
			{
				double x = av_tonum(p, a);
				st_push(&st, av_num(x != x ? 0 : x < 0 ? ceil(x) : floor(x)));
			}
			av_drop(&a);
			break;
		case 0x4A: /* ToNumber */
			a = st_pop(&st);
			st_push(&st, av_num(av_tonum(p, a)));
			av_drop(&a);
			break;
		case 0x4B: { /* ToString */
			char *s;
			a = st_pop(&st);
			s = av_tostr(p, a);
			st_push(&st, av_str(s));
			free(s);
			av_drop(&a);
			break;
		}
		case 0x30: /* RandomNumber */
			a = st_pop(&st);
			{
				int m = av_toint(p, a);
				st_push(&st, av_num(m > 0 ? rand() % m : 0));
			}
			av_drop(&a);
			break;
		case 0x34: /* GetTime */
			st_push(&st, av_num((double)p->now + (av_epoch > 0 ? (double)(av_ops / 20000) : 0)));
			break;
		case 0x60:
		case 0x61:
		case 0x62:
		case 0x63:
		case 0x64:
		case 0x65: { /* bit operations */
			int y, x;
			b = st_pop(&st), a = st_pop(&st);
			y = av_toint(p, b), x = av_toint(p, a);
			av_drop(&a), av_drop(&b);
			st_push(&st, av_num(op == 0x60 ? x & y : op == 0x61 ? x | y : op == 0x62 ? x ^ y : op == 0x63 ? (double)(x << (y & 31)) : op == 0x64 ? (double)(x >> (y & 31)) : (double)((unsigned)x >> (y & 31))));
			break;
		}
		/* comparison and logic */
		case 0x0E: /* Equals */
			b = st_pop(&st), a = st_pop(&st);
			st_push(&st, av_bool(av_tonum(p, a) == av_tonum(p, b)));
			av_drop(&a), av_drop(&b);
			break;
		case 0x0F: /* Less */
			b = st_pop(&st), a = st_pop(&st);
			st_push(&st, av_bool(av_tonum(p, a) < av_tonum(p, b)));
			av_drop(&a), av_drop(&b);
			break;
		case 0x48: /* Less2 */
			b = st_pop(&st), a = st_pop(&st);
			av_push_less(p, &st, a, b);
			av_drop(&a), av_drop(&b);
			break;
		case 0x67: /* Greater */
			b = st_pop(&st), a = st_pop(&st);
			av_push_less(p, &st, b, a);
			av_drop(&a), av_drop(&b);
			break;
		case 0x49: /* Equals2 */
			b = st_pop(&st), a = st_pop(&st);
			st_push(&st, av_bool(av_equals(p, a, b)));
			av_drop(&a), av_drop(&b);
			break;
		case 0x66: /* StrictEquals */
			b = st_pop(&st), a = st_pop(&st);
			st_push(&st, av_bool(a.t == b.t && av_equals(p, a, b)));
			av_drop(&a), av_drop(&b);
			break;
		case 0x10:
		case 0x11: /* And Or */
			b = st_pop(&st), a = st_pop(&st);
			st_push(&st, av_bool(op == 0x10 ? av_tobool(p, a) && av_tobool(p, b) : av_tobool(p, a) || av_tobool(p, b)));
			av_drop(&a), av_drop(&b);
			break;
		case 0x12: /* Not */
			a = st_pop(&st);
			st_push(&st, av_bool(!av_tobool(p, a)));
			av_drop(&a);
			break;
		/* strings */
		case 0x13:
		case 0x29:
		case 0x68: { /* StringEquals StringLess StringGreater */
			char *x, *y;
			int c;
			b = st_pop(&st), a = st_pop(&st);
			x = av_tostr(p, a), y = av_tostr(p, b);
			c = strcmp(x, y);
			st_push(&st, av_bool(op == 0x13 ? c == 0 : op == 0x29 ? c < 0 : c > 0));
			free(x), free(y);
			av_drop(&a), av_drop(&b);
			break;
		}
		case 0x21: { /* StringAdd */
			char *x, *y, *z;
			b = st_pop(&st), a = st_pop(&st);
			x = av_tostr(p, a), y = av_tostr(p, b);
			z = (char *)malloc(strlen(x) + strlen(y) + 1);
			strcpy(z, x);
			strcat(z, y);
			st_push(&st, av_str(z));
			free(x), free(y), free(z);
			av_drop(&a), av_drop(&b);
			break;
		}
		case 0x14:
		case 0x31: { /* StringLength */
			char *x;
			a = st_pop(&st);
			x = av_tostr(p, a);
			st_push(&st, av_num((double)strlen(x)));
			free(x);
			av_drop(&a);
			break;
		}
		case 0x15:
		case 0x35: { /* StringExtract: string, index (1-based), count */
			AvVal cnt = st_pop(&st), idx = st_pop(&st), s = st_pop(&st);
			char *x = av_tostr(p, s), *z;
			int l = (int)strlen(x), i = av_toint(p, idx) - 1, n = av_toint(p, cnt);
			if (i < 0) i = 0;
			if (i > l) i = l;
			if (n < 0 || i + n > l) n = l - i;
			z = (char *)malloc((size_t)n + 1);
			memcpy(z, x + i, (size_t)n);
			z[n] = 0;
			st_push(&st, av_str(z));
			free(x), free(z);
			av_drop(&cnt), av_drop(&idx), av_drop(&s);
			break;
		}
		case 0x32:
		case 0x36: { /* CharToAscii */
			char *x;
			a = st_pop(&st);
			x = av_tostr(p, a);
			st_push(&st, av_num((unsigned char)x[0]));
			free(x);
			av_drop(&a);
			break;
		}
		case 0x33:
		case 0x37: { /* AsciiToChar */
			char z[2];
			a = st_pop(&st);
			z[0] = (char)av_toint(p, a);
			z[1] = 0;
			st_push(&st, av_str(z));
			av_drop(&a);
			break;
		}
		case 0x44: { /* TypeOf */
			const char *tn = "undefined";
			a = st_pop(&st);
			if (a.t == AV_NULL) tn = "null";
			else if (a.t == AV_BOOL) tn = "boolean";
			else if (a.t == AV_NUM) tn = "number";
			else if (a.t == AV_STR) tn = "string";
			else if (a.t == AV_OBJ) tn = a.o->kind == AVK_CLIP ? "movieclip" : a.o->kind == AVK_FUNC ? "function" : "object";
			st_push(&st, av_str(tn));
			av_drop(&a);
			break;
		}
		case 0x45: { /* TargetPath */
			a = st_pop(&st);
			if (a.t == AV_OBJ && a.o->kind == AVK_CLIP && a.o->clip) {
				char *s = av_clip_path(a.o->clip);
				st_push(&st, av_str(s));
				free(s);
			} else st_push(&st, av_undef());
			av_drop(&a);
			break;
		}
		/* variables and members */
		case 0x1C: { /* GetVariable */
			char *name;
			a = st_pop(&st);
			name = av_tostr(p, a);
			{ AvVal gv = av_get_var(&sc, name); if (av_diag > 2 && gv.t == AV_UNDEF) av_esc("avm1: undefined variable ", name); st_push(&st, gv); }
			free(name);
			av_drop(&a);
			break;
		}
		case 0x1D: { /* SetVariable */
			char *name;
			b = st_pop(&st), a = st_pop(&st);
			name = av_tostr(p, a);
			av_set_var(&sc, name, b);
			free(name);
			av_drop(&a), av_drop(&b);
			break;
		}
		case 0x3C:
		case 0x41: { /* DefineLocal DefineLocal2 */
			char *name;
			b = op == 0x3C ? st_pop(&st) : av_undef();
			a = st_pop(&st);
			name = av_tostr(p, a);
			if (sc.locals) av_set_prop(sc.locals, name, b);
			else av_set_var(&sc, name, b);
			free(name);
			av_drop(&a), av_drop(&b);
			break;
		}
		case 0x3A:
		case 0x3B: { /* Delete Delete2 */
			char *name;
			AvVal o = av_undef();
			a = st_pop(&st);
			if (op == 0x3A) o = st_pop(&st);
			name = av_tostr(p, a);
			if (op == 0x3A && o.t == AV_OBJ) av_del_prop(o.o, name);
			else if (op == 0x3B) {
				if (sc.locals && av_find(sc.locals, name)) av_del_prop(sc.locals, name);
				else if (sc.target && av_clip_obj(sc.target)) av_del_prop(av_clip_obj(sc.target), name);
			}
			st_push(&st, av_bool(1));
			free(name);
			av_drop(&a), av_drop(&o);
			break;
		}
		case 0x22: { /* GetProperty: target, index */
			AvVal idx = st_pop(&st), t = st_pop(&st);
			FlClip *c = sc.target;
			if (t.t == AV_OBJ && t.o->kind == AVK_CLIP) c = t.o->clip;
			else if (t.t == AV_STR && *t.s) {
				AvVal v = av_get_var(&sc, t.s);
				c = v.t == AV_OBJ && v.o->kind == AVK_CLIP ? v.o->clip : av_slash_clip(&sc, t.s);
				av_drop(&v);
			}
			st_push(&st, c ? av_get_clip_prop(p, c, av_toint(p, idx)) : av_undef());
			av_drop(&idx), av_drop(&t);
			break;
		}
		case 0x23: { /* SetProperty: target, index, value */
			AvVal v = st_pop(&st), idx = st_pop(&st), t = st_pop(&st);
			FlClip *c = sc.target;
			if (t.t == AV_OBJ && t.o->kind == AVK_CLIP) c = t.o->clip;
			else if (t.t == AV_STR && *t.s) {
				AvVal w = av_get_var(&sc, t.s);
				c = w.t == AV_OBJ && w.o->kind == AVK_CLIP ? w.o->clip : av_slash_clip(&sc, t.s);
				av_drop(&w);
			}
			if (c) av_set_clip_prop(p, c, av_toint(p, idx), v);
			av_drop(&v), av_drop(&idx), av_drop(&t);
			break;
		}
		case 0x4E: { /* GetMember */
			char *name;
			b = st_pop(&st), a = st_pop(&st);
			name = av_tostr(p, b);
			{ AvVal gm = av_get_member(p, a, name); if (av_trace_on && gm.t == AV_UNDEF) { AvVal cid = a.t == AV_OBJ ? av_get_member(p, a, "_CLASSID_") : av_undef(); fprintf(stderr, "UNDEF %s on t=%d kind=%d cls=%s\n", name, a.t, a.t == AV_OBJ ? a.o->kind : -1, cid.t == AV_STR ? cid.s : "?"); } st_push(&st, gm); }
			free(name);
			av_drop(&a), av_drop(&b);
			break;
		}
		case 0x4F: { /* SetMember: object, name, value */
			AvVal v = st_pop(&st);
			char *name;
			b = st_pop(&st), a = st_pop(&st);
			name = av_tostr(p, b);
			av_set_member(p, a, name, v);
			free(name);
			av_drop(&a), av_drop(&b), av_drop(&v);
			break;
		}
		case 0x43: { /* InitObject: count, then (value, name) pairs */
			AvVal cnt = st_pop(&st);
			int n = av_toint(p, cnt);
			AvObj *o = av_new(p, AVK_OBJECT);
			for (int i = 0; i < n; i++) {
				AvVal v = st_pop(&st), k = st_pop(&st);
				char *name = av_tostr(p, k);
				av_set_prop(o, name, v);
				free(name);
				av_drop(&v), av_drop(&k);
			}
			st_push(&st, av_obj(o));
			av_drop(&cnt);
			break;
		}
		case 0x42: { /* InitArray */
			AvVal cnt = st_pop(&st);
			int n = av_toint(p, cnt);
			AvObj *o = av_array(p);
			for (int i = 0; i < n; i++) {
				AvVal v = st_pop(&st);
				av_arr_set(p, o, i, v);
				av_drop(&v);
			}
			st_push(&st, av_obj(o));
			av_drop(&cnt);
			break;
		}
		/* calls */
		case 0x3D: { /* CallFunction: name, count, arguments */
			AvVal nm = st_pop(&st), cnt = st_pop(&st), args2[32], r, fn;
			int n = av_toint(p, cnt);
			char *name = av_tostr(p, nm);
			if (n < 0) n = 0;
			for (int i = 0; i < n; i++) {
				AvVal v = st_pop(&st);
				if (i < 32) args2[i] = v;
				else av_drop(&v);
			}
			if (n > 32) n = 32;
			fn = av_get_var(&sc, name);
			if (av_diag > 1) fprintf(stderr, "avm1: call %s(%d)\n", name, n);
			if (fn.t == AV_OBJ && (fn.o->kind == AVK_FUNC || fn.o->kind == AVK_SUPER)) r = av_call(p, fn, sc.target ? av_obj(av_clip_obj(sc.target)) : av_undef(), args2, n, depth);
			else if (!av_global_function(p, &sc, name, args2, n, &r)) r = av_undef(), av_diag && fprintf(stderr, "avm1: unresolved function %s\n", name);
			st_push(&st, r);
			for (int i = 0; i < n; i++) av_drop(&args2[i]);
			free(name);
			av_drop(&fn), av_drop(&nm), av_drop(&cnt);
			break;
		}
		case 0x52: { /* CallMethod: name, object, count, arguments */
			AvVal nm = st_pop(&st), obj = st_pop(&st), cnt = st_pop(&st), args2[32], r;
			int n = av_toint(p, cnt);
			if (n < 0) n = 0;
			for (int i = 0; i < n; i++) {
				AvVal v = st_pop(&st);
				if (i < 32) args2[i] = v;
				else av_drop(&v);
			}
			if (n > 32) n = 32;
			if (nm.t == AV_UNDEF || (nm.t == AV_STR && !*nm.s)) r = av_call(p, obj, av_undef(), args2, n, depth);
			else {
				char *name = av_tostr(p, nm);
				if (av_diag > 1) fprintf(stderr, "avm1: method %s(%d)\n", name, n);
				r = av_call_method(p, obj, name, args2, n, depth);
				free(name);
			}
			st_push(&st, r);
			for (int i = 0; i < n; i++) av_drop(&args2[i]);
			av_drop(&nm), av_drop(&obj), av_drop(&cnt);
			break;
		}
		case 0x40:
		case 0x53: { /* NewObject: name, count, arguments; NewMethod: name, object, count, arguments */
			AvVal nm = st_pop(&st), holder = op == 0x53 ? st_pop(&st) : av_undef(), cnt = st_pop(&st), args2[32], ctor;
			int n = av_toint(p, cnt);
			char *name = av_tostr(p, nm);
			if (n < 0) n = 0;
			for (int i = 0; i < n; i++) {
				AvVal v = st_pop(&st);
				if (i < 32) args2[i] = v;
				else av_drop(&v);
			}
			if (n > 32) n = 32;
			if (op == 0x53) ctor = nm.t == AV_UNDEF || !*name ? av_copy(holder) : av_get_member(p, holder, name);
			else ctor = av_get_var(&sc, name);
			if (av_diag > 1) av_esc("avm1: new ", name);
			if (ctor.t != AV_OBJ && av_diag) fprintf(stderr, "avm1: new %s: constructor is not an object\n", name);
			st_push(&st, av_construct(p, ctor, name, args2, n, depth));
			for (int i = 0; i < n; i++) av_drop(&args2[i]);
			free(name);
			av_drop(&ctor), av_drop(&holder), av_drop(&nm), av_drop(&cnt);
			break;
		}
		case 0x9B:
		case 0x8E: { /* DefineFunction: name, parameters, body; DefineFunction2 adds registers and flags */
			const char *fname = (const char *)d;
			int i = (int)strlen(fname) + 1, np = rd16(d + i), body, two = op == 0x8E;
			AvObj *f = av_new(p, AVK_FUNC);
			i += 2;
			if (two) {
				f->fn2 = 1;
				f->fnRegs = d[i++];
				f->fnFlags = rd16(d + i);
				i += 2;
			}
			f->params = (char **)calloc((size_t)(np ? np : 1), sizeof(char *));
			f->paramRegs = (unsigned char *)calloc((size_t)(np ? np : 1), 1);
			for (int k = 0; k < np && i < dl; k++) {
				if (two) f->paramRegs[f->nparams] = d[i++];
				f->params[f->nparams++] = gui_strdup((const char *)d + i);
				i += (int)strlen((const char *)d + i) + 1;
			}
			body = rd16(d + i);
			f->fn.code = (unsigned char *)(code + ip);
			f->fn.len = body;
			f->fnTarget = sc.target;
			if (npool) f->fnPool = (const char **)memcpy(malloc((size_t)npool * sizeof(char *)), pool, (size_t)npool * sizeof(char *)), f->fnNPool = npool;
			ip += body;
			if (*fname) av_set_var(&sc, fname, av_obj(f));
			else st_push(&st, av_obj(f));
			break;
		}
		case 0x3E: /* Return */
			ret = st_pop(&st);
			F->done = 1;
			break;
		case 0x2A: /* Throw */
			a = st_pop(&st);
			av_drop(&p->thrown);
			p->thrown = a;
			p->throwing = 1;
			break;
		case 0x8F: { /* Try: the try block, then the catch block and the finally block that follow it */
			int flags = d[0], trySize = rd16(d + 1), catchSize = rd16(d + 3), finSize = rd16(d + 5), at = 7;
			const char *catchName = NULL;
			int catchReg = -1, base = ip;
			if (flags & 4) catchReg = d[at++];
			else {
				catchName = (const char *)d + at;
				at += (int)strlen(catchName) + 1;
			}
			if (base + trySize + catchSize + finSize > len) break;
			av_run(F, code + base, trySize, depth);
			if (p->throwing && (flags & 1)) {
				/* the thrown value goes to the catch variable and the catch block runs */
				AvVal v = p->thrown;
				p->thrown = av_undef();
				p->throwing = 0;
				if (catchReg >= 0) {
					av_drop(&regs[catchReg]);
					regs[catchReg] = v;
				} else {
					if (sc.locals) av_set_prop(sc.locals, catchName, v);
					else av_set_var(&sc, catchName, v);
					av_drop(&v);
				}
				av_run(F, code + base + trySize, catchSize, depth);
			}
			if (flags & 2) {
				/* finally runs whatever happened; a throw or return in flight resumes after it */
				int wasThrowing = p->throwing, wasDone = F->done;
				AvVal saved = p->thrown;
				p->thrown = av_undef();
				p->throwing = 0;
				F->done = 0;
				av_run(F, code + base + trySize + catchSize, finSize, depth);
				if (!p->throwing) {
					p->throwing = wasThrowing;
					p->thrown = saved;
					F->done = wasDone;
				} else av_drop(&saved);
			}
			ip = base + trySize + catchSize + finSize;
			break;
		}
		case 0x94: { /* With: the body runs with the object's members in scope */
			int size = rd16(d), base = ip;
			AvObj *saved = sc.with;
			a = st_pop(&st);
			if (base + size > len) {
				av_drop(&a);
				break;
			}
			if (a.t == AV_OBJ) {
				AvObj *prev = sc.with;
				sc.with = a.o;
				sc.withOuter = prev;
				av_run(F, code + base, size, depth);
				sc.with = saved;
				sc.withOuter = NULL;
			}
			ip = base + size;
			av_drop(&a);
			break;
		}
		case 0x46:
		case 0x55: { /* Enumerate (a variable's name) and Enumerate2 (an object): the names, then a terminator */
			AvVal o;
			a = st_pop(&st);
			if (op == 0x46) {
				char *name = av_tostr(p, a);
				o = av_get_var(&sc, name);
				free(name);
			} else o = av_copy(a);
			st_push(&st, av_undef());
			if (o.t == AV_OBJ) av_enum_names(p, o, &st);
			av_drop(&o), av_drop(&a);
			break;
		}
		case 0x54: { /* InstanceOf: object, constructor */
			AvVal ctor = st_pop(&st), obj = st_pop(&st);
			int r = 0;
			if (obj.t == AV_OBJ && ctor.t == AV_OBJ) {
				if (ctor.o->kind == AVK_FUNC) {
					AvObj *want = av_fn_prototype(p, ctor.o);
					for (AvObj *q = obj.o->proto; q && !r; q = q->proto) r = q == want;
				} else if (ctor.o->kind == AVK_NATIVE) {
					const char *nn = ctor.o->native;
					r = !_stricmp(nn, "Object") || (!_stricmp(nn, "Array") && obj.o->kind == AVK_ARRAY) || (!_stricmp(nn, "Date") && obj.o->kind == AVK_DATE) ||
					    (!_stricmp(nn, "XML") && obj.o->kind == AVK_XML) || (!_stricmp(nn, "Sound") && obj.o->kind == AVK_SOUND) || (!_stricmp(nn, "Color") && obj.o->kind == AVK_COLOR) ||
					    (!_stricmp(nn, "LoadVars") && obj.o->kind == AVK_LOADVARS) || (!_stricmp(nn, "MovieClip") && obj.o->kind == AVK_CLIP);
				}
			}
			st_push(&st, av_bool(r));
			av_drop(&ctor), av_drop(&obj);
			break;
		}
		case 0x2B: { /* CastOp: the object if it is of the class, else null */
			AvVal obj = st_pop(&st), ctor = st_pop(&st);
			int r = 0;
			if (obj.t == AV_OBJ && ctor.t == AV_OBJ && ctor.o->kind == AVK_FUNC) {
				AvObj *want = av_fn_prototype(p, ctor.o);
				for (AvObj *q = obj.o->proto; q && !r; q = q->proto) r = q == want;
			}
			if (r) st_push(&st, obj);
			else {
				AvVal nul = av_undef();
				nul.t = AV_NULL;
				st_push(&st, nul);
				av_drop(&obj);
			}
			av_drop(&ctor);
			break;
		}
		case 0x2C: { /* ImplementsOp: the interfaces of a class are not checked */
			AvVal cls = st_pop(&st), cnt = st_pop(&st);
			for (int k = av_toint(p, cnt); k > 0; k--) {
				AvVal i = st_pop(&st);
				av_drop(&i);
			}
			av_drop(&cls), av_drop(&cnt);
			break;
		}
		case 0x69: { /* Extends: superclass, subclass; the subclass's prototype inherits from the superclass's */
			AvVal sup = st_pop(&st), sub = st_pop(&st);
			if (sup.t == AV_OBJ && sub.t == AV_OBJ && (sup.o->kind == AVK_FUNC || sup.o->kind == AVK_NATIVE) && sub.o->kind == AVK_FUNC) {
				AvObj *np = av_new(p, AVK_OBJECT);
				np->proto = sup.o->kind == AVK_FUNC ? av_fn_prototype(p, sup.o) : av_native_proto(p, sup.o);
				if (sup.o->kind == AVK_FUNC) {
					av_set_prop(np, "constructor", av_obj(sup.o));
					av_set_prop(np, "__constructor__", av_obj(sup.o));
				}
				av_set_prop(sub.o, "prototype", av_obj(np));
			}
			av_drop(&sup), av_drop(&sub);
			break;
		}
		case 0x24: { /* CloneSprite: source, name, depth */
			AvVal depthv = st_pop(&st), nm = st_pop(&st), src = st_pop(&st), srcv, r;
			AvVal args2[2];
			srcv = src.t == AV_STR ? av_get_var(&sc, src.s) : av_copy(src);
			args2[0] = nm;
			args2[1] = depthv;
			if (srcv.t == AV_OBJ && srcv.o->kind == AVK_CLIP && srcv.o->clip) av_clip_method(p, srcv.o->clip, "duplicateMovieClip", args2, 2, &r);
			av_drop(&r), av_drop(&srcv), av_drop(&src), av_drop(&nm), av_drop(&depthv);
			break;
		}
		case 0x25: { /* RemoveSprite: target */
			AvVal tv, r;
			a = st_pop(&st);
			tv = a.t == AV_STR ? av_get_var(&sc, a.s) : av_copy(a);
			if (tv.t == AV_OBJ && tv.o->kind == AVK_CLIP && tv.o->clip) av_clip_method(p, tv.o->clip, "removeMovieClip", NULL, 0, &r);
			av_drop(&tv), av_drop(&a);
			break;
		}
		case 0x9E: { /* Call: the scripts of a frame run now */
			FlClip *t = sc.target ? clip_timeline(sc.target) : NULL;
			int f = -1;
			a = st_pop(&st);
			if (t && t->movie) {
				if (a.t == AV_STR) {
					for (int i = 0; i < t->movie->nframes; i++)
						if (t->movie->frames[i].label && !_stricmp(t->movie->frames[i].label, a.s)) f = i;
					if (f < 0) f = atoi(a.s) - 1;
				} else f = av_toint(p, a) - 1;
				if (f >= 0 && f < t->movie->nframes)
					for (int i = 0; i < t->movie->frames[f].ntags; i++)
						if (t->movie->frames[f].tags[i].kind == 4 || t->movie->frames[f].tags[i].kind == 5) av_run_code_block(p, t, &t->movie->frames[f].tags[i].code);
			}
			av_drop(&a);
			break;
		}
		/* flow */
		case 0x99: /* Jump */
			ip += (short)rd16(d);
			if (av_diag > 3) fprintf(stderr, "jump -> %d bytes=%02x %02x %02x\n", ip, ip >= -F->lead && ip < len ? code[ip] : 0, ip >= -F->lead && ip + 1 < len ? code[ip + 1] : 0, ip >= -F->lead && ip + 2 < len ? code[ip + 2] : 0);
			break;
		case 0x9D: /* If */
			a = st_pop(&st);
			if (av_tobool(p, a)) ip += (short)rd16(d);
			av_drop(&a);
			break;
		case 0x26: /* Trace */
			a = st_pop(&st);
			{ char *ts = av_tostr(p, a); fprintf(stdout, "%s\n", ts); free(ts); }
			av_drop(&a);
			break;
		case 0x27: { /* StartDrag: target, lock, constrain (and its rectangle) */
			AvVal t = st_pop(&st), lock = st_pop(&st), con = st_pop(&st), dummy;
			if (av_tobool(p, con))
				for (int k = 0; k < 4; k++) {
					dummy = st_pop(&st);
					av_drop(&dummy);
				}
			{
				AvVal tv = t.t == AV_STR ? av_get_var(&sc, t.s) : av_copy(t), r;
				if (tv.t == AV_OBJ && tv.o->kind == AVK_CLIP && tv.o->clip) av_clip_method(p, tv.o->clip, "startDrag", &lock, 1, &r);
				av_drop(&tv);
			}
			av_drop(&t), av_drop(&lock), av_drop(&con);
			break;
		}
		case 0x28: /* EndDrag */
			p->drag = NULL;
			break;
		default:
			/* actions not taken up yet are passed over */
			av_diag && fprintf(stderr, "avm1: unhandled action 0x%02X\n", op);
			break;
		}
	}
	return ip;
}

typedef struct {
	unsigned long long h;
	int n;
	void (*fn)(AvFrame *, const unsigned char *, int, int);
} AvLiftEnt;
unsigned long long av_lift_hits, av_lift_miss;
static void av_run_at(AvFrame *F, const unsigned char *code, int len, int depth, int ip) {
	while (ip >= -F->lead && ip < len && (av_ops++, F->steps++ < 50000000) && !F->done && !F->p->throwing) ip = av_one(F, code, len, ip, depth);
}
#define AV_LIFTFN static __attribute__((optimize("O0"))) void
static __attribute__((noinline)) int lf_halt(AvFrame *F) { return !(av_ops++, F->steps++ < 50000000) || F->done || F->p->throwing; }
static __attribute__((noinline)) void lf_str(AvFrame *F, const char *s) { st_push(&st, av_str(s)); }
static __attribute__((noinline)) void lf_pool(AvFrame *F, int k) { st_push(&st, av_str(k < npool ? pool[k] : "")); }
static __attribute__((noinline)) void lf_num(AvFrame *F, double v) { st_push(&st, av_num(v)); }
static __attribute__((noinline)) void lf_reg(AvFrame *F, int k) { st_push(&st, av_copy(regs[k])); }
static __attribute__((noinline)) void lf_drop(AvFrame *F) { AvVal a = st_pop(&st); av_drop(&a); }
static __attribute__((noinline)) int lf_cond(AvFrame *F) { AvVal a = st_pop(&st); int c = av_tobool(F->p, a); av_drop(&a); return c; }
#define AV_STEP() if (lf_halt(F)) return
static void av_jump(AvFrame *F, const unsigned char *code, int len, int depth, int ip);
#define AV_AT(o) av_jump(F, code, len, depth, o)
static int av_lstep(AvFrame *F, const unsigned char *code, int len, int depth, int o, int n) {
	int r;
	if (!(av_ops++, F->steps++ < 50000000) || F->done || F->p->throwing) return 1;
	r = av_one(F, code, len, o, depth);
	if (r == n) return 0;
	av_run_at(F, code, len, depth, r);
	return 1;
}
static int av_lrun(AvFrame *F, const unsigned char *code, int len, int depth, int ip, int end) {
	while (ip < end) {
		if (!(av_ops++, F->steps++ < 50000000) || F->done || F->p->throwing) return 1;
		ip = av_one(F, code, len, ip, depth);
	}
	if (ip == end) return 0;
	av_run_at(F, code, len, depth, ip);
	return 1;
}
#define AV_R(o, n) if (av_lrun(F, code, len, depth, o, n)) return;
#ifdef FL_LIFTED_C
#include FL_LIFTED_C
#else
static const AvLiftEnt av_lift_tab[1];
static const int av_lift_n = 0;
#endif

/* the bytes of a script block: up to its end action, or the whole range */
static int av_block_end(const unsigned char *code, int len) {
	int ip = 0;
	while (ip < len) {
		int op = code[ip++];
		if (!op) return ip;
		if (op & 0x80) {
			if (ip + 2 > len) return len;
			ip += 2 + rd16(code + ip);
			if (ip > len) return len;
		}
	}
	return len < ip ? len : ip;
}

static void (*av_lift_find(const unsigned char *code, int len))(AvFrame *, const unsigned char *, int, int) {
	int end = av_block_end(code, len), lo = 0, hi = av_lift_n - 1;
	unsigned long long h = 0xcbf29ce484222325ULL;
	for (int i = 0; i < end; i++) h = (h ^ code[i]) * 0x100000001b3ULL;
	while (lo <= hi) {
		int mid = (lo + hi) / 2;
		const AvLiftEnt *e = &av_lift_tab[mid];
		if (e->h == h && e->n == end) return e->fn;
		if (e->h < h || (e->h == h && e->n < end)) lo = mid + 1;
		else hi = mid - 1;
	}
	return NULL;
}

static void av_jump(AvFrame *F, const unsigned char *code, int len, int depth, int ip) {
	void (*fn)(AvFrame *, const unsigned char *, int, int) = ip >= -F->lead && ip < len && av_lift_n ? av_lift_find(code + ip, len - ip) : NULL;
	if (fn) {
		int lead = F->lead;
		F->lead += ip, av_lift_hits++;
		fn(F, code + ip, len - ip, depth);
		F->lead = lead;
	} else av_run_at(F, code, len, depth, ip);
}

static void av_run(AvFrame *F, const unsigned char *code, int len, int depth) {
	av_cs = av_version(F->p) >= 7;
	void (*fn)(AvFrame *, const unsigned char *, int, int) = av_lift_n ? av_lift_find(code, len) : NULL;
	if (fn) av_lift_hits++, fn(F, code, len, depth);
	else av_lift_miss++, av_run_at(F, code, len, depth, 0);
}

#undef st
#undef sc
#undef pool
#undef npool
#undef regs
#undef ret

/* a script or function: target is the clip it runs on, locals a function's own variables, regs the
   registers it starts with (DefineFunction2) */
static AvVal av_exec(FlPlayer *p, FlClip *target, const unsigned char *code, int len, AvObj *locals, AvVal *regsIn, int nregs, int depth) {
	AvFrame *F = (AvFrame *)calloc(1, sizeof *F);
	AvVal r;
	F->p = p;
	F->sc.p = p;
	if (av_in_pool) memcpy(F->pool, av_in_pool, (size_t)av_in_npool * sizeof(char *)), F->npool = av_in_npool;
	av_in_pool = NULL, av_in_npool = 0;
	F->lead = av_in_lead, av_in_lead = 0;
	F->sc.target = F->sc.orig = target;
	F->sc.locals = locals;
	for (int i = 0; i < 256; i++) F->regs[i] = i < nregs && regsIn ? av_copy(regsIn[i]) : av_undef();
	av_run(F, code, len, depth);
	while (F->st.n) {
		AvVal left = st_pop(&F->st);
		av_drop(&left);
	}
	free(F->st.v);
	for (int i = 0; i < 256; i++) av_drop(&F->regs[i]);
	r = F->ret;
	free(F);
	return r;
}

/* a block of script on a clip, run to the end (Call, handlers) */
static void av_run_code_block(FlPlayer *p, FlClip *t, const FlCode *c) {
	AvVal r;
	av_in_lead = c->lead;
	r = av_exec(p, t, c->code, c->avail ? c->avail : c->len, NULL, NULL, 0, 1);
	av_drop(&r);
}

/* the names of an object's members, newest last so the script's loop sees the newest first */
static AvVal av_enum_names(FlPlayer *p, AvVal obj, AvStack *out) {
	AvObj *o = obj.o;
	int base = out->n;
	(void)p;
	for (AvObj *q = o; q; q = q->proto)
		for (int i = 0; i < q->np; i++) {
			const char *nm = q->p[i].name;
			int seen = 0;
			if (!strcmp(nm, "length") && q->kind == AVK_ARRAY) continue;
			if (!strcmp(nm, "__constructor__") || !strcmp(nm, "constructor") || !strcmp(nm, "prototype")) continue;
			if (q->p[i].v.t == AV_OBJ && q->p[i].v.o->kind == AVK_FUNC && q != o) continue;
			for (int k = base; k < out->n && !seen; k++) seen = out->v[k].t == AV_STR && !_stricmp(out->v[k].s, nm);
			if (!seen) st_push(out, av_str(nm));
		}
	if (o->kind == AVK_CLIP && o->clip && !o->clip->inst)
		for (int i = 0; i < o->clip->nlist; i++)
			if (o->clip->list[i] && o->clip->list[i]->name) st_push(out, av_str(o->clip->list[i]->name));
	return av_undef();
}

/* Text and growing buffers. */

typedef struct {
	char *p;
	size_t n, cap;
} AvBuf;

static void ab_add(AvBuf *b, const char *s, size_t n) {
	if (b->n + n + 1 > b->cap) {
		b->cap = (b->n + n + 1) * 2;
		b->p = (char *)realloc(b->p, b->cap);
	}
	memcpy(b->p + b->n, s, n);
	b->n += n;
	b->p[b->n] = 0;
}

static void ab_adds(AvBuf *b, const char *s) { ab_add(b, s, strlen(s)); }

static void av_set_cstr(AvObj *o, const char *name, const char *s) {
	AvVal v = av_str(s);
	av_set_prop(o, name, v);
	av_drop(&v);
}

/* a file of the movie's folder as text; 0 when it is not there (the web is not reached) */
static int av_load_text(FlPlayer *p, const char *url, char **out) {
	char path[MAX_PATH * 2], file[MAX_PATH * 2];
	const char *q = strchr(url, '?');
	FILE *f;
	long n;
	*out = NULL;
	if (!*url || strstr(url, "://")) return 0;
	snprintf(file, sizeof file, "%.*s", q ? (int)(q - url) : (int)strlen(url), url);
	snprintf(path, sizeof path, "%s%s", p->base, file);
	f = fopen(path, "rb");
	if (!f) f = fopen(file, "rb");
	if (!f) return 0;
	fseek(f, 0, SEEK_END);
	n = ftell(f);
	fseek(f, 0, SEEK_SET);
	*out = (char *)malloc((size_t)(n > 0 ? n : 0) + 1);
	if (n < 0 || fread(*out, 1, (size_t)n, f) != (size_t)n) {
		fclose(f);
		free(*out);
		*out = NULL;
		return 0;
	}
	(*out)[n] = 0;
	fclose(f);
	return 1;
}

/* name=value&name=value, url-decoded, into members */
static void av_parse_vars(FlPlayer *p, AvObj *o, const char *s) {
	(void)p;
	while (*s) {
		const char *e = strchr(s, '&'), *eq;
		size_t len = e ? (size_t)(e - s) : strlen(s), k = 0;
		char *name = (char *)malloc(len + 1), *value = (char *)malloc(len + 1);
		eq = memchr(s, '=', len);
		snprintf(name, len + 1, "%.*s", eq ? (int)(eq - s) : (int)len, s);
		if (eq)
			for (const char *v = eq + 1; v < s + len; v++) {
				if (*v == '%' && v + 2 < s + len + 1 && isxdigit((unsigned char)v[1]) && isxdigit((unsigned char)v[2])) {
					char hex[3] = {v[1], v[2], 0};
					value[k++] = (char)strtol(hex, NULL, 16);
					v += 2;
				} else value[k++] = *v == '+' ? ' ' : *v;
			}
		value[k] = 0;
		if (*name) av_set_cstr(o, name, value);
		free(name), free(value);
		s += len + (e ? 1 : 0);
	}
}

/* Calls a script queued for after the current one: obj.event(arg). */
static void av_queue_call(FlPlayer *p, AvObj *obj, const char *event, AvVal arg) {
	AvJob j;
	memset(&j, 0, sizeof j);
	j.fn = obj;
	j.event = gui_strdup(event);
	j.arg = av_copy(arg);
	if (p->njobs == p->capjobs) {
		p->capjobs = p->capjobs ? p->capjobs * 2 : 16;
		p->jobs = (AvJob *)realloc(p->jobs, (size_t)p->capjobs * sizeof(AvJob));
	}
	p->jobs[p->njobs++] = j;
}

/* XML: a document and its nodes are objects with nodeName, nodeValue, nodeType, attributes, childNodes and parentNode. */

static AvObj *av_xml_node(FlPlayer *p, int type, const char *text) {
	AvObj *o = av_new(p, AVK_XML);
	av_set_prop(o, "nodeType", av_num(type));
	if (type == 1) {
		av_set_cstr(o, "nodeName", text);
		av_set_prop(o, "attributes", av_obj(av_new(p, AVK_OBJECT)));
	} else av_set_cstr(o, "nodeValue", text);
	return o;
}

static AvObj *av_xml_children(FlPlayer *p, AvObj *o) {
	AvProp *pr = av_find(o, "childNodes");
	AvObj *a;
	if (pr && pr->v.t == AV_OBJ) return pr->v.o;
	a = av_array(p);
	av_set_prop(o, "childNodes", av_obj(a));
	return a;
}

static int av_xml_index(FlPlayer *p, AvObj *parent, AvObj *child) {
	AvObj *list = av_xml_children(p, parent);
	for (int i = 0; i < av_arr_len(p, list); i++) {
		AvVal v = av_arr_get(list, i);
		int same = v.t == AV_OBJ && v.o == child;
		av_drop(&v);
		if (same) return i;
	}
	return -1;
}

static void av_xml_detach(FlPlayer *p, AvObj *node) {
	AvProp *pp = av_find(node, "parentNode");
	if (pp && pp->v.t == AV_OBJ) {
		AvObj *parent = pp->v.o;
		int i = av_xml_index(p, parent, node);
		if (i >= 0) {
			AvVal a[2] = {av_num(i), av_num(1)}, r = av_undef();
			av_array_method(p, av_xml_children(p, parent), "splice", a, 2, &r, 0);
			av_drop(&r);
		}
		av_del_prop(node, "parentNode");
	}
}

static void av_xml_insert(FlPlayer *p, AvObj *parent, AvObj *child, AvObj *before) {
	AvObj *list;
	int at;
	av_xml_detach(p, child);
	list = av_xml_children(p, parent);
	at = before ? av_xml_index(p, parent, before) : -1;
	if (at < 0) at = av_arr_len(p, list);
	{
		AvVal a[3] = {av_num(at), av_num(0), av_obj(child)}, r = av_undef();
		av_array_method(p, list, "splice", a, 3, &r, 0);
		av_drop(&r);
	}
	av_set_prop(child, "parentNode", av_obj(parent));
}

static char *xml_unescape(const char *s, size_t n) {
	char *o = (char *)malloc(n + 1), *q = o;
	for (size_t i = 0; i < n; i++) {
		if (s[i] == '&') {
			static const struct {
				const char *e;
				char c;
			} ents[] = {{"&lt;", '<'}, {"&gt;", '>'}, {"&amp;", '&'}, {"&quot;", '"'}, {"&apos;", '\''}};
			int done = 0;
			for (size_t k = 0; k < 5 && !done; k++)
				if (!strncmp(s + i, ents[k].e, strlen(ents[k].e)) && i + strlen(ents[k].e) <= n) {
					*q++ = ents[k].c;
					i += strlen(ents[k].e) - 1;
					done = 1;
				}
			if (!done) *q++ = s[i];
		} else *q++ = s[i];
	}
	*q = 0;
	return o;
}

static void av_xml_add_text(FlPlayer *p, AvObj *parent, const char *s, size_t n, int ignoreWhite, int raw) {
	char *text = raw ? NULL : xml_unescape(s, n);
	int blank = 1;
	if (raw) {
		text = (char *)malloc(n + 1);
		memcpy(text, s, n);
		text[n] = 0;
	}
	for (const char *c = text; *c && blank; c++) blank = isspace((unsigned char)*c) != 0;
	if (!(ignoreWhite && blank) && *text) av_xml_insert(p, parent, av_xml_node(p, 3, text), NULL);
	free(text);
}

static void av_xml_parse(FlPlayer *p, AvObj *doc, const char *s) {
	AvObj *cur = doc;
	AvProp *iw = av_find(doc, "ignoreWhite");
	int ignoreWhite = iw && av_tobool(p, iw->v);
	AvObj *kids = av_xml_children(p, doc);
	AvVal zero = av_num(0);
	av_set_member(p, av_obj(kids), "length", zero);
	while (*s) {
		if (*s == '<') {
			if (!strncmp(s, "<!--", 4)) {
				const char *e = strstr(s + 4, "-->");
				s = e ? e + 3 : s + strlen(s);
			} else if (!strncmp(s, "<![CDATA[", 9)) {
				const char *e = strstr(s + 9, "]]>");
				size_t n = e ? (size_t)(e - (s + 9)) : strlen(s + 9);
				av_xml_add_text(p, cur, s + 9, n, 0, 1);
				s = e ? e + 3 : s + 9 + n;
			} else if (s[1] == '?' || s[1] == '!') {
				const char *e = strchr(s, '>');
				s = e ? e + 1 : s + strlen(s);
			} else if (s[1] == '/') {
				const char *e = strchr(s, '>');
				AvProp *pp = cur != doc ? av_find(cur, "parentNode") : NULL;
				cur = pp && pp->v.t == AV_OBJ ? pp->v.o : doc;
				s = e ? e + 1 : s + strlen(s);
			} else {
				const char *q = s + 1;
				char *name;
				AvObj *node, *attrs;
				int selfClose = 0;
				while (*q && !isspace((unsigned char)*q) && *q != '/' && *q != '>') q++;
				name = (char *)malloc((size_t)(q - (s + 1)) + 1);
				memcpy(name, s + 1, (size_t)(q - (s + 1)));
				name[q - (s + 1)] = 0;
				node = av_xml_node(p, 1, name);
				free(name);
				attrs = av_find(node, "attributes")->v.o;
				for (;;) {
					const char *an;
					size_t al;
					char quote;
					while (*q && isspace((unsigned char)*q)) q++;
					if (!*q || *q == '>') break;
					if (*q == '/') {
						selfClose = 1;
						q++;
						continue;
					}
					an = q;
					while (*q && *q != '=' && !isspace((unsigned char)*q) && *q != '>' && *q != '/') q++;
					al = (size_t)(q - an);
					while (*q && isspace((unsigned char)*q)) q++;
					if (*q == '=') {
						const char *vs;
						char *aname = (char *)malloc(al + 1), *avalue;
						q++;
						while (*q && isspace((unsigned char)*q)) q++;
						quote = *q == '"' || *q == '\'' ? *q++ : 0;
						vs = q;
						while (*q && (quote ? *q != quote : !isspace((unsigned char)*q) && *q != '>')) q++;
						memcpy(aname, an, al);
						aname[al] = 0;
						avalue = xml_unescape(vs, (size_t)(q - vs));
						av_set_cstr(attrs, aname, avalue);
						free(aname), free(avalue);
						if (quote && *q == quote) q++;
					}
				}
				av_xml_insert(p, cur, node, NULL);
				if (*q == '>') q++;
				if (!selfClose) cur = node;
				s = q;
			}
		} else {
			const char *e = strchr(s, '<');
			size_t n = e ? (size_t)(e - s) : strlen(s);
			av_xml_add_text(p, cur, s, n, ignoreWhite, 0);
			s += n;
		}
	}
	av_set_prop(doc, "status", av_num(0));
}

static void ab_escape(AvBuf *b, const char *s, int attr) {
	for (; *s; s++) {
		if (*s == '<') ab_adds(b, "&lt;");
		else if (*s == '>') ab_adds(b, "&gt;");
		else if (*s == '&') ab_adds(b, "&amp;");
		else if (attr && *s == '"') ab_adds(b, "&quot;");
		else ab_add(b, s, 1);
	}
}

static void av_xml_ser(FlPlayer *p, AvObj *o, AvBuf *b) {
	AvProp *nt = av_find(o, "nodeType"), *nm = av_find(o, "nodeName"), *nv = av_find(o, "nodeValue");
	AvObj *kids = av_find(o, "childNodes") && av_find(o, "childNodes")->v.t == AV_OBJ ? av_find(o, "childNodes")->v.o : NULL;
	int type = nt ? av_toint(p, nt->v) : 0, n = kids ? av_arr_len(p, kids) : 0;
	if (type == 3) {
		char *s = nv ? av_tostr(p, nv->v) : gui_strdup("");
		ab_escape(b, s, 0);
		free(s);
		return;
	}
	if (type == 1 && nm) {
		char *name = av_tostr(p, nm->v);
		AvProp *at = av_find(o, "attributes");
		ab_adds(b, "<");
		ab_adds(b, name);
		if (at && at->v.t == AV_OBJ)
			for (int i = 0; i < at->v.o->np; i++) {
				char *v = av_tostr(p, at->v.o->p[i].v);
				ab_adds(b, " ");
				ab_adds(b, at->v.o->p[i].name);
				ab_adds(b, "=\"");
				ab_escape(b, v, 1);
				ab_adds(b, "\"");
				free(v);
			}
		if (!n) ab_adds(b, " />");
		else ab_adds(b, ">");
		for (int i = 0; i < n; i++) {
			AvVal k = av_arr_get(kids, i);
			if (k.t == AV_OBJ) av_xml_ser(p, k.o, b);
			av_drop(&k);
		}
		if (n) {
			ab_adds(b, "</");
			ab_adds(b, name);
			ab_adds(b, ">");
		}
		free(name);
		return;
	}
	for (int i = 0; i < n; i++) {
		AvVal k = av_arr_get(kids, i);
		if (k.t == AV_OBJ) av_xml_ser(p, k.o, b);
		av_drop(&k);
	}
}

static char *av_xml_tostring(FlPlayer *p, AvObj *o) {
	AvBuf b = {0};
	ab_adds(&b, "");
	av_xml_ser(p, o, &b);
	return b.p;
}

static AvObj *av_xml_clone(FlPlayer *p, AvObj *o, int deep) {
	AvProp *nt = av_find(o, "nodeType"), *nm = av_find(o, "nodeName"), *nv = av_find(o, "nodeValue");
	int type = nt ? av_toint(p, nt->v) : 1;
	char *text = type == 1 ? (nm ? av_tostr(p, nm->v) : gui_strdup("")) : (nv ? av_tostr(p, nv->v) : gui_strdup(""));
	AvObj *c = av_xml_node(p, type, text);
	AvProp *at = av_find(o, "attributes");
	free(text);
	if (type == 1 && at && at->v.t == AV_OBJ) {
		AvObj *ca = av_find(c, "attributes")->v.o;
		for (int i = 0; i < at->v.o->np; i++) av_set_prop(ca, at->v.o->p[i].name, at->v.o->p[i].v);
	}
	if (deep) {
		AvObj *kids = av_xml_children(p, o);
		for (int i = 0; i < av_arr_len(p, kids); i++) {
			AvVal k = av_arr_get(kids, i);
			if (k.t == AV_OBJ) av_xml_insert(p, c, av_xml_clone(p, k.o, 1), NULL);
			av_drop(&k);
		}
	}
	return c;
}

static AvVal av_xml_member(FlPlayer *p, AvObj *o, const char *name) {
	AvProp *cn = av_find(o, "childNodes"), *pp = av_find(o, "parentNode");
	AvObj *kids = cn && cn->v.t == AV_OBJ ? cn->v.o : NULL;
	int n = kids ? av_arr_len(p, kids) : 0;
	if (!_stricmp(name, "firstChild")) return n ? av_arr_get(kids, 0) : av_undef();
	if (!_stricmp(name, "lastChild")) return n ? av_arr_get(kids, n - 1) : av_undef();
	if (!_stricmp(name, "nextSibling") || !_stricmp(name, "previousSibling")) {
		int i, d = name[0] == 'n' || name[0] == 'N' ? 1 : -1, count;
		if (!pp || pp->v.t != AV_OBJ) return av_undef();
		i = av_xml_index(p, pp->v.o, o);
		count = av_arr_len(p, av_xml_children(p, pp->v.o));
		return i >= 0 && i + d >= 0 && i + d < count ? av_arr_get(av_xml_children(p, pp->v.o), i + d) : av_undef();
	}
	return av_undef();
}

static int av_xml_set(FlPlayer *p, AvObj *o, const char *name, AvVal v) {
	(void)p, (void)o, (void)name, (void)v;
	return 0;
}

static int av_xml_method(FlPlayer *p, AvObj *o, const char *name, AvVal *args, int n, AvVal *ret) {
	if (!_stricmp(name, "createElement") || !_stricmp(name, "createTextNode")) {
		char *s = av_tostr(p, n > 0 ? args[0] : av_undef());
		*ret = av_obj(av_xml_node(p, name[6] == 'E' || name[6] == 'e' ? 1 : 3, s));
		free(s);
	} else if (!_stricmp(name, "appendChild") || !_stricmp(name, "insertBefore")) {
		if (n > 0 && args[0].t == AV_OBJ) av_xml_insert(p, o, args[0].o, name[0] == 'i' || name[0] == 'I' ? (n > 1 && args[1].t == AV_OBJ ? args[1].o : NULL) : NULL);
	} else if (!_stricmp(name, "removeNode")) av_xml_detach(p, o);
	else if (!_stricmp(name, "cloneNode")) *ret = av_obj(av_xml_clone(p, o, n > 0 && av_tobool(p, args[0])));
	else if (!_stricmp(name, "hasChildNodes")) *ret = av_bool(av_arr_len(p, av_xml_children(p, o)) > 0);
	else if (!_stricmp(name, "parseXML")) {
		char *s = av_tostr(p, n > 0 ? args[0] : av_undef());
		av_xml_parse(p, o, s);
		free(s);
	} else if (!_stricmp(name, "toString")) {
		AvBuf b = {0};
		ab_adds(&b, "");
		av_xml_ser(p, o, &b);
		*ret = av_str(b.p ? b.p : "");
		free(b.p);
	} else return 0;
	return 1;
}

/* Sound objects: sounds of the movie (attachSound by the name it is exported under) and their voices. */
static void av_sound_watch(AvObj *o) {
	int free_ = -1;
	for (int i = 0; i < SND_MAX_VOICES; i++)
		if (av_sounding[i] == o) return;
		else if (!av_sounding[i] && free_ < 0) free_ = i;
	if (free_ >= 0) av_sounding[free_] = o;
}

static int av_sound_method(FlPlayer *p, AvObj *o, const char *name, AvVal *args, int n, AvVal *ret) {
	AvProp *vol = av_find(o, "__vol"), *pan = av_find(o, "__pan");
	double v = vol ? av_tonum(p, vol->v) : 100, pn = pan ? av_tonum(p, pan->v) : 0;
	if (!_stricmp(name, "attachSound")) {
		char *nm = av_tostr(p, n > 0 ? args[0] : av_undef());
		int id = movie_export_id(p->movie, nm);
		FlSound *s = id ? movie_sound(p->movie, id) : NULL;
		o->soundClip = s ? s->clip : NULL;
		free(nm);
	} else if (!_stricmp(name, "start")) {
		if (o->soundClip) o->sound = snd_play((SndClip *)o->soundClip, n > 0 ? av_tonum(p, args[0]) : 0, n > 1 ? av_toint(p, args[1]) : 1, v / 100, pn / 100);
		if (o->sound) av_sound_watch(o);
	} else if (!_stricmp(name, "stop")) {
		if (o->sound) snd_stop(o->sound);
		o->sound = 0;
	} else if (!_stricmp(name, "setVolume") || !_stricmp(name, "setPan")) {
		double x = n > 0 ? av_tonum(p, args[0]) : 0;
		av_set_prop(o, name[3] == 'V' || name[3] == 'v' ? "__vol" : "__pan", av_num(x));
		if (o->sound) snd_set_volume(o->sound, name[3] == 'V' || name[3] == 'v' ? x / 100 : v / 100, name[3] == 'V' || name[3] == 'v' ? pn / 100 : x / 100);
	} else if (!_stricmp(name, "getVolume")) *ret = av_num(v);
	else if (!_stricmp(name, "getPan")) *ret = av_num(pn);
	else if (!_stricmp(name, "getBytesLoaded") || !_stricmp(name, "getBytesTotal")) *ret = av_num(1000);
	else if (!_stricmp(name, "loadSound")) {
		/* sound files are MP3, which is not decoded */
	} else return 0;
	return 1;
}

/* Events: functions a script gave a clip (onEnterFrame = function ...), the clip actions of the
   placing, and the objects listening to Mouse and Key. */

static unsigned char av_sim_keys[256];
static int av_sim_on;
static int av_key_down(int k) {
	HWND fg;
	if (av_sim_on) return av_sim_keys[k & 255];
	fg = GetForegroundWindow();
	DWORD pid = 0;
	if (fg) GetWindowThreadProcessId(fg, &pid);
	return pid == GetCurrentProcessId() && (GetAsyncKeyState(k) & 0x8000) != 0;
}

static void av_listener_add(FlPlayer *p, AvObj *o, AvVal l) {
	AvProp *pr = av_find(o, "__l");
	AvObj *list;
	if (l.t != AV_OBJ) return;
	if (pr && pr->v.t == AV_OBJ) list = pr->v.o;
	else {
		list = av_array(p);
		av_set_prop(o, "__l", av_obj(list));
	}
	for (int i = 0; i < av_arr_len(p, list); i++) {
		AvVal v = av_arr_get(list, i);
		int same = v.t == AV_OBJ && v.o == l.o;
		av_drop(&v);
		if (same) return;
	}
	av_arr_set(p, list, av_arr_len(p, list), l);
}

static void av_listener_remove(FlPlayer *p, AvObj *o, AvVal l) {
	AvProp *pr = av_find(o, "__l");
	if (!pr || pr->v.t != AV_OBJ || l.t != AV_OBJ) return;
	for (int i = 0; i < av_arr_len(p, pr->v.o); i++) {
		AvVal v = av_arr_get(pr->v.o, i);
		int same = v.t == AV_OBJ && v.o == l.o;
		av_drop(&v);
		if (same) {
			AvVal a[2] = {av_num(i), av_num(1)}, r = av_undef();
			av_array_method(p, pr->v.o, "splice", a, 2, &r, 0);
			av_drop(&r);
			return;
		}
	}
}

static void av_listeners_call(FlPlayer *p, const char *builtin, const char *event, AvVal *args, int n) {
	AvProp *g = av_find(p->global, builtin), *pr;
	AvObj *list;
	if (!g || g->v.t != AV_OBJ || !(pr = av_find(g->v.o, "__l")) || pr->v.t != AV_OBJ) return;
	list = pr->v.o;
	for (int i = 0; i < av_arr_len(p, list); i++) {
		AvVal l = av_arr_get(list, i), fn = av_get_member(p, l, event), r;
		if (fn.t == AV_OBJ && fn.o->kind == AVK_FUNC) {
			r = av_call(p, fn, l, args, n, 0);
			av_drop(&r);
		}
		av_drop(&fn), av_drop(&l);
	}
	if (p->throwing) {
		p->throwing = 0;
		av_drop(&p->thrown);
	}
}

/* a handler function and the actions of a clip for an event; 0 when the clip went away while they ran */
static int av_clip_event(FlPlayer *p, FlClip *c, unsigned flag, const char *handler) {
	FlClip *saved = p->evClip;
	int alive;
	p->evClip = c;
	if (c->obj) {
		AvVal fn = av_get_member(p, av_obj((AvObj *)c->obj), handler);
		if (fn.t == AV_OBJ && fn.o->kind == AVK_FUNC) {
			AvVal r = av_call(p, fn, av_obj((AvObj *)c->obj), NULL, 0, 0);
			av_drop(&r);
		}
		av_drop(&fn);
	}
	for (int i = 0; p->evClip == c && i < c->nacts; i++)
		if (c->acts[i].flags & flag) av_run_code_block(p, c, &c->acts[i].code);
	if (p->throwing) {
		p->throwing = 0;
		av_drop(&p->thrown);
	}
	alive = p->evClip == c;
	p->evClip = alive ? saved : saved == c ? NULL : saved;
	return alive;
}

static int av_has_handler(FlClip *c) {
	static const char *names[] = {"onPress", "onRelease", "onReleaseOutside", "onRollOver", "onRollOut", "onDragOver", "onDragOut"};
	for (int i = 0; i < c->nacts; i++)
		if (c->acts[i].flags & (CE_PRESS | CE_RELEASE | CE_RELOUT | CE_ROLLOVER | CE_ROLLOUT | CE_DRAGOVER | CE_DRAGOUT)) return 1;
	for (AvObj *q = (AvObj *)c->obj; q; q = q->proto)
		for (size_t i = 0; i < sizeof names / sizeof names[0]; i++) {
			AvProp *pr = av_find(q, names[i]);
			if (pr && pr->v.t == AV_OBJ && pr->v.o->kind == AVK_FUNC) return 1;
		}
	return 0;
}

static void av_enter_frame(FlPlayer *p, FlClip *c) {
	if ((c->obj || c->nacts) && !av_clip_event(p, c, CE_ENTER, "onEnterFrame")) return;
	for (int i = 0; i < c->nlist; i++)
		if (c->list[i]) av_enter_frame(p, c->list[i]);
}

/* onMouseDown, onMouseUp, onMouseMove, onKeyDown and onKeyUp reach every clip that has them */
static void av_broadcast(FlPlayer *p, FlClip *c, unsigned flag, const char *handler) {
	if ((c->obj || c->nacts) && !av_clip_event(p, c, flag, handler)) return;
	for (int i = 0; i < c->nlist; i++)
		if (c->list[i]) av_broadcast(p, c->list[i], flag, handler);
}

static void av_poll_keys(FlPlayer *p) {
	for (int k = 8; k < 256; k++) {
		int d = av_key_down(k);
		if (d == p->lastKeys[k]) continue;
		p->lastKeys[k] = d;
		if (d) p->lastKey = k;
		av_listeners_call(p, "Key", d ? "onKeyDown" : "onKeyUp", NULL, 0);
		av_broadcast(p, p->root, d ? CE_KDOWN : CE_KUP, d ? "onKeyDown" : "onKeyUp");
	}
}

/* Globals: the classes and objects a script names. */

static AvObj *av_native(FlPlayer *p, const char *name) {
	AvObj *o = av_new(p, AVK_NATIVE);
	o->native = gui_strdup(name);
	av_set_prop(p->global, name, av_obj(o));
	return o;
}

static void av_init_globals(FlPlayer *p) {
	static const char *natives[] = {"Object", "Array", "Date", "Color", "Sound", "XML", "LoadVars", "NetConnection", "NetStream", "MovieClip", "ContextMenu", "ContextMenuItem", "BitmapData", "SharedObject", "LocalConnection"};
	static const struct {
		const char *name;
		int kind;
	} builtins[] = {{"Math", AVK_MATH}, {"Key", AVK_KEY}, {"Mouse", AVK_MOUSE}, {"Stage", AVK_STAGE}, {"String", AVK_STRINGCLS}};
	p->objectProto = av_new(p, AVK_OBJECT);
	p->arrayProto = av_new(p, AVK_OBJECT);
	p->arrayProto->proto = p->objectProto;
	p->functionProto = av_new(p, AVK_OBJECT);
	p->functionProto->proto = p->objectProto;
	p->movieClipProto = av_new(p, AVK_OBJECT);
	p->movieClipProto->proto = p->objectProto;
	for (size_t i = 0; i < sizeof natives / sizeof natives[0]; i++) av_native(p, natives[i]);
	{
		AvObj *fl = av_new(p, AVK_OBJECT), *geom = av_new(p, AVK_OBJECT), *disp = av_new(p, AVK_OBJECT), *filt = av_new(p, AVK_OBJECT);
		static const char *shapes[] = {"Point", "Rectangle", "Matrix", "ColorTransform"};
		for (size_t i = 0; i < sizeof shapes / sizeof shapes[0]; i++) {
			AvObj *n = av_new(p, AVK_NATIVE);
			n->native = gui_strdup(shapes[i]);
			av_set_prop(geom, shapes[i], av_obj(n));
		}
		av_set_prop(fl, "geom", av_obj(geom)), av_set_prop(fl, "display", av_obj(disp)), av_set_prop(fl, "filters", av_obj(filt));
		static const char *dshapes[] = {"BitmapData"}, *fshapes[] = {"GlowFilter", "DropShadowFilter", "BlurFilter", "ColorMatrixFilter"};
		AvObj *sys = av_new(p, AVK_OBJECT);
		for (size_t i = 0; i < 1; i++) {
			AvObj *n = av_new(p, AVK_NATIVE);
			n->native = gui_strdup(dshapes[i]);
			av_set_prop(disp, dshapes[i], av_obj(n));
		}
		for (size_t i = 0; i < 4; i++) {
			AvObj *n = av_new(p, AVK_NATIVE);
			n->native = gui_strdup(fshapes[i]);
			av_set_prop(filt, fshapes[i], av_obj(n));
		}
		av_set_prop(sys, "security", av_obj(av_new(p, AVK_OBJECT))), av_set_prop(sys, "capabilities", av_obj(av_new(p, AVK_OBJECT)));
		av_set_prop(p->global, "System", av_obj(sys));
		av_set_prop(p->global, "flash", av_obj(fl));
	}
	for (size_t i = 0; i < sizeof builtins / sizeof builtins[0]; i++) av_set_prop(p->global, builtins[i].name, av_obj(av_new(p, builtins[i].kind)));
}

static AvObj *av_native_proto(FlPlayer *p, AvObj *o) {
	if (o->kind != AVK_NATIVE) return NULL;
	if (!_stricmp(o->native, "Object")) return p->objectProto;
	if (!_stricmp(o->native, "Array")) return p->arrayProto;
	if (!_stricmp(o->native, "MovieClip")) return p->movieClipProto;
	return NULL;
}

/* Buttons: the record shown and the actions of mouse transitions. */

static int av_button_record(FlInst *b) {
	if (!b->nrec) button_records(b, b->owner && b->owner->parent ? b->owner->parent->movie : NULL);
	return button_active(b, 0);
}

/* the transitions of a clip's mouse state, the button actions they run (on the timeline the
   button is in) and the handlers a script gave the clip */
static void av_button_state(FlPlayer *p, FlClip *c, int state) {
	static const int bits[4][4] = {
	    /* from idle */ {0, 0x001, 0x080, 0},
	    /* from over */ {0x002, 0, 0x004, 0},
	    /* from down */ {0x100, 0x008, 0, 0x010},
	    /* from down outside */ {0x040, 0, 0x020, 0},
	};
	static const unsigned ev[4][4] = {
	    /* from idle */ {0, CE_ROLLOVER, CE_ROLLOVER | CE_PRESS, 0},
	    /* from over */ {CE_ROLLOUT, 0, CE_PRESS, 0},
	    /* from down */ {CE_RELOUT, CE_RELEASE, 0, CE_DRAGOUT},
	    /* from down outside */ {CE_RELOUT, CE_RELEASE, CE_DRAGOVER, 0},
	};
	static const struct {
		unsigned flag;
		const char *name;
	} order[] = {{CE_ROLLOVER, "onRollOver"}, {CE_PRESS, "onPress"}, {CE_DRAGOVER, "onDragOver"}, {CE_DRAGOUT, "onDragOut"}, {CE_RELEASE, "onRelease"}, {CE_RELOUT, "onReleaseOutside"}, {CE_ROLLOUT, "onRollOut"}};
	int old = c->bstate, cond;
	FlChar *ch = c->inst ? c->inst->ch : NULL;
	unsigned events;
	if (old == state) return;
	c->bstate = state;
	cond = bits[old][state];
	if (old == 3 && state == 0) cond = 0x040;
	if (ch && ch->type == FLC_BUTTON)
		for (int i = 0; i < ch->nconds; i++)
			if (ch->conds[i].cond & cond) av_queue(c->parent ? c->parent : c, &ch->conds[i].code);
	events = ev[old][state];
	for (size_t i = 0; events && i < sizeof order / sizeof order[0]; i++)
		if ((events & order[i].flag) && !av_clip_event(p, c, order[i].flag, order[i].name)) return;
}

/* every clip that takes the mouse (buttons, and clips with onPress and the like) gets the state the
   mouse gives it: over under the mouse, down while pressed on it, down outside when pressed on it
   and the mouse moved off */
static void av_buttons(FlPlayer *p, FlClip *c) {
	if ((c->inst && c->inst->ch->type == FLC_BUTTON) || av_has_handler(c)) {
		int st, under = p->root->under == c, down = p->root->mdown;
		if (down && p->pressed == c) st = under ? 2 : 3;
		else st = under && !down ? 1 : 0;
		av_button_state(p, c, st);
	}
	for (int i = 0; i < c->nlist; i++)
		if (c->list[i]) av_buttons(p, c->list[i]);
}