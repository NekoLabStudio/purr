#include "purr_export_plugin.h"
#include "../platform_sdk.h"

#include "core/io/config_file.h"
#include "core/io/dir_access.h"
#include "editor/inspector/editor_inspector.h"
#include "scene/gui/label.h"
#include "scene/gui/link_button.h"
#include "core/os/os.h"
#include "core/object/callable_mp.h"
#include "editor/settings/editor_settings.h"

#include "core/config/project_settings.h"
#include "core/io/file_access.h"
#include "core/version.h"
#include "editor/export/editor_export_preset.h"
#include "editor/file_system/editor_paths.h"

namespace {

// Where the installed export templates for this version are, with what Purr adds to exports.
String templates_dir() {
	return EditorPaths::get_singleton()->get_export_templates_dir().path_join(GODOT_VERSION_FULL_CONFIG);
}

const char *STEAM = "platforms/steam";
const char *EOS = "platforms/epic_online_services";

struct SDKPath {
	const char *setting;
	const char *variable;
};
constexpr SDKPath paths[] = {
	{ "platforms/steam/sdk_path", "STEAMWORKS_SDK_PATH" },
	{ "platforms/epic_online_services/sdk_path", "EOS_SDK_PATH" },
	{ "platforms/epic_online_services/android_sdk_path", "EOS_ANDROID_SDK_PATH" },
	{ "platforms/epic_online_services/ios_sdk_path", "EOS_IOS_SDK_PATH" },
};

const SDKPath &sdk_path(const String &p_os, bool p_steam) {
	return paths[p_steam ? 0 : p_os == "android" ? 2 : p_os == "ios" ? 3 : 1];
}

String sdk_root(const String &p_os, bool p_steam) {
	OS *os = OS::get_singleton();
	String path = os->get_environment(sdk_path(p_os, p_steam).variable);
	if (!p_steam && path.is_empty() && (p_os == "ios" || p_os == "android")) {
		// Only inherit a desktop setting if it actually contains this mobile package.
		const String common = PlatformSDK::root(os->get_environment("EOS_SDK_PATH"), p_os, false);
		return !common.is_empty() && FileAccess::exists(PlatformSDK::binary(common, p_os, false)) ? common : String();
	}
	return PlatformSDK::root(path, p_os, p_steam);
}

String library_path(const String &p_os, bool p_steam) {
	return PlatformSDK::library(sdk_root(p_os, p_steam), p_os, p_steam);
}

// Each template builder records its own minimums, including disabled integrations.
// Source builds and custom templates without metadata use the editor's SDKs.
String template_minimum(const String &p_os, bool p_steam, const String &p_dir) {
	const String file = p_dir.path_join("purr_sdks_" + p_os + ".cfg");
	if (!FileAccess::exists(file)) {
		return PlatformSDK::minimum(p_os, p_steam);
	}
	Ref<ConfigFile> config;
	config.instantiate();
	if (config->load(file) != OK) {
		return String();
	}
	return config->get_value("minimum", p_steam ? "steam" : "eos", "");
}

String sdk_error(const String &p_os, bool p_steam, const String &p_minimum, const String &p_root) {
	const String name = p_steam ? "Steamworks" : "EOS";
	const String setting = sdk_path(p_os, p_steam).setting;
	if (p_minimum.is_empty()) {
		return vformat("This build has no %s support for %s. Install a build with %s enabled.", name, p_os, name);
	}
	const String binary = PlatformSDK::binary(p_root, p_os, p_steam);
	if (p_root.is_empty() || !FileAccess::exists(binary) || FileAccess::get_size(binary) <= 0) {
		return vformat("Select the complete %s SDK %s or newer for %s in Editor Settings > %s (%s).", name, p_minimum, p_os, setting, sdk_path(p_os, p_steam).variable);
	}
	const String version = PlatformSDK::version(p_root, p_os, p_steam);
	if (version.is_empty()) {
		return vformat("Missing %s in the %s SDK. Select a complete SDK %s or newer in Editor Settings > %s.", p_steam ? "Readme.txt" : "eos_version.h", name, p_minimum, setting);
	}
	if (!PlatformSDK::compatible(version, p_minimum, p_steam)) {
		return vformat("Found %s %s for %s. Select %s or newer in Editor Settings > %s.", name, version, p_os, p_minimum, setting);
	}
	return String();
}

class SDKStatus : public Label {
	String os;
	bool steam = false;

