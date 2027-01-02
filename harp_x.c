#ifdef HARP_BUILD_LINUX

#include <dirent.h>
#include <stdio.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/Xatom.h>
#include <X11/extensions/XInput2.h>
#include <X11/extensions/Xcomposite.h>
#include <X11/extensions/Xdamage.h>
#include <X11/extensions/Xfixes.h>
#include <X11/extensions/shape.h>
#include <X11/keysym.h>
#include <dbus/dbus.h>
#include <X11/XF86keysym.h>
#include <security/pam_appl.h>
#include <linux/input.h>
#include "harp_platform.h"
#include "harp_input.h"
#include "harp_wm.h"
#include "harp_anim.h"
#include "harp_draw.h"
#include "harp_menu.h"
#include "harp_shell.h"
#include "harp_panels.h"

typedef struct
{
    Window win;
    Damage damage;
    int dirty, x, y, w, h, bw, bh, full, max, rx, ry, rw, rh;
} client_t;

static Display *dpy;
static Window root, overlay, sink, focus_now;
static client_t clients[MAX_WINDOWS];
static socket_file_t socks[MAX_WINDOWS];
static uint32_t *pixels, *output;
static XImage *img;
static GC gc;
static int sw, sh, xi_op, damage_ev, modal, wm_taken;
static int kbd[2], mouse[2];
static uint32_t *shown;
static int adopted, stale;
static uint32_t *seen, composed_at;
static Window check;

#define ATOMS(X) X(WM_STATE) X(WM_CHANGE_STATE) X(WM_PROTOCOLS) X(WM_DELETE_WINDOW) X(WM_TAKE_FOCUS) X(UTF8_STRING) \
    X(_NET_SUPPORTED) X(_NET_SUPPORTING_WM_CHECK) X(_NET_WM_NAME) X(_NET_WM_PID) X(_NET_CLIENT_LIST) X(_NET_ACTIVE_WINDOW) \
    X(_NET_CLOSE_WINDOW) X(_NET_WM_STATE) X(_NET_WM_STATE_FULLSCREEN) X(_NET_WM_STATE_MAXIMIZED_VERT) X(_NET_WM_STATE_MAXIMIZED_HORZ)
#define DECLARE(a) static Atom a_##a;
#define INTERN(a) a_##a = XInternAtom(dpy, #a, False);
ATOMS(DECLARE)

static const KeySym combos[] = {XK_Return, XK_q, XK_f, XK_Up, XK_l, XK_Left, XK_Right, XK_Down, XK_d, XK_t, XK_1, XK_2, XK_3, XK_4, XK_slash, XK_v};
static const KeySym media[] = {XF86XK_AudioRaiseVolume, XF86XK_AudioLowerVolume, XF86XK_AudioMute, XK_Print};

static int find(Window win)
{
    for (int i = 0; i < MAX_WINDOWS; i++)
        if (windows[i].active && clients[i].win == win)
            return i;
    return -1;
}

static void run(const char *cmd)
{
    char *argv[] = {(char *)cmd, NULL};
    zen_spawn(cmd, argv);
}

const char *harp_linux_root(void)
{
    static char root[512];
    if (*root)
        return root;
    const char *home = getenv("HOME"), *data = getenv("HARP_DATA");
    snprintf(root, sizeof(root), "%s/.local/share/harp", home ? home : "/tmp");
    char cmd[1400];
    snprintf(cmd, sizeof(cmd), "mkdir -p '%s' && cp -rn '%s/.' '%s' 2>/dev/null", root, data ? data : HARP_DATA, root);
    if (system(cmd))
        fprintf(stderr, "harp: could not copy data from %s\n", data ? data : HARP_DATA);
    return root;
}

#define TERMINAL "${TERMINAL:-$(command -v x-terminal-emulator konsole gnome-terminal xfce4-terminal alacritty kitty xterm | head -n1)}"

void harp_linux_open(const char *what, const char *arg)
{
    pid_t pid = fork();
    if (pid)
        return;
    setsid();
    const char *dot = arg ? strrchr(arg, '.') : NULL;
    if (!strcmp(what, "console"))
        execl("/bin/sh", "sh", "-c", "exec " TERMINAL, (char *)NULL);
    else if (dot && !strcmp(dot, ".desktop"))
        execlp("gio", "gio", "launch", arg, (char *)NULL);
    else if (arg)
        execlp("xdg-open", "xdg-open", arg, (char *)NULL);
    else
        execlp(what, what, (char *)NULL);
    _exit(127);
}

static int read_line(const char *dir, const char *name, const char *leaf, char *out, size_t n)
{
    char path[512];
    snprintf(path, sizeof(path), "%s/%s/%s", dir, name, leaf);
    FILE *f = fopen(path, "r");
    int ok = f && fgets(out, (int)n, f);
    if (f)
        fclose(f);
    if (ok)
        out[strcspn(out, "\n")] = 0;
    return ok;
}

int zen_powerinfo(zen_powerinfo_t *p)
{
    static zen_powerinfo_t cache;
    static uint32_t at;
    uint32_t now = anim_now();
    if (!at || now - at > 3000)
    {
        at = now ? now : 1;
        memset(&cache, 0, sizeof(cache));
        const char *power = "/sys/class/power_supply", *net = "/sys/class/net";
        DIR *d = opendir(power);
        struct dirent *e;
        char s[32];
        while (d && (e = readdir(d)))
        {
            if (!read_line(power, e->d_name, "type", s, sizeof(s)) || strcmp(s, "Battery") ||
                !read_line(power, e->d_name, "capacity", s, sizeof(s)))
                continue;
            cache.flags |= ZEN_POWER_BATTERY;
            cache.percent = atoi(s);
            if (read_line(power, e->d_name, "status", s, sizeof(s)))
                cache.flags |= !strcmp(s, "Charging") ? ZEN_POWER_CHARGING | ZEN_POWER_AC : !strcmp(s, "Discharging") ? 0 : ZEN_POWER_AC;
        }
        if (d)
            closedir(d);
        d = opendir(net);
        while (d && (e = readdir(d)))
            if (strcmp(e->d_name, "lo") && read_line(net, e->d_name, "operstate", s, sizeof(s)) && !strcmp(s, "up"))
                cache.flags |= ZEN_POWER_NET;
        if (d)
            closedir(d);
    }
    *p = cache;
    return 0;
}

