/* For tests/ipx/seal.py: dos/seal.c on this PC. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../dos/seal.h"
typedef unsigned char B;
static size_t hex(B *b, const char *s) { size_t n = 0; for (; s[0] && s[1]; s += 2) { unsigned v; sscanf(s, "%2x", &v); b[n++] = (B)v; } return n; }
static void out(const B *b, size_t n) { while (n--) printf("%02x", *b++); }
int main(void)
{
	static char l[20000], a[5][8000]; static B k[64], no[32], m[4000], t[4000], o[4000], tag[16];
	while (fgets(l, sizeof l, stdin)) {
		memset(a, 0, sizeof a); sscanf(l, "%7999s %7999s %7999s %7999s %7999s", a[0], a[1], a[2], a[3], a[4]);
		if (!strcmp(a[0], "sha")) { size_t n = hex(t, a[1]); sha256(o, t, n); out(o, 32); }
		else if (!strcmp(a[0], "aead")) { hex(k, a[1]); hex(no, a[2]); size_t nm = hex(m, a[3] + 1), n = hex(t, a[4] + 1); aead(o, tag, t, n, m, nm, k, no, 0); out(o, n); out(tag, 16); B x[16]; aead(o, x, o, n, m, nm, k, no, 1); printf(" %d", !memcmp(o, t, n) && !memcmp(x, tag, 16)); }
		else if (!strcmp(a[0], "invite")) { struct invite v, w; hex((B *)&v, a[1]); char s[40]; invite_write(s, &v); int bad = 0; if (!invite_read(&w, s) || memcmp(&v, &w, sizeof v)) bad = 1; int wrong = 0;
			for (int i = 0; i < INVITE_LEN; i++) if (s[i] != '-') { char c = s[i]; s[i] = c == 'A' ? 'B' : 'A'; wrong += invite_read(&w, s); s[i] = c; } printf("%s %d %d", s, bad, wrong); }
		else if (!strcmp(a[0], "packets")) {
			B sec[8] = "secret!", ia[8] = "sideAAA", ib[8] = "sideBBB", id[8], p[100][200], q[300]; struct sealer s; struct opener r, r2; size_t n[100]; int ok = 1;
			seal_start(&s, sec, ia); open_start(&r, sec, ia); open_start(&r2, sec, ib);
			for (int i = 0; i < 100; i++) { char b[60]; int c = sprintf(b, "packet number %d", i); n[i] = seal(&s, p[i], b, (size_t)c); }
			ok &= seal_id(p[0], n[0], id) && !memcmp(id, ia, 8) && !seal_id((B *)"G4I0aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", 40, id);
			ok &= seal_open(&r2, q, p[0], n[0]) < 0;                        /* another side's */
			for (size_t i = 0; i < n[0]; i++) { p[0][i] ^= 4; ok &= seal_open(&r, q, p[0], n[0]) < 0; p[0][i] ^= 4; }       /* any bit */
			ok &= seal_open(&r, q, p[0], n[0] - 1) < 0;
			ok &= seal_open(&r, q, p[0], n[0]) == 15 && !memcmp(q, "packet number 0", 15) && seal_open(&r, q, p[0], n[0]) < 0;     /* once */
			ok &= seal_open(&r, q, p[5], n[5]) > 0 && seal_open(&r, q, p[3], n[3]) > 0 && seal_open(&r, q, p[3], n[3]) < 0 && seal_open(&r, q, p[4], n[4]) > 0 && seal_open(&r, q, p[5], n[5]) < 0;
			ok &= seal_open(&r, q, p[90], n[90]) > 0 && seal_open(&r, q, p[10], n[10]) < 0 && seal_open(&r, q, p[27], n[27]) > 0 && seal_open(&r, q, p[27], n[27]) < 0 && seal_open(&r, q, p[26], n[26]) < 0 && seal_open(&r, q, p[99], n[99]) > 0;
			printf("%d", ok);
		}
		printf("\n"); fflush(stdout);
	}
	return 0;
}
