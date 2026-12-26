// SPDX-License-Identifier: GPL-3.0-or-later
//! The Monolith face's pictures: iron plates, forged dials and stones lit by the sound.
use super::*;
use ruin::image::Image;
use runes::{Carving, Pulse};
use std::sync::{Arc, OnceLock};
use visuals::{Canvas, Ink, mix, sample};

type Bounds = (i32, i32, i32, i32);
pub(super) const EMBER: Ink = [255., 90., 32.];
const CREAM: Ink = [242., 230., 211.];
/// One colour for each family of sounds, in the order the recording introduces them.
pub(super) const INKS: [Ink; 12] = [
    EMBER,
    [255., 186., 58.],
    [170., 226., 60.],
    [126., 186., 255.],
    [255., 60., 92.],
    [184., 124., 255.],
    [58., 226., 206.],
    [240., 214., 176.],
    [255., 128., 196.],
    [96., 128., 255.],
    [116., 206., 132.],
    [206., 146., 98.],
];
/// Texture that never moves between frames.
fn grain(x: i32, y: i32) -> f32 {
    let mut v = (x as u32).wrapping_mul(0x9e37_79b1) ^ (y as u32).wrapping_mul(0x85eb_ca6b);
    v = (v ^ (v >> 15)).wrapping_mul(0x2c1b_3c6d);
    ((v ^ (v >> 13)) & 0xffff) as f32 / 65535.
}
/// Light to a screen value. Bright light bends towards white instead of clipping.
fn film(v: f32) -> f32 {
    static CURVE: OnceLock<Vec<f32>> = OnceLock::new();
    let curve = CURVE.get_or_init(|| {
        // Indexed by the square root, which keeps the steps in the shadows invisible.
        let level = |i: i32| 1. - (-(i as f32 / 1023.).powi(2) * 4.).exp();
        (0..1024).map(|i| 255. * level(i).powf(1. / 2.2)).collect()
    });
    let at = (v.max(0.) * 0.25).sqrt().min(0.9999) * 1023.;
    let (i, t) = (at as usize, at.fract());
    curve[i] + (curve[i + 1] - curve[i]) * t
}

struct Letters(Vec<u8>);
impl Letters {
    const WIDE: i32 = 640;
    fn get() -> &'static Self {
        static PAGE: OnceLock<Letters> = OnceLock::new();
        PAGE.get_or_init(|| {
            let image = Image::decode(include_bytes!("../art/monolith/letters.png"));
            let red = |i: Image| i.rgba(0).chunks_exact(4).map(|p| p[0]).collect();
            Letters(image.map(red).unwrap_or_default())
        })
    }
    /// How much ink covers a square `size` wide at this place.
    fn cover(&self, x: f32, y: f32, size: f32) -> f32 {
        let steps = (size.ceil() as i32).clamp(1, 4);
        let mut sum = 0.;
        for j in 0..steps {
            for i in 0..steps {
                let at = |v: f32, k: i32| (v + (k as f32 + 0.5) / steps as f32 * size) as i32;
                let (px, py) = (at(x, i), at(y, j));
                if (0..Self::WIDE).contains(&px) && py >= 0 {
                    let v = self.0.get((py * Self::WIDE + px) as usize);
                    sum += *v.unwrap_or(&0) as f32;
                }
            }
        }
        sum / (steps * steps) as f32 / 255.
    }
}

/// A picture drawn once, for text and controls to lie over.
pub(super) fn picture(w: i32, h: i32, draw: impl FnOnce(&mut Canvas)) -> Option<Arc<Image>> {
    if w <= 0 || h <= 0 {
        return None;
    }
    let mut pixels = vec![255; (w * h * 4) as usize];
    draw(&mut Canvas::over(&mut pixels, w, h));
    for p in pixels.chunks_exact_mut(4) {
        p.swap(0, 2);
    }
    image(w, h, pixels)
}
fn image(w: i32, h: i32, pixels: Vec<u8>) -> Option<Arc<Image>> {
    Image::from_rgba8(w as u32, h as u32, pixels)
        .ok()
        .map(Arc::new)
}
/// A velocity or key number, forged, with its own glow.
pub(super) fn number(text: &str, (w, h): (i32, i32), ink: Ink) -> Option<Arc<Image>> {
    let letters = Letters::get();
    let scale = 96. / h.max(1) as f32;
    let mut pixels = Vec::with_capacity((w * h * 4) as usize);
    let digits: Vec<_> = text.bytes().filter(u8::is_ascii_digit).collect();
    let cover = |x: f32, y: f32, size: f32| {
        // The digits sit in cells wider than they are.
        let u = x * scale / 52.;
        let Some(d) = digits.get(u as usize).filter(|_| u >= 0.) else {
            return 0.;
        };
        let left = (d - b'0') as f32 * 64. + 6.;
        letters.cover(left + u.fract() * 52., 64. + y * scale, size * scale)
    };
    for y in 0..h {
        for x in 0..w {
            let (fx, fy) = (x as f32, y as f32);
            let a = cover(fx, fy, 1.);
            let mut glow = 0f32;
            for (dx, dy) in [
                (-3., 0.),
                (3., 0.),
                (0., -3.),
                (0., 3.),
                (2., 2.),
                (-2., -2.),
            ] {
                glow += cover(fx + dx, fy + dy, 2.) / 6.;
            }
            let lit = (cover(fx, fy + 1., 1.) - cover(fx, fy - 1., 1.)).max(0.);
            let t = fy / h as f32;
            let face = mix(mix(CREAM, ink, 0.12 + t * 0.7), [255.; 3], lit * 0.7);
            let c = mix(ink, face, a);
            pixels.extend(c.map(|v| v as u8));
            pixels.push((255. * a.max(glow * 0.42)) as u8);
        }
    }
    image(w, h, pixels)
}

