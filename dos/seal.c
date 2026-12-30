/* Games over the internet: everything that goes over it is sealed with ChaCha20 and Poly1305 (RFC 8439), under a key
 * from the 8 random bytes in the invitation. DOSBox's format has nothing of the kind.
 * A packet: "G4I1", the sender's random number (8), a counter (8), the contents, 16 bytes of seal over all of it.
 * Each sender has a key of its own, SHA-256 of both numbers, so that no counter is ever used twice with one key; a new
 * invitation is made for each game, so nothing recorded in one is any good in another. */
#include <string.h>
#include "seal.h"
typedef unsigned int u32;
typedef unsigned char u8;
typedef unsigned long long u64;

static u32 r32(const u8 *p) { return p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24; }
static void w32(u8 *p, u32 v) { p[0] = (u8)v; p[1] = (u8)(v >> 8); p[2] = (u8)(v >> 16); p[3] = (u8)(v >> 24); }
#define ROL(x, n) ((x) << (n) | (x) >> (32 - (n)))

/* ---- SHA-256 ---------------------------------------------------------------------------------------- */

static const u32 K[64] = {
	0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3,
	0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
	0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13,
	0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
	0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208,
	0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2 };

static void sha_block(u32 *h, const u8 *p)
{
	u32 w[64], s[8];
	for (int i = 0; i < 16; i++) w[i] = (u32)p[4 * i] << 24 | (u32)p[4 * i + 1] << 16 | (u32)p[4 * i + 2] << 8 | p[4 * i + 3];
	for (int i = 16; i < 64; i++) {
		u32 a = w[i - 15], b = w[i - 2];
		w[i] = w[i - 16] + (ROL(a, 25) ^ ROL(a, 14) ^ a >> 3) + w[i - 7] + (ROL(b, 15) ^ ROL(b, 13) ^ b >> 10);
	}
	memcpy(s, h, sizeof s);
	for (int i = 0; i < 64; i++) {
		u32 t = s[7] + (ROL(s[4], 26) ^ ROL(s[4], 21) ^ ROL(s[4], 7)) + ((s[4] & s[5]) ^ (~s[4] & s[6])) + K[i] + w[i];
		u32 v = (ROL(s[0], 30) ^ ROL(s[0], 19) ^ ROL(s[0], 10)) + ((s[0] & s[1]) ^ (s[0] & s[2]) ^ (s[1] & s[2]));
		memmove(s + 1, s, 7 * sizeof *s);
		s[4] += t;
		s[0] = t + v;
	}
	for (int i = 0; i < 8; i++) h[i] += s[i];
}

void sha256(u8 out[32], const void *data, size_t n)
{
	u32 h[8] = { 0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19 };
	const u8 *p = data;
	size_t left = n;
	u8 b[128];
	for (; left >= 64; left -= 64, p += 64) sha_block(h, p);
	memset(b, 0, sizeof b);
	memcpy(b, p, left);
	b[left] = 0x80;
	size_t end = left < 56 ? 64 : 128;
	for (int i = 0; i < 4; i++) b[end - 1 - (size_t)i] = (u8)(n * 8 >> 8 * i);
	sha_block(h, b);
	if (end == 128) sha_block(h, b + 64);
	for (int i = 0; i < 32; i++) out[i] = (u8)(h[i / 4] >> (24 - 8 * (i % 4)));
}

/* ---- ChaCha20 and Poly1305 -------------------------------------------------------------------------- */

static void chacha(u8 out[64], const u8 *key, const u8 *nonce, u32 count)
{
	u32 s[16] = { 0x61707865, 0x3320646e, 0x79622d32, 0x6b206574 }, x[16];
	for (int i = 0; i < 8; i++) s[4 + i] = r32(key + 4 * i);
	s[12] = count;
	for (int i = 0; i < 3; i++) s[13 + i] = r32(nonce + 4 * i);
	memcpy(x, s, sizeof x);
#define QR(a, b, c, d) a += b; d ^= a; d = ROL(d, 16); c += d; b ^= c; b = ROL(b, 12); a += b; d ^= a; d = ROL(d, 8); c += d; b ^= c; b = ROL(b, 7)
	for (int i = 0; i < 10; i++) {
		QR(x[0], x[4], x[8], x[12]); QR(x[1], x[5], x[9], x[13]); QR(x[2], x[6], x[10], x[14]); QR(x[3], x[7], x[11], x[15]);
		QR(x[0], x[5], x[10], x[15]); QR(x[1], x[6], x[11], x[12]); QR(x[2], x[7], x[8], x[13]); QR(x[3], x[4], x[9], x[14]);
	}
	for (int i = 0; i < 16; i++) w32(out + 4 * i, x[i] + s[i]);
}

