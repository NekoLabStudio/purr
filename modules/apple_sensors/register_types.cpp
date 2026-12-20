#include "register_types.h"

#include "core/config/engine.h"
#include "core_location.h"
#include "health_kit.h"
#include "sensor_call.h"

static CoreLocation *location = nullptr;
static HealthKit *health = nullptr;

void initialize_apple_sensors_module(ModuleInitializationLevel p_level) {
	if (p_level == MODULE_INITIALIZATION_LEVEL_SCENE) {
		GDREGISTER_INTERNAL_CLASS(AppleSensorCall);
		GDREGISTER_ABSTRACT_CLASS(CoreLocation);
		GDREGISTER_ABSTRACT_CLASS(HealthKit);
		location = memnew(CoreLocation);
		health = memnew(HealthKit);
		Engine::get_singleton()->add_singleton(Engine::Singleton("CoreLocation", location));
		Engine::get_singleton()->add_singleton(Engine::Singleton("HealthKit", health));
	}
}

void uninitialize_apple_sensors_module(ModuleInitializationLevel p_level) {
	if (p_level == MODULE_INITIALIZATION_LEVEL_SCENE) {
		memdelete(health);
		health = nullptr;
		memdelete(location);
		location = nullptr;
	}
}
