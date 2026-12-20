#include "game_center_internal.h"
#include "game_center_turn_based_match.h"

#include "core/object/callable_mp.h"
#include "modules/purr/apple_bridge.h"

struct GameCenterTurnBasedMatch::Native {
	GKTurnBasedMatch *match;
	String player;
	uint64_t generation;
};

namespace {

using Call = Ref<GameCenterCall>;
using Match = GameCenterTurnBasedMatch;

Dictionary failure(const String &p_code, const String &p_message) {
	Dictionary result;
	result["ok"] = false;
	result["error"] = p_code;
	result["message"] = p_message;
	return result;
}

Dictionary result(NSError *p_error) {
	String code = "failed";
	if ([p_error.domain isEqualToString:GKErrorDomain]) {
		switch (p_error.code) {
			case GKErrorCancelled: code = "cancelled"; break;
			case GKErrorNotAuthenticated: code = "not_signed_in"; break;
			case GKErrorTurnBasedInvalidTurn: code = "invalid_turn"; break;
			case GKErrorTurnBasedInvalidState: code = "invalid_state"; break;
			case GKErrorTurnBasedInvalidParticipant: code = "invalid_participant"; break;
			case GKErrorTurnBasedMatchDataTooLarge: code = "too_large"; break;
			case GKErrorTurnBasedTooManySessions: code = "too_many_matches"; break;
			case GKErrorMatchRequestInvalid: code = "invalid_request"; break;
		}
	}
	return AppleBridge::result(p_error, code);
}

void deliver(const Call &p_call, const Dictionary &p_result) {
	if (GameCenter *center = GameCenter::get_singleton()) {
		center->finish_call(p_call, p_result);
	}
}

void finish(const Call &p_call, const Dictionary &p_result) {
	callable_mp_static(&deliver).call_deferred(p_call, p_result);
}

Signal signal_for(const Call &p_call) {
	return Signal(p_call.ptr(), SNAME("completed"));
}

Signal fail(const Call &p_call, const String &p_code, const String &p_message) {
	finish(p_call, failure(p_code, p_message));
	return signal_for(p_call);
}

bool allowed(GameCenter *p_center, const Call &p_call) {
	if (!p_center->is_available()) {
		fail(p_call, "unavailable", "This build has no Game Center entitlement.");
	} else if (!p_center->is_authenticated()) {
		fail(p_call, "not_signed_in", "Call GameCenter.authenticate() first.");
	} else if (p_center->is_multiplayer_restricted()) {
		fail(p_call, "restricted", "Multiplayer is restricted for this player.");
	} else {
		return true;
	}
	return false;
}

Ref<Match> wrap(GKTurnBasedMatch *p_match, const Call &p_call) {
	Ref<Match> match;
	match.instantiate();
	match->native = memnew(Match::Native);
	match->native->match = p_match;
	match->native->player = p_call->player_id;
	match->native->generation = p_call->generation;
	return match;
}

using Done = void (^)(NSError *);
using Found = void (^)(GKTurnBasedMatch *, NSError *);

Done done(Call p_call) {
	return ^(NSError *error) {
		finish(p_call, result(error));
	};
}

Found found(Call p_call) {
	return ^(GKTurnBasedMatch *match, NSError *error) {
		dispatch_async(dispatch_get_main_queue(), ^{
			if (!GameCenter::get_singleton()) {
				return;
			}
			Dictionary reply = result(error);
			if (!error && match) {
				reply["match"] = wrap(match, p_call);
			} else if (!error) {
				reply = failure("not_found", "Game Center returned no match.");
			}
			deliver(p_call, reply);
		});
	};
}

int index_of(GKTurnBasedMatch *p_match, GKTurnBasedParticipant *p_player) {
	if (p_player && p_match.participants) {
		NSUInteger index = [p_match.participants indexOfObject:p_player];
		if (index != NSNotFound) {
			return (int)index;
		}
	}
	return -1;
}

Array replies(GKTurnBasedMatch *p_match, NSArray<GKTurnBasedExchangeReply *> *p_replies) {
	Array entries;
	for (GKTurnBasedExchangeReply *reply in p_replies) {
		Dictionary entry;
		entry["participant"] = index_of(p_match, reply.recipient);
		entry["message"] = game_center_string(reply.message);
		entry["data"] = AppleBridge::bytes(reply.data);
		entry["date"] = reply.replyDate.timeIntervalSince1970;
		entries.push_back(entry);
	}
	return entries;
}

Dictionary exchange(GKTurnBasedMatch *p_match, GKTurnBasedExchange *p_exchange) {
	Dictionary entry;
	entry["id"] = game_center_string(p_exchange.exchangeID);
	entry["sender"] = index_of(p_match, p_exchange.sender);
	entry["status"] = (int)p_exchange.status;
	entry["message"] = game_center_string(p_exchange.message);
	entry["data"] = AppleBridge::bytes(p_exchange.data);
	entry["sent"] = p_exchange.sendDate.timeIntervalSince1970;
	entry["timeout"] = p_exchange.timeoutDate.timeIntervalSince1970;
	entry["completed"] = p_exchange.completionDate.timeIntervalSince1970;
	PackedInt32Array recipients;
	for (GKTurnBasedParticipant *participant in p_exchange.recipients) {
		recipients.push_back(index_of(p_match, participant));
	}
	entry["recipients"] = recipients;
	entry["replies"] = replies(p_match, p_exchange.replies);
	return entry;
}

GKTurnBasedExchange *lookup(GKTurnBasedMatch *p_match, const String &p_id) {
	for (GKTurnBasedExchange *candidate in p_match.exchanges) {
		if (!p_id.is_empty() && game_center_string(candidate.exchangeID) == p_id) {
			return candidate;
		}
	}
	return nil;
}

NSArray<NSString *> *strings(const PackedStringArray &p_args) {
	NSMutableArray *args = [NSMutableArray array];
	for (const String &item : p_args) {
		[args addObject:game_center_ns_string(item)];
	}
	return args;
}

NSArray<GKTurnBasedParticipant *> *participants(GKTurnBasedMatch *p_match, const PackedInt32Array &p_indices) {
	NSMutableArray *players = [NSMutableArray array];
	for (int index : p_indices) {
		if (index < 0 || (NSUInteger)index >= p_match.participants.count || [players containsObject:p_match.participants[index]]) {
			return nil;
		}
		[players addObject:p_match.participants[index]];
	}
	return players.count ? players : nil;
}

bool valid_outcome(int p_outcome) {
	return (p_outcome >= Match::OUTCOME_QUIT && p_outcome <= Match::OUTCOME_FOURTH) || (p_outcome > 0 && (p_outcome & ~Match::OUTCOME_CUSTOM) == 0);
}

double turn_timeout(double p_timeout) {
	return p_timeout == -1 ? GKTurnTimeoutNone : p_timeout == 0 ? GKTurnTimeoutDefault : p_timeout;
}

} // namespace

