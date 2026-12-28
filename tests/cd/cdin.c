/* CDIN.TOS: C:\TR.CUE into the CD drive */
#include <stdio.h>
#include "../../include/tos/cdimage.h"
extern long __x86_trap14(long op, ...);
int main(void) { printf("cd %ld\r\n", __x86_trap14(X_CDIMAGE, 1L, "C:\\TR.CUE")); return 0; }
