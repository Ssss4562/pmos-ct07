// CT07 X11 input bridge. Run as the desktop user with the keypad on stdin.
#include <linux/input.h>
#include <X11/Xlib.h>
#include <X11/keysym.h>
#include <X11/XKBlib.h>
#include <X11/extensions/XTest.h>
#include <sys/ioctl.h>
#include <poll.h>
#include <time.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static Display *d;
static int text_mode, last = -1, index_in_key;
static long long deadline, hide_at;
static Window badge;
static int testing, sent;
static KeySym checked;
static long long millis(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000LL + ts.tv_nsec / 1000000;
}
static void show_mode(void)
{
    static const char *names[] = {"123", "abc", "ABC"};
    static GC ink;
    if (!badge) {
        XSetWindowAttributes attrs = {.override_redirect = True};
        badge = XCreateSimpleWindow(d, DefaultRootWindow(d), 159, 2, 36, 20, 0,
                                    0, 0x20665a);
        XChangeWindowAttributes(d, badge, CWOverrideRedirect, &attrs);
        ink = XCreateGC(d, badge, 0, NULL);
        XSetForeground(d, ink, 0xffffff);
    }
    XMapRaised(d, badge);
    XClearWindow(d, badge);
    XDrawString(d, badge, ink, 9, 14, names[text_mode], 3);
    hide_at = millis() + 1200;
}
static void key(KeySym symbol, KeySym mod)
{
    KeyCode code = XKeysymToKeycode(d, symbol);
    if (testing) {
        sent++;
        checked = code && !mod ? XkbKeycodeToKeysym(d, code, 0, 0) : NoSymbol;
        return;
    }
    if (!code) return;
    if (mod) XTestFakeKeyEvent(d, XKeysymToKeycode(d, mod), True, 0);
    XTestFakeKeyEvent(d, code, True, 0);
    XTestFakeKeyEvent(d, code, False, 0);
    if (mod) XTestFakeKeyEvent(d, XKeysymToKeycode(d, mod), False, 0);
}
static void click(int b)
{
    XTestFakeButtonEvent(d, b, True, 0);
    XTestFakeButtonEvent(d, b, False, 0);
}
static void press(int code)
{
    static const char *letters[] = {" 0", ".,/-1", "abc2", "def3", "ghi4",
                                    "jkl5", "mno6", "pqrs7", "tuv8", "wxyz9"};
    if (code >= KEY_1 && code <= KEY_0) {
        int n = (code == KEY_0) ? 0 : code - KEY_1 + 1;
        if (!text_mode) {
            key(XK_0 + n, 0);
            last = -1;
            return;
        }
        if (n == last && millis() < deadline) {
            key(XK_BackSpace, 0);
            if (!letters[n][++index_in_key]) index_in_key = 0;
        } else index_in_key = 0;
        char ch = letters[n][index_in_key];
        key(ch, text_mode == 2 && ch >= 'a' && ch <= 'z' ? XK_Shift_L : 0);
        last = n;
        deadline = millis() + 650;
        return;
    }
    last = -1;
    switch (code) {
        case KEY_SWITCHVIDEOMODE:
            text_mode = (text_mode + 1) % 3;
            show_mode();
            break;
        case KEY_NUMERIC_POUND: key(XK_BackSpace, 0); break;
        case KEY_OK: click(1); break;
        case KEY_LEFTALT: XTestFakeMotionEvent(d, 0, 12, 12, 0); click(1); break;
        case KEY_RIGHTALT: click(3); break;
        case KEY_SEND: key(XK_Return, 0); break;
        case KEY_POWER: key(XK_Escape, 0); break;
        case KEY_VOLUMEUP: click(4); break;
        case KEY_VOLUMEDOWN: click(5); break;
    }
}
static int move(int code, int step)
{
    int dx = (code == KEY_RIGHT) - (code == KEY_LEFT);
    int dy = (code == KEY_DOWN) - (code == KEY_UP);
    if (!dx && !dy) return 0;
    last = -1;
    XTestFakeRelativeMotionEvent(d, dx*step, dy*step, 0);
    return 1;
}
int main(int argc, char **argv)
{
    // Compat evdev ABI on the 64-bit MTK kernel always uses 32-bit timeval.
    struct { unsigned sec, usec; unsigned short type, code; int value; } ev;
    int held = 0, a, b, c, e;
    long long next = 0;
    struct pollfd p = {0, POLLIN, 0};
    char name[80] = {0};
    d = XOpenDisplay(NULL);
    if (!d || !XTestQueryExtension(d, &a, &b, &c, &e)) return 1;
    if (argc == 2 && !strcmp(argv[1], "--test")) {
        // Check the actual X keyboard map without sending anything to a window.
        testing = 1;
        for (int n = 0; n < 10; n++) {
            sent = 0;
            press(n ? KEY_1 + n - 1 : KEY_0);
            if (sent != 1 || checked != (KeySym)(XK_0 + n)) return 2;
        }
        press(KEY_SEND);
        if (checked != XK_Return) return 3;
        press(KEY_NUMERIC_POUND);
        if (checked != XK_BackSpace) return 4;
        puts("XKB: 0123456789, Enter, Backspace OK");
        return 0;
    }
    if (ioctl(0, EVIOCGNAME(sizeof(name)-1), name) < 0 || strcmp(name, "mtk-kpd") ||
        ioctl(0, EVIOCGRAB, 1) < 0) { perror("mtk-kpd"); return 1; }
    fprintf(stderr, "grabbed %s\n", name);
    show_mode();
    XFlush(d);
    for (;;) {
        long long now = millis();
        if (held && now >= next) {
            move(held, 9);
            XFlush(d);
            next = now + 65;
        }
        if (hide_at && now >= hide_at) {
            XUnmapWindow(d, badge);
            XFlush(d);
            hide_at = 0;
        }
        long long wake = held ? next : 0;
        if (hide_at && (!wake || hide_at < wake)) wake = hide_at;
        int r = poll(&p, 1, wake ? (int)(wake - now) : -1);
        if (!r || (r < 0 && errno == EINTR)) continue;
        if (r < 0 || !(p.revents & POLLIN) || read(0, &ev, sizeof ev) != sizeof ev) return 1;
        if (ev.type == EV_SYN && ev.code == SYN_DROPPED) held = 0;
        if (ev.type != EV_KEY) continue;
        if (ev.value == 0 && held == ev.code) held = 0;
        if (ev.value != 1) continue;
        if (move(ev.code, 5)) {
            held = ev.code;
            next = millis() + 300;
        } else press(ev.code);
        XFlush(d);
    }
}
