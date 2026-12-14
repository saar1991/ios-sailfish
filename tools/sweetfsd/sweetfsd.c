/*
 * sweetfsd: the WP210 modem's file service on iOS (the job ccci_fsd, the fsd_main thread of Android's
 * ccci_mdinit, does on Android).
 *
 * The modem (MT6895 MD1) keeps its NVRAM (IMEI, RF calibration, network settings) on the AP and reaches it
 * through the CCCI FS channel with DOS-like file operations. The kernel (xnu 0341, wp210_md.c, "md 6")
 * hands every file request packet to this program through /dev/sweetccci and sends its replies back:
 *   read():  one packet = ccci_header {u32 data0 (bit 31: more fragments follow), u32 length, u16 channel,
 *            u16 sequence, u32 reserved (request slot)} + data
 *   write(): one reply packet; the kernel sets the length, channel CCCI_FS_TX, sequence and assert bit.
 * A request is u32 op, u32 count, count x {u32 len, data, pad to 4}; a fragmented one continues in further
 * packets of the same slot whose data starts with a 4-byte copy of the op. A reply is op | 0xffff0000 and
 * the result parameters, cut into fragments of 0xd80 bytes after the op, each led by the op.
 *
 * Paths are UTF-16LE DOS paths ("Z:\NVRAM\NVD_IMEI\LD0B_001"); the drive letters map to directories of
 * the root given on the command line (default /var/mobile/modem/nv), in Android's table order:
 *   Z nvdata/md, X protect_f/md, Y protect_s/md, W firmware, V nvdata/md_cmn, U mdlpm, T mdota,
 *   S nvcfg, R etc_md, Q data_de_md
 * (Android: /mnt/vendor/nvdata/md, /mnt/vendor/protect_f/md, ... /vendor/firmware, /data/vendor/mdlpm,
 * /vendor/etc/mdota, /mnt/vendor/nvcfg, /vendor/etc/md, /data/vendor_de/md).
 *
 * Operation semantics, wire formats and error codes follow the protocol as documented by the Plinius
 * mainline port's re-implementation (karagos01/plinius-mainline, ccci_fs.py, for MT6878); this is an
 * independent C implementation. Nothing of the files' contents is ever logged.
 *
 *   usage: sweetfsd [-d] [-v] [-l LOG] [-m FILE] [ROOT [DEVICE]]
 *            -d: detach into its own session (for ssh); -v: log every request;
 *            -l LOG: log into LOG (the previous one is kept as LOG.1), for launchd;
 *            -m FILE: once the device is open, start the modem ("md 6" to /dev/sweetctl) if FILE exists
 *                     (the boot job: -m /var/mobile/modem/autostart);
 *            DEVICE "-": fd 3, for tests
 *          sweetfsd --untar TAR ROOT          unpack the tar made by modem-nvram-copy.sh on Android into ROOT
 *                                             (regular files and folders only; prints counts, never content)
 */
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

/* MediaTek fs_errcode.h */
#define FS_NO_ERROR                     0
#define FS_ERROR_RESERVED               (-1)
#define FS_PARAM_ERROR                  (-2)
#define FS_DRIVE_NOT_FOUND              (-4)
#define FS_TOO_MANY_FILES               (-5)
#define FS_NO_MORE_FILES                (-6)
#define FS_FILE_NOT_FOUND               (-9)
#define FS_INVALID_FILE_HANDLE          (-10)
#define FS_UNSUPPORTED_DRIVER_FUNCTION  (-12)
#define FS_ACCESS_DENIED                (-16)
#define FS_GENERAL_FAILURE              (-18)
#define FS_PATH_NOT_FOUND               (-19)
#define FS_READ_ONLY_ERROR              (-45)
#define FS_PATH_OVER_LEN_ERROR          (-49)

#define FS_READ_ONLY        0x100u
#define FS_CREATE           0x10000u
#define FS_CREATE_ALWAYS    0x20000u
#define FS_COMMITTED        0x1000000u
#define FS_NONBLOCK_MODE    0x10000000u

#define FS_ATTR_READ_ONLY   0x01u
#define FS_ATTR_DIR         0x10u
#define FS_FILE_TYPE        0x04u
#define FS_DIR_TYPE         0x08u
#define FS_RECURSIVE_TYPE   0x10u
#define FS_MOVE_COPY        0x1u
#define FS_MOVE_KILL        0x2u
#define FS_MOVE_OVERWRITE   0x10000u

#define CMPT_OPEN           0x01u
#define CMPT_GETSIZE        0x02u
#define CMPT_SEEK           0x04u
#define CMPT_READ           0x08u
#define CMPT_CLOSE          0x10u
#define CMPT_WRITE          0x20u

#define FS_MORE             (1u << 31)
#define FRAG_DATA           0xd80u
#define RESP                0xffff0000u
#define CCCI_FS_TX          15u
#define MAX_HANDLES         128
#define PATH_MAX_FS         0x1000
#define DOS_ENTRY           0x34
#define DISK_INFO           0x54
#define MAX_PARAMS          16
#define READ_MAX            (1u << 20)
#define PKT_MAX             0x2000

static const struct {
	char letter;
	const char *sub;
} drives[] = {
	{'Z', "nvdata/md"}, {'X', "protect_f/md"}, {'Y', "protect_s/md"}, {'W', "firmware"},
	{'V', "nvdata/md_cmn"}, {'U', "mdlpm"}, {'T', "mdota"}, {'S', "nvcfg"}, {'R', "etc_md"},
	{'Q', "data_de_md"},
};
#define NDRIVES (int)(sizeof(drives) / sizeof(drives[0]))
static const char *init_dirs[] = {"nvdata", "nvdata/md_cmn", "nvdata/md", "protect_f/md", "protect_s/md"};

static char root[1024];
static char bases[NDRIVES][1100];
static int verbose;
static unsigned long nreq, nerr;

/* ------------------------------------------------------------------------------------------- logging */

static void
logf_(const char *fmt, ...)
{
	struct timeval tv;
	struct tm tm;
	gettimeofday(&tv, NULL);
	localtime_r(&tv.tv_sec, &tm);
	printf("%02d:%02d:%02d.%03d ", tm.tm_hour, tm.tm_min, tm.tm_sec, (int)(tv.tv_usec / 1000));
	va_list ap;
	va_start(ap, fmt);
	vprintf(fmt, ap);
	va_end(ap);
	putchar('\n');
	fflush(stdout);
}

/* ------------------------------------------------------------------------------------------ handles */

struct handle {
	int used;
	int fd;                 /* regular file, or -1 */
	DIR *dir;               /* FindFirst / FindNext */
	uint32_t flags;
	int dirty;
	char path[PATH_MAX_FS];
	char sdir[PATH_MAX_FS];
	char pattern[256];
	uint32_t attr, mask;
};
static struct handle H[MAX_HANDLES + 1];

static int
alloc_handle(void)
{
	for (int h = 1; h <= MAX_HANDLES; h++) {
		if (!H[h].used) {
			memset(&H[h], 0, sizeof(H[h]));
			H[h].fd = -1;
			return h;
		}
	}
	logf_("GetFreeHandle: file handle table is full");
	return -1;
}

static struct handle *
get_handle(int32_t h)
{
	if (h < 1 || h > MAX_HANDLES || !H[h].used) {
		return NULL;
	}
	return &H[h];
}

/* ---------------------------------------------------------------------------------------- helpers */

struct param {
	const uint8_t *p;
	uint32_t len;
};

