#import <CoreLocation/CoreLocation.h>

#include "core_location.h"
#include "location_request.h"
#include "sensor_call.h"

#include "core/config/project_settings.h"
#include "modules/purr/apple_bridge.h"

@interface PurrLocationListener : NSObject <CLLocationManagerDelegate> {
@public
	Callable notify;
	Ref<AppleSensorCall> pending;
	bool streaming;
	LocationRequest oneShot;
}
@end

static CLLocationManager *manager;
static PurrLocationListener *listener;

@implementation PurrLocationListener
- (void)finishRequest:(const Dictionary &)result {
	oneShot.end();
	pending->finish(result);
	pending.unref();
}

- (void)locationManagerDidChangeAuthorization:(CLLocationManager *)sender {
	if (sender != manager) {
		return;
	}
	notify.call_deferred("authorization_changed");
	if (pending.is_valid() && (sender.authorizationStatus == kCLAuthorizationStatusDenied || sender.authorizationStatus == kCLAuthorizationStatusRestricted)) {
		[self finishRequest:sensor_failure("denied", "Location access is no longer available.")];
	}
}

- (void)locationManager:(CLLocationManager *)sender didUpdateLocations:(NSArray<CLLocation *> *)locations {
	if (!oneShot.accepts(sender) && (sender != manager || !streaming)) {
		return;
	}
	CLLocation *last = locations.lastObject;
	if (!last || last.horizontalAccuracy < 0) {
		return;
	}
	Dictionary sample;
	sample["ok"] = true;
	sample["latitude"] = last.coordinate.latitude;
	sample["longitude"] = last.coordinate.longitude;
	sample["accuracy"] = last.horizontalAccuracy;
	sample["timestamp"] = last.timestamp.timeIntervalSince1970;
	if (last.verticalAccuracy >= 0) {
		sample["altitude"] = last.altitude;
		sample["vertical_accuracy"] = last.verticalAccuracy;
	}
	if (last.speed >= 0) {
		sample["speed"] = last.speed;
	}
	if (oneShot.accepts(sender)) {
		[self finishRequest:sample];
	}
	notify.call_deferred("location_updated", sample);
}

- (void)locationManager:(CLLocationManager *)sender didFailWithError:(NSError *)error {
	if (sender != manager && !oneShot.accepts(sender)) {
		return;
	}
	const String code = error.code == kCLErrorDenied ? "denied" : error.code == kCLErrorNetwork ? "offline" : "unavailable";
	const Dictionary result = AppleBridge::result(error, code);
	if (oneShot.accepts(sender)) {
		[self finishRequest:result];
	}
	notify.call_deferred("failed", result);
}

#if !TARGET_OS_TV && !TARGET_OS_VISION
- (void)locationManager:(CLLocationManager *)sender didUpdateHeading:(CLHeading *)heading {
	if (heading.headingAccuracy >= 0) {
		notify.call_deferred("heading_updated", heading.magneticHeading, heading.trueHeading, heading.headingAccuracy);
	}
}

- (void)locationManager:(CLLocationManager *)sender didEnterRegion:(CLRegion *)region {
	notify.call_deferred("region_changed", String::utf8(region.identifier.UTF8String), true);
}

- (void)locationManager:(CLLocationManager *)sender didExitRegion:(CLRegion *)region {
	notify.call_deferred("region_changed", String::utf8(region.identifier.UTF8String), false);
}

- (void)locationManager:(CLLocationManager *)sender monitoringDidFailForRegion:(CLRegion *)region withError:(NSError *)error {
	Dictionary result = AppleBridge::result(error, "monitoring_failed");
	result["region"] = region ? String::utf8(region.identifier.UTF8String) : String();
	notify.call_deferred("failed", result);
}
#endif
@end

namespace {

bool usage(NSString *p_key) {
	id value = [NSBundle.mainBundle objectForInfoDictionaryKey:p_key];
	return [value isKindOfClass:[NSString class]] && [value length] > 0;
}

bool authorised(CoreLocation::Authorization p_state) {
	return p_state == CoreLocation::AUTHORIZATION_ALWAYS || p_state == CoreLocation::AUTHORIZATION_WHEN_IN_USE;
}

} // namespace