int zen_power(int restart)
{
    return system(restart ? "systemctl reboot" : "systemctl poweroff") ? -1 : 0;
}

static void cardinals(Window win, Atom prop, Atom type, const unsigned long *v, int n)
{
    XChangeProperty(dpy, win, prop, type, 32, PropModeReplace, (const unsigned char *)v, n);
}

static void publish_list(void)
{
    Window list[MAX_WINDOWS];
    int n = 0;
    for (int i = 0; i < MAX_WINDOWS; i++)
        if (windows[i].active)
            list[n++] = clients[i].win;
    cardinals(root, a__NET_CLIENT_LIST, XA_WINDOW, list, n);
}

static void publish_state(int i)
{
    Atom set[3];
    int n = 0;
    if (clients[i].full)
        set[n++] = a__NET_WM_STATE_FULLSCREEN;
    if (clients[i].max)
    {
        set[n++] = a__NET_WM_STATE_MAXIMIZED_VERT;
        set[n++] = a__NET_WM_STATE_MAXIMIZED_HORZ;
    }
    cardinals(clients[i].win, a__NET_WM_STATE, XA_ATOM, set, n);
}

static void retitle(int i)
{
    Atom type;
    int fmt;
    unsigned long n, left;
    unsigned char *data = NULL;
    char *title = windows[i].title;
    size_t max = sizeof(windows[i].title);
    if (!XGetWindowProperty(dpy, clients[i].win, a__NET_WM_NAME, 0, 64, False, a_UTF8_STRING, &type, &fmt, &n, &left, &data) && data && n)
        snprintf(title, max, "%s", (char *)data);
    else
    {
        char *name = NULL;
        if (XFetchName(dpy, clients[i].win, &name) && name)
        {
            snprintf(title, max, "%s", name);
            XFree(name);
        }
    }
    if (data)
        XFree(data);
    damage_all();
}

static void activate(int i)
{
    ws_switch(windows[i].ws);
    windows[i].minimized = 0;
    z_raise(i);
    set_focused_window(i);
    damage_all();
}

static void fullscreen(int i, int on)
{
    client_t *c = &clients[i];
    windows[i].full = c->full = on;
    if (on)
        XMoveResizeWindow(dpy, c->win, 0, 0, sw, sh);
    else
        XResizeWindow(dpy, c->win, windows[i].w, windows[i].h);
    c->x = -1;
    c->dirty = 1;
    publish_state(i);
    damage_all();
}

static void resize(int i, int w, int h)
{
    client_t *c = &clients[i];
    if (w < 1 || h < 1 || w > sw || h > sh)
        return;
    free(windows[i].shmbuf);
    windows[i].shmbuf = calloc((size_t)w * h, 4);
    windows[i].w = c->bw = w;
    windows[i].h = c->bh = h;
    XResizeWindow(dpy, c->win, w, h);
    c->dirty = 1;
    damage_all();
}

static void maximize(int i, int on)
{
    client_t *c = &clients[i];
    window_t *w = &windows[i];
    if (on == c->max)
        return;
    c->max = on;
    if (on)
    {
        c->rx = w->x, c->ry = w->y, c->rw = w->w, c->rh = w->h;
        w->x = 0, w->y = TOPBAR_H;
        resize(i, sw, work_bottom() - TITLEBAR_H);
    }
    else
    {
        w->x = c->rx, w->y = c->ry;
        resize(i, c->rw, c->rh);
    }
    publish_state(i);
}

static void shortcuts(void)
{
    unsigned locks[] = {0, LockMask, Mod2Mask, LockMask | Mod2Mask, ShiftMask, ShiftMask | Mod2Mask};
    for (size_t i = 0; i < sizeof(combos) / sizeof(*combos); i++)
        for (size_t m = 0; m < 6; m++)
            XGrabKey(dpy, XKeysymToKeycode(dpy, combos[i]), Mod4Mask | locks[m], root, True, GrabModeAsync, GrabModeAsync);
    for (size_t i = 0; i < sizeof(media) / sizeof(*media); i++)
        if (XKeysymToKeycode(dpy, media[i]))
            XGrabKey(dpy, XKeysymToKeycode(dpy, media[i]), AnyModifier, root, True, GrabModeAsync, GrabModeAsync);
}

static void shortcut(XKeyEvent *k)
{
    KeySym s = XLookupKeysym(k, 0);
    if (modal)
        return;
    int f = focused_win;
    if (s == XK_Return)
        harp_linux_open("console", NULL);
    if (f < 0 || !windows[f].active || windows[f].minimized)
        return;
    if (s == XK_q)
        send_close_req(f);
    else if (s == XK_f)
        fullscreen(f, !clients[f].full);
}

static Window tray[8];
static int tray_n;
static Atom a_tray;

static void tray_claim(void)
{
    a_tray = XInternAtom(dpy, "_NET_SYSTEM_TRAY_OPCODE", False);
    Atom own = XInternAtom(dpy, "_NET_SYSTEM_TRAY_S0", False), manager = XInternAtom(dpy, "MANAGER", False);
    XSetSelectionOwner(dpy, own, check, CurrentTime);
    XEvent e = {.xclient = {.type = ClientMessage, .window = root, .format = 32}};
    e.xclient.message_type = manager;
    e.xclient.data.l[0] = CurrentTime;
    e.xclient.data.l[1] = (long)own;
    e.xclient.data.l[2] = (long)check;
    XSendEvent(dpy, root, False, StructureNotifyMask, &e);
}

static int tray_has(Window win)
{
    for (int i = 0; i < tray_n; i++)
        if (tray[i] == win)
            return 1;
    return 0;
}

