/* JavaScript for pages that need it: QuickJS-ng (MIT) on WebBridge's own page tree. Runs in a forked child, so a script can
 * neither block nor crash the web for the others; its requests go through the main process (its connections, cookies and
 * cache). What the scripts made of the page comes back as HTML. The browser around the language -- events, timers, fetch,
 * custom elements, ... -- is engine/browser.js. */
#include <math.h>
#include "wb_css.h"
#include "quickjs.h"
#include "wb_js.h"
#define T(x) ({ static const char *t_; t_ ? t_ : (t_ = intern(x, sizeof x - 1)); })
extern const char wb_browser_js[]; extern const unsigned wb_browser_js_n;
static JSRuntime *rt; static JSContext *cx; static JSClassID cid; static node *doc; static JSValue global, proto_fn, hook_ins, hook_rem, hook_attr, hook_fetch, hook_text, hook_live = JS_UNDEFINED;
/* no single script may keep the page: after CAP ms of its own (waiting for the network not counted) it is stopped, the others go on */
enum { CAP = 5000 };
static long long capat, moved_on;	/* moved_on: when the network last brought something */
static int hooks; static long long t0, skipped, deadline; static jsio io; static char *page_url, *base_url;
static long long ms(void) { struct timeval t; gettimeofday(&t, 0); return (long long)t.tv_sec * 1000 + t.tv_usec / 1000; }
static long long vnow(void) { return ms() - t0 + skipped; }

/* ------------------------------------------------------------------ wrappers: one object per node, kept as long as the page */
static JSValue wrap(node *n) {
    if (!n) return JS_NULL; if (n->js) return JS_DupValue(cx, *(JSValue *)n->js);
    JSValue a[2] = { JS_NewInt32(cx, n->is_shadow ? 111 : n->type), n->tag ? JS_NewString(cx, n->tag) : JS_NULL }, p = JS_Call(cx, proto_fn, JS_UNDEFINED, 2, (JSValueConst *)a); JS_FreeValue(cx, a[1]);
    JSValue o = JS_NewObjectProtoClass(cx, p, cid); JS_FreeValue(cx, p); JS_SetOpaque(o, n); n->js = malloc(sizeof(JSValue)); *(JSValue *)n->js = JS_DupValue(cx, o); n->refs++; return o;
}
static node *un(JSValueConst v) { return JS_GetOpaque(v, cid); }
#define SELF node *n = un(this_val); if (!n) return JS_ThrowTypeError(cx, "Illegal invocation")
static int connected(const node *n) { for (; n; n = n->parent) { if (n->type == N_DOC) return 1; if (n->type == N_FRAGMENT) { if (!n->is_shadow || !n->aux) return 0; n = n->aux; return connected(n); } } return 0; }	/* a shadow root's ->aux: its host */
static node *root_of(node *n) { while (n->parent) n = n->parent; return n; }
static char *str(JSValueConst v) { const char *s = JS_ToCString(cx, v); char *r = strdup(s ? s : ""); if (s) JS_FreeCString(cx, s); return r; }

/* scripts, custom elements, pictures, ... entering or leaving the page: browser.js wants to know */
static int special(const node *k) { return k->type == N_ELEMENT && (strchr(k->tag, '-') || k->tag == T("script") || k->tag == T("link") || k->tag == T("img") || k->tag == T("iframe") || k->tag == T("style") || (k->js && attr_get(k, T("is")))); }
static node *deep_next(const node *n, const node *root) {	/* through shadow roots too */
    if (n->content && n->content->is_shadow && n->content->first) return n->content->first; if (n->first) return n->first;
    for (;;) { if (n == root) return 0; if (n->next) return n->next; node *p = n->parent; if (!p) return 0; if (p->type == N_FRAGMENT && p->is_shadow) { p = p->aux; if (!p) return 0; if (p->first) return p->first; n = p; } else n = p; }
}
static void tell(JSValue fn, node *top) {
    JSValue arr = JS_UNDEFINED; uint32_t c = 0; for (node *k = top; k; k = deep_next(k, top)) if (special(k)) { if (JS_IsUndefined(arr)) arr = JS_NewArray(cx); JS_SetPropertyUint32(cx, arr, c++, wrap(k)); }
    if (c) { JSValue r = JS_Call(cx, fn, JS_UNDEFINED, 1, (JSValueConst *)&arr); if (JS_IsException(r)) wbjs_error("insert"); JS_FreeValue(cx, r); JS_FreeValue(cx, arr); }
}
void wbjs_error(const char *where) { JSValue e = JS_GetException(cx); const char *s = JS_ToCString(cx, e); JSValue st = JS_GetPropertyStr(cx, e, "stack"); const char *t = JS_IsString(st) ? JS_ToCString(cx, st) : 0; if (io.log) io.log(where, s ? s : "?", t ? t : ""); if (s) JS_FreeCString(cx, s); if (t) JS_FreeCString(cx, t); JS_FreeValue(cx, st); JS_FreeValue(cx, e); }
static void live_list(node *n, int what, node *added, node *removed, node *next) {	/* keep the lists a script holds up to date */
    JSValue a[5] = { wrap(n), JS_NewInt32(cx, what), wrap(added), wrap(removed), wrap(next) }; JSValue r = JS_Call(cx, hook_live, JS_UNDEFINED, 5, (JSValueConst *)a); if (JS_IsException(r)) wbjs_error("list"); JS_FreeValue(cx, r); for (int i = 0; i < 5; i++) JS_FreeValue(cx, a[i]);
}
static JSValue j_live(JSContext *c, JSValueConst this_val, int argc, JSValueConst *a) {	/* (function) sets the hook; (node, bits) */
    if (JS_IsFunction(c, a[0])) { hook_live = JS_DupValue(c, a[0]); return JS_UNDEFINED; } node *n = JS_GetOpaque(a[0], cid); int b = 0; if (n && !JS_ToInt32(c, &b, a[1])) n->live |= b; return JS_UNDEFINED;
}
static void mutated(node *target, node *added, node *removed, node *prev, node *next) {
    if (target->live & 1) live_list(target, 1, added, removed, next);
    if (!(hooks & 2)) return; JSValue a[5] = { wrap(target), wrap(added), wrap(removed), wrap(prev), wrap(next) }; JSValue r = JS_Call(cx, hook_text, JS_UNDEFINED, 5, (JSValueConst *)a); if (JS_IsException(r)) wbjs_error("observer"); JS_FreeValue(cx, r); for (int i = 0; i < 5; i++) JS_FreeValue(cx, a[i]);
}
static void insert(node *p, node *c, node *before) {
    if (before == c) before = c->next;
    if (c->type == N_FRAGMENT && !c->is_shadow) { while (c->first) { node *k = c->first; node_remove(k); insert(p, k, before); } return; }
    for (node *a = p; a; a = a->parent) if (a == c) return;
    node *op = c->parent; if (op) { int was = connected(c); node *pr = c->prev, *nx = c->next; node_remove(c); mutated(op, 0, c, pr, nx); if (was) tell(hook_rem, c); }
    node_insert(p, c, before); mutated(p, c, 0, c->prev, c->next); if (connected(p)) tell(hook_ins, c);
}
static void removed(node *c) { node *p = c->parent; if (!p) return; int was = connected(p); node *pr = c->prev, *nx = c->next; node_remove(c); mutated(p, 0, c, pr, nx); if (was) tell(hook_rem, c); }

