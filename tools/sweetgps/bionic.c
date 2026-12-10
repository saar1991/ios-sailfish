/*
 * sweetgps: the bionic (Android libc) functions libmnl.so imports, on iOS.
 *
 * Linux/bionic and Darwin differ in: errno numbers, open/fcntl flags, signal numbers,
 * sigaction/sigset_t, struct stat/dirent/timeval/sockaddr, clock ids, pthread object
 * sizes (bionic mutex 40 bytes, cond 48), epoll (-> kqueue), timer_create, and the
 * variadic calling convention (Linux AArch64 passes variadic arguments in registers and
 * uses a 32-byte va_list; Darwin puts them on the stack). Variadic entry points come in
 * through lvarargs.S, which builds a Linux va_list; lva_slots() turns that into a Darwin
 * va_list (8-byte stack slots) for the format string.
 */
#include <arpa/inet.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <netinet/in.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/event.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>
#include "sweetgps.h"

char missing_names[2048];
int sg_trace_io;
int sg_hostlog = 1;                                     /* 0: stdout only (sweetgps serve keeps its own per-session file) */
volatile unsigned long sg_n_read, sg_n_write, sg_b_read, sg_b_write;
static FILE *sg_logf;
static pthread_mutex_t sg_log_mu = PTHREAD_MUTEX_INITIALIZER;

void
sg_log(const char *fmt, ...)
{
	char buf[1200];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(buf, sizeof buf, fmt, ap);
	va_end(ap);
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	pthread_mutex_lock(&sg_log_mu);
	if (sg_logf == NULL && sg_hostlog) {
		sg_logf = fopen(SG_ROOT "/host.log", "a");
	}
	printf("[%5ld.%03ld] %s\n", (long)ts.tv_sec % 100000, ts.tv_nsec / 1000000, buf);
	fflush(stdout);
	if (sg_logf) {
		fprintf(sg_logf, "[%5ld.%03ld] %s\n", (long)ts.tv_sec % 100000, ts.tv_nsec / 1000000, buf);
		fflush(sg_logf);
	}
	pthread_mutex_unlock(&sg_log_mu);
}

void
sg_missing_import(void)
{
	sg_log("FATAL: libmnl called an import we do not provide (one of: %s)", missing_names);
	abort();
}

/* ------------------------------------------------------------------ errno */
static __thread int l_errno;
static const struct { int d, l; } errmap[] = {
	{EAGAIN, 11}, {EINPROGRESS, 115}, {EALREADY, 114}, {ENOTSOCK, 88}, {EDESTADDRREQ, 89}, {EMSGSIZE, 90},
	{EPROTOTYPE, 91}, {ENOPROTOOPT, 92}, {EPROTONOSUPPORT, 93}, {ESOCKTNOSUPPORT, 94}, {ENOTSUP, 95},
	{EOPNOTSUPP, 95}, {EPFNOSUPPORT, 96}, {EAFNOSUPPORT, 97}, {EADDRINUSE, 98}, {EADDRNOTAVAIL, 99},
	{ENETDOWN, 100}, {ENETUNREACH, 101}, {ENETRESET, 102}, {ECONNABORTED, 103}, {ECONNRESET, 104},
	{ENOBUFS, 105}, {EISCONN, 106}, {ENOTCONN, 107}, {ESHUTDOWN, 108}, {ETOOMANYREFS, 109},
	{ETIMEDOUT, 110}, {ECONNREFUSED, 111}, {ELOOP, 40}, {ENAMETOOLONG, 36}, {EHOSTDOWN, 112},
	{EHOSTUNREACH, 113}, {ENOTEMPTY, 39}, {ENOLCK, 37}, {ENOSYS, 38}, {EDEADLK, 35}, {EOVERFLOW, 75},
	{ECANCELED, 125}, {EIDRM, 43}, {ENOMSG, 42}, {EILSEQ, 84}, {ENOTRECOVERABLE, 131}, {EOWNERDEAD, 130},
};
static int
d2l(int e)
{
	if (e <= 34) {
		return e;
	}
	for (size_t i = 0; i < sizeof errmap / sizeof errmap[0]; i++) {
		if (errmap[i].d == e) {
			return errmap[i].l;
		}
	}
	return 5;                                               /* EIO */
}
static int
l2d(int e)
{
	if (e <= 34) {
		return e;
	}
	for (size_t i = 0; i < sizeof errmap / sizeof errmap[0]; i++) {
		if (errmap[i].l == e) {
			return errmap[i].d;
		}
	}
	return EIO;
}
#define SETERR(r) do { if ((r) < 0) l_errno = d2l(errno); } while (0)
static int *b___errno(void) { return &l_errno; }
static char *b_strerror(int e) { return strerror(l2d(e)); }

/* ------------------------------------------------------------------ paths */
static const struct { const char *from, *to; } pathmap[] = {
	{"/data/vendor/log/gps", SG_ROOT "/log"},
	{"/data/vendor/gps", SG_ROOT},
	{"/vendor/etc", SG_ROOT "/etc"},
	{"/mnt/sdcard/debuglogger/connsyslog/gpshost", SG_ROOT "/log"},
	{"/mnt/vendor/nvdata", SG_ROOT "/nvdata"},
	{"/sdcard", SG_ROOT "/sdcard"},
};
const char *
sg_map_path(const char *in, char *buf, size_t n)
{
	if (in == NULL) {
		return in;
	}
	for (size_t i = 0; i < sizeof pathmap / sizeof pathmap[0]; i++) {
		size_t k = strlen(pathmap[i].from);
		if (strncmp(in, pathmap[i].from, k) == 0 && (in[k] == '/' || in[k] == '\0')) {
			snprintf(buf, n, "%s%s", pathmap[i].to, in + k);
			return buf;
		}
	}
	return in;
}
#define MAP(p) char p##_buf[1024]; const char *p##_m = sg_map_path(p, p##_buf, sizeof p##_buf)

static void
trace_path(const char *op, const char *p, int r)
{
	static int n;
	if (n++ < 400) {
		sg_log("io: %s %s -> %d%s%s", op, p, r, r < 0 ? " " : "", r < 0 ? strerror(errno) : "");
	}
}

