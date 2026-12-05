/* ActionScript 3 (AVM2): the ABC file of a DoABC tag. This part reads the constant pool, methods, classes, scripts and method bodies. Included by flash.c. */

typedef struct { const unsigned char *p; size_t n, pos; int err; } A2Rd;
typedef struct { unsigned kind, ns, name, nsset, nparams, *params; } A2Multi;
typedef struct { unsigned name, kind, slot, type, vindex, vkind, classi, method; } A2Trait;
typedef struct { unsigned nparams, ret, name, flags, *ptypes, nopt, *optVal, *optKind; } A2Method;
typedef struct { unsigned name, super, flags, protns, niface, *iface, iinit, ntraits; A2Trait *traits; } A2Inst;
typedef struct { unsigned init, ntraits; A2Trait *traits; } A2Cls;
typedef struct { unsigned from, to, target, type, var; } A2Exc;
typedef struct { unsigned method, maxStack, nlocal, initScope, maxScope, codeLen, nexc, ntraits; const unsigned char *code; A2Exc *exc; A2Trait *traits; } A2Body;
typedef struct { unsigned ns_kind, ns_name; } A2Ns;
typedef struct { unsigned n, *ns; } A2NsSet;
typedef struct { const unsigned char *s; unsigned len; } A2Str;
typedef struct {
	unsigned minor, major, nint, nuint, ndouble, nstr, nns, nnsset, nmulti, nmethod, nclass, nscript, nbody;
	int *ints;
	unsigned *uints;
	double *doubles;
	A2Str *strs;
	char **cs;
	A2Ns *nss;
	A2NsSet *nssets;
	A2Multi *multis;
	A2Method *methods;
	A2Inst *insts;
	A2Cls *classes;
	A2Cls *scripts;
	A2Body *bodies;
	A2Body **byMethod;
} A2Abc;

static unsigned a2_u30(A2Rd *r) {
	unsigned v = 0;
	for (int i = 0; i < 5; i++) {
		if (r->pos >= r->n) return r->err = 1, 0;
		unsigned char b = r->p[r->pos++];
		v |= (unsigned)(b & 0x7F) << (7 * i);
		if (!(b & 0x80)) return v;
	}
	return v;
}

static unsigned a2_u8(A2Rd *r) { return r->pos < r->n ? r->p[r->pos++] : (r->err = 1, 0); }
static unsigned a2_u16(A2Rd *r) { unsigned a = a2_u8(r); return a | a2_u8(r) << 8; }

static void *a2_alloc(A2Rd *r, unsigned n, size_t sz) {
	if (n > r->n) return r->err = 1, NULL;
	return calloc(n ? n : 1, sz);
}

static unsigned *a2_list(A2Rd *r, unsigned n) {
	unsigned *l = (unsigned *)a2_alloc(r, n, sizeof(unsigned));
	for (unsigned i = 0; l && i < n && !r->err; i++) l[i] = a2_u30(r);
	return l;
}

static A2Trait *a2_traits(A2Rd *r, unsigned n) {
	A2Trait *t = (A2Trait *)a2_alloc(r, n, sizeof *t);
	for (unsigned i = 0; t && i < n && !r->err; i++) {
		unsigned attr;
		t[i].name = a2_u30(r);
		t[i].kind = a2_u8(r);
		attr = t[i].kind >> 4;
		t[i].kind &= 15;
		if (t[i].kind == 0 || t[i].kind == 6) {
			t[i].slot = a2_u30(r), t[i].type = a2_u30(r), t[i].vindex = a2_u30(r);
			if (t[i].vindex) t[i].vkind = a2_u8(r);
		} else if (t[i].kind == 4) t[i].slot = a2_u30(r), t[i].classi = a2_u30(r);
		else if (t[i].kind == 5) t[i].slot = a2_u30(r), t[i].method = a2_u30(r);
		else if (t[i].kind >= 1 && t[i].kind <= 3) t[i].slot = a2_u30(r), t[i].method = a2_u30(r);
		else r->err = 1;
		if (attr & 4) free(a2_list(r, a2_u30(r)));
	}
	return t;
}

