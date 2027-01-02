#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "harp_shell.h"
#include "harp_wm.h"
#include "harp_draw.h"
#include "harp_anim.h"

#define NOTES 16
#define TOASTS 3
#define TRAYS 8
#define TOAST_W 320
#define TOAST_H 64
#define TOAST_MS 5000
#define ROW 52
#define SHOWN 6
#define CELL 30

typedef struct
{
    uint32_t pid, born;
    char title[64], body[64];
    int live;
} note_t;

typedef struct
{
    uint32_t pid, rgb;
    char icon[24];
} tray_t;

static note_t notes[NOTES];
static tray_t trays[TRAYS];
static int count, tray_count, panel, unread, quiet, shown_ws;
static uint32_t level_at;
static int sheet, level = -1, muted_icon;
static zen_powerinfo_t power;
static uint32_t power_at;

static int status_cells(void)
{
    return 2 + !!(power.flags & ZEN_POWER_BATTERY);
}
static int sw_list[MAX_WINDOWS], sw_count, sw_sel;

void shell_card(int x, int y, int w, int h)
{
    bb_shadow(x, y, w, h, 14, 20, 8, 120);
    bb_rrect_backdrop(x, y, w, h, 14);
    bb_rrect_a(x, y, w, h, 14, 0xC81C1E24u, ROUND_ALL);
    bb_rrect_ring(x, y, w, h, 14, 0x2EFFFFFFu);
}

static const char *const keys[][2] = {
    {"Super", "App menu"}, {"Super + L", "Lock"}, {"Super + Enter", "Terminal"}, {"Super + Q", "Close window"},
    {"Super + F", "Fullscreen"}, {"Super + Arrows", "Snap"}, {"Super + D", "Show desktop"}, {"Super + T", "Keep on top"},
    {"Super + V", "Clipboard"},
    {"Super + 1-4", "Workspace"}, {"Super + Shift + 1-4", "Move window"}, {"Alt + Tab", "Switch windows"},
    {"PrintScreen", "Screenshot"}, {"Super + /", "This sheet"}};

#define KEYS ((int)(sizeof(keys) / sizeof(*keys)))

static void level_area(void)
{
    damage_rect((int)SCR_W / 2 - 160, 0, 320, 120);
}

void volume_key(int delta)
{
    static int muted = -1;
    int now = volume_get();
    if (now < 0)
        return;
    if (delta)
        muted = -1;
    if (!delta && muted >= 0)
        now = muted, muted = -1;
    else if (!delta)
        muted = now, now = 0;
    else
        now = now + delta < 0 ? 0 : now + delta > 100 ? 100 : now + delta;
    volume_set(now);
    level = now;
    muted_icon = !now;
    level_at = anim_now();
    level_area();
}

void sheet_toggle(void)
{
    sheet = !sheet;
    damage_all();
}

static void overlays(void)
{
    if (level >= 0)
    {
        int x = (int)SCR_W / 2 - 120, y = 40;
        shell_card(x, y, 240, 48);
        draw_zicon("volume", x + 16, y + 15, 18, 0xFFFFFF, 255);
        bb_rrect_a(x + 46, y + 21, 176, 6, 3, 0x30FFFFFFu, ROUND_ALL);
        bb_rrect_a(x + 46, y + 21, 6 + 170 * level / 100, 6, 3, (0xFF000000u | harp_accent), ROUND_ALL);
    }
    if (!sheet)
        return;
    int w = 420, h = 56 + KEYS * 26, x = ((int)SCR_W - w) / 2, y = ((int)SCR_H - h) / 2;
    shell_card(x, y, w, h);
    bb_text_at(x + 24, text_baseline(y + 14, 24, 16), 16, 0xF2F4F6, "Keyboard shortcuts");
    for (int i = 0; i < KEYS; i++)
    {
        bb_text_at(x + 24, text_baseline(y + 46 + i * 26, 22, 13), 13, 0x9AA0A8, keys[i][1]);
        bb_text_at(x + w - 24 - text_w_sz(keys[i][0], 13), text_baseline(y + 46 + i * 26, 22, 13), 13, 0xF2F4F6, keys[i][0]);
    }
}

static void switcher_area(void)
{
    damage_rect(0, (int)SCR_H / 2 - 90, (int)SCR_W, 180);
}

void switcher_step(void)
{
    if (!sw_count)
    {
        for (int i = zcount - 1; i >= 0; i--)
            if (windows[zstack[i]].active && !windows[zstack[i]].minimized)
                sw_list[sw_count++] = zstack[i];
        sw_sel = 0;
    }
    if (sw_count)
        sw_sel = (sw_sel + 1) % sw_count;
    switcher_area();
}