/* ------------------------------------------------------------------ Node */
static node *nx_el(node *k, int back) { while (k && k->type != N_ELEMENT) k = back ? k->prev : k->next; return k; }
static JSValue j_nav(JSContext *c, JSValueConst this_val, int m) {
    SELF; switch (m) {
    case 0: { node *p = n->parent; return wrap(p); } case 1: return wrap(n->first); case 2: return wrap(n->last); case 3: return wrap(n->next); case 4: return wrap(n->prev); case 5: return JS_NewInt32(c, n->type);
    case 7: return n->parent && n->parent->type == N_ELEMENT ? wrap(n->parent) : JS_NULL; case 8: return wrap(nx_el(n->first, 0)); case 9: return wrap(nx_el(n->last, 1)); case 10: return wrap(nx_el(n->next, 0)); case 11: return wrap(nx_el(n->prev, 1));
    case 12: { int i = 0; for (node *k = nx_el(n->first, 0); k; k = nx_el(k->next, 0)) i++; return JS_NewInt32(c, i); } case 13: return JS_NewBool(c, connected(n)); case 14: return n->tag ? JS_NewString(c, n->tag) : JS_NULL;
    case 15: { sbuf b = {0}; if (n->type == N_TEXT || n->type == N_COMMENT) return JS_NewString(c, n->text ? n->text : ""); if (n->type == N_DOC) return JS_NULL; node_text(n, &b); JSValue v = JS_NewStringLen(c, b.p ? b.p : "", b.n); free(b.p); return v; }
    case 16: return JS_NewString(c, n->text ? n->text : "");
    case 17: if (n->content && !n->content->is_shadow) return wrap(n->content); if (n->tag == T("template")) { n->content = node_new(N_FRAGMENT, 0); return wrap(n->content); } return JS_UNDEFINED;
    case 18: return n->content && n->content->is_shadow ? wrap(n->content) : JS_NULL; case 19: return n->is_shadow ? wrap(n->aux) : JS_NULL;
    case 20: case 21: { sbuf b = {0}; html_serialize(n, &b, m == 21); JSValue v = JS_NewStringLen(c, b.p ? b.p : "", b.n); free(b.p); return v; }
    } return JS_UNDEFINED;
}
static void clear_kids(node *n) { while (n->first) removed(n->first); }
static JSValue j_set(JSContext *c, JSValueConst this_val, JSValueConst v, int m) {
    SELF; char *s = JS_IsNull(v) ? strdup("") : str(v);
    if (n->type == N_TEXT || n->type == N_COMMENT) { free(n->text); n->text = s; if (hooks & 2) { JSValue a[2] = { wrap(n), JS_NewInt32(c, 1) }; JS_FreeValue(c, JS_Call(c, hook_text, JS_UNDEFINED, 1, (JSValueConst *)a)); JS_FreeValue(c, a[0]); } return JS_UNDEFINED; }
    if (m == 15) { clear_kids(n); if (*s) { node *t = node_new(N_TEXT, 0); t->text = s; s = 0; insert(n, t, 0); } }
    else if (m == 20) { node *to = n; if (n->tag == T("template")) { if (!n->content) n->content = node_new(N_FRAGMENT, 0); to = n->content; } clear_kids(to); node *f = node_new(N_FRAGMENT, 0); if (n->tag == T("style") || n->tag == T("script")) { node *t = node_new(N_TEXT, 0); t->text = strdup(s); node_insert(f, t, 0); } else html_parse_into(f, s, strlen(s)); insert(to, f, 0); }
    else if (m == 21 && n->parent) { node *f = node_new(N_FRAGMENT, 0); html_parse_into(f, s, strlen(s)); node *p = n->parent, *nx = n->next; removed(n); insert(p, f, nx); }
    free(s); return JS_UNDEFINED;
}
static JSValue j_tree(JSContext *c, JSValueConst this_val, int argc, JSValueConst *a, int m) {
    SELF; node *x = argc > 0 ? un(a[0]) : 0, *y = argc > 1 ? un(a[1]) : 0; if (n->tag == T("template") && n->content && !n->content->is_shadow && 0) n = n->content;
    switch (m) {
    case 0: if (!x) return JS_ThrowTypeError(c, "parameter 1 is not of type 'Node'"); insert(n, x, 0); return JS_DupValue(c, a[0]);
    case 1: if (!x) return JS_ThrowTypeError(c, "parameter 1 is not of type 'Node'"); insert(n, x, y && y->parent == n ? y : 0); return JS_DupValue(c, a[0]);
    case 2: if (!x || x->parent != n) return JS_ThrowTypeError(c, "The node to be removed is not a child of this node."); removed(x); return JS_DupValue(c, a[0]);
    case 3: if (!x || !y || y->parent != n) return JS_ThrowTypeError(c, "replaceChild: not a child"); { if (x == y) return JS_DupValue(c, a[1]); node *nx = y->next; if (nx == x) nx = x->next; removed(y); insert(n, x, nx); } return JS_DupValue(c, a[1]);
    case 4: return wrap(node_clone(n, argc > 0 && JS_ToBool(c, a[0]))); case 5: for (; x; x = x->parent) if (x == n) return JS_TRUE; return JS_FALSE;
    case 6: { JSValue r = JS_NewArray(c); uint32_t i = 0; int el = argc > 0 && JS_ToBool(c, a[0]); for (node *k = n->first; k; k = k->next) if (!el || k->type == N_ELEMENT) JS_SetPropertyUint32(c, r, i++, wrap(k)); return r; }
    case 7: removed(n); return JS_UNDEFINED; case 8: return wrap(root_of(n));
    case 9: { if (n->content && n->content->is_shadow) return wrap(n->content); node *s = node_new(N_FRAGMENT, 0); s->is_shadow = 1; s->aux = n; n->content = s; return wrap(s); }
    case 10: { if (!x || x == n) return JS_NewInt32(c, 0); for (node *k = x; k; k = k->parent) if (k == n) return JS_NewInt32(c, 20); for (node *k = n; k; k = k->parent) if (k == x) return JS_NewInt32(c, 10); if (root_of(x) != root_of(n)) return JS_NewInt32(c, 37); for (node *k = n; k; k = node_next(k, root_of(n))) if (k == x) return JS_NewInt32(c, 4); return JS_NewInt32(c, 2); }
    } return JS_UNDEFINED;
}
static JSValue j_attr(JSContext *c, JSValueConst this_val, int argc, JSValueConst *a, int m) {
    SELF; if (m == 5) { JSValue r = JS_NewArray(c); uint32_t i = 0; for (attr *t = n->attrs; t; t = t->next) JS_SetPropertyUint32(c, r, i++, JS_NewString(c, t->name)); return r; }
    if (argc < 1) return JS_UNDEFINED; char *k = str(a[0]); const char *old = attr_gets(n, k); JSValue r = JS_UNDEFINED;
    if (m == 0) r = old ? JS_NewString(c, old) : JS_NULL; else if (m == 1) r = JS_NewBool(c, old != 0);
    else if (m == 2 || m == 3) { JSValue ov = old ? JS_NewString(c, old) : JS_NULL; if (m == 2) { char *v = argc > 1 ? str(a[1]) : strdup("undefined"); attr_set(n, k, v); free(v); } else attr_del(n, k);
        if (n->live & 2) live_list(n, 2, 0, 0, 0);
        if ((hooks & 2) || strchr(n->tag ? n->tag : "", '-') || n->tag == T("script") || n->tag == T("img") || n->tag == T("link")) { JSValue b[4] = { JS_DupValue(c, this_val), JS_NewString(c, intern_lc(k, strlen(k))), JS_DupValue(c, ov), m == 2 ? JS_DupValue(c, a[1]) : JS_NULL }; JSValue z = JS_Call(c, hook_attr, JS_UNDEFINED, 4, (JSValueConst *)b); if (JS_IsException(z)) wbjs_error("attribute"); JS_FreeValue(c, z); for (int i = 0; i < 4; i++) JS_FreeValue(c, b[i]); } JS_FreeValue(c, ov); }
    free(k); return r;
}
static struct selc { struct selc *next; sel *s; char q[1]; } *selcache[256];
static sel *sel_of(const char *q) { uint32_t h = 5381; for (const char *p = q; *p; p++) h = h * 33 ^ (unsigned char)*p; struct selc **b = &selcache[h & 255]; for (struct selc *e = *b; e; e = e->next) if (!strcmp(e->q, q)) return e->s; size_t l = strlen(q); struct selc *e = malloc(sizeof *e + l); memcpy(e->q, q, l + 1); e->s = sel_parse(q, l); e->next = *b; *b = e; return e->s; }
static JSValue j_query(JSContext *c, JSValueConst this_val, int argc, JSValueConst *a, int m) {	/* 0 first 1 all 2 matches 3 closest 4 id 5 tag 6 class */
    SELF; if (argc < 1) return JS_NULL; char *q = str(a[0]); JSValue r = JS_NULL;
    if (m == 4) { for (node *k = n; k && *q; k = node_next(k, n)) if (k->type == N_ELEMENT) { const char *v = attr_get(k, T("id")); if (v && !strcmp(v, q)) { r = wrap(k); break; } } free(q); return r; }
    if (m == 5 || m == 6) { r = JS_NewArray(c); uint32_t i = 0; const char *tg = m == 5 ? intern_lc(q, strlen(q)) : 0; int all = !strcmp(q, "*"); for (node *k = node_next(n, n); k; k = node_next(k, n)) { if (k->type != N_ELEMENT) continue; int ok = m == 5 ? all || k->tag == tg : 1; if (m == 6) for (const char *p = q; *p && ok; ) { while (wb_isspace((unsigned char)*p)) p++; const char *e = p; while (*e && !wb_isspace((unsigned char)*e)) e++; if (e > p && !has_class(k, p, (size_t)(e - p))) ok = 0; p = e; } if (ok) JS_SetPropertyUint32(c, r, i++, wrap(k)); } free(q); return r; }
    sel *s = sel_of(q); if (m == 1) r = JS_NewArray(c); else if (m == 2) r = JS_FALSE; free(q); if (!s) return r;
    if (m == 2) return JS_NewBool(c, n->type == N_ELEMENT && sel_match(s, n, 0, 0)); if (m == 3) { for (node *k = n; k && k->type == N_ELEMENT; k = k->parent) if (sel_match(s, k, 0, 0)) return wrap(k); return JS_NULL; }
    uint32_t i = 0; for (node *k = node_next(n, n); k; k = node_next(k, n)) if (k->type == N_ELEMENT && sel_match(s, k, n->type == N_DOC ? 0 : n, 0)) { if (!m) return wrap(k); JS_SetPropertyUint32(c, r, i++, wrap(k)); } return r;
}
#define G(name, m) JS_CGETSET_MAGIC_DEF(name, j_nav, 0, m)
static const JSCFunctionListEntry f_node[] = { G("parentNode", 0), G("firstChild", 1), G("lastChild", 2), G("nextSibling", 3), G("previousSibling", 4), G("nodeType", 5), G("parentElement", 7), G("isConnected", 13), JS_CGETSET_MAGIC_DEF("textContent", j_nav, j_set, 15), JS_CGETSET_MAGIC_DEF("__wb_data", j_nav, j_set, 16), G("__wb_tag", 14),
    JS_CFUNC_MAGIC_DEF("appendChild", 1, j_tree, 0), JS_CFUNC_MAGIC_DEF("insertBefore", 2, j_tree, 1), JS_CFUNC_MAGIC_DEF("removeChild", 1, j_tree, 2), JS_CFUNC_MAGIC_DEF("replaceChild", 2, j_tree, 3), JS_CFUNC_MAGIC_DEF("__wb_clone", 1, j_tree, 4), JS_CFUNC_MAGIC_DEF("contains", 1, j_tree, 5), JS_CFUNC_MAGIC_DEF("__wb_kids", 1, j_tree, 6), JS_CFUNC_MAGIC_DEF("__wb_remove", 0, j_tree, 7), JS_CFUNC_MAGIC_DEF("__wb_root", 0, j_tree, 8), JS_CFUNC_MAGIC_DEF("compareDocumentPosition", 1, j_tree, 10) };
