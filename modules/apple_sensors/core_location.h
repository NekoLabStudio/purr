#pragma once

#include "core/object/class_db.h"

class CoreLocation : public Object {
	GDCLASS(CoreLocation, Object);

	static Signal unavailable();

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
	static inline CoreLocation *(*create_native)() = nullptr;
	virtual bool is_available() const { return false; }
	virtual bool supports_updates() const { return false; }
	virtual bool supports_heading() const { return false; }
	virtual bool supports_regions() const { return false; }
	virtual bool supports_significant_changes() const { return false; }
	virtual Authorization get_authorization() const { return AUTHORIZATION_UNAVAILABLE; }
	virtual bool is_accuracy_reduced() const { return false; }
	virtual Error request_authorization(bool p_always = false) { return ERR_UNCONFIGURED; }
	virtual Signal request_location(double p_accuracy = 100.0) { return unavailable(); }
	virtual Error start_updates(double p_accuracy = 100.0, bool p_background = false) { return ERR_UNCONFIGURED; }
	virtual Error start_heading() { return ERR_UNCONFIGURED; }
	virtual Error start_significant_changes() { return ERR_UNCONFIGURED; }
	virtual Error monitor_region(const String &p_id, double p_latitude, double p_longitude, double p_radius) { return ERR_UNCONFIGURED; }
	virtual Error remove_region(const String &p_id) { return ERR_UNCONFIGURED; }
	virtual void stop_updates() {}
};

VARIANT_ENUM_CAST(CoreLocation::Authorization);
