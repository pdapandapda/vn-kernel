#ifndef UI_ASSETS_H
#define UI_ASSETS_H
#include <SDL3/SDL.h>

typedef struct {
    SDL_Texture *tex;
    int w, h, px, py, pt;
    int cw, ch;
    int lru;
} UiTex;

UiTex *ui_tex_get(SDL_Renderer *ren, const char *name, int tint_dark);
void ui_tex_frame_tick(void);
void ui_tex_shutdown(void);
extern float ui_global_alpha;
void ui_draw(UiTex *t, float x, float y);
void ui_draw_scaled(UiTex *t, float x, float y, float w, float h);
void ui_draw_crop(UiTex *t, float sx, float sy, float sw, float sh,
                  float dx, float dy, float dw, float dh);

#endif
