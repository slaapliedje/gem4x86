/* GPUSLOW.EFI and GPUFAST.EFI: with which graphics chip a MacBook Pro with two of them starts. That is a
 * setting of Apple's firmware, the variable gpu-power-prefs (known from github.com/0xbb/gpu-switch, which was
 * tested on the MacBook Pro 5,2 among others). Shows what it was and is, and starts the computer again.
 * Option, Command, P and R held down at the start put all such settings back.
 *
 * clang --target=x86_64-unknown-windows -ffreestanding -fno-stack-protector -mno-red-zone -DSLOW=1 -nostdlib
 *       -fuse-ld=lld -Wl,-entry:efi_main -Wl,-subsystem:efi_application -o GPUSLOW.EFI gpu.c */
typedef unsigned long long u64;
typedef unsigned int u32;
typedef unsigned short c16;
typedef unsigned char u8;
#define AT(p, o, T) (*(T *)((u8 *)(p) + (o)))

struct guid { u32 a; c16 b, c; u8 d[8]; };
typedef u64 (*out_fn)(void *self, const c16 *s);
typedef u64 (*get_fn)(const c16 *name, const struct guid *g, u32 *attr, u64 *size, void *data);
typedef u64 (*set_fn)(const c16 *name, const struct guid *g, u32 attr, u64 size, const void *data);
typedef void (*reset_fn)(u32 type, u64 status, u64 size, void *data);
typedef u64 (*stall_fn)(u64 us);

static void *con;
static void say(const c16 *s) { AT(con, 8, out_fn)(con, s); }
static void hex(u64 v, int n)
{
	c16 b[20];
	int i;
	for (i = 0; i < n; i++)
		b[i] = L"0123456789ABCDEF"[v >> 4 * (n - 1 - i) & 15];
	b[n] = 0;
	say(b);
}

u64 efi_main(void *image, void *sys)
{
	static const struct guid g = { 0xfa4ce28d, 0xb62f, 0x4c99, { 0x9c, 0xc3, 0x68, 0x15, 0x68, 0x6e, 0x30, 0xf9 } };
	static const c16 name[] = L"gpu-power-prefs";
	void *rt = AT(sys, 88, void *), *bs = AT(sys, 96, void *);
	u8 v[4] = { SLOW, 0, 0, 0 }, old[16] = { 0 }, now[16] = { 0 };
	u32 attr = 0;
	u64 size = sizeof old, r;
	(void)image;
	con = AT(sys, 64, void *);
	say(L"\r\nGraphics chip for the next starts: ");
	say(SLOW ? L"the slow one, built in\r\n" : L"the fast one\r\n");
	r = AT(rt, 72, get_fn)(name, &g, &attr, &size, old);
	say(L"the setting was: ");
	if (r)
		say(L"none");
	else
		hex(old[0], 2);
	r = AT(rt, 88, set_fn)(name, &g, 7, 4, v);
	size = sizeof now;
	if (!r)
		r = AT(rt, 72, get_fn)(name, &g, &attr, &size, now);
	say(L", and is: ");
	if (r || size != 4 || now[0] != SLOW) {
		say(L"NOT CHANGED, error ");
		hex(r, 16);
		say(L"\r\nBack to the menu in ten seconds.\r\n");
		AT(bs, 248, stall_fn)(10000000);
		return r;
	}
	hex(now[0], 2);
	say(L"\r\nStarting again in five seconds.\r\n");
	AT(bs, 248, stall_fn)(5000000);
	AT(rt, 104, reset_fn)(0, 0, 0, 0);
	return 0;
}