static uint32_t
le32(const uint8_t *p)
{
	return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static void
put32(uint8_t *p, uint32_t v)
{
	p[0] = (uint8_t)v;
	p[1] = (uint8_t)(v >> 8);
	p[2] = (uint8_t)(v >> 16);
	p[3] = (uint8_t)(v >> 24);
}

static uint32_t
u32p(const struct param *a, int n, int i)
{
	if (i >= n) {
		return 0;
	}
	uint8_t b[4] = {0};
	memcpy(b, a[i].p, a[i].len < 4 ? a[i].len : 4);
	return le32(b);
}

static uint32_t
u8p(const struct param *a, int n, int i)
{
	return (i < n && a[i].len) ? a[i].p[0] : 0;
}

static int32_t
errno_to_fs(int e)
{
	switch (e) {
	case EMFILE:
		return FS_TOO_MANY_FILES;
	case EACCES:
		return FS_ACCESS_DENIED;
	case ENOENT:
		return FS_FILE_NOT_FOUND;
	default:
		return FS_GENERAL_FAILURE;
	}
}

/* FS_ConvWcsToCs + drive mapping: the low byte of each UTF-16 unit, '\' -> '/', ".." refused */
static int32_t
host_path(const struct param *pp, char *out, char *letter, char *dos)
{
	char cs[PATH_MAX_FS];
	uint32_t n = 0;
	for (uint32_t i = 0; i + 1 < pp->len; i += 2) {
		char c = (char)pp->p[i];
		if (c == 0) {
			if (n) {
				break;
			}
			continue;
		}
		if (n >= PATH_MAX_FS - 4) {
			break;
		}
		if (c == '\\') {
			c = '/';
		}
		if (c == '.' && n && cs[n - 1] == '.') {
			cs[n] = 0;
			logf_("can't use relative path for security: %s", cs);
			return FS_ACCESS_DENIED;
		}
		cs[n++] = c;
	}
	cs[n] = 0;
	if (dos) {
		snprintf(dos, 300, "%s", cs);
	}
	if (n < 2 || cs[1] != ':') {
		logf_("file path not found: %s", cs);
		return FS_PATH_NOT_FOUND;
	}
	for (int d = 0; d < NDRIVES; d++) {
		if (drives[d].letter == cs[0]) {
			if (strlen(bases[d]) + n - 2 >= PATH_MAX_FS) {
				return FS_PATH_OVER_LEN_ERROR;
			}
			snprintf(out, PATH_MAX_FS, "%s%s", bases[d], cs + 2);
			if (letter) {
				*letter = cs[0];
			}
			return 0;
		}
	}
	logf_("drive not found: %s", cs);
	return FS_PATH_NOT_FOUND;
}

static void
sync_dir_of(const char *path)
{
	char d[PATH_MAX_FS];
	snprintf(d, sizeof(d), "%s", path);
	char *s = strrchr(d, '/');
	if (!s) {
		return;
	}
	if (s == d) {
		s[1] = 0;
	} else {
		*s = 0;
	}
	int fd = open(d, O_RDONLY);
	if (fd >= 0) {
		fsync(fd);
		close(fd);
	}
}

static int
base_of(char letter)
{
	for (int d = 0; d < NDRIVES; d++) {
		if (drives[d].letter == letter) {
			return d;
		}
	}
	return -1;
}

static int32_t
cluster_size(uint32_t code)
{
	if (code < 0x51 || code > 0x5a) {
		return FS_DRIVE_NOT_FOUND;
	}
	int d = base_of((char)code);
	struct statvfs st;
	if (d < 0 || statvfs(bases[d], &st) != 0) {
		return FS_GENERAL_FAILURE;
	}
	return (int32_t)st.f_bsize;
}

/* FS_IsReadOnly: 1 when only read permission bits are set */
static int32_t
is_read_only(const char *path)
{
	struct stat st;
	if (stat(path, &st) != 0) {
		return errno_to_fs(errno);
	}
	if (st.st_mode & 0222 || st.st_mode & 0111) {
		return 0;
	}
	return (st.st_mode & 0444) ? 1 : 0;
}

static int32_t
attributes(const char *path)
{
	int32_t ro = is_read_only(path);
	if (ro < 0) {
		return ro;
	}
	struct stat st;
	if (stat(path, &st) != 0) {
		return errno_to_fs(errno);
	}
	return (int32_t)((ro == 1 ? FS_ATTR_READ_ONLY : 0) | (S_ISDIR(st.st_mode) ? FS_ATTR_DIR : 0));
}

static int
pat_match(const char *p, const char *n)
{
	if (!*p) {
		return !*n;
	}
	if (*p == '*') {
		return pat_match(p + 1, n) || (*n && pat_match(p, n + 1));
	}
	if (*p == '?') {
		return *n && pat_match(p + 1, n + 1);
	}
	return *n && *n == *p && pat_match(p + 1, n + 1);
}

/* FS_EntryLinuxToDos's date/time, stock quirks kept (month holds mday & 0xf, seconds not halved) */
static uint32_t
dos_datetime(time_t t)
{
	struct tm tm;
	localtime_r(&t, &tm);
	uint64_t v = (uint64_t)(tm.tm_sec & 0x1f) | (uint64_t)(tm.tm_min & 0x3f) << 5 | (uint64_t)(tm.tm_hour & 0x1f) << 11;
	v |= (uint64_t)tm.tm_year << 25;
	v = (v & ~(0xfull << 21)) | (uint64_t)(tm.tm_mday & 0xf) << 21;
	v = (v & ~(0x1full << 16)) | (uint64_t)(tm.tm_mday & 0x1f) << 16;
	return (uint32_t)(v + 0x60000000u);
}

/* ------------------------------------------------------------------------------------- reply stream */

static uint8_t *rbuf;           /* op, count, params */
static uint32_t rlen, rcount;
static uint32_t rcap;

static void
rinit(uint32_t op)
{
	rlen = 8;
	rcount = 0;
	put32(rbuf, op | RESP);
}

static void
rparam(const void *d, uint32_t n)
{
	uint32_t need = rlen + 4 + ((n + 3) & ~3u);
	if (need > rcap) {
		logf_("reply too large (%u bytes): parameter dropped", need);
		return;
	}
	put32(rbuf + rlen, n);
	if (n) {
		memcpy(rbuf + rlen + 4, d, n);
	}
	memset(rbuf + rlen + 4 + n, 0, ((n + 3) & ~3u) - n);
	rlen = need;
	rcount++;
}

static void
ri32(int32_t v)
{
	uint8_t b[4];
	put32(b, (uint32_t)v);
	rparam(b, 4);
}

/* ---------------------------------------------------------------------------------------- file ops */

static int32_t
fs_open(const struct param *path, uint32_t flags, char *dos)
{
	char host[PATH_MAX_FS], letter = 0;
	int32_t r = host_path(path, host, &letter, dos);
	if (r < 0) {
		return r;
	}
	int of = (flags & FS_READ_ONLY) ? O_RDONLY : O_RDWR;
	if (flags & FS_CREATE) {
		of = O_RDWR | O_CREAT;
	}
	if (flags & FS_CREATE_ALWAYS) {
		of = O_RDWR | O_CREAT | O_TRUNC;
	}
	if (flags & FS_NONBLOCK_MODE) {
		of |= O_NONBLOCK;
	}
	int h = alloc_handle();
	if (h < 0) {
		return FS_TOO_MANY_FILES;
	}
	int fd = open(host, of, 0660);
	if (fd < 0) {
		int e = errno;
		if (verbose || e != ENOENT) {
			logf_("  open %s (flags %#x): %s", host, flags, strerror(e));
		}
		return errno_to_fs(e);
	}
	H[h].used = 1;
	H[h].fd = fd;
	H[h].flags = flags;
	snprintf(H[h].path, sizeof(H[h].path), "%s", host);
	return h;
}

static int32_t
fs_seek(int32_t h, int32_t off, uint32_t whence)
{
	struct handle *hd = get_handle(h);
	if (!hd) {
		return FS_INVALID_FILE_HANDLE;
	}
	if (whence >= 3) {
		return FS_PARAM_ERROR;
	}
	if (hd->fd < 0) {
		return FS_GENERAL_FAILURE;
	}
	off_t r = lseek(hd->fd, off, (int)whence);
	if (r < 0) {
		return errno_to_fs(errno);
	}
	return (int32_t)r;
}

static uint8_t *iobuf;

static int32_t
fs_read(int32_t h, uint32_t len, uint32_t *got)
{
	struct handle *hd = get_handle(h);
	*got = 0;
	if (!hd) {
		return FS_INVALID_FILE_HANDLE;
	}
	if (hd->fd < 0) {
		return FS_GENERAL_FAILURE;
	}
	if (len > READ_MAX) {
		len = READ_MAX;
	}
	ssize_t n = read(hd->fd, iobuf, len);
	if (n < 0) {
		return errno_to_fs(errno);
	}
	*got = (uint32_t)n;
	return 0;
}

static int32_t
fs_write(int32_t h, const uint8_t *d, uint32_t len, int32_t *wrote)
{
	struct handle *hd = get_handle(h);
	*wrote = 0;
	if (!hd) {
		return FS_INVALID_FILE_HANDLE;
	}
	if (hd->fd < 0) {
		*wrote = -1;
		return FS_GENERAL_FAILURE;
	}
	ssize_t n = write(hd->fd, d, len);
	if (n < 0) {
		*wrote = -1;
		return errno_to_fs(errno);
	}
	hd->dirty = 1;
	*wrote = (int32_t)n;
	return 0;
}

static int32_t
fs_size(int32_t h, uint32_t *size)
{
	struct handle *hd = get_handle(h);
	struct stat st;
	*size = 0;
	if (!hd) {
		return FS_INVALID_FILE_HANDLE;
	}
	if (hd->fd < 0) {
		return FS_GENERAL_FAILURE;
	}
	if (fstat(hd->fd, &st) != 0) {
		return errno_to_fs(errno);
	}
	*size = (uint32_t)st.st_size;
	return 0;
}

static int32_t
fs_close(int32_t h)
{
	struct handle *hd = get_handle(h);
	if (!hd) {
		return FS_INVALID_FILE_HANDLE;
	}
	if (hd->dir) {
		closedir(hd->dir);
	} else if (hd->fd >= 0) {
		if ((hd->flags & (FS_CREATE | FS_CREATE_ALWAYS | FS_COMMITTED)) || hd->dirty) {
			fsync(hd->fd);
		}
		if (close(hd->fd) != 0) {
			hd->used = 0;
			return errno_to_fs(errno);
		}
		if (hd->flags & (FS_CREATE | FS_CREATE_ALWAYS)) {
			sync_dir_of(hd->path);
		}
	}
	hd->used = 0;
	return 0;
}

static int32_t
fs_close_all(void)
{
	for (int h = 1; h <= MAX_HANDLES; h++) {
		if (!H[h].used) {
			continue;
		}
		if (H[h].dir) {
			closedir(H[h].dir);
		} else if (H[h].fd >= 0) {
			close(H[h].fd);
		}
		H[h].used = 0;
	}
	return 0;
}

/* FS_RecursiveSearch: entries (files / dirs by mode) and clusters of the files */
static int32_t
recursive_search(const char *path, uint32_t mode, int64_t *clusters, int32_t cs)
{
	DIR *d = opendir(path);
	int32_t count = 0;
	if (!d) {
		return 0;
	}
	struct dirent *e;
	while ((e = readdir(d)) != NULL) {
		if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) {
			continue;
		}
		char full[PATH_MAX_FS];
		if (strlen(path) + strlen(e->d_name) >= PATH_MAX_FS - 1) {
			closedir(d);
			return FS_PATH_OVER_LEN_ERROR;
		}
		snprintf(full, sizeof(full), "%s/%s", path, e->d_name);
		struct stat st;
		if (stat(full, &st) != 0) {
			continue;
		}
		if (S_ISDIR(st.st_mode)) {
			count += (mode & FS_DIR_TYPE) ? 1 : 0;
			if (mode & FS_RECURSIVE_TYPE) {
				int32_t n = recursive_search(full, mode, clusters, cs);
				if (n < 0) {
					closedir(d);
					return n;
				}
				count += n;
			}
		} else if ((mode & FS_FILE_TYPE) && S_ISREG(st.st_mode)) {
			if (st.st_size > 0 && cs > 0) {
				*clusters += st.st_size / cs + 1;
			}
			count++;
		}
	}
	closedir(d);
	return count;
}

