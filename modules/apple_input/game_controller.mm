#import <GameController/GameController.h>
#if TARGET_OS_OSX
#import <AppKit/AppKit.h>
#else
#import <UIKit/UIKit.h>
#endif
#if !TARGET_OS_TV && __has_include(<GameController/GCControllerHomeButtonSettingsManager.h>)
#import <GameController/GCControllerHomeButtonSettingsManager.h>
#define PURR_CONTROLLER_SETTINGS
#endif

#include "game_controller.h"
#include "input_call.h"
#include "modules/purr/apple_bridge.h"

namespace {

NSMutableDictionary<NSNumber *, GCController *> *controllers;
NSMutableArray *observers;
NSMutableSet<NSNumber *> *motion_enabled;
NSMutableSet<NSNumber *> *triggers;
int next_id = 1;
bool discovering = false;
#if TARGET_OS_IOS
GCVirtualController *virtual_controller;
Ref<AppleInputCall> connecting;
#endif

String text_of(NSString *p_string) {
	return p_string ? String::utf8(p_string.UTF8String) : String();
}

NSNumber *controller_number(GCController *p_device) {
	return [controllers allKeysForObject:p_device].firstObject;
}

void reset_effects(NSNumber *p_id) {
	GCController *device = controllers[p_id];
	if ([motion_enabled containsObject:p_id]) {
		device.motion.sensorsActive = NO;
		[motion_enabled removeObject:p_id];
	}
	if (@available(macOS 11.3, iOS 14.5, tvOS 14.5, *)) {
		if ([triggers containsObject:p_id]) {
			GCDualSenseGamepad *pad = (GCDualSenseGamepad *)device.extendedGamepad;
			[pad.leftTrigger setModeOff];
			[pad.rightTrigger setModeOff];
			[triggers removeObject:p_id];
		}
	}
}

Vector2 axes(GCControllerDirectionPad *p_pad) {
	return Vector2(p_pad.xAxis.value, p_pad.yAxis.value);
}

} // namespace

// Native connection IDs deliberately live outside SDL's joypad index space.
GCController *apple_input_controller(int p_id) {
	return NSThread.isMainThread ? controllers[@(p_id)] : nil;
}

GameController::GameController() {
	controllers = [NSMutableDictionary dictionary];
	observers = [NSMutableArray array];
	motion_enabled = [NSMutableSet set];
	triggers = [NSMutableSet set];
	const Callable notify = Callable(this, SNAME("emit_signal"));
	auto observe = [](NSString *name, void (^handler)(NSNotification *)) {
		[observers addObject:[NSNotificationCenter.defaultCenter addObserverForName:name object:nil queue:NSOperationQueue.mainQueue usingBlock:handler]];
	};
	observe(GCControllerDidConnectNotification, ^(NSNotification *note) {
		if (!controller_number(note.object)) {
			int number = next_id++;
			controllers[@(number)] = note.object;
			notify.call_deferred("controller_connected", number);
		}
	});
	observe(GCControllerDidDisconnectNotification, ^(NSNotification *note) {
		NSNumber *number = controller_number(note.object);
		if (number) {
			reset_effects(number);
			[controllers removeObjectForKey:number];
			notify.call_deferred("controller_disconnected", number.intValue);
		}
	});
	if (@available(macOS 13.0, iOS 16.0, tvOS 16.0, *)) {
		observe(GCControllerUserCustomizationsDidChangeNotification, ^(NSNotification *) {
			notify.call_deferred("mappings_changed");
		});
	}
	for (GCController *pad in GCController.controllers) {
		if (!controller_number(pad)) {
			controllers[@(next_id++)] = pad;
		}
	}
}

GameController::~GameController() {
	for (id observer in observers) {
		[NSNotificationCenter.defaultCenter removeObserver:observer];
	}
	observers = nil;
	stop_discovery();
	disconnect_virtual_controller();
	for (NSNumber *key in controllers) {
		reset_effects(key);
	}
	controllers = nil;
	motion_enabled = nil;
	triggers = nil;
}

PackedInt32Array GameController::get_controllers() const {
	PackedInt32Array ids;
	if (NSThread.isMainThread) {
		for (NSNumber *number in controllers) {
			ids.push_back(number.intValue);
		}
		ids.sort();
	}
	return ids;
}

