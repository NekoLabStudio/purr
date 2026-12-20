#include "register_types.h"

#include "google_play_store.h"
#include "google_play.h"
#include "play_games.h"

#include "core/config/engine.h"
#include "core/object/class_db.h"

static PlayGames *play_games = nullptr;

static GooglePlay *distribution = nullptr;
static GooglePlayStore *store = nullptr;

void initialize_play_games_module(ModuleInitializationLevel p_level) {
	if (p_level != MODULE_INITIALIZATION_LEVEL_SCENE) {
		return;
	}
	GDREGISTER_CLASS(PlayGames);
	GDREGISTER_INTERNAL_CLASS(PlayGamesCall);
	play_games = memnew(PlayGames);
	Engine::get_singleton()->add_singleton(Engine::Singleton("PlayGames", PlayGames::get_singleton()));
	GDREGISTER_ABSTRACT_CLASS(GooglePlay);
	distribution = memnew(GooglePlay);
	Engine::get_singleton()->add_singleton(Engine::Singleton("GooglePlay", distribution));
	GDREGISTER_ABSTRACT_CLASS(GooglePlayStore);
	store = memnew(GooglePlayStore);
	Engine::get_singleton()->add_singleton(Engine::Singleton("GooglePlayStore", store));
}

void uninitialize_play_games_module(ModuleInitializationLevel p_level) {
	if (p_level != MODULE_INITIALIZATION_LEVEL_SCENE) {
		return;
	}
	memdelete(distribution);
	distribution = nullptr;
	memdelete(store);
	store = nullptr;
	memdelete(play_games);
	play_games = nullptr;
}
