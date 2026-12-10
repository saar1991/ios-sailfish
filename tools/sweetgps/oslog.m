/*
 * oslog.m: "sweetgps oslog MINUTES [PROCESS|all] [TEXT]" prints iOS's own log (logd's store in /var/db/diagnostics)
 * for the last MINUTES, one process (default locationd) or all, optionally only messages containing TEXT.
 * Reads logd's local store through the private LoggingSupport framework (see oslog_cmd; entitlements
 * com.apple.private.logging.*). Private arguments stay "<private>"; locationd also
 * logs some coordinates as public numbers ("Reached location", "snl"), so every number with 5 or more decimals
 * (a latitude/longitude printed with %f) is replaced by "#". Written 2026-12-10 to see what locationd does with
 * the simulated GPS fixes.
 */
#import <Foundation/Foundation.h>
#include <dlfcn.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <stdio.h>
#include <stdlib.h>

#include "sweetgps.h"

static const char *
oslog_level(unsigned long t)
{
	switch (t) {
	case 0x00: return "N"; /* default */
	case 0x01: return "I";
	case 0x02: return "D";
	case 0x10: return "E";
	case 0x11: return "F";
	default: return "?";
	}
}

/*
 * iOS's OSLogStore offers no system store (no +localStoreAndReturnError:, +storeWithScope:system fails; runs
 * 2026-12-10 08:24/08:28), so read it the way the log tool does, through the private LoggingSupport framework
 * (method list from this phone, "sweetgps objc"): +[OSLogEventStore localStore] -prepareWithCompletionHandler: ->
 * OSLogEventSource -> -[OSLogEventStream initWithSource:], event/invalidation handlers, -activateStreamFromDate:toDate:.
 * Events are OSLogEventProxy (process, processIdentifier, subsystem, category, logType, date, composedMessage).
 */
int
oslog_cmd(int argc, char **argv)
{
	@autoreleasepool {
		double mins = argc > 0 ? atof(argv[0]) : 10;
		NSString *proc = argc > 1 ? @(argv[1]) : @"locationd";
		NSString *text = argc > 2 ? @(argv[2]) : nil;
		BOOL all = [proc isEqualToString:@"all"];
		dlopen("/System/Library/PrivateFrameworks/LoggingSupport.framework/LoggingSupport", RTLD_LAZY);
		Class S = NSClassFromString(@"OSLogEventStore"), St = NSClassFromString(@"OSLogEventStream");
		if (S == Nil || St == Nil) {
			printf("oslog: LoggingSupport classes missing\n");
			return 1;
		}
		id store = ((id (*)(id, SEL))objc_msgSend)(S, NSSelectorFromString(@"localStore"));
		if (store == nil) {
			printf("oslog: +[OSLogEventStore localStore] returned nil\n");
			return 1;
		}
		NSRegularExpression *coord = [NSRegularExpression regularExpressionWithPattern:@"-?[0-9]{1,3}\\.[0-9]{5,}" options:0 error:nil];
		NSDateFormatter *df = [NSDateFormatter new];
		df.dateFormat = @"HH:mm:ss.SSS";
		df.timeZone = [NSTimeZone timeZoneWithName:@"Asia/Jerusalem"];
		NSDate *since = [NSDate dateWithTimeIntervalSinceNow:-mins * 60], *until = [NSDate date];
		dispatch_semaphore_t done = dispatch_semaphore_create(0);
		dispatch_queue_t q = dispatch_queue_create("sweetgps.oslog", DISPATCH_QUEUE_SERIAL);
		__block unsigned long n = 0, seen = 0;
		__block id stream = nil;
		void (^prepared)(id, NSError *) = ^(id source, NSError *error) {
			if (source == nil) {
				printf("oslog: prepare failed: %s\n", error.description.UTF8String);
				dispatch_semaphore_signal(done);
				return;
			}
			stream = ((id (*)(id, SEL, id))objc_msgSend)([St alloc], NSSelectorFromString(@"initWithSource:"), source);
			((void (*)(id, SEL, id))objc_msgSend)(stream, NSSelectorFromString(@"setQueue:"), q);
			void (^ev)(id) = ^(id e) {
				seen++;
				NSString *p = ((id (*)(id, SEL))objc_msgSend)(e, NSSelectorFromString(@"process"));
				if (!all && ![p isEqualToString:proc]) {
					return;
				}
				NSString *msg = ((id (*)(id, SEL))objc_msgSend)(e, NSSelectorFromString(@"composedMessage")) ?: @"";
				if (text != nil && [msg rangeOfString:text options:NSCaseInsensitiveSearch].location == NSNotFound) {
					return;
				}
				msg = [coord stringByReplacingMatchesInString:msg options:0 range:NSMakeRange(0, msg.length) withTemplate:@"#"];
				NSDate *d = ((id (*)(id, SEL))objc_msgSend)(e, NSSelectorFromString(@"date"));
				unsigned long lt = ((unsigned long (*)(id, SEL))objc_msgSend)(e, NSSelectorFromString(@"logType"));
				int pid = ((int (*)(id, SEL))objc_msgSend)(e, NSSelectorFromString(@"processIdentifier"));
				NSString *sub = ((id (*)(id, SEL))objc_msgSend)(e, NSSelectorFromString(@"subsystem")), *cat = ((id (*)(id, SEL))objc_msgSend)(e, NSSelectorFromString(@"category"));
				printf("%s %s %s[%d] %s:%s %s\n", d ? [df stringFromDate:d].UTF8String : "?", oslog_level(lt), p.UTF8String ?: "?", pid,
				    sub.UTF8String ?: "", cat.UTF8String ?: "", msg.UTF8String);
				n++;
			};
			((void (*)(id, SEL, id))objc_msgSend)(stream, NSSelectorFromString(@"setEventHandler:"), ev);
			void (^inv)(unsigned long, id) = ^(unsigned long reason, id pos) {
				printf("oslog: stream ended (reason %lu)\n", reason);
				dispatch_semaphore_signal(done);
			};
			((void (*)(id, SEL, id))objc_msgSend)(stream, NSSelectorFromString(@"setInvalidationHandler:"), inv);
			((void (*)(id, SEL, id, id))objc_msgSend)(stream, NSSelectorFromString(@"activateStreamFromDate:toDate:"), since, until);
		};
		((void (*)(id, SEL, id))objc_msgSend)(store, NSSelectorFromString(@"prepareWithCompletionHandler:"), prepared);
		if (dispatch_semaphore_wait(done, dispatch_time(DISPATCH_TIME_NOW, 300 * NSEC_PER_SEC)) != 0) {
			printf("oslog: timed out after 300 s\n");
		}
		dispatch_sync(q, ^{
		});
		printf("oslog: %lu of %lu entries since %s (%s%s%s)\n", n, seen, [df stringFromDate:since].UTF8String, proc.UTF8String,
		    text ? ", containing " : "", text ? text.UTF8String : "");
		(void)stream;
	}
	return 0;
}

