#pragma once

#include "player_saves.h"

#include "core/object/object.h"

class Saves : public Object {
	GDCLASS(Saves, Object);

	static Saves *singleton;
	Ref<PlayerSaves> player_saves() const;

protected:
	static void _bind_methods();

public:
	static Saves *get_singleton() { return singleton; }

	Dictionary read_device_slot(const String &p_slot, bool p_signed_out) const;
	bool remove(const String &p_slot);
	Dictionary get_slot_info(const String &p_slot) const;
	bool save(const String &p_slot, const Variant &p_data, const Dictionary &p_summary = Dictionary());
	Variant load(const String &p_slot) const;
	bool has(const String &p_slot) const;
	PackedStringArray get_slots() const;
	Dictionary get_summary(const String &p_slot) const;
	void resolve_conflict(const String &p_slot, bool p_keep_local);
	void sync();
	Dictionary get_sync_status() const;
	bool is_ready() const;
	bool has_pending_uploads() const;
	PlayerSaves::Backend get_backend() const;

	Saves();
	~Saves();
};