/* ------------------------------------------------------------------ files */
#define L_O_CREAT 0x40
#define L_O_EXCL 0x80
#define L_O_NOCTTY 0x100
#define L_O_TRUNC 0x200
#define L_O_APPEND 0x400
#define L_O_NONBLOCK 0x800
#define L_O_DIRECTORY 0x4000
#define L_O_NOFOLLOW 0x8000
#define L_O_CLOEXEC 0x80000
static int
oflags_l2d(int f)
{
	int d = f & 3;
	if (f & L_O_CREAT) d |= O_CREAT;
	if (f & L_O_EXCL) d |= O_EXCL;
	if (f & L_O_NOCTTY) d |= O_NOCTTY;
	if (f & L_O_TRUNC) d |= O_TRUNC;
	if (f & L_O_APPEND) d |= O_APPEND;
	if (f & L_O_NONBLOCK) d |= O_NONBLOCK;
	if (f & L_O_DIRECTORY) d |= O_DIRECTORY;
	if (f & L_O_NOFOLLOW) d |= O_NOFOLLOW;
	if (f & L_O_CLOEXEC) d |= O_CLOEXEC;
	return d;
}
static int
oflags_d2l(int d)
{
	int f = d & 3;
	if (d & O_APPEND) f |= L_O_APPEND;
	if (d & O_NONBLOCK) f |= L_O_NONBLOCK;
	return f;
}

static int gps_fd = -1, gps_fd2 = -1;                     /* /dev/gpsdl0 (L1), /dev/gpsdl1 (L5) */
#define IS_GPS_FD(fd) ((fd) >= 0 && ((fd) == gps_fd || (fd) == gps_fd2))
FILE *sg_cap;                                               /* every DSP transfer: u32 ms, u8 dir (0 to DSP, 1 from), u8 0, u16 len, data */
static pthread_mutex_t cap_mu = PTHREAD_MUTEX_INITIALIZER;
static void
cap_record(int dir, int link, const void *buf, ssize_t n)
{
	if (sg_cap == NULL || n <= 0) {
		return;
	}
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	uint32_t ms = (uint32_t)(ts.tv_sec * 1000 + ts.tv_nsec / 1000000);
	uint8_t h[8];
	memcpy(h, &ms, 4);
	h[4] = (uint8_t)dir;
	h[5] = (uint8_t)link;                                   /* 0 L1, 1 L5 */
	uint16_t len = (uint16_t)(n > 0xffff ? 0xffff : n);
	memcpy(h + 6, &len, 2);
	pthread_mutex_lock(&cap_mu);
	fwrite(h, 1, 8, sg_cap);
	fwrite(buf, 1, len, sg_cap);
	fflush(sg_cap);
	pthread_mutex_unlock(&cap_mu);
}
static void
bad_fd(const char *op, int fd, size_t n)
{
	static atomic_int count;
	if (atomic_fetch_add(&count, 1) < 40) {
		sg_log("io: %s on fd %d (%zu bytes): %s", op, fd, n, strerror(errno));
	}
}
static void
trace_bytes(const char *dir, const void *buf, ssize_t n)
{
	static atomic_int count;
	if (atomic_fetch_add(&count, 1) >= sg_trace_io) {
		return;
	}
	char hex[3 * 48 + 1];
	size_t k = 0;
	for (ssize_t i = 0; i < n && i < 48; i++) {
		k += (size_t)snprintf(hex + k, sizeof hex - k, "%02x ", ((const uint8_t *)buf)[i]);
	}
	sg_log("%s %zd bytes: %s%s", dir, n, hex, n > 48 ? "..." : "");
}
void sg_set_gps_fd(int fd) { gps_fd = fd; }
void sg_set_gps_fd2(int fd) { gps_fd2 = fd; }

static int
b___open_2(const char *path, int flags)
{
	MAP(path);
	int r = open(path_m, oflags_l2d(flags), 0660);
	SETERR(r);
	trace_path("open", path_m, r);
	return r;
}
static ssize_t
b_read(int fd, void *buf, size_t n)
{
	ssize_t r = read(fd, buf, n);
	SETERR(r);
	if (IS_GPS_FD(fd) && r > 0) {
		sg_n_read++;
		sg_b_read += (unsigned long)r;
		trace_bytes(fd == gps_fd ? "DSP->host" : "L5 DSP->host", buf, r);
		cap_record(1, fd == gps_fd ? 0 : 1, buf, r);
	}
	if (r < 0 && errno != EAGAIN && errno != EINTR) {
		bad_fd("read", fd, n);
	}
	return r;
}
static ssize_t
b_write(int fd, const void *buf, size_t n)
{
	ssize_t r = write(fd, buf, n);
	SETERR(r);
	if (IS_GPS_FD(fd) && r > 0) {
		sg_n_write++;
		sg_b_write += (unsigned long)r;
		trace_bytes(fd == gps_fd ? "host->DSP" : "host->L5 DSP", buf, r);
		cap_record(0, fd == gps_fd ? 0 : 1, buf, r);
	}
	if (r < 0 && errno != EAGAIN && errno != EINTR) {
		bad_fd("write", fd, n);
	}
	return r;
}
static ssize_t b___read_chk(int fd, void *buf, size_t n, size_t bl) { (void)bl; return b_read(fd, buf, n); }
static ssize_t b___write_chk(int fd, const void *buf, size_t n, size_t bl) { (void)bl; return b_write(fd, buf, n); }
static int
b_close(int fd)
{
	if (IS_GPS_FD(fd)) {
		sg_log("libmnl closes the GPS fd %d (kept open)", fd);
		return 0;
	}
	int r = close(fd);
	SETERR(r);
	return r;
}

