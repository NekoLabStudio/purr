#include "psvr2.hpp"
#include "psvr2_tracking.hpp"
#include "psvr2_optical.hpp"
#include "metal_frames.hpp"

#import <AppKit/AppKit.h>
#import <QuartzCore/CAMetalLayer.h>
#include <IOKit/IOCFPlugIn.h>
#include <IOKit/usb/IOUSBLib.h>
#include <chrono>
#include <mutex>
#include <thread>

namespace psvr2 {
namespace {

double seconds() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

template <class T>
T **query(io_service_t service, CFUUIDRef type, CFUUIDRef uuid) {
    IOCFPlugInInterface **plugin = nullptr;
    SInt32 score = 0;
    T **result = nullptr;
    if (IOCreatePlugInInterfaceForService(service, type, kIOCFPlugInInterfaceID, &plugin, &score) == kIOReturnSuccess) {
        (*plugin)->QueryInterface(plugin, CFUUIDGetUUIDBytes(uuid), reinterpret_cast<void **>(&result));
        (*plugin)->Release(plugin);
    }
    return result;
}

struct Stream {
    IOUSBInterfaceInterface650 **usb = nullptr;
    UInt8 pipe = 0;
    CFRunLoopSourceRef source = nullptr;
    uint8_t bytes[optical::Observations::packet_size];
    Tracking *tracking = nullptr;
    std::mutex *lock = nullptr;
    int endpoint = 0;
    bool pending = false;
    bool closing = false;

    ~Stream() {
        if (source) {
            CFRelease(source);
        }
        if (usb) {
            (*usb)->USBInterfaceClose(usb);
            (*usb)->Release(usb);
        }
    }

    bool open(IOUSBInterfaceInterface650 **interface, int number_in, Tracking &state, std::mutex &mutex) {
        usb = interface;
        endpoint = number_in;
        tracking = &state;
        lock = &mutex;
        if ((*usb)->USBInterfaceOpen(usb) != kIOReturnSuccess ||
            (endpoint == 8 && (*usb)->SetAlternateInterface(usb, 1) != kIOReturnSuccess)) {
            return false;
        }
        UInt8 endpoints = 0;
        (*usb)->GetNumEndpoints(usb, &endpoints);
        for (UInt8 i = 1; i <= endpoints; ++i) {
            UInt8 direction, number, type, interval;
            UInt16 packet;
            if ((*usb)->GetPipeProperties(usb, i, &direction, &number, &type, &packet, &interval) == kIOReturnSuccess &&
                direction == kUSBIn && number == endpoint) {
                pipe = i;
                return (*usb)->CreateInterfaceAsyncEventSource(usb, &source) == kIOReturnSuccess;
            }
        }
        return false;
    }

    void read() {
        pending = (*usb)->ReadPipeAsync(usb, pipe, bytes, endpoint == 9 ? sizeof(bytes) : 1024, received, this) == kIOReturnSuccess;
    }

    static void received(void *context, IOReturn result, void *length) {
        auto &stream = *static_cast<Stream *>(context);
        stream.pending = false;
        if (stream.closing || result != kIOReturnSuccess) {
            return;
        }
        const auto size = reinterpret_cast<uintptr_t>(length);
        if (size <= sizeof(stream.bytes)) {
            std::lock_guard<std::mutex> guard(*stream.lock);
            if (stream.endpoint == 9 && size == optical::Observations::packet_size) {
                const auto &tracking = *stream.tracking;
                const double age = int32_t(tracking.pose_us - field<uint32_t>(stream.bytes + 8)) * 1e-6;
                if (tracking.pose_time && seconds() - tracking.pose_time < 0.05 && std::abs(age) < 0.03) {
                    observe_sense(stream.bytes, size, tracking.pose, age + seconds() - tracking.pose_time);
                }
            } else if (stream.endpoint == 3) {
                stream.tracking->slam(stream.bytes, size, seconds());
            } else {
                stream.tracking->status(stream.bytes, size, seconds());
            }
        }
        stream.read();
    }
};

struct Headset {
    Stream slam, status, leds;
    Tracking tracking;
    std::mutex lock;
    std::thread worker;
    std::atomic<bool> stopping{false};
    simd_float4 lenses[2] = {{-0.09919293f, 0, 1, 0}, {0.09919293f, 0, 1, 0}};

