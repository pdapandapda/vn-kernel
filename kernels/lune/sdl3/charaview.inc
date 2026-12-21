/* Character viewer (EXTRA -> CHARA01 / G40/003e).
   Layout, choices and button sheet all come from the game's _charaview
   macro plus Agrd.pac's sys_charaview_button sprite sheet.  The viewer
   renders the chosen background full screen, composites the selected
   character sprite layers and provides the official right-side selectors
   and move/scale/reset/hide/return controls. */

#define CV_MAX_BG      300
#define CV_MAX_CHARA   16
#define CV_MAX_OPT     64
#define CV_MAX_DISP    32

typedef struct {
    char value[64];
    char label[128];
} CvOpt;

typedef struct {
    char prefix[64];
    char disp[128];
    int ncost, nexpr, npose, perpose;
    int declared_cost, declared_expr, declared_pose;
    CvOpt cost[CV_MAX_OPT];
    CvOpt expr[CV_MAX_OPT];
} CvChara;

typedef struct {
    int x, y, box_w, box_h, arrow_w, arrow_h, arrow_off;
    int valid;
} CvRowSpec;

typedef struct {
    int x, y, sx, sy, w, h, ok;
    int x2, y2, sx2, sy2, w2, h2, ok2;
} CvBtn;

enum { CVF_CHAR = 0, CVF_BG, CVF_EXPR, CVF_COST, CVF_POSE, CVF_N };
enum { CVB_MOVEX = 0, CVB_MOVEY, CVB_SCALE, CVB_INIT, CVB_HIDE, CVB_END, CVB_N };

static int   g_cv_loaded;
static int   g_cv_ndisp;
static char  g_cv_disp[CV_MAX_DISP][128];
static int   g_cv_nbg;
static CvOpt g_cv_bg[CV_MAX_BG];
static int   g_cv_nchar;
static CvChara g_cv_chars[CV_MAX_CHARA];
static CvRowSpec g_cv_spec[CVF_N];
static CvBtn g_cv_btn[CVB_N];
static int   g_cv_fontsize = 13;

static int   g_cv_open;          /* viewer UI initialised for this open */
static int   g_cv_sel[CVF_N];
static int   g_cv_ui_hidden;
static float g_cv_x = 504.0f, g_cv_y = 360.0f, g_cv_scale = 0.43f;
static int   g_cv_scale_set;
static int   g_cv_dragging;
static float g_cv_last_mx, g_cv_last_my;
static int   g_cv_popup = -1;     /* CVF_* popup list open */
static int   g_cv_popup_scroll;
static int   g_cv_popup_hover;

static TTF_Font *g_cv_font;
static TTF_Font *g_cv_font_tiny;
static char      g_cv_font_path[512];


static void cv_strtrim(char *s) {
    if (!s) return;
    char *p = s;
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
    size_t n = strlen(p);
    while (n > 0 && (p[n - 1] == ' ' || p[n - 1] == '\t' ||
                     p[n - 1] == '\r' || p[n - 1] == '\n')) p[--n] = 0;
    if (p != s) memmove(s, p, n + 1);
}

static int cv_parse_ints(const char *v, int *out, int max) {
    int n = 0;
    const char *p = v;
    while (*p && n < max) {
        while (*p == ' ' || *p == '\t' || *p == ',') p++;
        if (!*p) break;
        char *e = NULL;
        long x = strtol(p, &e, 10);
        if (e == p) break;
        out[n++] = (int)x;
        p = e;
    }
    return n;
}

static int cv_split_commas(char *s, char out[][128], int max) {
    int n = 0;
    char *p = s;
    while (p && n < max) {
        char *c = strchr(p, ',');
        if (c) *c = 0;
        cv_strtrim(p);
        if (*p) {
            snprintf(out[n], 128, "%s", p);
            n++;
        }
        if (!c) break;
        p = c + 1;
    }
    return n;
}

static void cv_parse_rowspec(const char *v, CvRowSpec *sp) {
    int f[24];
    int n = cv_parse_ints(v, f, 24);
    if (n < 3) return;
    sp->x = f[1];
    sp->y = f[2];
    sp->box_w = n > 5 ? f[5] : 180;
    sp->box_h = n > 6 ? f[6] : 30;
    sp->arrow_w = n > 13 ? f[13] : 40;
    sp->arrow_h = n > 14 ? f[14] : 30;
    sp->arrow_off = n > 15 ? f[15] : (sp->box_w + sp->arrow_w + 12);
    if (sp->box_w < 40) sp->box_w = 180;
    if (sp->box_h < 12) sp->box_h = 30;
    if (sp->arrow_w < 12) sp->arrow_w = 40;
    if (sp->arrow_h < 12) sp->arrow_h = 30;
    if (sp->arrow_off <= 0) sp->arrow_off = sp->box_w + sp->arrow_w + 12;
    sp->valid = 1;
}

static void cv_parse_btn(const char *v, CvBtn *b) {
    int f[12];
    int n = cv_parse_ints(v, f, 12);
    memset(b, 0, sizeof(*b));
    if (n < 6) return;
    b->x = f[0]; b->y = f[1]; b->sx = f[2]; b->sy = f[3];
    b->w = f[4]; b->h = f[5]; b->ok = 1;
    if (n >= 10) {
        b->x2 = f[0] + f[6]; b->y2 = f[1] + f[7];
        b->sx2 = f[2] + f[8]; b->sy2 = f[3] + f[9];
        b->w2 = f[4]; b->h2 = f[5]; b->ok2 = 1;
    }
}

static void cv_parse_opt_list(const char *v, CvOpt *arr, int n, int is_label, int dot_fix) {
    char tmp[4096];
    snprintf(tmp, sizeof(tmp), "%s", v);
    if (dot_fix)
        for (char *q = tmp; *q; q++) if (*q == '.') *q = ',';
    char parts[CV_MAX_OPT][128];
    int k = cv_split_commas(tmp, parts, CV_MAX_OPT);
    for (int i = 0; i < n; i++) {
        const char *s = i < k ? parts[i] : "";
        if (is_label) snprintf(arr[i].label, sizeof(arr[i].label), "%s", s);
        else snprintf(arr[i].value, sizeof(arr[i].value), "%s", s);
    }
}

