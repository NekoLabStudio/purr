#pragma once

#include "core/string/ustring.h"

namespace PlatformSDK {
#ifdef TOOLS_ENABLED
constexpr bool development = true;
#else
constexpr bool development = false;
#endif

inline String host() {
#if defined(MACOS_ENABLED)
	return "macos";
#elif defined(WINDOWS_ENABLED)
	return "windows";
#elif defined(ANDROID_ENABLED)
	return "android";
#elif defined(IOS_ENABLED)
	return "ios";
#else
	return "linux";
#endif
}

inline String steam_library(const String &p_os, bool p_sdk) {
	const String relative = p_os == "macos" ? "osx/libsteam_api.dylib" : p_os == "windows" ? "win64/steam_api64.dll" : "linux64/libsteam_api.so";
	return p_sdk ? "redistributable_bin/" + relative : relative.get_file();
}

inline String eos_library(const String &p_os) {
	if (p_os == "android") {
		return "Android/static-stdc++/aar/eossdk-StaticSTDC-release.aar";
	}
	if (p_os == "ios") {
		return "IOS/EOSSDK.xcframework";
	}
	return p_os == "macos" ? "libEOSSDK-Mac-Shipping.dylib" : p_os == "windows" ? "EOSSDK-Win64-Shipping.dll" : "libEOSSDK-Linux-Shipping.so";
}
bool compatible(const String &p_version, const String &p_minimum, bool p_steam = false);
#ifdef TOOLS_ENABLED
inline String library(const String &p_root, const String &p_os, bool p_steam) {
	return p_root.is_empty() ? String() : p_root.path_join(p_steam ? steam_library(p_os, true) : "Bin/" + eos_library(p_os));
}

inline String binary(const String &p_root, const String &p_os, bool p_steam) {
	const String path = library(p_root, p_os, p_steam);
	return p_os == "ios" && !path.is_empty() ? path.path_join("ios-arm64/EOSSDK.framework/EOSSDK") : path;
}

String party_runtime();
String minimum(const String &p_os, bool p_steam);
String root(const String &p_path, const String &p_os, bool p_steam);
String version(const String &p_root, const String &p_os, bool p_steam);
#endif
} // namespace PlatformSDK
