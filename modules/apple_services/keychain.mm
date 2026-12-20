#import <Security/Security.h>

#include "services.h"
#include "core/os/os.h"
#include "modules/purr/apple_bridge.h"

namespace {

enum class Operation { STORE, RETRIEVE, REMOVE };

Dictionary keychain_error(OSStatus p_status) {
	String code;
	switch (p_status) {
		case errSecItemNotFound: code = "not_found"; break;
		case errSecInteractionNotAllowed: code = "locked"; break;
		case errSecMissingEntitlement: code = "unconfigured"; break;
		case errSecAuthFailed: code = "denied"; break;
		case errSecUserCanceled: code = "cancelled"; break;
		case errSecNotAvailable: code = "unavailable"; break;
		default: code = "failed"; break;
	}
	NSString *message = CFBridgingRelease(SecCopyErrorMessageString(p_status, nullptr));
	Dictionary reply = SystemServiceCall::failure(code, message ? String::utf8(message.UTF8String) : String("Keychain operation failed."));
	reply["native_code"] = (int64_t)p_status;
	return reply;
}

Signal request(Operation p_action, const String &p_key, const PackedByteArray &p_data = PackedByteArray()) {
	if (p_key.strip_edges().is_empty() || (p_action == Operation::STORE && p_data.is_empty())) {
		return SystemServiceCall::fail("invalid_argument", "Use a non-empty key and non-empty credential.");
	}
	NSString *bundle = NSBundle.mainBundle.bundleIdentifier;
	if (!bundle.length || OS::get_singleton()->has_feature("editor")) {
		return SystemServiceCall::fail("unconfigured", "Export a signed game with a bundle identifier before using Keychain.");
	}
	NSString *account = [NSString stringWithUTF8String:p_key.utf8().get_data()];
	NSDictionary *query = @{
		(__bridge NSString *)kSecClass : (__bridge NSString *)kSecClassGenericPassword,
		(__bridge NSString *)kSecAttrService : [bundle stringByAppendingString:@".credentials"],
		(__bridge NSString *)kSecAttrAccount : account,
		(__bridge NSString *)kSecAttrSynchronizable : @NO,
#if TARGET_OS_OSX
		(__bridge NSString *)kSecUseDataProtectionKeychain : @YES,
#endif
	};
	NSData *data = AppleBridge::data(p_data);
	Ref<SystemServiceCall> call;
	call.instantiate();
	// Serial execution preserves the caller's write/read/delete order. SecItem
	// may block while accessing the data protection keychain.
	static dispatch_queue_t queue = dispatch_queue_create("keychain", DISPATCH_QUEUE_SERIAL);
	dispatch_async(queue, ^{
		OSStatus status;
		CFTypeRef value = nullptr;
		if (p_action == Operation::STORE) {
			NSDictionary *attributes = @{
				(__bridge NSString *)kSecValueData : data,
				(__bridge NSString *)kSecAttrAccessible : (__bridge NSString *)kSecAttrAccessibleWhenUnlockedThisDeviceOnly,
			};
			NSMutableDictionary *item = query.mutableCopy;
			[item addEntriesFromDictionary:attributes];
			status = SecItemAdd((__bridge CFDictionaryRef)item, nullptr);
			if (status == errSecDuplicateItem) {
				status = SecItemUpdate((__bridge CFDictionaryRef)query, (__bridge CFDictionaryRef)attributes);
			}
		} else if (p_action == Operation::RETRIEVE) {
			NSMutableDictionary *search = query.mutableCopy;
			search[(__bridge NSString *)kSecReturnData] = @YES;
			search[(__bridge NSString *)kSecMatchLimit] = (__bridge NSString *)kSecMatchLimitOne;
			status = SecItemCopyMatching((__bridge CFDictionaryRef)search, &value);
		} else {
			status = SecItemDelete((__bridge CFDictionaryRef)query);
		}
		NSData *credential = CFBridgingRelease(value);
		if (status != errSecSuccess) {
			call->finish(keychain_error(status));
			return;
		}
		Dictionary answer;
		answer["ok"] = true;
		if (p_action == Operation::RETRIEVE) {
			PackedByteArray bytes = AppleBridge::bytes(credential);
			if (bytes.is_empty()) {
				call->finish(SystemServiceCall::failure("read_failed", "Could not read the credential."));
				return;
			}
			answer["data"] = bytes;
		}
		call->finish(answer);
	});
	return call->signal();
}

} // namespace

bool Keychain::is_available() const {
	return NSBundle.mainBundle.bundleIdentifier.length && !OS::get_singleton()->has_feature("editor");
}

Signal Keychain::store(const String &p_key, const PackedByteArray &p_data) {
	return request(Operation::STORE, p_key, p_data);
}

Signal Keychain::retrieve(const String &p_key) {
	return request(Operation::RETRIEVE, p_key);
}

Signal Keychain::remove(const String &p_key) {
	return request(Operation::REMOVE, p_key);
}

void Keychain::_bind_methods() {
	ClassDB::bind_method(D_METHOD("is_available"), &Keychain::is_available);
	ClassDB::bind_method(D_METHOD("store", "key", "data"), &Keychain::store);
	ClassDB::bind_method(D_METHOD("retrieve", "key"), &Keychain::retrieve);
	ClassDB::bind_method(D_METHOD("remove", "key"), &Keychain::remove);
}
