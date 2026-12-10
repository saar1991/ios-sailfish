/*
 * sweetgps: runs MediaTek's GNSS engine (libmnl.so from the WP210's vendor image) on iOS,
 * as Android's mnld does: chipset capability, the 20 porting-layer callbacks,
 * /dev/gpsdl0, the 0x74-byte init config and the 0x434-byte driver config (layouts read
 * from the WP210's mnld 11_1.01, MNL_VER_24102301ALPS05_7.00_00), mtk_gps_mnl_run.
 * NMEA goes to /var/mobile/gps/nmea.txt; libmnl's own messages to host.log.
 *
 * usage: sweetgps [seconds] [libmnl path]       options: /var/mobile/gps/gpshost.conf
 */
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/ucontext.h>
#include <time.h>
#include <unistd.h>
#include "sweetgps.h"

typedef int (*fn_cap)(void *pp);
typedef int (*fn_reg)(void *table);
typedef int (*fn_run)(void *init, void *drv);
typedef int (*fn_del)(uint32_t bits);
typedef int (*fn_stop)(void);

static uint8_t init_cfg[0x74];
static uint8_t drv_cfg[0x434];
static volatile int stop_now;
static FILE *nmea_f, *dbg_f;
static unsigned long n_nmea, n_app, n_dbg, n_events, b_dbg;
static char last_gga[160], last_rmc[160], last_gsa[160], last_acc[160];
static int gsv_inview;
static pthread_mutex_t nm_mu = PTHREAD_MUTEX_INITIALIZER;

/* ---------------------------------------------------------------- options */
static int opt_run = 300, opt_l5 = 0, opt_stop = 1, opt_agps_ret = -1, opt_capture = 1, opt_cal = 1;
/* MT6685 crystal trim (CAPID, kernel 0315 "capid N"): the preloader loads a default 0x88 because it cannot
 * read the modem's calibration; Android's modem then sets the calibrated value (this phone: 0x92 = 146).
 * Without it the GPS clock is ~3.5 ppm off and the satellites are not found. "capid 0" in the conf skips it. */
static int opt_capid = 146;
/* assistance data (agps.c): download at start (agps 0 = only use files already there), wait at most agps_wait s */
static int opt_agps = 1, opt_agps_wait = 25;
/* fixes to iOS's locationd (loc.m, CLSimulationManager): "loc 0" in the conf turns it off */
static int opt_loc = 1;
/* started by "sweetgps serve" (environment SWEETGPS_SERVICE): no host.log, nmea.txt, mnl-dbg.bin or dsp.cap, no
 * CoreLocation listener, a status line once a minute, and no positions in sweetgps's own lines */
static int opt_service;
static uint32_t opt_delete = 0;
static struct { int drv; uint32_t off, size; uint64_t val; char str[128]; int is_str; } ovr[64];
static int novr;

static void
load_conf(void)
{
	FILE *f = fopen(SG_ROOT "/gpshost.conf", "r");
	if (f == NULL) {
		return;
	}
	char line[256];
	while (fgets(line, sizeof line, f)) {
		char a[96] = "", b[128] = "", c[32] = "";
		line[strcspn(line, "\r\n")] = 0;
		if (line[0] == '#' || line[0] == 0) {
			continue;
		}
		int n = sscanf(line, "%95s %127s %31s", a, b, c);
		if (n < 2) {
			continue;
		}
		if (!strcmp(a, "run")) opt_run = atoi(b);
		else if (!strcmp(a, "l5")) opt_l5 = atoi(b);
		else if (!strcmp(a, "stop")) opt_stop = atoi(b);
		else if (!strcmp(a, "delete")) opt_delete = (uint32_t)strtoul(b, NULL, 0);
		else if (!strcmp(a, "agps_ret")) opt_agps_ret = atoi(b);
		else if (!strcmp(a, "trace")) sg_trace_io = atoi(b);
		else if (!strcmp(a, "capture")) opt_capture = atoi(b);
		else if (!strcmp(a, "cal")) opt_cal = atoi(b);
		else if (!strcmp(a, "capid")) opt_capid = atoi(b);
		else if (!strcmp(a, "agps")) opt_agps = atoi(b);
		else if (!strcmp(a, "loc")) opt_loc = atoi(b);
		else if (!strcmp(a, "locdelivery")) loc_opt_delivery = atoi(b);
		else if (!strcmp(a, "locrepeat")) loc_opt_repeat = atoi(b);
		else if (!strcmp(a, "locnow")) loc_opt_now = atoi(b);
		else if (!strcmp(a, "locmode")) loc_opt_mode = atoi(b);
		else if (!strcmp(a, "agps_wait")) opt_agps_wait = atoi(b);
		else if (!strcmp(a, "prop") && n == 3) sg_set_prop(b, c);
		else if ((!strcmp(a, "init") || !strcmp(a, "drv") || !strcmp(a, "drvstr")) && n >= 3 && novr < 64) {
			ovr[novr].drv = a[0] == 'd';
			ovr[novr].off = (uint32_t)strtoul(b, NULL, 0);
			if (!strcmp(a, "drvstr")) {
				ovr[novr].is_str = 1;
				strlcpy(ovr[novr].str, c, sizeof ovr[novr].str);
			} else {
				ovr[novr].val = strtoull(c, NULL, 0);
				ovr[novr].size = 4;
				char *sz = strchr(c, ':');
				if (sz) ovr[novr].size = (uint32_t)atoi(sz + 1);
			}
			novr++;
		}
		sg_log("conf: %s", line);
	}
	fclose(f);
}

