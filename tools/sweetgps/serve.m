/*
 * serve.m: "sweetgps serve [SECONDS]", the GPS as a background service: the GPS runs only while an app wants a
 * precise location (forever without SECONDS; with SECONDS it ends after that long, for tests).
 *
 * locationd starts its providers when an app (Maps, Safari, ...) asks for location and stops them again when the
 * app goes away; every change is announced with the Darwin notification com.apple.locationd.techstatus, and
 * CoreLocation's CLCopyTechnologiesInUse() returns the provider types in use as an array of numbers. Type 1 is
 * GPS (CLLocationController::getActiveTechs: gpsClientActive = a provider of type 1 is active); techwatch on the
 * phone (2026-12-10): idle (13), Safari or Maps asking (1, 3, 4, 10, 13), back to (13) ~10 s after the app left.
 *
 * While GPS is wanted, serve runs one GPS run: this same binary as "sweetgps 604800" with SWEETGPS_SERVICE set
 * (quiet: no host.log/nmea.txt/mnl-dbg.bin/dsp.cap, no positions in its own lines; its output goes to
 * serve-run.txt, the previous session's to serve-run.prev.txt). When GPS has not been wanted for `servehold`
 * seconds (gpshost.conf, default 90) it tells the run to stop through the run's stdin (a pipe; EOF also stops it),
 * and the run stops the engine and the simulation as at the end of its time (SIGTERM only after 30 s without
 * effect, SIGKILL after 90 s; a run that ends unclean gets its simulated location cleared by serve). A run that ends by itself while GPS is still wanted is started again after 15 s, doubling
 * up to 10 min while runs keep failing within 2 min. The GPS run takes gps.lock, so a manual run and the service
 * never share the links (a run started while the other holds the lock exits with status 3).
 * serve's own log: serve.log (to serve.log.1 at 512 KB). Only one serve runs (serve.lock).
 */
#import <Foundation/Foundation.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <mach-o/dyld.h>
#include <notify.h>
#include <objc/runtime.h>
#include <signal.h>
#include <spawn.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "sweetgps.h"

extern char **environ;

#define SV_LOG SG_ROOT "/serve.log"
#define SV_RUN SG_ROOT "/serve-run.txt"
#define SV_RUN_PREV SG_ROOT "/serve-run.prev.txt"
#define SV_GPS_TECH 1
#define SV_RUN_SECS "604800"            /* a week: the service stops the run long before */
#define SV_TERM_AFTER 30                /* no reaction to the pipe: SIGTERM, then SIGKILL */
#define SV_KILL_AFTER 90
#define SV_LOG_MAX (512 * 1024)
#define SV_RUN_MAX (4 * 1024 * 1024)

typedef CFTypeRef (*fn_copy_tech)(void);

static dispatch_queue_t sv_q;
static fn_copy_tech sv_copy;
static FILE *sv_logf;
static NSDateFormatter *sv_df;
static char sv_self[1024];
static int sv_hold = 90;
static int sv_wanted = -1;              /* locationd has a GPS provider (type 1) in use; -1 before the first query */
static pid_t sv_child;                  /* the GPS run, 0: none */
static time_t sv_child_start;
static int sv_stopping, sv_exiting, sv_run_fd = -1, sv_backoff = 15;
static int sv_pipe_w = -1;              /* the run's stdin: "stop" or EOF ends it (main.c serve_says_stop) */
static unsigned long sv_sessions;
static dispatch_source_t sv_child_src, sv_hold_timer, sv_kill_timer, sv_restart_timer;
static dispatch_source_t sv_sig_src[3], sv_tick;        /* ARC: a source without a strong reference goes away */

static void sv_update(const char *why);

static void
sv_log(const char *fmt, ...)
{
	char buf[1024];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(buf, sizeof buf, fmt, ap);
	va_end(ap);
	@autoreleasepool {
		if (!sv_df) {
			sv_df = [NSDateFormatter new];
			sv_df.dateFormat = @"yyyy-MM-dd HH:mm:ss";
			sv_df.timeZone = [NSTimeZone timeZoneWithName:@"Asia/Jerusalem"];
		}
		const char *ts = [sv_df stringFromDate:[NSDate date]].UTF8String;
		printf("%s serve: %s\n", ts, buf);
		fflush(stdout);
		if (!sv_logf) {
			sv_logf = fopen(SV_LOG, "a");
		}
		if (sv_logf) {
			fprintf(sv_logf, "%s %s\n", ts, buf);
			fflush(sv_logf);
			if (ftell(sv_logf) > SV_LOG_MAX) {
				fclose(sv_logf);
				rename(SV_LOG, SV_LOG ".1");
				sv_logf = fopen(SV_LOG, "a");
			}
		}
	}
}

