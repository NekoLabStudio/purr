#include "register_types.h"

#include "core/config/engine.h"
#include "game_controller.h"
#include "core_haptics.h"
#include "input_call.h"

static GameController *controllers = nullptr;
static CoreHaptics *haptics = nullptr;

void initialize_apple_input_module(ModuleInitializationLevel p_level) {
	if (p_level == MODULE_INITIALIZATION_LEVEL_SCENE) {
		GDREGISTER_INTERNAL_CLASS(AppleInputCall);
		GDREGISTER_ABSTRACT_CLASS(GameController);
		GDREGISTER_ABSTRACT_CLASS(CoreHaptics);
		controllers = memnew(GameController);
		haptics = memnew(CoreHaptics);
		Engine::get_singleton()->add_singleton(Engine::Singleton("GameController", controllers));
		Engine::get_singleton()->add_singleton(Engine::Singleton("CoreHaptics", haptics));
	}
}

void uninitialize_apple_input_module(ModuleInitializationLevel p_level) {
	if (p_level == MODULE_INITIALIZATION_LEVEL_SCENE) {
		memdelete(haptics);
		haptics = nullptr;
		memdelete(controllers);
		controllers = nullptr;
	}
}