/*
 * "sweetgps objc [CLASS...]": lists the methods (with type encodings) of Objective-C classes on the phone, after
 * loading the private logging framework. Default: the OSLog / LoggingSupport classes needed to read the system log.
 */

static void
objc_dump_methods(Class c, char kind)
{
	unsigned int n = 0;
	Method *m = class_copyMethodList(c, &n);
	for (unsigned int i = 0; i < n; i++) {
		printf("  %c%s  %s\n", kind, sel_getName(method_getName(m[i])), method_getTypeEncoding(m[i]) ?: "");
	}
	free(m);
}

int
objc_cmd(int argc, char **argv)
{
	static const char *def[] = { "OSLogStore", "OSLogEventStore", "OSLogEventLocalStore", "OSLogEventSource", "OSLogEventStream",
		"OSLogEventLiveStore", "OSLogEventLiveSource", "OSLogEventLiveStream", "OSLogEventProxy", "OSLogEventStreamBase",
		"OSLogDevice", "OSLogPersistence", "_OSLogEnumeratorCatalog", NULL };
	dlopen("/System/Library/PrivateFrameworks/LoggingSupport.framework/LoggingSupport", RTLD_LAZY);
	dlopen("/System/Library/Frameworks/OSLog.framework/OSLog", RTLD_LAZY);
	int ndef = 0;
	while (def[ndef]) ndef++;
	const char **names = argc > 0 ? (const char **)argv : def;
	int count = argc > 0 ? argc : ndef;
	for (int i = 0; i < count; i++) {
		Class c = objc_getClass(names[i]);
		if (c == Nil) {
			printf("%s: no such class\n", names[i]);
			continue;
		}
		Class sup = class_getSuperclass(c);
		printf("%s : %s\n", names[i], sup ? class_getName(sup) : "-");
		objc_dump_methods(object_getClass(c), '+');
		objc_dump_methods(c, '-');
	}
	return 0;
}
