#import <CoreHaptics/CoreHaptics.h>
#import <GameController/GameController.h>

#include "core_haptics.h"
#include "input_call.h"
#include "core/io/file_access.h"
#include "core/io/json.h"
#include "modules/purr/apple_bridge.h"

GCController *apple_input_controller(int p_id);

// Retain one engine per output. After interruption or reset, discard the stale
// player and build a fresh engine on the next request.
@interface PurrHapticOutput : NSObject {
@public
	Ref<AppleInputCall> pending;
	Callable notify;
}
@property(nonatomic, strong) CHHapticEngine *engine;
@property(nonatomic, strong) id<CHHapticAdvancedPatternPlayer> player;
@property(nonatomic, copy) NSString *locality;
@property(nonatomic) int device;
@property(nonatomic) uint64_t generation;
@end

@implementation PurrHapticOutput
@end

namespace {

NSMutableDictionary<NSNumber *, PurrHapticOutput *> *outputs;

Dictionary failed(NSError *p_error) {
	return p_error ? AppleBridge::result(p_error, "failed") : input_failure("failed", "Core Haptics could not play the pattern.");
}

void discard(PurrHapticOutput *p_output, const Dictionary &p_result) {
	if (!p_output || outputs[@(p_output.device)] != p_output) {
		return;
	}
	[outputs removeObjectForKey:@(p_output.device)];
	p_output.generation++;
	if (p_output->pending.is_valid()) {
		p_output->pending->finish(p_result);
		p_output->pending.unref();
	}
	if (p_output.player) {
		[p_output.player stopAtTime:CHHapticTimeImmediate error:nil];
		p_output->notify.call_deferred("finished", p_output.device, p_result);
		p_output.player = nil;
	}
	[p_output.engine stopWithCompletionHandler:nil];
}

void interrupted(PurrHapticOutput *p_output, int p_reason) {
	if (!p_output) {
		return;
	}
	Dictionary result = input_failure("interrupted", "The haptic engine stopped or reset.");
	result["native_code"] = p_reason;
	discard(p_output, result);
}

void start_player(PurrHapticOutput *p_output, CHHapticPattern *p_pattern, NSError *p_error) {
	if (!p_output || !p_output->pending.is_valid()) {
		return;
	}
	const Ref<AppleInputCall> call = p_output->pending;
	p_output->pending.unref();
	NSError *error = p_error;
	id<CHHapticAdvancedPatternPlayer> player = error ? nil : [p_output.engine createAdvancedPlayerWithPattern:p_pattern error:&error];
	if (!player) {
		call->finish(failed(error));
		discard(p_output, failed(error));
		return;
	}
	const uint64_t ticket = p_output.generation;
	__weak PurrHapticOutput *weak_output = p_output;
	player.completionHandler = ^(NSError *playback_error) {
		dispatch_async(dispatch_get_main_queue(), ^{
			PurrHapticOutput *current = weak_output;
			if (current && current.generation == ticket && current.player) {
				current.player = nil;
				current->notify.call_deferred("finished", current.device, AppleBridge::result(playback_error, "failed"));
			}
		});
	};
	if (![player startAtTime:CHHapticTimeImmediate error:&error]) {
		call->finish(failed(error));
		discard(p_output, failed(error));
		return;
	}
	p_output.player = player;
	call->finish(AppleBridge::result(nil, ""));
}

void start(CoreHaptics *p_owner, const Ref<AppleInputCall> &p_call, CHHapticPattern *p_pattern, int p_controller, const String &p_locality) {
	if (!p_owner->is_available(p_controller)) {
		p_call->finish(input_failure("unavailable", "No haptic hardware is available for this output."));
		return;
	}
	GCDeviceHaptics *hardware = apple_input_controller(p_controller).haptics;
	NSString *locality = p_locality.is_empty() ? GCHapticsLocalityDefault : [NSString stringWithUTF8String:p_locality.utf8().get_data()];
	if (!p_locality.is_empty() && ![hardware.supportedLocalities containsObject:locality]) {
		p_call->finish(input_failure("unsupported", "This output does not support the requested haptic locality."));
		return;
	}
	PurrHapticOutput *output = outputs[@(p_controller)];
	if (output && (output->pending.is_valid() || output.player)) {
		p_call->finish(input_failure("busy", "Stop the current effect before starting another on this output."));
		return;
	}
	if (output && ![output.locality isEqualToString:locality]) {
		discard(output, input_failure("cancelled", "Haptic locality changed."));
		output = nil;
	}
	if (!output) {
		NSError *error = nil;
		CHHapticEngine *engine = hardware ? [hardware createEngineWithLocality:locality] : [[CHHapticEngine alloc] initAndReturnError:&error];
		if (!engine) {
			p_call->finish(failed(error));
			return;
		}
		output = [PurrHapticOutput new];
		output.engine = engine;
		output.locality = locality;
		output.device = p_controller;
		output->notify = Callable(p_owner, SNAME("emit_signal"));
		outputs[@(p_controller)] = output;
		engine.playsHapticsOnly = YES;
		engine.autoShutdownEnabled = YES;
		__weak PurrHapticOutput *weak_output = output;
		engine.resetHandler = ^{
			dispatch_async(dispatch_get_main_queue(), ^{
				interrupted(weak_output, 0);
			});
		};
		engine.stoppedHandler = ^(CHHapticEngineStoppedReason reason) {
			dispatch_async(dispatch_get_main_queue(), ^{
				interrupted(weak_output, (int)reason);
			});
		};
	}
	output->pending = p_call;
	const uint64_t ticket = ++output.generation;
	__weak PurrHapticOutput *weak_output = output;
	[output.engine startWithCompletionHandler:^(NSError *error) {
		dispatch_async(dispatch_get_main_queue(), ^{
			PurrHapticOutput *current = weak_output;
			if (current && current.generation == ticket) {
				start_player(current, p_pattern, error);
			}
		});
	}];
	dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 10 * NSEC_PER_SEC), dispatch_get_main_queue(), ^{
		PurrHapticOutput *current = weak_output;
		if (current && current.generation == ticket && current->pending.is_valid()) {
			discard(current, input_failure("timeout", "The haptic engine did not start in time."));
		}
	});
}

