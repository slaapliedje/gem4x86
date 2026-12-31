/* GOG, see gog.h, over Manx's connections (TLS, with the server's certificate checked). GOG has no official way in for
 * others; what is asked here is what the open source downloaders (lgogdownloader, minigalaxy) ask as well, written anew.
 * The key in GOG.KEY lets this PC in without a password until it is taken back at gog.com, and changes with every use. */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#ifdef __linux__                        /* tests/games/fetch.c: the games for a test, on another PC */
#include <sys/stat.h>
#define Dcreate(p) mkdir(p, 0755)
#define SEP '/'
#else
#include <osbind.h>
#define SEP '\\'
#endif
#include "gog.h"
#include "json.h"
#include "fetch.h"
#include "conn.h"
#include "tls.h"
#include "entropy.h"
#include "inflate.h"
#include "os.h"

/* the names Galaxy, GOG's own program, goes by: the same in every copy of it */
#define WHO "client_id=46899977096215655&client_secret=9d85c43b1482497dbbce61f6e4aa173a433796eeae2ca8c5f6129f2dc4de46d9"
#define MOST (6L << 20)                 /* no answer is longer */

static char err[200], where[200], token[2048], key[1200];
static time_t until;                    /* the token is good */
#ifdef TEST
static char fake[80];                   /* TEST.SRV: a server that plays GOG */
#endif

const char *gog_error(void) { return err; }

static int fail(const char *f, ...)
{
	va_list a;
	va_start(a, f);
	vsnprintf(err, sizeof err, f, a);
	va_end(a);
	return -1;
}

struct buf { char *p; size_t n, have; int full; };

static int add(void *ctx, const unsigned char *d, size_t l)
{
	struct buf *b = ctx;
	if (b->n + l + 1 > b->have) {
		size_t h = b->have ? b->have * 2 : 16384;
		char *p;
		while (h < b->n + l + 1) h *= 2;
		if (h > MOST || !(p = realloc(b->p, h))) { b->full = 1; return -1; }
		b->p = p;
		b->have = h;
	}
	memcpy(b->p + b->n, d, l);
	b->n += l;
	b->p[b->n] = 0;
	return 0;
}

static void again(void *ctx) { ((struct buf *)ctx)->n = 0; }

/* what is at this address, to be freed; NULL: fail() was called, or *status is what the server said instead of 200 */
static char *get(const char *url, int mine, int *status)
{
	static struct fetch_result res;
	static char auth[2100], other[URL_MAX];
	struct buf b = { 0, 0, 0, 0 };
	struct fetch_cb cb;
	struct fetch_opts o;
	memset(&cb, 0, sizeof cb);
	memset(&o, 0, sizeof o);
	cb.ctx = &b; cb.body = add; cb.reset = again;
	o.no_cookies = 1;
	o.secret = mine;                        /* only after the certificate was checked */
	if (mine > 1) {
		snprintf(auth, sizeof auth, "Authorization: Bearer %s\r\n", token);
		o.extra = auth;
	}
	if (strncmp(url, "https://", 8)) { fail("GOG sent an address that isn't safe"); return NULL; }
#ifdef TEST
	if (fake[0]) { snprintf(other, sizeof other, "%s%s", fake, url + 8); url = other; }
#else
	(void)other;
#endif
	*status = 0;
	if (fetch_ex(url, "GET", &o, &cb, &res)) {
		free(b.p);
		fail("%s", b.full ? "GOG's answer is too long" : res.error);
		return NULL;
	}
	*status = res.status;
	if (res.status != 200 || !b.p) {
		if (b.p) memset(b.p, 0, b.n);
		free(b.p);
		fail("GOG says: error %d", res.status);
		return NULL;
	}
	return b.p;
}

/* ---- signing in ---------------------------------------------------------- */
static char *key_file(char *b, size_t n) { snprintf(b, n, "%sGOG.KEY", where); return b; }

