/*
 * loc.m: hands sweetgps's fixes to iOS's locationd, so Maps and every app see them.
 *
 * There is no GPS chip driver for locationd to talk to on the WP210, so this uses the same path as Xcode's
 * location simulation: CoreLocation's private CLSimulationManager, an XPC client of locationd that needs the
 * com.apple.locationd.simulation entitlement (ent.plist). The call sequence is Xcode's / udevs' locsim's:
 * stopLocationSimulation, clearSimulatedLocations, appendSimulatedLocation:, flush, startLocationSimulation,
 * once per fix. loc_stop() ends the simulation so the last fix does not stay forever.
 */
#import <Foundation/Foundation.h>
#import <CoreLocation/CoreLocation.h>
#include <dlfcn.h>
#include <errno.h>
#include <notify.h>
#include <objc/message.h>
#include <signal.h>
#include <string.h>
#include <unistd.h>

#include "sweetgps.h"

int loc_opt_delivery = 0, loc_opt_repeat = 1, loc_opt_now = 1, loc_opt_mode = 0; /* conf: locdelivery, locrepeat, locnow, locmode */
static CLLocation *loc_last_fed; /* the last fix handed to locationd (only compared, never logged) */

int proc_listallpids(void *buffer, int buffersize);
int proc_pidpath(int pid, void *buffer, uint32_t buffersize);
int csops(pid_t pid, unsigned int ops, void *useraddr, size_t usersize);
typedef struct __SecTask *SecTaskRef;
SecTaskRef SecTaskCreateFromSelf(CFAllocatorRef allocator);
CFTypeRef SecTaskCopyValueForEntitlement(SecTaskRef task, CFStringRef entitlement, CFErrorRef *error);

/*
 * Can the system see sweetgps's entitlements? locationd checks them per XPC connection (simulation,
 * authorizeapplications); the kernel (sweet_amfi.c) gives them out only for CS_VALID processes, the DER blob
 * straight from the signature. Logs the code-signing flags, the XML and DER blob sizes the kernel returns and
 * what the Security framework reads for com.apple.locationd.simulation.
 */
void
loc_cs_log(const char *when)
{
	static uint8_t buf[65536];
	uint32_t fl = 0;
	int r = csops(getpid(), 0 /* CS_OPS_STATUS */, &fl, sizeof fl);
	sg_log("cs %s: flags %#x (r %d): valid %d signed %d platform %d debugged %d get-task-allow %d hard %d kill %d", when, fl, r,
	    !!(fl & 0x1), !!(fl & 0x20000000), !!(fl & 0x4000000), !!(fl & 0x10000000), !!(fl & 0x4), !!(fl & 0x100), !!(fl & 0x200));
	for (unsigned op = 7; op <= 16; op += 9) { /* 7 CS_OPS_ENTITLEMENTS_BLOB (XML), 16 CS_OPS_DER_ENTITLEMENTS_BLOB */
		memset(buf, 0, 8);
		r = csops(getpid(), op, buf, sizeof buf);
		uint32_t len = ((uint32_t)buf[4] << 24) | ((uint32_t)buf[5] << 16) | ((uint32_t)buf[6] << 8) | buf[7];
		sg_log("cs %s: %s entitlements blob: r %d errno %d, magic %02x%02x%02x%02x, %u bytes", when, op == 7 ? "XML" : "DER", r,
		    r ? errno : 0, buf[0], buf[1], buf[2], buf[3], len);
	}
	SecTaskRef t = SecTaskCreateFromSelf(NULL);
	CFTypeRef v = t ? SecTaskCopyValueForEntitlement(t, CFSTR("com.apple.locationd.simulation"), NULL) : NULL;
	sg_log("cs %s: Security framework sees com.apple.locationd.simulation = %s", when, v == kCFBooleanTrue ? "true" : v ? "other" : "nothing");
	if (v) CFRelease(v);
	if (t) CFRelease(t);
}

