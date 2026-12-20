#pragma once

#include "core/object/class_db.h"

class HealthKit : public Object {
	GDCLASS(HealthKit, Object);

protected:
	static void _bind_methods();

public:
	enum Metric {
		STEPS = 1,
		WALKING_RUNNING_DISTANCE = 2,
		ACTIVE_ENERGY = 4,
		WORKOUTS = 8,
	};
	enum Activity {
		CYCLING = 13,
		RUNNING = 37,
		WALKING = 52,
	};
	enum WriteStatus {
		WRITE_UNAVAILABLE,
		WRITE_UNDETERMINED,
		WRITE_DENIED,
		WRITE_AUTHORIZED,
	};
	HealthKit();
	~HealthKit() override;
	bool is_supported() const;
	bool is_available() const;
	Signal request_authorization(int p_read, int p_write = 0);
	WriteStatus get_write_status(Metric p_metric) const;
	Signal get_samples(Metric p_metric, double p_start, double p_end, int p_limit = 100);
	Signal get_total(Metric p_metric, double p_start, double p_end);
	Signal save_quantity(Metric p_metric, double p_value, double p_start, double p_end);
	Signal save_workout(Activity p_activity, double p_start, double p_end);
	Error start_observing(Metric p_metric);
	void stop_observing(Metric p_metric);
};

VARIANT_ENUM_CAST(HealthKit::Metric);
VARIANT_ENUM_CAST(HealthKit::Activity);
VARIANT_ENUM_CAST(HealthKit::WriteStatus);
