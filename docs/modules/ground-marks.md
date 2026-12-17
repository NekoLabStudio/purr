# Ground marks

Attach a `GroundMarks3D` node to each wheel, ski or foot that leaves a trail. Turn on `emitting` while it touches the ground and should leave a mark.

```gdscript
func _physics_process(delta: float) -> void:
	$RearLeftMarks.emitting = is_skidding()
```

After moving `spacing` metres, the node casts a ray down to `ground_distance`, ignoring its own body. Use `MODE_STRIP` for a continuous tyre or ski track. The strip breaks when the ray misses. Use `MODE_STAMPS` for separate footprints of size `length`.

Marks fade at the end of `lifetime` seconds. Limit the number visible at once with `max_marks`.

Without a `material`, the marks are plain and dark. For a tread or a footprint, give it a material with the mark as its texture, set to take its albedo from vertex colour so the marks fade. The marks stay put when the world shifts.
