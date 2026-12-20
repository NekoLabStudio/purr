#ifdef MACOS_ENABLED
#import "platform/macos/godot_application_delegate.h"
#import <objc/runtime.h>
#else
#import "drivers/apple_embedded/godot_app_delegate_apple_embedded.h"
#endif

#include "register_types.h"
#include "game_widgets.h"

static GameWidgets *widgets = nullptr;
static NSUserActivity *current = nil;
static id link_observer = nil;

#include "core/config/engine.h"
#include "core/object/class_db.h"
#include "core/os/os.h"

class AppLinks : public Object {
	GDCLASS(AppLinks, Object);
	PackedStringArray pending;

protected:
	static void _bind_methods() {
		ClassDB::bind_method(D_METHOD("take_pending"), &AppLinks::take_pending);
		ClassDB::bind_method(D_METHOD("begin_handoff", "type", "title", "link"), &AppLinks::begin_handoff);
		ClassDB::bind_method(D_METHOD("end_handoff"), &AppLinks::end_handoff);
		ClassDB::bind_method(D_METHOD("get_group_directory", "group"), &AppLinks::get_group_directory);
		ADD_SIGNAL(MethodInfo("links_available"));
	}

public:
	String get_group_directory(const String &p_group) const {
		NSString *name = [NSString stringWithUTF8String:p_group.utf8().get_data()];
		if (![[NSBundle.mainBundle objectForInfoDictionaryKey:@"PurrAppGroups"] containsObject:name]) {
			return String();
		}
		NSURL *directory = [NSFileManager.defaultManager containerURLForSecurityApplicationGroupIdentifier:name];
		return directory ? String::utf8(directory.path.UTF8String) : String();
	}

	Error begin_handoff(const String &p_type, const String &p_title, const String &p_link) {
		if (!NSThread.isMainThread) {
			return ERR_BUSY;
		}
		NSString *type = [NSString stringWithUTF8String:p_type.utf8().get_data()];
		if (![[NSBundle.mainBundle objectForInfoDictionaryKey:@"NSUserActivityTypes"] containsObject:type]) {
			return ERR_UNCONFIGURED;
		}
		NSURL *link = [NSURL URLWithString:[NSString stringWithUTF8String:p_link.utf8().get_data()]];
		if (p_title.is_empty() || !link.scheme.length || link.isFileURL || link.user || link.password || p_link.length() > 1024) {
			return ERR_INVALID_PARAMETER;
		}
		end_handoff();
		current = [[NSUserActivity alloc] initWithActivityType:type];
		current.title = [NSString stringWithUTF8String:p_title.utf8().get_data()];
		current.userInfo = @{ @"link": link.absoluteString };
		current.requiredUserInfoKeys = [NSSet setWithObject:@"link"];
		current.eligibleForHandoff = YES;
		[current becomeCurrent];
		return OK;
	}

	void end_handoff() {
		[current invalidate];
		current = nil;
	}

	void enqueue(const String &p_url) {
		if (!p_url.is_empty()) {
			pending.push_back(p_url);
			call_deferred(SNAME("emit_signal"), SNAME("links_available"));
		}
	}

	PackedStringArray take_pending() {
		PackedStringArray links = pending;
		pending.clear();
		return links;
	}
};

static AppLinks *links = nullptr;

// UIKit delivers scene events on the main thread. Keep Foundation objects
// until the engine has initialised its allocator and script singletons.
static NSMutableArray<NSString *> *early_links;
static bool stopped = false;

static void receive_link(NSURL *p_url) {
	if (stopped || !p_url.scheme.length || p_url.isFileURL) {
		return;
	}
	if (links) {
		links->enqueue(String::utf8(p_url.absoluteString.UTF8String));
	} else {
		if (!early_links) {
			early_links = [NSMutableArray new];
		}
		[early_links addObject:p_url.absoluteString];
	}
}

