#pragma once

#include "core/object/class_db.h"
#include "scene/main/multiplayer_peer.h"

struct EOSRuntime;
class EOSMultiplayerPeer;

class EpicOnlineServices : public Object {
	GDCLASS(EpicOnlineServices, Object);
	friend struct EOSRuntime;
	friend class EOSMultiplayerPeer;

	static EpicOnlineServices *singleton;
	EOSRuntime *runtime = nullptr;
	String user;
	String lobby;
	String owner;
	PackedStringArray members;
	EOSMultiplayerPeer *peer = nullptr;

	Signal search_lobbies(const String &p_id);

protected:
	static void _bind_methods();

public:
	enum Credential { STEAM_SESSION_TICKET, EPIC_ID_TOKEN, APPLE_ID_TOKEN, GOOGLE_ID_TOKEN, DEVICE_ID };

	EpicOnlineServices();
	~EpicOnlineServices();
	static EpicOnlineServices *get_singleton() { return singleton; }
	void tick();
	bool is_available() const { return runtime != nullptr; }
	String get_product_user_id() const { return user; }
	String get_lobby_id() const { return lobby; }
	String get_lobby_owner() const { return owner; }
	PackedStringArray get_lobby_members() const { return members; }
	Signal authenticate(Credential p_type, const String &p_token, const String &p_display_name, bool p_create);
	Signal create_lobby(int p_max_players, bool p_public);
	Signal find_lobbies();
	Signal join_lobby(const String &p_id);
	Signal accept_invite(const String &p_invite);
	Signal invite_player(const String &p_user);
	Signal leave_lobby();
};

VARIANT_ENUM_CAST(EpicOnlineServices::Credential);
