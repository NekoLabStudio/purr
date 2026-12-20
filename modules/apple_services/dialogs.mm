#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

#include "services.h"
#include "modules/purr/apple_bridge.h"
#include "modules/purr/apple_presentation.h"

namespace {

Dictionary success() {
	Dictionary answer;
	answer["ok"] = true;
	return answer;
}

Dictionary cancelled() {
	return SystemServiceCall::failure("cancelled", "The player dismissed the system interface.");
}

Signal busy() {
	return SystemServiceCall::fail("busy", "A system interface is already open or there is no active window.");
}

#if !TARGET_OS_TV
// Read a bounded number of bytes. The user may select an arbitrary file or a
// document provider may change its contents after the panel closes.
void import_file(NSURL *p_url, int64_t p_limit, Ref<SystemServiceCall> p_call) {
	dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{
		NSError *error = nil;
		NSNumber *regular = nil;
		if (![p_url getResourceValue:&regular forKey:NSURLIsRegularFileKey error:&error] || !regular.boolValue) {
			p_call->finish(SystemServiceCall::failure("invalid_file", "Select a regular file."));
			return;
		}
		NSFileHandle *file = [NSFileHandle fileHandleForReadingFromURL:p_url error:&error];
		NSMutableData *data = [NSMutableData data];
		while (file && data.length <= (NSUInteger)p_limit) {
			NSData *piece = [file readDataUpToLength:MIN((NSUInteger)p_limit + 1 - data.length, 65536u) error:&error];
			if (!piece.length) {
				break;
			}
			[data appendData:piece];
		}
		[file closeAndReturnError:nil];
		if (error || !file) {
			p_call->finish(error ? AppleBridge::result(error, "read_failed") : SystemServiceCall::failure("read_failed", "Could not open the selected file."));
			return;
		}
		if (data.length > (NSUInteger)p_limit) {
			p_call->finish(SystemServiceCall::failure("too_large", "The selected document exceeds the import limit."));
			return;
		}
		PackedByteArray bytes = AppleBridge::bytes(data);
		if ((NSUInteger)bytes.size() != data.length) {
			p_call->finish(SystemServiceCall::failure("read_failed", "Could not allocate memory for this document."));
			return;
		}
		Dictionary answer = success();
		answer["name"] = String::utf8(p_url.lastPathComponent.UTF8String);
		answer["data"] = bytes;
		p_call->finish(answer);
	});
}
#endif

} // namespace

#if TARGET_OS_OSX
@interface PurrSharePicker : NSObject <NSSharingServicePickerDelegate, NSSharingServiceDelegate> {
@public
	Ref<SystemServiceCall> call;
}
@property(nonatomic, strong) NSSharingServicePicker *picker;
@end

static PurrSharePicker *active_share;
@implementation PurrSharePicker
- (id<NSSharingServiceDelegate>)sharingServicePicker:(NSSharingServicePicker *)picker delegateForSharingService:(NSSharingService *)service {
	return self;
}
- (void)sharingServicePicker:(NSSharingServicePicker *)picker didChooseSharingService:(NSSharingService *)service {
	if (!service && active_share == self) {
		call->finish(cancelled());
		active_share = nil;
	}
}
- (void)sharingService:(NSSharingService *)service didFailToShareItems:(NSArray *)items error:(NSError *)error {
	if (active_share == self) {
		call->finish(AppleBridge::result(error, "failed"));
		active_share = nil;
	}
}
- (void)sharingService:(NSSharingService *)service didShareItems:(NSArray *)items {
	if (active_share == self) {
		call->finish(success());
		active_share = nil;
	}
}
@end

static NSWindow *active_window() {
	NSWindow *window = NSApp.keyWindow ?: NSApp.mainWindow;
	return window.attachedSheet || window.sheetParent || active_share ? nil : window;
}
#elif !TARGET_OS_TV
@interface PurrDocumentPicker : NSObject <UIDocumentPickerDelegate, UIAdaptivePresentationControllerDelegate> {
@public
	Ref<SystemServiceCall> call;
}
@property(nonatomic) int64_t limit;
@property(nonatomic, strong) NSURL *directory;
@end

static PurrDocumentPicker *active_picker;

@implementation PurrDocumentPicker
- (void)dealloc {
	if (_directory) {
		[NSFileManager.defaultManager removeItemAtURL:_directory error:nil];
	}
}
- (void)documentPickerWasCancelled:(UIDocumentPickerViewController *)controller {
	if (active_picker == self) {
		call->finish(cancelled());
		active_picker = nil;
	}
}
- (void)presentationControllerDidDismiss:(UIPresentationController *)presentationController {
	[self documentPickerWasCancelled:(UIDocumentPickerViewController *)presentationController.presentedViewController];
}
- (void)documentPicker:(UIDocumentPickerViewController *)controller didPickDocumentsAtURLs:(NSArray<NSURL *> *)urls {
	if (active_picker != self) {
		return;
	}
	if (self.directory) {
		call->finish(success());
	} else if (urls.firstObject) {
		import_file(urls.firstObject, self.limit, call);
	} else {
		call->finish(cancelled());
	}
	active_picker = nil;
}
@end