Dictionary GameController::get_info(int p_id) const {
	Dictionary info;
	GCController *pad = apple_input_controller(p_id);
	if (!pad) {
		return info;
	}
	info["vendor"] = text_of(pad.vendorName);
	info["category"] = text_of(pad.productCategory);
	info["player_index"] = (int)pad.playerIndex;
	info["current"] = pad == GCController.current;
	info["extended"] = pad.extendedGamepad != nil;
	info["micro"] = pad.microGamepad != nil;
	info["light"] = pad.light != nil;
	info["motion"] = pad.motion != nil;
	info["motion_manual"] = (bool)pad.motion.sensorsRequireManualActivation;
	if (pad.battery) {
		info["battery_level"] = pad.battery.batteryLevel;
		info["battery_state"] = (int)pad.battery.batteryState;
	}
	if (@available(macOS 11.3, iOS 14.5, tvOS 14.5, *)) {
		info["adaptive_triggers"] = [pad.extendedGamepad isKindOfClass:GCDualSenseGamepad.class] != NO;
	}
	if (@available(macOS 12.0, iOS 15.0, tvOS 15.0, *)) {
		info["remapped"] = (bool)pad.physicalInputProfile.hasRemappedElements;
	}
#if TARGET_OS_IOS
	info["virtual"] = virtual_controller.controller == pad;
#endif
	PackedStringArray localities;
	for (NSString *key in pad.haptics.supportedLocalities) {
		localities.push_back(text_of(key));
	}
	info["haptic_localities"] = localities;
	return info;
}

Dictionary GameController::get_inputs(int p_id) const {
	Dictionary values;
	GCPhysicalInputProfile *profile = apple_input_controller(p_id).physicalInputProfile;
	for (NSString *key in profile.buttons) {
		values[text_of(key)] = profile.buttons[key].value;
	}
	for (NSString *key in profile.axes) {
		values[text_of(key)] = profile.axes[key].value;
	}
	for (NSString *key in profile.dpads) {
		values[text_of(key)] = axes(profile.dpads[key]);
	}
	for (NSString *key in profile.touchpads) {
		GCControllerTouchpad *pad = profile.touchpads[key];
		Dictionary touch;
		touch["position"] = axes(pad.touchSurface);
		touch["state"] = (int)pad.touchState;
		touch["button"] = pad.button.value;
		values[text_of(key)] = touch;
	}
	return values;
}

Dictionary GameController::get_elements(int p_id) const {
	Dictionary result;
	GCPhysicalInputProfile *profile = apple_input_controller(p_id).physicalInputProfile;
	for (NSString *key in profile.elements) {
		GCControllerElement *element = profile.elements[key];
		Dictionary item;
		item["name"] = text_of(element.localizedName);
		item["symbol"] = text_of(element.sfSymbolsName);
		item["unmapped_symbol"] = text_of(element.unmappedSfSymbolsName);
		item["system_gesture"] = (bool)element.isBoundToSystemGesture;
		if (@available(macOS 12.0, iOS 15.0, tvOS 15.0, *)) {
			PackedStringArray names;
			for (NSString *name in [profile mappedPhysicalInputNamesForElementAlias:key]) {
				names.push_back(text_of(name));
			}
			item["physical_inputs"] = names;
		}
		result[text_of(key)] = item;
	}
	return result;
}

