/**************************************************************************/
/*  metal_fx.cpp                                                          */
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

#ifdef METAL_ENABLED

#include "metal_fx.h"

#include "drivers/metal/pixel_formats.h"
#include "drivers/metal/rendering_device_driver_metal3.h"
#include "servers/rendering/renderer_rd/storage_rd/render_scene_buffers_rd.h"
#include "servers/rendering/renderer_rd/uniform_set_cache_rd.h"

#include <MetalFX/MetalFX.hpp>

using namespace RendererRD;

#pragma mark - Spatial Scaler

MFXSpatialContext::~MFXSpatialContext() {
	if (scaler) {
		scaler->release();
	}
}

MFXSpatialEffect::MFXSpatialEffect() {
}

MFXSpatialEffect::~MFXSpatialEffect() {
}

void MFXSpatialEffect::callback(RDD *p_driver, RDD::CommandBufferID p_command_buffer, CallbackArgs *p_userdata) {
	MDCommandBufferBase *obj = (MDCommandBufferBase *)(p_command_buffer.id);
	obj->end();

	MTL::Texture *src_texture = reinterpret_cast<MTL::Texture *>(p_userdata->src.id);
	MTL::Texture *dst_texture = reinterpret_cast<MTL::Texture *>(p_userdata->dst.id);

	MTLFX::SpatialScalerBase *scaler = p_userdata->scaler;
	scaler->setFence(obj->external_pass_fence());
	scaler->setColorTexture(src_texture);
	scaler->setOutputTexture(dst_texture);
	MTLFX::SpatialScaler *s = static_cast<MTLFX::SpatialScaler *>(scaler);
	MTL3::MDCommandBuffer *cmd = (MTL3::MDCommandBuffer *)(p_command_buffer.id);
	s->encodeToCommandBuffer(cmd->get_command_buffer());
	obj->retain_resource(scaler);

	CallbackArgs::free(&p_userdata);
}

void MFXSpatialEffect::ensure_context(Ref<RenderSceneBuffersRD> p_render_buffers) {
	p_render_buffers->ensure_mfx(this);
}

void MFXSpatialEffect::process(Ref<RenderSceneBuffersRD> p_render_buffers, RID p_src, RID p_dst) {
	MFXSpatialContext *ctx = p_render_buffers->get_mfx_spatial_context();
	DEV_ASSERT(ctx); // this should have been done by the caller via ensure_context

	CallbackArgs *userdata = args_allocator.alloc(
			this,
			RDD::TextureID(RD::get_singleton()->get_driver_resource(RDC::DRIVER_RESOURCE_TEXTURE, p_src)),
			RDD::TextureID(RD::get_singleton()->get_driver_resource(RDC::DRIVER_RESOURCE_TEXTURE, p_dst)),
			*ctx);
	RD::CallbackResource res[2] = {
		{ .rid = p_src, .usage = RD::CALLBACK_RESOURCE_USAGE_TEXTURE_SAMPLE },
		{ .rid = p_dst, .usage = RD::CALLBACK_RESOURCE_USAGE_STORAGE_IMAGE_READ_WRITE }
	};
	RD::get_singleton()->driver_callback_add((RDD::DriverCallback)MFXSpatialEffect::callback, userdata, VectorView<RD::CallbackResource>(res, 2));
}

