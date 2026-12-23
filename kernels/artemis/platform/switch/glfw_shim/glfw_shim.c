#include <GLFW/glfw3.h>
#define SDL_MAIN_HANDLED
#include <SDL3/SDL.h>
#include <stdlib.h>
#include <string.h>

struct GLFWwindow {
    SDL_Window *win;
    SDL_GLContext ctx;
    GLFWcursorposfun cursor_cb;
    GLFWmousebuttonfun mouse_cb;
    GLFWkeyfun key_cb;
    double cx, cy;
    int fbw, fbh;
    int should_close;
};

struct GLFWmonitor { int w, h; };
static struct GLFWmonitor g_mon = {1920, 1080};
static struct GLFWvidmode g_mode = {1920, 1080, 8, 8, 8, 60};
static GLFWerrorfun g_err_cb;
static GLFWwindow *g_win;
static SDL_Gamepad *g_pad;
static int g_left = 0, g_right = 0, g_mid = 0;

static void report_err(const char *msg) { if (g_err_cb) g_err_cb(0, msg); }

void glfwInitHint(int hint, int value) { (void)hint; (void)value; }
void glfwSetErrorCallback(GLFWerrorfun cb) { g_err_cb = cb; }
void glfwDefaultWindowHints(void) {}
void glfwWindowHint(int hint, int value) { (void)hint; (void)value; }

int glfwInit(void)
{
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD)) {
        report_err(SDL_GetError());
        return 0;
    }
    return 1;
}

void glfwTerminate(void)
{
    if (g_pad) { SDL_CloseGamepad(g_pad); g_pad = nullptr; }
    SDL_Quit();
}

int glfwGetPlatform(void) { return GLFW_PLATFORM_X11; }
GLFWmonitor *glfwGetPrimaryMonitor(void) { return &g_mon; }
const GLFWvidmode *glfwGetVideoMode(GLFWmonitor *mon) { (void)mon; return &g_mode; }
GLFWmonitor *glfwGetWindowMonitor(GLFWwindow *win) { (void)win; return nullptr; }
void glfwGetWindowPos(GLFWwindow *win, int *x, int *y) { (void)win; if (x) *x = 0; if (y) *y = 0; }
void glfwSetWindowMonitor(GLFWwindow *win, GLFWmonitor *mon, int x, int y, int w, int h, int r)
{ (void)win; (void)mon; (void)x; (void)y; (void)w; (void)h; (void)r; }
void glfwIconifyWindow(GLFWwindow *win) { (void)win; }
int glfwGetWindowAttrib(GLFWwindow *win, int attrib) { (void)win; (void)attrib; return 0; }

GLFWwindow *glfwCreateWindow(int width, int height, const char *title, GLFWmonitor *monitor, GLFWwindow *share)
{
    (void)monitor; (void)share;
    GLFWwindow *w = (GLFWwindow *)calloc(1, sizeof(*w));
    if (!w) return nullptr;
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 2);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
    w->win = SDL_CreateWindow(title, width, height, SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE);
    if (!w->win) { report_err(SDL_GetError()); free(w); return nullptr; }
    w->ctx = SDL_GL_CreateContext(w->win);
    if (!w->ctx) { report_err(SDL_GetError()); SDL_DestroyWindow(w->win); free(w); return nullptr; }
    w->fbw = width; w->fbh = height;
    g_win = w;
    int count = 0;
    if (!g_pad) {
        SDL_JoystickID *ids = SDL_GetGamepads(&count);
        if (ids) {
            if (count > 0) g_pad = SDL_OpenGamepad(ids[0]);
            SDL_free(ids);
        }
    }
    return w;
}

void glfwDestroyWindow(GLFWwindow *win)
{
    if (!win) return;
    if (win->ctx) SDL_GL_DestroyContext(win->ctx);
    if (win->win) SDL_DestroyWindow(win->win);
    if (g_win == win) g_win = nullptr;
    free(win);
}

void glfwMakeContextCurrent(GLFWwindow *win) { if (win && win->ctx) SDL_GL_MakeCurrent(win->win, win->ctx); }
void glfwSwapInterval(int interval) { SDL_GL_SetSwapInterval(interval); }
void glfwSwapBuffers(GLFWwindow *win) { if (win && win->win) SDL_GL_SwapWindow(win->win); }
int glfwWindowShouldClose(GLFWwindow *win) { return win ? win->should_close : 1; }

