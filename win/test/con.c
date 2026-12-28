/* CONTEST.EXE: a Win32 console program: files, folders, time, memory, exceptions, by way of kernel32 and Microsoft's C
 * library, if MSVCRT.DLL is beside it. Built with mingw (tests/win.sh). */
#include <windows.h>
#include <mmsystem.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <setjmp.h>

static int fails;
static void ok(int good, const char *what, unsigned long v)
{
	printf("%s %s (%lu)\n", good ? "PASS" : "FAIL", what, v);
	fails += !good;
}

static jmp_buf jb;
static EXCEPTION_DISPOSITION __cdecl handler(EXCEPTION_RECORD *r, void *f, CONTEXT *c, void *d)
{
	(void)f, (void)c, (void)d;
	if (r->ExceptionFlags & 2)
		return ExceptionContinueSearch;
	longjmp(jb, (int)r->ExceptionCode);
}

static CRITICAL_SECTION lock;
static HANDLE ev;
static volatile LONG spins[3], stop, total;
static volatile double sums[3];
static DWORD WINAPI spin(void *p)
{
	int k = (int)p;
	double third = k / 3.0;
	while (!stop || spins[k] < 1000) {
		volatile double s = third + third + third;
		sums[k] = s;
		if (!(++spins[k] % 1000)) {
			EnterCriticalSection(&lock);
			LONG t = total;
			for (volatile int i = 0; i < 50; i++) ;
			total = t + 1;
			LeaveCriticalSection(&lock);
		}
	}
	return 100 + k;
}
static DWORD WINAPI waiter(void *p) { (void)p; return WaitForSingleObject(ev, INFINITE); }

#undef main
static int start(int argc, char **argv);
int __cdecl __getmainargs(int *, char ***, char ***, int, int *);
void mainCRTStartup(void);
void mainCRTStartup(void)
{
	int argc, z = 0;
	char **argv, **env;
	__getmainargs(&argc, &argv, &env, 0, &z);
	exit(start(argc, argv));
}

