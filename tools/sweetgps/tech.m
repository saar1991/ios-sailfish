/*
 * tech.m: "sweetgps techwatch SECONDS" prints which location technologies locationd has in use, at the start and
 * every time locationd posts com.apple.locationd.techstatus, for SECONDS (default 120).
 *
 * Why: the GPS should run only while an app wants a precise location. locationd's log (prod1, 2026-12-10) shows
 * that when Maps or Safari ask for location it starts its providers ("@ClxProvider, start, gps, desiredAccuracy,
 * 1.0", "#techstatus,enquired,sz,6,gpsClientActive,1") and stops them again ("@ClxProvider, stop", "sz,1,
 * gpsClientActive,0") when the app goes away. Each change is announced with the Darwin notification
 * com.apple.locationd.techstatus (CLLocationController::sendTechStatusNotification), and CoreLocation's
 * CLCopyTechnologiesInUse() (no arguments, returns a retained object; CoreLocation 0x191d8b548) asks locationd for
 * the current set. This mode only looks, to learn what that object holds with and without an app asking.
 */
#import <Foundation/Foundation.h>
#include <dlfcn.h>
#include <notify.h>
#include <objc/runtime.h>
#include <stdio.h>
#include <stdlib.h>

#include "sweetgps.h"

typedef CFTypeRef (*fn_copy_tech)(void);

static NSString *
tech_now(void)
{
	static NSDateFormatter *df;
	if (!df) {
		df = [NSDateFormatter new];
		df.dateFormat = @"HH:mm:ss.SSS";
		df.timeZone = [NSTimeZone timeZoneWithName:@"Asia/Jerusalem"];
	}
	return [df stringFromDate:[NSDate date]];
}

/* One line: class, then the description with the line breaks and indentation folded away. */
static void
tech_log(fn_copy_tech copy, const char *why, int n)
{
	NSDate *t0 = [NSDate date];
	CFTypeRef r = copy();
	double ms = -[t0 timeIntervalSinceNow] * 1000;
	id obj = CFBridgingRelease(r);
	NSString *d = obj ? [obj description] : @"(nil)";
	d = [[d componentsSeparatedByCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet]
	    componentsJoinedByString:@" "];
	while ([d containsString:@"  "]) {
		d = [d stringByReplacingOccurrencesOfString:@"  " withString:@" "];
	}
	printf("%s techwatch: %s %d (%.0f ms): %s %s\n", tech_now().UTF8String, why, n, ms,
	    obj ? object_getClassName(obj) : "-", d.UTF8String);
	fflush(stdout);
}

int
techwatch_cmd(int argc, char **argv)
{
	int secs = argc > 0 ? atoi(argv[0]) : 120;
	if (secs <= 0) {
		secs = 120;
	}
	fn_copy_tech copy = (fn_copy_tech)dlsym(RTLD_DEFAULT, "CLCopyTechnologiesInUse");
	printf("%s techwatch: %d s, CLCopyTechnologiesInUse %p\n", tech_now().UTF8String, secs, (void *)copy);
	if (!copy) {
		return 1;
	}
	tech_log(copy, "start", 0);
	__block int n = 0;
	int token = 0;
	dispatch_queue_t q = dispatch_queue_create("techwatch", DISPATCH_QUEUE_SERIAL);
	uint32_t r = notify_register_dispatch("com.apple.locationd.techstatus", &token, q, ^(int t) {
		n++;
		tech_log(copy, "notification", n);
	});
	printf("%s techwatch: notify_register_dispatch com.apple.locationd.techstatus -> %u\n", tech_now().UTF8String, r);
	fflush(stdout);
	[NSThread sleepForTimeInterval:secs];
	dispatch_sync(q, ^{
		tech_log(copy, "end", n);
	});
	notify_cancel(token);
	printf("%s techwatch: %d notifications\n", tech_now().UTF8String, n);
	return 0;
}