static void tray_dock(Window win)
{
    if (tray_n == 8 || tray_has(win))
        return;
    tray[tray_n++] = win;
    XSelectInput(dpy, win, StructureNotifyMask);
    XResizeWindow(dpy, win, 18, 18);
    XMapRaised(dpy, win);
    XEvent e = {.xclient = {.type = ClientMessage, .window = win, .format = 32}};
    e.xclient.message_type = XInternAtom(dpy, "_XEMBED", False);
    e.xclient.data.l[0] = CurrentTime;
    e.xclient.data.l[3] = (long)check;
    XSendEvent(dpy, win, False, NoEventMask, &e);
}

static void tray_drop(Window win)
{
    for (int i = 0; i < tray_n; i++)
        if (tray[i] == win)
        {
            shell_tray_remove(0x80000000u | (uint32_t)win);
            tray[i] = tray[--tray_n];
            return;
        }
}

static char owned[1024];
static Atom a_clip, a_targets, a_paste;
static int clip_event;

static void clip_watch(void)
{
    int error;
    a_clip = XInternAtom(dpy, "CLIPBOARD", False);
    a_targets = XInternAtom(dpy, "TARGETS", False);
    a_paste = XInternAtom(dpy, "HARP_PASTE", False);
    if (XFixesQueryExtension(dpy, &clip_event, &error))
        XFixesSelectSelectionInput(dpy, check, a_clip, XFixesSetSelectionOwnerNotifyMask);
}

void harp_linux_copy(const char *text)
{
    snprintf(owned, sizeof(owned), "%s", text);
    XSetSelectionOwner(dpy, a_clip, check, CurrentTime);
}

static void clip_event_handle(XEvent *e)
{
    if (e->type == clip_event + XFixesSelectionNotify)
    {
        if (((XFixesSelectionNotifyEvent *)e)->owner != check)
            XConvertSelection(dpy, a_clip, a_UTF8_STRING, a_paste, check, CurrentTime);
    }
    else if (e->type == SelectionNotify && e->xselection.property == a_paste)
    {
        Atom type;
        int fmt;
        unsigned long n, left;
        unsigned char *data = NULL;
        if (!XGetWindowProperty(dpy, check, a_paste, 0, 255, True, a_UTF8_STRING, &type, &fmt, &n, &left, &data) && data && n)
            clip_add((char *)data);
        if (data)
            XFree(data);
    }
    else if (e->type == SelectionRequest)
    {
        XSelectionRequestEvent *q = &e->xselectionrequest;
        XEvent r = {.xselection = {.type = SelectionNotify, .requestor = q->requestor, .selection = q->selection,
                                   .target = q->target, .property = None, .time = q->time}};
        if (q->target == a_targets)
        {
            Atom can[] = {a_UTF8_STRING, XA_STRING};
            XChangeProperty(dpy, q->requestor, q->property, XA_ATOM, 32, PropModeReplace, (unsigned char *)can, 2);
            r.xselection.property = q->property;
        }
        else if (q->target == a_UTF8_STRING || q->target == XA_STRING)
        {
            XChangeProperty(dpy, q->requestor, q->property, q->target, 8, PropModeReplace, (unsigned char *)owned, (int)strlen(owned));
            r.xselection.property = q->property;
        }
        XSendEvent(dpy, q->requestor, False, NoEventMask, &r);
    }
}

static void message(XClientMessageEvent *m)
{
    if (m->message_type == a_tray && m->data.l[1] == 0)
    {
        tray_dock((Window)m->data.l[2]);
        return;
    }
    int i = find(m->window);
    if (i < 0)
        return;
    if (m->message_type == a__NET_ACTIVE_WINDOW)
        activate(i);
    else if (m->message_type == a__NET_CLOSE_WINDOW)
        send_close_req(i);
    else if (m->message_type == a_WM_CHANGE_STATE && m->data.l[0] == IconicState)
    {
        windows[i].minimized = 1;
        set_focused_window(z_top());
        damage_all();
    }
    else if (m->message_type == a__NET_WM_STATE)
        for (int k = 1; k <= 2; k++)
        {
            Atom a = (Atom)m->data.l[k];
            long op = m->data.l[0];
            if (a == a__NET_WM_STATE_FULLSCREEN)
                fullscreen(i, op == 2 ? !clients[i].full : op == 1);
            else if (a == a__NET_WM_STATE_MAXIMIZED_VERT)
                maximize(i, op == 2 ? !clients[i].max : op == 1);
        }
}

static void announce(void)
{
    ATOMS(INTERN)
    check = XCreateSimpleWindow(dpy, root, -1, -1, 1, 1, 0, 0, 0);
    cardinals(root, a__NET_SUPPORTING_WM_CHECK, XA_WINDOW, &check, 1);
    cardinals(check, a__NET_SUPPORTING_WM_CHECK, XA_WINDOW, &check, 1);
    XChangeProperty(dpy, check, a__NET_WM_NAME, a_UTF8_STRING, 8, PropModeReplace, (const unsigned char *)"Harp", 4);
    Atom ok[] = {a__NET_SUPPORTING_WM_CHECK, a__NET_WM_NAME, a__NET_CLIENT_LIST, a__NET_ACTIVE_WINDOW, a__NET_CLOSE_WINDOW,
                 a__NET_WM_STATE, a__NET_WM_STATE_FULLSCREEN, a__NET_WM_STATE_MAXIMIZED_VERT, a__NET_WM_STATE_MAXIMIZED_HORZ};
    cardinals(root, a__NET_SUPPORTED, XA_ATOM, ok, sizeof(ok) / sizeof(*ok));
}


static int on_error(Display *d, XErrorEvent *e)
{
    (void)d;
    if (e->error_code == BadAccess && e->request_code == 2)
        wm_taken = 1;
    return 0;
}

static void emit(int fd, int type, int code, int value)
{
    struct input_event ev = {0};
    ev.type = type;
    ev.code = code;
    ev.value = value;
    if (write(fd, &ev, sizeof(ev)) != sizeof(ev))
        perror("harp: input");
}

