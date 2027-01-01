#include "dynamic_resolution.h"

#include "frame_pacing.h"
#include "gpu_time.h"
#include "recommended_graphics.h"

#include "core/config/engine.h"
#include "core/object/callable_mp.h"
#include "core/object/class_db.h"
#include "core/os/os.h"
#include "scene/main/scene_tree.h"
#include "scene/main/window.h"
#include "servers/display/display_server.h"
#include "servers/rendering/rendering_device.h"
#include "servers/rendering/rendering_server.h"
#include "servers/xr/xr_interface.h"
#include "servers/xr/xr_server.h"

DynamicResolution *DynamicResolution::singleton = nullptr;

namespace {
// Scale moves in steps this size: each change configures the render buffers again, so tiny
// ones aren't worth it.
const float STEP = 0.05;
// How often it looks at the timings (frames), and the GPU time's smoothing.
const int CHECK_FRAMES = 15;
// The share of a frame the 3D view aims to take on the GPU, leaving room for the rest (2D, other
// views, spikes). It leaves more room when frames come late with the 3D view within its share.
const double HEADROOM = 0.85;
const double MIN_HEADROOM = 0.5;
const double HEADROOM_STEP = 0.05;
const double CALM_SECONDS = 4.0; // Without late frames, room left is given back after this.
const int CHECKS_BEFORE_RISING = 2; // Scale only rises after this many checks with room, a step at a time.
// The frame rate held on a screen unless the game sets one (or vertical sync is off).
const float DEFAULT_TARGET_FPS = 60.0;
} // namespace

Viewport *DynamicResolution::_viewport() const {
	if (viewport_id.is_valid()) {
		return ObjectDB::get_instance<Viewport>(viewport_id); // Gone, it's nothing: never the main viewport instead.
	}
	SceneTree *tree = SceneTree::get_singleton();
	return tree == nullptr ? nullptr : tree->get_root();
}

void DynamicResolution::set_viewport(Viewport *p_viewport) {
	// The viewport it was changing gets its own upscaler and scale back.
	const bool was_running = running;
	_stop();
	viewport_id = p_viewport != nullptr ? p_viewport->get_instance_id() : ObjectID();
	if (was_running) {
		_start();
	}
}

Viewport *DynamicResolution::get_viewport() const {
	return ObjectDB::get_instance<Viewport>(viewport_id);
}

float DynamicResolution::get_frame_rate_target() const {
	if (target_fps > 0.0) {
		return target_fps;
	}
	Viewport *viewport = _viewport();
	float rate = FramePacing::refresh_rate(viewport);
	const bool stereo = viewport != nullptr && viewport->is_using_xr();
	if (!stereo) {
		DisplayServer *display = DisplayServer::get_singleton();
		if (display == nullptr || display->window_get_vsync_mode(DisplayServerEnums::MAIN_WINDOW_ID) != DisplayServerEnums::VSYNC_DISABLED) {
			rate = MIN(rate, DEFAULT_TARGET_FPS);
		}
	}
	const int own_cap = FramePacing::get_singleton() ? FramePacing::get_singleton()->get_own_cap() : 0;
	return ResolutionTiming::target(rate, Engine::get_singleton()->get_max_fps(), own_cap);
}

bool DynamicResolution::can_lower_resolution() const {
	return running && !paused && scale > _floor() + 0.001f;
}

// The lowest scale allowed: min_scale, or MetalFX's temporal upscaler's own limit if higher.
float DynamicResolution::_floor() const {
	float floor = min_scale;
	Viewport *viewport = _viewport();
	RenderingDevice *device = RenderingDevice::get_singleton();
	if (viewport != nullptr && device != nullptr && viewport->get_scaling_3d_mode() == Viewport::SCALING_3D_MODE_METALFX_TEMPORAL) {
		floor = MAX(floor, float(device->limit_get(RenderingDevice::LIMIT_METALFX_TEMPORAL_SCALER_MIN_SCALE)) / 1000000.0f);
	}
	return MIN(floor, max_scale);
}

void DynamicResolution::_start() {
	Viewport *viewport = _viewport();
	if (running || viewport == nullptr) {
		return;
	}
	running = true;
	original_mode = viewport->get_scaling_3d_mode();
	original_scale = viewport->get_scaling_3d_scale();
	_use_mode(viewport, original_mode);
	RenderingServer::get_singleton()->viewport_set_measure_render_time(viewport->get_viewport_rid(), true);
	headroom = HEADROOM;
	pressure = FramePressure();
	calm_seconds = 0.0;
	late_frames = 0;
	checks_with_room = 0;
	frames_since_check = 0;
	last_frame_usec = OS::get_singleton()->get_ticks_usec();
	budget_ms = 1000.0 / get_frame_rate_target();
	_set_scale(max_scale);
	SceneTree::get_singleton()->connect(SNAME("process_frame"), callable_mp(this, &DynamicResolution::_frame));
}

