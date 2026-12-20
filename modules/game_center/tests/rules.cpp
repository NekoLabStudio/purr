#include "../game_center_rules.h"

#include <cassert>
#include <limits>
#include <map>
#include <set>

struct Peer {
	bool accepts_request(uint64_t request) const { return request == 2; }
	bool owns_match(int match) const { return match == 42; }
};

// The subset of List<Packet> exercised by disconnects.
struct Queue {
	struct Entry {
		int from;
		Entry *following = nullptr;
		Entry *next() { return following; }
		const Entry &get() const { return *this; }
	};
	Entry *head;
	Entry *front() { return head; }
	void erase(Entry *entry) {
		Entry **link = &head;
		while (*link != entry) {
			link = &(*link)->following;
		}
		*link = entry->following;
	}
};

int main() {
	using namespace GameCenterRules;
	assert(match_reply(false, 1, 1, true) == MatchReply::DELIVER);
	assert(match_reply(false, 1, 1, false) == MatchReply::UNAUTHORIZED);
	assert(match_reply(true, 1, 1, false) == MatchReply::IGNORE);
	assert(match_reply(false, 2, 1, false) == MatchReply::IGNORE);
	Peer peer;
	int disconnected = 0;
	auto disconnect = [&]() { ++disconnected; };
	assert(accept_match(&peer, 2, 42, disconnect));
	assert(!accept_match(&peer, 1, 42, disconnect));
	assert(!accept_match(&peer, 0, 42, disconnect));
	assert(!accept_match(&peer, 1, 0, disconnect));
	assert(disconnected == 0);
	assert(!accept_match(&peer, 1, 43, disconnect));
	assert(!accept_match(static_cast<Peer *>(nullptr), 2, 44, disconnect));
	assert(disconnected == 2);

	std::map<int, std::map<int, uint32_t>> sequences{ { 7, { { 0, 90 }, { 2, 100 } } }, { 8, { { 1, 20 } } } };
	Queue::Entry last{ 7 }, other{ 8, &last }, first{ 7, &other }, ready_packet{ 7 };
	Queue arriving{ &first }, ready{ &ready_packet };
	forget_player(sequences, arriving, ready, 7);
	assert(!sequences.count(7) && sequences.at(8).at(1) == 20);
	assert(arriving.front() == &other && !other.next() && !ready.front());
	int host = 7;
	int reported = 0;
	for (int replacement : { 8, 0 }) {
		host = 7;
		reported = 0;
		notify_disconnect(host == 7 ? 1 : 77, [&]() { host = replacement; }, [&](int id) {
			assert(host == replacement);
			reported = id;
		});
		assert(reported == 1);
	}
	notify_disconnect(0, [&]() { reported = 0; }, [](int) { assert(false); });
	assert(reported == 0);
	std::set<int> pending{ 1, 2, 3 };
	int announced = 0;
	announce(pending, [&](int player) {
		assert(!pending.count(player)); // Immediately addressable by the welcome packet.
		++announced;
		pending.erase(2);
		pending.insert(4);
	}, []() { return true; });
	assert(announced == 2 && pending == std::set<int>{ 4 });
	pending.insert(5);
	announce(pending, [&](int) {
		++announced;
		pending.clear();
	}, [&]() { return !pending.empty(); });
	assert(announced == 3);
	const double nan = std::numeric_limits<double>::quiet_NaN();
	const double infinity = std::numeric_limits<double>::infinity();

	assert(valid_percent(0) && valid_percent(100));
	assert(!valid_percent(nan) && !valid_percent(infinity));
	assert(!valid_percent(-0.1) && !valid_percent(100.1));
	assert(should_report(75.5, 75));
	assert(should_report(100, 99.99));
	assert(!should_report(0, 0));
	assert(!should_report(100, 100));
	assert(!should_report(50, 80));
	assert(!should_report(101, 80));
	assert(!should_report(75, nan));

	assert(valid_timeout(-1) && valid_timeout(0) && valid_timeout(0.5));
	assert(!valid_timeout(-0.5) && !valid_timeout(-2));
	assert(!valid_timeout(infinity) && !valid_timeout(nan));

	assert(valid_request(2, 4, 4, 0, UINT32_MAX));
	assert(valid_request(2, 2, 4, 8, 0));
	assert(!valid_request(1, 2, 4, 0, 0));
	assert(!valid_request(4, 3, 4, 0, 0));
	assert(!valid_request(2, 5, 4, 0, 0));
	assert(!valid_request(2, 3, 4, -1, 0));
	assert(!valid_request(2, 3, 4, 0, -1));
	assert(!valid_request(2, 3, 4, 0, INT64_C(4294967296)));
}
