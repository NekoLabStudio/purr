extends SceneTree
## purr --path samples/graphics --windowed -s stereo_motion.gd
## Compare the velocity buffer sent to the temporal upscaler with projections of a plane
## at a known distance. Include an eye offset, a head turn and object motion.
## Rebase the world twice, including during a turn. Pass -- --mono to
## exercise the chase camera path on drivers without multiview.
## On MetalFX also check the exposure and that each eye's mask clears with the glass.

signal captured
signal inputs_read

class Buffers extends CompositorEffect:
	var render_buffers: RenderSceneBuffersRD

	func _init() -> void:
		effect_callback_type = EFFECT_CALLBACK_TYPE_POST_TRANSPARENT
		needs_motion_vectors = true
		enabled = true

	func _render_callback(_type: int, data: RenderData) -> void:
		render_buffers = data.get_render_scene_buffers()

var buffers := Buffers.new()
var motion: Array[Vector2] = []
var offsets: Array[Transform3D] = []
var projections: Array[Projection] = []
var drawing := false
var failed := false
const POINTS := [Vector2(0.3, 0.3), Vector2(0.5, 0.5), Vector2(0.7, 0.7)]


func _initialize() -> void:
	_run.call_deferred()


func _process(delta: float) -> bool:
	if drawing and not RenderingServer.render_loop_enabled:
		RenderingServer.force_draw(false, delta)
	return false


func _read() -> void:
	var rd := RenderingServer.get_rendering_device()
	var rb := buffers.render_buffers
	var result: Array[Vector2] = []
	if rb and rb.get_view_count() == offsets.size():
		var size := rb.get_internal_size()
		# Read the array directly. A layer-zero copy of a slice
		# returned the left eye twice on Vulkan.
		var velocity := rb.get_velocity_texture()
		for eye in offsets.size():
			var data := rd.texture_get_data(velocity, eye)
			if data.size() != size.x * size.y * 4:
				break
			for p: Vector2 in POINTS:
				var pixel := Vector2i(p * Vector2(size))
				var offset := 4 * (pixel.y * size.x + pixel.x)
				result.append(Vector2(data.decode_half(offset), data.decode_half(offset + 2)))
	_done.call_deferred(result, rb.get_internal_size() if rb else Vector2i.ZERO)


func _done(result: Array[Vector2], size: Vector2i) -> void:
	motion = result
	captured.emit(size)


func _check(previous: Transform3D, current: Transform3D, travel: Vector3, size: Vector2i) -> float:
	if size.x <= 0 or size.y <= 0 or motion.size() != offsets.size() * POINTS.size():
		return INF
	var worst := 0.0
	for eye in offsets.size():
		var now := current * offsets[eye]
		var before := previous * offsets[eye]
		var proj := projections[eye]
		for i in POINTS.size():
			var uv := (Vector2(Vector2i(POINTS[i] * Vector2(size))) + Vector2(0.5, 0.5)) / Vector2(size)
			var ray := now.basis * Vector3((2 * uv.x - 1) / proj.x.x, (1 - 2 * uv.y) / proj.y.y, -1)
			var point := now.origin + ray * ((-3.0 - now.origin.z) / ray.z)
			var local := before.affine_inverse() * (point - travel)
			var clip := proj * Vector4(local.x, local.y, local.z, 1.0)
			var was := Vector2(clip.x, -clip.y) * (0.5 / clip.w) + Vector2(0.5, 0.5)
			var error := (motion[eye * POINTS.size() + i] - (was - uv)) * Vector2(size)
			worst = maxf(worst, error.length())
	return worst


func _read_inputs() -> void:
	var rb := buffers.render_buffers
	var rd := RenderingServer.get_rendering_device()
	var exposure := 0.0
	var coverage: Array[int] = []
	if rb and rb.has_texture("metal_fx", "exposure"):
		var data := rd.texture_get_data(rb.get_texture("metal_fx", "exposure"), 0)
		if data.size() == 2:
			exposure = data.decode_half(0)
	# Older devices can create a scaler without reactive mask support.
	if rb and rb.has_texture("metal_fx", "reactive"):
		var size := rb.get_internal_size()
		for eye in offsets.size():
			var mask := rd.texture_get_data(rb.get_texture("metal_fx", "reactive"), eye)
			coverage.append(mask.size() - mask.count(0) if mask.size() == size.x * size.y else -1)
	call_deferred("emit_signal", "inputs_read", exposure, coverage)


