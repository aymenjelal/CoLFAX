#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#define ENABLED 1
// NOTE: each asm zeroes r0-r3 for the m5 op. The clobber lists below are
// REQUIRED -- without them the compiler may keep a live variable in r0-r3
// across the call and have it silently zeroed (e.g. a value printed after
// m5_dump_stats coming out as 0).
#if defined(__arm__)
static void m5_checkpoint(void)
{
	__asm__ __volatile__ ("mov r0, #0; mov r1, #0; mov r2, #0; mov r3, #0; .inst 0xEE000110 | (0x43 << 16);"
		: : : "r0", "r1", "r2", "r3", "memory");
};
static void m5_dump_stats(void)
{
	__asm__ __volatile__ ("mov r0, #0; mov r1, #0; mov r2, #0; mov r3, #0; .inst 0xEE000110 | (0x41 << 16);"
		: : : "r0", "r1", "r2", "r3", "memory");
};
static void m5_exit()
{
	__asm__ __volatile__ ("mov r0, #0; mov r1, #0; .inst 0xEE000110 | (0x21 << 16);"
		: : : "r0", "r1", "memory");
};
static void m5_fail_1(void)
{
	__asm__ __volatile__ ("mov r0, #0; mov r1, #0; mov r2, #1; mov r3, #0; .inst 0xEE000110 | (0x22 << 16);"
		: : : "r0", "r1", "r2", "r3", "memory");
};
static void m5_reset_stats(void)
{
	__asm__ __volatile__ ("mov r0, #0; mov r1, #0; mov r2, #0; mov r3, #0; .inst 0xEE000110 | (0x40 << 16);"
		: : : "r0", "r1", "r2", "r3", "memory");
};
#elif defined(__aarch64__)
static void m5_checkpoint(void)
{
	__asm__ __volatile__ ("mov x0, #0; mov x1, #0; .inst 0xFF000110 | (0x43 << 16);"
		: : : "x0", "x1", "memory");
};
static void m5_dump_stats(void)
{
	__asm__ __volatile__ ("mov x0, #0; mov x1, #0; .inst 0xFF000110 | (0x41 << 16);"
		: : : "x0", "x1", "memory");
};
static void m5_exit(void)
{
	__asm__ __volatile__ ("mov x0, #0; .inst 0XFF000110 | (0x21 << 16);"
		: : : "x0", "memory");
};
static void m5_fail_1(void)
{
	__asm__ __volatile__ ("mov x0, #0; mov x1, #1; .inst 0xFF000110 | (0x22 << 16);"
		: : : "x0", "x1", "memory");
};
static void m5_reset_stats(void)
{
	__asm__ __volatile__ ("mov x0, #0; mov x1, #0; .inst 0XFF000110 | (0x40 << 16);"
		: : : "x0", "x1", "memory");
};
#else
#undef ENABLED
#define ENABLED 0
#endif
