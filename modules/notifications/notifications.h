#pragma once

#include "core/object/class_db.h"
#include "core/object/ref_counted.h"

class NotificationCall : public RefCounted {
	GDCLASS(NotificationCall, RefCounted);

protected:
	static void _bind_methods() {
		ADD_SIGNAL(MethodInfo("completed", PropertyInfo(Variant::DICTIONARY, "result")));
	}

public:
	Signal signal() { return Signal(this, SNAME("completed")); }
	void finish(const Dictionary &p_result);
};

class Notifications : public Object {
	GDCLASS(Notifications, Object);

protected:
	static void _bind_methods();

public:
	enum Authorization {
		AUTHORIZATION_UNDETERMINED,
		AUTHORIZATION_DENIED,
		AUTHORIZATION_GRANTED,
		AUTHORIZATION_PROVISIONAL,
		AUTHORIZATION_EPHEMERAL,
	};

	bool is_available() const;
	bool supports_alerts() const;
	bool supports_location_triggers() const;
	bool supports_badge_updates() const;
	bool is_foreground_presentation_enabled() const;
	void set_foreground_presentation_enabled(bool p_enabled);
	Signal get_settings();
	Signal request_permission();
	Signal schedule(const String &p_id, const Dictionary &p_content, const Dictionary &p_trigger);
	Signal get_pending();
	Signal get_delivered();
	Error cancel(const PackedStringArray &p_ids);
	Error remove_delivered(const PackedStringArray &p_ids);
	Error set_categories(const Dictionary &p_categories);
	Signal set_badge(int p_count);
	Error register_remote();
	Array take_events();
};

VARIANT_ENUM_CAST(Notifications::Authorization);
