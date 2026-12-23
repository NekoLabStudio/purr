#import <Foundation/Foundation.h>
#import <TargetConditionals.h>
#if TARGET_OS_OSX
#import <AppKit/AppKit.h>
#import <IOKit/ps/IOPSKeys.h>
#import <IOKit/ps/IOPowerSources.h>
#else
#import <UIKit/UIKit.h>
#endif
#import <os/signpost.h>

#include "register_types.h"

#include "core/config/engine.h"
#include "modules/purr/apple_bridge.h"
#include "core/object/callable_mp.h"
#include "core/object/class_db.h"
#include "core/templates/hash_set.h"
#include "core/variant/typed_array.h"

// Keep the tokens returned by the block API. Observers belong to the engine
// lifetime, including when several games run in the same host process.
class SystemObservers {
	NSMutableArray *tokens = [NSMutableArray new];

public:
	void watch(NSNotificationCenter *p_center, NSNotificationName p_name, const Callable &p_callback) {
		const Callable callback = p_callback;
		id token = [p_center addObserverForName:p_name object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *) {
			callback.call_deferred();
		}];
		[tokens addObject:@[ p_center, token ]];
	}

	~SystemObservers() {
		for (NSArray *pair in tokens) {
			NSNotificationCenter *center = pair[0];
			[center removeObserver:pair[1]];
		}
	}
};

#if TARGET_OS_OSX
@interface PurrWorkspaceObserver : NSObject {
	Callable callback;
}
- (instancetype)initWithCallback:(const Callable &)action;
@end
@implementation PurrWorkspaceObserver
- (instancetype)initWithCallback:(const Callable &)action {
	self = [super init];
	if (self) {
		callback = action;
		for (NSString *key in @[ @"voiceOverEnabled", @"switchControlEnabled" ]) {
			[NSWorkspace.sharedWorkspace addObserver:self forKeyPath:key options:NSKeyValueObservingOptionNew context:nullptr];
		}
	}
	return self;
}
- (void)observeValueForKeyPath:(NSString *)key ofObject:(id)object change:(NSDictionary *)change context:(void *)context {
	callback.call_deferred();
}
- (void)dealloc {
	for (NSString *key in @[ @"voiceOverEnabled", @"switchControlEnabled" ]) {
		[NSWorkspace.sharedWorkspace removeObserver:self forKeyPath:key];
	}
}
@end
#endif

class AccessibilityPreferences : public Object {
	GDCLASS(AccessibilityPreferences, Object);
	SystemObservers observers;
	Dictionary settings;
#if TARGET_OS_OSX
	PurrWorkspaceObserver *workspace_observer = nil;
#endif

	static Dictionary read_preferences() {
		Dictionary values;
#if TARGET_OS_OSX
		NSWorkspace *workspace = NSWorkspace.sharedWorkspace;
		values["voice_over"] = bool(workspace.voiceOverEnabled);
		values["switch_control"] = bool(workspace.switchControlEnabled);
		values["increase_contrast"] = bool(workspace.accessibilityDisplayShouldIncreaseContrast);
		values["reduce_motion"] = bool(workspace.accessibilityDisplayShouldReduceMotion);
		values["reduce_transparency"] = bool(workspace.accessibilityDisplayShouldReduceTransparency);
		values["differentiate_without_color"] = bool(workspace.accessibilityDisplayShouldDifferentiateWithoutColor);
		if (NSApp) {
			values["full_keyboard_access"] = bool(NSApp.fullKeyboardAccessEnabled);
		}
#else
		values["voice_over"] = bool(UIAccessibilityIsVoiceOverRunning());
		values["switch_control"] = bool(UIAccessibilityIsSwitchControlRunning());
		values["increase_contrast"] = bool(UIAccessibilityDarkerSystemColorsEnabled());
		values["reduce_motion"] = bool(UIAccessibilityIsReduceMotionEnabled());
		values["reduce_transparency"] = bool(UIAccessibilityIsReduceTransparencyEnabled());
		values["differentiate_without_color"] = bool(UIAccessibilityShouldDifferentiateWithoutColor());
		values["bold_text"] = bool(UIAccessibilityIsBoldTextEnabled());
		NSString *category = UIApplication.sharedApplication.preferredContentSizeCategory;
		if (category.length) {
			values["content_size_category"] = String::utf8(category.UTF8String);
			values["text_scale"] = (double)[UIFontMetrics.defaultMetrics scaledValueForValue:100.0] / 100.0;
		}
#endif
		return values;
	}

