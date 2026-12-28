#pragma once

#include "core/math/vector4.h"
#include "core/templates/hash_map.h"
#include "core/templates/rid.h"

namespace RendererRD {
// Render-thread only. Queuing the binding with the upload keeps a rebase
// and the texture it describes in lockstep. No ownership of scene objects.
struct RadianceBinding {
	RID texture;
	Vector4 centre_scale;
	uint64_t owner = 0;

	static HashMap<RID, RadianceBinding> &bindings() {
		static HashMap<RID, RadianceBinding> map;
		return map;
	}

	static void publish(RID p_environment, RID p_texture, Vector4 p_centre_scale, uint64_t p_owner) {
		if (p_texture.is_valid()) {
			bindings().insert(p_environment, RadianceBinding{ p_texture, p_centre_scale, p_owner });
		} else {
			const RadianceBinding *binding = bindings().getptr(p_environment);
			if (binding && binding->owner == p_owner) {
				bindings().erase(p_environment);
			}
		}
	}

	static const RadianceBinding *get(RID p_environment) {
		return p_environment.is_valid() ? bindings().getptr(p_environment) : nullptr;
	}
};
} // namespace RendererRD