static int take(const char *url)        /* the answer with the token in it */
{
	char f[220], b[1200];
	int status;
	long s;
	char *a = get(url, 1, &status);
	const char *r;
	if (!a) {
		if (status == 400 || status == 401) {   /* used, too old, or taken back */
			fail("GOG doesn't take this sign-in any more: please sign in again");
			return -2;
		}
		return -1;
	}
	r = js_start(a);
	if (!js_text(js_get(r, "access_token"), token, sizeof token) || !token[0] || !js_text(js_get(r, "refresh_token"), b, sizeof b) || !b[0]) {
		token[0] = 0;
		memset(a, 0, strlen(a));
		free(a);
		return fail("GOG's answer has no key in it");
	}
	s = js_num(js_get(r, "expires_in"));
	until = time(NULL) + (s > 120 ? s - 60 : 0);
	memset(a, 0, strlen(a));
	free(a);
	strcpy(key, b);
	if (os_write_file(key_file(f, sizeof f), key, strlen(key), 0600))
		return fail("The key can't be saved: is the disk full?");
	return 0;
}

int gog_code(const char *code)
{
	char u[URL_MAX];
	int r;
	if (snprintf(u, sizeof u, "https://auth.gog.com/token?" WHO "&grant_type=authorization_code&code=%s"
	             "&redirect_uri=https%%3A%%2F%%2Fembed.gog.com%%2Fon_login_success%%3Forigin%%3Dclient", code) >= (int)sizeof u)
		return fail("The code is too long");
	r = take(u);
	memset(u, 0, sizeof u);
	return r ? -1 : 0;
}

static int signed_in(void)              /* with a token that is still good */
{
	char u[URL_MAX];
	int r;
	if (token[0] && time(NULL) < until) return 0;
	if (!key[0]) return fail("Nobody has signed in");
	if (snprintf(u, sizeof u, "https://auth.gog.com/token?" WHO "&grant_type=refresh_token&refresh_token=%s", key) >= (int)sizeof u)
		return fail("The key is too long");
	r = take(u);
	memset(u, 0, sizeof u);
	if (r == -2) gog_forget();
	return r ? -1 : 0;
}

int gog_known(void) { return key[0] != 0; }

void gog_forget(void)
{
	char f[220];
	memset(token, 0, sizeof token);
	memset(key, 0, sizeof key);
	unlink(key_file(f, sizeof f));
}

/* ---- the games ----------------------------------------------------------- */
int gog_page(int page, struct game **list, int *n, int *pages)
{
	char u[200], id[16];
	int status;
	char *a;
	const char *e;
	if (signed_in()) return -1;
	snprintf(u, sizeof u, "https://embed.gog.com/account/getFilteredProducts?mediaType=1&page=%d", page);
	if (!(a = get(u, 2, &status))) return -1;
	*pages = (int)js_num(js_get(js_start(a), "totalPages"));
	for (e = js_first(js_get(js_start(a), "products")); e; e = js_next(e)) {
		struct game *p;
		if (!js_text(js_get(e, "id"), id, sizeof id) || strspn(id, "0123456789") != strlen(id) || !id[0]) continue;
		if (!(p = realloc(*list, (size_t)(*n + 1) * sizeof *p))) { free(a); return fail("There is not enough memory"); }
		*list = p;
		p += *n;
		memset(p, 0, sizeof *p);
		strcpy(p->id, id);
		js_text(js_get(e, "title"), p->title, sizeof p->title);
		if (!p->title[0]) strcpy(p->title, id);
		p->kind = '-';                  /* not looked up yet */
		++*n;
	}
	e = js_get(js_start(a), "products");
	status = e && *e == '[';
	free(a);
	return status ? 0 : fail("GOG's answer isn't a list of games");
}

static int unpacked(void *ctx, const unsigned char *d, size_t l) { return add(ctx, d, l); }

static char *manifest(const char *url)  /* packed with zlib, or as it is; get() stops at zeros, so it is unpacked as it comes */
{
	static struct fetch_result res;
	struct buf raw = { 0, 0, 0, 0 }, b = { 0, 0, 0, 0 };
	struct fetch_cb cb;
	struct fetch_opts o;
	struct inflate *z;
	int r;
#ifdef TEST
	static char other[URL_MAX];
#endif
	if (strncmp(url, "https://", 8)) return NULL;
#ifdef TEST
	if (fake[0]) { snprintf(other, sizeof other, "%s%s", fake, url + 8); url = other; }
#endif
	memset(&cb, 0, sizeof cb);
	memset(&o, 0, sizeof o);
	cb.ctx = &raw; cb.body = add; cb.reset = again;
	o.no_cookies = 1;
	if (fetch_ex(url, "GET", &o, &cb, &res) || res.status != 200 || !raw.p) { free(raw.p); return NULL; }
	if (*js_start(raw.p) == '{') return raw.p;
	if (!(z = inflate_new(INF_DEFLATE, unpacked, &b))) { free(raw.p); return NULL; }
	r = inflate_feed(z, (unsigned char *)raw.p, raw.n);
	if (r == INF_OK) r = inflate_finish(z);
	inflate_free(z);
	free(raw.p);
	if (r != INF_END) { free(b.p); return NULL; }
	return b.p;
}

