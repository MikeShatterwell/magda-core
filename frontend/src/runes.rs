// SPDX-License-Identifier: GPL-3.0-or-later
//! The runes on the monolith's face. Each column is a band of the sound being played.
use super::monolith_scan::{BANDS, BARS, Tones};

/// Columns from left to right, and rows from the ground up.
const COLS: usize = BANDS;
const ROWS: usize = 12;
/// How far each pair of columns stands from the crack, in the sculpture's own units.
const ACROSS: [f32; COLS / 2] = [0.20, 0.335, 0.47, 0.605];
const LOW: f32 = -0.98;
const PITCH: (f32, f32) = (0.135, 0.18);
/// Where a shockwave starts, and how far it runs in one frame.
const HEART: f32 = -0.25;
const SPEED: f32 = 0.07;

/// Strokes on a grid two wide and four high.
const FORMS: [&[[f32; 4]]; 14] = [
    &[[0., 0., 0., 4.], [0., 4., 2., 3.], [0., 2.6, 2., 1.6]],
    &[[0., 0., 0., 4.], [2., 0., 2., 4.], [0., 2.8, 2., 1.4]],
    &[[1., 0., 1., 4.], [1., 4., 0., 2.8], [1., 4., 2., 2.8]],
    &[
        [0., 0., 0., 4.],
        [0., 4., 2., 2.9],
        [2., 2.9, 0., 1.9],
        [0., 1.9, 2., 0.],
    ],
    &[[0., 0., 2., 4.], [2., 0., 0., 4.], [1., 0., 1., 4.]],
    &[[0., 4., 0., 1.6], [0., 1.6, 2., 2.6], [2., 2.6, 2., 0.]],
    &[
        [0., 0., 0., 4.],
        [0., 4., 1., 2.8],
        [1., 2.8, 2., 4.],
        [2., 4., 2., 0.],
    ],
    &[[1., 0., 1., 4.], [0., 1.4, 2., 2.6]],
    &[
        [0., 0., 1., 2.],
        [1., 2., 0., 4.],
        [2., 0., 1., 2.],
        [1., 2., 2., 4.],
    ],
    &[[0., 0., 0., 4.], [0., 3.2, 2., 2.2], [2., 2.2, 0., 1.2]],
    &[
        [1., 0., 1., 1.2],
        [1., 1.2, 0., 2.5],
        [0., 2.5, 1., 3.8],
        [1., 3.8, 2., 2.5],
        [2., 2.5, 1., 1.2],
    ],
    &[[0., 0., 0., 4.], [0., 4., 2., 2.6], [2., 2.6, 2., 0.]],
    &[[2., 4., 0., 2.4], [0., 2.4, 2., 1.6], [2., 1.6, 0., 0.]],
    &[[1., 0., 1., 4.], [1., 1.4, 0., 2.8], [1., 1.4, 2., 2.8]],
];

fn mixed(a: usize, b: u32, c: usize) -> usize {
    let mut v = (a as u32).wrapping_mul(0x9e37_79b1) ^ b.wrapping_mul(0x85eb_ca6b);
    v = (v ^ c as u32 ^ (v >> 15)).wrapping_mul(0x2c1b_3c6d);
    v = (v ^ (v >> 12)).wrapping_mul(0x297a_2d39);
    (v ^ (v >> 15)) as usize
}
/// The middle of a rune, in the sculpture's units.
fn place(col: usize, row: usize) -> (f32, f32) {
    let half = COLS / 2;
    let x = if col < half {
        -ACROSS[half - 1 - col]
    } else {
        ACROSS[col - half]
    };
    (x, LOW + row as f32 * PITCH.1)
}
/// Low sounds burn beside the crack and high ones at the edges.
fn band(col: usize) -> usize {
    let half = COLS / 2;
    if col < half {
        (half - 1 - col) * 2
    } else {
        (col - half) * 2 + 1
    }
}