static void cv_load_macro(void) {
    memset(g_cv_disp, 0, sizeof(g_cv_disp));
    memset(g_cv_bg, 0, sizeof(g_cv_bg));
    memset(g_cv_chars, 0, sizeof(g_cv_chars));
    memset(g_cv_spec, 0, sizeof(g_cv_spec));
    memset(g_cv_btn, 0, sizeof(g_cv_btn));
    g_cv_ndisp = g_cv_nbg = g_cv_nchar = 0;

    static char text[65536];
    if (!vm_get_macro_text("_charaview", text, sizeof(text))) return;

    int sec = 0; /* 0 none, 1 CHARAVIEW, 2 BG, 3 CHARAxx */
    CvChara *cur = NULL;
    char *save = NULL;
    for (char *line = strtok_r(text, "\n", &save); line;
         line = strtok_r(NULL, "\n", &save)) {
        cv_strtrim(line);
        if (!line[0]) continue;
        if (line[0] == '[') {
            char *r = strchr(line, ']');
            if (r) *r = 0;
            if (strcmp(line + 1, "CHARAVIEW") == 0) { sec = 1; cur = NULL; }
            else if (strcmp(line + 1, "BG") == 0) { sec = 2; cur = NULL; }
            else if (strncmp(line + 1, "CHARA", 5) == 0) {
                sec = 3;
                if (g_cv_nchar < CV_MAX_CHARA) {
                    cur = &g_cv_chars[g_cv_nchar++];
                    memset(cur, 0, sizeof(*cur));
                } else cur = NULL;
            } else { sec = 0; cur = NULL; }
            continue;
        }
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = 0;
        char *key = line, *val = eq + 1;
        cv_strtrim(key);
        cv_strtrim(val);
        if (sec == 1) {
            if (strcmp(key, "CharaStat") == 0) cv_parse_rowspec(val, &g_cv_spec[CVF_CHAR]);
            else if (strcmp(key, "BGStat") == 0) cv_parse_rowspec(val, &g_cv_spec[CVF_BG]);
            else if (strcmp(key, "CharaName") == 0) {
                char tmp[4096];
                snprintf(tmp, sizeof(tmp), "%s", val);
                char parts[CV_MAX_DISP][128];
                int k = cv_split_commas(tmp, parts, CV_MAX_DISP);
                for (int i = 0; i < k; i++)
                    snprintf(g_cv_disp[i], sizeof(g_cv_disp[i]), "%s", parts[i]);
                g_cv_ndisp = k;
            } else if (strcmp(key, "FontSize") == 0) {
                int fs = atoi(val);
                if (fs >= 8 && fs <= 40) g_cv_fontsize = fs;
            } else if (strcmp(key, "B_MoveX") == 0) cv_parse_btn(val, &g_cv_btn[CVB_MOVEX]);
            else if (strcmp(key, "B_MoveY") == 0) cv_parse_btn(val, &g_cv_btn[CVB_MOVEY]);
            else if (strcmp(key, "B_Scale") == 0) cv_parse_btn(val, &g_cv_btn[CVB_SCALE]);
            else if (strcmp(key, "B_Init") == 0) cv_parse_btn(val, &g_cv_btn[CVB_INIT]);
            else if (strcmp(key, "B_Hide") == 0) cv_parse_btn(val, &g_cv_btn[CVB_HIDE]);
            else if (strcmp(key, "B_End") == 0) cv_parse_btn(val, &g_cv_btn[CVB_END]);
        } else if (sec == 2) {
            if (strncmp(key, "BG", 2) == 0 && g_cv_nbg < CV_MAX_BG) {
                char *c = strchr(val, ',');
                if (c) *c = 0;
                CvOpt *o = &g_cv_bg[g_cv_nbg++];
                snprintf(o->value, sizeof(o->value), "%s", val);
                if (c) { cv_strtrim(c + 1); snprintf(o->label, sizeof(o->label), "%s", c + 1); }
                else snprintf(o->label, sizeof(o->label), "%s", val);
                cv_strtrim(o->value);
                cv_strtrim(o->label);
            }
        } else if (sec == 3 && cur) {
            if (strcmp(key, "CharaName") == 0) {
                snprintf(cur->prefix, sizeof(cur->prefix), "%s", val);
            } else if (strcmp(key, "CharaCostume") == 0) {
                int f[4]; int n = cv_parse_ints(val, f, 4);
                cur->declared_cost = n > 0 ? f[0] : 0;
                cur->ncost = cur->declared_cost;
                if (cur->ncost > CV_MAX_OPT) cur->ncost = CV_MAX_OPT;
                CvRowSpec sp; memset(&sp, 0, sizeof(sp));
                cv_parse_rowspec(val, &sp);
                if (sp.valid) g_cv_spec[CVF_COST] = sp;
            } else if (strcmp(key, "CharaExpression") == 0) {
                int f[4]; int n = cv_parse_ints(val, f, 4);
                cur->declared_expr = n > 0 ? f[0] : 0;
                cur->nexpr = cur->declared_expr;
                if (cur->nexpr > CV_MAX_OPT) cur->nexpr = CV_MAX_OPT;
                CvRowSpec sp; memset(&sp, 0, sizeof(sp));
                cv_parse_rowspec(val, &sp);
                if (sp.valid) g_cv_spec[CVF_EXPR] = sp;
            } else if (strcmp(key, "CharaPose") == 0) {
                int f[4]; int n = cv_parse_ints(val, f, 4);
                cur->declared_pose = n > 0 ? f[0] : 0;
                cur->npose = cur->declared_pose > 1 ? cur->declared_pose : 1;
                if (cur->npose > 8) cur->npose = 8;
                CvRowSpec sp; memset(&sp, 0, sizeof(sp));
                cv_parse_rowspec(val, &sp);
                if (sp.valid) g_cv_spec[CVF_POSE] = sp;
            } else if (strcmp(key, "CharaCostumeName") == 0) {
                cv_parse_opt_list(val, cur->cost, cur->ncost, 1, 0);
            } else if (strcmp(key, "CharaCostumeList") == 0) {
                cv_parse_opt_list(val, cur->cost, cur->ncost, 0, 0);
            } else if (strcmp(key, "CharaExpressionNameP01") == 0) {
                cv_parse_opt_list(val, cur->expr, cur->nexpr, 1, 0);
            } else if (strcmp(key, "CharaExpressionListP01") == 0) {
                cv_parse_opt_list(val, cur->expr, cur->nexpr, 0, 1);
            } else if (strcmp(key, "CharaExpressionP01") == 0) {
                int n = atoi(val);
                if (n > 0) {
                    if (n > CV_MAX_OPT) n = CV_MAX_OPT;
                    if (cur->declared_expr == 0) cur->nexpr = n;
                    if (n > cur->nexpr && cur->nexpr == 0) cur->nexpr = n;
                }
            }
        }
    }

    for (int ci = 0; ci < g_cv_nchar; ci++) {
        CvChara *c = &g_cv_chars[ci];
        if (ci < g_cv_ndisp && g_cv_disp[ci][0])
            snprintf(c->disp, sizeof(c->disp), "%s", g_cv_disp[ci]);
        else
            snprintf(c->disp, sizeof(c->disp), "%s", c->prefix);
        if (c->ncost <= 0) c->ncost = 1;
        if (c->nexpr <= 0) c->nexpr = 1;
        if (c->npose <= 0) c->npose = 1;
        for (int i = 0; i < c->ncost; i++) {
            if (!c->cost[i].value[0]) snprintf(c->cost[i].value, sizeof(c->cost[i].value), "00_0_0_0");
            if (!c->cost[i].label[0]) snprintf(c->cost[i].label, sizeof(c->cost[i].label), "%s", c->cost[i].value);
        }
        for (int i = 0; i < c->nexpr; i++) {
            if (!c->expr[i].value[0]) snprintf(c->expr[i].value, sizeof(c->expr[i].value), "_001");
            if (!c->expr[i].label[0]) snprintf(c->expr[i].label, sizeof(c->expr[i].label), "%s", c->expr[i].value);
        }
        c->perpose = c->nexpr / (c->npose > 0 ? c->npose : 1);
        if (c->perpose <= 0) c->perpose = c->nexpr;
    }
    g_cv_loaded = 1;
    if (getenv("SIM_TRACE")) {
        fprintf(stderr, "[charaview] config: chars=%d bg=%d font=%d "
                "spec(char=%d,%d,%d bg=%d,%d,%d cost=%d,%d,%d expr=%d,%d,%d pose=%d,%d,%d) buttons=%d\n",
                g_cv_nchar, g_cv_nbg, g_cv_fontsize,
                g_cv_spec[CVF_CHAR].x, g_cv_spec[CVF_CHAR].y, g_cv_spec[CVF_CHAR].box_w,
                g_cv_spec[CVF_BG].x, g_cv_spec[CVF_BG].y, g_cv_spec[CVF_BG].box_w,
                g_cv_spec[CVF_COST].x, g_cv_spec[CVF_COST].y, g_cv_spec[CVF_COST].box_w,
                g_cv_spec[CVF_EXPR].x, g_cv_spec[CVF_EXPR].y, g_cv_spec[CVF_EXPR].box_w,
                g_cv_spec[CVF_POSE].x, g_cv_spec[CVF_POSE].y, g_cv_spec[CVF_POSE].box_w,
                g_cv_btn[CVB_MOVEX].ok + g_cv_btn[CVB_MOVEY].ok + g_cv_btn[CVB_SCALE].ok +
                g_cv_btn[CVB_INIT].ok + g_cv_btn[CVB_HIDE].ok + g_cv_btn[CVB_END].ok);
    }
}

