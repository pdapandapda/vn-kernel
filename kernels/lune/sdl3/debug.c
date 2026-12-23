#include "debug.h"
#include <SDL3/SDL.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define DBG_IN_MAX  16
#define DBG_CLK_MAX 8
#define DBG_TRC_MAX 20

static int g_on;
static FILE *g_log;

static DbgLine  g_in[DBG_IN_MAX];
static int g_in_n, g_in_head;
static DbgClick g_clk[DBG_CLK_MAX];
static int g_clk_n, g_clk_head, g_clk_seq;
static DbgTrace g_trc[DBG_TRC_MAX];
static int g_trc_n, g_trc_head;

int dbg_enabled(void) { return g_on; }

void lune_logf(const char *fmt, ...)
{
    if (!g_on) {
        const char *t = getenv("SIM_TRACE");
        if (!(t && *t && atoi(t) != 0)) return;
    }
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
}

int dbg_init(void) {
#if defined(DEBUG_BUILD) || defined(__SWITCH__)
    /* Switch NROs rely on nxlink stderr logs for field debugging. */
    g_on = 1;
#else
    g_on = 0;
#endif
    /* VN_DEBUG is exported by the frontend: 0 = clean vnrun, 1 = vnrun-debug */
    const char *vd = getenv("VN_DEBUG");
    if (vd && *vd) g_on = atoi(vd) != 0;
    const char *e = getenv("SIM_DEBUG");
    if (e && *e) g_on = atoi(e) != 0;
    const char *lp = getenv("SIM_DEBUG_LOG");
    if (lp && *lp) {
        g_log = fopen(lp, "a");
        if (g_log) setvbuf(g_log, NULL, _IOLBF, 0);
    }
    return g_on;
}

void dbg_shutdown(void) {
    if (g_log) { fclose(g_log); g_log = NULL; }
}

static int ring_cnt(int n, int cap) { return n < cap ? n : cap; }

static int ring_idx(int head, int i, int cap) {
    int k = head - 1 - i;
    while (k < 0) k += cap;
    return k;
}

void dbg_input(const char *fmt, ...) {
    if (!g_on && !g_log) return;
    char buf[128];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    uint64_t t = SDL_GetTicks();
    DbgLine *l = &g_in[g_in_head];
    g_in_head = (g_in_head + 1) % DBG_IN_MAX;
    if (g_in_n < DBG_IN_MAX) g_in_n++;
    l->t = t;
    snprintf(l->text, sizeof(l->text), "%s", buf);
    if (g_log)
        fprintf(g_log, "[in ] %7llums %s\n", (unsigned long long)t, buf);
    if (g_on)
        fprintf(stderr, "[in ] %7llums %s\n", (unsigned long long)t, buf);
}

void dbg_click(float x, float y, int button) {
    if (!g_on && !g_log) return;
    DbgClick *c = &g_clk[g_clk_head];
    g_clk_head = (g_clk_head + 1) % DBG_CLK_MAX;
    if (g_clk_n < DBG_CLK_MAX) g_clk_n++;
    c->id = ++g_clk_seq;
    c->x = x;
    c->y = y;
    c->button = button;
    c->t = SDL_GetTicks();
    if (g_log)
        fprintf(g_log, "[clk] %7llums #%d button=%d (%.0f,%.0f)\n",
                (unsigned long long)c->t, c->id, button, (double)x, (double)y);
    if (g_on)
        fprintf(stderr, "[clk] %7llums #%d button=%d (%.0f,%.0f)\n",
                (unsigned long long)c->t, c->id, button, (double)x, (double)y);
}

void dbg_trace(const char *script, int ip, int g, int op, const char *arg) {
    if (!g_on && !g_log) return;
    uint64_t t = SDL_GetTicks();
    DbgTrace *tr = &g_trc[g_trc_head];
    g_trc_head = (g_trc_head + 1) % DBG_TRC_MAX;
    if (g_trc_n < DBG_TRC_MAX) g_trc_n++;
    tr->t = t;
    snprintf(tr->script, sizeof(tr->script), "%s", script ? script : "?");
    tr->ip = ip;
    tr->g = g;
    tr->op = op;
    snprintf(tr->arg, sizeof(tr->arg), "%s", arg ? arg : "");
    if (g_log)
        fprintf(g_log, "[vm ] %7llums %s[%d] G%02x/%04x %s\n",
                (unsigned long long)t, tr->script, ip, g, op, tr->arg);
    if (g_on)
        fprintf(stderr, "[vm ] %7llums %s[%d] G%02x/%04x %s\n",
                (unsigned long long)t, tr->script, ip, g, op, tr->arg);
}

void dbg_logf(const char *tag, const char *fmt, ...) {
    if (!g_log && !g_on) return;
    char buf[384];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (g_log)
        fprintf(g_log, "[%s] %7llums %s\n", tag ? tag : "log",
                (unsigned long long)SDL_GetTicks(), buf);
    if (g_on)
        fprintf(stderr, "[%s] %7llums %s\n", tag ? tag : "log",
                (unsigned long long)SDL_GetTicks(), buf);
}

int dbg_input_count(void) { return ring_cnt(g_in_n, DBG_IN_MAX); }
const DbgLine *dbg_input_at(int i) {
    if (i < 0 || i >= dbg_input_count()) return NULL;
    return &g_in[ring_idx(g_in_head, i, DBG_IN_MAX)];
}

int dbg_click_count(void) { return ring_cnt(g_clk_n, DBG_CLK_MAX); }
const DbgClick *dbg_click_at(int i) {
    if (i < 0 || i >= dbg_click_count()) return NULL;
    return &g_clk[ring_idx(g_clk_head, i, DBG_CLK_MAX)];
}

int dbg_trace_count(void) { return ring_cnt(g_trc_n, DBG_TRC_MAX); }
const DbgTrace *dbg_trace_at(int i) {
    if (i < 0 || i >= dbg_trace_count()) return NULL;
    return &g_trc[ring_idx(g_trc_head, i, DBG_TRC_MAX)];
}
