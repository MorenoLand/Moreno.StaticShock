/* AS3 interpreter: values, objects, classes and the opcode loop. Namespaces are not modelled: names compare by their local part. Objects and strings live until the process ends. Included by avm2.c. */
enum { A2_UNDEF, A2_NULL, A2_BOOL, A2_INT, A2_UINT, A2_NUM, A2_STR, A2_OBJ };
enum { K_OBJ, K_FUNC, K_CLASS, K_ARRAY, K_SCOPE };
typedef struct A2Obj A2Obj;
typedef struct A2Cl A2Cl;
typedef struct { int t; union { int i; unsigned u; double n; const char *s; A2Obj *o; } v; } A2Val;
typedef struct { const char *name; A2Val v; } A2Prop;
typedef A2Val (*A2Native)(A2Val self, A2Val *args, int n);
struct A2Cl { const char *name; A2Cl *super; A2Abc *abc; unsigned idx; A2Obj *obj; };
struct A2Obj { int kind; A2Cl *cl, *ctx; A2Obj *proto; A2Prop *props; int np, cap; A2Abc *abc; unsigned method; A2Val self; int hasSelf; A2Val *scope; int nscope; A2Native native; A2Val *el; int nel; A2Trait *tr; unsigned ntr; A2Abc *tabc; };
static A2Obj *a2_global;
static A2Obj **a2_scripts;
static int a2_nscripts, a2_thrown;
static A2Val a2_exc;
static A2Cl *a2_objcl, *a2_arrcl, *a2_strcl, *a2_numcl, *a2_boolcl, *a2_funccl;
static A2Val a2_call(A2Val fn, A2Val self, A2Val *args, int n);
static A2Val a2_run(A2Abc *abc, unsigned mi, A2Val self, A2Val *args, int n, A2Val *cscope, int ncscope, A2Cl *ctx);
static A2Val a2_undef(void) { A2Val v = {A2_UNDEF}; return v; }
static A2Val a2_null(void) { A2Val v = {A2_NULL}; return v; }
static A2Val a2_bool(int b) { A2Val v = {A2_BOOL}; v.v.i = b != 0; return v; }
static A2Val a2_int(int i) { A2Val v = {A2_INT}; v.v.i = i; return v; }
static A2Val a2_uint(unsigned u) { A2Val v = {A2_UINT}; v.v.u = u; return v; }
static A2Val a2_num(double n) { A2Val v = {A2_NUM}; v.v.n = n; return v; }
static A2Val a2_cs(const char *s) { A2Val v = {A2_STR}; v.v.s = s; return v; }
static A2Val a2_ov(A2Obj *o) { A2Val v = {A2_OBJ}; v.v.o = o; return v; }
static char *a2_dup(const char *s) { size_t n = strlen(s) + 1; char *p = (char *)malloc(n); memcpy(p, s, n); return p; }
static int a2_isnum(A2Val v) { return v.t == A2_INT || v.t == A2_UINT || v.t == A2_NUM; }
static A2Obj *a2_newobj(int kind, A2Cl *cl) { A2Obj *o = (A2Obj *)calloc(1, sizeof *o); o->kind = kind, o->cl = cl; return o; }
static const char *a2_local(const A2Abc *a, unsigned mi) { return mi && mi < a->nmulti && a->multis[mi].name && a->multis[mi].name < a->nstr && a->cs[a->multis[mi].name] ? a->cs[a->multis[mi].name] : ""; }
static double a2_tonum(A2Val v) {
	char *e;
	double d;
	switch (v.t) {
	case A2_BOOL: case A2_INT: return v.v.i;
	case A2_UINT: return v.v.u;
	case A2_NUM: return v.v.n;
	case A2_NULL: return 0;
	case A2_STR: while (*v.v.s == ' ' || *v.v.s == '\t' || *v.v.s == '\n' || *v.v.s == '\r') v.v.s++; if (!*v.v.s) return 0; d = strtod(v.v.s, &e); while (*e == ' ' || *e == '\n' || *e == '\t' || *e == '\r') e++; return *e ? NAN : d;
	}
	return NAN;
}
static int a2_toint(A2Val v) { double d = a2_tonum(v); if (d != d || d == HUGE_VAL || d == -HUGE_VAL) return 0; d = fmod(trunc(d), 4294967296.0); return (int)(unsigned)(long long)(d < 0 ? d + 4294967296.0 : d); }
static int a2_tobool(A2Val v) {
	switch (v.t) {
	case A2_BOOL: case A2_INT: return v.v.i != 0;
	case A2_UINT: return v.v.u != 0;
	case A2_NUM: return v.v.n == v.v.n && v.v.n != 0;
	case A2_STR: return *v.v.s != 0;
	case A2_OBJ: return 1;
	}
	return 0;
}
static const char *a2_tostr(A2Val v);
static const char *a2_join(A2Obj *o, const char *sep) {
	size_t cap = 64, len = 0;
	char *out = (char *)malloc(cap);
	out[0] = 0;
	for (int i = 0; i < o->nel; i++) {
		const char *s = o->el[i].t == A2_UNDEF || o->el[i].t == A2_NULL ? "" : a2_tostr(o->el[i]);
		size_t need = len + strlen(s) + strlen(sep) + 1;
		if (need > cap) out = (char *)realloc(out, cap = need * 2);
		len += (size_t)sprintf(out + len, "%s%s", i ? sep : "", s);
	}
	return out;
}
static const char *a2_tostr(A2Val v) {
	char buf[64];
	switch (v.t) {
	case A2_UNDEF: return "undefined";
	case A2_NULL: return "null";
	case A2_BOOL: return v.v.i ? "true" : "false";
	case A2_INT: sprintf(buf, "%d", v.v.i); return a2_dup(buf);
	case A2_UINT: sprintf(buf, "%u", v.v.u); return a2_dup(buf);
	case A2_NUM: return a2_dup(av_numstr(v.v.n, buf, sizeof buf));
	case A2_STR: return v.v.s;
	}
	if (v.v.o->kind == K_ARRAY) return a2_join(v.v.o, ",");
	if (v.v.o->kind == K_FUNC) return "function Function() {}";
	if (v.v.o->kind == K_CLASS) { char b[160]; snprintf(b, sizeof b, "[class %s]", v.v.o->cl ? v.v.o->cl->name : "?"); return a2_dup(b); }
	{ char b[160]; snprintf(b, sizeof b, "[object %s]", v.v.o->cl ? v.v.o->cl->name : "Object"); return a2_dup(b); }
}
static A2Prop *a2_prop(A2Obj *o, const char *name, int create) {
	for (int i = 0; i < o->np; i++) if (!strcmp(o->props[i].name, name)) return &o->props[i];
	if (!create) return NULL;
	if (o->np == o->cap) o->props = (A2Prop *)realloc(o->props, (size_t)(o->cap = o->cap ? o->cap * 2 : 8) * sizeof(A2Prop));
	o->props[o->np].name = a2_dup(name), o->props[o->np].v = a2_undef();
	return &o->props[o->np++];
}
static A2Trait *a2_trait(A2Obj *o, const char *name, int kind, A2Cl **owner) {
	A2Trait *t;
	unsigned n;
	A2Abc *a;
	if (o->tr) {
		for (unsigned i = 0; i < o->ntr; i++) {
			t = &o->tr[i];
			if ((kind < 0 ? t->kind == 0 || t->kind == 6 : (int)t->kind == kind) && !strcmp(a2_local(o->tabc, t->name), name)) return *owner = o->cl, t;
		}
		return NULL;
	}
	for (A2Cl *c = o->cl; c; c = c->super) {
		if (!c->abc) continue;
		a = c->abc, t = a->insts[c->idx].traits, n = a->insts[c->idx].ntraits;
		for (unsigned i = 0; i < n; i++) if ((kind < 0 ? t[i].kind == 0 || t[i].kind == 6 : (int)t[i].kind == kind) && !strcmp(a2_local(a, t[i].name), name)) return *owner = c, &t[i];
	}
	return NULL;
}
static A2Val a2_func(A2Abc *abc, unsigned mi, A2Val self, int hasSelf, A2Cl *ctx, A2Val *scope, int nscope) {
	A2Obj *f = a2_newobj(K_FUNC, a2_funccl);
	f->abc = abc, f->method = mi, f->self = self, f->hasSelf = hasSelf, f->ctx = ctx;
	f->scope = (A2Val *)malloc((size_t)(nscope ? nscope : 1) * sizeof(A2Val)), f->nscope = nscope;
	if (nscope) memcpy(f->scope, scope, (size_t)nscope * sizeof(A2Val));
	return a2_ov(f);
}
static A2Val a2_throwstr(const char *kind, const char *msg) {
	char b[256];
	snprintf(b, sizeof b, "%s: %s", kind, msg);
	a2_exc = a2_cs(a2_dup(b)), a2_thrown = 1;
	return a2_undef();
}
static A2Val a2_strget(const char *s, const char *name);
static A2Val a2_arrget(A2Obj *o, const char *name);
static A2Val a2_get(A2Val ov, const char *name) {
	if (ov.t == A2_STR) return a2_strget(ov.v.s, name);
	if (ov.t != A2_OBJ) return ov.t == A2_UNDEF || ov.t == A2_NULL ? a2_throwstr("TypeError", "Error #1010: A term is undefined and has no properties.") : a2_undef();
	for (A2Obj *o = ov.v.o; o; o = o->proto) {
		A2Prop *p = a2_prop(o, name, 0);
		A2Cl *own;
		A2Trait *t;
		if (p) return p->v;
		if (o->kind == K_ARRAY) { A2Val r = a2_arrget(o, name); if (r.t != A2_UNDEF) return r; }
		if ((t = a2_trait(o, name, 2, &own)) != NULL) return a2_run(o->tabc ? o->tabc : own->abc, t->method, ov, NULL, 0, NULL, 0, own);
		if ((t = a2_trait(o, name, 1, &own)) != NULL) return a2_func(o->tabc ? o->tabc : own->abc, t->method, ov, 1, own, NULL, 0);
	}
	return a2_undef();
}
static int a2_has(A2Val ov, const char *name) {
	A2Cl *own;
	if (ov.t != A2_OBJ) return 0;
	for (A2Obj *o = ov.v.o; o; o = o->proto) if (a2_prop(o, name, 0) || a2_trait(o, name, 1, &own) || a2_trait(o, name, 2, &own) || a2_trait(o, name, 3, &own) || a2_trait(o, name, -1, &own) || (o->kind == K_ARRAY && a2_arrget(o, name).t != A2_UNDEF)) return 1;
	return 0;
}
static void a2_arrset(A2Obj *o, int i, A2Val v) {
	if (i >= o->nel) {
		o->el = (A2Val *)realloc(o->el, (size_t)(i + 1) * sizeof(A2Val));
		for (int k = o->nel; k < i; k++) o->el[k] = a2_undef();
		o->nel = i + 1;
	}
	o->el[i] = v;
}
static int a2_index(const char *s) { char *e; long v; if (!*s) return -1; v = strtol(s, &e, 10); return *e || v < 0 || v > 100000000 ? -1 : (int)v; }
static void a2_set(A2Val ov, const char *name, A2Val v) {
	A2Cl *own;
	A2Trait *t;
	if (ov.t != A2_OBJ) { if (ov.t == A2_UNDEF || ov.t == A2_NULL) a2_throwstr("TypeError", "Error #1009: Cannot access a property or method of a null object reference."); return; }
	if (ov.v.o->kind == K_ARRAY && a2_index(name) >= 0) return a2_arrset(ov.v.o, a2_index(name), v);
	if (ov.v.o->kind == K_ARRAY && !strcmp(name, "length")) { int n = a2_toint(v); for (int i = ov.v.o->nel; i < n; i++) a2_arrset(ov.v.o, i, a2_undef()); ov.v.o->nel = n; return; }
	if ((t = a2_trait(ov.v.o, name, 3, &own)) != NULL) { a2_run(ov.v.o->tabc ? ov.v.o->tabc : own->abc, t->method, ov, &v, 1, NULL, 0, own); return; }
	a2_prop(ov.v.o, name, 1)->v = v;
}
static A2Val a2_default(A2Abc *a, A2Trait *t) {
	const char *tn = a2_local(a, t->type);
	if (t->vindex) switch (t->vkind) {
	case 0x01: return a2_cs(t->vindex < a->nstr ? a->cs[t->vindex] : "");
	case 0x03: return a2_int(t->vindex < a->nint ? a->ints[t->vindex] : 0);
	case 0x04: return a2_uint(t->vindex < a->nuint ? a->uints[t->vindex] : 0);
	case 0x06: return a2_num(t->vindex < a->ndouble ? a->doubles[t->vindex] : NAN);
	case 0x0A: return a2_bool(0);
	case 0x0B: return a2_bool(1);
	case 0x0C: return a2_null();
	}
	if (!t->type) return a2_undef();
	if (!strcmp(tn, "int")) return a2_int(0);
	if (!strcmp(tn, "uint")) return a2_uint(0);
	if (!strcmp(tn, "Number")) return a2_num(NAN);
	if (!strcmp(tn, "Boolean")) return a2_bool(0);
	return a2_null();
}
static void a2_init_slots(A2Obj *o, A2Abc *a, A2Trait *tr, unsigned n) {
	for (unsigned i = 0; i < n; i++) if (tr[i].kind == 0 || tr[i].kind == 6 || tr[i].kind == 4) a2_prop(o, a2_local(a, tr[i].name), 1)->v = tr[i].kind == 4 ? a2_undef() : a2_default(a, &tr[i]);
}
static A2Val a2_instance(A2Cl *cl) {
	A2Obj *o = a2_newobj(cl == a2_arrcl ? K_ARRAY : K_OBJ, cl);
	A2Cl *chain[64];
	int n = 0;
	for (A2Cl *c = cl; c && n < 64; c = c->super) chain[n++] = c;
	while (n--) if (chain[n]->abc) a2_init_slots(o, chain[n]->abc, chain[n]->abc->insts[chain[n]->idx].traits, chain[n]->abc->insts[chain[n]->idx].ntraits);
	return a2_ov(o);
}
static A2Val a2_construct(A2Val cv, A2Val *args, int n) {
	A2Cl *cl;
	A2Val inst;
	if (cv.t != A2_OBJ || cv.v.o->kind != K_CLASS) return a2_throwstr("TypeError", "Error #1007: Instantiation attempted on a non-constructor.");
	cl = cv.v.o->cl;
	if (cv.v.o->native) return cv.v.o->native(cv, args, n);
	inst = a2_instance(cl);
	if (cl->abc) { A2Val r = a2_run(cl->abc, cl->abc->insts[cl->idx].iinit, inst, args, n, cv.v.o->scope, cv.v.o->nscope, cl); if (a2_thrown) return a2_undef(); (void)r; }
	return inst;
}
static A2Val a2_call(A2Val fn, A2Val self, A2Val *args, int n) {
	A2Obj *f;
	if (fn.t != A2_OBJ || fn.v.o->kind != K_FUNC) return a2_throwstr("TypeError", "Error #1006: value is not a function.");
	f = fn.v.o;
	if (f->native) return f->native(f->hasSelf ? f->self : self, args, n);
	return a2_run(f->abc, f->method, f->hasSelf ? f->self : self, args, n, f->scope, f->nscope, f->ctx);
}
static A2Val a2_native(A2Native fn) { A2Obj *f = a2_newobj(K_FUNC, a2_funccl); f->native = fn; return a2_ov(f); }
static A2Val a2_trace(A2Val self, A2Val *args, int n) {
	for (int i = 0; i < n; i++) fprintf(stdout, "%s%s", i ? " " : "", a2_tostr(args[i]));
	fputc('\n', stdout);
	return a2_undef();
}
static A2Val a2_strget(const char *s, const char *name) {
	if (!strcmp(name, "length")) return a2_int((int)strlen(s));
	return a2_undef();
}
static A2Val a2_arrget(A2Obj *o, const char *name) {
	int i = a2_index(name);
	if (!strcmp(name, "length")) return a2_uint((unsigned)o->nel);
	return i >= 0 && i < o->nel ? o->el[i] : a2_undef();
}
static A2Val a2_arr_push(A2Val self, A2Val *args, int n) { for (int i = 0; i < n; i++) a2_arrset(self.v.o, self.v.o->nel, args[i]); return a2_uint((unsigned)self.v.o->nel); }
static A2Val a2_arr_pop(A2Val self, A2Val *args, int n) { return self.v.o->nel ? self.v.o->el[--self.v.o->nel] : a2_undef(); }
static A2Val a2_arr_join(A2Val self, A2Val *args, int n) { return a2_cs(a2_join(self.v.o, n && args[0].t != A2_UNDEF ? a2_tostr(args[0]) : ",")); }
static A2Val a2_arr_new(A2Val self, A2Val *args, int n) {
	A2Obj *o = a2_newobj(K_ARRAY, a2_arrcl);
	if (n == 1 && a2_isnum(args[0])) for (int i = 0; i < a2_toint(args[0]); i++) a2_arrset(o, i, a2_undef());
	else for (int i = 0; i < n; i++) a2_arrset(o, i, args[i]);
	return a2_ov(o);
}
static A2Val a2_obj_new(A2Val self, A2Val *args, int n) { return a2_ov(a2_newobj(K_OBJ, a2_objcl)); }
static A2Val a2_m_floor(A2Val s, A2Val *a, int n) { return a2_num(floor(n ? a2_tonum(a[0]) : NAN)); }
static A2Val a2_m_ceil(A2Val s, A2Val *a, int n) { return a2_num(ceil(n ? a2_tonum(a[0]) : NAN)); }
static A2Val a2_m_abs(A2Val s, A2Val *a, int n) { return a2_num(fabs(n ? a2_tonum(a[0]) : NAN)); }
static A2Val a2_m_sqrt(A2Val s, A2Val *a, int n) { return a2_num(sqrt(n ? a2_tonum(a[0]) : NAN)); }
static A2Val a2_m_sin(A2Val s, A2Val *a, int n) { return a2_num(sin(n ? a2_tonum(a[0]) : NAN)); }
static A2Val a2_m_cos(A2Val s, A2Val *a, int n) { return a2_num(cos(n ? a2_tonum(a[0]) : NAN)); }
static A2Val a2_m_round(A2Val s, A2Val *a, int n) { return a2_num(floor((n ? a2_tonum(a[0]) : NAN) + 0.5)); }
static A2Val a2_m_pow(A2Val s, A2Val *a, int n) { return a2_num(n > 1 ? pow(a2_tonum(a[0]), a2_tonum(a[1])) : NAN); }
static A2Val a2_m_min(A2Val s, A2Val *a, int n) { double m = HUGE_VAL; for (int i = 0; i < n; i++) { double d = a2_tonum(a[i]); if (d != d) return a2_num(NAN); if (d < m) m = d; } return a2_num(m); }
static A2Val a2_m_max(A2Val s, A2Val *a, int n) { double m = -HUGE_VAL; for (int i = 0; i < n; i++) { double d = a2_tonum(a[i]); if (d != d) return a2_num(NAN); if (d > m) m = d; } return a2_num(m); }
static A2Cl *a2_builtin(const char *name, A2Native ctor) {
	A2Cl *cl = (A2Cl *)calloc(1, sizeof *cl);
	cl->name = name, cl->obj = a2_newobj(K_CLASS, cl), cl->obj->native = ctor;
	a2_prop(a2_global, name, 1)->v = a2_ov(cl->obj);
	return cl;
}
static void a2_def(A2Obj *o, const char *name, A2Native fn) { a2_prop(o, name, 1)->v = a2_native(fn); }
static void a2_boot(void) {
	A2Obj *math;
	if (a2_global) return;
	a2_global = a2_newobj(K_SCOPE, NULL);
	a2_objcl = a2_builtin("Object", a2_obj_new), a2_arrcl = a2_builtin("Array", a2_arr_new), a2_strcl = a2_builtin("String", NULL), a2_numcl = a2_builtin("Number", NULL), a2_boolcl = a2_builtin("Boolean", NULL), a2_funccl = a2_builtin("Function", NULL);
	a2_builtin("int", NULL), a2_builtin("uint", NULL);
	a2_prop(a2_global, "trace", 1)->v = a2_native(a2_trace);
	a2_prop(a2_global, "NaN", 1)->v = a2_num(NAN), a2_prop(a2_global, "undefined", 1)->v = a2_undef(), a2_prop(a2_global, "Infinity", 1)->v = a2_num(HUGE_VAL);
	math = a2_newobj(K_OBJ, a2_objcl);
	a2_def(math, "floor", a2_m_floor), a2_def(math, "ceil", a2_m_ceil), a2_def(math, "abs", a2_m_abs), a2_def(math, "sqrt", a2_m_sqrt), a2_def(math, "sin", a2_m_sin), a2_def(math, "cos", a2_m_cos), a2_def(math, "round", a2_m_round), a2_def(math, "pow", a2_m_pow), a2_def(math, "min", a2_m_min), a2_def(math, "max", a2_m_max);
	a2_prop(math, "PI", 1)->v = a2_num(3.14159265358979323846);
	a2_prop(a2_global, "Math", 1)->v = a2_ov(math);
}
static A2Val a2_find(A2Val *scope, int nscope, const char *name, int strict) {
	for (int i = nscope - 1; i >= 0; i--) if (a2_has(scope[i], name)) return scope[i];
	for (int i = 0; i < a2_nscripts; i++) if (a2_has(a2_ov(a2_scripts[i]), name)) return a2_ov(a2_scripts[i]);
	if (a2_has(a2_ov(a2_global), name)) return a2_ov(a2_global);
	if (strict) { char b[200]; snprintf(b, sizeof b, "Error #1065: Variable %s is not defined.", name); return a2_throwstr("ReferenceError", b); }
	return a2_ov(a2_global);
}
static int a2_equals(A2Val a, A2Val b) {
	if ((a.t == A2_UNDEF || a.t == A2_NULL) && (b.t == A2_UNDEF || b.t == A2_NULL)) return 1;
	if (a.t == A2_UNDEF || a.t == A2_NULL || b.t == A2_UNDEF || b.t == A2_NULL) return 0;
	if (a.t == A2_OBJ && b.t == A2_OBJ) return a.v.o == b.v.o;
	if (a.t == A2_STR && b.t == A2_STR) return !strcmp(a.v.s, b.v.s);
	if (a.t == A2_OBJ || b.t == A2_OBJ) return 0;
	return a2_tonum(a) == a2_tonum(b);
}
static int a2_strict(A2Val a, A2Val b) {
	if (a2_isnum(a) && a2_isnum(b)) return a2_tonum(a) == a2_tonum(b);
	if (a.t != b.t) return 0;
	if (a.t == A2_UNDEF || a.t == A2_NULL) return 1;
	if (a.t == A2_BOOL) return a.v.i == b.v.i;
	if (a.t == A2_STR) return !strcmp(a.v.s, b.v.s);
	return a.v.o == b.v.o;
}
static int a2_less(A2Val a, A2Val b) {
	if (a.t == A2_STR && b.t == A2_STR) return strcmp(a.v.s, b.v.s) < 0 ? 1 : 0;
	return a2_tonum(a) < a2_tonum(b);
}
static int a2_isa(A2Val v, const char *name) {
	if (!strcmp(name, "Object") || !strcmp(name, "*")) return v.t != A2_UNDEF && v.t != A2_NULL;
	if (!strcmp(name, "String")) return v.t == A2_STR;
	if (!strcmp(name, "Number")) return a2_isnum(v);
	if (!strcmp(name, "int")) return v.t == A2_INT || (v.t == A2_NUM && v.v.n == floor(v.v.n) && fabs(v.v.n) < 2147483648.0);
	if (!strcmp(name, "uint")) return v.t == A2_UINT || (v.t == A2_INT && v.v.i >= 0);
	if (!strcmp(name, "Boolean")) return v.t == A2_BOOL;
	if (v.t != A2_OBJ) return 0;
	if (!strcmp(name, "Array")) return v.v.o->kind == K_ARRAY;
	if (!strcmp(name, "Function")) return v.v.o->kind == K_FUNC;
	for (A2Cl *c = v.v.o->cl; c; c = c->super) if (!strcmp(c->name, name)) return 1;
	return 0;
}
static int a2_ival(A2Val v) { return v.t == A2_UINT ? (int)v.v.u : a2_toint(v); }
static A2Val a2_arith(int op, A2Val a, A2Val b) {
	double x = a2_tonum(a), y = a2_tonum(b);
	switch (op) {
	case 0xA1: return a2_num(x - y);
	case 0xA2: return a2_num(x * y);
	case 0xA3: return a2_num(x / y);
	case 0xA4: return a2_num(fmod(x, y));
	case 0xA5: return a2_int((int)((unsigned)a2_toint(a) << (a2_toint(b) & 31)));
	case 0xA6: return a2_int(a2_toint(a) >> (a2_toint(b) & 31));
	case 0xA7: return a2_uint((unsigned)a2_toint(a) >> (a2_toint(b) & 31));
	case 0xA8: return a2_int(a2_toint(a) & a2_toint(b));
	case 0xA9: return a2_int(a2_toint(a) | a2_toint(b));
	case 0xAA: return a2_int(a2_toint(a) ^ a2_toint(b));
	}
	return a2_undef();
}
static A2Val a2_add(A2Val a, A2Val b) {
	if (a.t == A2_STR || b.t == A2_STR || a.t == A2_OBJ || b.t == A2_OBJ) {
		const char *x = a2_tostr(a), *y = a2_tostr(b);
		char *r = (char *)malloc(strlen(x) + strlen(y) + 1);
		strcpy(r, x), strcat(r, y);
		return a2_cs(r);
	}
	return a2_num(a2_tonum(a) + a2_tonum(b));
}
static A2Val a2_num_or_int(double d) { return d == floor(d) && fabs(d) < 2147483648.0 && !(d == 0 && signbit(d)) ? a2_int((int)d) : a2_num(d); }
static unsigned a2_rdu30(const unsigned char *c, unsigned *pc) {
	unsigned v = 0;
	for (int i = 0; i < 5; i++) {
		unsigned char b = c[(*pc)++];
		v |= (unsigned)(b & 0x7F) << (7 * i);
		if (!(b & 0x80)) break;
	}
	return v;
}
static int a2_rds24(const unsigned char *c, unsigned *pc) { int v = c[*pc] | c[*pc + 1] << 8 | (signed char)c[*pc + 2] << 16; *pc += 3; return v; }
static A2Val a2_run(A2Abc *abc, unsigned mi, A2Val self, A2Val *args, int nargs, A2Val *cscope, int ncscope, A2Cl *ctx) {
	A2Body *body = mi < abc->nmethod ? abc->byMethod[mi] : NULL;
	A2Method *m = &abc->methods[mi < abc->nmethod ? mi : 0];
	A2Val *loc, *stk, *sc, ret = a2_undef();
	unsigned pc = 0, sp = 0, ssp, fault = 0;
	const unsigned char *code;
	if (!body) return a2_throwstr("VerifyError", "Error #1043: Invalid method body.");
	code = body->code;
	loc = (A2Val *)calloc(body->nlocal + 2 + (unsigned)nargs, sizeof(A2Val));
	stk = (A2Val *)calloc(body->maxStack + 8, sizeof(A2Val));
	sc = (A2Val *)calloc((size_t)ncscope + body->maxScope + 8, sizeof(A2Val));
	for (int i = 0; i < ncscope; i++) sc[i] = cscope[i];
	ssp = (unsigned)ncscope;
	for (unsigned i = 0; i < body->nlocal; i++) loc[i] = a2_undef();
	loc[0] = self;
	for (unsigned i = 0; i < m->nparams; i++) {
		unsigned optBase = m->nparams - m->nopt;
		if ((int)i < nargs) loc[i + 1] = args[i];
		else if (i >= optBase) {
			unsigned k = i - optBase, vk = m->optKind[k], vi = m->optVal[k];
			A2Trait t = {0};
			t.vindex = vi, t.vkind = vk;
			loc[i + 1] = a2_default(abc, &t);
		} else loc[i + 1] = a2_undef();
	}
	if (m->flags & 0x04) {
		A2Obj *rest = a2_newobj(K_ARRAY, a2_arrcl);
		for (int i = (int)m->nparams; i < nargs; i++) a2_arrset(rest, i - (int)m->nparams, args[i]);
		loc[m->nparams + 1] = a2_ov(rest);
	} else if (m->flags & 0x01) {
		A2Obj *ar = a2_newobj(K_ARRAY, a2_arrcl);
		for (int i = 0; i < nargs; i++) a2_arrset(ar, i, args[i]);
		loc[m->nparams + 1] = a2_ov(ar);
	}
#define PUSH(x) (stk[sp++] = (x))
#define POP() (stk[--sp])
#define THROWV(x) do { a2_exc = (x); a2_thrown = 1; goto handle; } while (0)
#define CHECK() do { if (a2_thrown) { a2_thrown = 0; goto handle; } } while (0)
	while (pc < body->codeLen) {
		unsigned op, at = pc;
		fault = pc;
		op = code[pc++];
		switch (op) {
		case 0x02: case 0x09: case 0xEF: case 0xF0: case 0xF1: case 0xF2: case 0x01:
			if (op == 0xEF) { pc++; a2_rdu30(code, &pc); pc++; a2_rdu30(code, &pc); }
			else if (op == 0xF0 || op == 0xF1) a2_rdu30(code, &pc);
			else if (op == 0xF2) a2_rdu30(code, &pc);
			break;
		case 0x03: { A2Val v = POP(); THROWV(v); }
		case 0x08: { unsigned i = a2_rdu30(code, &pc); loc[i] = a2_undef(); break; }
		case 0x0C: case 0x0D: case 0x0E: case 0x0F: case 0x13: case 0x14: case 0x15: case 0x16: case 0x17: case 0x18: case 0x19: case 0x1A: {
			int off = a2_rds24(code, &pc);
			A2Val b = POP(), a = POP();
			double x = a2_tonum(a), y = a2_tonum(b);
			int take = 0;
			switch (op) {
			case 0x0C: take = !(a2_less(a, b)) || x != x || y != y; if (a.t != A2_STR || b.t != A2_STR) take = !(x < y); break;
			case 0x0D: take = !(x <= y); break;
			case 0x0E: take = !(x > y); break;
			case 0x0F: take = !(x >= y); break;
			case 0x13: take = a2_equals(a, b); break;
			case 0x14: take = !a2_equals(a, b); break;
			case 0x15: take = a.t == A2_STR && b.t == A2_STR ? a2_less(a, b) : x < y; break;
			case 0x16: take = a.t == A2_STR && b.t == A2_STR ? strcmp(a.v.s, b.v.s) <= 0 : x <= y; break;
			case 0x17: take = a.t == A2_STR && b.t == A2_STR ? strcmp(a.v.s, b.v.s) > 0 : x > y; break;
			case 0x18: take = a.t == A2_STR && b.t == A2_STR ? strcmp(a.v.s, b.v.s) >= 0 : x >= y; break;
			case 0x19: take = a2_strict(a, b); break;
			case 0x1A: take = !a2_strict(a, b); break;
			}
			if (take) pc = (unsigned)((int)pc + off);
			break;
		}
		case 0x10: { int off = a2_rds24(code, &pc); pc = (unsigned)((int)pc + off); break; }
		case 0x11: case 0x12: { int off = a2_rds24(code, &pc); int b = a2_tobool(POP()); if (b == (op == 0x11)) pc = (unsigned)((int)pc + off); break; }
		case 0x1B: {
			int def = a2_rds24(code, &pc);
			unsigned cnt = a2_rdu30(code, &pc), base = at, idx = (unsigned)a2_toint(POP());
			int target = def;
			for (unsigned i = 0; i <= cnt; i++) { int o = a2_rds24(code, &pc); if (i == idx) target = o; }
			pc = (unsigned)((int)base + target);
			break;
		}
		case 0x1C: { A2Val o = POP(); sc[ssp++] = o; break; }
		case 0x30: { A2Val o = POP(); sc[ssp++] = o; break; }
		case 0x1D: ssp--; break;
		case 0x20: PUSH(a2_null()); break;
		case 0x21: PUSH(a2_undef()); break;
		case 0x24: PUSH(a2_int((signed char)code[pc++])); break;
		case 0x25: { int v = (short)(code[pc] | code[pc + 1] << 8); pc += 2; (void)v; PUSH(a2_int((short)(code[pc - 2] | code[pc - 1] << 8))); break; }
		case 0x26: PUSH(a2_bool(1)); break;
		case 0x27: PUSH(a2_bool(0)); break;
		case 0x28: PUSH(a2_num(NAN)); break;
		case 0x29: sp--; break;
		case 0x2A: { A2Val v = stk[sp - 1]; PUSH(v); break; }
		case 0x2B: { A2Val t = stk[sp - 1]; stk[sp - 1] = stk[sp - 2]; stk[sp - 2] = t; break; }
		case 0x2C: { unsigned i = a2_rdu30(code, &pc); PUSH(a2_cs(i < abc->nstr ? abc->cs[i] : "")); break; }
		case 0x2D: { unsigned i = a2_rdu30(code, &pc); PUSH(a2_int(i < abc->nint ? abc->ints[i] : 0)); break; }
		case 0x2E: { unsigned i = a2_rdu30(code, &pc); PUSH(a2_uint(i < abc->nuint ? abc->uints[i] : 0)); break; }
		case 0x2F: { unsigned i = a2_rdu30(code, &pc); PUSH(a2_num(i < abc->ndouble ? abc->doubles[i] : NAN)); break; }
		case 0x31: a2_rdu30(code, &pc); break;
		case 0x62: { unsigned i = a2_rdu30(code, &pc); PUSH(loc[i]); break; }
		case 0x63: { unsigned i = a2_rdu30(code, &pc); loc[i] = POP(); break; }
		case 0xD0: case 0xD1: case 0xD2: case 0xD3: PUSH(loc[op - 0xD0]); break;
		case 0xD4: case 0xD5: case 0xD6: case 0xD7: loc[op - 0xD4] = POP(); break;
		case 0x40: { unsigned i = a2_rdu30(code, &pc); PUSH(a2_func(abc, i, a2_undef(), 0, ctx, sc, (int)ssp)); break; }
		case 0x41: { unsigned n = a2_rdu30(code, &pc); A2Val a[64], r, recv, fn; for (int i = (int)n - 1; i >= 0; i--) a[i] = POP(); recv = POP(); fn = POP(); r = a2_call(fn, recv, a, (int)n); CHECK(); PUSH(r); break; }
		case 0x42: { unsigned n = a2_rdu30(code, &pc); A2Val a[64], r, c; for (int i = (int)n - 1; i >= 0; i--) a[i] = POP(); c = POP(); r = a2_construct(c, a, (int)n); CHECK(); PUSH(r); break; }
		case 0x46: case 0x4C: case 0x4F: case 0x4A: case 0x45: case 0x4E: {
			unsigned mn = a2_rdu30(code, &pc), n = a2_rdu30(code, &pc);
			A2Val a[64], obj, r, fn;
			const char *name;
			unsigned kind = mn < abc->nmulti ? abc->multis[mn].kind : 0;
			for (int i = (int)n - 1; i >= 0; i--) a[i] = POP();
			if (kind == 0x1B || kind == 0x1C) name = a2_tostr(POP());
			else if (kind == 0x11 || kind == 0x12) { name = a2_tostr(POP()); sp--; }
			else { if (kind == 0x0F || kind == 0x10) sp--; name = a2_local(abc, mn); }
			obj = POP();
			if (op == 0x45 || op == 0x4E) {
				A2Cl *own = NULL;
				A2Trait *t = NULL;
				A2Obj tmp = {0};
				for (A2Cl *c = ctx ? ctx->super : NULL; c && !t; c = c->super) { tmp.cl = c; tmp.tr = NULL; t = a2_trait(&tmp, name, 1, &own); }
				if (!t) THROWV(a2_cs("ReferenceError: super method not found"));
				r = a2_run(own->abc, t->method, obj, a, (int)n, NULL, 0, own);
				CHECK();
				if (op == 0x45) PUSH(r);
				break;
			}
			fn = a2_get(obj, name);
			CHECK();
			if (op == 0x4A) { r = a2_construct(fn, a, (int)n); CHECK(); PUSH(r); break; }
			if (fn.t != A2_OBJ) { char b[200]; snprintf(b, sizeof b, "Error #1006: %s is not a function.", name); a2_throwstr("TypeError", b); CHECK(); }
			r = a2_call(fn, obj, a, (int)n);
			CHECK();
			if (op != 0x4F) PUSH(r);
			break;
		}
		case 0x47: ret = a2_undef(); goto done;
		case 0x48: ret = POP(); goto done;
		case 0x49: { unsigned n = a2_rdu30(code, &pc); A2Val a[64], o; for (int i = (int)n - 1; i >= 0; i--) a[i] = POP(); o = POP(); if (ctx && ctx->super && ctx->super->abc) { a2_run(ctx->super->abc, ctx->super->abc->insts[ctx->super->idx].iinit, o, a, (int)n, NULL, 0, ctx->super); CHECK(); } break; }
		case 0x55: {
			unsigned n = a2_rdu30(code, &pc);
			A2Obj *o = a2_newobj(K_OBJ, a2_objcl);
			A2Val *kv = (A2Val *)malloc((size_t)(n * 2 + 1) * sizeof(A2Val));
			for (int i = (int)n * 2 - 1; i >= 0; i--) kv[i] = POP();
			for (unsigned i = 0; i < n; i++) a2_prop(o, a2_tostr(kv[i * 2]), 1)->v = kv[i * 2 + 1];
			free(kv);
			PUSH(a2_ov(o));
			break;
		}
		case 0x56: { unsigned n = a2_rdu30(code, &pc); A2Obj *o = a2_newobj(K_ARRAY, a2_arrcl); for (int i = (int)n - 1; i >= 0; i--) { A2Val v = POP(); (void)v; stk[sp + (unsigned)i] = v; } for (unsigned i = 0; i < n; i++) a2_arrset(o, (int)i, stk[sp + i]); PUSH(a2_ov(o)); break; }
		case 0x57: { A2Obj *o = a2_newobj(K_SCOPE, a2_objcl); o->tr = body->traits, o->ntr = body->ntraits, o->tabc = abc; a2_init_slots(o, abc, body->traits, body->ntraits); PUSH(a2_ov(o)); break; }
		case 0x58: {
			unsigned ci = a2_rdu30(code, &pc);
			A2Val base = POP();
			A2Cl *cl = (A2Cl *)calloc(1, sizeof *cl);
			A2Obj *co;
			cl->name = a2_local(abc, abc->insts[ci].name), cl->abc = abc, cl->idx = ci;
			cl->super = base.t == A2_OBJ && base.v.o->kind == K_CLASS ? base.v.o->cl : a2_objcl;
			co = a2_newobj(K_CLASS, cl), cl->obj = co, co->tr = abc->classes[ci].traits, co->ntr = abc->classes[ci].ntraits, co->tabc = abc;
			a2_init_slots(co, abc, co->tr, co->ntr);
			co->scope = (A2Val *)malloc(((size_t)ssp + 2) * sizeof(A2Val)), memcpy(co->scope, sc, (size_t)ssp * sizeof(A2Val)), co->scope[ssp] = base, co->nscope = (int)ssp + 1;
			a2_run(abc, abc->classes[ci].init, a2_ov(co), NULL, 0, co->scope, co->nscope, cl);
			CHECK();
			PUSH(a2_ov(co));
			break;
		}
		case 0x5D: case 0x5E: case 0x60: {
			unsigned mn = a2_rdu30(code, &pc);
			const char *name = a2_local(abc, mn);
			unsigned kind = mn < abc->nmulti ? abc->multis[mn].kind : 0;
			A2Val o;
			if (kind == 0x1B || kind == 0x1C) name = a2_tostr(POP());
			o = a2_find(sc, (int)ssp, name, op == 0x5D || op == 0x60);
			CHECK();
			if (op == 0x60) { A2Val v = a2_get(o, name); CHECK(); PUSH(v); } else PUSH(o);
			break;
		}
		case 0x61: case 0x68: {
			unsigned mn = a2_rdu30(code, &pc);
			unsigned kind = mn < abc->nmulti ? abc->multis[mn].kind : 0;
			A2Val v = POP(), o;
			const char *name = a2_local(abc, mn);
			if (kind == 0x1B || kind == 0x1C) name = a2_tostr(POP());
			else if (kind == 0x11 || kind == 0x12) { name = a2_tostr(POP()); sp--; }
			else if (kind == 0x0F || kind == 0x10) sp--;
			o = POP();
			a2_set(o, name, v);
			CHECK();
			break;
		}
		case 0x66: {
			unsigned mn = a2_rdu30(code, &pc);
			unsigned kind = mn < abc->nmulti ? abc->multis[mn].kind : 0;
			const char *name = a2_local(abc, mn);
			A2Val o, v;
			if (kind == 0x1B || kind == 0x1C) name = a2_tostr(POP());
			else if (kind == 0x11 || kind == 0x12) { name = a2_tostr(POP()); sp--; }
			else if (kind == 0x0F || kind == 0x10) sp--;
			o = POP();
			v = a2_get(o, name);
			CHECK();
			PUSH(v);
			break;
		}
		case 0x6A: { unsigned mn = a2_rdu30(code, &pc); A2Val o = POP(); (void)mn; PUSH(a2_bool(o.t == A2_OBJ)); break; }
		case 0x64: PUSH(ncscope > 0 ? sc[0] : a2_ov(a2_global)); break;
		case 0x65: { unsigned i = a2_rdu30(code, &pc); PUSH(sc[(unsigned)ncscope + i]); break; }
		case 0x6C: case 0x6D: {
			unsigned si = a2_rdu30(code, &pc);
			A2Val v = op == 0x6D ? POP() : a2_undef(), o = POP();
			const char *name = NULL;
			A2Obj *ob = o.t == A2_OBJ ? o.v.o : NULL;
			if (ob && ob->tr) for (unsigned i = 0; i < ob->ntr; i++) if (ob->tr[i].slot == si && (ob->tr[i].kind == 0 || ob->tr[i].kind == 6 || ob->tr[i].kind == 4)) name = a2_local(ob->tabc, ob->tr[i].name);
			if (ob && !name) for (A2Cl *c = ob->cl; c && !name; c = c->super) if (c->abc) for (unsigned i = 0; i < c->abc->insts[c->idx].ntraits; i++) if (c->abc->insts[c->idx].traits[i].slot == si && c->abc->insts[c->idx].traits[i].kind < 7) name = a2_local(c->abc, c->abc->insts[c->idx].traits[i].name);
			if (!name) THROWV(a2_cs("VerifyError: slot not found"));
			if (op == 0x6C) PUSH(a2_prop(ob, name, 1)->v); else a2_prop(ob, name, 1)->v = v;
			break;
		}
		case 0x70: { A2Val v = POP(); PUSH(a2_cs(a2_tostr(v))); break; }
		case 0x73: { A2Val v = POP(); PUSH(a2_int(a2_toint(v))); break; }
		case 0x74: { A2Val v = POP(); PUSH(a2_uint((unsigned)a2_toint(v))); break; }
		case 0x75: { A2Val v = POP(); PUSH(a2_num(a2_tonum(v))); break; }
		case 0x76: { A2Val v = POP(); PUSH(a2_bool(a2_tobool(v))); break; }
		case 0x77: case 0x82: case 0x78: break;
		case 0x80: a2_rdu30(code, &pc); break;
		case 0x85: { A2Val v = POP(); PUSH(v.t == A2_UNDEF || v.t == A2_NULL ? a2_null() : a2_cs(a2_tostr(v))); break; }
		case 0x90: { A2Val v = POP(); PUSH(a2_num_or_int(-a2_tonum(v))); break; }
		case 0x91: { A2Val v = POP(); PUSH(a2_num_or_int(a2_tonum(v) + 1)); break; }
		case 0x93: { A2Val v = POP(); PUSH(a2_num_or_int(a2_tonum(v) - 1)); break; }
		case 0x92: { unsigned i = a2_rdu30(code, &pc); loc[i] = a2_num_or_int(a2_tonum(loc[i]) + 1); break; }
		case 0x94: { unsigned i = a2_rdu30(code, &pc); loc[i] = a2_num_or_int(a2_tonum(loc[i]) - 1); break; }
		case 0x95: { A2Val v = POP(); PUSH(a2_cs(v.t == A2_UNDEF ? "undefined" : v.t == A2_NULL ? "object" : v.t == A2_BOOL ? "boolean" : a2_isnum(v) ? "number" : v.t == A2_STR ? "string" : v.v.o->kind == K_FUNC ? "function" : "object")); break; }
		case 0x96: { A2Val v = POP(); PUSH(a2_bool(!a2_tobool(v))); break; }
		case 0x97: { A2Val v = POP(); PUSH(a2_int(~a2_toint(v))); break; }
		case 0xA0: { A2Val b = POP(), a = POP(); PUSH(a2_add(a, b)); break; }
		case 0xA1: case 0xA2: case 0xA3: case 0xA4: case 0xA5: case 0xA6: case 0xA7: case 0xA8: case 0xA9: case 0xAA: { A2Val b = POP(), a = POP(); A2Val r = a2_arith((int)op, a, b); PUSH(op >= 0xA5 ? r : a2_num_or_int(r.v.n)); break; }
		case 0xAB: { A2Val b = POP(), a = POP(); PUSH(a2_bool(a2_equals(a, b))); break; }
		case 0xAC: { A2Val b = POP(), a = POP(); PUSH(a2_bool(a2_strict(a, b))); break; }
		case 0xAD: { A2Val b = POP(), a = POP(); PUSH(a2_bool(a.t == A2_STR && b.t == A2_STR ? a2_less(a, b) : a2_tonum(a) < a2_tonum(b))); break; }
		case 0xAE: { A2Val b = POP(), a = POP(); PUSH(a2_bool(a.t == A2_STR && b.t == A2_STR ? strcmp(a.v.s, b.v.s) <= 0 : a2_tonum(a) <= a2_tonum(b))); break; }
		case 0xAF: { A2Val b = POP(), a = POP(); PUSH(a2_bool(a.t == A2_STR && b.t == A2_STR ? strcmp(a.v.s, b.v.s) > 0 : a2_tonum(a) > a2_tonum(b))); break; }
		case 0xB0: { A2Val b = POP(), a = POP(); PUSH(a2_bool(a.t == A2_STR && b.t == A2_STR ? strcmp(a.v.s, b.v.s) >= 0 : a2_tonum(a) >= a2_tonum(b))); break; }
		case 0xB2: { unsigned mn = a2_rdu30(code, &pc); A2Val v = POP(); PUSH(a2_bool(a2_isa(v, a2_local(abc, mn)))); break; }
		case 0xB3: { A2Val c = POP(), v = POP(); PUSH(a2_bool(c.t == A2_OBJ && c.v.o->kind == K_CLASS && a2_isa(v, c.v.o->cl->name))); break; }
		case 0xB1: { A2Val c = POP(), v = POP(); PUSH(a2_bool(c.t == A2_OBJ && c.v.o->kind == K_CLASS && a2_isa(v, c.v.o->cl->name))); break; }
		case 0xB4: { A2Val o = POP(), k = POP(); PUSH(a2_bool(a2_has(o, a2_tostr(k)))); break; }
		case 0xC0: { A2Val v = POP(); PUSH(a2_int(a2_toint(v) + 1)); break; }
		case 0xC1: { A2Val v = POP(); PUSH(a2_int(a2_toint(v) - 1)); break; }
		case 0xC2: { unsigned i = a2_rdu30(code, &pc); loc[i] = a2_int(a2_toint(loc[i]) + 1); break; }
		case 0xC3: { unsigned i = a2_rdu30(code, &pc); loc[i] = a2_int(a2_toint(loc[i]) - 1); break; }
		case 0xC4: { A2Val v = POP(); PUSH(a2_int(-a2_toint(v))); break; }
		case 0xC5: { A2Val b = POP(), a = POP(); PUSH(a2_int((int)((unsigned)a2_toint(a) + (unsigned)a2_toint(b)))); break; }
		case 0xC6: { A2Val b = POP(), a = POP(); PUSH(a2_int((int)((unsigned)a2_toint(a) - (unsigned)a2_toint(b)))); break; }
		case 0xC7: { A2Val b = POP(), a = POP(); PUSH(a2_int((int)((unsigned)a2_toint(a) * (unsigned)a2_toint(b)))); break; }
		default: { char b[64]; snprintf(b, sizeof b, "unimplemented opcode 0x%02X", op); a2_throwstr("VerifyError", b); goto handle; }
		}
		continue;
	handle:
		for (unsigned i = 0; i < body->nexc; i++) {
			A2Exc *e = &body->exc[i];
			if (fault >= e->from && fault < e->to && (!e->type || a2_isa(a2_exc, a2_local(abc, e->type)))) {
				sp = 0, ssp = (unsigned)ncscope, a2_thrown = 0;
				PUSH(a2_exc);
				pc = e->target;
				goto resume;
			}
		}
		a2_thrown = 1;
		free(loc), free(stk), free(sc);
		return a2_undef();
	resume:;
	}
done:
	free(loc), free(stk), free(sc);
	return ret;
}
static void a2_start(const A2Abc *const_abc, const char *docClass) {
	A2Abc *abc = (A2Abc *)const_abc;
	A2Obj *scr;
	a2_boot();
	for (unsigned i = 0; i < abc->nscript; i++) {
		scr = a2_newobj(K_SCOPE, a2_objcl);
		scr->tr = abc->scripts[i].traits, scr->ntr = abc->scripts[i].ntraits, scr->tabc = abc;
		a2_init_slots(scr, abc, scr->tr, scr->ntr);
		a2_scripts = (A2Obj **)realloc(a2_scripts, (size_t)(a2_nscripts + 1) * sizeof(A2Obj *));
		a2_scripts[a2_nscripts++] = scr;
		{ A2Val sc = a2_ov(scr); a2_run(abc, abc->scripts[i].init, sc, NULL, 0, &sc, 1, NULL); }
		if (a2_thrown) { fprintf(stdout, "uncaught %s\n", a2_tostr(a2_exc)); a2_thrown = 0; return; }
	}
	if (docClass && *docClass) {
		A2Val cls = a2_find(NULL, 0, docClass, 0), c = a2_has(cls, docClass) ? a2_get(cls, docClass) : a2_undef(), inst;
		if (c.t == A2_OBJ) inst = a2_construct(c, NULL, 0);
		if (a2_thrown) { fprintf(stdout, "uncaught %s\n", a2_tostr(a2_exc)); a2_thrown = 0; }
	}
}
