/**
 * 
 * @file : harp_wm.c
 * @brief : Harp window manager - Z-order, focus, dirty regions, and dash layout.
 * 
 * MIT License
 * 
 * Copyright (c) 2026 Rishies2010
 * 
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 * 
 * The above copyright notice and this permission notice shall be included in all
 * copies or substantial portions of the Software.
 * 
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 * 
 * @author : Rishies2010
 * @copyright (c) 2026
 * 
 */

#include "harp_shell.h"
#include "harp_draw.h"
#include "harp_wm.h"
#include <string.h>
#include <stdlib.h>
#include <ctype.h>
#include "harp_anim.h"

int dock_autohide;
static int dock_off;


window_t windows[MAX_WINDOWS];
int      zstack[MAX_WINDOWS];
int      zcount      = 0;
int      focused_win = -1;
int      captured_win = -1;
int      drag_win    = -1;
int      drag_start_x, drag_start_y;
int      drag_base_x, drag_base_y;
int      dragging    = 0;
int      resize_win  = -1;
int      resize_edges = 0;
int      resize_start_x, resize_start_y;
int      resize_base_w, resize_base_h;
int      dock_idx[MAX_LAUNCH_APPS];
int      dock_count  = 0;
launcher_app_t launcher_apps[MAX_LAUNCH_APPS];
int launcher_app_count = 0;

uint32_t SCR_W, SCR_H;

void wm_init(void)
{
    memset(windows, 0, sizeof(windows));
    zcount = 0;
    focused_win = -1;
    drag_win = -1;
    dragging = 0;
}

void z_remove(int i)
{
    for (int j = 0; j < zcount; j++) {
        if (zstack[j] != i) continue;
        for (int k = j; k < zcount - 1; k++)
            zstack[k] = zstack[k + 1];
        zcount--;
        return;
    }
}

void z_raise(int i)
{
    z_remove(i);
    if (zcount < MAX_WINDOWS)
        zstack[zcount++] = i;
    for (int n = 0, k = 0; n < zcount; n++)
        if (windows[zstack[k]].ontop && zstack[k] != i)
        {
            int top = zstack[k];
            memmove(zstack + k, zstack + k + 1, sizeof(int) * (size_t)(zcount - k - 1));
            zstack[zcount - 1] = top;
        }
        else
            k++;
}

int z_top(void)
{
    for (int i = zcount - 1; i >= 0; i--)
        if (windows[zstack[i]].active && !windows[zstack[i]].minimized)
            return zstack[i];
    return -1;
}

void send_window_event(window_t *w, const harp_event_t *ev)
{
    if (!w || !w->active || !w->evsock || !ev) return;
    socket_write(w->evsock, ev, sizeof(*ev));
}

void mark_window_dirty(window_t *w, int x, int y, int w_dirty, int h_dirty)
{
    if (!w || !w->active || w_dirty <= 0 || h_dirty <= 0)
        return;

    if (x < 0) {
        w_dirty += x;
        x = 0;
    }
    if (y < 0) {
        h_dirty += y;
        y = 0;
    }
    if (x + w_dirty > w->w)
        w_dirty = w->w - x;
    if (y + h_dirty > w->h)
        h_dirty = w->h - y;
    if (w_dirty <= 0 || h_dirty <= 0)
        return;

    if (!w->dirty_valid) {
        w->dirty_valid = 1;
        w->dirty_x = x;
        w->dirty_y = y;
        w->dirty_w = w_dirty;
        w->dirty_h = h_dirty;
        return;
    }

    int x0 = w->dirty_x < x ? w->dirty_x : x;
    int y0 = w->dirty_y < y ? w->dirty_y : y;
    int x1 = w->dirty_x + w->dirty_w;
    int y1 = w->dirty_y + w->dirty_h;
    int nx1 = x + w_dirty;
    int ny1 = y + h_dirty;
    if (nx1 > x1) x1 = nx1;
    if (ny1 > y1) y1 = ny1;
    w->dirty_x = x0;
    w->dirty_y = y0;
    w->dirty_w = x1 - x0;
    w->dirty_h = y1 - y0;
}

