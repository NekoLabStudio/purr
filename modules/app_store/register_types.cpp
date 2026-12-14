#include "register_types.h"

#include "app_store.h"

#include "core/config/engine.h"
#include "core/object/class_db.h"

static AppStore *store = nullptr;

void initialize_app_store_module(ModuleInitializationLevel p_level) {
	if (p_level != MODULE_INITIALIZATION_LEVEL_SCENE) {
		return;
	}
	GDREGISTER_ABSTRACT_CLASS(AppStore);
	store = memnew(AppStore);
	Engine::get_singleton()->add_singleton(Engine::Singleton("AppStore", store));
}

void uninitialize_app_store_module(ModuleInitializationLevel p_level) {
	if (p_level != MODULE_INITIALIZATION_LEVEL_SCENE) {
		return;
	}
	memdelete(store);
	store = nullptr;
}