static void show_picker(UIDocumentPickerViewController *p_controller, PurrDocumentPicker *p_delegate) {
	p_controller.delegate = p_delegate;
	if (AppleBridge::present(p_controller) != OK) {
		p_delegate->call->finish(SystemServiceCall::failure("busy", "The document picker cannot be presented now."));
		active_picker = nil;
	} else {
		p_controller.presentationController.delegate = p_delegate;
	}
}
#endif

SystemDialogs::~SystemDialogs() {
#if TARGET_OS_OSX
	active_share = nil;
#elif !TARGET_OS_TV
	active_picker = nil;
#endif
}

bool SystemDialogs::supports_documents() const {
	return !TARGET_OS_TV;
}

bool SystemDialogs::supports_sharing() const {
	return !TARGET_OS_TV;
}

bool SystemDialogs::supports_app_settings() const {
	return !TARGET_OS_OSX;
}

Signal SystemDialogs::import_document(const PackedStringArray &p_extensions, int64_t p_max_bytes) {
	if (p_max_bytes < 1 || p_max_bytes > INT32_MAX) {
		return SystemServiceCall::fail("invalid_argument", "Use an import limit between 1 and 2147483647 bytes.");
	}
#if TARGET_OS_TV
	return SystemServiceCall::fail("unsupported", "Document pickers are unavailable on tvOS.");
#else
	if (!NSThread.isMainThread) {
		return SystemServiceCall::fail("wrong_thread", "Present the document picker on the main thread.");
	}
	NSMutableArray<UTType *> *types = [NSMutableArray array];
	for (const String &extension : p_extensions) {
		if (!extension.is_valid_filename() || extension.contains(".")) {
			return SystemServiceCall::fail("invalid_argument", "Use filename extensions without a leading dot.");
		}
		UTType *type = [UTType typeWithFilenameExtension:[NSString stringWithUTF8String:extension.utf8().get_data()]];
		if (!type) {
			return SystemServiceCall::fail("invalid_argument", "Could not resolve the file type.");
		}
		[types addObject:type];
	}
	if (!types.count) {
		[types addObject:UTTypeData];
	}
	Ref<SystemServiceCall> call;
	call.instantiate();
#if TARGET_OS_OSX
	NSWindow *window = active_window();
	if (!window) {
		return busy();
	}
	NSOpenPanel *panel = NSOpenPanel.openPanel;
	panel.allowedContentTypes = types;
	panel.canChooseDirectories = NO;
	panel.allowsMultipleSelection = NO;
	[panel beginSheetModalForWindow:window completionHandler:^(NSModalResponse response) {
		if (response == NSModalResponseOK && panel.URL) {
			import_file(panel.URL, p_max_bytes, call);
		} else {
			call->finish(cancelled());
		}
	}];
#else
	if (active_picker) {
		return busy();
	}
	active_picker = [PurrDocumentPicker new];
	active_picker->call = call;
	active_picker.limit = p_max_bytes;
	show_picker([[UIDocumentPickerViewController alloc] initForOpeningContentTypes:types asCopy:YES], active_picker);
#endif
	return call->signal();
#endif
}

Signal SystemDialogs::export_document(const String &p_name, const PackedByteArray &p_data) {
	if (!p_name.is_valid_filename() || p_name == "." || p_name == "..") {
		return SystemServiceCall::fail("invalid_argument", "Use a file name without a directory.");
	}
#if TARGET_OS_TV
	return SystemServiceCall::fail("unsupported", "Document pickers are unavailable on tvOS.");
#else
	if (!NSThread.isMainThread) {
		return SystemServiceCall::fail("wrong_thread", "Present the document picker on the main thread.");
	}
	Ref<SystemServiceCall> call;
	call.instantiate();
	NSString *name = [NSString stringWithUTF8String:p_name.utf8().get_data()];
	const PackedByteArray payload = p_data;
#if TARGET_OS_OSX
	NSWindow *window = active_window();
	if (!window) {
		return busy();
	}
	NSSavePanel *panel = NSSavePanel.savePanel;
	panel.nameFieldStringValue = name;
	[panel beginSheetModalForWindow:window completionHandler:^(NSModalResponse response) {
		NSURL *destination = panel.URL;
		if (response != NSModalResponseOK || !destination) {
			call->finish(cancelled());
			return;
		}
		dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{
			NSError *error = nil;
			[AppleBridge::data(payload) writeToURL:destination options:NSDataWritingAtomic error:&error];
			call->finish(AppleBridge::result(error, "write_failed"));
		});
	}];