static void cv_fonts_init(void) {
    if (g_cv_font) return;
    const char *p = g_font_path[0] ? g_font_path : NULL;
    if (!p) return;
    snprintf(g_cv_font_path, sizeof(g_cv_font_path), "%s", p);
    int fs = g_cv_fontsize;
    if (fs < 8) fs = 8;
    g_cv_font = TTF_OpenFont(p, (float)fs);
    if (!g_cv_font) g_cv_font = g_font_small;
    int ts = fs - 3;
    if (ts < 8) ts = 8;
    g_cv_font_tiny = TTF_OpenFont(p, (float)ts);
    if (!g_cv_font_tiny) g_cv_font_tiny = g_cv_font;
}

static int cv_ensure(void) {
    if (!g_cv_loaded) cv_load_macro();
    if (!g_cv_loaded) return 0;
    cv_fonts_init();
    return g_cv_font != NULL;
}

static void cv_reset_transform(void) { g_cv_scale_set = 0; }

static void cv_select_defaults(void) {
    memset(g_cv_sel, 0, sizeof(g_cv_sel));
    g_cv_ui_hidden = 0;
    g_cv_popup = -1;
    g_cv_popup_scroll = 0;
    g_cv_popup_hover = -1;
    g_cv_dragging = 0;
    cv_reset_transform();
}

static CvChara *cv_cur_char(void) {
    if (g_cv_nchar <= 0) return NULL;
    int ci = g_cv_sel[CVF_CHAR];
    if (ci < 0) ci = 0;
    if (ci >= g_cv_nchar) ci = g_cv_nchar - 1;
    return &g_cv_chars[ci];
}

static int cv_expr_index(void) {
    CvChara *c = cv_cur_char();
    if (!c) return 0;
    int pose = c->npose > 1 ? g_cv_sel[CVF_POSE] : 0;
    if (pose < 0) pose = 0;
    if (pose >= c->npose) pose = c->npose - 1;
    int per = c->perpose > 0 ? c->perpose : c->nexpr;
    int e = g_cv_sel[CVF_EXPR];
    if (e < 0) e = 0;
    if (e >= per) e = per - 1;
    int idx = pose * per + e;
    if (idx >= c->nexpr) idx = c->nexpr - 1;
    if (idx < 0) idx = 0;
    return idx;
}

