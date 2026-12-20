#import <Foundation/Foundation.h>

#include "register_types.h"
#include "core/config/engine.h"
#include "core/config/project_settings.h"
#include "core/object/callable_mp.h"
#include "core/object/class_db.h"
#include "core/object/ref_counted.h"
#include "core/os/os.h"
#include "modules/purr/apple_bridge.h"

class AppleTransferCall : public RefCounted {
	GDCLASS(AppleTransferCall, RefCounted);

protected:
	static void _bind_methods() {
		ADD_SIGNAL(MethodInfo("completed", PropertyInfo(Variant::DICTIONARY, "result")));
	}

public:
	static void deliver(const Dictionary &p_result, const Ref<AppleTransferCall> &p_call) {
		p_call->emit_signal(SNAME("completed"), p_result);
	}
};

class BackgroundTransfers : public Object {
	GDCLASS(BackgroundTransfers, Object);

protected:
	static void _bind_methods();

public:
	BackgroundTransfers();
	~BackgroundTransfers() override;
	bool is_available() const;
	Dictionary download(const String &p_url, bool p_allow_cellular = true);
	Dictionary upload(const String &p_url, const String &p_path, bool p_allow_cellular = true);
	Signal get_active();
	Signal cancel(const String &p_id);
	Signal get_completed();
	Error acknowledge(const String &p_id);
};

namespace {

BackgroundTransfers *transfers = nullptr;
NSURLSession *session;
NSString *const folder = @"background_transfers";

NSString *native(const String &p_string) {
	return [NSString stringWithUTF8String:p_string.utf8().get_data()];
}

String text_of(NSString *p_value) {
	return p_value ? String::utf8(p_value.UTF8String) : String();
}

Dictionary failure(const String &p_code, const String &p_message) {
	Dictionary result;
	result["ok"] = false;
	result["error"] = p_code;
	result["message"] = p_message;
	return result;
}

bool valid_id(NSString *p_id) {
	return [p_id isKindOfClass:NSString.class] && [[[NSUUID alloc] initWithUUIDString:p_id].UUIDString isEqualToString:p_id];
}

NSURL *directory() {
	NSString *root = native(OS::get_singleton()->get_user_data_dir()).stringByResolvingSymlinksInPath;
	if (!root.isAbsolutePath) {
		return nil;
	}
	NSString *path = [root stringByAppendingPathComponent:folder];
	if ([NSFileManager.defaultManager destinationOfSymbolicLinkAtPath:path error:nil]) {
		return nil;
	}
	return [NSURL fileURLWithPath:path isDirectory:YES];
}

Dictionary receipt(NSDictionary *p_data) {
	NSString *identifier = p_data[@"id"];
	Dictionary entry;
	entry["id"] = text_of(identifier);
	entry["upload"] = [p_data[@"upload"] boolValue] != NO;
	entry["http_status"] = [p_data[@"status"] intValue];
	entry["ok"] = p_data[@"error"] == nil;
	if (p_data[@"error"]) {
		entry["error"] = text_of(p_data[@"error"]);
		entry["message"] = text_of(p_data[@"message"]);
		entry["native_code"] = (int64_t)[p_data[@"code"] integerValue];
	} else if (![p_data[@"upload"] boolValue]) {
		entry["path"] = "user://background_transfers/" + text_of(identifier) + ".download";
	}
	return entry;
}

} // namespace

// A serial native queue moves temporary files and persists completion receipts
// even when the scene tree is suspended. Never persist request URLs or headers.
@interface PurrTransferDelegate : NSObject <NSURLSessionDownloadDelegate>
@property(nonatomic, strong) NSURL *directory;
@end

@implementation PurrTransferDelegate

- (void)URLSession:(NSURLSession *)sender downloadTask:(NSURLSessionDownloadTask *)task didFinishDownloadingToURL:(NSURL *)temporary {
	if (!valid_id(task.taskDescription)) {
		return;
	}
	NSInteger status = [task.response isKindOfClass:NSHTTPURLResponse.class] ? ((NSHTTPURLResponse *)task.response).statusCode : 0;
	if (status >= 200 && status < 300 && status != 206) {
		NSURL *target = [self.directory URLByAppendingPathComponent:[task.taskDescription stringByAppendingPathExtension:@"download"]];
		[NSFileManager.defaultManager moveItemAtURL:temporary toURL:target error:nil];
	}
}

