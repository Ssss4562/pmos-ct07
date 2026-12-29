// SPDX-License-Identifier: GPL-2.0-only
/* Alpine aarch64 on CT07's shipped 3.18.140. The two vendor PCM drivers
 * have copy(), but page() uses an uninitialised dummy_page pointer.
 * Keep applications on RW until the patched kernel has been installed.
 */
#define _GNU_SOURCE
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/utsname.h>
#include <sound/asound.h>
#include <errno.h>
#include <dlfcn.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static int legacy;
__attribute__((constructor)) static void check_kernel(void)
{
    struct utsname u;
    legacy = uname(&u) == 0 && !strcmp(u.release, "3.18.140");
}

static int vendor_pcm(int fd)
{
    char path[64];
    char link[64];
    int n;
    if (!legacy || fd < 0) return 0;
    snprintf(path, sizeof(path), "/proc/self/fd/%d", fd);
    n = readlink(path, link, sizeof(link) - 1);
    if (n <= 0) return 0;
    link[n] = 0;
    return !strcmp(link, "/dev/snd/pcmC0D8p") || !strcmp(link, "/dev/snd/pcmC0D1c");
}

/* On AArch64 argument three is passed in x2, even for variadic libc ioctl. */
int ct07_ioctl(int, int, uintptr_t) __asm__("ioctl");
int ct07_ioctl(int fd, int request, uintptr_t arg)
{
    int (*next)(int, int, ...) = dlsym(RTLD_NEXT, "ioctl");
    unsigned int op = request;
    if ((op == SNDRV_PCM_IOCTL_HW_REFINE || op == SNDRV_PCM_IOCTL_HW_PARAMS) &&
        arg && vendor_pcm(fd)) {
        struct snd_pcm_hw_params *p = (void *)arg;
        p->masks[0].bits[0] &= ~7U;
        p->rmask |= 1U << SNDRV_PCM_HW_PARAM_ACCESS;
        int ret = next(fd, request, p);
        if (!ret) p->info &= ~(SNDRV_PCM_INFO_MMAP | SNDRV_PCM_INFO_MMAP_VALID);
        return ret;
    }
    return next(fd, request, arg);
}

void *mmap(void *addr, size_t len, int prot, int flags, int fd, off_t off)
{
    if (!off && (flags & MAP_SHARED) && vendor_pcm(fd)) {
        errno = ENODEV;
        return MAP_FAILED;
    }
    void *(*next)(void *,size_t,int,int,int,off_t) = dlsym(RTLD_NEXT, "mmap");
    return next(addr, len, prot, flags, fd, off);
}
