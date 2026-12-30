extends SceneTree
## Real window and readback. Exercise 2D on its own, then on top of 3D.
## purr --path samples/graphics --windowed --xr-mode off -s renderer_test.gd

var failures := 0

func _initialize() -> void:
	_run.call_deferred()

func _check(ok: bool, label: String) -> void:
	if not ok:
		failures += 1
		push_error(label)

func _frames(count: int) -> void:
	for frame in count:
		await RenderingServer.frame_post_draw

func _run() -> void:
	DisplayServer.window_set_mode(DisplayServer.WINDOW_MODE_WINDOWED)
	DisplayServer.window_move_to_foreground()
	root.size = Vector2i(960, 540)
	var vp := root.get_viewport_rid()
	RenderingServer.viewport_set_measure_render_time(vp, true)
	var mark := ColorRect.new()
	mark.position = Vector2(16, 16)
	mark.size = Vector2(80, 48)
	mark.color = Color(0, 1, 0)
	root.add_child(mark)
	await _frames(20)
	var gpu: Array[float] = []
	for i in 48:
		await RenderingServer.frame_post_draw
		gpu.append(RenderingServer.viewport_get_measured_render_time_gpu(vp))
	gpu.sort()
	var canvas := root.get_texture().get_image()
	_check(canvas.get_pixel(32, 32).g > 0.95, "Canvas colour")
	print("2D only GPU median ms ", gpu[24], " draws ", Performance.get_monitor(Performance.RENDER_TOTAL_DRAW_CALLS_IN_FRAME))
	var camera := Camera3D.new()
	camera.projection = Camera3D.PROJECTION_ORTHOGONAL
	camera.size = 3.0
	camera.position = Vector3(0, 0, 4)
	var env := Environment.new()
	env.background_mode = Environment.BG_COLOR
	env.background_color = Color.BLACK
	env.ambient_light_source = Environment.AMBIENT_SOURCE_DISABLED
	env.reflected_light_source = Environment.REFLECTION_SOURCE_DISABLED
	camera.environment = env
	root.add_child(camera)
	var sun := DirectionalLight3D.new()
	sun.light_energy = 2.0
	root.add_child(sun)
	var pane := MeshInstance3D.new()
	var quad := QuadMesh.new()
	quad.size = Vector2(5, 3)
	pane.mesh = quad
	var material := ShaderMaterial.new()
	material.shader = Shader.new()
	material.shader.code = """
shader_type spatial;
void fragment() {
	ALBEDO = vec3(0.5);
	ROUGHNESS = 1.0;
	EMISSION = vec3(0.02);
	DIRECTIONAL_VISIBILITY = UV.x < 0.5 ? 0.0 : 1.0;
}
"""
	pane.material_override = material
	root.add_child(pane)
	await _frames(20)
	var lit := root.get_texture().get_image()
	var left := lit.get_pixelv(lit.get_size() * Vector2i(1, 2) / 4)
	var right := lit.get_pixelv(lit.get_size() * Vector2i(3, 2) / 4)
	_check(lit.get_pixel(32, 32).g > 0.95, "Canvas over geometry")
	# Compare with the same exposure and output format, with the sun off.
	sun.visible = false
	await _frames(4)
	var unlit := root.get_texture().get_image()
	var emissive := unlit.get_pixelv(unlit.get_size() * Vector2i(1, 2) / 4)
	_check(emissive.r > 0.0 and absf(left.r - emissive.r) < 0.01 and right.r - left.r > 0.25, "Directional attenuation preserves emission")
	sun.visible = true
	var lamp := OmniLight3D.new()
	lamp.position = Vector3(0, 0, 1)
	lamp.light_energy = 4.0
	lamp.omni_range = 6.0
	root.add_child(lamp)
	await _frames(10)
	var fill := root.get_texture().get_image()
	var local := fill.get_pixelv(fill.get_size() * Vector2i(1, 2) / 4)
	_check(local.r > left.r + 0.12, "Directional attenuation preserves local light")
	# Cross several packed tag-word boundaries and shrink again. The
	# total input stays constant. A stale tag would leave a bright stripe.
	var extra: Array[OmniLight3D] = [lamp]
	for i in 64:
		var copy := lamp.duplicate() as OmniLight3D
		root.add_child(copy)
		extra.append(copy)
	for count in [65, 64, 33, 32, 31, 1, 0]:
		for i in extra.size():
			extra[i].visible = i < count
			extra[i].light_energy = 4.0 / maxf(1.0, count)
		await _frames(4)
		var sample := root.get_texture().get_image()
		var pixel := sample.get_pixelv(sample.get_size() * Vector2i(1, 2) / 4)
		var expected := local.r if count > 0 else emissive.r
		_check(absf(pixel.r - expected) < 0.025, "Light packing at %d lights, expected %.4f saw %.4f" % [count, expected, pixel.r])
	# Project a white centre through an otherwise black slide. Compare
	# both sides after moving the light, then after dropping its shadow.
	sun.visible = false
	var slide := Image.create_empty(64, 64, false, Image.FORMAT_RGBA8)
	slide.fill(Color.BLACK)
	slide.fill_rect(Rect2i(22, 0, 20, 64), Color.WHITE)
	var spot := SpotLight3D.new()
	spot.position = Vector3(-0.6, 0, 2)
	spot.light_projector = ImageTexture.create_from_image(slide)
	spot.light_energy = 5.0
	spot.spot_range = 6.0
	spot.spot_angle = 44.0
	root.add_child(spot)
	_check(OS.has_feature("unshadowed_light_projectors"), "Projector support")
	for shadow in [false, true, false]:
		spot.shadow_enabled = shadow
		for side in [-1, 1]:
			spot.position.x = side * 0.6
			await _frames(6)
			var projected := root.get_texture().get_image()
			var middle := projected.get_size() / 2
			var delta := Vector2i(roundi(middle.y * 0.4) * side, 0)
			var stripe := projected.get_pixelv(middle + delta)
			var dark := projected.get_pixelv(middle - delta)
			_check(stripe.r - dark.r > 0.24 and absf(dark.r - emissive.r) < 0.025,
					"Projector shadows %s side %d, bright %.4f dark %.4f" % [shadow, side, stripe.r, dark.r])
	spot.visible = false
	await _test_grid(env, emissive)
	await _test_lightmap(pane, emissive)
	await _test_curve()
	print("Renderer ", RenderingServer.get_current_rendering_method(), " driver ", RenderingServer.get_current_rendering_driver_name(), " shaded ", left.r, " sun ", right.r, " local ", local.r, " failures ", failures)
	quit(1 if failures else 0)


