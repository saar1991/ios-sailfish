/*
 * oslog.m: "sweetgps oslog MINUTES [PROCESS|all] [TEXT]" prints iOS's own log (logd's store in /var/db/diagnostics)
 * for the last MINUTES, one process (default locationd) or all, optionally only messages containing TEXT.
 * Uses OSLogStore's local store (+localStoreAndReturnError:, macOS-only in the SDK headers but present in iOS's
 * OSLog framework; entitlement com.apple.logging.local-store). Private arguments stay "<private>"; locationd also
 * logs some coordinates as public numbers ("Reached location", "snl"), so every number with 5 or more decimals
 * (a latitude/longitude printed with %f) is replaced by "#". Written 2026-12-10 to see what locationd does with
 * the simulated GPS fixes.
 */
#import <Foundation/Foundation.h>
#import <OSLog/OSLog.h>
#include <objc/message.h>
#include <stdio.h>
#include <stdlib.h>

#include "sweetgps.h"

int
oslog_cmd(int argc, char **argv)
{
	@autoreleasepool {
		double mins = argc > 0 ? atof(argv[0]) : 10;
		NSString *proc = argc > 1 ? @(argv[1]) : @"locationd";
		NSString *text = argc > 2 ? @(argv[2]) : nil;
		NSError *err = nil;
		/* iOS's OSLog has no +localStoreAndReturnError: (run 2026-12-10 08:24); try the system scope next */
		OSLogStore *store = nil;
		SEL ls = NSSelectorFromString(@"localStoreAndReturnError:");
		if ([OSLogStore respondsToSelector:ls]) {
			store = ((id (*)(id, SEL, NSError **))objc_msgSend)([OSLogStore class], ls, &err);
			printf("oslog: localStoreAndReturnError: %s %s\n", store ? "ok" : "failed", err ? err.description.UTF8String : "");
		}
		SEL ss = NSSelectorFromString(@"storeWithScope:error:");
		if (store == nil && [OSLogStore respondsToSelector:ss]) {
			err = nil;
			store = ((id (*)(id, SEL, long, NSError **))objc_msgSend)([OSLogStore class], ss, 0 /* OSLogStoreSystem */, &err);
			printf("oslog: storeWithScope:system %s %s\n", store ? "ok" : "failed", err ? err.description.UTF8String : "");
		}
		if (store == nil) {
			printf("oslog: no system log store; run 'sweetgps objc' and send me the list\n");
			return 1;
		}
		NSDate *since = [NSDate dateWithTimeIntervalSinceNow:-mins * 60];
		OSLogPosition *pos = [store positionWithDate:since];
		NSPredicate *pred = nil;
		if (![proc isEqualToString:@"all"] && text != nil) {
			pred = [NSPredicate predicateWithFormat:@"process == %@ AND composedMessage CONTAINS[c] %@", proc, text];
		} else if (![proc isEqualToString:@"all"]) {
			pred = [NSPredicate predicateWithFormat:@"process == %@", proc];
		} else if (text != nil) {
			pred = [NSPredicate predicateWithFormat:@"composedMessage CONTAINS[c] %@", text];
		}
		OSLogEnumerator *en = [store entriesEnumeratorWithOptions:0 position:pos predicate:pred error:&err];
		if (en == nil) {
			printf("oslog: cannot read the log: %s\n", err.description.UTF8String);
			return 1;
		}
		NSRegularExpression *coord = [NSRegularExpression regularExpressionWithPattern:@"-?[0-9]{1,3}\\.[0-9]{5,}" options:0 error:nil];
		NSDateFormatter *df = [NSDateFormatter new];
		df.dateFormat = @"HH:mm:ss.SSS";
		df.timeZone = [NSTimeZone timeZoneWithName:@"Asia/Jerusalem"];
		unsigned long n = 0;
		for (OSLogEntry *e in en) {
			if (![e isKindOfClass:[OSLogEntryLog class]]) {
				continue;
			}
			OSLogEntryLog *l = (OSLogEntryLog *)e;
			const char *lv = l.level == OSLogEntryLogLevelFault ? "F" : l.level == OSLogEntryLogLevelError ? "E" :
			    l.level == OSLogEntryLogLevelNotice ? "N" : l.level == OSLogEntryLogLevelInfo ? "I" :
			    l.level == OSLogEntryLogLevelDebug ? "D" : "?";
			NSString *msg = l.composedMessage ?: @"";
			msg = [coord stringByReplacingMatchesInString:msg options:0 range:NSMakeRange(0, msg.length) withTemplate:@"#"];
			printf("%s %s %s[%d] %s:%s %s\n", [df stringFromDate:l.date].UTF8String, lv, l.process.UTF8String, l.processIdentifier,
			    l.subsystem.UTF8String ?: "", l.category.UTF8String ?: "", msg.UTF8String);
			n++;
		}
		printf("oslog: %lu entries since %s (%s)\n", n, [df stringFromDate:since].UTF8String, proc.UTF8String);
	}
	return 0;
}

/*
 * "sweetgps objc [CLASS...]": lists the methods (with type encodings) of Objective-C classes on the phone, after
 * loading the private logging framework. Default: the OSLog / LoggingSupport classes needed to read the system log.
 */
#include <dlfcn.h>
#include <objc/runtime.h>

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
