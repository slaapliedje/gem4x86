#ifndef STICK_H
#define STICK_H
typedef unsigned char u8;
typedef unsigned int u32;
#define SEC 512
#define NRECENT 20                      /* the slots that are ours: the images used last */
enum { GK_READ = -1, GK_WRITE = -2, GK_NOTGOTEK = -3, GK_NOTFAT = -4, GK_NOCFG = -5, GK_NOMEM = -6 };

struct item { char name[128], ext[4]; u32 clus, size, at; int dir; u8 attr; };   /* at: its directory entry */
struct slot { u8 raw[64]; char name[52]; };

extern char gk_firmware[16];
u32 le32(const u8 *p);
int gk_open(int drive);                 /* 0, or what is wrong, as all of these */
void gk_leave(void);
int fs_mount(void);
int fs_same(const struct item *it);     /* is the entry still so? 1 yes, 0 no */
int fs_dir(u32 clus, struct item *it, int max);         /* how many */
int cfg_open(void);
int cfg_slot(int n, struct slot *s);
int cfg_current(void);
int cfg_choose(const struct item *it);
int cfg_eject(void);
#endif
