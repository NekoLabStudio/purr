#import <TargetConditionals.h>
#if TARGET_OS_IOS
#import <HealthKit/HealthKit.h>
#endif

#include "health_kit.h"
#include "sensor_call.h"

#include "core/config/project_settings.h"
#include "modules/purr/apple_bridge.h"

namespace {

#if TARGET_OS_IOS
HKHealthStore *store;
NSMutableDictionary<NSNumber *, HKObserverQuery *> *observers;

HKSampleType *sample_type(HealthKit::Metric p_metric) {
	switch (p_metric) {
		case HealthKit::STEPS: return [HKQuantityType quantityTypeForIdentifier:HKQuantityTypeIdentifierStepCount];
		case HealthKit::WALKING_RUNNING_DISTANCE: return [HKQuantityType quantityTypeForIdentifier:HKQuantityTypeIdentifierDistanceWalkingRunning];
		case HealthKit::ACTIVE_ENERGY: return [HKQuantityType quantityTypeForIdentifier:HKQuantityTypeIdentifierActiveEnergyBurned];
		case HealthKit::WORKOUTS: return HKObjectType.workoutType;
	}
	return nil;
}

HKUnit *unit(HealthKit::Metric p_metric) {
	switch (p_metric) {
		case HealthKit::STEPS: return HKUnit.countUnit;
		case HealthKit::WALKING_RUNNING_DISTANCE: return HKUnit.meterUnit;
		case HealthKit::ACTIVE_ENERGY: return HKUnit.kilocalorieUnit;
		default: return nil;
	}
}

bool description_set(NSString *p_key) {
	id value = [NSBundle.mainBundle objectForInfoDictionaryKey:p_key];
	return [value isKindOfClass:NSString.class] && [value length] > 0;
}

bool writes_enabled() {
	return bool(GLOBAL_GET("health/write_enabled")) && description_set(@"NSHealthUpdateUsageDescription");
}

Dictionary response(NSError *p_error) {
	String code = "failed";
	if ([p_error.domain isEqualToString:HKErrorDomain]) {
		switch (p_error.code) {
			case HKErrorAuthorizationDenied: code = "denied"; break;
			case HKErrorAuthorizationNotDetermined: code = "unauthorized"; break;
			case HKErrorHealthDataRestricted: code = "restricted"; break;
			case HKErrorHealthDataUnavailable: code = "unavailable"; break;
			case HKErrorUserCanceled: code = "cancelled"; break;
			case HKErrorNoData: code = "no_data"; break;
		}
	}
	return AppleBridge::result(p_error, code);
}

Dictionary outcome(BOOL p_success, NSError *p_error) {
	return !p_success && !p_error ? sensor_failure("failed", "HealthKit did not complete the request.") : response(p_error);
}

bool interval(double p_start, double p_end) {
	return Math::is_finite(p_start) && Math::is_finite(p_end) && p_start >= 0 && p_end > p_start && p_end < 253402300800.0;
}

NSPredicate *date_filter(double p_start, double p_end) {
	return [HKQuery predicateForSamplesWithStartDate:[NSDate dateWithTimeIntervalSince1970:p_start]
			endDate:[NSDate dateWithTimeIntervalSince1970:p_end] options:HKQueryOptionStrictStartDate];
}
#endif

Signal unavailable(const Ref<AppleSensorCall> &p_call) {
#if TARGET_OS_IOS
	if (!bool(GLOBAL_GET("health/enabled")) || !description_set(@"NSHealthShareUsageDescription")) {
		p_call->finish(sensor_failure("unconfigured", "Enable HealthKit and supply the read usage description."));
	} else {
		p_call->finish(sensor_failure("unavailable", "Health data is unavailable on this device."));
	}
#else
	p_call->finish(sensor_failure("unsupported", "HealthKit access requires iOS or iPadOS."));
#endif
	return p_call->signal();
}

} // namespace

HealthKit::HealthKit() {
	GLOBAL_DEF_BASIC(PropertyInfo(Variant::BOOL, "health/enabled"), false);
	GLOBAL_DEF(PropertyInfo(Variant::BOOL, "health/write_enabled"), false);
	GLOBAL_DEF(PropertyInfo(Variant::STRING, "health/read_description"), "");
	GLOBAL_DEF(PropertyInfo(Variant::STRING, "health/write_description"), "");
}

