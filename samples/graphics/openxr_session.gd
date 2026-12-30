extends SceneTree
## A real OpenXR session. Run with --xr-mode on and wear the headset.
## The three markers should stay still in the room as the wearer turns.
## The separate stereo tests check the rendered pixels of both layers.

var failed := true


func _initialize() -> void:
	_run.call_deferred()


func _markers(parent: Node3D) -> void:
	for side in [-1, 0, 1]:
		var marker := MeshInstance3D.new()
		marker.mesh = SphereMesh.new()
		marker.scale = Vector3.ONE * 0.16
		marker.position = Vector3(0.42 * side, 0.0, -1.6 - 0.6 * absf(side))
		var material := StandardMaterial3D.new()
		material.shading_mode = BaseMaterial3D.SHADING_MODE_UNSHADED
		material.albedo_color = [Color.CORAL, Color.WHITE, Color.SKY_BLUE][side + 1]
		marker.material_override = material
		parent.add_child(marker)


func _run() -> void:
	var xr := XRServer.find_interface("OpenXR") as OpenXRInterface
	if xr == null or not xr.is_initialized() or XRServer.primary_interface != xr:
		printerr("OpenXR unavailable. Check the active runtime, headset and graphics driver.")
		quit(2)
		return

	DisplayServer.window_set_vsync_mode(DisplayServer.VSYNC_DISABLED)
	root.disable_3d = true
	var view := SubViewport.new()
	view.use_xr = true
	view.render_target_update_mode = SubViewport.UPDATE_ALWAYS
	root.add_child(view)
	var origin := XROrigin3D.new()
	view.add_child(origin)
	var camera := XRCamera3D.new()
	origin.add_child(camera)
	var target := Node3D.new()
	view.add_child(target)
	_markers(target)
	target.visible = false
	var frames := 0
	var moved := false
	var deadline := Time.get_ticks_msec() + 30000
	while Time.get_ticks_msec() < deadline and xr.is_initialized():
		await RenderingServer.frame_post_draw
		var head := XRServer.get_tracker("head") as XRPositionalTracker
		if xr.get_session_state() != OpenXRInterface.SESSION_STATE_FOCUSED or head == null \
				or not head.has_pose("default") or not head.get_pose("default").has_tracking_data:
			frames = 0
			target.visible = false
			moved = false
			continue
		if not target.visible:
			target.global_transform = camera.global_transform
			target.visible = true
			continue
		var eyes := XRServer.get_camera_offsets(camera.tracker)
		if eyes.size() != 2 or xr.get_view_count() != 2:
			break
		var separation := eyes[0].origin.distance_to(eyes[1].origin)
		if not is_finite(separation) or separation < 0.02 or separation > 0.12:
			break
		if view.get_render_info(Viewport.RENDER_INFO_TYPE_VISIBLE, Viewport.RENDER_INFO_OBJECTS_IN_FRAME) < 3:
			frames = 0
			continue
		frames += 1
		moved = moved or camera.global_basis.z.angle_to(target.global_basis.z) > deg_to_rad(2.0)
		if frames >= 180 and moved:
			print("OpenXR focused stereo frames ", frames, " size ", xr.get_render_target_size(),
					" eye spacing (m) ", separation, " display Hz ", xr.display_refresh_rate)
			failed = false
			break
	if failed:
		printerr("OpenXR requires two views, three visible markers and tracked head movement. Frames ", frames, " moved ", moved)
	view.queue_free()
	await process_frame
	quit(1 if failed else 0)
