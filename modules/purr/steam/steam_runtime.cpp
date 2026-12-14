#include "steam_runtime.h"
#include "../platform_sdk.h"

#include "core/config/engine.h"
#include "core/io/file_access.h"
#include "core/os/os.h"
#include "steam/steam_api_flat.h"

static void *steam_library = nullptr;

template <typename T>
static bool bind_symbol(void *p_library, const char *p_name, T &r_function) {
	void *address = nullptr;
	if (p_library && OS::get_singleton()->get_dynamic_library_symbol_handle(p_library, p_name, address) != OK) {
		return false;
	}
	r_function = reinterpret_cast<T>(address);
	return true;
}

#include "steam_dispatch.gen.h"

void steam_runtime_open() {
	OS *os = OS::get_singleton();
#ifdef TOOLS_ENABLED
	if (Engine::get_singleton()->is_editor_hint()) {
		return;
	}
	const String root = PlatformSDK::root(os->get_environment("STEAMWORKS_SDK_PATH"), PlatformSDK::host(), true);
	if (!root.is_absolute_path()) {
		return;
	}
	const String required = PlatformSDK::minimum(PlatformSDK::host(), true);
	const String found = PlatformSDK::version(root, PlatformSDK::host(), true);
	ERR_FAIL_COND_MSG(!PlatformSDK::compatible(found, required, true), vformat("Found Steamworks %s. Select a complete Steamworks SDK %s or newer.", found.is_empty() ? String("(unknown)") : found, required));
#else
	const String root = os->get_executable_path().get_base_dir();
#endif
	const String path = root.path_join(PlatformSDK::steam_library(PlatformSDK::host(), PlatformSDK::development));
	if (!FileAccess::exists(path)) {
		return;
	}
	if (os->open_dynamic_library(path, steam_library) != OK || !bind_steam(steam_library)) {
		steam_runtime_close();
		ERR_PRINT("Incompatible Steamworks runtime. Required Steam API functions are missing. Use the runtime from a compatible Steamworks SDK.");
	}
}

void steam_runtime_close() {
	if (steam_library) {
		bind_steam(nullptr);
		OS::get_singleton()->close_dynamic_library(steam_library);
		steam_library = nullptr;
	}
}
