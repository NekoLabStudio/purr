#include "purr_export_plugin.h"

#include "core/io/file_access.h"
#include "editor/export/editor_export_preset.h"
#include "game_status.gen.h"

namespace {

bool write_text(const String &p_path, const String &p_text) {
	Ref<FileAccess> file = FileAccess::open(p_path, FileAccess::WRITE);
	return file.is_valid() && file->store_string(p_text) && file->get_error() == OK;
}

// Keep additions separate from the platform template. References use SOURCE_ROOT
// so no game name or user-controlled path is interpolated into project syntax.
bool add_widget(const Ref<EditorExportPreset> &p_preset, const String &p_path, const String &p_group) {
	const String directory = p_path.get_base_dir();
	const String project = p_path.get_basename() + ".xcodeproj/project.pbxproj";
	String pbx = FileAccess::get_file_as_string(project);
	const String app_sources = "1FF8DBB11FBA9DE1009DE660 /* dummy.cpp in Sources */,";
	const String products = "D0BCFE3518AEBDA2004A7AAE /* Products */ = {\n\t\t\tisa = PBXGroup;\n\t\t\tchildren = (";
	for (const String &marker : Vector<String>{ "objects = {", app_sources, products, "targets = (", "dependencies = (", "/* Embed Frameworks */," }) {
		if (pbx.count(marker) != 1) {
			return false;
		}
	}
	const String team = p_preset->get("application/app_store_team_id");
	const String bundle = p_preset->get("application/bundle_identifier");
	if (!("T" + team).is_valid_ascii_identifier() || !("B" + bundle.replace(".", "").replace("-", "")).is_valid_ascii_identifier()) {
		return false;
	}
	String objects = R"PBX(
		ABC012340000000000000001 = {isa = PBXFileReference; lastKnownFileType = sourcecode.swift; path = GameStatus.swift; sourceTree = SOURCE_ROOT; };
		ABC012340000000000000002 = {isa = PBXBuildFile; fileRef = ABC012340000000000000001; };
		ABC012340000000000000003 = {isa = PBXBuildFile; fileRef = ABC012340000000000000001; };
		ABC012340000000000000004 = {isa = PBXFileReference; explicitFileType = "wrapper.app-extension"; path = GameWidgets.appex; sourceTree = BUILT_PRODUCTS_DIR; };
		ABC012340000000000000005 = {isa = PBXBuildFile; fileRef = ABC012340000000000000004; settings = {ATTRIBUTES = (RemoveHeadersOnCopy, ); }; };
		ABC012340000000000000006 = {isa = PBXCopyFilesBuildPhase; buildActionMask = 2147483647; dstPath = ""; dstSubfolderSpec = 13; files = (ABC012340000000000000005, ); name = "Embed App Extensions"; runOnlyForDeploymentPostprocessing = 0; };
		ABC012340000000000000007 = {isa = PBXSourcesBuildPhase; buildActionMask = 2147483647; files = (ABC012340000000000000003, ); runOnlyForDeploymentPostprocessing = 0; };
		ABC012340000000000000008 = {isa = PBXNativeTarget; buildConfigurationList = ABC012340000000000000009; buildPhases = (ABC012340000000000000007, ); buildRules = (); dependencies = (); name = GameWidgets; productName = GameWidgets; productReference = ABC012340000000000000004; productType = "com.apple.product-type.app-extension"; };
		ABC012340000000000000009 = {isa = XCConfigurationList; buildConfigurations = (ABC01234000000000000000A, ABC01234000000000000000B, ); defaultConfigurationIsVisible = 0; defaultConfigurationName = Release; };
		ABC01234000000000000000C = {isa = PBXTargetDependency; target = ABC012340000000000000008; targetProxy = ABC01234000000000000000D; };
		ABC01234000000000000000D = {isa = PBXContainerItemProxy; containerPortal = D0BCFE2C18AEBDA2004A7AAE; proxyType = 1; remoteGlobalIDString = ABC012340000000000000008; remoteInfo = GameWidgets; };
)PBX";
	const int family = p_preset->get("application/targeted_device_family");
	for (int i = 0; i < 2; i++) {
		objects += vformat(R"PBX(
		ABC01234000000000000000%s = {
			isa = XCBuildConfiguration;
			buildSettings = {
				APPLICATION_EXTENSION_API_ONLY = YES;
				CODE_SIGN_ENTITLEMENTS = GameWidgets.entitlements;
				CODE_SIGN_STYLE = Automatic;
				DEVELOPMENT_TEAM = "%s";
				INFOPLIST_FILE = GameWidgets.plist;
				IPHONEOS_DEPLOYMENT_TARGET = 15.0;
				LD_RUNPATH_SEARCH_PATHS = "$(inherited) @executable_path/Frameworks @executable_path/../../Frameworks";
				OTHER_LDFLAGS = "";
				PRODUCT_BUNDLE_IDENTIFIER = "%s.widgets";
				PRODUCT_NAME = GameWidgets;
				SDKROOT = iphoneos;
				SKIP_INSTALL = YES;
				SWIFT_ACTIVE_COMPILATION_CONDITIONS = PURR_WIDGET;
				SWIFT_VERSION = 5.0;
				TARGETED_DEVICE_FAMILY = "%s";
			};
			name = %s;
		};
)PBX", i ? "B" : "A", team, bundle, family == 0 ? "1" : family == 1 ? "2" : "1,2", i ? "Release" : "Debug");
	}
	pbx = pbx.replace(app_sources, app_sources + "\n\t\t\t\tABC012340000000000000002,")
				  .replace(products, products + "\n\t\t\t\tABC012340000000000000004,")
				  .replace("targets = (", "targets = (ABC012340000000000000008,")
				  .replace("dependencies = (", "dependencies = (ABC01234000000000000000C,")
				  .replace("/* Embed Frameworks */,", "/* Embed Frameworks */,\n\t\t\t\tABC012340000000000000006,")
				  .replace("objects = {", "objects = {" + objects);
	const String plist = vformat(R"XML(<?xml version="1.0" encoding="UTF-8"?>
<plist version="1.0"><dict>
<key>CFBundleDisplayName</key><string>Game status</string>
<key>CFBundleExecutable</key><string>$(EXECUTABLE_NAME)</string>
<key>CFBundleIdentifier</key><string>$(PRODUCT_BUNDLE_IDENTIFIER)</string>
<key>CFBundleName</key><string>$(PRODUCT_NAME)</string>
<key>CFBundlePackageType</key><string>XPC!</string>
<key>CFBundleShortVersionString</key><string>%s</string>
<key>CFBundleVersion</key><string>%s</string>
<key>NSExtension</key><dict><key>NSExtensionPointIdentifier</key><string>com.apple.widgetkit-extension</string></dict>
</dict></plist>
)XML", p_preset->get_version("application/short_version").xml_escape(), p_preset->get_version("application/version").xml_escape());
	return write_text(directory.path_join("GameWidgets.plist"), plist) &&
			write_text(directory.path_join("GameWidgets.entitlements"), "<plist version=\"1.0\"><dict><key>com.apple.security.application-groups</key><array><string>" + p_group.xml_escape() + "</string></array></dict></plist>") &&
			write_text(directory.path_join("GameStatus.swift"), String::utf8(GAME_STATUS).replace("__PURR_GROUP__", p_group)) &&
			write_text(project, pbx);
}

} // namespace

