/* dos/le.h: the x86's little-endian words and longs in the program's memory, on any host. On a little-endian one
 * (the PC, the Pi) this is one unaligned load or store, as before; on a big-endian one (dos4v4's 68080) the bytes are
 * turned round on the way. Returns what was stored, so that a store can stand where a value is wanted. */
#ifndef DOS_LE_H
#define DOS_LE_H
#include <string.h>

#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
#define LE_SWAP16(v) __builtin_bswap16(v)
#define LE_SWAP32(v) __builtin_bswap32(v)
#else
#define LE_SWAP16(v) (v)
#define LE_SWAP32(v) (v)
#endif

static inline unsigned short rd16(const void *p) { unsigned short v; memcpy(&v, p, 2); return LE_SWAP16(v); }
static inline unsigned int rd32(const void *p) { unsigned int v; memcpy(&v, p, 4); return LE_SWAP32(v); }
static inline unsigned short wr16(void *p, unsigned int v)
{
	unsigned short w = LE_SWAP16((unsigned short)v);
	memcpy(p, &w, 2);
	return (unsigned short)v;
}
static inline unsigned int wr32(void *p, unsigned int v)
{
	unsigned int w = LE_SWAP32(v);
	memcpy(p, &w, 4);
	return v;
}
#endif