/* FS_RecursiveDelete: number of removed entries or an error */
static int32_t
recursive_delete(const char *path, uint32_t flag)
{
	DIR *d = opendir(path);
	int32_t n = 0;
	if (!d) {
		return 0;
	}
	struct dirent *e;
	while ((e = readdir(d)) != NULL) {
		if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) {
			continue;
		}
		char full[PATH_MAX_FS];
		if (strlen(path) + strlen(e->d_name) >= PATH_MAX_FS - 1) {
			closedir(d);
			return FS_PATH_OVER_LEN_ERROR;
		}
		snprintf(full, sizeof(full), "%s/%s", path, e->d_name);
		struct stat st;
		if (stat(full, &st) != 0) {
			continue;
		}
		if (S_ISDIR(st.st_mode)) {
			if (flag & FS_RECURSIVE_TYPE) {
				int32_t r = recursive_delete(full, flag);
				if (r < 0) {
					closedir(d);
					return r;
				}
				n += r;
			}
			if (flag & FS_DIR_TYPE) {
				if (rmdir(full) != 0) {
					closedir(d);
					return errno_to_fs(errno);
				}
				n++;
			}
		} else if ((flag & FS_FILE_TYPE) && S_ISREG(st.st_mode)) {
			if (unlink(full) != 0) {
				closedir(d);
				return errno_to_fs(errno);
			}
			n++;
		}
	}
	closedir(d);
	char dot[PATH_MAX_FS];
	snprintf(dot, sizeof(dot), "%s/.", path);
	sync_dir_of(dot);
	return n;
}

static int32_t
require_dir(const char *host)
{
	struct stat st;
	if (stat(host, &st) != 0) {
		return errno_to_fs(errno);
	}
	return S_ISDIR(st.st_mode) ? 0 : FS_PARAM_ERROR;
}

static int32_t
fs_xdelete(const struct param *p, uint32_t flag)
{
	char host[PATH_MAX_FS];
	int32_t r = host_path(p, host, NULL, NULL);
	if (r < 0) {
		return r;
	}
	if (!(flag & 0x1cu) || (flag & ~0x1cu)) {
		return FS_PARAM_ERROR;
	}
	if ((r = require_dir(host)) < 0) {
		return r;
	}
	int32_t n = recursive_delete(host, flag);
	if (n < 0) {
		return n;
	}
	if ((flag & (FS_DIR_TYPE | FS_RECURSIVE_TYPE)) == (FS_DIR_TYPE | FS_RECURSIVE_TYPE)) {
		if (rmdir(host) != 0) {
			return errno_to_fs(errno);
		}
		sync_dir_of(host);
		n++;
	}
	return n;
}

static int32_t
fs_delete(const struct param *p)
{
	char host[PATH_MAX_FS];
	int32_t r = host_path(p, host, NULL, NULL);
	if (r < 0) {
		return r;
	}
	if (unlink(host) != 0) {
		return errno_to_fs(errno);
	}
	sync_dir_of(host);
	return 0;
}

static int32_t
mode_test(const char *path, int dir)
{
	struct stat st;
	if (stat(path, &st) != 0) {
		return errno_to_fs(errno);
	}
	return dir ? S_ISDIR(st.st_mode) : S_ISREG(st.st_mode);
}

