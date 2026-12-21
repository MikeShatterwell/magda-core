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
    pub style: usize,
    pub focus: bool,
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
        // Keep the newest spectrum live between 24 Hz history samples.
        if data["uiPulse"] == false && !self.history.is_empty() {
            self.history.pop_front();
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
        let floor = if self.scope { 0.70 } else { 0.94 };
        match self.style {
            1 => self.halo(c, floor, strength),
            2 => self.heatmap(c, floor, strength),
            3 => self.phase(c, floor, strength),
            _ => self.trails(c, floor, strength),
        }
        if self.scope {
            self.stereo(c, strength);
        }
    }
    fn trails(&self, c: &mut Canvas, floor: f32, strength: f32) {
        let (width, h) = (c.w as f32, c.h as f32);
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
    }
    fn stereo(&self, c: &mut Canvas, strength: f32) {
        let (width, h) = (c.w as f32, c.h as f32);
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

pub(super) struct Dial {
    pub key: String,
    pub x: i32,
    pub y: i32,
    pub size: i32,
    pub value: f32,
    pub group: usize,
}
impl Canvas<'_> {
    fn dial(&mut self, value: f32, accent: Ink) {
        use std::f32::consts::PI;
        let radius = self.w as f32 * 0.5;
        let sweep = 1.5 * PI;
        let angle = (value - 0.5) * sweep;
        let (sin, cos) = angle.sin_cos();
        // Sample a chamfered cap, recessed track and antialiased value arc.
        for y in 0..self.h {
            let dy = (y as f32 + 0.5 - radius) / radius;
            for x in 0..self.w {
                let dx = (x as f32 + 0.5 - radius) / radius;
                let r = (dx * dx + dy * dy).sqrt();
                if r > 1. {
                    continue;
                }
                let edge = |d: f32| (0.5 - d * radius).clamp(0., 1.);
                let theta = dx.atan2(-dy);
                if theta.abs() <= sweep * 0.5 {
                    let light = if theta <= angle { 1. } else { 0. };
                    let ring = (r - 0.83).abs();
                    self.blend(x, y, accent, light * 0.19 * (1. - ring * 6.).max(0.));
                    self.blend(
                        x,
                        y,
                        mix([58., 76., 97.], accent, light),
                        edge(ring - 0.046),
                    );
                }
                if r < 0.72 {
                    let highlight = (0.46 - dy * 0.65 - dx * 0.32).clamp(0., 1.);
                    let metal = mix([19., 29., 43.], [72., 91., 116.], highlight);
                    self.blend(x, y, [6., 11., 20.], edge(r - 0.68));
                    self.blend(
                        x,
                        y,
                        mix([33., 43., 58.], [138., 155., 179.], highlight),
                        edge(r - 0.61),
                    );
                    self.blend(x, y, metal, edge(r - 0.56));
                    let along = dx * sin - dy * cos;
                    let across = dx * cos + dy * sin;
                    let end = along - along.clamp(0.19, 0.48);
                    let dist = (across * across + end * end).sqrt();
                    self.blend(x, y, mix(accent, [255.; 3], 0.35), edge(dist - 0.045));
                }
            }
        }
    }
}
impl Workspace {
    pub(super) fn shade_dials(&mut self) {
        if self.frame.len() != self.w as usize * self.h as usize * 4 {
            return;
        }
        let hint = self
            .doc
            .element_by_id("hint")
            .and_then(|k| self.doc.element_rect(k));
        for d in &self.dials {
            let (x, y, w) = (d.x, d.y, d.size);
            if x < 0
                || y < 0
                || x + w > self.w
                || y + w > self.h
                || !d.value.is_finite()
                || self.target((x + w / 2) as f64, (y + w / 2) as f64) != d.key
                || hint.is_some_and(|r| {
                    r.w > 0.
                        && r.h > 0.
                        && r.x < (x + w) as f32
                        && r.x + r.w > x as f32
                        && r.y < (y + w) as f32
                        && r.y + r.h > y as f32
                })
            {
                continue;
            }
            let stride = self.w as usize * 4;
            let offset = y as usize * stride + x as usize * 4;
            let mut c = Canvas {
                frame: &mut self.frame[offset..],
                stride,
                w,
                h: w,
            };
            let ink = [
                MINT,
                ICE,
                MINT,
                GOLD,
                [197., 163., 255.],
                [255., 218., 132.],
                [164., 189., 220.],
            ][d.group];
            c.dial(d.value, ink);
        }
    }
}

