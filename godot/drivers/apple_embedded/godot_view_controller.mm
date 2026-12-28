/**************************************************************************/
/*  godot_view_controller.mm                                              */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             GODOT ENGINE                               */
/*                        https://godotengine.org                         */
/**************************************************************************/
/* Copyright (c) 2014-present Godot Engine contributors (see AUTHORS.md). */
/* Copyright (c) 2007-2014 Juan Linietsky, Ariel Manzur.                  */
/*                                                                        */
/* Permission is hereby granted, free of charge, to any person obtaining  */
/* a copy of this software and associated documentation files (the        */
/* "Software"), to deal in the Software without restriction, including    */
/* without limitation the rights to use, copy, modify, merge, publish,    */
/* distribute, sublicense, and/or sell copies of the Software, and to     */
/* permit persons to whom the Software is furnished to do so, subject to  */
/* the following conditions:                                              */
/*                                                                        */
/* The above copyright notice and this permission notice shall be         */
/* included in all copies or substantial portions of the Software.        */
/*                                                                        */
/* THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,        */
/* EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF     */
/* MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. */
/* IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY   */
/* CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,   */
/* TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE      */
/* SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.                 */
/**************************************************************************/

#import "godot_view_controller.h"

#include "core/config/project_settings.h"
#include "core/input/input.h"
#include "core/input/input_event.h"
#import "drivers/apple_embedded/display_server_apple_embedded.h"
#ifdef TVOS_ENABLED
#import "drivers/apple_embedded/godot_keyboard_input_field.h"
#else
#import "drivers/apple_embedded/godot_keyboard_input_view.h"
#endif
#import "drivers/apple_embedded/godot_view_apple_embedded.h"
#import "drivers/apple_embedded/godot_view_renderer.h"
#import "drivers/apple_embedded/key_mapping_apple_embedded.h"
#import "drivers/apple_embedded/os_apple_embedded.h"
#include "scene/main/scene_tree.h"
#include "servers/camera/camera_server.h"

#import <AVFoundation/AVFoundation.h>
#import <GameController/GameController.h>
#import <objc/runtime.h>

@interface GDTViewController () <GDTViewDelegate> {
#ifdef TVOS_ENABLED
	// The stick position last sent for the remote's touch surface, and whether
	// a nonzero one is out that lifting must zero.
	float _stick_last_x;
	float _stick_last_y;
	bool _stick_down;
	// Whether a remote is attached, and Input told the stick's device is connected.
	bool _stick_attached;
	bool _stick_connected;
	// Whether the game holds the Menu press going on (quit_on_go_back was off when it began),
	// so it ends the way it began whatever the setting is by then.
	bool _menu_held;
#endif
}

@property(strong, nonatomic) GDTViewRenderer *renderer;
#ifdef TVOS_ENABLED
@property(strong, nonatomic) GDTKeyboardInputField *keyboardView;
#else
@property(strong, nonatomic) GDTKeyboardInputView *keyboardView;
#endif

@property(strong, nonatomic) UIView *godotLoadingOverlay;

@end

#ifdef TVOS_ENABLED
// The key a Siri Remote press stands for.
static Key remote_key(UIPressType p_type) {
	switch (p_type) {
		case UIPressTypeUpArrow:
			return Key::UP;
		case UIPressTypeDownArrow:
			return Key::DOWN;
		case UIPressTypeLeftArrow:
			return Key::LEFT;
		case UIPressTypeRightArrow:
			return Key::RIGHT;
		case UIPressTypeSelect:
			return Key::ENTER;
		case UIPressTypePlayPause:
			return Key::MEDIAPLAY;
		default:
			return Key::NONE;
	}
}

// The remote's touch surface steers like a stick: where the finger rests
// becomes the left stick (absolute, corners included), on its own device,
// -3, which actions bound to all devices hear and no real joypad shares.
// Lifting the finger, unplugging the remote or a cancelled press zeroes it.
static const int TV_REMOTE_STICK_DEVICE = -3;
#endif