Ref<Image> GameController::get_glyph(int p_id, const String &p_element, int p_size) const {
	if (p_size < 1 || p_size > 512) {
		return Ref<Image>();
	}
	GCPhysicalInputProfile *profile = apple_input_controller(p_id).physicalInputProfile;
	NSString *symbol = profile.elements[[NSString stringWithUTF8String:p_element.utf8().get_data()]].sfSymbolsName;
	if (!symbol.length) {
		return Ref<Image>();
	}
#if TARGET_OS_OSX
	NSImage *image = [NSImage imageWithSystemSymbolName:symbol accessibilityDescription:nil];
	if (!image) {
		return Ref<Image>();
	}
	NSBitmapImageRep *bitmap = [[NSBitmapImageRep alloc] initWithBitmapDataPlanes:nil pixelsWide:p_size pixelsHigh:p_size
			bitsPerSample:8 samplesPerPixel:4 hasAlpha:YES isPlanar:NO colorSpaceName:NSDeviceRGBColorSpace bytesPerRow:0 bitsPerPixel:0];
	NSGraphicsContext *context = [NSGraphicsContext graphicsContextWithBitmapImageRep:bitmap];
	if (!context) {
		return Ref<Image>();
	}
	[NSGraphicsContext saveGraphicsState];
	NSGraphicsContext.currentContext = context;
	const CGFloat scale = MIN(p_size / image.size.width, p_size / image.size.height);
	CGRect rect = CGRectMake((p_size - scale * image.size.width) / 2, (p_size - scale * image.size.height) / 2, scale * image.size.width, scale * image.size.height);
	[image drawInRect:rect];
	[NSColor.whiteColor setFill];
	NSRectFillUsingOperation(rect, NSCompositingOperationSourceIn);
	[NSGraphicsContext restoreGraphicsState];
	NSData *png = [bitmap representationUsingType:NSBitmapImageFileTypePNG properties:@{}];
#else
	UIImage *image = [[UIImage systemImageNamed:symbol] imageWithTintColor:UIColor.whiteColor renderingMode:UIImageRenderingModeAlwaysOriginal];
	if (!image) {
		return Ref<Image>();
	}
	UIGraphicsImageRendererFormat *format = [UIGraphicsImageRendererFormat preferredFormat];
	format.scale = 1;
	UIGraphicsImageRenderer *renderer = [[UIGraphicsImageRenderer alloc] initWithSize:CGSizeMake(p_size, p_size) format:format];
	NSData *png = [renderer PNGDataWithActions:^(UIGraphicsImageRendererContext *) {
		const CGFloat scale = MIN(p_size / image.size.width, p_size / image.size.height);
		[image drawInRect:CGRectMake((p_size - scale * image.size.width) / 2, (p_size - scale * image.size.height) / 2, scale * image.size.width, scale * image.size.height)];
	}];
#endif
	Ref<Image> glyph;
	glyph.instantiate();
	return png && glyph->load_png_from_buffer(AppleBridge::bytes(png)) == OK ? glyph : Ref<Image>();
}

Dictionary GameController::get_motion(int p_id) const {
	Dictionary result;
	GCMotion *motion = apple_input_controller(p_id).motion;
	if (!motion || (motion.sensorsRequireManualActivation && !motion.sensorsActive)) {
		return result;
	}
	const GCAcceleration force = motion.acceleration;
	result["acceleration"] = Vector3(force.x, force.y, force.z);
	if (motion.hasGravityAndUserAcceleration) {
		const GCAcceleration gravity = motion.gravity;
		const GCAcceleration user = motion.userAcceleration;
		result["gravity"] = Vector3(gravity.x, gravity.y, gravity.z);
		result["user_acceleration"] = Vector3(user.x, user.y, user.z);
	}
	if (motion.hasAttitude) {
		const GCQuaternion q = motion.attitude;
		result["attitude"] = Quaternion(q.x, q.y, q.z, q.w);
	}
	if (motion.hasRotationRate) {
		const GCRotationRate rate = motion.rotationRate;
		result["rotation_rate"] = Vector3(rate.x, rate.y, rate.z);
	}
	return result;
}

Error GameController::set_motion_enabled(int p_id, bool p_enabled) {
	GCMotion *motion = apple_input_controller(p_id).motion;
	if (!motion || !motion.sensorsRequireManualActivation) {
		return ERR_UNAVAILABLE;
	}
	motion.sensorsActive = p_enabled;
	if (p_enabled) {
		[motion_enabled addObject:@(p_id)];
	} else {
		[motion_enabled removeObject:@(p_id)];
	}
	return OK;
}

Error GameController::set_player_index(int p_id, int p_index) {
	GCController *pad = apple_input_controller(p_id);
	if (!pad) {
		return ERR_UNAVAILABLE;
	}
	if (p_index < -1 || p_index > 3) {
		return ERR_INVALID_PARAMETER;
	}
	pad.playerIndex = (GCControllerPlayerIndex)p_index;
	return OK;
}

