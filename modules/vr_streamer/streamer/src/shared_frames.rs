//! Reads the frames the game publishes. Mirrors
//! modules/vr_streamer/runtime/vr_shared.hpp byte for byte; the offsets below are that
//! header's layout.

use anyhow::{bail, Result};
use memmap2::MmapMut;
use std::{
    fs::OpenOptions,
    path::PathBuf,
    sync::atomic::{fence, AtomicU32, AtomicU64, Ordering},
};

const MAGIC: u32 = 0x5256_5748; // "HWVR"
const VERSION: u32 = 5;
const SLOT_COUNT: u32 = 3;
const FIRST_SLOT_OFFSET: u64 = 32768;
const SLOT_HEADER_SIZE: u64 = 144;
const HOST_STATE_OFFSET: usize = 256;
const MAX_EYE_SIZE: u32 = 8192;

const FORMAT_RGBA8: u32 = 1;
const FORMAT_BGRA8: u32 = 2;

// SharedHeader field offsets.
const H_MAGIC: usize = 0;
const H_VERSION: usize = 4;
const H_SLOT_COUNT: usize = 8;
const H_FORMAT: usize = 12;
const H_EYE_WIDTH: usize = 16;
const H_EYE_HEIGHT: usize = 20;
const H_EYE_STRIDE: usize = 24;
const H_EYE_SIZE: usize = 28;
const H_SLOT_STRIDE: usize = 32;
const H_FIRST_SLOT_OFFSET: usize = 40;
const H_TOTAL_SIZE: usize = 48;
const H_LATEST_SLOT: usize = 56;
const H_FRAMES_PUBLISHED: usize = 64;
const H_FRAMES_DROPPED: usize = 72;
const H_READER_HEARTBEAT: usize = 80;

// SlotHeader field offsets.
const S_SEQUENCE: usize = 0;
const S_FRAME_ID: usize = 4;
const S_SUBMITTED_AT_UNIX_NS: usize = 16;
const S_VIEWS: usize = 40;
const VIEW_POSE_SIZE: usize = 48;
const VP_FOV: usize = 28;
const S_TRACKING_TIMESTAMP_NS: usize = 136;

// HostState field offsets (relative to HOST_STATE_OFFSET).
const HS_SEQUENCE: usize = 0;
const HS_RECENTER_GENERATION: usize = 4;
const HS_TRACKING_TIMESTAMP_NS: usize = 8;
const HS_WRITTEN_AT_UNIX_NS: usize = 16;
const HS_HEAD_ORIENTATION: usize = 24;
const HS_HEAD_POSITION: usize = 40;
const HS_HAS_POSE: usize = 52;
const HS_LINEAR_VELOCITY: usize = 56;
const HS_ANGULAR_VELOCITY: usize = 72;
const HS_FOV: usize = 88;
const HS_IPD: usize = 120;
const HS_HAS_VIEWS: usize = 124;
const HOST_STATE_SIZE: usize = 784;

// InputState (written here) and HapticState (written by the game), in the
// header page apart from each other. Mirrors vr_shared::InputState and
// vr_shared::HapticState.
const INPUT_STATE_OFFSET: usize = 1280;
const IS_HANDS: usize = 8;
const CONTROLLER_SIZE: usize = 184;
const CS_ACTIVE: usize = 0;
const CS_ORIENTATION: usize = 8;
const CS_POSITION: usize = 24;
const CS_LINEAR_VELOCITY: usize = 40;
const CS_ANGULAR_VELOCITY: usize = 56;
const CS_INPUTS: usize = 72;
pub const INPUT_SLOTS: usize = 20;
const HAPTIC_STATE_OFFSET: usize = 1664;
const HP_HANDS: usize = 8;
const HAPTIC_PULSE_SIZE: usize = 24;