int switcher_update(int held)
{
    if (!sw_count || held)
        return -1;
    int idx = sw_list[sw_sel];
    sw_count = 0;
    switcher_area();
    return windows[idx].active ? idx : -1;
}

static void switcher_draw(void)
{
    if (!sw_count)
        return;
    int cell = ((int)SCR_W - 64) / sw_count;
    cell = cell > 140 ? 140 : cell;
    int w = cell * sw_count + 24, x = ((int)SCR_W - w) / 2, y = (int)SCR_H / 2 - 70;
    shell_card(x, y, w, 132);
    for (int i = 0; i < sw_count; i++)
    {
        window_t *win = &windows[sw_list[i]];
        int cx = x + 12 + i * cell;
        char line[64], letter[2] = {win->title[0] ? win->title[0] : '?', 0};
        if (i == sw_sel)
            bb_rrect_a(cx, y + 12, cell, 108, 10, 0x30FFFFFFu, ROUND_ALL);
        bb_rrect_a(cx + cell / 2 - 28, y + 24, 56, 56, 12, 0xFF3A3F4Au, ROUND_ALL);
        bb_text_at(cx + cell / 2 - text_w_sz(letter, 26) / 2, text_baseline(y + 24, 56, 26), 26, 0xF2F4F6, letter);
        fit_text(line, sizeof(line), win->title, cell - 12, 12);
        bb_text_at(cx + cell / 2 - text_w_sz(line, 12) / 2, text_baseline(y + 90, 20, 12), 12, 0xF2F4F6, line);
    }
}


static int tray_x(void)
{
    return (int)SCR_W - CLOCK_W - shell_tray_width();
}

int shell_tray_width(void)
{
    return 16 + (tray_count + status_cells() + 2) * CELL;
}

static void toast_area(void)
{
    damage_rect((int)SCR_W - TOAST_W - 60, 0, TOAST_W + 60, TOASTS * (TOAST_H + 8) + TOPBAR_H + 50);
}

static int panel_height(void)
{
    int n = count < SHOWN ? count : SHOWN;
    return 44 + (n ? n * ROW : ROW) + 8;
}

static void panel_box(int *x, int *y, int *w, int *h)
{
    *w = TOAST_W;
    *h = panel_height();
    *x = tray_x() + shell_tray_width() - TOAST_W;
    *y = dash_area_top() - *h - 8;
}

static void panel_area(void)
{
    damage_rect((int)SCR_W - TOAST_W - 160, dash_area_top() - 44 - SHOWN * ROW - 80, TOAST_W + 160, 44 + SHOWN * ROW + 80);
}

static void tray_area(void)
{
    damage_rect(0, 0, (int)SCR_W, TOPBAR_H);
    damage_rect(0, dash_area_top() - 14, (int)SCR_W, (int)SCR_H - dash_area_top() + 14);
}

void shell_notify(uint32_t pid, const char *title, const char *body)
{
    memmove(notes + 1, notes, sizeof(note_t) * (NOTES - 1));
    memset(notes, 0, sizeof(note_t));
    notes[0].pid = pid;
    notes[0].born = anim_now();
    notes[0].live = !quiet;
    snprintf(notes[0].title, sizeof(notes[0].title), "%.63s", title);
    snprintf(notes[0].body, sizeof(notes[0].body), "%.63s", body);
    if (count < NOTES)
        count++;
    unread = !panel;
    toast_area();
    panel_area();
    tray_area();
}

void shell_body(uint32_t pid, const char *body)
{
    if (!count || notes[0].pid != pid)
        return;
    snprintf(notes[0].body, sizeof(notes[0].body), "%.63s", body);
    toast_area();
    panel_area();
}

void shell_tray_set(uint32_t pid, const char *spec, uint32_t rgb)
{
    int i = 0;
    while (i < tray_count && trays[i].pid != pid)
        i++;
    if (i < tray_count && !strcmp(trays[i].icon, spec))
        return;
    if (i == TRAYS)
        return;
    if (i == tray_count)
        tray_count++;
    trays[i].pid = pid;
    trays[i].rgb = rgb ? rgb : 0xFFFFFF;
    snprintf(trays[i].icon, sizeof(trays[i].icon), "%.23s", spec);
    tray_area();
}