/* the gps_dl ioctls go through one XNU ioctl carrying Linux's command and argument */
struct gpsdl_xioc { uint32_t cmd; uint32_t pad; uint64_t arg; int64_t ret; };
#define GPSDL_XIOC _IOWR('G', 1, struct gpsdl_xioc)
int
sg_gps_ioctl(int fd, unsigned long cmd, uint64_t arg)
{
	struct gpsdl_xioc x = {.cmd = (uint32_t)cmd, .arg = arg};
	int r = ioctl(fd, GPSDL_XIOC, &x);
	static int n;
	if (n++ < 64) {
		sg_log("ioctl gpsdl %lu (arg %#llx) -> %d / %lld", cmd, (unsigned long long)arg, r, (long long)x.ret);
	}
	if (r < 0) {
		l_errno = d2l(errno);
		return -1;
	}
	if (x.ret < 0) {
		l_errno = (int)-x.ret;
		return -1;
	}
	return (int)x.ret;
}
static int
b_ioctl(int fd, unsigned long cmd, uint64_t arg)
{
	if (IS_GPS_FD(fd)) {
		return sg_gps_ioctl(fd, cmd, arg);
	}
	int r;
	switch (cmd) {
	case 0x5421:                                            /* FIONBIO */
		r = ioctl(fd, FIONBIO, (void *)arg);
		break;
	case 0x541b:                                            /* FIONREAD */
		r = ioctl(fd, FIONREAD, (void *)arg);
		break;
	default:
		sg_log("ioctl fd %d cmd %#lx: not supported", fd, cmd);
		errno = ENOTTY;
		r = -1;
	}
	SETERR(r);
	return r;
}
static int
b_fcntl(int fd, int cmd, uint64_t arg)
{
	int r;
	switch (cmd) {
	case 1: r = fcntl(fd, F_GETFD); break;
	case 2: r = fcntl(fd, F_SETFD, (int)arg); break;
	case 3: r = fcntl(fd, F_GETFL); if (r >= 0) r = oflags_d2l(r); break;
	case 4: r = fcntl(fd, F_SETFL, oflags_l2d((int)arg)); break;
	default: errno = EINVAL; r = -1; break;
	}
	SETERR(r);
	return r;
}
static int
b_access(const char *p, int mode)
{
	MAP(p);
	int r = access(p_m, mode);
	SETERR(r);
	return r;
}
static int b_chmod(const char *p, mode_t m) { MAP(p); int r = chmod(p_m, m); SETERR(r); return r; }
static int b_mkdir(const char *p, mode_t m) { MAP(p); int r = mkdir(p_m, m); SETERR(r); trace_path("mkdir", p_m, r); return r; }
static int b_remove(const char *p) { MAP(p); int r = remove(p_m); SETERR(r); return r; }
static int
b_rename(const char *a, const char *b)
{
	MAP(a);
	MAP(b);
	int r = rename(a_m, b_m);
	SETERR(r);
	return r;
}
struct lstat {
	uint64_t st_dev, st_ino;
	uint32_t st_mode, st_nlink, st_uid, st_gid;
	uint64_t st_rdev, pad1;
	int64_t st_size;
	int32_t st_blksize, pad2;
	int64_t st_blocks;
	int64_t st_atime_, st_atime_ns, st_mtime_, st_mtime_ns, st_ctime_, st_ctime_ns;
	uint32_t unused[2];
};
_Static_assert(sizeof(struct lstat) == 128, "bionic arm64 struct stat");
static int
b_stat(const char *p, struct lstat *ls)
{
	MAP(p);
	struct stat s;
	int r = stat(p_m, &s);
	SETERR(r);
	if (r == 0) {
		memset(ls, 0, sizeof *ls);
		ls->st_dev = (uint64_t)s.st_dev;
		ls->st_ino = s.st_ino;
		ls->st_mode = s.st_mode;
		ls->st_nlink = s.st_nlink;
		ls->st_uid = s.st_uid;
		ls->st_gid = s.st_gid;
		ls->st_rdev = (uint64_t)s.st_rdev;
		ls->st_size = s.st_size;
		ls->st_blksize = s.st_blksize;
		ls->st_blocks = s.st_blocks;
		ls->st_atime_ = s.st_atimespec.tv_sec;
		ls->st_atime_ns = s.st_atimespec.tv_nsec;
		ls->st_mtime_ = s.st_mtimespec.tv_sec;
		ls->st_mtime_ns = s.st_mtimespec.tv_nsec;
		ls->st_ctime_ = s.st_ctimespec.tv_sec;
		ls->st_ctime_ns = s.st_ctimespec.tv_nsec;
	}
	return r;
}
struct ldirent {
	uint64_t d_ino;
	int64_t d_off;
	uint16_t d_reclen;
	uint8_t d_type;
	char d_name[256];
};
struct ldir { DIR *d; struct ldirent e; };
static struct ldir *
b_opendir(const char *p)
{
	MAP(p);
	DIR *d = opendir(p_m);
	if (d == NULL) {
		l_errno = d2l(errno);
		return NULL;
	}
	struct ldir *w = calloc(1, sizeof *w);
	w->d = d;
	return w;
}
static struct ldirent *
b_readdir(struct ldir *w)
{
	struct dirent *e = readdir(w->d);
	if (e == NULL) {
		return NULL;
	}
	memset(&w->e, 0, sizeof w->e);
	w->e.d_ino = e->d_ino;
	w->e.d_reclen = sizeof w->e;
	w->e.d_type = e->d_type;
	strlcpy(w->e.d_name, e->d_name, sizeof w->e.d_name);
	return &w->e;
}
static int
b_closedir(struct ldir *w)
{
	int r = closedir(w->d);
	free(w);
	return r;
}
static FILE *
b_fopen(const char *p, const char *mode)
{
	MAP(p);
	char m[8];
	size_t k = 0;
	for (const char *c = mode; *c && k < sizeof m - 1; c++) {
		if (*c != 'e') {
			m[k++] = *c;                                    /* bionic's 'e' = O_CLOEXEC */
		}
	}
	m[k] = 0;
	FILE *f = fopen(p_m, m);
	if (f == NULL) {
		l_errno = d2l(errno);
	}
	trace_path(m, p_m, f ? 0 : -1);
	return f;
}

/* termios: only for the NMEA tty ports, which "UseCallback" avoids */
static int b_tcgetattr(int fd, void *t) { (void)fd; memset(t, 0, 36); return 0; }   /* bionic struct termios: 4 x u32 + c_line + c_cc[19] = 36 bytes */
static int b_tcsetattr(int fd, int a, const void *t) { (void)fd; (void)a; (void)t; return 0; }
static int b_tcflush(int fd, int q) { (void)fd; (void)q; return 0; }
static int b_cfsetspeed(void *t, unsigned s) { (void)t; (void)s; return 0; }

/* ------------------------------------------------------------------ time */
static clockid_t
clk_l2d(int c)
{
	switch (c) {
	case 0: case 5: return CLOCK_REALTIME;
	case 1: case 6: case 7: case 9: return CLOCK_MONOTONIC;
	case 4: return CLOCK_MONOTONIC_RAW;
	case 2: return CLOCK_PROCESS_CPUTIME_ID;
	case 3: return CLOCK_THREAD_CPUTIME_ID;
	default: return CLOCK_MONOTONIC;
	}
}
static int
b_clock_gettime(int c, struct timespec *ts)
{
	int r = clock_gettime(clk_l2d(c), ts);
	SETERR(r);
	return r;
}
struct ltimeval { int64_t sec, usec; };
static int
b_gettimeofday(struct ltimeval *tv, void *tz)
{
	(void)tz;
	struct timeval t;
	int r = gettimeofday(&t, NULL);
	if (tv) {
		tv->sec = t.tv_sec;
		tv->usec = t.tv_usec;
	}
	return r;
}
static void b_sincos(double x, double *s, double *c) { *s = sin(x); *c = cos(x); }

