/* Signing in to GOG on a phone: this PC shows a small page, whose address is in a QR code. The phone goes on from there
 * to GOG's own page, and what GOG says at the end is pasted into ours. No password comes here. */
#ifndef SIGNIN_H
#define SIGNIN_H
enum { SI_WAIT, SI_SEEN, SI_WRONG, SI_DONE };   /* nobody came yet; the page was fetched; that was no code; a code is there */
struct signin {
	int listener, state;
	char secret[17];                /* the page's name: without it there is nothing to see */
	char url[80];                   /* for the QR code */
	char code[600];                 /* what GOG gives: good once, for a short time */
};
int  si_open(struct signin *s, unsigned ip, int port);  /* ip as in a packet; 0, or what went wrong (errno) */
void si_poll(struct signin *s);                         /* often: never waits */
void si_close(struct signin *s);                        /* and forgets the code */
int  si_code(const char *pasted, char *code, int size); /* the code in an address, or alone: 1, or 0 */
#endif
