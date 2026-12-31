#pragma once

enum
{
#define CTX_RUN 100
#define CTX_ADMIN 101
#define CTX_PIN 102
#define CTX_WIN_MIN 103
#define CTX_WIN_MAX 104
#define CTX_WIN_TOP 105
#define CTX_WIN_NEXT 106
#define CTX_WIN_CLOSE 107
    CTX_NONE,
    CTX_OPEN,
    CTX_SHOW,
    CTX_DELETE,
    CTX_NEW_FOLDER,
    CTX_NEW_FILE,
    CTX_REFRESH,
    CTX_TERMINAL,
    CTX_FILES,
    CTX_SCREENSHOT,
    CTX_SETTINGS
};

void ctx_open(int x, int y, int on_item);
void ctx_close(void);
int ctx_is_open(void);
void ctx_hover(int x, int y);
int ctx_click(int x, int y);
void ctx_draw(void);