/// What the sound is doing to the stone. It moves on once a frame.
#[derive(Default)]
pub(super) struct Pulse {
    lit: [[f32; ROWS]; COLS],
    form: [[u8; ROWS]; COLS],
    /// How strong the lowest sounds are.
    pub deep: f32,
    /// How far the last shockwave has run, and its strength.
    pub ring: Option<(f32, f32)>,
    /// How far the embers have risen.
    pub drift: f32,
    shown: Option<usize>,
    last: Option<(usize, f32)>,
    loud: f32,
    hits: u32,
}
impl Pulse {
    /// Follow the sound for one frame. Answers whether the stone looks different.
    pub fn beat(
        &mut self,
        shown: usize,
        now: Option<(usize, f32)>,
        loud: f32,
        tones: Option<&Tones>,
    ) -> bool {
        let mut moved = false;
        if self.shown != Some(shown) {
            self.shown = Some(shown);
            // A sound at rest always wears the same runes.
            if now.is_none() {
                self.hits = 0;
                self.carve(shown, |_, _| true);
            }
            moved = true;
        }
        let began = match (now, self.last) {
            (Some(a), Some(b)) => a.0 != b.0 || a.1 + 0.02 < b.1,
            (a, _) => a.is_some(),
        };
        let free = self.ring.is_none_or(|r| r.0 > 0.6);
        if now.is_some() && loud > 0.05 && (began || free && loud > self.loud + 0.16) {
            self.hits += 1;
            self.ring = Some((0., (0.35 + loud * 0.65).min(1.)));
        }
        self.last = now.filter(|_| loud > 0.05 || !began);
        self.loud = loud.max(self.loud * 0.93);
        if let Some((from, power)) = self.ring {
            let to = from + SPEED;
            let passed = |col, row| {
                let (x, y) = place(col, row);
                (from..to).contains(&x.hypot(y - HEART))
            };
            self.carve(shown, passed);
            for (col, runes) in self.lit.iter_mut().enumerate() {
                for (row, v) in runes.iter_mut().enumerate() {
                    if passed(col, row) {
                        *v = v.max(power);
                    }
                }
            }
            self.ring = (to < 2.4).then_some((to, power * 0.955));
            moved = true;
        }
        let heard = |band: usize| match (now, tones) {
            (Some((_, far)), Some(t)) => {
                let at = far.clamp(0., 1.) * (BARS - 1) as f32;
                let i = (at as usize).min(BARS - 2);
                let v = t[i][band] + (t[i + 1][band] - t[i][band]) * (at - i as f32);
                v * (loud * 1.6).min(1.)
            }
            (Some(_), None) => loud * (1. - 0.07 * band as f32),
            _ => 0.,
        };
        let deep = heard(0).max(heard(1));
        let deep = deep.max(self.deep * 0.88);
        moved |= (deep - self.deep).abs() > 0.002;
        self.deep = if deep < 0.004 { 0. } else { deep };
        self.drift += loud * 0.012;
        for (col, runes) in self.lit.iter_mut().enumerate() {
            let band = band(col);
            let level = heard(band);
            // Faintly, a silent stone shows the bands its sound is made of.
            let usual = tones.map_or(0., |t| t.iter().map(|v| v[band]).sum::<f32>() / BARS as f32);
            for (row, v) in runes.iter_mut().enumerate() {
                let fill = |level: f32| (level * ROWS as f32 - row as f32).clamp(0., 1.);
                // The top of a column burns hottest and the runes under it cool.
                let under = (level * ROWS as f32 - row as f32 - 1.).max(0.);
                let crest = 0.34 + 0.66 * (-under * 0.55).exp();
                let goal = (fill(level) * crest).max(fill(usual) * 0.13);
                let speed = if goal > *v { 0.6 } else { 0.13 };
                let step = (goal - *v) * speed;
                if step.abs() > 0.0006 {
                    *v += step;
                    moved = true;
                }
            }
        }
        moved
    }
    fn carve(&mut self, shown: usize, which: impl Fn(usize, usize) -> bool) {
        for (col, runes) in self.form.iter_mut().enumerate() {
            for (row, form) in runes.iter_mut().enumerate() {
                if which(col, row) {
                    *form = (mixed(shown + 1, self.hits, col * ROWS + row) % FORMS.len()) as u8;
                }
            }
        }
    }
    #[cfg(test)]
    pub fn light(&self, band_at: usize) -> f32 {
        let col = (0..COLS).find(|c| band(*c) == band_at).unwrap();
        self.lit[col].iter().sum()
    }
}

