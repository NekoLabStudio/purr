#pragma once

#import <Foundation/Foundation.h>

// Keep the game value type as well as the native one. NSNumber represents
// several different types, while dictionary tags encode several native classes.
class CloudRecordList {
	NSMutableArray *items = [NSMutableArray array];
	int type = 0;

public:
	bool append(id p_item, int p_type, bool p_tagged) {
		if (!p_item || (items.count && (type != p_type || (p_tagged && ![p_item isKindOfClass:[items.firstObject class]])))) {
			return false;
		}
		type = p_type;
		[items addObject:p_item];
		return true;
	}

	NSArray *values() const { return items.count ? items : nil; }
};
