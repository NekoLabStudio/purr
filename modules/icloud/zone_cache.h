#pragma once

#import <Foundation/Foundation.h>

namespace ICloudZoneCache {

// A token without the complete index would turn an incremental response into an
// apparently empty account. Keep them in one replaceable, evictable snapshot.
inline NSDictionary *read(NSURL *p_url) {
	if (!p_url) {
		return nil;
	}
	NSDictionary *snapshot = [NSDictionary dictionaryWithContentsOfURL:p_url error:nil];
	NSDictionary *files = snapshot[@"files"];
	NSData *token = snapshot[@"token"];
	if (![token isKindOfClass:NSData.class] || !token.length || ![files isKindOfClass:NSDictionary.class]) {
		return nil;
	}
	for (NSString *name in files) {
		NSDictionary *file = files[name];
		if (![file isKindOfClass:NSDictionary.class] || ![name isEqual:file[@"name"]] ||
				![file[@"modified"] isKindOfClass:NSNumber.class] || ![file[@"metadata"] isKindOfClass:NSString.class]) {
			return nil;
		}
	}
	return snapshot;
}

inline bool write(NSURL *p_url, NSData *p_token, NSDictionary *p_files) {
	if (!p_url || !p_token.length) {
		return false;
	}
	NSDictionary *snapshot = @{ @"token" : p_token, @"files" : p_files };
	NSData *data = [NSPropertyListSerialization dataWithPropertyList:snapshot format:NSPropertyListBinaryFormat_v1_0 options:0 error:nil];
	return [data writeToURL:p_url options:NSDataWritingAtomic error:nil];
}

} // namespace ICloudZoneCache