/// Iron plates with heat in the gaps between them, and the wordmark on the first.
pub(super) fn plates(w: i32, h: i32, list: &[Bounds], mark: Bounds) -> Option<Arc<Image>> {
    const CUT: i32 = 9;
    let mut pixels = vec![0; (w * h * 4) as usize];
    let mut put = |x: i32, y: i32, c: Ink| {
        let i = ((y * w + x) * 4) as usize;
        pixels[i..i + 3].copy_from_slice(&c.map(|v| v.clamp(0., 255.) as u8));
        pixels[i + 3] = 255;
    };
    // Pixels inside a plate, or their distance out of the nearest one.
    let inside = |&(l, t, pw, ph): &Bounds, x: i32, y: i32| {
        let (a, b) = ((x - l).min(l + pw - 1 - x), (y - t).min(t + ph - 1 - y));
        a.min(b).min(a + b - CUT)
    };
    for y in 0..h {
        for x in 0..w {
            let found = list
                .iter()
                .map(|p| (inside(p, x, y), p))
                .max_by_key(|v| v.0);
            let Some((depth, plate)) = found else {
                continue;
            };
            let noise = grain(x, y) - 0.5;
            if depth < 0 {
                let near = (1. + depth as f32 / 7.).max(0.);
                put(x, y, mix([10., 8., 8.], EMBER, 0.04 + near * near * 0.6));
                continue;
            }
            let t = (y - plate.1) as f32 / plate.3 as f32;
            // Smooth cast iron, lit from above and darker towards its edges.
            let u = (x - plate.0) as f32 / plate.2 as f32 * 2. - 1.;
            let mut c = mix([43., 39., 37.], [23., 21., 21.], t.sqrt());
            let shade = 1.05 - 0.2 * u * u;
            c = c.map(|v| v * shade + noise * 2.4);
            // The heat in the gaps lights the iron beside them.
            let near = (1. - depth as f32 / 26.).max(0.);
            c = mix(c, EMBER, near * near * 0.13);
            if (3..5).contains(&depth) {
                c = mix(c, [8., 6., 6.], 0.5);
            }
            if depth < 2 {
                let up = (y - plate.1).min(x - plate.0) < CUT;
                let edge = if up {
                    [122., 112., 105.]
                } else {
                    [62., 55., 51.]
                };
                c = mix(c, edge, if depth == 0 { 0.75 } else { 0.18 });
            }
            put(x, y, c);
        }
    }
    let letters = Letters::get();
    let scale = 64. / mark.3.max(1) as f32;
    for y in 0..mark.3 {
        for x in 0..mark.2 {
            let (u, v) = (x as f32 * scale, y as f32 * scale);
            if u >= 244. || mark.0 + x >= w || mark.1 + y >= h {
                break;
            }
            let row = |v: f32| {
                if (0. ..64.).contains(&v) {
                    letters.cover(u, v, scale)
                } else {
                    0.
                }
            };
            let (a, above) = (row(v), row(v - 1.6 * scale));
            let i = (((mark.1 + y) * w + mark.0 + x) * 4) as usize;
            let under: Ink = std::array::from_fn(|k| pixels[i + k] as f32);
            let shadow = mix(under, [6., 4., 3.], above * 0.8);
            let metal = mix(CREAM, EMBER, (v / 64.).powi(2) * 0.9);
            let c = mix(shadow, metal, a);
            pixels[i..i + 3].copy_from_slice(&c.map(|v| v as u8));
        }
    }
    image(w, h, pixels)
}

