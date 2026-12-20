#import <UserNotifications/UserNotifications.h>
#import <objc/runtime.h>
#ifdef MACOS_ENABLED
#import "platform/macos/godot_application_delegate.h"
#else
#import "drivers/apple_embedded/godot_app_delegate_apple_embedded.h"
#endif
#if TARGET_OS_IOS && !TARGET_OS_MACCATALYST
#import <CoreLocation/CoreLocation.h>
#endif

#include "notifications.h"
#include "core/io/json.h"
#include "core/object/callable_mp.h"
#include "modules/purr/apple_bridge.h"

#include <algorithm>
#include <atomic>

namespace {

Notifications *instance = nullptr;
UNUserNotificationCenter *center = nil;
NSMutableArray<NSDictionary *> *inbox = nil;
std::atomic_bool foreground = false;
bool remote_enabled = false;
bool enabled = false;

NSString *ns(const String &p_value) {
	return [NSString stringWithUTF8String:p_value.utf8().get_data()];
}

Dictionary failure(const String &p_code, const String &p_message) {
	Dictionary result;
	result["ok"] = false;
	result["error"] = p_code;
	result["message"] = p_message;
	return result;
}

Dictionary result_of(NSError *p_error) {
	const bool denied = [p_error.domain isEqualToString:UNErrorDomain] && p_error.code == UNErrorCodeNotificationsNotAllowed;
	return AppleBridge::result(p_error, denied ? "denied" : "failed");
}

Dictionary dictionary_of(NSDictionary *p_data) {
	if (![NSJSONSerialization isValidJSONObject:p_data]) {
		return {};
	}
	NSData *data = [NSJSONSerialization dataWithJSONObject:p_data options:0 error:nil];
	return JSON::parse_string(String::utf8((const char *)data.bytes, data.length));
}

void complete(const Ref<NotificationCall> &p_call, const Dictionary &p_result) {
	p_call->emit_signal(SNAME("completed"), p_result);
}

Signal fail(const String &p_code = "unconfigured", const String &p_message = "Enable Notifications in the Apple export preset and run an exported game.") {
	Ref<NotificationCall> call;
	call.instantiate();
	call->finish(failure(p_code, p_message));
	return call->signal();
}

NSDictionary *snapshot(UNNotificationRequest *p_request) {
	UNNotificationContent *content = p_request.content;
	NSMutableDictionary *item = [@{ @"id" : p_request.identifier, @"repeats" : @(p_request.trigger.repeats) } mutableCopy];
	if (content.badge) {
		item[@"badge"] = content.badge;
	}
#if !TARGET_OS_TV
	item[@"title"] = content.title;
	item[@"body"] = content.body;
	item[@"category"] = content.categoryIdentifier;
	item[@"data"] = content.userInfo;
#endif
	if ([p_request.trigger isKindOfClass:UNTimeIntervalNotificationTrigger.class]) {
		UNTimeIntervalNotificationTrigger *trigger = (UNTimeIntervalNotificationTrigger *)p_request.trigger;
		item[@"seconds"] = @(trigger.timeInterval);
	} else if ([p_request.trigger isKindOfClass:UNCalendarNotificationTrigger.class]) {
		NSDate *next = [(UNCalendarNotificationTrigger *)p_request.trigger nextTriggerDate];
		if (next) {
			item[@"next_at"] = @(next.timeIntervalSince1970);
		}
	}
	return item;
}

// Keep callbacks native before startup and while suspended. The signals are
// wake-ups only. Consuming the inbox twice never repeats an action.
void enqueue(NSDictionary *p_event) {
	dispatch_async(dispatch_get_main_queue(), ^{
		if (!enabled) {
			return;
		}
		if (!inbox) {
			inbox = [NSMutableArray new];
		}
		[inbox addObject:p_event];
		if (instance) {
			instance->call_deferred(SNAME("emit_signal"), SNAME("events_available"));
		}
	});
}

} // namespace

@interface PurrNotificationDelegate : NSObject <UNUserNotificationCenterDelegate>
@end

