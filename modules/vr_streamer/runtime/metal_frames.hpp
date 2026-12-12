#pragma once

#include "runtime_log.hpp"
#include "shared_frames.hpp"
#import <Metal/Metal.h>
#include <simd/simd.h>
#include <cmath>
#include <cstring>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

namespace {

std::uint64_t unix_ns() {
    struct timespec now;
    clock_gettime(CLOCK_REALTIME, &now);
    return static_cast<std::uint64_t>(now.tv_sec) * 1000000000ULL + static_cast<std::uint64_t>(now.tv_nsec);
}

// The shared frames, mapped as the streamer maps them.
struct Shared {
    void *view = nullptr;
    size_t size = 0;
    id<MTLBuffer> buffer = nil;

    vr_shared::SharedHeader *header() const { return static_cast<vr_shared::SharedHeader *>(view); }
    std::uint8_t *bytes() const { return static_cast<std::uint8_t *>(view); }

    bool open(id<MTLDevice> device) {
        const std::string path = SharedFrames::shared_path();
        const int file = ::open(path.c_str(), O_RDWR);
        if (file < 0) {
            return false;
        }
        struct stat info;
        if (fstat(file, &info) != 0 || info.st_size < static_cast<off_t>(vr_shared::kFirstSlotOffset)) {
            ::close(file);
            return false;
        }
        size = static_cast<size_t>(info.st_size);
        view = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_SHARED, file, 0);
        ::close(file);
        if (view == MAP_FAILED) {
            view = nullptr;
            return false;
        }
        if (header()->magic != vr_shared::kMagic || header()->version != vr_shared::kVersion || header()->total_size_bytes > size) {
            close();
            return false;
        }
        // The GPU reads the pixels straight from the mapping (whole pages, as the runtime makes it).
        buffer = [device newBufferWithBytesNoCopy:view length:size options:MTLResourceStorageModeShared deallocator:nil];
        if (!buffer) {
            runtime_log("VR: cannot read the frames on the GPU");
            close();
            return false;
        }
        return true;
    }

    void close() {
        buffer = nil;
        if (view) {
            munmap(view, size);
        }
        view = nullptr;
        size = 0;
    }

    // Whether the runtime still publishes into this mapping (it makes a new one when the eye
    // size changes, and none once VR stops).
    bool alive() const { return view && header()->magic == vr_shared::kMagic; }

    void write_host_state(const vr_shared::HostState &state) {
        auto *target = reinterpret_cast<vr_shared::HostState *>(bytes() + vr_shared::kHostStateOffset);
        const std::uint32_t sequence = target->sequence.load(std::memory_order_relaxed);
        target->sequence.store(sequence + 1, std::memory_order_release);
        std::atomic_thread_fence(std::memory_order_release);
        target->recenter_generation = state.recenter_generation;
        target->tracking_timestamp_ns = state.tracking_timestamp_ns;
        target->written_at_unix_ns = unix_ns();
        std::memcpy(target->head_orientation, state.head_orientation, sizeof(state.head_orientation));
        std::memcpy(target->head_position, state.head_position, sizeof(state.head_position));
        target->has_pose = state.has_pose;
        std::memcpy(target->fov, state.fov, sizeof(state.fov));
        target->ipd_m = state.ipd_m;
        target->has_views = state.has_views;
        std::memset(&target->display_hz, 0, sizeof(*target) - offsetof(vr_shared::HostState, display_hz));
        std::atomic_thread_fence(std::memory_order_release);
        target->sequence.store(sequence + 2, std::memory_order_release);
    }
};

struct MetalFrames {
    id<MTLDevice> gpu_ = nil;
    id<MTLCommandQueue> queue_ = nil;
    Shared shared_;
    id<MTLTexture> eye_textures_[2] = {nil, nil};
    id<MTLTexture> spare_textures_[2] = {nil, nil};
    simd_float4 eye_tangents_[2] = {};
    std::uint32_t last_frame_id_ = 0;
    std::uint64_t frame_key_ = 0;

