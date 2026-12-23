#ifndef DEBUG_H
#define DEBUG_H

#include <stdint.h>

/* ------------------------------------------------------------------ */
/* Debug overlay support: fixed-size ring buffers for input events,    */
/* click positions and executed script instructions (newest first).    */
/* ------------------------------------------------------------------ */

typedef struct {
    uint64_t t;
    char text[128];
} DbgLine;

typedef struct {
    int id;
    float x, y;
    int button;          /* 1 = left, 2 = middle, 3 = right */
    uint64_t t;
} DbgClick;

typedef struct {
    uint64_t t;
    char script[28];
    int ip;
    int g, op;
    char arg[112];
} DbgTrace;

int  dbg_init(void);
int  dbg_enabled(void);
void dbg_shutdown(void);

void dbg_input(const char *fmt, ...);
void dbg_click(float x, float y, int button);
void dbg_trace(const char *script, int ip, int g, int op, const char *arg);
void dbg_logf(const char *tag, const char *fmt, ...);

/* Diagnostics printf (lune_logf): prints only in debug mode — DEBUG_BUILD,
   SIM_DEBUG/SIM_TRACE, or VN_DEBUG=1 (vnrun-debug).  Quiet in clean vnrun
   (VN_DEBUG=0).  Fatal errors use plain fprintf(stderr, ...). */
void lune_logf(const char *fmt, ...);

int  dbg_input_count(void);
const DbgLine  *dbg_input_at(int i);    /* 0 = newest */
int  dbg_click_count(void);
const DbgClick *dbg_click_at(int i);    /* 0 = newest */
int  dbg_trace_count(void);
const DbgTrace *dbg_trace_at(int i);    /* 0 = newest */

#endif