static int32_t
fs_move(const struct param *ps, const struct param *pd, uint32_t flag)
{
	char src[PATH_MAX_FS], dst[PATH_MAX_FS];
	int32_t r = host_path(ps, src, NULL, NULL);
	if (r < 0) {
		return r;
	}
	if ((r = host_path(pd, dst, NULL, NULL)) < 0) {
		return r;
	}
	if (!strcmp(src, dst) || !(flag & 3u) || (flag & 0xfffefffcu)) {
		return FS_PARAM_ERROR;
	}
	if ((flag & FS_MOVE_KILL) && is_read_only(src) > 0) {
		return FS_READ_ONLY_ERROR;
	}
	int32_t ret = FS_GENERAL_FAILURE;
	if (flag & FS_MOVE_OVERWRITE) {
		if (is_read_only(dst) > 0) {
			return FS_READ_ONLY_ERROR;
		}
		if (mode_test(dst, 1) > 0) {
			if ((ret = fs_xdelete(pd, 0x1c)) < 0) {
				return ret;
			}
		} else if (mode_test(dst, 0) > 0) {
			if ((ret = fs_delete(pd)) < 0) {
				return ret;
			}
		}
	}
	if (!(flag & FS_MOVE_COPY)) {
		return ret;             /* stock only logs FS_MOVE_KILL; the source stays */
	}
	int in = open(src, O_RDONLY);
	if (in < 0) {
		return errno_to_fs(errno);
	}
	int out = open(dst, O_WRONLY | O_CREAT | O_TRUNC, 0770);
	if (out < 0) {
		int e = errno;
		close(in);
		return errno_to_fs(e);
	}
	ssize_t n;
	int32_t res = 0;
	while ((n = read(in, iobuf, READ_MAX)) > 0) {
		if (write(out, iobuf, (size_t)n) != n) {
			res = FS_ERROR_RESERVED;
			break;
		}
	}
	if (n < 0) {
		res = errno_to_fs(errno);
	}
	fsync(out);
	close(out);
	close(in);
	sync_dir_of(dst);
	return res;
}

/* FindFirst / FindNext: the 0x34-byte FS_DOSDirEntry and the UTF-16 name */
static void
dos_entry(const char *path, uint32_t name_len, uint32_t maxlen, uint8_t *e)
{
	struct stat st;
	memset(e, 0, DOS_ENTRY);
	time_t mt = 0;
	uint32_t size = 0;
	if (stat(path, &st) == 0) {
		mt = st.st_mtime;
		size = (uint32_t)st.st_size;
	}
	e[0x0b] = (uint8_t)attributes(path);
	e[0x0c] = name_len < maxlen ? 1 : 0;
	uint32_t dt = dos_datetime(mt);
	put32(e + 0x0e, dt);
	put32(e + 0x16, dt);
	put32(e + 0x1c, size);
}

static uint32_t
cs_to_wcs(const char *name, uint32_t maxlen, uint8_t *out)
{
	uint32_t len = (uint32_t)strlen(name);
	if (maxlen == 0) {
		return 0;
	}
	uint32_t count = len < maxlen ? len : maxlen - 1;
	if (count == 0) {
		return 0;
	}
	if (count > 1000) {
		count = 1000;
	}
	for (uint32_t i = 0; i < count; i++) {
		out[2 * i] = (uint8_t)(name[i] == '/' ? '\\' : name[i]);
		out[2 * i + 1] = 0;
	}
	out[2 * count] = out[2 * count + 1] = 0;
	return 2 * count + 2;
}

static int32_t
next_match(struct handle *hd, uint32_t maxlen, uint8_t *entry, uint8_t *wname, uint32_t *wlen)
{
	struct dirent *e;
	memset(entry, 0, DOS_ENTRY);
	*wlen = 0;
	while ((e = readdir(hd->dir)) != NULL) {
		if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) {
			continue;
		}
		if (!pat_match(hd->pattern, e->d_name)) {
			continue;
		}
		if (strlen(hd->sdir) + 1 + strlen(e->d_name) > PATH_MAX_FS - 1) {
			return FS_PATH_OVER_LEN_ERROR;
		}
		char full[PATH_MAX_FS];
		snprintf(full, sizeof(full), "%s/%s", hd->sdir, e->d_name);
		uint32_t fa = (uint32_t)attributes(full);
		if ((hd->attr & ~fa) || (fa & hd->mask)) {
			continue;
		}
		snprintf(hd->path, sizeof(hd->path), "%s", full);
		dos_entry(full, (uint32_t)strlen(e->d_name), maxlen, entry);
		*wlen = cs_to_wcs(e->d_name, maxlen, wname);
		return 0;
	}
	return FS_NO_MORE_FILES;
}

/* ------------------------------------------------------------------------------------------ dispatch */

static const char *
op_name(uint32_t op)
{
	static const char *n[] = {"Open", "Seek", "Read", "Write", "Close", "CloseAll", "CreateDir", "RemoveDir",
		"GetFileSize", "GetFolderSize", "Rename", "Move", "Count", "GetDiskInfo", "Delete", "GetAttributes",
		"OpenHint", "FindFirst", "FindNext", "FindClose", "LockFAT", "UK", "Shutdown", "XDelete", "CDF",
		"GetDrive", "GetClusterSize", "SDF", "OTPWrite", "OTPRead", "OTPQueryLength", "OTPLock", "Restore",
		"CMPT_Read", "BinRegionAccess", "CMPT_Write", "GetFileDetail", "CMPT_Read_EX"};
	if (op >= 0x1001 && op <= 0x1026) {
		return n[op - 0x1001];
	}
	return "unknown";
}

static void
cmpt_words(const struct param *a, int n, int i, uint32_t *w)
{
	uint8_t b[64] = {0};
	if (i < n) {
		memcpy(b, a[i].p, a[i].len < 64 ? a[i].len : 64);
	}
	for (int k = 0; k < 16; k++) {
		w[k] = le32(b + 4 * k);
	}
}

/* GETSIZE / SEEK / READ of CMPT_Read(_EX); on failure the file is closed */
static int
cmpt_read_steps(int32_t h, const uint32_t *w, uint32_t *done, int32_t *err, uint32_t *size, uint32_t *got)
{
	*got = 0;
	if (w[0] & CMPT_GETSIZE) {
		int32_t r = fs_size(h, size);
		if (r < 0) {
			fs_close(h);
			*err = r;
			return 0;
		}
		*done |= CMPT_GETSIZE;
	}
	if (w[0] & CMPT_SEEK) {
		int32_t r = fs_seek(h, (int32_t)w[5], w[6]);
		if (r < 0) {
			fs_close(h);
			*err = r;
			return 0;
		}
		*done |= CMPT_SEEK;
	}
	if (w[0] & CMPT_READ) {
		int32_t r = fs_read(h, w[8], got);
		if (r < 0) {
			fs_close(h);
			*err = r;
			*got = 0;
			return 0;
		}
		*done |= CMPT_READ;
	}
	return 1;
}