    ~Headset() {
        stopping = true;
        if (worker.joinable()) {
            worker.join();
        }
    }

    void calibrate() {
        uint8_t report[264]{};
        IOUSBDevRequest request{0xc2, 1, 0x8f, 0, sizeof(report), report, 0};
        auto usb = status.usb;
        if ((*usb)->ControlRequest(usb, 0, &request) != kIOReturnSuccess || request.wLenDone < 48 || report[8] < 4) {
            runtime_log("PS VR2: using standard lens centres");
            return;
        }
        float p[8];
        std::memcpy(p, report + 16, sizeof(p));
        for (int eye = 0; eye < 2; ++eye) {
            const float sign = eye ? 1 : -1;
            const float x = ((sign * p[6] - p[eye * 2] + 0.5f) * 0.0299f + sign * 3.22f) / 32.46199f;
            const float y = (0.5f - p[eye * 2 + 1]) * 0.0299f / 32.46199f;
            const float angle = -p[4 + eye] * 0.017453293f;
            if (std::abs(x) < 0.5f && std::abs(y) < 0.5f && std::isfinite(angle)) {
                lenses[eye] = {x, y, std::cos(angle), std::sin(angle)};
            }
        }
    }

    bool connect() {
        NSMutableDictionary *match = CFBridgingRelease(IOServiceMatching(kIOUSBDeviceClassName));
        match[@kUSBVendorID] = @0x054c;
        match[@kUSBProductID] = @0x0cde;
        io_service_t service = IOServiceGetMatchingService(MACH_PORT_NULL, (__bridge_retained CFDictionaryRef)match);
        if (!service) {
            return false;
        }
        auto device = query<IOUSBDeviceInterface650>(service, kIOUSBDeviceUserClientTypeID, kIOUSBDeviceInterfaceID650);
        IOObjectRelease(service);
        if (!device) {
            return false;
        }
        IOUSBFindInterfaceRequest request{kIOUSBFindInterfaceDontCare, kIOUSBFindInterfaceDontCare,
                                          kIOUSBFindInterfaceDontCare, kIOUSBFindInterfaceDontCare};
        io_iterator_t it = 0;
        const auto result = (*device)->CreateInterfaceIterator(device, &request, &it);
        (*device)->Release(device);
        if (result != kIOReturnSuccess) {
            return false;
        }
        while (io_service_t item = IOIteratorNext(it)) {
            auto interface = query<IOUSBInterfaceInterface650>(item, kIOUSBInterfaceUserClientTypeID, kIOUSBInterfaceInterfaceID650);
            IOObjectRelease(item);
            if (!interface) {
                continue;
            }
            UInt8 number = 0;
            (*interface)->GetInterfaceNumber(interface, &number);
            if (number == 8 && std::getenv("PURR_VR_SENSE_CALIBRATION")) {
                if (!leds.open(interface, 9, tracking, lock)) {
                    runtime_log("PS VR2 Sense: LED detector unavailable");
                }
            } else if (number != 3 && number != 7) {
                (*interface)->Release(interface);
            } else if (!(number == 3 ? slam : status).open(interface, number == 3 ? 3 : 8, tracking, lock)) {
                IOObjectRelease(it);
                runtime_log("PS VR2: cannot open tracking interfaces, check USB 3 and close other headset apps");
                return false;
            }
        }
        IOObjectRelease(it);
        if (!slam.source || !status.source) {
            return false;
        }
        calibrate();
        worker = std::thread([this] {
            for (Stream *s : {&slam, &status, &leds}) {
                if (!s->source) {
                    continue;
                }
                CFRunLoopAddSource(CFRunLoopGetCurrent(), s->source, kCFRunLoopDefaultMode);
                s->read();
            }
            while (!stopping && slam.pending && status.pending) {
                CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.01, false);
            }
            for (Stream *s : {&slam, &status, &leds}) {
                if (!s->source) {
                    continue;
                }
                s->closing = true;
                if (s->pending) {
                    (*s->usb)->AbortPipe(s->usb, s->pipe);
                }
            }
            CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.01, false);
            for (Stream *s : {&slam, &status, &leds}) {
                if (!s->source) {
                    continue;
                }
                CFRunLoopRemoveSource(CFRunLoopGetCurrent(), s->source, kCFRunLoopDefaultMode);
            }
        });
        return true;
    }
};

