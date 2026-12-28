#[compute]

#version 450

#VERSION_DEFINES

#include "motion_vector_inc.glsl"

layout(local_size_x = 8, local_size_y = 8, local_size_z = 1) in;
layout(set = 0, binding = 0) uniform sampler2D color_buffer;
layout(set = 0, binding = 1) uniform sampler2D depth_buffer;
layout(set = 0, binding = 2) uniform sampler2D velocity_buffer;

layout(rgba16f, set = 0, binding = 3) uniform restrict writeonly image2D color;
layout(r32f, set = 0, binding = 4) uniform restrict writeonly image2D depth;
layout(rg16f, set = 0, binding = 5) uniform restrict writeonly image2D motion;
layout(r8, set = 0, binding = 6) uniform restrict writeonly image2D reactive;

layout(push_constant, std430) uniform Params {
	mat4 reprojection;
} params;

void main() {
	ivec2 pos = ivec2(gl_GlobalInvocationID.xy);
	ivec2 size = imageSize(color);
	if (any(greaterThanEqual(pos, size))) {
		return;
	}

	vec4 hdr = texelFetch(color_buffer, pos, 0);
	float z = texelFetch(depth_buffer, pos, 0).r;
	vec2 velocity = texelFetch(velocity_buffer, pos, 0).rg;
	if (all(equal(velocity, vec2(-1.0)))) {
		velocity = derive_motion_vector((vec2(pos) + 0.5) / vec2(size), z, params.reprojection);
	}
	imageStore(color, pos, hdr);
	imageStore(depth, pos, vec4(z));
	imageStore(motion, pos, vec4(velocity, 0.0, 0.0));
	imageStore(reactive, pos, vec4(hdr.a));
}
