/* POSIX bits newlib's Horizon libc lacks but artemis references. */
#include <errno.h>
#include <stddef.h>
#include <sys/types.h>
#include <unistd.h>

ssize_t pread(int fd, void *buf, size_t count, off_t offset)
{
    off_t cur = lseek(fd, 0, SEEK_CUR);
    if (cur == (off_t)-1) return -1;
    if (lseek(fd, offset, SEEK_SET) == (off_t)-1) return -1;
    ssize_t r = read(fd, buf, count);
    lseek(fd, cur, SEEK_SET);
    return r;
}

int pipe(int fds[2]) { (void)fds; errno = ENOSYS; return -1; }
pid_t waitpid(pid_t pid, int *status, int options) { (void)pid; (void)status; (void)options; errno = ENOSYS; return -1; }
int execvp(const char *file, char *const argv[]) { (void)file; (void)argv; errno = ENOSYS; return -1; }
