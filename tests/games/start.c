/* apps/games/start.c: finds the program of a made-up game. start DIR/ */
#include <stdio.h>
#include "../../apps/games/start.h"
int main(int c, char **v) { struct start s; int r = start_find(v[c - 1], &s); if (c > 2) r = start_net(&s, v[1][0] == 'h'); printf("%d|%s|%s|%s|%s\n", r, s.prog, s.args, s.disc, s.speed); if (c > 2) printf("%s\n", s.conf); return 0; }