MFXSpatialContext *MFXSpatialEffect::create_context(CreateParams p_params) const {
	DEV_ASSERT(RD::get_singleton()->has_feature(RD::SUPPORTS_METALFX_SPATIAL));

	RenderingDeviceDriverMetal *rdd = (RenderingDeviceDriverMetal *)RD::get_singleton()->get_device_driver();
	PixelFormats &pf = rdd->get_pixel_formats();
	MTL::Device *dev = rdd->get_device();

	NS::SharedPtr<MTLFX::SpatialScalerDescriptor> desc = NS::TransferPtr(MTLFX::SpatialScalerDescriptor::alloc()->init());
	desc->setInputWidth((NS::UInteger)p_params.input_size.width);
	desc->setInputHeight((NS::UInteger)p_params.input_size.height);

	desc->setOutputWidth((NS::UInteger)p_params.output_size.width);
	desc->setOutputHeight((NS::UInteger)p_params.output_size.height);

	desc->setColorTextureFormat((MTL::PixelFormat)pf.getMTLPixelFormat(p_params.input_format));
	desc->setOutputTextureFormat((MTL::PixelFormat)pf.getMTLPixelFormat(p_params.output_format));
	desc->setColorProcessingMode(MTLFX::SpatialScalerColorProcessingModeLinear);

	MFXSpatialContext *context = memnew(MFXSpatialContext);
	context->scaler = desc->newSpatialScaler(dev);

	return context;
}

#ifdef METAL_MFXTEMPORAL_ENABLED

#pragma mark - Temporal Scaler

MFXTemporalContext::~MFXTemporalContext() {
	if (scaler) {
		scaler->release();
	}
}

MFXTemporalEffect::MFXTemporalEffect() {}
MFXTemporalEffect::~MFXTemporalEffect() {
	if (prepare_version.is_valid()) {
		prepare.version_free(prepare_version);
	}
	if (steady_version.is_valid()) {
		steady.version_free(steady_version);
	}
}

RID MFXTemporalEffect::scaled_texture(const Ref<RenderSceneBuffersRD> &p_buffers, uint32_t p_view) {
	p_buffers->create_texture(SNAME("metal_fx"), SNAME("scaled"), RD::DATA_FORMAT_R16G16B16A16_SFLOAT,
			RD::TEXTURE_USAGE_SAMPLING_BIT | RD::TEXTURE_USAGE_STORAGE_BIT | RD::TEXTURE_USAGE_COLOR_ATTACHMENT_BIT, RD::TEXTURE_SAMPLES_1, p_buffers->get_target_size());
	return p_buffers->get_texture_slice(SNAME("metal_fx"), SNAME("scaled"), p_view, 0);
}

