#!/bin/bash
# the MCP79 Ethernet driver against a stand-in (tests/nforce/mock.c)
cd "$(dirname "$0")/.." && mkdir -p build/test-nforce/tos && cd build/test-nforce || exit 1
cat > tos/bios.h <<'E'
typedef unsigned char UBYTE; typedef unsigned short UWORD; typedef unsigned int ULONG; typedef int LONG;
struct sv_mock { ULONG hz_200; }; extern struct sv_mock svm;
#define sv svm
E
echo '#include <string.h>' > tos/kstring.h; echo '#define kprintf(...) printf("     " __VA_ARGS__)' > tos/kprintf.h
sed -e '/tos\/types.h/d' -e '/include "..\/io.h"/d' -e 's/"..\/pci.h"/"pci.h"/' -e 's/static inline ULONG nr.*/ULONG nr(volatile UBYTE *b, ULONG r);/' -e 's/static inline void nw.*/void nw(volatile UBYTE *b, ULONG r, ULONG v);/' -e 's/static inline void net_us.*/void net_us(int us);/' ../../arch/pc/net/net.h > net.h
sed '/^#include/d' ../../arch/pc/pci.h > pci.h
sed 's/"net.h"/<net.h>/' ../../arch/pc/net/nforce.c > nforce.c
sed 's/..\/..\/arch\/pc\/net\/nforce.c/nforce.c/' ../../tests/nforce/mock.c > mock.c
gcc -m32 -g -fsanitize=undefined -w -I. -o mock mock.c && timeout 60 ./mock