HealthKit::~HealthKit() {
#if TARGET_OS_IOS
	for (HKObserverQuery *query in observers.allValues) {
		[store stopQuery:query];
	}
	observers = nil;
	store = nil;
#endif
}

bool HealthKit::is_supported() const {
#if TARGET_OS_IOS
	return HKHealthStore.isHealthDataAvailable;
#else
	return false;
#endif
}

bool HealthKit::is_available() const {
#if TARGET_OS_IOS
	if (NSThread.isMainThread && bool(GLOBAL_GET("health/enabled")) && description_set(@"NSHealthShareUsageDescription") && is_supported()) {
		if (!store) {
			store = [HKHealthStore new];
			observers = [NSMutableDictionary dictionary];
		}
		return store != nil;
	}
#endif
	return false;
}

Signal HealthKit::request_authorization(int p_read, int p_write) {
	Ref<AppleSensorCall> call;
	call.instantiate();
#if TARGET_OS_IOS
	if (!is_available()) {
		return unavailable(call);
	}
	const int requested = p_read | p_write;
	if (!requested || (requested & ~(STEPS | WALKING_RUNNING_DISTANCE | ACTIVE_ENERGY | WORKOUTS))) {
		call->finish(sensor_failure("invalid_metric", "Choose one or more supported health metrics."));
	} else if (p_write && !writes_enabled()) {
		call->finish(sensor_failure("unconfigured", "Enable HealthKit writes and supply the write usage description."));
	} else {
		NSMutableSet *read = [NSMutableSet set];
		NSMutableSet *write = [NSMutableSet set];
		for (Metric metric : { STEPS, WALKING_RUNNING_DISTANCE, ACTIVE_ENERGY, WORKOUTS }) {
			if (p_read & metric) {
				[read addObject:sample_type(metric)];
			}
			if (p_write & metric) {
				[write addObject:sample_type(metric)];
			}
		}
		[store requestAuthorizationToShareTypes:write readTypes:read completion:^(BOOL success, NSError *error) {
			call->finish(outcome(success, error));
		}];
	}
	return call->signal();
#else
	return unavailable(call);
#endif
}

HealthKit::WriteStatus HealthKit::get_write_status(Metric p_metric) const {
#if TARGET_OS_IOS
	if (is_available() && writes_enabled() && sample_type(p_metric)) {
		switch ([store authorizationStatusForType:sample_type(p_metric)]) {
			case HKAuthorizationStatusSharingAuthorized: return WRITE_AUTHORIZED;
			case HKAuthorizationStatusSharingDenied: return WRITE_DENIED;
			case HKAuthorizationStatusNotDetermined: return WRITE_UNDETERMINED;
		}
	}
#endif
	return WRITE_UNAVAILABLE;
}

Signal HealthKit::get_samples(Metric p_metric, double p_start, double p_end, int p_limit) {
	Ref<AppleSensorCall> call;
	call.instantiate();
#if TARGET_OS_IOS
	if (!is_available()) {
		return unavailable(call);
	}
	if (!sample_type(p_metric) || !interval(p_start, p_end) || p_limit < 1 || p_limit > 1000) {
		call->finish(sensor_failure("invalid_query", "Supply one metric, a valid time interval and a limit from 1 to 1000."));
		return call->signal();
	}
	NSSortDescriptor *order = [NSSortDescriptor sortDescriptorWithKey:HKSampleSortIdentifierStartDate ascending:NO];
	HKSampleQuery *query = [[HKSampleQuery alloc] initWithSampleType:sample_type(p_metric) predicate:date_filter(p_start, p_end)
			limit:p_limit sortDescriptors:@[ order ] resultsHandler:^(HKSampleQuery *, NSArray<HKSample *> *samples, NSError *error) {
				Dictionary result = response(error);
				Array values;
				for (HKSample *sample in samples) {
					Dictionary row;
					row["start"] = sample.startDate.timeIntervalSince1970;
					row["end"] = sample.endDate.timeIntervalSince1970;
					if (p_metric == WORKOUTS) {
						HKWorkout *workout = (HKWorkout *)sample;
						row["activity"] = (int64_t)workout.workoutActivityType;
						row["duration"] = workout.duration;
					} else {
						row["value"] = [((HKQuantitySample *)sample).quantity doubleValueForUnit:unit(p_metric)];
					}
					values.push_back(row);
				}
				result["samples"] = values;
				call->finish(result);
			}];
	[store executeQuery:query];
	return call->signal();
#else
	return unavailable(call);
#endif
}

