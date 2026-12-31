/* The music of a game's CD without the CD: GOG puts its tracks beside the game, as music\2.mp3 and so on (and a WIN32.DLL
 * that would play them on the Windows of today). To the program it is a disc: track 1 has the data, the others sound, and it
 * is asked and told by MCI's sentences ("play cdaudio from 5 notify"). The sound is a voice in DirectSound's mixer. MP3 by
 * third_party/minimp3.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include "win.h"

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Weverything"
#define MINIMP3_IMPLEMENTATION
#define MINIMP3_ONLY_MP3
#include "../third_party/minimp3/minimp3.h"
#pragma clang diagnostic pop

int dx_voice(int which, u8 *ring, u32 bytes, u32 freq);         /* dx.c; 1 is the music's */
u32 dx_voice_at(int which);
void dx_voice_gain(int which, int l, int r);
u32 dx_rate(void);
void music_tell(u32 h);                                 /* user32.c */

#define MOST 100
#define RING 32768u                     /* frames: 1.5 s at 22050 */
#define INBUF 16384
static struct { int fd_ok; u32 at, ms; } tr[MOST];      /* when on the disc it begins, and how long it is */
static int ntr = -1;                    /* the last track; 0: no music here */
static struct {
	volatile int on, stop, paused;
	int tmsf;
	u32 from, to;                   /* what is to be played, in ms on the disc */
	volatile u32 now;               /* where it is */
	u32 tell;                       /* the window that wants to know the end */
} m;
static short *ring;
static int gl = 256, gr = 256;

static void track_name(char *to, int t) { sprintf(to, "%.240s", program->path); char *s = strrchr(to, '\\'); sprintf(s ? s + 1 : to, "music\\%d.mp3", t); }

static u32 length(int fd)               /* of an MP3, in ms */
{
	static u8 b[INBUF];
	static mp3dec_t d;
	mp3dec_frame_info_t f;
	u32 skip = 0;
	long size = lseek(fd, 0, SEEK_END), n;
	lseek(fd, 0, SEEK_SET);
	n = read(fd, b, sizeof b);
	if (n > 10 && !memcmp(b, "ID3", 3)) {
		skip = ((u32)b[6] << 21 | (u32)b[7] << 14 | (u32)b[8] << 7 | b[9]) + 10;
		lseek(fd, (long)skip, SEEK_SET), n = read(fd, b, sizeof b);
	}
	mp3dec_init(&d);
	if (n < 200 || (!mp3dec_decode_frame(&d, b, (int)n, NULL, &f) && !f.frame_bytes)) return 0;
	if (!f.hz || !f.bitrate_kbps) return 0;
	for (int i = f.frame_offset; i < f.frame_offset + 60 && i + 12 < n; i++)        /* of changing density: how many frames */
		if (!memcmp(b + i, "Xing", 4) && b[i + 7] & 1)
			return (u32)((u64)__builtin_bswap32(*(u32 *)(void *)(b + i + 8)) * (f.hz < 32000 ? 576 : 1152) * 1000 / (u32)f.hz);
	return (u32)((u64)((u32)size - skip) * 8 / (u32)f.bitrate_kbps);
}

int music_there(void);
int music_there(void)
{
	char p[300];
	if (ntr >= 0) return ntr;
	ntr = 0;
	u32 at = 2000;
	tr[1].at = at, tr[1].ms = 60000, at += 60000;
	for (int t = 2; t < MOST; t++) {
		track_name(p, t);
		int fd = open(p, O_RDONLY);
		if (fd < 0) break;
		tr[t].ms = length(fd), tr[t].at = at, at += tr[t].ms, tr[t].fd_ok = 1, ntr = t;
		close(fd);
	}
	tr[ntr + 1].at = at;
	if (ntr) note("win: the CD's music: tracks 2 to %d from music\\*.mp3", ntr);
	return ntr;
}

static int track_at(u32 ms)
{
	int t = 1;
	while (t < ntr && ms >= tr[t + 1].at) t++;
	return t;
}