- (void)URLSession:(NSURLSession *)sender task:(NSURLSessionTask *)task didCompleteWithError:(NSError *)error {
	NSString *identifier = task.taskDescription;
	if (!valid_id(identifier)) {
		return;
	}
	BOOL upload = [task isKindOfClass:NSURLSessionUploadTask.class];
	NSInteger status = [task.response isKindOfClass:NSHTTPURLResponse.class] ? ((NSHTTPURLResponse *)task.response).statusCode : 0;
	NSMutableDictionary *entry = [@{ @"id": identifier, @"upload": @(upload), @"status": @(status) } mutableCopy];
	if (error) {
		entry[@"code"] = @(error.code);
		entry[@"error"] = error.code == NSURLErrorCancelled ? @"cancelled" : error.code == NSURLErrorTimedOut ? @"timeout" : @"network";
		entry[@"message"] = @"The transfer stopped before completion.";
	} else if (status < 200 || status >= 300 || (!upload && status == 206)) {
		entry[@"error"] = @"http_error";
		entry[@"message"] = @"The server did not return a complete success response.";
	} else if (!upload && ![NSFileManager.defaultManager fileExistsAtPath:[self.directory URLByAppendingPathComponent:[identifier stringByAppendingPathExtension:@"download"]].path]) {
		entry[@"error"] = @"storage";
		entry[@"message"] = @"The download could not be saved.";
	}
	NSURL *record = [self.directory URLByAppendingPathComponent:[identifier stringByAppendingPathExtension:@"plist"]];
	entry[@"persisted"] = @YES;
	if (![entry writeToURL:record error:nil]) {
		entry[@"persisted"] = @NO;
	}
	__weak PurrTransferDelegate *weak_delegate = self;
	dispatch_async(dispatch_get_main_queue(), ^{
		if (transfers && session && weak_delegate == session.delegate) {
			Dictionary result = receipt(entry);
			result["persisted"] = [entry[@"persisted"] boolValue] != NO;
			transfers->call_deferred(SNAME("emit_signal"), SNAME("completed"), result);
		}
	});
}

@end

