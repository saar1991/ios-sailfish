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
#include <notify.h>
#include <objc/message.h>
#include <signal.h>
#include <string.h>
#include <unistd.h>

int proc_listallpids(void *buffer, int buffersize);
int proc_pidpath(int pid, void *buffer, uint32_t buffersize);

#include "sweetgps.h"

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
			sg_log("loc: CLSimulationManager %p", (__bridge void *)loc_sim);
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
		                                             timestamp:[NSDate dateWithTimeIntervalSince1970:when]];
		[loc_sim stopLocationSimulation];
		[loc_sim clearSimulatedLocations];
		[loc_sim appendSimulatedLocation:l];
		[loc_sim flush];
		[loc_sim startLocationSimulation];
		if (loc_n++ < 3 || loc_n % 60 == 0) {
			sg_log("loc: fix %lu to locationd: accuracy %.1f m, altitude %.1f m (+-%.1f), speed %.1f m/s, course %.0f", loc_n,
			    hacc, alt, vacc, speed, course);
		}
	}
	return 0;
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