CoreLocation::CoreLocation() {
	GLOBAL_DEF_BASIC(PropertyInfo(Variant::BOOL, "location/enabled"), false);
	GLOBAL_DEF(PropertyInfo(Variant::BOOL, "location/background_enabled"), false);
	GLOBAL_DEF(PropertyInfo(Variant::STRING, "location/usage_description"), "");
	GLOBAL_DEF(PropertyInfo(Variant::STRING, "location/background_description"), "");
}

CoreLocation::~CoreLocation() {
	if (manager) {
		stop_updates();
		manager.delegate = nil;
		manager = nil;
		listener = nil;
	}
}

bool CoreLocation::is_available() const {
	if (!NSThread.isMainThread || !bool(GLOBAL_GET("location/enabled"))) {
		return false;
	}
#if TARGET_OS_OSX
	return usage(@"NSLocationUsageDescription");
#else
	return usage(@"NSLocationWhenInUseUsageDescription");
#endif
}

CoreLocation::Authorization CoreLocation::get_authorization() const {
	if (!is_available()) {
		return AUTHORIZATION_UNAVAILABLE;
	}
	if (!manager) {
		listener = [PurrLocationListener new];
		listener->notify = Callable(this, SNAME("emit_signal"));
		manager = [CLLocationManager new];
		manager.delegate = listener;
	}
	switch (manager.authorizationStatus) {
		case kCLAuthorizationStatusDenied: return AUTHORIZATION_DENIED;
		case kCLAuthorizationStatusRestricted: return AUTHORIZATION_RESTRICTED;
		case kCLAuthorizationStatusNotDetermined: return AUTHORIZATION_UNDETERMINED;
#if !TARGET_OS_VISION
		case kCLAuthorizationStatusAuthorizedAlways: return AUTHORIZATION_ALWAYS;
#endif
#if !TARGET_OS_OSX
		case kCLAuthorizationStatusAuthorizedWhenInUse: return AUTHORIZATION_WHEN_IN_USE;
#endif
		default: return AUTHORIZATION_UNAVAILABLE;
	}
}

bool CoreLocation::is_accuracy_reduced() const {
	return get_authorization() != AUTHORIZATION_UNAVAILABLE && manager.accuracyAuthorization == CLAccuracyAuthorizationReducedAccuracy;
}

Error CoreLocation::request_authorization(bool p_always) {
	const Authorization state = get_authorization();
	if (state == AUTHORIZATION_UNAVAILABLE) {
		return ERR_UNCONFIGURED;
	}
	if (state == AUTHORIZATION_DENIED || state == AUTHORIZATION_RESTRICTED) {
		return ERR_UNAUTHORIZED;
	}
	if (p_always) {
#if TARGET_OS_TV || TARGET_OS_VISION
		return ERR_UNAVAILABLE;
#else
		if (!bool(GLOBAL_GET("location/background_enabled"))) {
			return ERR_UNCONFIGURED;
		}
#if !TARGET_OS_OSX
		if (!usage(@"NSLocationAlwaysAndWhenInUseUsageDescription")) {
			return ERR_UNCONFIGURED;
		}
#endif
		[manager requestAlwaysAuthorization];
		return OK;
#endif
	}
	[manager requestWhenInUseAuthorization];
	return OK;
}

Signal CoreLocation::request_location(double p_accuracy) {
	Ref<AppleSensorCall> call;
	call.instantiate();
	const Authorization state = get_authorization();
	if (state == AUTHORIZATION_UNAVAILABLE) {
		call->finish(sensor_failure("unconfigured", "Enable location and supply a usage description."));
	} else if (!authorised(state)) {
		call->finish(sensor_failure("denied", "Request location access before requesting a reading."));
	} else if (!Math::is_finite(p_accuracy) || p_accuracy <= 0) {
		call->finish(sensor_failure("invalid_accuracy", "Supply an accuracy in metres greater than zero."));
	} else if (listener->pending.is_valid() || listener->streaming) {
		call->finish(sensor_failure("busy", "A location request or stream is already active."));
	} else {
		listener->pending = call;
		CLLocationManager *reading = [CLLocationManager new];
		__weak CLLocationManager *source = reading;
		listener->oneShot.begin(reading, listener, p_accuracy);
		__weak PurrLocationListener *weak_listener = listener;
		dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 30 * NSEC_PER_SEC), dispatch_get_main_queue(), ^{
			PurrLocationListener *current = weak_listener;
			if (current && current->oneShot.accepts(source)) {
				[current finishRequest:sensor_failure("timeout", "No location received in 30 seconds.")];
			}
		});
	}
	return call->signal();
}

