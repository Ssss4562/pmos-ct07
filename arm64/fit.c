// SPDX-License-Identifier: GPL-2.0-only
/* Fit newly focused application windows into the work area on a CT07. */
#include <X11/Xlib.h>
#include <X11/Xatom.h>
#include <X11/Xutil.h>
#include <unistd.h>
#include <string.h>

static Display *d;
static Window root;
static Atom active, type, normal, dialog, state, horiz, vert;
static int ignore_error(Display *display, XErrorEvent *event) { return 0; }

static unsigned long first(Window w, Atom prop)
{
    Atom actual;
    int format;
    unsigned long count, left, result = 0;
    unsigned char *data = NULL;
    if (XGetWindowProperty(d, w, prop, 0, 1, False, AnyPropertyType,
                           &actual, &format, &count, &left, &data) == Success &&
        format == 32 && count && data)
        result = *(unsigned long *)data;
    if (data) XFree(data);
    return result;
}

static void fit(void)
{
    Window w = first(root, active);
    if (!w || w == root) return;
    Atom t = first(w, type);
    if (t && t != normal && t != dialog) return;
    XWindowAttributes attr;
    if (!XGetWindowAttributes(d, w, &attr) || attr.override_redirect ||
        attr.map_state != IsViewable) return;
    if (attr.width <= 230 && attr.height <= 265) return;
    if (attr.width == 240 && (attr.height == 271 || attr.height == 295)) return;
    XSizeHints hints = {0};
    long supplied;
    if (XGetWMNormalHints(d, w, &hints, &supplied)) {
        if ((hints.flags & PMinSize) && (hints.min_width > 220 || hints.min_height > 264)) {
            hints.min_width = 100;
            hints.min_height = 80;
            hints.flags &= ~(PBaseSize | PAspect);
            XSetWMNormalHints(d, w, &hints);
        }
    }
    if (t == dialog) {
        XMoveResizeWindow(d, w, 2, 26, attr.width > 234 ? 234 : attr.width,
                          attr.height > 266 ? 266 : attr.height);
    } else {
        XEvent e = {0};
        e.xclient.type = ClientMessage;
        e.xclient.window = w;
        e.xclient.message_type = state;
        e.xclient.format = 32;
        e.xclient.data.l[0] = 1;
        e.xclient.data.l[1] = horiz;
        e.xclient.data.l[2] = vert;
        e.xclient.data.l[3] = 2;
        XSendEvent(d, root, False, SubstructureRedirectMask | SubstructureNotifyMask, &e);
    }
    XFlush(d);
}

int main(void)
{
    d = XOpenDisplay(NULL);
    if (!d) return 1;
    root = DefaultRootWindow(d);
    XSetErrorHandler(ignore_error);
    active = XInternAtom(d, "_NET_ACTIVE_WINDOW", False);
    type = XInternAtom(d, "_NET_WM_WINDOW_TYPE", False);
    normal = XInternAtom(d, "_NET_WM_WINDOW_TYPE_NORMAL", False);
    dialog = XInternAtom(d, "_NET_WM_WINDOW_TYPE_DIALOG", False);
    state = XInternAtom(d, "_NET_WM_STATE", False);
    horiz = XInternAtom(d, "_NET_WM_STATE_MAXIMIZED_HORZ", False);
    vert = XInternAtom(d, "_NET_WM_STATE_MAXIMIZED_VERT", False);
    XSelectInput(d, root, PropertyChangeMask);
    fit();
    for (;;) {
        XEvent e;
        XNextEvent(d, &e);
        if (e.type == PropertyNotify && e.xproperty.atom == active) {
            usleep(180000);
            fit();
            usleep(550000);
            fit();
        }
    }
}
