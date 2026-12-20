#pragma once

#include "core/object/class_db.h"
#include "core/object/ref_counted.h"

class GameWidgetCall : public RefCounted {
	GDCLASS(GameWidgetCall, RefCounted);

protected:
	static void _bind_methods() {
		ADD_SIGNAL(MethodInfo("completed", PropertyInfo(Variant::DICTIONARY, "result")));
	}
};

class GameWidgets : public Object {
	GDCLASS(GameWidgets, Object);
	Signal perform(const String &p_id, const String &p_title, const String &p_detail, double p_progress, const String &p_link, bool p_remote, bool p_start, bool p_end);

protected:
	static void _bind_methods();

public:
	bool is_available() const;
	bool are_activities_enabled() const;
	Array get_activities() const;
	Error publish(const Array &p_entries);
	Signal start_activity(const String &p_title, const String &p_detail, double p_progress, const String &p_link, bool p_remote);
	Signal update_activity(const String &p_id, const String &p_detail, double p_progress, bool p_end);
	static PackedStringArray take_links();
};
