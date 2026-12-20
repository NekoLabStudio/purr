#include "background_tasks.h"
#include "notifications.h"
#include "modules/purr/apple_bridge.h"

#include "core/config/engine.h"

#if !defined(MACOS_ENABLED)
#import "drivers/apple_embedded/godot_app_delegate_apple_embedded.h"
#import <BackgroundTasks/BackgroundTasks.h>
#endif

static BackgroundTasks *scheduler = nullptr;

#ifndef MACOS_ENABLED
namespace {

NSMutableDictionary<NSString *, BGTask *> *running = nil;
NSMutableDictionary<NSString *, NSNumber *> *registered = nil;

void launch(BGTask *p_task) {
	NSString *token = NSUUID.UUID.UUIDString;
	running[token] = p_task;
	p_task.expirationHandler = ^{
		dispatch_async(dispatch_get_main_queue(), ^{
			BGTask *active = running[token];
			if (!active) {
				return;
			}
			[running removeObjectForKey:token];
			[active setTaskCompletedWithSuccess:NO];
			if (scheduler) {
				scheduler->call_deferred(SNAME("emit_signal"), SNAME("expired"), String::utf8(token.UTF8String));
			}
		});
	};
	if (scheduler) {
		scheduler->call_deferred(SNAME("emit_signal"), SNAME("tasks_available"));
	}
}

} // namespace

@interface PurrTaskService : NSObject <UIApplicationDelegate, UIWindowSceneDelegate>
@end

@implementation PurrTaskService
- (BOOL)application:(UIApplication *)app willFinishLaunchingWithOptions:(NSDictionary *)options {
	if (registered) {
		return YES;
	}
	registered = [NSMutableDictionary new];
	running = [NSMutableDictionary new];
	for (NSString *key in @[ @"PurrRefreshTasks", @"PurrProcessingTasks" ]) {
		for (NSString *identifier in [NSBundle.mainBundle objectForInfoDictionaryKey:key]) {
			if (![identifier isKindOfClass:NSString.class] || !identifier.length || registered[identifier]) {
				continue;
			}
			if ([BGTaskScheduler.sharedScheduler registerForTaskWithIdentifier:identifier usingQueue:dispatch_get_main_queue() launchHandler:^(BGTask *task) {
						launch(task);
					}]) {
				registered[identifier] = @([key isEqualToString:@"PurrProcessingTasks"]);
			}
		}
	}
	return YES;
}
@end

@interface GDTAppDelegate (PurrBackgroundTasks)
@end
@implementation GDTAppDelegate (PurrBackgroundTasks)
+ (void)load {
	if ([NSBundle.mainBundle objectForInfoDictionaryKey:@"PurrRefreshTasks"] || [NSBundle.mainBundle objectForInfoDictionaryKey:@"PurrProcessingTasks"]) {
		[self addService:[PurrTaskService new]];
	}
}
@end
#endif

void BackgroundTasks::start() {
	GDREGISTER_ABSTRACT_CLASS(BackgroundTasks);
	scheduler = memnew(BackgroundTasks);
	Engine::get_singleton()->add_singleton(Engine::Singleton("BackgroundTasks", scheduler));
}

void BackgroundTasks::stop() {
#ifndef MACOS_ENABLED
	for (BGTask *task in running.allValues) {
		[task setTaskCompletedWithSuccess:NO];
	}
	[running removeAllObjects];
#endif
	memdelete(scheduler);
	scheduler = nullptr;
}

bool BackgroundTasks::is_available() const {
#ifdef MACOS_ENABLED
	return false;
#else
	return registered.count > 0;
#endif
}

PackedStringArray BackgroundTasks::get_registered() const {
	PackedStringArray ids;
#ifndef MACOS_ENABLED
	for (NSString *name in registered) {
		ids.push_back(String::utf8(name.UTF8String));
	}
#endif
	return ids;
}