GameCenterTurnBasedMatch::~GameCenterTurnBasedMatch() {
	if (native) {
		memdelete(native);
	}
}

String GameCenterTurnBasedMatch::get_match_id() const {
	return game_center_string(native->match.matchID);
}

Dictionary GameCenterTurnBasedMatch::get_details() const {
	Dictionary details;
	GameCenter *center = GameCenter::get_singleton();
	if (!center || center->get_generation() != native->generation || center->get_game_player_id() != native->player) {
		return details;
	}
	GKTurnBasedMatch *match = native->match;
	details["id"] = get_match_id();
	details["status"] = (int)match.status;
	details["message"] = game_center_string(match.message);
	details["created"] = match.creationDate.timeIntervalSince1970;
	details["current"] = index_of(match, match.currentParticipant);
	details["local"] = -1;
	details["data_limit"] = (int64_t)match.matchDataMaximumSize;
	details["exchange_data_limit"] = (int64_t)match.exchangeDataMaximumSize;
	details["exchange_count_limit"] = (int64_t)match.exchangeMaxInitiatedExchangesPerPlayer;
	Array players;
	for (GKTurnBasedParticipant *player in match.participants) {
		Dictionary entry;
		const String player_id = game_center_string(player.player.gamePlayerID);
		if (!player_id.is_empty() && player_id == native->player) {
			details["local"] = players.size();
		}
		entry["id"] = player_id;
		entry["name"] = game_center_string(player.player.displayName);
		entry["status"] = (int)player.status;
		entry["outcome"] = (int)player.matchOutcome;
		entry["last_turn"] = player.lastTurnDate.timeIntervalSince1970;
		entry["timeout"] = player.timeoutDate.timeIntervalSince1970;
		players.push_back(entry);
	}
	details["participants"] = players;
	Array exchanges;
	for (GKTurnBasedExchange *item in match.exchanges) {
		exchanges.push_back(exchange(match, item));
	}
	details["exchanges"] = exchanges;
	return details;
}

bool GameCenterTurnBasedMatch::begin(Call &r_call, bool p_turn_only, bool p_write) {
	GameCenter *center = GameCenter::get_singleton();
	r_call = center->begin_call();
	if (!allowed(center, r_call)) {
		return false;
	}
	if (native->player != r_call->player_id || native->generation != r_call->generation) {
		fail(r_call, "account_changed", "This match belongs to a previous Game Center session.");
	} else if (busy) {
		fail(r_call, "busy", "Wait for the current match request to finish.");
	} else if (invalidated) {
		fail(r_call, "stale_match", "Reload the match with GameCenter.load_turn_based_match().");
	} else if (p_turn_only && game_center_string(native->match.currentParticipant.player.gamePlayerID) != native->player) {
		fail(r_call, "invalid_turn", "Only the current participant can update the match.");
	} else {
		busy = true;
		r_call->connect(SNAME("completed"), callable_mp(this, &Match::completed).bind(p_write), CONNECT_ONE_SHOT);
		return true;
	}
	return false;
}