/// How much of a pixel a rune cuts away, the lit lip below the cut, and its halo.
type Mark = [f32; 3];
/// Every form drawn at the size it is shown, and where the columns and rows are.
pub(super) struct Carving {
    wide: usize,
    marks: Vec<Vec<Mark>>,
    cols: Vec<Option<(usize, usize)>>,
    rows: Vec<Option<(usize, usize)>>,
    /// Pixels in one unit of the sculpture, and the row its middle is on.
    pub unit: f32,
    pub middle: f32,
}
impl Carving {
    pub fn fit(w: i32, h: i32) -> Self {
        // Measured from the camera in slab.py, at the depth of the face.
        let (unit, middle) = (h as f32 * 0.2888, h as f32 * 0.5381);
        let (wide, high) = (PITCH.0 * unit, PITCH.1 * unit);
        let (wide, high) = (wide.floor().max(1.) as usize, high.floor().max(1.) as usize);
        let mut cols = vec![None; w.max(0) as usize];
        let mut rows = vec![None; h.max(0) as usize];
        let lay = |line: &mut Vec<Option<_>>, k: usize, at: f32, size: usize| {
            let from = (at - size as f32 / 2.).round() as i32;
            for i in 0..size {
                if let Some(v) = line.get_mut((from + i as i32).max(0) as usize) {
                    *v = Some((k, i));
                }
            }
        };
        for col in 0..COLS {
            lay(&mut cols, col, w as f32 / 2. + place(col, 0).0 * unit, wide);
        }
        for row in 0..ROWS {
            lay(&mut rows, row, middle - place(0, row).1 * unit, high);
        }
        let grid = 0.033 * unit;
        let thick = (0.0095 * unit).max(0.62);
        let draw = |form: &&[[f32; 4]]| {
            let far = |i: usize, y: f32| {
                let x = (i % wide) as f32 + 0.5 - wide as f32 / 2.;
                let y = high as f32 / 2. - y - 0.5;
                let away = |s: &[f32; 4]| {
                    let (ax, ay) = ((s[0] - 1.) * grid, (s[1] - 2.) * grid);
                    let (dx, dy) = ((s[2] - s[0]) * grid, (s[3] - s[1]) * grid);
                    let along = ((x - ax) * dx + (y - ay) * dy) / (dx * dx + dy * dy);
                    let t = along.clamp(0., 1.);
                    (x - ax - t * dx).hypot(y - ay - t * dy)
                };
                form.iter().map(away).fold(f32::MAX, f32::min)
            };
            let cut = |d: f32| (thick + 0.5 - d).clamp(0., 1.);
            (0..wide * high)
                .map(|i| {
                    let y = (i / wide) as f32;
                    let d = far(i, y);
                    let halo = (1. - d / (0.055 * unit)).max(0.);
                    [cut(d), cut(far(i, y - 1.)) * (1. - cut(d)), halo * halo]
                })
                .collect()
        };
        Self {
            wide,
            marks: FORMS.iter().map(draw).collect(),
            cols,
            rows,
            unit,
            middle,
        }
    }
    /// The rune over a pixel, and how brightly it burns.
    pub fn at(&self, pulse: &Pulse, x: usize, y: usize) -> Option<(Mark, f32)> {
        let ((col, i), (row, j)) = (self.cols[x]?, self.rows[y]?);
        let mark = self.marks[pulse.form[col][row] as usize][j * self.wide + i];
        Some((mark, pulse.lit[col][row]))
    }
    /// How far a pixel is from where shockwaves start.
    pub fn reach(&self, w: i32, x: i32, y: i32) -> f32 {
        let dx = (x as f32 - w as f32 / 2.) / self.unit;
        dx.hypot((self.middle - y as f32) / self.unit - HEART)
    }
}