void PurrExportPlugin::_end_generate_apple_embedded_project(const String &p_path, bool) {
	const Ref<EditorExportPreset> preset = get_export_preset();
	ERR_FAIL_COND(preset.is_null());
	const String config = preset->get("application/storekit_configuration");
	if (!config.is_empty()) {
		const String scheme = p_path.get_basename() + ".xcodeproj/xcshareddata/xcschemes/" + p_path.get_file().get_basename() + ".xcscheme";
		const String original = FileAccess::get_file_as_string(scheme);
		const String replacement = "   <StoreKitConfigurationFileReference identifier=\"../../Local.storekit\"/>\n   </LaunchAction>";
		if (!original.contains("</LaunchAction>") || !write_text(p_path.get_base_dir().path_join("Local.storekit"), FileAccess::get_file_as_string(config)) ||
				!write_text(scheme, original.replace("</LaunchAction>", replacement))) {
			preset->get_platform()->add_message(EditorExportPlatform::EXPORT_MESSAGE_ERROR, "StoreKit", "Could not configure the generated Xcode launch scheme.");
		}
	}
	if (preset->get_platform()->get_os_name() == "iOS") {
		const String group = preset->get("application/widget_group");
		if (!group.is_empty() && !add_widget(preset, p_path, group)) {
			preset->get_platform()->add_message(EditorExportPlatform::EXPORT_MESSAGE_ERROR, "WidgetKit", "Could not generate GameWidgets. Check the output directory and use the matching Purr Xcode template.");
		}
	}
}
