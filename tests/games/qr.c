/* a QR code as a PBM picture: qr TEXT > x.pbm */
#include <stdio.h>
#include "../../apps/games/qr.h"
int main(int c, char **v)
{
	static struct qr q; int n;
	if (c < 2 || !qr_make(&q, v[1])) return 1;
	n = (q.size + 8) * 4; printf("P1\n%d %d\n", n, n);
	for (int y = 0; y < n; y++) { for (int x = 0; x < n; x++) { int a = x / 4 - 4, b = y / 4 - 4; putchar(a >= 0 && b >= 0 && a < q.size && b < q.size && q.dark[b][a] ? '1' : '0'); } putchar('\n'); }
	return 0;
}