void shell_tray_remove(uint32_t pid)
{
    for (int i = 0; i < tray_count; i++)
        if (trays[i].pid == pid)
        {
            tray_area();
            memmove(trays + i, trays + i + 1, sizeof(tray_t) * (size_t)(tray_count - i - 1));
            tray_count--;
            return;
        }
}

int shell_tray_cell(uint32_t pid, int *x, int *y)
{
    for (int i = 0; i < tray_count; i++)
        if (trays[i].pid == pid)
        {
            *x = tray_x() + 14 + i * CELL;
            *y = dash_area_top() + dock_shift() + (DASH_H - 18) / 2;
            return 1;
        }
    return 0;
}

int shell_rect(int i, int *x, int *y, int *w, int *h)
{
    if (i == 0)
    {
        int n = 0;
        for (int k = 0; k < count && n < TOASTS; k++)
            n += notes[k].live;
        *x = (int)SCR_W - TOAST_W - 16, *y = TOPBAR_H + 12, *w = TOAST_W, *h = n * (TOAST_H + 8);
        return n > 0;
    }
    panel_box(x, y, w, h);
    return panel;
}

static int inside(int px, int py, int x, int y, int w, int h)
{
    return px >= x && px < x + w && py >= y && py < y + h;
}

int shell_click(int px, int py, uint32_t *pid)
{
    int x, y, w, h;
    *pid = 0;
    for (int i = 0, n = 0; i < count && n < TOASTS; i++)
    {
        if (!notes[i].live)
            continue;
        if (inside(px, py, (int)SCR_W - TOAST_W - 16, TOPBAR_H + 12 + n++ * (TOAST_H + 8), TOAST_W, TOAST_H))
        {
            notes[i].live = 0;
            *pid = notes[i].pid;
            toast_area();
            return 1;
        }
    }
    int tx = tray_x(), tw = shell_tray_width();
    if (!fs_active() && inside(px, py, tx, dash_area_top() + dock_shift(), tw, DASH_H))
    {
        int cell = (px - tx - 8) / CELL;
        if (cell >= 0 && cell < tray_count)
            *pid = trays[cell].pid;
        else if (cell == tray_count)
            shell_notify(0, "Network", power.flags & ZEN_POWER_NET ? "Connected" : "Offline");
        else if (cell == tray_count + 1)
            volume_key(0);
        else if (cell == tray_count + status_cells())
            ws_switch((current_ws + 1) % WORKSPACES);
        else
        {
            panel = !panel;
            unread = 0;
            panel_area();
            tray_area();
        }
        return 1;
    }
    if (!panel)
        return 0;
    panel_box(&x, &y, &w, &h);
    panel_area();
    if (!inside(px, py, x, y, w, h))
    {
        panel = 0;
        return 0;
    }
    if (py < y + 44 && px > x + w - 90)
    {
        count = 0;
        toast_area();
    }
    else if (py < y + 44 && px > x + w - 140)
        quiet = !quiet;
    return 1;
}

void shell_step(uint32_t now)
{
    if (!power_at || now - power_at > 3000)
    {
        zen_powerinfo_t fresh;
        power_at = now ? now : 1;
        memset(&fresh, 0, sizeof(fresh));
        zen_powerinfo(&fresh);
        if (memcmp(&fresh, &power, sizeof(power)))
        {
            power = fresh;
            damage_all();
        }
    }
    if (level >= 0 && now - level_at > 1500)
    {
        level = -1;
        level_area();
    }
    if (shown_ws != current_ws)
    {
        shown_ws = current_ws;
        tray_area();
    }
    for (int i = 0; i < count; i++)
    {
        uint32_t age = now - notes[i].born;
        if (!notes[i].live)
            continue;
        if (age > TOAST_MS)
            notes[i].live = 0;
        if (age < 300 || !notes[i].live)
            toast_area();
    }
}

static void note_text(const note_t *n, int x, int y, int w)
{
    char line[80];
    fit_text(line, sizeof(line), n->title, w, 14);
    bb_text_at(x, text_baseline(y, 20, 14), 14, 0xF2F4F6, line);
    fit_text(line, sizeof(line), n->body, w, 12);
    bb_text_at(x, text_baseline(y + 22, 16, 12), 12, 0x9AA0A8, line);
}

