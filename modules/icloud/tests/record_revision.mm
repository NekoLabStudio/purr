// clang++ -std=c++17 -fobjc-arc -framework CloudKit -framework Foundation modules/icloud/tests/record_revision.mm -o /tmp/purr-record-revision && /tmp/purr-record-revision
#include "../record_revision.h"

#include <cassert>

int main() {
	@autoreleasepool {
		CKRecordZoneID *zone = [[CKRecordZoneID alloc] initWithZoneName:@"TestZone" ownerName:CKCurrentUserDefaultName];
		CKRecordID *key = [[CKRecordID alloc] initWithRecordName:@"one" zoneID:zone];
		CKRecord *record = [[CKRecord alloc] initWithRecordType:@"TestRecord" recordID:key];
		record[@"message"] = @"local";
		NSData *revision = CloudRecordRevision::encode(record);
		CKRecord *restored = CloudRecordRevision::decode(revision, zone, @"one", @"TestRecord");
		assert([restored.recordID isEqual:key]);
		assert(!restored[@"message"]);
		assert(!CloudRecordRevision::decode(revision, zone, @"two", @"TestRecord"));
		assert(!CloudRecordRevision::decode(revision, zone, @"one", @"OtherRecord"));
		assert(!CloudRecordRevision::decode(revision, CKRecordZone.defaultRecordZone.zoneID, @"one", @"TestRecord"));
		assert(!CloudRecordRevision::decode([@"corrupt" dataUsingEncoding:NSUTF8StringEncoding], zone, @"one", @"TestRecord"));
	}
}