/// The obelisk's separate lights, already at the size they are shown.
pub(super) struct Slab {
    w: i32,
    h: i32,
    light: Vec<[f32; 9]>,
    runes: Carving,
}
impl Slab {
    const SIZE: (i32, i32) = (896, 924);
    pub fn fit(w: i32, h: i32) -> Self {
        static LAYERS: OnceLock<Vec<Vec<u8>>> = OnceLock::new();
        let files = LAYERS.get_or_init(|| {
            [
                &include_bytes!("../art/monolith/slab0.png")[..],
                include_bytes!("../art/monolith/slab1.png"),
                include_bytes!("../art/monolith/slab2.png"),
            ]
            .into_iter()
            .filter_map(|b| Some(Image::decode(b).ok()?.rgba(0).to_vec()))
            .collect()
        });
        let (sw, sh) = Self::SIZE;
        let scale = sh as f32 / h.max(1) as f32;
        let mut light = vec![[0.; 9]; (w * h).max(0) as usize];
        let steps = (scale.ceil() as i32).clamp(1, 5);
        for (i, out) in light.iter_mut().enumerate() {
            let (x, y) = (i as i32 % w, i as i32 / w);
            for k in 0..steps * steps {
                let part = |k: i32| (k as f32 + 0.5) / steps as f32;
                let u = (x as f32 + part(k % steps) - w as f32 / 2.) * scale + sw as f32 / 2.;
                let v = (y as f32 + part(k / steps)) * scale;
                if u < 0. || u >= sw as f32 || v >= sh as f32 {
                    continue;
                }
                // The scene is wider than its picture, so its sides sink into the dark.
                let fade = (u.min(sw as f32 - u) / 125.).min(1.);
                let fade = fade * fade * (3. - 2. * fade);
                let at = ((v as i32 * sw + u as i32) * 4) as usize;
                for (n, value) in out.iter_mut().enumerate() {
                    let v = files.get(n / 3).map_or(0, |f| f[at + n % 3]) as f32 / 254.;
                    // The lights are stored as square roots, the two outlines are not.
                    let v = if n >= 7 { v } else { v * v };
                    *value += v * fade / (steps * steps) as f32;
                }
            }
        }
        Self {
            w,
            h,
            light,
            runes: Carving::fit(w, h),
        }
    }
    pub fn is(&self, w: i32, h: i32) -> bool {
        (self.w, self.h) == (w, h)
    }
    /// `glow` is how loud it is. The crack burns up to `through` the sound.
    pub fn paint(&self, c: &mut Canvas, ink: Ink, glow: f32, through: f32, pulse: &Pulse) {
        if !self.is(c.w, c.h) {
            return;
        }
        // Scoped, so every thread is gone before the host could unload this DLL.
        std::thread::scope(|scope| {
            for (top, mut band) in c.bands(4) {
                scope.spawn(move || self.band(&mut band, top, ink, (glow, through), pulse));
            }
        });
        if glow > 0. {
            self.sparks(c, ink, glow, pulse.drift);
        }
    }
    /// Embers that rise with the sound.
    fn sparks(&self, c: &mut Canvas, ink: Ink, glow: f32, drift: f32) {
        for i in 0..46 {
            let (a, b, v) = (grain(i, 11), grain(i, 29), grain(i, 53));
            let rise = (b + drift * (0.7 + v * 1.6)).fract();
            let sway = (rise * 9. + a * 6.3).sin() * 0.02;
            let x = (0.5 + (a - 0.5) * (0.42 + rise * 0.4) + sway) * c.w as f32;
            let y = (0.97 - rise * 0.9) * c.h as f32;
            let size = 1. + v * 1.6;
            let light = glow * (rise * 8.).min(1.) * (1. - rise).powf(0.7);
            let hot = mix(ink, [255., 236., 205.], 0.5);
            for dy in -5..=5 {
                for dx in -5..=5 {
                    let (px, py) = (x as i32 + dx, y as i32 + dy);
                    let d = (px as f32 - x).hypot(py as f32 - y) / size;
                    let a = (1.2 - d).clamp(0., 1.) + 0.3 * (1. - d / 3.).max(0.).powi(2);
                    c.blend(px, py, hot, (a * light * 1.3).min(1.));
                }
            }
        }
    }
    fn band(&self, c: &mut Canvas, top: i32, ink: Ink, (glow, through): (f32, f32), pulse: &Pulse) {
        let fire = ink.map(|v| (v / 255.).powf(2.2));
        let deep = pulse.deep;
        let high = self.h as f32;
        let (cx, cy) = (c.w as f32 * 0.5, high * 0.52);
        for row in 0..c.h {
            let y = top + row;
            // The crack runs from the ground at 0 to the crown at 1.
            let up = 1. - (y as f32 / high - 0.12) / 0.82;
            let burnt = ((through - up) * 14.).clamp(0., 1.);
            let front = (1. - (through - up).abs() * 7.).max(0.);
            let lively = glow.min(1.);
            let seam = 0.75 + (burnt * 1.3 + front * front * 2.4) * lively + deep * 1.1;
            let heat = 0.45 + 0.5 * glow + 1.1 * deep;
            for x in 0..c.w {
                let [key, left, right, back, core, floor, vein, face, solid] =
                    self.light[(y * c.w + x) as usize];
                let (dx, dy) = ((x as f32 - cx) / high, (y as f32 - cy) / high);
                let haze = 1. / (1. + (dx * dx * 2.2 + dy * dy) * 7.);
                let haze = haze * haze * (0.02 + 0.10 * glow + 0.06 * deep) * (1. - solid);
                let edge = 0.5 * left + 0.35 * right + back * (0.9 + glow);
                let mut bare = key * 0.85 + left * 0.42 + right * 0.34;
                let lava = vein * seam;
                let mut own = haze + edge * 0.7 + (core - vein).max(0.) * heat * 1.5 + lava;
                own += floor * (0.35 + glow * 0.7 + deep * 0.9);
                let mut white = lava * (0.16 + 0.5 * front * lively + 0.3 * deep);
                if face > 0.
                    && let Some(([cut, lip, halo], lit)) =
                        self.runes.at(pulse, x as usize, y as usize)
                {
                    bare *= 1. - 0.8 * cut * face;
                    bare += lip * face * (key * 0.9 + 0.012);
                    own += (cut * lit * 2.6 + halo * lit * lit * 0.42 + lip * lit * 0.4) * face;
                    white += cut * lit.powi(3) * 0.9 * face;
                }
                if let Some((from, power)) = pulse.ring {
                    // A shockwave lights the stone it crosses, with a sharp front.
                    let behind = from - self.runes.reach(c.w, x, y);
                    let wave = if behind < 0. {
                        (1. + behind / 0.03).max(0.)
                    } else {
                        (1. - behind / 0.34).max(0.).powi(3)
                    };
                    own += wave * power * (key * 1.5 + (left + right) * 0.5 + 0.015);
                }
                let speck = (grain(x, y) - 0.5) * 3.;
                let stone = [0.30, 0.31, 0.34];
                let ink: Ink = std::array::from_fn(|i| {
                    film(stone[i] * bare + (fire[i] * own + white + [0.0011, 0.0009, 0.0008][i]))
                        + speck
                });
                c.set(x, row, ink.map(|v| v.clamp(0., 255.)));
            }
        }
    }
}