static const JSCFunctionListEntry f_parent[] = { G("firstElementChild", 8), G("lastElementChild", 9), G("childElementCount", 12), JS_CFUNC_MAGIC_DEF("querySelector", 1, j_query, 0), JS_CFUNC_MAGIC_DEF("__wb_qsa", 1, j_query, 1), JS_CFUNC_MAGIC_DEF("getElementById", 1, j_query, 4), JS_CFUNC_MAGIC_DEF("__wb_bytag", 1, j_query, 5), JS_CFUNC_MAGIC_DEF("__wb_bycls", 1, j_query, 6), JS_CGETSET_MAGIC_DEF("innerHTML", j_nav, j_set, 20) };
static const JSCFunctionListEntry f_elem[] = { G("nextElementSibling", 10), G("previousElementSibling", 11), G("__wb_content", 17), G("__wb_shadow", 18), JS_CGETSET_MAGIC_DEF("outerHTML", j_nav, j_set, 21), JS_CFUNC_MAGIC_DEF("__wb_attach", 0, j_tree, 9), JS_CFUNC_MAGIC_DEF("matches", 1, j_query, 2), JS_CFUNC_MAGIC_DEF("closest", 1, j_query, 3),
    JS_CFUNC_MAGIC_DEF("getAttribute", 1, j_attr, 0), JS_CFUNC_MAGIC_DEF("hasAttribute", 1, j_attr, 1), JS_CFUNC_MAGIC_DEF("setAttribute", 2, j_attr, 2), JS_CFUNC_MAGIC_DEF("removeAttribute", 1, j_attr, 3), JS_CFUNC_MAGIC_DEF("getAttributeNames", 0, j_attr, 5) };
