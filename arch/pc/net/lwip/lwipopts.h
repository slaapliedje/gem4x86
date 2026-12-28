/* lwIP in the kernel: its raw interface only, IPv4, called with interrupts off
 * (inet.c); addresses come from net.c's DHCP. */
#ifndef LWIPOPTS_H
#define LWIPOPTS_H
#define NO_SYS                  1
#define SYS_LIGHTWEIGHT_PROT    1
#define LWIP_NETCONN            0
#define LWIP_SOCKET             0
#define LWIP_IPV4               1
#define LWIP_IPV6               0
#define LWIP_ARP                1
#define LWIP_ICMP               1
#define LWIP_RAW                0
#define LWIP_DHCP               0
#define LWIP_DNS                0
#define LWIP_UDP                1
#define LWIP_TCP                1
#define LWIP_STATS              0
#define IP_REASSEMBLY           1
#define IP_FRAG                 1
#define LWIP_NETIF_TX_SINGLE_PBUF 0

#define MEM_ALIGNMENT           4
#define MEM_SIZE                (1024 * 1024)   /* everything lwIP has, from inet.c */
extern char *inet_heap;
#define LWIP_RAM_HEAP_POINTER   inet_heap
#define MEMP_MEM_MALLOC         1
#define PBUF_POOL_BUFSIZE       1536
#define MEMP_NUM_TCP_SEG        256

#define TCP_MSS                 1460
#define TCP_WND                 net_window      /* what the card can hold: a sender may send as much at once */
extern unsigned short net_window;
#define LWIP_DISABLE_TCP_SANITY_CHECKS 1
#define TCP_SND_BUF             (22 * TCP_MSS)
#define TCP_SND_QUEUELEN        88
#define TCP_LISTEN_BACKLOG      1
#define TCP_QUEUE_OOSEQ         1
#define LWIP_TCP_KEEPALIVE      1
#define SO_REUSE                1
#define LWIP_NETIF_LOOPBACK     1               /* 127.0.0.1 and our own address */
#define LWIP_HAVE_LOOPIF        1
#define LWIP_LOOPBACK_MAX_PBUFS 32
#define LWIP_CHKSUM_ALGORITHM   3
#define LWIP_NOASSERT           1
#endif