	void refresh() {
		Dictionary next = read_preferences();
		if (next != settings) {
			settings = next;
			emit_signal(SNAME("changed"));
		}
	}

protected:
	static void _bind_methods() {
		ClassDB::bind_method(D_METHOD("get_preferences"), &AccessibilityPreferences::get_preferences);
		ClassDB::bind_method(D_METHOD("announce", "message"), &AccessibilityPreferences::announce);
		ADD_SIGNAL(MethodInfo("changed"));
	}

public:
	Dictionary get_preferences() const { return settings.duplicate(); }

	Error announce(const String &p_message) {
		if (p_message.strip_edges().is_empty()) {
			return ERR_INVALID_PARAMETER;
		}
		if (!NSThread.isMainThread || !bool(settings.get("voice_over", false))) {
			return ERR_UNAVAILABLE;
		}
		NSString *message = [NSString stringWithUTF8String:p_message.utf8().get_data()];
#if TARGET_OS_OSX
		NSWindow *window = NSApp.keyWindow ?: NSApp.mainWindow;
		if (!window) {
			return ERR_UNAVAILABLE;
		}
		NSAccessibilityPostNotificationWithUserInfo(window, NSAccessibilityAnnouncementRequestedNotification, @{ NSAccessibilityAnnouncementKey : message, NSAccessibilityPriorityKey : @(NSAccessibilityPriorityMedium) });
#else
		UIAccessibilityPostNotification(UIAccessibilityAnnouncementNotification, message);
#endif
		return OK;
	}

	AccessibilityPreferences() {
		const Callable refresh_action = callable_mp(this, &AccessibilityPreferences::refresh);
#if TARGET_OS_OSX
		workspace_observer = [[PurrWorkspaceObserver alloc] initWithCallback:refresh_action];
		observers.watch(NSWorkspace.sharedWorkspace.notificationCenter, NSWorkspaceAccessibilityDisplayOptionsDidChangeNotification, refresh_action);
		observers.watch(NSNotificationCenter.defaultCenter, NSApplicationDidBecomeActiveNotification, refresh_action);
#else
		for (NSString *name in @[
				 UIApplicationDidBecomeActiveNotification, UIAccessibilityVoiceOverStatusDidChangeNotification,
				 UIAccessibilitySwitchControlStatusDidChangeNotification, UIAccessibilityDarkerSystemColorsStatusDidChangeNotification,
				 UIAccessibilityReduceMotionStatusDidChangeNotification, UIAccessibilityReduceTransparencyStatusDidChangeNotification,
				 UIAccessibilityShouldDifferentiateWithoutColorDidChangeNotification, UIAccessibilityBoldTextStatusDidChangeNotification,
				 UIContentSizeCategoryDidChangeNotification
			 ]) {
			observers.watch(NSNotificationCenter.defaultCenter, name, refresh_action);
		}
#endif
		settings = read_preferences();
	}
};

#if !TARGET_OS_TV
#import <MetricKit/MetricKit.h>

// The Swift report sequences require OS 27. Keep the subscriber interface
// for games targeting older systems and serialise off the game thread.
static id metric_subscriber = nil;

API_AVAILABLE(macos(12.0))
@interface PurrMetricSubscriber : NSObject <MXMetricManagerSubscriber>
@property(nonatomic, copy) void (^received)(NSData *, BOOL);
@end

@implementation PurrMetricSubscriber
- (void)didReceiveMetricPayloads:(NSArray<MXMetricPayload *> *)payloads {
	dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{
		for (MXMetricPayload *payload in payloads) {
			self.received(payload.JSONRepresentation, NO);
		}
	});
}

- (void)didReceiveDiagnosticPayloads:(NSArray<MXDiagnosticPayload *> *)payloads {
	dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{
		for (MXDiagnosticPayload *payload in payloads) {
			self.received(payload.JSONRepresentation, YES);
		}
	});
}
@end
#endif

#if TARGET_OS_IOS && !TARGET_OS_MACCATALYST && __IPHONE_OS_VERSION_MAX_ALLOWED >= 270100
#define PURR_VIEW_DIVISIONS
#import "drivers/apple_embedded/godot_app_delegate_service_apple_embedded.h"
#import "drivers/apple_embedded/godot_view_apple_embedded.h"
#import "drivers/apple_embedded/godot_view_controller.h"