static const JSCFunctionListEntry f_shadow[] = { G("host", 19) };

/* ------------------------------------------------------------------ timers (a page's pauses are skipped, not waited for) */
typedef struct tmr { struct tmr *next; int id, runs; long long due; int every; JSValue fn; } tmr; static tmr *timers; static int tmr_id;
static JSValue j_timer(JSContext *c, JSValueConst this_val, int argc, JSValueConst *a, int m) {
    if (m == 1) { int id = 0; if (argc) JS_ToInt32(c, &id, a[0]); for (tmr **t = &timers; *t; t = &(*t)->next) if ((*t)->id == id) { tmr *x = *t; *t = x->next; JS_FreeValue(c, x->fn); free(x); break; } return JS_UNDEFINED; }
    double d = 0; if (argc > 1) JS_ToFloat64(c, &d, a[1]); if (!(d > 0)) d = 0; if (d > 1e9) d = 1e9; tmr *t = calloc(1, sizeof *t); t->id = ++tmr_id; t->due = vnow() + (long long)d; t->every = m == 2 ? (d < 10 ? 10 : (int)d) : 0; t->fn = JS_DupValue(c, a[0]); tmr **p = &timers; while (*p && (*p)->due <= t->due) p = &(*p)->next; t->next = *p; *p = t; return JS_NewInt32(c, t->id);
}

