// SPDX-License-Identifier: GPL-3.0-or-later
//! The face of a sampler that plays a monolith: every sound in the recording is a stone,
//! and a note's velocity or key picks one.
use super::*;
use forge::Block;
use monolith_scan::{BANDS, BARS, Scan, Shape};
use ruin::image::Image;
use std::{
    cell::RefCell,
    collections::HashMap,
    fmt::Write,
    sync::Arc,
    time::{Duration, Instant},
};
use view::PageMarkup;
use visuals::Ink;

pub(super) type Bounds = (i32, i32, i32, i32);
/// Slices start on a sample and velocities on a 127th, so they agree only this closely.
const NEAR: f64 = 0.006;
const TASTE: Duration = Duration::from_millis(450);

/// Which sound of which recording.
#[derive(Clone)]
pub(super) struct Sound {
    pub wav: String,
    pub stamp: i64,
    pub start: f64,
    pub end: f64,
}
/// A sound's file, the file's age, and its span in microseconds.
pub(super) type Key = (String, i64, i64, i64);
impl Sound {
    pub fn key(&self) -> Key {
        let micros = |v: f64| (v * 1e6).round() as i64;
        let wav = self.wav.clone();
        (wav, self.stamp, micros(self.start), micros(self.end))
    }
    pub fn same(&self, other: &Self) -> bool {
        let near = |a: f64, b: f64| (a - b).abs() < 0.001;
        near(self.start, other.start) && near(self.end, other.end) && self.wav == other.wav
    }
}
pub(super) struct Stone {
    pub name: String,
    pub family: String,
    raw: String,
    pub ink: Ink,
    /// Marked as a favourite beside its recording.
    pub star: bool,
    pub sound: Sound,
    /// The note that plays it, unless the current settings leave it out.
    pub note: Option<(i64, i64)>,
}
impl Stone {
    /// The whole name, as it is typed.
    pub fn title(&self) -> String {
        if self.family.is_empty() {
            self.name.clone()
        } else {
            unnumbered(&self.raw).into()
        }
    }
}
/// The recorder may put a sound's place and an underscore before its name.
fn unnumbered(raw: &str) -> &str {
    let text = raw.trim_start_matches(|c: char| c.is_ascii_digit());
    text.strip_prefix('_').unwrap_or(raw).trim()
}
/// "001_growl BA  Basilisk b4" is the growl called "BA Basilisk b4".
pub(super) fn titled(raw: &str, i: usize) -> (String, String) {
    let text = unnumbered(raw);
    let mut words = text.split_whitespace();
    let family = words.next().unwrap_or_default().to_lowercase();
    let rest = words.collect::<Vec<_>>().join(" ");
    if family.is_empty() || family.starts_with("slice") {
        // An unnamed slice keeps its number in the recording wherever it is moved to.
        let own = text.trim_start_matches(|c: char| !c.is_ascii_digit());
        (
            String::new(),
            format!("Slice {}", own.parse().unwrap_or(i + 1)),
        )
    } else if rest.is_empty() {
        (String::new(), text.into())
    } else {
        (family, rest)
    }
}

