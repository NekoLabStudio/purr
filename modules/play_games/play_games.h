#pragma once

// PlayGames: Google Play Games Services on Android. Sign in, the server auth code a server
// exchanges with Google, achievements, leaderboards, friends and saved games. Each asynchronous
// call returns a signal that fires once with a Dictionary: {"ok", "error", ...}.
//
// Off unless the game sets its Play Games application ID in play_games/app_id. The Android
// side is a Godot Android plugin (android/) that Purr's export plugin adds to Gradle exports.

#include "core/object/class_db.h"
#include "core/object/object.h"
#include "core/object/ref_counted.h"
#include "core/templates/hash_map.h"

// One call in flight; its completed signal is what PlayGames' methods return.
class PlayGamesCall : public RefCounted {
	GDCLASS(PlayGamesCall, RefCounted);
	friend class PlayGames;
	String player_id;

protected:
	static void _bind_methods();
};

class PlayGames : public Object {
	GDCLASS(PlayGames, Object);

public:
	enum TimeSpan { DAILY, WEEKLY, ALL_TIME };
	enum Scope {
		SCOPE_GLOBAL, // The best scores.
		SCOPE_FRIENDS, // The best among the player's friends.
		SCOPE_AROUND_PLAYER, // Those around the player's own.
	};

private:

	static PlayGames *singleton;
	int next_call_id = 1;
	int last_authentication = 0;
	Ref<PlayGamesCall> authentication;
	String deferred_player;
	Vector<Callable> deferred_writes;
	HashMap<int, Ref<PlayGamesCall>> pending;
	String player_id;
	String player_name;

	// The Java plugin (PlayGamesAndroid), once Godot has registered it.
	Object *android() const;
	bool connect_android();
	int begin_call(Ref<PlayGamesCall> &r_call, bool p_player_specific = true);
	Signal fail_now(const String &p_error);
	void finished(int p_call_id, const Dictionary &p_result);
	void resumed();
	template <typename... Args>
	void write_progress(const StringName &p_method, const Args &...p_args);
	void signed_in(const Dictionary &p_result, const Ref<PlayGamesCall> &p_call);
	void resolve_after_sign_in(const Dictionary &p_result, int p_id, const String &p_conflict_id, bool p_use_second);
	void file_listed(const Dictionary &p_result, const Ref<PlayGamesCall> &p_call);
	void file_loaded(const Dictionary &p_result, const Ref<PlayGamesCall> &p_call);

protected:
	static void _bind_methods();

public:
	static PlayGames *get_singleton() { return singleton; }

	bool is_available() const;
	Signal authenticate(bool p_interactive = true);
	bool is_authenticated() const;
	String get_player_name() const { return player_name; }
	String get_player_id() const { return player_id; }
	Signal request_server_auth_code();

	void unlock_achievement(const String &p_id);
	void increment_achievement(const String &p_id, int p_steps);
	void set_achievement_steps(const String &p_id, int p_steps);
	Signal get_player(const String &p_player_id);
	void show_player(const String &p_player_id);
	Signal get_events();
	void increment_event(const String &p_event_id, int p_amount);
	void reveal_achievement(const String &p_id);
	Signal get_player_stats();
	Signal request_recall_access();
	Signal get_leaderboards();
	Signal get_player_score(const String &p_leaderboard_id, TimeSpan p_span, bool p_friends);
	Signal get_save_limits();
	Signal show_saved_games(const String &p_title);
	Signal resolve_snapshot(const String &p_conflict_id, bool p_use_second);
	Signal get_next_scores(int p_count);
	Signal get_achievements();
	Signal get_scores(const String &p_leaderboard_id, Scope p_scope = SCOPE_GLOBAL, int p_count = 10, TimeSpan p_span = ALL_TIME);
	void submit_score(const String &p_leaderboard_id, int64_t p_score, const String &p_tag = String());
	void show_achievements();
	void show_leaderboard(const String &p_leaderboard_id = String());
	Signal load_friends();

	// Saved games, the same calls as ICloud's, so Purr's saves use either the same way.
	bool is_saved_games_enabled() const;
	Signal save_file(const String &p_name, const PackedByteArray &p_data, const Dictionary &p_metadata = Dictionary());
	Signal load_file(const String &p_name);
	Signal list_files();
	Signal delete_file(const String &p_name);

	PlayGames();
	~PlayGames();
};

VARIANT_ENUM_CAST(PlayGames::Scope);

VARIANT_ENUM_CAST(PlayGames::TimeSpan);
