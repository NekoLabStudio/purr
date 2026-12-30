#include "fsr_auto.h"

#ifdef FSR_AUTO_ENABLED

#include "core/io/file_access.h"
#include "core/os/os.h"
#include "servers/rendering/renderer_rd/effects/copy_effects.h"
#include "servers/rendering/renderer_rd/uniform_set_cache_rd.h"

#include <windows.h>

#include "thirdparty/amd-fsr-sdk/upscalers/include/ffx_upscale.h"

// The two backend headers declare allocator callbacks with identical names.
#ifdef VULKAN_ENABLED
#include <vulkan/vulkan.h>
namespace FfxVK {
#include "thirdparty/amd-fsr-sdk/api/include/vk/ffx_api_vk.h"
}
#endif
#ifdef D3D12_ENABLED
#include <d3d12.h>
#include <dxgi1_5.h>
namespace FfxDX12 {
#include "thirdparty/amd-fsr-sdk/api/include/dx12/ffx_api_dx12.h"
}
#endif

namespace RendererRD {
namespace {

FfxApiDimensions2D dimensions(Size2i p_size) {
	return { uint32_t(p_size.x), uint32_t(p_size.y) };
}

FfxApiResource texture(RID p_texture, Size2i p_size, uint32_t p_format, bool p_output = false) {
	FfxApiResource result = {};
	result.resource = reinterpret_cast<void *>(RD::get_singleton()->get_driver_resource(RD::DRIVER_RESOURCE_TEXTURE, p_texture));
	result.description.type = FFX_API_RESOURCE_TYPE_TEXTURE2D;
	result.description.format = p_format;
	result.description.width = p_size.x;
	result.description.height = p_size.y;
	result.description.depth = 1;
	result.description.mipCount = 1;
	result.description.usage = FFX_API_RESOURCE_USAGE_UAV;
	result.state = p_output ? FFX_API_RESOURCE_STATE_UNORDERED_ACCESS : FFX_API_RESOURCE_STATE_COMPUTE_READ;
	return result;
}

class AutoContext : public RefCounted {
	HMODULE loader = nullptr;
	PfnFfxDestroyContext destroy = nullptr;

public:
	ffxContext handle = nullptr;
	PfnFfxDispatch dispatch = nullptr;
	Size2i size;
	bool failed = false;

	bool initialise(Size2i p_target) {
		size = p_target;
		RD *rd = RD::get_singleton();
		// Legacy D3D12 barriers depend on bound RD uniform sets, which native calls bypass.
		if (!rd->get_device_driver()->api_trait_get(RDD::API_TRAIT_HONORS_PIPELINE_BARRIERS)) {
			return false;
		}

		ffxCreateContextDescUpscale desc = {};
		desc.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE;
		desc.maxRenderSize = desc.maxUpscaleSize = dimensions(size);
		desc.flags = FFX_UPSCALE_ENABLE_HIGH_DYNAMIC_RANGE | FFX_UPSCALE_ENABLE_DEPTH_INVERTED |
				FFX_UPSCALE_ENABLE_AUTO_EXPOSURE | FFX_UPSCALE_ENABLE_DYNAMIC_RESOLUTION;

		const String api = rd->get_device_api_name();
		String suffix;
#ifdef VULKAN_ENABLED
		FfxVK::ffxCreateBackendVKDesc vk = {};
		if (api == "Vulkan") {
			HMODULE vulkan = GetModuleHandleW(L"vulkan-1.dll");
			if (!vulkan) {
				return false;
			}
			vk.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_BACKEND_VK;
			vk.deviceContext.vkDevice = reinterpret_cast<VkDevice>(rd->get_driver_resource(RD::DRIVER_RESOURCE_LOGICAL_DEVICE));
			vk.deviceContext.vkPhysicalDevice = reinterpret_cast<VkPhysicalDevice>(rd->get_driver_resource(RD::DRIVER_RESOURCE_PHYSICAL_DEVICE));
			vk.deviceContext.vkDeviceProcAddr = reinterpret_cast<PFN_vkGetDeviceProcAddr>(GetProcAddress(vulkan, "vkGetDeviceProcAddr"));
			if (!vk.deviceContext.vkDeviceProcAddr) {
				return false;
			}
			desc.header.pNext = &vk.header;
			suffix = "vk.dll";
		}
#endif
#ifdef D3D12_ENABLED
		FfxDX12::ffxCreateBackendDX12Desc dx = {};
		if (api == "D3D12") {
			dx.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_BACKEND_DX12;
			dx.device = reinterpret_cast<ID3D12Device *>(rd->get_driver_resource(RD::DRIVER_RESOURCE_LOGICAL_DEVICE));
			desc.header.pNext = &dx.header;
			suffix = "dx12.dll";
		}
#endif
		if (suffix.is_empty()) {
			return false;
		}

		ffxCreateContextDescUpscaleVersion version = {};
		version.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE_VERSION;
		version.version = FFX_UPSCALER_VERSION;
		desc.header.pNext->pNext = &version.header;

		const String dir = OS::get_singleton()->get_executable_path().get_base_dir();
		const String path = dir.path_join("amd_fidelityfx_loader_" + suffix);
		if (!FileAccess::exists(path) || !FileAccess::exists(dir.path_join("amd_fidelityfx_upscaler_" + suffix))) {
			return false;
		}
		loader = LoadLibraryExW(reinterpret_cast<LPCWSTR>(path.utf16().get_data()), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
		if (!loader) {
			return false;
		}
		PfnFfxCreateContext create = reinterpret_cast<PfnFfxCreateContext>(GetProcAddress(loader, "ffxCreateContext"));
		destroy = reinterpret_cast<PfnFfxDestroyContext>(GetProcAddress(loader, "ffxDestroyContext"));
		dispatch = reinterpret_cast<PfnFfxDispatch>(GetProcAddress(loader, "ffxDispatch"));
		if (!create || !destroy || !dispatch) {
			return false;
		}
		// Leave provider selection to AMD, including the non-ML fallback.
		ffxContext context = nullptr;
		if (create(&context, &desc.header, nullptr) != FFX_API_RETURN_OK || !context) {
			return false;
		}
		handle = context;
		PfnFfxQuery query = reinterpret_cast<PfnFfxQuery>(GetProcAddress(loader, "ffxQuery"));
		ffxQueryGetProviderVersion provider = {};
		provider.header.type = FFX_API_QUERY_DESC_TYPE_GET_PROVIDER_VERSION;
		if (query && query(&handle, &provider.header) == FFX_API_RETURN_OK && provider.versionName) {
			print_verbose(vformat("FSR Auto (%s) selected %s", api, String::utf8(provider.versionName)));
		}
		return true;
	}

	~AutoContext() {
		if (handle) {
			destroy(&handle, nullptr);
		}
		if (loader) {
			FreeLibrary(loader);
		}
	}
};

// Both the callback arguments and the SDK's GPU resources must stay alive until
// the command buffer completes, even if the viewport disappears this frame.
class Dispatch : public RefCounted {
public:
	Ref<AutoContext> context;
	ffxDispatchDescUpscale desc = {};

