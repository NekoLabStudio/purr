#include "local_player.h"

#include "purr.h"

void LocalPlayer::remember(const String &p_name) {
	Purr::get_singleton()->remember(this, p_name.strip_edges());
}

void LocalPlayer::set_player_name(const String &p_name) {
	const String name = p_name.strip_edges();
	ERR_FAIL_COND(name.is_empty());
	if (kind == KIND_LOCAL_PROFILE) {
		Purr::get_singleton()->update_profile(this, name, archived);
	} else {
		player_name = name;
	}
}

void LocalPlayer::archive() {
	Purr::get_singleton()->update_profile(this, player_name, true);
}

void LocalPlayer::restore() {
	Purr::get_singleton()->update_profile(this, player_name, false);
}

void LocalPlayer::_bind_methods() {
	ClassDB::bind_method(D_METHOD("get_kind"), &LocalPlayer::get_kind);
	ClassDB::bind_method(D_METHOD("get_player_name"), &LocalPlayer::get_player_name);
	ClassDB::bind_method(D_METHOD("set_player_name", "name"), &LocalPlayer::set_player_name);
	ClassDB::bind_method(D_METHOD("get_profile_id"), &LocalPlayer::get_profile_id);
	ClassDB::bind_method(D_METHOD("is_archived"), &LocalPlayer::is_archived);
	ClassDB::bind_method(D_METHOD("get_saves"), &LocalPlayer::get_saves);
	ClassDB::bind_method(D_METHOD("remember", "name"), &LocalPlayer::remember);
	ClassDB::bind_method(D_METHOD("archive"), &LocalPlayer::archive);
	ClassDB::bind_method(D_METHOD("restore"), &LocalPlayer::restore);

	ADD_PROPERTY(PropertyInfo(Variant::INT, "kind", PROPERTY_HINT_ENUM, "Player,Guest,Local Profile", PROPERTY_USAGE_NONE), "", "get_kind");
	ADD_PROPERTY(PropertyInfo(Variant::STRING, "player_name", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_NONE), "set_player_name", "get_player_name");
	ADD_PROPERTY(PropertyInfo(Variant::STRING, "profile_id", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_NONE), "", "get_profile_id");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "archived", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_NONE), "", "is_archived");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "saves", PROPERTY_HINT_RESOURCE_TYPE, "PlayerSaves", PROPERTY_USAGE_NONE), "", "get_saves");

	BIND_ENUM_CONSTANT(KIND_PLAYER);
	BIND_ENUM_CONSTANT(KIND_GUEST);
	BIND_ENUM_CONSTANT(KIND_LOCAL_PROFILE);
}