struct signs { int dosbox, scumm, glide, msvc, directx, wide; };

static void sign(struct signs *s, const char *v)        /* something the game wants installed with it */
{
	char b[60];
	if (!js_text(v, b, sizeof b)) return;
	if (!strncmp(b, "DOSBox", 6)) s->dosbox = 1;
	if (!strncasecmp(b, "ScummVM", 7)) s->scumm = 1;
	if (!strncmp(b, "nGlide", 6)) s->glide = 1;     /* a 3dfx card that isn't there */
	if (!strncmp(b, "MSVC", 4)) { s->msvc = 1; if (strstr(b, "x64")) s->wide = 1; }
	if (!strncmp(b, "DirectX", 7)) s->directx = 1;
}

int gog_about(struct game *g)
{
	char u[URL_MAX], t[40];
	int status, dos = 0;
	char *a;
	const char *r, *e;
	struct signs s = { 0, 0, 0, 0, 0, 0 };
	snprintf(u, sizeof u, "https://api.gog.com/v2/games/%s?locale=en-US", g->id);
	if (!(a = get(u, 0, &status))) {
		if (!status) return -1;         /* the network: later again */
	} else {
		r = js_start(a);
		dos = js_true(js_get(r, "isUsingDosBox"));
		g->mb = js_num(js_get(r, "size"));
		if (js_text(js_get(js_get(js_get(r, "_embedded"), "product"), "globalReleaseDate"), t, sizeof t)) g->year = atoi(t);
		free(a);
	}
	if (dos) { g->kind = 'D'; return 0; }
	g->kind = '?';
	snprintf(u, sizeof u, "https://content-system.gog.com/products/%s/os/windows/builds?generation=2", g->id);
	if (!(a = get(u, 0, &status))) return status ? 0 : (g->kind = '-', -1);
	r = js_first(js_get(js_start(a), "items"));
	if (!r || !js_text(js_get(r, "link"), u, sizeof u)) { free(a); return 0; }
	free(a);
	if (!(a = manifest(u))) return 0;
	r = js_start(a);
	for (e = js_first(js_get(r, "dependencies")); e; e = js_next(e)) sign(&s, e);
	for (e = js_first(js_get(js_get(r, "product"), "depots")); e; e = js_next(e)) sign(&s, js_get(e, "redist"));    /* the older kind */
	free(a);
	g->kind = s.dosbox ? 'D' : s.scumm ? 'S' : s.glide ? 'G' : !s.msvc ? 'W' :
	          s.directx || (!s.wide && g->mb >= 300) ? 'P' : 'N';     /* (arcade games made anew are small) */
	return 0;
}

/* ---- a game's files ------------------------------------------------------ */
/* GOG keeps them in pieces of some MB: packed with zlib, named after the MD5 of what is packed, on servers that let one in
 * for a while with an address of its own (the "secure link"). */
static struct { char *p; time_t when; } way;    /* the address, with {path} in it */
static char way_to[200];                /* which: the question for it */