	void refresh() {
		const String required = os == PlatformSDK::host() ? PlatformSDK::minimum(os, steam) : template_minimum(os, steam, templates_dir());
		const String root = sdk_root(os, steam);
		const String title = steam ? "Steamworks" : os == "ios" ? "EOS for iOS" : os == "android" ? "EOS for Android" : "EOS for desktop";
		set_tooltip_text(root);
		if (root.is_empty() && !required.is_empty() && OS::get_singleton()->get_environment(sdk_path(os, steam).variable).is_empty()) {
			set_text(vformat("%s %s or newer (optional)", title, required));
			return;
		}
		const String error = sdk_error(os, steam, required, root);
		set_text(error.is_empty() ? vformat("%s %s (minimum %s)", title, PlatformSDK::version(root, os, steam), required) : error);
	}

public:
	SDKStatus(const String &p_os, bool p_steam) :
			os(p_os), steam(p_steam) {
		set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);
		set_mouse_filter(Control::MOUSE_FILTER_PASS);
		EditorSettings::get_singleton()->connect("settings_changed", callable_mp(this, &SDKStatus::refresh));
		refresh();
	}
};

class SDKInspector : public EditorInspectorPlugin {
	GDCLASS(SDKInspector, EditorInspectorPlugin);

public:
	bool can_handle(Object *p_object) override {
		return p_object == EditorSettings::get_singleton();
	}

	bool parse_property(Object *, Variant::Type, const String &p_path, PropertyHint, const String &, BitField<PropertyUsageFlags>, bool) override {
		for (const SDKPath &path : paths) {
			if (p_path != path.setting) {
				continue;
			}
			const bool steam = &path == &paths[0];
			if (steam || &path == &paths[1]) {
				LinkButton *download = memnew(LinkButton);
				download->set_text(steam ? "Download Steamworks SDK" : "Download Epic Online Services SDK");
				download->set_uri(steam ? "https://partner.steamgames.com/downloads/list" : "https://dev.epicgames.com/portal/");
				add_custom_control(download);
			}
			const String os = &path == &paths[2] ? "android" : &path == &paths[3] ? "ios" : PlatformSDK::host();
			add_custom_control(memnew(SDKStatus(os, steam)));
			break;
		}
		return false;
	}
};

bool eos_android(const Ref<EditorExportPlatform> &p_platform, const Ref<EditorExportPreset> &p_preset) {
	return p_platform.is_valid() && p_platform->get_os_name() == "Android" && p_preset.is_valid() && bool(p_preset->get(EOS));
}

const char *PLAY_GAMES_LIBRARY = "purr_play_games.aar";

String play_games_app_id() {
	return String(GLOBAL_GET("play_games/app_id")).strip_edges();
}

} // namespace

bool PurrExportPlugin::supports_platform(const Ref<EditorExportPlatform> &p_platform) const {
	const String os = p_platform->get_os_name();
	return os == "Linux" || os == "Windows" || os == "macOS" || os == "iOS" || os == "tvOS" || os == "visionOS" || os == "Android";
}

// Preset overrides apply only to the export. Leave manually supplied keys alone.
Dictionary PurrExportPlugin::_get_export_options_overrides(const Ref<EditorExportPlatform> &p_platform) const {
	Dictionary overrides;
	const Ref<EditorExportPreset> preset = get_export_preset();
	if (preset.is_null() || p_platform->get_os_name() == "Android") {
		return overrides;
	}
	const String container = String(ProjectSettings::get_singleton()->get_setting("icloud/container", "")).strip_edges();
	if (container.is_empty()) {
		return overrides;
	}
	const String option = p_platform->get_os_name() == "macOS" ? "codesign/entitlements/additional" : "entitlements/additional";
	const String original = preset->get(option);
	String extra = original;
	if (!extra.contains("com.apple.developer.icloud-container-identifiers")) {
		extra += "\n<key>com.apple.developer.icloud-container-identifiers</key><array><string>" + container.xml_escape() + "</string></array>";
	}
	if (!extra.contains("com.apple.developer.icloud-services")) {
		extra += "\n<key>com.apple.developer.icloud-services</key><array><string>CloudKit</string></array>";
	}
	if (extra != original) {
		overrides[option] = extra;
	}
	return overrides;
}

