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
		SEL ls = NSSelectorFromString(@"localStoreAndReturnError:");
		if (![OSLogStore respondsToSelector:ls]) {
			printf("oslog: OSLogStore has no localStoreAndReturnError:\n");
			return 1;
		}
		OSLogStore *store = ((id (*)(id, SEL, NSError **))objc_msgSend)([OSLogStore class], ls, &err);
		if (store == nil) {
			printf("oslog: no local log store: %s\n", err.description.UTF8String);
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
