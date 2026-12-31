#pragma once

void clip_add(const char *text);
void clip_chunk(const char *text, int more);
void clip_toggle(void);
int clip_open(void);
void clip_key(int key);
void cal_toggle(void);
int panels_click(int x, int y);
void panels_draw(void);
int panels_rect(int i, int *x, int *y, int *w, int *h);
void preview_set(int zone);
void magnet(int idx, int *x, int *y);
