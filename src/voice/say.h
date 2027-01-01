/* flite.c: speech in 8 bits that sounds like a radio. For one task. */
#ifndef VOICE_SAY_H
#define VOICE_SAY_H

#include "core/speech.h"

int say_open(void);
/* The sound is in what get() gives, which may refuse. Returns how many samples; 0 = it did not work. */
long say_make(const char *text, const speech_t *how, signed char *(*get)(long samples), signed char **sound);

#endif