static void key(int code, int value)
{
    static unsigned char held[256];
    if (code < 0 || code > 255 || held[code] == value)
        return;
    held[code] = value;
    emit(kbd[1], EV_KEY, code, value);
}

int harp_x_modal(void)
{
    modal++;
    return 0;
}

void harp_x_unmodal(int *unused)
{
    (void)unused;
    modal--;
}

int zen_fbinfo(fb_info_t *fb)
{
    int ev, err, op;
    setenv("XDG_CURRENT_DESKTOP", "Harp", 0);
    setenv("XDG_SESSION_TYPE", "x11", 1);
#ifndef HARP_NO_DBUS
    static const char *const leaked[] = {"WAYLAND_DISPLAY", "DESKTOP_SESSION", "KDE_FULL_SESSION", "KDE_SESSION_VERSION", "KDE_SESSION_UID", "SESSION_MANAGER"};
    for (size_t i = 0; i < sizeof(leaked) / sizeof(*leaked); i++)
        unsetenv(leaked[i]);
    setenv("GDK_BACKEND", "x11", 1);
    setenv("QT_QPA_PLATFORM", "xcb", 1);
    char self[4096] = {0};
    if (!getenv("DBUS_SESSION_BUS_ADDRESS") && !getenv("HARP_OWN_BUS") &&
        readlink("/proc/self/exe", self, sizeof(self) - 1) > 0 && !setenv("HARP_OWN_BUS", "1", 1))
        execlp("dbus-run-session", "dbus-run-session", "--", self, (char *)NULL);
#endif
    dpy = XOpenDisplay(NULL);
    if (!dpy || !XQueryExtension(dpy, "XInputExtension", &xi_op, &ev, &err) ||
        !XQueryExtension(dpy, "Composite", &op, &ev, &err) || !XDamageQueryExtension(dpy, &damage_ev, &err))
        return -1;
    root = DefaultRootWindow(dpy);
    sw = DisplayWidth(dpy, DefaultScreen(dpy));
    sh = DisplayHeight(dpy, DefaultScreen(dpy));
    XSetErrorHandler(on_error);
    XSelectInput(dpy, root, SubstructureRedirectMask | SubstructureNotifyMask);
    XSync(dpy, False);
    if (wm_taken)
    {
        fprintf(stderr, "harp: another window manager is running\n");
        return -1;
    }
    announce();
    tray_claim();
    clip_watch();
    shortcuts();
    int major = 2, minor = 2;
    XIQueryVersion(dpy, &major, &minor);
    unsigned char mask[XIMaskLen(XI_LASTEVENT)] = {0};
    XISetMask(mask, XI_RawKeyPress);
    XISetMask(mask, XI_RawKeyRelease);
    XISetMask(mask, XI_RawButtonPress);
    XISetMask(mask, XI_RawButtonRelease);
    XISetMask(mask, XI_RawMotion);
    XIEventMask em = {XIAllMasterDevices, sizeof(mask), mask};
    XISelectEvents(dpy, root, &em, 1);
    XCompositeRedirectSubwindows(dpy, root, CompositeRedirectManual);
    overlay = XCompositeGetOverlayWindow(dpy, root);
    sink = XCreateSimpleWindow(dpy, overlay, -1, -1, 1, 1, 0, 0, 0);
    XMapWindow(dpy, sink);
    XFixesHideCursor(dpy, root);
    pixels = calloc((size_t)sw * sh, 4);
    output = calloc((size_t)sw * sh, 4);
    shown = calloc((size_t)sw * sh, 4);
    seen = calloc((size_t)sw * sh, 4);
    img = XCreateImage(dpy, DefaultVisual(dpy, DefaultScreen(dpy)), 24, ZPixmap, 0, (char *)output, sw, sh, 32, 0);
    gc = XCreateGC(dpy, overlay, 0, NULL);
    *fb = (fb_info_t){(uint64_t)(uintptr_t)pixels, sw, sh, 32, sw * 4};
    return 0;
}

int harp_linux_input(int *kbd_fd, int *mouse_fd)
{
    if (pipe(kbd) || pipe(mouse))
        return -1;
    *kbd_fd = kbd[0];
    *mouse_fd = mouse[0];
    return 0;
}

static void manage(Window win)
{
    if (tray_has(win))
        return;
    XWindowAttributes a;
    int i = 0;
    while (i < MAX_WINDOWS && windows[i].active)
        i++;
    if (i == MAX_WINDOWS || find(win) >= 0 || !XGetWindowAttributes(dpy, win, &a) || a.override_redirect)
        return;
    window_t *w = &windows[i];
    memset(w, 0, sizeof(*w));
    clients[i] = (client_t){.win = win, .x = -1};
    w->active = 1;
    w->resizable = 1;
    w->min_w = 120;
    w->min_h = 80;
    w->x = a.x > 0 ? a.x : 80 + 30 * (i % 8);
    w->y = a.y > 0 ? a.y : 60 + 30 * (i % 8);
    socks[i].slot = i;
    w->evsock = &socks[i];
    Atom type;
    int fmt;
    unsigned long n, left;
    unsigned char *data = NULL;
    if (!XGetWindowProperty(dpy, win, XInternAtom(dpy, "_NET_WM_PID", False), 0, 1, False, XA_CARDINAL, &type, &fmt, &n, &left, &data) && data)
    {
        if (n)
            w->pid = (uint32_t)*(unsigned long *)data;
        XFree(data);
    }
    XSetWindowBorderWidth(dpy, win, 0);
    XMapWindow(dpy, win);
    XSelectInput(dpy, win, PropertyChangeMask);
    retitle(i);
    unsigned long normal[2] = {NormalState, None};
    cardinals(win, a_WM_STATE, a_WM_STATE, normal, 2);
    Window parent;
    int p;
    if (XGetTransientForHint(dpy, win, &parent) && (p = find(parent)) >= 0)
    {
        w->x = windows[p].x + (windows[p].w - a.width) / 2;
        w->y = windows[p].y + (windows[p].h - a.height) / 2;
    }
    clients[i].damage = XDamageCreate(dpy, win, XDamageReportNonEmpty);
    resize(i, a.width < sw ? a.width : sw, a.height < sh - 100 ? a.height : sh - 100);
    clamp_window(w);
    z_raise(i);
    set_focused_window(i);
    anim_window_start(i, ANIM_OPEN);
    publish_list();
}