/*
 * locwatch: an ordinary CoreLocation client inside sweetgps, so the run itself shows whether locationd hands the
 * simulated fixes on to apps (Maps cannot draw its map or the dot on this port: no Metal). A command-line tool is
 * not an authorized client, so the watcher runs on behalf of a small bundle of its own
 * (/var/mobile/gps/SweetGPS.bundle, like the system's /System/Library/LocationBundles) that sweetgps authorizes
 * with the authorizeapplications entitlement. Logs accuracy, age, "simulated" and the distance to the last fix
 * sweetgps gave; never the position. Delegate calls arrive on a dispatch queue, no run loop needed.
 */
/* /var is a link to /private/var: CoreLocation may key the bundle by its real path, so both are authorized and
 * the listener uses the real one (run 2026-12-10 00:00: authorized as /var/..., the listener still got 0 + denied) */
#define SG_LOC_BUNDLE "/private/var/mobile/gps/SweetGPS.bundle"
#define SG_LOC_BUNDLE_LINK "/var/mobile/gps/SweetGPS.bundle"
static int w_tries;
static void loc_watch_make(void);
@interface SGLocWatch : NSObject <CLLocationManagerDelegate>
@end
static unsigned long w_n;
@implementation SGLocWatch
- (void)locationManager:(CLLocationManager *)m didUpdateLocations:(NSArray<CLLocation *> *)locs
{
	CLLocation *l = locs.lastObject, *fed;
	@synchronized([CLLocation class]) {
		fed = loc_last_fed;
	}
	w_n++;
	if (w_n <= 3 || w_n % 60 == 0) {
		sg_log("locwatch: delivered %lu: accuracy %.1f m, age %.1f s, simulated %d, %s%.1f m from the last fix sweetgps gave", w_n,
		    l.horizontalAccuracy, -[l.timestamp timeIntervalSinceNow], l.sourceInformation ? l.sourceInformation.isSimulatedBySoftware : -1,
		    fed ? "" : "(none given yet) ", fed ? [l distanceFromLocation:fed] : 0.0);
	}
}
- (void)locationManager:(CLLocationManager *)m didFailWithError:(NSError *)e
{
	sg_log("locwatch: error %s", e.description.UTF8String);
	if (e.code == kCLErrorDenied && w_tries < 4) { /* make a new client after 10 s: the authorization may land late */
		dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 10 * NSEC_PER_SEC), dispatch_get_global_queue(0, 0), ^{
			loc_watch_make();
		});
	}
}
- (void)locationManagerDidChangeAuthorization:(CLLocationManager *)m
{
	sg_log("locwatch: authorization %d (0 not asked, 2 denied, 3 always, 4 while using)", m.authorizationStatus);
}
@end

static CLLocationManager *w_mgr;
static SGLocWatch *w_del;
static dispatch_queue_t w_q;

static int
loc_bundle_status(NSString *bp)
{
	SEL s = NSSelectorFromString(@"authorizationStatusForBundlePath:");
	if (![CLLocationManager respondsToSelector:s]) {
		return -1;
	}
	return ((int (*)(id, SEL, id))objc_msgSend)([CLLocationManager class], s, bp);
}