void PurrExportPlugin::_export_begin(const HashSet<String> &p_features, bool p_debug, const String &p_path, int p_flags) {
	const bool apple = p_features.has("macos") || p_features.has("ios") || p_features.has("tvos") || p_features.has("visionos");
	const String icloud_container = String(ProjectSettings::get_singleton()->get_setting("icloud/container", "")).strip_edges();

	// tvOS may delete a game's local files whenever it needs space, so saves with no copy elsewhere
	// go in its preferences, which it keeps but limits to about 500 KB for the whole game.
	if (p_features.has("tvos")) {
		const String backend = GLOBAL_GET("saves/backend");
		if ((backend != "automatic" && backend != "icloud") || icloud_container.is_empty()) {
			WARN_PRINT("On tvOS, saves kept only on the device share a 400 KiB save budget (tvOS deletes other local files when it needs space). Set icloud/container so saves go to iCloud.");
		}
	}
	// CloudKit needs the game's container in its entitlements (and in its provisioning profile).
	if (apple && !icloud_container.is_empty()) {
		const Ref<EditorExportPreset> preset = get_export_preset();
		const String option = p_features.has("macos") ? "codesign/entitlements/additional" : "entitlements/additional";
		if (preset.is_valid()) {
			preset->update_value_overrides();
		}
		const String additional = preset.is_valid() ? String(preset->get(option)) : String();
		if (!additional.contains("com.apple.developer.icloud-services") || !additional.contains("CloudKit") || !additional.contains(icloud_container)) {
			WARN_PRINT(vformat("iCloud saves are on (icloud/container is %s), but the export preset's \"%s\" doesn't give the game that iCloud container, so iCloud saves won't work. See the ICloud class reference for what to add.", icloud_container, option));
		}
	}
	if (p_features.has("ios") || p_features.has("tvos") || p_features.has("visionos")) {
		add_apple_embedded_platform_framework("Security.framework");
		add_apple_embedded_platform_framework("GameKit.framework");
		add_apple_embedded_platform_framework("CloudKit.framework");
		// The App Store module's StoreKit 2 code is in every Apple build.
		add_apple_embedded_platform_framework("StoreKit.framework");
		// Shown when the game first asks Game Center for the player's friends.
		add_apple_embedded_platform_plist_content("<key>NSGKFriendListUsageDescription</key><string>Shows your Game Center friends in the game, so you can invite them.</string>");
	}
	// Plugins only reach the game through Godot's Gradle build.
	const Ref<EditorExportPreset> android_preset = get_export_preset();
	if (p_features.has("android") && play_games_app_id().is_empty() && android_preset.is_valid() && _google_play_export(android_preset->get_platform()) && !(bool)android_preset->get("gradle_build/use_gradle_build")) {
		WARN_PRINT("Google Play Billing is enabled, but this Android preset doesn't use the Gradle build, so Google Play's store won't be in the game. Turn on Gradle Build > Use Gradle Build in the preset.");
	}
	if (p_features.has("android") && !play_games_app_id().is_empty()) {
		if (!play_games_app_id().is_valid_int()) {
			ERR_PRINT(vformat("play_games/app_id must be the number the Play Console shows for the game, not \"%s\".", play_games_app_id()));
		}
		const Ref<EditorExportPreset> preset = get_export_preset();
		if (preset.is_valid() && !(bool)preset->get("gradle_build/use_gradle_build")) {
			WARN_PRINT("Play Games is on (play_games/app_id is set), but this Android preset doesn't use the Gradle build, so Play Games won't be in the game. Turn on Gradle Build > Use Gradle Build in the preset.");
		}
	}
	_export_sdks();
}

