# Steering wheels

Read steering, pedals and buttons through Godot's `Input` API as you would for a joypad. On macOS and Windows, use `SteeringWheel` to send forces back to the wheel.

```gdscript
var wheel := SteeringWheel.new()


func _ready() -> void:
	if wheel.find_wheel().is_empty():
		return
	wheel.open()


func _physics_process(_delta: float) -> void:
	wheel.force = steering_force
	wheel.damper = 0.3
```

Update the forces during physics processing. A separate thread sends them at the rate the wheel accepts, independently of the frame rate.

Alongside steady force, you can apply engine vibration, road texture, damping, friction, a steering spring and a column lock. Use `set_spring()` for a spring that pushes towards the centre regardless of the axis direction. Set `rev_lights` on supported wheels, including the Logitech G27, G29 and G923 for PlayStation.

On macOS it drives Logitech, Thrustmaster, Fanatec and Simagic wheels and generic HID force feedback wheels; on Windows, any DirectInput force feedback wheel. Elsewhere `find_wheel()` returns an empty dictionary and nothing happens.

On macOS, turn on `input_devices/steering_wheels` in Project Settings for the wheel's axes and buttons to reach `Input`. Otherwise Apple's Game Controller framework takes the controllers and doesn't pass wheels on. With it on, every controller is read through SDL's own drivers instead, which support most popular controllers, so it's only worth turning on in games played with a wheel.

The force feedback doesn't need Godot: `WheelSession` (`modules/force_feedback/wheel_session.h`) is the same thread and wheels as plain C++, which other programs can build into their own, without exceptions or RTTI. Everything in the module except `steering_wheel.*`, `steering_wheel_hats.*` and `register_types.*` builds outside Godot; on macOS it opens wheels without taking them over, so other programs can still read their input.

`SteeringWheelHats` reads hat switches and the extra buttons some wheels have that don't come through as joypad buttons.

The class reference has every method: [SteeringWheel](../reference/SteeringWheel.md) and [SteeringWheelHats](../reference/SteeringWheelHats.md). `samples/force_feedback` tries a wheel with sliders.