void set_focused_window(int idx)
{
    if (idx >= 0 && (!windows[idx].active || windows[idx].minimized))
        idx = -1;
    if (focused_win == idx) return;

    int prev = focused_win;
    focused_win = idx;

    if (captured_win >= 0 && captured_win != idx)
        captured_win = -1;

    if (prev >= 0 && windows[prev].active) {
        harp_event_t ev;
        memset(&ev, 0, sizeof(ev));
        ev.type = HARP_EVENT_BLUR;
        send_window_event(&windows[prev], &ev);
    }
    if (idx >= 0 && windows[idx].active) {
        harp_event_t ev;
        memset(&ev, 0, sizeof(ev));
        ev.type = HARP_EVENT_FOCUS;
        send_window_event(&windows[idx], &ev);
    }
}






void clamp_window(window_t *w)
{
    if (w->w <= 0 || w->h <= 0 || w->full) return;
    int limit_y = work_bottom() - (w->h + TITLEBAR_H);
    if (limit_y < TOPBAR_H) limit_y = TOPBAR_H;
    if (w->y > limit_y) w->y = limit_y;
    if (w->y < TOPBAR_H) w->y = TOPBAR_H;
    if (w->x + w->w < 8) w->x = 8 - w->w;
    if (w->x > (int)SCR_W - 8) w->x = (int)SCR_W - 8;
}

int win_at(int x, int y)
{
    for (int i = zcount - 1; i >= 0; i--) {
        int idx = zstack[i];
        window_t *w = &windows[idx];
        if (!w->active || w->minimized || w->anim_kind) continue;
        if (x >= w->x && x < w->x + w->w &&
            y >= w->y && y < w->y + w->h + TITLEBAR_H)
            return idx;
    }
    return -1;
}

int client_window_at(int x, int y)
{
    for (int i = zcount - 1; i >= 0; i--) {
        int idx = zstack[i];
        window_t *w = &windows[idx];
        if (!w->active || w->minimized || w->anim_kind) continue;
        if (x < w->x || x >= w->x + w->w) continue;
        if (y < w->y + TITLEBAR_H || y >= w->y + TITLEBAR_H + w->h) continue;
        return idx;
    }
    return -1;
}

int resize_edges_at(int idx, int x, int y)
{
    if (windows[idx].full)
        return 0;
    window_t *w = &windows[idx];
    if (!w->active || w->minimized || !w->resizable) return 0;
    int fh = w->h + TITLEBAR_H;
    if (x < w->x || x >= w->x + w->w || y < w->y || y >= w->y + fh) return 0;
    int e = 0;
    if (x < w->x + RESIZE_GRAB) e |= RESIZE_L;
    if (x >= w->x + w->w - RESIZE_GRAB) e |= RESIZE_R;
    if (y < w->y + 3) e |= RESIZE_T;
    if (y >= w->y + fh - RESIZE_GRAB) e |= RESIZE_B;
    return e;
}

int titlebar_at(int idx, int x, int y)
{
    window_t *w = &windows[idx];
    return (x >= w->x && x < w->x + w->w &&
            y >= w->y && y < w->y + TITLEBAR_H);
}


void send_mouse_event(int idx, uint16_t type, uint16_t code, int32_t value,
                      int x, int y, uint32_t mods)
{
    if (idx < 0 || idx >= MAX_WINDOWS) return;
    window_t *w = &windows[idx];
    if (!w->active || w->minimized) return;
    harp_event_t ev;
    memset(&ev, 0, sizeof(ev));
    ev.type      = type;
    ev.code      = code;
    ev.value     = value;
    ev.x         = x - w->x;
    ev.y         = y - (w->y + TITLEBAR_H);
    ev.modifiers = mods;
    send_window_event(w, &ev);
}

void send_mouse_raw_event(int idx, int32_t dx, int32_t dy, uint32_t mods)
{
    if (idx < 0 || idx >= MAX_WINDOWS) return;
    window_t *w = &windows[idx];
    if (!w->active || w->minimized) return;
    if (dx == 0 && dy == 0) return;
    harp_event_t ev;
    memset(&ev, 0, sizeof(ev));
    ev.type      = HARP_EVENT_MOUSE_RAW_MOVE;
    ev.x         = dx;
    ev.y         = dy;
    ev.modifiers = mods;
    send_window_event(w, &ev);
}

