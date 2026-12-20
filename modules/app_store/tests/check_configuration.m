#import <StoreKitTest/StoreKitTest.h>
#import <XCTest/XCTest.h>

@interface ProductConfiguration : XCTestCase
@end

@implementation ProductConfiguration
- (void)testProducts {
	NSURL *url = [[NSBundle bundleForClass:self.class] URLForResource:@"Products" withExtension:@"storekit"];
	XCTAssertNotNil(url);
	NSError *error = nil;
	SKTestSession *session = [[SKTestSession alloc] initWithContentsOfURL:url error:&error];
	XCTAssertNotNil(session, @"%@", error.localizedDescription);
}
@end