Error GameController::set_light(int p_id, const Color &p_colour) {
	GCDeviceLight *light = apple_input_controller(p_id).light;
	if (!light) {
		return ERR_UNAVAILABLE;
	}
	if (!Math::is_finite(p_colour.r) || !Math::is_finite(p_colour.g) || !Math::is_finite(p_colour.b)) {
		return ERR_INVALID_PARAMETER;
	}
	const Color c = p_colour.clamp();
	light.color = [[GCColor alloc] initWithRed:c.r green:c.g blue:c.b];
	return OK;
}

Error GameController::set_trigger(int p_id, bool p_right, TriggerMode p_mode, float p_start, float p_strength, float p_end, float p_frequency, float p_end_strength) {
	if (@available(macOS 11.3, iOS 14.5, tvOS 14.5, *)) {
		GCDualSenseGamepad *pad = (GCDualSenseGamepad *)apple_input_controller(p_id).extendedGamepad;
		if (![pad isKindOfClass:GCDualSenseGamepad.class]) {
			return ERR_UNAVAILABLE;
		}
		for (float value : { p_start, p_strength, p_end, p_frequency, p_end_strength }) {
			if (!(value >= 0 && value <= 1)) {
				return ERR_INVALID_PARAMETER;
			}
		}
		GCDualSenseAdaptiveTrigger *trigger = p_right ? pad.rightTrigger : pad.leftTrigger;
		switch (p_mode) {
			case TRIGGER_OFF: [trigger setModeOff]; break;
			case TRIGGER_FEEDBACK: [trigger setModeFeedbackWithStartPosition:p_start resistiveStrength:p_strength]; break;
			case TRIGGER_WEAPON: {
				if (p_start >= p_end) {
					return ERR_INVALID_PARAMETER;
				}
				[trigger setModeWeaponWithStartPosition:p_start endPosition:p_end resistiveStrength:p_strength];
			} break;
			case TRIGGER_VIBRATION: [trigger setModeVibrationWithStartPosition:p_start amplitude:p_strength frequency:p_frequency]; break;
			case TRIGGER_SLOPE: {
				if (p_start >= p_end) {
					return ERR_INVALID_PARAMETER;
				}
				if (@available(macOS 12.3, iOS 15.4, tvOS 15.4, *)) {
					[trigger setModeSlopeFeedbackWithStartPosition:p_start endPosition:p_end startStrength:p_strength endStrength:p_end_strength];
				} else {
					return ERR_UNAVAILABLE;
				}
			} break;
			default: return ERR_INVALID_PARAMETER;
		}
		[triggers addObject:@(p_id)];
		return OK;
	}
	return ERR_UNAVAILABLE;
}

Error GameController::start_discovery() {
	if (!NSThread.isMainThread || discovering) {
		return ERR_BUSY;
	}
	discovering = true;
	const Callable notify = Callable(this, SNAME("emit_signal"));
	[GCController startWirelessControllerDiscoveryWithCompletionHandler:^{
		dispatch_async(dispatch_get_main_queue(), ^{
			discovering = false;
			notify.call_deferred("discovery_finished");
		});
	}];
	return OK;
}

void GameController::stop_discovery() {
	if (discovering && NSThread.isMainThread) {
		[GCController stopWirelessControllerDiscovery];
		discovering = false;
	}
}

bool GameController::has_keyboard() const {
	return GCKeyboard.coalescedKeyboard != nil;
}

bool GameController::has_mouse() const {
	return GCMouse.mice.count > 0;
}

bool GameController::supports_virtual_controller() const {
	return TARGET_OS_IOS;
}

Signal GameController::connect_virtual_controller() {
	Ref<AppleInputCall> call;
	call.instantiate();
#if TARGET_OS_IOS
	if (!NSThread.isMainThread || virtual_controller) {
		call->finish(input_failure("busy", "Use the main thread with no virtual controller connected."));
	} else {
		GCVirtualControllerConfiguration *configuration = [GCVirtualControllerConfiguration new];
		configuration.elements = [NSSet setWithObjects:GCInputLeftThumbstick, GCInputRightThumbstick, GCInputButtonA, GCInputButtonB, GCInputButtonX, GCInputButtonY, nil];
		virtual_controller = [[GCVirtualController alloc] initWithConfiguration:configuration];
		connecting = call;
		[virtual_controller connectWithReplyHandler:^(NSError *error) {
			dispatch_async(dispatch_get_main_queue(), ^{
				if (connecting == call) {
					connecting.unref();
					if (error) {
						virtual_controller = nil;
					}
					call->finish(AppleBridge::result(error, "failed"));
				}
			});
		}];
	}
#else
	call->finish(input_failure("unsupported", "Virtual controllers require iOS or iPadOS."));
#endif
	return call->signal();
}