void glfwGetWindowSize(GLFWwindow *win, int *w, int *h)
{
    if (!win) { if (w) *w = 0; if (h) *h = 0; return; }
    int ww = 0, wh = 0;
    SDL_GetWindowSize(win->win, &ww, &wh);
    if (w) *w = ww; if (h) *h = wh;
}

void glfwGetFramebufferSize(GLFWwindow *win, int *w, int *h)
{
    if (!win) { if (w) *w = 0; if (h) *h = 0; return; }
    int ww = 0, wh = 0;
    SDL_GetWindowSizeInPixels(win->win, &ww, &wh);
    win->fbw = ww; win->fbh = wh;
    if (w) *w = ww; if (h) *h = wh;
}

void glfwGetCursorPos(GLFWwindow *win, double *x, double *y)
{
    if (x) *x = win ? win->cx : 0;
    if (y) *y = win ? win->cy : 0;
}

void glfwSetCursorPosCallback(GLFWwindow *win, GLFWcursorposfun cb) { if (win) win->cursor_cb = cb; }
void glfwSetMouseButtonCallback(GLFWwindow *win, GLFWmousebuttonfun cb) { if (win) win->mouse_cb = cb; }
void glfwSetKeyCallback(GLFWwindow *win, GLFWkeyfun cb) { if (win) win->key_cb = cb; }

static int map_key(SDL_Keycode k)
{
    if (k >= SDLK_A && k <= SDLK_Z) return GLFW_KEY_A + (int)(k - SDLK_A);
    switch (k) {
    case SDLK_SPACE: return GLFW_KEY_SPACE;
    case SDLK_ESCAPE: return GLFW_KEY_ESCAPE;
    case SDLK_RETURN: return GLFW_KEY_ENTER;
    case SDLK_BACKSPACE: return GLFW_KEY_BACKSPACE;
    case SDLK_INSERT: return GLFW_KEY_INSERT;
    case SDLK_DELETE: return GLFW_KEY_DELETE;
    case SDLK_RIGHT: return GLFW_KEY_RIGHT;
    case SDLK_LEFT: return GLFW_KEY_LEFT;
    case SDLK_DOWN: return GLFW_KEY_DOWN;
    case SDLK_UP: return GLFW_KEY_UP;
    case SDLK_PAGEUP: return GLFW_KEY_PAGE_UP;
    case SDLK_PAGEDOWN: return GLFW_KEY_PAGE_DOWN;
    case SDLK_F1: return GLFW_KEY_F1;
    case SDLK_F2: return GLFW_KEY_F2;
    case SDLK_F3: return GLFW_KEY_F3;
    case SDLK_F4: return GLFW_KEY_F4;
    case SDLK_F5: return GLFW_KEY_F5;
    case SDLK_F6: return GLFW_KEY_F6;
    case SDLK_F7: return GLFW_KEY_F7;
    case SDLK_F8: return GLFW_KEY_F8;
    case SDLK_KP_0: return GLFW_KEY_KP_0;
    case SDLK_KP_1: return GLFW_KEY_KP_1;
    case SDLK_KP_2: return GLFW_KEY_KP_2;
    case SDLK_KP_3: return GLFW_KEY_KP_3;
    case SDLK_KP_4: return GLFW_KEY_KP_4;
    case SDLK_KP_5: return GLFW_KEY_KP_5;
    case SDLK_KP_6: return GLFW_KEY_KP_6;
    case SDLK_KP_7: return GLFW_KEY_KP_7;
    case SDLK_KP_8: return GLFW_KEY_KP_8;
    case SDLK_KP_9: return GLFW_KEY_KP_9;
    case SDLK_KP_PERIOD: return GLFW_KEY_KP_DECIMAL;
    case SDLK_KP_DIVIDE: return GLFW_KEY_KP_DIVIDE;
    case SDLK_KP_MULTIPLY: return GLFW_KEY_KP_MULTIPLY;
    case SDLK_KP_MINUS: return GLFW_KEY_KP_SUBTRACT;
    case SDLK_KP_PLUS: return GLFW_KEY_KP_ADD;
    case SDLK_KP_ENTER: return GLFW_KEY_KP_ENTER;
    case SDLK_LSHIFT: return GLFW_KEY_LEFT_SHIFT;
    case SDLK_LCTRL: return GLFW_KEY_LEFT_CONTROL;
    case SDLK_LALT: return GLFW_KEY_LEFT_ALT;
    case SDLK_RSHIFT: return GLFW_KEY_RIGHT_SHIFT;
    case SDLK_RCTRL: return GLFW_KEY_RIGHT_CONTROL;
    case SDLK_RALT: return GLFW_KEY_RIGHT_ALT;
    default: return 0;
    }
}