// Panel coordinates to rays, from Monado via GAV PSVR2 Player. The game has
// already drawn a perspective view, so sample that view by its actual tangents.
constexpr float table[][3] = {
#include "psvr2_lut.inc"
};
static_assert(sizeof(table) == 1024 * 3 * sizeof(float));

constexpr char shader[] = R"(
#include <metal_stdlib>
using namespace metal;
struct Eye { float4 lens, fov, rotation; };
vertex float4 vertex_main(uint id [[vertex_id]]) {
    return float4(id == 1 ? 3 : -1, id == 2 ? 3 : -1, 0, 1);
}
fragment float4 fragment_main(float4 pixel [[position]], constant Eye &eye [[buffer(0)]],
                             device const packed_float3 *lut [[buffer(1)]], texture2d<float> image [[texture(0)]]) {
    float2 uv = float2(fmod(pixel.x, 2000.0), pixel.y) / float2(2000, 2040);
    float2 p = eye.lens.xy + (2 * uv - 1) * float2(0.9803922, 1) * 0.9394987;
    float radius = dot(p, p) * 1023;
    int i = min(int(radius), 1022);
    float3 scale = mix(float3(lut[i]), float3(lut[i+1]), radius - i);
    float3 rgb = 0;
    constexpr sampler linear_sampler(filter::linear, address::clamp_to_edge);
    for (int c = 0; c < 3; ++c) {
        float2 a = (p - float2(0, c == 1 ? 0.0002302693 : 0)) * scale[c];
        float3 ray = float3(eye.lens.z*a.x - eye.lens.w*a.y, -dot(eye.lens.wz, a), -1);
        float4 q = eye.rotation;
        ray += 2 * cross(q.xyz, cross(q.xyz, ray) + q.w * ray);
        float2 coord = (ray.xy / -ray.z - eye.fov.xz) / (eye.fov.yw - eye.fov.xz);
        if (ray.z < 0 && all(coord >= 0) && all(coord <= 1)) {
            rgb[c] = image.sample(linear_sampler, coord, level(0))[c];
        }
    }
    return float4(rgb, 1);
}
)";

struct Display : MetalFrames {
    Headset headset;
    NSPanel *panel = nil;
    id screen_observer = nil;
    CAMetalLayer *layer = nil;
    id<MTLBuffer> lut = nil;
    id<MTLRenderPipelineState> pipeline = nil;
    std::thread presenter;
    double period = 0;
    struct Located {
        uint64_t key = 0;
        XrQuaternionf rotation{};
    };
    Located history[64]{};
    uint64_t key = 0;

