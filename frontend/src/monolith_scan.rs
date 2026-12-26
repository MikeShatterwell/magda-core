// SPDX-License-Identifier: GPL-3.0-or-later
//! Reads a monolith recording on its own thread and describes each sound in it.
use std::{
    fs::File,
    io::{Read, Seek, SeekFrom},
    sync::{
        Arc,
        atomic::{AtomicBool, Ordering},
        mpsc::{self, Receiver},
    },
    thread::{self, JoinHandle},
};

pub(super) const BARS: usize = 96;
pub(super) const BANDS: usize = 8;
/// How loud each band is over a sound, from its start to its end.
pub(super) type Tones = [[f32; BANDS]; BARS];
/// What one sound looks like. Everything runs from 0 to 1, with peaks as recorded.
#[derive(Clone)]
pub(super) struct Shape {
    pub peaks: [f32; BARS],
    pub level: f32,
    pub bright: f32,
    pub tones: Tones,
}
pub(super) struct Scan {
    stop: Arc<AtomicBool>,
    reply: Receiver<Vec<Option<Shape>>>,
    thread: Option<JoinHandle<()>>,
}
impl Scan {
    /// Read spans in seconds, sorted by file. One that cannot be read answers nothing.
    pub fn start(jobs: Vec<(String, f64, f64)>) -> Option<Self> {
        let stop = Arc::new(AtomicBool::new(false));
        let (out, reply) = mpsc::channel();
        let quit = stop.clone();
        let thread = thread::Builder::new()
            .name("MAGDA monolith".into())
            .spawn(move || {
                let mut list = Vec::with_capacity(jobs.len());
                for part in jobs.chunk_by(|a, b| a.0 == b.0) {
                    match shapes(part, &quit) {
                        Some(found) => list.extend(found.into_iter().map(Some)),
                        None => list.resize(list.len() + part.len(), None),
                    }
                    if quit.load(Ordering::Relaxed) {
                        return;
                    }
                }
                let _ = out.send(list);
            })
            .ok()?;
        Some(Self {
            stop,
            reply,
            thread: Some(thread),
        })
    }
    pub fn poll(&self) -> Option<Vec<Option<Shape>>> {
        self.reply.try_recv().ok()
    }
}
impl Drop for Scan {
    fn drop(&mut self) {
        // The host may unload this DLL after destroying the workspace.
        self.stop.store(true, Ordering::Relaxed);
        if let Some(t) = self.thread.take() {
            let _ = t.join();
        }
    }
}

/// Splits a sound into bands a little over an octave apart.
struct Filters([[f32; 5]; BANDS]);
impl Filters {
    fn new(rate: f64) -> Self {
        Self(std::array::from_fn(|k| {
            let hertz = (48. * 2.13f64.powi(k as i32)).min(rate * 0.45);
            let g = (std::f64::consts::PI * hertz / rate).tan();
            let a = 1. / (1. + g * (g + 1.1));
            [a as f32, (g * a) as f32, (g * g * a) as f32, 0., 0.]
        }))
    }
    fn power(&mut self, v: f32) -> [f32; BANDS] {
        std::array::from_fn(|k| {
            let [a, b, c, one, two] = &mut self.0[k];
            let rest = v - *two;
            let middle = *a * *one + *b * rest;
            let low = *two + *b * *one + *c * rest;
            // Too small to hear, and slow to compute with.
            let clean = |v: f32| if v.abs() < 1e-15 { 0. } else { v };
            *one = clean(2. * middle - *one);
            *two = clean(2. * low - *two);
            middle * middle
        })
    }
}