/* ------------------------------------------------------------------ strings (bionic _chk) */
static size_t b___strlen_chk(const char *s, size_t n) { (void)n; return strlen(s); }
static char *b___strncpy_chk2(char *d, const char *s, size_t n, size_t dl, size_t sl) { (void)dl; (void)sl; return strncpy(d, s, n); }
static char *b___strncpy_chk(char *d, const char *s, size_t n, size_t dl) { (void)dl; return strncpy(d, s, n); }
static char *b___strncat_chk(char *d, const char *s, size_t n, size_t dl) { (void)dl; return strncat(d, s, n); }
static char *b___strcat_chk(char *d, const char *s, size_t dl) { (void)dl; return strcat(d, s); }
static char *b___strcpy_chk(char *d, const char *s, size_t dl) { (void)dl; return strcpy(d, s); }
static void *b___memcpy_chk(void *d, const void *s, size_t n, size_t dl) { (void)dl; return memmove(d, s, n); }
static void *b___memset_chk(void *d, int c, size_t n, size_t dl) { (void)dl; return memset(d, c, n); }
static void __attribute__((noinline))
b___stack_chk_fail(void)
{
	uint8_t *ra = __builtin_return_address(0);
	sg_log("FATAL: libmnl stack protector fired, in the function calling from +%#lx",
	    (unsigned long)(ra - lm_base - 4));
	abort();
}
static void b___cxa_finalize(void *d) { (void)d; }

/* ------------------------------------------------------------------ properties */
static struct { char k[96], v[96]; } props[64];
static int nprops;
void
sg_set_prop(const char *key, const char *value)
{
	for (int i = 0; i < nprops; i++) {
		if (strcmp(props[i].k, key) == 0) {
			strlcpy(props[i].v, value, sizeof props[i].v);
			return;
		}
	}
	if (nprops < 64) {
		strlcpy(props[nprops].k, key, sizeof props[0].k);
		strlcpy(props[nprops].v, value, sizeof props[0].v);
		nprops++;
	}
}
static int
b_property_get(const char *key, char *value, const char *def)
{
	const char *v = def ? def : "";
	for (int i = 0; i < nprops; i++) {
		if (strcmp(props[i].k, key) == 0) {
			v = props[i].v;
		}
	}
	strlcpy(value, v, 92);
	sg_log("property_get %s -> \"%s\"", key, value);
	return (int)strlen(value);
}

/* ------------------------------------------------------------------ Linux varargs -> Darwin va_list */
struct lva {
	uint8_t *stack;
	uint8_t *gr_top;
	uint8_t *vr_top;
	int32_t gr_offs;
	int32_t vr_offs;
};
static uint64_t
lva_int(struct lva *a)
{
	if (a->gr_offs < 0) {
		int32_t o = a->gr_offs;
		a->gr_offs += 8;
		if (a->gr_offs <= 0) {
			return *(uint64_t *)(a->gr_top + o);
		}
	}
	uint64_t v = *(uint64_t *)a->stack;
	a->stack += 8;
	return v;
}
static uint64_t
lva_dbl(struct lva *a)
{
	if (a->vr_offs < 0) {
		int32_t o = a->vr_offs;
		a->vr_offs += 16;
		if (a->vr_offs <= 0) {
			return *(uint64_t *)(a->vr_top + o);
		}
	}
	uint64_t v = *(uint64_t *)a->stack;
	a->stack += 8;
	return v;
}
/*
 * Walk the format; collect each argument into an 8-byte slot (Darwin arm64 va_list layout).
 * printf: '*' widths/precisions and integer/pointer conversions take a general register,
 * floating conversions a vector register. scanf: every non-suppressed conversion is a pointer.
 * bionic's %m (strerror(errno)) becomes %s.
 */
#define NSLOT 64
static int
lva_slots(const char *fmt, char *ofmt, size_t ofn, struct lva *a, uint64_t *slot, int scanf)
{
	int n = 0;
	size_t o = 0;
	const char *p = fmt;
	while (*p && o + 16 < ofn) {
		if (*p != '%') {
			ofmt[o++] = *p++;
			continue;
		}
		size_t o0 = o;
		ofmt[o++] = *p++;
		if (*p == '%') {
			ofmt[o++] = *p++;
			continue;
		}
		int suppress = 0;
		if (scanf && *p == '*') {
			suppress = 1;
			ofmt[o++] = *p++;
		}
		while (*p && strchr("-+ #0'", *p) && o + 16 < ofn) {
			ofmt[o++] = *p++;
		}
		if (*p == '*') {
			if (n < NSLOT) slot[n++] = lva_int(a);
			ofmt[o++] = *p++;
		}
		while (*p >= '0' && *p <= '9' && o + 16 < ofn) {
			ofmt[o++] = *p++;
		}
		if (*p == '.') {
			ofmt[o++] = *p++;
			if (*p == '*') {
				if (n < NSLOT) slot[n++] = lva_int(a);
				ofmt[o++] = *p++;
			}
			while (*p >= '0' && *p <= '9' && o + 16 < ofn) {
				ofmt[o++] = *p++;
			}
		}
		while (*p && strchr("hlLqjzt", *p) && o + 16 < ofn) {
			ofmt[o++] = *p++;
		}
		char c = *p;
		if (c == 0) {
			break;
		}
		p++;
		if (c == 'n' && !scanf) {
			o = o0;                                         /* Darwin refuses %n in a writable format */
			(void)lva_int(a);
			continue;
		}
		if (c == 'm' && !scanf) {
			ofmt[o++] = 's';
			if (n < NSLOT) slot[n++] = (uint64_t)strerror(l2d(l_errno));
			continue;
		}
		if (scanf && c == '[') {
			ofmt[o++] = c;
			if (*p == '^') ofmt[o++] = *p++;
			if (*p == ']') ofmt[o++] = *p++;
			while (*p && *p != ']' && o + 16 < ofn) ofmt[o++] = *p++;
			if (*p == ']') ofmt[o++] = *p++;
			if (!suppress && n < NSLOT) slot[n++] = lva_int(a);
			continue;
		}
		ofmt[o++] = c;
		if (scanf) {
			if (!suppress && n < NSLOT) slot[n++] = lva_int(a);
		} else if (strchr("eEfFgGaA", c)) {
			if (n < NSLOT) slot[n++] = lva_dbl(a);
		} else {
			if (n < NSLOT) slot[n++] = lva_int(a);
		}
	}
	ofmt[o] = 0;
	return n;
}
_Static_assert(sizeof(va_list) == sizeof(void *), "Darwin arm64 va_list is a pointer");
#define DVA(v, slots) va_list v; { void *p_ = (slots); memcpy(&v, &p_, sizeof p_); }