static void mod_ahead(JSContext *c, const char *url, const char *s);
/* ------------------------------------------------------------------ helpers browser.js calls (the object `__c`) */
static int sync_(const char *u, jsresp *r) { long long t = ms(); int e = io.sync(u, r); moved_on = ms(); if (capat) capat += ms() - t; return e; }
extern int mkdir(const char *, unsigned short);
/* Compiled scripts are kept on the disk (CODE_DIR), by what is in them: the 4 MB of a search page took as long to compile, every time, as to run. */
#ifndef CODE_DIR
#define CODE_DIR "/private/var/tmp/webbridge-code"
#endif
static struct { char name[90]; uint8_t *d; size_t n; } code_new[80]; static int ncode; static long long code_ms; static int code_hit, code_miss; long long wbjs_code_ms(int *h, int *m) { *h = code_hit; *m = code_miss; return code_ms; }
static JSValue code_get(JSContext *c, const char *s, size_t n, const char *file) {	/* a script, compiled and not yet run */
    if (n < 4000) return JS_Eval(c, s, n, file, JS_EVAL_TYPE_GLOBAL | JS_EVAL_FLAG_COMPILE_ONLY); long long at = ms(); uint32_t a = 2166136261u, b = 5381; for (size_t i = 0; i < n; i++) { a = (a ^ (unsigned char)s[i]) * 16777619u; b = b * 33 + (unsigned char)s[i]; }
    char name[90]; snprintf(name, sizeof name, CODE_DIR "/1_%08x%08x_%lx", (unsigned)a, (unsigned)b, (unsigned long)n); int fd = open(name, O_RDONLY, 0);
    if (fd >= 0) { long z = (long)lseek(fd, 0, SEEK_END); lseek(fd, 0, SEEK_SET); uint8_t *d = z > 0 ? malloc((size_t)z) : 0; long k = 0, g; while (d && k < z && (g = read(fd, d + k, (size_t)(z - k))) > 0) k += g; close(fd); if (d && k == z) { JSValue v = JS_ReadObject(c, d, (size_t)z, JS_READ_OBJ_BYTECODE); free(d); if (!JS_IsException(v)) { code_hit++; code_ms += ms() - at; return v; } JS_FreeValue(c, JS_GetException(c)); } else free(d); }
    JSValue v = JS_Eval(c, s, n, file, JS_EVAL_TYPE_GLOBAL | JS_EVAL_FLAG_COMPILE_ONLY); code_miss++;
    if (!JS_IsException(v) && ncode < 80 && !strstr(s, "$injector")) {	/* (Angular reads its functions' source) */ size_t bn = 0; uint8_t *bc = JS_WriteObject(c, &bn, v, JS_WRITE_OBJ_BYTECODE | JS_WRITE_OBJ_STRIP_SOURCE); if (bc) { uint8_t *d = malloc(bn); if (d) { memcpy(d, bc, bn); strcpy(code_new[ncode].name, name); code_new[ncode].d = d; code_new[ncode++].n = bn; } js_free(c, bc); } else JS_FreeValue(c, JS_GetException(c)); }
    code_ms += ms() - at; return v;
}
void wbjs_code_keep(void) {	/* once the page is handed over */
    if (!ncode) return; mkdir(CODE_DIR, 0700); for (int i = 0; i < ncode; i++) { char t[110]; snprintf(t, sizeof t, "%s.%d", code_new[i].name, (int)getpid()); int fd = open(t, O_WRONLY | O_CREAT | O_TRUNC, 0600); if (fd < 0) return; size_t k = 0; long g; while (k < code_new[i].n && (g = write(fd, code_new[i].d + k, code_new[i].n - k)) > 0) k += (size_t)g; close(fd); if (k == code_new[i].n) rename(t, code_new[i].name); else unlink(t); }
}
static JSValue j_misc(JSContext *c, JSValueConst this_val, int argc, JSValueConst *a, int m) {
    switch (m) {
    case 0: { char *s = str(a[0]); node *n = node_new(N_ELEMENT, intern_lc(s, strlen(s))); free(s); if (n->tag == T("template")) n->content = node_new(N_FRAGMENT, 0); return wrap(n); }
    case 1: case 2: { node *n = node_new(m == 1 ? N_TEXT : N_COMMENT, 0); n->text = str(a[0]); return wrap(n); } case 3: return wrap(node_new(N_FRAGMENT, 0)); case 4: { node *d = node_new(N_DOC, 0); return wrap(d); }
    case 5: { int h = 0; JS_ToInt32(c, &h, a[0]); hooks = h; return JS_UNDEFINED; } case 6: return JS_NewFloat64(c, (double)vnow());
    case 7: { int id = 0; JS_ToInt32(c, &id, a[0]); char *me = str(a[1]), *u = str(a[2]), *h = str(a[3]); size_t bn = 0; const char *b = 0; uint8_t *ab = 0; if (argc > 4 && !JS_IsNull(a[4]) && !JS_IsUndefined(a[4])) { ab = JS_GetArrayBuffer(c, &bn, a[4]); if (!ab) { JS_FreeValue(c, JS_GetException(c)); b = JS_ToCStringLen(c, &bn, a[4]); } } int e = io.start(id, me, u, h, ab ? (char *)ab : b, bn, b || ab); if (b) JS_FreeCString(c, b); free(me); free(u); free(h); return JS_NewInt32(c, e); }
    case 8: { char *u = str(a[0]); jsresp r; int e = sync_(u, &r); free(u); if (e) return JS_NULL; JSValue o = JS_NewObject(c); JS_SetPropertyStr(c, o, "status", JS_NewInt32(c, r.status)); JS_SetPropertyStr(c, o, "url", JS_NewString(c, r.url)); JS_SetPropertyStr(c, o, "headers", JS_NewString(c, r.headers)); JS_SetPropertyStr(c, o, "text", JS_NewStringLen(c, r.body, r.n)); io.done(&r); return o; }
    case 9: { char *s = io.cookies(argc > 0 && !JS_IsUndefined(a[0]) ? str(a[0]) : 0); JSValue v = JS_NewString(c, s ? s : ""); free(s); return v; }
    case 10: { size_t n; const char *s = JS_ToCStringLen(c, &n, a[0]); char *f = str(a[1]); if (!s) return JS_EXCEPTION; long long oc = capat; if (!oc) capat = ms() + CAP; JSValue v = code_get(c, s, n, f); if (!JS_IsException(v)) v = JS_EvalFunction(c, v); if (!oc) capat = 0; JS_FreeCString(c, s); if (JS_IsException(v)) { wbjs_error(f); free(f); return JS_FALSE; } JS_FreeValue(c, v); free(f); return JS_TRUE; }
    case 11: { size_t n; const char *s = JS_ToCStringLen(c, &n, a[0]); char *f = str(a[1]); if (!s) return JS_EXCEPTION; mod_ahead(c, f, s); JSValue v = JS_Eval(c, s, n, f, JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY); JS_FreeCString(c, s); if (JS_IsException(v)) { wbjs_error(f); free(f); return JS_NULL; } JSModuleDef *md = JS_VALUE_GET_PTR(v); JSValue mt = JS_GetImportMeta(c, md); JS_SetPropertyStr(c, mt, "url", JS_NewString(c, f)); JS_FreeValue(c, mt); v = JS_EvalFunction(c, v); if (JS_IsException(v)) { wbjs_error(f); free(f); return JS_NULL; } free(f); return v; }
    case 12: { char *b = str(a[0]), *r = str(a[1]); sbuf o = {0}; url_resolve(b, r, &o); JSValue v = JS_NewStringLen(c, o.p ? o.p : "", o.n); free(o.p); free(b); free(r); return v; }
    case 13: { char *s = str(a[0]); io.log("console", s, ""); free(s); return JS_UNDEFINED; } case 14: { char *u = str(a[0]), *b = argc > 1 && !JS_IsNull(a[1]) && !JS_IsUndefined(a[1]) ? str(a[1]) : 0; io.navigate(u, b); return JS_UNDEFINED; }
    case 15: { size_t n; const char *s = JS_ToCStringLen(c, &n, a[0]); if (!s) return JS_EXCEPTION; JSValue v = JS_NewArrayBufferCopy(c, (const uint8_t *)s, n); JS_FreeCString(c, s); return v; }
    case 16: { size_t n, of = 0, l = 0; JSValue bf = JS_UNDEFINED; uint8_t *p = JS_GetArrayBuffer(c, &n, a[0]); if (!p) { JS_FreeValue(c, JS_GetException(c)); size_t bpe; bf = JS_GetTypedArrayBuffer(c, a[0], &of, &l, &bpe); if (JS_IsException(bf)) { JS_FreeValue(c, JS_GetException(c)); return JS_NewString(c, ""); } p = JS_GetArrayBuffer(c, &n, bf); if (!p) { JS_FreeValue(c, JS_GetException(c)); JS_FreeValue(c, bf); return JS_NewString(c, ""); } p += of; n = l; } if (n > 3 && p[0] == 0xef && p[1] == 0xbb && p[2] == 0xbf) { p += 3; n -= 3; } JSValue v = JS_NewStringLen(c, (char *)p, n); JS_FreeValue(c, bf); return v; }
    case 17: { size_t n, of = 0, l = 0, bpe; JSValue bf = JS_GetTypedArrayBuffer(c, a[0], &of, &l, &bpe); if (JS_IsException(bf)) return JS_EXCEPTION; uint8_t *p = JS_GetArrayBuffer(c, &n, bf); if (p) io.random(p + of, l); JS_FreeValue(c, bf); return JS_DupValue(c, a[0]); }
    case 20: { long long oc = capat; if (!oc) capat = ms() + CAP; JSValue v = JS_Call(c, a[0], a[1], 1, a + 2); int cut = !oc && ms() > capat; if (!oc) capat = 0; if (JS_IsException(v) && cut && ms() < deadline) { wbjs_error("listener"); return JS_UNDEFINED; } return v; }
    case 19: { const char *t = JS_ToCString(c, a[0]); if (t && *t) css_defined(t); JS_FreeCString(c, t); return JS_UNDEFINED; }
    case 18: { node *n = un(a[0]); if (!n) return JS_FALSE; int was = n->flags & NF_SCRIPT_DONE; if (argc > 1 && JS_ToBool(c, a[1])) { n->flags &= ~NF_SCRIPT_DONE; return JS_TRUE; } n->flags |= NF_SCRIPT_DONE; return JS_NewBool(c, !was); }
    } return JS_UNDEFINED;
}
#define F(name, n, m) JS_CFUNC_MAGIC_DEF(name, n, j_misc, m)
static const JSCFunctionListEntry f_misc[] = { F("el", 1, 0), F("text", 1, 1), F("comment", 1, 2), F("frag", 0, 3), F("doc", 0, 4), F("hooks", 1, 5), F("now", 0, 6), F("fetch", 5, 7), F("sync", 1, 8), F("cookie", 1, 9), F("run", 2, 10), F("module", 2, 11), F("resolve", 2, 12), F("log", 1, 13), F("go", 2, 14), F("bytes", 1, 15), F("utf8", 1, 16), F("random", 1, 17), F("claim", 2, 18), F("defined", 1, 19), F("guard", 3, 20),
    JS_CFUNC_MAGIC_DEF("setTimeout", 2, j_timer, 0), JS_CFUNC_MAGIC_DEF("clearTimeout", 1, j_timer, 1), JS_CFUNC_MAGIC_DEF("setInterval", 2, j_timer, 2) };