void
loc_watch_start(void)
{
	@autoreleasepool {
		NSString *bp = @SG_LOC_BUNDLE;
		[[NSFileManager defaultManager] createDirectoryAtPath:bp withIntermediateDirectories:YES attributes:nil error:nil];
		NSDictionary *info = @{ @"CFBundleIdentifier" : @"com.sweet.gps", @"CFBundleName" : @"SweetGPS",
			@"CFBundleDisplayName" : @"SweetGPS", @"CFBundlePackageType" : @"BNDL",
			@"NSLocationUsageDescription" : @"GPS bring-up test" };
		[info writeToFile:[bp stringByAppendingPathComponent:@"Info.plist"] atomically:YES];
		for (NSString *p in @[ @SG_LOC_BUNDLE_LINK, @SG_LOC_BUNDLE ]) {
			if (loc_bundle_status(p) != 3) {
				SEL s0 = NSSelectorFromString(@"setAuthorizationStatus:forBundlePath:");
				if ([CLLocationManager respondsToSelector:s0]) {
					((void (*)(id, SEL, BOOL, id))objc_msgSend)([CLLocationManager class], s0, YES, p);
				}
			}
		}
		usleep(300000);
		int st = loc_bundle_status(bp);
		sg_log("locwatch: bundle authorization: %s %d, %s %d", SG_LOC_BUNDLE_LINK, loc_bundle_status(@SG_LOC_BUNDLE_LINK), SG_LOC_BUNDLE, st);
		if (st != 3) {
			SEL s = NSSelectorFromString(@"setAuthorizationStatus:forBundlePath:");
			if ([CLLocationManager respondsToSelector:s]) {
				((void (*)(id, SEL, BOOL, id))objc_msgSend)([CLLocationManager class], s, YES, bp);
			}
			usleep(300000);
			int st2 = loc_bundle_status(bp);
			if (st2 != 3) {
				SEL s2 = NSSelectorFromString(@"setAuthorizationStatusByType:forBundlePath:");
				if ([CLLocationManager respondsToSelector:s2]) {
					((void (*)(id, SEL, int, id))objc_msgSend)([CLLocationManager class], s2, 3, bp);
				}
				usleep(300000);
			}
			sg_log("locwatch: bundle authorization %d -> %d -> %d (3 = always)", st, st2, loc_bundle_status(bp));
		} else {
			sg_log("locwatch: bundle authorization 3 (always)");
		}
		w_del = [SGLocWatch new];
		w_q = dispatch_queue_create("sweetgps.locwatch", DISPATCH_QUEUE_SERIAL);
		loc_watch_make();
	}
}

static void
loc_watch_make(void)
{
	@autoreleasepool {
		SEL init = NSSelectorFromString(@"initWithEffectiveBundlePath:delegate:onQueue:");
		CLLocationManager *m = [CLLocationManager alloc];
		if (![m respondsToSelector:init]) {
			sg_log("locwatch: no initWithEffectiveBundlePath:delegate:onQueue:");
			return;
		}
		if (w_mgr != nil) {
			[w_mgr stopUpdatingLocation];
		}
		w_tries++;
		w_mgr = ((id (*)(id, SEL, id, id, id))objc_msgSend)(m, init, @SG_LOC_BUNDLE, w_del, w_q);
		w_mgr.desiredAccuracy = kCLLocationAccuracyBest;
		[w_mgr startUpdatingLocation];
		sg_log("locwatch: listening as %s (client %d)", SG_LOC_BUNDLE, w_tries);
	}
}

void
loc_watch_stop(void)
{
	@autoreleasepool {
		if (w_mgr != nil) {
			[w_mgr stopUpdatingLocation];
			sg_log("locwatch: stopped after %lu deliveries", w_n);
		}
	}
}

/* "sweetgps locwatch N": the watcher alone for N s */
void
loc_watch(int secs)
{
	loc_cs_log("locwatch");
	loc_watch_start();
	sleep(secs);
	loc_watch_stop();
}

@interface CLSimulationManager : NSObject
@property (assign, nonatomic) uint8_t locationDeliveryBehavior;
@property (assign, nonatomic) uint8_t locationRepeatBehavior;
- (void)clearSimulatedLocations;
- (void)startLocationSimulation;
- (void)stopLocationSimulation;
- (void)appendSimulatedLocation:(id)loc;
- (void)flush;
@end

static CLSimulationManager *loc_sim;

