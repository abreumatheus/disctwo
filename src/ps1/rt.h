/* Minimal freestanding runtime for the PS1: text output, cycle timer, allocator. */
#ifndef RT_H
#define RT_H
typedef unsigned char u8; typedef signed char s8; typedef signed short s16; typedef unsigned short u16;
typedef int s32; typedef unsigned int u32; typedef unsigned long long u64;
#define REG32(a) (*(volatile u32 *)(a))
#define IN_SIM() (REG32(0x1f802080) == 0x314d4953) /* "SIM1": running in tools/sim */
void rt_init(void);
void print(const char *fmt, ...);   /* %s %d %u %x %f(=x/10) ; goes to TTY and screen */
u32  cycles(void);                  /* free-running CPU cycle count (8-cycle steps); poll at least every ~1.9 s */
void heap_reset(void);
void *rt_malloc(unsigned long n);   /* bump allocator, 8-byte aligned */
#endif
