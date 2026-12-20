// clang++ -std=c++17 -fobjc-arc -framework Foundation modules/icloud/tests/mutation_store.mm -o /tmp/purr-mutation-store && /tmp/purr-mutation-store
#include "../mutation_store.h"

#include <cassert>

int main() {
	@autoreleasepool {
		NSURL *temp = [NSURL fileURLWithPath:NSTemporaryDirectory() isDirectory:YES];
		NSURL *root = [temp URLByAppendingPathComponent:NSUUID.UUID.UUIDString];
		NSURL *a = [root URLByAppendingPathComponent:@"a"];
		NSURL *b = [root URLByAppendingPathComponent:@"b"];
		NSError *error = nil;
		assert(!CloudMutationStore::list(a, &error).count && !error);
		assert(!CloudMutationStore::path(a, @"../b/1"));
		NSData *data = [@"test" dataUsingEncoding:NSUTF8StringEncoding];
		NSString *first = CloudMutationStore::append(a, data, &error);
		NSString *second = CloudMutationStore::append(a, data, &error);
		NSArray *ids = CloudMutationStore::list(a, &error);
		assert(!error && ids.count == 2 && [ids[0] isEqual:first] && [ids[1] isEqual:second]);
		assert([data isEqual:[NSData dataWithContentsOfURL:CloudMutationStore::path(a, second)]]);
		assert([NSData.data writeToURL:CloudMutationStore::path(a, second) atomically:YES]);
		NSArray *head = CloudMutationStore::pending(a, true, &error);
		assert(!error && head.count == 1 && [head.firstObject isEqual:first]);
		assert([data isEqual:[NSData dataWithContentsOfURL:CloudMutationStore::path(a, head.firstObject)]]);
		assert(CloudMutationStore::pending(a, false, &error).count == 2);
		assert(!CloudMutationStore::list(b, &error).count && !error);
		assert([NSFileManager.defaultManager removeItemAtURL:CloudMutationStore::path(a, first) error:&error]);
		assert(CloudMutationStore::list(a, &error).count == 1);
		assert(!CloudMutationStore::append(CloudMutationStore::path(a, second), data, &error) && error);
		assert([NSFileManager.defaultManager removeItemAtURL:root error:nil]);
	}
}
