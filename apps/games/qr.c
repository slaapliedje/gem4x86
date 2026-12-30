/* QR codes (ISO/IEC 18004), versions 1 to 5 at level M, bytes only: enough for an address. */
#include <stdlib.h>
#include <string.h>
#include "qr.h"

static const struct { int data, ec, blocks; } ver[6] = { { 0, 0, 0 }, { 16, 10, 1 }, { 28, 16, 1 }, { 44, 26, 1 }, { 64, 18, 2 }, { 86, 24, 2 } };

static unsigned char mul(unsigned a, unsigned b)        /* in GF(256), 0x11D */
{
	unsigned r = 0;
	for (; b; b >>= 1) {
		if (b & 1) r ^= a;
		a = a << 1 ^ (a & 128 ? 0x11D : 0);
	}
	return (unsigned char)r;
}

static void correction(const unsigned char *d, int n, unsigned char *e, int ne) /* Reed and Solomon's */
{
	unsigned char g[32];
	unsigned root = 1;
	memset(g, 0, sizeof g);
	g[ne - 1] = 1;
	for (int i = 0; i < ne; i++, root = mul(root, 2))
		for (int j = 0; j < ne; j++)
			g[j] = (unsigned char)(mul(g[j], root) ^ (j + 1 < ne ? g[j + 1] : 0));
	memset(e, 0, (size_t)ne);
	for (int i = 0; i < n; i++) {
		unsigned f = d[i] ^ e[0];
		memmove(e, e + 1, (size_t)(ne - 1));
		e[ne - 1] = 0;
		for (int j = 0; j < ne; j++) e[j] ^= mul(g[j], f);
	}
}

static unsigned char fixed[QR_MAX][QR_MAX];             /* not data */

static void set(struct qr *q, int x, int y, int v)
{
	if (x < 0 || y < 0 || x >= q->size || y >= q->size) return;
	q->dark[y][x] = v != 0;
	fixed[y][x] = 1;
}

static void square(struct qr *q, int cx, int cy, int r) /* rings around a middle; r 4 is a finder, 2 an alignment pattern */
{
	for (int y = -r; y <= r; y++)
		for (int x = -r; x <= r; x++) {
			int d = abs(x) > abs(y) ? abs(x) : abs(y);
			set(q, cx + x, cy + y, r == 4 ? d != 2 && d != 4 : d != 1);
		}
}

static void format(struct qr *q, int mask)
{
	unsigned f = (unsigned)mask, r = f, s = (unsigned)q->size;      /* level M is 00 */
	for (int i = 0; i < 10; i++) r = r << 1 ^ (r >> 9) * 0x537;
	f = (f << 10 | r) ^ 0x5412;
	for (int i = 0; i < 15; i++) {
		int b = f >> i & 1;
		if (i < 6) set(q, 8, i, b); else if (i < 8) set(q, 8, i + 1, b); else if (i == 8) set(q, 7, 8, b); else set(q, 14 - i, 8, b);
		if (i < 8) set(q, (int)s - 1 - i, 8, b); else set(q, 8, (int)s - 15 + i, b);
	}
	set(q, 8, (int)s - 8, 1);
}

static int masked(int m, int x, int y)
{
	switch (m) {
	case 0: return (x + y) % 2 == 0;
	case 1: return y % 2 == 0;
	case 2: return x % 3 == 0;
	case 3: return (x + y) % 3 == 0;
	case 4: return (x / 3 + y / 2) % 2 == 0;
	case 5: return x * y % 2 + x * y % 3 == 0;
	case 6: return (x * y % 2 + x * y % 3) % 2 == 0;
	default: return ((x + y) % 2 + x * y % 3) % 2 == 0;
	}
}

static void turn(struct qr *q, int m)
{
	for (int y = 0; y < q->size; y++)
		for (int x = 0; x < q->size; x++)
			if (!fixed[y][x]) q->dark[y][x] ^= masked(m, x, y);
}

static long ugly(const struct qr *q)    /* what a reader finds hard */
{
	long p = 0, dark = 0;
	int n = q->size;
	for (int d = 0; d < 2; d++)
		for (int y = 0; y < n; y++) {
			int run = 0, last = -1;
			unsigned h = 0;
			for (int x = 0; x < n; x++) {
				int v = d ? q->dark[x][y] : q->dark[y][x];
				run = v == last ? run + 1 : 1;
				last = v;
				if (run == 5) p += 3; else if (run > 5) p++;
				h = (h << 1 | (unsigned)v) & 0x7FF;
				if (x >= 10 && (h == 0x05D || h == 0x5D0)) p += 40;
				if (!d) dark += v;
			}
		}
	for (int y = 1; y < n; y++)
		for (int x = 1; x < n; x++) {
			int v = q->dark[y][x];
			if (v == q->dark[y - 1][x] && v == q->dark[y][x - 1] && v == q->dark[y - 1][x - 1]) p += 3;
		}
	return p + labs(dark * 20 - (long)n * n * 10) / (n * n) * 10;
}

int qr_make(struct qr *q, const char *text)
{
	unsigned char d[90], all[140], e[2][32];
	int l = (int)strlen(text), v, n, nb, at = 0, k = 0, best = 0;
	long least = -1;
	for (v = 1; v <= 5 && l > ver[v].data - 2; v++) ;
	if (v > 5) return 0;
	memset(d, 0, sizeof d);
	d[0] = (unsigned char)(0x40 | l >> 4);                  /* bytes, so many */
	d[1] = (unsigned char)(l << 4);
	for (int i = 0; i < l; i++) {
		d[i + 1] |= (unsigned char)text[i] >> 4;
		d[i + 2] = (unsigned char)((unsigned char)text[i] << 4);
	}
	for (int i = l + 2, f = 0; i < ver[v].data; i++, f ^= 1) d[i] = f ? 0x11 : 0xEC;
	nb = ver[v].blocks; n = ver[v].data / nb;
	for (int b = 0; b < nb; b++) correction(d + b * n, n, e[b], ver[v].ec);
	for (int i = 0; i < n; i++) for (int b = 0; b < nb; b++) all[k++] = d[b * n + i];
	for (int i = 0; i < ver[v].ec; i++) for (int b = 0; b < nb; b++) all[k++] = e[b][i];

	memset(q, 0, sizeof *q);
	memset(fixed, 0, sizeof fixed);
	q->size = 17 + 4 * v;
	for (int i = 0; i < q->size; i++) { set(q, 6, i, i % 2 == 0); set(q, i, 6, i % 2 == 0); }
	square(q, 3, 3, 4); square(q, q->size - 4, 3, 4); square(q, 3, q->size - 4, 4);
	if (v > 1) square(q, q->size - 7, q->size - 7, 2);
	format(q, 0);
	for (int right = q->size - 1; right > 0; right -= 2) {  /* two columns at a time, up and down */
		if (right == 6) right = 5;
		for (int i = 0; i < q->size; i++)
			for (int j = 0; j < 2; j++) {
				int x = right - j, y = (right + 1) & 2 ? i : q->size - 1 - i;
				if (fixed[y][x]) continue;
				q->dark[y][x] = at < 8 * k ? all[at >> 3] >> (7 - (at & 7)) & 1 : 0;
				at++;
			}
	}
	for (int m = 0; m < 8; m++) {
		long p;
		turn(q, m); format(q, m);
		p = ugly(q);
		if (least < 0 || p < least) { least = p; best = m; }
		turn(q, m);
	}
	turn(q, best); format(q, best);
	return 1;
}
