// SPDX-License-Identifier: GPL-3.0-or-later
//! Clips too narrow for a readable name. A sample song has over a thousand, and an
//! element each made layout the whole cost of a frame. Each track paints its run of
//! them into one image, and clicks find them by position.
use crate::view::PageMarkup;
use crate::{Page::Arrange, V, Workspace, id, input, rows};
use ruin::image::Image;
use std::{
    cell::RefCell,
    collections::{BTreeMap, HashMap},
    fmt::Write,
    hash::{DefaultHasher, Hash, Hasher},
    sync::Arc,
};

/// Two letters or fewer fit below this.
pub(super) const WIDTH: i32 = 32;
/// Empty time wider than this starts another image.
const GAP: i32 = 64;
const TITLE: i32 = 19;
type Bounds = (i32, i32, i32, i32);

#[derive(Hash)]
pub(super) struct Bar {
    pub x: i32,
    pub y: i32,
    pub w: i32,
    pub h: i32,
    pub ink: [u8; 4],
}

/// How one clip looks, in the coordinates of the time area.
#[derive(Hash)]
pub(super) struct Face {
    pub at: Bounds,
    pub color: [u8; 3],
    pub body: [u8; 3],
    pub alpha: u8,
    pub border: i32,
    /// From the left edge, 22 px down.
    pub bars: Vec<Bar>,
    /// Left edge, width and whether it rises.
    pub fades: Vec<(i32, i32, bool)>,
}

/// Where a painted clip can be clicked, and its place in the stack.
pub(super) struct Spot {
    pub key: i64,
    pub order: usize,
    pub at: Bounds,
}

/// Images from the last build, by what they show.
#[derive(Default)]
pub(super) struct Cache(RefCell<HashMap<u64, Arc<Image>>>);

/// Clips waiting to be painted, by the top of their row.
pub(super) struct Sheets<'a> {
    cache: &'a Cache,
    old: HashMap<u64, Arc<Image>>,
    open: BTreeMap<i32, Vec<Face>>,
}

pub(super) fn rgb(hex: &str) -> [u8; 3] {
    let v = u32::from_str_radix(hex.trim_start_matches('#'), 16).unwrap_or(0);
    [(v >> 16) as u8, (v >> 8) as u8, v as u8]
}

impl<'a> Sheets<'a> {
    pub fn new(cache: &'a Cache) -> Self {
        Self {
            cache,
            old: cache.0.take(),
            open: BTreeMap::new(),
        }
    }
    pub fn push(&mut self, face: Face) {
        self.open.entry(face.at.1).or_default().push(face);
    }
    /// An element is about to be drawn here. What it covers has to come first.
    pub fn below(&mut self, page: &mut PageMarkup, y: i32, l: i32, r: i32) {
        if let Some(faces) = self.open.get(&y)
            && faces.iter().any(|f| f.at.0 < r && f.at.0 + f.at.2 > l)
        {
            let faces = self.open.remove(&y).unwrap();
            self.paint(page, faces);
        }
    }
    pub fn finish(mut self, page: &mut PageMarkup) {
        for (_, faces) in std::mem::take(&mut self.open) {
            self.paint(page, faces);
        }
    }
    fn paint(&self, page: &mut PageMarkup, faces: Vec<Face>) {
        let mut order: Vec<_> = (0..faces.len()).collect();
        order.sort_by_key(|&i| faces[i].at.0);
        let mut runs: Vec<(i32, i32, Vec<usize>)> = vec![];
        for i in order {
            let (l, _, w, _) = faces[i].at;
            match runs.last_mut() {
                Some(run) if l - run.1 < GAP => {
                    run.1 = run.1.max(l + w);
                    run.2.push(i);
                }
                _ => runs.push((l, l + w, vec![i])),
            }
        }
        for (l, r, mut members) in runs {
            members.sort_unstable();
            let (y, h) = (faces[members[0]].at.1, faces[members[0]].at.3);
            let w = r - l;
            let mut hash = DefaultHasher::new();
            (w, h).hash(&mut hash);
            for &i in &members {
                let mut at = faces[i].at;
                at.0 -= l;
                at.1 = 0;
                at.hash(&mut hash);
                let f = &faces[i];
                (f.color, f.body, f.alpha, f.border, &f.bars).hash(&mut hash);
                for &(x, wide, rising) in &f.fades {
                    (x - l, wide, rising).hash(&mut hash);
                }
            }
            let key = hash.finish();
            let image = self.old.get(&key).cloned().or_else(|| {
                let mut sheet = Sheet::new(w, h);
                for &i in &members {
                    sheet.face(&faces[i], l);
                }
                Image::from_premultiplied_rgba8(w as u32, h as u32, sheet.pixels)
                    .ok()
                    .map(Arc::new)
            });
            let Some(image) = image else { continue };
            self.cache.0.borrow_mut().insert(key, image.clone());
            page.picture(image, (l, y, w, h));
        }
    }
}

