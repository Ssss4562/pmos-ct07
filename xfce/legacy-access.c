// Linux 3.18 has no faccessat2. GIO checks for existence without following symlinks.
#define _GNU_SOURCE
#include <sys/stat.h>
#include <unistd.h>
#include <dlfcn.h>
#include <fcntl.h>
int faccessat(int fd, const char *path, int mode, int flags)
{
    if (mode == F_OK && !(flags & ~(AT_EACCESS | AT_SYMLINK_NOFOLLOW))) {
        struct stat st;
        return fstatat(fd, path, &st, flags & AT_SYMLINK_NOFOLLOW);
    }
    int (*next)(int,const char*,int,int) = dlsym(RTLD_NEXT, "faccessat");
    return next(fd, path, mode, flags);
}