/// A controller's inputs by index, as vr_shared::Input: OpenXR's Meta Touch
/// controller, onto which every headset's controllers are mapped.
#[allow(dead_code)] // the whole layout, though the system button never comes from a headset
pub mod input {
    pub const MENU_CLICK: usize = 0;
    pub const SYSTEM_CLICK: usize = 1;
    pub const A_CLICK: usize = 2;
    pub const A_TOUCH: usize = 3;
    pub const B_CLICK: usize = 4;
    pub const B_TOUCH: usize = 5;
    pub const X_CLICK: usize = 6;
    pub const X_TOUCH: usize = 7;
    pub const Y_CLICK: usize = 8;
    pub const Y_TOUCH: usize = 9;
    pub const SQUEEZE_VALUE: usize = 10;
    pub const TRIGGER_VALUE: usize = 11;
    pub const TRIGGER_TOUCH: usize = 12;
    pub const THUMBSTICK_X: usize = 13;
    pub const THUMBSTICK_Y: usize = 14;
    pub const THUMBSTICK_CLICK: usize = 15;
    pub const THUMBSTICK_TOUCH: usize = 16;
    pub const THUMBREST_TOUCH: usize = 17;
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum PixelFormat {
    Rgba8,
    Bgra8,
}

pub struct FrameInfo {
    pub insets: crate::foveation::Insets,
    pub frame_id: u32,
    pub submitted_at_unix_ns: u64,
    /// The tracking timestamp of the pose this frame was rendered with; zero
    /// before tracking reached the game.
    pub tracking_timestamp_ns: u64,
    /// Each eye's field of view after cropping: left, right, up, down angles.
    pub fov: [[f32; 4]; 2],
}

/// What the streamer tells the game. Mirrors vr_shared::HostState.
#[derive(Clone, Copy, Default, Debug)]
pub struct HostState {
    pub recenter_generation: u32,
    pub received_ns: u64,
    pub tracking_timestamp_ns: u64,
    pub head_orientation: [f32; 4],
    pub head_position: [f32; 3],
    pub has_pose: bool,
    pub linear_velocity: [f32; 3],
    pub angular_velocity: [f32; 3],
    pub fov: [[f32; 4]; 2],
    pub ipd_m: f32,
    pub has_views: bool,
    pub display_hz: f32,
    pub bounds: [f32; 2],
    pub gaze: [f32; 3],
    pub hands: [Hand; 2],
}

#[derive(Clone, Copy, Debug)]
pub struct Hand {
    pub time: u64,
    pub packet: [u8; 308],
}

impl Default for Hand {
    fn default() -> Self {
        Self { time: 0, packet: [0; 308] }
    }
}

/// One hand's controller for the game. Mirrors vr_shared::ControllerState.
#[derive(Clone, Copy, Default, Debug)]
pub struct ControllerState {
    pub active: bool,
    pub orientation: [f32; 4],
    pub position: [f32; 3],
    pub linear_velocity: [f32; 3],
    pub angular_velocity: [f32; 3],
    pub inputs: [f32; INPUT_SLOTS],
    pub bare_hand: bool,
    pub offset: [u8; 28],
}

/// A vibration the game asked for on one hand. Mirrors vr_shared::HapticPulse.
#[derive(Clone, Copy, Default, Debug, PartialEq)]
pub struct HapticPulse {
    pub serial: u64,
    pub duration_s: f32,
    pub frequency: f32,
    pub amplitude: f32,
}

pub struct SharedFrames {
    mapping: MmapMut,
    pub eye_width: u32,
    pub eye_height: u32,
    pub eye_stride: usize,
    eye_size: usize,
    slot_stride: usize,
    pub format: PixelFormat,
}

fn read_u32(bytes: &[u8], offset: usize) -> u32 {
    u32::from_le_bytes(bytes[offset..offset + 4].try_into().unwrap())
}

fn read_u64(bytes: &[u8], offset: usize) -> u64 {
    u64::from_le_bytes(bytes[offset..offset + 8].try_into().unwrap())
}

impl SharedFrames {
    pub fn open(path: PathBuf) -> Result<Self> {
        let file = OpenOptions::new().read(true).write(true).open(&path)?;
        let mapping = unsafe { MmapMut::map_mut(&file)? };
        if mapping.len() < 96 {
            bail!("shared file too small");
        }

        let bytes = &mapping[..];
        if read_u32(bytes, H_MAGIC) == 0 {
            // The game writes the magic last; the file exists but is not
            // ready yet.
            bail!("not published yet");
        }
        let eye_width = read_u32(bytes, H_EYE_WIDTH);
        let eye_height = read_u32(bytes, H_EYE_HEIGHT);
        let eye_stride = read_u32(bytes, H_EYE_STRIDE);
        let eye_size = read_u32(bytes, H_EYE_SIZE);
        let slot_stride = read_u64(bytes, H_SLOT_STRIDE);
        let total_size = read_u64(bytes, H_TOTAL_SIZE);

        // Trust nothing in the header until the geometry adds up to the file
        // we actually mapped.
        let sane = read_u32(bytes, H_MAGIC) == MAGIC
            && read_u32(bytes, H_VERSION) == VERSION
            && read_u32(bytes, H_SLOT_COUNT) == SLOT_COUNT
            && (1..=MAX_EYE_SIZE).contains(&eye_width)
            && (1..=MAX_EYE_SIZE).contains(&eye_height)
            && eye_stride == eye_width * 4
            && eye_size == eye_stride * eye_height
            && read_u64(bytes, H_FIRST_SLOT_OFFSET) == FIRST_SLOT_OFFSET
            && slot_stride == SLOT_HEADER_SIZE + 2 * eye_size as u64
            && total_size == FIRST_SLOT_OFFSET + SLOT_COUNT as u64 * slot_stride
            && total_size <= mapping.len() as u64;
        if !sane {
            bail!("shared frame header failed validation");
        }

        let format = match read_u32(bytes, H_FORMAT) {
            FORMAT_RGBA8 => PixelFormat::Rgba8,
            FORMAT_BGRA8 => PixelFormat::Bgra8,
            other => bail!("unsupported shared pixel format {other}"),
        };

        Ok(Self {
            mapping,
            eye_width,
            eye_height,
            eye_stride: eye_stride as usize,
            eye_size: eye_size as usize,
            slot_stride: slot_stride as usize,
            format,
        })
    }

