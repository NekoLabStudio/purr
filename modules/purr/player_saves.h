#pragma once

#include "core/object/class_db.h"
#include "core/object/ref_counted.h"

class PlayerSaves : public RefCounted {
	GDCLASS(PlayerSaves, RefCounted);
	friend class Purr;

public:
	enum Backend {
		BACKEND_LOCAL,
		BACKEND_STEAM,
		BACKEND_ICLOUD,
		BACKEND_PLAY_GAMES,
		BACKEND_PLAYFAB,
	};

private:
	String prefix;
	uint64_t generation = 0;
	bool current() const;

protected:
	static void _bind_methods();

public:
	static bool is_valid_slot(const String &p_slot);
	Dictionary get_device_import(const String &p_id, const String &p_source) const;
	bool record_device_import(const String &p_id, const String &p_source, const String &p_revision, bool p_claim);
	Backend get_backend() const;
	PackedStringArray get_slots() const;
	bool remove(const String &p_slot);
	Dictionary get_slot_info(const String &p_slot) const;
	bool save(const String &p_slot, const Variant &p_data, const Dictionary &p_summary);
	Variant load(const String &p_slot) const;
	bool has(const String &p_slot) const;
	Dictionary get_summary(const String &p_slot) const;

	// Brings this device and the backend in line: newer saves come down, unsynced ones go up.
	void sync();
	// After a conflict: keep this device's save (uploading it over the other) or the other one.
	void resolve_conflict(const String &p_slot, bool p_keep_local);
};

VARIANT_ENUM_CAST(PlayerSaves::Backend);
