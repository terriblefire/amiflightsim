#include <ctype.h>
#include <string.h>

#include "core/speech.h"

extern const char *const spoken_names[][2];     /* made from data/ */

static const char *const digits[] = { "zero", "one", "two", "three", "four", "five", "six", "seven", "eight", "niner" };
static const char *const letters[] = {
	"alpha", "bravo", "charlie", "delta", "echo", "foxtrot", "golf", "hotel", "india", "juliet", "kilo", "lima", "mike",
	"november", "oscar", "papa", "quebec", "romeo", "sierra", "tango", "uniform", "victor", "whiskey", "x ray", "yankee", "zulu",
};
/* The words of the radio that are not read as they are written. */
static const char *const special[][2] = {
	{ "QNH", "Q N H" }, { "VFR", "V F R" }, { "IFR", "I F R" }, { "ILS", "I L S" }, { "GPS", "G P S" }, { "RNP", "R N P" },
	{ "VOR", "V O R" }, { "NDB", "N D B" }, { "DME", "D M E" }, { "ALFA", "alpha" }, { "READBACK", "read back" }, { "ST", "saint" },
	{ "CLOCK", "clock" }, { "O", "oh" }, { "A", "a" },
};

typedef struct {
	char *at;
	size_t left;
} out_t;

static void put(out_t *o, const char *s)
{
	const size_t n = strlen(s);

	if (n < o->left) {
		memcpy(o->at, s, n + 1);
		o->at += n;
		o->left -= n;
	}
}

/* A word, with a space before it if there is one already. */
static void say(out_t *o, const char *start, const char *word)
{
	if (o->at > start && o->at[-1] != ' ')
		put(o, " ");
	put(o, word);
}

static void say_letter(out_t *o, const char *start, char c)
{
	if (isdigit((unsigned char)c))
		say(o, start, digits[c - '0']);
	else if (isalpha((unsigned char)c))
		say(o, start, letters[toupper((unsigned char)c) - 'A']);
}

/* 1 to 12 as on a clock. */
static void say_hour(out_t *o, const char *start, int n)
{
	static const char *const hours[] = { "nine", "ten", "eleven", "twelve" };

	say(o, start, n >= 9 && n <= 12 ? hours[n - 9] : digits[n % 10]);
}

/* Heights: 12500 = one two thousand five hundred. */
static void say_height(out_t *o, const char *start, const char *s, size_t n)
{
	size_t i;

	if (n > 3) {
		for (i = 0; i < n - 3; i++)
			say_letter(o, start, s[i]);
		say(o, start, "thousand");
		s += n - 3;
		n = 3;
	}
	if (n == 3 && s[1] == '0' && s[2] == '0') {
		if (s[0] != '0') {
			say_letter(o, start, s[0]);
			say(o, start, "hundred");
		}
		return;
	}
	for (i = 0; i < n; i++)
		say_letter(o, start, s[i]);
}

static int is(const char *s, size_t n, const char *word) { return strlen(word) == n && !strncmp(s, word, n); }

/* A name of letters that cannot be read as a word: a beacon, "TRN". */
static int unreadable(const char *s, size_t n)
{
	size_t i;

	for (i = 0; i < n; i++)
		if (!isalpha((unsigned char)s[i]) || strchr("AEIOUY", s[i]))
			return 0;
	return n > 1;
}

static void say_word(out_t *o, const char *start, const char *s, size_t n)
{
	char low[2] = "";
	size_t i;

	for (i = 0; i < sizeof special / sizeof special[0]; i++)
		if (is(s, n, special[i][0])) {
			say(o, start, special[i][1]);
			return;
		}
	for (i = 0; spoken_names[i][0]; i++)
		if (is(s, n, spoken_names[i][0])) {
			say(o, start, spoken_names[i][1]);
			return;
		}
	if (n == 1 || unreadable(s, n)) {
		for (i = 0; i < n; i++)
			say_letter(o, start, s[i]);
		return;
	}
	say(o, start, "");
	for (i = 0; i < n; i++) {
		low[0] = (char)tolower((unsigned char)s[i]);
		put(o, low);
	}
}

void speech_words(const char *s, char *words, size_t size)
{
	out_t o = { words, size };
	const char *was = "";                   /* the word before */
	size_t was_long = 0;

	words[0] = 0;
	while (*s) {
		const char *next;
		size_t n = 0, number = 0, i;

		if (!isalnum((unsigned char)*s)) {
			/* only what makes a pause */
			if (*s == ',' || *s == '.' || *s == ':' || *s == '(' || *s == ')')
				if (o.at > words && isalpha((unsigned char)o.at[-1]))
					put(&o, *s == '.' ? "." : ",");
			s++;
			continue;
		}
		while (isalnum((unsigned char)s[n]) || (s[n] == '\'' && isalpha((unsigned char)s[n + 1])))
			n++;
		while (isdigit((unsigned char)s[number]))
			number++;
		for (next = s + n; *next == ' '; next++)
			;
		if (n <= 2 && !number && s[n] == '-' && isupper((unsigned char)s[n + 1]) && (n == 1 || !is(s, n, "GO"))) {
			/* a registration */
			for (i = 0; isalnum((unsigned char)s[i]) || (s[i] == '-' && isalnum((unsigned char)s[i + 1])); i++)
				say_letter(&o, words, s[i]);
			n = i;
		} else if (number == n && s[n] == '.' && isdigit((unsigned char)s[n + 1])) {
			for (i = 0; i < n; i++)
				say_letter(&o, words, s[i]);
			say(&o, words, "decimal");
			for (n++; isdigit((unsigned char)s[n]); n++)
				say_letter(&o, words, s[n]);
		} else if (number == n && !strncmp(next, "FEET", 4))
			say_height(&o, words, s, n);
		else if (number == n && n <= 2 && !strncmp(next, "O CLOCK", 7))
			say_hour(&o, words, n == 2 ? (s[0] - '0') * 10 + s[1] - '0' : s[0] - '0');
		else if (number && n == number + 1 && is(was, was_long, "RUNWAY") && strchr("LRC", s[number])) {
			for (i = 0; i < number; i++)
				say_letter(&o, words, s[i]);
			say(&o, words, s[number] == 'L' ? "left" : s[number] == 'R' ? "right" : "centre");
		} else if (number || strcspn(s, "0123456789") < n)
			for (i = 0; i < n; i++)         /* M25, 4P */
				say_letter(&o, words, s[i]);
		else
			say_word(&o, words, s, n);
		was = s;
		was_long = n;
		s += n;
	}
}

void speech_voice(const char *who, uint32_t session, speech_t *v)
{
	uint32_t h = 2166136261u ^ session * 2654435761u;

	for (; *who; who++)
		h = (h ^ (uint8_t)*who) * 16777619u;
	h ^= h >> 15;
	h = h * 2246822519u;
	h ^= h >> 13;
	v->pitch = 78 + (int)(h % 58);
	v->rate = 7300 + (int)((h >> 8) % 15) * 100;
	v->spread = 9 + (int)((h >> 16) % 8);
	v->stretch = 84 + (int)((h >> 24) % 14);
}