static JSValue j_install(JSContext *c, JSValueConst this_val, int argc, JSValueConst *a) {	/* (Node, parent-node protos..., Element, ShadowRoot) prototypes and hooks */
    #define PUT(i, l) JS_SetPropertyFunctionList(c, a[i], l, sizeof l / sizeof *l)
    PUT(0, f_node); PUT(1, f_parent); PUT(2, f_parent); PUT(3, f_parent); PUT(1, f_elem); PUT(4, f_shadow); proto_fn = JS_DupValue(c, a[5]); hook_ins = JS_DupValue(c, a[6]); hook_rem = JS_DupValue(c, a[7]); hook_attr = JS_DupValue(c, a[8]); hook_text = JS_DupValue(c, a[9]); hook_fetch = JS_DupValue(c, a[10]); return JS_UNDEFINED;
}

/* ------------------------------------------------------------------ modules */
static char *mod_norm(JSContext *c, const char *base, const char *name, void *o) {	/* import maps are browser.js's */
    JSValue f = JS_GetPropertyStr(c, global, "__wb_importmap"), a[2] = { JS_NewString(c, name), JS_NewString(c, base) }, r = JS_Call(c, f, JS_UNDEFINED, 2, (JSValueConst *)a); JS_FreeValue(c, f); JS_FreeValue(c, a[0]); JS_FreeValue(c, a[1]); const char *s = JS_ToCString(c, r); char *z = s ? js_strdup(c, s) : js_strdup(c, name); if (s) JS_FreeCString(c, s); JS_FreeValue(c, r); return z;
}
/* everything a module imports, asked for at once: they are loaded one after the other, each worth a trip to the server */
static void mod_ahead(JSContext *c, const char *url, const char *s) {
    static unsigned seen[4096]; for (const char *p = s; (p = strpbrk(p, "fi")); p++) {
        const char *q; if (!strncmp(p, "from", 4)) q = p + 4; else if (!strncmp(p, "import", 6)) q = p + 6; else continue; if (p > s && ((p[-1] >= 'a' && p[-1] <= 'z') || (p[-1] >= 'A' && p[-1] <= 'Z') || (p[-1] >= '0' && p[-1] <= '9') || p[-1] == '_' || p[-1] == '$' || p[-1] == '.')) continue;
        while (*q == ' ' || *q == '\n') q++; if (*q != '"' && *q != '\'') continue; char m = *q++; const char *e = q; while (*e && *e != m && *e != '\n' && e - q < 500) e++; if (*e != m || e == q) continue;
        char *n = malloc((size_t)(e - q) + 1); memcpy(n, q, (size_t)(e - q)); n[e - q] = 0; char *u = mod_norm(c, url, n, 0); free(n); unsigned h = 5381; for (const char *z = u; *z; z++) h = h * 33 ^ (unsigned char)*z; h |= 1; if (!strncmp(u, "http", 4) && seen[h % 4096] != h) { seen[h % 4096] = h; io.start(-1, "GET", u, "X-Kind: script\r\n", 0, 0, 0); } js_free(c, u); p = e; }
}
static JSModuleDef *mod_load(JSContext *c, const char *url, void *o) {
    jsresp r; if (sync_(url, &r) || r.status != 200) { JS_ThrowReferenceError(c, "could not load module '%s'", url); return 0; } mod_ahead(c, url, r.body);
    JSValue v = JS_Eval(c, r.body, r.n, url, JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY); io.done(&r); if (JS_IsException(v)) return 0; JSModuleDef *m = JS_VALUE_GET_PTR(v); JSValue mt = JS_GetImportMeta(c, m); JS_SetPropertyStr(c, mt, "url", JS_NewString(c, url)); JS_FreeValue(c, mt); JS_FreeValue(c, v); return m;
}
static int stop_now(JSRuntime *r, void *o) { return ms() > deadline; }
#ifndef __i386__
/* WB_PROF=file: where page scripts spend their time, sampled at every interrupt check (host only) */
static struct { char k[150]; int n; } prof[4000]; static int nprof, prof_on = -1, prof_in;
static void prof_add(const char *k, size_t n) { if (n > 149) n = 149; for (int i = 0; i < nprof; i++) if (!strncmp(prof[i].k, k, n) && !prof[i].k[n]) { prof[i].n++; return; } if (nprof < 4000) { memcpy(prof[nprof].k, k, n); prof[nprof].k[n] = 0; prof[nprof++].n = 1; } }
static void prof_hit(JSContext *c) { if (prof_on < 0) prof_on = getenv("WB_PROF") != 0; if (!prof_on || prof_in) return; static long long last; if (ms() - last < 2) return; last = ms(); prof_in = 1; long long d = deadline, ca = capat; deadline = 1LL << 60; capat = 0; JSValue v = JS_Eval(c, "new Error().stack", 17, "p", JS_EVAL_TYPE_GLOBAL); const char *t = JS_IsException(v) ? 0 : JS_ToCString(c, v); if (t) { int k = 0; char seen[8][150]; int ns = 0; for (const char *q = t; *q && k < 12; ) { const char *e = strchr(q, '\n'); if (!e) e = q + strlen(q); if (!strstr(q, "<eval> (p") || strstr(q, "<eval> (p") > e) { char l[150]; size_t n = (size_t)(e - q) > 140 ? 140 : (size_t)(e - q); snprintf(l, sizeof l, "%s%.*s", k ? "in " : "AT ", (int)n, q); prof_add(l, strlen(l)); k++; } q = *e ? e + 1 : e; } (void)seen; (void)ns; JS_FreeCString(c, t); } JS_FreeValue(c, v); deadline = d; capat = ca; prof_in = 0; }
void wbjs_prof(void) { const char *f = getenv("WB_PROF"); if (!f || !nprof) return; FILE *o = fopen(f, "w"); if (!o) return; for (int i = 0; i < nprof; i++) fprintf(o, "%d %s\n", prof[i].n, prof[i].k); fclose(o); }
#else
#define prof_hit(c) (void)0
#define wbjs_prof() (void)0
#endif
static int stop_cb(JSContext *c, void *o) { prof_hit(c); long long t = ms(); return t > deadline || (capat && t > capat); }

