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
#include <security/pam_appl.h>
#include <linux/input.h>
#include "harp_platform.h"
#include "harp_input.h"
#include "harp_wm.h"
#include "harp_anim.h"
#include "harp_draw.h"
#include "harp_menu.h"

typedef struct
{
    Window win;
    Damage damage;
    int dirty, x, y, w, h, bw, bh;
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

static int find(Window win)
{
    for (int i = 0; i < MAX_WINDOWS; i++)
        if (windows[i].active && clients[i].win == win)
            return i;
    return -1;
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

static void manage(Window win)
{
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
    char *name = NULL;
    if (XFetchName(dpy, win, &name) && name)
    {
        strncpy(w->title, name, sizeof(w->title) - 1);
        XFree(name);
    }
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
    clients[i].damage = XDamageCreate(dpy, win, XDamageReportNonEmpty);
    resize(i, a.width < sw ? a.width : sw, a.height < sh - 100 ? a.height : sh - 100);
    clamp_window(w);
    z_raise(i);
    set_focused_window(i);
    anim_window_start(i, ANIM_OPEN);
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
        if (e.type == GenericEvent && e.xcookie.extension == xi_op && XGetEventData(dpy, &e.xcookie))
        {
            int t = e.xcookie.evtype, d = ((XIRawEvent *)e.xcookie.data)->detail;
            if (t == XI_RawKeyPress || t == XI_RawKeyRelease)
                emit(kbd[1], EV_KEY, d - 8, t == XI_RawKeyPress);
            else if (t == XI_RawMotion)
                moved = 1;
            else if (d >= 1 && d <= 3)
                emit(mouse[1], EV_KEY, d == 1 ? BTN_LEFT : d == 2 ? BTN_MIDDLE : BTN_RIGHT, t == XI_RawButtonPress);
            else if (t == XI_RawButtonPress && (d == 4 || d == 5))
                emit(mouse[1], EV_REL, REL_WHEEL, d == 4 ? 1 : -1);
            XFreeEventData(dpy, &e.xcookie);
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
        emit(mouse[1], EV_REL, REL_X, x - (int)input_ptr_x());
        emit(mouse[1], EV_REL, REL_Y, y - (int)input_ptr_y());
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
        int shown = window_visible(w);
        int x = shown ? w->x + w->ax : sw, y = shown ? w->y + w->ay + TITLEBAR_H : sh;
        if (x != c->x || y != c->y)
            XMoveWindow(dpy, c->win, c->x = x, c->y = y);
        XRaiseWindow(dpy, c->win);
        if (w->w != c->bw || w->h != c->bh)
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

void harp_linux_pump(void)
{
    events();
    XRectangle all = {0, 0, sw, sh};
    XserverRegion input = XFixesCreateRegion(dpy, &all, 1);
    if (!modal)
    {
        XFixesSubtractRegion(dpy, input, input, input);
        sync_clients(input);
        area(input, 0, dash_area_top(), sw, sh - dash_area_top(), 0);
        if (menu_is_visible())
        {
            int x, y, w, h;
            menu_rect(&x, &y, &w, &h);
            area(input, x, y, w, h, 0);
        }
    }
    memcpy(output, pixels, (size_t)sw * sh * 4);
    if (!modal)
        popups(input);
    XFixesSetWindowShapeRegion(dpy, overlay, ShapeInput, 0, 0, input);
    XFixesDestroyRegion(dpy, input);
    int f = focused_win;
    Window want = !modal && !menu_is_open() && f >= 0 && windows[f].active && window_visible(&windows[f]) ? clients[f].win : sink;
    if (want != focus_now)
        XSetInputFocus(dpy, focus_now = want, RevertToPointerRoot, CurrentTime);
    XPutImage(dpy, overlay, gc, img, 0, 0, 0, 0, sw, sh);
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
