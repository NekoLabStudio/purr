#include "local_players.h"

#include "purr.h"

#include "core/object/class_db.h"

LocalPlayers *LocalPlayers::singleton = nullptr;

Ref<LocalPlayer> LocalPlayers::get_player() const {
	return Purr::get_singleton()->get_player();
}

Array LocalPlayers::get_players() const {
	return Purr::get_singleton()->get_local_players();
}

Array LocalPlayers::get_remembered() const {
	return Purr::get_singleton()->get_remembered_guests();
}

Ref<LocalPlayer> LocalPlayers::add_guest(const Ref<LocalPlayer> &p_remembered) {
	return Purr::get_singleton()->add_guest(p_remembered);
}

void LocalPlayers::remove_guest(const Ref<LocalPlayer> &p_guest) {
	Purr::get_singleton()->remove_guest(p_guest);
}

Array LocalPlayers::get_archived() const {
	return Purr::get_singleton()->get_archived();
}

void LocalPlayers::resolve_profile_conflict(const String &p_id, bool p_keep) {
	Purr::get_singleton()->resolve("r" + p_id, p_keep);
}

void LocalPlayers::_bind_methods() {
	ClassDB::bind_method(D_METHOD("get_player"), &LocalPlayers::get_player);
	ClassDB::bind_method(D_METHOD("get_players"), &LocalPlayers::get_players);
	ClassDB::bind_method(D_METHOD("get_remembered"), &LocalPlayers::get_remembered);
	ClassDB::bind_method(D_METHOD("add_guest", "remembered"), &LocalPlayers::add_guest, DEFVAL(Ref<LocalPlayer>()));
	ClassDB::bind_method(D_METHOD("remove_guest", "guest"), &LocalPlayers::remove_guest);
	ClassDB::bind_method(D_METHOD("get_archived"), &LocalPlayers::get_archived);

	ADD_PROPERTY(PropertyInfo(Variant::ARRAY, "archived", PROPERTY_HINT_ARRAY_TYPE, "LocalPlayer", PROPERTY_USAGE_NONE), "", "get_archived");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "player", PROPERTY_HINT_RESOURCE_TYPE, "LocalPlayer", PROPERTY_USAGE_NONE), "", "get_player");
	ADD_PROPERTY(PropertyInfo(Variant::ARRAY, "players", PROPERTY_HINT_ARRAY_TYPE, "LocalPlayer", PROPERTY_USAGE_NONE), "", "get_players");
	ADD_PROPERTY(PropertyInfo(Variant::ARRAY, "remembered", PROPERTY_HINT_ARRAY_TYPE, "LocalPlayer", PROPERTY_USAGE_NONE), "", "get_remembered");

	ClassDB::bind_method(D_METHOD("resolve_profile_conflict", "profile_id", "keep_local"), &LocalPlayers::resolve_profile_conflict);
	ADD_SIGNAL(MethodInfo("profile_conflict", PropertyInfo(Variant::STRING, "profile_id"), PropertyInfo(Variant::DICTIONARY, "local_profile"), PropertyInfo(Variant::DICTIONARY, "remote_profile")));
	ADD_SIGNAL(MethodInfo("profiles_changed"));
	ADD_SIGNAL(MethodInfo("player_changed"));
}

LocalPlayers::LocalPlayers() {
	singleton = this;
}

LocalPlayers::~LocalPlayers() {
	singleton = nullptr;
}
