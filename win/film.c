/* Films, as DirectShow plays them for games of 1997 to 2000: a filter graph that is given a file's name, a window and "run".
 * MPEG-1 with its sound (third_party/pl_mpeg), which is what those games had if not a player of their own; Ultima IX is one.
 * Always on the whole screen, where SetWindowPosition says, in the film's own size. The sound is the clock: it is a voice in
 * DirectSound's mixer. A PC that is too slow leaves pictures out, first those that no other picture needs. One film at a time.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "win.h"

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Weverything"
#define PL_MPEG_IMPLEMENTATION
#include "../third_party/pl_mpeg/pl_mpeg.h"
#pragma clang diagnostic pop

int film_screen(u8 **fb, int *pitch, int *w, int *h);   /* dx.c */
int film_voice(u8 *ring, u32 bytes, u32 freq);
u32 film_at(void);
void film_tell(u32 h, u32 msg, u32 lp);                 /* user32.c */
u32 film_graph(void **to);

#define NO_IFACE 0x80004002u
#define NOT_NOW  0x80004004u            /* E_ABORT: no event waits */
#define NOT_IMPL 0x80004001u
#define COMPLETE 1                      /* EC_COMPLETE */

enum { GRAPH, CONTROL, EVENT, WINDOW, FACES };
static struct {
	const void *const *face[FACES];         /* what the program has are pointers to these */
	u32 refs;
	plm_t *film;
	int x, y, w, h, placed;                 /* its window */
	volatile int run, on;                   /* 1 run, 2 pause; the thread is there */
	int ended;                              /* an event that waits */
	u32 tell, msg, inst;
} fm;

/* ---- pictures and sound ---- */

#define RING 65536u                     /* frames of sound: 1.5 s */
static short *ring;
static u16 lut[3][768];                 /* 565's parts, for -256 to 511 */

static void luts(void)
{
	for (int i = 0; i < 768; i++) {
		int v = i - 256;
		v = v < 0 ? 0 : v > 255 ? 255 : v;
		lut[0][i] = (u16)(v >> 3 << 11), lut[1][i] = (u16)(v >> 2 << 5), lut[2][i] = (u16)(v >> 3);
	}
}

static void show(const plm_frame_t *f)
{
	u8 *fb;
	int pitch, sw, sh, w = (int)f->width & ~1, h = (int)f->height & ~1, x = fm.x, y = fm.y;
	if (!film_screen(&fb, &pitch, &sw, &sh)) return;
	if (fm.placed) x += (fm.w - w) / 2, y += (fm.h - h) / 2;
	else x = (sw - w) / 2, y = (sh - h) / 2;
	if (w > sw) w = sw;
	if (h > sh) h = sh;
	x = x < 0 ? 0 : x > sw - w ? sw - w : x & ~1, y = y < 0 ? 0 : y > sh - h ? sh - h : y;
	for (int j = 0; j < h; j += 2) {
		const u8 *y0 = f->y.data + (u32)j * f->y.width, *y1 = y0 + f->y.width;
		const u8 *cb = f->cb.data + (u32)j / 2 * f->cb.width, *cr = f->cr.data + (u32)j / 2 * f->cr.width;
		u32 *a = (u32 *)(void *)(fb + (y + j) * pitch + x * 2), *b = (u32 *)(void *)((u8 *)a + pitch);
		for (int i = 0; i < w; i += 2, y0 += 2, y1 += 2) {
			int u = *cb++ - 128, v = *cr++ - 128;
			const u16 *r = lut[0] + 256 + (v * 409 >> 8), *g = lut[1] + 256 - ((u * 100 + v * 208) >> 8), *l = lut[2] + 256 + (u * 516 >> 8);
			#define P(q) ({ int k = ((q) - 16) * 298 >> 8; (u32)(r[k] | g[k] | l[k]); })
			*a++ = P(y0[0]) | P(y0[1]) << 16;
			*b++ = P(y1[0]) | P(y1[1]) << 16;
		}
	}
}