fn hollow(c: &mut Canvas) {
    for y in 0..c.h {
        for x in 0..c.w {
            let rim = x.min(y).min(c.w - 1 - x).min(c.h - 1 - y);
            let shade = if rim == 0 {
                4.
            } else {
                12. + 5. * y as f32 / c.h as f32
            };
            let under = 0.45 + 0.55 * (y as f32 / 12.).min(1.);
            let v = (shade + grain(x, y) * 2.5) * under;
            c.set(x, y, [v + 2., v, v - 1.]);
        }
    }
}
/// One sound from its start on the left to its end on the right.
pub(super) fn wave(c: &mut Canvas, peaks: &[f32; 96], ink: Ink, at: Option<f32>) {
    hollow(c);
    let middle = (c.h - 1) as f32 / 2.;
    let left = 6;
    let span = (c.w - left * 2).max(1);
    // Bars of light on a large picture. A small one has no room for the gaps.
    let pitch = if c.w > 260 { 4 } else { 1 };
    for i in 1..4 {
        let x = left + span * i / 4;
        for y in 1..c.h - 1 {
            c.blend(x, y, [150., 132., 120.], 0.1);
        }
    }
    for x in 0..span {
        let gap = pitch > 1 && x % pitch == pitch - 1;
        let u = (x / pitch * pitch) as f32 / span as f32;
        let played = at.is_some_and(|p| u <= p);
        let tall = (sample(peaks, u).clamp(0., 1.) * (middle - 5.)).max(0.6);
        let hot = mix(ink, [255., 240., 214.], if played { 0.55 } else { 0. });
        for y in 0..c.h {
            let d = (y as f32 - middle).abs() - tall;
            let a = if gap {
                0.1 * (1. - d.max(0.) / 12.).max(0.)
            } else if d < 0. {
                // Hot in the middle and at the tips.
                0.5 + 0.45 * (1. + d / tall).powi(2) + 0.3 * (1. + d / 3.).max(0.)
            } else {
                (1. - d).max(0.) * 0.8 + 0.2 * (1. - d / 7.).max(0.).powi(2)
            };
            let heart = (1. - (y as f32 - middle).abs() / tall.max(1.))
                .max(0.)
                .powi(3);
            let hot = mix(hot, [255., 244., 226.], if gap { 0. } else { heart * 0.4 });
            c.blend(
                left + x,
                y,
                hot,
                (a * if played { 1. } else { 0.8 }).min(1.),
            );
        }
    }
    if let Some(p) = at {
        let x = left as f32 + p * span as f32;
        for y in 1..c.h - 1 {
            for i in -5..=5 {
                let a = (1. - (i as f32).abs() / 5.).powi(3);
                c.blend(x as i32 + i, y, [255., 236., 205.], a);
            }
        }
    }
}
pub(super) struct Block {
    pub ink: Ink,
    /// 0 to 1.
    pub tall: f32,
    pub peaks: Option<[f32; 96]>,
    pub chosen: bool,
    pub used: bool,
    pub star: bool,
    pub reach: bool,
    /// How far through it the sampler is.
    pub at: Option<f32>,
}
/// Where stone `i` of `count` stands, as its left edge and width.
pub(super) fn plot(w: i32, count: usize, i: usize) -> (f32, f32) {
    let pitch = (w as f32 / count.max(1) as f32).min(92.);
    let left = (w as f32 - pitch * count as f32) / 2.;
    (left + pitch * i as f32, pitch)
}
/// All the sounds as standing stones.
pub(super) fn wall(c: &mut Canvas, blocks: &[Block]) {
    hollow(c);
    let ground = c.h - FLOOR;
    let (left, pitch) = plot(c.w, blocks.len(), 0);
    let lit = |i: usize| if blocks[i].reach { 1. } else { 0.25 };
    for x in 1..c.w - 1 {
        // Each family's light hangs in the air and runs into its neighbours'.
        let at = (x as f32 - left) / pitch - 0.5;
        if blocks.is_empty() || at < -1. || at > blocks.len() as f32 {
            continue;
        }
        let i = at.max(0.) as usize;
        let (i, next) = (i.min(blocks.len() - 1), (i + 1).min(blocks.len() - 1));
        let t = at.fract().max(0.);
        let ink = mix(blocks[i].ink, blocks[next].ink, t);
        let power = lit(i) + (lit(next) - lit(i)) * t;
        for y in 1..c.h - 1 {
            let up = (ground - y) as f32 / ground as f32;
            let a = if up >= 0. {
                0.24 * (1. - up).powf(2.6)
            } else {
                0.2 * (1. + up * ground as f32 / FLOOR as f32)
            };
            c.blend(x, y, ink, a * power);
        }
    }
    for (i, b) in blocks.iter().enumerate() {
        block(c, b, (i, blocks.len()), 0.);
    }
}
/// How much of the wall is the ground in front of the stones.
const FLOOR: i32 = 13;
/// One stone of `count`. The crack in it is its waveform, with the start at the foot.
pub(super) fn block(c: &mut Canvas, b: &Block, (i, count): (usize, usize), glow: f32) {
    let place = plot(c.w, count, i);
    stone(c, b, i, place, glow);
}
/// A closer look at stone `i` where the wall is too full to see it.
pub(super) fn lens(c: &mut Canvas, b: &Block, i: usize, count: usize) {
    const WIDE: f32 = 62.;
    let (l, pitch) = plot(c.w, count, i);
    let left = (l + (pitch - WIDE) / 2.).clamp(2., (c.w as f32 - WIDE - 2.).max(2.));
    for y in 1..c.h - 1 {
        for x in (left - 22.) as i32..(left + WIDE + 22.) as i32 {
            let d = (left - x as f32).max(x as f32 - left - WIDE).max(0.) / 22.;
            c.blend(x, y, [9., 7., 6.], 0.93 * (1. - d).max(0.).powf(0.7));
        }
    }
    stone(c, b, i, (left, WIDE), 0.25);
}
fn stone(c: &mut Canvas, b: &Block, i: usize, (l, pitch): (f32, f32), glow: f32) {
    let ground = c.h - FLOOR;
    let gap = (pitch * 0.12).clamp(0.8, 6.);
    let (l, r) = (l + gap * 0.5, l + pitch - gap * 0.5);
    let half = (r - l) / 2.;
    let high = b.tall * (ground - 6) as f32;
    let lean = grain(i as i32, 7) * 0.5 - 0.25;
    let live = b.at.is_some();
    let power = if live {
        1. + glow
    } else if b.chosen {
        1.
    } else if b.reach {
        0.62
    } else {
        0.06
    };
    if live || b.chosen {
        // Its light falls on the wall behind and on its neighbours.
        let far = (half * 2.).max(26.) * if live { 1.4 + glow } else { 1. };
        for y in 1..c.h - 1 {
            for x in (l - far) as i32..(r + far) as i32 {
                let d = (l - x as f32).max(x as f32 - r).max(0.) / far;
                let top = ground as f32 - high - y as f32;
                let d = d.hypot(top.max(0.) / far);
                c.blend(
                    x,
                    y,
                    b.ink,
                    0.24 * power.min(1.6) * (1. - d).max(0.).powi(2),
                );
            }
        }
    }
    for x in l.floor() as i32..r.ceil() as i32 {
        let fx = x as f32 + 0.5;
        let cover = (fx + 0.5 - l).min(r + 0.5 - fx).clamp(0., 1.);
        let u = (fx - l) / (half * 2.);
        let side = ((u - 0.5 - lean) * 2.).abs();
        let top = ground as f32 - high + side * (half * 0.9).min(high * 0.3);
        for y in top.max(1.) as i32..ground {
            let fy = y as f32 + 0.5;
            let edge = cover * (fy + 0.5 - top).clamp(0., 1.);
            let up = (ground as f32 - fy) / high.max(1.);
            let light = 0.55 + 0.75 * (1. - u) * (0.35 + 0.65 * up);
            let rough = (grain(x / 2 + i as i32 * 31, y / 3) - 0.5) * 9.;
            let mut stone: Ink = [47., 44., 43.].map(|v| v * light + rough);
            // Two faces meet at a ridge. The far one is in shadow.
            if u > 0.62 + lean * 0.5 {
                stone = stone.map(|v| v * 0.62);
            }
            if u < 0.16 || fy - top < 1.6 {
                stone = mix(stone, [168., 156., 146.], 0.4);
            }
            c.blend(x, y, stone.map(|v| v.max(0.)), edge);
            // Embers at the foot tell one family from the next.
            c.blend(x, y, b.ink, edge * 0.34 * power.min(1.) * (1. - up).powi(3));
            // The crack stops short of the tip, so the stone keeps its outline.
            let along = up / 0.86;
            let peak = b.peaks.as_ref().map_or(0.2, |p| sample(p, along));
            let wide = (peak * peak * half * 0.62).max(0.3);
            let d = (fx - (l + r) / 2.).abs() - wide;
            let crack = (0.5 - d).clamp(0., 1.)
                + 0.42 * (1. - d.max(0.) / (3. + half * 0.12)).max(0.).powi(2);
            let hot = b.at.is_some_and(|p| along <= p) || b.chosen && !live;
            let ink = mix(b.ink, [255., 238., 210.], if hot { 0.5 } else { 0. });
            let room = ((1. - along) * 9.).clamp(0., 1.);
            c.blend(
                x,
                y,
                ink,
                edge * room * (crack * (0.2 + power * 0.8)).min(1.),
            );
        }
    }
    if b.star {
        // A small gold star over the tip.
        let (x, y) = (((l + r) / 2.) as i32, (ground as f32 - high) as i32 - 5);
        for dy in -4i32..=4 {
            for dx in -4i32..=4 {
                let d = (dx.abs() as f32).sqrt() + (dy.abs() as f32).sqrt();
                let a = (2.3 - d).clamp(0., 1.);
                c.blend(x + dx, y.max(5) + dy, [255., 214., 110.], a);
            }
        }
    }
    // The crack shines on the ground before it.
    for y in ground..c.h - 1 {
        let down = (y - ground) as f32 / FLOOR as f32;
        for x in l as i32..r as i32 {
            let d = (x as f32 + 0.5 - (l + r) / 2.).abs() / half.max(1.);
            c.blend(
                x,
                y,
                b.ink,
                0.6 * power.min(1.) * (1. - down) * (1. - d).max(0.),
            );
        }
    }
    if b.used {
        let x = ((l + r) / 2.) as i32;
        for dy in 0i32..5 {
            let wide = 2 - (dy - 2).abs();
            for dx in -wide..=wide {
                c.blend(x + dx, ground + 5 + dy, CREAM, 0.95);
            }
        }
    }
}

