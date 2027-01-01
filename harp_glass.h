#ifndef HARP_GLASS_H
#define HARP_GLASS_H
#include <stdint.h>

const uint32_t *glass_render(const uint32_t *blur, int sw, int sh, int scale, int off_x, int off_y,
                             int w, int h, int r, int cx, int cy, int cw, int ch);
void glass_release(void);

#endif
