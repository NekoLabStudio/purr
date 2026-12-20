#include "register_types.h"

#include "game_center.h"
#include "game_center_multiplayer_peer.h"
#include "game_center_turn_based_match.h"

#include "core/config/engine.h"
#include "core/object/class_db.h"

static GameCenter *game_center = nullptr;

void initialize_game_center_module(ModuleInitializationLevel p_level) {
	if (p_level != MODULE_INITIALIZATION_LEVEL_SCENE) {
		return;
	}
	GDREGISTER_ABSTRACT_CLASS(GameCenter);
	GDREGISTER_INTERNAL_CLASS(GameCenterCall);
	GDREGISTER_CLASS(GameCenterMultiplayerPeer);
	GDREGISTER_ABSTRACT_CLASS(GameCenterTurnBasedMatch);
	game_center = memnew(GameCenter);
	Engine::get_singleton()->add_singleton(Engine::Singleton("GameCenter", GameCenter::get_singleton()));
}

void uninitialize_game_center_module(ModuleInitializationLevel p_level) {
	if (p_level != MODULE_INITIALIZATION_LEVEL_SCENE) {
		return;
	}
	memdelete(game_center);
	game_center = nullptr;
}