    fn atomic_u32(&self, offset: usize) -> &AtomicU32 {
        unsafe { &*(self.mapping.as_ptr().add(offset) as *const AtomicU32) }
    }

    fn atomic_u64(&self, offset: usize) -> &AtomicU64 {
        unsafe { &*(self.mapping.as_ptr().add(offset) as *const AtomicU64) }
    }

    /// The game stops reading frames back once this stops changing.
    pub fn heartbeat(&self) {
        self.atomic_u64(H_READER_HEARTBEAT).fetch_add(1, Ordering::Release);
    }

    /// Frames the game could not publish (GPU copy never landed).
    /// Frames the game has published so far.
    pub fn frames_published(&self) -> u64 {
        self.atomic_u64(H_FRAMES_PUBLISHED).load(Ordering::Relaxed)
    }

    pub fn frames_dropped(&self) -> u64 {
        self.atomic_u64(H_FRAMES_DROPPED).load(Ordering::Relaxed)
    }

    /// False once the game has shut down cleanly (it clears the magic).
    pub fn alive(&self) -> bool {
        self.atomic_u32(H_MAGIC).load(Ordering::Acquire) == MAGIC
    }

    fn latest_slot_offset(&self) -> Option<usize> {
        let index = self.atomic_u32(H_LATEST_SLOT).load(Ordering::Acquire) as i32;
        if index < 0 || index as u32 >= SLOT_COUNT {
            return None;
        }
        Some(FIRST_SLOT_OFFSET as usize + index as usize * self.slot_stride)
    }