	static void run(RDD *p_driver, RDD::CommandBufferID p_buffer, void *p_userdata) {
		Dispatch *job = static_cast<Dispatch *>(p_userdata);
		AutoContext *ctx = job->context.ptr();
		job->desc.commandList = p_driver->command_buffer_for_external_compute(p_buffer);
		if (!job->desc.commandList || ctx->dispatch(&ctx->handle, &job->desc.header) != FFX_API_RETURN_OK) {
			ctx->failed = true;
			WARN_PRINT_ONCE("FSR Auto dispatch failed. Using FSR 2 from the next frame.");
		}
	}
};

} // namespace

FSRAutoEffect::~FSRAutoEffect() {
	if (version.is_valid()) {
		prepare.version_free(version);
	}
}

bool FSRAutoEffect::upscale(const Ref<RenderSceneBuffersRD> &p_buffers, Ref<RefCounted> &r_context, const FSR2Effect::Parameters &p_params) {
	const Size2i size = p_params.internal_size;
	const Size2i target = p_buffers->get_target_size();
	AutoContext *ctx = static_cast<AutoContext *>(r_context.ptr());
	const bool first_frame = !ctx || ctx->size != target;
	if (first_frame) {
		r_context = memnew(AutoContext);
		ctx = static_cast<AutoContext *>(r_context.ptr());
		if (!ctx->initialise(target)) {
			ctx->failed = true;
			WARN_PRINT_ONCE("FSR Auto runtime unavailable on this device. Using FSR 2.");
		}
	}
	if (ctx->failed) {
		return false;
	}

	RD *rd = RD::get_singleton();
	if (version.is_null()) {
		Vector<String> modes;
		modes.push_back("");
		prepare.initialize(modes);
		version = prepare.version_create();
		pipeline = rd->compute_pipeline_create(prepare.version_get_shader(version, 0));
	}
	if (pipeline.is_null()) {
		return false;
	}

	// The SDK takes whole images. A Vulkan or D3D12 view of one eye still
	// resolves to the same native array, so extract the selected layer first.
	// The graph serialises reuse of this scratch space between eyes.
	auto scratch = [&](const StringName &p_name, RD::DataFormat p_format, Size2i p_size) {
		return p_buffers->create_texture(SNAME("fsr_auto"), p_name, p_format,
				RD::TEXTURE_USAGE_SAMPLING_BIT | RD::TEXTURE_USAGE_STORAGE_BIT, RD::TEXTURE_SAMPLES_1, p_size, 1);
	};
	const RID color = scratch(SNAME("color"), RD::DATA_FORMAT_R16G16B16A16_SFLOAT, size);
	const RID depth = scratch(SNAME("depth"), RD::DATA_FORMAT_R32_SFLOAT, size);
	const RID motion = scratch(SNAME("motion"), RD::DATA_FORMAT_R16G16_SFLOAT, size);
	const RID reactive = scratch(SNAME("reactive"), RD::DATA_FORMAT_R8_UNORM, size);
	const RID output = scratch(SNAME("output"), RD::DATA_FORMAT_R16G16B16A16_SFLOAT, target);
	if (!color.is_valid() || !depth.is_valid() || !motion.is_valid() || !reactive.is_valid() || !output.is_valid()) {
		ctx->failed = true;
		return false;
	}

	const RID sampler = MaterialStorage::get_singleton()->sampler_rd_get_default(RSE::CANVAS_ITEM_TEXTURE_FILTER_NEAREST, RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED);
	const RID set = UniformSetCacheRD::get_singleton()->get_cache(prepare.version_get_shader(version, 0), 0,
			RD::Uniform(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 0, Vector<RID>({ sampler, p_params.color })),
			RD::Uniform(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 1, Vector<RID>({ sampler, p_params.depth })),
			RD::Uniform(RD::UNIFORM_TYPE_SAMPLER_WITH_TEXTURE, 2, Vector<RID>({ sampler, p_params.velocity })),
			RD::Uniform(RD::UNIFORM_TYPE_IMAGE, 3, color), RD::Uniform(RD::UNIFORM_TYPE_IMAGE, 4, depth),
			RD::Uniform(RD::UNIFORM_TYPE_IMAGE, 5, motion), RD::Uniform(RD::UNIFORM_TYPE_IMAGE, 6, reactive));
	float reprojection[16];
	MaterialStorage::store_camera(p_params.reprojection, reprojection);
	RD::ComputeListID list = rd->compute_list_begin();
	rd->compute_list_bind_compute_pipeline(list, pipeline);
	rd->compute_list_bind_uniform_set(list, set, 0);
	rd->compute_list_set_push_constant(list, reprojection, sizeof(reprojection));
	rd->compute_list_dispatch_threads(list, size.x, size.y, 1);
	rd->compute_list_end();

	Ref<Dispatch> job;
	job.instantiate();
	job->context = Ref<AutoContext>(ctx);
	ffxDispatchDescUpscale &desc = job->desc;
	desc.header.type = FFX_API_DISPATCH_DESC_TYPE_UPSCALE;
	desc.color = texture(color, size, FFX_API_SURFACE_FORMAT_R16G16B16A16_FLOAT);
	desc.depth = texture(depth, size, FFX_API_SURFACE_FORMAT_R32_FLOAT);
	desc.motionVectors = texture(motion, size, FFX_API_SURFACE_FORMAT_R16G16_FLOAT);
	desc.reactive = texture(reactive, size, FFX_API_SURFACE_FORMAT_R8_UNORM);
	desc.output = texture(output, target, FFX_API_SURFACE_FORMAT_R16G16B16A16_FLOAT, true);
	desc.renderSize = dimensions(size);
	desc.upscaleSize = dimensions(target);
	desc.motionVectorScale = { float(size.x), float(size.y) };
	desc.jitterOffset = { p_params.jitter.x, p_params.jitter.y };
	desc.frameTimeDelta = p_params.delta_time;
	desc.preExposure = 1.0f;
	desc.cameraNear = p_params.z_far;
	desc.cameraFar = p_params.z_near;
	desc.cameraFovAngleVertical = p_params.fovy;
	desc.viewSpaceToMetersFactor = 1.0f;
	desc.enableSharpening = p_params.sharpness > 0.0f;
	desc.sharpness = p_params.sharpness;
	desc.reset = first_frame || p_params.reset_accumulation;
	RD::CallbackResource resources[] = {
		{ color, RD::CALLBACK_RESOURCE_TYPE_TEXTURE, RD::CALLBACK_RESOURCE_USAGE_TEXTURE_SAMPLE },
		{ depth, RD::CALLBACK_RESOURCE_TYPE_TEXTURE, RD::CALLBACK_RESOURCE_USAGE_TEXTURE_SAMPLE },
		{ motion, RD::CALLBACK_RESOURCE_TYPE_TEXTURE, RD::CALLBACK_RESOURCE_USAGE_TEXTURE_SAMPLE },
		{ reactive, RD::CALLBACK_RESOURCE_TYPE_TEXTURE, RD::CALLBACK_RESOURCE_USAGE_TEXTURE_SAMPLE },
		{ output, RD::CALLBACK_RESOURCE_TYPE_TEXTURE, RD::CALLBACK_RESOURCE_USAGE_STORAGE_IMAGE_READ_WRITE },
	};
	if (rd->driver_callback_add(Dispatch::run, job.ptr(), VectorView<RD::CallbackResource>(resources, 5)) != OK) {
		ctx->failed = true;
		return false;
	}
	rd->retain_for_frame(job);
	CopyEffects::get_singleton()->copy_to_rect(output, p_params.output, Rect2i(Point2i(), target));
	return true;
}

} // namespace RendererRD

#endif