int
l_vsnprintf(char *buf, size_t n, const char *fmt, struct lva *ap)
{
	struct lva a = *ap;
	uint64_t slot[NSLOT + 4] = {0};
	char f2[1024];
	lva_slots(fmt, f2, sizeof f2, &a, slot, 0);
	DVA(v, slot);
	return vsnprintf(buf, n, f2, v);
}
static int b___vsnprintf_chk(char *b, size_t n, int fl, size_t sl, const char *fmt, struct lva *ap) { (void)fl; (void)sl; return l_vsnprintf(b, n, fmt, ap); }
static int b___vsprintf_chk(char *b, int fl, size_t sl, const char *fmt, struct lva *ap) { (void)fl; return l_vsnprintf(b, sl > 0x7fffffff ? 0x7fffffff : sl, fmt, ap); }
int
l_vfprintf(FILE *f, const char *fmt, struct lva *ap)
{
	struct lva a = *ap;
	uint64_t slot[NSLOT + 4] = {0};
	char f2[1024];
	lva_slots(fmt, f2, sizeof f2, &a, slot, 0);
	DVA(v, slot);
	return vfprintf(f, f2, v);
}
int l_vprintf(const char *fmt, struct lva *ap) { return l_vfprintf(stdout, fmt, ap); }
int
l_vsscanf(const char *s, const char *fmt, struct lva *ap)
{
	struct lva a = *ap;
	uint64_t slot[NSLOT + 4] = {0};
	char f2[1024];
	lva_slots(fmt, f2, sizeof f2, &a, slot, 1);
	DVA(v, slot);
	return vsscanf(s, f2, v);
}
int
l_vfscanf(FILE *f, const char *fmt, struct lva *ap)
{
	struct lva a = *ap;
	uint64_t slot[NSLOT + 4] = {0};
	char f2[1024];
	lva_slots(fmt, f2, sizeof f2, &a, slot, 1);
	DVA(v, slot);
	return vfscanf(f, f2, v);
}
/* lvarargs.S */
extern int lv_printf(void), lv_fprintf(void), lv_sscanf(void), lv_fscanf(void);

/* ------------------------------------------------------------------ signals */
static int
sig_l2d(int s)
{
	static const int m[32] = {0, SIGHUP, SIGINT, SIGQUIT, SIGILL, SIGTRAP, SIGABRT, SIGBUS, SIGFPE, SIGKILL,
		SIGUSR1, SIGSEGV, SIGUSR2, SIGPIPE, SIGALRM, SIGTERM, 0, SIGCHLD, SIGCONT, SIGSTOP, SIGTSTP,
		SIGTTIN, SIGTTOU, SIGURG, SIGXCPU, SIGXFSZ, SIGVTALRM, SIGPROF, SIGWINCH, SIGIO, 0, SIGSYS};
	if (s >= 32) {
		return SIGUSR2;                                     /* realtime signals: one stand-in */
	}
	return s > 0 ? m[s] : 0;
}
static void *l_handler[64];
static int l_siginfo[64];
static int l_signo_of[64];
static void
d_sighandler(int ds, siginfo_t *si, void *uc)
{
	(void)si;
	(void)uc;
	void *h = l_handler[ds];
	if (h == NULL || h == (void *)SIG_IGN) {
		return;
	}
	if (l_siginfo[ds]) {
		uint8_t lsi[128] = {0};
		*(int *)lsi = l_signo_of[ds];
		((void (*)(int, void *, void *))h)(l_signo_of[ds], lsi, NULL);
	} else {
		((void (*)(int))h)(l_signo_of[ds]);
	}
}
static void *
install(int ls, void *h, int lflags)
{
	int ds = sig_l2d(ls);
	if (ds <= 0 || ds == SIGKILL || ds == SIGSTOP) {
		return (void *)SIG_ERR;
	}
	void *old = l_handler[ds];
	l_handler[ds] = h;
	l_siginfo[ds] = (lflags & 4) != 0;
	l_signo_of[ds] = ls;
	struct sigaction sa;
	memset(&sa, 0, sizeof sa);
	if (h == (void *)SIG_DFL || h == (void *)SIG_IGN) {
		sa.sa_handler = (void (*)(int))h;
	} else {
		sa.sa_sigaction = d_sighandler;
		sa.sa_flags = SA_SIGINFO;
	}
	if (lflags & 0x10000000) sa.sa_flags |= SA_RESTART;
	if (lflags & 0x40000000) sa.sa_flags |= SA_NODEFER;
	if (lflags & 0x80000000u) sa.sa_flags |= SA_RESETHAND;
	sigaction(ds, &sa, NULL);
	if (old != h) {                                         /* libmnl re-installs its SIGUSR1 handler every second */
		sg_log("signal: Linux %d (Darwin %d) handler %p flags %#x", ls, ds, h, lflags);
	}
	return old;
}
struct lsigaction { int32_t sa_flags; int32_t pad; void *handler; uint64_t mask; void *restorer; };
static int
b_sigaction(int ls, const struct lsigaction *act, struct lsigaction *old)
{
	int ds = sig_l2d(ls);
	if (old) {
		memset(old, 0, sizeof *old);
		old->handler = l_handler[ds];
	}
	if (act) {
		if (install(ls, act->handler, act->sa_flags) == (void *)SIG_ERR) {
			l_errno = 22;
			return -1;
		}
	}
	return 0;
}
static void *b_signal(int ls, void *h) { return install(ls, h, 0x10000000); }
static int b_sigemptyset(uint64_t *s) { *s = 0; return 0; }
static int b_sigaddset(uint64_t *s, int sig) { if (sig > 0 && sig <= 64) *s |= 1ULL << (sig - 1); return 0; }
static sigset_t
set_l2d(uint64_t l)
{
	sigset_t d;
	sigemptyset(&d);
	for (int i = 1; i <= 64; i++) {
		if (l & (1ULL << (i - 1))) {
			int ds = sig_l2d(i);
			if (ds > 0) sigaddset(&d, ds);
		}
	}
	return d;
}
static int
b_sigprocmask(int how, const uint64_t *set, uint64_t *old)
{
	int dh = how == 0 ? SIG_BLOCK : how == 1 ? SIG_UNBLOCK : SIG_SETMASK;
	sigset_t ds, dold;
	if (set) ds = set_l2d(*set);
	int r = pthread_sigmask(dh, set ? &ds : NULL, &dold);
	if (old) *old = 0;
	return r == 0 ? 0 : -1;
}
static int b___libc_current_sigrtmin(void) { return 34; }

