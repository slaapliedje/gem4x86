/* The first thing in a native module: the panel's loader (host.c) calls it with the panel's block and its AES
 * array. A module runs in the panel's process and on its stack; there is no start-up code of a program's. */
#include "gem.h"
#include "cpx.h"

__attribute__((section(".text.start"))) CPXINFO *_start(XCPB *pb, const short *global)
{
	memcpy(aes_global, global, 15 * sizeof(short));
	return cpx_init(pb);
}