func _run() -> void:
	DisplayServer.window_move_to_foreground()
	var rd := RenderingServer.get_rendering_device()
	if not rd:
		failed = true
		printerr("Stereo motion needs a rendering device")
		quit(1)
		return
	physics_interpolation = false
	var stereo: XRInterfaceExtension
	if "--mono" not in OS.get_cmdline_user_args():
		stereo = load("res://stereo_occlusion.gd").new()
		XRServer.add_interface(stereo)
		stereo.initialize()
		XRServer.primary_interface = stereo
	var view := SubViewport.new()
	view.size = Vector2i(256, 256)
	view.own_world_3d = true
	view.use_xr = stereo != null
	view.scaling_3d_mode = Viewport.SCALING_3D_MODE_FSR2
	view.render_target_update_mode = SubViewport.UPDATE_DISABLED
	root.add_child(view)
	var origin: Node3D = XROrigin3D.new() if stereo else Node3D.new()
	view.add_child(origin)
	var camera: Camera3D = XRCamera3D.new() if stereo else Camera3D.new()
	camera.fov = 30.0
	camera.far = 100.0
	camera.compositor = Compositor.new()
	camera.compositor.compositor_effects = [buffers]
	origin.add_child(camera)
	var wall := MeshInstance3D.new()
	var quad := QuadMesh.new()
	quad.size = Vector2(8, 8)
	wall.mesh = quad
	wall.position.z = -3.0
	view.add_child(wall)
	await process_frame
	await process_frame
	if stereo:
		offsets = stereo._get_camera_offsets(&"head")
		projections = stereo._get_camera_projections(&"head", 1.0, camera.near, camera.far)
	else:
		offsets.append(Transform3D.IDENTITY)
		projections.append(camera.get_camera_projection())
	if offsets.size() != (2 if stereo else 1) or projections.size() != offsets.size():
		printerr("Unexpected camera count")
		failed = true
		quit(1)
		return
	print("Motion views ", offsets.size())
	view.render_target_update_mode = SubViewport.UPDATE_ALWAYS
	drawing = true
	await _motion(view, origin, wall)
	if rd.has_feature(RenderingDevice.SUPPORTS_METALFX_TEMPORAL):
		view.scaling_3d_mode = Viewport.SCALING_3D_MODE_METALFX_TEMPORAL
		await _motion(view, origin, wall)
		await _check_glass(view, camera)
	drawing = false
	buffers.render_buffers = null
	view.queue_free()
	await process_frame
	if stereo:
		XRServer.primary_interface = null
		stereo.uninitialize()
		XRServer.remove_interface(stereo)
	quit(1 if failed else 0)


func _motion(view: SubViewport, origin: Node3D, wall: MeshInstance3D) -> void:
	print("Temporal mode ", view.scaling_3d_mode)
	for scale in [0.85, 0.55, 0.70]:
		origin.transform = Transform3D.IDENTITY
		wall.position = Vector3(0, 0, -3)
		view.scaling_3d_scale = scale
		for frame in 8:
			await RenderingServer.frame_post_draw
		var offset := Vector3.ZERO
		for step in 6:
			await process_frame
			var previous := origin.transform.translated(-offset)
			var start := wall.position - offset
			match step:
				1:
					origin.rotation = Vector3(0.025, 0.065, 0)
				2:
					origin.position = Vector3(0.06, -0.03, 0.05)
					wall.position.x += 0.075
				3:
					origin.transform = Transform3D.IDENTITY
				4, 5:
					# Shift a kilometre out and back. A stationary head
					# stays still on screen. On return keep the head turn.
					var by := Vector3(1000, 0, -1000) if step == 4 else -offset
					RenderingServer.scenario_shift(view.find_world_3d().scenario, by)
					offset += by
					origin.position += by
					wall.position += by
					if step == 5:
						origin.rotation.y = 0.04
			await RenderingServer.frame_post_draw
			RenderingServer.call_on_render_thread(_read)
			var size: Vector2i = await captured
			var worst := _check(previous, origin.transform.translated(-offset), wall.position - offset - start, size)
			print("Motion ", size, " step ", step, " worst error ", worst, " px")
			if not is_finite(worst) or worst > 0.15:
				failed = true


func _check_glass(view: SubViewport, camera: Camera3D) -> void:
	var glass := MeshInstance3D.new()
	glass.mesh = QuadMesh.new()
	glass.position.z = -2.0
	var material := StandardMaterial3D.new()
	material.transparency = BaseMaterial3D.TRANSPARENCY_ALPHA
	material.albedo_color.a = 0.55
	glass.material_override = material
	view.add_child(glass)
	camera.environment = Environment.new()
	for visible in [true, false]:
		glass.visible = visible
		camera.environment.tonemap_exposure = 1.35 if visible else 0.94
		for frame in 4:
			await RenderingServer.frame_post_draw
		RenderingServer.call_on_render_thread(_read_inputs)
		var inputs: Array = await inputs_read
		print("Exposure ", inputs[0], " reactive pixels ", inputs[1])
		if absf(inputs[0] - camera.environment.tonemap_exposure) > 0.001:
			failed = true
		for count: int in inputs[1]:
			if (visible and count <= 0) or (not visible and count != 0):
				failed = true