void MFXTemporalEffect::steady_result(const Ref<RenderSceneBuffersRD> &p_buffers, uint32_t p_view, float p_exposure, bool p_reset) {
	RD *rd = RD::get_singleton();
	if (steady_version.is_null()) {
		steady.initialize({ "" });
		steady_version = steady.version_create();
		steady_pipeline = rd->compute_pipeline_create(steady.version_get_shader(steady_version, 0));
	}
	const RID shader = steady.version_get_shader(steady_version, 0);
	const RID sampler = MaterialStorage::get_singleton()->sampler_rd_get_default(RSE::CANVAS_ITEM_TEXTURE_FILTER_NEAREST, RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
	const Size2i size = p_buffers->get_target_size();
	const RID set = UniformSetCacheRD::get_singleton()->get_cache(shader, 0,
			RD::Uniform(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 0, Vector<RID>({ sampler, scaled_texture(p_buffers, p_view) })),
			RD::Uniform(RD::UNIFORM_TYPE_IMAGE, 1, p_buffers->get_upscaled_texture(p_view)),
			RD::Uniform(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 2, Vector<RID>({ sampler, p_buffers->get_velocity_buffer(false, p_view) })));
	const float params[4] = { float(size.x), float(size.y), MAX(0.0001f, p_exposure), p_reset ? 0.0f : 0.9f };
	RD::ComputeListID list = rd->compute_list_begin();
	rd->compute_list_bind_compute_pipeline(list, steady_pipeline);
	rd->compute_list_bind_uniform_set(list, set, 0);
	rd->compute_list_set_push_constant(list, params, sizeof(params));
	rd->compute_list_dispatch_threads(list, size.x, size.y, 1);
	rd->compute_list_end();
}

void MFXTemporalEffect::_dispatch(PrepareMode p_mode, RID p_source, RID p_dest, Size2i p_size, RID p_depth, float p_scale) {
	RD *rd = RD::get_singleton();
	if (prepare_version.is_null()) {
		Vector<String> modes;
		modes.push_back("");
		modes.push_back("#define AUTO_EXPOSURE\n");
		prepare.initialize(modes);
		prepare_version = prepare.version_create();
	}
	const RID shader = prepare.version_get_shader(prepare_version, p_mode);
	if (pipelines[p_mode].is_null()) {
		pipelines[p_mode] = rd->compute_pipeline_create(shader);
	}
	const RID sampler = MaterialStorage::get_singleton()->sampler_rd_get_default(RSE::CANVAS_ITEM_TEXTURE_FILTER_NEAREST, RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
	const RD::Uniform source(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 0, Vector<RID>({ sampler, p_source }));
	const RD::Uniform dest(RD::UNIFORM_TYPE_IMAGE, 1, p_dest);
	UniformSetCacheRD *cache = UniformSetCacheRD::get_singleton();
	const RID set = p_mode == MASK ? cache->get_cache(shader, 0, source, dest, RD::Uniform(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 2, Vector<RID>({ sampler, p_depth }))) : cache->get_cache(shader, 0, source, dest);
	RD::ComputeListID list = rd->compute_list_begin();
	rd->compute_list_bind_compute_pipeline(list, pipelines[p_mode]);
	rd->compute_list_bind_uniform_set(list, set, 0);
	if (p_mode == EXPOSURE) {
		const float params[4] = { p_scale, 0, 0, 0 };
		rd->compute_list_set_push_constant(list, params, sizeof(params));
	}
	rd->compute_list_dispatch_threads(list, p_size.x, p_size.y, 1);
	rd->compute_list_end();
}

void MFXTemporalEffect::prepare_reactive(const Ref<RenderSceneBuffersRD> &p_buffers, bool p_has_transparency) {
	const RID mask = p_buffers->create_texture(SNAME("metal_fx"), SNAME("reactive"), RD::DATA_FORMAT_R8_UNORM,
			RD::TEXTURE_USAGE_SAMPLING_BIT | RD::TEXTURE_USAGE_STORAGE_BIT | RD::TEXTURE_USAGE_CAN_COPY_TO_BIT | RD::TEXTURE_USAGE_CAN_COPY_FROM_BIT);
	if (!p_has_transparency) {
		// A previous frame may have drawn transparent objects.
		RD::get_singleton()->texture_clear(mask, Color(), 0, 1, 0, p_buffers->get_view_count());
		return;
	}
	for (uint32_t view = 0; view < p_buffers->get_view_count(); view++) {
		const RID layer = p_buffers->get_texture_slice(SNAME("metal_fx"), SNAME("reactive"), view, 0);
		_dispatch(MASK, p_buffers->get_internal_texture(view), layer, p_buffers->get_internal_size(), p_buffers->get_depth_texture(view), 1.0f);
	}
}

RID MFXTemporalEffect::prepare_exposure(const Ref<RenderSceneBuffersRD> &p_buffers, float p_exposure, RID p_luminance, float p_auto_scale) {
	// MetalFX takes a multiplier in a single R16F texel. Both eyes share the
	// tone mapper's exposure. Its auto exposure input is measured luminance,
	// so convert the previous measurement on the GPU without a readback.
	const RID exposure = p_buffers->create_texture(SNAME("metal_fx"), SNAME("exposure"), RD::DATA_FORMAT_R16_SFLOAT,
			RD::TEXTURE_USAGE_SAMPLING_BIT | RD::TEXTURE_USAGE_STORAGE_BIT | RD::TEXTURE_USAGE_CAN_COPY_TO_BIT | RD::TEXTURE_USAGE_CAN_COPY_FROM_BIT, RD::TEXTURE_SAMPLES_1, Size2i(1, 1), 1);
	if (p_luminance.is_valid()) {
		_dispatch(EXPOSURE, p_luminance, exposure, Size2i(1, 1), RID(), p_exposure * p_auto_scale);
	} else {
		const float scale = MAX(0.0001f, p_exposure * p_buffers->get_luminance_multiplier());
		RD::get_singleton()->texture_clear(exposure, Color(scale, 0, 0), 0, 1, 0, 1);
	}
	return exposure;
}

MFXTemporalContext *MFXTemporalEffect::create_context(CreateParams p_params) const {
	DEV_ASSERT(RD::get_singleton()->has_feature(RD::SUPPORTS_METALFX_TEMPORAL));

	RenderingDeviceDriverMetal *rdd = (RenderingDeviceDriverMetal *)RD::get_singleton()->get_device_driver();
	PixelFormats &pf = rdd->get_pixel_formats();
	MTL::Device *dev = rdd->get_device();

	NS::SharedPtr<MTLFX::TemporalScalerDescriptor> desc = NS::TransferPtr(MTLFX::TemporalScalerDescriptor::alloc()->init());
	desc->setInputWidth((NS::UInteger)p_params.input_size.width);
	desc->setInputHeight((NS::UInteger)p_params.input_size.height);

	desc->setOutputWidth((NS::UInteger)p_params.output_size.width);
	desc->setOutputHeight((NS::UInteger)p_params.output_size.height);

	desc->setColorTextureFormat((MTL::PixelFormat)pf.getMTLPixelFormat(p_params.input_format));
	desc->setDepthTextureFormat((MTL::PixelFormat)pf.getMTLPixelFormat(p_params.depth_format));
	desc->setMotionTextureFormat((MTL::PixelFormat)pf.getMTLPixelFormat(p_params.motion_format));
	desc->setAutoExposureEnabled(false);
	// Each frame gives its own input size (process), up to the input size here, so a change of
	// scale doesn't need a new scaler.
	desc->setInputContentPropertiesEnabled(true);
	desc->setInputContentMinScale(1.0);
	desc->setInputContentMaxScale(MTLFX::TemporalScalerDescriptor::supportedInputContentMaxScale(dev));

	desc->setOutputTextureFormat((MTL::PixelFormat)pf.getMTLPixelFormat(p_params.output_format));

	MFXTemporalContext *context = memnew(MFXTemporalContext);
#ifdef MACOS_ENABLED
	if (__builtin_available(macOS 14.4, *)) {
		if (p_params.reactive_format != RD::DATA_FORMAT_MAX) {
			desc->setReactiveMaskTextureEnabled(true);
			desc->setReactiveMaskTextureFormat((MTL::PixelFormat)pf.getMTLPixelFormat(p_params.reactive_format));
			context->scaler = desc->newTemporalScaler(dev);
			context->use_reactive_mask = context->scaler != nullptr;
			if (!context->use_reactive_mask) {
				desc->setReactiveMaskTextureEnabled(false);
			}
		}
	}
#endif
	if (!context->scaler) {
		context->scaler = desc->newTemporalScaler(dev);
	}
	context->scaler->setDepthReversed(true); // Godot uses reverse Z per https://github.com/godotengine/godot/pull/88328

	return context;
}

void MFXTemporalEffect::process(RendererRD::MFXTemporalContext *p_ctx, RendererRD::MFXTemporalEffect::Params p_params) {
	CallbackArgs *userdata = args_allocator.alloc(
			this,
			RDD::TextureID(RD::get_singleton()->get_driver_resource(RDC::DRIVER_RESOURCE_TEXTURE, p_params.src)),
			RDD::TextureID(RD::get_singleton()->get_driver_resource(RDC::DRIVER_RESOURCE_TEXTURE, p_params.depth)),
			RDD::TextureID(RD::get_singleton()->get_driver_resource(RDC::DRIVER_RESOURCE_TEXTURE, p_params.motion)),
			p_params.exposure.is_valid() ? RDD::TextureID(RD::get_singleton()->get_driver_resource(RDC::DRIVER_RESOURCE_TEXTURE, p_params.exposure)) : RDD::TextureID(),
			p_params.reactive.is_valid() ? RDD::TextureID(RD::get_singleton()->get_driver_resource(RDC::DRIVER_RESOURCE_TEXTURE, p_params.reactive)) : RDD::TextureID(),
			p_params.jitter_offset,
			p_params.input_size,
			RDD::TextureID(RD::get_singleton()->get_driver_resource(RDC::DRIVER_RESOURCE_TEXTURE, p_params.dst)),
			*p_ctx,
			p_params.reset);
	RD::CallbackResource res[6] = {
		{ .rid = p_params.src, .usage = RD::CALLBACK_RESOURCE_USAGE_TEXTURE_SAMPLE },
		{ .rid = p_params.depth, .usage = RD::CALLBACK_RESOURCE_USAGE_TEXTURE_SAMPLE },
		{ .rid = p_params.motion, .usage = RD::CALLBACK_RESOURCE_USAGE_TEXTURE_SAMPLE },
		{ .rid = p_params.dst, .usage = RD::CALLBACK_RESOURCE_USAGE_STORAGE_IMAGE_READ_WRITE },
		{ .rid = p_params.exposure, .usage = RD::CALLBACK_RESOURCE_USAGE_TEXTURE_SAMPLE },
		{ .rid = p_params.reactive, .usage = RD::CALLBACK_RESOURCE_USAGE_TEXTURE_SAMPLE },
	};
	uint32_t res_count = p_params.reactive.is_valid() ? 6 : 5;
	RD::get_singleton()->driver_callback_add((RDD::DriverCallback)MFXTemporalEffect::callback, userdata, VectorView<RD::CallbackResource>(res, res_count));
}

void MFXTemporalEffect::callback(RDD *p_driver, RDD::CommandBufferID p_command_buffer, CallbackArgs *p_userdata) {
	MDCommandBufferBase *obj = (MDCommandBufferBase *)(p_command_buffer.id);
	obj->end();

	MTL::Texture *src_texture = reinterpret_cast<MTL::Texture *>(p_userdata->src.id);
	MTL::Texture *depth = reinterpret_cast<MTL::Texture *>(p_userdata->depth.id);
	MTL::Texture *motion = reinterpret_cast<MTL::Texture *>(p_userdata->motion.id);
	MTL::Texture *exposure = reinterpret_cast<MTL::Texture *>(p_userdata->exposure.id);

	MTL::Texture *dst_texture = reinterpret_cast<MTL::Texture *>(p_userdata->dst.id);

	MTLFX::TemporalScalerBase *scaler = p_userdata->scaler;
	scaler->setFence(obj->external_pass_fence());
	scaler->setReset(p_userdata->reset);
	scaler->setColorTexture(src_texture);
	scaler->setDepthTexture(depth);
	scaler->setMotionTexture(motion);
	scaler->setExposureTexture(exposure);
	if (p_userdata->reactive.id) {
		scaler->setReactiveMaskTexture(reinterpret_cast<MTL::Texture *>(p_userdata->reactive.id));
	}
	scaler->setJitterOffsetX(p_userdata->jitter_offset.x);
	scaler->setJitterOffsetY(p_userdata->jitter_offset.y);
	scaler->setInputContentWidth((NS::UInteger)p_userdata->input_size.width);
	scaler->setInputContentHeight((NS::UInteger)p_userdata->input_size.height);
	// Motion vectors are in UV units of this frame's input.
	scaler->setMotionVectorScaleX(p_userdata->input_size.width);
	scaler->setMotionVectorScaleY(p_userdata->input_size.height);
	scaler->setOutputTexture(dst_texture);
	MTLFX::TemporalScaler *s = static_cast<MTLFX::TemporalScaler *>(scaler);
	MTL3::MDCommandBuffer *cmd = (MTL3::MDCommandBuffer *)(p_command_buffer.id);
	s->encodeToCommandBuffer(cmd->get_command_buffer());
	obj->retain_resource(scaler);

	CallbackArgs::free(&p_userdata);
}

#endif

#endif
