#import <AuthenticationServices/AuthenticationServices.h>
#ifdef MACOS_ENABLED
#import <AppKit/AppKit.h>
#import <Security/Security.h>
#else
#import <UIKit/UIKit.h>
#endif

#include "apple_sign_in.h"
#include "core/config/project_settings.h"
#include "core/object/callable_mp.h"
#include "modules/purr/apple_bridge.h"

namespace {

String string_of(NSString *p_value) {
	return p_value ? String::utf8(p_value.UTF8String) : String();
}

Dictionary failure(const String &p_code, const String &p_message) {
	Dictionary result;
	result["ok"] = false;
	result["error"] = p_code;
	result["message"] = p_message;
	return result;
}

ASPresentationAnchor active_window() {
#ifdef MACOS_ENABLED
	NSWindow *window = NSApp.keyWindow ?: NSApp.mainWindow;
	return window.attachedSheet || window.sheetParent ? nil : window;
#else
	for (UIScene *scene in UIApplication.sharedApplication.connectedScenes) {
		if ([scene isKindOfClass:[UIWindowScene class]] && scene.activationState == UISceneActivationStateForegroundActive) {
			UIWindow *window = ((UIWindowScene *)scene).keyWindow;
			if (window.rootViewController.viewIfLoaded.window && !window.rootViewController.presentedViewController) {
				return window;
			}
		}
	}
	return nil;
#endif
}

} // namespace

// Keep the controller and its presentation window alive until a terminal callback.
@interface PurrAppleAuthorization : NSObject <ASAuthorizationControllerDelegate, ASAuthorizationControllerPresentationContextProviding> {
@public
	Ref<AppleSignInCall> call;
}
@property(nonatomic, strong) ASAuthorizationController *controller;
@property(nonatomic, strong) ASPresentationAnchor window;
@property(nonatomic, copy) NSString *expectedState;
@end

static PurrAppleAuthorization *active = nil;
static id revoked_observer = nil;

@implementation PurrAppleAuthorization

- (ASPresentationAnchor)presentationAnchorForAuthorizationController:(ASAuthorizationController *)controller {
	return self.window;
}

- (void)finish:(const Dictionary &)result {
	if (active != self) {
		return;
	}
	self.controller.delegate = nil;
	self.controller.presentationContextProvider = nil;
	call->complete(result);
	active = nil;
}

- (void)authorizationController:(ASAuthorizationController *)controller didCompleteWithAuthorization:(ASAuthorization *)authorization {
	if (![authorization.credential isKindOfClass:[ASAuthorizationAppleIDCredential class]]) {
		[self finish:failure("invalid_response", "Expected a Sign in with Apple credential.")];
		return;
	}
	ASAuthorizationAppleIDCredential *credential = (ASAuthorizationAppleIDCredential *)authorization.credential;
	if (![credential.state isEqualToString:self.expectedState] || !credential.user.length || !credential.identityToken.length || !credential.authorizationCode.length) {
		[self finish:failure("invalid_response", "The sign-in response was incomplete or the request state changed.")];
		return;
	}
	Dictionary result;
	result["ok"] = true;
	result["user_id"] = string_of(credential.user);
	result["state"] = string_of(credential.state);
	result["identity_token"] = AppleBridge::bytes(credential.identityToken);
	result["authorization_code"] = AppleBridge::bytes(credential.authorizationCode);
	result["email"] = string_of(credential.email);
	result["given_name"] = string_of(credential.fullName.givenName);
	result["family_name"] = string_of(credential.fullName.familyName);
	result["full_name"] = credential.fullName ? string_of([NSPersonNameComponentsFormatter localizedStringFromPersonNameComponents:credential.fullName style:NSPersonNameComponentsFormatterStyleDefault options:0]) : String();
	[self finish:result];
}

- (void)authorizationController:(ASAuthorizationController *)controller didCompleteWithError:(NSError *)error {
	String code = "failed";
	if ([error.domain isEqualToString:ASAuthorizationErrorDomain]) {
		switch (error.code) {
			case ASAuthorizationErrorCanceled: code = "cancelled"; break;
			case ASAuthorizationErrorInvalidResponse: code = "invalid_response"; break;
			case ASAuthorizationErrorNotHandled: code = "unavailable"; break;
		}
	}
	[self finish:AppleBridge::result(error, code)];
}

@end

void AppleSignInCall::_bind_methods() {
	ADD_SIGNAL(MethodInfo("completed", PropertyInfo(Variant::DICTIONARY, "result")));
}

void AppleSignInCall::complete(const Dictionary &p_result) {
	// Hold this reference until the queued signal has been emitted.
	Ref<AppleSignInCall> self(this);
	callable_mp_static(+[](const Ref<AppleSignInCall> &p_call, const Dictionary &p_reply) {
		p_call->emit_signal(SNAME("completed"), p_reply);
	}).call_deferred(self, p_result);
}

AppleSignIn::AppleSignIn() {
	GLOBAL_DEF_BASIC(PropertyInfo(Variant::BOOL, "apple/sign_in_enabled"), false);
	const Callable revoked = Callable(this, SNAME("emit_signal")).bind("credential_revoked");
	revoked_observer = [NSNotificationCenter.defaultCenter addObserverForName:ASAuthorizationAppleIDProviderCredentialRevokedNotification
			object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *) {
				revoked.call_deferred();
			}];
}

AppleSignIn::~AppleSignIn() {
	[NSNotificationCenter.defaultCenter removeObserver:revoked_observer];
	revoked_observer = nil;
	active.controller.delegate = nil;
	active.controller.presentationContextProvider = nil;
	if (@available(macOS 13.0, iOS 16.0, tvOS 18.0, *)) {
		[active.controller cancel];
	}
	active = nil;
}

