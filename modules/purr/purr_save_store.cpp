#include "purr_save_store.h"

#include "core/io/dir_access.h"
#include "core/io/file_access.h"

#ifdef TVOS_ENABLED
#include <CoreFoundation/CoreFoundation.h>

namespace {
// tvOS keeps about 500 KB of preferences per app: reserve some space for other settings.
const int64_t PREFERENCES_LIMIT = 400 * 1024;

CFStringRef preferences_key(const String &p_owner) {
	return CFStringCreateWithCString(kCFAllocatorDefault, ("purr.saves." + p_owner).utf8().get_data(), kCFStringEncodingUTF8);
}
} // namespace
#endif

void PurrSaveStore::setup(const String &p_owner, bool p_no_other_copy) {
	owner = p_owner;
#ifdef TVOS_ENABLED
	preferences = p_no_other_copy;
#else
	(void)p_no_other_copy;
#endif
}

String PurrSaveStore::folder() const {
	return "user://purr/saves/" + owner;
}

// The owner's files in the preferences: one dictionary of name to bytes.
Dictionary PurrSaveStore::read_preferences() const {
	Dictionary files;
#ifdef TVOS_ENABLED
	CFStringRef key = preferences_key(owner);
	CFPropertyListRef value = CFPreferencesCopyAppValue(key, kCFPreferencesCurrentApplication);
	CFRelease(key);
	if (value == nullptr) {
		return files;
	}
	if (CFGetTypeID(value) == CFDictionaryGetTypeID()) {
		CFDictionaryRef dictionary = (CFDictionaryRef)value;
		CFIndex count = CFDictionaryGetCount(dictionary);
		LocalVector<const void *> keys;
		LocalVector<const void *> values;
		keys.resize(count);
		values.resize(count);
		CFDictionaryGetKeysAndValues(dictionary, keys.ptr(), values.ptr());
		for (CFIndex i = 0; i < count; i++) {
			if (CFGetTypeID(keys[i]) != CFStringGetTypeID() || CFGetTypeID(values[i]) != CFDataGetTypeID()) {
				continue;
			}
			char name[256];
			if (!CFStringGetCString((CFStringRef)keys[i], name, sizeof(name), kCFStringEncodingUTF8)) {
				continue;
			}
			CFDataRef data = (CFDataRef)values[i];
			PackedByteArray bytes;
			bytes.resize(CFDataGetLength(data));
			if (!bytes.is_empty()) {
				CFDataGetBytes(data, CFRangeMake(0, bytes.size()), bytes.ptrw());
			}
			files[String::utf8(name)] = bytes;
		}
	}
	CFRelease(value);
#endif
	return files;
}