static void
sv_cancel(__strong dispatch_source_t *s)
{
	if (*s) {
		dispatch_source_cancel(*s);
		*s = nil;
	}
}

static dispatch_source_t
sv_after(int secs, dispatch_block_t b)
{
	dispatch_source_t t = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, sv_q);
	dispatch_source_set_timer(t, dispatch_time(DISPATCH_TIME_NOW, (int64_t)secs * NSEC_PER_SEC), DISPATCH_TIME_FOREVER,
	    NSEC_PER_SEC / 10);
	dispatch_source_set_event_handler(t, b);
	dispatch_resume(t);
	return t;
}

/* 1 if locationd has a GPS provider in use; desc gets the list ("1,3,4,10,13") */
static int
sv_query(char *desc, size_t n)
{
	int want = 0;
	desc[0] = 0;
	@autoreleasepool {
		id o = CFBridgingRelease(sv_copy());
		if ([o isKindOfClass:NSArray.class]) {
			for (id x in (NSArray *)o) {
				if (![x isKindOfClass:NSNumber.class]) {
					continue;
				}
				int v = [x intValue];
				if (v == SV_GPS_TECH) {
					want = 1;
				}
				size_t l = strlen(desc);
				snprintf(desc + l, n - l, "%s%d", l ? "," : "", v);
			}
		} else {
			snprintf(desc, n, "%s", o ? object_getClassName(o) : "nil");
		}
	}
	return want;
}

static void
sv_reap(void)
{
	if (!sv_child) {
		return;
	}
	int st = 0;
	pid_t r = waitpid(sv_child, &st, WNOHANG);
	if (r == 0) {
		return;                                         /* still running */
	}
	long lasted = (long)(time(NULL) - sv_child_start);
	int code = r > 0 && WIFEXITED(st) ? WEXITSTATUS(st) : -1;
	if (r < 0) {
		sv_log("GPS run %d: waitpid: %s", sv_child, strerror(errno));
	} else if (WIFSIGNALED(st)) {
		sv_log("GPS run %d ended by signal %d after %ld s", sv_child, WTERMSIG(st), lasted);
	} else {
		sv_log("GPS run %d ended with status %d after %ld s", sv_child, code, lasted);
	}
	sv_cancel(&sv_child_src);
	sv_cancel(&sv_kill_timer);
	sv_child = 0;
	if (sv_pipe_w >= 0) {
		close(sv_pipe_w);
		sv_pipe_w = -1;
	}
	if (code != 0) {
		loc_sim_clear();                                /* a run that did not end cleanly may have left it running */
		sv_log("simulated location cleared");
	}
	int was_stopping = sv_stopping;
	sv_stopping = 0;
	if (sv_exiting) {
		sv_log("stopped");
		exit(0);
	}
	if (was_stopping) {
		sv_backoff = 15;
		sv_update("after stop");
		return;
	}
	if (code == 3) {
		sv_backoff = 60;                                /* another GPS run holds gps.lock */
	} else if (lasted < 120) {
		sv_backoff = sv_backoff * 2 > 600 ? 600 : sv_backoff * 2;
	} else {
		sv_backoff = 15;
	}
	if (sv_wanted == 1) {
		sv_log("GPS still wanted: next run in %d s", sv_backoff);
		sv_cancel(&sv_restart_timer);
		sv_restart_timer = sv_after(sv_backoff, ^{
			sv_cancel(&sv_restart_timer);
			sv_update("retry");
		});
	}
}