struct Sheet {
    w: i32,
    h: i32,
    pixels: Vec<u8>,
}

impl Sheet {
    fn new(w: i32, h: i32) -> Self {
        Self {
            w,
            h,
            pixels: vec![0; (w * h * 4) as usize],
        }
    }
    fn over(&mut self, x: i32, y: i32, ink: [u8; 3], alpha: u32) {
        if x < 0 || y < 0 || x >= self.w || y >= self.h || alpha == 0 {
            return;
        }
        let i = ((y * self.w + x) * 4) as usize;
        let p = &mut self.pixels[i..i + 4];
        let mix = |new: u8, old: u8| {
            ((u32::from(new) * alpha + u32::from(old) * (255 - alpha) + 127) / 255) as u8
        };
        for c in 0..3 {
            p[c] = mix(ink[c], p[c]);
        }
        p[3] = mix(255, p[3]);
    }
    fn face(&mut self, f: &Face, origin: i32) {
        let (l, _, w, h) = f.at;
        let l = l - origin;
        let radius = 4_f32.min(w as f32 / 2.).min(h as f32 / 2.);
        let edge = f.border as f32;
        // The frame is the title colour at 60 % over the body.
        let frame = [0, 1, 2]
            .map(|c| ((u32::from(f.color[c]) * 153 + u32::from(f.body[c]) * 102) / 255) as u8);
        let solid = f.alpha == 255 && l >= 0 && l + w <= self.w;
        for y in 0..h {
            // Rows between the corners repeat, apart from where the title ends.
            let body = TITLE + f.border;
            if solid
                && y > radius as i32
                && y != body
                && f64::from(y) < f64::from(h) - f64::from(radius) - 1.
            {
                let at = ((y * self.w + l) * 4) as usize;
                let from = at - (self.w * 4) as usize;
                self.pixels.copy_within(from..from + (w * 4) as usize, at);
                continue;
            }
            let title = y < TITLE + f.border;
            let fill = if title { f.color } else { f.body };
            for x in 0..w {
                let (px, py) = (x as f32 + 0.5, y as f32 + 0.5);
                let dx = px.min(w as f32 - px);
                let dy = py.min(h as f32 - py);
                // Distance in from the rounded outline.
                let depth = if dx < radius && dy < radius {
                    radius - (radius - dx).hypot(radius - dy)
                } else {
                    dx.min(dy)
                };
                let cover = (depth + 0.5).clamp(0., 1.);
                let ink = if depth < edge && !title { frame } else { fill };
                self.over(l + x, y, ink, (cover * f32::from(f.alpha)) as u32);
            }
        }
        for b in &f.bars {
            let [red, green, blue, alpha] = b.ink;
            for y in b.y.max(0)..b.y + b.h {
                for x in b.x..b.x + b.w {
                    self.over(l + x, y + 22, [red, green, blue], alpha.into());
                }
            }
        }
        let area = h - 23;
        for &(from, wide, rising) in &f.fades {
            for x in 0..wide {
                let part = (x as f32 + 0.5) / wide as f32;
                let line = if rising { 1. - part } else { part } * area as f32;
                // Shade what the fade takes away, down to its line.
                let reach = (area as f32 / wide as f32 / 2.).max(0.75);
                let (a, z) = ((line - reach).round() as i32, (line + reach).round() as i32);
                let x = from - origin + x;
                for y in 0..a.max(0) {
                    self.over(x, y + 20, [11, 20, 32], 140);
                }
                for y in a.max(0)..z.min(area) {
                    self.over(x, y + 20, f.color, 255);
                }
            }
        }
    }
}