static int links(const char *id, const char *build)     /* build: of the older kind, else NULL */
{
	static char u[URL_MAX];
	char ask[200];
	char v[URL_MAX], k[40];
	int status;
	char *a;
	const char *e, *q;
	if (build) snprintf(ask, sizeof ask, "https://content-system.gog.com/products/%s/secure_link?_version=2&type=depot&path=/windows/%s/", id, build);
	else snprintf(ask, sizeof ask, "https://content-system.gog.com/products/%s/secure_link?_version=2&generation=2&path=/", id);
	if (way.p && !strcmp(way_to, ask) && time(NULL) - way.when < 1200) return 0;
	free(way.p);
	way.p = NULL;
	if (signed_in()) return -1;
	if (!(a = get(ask, 2, &status))) return status == 403 || status == 401 ? fail("GOG says this game isn't yours") : -1;
	e = js_first(js_get(js_start(a), "urls"));
	if (!e || !js_text(js_get(e, "url_format"), u, sizeof u)) { free(a); return fail("GOG gave no address for the files"); }
	/* {name}: the parameter of that name, "path" with the piece's behind it */
	if (!(way.p = malloc(2 * URL_MAX))) { free(a); return fail("There is not enough memory"); }
	{
		size_t n = 0, l;
		for (q = u; *q && n < 2 * URL_MAX - 1; ) {
			const char *z = *q == '{' ? strchr(q, '}') : NULL;
			if (!z || (l = (size_t)(z - q - 1)) >= sizeof k) { way.p[n++] = *q++; continue; }
			memcpy(k, q + 1, l); k[l] = 0;
			q = z + 1;
			if (!js_text(js_get(js_get(e, "parameters"), k), v, sizeof v)) continue;
			l = strlen(v);
			if (n + l + 8 >= 2 * URL_MAX) break;
			memcpy(way.p + n, v, l); n += l;
			if (!strcmp(k, "path")) { while (n && way.p[n - 1] == '/') n--; strcpy(way.p + n, "{path}"); n += 6; }
		}
		way.p[n] = 0;
	}
	free(a);
	if (!strstr(way.p, "{path}") || strncmp(way.p, "https://", 8)) { free(way.p); way.p = NULL; return fail("GOG's address for the files is of a new kind"); }
	way.when = time(NULL);
	strcpy(way_to, ask);
	return 0;
}

struct piece {
	FILE *f;
	struct inflate *z;
	br_md5_context in, out;
	long n, told, *done, kb;        /* kb: of everything */
	long all;                       /* bytes of this part (the older kind) */
	int extra;                      /* only for GOG's own installer */
	int bad;                        /* 1: the disk, 2: not what it should be, 3: stopped */
	int (*tell)(long, long, const char *);
	const char *what;
};

/* A CompactFlash card takes nearly as long for 4 KB as for 128, so what comes from the network is collected. One file at a time. */
static FILE *open_big(const char *path, const char *how)
{
	static char room[128 * 1024];
	FILE *f = fopen(path, how);
	if (f) setvbuf(f, room, _IOFBF, sizeof room);
	return f;
}

static int p_out(void *ctx, const unsigned char *d, size_t l)
{
	struct piece *p = ctx;
	if (fwrite(d, 1, l, p->f) != l) { p->bad = 1; return -1; }
	br_md5_update(&p->out, d, l);
	p->n += (long)l;
	if (p->n - p->told >= 65536) {
		p->told = p->n;
		if (p->tell(*p->done + p->n / 1024, p->kb, p->what)) { p->bad = 3; return -1; }
	}
	return 0;
}

static int p_in(void *ctx, const unsigned char *d, size_t l)
{
	struct piece *p = ctx;
	int r;
	br_md5_update(&p->in, d, l);
	r = inflate_feed(p->z, d, l);
	if (r == INF_BAD) p->bad = 2;
	return r == INF_OK || r == INF_END ? 0 : -1;
}

static int is_md5(br_md5_context *c, const char *s)
{
	unsigned char b[16];
	char t[33];
	br_md5_out(c, b);
	for (int i = 0; i < 16; i++) sprintf(t + 2 * i, "%02x", b[i]);
	return !strcasecmp(t, s);
}

static int hex32(const char *s) { return strlen(s) == 32 && strspn(s, "0123456789abcdefABCDEF") == 32; }

