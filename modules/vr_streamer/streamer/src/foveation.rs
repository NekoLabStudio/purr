//! Steam Link mode 1. Each eye has a half-resolution base on the left and a
//! native-resolution inset on the right. The receiver composites the layers.
use crate::shared_frames::PixelFormat;

pub type Insets = [[u16; 4]; 2];

pub fn inset(width: usize, height: usize, angles: [f32; 4], gaze: [f32; 3]) -> [u16; 4] {
    let [left, right, up, down] = angles.map(f32::tan);
    let [x, y, z] = gaze;
    let (tx, ty) = if z < -0.001 { (x / -z, y / -z) } else { (0.0, 0.0) };
    let start = |fraction: f32, size: usize| {
        let centre = if fraction.is_finite() { fraction } else { 0.5 };
        (((centre - 0.25).clamp(0.0, 0.5) * size as f32).round() as u16) & !1
    };
    [start((tx - left) / (right - left), width), start((up - ty) / (up - down), height), width as u16, height as u16]
}

pub fn pack(src: &[u8], stride: usize, dst: &mut [u8], pitch: usize, rect: [u16; 4], format: PixelFormat) {
    let [x, y, w, h] = rect.map(usize::from);
    for row in 0..h / 2 {
        let first = row * 2 * stride;
        let top = &src[first..first + w * 4];
        let bottom = &src[first + stride..first + stride + w * 4];
        let output = &mut dst[row * pitch..row * pitch + w * 4];
        let (base, detail) = output.split_at_mut(w * 2);
        let start = (row + y) * stride + x * 4;
        detail.copy_from_slice(&src[start..start + w * 2]);
        // Average each 2x2 block before decimating to avoid aliasing in the periphery.
        for ((a, b), pixel) in top.chunks_exact(8).zip(bottom.chunks_exact(8)).zip(base.chunks_exact_mut(4)) {
            for i in 0..4 {
                pixel[i] = ((a[i] as u16 + a[4+i] as u16 + b[i] as u16 + b[4+i] as u16 + 2) >> 2) as u8;
            }
        }
        if matches!(format, PixelFormat::Rgba8) {
            for pixel in output.chunks_exact_mut(4) {
                pixel.swap(0, 2);
            }
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn centre_and_clipped_gaze() {
        let fov = [ -0.7853982, 0.7853982, 0.7853982, -0.7853982 ];
        assert_eq!(inset(1024, 768, fov, [0.; 3]), [256, 192, 1024, 768]);
        assert_eq!(inset(1024, 768, fov, [1., 1., -1.]), [512, 0, 1024, 768]);
    }

    #[test]
    fn half_base_and_full_detail_with_padding() {
        let src: Vec<u8> = (0..40).collect();
        let mut dst = [0; 20];
        pack(&src, 20, &mut dst, 20, [2, 0, 4, 2], PixelFormat::Bgra8);
        assert_eq!(&dst[..8], &[12,13,14,15,20,21,22,23]);
        assert_eq!(&dst[8..16], &src[8..16]);
        assert_eq!(&dst[16..], &[0;4]);
    }

    #[test]
    #[ignore]
    fn measure_packing() {
        let (w, h) = (2240, 2400);
        let src = vec![27u8; w*h*4];
        let mut dst = vec![0u8; w*h*2];
        for format in [PixelFormat::Bgra8, PixelFormat::Rgba8] {
            let start = std::time::Instant::now();
            for _ in 0..200 {
                pack(std::hint::black_box(&src), w*4, std::hint::black_box(&mut dst), w*4, [560,600,w as u16,h as u16], format);
            }
            eprintln!("{format:?}: {:.2} ms per stereo frame", start.elapsed().as_secs_f64()*10.0);
        }
    }
}
