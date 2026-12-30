#[compute]

#version 450

#VERSION_DEFINES

layout(local_size_x = 8, local_size_y = 8, local_size_z = 1) in;

layout(set = 0, binding = 0) uniform sampler2D source_depth;
layout(set = 0, binding = 1) uniform sampler2D source_normal_roughness;
layout(r32f, set = 0, binding = 2) uniform restrict writeonly image2D dest_depth;
layout(rgba8, set = 0, binding = 3) uniform restrict writeonly image2D dest_normal_roughness;
layout(r8, set = 0, binding = 4) uniform restrict writeonly image2D dest_tile_mask;

layout(push_constant, std430) uniform Params {
	ivec2 screen_size;
	ivec2 pad;
}
params;

shared uint tile_reflective;

void get_sample(ivec2 sample_pos, inout float depth, inout ivec2 winner_sample_pos) {
	float sample_depth = texelFetch(source_depth, sample_pos, 0).x;

	if (depth < sample_depth) {
		depth = sample_depth;
		winner_sample_pos = sample_pos;
	}
}

bool is_reflective_pixel(ivec2 pos, float d) {
	if (d <= 0.0) {
		return false;
	}
	float w = texelFetch(source_normal_roughness, pos, 0).w;
	float r = w > 0.5 ? (1.0 - w) : w;
	return r < 0.7 * (127.0 / 255.0);
}

void main() {
	if (gl_LocalInvocationIndex == 0u) {
		tile_reflective = 0u;
	}
	barrier();

	ivec2 pixel_pos = ivec2(gl_GlobalInvocationID.xy);

	if (all(lessThan(pixel_pos, params.screen_size))) {
		ivec2 base = pixel_pos * 2;
		ivec2 sample_pos = base;
		float d00 = texelFetch(source_depth, base + ivec2(0, 0), 0).x;
		float d10 = texelFetch(source_depth, base + ivec2(1, 0), 0).x;
		float d01 = texelFetch(source_depth, base + ivec2(0, 1), 0).x;
		float d11 = texelFetch(source_depth, base + ivec2(1, 1), 0).x;
		float depth = d00;

		if (depth < d10) {
			depth = d10;
			sample_pos = base + ivec2(1, 0);
		}
		if (depth < d01) {
			depth = d01;
			sample_pos = base + ivec2(0, 1);
		}
		if (depth < d11) {
			depth = d11;
			sample_pos = base + ivec2(1, 1);
		}

#ifdef MODE_ODD_WIDTH
		get_sample(base + ivec2(2, 0), depth, sample_pos);
		get_sample(base + ivec2(2, 1), depth, sample_pos);
#endif

#ifdef MODE_ODD_HEIGHT
		get_sample(base + ivec2(0, 2), depth, sample_pos);
		get_sample(base + ivec2(1, 2), depth, sample_pos);
#endif

#if defined(MODE_ODD_WIDTH) && defined(MODE_ODD_HEIGHT)
		get_sample(base + ivec2(2, 2), depth, sample_pos);
#endif

		vec4 normal_roughness = texelFetch(source_normal_roughness, sample_pos, 0);
		imageStore(dest_depth, pixel_pos, vec4(depth, 0.0, 0.0, 0.0));
		imageStore(dest_normal_roughness, pixel_pos, normal_roughness);

		// Check all full-res sub-pixels so tile_mask == 0 guarantees every pixel in the
		// 16x16 full-res tile is sky or rough (>= 0.7), enabling SSR Resolve to skip it.
		if (depth > 0.0) {
			float roughness = normal_roughness.w > 0.5 ? (1.0 - normal_roughness.w) : normal_roughness.w;
			if (roughness < 0.7 * (127.0 / 255.0)) {
				tile_reflective = 1u;
			} else if (tile_reflective == 0u) {
				if ((sample_pos != base + ivec2(0, 0) && is_reflective_pixel(base + ivec2(0, 0), d00)) ||
						(sample_pos != base + ivec2(1, 0) && is_reflective_pixel(base + ivec2(1, 0), d10)) ||
						(sample_pos != base + ivec2(0, 1) && is_reflective_pixel(base + ivec2(0, 1), d01)) ||
						(sample_pos != base + ivec2(1, 1) && is_reflective_pixel(base + ivec2(1, 1), d11))) {
					tile_reflective = 1u;
				}
#ifdef MODE_ODD_WIDTH
				if (tile_reflective == 0u && (is_reflective_pixel(base + ivec2(2, 0), texelFetch(source_depth, base + ivec2(2, 0), 0).x) ||
						is_reflective_pixel(base + ivec2(2, 1), texelFetch(source_depth, base + ivec2(2, 1), 0).x))) {
					tile_reflective = 1u;
				}
#endif
#ifdef MODE_ODD_HEIGHT
				if (tile_reflective == 0u && (is_reflective_pixel(base + ivec2(0, 2), texelFetch(source_depth, base + ivec2(0, 2), 0).x) ||
						is_reflective_pixel(base + ivec2(1, 2), texelFetch(source_depth, base + ivec2(1, 2), 0).x))) {
					tile_reflective = 1u;
				}
#endif
#if defined(MODE_ODD_WIDTH) && defined(MODE_ODD_HEIGHT)
				if (tile_reflective == 0u && is_reflective_pixel(base + ivec2(2, 2), texelFetch(source_depth, base + ivec2(2, 2), 0).x)) {
					tile_reflective = 1u;
				}
#endif
			}
		}
	}

	barrier();
	if (gl_LocalInvocationIndex == 0u) {
		imageStore(dest_tile_mask, ivec2(gl_WorkGroupID.xy), vec4(float(tile_reflective), 0.0, 0.0, 0.0));
	}
}