/* ------------------------------------------------------------------ pthreads */
#define MX_MAGIC 0x5357544du                                /* "MTWS" */
static pthread_mutex_t lazy_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t *
mx(uint32_t *m)
{
	if (atomic_load((_Atomic uint32_t *)&m[2]) == MX_MAGIC) {
		return *(pthread_mutex_t **)(void *)m;
	}
	pthread_mutex_lock(&lazy_mu);
	if (m[2] != MX_MAGIC) {
		int recursive = (m[0] & 0xc000u) == 0x4000u;      /* PTHREAD_RECURSIVE_MUTEX_INITIALIZER_NP */
		pthread_mutex_t *p = malloc(sizeof *p);
		pthread_mutexattr_t at;
		pthread_mutexattr_init(&at);
		if (recursive) pthread_mutexattr_settype(&at, PTHREAD_MUTEX_RECURSIVE);
		pthread_mutex_init(p, &at);
		pthread_mutexattr_destroy(&at);
		*(pthread_mutex_t **)(void *)m = p;
		atomic_store((_Atomic uint32_t *)&m[2], MX_MAGIC);
	}
	pthread_mutex_unlock(&lazy_mu);
	return *(pthread_mutex_t **)(void *)m;
}
static int
b_pthread_mutex_init(uint32_t *m, const void *attr)
{
	(void)attr;
	memset(m, 0, 40);
	(void)mx(m);
	return 0;
}
static int
b_pthread_mutex_destroy(uint32_t *m)
{
	if (m[2] == MX_MAGIC) {
		pthread_mutex_t *p = *(pthread_mutex_t **)(void *)m;
		pthread_mutex_destroy(p);
		free(p);
	}
	memset(m, 0, 40);
	return 0;
}
static int b_pthread_mutex_lock(uint32_t *m) { return d2l(pthread_mutex_lock(mx(m))); }
static int b_pthread_mutex_unlock(uint32_t *m) { return d2l(pthread_mutex_unlock(mx(m))); }
#define CV_MAGIC 0x53574356u
static pthread_cond_t *
cv(uint32_t *c)
{
	if (atomic_load((_Atomic uint32_t *)&c[2]) == CV_MAGIC) {
		return *(pthread_cond_t **)(void *)c;
	}
	pthread_mutex_lock(&lazy_mu);
	if (c[2] != CV_MAGIC) {
		pthread_cond_t *p = malloc(sizeof *p);
		pthread_cond_init(p, NULL);
		*(pthread_cond_t **)(void *)c = p;
		atomic_store((_Atomic uint32_t *)&c[2], CV_MAGIC);
	}
	pthread_mutex_unlock(&lazy_mu);
	return *(pthread_cond_t **)(void *)c;
}
static int b_pthread_cond_init(uint32_t *c, const void *a) { (void)a; memset(c, 0, 48); (void)cv(c); return 0; }
static int
b_pthread_cond_destroy(uint32_t *c)
{
	if (c[2] == CV_MAGIC) {
		pthread_cond_t *p = *(pthread_cond_t **)(void *)c;
		pthread_cond_destroy(p);
		free(p);
	}
	memset(c, 0, 48);
	return 0;
}
static int b_pthread_cond_signal(uint32_t *c) { return d2l(pthread_cond_signal(cv(c))); }
static int b_pthread_cond_wait(uint32_t *c, uint32_t *m) { return d2l(pthread_cond_wait(cv(c), mx(m))); }
static int b_pthread_cond_timedwait(uint32_t *c, uint32_t *m, const struct timespec *t) { return d2l(pthread_cond_timedwait(cv(c), mx(m), t)); }

struct tstart { void *(*fn)(void *); void *arg; };
static void *
thread_tramp(void *p)
{
	struct tstart s = *(struct tstart *)p;
	free(p);
	return s.fn(s.arg);
}
static atomic_int n_threads;
static int
b_pthread_create(uint64_t *t, const void *attr, void *(*fn)(void *), void *arg)
{
	pthread_attr_t at;
	pthread_attr_init(&at);
	pthread_attr_setstacksize(&at, 4u << 20);              /* libmnl keeps big frames on the stack */
	struct tstart *s = malloc(sizeof *s);
	s->fn = fn;
	s->arg = arg;
	pthread_t th;
	int r = pthread_create(&th, &at, thread_tramp, s);
	pthread_attr_destroy(&at);
	if (r == 0) {
		*t = (uint64_t)th;
		sg_log("thread %d: start %p (+%#lx) arg %p%s", atomic_fetch_add(&n_threads, 1) + 1, (void *)fn,
		    (unsigned long)((uint8_t *)fn - lm_base), arg, attr ? " (attr ignored)" : "");
	}
	return d2l(r);
}
static int b_pthread_join(uint64_t t, void **ret) { return d2l(pthread_join((pthread_t)t, ret)); }
static void b_pthread_exit(void *r) { pthread_exit(r); }
static uint64_t b_pthread_self(void) { return (uint64_t)pthread_self(); }
static int b_pthread_equal(uint64_t a, uint64_t b) { return a == b; }
static int b_pthread_kill(uint64_t t, int ls) { int ds = sig_l2d(ls); return ds > 0 ? d2l(pthread_kill((pthread_t)t, ds)) : 22; }
static int b_pthread_getschedparam(uint64_t t, int *pol, int *param) { (void)t; if (pol) *pol = 0; if (param) *param = 0; return 0; }
static int b_pthread_setschedparam(uint64_t t, int pol, const int *param) { (void)t; (void)pol; (void)param; return 0; }
static int b_sched_get_priority_max(int p) { (void)p; return 0; }
static int b_sched_get_priority_min(int p) { (void)p; return 0; }