    /// Frame id of the newest published slot, without copying anything.
    pub fn latest_frame_id(&self) -> Option<u32> {
        let slot = self.latest_slot_offset()?;
        Some(read_u32(&self.mapping[..], slot + S_FRAME_ID))
    }

    /// Copies the newest frame into `out` as BGRA, the left eye above the right, each eye
    /// centre-cropped to its half of the picture. Returns None when a write was in progress or the slot changed under us.
    pub fn copy_latest_bgra(&self, out: &mut [u8], out_width: u32, out_height: u32, out_stride: usize, gaze: Option<[f32; 3]>) -> Option<FrameInfo> {
        let slot = self.latest_slot_offset()?;
        let bytes = &self.mapping[..];

        let sequence = self.atomic_u32(slot + S_SEQUENCE).load(Ordering::Acquire);
        if sequence % 2 != 0 {
            return None;
        }

        let (eye_out_width, eye_out_height) = (out_width, if gaze.is_some() { out_height } else { out_height / 2 });
        let f32_at = |offset: usize| f32::from_le_bytes(bytes[offset..offset + 4].try_into().unwrap());
        let fov: [[f32; 4]; 2] = std::array::from_fn(|eye| std::array::from_fn(|i| f32_at(slot + S_VIEWS + eye * VIEW_POSE_SIZE + VP_FOV + i * 4)));
        let mut insets = [[0; 4]; 2];
        if eye_out_width > self.eye_width || eye_out_height > self.eye_height {
            return None;
        }
        let fov = crate::stream::cropped_fov(fov, (self.eye_width, self.eye_height), (eye_out_width, eye_out_height));
        let crop_x = ((self.eye_width - eye_out_width) / 2) as usize * 4;
        let crop_y = ((self.eye_height - eye_out_height) / 2) as usize;
        let row_bytes = eye_out_width as usize * 4;

        let pixels = slot + SLOT_HEADER_SIZE as usize;
        for eye in 0..2usize {
            let eye_base = pixels + eye * self.eye_size;
            if let Some(direction) = gaze {
                let w = eye_out_width as usize;
                let h = eye_out_height as usize;
                let start = eye_base + crop_y * self.eye_stride + crop_x;
                insets[eye] = crate::foveation::inset(w, h, fov[eye], direction);
                crate::foveation::pack(&bytes[start..], self.eye_stride, &mut out[eye * h / 2 * out_stride..], out_stride, insets[eye], self.format);
                continue;
            }
            for y in 0..eye_out_height as usize {
                let src = eye_base + (crop_y + y) * self.eye_stride + crop_x;
                let dst = (eye * eye_out_height as usize + y) * out_stride;
                let source_row = &bytes[src..src + row_bytes];
                let destination_row = &mut out[dst..dst + row_bytes];
                match self.format {
                    PixelFormat::Bgra8 => destination_row.copy_from_slice(source_row),
                    PixelFormat::Rgba8 => {
                        for (d, s) in destination_row.chunks_exact_mut(4).zip(source_row.chunks_exact(4)) {
                            d[0] = s[2];
                            d[1] = s[1];
                            d[2] = s[0];
                            d[3] = s[3];
                        }
                    }
                }
            }
        }

        let frame = FrameInfo {
            frame_id: read_u32(bytes, slot + S_FRAME_ID),
            submitted_at_unix_ns: read_u64(bytes, slot + S_SUBMITTED_AT_UNIX_NS),
            tracking_timestamp_ns: read_u64(bytes, slot + S_TRACKING_TIMESTAMP_NS),
            fov,
            insets,
        };
        fence(Ordering::Acquire);
        (self.atomic_u32(slot + S_SEQUENCE).load(Ordering::Acquire) == sequence).then_some(frame)
    }