static void
sv_start(void)
{
	rename(SV_RUN, SV_RUN_PREV);
	if (sv_run_fd >= 0) {
		close(sv_run_fd);
	}
	sv_run_fd = open(SV_RUN, O_WRONLY | O_CREAT | O_TRUNC | O_APPEND, 0644);
	/* the run gets stdin (the stop pipe), stdout+stderr serve-run.txt and no other descriptor (not serve.lock),
	 * the default action for the signals serve itself ignores, and an empty signal mask */
	posix_spawnattr_t at;
	posix_spawnattr_init(&at);
	sigset_t def;
	sigemptyset(&def);
	sigaddset(&def, SIGTERM);
	sigaddset(&def, SIGINT);
	sigaddset(&def, SIGHUP);
	posix_spawnattr_setsigdefault(&at, &def);
	sigset_t none;                                          /* not this dispatch thread's mask (all blocked) */
	sigemptyset(&none);
	posix_spawnattr_setsigmask(&at, &none);
	posix_spawnattr_setflags(&at, POSIX_SPAWN_CLOEXEC_DEFAULT | POSIX_SPAWN_SETSIGDEF | POSIX_SPAWN_SETSIGMASK);
	int pp[2] = {-1, -1};
	if (pipe(pp) != 0) {
		sv_log("pipe: %s", strerror(errno));
	}
	posix_spawn_file_actions_t fa;
	posix_spawn_file_actions_init(&fa);
	if (pp[0] >= 0) {
		posix_spawn_file_actions_adddup2(&fa, pp[0], 0);
	} else {
		posix_spawn_file_actions_addopen(&fa, 0, "/dev/null", O_RDONLY, 0);
	}
	if (sv_run_fd >= 0) {
		posix_spawn_file_actions_adddup2(&fa, sv_run_fd, 1);
		posix_spawn_file_actions_adddup2(&fa, sv_run_fd, 2);
	}
	int ne = 0;
	while (environ[ne]) {
		ne++;
	}
	char **env = calloc((size_t)ne + 2, sizeof *env);
	int k = 0;
	for (int i = 0; i < ne; i++) {
		if (strncmp(environ[i], SG_SERVICE_ENV "=", strlen(SG_SERVICE_ENV) + 1)) {
			env[k++] = environ[i];
		}
	}
	env[k++] = SG_SERVICE_ENV "=1";
	env[k] = NULL;
	char *argv[] = {sv_self, SV_RUN_SECS, NULL};
	pid_t pid = 0;
	int r = posix_spawn(&pid, sv_self, &fa, &at, argv, env);
	posix_spawn_file_actions_destroy(&fa);
	posix_spawnattr_destroy(&at);
	free(env);
	if (pp[0] >= 0) {
		close(pp[0]);
	}
	if (r != 0 && pp[1] >= 0) {
		close(pp[1]);
		pp[1] = -1;
	}
	sv_pipe_w = pp[1];
	if (sv_pipe_w >= 0) {
		fcntl(sv_pipe_w, F_SETFD, FD_CLOEXEC);
	}
	if (r != 0) {
		sv_log("posix_spawn %s: %s", sv_self, strerror(r));
		sv_backoff = sv_backoff * 2 > 600 ? 600 : sv_backoff * 2;
		sv_restart_timer = sv_after(sv_backoff, ^{
			sv_cancel(&sv_restart_timer);
			sv_update("retry");
		});
		return;
	}
	sv_child = pid;
	sv_child_start = time(NULL);
	sv_sessions++;
	sv_log("GPS run %d started (session %lu)", pid, sv_sessions);
	sv_child_src = dispatch_source_create(DISPATCH_SOURCE_TYPE_PROC, (uintptr_t)pid, DISPATCH_PROC_EXIT, sv_q);
	dispatch_source_set_event_handler(sv_child_src, ^{
		sv_reap();
	});
	dispatch_resume(sv_child_src);
	sv_reap();                                              /* in case it ended before the source was armed */
}

static void
sv_stop(const char *why)
{
	if (!sv_child || sv_stopping) {
		return;
	}
	sv_log("stopping GPS run %d: %s", sv_child, why);
	sv_stopping = 1;
	pid_t pid = sv_child;
	if (sv_pipe_w >= 0) {
		/* the pipe, not a signal: the run stops exactly as at the end of its time (always clean) */
		write(sv_pipe_w, "stop\n", 5);
		close(sv_pipe_w);
		sv_pipe_w = -1;
	} else {
		kill(pid, SIGTERM);
	}
	sv_kill_timer = sv_after(SV_TERM_AFTER, ^{
		sv_cancel(&sv_kill_timer);
		if (sv_child != pid) {
			return;
		}
		sv_log("GPS run %d did not stop within %d s: SIGTERM", pid, SV_TERM_AFTER);
		kill(pid, SIGTERM);
		sv_kill_timer = sv_after(SV_KILL_AFTER - SV_TERM_AFTER, ^{
			sv_cancel(&sv_kill_timer);
			if (sv_child == pid) {
				sv_log("GPS run %d did not stop within %d s: SIGKILL", pid, SV_KILL_AFTER);
				kill(pid, SIGKILL);
			}
		});
	});
}

static void
sv_update(const char *why)
{
	char desc[128];
	int w = sv_query(desc, sizeof desc);
	if (w != sv_wanted) {
		sv_log("%s: technologies in use (%s): GPS %s", why, desc, w ? "wanted" : "not wanted");
	}
	sv_wanted = w;
	if (sv_exiting) {
		return;
	}
	if (w) {
		sv_cancel(&sv_hold_timer);
		if (!sv_child && !sv_restart_timer) {
			sv_start();
		}
		return;
	}
	sv_cancel(&sv_restart_timer);
	if (sv_child && !sv_stopping && !sv_hold_timer) {
		sv_hold_timer = sv_after(sv_hold, ^{
			sv_cancel(&sv_hold_timer);
			char d2[128];
			if (!sv_query(d2, sizeof d2)) {
				char why2[64];
				snprintf(why2, sizeof why2, "GPS not wanted for %d s", sv_hold);
				sv_stop(why2);
			}
		});
	}
}