/*
 * What iOS thinks of this phone's location hardware, and Location Services on/off.
 * On the WP210, Settings > Privacy & Security has no Location Services row at all (user, 2026-12-09), so the
 * switch cannot be turned on by hand. Settings hides rows whose MobileGestalt capability answers false, so the
 * capability answers are logged; then Location Services is turned on through CoreLocation's private
 * +[CLLocationManager setLocationServicesEnabled:] (what Settings and SpringBoard's toggles call; locationd checks
 * an entitlement, see ent.plist).
 */
static void
loc_mg_log(void)
{
	static const char *keys[] = { "location-services", "gps", "wifi", "magnetometer", "LocationServicesCapability",
		"GPSCapability", "ProductType", "HardwareModel", "DeviceSupportsNavigation" };
	void *h = dlopen("/usr/lib/libMobileGestalt.dylib", RTLD_LAZY);
	CFTypeRef (*mg)(CFStringRef, CFDictionaryRef) = h ? (CFTypeRef(*)(CFStringRef, CFDictionaryRef))dlsym(h, "MGCopyAnswer") : NULL;
	if (mg == NULL) {
		sg_log("loc: no MGCopyAnswer (%s)", dlerror());
		return;
	}
	for (size_t i = 0; i < sizeof keys / sizeof keys[0]; i++) {
		CFStringRef k = CFStringCreateWithCString(NULL, keys[i], kCFStringEncodingUTF8);
		CFTypeRef v = mg(k, NULL);
		char buf[128] = "(no answer)";
		if (v != NULL) {
			CFStringRef d = CFGetTypeID(v) == CFStringGetTypeID() ? (CFStringRef)CFRetain(v) : CFCopyDescription(v);
			CFStringGetCString(d, buf, sizeof buf, kCFStringEncodingUTF8);
			CFRelease(d);
			CFRelease(v);
		}
		sg_log("loc: MobileGestalt %s = %s", keys[i], buf);
		CFRelease(k);
	}
}

static int
loc_app_status(NSString *bundle)
{
	SEL s = NSSelectorFromString(@"authorizationStatusForBundleIdentifier:");
	if (![CLLocationManager respondsToSelector:s]) {
		return -1;
	}
	return ((int (*)(id, SEL, id))objc_msgSend)([CLLocationManager class], s, bundle);
}

/*
 * The master switch itself (locationd 20H392, read at 0x1001b33c8): CFPreferencesCopyValue("LocationServicesEnabledIn8.0",
 * "com.apple.locationd", user "mobile", kCFPreferencesAnyHost) == kCFBooleanTrue, i.e. the key in
 * /var/mobile/Library/Preferences/com.apple.locationd.plist (missing on this phone = off; Setup Assistant normally
 * sets it). locationd caches it, so after writing it the daemon is told (com.apple.locationd/Prefs) and, if that is
 * not enough, restarted (launchd starts it again on the next request).
 */
static int
loc_pid(const char *path)
{
	static int pids[4096];
	int n = proc_listallpids(pids, sizeof pids);
	for (int i = 0; i < n && i < 4096; i++) {
		char p[1024];
		if (pids[i] > 0 && proc_pidpath(pids[i], p, sizeof p) > 0 && strcmp(p, path) == 0) {
			return pids[i];
		}
	}
	return -1;
}

