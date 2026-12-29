/* XBIOS X_CDIMAGE: an image file in place of the disc in the CD drive (kernel/cdimage.c) */
#ifndef TOS_CDIMAGE_H
#define TOS_CDIMAGE_H
#define X_CDIMAGE 0x560D                /* (op, path) */
/* op 0: the drive the CD has or would get, 2 = C:, + 256 if an image is in it; 0: none
 *    1: put the image in; path is a whole one, "E:\GAMES\TR.ISO": blocks of 2048 bytes, or raw ones of 2352.
 *       The drive's number, or an error (-33 not found, -2 no image of a disc, -39 in too many pieces, ...)
 *    2: take it out again; the drive's own disc is back
 *    3: the disc's name, into 33 bytes at path; its length, or an error
 *       A .CUE file names the image's files and its tracks, sound among them: FILE "X" BINARY, or WAVE with
 *       44100 Hz, 16 bits, stereo.
 * The file is read past GEMDOS, from where it lies on its disk: leave it alone while it is in the drive. */

/* XBIOS X_CDAUDIO: the disc's tracks, and its sound as numbers (a real disc's or an image's) */
#define X_CDAUDIO 0x560E                /* (op, a, b, c) */
struct cdtoc {
	int size;                       /* of this, filled in by the caller */
	unsigned first, tracks, end;       /* the first one's number, how many, the block after the last */
	struct { unsigned start, control; } t[99];         /* control: 4 data, 0 sound */
};
/* op 2 (struct cdpacket *): a SCSI command straight to the drive, if it only reads or asks; not for images */
struct cdpacket {
	unsigned char c[12];
	void *data;
	unsigned max, got;              /* room there, what came */
	unsigned char status, sense[18];        /* 0 good, 2: see sense */
};
/* op 0 (struct cdtoc *): the number of tracks, or an error
 *    1 (block, n, buffer): n blocks of 588 frames, 16 bits, left and right; at most 16 at once */
#endif
