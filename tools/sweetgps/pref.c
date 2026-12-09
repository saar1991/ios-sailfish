/*
 * pref.c: "sweetgps pref DOMAIN USER KEY [VALUE]" reads or changes one iOS preference through cfprefsd (the safe way:
 * editing the plist files directly can be overwritten by cfprefsd's cached copy). USER is mobile or root, host is
 * any host. VALUE: true / false, an integer, "-" to delete the key, anything else is stored as a string.
 * Used to turn iOS's setup screens back on (com.apple.purplebuddy SetupDone) and to look at settings.
 */
#include <CoreFoundation/CoreFoundation.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sweetgps.h"

static void
pref_show(const char *what, CFTypeRef v)
{
	char buf[512] = "(not set)";
	if (v != NULL) {
		CFStringRef d = CFGetTypeID(v) == CFStringGetTypeID() ? (CFStringRef)CFRetain(v) : CFCopyDescription(v);
		CFStringGetCString(d, buf, sizeof buf, kCFStringEncodingUTF8);
		CFRelease(d);
	}
	printf("%s: %s\n", what, buf);
}

int
pref_cmd(int argc, char **argv)
{
	if (argc < 3) {
		printf("usage: sweetgps pref DOMAIN USER KEY [true|false|NUMBER|-|STRING]\n");
		return 2;
	}
	CFStringRef dom = CFStringCreateWithCString(NULL, argv[0], kCFStringEncodingUTF8);
	CFStringRef user = CFStringCreateWithCString(NULL, argv[1], kCFStringEncodingUTF8);
	CFStringRef key = CFStringCreateWithCString(NULL, argv[2], kCFStringEncodingUTF8);
	CFTypeRef v = CFPreferencesCopyValue(key, dom, user, kCFPreferencesAnyHost);
	printf("%s (%s) %s\n", argv[0], argv[1], argv[2]);
	pref_show("  before", v);
	if (v != NULL) {
		CFRelease(v);
	}
	if (argc < 4) {
		return 0;
	}
	const char *s = argv[3];
	CFTypeRef nv = NULL;
	char *end = NULL;
	long long n = strtoll(s, &end, 0);
	if (!strcmp(s, "true")) {
		nv = CFRetain(kCFBooleanTrue);
	} else if (!strcmp(s, "false")) {
		nv = CFRetain(kCFBooleanFalse);
	} else if (!strcmp(s, "-")) {
		nv = NULL;
	} else if (*s != '\0' && end != NULL && *end == '\0') {
		nv = CFNumberCreate(NULL, kCFNumberLongLongType, &n);
	} else {
		nv = CFStringCreateWithCString(NULL, s, kCFStringEncodingUTF8);
	}
	CFPreferencesSetValue(key, nv, dom, user, kCFPreferencesAnyHost);
	Boolean ok = CFPreferencesSynchronize(dom, user, kCFPreferencesAnyHost);
	if (nv != NULL) {
		CFRelease(nv);
	}
	v = CFPreferencesCopyValue(key, dom, user, kCFPreferencesAnyHost);
	pref_show("  after", v);
	if (v != NULL) {
		CFRelease(v);
	}
	printf("  saved: %s\n", ok ? "yes" : "NO");
	return ok ? 0 : 1;
}