    pub fn write_host_state(&self, state: &HostState) {
        let base = self.mapping.as_ptr() as *mut u8;
        let at = |offset: usize| unsafe { base.add(HOST_STATE_OFFSET + offset) };
        let write_u32 = |offset: usize, v: u32| unsafe { at(offset).cast::<u32>().write_unaligned(v) };
        let write_u64 = |offset: usize, v: u64| unsafe { at(offset).cast::<u64>().write_unaligned(v) };
        let write_f32s = |offset: usize, v: &[f32]| {
            for (i, x) in v.iter().enumerate() {
                unsafe { at(offset + i * 4).cast::<f32>().write_unaligned(*x) };
            }
        };
        debug_assert!(HOST_STATE_OFFSET + HOST_STATE_SIZE <= INPUT_STATE_OFFSET);

        let sequence = self.atomic_u32(HOST_STATE_OFFSET + HS_SEQUENCE);
        let before = sequence.load(Ordering::Relaxed) & !1;
        sequence.store(before + 1, Ordering::Release);
        fence(Ordering::Release);

        write_u32(HS_RECENTER_GENERATION, state.recenter_generation);
        write_u64(HS_TRACKING_TIMESTAMP_NS, state.tracking_timestamp_ns);
        write_u64(HS_WRITTEN_AT_UNIX_NS, state.received_ns);
        write_f32s(HS_HEAD_ORIENTATION, &state.head_orientation);
        write_f32s(HS_HEAD_POSITION, &state.head_position);
        write_f32s(HS_HAS_POSE, &[if state.has_pose { 1.0 } else { 0.0 }]);
        write_f32s(HS_LINEAR_VELOCITY, &state.linear_velocity);
        write_f32s(HS_ANGULAR_VELOCITY, &state.angular_velocity);
        write_f32s(HS_FOV, &state.fov[0]);
        write_f32s(HS_FOV + 16, &state.fov[1]);
        write_f32s(HS_IPD, &[state.ipd_m]);
        write_u32(HS_HAS_VIEWS, state.has_views as u32);
        write_f32s(128, &[state.display_hz]);
        write_f32s(132, &state.bounds);
        write_f32s(140, &state.gaze);
        for (i, hand) in state.hands.iter().enumerate() {
            write_u64(152 + i * 8, hand.time);
            unsafe { std::ptr::copy_nonoverlapping(hand.packet.as_ptr(), at(168 + i * 308), 308) };
        }

        fence(Ordering::Release);
        sequence.store(before + 2, Ordering::Release);
    }

    /// Publish microphone samples in a bounded mono ring.
    pub fn write_microphone(&self, pcm: &mut std::collections::VecDeque<i16>) {
        if pcm.is_empty() {
            return;
        }
        const OFFSET: usize = 2048;
        let sequence = self.atomic_u32(OFFSET);
        let before = sequence.load(Ordering::Relaxed) & !1;
        sequence.store(before.wrapping_add(1), Ordering::Release);
        fence(Ordering::Release);
        let mut count = read_u32(&self.mapping, OFFSET + 4);
        let base = self.mapping.as_ptr() as *mut u8;
        unsafe {
            for sample in pcm.drain(..) {
                base.add(OFFSET + 16 + (count as usize % 8192) * 2).cast::<i16>().write_unaligned(sample);
                count = count.wrapping_add(1);
            }
            base.add(OFFSET + 4).cast::<u32>().write_unaligned(count);
            base.add(OFFSET + 8).cast::<u64>().write_unaligned(crate::stream::wall_now_unix_ns());
        }
        sequence.store(before.wrapping_add(2), Ordering::Release);
    }

