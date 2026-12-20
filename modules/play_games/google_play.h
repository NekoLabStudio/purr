#pragma once

#include "core/object/class_db.h"
#include "modules/purr/store_call.h"

class GooglePlay : public Object {
	GDCLASS(GooglePlay, Object);

	int next_id = 1;
	HashMap<int, Ref<StoreCall>> pending;
	Signal request(const StringName &p_plugin, const String &p_action, const String &p_value = String());
	void finished(int p_id, const Dictionary &p_result);
	void progress(const Dictionary &p_result);

protected:
	static void _bind_methods();

public:
	bool is_available() const;
	Signal get_device_info();
	Signal request_review();
	Signal get_install_referrer();
	Signal check_update();
	Signal start_update(bool p_immediate);
	Signal complete_update();
	Signal get_pack_state(const String &p_pack);
	Signal request_pack(const String &p_pack);
	Signal cancel_pack(const String &p_pack);
	Signal remove_pack(const String &p_pack);
	Signal confirm_download();
	Signal prepare_integrity(int64_t p_project_number);
	Signal request_integrity_token(const String &p_request_hash);
	Signal show_integrity_dialog(int64_t p_dialog_type);
	Signal set_input_map(const Dictionary &p_mapping);
};
