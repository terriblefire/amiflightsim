#include "render/render.h"

#define ROT(a, b, c, d)  ((int16_t)(((int32_t)(a) * (b) + (int32_t)(c) * (d) + 8192) >> 14))

void camera_matrix(matrix_t *out, const camera_t *cam)
{
	int16_t sh = fx_sin(cam->heading), ch = fx_cos(cam->heading);
	int16_t sp = fx_sin(cam->pitch), cp = fx_cos(cam->pitch);
	int16_t sr = fx_sin(cam->roll), cr = fx_cos(cam->roll);
	int16_t right[3], up[3];
	int i;

	right[0] = ch;
	right[1] = (int16_t)-sh;
	right[2] = 0;
	up[0] = ROT(-sh, sp, 0, 0);
	up[1] = ROT(-ch, sp, 0, 0);
	up[2] = cp;
	out->m[2][0] = ROT(sh, cp, 0, 0);
	out->m[2][1] = ROT(ch, cp, 0, 0);
	out->m[2][2] = sp;
	for (i = 0; i < 3; i++) {
		out->m[0][i] = ROT(right[i], cr, -up[i], sr);
		out->m[1][i] = ROT(up[i], cr, right[i], sr);
	}
}

void glance_matrix(matrix_t *m, int to)
{
	const int16_t s = fx_sin((angle_t)(to << 13)), c = fx_cos((angle_t)(to << 13));
	int i;

	for (i = 0; i < 3; i++) {
		const int16_t right = m->m[0][i], ahead = m->m[2][i];

		m->m[0][i] = ROT(right, c, -ahead, s);
		m->m[2][i] = ROT(ahead, c, right, s);
	}
}

void turned_matrix(matrix_t *out, const matrix_t *view, const camera_t *at)
{
	matrix_t own;
	int i, j;

	camera_matrix(&own, at);        /* its right, up and forward in the world */
	for (i = 0; i < 3; i++)
		for (j = 0; j < 3; j++) {
			const int16_t *v = view->m[i], *o = own.m[j == 0 ? 0 : 3 - j];  /* a mesh has ahead before up */

			out->m[i][j] = (int16_t)((v[0] * o[0] + v[1] * o[1] + v[2] * o[2] + 8192) >> 14);
		}
}
