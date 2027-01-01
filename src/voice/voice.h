/* Between AmiFS and AmiFS-voice, the program that speaks. AmiFS starts it with the address of a port, in hexadecimal. The first
 * message there is a VOICE_HELLO, which AmiFS frees; its mn_ReplyPort is where the voice listens, or NULL: it cannot speak. */
#ifndef VOICE_VOICE_H
#define VOICE_VOICE_H

#include <exec/ports.h>

#include "core/speech.h"

enum {
	VOICE_HELLO,
	VOICE_MAKE,                     /* the text into sound; it comes back when that is ready, */
	VOICE_PLAY,                     /* and this plays it */
	VOICE_STOP,
	VOICE_QUIT
};

typedef struct {
	struct Message m;
	int what;
	int32_t ms;                     /* how long the sound is; 0 = none could be made */
	speech_t how;
	char text[SPEECH_TEXT];
} voice_msg;

#endif
