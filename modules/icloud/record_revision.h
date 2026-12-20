#pragma once

#import <CloudKit/CloudKit.h>

namespace CloudRecordRevision {

// Store only the server identity and revision, without field values or asset
// URLs. The queued mutation carries its own edited fields and asset bytes.
inline NSData *encode(CKRecord *p_record) {
	if (!p_record || [p_record isKindOfClass:CKShare.class]) {
		return nil;
	}
	NSKeyedArchiver *coder = [[NSKeyedArchiver alloc] initRequiringSecureCoding:YES];
	[p_record encodeSystemFieldsWithCoder:coder];
	[coder finishEncoding];
	return coder.error || !coder.encodedData.length ? nil : coder.encodedData;
}

inline CKRecord *decode(NSData *p_bytes, CKRecordZoneID *p_zone, NSString *p_name, NSString *p_type) {
	if (!p_bytes.length) {
		return nil;
	}
	NSKeyedUnarchiver *coder = [[NSKeyedUnarchiver alloc] initForReadingFromData:p_bytes error:nil];
	if (!coder) {
		return nil;
	}
	coder.requiresSecureCoding = YES;
	CKRecord *record = [[CKRecord alloc] initWithCoder:coder];
	[coder finishDecoding];
	if (!record || coder.error || ![record.recordID.zoneID isEqual:p_zone] ||
			![record.recordID.recordName isEqual:p_name] || ![record.recordType isEqual:p_type]) {
		return nil;
	}
	return record;
}

} // namespace CloudRecordRevision