static A2Abc *a2_parse(const unsigned char *p, size_t n) {
	A2Rd r = {p, n, 0, 0};
	A2Abc *a = (A2Abc *)calloc(1, sizeof *a);
	a->minor = a2_u16(&r), a->major = a2_u16(&r);
	a->nint = a2_u30(&r), a->ints = (int *)a2_alloc(&r, a->nint, sizeof(int));
	for (unsigned i = 1; i < a->nint && !r.err; i++) a->ints[i] = (int)a2_u30(&r);
	a->nuint = a2_u30(&r), a->uints = (unsigned *)a2_alloc(&r, a->nuint, sizeof(unsigned));
	for (unsigned i = 1; i < a->nuint && !r.err; i++) a->uints[i] = a2_u30(&r);
	a->ndouble = a2_u30(&r), a->doubles = (double *)a2_alloc(&r, a->ndouble, sizeof(double));
	for (unsigned i = 1; i < a->ndouble && !r.err; i++) {
		if (r.pos + 8 > r.n) { r.err = 1; break; }
		memcpy(&a->doubles[i], r.p + r.pos, 8), r.pos += 8;
	}
	a->nstr = a2_u30(&r), a->strs = (A2Str *)a2_alloc(&r, a->nstr, sizeof(A2Str));
	for (unsigned i = 1; i < a->nstr && !r.err; i++) {
		unsigned len = a2_u30(&r);
		if (r.pos + len > r.n) { r.err = 1; break; }
		a->strs[i].s = r.p + r.pos, a->strs[i].len = len, r.pos += len;
	}
	a->cs = (char **)calloc(a->nstr ? a->nstr : 1, sizeof(char *));
	for (unsigned i = 1; i < a->nstr && !r.err; i++) {
		a->cs[i] = (char *)malloc((size_t)a->strs[i].len + 1);
		memcpy(a->cs[i], a->strs[i].s, a->strs[i].len), a->cs[i][a->strs[i].len] = 0;
	}
	a->nns = a2_u30(&r), a->nss = (A2Ns *)a2_alloc(&r, a->nns, sizeof(A2Ns));
	for (unsigned i = 1; i < a->nns && !r.err; i++) a->nss[i].ns_kind = a2_u8(&r), a->nss[i].ns_name = a2_u30(&r);
	a->nnsset = a2_u30(&r), a->nssets = (A2NsSet *)a2_alloc(&r, a->nnsset, sizeof(A2NsSet));
	for (unsigned i = 1; i < a->nnsset && !r.err; i++) a->nssets[i].n = a2_u30(&r), a->nssets[i].ns = a2_list(&r, a->nssets[i].n);
	a->nmulti = a2_u30(&r), a->multis = (A2Multi *)a2_alloc(&r, a->nmulti, sizeof(A2Multi));
	for (unsigned i = 1; i < a->nmulti && !r.err; i++) {
		A2Multi *m = &a->multis[i];
		m->kind = a2_u8(&r);
		switch (m->kind) {
		case 0x07: case 0x0D: m->ns = a2_u30(&r), m->name = a2_u30(&r); break;
		case 0x0F: case 0x10: m->name = a2_u30(&r); break;
		case 0x11: case 0x12: break;
		case 0x09: case 0x0E: m->name = a2_u30(&r), m->nsset = a2_u30(&r); break;
		case 0x1B: case 0x1C: m->nsset = a2_u30(&r); break;
		case 0x1D: m->name = a2_u30(&r), m->nparams = a2_u30(&r), m->params = a2_list(&r, m->nparams); break;
		default: r.err = 1;
		}
	}
	a->nmethod = a2_u30(&r), a->methods = (A2Method *)a2_alloc(&r, a->nmethod, sizeof(A2Method));
	for (unsigned i = 0; i < a->nmethod && !r.err; i++) {
		A2Method *m = &a->methods[i];
		m->nparams = a2_u30(&r), m->ret = a2_u30(&r), m->ptypes = a2_list(&r, m->nparams), m->name = a2_u30(&r), m->flags = a2_u8(&r);
		if (m->flags & 0x08) {
			m->nopt = a2_u30(&r), m->optVal = (unsigned *)a2_alloc(&r, m->nopt, sizeof(unsigned)), m->optKind = (unsigned *)a2_alloc(&r, m->nopt, sizeof(unsigned));
			for (unsigned k = 0; k < m->nopt && !r.err; k++) m->optVal[k] = a2_u30(&r), m->optKind[k] = a2_u8(&r);
		}
		if (m->flags & 0x80) free(a2_list(&r, m->nparams));
	}
	for (unsigned i = a2_u30(&r); i-- && !r.err;) {
		a2_u30(&r);
		for (unsigned k = a2_u30(&r); k-- && !r.err;) a2_u30(&r), a2_u30(&r);
	}
	a->nclass = a2_u30(&r), a->insts = (A2Inst *)a2_alloc(&r, a->nclass, sizeof(A2Inst)), a->classes = (A2Cls *)a2_alloc(&r, a->nclass, sizeof(A2Cls));
	for (unsigned i = 0; i < a->nclass && !r.err; i++) {
		A2Inst *c = &a->insts[i];
		c->name = a2_u30(&r), c->super = a2_u30(&r), c->flags = a2_u8(&r);
		if (c->flags & 0x08) c->protns = a2_u30(&r);
		c->niface = a2_u30(&r), c->iface = a2_list(&r, c->niface), c->iinit = a2_u30(&r), c->ntraits = a2_u30(&r), c->traits = a2_traits(&r, c->ntraits);
	}
	for (unsigned i = 0; i < a->nclass && !r.err; i++) a->classes[i].init = a2_u30(&r), a->classes[i].ntraits = a2_u30(&r), a->classes[i].traits = a2_traits(&r, a->classes[i].ntraits);
	a->nscript = a2_u30(&r), a->scripts = (A2Cls *)a2_alloc(&r, a->nscript, sizeof(A2Cls));
	for (unsigned i = 0; i < a->nscript && !r.err; i++) a->scripts[i].init = a2_u30(&r), a->scripts[i].ntraits = a2_u30(&r), a->scripts[i].traits = a2_traits(&r, a->scripts[i].ntraits);
	a->nbody = a2_u30(&r), a->bodies = (A2Body *)a2_alloc(&r, a->nbody, sizeof(A2Body));
	for (unsigned i = 0; i < a->nbody && !r.err; i++) {
		A2Body *b = &a->bodies[i];
		b->method = a2_u30(&r), b->maxStack = a2_u30(&r), b->nlocal = a2_u30(&r), b->initScope = a2_u30(&r), b->maxScope = a2_u30(&r), b->codeLen = a2_u30(&r);
		if (r.pos + b->codeLen > r.n) { r.err = 1; break; }
		b->code = r.p + r.pos, r.pos += b->codeLen;
		b->nexc = a2_u30(&r), b->exc = (A2Exc *)a2_alloc(&r, b->nexc, sizeof(A2Exc));
		for (unsigned k = 0; k < b->nexc && !r.err; k++) b->exc[k].from = a2_u30(&r), b->exc[k].to = a2_u30(&r), b->exc[k].target = a2_u30(&r), b->exc[k].type = a2_u30(&r), b->exc[k].var = a2_u30(&r);
		b->ntraits = a2_u30(&r), b->traits = a2_traits(&r, b->ntraits);
	}
	a->byMethod = (A2Body **)calloc(a->nmethod ? a->nmethod : 1, sizeof(A2Body *));
	for (unsigned i = 0; i < a->nbody && !r.err; i++) if (a->bodies[i].method < a->nmethod) a->byMethod[a->bodies[i].method] = &a->bodies[i];
	if (r.err || a->major != 46 || a->minor != 16) {
		free(a);
		return NULL;
	}
	return a;
}