void send_key_event(int idx, uint16_t code, int32_t value, uint32_t mods, int key)
{
    if (idx < 0 || idx >= MAX_WINDOWS) return;
    window_t *w = &windows[idx];
    if (!w->active || w->minimized) return;
    harp_event_t ev;
    memset(&ev, 0, sizeof(ev));
    ev.type      = HARP_EVENT_KEY;
    ev.code      = code;
    ev.value     = value;
    ev.modifiers = mods;
    ev.key       = key;
    send_window_event(w, &ev);
}

void send_close_req(int idx)
{
    if (idx < 0 || idx >= MAX_WINDOWS) return;
    window_t *w = &windows[idx];
    if (!w->active) return;
    harp_event_t ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = HARP_EVENT_CLOSE_REQ;
    send_window_event(w, &ev);
}

void wm_close_window(int idx)
{
    if (idx < 0 || idx >= MAX_WINDOWS) return;
    window_t *w = &windows[idx];
    if (!w->active) return;
    anim_ghost_spawn(w);
    if (w->evsock) socket_close(w->evsock);
    w->evsock = NULL;
    shell_tray_remove(w->pid);
    socket_delete(w->evname);
    zen_shm_close(w->shmname);
    w->active  = 0;
    w->dirty_valid = 0;
    w->shmbuf  = NULL;
    if (drag_win == idx) { drag_win = -1; dragging = 0; }
    if (focused_win == idx) focused_win = -1;
    z_remove(idx);
    set_focused_window(z_top());
}





int current_ws;

static void ws_park(int i, int away)
{
    windows[i].minimized = windows[i].away = away;
}

void ws_switch(int ws)
{
    if (ws == current_ws || ws < 0 || ws >= WORKSPACES)
        return;
    for (int i = 0; i < MAX_WINDOWS; i++)
    {
        window_t *w = &windows[i];
        if (!w->active)
            continue;
        if (w->ws == current_ws && !w->minimized)
            ws_park(i, 1);
        else if (w->ws == ws && w->away)
            ws_park(i, 0);
    }
    current_ws = ws;
    set_focused_window(z_top());
    damage_all();
}

void ws_send(int idx, int ws)
{
    if (ws == current_ws || ws < 0 || ws >= WORKSPACES)
        return;
    windows[idx].ws = ws;
    ws_park(idx, 1);
    set_focused_window(z_top());
    damage_all();
}

int fs_active(void)
{
    return focused_win >= 0 && windows[focused_win].active && !windows[focused_win].minimized && windows[focused_win].full;
}

int window_visible(const window_t *w)
{
    return w->active && (!w->minimized || w->anim_kind == ANIM_MIN);
}

int dash_area_top(void)
{
    return (int)SCR_H - DASH_MARGIN - DASH_H;
}

int clock_dash_layout(int *x, int *y, int *w)
{
    if (x) *x = (int)SCR_W - CLOCK_W;
    if (y) *y = dash_area_top() + dock_off;
    if (w) *w = CLOCK_W;
    return 1;
}

int screenshot_dash_layout(int *x, int *y, int *w)
{
    if (x) *x = DASH_MARGIN + LEFT_W + DASH_GAP;
    if (y) *y = dash_area_top();
    if (w) *w = LAUNCH_PAD * 2 + LAUNCH_ICON;
    return 1;
}

int start_dash_layout(int *x, int *y, int *w)
{
    if (x) *x = 0;
    if (y) *y = 0;
    if (w) *w = ACT_W;
    return 1;
}

int dock_shift(void) { return dock_off; }

int work_bottom(void) { return dock_autohide ? (int)SCR_H : dash_area_top(); }

void dock_step(int py, int hold)
{
    static uint32_t last;
    int near = py >= (int)SCR_H - 2 || (dock_off < DASH_H && py >= dash_area_top() - 12);
    int target = !dock_autohide || hold || near ? 0 : DASH_H;
    uint32_t now = anim_now();
    if (target == dock_off || now - last < 12) return;
    last = now;
    dock_off += target > dock_off ? 6 : -6;
    if (dock_off > DASH_H) dock_off = DASH_H;
    if (dock_off < 0) dock_off = 0;
    damage_rect(0, dash_area_top() - 24, (int)SCR_W, DASH_H + 24);
}

int win_pinned(int idx)
{
    int a = app_for_title(windows[idx].title);
    return a >= 0 && launcher_apps[a].dock;
}