/* ---------------------------------------------------------------- NMEA */
static int
nmea_field(const char *s, int idx, char *out, size_t n)
{
	int i = 0;
	const char *p = s;
	while (*p && i < idx) {
		if (*p++ == ',') i++;
	}
	size_t k = 0;
	while (*p && *p != ',' && *p != '*' && k + 1 < n) out[k++] = *p++;
	out[k] = 0;
	return (int)k;
}
static void
nmea_line(const char *tag, const char *buf, uint32_t len)
{
	char s[8192];                                           /* one second of NMEA for four systems is ~3 KB (512 cut the GSVs) */
	if (len >= sizeof s) len = sizeof s - 1;
	memcpy(s, buf, len);
	s[len] = 0;
	struct timespec ts;
	clock_gettime(CLOCK_REALTIME, &ts);
	pthread_mutex_lock(&nm_mu);
	if (nmea_f) {
		fprintf(nmea_f, "%ld.%03ld %s %s%s", (long)ts.tv_sec, ts.tv_nsec / 1000000, tag, s, (len && s[len - 1] == '\n') ? "" : "\n");
		fflush(nmea_f);
	}
	/* sentences may come several per call */
	char *save = NULL;                                      /* libmnl's threads use strtok() */
	for (char *line = strtok_r(s, "\r\n", &save); line; line = strtok_r(NULL, "\r\n", &save)) {
		if (line[0] != '$' || strlen(line) < 7) continue;
		const char *t = line + 3;                           /* GP/GN/GL/BD/GA... */
		if (!strncmp(t, "GGA", 3)) strlcpy(last_gga, line, sizeof last_gga);
		else if (!strncmp(t, "RMC", 3)) strlcpy(last_rmc, line, sizeof last_rmc);
		else if (!strncmp(t, "GSA", 3)) strlcpy(last_gsa, line, sizeof last_gsa);
		else if (!strncmp(t, "ACCURACY", 8)) strlcpy(last_acc, line, sizeof last_acc);
		else if (!strncmp(t, "GSV", 3)) {
			char f[16];
			if (nmea_field(line, 3, f, sizeof f)) gsv_inview = atoi(f);
		}
	}
	pthread_mutex_unlock(&nm_mu);
}

/* ---------------------------------------------------------------- the porting layer (mnld's table) */
static const char *ev_names[] = {"fix ready", "debug ready", "config ready", "test status ready", "buffer enough",
	"AGPS response", "PMTK response", "fix prohibited", "assist ready", "MNL start", "MNL restart", "MNL init fail",
	"request network location"};
static uint64_t
cb_event(uint64_t ev)
{
	n_events++;
	if ((unsigned)ev != 0) {                                /* fix ready comes every second */
		sg_log("cb event %u (%s)", (unsigned)ev, (unsigned)ev < 13 ? ev_names[ev] : "?");
	}
	return 0;
}
static uint64_t cb_app(const char *buf, uint64_t len) { n_app++; nmea_line("APP", buf, (uint32_t)len); return 0; }
static uint64_t cb_nmea(const char *buf, uint64_t len) { n_nmea++; nmea_line("NMEA", buf, (uint32_t)len); return 0; }
static uint64_t cb_sleep(uint64_t en) { sg_log("cb frame-sync sleep %u", (unsigned)(en & 0xff)); return 0; }
static uint64_t cb_meas_nw(void) { sg_log("cb frame-sync meas by network"); return 0; }
static uint64_t cb_meas(uint64_t v) { sg_log("cb frame-sync meas %d", (int)v); return 0; }
static uint64_t
cb_agps(uint64_t sel, uint64_t param, void *p)
{
	static int n;
	if (n++ < 40) sg_log("cb agps type %u param %u ptr %p -> %d", (unsigned)sel, (unsigned)param, p, opt_agps_ret);
	return (uint64_t)(int64_t)opt_agps_ret;
}
static uint64_t cb_pass(uint64_t x) { return x; }
static uint64_t
cb_enc(const uint8_t *src, uint8_t *dst, uint64_t len)
{
	uint32_t n = (uint32_t)len;
	for (uint32_t i = 0; i < n; i++) {
		uint8_t b = src[i];
		dst[i] = (uint8_t)(((b >> 2) | (b << 6)) ^ 0x63);
	}
	return n;
}
static uint64_t
cb_dec(uint8_t *dst, const uint8_t *src, uint64_t len)
{
	uint32_t n = (uint32_t)len;
	for (uint32_t i = 0; i < n; i++) {
		uint8_t b = src[i] ^ 0x63;
		dst[i] = (uint8_t)((b << 2) | (b >> 6));
	}
	return n;
}
static uint64_t cb_zero(void) { return 0; }
static uint64_t
cb_dbglog(const char *buf, uint64_t len)
{
	n_dbg++;
	b_dbg += (uint32_t)len;
	if (dbg_f) {
		fwrite(buf, 1, (uint32_t)len, dbg_f);
		fflush(dbg_f);
	}
	return 0;
}
static uint64_t cb_mainsock(void *a, uint64_t b) { (void)a; (void)b; return 0; }
static uint64_t cb_suspend(uint64_t a, uint64_t b) { sg_log("cb hw suspend/resume %u %u (not supported)", (unsigned)a, (unsigned)b); return (uint64_t)-1; }
static uint64_t cb_clkext(uint64_t en, uint64_t to) { sg_log("cb clock extension %u %u", (unsigned)en, (unsigned)to); return 0; }

