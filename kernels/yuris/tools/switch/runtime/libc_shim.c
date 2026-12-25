/* ABI shims between Rust std's bundled libc (0.2.178) and devkitA64 newlib.
 *
 * reason:
 *   -Zbuild-std compiles std against rust-src/library/Cargo.lock, which pins
 *   crates.io `libc 0.2.178`. That release models horizon+aarch64 with
 *   Linux-ish types (dev_t = u32, ino_t = u32, blkcnt_t = i32, blksize_t = i32),
 *   while devkitA64's newlib uses `struct stat { dev_t: short, ino_t: unsigned
 *   short, ... }` and `struct dirent { ino_t: unsigned short, u_char d_type,
 *   char d_name[256] }`.
 *   The result is that every std::fs path (metadata/is_dir/read_dir/...)
 *   reads st_mode from the wrong offset and dirent names are shifted by two
 *   bytes (e.g. "save" -> "ve", "data.ypf" -> "ta.ypf").
 *
 *   We cannot patch libc for std through [patch.crates-io] (the workspace also
 *   needs libc >= 0.2.182 for desktop crates), so wrap the four symbols std
 *   calls with the mismatching structs and convert layouts in C.
 *   Linked with: -Wl,--wrap=stat -Wl,--wrap=lstat -Wl,--wrap=fstat
 *                -Wl,--wrap=readdir_r
 */

#include <dirent.h>
#include <errno.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <sys/reent.h>
#include <sys/stat.h>
#include <sys/types.h>

typedef struct {
    int64_t tv_sec;
    int64_t tv_nsec;
} rust_timespec;

/* libc 0.2.178: src/unix/newlib/horizon/mod.rs :: struct stat */
typedef struct {
    uint32_t st_dev;
    uint32_t st_ino;
    uint32_t st_mode;
    uint16_t st_nlink;
    uint16_t st_uid;
    uint16_t st_gid;
    uint16_t __pad0;
    uint32_t st_rdev;
    int64_t st_size;
    rust_timespec st_atim;
    rust_timespec st_mtim;
    rust_timespec st_ctim;
    int32_t st_blksize;
    int32_t st_blocks;
    int64_t st_spare4[2];
} rust_stat;

/* libc 0.2.178: src/unix/newlib/generic.rs :: struct dirent */
typedef struct {
    uint32_t d_ino;
    uint8_t d_type;
    char d_name[256];
} rust_dirent;

_Static_assert(sizeof(rust_stat) == sizeof(struct stat), "rust_stat size");
_Static_assert(offsetof(rust_stat, st_mode) == 8, "rust_stat::st_mode off");
_Static_assert(offsetof(rust_stat, st_size) == 24, "rust_stat::st_size off");
_Static_assert(offsetof(rust_stat, st_atim) == 32, "rust_stat::st_atim off");
_Static_assert(offsetof(rust_stat, st_ctim) == 64, "rust_stat::st_ctim off");
_Static_assert(sizeof(rust_dirent) == 264, "rust_dirent size");
_Static_assert(offsetof(rust_dirent, d_name) == 5, "rust_dirent::d_name off");

extern int __real_stat(const char *path, struct stat *st);
extern int __real_lstat(const char *path, struct stat *st);
extern int __real_fstat(int fd, struct stat *st);
extern int __real_readdir_r(DIR *dirp, struct dirent *entry,
                            struct dirent **result);

static void convert_stat(const struct stat *src, rust_stat *dst) {
    memset(dst, 0, sizeof(*dst));
    dst->st_dev = (uint32_t)src->st_dev;
    dst->st_ino = (uint32_t)src->st_ino;
    dst->st_mode = (uint32_t)src->st_mode;
    dst->st_nlink = (uint16_t)src->st_nlink;
    dst->st_uid = (uint16_t)src->st_uid;
    dst->st_gid = (uint16_t)src->st_gid;
    dst->st_rdev = (uint32_t)src->st_rdev;
    dst->st_size = (int64_t)src->st_size;
    dst->st_atim.tv_sec = (int64_t)src->st_atim.tv_sec;
    dst->st_atim.tv_nsec = (int64_t)src->st_atim.tv_nsec;
    dst->st_mtim.tv_sec = (int64_t)src->st_mtim.tv_sec;
    dst->st_mtim.tv_nsec = (int64_t)src->st_mtim.tv_nsec;
    dst->st_ctim.tv_sec = (int64_t)src->st_ctim.tv_sec;
    dst->st_ctim.tv_nsec = (int64_t)src->st_ctim.tv_nsec;
    dst->st_blksize = (int32_t)src->st_blksize;
    dst->st_blocks = (int32_t)src->st_blocks;
}

int __wrap_stat(const char *path, void *buf) {
    struct stat st;
    memset(&st, 0, sizeof(st));
    int rc = __real_stat(path, &st);
    if (rc == 0 && buf) convert_stat(&st, (rust_stat *)buf);
    return rc;
}

int __wrap_lstat(const char *path, void *buf) {
    struct stat st;
    memset(&st, 0, sizeof(st));
    int rc = __real_lstat(path, &st);
    if (rc == 0 && buf) convert_stat(&st, (rust_stat *)buf);
    return rc;
}

int __wrap_fstat(int fd, void *buf) {
    struct stat st;
    memset(&st, 0, sizeof(st));
    int rc = __real_fstat(fd, &st);
    if (rc == 0 && buf) convert_stat(&st, (rust_stat *)buf);
    return rc;
}

int __wrap_readdir_r(DIR *dirp, void *entry, void **result) {
    struct dirent tmp;
    struct dirent *res = NULL;
    memset(&tmp, 0, sizeof(tmp));
    int rc = __real_readdir_r(dirp, &tmp, &res);
    if (res != NULL) {
        rust_dirent *dst = (rust_dirent *)entry;
        memset(dst, 0, sizeof(*dst));
        dst->d_ino = (uint32_t)tmp.d_ino;
        dst->d_type = tmp.d_type;
        memcpy(dst->d_name, tmp.d_name, sizeof(tmp.d_name));
        if (result) *result = entry;
    } else if (result) {
        *result = NULL;
    }
    return rc;
}

/* C shell's own callers (main.c) want the real newlib layout. */
int vn_stat_raw(const char *path, struct stat *st) {
    return __real_stat(path, st);
}

/* Horizon has no dynamic loader. libloading (pulled in by ash's optional
   "loaded" feature / wgpu-hal) references these libc entry points even though
   the runtime path never calls them (wgpu-hal uses the statically linked
   vkGetInstanceProcAddr on horizon). Provide failing stubs so the NRO links. */
void *dlopen(const char *filename, int flags) {
    (void)filename;
    (void)flags;
    return 0;
}

void *dlsym(void *handle, const char *symbol) {
    (void)handle;
    (void)symbol;
    return 0;
}

int dlclose(void *handle) {
    (void)handle;
    return 0;
}

char *dlerror(void) {
    return "dynamic loading is not supported on horizon";
}
