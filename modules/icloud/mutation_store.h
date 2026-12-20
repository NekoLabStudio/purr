#pragma once

#import <Foundation/Foundation.h>

namespace CloudMutationStore {

// The directory is scoped by the caller to the active container and account.
// A distinct file per operation keeps a failed write independent of older edits.
inline NSArray<NSString *> *list(NSURL *p_root, NSError **r_error) {
	NSArray *contents = [NSFileManager.defaultManager contentsOfDirectoryAtPath:p_root.path error:r_error];
	if (!contents && [(*r_error).domain isEqual:NSCocoaErrorDomain] && (*r_error).code == NSFileReadNoSuchFileError) {
		*r_error = nil;
		return @[];
	}
	NSMutableArray *ids = [NSMutableArray array];
	for (NSString *file in contents) {
		if ([file.pathExtension isEqual:@"mutation"]) {
			[ids addObject:file.stringByDeletingPathExtension];
		}
	}
	return [ids sortedArrayUsingSelector:@selector(compare:)];
}

inline NSURL *path(NSURL *p_root, NSString *p_id) {
	if (p_id.length != 57 || [p_id characterAtIndex:20] != '-' || [p_id containsString:@"/"] ||
			![[NSUUID alloc] initWithUUIDString:[p_id substringFromIndex:21]]) {
		return nil;
	}
	return [p_root URLByAppendingPathComponent:[p_id stringByAppendingPathExtension:@"mutation"]];
}

// Upload reads only the head. A damaged later batch can be inspected or
// discarded separately without blocking earlier edits.
inline NSArray<NSString *> *pending(NSURL *p_root, bool p_oldest_only, NSError **r_error) {
	NSArray *ids = list(p_root, r_error);
	return p_oldest_only && ids.count ? @[ ids.firstObject ] : ids;
}

// Called only on the serial mutation queue. Sequence numbers order edits even
// when the device clock moves backwards. UUIDs prevent reuse of a retired ID.
inline NSString *append(NSURL *p_root, NSData *p_bytes, NSError **r_error) {
	if (![NSFileManager.defaultManager createDirectoryAtURL:p_root withIntermediateDirectories:YES attributes:nil error:r_error]) {
		return nil;
	}
	NSArray *ids = list(p_root, r_error);
	if (*r_error) {
		return nil;
	}
	long long previous = [ids.lastObject longLongValue];
	if (previous == LLONG_MAX) {
		return nil;
	}
	long long sequence = previous + 1;
	NSString *identifier = [NSString stringWithFormat:@"%020lld-%@", sequence, NSUUID.UUID.UUIDString];
	NSURL *destination = path(p_root, identifier);
	return [p_bytes writeToURL:destination options:NSDataWritingAtomic error:r_error] ? identifier : nil;
}

} // namespace CloudMutationStore
