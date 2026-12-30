extends SceneTree
## purr --path samples/graphics --windowed -s stereo_pipelines.gd
## Use the project XR setting so the multiview tone mapper is available.
## Keep the project at 1x. The stereo viewport chooses its own MSAA.

var failed := false
var drawing := false


func _initialize() -> void:
	_run.call_deferred()


func _frames(count: int) -> void:
	for frame in count:
		await RenderingServer.frame_post_draw


func _process(delta: float) -> bool:
	if drawing and not RenderingServer.render_loop_enabled:
		RenderingServer.force_draw(false, delta)
	return false


func _run() -> void:
	DisplayServer.window_set_mode(DisplayServer.WINDOW_MODE_WINDOWED)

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
	var camera := XRCamera3D.new()
	origin.add_child(camera)
	# Warm the camera and post-processing with the default material.
	var marker := MeshInstance3D.new()
	marker.mesh = BoxMesh.new()
	marker.position = Vector3(0, 0, -6)
	view.add_child(marker)
	# Give the XR interface a process step to supply the camera views.
	await process_frame
	await process_frame
	view.render_target_update_mode = SubViewport.UPDATE_ALWAYS
	drawing = true
	for use_normals in [false, true]:
		if use_normals:
			camera.environment = Environment.new()
			camera.environment.ssao_enabled = true
		print("Stereo SSAO ", use_normals)
		for mode in [Viewport.MSAA_2X, Viewport.MSAA_DISABLED, Viewport.MSAA_4X, Viewport.MSAA_2X]:
			view.msaa_3d = mode
			await _frames(10)
			await _reveal(view)
	view.queue_free()
	await _frames(2)
	XRServer.primary_interface = null
	stereo.uninitialize()
	XRServer.remove_interface(stereo)
	quit(1 if failed else 0)


func _reveal(view: SubViewport) -> void:
	var shader := Shader.new()
	shader.code = "shader_type spatial; render_mode unshaded; void fragment() { ALBEDO = vec3(0.25, 0.5, 1.0); }"
	var mat := ShaderMaterial.new()
	mat.shader = shader
	var target := MeshInstance3D.new()
	target.mesh = BoxMesh.new()
	target.material_override = mat
	target.position = Vector3(0, 0, -3)
	target.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
	target.layers = 0
	var before := RenderingServer.get_rendering_info(RenderingServer.RENDERING_INFO_PIPELINE_COMPILATIONS_SURFACE)
	view.add_child(target)
	await _frames(12)
	var prepared := RenderingServer.get_rendering_info(RenderingServer.RENDERING_INFO_PIPELINE_COMPILATIONS_SURFACE) - before
	var draw := RenderingServer.get_rendering_info(RenderingServer.RENDERING_INFO_PIPELINE_COMPILATIONS_DRAW)
	target.layers = 1
	await _frames(4)
	var missed := RenderingServer.get_rendering_info(RenderingServer.RENDERING_INFO_PIPELINE_COMPILATIONS_DRAW) - draw
	var objects := RenderingServer.viewport_get_render_info(view.get_viewport_rid(),
		RenderingServer.VIEWPORT_RENDER_INFO_TYPE_VISIBLE, RenderingServer.VIEWPORT_RENDER_INFO_OBJECTS_IN_FRAME)
	print("stereo pipelines at ", 1 << view.msaa_3d, "x, prepared ", prepared, ", on draw ", missed, ", objects ", objects)
	if objects < 2 or prepared == 0 or missed != 0:
		push_error("The first stereo draw should use the prepared surface pipeline")
		failed = true
	if not _resolved_eyes(view):
		push_error("Expected the tone-mapped box in two distinct stereo views")
		failed = true
	target.queue_free()


# Counting objects alone passed when XR shaders were disabled and the
# tone mapper returned before writing the final colour. Read both layers
# after resolve. The left eye sees the box further to the right.
func _resolved_eyes(view: SubViewport) -> bool:
	var rd := RenderingServer.get_rendering_device()
	var texture := RenderingServer.texture_get_rd_texture(view.get_texture().get_rid())
	if not texture.is_valid():
		return false
	var format := rd.texture_get_format(texture)
	if format.array_layers != 2 or format.format not in [
			RenderingDevice.DATA_FORMAT_R8G8B8A8_UNORM, RenderingDevice.DATA_FORMAT_R8G8B8A8_SRGB]:
		return false
	var middle := Vector2i(format.width, format.height) / 2
	var target := Color("9fbddc")
	for eye in 2:
		var data := rd.texture_get_data(texture, eye)
		if data.size() != format.width * format.height * 4:
			return false
		var image := Image.create_from_data(format.width, format.height, false, Image.FORMAT_RGBA8, data)
		var offset := Vector2i(roundi(format.width * 0.3), 0)
		if eye == 1:
			offset = -offset
		for point in [middle, middle + offset]:
			var pixel := image.get_pixelv(point)
			if maxf(absf(pixel.r - target.r), maxf(absf(pixel.g - target.g), absf(pixel.b - target.b))) > 0.04:
				push_error("Unexpected colour in eye %d at %s, got %s" % [eye, point, pixel])
				return false
		if image.get_pixelv(middle - offset).b > 0.5:
			push_error("Missing stereo disparity in eye %d" % eye)
			return false
	return true
