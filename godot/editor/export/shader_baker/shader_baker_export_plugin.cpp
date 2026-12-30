/**************************************************************************/
/*  shader_baker_export_plugin.cpp                                        */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             GODOT ENGINE                               */
/*                        https://godotengine.org                         */
/**************************************************************************/
/* Copyright (c) 2014-present Godot Engine contributors (see AUTHORS.md). */
/* Copyright (c) 2007-2014 Juan Linietsky, Ariel Manzur.                  */
/*                                                                        */
/* Permission is hereby granted, free of charge, to any person obtaining  */
/* a copy of this software and associated documentation files (the        */
/* "Software"), to deal in the Software without restriction, including    */
/* without limitation the rights to use, copy, modify, merge, publish,    */
/* distribute, sublicense, and/or sell copies of the Software, and to     */
/* permit persons to whom the Software is furnished to do so, subject to  */
/* the following conditions:                                              */
/*                                                                        */
/* The above copyright notice and this permission notice shall be         */
/* included in all copies or substantial portions of the Software.        */
/*                                                                        */
/* THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,        */
/* EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF     */
/* MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. */
/* IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY   */
/* CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,   */
/* TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE      */
/* SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.                 */
/**************************************************************************/

#include "shader_baker_export_plugin.h"

#include "core/config/engine.h"
#include "core/config/project_settings.h"
#include "core/io/dir_access.h"
#include "core/io/resource_loader.h"
#include "core/io/resource_saver.h"
#include "core/string/string_builder.h"
#include "core/version.h"
#include "editor/editor_node.h"
#include "editor/import/resource_importer_shader_file.h"
#include "scene/3d/label_3d.h"
#include "scene/3d/sprite_3d.h"
#include "scene/3d/trail_3d.h"
#include "scene/resources/shader.h"
#include "servers/rendering/renderer_rd/environment/fog.h"
#include "servers/rendering/renderer_rd/renderer_scene_render_rd.h"
#include "servers/rendering/renderer_rd/storage_rd/material_storage.h"
#include "servers/rendering/rendering_device_binds.h"
#include "servers/rendering/rendering_shader_container.h"

// Ensure that AlphaCut is the same between the two classes so we can share the code to detect transparency.
static_assert(ENUM_MEMBERS_EQUAL(SpriteBase3D::ALPHA_CUT_DISABLED, Label3D::ALPHA_CUT_DISABLED));
static_assert(ENUM_MEMBERS_EQUAL(SpriteBase3D::ALPHA_CUT_DISCARD, Label3D::ALPHA_CUT_DISCARD));
static_assert(ENUM_MEMBERS_EQUAL(SpriteBase3D::ALPHA_CUT_OPAQUE_PREPASS, Label3D::ALPHA_CUT_OPAQUE_PREPASS));
static_assert(ENUM_MEMBERS_EQUAL(SpriteBase3D::ALPHA_CUT_HASH, Label3D::ALPHA_CUT_HASH));
static_assert(ENUM_MEMBERS_EQUAL(SpriteBase3D::ALPHA_CUT_MAX, Label3D::ALPHA_CUT_MAX));

String ShaderBakerExportPlugin::get_name() const {
	return "ShaderBaker";
}

bool ShaderBakerExportPlugin::_is_active(const Vector<String> &p_features) const {
	// Shader baker should only work when a RendererRD driver is active, as the embedded shaders won't be found otherwise.
	return RendererSceneRenderRD::get_singleton() != nullptr && RendererRD::MaterialStorage::get_singleton() != nullptr && p_features.has("shader_baker");
}

bool ShaderBakerExportPlugin::_initialize_container_format(const Ref<EditorExportPlatform> &p_platform, const Ref<EditorExportPreset> &p_preset) {
	shader_container_driver = p_preset->get_project_setting("rendering/rendering_device/driver");
	ERR_FAIL_COND_V_MSG(shader_container_driver.is_empty(), false, "Invalid `rendering/rendering_device/driver` setting, disabling shader baking.");

	for (Ref<ShaderBakerExportPluginPlatform> platform : platforms) {
		if (platform->matches_driver(shader_container_driver)) {
			shader_container_format = platform->create_shader_container_format(p_platform, p_preset);
			ERR_FAIL_NULL_V_MSG(shader_container_format, false, "Unable to create shader container format for the export platform.");
			return true;
		}
	}

	return false;
}