bool AppleSignIn::is_available() const {
	if (!bool(GLOBAL_GET("apple/sign_in_enabled"))) {
		return false;
	}
#ifdef MACOS_ENABLED
	SecTaskRef task = SecTaskCreateFromSelf(kCFAllocatorDefault);
	if (!task) {
		return false;
	}
	CFTypeRef value = SecTaskCopyValueForEntitlement(task, CFSTR("com.apple.developer.applesignin"), nullptr);
	CFRelease(task);
	NSArray *modes = CFBridgingRelease(value);
	return [modes isKindOfClass:[NSArray class]] && [modes containsObject:@"Default"];
#else
	return true;
#endif
}

Signal AppleSignIn::authorize(int p_scopes, const String &p_nonce, const String &p_state) {
	Ref<AppleSignInCall> call;
	call.instantiate();
	Signal completed(call.ptr(), SNAME("completed"));
	if (p_scopes & ~(SCOPE_EMAIL | SCOPE_FULL_NAME)) {
		call->complete(failure("invalid_scope", "Choose email, full name or both."));
	} else if (!is_available()) {
		call->complete(failure("unconfigured", "Enable Sign in with Apple and sign with its entitlement."));
	} else if (!NSThread.isMainThread) {
		call->complete(failure("unavailable", "Start Sign in with Apple on the main thread."));
	} else if (active) {
		call->complete(failure("busy", "A sign-in request is already open."));
	} else if (ASPresentationAnchor window = active_window()) {
		ASAuthorizationAppleIDRequest *request = [[ASAuthorizationAppleIDProvider new] createRequest];
		NSMutableArray *scopes = [NSMutableArray array];
		if (p_scopes & SCOPE_EMAIL) {
			[scopes addObject:ASAuthorizationScopeEmail];
		}
		if (p_scopes & SCOPE_FULL_NAME) {
			[scopes addObject:ASAuthorizationScopeFullName];
		}
		request.requestedScopes = scopes;
		if (!p_nonce.is_empty()) {
			request.nonce = [NSString stringWithUTF8String:p_nonce.utf8().get_data()];
		}
		request.state = p_state.is_empty() ? NSUUID.UUID.UUIDString : [NSString stringWithUTF8String:p_state.utf8().get_data()];
		active = [PurrAppleAuthorization new];
		active->call = call;
		active.window = window;
		active.expectedState = request.state;
		active.controller = [[ASAuthorizationController alloc] initWithAuthorizationRequests:@[ request ]];
		active.controller.delegate = active;
		active.controller.presentationContextProvider = active;
		[active.controller performRequests];
	} else {
		call->complete(failure("unavailable", "Sign in with Apple needs an active window."));
	}
	return completed;
}

bool AppleSignIn::cancel() {
	if (@available(macOS 13.0, iOS 16.0, tvOS 18.0, *)) {
		if (NSThread.isMainThread && active) {
			[active.controller cancel];
			return true;
		}
	}
	return false;
}

Signal AppleSignIn::get_credential_state(const String &p_user_id) {
	Ref<AppleSignInCall> call;
	call.instantiate();
	Signal completed(call.ptr(), SNAME("completed"));
	if (p_user_id.is_empty()) {
		call->complete(failure("invalid_id", "Supply the user ID from Sign in with Apple."));
	} else if (!is_available()) {
		call->complete(failure("unconfigured", "Enable Sign in with Apple and sign with its entitlement."));
	} else {
		[[ASAuthorizationAppleIDProvider new] getCredentialStateForUserID:[NSString stringWithUTF8String:p_user_id.utf8().get_data()]
				completion:^(ASAuthorizationAppleIDProviderCredentialState state, NSError *error) {
					Dictionary result = AppleBridge::result(error, "failed");
					switch (state) {
						case ASAuthorizationAppleIDProviderCredentialAuthorized: result["state"] = CREDENTIAL_AUTHORIZED; break;
						case ASAuthorizationAppleIDProviderCredentialRevoked: result["state"] = CREDENTIAL_REVOKED; break;
						case ASAuthorizationAppleIDProviderCredentialNotFound: result["state"] = CREDENTIAL_NOT_FOUND; break;
						case ASAuthorizationAppleIDProviderCredentialTransferred: result["state"] = CREDENTIAL_TRANSFERRED; break;
						default: result = failure("invalid_response", "Unknown Sign in with Apple credential state."); break;
					}
					call->complete(result);
				}];
	}
	return completed;
}

void AppleSignIn::_bind_methods() {
	ClassDB::bind_method(D_METHOD("is_available"), &AppleSignIn::is_available);
	ClassDB::bind_method(D_METHOD("authorize", "scopes", "nonce", "state"), &AppleSignIn::authorize, DEFVAL(0), DEFVAL(String()), DEFVAL(String()));
	ClassDB::bind_method(D_METHOD("cancel"), &AppleSignIn::cancel);
	ClassDB::bind_method(D_METHOD("get_credential_state", "user_id"), &AppleSignIn::get_credential_state);
	ADD_SIGNAL(MethodInfo("credential_revoked"));
	BIND_ENUM_CONSTANT(SCOPE_EMAIL);
	BIND_ENUM_CONSTANT(SCOPE_FULL_NAME);
	BIND_ENUM_CONSTANT(CREDENTIAL_AUTHORIZED);
	BIND_ENUM_CONSTANT(CREDENTIAL_REVOKED);
	BIND_ENUM_CONSTANT(CREDENTIAL_NOT_FOUND);
	BIND_ENUM_CONSTANT(CREDENTIAL_TRANSFERRED);
}