void GameCenterTurnBasedMatch::completed(const Dictionary &p_result, bool p_write) {
	busy = false;
	invalidated = p_write && bool(p_result["ok"]);
}

Signal GameCenterTurnBasedMatch::load_data() {
	Call call;
	if (!begin(call, false, false)) {
		return signal_for(call);
	}
	[native->match loadMatchDataWithCompletionHandler:^(NSData *data, NSError *error) {
		Dictionary reply = result(error);
		if (!error) {
			reply["data"] = AppleBridge::bytes(data);
		}
		finish(call, reply);
	}];
	return signal_for(call);
}

Signal GameCenterTurnBasedMatch::accept_invite() {
	Call call;
	if (begin(call)) {
		[native->match acceptInviteWithCompletionHandler:found(call)];
	}
	return signal_for(call);
}

Signal GameCenterTurnBasedMatch::decline_invite() {
	Call call;
	if (begin(call)) {
		[native->match declineInviteWithCompletionHandler:done(call)];
	}
	return signal_for(call);
}

Signal GameCenterTurnBasedMatch::rematch() {
	Call call;
	if (begin(call)) {
		[native->match rematchWithCompletionHandler:found(call)];
	}
	return signal_for(call);
}

Signal GameCenterTurnBasedMatch::remove() {
	Call call;
	if (begin(call)) {
		[native->match removeWithCompletionHandler:done(call)];
	}
	return signal_for(call);
}

Signal GameCenterTurnBasedMatch::save_turn(const PackedByteArray &p_data, const String &p_message) {
	Call call;
	if (!begin(call, true)) {
		return signal_for(call);
	}
	GKTurnBasedMatch *match = native->match;
	if ((NSUInteger)p_data.size() > match.matchDataMaximumSize) {
		return fail(call, "too_large", "Match data exceeds the Game Center limit.");
	}
	match.message = game_center_ns_string(p_message);
	[match saveCurrentTurnWithMatchData:AppleBridge::data(p_data) completionHandler:done(call)];
	return signal_for(call);
}

Signal GameCenterTurnBasedMatch::end_turn(const PackedByteArray &p_data, const PackedInt32Array &p_next, double p_timeout, const String &p_message) {
	Call call;
	if (!begin(call, true)) {
		return signal_for(call);
	}
	GKTurnBasedMatch *match = native->match;
	NSArray *next = participants(match, p_next);
	if (!next || !GameCenterRules::valid_timeout(p_timeout)) {
		return fail(call, "invalid_request", "Provide ordered participant indices and a valid timeout.");
	}
	if ((NSUInteger)p_data.size() > match.matchDataMaximumSize) {
		return fail(call, "too_large", "Match data exceeds the Game Center limit.");
	}
	match.message = game_center_ns_string(p_message);
	[match endTurnWithNextParticipants:next turnTimeout:turn_timeout(p_timeout) matchData:AppleBridge::data(p_data) completionHandler:done(call)];
	return signal_for(call);
}

Signal GameCenterTurnBasedMatch::end_match(const PackedByteArray &p_data, const PackedInt32Array &p_outcomes, const String &p_message) {
	Call call;
	if (!begin(call, true)) {
		return signal_for(call);
	}
	GKTurnBasedMatch *match = native->match;
	if ((NSUInteger)p_data.size() > match.matchDataMaximumSize) {
		return fail(call, "too_large", "Match data exceeds the Game Center limit.");
	}
	if ((NSUInteger)p_outcomes.size() != match.participants.count) {
		return fail(call, "invalid_request", "Provide an outcome for each participant.");
	}
	for (int outcome : p_outcomes) {
		if (!valid_outcome(outcome)) {
			return fail(call, "invalid_request", "Every participant needs a final outcome.");
		}
	}
	for (int i = 0; i < p_outcomes.size(); i++) {
		match.participants[i].matchOutcome = (GKTurnBasedMatchOutcome)p_outcomes[i];
	}
	match.message = game_center_ns_string(p_message);
	[match endMatchInTurnWithMatchData:AppleBridge::data(p_data) completionHandler:done(call)];
	return signal_for(call);
}

