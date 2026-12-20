// clang++ -std=c++17 -fobjc-arc -framework Foundation modules/icloud/tests/zone_cache.mm -o /tmp/purr-zone-cache && /tmp/purr-zone-cache
#include "../zone_cache.h"

#include <cassert>

int main() {
	@autoreleasepool {
		NSURL *root = [NSURL fileURLWithPath:NSTemporaryDirectory() isDirectory:YES];
		NSURL *url = [root URLByAppendingPathComponent:NSUUID.UUID.UUIDString];
		NSData *first = [@"first" dataUsingEncoding:NSUTF8StringEncoding];
		NSData *second = [@"second" dataUsingEncoding:NSUTF8StringEncoding];
		NSDictionary *file = @{ @"name" : @"slot", @"modified" : @123, @"metadata" : @"{}" };
		NSDictionary *files = @{ @"slot" : file };
		assert(!ICloudZoneCache::read(url));
		assert(ICloudZoneCache::write(url, first, files));
		assert([ICloudZoneCache::read(url)[@"files"] isEqual:files]);
		assert(!ICloudZoneCache::write(url, nil, @{}));
		assert([ICloudZoneCache::read(url)[@"token"] isEqual:first]);
		assert(ICloudZoneCache::write(url, second, @{}));
		assert([ICloudZoneCache::read(url)[@"token"] isEqual:second]);
		assert([ICloudZoneCache::read(url)[@"files"] count] == 0);
		assert(ICloudZoneCache::write(url, second, @{ @"different" : file }));
		assert(!ICloudZoneCache::read(url));
		assert([first writeToURL:url atomically:YES]);
		assert(!ICloudZoneCache::read(url));
		assert([NSFileManager.defaultManager removeItemAtURL:url error:nil]);
		assert(!ICloudZoneCache::read(url));
	}
}