void GameController::disconnect_virtual_controller() {
#if TARGET_OS_IOS
	if (NSThread.isMainThread) {
		[virtual_controller disconnect];
		virtual_controller = nil;
		if (connecting.is_valid()) {
			connecting->finish(input_failure("cancelled", "Virtual controller disconnected."));
			connecting.unref();
		}
	}
#endif
}

Error GameController::open_home_button_settings() {
#ifdef PURR_CONTROLLER_SETTINGS
	if (@available(macOS 27.0, iOS 27.0, visionOS 27.0, *)) {
		if (NSThread.isMainThread && controllers.count) {
			GCControllerHomeButtonSettingsManager *settings = [GCControllerHomeButtonSettingsManager new];
			return [settings openControllerHomeButtonSettingsForActivity:GCControllerHomeButtonSettingsCustomizeSystemActionActivity error:nil] ? OK : FAILED;
		}
	}
#endif
	return ERR_UNAVAILABLE;
}

void GameController::_bind_methods() {
	ClassDB::bind_method(D_METHOD("get_controllers"), &GameController::get_controllers);
	ClassDB::bind_method(D_METHOD("get_info", "id"), &GameController::get_info);
	ClassDB::bind_method(D_METHOD("get_inputs", "id"), &GameController::get_inputs);
	ClassDB::bind_method(D_METHOD("get_elements", "id"), &GameController::get_elements);
	ClassDB::bind_method(D_METHOD("get_glyph", "id", "element", "size"), &GameController::get_glyph, DEFVAL(32));
	ClassDB::bind_method(D_METHOD("get_motion", "id"), &GameController::get_motion);
	ClassDB::bind_method(D_METHOD("set_motion_enabled", "id", "enabled"), &GameController::set_motion_enabled);
	ClassDB::bind_method(D_METHOD("set_player_index", "id", "index"), &GameController::set_player_index);
	ClassDB::bind_method(D_METHOD("set_light", "id", "color"), &GameController::set_light);
	ClassDB::bind_method(D_METHOD("set_trigger", "id", "right", "mode", "start", "strength", "end", "frequency", "end_strength"), &GameController::set_trigger, DEFVAL(0.0), DEFVAL(1.0), DEFVAL(1.0), DEFVAL(0.5), DEFVAL(1.0));
	ClassDB::bind_method(D_METHOD("start_discovery"), &GameController::start_discovery);
	ClassDB::bind_method(D_METHOD("stop_discovery"), &GameController::stop_discovery);
	ClassDB::bind_method(D_METHOD("has_keyboard"), &GameController::has_keyboard);
	ClassDB::bind_method(D_METHOD("has_mouse"), &GameController::has_mouse);
	ClassDB::bind_method(D_METHOD("supports_virtual_controller"), &GameController::supports_virtual_controller);
	ClassDB::bind_method(D_METHOD("connect_virtual_controller"), &GameController::connect_virtual_controller);
	ClassDB::bind_method(D_METHOD("disconnect_virtual_controller"), &GameController::disconnect_virtual_controller);
	ClassDB::bind_method(D_METHOD("open_home_button_settings"), &GameController::open_home_button_settings);
	ADD_SIGNAL(MethodInfo("controller_connected", PropertyInfo(Variant::INT, "id")));
	ADD_SIGNAL(MethodInfo("controller_disconnected", PropertyInfo(Variant::INT, "id")));
	ADD_SIGNAL(MethodInfo("mappings_changed"));
	ADD_SIGNAL(MethodInfo("discovery_finished"));
	BIND_ENUM_CONSTANT(TRIGGER_OFF);
	BIND_ENUM_CONSTANT(TRIGGER_FEEDBACK);
	BIND_ENUM_CONSTANT(TRIGGER_WEAPON);
	BIND_ENUM_CONSTANT(TRIGGER_VIBRATION);
	BIND_ENUM_CONSTANT(TRIGGER_SLOPE);
}