struct Wave {
    channels: usize,
    rate: f64,
    /// Bytes in one channel of one frame.
    width: usize,
    from: u64,
    count: u64,
}
fn open(file: &mut File) -> Option<Wave> {
    let mut head = [0; 12];
    file.read_exact(&mut head).ok()?;
    if &head[8..] != b"WAVE" {
        return None;
    }
    let word = |b: &[u8]| u16::from_le_bytes([b[0], b[1]]) as usize;
    let long = |b: &[u8]| u32::from_le_bytes([b[0], b[1], b[2], b[3]]);
    let mut format = None;
    loop {
        let mut chunk = [0; 8];
        file.read_exact(&mut chunk).ok()?;
        let (size, at) = (long(&chunk[4..]) as u64, file.stream_position().ok()?);
        if &chunk[..4] == b"fmt " {
            let mut f = [0; 16];
            file.read_exact(&mut f).ok()?;
            format = Some((word(&f[2..]), long(&f[4..]) as f64, word(&f[14..]) / 8));
        }
        if &chunk[..4] == b"data" {
            let (channels, rate, width) = format?;
            let fits = (1..=8).contains(&channels) && (2..=4).contains(&width) && rate >= 1.;
            return fits.then(|| Wave {
                channels,
                rate,
                width,
                from: at,
                count: size / (channels * width) as u64,
            });
        }
        file.seek(SeekFrom::Start(at + size + size % 2)).ok()?;
    }
}
/// Outline, loudness and brightness of each span of one WAV file.
fn shapes(spans: &[(String, f64, f64)], stop: &AtomicBool) -> Option<Vec<Shape>> {
    let mut file = File::open(&spans.first()?.0).ok()?;
    let Wave {
        channels,
        rate,
        width,
        from,
        count,
    } = open(&mut file)?;
    let frame = channels * width;
    let read = |b: &[u8]| match width {
        2 => i16::from_le_bytes([b[0], b[1]]) as f32 / 32768.,
        3 => (i32::from_le_bytes([0, b[0], b[1], b[2]]) >> 8) as f32 / 8388608.,
        _ => f32::from_le_bytes([b[0], b[1], b[2], b[3]]),
    };
    let mut list = Vec::with_capacity(spans.len());
    let mut bytes = vec![0; frame * 8192];
    for &(_, start, end) in spans {
        let first = ((start * rate) as u64).min(count);
        let total = ((end * rate) as u64).min(count).saturating_sub(first);
        file.seek(SeekFrom::Start(from + first * frame as u64))
            .ok()?;
        let mut peaks = [0f32; BARS];
        let mut tones = [[0f32; BANDS]; BARS];
        let mut filters = Filters::new(rate);
        let (mut power, mut rise, mut last, mut i) = (0f64, 0f64, 0f32, 0u64);
        while i < total {
            if stop.load(Ordering::Relaxed) {
                return None;
            }
            let part = &mut bytes[..(total - i).min(8192) as usize * frame];
            file.read_exact(part).ok()?;
            for f in part.chunks_exact(frame) {
                let v = f.chunks_exact(width).map(read).sum::<f32>() / channels as f32;
                let v = if v.is_finite() { v } else { 0. };
                let at = (i * BARS as u64 / total) as usize;
                peaks[at] = peaks[at].max(v.abs());
                for (sum, power) in tones[at].iter_mut().zip(filters.power(v)) {
                    *sum += power;
                }
                power += (v * v) as f64;
                rise += ((v - last) * (v - last)) as f64;
                last = v;
                i += 1;
            }
        }
        let rms = (power / total.max(1) as f64).sqrt();
        // How fast the wave moves for its size stands for its centre frequency.
        let hertz = (rise / power.max(1e-12)).sqrt() * rate / std::f64::consts::TAU;
        let each = (total as f32 / BARS as f32).max(1.);
        for v in tones.iter_mut().flatten() {
            *v = (*v / each).sqrt();
        }
        list.push(Shape {
            peaks,
            tones,
            level: ((20. * rms.max(1e-6).log10() + 36.) / 30.).clamp(0., 1.) as f32,
            bright: ((hertz.max(1.) / 150.).log2() / 5.5).clamp(0., 1.) as f32,
        });
    }
    Some(list)
}
