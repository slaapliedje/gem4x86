/* For tests/ipx/router.py */
#include <stdio.h>
#include <stdlib.h>
#include "../../apps/games/router.h"
int main(int c, char **v) { unsigned char l[4] = { 127, 0, 0, 1 }, o[4] = { 0 }; int r = router_open(l, l, (unsigned short)atoi(v[1]), o); router_close(); printf("%d %d.%d.%d.%d\n", r, o[0], o[1], o[2], o[3]); return 0; }