W static u32 play(u32 arg)
{
	static mp3dec_t d;
	static u8 in[INBUF];
	static short pcm[MINIMP3_MAX_SAMPLES_PER_FRAME];
	u32 made = 0, heard = 0, at = 0, rate = 0, base = m.from, begun = m.from;     /* frames; base: what was heard before the ring began */
	int fd = -1, have = 0, t = track_at(m.from), half = 0, over = 0, quiet = 0;
	(void)arg;
	{ static int told; if (told++ < 20) note("win: the CD plays from track %d", t); }
	if (t < 2) base = begun = tr[t = 2].at;
	if (!ring) ring = malloc(RING * 4);
	if (ring) memset(ring, 0, RING * 4);
	while (ring && !m.stop) {
		if (m.paused) {
			if (!quiet) dx_voice_gain(1, 0, 0), quiet = 1;
			relax(20);
			if (rate) at = dx_voice_at(1) % RING;       /* (the ring goes round in silence; it is filled anew) */
			continue;
		}
		if (quiet) {                                    /* on from where it was */
			dx_voice(1, NULL, 0, 0);
			if (fd >= 0) close(fd), fd = -1;
			begun = base = m.now, t = track_at(m.now), rate = 0, made = heard = at = 0, over = quiet = 0;
		}
		if (rate) {
			u32 p = dx_voice_at(1);
			heard += (p - at) % RING, at = p;
			m.now = base + (u32)((u64)(heard < made ? heard : made) * 1000 / rate);
			if (m.now >= m.to || (over && heard >= made)) break;
		}
		if (made - heard > RING / 2 || (over && made - heard > RING / 4)) { relax(20); continue; }
		if (over) {
			for (u32 i = 0; i < 1152; i++) ((u32 *)(void *)ring)[(made + i) % RING] = 0;
			relax(20);
			continue;
		}
		if (fd < 0) {
			char p[300];
			if (t > ntr) { over = 1; continue; }
			track_name(p, t);
			if ((fd = open(p, O_RDONLY)) < 0) { over = 1; continue; }
			if (begun > tr[t].at && tr[t].ms) {
				long size = lseek(fd, 0, SEEK_END);
				lseek(fd, (long)((u64)(u32)size * (begun - tr[t].at) / tr[t].ms), SEEK_SET);
			}
			begun = 0, have = 0;
			mp3dec_init(&d);
		}
		mp3dec_frame_info_t f;
		if (have < 4096) {
			long n = read(fd, in + have, (size_t)(INBUF - have) & ~511u);
			if (n > 0) have += (int)n;
		}
		int n = have ? mp3dec_decode_frame(&d, in, have, pcm, &f) : 0;
		if (!have || (!n && !f.frame_bytes)) {          /* the track's end */
			close(fd), fd = -1, t++;
			continue;
		}
		have -= f.frame_bytes;
		memmove(in, in + f.frame_bytes, (size_t)have);
		if (!n) continue;
		half = f.hz > 32000 && dx_rate() <= 24000;     /* the mixer would only leave out every other one */
		u32 *o = (u32 *)(void *)ring;
		int c = f.channels, k = half ? 2 : 1;
		for (int i = 0; i + k <= n; i += k) {
			int l = pcm[i * c], r = pcm[i * c + c - 1];
			if (half) l = (l + pcm[(i + 1) * c]) >> 1, r = (r + pcm[(i + 1) * c + c - 1]) >> 1;
			o[made++ % RING] = (u16)l | (u32)r << 16;
		}
		if (!rate && made > 8000) {
			rate = (u32)f.hz / (u32)k;
			if (!dx_voice(1, (u8 *)ring, RING * 4, rate)) { over = 1; break; }
			dx_voice_gain(1, gl, gr), at = 0;
		}
		busy();
	}
	if (fd >= 0) close(fd);
	(void)dx_voice(1, NULL, 0, 0);
	if (!m.stop && m.tell) music_tell(m.tell);
	m.on = 0;
	return 0;
}

static void stop(void)
{
	m.stop = 1;
	while (m.on) relax(2);
	m.stop = m.paused = 0;
}

/* "5", "5:0:0:0" (track, minute, second, frame) or milliseconds */
static u32 place(const char *s)
{
	u32 a = 0, b = 0, c = 0, d = 0;
	int n = sscanf(s, "%u:%u:%u:%u", &a, &b, &c, &d);
	if (n < 1) return 0;
	if (!m.tmsf) return a;
	if (n == 1 && a > 255) d = a >> 24, c = a >> 16 & 255, b = a >> 8 & 255, a &= 255;
	if (a < 1) a = 1;
	return a > (u32)ntr ? tr[ntr + 1].at : tr[a].at + (b * 60 + c) * 1000 + d * 1000 / 75;
}
static void time_text(char *to, u32 ms, int track)      /* track: with its number, of a place on the disc */
{
	if (!m.tmsf) { sprintf(to, "%u", (unsigned)ms); return; }
	if (track) to += sprintf(to, "%02d:", track);
	sprintf(to, "%02u:%02u:%02u", (unsigned)(ms / 60000), (unsigned)(ms / 1000 % 60), (unsigned)(ms % 1000 * 75 / 1000));
}

static const char *word(const char *s, const char *w)   /* behind this word, if it is in the sentence */
{
	size_t n = strlen(w);
	for (; *s; s++)
		if (!strncasecmp(s, w, n) && (s[n] == ' ' || !s[n])) { s += n; while (*s == ' ') s++; return s; }
		else while (*s && *s != ' ') { if (!s[1]) return NULL; s++; }
	return NULL;
}

