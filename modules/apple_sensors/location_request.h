#pragma once

#import <CoreLocation/CoreLocation.h>

// Core Location callbacks carry a manager, but no request ID. Never reuse a
// one-shot manager, even when the previous reading timed out.
class LocationRequest {
	CLLocationManager *source = nil;

public:
	void begin(CLLocationManager *p_source, id<CLLocationManagerDelegate> p_delegate, double p_accuracy) {
		source = p_source;
		source.desiredAccuracy = p_accuracy;
		source.delegate = p_delegate;
		[source requestLocation];
	}

	bool accepts(CLLocationManager *p_sender) const {
		return source && p_sender == source;
	}

	void end() {
		CLLocationManager *previous = source;
		source = nil;
		previous.delegate = nil;
#if !TARGET_OS_TV
		[previous stopUpdatingLocation];
#endif
	}
};
