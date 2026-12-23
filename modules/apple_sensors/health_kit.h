#pragma once

#include "core/object/class_db.h"

class HealthKit : public Object {
	GDCLASS(HealthKit, Object);

	static Signal unavailable();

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
	static inline HealthKit *(*create_native)() = nullptr;
	virtual bool is_supported() const { return false; }
	virtual bool is_available() const { return false; }
	virtual Signal request_authorization(int p_read, int p_write = 0) { return unavailable(); }
	virtual WriteStatus get_write_status(Metric p_metric) const { return WRITE_UNAVAILABLE; }
	virtual Signal get_samples(Metric p_metric, double p_start, double p_end, int p_limit = 100) { return unavailable(); }
	virtual Signal get_total(Metric p_metric, double p_start, double p_end) { return unavailable(); }
	virtual Signal save_quantity(Metric p_metric, double p_value, double p_start, double p_end) { return unavailable(); }
	virtual Signal save_workout(Activity p_activity, double p_start, double p_end) { return unavailable(); }
	virtual Error start_observing(Metric p_metric) { return ERR_UNCONFIGURED; }
	virtual void stop_observing(Metric p_metric) {}
};

VARIANT_ENUM_CAST(HealthKit::Metric);
VARIANT_ENUM_CAST(HealthKit::Activity);
VARIANT_ENUM_CAST(HealthKit::WriteStatus);