W static u32 play(u32 arg)
{
	(void)arg;
	int rate = plm_get_samplerate(fm.film), sound = 0;
	u32 made = 0, heard = 0, at = 0, shown = 0, left = 0, began = ticks();
	double fps = plm_get_framerate(fm.film), next = 0;
	if (!ring) ring = malloc(RING * 4);
	luts();
	if (ring && rate) {
		memset(ring, 0, RING * 4);
		for (int k = 0; k < 30 && made < 20000; k++) {
			plm_samples_t *s = plm_decode_audio(fm.film);
			if (!s) break;
			for (u32 i = 0; i < s->count * 2; i++) ring[(made * 2 + i) % (RING * 2)] = (short)(s->interleaved[i] * 32000.f);
			made += s->count;
		}
		sound = film_voice((u8 *)ring, RING * 4, (u32)rate);
	}
	while (fm.run) {
		if (fm.run == 2) { relax(10); began = ticks() - (u32)(next * 1000); continue; }
		double now;
		if (sound) {
			u32 p = film_at();
			heard += (p - at) % RING, at = p;
			while (made - heard < RING / 2) {
				plm_samples_t *s = plm_decode_audio(fm.film);
				if (!s) {                       /* over: silence behind it */
					for (u32 i = 0; i < 2304; i++) ring[(made * 2 + i) % (RING * 2)] = 0;
					made += 1152;
					continue;
				}
				for (u32 i = 0; i < s->count * 2; i++) {
					float v = s->interleaved[i] * 32767.f;
					ring[(made * 2 + i) % (RING * 2)] = (short)(v > 32767.f ? 32767.f : v < -32768.f ? -32768.f : v);
				}
				made += s->count;
			}
			now = (double)(heard - (heard < 3087 ? heard : 3087)) / rate;
		} else
			now = (ticks() - began) / 1000.;
		if (next > now) {
			busy();
			relax(2);
			continue;
		}
		double late = now - next;
		plm_skip_b = late > 1.5 / fps;
		plm_skipped = 0;
		plm_frame_t *f = plm_decode_video(fm.film);
		if (!f) break;
		next += 1 / fps;
		if (!plm_skipped && (late < 2.5 / fps || shown + left < 2 || left % 8 == 7)) show(f), shown++;
		else left++;
		busy();
	}
	(void)film_voice(NULL, 0, 0);
	note("win: film: %u pictures shown, %u left out", (unsigned)shown, (unsigned)left);
	if (fm.run) {
		fm.ended = 1;
		if (fm.tell) film_tell(fm.tell, fm.msg, fm.inst);
	}
	fm.run = fm.on = 0;
	return 0;
}

static void stop(void)
{
	fm.run = 0;
	while (fm.on) relax(2);
}

/* ---- the interfaces ---- */
#define T(f) (const void *)(f)
W static u32 qi(void *o, const u32 *id, void **to)
{
	int k = id[0] == 0x56A868A9 || id[0] == 0x56A8689F || !id[0] ? GRAPH : id[0] == 0x56A868B1 ? CONTROL : id[0] == 0x56A868C0 || id[0] == 0x56A868B6 ? EVENT :
	        id[0] == 0x56A868B4 ? WINDOW : FACES;
	(void)o;
	if (k == FACES) { note("win: film: no interface %08x", (unsigned)id[0]); *to = NULL; return NO_IFACE; }
	*to = &fm.face[k], fm.refs++;
	return 0;
}
W static u32 add(void *o) { (void)o; return ++fm.refs; }
W static u32 rel(void *o)
{
	(void)o;
	if (fm.refs && --fm.refs == 0) {
		stop();
		if (fm.film) plm_destroy(fm.film), fm.film = NULL;
	}
	return fm.refs;
}
W static u32 n2(void *o, u32 a) { (void)o, (void)a; return NOT_IMPL; }
W static u32 n3(void *o, u32 a, u32 b) { (void)o, (void)a, (void)b; return NOT_IMPL; }
W static u32 n4(void *o, u32 a, u32 b, u32 c) { (void)o, (void)a, (void)b, (void)c; return NOT_IMPL; }
W static u32 n6(void *o, u32 a, u32 b, u32 c, u32 d, u32 e) { (void)o, (void)a, (void)b, (void)c, (void)d, (void)e; return NOT_IMPL; }
W static u32 n9(void *o, u32 a, u32 b, u32 c, u32 d, u32 e, u32 f, u32 g, u32 h) { (void)o, (void)a, (void)b, (void)c, (void)d, (void)e, (void)f, (void)g, (void)h; return NOT_IMPL; }
W static u32 k1(void *o) { (void)o; return 0; }
W static u32 k2(void *o, u32 a) { (void)o, (void)a; return 0; }
W static u32 k4(void *o, u32 a, u32 b, u32 c) { (void)o, (void)a, (void)b, (void)c; return 0; }
W static u32 k5(void *o, u32 a, u32 b, u32 c, u32 d) { (void)o, (void)a, (void)b, (void)c, (void)d; return 0; }
W static u32 z2(void *o, u32 *a) { (void)o; if (a) *a = 0; return 0; }

