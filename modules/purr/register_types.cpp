#include "register_types.h"

#include "app_watcher.h"
#include "eos_multiplayer_peer.h"
#include "local_player.h"
#include "local_players.h"
#include "player_saves.h"
#include "purr.h"
#include "playfab.h"
#include "playfab_multiplayer_peer.h"
#include "saves.h"
#include "store_call.h"

#include "core/config/engine.h"
#include "core/object/class_db.h"

#ifdef TOOLS_ENABLED
#include "editor/editor_node.h"
#include "editor/export/editor_export.h"
#include "editor/plugins/editor_plugin.h"
#include "editor/purr_export_plugin.h"

static void _editor_init() {
	Ref<PurrExportPlugin> export_plugin;
	export_plugin.instantiate();
	export_plugin->setup_sdk_paths();
	EditorExport::get_singleton()->add_export_plugin(export_plugin);
}
#endif

static Purr *purr = nullptr;
// The singletons games use, each over Purr.
static Object *singletons[4] = {};

void initialize_purr_module(ModuleInitializationLevel p_level) {
	if (p_level == MODULE_INITIALIZATION_LEVEL_SCENE) {
		GDREGISTER_INTERNAL_CLASS(Purr);
		GDREGISTER_INTERNAL_CLASS(StoreCall);
		GDREGISTER_ABSTRACT_CLASS(LocalPlayer);
		GDREGISTER_ABSTRACT_CLASS(PlayerSaves);
		GDREGISTER_ABSTRACT_CLASS(LocalPlayers);
		GDREGISTER_ABSTRACT_CLASS(Saves);
		GDREGISTER_INTERNAL_CLASS(PurrAppWatcher);
		GDREGISTER_ABSTRACT_CLASS(EpicOnlineServices);
		GDREGISTER_CLASS(EOSMultiplayerPeer);
		GDREGISTER_ABSTRACT_CLASS(PlayFab);
		GDREGISTER_CLASS(PlayFabMultiplayerPeer);
		singletons[3] = memnew(PlayFab);
		singletons[2] = memnew(EpicOnlineServices);
		singletons[0] = memnew(LocalPlayers);
		singletons[1] = memnew(Saves);
		for (Object *singleton : singletons) {
			Engine::get_singleton()->add_singleton(Engine::Singleton(singleton->get_class(), singleton));
		}
		purr = memnew(Purr);
	}
#ifdef TOOLS_ENABLED
	if (p_level == MODULE_INITIALIZATION_LEVEL_EDITOR) {
		EditorNode::add_init_callback(_editor_init);
	}
#endif
}

void uninitialize_purr_module(ModuleInitializationLevel p_level) {
	if (p_level == MODULE_INITIALIZATION_LEVEL_SCENE) {
		memdelete(purr);
		purr = nullptr;
		for (Object *&singleton : singletons) {
			memdelete(singleton);
			singleton = nullptr;
		}
	}
}