static void *cb_table[21] = {
	(void *)cb_event, (void *)cb_app, (void *)cb_nmea, (void *)cb_sleep, (void *)cb_meas_nw, (void *)cb_meas,
	(void *)cb_agps, (void *)cb_pass, (void *)cb_enc, (void *)cb_dec, (void *)cb_zero, (void *)cb_zero,
	(void *)cb_dbglog, (void *)cb_zero, (void *)cb_mainsock, (void *)cb_suspend, (void *)cb_clkext,
	NULL, NULL, NULL, NULL,
};

/* ---------------------------------------------------------------- configs */
static void
put32(uint8_t *b, uint32_t off, uint32_t v) { memcpy(b + off, &v, 4); }
static void
put16(uint8_t *b, uint32_t off, uint16_t v) { memcpy(b + off, &v, 2); }
static void
putstr(uint8_t *b, uint32_t off, uint32_t max, const char *s) { strncpy((char *)b + off, s, max - 1); }

/*
 * Clock calibration, read the way mnld's linux_gps_init does on Android:
 *  - modem NVRAM /mnt/vendor/nvdata/md/NVRAM/CALIBRAT/ML4A_000: 16 bytes C0, C1, initU, lastU at
 *    offset 160 (64 only for 0x6893/0x6855/0x6789) -> init_cfg 0x48..0x57. With zeros libmnl does
 *    not know the co-clock crystal's offset and sweeps it: +36, -36, 0, +12, -12, +24, -24 ppm
 *    ($INT1 in the debug log), one hypothesis per 20 s, each ended by MTK_PARAM_CMD_RESTART
 *    (event 10, DSP reset).
 *  - AP NVRAM /mnt/vendor/nvdata/APCFG/APRDEB/GPS, 52-byte record: char dsp_dev[20], u32
 *    tcxo_hz @0x18, u32 tcxo_ppb @0x1c (16 bits used), u8 tcxo_type @0x20, u8 lna_mode @0x21,
 *    C0..lastU @0x24 (used for 0x6570/0x6580 only). hz -> 0x1c, ppb -> 0x18 (0 -> 2000),
 *    lna -> 0x28. The clock type stays 0xfe: mnld overrides it from gps_dl's clock flag (0x21).
 * The copies live in SG_ROOT as ML4A_000 and GPS_NVRAM.
 */
static void
load_cal(void)
{
	uint8_t b[52];
	int f = open(SG_ROOT "/ML4A_000", O_RDONLY);
	if (f >= 0) {
		ssize_t n = pread(f, b, 16, 160);
		close(f);
		if (n == 16) {
			memcpy(init_cfg + 0x48, b, 16);
			uint32_t v[4];
			memcpy(v, b, 16);
			sg_log("cal: ML4A_000 @160: C0 %u (%#x), C1 %u (%#x), initU %u, lastU %u",
			    v[0], v[0], v[1], v[1], v[2], v[3]);
		} else {
			sg_log("cal: ML4A_000: short read %zd", n);
		}
	} else {
		sg_log("cal: no " SG_ROOT "/ML4A_000: C0/C1 0, libmnl sweeps the crystal offset");
	}
	f = open(SG_ROOT "/GPS_NVRAM", O_RDONLY);
	if (f >= 0) {
		ssize_t n = pread(f, b, sizeof b, 0);
		close(f);
		if (n == (ssize_t)sizeof b) {
			uint32_t hz, ppb;
			memcpy(&hz, b + 0x18, 4);
			memcpy(&ppb, b + 0x1c, 4);
			char dev[21];
			memcpy(dev, b, 20);
			dev[20] = 0;
			for (int i = 0; dev[i]; i++) if (dev[i] < 32 || dev[i] > 126) dev[i] = '.';
			sg_log("cal: GPS_NVRAM: dev \"%s\", tcxo %u Hz, %u ppb, type %#x, lna %u", dev, hz, ppb & 0xffff, b[0x20], b[0x21]);
			if (hz) put32(init_cfg, 0x1c, hz);
			put16(init_cfg, 0x18, (ppb & 0xffff) ? (uint16_t)ppb : 2000);
			init_cfg[0x28] = b[0x21];
		} else {
			sg_log("cal: GPS_NVRAM: short read %zd", n);
		}
	}
}