// Below full size it uses the platform's upscaler if the game hasn't chosen one, unless it asked for none.
void DynamicResolution::_use_mode(Viewport *p_viewport, Viewport::Scaling3DMode p_mode) {
	if (choose_upscaler && (p_mode == Viewport::SCALING_3D_MODE_BILINEAR || p_mode == Viewport::SCALING_3D_MODE_NEAREST)) {
		const bool taa = p_viewport->is_using_taa() && !p_viewport->is_using_xr() && RenderingDevice::get_singleton() != nullptr;
		p_viewport->set_scaling_3d_mode(RecommendedGraphics::upscaler_for(taa, min_scale));
	} else {
		p_viewport->set_scaling_3d_mode(p_mode);
	}
}

bool DynamicResolution::take_scaling(Viewport *p_viewport, const String &p_property, const Variant &p_value) {
	if (!running || p_viewport == nullptr || p_viewport != _viewport()) {
		return false;
	}
	if (p_property == "scaling_3d_mode") {
		original_mode = Viewport::Scaling3DMode(int(p_value));
		_use_mode(p_viewport, original_mode);
		return true;
	}
	if (p_property == "scaling_3d_scale") {
		original_scale = p_value;
		return true;
	}
	return false;
}

void DynamicResolution::_stop() {
	if (!running) {
		return;
	}
	running = false;
	SceneTree::get_singleton()->disconnect(SNAME("process_frame"), callable_mp(this, &DynamicResolution::_frame));
	Viewport *viewport = _viewport();
	if (viewport != nullptr) {
		RenderingServer::get_singleton()->viewport_set_measure_render_time(viewport->get_viewport_rid(), false);
		viewport->set_scaling_3d_mode(original_mode);
		viewport->set_scaling_3d_scale(original_scale);
	}
}

void DynamicResolution::_set_scale(float p_scale) {
	scale = CLAMP(p_scale, _floor(), max_scale);
	Viewport *viewport = _viewport();
	if (viewport != nullptr && viewport->get_scaling_3d_scale() != scale) {
		viewport->set_scaling_3d_scale(scale);
	}
	frames_since_change = 0;
	stereo_response = StereoScaleResponse();
	timing = ResolutionTiming(); // Measured again at the new scale.
}

void DynamicResolution::_frame() {
	uint64_t now = OS::get_singleton()->get_ticks_usec();
	double frame_ms = double(now - last_frame_usec) / 1000.0;
	last_frame_usec = now;
	Viewport *viewport = _viewport();
	if (viewport == nullptr) {
		_stop(); // Its viewport's gone.
		return;
	}
	if (paused) {
		return;
	}

	// Timestamps trail the viewport. Ignore buffer allocation and the old
	// scale's measurements together, including their effect on headroom.
	if (++frames_since_change <= 3) {
		return;
	}
	timing.sample(GpuTime::frame_ms(viewport));
	if (timing.late(frame_ms, budget_ms)) {
		late_frames++;
		calm_seconds = 0.0;
	} else if (frame_ms <= budget_ms * 1.5) {
		calm_seconds += frame_ms / 1000.0;
	}

	const bool stereo = viewport->is_using_xr();
	const bool hold = stereo && stereo_response.hold(frames_since_change, budget_ms, timing.gpu_ms);
	const bool urgent = stereo && !hold && timing.stereo_pressure(budget_ms) && can_lower_resolution();
	if (++frames_since_check < CHECK_FRAMES && !urgent) {
		return;
	}
	frames_since_check = 0;
	// (Asked for here, not every frame: the display's refresh rate is a system call.)
	budget_ms = 1000.0 / get_frame_rate_target();
	const int late = late_frames;
	late_frames = 0;
	// The moving average takes several refreshes to catch a new street.
	// Only accelerate reductions. Regain detail at the normal cadence.
	const double smoothed_gpu_ms = urgent ? MAX(timing.gpu_ms, timing.recent_floor) : timing.gpu_ms;
	if (smoothed_gpu_ms <= 0.0) {
		return;
	}

	// Late frames while the 3D view keeps within its share, with the GPU busy: other work on the
	// GPU (other views, effects) needs more room. Given back once frames are on time for a while.
	if (pressure.sustained(late, smoothed_gpu_ms / budget_ms, headroom)) {
		headroom = MAX(MIN_HEADROOM, headroom - HEADROOM_STEP);
	} else if (calm_seconds >= CALM_SECONDS && headroom < HEADROOM) {
		headroom = MIN(HEADROOM, headroom + HEADROOM_STEP);
		calm_seconds = 0.0;
	}

	// The GPU's work grows with the pixels drawn, the square of the scale.
	const float ideal = scale * Math::sqrt(budget_ms * headroom / smoothed_gpu_ms);
	if (ideal < scale - STEP * 0.5f && can_lower_resolution()) {
		checks_with_room = 0;
		if (hold) {
			return;
		}
		const float before = scale;
		_set_scale(Math::floor(ideal / STEP) * STEP);
		if (stereo) {
			stereo_response.reduced(smoothed_gpu_ms, scale / before);
		}
	} else if (ideal >= scale + STEP && scale < max_scale) {
		// Up slowly, a step at a time, so a moment's lull doesn't cost a stutter.
		if (++checks_with_room >= CHECKS_BEFORE_RISING) {
			_set_scale(scale + STEP);
			checks_with_room = 0;
		}
	} else {
		checks_with_room = 0;
	}
}

