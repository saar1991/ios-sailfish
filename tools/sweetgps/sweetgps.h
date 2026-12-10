#ifndef SWEETGPS_H
#define SWEETGPS_H
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#define SG_ROOT "/var/mobile/gps"

/* elfload.c */
extern uint8_t *lm_base;
extern size_t lm_span;
int lm_load(const char *path, void *(*resolve)(const char *name), char *err, size_t errlen);
void *lm_dlsym(const char *name);

/* bionic.c */
extern char missing_names[2048];
void sg_missing_import(void);
void *sg_resolve(const char *name);
void sg_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void sg_set_gps_fd(int fd);
void sg_set_gps_fd2(int fd);
void sg_set_prop(const char *key, const char *value);
const char *sg_map_path(const char *in, char *buf, size_t n);
extern int sg_trace_io;
extern int sg_hostlog;
extern FILE *sg_cap;
extern volatile unsigned long sg_n_read, sg_n_write, sg_b_read, sg_b_write;
/* loc.m */
int loc_feed(double lat, double lon, double alt, double hacc, double vacc, double speed, double sacc, double course,
    double cacc, double when);
void loc_stop(void);
void loc_pause_if_stale(int secs);
void loc_sim_clear(void);
extern int loc_opt_delivery, loc_opt_repeat, loc_opt_now, loc_opt_mode;
int oslog_cmd(int argc, char **argv);
int objc_cmd(int argc, char **argv);
int mg_cmd(int argc, char **argv);
int mgset_cmd(int argc, char **argv);
int ioroot_cmd(int argc, char **argv);
int mgsym_cmd(int argc, char **argv);
void loc_prepare(void);
void loc_status(void);
void loc_watch(int secs);
void loc_watch_start(void);
void loc_watch_stop(void);
void loc_cs_log(const char *when);
int pref_cmd(int argc, char **argv);
int techwatch_cmd(int argc, char **argv);
int serve_cmd(int argc, char **argv);
#define SG_SERVICE_ENV "SWEETGPS_SERVICE"
/* agps.c */
void agps_download(int wait_s);
void agps_inject(void);
#endif
