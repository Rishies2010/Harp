#include <fcntl.h>
#include <stdio.h>
#include <unistd.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "harp_panels.h"
#include "harp_shell.h"
#include "harp_input.h"
#include "harp_wm.h"
#include "harp_draw.h"

#define CLIPS 9
#define CLIP_LEN 1024
#define CLIP_W 440
#define CLIP_ROW 38
#define CAL_W 300
#define CAL_H 290
#define MAGNET 14

static char clips[CLIPS][CLIP_LEN], pending[CLIP_LEN];
static int clip_count, clip_shown, cal_shown, cal_shift, zone;

void clip_add(const char *text)
{
    if (!text || !*text)
        return;
    char copy[CLIP_LEN];
    snprintf(copy, sizeof(copy), "%s", text);
    int at = 0;
    while (at < clip_count && strcmp(clips[at], copy))
        at++;
    if (at == clip_count && clip_count < CLIPS)
        clip_count++;
    if (at == CLIPS)
        at--;
    memmove(clips[1], clips[0], (size_t)at * CLIP_LEN);
    memcpy(clips[0], copy, CLIP_LEN);
    damage_all();
}

void clip_chunk(const char *text, int more)
{
    strncat(pending, text, sizeof(pending) - strlen(pending) - 1);
    if (more)
        return;
    clip_add(pending);
#ifdef HARP_BUILD_LINUX
    harp_linux_copy(pending);
#endif
    pending[0] = 0;
}