/// Which stones stand on the wall.
#[derive(Clone, Default, PartialEq)]
pub(super) enum View {
    #[default]
    All,
    Family(String),
    Starred,
    Used,
}
#[derive(Default)]
pub(super) struct Stones {
    device: V,
    pub list: Vec<Stone>,
    pub families: Vec<String>,
    /// The sound each velocity picks and how far into it that starts, from 0 to 1.
    pub by_velocity: Vec<Option<(usize, f64)>>,
    pub keyed: bool,
    /// Every sound has a zone of its own.
    pub each: bool,
    /// Every sound read so far, or nothing for one that could not be.
    pub seen: HashMap<Key, Option<Shape>>,
    /// The sound to pick once the instrument has been rearranged.
    pub want: Option<Sound>,
    pub shapes: Vec<Shape>,
    scan: Option<(Vec<Key>, Scan)>,
    pub pick: usize,
    view: View,
    /// The library arranges every sound, so nothing is left off its wall.
    whole: bool,
    /// The sound the sampler is playing, and how far through it is.
    now: Option<(usize, f32)>,
    glow: f32,
    /// What the sound does to the big stone.
    pub pulse: runes::Pulse,
    until: Option<Instant>,
    /// Notes selected in the piano roll that this device plays.
    pub chosen: usize,
    iron: Option<(Vec<Bounds>, Arc<Image>)>,
    slab: Option<forge::Slab>,
    /// The sounds the clips on its track already play.
    used: Vec<bool>,
    /// The sounds the riff page may use, while it is open.
    lit: Option<Vec<bool>>,
    /// The sound that Similar started from, and how many it has shown.
    alike: Option<(usize, usize)>,
    /// The sound under the pointer.
    over: Option<usize>,
    /// The wall with nothing playing, kept until something on it changes.
    wall: RefCell<Vec<u8>>,
}
impl Stones {
    fn read(&mut self, d: &V) {
        let zones = rows(&d["zones"]);
        let scan = n(&d["scan"]);
        let keys = |list: &[Stone]| list.iter().map(|s| s.sound.key()).collect::<Vec<_>>();
        let before = keys(&self.list);
        let mut families: Vec<String> = vec![];
        self.each = zones.len() > 1;
        self.list = rows(&d["slices"])
            .iter()
            .enumerate()
            .map(|(i, v)| {
                let (family, name) = titled(s(&v[0]), i);
                let known = families.iter().position(|f| *f == family);
                let k = known.unwrap_or_else(|| {
                    families.push(family.clone());
                    families.len() - 1
                });
                let wav = &d["wavs"][id(&v[3]) as usize];
                Stone {
                    name,
                    family,
                    raw: s(&v[0]).into(),
                    ink: forge::INKS[k % forge::INKS.len()],
                    star: yes(&v[4]),
                    sound: Sound {
                        wav: s(&wav[0]).into(),
                        stamp: id(&wav[1]),
                        start: n(&v[1]),
                        end: n(&v[2]),
                    },
                    note: None,
                }
            })
            .collect();
        self.families = families;
        let at = |list: &[Stone], time: f64| {
            let near = list.iter().rposition(|s| s.sound.start <= time + NEAR)?;
            let Sound { start, end, .. } = list[near].sound;
            let far = (time - start) / (end - start);
            let far = if time - start < NEAR { 0. } else { far };
            (time < end + NEAR).then_some((near, far))
        };
        self.keyed = zones.iter().any(|z| z[0] != zones[0][0]);
        self.by_velocity = vec![None; 128];
        for (own, z) in zones.iter().enumerate() {
            let (soft, hard) = (id(&z[2]).clamp(1, 127), id(&z[3]).clamp(1, 127));
            let (start, end) = (n(&z[4]), n(&z[5]));
            for v in soft..=hard {
                let far = scan * (v - soft) as f64 / (hard - soft + 1) as f64;
                let found = if self.each {
                    (own < self.list.len()).then_some((own, far))
                } else {
                    at(&self.list, start + far * (end - start))
                };
                let Some((i, far)) = found else {
                    continue;
                };
                let note = if self.keyed {
                    (id(&z[0]), 100)
                } else {
                    (id(&z[1]), v)
                };
                self.list[i].note.get_or_insert(note);
                if !self.keyed {
                    self.by_velocity[v as usize].get_or_insert((i, far));
                }
            }
        }
        if keys(&self.list) != before
            && let Some(want) = self.want.take()
            && let Some(i) = self.list.iter().position(|s| s.sound.same(&want))
        {
            self.pick = i;
        }
        self.pick = self.pick.min(self.list.len().saturating_sub(1));
        if let View::Family(name) = &self.view
            && !self.families.contains(name)
        {
            self.view = View::All;
        }
    }
    /// The sounds that stand on the wall, in order.
    pub fn stands(&self) -> Vec<usize> {
        let on = |i: &usize| match &self.view {
            _ if self.whole => true,
            View::All => true,
            View::Family(name) => self.list[*i].family == *name,
            View::Starred => self.list[*i].star,
            View::Used => self.used.get(*i) == Some(&true),
        };
        (0..self.list.len()).filter(on).collect()
    }
    pub fn ink(&self, family: &str, i: usize) -> Ink {
        let known = self.families.iter().position(|f| f == family);
        let other =
            || family.bytes().map(usize::from).sum::<usize>() + i * usize::from(family.is_empty());
        forge::INKS[known.unwrap_or_else(other) % forge::INKS.len()]
    }
    /// Take the pictures of the listed sounds once every one of them has been read.
    fn picture(&mut self) {
        let own: Option<Vec<_>> = self
            .list
            .iter()
            .map(|s| self.seen.get(&s.sound.key()))
            .collect();
        self.shapes.clear();
        self.wall.take();
        let Some(own) = own.filter(|v| v.iter().any(|s| s.is_some())) else {
            return;
        };
        let blank = Shape {
            peaks: [0.; BARS],
            level: 0.,
            bright: 0.,
            tones: [[0.; BANDS]; BARS],
        };
        self.shapes = own
            .into_iter()
            .map(|s| s.clone().unwrap_or(blank.clone()))
            .collect();
        let top = self
            .shapes
            .iter()
            .flat_map(|s| s.peaks)
            .fold(1e-4, f32::max);
        for v in self.shapes.iter_mut().flat_map(|s| &mut s.peaks) {
            *v = (*v / top).sqrt();
        }
        // Each band against its own loudest moment, so the quiet highs show as well.
        let tones = || self.shapes.iter().flat_map(|s| &s.tones);
        let tops: [f32; BANDS] =
            std::array::from_fn(|k| tones().map(|t| t[k]).fold(1e-5, f32::max));
        let most = tops.iter().fold(0f32, |a, b| a.max(*b));
        for tone in self.shapes.iter_mut().flat_map(|s| &mut s.tones) {
            for (v, top) in tone.iter_mut().zip(tops) {
                let quiet = 20. * (*v / top.max(most * 0.03)).max(1e-6).log10();
                *v = (1. + quiet / 27.).clamp(0., 1.);
            }
        }
    }
    /// Read the sounds not read yet, one batch at a time.
    fn read_new(&mut self, more: Vec<Sound>) {
        if self.scan.is_some() {
            return;
        }
        let mut keys: Vec<_> = self
            .list
            .iter()
            .map(|s| &s.sound)
            .chain(&more)
            .map(Sound::key)
            .collect();
        keys.retain(|k| !k.0.is_empty() && !self.seen.contains_key(k));
        keys.sort();
        keys.dedup();
        if !keys.is_empty() {
            let spans = |k: &Key| (k.0.clone(), k.2 as f64 / 1e6, k.3 as f64 / 1e6);
            let jobs = keys.iter().map(spans).collect();
            self.scan = Scan::start(jobs).map(|scan| (keys, scan));
        }
    }
    /// The sound to show: the one playing, or else the one picked.
    fn shown(&self) -> usize {
        self.now.map_or(self.pick, |v| v.0)
    }
    #[cfg(test)]
    pub fn ready(&self) -> bool {
        !self.shapes.is_empty()
    }
    #[cfg(test)]
    pub fn showing(&self) -> usize {
        self.shown()
    }
    fn number(&self, i: usize) -> String {
        match self.list[i].note {
            Some((key, _)) if self.keyed => key.to_string(),
            Some((_, velocity)) => velocity.to_string(),
            None => String::new(),
        }
    }
    fn kind(&self, i: usize) -> String {
        let s = &self.list[i];
        let mut text = s.family.to_uppercase();
        if !text.is_empty() {
            text.push_str("  \u{00b7}  ");
        }
        write!(text, "{:.2} s", s.sound.end - s.sound.start).unwrap();
        if s.note.is_none() {
            text.push_str("  \u{00b7}  no note reaches it");
        }
        text
    }
    /// A sound in a few words: what plays it, its family and its name.
    pub fn said(&self, i: usize) -> String {
        let Some(s) = self.list.get(i) else {
            return String::new();
        };
        let family = s.family.to_uppercase();
        let gap = if family.is_empty() { "" } else { " " };
        format!("{}  {family}{gap}{}", self.number(i), s.name)
    }
    /// The other sounds, from the most to the least like this one: in how they move, how
    /// loud and how bright they are.
    fn like(&self, i: usize) -> Vec<usize> {
        let own = &self.shapes[i];
        let far = |k: &usize| {
            let v = &self.shapes[*k];
            let moves = own.peaks.iter().zip(&v.peaks);
            let moves = moves.map(|(a, b)| (a - b).powi(2)).sum::<f32>() / BARS as f32;
            moves.sqrt() + (own.level - v.level).abs() * 0.7 + (own.bright - v.bright).abs() * 1.4
        };
        let reach = |k: &usize| *k != i && self.list[*k].note.is_some();
        let mut list: Vec<_> = (0..self.shapes.len()).filter(reach).collect();
        list.sort_by(|a, b| far(a).total_cmp(&far(b)));
        list
    }
    /// Velocity stays on one sound because it does not move the start.
    fn still(&self) -> bool {
        !self.keyed
            && self.list.len() > 1
            && self.list.iter().filter(|s| s.note.is_some()).count() == 1
    }
}