static int dock_extra(void)
{
    int n = 0;
    for (int i = 0; i < MAX_WINDOWS; i++)
        if (windows[i].active && !win_pinned(i)) n++;
    int room = ((int)SCR_W - CLOCK_W - shell_tray_width() - 40 - LEAD - 2 * LAUNCH_PAD - DASH_PAD) / LEAD - dock_count;
    if (n > room) n = room;
    return n > 0 ? n : 0;
}

static int dock_width(int pinned, int extra)
{
    return LAUNCH_PAD * 2 + LAUNCH_ICON + (pinned + extra) * LEAD + (pinned && extra ? DASH_PAD : 0);
}

int launcher_dash_layout(int *x, int *y, int *w)
{
    if (x) *x = 0;
    if (y) *y = dash_area_top() + dock_off;
    if (w) *w = dock_width(dock_count, dock_extra());
    return 1;
}

int running_dash_layout(int *x, int *y, int *w, int *visible_count)
{
    int extra = dock_extra();
    if (y) *y = dash_area_top() + dock_off;
    if (x) *x = LAUNCH_PAD + LEAD + dock_count * LEAD + (dock_count && extra ? DASH_PAD : 0);
    if (w) *w = extra ? extra * LEAD - LAUNCH_GAP : 0;
    if (visible_count) *visible_count = extra;
    return extra > 0;
}

int dash_btn_at(int x, int y)
{
    if (fs_active())
        return -1;
    int rx = 0, ry = 0, total_w = 0, visible = 0;
    if (!running_dash_layout(&rx, &ry, &total_w, &visible)) return -1;
    if (x < rx || x >= rx + total_w || y < ry || y >= ry + DASH_H) return -1;
    int bx = rx, shown = 0;
    for (int i = 0; i < MAX_WINDOWS; i++) {
        if (!windows[i].active || win_pinned(i)) continue;
        if (shown >= visible) break;
        if (x >= bx && x < bx + LAUNCH_ICON) return i;
        bx += LAUNCH_ICON + LAUNCH_GAP;
        shown++;
    }
    return -1;
}

int launcher_btn_at(int x, int y)
{
    if (fs_active())
        return -1;
    int lx = 0, ly = 0, lw = 0;
    if (!launcher_dash_layout(&lx, &ly, &lw)) return -1;
    if (x < lx || x >= lx + lw || y < ly - 10 || y >= ly + DASH_H) return -1;
    int ix = lx + LAUNCH_PAD + LEAD;
    for (int k = 0; k < dock_count; k++) {
        if (x >= ix - LAUNCH_GAP / 2 && x < ix + LAUNCH_ICON + LAUNCH_GAP / 2) return dock_idx[k];
        ix += LAUNCH_ICON + LAUNCH_GAP;
    }
    return -1;
}

int screenshot_btn_at(int x, int y)
{
    (void)x;
    (void)y;
    return -1;
}

int start_btn_at(int x, int y)
{
    if (fs_active())
        return -1;
    return (x >= 0 && x < LAUNCH_PAD + LAUNCH_ICON + LAUNCH_GAP / 2 && y >= dash_area_top() + dock_off && y < (int)SCR_H) ? 0 : -1;
}

static int ctl_hit(int idx, int x, int y, int slot)
{
    window_t *w = &windows[idx];
    int dx = x - (w->x + 16 + slot * 20), dy = y - (w->y + TITLEBAR_H / 2);
    return dx * dx + dy * dy <= 9 * 9;
}

int close_btn_at(int idx, int x, int y) { return ctl_hit(idx, x, y, 0); }

int min_btn_at(int idx, int x, int y) { return ctl_hit(idx, x, y, 1); }

int zoom_btn_at(int idx, int x, int y) { return windows[idx].resizable && ctl_hit(idx, x, y, 2); }

int app_for_title(const char *title)
{
    if (!title || !*title) return -1;
    for (int i = 0; i < launcher_app_count; i++) {
        const char *n = launcher_apps[i].name;
        size_t nl = strlen(n);
        if (!nl) continue;
        size_t k = 0;
        while (k < nl && title[k] && tolower((unsigned char)title[k]) == tolower((unsigned char)n[k])) k++;
        if (k == nl && (title[k] == 0 || title[k] == ' ' || title[k] == '-' || title[k] == ':')) return i;
    }
    return -1;
}
