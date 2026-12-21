// SPDX-License-Identifier: GPL-3.0-or-later
//! Bounded software shaders for Ruin's opaque BGRA surface. Input is the
//! existing UI telemetry only. No synthetic animation clock or audio callback.
use super::*;
use std::collections::VecDeque;

type Ink = [f32; 3];
const ICE: Ink = [100., 178., 255.];
const MINT: Ink = [94., 245., 208.];
const GOLD: Ink = [255., 171., 103.];
const ROSE: Ink = [255., 108., 144.];

fn mix(a: Ink, b: Ink, t: f32) -> Ink {
    std::array::from_fn(|i| a[i] + (b[i] - a[i]) * t)
}
fn sample<const N: usize>(line: &[f32; N], u: f32) -> f32 {
    let pos = u.clamp(0., 1.) * (N - 1) as f32;
    let i = pos as usize;
    let t = pos - i as f32;
    let a = line[i];
    let b = line[(i + 1).min(N - 1)];
    let l = line[i.saturating_sub(1)];
    let r = line[(i + 2).min(N - 1)];
    a + 0.5 * t * (b - l + t * (2. * l - 5. * a + 4. * b - r + t * (3. * (a - b) + r - l)))
}

#[derive(Default)]
pub(super) struct Visuals {
    history: VecDeque<[f32; 96]>,
    samples: Vec<[f32; 256]>,
    peaks: VecDeque<[f32; 2]>,
    pub dirty: bool,
    pub dim: bool,
    pub scope: bool,
}
impl Visuals {
    pub fn new() -> Self {
        Self {
            scope: true,
            ..Default::default()
        }
    }
    pub fn meter(&mut self, master: &V) {
        let pair = ["peakL", "peakR"].map(|k| {
            if master["available"] == false {
                0.
            } else {
                n(&master[k]).clamp(0., 1.25) as f32
            }
        });
        if pair == [0.; 2] && self.peaks.is_empty() {
            return;
        }
        self.peaks.push_back(pair);
        if self.peaks.len() > 72 {
            self.peaks.pop_front();
        }
        if self.peaks.iter().all(|p| *p == [0.; 2]) {
            self.peaks.clear();
        }
        self.dirty = true;
    }
    pub fn active(&self) -> bool {
        !self.history.is_empty()
    }
    pub fn read(&mut self, data: &V) {
        let mut line = [0.; 96];
        for (v, d) in line.iter_mut().zip(rows(&data["values"])) {
            *v = ((d.as_f64().unwrap_or(-90.) + 90.) / 90.).clamp(0., 1.) as f32;
        }
        let wave = rows(&data["wave"]);
        let quiet = line.iter().all(|&v| v < 0.001) && wave.iter().all(|v| n(v) == 0.);
        if quiet && !self.active() {
            return;
        }
        self.samples.resize(2, [0.; 256]);
        for (ch, lane) in self.samples.iter_mut().enumerate() {
            for (i, v) in lane.iter_mut().enumerate() {
                *v = wave
                    .get(i * 2 + ch)
                    .map_or(0., |d| (n(d) / 32767.).clamp(-1., 1.) as f32);
            }
        }
        self.history.push_front(line);
        self.history.truncate(32);
        if quiet
            && self
                .history
                .iter()
                .all(|row| row.iter().all(|&v| v < 0.001))
        {
            self.history.clear();
        }
        self.dirty = true;
    }
    pub fn clear(&mut self) {
        self.history.clear();
        self.samples.clear();
        self.dirty = true;
    }
    fn miniature(&self, c: &mut Canvas) {
        c.ground(false);
        let center = (c.h - 1) as f32 * 0.5;
        let span = (c.w - 13).max(2);
        for x in 0..span {
            let recency = (span - 1 - x) as f32 / (span - 1) as f32;
            let f = recency * 71.;
            let age = f as usize;
            for (i, sign) in [-1., 1.].into_iter().enumerate() {
                let peak = |a| self.peaks.iter().rev().nth(a).map_or(0., |p| p[i]);
                let p = peak(age) + (peak(age + 1) - peak(age)) * f.fract();
                let amp = p.sqrt().min(1.) * (center - 1.);
                let ink = if p >= 1. {
                    ROSE
                } else if p > 0.79 {
                    GOLD
                } else if i == 0 {
                    MINT
                } else {
                    ICE
                };
                let alpha = 0.9 - recency * 0.5;
                for j in 0..=amp as i32 {
                    c.blend(
                        x,
                        (center + sign * j as f32) as i32,
                        ink,
                        alpha * (0.14 + 0.38 * j as f32 / amp.max(1.)),
                    );
                }
                c.blend(
                    x,
                    (center + sign * amp) as i32,
                    ink,
                    if amp > 0. { alpha } else { 0.14 },
                );
            }
        }
        for (channel, peak) in self
            .peaks
            .back()
            .copied()
            .unwrap_or_default()
            .into_iter()
            .enumerate()
        {
            let height = c.h as f32;
            let level = |v: f32| ((v.max(0.001).log10() + 3.) / 3.).clamp(0., 1.) * height;
            let hold = self
                .peaks
                .iter()
                .rev()
                .take(16)
                .map(|p| p[channel])
                .fold(0., f32::max);
            for j in 0..c.h {
                let lit = (j as f32) < level(peak);
                let marker = hold > 0.001 && j == (level(hold).ceil() as i32 - 1);
                let ink = if j >= c.h - 2 {
                    ROSE
                } else if j >= c.h - 5 {
                    GOLD
                } else {
                    MINT
                };
                for x in 0..3 {
                    c.blend(
                        span + 4 + channel as i32 * 5 + x,
                        c.h - j - 1,
                        ink,
                        if marker {
                            1.
                        } else if lit {
                            0.73
                        } else {
                            0.1
                        },
                    );
                }
            }
        }
    }
    fn panorama(&self, c: &mut Canvas) {
        c.ground(true);
        let strength = if self.dim { 0.48 } else { 1. };
        let h = c.h as f32;
        let width = c.w as f32;
        let floor = if self.scope { 0.70 } else { 0.94 };
        for (age, row) in self.history.iter().enumerate().rev() {
            let depth = age as f32 / 32.;
            let base = h * (floor - depth * 0.32);
            let pad = (width * (0.025 + depth * 0.122)) as i32;
            let mut prev = None;
            for x in pad..c.w - pad {
                let u = (x - pad) as f32 / (c.w - 2 * pad - 1).max(1) as f32;
                let v = sample(row, u).clamp(0., 1.);
                let energy = v * v;
                let y = base - h * energy * (floor - 0.09 - depth * 0.32);
                let ink = if u < 0.53 {
                    mix(ICE, MINT, u / 0.53)
                } else {
                    mix(MINT, GOLD, (u - 0.53) / 0.47)
                };
                let ink = mix(ink, ROSE, ((v - 0.87) * 6.).clamp(0., 1.));
                let a = strength * (1. - 0.87 * depth) * (0.27 + 0.73 * v);
                if age == 0 {
                    for iy in y as i32..=base as i32 {
                        let fall = (iy as f32 - y) / (base - y).max(1.);
                        c.blend(x, iy, ink, (0.23 + energy * 0.28) * (1. - fall) * strength);
                    }
                }
                c.trace(
                    x,
                    prev.unwrap_or(y),
                    y,
                    ink,
                    a,
                    if age == 0 { 10 } else { 2 },
                );
                prev = Some(y);
            }
        }
        if self.scope {
            let mid = h * 0.856;
            for (i, ch) in self.samples.iter().enumerate() {
                let mut prev = None;
                for x in 0..c.w {
                    let v = sample(ch, x as f32 / (width - 1.)).clamp(-1., 1.);
                    let y = mid - v * h * 0.119;
                    c.trace(
                        x,
                        prev.unwrap_or(y),
                        y,
                        if i == 0 { MINT } else { GOLD },
                        strength * 0.9,
                        6,
                    );
                    prev = Some(y);
                }
            }
        }
    }
}
struct Canvas<'a> {
    frame: &'a mut [u8],
    stride: usize,
    w: i32,
    h: i32,
}
impl Canvas<'_> {
    fn ground(&mut self, grid: bool) {
        for y in 0..self.h {
            let t = y as f32 / self.h as f32;
            let light = 1. - (2. * t - 1.).powi(2);
            let color = [
                (26. + 12. * light) as u8,
                (16. + 9. * light) as u8,
                (7. + 5. * light) as u8,
                255,
            ];
            let start = y as usize * self.stride;
            for p in self.frame[start..start + self.w as usize * 4].chunks_exact_mut(4) {
                p.copy_from_slice(&color);
            }
        }
        if grid {
            for x in (20..self.w).step_by(32) {
                for y in (16..self.h).step_by(24) {
                    self.blend(x, y, ICE, 0.19);
                }
            }
        }
    }
    #[inline]
    fn blend(&mut self, x: i32, y: i32, ink: Ink, a: f32) {
        if x < 0 || y < 0 || x >= self.w || y >= self.h {
            return;
        }
        let idx = y as usize * self.stride + x as usize * 4;
        for (p, v) in self.frame[idx..idx + 3]
            .iter_mut()
            .zip(ink.into_iter().rev())
        {
            *p = (*p as f32 + (v - *p as f32) * a) as u8;
        }
    }
    fn trace(&mut self, x: i32, from: f32, to: f32, ink: Ink, a: f32, halo: i32) {
        let lo = from.min(to);
        let hi = from.max(to);
        for y in (lo as i32 - halo).max(0)..=(hi as i32 + halo).min(self.h - 1) {
            let d = (lo - y as f32).max(y as f32 - hi).max(0.);
            let glow = (1. - d / halo as f32).max(0.).powi(3);
            self.blend(
                x,
                y,
                ink,
                a * (0.68 * (1.25 - d).clamp(0., 1.) + 0.32 * glow),
            );
        }
    }
}

