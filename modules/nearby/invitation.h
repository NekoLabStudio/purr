#pragma once

// A fixed-size handshake bounds both reads. The host only discloses the ENet
// port and a fresh one-use ticket after the player accepts. This is a transport
// for local invitations, not a secure channel or proof of player identity.
#include <array>
#include <cstdint>
#include <cstring>

namespace NearbyInvitation {

constexpr uint8_t VERSION = 1;
constexpr size_t GAME_MAX = 16;
constexpr size_t PLAYER_LIMIT = 40;
constexpr size_t TICKET_SIZE = 16;
using Request = std::array<uint8_t, 3 + GAME_MAX + PLAYER_LIMIT>;
using Reply = std::array<uint8_t, 4 + TICKET_SIZE>;

inline bool encode(Request &r_frame, const char *p_game, const char *p_player) {
	const size_t game = strlen(p_game);
	const size_t name = strlen(p_player);
	if (game == 0 || game > GAME_MAX || name == 0 || name > PLAYER_LIMIT) {
		return false;
	}
	r_frame.fill(0);
	r_frame[0] = VERSION;
	r_frame[1] = (uint8_t)game;
	r_frame[2] = (uint8_t)name;
	memcpy(r_frame.data() + 3, p_game, game);
	memcpy(r_frame.data() + 3 + GAME_MAX, p_player, name);
	return true;
}

inline bool accepts(const Request &p_frame, const char *p_game) {
	return p_frame[0] == VERSION && p_frame[1] > 0 && p_frame[1] <= GAME_MAX && p_frame[1] == strlen(p_game) &&
			memcmp(p_frame.data() + 3, p_game, p_frame[1]) == 0 && p_frame[2] > 0 && p_frame[2] <= PLAYER_LIMIT &&
			!memchr(p_frame.data() + 3 + GAME_MAX, 0, p_frame[2]);
}

inline uint16_t port(const Reply &p_frame) {
	return (p_frame[0] == VERSION && p_frame[1] == 1) ? uint16_t(p_frame[2] << 8 | p_frame[3]) : 0;
}
} // namespace NearbyInvitation
