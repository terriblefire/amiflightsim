#include <stdlib.h>

#include "core/file.h"

#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
void swap16(void *p, size_t n)
{
	uint16_t *w = p;

	for (; n; n--, w++)
		*w = __builtin_bswap16(*w);
}

void swap32(void *p, size_t n)
{
	uint32_t *l = p;

	for (; n; n--, l++)
		*l = __builtin_bswap32(*l);
}
#endif

int file_longs(FILE *in, int32_t *to, size_t n)
{
	int ok = fread(to, 4, n, in) == n;

	swap32(to, n);
	return ok;
}

void *file_array(FILE *in, size_t size, size_t n)
{
	void *p = malloc(n * size + 1);         /* + 1: never an empty block */

	if (p && fread(p, size, n, in) != n) {
		free(p);
		p = NULL;
	}
	return p;
}