static int cv_field_count(int f) {
    CvChara *c = cv_cur_char();
    switch (f) {
    case CVF_CHAR: return g_cv_nchar;
    case CVF_BG: return g_cv_nbg;
    case CVF_COST: return c ? c->ncost : 0;
    case CVF_POSE: return c ? (c->npose > 1 ? c->npose : 0) : 0;
    case CVF_EXPR:
        if (!c) return 0;
        if (c->npose > 1) {
            int per = c->perpose > 0 ? c->perpose : c->nexpr;
            int pose = g_cv_sel[CVF_POSE];
            if (pose < 0) pose = 0;
            if (pose >= c->npose) pose = c->npose - 1;
            int avail = c->nexpr - pose * per;
            if (avail > per) avail = per;
            return avail > 0 ? avail : c->nexpr;
        }
        return c->nexpr;
    }
    return 0;
}

static const char *cv_field_label(int f, int i) {
    CvChara *c = cv_cur_char();
    switch (f) {
    case CVF_CHAR:
        if (i >= 0 && i < g_cv_nchar) return g_cv_chars[i].disp;
        break;
    case CVF_BG:
        if (i >= 0 && i < g_cv_nbg) return g_cv_bg[i].label[0] ? g_cv_bg[i].label : g_cv_bg[i].value;
        break;
    case CVF_COST:
        if (c && i >= 0 && i < c->ncost) return c->cost[i].label;
        break;
    case CVF_EXPR:
        if (c) {
            int idx = i;
            if (c->npose > 1) {
                int pose = g_cv_sel[CVF_POSE];
                if (pose < 0) pose = 0;
                if (pose >= c->npose) pose = c->npose - 1;
                idx = pose * c->perpose + i;
            }
            if (idx >= 0 && idx < c->nexpr) return c->expr[idx].label;
        }
        break;
    case CVF_POSE:
        if (i == 0) return "ポーズ1";
        if (i == 1) return "ポーズ2";
        if (i == 2) return "ポーズ3";
        if (i == 3) return "ポーズ4";
        return "ポーズ";
    }
    return "";
}

static void cv_cycle(int f, int dir) {
    int n = cv_field_count(f);
    if (n <= 0) return;
    int s = g_cv_sel[f] + dir;
    while (s < 0) s += n;
    while (s >= n) s -= n;
    g_cv_sel[f] = s;
    if (f == CVF_CHAR) {
        g_cv_sel[CVF_COST] = 0;
        g_cv_sel[CVF_EXPR] = 0;
        g_cv_sel[CVF_POSE] = 0;
        cv_reset_transform();
    } else if (f == CVF_POSE) {
        g_cv_sel[CVF_EXPR] = 0;
        cv_reset_transform();
    }
    if (getenv("SIM_TRACE"))
        fprintf(stderr, "[charaview] select field=%d idx=%d (%s)\n",
                f, g_cv_sel[f], cv_field_label(f, g_cv_sel[f]));
}

static int cv_current_layers(char layers[4][64]) {
    CvChara *c = cv_cur_char();
    if (!c) return 0;
    int ci = g_cv_sel[CVF_COST];
    if (ci < 0) ci = 0;
    if (ci >= c->ncost) ci = c->ncost - 1;
    int ei = cv_expr_index();
    char nm[192];
    snprintf(nm, sizeof(nm), "%s%s%s", c->prefix, c->cost[ci].value, c->expr[ei].value);
    int nl = ui_chara_layers(nm, layers);
    if (nl <= 0 && getenv("SIM_TRACE"))
        fprintf(stderr, "[charaview] warn: sprite layers missing for %s\n", nm);
    return nl;
}

static void cv_default_transform(float cw, float ch) {
    if (cw < 1.0f) cw = 1.0f;
    if (ch < 1.0f) ch = 1.0f;
    float sx = 1008.0f / cw, sy = 720.0f / ch;
    float fit = sx < sy ? sx : sy;
    g_cv_scale = fit * 0.98f;
    g_cv_x = 504.0f;
    g_cv_y = 360.0f;
    g_cv_scale_set = 1;
}

static void cv_draw_fit(const char *s, float x, float y, float w, SDL_Color col, TTF_Font *font) {
    if (!s || !*s || !font) return;
    char buf[256];
    snprintf(buf, sizeof(buf), "%s", s);
    int tw = 0, th = 0;
    TTF_GetStringSize(font, buf, strlen(buf), &tw, &th);
    while (tw > (int)w && strlen(buf) > 0) {
        size_t n = strlen(buf);
        if (n == 0) break;
        n--;
        while (n > 0 && ((unsigned char)buf[n] & 0xC0) == 0x80) n--;
        buf[n] = 0;
        TTF_GetStringSize(font, buf, strlen(buf), &tw, &th);
    }
    float tx = x + (w - (float)tw) / 2.0f;
    if (tx < x) tx = x;
    draw_text_font(font, buf, tx, y, col);
}

static void cv_draw_arrow(UiTex *sheet, const CvRowSpec *sp, int which, int y) {
    /* which: 0 = left, 1 = right */
    if (!sheet || !sheet->tex) return;
    int ray = sp->x + sp->arrow_off;
    int lax = ray - sp->arrow_w;
    int dx = which == 0 ? lax : ray;
    int sx = sp->box_w + (which == 0 ? 0 : sp->arrow_w);
    int hov = g_mouse_x >= (float)dx && g_mouse_x < (float)(dx + sp->arrow_w) &&
              g_mouse_y >= (float)y && g_mouse_y < (float)(y + sp->arrow_h);
    int st = hov ? (g_mouse_down ? 2 : 1) : 0;
    float sy = (float)(st * sp->arrow_h);
    if (sy + (float)sp->arrow_h > (float)sheet->h) sy = 0.0f;
    ui_draw_crop(sheet, (float)sx, sy, (float)sp->arrow_w, (float)sp->arrow_h,
                 (float)dx, (float)y, (float)sp->arrow_w, (float)sp->arrow_h);
}