/// One note, as a bar of iron holding the waveform it plays.
pub(super) struct Ingot {
    pub ink: Ink,
    pub peaks: Option<[f32; 96]>,
    /// How much of its sound the note is long enough to play.
    pub share: f32,
    pub chosen: bool,
}
/// The left edge and width of the time in a roll this wide.
pub(super) fn staff(w: i32) -> (i32, i32) {
    (8, (w - 16).max(1))
}
/// A riff, higher notes higher up. A note starts and lasts as shares of it.
pub(super) fn phrase(
    c: &mut Canvas,
    notes: &[(f32, f32, i32, Ingot)],
    (beats, steps): (i32, i32),
    at: Option<f32>,
) {
    hollow(c);
    let (left, wide) = staff(c.w);
    let count = (beats * steps).max(1);
    for i in 0..=count {
        let x = left + (wide as f32 * i as f32 / count as f32) as i32;
        let a = match i {
            i if i % (steps * 4) == 0 => 0.5,
            i if i % steps == 0 => 0.22,
            _ if wide / count >= 5 => 0.08,
            _ => continue,
        };
        for y in 1..c.h - 1 {
            c.blend(x, y, [150., 132., 120.], a);
        }
    }
    let low = notes.iter().map(|n| n.2).min().unwrap_or(0).min(0);
    let top = notes.iter().map(|n| n.2).max().unwrap_or(0).max(low + 7);
    let room = (c.h - 16) as f32;
    let tall = (room / (top - low + 1) as f32 * 1.7)
        .clamp(16., 46.)
        .min(room);
    for (start, long, step, n) in notes {
        let rise = (step - low) as f32 / (top - low) as f32;
        let middle = 8. + tall / 2. + (1. - rise) * (room - tall);
        let from = left as f32 + start * wide as f32 + 0.5;
        let to = (from + long * wide as f32 - 1.).max(from + 2.);
        let live = at.is_some_and(|p| p >= *start && p < start + long);
        ingot(c, n, (from, to, middle, tall), live, c.h - 1);
    }
    if let Some(p) = at {
        let x = left as f32 + p * wide as f32;
        for y in 1..c.h - 1 {
            for i in -5..=5 {
                let a = (1. - (i as f32).abs() / 5.).powi(3);
                c.blend(x as i32 + i, y, [255., 236., 205.], a);
            }
        }
    }
}

