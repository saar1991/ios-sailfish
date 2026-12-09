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
	}
}
