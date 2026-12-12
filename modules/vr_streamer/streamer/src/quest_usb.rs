//! Quest USB is a network interface. Only the optional fallback uses ADB,
//! and only to request a temporary change to the headset's USB function.
use std::{
    ffi::CStr,
    net::{Ipv4Addr, Ipv6Addr, SocketAddr},
    path::PathBuf,
    process::{Command, Stdio},
    sync::atomic::{AtomicBool, Ordering},
    thread,
    time::{Duration, Instant},
};

#[derive(Default, Clone)]
pub struct Routes {
    pub v6: Vec<(u32, Ipv6Addr)>,
    pub v4: Vec<(Ipv4Addr, u32)>,
    native: bool,
    attached: bool,
}

impl Routes {
    pub fn usb(&self, peer: SocketAddr) -> bool {
        match peer {
            SocketAddr::V6(addr) => {
                addr.ip().is_unicast_link_local()
                    && self.v6.iter().any(|(index, _)| *index == addr.scope_id())
            }
            SocketAddr::V4(addr) => self
                .v4
                .iter()
                .any(|(local, mask)| (u32::from(*addr.ip()) ^ u32::from(*local)) & mask == 0),
        }
    }
}

// Match the USB parent, not an enN number (it can change on every plug).
#[link(name = "IOKit", kind = "framework")]
extern "C" {
    fn IOServiceMatching(name: *const libc::c_char) -> *mut libc::c_void;
    fn IOServiceGetMatchingServices(
        port: u32,
        matching: *mut libc::c_void,
        iterator: *mut u32,
    ) -> i32;
    fn IOIteratorNext(iterator: u32) -> u32;
    fn IOObjectRelease(object: u32) -> i32;
    fn IORegistryEntrySearchCFProperty(
        entry: u32,
        plane: *const libc::c_char,
        key: *const libc::c_void,
        allocator: *const libc::c_void,
        options: u32,
    ) -> *const libc::c_void;
}

#[link(name = "CoreFoundation", kind = "framework")]
extern "C" {
    fn CFRelease(object: *const libc::c_void);
    fn CFGetTypeID(object: *const libc::c_void) -> usize;
    fn CFNumberGetTypeID() -> usize;
    fn CFStringGetTypeID() -> usize;
    fn CFNumberGetValue(number: *const libc::c_void, kind: isize, out: *mut i32) -> bool;
    fn CFStringGetCString(
        string: *const libc::c_void,
        out: *mut libc::c_char,
        size: isize,
        encoding: u32,
    ) -> bool;
}

fn property(entry: u32, name: &str) -> String {
    use objc2_core_foundation::CFString;
    let key = CFString::from_str(name);
    unsafe {
        let value = IORegistryEntrySearchCFProperty(
            entry,
            c"IOService".as_ptr(),
            std::ptr::from_ref(&*key).cast(),
            std::ptr::null(),
            3,
        ); // recursive, parents
        if value.is_null() {
            return String::new();
        }
        let mut result = String::new();
        let mut number = 0;
        let mut buf = [0; 128];
        if CFGetTypeID(value) == CFNumberGetTypeID() && CFNumberGetValue(value, 3, &mut number) {
            result = number.to_string();
        } else if CFGetTypeID(value) == CFStringGetTypeID()
            && CFStringGetCString(value, buf.as_mut_ptr(), 128, 0x08000100)
        {
            result = CStr::from_ptr(buf.as_ptr()).to_string_lossy().into_owned();
        }
        CFRelease(value);
        result
    }
}

fn meta_devices(class: &CStr, mut visit: impl FnMut(u32)) {
    unsafe {
        let mut iter = 0;
        let query = IOServiceMatching(class.as_ptr());
        if query.is_null() || IOServiceGetMatchingServices(0, query, &mut iter) != 0 {
            return;
        }
        loop {
            let device = IOIteratorNext(iter);
            if device == 0 {
                break;
            }
            if property(device, "idVendor").parse::<u32>() == Ok(0x2833) {
                visit(device);
            }
            IOObjectRelease(device);
        }
        IOObjectRelease(iter);
    }
}

