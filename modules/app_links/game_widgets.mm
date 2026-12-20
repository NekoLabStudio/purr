#include "game_widgets.h"
#include "core/object/callable_mp.h"

#include "modules/purr/apple_bridge.h"

// The optional target is compiled by Xcode after the engine template is built.
// Bind only to our generated bridge. This keeps older exports usable.
@interface PurrGameSurfaceBridge : NSObject
+ (NSArray<NSString *> *)takeLinks;
+ (void)reload;
+ (BOOL)enabled;
+ (NSArray<NSDictionary *> *)activities;
+ (void)perform:(NSDictionary *)input reply:(void (^)(NSDictionary *))reply;
@end

namespace {

Class bridge() {
	return NSThread.isMainThread ? NSClassFromString(@"PurrGameSurfaceBridge") : nil;
}

NSURL *status_file() {
	NSString *group = [NSBundle.mainBundle objectForInfoDictionaryKey:@"PurrWidgetGroup"];
	if (!group.length || !bridge()) {
		return nil;
	}
	return [[NSFileManager.defaultManager containerURLForSecurityApplicationGroupIdentifier:group] URLByAppendingPathComponent:@"game-status.json"];
}

NSString *native(const String &p_text) {
	return [NSString stringWithUTF8String:p_text.utf8().get_data()];
}

bool valid_link(const String &p_link) {
	NSURL *link = [NSURL URLWithString:native(p_link)];
	return p_link.length() <= 1024 && link.scheme.length && !link.fileURL && !link.user && !link.password;
}

void finish(const Ref<GameWidgetCall> &p_call, const Dictionary &p_reply) {
	p_call->emit_signal(SNAME("completed"), p_reply);
}

} // namespace

bool GameWidgets::is_available() const {
	return status_file() != nil;
}

bool GameWidgets::are_activities_enabled() const {
	return [bridge() enabled];
}

PackedStringArray GameWidgets::take_links() {
	PackedStringArray urls;
	for (NSString *link in [bridge() takeLinks]) {
		urls.push_back(String::utf8(link.UTF8String));
	}
	return urls;
}

Array GameWidgets::get_activities() const {
	Array activities;
	for (NSDictionary *item in [bridge() activities]) {
		Dictionary activity;
		for (NSString *key in @[ @"id", @"title", @"link", @"detail", @"state" ]) {
			activity[String::utf8(key.UTF8String)] = String::utf8([item[key] UTF8String]);
		}
		activity["progress"] = [item[@"progress"] doubleValue];
		activity["push_token"] = AppleBridge::bytes(item[@"push_token"]);
		activities.push_back(activity);
	}
	return activities;
}

Error GameWidgets::publish(const Array &p_entries) {
	if (p_entries.size() > 32) {
		return ERR_PARAMETER_RANGE_ERROR;
	}
	NSMutableArray *items = [NSMutableArray new];
	HashSet<String> seen;
	for (const Variant &entry : p_entries) {
		if (entry.get_type() != Variant::DICTIONARY) {
			return ERR_INVALID_PARAMETER;
		}
		const Dictionary data = entry;
		const String title = data.get("title", "");
		const String detail = data.get("detail", "");
		const String link = data.get("link", "");
		if (!valid_link(link) || seen.has(link) || title.is_empty() || title.length() > 128 || detail.length() > 512) {
			return ERR_INVALID_PARAMETER;
		}
		seen.insert(link);
		[items addObject:@{ @"title": native(title), @"detail": native(detail), @"link": native(link) }];
	}
	NSURL *file = status_file();
	if (!file) {
		return ERR_UNAVAILABLE;
	}
	NSData *data = [NSJSONSerialization dataWithJSONObject:items options:0 error:nil];
	if (![data writeToURL:file options:NSDataWritingAtomic error:nil]) {
		return ERR_FILE_CANT_WRITE;
	}
	[bridge() reload];
	return OK;
}

Signal GameWidgets::perform(const String &p_id, const String &p_title, const String &p_detail, double p_progress, const String &p_link, bool p_remote, bool p_start, bool p_end) {
	Ref<GameWidgetCall> call;
	call.instantiate();
	Signal signal(call.ptr(), SNAME("completed"));
	auto callback = ^(NSDictionary *answer) {
		Dictionary result;
		result["ok"] = answer[@"id"] != nil;
		if (answer[@"id"]) {
			result["id"] = String::utf8([answer[@"id"] UTF8String]);
		} else {
			result["error"] = String::utf8([answer[@"error"] UTF8String]);
			result["message"] = String::utf8([(answer[@"message"] ?: @"The Live Activity request could not be completed.") UTF8String]);
		}
		callable_mp_static(&finish).call_deferred(call, result);
	};
	if (!Math::is_finite(p_progress) || p_progress < 0 || p_progress > 1 || p_detail.length() > 512 || (p_start ? p_title.is_empty() || p_title.length() > 128 || !valid_link(p_link) : p_id.is_empty())) {
		callback(@{ @"error": @"invalid_argument", @"message": @"Check the activity ID, title, link, detail and progress between zero and one." });
	} else if (!is_available()) {
		callback(@{ @"error": @"unavailable", @"message": @"Export an iOS game with Widget Group and a shared provisioning profile." });
	} else {
		NSMutableDictionary *input = [@{ @"title": native(p_title), @"detail": native(p_detail), @"progress": @(p_progress), @"link": native(p_link), @"remote": @(p_remote), @"end": @(p_end) } mutableCopy];
		if (!p_start) {
			input[@"id"] = native(p_id);
		}
		[bridge() perform:input reply:callback];
	}
	return signal;
}

Signal GameWidgets::start_activity(const String &p_title, const String &p_detail, double p_progress, const String &p_link, bool p_remote) {
	return perform("", p_title, p_detail, p_progress, p_link, p_remote, true, false);
}

Signal GameWidgets::update_activity(const String &p_id, const String &p_detail, double p_progress, bool p_end) {
	return perform(p_id, "", p_detail, p_progress, "", false, false, p_end);
}

void GameWidgets::_bind_methods() {
	ClassDB::bind_method(D_METHOD("is_available"), &GameWidgets::is_available);
	ClassDB::bind_method(D_METHOD("are_activities_enabled"), &GameWidgets::are_activities_enabled);
	ClassDB::bind_method(D_METHOD("get_activities"), &GameWidgets::get_activities);
	ClassDB::bind_method(D_METHOD("publish", "entries"), &GameWidgets::publish);
	ClassDB::bind_method(D_METHOD("start_activity", "title", "detail", "progress", "link", "remote"), &GameWidgets::start_activity, DEFVAL(false));
	ClassDB::bind_method(D_METHOD("update_activity", "id", "detail", "progress", "end"), &GameWidgets::update_activity, DEFVAL(false));
}