    bool prepare(NSScreen *screen) {
        gpu_ = MTLCreateSystemDefaultDevice();
        queue_ = [gpu_ newCommandQueue];
        lut = [gpu_ newBufferWithBytes:table length:sizeof(table) options:MTLResourceStorageModeShared];
        NSError *error = nil;
        id<MTLLibrary> library = [gpu_ newLibraryWithSource:[NSString stringWithUTF8String:shader] options:nil error:&error];
        if (library) {
            MTLRenderPipelineDescriptor *descriptor = [MTLRenderPipelineDescriptor new];
            descriptor.vertexFunction = [library newFunctionWithName:@"vertex_main"];
            descriptor.fragmentFunction = [library newFunctionWithName:@"fragment_main"];
            descriptor.colorAttachments[0].pixelFormat = MTLPixelFormatBGRA8Unorm_sRGB;
            pipeline = [gpu_ newRenderPipelineStateWithDescriptor:descriptor error:&error];
        }
        if (!pipeline || !lut || !queue_) {
            runtime_logf("PS VR2: Metal setup failed: %s", error.localizedDescription.UTF8String ?: "no device");
            return false;
        }
        layer = [CAMetalLayer layer];
        layer.device = gpu_;
        layer.pixelFormat = MTLPixelFormatBGRA8Unorm_sRGB;
        layer.maximumDrawableCount = 2;
        panel = [[NSPanel alloc] initWithContentRect:screen.frame
                                          styleMask:NSWindowStyleMaskBorderless | NSWindowStyleMaskNonactivatingPanel
                                            backing:NSBackingStoreBuffered defer:NO];
        panel.releasedWhenClosed = NO;
        panel.hidesOnDeactivate = NO;
        panel.ignoresMouseEvents = YES;
        panel.collectionBehavior = NSWindowCollectionBehaviorCanJoinAllSpaces | NSWindowCollectionBehaviorFullScreenAuxiliary;
        panel.level = NSMainMenuWindowLevel + 1;
        panel.backgroundColor = NSColor.blackColor;
        panel.contentView.wantsLayer = YES;
        panel.contentView.layer = layer;
        layer.contentsScale = screen.backingScaleFactor;
        layer.drawableSize = CGSizeMake(4000, 2040);
        // macOS can move the panel over the game window on unplug.
        const CGDirectDisplayID original = [screen.deviceDescription[@"NSScreenNumber"] unsignedIntValue];
        NSPanel *window = panel;
        screen_observer = [NSNotificationCenter.defaultCenter
            addObserverForName:NSApplicationDidChangeScreenParametersNotification object:nil queue:NSOperationQueue.mainQueue
            usingBlock:^(NSNotification *) {
                if (!CGDisplayIsActive(original) || CGDisplayIsInMirrorSet(original) ||
                    [window.screen.deviceDescription[@"NSScreenNumber"] unsignedIntValue] != original) {
                    [window orderOut:nil];
                }
            }];
        [panel orderFrontRegardless];
        return panel != nil;
    }

    void draw() {
        update_frames();
        const bool frame = upload_latest();
        id<CAMetalDrawable> drawable = [layer nextDrawable];
        if (!drawable) {
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
            return;
        }
        // Rotate the last game frame to follow the head even when the game
        // renders more slowly than the panel. Black out on tracking loss.
        XrQuaternionf delta{};
        bool visible = false;
        if (frame && frame_key_) {
            std::lock_guard<std::mutex> guard(headset.lock);
            const Located &from = history[frame_key_ % 64];
            XrPosef now;
            if (from.key == frame_key_ && headset.tracking.predict(seconds(), period, now)) {
                delta = quat_multiply(quat_conjugate(from.rotation), now.orientation);
                visible = true;
            }
        }
        MTLRenderPassDescriptor *pass = [MTLRenderPassDescriptor renderPassDescriptor];
        pass.colorAttachments[0].texture = drawable.texture;
        pass.colorAttachments[0].loadAction = MTLLoadActionClear;
        pass.colorAttachments[0].clearColor = MTLClearColorMake(0, 0, 0, 1);
        pass.colorAttachments[0].storeAction = MTLStoreActionStore;
        id<MTLCommandBuffer> commands = [queue_ commandBuffer];
        id<MTLRenderCommandEncoder> encoder = [commands renderCommandEncoderWithDescriptor:pass];
        if (visible) {
            [encoder setRenderPipelineState:pipeline];
            [encoder setFragmentBuffer:lut offset:0 atIndex:1];
            for (int eye = 0; eye < 2; ++eye) {
                const simd_float4 params[] = {headset.lenses[eye], eye_tangents_[eye], {delta.x, delta.y, delta.z, delta.w}};
                [encoder setViewport:MTLViewport{2000.0 * eye, 0, 2000, 2040, 0, 1}];
                [encoder setFragmentBytes:params length:sizeof(params) atIndex:0];
                [encoder setFragmentTexture:eye_textures_[eye] atIndex:0];
                [encoder drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
            }
        }
        [encoder endEncoding];
        [commands presentDrawable:drawable];
        [commands commit];
    }
};

std::unique_ptr<Display> display;
}  // namespace

