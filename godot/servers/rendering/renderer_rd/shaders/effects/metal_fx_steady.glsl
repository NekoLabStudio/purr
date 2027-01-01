#[compute]

#version 450

#VERSION_DEFINES

// Steadies what MetalFX Temporal gives back where nothing on screen moves. It
// keeps too little of its history near full size, so still edges shimmer with
// the jitter. The last frame's result is kept within what this frame shows
// round each pixel, so nothing is left behind by what moves.

layout(local_size_x = 8, local_size_y = 8, local_size_z = 1) in;

layout(set = 0, binding = 0) uniform sampler2D source;
layout(rgba16f, set = 0, binding = 1) uniform restrict image2D result; // The last frame's until it's written.
layout(set = 0, binding = 2) uniform sampler2D velocity;

layout(push_constant, std430) uniform Params {
	vec2 size;
	float exposure;
	float kept; // 0 where there's no last frame.
}
params;

vec3 compress(vec3 c) {
	c = max(c, vec3(0.0)) * params.exposure;
	return c / (1.0 + max(c.r, max(c.g, c.b)));
}

vec3 expand(vec3 c) {
	return c / (max(1.0 - max(c.r, max(c.g, c.b)), 0.00001) * params.exposure);
}

void main() {
	ivec2 pos = ivec2(gl_GlobalInvocationID.xy);
	ivec2 last = ivec2(params.size) - 1;
	if (any(greaterThan(pos, last))) {
		return;
	}

	vec4 now = texelFetch(source, pos, 0);
	vec2 uv = (vec2(pos) + 0.5) / params.size;
	vec4 across = textureGather(velocity, uv, 0) * params.size.x; // The four nearest, as an edge's own is one of them.
	vec4 down = textureGather(velocity, uv, 1) * params.size.y;
	vec4 squared = across * across + down * down;
	float motion = sqrt(max(max(squared.x, squared.y), max(squared.z, squared.w)));
	float kept = params.kept * (1.0 - smoothstep(0.05, 0.3, motion));
	if (kept <= 0.0) {
		imageStore(result, pos, now);
		return;
	}

	vec3 centre = compress(now.rgb);
	vec3 least = centre;
	vec3 most = centre;
	const ivec2 beside[4] = ivec2[](ivec2(-1, 0), ivec2(1, 0), ivec2(0, -1), ivec2(0, 1));
	for (int i = 0; i < 4; i++) {
		vec3 c = compress(texelFetch(source, clamp(pos + beside[i], ivec2(0), last), 0).rgb);
		least = min(least, c);
		most = max(most, c);
	}
	vec3 before = clamp(compress(imageLoad(result, pos).rgb), least, most);
	imageStore(result, pos, vec4(expand(mix(centre, before, kept)), now.a));
}
