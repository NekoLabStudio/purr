#[compute]

#version 450

#VERSION_DEFINES

layout(set = 0, binding = 0) uniform sampler2D source;

#ifdef AUTO_EXPOSURE
layout(local_size_x = 1, local_size_y = 1, local_size_z = 1) in;
layout(r16f, set = 0, binding = 1) uniform restrict writeonly image2D exposure;
layout(push_constant, std430) uniform Params {
	vec4 scale;
} params;

void main() {
	float luminance = texelFetch(source, ivec2(0), 0).r;
	float gain = params.scale.x / max(luminance, 0.0001);
	imageStore(exposure, ivec2(0), vec4(clamp(gain, 0.0001, 65504.0)));
}
#else
layout(local_size_x = 8, local_size_y = 8, local_size_z = 1) in;
layout(r8, set = 0, binding = 1) uniform restrict writeonly image2D reactive;
layout(set = 0, binding = 2) uniform sampler2D depth;

void main() {
	ivec2 pos = ivec2(gl_GlobalInvocationID.xy);
	if (any(greaterThanEqual(pos, imageSize(reactive)))) {
		return;
	}

	// The opaque pass writes zero alpha. Transparent layers accumulate
	// coverage over it but don't write their motion. The sky and clear
	// colour can have alpha one, so reject background with reversed depth.
	float coverage = texelFetch(source, pos, 0).a;
	float z = texelFetch(depth, pos, 0).r;
	// Keep history under faint glass and some history even at full coverage.
	float weight = z > 0.0 ? 0.65 * smoothstep(0.1, 0.7, coverage) : 0.0;
	imageStore(reactive, pos, vec4(weight));
}
#endif