static void
build_configs(const uint8_t *cap, int fd)
{
	uint32_t key, ver;
	memcpy(&key, cap + 0x14, 4);
	memcpy(&ver, cap + 0x18, 4);
	/* MTK_GPS_INIT_CFG (0x74) */
	put32(init_cfg, 0x00, 1);                               /* if_type: UART, no HW flow control */
	put32(init_cfg, 0x04, 0);                               /* pps_mode */
	put32(init_cfg, 0x08, 0);                               /* datum WGS84 */
	put32(init_cfg, 0x0c, 2);                               /* dgps_mode: SBAS */
	put16(init_cfg, 0x14, 100);                             /* pps_duty */
	init_cfg[0x17] = 0xfe;                                  /* clock type: co-clock (ioctl 11 = 0x21, coTMS buffer 2) */
	put16(init_cfg, 0x18, 2000);                            /* hw_Clock_Drift ppb */
	put32(init_cfg, 0x1c, 26000000);                        /* hw_Clock_Freq */
	put32(init_cfg, 0x20, 115200);                          /* if_link_spd */
	put32(init_cfg, 0x24, 1000);                            /* fix_interval: 1 Hz */
	init_cfg[0x28] = 0;                                     /* Int_LNA_Config */
	/* chip version | ACC_SNR mode bits: mnld 0x42b9c ORs {0x80000000, 0x40000000, 0xc0000000}[ACC_SNR - 1],
	 * mnl.prop ACC_SNR default 1 (Android sends 0x800002d0). 0xc0000000 (mode 3) = no satellites heard (runs 1-6). */
	put32(init_cfg, 0x2c, ver | 0x80000000u);
	put32(init_cfg, 0x34, key);                             /* chip key 0xffff6895 */
	if (opt_l5) {
		put32(init_cfg, 0x30, ver);
		put32(init_cfg, 0x3c, key);
	}
	put32(init_cfg, 0x44, cap[0x8]);                        /* GNSSOPMode = capability +8 (10: GP+GL+GA+BD+NI) */
	/* 0x48..0x57 C0/C1/initU/lastU: from the NVRAM copies, else 0 (load_cal) */
	if (opt_cal) load_cal();
	put32(init_cfg, 0x58, 1);
	init_cfg[0x5c] = 0;                                     /* PDN test */
	put32(init_cfg, 0x60, 0);                               /* eLNA pin (ioctl 16 unsupported) */
	put16(init_cfg, 0x64, 0xff);                            /* sv_type_agps_set: assistance for all constellations
	                                                         * (mnld 0x42d14 copies its 0xa1004; Android logs 255 in
	                                                         * libmnl's MNLop line; 0 = only GPS heard, test 10) */
	init_cfg[0x66] = 1;                                     /* not meta/factory */
	/* MTK_GPS_DRIVER_CFG (0x434) */
	drv_cfg[0x04] = 0x11;                                   /* DebugType: bit 0 debug log on, bit 4 through mnld (callback 12) */
	putstr(drv_cfg, 0x05, 30, "/data/vendor/gps/mtkgps.dat");
	putstr(drv_cfg, 0x23, 30, "/data/vendor/gps/mtkgps_ofl.dat");
	putstr(drv_cfg, 0x41, 128, "/data/vendor/log/gps/GPS_HOST");
	putstr(drv_cfg, 0xc1, 30, "/dev/gpsdl0");
	putstr(drv_cfg, 0xdf, 30, opt_l5 ? "/dev/gpsdl1" : "none");
	putstr(drv_cfg, 0xfd, 30, "UseCallback");               /* NMEA through the callbacks */
	putstr(drv_cfg, 0x11b, 30, "/dev/ttygserial");
	putstr(drv_cfg, 0x139, 30, "/data/vendor/gps/");
	putstr(drv_cfg, 0x157, 48, "/data/vendor/gps/EPO.DAT");
	putstr(drv_cfg, 0x187, 48, "/data/vendor/gps/EPOHAL.DAT");
	putstr(drv_cfg, 0x1b7, 48, "/data/vendor/gps/QEPO.DAT");
	putstr(drv_cfg, 0x1e7, 48, "/data/vendor/gps/QEPOHAL.DAT");
	putstr(drv_cfg, 0x217, 48, "/data/vendor/gps/QEPO_BD.DAT");
	putstr(drv_cfg, 0x247, 48, "/data/vendor/gps/QEPOTMP_BD.DAT");
	drv_cfg[0x27c] = 0;                                     /* CRTU */
	put32(drv_cfg, 0x280, (uint32_t)fd);                    /* dsp fd */
	put32(drv_cfg, 0x284, (uint32_t)-1);                    /* dsp2 (L5) fd */
	drv_cfg[0x288] = 0;
	put32(drv_cfg, 0x28c, 0x1900000);                       /* log file max */
	put32(drv_cfg, 0x290, 0x12c00000);                      /* log folder max */
	put32(drv_cfg, 0x294, 0xfffff);
	putstr(drv_cfg, 0x298, 30, "0.0");                      /* HAL version */
	putstr(drv_cfg, 0x2b6, 30, "11_1.01");                  /* mnld version */
	putstr(drv_cfg, 0x2d4, 48, "/data/vendor/gps/MTKNAV.DAT");
	putstr(drv_cfg, 0x304, 48, "/data/vendor/gps/MTKNAVHAL.DAT");
	putstr(drv_cfg, 0x334, 48, "/data/vendor/gps/QEPO_GA.DAT");
	putstr(drv_cfg, 0x364, 48, "/data/vendor/gps/QEPOTMP_GA.DAT");
	put16(drv_cfg, 0x394, 0x396);                           /* driver_cfg.ext: offset, size, magic, version */
	put16(drv_cfg, 0x396, 0x9e);
	put16(drv_cfg, 0x398, 0xaa55);
	put16(drv_cfg, 0x39a, 0x102);
	put32(drv_cfg, 0x39c, 0);                               /* ADC EMI address */
	put32(drv_cfg, 0x3a0, 0x50000);
	drv_cfg[0x3a4] = 0;                                     /* hw suspend off */
	drv_cfg[0x3a5] = 0;
	drv_cfg[0x3a6] = 0;
	putstr(drv_cfg, 0x3ec, 30, "/vendor/etc/");
	putstr(drv_cfg, 0x40a, 30, "/data/vendor/gps/");
	for (int i = 0; i < novr; i++) {
		uint8_t *b = ovr[i].drv ? drv_cfg : init_cfg;
		size_t lim = ovr[i].drv ? sizeof drv_cfg : sizeof init_cfg;
		if (ovr[i].is_str) {
			if (ovr[i].off + strlen(ovr[i].str) + 1 <= lim) strcpy((char *)b + ovr[i].off, ovr[i].str);
		} else if (ovr[i].off + ovr[i].size <= lim && ovr[i].size <= 8) {
			memcpy(b + ovr[i].off, &ovr[i].val, ovr[i].size);
		}
	}
}

static void
hexlog(const char *what, const uint8_t *b, size_t n)
{
	char line[3 * 32 + 16];
	for (size_t o = 0; o < n; o += 32) {
		size_t k = 0;
		for (size_t i = o; i < n && i < o + 32; i++) k += (size_t)snprintf(line + k, sizeof line - k, "%02x ", b[i]);
		sg_log("%s +%03zx: %s", what, o, line);
	}
}

