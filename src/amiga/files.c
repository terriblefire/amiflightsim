/* The saved flights: files in a drawer beside the program. */
#include <proto/dos.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "amiga/amiga.h"

#define DRAWER "flights"
#define ENDING ".flight"

static int by_name(const void *a, const void *b)
{
	return strcmp(a, b);
}

int files_list(char (**names)[MENU_NAME + 1])
{
	const BPTR drawer = Lock((STRPTR)DRAWER, ACCESS_READ);
	struct FileInfoBlock *info = AllocDosObject(DOS_FIB, NULL);
	int n = 0;

	free(*names);
	*names = NULL;
	if (drawer && info && Examine(drawer, info))
		while (ExNext(drawer, info)) {
			const char *name = (const char *)info->fib_FileName;
			const size_t stem = strlen(name) - strlen(ENDING);
			char (*more)[MENU_NAME + 1];

			if (strlen(name) <= strlen(ENDING) || stem > MENU_NAME || info->fib_DirEntryType > 0 || stricmp(name + stem, ENDING))
				continue;
			more = realloc(*names, (size_t)(n + 1) * sizeof **names);
			if (!more)
				break;
			*names = more;
			memcpy(more[n], name, stem);
			more[n++][stem] = 0;
		}
	if (info)
		FreeDosObject(DOS_FIB, info);
	if (drawer)
		UnLock(drawer);
	if (n)
		qsort(*names, (size_t)n, sizeof **names, by_name);
	return n;
}

const char *files_path(const char *name, char path[FILES_PATH])
{
	snprintf(path, FILES_PATH, DRAWER "/%s" ENDING, name);
	return path;
}

void files_make_drawer(void)
{
	const BPTR lock = CreateDir((STRPTR)DRAWER);    /* 0 = there is one, or saving will say what is wrong */

	if (lock)
		UnLock(lock);
}
