/* What a game remembers, in GEM4X86.CFG beside the program (or the batch file, or the settings) that was started:
 *   speed 4000             as Ctrl-F11 and Ctrl-F12 left it; or "speed max"
 *   hat-up up              the key that the joystick's hat or button types; "none" for no key
 * A PC's game port has two sticks' worth of wires: four buttons, no hat. So a digital stick's hat and its buttons from 5 on
 * type keys, and buttons 3 and 4 can as well. To choose one in the game: hold it, press Ctrl-F10, let go of both, then
 * press the key (Ctrl-F10 once more: none). A beep says that it waits for the key, a higher one that it has it. The file is written when the game ends, and only if something was changed. */
#include <stdio.h>
#include <string.h>
#include <osbind.h>
#include "rundos.h"
#include "../include/tos/joy.h"
extern long __x86_trap14(long op, ...);

#define NPAD 11
#define FILE_NAME "GEM4X86.CFG"
static const char *const pad[NPAD] = { "hat-up", "hat-right", "hat-down", "hat-left", "button-3", "button-4", "button-5", "button-6",
	"button-7", "button-8", "button-9" };
/* what they type: a key's code (set 1), + 0xE000 for one of the grey keys */
static u16 keys[NPAD] = { 0xE048, 0xE04D, 0xE050, 0xE04B, 0, 0, 0x39, 0x1C, 0x0F, 0x01, 0x19 };
static u16 sent[NPAD];                  /* what it typed when it was pressed */
static u32 down;                        /* those that are held */
static u32 since[NPAD];                 /* and since when */
static char path[200];
static int polls, changed;
static u8 out[64];                      /* bytes for the program's keyboard */
static unsigned head, tail;

static const struct { u16 code; const char *name; } names[] = {
	{ 0x01, "esc" }, { 0x0E, "backspace" }, { 0x0F, "tab" }, { 0x1C, "enter" }, { 0x1D, "ctrl" }, { 0x2A, "shift" }, { 0x36, "right-shift" },
	{ 0x38, "alt" }, { 0x39, "space" }, { 0x3A, "caps" }, { 0x37, "kp*" }, { 0x4A, "kp-" }, { 0x4E, "kp+" }, { 0x47, "kp7" }, { 0x48, "kp8" },
	{ 0x49, "kp9" }, { 0x4B, "kp4" }, { 0x4C, "kp5" }, { 0x4D, "kp6" }, { 0x4F, "kp1" }, { 0x50, "kp2" }, { 0x51, "kp3" }, { 0x52, "kp0" },
	{ 0x53, "kp." }, { 0x3B, "f1" }, { 0x3C, "f2" }, { 0x3D, "f3" }, { 0x3E, "f4" }, { 0x3F, "f5" }, { 0x40, "f6" }, { 0x41, "f7" },
	{ 0x42, "f8" }, { 0x43, "f9" }, { 0x44, "f10" }, { 0x57, "f11" }, { 0x58, "f12" }, { 0xE048, "up" }, { 0xE050, "down" },
	{ 0xE04B, "left" }, { 0xE04D, "right" }, { 0xE047, "home" }, { 0xE04F, "end" }, { 0xE049, "page-up" }, { 0xE051, "page-down" },
	{ 0xE052, "insert" }, { 0xE053, "delete" }, { 0xE01C, "kp-enter" }, { 0xE035, "kp/" }, { 0xE01D, "right-ctrl" }, { 0xE038, "right-alt" },
	{ 0, "none" }
};
/* the keys with a character, as they are on a US keyboard */
static const char chars[] = "\0\0" "1234567890-=\0\0qwertyuiop[]\0\0asdfghjkl;'`\0\\zxcvbnm,./";

static void name_of(char *b, size_t n, u16 k)
{
	for (unsigned i = 0; i < sizeof names / sizeof *names; i++)
		if (names[i].code == k) { snprintf(b, n, "%s", names[i].name); return; }
	if (k < sizeof chars && chars[k]) snprintf(b, n, "%c", chars[k]);
	else snprintf(b, n, "x%x", (unsigned)k);
}

static long code_of(const char *s)
{
	unsigned v;
	char c;
	for (unsigned i = 0; i < sizeof names / sizeof *names; i++)
		if (!strcasecmp(names[i].name, s)) return names[i].code;
	if (s[0] && !s[1])
		for (unsigned i = 2; i < sizeof chars - 1; i++)
			if (chars[i] && chars[i] == (s[0] >= 'A' && s[0] <= 'Z' ? s[0] + 32 : s[0])) return (long)i;
	if (sscanf(s, "x%x%c", &v, &c) == 1 && (v & 0x7F) && ((v & ~0x7Fu) == 0 || (v & ~0x7Fu) == 0xE000)) return (long)v;
	return -1;
}