Signal GameCenterTurnBasedMatch::quit_in_turn(const PackedByteArray &p_data, const PackedInt32Array &p_next, double p_timeout, int p_outcome) {
	Call call;
	if (!begin(call, true)) {
		return signal_for(call);
	}
	GKTurnBasedMatch *match = native->match;
	NSArray *next = participants(match, p_next);
	if (!next || !GameCenterRules::valid_timeout(p_timeout) || !valid_outcome(p_outcome)) {
		return fail(call, "invalid_request", "Provide ordered participants, a valid timeout and a final outcome.");
	}
	if ((NSUInteger)p_data.size() > match.matchDataMaximumSize) {
		return fail(call, "too_large", "Match data exceeds the Game Center limit.");
	}
	[match participantQuitInTurnWithOutcome:(GKTurnBasedMatchOutcome)p_outcome nextParticipants:next turnTimeout:turn_timeout(p_timeout) matchData:AppleBridge::data(p_data) completionHandler:done(call)];
	return signal_for(call);
}

Signal GameCenterTurnBasedMatch::quit_out_of_turn(int p_outcome) {
	Call call;
	if (!begin(call)) {
		return signal_for(call);
	}
	if (!valid_outcome(p_outcome)) {
		return fail(call, "invalid_request", "Provide a final outcome.");
	}
	[native->match participantQuitOutOfTurnWithOutcome:(GKTurnBasedMatchOutcome)p_outcome withCompletionHandler:done(call)];
	return signal_for(call);
}

Signal GameCenterTurnBasedMatch::send_exchange(const PackedInt32Array &p_recipients, const PackedByteArray &p_data, const String &p_key, const PackedStringArray &p_arguments, double p_timeout) {
	Call call;
	if (!begin(call)) {
		return signal_for(call);
	}
	GKTurnBasedMatch *match = native->match;
	NSArray *players = participants(match, p_recipients);
	if (!players || !GameCenterRules::valid_timeout(p_timeout) || p_key.is_empty()) {
		return fail(call, "invalid_request", "Provide recipients, a timeout and a localisation key.");
	}
	if ((NSUInteger)p_data.size() > match.exchangeDataMaximumSize) {
		return fail(call, "too_large", "Exchange data exceeds the Game Center limit.");
	}
	double timeout = p_timeout == -1 ? GKExchangeTimeoutNone : p_timeout == 0 ? GKExchangeTimeoutDefault : p_timeout;
	[match sendExchangeToParticipants:players data:AppleBridge::data(p_data) localizableMessageKey:game_center_ns_string(p_key) arguments:strings(p_arguments) timeout:timeout completionHandler:^(GKTurnBasedExchange *item, NSError *error) {
		Dictionary reply = result(error);
		if (!error && item) {
			reply["exchange"] = exchange(match, item);
		} else if (!error) {
			reply = failure("not_found", "Game Center returned no exchange.");
		}
		finish(call, reply);
	}];
	return signal_for(call);
}

Signal GameCenterTurnBasedMatch::reply_to_exchange(const String &p_exchange, const PackedByteArray &p_data, const String &p_key, const PackedStringArray &p_arguments) {
	Call call;
	if (!begin(call)) {
		return signal_for(call);
	}
	GKTurnBasedExchange *item = lookup(native->match, p_exchange);
	if (!item || p_key.is_empty()) {
		return fail(call, "invalid_request", "Provide an existing exchange ID and localisation key.");
	}
	if ((NSUInteger)p_data.size() > native->match.exchangeDataMaximumSize) {
		return fail(call, "too_large", "Exchange data exceeds the Game Center limit.");
	}
	[item replyWithLocalizableMessageKey:game_center_ns_string(p_key) arguments:strings(p_arguments) data:AppleBridge::data(p_data) completionHandler:done(call)];
	return signal_for(call);
}

Signal GameCenterTurnBasedMatch::cancel_exchange(const String &p_exchange, const String &p_key, const PackedStringArray &p_arguments) {
	Call call;
	if (!begin(call)) {
		return signal_for(call);
	}
	GKTurnBasedExchange *item = lookup(native->match, p_exchange);
	if (!item || p_key.is_empty()) {
		return fail(call, "invalid_request", "Provide an existing exchange ID and localisation key.");
	}
	[item cancelWithLocalizableMessageKey:game_center_ns_string(p_key) arguments:strings(p_arguments) completionHandler:done(call)];
	return signal_for(call);
}

