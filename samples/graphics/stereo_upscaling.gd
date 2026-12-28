extends SceneTree
## purr --path samples/graphics --windowed -s stereo_upscaling.gd
## The eyes see different colours. Read both output layers after scale and method changes.

signal read_complete

var failed := false
var drawing := false
var colours: Array[Color] = []


func _initialize() -> void:
	_run.call_deferred()


func _process(delta: float) -> bool:
	if drawing and not RenderingServer.render_loop_enabled:
		RenderingServer.force_draw(false, delta)
	return false


func _read_eyes(texture: RID) -> void:
	var device := RenderingServer.get_rendering_device()
	var image := RenderingServer.texture_get_rd_texture(texture)
	var format := device.texture_get_format(image)
	var result: Array[Color] = []
	if format.array_layers == 2 and format.format in [RenderingDevice.DATA_FORMAT_R8G8B8A8_UNORM, RenderingDevice.DATA_FORMAT_R8G8B8A8_SRGB]:
		for eye in 2:
			var bytes := device.texture_get_data(image, eye)
			var offset := 4 * ((format.height >> 1) * format.width + (format.width >> 1))
			if bytes.size() >= offset + 4:
				result.append(Color.from_rgba8(bytes[offset], bytes[offset + 1], bytes[offset + 2]))
	else:
		printerr("Unexpected stereo texture format ", format.format, " layers ", format.array_layers)
	_finish_read.call_deferred(result)


func _finish_read(result: Array[Color]) -> void:
	colours = result
	read_complete.emit()


func _run() -> void:
	DisplayServer.window_move_to_foreground()
	var stereo: XRInterfaceExtension = load("res://stereo_occlusion.gd").new()
	XRServer.add_interface(stereo)
	stereo.initialize()
	XRServer.primary_interface = stereo
	var view := SubViewport.new()
	view.size = Vector2i(256, 256)
	view.own_world_3d = true
	view.use_xr = true
	view.render_target_update_mode = SubViewport.UPDATE_DISABLED
	root.add_child(view)
	var origin := XROrigin3D.new()
	view.add_child(origin)
	origin.add_child(XRCamera3D.new())
	var marker := MeshInstance3D.new()
	# Motion vectors add two previous-frame streams. With colour, normals
	# and both UV sets the seventh stream used to alias Metal's view mask.
	var arrays := QuadMesh.new().surface_get_arrays(0)
	var count: int = arrays[Mesh.ARRAY_VERTEX].size()
	var colours_in := PackedColorArray()
	colours_in.resize(count)
	colours_in.fill(Color.WHITE)
	arrays[Mesh.ARRAY_COLOR] = colours_in
	var uv2 := PackedVector2Array()
	uv2.resize(count)
	uv2.fill(Vector2(0.75, 0.25))
	arrays[Mesh.ARRAY_TEX_UV2] = uv2
	var mesh := ArrayMesh.new()
	mesh.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, arrays)
	marker.mesh = mesh
	marker.position = Vector3(0, 0, -2)
	var material := ShaderMaterial.new()
	material.shader = Shader.new()
	material.shader.code = """shader_type spatial;
render_mode unshaded, cull_disabled;
varying vec2 marker_uv;
void vertex() {
	VERTEX.x += NORMAL.z * UV.y * COLOR.r * 0.002;
	marker_uv = UV2;
}
void fragment() {
	vec3 eye = VIEW_INDEX == VIEW_MONO_LEFT ? vec3(1, 0, 0) : vec3(0, 1, 0);
	ALBEDO = distance(marker_uv, vec2(0.75, 0.25)) < 0.01 ? eye : vec3(0);
}"""
	marker.material_override = material
	view.add_child(marker)
	await process_frame
	await process_frame
	view.render_target_update_mode = SubViewport.UPDATE_ALWAYS
	drawing = true
	var modes := [Viewport.SCALING_3D_MODE_FSR, Viewport.SCALING_3D_MODE_FSR_AUTO]
	if RenderingServer.get_rendering_device().has_feature(RenderingDevice.SUPPORTS_METALFX_TEMPORAL):
		modes.append(Viewport.SCALING_3D_MODE_METALFX_TEMPORAL)
	modes.append(Viewport.SCALING_3D_MODE_FSR)
	for mode in modes:
		view.scaling_3d_mode = mode
		for scale in [0.85, 0.7, 0.85]:
			view.scaling_3d_scale = scale
			for frame in 12:
				marker.position.x = 0.03 * sin(float(frame))
				await RenderingServer.frame_post_draw
			RenderingServer.call_on_render_thread(_read_eyes.bind(view.get_texture().get_rid()))
			await read_complete
			print("Stereo mode ", mode, " at ", scale, " left and right ", colours)
			# Tone mapping mixes channels. Each eye must retain its own dominant colour.
			if colours.size() != 2 or colours[0].r - colours[0].g < 0.2 or colours[1].g - colours[1].r < 0.2:
				failed = true
	view.queue_free()
	await process_frame
	XRServer.primary_interface = null
	stereo.uninitialize()
	XRServer.remove_interface(stereo)
	quit(1 if failed else 0)
