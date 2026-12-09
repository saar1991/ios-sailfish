/*
 * mnllog MSG - send one command to Android mnld's logger socket (abstract AF_UNIX datagram
 * "mtk_mtklogger2mnld", the socket MTK's DebugLoggerUI uses) and print mnld's answer, which it sends
 * to "mtk_mnld2mtklogger". Commands in mnld 11_1.01: "set_storage_path,DIR/" (log base becomes
 * DIR + "debuglogger/connsyslog/gpshost/", which must exist), "deep_start" (libmnl debug log into
 * BASE/CSLog_<time>/GPS_HOST*, from the next GPS start, or at once if GPS runs), "deep_stop". Static, no libc: run as root (su) on the phone.
 * Build: clang --target=aarch64-linux-gnu -O2 -ffreestanding -fno-stack-protector -nostdlib -static
 *        -fuse-ld=lld -o mnllog mnllog.c
 */
typedef unsigned long u64;
typedef long s64;

static s64 sc6(s64 n, s64 a, s64 b, s64 c, s64 d, s64 e, s64 f)
{
	register s64 x8 __asm__("x8") = n;
	register s64 x0 __asm__("x0") = a;
	register s64 x1 __asm__("x1") = b;
	register s64 x2 __asm__("x2") = c;
	register s64 x3 __asm__("x3") = d;
	register s64 x4 __asm__("x4") = e;
	register s64 x5 __asm__("x5") = f;
	__asm__ volatile("svc 0" : "+r"(x0) : "r"(x8), "r"(x1), "r"(x2), "r"(x3), "r"(x4), "r"(x5) : "memory");
	return x0;
}

static u64 slen(const char *s) { u64 n = 0; while (s[n]) n++; return n; }
static void out(const char *s) { sc6(64, 1, (s64)s, (s64)slen(s), 0, 0, 0); }
static void outn(s64 v) { char b[24]; int i = 23; int neg = v < 0; if (neg) v = -v; b[i] = 0; do { b[--i] = (char)('0' + v % 10); v /= 10; } while (v); if (neg) b[--i] = '-'; out(b + i); }

struct sun { unsigned short fam; char path[108]; };

static int mk(struct sun *a, const char *name)
{
	u64 n = slen(name), i;
	a->fam = 1;
	a->path[0] = 0;                                         /* abstract namespace */
	for (i = 0; i < n && i < 106; i++) a->path[1 + i] = name[i];
	return (int)(2 + 1 + i);
}

struct pfd { int fd; short ev, rev; };
struct ts { s64 s, ns; };

void _start_c(s64 *sp)
{
	int argc = (int)sp[0];
	char **argv = (char **)(sp + 1);
	if (argc < 2) {
		out("usage: mnllog deep_start,2 | deep_stop | set_storage_path,PATH\n");
		sc6(93, 2, 0, 0, 0, 0, 0);
	}
	const char *msg = argv[1];
	s64 fd = sc6(198, 1, 2, 0, 0, 0, 0);                    /* socket(AF_UNIX, SOCK_DGRAM, 0) */
	if (fd < 0) { out("socket failed "); outn(fd); out("\n"); sc6(93, 1, 0, 0, 0, 0, 0); }
	struct sun me, to;
	int ml = mk(&me, "mtk_mnld2mtklogger");
	s64 r = sc6(200, fd, (s64)&me, ml, 0, 0, 0);            /* bind: to get the answer */
	if (r < 0) { out("bind mtk_mnld2mtklogger failed "); outn(r); out(" (DebugLoggerUI running?), sending anyway\n"); }
	int tl = mk(&to, "mtk_mtklogger2mnld");
	r = sc6(206, fd, (s64)msg, (s64)slen(msg) + 1, 0, (s64)&to, tl);   /* sendto, with the NUL */
	out("sent \""); out(msg); out("\": "); outn(r); out("\n");
	if (r < 0) sc6(93, 1, 0, 0, 0, 0, 0);
	struct pfd p = { (int)fd, 1, 0 };
	struct ts t = { 3, 0 };
	for (;;) {
		r = sc6(73, (s64)&p, 1, (s64)&t, 0, 0, 0);          /* ppoll, 3 s */
		if (r <= 0) { out(r == 0 ? "no answer within 3 s\n" : "ppoll failed\n"); break; }
		char buf[512];
		r = sc6(207, fd, (s64)buf, sizeof buf - 1, 0, 0, 0);
		if (r <= 0) break;
		buf[r] = 0;
		out("answer: "); out(buf); out("\n");
	}
	sc6(93, 0, 0, 0, 0, 0, 0);
}

__asm__(".global _start\n_start:\n mov x0, sp\n and sp, x0, #~15\n bl _start_c\n");
