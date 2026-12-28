extends SceneTree
## purr --path samples/culling --windowed --xr-mode off -s test.gd
## Keep every worker occupied through a frame. Both scene culling and the
## occlusion rays must finish without waiting for a worker to become free.

const TIMEOUT_MS := 1000
const PER_SIDE := 36

var workers := int(ProjectSettings.get_setting("threading/worker_pool/max_threads"))
var entered := Semaphore.new()
var release := Semaphore.new()
var expired := Semaphore.new()


func _initialize() -> void:
	_run.call_deferred()


func _occupy(_index: int) -> void:
	var until := Time.get_ticks_msec() + TIMEOUT_MS
	entered.post()
	while not release.try_wait():
		if Time.get_ticks_msec() >= until:
			expired.post()
			return
		OS.delay_msec(1)


func _check_frame(view: SubViewport, expected: int, backlog := false) -> bool:
	for i in 18:
		await process_frame
	var group := WorkerThreadPool.add_group_task(_occupy, workers, workers, true)
	var until := Time.get_ticks_msec() + TIMEOUT_MS
	var waiting := 0
	while waiting < workers and Time.get_ticks_msec() < until:
		if entered.try_wait():
			waiting += 1
		else:
			OS.delay_msec(1)

	# Check both empty and occupied ready queues. The unrelated task
	# must still run exactly once when the pool becomes available.
	var marker := Semaphore.new()
	var queued := WorkerThreadPool.add_task(marker.post, true) if backlog else -1
	var start := Time.get_ticks_usec()
	# Exercise the draw itself even if window presentation is suspended.
	RenderingServer.force_draw(false)
	var elapsed := Time.get_ticks_usec() - start
	var visible := RenderingServer.viewport_get_render_info(view.get_viewport_rid(),
			RenderingServer.VIEWPORT_RENDER_INFO_TYPE_VISIBLE, RenderingServer.VIEWPORT_RENDER_INFO_OBJECTS_IN_FRAME)
	release.post(workers)
	WorkerThreadPool.wait_for_group_task_completion(group)
	if backlog:
		WorkerThreadPool.wait_for_task_completion(queued)
		if not marker.try_wait() or marker.try_wait():
			push_error("Queued work was lost or repeated")
			return false
	print("Visibility under load, workers %d, %d us, %d visible, expected %d" % [waiting, elapsed, visible, expected])
	if waiting != workers or expired.try_wait():
		push_error("Workers could not stay occupied for the whole frame")
		return false
	return visible == expected


func _run() -> void:
	if workers < 1:
		push_error("Use a fixed worker pool for this test")
		quit(1)
		return
	# Keep occlusion resolution constant when testing one, two or four workers.
	RenderingServer.viewport_set_occlusion_rays_per_thread(ceili(2048.0 / workers))
	var view := SubViewport.new()
	view.size = Vector2i(600, 400)
	view.own_world_3d = true
	view.render_target_update_mode = SubViewport.UPDATE_ALWAYS
	root.add_child(view)
	view.add_child(Camera3D.new())
	var mesh := BoxMesh.new()
	# Two banks of boxes exceed the threaded cull threshold even if one is hidden.
	for side in [-1, 1]:
		for i in PER_SIDE:
			var box := MeshInstance3D.new()
			box.mesh = mesh
			box.position = Vector3(side * (3.0 + i % 6 * 1.2), floori(i / 6.0) * 1.2 - 3.0, -20)
			view.add_child(box)
	var wall := OccluderInstance3D.new()
	wall.occluder = QuadOccluder3D.new()
	wall.occluder.size = Vector2(10, 10)
	wall.position = Vector3(-5, 0, -2)
	view.add_child(wall)

	view.use_occlusion_culling = false
	var ok := await _check_frame(view, 2 * PER_SIDE)
	if ok:
		view.use_occlusion_culling = true
		ok = await _check_frame(view, PER_SIDE, true)
	if ok:
		wall.hide()
		ok = await _check_frame(view, 2 * PER_SIDE)
	view.free()
	quit(0 if ok else 1)