pub(super) struct Layout {
    head: Bounds,
    pub left: Bounds,
    pub slab: Bounds,
    pub right: Bounds,
    pub wall: Bounds,
}
fn shrink((x, y, w, h): Bounds, by: i32) -> Bounds {
    (x + by, y + by, w - by * 2, h - by * 2)
}
pub(super) fn css(ink: Ink) -> String {
    let [r, g, b] = ink.map(|v| v as u8);
    format!("#{r:02x}{g:02x}{b:02x}")
}
/// The controls that shape a sound, in the order they are laid out, and which of them
/// stay when there is little room.
const DIALS: [(&str, usize); 12] = [
    ("Cutoff", 0),
    ("Resonance", 3),
    ("Filter Env", 7),
    ("Level", 2),
    ("Attack", 4),
    ("Decay", 8),
    ("Sustain", 9),
    ("Release", 1),
    ("Pitch", 5),
    ("Glide", 6),
    ("Takes", 11),
    ("Accent", 10),
];
/// Pressing one of these plays the picked sound until it is let go.
fn plays(target: &str) -> bool {
    matches!(
        target,
        "stoneWall" | "stoneSlab" | "stoneWave" | "stoneHear"
    )
}

impl Workspace {
    pub(super) fn stone_device(&self) -> Option<(usize, &V)> {
        rows(&self.model["devices"])
            .iter()
            .enumerate()
            .find(|(_, d)| d["devicePath"] == self.device)
            .filter(|(_, d)| d["monolith"].is_object() || self.shop.open && yes(&d["empty"]))
    }
    /// Whether the open device is a monolith, whichever of its pages is in view.
    pub(super) fn stone_open(&self) -> bool {
        self.page == Devices && self.rack.panel.open && self.stone_device().is_some()
    }
    pub(super) fn stone_shown(&self) -> bool {
        let p = &self.rack.panel;
        !p.plain && !p.map.open && self.stone_open()
    }
    /// The device whose playing position the host should report.
    pub(super) fn stone_watch(&self) -> V {
        if self.stone_shown() {
            self.device.clone()
        } else {
            V::Null
        }
    }
    pub(super) fn stone_track(&self) -> &V {
        self.stone_device().map_or(&V::Null, |(_, d)| &d["trackId"])
    }
    pub(super) fn stone_layout(&self) -> Layout {
        let (top, w) = (150, self.w - 16);
        let body = self.h - 35 - top;
        if self.shop.open {
            let wall = (body * 30 / 100).clamp(94, 210);
            let mid = body - wall - 7;
            let side = if self.shop.blend.open {
                (w * 27 / 100).clamp(246, 390)
            } else {
                (w * 36 / 100).min(430)
            };
            return Layout {
                head: (8, 100, w, 43),
                left: (8, top, side, mid),
                slab: (0, 0, 0, 0),
                right: (15 + side, top, w - side - 7, mid),
                wall: (8, top + mid + 7, w, wall),
            };
        }
        if self.score.open {
            let wall = (body * 27 / 100).clamp(94, 220);
            let mid = body - wall - 7;
            return Layout {
                head: (8, 100, w, 43),
                left: (8, top, w, mid),
                slab: (0, 0, 0, 0),
                right: (0, 0, 0, 0),
                wall: (8, top + mid + 7, w, wall),
            };
        }
        if self.riffs.open {
            let wall = (body * 31 / 100).clamp(94, 240);
            let mid = body - wall - 7;
            let side = (w * 27 / 100).clamp(200, 370);
            return Layout {
                head: (8, 100, w, 43),
                left: (8, top, side, mid),
                slab: (15 + side, top, w - side * 2 - 14, mid),
                right: (8 + w - side, top, side, mid),
                wall: (8, top + mid + 7, w, wall),
            };
        }
        let wall = (body * 37 / 100).clamp(98, 260);
        let mid = body - wall - 7;
        let slab = (mid * 104 / 100).clamp(130, (self.w * 2 / 5).max(130));
        let side = (w - slab - 14) / 2;
        Layout {
            head: (8, 100, w, 43),
            left: (8, top, side, mid),
            slab: (15 + side, top, slab, mid),
            right: (22 + side + slab, top, w - side - slab - 14, mid),
            wall: (8, top + mid + 7, w, wall),
        }
    }
    /// Bring the stones up to date with the project before the page is drawn.
    pub(super) fn stone_sync(&mut self) {
        if !self.stone_shown() {
            self.stones.now = None;
            self.stones.glow = 0.;
            return;
        }
        let Some(d) = self.stone_device().map(|(_, d)| d["monolith"].clone()) else {
            return;
        };
        if self.stones.device != self.device {
            self.stones = Stones {
                device: self.device.clone(),
                chosen: self.stones.chosen,
                iron: self.stones.iron.take(),
                slab: self.stones.slab.take(),
                seen: std::mem::take(&mut self.stones.seen),
                scan: self.stones.scan.take(),
                ..Default::default()
            };
        }
        self.stones.whole = self.shop.open;
        self.stones.read(&d);
        self.stones.picture();
        self.blend_sync();
        self.riff_sync();
        let writing = self.riffs.open;
        self.stones.used = if writing {
            self.riff_used()
        } else if self.score.open {
            self.score_used()
        } else {
            self.stones_used()
        };
        self.stones.lit = writing.then(|| self.riff_lit());
        self.stone_scan();
        let l = self.stone_layout();
        let plates: Vec<_> = [l.head, l.left, l.slab, l.right, l.wall]
            .into_iter()
            .filter(|p| p.2 > 0)
            .map(|(x, y, w, h)| (x, y - 96, w, h))
            .collect();
        if self.stones.iron.as_ref().is_none_or(|v| v.0 != plates) {
            let mark = (l.head.0 + 82, 11, 124, 31);
            self.stones.iron =
                forge::plates(self.w, self.h - 127, &plates, mark).map(|image| (plates, image));
        }
        let (_, _, w, h) = shrink(l.slab, 3);
        if !writing && w > 0 && h > 0 && self.stones.slab.as_ref().is_none_or(|s| !s.is(w, h)) {
            self.stones.slab = Some(forge::Slab::fit(w, h));
        }
    }
    fn stone_scan(&mut self) {
        let more = if self.shop.open && self.shop.blend.open {
            self.blend_unread()
        } else if self.shop.open {
            self.shop.sounds()
        } else {
            vec![]
        };
        self.stones.read_new(more);
    }
    /// Give a new document its pictures.
    pub(super) fn stone_attach(&mut self) {
        if !self.stone_shown() {
            return;
        }
        if let Some((_, iron)) = &self.stones.iron {
            self.doc.set_image("stoneIron.png", iron.clone());
        }
        self.stone_number();
    }
    fn number_size(&self) -> (i32, i32) {
        let high = (self.stone_layout().left.3 * 27 / 100).clamp(42, 100);
        (high * 52 * 3 / 96, high)
    }
    /// Where the name and the line under it stand, close to a number of any length.
    fn name_styles(&self, i: usize) -> [String; 2] {
        let (x, y, w, _) = self.stone_layout().left;
        let (nw, nh) = self.number_size();
        let digits = self.stones.number(i).len() as i32;
        let left = x + 22 + nw * digits / 3 + 14;
        let middle = y + 27 + nh / 2;
        let size = if w < 260 { 13 } else { 19 };
        let ink = css(self.stones.list[i].ink);
        [
            (middle - size - 5, size, "#f7ecdb"),
            (middle + 5, 11, ink.as_str()),
        ]
        .map(|(top, size, ink)| {
            format!(
                "left:{left}px;top:{top}px;width:{}px;height:{}px;font-size:{size}px;font-weight:650;color:{ink}",
                (x + w - 22 - left).max(10),
                size + 7
            )
        })
    }
    fn stone_number(&mut self) {
        let st = &self.stones;
        let Some(stone) = st.list.get(st.shown()) else {
            return;
        };
        let text = st.number(st.shown());
        if let Some(image) = forge::number(&text, self.number_size(), stone.ink) {
            self.doc.set_image("stoneNumber.png", image);
        }
    }
    /// Take the sampler's position in seconds, below 0 when it is silent.
    /// `zone` is the zone it plays, when the host names one.
    pub(super) fn stone_tick(&mut self, position: f64, zone: Option<usize>) {
        if !self.stone_shown() {
            return;
        }
        if let Some(shapes) = self.stones.scan.as_ref().and_then(|v| v.1.poll()) {
            let keys = self.stones.scan.take().map_or(vec![], |v| v.0);
            self.stones.seen.extend(keys.into_iter().zip(shapes));
            self.stones.picture();
            self.stone_scan();
            self.visuals.dirty = true;
            self.rebuild |= self.shop.open && self.shop.blend.open;
        }
        let track = self.stone_track();
        let meter = rows(&self.meters["tracks"])
            .iter()
            .find(|m| m["trackId"] == *track);
        let peak = meter.map_or(0., |m| n(&m["peakL"]).max(n(&m["peakR"])));
        let st = &mut self.stones;
        let own = zone.filter(|i| st.each && *i < st.list.len());
        let playing = |list: &[Stone]| {
            let before = || list.iter().rposition(|s| s.sound.start <= position + 0.001);
            let i = own.or_else(before)?;
            let Sound { start, end, .. } = list[i].sound;
            let far = (position - start) / (end - start).max(0.001);
            Some((i, far.clamp(0., 1.) as f32))
        };
        let now = playing(&st.list).filter(|_| position >= 0.);
        let loud = now.map_or(0., |_| (peak.clamp(0., 1.) as f32).sqrt());
        let glow = loud.max(st.glow * 0.86);
        let glow = if glow < 0.01 { 0. } else { glow };
        let before = st.shown();
        self.visuals.dirty |= now != st.now || glow != st.glow;
        (st.now, st.glow) = (now, glow);
        let i = st.shown();
        let tones = st.shapes.get(i).map(|s| &s.tones);
        self.visuals.dirty |= st.pulse.beat(i, now, loud, tones);
        if i == before || i >= st.list.len() {
            return;
        }
        let texts = [
            ("stoneName", st.list[i].name.clone()),
            ("stoneKind", st.kind(i)),
        ];
        for ((name, text), style) in texts.into_iter().zip(self.name_styles(i)) {
            if let Some(node) = self.doc.element_by_id(name) {
                self.doc.set_text(node, &text);
                self.doc.set_attr(node, "style", Some(&style));
            }
        }
        self.stone_number();
    }