static void move_cursor(GLFWwindow *w, double dx, double dy)
{
    if (!w) return;
    w->cx += dx; w->cy += dy;
    if (w->cx < 0) w->cx = 0;
    if (w->cy < 0) w->cy = 0;
    int ww = 1280, wh = 720;
    SDL_GetWindowSize(w->win, &ww, &wh);
    if (w->cx > ww - 1) w->cx = ww - 1;
    if (w->cy > wh - 1) w->cy = wh - 1;
    if (w->cursor_cb) w->cursor_cb(w, w->cx, w->cy);
}

static void emit_mouse(GLFWwindow *w, int button, int action)
{
    if (!w) return;
    if (button == GLFW_MOUSE_BUTTON_LEFT) g_left = (action == GLFW_PRESS);
    if (button == GLFW_MOUSE_BUTTON_RIGHT) g_right = (action == GLFW_PRESS);
    if (w->mouse_cb) w->mouse_cb(w, button, action, 0);
}

static void emit_key(GLFWwindow *w, int key, int action)
{
    if (w && w->key_cb && key) w->key_cb(w, key, 0, action, 0);
}

static float axis_sx, axis_sy;

#ifdef __SWITCH__
#include <switch.h>
static Uint32 g_touch_finger = 0;
static int g_touch_active = 0, g_touch_wait_release = 0;
static double g_touch_x = 0, g_touch_y = 0;
static void switch_poll_touch(GLFWwindow *w)
{
    if (!w) return;
    HidTouchScreenState st;
    memset(&st, 0, sizeof(st));
    hidGetTouchScreenStates(&st, 1);
    int count = st.count;
    if (g_touch_active) {
        const HidTouchState *h = NULL;
        for (int i = 0; i < count; i++)
            if (st.touches[i].finger_id == g_touch_finger) { h = &st.touches[i]; break; }
        if (!h) {
            w->cx = g_touch_x; w->cy = g_touch_y;
            emit_mouse(w, GLFW_MOUSE_BUTTON_LEFT, GLFW_RELEASE);
            g_touch_active = 0;
            g_touch_wait_release = count > 0;
            return;
        }
        int ww = 1280, wh = 720;
        SDL_GetWindowSize(w->win, &ww, &wh);
        w->cx = (double)h->x / 1280.0 * ww;
        w->cy = (double)h->y / 720.0 * wh;
        if (w->cx < 0) w->cx = 0;
        if (w->cy < 0) w->cy = 0;
        if (w->cx > ww - 1) w->cx = ww - 1;
        if (w->cy > wh - 1) w->cy = wh - 1;
        g_touch_x = w->cx; g_touch_y = w->cy;
        if (w->cursor_cb) w->cursor_cb(w, w->cx, w->cy);
        return;
    }
    if (count <= 0) { g_touch_wait_release = 0; return; }
    if (g_touch_wait_release) return;
    const HidTouchState *h = &st.touches[0];
    g_touch_finger = h->finger_id;
    int ww = 1280, wh = 720;
    SDL_GetWindowSize(w->win, &ww, &wh);
    w->cx = (double)h->x / 1280.0 * ww;
    w->cy = (double)h->y / 720.0 * wh;
    if (w->cx < 0) w->cx = 0;
    if (w->cy < 0) w->cy = 0;
    if (w->cx > ww - 1) w->cx = ww - 1;
    if (w->cy > wh - 1) w->cy = wh - 1;
    g_touch_x = w->cx; g_touch_y = w->cy;
    g_touch_active = 1;
    if (w->cursor_cb) w->cursor_cb(w, w->cx, w->cy);
    emit_mouse(w, GLFW_MOUSE_BUTTON_LEFT, GLFW_PRESS);
}
#endif