void ShaderBakerExportPlugin::_finish_pending_groups() {
	while (first_pending_group < shader_group_items.size()) {
		_finish_group(shader_group_items[first_pending_group++]);
	}
	first_pending_group = 0;
}

void ShaderBakerExportPlugin::_export_end() {
	// A cancelled file transfer can exit before _end_customize_resources.
	// Drain workers before their container is freed or a new export begins.
	if (shader_container_format) {
		tasks_cancelled = true;
		_finish_pending_groups();
		_cleanup_container_format();
	}
}

void ShaderBakerExportPlugin::_cleanup_container_format() {
	shader_paths_processed.clear();
	material_paths.clear();
	shader_work_results.clear();
	shader_group_items.clear();
	if (shader_container_format != nullptr) {
		memdelete(shader_container_format);
		shader_container_format = nullptr;
	}
}

bool ShaderBakerExportPlugin::_initialize_cache_directory() {
	shader_cache_export_path = get_export_base_path().path_join("shader_baker").path_join(shader_cache_platform_name).path_join(shader_container_driver);

	if (!DirAccess::dir_exists_absolute(shader_cache_export_path)) {
		Error err = DirAccess::make_dir_recursive_absolute(shader_cache_export_path);
		ERR_FAIL_COND_V_MSG(err != OK, false, "Can't create shader cache folder for exporting.");
	}

	return true;
}

bool ShaderBakerExportPlugin::_begin_customize_resources(const Ref<EditorExportPlatform> &p_platform, const Vector<String> &p_features) {
	if (!_is_active(p_features)) {
		return false;
	}

	if (Engine::get_singleton()->is_generate_spirv_debug_info_enabled()) {
		WARN_PRINT("Shader baker can't generate a compatible shader when run with --generate-spirv-debug-info. Restart the editor without this argument if you want to bake shaders.");
		return false;
	}

	if (!_initialize_container_format(p_platform, get_export_preset())) {
		return false;
	}

	shader_cache_export_path.clear();
	shader_cache_platform_name = p_platform->get_os_name();
	shader_cache_renderer_name = RendererSceneRenderRD::get_singleton()->get_name();
	tasks_processed = 0;
	tasks_total = 0;
	tasks_cancelled = false;

	StringBuilder to_hash;
	to_hash.append("[GodotVersionNumber]");
	to_hash.append(GODOT_VERSION_NUMBER);
	to_hash.append("[GodotVersionHash]");
	to_hash.append(GODOT_VERSION_HASH);
	// The exporter's resource cache also controls visits to saved materials.
	// Each target needs its own set, even when exporting from the same editor.
	to_hash.append("[ShaderTarget]");
	to_hash.append(shader_cache_platform_name);
	to_hash.append(shader_container_driver);
	if (shader_container_driver == "metal") {
		const bool strip_debug = ProjectSettings::get_singleton()->get_setting_with_override_and_custom_features("rendering/shader_compiler/shader_cache/strip_debug", p_features);
		shader_container_format->set_strip_debug(strip_debug);
		if (strip_debug) {
			to_hash.append("[StripShaderSource]");
		}
		for (const char *option : { "application/min_macos_version_arm64", "application/min_ios_version", "application/min_visionos_version", "application/min_tvos_version" }) {
			const Variant minimum = get_export_preset()->get(option);
			if (minimum.get_type() != Variant::NIL) {
				to_hash.append(String(minimum));
			}
		}
	}
	to_hash.append("[Renderer]");
	to_hash.append(shader_cache_renderer_name);

	BitField<RenderingShaderLibrary::FeatureBits> renderer_features = {};
	renderer_features.set_flag(RenderingShaderLibrary::FEATURE_ADVANCED_BIT);
#ifndef XR_DISABLED
	bool xr_enabled = GLOBAL_GET("xr/shaders/enabled");
	if (xr_enabled) {
		renderer_features.set_flag(RenderingShaderLibrary::FEATURE_MULTIVIEW_BIT);
	}
#endif // XR_DISABLED

	int vrs_mode = GLOBAL_GET("rendering/vrs/mode");
	if (vrs_mode != 0) {
		renderer_features.set_flag(RenderingShaderLibrary::FEATURE_VRS_BIT);
	}

	// Both FP16 and FP32 variants should be included.
	renderer_features.set_flag(RenderingShaderLibrary::FEATURE_FP16_BIT);
	renderer_features.set_flag(RenderingShaderLibrary::FEATURE_FP32_BIT);

	to_hash.append("[Features]");
	to_hash.append(itos(renderer_features));
	customization_configuration_hash = to_hash.as_string().hash64();
	RendererSceneRenderRD::get_singleton()->enable_features(renderer_features);
	return true;
}