Signal HealthKit::get_total(Metric p_metric, double p_start, double p_end) {
	Ref<AppleSensorCall> call;
	call.instantiate();
#if TARGET_OS_IOS
	if (!is_available()) {
		return unavailable(call);
	}
	if (!unit(p_metric) || !interval(p_start, p_end)) {
		call->finish(sensor_failure("invalid_query", "Supply one quantity metric and a valid time interval."));
		return call->signal();
	}
	HKStatisticsQuery *query = [[HKStatisticsQuery alloc] initWithQuantityType:(HKQuantityType *)sample_type(p_metric) quantitySamplePredicate:date_filter(p_start, p_end)
			options:HKStatisticsOptionCumulativeSum completionHandler:^(HKStatisticsQuery *, HKStatistics *statistics, NSError *error) {
				Dictionary result = response(error);
				if (!error && statistics.sumQuantity) {
					result["value"] = [statistics.sumQuantity doubleValueForUnit:unit(p_metric)];
				} else if (!error) {
					result = sensor_failure("no_data", "No readable samples in this interval.");
				}
				call->finish(result);
			}];
	[store executeQuery:query];
	return call->signal();
#else
	return unavailable(call);
#endif
}

Signal HealthKit::save_quantity(Metric p_metric, double p_value, double p_start, double p_end) {
	Ref<AppleSensorCall> call;
	call.instantiate();
#if TARGET_OS_IOS
	if (!is_available()) {
		return unavailable(call);
	}
	if (!unit(p_metric) || !interval(p_start, p_end) || !Math::is_finite(p_value) || p_value < 0 || (p_metric == STEPS && Math::floor(p_value) != p_value)) {
		call->finish(sensor_failure("invalid_sample", "Supply a valid interval and a non-negative quantity. Steps must be whole."));
	} else if (get_write_status(p_metric) != WRITE_AUTHORIZED) {
		call->finish(sensor_failure("denied", "Writing this quantity requires explicit permission."));
	} else {
		HKQuantity *value = [HKQuantity quantityWithUnit:unit(p_metric) doubleValue:p_value];
		HKQuantitySample *sample = [HKQuantitySample quantitySampleWithType:(HKQuantityType *)sample_type(p_metric) quantity:value
				startDate:[NSDate dateWithTimeIntervalSince1970:p_start] endDate:[NSDate dateWithTimeIntervalSince1970:p_end]];
		[store saveObject:sample withCompletion:^(BOOL success, NSError *error) {
			call->finish(outcome(success, error));
		}];
	}
	return call->signal();
#else
	return unavailable(call);
#endif
}

Signal HealthKit::save_workout(Activity p_activity, double p_start, double p_end) {
	Ref<AppleSensorCall> call;
	call.instantiate();
#if TARGET_OS_IOS
	if (!is_available()) {
		return unavailable(call);
	}
	if (!interval(p_start, p_end) || (p_activity != RUNNING && p_activity != WALKING && p_activity != CYCLING)) {
		call->finish(sensor_failure("invalid_sample", "Choose a running, walking or cycling workout and a valid interval."));
	} else if (get_write_status(WORKOUTS) != WRITE_AUTHORIZED) {
		call->finish(sensor_failure("denied", "Writing workouts requires explicit permission."));
	} else {
		HKWorkoutConfiguration *configuration = [HKWorkoutConfiguration new];
		configuration.activityType = (HKWorkoutActivityType)p_activity;
		HKWorkoutBuilder *builder = [[HKWorkoutBuilder alloc] initWithHealthStore:store configuration:configuration device:nil];
		[builder beginCollectionWithStartDate:[NSDate dateWithTimeIntervalSince1970:p_start] completion:^(BOOL started, NSError *error) {
			if (!started || error) {
				call->finish(outcome(started, error));
				return;
			}
			[builder endCollectionWithEndDate:[NSDate dateWithTimeIntervalSince1970:p_end] completion:^(BOOL ended, NSError *end_error) {
				if (!ended || end_error) {
					[builder discardWorkout];
					call->finish(outcome(ended, end_error));
					return;
				}
				[builder finishWorkoutWithCompletion:^(HKWorkout *workout, NSError *finish_error) {
					call->finish(outcome(workout != nil, finish_error));
				}];
			}];
		}];
	}
	return call->signal();
#else
	return unavailable(call);
#endif
}