W u32 mci_string(const char *s, char *to, u32 room, u32 wnd) __asm__("mci_string");
W u32 mci_string(const char *s, char *to, u32 room, u32 wnd)
{
	static char alias[32] = "cdaudio";
	char r[64] = "", dev[64] = "";
	const char *a;
	if (to && room) *to = 0;
	while (*s == ' ') s++;
	const char *obj = strchr(s, ' ');
	if (obj) sscanf(obj, " %63s", dev);
	if (!music_there() || (strcasecmp(dev, "cdaudio") && strcasecmp(dev, alias))) return !strncasecmp(s, "close", 5) ? 0 : 266;       /* MCIERR_CANNOT_LOAD_DRIVER */
	if (!strncasecmp(s, "open ", 5)) {
		if ((a = word(s, "alias"))) sscanf(a, "%31s", alias);
		strcpy(r, "1");
	} else if (!strncasecmp(s, "close ", 6) || !strncasecmp(s, "stop ", 5)) stop();
	else if (!strncasecmp(s, "set ", 4)) {
		if (word(s, "tmsf")) m.tmsf = 1;
		else if (word(s, "milliseconds") || word(s, "ms") || word(s, "msf")) m.tmsf = 0;
	} else if (!strncasecmp(s, "pause ", 6)) { if (m.on) m.paused = 1; }
	else if (!strncasecmp(s, "seek ", 5)) {
		stop();
		m.now = (a = word(s, "to")) ? !strncasecmp(a, "start", 5) ? tr[1].at : !strncasecmp(a, "end", 3) ? tr[ntr + 1].at : place(a) : m.now;
	} else if (!strncasecmp(s, "play ", 5) || !strncasecmp(s, "resume ", 7)) {
		const char *from = word(s, "from"), *till = word(s, "to");
		u32 end = till ? place(till) : tr[ntr + 1].at;
		if (!from && m.on) m.paused = 0, m.to = till ? end : m.to;
		else {
			u32 start = from ? place(from) : m.now >= tr[1].at ? m.now : tr[1].at;
			stop();
			m.from = m.now = start, m.to = end, m.on = 1;
			if (!CreateThread(NULL, 0x10000, (u32)play, 0, 0, NULL)) m.on = 0;
		}
		m.tell = word(s, "notify") ? wnd : 0;
	} else if (!strncasecmp(s, "status ", 7)) {
		a = word(s, "track");
		int t = a ? atoi(a) : 0;
		if (word(s, "current")) sprintf(r, "%d", track_at(m.now)), t = 0;
		else if (word(s, "number")) sprintf(r, "%d", ntr);
		else if (a && (t < 1 || t > ntr)) return 282;           /* MCIERR_OUTOFRANGE */
		else if (word(s, "mode")) strcpy(r, !m.on ? "stopped" : m.paused ? "paused" : "playing");
		else if (word(s, "media") || word(s, "ready")) strcpy(r, "true");
		else if (word(s, "type")) strcpy(r, t == 1 ? "other" : "audio");
		else if (word(s, "length")) time_text(r, t ? tr[t].ms : tr[ntr + 1].at, 0);
		else if (word(s, "position")) {
			if (t) time_text(r, m.tmsf ? 0 : tr[t].at, t);
			else { t = track_at(m.now); time_text(r, m.tmsf ? m.now - (m.now > tr[t].at ? tr[t].at : m.now) : m.now, t); }
		} else if (word(s, "format")) strcpy(r, m.tmsf ? "tmsf" : "milliseconds");
		else return 261;                                        /* MCIERR_UNRECOGNIZED_COMMAND */
	}
	static int told; if (tracing || told++ < 30) note("win: MCI: \"%s\": \"%s\"", s, r);
	if (to && room) strncpy(to, r, room - 1), to[room - 1] = 0;
	return 0;
}

/* GOG's change in Total Annihilation asks the processor's flags how the call went, without a comparison: so it is made here */
W u32 mciSendStringA(const char *s, char *to, u32 room, u32 wnd) __asm__("mci_string_flags");
__asm__("mci_string_flags: push %ebp; mov %esp, %ebp; pushl 20(%ebp); pushl 16(%ebp); pushl 12(%ebp); pushl 8(%ebp); call mci_string; pop %ebp; test %eax, %eax; ret $16");

/* The volume of the CD's sound */
W static u32 auxGetNumDevs(void) { return music_there() != 0; }
W static u32 auxGetDevCapsA(u32 dev, u8 *c, u32 n)
{
	u8 all[48];
	if (!music_there() || dev) return 2;                    /* MMSYSERR_BADDEVICEID */
	memset(all, 0, sizeof all);
	*(u16 *)(void *)all = 1, *(u32 *)(void *)(all + 4) = 0x400;
	strcpy((char *)all + 8, "CD Audio");
	*(u16 *)(void *)(all + 40) = 1, *(u32 *)(void *)(all + 44) = 3;         /* a CD, with a volume left and right */
	memcpy(c, all, n < sizeof all ? n : sizeof all);
	return 0;
}
static u32 volume = 0xFFFFFFFF;
W static u32 auxSetVolume(u32 dev, u32 v)
{
	if (!music_there() || dev) return 2;
	volume = v, gl = (int)((v & 0xFFFF) + 255) >> 8, gr = (int)((v >> 16) + 255) >> 8;
	if (!m.paused) dx_voice_gain(1, gl, gr);
	return 0;
}
W static u32 auxGetVolume(u32 dev, u32 *v) { if (!music_there() || dev) return 2; *v = volume; return 0; }

#define F(n) { #n, n }
struct fn music_fns[] = { F(mciSendStringA), F(auxGetNumDevs), F(auxGetDevCapsA), F(auxSetVolume), F(auxGetVolume) };
const int music_n = sizeof music_fns / sizeof *music_fns;
