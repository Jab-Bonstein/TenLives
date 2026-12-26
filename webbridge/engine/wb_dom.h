/* WebBridge page model: HTML -> tree -> (scripts change it, wb_js.c) -> HTML 4 + CSS 1 that Internet Explorer 5 can draw.
 * wb_dom.c: tree + HTML parser   wb_css.c: style sheets cut down to what IE 5 knows and the page uses
 * wb_out.c: the tree written for IE 5.   All strings are UTF-8, NUL-terminated, malloc'd. */
#ifndef WB_DOM_H
#define WB_DOM_H
#include "../wb_sys.h"

typedef struct { char *p; size_t n, cap; } sbuf;
int sb_add(sbuf *b, const void *d, size_t n);
int sb_str(sbuf *b, const char *s);
int sb_ch(sbuf *b, int c);

enum { N_ELEMENT = 1, N_TEXT = 3, N_COMMENT = 8, N_DOC = 9, N_DOCTYPE = 10, N_FRAGMENT = 11 };
#include <stdint.h>
typedef struct attr { struct attr *next; const char *name; char *val; } attr;
typedef struct node {
    int type, refs;				/* refs: JavaScript wrappers pointing here */
    const char *tag;				/* interned, lower case (elements) */
    char *text;					/* text / comment */
    attr *attrs;
    struct node *parent, *first, *last, *prev, *next;
    struct node *content;			/* <template> contents / attached shadow root */
    int is_shadow, flags;
    void *aux;					/* wb_out.c: computed layout, only during out_page */
    void *js;					/* the wrapper object, while one is alive */
    int live;					/* a script holds its childNodes / children (1), attributes (2): lists that change with it */
    struct clsent { uint32_t h, off, len; } *cls; int ncls;	/* the class attribute taken apart (node_cc); ncls -1: not yet */
    uint64_t own;				/* a bit for the tag, the id and each class: most selectors are ruled out with it */
} node;
uint32_t str_hash(const char *s, size_t n);
#define HBIT(h) (1ull << ((uint32_t)(h) * 2654435761u >> 26))
void node_cc(node *n);
static inline const node *node_ready(const node *n) { if (n->ncls < 0) node_cc((node *)n); return n; }
#define NF_SCRIPT_DONE 1	/* script already run (or parser-inserted by innerHTML: never runs) */

const char *intern(const char *s, size_t n);	/* one copy per name: compare with == */
const char *intern_lc(const char *s, size_t n);
node *node_new(int type, const char *tag);
void node_free(node *n);			/* the subtree; nodes with refs are detached instead */
void node_remove(node *n);
void node_insert(node *parent, node *n, node *before);	/* before = 0: append */
const char *attr_get(const node *n, const char *interned);
const char *attr_gets(const node *n, const char *name);
void attr_set(node *n, const char *name, const char *val);
void attr_del(node *n, const char *name);
node *node_clone(const node *n, int deep);
node *node_next(const node *n, const node *root);	/* document order, 0 at the end */
int has_class_h(const node *n, const char *cls, size_t l, uint32_t h);
int has_class(const node *n, const char *cls, size_t l);
void node_text(const node *n, sbuf *out);

node *html_parse(const char *s, size_t n);		/* whole document */
void html_parse_into(node *parent, const char *s, size_t n);	/* innerHTML */
size_t ent_decode(const char *s, size_t n, char *out);	/* character references; out needs n + 1 bytes */
void html_serialize(const node *n, sbuf *out, int outer);	/* plain HTML (innerHTML / outerHTML) */
extern node *doc_find(node *doc, const char *tag);	/* first element with that tag */

/* ---- output */
struct css;
typedef struct { const char *base; struct css *css; int width, old; } outopt;	/* base: the page's own URL */
void out_page(node *doc, const outopt *o, sbuf *out);
void url_resolve(const char *base, const char *ref, sbuf *out);	/* absolute URL */
#endif
