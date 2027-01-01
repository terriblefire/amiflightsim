/* unpack RES INDEX: the residuals of cmu_us_kal as plain u-law, so that nothing has to be decoded while it speaks */
#include <stdio.h>
#include <stdlib.h>
#include "cst_diphone.h"
#include "cst_wave.h"
extern const cst_diphone_db cmu_us_kal_db;
int main(int argc, char **argv)
{
	(void)argc;
	const cst_sts_list *l = cmu_us_kal_db.sts;
	FILE *res = fopen(argv[1], "w"), *at = fopen(argv[2], "w");
	const int frames = l->num_sts;
	unsigned long where = 0; int i, k, voiced = 0, zeros = 0;
	fprintf(res, "/* made by unpack.c from cmu_us_kal_res.c: decoded */\nconst unsigned char cmu_us_kal_res[] = {\n");
	fprintf(at, "/* made by unpack.c */\nconst unsigned int cmu_us_kal_resi[] = {\n");
	for (i = 0; i < frames; i++) {
		const unsigned char *r = l->residuals + l->resoffs[i];
		const int size = l->ressizes[i];
		fprintf(at, "%lu,\n", where);
		if (r[0] == 0) {
			for (k = 0; k < 5; k++) fprintf(res, "%d,", r[k]);
			where += 5;
		} else {
			int n;
			unsigned char *u = cst_g721_decode(&n, (size + CST_G721_LEADIN + 1) / 2, r);
			for (k = 0; k < size; k++) {
				int v = u[CST_G721_LEADIN + k];
				if (k == 0 && v == 0) { v = 1; zeros++; }       /* 0 means unvoiced */
				fprintf(res, "%d,", v);
			}
			cst_free(u); where += size; voiced++;
		}
		fprintf(res, "\n");
	}
	fprintf(res, "0 };\n"); fprintf(at, "%lu };\n", where);
	fprintf(stderr, "%d frames, %d voiced, %d first bytes changed, %lu bytes; codec %s, order %d\n", frames, voiced, zeros, where, l->codec, l->num_channels);
	return 0;
}
