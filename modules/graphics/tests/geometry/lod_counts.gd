extends SceneTree
## Draw an indexed quad with a single-triangle LOD. Every instance
## must contribute to the viewport's count at either distance.
## Run in an empty windowed project, with a real rendering device.

func _initialize() -> void:
	_run.call_deferred()


func _run() -> void:
	var camera := Camera3D.new()
	root.add_child(camera)
	var arrays := []
	arrays.resize(Mesh.ARRAY_MAX)
	arrays[Mesh.ARRAY_VERTEX] = PackedVector3Array([
		Vector3(-0.3, 0.3, 0), Vector3(0.3, 0.3, 0),
		Vector3(0.3, -0.3, 0), Vector3(-0.3, -0.3, 0)])
	arrays[Mesh.ARRAY_INDEX] = PackedInt32Array([0, 1, 2, 0, 2, 3])
	var mesh := ArrayMesh.new()
	mesh.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, arrays, [], {0.1: PackedInt32Array([0, 1, 2])})
	var copies := MultiMesh.new()
	copies.transform_format = MultiMesh.TRANSFORM_3D
	copies.mesh = mesh
	copies.instance_count = 3
	for i in 3:
		copies.set_instance_transform(i, Transform3D(Basis.IDENTITY, Vector3(i - 1, 0, -4)))
	var batch := MultiMeshInstance3D.new()
	batch.multimesh = copies
	root.add_child(batch)
	var failed := false
	for threshold in [0.0, 0.1, 100.0]:
		root.mesh_lod_threshold = threshold
		for visible in [1, 3]:
			copies.visible_instance_count = visible
			for frame in 4:
				await RenderingServer.frame_post_draw
			var count := root.get_render_info(Viewport.RENDER_INFO_TYPE_VISIBLE, Viewport.RENDER_INFO_PRIMITIVES_IN_FRAME)
			var expected: int = visible * (1 if threshold == 100.0 else 2)
			print("threshold ", threshold, " copies ", visible, " primitives ", count, " expected ", expected)
			if count != expected:
				failed = true

	# The position-only mesh has no reduced level. Colour can still use
	# its triangle while the sun and the prepass see valid index buffers.
	var shadow := ArrayMesh.new()
	shadow.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, arrays)
	mesh.shadow_mesh = shadow
	var sun := DirectionalLight3D.new()
	sun.directional_shadow_mode = DirectionalLight3D.SHADOW_ORTHOGONAL
	sun.directional_shadow_max_distance = 12.0
	sun.shadow_enabled = true
	root.add_child(sun)
	for threshold in [0.0, 100.0]:
		root.mesh_lod_threshold = threshold
		for visible in [1, 3]:
			copies.visible_instance_count = visible
			for frame in 4:
				await RenderingServer.frame_post_draw
			var count := root.get_render_info(Viewport.RENDER_INFO_TYPE_VISIBLE, Viewport.RENDER_INFO_PRIMITIVES_IN_FRAME)
			var shadows := root.get_render_info(Viewport.RENDER_INFO_TYPE_SHADOW, Viewport.RENDER_INFO_PRIMITIVES_IN_FRAME)
			var expected: int = visible * (1 if threshold == 100.0 else 2)
			print("separate shadow threshold ", threshold, " copies ", visible, " primitives ", count, " shadow ", shadows)
			if count != expected or shadows != visible * 2:
				failed = true
	quit(1 if failed else 0)