void wbjs_response(int id, const jsresp *r) {	/* an answer for fetch() / XMLHttpRequest */
    JSValue a[5] = { JS_NewInt32(cx, id), JS_NewInt32(cx, r ? r->status : 0), JS_NewString(cx, r ? r->url : ""), JS_NewString(cx, r ? r->headers : ""), r ? JS_NewArrayBufferCopy(cx, (const uint8_t *)r->body, r->n) : JS_NULL }; JSValue v = JS_Call(cx, hook_fetch, JS_UNDEFINED, 5, (JSValueConst *)a); if (JS_IsException(v)) wbjs_error("fetch"); JS_FreeValue(cx, v); for (int i = 0; i < 5; i++) JS_FreeValue(cx, a[i]);
}
static void jobs(void) { JSContext *c; int k = 0; while (ms() < deadline) { capat = ms() + CAP; int e = JS_ExecutePendingJob(rt, &c); capat = 0; if (e == 0) break; if (e < 0) wbjs_error("promise"); if (++k > 2000000) break; } }
/* letters a reader would see; enough of them and the page is worth showing */
static int letters(const node *d) {
    int n = 0; for (const node *k = d; k; ) {
        if (k->type == N_ELEMENT && (!strcmp(k->tag, "script") || !strcmp(k->tag, "style") || !strcmp(k->tag, "noscript") || !strcmp(k->tag, "template") || !strcmp(k->tag, "head"))) { const node *q = k; while (q && q != d && !q->next) q = q->parent; if (!q || q == d) break; k = q->next; continue; }
        if (k->type == N_TEXT && k->text) for (const char *p = k->text; *p; p++) if ((unsigned char)*p > ' ') n++;
        if (k->content && k->content->is_shadow) n += letters(k->content); k = node_next(k, d);
    } return n;
}
/* Only answers from the network are missing. A page that has its text and got no more for a while is shown without them: archive.org's
 * counters take 12 s, trackers never answer. An empty page waits to the end. */
