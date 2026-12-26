// SPDX-License-Identifier: GPL-3.0-or-later
//! The face of a sampler that plays a monolith: every sound in the recording is a stone,
//! and a note's velocity or key picks one.
use super::*;
use forge::Block;
use monolith_scan::{BARS, Scan, Shape};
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
        self.wav == other.wav && near(self.start, other.start) && near(self.end, other.end)
    }
}
pub(super) struct Stone {
    name: String,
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
    /// The sound the sampler is playing, and how far through it is.
    now: Option<(usize, f32)>,
    glow: f32,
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
    ("Fine", 10),
    ("Glide", 6),
    ("Vel Amount", 11),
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
            let (mid, side) = (body - wall - 7, (w * 36 / 100).min(430));
            return Layout {
                head: (8, 100, w, 43),
                left: (8, top, side, mid),
                slab: (0, 0, 0, 0),
                right: (15 + side, top, w - side - 7, mid),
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
        self.stones.read(&d);
        self.stones.picture();
        self.riff_sync();
        let writing = self.riffs.open;
        self.stones.used = if writing {
            self.riff_used()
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
        let more = if self.shop.open {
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
        if i == before || i >= st.list.len() {
            return;
        }
        for (name, text) in [
            ("stoneName", st.list[i].name.clone()),
            ("stoneKind", st.kind(i)),
        ] {
            if let Some(node) = self.doc.element_by_id(name) {
                self.doc.set_text(node, &text);
            }
        }
        self.stone_number();
    }

    fn stone_choose(&mut self, i: usize) {
        if i < self.stones.list.len() && self.stones.pick != i {
            self.stones.pick = i;
            self.stones.alike = None;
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
        let count = self.stones.list.len();
        let (left, pitch) = forge::plot(w, count, 0);
        let i = ((x as f32 - l as f32 - left) / pitch).max(0.) as usize;
        (count > 0).then(|| i.min(count - 1))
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
        }
        true
    }
    /// Follow the pointer over the wall.
    pub(super) fn stone_hover(&mut self, x: f64) {
        let on = self.nav.hover == "stoneWall";
        let over = on.then(|| self.stone_under(x)).flatten();
        self.visuals.dirty |= over != self.stones.over;
        self.stones.over = over;
    }
    /// The name of what is under the pointer, for the stones and the notes of a riff.
    pub(super) fn stone_hint(&self) -> Option<String> {
        match self.nav.hover.as_str() {
            "stoneWall" => self.stones.over.map(|i| self.stones.said(i)),
            "riffRoll" => self.riff_hint(self.nav.mouse.0 as f64),
            "riffTitle" => Some("Drag to a track in Arrange".into()),
            _ => None,
        }
    }
    pub(super) fn stone_sounding(&self) -> Vec<(i64, i64)> {
        let held = self.press.as_ref().is_some_and(|p| plays(&p.target));
        if held && self.shop.gap.is_some() {
            return vec![];
        }
        if !held && self.stones.until.is_none_or(|t| Instant::now() >= t) {
            return vec![];
        }
        let stone = self.stones.list.get(self.stones.pick);
        stone.and_then(|s| s.note).into_iter().collect()
    }
    pub(super) fn stone_step(&mut self, by: i64) {
        let last = self.stones.list.len() as i64 - 1;
        if last >= 0 {
            self.stone_choose((self.stones.pick as i64 + by).clamp(0, last) as usize);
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
            "stoneFamily" => {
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
        let mut r = x + w - 10;
        for (name, label, wide, on) in [
            ("shopOpen".into(), "Library", 70, self.shop.open),
            ("riffOpen".into(), "Riffs", 58, self.riffs.open),
            (format!("bypass{idx}"), "Bypass", 64, yes(&d["bypassed"])),
            ("modOpen".into(), "Mods", 54, false),
            ("zoneOpen".into(), "Map", 50, false),
            ("stoneControls".into(), "All controls", 90, false),
        ] {
            let class = if on { "forge on" } else { "forge" };
            b.add(&name, class, (r - wide, y + 8, wide, 27), label, "");
            r -= wide + 6;
        }
        let m = &d["monolith"];
        if self.w >= 920 && m.is_object() {
            let title = match rows(&m["wavs"]) {
                [one] => s(&one[2]).to_string(),
                many => format!("{} recordings", many.len()),
            };
            b.add(
                "",
                "nohit",
                (x + 222, y + 8, r - x - 236, 27),
                &format!(
                    "{}  \u{00b7}  {} sounds  \u{00b7}  Root {}",
                    title,
                    st.list.len(),
                    sampler::note(id(&m["zones"][0][1]))
                ),
                "color:#b3a698;font-size:12px",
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
        let (l, r) = (x + 26, x + w - 26);
        let floor = y + h - 38;
        let cap = if st.keyed { "KEY" } else { "VELOCITY" };
        b.add("", "forgeCap nohit", (l, y + 7, w - 176, 15), cap, "");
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
                (left, y + 6, wide, 19),
                label,
                "font-size:10px",
            );
        }
        let (nw, nh) = self.number_size();
        write!(b.html, "<img class='nohit' src='stoneNumber.png' style='position:absolute;left:{}px;top:{}px;width:{nw}px;height:{nh}px'>", l - 4, y + 23).unwrap();
        let tx = l + nw + 6;
        let middle = y + 23 + nh / 2;
        let size = if w < 260 { 13 } else { 18 };
        for (name, y, size, ink, text) in [
            (
                "stoneName",
                middle - size - 5,
                size,
                "#f2e6d3",
                stone.name.clone(),
            ),
            ("stoneKind", middle + 4, 11, "#b3a698", st.kind(i)),
        ] {
            write!(b.html, "<div id='{name}' class='box nohit' style='left:{tx}px;top:{y}px;width:{}px;height:{}px;font-size:{size}px;font-weight:650;color:{ink}'>{}</div>", (r - tx).max(10), size + 7, esc(&text)).unwrap();
        }
        let top = y + nh + 34;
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
        let give = st.chosen > 0 && !st.keyed && st.list[st.pick].note.is_some();
        let hear = if give { 52 } else { (r - l - 70).min(120) };
        b.add(
            "stoneHear",
            "forge on",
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
            b.add("stoneGive", "forge", area, &text, "");
        }
    }
    fn draw_forged_dials(&self, b: &mut PageMarkup, (x, y, w, h): Bounds) {
        let mut found: Vec<_> = DIALS
            .iter()
            .filter_map(|(name, rank)| Some((self.stone_param(name)?, *name, *rank)))
            .collect();
        b.add(
            "",
            "forgeCap nohit",
            (x + 26, y + 7, w - 52, 15),
            "SHAPE",
            "",
        );
        let (inner, tall) = (w - 24, h - 34);
        let bands = (tall / 78).clamp(1, 3);
        let cols = (inner / 62).clamp(2, 4);
        let mut ranks: Vec<_> = found.iter().map(|f| f.2).collect();
        ranks.sort_unstable();
        let last = ranks.get((bands * cols) as usize - 1).copied();
        found.retain(|f| last.is_none_or(|k| f.2 <= k));
        let (cw, ch) = (inner / cols, tall / bands);
        for (j, (k, name, _)) in found.into_iter().enumerate() {
            let v = &self.params[k];
            let cx = x + 12 + j as i32 % cols * cw;
            let size = (cw - 12).min(ch - 34).clamp(30, 108);
            let cy = y + 25 + j as i32 / cols * ch + (ch - size - 34).max(0) / 2;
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
    fn draw_wall(&self, b: &mut PageMarkup, (x, y, w, h): Bounds) {
        let list = &self.stones.list;
        let inner = (x + 12, y + 27, w - 24, h - 36);
        // A family's name stands over its own stones.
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
                b.add(
                    &format!("stoneFamily{from}"),
                    "forgeTab",
                    (inner.0 + l as i32 + 1, y + 5, wide, 19),
                    &family.to_uppercase(),
                    &format!("color:{ink};border-bottom:2px solid {ink};font-size:{size}px"),
                );
            }
            from = to;
        }
        if list.iter().all(|s| s.family.is_empty()) {
            let text = "Press a stone to hear it. Drag along the wall to compare them.";
            let area = (x + 26, y + 6, w - 52, 17);
            b.add("", "forgeCap nohit", area, text, "");
        }
        b.add("stoneWall", "stoneArt", inner, "", "");
    }

    fn stones_used(&self) -> Vec<bool> {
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
                slab.paint(c, stone.ink, st.glow, through);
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
            let count = st.list.len();
            let mut still = st.wall.borrow_mut();
            if still.len() == (c.w * c.h * 4) as usize {
                c.put(&still);
            } else {
                let blocks: Vec<_> = (0..count).map(|i| block(i, None)).collect();
                forge::wall(c, &blocks);
                *still = c.copy();
            }
            if let Some((i, far)) = st.now.filter(|v| v.0 < count) {
                forge::block(c, &block(i, Some(far)), (i, count), st.glow);
            }
            if let Some(i) = st.over.filter(|i| *i < count && a.press.is_none()) {
                forge::lift(c, st.list[i].ink, i, count);
            }
            if let Some(i) = a.shop.gap {
                forge::gap(c, i, count);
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