static int gone;                         /* the last piece that failed isn't at GOG any more */
static int piece(const char *id, const char *chunk, struct piece *p, long at)   /* to the file, from there on */
{
	static struct fetch_result res;
	static char u[2 * URL_MAX];
	char packed[40], plain[40], *q;
	struct fetch_cb cb;
	struct fetch_opts o;
	if (!js_text(js_get(chunk, "compressedMd5"), packed, sizeof packed) || !hex32(packed) ||
	    !js_text(js_get(chunk, "md5"), plain, sizeof plain) || !hex32(plain)) return fail("GOG's list of files is of a new kind");
	gone = 0;
	for (int time_ = 0; time_ < 4; time_++) {
		int r;
		if (links(id, NULL)) return -1;
		q = strstr(way.p, "{path}");
		snprintf(u, sizeof u, "%.*s/%.2s/%.2s/%s%s", (int)(q - way.p), way.p, packed, packed + 2, packed, q + 6);
#ifdef TEST
		if (fake[0]) { static char v[2 * URL_MAX]; snprintf(v, sizeof v, "%s%s", fake, u + 8); strcpy(u, v); }
#endif
		if (fseek(p->f, at, SEEK_SET)) return fail("The disk can't be written");
		p->n = p->told = 0;
		p->bad = 0;
		br_md5_init(&p->in); br_md5_init(&p->out);
		if (!(p->z = inflate_new(INF_DEFLATE, p_out, p))) return fail("There is not enough memory");
		memset(&cb, 0, sizeof cb);
		memset(&o, 0, sizeof o);
		cb.ctx = p; cb.body = p_in;     /* (no reset: what is broken off is begun again here) */
		o.no_cookies = 1;
		o.secret = 1;
		r = fetch_ex(u, "GET", &o, &cb, &res);
		if (!r && !p->bad && inflate_finish(p->z) != INF_END && !p->bad) p->bad = 2;    /* (the end of it comes only now) */
		inflate_free(p->z);
		if (p->bad == 3) return fail("Stopped");
		if (p->bad == 1) return fail("The disk is full, or can't be written");
		if (!r && res.status == 200) {
			if (!p->bad && is_md5(&p->in, packed) && is_md5(&p->out, plain) && p->n == js_num(js_get(chunk, "size"))) return 0;
			fail("What GOG sent is damaged");
		} else if (!r) {
			fail("GOG says: error %d", res.status);
			gone = res.status == 404;
			way.when = 0;           /* the address may be too old */
		} else
			fail("%s", p->bad == 2 ? "What GOG sent is damaged" : res.error);
	}
	return -1;
}

static int not_needed(const char *p)    /* GOG's own: for its installer, its DOSBox and later Windows */
{
	const char *n = strrchr(p, '\\');
	size_t l;
	n = n ? n + 1 : p;
	l = strlen(n);
	return !strncasecmp(n, "unins0", 6) || (!strncasecmp(p, "DOSBOX\\", 7) && !(l > 5 && !strcasecmp(n + l - 5, ".conf"))) || !strncasecmp(p, "__support\\", 10) || !strncasecmp(p, "commonappdata\\", 14) ||
	       !strcasecmp(n, "GameuxInstallHelper.dll") || !strcasecmp(n, "webcache.zip") || !strcasecmp(p, "project.json") || !strcasecmp(n, "Support.ico") ||
	       (l > 4 && !strcasecmp(n + l - 4, ".lnk")) || (!strncasecmp(n, "goggame-", 8) && strcasecmp(n + l - 5, ".info") && strcasecmp(n + l - 7, ".script"));
}

static const char *place(char *p, const char *id)       /* where a file goes in the game's folder; NULL: nowhere */
{
	char *s = p;
	for (char *q = p; *q; q++) if (*q == '/') *q = '\\';
	while (*s == '\\') s++;
	if (!strncmp(s, id, strlen(id)) && s[strlen(id)] == '\\') s += strlen(id) + 1;     /* (so the older lists) */
	if (!strncasecmp(s, "app\\", 4) || !strncmp(s, "save\\", 5)) s += *s == 's' ? 5 : 4;    /* save: settings and saved games to begin with */        /* the same folder, for GOG's installer */
	for (char *q = s; *q; q++) {
		if (strchr(":*?\"<>|", *q)) return NULL;
		if (*q == '.' && q[1] == '.' && (q == s || q[-1] == '\\')) return NULL;       /* never out of it */
	}
	return *s && !not_needed(s) ? s : NULL;
}

static int folders(const char *path)    /* those above a file */
{
	char b[400];
	snprintf(b, sizeof b, "%s", path);
	for (char *q = b + 3; *q; q++)
		if (*q == SEP) { *q = 0; Dcreate(b); *q = SEP; }        /* (it may be there) */
	return 0;
}

