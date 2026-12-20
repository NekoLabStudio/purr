#pragma once

#include "core/io/image.h"
#include "core/object/class_db.h"

class GameController : public Object {
	GDCLASS(GameController, Object);

protected:
	static void _bind_methods();

public:
	enum TriggerMode {
		TRIGGER_OFF,
		TRIGGER_FEEDBACK,
		TRIGGER_WEAPON,
		TRIGGER_VIBRATION,
		TRIGGER_SLOPE,
	};
	GameController();
	~GameController() override;
	PackedInt32Array get_controllers() const;
	Dictionary get_info(int p_id) const;
	Dictionary get_inputs(int p_id) const;
	Dictionary get_elements(int p_id) const;
	Ref<Image> get_glyph(int p_id, const String &p_element, int p_size = 32) const;
	Dictionary get_motion(int p_id) const;
	Error set_motion_enabled(int p_id, bool p_enabled);
	Error set_player_index(int p_id, int p_index);
	Error set_light(int p_id, const Color &p_colour);
	Error set_trigger(int p_id, bool p_right, TriggerMode p_mode, float p_start = 0, float p_strength = 1, float p_end = 1, float p_frequency = 0.5f, float p_end_strength = 1);
	Error start_discovery();
	void stop_discovery();
	bool has_keyboard() const;
	bool has_mouse() const;
	bool supports_virtual_controller() const;
	Signal connect_virtual_controller();
	void disconnect_virtual_controller();
	Error open_home_button_settings();
};

VARIANT_ENUM_CAST(GameController::TriggerMode);
