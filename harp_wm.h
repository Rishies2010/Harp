/**
 * 
 * @file : harp_wm.h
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

#pragma once
#include <stdint.h>
#include "harp_proto.h"
#include "harp_platform.h"

#define MAX_WINDOWS 32
#ifdef HARP_BUILD_LINUX
#define MAX_LAUNCH_APPS 200
#else
#define MAX_LAUNCH_APPS 48
#endif
#define TITLEBAR_H  28
#define TOPBAR_H     0
#define ACT_W       96
#define CLOCK_W     96
#define LEAD        (LAUNCH_ICON + LAUNCH_GAP)
#define WIN_R        10

typedef struct {
    int active;
#ifdef HARP_BUILD_LINUX
    char path[512];
#else
    char path[128];
#endif
    uint32_t color;
    char label[4];
    char args[96];
    char name[32];
#ifdef HARP_BUILD_LINUX
    char icon[96];
#else
    char icon[32];
#endif
    char symbol[24];
    int dock;
    void *icon_dock;
    void *icon_menu;
} launcher_app_t;

typedef struct {
    int      active;
    int      minimized;
    int      ws, away, ontop, full;
    int      dirty_valid;
    int      anim_kind;
    uint32_t anim_t0;
    int      ax, ay;
    uint32_t pid;
    int32_t  x, y, w, h;
    int32_t  dirty_x, dirty_y, dirty_w, dirty_h;
    int      resizable;
    int      min_w, min_h;
    int      rq_w, rq_h;
    uint32_t rq_t;
    int      read_index;  /* which shm half (0/1) currently holds the ready frame */
    char     title[64];
    char     shmname[32];
    char     evname[32];
    uint8_t       *shmbuf;
    socket_file_t *evsock;
} window_t;

extern window_t windows[MAX_WINDOWS];
extern int      zstack[MAX_WINDOWS];
extern int      zcount;
extern int      focused_win;
extern int      captured_win;
extern int      drag_win;
extern int      drag_start_x, drag_start_y;
extern int      drag_base_x, drag_base_y;
extern int      dragging;
extern int      resize_win;
extern int      resize_edges;
extern int      resize_start_x, resize_start_y;
extern int      resize_base_w, resize_base_h;
#define RESIZE_L 1
#define RESIZE_R 2
#define RESIZE_T 4
#define RESIZE_B 8
#define RESIZE_GRAB 6
int  resize_edges_at(int idx, int x, int y);
extern uint32_t SCR_W, SCR_H;
extern launcher_app_t launcher_apps[MAX_LAUNCH_APPS];
extern int launcher_app_count;

void wm_init(void);
void z_raise(int i);
void z_remove(int i);
int  z_top(void);
void set_focused_window(int idx);
void clamp_window(window_t *w);
int  win_at(int x, int y);
int  client_window_at(int x, int y);
int  titlebar_at(int idx, int x, int y);
int  close_btn_at(int idx, int x, int y);
void send_window_event(window_t *w, const harp_event_t *ev);
void mark_window_dirty(window_t *w, int x, int y, int w_dirty, int h_dirty);
void send_mouse_event(int idx, uint16_t type, uint16_t code, int32_t value, int x, int y, uint32_t mods);
void send_mouse_raw_event(int idx, int32_t dx, int32_t dy, uint32_t mods);
void send_key_event(int idx, uint16_t code, int32_t value, uint32_t mods, int key);
void send_close_req(int idx);
void wm_close_window(int idx);
int  dash_area_top(void);
int  clock_dash_layout(int *x, int *y, int *w);
int  screenshot_dash_layout(int *x, int *y, int *w);
int  start_dash_layout(int *x, int *y, int *w);
int  launcher_dash_layout(int *x, int *y, int *w);
int  running_dash_layout(int *x, int *y, int *w, int *visible_count);
int  screenshot_btn_at(int x, int y);
int  zoom_btn_at(int idx, int x, int y);
int  win_pinned(int idx);
extern int dock_autohide;
int  dock_shift(void);
int  work_bottom(void);
void dock_step(int py, int hold);
int  start_btn_at(int x, int y);
int  launcher_btn_at(int x, int y);
int  dash_btn_at(int x, int y);
int  min_btn_at(int idx, int x, int y);
int  app_for_title(const char *title);
int  window_visible(const window_t *w);
#define WORKSPACES 4
extern int current_ws;
void ws_switch(int ws);
int  fs_active(void);
void ws_send(int idx, int ws);
extern int dock_idx[MAX_LAUNCH_APPS];
extern int dock_count;
#define DASH_GAP     8
#define DASH_PAD    10
#define LAUNCH_PAD   7
#define LAUNCH_GAP   8
#define BTN_W      128
#define BTN_H       34
#define LEFT_W     112
#define DASH_H      56
#define DASH_MARGIN  0
#define DASH_R      12
#define LAUNCH_ICON 44
#define SHADOW_WIN  22
