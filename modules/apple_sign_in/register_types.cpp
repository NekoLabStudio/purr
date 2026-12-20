#include "register_types.h"

#include "apple_sign_in.h"
#include "core/config/engine.h"

static AppleSignIn *sign_in = nullptr;

void initialize_apple_sign_in_module(ModuleInitializationLevel p_level) {
	if (p_level == MODULE_INITIALIZATION_LEVEL_SCENE) {
		GDREGISTER_ABSTRACT_CLASS(AppleSignIn);
		GDREGISTER_INTERNAL_CLASS(AppleSignInCall);
		sign_in = memnew(AppleSignIn);
		Engine::get_singleton()->add_singleton(Engine::Singleton("AppleSignIn", sign_in));
	}
}

void uninitialize_apple_sign_in_module(ModuleInitializationLevel p_level) {
	if (p_level == MODULE_INITIALIZATION_LEVEL_SCENE) {
		memdelete(sign_in);
		sign_in = nullptr;
	}
}