static void cv_draw_row(UiTex *sheet, int f, const char *caption) {
    CvRowSpec *sp = &g_cv_spec[f];
    if (!sp->valid) return;
    int n = cv_field_count(f);
    if (n <= 0) return;
    if (f == CVF_POSE && n <= 1) return;
    int sel = g_cv_sel[f];
    if (sel < 0) sel = 0;
    if (sel >= n) sel = n - 1;
    const char *lab = cv_field_label(f, sel);
    if (g_cv_font_tiny)
        draw_text_font(g_cv_font_tiny, caption, (float)sp->x, (float)(sp->y - 13),
                       (SDL_Color){ 196, 182, 150, 255 });
    if (sheet && sheet->tex)
        ui_draw_crop(sheet, 0.0f, 0.0f, (float)sp->box_w, (float)sp->box_h,
                     (float)sp->x, (float)sp->y, (float)sp->box_w, (float)sp->box_h);
    else
        fill_rect((float)sp->x, (float)sp->y, (float)sp->box_w, (float)sp->box_h,
                  48, 44, 52, 225);
    int th = 0, tw = 0;
    TTF_GetStringSize(g_cv_font, "あ", strlen("あ"), &tw, &th);
    cv_draw_fit(lab, (float)(sp->x + 4), (float)(sp->y + (sp->box_h - th) / 2),
                (float)(sp->box_w - 8), (SDL_Color){ 255, 255, 255, 255 }, g_cv_font);
    cv_draw_arrow(sheet, sp, 0, sp->y);
    cv_draw_arrow(sheet, sp, 1, sp->y);
}

static void cv_draw_button_piece(UiTex *sheet, const CvBtn *b, int second) {
    if (!sheet || !sheet->tex) return;
    if (!second && !b->ok) return;
    if (second && !b->ok2) return;
    int x = second ? b->x2 : b->x;
    int y = second ? b->y2 : b->y;
    int sx = second ? b->sx2 : b->sx;
    int sy = second ? b->sy2 : b->sy;
    int w = second ? b->w2 : b->w;
    int h = second ? b->h2 : b->h;
    if (w <= 0 || h <= 0) return;
    int hov = g_mouse_x >= (float)x && g_mouse_x < (float)(x + w) &&
              g_mouse_y >= (float)y && g_mouse_y < (float)(y + h);
    int st = hov ? (g_mouse_down ? 2 : 1) : 0;
    float ph = (float)(st * h);
    if (ph + (float)h > (float)sheet->h) ph = 0.0f;
    ui_draw_crop(sheet, (float)sx, ph, (float)w, (float)h,
                 (float)x, (float)y, (float)w, (float)h);
}

static void cv_draw_tiny_btn_label(const char *s, const CvBtn *b, int second) {
    if (!g_cv_font_tiny || !s) return;
    int x = second ? b->x2 : b->x;
    int y = second ? b->y2 : b->y;
    int w = second ? b->w2 : b->w;
    int h = second ? b->h2 : b->h;
    int tw = 0, th = 0;
    TTF_GetStringSize(g_cv_font_tiny, s, strlen(s), &tw, &th);
    draw_text_font(g_cv_font_tiny, s, (float)x + (w - tw) / 2.0f,
                   (float)y + (h - th) / 2.0f, (SDL_Color){ 235, 228, 210, 255 });
}

static void cv_draw_popup(void) {
    if (g_cv_popup < 0) return;
    int f = g_cv_popup;
    int n = cv_field_count(f);
    if (n <= 0) { g_cv_popup = -1; return; }
    int row_h = 30;
    int w = 560, h = 480;
    if (h > n * row_h + 64) h = n * row_h + 64;
    if (h < 120) h = 120;
    int x = (WIN_W - w) / 2, y = (WIN_H - h) / 2;
    int visible = (h - 72) / row_h;
    if (visible < 1) visible = 1;
    if (g_cv_popup_scroll > n - visible) g_cv_popup_scroll = n - visible;
    if (g_cv_popup_scroll < 0) g_cv_popup_scroll = 0;
    fill_rect(0, 0, WIN_W, WIN_H, 0, 0, 0, 120);
    fill_rect((float)x, (float)y, (float)w, (float)h, 20, 18, 26, 242);
    stroke_rect((float)x, (float)y, (float)w, (float)h, 190, 176, 140, 220);
    static const char *titles[CVF_N] = { "キャラクター", "背景", "表情", "衣装", "ポーズ" };
    draw_text_font(g_cv_font, titles[f], (float)(x + 18), (float)(y + 12),
                   (SDL_Color){ 235, 220, 180, 255 });
    int hy = -1;
    if (g_mouse_y >= (float)(y + 42) && g_mouse_y < (float)(y + 42 + visible * row_h) &&
        g_mouse_x >= (float)(x + 8) && g_mouse_x < (float)(x + w - 8))
        hy = g_cv_popup_scroll + (int)((g_mouse_y - (float)(y + 42)) / (float)row_h);
    if (hy >= n) hy = -1;
    g_cv_popup_hover = hy;
    for (int r = 0; r < visible; r++) {
        int i = g_cv_popup_scroll + r;
        if (i >= n) break;
        int ry = y + 42 + r * row_h;
        int sel = g_cv_sel[f];
        int cur = (f == CVF_EXPR && cv_cur_char() && cv_cur_char()->npose > 1)
                      ? (i == g_cv_sel[CVF_EXPR])
                      : (i == sel);
        if (i == hy) fill_rect((float)(x + 10), (float)ry, (float)(w - 20), (float)(row_h - 2), 86, 72, 96, 230);
        else if (cur) fill_rect((float)(x + 10), (float)ry, (float)(w - 20), (float)(row_h - 2), 52, 48, 66, 220);
        const char *lab = cv_field_label(f, i);
        int th = 0, tw = 0;
        TTF_GetStringSize(g_cv_font, "あ", strlen("あ"), &tw, &th);
        if (f == CVF_BG && i < g_cv_nbg) {
            char both[220];
            snprintf(both, sizeof(both), "%s", g_cv_bg[i].label);
            cv_draw_fit(both, (float)(x + 24), (float)(ry + (row_h - th) / 2),
                        (float)(w - 48), (SDL_Color){ 245, 240, 230, 255 }, g_cv_font);
        } else {
            cv_draw_fit(lab, (float)(x + 24), (float)(ry + (row_h - th) / 2),
                        (float)(w - 48), (SDL_Color){ 245, 240, 230, 255 }, g_cv_font);
        }
    }
    if (n > visible) {
        int bar_x = x + w - 12, bar_y = y + 48;
        int bar_h = h - 58;
        fill_rect((float)bar_x, (float)bar_y, 4.0f, (float)bar_h, 70, 64, 78, 220);
        float th2 = (float)bar_h * (float)visible / (float)n;
        if (th2 < 18.0f) th2 = 18.0f;
        float ty = (float)bar_y + (float)(bar_h - th2) * (float)g_cv_popup_scroll / (float)(n - visible);
        fill_rect((float)bar_x, ty, 4.0f, th2, 210, 190, 150, 240);
    }
    if (g_cv_font_tiny)
        draw_text_font(g_cv_font_tiny, "クリックで選択 / ホイールでスクロール / 右クリックで閉じる",
                       (float)(x + 18), (float)(y + h - 20),
                       (SDL_Color){ 170, 162, 150, 255 });
}