void DynamicResolution::set_enabled(bool p_enabled) {
	enabled = p_enabled;
	if (enabled && !paused) {
		_start();
	} else {
		_stop();
	}
}

bool DynamicResolution::is_enabled() const {
	return enabled;
}

void DynamicResolution::set_paused(bool p_paused) {
	paused = p_paused;
	if (paused) {
		_stop();
	} else if (enabled) {
		_start();
	}
}

void DynamicResolution::set_target_fps(float p_fps) {
	target_fps = MAX(p_fps, 0.0f);
}

float DynamicResolution::get_target_fps() const {
	return target_fps;
}

void DynamicResolution::set_min_scale(float p_scale) {
	min_scale = CLAMP(p_scale, 0.25f, 1.0f);
	max_scale = MAX(max_scale, min_scale);
	if (running) {
		_set_scale(scale);
	}
}

float DynamicResolution::get_min_scale() const {
	return min_scale;
}

void DynamicResolution::set_max_scale(float p_scale) {
	max_scale = CLAMP(p_scale, 0.25f, 2.0f);
	min_scale = MIN(min_scale, max_scale);
	if (running) {
		_set_scale(scale);
	}
}

float DynamicResolution::get_max_scale() const {
	return max_scale;
}

void DynamicResolution::set_choose_upscaler(bool p_choose) {
	choose_upscaler = p_choose;
	Viewport *viewport = _viewport();
	if (running && viewport != nullptr) {
		_use_mode(viewport, original_mode);
	}
}

bool DynamicResolution::is_choosing_upscaler() const {
	return choose_upscaler;
}

float DynamicResolution::get_scale() const {
	if (running) {
		return scale;
	}
	Viewport *viewport = _viewport();
	return viewport != nullptr ? viewport->get_scaling_3d_scale() : 1.0f;
}

void DynamicResolution::_bind_methods() {
	ClassDB::bind_method(D_METHOD("set_viewport", "viewport"), &DynamicResolution::set_viewport);
	ClassDB::bind_method(D_METHOD("get_viewport"), &DynamicResolution::get_viewport);
	ClassDB::bind_method(D_METHOD("set_enabled", "enabled"), &DynamicResolution::set_enabled);
	ClassDB::bind_method(D_METHOD("is_enabled"), &DynamicResolution::is_enabled);
	ClassDB::bind_method(D_METHOD("set_target_fps", "fps"), &DynamicResolution::set_target_fps);
	ClassDB::bind_method(D_METHOD("get_target_fps"), &DynamicResolution::get_target_fps);
	ClassDB::bind_method(D_METHOD("set_min_scale", "scale"), &DynamicResolution::set_min_scale);
	ClassDB::bind_method(D_METHOD("get_min_scale"), &DynamicResolution::get_min_scale);
	ClassDB::bind_method(D_METHOD("set_max_scale", "scale"), &DynamicResolution::set_max_scale);
	ClassDB::bind_method(D_METHOD("get_max_scale"), &DynamicResolution::get_max_scale);
	ClassDB::bind_method(D_METHOD("set_choose_upscaler", "choose"), &DynamicResolution::set_choose_upscaler);
	ClassDB::bind_method(D_METHOD("is_choosing_upscaler"), &DynamicResolution::is_choosing_upscaler);
	ClassDB::bind_method(D_METHOD("get_scale"), &DynamicResolution::get_scale);
	ClassDB::bind_method(D_METHOD("get_frame_rate_target"), &DynamicResolution::get_frame_rate_target);

	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "enabled"), "set_enabled", "is_enabled");
	ADD_PROPERTY(PropertyInfo(Variant::OBJECT, "viewport", PROPERTY_HINT_RESOURCE_TYPE, "Viewport", PROPERTY_USAGE_NONE), "set_viewport", "get_viewport");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "target_fps", PROPERTY_HINT_RANGE, "0,240,1,or_greater"), "set_target_fps", "get_target_fps");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "min_scale", PROPERTY_HINT_RANGE, "0.25,1,0.01"), "set_min_scale", "get_min_scale");
	ADD_PROPERTY(PropertyInfo(Variant::FLOAT, "max_scale", PROPERTY_HINT_RANGE, "0.25,2,0.01"), "set_max_scale", "get_max_scale");
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "choose_upscaler"), "set_choose_upscaler", "is_choosing_upscaler");
}

DynamicResolution::DynamicResolution() {
	singleton = this;
}

DynamicResolution::~DynamicResolution() {
	singleton = nullptr;
}
