#pragma once

// Local files under user://purr/saves/<owner>/. tvOS also keeps a bounded
// copy of pending changes in preferences to survive cache eviction.
#include "core/string/ustring.h"
#include "core/variant/variant.h"

class PurrSaveStore {
	String owner;
	bool preferences = false;

	String folder() const;
	Dictionary read_preferences() const;
	bool write_preferences(const Dictionary &p_files, bool p_removing = false) const;

public:
	void setup(const String &p_owner, bool p_no_other_copy);

	bool preserve(const String &p_name) const;
	bool exists(const String &p_name) const;
	PackedByteArray read(const String &p_name) const;
	bool write(const String &p_name, const PackedByteArray &p_data, bool p_pending = false) const;
	PackedStringArray list() const;
};
