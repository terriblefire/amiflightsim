/* The flat-shaded renderer: an 8-bit chunky frame, 3D window on top, panel below. */
#ifndef RENDER_RENDER_H
#define RENDER_RENDER_H

#include "core/scene.h"

#define SCREEN_W    320
#define SCREEN_H    256
#define VIEW_H      192                 /* the 3D window; the panel has the rest */
#define FOCAL_BITS  8                   /* focal length 256 pixels: 64 degrees across */
#define NEAR_Z      FIX8(1)

typedef struct { int32_t x, y, z; } cvec;       /* camera space, fix8: right, up, forward */
typedef struct { int16_t x, y; } spt;           /* screen, 28.4 pixels */

typedef struct {
	uint32_t objects;               /* in view */
	uint32_t vertices, faces;       /* transformed, drawn (decals and sky included; not those
	                                 * too small to cover a pixel) */
	uint32_t clipped, pixels;       /* faces that needed clipping, pixels filled */
} render_stats;

extern render_stats r_stats;
extern uint32_t r_time;                 /* milliseconds, for the lights that flash */

/* transform.c */
typedef struct { int16_t m[3][3]; } matrix_t;   /* Q14 rows: right, up, forward */
void camera_matrix(matrix_t *out, const camera_t *cam);
/* The head turned, as the aircraft lies: so many eighths of a turn to the right. */
enum { GLANCE_AHEAD, GLANCE_AHEAD_RIGHT, GLANCE_RIGHT, GLANCE_BACK_RIGHT, GLANCE_BACK, GLANCE_BACK_LEFT, GLANCE_LEFT, GLANCE_AHEAD_LEFT };
void glance_matrix(matrix_t *m, int to);
void turned_matrix(matrix_t *out, const matrix_t *view, const camera_t *at);    /* for the points of a mover */

/* clip.c: distances to the view planes, and clipping to them */
#define CLIP_PLANES 5
unsigned clip_outcode(const cvec *v);
int clip_face(cvec *a, cvec *b, int n, unsigned planes, const cvec **out);  /* scratch: n + CLIP_PLANES each */

/* sky.c */
void draw_sky(uint8_t *frame, const matrix_t *m);

/* lights.c: faces with one corner. at = the light's place in the world */
void draw_light(uint8_t *frame, const spt *p, int32_t z, const face_t *f, const vec3 *at, const vec3 *eye, const matrix_t *view);

/* render.c. render_open sizes its buffers from the scene and the movers, which must have
 * their meshes by then; 0 = out of memory. */
int render_open(const scene_t *scene, const mover_t *mover, uint32_t movers);
void render_close(void);
void render_prepare(const camera_t *cam, int to);   /* transform, cull and sort */
void render_draw(uint8_t *frame);               /* fill the 3D window */

#endif