@implementation PurrNotificationDelegate

- (void)userNotificationCenter:(UNUserNotificationCenter *)sender willPresentNotification:(UNNotification *)notification withCompletionHandler:(void (^)(UNNotificationPresentationOptions))done {
	enqueue(@{ @"type" : @"foreground", @"notification" : snapshot(notification.request) });
	UNNotificationPresentationOptions options = UNNotificationPresentationOptionBadge;
#if !TARGET_OS_TV
	options |= UNNotificationPresentationOptionBanner | UNNotificationPresentationOptionList | UNNotificationPresentationOptionSound;
#endif
	done(foreground ? options : UNNotificationPresentationOptionNone);
}

#if !TARGET_OS_TV
- (void)userNotificationCenter:(UNUserNotificationCenter *)sender didReceiveNotificationResponse:(UNNotificationResponse *)response withCompletionHandler:(void (^)(void))done {
	NSString *action = response.actionIdentifier;
	if ([action isEqualToString:UNNotificationDefaultActionIdentifier]) {
		action = @"open";
	} else if ([action isEqualToString:UNNotificationDismissActionIdentifier]) {
		action = @"dismiss";
	}
	enqueue(@{ @"type" : @"response", @"action" : action, @"notification" : snapshot(response.notification.request) });
	done();
}
#endif

- (void)application:(id)application didRegisterForRemoteNotificationsWithDeviceToken:(NSData *)token {
	enqueue(@{ @"type" : @"registered", @"token" : [token base64EncodedStringWithOptions:0] });
}

- (void)application:(id)application didFailToRegisterForRemoteNotificationsWithError:(NSError *)error {
	enqueue(@{ @"type" : @"registration_failed", @"native_domain" : error.domain, @"native_code" : @(error.code), @"message" : error.localizedDescription });
}

#ifdef MACOS_ENABLED
- (void)application:(id)application didReceiveRemoteNotification:(NSDictionary *)payload {
	enqueue(@{ @"type" : @"remote", @"data" : payload });
}
#else
- (void)application:(id)application didReceiveRemoteNotification:(NSDictionary *)payload fetchCompletionHandler:(void (^)(UIBackgroundFetchResult))done {
	enqueue(@{ @"type" : @"remote", @"data" : payload });
	// Scripts may be suspended. No network transfer has completed here.
	done(UIBackgroundFetchResultNoData);
}
#endif

@end

static PurrNotificationDelegate *receiver = nil;

static void install_receiver();

// The embedded service list does not forward APNs callbacks. Add only missing
// selectors, before the system inspects the delegate. Never replace a handler.
@interface PurrNotificationBootstrap : NSObject
@end

@implementation PurrNotificationBootstrap
#ifdef MACOS_ENABLED
+ (void)willLaunch:(NSNotification *)notification {
	[NSNotificationCenter.defaultCenter removeObserver:self name:NSApplicationWillFinishLaunchingNotification object:nil];
	install_receiver();
}
#endif
+ (void)load {
	@autoreleasepool {
		if (![[NSBundle.mainBundle objectForInfoDictionaryKey:@"PurrNotifications"] boolValue]) {
			return;
		}
		enabled = true;
#ifdef MACOS_ENABLED
		[NSNotificationCenter.defaultCenter addObserver:self selector:@selector(willLaunch:) name:NSApplicationWillFinishLaunchingNotification object:nil];
#endif
		if (![[NSBundle.mainBundle objectForInfoDictionaryKey:@"PurrRemoteNotifications"] boolValue]) {
			return;
		}
#ifdef MACOS_ENABLED
		Class target = GodotApplicationDelegate.class;
		SEL delivery = @selector(application:didReceiveRemoteNotification:);
#else
		Class target = GDTAppDelegate.class;
		SEL delivery = @selector(application:didReceiveRemoteNotification:fetchCompletionHandler:);
#endif
		SEL callbacks[] = { @selector(application:didRegisterForRemoteNotificationsWithDeviceToken:), @selector(application:didFailToRegisterForRemoteNotificationsWithError:), delivery };
		for (SEL callback : callbacks) {
			if (class_getInstanceMethod(target, callback)) {
				return;
			}
		}
		for (SEL callback : callbacks) {
			Method method = class_getInstanceMethod(PurrNotificationDelegate.class, callback);
			if (!class_addMethod(target, callback, method_getImplementation(method), method_getTypeEncoding(method))) {
				return;
			}
		}
		remote_enabled = true;
	}
}
@end

