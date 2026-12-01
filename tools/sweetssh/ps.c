/* ps for the WP210 iOS port (iOS ships none; toybox's reads Linux /proc).
 * Lists every process: PID PPID USER RSS CPU-TIME STATE COMMAND (+ arguments). */
#include <errno.h>
#include <pwd.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/sysctl.h>
#include <unistd.h>
#include <mach/mach_time.h>

/* libproc (no header in the iOS SDK) */
struct sweet_taskinfo {
	uint64_t virtual_size, resident_size, total_user, total_system, threads_user, threads_system;
	int32_t policy, faults, pageins, cow_faults, messages_sent, messages_received, syscalls_mach,
	    syscalls_unix, csw, threadnum, numrunning, priority;
};
extern int proc_pidinfo(int pid, int flavor, uint64_t arg, void *buffer, int buffersize);
#define SWEET_PROC_PIDTASKINFO 4

static void
args_of(pid_t pid, char *out, size_t outsz)
{
	static char *buf;
	static size_t bufsz;
	int mib[3] = {CTL_KERN, KERN_PROCARGS2, pid};
	size_t sz = 0;
	out[0] = 0;
	if (bufsz == 0) {
		int amib[2] = {CTL_KERN, KERN_ARGMAX};
		int argmax = 0;
		size_t l = sizeof(argmax);
		if (sysctl(amib, 2, &argmax, &l, NULL, 0) != 0 || argmax <= 0) {
			argmax = 262144;
		}
		bufsz = (size_t)argmax;
		buf = malloc(bufsz);
	}
	if (buf == NULL) {
		return;
	}
	sz = bufsz;
	if (sysctl(mib, 3, buf, &sz, NULL, 0) != 0 || sz < sizeof(int)) {
		return;
	}
	int argc;
	memcpy(&argc, buf, sizeof(argc));
	char *p = buf + sizeof(int), *end = buf + sz;
	while (p < end && *p) {         /* executable path */
		p++;
	}
	while (p < end && !*p) {
		p++;
	}
	size_t n = 0;
	for (int i = 0; i < argc && p < end; i++) {
		size_t l = strnlen(p, (size_t)(end - p));
		if (n + l + 2 >= outsz) {
			break;
		}
		if (n) {
			out[n++] = ' ';
		}
		memcpy(out + n, p, l);
		n += l;
		p += l + 1;
	}
	out[n] = 0;
}

int
main(int argc, char **argv)
{
	int wide = argc > 1 && strchr(argv[1], 'w') != NULL;
	int mib[4] = {CTL_KERN, KERN_PROC, KERN_PROC_ALL, 0};
	size_t sz = 0;
	struct kinfo_proc *kp = NULL;
	for (int tries = 0; tries < 5; tries++) {
		if (sysctl(mib, 3, NULL, &sz, NULL, 0) != 0) {
			perror("ps: sysctl");
			return 1;
		}
		sz += sz / 4;
		kp = realloc(kp, sz);
		if (kp == NULL) {
			return 1;
		}
		if (sysctl(mib, 3, kp, &sz, NULL, 0) == 0) {
			break;
		}
		if (errno != ENOMEM) {
			perror("ps: sysctl");
			return 1;
		}
	}
	size_t n = sz / sizeof(struct kinfo_proc);
	printf("%5s %5s %-8s %8s %9s %s %s\n", "PID", "PPID", "USER", "RSS(K)", "TIME", "S", "COMMAND");
	for (size_t i = n; i-- > 0;) {
		struct kinfo_proc *k = &kp[i];
		pid_t pid = k->kp_proc.p_pid;
		struct passwd *pw = getpwuid(k->kp_eproc.e_ucred.cr_uid);
		char user[16];
		if (pw != NULL) {
			snprintf(user, sizeof(user), "%s", pw->pw_name);
		} else {
			snprintf(user, sizeof(user), "%u", k->kp_eproc.e_ucred.cr_uid);
		}
		struct sweet_taskinfo ti;
		char rss[16] = "-", tm[16] = "-";
		int running = -1;
		static mach_timebase_info_data_t tb;
		if (tb.denom == 0) {
			mach_timebase_info(&tb);
		}
		if (proc_pidinfo(pid, SWEET_PROC_PIDTASKINFO, 0, &ti, sizeof(ti)) == (int)sizeof(ti)) {
			snprintf(rss, sizeof(rss), "%llu", (unsigned long long)(ti.resident_size / 1024));
			/* CPU times are in mach time units, not nanoseconds */
			uint64_t s = (ti.total_user + ti.total_system) * tb.numer / tb.denom / 1000000000ull;
			running = ti.numrunning > 0;
			snprintf(tm, sizeof(tm), "%llu:%02llu", (unsigned long long)(s / 60), (unsigned long long)(s % 60));
		}
		char st = '?';
		switch (k->kp_proc.p_stat) {
		case SIDL: st = 'I'; break;
		case SRUN: st = running == 0 ? 'S' : 'R'; break;  /* Darwin keeps p_stat SRUN for live processes */
		case SSLEEP: st = 'S'; break;
		case SSTOP: st = 'T'; break;
		case SZOMB: st = 'Z'; break;
		}
		char args[1024];
		args_of(pid, args, wide ? sizeof(args) : 120);
		printf("%5d %5d %-8s %8s %9s %c %s\n", pid, k->kp_eproc.e_ppid, user, rss, tm, st,
		    args[0] ? args : k->kp_proc.p_comm);
	}
	return 0;
}