bool CoreLocation::supports_updates() const {
	return !TARGET_OS_TV;
}

bool CoreLocation::supports_heading() const {
#if TARGET_OS_IOS
	return CLLocationManager.headingAvailable;
#else
	return false;
#endif
}

bool CoreLocation::supports_regions() const {
#if !TARGET_OS_TV && !TARGET_OS_VISION
	return [CLLocationManager isMonitoringAvailableForClass:CLCircularRegion.class];
#else
	return false;
#endif
}

bool CoreLocation::supports_significant_changes() const {
#if !TARGET_OS_TV && !TARGET_OS_VISION
	return CLLocationManager.significantLocationChangeMonitoringAvailable;
#else
	return false;
#endif
}

Error CoreLocation::start_updates(double p_accuracy, bool p_background) {
#if TARGET_OS_TV
	return ERR_UNAVAILABLE;
#else
	if (!Math::is_finite(p_accuracy) || p_accuracy <= 0) {
		return ERR_INVALID_PARAMETER;
	}
	if (!authorised(get_authorization())) {
		return ERR_UNAUTHORIZED;
	}
	if (listener->pending.is_valid()) {
		return ERR_BUSY;
	}
#if TARGET_OS_IOS
	if (p_background && (!bool(GLOBAL_GET("location/background_enabled")) || ![[NSBundle.mainBundle objectForInfoDictionaryKey:@"UIBackgroundModes"] containsObject:@"location"])) {
		return ERR_UNCONFIGURED;
	}
	manager.allowsBackgroundLocationUpdates = p_background;
#else
	if (p_background) {
		return ERR_UNAVAILABLE;
	}
#endif
	manager.desiredAccuracy = p_accuracy;
	listener->streaming = true;
	[manager startUpdatingLocation];
	return OK;
#endif
}

Error CoreLocation::start_heading() {
#if TARGET_OS_IOS
	if (!supports_heading()) {
		return ERR_UNAVAILABLE;
	}
	if (!authorised(get_authorization())) {
		return ERR_UNAUTHORIZED;
	}
	[manager startUpdatingHeading];
	return OK;
#else
	return ERR_UNAVAILABLE;
#endif
}

Error CoreLocation::start_significant_changes() {
#if !TARGET_OS_TV && !TARGET_OS_VISION
	if (!supports_significant_changes()) {
		return ERR_UNAVAILABLE;
	}
	if (!authorised(get_authorization())) {
		return ERR_UNAUTHORIZED;
	}
	if (listener->pending.is_valid()) {
		return ERR_BUSY;
	}
	listener->streaming = true;
	[manager startMonitoringSignificantLocationChanges];
	return OK;
#else
	return ERR_UNAVAILABLE;
#endif
}

Error CoreLocation::monitor_region(const String &p_id, double p_latitude, double p_longitude, double p_radius) {
#if !TARGET_OS_TV && !TARGET_OS_VISION
	if (!supports_regions()) {
		return ERR_UNAVAILABLE;
	}
	if (!authorised(get_authorization()) || is_accuracy_reduced()) {
		return ERR_UNAUTHORIZED;
	}
	CLLocationCoordinate2D centre = CLLocationCoordinate2DMake(p_latitude, p_longitude);
	if (p_id.is_empty() || !CLLocationCoordinate2DIsValid(centre) || !Math::is_finite(p_radius) || p_radius <= 0 || p_radius > manager.maximumRegionMonitoringDistance) {
		return ERR_INVALID_PARAMETER;
	}
	CLCircularRegion *region = [[CLCircularRegion alloc] initWithCenter:centre radius:p_radius identifier:[NSString stringWithUTF8String:p_id.utf8().get_data()]];
	[manager startMonitoringForRegion:region];
	return OK;
#else
	return ERR_UNAVAILABLE;
#endif
}

