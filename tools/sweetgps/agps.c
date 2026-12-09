/*
 * agps.c: assistance data for libmnl, as the WP210's mnld 11_1.01 gets it.
 *
 * mnld downloads MediaTek's ephemeris predictions with libcurl from https://sgepodownload.mediatek.com/
 * (https://sfepodownload.mediatek.com/ after 2 failed tries): URL = server + file + "?retryCount=" + n, no
 * credentials, no certificate check (getEpoUrl/getQepoUrl/getMtkNavUrl, curl_easy_download), into these
 * files, then calls a libmnl agent function that takes no arguments and reads the file named in
 * MTK_GPS_DRIVER_CFG (returns -1 on failure); on success mnld deletes the downloaded file:
 *   EPO_GR_3_1.DAT  GPS + GLONASS, 3 days (48384 bytes)  -> EPOHAL.DAT     mtk_agps_agent_epo_file_update
 *   QG_R.DAT        GPS + GLONASS, 6 hours (4032)        -> QEPOHAL.DAT    mtk_agps_agent_qepo_file_update
 *   QBD2.DAT        BeiDou, 6 hours                      -> QEPOTMP_BD.DAT mtk_agps_agent_qepo_bd_file_update
 *   QGA.DAT         Galileo, 6 hours                     -> QEPOTMP_GA.DAT mtk_agps_agent_qepo_ga_file_update
 *   MTKNAV.DAT      broadcast ephemeris (MD5 skipped)    -> MTKNAVHAL.DAT  mtk_agps_agent_mtknav_file_update
 * (linux_gps_init calls the EPO and QEPO updates right after mtk_gps_mnl_run.)
 *
 * Here: agps_download() fetches each file again once its last download (stamp agps-FILE.stamp) is older than
 * a day (EPO) or an hour (the others), with CFNetwork, in a thread, waiting at most
 * `wait_s` seconds (a late download is used at the next start); agps_inject() hands every file present to
 * libmnl after mtk_gps_mnl_run. Files put into /var/mobile/gps by hand under the same names work too.
 */
#include <CoreFoundation/CoreFoundation.h>
#include <CFNetwork/CFNetwork.h>
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "sweetgps.h"

struct agps_file {
	const char *remote;     /* on the server */
	const char *hal;        /* what libmnl's update function reads */
	const char *target;     /* what libmnl keeps it as */
	const char *update;     /* libmnl export */
	int max_age_min;
};

static const struct agps_file agps_files[] = {
	{ "EPO_GR_3_1.DAT", "EPOHAL.DAT", "EPO.DAT", "mtk_agps_agent_epo_file_update", 24 * 60 },
	{ "QG_R.DAT", "QEPOHAL.DAT", "QEPO.DAT", "mtk_agps_agent_qepo_file_update", 60 },
	{ "QBD2.DAT", "QEPOTMP_BD.DAT", "QEPO_BD.DAT", "mtk_agps_agent_qepo_bd_file_update", 60 },
	{ "QGA.DAT", "QEPOTMP_GA.DAT", "QEPO_GA.DAT", "mtk_agps_agent_qepo_ga_file_update", 60 },
	{ "MTKNAV.DAT", "MTKNAVHAL.DAT", "MTKNAV.DAT", "mtk_agps_agent_mtknav_file_update", 60 },
};
#define AGPS_N ((int)(sizeof(agps_files) / sizeof(agps_files[0])))

static const char *agps_servers[] = { "https://sgepodownload.mediatek.com/", "https://sfepodownload.mediatek.com/" };

static long
file_age_min(const char *name)
{
	char p[256];
	struct stat st;
	snprintf(p, sizeof p, SG_ROOT "/%s", name);
	if (stat(p, &st) != 0 || st.st_size == 0) {
		return -1;
	}
	return (long)(time(NULL) - st.st_mtime) / 60;
}