static int one_file(const char *id, const char *item, const char *dir, struct piece *p, int fresh)
{
	char name[260], path[400], kind[24] = "";
	const char *to, *c;
	long all = 0, have = 0, at = 0;
	int r = 0;
	if (!js_text(js_get(item, "path"), name, sizeof name) || !(to = place(name, id))) return 0;
	if (snprintf(path, sizeof path, "%s%s", dir, to) >= (int)sizeof path) return fail("A name is too long");
	for (c = js_first(js_get(item, "chunks")); c; c = js_next(c)) all += js_num(js_get(c, "size"));
	for (char *q = path; SEP != '\\' && *q; q++) if (*q == '\\') *q = SEP;
	folders(path);
	if (js_text(js_get(item, "type"), kind, sizeof kind) && !strcmp(kind, "DepotDirectory")) {
		Dcreate(path);                  /* an empty folder, for saved games perhaps */
		return 0;
	}
	if (kind[0] && strcmp(kind, "DepotFile")) return 0;     /* a link */
	p->what = to;
	if (!fresh && (p->f = open_big(path, "r+b")) != NULL) { fseek(p->f, 0, SEEK_END); have = ftell(p->f); }
	else if (!(p->f = open_big(path, "w+b"))) return fail("This file can't be written:  %s", to);
	if (have > all) { fclose(p->f); if (!(p->f = open_big(path, "w+b"))) return fail("This file can't be written:  %s", to); have = 0; }
	for (c = js_first(js_get(item, "chunks")); c && !r; c = js_next(c)) {
		long l = js_num(js_get(c, "size"));
		if (have < at + l) r = piece(id, c, p, at);     /* whole pieces were checked when they came */
		at += l;
		*p->done += l / 1024;
		if (!r && p->tell(*p->done, p->kb, to)) r = fail("Stopped");
	}
	if (fclose(p->f) && !r) r = fail("The disk is full, or can't be written");
	if (r && gone && p->extra) { remove(path); r = 0; }     /* something for GOG's installer, which GOG itself has lost */
	return r;
}

/* The older kind: the files as they are, one behind the other in main.bin; the list says where, and the MD5 of each. */
#define PART (4L << 20)

static int r_in(void *ctx, const unsigned char *d, size_t l)
{
	struct piece *p = ctx;
	if ((long)l > p->all - p->n) { p->bad = 2; return -1; } /* more than was asked for: not the part, but all of it */
	if (fwrite(d, 1, l, p->f) != l) { p->bad = 1; return -1; }
	p->n += (long)l;
	if (p->n - p->told >= 65536) {
		p->told = p->n;
		if (p->tell(*p->done + p->n / 1024, p->kb, p->what)) { p->bad = 3; return -1; }
	}
	return 0;
}

static int part(const char *id, const char *build, struct piece *p, long from, long at, long l)
{
	static struct fetch_result res;
	static char u[2 * URL_MAX];
	char range[80], *q;
	struct fetch_cb cb;
	struct fetch_opts o;
	for (int time_ = 0; time_ < 4; time_++) {
		int r;
		if (links(id, build)) return -1;
		q = strstr(way.p, "{path}");
		snprintf(u, sizeof u, "%.*s/main.bin%s", (int)(q - way.p), way.p, q + 6);
#ifdef TEST
		if (fake[0]) { static char v[2 * URL_MAX]; snprintf(v, sizeof v, "%s%s", fake, u + 8); strcpy(u, v); }
#endif
		if (fseek(p->f, at, SEEK_SET)) return fail("The disk can't be written");
		p->n = p->told = 0;
		p->bad = 0;
		p->all = l;
		memset(&cb, 0, sizeof cb);
		memset(&o, 0, sizeof o);
		cb.ctx = p; cb.body = r_in;
		snprintf(range, sizeof range, "Range: bytes=%ld-%ld\r\n", from + at, from + at + l - 1);
		o.extra = range;
		o.no_cookies = 1;
		o.secret = 1;
		r = fetch_ex(u, "GET", &o, &cb, &res);
		if (p->bad == 3) return fail("Stopped");
		if (p->bad == 1) return fail("The disk is full, or can't be written");
		if (!r && (res.status == 206 || res.status == 200) && p->n == l) return 0;
		if (r && !p->bad) fail("%s", res.error);
		else if (res.status != 206 && res.status != 200) { fail("GOG says: error %d", res.status); way.when = 0; }
		else fail("What GOG sent is damaged");
	}
	return -1;
}

static int right(FILE *f, const char *md5)      /* the whole file */
{
	static unsigned char b[16384];
	br_md5_context c;
	size_t l;
	br_md5_init(&c);
	if (fseek(f, 0, SEEK_SET)) return 0;
	while ((l = fread(b, 1, sizeof b, f)) > 0) br_md5_update(&c, b, l);
	return is_md5(&c, md5);
}