static void cv_popup_open(int f) {
    int n = cv_field_count(f);
    if (n <= 0) return;
    g_cv_popup = f;
    g_cv_popup_hover = -1;
    int h = 480;
    if (h > n * 30 + 64) h = n * 30 + 64;
    int visible = (h - 72) / 30;
    if (visible < 1) visible = 1;
    g_cv_popup_scroll = g_cv_sel[f] - visible / 2;
    if (g_cv_popup_scroll < 0) g_cv_popup_scroll = 0;
    if (g_cv_popup_scroll > n - visible) g_cv_popup_scroll = n - visible;
    if (g_cv_popup_scroll < 0) g_cv_popup_scroll = 0;
}

static void cv_popup_click(float mx, float my) {
    int f = g_cv_popup;
    int n = cv_field_count(f);
    int row_h = 30;
    int w = 560, h = 480;
    if (h > n * row_h + 64) h = n * row_h + 64;
    if (h < 120) h = 120;
    int x = (WIN_W - w) / 2, y = (WIN_H - h) / 2;
    int visible = (h - 72) / row_h;
    if (visible < 1) visible = 1;
    if (mx >= (float)(x + 8) && mx < (float)(x + w - 8) &&
        my >= (float)(y + 42) && my < (float)(y + 42 + visible * row_h)) {
        int i = g_cv_popup_scroll + (int)((my - (float)(y + 42)) / (float)row_h);
        if (i >= 0 && i < n) {
            g_cv_sel[f] = i;
            if (f == CVF_CHAR) {
                g_cv_sel[CVF_COST] = 0; g_cv_sel[CVF_EXPR] = 0; g_cv_sel[CVF_POSE] = 0;
                cv_reset_transform();
            } else if (f == CVF_POSE) {
                g_cv_sel[CVF_EXPR] = 0; cv_reset_transform();
            }
            if (getenv("SIM_TRACE"))
                fprintf(stderr, "[charaview] pick field=%d idx=%d\n", f, i);
            g_cv_popup = -1;
            return;
        }
    }
    g_cv_popup = -1;
}

static int cv_hit_btn(float mx, float my, int *piece) {
    for (int i = 0; i < CVB_N; i++) {
        const CvBtn *b = &g_cv_btn[i];
        if (b->ok && mx >= (float)b->x && mx < (float)(b->x + b->w) &&
            my >= (float)b->y && my < (float)(b->y + b->h)) {
            if (piece) *piece = 0; return i;
        }
        if (b->ok2 && mx >= (float)b->x2 && mx < (float)(b->x2 + b->w2) &&
            my >= (float)b->y2 && my < (float)(b->y2 + b->h2)) {
            if (piece) *piece = 1; return i;
        }
    }
    return -1;
}

static int cv_hit_row(float mx, float my, int *zone) {
    for (int f = 0; f < CVF_N; f++) {
        CvRowSpec *sp = &g_cv_spec[f];
        if (!sp->valid) continue;
        if (f == CVF_POSE && cv_field_count(CVF_POSE) <= 1) continue;
        int ray = sp->x + sp->arrow_off;
        int lax = ray - sp->arrow_w;
        if (my >= (float)sp->y && my < (float)(sp->y + sp->box_h)) {
            if (mx >= (float)sp->x && mx < (float)(sp->x + sp->box_w)) { *zone = 0; return f; }
            if (mx >= (float)lax && mx < (float)ray) { *zone = 1; return f; }
            if (mx >= (float)ray && mx < (float)(ray + sp->arrow_w)) { *zone = 2; return f; }
        }
    }
    return -1;
}

static void cv_button_press(int b, int piece) {
    const CvBtn *btn = &g_cv_btn[b];
    switch (b) {
    case CVB_MOVEX: {
        int x1 = btn->x, x2 = btn->ok2 ? btn->x2 : btn->x;
        int right = piece == 1 ? (x2 > x1) : (x1 > x2);
        g_cv_x += right ? 24.0f : -24.0f;
        break;
    }
    case CVB_MOVEY: {
        int y1 = btn->y, y2 = btn->ok2 ? btn->y2 : btn->y;
        int down = piece == 1 ? (y2 > y1) : (y1 > y2);
        g_cv_y += down ? 24.0f : -24.0f;
        break;
    }
    case CVB_SCALE: {
        int x1 = btn->x, x2 = btn->ok2 ? btn->x2 : btn->x;
        int left = piece == 1 ? (x2 < x1) : (x1 < x2);
        g_cv_scale *= left ? 1.12f : (1.0f / 1.12f);
        if (g_cv_scale < 0.05f) g_cv_scale = 0.05f;
        if (g_cv_scale > 4.0f) g_cv_scale = 4.0f;
        g_cv_scale_set = 1;
        break;
    }
    case CVB_INIT:
        cv_reset_transform();
        break;
    case CVB_HIDE:
        g_cv_ui_hidden = 1;
        break;
    case CVB_END:
        if (getenv("SIM_TRACE")) fprintf(stderr, "[charaview] close via End\n");
        vm_charaview_close();
        break;
    }
}