Signal play_data(CoreHaptics *p_owner, NSData *p_data, int p_controller, const String &p_locality) {
	Ref<AppleInputCall> call;
	call.instantiate();
	if (!p_data.length || p_data.length > 1024 * 1024) {
		call->finish(input_failure("invalid_pattern", "Supply a non-empty AHAP file up to 1 MiB."));
		return call->signal();
	}
	NSError *error = nil;
	NSDictionary *data = [NSJSONSerialization JSONObjectWithData:p_data options:0 error:&error];
	if (![data isKindOfClass:NSDictionary.class] || ![data[@"Pattern"] isKindOfClass:NSArray.class] || ![data[@"Pattern"] count]) {
		call->finish(input_failure("invalid_pattern", "Expected an AHAP object with a non-empty Pattern array."));
		return call->signal();
	}
	bool haptic = false;
	for (NSDictionary *item in data[@"Pattern"]) {
		if (![item isKindOfClass:NSDictionary.class]) {
			call->finish(input_failure("invalid_pattern", "Each AHAP pattern item must be a dictionary."));
			return call->signal();
		}
		NSDictionary *event = item[@"Event"];
		if (event) {
			if (![event isKindOfClass:NSDictionary.class] || (![@"HapticTransient" isEqual:event[@"EventType"]] && ![@"HapticContinuous" isEqual:event[@"EventType"]])) {
				call->finish(input_failure("invalid_pattern", "Only haptic events are supported."));
				return call->signal();
			}
			haptic = true;
		}
	}
	CHHapticPattern *pattern = haptic ? [[CHHapticPattern alloc] initWithDictionary:data error:&error] : nil;
	if (pattern) {
		start(p_owner, call, pattern, p_controller, p_locality);
	} else {
		call->finish(error ? AppleBridge::result(error, "invalid_pattern") : input_failure("invalid_pattern", "Missing haptic events."));
	}
	return call->signal();
}

} // namespace

CoreHaptics::CoreHaptics() {
	outputs = [NSMutableDictionary dictionary];
}

CoreHaptics::~CoreHaptics() {
	for (PurrHapticOutput *output in outputs.allValues) {
		discard(output, input_failure("cancelled", "Core Haptics is shutting down."));
	}
	outputs = nil;
}

bool CoreHaptics::is_available(int p_controller) const {
	if (!NSThread.isMainThread) {
		return false;
	}
	return p_controller == -1 ? CHHapticEngine.capabilitiesForHardware.supportsHaptics : apple_input_controller(p_controller).haptics != nil;
}

Signal CoreHaptics::play(float p_intensity, float p_sharpness, double p_duration, int p_controller, const String &p_locality) {
	Ref<AppleInputCall> call;
	call.instantiate();
	if (!(p_intensity >= 0 && p_intensity <= 1 && p_sharpness >= 0 && p_sharpness <= 1 && p_duration >= 0 && p_duration <= 30)) {
		call->finish(input_failure("invalid_parameter", "Intensity and sharpness must be between 0 and 1 and duration between 0 and 30 seconds."));
		return call->signal();
	}
	NSArray *parameters = @[
		[[CHHapticEventParameter alloc] initWithParameterID:CHHapticEventParameterIDHapticIntensity value:p_intensity],
		[[CHHapticEventParameter alloc] initWithParameterID:CHHapticEventParameterIDHapticSharpness value:p_sharpness]
	];
	CHHapticEvent *event = p_duration > 0 ? [[CHHapticEvent alloc] initWithEventType:CHHapticEventTypeHapticContinuous parameters:parameters relativeTime:0 duration:p_duration] : [[CHHapticEvent alloc] initWithEventType:CHHapticEventTypeHapticTransient parameters:parameters relativeTime:0];
	NSError *error = nil;
	CHHapticPattern *pattern = [[CHHapticPattern alloc] initWithEvents:@[ event ] parameters:@[] error:&error];
	if (pattern) {
		start(this, call, pattern, p_controller, p_locality);
	} else {
		call->finish(failed(error));
	}
	return call->signal();
}

