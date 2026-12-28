extends SceneTree
## Compare indexed depth from a real camera with and without fine rejection.
## Uses a private RenderingDevice. No app preferences, world or frame history.
const CAMERA := """
layout(push_constant, std430) uniform Camera {
	vec4 eye, right, up, forward;
} c;
"""
const COMPUTE := """
layout(local_size_x=64) in;
layout(set=0, binding=0, std430) readonly buffer Slices { vec4 boxes[]; };
layout(set=0, binding=1, std430) readonly buffer Source { uint indices[]; };
layout(set=0, binding=2, std430) writeonly buffer OutputIndices { uint output_indices[]; };
layout(set=0, binding=3, std430) buffer Command { uint total; };
shared uint base;
bool outside(vec3 n, float d, vec3 lo, vec3 hi) {
	return dot(n, mix(lo, hi, greaterThanEqual(n, vec3(0)))) < d - .001;
}
void main() {
	uint id = gl_WorkGroupID.x * 2u;
	vec4 a = boxes[id], b = boxes[id+1u];
	uint count = floatBitsToUint(b.w);
	if (gl_LocalInvocationIndex == 0u) {
		vec3 lo = a.xyz - c.eye.xyz, hi = b.xyz - c.eye.xyz;
		vec3 z = c.forward.xyz, x = c.right.xyz*c.right.w, y = c.up.xyz*c.up.w;
		bool culled = outside(z+x,0.,lo,hi) || outside(z-x,0.,lo,hi) ||
				outside(z+y,0.,lo,hi) || outside(z-y,0.,lo,hi) ||
				outside(z,c.eye.w,lo,hi) || outside(-z,-c.forward.w,lo,hi);
		base = culled ? 0xffffffffu : atomicAdd(total, count);
	}
	barrier();
	if (base == 0xffffffffu) return;
	for (uint i = gl_LocalInvocationIndex; i < count; i += 64u) {
		output_indices[base+i] = indices[floatBitsToUint(a.w)+i];
	}
}
"""
const VERTEX := """
layout(location=0) in vec3 position;
void main(){
	vec3 p = position-c.eye.xyz;
	float z = dot(p,c.forward.xyz);
	float depth = c.eye.w * (c.forward.w-z) / (c.forward.w-c.eye.w);
	gl_Position = vec4(dot(p,c.right.xyz)*c.right.w,dot(p,c.up.xyz)*c.up.w,depth,z);
}
"""
const FRAGMENT := """#version 450
layout(location=0) out float depth_out;
void main(){ depth_out = gl_FragCoord.z; }
"""

var rd: RenderingDevice
var owned: Array[RID] = []
var failed := false


func _initialize() -> void:
	_run.call_deferred()


func _keep(r: RID) -> RID:
	if not r.is_valid():
		push_error("Rendering device resource failed")
		failed = true
	owned.append(r)
	return r


func _shader(compute: bool) -> RID:
	var src := RDShaderSource.new()
	if compute:
		src.source_compute = "#version 450\n" + CAMERA + COMPUTE
	else:
		src.source_vertex = "#version 450\n" + CAMERA + VERTEX
		src.source_fragment = FRAGMENT
	var spirv := rd.shader_compile_spirv_from_source(src)
	for error in [spirv.compile_error_compute, spirv.compile_error_vertex, spirv.compile_error_fragment]:
		if not error.is_empty():
			push_error(error)
			failed = true
			return RID()
	return _keep(rd.shader_create_from_spirv(spirv))


func _target(w: int, h: int, depth: bool) -> RID:
	var fmt := RDTextureFormat.new()
	fmt.width = w
	fmt.height = h
	fmt.format = RenderingDevice.DATA_FORMAT_D32_SFLOAT if depth else RenderingDevice.DATA_FORMAT_R32_SFLOAT
	fmt.usage_bits = RenderingDevice.TEXTURE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT if depth else RenderingDevice.TEXTURE_USAGE_COLOR_ATTACHMENT_BIT | RenderingDevice.TEXTURE_USAGE_CAN_COPY_FROM_BIT
	return _keep(rd.texture_create(fmt, RDTextureView.new()))


