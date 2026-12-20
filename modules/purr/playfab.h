#pragma once

#include "store_call.h"

class PlayFab : public Object {
	GDCLASS(PlayFab, Object);

public:
	enum Provider {
		STEAM,
		APPLE,
		GOOGLE_PLAY_GAMES,
		CUSTOM_ID,
	};

private:
	friend class PlayFabMultiplayerPeer;
	class PlayFabMultiplayerPeer *peer = nullptr;
	static PlayFab *singleton;
	String title, session, token, player_id, entity_id;
	uint64_t generation = 0;
	Ref<StoreCall> login;
	uint32_t ticket = 0;
	uint64_t deadline = 0;
	bool create_account = false;
	enum Auth {
		LOGIN,
		CLIENT,
		ENTITY,
	};
	Dictionary entity() const;
	void reset_session();
	void cancel_ticket();
	void steam_ticket(int64_t p_ticket, int p_result, int p_size, const PackedByteArray &p_data);
	Signal post(const String &p_route, const Dictionary &p_body, Auth p_auth);
	void start(const String &p_route, const String &p_body, int p_auth, uint64_t p_generation, Ref<StoreCall> p_call);
	void completed(int p_result, int p_status, const PackedStringArray &p_headers, const PackedByteArray &p_body, ObjectID p_node, uint64_t p_generation, Ref<StoreCall> p_call);
	Signal credentials(Provider p_provider, const String &p_credential, bool p_create, bool p_link);
	void logged_in(const Dictionary &p_result, Ref<StoreCall> p_call);
	void listed(const Dictionary &p_result, Ref<StoreCall> p_call);
	void uploaded(const Dictionary &p_result, Ref<StoreCall> p_call);
	Array events;
	uint64_t flush_at = 0;
	void flushed(const Dictionary &p_result, uint64_t p_generation);

protected:
	static void _bind_methods();

public:
	static PlayFab *get_singleton() { return singleton; }
	PlayFab();
	~PlayFab();
	bool is_available() const;
	bool is_authenticated() const { return !session.is_empty(); }
	String get_player_id() const { return player_id; }
	String get_entity_id() const { return entity_id; }
	String account_key() const;
	Signal sign_in(Provider p_provider, const String &p_credential, bool p_create);
	Signal sign_in_with_steam(bool p_create);
	Signal link_account(Provider p_provider, const String &p_credential);
	void sign_out();
	Signal get_title_data(const PackedStringArray &p_keys);
	Signal write_event(const String &p_name, const Dictionary &p_payload);
	bool queue_event(const String &p_name, const Dictionary &p_payload);
	Signal flush_events();
	Signal get_user_data(const Dictionary &p_request);
	Signal update_user_data(const Dictionary &p_request);
	Signal get_friends_list(const Dictionary &p_request);
	Signal add_friend(const Dictionary &p_request);
	Signal remove_friend(const Dictionary &p_request);
	Signal execute_cloud_script(const Dictionary &p_request);
	Signal execute_function(const Dictionary &p_request);
	Signal get_statistics(const Dictionary &p_request);
	Signal update_statistics(const Dictionary &p_request);
	Signal get_leaderboard(const Dictionary &p_request);
	Signal get_inventory_items(const Dictionary &p_request);
	Signal search_items(const Dictionary &p_request);
	Signal purchase_inventory_items(const Dictionary &p_request);
	Signal subtract_inventory_items(const Dictionary &p_request);
	Signal transfer_inventory_items(const Dictionary &p_request);
	Signal create_matchmaking_ticket(const Dictionary &p_request);
	Signal get_matchmaking_ticket(const Dictionary &p_request);
	Signal cancel_matchmaking_ticket(const Dictionary &p_request);
	Signal join_matchmaking_ticket(const Dictionary &p_request);
	Signal get_match(const Dictionary &p_request);
	Signal request_multiplayer_server(const Dictionary &p_request);
	Signal create_lobby(const Dictionary &p_request);
	Signal find_lobbies(const Dictionary &p_request);
	Signal get_lobby(const Dictionary &p_request);
	Signal update_lobby(const Dictionary &p_request);
	Signal join_lobby(const Dictionary &p_request);
	Signal leave_lobby(const Dictionary &p_request);
	Signal invite_to_lobby(const Dictionary &p_request);
	Signal write_events(const Dictionary &p_request);
	void tick();
	Signal list_files();
	Signal upload(const Dictionary &p_snapshot, int64_t p_version);
};
VARIANT_ENUM_CAST(PlayFab::Provider);
