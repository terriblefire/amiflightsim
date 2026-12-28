/* Just enough PNG: 8-bit indexed. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

#include "host/png.h"

static void put32(uint8_t *p, uint32_t v)
{
	p[0] = (uint8_t)(v >> 24);
	p[1] = (uint8_t)(v >> 16);
	p[2] = (uint8_t)(v >> 8);
	p[3] = (uint8_t)v;
}

static void chunk(FILE *f, const char *type, const uint8_t *data, uint32_t len)
{
	uint8_t b[8];
	uLong crc = crc32(crc32(0, NULL, 0), (const Bytef *)type, 4);

	if (len)
		crc = crc32(crc, data, len);
	put32(b, len);
	memcpy(b + 4, type, 4);
	fwrite(b, 8, 1, f);
	if (len)
		fwrite(data, len, 1, f);
	put32(b, (uint32_t)crc);
	fwrite(b, 4, 1, f);
}

int png_write(const char *path, const uint8_t *pixels, int w, int h, uint8_t rgb[256][3])
{
	size_t raw_len = (size_t)(w + 1) * (size_t)h;
	uLongf len = compressBound(raw_len);
	uint8_t *raw = malloc(raw_len), *packed = malloc(len), head[13] = { 0 };
	FILE *f = fopen(path, "wb");
	int y, ok = raw && packed && f;

	if (ok) {
		for (y = 0; y < h; y++) {
			raw[y * (w + 1)] = 0;
			memcpy(raw + y * (w + 1) + 1, pixels + y * w, (size_t)w);
		}
		ok = compress(packed, &len, raw, raw_len) == Z_OK;
	}
	if (ok) {
		put32(head, (uint32_t)w);
		put32(head + 4, (uint32_t)h);
		head[8] = 8;
		head[9] = 3;
		fwrite("\x89PNG\r\n\x1a\n", 8, 1, f);
		chunk(f, "IHDR", head, sizeof head);
		chunk(f, "PLTE", rgb[0], 768);
		chunk(f, "IDAT", packed, (uint32_t)len);
		chunk(f, "IEND", NULL, 0);
	}
	if (f && fclose(f))
		ok = 0;
	free(raw);
	free(packed);
	return ok;
}