static BOOL receive_activity(NSUserActivity *activity) {
	if ([activity.activityType isEqualToString:NSUserActivityTypeBrowsingWeb]) {
		receive_link(activity.webpageURL);
		return activity.webpageURL != nil;
	}
	id link = activity.userInfo[@"link"];
	if ([[NSBundle.mainBundle objectForInfoDictionaryKey:@"NSUserActivityTypes"] containsObject:activity.activityType] && [link isKindOfClass:NSString.class]) {
		receive_link([NSURL URLWithString:link]);
		return YES;
	}
	return NO;
}

#ifdef MACOS_ENABLED
@interface PurrHandoffService : NSObject
@end
@implementation PurrHandoffService
+ (void)load {
	SEL selector = @selector(application:continueUserActivity:restorationHandler:);
	Method method = class_getInstanceMethod(self, selector);
	class_addMethod(GodotApplicationDelegate.class, selector, method_getImplementation(method), method_getTypeEncoding(method));
}

- (BOOL)application:(NSApplication *)app continueUserActivity:(NSUserActivity *)activity restorationHandler:(void (^)(NSArray *))handler {
	return receive_activity(activity);
}
@end
#else
@interface PurrLinkService : NSObject <UIApplicationDelegate, UIWindowSceneDelegate>
@end

@implementation PurrLinkService
- (void)scene:(UIScene *)scene openURLContexts:(NSSet<UIOpenURLContext *> *)contexts {
	for (UIOpenURLContext *context in contexts) {
		receive_link(context.URL);
	}
}

- (void)scene:(UIScene *)scene continueUserActivity:(NSUserActivity *)activity {
	receive_activity(activity);
}

- (void)scene:(UIScene *)scene willConnectToSession:(UISceneSession *)session options:(UISceneConnectionOptions *)options {
	[self scene:scene openURLContexts:options.URLContexts];
	for (NSUserActivity *activity in options.userActivities) {
		[self scene:scene continueUserActivity:activity];
	}
}
@end

// Delegate services must be registered before UIKit enumerates them at launch.
@interface GDTAppDelegate (PurrLinks)
@end
@implementation GDTAppDelegate (PurrLinks)
+ (void)load {
	[self addService:[PurrLinkService new]];
}
@end
#endif

void initialize_app_links_module(ModuleInitializationLevel p_level) {
	if (p_level != MODULE_INITIALIZATION_LEVEL_SCENE) {
		return;
	}
	GDREGISTER_INTERNAL_CLASS(GameWidgetCall);
	GDREGISTER_ABSTRACT_CLASS(GameWidgets);
	widgets = memnew(GameWidgets);
	Engine::get_singleton()->add_singleton(Engine::Singleton("GameWidgets", widgets));
	GDREGISTER_ABSTRACT_CLASS(AppLinks);
	links = memnew(AppLinks);
	Engine::get_singleton()->add_singleton(Engine::Singleton("AppLinks", links));
#ifdef MACOS_ENABLED
	// Godot's AppKit delegate forwards URLs to the launched instance.
	for (const String &arg : OS::get_singleton()->get_cmdline_args()) {
		if (arg.begins_with("--uri=")) {
			links->enqueue(arg.substr(6).unquote());
		}
	}
#endif
	stopped = false;
	void (^drain)(NSNotification *) = ^(NSNotification *) {
		if (links) {
			for (const String &url : GameWidgets::take_links()) {
				links->enqueue(url);
			}
		}
	};
	link_observer = [NSNotificationCenter.defaultCenter addObserverForName:@"PurrGameDestination" object:nil queue:NSOperationQueue.mainQueue usingBlock:drain];
	drain(nil);
	for (NSString *url in early_links) {
		links->enqueue(String::utf8(url.UTF8String));
	}
	early_links = nil;
}

void uninitialize_app_links_module(ModuleInitializationLevel p_level) {
	if (p_level == MODULE_INITIALIZATION_LEVEL_SCENE) {
		stopped = true;
		[NSNotificationCenter.defaultCenter removeObserver:link_observer];
		link_observer = nil;
		links->end_handoff();
		memdelete(widgets);
		widgets = nullptr;
		memdelete(links);
		links = nullptr;
	}
}
