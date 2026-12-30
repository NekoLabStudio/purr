/**************************************************************************/
/*  taa.cpp                                                               */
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

#include "taa.h"

#include "servers/rendering/renderer_rd/effects/copy_effects.h"
#include "servers/rendering/renderer_rd/storage_rd/material_storage.h"
#include "servers/rendering/renderer_rd/uniform_set_cache_rd.h"

using namespace RendererRD;

TAA::TAA() {
	Vector<String> taa_modes;
	taa_modes.push_back("\n#define MODE_TAA_RESOLVE");
	taa_shader.initialize(taa_modes);
	shader_version = taa_shader.version_create();
	pipeline = RD::get_singleton()->compute_pipeline_create(taa_shader.version_get_shader(shader_version, 0));
}

TAA::~TAA() {
	taa_shader.version_free(shader_version);
}

void TAA::resolve(RID p_frame, RID p_temp, RID p_depth, RID p_velocity, RID p_prev_velocity, RID p_next_velocity, RID p_history, Size2 p_resolution, float p_z_near, float p_z_far) {
	UniformSetCacheRD *uniform_set_cache = UniformSetCacheRD::get_singleton();
	ERR_FAIL_NULL(uniform_set_cache);
	MaterialStorage *material_storage = MaterialStorage::get_singleton();
	ERR_FAIL_NULL(material_storage);

	RID shader = taa_shader.version_get_shader(shader_version, 0);
	ERR_FAIL_COND(shader.is_null());

	RID default_sampler = material_storage->sampler_rd_get_default(RSE::CANVAS_ITEM_TEXTURE_FILTER_LINEAR, RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);

	float base_variance = 1.1f;
	float base_variance_min = 0.75f;
	float base_variance_max = 1.00f;
	float variance_scale = 1080.0f / p_resolution.height; // 1080p taken as baseline for calculation, as this is most commonly used resolution

	TAAResolvePushConstant push_constant;
	memset(&push_constant, 0, sizeof(TAAResolvePushConstant));
	push_constant.resolution_width = p_resolution.width;
	push_constant.resolution_height = p_resolution.height;
	push_constant.disocclusion_threshold = 2.5f; // If velocity changes by less than this amount of texels we can retain the accumulation buffer.
	push_constant.variance_dynamic = CLAMP(base_variance * variance_scale, base_variance_min, base_variance_max); // Variance dynamically scales based on resolution

	RD::ComputeListID compute_list = RD::get_singleton()->compute_list_begin();
	RD::get_singleton()->compute_list_bind_compute_pipeline(compute_list, pipeline);

	RD::Uniform u_frame_source(RD::UNIFORM_TYPE_IMAGE, 0, { p_frame });
	RD::Uniform u_depth(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 1, { default_sampler, p_depth });
	RD::Uniform u_velocity(RD::UNIFORM_TYPE_IMAGE, 2, { p_velocity });
	RD::Uniform u_prev_velocity(RD::UNIFORM_TYPE_IMAGE, 3, { p_prev_velocity });
	RD::Uniform u_history(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 4, { default_sampler, p_history });
	RD::Uniform u_frame_dest(RD::UNIFORM_TYPE_IMAGE, 5, { p_temp });
	RD::Uniform u_next_velocity(RD::UNIFORM_TYPE_IMAGE, 6, { p_next_velocity });

	RD::get_singleton()->compute_list_bind_uniform_set(compute_list, uniform_set_cache->get_cache(shader, 0, u_frame_source, u_depth, u_velocity, u_prev_velocity, u_history, u_frame_dest, u_next_velocity), 0);
	RD::get_singleton()->compute_list_set_push_constant(compute_list, &push_constant, sizeof(TAAResolvePushConstant));
	RD::get_singleton()->compute_list_dispatch_threads(compute_list, p_resolution.width, p_resolution.height, 1);
	RD::get_singleton()->compute_list_end();
}

static void _copy_texture_or_rect(CopyEffects *p_copy_effects, RID p_src, RID p_dst, Size2i p_size) {
	RD *rd = RD::get_singleton();
	const uint32_t src_bits = rd->texture_get_format(p_src).usage_bits;
	const uint32_t dst_bits = rd->texture_get_format(p_dst).usage_bits;
	if ((src_bits & RD::TEXTURE_USAGE_CAN_COPY_FROM_BIT) && (dst_bits & RD::TEXTURE_USAGE_CAN_COPY_TO_BIT)) {
		rd->texture_copy(p_src, p_dst, Vector3(0, 0, 0), Vector3(0, 0, 0), Vector3(p_size.x, p_size.y, 1), 0, 0, 0, 0);
	} else {
		p_copy_effects->copy_to_rect(p_src, p_dst, Rect2i(0, 0, p_size.x, p_size.y));
	}
}

