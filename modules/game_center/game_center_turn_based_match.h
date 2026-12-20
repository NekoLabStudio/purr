#pragma once

#include "game_center.h"

// The native match stays with the snapshot it came from. Never reload behind the
// caller's back and then write their old data over another device's newer turn.
class GameCenterTurnBasedMatch : public RefCounted {
	GDCLASS(GameCenterTurnBasedMatch, RefCounted);

public:
	enum Status { MATCH_UNKNOWN, MATCH_OPEN, MATCH_ENDED, MATCH_MATCHING };
	enum ParticipantStatus { PARTICIPANT_UNKNOWN, PARTICIPANT_INVITED, PARTICIPANT_DECLINED, PARTICIPANT_MATCHING, PARTICIPANT_ACTIVE, PARTICIPANT_DONE };
	enum Outcome { OUTCOME_NONE, OUTCOME_QUIT, OUTCOME_WON, OUTCOME_LOST, OUTCOME_TIED, OUTCOME_TIME_EXPIRED, OUTCOME_FIRST, OUTCOME_SECOND, OUTCOME_THIRD, OUTCOME_FOURTH, OUTCOME_CUSTOM = 0x00ff0000 };
	enum ExchangeStatus { EXCHANGE_UNKNOWN, EXCHANGE_ACTIVE, EXCHANGE_COMPLETE, EXCHANGE_RESOLVED, EXCHANGE_CANCELLED };

private:
	bool busy = false;
	bool invalidated = false;
	bool begin(Ref<GameCenterCall> &r_call, bool p_turn_only = false, bool p_write = true);
	void completed(const Dictionary &p_result, bool p_write);

protected:
	static void _bind_methods();

public:
	struct Native;
	Native *native = nullptr;
	~GameCenterTurnBasedMatch();
	Dictionary get_details() const;
	String get_match_id() const;
	Signal load_data();
	Signal accept_invite();
	Signal decline_invite();
	Signal rematch();
	Signal remove();
	Signal save_turn(const PackedByteArray &p_data, const String &p_message);
	Signal end_turn(const PackedByteArray &p_data, const PackedInt32Array &p_next, double p_timeout, const String &p_message);
	Signal end_match(const PackedByteArray &p_data, const PackedInt32Array &p_outcomes, const String &p_message);
	Signal quit_in_turn(const PackedByteArray &p_data, const PackedInt32Array &p_next, double p_timeout, int p_outcome);
	Signal quit_out_of_turn(int p_outcome);
	Signal send_exchange(const PackedInt32Array &p_recipients, const PackedByteArray &p_data, const String &p_key, const PackedStringArray &p_arguments, double p_timeout);
	Signal reply_to_exchange(const String &p_exchange, const PackedByteArray &p_data, const String &p_key, const PackedStringArray &p_arguments);
	Signal cancel_exchange(const String &p_exchange, const String &p_key, const PackedStringArray &p_arguments);
	Signal resolve_exchanges(const PackedByteArray &p_data, const PackedStringArray &p_exchanges);
};

VARIANT_ENUM_CAST(GameCenterTurnBasedMatch::Status);
VARIANT_ENUM_CAST(GameCenterTurnBasedMatch::ParticipantStatus);
VARIANT_ENUM_CAST(GameCenterTurnBasedMatch::Outcome);
VARIANT_ENUM_CAST(GameCenterTurnBasedMatch::ExchangeStatus);
