#pragma once

#if defined(WINDOWS_ENABLED) && (defined(_M_X64) || defined(__x86_64__))
#define FSR_AUTO_ENABLED

#include "servers/rendering/renderer_rd/effects/fsr2.h"
#include "servers/rendering/renderer_rd/shaders/effects/fsr_prepare.glsl.gen.h"
#include "servers/rendering/renderer_rd/storage_rd/render_scene_buffers_rd.h"

namespace RendererRD {

class FSRAutoEffect {
	FsrPrepareShaderRD prepare;
	RID version;
	RID pipeline;

public:
	~FSRAutoEffect();
	bool upscale(const Ref<RenderSceneBuffersRD> &p_buffers, Ref<RefCounted> &r_context, const FSR2Effect::Parameters &p_params);
};

} // namespace RendererRD

#endif