    fn stone_choose(&mut self, i: usize) {
        if i < self.stones.list.len() && self.stones.pick != i {
            self.stones.pick = i;
            self.stones.alike = None;
            if !self.stones.stands().contains(&i) {
                self.stones.view = View::All;
            }
            // The key stays the same, so a held note has to start over to change its sound.
            self.kit.again = true;
            self.rebuild = true;
        }
    }
    /// Show a sound, and play it unless a riff is playing.
    pub(super) fn stone_show(&mut self, i: usize) {
        self.stone_choose(i);
        if !self.riffs.playing {
            self.stones.until = Some(Instant::now() + TASTE);
        }
    }
    fn stone_under(&self, x: f64) -> Option<usize> {
        let (l, _, w, _) = self.area("stoneWall")?;
        let stands = self.stones.stands();
        let (left, pitch) = forge::plot(w, stands.len(), 0);
        let i = ((x as f32 - l as f32 - left) / pitch).max(0.) as usize;
        stands.get(i).or(stands.last()).copied()
    }
    /// Dragging along the wall plays each stone in turn.
    pub(super) fn stone_drag(&mut self, x: f64) -> bool {
        let Some(p) = self.press.as_ref().filter(|p| plays(&p.target)) else {
            return false;
        };
        if p.target == "stoneWall"
            && !(self.shop.open && self.nav.drag.is_some())
            && let Some(i) = self.stone_under(x)
        {
            self.stone_choose(i);
            self.riff_give(i);
            self.score_give(i);
        }
        true
    }
    /// Follow the pointer over the wall.
    pub(super) fn stone_hover(&mut self, x: f64) {
        let on = self.nav.hover == "stoneWall";
        let over = on.then(|| self.stone_under(x)).flatten();
        if over == self.stones.over {
            return;
        }
        self.visuals.dirty = true;
        self.stones.over = over;
        let (style, text) = self.stone_tag(self.wall_area(self.stone_layout().wall).0);
        if let Some(node) = self.doc.element_by_id("stoneTag") {
            self.doc.set_text(node, &text);
            self.doc.set_attr(node, "style", Some(&style));
            self.dirty = true;
        }
    }
    /// The name over the stone under the pointer, or nothing to see.
    fn stone_tag(&self, (x, y, w, _): Bounds) -> (String, String) {
        let hidden = || {
            (
                "left:0;top:0;width:0;height:0;opacity:0".into(),
                String::new(),
            )
        };
        let st = &self.stones;
        let Some(i) = st.over else {
            return hidden();
        };
        let stands = st.stands();
        let Ok(at) = stands.binary_search(&i) else {
            return hidden();
        };
        let text = st.said(i);
        let wide = (text.chars().count() as i32 * 7 + 22).min(w);
        let (l, pitch) = forge::plot(w, stands.len(), at);
        let left = (x + (l + pitch / 2.) as i32 - wide / 2).clamp(x, x + w - wide);
        let ink = css(st.list[i].ink);
        let style = format!(
            "left:{left}px;top:{}px;width:{wide}px;height:22px;border:1px solid {ink}",
            y - 25
        );
        (style, text)
    }
    /// The name of what is under the pointer, for the stones and the notes of a riff.
    pub(super) fn stone_hint(&self) -> Option<String> {
        match self.nav.hover.as_str() {
            "stoneWall" => self.stones.over.map(|i| self.stones.said(i)),
            "riffRoll" => self.riff_hint(self.nav.mouse.0 as f64),
            _ => self.stone_help(),
        }
    }
    /// What a control of this instrument does, once the pointer has rested on it.
    fn stone_help(&self) -> Option<String> {
        if self.nav.hover_ticks < 12 {
            return None;
        }
        let (what, k) = input::split(&self.nav.hover);
        let text = match what {
            "stonePage" => "Browse, hear and shape the sounds",
            "scoreOpen" => "See and change the selected MIDI clip's sounds",
            "scoreDeal" => "Other sounds from the stones on show, for the selected notes or all",
            "scoreAccents" => "How hard each note is struck. Alt and the wheel change it anywhere",
            "scoreFeel" => "Strike notes on the beat harder. Press again for more, then for none",
            "scoreKin" => "Other sounds of the same families, for the selected notes or all",
            "scoreGrid" => "The grid notes snap to. The wheel turns it. Hold Ctrl to ignore it.",
            "scorePrev" | "scoreNext" => "Another clip on this track",
            "scoreFit" => "Show the whole clip",
            "scoreFind" => "Show the clip under the playhead",
            "scoreDraw" => "Press to add a note, drag to set its length  /  2",
            "scorePick" => "Drag a box around notes. Double-click adds one  /  1",
            "scoreNew" => "An empty clip at the next free bar",
            "scoreLess" => "One bar shorter",
            "scoreMore" => "One bar longer",
            "scoreSnap" => "Move the selected notes, or all, onto the grid  /  Q",
            "scoreLoop" => "Loop this clip when the song plays. Press again to stop looping.",
            "clipKeys" => "Hold to hear the sound here  /  Ctrl + wheel for taller keys",
            "clipRuler" => "Play from here  /  Ctrl + wheel zooms",
            "clipRoll" if self.score.near.is_none() => {
                "Right-drag erases  /  Shift + drag selects  /  Wheel scrolls, with Ctrl zooms"
            }
            "clipLane" if self.score.near.is_none() => "Drag a bar to change its note",
            "riffOpen" => "Write riffs from these sounds",
            "shopOpen" => "Record sounds and choose which are in",
            "zoneOpen" => "Which keys and velocities play what",
            "modOpen" => "Move a control with an LFO or envelope",
            "stoneControls" => "Every sampler control on one page",
            "bypass" => "Switch the instrument off or on",
            "stoneHear" | "stoneSlab" | "stoneWave" => "Hold to hear the sound",
            "stonePrev" => "Previous sound  /  Left arrow or wheel",
            "stoneNext" => "Next sound  /  Right arrow or wheel",
            "stoneAlike" => "Play the next most similar sound",
            "stoneStar" => "Mark as a favourite, in every song",
            "stoneGive" => "Make the selected notes play this sound",
            "stoneFamily" => "Show only these. Press again for all.",
            "stoneView" => match k {
                0 => "Show every sound",
                1 => "Show only favourites",
                _ if self.riffs.open => "Show only the sounds in this riff",
                _ => "Show only sounds this track's clips play",
            },
            "riffTitle" => "Drag to a track in Arrange",
            "riffStyle" => riffs::STYLES.get(k as usize)?.about,
            "riffMode" => riffs::CHANGES.get(k as usize)?.1,
            "riffAsk" | "riffChange" => "Click for the next choice, or use the wheel",
            "riffReset" => "Leave all of these to chance again",
            "riffHold" => "Lit parts stay the same in the next riff",
            "riffNext" => "Go on to another riff",
            "riffPrev" => "Go back to the riff before",
            "riffVary" => "Change one bar's rhythm or tune",
            "riffDeal" => "Same riff with other sounds",
            "riffPut" => "Add a MIDI clip at the next free bar",
            "riffKeep" => "Save this riff for any song",
            "riffList" => "Riffs you saved",
            "riffStars" => "Use only favourite sounds",
            "riffFamily" => "Use sounds from the lit families",
            _ => self.blend_help(what, k)?,
        };
        Some(text.into())
    }
    pub(super) fn stone_sounding(&self) -> Vec<(i64, i64)> {
        if let Some(heard) = self.score_sounding() {
            return heard;
        }
        let held = self.press.as_ref().is_some_and(|p| plays(&p.target));
        if held && self.shop.gap.is_some() {
            return vec![];
        }
        if !held && self.stones.until.is_none_or(|t| Instant::now() >= t) {
            return vec![];
        }
        let stone = self.stones.list.get(self.stones.pick);
        let note = stone.and_then(|s| s.note);
        // On the clip page a sound is heard at the key of the note it is for.
        let key = self.score_key_heard().filter(|_| !self.stones.keyed);
        note.map(|(k, v)| (key.unwrap_or(k), v))
            .into_iter()
            .collect()
    }
    pub(super) fn stone_step(&mut self, by: i64) {
        let stands = self.stones.stands();
        let last = stands.len() as i64 - 1;
        if last >= 0 {
            // From a sound that is not on the wall, step to the nearest one that is.
            let at = match stands.binary_search(&self.stones.pick) {
                Ok(at) => at as i64 + by,
                Err(at) => at as i64 + by.min(0),
            };
            self.stone_choose(stands[at.clamp(0, last) as usize]);
            self.stones.until = Some(Instant::now() + TASTE);
        }
    }
    pub(super) fn stone_action(&mut self, what: &str, k: usize) -> V {
        self.rebuild = true;
        match what {
            "stonePrev" => self.stone_step(-1),
            "stoneNext" => self.stone_step(1),
            // The mouse holds it. The keyboard and a screen reader press it once.
            "stoneHear" if self.nav.current.is_some() => self.stone_step(0),
            "stonePage" => {
                self.score.open = false;
                self.riffs.open = false;
                self.rack.panel.plain = false;
                self.rack.panel.map.open = false;
                if self.shop.open {
                    return self.shop_action("shopLeave", 0);
                }
            }
            "stoneView" => {
                self.stones.view = match k {
                    0 => View::All,
                    1 => View::Starred,
                    _ => View::Used,
                };
            }
            "stoneFamily" if k < self.stones.list.len() => {
                let own = View::Family(self.stones.list[k].family.clone());
                if self.stones.view == own {
                    self.stones.view = View::All;
                    return V::Null;
                }
                self.stones.view = own;
                self.stone_choose(k);
                self.stones.until = Some(Instant::now() + TASTE);
            }
            "stoneAlike" if !self.stones.shapes.is_empty() => {
                let (from, seen) = self.stones.alike.unwrap_or((self.stones.pick, 0));
                // Past the dozen nearest, likeness means little.
                let list = self.stones.like(from);
                if let Some(next) = list.get(seen % list.len().clamp(1, 12)) {
                    self.stone_choose(*next);
                    self.stones.until = Some(Instant::now() + TASTE);
                    self.stones.alike = Some((from, seen + 1));
                }
            }
            "stoneStar" => {
                if let Some(stone) = self.stones.list.get(self.stones.pick) {
                    let Sound { wav, start, .. } = &stone.sound;
                    let args = json!({"mode":"label","wav":wav,"start":start,"star":!stone.star});
                    return op("workspace.stones", args);
                }
            }
            "stoneControls" => self.rack.panel.plain = true,
            "stoneScan" => {
                if let Some(k) = self.stone_param("Vel Start") {
                    return self.param_value(k, 1.);
                }
            }
            "stoneGive" => {
                let stone = self.stones.list.get(self.stones.pick);
                if let Some((_, v)) = stone.and_then(|s| s.note) {
                    if !self.pane() {
                        return self.give_stone(v);
                    }
                    // The piano roll is another window, and the selection is its own.
                    self.board.forward.push(format!("giveStone{v}"));
                }
            }
            _ => {}
        }
        V::Null
    }
    /// Make the selected notes play the sound this velocity picks.
    pub(super) fn give_stone(&mut self, velocity: i64) -> V {
        let mut events = self.selected_events();
        for e in &mut events {
            e["velocity"] = json!(velocity.clamp(1, 127));
        }
        self.write_notes(events, false)
    }
    /// How many selected notes the open monolith's track plays.
    pub(super) fn stone_picked(&self, track: &V) -> usize {
        if self.clip()["trackId"] == *track {
            self.notes.selected.len()
        } else {
            0
        }
    }
    fn stone_param(&self, name: &str) -> Option<usize> {
        rows(&self.params).iter().position(|p| p["name"] == name)
    }