/* ------------------------------------------------------------------ timers (SIGEV_THREAD / SIGEV_SIGNAL) */
struct ltimer {
	pthread_mutex_t mu;
	pthread_cond_t cv;
	struct timespec next, interval;
	int armed, dead, notify, signo;
	uint64_t val;
	void (*fn)(uint64_t);
};
static uint64_t
now_ns(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return (uint64_t)t.tv_sec * 1000000000ull + (uint64_t)t.tv_nsec;
}
static uint64_t ts_ns(const struct timespec *t) { return (uint64_t)t->tv_sec * 1000000000ull + (uint64_t)t->tv_nsec; }
static void *
timer_thread(void *p)
{
	struct ltimer *t = p;
	pthread_mutex_lock(&t->mu);
	while (!t->dead) {
		if (!t->armed) {
			pthread_cond_wait(&t->cv, &t->mu);
			continue;
		}
		uint64_t now = now_ns(), due = ts_ns(&t->next);
		if (now < due) {
			struct timespec rel = {(time_t)((due - now) / 1000000000ull), (long)((due - now) % 1000000000ull)};
			pthread_cond_timedwait_relative_np(&t->cv, &t->mu, &rel);
			continue;
		}
		uint64_t iv = ts_ns(&t->interval);
		if (iv != 0) {
			uint64_t nd = due + iv;
			if (nd < now) nd = now + iv;
			t->next.tv_sec = (time_t)(nd / 1000000000ull);
			t->next.tv_nsec = (long)(nd % 1000000000ull);
		} else {
			t->armed = 0;
		}
		pthread_mutex_unlock(&t->mu);
		if (t->notify == 2) {
			t->fn(t->val);
		} else if (t->notify == 0) {
			kill(getpid(), sig_l2d(t->signo));
		}
		pthread_mutex_lock(&t->mu);
	}
	pthread_mutex_unlock(&t->mu);
	pthread_mutex_destroy(&t->mu);
	pthread_cond_destroy(&t->cv);
	free(t);
	return NULL;
}
struct lsigevent { uint64_t value; int32_t signo, notify; void *function; void *attribute; };
static int
b_timer_create(int clk, const struct lsigevent *ev, void **out)
{
	(void)clk;
	struct ltimer *t = calloc(1, sizeof *t);
	pthread_mutex_init(&t->mu, NULL);
	pthread_cond_init(&t->cv, NULL);
	if (ev) {
		t->val = ev->value;
		t->signo = ev->signo;
		t->notify = ev->notify;
		t->fn = (void (*)(uint64_t))ev->function;
	} else {
		t->notify = 0;
		t->signo = 14;
	}
	pthread_t th;
	pthread_attr_t at;
	pthread_attr_init(&at);
	pthread_attr_setstacksize(&at, 4u << 20);
	pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
	pthread_create(&th, &at, timer_thread, t);
	pthread_attr_destroy(&at);
	*out = t;
	return 0;
}
struct litimerspec { struct timespec interval, value; };
static int
b_timer_settime(struct ltimer *t, int flags, const struct litimerspec *nv, struct litimerspec *ov)
{
	pthread_mutex_lock(&t->mu);
	if (ov) {
		memset(ov, 0, sizeof *ov);
		ov->interval = t->interval;
	}
	t->interval = nv->interval;
	if (nv->value.tv_sec == 0 && nv->value.tv_nsec == 0) {
		t->armed = 0;
	} else {
		uint64_t due = (flags & 1) ? ts_ns(&nv->value) : now_ns() + ts_ns(&nv->value);
		t->next.tv_sec = (time_t)(due / 1000000000ull);
		t->next.tv_nsec = (long)(due % 1000000000ull);
		t->armed = 1;
	}
	pthread_cond_signal(&t->cv);
	pthread_mutex_unlock(&t->mu);
	return 0;
}
static int
b_timer_delete(struct ltimer *t)
{
	pthread_mutex_lock(&t->mu);
	t->dead = 1;
	pthread_cond_signal(&t->cv);
	pthread_mutex_unlock(&t->mu);
	return 0;
}

