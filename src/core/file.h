/* Reading our files, which are big-endian and laid out as the 68k has them in memory. */
#ifndef CORE_FILE_H
#define CORE_FILE_H

#include <stdint.h>
#include <stdio.h>

int file_longs(FILE *in, int32_t *to, size_t n);        /* 0 = there are not so many */
void *file_array(FILE *in, size_t size, size_t n);      /* its own memory; NULL = failed */

/* the other way round on machines that are little-endian */
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
void swap16(void *p, size_t n);
void swap32(void *p, size_t n);
#else
#define swap16(p, n) ((void)0)
#define swap32(p, n) ((void)0)
#endif

#endif