func _uniforms(shader: RID, buffers: Array[RID]) -> RID:
	var uniforms: Array[RDUniform] = []
	for i in buffers.size():
		var u := RDUniform.new()
		u.uniform_type = RenderingDevice.UNIFORM_TYPE_STORAGE_BUFFER
		u.binding = i
		u.add_id(buffers[i])
		uniforms.append(u)
	return _keep(rd.uniform_set_create(uniforms, shader, 0))


func _draw_pipeline(shader: RID, fb: RID, fmt: int) -> RID:
	var depth := RDPipelineDepthStencilState.new()
	depth.enable_depth_test = true
	depth.enable_depth_write = true
	depth.depth_compare_operator = RenderingDevice.COMPARE_OP_GREATER
	var blend := RDPipelineColorBlendState.new()
	blend.attachments = [RDPipelineColorBlendStateAttachment.new()]
	var raster := RDPipelineRasterizationState.new()
	raster.cull_mode = RenderingDevice.POLYGON_CULL_DISABLED
	return _keep(rd.render_pipeline_create(shader, rd.framebuffer_get_format(fb), fmt, RenderingDevice.RENDER_PRIMITIVE_TRIANGLES,
		raster, RDPipelineMultisampleState.new(), depth, blend))


func _summary(values: Array) -> String:
	if values.is_empty():
		return "unavailable"
	values.sort()
	var n := values.size()
	return "%.4f/%.4f/%.4f" % [values[(n-1)/2], values[ceili(n*.95)-1], values[ceili(n*.99)-1]]


func _run() -> void:
	rd = RenderingServer.create_local_rendering_device()
	if rd == null:
		push_error("A graphics device is required")
		quit(1)
		return
	if OS.get_cmdline_user_args().is_empty():
		failed = true
	for path in OS.get_cmdline_user_args():
		_replay(path)
		owned.reverse()
		for id in owned:
			if id.is_valid():
				rd.free_rid(id)
		owned.clear()
		if failed:
			break
	rd.free()
	quit(int(failed))

