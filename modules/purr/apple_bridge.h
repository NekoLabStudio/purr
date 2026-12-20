#pragma once

// Included only by Objective-C++ modules. Copy native buffers before their
// completion handlers return. Never forward NSError.userInfo to scripts.
#import <Foundation/Foundation.h>

#include "core/variant/variant.h"

namespace AppleBridge {

inline Dictionary result(NSError *p_error, const String &p_code) {
	Dictionary reply;
	reply["ok"] = p_error == nil;
	if (p_error) {
		reply["error"] = p_code;
		reply["message"] = String::utf8(p_error.localizedDescription.UTF8String);
		reply["native_domain"] = String::utf8(p_error.domain.UTF8String);
		reply["native_code"] = (int64_t)p_error.code;
	}
	return reply;
}

inline PackedByteArray bytes(NSData *p_data) {
	PackedByteArray copy;
	if (p_data.length > 0) {
		ERR_FAIL_COND_V(copy.resize(p_data.length) != OK, PackedByteArray());
		memcpy(copy.ptrw(), p_data.bytes, p_data.length);
	}
	return copy;
}

inline NSData *data(const PackedByteArray &p_bytes) {
	return [NSData dataWithBytes:p_bytes.ptr() length:p_bytes.size()];
}

} // namespace AppleBridge