Signal CoreHaptics::play_pattern(const Dictionary &p_pattern, int p_controller, const String &p_locality) {
	const CharString json = JSON::stringify(p_pattern).utf8();
	return play_data(this, [NSData dataWithBytes:json.get_data() length:json.length()], p_controller, p_locality);
}

Signal CoreHaptics::play_ahap(const String &p_path, int p_controller, const String &p_locality) {
	const Ref<FileAccess> file = FileAccess::open(p_path, FileAccess::READ);
	if (file.is_null()) {
		Ref<AppleInputCall> call;
		call.instantiate();
		call->finish(input_failure("not_found", "Could not open the AHAP file."));
		return call->signal();
	}
	const uint64_t size = file->get_length();
	return play_data(this, size <= 1024 * 1024 ? AppleBridge::data(file->get_buffer(size)) : nil, p_controller, p_locality);
}

Error CoreHaptics::set_parameters(float p_intensity, float p_sharpness, int p_controller) {
	if (!(p_intensity >= 0 && p_intensity <= 1 && p_sharpness >= -1 && p_sharpness <= 1)) {
		return ERR_INVALID_PARAMETER;
	}
	id<CHHapticAdvancedPatternPlayer> player = NSThread.isMainThread ? outputs[@(p_controller)].player : nil;
	if (!player) {
		return ERR_UNAVAILABLE;
	}
	NSArray *parameters = @[
		[[CHHapticDynamicParameter alloc] initWithParameterID:CHHapticDynamicParameterIDHapticIntensityControl value:p_intensity relativeTime:0],
		[[CHHapticDynamicParameter alloc] initWithParameterID:CHHapticDynamicParameterIDHapticSharpnessControl value:p_sharpness relativeTime:0]
	];
	return [player sendParameters:parameters atTime:CHHapticTimeImmediate error:nil] ? OK : FAILED;
}

Error CoreHaptics::set_paused(bool p_paused, int p_controller) {
	id<CHHapticAdvancedPatternPlayer> player = NSThread.isMainThread ? outputs[@(p_controller)].player : nil;
	if (!player) {
		return ERR_UNAVAILABLE;
	}
	return (p_paused ? [player pauseAtTime:CHHapticTimeImmediate error:nil] : [player resumeAtTime:CHHapticTimeImmediate error:nil]) ? OK : FAILED;
}

Error CoreHaptics::seek(double p_seconds, int p_controller) {
	if (!Math::is_finite(p_seconds) || p_seconds < 0) {
		return ERR_INVALID_PARAMETER;
	}
	id<CHHapticAdvancedPatternPlayer> player = NSThread.isMainThread ? outputs[@(p_controller)].player : nil;
	if (!player) {
		return ERR_UNAVAILABLE;
	}
	return [player seekToOffset:p_seconds error:nil] ? OK : FAILED;
}

Error CoreHaptics::stop(int p_controller) {
	PurrHapticOutput *output = NSThread.isMainThread ? outputs[@(p_controller)] : nil;
	if (!output || (!output.player && output->pending.is_null())) {
		return ERR_UNAVAILABLE;
	}
	discard(output, input_failure("cancelled", "Haptic playback stopped."));
	return OK;
}

void CoreHaptics::_bind_methods() {
	ClassDB::bind_method(D_METHOD("is_available", "controller"), &CoreHaptics::is_available, DEFVAL(-1));
	ClassDB::bind_method(D_METHOD("play", "intensity", "sharpness", "duration", "controller", "locality"), &CoreHaptics::play, DEFVAL(0.5), DEFVAL(0.0), DEFVAL(-1), DEFVAL(String()));
	ClassDB::bind_method(D_METHOD("play_pattern", "pattern", "controller", "locality"), &CoreHaptics::play_pattern, DEFVAL(-1), DEFVAL(String()));
	ClassDB::bind_method(D_METHOD("play_ahap", "path", "controller", "locality"), &CoreHaptics::play_ahap, DEFVAL(-1), DEFVAL(String()));
	ClassDB::bind_method(D_METHOD("set_parameters", "intensity", "sharpness", "controller"), &CoreHaptics::set_parameters, DEFVAL(-1));
	ClassDB::bind_method(D_METHOD("set_paused", "paused", "controller"), &CoreHaptics::set_paused, DEFVAL(-1));
	ClassDB::bind_method(D_METHOD("seek", "seconds", "controller"), &CoreHaptics::seek, DEFVAL(-1));
	ClassDB::bind_method(D_METHOD("stop", "controller"), &CoreHaptics::stop, DEFVAL(-1));
	ADD_SIGNAL(MethodInfo("finished", PropertyInfo(Variant::INT, "controller"), PropertyInfo(Variant::DICTIONARY, "result")));
}