bool PurrExportPlugin::_play_games_export(const Ref<EditorExportPlatform> &p_platform) const {
	return p_platform.is_valid() && p_platform->get_os_name() == "Android" && play_games_app_id().is_valid_int();
}

bool PurrExportPlugin::_google_play_export(const Ref<EditorExportPlatform> &p_platform) const {
	return _play_games_export(p_platform) || (p_platform.is_valid() && p_platform->get_os_name() == "Android" && bool(GLOBAL_GET("google_play/billing")));
}

PackedStringArray PurrExportPlugin::get_android_libraries(const Ref<EditorExportPlatform> &p_platform, bool p_debug) const {
	PackedStringArray libraries;
	if (_google_play_export(p_platform)) {
		// Built with Purr's Android export templates.
		const String library = templates_dir().path_join(PLAY_GAMES_LIBRARY);
		ERR_FAIL_COND_V_MSG(!FileAccess::exists(library), libraries, vformat("Google Play's plugin is missing from the export templates (%s). Reinstall Purr's export templates.", library));
		libraries.push_back(library);
	}
	if (eos_android(p_platform, get_export_preset())) {
		libraries.push_back(templates_dir().path_join("purr_eos.aar"));
		libraries.push_back(library_path("android", false));
	}
	return libraries;
}

PackedStringArray PurrExportPlugin::get_android_dependencies(const Ref<EditorExportPlatform> &p_platform, bool p_debug) const {
	PackedStringArray dependencies;
	if (_google_play_export(p_platform)) {
		// The versions the plugin is built against (modules/play_games/android/build.gradle): all
		// of them, since the library's classes use each.
		dependencies.push_back("com.google.android.gms:play-services-games-v2:22.1.0");
		dependencies.push_back("com.android.billingclient:billing:9.1.0");
	}
	if (eos_android(p_platform, get_export_preset())) {
		dependencies.push_back("androidx.security:security-crypto:1.0.0");
		dependencies.push_back("androidx.browser:browser:1.8.0");
		dependencies.push_back("androidx.webkit:webkit:1.10.0");
		dependencies.push_back("com.google.android.material:material:1.11.0");
	}
	return dependencies;
}

String PurrExportPlugin::get_android_manifest_application_element_contents(const Ref<EditorExportPlatform> &p_platform, bool p_debug) const {
	if (!_play_games_export(p_platform)) {
		return String();
	}
	// Play Games reads the ID as a string, but Android would read a plain number as an integer:
	// "\u003" and the first digit make an escaped digit, which keeps it a string.
	return vformat("\n        <meta-data android:name=\"com.google.android.gms.games.APP_ID\" android:value=\"\\u003%s\" />\n", play_games_app_id());
}

// Games launched by the editor inherit local SDK paths. Never put machine paths
// in project.godot or carry them into exported games.
void PurrExportPlugin::setup_sdk_paths() {
	for (const SDKPath &path : paths) {
		EDITOR_DEF_BASIC(path.setting, "");
		EditorSettings::get_singleton()->add_property_hint(PropertyInfo(Variant::STRING, path.setting, PROPERTY_HINT_GLOBAL_DIR));
	}
	update_sdk_paths();
	Ref<SDKInspector> inspector;
	inspector.instantiate();
	EditorInspector::add_inspector_plugin(inspector);
	EditorSettings::get_singleton()->connect("settings_changed", callable_mp(this, &PurrExportPlugin::update_sdk_paths));
}

void PurrExportPlugin::update_sdk_paths() {
	static HashMap<String, String> original;
	OS *os = OS::get_singleton();
	for (const SDKPath &path : paths) {
		if (!original.has(path.variable)) {
			original[path.variable] = os->get_environment(path.variable);
		}
		const String configured = EDITOR_GET(path.setting);
		os->set_environment(path.variable, configured.is_empty() ? original[path.variable] : configured);
	}
}

