#pragma once

#import <TargetConditionals.h>
#if TARGET_OS_OSX
#import <AppKit/AppKit.h>
#else
#import <UIKit/UIKit.h>
#endif

#include "core/error/error_list.h"

namespace AppleBridge {

#if TARGET_OS_OSX
inline Error present(NSViewController *p_controller) {
	if (!NSThread.isMainThread || !p_controller) {
		return ERR_UNAVAILABLE;
	}
	NSWindow *window = NSApp.keyWindow ?: NSApp.mainWindow;
	if (!window.contentViewController) {
		return ERR_UNAVAILABLE;
	}
	if (window.attachedSheet || window.sheetParent) {
		return ERR_BUSY;
	}
	[window.contentViewController presentViewControllerAsSheet:p_controller];
	return OK;
}
#else
inline Error present(UIViewController *p_controller) {
	if (!NSThread.isMainThread || !p_controller) {
		return ERR_UNAVAILABLE;
	}
	for (UIScene *scene in UIApplication.sharedApplication.connectedScenes) {
		if (![scene isKindOfClass:[UIWindowScene class]] || scene.activationState != UISceneActivationStateForegroundActive) {
			continue;
		}
		UIViewController *root = ((UIWindowScene *)scene).keyWindow.rootViewController;
		if (!root.viewIfLoaded.window) {
			continue;
		}
		if (root.presentedViewController || root.isBeingDismissed) {
			return ERR_BUSY;
		}
		[root presentViewController:p_controller animated:YES completion:nil];
		return OK;
	}
	return ERR_UNAVAILABLE;
}
#endif

} // namespace AppleBridge