void ShaderBakerExportPlugin::_export_file(const String &p_path, const String &p_type, const HashSet<String> &p_features) {
	if (!shader_container_format || !p_features.has("shader_baker")) {
		return;
	}

	// The exporter only assigns the target-specific directory after the
	// customization plugins have returned their configuration hashes.
	if (shader_cache_export_path.is_empty()) {
		_initialize_cache_directory();
		_bake_embedded();
	}

	// File timestamps miss changes to nested includes. Revisit the shader
	// even when the scene and material are cached. The compiled group key
	// covers the expanded source, including the active preprocessor branches.
	if (p_type == "Shader") {
		Ref<Shader> shader = ResourceLoader::load(p_path, "Shader", ResourceFormatLoader::CACHE_MODE_IGNORE);
		if (shader.is_valid()) {
			_customize_resource(shader, p_path);
		}
	} else if (p_type == "RDShaderFile" && p_path.get_extension() == "glsl") {
		_bake_compute_file(p_path);
	}
}

void ShaderBakerExportPlugin::_bake_compute_file(const String &p_path) {
	// A .glslinc edit does not update the main file's timestamp. Read through
	// the importer so the packaged SPIR-V and native code always agree.
	Ref<RDShaderFile> source;
	const Error err = ResourceImporterShaderFile::read_shader(p_path, source);
	ERR_FAIL_COND_MSG(err != OK, vformat("Failed to read shader file for export: %s", p_path));
	const TypedArray<StringName> versions = source->get_version_list();
	if (versions.is_empty() || source->get_spirv(versions[0])->get_stage_bytecode(RD::SHADER_STAGE_COMPUTE).is_empty()) {
		return;
	}

	const String path = get_export_base_path().path_join("compute-" + p_path.md5_text() + ".res");
	Ref<RDShaderFile> previous;
	if (FileAccess::exists(path)) {
		previous = ResourceLoader::load(path, "RDShaderFile", ResourceFormatLoader::CACHE_MODE_IGNORE);
	}

	const TypedArray<StringName> prior_versions = previous.is_valid() ? previous->get_version_list() : TypedArray<StringName>();
	for (int i = 0; i < versions.size(); i++) {
		const StringName version = versions[i];
		Ref<RDShaderSPIRV> program = source->get_spirv(version);
		if (prior_versions.has(version)) {
			const Ref<RDShaderSPIRV> old = previous->get_spirv(version);
			const PackedByteArray binary = old->get_baked_binary(shader_container_driver);
			if (!binary.is_empty() && program->get_stage_bytecode(RD::SHADER_STAGE_COMPUTE) == old->get_stage_bytecode(RD::SHADER_STAGE_COMPUTE)) {
				program->set_baked_binary(shader_container_driver, binary);
				continue;
			}
		}

		Ref<RenderingShaderContainer> container = shader_container_format->create_container();
		const Vector<RD::ShaderStageSPIRVData> stages = program->get_stages();
		const String name = p_path.get_file().get_basename().validate_filename();
		if (container->set_code_from_spirv(name, stages) && !container->requires_runtime_compilation()) {
			program->set_baked_binary(shader_container_driver, container->to_bytes());
			print_verbose(vformat("Baked compute shader: %s (%s)", p_path, version));
		}
	}

	// Remap only the export. Keep imported resources portable across drivers.
	const Error save_error = ResourceSaver::save(source, path);
	ERR_FAIL_COND_MSG(save_error != OK, vformat("Failed to save baked compute shader: %s", p_path));
	add_file(path, FileAccess::get_file_as_bytes(path), true);
}

