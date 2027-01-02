// SPDX-License-Identifier: GPL-3.0-or-later
//! Bounded software shaders for Ruin's opaque BGRA surface. Input is the
//! existing UI telemetry only. No synthetic animation clock or audio callback.
use super::*;
use std::collections::VecDeque;

pub(super) type Ink = [f32; 3];
pub(super) const ICE: Ink = [100., 178., 255.];
pub(super) const MINT: Ink = [94., 245., 208.];
pub(super) const GOLD: Ink = [255., 171., 103.];
pub(super) const ROSE: Ink = [255., 108., 144.];

pub(super) fn mix(a: Ink, b: Ink, t: f32) -> Ink {
    std::array::from_fn(|i| a[i] + (b[i] - a[i]) * t)
}
pub(super) fn sample<const N: usize>(line: &[f32; N], u: f32) -> f32 {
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
    pub style: usize,
}
impl Visuals {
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
    /// The newest master spectrum, silent when nothing is playing.
    pub fn line(&self) -> [f32; 96] {
        self.history.front().copied().unwrap_or([0.; 96])
    }
    pub fn read(&mut self, data: &V, pulse: bool) {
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
        if !pulse && !self.history.is_empty() {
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
    pub fn panorama(&self, c: &mut Canvas) {
        c.ground(true);
        if self.style == 2 {
            self.halo(c, 0.94);
        } else {
            self.trails(c, 0.94);
        }
    }
    fn trails(&self, c: &mut Canvas, floor: f32) {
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
                let a = (1. - 0.87 * depth) * (0.27 + 0.73 * v);
                if age == 0 {
                    for iy in y as i32..=base as i32 {
                        let fall = (iy as f32 - y) / (base - y).max(1.);
                        c.blend(x, iy, ink, (0.23 + energy * 0.28) * (1. - fall));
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
    pub fn stereo(&self, c: &mut Canvas, mid: f32, reach: f32) {
        let width = c.w as f32;
        for (i, ch) in self.samples.iter().enumerate() {
            let mut prev = None;
            for x in 0..c.w {
                let v = sample(ch, x as f32 / (width - 1.)).clamp(-1., 1.);
                let y = mid - v * reach;
                c.trace(
                    x,
                    prev.unwrap_or(y),
                    y,
                    if i == 0 { MINT } else { GOLD },
                    0.9,
                    6,
                );
                prev = Some(y);
            }
        }
    }
}
pub(super) struct Canvas<'a> {
    frame: &'a mut [u8],
    stride: usize,
    pub w: i32,
    pub h: i32,
}
impl<'a> Canvas<'a> {
    /// Over a picture of its own.
    pub fn over(frame: &'a mut [u8], w: i32, h: i32) -> Self {
        let stride = w as usize * 4;
        Self {
            frame,
            stride,
            w,
            h,
        }
    }
}
impl Canvas<'_> {
    pub fn ground(&mut self, grid: bool) {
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
    /// Split into rows for several threads, each with the row it starts at.
    pub fn bands(&mut self, count: i32) -> Vec<(i32, Canvas<'_>)> {
        let (tall, stride) = ((self.h / count).max(1), self.stride);
        let (w, h) = (self.w, self.h);
        let parts = self.frame.chunks_mut(tall as usize * stride);
        let starts = (0..h).step_by(tall as usize);
        starts
            .zip(parts)
            .map(|(top, frame)| {
                let h = tall.min(h - top);
                let part = Canvas {
                    frame,
                    stride,
                    w,
                    h,
                };
                (top, part)
            })
            .collect()
    }
    pub fn copy(&self) -> Vec<u8> {
        let wide = self.w as usize * 4;
        let rows = (0..self.h as usize).map(|y| &self.frame[y * self.stride..][..wide]);
        rows.flatten().copied().collect()
    }
    pub fn put(&mut self, pixels: &[u8]) {
        let wide = self.w as usize * 4;
        for (y, row) in pixels.chunks_exact(wide).enumerate() {
            self.frame[y * self.stride..][..wide].copy_from_slice(row);
        }
    }
    #[inline]
    pub fn set(&mut self, x: i32, y: i32, ink: Ink) {
        let idx = y as usize * self.stride + x as usize * 4;
        self.frame[idx..idx + 3].copy_from_slice(&[ink[2] as u8, ink[1] as u8, ink[0] as u8]);
    }
    #[inline]
    pub fn blend(&mut self, x: i32, y: i32, ink: Ink, a: f32) {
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
    pub fn trace(&mut self, x: i32, from: f32, to: f32, ink: Ink, a: f32, halo: i32) {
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

type Bounds = (i32, i32, i32, i32);
impl Workspace {
    pub(super) fn area(&self, name: &str) -> Option<Bounds> {
        let r = self.doc.element_rect(self.doc.element_by_id(name)?)?;
        (r.w > 0. && r.h > 0.).then(|| {
            (
                r.x.round() as i32,
                r.y.round() as i32,
                r.w.round() as i32,
                r.h.round() as i32,
            )
        })
    }
    /// Shaders paint over the finished document, so whatever floats above a
    /// panel is put back afterwards. A dialog in front stops the panel.
    pub(super) fn paint_over(
        &mut self,
        name: &str,
        inset: Bounds,
        draw: impl FnOnce(&Self, &mut Canvas),
    ) {
        let Some((x, y, w, h)) = self.area(name) else {
            return;
        };
        let holes: Vec<_> = ["popup", "hint", "loadingToggle"]
            .iter()
            .filter_map(|n| self.area(n))
            .filter(|b| b.0 < x + w && b.1 < y + h && b.0 + b.2 > x && b.1 + b.3 > y)
            .map(|(l, t, w, h)| {
                let (l, t) = (l.clamp(0, self.w), t.clamp(0, self.h));
                (l, t, w.min(self.w - l), h.min(self.h - t))
            })
            .collect();
        let covered = |px: i32, py: i32| {
            self.context.is_none()
                && !matches!(self.target(px as f64, py as f64), t if t == name || t == "winShut")
                && !holes
                    .iter()
                    .any(|b| px >= b.0 && py >= b.1 && px < b.0 + b.2 && py < b.1 + b.3)
        };
        let (r, b) = (x + w - 2, y + h - 2);
        if [
            (x + w / 2, y + h / 2),
            (x + 1, y + 1),
            (r, y + 1),
            (x + 1, b),
            (r, b),
        ]
        .into_iter()
        .any(|p| covered(p.0, p.1))
        {
            return;
        }
        let (x, y, w, h) = (x + inset.0, y + inset.1, w - inset.2, h - inset.3);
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
        let mut frame = std::mem::take(&mut self.frame);
        let stride = self.w as usize * 4;
        let saved: Vec<_> = holes
            .iter()
            .flat_map(|&(l, t, w, h)| (t..t + h).map(move |y| (l, y, w)))
            .map(|(l, y, w)| {
                let at = y as usize * stride + l as usize * 4;
                (at, frame[at..at + w as usize * 4].to_vec())
            })
            .collect();
        let offset = y as usize * stride + x as usize * 4;
        draw(
            self,
            &mut Canvas {
                frame: &mut frame[offset..],
                stride,
                w,
                h,
            },
        );
        for (at, pixels) in saved {
            frame[at..at + pixels.len()].copy_from_slice(&pixels);
        }
        self.frame = frame;
    }
    pub(super) fn shade(&mut self) {
        self.paint_over("miniScope", (51, 3, 54, 6), |a, c| a.visuals.miniature(c));
        if self.page == Sound {
            for k in 0..8 {
                self.paint_over(&format!("soundView{k}"), (0, 0, 0, 0), |a, c| {
                    a.paint_sound(k, c);
                });
            }
        }
        self.paint_over("eqGraph", (0, 0, 0, 0), |a, c| a.paint_eq(c));
        if self.stone_shown() {
            self.shade_stones();
        }
    }
}

fn touches(a: (i32, i32, i32, i32), b: (i32, i32, i32, i32)) -> bool {
    a.2 > 0 && a.3 > 0 && a.0 < b.0 + b.2 && b.0 < a.0 + a.2 && a.1 < b.1 + b.3 && b.1 < a.1 + a.3
}
/// The group of a dial drawn as iron.
pub(super) const FORGED: usize = 7;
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
    /// Dials blend onto fresh pixels, so a strip that touches one repaints all of it.
    pub(super) fn cover_dials(&mut self) -> Vec<(i32, i32, i32, i32)> {
        if self.strips.is_empty() {
            return vec![];
        }
        for d in &self.dials {
            let area = (d.x, d.y, d.size, d.size);
            let inside = d.x >= 0 && d.y >= 0 && d.x + d.size <= self.w && d.y + d.size <= self.h;
            if inside && self.strips.iter().any(|s| touches(*s, area)) {
                self.strips.push(area);
            }
        }
        self.strips.clone()
    }
    /// Shade every dial, or only those in the areas just painted.
    pub(super) fn shade_dials(&mut self, painted: &[(i32, i32, i32, i32)]) {
        if self.frame.len() != self.w as usize * self.h as usize * 4 {
            return;
        }
        let cards = ["hint", "readout"].map(|name| {
            let k = self.doc.element_by_id(name)?;
            self.doc.element_rect(k)
        });
        // A menu lies over the dials, so its pixels go back on top of them.
        let menu = self.doc.element_by_id("popup");
        let menu = menu.and_then(|k| self.doc.element_rect(k)).map(|r| {
            let (l, t) = ((r.x as i32).max(0), (r.y as i32).max(0));
            let end = ((r.x + r.w).ceil() as i32).min(self.w);
            let rows = t..((r.y + r.h).ceil() as i32).min(self.h);
            let row = |y: i32| ((y * self.w + l) * 4) as usize..((y * self.w + end) * 4) as usize;
            let kept: Vec<_> = rows
                .map(|y| (row(y), self.frame[row(y)].to_vec()))
                .collect();
            kept
        });
        for d in &self.dials {
            let (x, y, w) = (d.x, d.y, d.size);
            let under = self.target((x + w / 2) as f64, (y + w / 2) as f64);
            let behind = menu.is_some() && matches!(input::split(&under).0, "dismiss" | "popup");
            if x < 0
                || y < 0
                || x + w > self.w
                || y + w > self.h
                || !d.value.is_finite()
                || under != d.key && !behind && !under.starts_with("context_")
                || !painted.is_empty() && !painted.iter().any(|s| touches(*s, (x, y, w, w)))
                || cards.iter().flatten().any(|r| {
                    let area = (r.x as i32, r.y as i32, r.w.ceil() as i32, r.h.ceil() as i32);
                    touches(area, (x, y, w, w))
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
            if d.group == FORGED {
                forge::dial(&mut c, d.value);
                continue;
            }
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
        for (at, pixels) in menu.into_iter().flatten() {
            self.frame[at].copy_from_slice(&pixels);
        }
    }
}

impl Visuals {
    fn halo(&self, c: &mut Canvas, floor: f32) {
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
                            0.35 - 0.29 * d / (r - start).max(1.),
                        );
                    }
                }
                c.trace(
                    x as i32,
                    y - 0.7,
                    y + 0.7,
                    tone,
                    fade * (0.27 + 0.73 * level),
                    if age == 0 { 8 } else { 2 },
                );
            }
        }
    }
}
/// Waterfall colours from silence to full scale.
pub(super) fn heat() -> [Ink; 256] {
    std::array::from_fn(|i| {
        let stops = [
            [10., 17., 27.],
            [38., 47., 105.],
            [48., 144., 183.],
            MINT,
            GOLD,
            ROSE,
        ];
        let t = i as f32 / 255. * 5.;
        let band = (t as usize).min(4);
        mix(stops[band], stops[band + 1], t - band as f32)
    })
}
