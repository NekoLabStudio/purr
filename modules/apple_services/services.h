#pragma once

#include "core/object/class_db.h"
#include "core/object/ref_counted.h"

class SystemServiceCall : public RefCounted {
	GDCLASS(SystemServiceCall, RefCounted);

protected:
	static void _bind_methods() {
		ADD_SIGNAL(MethodInfo("completed", PropertyInfo(Variant::DICTIONARY, "result")));
	}

public:
	Signal signal() { return Signal(this, SNAME("completed")); }
	void finish(const Dictionary &p_result);
	static Signal fail(const String &p_code, const String &p_message);
	static Dictionary failure(const String &p_code, const String &p_message);
};

class SystemDialogs : public Object {
	GDCLASS(SystemDialogs, Object);

protected:
	static void _bind_methods();

public:
	bool supports_documents() const;
	bool supports_sharing() const;
	bool supports_app_settings() const;
	Signal import_document(const PackedStringArray &p_extensions, int64_t p_max_bytes);
	Signal export_document(const String &p_name, const PackedByteArray &p_data);
	Signal share_text(const String &p_text);
	Signal open_app_settings();
	~SystemDialogs();
};

class Keychain : public Object {
	GDCLASS(Keychain, Object);

protected:
	static void _bind_methods();

public:
	bool is_available() const;
	Signal store(const String &p_key, const PackedByteArray &p_data);
	Signal retrieve(const String &p_key);
	Signal remove(const String &p_key);
};