static void install_receiver() {
	if (!enabled || receiver) {
		return;
	}
	UNUserNotificationCenter *available = UNUserNotificationCenter.currentNotificationCenter;
	if (!available.delegate) {
		receiver = [PurrNotificationDelegate new];
		available.delegate = receiver;
		center = available;
	}
}

#ifndef MACOS_ENABLED
@interface PurrNotificationLaunch : NSObject <UIApplicationDelegate, UIWindowSceneDelegate>
@end
@implementation PurrNotificationLaunch
- (BOOL)application:(UIApplication *)app willFinishLaunchingWithOptions:(NSDictionary *)options {
	install_receiver();
	return YES;
}
@end

@interface GDTAppDelegate (PurrNotifications)
@end
@implementation GDTAppDelegate (PurrNotifications)
+ (void)load {
	if (enabled) {
		[self addService:[PurrNotificationLaunch new]];
	}
}
@end
#endif

void notifications_start(Notifications *p_instance) {
	instance = p_instance;
	install_receiver();
}

void notifications_stop() {
	if (center.delegate == receiver) {
		center.delegate = nil;
	}
	enabled = false;
	instance = nullptr;
	receiver = nil;
	center = nil;
	inbox = nil;
}

void NotificationCall::finish(const Dictionary &p_result) {
	callable_mp_static(&complete).call_deferred(Ref<NotificationCall>(this), p_result);
}

bool Notifications::is_available() const {
	return center && center.delegate == receiver;
}

bool Notifications::supports_alerts() const {
	return !TARGET_OS_TV;
}

bool Notifications::supports_location_triggers() const {
	return TARGET_OS_IOS && !TARGET_OS_MACCATALYST;
}

bool Notifications::supports_badge_updates() const {
	if (@available(iOS 16, macOS 13, tvOS 16, *)) {
		return true;
	}
	return false;
}

bool Notifications::is_foreground_presentation_enabled() const {
	return foreground;
}

void Notifications::set_foreground_presentation_enabled(bool p_enabled) {
	foreground = p_enabled;
}

Signal Notifications::get_settings() {
	if (!is_available()) {
		return fail();
	}
	Ref<NotificationCall> call;
	call.instantiate();
	[center getNotificationSettingsWithCompletionHandler:^(UNNotificationSettings *settings) {
		Dictionary reply = result_of(nil);
		reply["authorization"] = (int)settings.authorizationStatus;
		reply["badge"] = settings.badgeSetting == UNNotificationSettingEnabled;
#if !TARGET_OS_TV
		reply["alert"] = settings.alertSetting == UNNotificationSettingEnabled;
		reply["sound"] = settings.soundSetting == UNNotificationSettingEnabled;
#endif
		call->finish(reply);
	}];
	return call->signal();
}

Signal Notifications::request_permission() {
	if (!is_available()) {
		return fail();
	}
	Ref<NotificationCall> call;
	call.instantiate();
	UNAuthorizationOptions options = UNAuthorizationOptionBadge;
#if !TARGET_OS_TV
	options |= UNAuthorizationOptionAlert | UNAuthorizationOptionSound;
#endif
	[center requestAuthorizationWithOptions:options completionHandler:^(BOOL granted, NSError *error) {
		call->finish(!granted && !error ? failure("denied", "Notification access was denied.") : result_of(error));
	}];
	return call->signal();
}