void ShaderBakerExportPlugin::_bake_embedded() {
	// Include all shaders created by renderers and effects.
	ShaderRD::shaders_embedded_set_lock();
	const ShaderRD::ShaderVersionPairSet &pair_set = ShaderRD::shaders_embedded_set_get();
	for (Pair<ShaderRD *, RID> pair : pair_set) {
		_customize_shader_version(pair.first, pair.second);
	}

	ShaderRD::shaders_embedded_set_unlock();

	// Include all shaders created by embedded materials.
	RendererRD::MaterialStorage *material_storage = RendererRD::MaterialStorage::get_singleton();
	auto bake_shader = [this, material_storage](RID p_shader) {
		RendererRD::MaterialStorage::ShaderData *shader_data = material_storage->shader_get_data(p_shader);
		if (shader_data != nullptr) {
			Pair<ShaderRD *, RID> shader_version_pair = shader_data->get_native_shader_and_version();
			if (shader_version_pair.first != nullptr) {
				_customize_shader_version(shader_version_pair.first, shader_version_pair.second);
			}
		}
	};

	material_storage->shader_embedded_set_lock();
	for (RID rid : material_storage->shader_embedded_set_get()) {
		bake_shader(rid);
	}
	material_storage->shader_embedded_set_unlock();

#ifndef _3D_DISABLED
	// Registered at startup as ordinary Shader resources, outside the renderer's embedded set.
	for (const Ref<Shader> &shader : Trail3D::get_builtin_shaders()) {
		if (shader.is_valid()) {
			bake_shader(shader->get_rid());
		}
	}
#endif
}

bool ShaderBakerExportPlugin::_begin_customize_scenes(const Ref<EditorExportPlatform> &p_platform, const Vector<String> &p_features) {
	if (!_is_active(p_features)) {
		return false;
	}

	if (shader_container_format == nullptr) {
		// Resource customization failed to initialize.
		return false;
	}

	return true;
}

void ShaderBakerExportPlugin::_end_customize_resources() {
	if (shader_cache_export_path.is_empty()) {
		_initialize_cache_directory();
		_bake_embedded();
	}

	// Run a progress bar that waits for all shader baking tasks to finish.
	print_verbose(vformat("Shader baker queued %d variants for %d shader groups.", tasks_total, shader_group_items.size()));
	bool progress_active = true;
	EditorProgress editor_progress("baking_shaders", TTR("Baking shaders"), MAX(1U, tasks_total));
	editor_progress.step("Baking...", 0);
	while (progress_active) {
		uint32_t tasks_for_progress = 0;
		{
			MutexLock lock(tasks_mutex);
			if (tasks_processed >= tasks_total) {
				progress_active = false;
			} else {
				tasks_condition.wait(lock);
				tasks_for_progress = tasks_processed;
			}
		}

		if (progress_active && editor_progress.step("Baking...", tasks_for_progress)) {
			// User skipped the shader baker, we just don't pack the shaders in the project.
			tasks_cancelled = true;
			progress_active = false;
		}
	}

	_finish_pending_groups();

	if (!tasks_cancelled) {
		// Only attach the compiled groups once all resource remaps have finished.
		const String shader_cache_user_dir = ShaderRD::get_shader_cache_user_dir();
		for (const ShaderGroupItem &group_item : shader_group_items) {
			add_file(shader_cache_user_dir.path_join(group_item.cache_path), group_item.cached_bytes, false);
		}

		String file_cache_path = shader_cache_export_path.path_join("file_cache");
		Ref<FileAccess> cache_list_access = FileAccess::open(file_cache_path, FileAccess::READ_WRITE);
		if (cache_list_access.is_null()) {
			cache_list_access = FileAccess::open(file_cache_path, FileAccess::WRITE);
		}

		if (cache_list_access.is_valid()) {
			String cache_list_line;
			while (cache_list_line = cache_list_access->get_line(), !cache_list_line.is_empty()) {
				// Only add if it wasn't already added.
				if (!shader_paths_processed.has(cache_list_line)) {
					PackedByteArray cache_file_bytes = FileAccess::get_file_as_bytes(shader_cache_export_path.path_join(cache_list_line));
					if (!cache_file_bytes.is_empty()) {
						add_file(shader_cache_user_dir.path_join(cache_list_line), cache_file_bytes, false);
					}
				}

				material_paths.erase(cache_list_line);
			}

			// Only persist groups that can be skipped by resource customization.
			// Embedded and standalone shaders are visited on every export.
			for (const String &shader_path : material_paths) {
				cache_list_access->store_line(shader_path);
			}

			cache_list_access->close();
		}
	}

	_cleanup_container_format();
}