struct poly { u32 r[5], h[5], pad[4]; };

static void poly_block(struct poly *q, const u8 *p)     /* 16 bytes; all are full ones here (RFC 8439, 2.8) */
{
	u32 *h = q->h, *r = q->r;
	u64 d[5], c;
	h[0] += r32(p) & 0x3ffffff;
	h[1] += r32(p + 3) >> 2 & 0x3ffffff;
	h[2] += r32(p + 6) >> 4 & 0x3ffffff;
	h[3] += r32(p + 9) >> 6 & 0x3ffffff;
	h[4] += r32(p + 12) >> 8 | 1u << 24;
	for (int i = 0; i < 5; i++) {
		d[i] = 0;
		for (int j = 0; j < 5; j++) d[i] += (u64)h[j] * (j <= i ? r[i - j] : 5 * r[5 + i - j]);
	}
	c = 0;
	for (int i = 0; i < 5; i++) { d[i] += c; h[i] = (u32)d[i] & 0x3ffffff; c = d[i] >> 26; }
	c = h[0] + c * 5;
	h[0] = (u32)c & 0x3ffffff;
	h[1] += (u32)(c >> 26);
}

static void poly_add(struct poly *q, const u8 *p, size_t n)      /* filled up with zeros */
{
	u8 b[16];
	for (; n >= 16; n -= 16, p += 16) poly_block(q, p);
	if (!n) return;
	memset(b, 0, sizeof b);
	memcpy(b, p, n);
	poly_block(q, b);
}

static void poly_end(struct poly *q, u8 tag[16])
{
	u32 *h = q->h, g[5], c = 0, m;
	u64 f = 0;
	for (int k = 0; k < 2; k++) {
		c = 0;
		for (int i = 0; i < 5; i++) { h[i] += c; c = h[i] >> 26; h[i] &= 0x3ffffff; }
		h[0] += c * 5;
	}
	c = 5;                                  /* h - (2^130 - 5), if that isn't negative */
	for (int i = 0; i < 5; i++) { g[i] = h[i] + c; c = g[i] >> 26; g[i] &= 0x3ffffff; }
	m = 0 - c;
	for (int i = 0; i < 5; i++) h[i] = (h[i] & ~m) | (g[i] & m);
	u32 w[4] = { h[0] | h[1] << 26, h[1] >> 6 | h[2] << 20, h[2] >> 12 | h[3] << 14, h[3] >> 18 | h[4] << 8 };
	for (int i = 0; i < 4; i++) { f += (u64)w[i] + q->pad[i]; w32(tag + 4 * i, (u32)f); f >>= 32; }
}

/* out and p may be the same. opening: p is the sealed text; tag is what it should be, for the caller to compare */
void aead(u8 *out, u8 tag[16], const void *data, size_t n, const void *more, size_t nmore, const u8 key[32], const u8 nonce[12], int opening)
{
	struct poly q;
	const u8 *p = data;
	u8 b[64], len[16];
	memset(&q, 0, sizeof q);
	chacha(b, key, nonce, 0);
	q.r[0] = r32(b) & 0x3ffffff;
	q.r[1] = r32(b + 3) >> 2 & 0x3ffff03;
	q.r[2] = r32(b + 6) >> 4 & 0x3ffc0ff;
	q.r[3] = r32(b + 9) >> 6 & 0x3f03fff;
	q.r[4] = r32(b + 12) >> 8 & 0x00fffff;
	for (int i = 0; i < 4; i++) q.pad[i] = r32(b + 16 + 4 * i);
	poly_add(&q, more, nmore);
	if (opening) poly_add(&q, p, n);
	for (size_t i = 0; i < n; i++) {
		if (!(i & 63)) chacha(b, key, nonce, (u32)(i / 64) + 1);
		out[i] = p[i] ^ b[i & 63];
	}
	if (!opening) poly_add(&q, out, n);
	memset(len, 0, sizeof len);
	w32(len, (u32)nmore);
	w32(len + 8, (u32)n);
	poly_block(&q, len);
	poly_end(&q, tag);
}

/* ---- packets ---------------------------------------------------------------------------------------- */