static void unmanage(Window win)
{
    int i = find(win);
    if (i < 0)
        return;
    uint8_t *buf = windows[i].shmbuf;
    wm_close_window(i);
    free(buf);
    clients[i].win = None;
    publish_list();
    damage_all();
}

int socket_write(socket_file_t *f, const void *b, uint32_t n)
{
    const harp_event_t *ev = b;
    Window win = clients[f->slot].win;
    if (ev->type == HARP_EVENT_RESIZE)
        resize(f->slot, ev->w, ev->h);
    else if (ev->type == HARP_EVENT_CLOSE_REQ)
    {
        Atom del = XInternAtom(dpy, "WM_DELETE_WINDOW", False), *list = NULL;
        int count = 0, polite = 0;
        if (XGetWMProtocols(dpy, win, &list, &count))
        {
            while (count--)
                polite |= list[count] == del;
            XFree(list);
        }
        XEvent e = {.xclient = {.type = ClientMessage, .window = win, .format = 32}};
        e.xclient.message_type = XInternAtom(dpy, "WM_PROTOCOLS", False);
        e.xclient.data.l[0] = del;
        if (polite)
            XSendEvent(dpy, win, False, NoEventMask, &e);
        else
            XKillClient(dpy, win);
    }
    return n;
}

static void events(void)
{
    int moved = 0;
    while (XPending(dpy))
    {
        XEvent e;
        XNextEvent(dpy, &e);
        if (e.type != GenericEvent && (e.type != ConfigureNotify || e.xconfigure.override_redirect))
            stale = 1;
        clip_event_handle(&e);
        if (e.type == GenericEvent && e.xcookie.extension == xi_op && XGetEventData(dpy, &e.xcookie))
        {
            int t = e.xcookie.evtype, d = ((XIRawEvent *)e.xcookie.data)->detail;
            if (t == XI_RawKeyPress || t == XI_RawKeyRelease)
                key(d - 8, t == XI_RawKeyPress);
            else if (t == XI_RawMotion)
                moved = 1;
            else if (d >= 1 && d <= 3)
                moved = 1, emit(mouse[1], EV_KEY, d == 1 ? BTN_LEFT : d == 2 ? BTN_MIDDLE : BTN_RIGHT, t == XI_RawButtonPress);
            else if (t == XI_RawButtonPress && (d == 4 || d == 5))
                emit(mouse[1], EV_REL, REL_WHEEL, d == 4 ? 1 : -1);
            XFreeEventData(dpy, &e.xcookie);
        }
        else if (e.type == KeyPress || e.type == KeyRelease)
        {
            key((int)e.xkey.keycode - 8, e.type == KeyPress);
            if (e.type == KeyPress)
                shortcut(&e.xkey);
        }
        else if (e.type == DestroyNotify && tray_has(e.xdestroywindow.window))
            tray_drop(e.xdestroywindow.window);
        else if (e.type == ClientMessage)
            message(&e.xclient);
        else if (e.type == PropertyNotify && (e.xproperty.atom == a__NET_WM_NAME || e.xproperty.atom == XA_WM_NAME))
        {
            int i = find(e.xproperty.window);
            if (i >= 0)
                retitle(i);
        }
        else if (e.type == MapRequest)
            manage(e.xmaprequest.window);
        else if (e.type == UnmapNotify)
            unmanage(e.xunmap.window);
        else if (e.type == DestroyNotify)
            unmanage(e.xdestroywindow.window);
        else if (e.type == ConfigureRequest)
        {
            XConfigureRequestEvent *r = &e.xconfigurerequest;
            int i = find(r->window);
            XWindowChanges c = {r->x, r->y, r->width, r->height, r->border_width, r->above, r->detail};
            if (i < 0)
                XConfigureWindow(dpy, r->window, r->value_mask, &c);
            else if (r->value_mask & (CWWidth | CWHeight))
                resize(i, r->value_mask & CWWidth ? r->width : windows[i].w, r->value_mask & CWHeight ? r->height : windows[i].h);
        }
        else if (e.type == damage_ev + XDamageNotify)
        {
            XDamageNotifyEvent *d = (XDamageNotifyEvent *)&e;
            int i = find(d->drawable);
            if (i >= 0)
                clients[i].dirty = 1;
        }
    }
    if (moved)
    {
        Window r, c;
        int x, y, wx, wy;
        unsigned int m;
        XQueryPointer(dpy, root, &r, &c, &x, &y, &wx, &wy, &m);
        static int sent_x = -1, sent_y;
        if (sent_x < 0)
            sent_x = (int)input_ptr_x(), sent_y = (int)input_ptr_y();
        emit(mouse[1], EV_REL, REL_X, x - sent_x);
        emit(mouse[1], EV_REL, REL_Y, y - sent_y);
        sent_x = x, sent_y = y;
    }
}

static void area(XserverRegion region, int x, int y, int w, int h, int hole)
{
    XRectangle r = {x, y, w > 0 ? w : 0, h > 0 ? h : 0};
    XserverRegion part = XFixesCreateRegion(dpy, &r, 1);
    if (hole)
        XFixesSubtractRegion(dpy, region, region, part);
    else
        XFixesUnionRegion(dpy, region, region, part);
    XFixesDestroyRegion(dpy, part);
}