// UIKit tracks reserved region reads made by layoutSubviews. A passive
// child observes the game view without replacing its delegate or draw loop.
@interface PurrDivisionObserver : UIView {
	Callable callback;
}
- (instancetype)initWithView:(UIView *)view callback:(const Callable &)action;
@end

@implementation PurrDivisionObserver
- (instancetype)initWithView:(UIView *)view callback:(const Callable &)action {
	self = [super initWithFrame:view.bounds];
	if (self) {
		callback = action;
		self.userInteractionEnabled = NO;
		self.accessibilityElementsHidden = YES;
		self.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
		[view addSubview:self];
	}
	return self;
}

- (void)layoutSubviews {
	[super layoutSubviews];
	if (@available(iOS 27.1, *)) {
		(void)[self reservedRegionsOfKind:UIViewReservedRegionKind.divisionRegionKind];
		callback.call_deferred();
	}
}
@end
#endif

class DeviceStatus : public Object {
	GDCLASS(DeviceStatus, Object);
#ifdef PURR_VIEW_DIVISIONS
	PurrDivisionObserver *division_observer = nil;
	TypedArray<Rect2> divisions;

	void refresh_divisions() {
		if (@available(iOS 27.1, *)) {
			UIView *view = division_observer.superview;
			const CGRect bounds = view.bounds;
			TypedArray<Rect2> next;
			if (view.window && !CGRectIsEmpty(bounds)) {
				for (UIViewReservedRegion *region in [view reservedRegionsOfKind:UIViewReservedRegionKind.divisionRegionKind]) {
					const CGRect box = CGRectIntersection(region.frame, bounds);
					if (!CGRectIsEmpty(box)) {
						next.push_back(Rect2((box.origin.x - bounds.origin.x) / bounds.size.width,
								(box.origin.y - bounds.origin.y) / bounds.size.height,
								box.size.width / bounds.size.width, box.size.height / bounds.size.height));
					}
				}
			}
			if (!divisions.recursive_equal(next, 0)) {
				divisions = next;
				emit_signal(SNAME("view_divisions_changed"));
			}
		}
	}
#endif
	SystemObservers observers;
#if !TARGET_OS_TV && !TARGET_OS_OSX
	bool enabled_monitoring = false;
#endif
#ifdef DEBUG_ENABLED
	os_log_t log = nil;
	HashSet<int64_t> intervals;
#endif

	void changed() { emit_signal(SNAME("changed")); }

protected:
	static void _bind_methods();

public:
	enum ThermalState {
		THERMAL_NOMINAL,
		THERMAL_FAIR,
		THERMAL_SERIOUS,
		THERMAL_CRITICAL,
		THERMAL_UNKNOWN,
	};

	ThermalState get_thermal_state() const {
		switch (NSProcessInfo.processInfo.thermalState) {
			case NSProcessInfoThermalStateNominal: return THERMAL_NOMINAL;
			case NSProcessInfoThermalStateFair: return THERMAL_FAIR;
			case NSProcessInfoThermalStateSerious: return THERMAL_SERIOUS;
			case NSProcessInfoThermalStateCritical: return THERMAL_CRITICAL;
			default: return THERMAL_UNKNOWN;
		}
	}

	bool supports_low_power_mode() const {
		if (@available(macOS 12.0, iOS 9.0, tvOS 9.0, *)) {
			return true;
		}
		return false;
	}

	bool is_low_power_mode_enabled() const {
		if (@available(macOS 12.0, iOS 9.0, tvOS 9.0, *)) {
			return NSProcessInfo.processInfo.lowPowerModeEnabled;
		}
		return false;
	}