#else
	if (active_picker) {
		return busy();
	}
	PurrDocumentPicker *delegate = [PurrDocumentPicker new];
	active_picker = delegate;
	delegate->call = call;
	dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{
		NSError *error = nil;
		NSFileManager *manager = NSFileManager.defaultManager;
		NSURL *directory = [NSURL fileURLWithPath:[NSTemporaryDirectory() stringByAppendingPathComponent:NSUUID.UUID.UUIDString] isDirectory:YES];
		NSURL *file = [directory URLByAppendingPathComponent:name];
		if ([manager createDirectoryAtURL:directory withIntermediateDirectories:NO attributes:nil error:&error]) {
			delegate.directory = directory;
			[AppleBridge::data(payload) writeToURL:file options:NSDataWritingAtomic error:&error];
		}
		dispatch_async(dispatch_get_main_queue(), ^{
			if (active_picker != delegate) {
				return;
			}
			if (error) {
				call->finish(AppleBridge::result(error, "write_failed"));
				active_picker = nil;
				return;
			}
			show_picker([[UIDocumentPickerViewController alloc] initForExportingURLs:@[ file ] asCopy:YES], delegate);
		});
	});
#endif
	return call->signal();
#endif
}

Signal SystemDialogs::share_text(const String &p_text) {
	if (p_text.strip_edges().is_empty()) {
		return SystemServiceCall::fail("invalid_argument", "Supply text to share.");
	}
#if TARGET_OS_TV
	return SystemServiceCall::fail("unsupported", "Sharing sheets are unavailable on tvOS.");
#else
	if (!NSThread.isMainThread) {
		return SystemServiceCall::fail("wrong_thread", "Present the share sheet on the main thread.");
	}
	NSString *message = [NSString stringWithUTF8String:p_text.utf8().get_data()];
	Ref<SystemServiceCall> call;
	call.instantiate();
#if TARGET_OS_OSX
	NSView *view = active_window().contentView;
	if (!view) {
		return busy();
	}
	active_share = [PurrSharePicker new];
	active_share->call = call;
	active_share.picker = [[NSSharingServicePicker alloc] initWithItems:@[ message ]];
	active_share.picker.delegate = active_share;
	NSRect anchor = NSMakeRect(NSMidX(view.bounds), NSMidY(view.bounds), 1, 1);
	[active_share.picker showRelativeToRect:anchor ofView:view preferredEdge:NSRectEdgeMinY];
#else
	UIActivityViewController *sheet = [[UIActivityViewController alloc] initWithActivityItems:@[ message ] applicationActivities:nil];
	sheet.completionWithItemsHandler = ^(UIActivityType type, BOOL completed, NSArray *returned, NSError *error) {
		call->finish(error ? AppleBridge::result(error, "failed") : completed ? success() : cancelled());
	};
	for (UIScene *scene in UIApplication.sharedApplication.connectedScenes) {
		if (![scene isKindOfClass:UIWindowScene.class] || scene.activationState != UISceneActivationStateForegroundActive) {
			continue;
		}
		UIView *view = ((UIWindowScene *)scene).keyWindow.rootViewController.viewIfLoaded;
		if (view.window) {
			sheet.popoverPresentationController.sourceView = view;
			sheet.popoverPresentationController.sourceRect = CGRectMake(CGRectGetMidX(view.bounds), CGRectGetMidY(view.bounds), 1, 1);
			break;
		}
	}
	if (AppleBridge::present(sheet) != OK) {
		return busy();
	}
#endif
	return call->signal();
#endif
}

Signal SystemDialogs::open_app_settings() {
#if TARGET_OS_OSX
	return SystemServiceCall::fail("unsupported", "macOS does not expose an application settings URL.");
#else
	if (!NSThread.isMainThread) {
		return SystemServiceCall::fail("wrong_thread", "Open settings on the main thread.");
	}
	Ref<SystemServiceCall> call;
	call.instantiate();
	[UIApplication.sharedApplication openURL:[NSURL URLWithString:UIApplicationOpenSettingsURLString] options:@{} completionHandler:^(BOOL opened) {
		call->finish(opened ? success() : SystemServiceCall::failure("unavailable", "The system could not open this game's settings."));
	}];
	return call->signal();
#endif
}

void SystemDialogs::_bind_methods() {
	ClassDB::bind_method(D_METHOD("supports_documents"), &SystemDialogs::supports_documents);
	ClassDB::bind_method(D_METHOD("supports_sharing"), &SystemDialogs::supports_sharing);
	ClassDB::bind_method(D_METHOD("supports_app_settings"), &SystemDialogs::supports_app_settings);
	ClassDB::bind_method(D_METHOD("import_document", "extensions", "max_bytes"), &SystemDialogs::import_document, DEFVAL(PackedStringArray()), DEFVAL(16777216));
	ClassDB::bind_method(D_METHOD("export_document", "name", "data"), &SystemDialogs::export_document);
	ClassDB::bind_method(D_METHOD("share_text", "text"), &SystemDialogs::share_text);
	ClassDB::bind_method(D_METHOD("open_app_settings"), &SystemDialogs::open_app_settings);
}