static int start(int argc, char **argv)
{
	char s[300];
	DWORD n;
	WIN32_FIND_DATAA fd;
	SYSTEMTIME st;
	FILETIME ft;

	static volatile int mine = 1;
	static char image[70000];
	static BYTE code[32];                                   /* where the parent leaves the address of its LoadLibraryA */
	if (argc == 3 && !strcmp(argv[1], "child") && !strcmp(argv[2], "2"))
		return mine == 9 && *(DWORD *)(code + 1) == (DWORD)LoadLibraryA ? 79 : 80;
	if (argc == 3 && !strcmp(argv[1], "child")) {           /* at the same address as its parent, and long arguments */
		char v[20];
		if (GetEnvironmentVariableA("CONVAR", v, sizeof v) != 5 || strcmp(v, "hello")) return 76;
		mine = 5;
		Sleep(300);
		return mine == 5 && (DWORD)GetModuleHandleA(NULL) == 0x400000 && strlen(argv[2]) == 200 ? 77 : 78;
	}
	ok((DWORD)GetModuleHandleA(NULL) == 0x400000, "the program is where it wants to be", (DWORD)GetModuleHandleA(NULL));
	ok(argc == 3 && !strcmp(argv[1], "one") && !strcmp(argv[2], "two"), "arguments", argc);
	n = GetVersion();
	ok((n & 0xFF) == 4 && n >> 31, "version", n & 0xFF);
	HANDLE h = CreateFileA("con1.tmp", GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
	ok(h != INVALID_HANDLE_VALUE, "CreateFile", GetLastError());
	WriteFile(h, "0123456789", 10, &n, NULL);
	ok(n == 10 && SetFilePointer(h, -3, NULL, FILE_END) == 7, "SetFilePointer", n);
	CloseHandle(h);
	FILE *f = fopen("con1.tmp", "rb");
	n = f ? fread(s, 1, 100, f) : 0;
	ok(n == 10 && !memcmp(s, "0123456789", 10), "fopen, fread", n);
	if (f) fclose(f);
	ok(CreateDirectoryA("CONDIR", NULL) && !CreateDirectoryA("CONDIR", NULL) && GetLastError() == ERROR_ALREADY_EXISTS, "CreateDirectory", GetLastError());
	ok(CopyFileA("con1.tmp", "condir\\..\\CONDIR/B.TMP", FALSE), "CopyFile", GetLastError());
	h = FindFirstFileA("CONDIR\\*.*", &fd);
	for (n = 0; h != INVALID_HANDLE_VALUE; ) {
		n += fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY ? 100 : fd.nFileSizeLow;
		if (!FindNextFileA(h, &fd)) break;
	}
	ok(n == 210 && GetLastError() == ERROR_NO_MORE_FILES, "FindFirstFile", n);
	FindClose(h);
	CreateDirectoryA("CONDIR\\Long Name", NULL);
	f = fopen("CONDIR\\Unreal Tournament.ini", "w");
	if (f) { fputs("[Engine]", f); fclose(f); }
	h = FindFirstFileA("condir\\unreal*.INI", &fd);
	ok(h != INVALID_HANDLE_VALUE && !strcmp(fd.cFileName, "Unreal Tournament.ini") && fd.nFileSizeLow == 8 && !FindNextFileA(h, &fd), "a long name", fd.nFileSizeLow);
	FindClose(h);
	SetCurrentDirectoryA("CONDIR\\LONG NAME");
	GetCurrentDirectoryA(sizeof s, s);
	ok(!strcmp(s, "C:\\CONDIR\\Long Name"), s, strlen(s));
	SetCurrentDirectoryA("..\\..");
	ok(DeleteFileA("CONDIR\\Unreal Tournament.ini") && RemoveDirectoryA("CONDIR\\Long Name"), "deleted", GetLastError());
	ok(DeleteFileA("CONDIR\\B.TMP") && RemoveDirectoryA("CONDIR") && DeleteFileA("con1.tmp"), "cleared up", GetLastError());
	ok(CreateFileA("NOT.THR", GENERIC_READ, 0, NULL, OPEN_EXISTING, 0, NULL) == INVALID_HANDLE_VALUE && GetLastError() == 2, "a file that is not there", GetLastError());
	st = (SYSTEMTIME){ 2000, 2, 0, 29, 13, 14, 15, 160 };
	SystemTimeToFileTime(&st, &ft);
	ok(ft.dwHighDateTime == 0x1BF82B6 && FileTimeToSystemTime(&ft, &st) && st.wDay == 29 && st.wMonth == 2 && st.wDayOfWeek == 2, "file times", ft.dwHighDateTime);
	char *p = VirtualAlloc(NULL, 1 << 20, MEM_RESERVE, PAGE_READWRITE);
	ok(p && VirtualAlloc(p + 65536, 4096, MEM_COMMIT, PAGE_READWRITE) == p + 65536, "VirtualAlloc", (DWORD)p & 0xFFFF);
	{
		static char *v[600];
		DWORD good = 0;
		for (int r = 0; r < 3; r++) {           /* many, given back, and taken again: 600 of 64 KB to 192 KB would not fit three times */
			for (int i = 0; i < 100; i++) if ((v[i] = VirtualAlloc(NULL, 65536 * (1 + i % 3), MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE)) != NULL && !v[i][65535]) good++, memset(v[i], i + 1, 65536);
			for (int i = 0; i < 100; i++) if (v[i] && v[i][0] == (char)(i + 1) && v[i][65535] == (char)(i + 1) && VirtualFree(v[i], 0, MEM_RELEASE)) good++;
		}
		ok(good == 600, "blocks taken and given back", good);
	}
	p = realloc(strcpy(malloc(10), "heap"), 100000);
	ok(p && !strcmp(p, "heap"), "realloc", 0);
	sprintf(s, "%.6f %s", 3.0 / 8, strupr(strcpy(p, "floating")));
	ok(!strcmp(s, "0.375000 FLOATING"), "sprintf", strlen(s));

	struct { void *next; void *fn; } reg = { (void *)__readfsdword(0), (void *)handler };
	n = (DWORD)setjmp(jb);
	if (!n) {
		__writefsdword(0, (DWORD)&reg);
		RaiseException(0x12345, 0, 0, NULL);
	}
	__writefsdword(0, (DWORD)reg.next);
	ok(n == 0x12345, "an exception is caught", n);
	STARTUPINFOA si = { sizeof si };
	PROCESS_INFORMATION pi;
	strcpy(s, "contest.exe child ");
	SetEnvironmentVariableA("CONVAR", "hello");
	memset(s + 18, 'x', 200);
	s[218] = 0;
	n = 0;
	if (CreateProcessA(NULL, s, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) {
		for (int i = 0; WaitForSingleObject(pi.hProcess, 20) == WAIT_TIMEOUT && i < 500; i++)
			mine += 2;
		GetExitCodeProcess(pi.hProcess, &n);
		CloseHandle(pi.hProcess);
		CloseHandle(pi.hThread);
	}
	ok(n == 77 && mine > 5 && (mine & 1), "two programs at one address", n);
	n = 0;
	strcpy(s, "contest.exe child 2");
	if (CreateProcessA(NULL, s, NULL, NULL, FALSE, CREATE_SUSPENDED, NULL, NULL, &si, &pi)) {
		CONTEXT c = { 0 };
		int five = 0;
		SIZE_T k = 0;
		c.ContextFlags = CONTEXT_FULL;
		BOOL good = GetThreadContext(pi.hThread, &c) && c.Eax == (DWORD)mainCRTStartup;
		good = good && ReadProcessMemory(pi.hProcess, (void *)&mine, &five, 4, &k) && k == 4 && five == 1;     /* as in the file */
		good = good && WriteProcessMemory(pi.hProcess, (void *)&mine, &five, 4, &k) && WaitForSingleObject(pi.hProcess, 50) == WAIT_TIMEOUT;
		/* a little program on its stack, run first: nine becomes 9 there, then back to the start */
		DWORD ll = (DWORD)LoadLibraryA;
		good = good && WriteProcessMemory(pi.hProcess, code + 1, &ll, 4, &k);
		BYTE code[] = { 0x9C, 0x60, 0xC7, 0x05, 0, 0, 0, 0, 9, 0, 0, 0, 0x61, 0x9D, 0x68, 0, 0, 0, 0, 0xC3 };
		*(DWORD *)(code + 4) = (DWORD)&mine, *(DWORD *)(code + 15) = c.Eip;
		c.Eip = c.Esp - 100;
		c.Esp -= 1000;
		good = good && WriteProcessMemory(pi.hProcess, (void *)c.Eip, code, sizeof code, &k);
		good = good && SetThreadContext(pi.hThread, &c) && ResumeThread(pi.hThread) == 1;
		WaitForSingleObject(pi.hProcess, 10000);
		GetExitCodeProcess(pi.hProcess, &n);
		n += good ? 0 : 1000;
	}
	ok(n == 79, "a paused program, written into", n);
	{
		static HANDLE many[200];
		n = 0;
		for (int i = 0; i < 200; i++) if ((many[i] = CreateFileA("MSVCRT.DLL", GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL)) != INVALID_HANDLE_VALUE) n++;
		for (int i = 0; i < 200; i++) if (many[i] != INVALID_HANDLE_VALUE) CloseHandle(many[i]);
		ok(n == 200, "200 files open at once", n);
	}
	h = CreateFileA("MSVCRT.DLL", GENERIC_READ, 0, NULL, OPEN_EXISTING, 0, NULL);
	n = 0;
	ReadFile(h, image, sizeof image, &n, NULL);
	CloseHandle(h);
	char *q = malloc(sizeof image);
	h = CreateFileA("MSVCRT.DLL", GENERIC_READ, 0, NULL, OPEN_EXISTING, 0, NULL);
	ReadFile(h, q, sizeof image, &n, NULL);
	CloseHandle(h);
	ok(n == sizeof image && image[0] == 'M' && !memcmp(q, image, sizeof image), "read into the program's own memory", n);
	for (int i = 0; i < 3; i++) {                           /* what the processor objects to */
		static const DWORD want[3] = { 0xC0000005, 0xC0000094, 0xC0000005 };
		struct { void *next; void *fn; } reg2 = { (void *)__readfsdword(0), (void *)handler };
		n = (DWORD)setjmp(jb);
		if (!n) {
			__writefsdword(0, (DWORD)&reg2);
			if (i == 0) *(volatile int *)8 = 1;
			if (i == 1) { volatile int z = 0; z = 1000 / z; }
			if (i == 2) __asm__ volatile(".byte 0xCD, 1");
		}
		__writefsdword(0, (DWORD)reg2.next);
		ok(n == want[i], "a fault is caught", n);
	}
	/* threads: two that only compute, handed on by an event, under one lock, and the media timer */
	InitializeCriticalSection(&lock);
	ev = CreateEventA(NULL, FALSE, FALSE, NULL);
	HANDLE t1 = CreateThread(NULL, 0, spin, (void *)1, 0, &n), t2 = CreateThread(NULL, 0, spin, (void *)2, 0, &n);
	for (int i = 0; i < 100 && (spins[1] < 1000000 || spins[2] < 1000000); i++) Sleep(20);
	ok(spins[1] >= 1000000 && spins[2] >= 1000000, "two threads compute side by side", (DWORD)spins[1]);
	stop = 1;
	HANDLE both[2] = { t1, t2 };
	ok(WaitForMultipleObjects(2, both, TRUE, 5000) == WAIT_OBJECT_0, "both have ended", 0);
	GetExitCodeThread(t2, &n);
	ok(n == 102 && total == spins[1] / 1000 + spins[2] / 1000, "their results", n);
	ok(sums[1] > 0.99999 && sums[1] < 1.00001 && sums[2] > 1.99999 && sums[2] < 2.00001, "each has its floating point numbers", 0);
	t1 = CreateThread(NULL, 0, waiter, NULL, 0, &n);
	n = WaitForSingleObject(t1, 100);
	SetEvent(ev);
	ok(n == WAIT_TIMEOUT && WaitForSingleObject(t1, 2000) == WAIT_OBJECT_0, "one waits for the other", n);
	{
		static short tone[2][11025];
	{       /* a picture in memory, as a game in a window makes it */
		struct { BITMAPINFOHEADER h; DWORD m[3]; } bi = { { sizeof(BITMAPINFOHEADER), 64, -32, 1, 16, BI_BITFIELDS, 0, 0, 0, 0, 0 }, { 0xF800, 0x7E0, 0x1F } };
		void *px = NULL;
		HDC m = CreateCompatibleDC(NULL);
		HBITMAP b = CreateDIBSection(m, (BITMAPINFO *)&bi, DIB_RGB_COLORS, &px, NULL, 0);
		HGDIOBJ was = SelectObject(m, b);
		ok(b && px && was, "a new context has a bitmap to give back", (long)was);
		ok(SelectObject(m, was) == b && DeleteObject(b) && DeleteDC(m), "and takes it again", 0);
	}
		WAVEFORMATEX wf = { WAVE_FORMAT_PCM, 1, 22050, 44100, 2, 16, 0 };
		WAVEHDR w[2] = { { (LPSTR)tone[0], sizeof tone[0], 0, 0, 0, 0, NULL, 0 }, { (LPSTR)tone[1], sizeof tone[1], 0, 0, 0, 0, NULL, 0 } };
		HWAVEOUT wh;
		for (int i = 0; i < 22050; i++) tone[i / 11025][i % 11025] = (short)((i / 25 & 1) ? 6000 : -6000);
		if (!waveOutOpen(&wh, WAVE_MAPPER, &wf, (DWORD)ev, 0, CALLBACK_EVENT)) {
			DWORD t0 = GetTickCount();
			MMTIME mt = { TIME_SAMPLES };
			for (int i = 0; i < 2; i++) waveOutPrepareHeader(wh, &w[i], sizeof *w), waveOutWrite(wh, &w[i], sizeof *w);
			Sleep(300);
			waveOutGetPosition(wh, &mt, sizeof mt);
			DWORD at = mt.u.sample;
			while (!(w[1].dwFlags & WHDR_DONE) && GetTickCount() - t0 < 5000) WaitForSingleObject(ev, 100);
			t0 = GetTickCount() - t0;
			ok(at > 3000 && at < 12000 && t0 > 900 && t0 < 1600, "a second of sound lasts a second", t0);
			waveOutReset(wh);
			ok(!waveOutClose(wh), "sound closed", at);
			/* one block for ever, stereo, filled in while it is heard */
			static short ring[2 * 8192];
			WAVEFORMATEX w2 = { WAVE_FORMAT_PCM, 2, 22050, 88200, 4, 16, 0 };
			WAVEHDR loop = { (LPSTR)ring, sizeof ring, 0, 0, WHDR_BEGINLOOP | WHDR_ENDLOOP, 0xFFFFFFFF, NULL, 0 };
			if (!waveOutOpen(&wh, WAVE_MAPPER, &w2, 0, 0, CALLBACK_NULL)) {
				waveOutPrepareHeader(wh, &loop, sizeof loop), waveOutWrite(wh, &loop, sizeof loop);
				DWORD done = 0;
				for (t0 = GetTickCount(); GetTickCount() - t0 < 1500; Sleep(10)) {
					mt.wType = TIME_SAMPLES;
					waveOutGetPosition(wh, &mt, sizeof mt);
					for (at = mt.u.sample; done < at + 2200; done++) ring[2 * (done & 8191)] = ring[2 * (done & 8191) + 1] = (short)((done / 20 & 1) ? 7000 : -7000);
				}
				ok(at > 30000 && at < 37000 && !(loop.dwFlags & WHDR_DONE), "a block goes round for ever", at);
				waveOutReset(wh);
				ok((loop.dwFlags & WHDR_DONE) && !waveOutClose(wh), "until it is told", 0);
			}
		} else
			printf("no sound card\n");
	}
	printf("CONTEST: %d failed\n", fails);
	return fails;
}