Ref<Resource> ShaderBakerExportPlugin::_customize_resource(const Ref<Resource> &p_resource, const String &p_path) {
	RendererRD::MaterialStorage *singleton = RendererRD::MaterialStorage::get_singleton();
	DEV_ASSERT(singleton != nullptr);

	// Scripts can assign a shader without ever saving a ShaderMaterial.
	// _customize_shader_version deduplicates by the compiled group's cache path.
	bool retain = true;
	RendererRD::MaterialStorage::ShaderData *shader_data = nullptr;
	if (Shader *shader = Object::cast_to<Shader>(p_resource.ptr())) {
		retain = shader->get_class() != "Shader" || (p_path.is_empty() && !shader->get_path().is_resource_file());
		RID rid = shader->get_rid();
		if (rid.is_valid()) {
			shader_data = singleton->shader_get_data(rid);
		}
	} else if (Material *material = Object::cast_to<Material>(p_resource.ptr())) {
		if (ShaderMaterial *shader_material = Object::cast_to<ShaderMaterial>(material)) {
			const Ref<Shader> shader = shader_material->get_shader();
			retain = shader.is_null() || !shader->get_path().is_resource_file() || shader->get_class() != "Shader";
		}
		RID rid = material->get_rid();
		if (rid.is_valid()) {
			shader_data = singleton->material_get_shader_data(rid);
		}
	}

	if (shader_data) {
		Pair<ShaderRD *, RID> shader_version_pair = shader_data->get_native_shader_and_version();
		if (shader_version_pair.first) {
			_customize_shader_version(shader_version_pair.first, shader_version_pair.second, retain);
		}
	}

	return Ref<Resource>();
}

