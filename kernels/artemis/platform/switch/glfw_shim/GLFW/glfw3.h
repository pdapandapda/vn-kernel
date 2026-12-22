/* Minimal GLFW 3.3 API subset implemented on SDL3 for the Switch host. */
#pragma once
#ifdef __cplusplus
extern "C" {
#endif

#define GLFW_VERSION_MAJOR 3
#define GLFW_VERSION_MINOR 3
#define GLFW_VERSION_REVISION 0
#define GLFW_TRUE 1
#define GLFW_FALSE 0
#define GLFW_ANY_PLATFORM 0
#define GLFW_PLATFORM_WAYLAND 0x00050003
#define GLFW_PLATFORM_X11 0x00050004

#define GLFW_OPENGL_ES_API 0x00030002
#define GLFW_EGL_CONTEXT_API 0x00036002
#define GLFW_CLIENT_API 0x00022001
#define GLFW_CONTEXT_CREATION_API 0x0002200B
#define GLFW_CONTEXT_VERSION_MAJOR 0x00022002
#define GLFW_CONTEXT_VERSION_MINOR 0x00022003
#define GLFW_RESIZABLE 0x00020003
#define GLFW_ICONIFIED 0x00020005
#define GLFW_PRESS 1
#define GLFW_RELEASE 0
#define GLFW_MOUSE_BUTTON_LEFT 0
#define GLFW_MOUSE_BUTTON_RIGHT 1
#define GLFW_MOUSE_BUTTON_MIDDLE 2
#define GLFW_PLATFORM 0x00050001

#define GLFW_KEY_SPACE 32
#define GLFW_KEY_A 65
#define GLFW_KEY_C 67
#define GLFW_KEY_L 76
#define GLFW_KEY_S 83
#define GLFW_KEY_V 86
#define GLFW_KEY_X 88
#define GLFW_KEY_Z 90
#define GLFW_KEY_ESCAPE 256
#define GLFW_KEY_ENTER 257
#define GLFW_KEY_BACKSPACE 259
#define GLFW_KEY_INSERT 260
#define GLFW_KEY_DELETE 261
#define GLFW_KEY_RIGHT 262
#define GLFW_KEY_LEFT 263
#define GLFW_KEY_DOWN 264
#define GLFW_KEY_UP 265
#define GLFW_KEY_PAGE_UP 266
#define GLFW_KEY_PAGE_DOWN 267
#define GLFW_KEY_F1 290
#define GLFW_KEY_F2 291
#define GLFW_KEY_F3 292
#define GLFW_KEY_F4 293
#define GLFW_KEY_F5 294
#define GLFW_KEY_F6 295
#define GLFW_KEY_F7 296
#define GLFW_KEY_F8 297
#define GLFW_KEY_KP_0 320
#define GLFW_KEY_KP_1 321
#define GLFW_KEY_KP_2 322
#define GLFW_KEY_KP_3 323
#define GLFW_KEY_KP_4 324
#define GLFW_KEY_KP_5 325
#define GLFW_KEY_KP_6 326
#define GLFW_KEY_KP_7 327
#define GLFW_KEY_KP_8 328
#define GLFW_KEY_KP_9 329
#define GLFW_KEY_KP_DECIMAL 330
#define GLFW_KEY_KP_DIVIDE 331
#define GLFW_KEY_KP_MULTIPLY 332
#define GLFW_KEY_KP_SUBTRACT 333
#define GLFW_KEY_KP_ADD 334
#define GLFW_KEY_KP_ENTER 335
#define GLFW_KEY_LEFT_SHIFT 340
#define GLFW_KEY_LEFT_CONTROL 341
#define GLFW_KEY_LEFT_ALT 342
#define GLFW_KEY_RIGHT_SHIFT 344
#define GLFW_KEY_RIGHT_CONTROL 345
#define GLFW_KEY_RIGHT_ALT 346

typedef struct GLFWwindow GLFWwindow;
typedef struct GLFWmonitor GLFWmonitor;
typedef struct GLFWvidmode { int width, height, redBits, greenBits, blueBits, refreshRate; } GLFWvidmode;
typedef void (*GLFWerrorfun)(int, const char *);
typedef void (*GLFWcursorposfun)(GLFWwindow *, double, double);
typedef void (*GLFWmousebuttonfun)(GLFWwindow *, int, int, int);
typedef void (*GLFWkeyfun)(GLFWwindow *, int, int, int, int);

void glfwInitHint(int hint, int value);
void glfwDefaultWindowHints(void);
void glfwWindowHint(int hint, int value);
int glfwInit(void);
void glfwTerminate(void);
GLFWwindow *glfwCreateWindow(int width, int height, const char *title, GLFWmonitor *monitor, GLFWwindow *share);
void glfwDestroyWindow(GLFWwindow *win);
void glfwMakeContextCurrent(GLFWwindow *win);
void glfwSwapInterval(int interval);
void glfwSwapBuffers(GLFWwindow *win);
void glfwPollEvents(void);
int glfwWindowShouldClose(GLFWwindow *win);
void glfwGetWindowSize(GLFWwindow *win, int *w, int *h);
void glfwGetFramebufferSize(GLFWwindow *win, int *w, int *h);
int glfwGetWindowAttrib(GLFWwindow *win, int attrib);
void glfwGetCursorPos(GLFWwindow *win, double *x, double *y);
void glfwSetErrorCallback(GLFWerrorfun cb);
void glfwSetCursorPosCallback(GLFWwindow *win, GLFWcursorposfun cb);
void glfwSetMouseButtonCallback(GLFWwindow *win, GLFWmousebuttonfun cb);
void glfwSetKeyCallback(GLFWwindow *win, GLFWkeyfun cb);
int glfwGetPlatform(void);
GLFWmonitor *glfwGetPrimaryMonitor(void);
const GLFWvidmode *glfwGetVideoMode(GLFWmonitor *mon);
GLFWmonitor *glfwGetWindowMonitor(GLFWwindow *win);
void glfwGetWindowPos(GLFWwindow *win, int *x, int *y);
void glfwSetWindowMonitor(GLFWwindow *win, GLFWmonitor *mon, int x, int y, int w, int h, int refresh);
void glfwIconifyWindow(GLFWwindow *win);

#ifdef __cplusplus
}
#endif
