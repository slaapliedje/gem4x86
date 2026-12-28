/* gem4xe's gem.h for gem4x86: its control panel and modules (third_party/gem4xe, src/apps) are compiled as they are.
 * There an address may be near or far, and trees are reached through macros; here everything is flat. */
#ifndef CPANEL_COMPAT_GEM_H
#define CPANEL_COMPAT_GEM_H
#include <stdint.h>
#include <string.h>
#include <osbind.h>
#include <mint/cookie.h>
#include_next <gem.h>

typedef short WORD;
typedef unsigned short UWORD;
typedef unsigned char UBYTE;
typedef int32_t LONG;
typedef uint32_t ULONG;
typedef OBJECT *GEMTREE;
typedef void *GEMADDR;
#define FAR
#define SAVEDS
#define BANK_TEXT(s)
#define FA_PARAM(T)       T *
#define FAR_ARG(x)        (x)
#define TREE_OF(p)        ((GEMTREE)(p))
#define FPTR(T)           T *
#define FP_OF(T, a)       ((T *)(uintptr_t)(a))
#define FARR(T, p, f)     ((p)->f)
#define FGET(T, p, f)     ((p)->f)
#define FSET(T, p, f, v)  ((p)->f = (__typeof__((p)->f))(v))
#define TGET(t, i, f)     ((t)[i].f)
#define TSET(t, i, f, v)  ((t)[i].f = (__typeof__((t)[i].f))(v))
#define FAT(T, p, i)      ((p)[i])
#define FP_NEAR(T, p)     (p)
#ifndef TRUE
#define TRUE  1
#define FALSE 0
#endif
#define FGETS(T, d, p, f) (*(d) = (p)->f)

/* the older names of flags and states */
#define NONE       0x0000
#define SELECTABLE 0x0001
#define DEFAULT    0x0002
#define EXIT       0x0004
#define EDITABLE   0x0008
#define RBUTTON    0x0010
#define LASTOB     0x0020
#define TOUCHEXIT  0x0040
#define HIDETREE   0x0080
#define NORMAL     0x0000
#define SELECTED   0x0001
#define CROSSED    0x0002
#define CHECKED    0x0004
#define DISABLED   0x0008
#define OUTLINED   0x0010
#define SHADOWED   0x0020

/* calls that take their arguments otherwise there: a time in two words, 0 for an answer nobody wants */
WORD g4_multi(WORD fl, WORD c, WORD m, WORD s, WORD f1, WORD x1, WORD y1, WORD w1, WORD h1, WORD f2, WORD x2, WORD y2,
              WORD w2, WORD h2, WORD *msg, UWORD lo, UWORD hi, WORD *mx, WORD *my, WORD *mb, WORD *ks, WORD *kr, WORD *nc);
#undef evnt_multi
#define evnt_multi g4_multi
WORD g4_timer(UWORD lo, UWORD hi);
#undef evnt_timer
#define evnt_timer g4_timer
#undef graf_mouse
#define graf_mouse(n, form) mt_graf_mouse(n, (const MFORM *)(form), aes_global)
void rc_union(const GRECT *a, GRECT *b);

/* What gem4xe's AES does for a panel, host.c does here: it knows the modules, loads them and keeps their files. */
#define AES_CPX     0x4758
#define CF_RELOAD   0
#define CF_UNLOAD   1
#define CF_READ     2
#define CF_WRITE    3
#define CF_RENAME   4
#define CF_FIND     5
LONG Cpxload(WORD i, WORD on);
LONG Cpxfile(WORD op, WORD i, const void *a, void *b);
WORD host_getinfo(WORD what, WORD *a, WORD *b, WORD *c, WORD *d);
#undef appl_getinfo
#define appl_getinfo host_getinfo
#endif
