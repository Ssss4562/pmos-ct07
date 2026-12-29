#include <assert.h>
#include <stdarg.h>
#include <sys/ioctl.h>
static char output[128];
static int n;
static int inject_test(int fd, unsigned long req, ...) {
    va_list ap; va_start(ap,req);
    assert(req==TIOCSTI);
    output[n++]=*va_arg(ap,char *);
    va_end(ap);
    return 0;
}
#define ioctl inject_test
#define main daemon_main
#include "keypad.c"
#undef main
int main(void) {
    g_tty=4;
    handle_key(KEY_2); handle_key(KEY_2); handle_key(KEY_RIGHT);
    handle_key(KEY_2); handle_key(KEY_0); handle_key(KEY_0);
    handle_key(KEY_3); handle_key(KPD_POUND); handle_key(KPD_OK);
    assert(!strcmp(output,"ba  \r"));
    for (int i=0;i<10;i++) handle_key(KEY_1);
    handle_key(KEY_RIGHT);
    assert(output[n-1]=='.');
    g_mode=M_NUM; handle_key(KEY_0); handle_key(KEY_3);
    assert(!strcmp(output,"ba  \r.03"));
    g_mode=M_RU; handle_key(KEY_2); handle_key(KEY_RIGHT);
    assert(!strcmp(output,"ba  \r.03а"));
    assert(MULTITAP_MS==360);
    puts("keypad OK");
}
