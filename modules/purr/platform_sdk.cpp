#include "platform_sdk.h"

#include "core/io/dir_access.h"
#include "core/io/file_access.h"
#include "core/os/os.h"
#include "modules/modules_enabled.gen.h"

namespace PlatformSDK {
#ifdef TOOLS_ENABLED
String party_runtime() {
	const String root = OS::get_singleton()->get_environment("PLAYFAB_PARTY_PATH");
	if (root.is_absolute_path()) {
		for (const char *name : { "PartyWin.dll", "build/native/lib/x64/release/PartyWin.dll" }) {
			const String path = root.path_join(name);
			if (FileAccess::exists(path) && FileAccess::get_size(path) > 0) {
				return path;
			}
		}
	}
	return String();
}
#endif

namespace {
// EOS_GetVersion can append a changelist, platform SDK and build profile.
// Valve occasionally ships lettered revisions, e.g. 1.58a.
bool parse(String p_string, bool p_steam, int *r_parts) {
	if (!p_steam) {
		p_string = p_string.get_slice("-", 0).get_slice("+", 0).get_slice("@", 0);
	} else if (!p_string.is_empty()) {
		const char32_t suffix = p_string[p_string.length() - 1];
		if (suffix >= 'a' && suffix <= 'z') {
			r_parts[2] = suffix - 'a' + 1;
			p_string = p_string.left(-1);
		}
	}
	const PackedStringArray parts = p_string.split(".");
	if (parts.size() != (p_steam ? 2 : 4)) {
		return false;
	}
	for (int i = 0; i < parts.size(); i++) {
		if (parts[i].is_empty() || parts[i].length() > 9) {
			return false;
		}
		for (int j = 0; j < parts[i].length(); j++) {
			if (parts[i][j] < '0' || parts[i][j] > '9') {
				return false;
			}
		}
		r_parts[i] = parts[i].to_int();
	}
	return true;
}
} // namespace

bool compatible(const String &p_version, const String &p_minimum, bool p_steam) {
	int found[4] = {};
	int required[4] = {};
	if (!parse(p_version, p_steam, found) || !parse(p_minimum, p_steam, required)) {
		return false;
	}
	for (int i = 0; i < 4; i++) {
		if (found[i] != required[i]) {
			return found[i] > required[i];
		}
	}
	return true;
}

#ifdef TOOLS_ENABLED
String minimum(const String &p_os, bool p_steam) {
	if (p_steam) {
#if defined(PURR_STEAM_MINIMUM) && defined(MODULE_GODOTSTEAM_ENABLED)
		return _MKSTR(PURR_STEAM_MINIMUM);
#else
		return String();
#endif
	}
#ifdef PURR_EOS_MINIMUM_ANDROID
	if (p_os == "android") {
		return _MKSTR(PURR_EOS_MINIMUM_ANDROID);
	}
#endif
#ifdef PURR_EOS_MINIMUM_IOS
	if (p_os == "ios") {
		return _MKSTR(PURR_EOS_MINIMUM_IOS);
	}
#endif
#ifdef PURR_EOS_MINIMUM_DESKTOP
	return _MKSTR(PURR_EOS_MINIMUM_DESKTOP);
#else
	return String();
#endif
}

String version(const String &p_root, const String &p_os, bool p_steam) {
	const String file = p_steam ? "Readme.txt" : p_os == "ios" ? "Bin/IOS/EOSSDK.xcframework/ios-arm64/EOSSDK.framework/Headers/eos_version.h" : "Include/eos_version.h";
	Ref<FileAccess> input = FileAccess::open(p_root.path_join(file), FileAccess::READ);
	if (input.is_null()) {
		return String();
	}
	if (p_steam) {
		// Valve's changelog uses Latin-1.
		const Vector<uint8_t> bytes = input->get_buffer(MIN(input->get_length(), uint64_t(8192)));
		const String text = String::latin1(Span(reinterpret_cast<const char *>(bytes.ptr()), bytes.size()));
		for (const String &line : text.split("\n")) {
			if (line.length() > 1 && line[0] == 'v' && line[1] >= '0' && line[1] <= '9') {
				return line.split_spaces()[0].substr(1);
			}
		}
		return String();
	}
	const char *keys[] = { "MAJOR", "MINOR", "PATCH", "HOTFIX" };
	String parts[4];
	for (int i = 0; i < 80 && !input->eof_reached(); i++) {
		const String line = input->get_line().strip_edges();
		if (line.begins_with("#define")) {
			const PackedStringArray fields = line.split_spaces();
			if (fields.size() >= 3) {
				for (int j = 0; j < 4; j++) {
					if (fields[1] == String("EOS_") + keys[j] + "_VERSION") {
						parts[j] = fields[2];
					}
				}
			}
		}
	}
	for (const String &part : parts) {
		if (part.is_empty()) {
			return String();
		}
	}
	return parts[0] + "." + parts[1] + "." + parts[2] + "." + parts[3];
}

String root(const String &p_path, const String &p_os, bool p_steam) {
	if (!p_path.is_absolute_path() || !DirAccess::dir_exists_absolute(p_path)) {
		return String();
	}
	const String path = p_path.simplify_path().trim_suffix("/");
	const String bin = p_steam ? "redistributable_bin" : "Bin";
	if (path.get_file() == bin) {
		return path.get_base_dir();
	}
	if (DirAccess::dir_exists_absolute(path.path_join(bin))) {
		return path;
	}
	const String nested = path.path_join(p_steam ? "sdk" : "SDK");
	if (DirAccess::dir_exists_absolute(nested.path_join(bin))) {
		return nested;
	}
	if (p_steam) {
		return String();
	}
	// A single directory can hold the extracted desktop, iOS and Android archives.
	String selected;
	String newest;
	for (const String &name : DirAccess::get_directories_at(path)) {
		if (!name.begins_with("EOS-SDK-")) {
			continue;
		}
		const String candidate = path.path_join(name).path_join("SDK");
		if (!FileAccess::exists(binary(candidate, p_os, false))) {
			continue;
		}
		const String detected = version(candidate, p_os, false);
		if (compatible(detected, selected.is_empty() ? String("0.0.0.0") : newest)) {
			selected = candidate;
			newest = detected;
		}
	}
	return selected;
}
#endif
} // namespace PlatformSDK