@implementation GDTViewController

- (GDTView *)godotView {
	return (GDTView *)self.view;
}

- (void)pressesBegan:(NSSet<UIPress *> *)presses withEvent:(UIPressesEvent *)event {
	// [super pressesBegan:presses withEvent:event];

#ifdef TVOS_ENABLED
	// Menu is back. With quit_on_go_back on (the default) it goes to UIKit,
	// which needs the press's beginning as well as its end, or it drops the
	// end and Menu never returns to the Home screen. With it off the game
	// holds Menu: the Menu key goes down here and up in pressesEnded, with
	// the go-back request, so taps and holds tell apart. (A hardware
	// keyboard's Escape reports as Menu on tvOS, and acts as it.)
	for (UIPress *press in presses) {
		if (press.type == UIPressTypeMenu) {
			SceneTree *scene = SceneTree::get_singleton();
			_menu_held = !(scene && scene->is_quit_on_go_back());
			if (!_menu_held) {
				[super pressesBegan:presses withEvent:event];
				return;
			}
			if (DisplayServerAppleEmbedded::get_singleton()) {
				DisplayServerAppleEmbedded::get_singleton()->key(Key::MENU, 0, Key::MENU, Key::MENU, 0, true, KeyLocation::UNSPECIFIED);
			}
			break;
		}
	}
#endif

	if (!DisplayServerAppleEmbedded::get_singleton() || DisplayServerAppleEmbedded::get_singleton()->is_keyboard_active()) {
		return;
	}
#ifdef TVOS_ENABLED
	// The Siri Remote arrives as presses without a key (a hardware keyboard's
	// have one): its clickpad edges and D-pad as arrow keys, its click as
	// Enter and Play/Pause as the media play key, so Godot's default UI
	// navigation and arrow and Enter bindings work. SDL's remote-as-joystick
	// is off (JoypadSDL), so nothing reports twice; other controllers still
	// arrive through SDL as joypads.
	for (UIPress *press in presses) {
		if (press.key != nil) {
			continue;
		}
		const Key key = remote_key(press.type);
		if (key != Key::NONE) {
			DisplayServerAppleEmbedded::get_singleton()->key(key, 0, key, key, 0, true, KeyLocation::UNSPECIFIED);
		}
	}
#endif
	if (@available(iOS 13.4, *)) {
		for (UIPress *press in presses) {
#ifdef TVOS_ENABLED
			// Menu is handled above; it never doubles as the key it carries.
			if (press.type == UIPressTypeMenu) {
				continue;
			}
#endif
			String u32lbl = String::utf8([press.key.charactersIgnoringModifiers UTF8String]);
			String u32text = String::utf8([press.key.characters UTF8String]);
			Key key = KeyMappingAppleEmbedded::remap_key(press.key.keyCode);

			if (press.key.keyCode == 0 && u32text.is_empty() && u32lbl.is_empty()) {
				continue;
			}

			char32_t us = 0;
			if (!u32lbl.is_empty() && !u32lbl.begins_with("UIKey")) {
				us = u32lbl[0];
			}

			KeyLocation location = KeyMappingAppleEmbedded::key_location(press.key.keyCode);

			if (!u32text.is_empty() && !u32text.begins_with("UIKey")) {
				for (int i = 0; i < u32text.length(); i++) {
					const char32_t c = u32text[i];
					DisplayServerAppleEmbedded::get_singleton()->key(fix_keycode(us, key), c, fix_key_label(us, key), key, press.key.modifierFlags, true, location);
				}
			} else {
				DisplayServerAppleEmbedded::get_singleton()->key(fix_keycode(us, key), 0, fix_key_label(us, key), key, press.key.modifierFlags, true, location);
			}
		}
	}
}