static void
handle_request(uint32_t op, const struct param *a, int n)
{
	char dos[300] = "", host[PATH_MAX_FS];
	int32_t ret = 0;
	uint8_t empty[DOS_ENTRY] = {0};
	rinit(op);
	nreq++;
	switch (op) {
	case 0x1001:            /* Open: path, flags -> handle */
	case 0x1011: {          /* OpenHint: path, flags, hint[8] -> handle, hint */
		uint32_t flags = u32p(a, n, 1);
		ret = n >= 1 ? fs_open(&a[0], flags, dos) : FS_PARAM_ERROR;
		ri32(ret);
		if (op == 0x1011) {
			uint8_t hint[8] = {0};
			if (n >= 3) {
				memcpy(hint, a[2].p, a[2].len < 8 ? a[2].len : 8);
			}
			rparam(hint, 8);
		}
		logf_("%s %s flags %#x -> %d", op_name(op), dos, flags, ret);
		break;
	}
	case 0x1002:            /* Seek: handle, offset, whence -> position */
		ret = fs_seek((int32_t)u32p(a, n, 0), (int32_t)u32p(a, n, 1), u32p(a, n, 2));
		ri32(ret);
		if (verbose || ret < 0) {
			logf_("Seek %d %d/%u -> %d", u32p(a, n, 0), (int32_t)u32p(a, n, 1), u32p(a, n, 2), ret);
		}
		break;
	case 0x1003: {          /* Read: handle, length -> ret, nread, data */
		uint32_t got = 0;
		ret = fs_read((int32_t)u32p(a, n, 0), u32p(a, n, 1), &got);
		ri32(ret);
		ri32((int32_t)got);
		rparam(iobuf, got);
		if (verbose || ret < 0) {
			logf_("Read %d %u -> %d, %u bytes", u32p(a, n, 0), u32p(a, n, 1), ret, got);
		}
		break;
	}
	case 0x1004: {          /* Write: handle, data, length -> ret, written */
		int32_t wrote = 0;
		uint32_t len = u32p(a, n, 2);
		if (n < 2 || len > a[1].len) {
			len = n >= 2 ? a[1].len : 0;
		}
		ret = n >= 2 ? fs_write((int32_t)u32p(a, n, 0), a[1].p, len, &wrote) : FS_PARAM_ERROR;
		ri32(ret);
		ri32(wrote);
		if (verbose || ret < 0) {
			logf_("Write %d %u -> %d, %d bytes", u32p(a, n, 0), len, ret, wrote);
		}
		break;
	}
	case 0x1005:            /* Close */
		ret = fs_close((int32_t)u32p(a, n, 0));
		ri32(ret);
		if (verbose || ret < 0) {
			logf_("Close %d -> %d", u32p(a, n, 0), ret);
		}
		break;
	case 0x1006:            /* CloseAll */
		ri32(fs_close_all());
		logf_("CloseAll");
		break;
	case 0x1017:            /* Shutdown: no reply parameters */
		fs_close_all();
		logf_("Shutdown");
		break;
	case 0x1007:            /* CreateDir */
	case 0x1008:            /* RemoveDir */
	case 0x100f:            /* Delete */
	case 0x1010:            /* GetAttributes */
	case 0x1021: {          /* Restore (no bin region here) */
		char letter = 0;
		ret = n >= 1 ? host_path(&a[0], host, &letter, dos) : FS_PARAM_ERROR;
		if (ret == 0) {
			if (op == 0x1007) {
				if (letter == 'U') {
					mkdir(bases[base_of('U')], 0770);
				}
				ret = mkdir(host, 0770) == 0 ? 0 : errno_to_fs(errno);
				if (ret == 0) {
					sync_dir_of(host);
				}
			} else if (op == 0x1008) {
				ret = rmdir(host) == 0 ? 0 : errno_to_fs(errno);
				if (ret == 0) {
					sync_dir_of(host);
				}
			} else if (op == 0x100f) {
				ret = unlink(host) == 0 ? 0 : errno_to_fs(errno);
				if (ret == 0) {
					sync_dir_of(host);
				}
			} else if (op == 0x1010) {
				ret = attributes(host);
			} else {
				ret = FS_GENERAL_FAILURE;
			}
		}
		ri32(ret);
		logf_("%s %s -> %d", op_name(op), dos, ret);
		break;
	}
	case 0x1009: {          /* GetFileSize: handle -> ret, size */
		uint32_t size = 0;
		ret = fs_size((int32_t)u32p(a, n, 0), &size);
		ri32(ret);
		ri32((int32_t)size);
		if (verbose || ret < 0) {
			logf_("GetFileSize %d -> %d, %u", u32p(a, n, 0), ret, size);
		}
		break;
	}
	case 0x100a:            /* GetFolderSize: path, flag */
	case 0x100d: {          /* Count: path, flag */
		char letter = 0;
		uint32_t flag = u32p(a, n, 1);
		ret = n >= 1 ? host_path(&a[0], host, &letter, dos) : FS_PARAM_ERROR;
		if (ret == 0) {
			ret = require_dir(host);
		}
		if (ret == 0) {
			int64_t clusters = 0;
			if (op == 0x100d) {
				ret = recursive_search(host, flag, &clusters, cluster_size('Z'));
			} else {
				int32_t cs = cluster_size((uint32_t)letter);
				int32_t c = recursive_search(host, FS_FILE_TYPE | FS_DIR_TYPE | FS_RECURSIVE_TYPE, &clusters,
				    cluster_size('Z'));
				ret = c < 0 ? c : (int32_t)(uint32_t)(clusters * (flag == 2 ? 1 : cs));
			}
		}
		ri32(ret);
		logf_("%s %s %#x -> %d", op_name(op), dos, flag, ret);
		break;
	}
	case 0x100b: {          /* Rename: old, new */
		char dst[PATH_MAX_FS], dos2[300] = "";
		ret = n >= 2 ? host_path(&a[0], host, NULL, dos) : FS_PARAM_ERROR;
		if (ret == 0) {
			ret = host_path(&a[1], dst, NULL, dos2);
		}
		if (ret == 0) {
			ret = rename(host, dst) == 0 ? 0 : errno_to_fs(errno);
			if (ret == 0) {
				sync_dir_of(dst);
				sync_dir_of(host);
			}
		}
		ri32(ret);
		logf_("Rename %s -> %s: %d", dos, dos2, ret);
		break;
	}
	case 0x100c:            /* Move: src, dst, flag */
		ret = n >= 2 ? fs_move(&a[0], &a[1], u32p(a, n, 2)) : FS_PARAM_ERROR;
		ri32(ret);
		logf_("Move flag %#x -> %d", u32p(a, n, 2), ret);
		break;
	case 0x1018:            /* XDelete: path, flag */
		ret = n >= 1 ? fs_xdelete(&a[0], u32p(a, n, 1)) : FS_PARAM_ERROR;
		if (n >= 1) {
			host_path(&a[0], host, NULL, dos);
		}
		ri32(ret);
		logf_("XDelete %s %#x -> %d", dos, u32p(a, n, 1), ret);
		break;
	case 0x100e: {          /* GetDiskInfo -> ret, FS_DiskInfo */
		uint8_t info[DISK_INFO] = {0};
		struct statvfs st;
		if (statvfs(bases[0], &st) != 0) {
			ri32(FS_ERROR_RESERVED);
		} else {
			put32(info + 0x30, 0x200);
			put32(info + 0x34, (uint32_t)(st.f_bsize >> 9));
			put32(info + 0x38, (uint32_t)st.f_blocks);
			put32(info + 0x40, 0x200);
			ri32(0);
		}
		rparam(info, DISK_INFO);
		logf_("GetDiskInfo");
		break;
	}
	case 0x1012: {          /* FindFirst: pattern, attr, mask, maxlen -> handle, entry, name */
		uint32_t attr = u8p(a, n, 1), mask = u8p(a, n, 2), maxlen = u32p(a, n, 3);
		uint8_t entry[DOS_ENTRY], wname[2100];
		uint32_t wlen = 0;
		ret = n >= 1 ? host_path(&a[0], host, NULL, dos) : FS_PARAM_ERROR;
		char *slash = ret == 0 ? strrchr(host, '/') : NULL;
		if (ret == 0 && (!slash || slash == host)) {
			ret = FS_PATH_NOT_FOUND;
		}
		if (ret == 0 && strlen(slash + 1) >= 0x100) {
			ret = FS_PATH_OVER_LEN_ERROR;
		}
		if (ret < 0) {
			ri32(ret);
			rparam(empty, DOS_ENTRY);
			rparam(NULL, 0);
			logf_("FindFirst %s -> %d", dos, ret);
			break;
		}
		int h = alloc_handle();
		if (h < 0) {
			ri32(FS_TOO_MANY_FILES);
			rparam(empty, DOS_ENTRY);
			rparam(NULL, 0);
			break;
		}
		struct handle *hd = &H[h];
		snprintf(hd->pattern, sizeof(hd->pattern), "%s", slash + 1);
		*slash = 0;
		snprintf(hd->sdir, sizeof(hd->sdir), "%s", host);
		hd->attr = attr;
		hd->mask = mask;
		hd->dir = opendir(hd->sdir);
		if (!hd->dir) {
			ret = errno_to_fs(errno);
			ri32(ret);
			rparam(empty, DOS_ENTRY);
			rparam(NULL, 0);
			logf_("FindFirst %s -> %d (directory)", dos, ret);
			break;
		}
		ret = next_match(hd, maxlen, entry, wname, &wlen);
		if (ret < 0) {
			closedir(hd->dir);
			ri32(ret);
			rparam(entry, DOS_ENTRY);
			rparam(NULL, 0);
		} else {
			hd->used = 1;
			ri32(h);
			rparam(entry, DOS_ENTRY);
			rparam(wname, wlen);
		}
		logf_("FindFirst %s attr %#x mask %#x -> %d%s%s", dos, attr, mask, ret < 0 ? ret : h, ret < 0 ? "" : " ",
		    ret < 0 ? "" : strrchr(hd->path, '/') + 1);
		break;
	}
	case 0x1013: {          /* FindNext: handle, maxlen -> ret, entry, name */
		uint8_t entry[DOS_ENTRY], wname[2100];
		uint32_t wlen = 0;
		struct handle *hd = get_handle((int32_t)u32p(a, n, 0));
		if (!hd || !hd->dir) {
			ret = FS_INVALID_FILE_HANDLE;
			ri32(ret);
			rparam(empty, DOS_ENTRY);
			rparam(NULL, 0);
		} else {
			ret = next_match(hd, u32p(a, n, 1), entry, wname, &wlen);
			ri32(ret);
			rparam(entry, DOS_ENTRY);
			rparam(wname, ret < 0 ? 0 : wlen);
		}
		if (verbose || (ret < 0 && ret != FS_NO_MORE_FILES)) {
			logf_("FindNext %d -> %d", u32p(a, n, 0), ret);
		}
		break;
	}
	case 0x1014:            /* FindClose */
		ret = fs_close((int32_t)u32p(a, n, 0));
		ri32(ret);
		if (verbose || ret < 0) {
			logf_("FindClose %d -> %d", u32p(a, n, 0), ret);
		}
		break;
	case 0x1015:            /* LockFAT */
	case 0x1019:            /* CDF */
	case 0x101c:            /* SDF */
		ri32(0);
		logf_("%s -> 0", op_name(op));
		break;
	case 0x1016:            /* UK */
		ri32(1);
		logf_("UK -> 1");
		break;
	case 0x101a: {          /* GetDrive: type, serial, alt_mask -> 'Z' or -2 */
		uint32_t typ = u32p(a, n, 0), serial = u32p(a, n, 1), alt = u32p(a, n, 2);
		int invalid = !(typ & 0x1cu) || (typ & 0xffffffe3u) || (typ != 0x10 && serial > 2) || serial == 0 ||
		    (typ == 0x10 && serial != 1) || (alt != 1 && (alt & 1u)) || (alt != 2 && (alt & 2u));
		ret = (invalid || typ != 4) ? FS_PARAM_ERROR : 'Z';
		ri32(ret);
		logf_("GetDrive %#x %u %#x -> %d", typ, serial, alt, ret);
		break;
	}
	case 0x101b:            /* GetClusterSize: drive letter */
		ret = cluster_size(u32p(a, n, 0));
		ri32(ret);
		logf_("GetClusterSize %c -> %d", (char)u32p(a, n, 0), ret);
		break;
	case 0x101d:            /* OTPWrite */
	case 0x1020:            /* OTPLock */
		ri32(FS_UNSUPPORTED_DRIVER_FUNCTION);
		logf_("%s -> -12 (no OTP)", op_name(op));
		break;
	case 0x101e: {          /* OTPRead: dev, offset, length -> ret, zeros */
		uint32_t len = u32p(a, n, 2);
		if (len > READ_MAX) {
			len = READ_MAX;
		}
		memset(iobuf, 0, len);
		ri32(FS_UNSUPPORTED_DRIVER_FUNCTION);
		rparam(iobuf, len);
		logf_("OTPRead -> -12 (no OTP)");
		break;
	}
	case 0x101f:            /* OTPQueryLength */
		ri32(FS_UNSUPPORTED_DRIVER_FUNCTION);
		ri32(0);
		logf_("OTPQueryLength -> -12 (no OTP)");
		break;
	case 0x1023:            /* BinRegionAccess */
		ri32(FS_PARAM_ERROR);
		logf_("BinRegionAccess -> -2");
		break;
	case 0x1025: {          /* GetFileDetail: path -> ret, {u64 mtime, atime, ctime} */
		uint8_t det[24] = {0};
		struct stat st;
		ret = n >= 1 ? host_path(&a[0], host, NULL, dos) : FS_PARAM_ERROR;
		if (ret == 0) {
			if (stat(host, &st) != 0) {
				ret = errno_to_fs(errno);
			} else {
				uint64_t v[3] = {(uint64_t)st.st_mtime, (uint64_t)st.st_atime, (uint64_t)st.st_ctime};
				for (int i = 0; i < 3; i++) {
					put32(det + 8 * i, (uint32_t)v[i]);
					put32(det + 8 * i + 4, (uint32_t)(v[i] >> 32));
				}
			}
		}
		ri32(ret);
		rparam(det, 24);
		logf_("GetFileDetail %s -> %d", dos, ret);
		break;
	}
	case 0x1022:            /* CMPT_Read: path, req -> {done, err}, size, nread, data */
	case 0x1026: {          /* CMPT_Read_EX: ... + handle */
		uint32_t w[16], done = 0, size, got = 0;
		int32_t err = 0, h, hout = -1;
		cmpt_words(a, n, 1, w);
		size = w[4];
		if (w[0] & CMPT_OPEN) {
			h = n >= 1 ? fs_open(&a[0], w[3], dos) : FS_PARAM_ERROR;
			done = CMPT_OPEN;
		} else {
			h = op == 0x1026 ? (int32_t)w[10] : -1;
			if (n >= 1) {
				host_path(&a[0], host, NULL, dos);
			}
		}
		if (h < 0) {
			done = 0;
			err = (w[0] & CMPT_OPEN) ? h : (op == 0x1022 ? FS_GENERAL_FAILURE : FS_ERROR_RESERVED);
		} else {
			int ok = cmpt_read_steps(h, w, &done, &err, &size, &got);
			if (op == 0x1022 && ok) {
				int32_t r = fs_close(h);
				if (!(w[0] & CMPT_CLOSE)) {
					logf_("cmpt_Read, miss close flag");
				} else if (r < 0) {
					err = r;
				} else {
					done |= CMPT_CLOSE;
				}
			} else if (op == 0x1026 && ok && (w[0] & CMPT_CLOSE)) {
				int32_t r = fs_close(h);
				if (r < 0) {
					ok = 0;
					err = r;
				} else {
					done |= CMPT_CLOSE;
				}
			}
			hout = (op == 0x1026 && ok) ? h : -1;
		}
		uint8_t de[8];
		put32(de, done);
		put32(de + 4, (uint32_t)err);
		rparam(de, 8);
		ri32((int32_t)size);
		ri32((int32_t)got);
		rparam(iobuf, got);
		if (op == 0x1026) {
			ri32(hout);
		}
		logf_("%s %s ops %#x len %u -> done %#x err %d, %u bytes", op_name(op), dos, w[0], w[8], done, err, got);
		ret = err;
		break;
	}
	case 0x1024: {          /* CMPT_Write: path, req, data -> {done, err}, handle, written */
		uint32_t w[16], done = 0;
		int32_t err = 0, h, written = 0;
		cmpt_words(a, n, 1, w);
		h = (int32_t)w[8];
		uint8_t de[8];
		if (h < 0) {
			if (!(w[0] & CMPT_OPEN)) {
				err = FS_PARAM_ERROR;
				goto cw_out;
			}
			h = n >= 1 ? fs_open(&a[0], w[3], dos) : FS_PARAM_ERROR;
			if (h < 0) {
				err = h;
				h = -1;
				goto cw_out;
			}
			done = CMPT_OPEN;
		}
		if (w[0] & CMPT_SEEK) {
			int32_t r = fs_seek(h, (int32_t)w[4], w[5]);
			if (r < 0) {
				fs_close(h);
				err = r;
				goto cw_out;
			}
			done |= CMPT_SEEK;
		}
		if (w[0] & CMPT_WRITE) {
			uint32_t len = w[7];
			if (n < 3) {
				len = 0;
			} else if (len > a[2].len) {
				len = a[2].len;
			}
			int32_t r = fs_write(h, n >= 3 ? a[2].p : NULL, len, &written);
			if (r < 0) {
				fs_close(h);
				err = r;
				goto cw_out;
			}
			done |= CMPT_WRITE;
		}
		if (w[0] & CMPT_CLOSE) {
			int32_t r = fs_close(h);
			if (r < 0) {
				err = r;
				goto cw_out;
			}
			done |= CMPT_CLOSE;
		}
cw_out:
		put32(de, done);
		put32(de + 4, (uint32_t)err);
		rparam(de, 8);
		ri32(h);
		ri32(written);
		logf_("CMPT_Write %s ops %#x len %u -> done %#x err %d, %d bytes", dos, w[0], w[7], done, err, written);
		ret = err;
		break;
	}
	default:
		ri32(FS_PARAM_ERROR);
		logf_("unknown file op %#x (%d parameters) -> -2", op, n);
		ret = FS_PARAM_ERROR;
		break;
	}
	if (ret < 0 && ret != FS_FILE_NOT_FOUND && ret != FS_NO_MORE_FILES) {
		nerr++;
	}
}