void glfwPollEvents(void)
{
    GLFWwindow *w = g_win;
    if (!w) return;
#ifdef __SWITCH__
    switch_poll_touch(w);
    if (!g_pad) {
        int count = 0;
        SDL_JoystickID *ids = SDL_GetGamepads(&count);
        if (ids) {
            if (count > 0) g_pad = SDL_OpenGamepad(ids[0]);
            SDL_free(ids);
        }
    }
#endif
    SDL_Event ev;
    while (SDL_PollEvent(&ev)) {
        switch (ev.type) {
        case SDL_EVENT_QUIT:
            w->should_close = 1;
            break;
        case SDL_EVENT_WINDOW_RESIZED:
        case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
            SDL_GetWindowSizeInPixels(w->win, &w->fbw, &w->fbh);
            break;
        case SDL_EVENT_MOUSE_MOTION:
            w->cx = ev.motion.x; w->cy = ev.motion.y;
            if (w->cursor_cb) w->cursor_cb(w, w->cx, w->cy);
            break;
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
        case SDL_EVENT_MOUSE_BUTTON_UP: {
            int b = ev.button.button;
            int fb = b == SDL_BUTTON_LEFT ? GLFW_MOUSE_BUTTON_LEFT :
                     b == SDL_BUTTON_RIGHT ? GLFW_MOUSE_BUTTON_RIGHT : GLFW_MOUSE_BUTTON_MIDDLE;
            emit_mouse(w, fb, ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN ? GLFW_PRESS : GLFW_RELEASE);
            break;
        }
        case SDL_EVENT_KEY_DOWN:
        case SDL_EVENT_KEY_UP:
            if (ev.key.repeat) break;
            emit_key(w, map_key(ev.key.key), ev.type == SDL_EVENT_KEY_DOWN ? GLFW_PRESS : GLFW_RELEASE);
            break;
#ifndef __SWITCH__
        case SDL_EVENT_FINGER_DOWN: {
            int ww = 1280, wh = 720;
            SDL_GetWindowSize(w->win, &ww, &wh);
            move_cursor(w, ev.tfinger.x * ww - w->cx, ev.tfinger.y * wh - w->cy);
            emit_mouse(w, GLFW_MOUSE_BUTTON_LEFT, GLFW_PRESS);
            break;
        }
        case SDL_EVENT_FINGER_MOTION: {
            int ww = 1280, wh = 720;
            SDL_GetWindowSize(w->win, &ww, &wh);
            move_cursor(w, ev.tfinger.x * ww - w->cx, ev.tfinger.y * wh - w->cy);
            break;
        }
        case SDL_EVENT_FINGER_UP:
            emit_mouse(w, GLFW_MOUSE_BUTTON_LEFT, GLFW_RELEASE);
            break;
#endif
        case SDL_EVENT_GAMEPAD_ADDED:
            if (!g_pad) g_pad = SDL_OpenGamepad(ev.gdevice.which);
            break;
        case SDL_EVENT_GAMEPAD_AXIS_MOTION: {
            int a = ev.gaxis.axis; float v = ev.gaxis.value / 32767.0f;
            if (v > -0.2f && v < 0.2f) v = 0.0f;
            if (a == SDL_GAMEPAD_AXIS_LEFTX) axis_sx = v;
            else if (a == SDL_GAMEPAD_AXIS_LEFTY) axis_sy = v;
            break;
        }
        case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
        case SDL_EVENT_GAMEPAD_BUTTON_UP: {
            int down = ev.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN;
            int act = down ? GLFW_PRESS : GLFW_RELEASE;
            switch (ev.gbutton.button) {
            case SDL_GAMEPAD_BUTTON_SOUTH: emit_mouse(w, GLFW_MOUSE_BUTTON_LEFT, act); break;
            case SDL_GAMEPAD_BUTTON_EAST: emit_mouse(w, GLFW_MOUSE_BUTTON_RIGHT, act); break;
            case SDL_GAMEPAD_BUTTON_START: emit_key(w, GLFW_KEY_ENTER, act); break;
            case SDL_GAMEPAD_BUTTON_BACK: emit_key(w, GLFW_KEY_ESCAPE, act); break;
            case SDL_GAMEPAD_BUTTON_DPAD_UP: emit_key(w, GLFW_KEY_UP, act); break;
            case SDL_GAMEPAD_BUTTON_DPAD_DOWN: emit_key(w, GLFW_KEY_DOWN, act); break;
            case SDL_GAMEPAD_BUTTON_DPAD_LEFT: emit_key(w, GLFW_KEY_LEFT, act); break;
            case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: emit_key(w, GLFW_KEY_RIGHT, act); break;
            default: break;
            }
            break;
        }
        default: break;
        }
    }
    if (axis_sx != 0.0f || axis_sy != 0.0f) {
        move_cursor(w, axis_sx * 14.0f, axis_sy * 14.0f);
    }
}