static void pill_draw(void)
{
    int cx = tray_x() + 8, cy = dash_area_top() + dock_shift() + (DASH_H - 18) / 2;
    for (int i = 0; i < tray_count; i++, cx += CELL)
        draw_zicon(trays[i].icon, cx + 6, cy, 18, trays[i].rgb, 255);
    draw_zicon("network", cx + 6, cy, 18, power.flags & ZEN_POWER_NET ? 0xFFFFFF : 0x6E747C, 255);
    cx += CELL;
    draw_zicon("volume", cx + 6, cy, 18, muted_icon ? 0x6E747C : 0xFFFFFF, 255);
    cx += CELL;
    if (power.flags & ZEN_POWER_BATTERY)
    {
        char pct[8];
        snprintf(pct, sizeof(pct), "%d%%", (int)power.percent);
        bb_text_at(cx + 15 - text_w_sz(pct, 11) / 2, text_baseline(cy - 1, 20, 11), 11,
                   power.percent < 20 ? 0xFF453A : 0xF2F4F6, pct);
        cx += CELL;
    }
    char space[2] = {(char)('1' + current_ws), 0};
    bb_rrect_a(cx + 5, cy - 1, 20, 20, 6, 0x28FFFFFFu, ROUND_ALL);
    bb_text_at(cx + 15 - text_w_sz(space, 13) / 2, text_baseline(cy - 1, 20, 13), 13, 0xF2F4F6, space);
    cx += CELL;
    draw_zicon("bell", cx + 6, cy, 18, quiet ? 0x6E747C : 0xFFFFFF, 255);
    if (unread)
        bb_circle_a((float)(cx + 23), (float)(cy + 2), 4.0f, 0xFFFF453Au);
}

void shell_draw(void)
{
    draw_set_alpha(255);
    if (!fs_active())
        pill_draw();
    for (int i = 0, n = 0; i < count && n < TOASTS; i++)
    {
        if (!notes[i].live)
            continue;
        float in = ease_out_cubic(anim_clamp01((float)(anim_now() - notes[i].born) / 280.0f));
        int tx = (int)SCR_W - TOAST_W - 16 + (int)((1.0f - in) * 40.0f), ty = TOPBAR_H + 12 + n++ * (TOAST_H + 8);
        draw_set_alpha((uint32_t)(in * 255.0f));
        shell_card(tx, ty, TOAST_W, TOAST_H);
        note_text(&notes[i], tx + 16, ty + 13, TOAST_W - 32);
        draw_set_alpha(255);
    }
    switcher_draw();
    overlays();
    if (!panel)
        return;
    int px, py, pw, ph;
    panel_box(&px, &py, &pw, &ph);
    shell_card(px, py, pw, ph);
    bb_text_at(px + 16, text_baseline(py + 10, 24, 15), 15, 0xF2F4F6, "Notifications");
    bb_text_at(px + pw - 76, text_baseline(py + 10, 24, 12), 12, harp_accent, "Clear All");
    bb_text_at(px + pw - 130, text_baseline(py + 10, 24, 12), 12, quiet ? 0xFF9F0A : 0x6E747C, quiet ? "DND on" : "DND off");
    if (!count)
        bb_text_at(px + 16, text_baseline(py + 44, ROW, 13), 13, 0x9AA0A8, "A very deserted place.");
    for (int i = 0; i < count && i < SHOWN; i++)
    {
        bb_rect_a(px + 16, py + 42 + i * ROW, pw - 32, 1, 0x1EFFFFFFu);
        note_text(&notes[i], px + 16, py + 50 + i * ROW, pw - 32);
    }
}

int volume_get(void)
{
#ifdef HARP_BUILD_LINUX
    FILE *f = popen("wpctl get-volume @DEFAULT_AUDIO_SINK@ 2>/dev/null", "r");
    float v = -1.0f;
    if (f && fscanf(f, "Volume: %f", &v) != 1)
        v = -1.0f;
    if (f)
        pclose(f);
    return v < 0 ? -1 : v > 1.0f ? 100 : (int)(v * 100.0f + 0.5f);
#else
    uint32_t v = 0;
    int fd = open("/dev/dsp", O_WRONLY);
    if (fd < 0)
        return -1;
    int ok = zen_ioctl(fd, 0x4104, &v) >= 0;
    close(fd);
    return ok ? (int)(v > 100 ? 100 : v) : -1;
#endif
}

void volume_set(int pct)
{
#ifdef HARP_BUILD_LINUX
    char cmd[80];
    snprintf(cmd, sizeof(cmd), "wpctl set-volume @DEFAULT_AUDIO_SINK@ %d%% &", pct);
    if (system(cmd))
        perror("wpctl");
#else
    uint32_t v = (uint32_t)pct;
    int fd = open("/dev/dsp", O_WRONLY);
    if (fd < 0)
        return;
    zen_ioctl(fd, 0x4103, &v);
    close(fd);
#endif
}
