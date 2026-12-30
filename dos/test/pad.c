/* PAD.EXE SECONDS: which keys a program gets, by the BIOS, in PAD.TXT: each code once. 16-bit, Open Watcom: wcl -bt=dos -ms -0 pad.c */
#include <stdio.h>
#include <stdlib.h>
#include <dos.h>
#include <bios.h>
#include <time.h>
int main(int c, char **v)
{
	static unsigned char seen[128];
	time_t end = time(NULL) + (c > 1 ? atoi(v[1]) : 10);
	FILE *f; int i;
	while (time(NULL) < end) if (_bios_keybrd(1)) seen[_bios_keybrd(0) >> 8 & 127] = 1;
	f = fopen("PAD.TXT", "a");
	for (i = 0; i < 128; i++) if (seen[i]) fprintf(f, " %02x", i);
	fprintf(f, "\n"); fclose(f);
	printf("pad done\n");
	return 0;
}
