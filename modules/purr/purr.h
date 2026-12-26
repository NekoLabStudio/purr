#pragma once

#include "local_player.h"
#include "purr_save_store.h"
#include "save_retry.h"

#include "core/templates/hash_map.h"

// One sync pass covers the primary player, profile records and every profile's slots.
// Local paths are account-specific. Remote names are relative to the platform's private store.
class Purr : public Object {
	GDCLASS(Purr, Object);

	static Purr *singleton;
	PurrSaveStore store;
	String account;
	String provider;
	String offline_play_account;
	uint64_t generation = 0;
	bool switching_account = false;
	bool authenticating = false;
	bool busy = false;
	bool again = false;
	bool failed = false;
	bool restored = false;
	int pending = 0;
	String last_error;
	SaveRetry retry;
	void record_failure(const Dictionary &p_result);
	Ref<LocalPlayer> player;
	Array players;
	Array remembered;
	Array archived;
	HashMap<String, Ref<LocalPlayer>> profiles;
	Dictionary conflicts;

	Object *platform() const;
	String identify(String &r_provider);
	void authenticated(const Dictionary &p_result);
	void refresh_profiles();
	void listed(const Dictionary &p_result, uint64_t p_generation);
	void transferred(const Dictionary &p_result, uint64_t p_generation, const String &p_key, const String &p_revision, bool p_upload);
	void uploaded(const Dictionary &p_result, uint64_t p_generation, const Dictionary &p_revisions);
	void finish();
	void notify_slot(const String &p_key, const Dictionary &p_remote = Dictionary());
	void schedule();
	void begin();
	bool applying_preferences = false;
	void option_changed(const String &p_key, const Variant &p_value);
	void bindings_changed(const String &p_name, const Dictionary &p_profile);
	void apply_preferences(const String &p_key, bool p_reset = false);

protected:
	static void _bind_methods() {}

public:
	static Purr *get_singleton() { return singleton; }
	Purr();
	~Purr();
	void ensure();
	void sync();
	void play_games_identity(const String &p_player, bool p_offline);
	bool retry_due() const;
	bool is_ready() const { return restored; }
	bool has_pending() const;
	PlayerSaves::Backend backend() const;
	Dictionary device_import(const String &p_id, const String &p_source, bool p_write, const String &p_revision, bool p_claim);
	static Dictionary read_device_slot(const String &p_slot, bool p_signed_out);
	Dictionary read(const String &p_key) const;
	bool save(const String &p_key, const Variant &p_value, const Dictionary &p_summary, bool p_deleted = false);
	Dictionary slot_info(const String &p_key) const;
	Dictionary sync_status() const;
	void resolve(const String &p_key, bool p_keep);
	PackedStringArray keys() const;
	uint64_t session() const { return generation; }
	Ref<LocalPlayer> get_player() { ensure(); return player; }
	Array get_local_players() { ensure(); return players.duplicate(); }
	Array get_remembered_guests() { ensure(); return remembered.duplicate(); }
	Array get_archived() { ensure(); return archived.duplicate(); }
	Ref<LocalPlayer> add_guest(const Ref<LocalPlayer> &p_profile);
	void remove_guest(const Ref<LocalPlayer> &p_guest);
	void remember(const Ref<LocalPlayer> &p_guest, const String &p_name);
	void update_profile(const Ref<LocalPlayer> &p_guest, const String &p_name, bool p_archive);
};