namespace {

bool connect_session() {
	if (session) {
		return true;
	}
	NSURL *root = directory();
	if (!root || ![NSFileManager.defaultManager createDirectoryAtURL:root withIntermediateDirectories:YES attributes:nil error:nil]) {
		return false;
	}
	NSString *identifier = [NSBundle.mainBundle.bundleIdentifier stringByAppendingString:@".purr.file-transfers"];
	NSURLSessionConfiguration *configuration = [NSURLSessionConfiguration backgroundSessionConfigurationWithIdentifier:identifier];
	// Godot immediately calls the launch completion after forwarding to services.
	// Reconnect on ordinary launch instead of promising a background wake.
	configuration.sessionSendsLaunchEvents = NO;
	configuration.HTTPShouldSetCookies = NO;
	configuration.HTTPCookieStorage = nil;
	configuration.URLCredentialStorage = nil;
	PurrTransferDelegate *delegate = [PurrTransferDelegate new];
	delegate.directory = root;
	NSOperationQueue *queue = [NSOperationQueue new];
	queue.maxConcurrentOperationCount = 1;
	session = [NSURLSession sessionWithConfiguration:configuration delegate:delegate delegateQueue:queue];
	return session != nil;
}

Dictionary enqueue(const String &p_url, const String &p_path, bool p_cellular) {
	NSURLComponents *parts = [NSURLComponents componentsWithString:native(p_url) ?: @""];
	if (![parts.scheme.lowercaseString isEqualToString:@"https"] || !parts.host.length || parts.user || parts.password || parts.fragment || !parts.URL) {
		return failure("invalid_url", "Supply an HTTPS URL without user information or a fragment.");
	}
	if (!transfers->is_available()) {
		return failure("unavailable", "Background transfers require an exported app with a bundle identifier on the main thread.");
	}
	NSURL *source = nil;
	if (!p_path.is_empty()) {
		const String relative = p_path.trim_prefix("user://");
		if (!p_path.begins_with("user://") || relative.is_empty() || relative.is_absolute_path() || relative.simplify_path() != relative || relative.split("/").has("..")) {
			return failure("invalid_path", "Upload a regular file below user://.");
		}
		NSString *root = native(OS::get_singleton()->get_user_data_dir()).stringByResolvingSymlinksInPath;
		NSString *path = [root stringByAppendingPathComponent:native(relative)];
		if (![path isEqualToString:path.stringByResolvingSymlinksInPath] || ![[NSFileManager.defaultManager attributesOfItemAtPath:path error:nil].fileType isEqualToString:NSFileTypeRegular]) {
			return failure("invalid_path", "The upload file is missing or includes a symbolic link.");
		}
		source = [NSURL fileURLWithPath:path];
	}
	if (!connect_session()) {
		return failure("storage", "Could not prepare the transfer directory.");
	}
	NSMutableURLRequest *request = [NSMutableURLRequest requestWithURL:parts.URL];
	request.allowsCellularAccess = p_cellular;
	request.HTTPMethod = source ? @"PUT" : @"GET";
	NSURLSessionTask *task;
	if (source) {
		task = [session uploadTaskWithRequest:request fromFile:source];
	} else {
		task = [session downloadTaskWithRequest:request];
	}
	if (!task) {
		return failure("failed", "The system could not create a transfer task.");
	}
	NSString *identifier = NSUUID.UUID.UUIDString;
	task.taskDescription = identifier;
	[task resume];
	Dictionary result;
	result["ok"] = true;
	result["id"] = text_of(identifier);
	return result;
}

Signal tasks(String p_cancel) {
	Ref<AppleTransferCall> call;
	call.instantiate();
	const Callable done = callable_mp_static(&AppleTransferCall::deliver).bind(call);
	if (!p_cancel.is_empty() && !valid_id(native(p_cancel))) {
		done.call_deferred(failure("invalid_id", "Supply the ID returned when starting a transfer."));
	} else if (!transfers->is_available()) {
		done.call_deferred(failure("unavailable", "Background transfers require an exported app."));
	} else if (!connect_session()) {
		done.call_deferred(failure("storage", "Could not connect to the background session."));
	} else {
		[session getAllTasksWithCompletionHandler:^(NSArray<NSURLSessionTask *> *all) {
			Array active;
			Dictionary result;
			for (NSURLSessionTask *task in all) {
				String identifier = text_of(task.taskDescription);
				if (!p_cancel.is_empty()) {
					if (identifier == p_cancel) {
						[task cancel];
						result["ok"] = true;
						done.call_deferred(result);
						return;
					}
					continue;
				}
				Dictionary info;
				info["id"] = identifier;
				const bool upload = [task isKindOfClass:NSURLSessionUploadTask.class];
				info["upload"] = upload;
				info["bytes"] = (int64_t)(upload ? task.countOfBytesSent : task.countOfBytesReceived);
				info["total"] = (int64_t)(upload ? task.countOfBytesExpectedToSend : task.countOfBytesExpectedToReceive);
				active.push_back(info);
			}
			if (!p_cancel.is_empty()) {
				done.call_deferred(failure("not_found", "There is no active transfer with this ID."));
				return;
			}
			result["ok"] = true;
			result["tasks"] = active;
			done.call_deferred(result);
		}];
	}
	return Signal(call.ptr(), SNAME("completed"));
}

} // namespace

BackgroundTransfers::BackgroundTransfers() {
	transfers = this;
	if (is_available() && [NSFileManager.defaultManager fileExistsAtPath:directory().path]) {
		connect_session();
	}
}

BackgroundTransfers::~BackgroundTransfers() {
	transfers = nullptr;
	[session finishTasksAndInvalidate];
	session = nil;
}

bool BackgroundTransfers::is_available() const {
	return NSThread.isMainThread && NSBundle.mainBundle.bundleIdentifier.length && !OS::get_singleton()->has_feature("editor");
}

Dictionary BackgroundTransfers::download(const String &p_url, bool p_allow_cellular) {
	return enqueue(p_url, String(), p_allow_cellular);
}

Dictionary BackgroundTransfers::upload(const String &p_url, const String &p_path, bool p_allow_cellular) {
	if (p_path.is_empty()) {
		return failure("invalid_path", "Supply a non-empty upload path.");
	}
	return enqueue(p_url, p_path, p_allow_cellular);
}

Signal BackgroundTransfers::get_active() {
	return tasks(String());
}

Signal BackgroundTransfers::cancel(const String &p_id) {
	return tasks(p_id.is_empty() ? "invalid" : p_id);
}

