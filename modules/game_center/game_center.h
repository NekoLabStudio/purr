#pragma once

// GameCenter: Apple's Game Center on macOS, iOS and tvOS. Sign in (authenticate), the identity
// verification signature a server can check, achievements, leaderboards (and their
// screens), friends, invites and parties (game activities with a party code). Real-time matches
// are GameCenterMultiplayerPeer's. Each asynchronous call
// returns a signal that fires once with a Dictionary: {"ok", "error", ...}.

#include "core/object/class_db.h"
#include "core/object/object.h"
#include "core/object/ref_counted.h"
#include "core/templates/hash_set.h"

// One call in flight; its completed signal is what GameCenter's methods return.
class GameCenterCall : public RefCounted {
	GDCLASS(GameCenterCall, RefCounted);

public:
	String player_id;
	uint64_t generation = 0;
	bool signing_in = false;

protected:
	static void _bind_methods();
};

class GameCenter : public Object {
	GDCLASS(GameCenter, Object);

public:
	enum ActivityPlayStyle { PLAY_UNSPECIFIED, PLAY_SYNCHRONOUS, PLAY_ASYNCHRONOUS };
	enum MatchmakingMode { MATCHMAKING_DEFAULT, MATCHMAKING_NEARBY, MATCHMAKING_AUTOMATIC, MATCHMAKING_INVITE };
	enum TimeScope { TIME_TODAY, TIME_WEEK, TIME_ALL_TIME };

	enum Scope {
		SCOPE_GLOBAL, // The best scores.
		SCOPE_FRIENDS, // The best among the player's friends.
		SCOPE_AROUND_PLAYER, // Those around the player's own.
	};

	enum FriendsAuthorization {
		FRIENDS_NOT_DETERMINED,
		FRIENDS_RESTRICTED,
		FRIENDS_DENIED,
		FRIENDS_AUTHORIZED,
	};

	enum AccessPointLocation {
		ACCESS_POINT_TOP_LEADING,
		ACCESS_POINT_TOP_TRAILING,
		ACCESS_POINT_BOTTOM_LEADING,
		ACCESS_POINT_BOTTOM_TRAILING,
	};

	enum DashboardPage {
		DASHBOARD_HOME,
		DASHBOARD_PROFILE,
		DASHBOARD_FRIENDS,
		DASHBOARD_CHALLENGES,
		DASHBOARD_ADD_FRIENDS,
	};

	enum TurnEvent {
		TURN_RECEIVED,
		TURN_INVITED,
		TURN_MATCH_ENDED,
		TURN_QUIT_REQUESTED,
		TURN_EXCHANGE_RECEIVED,
		TURN_EXCHANGE_REPLIES,
		TURN_EXCHANGE_CANCELLED,
		TURN_PLAYERS_REQUESTED,
		TURN_PICKER_CANCELLED,
		TURN_PICKER_FAILED,
	};

private:
	Array turn_events;
	uint64_t generation = 0;
	void reset_turn_listener(bool p_start);
	static void bind_turn_methods();
	static GameCenter *singleton;
	HashSet<Ref<GameCenterCall>> pending;
	bool authenticating = false;
	// GameKit calls the handler when it's first set and then only when the player's state changes:
	// set again, it doesn't ask again. So it's set once, and its last answer kept for later calls.
	bool handler_installed = false;
	String current_player;
	Dictionary last_answer;
	Vector<Ref<GameCenterCall>> waiting_for_sign_in;

protected:
	static void _bind_methods();

public:
	static GameCenter *get_singleton() { return singleton; }

	// For the Objective-C side: hands a result to a call, on the main thread.
	Ref<GameCenterCall> begin_call();
	void finish_call(const Ref<GameCenterCall> &p_call, const Dictionary &p_result);
	void finish_sign_in(const Dictionary &p_result);

	uint64_t get_generation() const { return generation; }
	void receive_turn_event(const Dictionary &p_event, uint64_t p_generation);
	Array take_turn_based_events();
	int get_turn_based_player_limit() const;
	Signal find_turn_based_match(int p_min_players, int p_max_players, const Dictionary &p_options);
	Signal get_turn_based_matches();
	Signal load_turn_based_match(const String &p_match_id);
	Error show_turn_based_matchmaker(int p_min_players, int p_max_players, const Dictionary &p_options);
	Error cancel_turn_based_matchmaker();

	bool is_available() const;
	Signal authenticate();
	bool is_authenticated() const;
	String get_player_name() const;
	String get_game_player_id() const;
	String get_player_alias() const;
	bool is_multiplayer_restricted() const;
	bool is_personalized_communication_restricted() const;
	bool is_underage() const;
	String get_team_player_id() const;
	Signal fetch_identity_verification();
	Signal load_player_photo(const String &p_player_id, bool p_large);
	Signal get_achievement_descriptions();
	Signal load_achievement_image(const String &p_id);
	Signal reset_achievements();
	Signal sync_achievements(const String &p_player_id, const Dictionary &p_progress);
	Signal get_leaderboard_sets();
	Signal get_leaderboards(const String &p_set_id);
	Signal report_achievement(const String &p_id, double p_percent = 100.0, bool p_banner = true);
	Signal submit_score(const String &p_leaderboard_id, int64_t p_score, int64_t p_context = 0);
	Signal get_achievements();
	Signal get_scores(const String &p_leaderboard_id, Scope p_scope = SCOPE_GLOBAL, int p_count = 10, int p_first = 1, TimeScope p_time_scope = TIME_ALL_TIME, bool p_previous = false);
	void show_achievements();
	void show_leaderboard(const String &p_leaderboard_id = String());
	void invite_players(int64_t p_player_group, int p_max_players);
	Signal get_friends_authorization();
	Signal load_friends(const PackedStringArray &p_player_ids = PackedStringArray());
	Error show_dashboard(DashboardPage p_page = DASHBOARD_HOME);
	Error show_player_profile(const String &p_player_id);
	void set_access_point_active(bool p_active);
	bool is_access_point_active() const;
	bool is_access_point_visible() const;
	void set_access_point_location(AccessPointLocation p_location);
	AccessPointLocation get_access_point_location() const;
	void invite_friend(const String &p_player_id, int64_t p_player_group, int p_max_players);
	bool supports_activities() const;
	Signal get_activity_definitions();
	Signal get_challenge_definitions();
	Signal start_activity(const String &p_id, const Dictionary &p_properties, const String &p_party_code);
	Dictionary get_activity() const;
	Error set_activity_paused(bool p_paused);
	Error show_challenge(const String &p_id);
	void start_party(const String &p_activity_id, const String &p_party_code);
	void end_party();

	GameCenter();
	~GameCenter();
};

VARIANT_ENUM_CAST(GameCenter::Scope);
VARIANT_ENUM_CAST(GameCenter::FriendsAuthorization);
VARIANT_ENUM_CAST(GameCenter::AccessPointLocation);
VARIANT_ENUM_CAST(GameCenter::DashboardPage);
VARIANT_ENUM_CAST(GameCenter::TurnEvent);
VARIANT_ENUM_CAST(GameCenter::TimeScope);
VARIANT_ENUM_CAST(GameCenter::ActivityPlayStyle);
VARIANT_ENUM_CAST(GameCenter::MatchmakingMode);