bool PurrSaveStore::write_preferences(const Dictionary &p_files, bool p_removing) const {
#ifdef TVOS_ENABLED
	CFMutableDictionaryRef dictionary = CFDictionaryCreateMutable(kCFAllocatorDefault, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
	int64_t total = 0;
	for (const KeyValue<Variant, Variant> &entry : p_files) {
		const PackedByteArray bytes = entry.value;
		total += bytes.size();
		if (!p_removing && total > PREFERENCES_LIMIT) {
			CFRelease(dictionary);
			return false;
		}
		CFStringRef name = CFStringCreateWithCString(kCFAllocatorDefault, String(entry.key).utf8().get_data(), kCFStringEncodingUTF8);
		CFDataRef data = CFDataCreate(kCFAllocatorDefault, bytes.ptr(), bytes.size());
		CFDictionarySetValue(dictionary, name, data);
		CFRelease(name);
		CFRelease(data);
	}
	CFStringRef key = preferences_key(owner);
	// The budget belongs to the app, including other signed-in players' pending
	// records, key names and property list overhead. Always allow removal.
	if (!p_removing && !p_files.is_empty()) {
		CFDictionaryRef existing = CFPreferencesCopyMultiple(nullptr, kCFPreferencesCurrentApplication, kCFPreferencesCurrentUser, kCFPreferencesAnyHost);
		CFMutableDictionaryRef all = existing ? CFDictionaryCreateMutableCopy(kCFAllocatorDefault, 0, existing) :
				CFDictionaryCreateMutable(kCFAllocatorDefault, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
		if (existing) {
			CFRelease(existing);
		}
		CFDictionarySetValue(all, key, dictionary);
		CFDataRef encoded = CFPropertyListCreateData(kCFAllocatorDefault, all, kCFPropertyListBinaryFormat_v1_0, 0, nullptr);
		CFRelease(all);
		const bool fits = encoded && CFDataGetLength(encoded) <= PREFERENCES_LIMIT;
		if (encoded) {
			CFRelease(encoded);
		}
		if (!fits) {
			CFRelease(key);
			CFRelease(dictionary);
			return false;
		}
	}
	CFPreferencesSetAppValue(key, p_files.is_empty() ? nullptr : dictionary, kCFPreferencesCurrentApplication);
	CFRelease(key);
	CFRelease(dictionary);
	return CFPreferencesAppSynchronize(kCFPreferencesCurrentApplication);
#else
	(void)p_files;
	(void)p_removing;
	return false;
#endif
}

bool PurrSaveStore::exists(const String &p_name) const {
	return (!preferences && FileAccess::exists(folder().path_join(p_name))) || read_preferences().has(p_name);
}

// Preserve unrecognised bytes before replacing them with a verified cloud copy.
// Refuse replacement if there is no room to keep the damaged record.
bool PurrSaveStore::preserve(const String &p_name) const {
	const String path = folder().path_join(p_name);
	if (preferences || !FileAccess::exists(path)) {
		return false;
	}
	String backup = path + ".corrupt";
	for (int i = 1; FileAccess::exists(backup); i++) {
		backup = path + ".corrupt." + itos(i);
	}
	return DirAccess::copy_absolute(path, backup) == OK;
}

PackedByteArray PurrSaveStore::read(const String &p_name) const {
	// An interrupted mirror update can leave older bytes in preferences.
	// Prefer the atomically replaced cache file while it exists.
	const String path = folder().path_join(p_name);
	if (!preferences && FileAccess::exists(path)) {
		return FileAccess::get_file_as_bytes(path);
	}
#ifdef TVOS_ENABLED
	return read_preferences().get(p_name, PackedByteArray());
#else
	return PackedByteArray();
#endif
}

bool PurrSaveStore::write(const String &p_name, const PackedByteArray &p_data, bool p_pending) const {
	ERR_FAIL_COND_V(p_data.is_empty(), false);
	if (preferences) {
		Dictionary files = read_preferences();
		files[p_name] = p_data;
		return write_preferences(files);
	}
	// The folder is made by the first save, so looking at a player's saves leaves nothing behind.
	DirAccess::make_dir_recursive_absolute(folder());
	// Written beside it first and moved over it, so a crash mid-write never leaves half a file.
	const String final_path = folder().path_join(p_name);
	const String temporary = final_path + ".tmp";
	Ref<FileAccess> file = FileAccess::open(temporary, FileAccess::WRITE);
	if (file.is_null()) {
		return false;
	}
	ERR_FAIL_COND_V(!file->store_buffer(p_data), false);
	file->flush();
	if (file->get_error() != OK || file->get_length() != uint64_t(p_data.size())) {
		return false;
	}
	file->close();
	if (DirAccess::rename_absolute(temporary, final_path) != OK) {
		return false;
	}
#ifdef TVOS_ENABLED
	// A cache purge before CloudKit acknowledges a save must not discard a small
	// pending change. Never leave a stale mirror if its replacement is too large.
	Dictionary files = read_preferences();
	const bool mirrored = files.erase(p_name);
	if (p_pending) {
		files[p_name] = p_data;
		if (write_preferences(files)) {
			return true;
		}
		files.erase(p_name);
		WARN_PRINT_ONCE("Could not mirror pending saves in tvOS preferences. Keep the game open until iCloud finishes syncing.");
	}
	if (mirrored) {
		return write_preferences(files, true);
	}
#endif
	return true;
}

PackedStringArray PurrSaveStore::list() const {
	PackedStringArray names;
	if (preferences) {
		for (const Variant &name : read_preferences().keys()) {
			names.push_back(name);
		}
		return names;
	}
	Ref<DirAccess> dir = DirAccess::open(folder());
	if (dir.is_valid()) {
		names = dir->get_files();
	}
#ifdef TVOS_ENABLED
	for (const Variant &name : read_preferences().keys()) {
		if (!names.has(name)) {
			names.push_back(name);
		}
	}
#endif
	return names;
}