- (void)pressesEnded:(NSSet<UIPress *> *)presses withEvent:(UIPressesEvent *)event {
	// [super pressesEnded:presses withEvent:event];

#ifdef TVOS_ENABLED
	for (UIPress *press in presses) {
		if (press.type == UIPressTypeMenu) {
			const bool held = _menu_held;
			_menu_held = false;
			if (!held) {
				// Let UIKit process the event.
				[super pressesEnded:presses withEvent:event];
			} else if (DisplayServerAppleEmbedded::get_singleton()) {
				DisplayServerAppleEmbedded::get_singleton()->key(Key::MENU, 0, Key::MENU, Key::MENU, 0, false, KeyLocation::UNSPECIFIED);
				DisplayServerAppleEmbedded::get_singleton()->send_window_event(DisplayServerEnums::WINDOW_EVENT_GO_BACK_REQUEST);
			}
			return;
		}
	}
#endif

	if (!DisplayServerAppleEmbedded::get_singleton() || DisplayServerAppleEmbedded::get_singleton()->is_keyboard_active()) {
		return;
	}
#ifdef TVOS_ENABLED
	for (UIPress *press in presses) {
		if (press.key != nil) {
			continue;
		}
		const Key key = remote_key(press.type);
		if (key != Key::NONE) {
			DisplayServerAppleEmbedded::get_singleton()->key(key, 0, key, key, 0, false, KeyLocation::UNSPECIFIED);
		}
	}
#endif
	if (@available(iOS 13.4, *)) {
		for (UIPress *press in presses) {
#ifdef TVOS_ENABLED
			// Menu is handled above; it never doubles as the key it carries.
			if (press.type == UIPressTypeMenu) {
				continue;
			}
#endif
			String u32lbl = String::utf8([press.key.charactersIgnoringModifiers UTF8String]);
			Key key = KeyMappingAppleEmbedded::remap_key(press.key.keyCode);

			if (press.key.keyCode == 0 && u32lbl.is_empty()) {
				continue;
			}

			char32_t us = 0;
			if (!u32lbl.is_empty() && !u32lbl.begins_with("UIKey")) {
				us = u32lbl[0];
			}

			KeyLocation location = KeyMappingAppleEmbedded::key_location(press.key.keyCode);

			DisplayServerAppleEmbedded::get_singleton()->key(fix_keycode(us, key), 0, fix_key_label(us, key), key, press.key.modifierFlags, false, location);
		}
	}
}

#ifdef TVOS_ENABLED
- (void)pressesCancelled:(NSSet<UIPress *> *)presses withEvent:(UIPressesEvent *)event {
	// The system took the presses (Siri, Control Center, the app resigning),
	// so no pressesEnded follows: release every key the remote could hold.
	_menu_held = false;
	if (!DisplayServerAppleEmbedded::get_singleton()) {
		return;
	}
	const Key keys[] = { Key::UP, Key::DOWN, Key::LEFT, Key::RIGHT, Key::ENTER, Key::MEDIAPLAY, Key::MENU };
	for (const Key key : keys) {
		DisplayServerAppleEmbedded::get_singleton()->key(key, 0, key, key, 0, false, KeyLocation::UNSPECIFIED);
	}
	[self godot_zeroRemoteStick];
}

- (void)godot_setupRemoteStick {
	[[NSNotificationCenter defaultCenter] addObserver:self selector:@selector(godot_remoteControllersChanged:) name:GCControllerDidConnectNotification object:nil];
	[[NSNotificationCenter defaultCenter] addObserver:self selector:@selector(godot_remoteControllersChanged:) name:GCControllerDidDisconnectNotification object:nil];
	// A touch watcher with no minimum duration backs up the lift, so a missed
	// release can never leave the stick held.
	UILongPressGestureRecognizer *touch = [[UILongPressGestureRecognizer alloc] initWithTarget:self action:@selector(godot_remoteTouch:)];
	touch.minimumPressDuration = 0;
	touch.cancelsTouchesInView = NO;
	[self.view addGestureRecognizer:touch];
	_stick_last_x = 0.0f;
	_stick_last_y = 0.0f;
	_stick_down = false;
	_stick_attached = false;
	_stick_connected = false;
	[self godot_attachRemoteStick];
}