impl Workspace {
    pub(super) fn shade(&mut self) {
        let large = self.monitor.as_ref().is_some_and(|m| m.mode == 3);
        let name = if large { "visualCanvas" } else { "miniScope" };
        let Some(r) = self
            .doc
            .element_by_id(name)
            .and_then(|k| self.doc.element_rect(k))
        else {
            return;
        };
        let (mut x, y, mut w, h) = (
            r.x.round() as i32 + 3,
            r.y.round() as i32 + 3,
            r.w.round() as i32 - 6,
            r.h.round() as i32 - 6,
        );
        if !large {
            if !self.visible_control(name) {
                return;
            }
            x += 48;
            w -= 48;
        }
        if w < 20
            || h < 8
            || x < 0
            || y < 0
            || x + w > self.w
            || y + h > self.h
            || self.frame.len() != self.w as usize * self.h as usize * 4
        {
            return;
        }
        if let Some(t) = self
            .doc
            .element_by_id("hint")
            .and_then(|k| self.doc.element_rect(k))
            && t.w > 0.
            && t.h > 0.
            && t.x < r.x + r.w
            && t.y < r.y + r.h
            && t.x + t.w > r.x
            && t.y + t.h > r.y
        {
            return;
        }
        let stride = self.w as usize * 4;
        let offset = y as usize * stride + x as usize * 4;
        let mut c = Canvas {
            frame: &mut self.frame[offset..],
            stride,
            w,
            h,
        };
        if large {
            self.visuals.panorama(&mut c);
        } else {
            self.visuals.miniature(&mut c);
        }
    }
}