func _replay(path: String) -> void:
	var file := FileAccess.open(path, FileAccess.READ)
	failed = not file or file.get_buffer(4).get_string_from_ascii() != "RDP1"
	if failed:
		push_error("Expected an RDP1 recording")
		return
	var nv := file.get_32()
	var ni := file.get_32()
	var nc := file.get_32()
	var groups := file.get_32()
	var camera := file.get_buffer(76).to_float32_array()
	if nv <= 0 or nc <= 0 or nc > ni or groups <= 0 or groups > 65535 or file.get_length() != 96 + 12*nv + 32*groups + 8*ni + 4*nc:
		push_error("Invalid geometry packet")
		failed = true
		return
	var params := PackedFloat32Array([
		camera[0],camera[1],camera[2],camera[14],camera[3],camera[4],camera[5],camera[12],
		camera[6],camera[7],camera[8],camera[13],camera[9],camera[10],camera[11],camera[15]
	]).to_byte_array()
	var w := int(camera[16])
	var h := int(camera[17])
	var vertex := RDVertexAttribute.new()
	vertex.format = RenderingDevice.DATA_FORMAT_R32G32B32_SFLOAT
	vertex.stride = 12
	var fmt := rd.vertex_format_create([vertex])
	var vb := _keep(rd.vertex_buffer_create(12*nv, file.get_buffer(12*nv)))
	var va := _keep(rd.vertex_array_create(nv, fmt, [vb]))
	var boxes := _keep(rd.storage_buffer_create(32*groups, file.get_buffer(32*groups)))
	var original := _keep(rd.index_buffer_create(ni, RenderingDevice.INDEX_BUFFER_FORMAT_UINT32, file.get_buffer(4*ni)))
	var source := _keep(rd.storage_buffer_create(4*ni, file.get_buffer(4*ni)))
	var culled := _keep(rd.index_buffer_create(nc, RenderingDevice.INDEX_BUFFER_FORMAT_UINT32, file.get_buffer(4*nc)))
	var compact := _keep(rd.index_buffer_create(ni, RenderingDevice.INDEX_BUFFER_FORMAT_UINT32, PackedByteArray(), false, RenderingDevice.BUFFER_CREATION_AS_STORAGE_BIT))
	var command := PackedInt32Array([0, 1, 0, 0, 0]).to_byte_array()
	var args := _keep(rd.storage_buffer_create(20, command, RenderingDevice.STORAGE_BUFFER_USAGE_DISPATCH_INDIRECT))
	var arrays := [_keep(rd.index_array_create(original, 0, ni)), _keep(rd.index_array_create(culled, 0, nc)), _keep(rd.index_array_create(compact, 0, ni))]
	var color := _target(w, h, false)
	var z := _target(w, h, true)
	var fb := _keep(rd.framebuffer_create([color, z]))
	var cs := _shader(true)
	var vs := _shader(false)
	if failed:
		return
	var pipeline := _draw_pipeline(vs, fb, fmt)
	var compute := _keep(rd.compute_pipeline_create(cs))
	var uniforms := _uniforms(cs, [boxes, source, compact, args])
	if failed:
		return
	var ref := PackedByteArray()
	var wall := [[], [], []]
	var gpu := [[], [], []]
	var modes := ["whole", "preselected", "indirect"]
	# Interleave modes to distribute any clock and thermal drift. Validation
	# and readback are outside every measured submission.
	for i in range(-12, 120):
		for j in 3:
			var mode := (i+12+j) % 3
			var start := Time.get_ticks_usec()
			if mode == 2:
				rd.buffer_update(args, 0, 20, command)
			rd.capture_timestamp("start")
			if mode == 2:
				var cl := rd.compute_list_begin()
				rd.compute_list_bind_compute_pipeline(cl, compute)
				rd.compute_list_bind_uniform_set(cl, uniforms, 0)
				rd.compute_list_set_push_constant(cl, params, params.size())
				rd.compute_list_dispatch(cl, groups, 1, 1)
				rd.compute_list_end()
			var dl := rd.draw_list_begin(fb, RenderingDevice.DRAW_CLEAR_ALL, [Color.BLACK], 0.0)
			rd.draw_list_bind_render_pipeline(dl, pipeline)
			rd.draw_list_bind_vertex_array(dl, va)
			rd.draw_list_bind_index_array(dl, arrays[mode])
			rd.draw_list_set_push_constant(dl, params, params.size())
			if mode == 2:
				rd.draw_list_draw_indirect(dl, true, args, 0, 1, 20)
			else:
				rd.draw_list_draw(dl, true, 1)
			rd.draw_list_end()
			rd.capture_timestamp("stop")
			rd.submit()
			rd.sync()
			var dt := Time.get_ticks_usec() - start
			if i >= 0:
				wall[mode].append(dt * 0.001)
				var begin := -1
				for k in rd.get_captured_timestamps_count():
					var label := rd.get_captured_timestamp_name(k)
					if label == "start":
						begin = rd.get_captured_timestamp_gpu_time(k)
					elif label == "stop" and begin >= 0:
						var ns := rd.get_captured_timestamp_gpu_time(k) - begin
						if ns > 0:
							gpu[mode].append(ns * 0.000001)
			if i == -12 or i == 119:
				var bytes := rd.texture_get_data(color, 0)
				if mode == 2:
					var count := rd.buffer_get_data(args).decode_u32(0)
					if count != nc:
						push_error("GPU selected %d indices, expected %d" % [count,nc])
						failed = true
				if ref.is_empty():
					ref = bytes
					if bytes.size() != w*h*4 or bytes.to_float32_array().count(0.0) == w*h:
						push_error("Empty depth buffer")
						failed = true
				elif bytes != ref:
					push_error("Depth differs for " + modes[mode])
					failed = true
				if failed:
					return
	for mode in 3:
		print("Replay ", path.get_file(), " ", modes[mode], " indices ", ni if mode == 0 else nc, " groups ", groups,
			" wall_ms ", _summary(wall[mode]), " GPU_ms ", _summary(gpu[mode]), " samples ", gpu[mode].size())