/* ---------------------------------------------------------------------------------------- transport */

static int dev = -1;

static int
send_packet(const uint8_t *p, uint32_t len)
{
	for (int tries = 0; tries < 2000; tries++) {
		ssize_t w = write(dev, p, len);
		if (w == (ssize_t)len) {
			return 0;
		}
		if (w < 0 && (errno == ENOSPC || errno == EAGAIN || errno == EINTR)) {
			usleep(1000);
			continue;
		}
		logf_("write to the device: %s", w < 0 ? strerror(errno) : "short write");
		return -1;
	}
	logf_("write to the device: the modem's ring stayed full");
	return -1;
}

/* reply stream -> fragments of FRAG_DATA bytes after the op, each led by the op */
static void
send_reply(uint32_t slot)
{
	uint8_t pkt[16 + 4 + FRAG_DATA];
	uint32_t rest = rlen - 4, off = 4;
	put32(rbuf + 4, rcount);
	do {
		uint32_t c = rest > FRAG_DATA ? FRAG_DATA : rest;
		put32(pkt + 0, rest > FRAG_DATA ? FS_MORE : 0);
		put32(pkt + 4, 0);
		put32(pkt + 8, CCCI_FS_TX);
		put32(pkt + 12, slot);
		memcpy(pkt + 16, rbuf, 4);
		memcpy(pkt + 20, rbuf + off, c);
		if (send_packet(pkt, 20 + c) != 0) {
			return;
		}
		off += c;
		rest -= c;
	} while (rest);
}

