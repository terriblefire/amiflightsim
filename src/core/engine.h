/* What one hears in the cabin: the engine and its propeller, the air, the wheels and the stall warner. Made, not recorded. */
#ifndef CORE_ENGINE_H
#define CORE_ENGINE_H

#include "core/flight.h"

#define ENGINE_RATE 11025               /* samples a second */

/* What it should sound like now. The flight sets it, whoever makes the sound reads it. */
typedef struct {
	volatile int32_t rpm;
	volatile int32_t load;          /* of the engine, 0..256 */
	volatile int32_t air, wheels;   /* how loud, 0..256 */
	volatile int32_t warner;        /* the stall warner sounds */
} engine_t;

typedef struct {
	uint32_t turn;                  /* where the crank is in its two turns: all 32 bits */
	uint32_t horn;
	uint32_t noise;
	int32_t rpm, load, air, wheels, warner;         /* as it sounds now, 16 times: it follows engine_t */
	int32_t low, rumble, slow;      /* of filters */
} engine_sound_t;

void engine_hear(engine_t *e, const flight_t *f);
void engine_make(engine_sound_t *s, const engine_t *e, int8_t *out, int samples);

#endif