# First use of a baked pass after drawing live and indirect lighting.
# A one-colour texture makes the test independent of the quad's UV2.
func _test_lightmap(pane: MeshInstance3D, baseline: Color) -> void:
	var img := Image.create_empty(4, 4, false, Image.FORMAT_RGBAH)
	img.fill(Color(0.01, 0.02, 0.65))
	var texture := Texture2DArray.new()
	_check(texture.create_from_images([img]) == OK, "Lightmap texture")
	var lm := RenderingServer.lightmap_create()
	RenderingServer.lightmap_set_textures(lm, texture.get_rid(), false)
	RenderingServer.lightmap_set_probe_bounds(lm, AABB(Vector3(-4, -4, -4), Vector3(8, 8, 8)))
	var instance := RenderingServer.instance_create2(lm, root.world_3d.scenario)
	var uv := Rect2(0, 0, 1, 1)
	RenderingServer.instance_geometry_set_lightmap(pane.get_instance(), instance, uv, 0)
	await _frames(8)
	var point := root.size / 2
	var blue := root.get_texture().get_image().get_pixelv(point)
	_check(blue.b > blue.r + 0.18, "Late lightmap reaches card %s" % blue)
	RenderingServer.instance_geometry_set_lightmap(pane.get_instance(), RID(), uv, 0)
	RenderingServer.free_rid(instance)
	RenderingServer.free_rid(lm)
	await _frames(6)
	var plain := root.get_texture().get_image().get_pixelv(point)
	_check(absf(plain.b - baseline.b) < 0.01, "Removing lightmap restores material")


