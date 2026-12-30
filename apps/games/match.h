/* Which games suit a PC: judged by the year, the kind and the size, or by what was tried. */
#ifndef MATCH_H
#define MATCH_H

struct pc {
	int family;                     /* of the processor: 3 386, 4 486, 5 Pentium, K6, 6 and more: later */
	int mhz;                        /* 0: not known */
	int mb;                         /* memory */
	int fx;                         /* a 3dfx card */
	char name[64];
};

enum { G_TESTED, G_LIKELY, G_TRY, G_NOT, GROUPS };

struct game {
	char id[16], title[72];
	int year;                       /* 0: not known */
	char kind;                      /* D: DOS, S: ScummVM has it, W: Windows, G: Windows with Glide,
	                                 * P: Windows, patched for later ones, N: a new program, ?: not known,
	                                 * -: not looked up yet */
	long mb;                        /* to download; 0: not known */
	char tried;                     /* 0: nobody did, y: works, s: slow, n: doesn't */
	char here;                      /* on the disk: 2, a part of it: 1 */
	/* the judgement: */
	int group;
	char why[64];
};

int  match_line(struct game *g, char *line);            /* "id, year, kind, MB, title", with tabs: 1, or 0 */
int  match_tried(struct game *g, int n, char *line);    /* "id, y s or n, remark": how many games it was for */
void match_judge(const struct pc *pc, struct game *g);
void match_pc(const struct pc *pc, char *s, int size);  /* in words */
#endif