static Dictionary read_receipts(NSURL *root) {
	Array records;
	if (!root) {
		return failure("storage", "Cannot access the transfer directory.");
	}
	NSFileManager *files = NSFileManager.defaultManager;
	if ([files fileExistsAtPath:root.path]) {
		NSArray<NSURL *> *entries = [files contentsOfDirectoryAtURL:root includingPropertiesForKeys:nil options:0 error:nil];
		if (!entries) {
			return failure("storage", "Cannot read the transfer directory.");
		}
		for (NSURL *url in entries) {
			if (![url.pathExtension isEqualToString:@"plist"]) {
				continue;
			}
			NSDictionary *data = [NSDictionary dictionaryWithContentsOfURL:url error:nil];
			if (!valid_id(data[@"id"]) || ![data[@"id"] isEqualToString:url.lastPathComponent.stringByDeletingPathExtension] ||
					![data[@"upload"] isKindOfClass:NSNumber.class] || ![data[@"status"] isKindOfClass:NSNumber.class] ||
					(data[@"error"] && (![data[@"error"] isKindOfClass:NSString.class] || ![data[@"message"] isKindOfClass:NSString.class])) ||
					(data[@"code"] && ![data[@"code"] isKindOfClass:NSNumber.class])) {
				return failure("storage", "A transfer receipt cannot be read.");
			}
			Dictionary entry = receipt(data);
			if (entry.has("path") && ![files fileExistsAtPath:[url.URLByDeletingPathExtension URLByAppendingPathExtension:@"download"].path]) {
				entry["ok"] = false;
				entry["error"] = "missing";
				entry["message"] = "The downloaded file is missing or was evicted.";
			}
			entry["persisted"] = true;
			records.push_back(entry);
		}
	}
	Dictionary result;
	result["ok"] = true;
	result["transfers"] = records;
	return result;
}

Signal BackgroundTransfers::get_completed() {
	Ref<AppleTransferCall> call;
	call.instantiate();
	const Callable done = callable_mp_static(&AppleTransferCall::deliver).bind(call);
	if (!is_available()) {
		done.call_deferred(failure("unavailable", "Background transfers require an exported app."));
	} else {
		NSURL *root = directory();
		dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{
			done.call_deferred(read_receipts(root));
		});
	}
	return Signal(call.ptr(), SNAME("completed"));
}

Error BackgroundTransfers::acknowledge(const String &p_id) {
	NSString *identifier = native(p_id);
	if (!valid_id(identifier)) {
		return ERR_INVALID_PARAMETER;
	}
	if (!is_available() || !directory()) {
		return ERR_UNAVAILABLE;
	}
	NSURL *url = [directory() URLByAppendingPathComponent:[identifier stringByAppendingPathExtension:@"plist"]];
	if (![NSFileManager.defaultManager fileExistsAtPath:url.path]) {
		return ERR_DOES_NOT_EXIST;
	}
	return [NSFileManager.defaultManager removeItemAtURL:url error:nil] ? OK : ERR_FILE_CANT_WRITE;
}

void BackgroundTransfers::_bind_methods() {
	ClassDB::bind_method(D_METHOD("is_available"), &BackgroundTransfers::is_available);
	ClassDB::bind_method(D_METHOD("download", "url", "allow_cellular"), &BackgroundTransfers::download, DEFVAL(true));
	ClassDB::bind_method(D_METHOD("upload", "url", "path", "allow_cellular"), &BackgroundTransfers::upload, DEFVAL(true));
	ClassDB::bind_method(D_METHOD("get_active"), &BackgroundTransfers::get_active);
	ClassDB::bind_method(D_METHOD("cancel", "id"), &BackgroundTransfers::cancel);
	ClassDB::bind_method(D_METHOD("get_completed"), &BackgroundTransfers::get_completed);
	ClassDB::bind_method(D_METHOD("acknowledge", "id"), &BackgroundTransfers::acknowledge);
	ADD_SIGNAL(MethodInfo("completed", PropertyInfo(Variant::DICTIONARY, "result")));
}

void initialize_apple_transfers_module(ModuleInitializationLevel p_level) {
	if (p_level == MODULE_INITIALIZATION_LEVEL_SCENE) {
		GDREGISTER_INTERNAL_CLASS(AppleTransferCall);
		GDREGISTER_ABSTRACT_CLASS(BackgroundTransfers);
		Engine::get_singleton()->add_singleton(Engine::Singleton("BackgroundTransfers", memnew(BackgroundTransfers)));
	}
}

void uninitialize_apple_transfers_module(ModuleInitializationLevel p_level) {
	if (p_level == MODULE_INITIALIZATION_LEVEL_SCENE) {
		memdelete(transfers);
	}
}
