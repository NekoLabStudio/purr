//! Check the local client, independently of Steamworks and of old LAN announcements.
use objc2::{class, msg_send, rc::autoreleasepool, runtime::AnyObject};
use objc2_foundation::NSString;

#[link(name = "AppKit", kind = "framework")]
extern "C" {}

pub fn running() -> bool {
    autoreleasepool(|_| {
        let bundle = NSString::from_str("com.valvesoftware.steam");
        unsafe {
            // AppKit updates running applications between main run loop passes.
            // The streamer normally sleeps on sockets and has no application loop.
            let run_loop: *mut AnyObject = msg_send![class!(NSRunLoop), currentRunLoop];
            let until: *mut AnyObject = msg_send![class!(NSDate), dateWithTimeIntervalSinceNow: 0.001f64];
            let _: () = msg_send![run_loop, runUntilDate: until];
            let apps: *mut AnyObject = msg_send![class!(NSRunningApplication), runningApplicationsWithBundleIdentifier: &*bundle];
            let count: usize = msg_send![apps, count];
            (0..count).any(|i| {
                let app: *mut AnyObject = msg_send![apps, objectAtIndex: i];
                let terminated: bool = msg_send![app, isTerminated];
                !terminated
            })
        }
    })
}
