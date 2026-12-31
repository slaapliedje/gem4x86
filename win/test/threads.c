/* Threads that calculate, are interrupted, and hand over all the time: is everybody's work right afterwards?
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
static volatile LONG rounds[6], wrong;
static volatile int stop;
static DWORD __attribute__((noinline, noclone, noipa)) sum(DWORD x, int n)        /* everything in registers */
{
	DWORD a = x, b = x * 3, c = x ^ 0x5A5A5A5A, d = ~x;
	while (n--) { a += b; b = b << 5 | b >> 27; c ^= a; d += c; a ^= d; }
	return a ^ b ^ c ^ d;
}
static DWORD WINAPI work(void *p)
{
	int i = (int)p;
	DWORD right = sum((DWORD)i + 77, 20000), r = (DWORD)i;
	while (!stop) {
		int k = i & 1 ? (int)((r = r * 1103515245 + 12345) >> 16) % 3000 : 50;     /* up to many ticks, on any PC */
		while (k--) if (sum((DWORD)i + 77, 20000) != right) InterlockedIncrement(&wrong);
		rounds[i]++;
		if (i & 1) Sleep(0);            /* half of them hand over, at any moment; the others are interrupted */
	}
	return 0;
}
static int test(void)
{
	HANDLE h[6];
	DWORD id;
	int i, k = 0;
	for (i = 0; i < 6; i++) h[i] = CreateThread(NULL, 0, work, (void *)i, 0, &id);
	DWORD t = GetTickCount();
	while (GetTickCount() - t < 15000) Sleep(1);
	stop = 1;
	for (i = 0; i < 6; i++) k += WaitForSingleObject(h[i], 5000) == WAIT_OBJECT_0;
	printf("%s threads: %ld wrong, %d of 6 ended, %lu %lu rounds\n", !wrong && k == 6 && rounds[0] && rounds[1] ? "PASS" : "FAIL", wrong, k, rounds[0], rounds[1]);
	printf("THREADS: %s\n", "over");
	return 0;
}
int __cdecl __getmainargs(int *, char ***, char ***, int, int *);
void mainCRTStartup(void);
void mainCRTStartup(void)
{
	int argc, z = 0;
	char **argv, **env;
	__getmainargs(&argc, &argv, &env, 0, &z);
	exit(test());
}