    // Keeps the mapping of the runtime's current frames, and tells it a reader is there.
    void update_frames() {
        if (!shared_.alive()) {
            shared_.close();
            if (!shared_.open(gpu_)) {
                return;
            }
            eye_textures_[0] = eye_textures_[1] = nil;
            last_frame_id_ = 0;
        }
        shared_.header()->reader_heartbeat.fetch_add(1, std::memory_order_release);
    }

    // Copies the newest frame's eyes into textures; false while there's none.
    bool upload_latest() {
        if (!shared_.view) {
            return false;
        }
        vr_shared::SharedHeader *header = shared_.header();
        const std::int32_t latest = header->latest_slot.load(std::memory_order_acquire);
        if (latest < 0 || latest >= static_cast<std::int32_t>(vr_shared::kSlotCount)) {
            return eye_textures_[0] != nil;
        }
        const std::uint64_t slot_offset = header->first_slot_offset + static_cast<std::uint64_t>(latest) * header->slot_stride_bytes;
        auto *slot = reinterpret_cast<vr_shared::SlotHeader *>(shared_.bytes() + slot_offset);
        const std::uint32_t sequence = slot->sequence.load(std::memory_order_acquire);
        if (sequence % 2 != 0 || slot->frame_id == last_frame_id_) {
            return eye_textures_[0] != nil;
        }
        const std::uint32_t width = header->eye_width;
        const std::uint32_t height = header->eye_height;
        const MTLPixelFormat format = header->format == static_cast<std::uint32_t>(vr_shared::PixelFormat::rgba8) ? MTLPixelFormatRGBA8Unorm_sRGB : MTLPixelFormatBGRA8Unorm_sRGB;
        id<MTLTexture> textures[2];
        for (int eye = 0; eye < 2; ++eye) {
            MTLTextureDescriptor *descriptor = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:format width:width height:height mipmapped:NO];
            descriptor.usage = MTLTextureUsageShaderRead;
            descriptor.storageMode = MTLStorageModePrivate;
            id<MTLTexture> spare = spare_textures_[eye];
            textures[eye] = spare && spare.width == width && spare.height == height && spare.pixelFormat == format ? spare : [gpu_ newTextureWithDescriptor:descriptor];
        }
        id<MTLCommandBuffer> commands = [queue_ commandBuffer];
        id<MTLBlitCommandEncoder> blit = [commands blitCommandEncoder];
        for (int eye = 0; eye < 2; ++eye) {
            [blit copyFromBuffer:shared_.buffer
                       sourceOffset:slot_offset + sizeof(vr_shared::SlotHeader) + static_cast<std::uint64_t>(eye) * header->eye_size_bytes
                  sourceBytesPerRow:header->eye_stride_bytes
                sourceBytesPerImage:header->eye_size_bytes
                         sourceSize:MTLSizeMake(width, height, 1)
                          toTexture:textures[eye]
                   destinationSlice:0
                   destinationLevel:0
                  destinationOrigin:MTLOriginMake(0, 0, 0)];
        }
        [blit endEncoding];
        [commands commit];
        [commands waitUntilCompleted];
        // The runtime started writing this slot again while it was copied: keep the last frame.
        std::atomic_thread_fence(std::memory_order_acquire);
        if (slot->sequence.load(std::memory_order_acquire) != sequence) {
            spare_textures_[0] = textures[0];
            spare_textures_[1] = textures[1];
            return eye_textures_[0] != nil;
        }
        for (int eye = 0; eye < 2; ++eye) {
            spare_textures_[eye] = eye_textures_[eye];
            eye_textures_[eye] = textures[eye];
            const vr_shared::ViewPose &view = slot->views[eye];
            eye_tangents_[eye] = simd_make_float4(std::tan(view.fov_left), std::tan(view.fov_right), std::tan(view.fov_up), std::tan(view.fov_down));
        }
        last_frame_id_ = slot->frame_id;
        frame_key_ = slot->tracking_timestamp_ns;
        return true;
    }

};

}  // namespace
