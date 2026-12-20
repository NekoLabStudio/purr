#pragma once

#include "core/object/class_db.h"

class CoreLocation : public Object {
	GDCLASS(CoreLocation, Object);

protected:
	static void _bind_methods();

public:
	enum Authorization {
		AUTHORIZATION_UNDETERMINED,
		AUTHORIZATION_RESTRICTED,
		AUTHORIZATION_DENIED,
		AUTHORIZATION_ALWAYS,
		AUTHORIZATION_WHEN_IN_USE,
		AUTHORIZATION_UNAVAILABLE,
	};
	CoreLocation();
	~CoreLocation() override;
	bool is_available() const;
	bool supports_updates() const;
	bool supports_heading() const;
	bool supports_regions() const;
	bool supports_significant_changes() const;
	Authorization get_authorization() const;
	bool is_accuracy_reduced() const;
	Error request_authorization(bool p_always = false);
	Signal request_location(double p_accuracy = 100.0);
	Error start_updates(double p_accuracy = 100.0, bool p_background = false);
	Error start_heading();
	Error start_significant_changes();
	Error monitor_region(const String &p_id, double p_latitude, double p_longitude, double p_radius);
	Error remove_region(const String &p_id);
	void stop_updates();
};

VARIANT_ENUM_CAST(CoreLocation::Authorization);
