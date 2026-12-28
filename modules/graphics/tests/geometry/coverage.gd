extends SceneTree
## The green sheet is an instanced cutout. Through its holes a red
## surface must remain visible. A blue transparent
## pane behind it should tint the holes without tinting the green.
## Run with a real device, with and without the depth prepass.

func _initialize() -> void:
	_run.call_deferred()


func _sheet(z: float, modes: String, fragment: String) -> void:
	var shader := Shader.new()
	shader.code = "shader_type spatial; render_mode unshaded, " + modes + "; void fragment() {" + fragment + "}"
	var material := ShaderMaterial.new()
	material.shader = shader
	var quad := QuadMesh.new()
	quad.size = Vector2(4.0, 4.0)
	var batch := MultiMesh.new()
	batch.transform_format = MultiMesh.TRANSFORM_3D
	batch.mesh = quad
	batch.instance_count = 1
	batch.set_instance_transform(0, Transform3D(Basis.IDENTITY, Vector3(0, 0, z)))
	var holder := MultiMeshInstance3D.new()
	holder.multimesh = batch
	holder.material_override = material
	root.add_child(holder)


func _run() -> void:
	var camera := Camera3D.new()
	camera.projection = Camera3D.PROJECTION_ORTHOGONAL
	camera.size = 2.0
	root.add_child(camera)
	_sheet(-2.0, "depth_draw_always, alpha_to_coverage", """
		ALBEDO = vec3(0.0, 1.0, 0.0);
		ALPHA = UV.x < 0.44 ? 0.0 : UV.x > 0.56 ? 1.0 : 0.75;
		ALPHA_SCISSOR_THRESHOLD = 0.5;
		ALPHA_ANTIALIASING_EDGE = 0.25;
		ALPHA_TEXTURE_COORDINATE = UV * 16.0;
	""")
	_sheet(-3.0, "blend_mix", "ALBEDO = vec3(0.0, 0.0, 1.0); ALPHA = 0.5;")
	_sheet(-4.0, "depth_draw_opaque", "ALBEDO = vec3(1.0, 0.0, 0.0);")
	# A separate opaque swatch gives the actual green after Parametric.
	_sheet(-1.5, "depth_draw_opaque", "ALBEDO = vec3(0.0, 1.0, 0.0); ALPHA = step(0.72, UV.x); ALPHA_SCISSOR_THRESHOLD = 0.5;")
	var failed := false
	for samples in [Viewport.MSAA_DISABLED, Viewport.MSAA_4X]:
		root.msaa_3d = samples
		for i in 12:
			await RenderingServer.frame_post_draw
		var image := root.get_texture().get_image()
		var y := image.get_height() >> 1
		var x := image.get_width() >> 2
		var hole := image.get_pixel(x, y)
		var edge := image.get_pixel(2 * x, y)
		var leaf := image.get_pixel(3 * x, y)
		var green := image.get_pixel(image.get_width() - 12, y)
		print("coverage ", samples, " hole ", hole, " edge ", edge, " leaf ", leaf, " solid ", green)
		if hole.r < 0.3 or hole.b < 0.3 or hole.g > 0.05 or leaf.g < 0.7 or not leaf.is_equal_approx(green):
			failed = true
		if samples == Viewport.MSAA_4X and (edge.g < 0.15 or edge.g > leaf.g - 0.06 or edge.b < leaf.b + 0.06):
			failed = true
	quit(1 if failed else 0)