double start() {
    const char *external = std::getenv("PURR_VR_STREAMER");
    if (![NSThread isMainThread] || (external && std::strcmp(external, "external") == 0)) {
        return 0;
    }
    for (NSScreen *screen in NSScreen.screens) {
        CGDirectDisplayID idNumber = [screen.deviceDescription[@"NSScreenNumber"] unsignedIntValue];
        CGDisplayModeRef mode = CGDisplayCopyDisplayMode(idNumber);
        if (!mode) {
            continue;
        }
        bool native = CGDisplayModeGetPixelWidth(mode) == 4000 && CGDisplayModeGetPixelHeight(mode) == 2040;
        double hz = CGDisplayModeGetRefreshRate(mode);
        CGDisplayModeRelease(mode);
        if (!native || CGDisplayIsInMirrorSet(idNumber)) {
            if (CGDisplayVendorNumber(idNumber) == 0x4dd9 && [screen.localizedName localizedCaseInsensitiveContainsString:@"PS VR2"]) {
                runtime_log("PS VR2: extend the desktop at 4000 x 2040");
            }
            continue;
        }
        if (!hz) {
            hz = screen.maximumFramesPerSecond;
        }
        if (std::abs(hz - 90) > 1 && std::abs(hz - 120) > 1) {
            runtime_log("PS VR2: set the extended display to 90 or 120 Hz");
            continue;
        }
        auto candidate = std::make_unique<Display>();
        if (!candidate->headset.connect()) {
            continue;
        }
        // Only take over from wireless headsets once both USB streams work.
        bool ready = false;
        for (int i = 0; i < 100; ++i) {
            {
                std::lock_guard<std::mutex> guard(candidate->headset.lock);
                XrPosef pose;
                ready = candidate->headset.tracking.predict(seconds(), 0, pose);
                if (ready) {
                    break;
                }
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        if (!ready) {
            runtime_log("PS VR2: no tracking, falling back to wireless");
            return 0;
        }
        if (!candidate->prepare(screen)) {
            return 0;
        }
        display = std::move(candidate);
        display->period = 1 / hz;
        display->presenter = std::thread([d = display.get()] {
            while (!d->headset.stopping) {
                @autoreleasepool {
                    d->draw();
                }
            }
            d->shared_.close();
        });
        runtime_logf("PS VR2: wired display at %.2f Hz", hz);
        return hz;
    }
    return 0;
}

bool active() {
    return display != nullptr;
}

bool locate(vr_shared::HostState &state, double ahead) {
    std::lock_guard<std::mutex> guard(display->headset.lock);
    const Tracking &tracking = display->headset.tracking;
    XrPosef pose;
    if (!tracking.predict(seconds(), ahead, pose)) {
        return false;
    }
    state.has_pose = state.has_views = 1;
    state.recenter_generation = tracking.recenter;
    state.ipd_m = tracking.ipd;
    std::memcpy(state.head_orientation, &pose.orientation, sizeof(pose.orientation));
    std::memcpy(state.head_position, &pose.position, sizeof(pose.position));
    state.tracking_timestamp_ns = ++display->key;
    display->history[display->key % 64] = {display->key, pose.orientation};
    return true;
}

void stop() {
    if (display) {
        display->headset.stopping = true;
        display->presenter.join();
        NSPanel *panel = display->panel;
        [NSNotificationCenter.defaultCenter removeObserver:display->screen_observer];
        if ([NSThread isMainThread]) {
            [panel close];
        } else {
            [panel performSelectorOnMainThread:@selector(close) withObject:nil waitUntilDone:NO];
        }
        display.reset();
    }
}

}  // namespace psvr2