static int old_file(const char *id, const char *build, const char *item, const char *dir, struct piece *p, int fresh)
{
	char name[260], path[400], md5[40];
	const char *to;
	long all = js_num(js_get(item, "size")), from = js_num(js_get(item, "offset")), have = 0, before = *p->done;
	int r = 0;
	if (!js_text(js_get(item, "path"), name, sizeof name) || !(to = place(name, id))) return 0;
	if (js_true(js_get(item, "directory"))) {
		snprintf(path, sizeof path, "%s%s", dir, to);
		for (char *q = path; SEP != '\\' && *q; q++) if (*q == '\\') *q = SEP;
		folders(path);
		Dcreate(path);
		return 0;
	}
	if (!js_text(js_get(item, "hash"), md5, sizeof md5) || !hex32(md5) || all < 0 || from < 0) return fail("GOG's list of files is of a new kind");
	if (snprintf(path, sizeof path, "%s%s", dir, to) >= (int)sizeof path) return fail("A name is too long");
	for (char *q = path; SEP != '\\' && *q; q++) if (*q == '\\') *q = SEP;
	folders(path);
	p->what = to;
	for (int time_ = 0; ; time_++) {
		if (!fresh && !time_ && (p->f = open_big(path, "r+b")) != NULL) { fseek(p->f, 0, SEEK_END); have = ftell(p->f); }
		else have = 0, p->f = open_big(path, "w+b");
		if (!p->f) return fail("This file can't be written:  %s", to);
		*p->done = before + have / 1024;
		while (!r && have < all) {
			long l = all - have > PART ? PART : all - have;
			r = part(id, build, p, from, have, l);
			have += l;
			*p->done = before + have / 1024;
		}
		if (!r && all && (have != all || !right(p->f, md5))) r = 1;
		if (fclose(p->f) && !r) r = fail("The disk is full, or can't be written");
		if (r != 1) break;
		fail("What GOG sent is damaged");
		if (time_ == 2) return -1;
		r = 0;                          /* once more, from its beginning */
	}
	if (!r && p->tell(*p->done, p->kb, to)) r = fail("Stopped");
	return r;
}

static int english(const char *depot)
{
	char l[20];
	const char *e = js_first(js_get(depot, "languages"));
	if (!e) return 1;
	for (; e; e = js_next(e))
		if (js_text(e, l, sizeof l) && (!strcmp(l, "*") || !strncmp(l, "en", 2) || !strcmp(l, "English") || !strcmp(l, "Neutral"))) return 1;
	return 0;
}