/// A note from its left edge to its right, around a middle height. Its light ends at `floor`.
pub(super) fn ingot(
    c: &mut Canvas,
    n: &Ingot,
    (from, to, middle, tall): (f32, f32, f32, f32),
    live: bool,
    floor: i32,
) {
    let hot = live || n.chosen;
    if hot {
        for y in ((middle - tall / 2. - 16.) as i32).max(1)..floor.min((middle + tall) as i32 + 16)
        {
            for x in (from - 16.) as i32..(to + 16.) as i32 {
                let dx = (from - x as f32).max(x as f32 - to).max(0.);
                let dy = ((y as f32 - middle).abs() - tall / 2.).max(0.);
                let near = (1. - dx.hypot(dy) / 16.).max(0.);
                c.blend(x, y, n.ink, 0.4 * near * near);
            }
        }
    }
    let (first, last) = (from as i32, to.ceil() as i32);
    for x in first.max(0)..last.min(c.w) {
        let u = ((x as f32 + 0.5 - from) / (to - from)).clamp(0., 1.);
        let peak = n.peaks.as_ref().map_or(0.5, |p| sample(p, u * n.share));
        let half = (peak * (tall / 2. - 3.)).max(0.8);
        for y in (middle - tall / 2.).round() as i32..(middle + tall / 2.).round() as i32 {
            let d = y as f32 + 0.5 - middle;
            let rim = d.abs() > tall / 2. - 1.5 || x == first || x == last - 1;
            let mut metal = mix([52., 45., 42.], n.ink, if hot { 0.3 } else { 0.16 });
            metal = metal.map(|v| v * (1. - 0.45 * (d / tall + 0.5)));
            if rim && n.chosen {
                metal = CREAM;
            } else if rim {
                metal = mix(metal, n.ink, if hot { 0.9 } else { 0.5 });
            }
            c.blend(x, y, metal, 1.);
            let a = (half - d.abs() + 0.5).clamp(0., 1.);
            let ink = mix(n.ink, [255., 240., 214.], if live { 0.5 } else { 0.08 });
            c.blend(x, y, ink, a * 0.8);
        }
    }
}
/// The ground of a clip: rows for its keys down to `high`, and from `lane` its velocities.
/// Time is the first beat, how many, the beats in a bar and the grid.
pub(super) fn staves(
    c: &mut Canvas,
    (high, lane): (i32, i32),
    (low, top): (i64, i64),
    (from, span, bar, grid): (f64, f64, f64, f64),
) {
    hollow(c);
    let row = high as f32 / (top - low + 1) as f32;
    for y in 0..c.h {
        if (high..lane).contains(&y) {
            // The strip that holds the numbers.
            for x in 0..c.w {
                c.set(x, y, [26., 22., 20.]);
            }
            continue;
        }
        let line = if y < high {
            let at = y as f32 / row;
            let key = top - at as i64;
            let black = matches!(key.rem_euclid(12), 1 | 3 | 6 | 8 | 10);
            let edge = at.fract() * row < 1. && y > 0;
            match (edge, black) {
                (true, _) => 0.13,
                (_, false) => 0.05,
                _ => 0.,
            }
        } else {
            let part = (c.h - lane) / 4;
            if part > 0 && (y - lane) % part == 0 {
                0.12
            } else {
                0.
            }
        };
        for x in 0..c.w {
            c.blend(x, y, [168., 146., 130.], line);
        }
    }
    let wide = f64::from(c.w) / span;
    let mut step = if grid > 0. { grid } else { 1. };
    while step * wide < 7. {
        step *= 2.;
    }
    let mut k = (from / step).ceil();
    while k * step <= from + span {
        let beat = k * step;
        let on = |unit: f64| (beat / unit - (beat / unit).round()).abs() < 1e-4;
        let a = if on(bar) {
            0.5
        } else if on(1.) {
            0.22
        } else {
            0.08
        };
        let x = ((beat - from) * wide) as i32;
        for y in (1..high).chain(lane..c.h - 1) {
            c.blend(x, y, [168., 146., 130.], a);
        }
        k += 1.;
    }
}
/// A note's velocity as a bar of light standing on the floor of the lane.
pub(super) fn bar(
    c: &mut Canvas,
    (l, wide): (f32, f32),
    (lane, floor): (i32, i32),
    (level, ink): (f32, Ink),
    hot: bool,
) {
    let top = floor - 1 - (level * (floor - lane - 3) as f32) as i32;
    let core = if hot { 7. } else { 4. };
    for y in top.max(lane)..floor - 1 {
        let up = (floor - y) as f32 / (floor - lane) as f32;
        for x in (l as i32).max(0)..((l + wide - 1.) as i32).min(c.w) {
            c.blend(x, y, ink, if hot { 0.3 } else { 0.14 } * (0.5 + up));
        }
        for i in 0..core as i32 {
            let hue = mix(ink, [255., 244., 226.], if hot { 0.55 } else { 0.12 });
            c.blend(l as i32 + i, y, hue, 0.45 + 0.5 * up);
        }
    }
    for x in (l as i32).max(0)..((l + wide.max(core) - 1.) as i32).min(c.w) {
        for y in top.max(lane)..(top + 2).min(floor) {
            c.blend(x, y, mix(ink, [255.; 3], 0.35), 0.95);
        }
    }
}