Signal GameCenterTurnBasedMatch::resolve_exchanges(const PackedByteArray &p_data, const PackedStringArray &p_exchanges) {
	Call call;
	if (!begin(call, true)) {
		return signal_for(call);
	}
	GKTurnBasedMatch *match = native->match;
	if ((NSUInteger)p_data.size() > match.matchDataMaximumSize) {
		return fail(call, "too_large", "Match data exceeds the Game Center limit.");
	}
	if (p_exchanges.is_empty()) {
		return fail(call, "invalid_request", "Supply at least one completed exchange.");
	}
	NSMutableArray *resolved = [NSMutableArray array];
	for (const String &key : p_exchanges) {
		GKTurnBasedExchange *item = lookup(match, key);
		if (!item || item.status != GKTurnBasedExchangeStatusComplete || [resolved containsObject:item]) {
			return fail(call, "invalid_request", "Resolve each completed exchange once.");
		}
		[resolved addObject:item];
	}
	[match saveMergedMatchData:AppleBridge::data(p_data) withResolvedExchanges:resolved completionHandler:done(call)];
	return signal_for(call);
}

@interface PurrTurnListener : NSObject <GKLocalPlayerListener, GKTurnBasedMatchmakerViewControllerDelegate>
@property(nonatomic) uint64_t generation;
@property(nonatomic, strong) GKTurnBasedMatchmakerViewController *picker;
@property(nonatomic, strong) NSDictionary<NSString *, GKPlayer *> *requestedPlayers;
- (void)closePicker;
@end

namespace {
PurrTurnListener *turn_listener = nil;
}

@implementation PurrTurnListener

- (void)closePicker {
	if (self.picker) {
		self.picker.turnBasedMatchmakerDelegate = nil;
		game_center_dismiss(self.picker);
		self.picker = nil;
	}
}

- (void)post:(GameCenter::TurnEvent)type match:(GKTurnBasedMatch *)match item:(GKTurnBasedExchange *)item active:(BOOL)active {
	dispatch_async(dispatch_get_main_queue(), ^{
		if (self != turn_listener) {
			return;
		}
		GameCenter::TurnEvent kind = type;
		// GameKit uses this same callback for a picker selection in a running game
		// and for background updates. didBecomeActive only identifies a launch.
		const bool picker_open = self.picker != nil;
		if (type == GameCenter::TURN_RECEIVED) {
			if (picker_open) {
				[self closePicker];
			}
			for (GKTurnBasedParticipant *player in match.participants) {
				if (player.status == GKTurnBasedParticipantStatusInvited && [player.player.gamePlayerID isEqualToString:GKLocalPlayer.local.gamePlayerID]) {
					kind = GameCenter::TURN_INVITED;
				}
			}
		}
		Dictionary event;
		event["type"] = (int)kind;
		event["match_id"] = game_center_string(match.matchID);
		event["active"] = bool(active);
		event["picker_open"] = picker_open;
		if (item) {
			event["exchange_id"] = game_center_string(item.exchangeID);
		}
		GameCenter::get_singleton()->receive_turn_event(event, self.generation);
	});
}

- (void)player:(GKPlayer *)player receivedTurnEventForMatch:(GKTurnBasedMatch *)match didBecomeActive:(BOOL)active {
	[self post:GameCenter::TURN_RECEIVED match:match item:nil active:active];
}

- (void)player:(GKPlayer *)player matchEnded:(GKTurnBasedMatch *)match {
	[self post:GameCenter::TURN_MATCH_ENDED match:match item:nil active:NO];
}

- (void)player:(GKPlayer *)player wantsToQuitMatch:(GKTurnBasedMatch *)match {
	[self post:GameCenter::TURN_QUIT_REQUESTED match:match item:nil active:NO];
}

- (void)player:(GKPlayer *)player receivedExchangeRequest:(GKTurnBasedExchange *)item forMatch:(GKTurnBasedMatch *)match {
	[self post:GameCenter::TURN_EXCHANGE_RECEIVED match:match item:item active:NO];
}

- (void)player:(GKPlayer *)player receivedExchangeCancellation:(GKTurnBasedExchange *)item forMatch:(GKTurnBasedMatch *)match {
	[self post:GameCenter::TURN_EXCHANGE_CANCELLED match:match item:item active:NO];
}

- (void)player:(GKPlayer *)player receivedExchangeReplies:(NSArray<GKTurnBasedExchangeReply *> *)replies forCompletedExchange:(GKTurnBasedExchange *)item forMatch:(GKTurnBasedMatch *)match {
	[self post:GameCenter::TURN_EXCHANGE_REPLIES match:match item:item active:NO];
}

- (void)player:(GKPlayer *)player didRequestMatchWithOtherPlayers:(NSArray<GKPlayer *> *)players {
	dispatch_async(dispatch_get_main_queue(), ^{
		if (self != turn_listener) {
			return;
		}
		NSMutableDictionary *requested = [NSMutableDictionary dictionary];
		PackedStringArray ids;
		for (GKPlayer *recipient in players) {
			requested[recipient.gamePlayerID] = recipient;
			ids.push_back(game_center_string(recipient.gamePlayerID));
		}
		self.requestedPlayers = requested;
		Dictionary event;
		event["type"] = (int)GameCenter::TURN_PLAYERS_REQUESTED;
		event["recipients"] = ids;
		GameCenter::get_singleton()->receive_turn_event(event, self.generation);
	});
}

