#include "purr_export_plugin.h"
#include "../platform_sdk.h"

#include "core/io/config_file.h"
#include "core/io/json.h"
#include "core/io/image.h"
#include "editor/export/export_template_manager.h"
#include "core/io/plist.h"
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
#include "modules/zip/zip_reader.h"

namespace {

// Where the installed export templates for this version are, with what Purr adds to exports.
String templates_dir() {
	return EditorPaths::get_singleton()->get_export_templates_dir().path_join(GODOT_VERSION_FULL_CONFIG);
}

const char *PARTY = "platforms/playfab_party";
String party_adapter(const Ref<EditorExportPreset> &p_preset, bool p_debug) {
	const String custom = p_preset->get(p_debug ? "custom_template/debug" : "custom_template/release");
	const String directory = custom.is_empty() ? templates_dir() : custom.get_base_dir();
	for (const String &root : { directory, templates_dir(), OS::get_singleton()->get_executable_path().get_base_dir() }) {
		const String path = root.path_join("purr_party.dll");
		if (!root.is_empty() && FileAccess::exists(path) && FileAccess::get_size(path) > 0) {
			return path;
		}
	}
	return String();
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
	{ "platforms/playfab/party_path", "PLAYFAB_PARTY_PATH" },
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
			if (&path == &paths[4]) {
				break;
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

struct AndroidFeature {
	const char *name;
	const char *dependency;
};

const AndroidFeature android_features[] = {
	{ "play_games", "com.google.android.gms:play-services-games-v2:22.1.0" },
	{ "billing", "com.android.billingclient:billing:9.1.0" },
	{ "reviews", "com.google.android.play:review:2.0.2" },
	{ "updates", "com.google.android.play:app-update:2.1.0" },
	{ "assets", "com.google.android.play:asset-delivery:2.3.0" },
	{ "integrity", "com.google.android.play:integrity:1.6.0" },
	{ "referrer", "com.android.installreferrer:installreferrer:2.2" },
	{ "pc_input", "com.google.android.libraries.play.games:inputmapping:1.1.1-beta" },
	{ "device", "" },
};

bool valid_games_id(const String &p_id) {
	return p_id.is_valid_int() && p_id.to_int() > 0 && String::num_int64(p_id.to_int()) == p_id;
}

bool include_android_feature(const Ref<EditorExportPreset> &p_preset, const String &p_name) {
	if (p_name == "device") {
		for (const char *service : { "reviews", "updates", "assets", "referrer", "pc_input", "integrity" }) {
			if (include_android_feature(p_preset, service)) {
				return true;
			}
		}
		return bool(GLOBAL_GET("android/device_info")) || (p_preset.is_valid() && bool(p_preset->get("package/show_in_android_tv")));
	}
	if (p_preset.is_valid() && bool(p_preset->get("google_play/exclude"))) {
		return false;
	}
	if (p_name == "play_games") {
		return valid_games_id(String(GLOBAL_GET("play_games/app_id")).strip_edges());
	}
	return bool(GLOBAL_GET("google_play/" + p_name));
}

// Called with the installed Gradle project, after Godot has prepared its build directory.
String android_content(const Ref<EditorExportPreset> &p_preset, Dictionary &r_config) {
	if (p_preset.is_null()) {
		return String();
	}
	if (bool(p_preset->get(EOS))) {
		const String client = String(GLOBAL_GET("epic_online_services/client_id")).strip_edges().to_lower();
		if (client.is_empty()) {
			return "Set epic_online_services/client_id for the Android EOS login scheme.";
		}
		for (int i = 0; i < client.length(); i++) {
			const char32_t c = client[i];
			if (!is_ascii_alphanumeric_char(c) && c != '-' && c != '.' && c != '+') {
				return "Invalid epic_online_services/client_id for the Android EOS login scheme.";
			}
		}
		r_config["eos_scheme"] = "eos." + client;
	}
	const bool tv = p_preset->get("package/show_in_android_tv");
	const String banner = p_preset->get("package/tv_banner");
	if (tv && !banner.is_empty()) {
		Ref<Image> image;
		image.instantiate();
		if (!banner.ends_with(".png") || image->load_png_from_buffer(FileAccess::get_file_as_bytes(banner)) != OK || image->get_size() != Size2i(320, 180)) {
			return "The Android TV banner must be a 320 by 180 PNG.";
		}
		r_config["banner"] = ProjectSettings::get_singleton()->globalize_path(banner);
	}
	if (bool(p_preset->get("google_play/exclude"))) {
		return String();
	}
	const PackedStringArray entries = p_preset->get("google_play/asset_packs");
	if (!entries.is_empty() && (!include_android_feature(p_preset, "assets") || int(p_preset->get("gradle_build/export_format")) != 1)) {
		return "Asset packs need google_play/assets and the Android App Bundle export format.";
	}
	Array packs;
	HashSet<String> names;
	for (const String &entry : entries) {
		const PackedStringArray parts = entry.split(":", true, 2);
		if (parts.size() != 3 || !parts[0].is_valid_ascii_identifier() || parts[0].begins_with("_") || parts[0] != parts[0].to_lower() || parts[0].length() > 50 || names.has(parts[0])) {
			return "Use unique lowercase asset pack names, for example levels:on-demand:res://packs/levels.pck.";
		}
		if (parts[1] != "install-time" && parts[1] != "fast-follow" && parts[1] != "on-demand") {
			return "Choose install-time, fast-follow or on-demand for each asset pack.";
		}
		const String source = parts[2].simplify_path();
		if (!source.begins_with("res://") || !source.ends_with(".pck") || source.contains("..") || !FileAccess::exists(source) || FileAccess::get_size(source) == 0) {
			return "Each asset pack needs a nonempty PCK in the project.";
		}
		Dictionary pack;
		pack["name"] = parts[0];
		pack["mode"] = parts[1];
		pack["source"] = ProjectSettings::get_singleton()->globalize_path(source);
		Dictionary textures;
		for (const String &format : { String("astc"), String("etc2"), String("s3tc") }) {
			const String variant = source.get_basename() + "." + format + ".pck";
			if (FileAccess::exists(variant)) {
				if (FileAccess::get_size(variant) == 0) {
					return "Empty texture variant: " + variant;
				}
				textures[format] = ProjectSettings::get_singleton()->globalize_path(variant);
			}
		}
		if (!textures.is_empty()) {
			pack["textures"] = textures;
		}
		packs.push_back(pack);
		names.insert(parts[0]);
	}
	if (!packs.is_empty()) {
		r_config["packs"] = packs;
	}
	return String();
}

// Godot only treats errors on required options as fatal. Validate the
// complete set here, before it asks each plugin for a list of libraries.
String validate_android_export(const Ref<EditorExportPreset> &p_preset) {
	Dictionary config;
	const String error = android_content(p_preset, config);
	if (!error.is_empty()) {
		return error;
	}
	const bool gradle = p_preset->get("gradle_build/use_gradle_build");
	for (const AndroidFeature &feature : android_features) {
		if (!include_android_feature(p_preset, feature.name)) {
			continue;
		}
		if (!gradle) {
			return "Android plugins need Gradle Build > Use Gradle Build.";
		}
		const String path = templates_dir().path_join(vformat("purr_%s.aar", feature.name));
		Ref<ZIPReader> archive;
		archive.instantiate();
		if (!FileAccess::exists(path) || archive->open(path) != OK || !archive->file_exists("classes.jar", true) ||
				!archive->file_exists("AndroidManifest.xml", true) ||
				(String(feature.name) == "billing" && !archive->file_exists("assets/purr/billing-v2", true))) {
			return vformat("Missing or incompatible Android plugin %s. Install the matching Purr templates.", path);
		}
	}
	if (!gradle) {
		return config.is_empty() ? String() : String("TV banners and asset packs require Gradle Build.");
	}
	const String directory = ExportTemplateManager::get_android_build_directory(p_preset);
	const String path = directory.path_join("purr-export.json");
	if (ExportTemplateManager::is_android_template_installed(p_preset) && ExportTemplateManager::is_android_build_version_valid(p_preset)) {
		if (DirAccess::exists(path) || (FileAccess::exists(path) && FileAccess::open(path, FileAccess::READ_WRITE).is_null())) {
			return "Could not write Android export configuration at " + path;
		}
		if (!config.is_empty() && !FileAccess::exists(directory.path_join("purr-pack.gradle"))) {
			return "Reinstall the Android build template for TV banners, asset packs and EOS.";
		}
	} else if (!config.is_empty()) {
		Ref<ZIPReader> source;
		source.instantiate();
		if (source->open(ExportTemplateManager::get_android_source_zip(p_preset)) != OK || !source->file_exists("purr-pack.gradle", true)) {
			return "Install the matching Purr Android source template for TV banners, asset packs and EOS.";
		}
	}
	return String();
}

String play_games_app_id() {
	return String(GLOBAL_GET("play_games/app_id")).strip_edges();
}

} // namespace

bool PurrExportPlugin::supports_platform(const Ref<EditorExportPlatform> &p_platform) const {
	const String os = p_platform->get_os_name();
	return os == "Linux" || os == "Windows" || os == "macOS" || os == "iOS" || os == "tvOS" || os == "visionOS" || os == "Android";
}

namespace {

constexpr const char *GAME_CENTER = "codesign/entitlements/game_center";
constexpr const char *PUSH = "codesign/entitlements/push_notifications";
constexpr const char *NOTIFICATIONS = "application/notifications";
constexpr const char *REFRESH_TASKS = "application/background_refresh_tasks";
constexpr const char *PROCESSING_TASKS = "application/background_processing_tasks";
constexpr const char *BACKGROUND_PUSH = "application/background_remote_notifications";
constexpr const char *CONTAINERS = "entitlements/additional_icloud_containers";
constexpr const char *DOMAINS = "entitlements/associated_domains";
constexpr const char *GROUPS = "entitlements/app_groups";

bool apple_platform(const String &p_os) {
	return p_os == "macOS" || p_os == "iOS" || p_os == "tvOS" || p_os == "visionOS";
}

bool uses_service(const Ref<EditorExportPreset> &p_preset, const StringName &p_setting) {
	return p_preset.is_valid() && ProjectSettings::get_singleton()->has_setting(p_setting) && bool(p_preset->get_project_setting(p_setting));
}

String service_text(const Ref<EditorExportPreset> &p_preset, const StringName &p_setting) {
	if (!ProjectSettings::get_singleton()->has_setting(p_setting)) {
		return String();
	}
	return String(p_preset->get_project_setting(p_setting)).strip_edges();
}

Dictionary usage_descriptions(const Ref<EditorExportPreset> &p_preset) {
	const String os = p_preset->get_platform()->get_os_name();
	Dictionary descriptions;
	if (os == "iOS" && uses_service(p_preset, "health/enabled")) {
		descriptions["NSHealthShareUsageDescription"] = "health/read_description";
		if (uses_service(p_preset, "health/write_enabled")) {
			descriptions["NSHealthUpdateUsageDescription"] = "health/write_description";
		}
	}
	if (os != "macOS" && uses_service(p_preset, "location/enabled")) {
		descriptions["NSLocationWhenInUseUsageDescription"] = "location/usage_description";
		if (os == "iOS" && uses_service(p_preset, "location/background_enabled")) {
			descriptions["NSLocationAlwaysAndWhenInUseUsageDescription"] = "location/background_description";
		}
	}
	return descriptions;
}

PackedStringArray background_modes(const Ref<EditorExportPreset> &p_preset) {
	PackedStringArray modes;
	const String os = p_preset->get_platform()->get_os_name();
	if (os != "macOS") {
		if (!PackedStringArray(p_preset->get(REFRESH_TASKS)).is_empty()) {
			modes.push_back("fetch");
		}
		if (!PackedStringArray(p_preset->get(PROCESSING_TASKS)).is_empty()) {
			modes.push_back("processing");
		}
	}
	if (os != "macOS" && bool(p_preset->get(BACKGROUND_PUSH))) {
		modes.push_back("remote-notification");
	}
	if (os == "iOS" && uses_service(p_preset, "location/enabled") && uses_service(p_preset, "location/background_enabled")) {
		modes.push_back("location");
	}
	return modes;
}

String save_container(const Ref<EditorExportPreset> &p_preset) {
	if (p_preset.is_null() || !ProjectSettings::get_singleton()->has_setting("icloud/container")) {
		return String();
	}
	return String(p_preset->get_project_setting("icloud/container")).strip_edges();
}

PackedStringArray cloud_containers(const Ref<EditorExportPreset> &p_preset) {
	PackedStringArray containers = p_preset->get(CONTAINERS);
	if (ProjectSettings::get_singleton()->has_setting("icloud/containers")) {
		const PackedStringArray extra = p_preset->get_project_setting("icloud/containers");
		for (const String &name : extra) {
			if (!containers.has(name)) {
				containers.push_back(name);
			}
		}
	}
	const String primary = save_container(p_preset);
	if (!primary.is_empty() && !containers.has(primary)) {
		containers.push_back(primary);
	}
	return containers;
}

Ref<PListNode> entitlements(const Ref<EditorExportPreset> &p_preset) {
	Ref<PList> plist;
	plist.instantiate();
	const bool mac = p_preset->get_platform()->get_os_name() == "macOS";
	const String path = mac ? String(p_preset->get("codesign/entitlements/custom_file")) : String();
	if (!path.is_empty()) {
		if (!plist->load_file(path)) {
			return {};
		}
	} else {
		const String extra = p_preset->get(mac ? "codesign/entitlements/additional" : "entitlements/additional");
		String error;
		if (!plist->load_string("<plist version=\"1.0\"><dict>" + extra + "</dict></plist>", error)) {
			return {};
		}
	}
	return plist->get_root();
}

Ref<PListNode> additional_info(const Ref<EditorExportPreset> &p_preset) {
	Ref<PList> info;
	info.instantiate();
	String error;
	const String extra = p_preset->get("application/additional_plist_content");
	if (!info->load_string("<plist version=\"1.0\"><dict>" + extra + "</dict></plist>", error)) {
		return {};
	}
	return info->get_root();
}

Ref<PListNode> field(const Ref<PListNode> &p_root, const String &p_key) {
	if (p_root.is_valid() && p_root->data_dict.has(p_key)) {
		return p_root->data_dict.get(p_key);
	}
	return {};
}

bool contains_value(const Ref<PListNode> &p_entry, const String &p_value) {
	if (p_entry.is_valid()) {
		for (const Ref<PListNode> &item : p_entry->data_array) {
			if (item.is_valid() && item->get_value() == Variant(p_value)) {
				return true;
			}
		}
	}
	return false;
}

void add_list(String &r_extra, const String &p_key, const PackedStringArray &p_values) {
	if (p_values.is_empty() || r_extra.contains("<key>" + p_key + "</key>")) {
		return;
	}
	r_extra += "\n<key>" + p_key + "</key><array>";
	for (const String &value : p_values) {
		r_extra += "<string>" + value.xml_escape() + "</string>";
	}
	r_extra += "</array>";
}

} // namespace

// Preset overrides apply only to the export. Leave manually supplied keys alone.
Dictionary PurrExportPlugin::_get_export_options_overrides(const Ref<EditorExportPlatform> &p_platform) const {
	Dictionary overrides;
	const Ref<EditorExportPreset> preset = get_export_preset();
	if (preset.is_valid() && !service_text(preset, "playfab/title_id").is_empty()) {
		if (p_platform->get_os_name() == "Android") {
			overrides["permissions/internet"] = true;
		} else if (p_platform->get_os_name() == "macOS") {
			overrides["codesign/entitlements/app_sandbox/network_client"] = true;
		}
	}
	if (preset.is_null() || !apple_platform(p_platform->get_os_name())) {
		return overrides;
	}
	const bool mac = p_platform->get_os_name() == "macOS";
	// The shared embedded exporter reads the TV-only option on every target.
	// A missing Variant becomes the literal "<null>" inside the signing plist.
	if (!mac && p_platform->get_os_name() != "tvOS") {
		overrides["entitlements/user_management"] = String();
	}
	const String nearby = service_text(preset, "nearby/usage_description");
	if (!nearby.is_empty()) {
		String plist = preset->get("application/additional_plist_content");
		PackedStringArray services = { "_purr-game._tcp" };
		if (mac) {
			overrides["codesign/entitlements/app_sandbox/network_client"] = true;
			overrides["codesign/entitlements/app_sandbox/network_server"] = true;
			if (bool(preset->get("xr/include_vr_runtime"))) {
				services.push_back("_companion-link._tcp");
			}
		}
		add_list(plist, "NSBonjourServices", services);
		if (!plist.contains("NSLocalNetworkUsageDescription")) {
			plist += "<key>NSLocalNetworkUsageDescription</key><string>" + nearby.xml_escape() + "</string>";
		}
		overrides["application/additional_plist_content"] = plist;
	}
	if (!mac && (p_platform->get_os_name() == "tvOS" || !cloud_containers(preset).is_empty())) {
		// Private CloudKit identity mappings and TV save mirrors use app defaults.
		overrides["privacy/user_defaults_access_reasons"] = int(preset->get("privacy/user_defaults_access_reasons")) | 4;
	}
	if (mac && uses_service(preset, "location/enabled")) {
		overrides["codesign/entitlements/location"] = true;
		if (String(preset->get("privacy/location_usage_description")).is_empty()) {
			overrides["privacy/location_usage_description"] = service_text(preset, "location/usage_description");
		}
	}
	if (mac && !String(preset->get("codesign/entitlements/custom_file")).is_empty()) {
		return overrides;
	}
	const String option = mac ? "codesign/entitlements/additional" : "entitlements/additional";
	const String original = preset->get(option);
	String extra = original;
	const PackedStringArray containers = cloud_containers(preset);
	if (!containers.is_empty()) {
		add_list(extra, "com.apple.developer.icloud-container-identifiers", containers);
		add_list(extra, "com.apple.developer.icloud-services", { "CloudKit" });
	}
	if (p_platform->get_os_name() == "iOS" && uses_service(preset, "health/enabled") && !extra.contains("<key>com.apple.developer.healthkit</key>")) {
		extra += "\n<key>com.apple.developer.healthkit</key><true/>";
	}
	if (uses_service(preset, "share_play/enabled") && !extra.contains("<key>com.apple.developer.group-session</key>")) {
		extra += "<key>com.apple.developer.group-session</key><true/>";
	}
	if (uses_service(preset, "apple/sign_in_enabled")) {
		add_list(extra, "com.apple.developer.applesignin", { "Default" });
	}
	add_list(extra, "com.apple.developer.associated-domains", preset->get(DOMAINS));
	add_list(extra, "com.apple.security.application-groups", preset->get(GROUPS));
	if (mac) {
		if (bool(preset->get(GAME_CENTER)) && !extra.contains("<key>com.apple.developer.game-center</key>")) {
			extra += "\n<key>com.apple.developer.game-center</key><true/>";
		}
		const String push = preset->get(PUSH);
		if ((push == "Development" || push == "Production") && !extra.contains("<key>com.apple.developer.aps-environment</key>")) {
			extra += "\n<key>com.apple.developer.aps-environment</key><string>" + push.to_lower() + "</string>";
		}
	}
	if (extra != original) {
		overrides[option] = extra;
	}
	return overrides;
}

void PurrExportPlugin::_export_begin(const HashSet<String> &p_features, bool p_debug, const String &p_path, int p_flags) {
	_export_sdks(p_debug);

	const bool apple = p_features.has("macos") || p_features.has("ios") || p_features.has("tvos") || p_features.has("visionos");
	const String icloud_container = apple ? save_container(get_export_preset()) : String();

	// tvOS may delete a game's local files whenever it needs space, so saves with no copy elsewhere
	// go in its preferences, which it keeps but limits to about 500 KB for the whole game.
	if (p_features.has("tvos")) {
		const String backend = GLOBAL_GET("saves/backend");
		if ((backend != "automatic" && backend != "icloud") || icloud_container.is_empty()) {
			WARN_PRINT("On tvOS, saves kept only on the device share a 400 KiB save budget (tvOS deletes other local files when it needs space). Set icloud/container so saves go to iCloud.");
		}
	}
	if (apple && get_export_preset().is_valid()) {
		const Ref<EditorExportPreset> preset = get_export_preset();
		preset->update_value_overrides();
		const Ref<PListNode> root = entitlements(preset);
		if (!icloud_container.is_empty() && (!contains_value(field(root, "com.apple.developer.icloud-services"), "CloudKit") ||
				!contains_value(field(root, "com.apple.developer.icloud-container-identifiers"), icloud_container))) {
			WARN_PRINT("Include CloudKit and the configured iCloud container in the signing entitlements and provisioning profile.");
		}
		const Ref<PListNode> enabled = field(root, "com.apple.developer.game-center");
		const bool mac = p_features.has("macos");
		const bool game_center = mac ? enabled.is_valid() && enabled->data_type == PList::PL_NODE_TYPE_BOOLEAN && enabled->data_bool : bool(preset->get("entitlements/game_center"));
		const Ref<PListNode> info = additional_info(preset);
		String additions;
		add_list(additions, "PurrAppGroups", preset->get(GROUPS));
		if (field(info, "NSUserActivityTypes").is_null()) {
			add_list(additions, "NSUserActivityTypes", preset->get("application/handoff_types"));
		}
		if (!mac) {
			if (game_center) {
				additions += "<key>PurrGameCenter</key><true/>";
			}
			add_list(additions, "PurrCloudContainers", cloud_containers(preset));
			PackedStringArray tasks = preset->get(REFRESH_TASKS);
			const PackedStringArray processing = preset->get(PROCESSING_TASKS);
			add_list(additions, "PurrRefreshTasks", tasks);
			add_list(additions, "PurrProcessingTasks", processing);
			tasks.append_array(processing);
			if (field(info, "BGTaskSchedulerPermittedIdentifiers").is_null()) {
				add_list(additions, "BGTaskSchedulerPermittedIdentifiers", tasks);
			}
		}
		if (uses_service(preset, "icloud/sharing") && !icloud_container.is_empty() && field(info, "CKSharingSupported").is_null()) {
			additions += "<key>CKSharingSupported</key><true/>";
		}
		if (!mac && preset->get_platform()->get_os_name() == "iOS") {
			const String group = preset->get("application/widget_group");
			if (!group.is_empty()) {
				additions += "<key>PurrWidgetGroup</key><string>" + group.xml_escape() + "</string>";
				if (field(info, "NSSupportsLiveActivities").is_null()) {
					additions += "<key>NSSupportsLiveActivities</key><true/>";
				}
			}
		}
		if (bool(preset->get(NOTIFICATIONS))) {
			additions += "<key>PurrNotifications</key><true/>";
			const String push = preset->get(mac ? PUSH : "entitlements/push_notifications");
			if (push == "Development" || push == "Production") {
				additions += "<key>PurrRemoteNotifications</key><true/>";
			}
		}
		if (field(info, "UIBackgroundModes").is_null()) {
			add_list(additions, "UIBackgroundModes", background_modes(preset));
		}
		for (const KeyValue<Variant, Variant> &entry : usage_descriptions(preset)) {
			if (field(info, String(entry.key)).is_null()) {
				additions += "<key>" + String(entry.key) + "</key><string>" + service_text(preset, StringName(entry.value)).xml_escape() + "</string>";
			}
		}
		if (game_center && field(info, "NSGKFriendListUsageDescription").is_null()) {
			additions += "<key>NSGKFriendListUsageDescription</key><string>Shows your Game Center friends in the game, so you can invite them.</string>";
		}
		if (!additions.is_empty()) {
			if (mac) {
				add_macos_plist_content(additions);
			} else {
				add_apple_embedded_platform_plist_content(additions);
			}
		}
	}
	if (p_features.has("ios") || p_features.has("tvos") || p_features.has("visionos")) {
		const Ref<EditorExportPreset> preset = get_export_preset();
		if (p_features.has("ios") && uses_service(preset, "health/enabled")) {
			add_apple_embedded_platform_framework("HealthKit.framework");
			add_apple_embedded_platform_linker_flags("-Wl,-u,_purr_link_health_kit");
		}
		if (uses_service(preset, "location/enabled")) {
			add_apple_embedded_platform_linker_flags("-Wl,-u,_purr_link_core_location");
		}
		if (!p_features.has("tvos")) {
			add_apple_embedded_platform_framework("MetricKit.framework");
		}
		add_apple_embedded_platform_framework("GroupActivities.framework");
		add_apple_embedded_platform_framework("Network.framework");
		add_apple_embedded_platform_framework("UniformTypeIdentifiers.framework");
		add_apple_embedded_platform_framework("CoreHaptics.framework");
		add_apple_embedded_platform_framework("GameController.framework");
		add_apple_embedded_platform_framework("Security.framework");
		add_apple_embedded_platform_framework("AuthenticationServices.framework");
		add_apple_embedded_platform_framework("GameKit.framework");
		add_apple_embedded_platform_framework("UserNotifications.framework");
		add_apple_embedded_platform_framework("BackgroundTasks.framework");
		add_apple_embedded_platform_framework("CloudKit.framework");
		// CloudKit location fields use CLLocation values without requesting device location.
		add_apple_embedded_platform_framework("CoreLocation.framework");
		// The App Store module's StoreKit 2 code is in every Apple build.
		add_apple_embedded_platform_framework("StoreKit.framework");
	}
	// Plugins only reach the game through Godot's Gradle build.
	const Ref<EditorExportPreset> android_preset = get_export_preset();
	if (p_features.has("android") && android_preset.is_valid() && _google_play_export(android_preset->get_platform()) && !bool(android_preset->get("gradle_build/use_gradle_build"))) {
		WARN_PRINT("Enable Gradle Build > Use Gradle Build to include Android plugins.");
	}
}

bool PurrExportPlugin::_play_games_export(const Ref<EditorExportPlatform> &p_platform) const {
	return p_platform.is_valid() && p_platform->get_os_name() == "Android" && include_android_feature(get_export_preset(), "play_games");
}

bool PurrExportPlugin::_google_play_export(const Ref<EditorExportPlatform> &p_platform) const {
	for (const AndroidFeature &feature : android_features) {
		if (include_android_feature(get_export_preset(), feature.name)) {
			return true;
		}
	}
	return false;
}

PackedStringArray PurrExportPlugin::get_android_libraries(const Ref<EditorExportPlatform> &p_platform, bool p_debug) const {
	PackedStringArray libraries;
	const Ref<EditorExportPreset> preset = get_export_preset();
	for (const AndroidFeature &feature : android_features) {
		if (include_android_feature(preset, feature.name)) {
			libraries.push_back(templates_dir().path_join(vformat("purr_%s.aar", feature.name)));
		}
	}
	if (eos_android(p_platform, preset)) {
		libraries.push_back(templates_dir().path_join("purr_eos.aar"));
		libraries.push_back(library_path("android", false));
	}
	if (preset.is_valid() && bool(preset->get("gradle_build/use_gradle_build"))) {
		Dictionary config;
		const String error = android_content(preset, config);
		const String directory = ExportTemplateManager::get_android_build_directory(preset);
		const String path = directory.path_join("purr-export.json");
		if (FileAccess::exists(directory.path_join("purr-pack.gradle"))) {
			Ref<FileAccess> output = FileAccess::open(path, FileAccess::WRITE);
			ERR_FAIL_COND_V_MSG(output.is_null() || !output->store_string(JSON::stringify(error.is_empty() ? config : Dictionary())), libraries, "Could not write Android export configuration.");
		} else if (!config.is_empty()) {
			ERR_FAIL_V_MSG(libraries, "Reinstall the Android build template for TV banners and asset packs.");
		}
		ERR_FAIL_COND_V_MSG(!error.is_empty(), libraries, error);
	}
	return libraries;
}

PackedStringArray PurrExportPlugin::get_android_dependencies(const Ref<EditorExportPlatform> &p_platform, bool p_debug) const {
	PackedStringArray dependencies;
	for (const AndroidFeature &feature : android_features) {
		if (*feature.dependency && include_android_feature(get_export_preset(), feature.name)) {
			dependencies.push_back(feature.dependency);
		}
	}
	if (eos_android(p_platform, get_export_preset())) {
		dependencies.push_back("androidx.security:security-crypto:1.0.0");
		dependencies.push_back("androidx.browser:browser:1.8.0");
		dependencies.push_back("androidx.webkit:webkit:1.10.0");
		dependencies.push_back("com.google.android.material:material:1.11.0");
	}
	return dependencies;
}

String PurrExportPlugin::get_android_manifest_element_contents(const Ref<EditorExportPlatform> &p_platform, bool p_debug) const {
	const Ref<EditorExportPreset> preset = get_export_preset();
	String xml;
	if (preset.is_valid()) {
		const bool tv = preset->get("package/show_in_android_tv");
		if (tv) {
			xml += vformat("<uses-feature android:name=\"android.software.leanback\" android:required=\"%s\" />\n", bool(preset->get("package/tv_only")) ? "true" : "false");
		}
		if (tv || include_android_feature(preset, "pc_input")) {
			xml += "<uses-feature android:name=\"android.hardware.touchscreen\" android:required=\"false\" />\n";
			xml += vformat("<uses-feature android:name=\"android.hardware.gamepad\" android:required=\"%s\" />\n", bool(preset->get("package/require_gamepad")) ? "true" : "false");
		}
	}
	return xml;
}

String PurrExportPlugin::get_android_manifest_application_element_contents(const Ref<EditorExportPlatform> &p_platform, bool p_debug) const {
	String xml;
	const Ref<EditorExportPreset> preset = get_export_preset();
	if (preset.is_valid() && bool(preset->get("package/show_in_android_tv"))) {
		const int height = preset->get("package/tv_resolution");
		if (height == 720 || height == 1080 || height == 2160) {
			xml += vformat("<meta-data android:name=\"studio.nekolab.purr.TV_HEIGHT\" android:value=\"%d\" />\n", height);
		}
		if (bool(preset->get("package/tv_low_latency"))) {
			xml += "<meta-data android:name=\"studio.nekolab.purr.TV_LOW_LATENCY\" android:value=\"true\" />\n";
		}
	}
	if (!_play_games_export(p_platform)) {
		return xml;
	}
	// Play Games reads the ID as a string, but Android would read a plain number as an integer:
	// "\u003" and the first digit make an escaped digit, which keeps it a string.
	return xml + vformat("\n        <meta-data android:name=\"com.google.android.gms.games.APP_ID\" android:value=\"\\u003%s\" />\n", play_games_app_id());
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
	if (os == "Android") {
		r_options->push_back(EditorExportPlatform::ExportOption(PropertyInfo(Variant::STRING, "package/tv_banner", PROPERTY_HINT_FILE, "*.png"), "", true, true));
		r_options->push_back(EditorExportPlatform::ExportOption(PropertyInfo(Variant::PACKED_STRING_ARRAY, "google_play/asset_packs"), PackedStringArray(), true, true));
		r_options->push_back(EditorExportPlatform::ExportOption(PropertyInfo(Variant::INT, "package/tv_resolution", PROPERTY_HINT_ENUM, "System:0,720p:720,1080p:1080,4K:2160"), 0, true));
		for (const char *key : { "google_play/exclude", "package/tv_only", "package/require_gamepad", "package/tv_low_latency" }) {
			r_options->push_back(EditorExportPlatform::ExportOption(PropertyInfo(Variant::BOOL, key), false, true, true));
		}
	}
	if (apple_platform(os)) {
		r_options->push_back(EditorExportPlatform::ExportOption(PropertyInfo(Variant::BOOL, NOTIFICATIONS), false, true));
		if (os == "iOS") {
			r_options->push_back(EditorExportPlatform::ExportOption(PropertyInfo(Variant::STRING, "application/widget_group"), "", true, true));
		}
		r_options->push_back(EditorExportPlatform::ExportOption(PropertyInfo(Variant::PACKED_STRING_ARRAY, "application/handoff_types"), PackedStringArray(), true, true));
		if (os != "macOS") {
			r_options->push_back(EditorExportPlatform::ExportOption(PropertyInfo(Variant::STRING, "application/storekit_configuration", PROPERTY_HINT_FILE, "*.storekit"), "", true, true));
			for (const char *tasks : { REFRESH_TASKS, PROCESSING_TASKS }) {
				r_options->push_back(EditorExportPlatform::ExportOption(PropertyInfo(Variant::PACKED_STRING_ARRAY, tasks), PackedStringArray(), true, true));
			}
			r_options->push_back(EditorExportPlatform::ExportOption(PropertyInfo(Variant::BOOL, BACKGROUND_PUSH), false, true, true));
		}
		for (const char *name : { DOMAINS, GROUPS, CONTAINERS }) {
			r_options->push_back(EditorExportPlatform::ExportOption(PropertyInfo(Variant::PACKED_STRING_ARRAY, name), PackedStringArray(), true, true));
		}
		if (os == "macOS") {
			r_options->push_back(EditorExportPlatform::ExportOption(PropertyInfo(Variant::BOOL, GAME_CENTER), false, true, true));
			r_options->push_back(EditorExportPlatform::ExportOption(PropertyInfo(Variant::STRING, PUSH, PROPERTY_HINT_ENUM, "Disabled,Production,Development"), "Disabled", true, true));
		}
	}
	const bool desktop = os == "macOS" || os == "Windows" || os == "Linux";
	if (os == "Windows") {
		r_options->push_back(EditorExportPlatform::ExportOption(PropertyInfo(Variant::BOOL, PARTY), false, true, true));
	}
	if (desktop) {
		r_options->push_back(EditorExportPlatform::ExportOption(PropertyInfo(Variant::BOOL, STEAM), false, true, true));
	}
	if (desktop || os == "iOS" || os == "Android") {
		r_options->push_back(EditorExportPlatform::ExportOption(PropertyInfo(Variant::BOOL, EOS), false, true, true));
	}
}

String PurrExportPlugin::_get_export_option_warning(const Ref<EditorExportPlatform> &p_platform, const String &p_name) const {
	const Ref<EditorExportPreset> preset = get_export_preset();
	if (preset.is_valid() && p_name == "package/tv_resolution" && bool(preset->get("package/show_in_android_tv"))) {
		const int orientation = GLOBAL_GET("display/window/handheld/orientation");
		if (orientation != 0 && orientation != 2 && orientation != 4) {
			return "Use a landscape orientation on Android TV.";
		}
	}
	if (preset.is_valid() && p_name == "google_play/asset_packs") {
		return validate_android_export(preset);
	}
	if (preset.is_valid() && p_name == "package/tv_banner" && bool(preset->get("package/show_in_android_tv")) && String(preset->get(p_name)).is_empty()) {
		return "Supply a localized 320 by 180 TV banner before distribution.";
	}
	if (preset.is_valid() && p_name == "google_play/exclude" && !bool(preset->get(p_name))) {
		if (!play_games_app_id().is_empty() && !valid_games_id(play_games_app_id())) {
			return "Set play_games/app_id to the positive numeric Play Games application ID.";
		}
		if (_google_play_export(p_platform) && !bool(preset->get("gradle_build/use_gradle_build"))) {
			return "Android plugins need Gradle Build > Use Gradle Build.";
		}
		if (include_android_feature(preset, "pc_input") && !bool(preset->get("architectures/x86_64"))) {
			return "Enable x86_64 for Play Games on PC.";
		}
	}
	if (preset.is_valid() && p_name == "package/tv_only" && bool(preset->get(p_name)) && !bool(preset->get("package/show_in_android_tv"))) {
		return "Turn on Show In Android TV for a TV-only game.";
	}
	if (preset.is_valid() && p_name == "application/handoff_types") {
		// Validate the actual keys rather than matching strings elsewhere in the XML.
		const Ref<PListNode> info = additional_info(preset);
		if (info.is_null()) {
			return "Check the XML in Application > Additional Plist Content.";
		}
		for (const char *key : { "PurrAppGroups", "PurrWidgetGroup", "PurrCloudContainers", "PurrGameCenter", "PurrNotifications", "PurrRemoteNotifications", "PurrRefreshTasks", "PurrProcessingTasks" }) {
			if (field(info, key).is_valid()) {
				return vformat("Remove %s from Additional Plist Content. The export preset generates it.", key);
			}
		}
		const Ref<PListNode> declared = field(info, "NSUserActivityTypes");
		const PackedStringArray types = preset->get(p_name);
		for (const String &name : types) {
			if (name.strip_edges().is_empty() || !name.contains(".") || (declared.is_valid() && !contains_value(declared, name))) {
				return "Use reverse domain Handoff Types and include them in any custom NSUserActivityTypes list.";
			}
		}
		if (!service_text(preset, "nearby/usage_description").is_empty() && !contains_value(field(info, "NSBonjourServices"), "_purr-game._tcp")) {
			return "Include _purr-game._tcp in the custom NSBonjourServices array.";
		}
		for (const KeyValue<Variant, Variant> &entry : usage_descriptions(preset)) {
			const Ref<PListNode> manual = field(info, entry.key);
			if (manual.is_valid() ? manual->data_type != PList::PL_NODE_TYPE_STRING || String(manual->get_value()).strip_edges().is_empty() : service_text(preset, StringName(entry.value)).is_empty()) {
				return vformat("Explain the permission in %s in Project Settings or supply %s in Additional Plist Content.", entry.value, entry.key);
			}
		}
		const Ref<PListNode> modes = field(info, "UIBackgroundModes");
		if (modes.is_valid()) {
			for (const String &mode : background_modes(preset)) {
				if (!contains_value(modes, mode)) {
					return vformat("Include %s in the custom UIBackgroundModes array.", mode);
				}
			}
		}
	}
	if (preset.is_valid() && p_name == "application/widget_group") {
		const String group = preset->get(p_name);
		const PackedStringArray groups = preset->get(GROUPS);
		if (!group.is_empty() && (!group.begins_with("group.") || !groups.has(group) || !group.replace(".", "").replace("-", "").is_valid_ascii_identifier())) {
			return "Set Widget Group to a registered group identifier listed under Entitlements > App Groups.";
		}
	}
	if (preset.is_valid() && p_name == "application/storekit_configuration") {
		const String file = preset->get(p_name);
		if (!file.is_empty() && (!file.ends_with(".storekit") || !FileAccess::exists(file))) {
			return "Select an existing .storekit configuration for local Xcode testing.";
		}
	}
	if (preset.is_valid() && (p_name == REFRESH_TASKS || p_name == PROCESSING_TASKS)) {
		const PackedStringArray tasks = preset->get(p_name);
		const PackedStringArray refresh = preset->get(REFRESH_TASKS);
		const Ref<PListNode> declared = field(additional_info(preset), "BGTaskSchedulerPermittedIdentifiers");
		HashSet<String> seen;
		for (const String &name : tasks) {
			if (!name.contains(".") || name.begins_with(".") || name.ends_with(".") || name.contains("..") || !name.replace(".", "").replace("-", "").is_valid_ascii_identifier() || name.contains("_")) {
				return "Use a reverse domain task identifier such as org.example.game.refresh.";
			}
			if (seen.has(name) || (p_name == PROCESSING_TASKS && refresh.has(name))) {
				return vformat("Register %s once, for either refresh or processing.", name);
			}
			if (declared.is_valid() && !contains_value(declared, name)) {
				return vformat("Add %s to BGTaskSchedulerPermittedIdentifiers.", name);
			}
			seen.insert(name);
		}
	}
	if (preset.is_valid() && p_name == BACKGROUND_PUSH && bool(preset->get(BACKGROUND_PUSH))) {
		if (!bool(preset->get(NOTIFICATIONS)) || String(preset->get("entitlements/push_notifications")) == "Disabled") {
			return "Enable Notifications and select the Push Notifications environment to receive background updates.";
		}
	}
	if (preset.is_valid() && (p_name == CONTAINERS || p_name == DOMAINS || p_name == GROUPS || p_name == GAME_CENTER || p_name == PUSH)) {
		const Ref<PListNode> root = entitlements(preset);
		if (root.is_null()) {
			return p_name == DOMAINS ? "Check the export preset's entitlements file or additional entitlement XML." : "";
		}
		if (p_name == CONTAINERS) {
			if (p_platform->get_os_name() == "iOS" && uses_service(preset, "health/enabled")) {
				const Ref<PListNode> health = field(root, "com.apple.developer.healthkit");
				if (health.is_null() || health->data_type != PList::PL_NODE_TYPE_BOOLEAN || !health->data_bool) {
					return "Enable com.apple.developer.healthkit in the signing entitlements.";
				}
			}
			if (uses_service(preset, "share_play/enabled")) {
				const Ref<PListNode> share = field(root, "com.apple.developer.group-session");
				if (share.is_null() || share->data_type != PList::PL_NODE_TYPE_BOOLEAN || !share->data_bool) {
					return "Enable com.apple.developer.group-session in the signing entitlements.";
				}
			}
			if (uses_service(preset, "apple/sign_in_enabled") && !contains_value(field(root, "com.apple.developer.applesignin"), "Default")) {
				return "Add Default to com.apple.developer.applesignin in the signing entitlements or turn off Sign In Enabled in Project Settings.";
			}
			if (uses_service(preset, "icloud/sharing") && save_container(preset).is_empty()) {
				return "Set icloud/container in Project Settings before enabling iCloud sharing.";
			}
			const PackedStringArray containers = cloud_containers(preset);
			if (!containers.is_empty() && !contains_value(field(root, "com.apple.developer.icloud-services"), "CloudKit")) {
				return "Include CloudKit in com.apple.developer.icloud-services in the signing entitlements.";
			}
			const Ref<PListNode> ids = field(root, "com.apple.developer.icloud-container-identifiers");
			for (const String &container : containers) {
				if (!container.begins_with("iCloud.") || container.length() <= 7 || container.contains(" ")) {
					return "Enter an iCloud container identifier such as iCloud.org.example.game.";
				}
				if (!contains_value(ids, container)) {
					return vformat("Include %s in com.apple.developer.icloud-container-identifiers in the signing entitlements.", container);
				}
			}
			return String();
		}
		if (p_name == GAME_CENTER || p_name == PUSH) {
			const bool game = p_name == GAME_CENTER;
			const String key = game ? "com.apple.developer.game-center" : "com.apple.developer.aps-environment";
			const Ref<PListNode> entry = field(root, key);
			const Variant expected = game ? Variant(true) : Variant(String(preset->get(PUSH)).to_lower());
			if ((game ? bool(preset->get(GAME_CENTER)) : String(preset->get(PUSH)) != "Disabled") && (entry.is_null() || entry->get_value() != expected)) {
				return vformat("Check %s in the signing entitlements. The preset requires %s.", key, expected);
			}
			return String();
		}
		const String key = p_name == DOMAINS ? "com.apple.developer.associated-domains" : "com.apple.security.application-groups";
		const PackedStringArray values = preset->get(p_name);
		const Ref<PListNode> entry = field(root, key);
		for (const String &value : values) {
			if (value.strip_edges().is_empty() || (p_name == DOMAINS && (value.find(":") <= 0 || value.ends_with(":")))) {
				return p_name == DOMAINS ? "Use a service and domain such as applinks:example.org." : "Enter a registered App Group identifier.";
			}
			if (!contains_value(entry, value)) {
				return vformat("Include %s in %s in the signing entitlements.", value, key);
			}
		}
		return String();
	}
	if (p_name == PARTY && preset.is_valid() && bool(preset->get(PARTY))) {
		if (String(preset->get("binary_format/architecture")) != "x86_64") {
			return "PlayFab Party requires Windows x86_64.";
		}
		if (PlatformSDK::party_runtime().is_empty()) {
			return "Select the extracted Party SDK or the folder containing PartyWin.dll in Editor Settings > platforms/playfab/party_path.";
		}
		if (party_adapter(preset, true).is_empty() || party_adapter(preset, false).is_empty()) {
			return "Install the Windows templates with purr_party.dll or put the adapter beside each custom template.";
		}
	}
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

void PurrExportPlugin::_export_sdks(bool p_debug) {
	const Ref<EditorExportPreset> preset = get_export_preset();
	if (preset.is_null()) {
		return;
	}
	const String os = preset->get_platform()->get_os_name().to_lower();
	if (os != "macos" && os != "linux" && os != "windows" && os != "android" && os != "ios") {
		return;
	}
	if (os == "windows" && bool(preset->get(PARTY))) {
		const String warning = _get_export_option_warning(preset->get_platform(), PARTY);
		if (warning.is_empty()) {
			add_shared_object(party_adapter(preset, p_debug), Vector<String>());
			add_shared_object(PlatformSDK::party_runtime(), Vector<String>());
		} else {
			ERR_PRINT(warning);
		}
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