static volatile int stop_sig;
static void on_term(int s) { stop_sig = s; stop_now = 1; }

/*
 * Service mode: the GPS run's stdin is a pipe from sweetgps serve, which writes "stop" or closes it to end the run
 * (serve test 2026-12-10 19:43: a SIGTERM to the run was not acted on within 60 s and the run was killed). EOF also
 * means serve is gone, and a GPS run without its service should not go on.
 */
static int
serve_says_stop(void)
{
	struct pollfd p = {.fd = 0, .events = POLLIN};
	if (poll(&p, 1, 0) <= 0) {
		return 0;
	}
	char b[16];
	ssize_t n = read(0, b, sizeof b);
	return n <= 0 || p.revents & (POLLHUP | POLLERR) || memchr(b, 's', (size_t)n) != NULL;
}

/* libmnl installs and masks signals of its own (bionic.c install/b_sigprocmask): keep ours working */
static void
keep_term_handler(void)
{
	static int told;
	int sigs[] = {SIGTERM, SIGINT, SIGHUP};
	sigset_t m;
	sigemptyset(&m);
	for (int i = 0; i < 3; i++) {
		struct sigaction cur;
		sigaction(sigs[i], NULL, &cur);
		if (cur.sa_handler != on_term) {
			if (!told++) {
				sg_log("signal %d handler was replaced (%p): ours again", sigs[i], (void *)cur.sa_handler);
			}
			signal(sigs[i], on_term);
		}
		sigaddset(&m, sigs[i]);
	}
	pthread_sigmask(SIG_UNBLOCK, &m, NULL);
}

static unsigned long
loff(uint64_t a)
{
	return a >= (uint64_t)lm_base && a < (uint64_t)lm_base + lm_span ? (unsigned long)(a - (uint64_t)lm_base) : 0;
}
/* a crash inside libmnl: report it in libmnl offsets (mnl.ann), with the frame-pointer chain */
static void
on_crash(int sig, siginfo_t *si, void *ucv)
{
	ucontext_t *uc = ucv;
	uint64_t pc = uc->uc_mcontext->__ss.__pc, lr = uc->uc_mcontext->__ss.__lr, fp = uc->uc_mcontext->__ss.__fp;
	sg_log("FATAL: signal %d, fault address %p, pc %#llx (libmnl +%#lx), lr %#llx (+%#lx), sp %#llx",
	    sig, si->si_addr, (unsigned long long)pc, loff(pc), (unsigned long long)lr, loff(lr),
	    (unsigned long long)uc->uc_mcontext->__ss.__sp);
	for (int i = 0; i < 16 && fp != 0 && (fp & 15) == 0 && fp > 0x100000000ull && fp < 0x800000000ull; i++) {
		uint64_t ra = ((uint64_t *)fp)[1];
		sg_log("  frame %d: return %#llx (libmnl +%#lx)", i, (unsigned long long)ra, loff(ra));
		fp = ((uint64_t *)fp)[0];
	}
	signal(sig, SIG_DFL);
	abort();
}
static volatile int stop_done;
static volatile const char *stop_step = "start";

/* a stop that hangs somewhere: say where, then end anyway (the kernel closes the GPS links) */
static void *
stop_watchdog(void *p)
{
	sleep(40);
	sg_log("stop: still not done after 40 s (at: %s): exiting", (const char *)stop_step);
	fflush(NULL);
	_exit(4);
	return p;
}

/* the stop call can hang inside libmnl: run it with a time limit */
static void *
stop_thread(void *p)
{
	int r = ((fn_stop)p)();
	sg_log("mtk_gps_mnl_stop -> %d", r);
	stop_done = 1;
	return NULL;
}

/* NMEA ddmm.mmmm + hemisphere -> degrees */
static double
nmea_deg(const char *v, const char *h)
{
	double x = atof(v);
	int d = (int)(x / 100.0);
	double deg = d + (x - d * 100.0) / 60.0;
	return (h[0] == 'S' || h[0] == 'W') ? -deg : deg;
}