- (void)turnBasedMatchmakerViewControllerWasCancelled:(GKTurnBasedMatchmakerViewController *)controller {
	if (self == turn_listener && controller == self.picker) {
		GameCenter::get_singleton()->cancel_turn_based_matchmaker();
	}
}

- (void)turnBasedMatchmakerViewController:(GKTurnBasedMatchmakerViewController *)controller didFailWithError:(NSError *)error {
	if (self == turn_listener && controller == self.picker) {
		[self closePicker];
		Dictionary event = result(error);
		event["type"] = (int)GameCenter::TURN_PICKER_FAILED;
		GameCenter::get_singleton()->receive_turn_event(event, self.generation);
	}
}
@end

void GameCenter::reset_turn_listener(bool p_start) {
	if (turn_listener) {
		[GKLocalPlayer.local unregisterListener:turn_listener];
		[turn_listener closePicker];
		turn_listener = nil;
	}
	turn_events.clear();
	if (p_start) {
		turn_listener = [PurrTurnListener new];
		turn_listener.generation = generation;
		[GKLocalPlayer.local registerListener:turn_listener];
	}
}

void GameCenter::receive_turn_event(const Dictionary &p_event, uint64_t p_generation) {
	if (generation != p_generation || current_player != get_game_player_id()) {
		return;
	}
	// Events are refresh hints. Identical pending hints require only one fetch.
	if (!turn_events.has(p_event)) {
		turn_events.push_back(p_event);
		emit_signal(SNAME("turn_based_events_pending"));
	}
}

Array GameCenter::take_turn_based_events() {
	Array events = turn_events;
	turn_events = Array();
	return current_player == get_game_player_id() ? events : Array();
}

int GameCenter::get_turn_based_player_limit() const {
	return (int)[GKMatchRequest maxPlayersAllowedForMatchOfType:GKMatchTypeTurnBased];
}

namespace {
GKMatchRequest *request(int p_min, int p_max, const Dictionary &p_options) {
	GameCenter *center = GameCenter::get_singleton();
	for (const Variant &key : p_options.keys()) {
		if (key.get_type() != Variant::STRING && key.get_type() != Variant::STRING_NAME) {
			return nil;
		}
		const String name = key;
		const Variant::Type type = p_options[key].get_type();
		if (name == "player_group" || name == "player_attributes" || name == "default_players" || name == "mode") {
			if (type != Variant::INT) {
				return nil;
			}
		} else if (name == "show_existing") {
			if (type != Variant::BOOL) {
				return nil;
			}
		} else if (name != "recipients") {
			return nil;
		}
	}
	const int64_t group = p_options.get("player_group", 0);
	const int64_t attributes = p_options.get("player_attributes", 0);
	const int64_t count = p_options.get("default_players", p_min);
	if (!GameCenterRules::valid_request(p_min, p_max, center->get_turn_based_player_limit(), group, attributes) || count < p_min || count > p_max) {
		return nil;
	}
	GKMatchRequest *match_request = [GKMatchRequest new];
	match_request.minPlayers = p_min;
	match_request.maxPlayers = p_max;
	match_request.defaultNumberOfPlayers = count;
	match_request.playerGroup = group;
	match_request.playerAttributes = (uint32_t)attributes;
	if (p_options.has("recipients")) {
		if (p_options["recipients"].get_type() != Variant::PACKED_STRING_ARRAY) {
			return nil;
		}
		PackedStringArray ids = p_options["recipients"];
		if (ids.is_empty() || ids.size() >= p_max) {
			return nil;
		}
		NSMutableArray *players = [NSMutableArray array];
		for (const String &player_id : ids) {
			GKPlayer *player = game_center_friend(player_id) ?: turn_listener.requestedPlayers[game_center_ns_string(player_id)];
			if (!player || [players containsObject:player]) {
				return nil;
			}
			[players addObject:player];
		}
		match_request.recipients = players;
	}
	return match_request;
}
} // namespace

Signal GameCenter::find_turn_based_match(int p_min_players, int p_max_players, const Dictionary &p_options) {
	const Call call = begin_call();
	if (allowed(this, call)) {
		if (p_options.has("mode") || p_options.has("show_existing")) {
			return fail(call, "invalid_request", "Picker options require GameCenter.show_turn_based_matchmaker().");
		}
		GKMatchRequest *match_request = request(p_min_players, p_max_players, p_options);
		if (!match_request) {
			return fail(call, "invalid_request", "Check player counts, attributes and recipient IDs.");
		}
		[GKTurnBasedMatch findMatchForRequest:match_request withCompletionHandler:found(call)];
	}
	return signal_for(call);
}