void pad_init(const char *prog, int stick)
{
	char b[1200], l[80], what[20], key[20], *p, *e;
	long f, n;
	polls = stick;
	if (prog[0] && prog[1] == ':') snprintf(path, sizeof path, "%s", prog);
	else {
		char cwd[130] = "";
		(void)Dgetpath(cwd, 0);
		snprintf(path, sizeof path, "%c:%s%s%s", 'A' + (int)Dgetdrv(), prog[0] == '\\' ? "" : cwd, prog[0] == '\\' ? "" : "\\", prog);
	}
	p = strrchr(path, '\\');
	if (!p || (size_t)(p + 1 - path) + sizeof FILE_NAME > sizeof path) { path[0] = 0; return; }
	strcpy(p + 1, FILE_NAME);
	f = Fopen(path, 0);
	if (f < 0) return;
	n = Fread((int)f, sizeof b - 1, b);
	(void)Fclose((int)f);
	b[n < 0 ? 0 : n] = 0;
	for (p = b; *p; p = e + strspn(e, "\r\n")) {
		e = p + strcspn(p, "\r\n");
		snprintf(l, sizeof l, "%.*s", (int)(e - p), p);
		if (sscanf(l, "%19s %19s", what, key) != 2 || what[0] == ';') continue;
		if (!strcasecmp(what, "speed")) { speed_keep(key); continue; }
		for (int i = 0; i < NPAD; i++)
			if (!strcasecmp(what, pad[i]) && (n = code_of(key)) >= 0) keys[i] = (u16)n;
	}
}

void pad_close(void)
{
	char b[1200], k[20], v[20];
	size_t n;
	long f;
	if (!path[0] || !(changed | speed_kept(v, sizeof v))) return;
	n = (size_t)snprintf(b, sizeof b, "; gem4x86: this game's speed, and the keys that the joystick's hat and buttons type\r\n");
	if (v[0]) n += (size_t)snprintf(b + n, sizeof b - n, "speed %s\r\n", v);
	for (int i = 0; i < NPAD; i++) {
		name_of(k, sizeof k, keys[i]);
		n += (size_t)snprintf(b + n, sizeof b - n, "%s %s\r\n", pad[i], k);
	}
	f = Fcreate(path, 0);                   /* (a CD can't remember) */
	if (f < 0) return;
	(void)Fwrite((int)f, (long)n, b);
	(void)Fclose((int)f);
}

static void put(u8 v) { if (head - tail < sizeof out) out[head++ % sizeof out] = v; }
static void type(u16 k, int up)
{
	if (!k || head - tail > sizeof out - 2) return;
	if (k >> 8) put(0xE0);
	put((u8)(k | (up ? 0x80 : 0)));
}

static u32 held_now(void)
{
	struct joy j = { .size = sizeof j };
	u32 v;
	if (__x86_trap14((long)X_JOY, (long)&j, 0L, 0L) != 1 || j.type != 2) { polls = 0; return 0; }
	v = ((u32)j.buttons >> 2 & 0x7F) << 4;
	if (j.hat == 8 || j.hat == 1 || j.hat == 2) v |= 1;
	if (j.hat >= 2 && j.hat <= 4) v |= 2;
	if (j.hat >= 4 && j.hat <= 6) v |= 4;
	if (j.hat >= 6 && j.hat <= 8) v |= 8;
	return v;
}

static void look(u32 t)
{
	static u32 at, again;
	static int last = -1;
	u32 v;
	if (!polls || t - at < 5) return;       /* 40 times a second */
	at = t;
	v = held_now();
	for (int i = 0; i < NPAD; i++) {
		if (!((v ^ down) >> i & 1)) continue;
		if (v >> i & 1) { type(sent[i] = keys[i], 0); since[i] = t; last = i; again = t + 100; }
		else { type(sent[i], 1); if (last == i) last = -1; }
	}
	down = v;
	if (last >= 0 && (long)(t - again) >= 0) { type(sent[last], 0); again = t + 20; }    /* it repeats, as a key does */
}

/* The next byte for the program's keyboard, of the real one's or ours; -1: none */
int pad_next(int ctrl)
{
	static int learn = -1, freed, asked, grey, gone;       /* gone: the key just chosen, until it is let go */
	static u8 before;
	u32 t = hz200();
	long k;
	look(t);
	if (before != 0xE0 && before != 0xE1 && tail != head) return out[tail++ % sizeof out];
	k = __x86_trap14((long)X_VMINPUT, 2L, 0L);
	if (k < 0) return -1;
	if (k == 0x44 && ctrl) {
		if (learn < 0 && polls)
			for (int i = 0; i < NPAD; i++)  /* the one held longest: a hat easily slips to a corner */
				if ((down >> i & 1) && (learn < 0 || (long)(since[i] - since[learn]) < 0)) { learn = i; freed = 0; }
		if (learn >= 0 && !freed && !asked) { asked = 1; snd_beep(600); }
		if (learn >= 0 && freed) { keys[learn] = 0; changed = 1; learn = -1; asked = 0; snd_beep(1200); }
		return -1;
	}
	if (learn >= 0 || gone) {
		if (k == 0xE0) { grey = 1; return -1; }
		u16 c = (u16)((grey ? 0xE000 : 0) | (k & 0x7F));
		int up = (int)k & 0x80;
		int had = grey;
		grey = 0;
		if (gone && c == gone) { if (up) gone = 0; return -1; }
		if (had && (c == 0xE02A || c == 0xE036)) return -1;     /* what goes round a grey key */
		if (up && c == 0x44) { freed = 1; return -1; }
		if (learn >= 0 && !up && k != 0xE1 && !((k == 0x1D) && ctrl)) {
			char b[60], n[20];
			keys[learn] = c;
			gone = c;
			changed = 1;
			name_of(n, sizeof n, c);
			snprintf(b, sizeof b, "DOS program: %s types %s", pad[learn], n);
			(void)__x86_trap14(0x5612L, (long)b);
			learn = -1;
			asked = 0;
			snd_beep(1200);
			return -1;
		}
		if (had) { put(0xE0); put((u8)k); return -1; }
	}
	before = (u8)k;
	return (int)k;
}