static void sync_clients(XserverRegion input)
{
    for (int z = 0; z < zcount; z++)
    {
        int i = zstack[z];
        window_t *w = &windows[i];
        client_t *c = &clients[i];
        if (!w->active)
            continue;
        if (c->full && i == focused_win && !menu_is_open() && !w->minimized)
        {
            XRaiseWindow(dpy, c->win);
            continue;
        }
        if (c->full && c->x == 0 && c->y == 0)
            c->x = -1;
        int shown = window_visible(w);
        int x = shown ? w->x + w->ax : sw, y = shown ? w->y + w->ay + TITLEBAR_H : sh;
        if (x != c->x || y != c->y)
            XMoveWindow(dpy, c->win, c->x = x, c->y = y);
        XRaiseWindow(dpy, c->win);
        if (!c->full && (w->w != c->bw || w->h != c->bh))
            resize(i, w->w, w->h);
        if (shown)
        {
            area(input, x - RESIZE_GRAB, y - TITLEBAR_H - RESIZE_GRAB, w->w + 2 * RESIZE_GRAB, w->h + TITLEBAR_H + 2 * RESIZE_GRAB, 0);
            area(input, x, y, w->w, w->h, 1);
        }
        if (c->dirty && w->shmbuf)
        {
            XDamageSubtract(dpy, c->damage, None, None);
            c->dirty = 0;
            XImage *g = XGetImage(dpy, c->win, 0, 0, c->bw, c->bh, AllPlanes, ZPixmap);
            if (g)
            {
                uint32_t *dst = (uint32_t *)w->shmbuf;
                for (int py = 0; py < c->bh; py++)
                    for (int px = 0; px < c->bw; px++)
                        dst[py * c->bw + px] = ((uint32_t *)(g->data + py * g->bytes_per_line))[px] | 0xFF000000u;
                XDestroyImage(g);
                damage_rect(x, y, c->bw, c->bh);
            }
        }
    }
}

static void popups(XserverRegion input)
{
    Window r, p, *kids = NULL;
    unsigned int n = 0;
    if (!XQueryTree(dpy, root, &r, &p, &kids, &n))
        return;
    for (unsigned int k = 0; k < n; k++)
    {
        XWindowAttributes a;
        if (kids[k] == overlay || !XGetWindowAttributes(dpy, kids[k], &a) || !a.override_redirect ||
            a.map_state != IsViewable || a.class != InputOutput)
            continue;
        int x0 = a.x < 0 ? 0 : a.x, y0 = a.y < 0 ? 0 : a.y;
        int x1 = a.x + a.width > sw ? sw : a.x + a.width, y1 = a.y + a.height > sh ? sh : a.y + a.height;
        if (x1 <= x0 || y1 <= y0)
            continue;
        XImage *g = XGetImage(dpy, kids[k], x0 - a.x, y0 - a.y, x1 - x0, y1 - y0, AllPlanes, ZPixmap);
        if (!g)
            continue;
        for (int y = y0; y < y1; y++)
            memcpy(output + (size_t)y * sw + x0, g->data + (y - y0) * g->bytes_per_line, (size_t)(x1 - x0) * 4);
        XDestroyImage(g);
        area(input, x0, y0, x1 - x0, y1 - y0, 1);
    }
    if (kids)
        XFree(kids);
}

static DBusConnection *bus;

static const char *info[] = {"Harp", "Harp", "1.0", "1.2"};

static void notifications(void)
{
    static int tried;
    static uint32_t serial;
    if (!tried)
    {
        tried = 1;
        bus = dbus_bus_get(DBUS_BUS_SESSION, NULL);
        if (bus)
        {
            dbus_connection_set_exit_on_disconnect(bus, 0);
            dbus_bus_request_name(bus, "org.freedesktop.Notifications", DBUS_NAME_FLAG_REPLACE_EXISTING, NULL);
        }
    }
    if (!bus)
        return;
    dbus_connection_read_write(bus, 0);
    DBusMessage *m;
    while ((m = dbus_connection_pop_message(bus)))
    {
        if (dbus_message_get_type(m) != DBUS_MESSAGE_TYPE_METHOD_CALL)
        {
            dbus_message_unref(m);
            continue;
        }
        DBusMessage *reply = dbus_message_new_method_return(m);
        if (dbus_message_is_method_call(m, "org.freedesktop.Notifications", "Notify"))
        {
            DBusMessageIter it;
            const char *text[2] = {"", ""};
            dbus_message_iter_init(m, &it);
            for (int k = 0; k < 5; k++, dbus_message_iter_next(&it))
                if (k >= 3 && dbus_message_iter_get_arg_type(&it) == DBUS_TYPE_STRING)
                    dbus_message_iter_get_basic(&it, &text[k - 3]);
            shell_notify(0, text[0], text[1]);
            serial++;
            dbus_message_append_args(reply, DBUS_TYPE_UINT32, &serial, DBUS_TYPE_INVALID);
        }
        else if (dbus_message_is_method_call(m, "org.freedesktop.Notifications", "GetServerInformation"))
            for (int k = 0; k < 4; k++)
                dbus_message_append_args(reply, DBUS_TYPE_STRING, &info[k], DBUS_TYPE_INVALID);
        else if (dbus_message_is_method_call(m, "org.freedesktop.Notifications", "GetCapabilities"))
        {
            const char *caps[] = {"body"}, **list = caps;
            dbus_message_append_args(reply, DBUS_TYPE_ARRAY, DBUS_TYPE_STRING, &list, 1, DBUS_TYPE_INVALID);
        }
        else if (!dbus_message_is_method_call(m, "org.freedesktop.Notifications", "CloseNotification"))
        {
            dbus_message_unref(reply);
            reply = dbus_message_new_error(m, DBUS_ERROR_UNKNOWN_METHOD, "unknown method");
        }
        dbus_connection_send(bus, reply, NULL);
        dbus_message_unref(reply);
        dbus_message_unref(m);
    }
    dbus_connection_flush(bus);
}

static void tray_sync(XserverRegion input)
{
    for (int i = 0; i < tray_n; i++)
    {
        int x, y;
        shell_tray_set(0x80000000u | (uint32_t)tray[i], "", 0);
        if (!shell_tray_cell(0x80000000u | (uint32_t)tray[i], &x, &y))
            continue;
        XMoveWindow(dpy, tray[i], x, y);
        XImage *g = XGetImage(dpy, tray[i], 0, 0, 18, 18, AllPlanes, ZPixmap);
        if (!g)
            continue;
        for (int row = 0; row < 18; row++)
        {
            uint32_t *src = (uint32_t *)(g->data + row * g->bytes_per_line), *dst = output + (size_t)(y + row) * sw + x;
            for (int col = 0; col < 18; col++)
                if (g->depth != 32 || src[col] >> 24)
                    dst[col] = src[col] | 0xFF000000u;
        }
        XDestroyImage(g);
        area(input, x, y, 18, 18, 1);
    }
}