Error GameCenter::show_turn_based_matchmaker(int p_min_players, int p_max_players, const Dictionary &p_options) {
	if (!turn_listener || is_multiplayer_restricted()) {
		return ERR_UNAUTHORIZED;
	}
	if (turn_listener.picker) {
		return ERR_BUSY;
	}
	GKMatchRequest *match_request = request(p_min_players, p_max_players, p_options);
	if (!match_request) {
		return ERR_INVALID_PARAMETER;
	}
	GKTurnBasedMatchmakerViewController *picker = [[GKTurnBasedMatchmakerViewController alloc] initWithMatchRequest:match_request];
	if (!picker) {
		return ERR_CANT_CREATE;
	}
	const int64_t mode = p_options.get("mode", MATCHMAKING_DEFAULT);
	if (mode < MATCHMAKING_DEFAULT || mode > MATCHMAKING_INVITE) {
		return ERR_INVALID_PARAMETER;
	}
	const Error configured = game_center_set_matchmaking_mode(picker, (int)mode);
	if (configured != OK) {
		return configured;
	}
	picker.showExistingMatches = bool(p_options.get("show_existing", true));
	picker.turnBasedMatchmakerDelegate = turn_listener;
	const Error error = game_center_present(picker);
	if (error == OK) {
		turn_listener.picker = picker;
	}
	return error;
}

Error GameCenter::cancel_turn_based_matchmaker() {
	if (!turn_listener.picker) {
		return ERR_DOES_NOT_EXIST;
	}
	[turn_listener closePicker];
	Dictionary event = failure("cancelled", "The Game Center matchmaker was dismissed.");
	event["type"] = (int)TURN_PICKER_CANCELLED;
	receive_turn_event(event, generation);
	return OK;
}

Signal GameCenter::get_turn_based_matches() {
	const Call call = begin_call();
	if (allowed(this, call)) {
		[GKTurnBasedMatch loadMatchesWithCompletionHandler:^(NSArray<GKTurnBasedMatch *> *matches, NSError *error) {
			dispatch_async(dispatch_get_main_queue(), ^{
				if (!GameCenter::get_singleton()) {
					return;
				}
				Dictionary reply = result(error);
				if (!error) {
					Array list;
					for (GKTurnBasedMatch *match in matches) {
						list.push_back(wrap(match, call));
					}
					reply["matches"] = list;
				}
				deliver(call, reply);
			});
		}];
	}
	return signal_for(call);
}

Signal GameCenter::load_turn_based_match(const String &p_match_id) {
	const Call call = begin_call();
	if (allowed(this, call)) {
		if (p_match_id.is_empty()) {
			return fail(call, "invalid_request", "Provide a match ID.");
		}
		[GKTurnBasedMatch loadMatchWithID:game_center_ns_string(p_match_id) withCompletionHandler:found(call)];
	}
	return signal_for(call);
}

void GameCenter::bind_turn_methods() {
	ClassDB::bind_method(D_METHOD("get_turn_based_player_limit"), &GameCenter::get_turn_based_player_limit);
	ClassDB::bind_method(D_METHOD("find_turn_based_match", "min_players", "max_players", "options"), &GameCenter::find_turn_based_match, DEFVAL(Dictionary()));
	ClassDB::bind_method(D_METHOD("show_turn_based_matchmaker", "min_players", "max_players", "options"), &GameCenter::show_turn_based_matchmaker, DEFVAL(Dictionary()));
	ClassDB::bind_method(D_METHOD("cancel_turn_based_matchmaker"), &GameCenter::cancel_turn_based_matchmaker);
	ClassDB::bind_method(D_METHOD("get_turn_based_matches"), &GameCenter::get_turn_based_matches);
	ClassDB::bind_method(D_METHOD("load_turn_based_match", "match_id"), &GameCenter::load_turn_based_match);
	ClassDB::bind_method(D_METHOD("take_turn_based_events"), &GameCenter::take_turn_based_events);
	ADD_SIGNAL(MethodInfo("turn_based_events_pending"));

	BIND_ENUM_CONSTANT(TURN_RECEIVED);
	BIND_ENUM_CONSTANT(TURN_INVITED);
	BIND_ENUM_CONSTANT(TURN_MATCH_ENDED);
	BIND_ENUM_CONSTANT(TURN_QUIT_REQUESTED);
	BIND_ENUM_CONSTANT(TURN_EXCHANGE_RECEIVED);
	BIND_ENUM_CONSTANT(TURN_EXCHANGE_REPLIES);
	BIND_ENUM_CONSTANT(TURN_EXCHANGE_CANCELLED);
	BIND_ENUM_CONSTANT(TURN_PLAYERS_REQUESTED);
	BIND_ENUM_CONSTANT(TURN_PICKER_CANCELLED);
	BIND_ENUM_CONSTANT(TURN_PICKER_FAILED);
}

