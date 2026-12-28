/* for lwIP, which asks for the C library's */
#ifndef LWIP_STRING_H
#define LWIP_STRING_H
#include <tos/kstring.h>
static inline int strncmp(const char *a, const char *b, size_t n)
{
	for (; n && *a && *a == *b; n--, a++, b++)
		;
	return n ? (unsigned char)*a - (unsigned char)*b : 0;
}
#endif
