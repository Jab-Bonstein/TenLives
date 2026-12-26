#ifndef WB_JS_H
#define WB_JS_H
#include "wb_dom.h"
typedef struct { int status; char *url, *headers, *body; size_t n; } jsresp;	/* body: NUL-terminated */
typedef struct {		/* what the page scripts need from outside (wb_page.c) */
    int (*start)(int id, const char *method, const char *url, const char *headers, const char *body, size_t n, int has_body);
    int (*sync)(const char *url, jsresp *r); void (*done)(jsresp *r); char *(*cookies)(char *set);	/* set: "a=b; path=/" (freed) or 0 */
    int (*poll)(int wait_ms);	/* deliver finished answers (wbjs_response). 0 nothing under way, 1 still waiting, -1 delivered something */
    void (*navigate)(const char *url, const char *form); int (*leaving)(void); void (*log)(const char *where, const char *what, const char *stack); void (*random)(void *p, size_t n);
} jsio;
void wbjs_warm(void);	/* once, when the program starts: browser.js compiled, for every page after that */
int wbjs_run(node *d, const char *url, const char *base, const jsio *io, int max_ms);
void wbjs_response(int id, const jsresp *r); void wbjs_error(const char *where);
long long wbjs_code_ms(int *had, int *made); void wbjs_code_keep(void);	/* compiled scripts, kept on the disk */
#endif
