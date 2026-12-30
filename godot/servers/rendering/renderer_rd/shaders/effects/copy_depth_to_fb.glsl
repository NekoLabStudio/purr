#[vertex]

#version 450

#VERSION_DEFINES

layout(location = 0) out vec2 uv_interp;

void main() {
	vec2 base_arr[4] = vec2[](vec2(0.0, 0.0), vec2(0.0, 1.0), vec2(1.0, 1.0), vec2(1.0, 0.0));
	uv_interp = base_arr[gl_VertexIndex];
	gl_Position = vec4(uv_interp * 2.0 - 1.0, 0.0, 1.0);
}

#[fragment]

#version 450

#VERSION_DEFINES

#ifdef USE_MULTIVIEW
#extension GL_EXT_multiview : enable
layout(set = 0, binding = 0) uniform sampler2DArray source_depth;
#else
layout(set = 0, binding = 0) uniform sampler2D source_depth;
#endif

layout(location = 0) in vec2 uv_interp;

// Draws a depth texture into a depth attachment of another size, such as an XR runtime's.
void main() {
#ifdef USE_MULTIVIEW
	gl_FragDepth = textureLod(source_depth, vec3(uv_interp, float(gl_ViewIndex)), 0.0).r;
#else
	gl_FragDepth = textureLod(source_depth, uv_interp, 0.0).r;
#endif
}
