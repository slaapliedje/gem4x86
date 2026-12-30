/* apps/games/json.c: what is right, and that nothing cut short or spoiled makes it read outside */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../apps/games/json.h"
static const char t[] = " {\"a\" : [1, {\"x\":\"}]\\\"\"}, [2,[3]], \"b\\u00e9\\u2122\\u2019s \xc3\x89 \xe2\x80\x94\"], \"n\":-5, \"s\":\"15\",\"t\":true,\"e\":[], \"o\":{\"k\":{\"id\":7}}, \"z\":null}";
static int walk(const char *s) { char b[8]; int n = 0; for (const char *k = "a\0n\0s\0t\0o\0z"; n < 6; k += 2, n++) { const char *v = js_get(js_start(s), k); js_text(v, b, sizeof b); js_num(v); js_true(v); for (const char *e = js_first(v); e; e = js_next(e)) js_text(js_get(e, "x"), b, sizeof b); } return n; }
#define OK(c) do { if (!(c)) { printf("line %d\n", __LINE__); return 1; } } while (0)
int main(void)
{
	const char *r = js_start(t), *a = js_get(r, "a"); char b[40];
	OK(js_num(js_first(a)) == 1); a = js_next(js_first(a)); OK(js_text(js_get(a, "x"), b, 40) && !strcmp(b, "}]\""));
	a = js_next(js_next(a)); OK(js_text(a, b, 40) && !strcmp(b, "be's E -")); OK(!js_next(a)); OK(js_text(a, b, 4) && !strcmp(b, "be'"));
	OK(js_num(js_get(r, "n")) == -5 && js_num(js_get(r, "s")) == 15 && js_true(js_get(r, "t")) && !js_true(js_get(r, "n")));
	OK(!js_first(js_get(r, "e")) && js_num(js_get(js_get(js_get(r, "o"), "k"), "id")) == 7 && !js_get(r, "id") && js_get(r, "z") && !js_text(js_get(r, "z"), b, 40));
	srand(1);
	for (int i = 0; i < 200000; i++) {      /* each in memory of its own, so that a step outside is seen */
		int l = i < (int)sizeof t ? i : rand() % (int)sizeof t; char *s = malloc((size_t)l + 1);
		memcpy(s, t, (size_t)l); s[l] = 0;
		if (i >= (int)sizeof t) for (int k = 0; k < 3 && l; k++) s[rand() % l] = "{}[]\",:\\u1x"[rand() % 11];
		walk(s); free(s);
	}
	return 0;
}
