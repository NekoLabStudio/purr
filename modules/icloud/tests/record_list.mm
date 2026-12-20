#include "../record_list.h"

#include <cassert>

int main() {
	@autoreleasepool {
		enum { INTEGER, BOOLEAN, TAG };
		CloudRecordList numbers;
		assert(!numbers.values());
		assert(!numbers.append(nil, INTEGER, false));
		assert(numbers.append(@1, INTEGER, false));
		assert(!numbers.append(@YES, BOOLEAN, false));
		assert(numbers.append(@2, INTEGER, false) && numbers.values().count == 2);

		CloudRecordList tags;
		assert(tags.append([NSDate date], TAG, true));
		assert(tags.append([NSDate date], TAG, true));
		assert(!tags.append(NSNull.null, TAG, true)); // Asset placeholder while queueing.
	}
}
