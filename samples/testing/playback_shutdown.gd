extends SceneTree
## Close with idle and fading streams. The dummy driver may never
## deliver the final mix required to retire either playback.
## Run with --headless --verbose -s playback_shutdown.gd and check
## the process log for retained streams after the tree has shut down.

func _initialize() -> void:
	_exercise.call_deferred()

func _exercise() -> void:
	var silence := AudioStreamWAV.new()
	silence.format = AudioStreamWAV.FORMAT_16_BITS
	var frames := PackedByteArray()
	frames.resize(48000)
	frames.fill(0)
	silence.data = frames
	silence.loop_mode = AudioStreamWAV.LOOP_FORWARD
	silence.loop_end = frames.size() >> 1
	for i in 16:
		var out := AudioStreamPlayer.new()
		root.add_child(out)
		out.stream = silence
		out.play()
		out.stream_paused = (i % 2 == 0)
		if i % 3 == 0:
			out.stop()
	print("queued 16 playback streams")
	quit()

