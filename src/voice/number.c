/* "-12.345e-2": up to 18 figures. With no more than 15 of them, and 22 places, there is one rounding, so it is exact. */
double atof(const char *s)
{
	double x, ten = 1;
	long high = 0, low = 0;
	int minus = 0, places = 0, dot = 0, n = 0, e = 0, down = 0;

	while (*s == ' ' || *s == '\t' || *s == '\n')
		s++;
	if (*s == '-' || *s == '+')
		minus = *s++ == '-';
	for (; (*s >= '0' && *s <= '9') || (*s == '.' && !dot); s++) {
		if (*s == '.') {
			dot = 1;
			continue;
		}
		if (n == 18) {
			places -= !dot;
			continue;
		}
		if (n < 9)
			high = high * 10 + *s - '0';
		else
			low = low * 10 + *s - '0';
		n += n || *s != '0';
		places += dot;
	}
	if (*s == 'e' || *s == 'E') {
		s++;
		if (*s == '-' || *s == '+')
			down = *s++ == '-';
		for (; *s >= '0' && *s <= '9'; s++)
			e = e * 10 + *s - '0';
		places -= down ? -e : e;
	}
	x = high;
	if (n > 9) {
		for (; n > 9; n--)
			ten *= 10;
		x = x * ten + low;
		ten = 1;
	}
	for (e = places < 0 ? -places : places; e > 0; e--)
		ten *= 10;
	x = places < 0 ? x * ten : x / ten;
	return minus ? -x : x;
}