struct partial {
	int used;
	uint32_t slot;
	uint8_t *buf;
	uint32_t len, cap;
};
static struct partial parts[8];

static void
serve_packet(const uint8_t *pkt, uint32_t n)
{
	uint32_t d0 = le32(pkt), len = le32(pkt + 4), slot = le32(pkt + 12);
	if (len > n || len < 16) {
		len = n;
	}
	const uint8_t *body = pkt + 16;
	uint32_t blen = len - 16;
	struct partial *pa = NULL;
	for (int i = 0; i < 8; i++) {
		if (parts[i].used && parts[i].slot == slot) {
			pa = &parts[i];
		}
	}
	if (pa) {
		if (blen > 4) {         /* continuation: a copy of the op, then data */
			if (pa->len + blen - 4 > pa->cap) {
				pa->cap = (pa->len + blen) * 2;
				pa->buf = realloc(pa->buf, pa->cap);
			}
			memcpy(pa->buf + pa->len, body + 4, blen - 4);
			pa->len += blen - 4;
		}
	} else {
		for (int i = 0; i < 8 && !pa; i++) {
			if (!parts[i].used) {
				pa = &parts[i];
			}
		}
		if (!pa) {
			logf_("too many fragmented requests at once; packet dropped");
			return;
		}
		pa->used = 1;
		pa->slot = slot;
		pa->len = 0;
		if (pa->cap < blen + 64) {
			pa->cap = blen + 0x10000;
			pa->buf = realloc(pa->buf, pa->cap);
		}
		memcpy(pa->buf, body, blen);
		pa->len = blen;
	}
	if (d0 & FS_MORE) {
		return;
	}
	pa->used = 0;
	if (pa->len < 8) {
		logf_("request too short (%u bytes)", pa->len);
		return;
	}
	uint32_t op = le32(pa->buf), cnt = le32(pa->buf + 4), off = 8;
	struct param a[MAX_PARAMS];
	int np = 0;
	for (uint32_t i = 0; i < cnt && np < MAX_PARAMS; i++) {
		if (off + 4 > pa->len) {
			break;
		}
		uint32_t l = le32(pa->buf + off);
		if (l > pa->len - off - 4) {
			logf_("op %#x: parameter %u runs past the request (%u > %u)", op, i, l, pa->len - off - 4);
			break;
		}
		a[np].p = pa->buf + off + 4;
		a[np].len = l;
		np++;
		off += 4 + ((l + 3) & ~3u);
	}
	handle_request(op, a, np);
	send_reply(slot);
}

/* ------------------------------------------------------------------------------------- --untar */

static int
mkdirs(const char *path)
{
	char p[PATH_MAX_FS];
	snprintf(p, sizeof(p), "%s", path);
	for (char *c = p + 1; *c; c++) {
		if (*c == '/') {
			*c = 0;
			if (mkdir(p, 0770) != 0 && errno != EEXIST) {
				return -1;
			}
			*c = '/';
		}
	}
	return (mkdir(p, 0770) != 0 && errno != EEXIST) ? -1 : 0;
}

static uint64_t
tar_num(const uint8_t *f, int n)
{
	uint64_t v = 0;
	if (f[0] & 0x80) {              /* base-256 */
		for (int i = 1; i < n; i++) {
			v = v << 8 | f[i];
		}
		return v;
	}
	for (int i = 0; i < n && f[i]; i++) {
		if (f[i] >= '0' && f[i] <= '7') {
			v = v * 8 + (uint64_t)(f[i] - '0');
		}
	}
	return v;
}

static int
untar(const char *tarp, const char *dest)
{
	FILE *t = fopen(tarp, "rb");
	if (!t) {
		printf("untar: %s: %s\n", tarp, strerror(errno));
		return 1;
	}
	if (mkdirs(dest) != 0) {
		printf("untar: mkdir %s: %s\n", dest, strerror(errno));
		return 1;
	}
	uint8_t h[512], buf[65536];
	char longname[PATH_MAX_FS] = "";
	unsigned long files = 0, dirs = 0, skipped = 0;
	uint64_t bytes = 0;
	int zeros = 0;
	while (fread(h, 1, 512, t) == 512) {
		int allz = 1;
		for (int i = 0; i < 512; i++) {
			if (h[i]) {
				allz = 0;
				break;
			}
		}
		if (allz) {
			if (++zeros == 2) {
				break;
			}
			continue;
		}
		zeros = 0;
		uint64_t size = tar_num(h + 124, 12);
		char type = (char)h[156];
		char name[PATH_MAX_FS];
		if (longname[0]) {
			snprintf(name, sizeof(name), "%s", longname);
			longname[0] = 0;
		} else if (h[345] && !memcmp(h + 257, "ustar", 5)) {
			snprintf(name, sizeof(name), "%.155s/%.100s", (const char *)h + 345, (const char *)h);
		} else {
			snprintf(name, sizeof(name), "%.100s", (const char *)h);
		}
		uint64_t padded = (size + 511) & ~511ull;
		if (type == 'L' || type == 'x') {         /* GNU long name; pax header ("path=") */
			char data[PATH_MAX_FS + 64];
			uint64_t rd = size < sizeof(data) - 1 ? size : sizeof(data) - 1;
			if (fread(data, 1, (size_t)rd, t) != rd) {
				break;
			}
			data[rd] = 0;
			fseeko(t, (off_t)(padded - rd), SEEK_CUR);
			if (type == 'L') {
				snprintf(longname, sizeof(longname), "%s", data);
			} else {
				char *pp = strstr(data, " path=");
				if (pp) {
					pp += 6;
					char *nl = strchr(pp, '\n');
					if (nl) {
						*nl = 0;
					}
					snprintf(longname, sizeof(longname), "%s", pp);
				}
			}
			continue;
		}
		char *rel = name;
		while (rel[0] == '.' && rel[1] == '/') {
			rel += 2;
		}
		while (rel[0] == '/') {
			rel++;
		}
		size_t rl = strlen(rel);
		while (rl && rel[rl - 1] == '/') {
			rel[--rl] = 0;
		}
		int bad = strstr(rel, "..") != NULL;
		char out[PATH_MAX_FS * 2];
		snprintf(out, sizeof(out), "%s/%s", dest, rel);
		if (!rl || bad || (type != '0' && type != 0 && type != '5')) {
			if (rl && type != '5') {
				skipped++;
				if (bad || type == '2' || type == '1') {
					printf("untar: skipped %s (type %c)\n", rel, type ? type : '0');
				}
			}
			fseeko(t, (off_t)padded, SEEK_CUR);
			continue;
		}
		if (type == '5') {
			if (mkdirs(out) == 0) {
				dirs++;
			}
			continue;
		}
		char parent[PATH_MAX_FS * 2];
		snprintf(parent, sizeof(parent), "%s", out);
		char *sl = strrchr(parent, '/');
		if (sl) {
			*sl = 0;
			mkdirs(parent);
		}
		int fd = open(out, O_WRONLY | O_CREAT | O_TRUNC, 0660);
		if (fd < 0) {
			printf("untar: %s: %s\n", out, strerror(errno));
			fseeko(t, (off_t)padded, SEEK_CUR);
			continue;
		}
		uint64_t left = size;
		while (left) {
			size_t c = left < sizeof(buf) ? (size_t)left : sizeof(buf);
			if (fread(buf, 1, c, t) != c) {
				printf("untar: %s: the tar ends early\n", rel);
				close(fd);
				fclose(t);
				return 1;
			}
			if (write(fd, buf, c) != (ssize_t)c) {
				printf("untar: %s: write: %s\n", out, strerror(errno));
				break;
			}
			left -= c;
		}
		fsync(fd);
		close(fd);
		fseeko(t, (off_t)(padded - size), SEEK_CUR);
		files++;
		bytes += size;
	}
	fclose(t);
	printf("untar: %lu files (%llu bytes), %lu folders into %s; %lu other entries skipped\n", files,
	    (unsigned long long)bytes, dirs, dest, skipped);
	return 0;
}