	Dictionary get_battery() {
		Dictionary answer;
		answer["ok"] = false;
#if TARGET_OS_TV
		answer["error"] = "unsupported";
		answer["message"] = "tvOS does not expose device battery information.";
		return answer;
#else
		if (!NSThread.isMainThread) {
			answer["error"] = "wrong_thread";
			answer["message"] = "Request battery information on the main thread.";
			return answer;
		}
#if TARGET_OS_OSX
		CFTypeRef sources = IOPSCopyPowerSourcesInfo();
		if (sources) {
			NSArray *list = CFBridgingRelease(IOPSCopyPowerSourcesList(sources));
			for (id device in list) {
				NSDictionary *source = (__bridge NSDictionary *)IOPSGetPowerSourceDescription(sources, (__bridge CFTypeRef)device);
				if (![source[@kIOPSTypeKey] isEqual:@kIOPSInternalBatteryType]) {
					continue;
				}
				double maximum = [source[@kIOPSMaxCapacityKey] doubleValue];
				if (maximum > 0 && source[@kIOPSCurrentCapacityKey]) {
					answer["ok"] = true;
					answer["level"] = CLAMP([source[@kIOPSCurrentCapacityKey] doubleValue] / maximum, 0.0, 1.0);
					answer["charging"] = bool([source[@kIOPSIsChargingKey] boolValue]);
					break;
				}
			}
			CFRelease(sources);
		}
#else
		UIDevice *device = UIDevice.currentDevice;
		if (!device.batteryMonitoringEnabled) {
			device.batteryMonitoringEnabled = YES;
			enabled_monitoring = true;
		}
		if (device.batteryState != UIDeviceBatteryStateUnknown && device.batteryLevel >= 0) {
			answer["ok"] = true;
			answer["level"] = (double)device.batteryLevel;
			answer["charging"] = device.batteryState == UIDeviceBatteryStateCharging;
		}
#endif
		if (!bool(answer["ok"])) {
			answer["error"] = "unavailable";
			answer["message"] = "There is no internal battery or its state is unknown.";
		}
		return answer;
#endif
	}

	int64_t begin_interval(const String &p_label) {
#ifdef DEBUG_ENABLED
		if (!NSThread.isMainThread || p_label.is_empty() || !os_signpost_enabled(log)) {
			return 0;
		}
		os_signpost_id_t token = os_signpost_id_generate(log);
		if (token != OS_SIGNPOST_ID_INVALID) {
			intervals.insert((int64_t)token);
			os_signpost_interval_begin(log, token, "Game", "%{public}s", p_label.utf8().get_data());
			return (int64_t)token;
		}
#endif
		return 0;
	}

	bool end_interval(int64_t p_token) {
#ifdef DEBUG_ENABLED
		if (NSThread.isMainThread && intervals.erase(p_token)) {
			os_signpost_interval_end(log, (os_signpost_id_t)p_token, "Game");
			return true;
		}
#endif
		return false;
	}

	bool supports_reports() const {
#if !TARGET_OS_TV
		if (@available(macOS 12.0, *)) {
			return true;
		}
#endif
		return false;
	}

	Error set_reports_enabled(bool p_enabled) {
		if (!NSThread.isMainThread) {
			return ERR_BUSY;
		}
#if !TARGET_OS_TV
		if (@available(macOS 12.0, *)) {
			if (p_enabled && !metric_subscriber) {
				PurrMetricSubscriber *subscriber = [PurrMetricSubscriber new];
				__weak PurrMetricSubscriber *weak_subscriber = subscriber;
				subscriber.received = ^(NSData *data, BOOL diagnostic) {
					dispatch_async(dispatch_get_main_queue(), ^{
						if (metric_subscriber && metric_subscriber == weak_subscriber && data.length) {
							emit_signal(SNAME("report_received"), AppleBridge::bytes(data), bool(diagnostic));
						}
					});
				};
				metric_subscriber = subscriber;
				[MXMetricManager.sharedManager addSubscriber:subscriber];
			} else if (!p_enabled && metric_subscriber) {
				[MXMetricManager.sharedManager removeSubscriber:metric_subscriber];
				metric_subscriber = nil;
			}
			return OK;
		}
#endif
		return ERR_UNAVAILABLE;
	}

	TypedArray<Rect2> get_view_divisions() {
#ifdef PURR_VIEW_DIVISIONS
		if (@available(iOS 27.1, *)) {
			UIView *view = GDTAppDelegateService.viewController.godotView;
			if (view != division_observer.superview) {
				[division_observer removeFromSuperview];
				division_observer = view ? [[PurrDivisionObserver alloc] initWithView:view callback:callable_mp(this, &DeviceStatus::refresh_divisions)] : nil;
				refresh_divisions();
			}
			return divisions.duplicate();
		}
#endif
		return TypedArray<Rect2>();
	}