static void cover(XserverRegion input)
{
    int f = focused_win;
    if (f < 0 || !windows[f].active || !clients[f].full || windows[f].minimized || menu_is_open())
        return;
    XImage *g = XGetImage(dpy, clients[f].win, 0, 0, sw, sh, AllPlanes, ZPixmap);
    if (!g)
        return;
    for (int y = 0; y < sh; y++)
        memcpy(output + (size_t)y * sw, g->data + y * g->bytes_per_line, (size_t)sw * 4);
    XDestroyImage(g);
    area(input, 0, 0, sw, sh, 1);
}

static void present(void)
{
    size_t row = (size_t)sw * 4;
    int top = 0, bottom = sh - 1;
    while (top < sh && !memcmp(output + (size_t)top * sw, shown + (size_t)top * sw, row))
        top++;
    if (top == sh)
        return;
    while (!memcmp(output + (size_t)bottom * sw, shown + (size_t)bottom * sw, row))
        bottom--;
    memcpy(shown + (size_t)top * sw, output + (size_t)top * sw, row * (size_t)(bottom - top + 1));
    XPutImage(dpy, overlay, gc, img, 0, top, 0, top, sw, bottom - top + 1);
}

static void adopt(void)
{
    Window r, p, *kids = NULL;
    unsigned int n = 0;
    adopted = 1;
    if (!XQueryTree(dpy, root, &r, &p, &kids, &n))
        return;
    for (unsigned int k = 0; k < n; k++)
    {
        XWindowAttributes a;
        if (XGetWindowAttributes(dpy, kids[k], &a) && !a.override_redirect && a.map_state == IsViewable)
            manage(kids[k]);
    }
    if (kids)
        XFree(kids);
}

void harp_linux_pump(void)
{
    if (!adopted)
        adopt();
    notifications();
    events();
    uint32_t now = anim_now();
    if (!stale && now - composed_at < 500 && !memcmp(seen, pixels, (size_t)sw * sh * 4))
    {
        XFlush(dpy);
        return;
    }
    stale = 0;
    composed_at = now;
    memcpy(seen, pixels, (size_t)sw * sh * 4);
    XRectangle all = {0, 0, sw, sh};
    XserverRegion input = XFixesCreateRegion(dpy, &all, 1);
    if (!modal)
    {
        XFixesSubtractRegion(dpy, input, input, input);
        sync_clients(input);
        area(input, 0, dash_area_top() + dock_shift() - 2, sw, sh - dash_area_top() - dock_shift() + 2, 0);
        if (menu_is_visible())
        {
            int x, y, w, h;
            menu_rect(&x, &y, &w, &h);
            area(input, x, y, w, h, 0);
        }
    }
    memcpy(output, pixels, (size_t)sw * sh * 4);
    if (!modal)
    {
        if (!fs_active())
            tray_sync(input);
        cover(input);
        popups(input);
    }
    for (int k = 0; k < 4 && !modal; k++)
    {
        int x, y, w, h;
        if (k < 2 ? shell_rect(k, &x, &y, &w, &h) : panels_rect(k - 2, &x, &y, &w, &h))
            area(input, x, y, w, h, 0);
    }
    XFixesSetWindowShapeRegion(dpy, overlay, ShapeInput, 0, 0, input);
    XFixesDestroyRegion(dpy, input);
    int f = focused_win;
    Window want = !modal && !menu_is_open() && f >= 0 && windows[f].active && window_visible(&windows[f]) ? clients[f].win : sink;
    if (want != focus_now)
    {
        XSetInputFocus(dpy, focus_now = want, RevertToPointerRoot, CurrentTime);
        Window active = want == sink ? None : want;
        cardinals(root, a__NET_ACTIVE_WINDOW, XA_WINDOW, &active, 1);
        if (active)
        {
            XEvent e = {.xclient = {.type = ClientMessage, .window = active, .format = 32}};
            e.xclient.message_type = a_WM_PROTOCOLS;
            e.xclient.data.l[0] = a_WM_TAKE_FOCUS;
            Atom *list = NULL;
            int count = 0;
            if (XGetWMProtocols(dpy, active, &list, &count))
            {
                while (count--)
                    if (list[count] == a_WM_TAKE_FOCUS)
                        XSendEvent(dpy, active, False, NoEventMask, &e);
                XFree(list);
            }
        }
    }
    present();
    XFlush(dpy);
}

int zen_spawn(const char *path, char *const argv[])
{
    pid_t pid = fork();
    if (pid == 0)
    {
        close(ConnectionNumber(dpy));
        close(kbd[0]);
        close(kbd[1]);
        close(mouse[0]);
        close(mouse[1]);
        char log[512];
        const char *home = getenv("HOME");
        snprintf(log, sizeof(log), "%s/.harp-apps.log", home ? home : "/tmp");
        int fd = open(log, O_WRONLY | O_CREAT | O_APPEND, 0600);
        if (fd >= 0)
        {
            dup2(fd, 1);
            dup2(fd, 2);
            close(fd);
        }
        dprintf(2, "\n== harp: %s\n", path);
        setsid();
        if (argv[1])
            execvp(path, argv);
        execl("/bin/sh", "sh", "-c", path, (char *)NULL);
        _exit(127);
    }
    return pid;
}

void harp_linux_elevate(const char *cmd)
{
    if (fork())
        return;
    setsid();
    execlp("sh", "sh", "-c",
           "t=$(command -v x-terminal-emulator konsole xfce4-terminal alacritty kitty xterm | head -n1); "
           "exec \"$t\" -e sh -c 'exec sudo env DISPLAY=\"$DISPLAY\" XAUTHORITY=\"$XAUTHORITY\" sh -c \"$0\"' \"$0\"",
           cmd, (char *)NULL);
    _exit(127);
}