void PurrExportPlugin::_get_export_options(const Ref<EditorExportPlatform> &p_platform, List<EditorExportPlatform::ExportOption> *r_options) const {
	const String os = p_platform->get_os_name();
	const bool desktop = os == "macOS" || os == "Windows" || os == "Linux";
	if (desktop) {
		r_options->push_back(EditorExportPlatform::ExportOption(PropertyInfo(Variant::BOOL, STEAM), false, true, true));
	}
	if (desktop || os == "iOS" || os == "Android") {
		r_options->push_back(EditorExportPlatform::ExportOption(PropertyInfo(Variant::BOOL, EOS), false, true, true));
	}
}

String PurrExportPlugin::_get_export_option_warning(const Ref<EditorExportPlatform> &p_platform, const String &p_name) const {
	const Ref<EditorExportPreset> preset = get_export_preset();
	if ((p_name != STEAM && p_name != EOS) || preset.is_null() || !bool(preset->get(p_name))) {
		return String();
	}
	const String os = p_platform->get_os_name().to_lower();
	const bool steam = p_name == STEAM;
	if ((os == "linux" || os == "windows") && String(preset->get("binary_format/architecture")) != "x86_64") {
		return "The desktop SDKs require an x86_64 Windows or Linux export.";
	}
	// Both templates in a preset must be able to use the selected SDK.
	const String root = sdk_root(os, steam);
	String checked;
	for (const char *option : { "custom_template/debug", "custom_template/release" }) {
		const String custom = preset->get(option);
		const String directory = custom.is_empty() ? templates_dir() : custom.get_base_dir();
		if (directory == checked && !checked.is_empty()) {
			continue;
		}
		const String error = sdk_error(os, steam, template_minimum(os, steam, directory), root);
		if (!error.is_empty()) {
			return error;
		}
		checked = directory;
	}
	if (os == "android") {
		if (bool(preset->get("architectures/armeabi-v7a")) || bool(preset->get("architectures/x86"))) {
			return "Epic Online Services requires 64-bit Android architectures.";
		}
		if (!bool(preset->get("gradle_build/use_gradle_build"))) {
			return "Epic Online Services needs Gradle Build > Use Gradle Build.";
		}
		if (!FileAccess::exists(templates_dir().path_join("purr_eos.aar"))) {
			return "The Epic Online Services Android plugin is missing. Install Purr's Android templates.";
		}
	}
	return String();
}

void PurrExportPlugin::_export_sdks() {
	const Ref<EditorExportPreset> preset = get_export_preset();
	if (preset.is_null()) {
		return;
	}
	const String os = preset->get_platform()->get_os_name().to_lower();
	if (os != "macos" && os != "linux" && os != "windows" && os != "android" && os != "ios") {
		return;
	}
	for (const char *option : { STEAM, EOS }) {
		if ((option == STEAM && (os == "ios" || os == "android")) || !bool(preset->get(option))) {
			continue;
		}
		const String warning = _get_export_option_warning(preset->get_platform(), option);
		if (!warning.is_empty()) {
			ERR_PRINT(warning);
			continue;
		}
		const String path = library_path(os, option == STEAM);
		if (os == "ios") {
			// The Apple exporter copies only res:// frameworks. Stage the SDK in
			// Godot's ignored project cache so Xcode can embed and sign its slice.
			const String cached = ProjectSettings::get_singleton()->get_project_data_path().path_join("purr_eos/EOSSDK.xcframework");
			const String destination = ProjectSettings::get_singleton()->globalize_path(cached);
			Ref<DirAccess> dir = DirAccess::create(DirAccess::ACCESS_FILESYSTEM);
			ERR_FAIL_COND_MSG(dir->copy_dir(path, destination) != OK, "Could not prepare EOSSDK.xcframework for the iOS export.");
			add_apple_embedded_platform_embedded_framework(cached);
			add_apple_embedded_platform_framework("AuthenticationServices.framework");
			add_apple_embedded_platform_framework("SafariServices.framework");
		} else if (os != "android") {
			add_shared_object(path, Vector<String>(), os == "macos" ? "Contents/MacOS" : "");
			if (os == "windows" && option == EOS) {
				const String audio = path.get_base_dir().path_join("x64/xaudio2_9redist.dll");
				if (FileAccess::exists(audio)) {
					add_shared_object(audio, Vector<String>());
				}
			}
		}
	}
}