static BOOL
loc_pref_on(void)
{
	CFStringRef key = CFSTR("LocationServicesEnabledIn8.0"), dom = CFSTR("com.apple.locationd"), user = CFSTR("mobile");
	CFPreferencesSetValue(key, kCFBooleanTrue, dom, user, kCFPreferencesAnyHost);
	Boolean sync = CFPreferencesSynchronize(dom, user, kCFPreferencesAnyHost);
	CFTypeRef v = CFPreferencesCopyValue(key, dom, user, kCFPreferencesAnyHost);
	sg_log("loc: wrote %s = true for mobile: sync %s, reads back %s", "LocationServicesEnabledIn8.0", sync ? "ok" : "FAILED",
	    v == kCFBooleanTrue ? "true" : v == NULL ? "nothing" : "something else");
	if (v != NULL) {
		CFRelease(v);
	}
	notify_post("com.apple.locationd/Prefs");
	sleep(1);
	if ([CLLocationManager locationServicesEnabled]) {
		return YES;
	}
	int pid = loc_pid("/usr/libexec/locationd");
	sg_log("loc: still off after the notification: restarting locationd (pid %d)", pid);
	if (pid > 0) {
		kill(pid, SIGTERM);
		for (int i = 0; i < 30 && loc_pid("/usr/libexec/locationd") == pid; i++) {
			usleep(100000);
		}
	}
	sleep(2);
	BOOL on = [CLLocationManager locationServicesEnabled];
	sg_log("loc: locationd now pid %d, Location Services %s", loc_pid("/usr/libexec/locationd"), on ? "on" : "still off");
	return on;
}

/* "sweetgps locstatus": only looks, changes nothing */
void
loc_status(void)
{
	@autoreleasepool {
		loc_mg_log();
		CFTypeRef v = CFPreferencesCopyValue(CFSTR("LocationServicesEnabledIn8.0"), CFSTR("com.apple.locationd"), CFSTR("mobile"),
		    kCFPreferencesAnyHost);
		sg_log("loc: setting LocationServicesEnabledIn8.0 (mobile) = %s", v == kCFBooleanTrue ? "true" : v == NULL ? "not set" : "false/other");
		if (v != NULL) {
			CFRelease(v);
		}
		sg_log("loc: Location Services %s", [CLLocationManager locationServicesEnabled] ? "on" : "off");
		sg_log("loc: Maps permission %d (0 not asked, 2 denied, 3 always, 4 while using)", loc_app_status(@"com.apple.Maps"));
		loc_cs_log("locstatus");
	}
}

/* also "sweetgps loc": only this, no GPS */
void
loc_prepare(void)
{
	@autoreleasepool {
		loc_mg_log();
		BOOL on = [CLLocationManager locationServicesEnabled];
		sg_log("loc: Location Services %s", on ? "on" : "off");
		if (!on) {
			SEL s = NSSelectorFromString(@"setLocationServicesEnabled:");
			if ([CLLocationManager respondsToSelector:s]) {
				((void (*)(id, SEL, BOOL))objc_msgSend)([CLLocationManager class], s, YES);
				for (int i = 0; i < 10 && !on; i++) {
					usleep(300000);
					on = [CLLocationManager locationServicesEnabled];
				}
				sg_log("loc: setLocationServicesEnabled:YES -> Location Services %s", on ? "on" : "still off");
			} else {
				sg_log("loc: CLLocationManager has no setLocationServicesEnabled:");
			}
			if (!on) {
				on = loc_pref_on();
			}
		}
		/* CLAuthorizationStatus: 0 not asked yet, 1 restricted, 2 denied, 3 always, 4 while using */
		sg_log("loc: Maps permission %d (0 not asked, 2 denied, 3 always, 4 while using)", loc_app_status(@"com.apple.Maps"));
	}
}
static unsigned long loc_n;
static int loc_paused;          /* the simulation was stopped because the fixes stopped coming */
static time_t loc_fed_at;