	DeviceStatus() {
#ifdef DEBUG_ENABLED
		log = os_log_create("org.godotengine.game", OS_LOG_CATEGORY_POINTS_OF_INTEREST);
#endif
		const Callable callback = callable_mp(this, &DeviceStatus::changed);
		// Reading thermalState enables delivery of thermal notifications.
		(void)get_thermal_state();
		observers.watch(NSNotificationCenter.defaultCenter, NSProcessInfoThermalStateDidChangeNotification, callback);
		if (@available(macOS 12.0, iOS 9.0, tvOS 9.0, *)) {
			observers.watch(NSNotificationCenter.defaultCenter, NSProcessInfoPowerStateDidChangeNotification, callback);
		}
#if !TARGET_OS_TV && !TARGET_OS_OSX
		observers.watch(NSNotificationCenter.defaultCenter, UIDeviceBatteryLevelDidChangeNotification, callback);
		observers.watch(NSNotificationCenter.defaultCenter, UIDeviceBatteryStateDidChangeNotification, callback);
#endif
	}

	~DeviceStatus() {
#ifdef PURR_VIEW_DIVISIONS
		[division_observer removeFromSuperview];
#endif
		set_reports_enabled(false);
#if !TARGET_OS_TV && !TARGET_OS_OSX
		if (enabled_monitoring) {
			UIDevice.currentDevice.batteryMonitoringEnabled = NO;
		}
#endif
	}
};

VARIANT_ENUM_CAST(DeviceStatus::ThermalState);

void DeviceStatus::_bind_methods() {
	ClassDB::bind_method(D_METHOD("get_view_divisions"), &DeviceStatus::get_view_divisions);
	ADD_SIGNAL(MethodInfo("view_divisions_changed"));
	ClassDB::bind_method(D_METHOD("supports_reports"), &DeviceStatus::supports_reports);
	ClassDB::bind_method(D_METHOD("set_reports_enabled", "enabled"), &DeviceStatus::set_reports_enabled);
	ADD_SIGNAL(MethodInfo("report_received", PropertyInfo(Variant::PACKED_BYTE_ARRAY, "json"), PropertyInfo(Variant::BOOL, "diagnostic")));
	BIND_ENUM_CONSTANT(THERMAL_NOMINAL);
	BIND_ENUM_CONSTANT(THERMAL_FAIR);
	BIND_ENUM_CONSTANT(THERMAL_SERIOUS);
	BIND_ENUM_CONSTANT(THERMAL_CRITICAL);
	BIND_ENUM_CONSTANT(THERMAL_UNKNOWN);
	ClassDB::bind_method(D_METHOD("get_thermal_state"), &DeviceStatus::get_thermal_state);
	ClassDB::bind_method(D_METHOD("supports_low_power_mode"), &DeviceStatus::supports_low_power_mode);
	ClassDB::bind_method(D_METHOD("is_low_power_mode_enabled"), &DeviceStatus::is_low_power_mode_enabled);
	ClassDB::bind_method(D_METHOD("get_battery"), &DeviceStatus::get_battery);
	ClassDB::bind_method(D_METHOD("begin_interval", "label"), &DeviceStatus::begin_interval);
	ClassDB::bind_method(D_METHOD("end_interval", "token"), &DeviceStatus::end_interval);
	ADD_SIGNAL(MethodInfo("changed"));
}

static AccessibilityPreferences *preferences = nullptr;
static DeviceStatus *status = nullptr;

void initialize_apple_system_module(ModuleInitializationLevel p_level) {
	if (p_level != MODULE_INITIALIZATION_LEVEL_SCENE) {
		return;
	}
	GDREGISTER_ABSTRACT_CLASS(AccessibilityPreferences);
	GDREGISTER_ABSTRACT_CLASS(DeviceStatus);
	preferences = memnew(AccessibilityPreferences);
	status = memnew(DeviceStatus);
	Engine::get_singleton()->add_singleton(Engine::Singleton("AccessibilityPreferences", preferences));
	Engine::get_singleton()->add_singleton(Engine::Singleton("DeviceStatus", status));
}

void uninitialize_apple_system_module(ModuleInitializationLevel p_level) {
	if (p_level == MODULE_INITIALIZATION_LEVEL_SCENE) {
		memdelete(status);
		memdelete(preferences);
	}
}