impl Visuals {
    fn halo(&self, c: &mut Canvas, floor: f32, strength: f32) {
        let cy = c.h as f32 * (floor + 0.03) * 0.5;
        let radius = (c.w as f32 * 0.47).min(cy * 0.93);
        let cx = c.w as f32 * 0.5;
        let steps = (radius * 3.6).clamp(160., 1500.) as i32;
        for i in 0..steps {
            let u = i as f32 / steps as f32;
            let (sin, cos) = (u * std::f32::consts::TAU).sin_cos();
            let freq = 1. - (2. * u - 1.).abs();
            let tone = if freq < 0.5 {
                mix(MINT, ICE, freq * 2.)
            } else {
                mix(ICE, ROSE, 2. * freq - 1.)
            };
            for (age, line) in self.history.iter().enumerate().step_by(3).rev() {
                let level = sample(line, freq).clamp(0., 1.);
                let fade = 1. - age as f32 / 33.;
                let r = radius * (0.10 + 0.19 * fade + 0.70 * level * level * fade);
                let x = cx + r * sin;
                let y = cy - r * cos;
                if age == 0 {
                    let start = radius * 0.29;
                    for j in 0..((r - start).max(0.) as i32) {
                        let d = j as f32;
                        c.blend(
                            (cx + (r - d) * sin) as i32,
                            (cy - (r - d) * cos) as i32,
                            tone,
                            strength * (0.35 - 0.29 * d / (r - start).max(1.)),
                        );
                    }
                }
                c.trace(
                    x as i32,
                    y - 0.7,
                    y + 0.7,
                    tone,
                    strength * fade * (0.27 + 0.73 * level),
                    if age == 0 { 8 } else { 2 },
                );
            }
        }
    }
    fn heatmap(&self, c: &mut Canvas, floor: f32, strength: f32) {
        let height = (c.h as f32 * floor) as i32;
        let palette: [Ink; 256] = std::array::from_fn(|i| {
            let stops = [
                [10., 18., 34.],
                [38., 47., 105.],
                [48., 144., 183.],
                MINT,
                GOLD,
                ROSE,
            ];
            let t = i as f32 / 255. * 5.;
            let band = (t as usize).min(4);
            mix(stops[band], stops[band + 1], t - band as f32)
        });
        // Interpolate the 96 measured bins across each column once per captured spectrum.
        for x in 0..c.w {
            let u = x as f32 / (c.w - 1).max(1) as f32;
            let mut last = None;
            for (age, line) in self.history.iter().enumerate() {
                let value = sample(line, u).clamp(0., 1.);
                let prior = last.unwrap_or(value);
                let start = height - age as i32 * height / 32;
                let end = height - (age + 1) as i32 * height / 32;
                for y in end..start {
                    let t = (start - y) as f32 / (start - end).max(1) as f32;
                    let v = prior + (value - prior) * t;
                    c.blend(x, y, palette[(v * 255.) as usize], strength);
                }
                last = Some(value);
            }
        }
    }
    fn phase(&self, c: &mut Canvas, floor: f32, strength: f32) {
        let [left, right] = self.samples.as_slice() else {
            return;
        };
        let (cx, cy) = (c.w as f32 * 0.5, c.h as f32 * floor * 0.5);
        let r = cx.min(cy) * 0.94;
        for j in -(r as i32)..=r as i32 {
            c.blend(cx as i32 + j, cy as i32, ICE, 0.22);
            c.blend(cx as i32, cy as i32 + j, ICE, 0.22);
        }
        for n in 1..=4 {
            for j in 0..900 {
                let (s, t) = (j as f32 * std::f32::consts::TAU / 900.).sin_cos();
                let rr = r * n as f32 / 4.;
                c.blend((cx + rr * s) as i32, (cy + rr * t) as i32, ICE, 0.17);
            }
        }
        let mut prior: Option<(f32, f32)> = None;
        for (i, (&l, &rgt)) in left.iter().zip(right).enumerate() {
            let x = cx + (l - rgt) * 0.5 * r;
            let y = cy - (l + rgt) * 0.5 * r;
            if let Some((x0, y0)) = prior {
                let count = ((x - x0).abs().max((y - y0).abs()).ceil() as i32).clamp(1, 512);
                let tone = mix(MINT, ROSE, (l - rgt).abs().min(1.));
                let a = strength * (0.19 + 0.78 * i as f32 / 256.);
                for j in 0..count {
                    let t = j as f32 / count as f32;
                    let (px, py) = ((x0 + (x - x0) * t) as i32, (y0 + (y - y0) * t) as i32);
                    for dx in -2i32..=2 {
                        c.trace(
                            px + dx,
                            py as f32,
                            py as f32,
                            tone,
                            if dx == 0 { a } else { a * 0.16 },
                            5,
                        );
                    }
                }
            }
            prior = Some((x, y));
        }
    }
}