static long long asked, grew; static int grown, on_way;	/* on_way: the last poll had answers outstanding */
static void go_on(void) { grew = ms(); asked = 0; }	/* something was started: give it time again */
static int pics(const node *d) { int n = 0; for (const node *k = d; k; k = node_next(k, d)) { if (k->type == N_ELEMENT && (k->tag == T("img") || k->tag == T("svg"))) n++; if (k->content && k->content->is_shadow) n += pics(k->content); } return n; }
static int Q1 = 1500, Q2 = 3500;	/* how long a page with much / some text must have been quiet */
static int good_enough(void) {
#ifndef CHEETAH
    { static int env; if (!env) { env = 1; const char *v = getenv("WB_QUIET"); if (v) sscanf(v, "%d,%d", &Q1, &Q2); } }	/* tests */
#endif
    long long t = ms(); if (t - t0 < 1200 || t - asked < 250) return 0;
    asked = t; int k = letters(doc) + 20 * pics(doc); if (k > grown + grown / 20 + 20 || !grew) { { char st[90]; snprintf(st, sizeof st, "%d -> %d after %lld ms", grown, k, t - t0); io.log("grew", st, ""); } grown = k; grew = t; } long long q = t - grew; if (on_way) { long long w = t - moved_on; if (q < 8000 && w < q) q = w; q = q * 3 / 5; }	/* something is still coming: count from the last that came */
    return (grown >= 1200 && q > Q1) || (grown >= 400 && q > Q2) || (t - moved_on > 9000 && t - grew > 9000) || (grown >= 400 && t - t0 > 16000);
}
int wbjs_good(void) { on_way = 1; return good_enough(); }
/* turn the page's clock until nothing more happens (or time is up) */
static void loop(long long vmax) {
    while (ms() < deadline && !io.leaving()) {
        if (good_enough()) break; jobs(); int busy = io.poll(0); on_way = busy != 0; if (!moved_on) moved_on = ms(); if (busy < 0) { moved_on = ms(); continue; } tmr *t = timers;
        if (t && t->due <= vnow()) { timers = t->next; if (t->every && ++t->runs < 60) { t->due = vnow() + t->every; tmr **p = &timers; while (*p && (*p)->due <= t->due) p = &(*p)->next; t->next = *p; *p = t; } JSValue f = JS_DupValue(cx, t->fn); if (!t->every || t->runs >= 60) { JS_FreeValue(cx, t->fn); free(t); } capat = ms() + CAP; JSValue r = JS_Call(cx, f, JS_UNDEFINED, 0, 0); capat = 0; if (JS_IsException(r)) wbjs_error("timer"); JS_FreeValue(cx, r); JS_FreeValue(cx, f); continue; }
        if (busy) { long long w = t ? t->due - vnow() : 100; if (w > 100) w = 100; if (w < 1) w = 1; io.poll((int)w); continue; }
        if (!t || t->due > vmax) break; skipped += t->due - vnow();	/* nothing under way: on to the next timer */
    }
    jobs();
}
/* ------------------------------------------------------------------ the page */
static JSValue call(const char *name) { JSValue f = JS_GetPropertyStr(cx, global, name), r = JS_Call(cx, f, JS_UNDEFINED, 0, 0); if (JS_IsException(r)) wbjs_error(name); JS_FreeValue(cx, f); return r; }
static void shadows(node *top) { for (node *k = top; k; k = node_next(k, top)) if (k->content && k->content->is_shadow) { k->content->aux = k; k->content->js = 0; shadows(k->content); } }
static uint8_t *warm; static size_t warmn;	/* browser.js, compiled */
static uint8_t *browser_code(JSContext *c, size_t *n) {
    JSValue r = JS_Eval(c, wb_browser_js, wb_browser_js_n, "browser.js", JS_EVAL_TYPE_GLOBAL | JS_EVAL_FLAG_COMPILE_ONLY); if (JS_IsException(r)) return 0;
    uint8_t *b = JS_WriteObject(c, n, r, JS_WRITE_OBJ_BYTECODE | JS_WRITE_OBJ_STRIP_SOURCE); JS_FreeValue(c, r); return b;
}
/* In a helper, so that what the compiler used does not stay with us. No answer: every page compiles it itself, as before. */
void wbjs_warm(void) {
    int pp[2]; if (warm || pipe(pp)) return; pid_t p = fork(); if (p < 0) { close(pp[0]); close(pp[1]); return; }
    if (!p) { close(pp[0]); JSRuntime *r = JS_NewRuntime(); JSContext *c = r ? JS_NewContext(r) : 0; size_t n = 0, k = 0; if (r) JS_SetMaxStackSize(r, 0); uint8_t *b = c ? browser_code(c, &n) : 0; uint32_t h = (uint32_t)n; if (b && write(pp[1], &h, 4) == 4) while (k < n) { long g = write(pp[1], b + k, n - k); if (g <= 0) break; k += (size_t)g; } _exit(0); }
    close(pp[1]); uint32_t h = 0; size_t k = 0; fd_set fs; FD_ZERO(&fs); FD_SET(pp[0], &fs); struct timeval tv = { 5, 0 };	/* a helper that hangs must not keep the web from starting */
    if (select(pp[0] + 1, &fs, 0, 0, &tv) == 1 && read(pp[0], &h, 4) == 4 && h > 0 && h < 8u << 20 && (warm = malloc(h))) { while (k < h) { long g = read(pp[0], warm + k, h - k); if (g <= 0) break; k += (size_t)g; } if (k == h) warmn = h; else { free(warm); warm = 0; } } close(pp[0]);
}
static void stage(const char *w) { char st[60]; extern long wb_cpu_ms(void); snprintf(st, sizeof st, "%lld ms, %ld ms of work", ms() - t0, wb_cpu_ms()); io.log(w, st, ""); }
int wbjs_run(node *d, const char *url, const char *base, const jsio *i, int max_ms) {
    io = *i; doc = d; page_url = strdup(url); base_url = strdup(base); t0 = ms(); deadline = t0 + max_ms; shadows(d);
    rt = JS_NewRuntime();
#ifdef CHEETAH
    JS_SetMemoryLimit(rt, 112u << 20);	/* the kernel there uses 1 GB, and scripts of 320 MB filled the swap space: lookupd died, everything stood still (Dec 22) */
#else
    JS_SetMemoryLimit(rt, 320u << 20);
#endif
     JS_SetMaxStackSize(rt, 7u << 20); JS_SetGCThreshold(rt, 48u << 20); cx = JS_NewContext(rt); JS_SetInterruptHandler(rt, stop_cb, 0); JS_SetModuleLoaderFunc(rt, mod_norm, mod_load, 0); (void)stop_now;
    JSClassDef cd = { "Node" }; JS_NewClassID(rt, &cid); JS_NewClass(rt, cid, &cd); global = JS_GetGlobalObject(cx);
    JSValue c = JS_NewObject(cx); JS_SetPropertyFunctionList(cx, c, f_misc, sizeof f_misc / sizeof *f_misc); { extern int wb_win_w, wb_view_h; JS_SetPropertyStr(cx, c, "vw", JS_NewInt32(cx, wb_win_w)); JS_SetPropertyStr(cx, c, "vh", JS_NewInt32(cx, wb_view_h)); } JS_SetPropertyStr(cx, c, "install", JS_NewCFunction(cx, j_install, "install", 11)); JS_SetPropertyStr(cx, c, "live", JS_NewCFunction(cx, j_live, "live", 2)); JS_SetPropertyStr(cx, c, "url", JS_NewString(cx, url)); JS_SetPropertyStr(cx, c, "base", JS_NewString(cx, base)); JS_SetPropertyStr(cx, global, "__c", c);
    /* written out and read back without its source: what the browser itself provides prints as "[native code]", as it should */
    size_t bn = 0; uint8_t *bc = warm ? 0 : browser_code(cx, &bn); JSValue r = warm || bc ? JS_ReadObject(cx, warm ? warm : bc, warm ? warmn : bn, JS_READ_OBJ_BYTECODE) : JS_EXCEPTION; if (bc) js_free(cx, bc); if (!JS_IsException(r)) r = JS_EvalFunction(cx, r); if (JS_IsException(r)) { wbjs_error("browser.js"); return -1; } JS_FreeValue(cx, r);
    stage("[1] browser.js ready"); JSValue f = JS_GetPropertyStr(cx, global, "__wb_start"), w = wrap(d); r = JS_Call(cx, f, JS_UNDEFINED, 1, (JSValueConst *)&w); if (JS_IsException(r)) wbjs_error("start"); JS_FreeValue(cx, r); JS_FreeValue(cx, f); JS_FreeValue(cx, w);
    stage("[2] page's own scripts ran"); loop(vnow() + 1500); stage("[3] first loop over"); JS_FreeValue(cx, call("__wb_loaded")); stage("[4] loaded"); go_on(); loop(vnow() + 6000); { char st[90]; snprintf(st, sizeof st, "%d letters, %lld ms; quiet for %lld, last answer %lld ms ago%s", grown, ms() - t0, ms() - grew, ms() - moved_on, on_way ? ", answers outstanding" : ""); io.log("done", st, ""); } JS_FreeValue(cx, call("__wb_finish")); wbjs_prof(); return 0;
}
