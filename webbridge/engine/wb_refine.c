/* A page in two steps. What the server sent is shown at once; the page's own scripts then run behind it, and only if they made the
 * page clearly fuller does the browser take it again (once, at the place the reader had scrolled to, and not while they type).
 * Most sites' pages are complete as they come: their scripts would only cost seconds, or lay a notice over the text. */
typedef struct job { int kid, id, state, words, pics, vw, want, late, nag; char *asked, *url, *base, host[128]; node *d; sbuf out; buf_t refresh; long long t; co *c; struct job *next; } job;	/* state 0: at work, 1: a fuller page is ready, 2: nothing new */
static job *jobs_; static int job_no;
static struct { char h[128]; int idle; } dull[64]; static int ndull;	/* sites whose scripts have added nothing, time after time */
static int *dull_of(const char *h, int add) { for (int i = 0; i < 64; i++) if (!strcmp(dull[i].h, h)) return &dull[i].idle; if (!add) return 0; int i = ndull++ % 64; snprintf(dull[i].h, sizeof dull[i].h, "%s", h); dull[i].idle = 0; return &dull[i].idle; }
static void job_drop(job *j) { for (job **p = &jobs_; *p; p = &(*p)->next) if (*p == j) { *p = j->next; break; } if (j->d) node_free(j->d); free(j->asked); free(j->url); free(j->base); free(j->out.p); free(j->refresh.p); free(j); }
static void job_stop(job *j) { if (!j->state && j->c) { j->c->client = -2; j->c->wake = 1; } }	/* page_scripts looks at it */
static void jobs_leave(const char *asked) {
#ifndef CHEETAH
    if (getenv("WB_JOBS") && atoi(getenv("WB_JOBS")) > 2) return;	/* tools/wb_all.sh: several pages at once */
#endif
    img_drop(); for (job *j = jobs_; j; j = j->next) if (!j->state && j->c && !(asked && j->asked && !strcmp(asked, j->asked))) { if (j->c->client != -2) wb_log("[again] %s: left for %.120s (%d pictures on their way; %lld KB, %ld ms)\n", j->url, asked ? asked : "a form", fetching, net_in / 1024, cpu_ms()); job_stop(j); } }	/* the browser is on its way to another page */
