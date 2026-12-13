#pragma once

#include "player_saves.h"

class LocalPlayer : public RefCounted {
	GDCLASS(LocalPlayer, RefCounted);
	friend class Purr;

public:
	enum Kind {
		KIND_PLAYER,
		KIND_GUEST,
		KIND_LOCAL_PROFILE,
	};

private:
	Kind kind = KIND_GUEST;
	String player_name = "Guest";
	String profile_id;
	bool archived = false;
	Ref<PlayerSaves> saves;

protected:
	static void _bind_methods();

public:
	Kind get_kind() const { return kind; }
	String get_player_name() const { return player_name; }
	String get_profile_id() const { return profile_id; }
	bool is_archived() const { return archived; }
	Ref<PlayerSaves> get_saves() const { return saves; }
	void set_player_name(const String &p_name);
	void remember(const String &p_name);
	void archive();
	void restore();
};

VARIANT_ENUM_CAST(LocalPlayer::Kind);
