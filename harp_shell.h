#pragma once
#include <stdint.h>

void shell_notify(uint32_t pid, const char *title, const char *body);
void shell_body(uint32_t pid, const char *body);
void shell_tray_set(uint32_t pid, const char *spec, uint32_t rgb);
void shell_tray_remove(uint32_t pid);
int shell_tray_width(void);
int shell_click(int x, int y, uint32_t *pid);
void shell_step(uint32_t now);
void shell_draw(void);
int shell_rect(int i, int *x, int *y, int *w, int *h);
void switcher_step(void);
void volume_key(int delta);
void shell_card(int x, int y, int w, int h);
void sheet_toggle(void);
int shell_tray_cell(uint32_t pid, int *x, int *y);
int switcher_update(int held);
int volume_get(void);
void volume_set(int pct);