int gog_fetch(const struct game *g, const char *dir, int (*tell)(long, long, const char *))
{
	char u[URL_MAX], b[64], ver[120], f[260], *a, *m, *d[40];
	int status, nd = 0, r = 0, fresh = 1, old, offline = -1;
	const char *e, *i;
	long all = 0, done = 0;
	size_t l;
	unsigned char *k;
	struct piece p;
	if (signed_in()) return -1;
	snprintf(u, sizeof u, "https://content-system.gog.com/products/%s/os/windows/builds?generation=2", g->id);
	if (!(a = get(u, 0, &status))) return -1;
	e = js_first(js_get(js_start(a), "items"));
	old = e && js_num(js_get(e, "generation")) == 1;
	if (!e || (!old && js_num(js_get(e, "generation")) != 2) || !js_text(js_get(e, "link"), u, sizeof u) || !js_text(js_get(e, "build_id"), b, sizeof b)) {
		free(a);
		return fail("GOG has this game only with an installer. That can't be fetched yet");
	}
	free(a);
	if (!(m = manifest(u))) return fail("GOG's list of files can't be read");
	if (old) {
		char base[URL_MAX], *q;
		strcpy(base, u);
		if ((q = strrchr(base, '/')) != NULL) *q = 0;
		js_text(js_get(js_get(js_start(m), "product"), "timestamp"), b, sizeof b);
		for (e = js_first(js_get(js_get(js_start(m), "product"), "depots")); e && nd < 40; e = js_next(e)) {
			int ours = 0;
			for (i = js_first(js_get(e, "gameIDs")); i; i = js_next(i)) ours |= js_text(i, f, sizeof f) && !strcmp(f, g->id);
			if (!ours || !english(e) || !js_text(js_get(e, "manifest"), f, sizeof f) || strchr(f, '/')) continue;
			if (snprintf(u, sizeof u, "%s/%s", base, f) >= (int)sizeof u || !(d[nd] = manifest(u))) { r = fail("GOG's list of files can't be read"); break; }
			nd++;
		}
	} else for (e = js_first(js_get(js_start(m), "depots")); e && nd < 40; e = js_next(e)) {
		if (!js_text(js_get(e, "productId"), f, sizeof f) || strcmp(f, g->id) || !english(e)) continue;
		if (!js_text(js_get(e, "manifest"), b, 40) || !hex32(b)) continue;
		snprintf(u, sizeof u, "https://cdn.gog.com/content-system/v2/meta/%.2s/%.2s/%s", b, b + 2, b);
		if (!(d[nd] = manifest(u))) { r = fail("GOG's list of files can't be read"); break; }
		nd++;
	}
	if (!old && !r && nd < 40 && js_text(js_get(js_get(js_start(m), "offlineDepot"), "manifest"), b, 40) && hex32(b)) {
		snprintf(u, sizeof u, "https://cdn.gog.com/content-system/v2/meta/%.2s/%.2s/%s", b, b + 2, b);
		if ((d[nd] = manifest(u)) != NULL) offline = nd++;      /* what else its own installer has */
	}
	if (!old) js_text(js_get(js_start(m), "buildId"), b, sizeof b);
	free(m);
	for (int n = 0; n < nd; n++)
		for (i = js_first(js_get(js_get(js_start(d[n]), "depot"), old ? "files" : "items")); i; i = js_next(i)) {
			char name[260];
			if (!js_text(js_get(i, "path"), name, sizeof name) || !place(name, g->id)) continue;
			if (old) all += js_num(js_get(i, "size")) / 1024;
			for (e = js_first(js_get(i, "chunks")); e; e = js_next(e)) all += js_num(js_get(e, "size")) / 1024;
		}
	if (!r && !nd) r = fail("There are no files in English");
	snprintf(ver, sizeof ver, "%s %s", g->id, b);
	snprintf(f, sizeof f, "%sGOG.VER", dir);
	folders(f);
	if ((k = os_read_file(f, &l)) != NULL) {        /* begun before, and still the same version? */
		fresh = strncmp((char *)k, ver, strlen(ver)) != 0;
		xfree(k);
	}
	if (!r && os_write_file(f, ver, strlen(ver), 0644)) r = fail("The folder %s can't be written", dir);
	memset(&p, 0, sizeof p);
	p.done = &done; p.kb = all; p.tell = tell;
	for (int n = 0; n < nd; n++) {
		p.extra = n == offline;
		for (i = js_first(js_get(js_get(js_start(d[n]), "depot"), old ? "files" : "items")); i && !r; i = js_next(i))
			r = old ? old_file(g->id, b, i, dir, &p, fresh) : one_file(g->id, i, dir, &p, fresh);
		free(d[n]);
	}
	if (!r) {
		strcat(ver, " ok");
		if (os_write_file(f, ver, strlen(ver), 0644)) r = fail("The folder %s can't be written", dir);
	}
	return r;
}

/* ---- the beginning and the end ------------------------------------------- */
int gog_init(const char *dir)
{
	static char home[220];
	static int done;
	char f[220];
	size_t l;
	unsigned char *k;
	if (done) return 0;
	snprintf(where, sizeof where, "%s", dir);
	snprintf(home, sizeof home, "MANX_HOME=%s", dir);
	l = strlen(home);
	if (home[l - 1] == '\\' && home[l - 2] != ':') home[l - 1] = 0;
	putenv(home);
#ifdef TEST
	snprintf(f, sizeof f, "%sTEST.SRV", dir);
	if ((k = os_read_file(f, &l)) != NULL) {
		snprintf(fake, sizeof fake, "%.*s", (int)strcspn((char *)k, "\r\n"), (char *)k);
		xfree(k);
	}
#endif
	snprintf(f, sizeof f, "%sSEED", dir);
	entropy_init(f);
	snprintf(f, sizeof f, "%sROOTS.PEM", dir);
	fetch_agent = "gem4x86";
	if (tls_init(f, NULL)
#ifdef TEST
	    && !fake[0]
#endif
	   ) return fail("The certificates are missing: ROOTS.PEM beside the program");
	if ((k = os_read_file(key_file(f, sizeof f), &l)) != NULL) {
		l = strcspn((char *)k, "\r\n");
		if (l < sizeof key) { memcpy(key, k, l); key[l] = 0; }
		xfree(k);
	}
	done = 1;
	return 0;
}

void gog_end(void)
{
	if (where[0]) {
		conn_close_all();
		entropy_save();
	}
	memset(token, 0, sizeof token);
	memset(key, 0, sizeof key);
}
