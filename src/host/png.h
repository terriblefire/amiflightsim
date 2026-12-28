#ifndef HOST_PNG_H
#define HOST_PNG_H
#include <stdint.h>
int png_write(const char *path, const uint8_t *pixels, int w, int h, uint8_t rgb[256][3]);
#endif