void GameCenterTurnBasedMatch::_bind_methods() {
	ClassDB::bind_method(D_METHOD("get_match_id"), &GameCenterTurnBasedMatch::get_match_id);
	ClassDB::bind_method(D_METHOD("get_details"), &GameCenterTurnBasedMatch::get_details);
	ClassDB::bind_method(D_METHOD("load_data"), &GameCenterTurnBasedMatch::load_data);
	ClassDB::bind_method(D_METHOD("accept_invite"), &GameCenterTurnBasedMatch::accept_invite);
	ClassDB::bind_method(D_METHOD("decline_invite"), &GameCenterTurnBasedMatch::decline_invite);
	ClassDB::bind_method(D_METHOD("remove"), &GameCenterTurnBasedMatch::remove);
	ClassDB::bind_method(D_METHOD("rematch"), &GameCenterTurnBasedMatch::rematch);
	ClassDB::bind_method(D_METHOD("save_turn", "data", "message"), &GameCenterTurnBasedMatch::save_turn, DEFVAL(String()));
	ClassDB::bind_method(D_METHOD("end_turn", "data", "next", "timeout", "message"), &GameCenterTurnBasedMatch::end_turn, DEFVAL(0.0), DEFVAL(String()));
	ClassDB::bind_method(D_METHOD("end_match", "data", "outcomes", "message"), &GameCenterTurnBasedMatch::end_match, DEFVAL(String()));
	ClassDB::bind_method(D_METHOD("quit_in_turn", "data", "next", "timeout", "outcome"), &GameCenterTurnBasedMatch::quit_in_turn, DEFVAL(0.0), DEFVAL(1));
	ClassDB::bind_method(D_METHOD("quit_out_of_turn", "outcome"), &GameCenterTurnBasedMatch::quit_out_of_turn, DEFVAL(1));
	ClassDB::bind_method(D_METHOD("send_exchange", "recipients", "data", "key", "arguments", "timeout"), &GameCenterTurnBasedMatch::send_exchange, DEFVAL(PackedStringArray()), DEFVAL(0.0));
	ClassDB::bind_method(D_METHOD("reply_to_exchange", "exchange", "data", "key", "arguments"), &GameCenterTurnBasedMatch::reply_to_exchange, DEFVAL(PackedStringArray()));
	ClassDB::bind_method(D_METHOD("cancel_exchange", "exchange", "key", "arguments"), &GameCenterTurnBasedMatch::cancel_exchange, DEFVAL(PackedStringArray()));
	ClassDB::bind_method(D_METHOD("resolve_exchanges", "data", "exchanges"), &GameCenterTurnBasedMatch::resolve_exchanges);

	BIND_ENUM_CONSTANT(MATCH_UNKNOWN);
	BIND_ENUM_CONSTANT(MATCH_OPEN);
	BIND_ENUM_CONSTANT(MATCH_ENDED);
	BIND_ENUM_CONSTANT(MATCH_MATCHING);

	BIND_ENUM_CONSTANT(PARTICIPANT_UNKNOWN);
	BIND_ENUM_CONSTANT(PARTICIPANT_INVITED);
	BIND_ENUM_CONSTANT(PARTICIPANT_DECLINED);
	BIND_ENUM_CONSTANT(PARTICIPANT_MATCHING);
	BIND_ENUM_CONSTANT(PARTICIPANT_ACTIVE);
	BIND_ENUM_CONSTANT(PARTICIPANT_DONE);

	BIND_ENUM_CONSTANT(OUTCOME_NONE);
	BIND_ENUM_CONSTANT(OUTCOME_QUIT);
	BIND_ENUM_CONSTANT(OUTCOME_WON);
	BIND_ENUM_CONSTANT(OUTCOME_LOST);
	BIND_ENUM_CONSTANT(OUTCOME_TIED);
	BIND_ENUM_CONSTANT(OUTCOME_TIME_EXPIRED);
	BIND_ENUM_CONSTANT(OUTCOME_FIRST);
	BIND_ENUM_CONSTANT(OUTCOME_SECOND);
	BIND_ENUM_CONSTANT(OUTCOME_THIRD);
	BIND_ENUM_CONSTANT(OUTCOME_FOURTH);
	BIND_ENUM_CONSTANT(OUTCOME_CUSTOM);

	BIND_ENUM_CONSTANT(EXCHANGE_UNKNOWN);
	BIND_ENUM_CONSTANT(EXCHANGE_ACTIVE);
	BIND_ENUM_CONSTANT(EXCHANGE_COMPLETE);
	BIND_ENUM_CONSTANT(EXCHANGE_RESOLVED);
	BIND_ENUM_CONSTANT(EXCHANGE_CANCELLED);
}
