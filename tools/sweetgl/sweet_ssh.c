/*
 * WP210: start the SSH server for USB networking (ue0 192.168.7.2).
 *
 * The iOS file system cannot be given new files from Android, only the
 * extents of existing ones rewritten. So the server and its tools travel in
 * the same file as this shim (/usr/standalone/update/ramdisk/
 * arm64SURamDisk.dmg, 113 MB, the shim at its start): a bundle at 96 MiB
 * (tools/sweetssh/pack.py). In backboardd (uid 501, the first process that
 * loads this shim), a thread unpacks it to /var/mobile/Library/sweetssh
 * when its id changed, then starts bin/dropbear and restarts it if it exits.
 * The kernel (0261) runs exactly that path as root.
 */
#include <dlfcn.h>
#include <stdarg.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <spawn.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#define SSH_DIR         "/var/mobile/Library/sweetssh"
#define BUNDLE_OFFSET   (96ull << 20)
#define BUNDLE_MAX      12582939u       /* to the end of the 113246235-byte file */

extern char **environ;

static void
ssh_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

static void
ssh_log(const char *fmt, ...)
{
	char line[512];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(line, sizeof(line), fmt, ap);
	va_end(ap);
	fprintf(stderr, "sweetgl: ssh: %s\n", line);
}

static uint32_t
rd32(const uint8_t *p)
{
	return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24);
}

static int
mkdirs(const char *path)
{
	char tmp[256];
	snprintf(tmp, sizeof(tmp), "%s", path);
	for (char *s = tmp + 1; *s; s++) {
		if (*s == '/') {
			*s = 0;
			(void)mkdir(tmp, 0755);
			*s = '/';
		}
	}
	return mkdir(tmp, 0755) == 0 || errno == EEXIST ? 0 : -1;
}

/* 1 = unpacked (or already current), 0 = no bundle, -1 = error */
static int
ssh_unpack(void)
{
	Dl_info info;
	if (dladdr((const void *)ssh_unpack, &info) == 0 || info.dli_fname == NULL) {
		ssh_log("dladdr failed");
		return -1;
	}
	int fd = open(info.dli_fname, O_RDONLY);
	if (fd < 0) {
		ssh_log("open %s: errno %d", info.dli_fname, errno);
		return -1;
	}
	uint8_t hdr[48];
	if (pread(fd, hdr, sizeof(hdr), (off_t)BUNDLE_OFFSET) != (ssize_t)sizeof(hdr) || memcmp(hdr, "SWSSHB01", 8) != 0) {
		close(fd);
		ssh_log("no bundle at %llu in %s", BUNDLE_OFFSET, info.dli_fname);
		return 0;
	}
	uint32_t count = rd32(hdr + 8), total = rd32(hdr + 12);
	char id[65];
	for (int i = 0; i < 32; i++) {
		snprintf(id + 2 * i, 3, "%02x", hdr[16 + i]);
	}
	char stamp[128] = "", have[65] = "";
	snprintf(stamp, sizeof(stamp), "%s/.bundle-id", SSH_DIR);
	FILE *f = fopen(stamp, "r");
	if (f != NULL) {
		if (fgets(have, sizeof(have), f) == NULL) {
			have[0] = 0;
		}
		fclose(f);
	}
	if (strcmp(have, id) == 0) {
		close(fd);
		ssh_log("bundle %.12s already unpacked", id);
		return 1;
	}
	if (total < 48 || total > BUNDLE_MAX) {
		close(fd);
		ssh_log("bundle size %u out of range", total);
		return -1;
	}
	uint8_t *b = malloc(total);
	if (b == NULL || pread(fd, b, total, (off_t)BUNDLE_OFFSET) != (ssize_t)total) {
		free(b);
		close(fd);
		ssh_log("bundle read failed");
		return -1;
	}
	close(fd);
	if (mkdirs(SSH_DIR "/bin") != 0 || mkdirs(SSH_DIR "/etc") != 0) {
		free(b);
		ssh_log("mkdir %s: errno %d", SSH_DIR, errno);
		return -1;
	}
	uint32_t off = 48, done = 0;
	for (uint32_t i = 0; i < count; i++) {
		if (off + 64 > total) {
			break;
		}
		char name[57];
		memcpy(name, b + off, 56);
		name[56] = 0;
		uint32_t mode = rd32(b + off + 56), size = rd32(b + off + 60);
		off += 64;
		if (size > total - off || strstr(name, "..") != NULL || name[0] == '/' || name[0] == 0) {
			ssh_log("bad entry %u", i);
			break;
		}
		char path[256], tmp[264];
		snprintf(path, sizeof(path), "%s/%s", SSH_DIR, name);
		snprintf(tmp, sizeof(tmp), "%s.new", path);
		(void)unlink(tmp);
		if ((mode & 0170000) == 0120000) {
			char target[128];
			uint32_t n = size < sizeof(target) - 1 ? size : (uint32_t)sizeof(target) - 1;
			memcpy(target, b + off, n);
			target[n] = 0;
			if (symlink(target, tmp) == 0 && rename(tmp, path) == 0) {
				done++;
			}
		} else {
			int o = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, mode & 0777);
			if (o >= 0 && write(o, b + off, size) == (ssize_t)size && fsync(o) == 0) {
				close(o);
				(void)chmod(tmp, mode & 0777);
				if (rename(tmp, path) == 0) {
					done++;
				}
			} else {
				ssh_log("write %s: errno %d", path, errno);
				if (o >= 0) {
					close(o);
				}
			}
		}
		off += size + ((8 - size % 8) % 8);
	}
	free(b);
	ssh_log("unpacked %u of %u files of bundle %.12s to %s", done, count, id, SSH_DIR);
	if (done == count) {
		f = fopen(stamp, "w");
		if (f != NULL) {
			fputs(id, f);
			fclose(f);
		}
	}
	return done == count ? 1 : -1;
}

