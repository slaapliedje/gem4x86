/* lwIP's compiler and system glue for the kernel */
#ifndef LWIP_ARCH_CC_H
#define LWIP_ARCH_CC_H
#include <stddef.h>
#include <stdint.h>
#include <limits.h>
#define LWIP_NO_INTTYPES_H 1
#define LWIP_NO_UNISTD_H   1
#define LWIP_NO_CTYPE_H    1
#define X8_F  "02x"
#define U16_F "u"
#define S16_F "d"
#define X16_F "x"
#define U32_F "u"
#define S32_F "d"
#define X32_F "x"
#define SZT_F "u"
#define BYTE_ORDER LITTLE_ENDIAN
#define LWIP_RAND() net_random()
unsigned net_random(void);
#include <tos/kprintf.h>
#include <tos/panic.h>
#define LWIP_PLATFORM_DIAG(x)   do { kprintf x; } while (0)
#define LWIP_PLATFORM_ASSERT(x) kpanic("lwip: %s", x)
typedef unsigned long sys_prot_t;
unsigned long arch_irq_save(void);
void arch_irq_restore(unsigned long s);
#define SYS_ARCH_DECL_PROTECT(l) unsigned long l
#define SYS_ARCH_PROTECT(l)      l = arch_irq_save()
#define SYS_ARCH_UNPROTECT(l)    arch_irq_restore(l)
#endif