impl PageMarkup {
    pub(super) fn picture(&mut self, image: Arc<Image>, (x, y, w, h): Bounds) {
        let index = self.previews.len();
        self.previews.push(image);
        write!(self.html, "<img class='nohit' src='clip{index}.png' style='position:absolute;left:{x}px;top:{y}px;width:{w}px;height:{h}px'>").unwrap();
    }
}

impl Workspace {
    /// Where the scrolled time area starts on screen.
    fn time_origin(&self) -> Option<(f64, f64)> {
        let r = self
            .doc
            .element_rect(self.doc.element_by_id("timeViewport")?)?;
        Some((f64::from(r.x) - f64::from(self.start_px()), r.y.into()))
    }
    /// The painted clip on top at this point, unless `under` covers it there.
    pub(super) fn small_at(&self, x: f64, y: f64, under: &str) -> Option<String> {
        if self.page != Arrange || self.small.is_empty() {
            return None;
        }
        let order = match input::split(under) {
            ("lane", _) => 0,
            ("clip", k) => rows(&self.model["clips"])
                .iter()
                .position(|c| id(&c["id"]) == k)?,
            _ => return None,
        };
        let (left, top) = self.time_origin()?;
        let (x, y) = ((x - left).floor() as i32, (y - top).floor() as i32);
        let reach = |s: &Spot| {
            let (l, t, w, h) = s.at;
            (s.order >= order && y >= t && y < t + h).then(|| (l - x).max(x - l - w + 1).max(0))
        };
        // A hit a few pixels wide can be clicked a little beside it.
        let near = self
            .small
            .iter()
            .rev()
            .filter_map(|s| Some((reach(s)?, s)))
            .filter(|(far, s)| *far == 0 || (order == 0 && *far <= 2 && s.at.2 < 8));
        near.min_by_key(|(far, _)| *far)
            .map(|(_, s)| s)
            .map(|s| format!("clip{}", s.key))
    }
    /// A painted clip on screen, where an element would have had bounds of its own.
    pub(super) fn small_bounds(&self, name: &str) -> Option<Bounds> {
        let ("clip", key) = input::split(name) else {
            return None;
        };
        let (l, t, w, h) = self.small.iter().find(|s| s.key == key)?.at;
        let (left, top) = self.time_origin()?;
        Some((l + left.floor() as i32, t + top.floor() as i32, w, h))
    }
    /// Outline the painted clip under the pointer, as a stylesheet does for an element.
    pub(super) fn small_hover(&mut self, target: &str) {
        let at = match input::split(target) {
            ("clip", key) => self.small.iter().find(|s| s.key == key).map(|s| s.at),
            _ => None,
        };
        if at == self.small_hot {
            return;
        }
        self.small_hot = at;
        let Some(node) = self.doc.element_by_id("clipHover") else {
            return;
        };
        let style = at.map_or("display:none".into(), |(x, y, w, h)| {
            format!("left:{x}px;top:{y}px;width:{w}px;height:{h}px")
        });
        self.doc.set_attr(node, "style", Some(&style));
    }
}

/// Loop marks, agent badges and a sliding preview need elements of their own.
pub(super) fn fits(clip: &V, width: i32, zoom: f64) -> bool {
    width <= WIDTH && crate::n(&clip["periodBeats"]) * zoom < 8.
}
