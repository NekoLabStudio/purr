#pragma once

// LocalPlayers: everyone playing on this device: player 1 (the signed-in account) and any guests,
// with the guests and local profiles this device remembers.

#include "local_player.h"

#include "core/object/object.h"

class LocalPlayers : public Object {
	GDCLASS(LocalPlayers, Object);

	static LocalPlayers *singleton;

protected:
	static void _bind_methods();

public:
	static LocalPlayers *get_singleton() { return singleton; }

	Ref<LocalPlayer> get_player() const;
	Array get_players() const;
	Array get_archived() const;
	Array get_remembered() const;
	Ref<LocalPlayer> add_guest(const Ref<LocalPlayer> &p_remembered = Ref<LocalPlayer>());
	void resolve_profile_conflict(const String &p_id, bool p_keep);
	void remove_guest(const Ref<LocalPlayer> &p_guest);

	LocalPlayers();
	~LocalPlayers();
};