pub fn routes() -> Routes {
    let mut result = Routes::default();
    let mut names = Vec::new();
    meta_devices(c"IOEthernetInterface", |entry| {
        result.native = true;
        names.push(property(entry, "BSD Name"));
    });
    if !result.native {
        meta_devices(c"IOUSBHostDevice", |_| result.attached = true);
        return result;
    }
    unsafe {
        let mut list = std::ptr::null_mut();
        if libc::getifaddrs(&mut list) != 0 {
            return result;
        }
        let mut current = list;
        while !current.is_null() {
            let i = &*current;
            current = i.ifa_next;
            if i.ifa_addr.is_null() || i.ifa_flags & libc::IFF_UP as u32 == 0 {
                continue;
            }
            let name = CStr::from_ptr(i.ifa_name);
            if !names.iter().any(|n| n.as_bytes() == name.to_bytes()) {
                continue;
            }
            match (*i.ifa_addr).sa_family as i32 {
                libc::AF_INET6 => {
                    let mut bytes = (*i.ifa_addr.cast::<libc::sockaddr_in6>()).sin6_addr.s6_addr;
                    let index = libc::if_nametoindex(i.ifa_name);
                    if Ipv6Addr::from(bytes).is_unicast_link_local() && index != 0 {
                        bytes[2..4].fill(0); // Darwin may embed the scope in a link-local address.
                        result.v6.push((index, Ipv6Addr::from(bytes)));
                    }
                }
                libc::AF_INET if !i.ifa_netmask.is_null() => {
                    let ipv4 = |p: *const libc::sockaddr| {
                        u32::from_be((*p.cast::<libc::sockaddr_in>()).sin_addr.s_addr)
                    };
                    let mask = ipv4(i.ifa_netmask);
                    if mask != 0 {
                        result.v4.push((Ipv4Addr::from(ipv4(i.ifa_addr)), mask));
                    }
                }
                _ => {}
            }
        }
        libc::freeifaddrs(list);
    }
    result
}

fn adb_path() -> Option<PathBuf> {
    let mut paths = Vec::new();
    for key in ["ANDROID_HOME", "ANDROID_SDK_ROOT", "HOME"] {
        if let Some(root) = std::env::var_os(key) {
            let suffix = if key == "HOME" {
                "Library/Android/sdk/platform-tools/adb"
            } else {
                "platform-tools/adb"
            };
            paths.push(PathBuf::from(root).join(suffix));
        }
    }
    paths.extend([
        PathBuf::from("/opt/homebrew/bin/adb"),
        PathBuf::from("/usr/local/bin/adb"),
    ]);
    if let Some(path) = std::env::var_os("PATH") {
        paths.extend(std::env::split_paths(&path).map(|p| p.join("adb")));
    }
    paths.into_iter().find(|p| p.is_absolute() && p.is_file())
}

fn adb(path: &std::path::Path, args: &[&str]) -> Option<String> {
    let mut child = Command::new(path)
        // Never target a remote ADB server inherited from the launcher.
        .env_remove("ADB_SERVER_SOCKET")
        .env_remove("ANDROID_ADB_SERVER_ADDRESS")
        .env_remove("ANDROID_ADB_SERVER_PORT")
        .args(args)
        .stdin(Stdio::null())
        .stderr(Stdio::null())
        .stdout(Stdio::piped())
        .spawn()
        .ok()?;
    let start = Instant::now();
    loop {
        if let Ok(Some(exit)) = child.try_wait() {
            if !exit.success() {
                return None;
            }
            let output = child.wait_with_output().ok()?;
            return Some(String::from_utf8(output.stdout).ok()?.trim().to_owned());
        }
        if start.elapsed() > Duration::from_secs(3) || crate::STOP_REQUESTED.load(Ordering::Relaxed)
        {
            child.kill().ok();
            child.wait().ok();
            return None;
        }
        thread::sleep(Duration::from_millis(40));
    }
}

fn candidate(mut run: impl FnMut(&[&str]) -> Option<String>) -> Option<String> {
    let list = run(&["devices", "-l"])?;
    let mut quest = None;
    // Some adb versions omit the USB path. -d selects a physical USB
    // transport and fails on multiple devices, unlike a bare serial.
    let mut single_usb = None;
    for line in list.lines() {
        let mut fields = line.split_whitespace();
        let Some(serial) = fields.next() else {
            continue;
        };
        if fields.next() != Some("device") {
            continue;
        }
        if !fields.any(|field| field.starts_with("usb:")) {
            let selected = single_usb.get_or_insert_with(|| run(&["-d", "get-serialno"]));
            if selected.as_deref() != Some(serial) {
                continue;
            }
        }
        let get = |run: &mut dyn FnMut(&[&str]) -> Option<String>, key: &str| {
            run(&["-s", serial, "shell", "getprop", key])
        };
        let brand = get(&mut run, "ro.product.manufacturer")?.to_ascii_lowercase();
        if !matches!(brand.as_str(), "oculus" | "meta" | "meta platforms, inc.")
            || !get(&mut run, "ro.product.model")?
                .to_ascii_lowercase()
                .contains("quest")
        {
            continue;
        }
        // Never interrupt file transfer, tethering, an existing NCM link or another USB function.
        if quest.is_some() || get(&mut run, "sys.usb.config")? != "adb" {
            return None;
        }
        quest = Some(serial.to_owned());
    }
    quest
}

static PAIRING: AtomicBool = AtomicBool::new(false);

pub fn pairing(active: bool) {
    PAIRING.store(active, Ordering::Release);
}

static CONNECTING: AtomicBool = AtomicBool::new(false);

pub fn connecting() {
    CONNECTING.store(true, Ordering::Release);
}

#[derive(Default)]
struct Fallback {
    attached: Option<Instant>,
    attempted: bool,
    next_probe: Option<Instant>,
}

