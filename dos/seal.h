/* Packets nobody else can read, forge or repeat, and the invitation that carries their key (seal.c). */
#ifndef SEAL_H
#define SEAL_H
#include <stddef.h>
#define SEAL_MORE 36                    /* so much longer is a sealed packet */
#define INVITE_LEN 29                   /* ABCD-EFGH-JKLM-NPQR-STUV-WXYZ */
struct invite { unsigned char ip[4], port[2], secret[8]; };      /* address and port as in a packet */
void invite_write(char *s, const struct invite *v);             /* INVITE_LEN + 1 bytes */
int invite_read(struct invite *v, const char *s);               /* 1; 0: that isn't one, or a letter is wrong */

struct sealer { unsigned char id[8], key[32]; unsigned int n[2]; };     /* one side: its number, its key, packets so far */
struct opener { unsigned char id[8], key[32]; unsigned int top[2], seen[2]; };  /* what has come from one side */
void seal_start(struct sealer *s, const unsigned char secret[8], const unsigned char id[8]);    /* id: 8 random bytes */
size_t seal(struct sealer *s, unsigned char *out, const void *p, size_t n);     /* the length of out */
int seal_id(const unsigned char *p, size_t n, unsigned char id[8]);     /* who says to have sent it: 1, 0: not a sealed one */
void open_start(struct opener *o, const unsigned char secret[8], const unsigned char id[8]);
long seal_open(struct opener *o, void *out, const unsigned char *p, size_t n);  /* its length, or -1: false, or seen before */

void sha256(unsigned char out[32], const void *p, size_t n);
void aead(unsigned char *out, unsigned char tag[16], const void *p, size_t n, const void *more, size_t nmore, const unsigned char key[32], const unsigned char nonce[12], int opening);
#endif