static void side_key(u8 key[32], const u8 *secret, const u8 *id)
{
	u8 b[32] = "gem4x86 IPX one";
	memcpy(b + 16, secret, 8);
	memcpy(b + 24, id, 8);
	sha256(key, b, sizeof b);
}

void seal_start(struct sealer *s, const u8 secret[8], const u8 id[8])
{
	memset(s, 0, sizeof *s);
	memcpy(s->id, id, 8);
	side_key(s->key, secret, id);
}

void open_start(struct opener *o, const u8 secret[8], const u8 id[8])
{
	memset(o, 0, sizeof *o);
	memcpy(o->id, id, 8);
	side_key(o->key, secret, id);
}

size_t seal(struct sealer *s, u8 *out, const void *p, size_t n)
{
	u8 nonce[12] = { 0 };
	if (!++s->n[0]) s->n[1]++;
	memcpy(out, "G4I1", 4);
	memcpy(out + 4, s->id, 8);
	w32(out + 12, s->n[0]);
	w32(out + 16, s->n[1]);
	memcpy(nonce + 4, out + 12, 8);
	aead(out + 20, out + 20 + n, p, n, out, 20, s->key, nonce, 0);
	return n + SEAL_MORE;
}

int seal_id(const u8 *p, size_t n, u8 id[8])
{
	if (n < SEAL_MORE || memcmp(p, "G4I1", 4)) return 0;
	memcpy(id, p + 4, 8);
	return 1;
}

long seal_open(struct opener *o, void *out, const u8 *p, size_t n)
{
	u8 nonce[12] = { 0 }, tag[16], wrong = 0;
	if (n < SEAL_MORE || memcmp(p, "G4I1", 4) || memcmp(p + 4, o->id, 8)) return -1;
	u64 c = r32(p + 12) | (u64)r32(p + 16) << 32, top = o->top[0] | (u64)o->top[1] << 32, seen = o->seen[0] | (u64)o->seen[1] << 32;
	if (!c || (c <= top && (top - c > 63 || (seen >> (top - c) & 1)))) return -1;   /* the last 64 may come in any order, once */
	memcpy(nonce + 4, p + 12, 8);
	n -= SEAL_MORE;
	aead(out, tag, p + 20, n, p, 20, o->key, nonce, 1);
	for (int i = 0; i < 16; i++) wrong |= tag[i] ^ p[20 + n + (size_t)i];
	if (wrong) { memset(out, 0, n); return -1; }
	if (c > top) {
		seen = c - top > 63 ? 1 : seen << (c - top) | 1;
		o->top[0] = (u32)c; o->top[1] = (u32)(c >> 32);
	} else
		seen |= 1ull << (top - c);
	o->seen[0] = (u32)seen; o->seen[1] = (u32)(seen >> 32);
	return (long)n;
}

/* ---- the invitation: 15 bytes, five bits a letter ----------------------------------------------------- */

static const char sign[33] = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789";       /* none that look alike */

static u8 check(const u8 *b) { u8 h[32]; sha256(h, b, 14); return h[0]; }

void invite_write(char *s, const struct invite *v)
{
	u8 b[15];
	memcpy(b, v->ip, 4); memcpy(b + 4, v->port, 2); memcpy(b + 6, v->secret, 8);
	b[14] = check(b);
	for (int i = 0; i < 24; i++) {
		int at = i * 5;
		u32 w = (u32)b[at / 8] << 8 | (at / 8 < 14 ? b[at / 8 + 1] : 0);
		if (i && !(i & 3)) *s++ = '-';
		*s++ = sign[w >> (11 - at % 8) & 31];
	}
	*s = 0;
}

int invite_read(struct invite *v, const char *s)
{
	u8 b[16] = { 0 };
	int n = 0;
	for (; *s; s++) {
		const char *q;
		char c = *s >= 'a' && *s <= 'z' ? (char)(*s - 32) : *s;
		if (c == '-' || c == ' ') continue;
		if (n == 24 || !(q = strchr(sign, c))) return 0;
		int at = n++ * 5;
		u32 w = (u32)(q - sign) << (11 - at % 8);
		b[at / 8] |= (u8)(w >> 8);
		b[at / 8 + 1] |= (u8)w;
	}
	if (n != 24 || check(b) != b[14]) return 0;
	memcpy(v->ip, b, 4); memcpy(v->port, b + 4, 2); memcpy(v->secret, b + 6, 8);
	return 1;
}
