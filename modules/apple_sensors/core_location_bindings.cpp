#include "core_location.h"
#include "sensor_call.h"

#include "core/config/project_settings.h"

CoreLocation::CoreLocation() {
	GLOBAL_DEF_BASIC(PropertyInfo(Variant::BOOL, "location/enabled"), false);
	GLOBAL_DEF(PropertyInfo(Variant::BOOL, "location/background_enabled"), false);
	GLOBAL_DEF(PropertyInfo(Variant::STRING, "location/usage_description"), "");
	GLOBAL_DEF(PropertyInfo(Variant::STRING, "location/background_description"), "");
}

Signal CoreLocation::unavailable() {
	Ref<AppleSensorCall> call;
	call.instantiate();
	call->finish(sensor_failure("unconfigured", "Enable location in Project Settings before exporting."));
	return call->signal();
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