- (void)godot_remoteControllersChanged:(NSNotification *)notification {
	[self godot_zeroRemoteStick];
	[self godot_attachRemoteStick];
}

- (void)godot_attachRemoteStick {
	_stick_attached = false;
	for (GCController *controller in [GCController controllers]) {
		GCMicroGamepad *pad = controller.microGamepad;
		if (pad == nil || controller.extendedGamepad != nil) {
			continue; // The Siri Remote has a micro gamepad and no full one.
		}
		// Where the finger rests, not how far it moved from where it landed.
		pad.reportsAbsoluteDpadValues = YES;
		__weak typeof(self) weakSelf = self;
		pad.dpad.valueChangedHandler = ^(GCControllerDirectionPad *dpad, float xValue, float yValue) {
			[weakSelf godot_remoteStickMovedX:xValue y:-yValue];
		};
		_stick_attached = true;
	}
	[self godot_reportRemoteStick];
}

// The stick's device is a connected joypad while a remote is, so input mapping that lists
// connected joypads (as games' rebinding does) includes it.
- (void)godot_reportRemoteStick {
	Input *input = Input::get_singleton();
	if (input == nullptr || _stick_connected == _stick_attached) {
		return;
	}
	Dictionary info;
	info["mapping_handled"] = true;
	input->joy_connection_changed(TV_REMOTE_STICK_DEVICE, _stick_attached, "Siri Remote", "", info);
	_stick_connected = _stick_attached;
}

- (void)godot_sendRemoteStickX:(float)x y:(float)y {
	Input *input = Input::get_singleton();
	if (input == nullptr) {
		return;
	}
	[self godot_reportRemoteStick]; // In case the remote was attached before Input existed.
	const JoyAxis axes[2] = { JoyAxis::LEFT_X, JoyAxis::LEFT_Y };
	const float values[2] = { x, y };
	for (int i = 0; i < 2; i++) {
		Ref<InputEventJoypadMotion> motion;
		motion.instantiate();
		motion->set_device(TV_REMOTE_STICK_DEVICE);
		motion->set_axis(axes[i]);
		motion->set_axis_value(values[i]);
		input->parse_input_event(motion);
	}
	_stick_last_x = x;
	_stick_last_y = y;
	_stick_down = (x != 0.0f || y != 0.0f);
}

- (void)godot_zeroRemoteStick {
	if (_stick_down) {
		[self godot_sendRemoteStickX:0.0f y:0.0f];
	}
}

- (void)godot_remoteStickMovedX:(float)x y:(float)y {
	// A finger held still sends nothing more.
	if (fabsf(x - _stick_last_x) > 0.01f || fabsf(y - _stick_last_y) > 0.01f) {
		[self godot_sendRemoteStickX:x y:y];
	} else {
		_stick_down = (x != 0.0f || y != 0.0f);
	}
}

- (void)godot_remoteTouch:(UILongPressGestureRecognizer *)recognizer {
	if (recognizer.state == UIGestureRecognizerStateEnded || recognizer.state == UIGestureRecognizerStateCancelled || recognizer.state == UIGestureRecognizerStateFailed) {
		[self godot_zeroRemoteStick];
	}
}
#endif

- (void)loadView {
	GDTView *view = GDTViewCreate();
	GDTViewRenderer *renderer = [[GDTViewRenderer alloc] init];

	self.renderer = renderer;
	self.view = view;

	view.renderer = self.renderer;
	view.delegate = self;
}