func _test_grid(env: Environment, baseline: Color) -> void:
	# No geometry in the camera except the grey test card. A diffuse
	# green floor behind and below the lens exists only in the grid.
	var floor_faces := PackedVector3Array([Vector3(-20, -2, -20), Vector3(-20, -2, 20), Vector3(20, -2, 20),
			Vector3(-20, -2, -20), Vector3(20, -2, 20), Vector3(20, -2, -20)])
	var geom := [[floor_faces, Color(0.02, 0.65, 0.03)]]
	var grid := RadianceGrid.voxelize(Vector3.ZERO, 1.0, 16, geom)
	var solar := grid.trace(Vector3.UP, Color.WHITE, Color.BLACK, PackedFloat32Array())
	_check(solar.size() == 16 * 16 * 10 * 8, "Two hemispheres")
	_check(solar == grid.trace(Vector3.UP, Color.WHITE, Color.BLACK, PackedFloat32Array()), "Stable directions")
	# The lattice stays fixed on the map as the window advances four cells.
	var moved := RadianceGrid.voxelize(Vector3(4, 0, 0), 1.0, 16, geom)
	var shifted_bytes := moved.trace(Vector3.UP, Color.WHITE, Color.BLACK, PackedFloat32Array())
	var match_all := true
	for row in 16 * 20:
		var first := row * 64
		if solar.slice(first + 16, first + 64) != shifted_bytes.slice(first, first + 48):
			match_all = false
			break
	_check(match_all, "The same world probes survive crossing a grid boundary")
	var ceiling := floor_faces.duplicate()
	for i in ceiling.size():
		ceiling[i].y += 5.0
	var enclosed := RadianceGrid.voxelize(Vector3.ZERO, 1.0, 16, geom + [[ceiling, Color.BLACK]])
	var shaded := enclosed.trace(Vector3.UP, Color.WHITE, Color.BLACK, PackedFloat32Array())
	var under := 4 * ((10 * 16 + 5 * 16 + 8) * 16 + 8)
	_check(solar[under + 1] > 0 and shaded[under + 1] == 0, "An intervening slab blocks sunlight")
	# The same crown can stand in many places. It dims rays passing through
	# it without turning the whole canopy into an opaque ceiling.
	var leaves := RadianceGrid.bake_transmission(ceiling, 0.75)
	_check(not leaves.is_empty(), "Open leaf cards have projected area")
	var placements := [Transform3D.IDENTITY, Transform3D(Basis.IDENTITY, Vector3(110, 0, 0))]
	var leafy := RadianceGrid.voxelize(Vector3.ZERO, 1.0, 16, geom, [[leaves, placements, 1.0]])
	var leafy_light := leafy.trace(Vector3.UP, Color.WHITE, Color.BLACK, PackedFloat32Array())
	var open_sky := grid.trace(Vector3.ZERO, Color.BLACK, Color.WHITE, PackedFloat32Array())
	var canopy := leafy.trace(Vector3.ZERO, Color.BLACK, Color.WHITE, PackedFloat32Array())
	var roof := enclosed.trace(Vector3.ZERO, Color.BLACK, Color.WHITE, PackedFloat32Array())
	_check(roof[under + 1] < canopy[under + 1] and canopy[under + 1] < open_sky[under + 1],
		"Overcast bounce sees the sky through leaves but not a slab")
	var winter := RadianceGrid.voxelize(Vector3.ZERO, 1.0, 16, geom, [[leaves, placements, 0.12]])
	var winter_light := winter.trace(Vector3.UP, Color.WHITE, Color.BLACK, PackedFloat32Array())
	_check(leafy_light[under + 1] > 0 and leafy_light[under + 1] < winter_light[under + 1]
		and winter_light[under + 1] < solar[under + 1], "Seasonal transmission attenuates bounced sunlight")
	var slab := RadianceGrid.voxelize(Vector3.ZERO, 1.0, 16, geom + [[ceiling, Color.BLACK]], [[leaves, placements, 1.0]])
	_check(slab.trace(Vector3.UP, Color.WHITE, Color.BLACK, PackedFloat32Array()) == shaded, "An opaque deck keeps its coverage under a crown")
	var displaced := RadianceGrid.voxelize(Vector3(4, 0, 0), 1.0, 16, geom, [[leaves, placements, 1.0]])
	var displaced_light := displaced.trace(Vector3.UP, Color.WHITE, Color.BLACK, PackedFloat32Array())
	for row in 16 * 20:
		var first := row * 64
		if leafy_light.slice(first + 16, first + 64) != displaced_light.slice(first, first + 48):
			_check(false, "Transmitting cells stay fixed across a probe shift")
			break
	var spot := PackedFloat32Array([0, 0, 0, 4, 4, 4, 8, 0, -1, 0, 0.5])
	var aimed := grid.trace(Vector3.ZERO, Color.BLACK, Color.BLACK, spot)
	spot[8] = 1.0
	var away := grid.trace(Vector3.ZERO, Color.BLACK, Color.BLACK, spot)
	_check(aimed[under + 1] > 0 and away[under + 1] == 0, "A spotlight only illuminates within its cone")
	var rgb := PackedByteArray([39, 211, 48, 39, 211, 48])
	var walls := RadianceGrid.voxelize(Vector3.ZERO, 1.0, 16, [[floor_faces, rgb]])
	var painted := walls.trace(Vector3.UP, Color.WHITE, Color.BLACK, PackedFloat32Array())
	var flat := RadianceGrid.voxelize(Vector3.ZERO, 1.0, 16, [[floor_faces, Color.hex(0x27d330ff).srgb_to_linear()]])
	_check(painted == flat.trace(Vector3.UP, Color.WHITE, Color.BLACK, PackedFloat32Array()), "Paint matches the wall shader")
	var wall_faces := PackedVector3Array([Vector3(2, -2, -20), Vector3(2, 20, -20), Vector3(2, 20, 20),
			Vector3(2, -2, -20), Vector3(2, 20, 20), Vector3(2, -2, 20)])
	var corner := RadianceGrid.voxelize(Vector3.ZERO, 1.0, 32, [[floor_faces, Color.GREEN], [wall_faces, Color.WHITE]])
	var two := corner.trace(Vector3.UP, Color.WHITE, Color.BLACK, PackedFloat32Array())
	# An upward ray cannot see the floor. Its return must be the wall
	# reflecting light that landed on the floor first.
	var probe := 4 * ((6 * 32 + 16) * 32 + 16)
	_check(two[probe + 1] > 10 and two[probe] == 0, "Second bounce reaches the shaded wall")
	var red_wall := RadianceGrid.voxelize(Vector3.ZERO, 1.0, 32, [[wall_faces, Color.RED]])
	var across := red_wall.trace(Vector3.ZERO, Color.BLACK, Color.WHITE, PackedFloat32Array())
	var plane := 32 * 32 * 12 * 4
	_check(across.size() == 6 * plane, "Directional field layout")
	# The other side of a broad road. At 2 m spacing this wall is
	# beyond sixteen voxels from the centre of the field.
	var opposite := wall_faces.duplicate()
	for i in opposite.size():
		opposite[i].x = 22.0
	var distant := RadianceGrid.voxelize(Vector3.ZERO, 2.0, 32, [[opposite, Color.RED]])
	var reflected := distant.trace(Vector3.ZERO, Color.BLACK, Color.WHITE, PackedFloat32Array())
	_check(reflected[probe + 2 * plane] > 0 and reflected[probe + 3 * plane] == 0,
			"Far facade reflects only toward the street")
	_check(across[probe + 2 * plane] > 28 and across[probe + 3 * plane] == 0,
			"Red light on the wall-facing side only")
	grid.publish(env, Vector3.ZERO, solar)
	await _frames(6)
	var point := root.size / 2
	var green := root.get_texture().get_image().get_pixelv(point)
	_check(green.g > green.r + 0.15, "Offscreen colour reaches the grey card")
	grid.rebase(Vector3(128, 0, 0))
	await _frames(6)
	var shifted := root.get_texture().get_image().get_pixelv(point)
	_check(absf(shifted.g - baseline.g) < 0.01, "Moving the field outside the view restores the material")
	grid.rebase(Vector3.ZERO)
	var dark := grid.trace(Vector3.ZERO, Color.BLACK, Color.BLACK, PackedFloat32Array())
	grid.publish(env, Vector3.ZERO, dark)
	await _frames(6)
	var black := root.get_texture().get_image().get_pixelv(point)
	_check(absf(black.g - baseline.g) < 0.01, "Sun switched off")
	var lamps := PackedFloat32Array([0, 0, 0, 0, 5, 0, 8, 0, 0, 0, -1])
	grid.publish(env, Vector3.ZERO, grid.trace(Vector3.ZERO, Color.BLACK, Color.BLACK, lamps))
	await _frames(6)
	var lamp := root.get_texture().get_image().get_pixelv(point)
	_check(lamp.g > black.g + 0.10, "A changing local emitter illuminates the floor")
	var empty := RadianceGrid.voxelize(Vector3.ZERO, 1.0, 16, [])
	empty.publish(env, Vector3.ZERO, empty.trace(Vector3.UP, Color.WHITE, Color.BLACK, lamps))
	grid.detach()
	await _frames(6)
	_check(absf(root.get_texture().get_image().get_pixelv(point).g - baseline.g) < 0.01, "No bounce after streaming out the floor")
	grid.publish(env, Vector3.ZERO, solar)
	empty.detach()
	await _frames(6)
	_check(absf(root.get_texture().get_image().get_pixelv(point).g - green.g) < 0.01, "Old owner cannot unbind the replacement")
	grid.detach()
	# Turn the same wall to face the camera's card, first behind it
	# and then in front. No raster geometry, only bounced light.
	for side: float in [-1.0, 1.0]:
		var end := wall_faces.duplicate()
		for i in end.size():
			end[i] = Vector3(end[i].z, end[i].y, side * end[i].x)
		var field := RadianceGrid.voxelize(Vector3.ZERO, 1.0, 32, [[end, Color.RED]])
		field.publish(env, Vector3.ZERO, field.trace(Vector3.ZERO, Color.BLACK, Color.WHITE, PackedFloat32Array()))
		await _frames(6)
		var lit := root.get_texture().get_image().get_pixelv(point)
		_check(lit.r > baseline.r + 0.12 if side > 0 else absf(lit.r - baseline.r) < 0.01, "Directional wall on GPU")
		field.detach()
	print("Grid offscreen ", green, " shifted ", shifted, " lamp ", lamp, " dark ", black)