static int converse(int n, const struct pam_message **m, struct pam_response **out, void *data)
{
    struct pam_response *r = calloc(n, sizeof(*r));
    if (!r)
        return PAM_CONV_ERR;
    for (int i = 0; i < n; i++)
        if (m[i]->msg_style == PAM_PROMPT_ECHO_OFF)
            r[i].resp = strdup(data);
    *out = r;
    return PAM_SUCCESS;
}

int harp_linux_auth(const char *user)
{
    char pass[256] = {0};
    if (!fgets(pass, sizeof(pass), stdin))
        return 1;
    pass[strcspn(pass, "\n")] = 0;
    struct pam_conv conv = {converse, pass};
    pam_handle_t *h = NULL;
    int rc = pam_start("login", user, &conv, &h);
    if (rc == PAM_SUCCESS)
        rc = pam_authenticate(h, 0);
    pam_end(h, rc);
    memset(pass, 0, sizeof(pass));
    return rc != PAM_SUCCESS;
}

static void scan(FILE *out, const char *dir)
{
    DIR *d = opendir(dir);
    struct dirent *e;
    while (d && (e = readdir(d)))
    {
        char path[512], line[1024], name[64] = "", cmd[512] = "", icon[96] = "", cat[256] = "";
        if (!strstr(e->d_name, ".desktop"))
            continue;
        snprintf(path, sizeof(path), "%s/%s", dir, e->d_name);
        FILE *f = fopen(path, "r");
        int entry = 0, hide = 0;
        while (f && fgets(line, sizeof(line), f))
        {
            line[strcspn(line, "\r\n")] = 0;
            if (line[0] == '[')
                entry = !strcmp(line, "[Desktop Entry]");
            if (!entry)
                continue;
            if (!strncmp(line, "Name=", 5))
                snprintf(name, sizeof(name), "%.63s", line + 5);
            else if (!strncmp(line, "Exec=", 5))
                snprintf(cmd, sizeof(cmd), "%.511s", line + 5);
            else if (!strncmp(line, "Icon=", 5))
                snprintf(icon, sizeof(icon), "%.95s", line + 5);
            else if (!strncmp(line, "Categories=", 11))
            {
                for (char *s = line; *s; s++)
                    if (*s == ';')
                        *s = ' ';
                snprintf(cat, sizeof(cat), "%.255s", line + 11);
            }
            else if (!strcmp(line, "NoDisplay=true") || !strcmp(line, "Hidden=true") || !strcmp(line, "Terminal=true"))
                hide = 1;
        }
        if (f)
            fclose(f);
        for (char *s = strchr(cmd, '%'); s && s[1]; s = strchr(s, '%'))
            s[0] = s[1] = ' ';
        if (hide || !*name || !*cmd || strchr(cmd, ';') || strchr(name, ';'))
            continue;
        int dock = strstr(cat, "TerminalEmulator") || strstr(cat, "WebBrowser") || strstr(cat, "FileManager");
        fprintf(out, "%s;;;;%s;%d;%s\n", cmd, icon, dock, name);
    }
    if (d)
        closedir(d);
}

FILE *harp_x_apps(void)
{
    FILE *out = tmpfile();
    if (!out)
        return NULL;
    char local[512];
    const char *home = getenv("HOME");
    snprintf(local, sizeof(local), "%s/.local/share/applications", home ? home : "/root");
    scan(out, local);
    scan(out, "/usr/local/share/applications");
    scan(out, "/usr/share/applications");
    scan(out, "/var/lib/flatpak/exports/share/applications");
    rewind(out);
    return out;
}

static int svg_to_png(const char *svg, char *path, size_t n)
{
    char dir[512];
    const char *home = getenv("HOME");
    const char *base = strrchr(svg, '/') + 1;
    snprintf(dir, sizeof(dir), "%s/.cache", home ? home : "/tmp");
    mkdir(dir, 0700);
    strncat(dir, "/harp-icons", sizeof(dir) - strlen(dir) - 1);
    mkdir(dir, 0700);
    snprintf(path, n, "%s/%.*s.png", dir, (int)(strlen(base) - 4), base);
    if (!access(path, R_OK))
        return 1;
    pid_t pid = fork();
    if (pid == 0)
    {
        execlp("rsvg-convert", "rsvg-convert", "-w", "256", "-h", "256", "-o", path, svg, (char *)NULL);
        _exit(127);
    }
    if (pid > 0)
        waitpid(pid, NULL, 0);
    return !access(path, R_OK);
}

void harp_x_icon(const char *name, char *path, size_t n)
{
    static const char *const roots[] = {"/usr/share/icons", "/usr/local/share/icons", "/var/lib/flatpak/exports/share/icons"};
    static const char *const dirs[] = {"hicolor/256x256/apps", "hicolor/128x128/apps", "hicolor/96x96/apps", "hicolor/64x64/apps", "hicolor/48x48/apps",
                                       "hicolor/scalable/apps", "Adwaita/scalable/apps", "breeze/apps/48", "breeze/preferences/32", "breeze/devices/64"};
    static const char *const exts[] = {"png", "svg"};
    char try[512];
    const char *dot = strrchr(name, '.');
    snprintf(path, n, "%s", name);
    if (name[0] == '/')
    {
        if (dot && !strcmp(dot, ".svg"))
            svg_to_png(name, path, n);
        return;
    }
    for (int r = 0; r < 3; r++)
        for (int d = 0; d < 10; d++)
            for (int e = 0; e < 2; e++)
            {
                snprintf(try, sizeof(try), "%s/%s/%s.%s", roots[r], dirs[d], name, exts[e]);
                if (access(try, R_OK))
                    continue;
                if (!e)
                {
                    snprintf(path, n, "%s", try);
                    return;
                }
                if (svg_to_png(try, path, n))
                    return;
            }
    snprintf(path, n, "/usr/share/pixmaps/%s.png", name);
}

#endif
