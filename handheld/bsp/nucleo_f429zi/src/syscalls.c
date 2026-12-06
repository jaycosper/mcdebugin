// newlib system calls not covered by nosys.specs' silent stubs. vsnprintf pulls in newlib's
// reentrant I/O layer, which references these; defining them removes the linker's "not
// implemented" warnings and makes printf/puts go to the console.
#include <errno.h>
#include <stddef.h>

#include "console.h"

// Prototypes as newlib's nosys stubs define them (no system header declares them).
int _write(int fd, const char *buf, int len);
int _read(int fd, char *buf, int len);
int _close(int fd);
int _lseek(int fd, int offset, int whence);

int _write(int fd, const char *buf, int len) {
    if (fd != 1 && fd != 2) {
        errno = EBADF;
        return -1;
    }
    console_write(buf, (size_t)len);
    return len;
}

int _read(int fd, char *buf, int len) {
    (void)fd;
    (void)buf;
    (void)len;
    errno = ENOSYS;
    return -1;
}

int _close(int fd) {
    (void)fd;
    errno = EBADF;
    return -1;
}

int _lseek(int fd, int offset, int whence) {
    (void)fd;
    (void)offset;
    (void)whence;
    errno = ESPIPE;
    return -1;
}
