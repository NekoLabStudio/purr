#import <Foundation/Foundation.h>
#import "purr_share_play-Swift.gen.h"
#if defined(MACOS_ENABLED)
#import <Security/Security.h>
#endif

#include "register_types.h"

#include "core/config/engine.h"
#include "core/config/project_settings.h"
#include "core/object/callable_mp.h"
#include "core/object/class_db.h"
#include "core/object/ref_counted.h"
#include "modules/purr/apple_bridge.h"

namespace {
String text(NSString *p_value) {
	return p_value ? String::utf8(p_value.UTF8String) : String();
}

PackedStringArray strings(NSArray<NSString *> *p_values) {
	PackedStringArray items;
	for (NSString *value in p_values) {
		items.push_back(text(value));
	}
	return items;
}

Dictionary result(const String &p_error, const String &p_message) {
	Dictionary reply;
	reply["ok"] = p_error.is_empty();
	if (!p_error.is_empty()) {
		reply["error"] = p_error;
		reply["message"] = p_message;
	}
	return reply;
}

bool entitled() {
#if defined(MACOS_ENABLED)
	SecTaskRef task = SecTaskCreateFromSelf(kCFAllocatorDefault);
	if (!task) {
		return false;
	}
	CFTypeRef value = SecTaskCopyValueForEntitlement(task, CFSTR("com.apple.developer.group-session"), nullptr);
	CFRelease(task);
	const bool granted = value && CFEqual(value, kCFBooleanTrue);
	if (value) {
		CFRelease(value);
	}
	return granted;
#else
	return true;
#endif
}
} // namespace

class SharePlayCall : public RefCounted {
	GDCLASS(SharePlayCall, RefCounted);

protected:
	static void _bind_methods() {
		ADD_SIGNAL(MethodInfo("completed", PropertyInfo(Variant::DICTIONARY, "result")));
	}
};

class SharePlay : public Object {
	GDCLASS(SharePlay, Object);
	bool started = false;
	uint64_t generation = 0;
	HashSet<Ref<SharePlayCall>> pending;

	using Completion = void (^)(NSString *, NSString *, NSError *);

	void complete(const Ref<SharePlayCall> &p_call, const Dictionary &p_result) {
		if (pending.erase(p_call)) {
			p_call->emit_signal(SNAME("completed"), p_result);
		}
	}

	Completion completion(Ref<SharePlayCall> p_call) {
		pending.insert(p_call);
		const Callable callback = callable_mp(this, &SharePlay::complete);
		return ^(NSString *code, NSString *message, NSError *native) {
			callback.call_deferred(p_call, native ? AppleBridge::result(native, text(code)) : result(text(code), text(message)));
		};
	}

	void event(uint64_t p_generation, const String &p_name, const String &p_id, const PackedStringArray &p_values, const PackedByteArray &p_data) {
		if (!started || generation != p_generation) {
			return;
		}
		if (p_name == "eligibility") {
			emit_signal(SNAME("eligibility_changed"), p_id == "yes");
		} else if (p_name == "ended") {
			emit_signal(SNAME("session_ended"), p_id, p_values.is_empty() ? String() : p_values[0]);
		} else if (String(get_session().get("id", "")) == p_id) {
			if (p_name == "message" && !p_values.is_empty()) {
				emit_signal(SNAME("message_received"), p_values[0], p_data);
			} else if (p_name == "participants") {
				emit_signal(SNAME("participants_changed"), p_values);
			} else if (p_name == "waiting") {
				emit_signal(SNAME("session_available"));
			} else if (p_name == "joined") {
				emit_signal(SNAME("session_joined"));
			}
		}
	}

protected:
	static void _bind_methods() {
		ClassDB::bind_method(D_METHOD("is_available"), &SharePlay::is_available);
		ClassDB::bind_method(D_METHOD("is_eligible"), &SharePlay::is_eligible);
		ClassDB::bind_method(D_METHOD("start"), &SharePlay::start);
		ClassDB::bind_method(D_METHOD("stop"), &SharePlay::stop);
		ClassDB::bind_method(D_METHOD("get_session"), &SharePlay::get_session);
		ClassDB::bind_method(D_METHOD("activate", "activity_id", "title"), &SharePlay::activate);
		ClassDB::bind_method(D_METHOD("join"), &SharePlay::join);
		ClassDB::bind_method(D_METHOD("leave", "everyone"), &SharePlay::leave, DEFVAL(false));
		ClassDB::bind_method(D_METHOD("send_message", "data", "participant"), &SharePlay::send_message, DEFVAL(String()));
		ADD_SIGNAL(MethodInfo("eligibility_changed", PropertyInfo(Variant::BOOL, "eligible")));
		ADD_SIGNAL(MethodInfo("session_available"));
		ADD_SIGNAL(MethodInfo("session_joined"));
		ADD_SIGNAL(MethodInfo("participants_changed", PropertyInfo(Variant::PACKED_STRING_ARRAY, "participants")));
		ADD_SIGNAL(MethodInfo("message_received", PropertyInfo(Variant::STRING, "participant"), PropertyInfo(Variant::PACKED_BYTE_ARRAY, "data")));
		ADD_SIGNAL(MethodInfo("session_ended", PropertyInfo(Variant::STRING, "session_id"), PropertyInfo(Variant::STRING, "reason")));
	}

public:
	bool is_available() const {
		if (@available(macOS 12.0, iOS 15.0, tvOS 15.0, visionOS 1.0, *)) {
			return bool(GLOBAL_GET("share_play/enabled")) && entitled();
		}
		return false;
	}