void TAA::process(Ref<RenderSceneBuffersRD> p_render_buffers, RD::DataFormat p_format, float p_z_near, float p_z_far, bool p_copy_to_internal) {
	CopyEffects *copy_effects = CopyEffects::get_singleton();

	uint32_t view_count = p_render_buffers->get_view_count();
	Size2i internal_size = p_render_buffers->get_internal_size();

	ObjectID rb_id = p_render_buffers->get_instance_id();
	bool just_allocated = false;
	if (!p_render_buffers->has_texture(SNAME("taa"), SNAME("history_a"))) {
		uint32_t color_usage = RD::TEXTURE_USAGE_SAMPLING_BIT | RD::TEXTURE_USAGE_STORAGE_BIT | RD::TEXTURE_USAGE_CAN_COPY_FROM_BIT | RD::TEXTURE_USAGE_CAN_COPY_TO_BIT;
		uint32_t vel_usage = RD::TEXTURE_USAGE_STORAGE_BIT | RD::TEXTURE_USAGE_CAN_COPY_TO_BIT;

		p_render_buffers->create_texture(SNAME("taa"), SNAME("history_a"), p_format, color_usage);
		p_render_buffers->create_texture(SNAME("taa"), SNAME("history_b"), p_format, color_usage);
		p_render_buffers->create_texture(SNAME("taa"), SNAME("prev_velocity_a"), RD::DATA_FORMAT_R16G16_SFLOAT, vel_usage);
		p_render_buffers->create_texture(SNAME("taa"), SNAME("prev_velocity_b"), RD::DATA_FORMAT_R16G16_SFLOAT, vel_usage);

		history_parity[rb_id] = false;
		just_allocated = true;
	}

	bool &parity = history_parity[rb_id];
	const StringName read_history_name = parity ? SNAME("history_b") : SNAME("history_a");
	const StringName write_history_name = parity ? SNAME("history_a") : SNAME("history_b");
	const StringName read_velocity_name = parity ? SNAME("prev_velocity_b") : SNAME("prev_velocity_a");
	const StringName write_velocity_name = parity ? SNAME("prev_velocity_a") : SNAME("prev_velocity_b");

	RD::get_singleton()->draw_command_begin_label("TAA");

	for (uint32_t v = 0; v < view_count; v++) {
		RID internal_texture = p_render_buffers->get_internal_texture(v);
		RID velocity_buffer = p_render_buffers->get_velocity_buffer(false, v);

		if (just_allocated) {
			RID init_history = p_render_buffers->get_texture_slice(SNAME("taa"), SNAME("history_a"), v, 0);
			RID init_velocity = p_render_buffers->get_texture_slice(SNAME("taa"), SNAME("prev_velocity_a"), v, 0);
			_copy_texture_or_rect(copy_effects, internal_texture, init_history, internal_size);
			_copy_texture_or_rect(copy_effects, velocity_buffer, init_velocity, internal_size);
		} else {
			RID depth_texture = p_render_buffers->get_depth_texture(v);
			RID read_history = p_render_buffers->get_texture_slice(SNAME("taa"), read_history_name, v, 0);
			RID write_history = p_render_buffers->get_texture_slice(SNAME("taa"), write_history_name, v, 0);
			RID read_velocity = p_render_buffers->get_texture_slice(SNAME("taa"), read_velocity_name, v, 0);
			RID write_velocity = p_render_buffers->get_texture_slice(SNAME("taa"), write_velocity_name, v, 0);
			resolve(internal_texture, write_history, depth_texture, velocity_buffer, read_velocity, write_velocity, read_history, Size2(internal_size.x, internal_size.y), p_z_near, p_z_far);
			if (p_copy_to_internal) {
				_copy_texture_or_rect(copy_effects, write_history, internal_texture, internal_size);
			}
		}
	}

	if (!just_allocated) {
		parity = !parity;
		p_render_buffers->set_taa_output_texture_name(p_copy_to_internal ? StringName() : write_history_name);
	} else {
		p_render_buffers->set_taa_output_texture_name(StringName());
	}

	RD::get_singleton()->draw_command_end_label();
}
