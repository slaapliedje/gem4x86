/* The three functions Musashi's FPU takes from libm, on the x87. */
#if defined(__i386__) || defined(__x86_64__)
double sin(double x);
double cos(double x);
double log10(double x);

double sin(double x)
{
	long double r = x;
	__asm__("fsin" : "+t"(r));
	return (double)r;
}

double cos(double x)
{
	long double r = x;
	__asm__("fcos" : "+t"(r));
	return (double)r;
}

double log10(double x)
{
	long double r, v = x;
	__asm__("fldlg2; fxch; fyl2x" : "=t"(r) : "0"(v));
	return (double)r;
}
#endif
/* Elsewhere (gem4pi's ARM) they are OpenLibm's. */