static void charaview_open_sync(void) {
    if (vm_charaview_active()) {
        if (!g_cv_open) {
            if (!cv_ensure()) { vm_charaview_close(); return; }
            cv_select_defaults();
            g_cv_open = 1;
            if (getenv("SIM_TRACE")) fprintf(stderr, "[charaview] ui open chars=%d bg=%d\n", g_cv_nchar, g_cv_nbg);
        }
    } else if (g_cv_open) {
        g_cv_open = 0;
        g_cv_popup = -1;
        g_cv_dragging = 0;
        if (getenv("SIM_TRACE")) fprintf(stderr, "[charaview] ui closed\n");
    }
}

static void charaview_event(const SDL_Event *e) {
    if (!vm_charaview_active()) { g_cv_open = 0; return; }
    if (e->type == SDL_EVENT_QUIT) {
        if (!g_confirm_kind) confirm_open(1);
        return;
    }
    if (!cv_ensure()) { vm_charaview_close(); g_cv_open = 0; return; }
    if (e->type == SDL_EVENT_KEY_DOWN) {
        SDL_Keycode k = e->key.key;
        if (g_cv_popup >= 0) {
            int f = g_cv_popup, n = cv_field_count(f);
            if (k == SDLK_ESCAPE) { g_cv_popup = -1; }
            else if (k == SDLK_UP) {
                if (g_cv_sel[f] > 0) {
                    g_cv_sel[f]--;
                    if (g_cv_sel[f] < g_cv_popup_scroll) g_cv_popup_scroll = g_cv_sel[f];
                }
            } else if (k == SDLK_DOWN) {
                if (g_cv_sel[f] + 1 < n) {
                    g_cv_sel[f]++;
                    int h = 480;
                    if (h > n * 30 + 64) h = n * 30 + 64;
                    int visible = (h - 72) / 30;
                    if (visible < 1) visible = 1;
                    if (g_cv_sel[f] >= g_cv_popup_scroll + visible)
                        g_cv_popup_scroll = g_cv_sel[f] - visible + 1;
                }
            } else if (k == SDLK_RETURN || k == SDLK_KP_ENTER || k == SDLK_SPACE) {
                if (f == CVF_CHAR) {
                    g_cv_sel[CVF_COST] = 0; g_cv_sel[CVF_EXPR] = 0; g_cv_sel[CVF_POSE] = 0;
                    cv_reset_transform();
                } else if (f == CVF_POSE) {
                    g_cv_sel[CVF_EXPR] = 0; cv_reset_transform();
                }
                g_cv_popup = -1;
            }
            return;
        }
        if (k == SDLK_ESCAPE) {
            if (g_cv_ui_hidden) g_cv_ui_hidden = 0;
            else if (g_cv_dragging) g_cv_dragging = 0;
            else {
                if (getenv("SIM_TRACE")) fprintf(stderr, "[charaview] close via Esc\n");
                vm_charaview_close();
            }
        } else if (g_cv_ui_hidden &&
                   (k == SDLK_SPACE || k == SDLK_RETURN || k == SDLK_KP_ENTER)) {
            g_cv_ui_hidden = 0;
        } else if (k == SDLK_LEFT) g_cv_x -= 24.0f;
        else if (k == SDLK_RIGHT) g_cv_x += 24.0f;
        else if (k == SDLK_UP) g_cv_y -= 24.0f;
        else if (k == SDLK_DOWN) g_cv_y += 24.0f;
        return;
    }
    if (e->type == SDL_EVENT_MOUSE_MOTION) {
        float mx = e->motion.x, my = e->motion.y;
        g_mouse_x = mx; g_mouse_y = my;
        if (g_cv_dragging && g_mouse_down) {
            g_cv_x += mx - g_cv_last_mx;
            g_cv_y += my - g_cv_last_my;
            g_cv_last_mx = mx; g_cv_last_my = my;
        }
        if (g_cv_popup >= 0) {
            int n = cv_field_count(g_cv_popup);
            int h = 480;
            if (h > n * 30 + 64) h = n * 30 + 64;
            int y = (WIN_H - h) / 2;
            int visible = (h - 72) / 30;
            if (visible < 1) visible = 1;
            if (my >= (float)(y + 42) && my < (float)(y + 42 + visible * 30))
                g_cv_popup_hover = g_cv_popup_scroll + (int)((my - (float)(y + 42)) / 30.0f);
            else g_cv_popup_hover = -1;
        }
        return;
    }
    if (e->type == SDL_EVENT_MOUSE_BUTTON_DOWN) {
        float mx = e->button.x, my = e->button.y;
        g_mouse_x = mx; g_mouse_y = my;
        if (e->button.button == SDL_BUTTON_RIGHT) {
            if (g_cv_popup >= 0) { g_cv_popup = -1; return; }
            if (g_cv_ui_hidden) { g_cv_ui_hidden = 0; return; }
            if (getenv("SIM_TRACE")) fprintf(stderr, "[charaview] close via right-click\n");
            vm_charaview_close();
            return;
        }
        if (e->button.button != SDL_BUTTON_LEFT) return;
        g_mouse_down = 1;
        if (g_cv_ui_hidden) { g_cv_ui_hidden = 0; return; }
        if (g_cv_popup >= 0) { cv_popup_click(mx, my); return; }
        int piece = 0;
        int b = cv_hit_btn(mx, my, &piece);
        if (b >= 0) { cv_button_press(b, piece); return; }
        int zone = 0;
        int f = cv_hit_row(mx, my, &zone);
        if (f >= 0) {
            if (zone == 0) cv_popup_open(f);
            else cv_cycle(f, zone == 1 ? -1 : 1);
            return;
        }
        if (mx < 1002.0f) {
            g_cv_dragging = 1;
            g_cv_last_mx = mx; g_cv_last_my = my;
        }
        return;
    }
    if (e->type == SDL_EVENT_MOUSE_BUTTON_UP) {
        g_mouse_down = 0;
        if (e->button.button == SDL_BUTTON_LEFT) g_cv_dragging = 0;
        return;
    }
    if (e->type == SDL_EVENT_MOUSE_WHEEL) {
        float mx = e->wheel.mouse_x, my = e->wheel.mouse_y;
        g_mouse_x = mx; g_mouse_y = my;
        int dy = e->wheel.y > 0 ? 1 : (e->wheel.y < 0 ? -1 : 0);
        if (!dy) return;
        if (g_cv_popup >= 0) {
            int n = cv_field_count(g_cv_popup);
            int h = 480;
            if (h > n * 30 + 64) h = n * 30 + 64;
            int visible = (h - 72) / 30;
            if (visible < 1) visible = 1;
            g_cv_popup_scroll -= dy;
            if (g_cv_popup_scroll < 0) g_cv_popup_scroll = 0;
            if (g_cv_popup_scroll > n - visible) g_cv_popup_scroll = n - visible;
            if (g_cv_popup_scroll < 0) g_cv_popup_scroll = 0;
            return;
        }
        int zone = 0;
        int f = cv_hit_row(mx, my, &zone);
        if (f >= 0) cv_cycle(f, -dy);
        return;
    }
}