	bool is_eligible() const {
		if (@available(macOS 12.0, iOS 15.0, tvOS 15.0, visionOS 1.0, *)) {
			return started && NSThread.isMainThread && [PurrSharePlay eligible];
		}
		return false;
	}

	Error start() {
		if (started) {
			return ERR_ALREADY_IN_USE;
		}
		if (!bool(GLOBAL_GET("share_play/enabled"))) {
			return ERR_UNCONFIGURED;
		}
		if (!NSThread.isMainThread || !entitled()) {
			return ERR_UNAVAILABLE;
		}
		if (@available(macOS 12.0, iOS 15.0, tvOS 15.0, visionOS 1.0, *)) {
			started = true;
			const uint64_t current = ++generation;
			const Callable callback = callable_mp(this, &SharePlay::event);
			[PurrSharePlay start:^(NSString *name, NSString *identifier, NSArray<NSString *> *values, NSData *data) {
				callback.call_deferred(current, text(name), text(identifier), strings(values), AppleBridge::bytes(data));
			}];
			return OK;
		}
		return ERR_UNAVAILABLE;
	}

	void stop() {
		if (started) {
			ERR_FAIL_COND(!NSThread.isMainThread);
			started = false;
			generation++;
			if (@available(macOS 12.0, iOS 15.0, tvOS 15.0, visionOS 1.0, *)) {
				[PurrSharePlay stop];
			}
			for (const Ref<SharePlayCall> &call : pending) {
				callable_mp(this, &SharePlay::complete).call_deferred(call, result("cancelled", "SharePlay stopped."));
			}
		}
	}

	Dictionary get_session() const {
		Dictionary session;
		if (@available(macOS 12.0, iOS 15.0, tvOS 15.0, visionOS 1.0, *)) {
			if (started && NSThread.isMainThread) {
				NSDictionary *details = [PurrSharePlay details];
				if (details.count) {
					session["id"] = text(details[@"id"]);
					session["activity"] = text(details[@"activity"]);
					session["title"] = text(details[@"title"]);
					session["local"] = text(details[@"local"]);
					session["joined"] = bool([details[@"joined"] boolValue]);
					session["participants"] = strings(details[@"participants"]);
				}
			}
		}
		return session;
	}

	Signal activate(const String &p_activity_id, const String &p_title) {
		Ref<SharePlayCall> call;
		call.instantiate();
		Completion done = completion(call);
		if (!started || !NSThread.isMainThread) {
			done(@"unavailable", @"Start SharePlay on the main thread first.", nil);
		} else if (p_activity_id.strip_edges().is_empty() || p_title.strip_edges().is_empty()) {
			done(@"invalid_request", @"Provide an activity identifier and display title.", nil);
		} else if (@available(macOS 12.0, iOS 15.0, tvOS 15.0, visionOS 1.0, *)) {
			[PurrSharePlay activate:@(p_activity_id.utf8().get_data()) title:@(p_title.utf8().get_data()) done:done];
		} else {
			done(@"unavailable", @"SharePlay requires a newer OS.", nil);
		}
		return Signal(call.ptr(), SNAME("completed"));
	}

	Error join() {
		if (@available(macOS 12.0, iOS 15.0, tvOS 15.0, visionOS 1.0, *)) {
			if (started && NSThread.isMainThread) {
				return [PurrSharePlay join] ? OK : ERR_DOES_NOT_EXIST;
			}
		}
		return ERR_UNAVAILABLE;
	}

	Error leave(bool p_everyone) {
		if (@available(macOS 12.0, iOS 15.0, tvOS 15.0, visionOS 1.0, *)) {
			if (started && NSThread.isMainThread) {
				return [PurrSharePlay leave:p_everyone] ? OK : ERR_DOES_NOT_EXIST;
			}
		}
		return ERR_UNAVAILABLE;
	}

	Signal send_message(const PackedByteArray &p_data, const String &p_participant) {
		Ref<SharePlayCall> call;
		call.instantiate();
		Completion done = completion(call);
		if (!started || !NSThread.isMainThread) {
			done(@"unavailable", @"Start SharePlay on the main thread first.", nil);
		} else if (@available(macOS 12.0, iOS 15.0, tvOS 15.0, visionOS 1.0, *)) {
			[PurrSharePlay send:AppleBridge::data(p_data) recipient:@(p_participant.utf8().get_data()) done:done];
		} else {
			done(@"unavailable", @"SharePlay requires a newer OS.", nil);
		}
		return Signal(call.ptr(), SNAME("completed"));
	}
};

static SharePlay *share_play = nullptr;

void initialize_share_play_module(ModuleInitializationLevel p_level) {
	if (p_level == MODULE_INITIALIZATION_LEVEL_SCENE) {
		GLOBAL_DEF_BASIC("share_play/enabled", false);
		GDREGISTER_INTERNAL_CLASS(SharePlayCall);
		GDREGISTER_ABSTRACT_CLASS(SharePlay);
		share_play = memnew(SharePlay);
		Engine::get_singleton()->add_singleton(Engine::Singleton("SharePlay", share_play));
	}
}

void uninitialize_share_play_module(ModuleInitializationLevel p_level) {
	if (p_level == MODULE_INITIALIZATION_LEVEL_SCENE) {
		share_play->stop();
		memdelete(share_play);
		share_play = nullptr;
	}
}
