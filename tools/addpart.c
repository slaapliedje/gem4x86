/* ADDPART.PRG: the free space behind the last partition of the first disk
 * becomes one FAT32 partition, type 0x0C, as mkfs.fat -F 32 -s 64 makes it.
 * Without a file ADDPART.GO beside it, it only reads and says what it would do.
 * What it did or found goes to ADDPART.TXT, the old first sector to MBR.BAK.
 * The file system is written first and read back, the partition entry last. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <osbind.h>

typedef unsigned char u8;
typedef unsigned long u32;
extern long __x86_trap13(long op, ...);
#define UNIT 2                          /* the first disk, with physical sectors */
#define PIECE 64                        /* sectors at a time */
static FILE *o;
static u8 mbr[512], was[512], s[512], *big, *chk;

static long io(int write, u32 at, long n, void *b)
{
	return __x86_trap13(4, 8L | (write ? 1 : 0), b, n, -1L, (long)UNIT, at);
}
static u32 le(const u8 *p, int n) { u32 v = 0; while (n--) v = v << 8 | p[n]; return v; }
static void put(u8 *p, u32 v, int n) { while (n--) { *p++ = (u8)v; v >>= 8; } }
static int say(int rc, const char *t) { fprintf(o, "%s\r\n", t); fclose(o); return rc; }

/* write and read back */
static int wr(u32 at, long n, const u8 *b)
{
	if (io(1, at, n, (void *)b) < 0) return 0;
	memset(chk, 0x5A, (size_t)n * 512);
	return io(0, at, n, chk) >= 0 && !memcmp(chk, b, (size_t)n * 512);
}