    pub fn write_input_state(&self, hands: &[ControllerState; 2]) {
        let base = self.mapping.as_ptr() as *mut u8;
        let write_u32 = |offset: usize, v: u32| unsafe { base.add(offset).cast::<u32>().write_unaligned(v) };
        let write_f32s = |offset: usize, v: &[f32]| {
            for (i, x) in v.iter().enumerate() {
                unsafe { base.add(offset + i * 4).cast::<f32>().write_unaligned(*x) };
            }
        };
        debug_assert!(INPUT_STATE_OFFSET + IS_HANDS + 2 * CONTROLLER_SIZE <= HAPTIC_STATE_OFFSET);

        let sequence = self.atomic_u32(INPUT_STATE_OFFSET);
        let before = sequence.load(Ordering::Relaxed) & !1;
        sequence.store(before + 1, Ordering::Release);
        fence(Ordering::Release);
        for (hand, state) in hands.iter().enumerate() {
            let at = INPUT_STATE_OFFSET + IS_HANDS + hand * CONTROLLER_SIZE;
            write_u32(at + CS_ACTIVE, state.active as u32);
            write_f32s(at + CS_ORIENTATION, &state.orientation);
            write_f32s(at + CS_POSITION, &state.position);
            write_f32s(at + CS_LINEAR_VELOCITY, &state.linear_velocity);
            write_f32s(at + CS_ANGULAR_VELOCITY, &state.angular_velocity);
            write_f32s(at + CS_INPUTS, &state.inputs);
            write_u32(at + 152, state.bare_hand as u32);
            unsafe { std::ptr::copy_nonoverlapping(state.offset.as_ptr(), base.add(at + 156), 28) };
        }
        fence(Ordering::Release);
        sequence.store(before + 2, Ordering::Release);
    }

    /// The latest vibration the game asked for on each hand, if it has asked.
    pub fn read_haptics(&self) -> Option<[HapticPulse; 2]> {
        let bytes = &self.mapping[..];
        let sequence = self.atomic_u32(HAPTIC_STATE_OFFSET);
        for _ in 0..4 {
            let before = sequence.load(Ordering::Acquire);
            if before == 0 {
                return None;
            }
            if before % 2 != 0 {
                continue;
            }
            let mut pulses = [HapticPulse::default(); 2];
            for (hand, pulse) in pulses.iter_mut().enumerate() {
                let at = HAPTIC_STATE_OFFSET + HP_HANDS + hand * HAPTIC_PULSE_SIZE;
                let f32_at = |offset: usize| f32::from_le_bytes(bytes[offset..offset + 4].try_into().unwrap());
                *pulse = HapticPulse {
                    serial: read_u64(bytes, at),
                    duration_s: f32_at(at + 8),
                    frequency: f32_at(at + 12),
                    amplitude: f32_at(at + 16),
                };
            }
            fence(Ordering::Acquire);
            if sequence.load(Ordering::Acquire) == before {
                return Some(pulses);
            }
        }
        None
    }
}

/// Saves the headset's optics in the data folder, where the game reads
/// them as it starts, to draw with until the headset connects and tells it
/// its own (through the host state).
/// Each eye's field of view as angles (left, right, up, down), the IPD in meters, and each eye's
/// full size when the headset is one whose panel is known (else the size saved before stays).
pub fn save_headset_optics(directory: &std::path::Path, fov: &[[f32; 4]; 2], ipd_m: f32, eye_size: Option<(u32, u32)>) {
    let path = directory.join("headset_optics.txt");
    let eye_size = eye_size.or_else(|| {
        let saved = std::fs::read_to_string(&path).ok()?;
        let mut numbers = saved.lines().nth(3)?.split_whitespace().map(|n| n.parse::<u32>().ok());
        Some((numbers.next()??, numbers.next()??))
    });
    let mut contents = format!(
        "{} {} {} {}\n{} {} {} {}\n{}\n",
        fov[0][0], fov[0][1], fov[0][2], fov[0][3], fov[1][0], fov[1][1], fov[1][2], fov[1][3], ipd_m
    );
    if let Some((width, height)) = eye_size {
        contents += &format!("{width} {height}\n");
    }
    match std::fs::write(&path, contents) {
        Ok(()) => log::info!("saved headset optics to {}", path.display()),
        Err(e) => log::warn!("cannot save headset optics to {}: {e}", path.display()),
    }
}
