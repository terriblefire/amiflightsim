/* voice-host LINES FILE: what AmiFS-voice TEST writes. With WAV as a third word, the file can be listened to. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "voice/say.h"

static signed char *get(long samples) { return malloc((size_t)samples); }

static void word(FILE *f, unsigned v, int bytes)
{
	for (; bytes--; v >>= 8)
		fputc((int)(v & 255), f);
}

int main(int argc, char **argv)
{
	FILE *in = argc > 2 ? fopen(argv[1], "r") : NULL, *out = in ? fopen(argv[2], "wb") : NULL;
	const int wav = argc > 3;
	char line[SPEECH_RADIO], words[SPEECH_TEXT];
	long all = 0, i;

	if (!out || !say_open())
		return 1;
	if (wav)
		for (i = 0; i < 44; i++)
			fputc(0, out);
	while (fgets(line, sizeof line, in)) {
		signed char *sound;
		speech_t how;
		long n;

		line[strcspn(line, "\n")] = 0;
		speech_words(line, words, sizeof words);
		speech_voice(line, 1, &how);
		if (wav)
			how.rate = 8000;        /* there is one for all of the file */
		n = say_make(words, &how, get, &sound);
		if (n <= 0)
			return 1;
		for (i = 0; i < n; i++)
			fputc(wav ? sound[i] + 128 : sound[i], out);
		all += n;
		free(sound);
		printf("%5ld ms  %s\n", n * 1000 / how.rate, words);
	}
	if (wav) {
		rewind(out);
		fwrite("RIFF", 1, 4, out); word(out, (unsigned)all + 36, 4); fwrite("WAVEfmt ", 1, 8, out); word(out, 16, 4);
		word(out, 1, 2); word(out, 1, 2); word(out, 8000, 4); word(out, 8000, 4); word(out, 1, 2); word(out, 8, 2);
		fwrite("data", 1, 4, out); word(out, (unsigned)all, 4);
	}
	return fclose(out) != 0;
}