static A2Str a2_str(const A2Abc *a, unsigned i) {
	A2Str e = {(const unsigned char *)"", 0};
	return i && i < a->nstr ? a->strs[i] : e;
}

static void a2_name(const A2Abc *a, unsigned mi, char *out, size_t cap) {
	const A2Multi *m = mi && mi < a->nmulti ? &a->multis[mi] : NULL;
	A2Str n = m ? a2_str(a, m->name) : a2_str(a, 0), ns = {(const unsigned char *)"", 0};
	if (m && (m->kind == 0x07 || m->kind == 0x0D) && m->ns < a->nns) ns = a2_str(a, a->nss[m->ns].ns_name);
	snprintf(out, cap, "%.*s%s%.*s", (int)ns.len, ns.s, ns.len ? "." : "", (int)n.len, n.s);
}

static void a2_free(A2Abc *a) {
	if (!a) return;
	for (unsigned i = 1; i < a->nstr; i++) free(a->cs[i]);
	free(a->cs), free(a->byMethod);
	free(a->ints), free(a->uints), free(a->doubles), free(a->strs), free(a->nss);
	for (unsigned i = 1; i < a->nnsset; i++) free(a->nssets[i].ns);
	free(a->nssets);
	for (unsigned i = 1; i < a->nmulti; i++) free(a->multis[i].params);
	free(a->multis);
	for (unsigned i = 0; i < a->nmethod; i++) free(a->methods[i].ptypes), free(a->methods[i].optVal), free(a->methods[i].optKind);
	free(a->methods);
	for (unsigned i = 0; i < a->nclass; i++) free(a->insts[i].iface), free(a->insts[i].traits), free(a->classes[i].traits);
	free(a->insts), free(a->classes);
	for (unsigned i = 0; i < a->nscript; i++) free(a->scripts[i].traits);
	free(a->scripts);
	for (unsigned i = 0; i < a->nbody; i++) free(a->bodies[i].exc), free(a->bodies[i].traits);
	free(a->bodies), free(a);
}

static void a2_dump(const A2Abc *a, FILE *f) {
	char buf[256];
	fprintf(f, "abc %u.%u: %u classes, %u methods, %u bodies, %u scripts, %u strings, %u multinames\n", a->major, a->minor, a->nclass, a->nmethod, a->nbody, a->nscript, a->nstr, a->nmulti);
	for (unsigned i = 0; i < a->nclass; i++) {
		a2_name(a, a->insts[i].name, buf, sizeof buf);
		fprintf(f, "class %s: %u instance traits, %u static traits\n", buf, a->insts[i].ntraits, a->classes[i].ntraits);
	}
}