/* one HTTPS GET into `path`; returns the byte count, or -1 */
static long
http_get(const char *url, const char *path, int *status)
{
	*status = 0;
	CFURLRef u = CFURLCreateWithBytes(NULL, (const UInt8 *)url, (CFIndex)strlen(url), kCFStringEncodingUTF8, NULL);
	if (!u) {
		return -1;
	}
	CFHTTPMessageRef req = CFHTTPMessageCreateRequest(NULL, CFSTR("GET"), u, kCFHTTPVersion1_1);
	CFHTTPMessageSetHeaderFieldValue(req, CFSTR("User-Agent"), CFSTR("sweetgps"));
	CFReadStreamRef rs = CFReadStreamCreateForHTTPRequest(NULL, req);
	CFReadStreamSetProperty(rs, kCFStreamPropertyHTTPShouldAutoredirect, kCFBooleanTrue);
	/* as mnld (CURLOPT_SSL_VERIFYPEER/VERIFYHOST 0): libmnl verifies the files itself */
	const void *k[] = { kCFStreamSSLValidatesCertificateChain };
	const void *v[] = { kCFBooleanFalse };
	CFDictionaryRef ssl = CFDictionaryCreate(NULL, k, v, 1, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
	CFReadStreamSetProperty(rs, kCFStreamPropertySSLSettings, ssl);
	CFRelease(ssl);
	long total = -1;
	FILE *f = NULL;
	CFHTTPMessageRef resp = NULL;
	UInt8 buf[8192];
	CFIndex n = 0;
	if (!CFReadStreamOpen(rs)) {
		goto out;
	}
	f = fopen(path, "wb");
	if (!f) {
		goto out;
	}
	total = 0;
	while ((n = CFReadStreamRead(rs, buf, sizeof buf)) > 0) {
		if (fwrite(buf, 1, (size_t)n, f) != (size_t)n) {
			n = -1;
			break;
		}
		total += n;
	}
	if (n < 0) {
		CFErrorRef e = CFReadStreamCopyError(rs);
		if (e) {
			sg_log("agps: %s: stream error %ld", url, (long)CFErrorGetCode(e));
			CFRelease(e);
		}
		total = -1;
	}
	resp = (CFHTTPMessageRef)CFReadStreamCopyProperty(rs, kCFStreamPropertyHTTPResponseHeader);
	if (resp) {
		*status = (int)CFHTTPMessageGetResponseStatusCode(resp);
		CFRelease(resp);
	}
out:
	if (f) {
		fclose(f);
	}
	CFReadStreamClose(rs);
	CFRelease(rs);
	CFRelease(req);
	CFRelease(u);
	return total;
}

static pthread_mutex_t agps_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t agps_cv = PTHREAD_COND_INITIALIZER;
static int agps_done;

static void *
agps_thread(void *arg)
{
	(void)arg;
	for (int i = 0; i < AGPS_N; i++) {
		const struct agps_file *a = &agps_files[i];
		char stamp_name[64];
		snprintf(stamp_name, sizeof stamp_name, "agps-%s.stamp", a->remote);
		long age_s = file_age_min(stamp_name), age_h = file_age_min(a->hal);
		if (age_h >= 0 && age_h < a->max_age_min) {
			sg_log("agps: %s: %s already here (%ld min old)", a->remote, a->hal, age_h);
			continue;
		}
		if (age_s >= 0 && age_s < a->max_age_min) {
			sg_log("agps: %s: downloaded %ld min ago, not again yet", a->remote, age_s);
			continue;
		}
		char url[256], part[256], hal[256];
		snprintf(part, sizeof part, SG_ROOT "/%s.part", a->hal);
		snprintf(hal, sizeof hal, SG_ROOT "/%s", a->hal);
		for (int tryn = 0; tryn < 3; tryn++) {
			snprintf(url, sizeof url, "%s%s?retryCount=%d", agps_servers[tryn < 2 ? 0 : 1], a->remote, tryn);
			int st = 0;
			time_t t0 = time(NULL);
			long n = http_get(url, part, &st);
			sg_log("agps: GET %s -> HTTP %d, %ld bytes, %ld s", url, st, n, (long)(time(NULL) - t0));
			if (n > 0 && st == 200) {
				if (rename(part, hal) == 0) {
					char sp[256];
					snprintf(sp, sizeof sp, SG_ROOT "/%s", stamp_name);
					FILE *sf = fopen(sp, "w");
					if (sf) {
						fprintf(sf, "%ld\n", n);
						fclose(sf);
					}
					sg_log("agps: %s saved as %s", a->remote, a->hal);
				} else {
					sg_log("agps: rename %s: %s", hal, strerror(errno));
				}
				break;
			}
			unlink(part);
		}
	}
	pthread_mutex_lock(&agps_mu);
	agps_done = 1;
	pthread_cond_signal(&agps_cv);
	pthread_mutex_unlock(&agps_mu);
	return NULL;
}

void
agps_download(int wait_s)
{
	pthread_t th;
	if (pthread_create(&th, NULL, agps_thread, NULL) != 0) {
		sg_log("agps: no thread");
		return;
	}
	pthread_detach(th);
	struct timespec ts;
	clock_gettime(CLOCK_REALTIME, &ts);
	ts.tv_sec += wait_s;
	pthread_mutex_lock(&agps_mu);
	while (!agps_done) {
		if (pthread_cond_timedwait(&agps_cv, &agps_mu, &ts) == ETIMEDOUT) {
			break;
		}
	}
	int done = agps_done;
	pthread_mutex_unlock(&agps_mu);
	sg_log("agps: downloads %s", done ? "finished" : "still running after the wait; going on (used next time)");
}

void
agps_inject(void)
{
	for (int i = 0; i < AGPS_N; i++) {
		const struct agps_file *a = &agps_files[i];
		char hal[256];
		snprintf(hal, sizeof hal, SG_ROOT "/%s", a->hal);
		if (access(hal, R_OK) != 0) {
			continue;
		}
		int (*fn)(void) = (int (*)(void))lm_dlsym(a->update);
		if (!fn) {
			sg_log("agps: libmnl has no %s", a->update);
			continue;
		}
		int r = fn();
		sg_log("agps: %s() for %s -> %d", a->update, a->hal, r);
		if (r != -1) {
			unlink(hal);        /* as mnld: libmnl has taken it into its own file */
		}
	}
}