    pub(super) fn draw_stones(&self, b: &mut PageMarkup) {
        let Some((idx, d)) = self.stone_device() else {
            return;
        };
        let (st, l) = (&self.stones, self.stone_layout());
        write!(
            b.html,
            "<img class='nohit' src='stoneIron.png' style='position:absolute;left:0;top:96px;width:{}px;height:{}px'>",
            self.w,
            self.h - 127
        )
        .unwrap();
        let (x, y, w, _) = l.head;
        let back = if self.slots.back.is_some() {
            "Back"
        } else {
            "Chain"
        };
        b.add("panelClose", "forge", (x + 10, y + 8, 60, 27), back, "");
        // The pages of the instrument stand apart from what is done to it.
        let small = self.w < 900;
        let mut at = x + if small { 212 } else { 224 };
        let page = !self.riffs.open && !self.shop.open && !self.score.open;
        let blend = self.shop.open && self.shop.blend.open;
        for (name, label, on) in [
            ("stonePage", "Sounds", page),
            ("scoreOpen", "Clip", self.score.open),
            ("riffOpen", "Riffs", self.riffs.open),
            ("blendOpen", "Combine", blend),
            ("shopOpen", "Library", self.shop.open && !blend),
        ] {
            let class = if on { "forgePage on" } else { "forgePage" };
            let label = if self.w < 700 && label == "Combine" {
                "Mix"
            } else {
                label
            };
            let letters = label.len() as i32;
            let (wide, size) = match self.w {
                ..=699 => (letters * 6 + 6, "font-size:10px"),
                700..=899 => (letters * 6 + 12, "font-size:11px"),
                _ => (letters * 8 + 26, ""),
            };
            b.add(name, class, (at, y + 6, wide, 31), label, size);
            at += wide + 2;
        }
        let mut r = x + w - 10;
        for (name, label, wide, tight, on) in [
            (
                format!("bypass{idx}"),
                "Bypass",
                64,
                50,
                yes(&d["bypassed"]),
            ),
            ("stoneControls".into(), "All controls", 90, 56, false),
            ("modOpen".into(), "Mods", 54, 42, false),
            ("zoneOpen".into(), "Map", 50, 38, false),
        ] {
            let class = if on { "forge on" } else { "forge" };
            let (label, wide, size) = match (small, label) {
                (true, "All controls") => ("Controls", tight, "font-size:10px"),
                (true, _) => (label, tight, "font-size:10px"),
                _ => (label, wide, "font-size:11px"),
            };
            b.add(&name, class, (r - wide, y + 9, wide, 25), label, size);
            r -= wide + if small { 3 } else { 5 };
        }
        let m = &d["monolith"];
        if r - at > 170 && m.is_object() {
            let title = match rows(&m["wavs"]) {
                [one] => s(&one[2]).to_string(),
                many => format!("{} recordings", many.len()),
            };
            b.add(
                "",
                "nohit",
                (at + 16, y + 8, r - at - 28, 27),
                &format!(
                    "{}  \u{00b7}  {} sounds  \u{00b7}  Root {}",
                    title,
                    st.list.len(),
                    sampler::note(id(&m["zones"][0][1]))
                ),
                "color:#978b80;font-size:11px",
            );
        }
        if self.shop.open {
            self.draw_shop(b);
            return;
        }
        if self.riffs.open {
            self.draw_riffs(b);
            self.draw_wall(b, l.wall);
            return;
        }
        if self.score.open {
            self.draw_score(b);
            self.draw_wall(b, l.wall);
            return;
        }
        self.draw_stone(b, l.left);
        b.add("stoneSlab", "stoneArt", shrink(l.slab, 3), "", "");
        self.draw_forged_dials(b, l.right);
        self.draw_wall(b, l.wall);
    }
    fn draw_stone(&self, b: &mut PageMarkup, (x, y, w, h): Bounds) {
        let st = &self.stones;
        let i = st.shown();
        let Some(stone) = st.list.get(i) else {
            return;
        };
        let (l, r) = (x + 22, x + w - 22);
        let floor = y + h - 41;
        let cap = match st.keyed {
            true => "KEY",
            _ if w < 270 => "VEL",
            _ => "VELOCITY",
        };
        b.add("", "forgeCap nohit", (l, y + 10, w - 176, 15), cap, "");
        // They act on the picked sound, which is not the one shown while another plays.
        let star = st.list[st.pick].star;
        for (name, label, left, wide, on) in [
            ("stoneAlike", "Similar", r - 58, 58, false),
            (
                "stoneStar",
                if star { "Starred" } else { "Star" },
                r - 118,
                55,
                star,
            ),
        ] {
            let class = if on { "forge on" } else { "forge" };
            b.add(
                name,
                class,
                (left, y + 8, wide, 20),
                label,
                "font-size:10px",
            );
        }
        let (nw, nh) = self.number_size();
        write!(b.html, "<img class='nohit' src='stoneNumber.png' style='position:absolute;left:{}px;top:{}px;width:{nw}px;height:{nh}px'>", l - 4, y + 27).unwrap();
        let texts = [("stoneName", stone.name.clone()), ("stoneKind", st.kind(i))];
        for ((name, text), style) in texts.into_iter().zip(self.name_styles(i)) {
            let text = esc(&text);
            write!(
                b.html,
                "<div id='{name}' class='box nohit' style='{style}'>{text}</div>"
            )
            .unwrap();
        }
        let top = y + nh + 38;
        if st.still() && self.stone_param("Vel Start").is_some() {
            let area = (l, top, r - l, (floor - top - 8).clamp(24, 34));
            let text = "Let velocity pick the sound";
            b.add("stoneScan", "forge on", area, text, "");
        } else if floor - top > 32 {
            let area = (l, top, r - l, floor - top - 9);
            b.add("stoneWave", "stoneArt", area, "", "");
        }
        b.add("stonePrev", "forge", (l, floor, 30, 27), "<", "");
        b.add("stoneNext", "forge", (l + 35, floor, 30, 27), ">", "");
        // One lit button at a time: Give while notes wait for a sound, or else Hear.
        let give = st.chosen > 0 && !st.keyed && st.list[st.pick].note.is_some();
        let hear = if give { 52 } else { (r - l - 70).min(84) };
        b.add(
            "stoneHear",
            if give { "forge" } else { "forge on" },
            (l + 70, floor, hear, 27),
            "Hear",
            "",
        );
        if give {
            let text = if w < 330 {
                format!("Give to {}", st.chosen)
            } else if st.chosen == 1 {
                "Give to the selected note".into()
            } else {
                format!("Give to {} selected notes", st.chosen)
            };
            let area = (l + 127, floor, r - l - 127, 27);
            b.add("stoneGive", "forge on", area, &text, "");
        } else if !st.keyed && r - l > 340 {
            let text = "Select notes to give them this sound.";
            let area = (l + 82 + hear, floor, r - l - 82 - hear, 27);
            b.add("", "stoneNote nohit", area, text, "font-size:11px");
        }
    }
    fn draw_forged_dials(&self, b: &mut PageMarkup, (x, y, w, h): Bounds) {
        let mut found: Vec<_> = DIALS
            .iter()
            .filter_map(|(name, rank)| Some((self.stone_param(name)?, *name, *rank)))
            .collect();
        let (inner, tall) = (w - 24, h - 34);
        let bands = (tall / 78).clamp(1, 3);
        let cols = (inner / 62).clamp(2, 4);
        let mut ranks: Vec<_> = found.iter().map(|f| f.2).collect();
        ranks.sort_unstable();
        let last = ranks.get((bands * cols) as usize - 1).copied();
        found.retain(|f| last.is_none_or(|k| f.2 <= k));
        let (cw, ch) = (inner / cols, tall / bands);
        // With room for all of them, each row is one part of the sound.
        let full = found.len() == 12 && bands == 3 && cols == 4;
        let caps: &[(&str, &str)] = if full {
            &[("FILTER", "OUTPUT"), ("ENVELOPE", ""), ("PITCH", "FEEL")]
        } else {
            &[("SHAPE", "")]
        };
        for (i, (name, last)) in caps.iter().enumerate() {
            let y = y + 10 + i as i32 * ch;
            if i > 0 {
                b.rect("forgeSeam nohit", (x + 18, y - 6, w - 36, 2));
            }
            b.add("", "forgeCap nohit", (x + 22, y, w - 44, 15), name, "");
            let last_at = (x + 12 + 3 * cw, y, cw, 15);
            b.add(
                "",
                "forgeCap nohit",
                last_at,
                last,
                "justify-content:center",
            );
        }
        for (j, (k, name, _)) in found.into_iter().enumerate() {
            let v = &self.params[k];
            let cx = x + 12 + j as i32 % cols * cw;
            let size = (cw - 12)
                .min(ch - if full { 55 } else { 36 })
                .clamp(30, 108);
            let spare = if full { 2 } else { (ch - size - 34).max(0) / 2 };
            let cy = y + 25 + j as i32 / cols * ch + spare;
            let held = self.rack.panel.draft.filter(|(i, _)| *i == k);
            let draft = held.map(|(_, v)| v);
            let value = draft.unwrap_or_else(|| n(&v["currentValue"]));
            let key = format!("param{k}");
            b.add(
                &key,
                "forgeCell",
                (cx + 1, cy - 1, cw - 2, size + 32),
                "",
                "",
            );
            b.controls.push((key.clone(), name.into()));
            b.dials.push(visuals::Dial {
                key,
                x: cx + (cw - size) / 2,
                y: cy + 1,
                size,
                value: instrument::position(v, draft).clamp(0., 1.) as f32,
                group: visuals::FORGED,
            });
            let shown = instrument::display(v, value, draft.is_some());
            for (y, text, ink) in [(1, name, "#f2e6d3"), (15, &shown, "#ff9a62")] {
                let area = (cx, cy + size + y, cw, 14);
                b.add("", "nohit forgeText", area, text, &format!("color:{ink}"));
            }
        }
    }
    /// The wall's canvas, and how many lines of text go under each stone.
    fn wall_area(&self, (x, y, w, h): Bounds) -> (Bounds, i32) {
        let side = if w < 700 { 66 } else { 84 };
        let (l, wide) = (x + 12 + side, w - 24 - side);
        let (_, pitch) = forge::plot(wide, self.stones.stands().len(), 0);
        let lines = match pitch {
            p if p >= 58. && h >= 180 => 3,
            p if p >= 58. && h >= 150 => 2,
            p if p >= 24. && h >= 120 => 1,
            _ => 0,
        };
        ((l, y + 30, wide, h - 40 - lines * 14), lines)
    }
    fn draw_wall(&self, b: &mut PageMarkup, (x, y, w, h): Bounds) {
        let st = &self.stones;
        let list = &st.list;
        let (inner, lines) = self.wall_area((x, y, w, h));
        let starred = list.iter().filter(|s| s.star).count();
        let used = st.used.iter().filter(|v| **v).count();
        let place = if self.riffs.open {
            "In riff"
        } else if self.score.open {
            "In clip"
        } else {
            "In song"
        };
        let row = ((h - 16) / 3).min(34);
        for (k, (view, label, count)) in [
            (View::All, "All", list.len()),
            (View::Starred, "Starred", starred),
            (View::Used, place, used),
        ]
        .into_iter()
        .enumerate()
        {
            let on = st.view == view;
            let class = if on { "forge on" } else { "forge" };
            let area = (x + 12, y + 9 + k as i32 * row, inner.0 - x - 20, row - 4);
            let text = format!("{label} {count}");
            let name = format!("stoneView{k}");
            b.add(&name, class, area, &text, "font-size:10px");
        }
        // A family's name stands over its own stones, and stays there when it is alone.
        let mut from = 0;
        while from < list.len() {
            let family = &list[from].family;
            let run = list[from..].iter().take_while(|s| s.family == *family);
            let to = from + run.count();
            let (l, _) = forge::plot(inner.2, list.len(), from);
            let (r, pitch) = forge::plot(inner.2, list.len(), to - 1);
            let wide = (r + pitch - l) as i32 - 3;
            if !family.is_empty() && wide >= 34 {
                let ink = css(list[from].ink);
                let size = if wide < 72 { 9 } else { 11 };
                let look = match &st.view {
                    View::Family(f) if f == family => format!("background:{ink}38;color:#fff4e2"),
                    View::Family(_) => format!("color:{ink};opacity:0.6"),
                    _ => format!("color:{ink}"),
                };
                b.add(
                    &format!("stoneFamily{from}"),
                    "forgeTab",
                    (inner.0 + l as i32 + 1, y + 6, wide, 20),
                    &family.to_uppercase(),
                    &format!("{look};border-bottom:2px solid {ink};font-size:{size}px"),
                );
            }
            from = to;
        }
        if list.iter().all(|s| s.family.is_empty()) {
            let text = "Press a stone to hear it. Drag along the wall to compare them.";
            let area = (inner.0 + 4, y + 7, inner.2 - 8, 17);
            b.add("", "stoneNote nohit", area, text, "");
        }
        let stands = st.stands();
        if stands.is_empty() {
            let text = match st.view {
                View::Starred => "No favourites yet. Pick a sound and press Star.",
                _ => "No clip on this track plays any of these sounds yet.",
            };
            let look = "justify-content:center";
            b.add("", "stoneNote nohit", inner, text, look);
            return;
        }
        b.add("stoneWall", "stoneArt", inner, "", "");
        let (style, text) = self.stone_tag(inner);
        write!(
            b.html,
            "<div id='stoneTag' class='box nohit stoneTag' style='{style}'>{}</div>",
            esc(&text)
        )
        .unwrap();
        if lines == 0 {
            return;
        }
        for (at, i) in stands.iter().enumerate() {
            let (l, pitch) = forge::plot(inner.2, stands.len(), at);
            let ink = if *i == st.pick { "#fff0da" } else { "#a3968a" };
            // The name breaks between words over the lines there are.
            let fit = ((pitch - 4.) / 5.7) as usize;
            let mut texts = vec![st.number(*i), String::new()];
            for word in list[*i].name.split(' ') {
                let last = texts.len() - 1;
                let long = texts[last].chars().count() + 1 + word.chars().count();
                if texts[last].is_empty() || long <= fit || last + 1 >= lines as usize {
                    let gap = if texts[last].is_empty() { "" } else { " " };
                    texts[last] += &format!("{gap}{word}");
                } else {
                    texts.push(word.into());
                }
            }
            for (k, text) in texts.iter().enumerate().take(lines as usize) {
                let top = inner.1 + inner.3 + 2 + k as i32 * 13;
                let area = (inner.0 + l as i32 + 2, top, pitch as i32 - 4, 14);
                // Centred text too long for its place would lose its start.
                let over = text.chars().count() > fit;
                let side = if over {
                    ";justify-content:flex-start"
                } else {
                    ""
                };
                let look = format!("color:{ink};font-size:10px{side}");
                b.add("", "nohit forgeText", area, text, &look);
            }
        }
    }