/// A white edge along the top of a note that is struck hard.
pub(super) fn struck(c: &mut Canvas, (l, r, top): (f32, f32, f32), force: f32, floor: i32) {
    for x in (l as i32).max(0)..((r - 1.) as i32).min(c.w) {
        for i in 0..2 {
            let y = top as i32 + i;
            if (0..floor).contains(&y) {
                c.blend(
                    x,
                    y,
                    [255., 244., 226.],
                    (0.3 + 0.65 * force) / (i + 1) as f32,
                );
            }
        }
    }
}
/// How hard a note is struck, as a bar from the middle of the lane: up for hard, down for soft.
pub(super) fn lever(
    c: &mut Canvas,
    (l, wide): (f32, f32),
    (lane, floor): (i32, i32),
    (force, ink): (f32, Ink),
    hot: bool,
) {
    let middle = (lane + floor) / 2;
    let tip = middle - (force * ((floor - lane) / 2 - 3) as f32).round() as i32;
    let core = if hot { 7 } else { 4 };
    let right = ((l + wide - 1.) as i32).min(c.w);
    let left = (l as i32).max(0);
    for x in left..right {
        c.blend(x, middle, ink, 0.35);
    }
    for y in tip.min(middle)..=tip.max(middle) {
        for x in left..right {
            c.blend(x, y, ink, if hot { 0.34 } else { 0.17 });
        }
        for i in 0..core {
            c.blend(
                l as i32 + i,
                y,
                mix(ink, [255., 244., 226.], if hot { 0.55 } else { 0.12 }),
                0.9,
            );
        }
    }
    for x in left..right.max((l as i32 + core).min(c.w)) {
        for y in [tip - 1, tip] {
            if (lane..floor).contains(&y) {
                c.blend(x, y, mix(ink, [255.; 3], 0.35), 0.95);
            }
        }
    }
}