Error Notifications::register_remote() {
	if (!remote_enabled || !is_available()) {
		return ERR_UNCONFIGURED;
	}
	if (!NSThread.isMainThread) {
		return ERR_BUSY;
	}
#ifdef MACOS_ENABLED
	[NSApp registerForRemoteNotifications];
#else
	[UIApplication.sharedApplication registerForRemoteNotifications];
#endif
	return OK;
}

Array Notifications::take_events() {
	ERR_FAIL_COND_V(!NSThread.isMainThread, Array());
	Array events;
	for (NSDictionary *item in inbox) {
		Dictionary data = dictionary_of(item);
		if (data.is_empty()) {
			events.push_back(failure("invalid_payload", "The notification could not be decoded."));
			continue;
		}
		if (data.has("token")) {
			data["token"] = AppleBridge::bytes([[NSData alloc] initWithBase64EncodedString:item[@"token"] options:0]);
		}
		events.push_back(data);
	}
	[inbox removeAllObjects];
	return events;
}

namespace {

bool valid_keys(const Dictionary &p_dict, std::initializer_list<const char *> p_keys) {
	for (const KeyValue<Variant, Variant> &item : p_dict) {
		if (item.key.get_type() != Variant::STRING || std::find(p_keys.begin(), p_keys.end(), String(item.key)) == p_keys.end()) {
			return false;
		}
	}
	return true;
}

bool number(const Variant &p_value) {
	return (p_value.get_type() == Variant::INT || p_value.get_type() == Variant::FLOAT) && Math::is_finite(double(p_value));
}

UNNotificationTrigger *trigger_for(const String &p_id, const Dictionary &p_trigger) {
	if (p_trigger.get("repeat", false).get_type() != Variant::BOOL) {
		return nil;
	}
	const bool repeat = p_trigger.get("repeat", false);
	if (p_trigger.has("seconds") && valid_keys(p_trigger, { "seconds", "repeat" })) {
		if (!number(p_trigger["seconds"])) {
			return nil;
		}
		const double seconds = p_trigger["seconds"];
		if (seconds <= 0 || (repeat && seconds < 60)) {
			return nil;
		}
		return [UNTimeIntervalNotificationTrigger triggerWithTimeInterval:seconds repeats:repeat];
	}
	if (p_trigger.has("calendar") && valid_keys(p_trigger, { "calendar", "repeat" }) && p_trigger["calendar"].get_type() == Variant::DICTIONARY) {
		const Dictionary fields = p_trigger["calendar"];
		if (fields.is_empty() || !valid_keys(fields, { "year", "month", "day", "weekday", "hour", "minute", "second" })) {
			return nil;
		}
		NSDateComponents *date = [NSDateComponents new];
		for (const KeyValue<Variant, Variant> &item : fields) {
			if (item.value.get_type() != Variant::INT) {
				return nil;
			}
			const String key = item.key;
			const int64_t value = item.value;
			const int minimum = key == "hour" || key == "minute" || key == "second" ? 0 : 1;
			const int maximum = key == "year" ? 9999 : key == "month" ? 12 : key == "day" ? 31 : key == "weekday" ? 7 : key == "hour" ? 23 : 59;
			if (value < minimum || value > maximum) {
				return nil;
			}
			[date setValue:@(value) forKey:ns(key)];
		}
		UNCalendarNotificationTrigger *trigger = [UNCalendarNotificationTrigger triggerWithDateMatchingComponents:date repeats:repeat];
		return trigger.nextTriggerDate ? trigger : nil;
	}
#if TARGET_OS_IOS && !TARGET_OS_MACCATALYST
	if (valid_keys(p_trigger, { "latitude", "longitude", "radius", "exit", "repeat" }) &&
			number(p_trigger.get("latitude", Variant())) && number(p_trigger.get("longitude", Variant())) &&
			number(p_trigger.get("radius", Variant())) && p_trigger.get("exit", false).get_type() == Variant::BOOL) {
		const CLLocationCoordinate2D location = CLLocationCoordinate2DMake(p_trigger["latitude"], p_trigger["longitude"]);
		const double radius = p_trigger["radius"];
		if (!CLLocationCoordinate2DIsValid(location) || radius <= 0) {
			return nil;
		}
		CLCircularRegion *region = [[CLCircularRegion alloc] initWithCenter:location radius:radius identifier:ns(p_id)];
		region.notifyOnExit = bool(p_trigger.get("exit", false));
		region.notifyOnEntry = !region.notifyOnExit;
		return [UNLocationNotificationTrigger triggerWithRegion:region repeats:repeat];
	}
#endif
	return nil;
}

NSArray<NSString *> *identifiers(const PackedStringArray &p_ids) {
	NSMutableArray *ids = [NSMutableArray new];
	for (const String &id : p_ids) {
		if (id.is_empty()) {
			return nil;
		}
		[ids addObject:ns(id)];
	}
	return ids;
}

} // namespace

