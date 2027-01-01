/* What is said on the radio as it is spoken, and by which voice. */
#ifndef CORE_SPEECH_H
#define CORE_SPEECH_H

#include <stddef.h>
#include <stdint.h>

#define SPEECH_RADIO 240                /* of ATC_TEXT */
#define SPEECH_TEXT  1600               /* the same in words: "118.155" has 7 letters, spoken it has 45 */

typedef struct {
	int pitch, spread;              /* Hz: of the voice, and how much it goes up and down */
	int stretch;                    /* percent: how slowly it speaks */
	int rate;                       /* samples a second: 8000 is what it was recorded with. Fewer = a bigger person */
} speech_t;

/* "G-IG, RUNWAY 12, QNH 1013" as "Golf India Golf, runway one two, Q N H one zero one three" */
void speech_words(const char *radio, char *words, size_t size);
/* Whoever it is always has the same voice in one session. */
void speech_voice(const char *who, uint32_t session, speech_t *v);

#endif
