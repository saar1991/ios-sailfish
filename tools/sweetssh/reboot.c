/* reboot / poweroff for the WP210 iOS port: reboot(2) directly (kernel 0265+
 * turns it into PSCI SYSTEM_RESET / SYSTEM_OFF; the kernel syncs disks first). */
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static long
sys_reboot(long opt)
{
	register long x0 __asm__("x0") = opt;
	register long x1 __asm__("x1") = 0;
	register long x16 __asm__("x16") = 55;  /* SYS_reboot */
	__asm__ volatile ("svc #0x80" : "+r"(x0) : "r"(x1), "r"(x16) : "memory", "cc");
	return x0;
}

int
main(int argc, char **argv)
{
	const char *me = strrchr(argv[0], '/');
	me = me ? me + 1 : argv[0];
	int off = strcmp(me, "poweroff") == 0 || (argc > 1 && strcmp(argv[1], "-p") == 0);
	if (geteuid() != 0) {
		fprintf(stderr, "%s: must be root\n", me);
		return 1;
	}
	sync();
	printf("%s: %s now\n", me, off ? "powering off" : "restarting");
	fflush(stdout);
	sleep(1);
	long r = sys_reboot(off ? 0x8 /* RB_HALT */ : 0 /* RB_AUTOBOOT */);
	fprintf(stderr, "%s: reboot() returned %ld\n", me, r);
	return 1;
}