Signal Notifications::schedule(const String &p_id, const Dictionary &p_content, const Dictionary &p_trigger) {
	if (p_id.strip_edges().is_empty() || !valid_keys(p_content, { "title", "body", "sound", "badge", "category", "data" }) ||
			p_content.get("badge", 0).get_type() != Variant::INT || int64_t(p_content.get("badge", 0)) < 0) {
		return fail("invalid_argument", "Provide a notification ID and valid content fields.");
	}
	if (p_trigger.has("latitude") && !supports_location_triggers()) {
		return fail("unsupported", "Location notifications require iOS or iPadOS.");
	}
	UNNotificationTrigger *trigger = trigger_for(p_id, p_trigger);
	if (!trigger) {
		return fail("invalid_argument", "Use a future calendar date, a positive interval (at least 60 seconds for repeats) or a valid region.");
	}
	UNMutableNotificationContent *content = [UNMutableNotificationContent new];
	if (p_content.has("badge")) {
		content.badge = @(int64_t(p_content["badge"]));
	}
#if TARGET_OS_TV
	if (!content.badge || p_content.size() != 1) {
		return fail("unsupported", "Apple TV supports badge content only.");
	}
#else
	if (p_content.get("title", "").get_type() != Variant::STRING || p_content.get("body", "").get_type() != Variant::STRING ||
			p_content.get("category", "").get_type() != Variant::STRING || p_content.get("sound", false).get_type() != Variant::BOOL ||
			p_content.get("data", Dictionary()).get_type() != Variant::DICTIONARY) {
		return fail("invalid_argument", "Use text for title, body and category, a boolean for sound and a dictionary for data.");
	}
	content.title = ns(p_content.get("title", ""));
	content.body = ns(p_content.get("body", ""));
	content.categoryIdentifier = ns(p_content.get("category", ""));
	if (bool(p_content.get("sound", false))) {
		content.sound = UNNotificationSound.defaultSound;
	}
	if (!content.badge && !content.title.length && !content.body.length && !content.sound) {
		return fail("invalid_argument", "Supply a title, body, badge or sound.");
	}
	if (p_content.has("data")) {
		NSData *json = [ns(JSON::stringify(p_content["data"])) dataUsingEncoding:NSUTF8StringEncoding];
		id data = [NSJSONSerialization JSONObjectWithData:json options:0 error:nil];
		if (![data isKindOfClass:NSDictionary.class] || ![NSPropertyListSerialization propertyList:data isValidForFormat:NSPropertyListBinaryFormat_v1_0]) {
			return fail("invalid_argument", "Notification data must contain property-list compatible JSON.");
		}
		content.userInfo = data;
	}
#endif
	if (!is_available()) {
		return fail();
	}
	Ref<NotificationCall> call;
	call.instantiate();
	UNNotificationRequest *request = [UNNotificationRequest requestWithIdentifier:ns(p_id) content:content trigger:trigger];
	[center addNotificationRequest:request withCompletionHandler:^(NSError *error) {
		call->finish(result_of(error));
	}];
	return call->signal();
}