# Measure the transfer function on a flat unlit chart. A texture used by
# another camera must survive readback before applying the display curve.
func _test_curve() -> void:
	var view := SubViewport.new()
	view.size = Vector2i(256, 64)
	view.own_world_3d = true
	view.render_target_update_mode = SubViewport.UPDATE_ALWAYS
	root.add_child(view)
	var camera := Camera3D.new()
	camera.position.z = 2.0
	camera.projection = Camera3D.PROJECTION_ORTHOGONAL
	camera.size = 1.0
	var env := Environment.new()
	camera.environment = env
	view.add_child(camera)
	var pane := MeshInstance3D.new()
	var quad := QuadMesh.new()
	quad.size = Vector2(4, 1)
	pane.mesh = quad
	var material := ShaderMaterial.new()
	material.shader = Shader.new()
	material.shader.code = """
shader_type spatial;
render_mode unshaded, fog_disabled;
void fragment() {
	ALBEDO = UV.x < 0.1 ? vec3(0.02) : UV.x < 0.25 ? vec3(0.18) : (UV.x < 0.5 ? vec3(1.0) :
			(UV.x < 0.75 ? vec3(4.0) : vec3(4.0, 0.08, 0.26)));
}
"""
	pane.material_override = material
	view.add_child(pane)
	await _frames(8)
	var chart := view.get_texture().get_image()
	var dark := chart.get_pixel(12, 32).srgb_to_linear()
	_check(dark.r > 0.014 and dark.r < 0.02, "Shadow detail above black, %.4f" % dark.r)
	var grey := chart.get_pixel(32, 32)
	var paper := chart.get_pixel(96, 32)
	var lamp := chart.get_pixel(160, 32)
	var neon := chart.get_pixel(224, 32)
	print("Parametric shadow ", dark.r, " grey ", grey, " paper ", paper, " lamp ", lamp, " neon ", neon)
	_check(absf(grey.srgb_to_linear().r - 0.18) < 0.012, "Middle grey stays fixed")
	_check(lamp.r > paper.r + 0.04 and paper.r > grey.r + 0.18, "Highlight separation")
	_check(neon.r > neon.b and neon.b > neon.g, "Neon hue")
	env.tonemap_parametric_slope = 0.5
	await _frames(4)
	var soft := view.get_texture().get_image()
	_check(absf(soft.get_pixel(32, 32).r - grey.r) < 0.01 and soft.get_pixel(96, 32).r < paper.r - 0.03, "Contrast pivots around middle grey")
	view.use_hdr_2d = true
	await _frames(6)
	var raw := view.get_texture().get_image()
	print("HDR intermediate ", raw.get_pixel(160, 32))
	_check(absf(raw.get_pixel(160, 32).r - 4.0) < 0.02 and absf(raw.get_pixel(32, 32).r - 0.18) < 0.005, "Scene-linear HDR for capture and picking")
	view.queue_free()