Node *ShaderBakerExportPlugin::_customize_scene(Node *p_root, const String &p_path) {
	LocalVector<Node *> nodes_to_visit;
	nodes_to_visit.push_back(p_root);
	while (!nodes_to_visit.is_empty()) {
		// Visit all nodes recursively in the scene to find the Label3Ds and Sprite3Ds.
		Node *node = nodes_to_visit[nodes_to_visit.size() - 1];
		nodes_to_visit.remove_at(nodes_to_visit.size() - 1);

		Label3D *label_3d = Object::cast_to<Label3D>(node);
		Sprite3D *sprite_3d = Object::cast_to<Sprite3D>(node);
		if (label_3d != nullptr || sprite_3d != nullptr) {
			// Create materials for Label3D and Sprite3D, which are normally generated at runtime on demand.
			HashMap<StringName, Variant> properties;

			// These must match the defaults set by Sprite3D/Label3D.
			properties["transparent"] = true; // Label3D doesn't have this property, but it is always true anyway.
			properties["shaded"] = false;
			properties["double_sided"] = true;
			properties["no_depth_test"] = false;
			properties["fixed_size"] = false;
			properties["billboard"] = StandardMaterial3D::BILLBOARD_DISABLED;
			properties["texture_filter"] = StandardMaterial3D::TEXTURE_FILTER_LINEAR_WITH_MIPMAPS;
			properties["alpha_antialiasing_mode"] = StandardMaterial3D::ALPHA_ANTIALIASING_OFF;
			properties["alpha_cut"] = SpriteBase3D::ALPHA_CUT_DISABLED;

			List<PropertyInfo> property_list;
			node->get_property_list(&property_list);
			for (const PropertyInfo &info : property_list) {
				bool valid = false;
				Variant property = node->get(info.name, &valid);
				if (valid) {
					properties[info.name] = property;
				}
			}

			// This must follow the logic in Sprite3D::draw_texture_rect().
			BaseMaterial3D::Transparency mat_transparency = BaseMaterial3D::Transparency::TRANSPARENCY_DISABLED;
			if (properties["transparent"]) {
				SpriteBase3D::AlphaCutMode acm = SpriteBase3D::AlphaCutMode(int(properties["alpha_cut"]));
				if (acm == SpriteBase3D::ALPHA_CUT_DISCARD) {
					mat_transparency = BaseMaterial3D::Transparency::TRANSPARENCY_ALPHA_SCISSOR;
				} else if (acm == SpriteBase3D::ALPHA_CUT_OPAQUE_PREPASS) {
					mat_transparency = BaseMaterial3D::Transparency::TRANSPARENCY_ALPHA_DEPTH_PRE_PASS;
				} else if (acm == SpriteBase3D::ALPHA_CUT_HASH) {
					mat_transparency = BaseMaterial3D::Transparency::TRANSPARENCY_ALPHA_HASH;
				} else {
					mat_transparency = BaseMaterial3D::Transparency::TRANSPARENCY_ALPHA;
				}
			}

			StandardMaterial3D::BillboardMode billboard_mode = StandardMaterial3D::BillboardMode(int(properties["billboard"]));
			Ref<Material> sprite_3d_material = StandardMaterial3D::get_material_for_2d(bool(properties["shaded"]), mat_transparency, bool(properties["double_sided"]), billboard_mode == StandardMaterial3D::BILLBOARD_ENABLED, billboard_mode == StandardMaterial3D::BILLBOARD_FIXED_Y, false, bool(properties["no_depth_test"]), bool(properties["fixed_size"]), BaseMaterial3D::TextureFilter(int(properties["texture_filter"])), BaseMaterial3D::AlphaAntiAliasing(int(properties["alpha_antialiasing_mode"])));
			_customize_resource(sprite_3d_material, String());

			if (label_3d != nullptr) {
				// Generate variants with and without MSDF support since we don't have access to the font here.
				Ref<Material> label_3d_material = StandardMaterial3D::get_material_for_2d(bool(properties["shaded"]), mat_transparency, bool(properties["double_sided"]), billboard_mode == StandardMaterial3D::BILLBOARD_ENABLED, billboard_mode == StandardMaterial3D::BILLBOARD_FIXED_Y, true, bool(properties["no_depth_test"]), bool(properties["fixed_size"]), BaseMaterial3D::TextureFilter(int(properties["texture_filter"])), BaseMaterial3D::AlphaAntiAliasing(int(properties["alpha_antialiasing_mode"])));
				_customize_resource(label_3d_material, String());
			}
		}

		// Visit children.
		int child_count = node->get_child_count();
		for (int i = 0; i < child_count; i++) {
			nodes_to_visit.push_back(node->get_child(i));
		}
	}

	return nullptr;
}

uint64_t ShaderBakerExportPlugin::_get_customization_configuration_hash() const {
	return customization_configuration_hash;
}

void ShaderBakerExportPlugin::_customize_shader_version(ShaderRD *p_shader, RID p_version, bool p_retain) {
	const int64_t variant_count = p_shader->get_variant_count();
	const int64_t group_count = p_shader->get_group_count();
	// A Vulkan target may have different image atomics and memory model support.
	// Build all four fog groups offline without enabling them on the editor's GPU.
	const RendererRD::Fog *fog = RendererRD::Fog::get_singleton();
	const bool bake_all_fog_groups = shader_container_driver == "vulkan" && fog && fog->owns_volume_shader(p_shader);
	for (int64_t i = 0; i < group_count; i++) {
		if (!bake_all_fog_groups && !p_shader->is_group_enabled(i)) {
			continue;
		}

		String cache_path = p_shader->version_get_cache_file_relative_path(p_version, i, shader_container_driver);
		if (p_retain) {
			material_paths.insert(cache_path);
		}
		if (shader_paths_processed.has(cache_path)) {
			continue;
		}

		shader_paths_processed.insert(cache_path);

		// Bound the generated sources queued for workers. Commit each finished
		// group to the export cache so an interrupted bake can reuse it.
		constexpr uint32_t MAX_PENDING_GROUPS = 24;
		while (shader_group_items.size() - first_pending_group >= MAX_PENDING_GROUPS) {
			_finish_group(shader_group_items[first_pending_group++]);
		}

		ShaderGroupItem group;
		group.cache_path = cache_path;
		const String cache_file = shader_cache_export_path.path_join(cache_path);
		if (FileAccess::exists(cache_file)) {
			const PackedByteArray bytes = FileAccess::get_file_as_bytes(cache_file);
			if (p_shader->is_baked_group_complete(i, bytes)) {
				group.cached_bytes = bytes;
				shader_group_items.push_back(group);
				continue;
			}
		}

		group.variants = p_shader->get_group_to_variants(i);
		{
			MutexLock lock(shader_work_results_mutex);
			shader_work_results[cache_path].variant_data.resize(variant_count);
		}

		for (int variant : group.variants) {
			if (!p_shader->is_variant_enabled(variant)) {
				continue;
			}

			WorkItem work_item;
			work_item.cache_path = cache_path;
			work_item.shader_name = p_shader->get_name();
			work_item.stage_sources = p_shader->version_build_variant_stage_sources(p_version, variant);
			work_item.dynamic_buffers = p_shader->get_dynamic_buffers();
			work_item.variant = variant;

			WorkerThreadPool::TaskID task_id = WorkerThreadPool::get_singleton()->add_template_task(this, &ShaderBakerExportPlugin::_process_work_item, work_item);
			group.variant_tasks.push_back(task_id);
			tasks_total++;
		}
		shader_group_items.push_back(group);
	}
}

