#include "../invitation.h"
#include <cassert>

int main() {
	using namespace NearbyInvitation;
	Request frame;
	assert(encode(frame, "chess", "Guest"));
	assert(accepts(frame, "chess"));
	assert(!accepts(frame, "checkers"));
	frame[0]++;
	assert(!accepts(frame, "chess"));
	frame[0]--;
	frame[2] = 255;
	assert(!accepts(frame, "chess"));
	frame[2] = 3;
	frame[3 + GAME_MAX + 1] = 0;
	assert(!accepts(frame, "chess"));
	assert(!encode(frame, "ABCDEFGHIJKLMNOPQ", "Guest"));
	assert(!encode(frame, "chess", ""));
	assert(!encode(frame, "chess", "01234567890123456789012345678901234567890"));
	Reply reply = { VERSION, 1, 0x12, 0x34 };
	assert(port(reply) == 0x1234);
	reply[1] = 0;
	assert(!port(reply));
	reply[1] = 1;
	reply[0]++;
	assert(!port(reply));
}