Error CoreLocation::remove_region(const String &p_id) {
#if !TARGET_OS_TV && !TARGET_OS_VISION
	if (get_authorization() == AUTHORIZATION_UNAVAILABLE) {
		return ERR_UNCONFIGURED;
	}
	NSString *name = [NSString stringWithUTF8String:p_id.utf8().get_data()];
	for (CLRegion *region in manager.monitoredRegions) {
		if ([region.identifier isEqualToString:name] && [region isKindOfClass:CLCircularRegion.class]) {
			[manager stopMonitoringForRegion:region];
			return OK;
		}
	}
	return ERR_DOES_NOT_EXIST;
#else
	return ERR_UNAVAILABLE;
#endif
}

void CoreLocation::stop_updates() {
	if (!listener || !NSThread.isMainThread) {
		return;
	}
#if !TARGET_OS_TV
	[manager stopUpdatingLocation];
#endif
#if TARGET_OS_IOS
	[manager stopUpdatingHeading];
#endif
#if !TARGET_OS_TV && !TARGET_OS_VISION
	[manager stopMonitoringSignificantLocationChanges];
#endif
	listener->streaming = false;
	if (listener->pending.is_valid()) {
		[listener finishRequest:sensor_failure("cancelled", "Location request cancelled.")];
	}
}

void CoreLocation::_bind_methods() {
	ClassDB::bind_method(D_METHOD("is_available"), &CoreLocation::is_available);
	ClassDB::bind_method(D_METHOD("supports_updates"), &CoreLocation::supports_updates);
	ClassDB::bind_method(D_METHOD("supports_heading"), &CoreLocation::supports_heading);
	ClassDB::bind_method(D_METHOD("supports_significant_changes"), &CoreLocation::supports_significant_changes);
	ClassDB::bind_method(D_METHOD("supports_regions"), &CoreLocation::supports_regions);
	ClassDB::bind_method(D_METHOD("get_authorization"), &CoreLocation::get_authorization);
	ClassDB::bind_method(D_METHOD("is_accuracy_reduced"), &CoreLocation::is_accuracy_reduced);
	ClassDB::bind_method(D_METHOD("request_authorization", "always"), &CoreLocation::request_authorization, DEFVAL(false));
	ClassDB::bind_method(D_METHOD("request_location", "accuracy"), &CoreLocation::request_location, DEFVAL(100.0));
	ClassDB::bind_method(D_METHOD("start_updates", "accuracy", "background"), &CoreLocation::start_updates, DEFVAL(100.0), DEFVAL(false));
	ClassDB::bind_method(D_METHOD("start_heading"), &CoreLocation::start_heading);
	ClassDB::bind_method(D_METHOD("start_significant_changes"), &CoreLocation::start_significant_changes);
	ClassDB::bind_method(D_METHOD("monitor_region", "id", "latitude", "longitude", "radius"), &CoreLocation::monitor_region);
	ClassDB::bind_method(D_METHOD("remove_region", "id"), &CoreLocation::remove_region);
	ClassDB::bind_method(D_METHOD("stop_updates"), &CoreLocation::stop_updates);
	ADD_SIGNAL(MethodInfo("authorization_changed"));
	ADD_SIGNAL(MethodInfo("location_updated", PropertyInfo(Variant::DICTIONARY, "sample")));
	ADD_SIGNAL(MethodInfo("heading_updated", PropertyInfo(Variant::FLOAT, "magnetic"), PropertyInfo(Variant::FLOAT, "true_heading"), PropertyInfo(Variant::FLOAT, "accuracy")));
	ADD_SIGNAL(MethodInfo("region_changed", PropertyInfo(Variant::STRING, "id"), PropertyInfo(Variant::BOOL, "inside")));
	ADD_SIGNAL(MethodInfo("failed", PropertyInfo(Variant::DICTIONARY, "result")));
	BIND_ENUM_CONSTANT(AUTHORIZATION_UNDETERMINED);
	BIND_ENUM_CONSTANT(AUTHORIZATION_RESTRICTED);
	BIND_ENUM_CONSTANT(AUTHORIZATION_DENIED);
	BIND_ENUM_CONSTANT(AUTHORIZATION_ALWAYS);
	BIND_ENUM_CONSTANT(AUTHORIZATION_WHEN_IN_USE);
	BIND_ENUM_CONSTANT(AUTHORIZATION_UNAVAILABLE);
}
