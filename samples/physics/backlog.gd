extends SceneTree
## Run with --headless --fixed-fps 60 -s backlog.gd from this project.
## Hold the four configured workers while the physics barrier advances
## the same body for long enough to exhaust the old fixed job pool.

const WORKERS := 4
var gate := Semaphore.new()
var started := Semaphore.new()
var finished := Semaphore.new()


func _initialize() -> void:
	_run.call_deferred()


func _hold() -> void:
	started.post()
	gate.wait()


func _watchdog() -> bool:
	var deadline := Time.get_ticks_msec() + 2500
	while Time.get_ticks_msec() < deadline:
		if finished.try_wait():
			return false
		OS.delay_msec(5)
	# A regression should fail the test, not hang it.
	gate.post(WORKERS)
	return true


func _run() -> void:
	var body := RigidBody3D.new()
	body.can_sleep = false
	body.linear_damp_mode = RigidBody3D.DAMP_MODE_REPLACE
	var collision := CollisionShape3D.new()
	collision.shape = SphereShape3D.new()
	body.add_child(collision)
	root.add_child(body)
	for i in 5:
		await physics_frame
	var watchdog := Thread.new()
	if watchdog.start(_watchdog) != OK:
		quit(1)
		return
	var tasks: Array[int] = []
	for i in WORKERS:
		tasks.append(WorkerThreadPool.add_task(_hold, true))
	for i in WORKERS:
		started.wait()
	var begin := Time.get_ticks_usec()
	var worst := 0
	var previous := begin
	var y := body.position.y
	for i in 240:
		await physics_frame
		var now := Time.get_ticks_usec()
		worst = maxi(worst, now - previous)
		previous = now
	var descent := y - body.position.y
	finished.post()
	var expired: bool = watchdog.wait_to_finish()
	if not expired:
		gate.post(WORKERS)
	for task in tasks:
		WorkerThreadPool.wait_for_task_completion(task)
	print("Jolt occupied workers: 240 ticks in ", previous - begin, " us, longest ", worst, " us, descent ", descent, " m, watchdog ", expired)
	var resume := body.position.y
	for i in 60:
		await physics_frame
	var further := resume - body.position.y
	var passed := not expired and absf(descent - 81.9934) < 0.02 and absf(further - 44.997) < 0.1
	print("After release: ", further, " m")
	quit(0 if passed else 1)