static void
sv_exit(const char *why)
{
	if (sv_exiting) {
		return;
	}
	sv_exiting = 1;
	sv_log("ending: %s", why);
	sv_cancel(&sv_hold_timer);
	sv_cancel(&sv_restart_timer);
	if (sv_child) {
		sv_stop(why);                                   /* sv_reap exits once the run has ended */
	} else {
		sv_log("stopped");
		exit(0);
	}
}

static void
sv_conf(void)
{
	FILE *f = fopen(SG_ROOT "/gpshost.conf", "r");
	if (!f) {
		return;
	}
	char line[256], a[64], b[64];
	while (fgets(line, sizeof line, f)) {
		if (sscanf(line, "%63s %63s", a, b) == 2 && !strcmp(a, "servehold") && atoi(b) >= 0) {
			sv_hold = atoi(b);
		}
	}
	fclose(f);
}

int
serve_cmd(int argc, char **argv)
{
	int secs = argc > 0 ? atoi(argv[0]) : 0;
	static int lock_fd;
	lock_fd = open(SG_ROOT "/serve.lock", O_RDWR | O_CREAT, 0644);
	if (lock_fd < 0 || flock(lock_fd, LOCK_EX | LOCK_NB) != 0) {
		fprintf(stderr, "serve: another serve is running (%s/serve.lock)\n", SG_ROOT);
		return 1;
	}
	uint32_t sz = sizeof sv_self;
	char exe[1024];
	if (_NSGetExecutablePath(exe, &sz) != 0 || !realpath(exe, sv_self)) {
		strlcpy(sv_self, SG_ROOT "/sweetgps", sizeof sv_self);
	}
	sv_conf();
	sv_q = dispatch_queue_create("serve", DISPATCH_QUEUE_SERIAL);
	sv_copy = (fn_copy_tech)dlsym(RTLD_DEFAULT, "CLCopyTechnologiesInUse");
	sv_log("started: pid %d, %s, hold %d s, %s", getpid(), sv_self, sv_hold, secs > 0 ? "test run" : "until stopped");
	if (!sv_copy) {
		sv_log("CoreLocation has no CLCopyTechnologiesInUse: stopped");
		return 1;
	}
	signal(SIGPIPE, SIG_IGN);                               /* a write to the pipe of a run that has ended */
	int sigs[] = {SIGTERM, SIGINT, SIGHUP};
	for (int i = 0; i < 3; i++) {
		signal(sigs[i], SIG_IGN);
		sv_sig_src[i] = dispatch_source_create(DISPATCH_SOURCE_TYPE_SIGNAL, (uintptr_t)sigs[i], 0, sv_q);
		int sig = sigs[i];
		dispatch_source_set_event_handler(sv_sig_src[i], ^{
			char why[32];
			snprintf(why, sizeof why, "signal %d", sig);
			sv_exit(why);
		});
		dispatch_resume(sv_sig_src[i]);
	}
	int token = 0;
	uint32_t nr = notify_register_dispatch("com.apple.locationd.techstatus", &token, sv_q, ^(int t) {
		sv_update("locationd");
	});
	if (nr != 0) {
		sv_log("notify_register_dispatch: %u (checking every 30 s only)", nr);
	}
	/* every 30 s: a missed notification, a run that ended unnoticed, a run log that grew too big */
	sv_tick = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, sv_q);
	dispatch_source_set_timer(sv_tick, dispatch_time(DISPATCH_TIME_NOW, 30 * NSEC_PER_SEC), 30 * NSEC_PER_SEC, NSEC_PER_SEC);
	dispatch_source_set_event_handler(sv_tick, ^{
		sv_reap();
		sv_update("check");
		struct stat st;
		if (sv_run_fd >= 0 && fstat(sv_run_fd, &st) == 0 && st.st_size > SV_RUN_MAX) {
			ftruncate(sv_run_fd, 0);
			sv_log("serve-run.txt was %lld bytes: emptied", (long long)st.st_size);
		}
	});
	dispatch_resume(sv_tick);
	if (secs > 0) {
		dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)secs * NSEC_PER_SEC), sv_q, ^{
			sv_exit("test time over");
		});
	}
	dispatch_async(sv_q, ^{
		sv_update("start");
	});
	dispatch_main();
}