static void draw_charaview(void) {
    if (!vm_charaview_active() || !cv_ensure()) return;
    if (!g_cv_open) return;
    /* background */
    int bgidx = g_cv_sel[CVF_BG];
    if (bgidx < 0) bgidx = 0;
    if (bgidx >= g_cv_nbg) bgidx = g_cv_nbg - 1;
    int drew_bg = 0;
    if (bgidx >= 0 && bgidx < g_cv_nbg) {
        UiTex *bt = ui_tex_get(g_ren, g_cv_bg[bgidx].value, 0);
        if (bt && bt->tex) {
            ui_draw_scaled(bt, 0.0f, 0.0f, (float)WIN_W, (float)WIN_H);
            drew_bg = 1;
        }
    }
    if (!drew_bg) {
        SDL_SetRenderDrawColor(g_ren, 24, 22, 36, 255);
        SDL_FRect full = { 0, 0, (float)WIN_W, (float)WIN_H };
        SDL_RenderFillRect(g_ren, &full);
    }
    /* character sprite layers */
    char layers[4][64];
    int nl = cv_current_layers(layers);
    if (nl > 0) {
        UiTex *first = ui_tex_get(g_ren, layers[0], 0);
        if (first && first->tex) {
            float cw = first->cw > 0 ? (float)first->cw : (float)first->w;
            float ch = first->ch > 0 ? (float)first->ch : (float)first->h;
            if (!g_cv_scale_set) cv_default_transform(cw, ch);
            float left = g_cv_x - cw * g_cv_scale / 2.0f;
            float top = g_cv_y - ch * g_cv_scale / 2.0f;
            for (int li = 0; li < nl; li++) {
                UiTex *lt = ui_tex_get(g_ren, layers[li], 0);
                if (!lt || !lt->tex) continue;
                ui_draw_scaled(lt, left + (float)lt->px * g_cv_scale,
                               top + (float)lt->pt * g_cv_scale,
                               (float)lt->w * g_cv_scale, (float)lt->h * g_cv_scale);
            }
        }
    }
    if (g_cv_ui_hidden) return;

    /* right-side panel */
    int px = 1002;
    fill_rect((float)px, 0.0f, (float)(WIN_W - px), (float)WIN_H, 16, 15, 24, 208);
    fill_rect((float)px, 0.0f, 2.0f, (float)WIN_H, 200, 186, 150, 180);
    if (g_cv_font) {
        int tw = 0, th = 0;
        TTF_GetStringSize(g_cv_font, "キャラクター鑑賞", strlen("キャラクター鑑賞"), &tw, &th);
        draw_text_font(g_cv_font, "キャラクター鑑賞", (float)(px + (WIN_W - px - tw) / 2),
                       4.0f, (SDL_Color){ 236, 220, 172, 255 });
    }
    UiTex *sheet = ui_tex_get(g_ren, "sys_charaview_button", 0);
    cv_draw_row(sheet, CVF_CHAR, "キャラ");
    cv_draw_row(sheet, CVF_BG, "背景");
    cv_draw_row(sheet, CVF_EXPR, "表情");
    cv_draw_row(sheet, CVF_COST, "衣装");
    cv_draw_row(sheet, CVF_POSE, "ポーズ");

    /* controls */
    static const struct { int idx; const char *l1; const char *l2; } ctl[CVB_N] = {
        { CVB_MOVEX, "", "" },
        { CVB_MOVEY, "", "" },
        { CVB_SCALE, "拡大", "縮小" },
        { CVB_INIT, "デフォルト", NULL },
        { CVB_HIDE, "隠す", NULL },
        { CVB_END, "戻る", NULL },
    };
    for (int i = 0; i < CVB_N; i++) {
        const CvBtn *b = &g_cv_btn[ctl[i].idx];
        if (!b->ok) continue;
        cv_draw_button_piece(sheet, b, 0);
        if (b->ok2) cv_draw_button_piece(sheet, b, 1);
        /* For 2018 Configure fonts may not match the baked sprite labels;
           draw text fallback only when the sheet is unavailable. */
        if (!sheet || !sheet->tex) {
            if (ctl[i].l1 && ctl[i].l1[0]) cv_draw_tiny_btn_label(ctl[i].l1, b, 0);
            if (ctl[i].l2 && ctl[i].l2[0]) cv_draw_tiny_btn_label(ctl[i].l2, b, 1);
        }
    }
    (void)cv_draw_arrow;
    cv_draw_popup();
}