static void *
ssh_thread(void *arg)
{
	(void)arg;
	sleep(5);
	if (ssh_unpack() <= 0) {
		return NULL;
	}
	const char *bin = SSH_DIR "/bin/dropbear";
	for (int tries = 0; tries < 30; tries++) {
		posix_spawn_file_actions_t fa;
		posix_spawnattr_t at;
		posix_spawn_file_actions_init(&fa);
		posix_spawn_file_actions_addopen(&fa, 0, "/dev/null", O_RDONLY, 0);
		posix_spawn_file_actions_addopen(&fa, 1, SSH_DIR "/dropbear.log", O_WRONLY | O_CREAT | O_APPEND, 0644);
		posix_spawn_file_actions_adddup2(&fa, 1, 2);
		posix_spawnattr_init(&at);
		posix_spawnattr_setflags(&at, POSIX_SPAWN_SETSID);
		/* -F foreground (we wait for it), -E log to stderr, -R make host keys, -p port 22 */
		char *argv[] = {"dropbear", "-F", "-E", "-R", "-p", "22", NULL};
		char *envp[] = {"PATH=" SSH_DIR "/bin:/usr/bin:/bin:/usr/sbin:/sbin", "HOME=/var/root", NULL};
		pid_t pid = 0;
		int r = posix_spawn(&pid, bin, &fa, &at, argv, envp);
		posix_spawn_file_actions_destroy(&fa);
		posix_spawnattr_destroy(&at);
		if (r != 0) {
			ssh_log("spawn %s: error %d", bin, r);
			sleep(10);
			continue;
		}
		ssh_log("dropbear started, pid %d (192.168.7.2 port 22, log %s/dropbear.log)", pid, SSH_DIR);
		int status = 0;
		while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {
		}
		ssh_log("dropbear %d exited, status %#x", pid, status);
		sleep(5);
	}
	return NULL;
}

__attribute__((constructor)) static void
sweet_ssh_start(void)
{
	if (strcmp(getprogname(), "backboardd") != 0) {
		return;
	}
	pthread_t t;
	pthread_attr_t a;
	pthread_attr_init(&a);
	pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);
	if (pthread_create(&t, &a, ssh_thread, NULL) != 0) {
		ssh_log("thread failed");
	}
	pthread_attr_destroy(&a);
}
