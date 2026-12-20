#include "../location_request.h"

#include <cassert>

// Exercise the native lifecycle without asking the operating system for a location.
@interface TestLocationManager : NSObject <CLLocationManagerDelegate>
@property(nonatomic) CLLocationAccuracy desiredAccuracy;
@property(nonatomic, weak) id<CLLocationManagerDelegate> delegate;
@property(nonatomic) BOOL running;
@end

@implementation TestLocationManager
- (void)requestLocation {
	self.running = YES;
}

- (void)stopUpdatingLocation {
	self.running = NO;
}
@end

int main() {
	@autoreleasepool {
		LocationRequest request;
		TestLocationManager *first = [TestLocationManager new];
		TestLocationManager *second = [TestLocationManager new];
		assert(!request.accepts(nil));
		request.begin((CLLocationManager *)first, second, 100);
		assert(first.running && first.delegate == second && first.desiredAccuracy == 100);
		request.end();
		assert(!first.running && !first.delegate && !request.accepts((CLLocationManager *)first));
		request.begin((CLLocationManager *)second, first, 5);
		assert(!request.accepts((CLLocationManager *)first)); // Late callback or timer.
		assert(request.accepts((CLLocationManager *)second));
		request.end();
		assert(!request.accepts((CLLocationManager *)second) && !second.running);
	}
}
