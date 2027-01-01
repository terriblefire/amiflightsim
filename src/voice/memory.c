/* Flite's memory: it asks for thousands of small pieces in a sentence. Those that are given back wait in a list for each
 * size, so that there is nothing to search. Only for one task. */
#include <stdlib.h>
#include <string.h>
#include "cst_alloc.h"
#include "cst_error.h"

#define STEP   8                        /* sizes go up in these */
#define SMALL  512
#define BLOCK  65536
typedef union piece { union piece *next; struct { unsigned size, pad; } is; } piece;
static piece *spare[SMALL / STEP + 1];
static char *left;
static unsigned room;

void *cst_safe_alloc(int size)
{
	const unsigned n = size > 0 ? ((unsigned)size + STEP - 1) / STEP : 1, bytes = n * STEP;
	piece *p;

	if (bytes > SMALL)
		p = malloc(sizeof *p + bytes);
	else if ((p = spare[n]))
		spare[n] = p->next;
	else {
		if (room < sizeof *p + bytes) {
			left = malloc(room = BLOCK);
		}
		p = (piece *)left;
		if (p) {
			left += sizeof *p + bytes;
			room -= sizeof *p + bytes;
		}
	}
	if (!p) {
		cst_errmsg("no memory\n");
		cst_error();
	}
	p->is.size = bytes;
	return memset(p + 1, 0, bytes);
}

void *cst_safe_calloc(int size) { return cst_safe_alloc(size); }

void cst_free(void *q)
{
	piece *p = (piece *)q - 1;

	if (!q)
		return;
	if (p->is.size > SMALL)
		free(p);
	else {
		const unsigned n = p->is.size / STEP;

		p->next = spare[n];
		spare[n] = p;
	}
}

void *cst_safe_realloc(void *q, int size)
{
	void *to = cst_safe_alloc(size);

	if (q) {
		const unsigned had = ((piece *)q - 1)->is.size;

		memcpy(to, q, had < (unsigned)size ? had : (unsigned)size);
		cst_free(q);
	}
	return to;
}
