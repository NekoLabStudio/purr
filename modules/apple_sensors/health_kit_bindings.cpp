#include "health_kit.h"
#include "sensor_call.h"

#include "core/config/project_settings.h"

HealthKit::HealthKit() {
	GLOBAL_DEF_BASIC(PropertyInfo(Variant::BOOL, "health/enabled"), false);
	GLOBAL_DEF(PropertyInfo(Variant::BOOL, "health/write_enabled"), false);
	GLOBAL_DEF(PropertyInfo(Variant::STRING, "health/read_description"), "");
	GLOBAL_DEF(PropertyInfo(Variant::STRING, "health/write_description"), "");
}

Signal HealthKit::unavailable() {
	Ref<AppleSensorCall> call;
	call.instantiate();
	call->finish(sensor_failure("unconfigured", "Enable health in Project Settings before exporting."));
	return call->signal();
}

void HealthKit::_bind_methods() {
	ClassDB::bind_method(D_METHOD("is_supported"), &HealthKit::is_supported);
	ClassDB::bind_method(D_METHOD("is_available"), &HealthKit::is_available);
	ClassDB::bind_method(D_METHOD("request_authorization", "read_metrics", "write_metrics"), &HealthKit::request_authorization, DEFVAL(0));
	ClassDB::bind_method(D_METHOD("get_write_status", "metric"), &HealthKit::get_write_status);
	ClassDB::bind_method(D_METHOD("get_samples", "metric", "start", "end", "limit"), &HealthKit::get_samples, DEFVAL(100));
	ClassDB::bind_method(D_METHOD("get_total", "metric", "start", "end"), &HealthKit::get_total);
	ClassDB::bind_method(D_METHOD("save_quantity", "metric", "value", "start", "end"), &HealthKit::save_quantity);
	ClassDB::bind_method(D_METHOD("save_workout", "activity", "start", "end"), &HealthKit::save_workout);
	ClassDB::bind_method(D_METHOD("start_observing", "metric"), &HealthKit::start_observing);
	ClassDB::bind_method(D_METHOD("stop_observing", "metric"), &HealthKit::stop_observing);
	ADD_SIGNAL(MethodInfo("samples_changed", PropertyInfo(Variant::INT, "metric"), PropertyInfo(Variant::DICTIONARY, "result")));
	BIND_ENUM_CONSTANT(CYCLING);
	BIND_ENUM_CONSTANT(RUNNING);
	BIND_ENUM_CONSTANT(WALKING);
	BIND_ENUM_CONSTANT(STEPS);
	BIND_ENUM_CONSTANT(WALKING_RUNNING_DISTANCE);
	BIND_ENUM_CONSTANT(ACTIVE_ENERGY);
	BIND_ENUM_CONSTANT(WORKOUTS);
	BIND_ENUM_CONSTANT(WRITE_UNAVAILABLE);
	BIND_ENUM_CONSTANT(WRITE_UNDETERMINED);
	BIND_ENUM_CONSTANT(WRITE_DENIED);
	BIND_ENUM_CONSTANT(WRITE_AUTHORIZED);
}
