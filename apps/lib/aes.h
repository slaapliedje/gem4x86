/* A small AES binding for gem4x86 programs (apps/lib/aes.c): trap #2 with
 * d0 = 200 and the parameter block, as on the 68000; addresses in intin and
 * intout are two words, high word first. */
#ifndef APPS_AES_H
#define APPS_AES_H

extern short aes_global[15];

short appl_init(void);
short appl_exit(void);
short appl_read(short id, short len, void *buf);
short appl_write(short id, short len, const void *buf);
short shel_write(short doex, short isgr, short iscr, const char *cmd, const char *tail);
short graf_handle(short *wchar, short *hchar, short *wbox, short *hbox);
short graf_mouse(short form, void *mform);
short wind_get(short h, short field, short *a, short *b, short *c, short *d);
short wind_create(short kind, short x, short y, short w, short h);
short wind_open(short h, short x, short y, short w, short h2);
short wind_set_str(short h, short field, const char *s);
short wind_close(short h);
short wind_delete(short h);
short wind_update(short mode);
short menu_register(short id, const char *name);
short evnt_mesag(short *msg);
short form_alert(short def, const char *text);
short fsel_exinput(char *path, char *file, short *button, const char *title);
short evnt_timer(long ms);
short evnt_multi(short flags, short clicks, short mask, short state,
                 short m1f, short m1x, short m1y, short m1w, short m1h,
                 short m2f, short m2x, short m2y, short m2w, short m2h,
                 short *msg, long ms, short *mx, short *my, short *mb,
                 short *ks, short *kr, short *nc);

#define NAME     0x0001
#define CLOSER   0x0002
#define MOVER    0x0008
#define WF_NAME       2
#define WF_WORKXYWH   4
#define WF_CURRXYWH   5
#define MU_KEYBD   0x01
#define MU_BUTTON  0x02
#define MU_MESAG   0x10
#define MU_TIMER   0x20
#define WM_REDRAW    20
#define WM_CLOSED    22
#define AC_OPEN      40
#define AC_CLOSE     41
#define CH_EXIT      90
#define ARROW         0

#endif
