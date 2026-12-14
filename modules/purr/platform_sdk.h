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
} // namespace PlatformSDK