/* ------------------------------------------------------------------ sockets, pipes, epoll */
static int
b_socket(int dom, int type, int proto)
{
	int ddom = dom == 10 ? AF_INET6 : dom;
	int r = socket(ddom, type & 0xf, proto);
	SETERR(r);
	if (r >= 0 && (type & 0x800)) fcntl(r, F_SETFL, O_NONBLOCK);
	if (r >= 0 && (type & 0x80000)) fcntl(r, F_SETFD, FD_CLOEXEC);
	sg_log("socket(%d, %#x, %d) -> %d", dom, type, proto, r);
	return r;
}
static socklen_t
sa_l2d(const uint8_t *l, socklen_t ll, struct sockaddr_storage *d)
{
	memset(d, 0, sizeof *d);
	uint16_t fam = *(const uint16_t *)l;
	if (fam == AF_INET) {
		struct sockaddr_in *s = (struct sockaddr_in *)d;
		memcpy(s, l, sizeof *s);
		s->sin_len = sizeof *s;
		s->sin_family = AF_INET;
		return sizeof *s;
	}
	if (fam == AF_UNIX) {
		struct sockaddr_un *s = (struct sockaddr_un *)d;
		s->sun_len = sizeof *s;
		s->sun_family = AF_UNIX;
		const char *path = (const char *)l + 2;
		if (path[0] == 0) {
			snprintf(s->sun_path, sizeof s->sun_path, SG_ROOT "/sock/%.*s", (int)(ll > 3 ? ll - 3 : 0), path + 1);
		} else {
			strlcpy(s->sun_path, path, sizeof s->sun_path);
		}
		return sizeof *s;
	}
	memcpy(d, l, ll < sizeof *d ? ll : sizeof *d);
	return ll;
}
static int
b_bind(int fd, const uint8_t *sa, socklen_t len)
{
	struct sockaddr_storage d;
	socklen_t dl = sa_l2d(sa, len, &d);
	int r = bind(fd, (struct sockaddr *)&d, dl);
	SETERR(r);
	return r;
}
static int
b_accept(int fd, uint8_t *sa, socklen_t *len)
{
	struct sockaddr_storage d;
	socklen_t dl = sizeof d;
	int r = accept(fd, (struct sockaddr *)&d, &dl);
	SETERR(r);
	if (r >= 0 && sa && len && *len >= 2) {
		uint16_t fam = d.ss_family;
		memcpy(sa, &d, *len < dl ? *len : dl);
		memcpy(sa, &fam, 2);
	}
	return r;
}
static int b_listen(int fd, int bl) { int r = listen(fd, bl); SETERR(r); return r; }
static int
b_setsockopt(int fd, int level, int opt, const void *v, socklen_t l)
{
	if (level == 1) {
		int dopt = opt == 2 ? SO_REUSEADDR : opt == 9 ? SO_KEEPALIVE : opt == 7 ? SO_SNDBUF : opt == 8 ? SO_RCVBUF : 0;
		if (dopt == 0) return 0;
		int r = setsockopt(fd, SOL_SOCKET, dopt, v, l);
		SETERR(r);
		return r;
	}
	return 0;
}
static int b_pipe(int *p) { int r = pipe(p); SETERR(r); return r; }
static int b_epoll_create(int n) { (void)n; int r = kqueue(); SETERR(r); return r; }
struct lepoll_event { uint32_t events; uint32_t pad; uint64_t data; };
static int
b_epoll_ctl(int kq, int op, int fd, struct lepoll_event *ev)
{
	struct kevent k[2];
	int n = 0;
	if (op == 2 || op == 3) {
		EV_SET(&k[0], fd, EVFILT_READ, EV_DELETE, 0, 0, NULL);
		EV_SET(&k[1], fd, EVFILT_WRITE, EV_DELETE, 0, 0, NULL);
		kevent(kq, &k[0], 1, NULL, 0, NULL);
		kevent(kq, &k[1], 1, NULL, 0, NULL);
		if (op == 2) return 0;
	}
	uint16_t fl = EV_ADD;
	if (ev->events & (1u << 31)) fl |= EV_CLEAR;
	if (ev->events & (1u << 30)) fl |= EV_ONESHOT;
	if (ev->events & 1u) { EV_SET(&k[n], fd, EVFILT_READ, fl, 0, 0, (void *)ev->data); n++; }
	if (ev->events & 4u) { EV_SET(&k[n], fd, EVFILT_WRITE, fl, 0, 0, (void *)ev->data); n++; }
	int r = n ? kevent(kq, k, n, NULL, 0, NULL) : 0;
	SETERR(r);
	return r < 0 ? -1 : 0;
}
static int
b_epoll_pwait(int kq, struct lepoll_event *ev, int max, int timeout, const void *mask)
{
	(void)mask;
	struct kevent k[16];
	if (max > 16) max = 16;
	struct timespec ts = {timeout / 1000, (long)(timeout % 1000) * 1000000};
	int r = kevent(kq, NULL, 0, k, max, timeout < 0 ? NULL : &ts);
	if (r < 0) {
		l_errno = d2l(errno);
		return -1;
	}
	for (int i = 0; i < r; i++) {
		uint32_t e = 0;
		if (k[i].filter == EVFILT_READ) e |= 1u;
		if (k[i].filter == EVFILT_WRITE) e |= 4u;
		if (k[i].flags & EV_EOF) e |= 0x10u;
		if (k[i].flags & EV_ERROR) e |= 8u;
		ev[i].events = e;
		ev[i].pad = 0;
		ev[i].data = (uint64_t)k[i].udata;
	}
	return r;
}

/* ------------------------------------------------------------------ the table */
#define F(n) {#n, (void *)n}
#define B(n) {#n, (void *)b_##n}
static const struct { const char *name; void *fn; } table[] = {
	B(__errno), B(strerror), B(__open_2), B(read), B(write), B(__read_chk), B(__write_chk), B(close),
	B(ioctl), B(fcntl), B(access), B(chmod), B(mkdir), B(remove), B(rename), B(stat),
	B(opendir), B(readdir), B(closedir), B(fopen), B(tcgetattr), B(tcsetattr), B(tcflush),
	{"cfsetispeed", (void *)b_cfsetspeed}, {"cfsetospeed", (void *)b_cfsetspeed},
	B(clock_gettime), B(gettimeofday), B(sincos),
	B(__strlen_chk), B(__strncpy_chk2), B(__strncpy_chk), B(__strncat_chk), B(__strcat_chk), B(__strcpy_chk),
	B(__memcpy_chk), B(__memset_chk), B(__stack_chk_fail), B(__cxa_finalize), B(property_get),
	{"vsnprintf", (void *)l_vsnprintf}, B(__vsnprintf_chk), B(__vsprintf_chk),
	{"printf", (void *)lv_printf}, {"fprintf", (void *)lv_fprintf}, {"sscanf", (void *)lv_sscanf},
	{"fscanf", (void *)lv_fscanf},
	B(sigaction), B(signal), B(sigemptyset), B(sigaddset), B(sigprocmask), B(__libc_current_sigrtmin),
	B(pthread_mutex_init), B(pthread_mutex_destroy), B(pthread_mutex_lock), B(pthread_mutex_unlock),
	B(pthread_cond_init), B(pthread_cond_destroy), B(pthread_cond_signal), B(pthread_cond_wait),
	B(pthread_cond_timedwait), B(pthread_create), B(pthread_join), B(pthread_exit), B(pthread_self),
	B(pthread_equal), B(pthread_kill), B(pthread_getschedparam), B(pthread_setschedparam),
	B(sched_get_priority_max), B(sched_get_priority_min),
	B(timer_create), B(timer_settime), B(timer_delete),
	B(socket), B(bind), B(accept), B(listen), B(setsockopt), B(pipe),
	B(epoll_create), B(epoll_ctl), B(epoll_pwait),
	/* the same ABI on both sides */
	F(abort), F(exit), F(malloc), F(free), F(memcpy), F(memset), F(strlen), F(strcmp), F(strncmp), F(strcpy),
	F(strncpy), F(strncat), F(strchr), F(strrchr), F(strstr), F(strtok), F(strtoul), F(atoi), F(atof),
	F(qsort), F(rand), F(srand), F(puts), F(usleep), F(sleep), F(time), F(ctime), F(gmtime), F(localtime),
	F(mktime), F(fclose), F(fflush), F(fgets), F(fputc), F(fputs), F(fread), F(fwrite), F(fseek), F(ftell),
	F(setbuf), F(inet_ntoa), F(acos), F(asin), F(atan), F(atan2), F(cos), F(sin), F(tan), F(exp), F(exp2),
	F(fmod), F(fmodf), F(log10), F(modf), F(pow),
};

void *
sg_resolve(const char *name)
{
	for (size_t i = 0; i < sizeof table / sizeof table[0]; i++) {
		if (strcmp(table[i].name, name) == 0) {
			return table[i].fn;
		}
	}
	return NULL;
}
