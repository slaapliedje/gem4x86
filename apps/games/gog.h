/* GOG: from the code of signin.c to the games somebody owns. Every call waits for the network. 0, or -1 and gog_error(). */
#ifndef GOG_H
#define GOG_H
#include "match.h"
int  gog_init(const char *dir);         /* where the certificates (ROOTS.PEM) and the key (GOG.KEY) are, with a \ at its end */
int  gog_known(void);                   /* somebody signed in here, now or before */
int  gog_code(const char *code);        /* sign in */
int  gog_page(int page, struct game **list, int *n, int *pages);        /* adds a page of the library, from 1, to a list by malloc */
int  gog_about(struct game *g);         /* the year, kind and size of one; needs nobody signed in */
int  gog_fetch(const struct game *g, const char *dir, int (*tell)(long done, long all, const char *what));
                                        /* its files into dir (with a \ at its end), or the rest of them; KB; tell returns 1 to stop.
					 * GOG.VER there says of which game and version they are, and "ok" at last */
void gog_forget(void);                  /* sign out: the key is deleted */
void gog_end(void);
const char *gog_error(void);
#endif
