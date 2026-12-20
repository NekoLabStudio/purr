#pragma once

#include "editor/export/editor_export_plugin.h"

// Adds what Purr's modules need at run time to every export, so games never add it by hand.
class PurrExportPlugin : public EditorExportPlugin {
	GDSOFTCLASS(PurrExportPlugin, EditorExportPlugin);

	void _export_sdks(bool p_debug);
	bool _play_games_export(const Ref<EditorExportPlatform> &p_platform) const;
	bool _google_play_export(const Ref<EditorExportPlatform> &p_platform) const;

protected:
	virtual void _end_generate_apple_embedded_project(const String &p_path, bool p_will_build_archive) override;
	virtual void _export_begin(const HashSet<String> &p_features, bool p_debug, const String &p_path, int p_flags) override;

public:
	void setup_sdk_paths();
	void update_sdk_paths();
	void _get_export_options(const Ref<EditorExportPlatform> &p_platform, List<EditorExportPlatform::ExportOption> *r_options) const override;
	String _get_export_option_warning(const Ref<EditorExportPlatform> &p_platform, const String &p_name) const override;
	virtual bool supports_platform(const Ref<EditorExportPlatform> &p_platform) const override;
	virtual Dictionary _get_export_options_overrides(const Ref<EditorExportPlatform> &p_platform) const override;
	virtual String get_name() const override { return "Purr"; }

	// Google Play Games: its plugin, the SDK and the game's application ID, in Android exports
	// when play_games/app_id is set.
	virtual PackedStringArray get_android_libraries(const Ref<EditorExportPlatform> &p_platform, bool p_debug) const override;
	virtual PackedStringArray get_android_dependencies(const Ref<EditorExportPlatform> &p_platform, bool p_debug) const override;
	virtual String get_android_manifest_element_contents(const Ref<EditorExportPlatform> &p_platform, bool p_debug) const override;
	virtual String get_android_manifest_application_element_contents(const Ref<EditorExportPlatform> &p_platform, bool p_debug) const override;
};
