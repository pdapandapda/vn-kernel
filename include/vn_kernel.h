/*
 * vn_kernel.h - common C ABI shared by the unified frontend (vnrun) and the
 * three emulator kernels (lune / advhd / krkr).
 *
 * Each kernel is built as a shared library exporting exactly one C symbol:
 *
 *     const vn_kernel_api *vn_kernel_get_api(void);
 *
 * The frontend dlopen()s the library chosen for a game, checks
 * abi_version, and calls api->run().
 *
 * run() argument convention:
 *     argv[0] = kernel id ("lune" / "advhd" / "krkr")
 *     argv[1] = path given by the user on the frontend command line
 *               (kernel wrapper normalises it to its native entry point)
 *     argv[2..] = extra arguments forwarded verbatim
 *     argv[argc] = NULL
 * Returns the kernel's process-style exit code (0 = clean exit).
 */
#ifndef VN_KERNEL_H
#define VN_KERNEL_H

#include <stdint.h>

#if defined(_WIN32)
#define VN_KERNEL_EXPORT __declspec(dllexport)
#elif defined(__GNUC__) || defined(__clang__)
#define VN_KERNEL_EXPORT __attribute__((visibility("default")))
#else
#define VN_KERNEL_EXPORT
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define VN_KERNEL_ABI_VERSION 1u

typedef struct vn_kernel_api {
    uint32_t abi_version;      /* must equal VN_KERNEL_ABI_VERSION */
    const char *id;            /* short id used by --kernel, e.g. "lune" */
    const char *name;          /* human readable name */
    const char *description;   /* one-line description shown by --list */
    int (*run)(int argc, char **argv);
} vn_kernel_api;

typedef const vn_kernel_api *(*vn_kernel_get_api_fn)(void);

/* Exported entry point of every kernel shared library (C linkage). */
VN_KERNEL_EXPORT const vn_kernel_api *vn_kernel_get_api(void);

#ifdef __cplusplus
}
#endif

#endif /* VN_KERNEL_H */
