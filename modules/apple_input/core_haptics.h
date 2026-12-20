#pragma once

#include "core/object/class_db.h"

class CoreHaptics : public Object {
	GDCLASS(CoreHaptics, Object);

protected:
	static void _bind_methods();

public:
	CoreHaptics();
	~CoreHaptics() override;
	bool is_available(int p_controller = -1) const;
	Signal play(float p_intensity, float p_sharpness = 0.5, double p_duration = 0.0, int p_controller = -1, const String &p_locality = String());
	Signal play_pattern(const Dictionary &p_pattern, int p_controller = -1, const String &p_locality = String());
	Signal play_ahap(const String &p_path, int p_controller = -1, const String &p_locality = String());
	Error set_parameters(float p_intensity, float p_sharpness, int p_controller = -1);
	Error set_paused(bool p_paused, int p_controller = -1);
	Error seek(double p_seconds, int p_controller = -1);
	Error stop(int p_controller = -1);
};
