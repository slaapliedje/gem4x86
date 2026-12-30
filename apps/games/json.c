/* JSON, read where it stands, see json.h. What is broken ends as "not there", never beyond the text's end. */
#include <stdlib.h>
#include <string.h>
#include "json.h"

static const char *ws(const char *p) { while (*p == ' ' || *p == '\n' || *p == '\r' || *p == '\t') p++; return p; }

static const char *skip(const char *p)          /* behind the value; NULL: broken */
{
	int depth = 0;
	do {
		p = ws(p);
		if (*p == '"') {
			for (p++; *p && *p != '"'; p++)
				if (*p == '\\' && !*++p) return NULL;
			if (!*p++) return NULL;
		} else if (*p == '{' || *p == '[') { depth++; p++; }
		else if (*p == '}' || *p == ']') { if (!depth--) return NULL; p++; }
		else if (*p == ',' || *p == ':') { if (!depth) return NULL; p++; }
		else if (!*p) return NULL;
		else while (*p && !strchr(",:]}[{\" \n\r\t", *p)) p++;
	} while (depth);
	return ws(p);
}

const char *js_start(const char *t) { return ws(t); }

const char *js_get(const char *o, const char *key)
{
	size_t l = strlen(key);
	if (!o || *o != '{') return NULL;
	for (o = ws(o + 1); *o == '"'; o = ws(o + 1)) {
		int here = !strncmp(o + 1, key, l) && o[l + 1] == '"';
		if (!(o = skip(o)) || *o != ':') return NULL;
		o = ws(o + 1);
		if (here) return *o ? o : NULL;
		if (!(o = skip(o)) || *o != ',') return NULL;
	}
	return NULL;
}

const char *js_first(const char *a)
{
	if (!a || *a != '[') return NULL;
	a = ws(a + 1);
	return *a && *a != ']' ? a : NULL;
}

const char *js_next(const char *e)
{
	if (!e || !(e = skip(e)) || *e != ',') return NULL;
	e = ws(e + 1);
	return *e ? e : NULL;
}

static const char *plain(unsigned u, char *one) /* this sign with a PC's keys; "": left out */
{
	static const char base[] = "AAAAAAACEEEEIIIIDNOOOOOxOUUUUYTsaaaaaaaceeeeiiiidnooooo/ouuuuyty";
	one[0] = one[1] = 0;
	if (u < 128) { if (u >= ' ') one[0] = (char)u; }
	else if (u >= 0xC0 && u < 0x100) one[0] = base[u - 0xC0];
	else if (u == 0x2018 || u == 0x2019) one[0] = '\'';
	else if (u == 0x201C || u == 0x201D) one[0] = '"';
	else if (u == 0x2013 || u == 0x2014) one[0] = '-';
	else if (u == 0xA0) one[0] = ' ';
	else if (u == 0x152 || u == 0x153) return "oe";
	else if (u == 0x2026) return "...";
	return one;
}

static unsigned hex4(const char *p)
{
	char b[5] = "";
	for (int i = 0; i < 4 && p[i]; i++) b[i] = p[i];
	return (unsigned)strtoul(b, NULL, 16);
}

int js_text(const char *v, char *b, int size)
{
	int n = 0;
	if (!v || size < 1) return 0;
	b[0] = 0;
	if (*v != '"') {
		if (*v != '-' && (*v < '0' || *v > '9')) return 0;
		for (; n < size - 1 && *v && strchr("-+.eE0123456789", *v); v++) b[n++] = *v;
		b[n] = 0;
		return 1;
	}
	for (v++; *v && *v != '"'; ) {
		unsigned u = (unsigned char)*v++;
		char one[2];
		const char *s;
		if (u == '\\') {
			if (!*v) break;
			u = (unsigned char)*v++;
			if (u == 'u') {
				u = hex4(v);
				for (int i = 0; i < 4 && *v && *v != '"'; i++) v++;
			} else if (u == 'n' || u == 't' || u == 'r') u = ' ';
			else if (u == 'b' || u == 'f') u = 0;
		} else if (u >= 0xC0) {
			int more = u >= 0xF0 ? 3 : u >= 0xE0 ? 2 : 1;
			for (u &= 0x3Fu >> more; more && (*v & 0xC0) == 0x80; more--) u = u << 6 | (unsigned)(*v++ & 0x3F);
		}
		for (s = plain(u, one); *s && n < size - 1; s++) b[n++] = *s;
	}
	b[n] = 0;
	return 1;
}

long js_num(const char *v)
{
	char b[24];
	return js_text(v, b, sizeof b) ? atol(b) : 0;
}

int js_true(const char *v) { return v && !strncmp(v, "true", 4); }