- (instancetype)initWithNibName:(NSString *)nibNameOrNil bundle:(NSBundle *)nibBundleOrNil {
	self = [super initWithNibName:nibNameOrNil bundle:nibBundleOrNil];

	if (self) {
		[self godot_commonInit];
	}

	return self;
}

- (instancetype)initWithCoder:(NSCoder *)coder {
	self = [super initWithCoder:coder];

	if (self) {
		[self godot_commonInit];
	}

	return self;
}

- (void)godot_commonInit {
	// Initialize view controller values.
#ifdef TVOS_ENABLED
	// A GCEventViewController with controller interaction on takes Menu as a
	// controller pause, so Menu could never return to the Home screen. Off,
	// Menu reaches UIKit; game controllers are unaffected (SDL reads them
	// directly), and Godot's UI doesn't use UIKit focus.
	self.controllerUserInteractionEnabled = NO;
#endif
}

- (void)didReceiveMemoryWarning {
	[super didReceiveMemoryWarning];
	print_verbose("Did receive memory warning!");
}

- (void)viewDidLoad {
	[super viewDidLoad];

	[self observeKeyboard];
#ifdef TVOS_ENABLED
	[self godot_setupRemoteStick];
#endif
	[self displayLoadingOverlay];

#ifndef TVOS_ENABLED
	[self setNeedsUpdateOfScreenEdgesDeferringSystemGestures];
#endif
}

- (void)viewDidAppear:(BOOL)animated {
	[super viewDidAppear:animated];
	[self.godotView startRendering];
#ifdef IOS_ENABLED
	[self propagateUIPreferencesToRootViewController];
#endif
}

- (void)viewDidDisappear:(BOOL)animated {
	[self.godotView stopRendering];
	[super viewDidDisappear:animated];
}

- (void)observeKeyboard {
	print_verbose("Setting up keyboard input view.");
#ifdef TVOS_ENABLED
	// tvOS only brings up its keyboard for a text field: a hidden one stands in
	// for the input view, and the system's keyboard takes over the screen, with
	// no show or hide notifications.
	self.keyboardView = [GDTKeyboardInputField new];
	[self.view addSubview:self.keyboardView];
#else
	self.keyboardView = [GDTKeyboardInputView new];
	[self.view addSubview:self.keyboardView];

	print_verbose("Adding observer for keyboard show/hide.");
	[[NSNotificationCenter defaultCenter]
			addObserver:self
			   selector:@selector(keyboardOnScreen:)
				   name:UIKeyboardDidShowNotification
				 object:nil];
	[[NSNotificationCenter defaultCenter]
			addObserver:self
			   selector:@selector(keyboardHidden:)
				   name:UIKeyboardDidHideNotification
				 object:nil];
#endif
}

- (void)displayLoadingOverlay {
#if !defined(VISIONOS_ENABLED)
	NSBundle *bundle = [NSBundle mainBundle];
	NSString *storyboardName = @"Launch Screen";

	if ([bundle pathForResource:storyboardName ofType:@"storyboardc"] == nil) {
		return;
	}

	UIStoryboard *launchStoryboard = [UIStoryboard storyboardWithName:storyboardName bundle:bundle];

	UIViewController *controller = [launchStoryboard instantiateInitialViewController];
	self.godotLoadingOverlay = controller.view;
	self.godotLoadingOverlay.frame = self.view.bounds;
	self.godotLoadingOverlay.autoresizingMask = UIViewAutoresizingFlexibleHeight | UIViewAutoresizingFlexibleWidth;

	[self.view addSubview:self.godotLoadingOverlay];
#endif
}