/* -l: the previous run's log becomes LOG.1, this run writes LOG (stdout and stderr) */
static int
open_log(const char *path)
{
	char old[1100];
	snprintf(old, sizeof(old), "%s.1", path);
	if (rename(path, old) != 0 && errno != ENOENT) {
		fprintf(stderr, "sweetfsd: rename %s: %s\n", path, strerror(errno));
	}
	int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_APPEND, 0644);
	if (fd < 0) {
		fprintf(stderr, "sweetfsd: open %s: %s\n", path, strerror(errno));
		return -1;
	}
	fflush(stdout);
	fflush(stderr);
	dup2(fd, 1);
	dup2(fd, 2);
	if (fd > 2) {
		close(fd);
	}
	return 0;
}

/* -m: the boot job starts the modem itself once /dev/sweetccci is open (so no file request is missed),
 * but only while the switch file exists; "md 6" runs once per boot, EBUSY means it already ran */
static void
start_modem(const char *flag)
{
	struct stat st;
	if (stat(flag, &st) != 0) {
		logf_("modem autostart: %s not found, not starting the modem (start it with: echo md 6 > /dev/sweetctl)", flag);
		return;
	}
	int fd = open("/dev/sweetctl", O_WRONLY);
	if (fd < 0) {
		logf_("modem autostart: open /dev/sweetctl: %s", strerror(errno));
		return;
	}
	static const char cmd[] = "md 6\n";
	ssize_t w = write(fd, cmd, sizeof(cmd) - 1);
	int e = errno;
	close(fd);
	if (w == (ssize_t)(sizeof(cmd) - 1)) {
		logf_("modem autostart: md 6 started the modem service");
	} else if (w < 0 && e == EBUSY) {
		logf_("modem autostart: the modem was already started in this boot");
	} else {
		logf_("modem autostart: md 6: %s", w < 0 ? strerror(e) : "short write");
	}
}

static void
on_signal(int sig)
{
	logf_("signal %d: %lu requests served, %lu errors; closing", sig, nreq, nerr);
	fs_close_all();
	_exit(0);
}

int
main(int argc, char **argv)
{
	const char *rt = "/var/mobile/modem/nv", *devp = "/dev/sweetccci";
	int ai = 1;
	if (argc == 4 && !strcmp(argv[1], "--untar")) {
		return untar(argv[2], argv[3]);
	}
	int detach = 0;
	const char *logp = NULL, *autop = NULL;
	for (; ai < argc && argv[ai][0] == '-' && argv[ai][1]; ai++) {
		if (!strcmp(argv[ai], "-v")) {
			verbose = 1;
		} else if (!strcmp(argv[ai], "-d")) {
			detach = 1;
		} else if (!strcmp(argv[ai], "-l") && ai + 1 < argc) {
			logp = argv[++ai];
		} else if (!strcmp(argv[ai], "-m") && ai + 1 < argc) {
			autop = argv[++ai];
		} else {
			fprintf(stderr, "usage: sweetfsd [-d] [-v] [-l LOG] [-m AUTOSTART_FILE] [ROOT [DEVICE]]\n"
			    "       sweetfsd --untar TAR ROOT\n");
			return 2;
		}
	}
	if (detach) {
		pid_t pid = fork();
		if (pid < 0) {
			perror("fork");
			return 1;
		}
		if (pid > 0) {
			fprintf(stderr, "sweetfsd: running as pid %d\n", (int)pid);
			return 0;
		}
		setsid();
	}
	if (logp && open_log(logp) != 0) {
		return 1;
	}
	if (ai < argc) {
		rt = argv[ai++];
	}
	if (ai < argc) {
		devp = argv[ai++];
	}
	setvbuf(stdout, NULL, _IOLBF, 0);
	signal(SIGPIPE, SIG_IGN);
	signal(SIGHUP, SIG_IGN);
	signal(SIGTERM, on_signal);
	signal(SIGINT, on_signal);
	snprintf(root, sizeof(root), "%s", rt);
	for (int d = 0; d < NDRIVES; d++) {
		snprintf(bases[d], sizeof(bases[d]), "%s/%s", root, drives[d].sub);
	}
	for (size_t i = 0; i < sizeof(init_dirs) / sizeof(init_dirs[0]); i++) {
		char p[1200];
		snprintf(p, sizeof(p), "%s/%s", root, init_dirs[i]);
		if (mkdir(p, 0770) != 0 && errno != EEXIST) {
			logf_("FS_Init: mkdir %s: %s", p, strerror(errno));
		}
	}
	rcap = 16 + READ_MAX + 0x10000;
	rbuf = malloc(rcap);
	iobuf = malloc(READ_MAX);
	if (!rbuf || !iobuf) {
		logf_("out of memory");
		return 1;
	}
	logf_("sweetfsd: root %s, device %s%s", root, devp, verbose ? ", verbose" : "");
	for (int d = 0; d < NDRIVES; d++) {
		struct stat st;
		logf_("  %c: %s%s", drives[d].letter, bases[d], stat(bases[d], &st) == 0 ? "" : " (missing)");
	}
	if (!strcmp(devp, "-")) {
		dev = 3;                /* tests: a SOCK_SEQPACKET socket as fd 3 stands in for the device */
	}
	for (int tries = 0; dev < 0; tries++) {
		dev = open(devp, O_RDWR);
		if (dev < 0) {
			if (tries == 0) {
				logf_("open %s: %s (retrying)", devp, strerror(errno));
			}
			sleep(1);
		}
	}
	if (autop) {
		start_modem(autop);
	}
	logf_("waiting for the modem's file requests");
	static uint8_t pkt[PKT_MAX];
	unsigned long idle = 0;
	for (;;) {
		ssize_t n = read(dev, pkt, sizeof(pkt));
		if (n < 0) {
			if (errno == EAGAIN || errno == EINTR) {
				if (++idle % 600 == 0) {
					logf_("idle; %lu requests served so far, %lu errors", nreq, nerr);
				}
				continue;
			}
			logf_("read from the device: %s", strerror(errno));
			sleep(1);
			continue;
		}
		idle = 0;
		if (n >= 16) {
			serve_packet(pkt, (uint32_t)n);
		}
	}
}