impl Fallback {
    fn due(&mut self, usb: &Routes, pairing: bool, now: Instant) -> bool {
        if usb.native || pairing {
            self.attached = None;
            return false;
        }
        if !usb.attached {
            *self = Self::default();
            return false;
        }
        if self.attempted
            || now.duration_since(*self.attached.get_or_insert(now)) < Duration::from_secs(10)
            || self.next_probe.is_some_and(|next| now < next)
        {
            return false;
        }
        self.next_probe = Some(now + Duration::from_secs(10));
        true
    }
}

pub fn watch() {
    let Some(path) = adb_path() else { return };
    let idle =
        || !CONNECTING.load(Ordering::Acquire) && !crate::STOP_REQUESTED.load(Ordering::Relaxed);
    thread::spawn(move || {
        let mut fallback = Fallback::default();
        while idle() {
            thread::sleep(Duration::from_secs(1));
            if !idle() || !fallback.due(&routes(), PAIRING.load(Ordering::Acquire), Instant::now())
            {
                continue;
            }
            if let Some(serial) = candidate(|args| adb(&path, args)) {
                let current = routes();
                if !idle() || PAIRING.load(Ordering::Acquire) || current.native || !current.attached
                {
                    continue;
                }
                fallback.attempted = true;
                log::info!("Quest USB: requesting USB Ethernet through authorised ADB");
                adb(
                    &path,
                    &["-s", &serial, "shell", "svc", "usb", "setFunctions", "ncm"],
                );
            }
        }
    });
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn fallback_waits_for_native_networking_and_rearms_on_unplug() {
        let start = Instant::now();
        let mut state = Fallback::default();
        let plain = Routes {
            attached: true,
            ..Default::default()
        };
        let native = Routes {
            native: true,
            ..Default::default()
        };
        let at = |s| start + Duration::from_secs(s);
        assert!(!state.due(&plain, false, at(0)));
        assert!(!state.due(&plain, false, at(9)));
        assert!(!state.due(&native, false, at(10)));
        assert!(!state.due(&plain, true, at(30)));
        assert!(!state.due(&plain, false, at(31)));
        assert!(state.due(&plain, false, at(41)));
        assert!(!state.due(&plain, false, at(42)));
        assert!(state.due(&plain, false, at(51)));
        state.attempted = true;
        assert!(!state.due(&plain, false, at(90)));
        assert!(!state.due(&Routes::default(), false, at(91)));
        assert!(!state.due(&plain, false, at(92)));
        assert!(state.due(&plain, false, at(102)));
    }

    #[test]
    fn only_an_idle_authorised_usb_quest() {
        let select = |list: &str, brand: &str, model: &str, mode: &str| {
            candidate(|cmd| {
                Some(
                    match *cmd.last()? {
                        "-l" => list,
                        "get-serialno" => return None,
                        "ro.product.manufacturer" => brand,
                        "ro.product.model" => model,
                        "sys.usb.config" => mode,
                        _ => panic!("unexpected command"),
                    }
                    .to_owned(),
                )
            })
        };
        let list = "List of devices attached\n123 device usb:1-3 product:eureka";
        assert_eq!(
            select(list, "Oculus", "Quest 3", "adb").as_deref(),
            Some("123")
        );
        for other in [
            "123 unauthorized usb:1",
            "123 offline usb:1",
            "host:5555 device product:eureka",
            "123 device usb:1\n456 device usb:2",
        ] {
            assert_eq!(select(other, "Meta", "Quest 2", "adb"), None);
        }
        for config in ["ncm,adb", "mtp,adb", "rndis,adb", ""] {
            assert_eq!(select(list, "Meta", "Quest 3S", config), None);
        }
        assert_eq!(select(list, "Other", "Quest", "adb"), None);
        assert_eq!(select(list, "Meta", "Phone", "adb"), None);
    }

    #[test]
    fn usb_without_a_path_must_match_the_physical_selector() {
        for serial in ["abc", "different"] {
            let selected = candidate(|args| {
                Some(
                    match *args.last()? {
                        "-l" => "abc device product:quest",
                        "get-serialno" => serial,
                        "ro.product.manufacturer" => "Meta",
                        "ro.product.model" => "Quest 3",
                        "sys.usb.config" => "adb",
                        _ => unreachable!(),
                    }
                    .to_owned(),
                )
            });
            assert_eq!(selected.is_some(), serial == "abc");
        }
    }

    #[test]
    fn routes_follow_the_interface_not_a_fixed_address() {
        let routes = Routes {
            v4: vec![("10.86.13.33".parse().unwrap(), 0xfffffff8)],
            v6: vec![(9, "fe80::1".parse().unwrap())],
            ..Default::default()
        };
        assert!(routes.usb("10.86.13.37:10400".parse().unwrap()));
        assert!(!routes.usb("10.86.13.41:10400".parse().unwrap()));
        assert!(routes.usb("[fe80::2%9]:10400".parse().unwrap()));
        assert!(!routes.usb("[fe80::2%8]:10400".parse().unwrap()));
        assert!(!routes.usb("[2001:db8::2%9]:10400".parse().unwrap()));
    }

    #[test]
    fn enumerate_without_changing_usb_state() {
        let _ = routes();
    }
}