int main(void)
{
	u32 lo, hi, disk, start = 0, size, fat, clusters, i, data;
	int slot = -1, go, k;
	o = fopen("ADDPART.TXT", "wb");
	if (!o) return 1;
	big = calloc(PIECE, 512); chk = malloc(PIECE * 512);
	if (!big || !chk) return say(1, "no memory");
	k = (int)Fopen("ADDPART.GO", 0);
	if ((go = k >= 0)) Fclose((short)k);
	if (io(0, 0, 1, mbr) < 0 || mbr[510] != 0x55 || mbr[511] != 0xAA) return say(1, "no partition table");
	memcpy(was, mbr, 512);
	/* how large the disk is: the last sector that can be read */
	for (lo = 0, hi = 0xFFFFFFFFUL; hi - lo > 1; ) {
		u32 m = lo + (hi - lo) / 2;
		if (io(0, m, 1, s) >= 0) lo = m; else hi = m;
	}
	disk = lo + 1;
	for (k = 0; k < 4; k++) {
		u8 *e = mbr + 446 + 16 * k;
		u32 a = le(e + 8, 4), n = le(e + 12, 4);
		fprintf(o, "%d: type %02x, %lu sectors at %lu\r\n", k + 1, e[4], n, a);
		if (!e[4]) {
			if (slot < 0) slot = k;
			if (a || n) return say(1, "an unused entry that is not empty: nothing done");
		} else {
			if (slot >= 0) return say(1, "a used entry after an unused one: nothing done");
			if (!n || a + n < a || a + n > disk || a < start) return say(1, "a partition I don't understand: nothing done");
			start = a + n;
		}
	}
	if (slot < 1) return say(1, "no free entry, or an empty table: nothing done");
	start = (start + 2047) & ~2047UL;
	size = disk > start ? disk - start : 0;
	fprintf(o, "disk: %lu sectors, %lu MB\r\nnew: entry %d, %lu sectors at %lu, %lu MB\r\n", disk, disk / 2048, slot + 1,
	        size, start, size / 2048);
	if (size < 2UL * 1024 * 2048) return say(1, "less than 2 GB free: nothing done");
	/* as mkfs.fat: 32 reserved sectors, rounded up to a cluster, two FATs of whole clusters' worth */
	{
		u32 spc = 64, res = 64, fatdata = size - res;
		clusters = (u32)(((unsigned long long)fatdata * 512 + 2 * 8) / ((unsigned long long)spc * 512 + 2 * 4));
		fat = ((clusters + 2) * 4 + 511) / 512;
		fat = (fat + spc - 1) / spc * spc;
		clusters = (fatdata - 2 * fat) / spc;
		data = res + 2 * fat;
		memset(s, 0, 512);
		memcpy(s, "\xEB\x58\x90TOSX86  ", 11);
		put(s + 11, 512, 2); s[13] = (u8)spc; put(s + 14, res, 2); s[16] = 2; s[21] = 0xF8;
		put(s + 24, 63, 2); put(s + 26, 255, 2); put(s + 28, start, 4); put(s + 32, size, 4);
		put(s + 36, fat, 4); put(s + 44, 2, 4); put(s + 48, 1, 2); put(s + 50, 6, 2);
		s[64] = 0x80; s[66] = 0x29; put(s + 67, 0x20261225UL, 4); memcpy(s + 71, "TOSX_E     FAT32   ", 19);
		s[90] = 0xF4; s[91] = 0xEB; s[92] = 0xFD;       /* no system here: halt */
		s[510] = 0x55; s[511] = 0xAA;
	}
	fprintf(o, "FAT32: %lu clusters of 32 KB, FATs of %lu sectors, data from %lu\r\n", clusters, fat, data);
	if (!go) return say(0, "only looked: nothing written");

	k = (int)Fcreate("MBR.BAK", 0);
	if (k < 0 || Fwrite((short)k, 512L, was) != 512) return say(1, "can't keep the old first sector: nothing done");
	Fclose((short)k);
	for (i = 0; i < data + 64; i += PIECE)          /* reserved, both FATs, the root's cluster: zeros */
		if (!wr(start + i, PIECE, big)) return say(1, "writing zeros failed: the partition table is as it was");
	memcpy(big, s, 512);
	memcpy(big + 6 * 512, s, 512);
	put(big + 512, 0x41615252UL, 4); put(big + 512 + 484, 0x61417272UL, 4);
	put(big + 512 + 488, 0xFFFFFFFFUL, 4); put(big + 512 + 492, 0xFFFFFFFFUL, 4); put(big + 512 + 510, 0xAA55, 2);
	memcpy(big + 7 * 512, big + 512, 512);
	if (!wr(start, PIECE, big)) return say(1, "the boot sector failed: the partition table is as it was");
	memset(big, 0, PIECE * 512);
	put(big, 0x0FFFFFF8UL, 4); put(big + 4, 0x0FFFFFFFUL, 4); put(big + 8, 0x0FFFFFFFUL, 4);
	if (!wr(start + 64, PIECE, big) || !wr(start + 64 + fat, PIECE, big))
		return say(1, "the FATs failed: the partition table is as it was");
	memset(big, 0, PIECE * 512);
	memcpy(big, "TOSX_E     \x08", 12);
	if (!wr(start + data, PIECE, big)) return say(1, "the root failed: the partition table is as it was");

	{       /* now it exists: 16 bytes of the first sector */
		u8 *e = mbr + 446 + 16 * slot;
		e[1] = 0xFE; e[2] = 0xFF; e[3] = 0xFF; e[4] = 0x0C; e[5] = 0xFE; e[6] = 0xFF; e[7] = 0xFF;
		put(e + 8, start, 4); put(e + 12, size, 4);
	}
	if (io(0, 0, 1, s) < 0 || memcmp(s, was, 512)) return say(1, "the first sector changed meanwhile: nothing done to it");
	if (!wr(0, 1, mbr)) {
		k = wr(0, 1, was);
		return say(1, k ? "the first sector failed: put back" : "THE FIRST SECTOR FAILED, and so did putting it back");
	}
	return say(0, "done: restart, and it is there");
}