static int nags(const char *p) {	/* how often the page's text says JavaScript: "Please turn on JavaScript", "scripts did not run" */
    int n = 0; for (const char *q = p; q && (q = strstr(q, "JavaScript")); q += 10) if (q > p && q[-1] != '"') n++; return n;
}
static void job_co(void *a) {
    job *j = a; j->c = co_cur; co_cur->client = -1; node *was = j->d; char *go = 0, *form = 0; long long t0 = now_ms(); int st = 2, words = 0, pics = 0;
    /* a page with enough to read is left in peace until the browser has it with its pictures (then it asks, job_ask): on one processor
     * the scripts of a news site otherwise hold its pictures up for 12 s (Dec 22) */
    if (j->late) {	/* its fonts were not here in time: once they are, the page comes again with them */
        long long lim = t0 + 25000; while (co_cur->client != -2 && now_ms() < lim && wbf_wait(500)) ; if (co_cur->client != -2 && !wbf_wait(1)) { int nj = 0; j->vw = wb_win_w; render(j->d, j->base, j->url, &j->out, &j->refresh, &nj, j->kid, 1); if (co_cur->client != -2 && (!late_fonts || j->out.n)) { wb_log("[again] %s: with its fonts, %lld ms\n", j->url, now_ms() - t0); prefetch(j->url); node_free(j->d); j->d = 0; j->c = 0; j->t = now_ms(); j->state = 1; co_wake(j); return; } }
    }
    if (j->words > 400) { long long lim = t0 + 60000; while (!j->want && co_cur->client != -2 && now_ms() < lim) co_wait(&j->want, 1000); if (!j->want) co_cur->client = -2;
        long long w = now_ms(); while (co_cur->client != -2 && now_ms() < lim && (pics_busy || now_ms() - (pics_at > w ? pics_at : w) < 1000)) co_sleep(200); t0 = now_ms(); }
    int e = co_cur->client == -2 ? 1 : page_scripts(&j->d, j->base, j->url, &go, &form, 1); free(go); free(form);	/* a script that wants to go elsewhere: the page was fine as it was */
    if (!e && j->d != was && co_cur->client != -2) {
        int nj = 0; for (int i = 0; i < nhint; i++) free(hints[i].url); nhint = 0; buf_t js = js_take(); if (js.p) j->kid = keep_new(js.p, js.n, 1, j->url, j->base); free(js.p); j->vw = wb_win_w; render(j->d, j->base, j->url, &j->out, &j->refresh, &nj, j->kid, 1); words = last_words; pics = last_pics;
        double w1 = 3.0 * j->words + j->pics, w2 = 3.0 * words + pics; if (co_cur->client != -2 && (w2 > w1 * 1.17 + 300 || nags(j->out.p) < j->nag) && words >= j->words * 0.7) { st = 1; prefetch(j->url); }
    }
    if (co_cur->client != -2) { int *n = dull_of(j->host, 1); *n = st == 1 ? 0 : *n + (words >= 1200 ? 2 : 1); }
    wb_log("[again] %s: words %d -> %d, pictures %d -> %d: %s, %lld ms\n", j->url, j->words, words, j->pics, pics, co_cur->client == -2 ? "left" : st == 1 ? "shown again" : "as it was", now_ms() - t0);
    node_free(j->d); j->d = 0; j->c = 0; j->t = now_ms(); if (st != 1) { free(j->out.p); memset(&j->out, 0, sizeof j->out); } j->state = st; co_wake(j);
}
/* takes over d and base. 0: not worth it */
static job *job_new(node *d, char *base, const char *url, sbuf *o, int kid) {
    url_t u; if (url_parse(url, &u)) return 0; free(u.path); int *n = dull_of(u.host, 0); if (n && *n >= 3 && !late_fonts) return 0;
    static int most; if (!most) { const char *v = getenv("WB_JOBS"); most = v ? atoi(v) : 2;
#ifdef CHEETAH
        most = 1;	/* memory: each is a copy of us with a page's scripts in it */
#endif
    }	/* at work at once: the page before this one, at the most */
    int k = 0; for (job *j = jobs_, *x; j; j = x) { x = j->next; if (j->state && now_ms() - j->t > 90000) job_drop(j); else if (!j->state && ++k >= most) job_stop(j); }
    job *j = calloc(1, sizeof *j); if (!j) return 0; j->id = ++job_no; j->kid = kid; j->vw = wb_win_w; j->d = d; j->base = base; j->url = dupl(url, strlen(url)); snprintf(j->host, sizeof j->host, "%s", u.host); j->words = last_words; j->pics = last_pics; j->late = late_fonts; j->nag = nags(o->p); j->t = now_ms();
    char *e = 0; for (char *q = o->p; q && (q = strstr(q, "</body>")); q++) e = q; if (!e || co_spawn(job_co, j)) { free(j->url); free(j); return 0; } j->next = jobs_; jobs_ = j;
    char s[700]; int l = snprintf(s, sizeof s, "<script>document.onkeydown=function(){wbk=1};function wbg(){var i=new Image();i.onload=function(){if(!wbk)wbl('job/%d')};i.src='/__wb/go/%d?'+(new Date()).getTime()}%s</script>\n", j->id, j->id, j->late ? "setTimeout('wbg()',300)" : "window.onload=wbg");
    size_t at = (size_t)(e - o->p); sbuf r = {0}; sb_add(&r, o->p, at); sb_add(&r, s, (size_t)l); sb_add(&r, o->p + at, o->n - at); free(o->p); *o = r; return j;
}
/* the page asks whether there is a fuller one */
static int job_ask(int id) {
    long long lim = now_ms() + 30000; for (;;) { job *j = jobs_; while (j && j->id != id) j = j->next; if (!j) return 0; if (!j->want) { j->want = 1; co_wake(&j->want); } if (j->state) return j->state == 1; if (now_ms() > lim) return 0; if (client_gone()) { job_stop(j); return 0; } co_wait(j, 500); }
}
/* ... and takes it, once. 0: gone */
static int job_part(int id, sbuf *o, const int *v) { job *j = jobs_; while (j && j->id != id) j = j->next; if (!j || j->state != 1) return 0; int kid = j->kid; if (j->vw == wb_win_w) { *o = j->out; memset(&j->out, 0, sizeof j->out); } job_drop(j); if (o->n) { part_at(kid, v, o); return 1; } return page_again(kid, o, v); }