- (BOOL)godotViewFinishedSetup:(GDTView *)view {
	[self.godotLoadingOverlay removeFromSuperview];
	self.godotLoadingOverlay = nil;

#ifdef TVOS_ENABLED
	int out = DisplayServerEnums::SENSOR_ORIENTATION_LANDSCAPE;
#else
#if defined(VISIONOS_ENABLED)
	UIInterfaceOrientation orientation = self.view.window.windowScene.effectiveGeometry.interfaceOrientation;
#else
	UIInterfaceOrientation orientation = self.view.window.windowScene.interfaceOrientation;
#endif
	int out = DisplayServerEnums::SENSOR_ORIENTATION_UNDEFINED;
	if (UIInterfaceOrientationIsPortrait(orientation)) {
		out = DisplayServerEnums::SENSOR_ORIENTATION_PORTRAIT;
	} else if (UIInterfaceOrientationIsLandscape(orientation)) {
		out = DisplayServerEnums::SENSOR_ORIENTATION_LANDSCAPE;
	}
#endif
	DisplayServerAppleEmbedded::get_singleton()->emit_signal(SNAME("orientation_changed"), out);

	return YES;
}

- (void)dealloc {
	self.keyboardView = nil;

	self.renderer = nil;

	if (self.godotLoadingOverlay) {
		[self.godotLoadingOverlay removeFromSuperview];
		self.godotLoadingOverlay = nil;
	}

	[[NSNotificationCenter defaultCenter] removeObserver:self];
}

// Propagate UI preferences to the root VC (the SwiftUI hosting controller doesn't delegate these).
#ifdef IOS_ENABLED
- (void)propagateUIPreferencesToRootViewController {
	UIViewController *rootVC = self.view.window.rootViewController;
	if (!rootVC || rootVC == self) {
		return;
	}

	Class rootClass = [rootVC class];

	SEL selectors[] = {
		@selector(preferredScreenEdgesDeferringSystemGestures),
		@selector(prefersHomeIndicatorAutoHidden),
		@selector(prefersStatusBarHidden),
		@selector(shouldAutorotate),
		@selector(supportedInterfaceOrientations),
	};

	for (SEL sel : selectors) {
		Method method = class_getInstanceMethod([GDTViewController class], sel);
		if (!class_addMethod(rootClass, sel, method_getImplementation(method), method_getTypeEncoding(method))) {
			method_setImplementation(class_getInstanceMethod(rootClass, sel), method_getImplementation(method));
		}
	}

	[rootVC setNeedsUpdateOfScreenEdgesDeferringSystemGestures];
	[rootVC setNeedsUpdateOfHomeIndicatorAutoHidden];
	[rootVC setNeedsStatusBarAppearanceUpdate];
}
#endif

// MARK: Orientation

#ifdef IOS_ENABLED
- (void)viewWillTransitionToSize:(CGSize)size withTransitionCoordinator:(id<UIViewControllerTransitionCoordinator>)coordinator {
	[super viewWillTransitionToSize:size withTransitionCoordinator:coordinator];

	[coordinator animateAlongsideTransition:nil
								 completion:^(id<UIViewControllerTransitionCoordinatorContext> context) {
									 // Get the new interface orientation after rotation completes (iOS only)
									 UIInterfaceOrientation orientation = self.view.window.windowScene.interfaceOrientation;

									 // Notify camera server of orientation change
									 CameraServer *camera_server = CameraServer::get_singleton();
									 if (camera_server) {
										 camera_server->handle_display_rotation_change((int)orientation);
									 }

									 DisplayServer *display_server = DisplayServer::get_singleton();
									 if (display_server) {
										 int out = DisplayServerEnums::SENSOR_ORIENTATION_UNDEFINED;
										 if (UIInterfaceOrientationIsPortrait(orientation)) {
											 out = DisplayServerEnums::SENSOR_ORIENTATION_PORTRAIT;
										 } else if (UIInterfaceOrientationIsLandscape(orientation)) {
											 out = DisplayServerEnums::SENSOR_ORIENTATION_LANDSCAPE;
										 }
										 display_server->emit_signal("orientation_changed", out);
									 }
								 }];
}
#endif