void ShaderBakerExportPlugin::_finish_group(ShaderGroupItem &p_item) {
	if (!p_item.cached_bytes.is_empty()) {
		return;
	}
	for (WorkerThreadPool::TaskID task_id : p_item.variant_tasks) {
		WorkerThreadPool::get_singleton()->wait_for_task_completion(task_id);
	}
	p_item.variant_tasks.clear();

	WorkResult work_result;
	{
		MutexLock lock(shader_work_results_mutex);
		work_result = shader_work_results[p_item.cache_path];
		shader_work_results.erase(p_item.cache_path);
	}
	if (tasks_cancelled) {
		return;
	}

	p_item.cached_bytes = ShaderRD::save_shader_cache_bytes(p_item.variants, work_result.variant_data);
	p_item.variants.clear();
	const String cache_file_path = shader_cache_export_path.path_join(p_item.cache_path);
	DirAccess::make_dir_recursive_absolute(cache_file_path.get_base_dir());
	Ref<FileAccess> cache_file_access = FileAccess::open(cache_file_path, FileAccess::WRITE);
	if (cache_file_access.is_valid()) {
		cache_file_access->store_buffer(p_item.cached_bytes);
	}
}

void ShaderBakerExportPlugin::_process_work_item(WorkItem p_work_item) {
	if (!tasks_cancelled) {
		// Only process the item if the tasks haven't been cancelled by the user yet.
		Vector<RD::ShaderStageSPIRVData> spirv_data = ShaderRD::compile_stages(p_work_item.stage_sources, p_work_item.dynamic_buffers);
		if (unlikely(spirv_data.is_empty())) {
			ERR_PRINT("Unable to retrieve SPIR-V data for shader.");
		} else {
			Ref<RenderingShaderContainer> shader_container = shader_container_format->create_container();

			// Compile shader binary from SPIR-V.
			bool code_compiled = shader_container->set_code_from_spirv(p_work_item.shader_name, spirv_data);
			if (unlikely(!code_compiled)) {
				ERR_PRINT("Failed to compile code to native for SPIR-V.");
			} else {
				PackedByteArray shader_bytes = shader_container->to_bytes();
				{
					MutexLock lock(shader_work_results_mutex);
					shader_work_results[p_work_item.cache_path].variant_data.ptrw()[p_work_item.variant] = shader_bytes;
				}
			}
		}
	}

	{
		MutexLock lock(tasks_mutex);
		tasks_processed++;
	}

	tasks_condition.notify_one();
}

ShaderBakerExportPlugin::ShaderBakerExportPlugin() {
	// Do nothing.
}

ShaderBakerExportPlugin::~ShaderBakerExportPlugin() {
	// Do nothing.
}

void ShaderBakerExportPlugin::add_platform(Ref<ShaderBakerExportPluginPlatform> p_platform) {
	platforms.push_back(p_platform);
}

void ShaderBakerExportPlugin::remove_platform(Ref<ShaderBakerExportPluginPlatform> p_platform) {
	platforms.erase(p_platform);
}