Signal BackgroundTasks::schedule(const String &p_identifier, double p_delay, bool p_network, bool p_power) {
	Ref<NotificationCall> call;
	call.instantiate();
	Dictionary failed;
	failed["ok"] = false;
#ifdef MACOS_ENABLED
	failed["error"] = "unsupported";
	failed["message"] = "BGTaskScheduler is unavailable on macOS.";
#else
	NSString *name = [NSString stringWithUTF8String:p_identifier.utf8().get_data()];
	NSNumber *processing = registered[name];
	if (!processing) {
		failed["error"] = "unconfigured";
		failed["message"] = "Register this task in the export preset before scheduling it.";
	} else if (!Math::is_finite(p_delay) || p_delay < 0 || (!processing.boolValue && (p_network || p_power))) {
		failed["error"] = "invalid_argument";
		failed["message"] = "Use a non-negative delay. Only processing tasks can require power or network access.";
	} else {
		BGTaskRequest *request;
		if (processing.boolValue) {
			BGProcessingTaskRequest *work = [[BGProcessingTaskRequest alloc] initWithIdentifier:name];
			work.requiresExternalPower = p_power;
			work.requiresNetworkConnectivity = p_network;
			request = work;
		} else {
			request = [[BGAppRefreshTaskRequest alloc] initWithIdentifier:name];
		}
		if (p_delay > 0) {
			request.earliestBeginDate = [NSDate dateWithTimeIntervalSinceNow:p_delay];
		}
		dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{
			NSError *error = nil;
			BOOL accepted = [BGTaskScheduler.sharedScheduler submitTaskRequest:request error:&error];
			const String code = error.code == BGTaskSchedulerErrorCodeTooManyPendingTaskRequests ? "limit" : error.code == BGTaskSchedulerErrorCodeNotPermitted ? "denied" : "unavailable";
			Dictionary reply = AppleBridge::result(error, code);
			if (!accepted && !error) {
				reply["ok"] = false;
				reply["error"] = "failed";
				reply["message"] = "The system did not accept the task.";
			}
			call->finish(reply);
		});
		return call->signal();
	}
#endif
	call->finish(failed);
	return call->signal();
}

Error BackgroundTasks::cancel(const String &p_identifier) {
#ifdef MACOS_ENABLED
	return ERR_UNAVAILABLE;
#else
	NSString *name = [NSString stringWithUTF8String:p_identifier.utf8().get_data()];
	if (!registered[name]) {
		return ERR_UNCONFIGURED;
	}
	[BGTaskScheduler.sharedScheduler cancelTaskRequestWithIdentifier:name];
	return OK;
#endif
}

Array BackgroundTasks::get_running() const {
	Array tasks;
#ifndef MACOS_ENABLED
	ERR_FAIL_COND_V(!NSThread.isMainThread, tasks);
	for (NSString *token in running) {
		Dictionary task;
		task["token"] = String::utf8(token.UTF8String);
		task["id"] = String::utf8(running[token].identifier.UTF8String);
		tasks.push_back(task);
	}
#endif
	return tasks;
}

Error BackgroundTasks::complete(const String &p_token, bool p_success) {
#ifdef MACOS_ENABLED
	return ERR_UNAVAILABLE;
#else
	if (!NSThread.isMainThread) {
		return ERR_BUSY;
	}
	NSString *token = [NSString stringWithUTF8String:p_token.utf8().get_data()];
	BGTask *task = running[token];
	if (!task) {
		return ERR_DOES_NOT_EXIST;
	}
	[running removeObjectForKey:token];
	[task setTaskCompletedWithSuccess:p_success];
	return OK;
#endif
}

void BackgroundTasks::_bind_methods() {
	ClassDB::bind_method(D_METHOD("is_available"), &BackgroundTasks::is_available);
	ClassDB::bind_method(D_METHOD("get_registered"), &BackgroundTasks::get_registered);
	ClassDB::bind_method(D_METHOD("schedule", "id", "delay", "network", "power"), &BackgroundTasks::schedule, DEFVAL(0.0), DEFVAL(false), DEFVAL(false));
	ClassDB::bind_method(D_METHOD("cancel", "id"), &BackgroundTasks::cancel);
	ClassDB::bind_method(D_METHOD("get_running"), &BackgroundTasks::get_running);
	ClassDB::bind_method(D_METHOD("complete", "token", "success"), &BackgroundTasks::complete);
	ADD_SIGNAL(MethodInfo("tasks_available"));
	ADD_SIGNAL(MethodInfo("expired", PropertyInfo(Variant::STRING, "token")));
}
