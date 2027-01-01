/* Speech from Flite, and what a radio does to it. */
#include <setjmp.h>

#include "flite.h"
#include "voice/say.h"

cst_voice *register_cmu_us_kal(const char *voxdir);

static cst_voice *kal;

/* What Flite would want from its flite.c and cst_cg.c, which bring in other kinds of voices. */
void val_delete_cg_db(void *v);
void val_delete_cg_db(void *v) { (void)v; }
void flite_feat_set_int(cst_features *f, const char *name, int v) { feat_set_int(f, name, v); }
void flite_feat_set_float(cst_features *f, const char *name, float v) { feat_set_float(f, name, v); }
void flite_feat_set_string(cst_features *f, const char *name, const char *v) { feat_set_string(f, name, v); }
void flite_feat_set(cst_features *f, const char *name, const cst_val *v) { feat_set(f, name, v); }
int flite_munmap_clunit_voxdata(cst_voice *v) { (void)v; return 0; }

/* A narrow band, everybody equally loud, a little hiss, and the click of the key at both ends. */
static long radio(const short *in, long n, int rate, signed char *out)
{
	const long before = rate / 12, after = rate / 8, all = before + n + after;
	long i, low = 0, peak = 1, gain;
	unsigned noise = 0x1234567;

	for (i = 0; i < n; i++) {
		low += (in[i] - low) >> 2;
		if (labs(in[i] - low) > peak)
			peak = labs(in[i] - low);
	}
	gain = 200 * 4096L / peak;      /* the loudest are cut off at 127 */
	for (i = low = 0; i < all; i++) {
		long x = 0;

		if (i >= before && i < before + n) {
			low += (in[i - before] - low) >> 2;
			x = (in[i - before] - low) * gain / 4096;
		}
		noise = noise * 1664525u + 1013904223u;
		x += (long)(noise >> 29) - 4;
		if (i < 24 || (i >= all - 48 && i < all - 24))
			x += i & 8 ? 40 : -40;
		if (i >= all - 24)
			x = 0;
		out[i] = (signed char)(x > 127 ? 127 : x < -127 ? -127 : x);
	}
	return all;
}

int say_open(void)
{
	cst_regex_init();
	kal = register_cmu_us_kal(NULL);
	return kal != NULL;
}

long say_make(const char *text, const speech_t *how, signed char *(*get)(long samples), signed char **sound)
{
	jmp_buf failed;
	cst_utterance *volatile u = NULL;
	volatile long n = 0;

	*sound = NULL;
	cst_errjmp = &failed;
	if (!setjmp(failed)) {
		cst_wave *w;

		feat_set_float(kal->features, "int_f0_target_mean", (float)how->pitch);
		feat_set_float(kal->features, "int_f0_target_stddev", (float)how->spread);
		feat_set_float(kal->features, "duration_stretch", (float)how->stretch / 100);
		u = new_utterance();
		utt_set_input_text(u, text);
		utt_init(u, kal);
		if (utt_synth(u) && (w = utt_wave(u)) && w->num_samples > 0
		    && (*sound = get(w->num_samples + how->rate / 12 + how->rate / 8)))
			n = radio(w->samples, w->num_samples, how->rate, *sound);
		delete_utterance(u);
	}
	cst_errjmp = NULL;
	return n;
}