Error HealthKit::start_observing(Metric p_metric) {
#if TARGET_OS_IOS
	if (!is_available() || !sample_type(p_metric)) {
		return ERR_UNAVAILABLE;
	}
	if (observers[@((int)p_metric)]) {
		return ERR_ALREADY_IN_USE;
	}
	const Callable notify = Callable(this, SNAME("emit_signal"));
	HKObserverQuery *query = [[HKObserverQuery alloc] initWithSampleType:sample_type(p_metric) predicate:nil
			updateHandler:^(HKObserverQuery *, HKObserverQueryCompletionHandler completion, NSError *error) {
				notify.call_deferred("samples_changed", (int)p_metric, response(error));
				if (completion) {
					completion();
				}
			}];
	observers[@((int)p_metric)] = query;
	[store executeQuery:query];
	return OK;
#else
	return ERR_UNAVAILABLE;
#endif
}

void HealthKit::stop_observing(Metric p_metric) {
#if TARGET_OS_IOS
	HKObserverQuery *query = observers[@((int)p_metric)];
	if (query) {
		[store stopQuery:query];
		[observers removeObjectForKey:@((int)p_metric)];
	}
#endif
}

void HealthKit::_bind_methods() {
	ClassDB::bind_method(D_METHOD("is_supported"), &HealthKit::is_supported);
	ClassDB::bind_method(D_METHOD("is_available"), &HealthKit::is_available);
	ClassDB::bind_method(D_METHOD("request_authorization", "read_metrics", "write_metrics"), &HealthKit::request_authorization, DEFVAL(0));
	ClassDB::bind_method(D_METHOD("get_write_status", "metric"), &HealthKit::get_write_status);
	ClassDB::bind_method(D_METHOD("get_samples", "metric", "start", "end", "limit"), &HealthKit::get_samples, DEFVAL(100));
	ClassDB::bind_method(D_METHOD("get_total", "metric", "start", "end"), &HealthKit::get_total);
	ClassDB::bind_method(D_METHOD("save_quantity", "metric", "value", "start", "end"), &HealthKit::save_quantity);
	ClassDB::bind_method(D_METHOD("save_workout", "activity", "start", "end"), &HealthKit::save_workout);
	ClassDB::bind_method(D_METHOD("start_observing", "metric"), &HealthKit::start_observing);
	ClassDB::bind_method(D_METHOD("stop_observing", "metric"), &HealthKit::stop_observing);
	ADD_SIGNAL(MethodInfo("samples_changed", PropertyInfo(Variant::INT, "metric"), PropertyInfo(Variant::DICTIONARY, "result")));
	BIND_ENUM_CONSTANT(CYCLING);
	BIND_ENUM_CONSTANT(RUNNING);
	BIND_ENUM_CONSTANT(WALKING);
	BIND_ENUM_CONSTANT(STEPS);
	BIND_ENUM_CONSTANT(WALKING_RUNNING_DISTANCE);
	BIND_ENUM_CONSTANT(ACTIVE_ENERGY);
	BIND_ENUM_CONSTANT(WORKOUTS);
	BIND_ENUM_CONSTANT(WRITE_UNAVAILABLE);
	BIND_ENUM_CONSTANT(WRITE_UNDETERMINED);
	BIND_ENUM_CONSTANT(WRITE_DENIED);
	BIND_ENUM_CONSTANT(WRITE_AUTHORIZED);
}
