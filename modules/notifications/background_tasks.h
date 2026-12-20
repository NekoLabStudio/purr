#pragma once

#include "core/object/class_db.h"

class BackgroundTasks : public Object {
	GDCLASS(BackgroundTasks, Object);

protected:
	static void _bind_methods();

public:
	static void start();
	static void stop();
	bool is_available() const;
	PackedStringArray get_registered() const;
	Signal schedule(const String &p_identifier, double p_delay, bool p_network, bool p_power);
	Error cancel(const String &p_identifier);
	Array get_running() const;
	Error complete(const String &p_token, bool p_success);
};
