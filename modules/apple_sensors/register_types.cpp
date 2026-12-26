#include "register_types.h"

#include "core/config/engine.h"
#include "core_location.h"
#include "health_kit.h"
#include "sensor_call.h"

#ifdef MACOS_ENABLED
extern "C" void purr_link_core_location();
extern "C" void purr_link_health_kit();
#endif

static CoreLocation *location = nullptr;
static HealthKit *health = nullptr;

void initialize_apple_sensors_module(ModuleInitializationLevel p_level) {
	if (p_level == MODULE_INITIALIZATION_LEVEL_SCENE) {
#ifdef MACOS_ENABLED
		// The editor and desktop templates do not have an Xcode link step.
		purr_link_core_location();
		purr_link_health_kit();
#endif
		GDREGISTER_INTERNAL_CLASS(AppleSensorCall);
		GDREGISTER_ABSTRACT_CLASS(CoreLocation);
		GDREGISTER_ABSTRACT_CLASS(HealthKit);
		location = CoreLocation::create_native ? CoreLocation::create_native() : memnew(CoreLocation);
		health = HealthKit::create_native ? HealthKit::create_native() : memnew(HealthKit);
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