int
loc_feed(double lat, double lon, double alt, double hacc, double vacc, double speed, double sacc, double course,
    double cacc, double when)
{
	@autoreleasepool {
		if (loc_sim == nil) {
			Class c = NSClassFromString(@"CLSimulationManager");
			if (c == Nil) {
				sg_log("loc: CoreLocation has no CLSimulationManager");
				return -1;
			}
			loc_sim = [[c alloc] init];
			/* locsim (udevs) documents these: delivery 0 = pass through, 1 = consider other factors; repeat
			 * 0 = unavailable after the entry, 1 = keep the last location. Run 2026-12-10 00:25 with the defaults: 120+
			 * fixes given, Safari's geolocation page got nothing. */
			loc_sim.locationDeliveryBehavior = (uint8_t)loc_opt_delivery;
			loc_sim.locationRepeatBehavior = (uint8_t)loc_opt_repeat;
			sg_log("loc: CLSimulationManager %p, delivery %d, repeat %d, timestamps %s, mode %d", (__bridge void *)loc_sim,
			    loc_sim.locationDeliveryBehavior, loc_sim.locationRepeatBehavior, loc_opt_now ? "now" : "GPS time", loc_opt_mode);
			loc_cs_log("first fix");
		}
		CLLocationCoordinate2D co = CLLocationCoordinate2DMake(lat, lon);
		CLLocation *l = [[CLLocation alloc] initWithCoordinate:co
		                                              altitude:alt
		                                    horizontalAccuracy:hacc
		                                      verticalAccuracy:vacc
		                                                course:course
		                                        courseAccuracy:cacc
		                                                 speed:speed
		                                         speedAccuracy:sacc
		                                             timestamp:loc_opt_now ? [NSDate date] : [NSDate dateWithTimeIntervalSince1970:when]];
		@synchronized([CLLocation class]) {
			loc_last_fed = l;
		}
		if (loc_opt_mode == 1 && loc_n > 0 && !loc_paused) {
			/* mode 1: simulation keeps running; later fixes are only queued (locationd: "Preparing next location") */
			[loc_sim appendSimulatedLocation:l];
			[loc_sim flush];
		} else {
			/* mode 0 (as locsim does it): restart the simulation with only this fix */
			[loc_sim stopLocationSimulation];
			[loc_sim clearSimulatedLocations];
			[loc_sim appendSimulatedLocation:l];
			[loc_sim flush];
			[loc_sim startLocationSimulation];
		}
		if (loc_paused) {
			sg_log("loc: fixes again after a pause: simulation restarted");
			loc_paused = 0;
		}
		loc_fed_at = time(NULL);
		if (loc_n++ < 3 || loc_n % 60 == 0) {
			sg_log("loc: fix %lu to locationd: accuracy %.1f m, altitude %.1f m (+-%.1f), speed %.1f m/s, course %.0f", loc_n,
			    hacc, alt, vacc, speed, course);
		}
	}
	return 0;
}

/*
 * No new fix for `secs` seconds (indoors, lost the sky): stop the simulation, so locationd stops repeating the
 * last GPS position (repeat behaviour 1) and falls back to Wi-Fi. The next fix starts it again (loc_feed).
 */
void
loc_pause_if_stale(int secs)
{
	if (loc_sim == nil || loc_paused || loc_n == 0 || time(NULL) - loc_fed_at < secs) {
		return;
	}
	@autoreleasepool {
		[loc_sim stopLocationSimulation];
		[loc_sim clearSimulatedLocations];
		[loc_sim flush];
	}
	loc_paused = 1;
	sg_log("loc: no fix for %d s: simulation stopped (iOS falls back to Wi-Fi) after %lu fixes", secs, loc_n);
}

/* sweetgps serve, after a GPS run ended (also a killed one, which could not stop its simulation itself) */
void
loc_sim_clear(void)
{
	@autoreleasepool {
		Class c = NSClassFromString(@"CLSimulationManager");
		if (c == Nil) {
			return;
		}
		CLSimulationManager *m = [[c alloc] init];
		[m stopLocationSimulation];
		[m clearSimulatedLocations];
		[m flush];
	}
}

void
loc_stop(void)
{
	@autoreleasepool {
		if (loc_sim != nil) {
			[loc_sim stopLocationSimulation];
			[loc_sim clearSimulatedLocations];
			[loc_sim flush];
			sg_log("loc: simulation stopped after %lu fixes", loc_n);
		}
		sg_log("loc: at the end: Location Services %s, Maps permission %d", [CLLocationManager locationServicesEnabled] ? "on" : "off",
		    loc_app_status(@"com.apple.Maps"));
	}
}