    pub(super) fn stones_used(&self) -> Vec<bool> {
        let st = &self.stones;
        let mut used = vec![false; st.list.len()];
        let track = self.stone_track();
        let clips = rows(&self.model["clips"]).iter();
        for clip in clips.filter(|c| c["trackId"] == *track) {
            let events = &clip["midiEvents"];
            let events = if events.is_array() {
                events
            } else {
                &clip["notes"]
            };
            for e in rows(events) {
                let found = if st.keyed {
                    let key = id(&e["note"]);
                    let hit = |s: &Stone| s.note.is_some_and(|v| v.0 == key);
                    st.list.iter().position(hit)
                } else {
                    let v = id(&e["velocity"]).clamp(0, 127) as usize;
                    st.by_velocity.get(v).copied().flatten().map(|v| v.0)
                };
                if let Some(i) = found {
                    used[i] = true;
                }
            }
        }
        used
    }
    pub(super) fn shade_stones(&mut self) {
        let peaks = |a: &Self, i: usize| a.stones.shapes.get(i).map(|s| s.peaks);
        self.paint_over("stoneSlab", (0, 0, 0, 0), |a, c| {
            let st = &a.stones;
            if let (Some(slab), Some(stone)) = (&st.slab, st.list.get(st.shown())) {
                let through = st.now.map_or(0., |v| v.1);
                slab.paint(c, stone.ink, st.glow, through, &st.pulse);
            }
        });
        self.paint_over("stoneWave", (0, 0, 0, 0), |a, c| {
            let i = a.stones.shown();
            if let Some(stone) = a.stones.list.get(i) {
                let line = peaks(a, i).unwrap_or([0.; BARS]);
                forge::wave(c, &line, stone.ink, a.stones.now.map(|v| v.1));
            }
        });
        self.paint_over("stoneWall", (0, 0, 0, 0), |a, c| {
            let st = &a.stones;
            // Loud and bright sounds stand taller. The range fits this recording's own.
            let rise = |v: &Shape| v.level * 0.45 + v.bright * 0.55;
            let all = st.shapes.iter().map(rise);
            let (low, top) = all.fold((1f32, 0f32), |r, v| (r.0.min(v), r.1.max(v)));
            let high = |v: &Shape| 0.36 + 0.62 * (rise(v) - low) / (top - low).max(0.05);
            let block = |i: usize, at: Option<f32>| Block {
                ink: st.list[i].ink,
                tall: st.shapes.get(i).map_or(0.6, high),
                peaks: peaks(a, i),
                chosen: st.pick == i,
                used: st.used.get(i) == Some(&true),
                star: st.list[i].star,
                reach: match &st.lit {
                    Some(lit) => lit.get(i) == Some(&true),
                    None => st.list[i].note.is_some(),
                },
                at,
            };
            let stands = st.stands();
            let count = stands.len();
            let place = |i: usize| stands.binary_search(&i).ok();
            let mut still = st.wall.borrow_mut();
            if still.len() == (c.w * c.h * 4) as usize {
                c.put(&still);
            } else {
                let blocks: Vec<_> = stands.iter().map(|i| block(*i, None)).collect();
                forge::wall(c, &blocks);
                *still = c.copy();
            }
            if let Some((i, far)) = st.now
                && let Some(at) = place(i)
            {
                forge::block(c, &block(i, Some(far)), (at, count), st.glow);
            }
            if let Some(i) = st.over.filter(|_| a.press.is_none())
                && let Some(at) = place(i)
            {
                if forge::plot(c.w, count, 0).1 < 34. && a.riffs.beat.is_none() {
                    let far = st.now.filter(|v| v.0 == i).map(|v| v.1);
                    forge::lens(c, &block(i, far), at, count);
                } else {
                    forge::lift(c, st.list[i].ink, at, count);
                }
            }
            if let Some(i) = a.shop.gap {
                let new = a.press.as_ref().is_some_and(|p| p.target != "stoneWall");
                if new && a.shop_full() {
                    forge::lift(c, [255., 240., 214.], i, count);
                } else {
                    forge::gap(c, i, count);
                }
            }
        });
        if self.shop.open {
            self.shade_shop();
        }
        if self.riffs.open {
            self.shade_riffs();
        }
    }
}