/// Light under the pointer.
pub(super) fn lift(c: &mut Canvas, ink: Ink, i: usize, count: usize) {
    let (l, pitch) = plot(c.w, count, i);
    for y in 1..c.h - 1 {
        for x in l as i32..(l + pitch) as i32 {
            c.blend(x, y, ink, 0.1 + 0.14 * y as f32 / c.h as f32);
        }
    }
}
/// Where a stone being dragged would stand.
pub(super) fn gap(c: &mut Canvas, i: usize, count: usize) {
    let middle = plot(c.w, count, i).0;
    for y in 2..c.h - 2 {
        for x in (middle - 9.) as i32..=(middle + 9.) as i32 {
            let d = (x as f32 + 0.5 - middle).abs();
            let a = (2. - d).clamp(0., 1.) + 0.4 * (1. - d / 9.).max(0.).powi(2);
            c.blend(x, y, [255., 226., 170.], a.min(1.));
        }
    }
}

/// An iron knob in a ring of notches that heat up as it turns.
pub(super) fn dial(c: &mut Canvas, value: f32) {
    use std::f32::consts::PI;
    let radius = c.w as f32 * 0.5;
    let sweep = 1.5 * PI;
    let angle = (value - 0.5) * sweep;
    let (sin, cos) = angle.sin_cos();
    let count = 27.;
    for y in 0..c.h {
        let dy = (y as f32 + 0.5 - radius) / radius;
        for x in 0..c.w {
            let dx = (x as f32 + 0.5 - radius) / radius;
            let r = dx.hypot(dy);
            if r > 1. {
                continue;
            }
            let edge = |d: f32| (0.5 - d * radius).clamp(0., 1.);
            let theta = dx.atan2(-dy);
            if theta.abs() <= sweep * 0.5 + 0.09 {
                let slot = (theta / sweep + 0.5) * (count - 1.);
                let mark = slot.round().clamp(0., count - 1.);
                let off = (slot - mark).abs() * sweep / (count - 1.) * r;
                let notch = edge(off - 0.026) * edge((r - 0.89).abs() - 0.085);
                let lit = mark / (count - 1.) <= value + 0.001 && value > 0.001;
                if lit {
                    c.blend(x, y, EMBER, 0.22 * (1. - (r - 0.89).abs() * 5.).max(0.));
                    let hot = mix(EMBER, [255., 196., 110.], mark / (count - 1.) * 0.7);
                    c.blend(x, y, hot, notch);
                } else {
                    c.blend(x, y, [88., 79., 73.], notch * 0.85);
                }
            }
            if r < 0.8 {
                // Eight worn flats around the rim.
                let flat = ((theta * 4.).cos() * 0.5 + 0.5) * 0.035;
                let light = (0.5 - dy * 0.55 - dx * 0.4).clamp(0., 1.);
                c.blend(x, y, [6., 5., 4.], edge(r - 0.76) * 0.9);
                let rim = mix([30., 26., 24.], [156., 144., 134.], light);
                c.blend(x, y, rim, edge(r - 0.71 + flat));
                let turned = grain((r * 40.) as i32, 3) * 9.;
                let cap = mix([26., 23., 22.], [86., 79., 74.], light * 0.8);
                c.blend(x, y, cap.map(|v| v + turned), edge(r - 0.58));
                let along = dx * sin - dy * cos;
                let across = dx * cos + dy * sin;
                let end = along - along.clamp(0.2, 0.56);
                let d = across.hypot(end);
                c.blend(x, y, EMBER, 0.5 * (1. - d / 0.17).max(0.).powi(2));
                c.blend(x, y, [255., 226., 180.], edge(d - 0.04));
            }
        }
    }
}