#ifndef HARP_BUILD_LINUX
static void harp_clip_store(const char *text)
{
    int fd = open("/tmp/harp.clip", O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (fd < 0)
        return;
    if (write(fd, text, strlen(text)) < 0)
        perror("clipboard");
    close(fd);
}
#endif

static void type_text(const char *s)
{
#ifdef HARP_BUILD_LINUX
    harp_linux_copy(s);
    shell_notify(0, "Copied to clipboard", "Press Ctrl+V to paste");
#else
    for (int n = 0; *s && n < 512 && focused_win >= 0; s++, n++)
        for (uint16_t code = 1; code < 58; code++)
        {
            uint32_t mods = 0;
            int k = translate_key(code, mods, 1);
            if (k != (unsigned char)*s)
                k = translate_key(code, mods = HARP_MOD_SHIFT, 1);
            if (k != (unsigned char)*s)
                continue;
            send_key_event(focused_win, code, 1, mods, k);
            send_key_event(focused_win, code, 0, mods, k);
            break;
        }
#endif
}

static void clip_pick(int i)
{
    char text[CLIP_LEN];
    if (i < 0 || i >= clip_count)
        return;
    memcpy(text, clips[i], CLIP_LEN);
    clip_shown = 0;
    clip_add(text);
#ifndef HARP_BUILD_LINUX
    harp_clip_store(text);
#endif
    type_text(text);
    damage_all();
}

void clip_toggle(void)
{
    clip_shown = !clip_shown;
    cal_shown = 0;
    damage_all();
}

int clip_open(void)
{
    return clip_shown;
}

void clip_key(int key)
{
    if (key >= '1' && key <= '9')
        clip_pick(key - '1');
    else if (key == '\n')
        clip_pick(0);
}

void cal_toggle(void)
{
    cal_shown = !cal_shown;
    cal_shift = 0;
    clip_shown = 0;
    damage_all();
}

static int clip_box(int *x, int *y, int *w, int *h)
{
    *w = CLIP_W;
    *h = 56 + (clip_count ? clip_count : 1) * CLIP_ROW;
    *x = ((int)SCR_W - *w) / 2;
    *y = ((int)SCR_H - *h) / 2;
    return clip_shown;
}

static int cal_box(int *x, int *y, int *w, int *h)
{
    *w = CAL_W;
    *h = CAL_H;
    *x = (int)SCR_W - CAL_W - 8;
    *y = dash_area_top() - CAL_H - 8;
    return cal_shown;
}

int panels_rect(int i, int *x, int *y, int *w, int *h)
{
    return i ? cal_box(x, y, w, h) : clip_box(x, y, w, h);
}

int panels_click(int px, int py)
{
    int x, y, w, h;
    if (clip_box(&x, &y, &w, &h))
    {
        if (px >= x && px < x + w && py >= y + 46 && py < y + h)
            clip_pick((py - y - 46) / CLIP_ROW);
        else
            clip_shown = 0;
        damage_all();
        return 1;
    }
    if (cal_box(&x, &y, &w, &h))
    {
        damage_all();
        if (px < x || px >= x + w || py < y || py >= y + h)
        {
            int kx = 0, ky = 0, kw = 0;
            clock_dash_layout(&kx, &ky, &kw);
            if (px < kx || py < ky)
                cal_shown = 0;
            return 0;
        }
        if (py < y + 48)
            cal_shift += px < x + 60 ? -1 : px > x + w - 60 ? 1 : 0;
        return 1;
    }
    return 0;
}

static void centered(int cx, int y, int size, uint32_t color, const char *s)
{
    bb_text_at(cx - text_w_sz(s, size) / 2, text_baseline(y, 24, size), size, color, s);
}

static long civil_days(int y, int m, int d)
{
    y -= m <= 2;
    long era = y / 400, yoe = y - era * 400;
    long doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    return era * 146097 + yoe * 365 + yoe / 4 - yoe / 100 + doy - 719468;
}

static void civil_date(long days, int *y, int *m, int *d)
{
    long z = days + 719468, era = z / 146097, doe = z - era * 146097;
    long yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    long doy = doe - (365 * yoe + yoe / 4 - yoe / 100), mp = (5 * doy + 2) / 153;
    *d = (int)(doy - (153 * mp + 2) / 5 + 1);
    *m = (int)(mp < 10 ? mp + 3 : mp - 9);
    *y = (int)(yoe + era * 400 + (*m <= 2));
}

static void draw_calendar(int x, int y)
{
    static const char *const months[] = {"January", "February", "March", "April", "May", "June", "July",
                                         "August", "September", "October", "November", "December"};
    static const char *const days[] = {"Su", "Mo", "Tu", "We", "Th", "Fr", "Sa"};
    time_t now = time(NULL);
#ifdef HARP_BUILD_LINUX
    now += localtime(&now)->tm_gmtoff;
#endif
    if (now < 0) now = 0;
    int year, month, today;
    civil_date((long)(now / 86400), &year, &month, &today);
    int index = year * 12 + month - 1 + cal_shift;
    if (index < 1970 * 12) index = 1970 * 12;
    year = index / 12;
    month = index % 12 + 1;
    long first = civil_days(year, month, 1);
    int length = (int)(civil_days(year + (month == 12), month % 12 + 1, 1) - first);
    int lead = (int)((first + 4) % 7);
    shell_card(x, y, CAL_W, CAL_H);
    char title[48];
    snprintf(title, sizeof(title), "%s %d", months[month - 1], year);
    centered(x + CAL_W / 2, y + 14, 15, 0xF2F4F6, title);
    centered(x + 30, y + 14, 16, harp_accent, "<");
    centered(x + CAL_W - 30, y + 14, 16, harp_accent, ">");
    for (int i = 0; i < 7; i++)
        centered(x + 24 + i * 42, y + 48, 12, 0x6E747C, days[i]);
    for (int d = 1; d <= length; d++)
    {
        int slot = lead + d - 1, cx = x + 24 + slot % 7 * 42, cy = y + 80 + slot / 7 * 34;
        char num[4];
        snprintf(num, sizeof(num), "%d", d);
        if (!cal_shift && d == today)
            bb_circle_a((float)cx, (float)cy + 12, 14.0f, (0xFF000000u | harp_accent));
        centered(cx, cy, 13, 0xF2F4F6, num);
    }
}

static void draw_clips(int x, int y, int w, int h)
{
    shell_card(x, y, w, h);
    bb_text_at(x + 18, text_baseline(y + 12, 24, 15), 15, 0xF2F4F6, "Clipboard");
    if (!clip_count)
        bb_text_at(x + 18, text_baseline(y + 46, CLIP_ROW, 13), 13, 0x9AA0A8, "Nothing copied yet");
    for (int i = 0; i < clip_count; i++)
    {
        char num[4], flat[80], line[80];
        snprintf(num, sizeof(num), "%d", i + 1);
        snprintf(flat, sizeof(flat), "%.79s", clips[i]);
        for (char *p = flat; *p; p++)
            if ((unsigned char)*p < 32)
                *p = ' ';
        fit_text(line, sizeof(line), flat, w - 70, 13);
        bb_rect_a(x + 18, y + 46 + i * CLIP_ROW, w - 36, 1, 0x1EFFFFFFu);
        bb_text_at(x + 18, text_baseline(y + 46 + i * CLIP_ROW, CLIP_ROW, 12), 12, harp_accent, num);
        bb_text_at(x + 44, text_baseline(y + 46 + i * CLIP_ROW, CLIP_ROW, 13), 13, 0xF2F4F6, line);
    }
}

void panels_draw(void)
{
    int x, y, w, h;
    if (zone)
    {
        int zw = zone == 3 ? (int)SCR_W : (int)SCR_W / 2;
        bb_rrect_a(zone == 2 ? zw + 8 : 8, TOPBAR_H + 8, zw - 16, dash_area_top() - TOPBAR_H - 16, 14, (0x30000000u | harp_accent), ROUND_ALL);
        bb_rrect_ring(zone == 2 ? zw + 8 : 8, TOPBAR_H + 8, zw - 16, dash_area_top() - TOPBAR_H - 16, 14, (0x90000000u | harp_accent));
    }
    if (cal_box(&x, &y, &w, &h))
        draw_calendar(x, y);
    if (clip_box(&x, &y, &w, &h))
        draw_clips(x, y, w, h);
}

void preview_set(int z)
{
    if (z != zone)
        damage_all();
    zone = z;
}

static void pull(int *best, int *value, int candidate)
{
    int d = abs(candidate - *value);
    if (d < *best)
    {
        *best = d;
        *value = candidate;
    }
}

void magnet(int idx, int *x, int *y)
{
    int w = windows[idx].w, h = windows[idx].h + TITLEBAR_H, bx = MAGNET, by = MAGNET;
    int sx = *x, sy = *y;
    pull(&bx, &sx, 0);
    pull(&bx, &sx, (int)SCR_W - w);
    pull(&by, &sy, TOPBAR_H);
    pull(&by, &sy, work_bottom() - h);
    for (int i = 0; i < MAX_WINDOWS; i++)
    {
        window_t *o = &windows[i];
        if (i == idx || !o->active || o->minimized)
            continue;
        int ow = o->w, oh = o->h + TITLEBAR_H;
        if (*y < o->y + oh + MAGNET && *y + h > o->y - MAGNET)
        {
            pull(&bx, &sx, o->x + ow);
            pull(&bx, &sx, o->x - w);
            pull(&bx, &sx, o->x);
            pull(&bx, &sx, o->x + ow - w);
        }
        if (*x < o->x + ow + MAGNET && *x + w > o->x - MAGNET)
        {
            pull(&by, &sy, o->y + oh);
            pull(&by, &sy, o->y - h);
            pull(&by, &sy, o->y);
            pull(&by, &sy, o->y + oh - h);
        }
    }
    *x = sx;
    *y = sy;
}