/* the latest fix (GGA + RMC + MediaTek's $GNACCURACY) to locationd, once per new GGA time */
static void
loc_from_nmea(void)
{
	static char fed[16];
	char gga[160], rmc[160], acc[160];
	pthread_mutex_lock(&nm_mu);
	strlcpy(gga, last_gga, sizeof gga);
	strlcpy(rmc, last_rmc, sizeof rmc);
	strlcpy(acc, last_acc, sizeof acc);
	pthread_mutex_unlock(&nm_mu);
	char tm[16] = "", q[8] = "", lat[24] = "", ns[4] = "", lon[24] = "", ew[4] = "", hd[12] = "", alt[16] = "";
	nmea_field(gga, 1, tm, sizeof tm);
	nmea_field(gga, 6, q, sizeof q);
	if (!tm[0] || atoi(q) == 0 || !strcmp(tm, fed)) {
		return;
	}
	nmea_field(gga, 2, lat, sizeof lat);
	nmea_field(gga, 3, ns, sizeof ns);
	nmea_field(gga, 4, lon, sizeof lon);
	nmea_field(gga, 5, ew, sizeof ew);
	nmea_field(gga, 8, hd, sizeof hd);
	nmea_field(gga, 9, alt, sizeof alt);
	if (!lat[0] || !lon[0]) {
		return;
	}
	strlcpy(fed, tm, sizeof fed);
	double speed = -1, course = -1, when = (double)time(NULL);
	char st[4] = "", kn[16] = "", cs[16] = "", date[16] = "", rtm[16] = "";
	nmea_field(rmc, 1, rtm, sizeof rtm);
	nmea_field(rmc, 2, st, sizeof st);
	nmea_field(rmc, 7, kn, sizeof kn);
	nmea_field(rmc, 8, cs, sizeof cs);
	nmea_field(rmc, 9, date, sizeof date);
	if (st[0] == 'A') {
		if (kn[0]) speed = atof(kn) * 0.514444;
		if (cs[0]) course = atof(cs);
		if (strlen(date) == 6 && strlen(rtm) >= 6) {
			struct tm t = {0};
			t.tm_mday = (date[0] - '0') * 10 + (date[1] - '0');
			t.tm_mon = (date[2] - '0') * 10 + (date[3] - '0') - 1;
			t.tm_year = 100 + (date[4] - '0') * 10 + (date[5] - '0');
			t.tm_hour = (rtm[0] - '0') * 10 + (rtm[1] - '0');
			t.tm_min = (rtm[2] - '0') * 10 + (rtm[3] - '0');
			t.tm_sec = (rtm[4] - '0') * 10 + (rtm[5] - '0');
			time_t u = timegm(&t);
			if (u > 0) when = (double)u + atof(rtm + 6);
		}
	}
	/* $GNACCURACY: horizontal (m), course (deg), speed (m/s), vertical (m) */
	double hacc = hd[0] ? atof(hd) * 5.0 : 50.0, cacc = -1, sacc = -1, vacc = 30.0;
	char a1[16] = "", a2[16] = "", a3[16] = "", a4[16] = "";
	if (acc[0] && nmea_field(acc, 1, a1, sizeof a1) && nmea_field(acc, 2, a2, sizeof a2) && nmea_field(acc, 3, a3, sizeof a3) &&
	    nmea_field(acc, 4, a4, sizeof a4)) {
		hacc = atof(a1);
		cacc = atof(a2);
		sacc = atof(a3);
		vacc = atof(a4);
	}
	if (speed < 0) sacc = -1;
	if (course < 0) cacc = -1;
	loc_feed(nmea_deg(lat, ns), nmea_deg(lon, ew), alt[0] ? atof(alt) : 0.0, hacc, vacc, speed, sacc, course, cacc, when);
}