#ifndef TVOS_ENABLED
- (UIRectEdge)preferredScreenEdgesDeferringSystemGestures {
	if (GLOBAL_GET("display/window/ios/suppress_ui_gesture")) {
		return UIRectEdgeAll;
	} else {
		return UIRectEdgeNone;
	}
}

- (BOOL)shouldAutorotate {
	if (!DisplayServerAppleEmbedded::get_singleton()) {
		return NO;
	}

	switch (DisplayServerAppleEmbedded::get_singleton()->screen_get_orientation(DisplayServerEnums::SCREEN_OF_MAIN_WINDOW)) {
		case DisplayServerEnums::SCREEN_SENSOR:
		case DisplayServerEnums::SCREEN_SENSOR_LANDSCAPE:
		case DisplayServerEnums::SCREEN_SENSOR_PORTRAIT:
			return YES;
		default:
			return NO;
	}
}

- (UIInterfaceOrientationMask)supportedInterfaceOrientations {
	if (!DisplayServerAppleEmbedded::get_singleton()) {
		return UIInterfaceOrientationMaskAll;
	}

	switch (DisplayServerAppleEmbedded::get_singleton()->screen_get_orientation(DisplayServerEnums::SCREEN_OF_MAIN_WINDOW)) {
		case DisplayServerEnums::SCREEN_PORTRAIT:
			return UIInterfaceOrientationMaskPortrait;
		case DisplayServerEnums::SCREEN_REVERSE_LANDSCAPE:
			if (UIDevice.currentDevice.userInterfaceIdiom == UIUserInterfaceIdiomPad) {
				return UIInterfaceOrientationMaskLandscapeLeft;
			} else {
				return UIInterfaceOrientationMaskLandscapeRight;
			}
		case DisplayServerEnums::SCREEN_REVERSE_PORTRAIT:
			return UIInterfaceOrientationMaskPortraitUpsideDown;
		case DisplayServerEnums::SCREEN_SENSOR_LANDSCAPE:
			return UIInterfaceOrientationMaskLandscape;
		case DisplayServerEnums::SCREEN_SENSOR_PORTRAIT:
			return UIInterfaceOrientationMaskPortrait | UIInterfaceOrientationMaskPortraitUpsideDown;
		case DisplayServerEnums::SCREEN_SENSOR:
			return UIInterfaceOrientationMaskAll;
		case DisplayServerEnums::SCREEN_LANDSCAPE:
			if (UIDevice.currentDevice.userInterfaceIdiom == UIUserInterfaceIdiomPad) {
				return UIInterfaceOrientationMaskLandscapeRight;
			} else {
				return UIInterfaceOrientationMaskLandscapeLeft;
			}
	}
}

- (BOOL)prefersStatusBarHidden {
	if (GLOBAL_GET("display/window/ios/hide_status_bar")) {
		return YES;
	} else {
		return NO;
	}
}

- (BOOL)prefersHomeIndicatorAutoHidden {
	if (GLOBAL_GET("display/window/ios/hide_home_indicator")) {
		return YES;
	} else {
		return NO;
	}
}
#endif // TVOS_ENABLED

// MARK: Keyboard

#ifndef TVOS_ENABLED
- (void)keyboardOnScreen:(NSNotification *)notification {
	NSDictionary *info = notification.userInfo;
	NSValue *value = info[UIKeyboardFrameEndUserInfoKey];

	CGRect rawFrame = [value CGRectValue];
	CGRect keyboardFrame = [self.view convertRect:rawFrame fromView:nil];

	if (DisplayServerAppleEmbedded::get_singleton()) {
		DisplayServerAppleEmbedded::get_singleton()->virtual_keyboard_set_height(keyboardFrame.size.height);
	}
}

- (void)keyboardHidden:(NSNotification *)notification {
	if (DisplayServerAppleEmbedded::get_singleton()) {
		DisplayServerAppleEmbedded::get_singleton()->virtual_keyboard_set_height(0);
	}
}
#endif

@end
