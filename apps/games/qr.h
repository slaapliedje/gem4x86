/* QR codes: text of up to 84 bytes, with a seventh of it readable though damaged (level M). */
#ifndef QR_H
#define QR_H
#define QR_MAX 37
struct qr { int size; unsigned char dark[QR_MAX][QR_MAX]; };    /* [y][x]; leave 4 white squares around it */
int qr_make(struct qr *q, const char *text);                    /* 1, or 0: too long */
#endif
