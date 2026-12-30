extends SceneTree
## purr --path samples/graphics --windowed --xr-mode off -s reflection_order.gd
## Each probe sees a different colour. The camera sees only their common receiver.

var failed := false


func _initialize() -> void:
	_run.call_deferred()


func _process(delta: float) -> bool:
	if not RenderingServer.render_loop_enabled:
		RenderingServer.force_draw(false, delta)
	return false


func _panel(parent: Node3D, layer: int, colour: Color) -> void:
	var panel := MeshInstance3D.new()
	var quad := QuadMesh.new()
	quad.size = Vector2(16, 16)
	panel.mesh = quad
	panel.layers = layer
	var material := StandardMaterial3D.new()
	material.albedo_color = colour
	if layer == 1:
		material.metallic = 1.0
		material.roughness = 0.02
	else:
		panel.rotation.y = PI
		panel.position.z = 3.0
		material.shading_mode = BaseMaterial3D.SHADING_MODE_UNSHADED
	panel.material_override = material
	parent.add_child(panel)


func _probe(parent: Node3D, x: float, layer: int, extent: float) -> ReflectionProbe:
	var probe := ReflectionProbe.new()
	probe.size = Vector3.ONE * extent
	probe.position.x = x
	probe.cull_mask = layer
	probe.reflection_mask = 1
	probe.box_projection = true
	parent.add_child(probe)
	return probe


func _sample(label: String, red: bool) -> void:
	for i in 50:
		await RenderingServer.frame_post_draw
	var image := root.get_texture().get_image()
	var sample := image.get_pixelv(image.get_size() / 2)
	print(label, " ", sample)
	if (sample.r - sample.b) * (1.0 if red else -1.0) < 0.45:
		push_error("Unexpected reflection in " + label)
		failed = true


func _run() -> void:
	DisplayServer.window_set_mode(DisplayServer.WINDOW_MODE_WINDOWED)
	root.size = Vector2i(256, 256)
	var world := Node3D.new()
	root.add_child(world)
	var camera := Camera3D.new()
	camera.position.z = 2.0
	camera.cull_mask = 1
	camera.environment = Environment.new()
	camera.environment.background_mode = Environment.BG_COLOR
	camera.environment.background_color = Color.BLACK
	camera.environment.ambient_light_source = Environment.AMBIENT_SOURCE_DISABLED
	world.add_child(camera)
	_panel(world, 1, Color.WHITE)
	_panel(world, 2, Color.RED)
	_panel(world, 4, Color.BLUE)
	var red_probe := _probe(world, -1.0, 2, 16.0)
	var blue_probe := _probe(world, 1.0, 4, 16.0)
	await _sample("equal boxes", true)
	red_probe.free()
	await _sample("east alone", false)
	red_probe = _probe(world, -1.0, 2, 16.0)
	await _sample("recreated west", true)
	world.position = Vector3(1000, 0, -1000)
	await _sample("after origin shift", true)
	# Keep the allocation order and change only the transforms.
	red_probe.position.x = 1.0
	blue_probe.position.x = -1.0
	await _sample("swapped sites", false)
	red_probe.position.x = -1.0
	red_probe.rotation.y = 0.25
	await _sample("shared centre", true)
	blue_probe.rotation.y = 0.5
	await _sample("rotated second box", false)
	red_probe.size = Vector3.ONE * 10.0
	await _sample("smaller box", true)
	quit(1 if failed else 0)

