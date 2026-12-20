#pragma once

#include <cmath>
#include <cstdint>
#include <initializer_list>

namespace GameCenterRules {
inline bool valid_percent(double p_value) {
	return std::isfinite(p_value) && p_value >= 0 && p_value <= 100;
}

inline bool should_report(double p_local, double p_remote) {
	return valid_percent(p_local) && p_local > p_remote;
}

inline bool valid_timeout(double p_timeout) {
	return std::isfinite(p_timeout) && (p_timeout == -1 || p_timeout >= 0);
}

inline bool valid_request(int p_min, int p_max, int p_limit, int64_t p_group, int64_t p_attributes) {
	return p_min >= 2 && p_min <= p_max && p_max <= p_limit && p_group >= 0 && p_attributes >= 0 && p_attributes <= UINT32_MAX;
}

enum class MatchReply { IGNORE, UNAUTHORIZED, DELIVER };

inline MatchReply match_reply(bool p_closed, uint64_t p_current, uint64_t p_request, bool p_authorized) {
	if (p_closed || p_current != p_request) {
		return MatchReply::IGNORE;
	}
	return p_authorized ? MatchReply::DELIVER : MatchReply::UNAUTHORIZED;
}

// The add-players picker can return the very match the game is still using.
template <typename Peer, typename Match, typename Disconnect>
bool accept_match(Peer *p_peer, uint64_t p_request, Match p_match, Disconnect p_disconnect) {
	if (p_peer && p_request && p_peer->accepts_request(p_request)) {
		return true;
	}
	if (p_match && (!p_peer || !p_peer->owns_match(p_match))) {
		p_disconnect();
	}
	return false;
}

// A returning player can restart their sequence numbers on every channel.
template <typename Sequences, typename Queue, typename Player>
void forget_player(Sequences &r_sequences, Queue &r_arriving, Queue &r_ready, const Player &p_player) {
	r_sequences.erase(p_player);
	for (Queue *queue : { &r_arriving, &r_ready }) {
		for (auto *entry = queue->front(); entry;) {
			auto *next = entry->next();
			if (entry->get().from == p_player) {
				queue->erase(entry);
			}
			entry = next;
		}
	}
}

// The player callback can close the match or elect a new host. Report the
// peer ID that was announced, before either action changes the mapping.
template <typename NotifyPlayer, typename NotifyPeer>
void notify_disconnect(int p_peer_id, NotifyPlayer p_player, NotifyPeer p_peer) {
	p_player();
	if (p_peer_id != 0) {
		p_peer(p_peer_id);
	}
}

// Use a snapshot because callbacks can remove other players or close the peer.
// Players queued by a callback belong to the next poll.
template <typename Players, typename Notify, typename Active>
void announce(Players &r_pending, Notify p_notify, Active p_active) {
	const Players batch(r_pending);
	for (const auto &player : batch) {
		if (!p_active()) {
			break;
		}
		if (r_pending.erase(player)) {
			p_notify(player);
		}
	}
}
} // namespace GameCenterRules