Signal Notifications::get_pending() {
	if (!is_available()) {
		return fail();
	}
	Ref<NotificationCall> call;
	call.instantiate();
	[center getPendingNotificationRequestsWithCompletionHandler:^(NSArray<UNNotificationRequest *> *requests) {
		Dictionary reply = result_of(nil);
		Array items;
		for (UNNotificationRequest *request in requests) {
			items.push_back(dictionary_of(snapshot(request)));
		}
		reply["notifications"] = items;
		call->finish(reply);
	}];
	return call->signal();
}

Signal Notifications::get_delivered() {
#if TARGET_OS_TV
	return fail("unsupported", "Apple TV has no delivered notification list.");
#else
	if (!is_available()) {
		return fail();
	}
	Ref<NotificationCall> call;
	call.instantiate();
	[center getDeliveredNotificationsWithCompletionHandler:^(NSArray<UNNotification *> *notifications) {
		Dictionary reply = result_of(nil);
		Array items;
		for (UNNotification *notification in notifications) {
			Dictionary item = dictionary_of(snapshot(notification.request));
			item["delivered_at"] = notification.date.timeIntervalSince1970;
			items.push_back(item);
		}
		reply["notifications"] = items;
		call->finish(reply);
	}];
	return call->signal();
#endif
}

Error Notifications::cancel(const PackedStringArray &p_ids) {
	NSArray *ids = identifiers(p_ids);
	if (!ids.count || !is_available()) {
		return !ids.count ? ERR_INVALID_PARAMETER : ERR_UNCONFIGURED;
	}
	[center removePendingNotificationRequestsWithIdentifiers:ids];
	return OK;
}

Error Notifications::remove_delivered(const PackedStringArray &p_ids) {
#if TARGET_OS_TV
	return ERR_UNAVAILABLE;
#else
	NSArray *ids = identifiers(p_ids);
	if (!ids.count || !is_available()) {
		return !ids.count ? ERR_INVALID_PARAMETER : ERR_UNCONFIGURED;
	}
	[center removeDeliveredNotificationsWithIdentifiers:ids];
	return OK;
#endif
}

Error Notifications::set_categories(const Dictionary &p_categories) {
#if TARGET_OS_TV
	return ERR_UNAVAILABLE;
#else
	if (!is_available()) {
		return ERR_UNCONFIGURED;
	}
	NSMutableSet *categories = [NSMutableSet new];
	for (const KeyValue<Variant, Variant> &category : p_categories) {
		if (category.key.get_type() != Variant::STRING || String(category.key).is_empty() || category.value.get_type() != Variant::DICTIONARY) {
			return ERR_INVALID_PARAMETER;
		}
		NSMutableArray *actions = [NSMutableArray new];
		const Dictionary entries = category.value;
		for (const KeyValue<Variant, Variant> &item : entries) {
			if (item.key.get_type() != Variant::STRING || item.value.get_type() != Variant::STRING ||
					String(item.key).is_empty() || String(item.value).is_empty() || item.key == Variant("open") || item.key == Variant("dismiss")) {
				return ERR_INVALID_PARAMETER;
			}
			[actions addObject:[UNNotificationAction actionWithIdentifier:ns(item.key) title:ns(item.value) options:UNNotificationActionOptionForeground]];
		}
		[categories addObject:[UNNotificationCategory categoryWithIdentifier:ns(category.key) actions:actions intentIdentifiers:@[] options:UNNotificationCategoryOptionCustomDismissAction]];
	}
	[center setNotificationCategories:categories];
	return OK;
#endif
}

Signal Notifications::set_badge(int p_count) {
	if (p_count < 0) {
		return fail("invalid_argument", "Badge count must be non-negative.");
	}
	if (@available(iOS 16, macOS 13, tvOS 16, *)) {
		if (!is_available()) {
			return fail();
		}
		Ref<NotificationCall> call;
		call.instantiate();
		[center setBadgeCount:p_count withCompletionHandler:^(NSError *error) {
			call->finish(result_of(error));
		}];
		return call->signal();
	}
	return fail("unsupported", "Badge updates require iOS 16, iPadOS 16 or macOS 13.");
}