W static u32 render(void *o, const u16 *name, const void *list)
{
	char a[260];
	int i;
	(void)o, (void)list;
	for (i = 0; name[i] && i < 259; i++) a[i] = (char)name[i];
	a[i] = 0;
	stop();
	if (fm.film) plm_destroy(fm.film);
	fm.film = plm_create_with_filename(a);
	if (fm.film && !plm_has_headers(fm.film)) plm_destroy(fm.film), fm.film = NULL;
	if (!fm.film) { note("win: film: %s: not MPEG-1, or not there", a); return 0x80040218; }        /* VFW_E_CANNOT_RENDER */
	note("win: film: %s, %d x %d", a, plm_get_width(fm.film), plm_get_height(fm.film));
	return 0;
}
W static u32 render2(void *o, const u16 *name) { return render(o, name, NULL); }
W static u32 run(void *o)
{
	(void)o;
	if (!fm.film) return 0x80040227;
	if (fm.on) { fm.run = 1; return 0; }
	fm.run = fm.on = 1, fm.ended = 0;
	HANDLE t = CreateThread(NULL, 0x10000, (u32)play, 0, 0, NULL);
	if (!t) { fm.run = fm.on = 0; return 0x8007000E; }
	return 0;
}
W static u32 pause_(void *o) { (void)o; if (fm.on) fm.run = 2; return 0; }
W static u32 halt(void *o) { (void)o; stop(); return 0; }
W static u32 state(void *o, u32 ms, u32 *s) { (void)o, (void)ms; *s = !fm.on ? 0 : fm.run == 2 ? 1 : 2; return 0; }

W static u32 get_event(void *o, u32 *code, u32 *a, u32 *b, u32 ms)
{
	(void)o;
	for (u32 t = ticks(); !fm.ended && fm.on && ms && (ms == INVALID || ticks() - t < ms); ) relax(5);
	if (!fm.ended) return NOT_NOW;
	fm.ended = 0;
	*code = COMPLETE, *a = *b = 0;
	return 0;
}
W static u32 wait_end(void *o, u32 ms, u32 *code)
{
	(void)o;
	for (u32 t = ticks(); fm.on && (ms == INVALID || ticks() - t < ms); ) relax(5);
	if (code) *code = fm.on ? 0 : COMPLETE;
	return fm.on ? NOT_NOW : 0;
}
W static u32 notify(void *o, u32 h, u32 msg, u32 inst) { (void)o; fm.tell = h, fm.msg = msg, fm.inst = inst; return 0; }

W static u32 place(void *o, int x, int y, int w, int h) { (void)o; fm.x = x, fm.y = y, fm.w = w, fm.h = h, fm.placed = w > 0 && h > 0; return 0; }
W static u32 where(void *o, int *x, int *y, int *w, int *h) { (void)o; *x = fm.x, *y = fm.y, *w = fm.w, *h = fm.h; return 0; }
W static u32 size(void *o, int *w, int *h) { (void)o; *w = fm.film ? plm_get_width(fm.film) : 0, *h = fm.film ? plm_get_height(fm.film) : 0; return 0; }

#define UNKNOWN T(qi), T(add), T(rel)
#define DISPATCH UNKNOWN, T(z2), T(n4), T(n6), T(n9)
static const void *const graph_v[] = { UNKNOWN, T(n3), T(n2), T(n2), T(n3), T(n4), T(n2), T(n2), T(k1), T(n3), T(n2), T(render), T(n4), T(k2), T(k1), T(k1) };
static const void *const control_v[] = { DISPATCH, T(run), T(pause_), T(halt), T(state), T(render2), T(n3), T(n2), T(n2), T(halt) };
static const void *const event_v[] = { DISPATCH, T(n2), T(get_event), T(wait_end), T(k2), T(k2), T(k4), T(notify), T(k2), T(z2) };
/* put and get, in turns: caption, style, extended style, autoshow, state, palette, visible, left, width, top, height, owner, drain;
 * then the border's colour and full screen, got first */
static const void *const window_v[] = { DISPATCH, T(k2), T(n2), T(k2), T(z2), T(k2), T(z2), T(k2), T(z2), T(k2), T(z2), T(k2), T(z2), T(k2), T(z2), T(k2), T(z2),
	T(k2), T(z2), T(k2), T(z2), T(k2), T(z2), T(k2), T(z2), T(k2), T(z2), T(z2), T(k2), T(z2), T(k2), T(k2), T(k5), T(place), T(where), T(size), T(size), T(where), T(k2), T(z2) };

u32 film_graph(void **to)
{
	stop();
	if (fm.film) plm_destroy(fm.film);
	memset(&fm, 0, sizeof fm);
	fm.face[GRAPH] = graph_v, fm.face[CONTROL] = control_v, fm.face[EVENT] = event_v, fm.face[WINDOW] = window_v;
	fm.refs = 1;
	*to = &fm.face[GRAPH];
	return 1;
}
