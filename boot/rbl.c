// SPDX-License-Identifier: MIT
/* Reboot into fastboot: reboot(RESTART2, "bootloader"). Static, no libc. */
static long sys(long n, long a, long b, long c, long d)
{
	register long x8 asm("x8") = n, x0 asm("x0") = a, x1 asm("x1") = b, x2 asm("x2") = c, x3 asm("x3") = d;
	asm volatile("svc 0" : "+r"(x0) : "r"(x8), "r"(x1), "r"(x2), "r"(x3) : "memory");
	return x0;
}
void _start(void)
{
	sys(142, 0xfee1deadL, 672274793L, 0xa1b2c3d4L, (long)"bootloader");
	sys(93, 1, 0, 0, 0);
	for (;;) ;
}