int
main(int argc, char **argv)
{
	setvbuf(stdout, NULL, _IOLBF, 0);
	mkdir(SG_ROOT, 0755);
	mkdir(SG_ROOT "/log", 0755);
	if (argc > 1 && !strcmp(argv[1], "loc")) { /* only the Location Services check (loc.m), no GPS */
		loc_prepare();
		return 0;
	}
	if (argc > 1 && !strcmp(argv[1], "locstatus")) { /* only looks (loc.m), changes nothing */
		loc_status();
		return 0;
	}
	if (argc > 1 && !strcmp(argv[1], "locwatch")) { /* loc.m: an ordinary CoreLocation client */
		loc_watch(argc > 2 ? atoi(argv[2]) : 30);
		return 0;
	}
	if (argc > 1 && !strcmp(argv[1], "serve")) { /* serve.m: GPS on demand, the background service */
		return serve_cmd(argc - 2, argv + 2);
	}
	if (argc > 1 && !strcmp(argv[1], "techwatch")) { /* tech.m: which location technologies locationd uses */
		return techwatch_cmd(argc - 2, argv + 2);
	}
	if (argc > 1 && !strcmp(argv[1], "mg")) { /* mg.m */
		return mg_cmd(argc - 2, argv + 2);
	}
	if (argc > 1 && !strcmp(argv[1], "mgset")) {
		return mgset_cmd(argc - 2, argv + 2);
	}
	if (argc > 1 && !strcmp(argv[1], "mgsym")) {
		return mgsym_cmd(argc - 2, argv + 2);
	}
	if (argc > 1 && !strcmp(argv[1], "ioroot")) {
		return ioroot_cmd(argc - 2, argv + 2);
	}
	if (argc > 1 && !strcmp(argv[1], "objc")) { /* oslog.m: list a class's methods */
		return objc_cmd(argc - 2, argv + 2);
	}
	if (argc > 1 && !strcmp(argv[1], "oslog")) { /* oslog.m: read iOS's system log */
		return oslog_cmd(argc - 2, argv + 2);
	}
	if (argc > 1 && !strcmp(argv[1], "pref")) { /* pref.c: read or change one iOS setting */
		return pref_cmd(argc - 2, argv + 2);
	}
	opt_service = getenv(SG_SERVICE_ENV) != NULL;
	if (opt_service) {
		sg_hostlog = 0;
	}
	/* a stop request during start-up only ends the main loop early, so the engine still stops cleanly */
	signal(SIGTERM, on_term);
	signal(SIGINT, on_term);
	signal(SIGHUP, on_term);
	/*
	 * The signal mask, set rather than added to: everything open except these three, which only the main thread
	 * takes (every thread created from now on, libmnl's and agps's, inherits them blocked; the main loop
	 * unblocks them for itself, keep_term_handler). serve tests 2026-12-10: serve started the run from a
	 * dispatch worker thread, whose mask (all signals blocked) the run inherited. Then SIGTERM was never taken
	 * (test 1: killed after 60 s), and mtk_gps_mnl_stop, which stops libmnl's threads with Linux signal 34
	 * (Darwin SIGUSR2), hung (> 10 s, normally 2 ms) with close(/dev/gpsdl1) blocked behind a reader's read
	 * (test 2). Runs started from a shell never had a blocked mask, and their stops were always clean.
	 */
	sigset_t term_set;
	sigemptyset(&term_set);
	sigaddset(&term_set, SIGTERM);
	sigaddset(&term_set, SIGINT);
	sigaddset(&term_set, SIGHUP);
	pthread_sigmask(SIG_SETMASK, &term_set, NULL);
	/* only one GPS run at a time: a second one on the same links breaks both (2026-12-09). The lock goes
	 * with the process, also when it crashes. */
	static int lock_fd = -1;
	lock_fd = open(SG_ROOT "/gps.lock", O_RDWR | O_CREAT, 0644);
	if (lock_fd < 0 || flock(lock_fd, LOCK_EX | LOCK_NB) != 0) {
		sg_log("another GPS run holds %s/gps.lock (%s): not starting", SG_ROOT, lock_fd < 0 ? strerror(errno) : "busy");
		return 3;
	}
	mkdir(SG_ROOT "/etc", 0755);
	mkdir(SG_ROOT "/sock", 0755);
	const char *lib = argc > 2 ? argv[2] : SG_ROOT "/libmnl.so";
	sg_set_prop("persist.vendor.connsys.chipid", "0x6895");
	sg_set_prop("vendor.connsys.adie.chipid", "0x6637");
	sg_set_prop("vendor.connsys.driver.ready", "yes");
	sg_set_prop("ro.build.type", "userdebug");
	sg_trace_io = 24;
	load_conf();
	if (argc > 1) opt_run = atoi(argv[1]);
	if (opt_service) {
		opt_capture = 0;
	}
	sg_log("sweetgps: libmnl %s, run %d s, L5 %s, delete %#x", lib, opt_run, opt_l5 ? "on" : "off", opt_delete);
	if (opt_capid > 0 && opt_capid < 256) {
		int cfd = open("/dev/sweetctl", O_WRONLY);
		char cmd[32];
		int n = snprintf(cmd, sizeof cmd, "capid %d\n", opt_capid);
		ssize_t w = cfd >= 0 ? write(cfd, cmd, (size_t)n) : -1;
		sg_log("capid: %d (%#x) -> /dev/sweetctl: %s", opt_capid, opt_capid, w == n ? "ok" : strerror(errno));
		if (cfd >= 0) close(cfd);
	}
	if (opt_loc) {
		loc_prepare();
		if (!opt_service) {
			loc_watch_start(); /* loc.m: does locationd hand the fixes on to apps? */
		}
	}
	if (opt_agps) {
		agps_download(opt_agps_wait);
	}
	if (!opt_service) {
		nmea_f = fopen(SG_ROOT "/nmea.txt", "a");
		dbg_f = fopen(SG_ROOT "/log/mnl-dbg.bin", "w");
	}
	if (opt_capture) {
		sg_cap = fopen(SG_ROOT "/log/dsp.cap", "w");
	}

	char err[512];
	int miss = lm_load(lib, sg_resolve, err, sizeof err);
	if (miss < 0) {
		sg_log("load failed: %s", err);
		return 1;
	}
	if (miss > 0) {
		sg_log("warning: %d imports missing (they abort if called)", miss);
	}
	fn_cap get_cap = (fn_cap)lm_dlsym("mtk_gps_get_chipset_capability");
	fn_reg reg = (fn_reg)lm_dlsym("mtk_gps_sys_function_register");
	fn_run run = (fn_run)lm_dlsym("mtk_gps_mnl_run");
	fn_del del = (fn_del)lm_dlsym("mtk_gps_delete_nv_data");
	fn_stop stop = (fn_stop)lm_dlsym("mtk_gps_mnl_stop");
	if (!get_cap || !reg || !run) {
		sg_log("libmnl lacks the expected exports");
		return 1;
	}

	/* the chipset table: L5 as asked (conf "l5 1" needs kernel 0316's /dev/gpsdl1) */
	int found = 0;
	uint8_t *capp_l5 = NULL;
	for (int i = 0; i < 13; i++) {
		uint64_t *e = (uint64_t *)(lm_base + 0x6c1500 + 16 * i);
		uint8_t *chip = (uint8_t *)e[0], *capp = (uint8_t *)e[1];
		if (chip < lm_base || chip >= lm_base + lm_span || capp < lm_base || capp >= lm_base + lm_span) {
			break;
		}
		if (!strcmp((char *)chip, "0x6895") && !strcmp((char *)chip + 0x5c, "0x6637")) {
			found = 1;
			sg_log("chipset table entry %d: 0x6895/0x6637, L5 %d -> %d", i, capp[0xe], opt_l5);
			capp[0xe] = (uint8_t)opt_l5;
			capp_l5 = &capp[0xe];
		}
	}
	if (!found) {
		sg_log("warning: 0x6895/0x6637 not found in the chipset table (another libmnl build?)");
	}
	static uint8_t chipin[0x100], cap[0x100];
	strcpy((char *)chipin, "0x6895");
	strcpy((char *)chipin + 0x5c, "0x6637");
	void *pp[2] = {chipin, cap};
	int r = get_cap(pp);
	sg_log("mtk_gps_get_chipset_capability -> %d", r);
	hexlog("capability", cap, 0xcc);
	r = reg(cb_table);
	sg_log("mtk_gps_sys_function_register -> %d", r);

	/* started by serve right after boot (2026-12-10 21:19, uptime 7.8 s): the GPS links may not exist yet */
	for (int i = 0; i < 90 && !stop_now && (access("/dev/gpsdl0", F_OK) != 0 || (opt_l5 && access("/dev/gpsdl1", F_OK) != 0));
	    i++) {
		if (i == 0) {
			sg_log("waiting for /dev/gpsdl0%s (early in boot?)", opt_l5 ? " and /dev/gpsdl1" : "");
		}
		if (opt_service && serve_says_stop()) {
			stop_now = 1;
		}
		sleep(1);
	}
	int fd = open("/dev/gpsdl0", O_RDWR);
	if (fd < 0) {
		sg_log("open /dev/gpsdl0: %s", strerror(errno));
		return 1;
	}
	sg_set_gps_fd(fd);
	sg_log("/dev/gpsdl0 open: fd %d", fd);
	int fd2 = -1;
	if (opt_l5) {                                           /* kernel 0316+: the L5 data link */
		fd2 = open("/dev/gpsdl1", O_RDWR);
		if (fd2 < 0) {
			sg_log("open /dev/gpsdl1: %s (L5 off for this run)", strerror(errno));
			opt_l5 = 0;
			if (capp_l5) {
				*capp_l5 = 0;
			}
			cap[0xe] = 0;
		} else {
			sg_set_gps_fd2(fd2);
			sg_log("/dev/gpsdl1 open: fd %d", fd2);
		}
	}
	build_configs(cap, fd);
	if (fd2 >= 0) {
		put32(drv_cfg, 0x284, (uint32_t)fd2);               /* dsp2 (L5) fd */
	}
	hexlog("init_cfg", init_cfg, sizeof init_cfg);
	hexlog("driver_cfg", drv_cfg, sizeof drv_cfg);
	if (del) {
		r = del(opt_delete);
		sg_log("mtk_gps_delete_nv_data(%#x) -> %d", opt_delete, r);
	}
	struct sigaction ca;
	memset(&ca, 0, sizeof ca);
	ca.sa_sigaction = on_crash;
	ca.sa_flags = SA_SIGINFO | SA_RESETHAND;
	sigaction(SIGSEGV, &ca, NULL);
	sigaction(SIGBUS, &ca, NULL);
	sigaction(SIGILL, &ca, NULL);
	sigaction(SIGFPE, &ca, NULL);
	r = run(init_cfg, drv_cfg);
	sg_log("mtk_gps_mnl_run -> %d%s", r, r == 18 ? " (ok)" : "");
	agps_inject();                                          /* as mnld's linux_gps_init after mtk_gps_mnl_run */

	time_t t0 = time(NULL), last = 0;
	const char *stop_why = "time";
	while (!stop_now && time(NULL) - t0 < opt_run) {
		sleep(1);
		keep_term_handler();
		if (opt_service && serve_says_stop()) {
			stop_now = 1;
			stop_why = "sweetgps serve";
			break;
		}
		if (opt_loc) {
			loc_from_nmea();
			loc_pause_if_stale(10);
		}
		time_t now = time(NULL);
		if (now - last >= (opt_service ? 60 : 5)) {
			last = now;
			pthread_mutex_lock(&nm_mu);
			char fix[16] = "", lat[24] = "", ns[4] = "", lon[24] = "", ew[4] = "", used[8] = "", hdop[12] = "";
			nmea_field(last_gga, 6, fix, sizeof fix);
			nmea_field(last_gga, 2, lat, sizeof lat);
			nmea_field(last_gga, 3, ns, sizeof ns);
			nmea_field(last_gga, 4, lon, sizeof lon);
			nmea_field(last_gga, 5, ew, sizeof ew);
			nmea_field(last_gga, 7, used, sizeof used);
			nmea_field(last_gga, 8, hdop, sizeof hdop);
			pthread_mutex_unlock(&nm_mu);
			if (opt_service) {                              /* no position in the service's log */
				lat[0] = ns[0] = lon[0] = ew[0] = 0;
			}
			sg_log("t+%lds: DSP read %lu/%lu B, write %lu/%lu B; nmea %lu app %lu dbg %lu (%lu B) events %lu; "
			    "fix %s, %s sats used, %d in view, hdop %s, %s%s %s%s",
			    (long)(now - t0), sg_n_read, sg_b_read, sg_n_write, sg_b_write, n_nmea, n_app, n_dbg, b_dbg, n_events,
			    fix[0] ? fix : "-", used[0] ? used : "0", gsv_inview, hdop[0] ? hdop : "-", lat, ns, lon, ew);
		}
	}
	if (stop_sig) {
		stop_why = "signal";
	}
	sg_log("stopping (%s%s)", stop_why, stop_sig == SIGTERM ? " SIGTERM" : "");
	pthread_t wd;
	pthread_create(&wd, NULL, stop_watchdog, NULL);
	if (opt_loc) {
		stop_step = "loc_stop";
		loc_watch_stop();
		loc_stop();
	}
	stop_step = "mtk_gps_mnl_stop";
	if (stop && opt_stop) {
		pthread_t th;
		pthread_create(&th, NULL, stop_thread, (void *)stop);
		for (int i = 0; i < 100; i++) {
			usleep(100000);
			if (stop_done) break;
		}
	}
	if (!stop_done) {
		sg_log("stop: mtk_gps_mnl_stop not done after 10 s");
	}
	stop_step = "close /dev/gpsdl0";
	close(fd);
	if (fd2 >= 0) {
		stop_step = "close /dev/gpsdl1";
		close(fd2);
	}
	stop_step = "end";
	if (opt_service) {
		char fix[16] = "";
		nmea_field(last_gga, 6, fix, sizeof fix);
		sg_log("done: last fix quality %s", fix[0] ? fix : "-");
	} else {
		sg_log("done: last GGA %s | last RMC %s | last GSA %s", last_gga, last_rmc, last_gsa);
	}
	fflush(NULL);
	_exit(0);
}
