// SPDX-License-Identifier: GPL-3.0-or-later
//! The Sound page. Spectrum, waterfall and track map share one frequency axis,
//! so a pointer in any of them reads the same frequency in all three.
use super::*;
use std::collections::{BTreeMap, VecDeque};
use view::PageMarkup;
use visuals::{Canvas, GOLD, ICE, Ink, MINT, ROSE, mix};

type Bounds = (i32, i32, i32, i32);
const BANDS: usize = 64;
const REGIONS: usize = 20;
const WATERFALL: usize = 240;
pub(super) const SPECTRUM: usize = 0;
pub(super) const FALL: usize = 1;
pub(super) const MAP: usize = 2;
pub(super) const LOUD: usize = 3;
pub(super) const FIELD: usize = 4;
pub(super) const PHASE: usize = 5;
pub(super) const WAVE: usize = 6;
const SONG: usize = 7;
const NAMES: [&str; 8] = [
    "SPECTRUM",
    "WATERFALL",
    "TRACKS",
    "LOUDNESS",
    "STEREO",
    "MONO SAFETY",
    "WAVEFORM",
    "SONG",
];
const READINGS: [&str; 5] = ["soundM", "soundS", "soundI", "soundP", "soundC"];

#[derive(Default)]
pub(super) struct Sound {
    pub hold: bool,
    pub large: Option<usize>,
    /// A window of its own shows one panel and never the rest.
    pub pinned: bool,
    pub loads: bool,
    load: V,
    health: V,
    data: V,
    peak: Option<f64>,
    ceiling: Vec<f32>,
    fall: VecDeque<[f32; 96]>,
    dots: VecDeque<Vec<(f32, f32)>>,
    tracks: HashMap<i64, [f32; BANDS]>,
    phase: Vec<Option<f32>>,
    loud: VecDeque<[Option<f32>; 2]>,
    /// Level heard at each half beat of the song.
    energy: BTreeMap<i32, f32>,
    mouse: Option<(i32, i32)>,
    first: usize,
    beat: u8,
    /// Frames still owed after the last change. Readings refresh every third.
    settle: u8,
    playhead: f64,
    pub shown: HashMap<&'static str, String>,
}
fn level(db: f64) -> f32 {
    ((db + 90.) / 90.).clamp(0., 1.) as f32
}
fn hertz(u: f64) -> f64 {
    20. * 1000f64.powf(u)
}
fn place(hz: f64) -> f64 {
    (hz / 20.).log(1000.)
}
/// C3 is note 60 here, as in the piano roll.
fn pitch(hz: f64) -> String {
    let note = (69. + 12. * (hz / 440.).log2()).round() as i32;
    let names = [
        "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B",
    ];
    format!(
        "{}{}",
        names[note.rem_euclid(12) as usize],
        note.div_euclid(12) - 2
    )
}
fn frequency(hz: f64) -> String {
    if hz < 1000. {
        format!("{hz:.0} Hz")
    } else {
        format!("{:.2} kHz", hz / 1000.)
    }
}
fn decibels(v: f32) -> String {
    if v <= 0. {
        "silent".into()
    } else {
        format!("{:.0} dB", v * 90. - 90.)
    }
}
fn ink(track: &V) -> Ink {
    let rgb = u32::from_str_radix(view::tint(track).trim_start_matches('#'), 16).unwrap_or(0);
    [16, 8, 0].map(|shift| ((rgb >> shift) & 255) as f32)
}
fn inside((x, y, w, h): Bounds, (px, py): (i32, i32)) -> bool {
    px >= x && px < x + w && py >= y && py < y + h
}
fn spectrum_ink(u: f32) -> Ink {
    if u < 0.53 {
        mix(ICE, MINT, u / 0.53)
    } else {
        mix(MINT, GOLD, (u - 0.53) / 0.47)
    }
}

impl Sound {
    fn at(&self, track: i64, u: f64) -> f32 {
        self.tracks
            .get(&track)
            .map_or(0., |line| visuals::sample(line, u as f32).clamp(0., 1.))
    }
    fn clear(&mut self) {
        *self = Self {
            large: self.large,
            pinned: self.pinned,
            loads: self.loads,
            first: self.first,
            mouse: self.mouse,
            energy: std::mem::take(&mut self.energy),
            ..Default::default()
        };
    }
    /// Another project is another song. Keep the layout, drop what was heard.
    pub fn forget(&mut self) {
        self.energy.clear();
        self.first = 0;
        self.clear();
    }
    /// Whether the picture changed.
    fn spectra(&mut self, data: &V) -> bool {
        let mut moved = !self.tracks.is_empty();
        for v in self.tracks.values_mut().flatten() {
            *v = (*v - 0.05).max(0.);
        }
        for item in rows(&data["tracks"]) {
            let line = self.tracks.entry(id(&item["id"])).or_insert([0.; BANDS]);
            for (v, d) in line.iter_mut().zip(rows(&item["bands"])) {
                *v = v.max(level(n(d)));
            }
        }
        self.tracks.retain(|_, line| line.iter().any(|&v| v > 0.));
        moved |= !self.tracks.is_empty();
        if let Some(stereo) = data["stereo"].as_array() {
            let phase: Vec<_> = stereo
                .iter()
                .map(|v| v.as_f64().map(|v| v as f32))
                .collect();
            moved |= phase != self.phase;
            self.phase = phase;
        }
        moved
    }
}

impl Workspace {
    fn heard(&self, t: &V) -> bool {
        let solo = rows(&self.model["tracks"])
            .iter()
            .any(|t| yes(&t["soloed"]));
        !yes(&t["muted"]) && (!solo || yes(&t["soloed"]))
    }
    /// Tracks at a frequency, loudest first.
    fn owners(&self, u: f64) -> Vec<(&V, f32)> {
        let mut list: Vec<_> = rows(&self.model["tracks"])
            .iter()
            .filter(|t| self.heard(t))
            .map(|t| (t, self.sound.at(id(&t["id"]), u)))
            .filter(|(_, v)| *v > 0.15)
            .collect();
        list.sort_by(|a, b| b.1.total_cmp(&a.1));
        list
    }
    fn song_length(&self) -> f64 {
        let end = rows(&self.model["clips"])
            .iter()
            .filter(|c| c["view"] != "session")
            .map(|c| n(&c["startBeat"]) + n(&c["lengthBeats"]))
            .fold(self.bar() * 4., f64::max);
        (end / self.bar()).ceil() * self.bar()
    }
    pub(super) fn sound_read(&mut self, data: &V, spectra: &V, pulse: bool) {
        if self.page != Sound || self.sound.hold {
            return;
        }
        if data["load"].is_object() {
            self.sound.load = data["load"].clone();
            self.sound.health = data["health"].clone();
            self.rebuild |= self.sound.loads;
        }
        // The host sends a frame of silence too. Painting each one keeps an
        // idle page uploading the whole surface, so follow what changed.
        let mut moved = false;
        if data.is_object() {
            moved = self.visuals.active();
            self.visuals.read(data, pulse);
            moved |= self.visuals.active();
            let line = self.visuals.line();
            let s = &mut self.sound;
            moved |= s.ceiling.len() != 96;
            s.ceiling.resize(96, 0.);
            for (p, v) in s.ceiling.iter_mut().zip(line) {
                let next = (*p - 0.0012).max(v);
                moved |= next != *p;
                *p = next;
            }
            if data["dots"].is_array() {
                let fixed = |v: &V| (n(v) / 32767.) as f32;
                let dots: Vec<_> = rows(&data["dots"])
                    .chunks_exact(2)
                    .take(256)
                    .filter_map(|p| Some((fixed(p.first()?), fixed(p.get(1)?))))
                    .collect();
                moved |= s.dots.len() < 5 || s.dots.iter().any(|d| *d != dots);
                s.dots.push_front(dots);
                s.dots.truncate(5);
            } else {
                moved |= s.dots.pop_back().is_some();
            }
            if let Some(v) = data["peak"].as_f64() {
                let peak = Some(s.peak.unwrap_or(v).max(v));
                moved |= peak != s.peak;
                s.peak = peak;
            }
            if pulse {
                s.beat = s.beat.wrapping_add(1);
                // Rows past the end of either history draw as silence.
                moved |= s.fall.iter().any(|row| *row != line)
                    || (s.fall.len() < WATERFALL && line != [0.; 96]);
                s.fall.push_front(line);
                s.fall.truncate(WATERFALL);
                if s.beat.is_multiple_of(2) {
                    let loud = ["momentary", "short"].map(|k| data[k].as_f64().map(|v| v as f32));
                    moved |= s.loud.iter().any(|v| *v != loud)
                        || (s.loud.len() < 720 && loud != [None; 2]);
                    s.loud.push_back(loud);
                    if s.loud.len() > 720 {
                        s.loud.pop_front();
                    }
                }
                if yes(&self.transport["playing"]) {
                    let key = (n(&self.transport["positionBeats"]) * 2.) as i32;
                    let heard = line.iter().copied().fold(0., f32::max);
                    moved |= s.energy.insert(key, heard) != Some(heard);
                }
            }
            for key in ["momentary", "short", "integrated", "correlation"] {
                moved |= s.data[key] != data[key];
                s.data[key] = data[key].clone();
            }
            let playhead = n(&self.transport["positionBeats"]);
            moved |= std::mem::replace(&mut s.playhead, playhead) != playhead;
        }
        if spectra.is_object() {
            moved |= self.sound.spectra(spectra);
        }
        let s = &mut self.sound;
        if moved {
            s.settle = 3;
        }
        if s.settle > 0 {
            self.visuals.dirty = true;
            s.settle -= u8::from(pulse && !moved);
        }
    }
    fn gutter(&self) -> i32 {
        if self.w >= 900 { 152 } else { 118 }
    }
    fn sound_column(&self) -> i32 {
        if self.w >= 1000 && self.h >= 560 && self.sound.large.is_none() {
            (self.w * 31 / 100).clamp(340, 620)
        } else {
            0
        }
    }
    /// Plot areas. Captions, scales and names sit outside them.
    fn sound_layout(&self) -> Vec<(usize, Bounds)> {
        let (top, foot) = (134, self.h - 38);
        let left = self.gutter();
        let column = self.sound_column();
        let full = self.w - 14 - left;
        match self.sound.large {
            Some(k) if k <= MAP => return vec![(k, (left, top, full, foot - top - 20))],
            Some(LOUD) => return vec![(LOUD, (14, top + 48, self.w - 28, foot - top - 48))],
            Some(k) => return vec![(k, (14, top, self.w - 28, foot - top))],
            None => {}
        }
        let mut out = vec![];
        let song = if self.h >= 520 { 50 } else { 0 };
        let end = foot - if song > 0 { song + 12 } else { 0 };
        let width = full - if column > 0 { column + 16 } else { 0 };
        let space = end - 18 - top;
        let fall = if self.h >= 520 { space / 5 } else { 0 };
        let spectrum = space * 2 / 5;
        out.push((SPECTRUM, (left, top, width, spectrum)));
        let mut y = top + spectrum + 6;
        if fall > 0 {
            out.push((FALL, (left, y, width, fall)));
            y += fall + 6;
        }
        out.push((MAP, (left, y, width, end - 18 - y)));
        if column > 0 {
            let x = self.w - 14 - column;
            let room = end - top;
            let field = (room * 29 / 100).min((column - 12) / 2);
            let graph = room / 9;
            let y = top + 60;
            out.push((LOUD, (x, y, column, graph)));
            let y = y + graph + 28;
            out.push((FIELD, (x, y, field, field)));
            out.push((PHASE, (x + field + 12, y, column - field - 12, field)));
            let y = y + field + 28;
            out.push((WAVE, (x, y, column, room / 10)));
        }
        if song > 0 {
            out.push((SONG, (left, foot - song, full, song)));
        }
        out
    }
    fn sound_bounds(&self, k: usize) -> Option<Bounds> {
        self.sound_layout()
            .into_iter()
            .find(|v| v.0 == k)
            .map(|v| v.1)
    }
    /// First row, visible rows and row height of the track map.
    fn lane_rows(&self, h: i32) -> (usize, usize, i32) {
        let count = rows(&self.model["tracks"]).len();
        let visible = ((h / 15).max(1) as usize).min(count.max(1));
        let row = (h / visible as i32).clamp(1, 34);
        (
            self.sound.first.min(count.saturating_sub(visible)),
            visible,
            row,
        )
    }
    pub(super) fn sound_wheel(&mut self, step: i32) {
        let Some((_, _, _, h)) = self.sound_bounds(MAP) else {
            return;
        };
        let (first, visible, _) = self.lane_rows(h);
        let last = rows(&self.model["tracks"]).len().saturating_sub(visible);
        self.sound.first = first.saturating_add_signed(step as isize).min(last);
        self.rebuild = true;
    }
    pub(super) fn sound_move(&mut self, point: Option<(i32, i32)>) {
        let next = point.filter(|p| self.sound_layout().iter().any(|(_, b)| inside(*b, *p)));
        if next != self.sound.mouse {
            self.sound.mouse = next;
            self.visuals.dirty = true;
            self.sound_text(true);
        }
    }
    fn pointed(&self) -> Option<(usize, f64, f64)> {
        let p = self.sound.mouse?;
        let (k, (x, y, w, h)) = self
            .sound_layout()
            .into_iter()
            .find(|(_, b)| inside(*b, p))?;
        Some((
            k,
            (p.0 - x) as f64 / (w - 1).max(1) as f64,
            (p.1 - y) as f64 / (h - 1).max(1) as f64,
        ))
    }
    fn map_track(&self, v: f64) -> Option<&V> {
        let (_, _, _, h) = self.sound_bounds(MAP)?;
        let (first, visible, row) = self.lane_rows(h);
        let i = (v * (h - 1) as f64) as usize / row as usize;
        (i < visible)
            .then(|| self.model["tracks"].get(first + i))
            .flatten()
    }
    pub(super) fn sound_press(&mut self, k: usize, x: f64, y: f64, clicks: i64) -> V {
        self.sound.mouse = Some((x as i32, y as i32));
        if clicks >= 2 && k != SONG {
            return self.sound_action("soundLarge", k as i64);
        }
        let Some((k, u, v)) = self.pointed() else {
            return V::Null;
        };
        let track = match k {
            SONG => {
                return op(
                    "transport.seek",
                    json!({"positionBeats":(u * self.song_length()).round()}),
                );
            }
            SPECTRUM | FALL => self.owners(u).first().map(|(t, _)| id(&t["id"])),
            MAP => self.map_track(v).map(|t| id(&t["id"])),
            _ => None,
        };
        match track {
            Some(track) if track != self.track => self.action(&format!("track{track}")),
            _ => V::Null,
        }
    }
    pub(super) fn sound_action(&mut self, what: &str, k: i64) -> V {
        match what {
            "soundHold" => self.sound.hold = !self.sound.hold,
            "soundStyle" => self.visuals.style = (self.visuals.style + 1) % 3,
            "soundLoads" => self.sound.loads = !self.sound.loads,
            "soundLarge" if !self.sound.pinned => {
                let k = k as usize;
                self.sound.large = (self.sound.large != Some(k) && k < SONG).then_some(k);
                self.sound.mouse = None;
            }
            "soundReset" => {
                self.sound.clear();
                self.visuals.clear();
                return op("workspace.analysis", json!({"reset":true}));
            }
            _ => {}
        }
        V::Null
    }
    fn readout(&self) -> String {
        let Some((k, u, v)) = self.pointed() else {
            return if self.sound.hold {
                "Held. Resume to follow the mix again."
            } else if !self.visuals.active() {
                "Press Play to see the mix."
            } else if self.sound.large.is_none_or(|k| k <= MAP) {
                "Point at a frequency to see which tracks are there."
            } else {
                ""
            }
            .into();
        };
        match k {
            SPECTRUM | FALL | MAP => {
                let hz = hertz(u);
                let master = visuals::sample(&self.visuals.line(), u as f32).clamp(0., 1.);
                let mut text = format!(
                    "{} \u{b7} {} \u{b7} Mix {}",
                    frequency(hz),
                    pitch(hz),
                    decibels(master)
                );
                let owners = self.owners(u);
                if k == MAP
                    && let Some(t) = self.map_track(v)
                {
                    let v = self.sound.at(id(&t["id"]), u);
                    text += &format!(" \u{b7} {} {}", s(&t["name"]), decibels(v));
                } else if !owners.is_empty() {
                    text += " \u{b7} Loudest: ";
                    text += &owners
                        .iter()
                        .take(3)
                        .map(|(t, v)| format!("{} {}", s(&t["name"]), decibels(*v)))
                        .collect::<Vec<_>>()
                        .join(", ");
                }
                text
            }
            LOUD => {
                let back = ((1. - u) * 719.) as usize;
                let value = self
                    .sound
                    .loud
                    .len()
                    .checked_sub(back + 1)
                    .and_then(|i| self.sound.loud[i][0]);
                format!(
                    "{:.0} s ago \u{b7} {}",
                    back as f64 / 12.,
                    value.map_or("silent".into(), |v| format!("{v:.1} LUFS momentary"))
                )
            }
            PHASE => {
                let i = ((u * REGIONS as f64) as usize).min(REGIONS - 1);
                let hz = frequency(hertz((i as f64 + 0.5) / REGIONS as f64));
                match self.sound.phase.get(i).copied().flatten() {
                    Some(c) if c < 0. => {
                        format!("{hz} \u{b7} Correlation {c:+.2}. Loses level in mono.")
                    }
                    Some(c) => format!("{hz} \u{b7} Correlation {c:+.2}"),
                    None => format!("{hz} \u{b7} silent"),
                }
            }
            SONG => {
                let beat = u * self.song_length();
                format!(
                    "Bar {} \u{b7} Click to move the playhead here",
                    (beat / self.bar()) as i32 + 1
                )
            }
            FIELD => "Vertical is mono. Horizontal is out of phase.".into(),
            _ => "Left mint, right amber. The last few milliseconds.".into(),
        }
    }
    /// Update text nodes in place, only when their content changes.
    pub(super) fn sound_text(&mut self, now: bool) {
        if !now && !self.sound.beat.is_multiple_of(3) {
            return;
        }
        let d = &self.sound.data;
        let read =
            |v: Option<f64>, digits: usize| v.map_or("--".into(), |v| format!("{v:.digits$}"));
        let values = [
            read(d["momentary"].as_f64(), 1),
            read(d["short"].as_f64(), 1),
            read(d["integrated"].as_f64(), 1),
            read(self.sound.peak, 1),
            read(d["correlation"].as_f64(), 2),
        ];
        let text: Vec<_> = READINGS
            .into_iter()
            .zip(values)
            .chain([("soundReadout", self.readout())])
            .collect();
        for (name, value) in text {
            if self.sound.shown.get(name) != Some(&value)
                && let Some(node) = self.doc.element_by_id(name)
            {
                self.doc
                    .set_text(node, if value.is_empty() { " " } else { &value });
                self.sound.shown.insert(name, value);
            }
        }
    }
    /// A rebuilt document starts with empty text nodes.
    pub(super) fn sound_fresh(&mut self) {
        self.sound.shown.clear();
        self.sound_text(true);
    }
    pub(super) fn sound_strips(&mut self) {
        for name in READINGS.into_iter().chain(["soundReadout", "counter"]) {
            if let Some(r) = self.control_bounds(name) {
                self.strips.push(r);
            }
        }
    }

    pub(super) fn draw_sound(&self, b: &mut PageMarkup) {
        let left = self.gutter();
        let large = self.sound.large;
        let mut right = self.w - 14;
        let mut keys = vec![
            ("soundReset", "Reset", 62, false),
            (
                "soundHold",
                if self.sound.hold { "Resume" } else { "Hold" },
                72,
                self.sound.hold,
            ),
        ];
        if self.w >= 420 && large.is_none_or(|k| k == SPECTRUM) {
            keys.push((
                "soundStyle",
                ["Lines", "Trails", "Halo"][self.visuals.style],
                66,
                false,
            ));
        }
        if self.sound_column() > 0 {
            keys.push(("soundLoads", "CPU", 52, self.sound.loads));
        }
        if large.is_some() && !self.sound.pinned {
            keys.push(("soundLarge99", "Show all", 82, true));
        }
        for (name, label, w, on) in keys {
            right -= w;
            b.button(name, (right, 101, w - 6, 26), label, on);
        }
        b.add(
            "soundReadout",
            "nohit",
            (14, 101, right - 24, 26),
            " ",
            "font-size:13px;font-weight:600;color:#cfe0f2",
        );
        for (k, (x, y, w, h)) in self.sound_layout() {
            b.add(
                &format!("soundView{k}"),
                "",
                (x, y, w, h),
                "",
                "background:#0a1119",
            );
            let caption = match k {
                SPECTRUM | FALL | SONG => (12, y, left - 42, 18),
                LOUD => (x, y - 62, w, 18),
                _ => (x, y - 21, w - 48, 18),
            };
            if k == SONG {
                b.text("cap", caption, NAMES[k]);
            } else if k != MAP && !self.sound.pinned && large.is_none_or(|k| k <= MAP) {
                self.slot_key_button(
                    b,
                    &format!("soundLarge{k}"),
                    "cap key",
                    caption,
                    NAMES[k],
                    if large.is_some() {
                        "Show every panel"
                    } else {
                        "Enlarge   /   Double-click the panel"
                    },
                );
            }
            let scale = |b: &mut PageMarkup, y: i32, label: &str| {
                b.add(
                    "",
                    "nohit",
                    (left - 36, y - 8, 30, 16),
                    label,
                    "font-size:10px;color:#7f91a8;justify-content:flex-end",
                );
            };
            match k {
                SPECTRUM if self.visuals.style == 0 && h > 60 => {
                    for db in [20, 40, 60, 80] {
                        scale(b, y + h * db / 90, &format!("-{db}"));
                    }
                }
                FALL if h > 34 => {
                    scale(b, y + 8, "now");
                    scale(b, y + h - 8, "10 s");
                }
                MAP => self.map_names(b, y, h),
                _ => {}
            }
        }
        let axis = [MAP, FALL, SPECTRUM]
            .iter()
            .find_map(|k| self.sound_bounds(*k));
        if let Some((x, y, w, h)) =
            axis.filter(|_| self.visuals.style == 0 || large != Some(SPECTRUM))
        {
            for (hz, label) in [
                (20., "20"),
                (50., "50"),
                (100., "100"),
                (200., "200"),
                (500., "500"),
                (1000., "1k"),
                (2000., "2k"),
                (5000., "5k"),
                (10000., "10k"),
            ] {
                if w < 330 && !matches!(label, "100" | "1k" | "10k") {
                    continue;
                }
                b.add(
                    "",
                    "nohit",
                    (x + (place(hz) * w as f64) as i32 - 20, y + h + 1, 40, 16),
                    label,
                    "font-size:10px;color:#8fa1b8;justify-content:center",
                );
            }
        }
        if let Some((x, y, w, _)) = self.sound_bounds(LOUD) {
            let cell = w / 4;
            for (i, label) in ["Momentary", "Short", "Whole song", "Peak"]
                .into_iter()
                .enumerate()
            {
                let px = x + i as i32 * cell;
                b.add(
                    READINGS[i],
                    "nohit",
                    (px, y - 44, cell, 24),
                    " ",
                    "font-size:19px;font-weight:700;color:#74e8ce",
                );
                b.text("muted", (px, y - 21, cell, 17), label);
            }
        }
        if let Some((x, y, w, _)) = self.sound_bounds(FIELD).filter(|_| large.is_none()) {
            b.add(
                "soundC",
                "nohit",
                (x + w - 44, y - 21, 44, 18),
                " ",
                "font-size:12px;font-weight:700;color:#74e8ce;justify-content:flex-end",
            );
        }
        if let Some((x, y, w, h)) = self.sound_bounds(WAVE).filter(|_| large.is_none()) {
            let top = y + h + 12;
            let end = self.sound_bounds(SONG).map_or(self.h - 38, |v| v.1 - 10);
            if self.sound.loads {
                self.sound_loads(b, (x, top, w, end - top));
            } else {
                self.sound_chain(b, (x, top, w, end - top));
            }
        }
    }
    fn map_names(&self, b: &mut PageMarkup, y: i32, h: i32) {
        let left = self.gutter();
        let (first, visible, row) = self.lane_rows(h);
        for (i, t) in rows(&self.model["tracks"])
            .iter()
            .skip(first)
            .take(visible)
            .enumerate()
        {
            let k = id(&t["id"]);
            let top = y + i as i32 * row;
            let keys = if left >= 150 { 42 } else { 0 };
            b.add(
                &format!("track{k}_map"),
                if self.track == k {
                    "mapName on"
                } else {
                    "mapName"
                },
                (10, top, left - 16 - keys, row - 1),
                s(&t["name"]),
                &format!(
                    "border-left:3px solid {}{}",
                    view::tint(t),
                    if self.heard(t) { "" } else { ";opacity:0.45" }
                ),
            );
            if keys == 0 {
                continue;
            }
            for (j, (name, label, field, lit)) in [
                ("mute", "M", "muted", "mapKey muted"),
                ("solo", "S", "soloed", "mapKey solo"),
            ]
            .into_iter()
            .enumerate()
            {
                b.add(
                    &format!("{name}{k}"),
                    if yes(&t[field]) { lit } else { "mapKey" },
                    (left - 46 + j as i32 * 20, top, 19, (row - 1).min(20)),
                    label,
                    "",
                );
            }
        }
    }
    fn sound_chain(&self, b: &mut PageMarkup, (x, y, w, h): Bounds) {
        if h < 60 || self.track().is_null() {
            return;
        }
        b.text("title", (x, y, w, 22), s(&self.track()["name"]));
        let devices = self.track_devices(self.track);
        let capacity = ((h - 24 - 36) / 31).max(0) as usize;
        let shown = if devices.len() > capacity {
            capacity.saturating_sub(1)
        } else {
            devices.len()
        };
        let mut top = y + 24;
        for (i, _) in devices.iter().take(shown) {
            self.slot_row(b, *i, "_snd", (x, top, w));
            top += 31;
        }
        if devices.len() > shown {
            b.button(
                "slotRest0_snd",
                (x, top, w, 27),
                &format!("{} more", devices.len() - shown),
                false,
            );
            top += 31;
        }
        self.chain_buttons(b, x, top + 2, w);
    }
    fn sound_loads(&self, b: &mut PageMarkup, (x, y, w, h): Bounds) {
        let (load, health) = (&self.sound.load, &self.sound.health);
        let percent = |v: &V| {
            v.as_f64()
                .map_or("--".into(), |v| format!("{:.0}%", v * 100.))
        };
        b.text(
            "title",
            (x, y, w, 22),
            &format!(
                "CPU {} \u{b7} Audio {} \u{b7} Dropouts {}",
                percent(&load["cpu"]),
                percent(&health["callbackLoad"]),
                health["xrunCount"]
                    .as_u64()
                    .map_or("--".into(), |v| v.to_string())
            ),
        );
        let share = |v: &V| n(&v["callback"]) + n(&v["ahead"]);
        let mut items: Vec<_> = rows(&load["entries"])
            .iter()
            .filter(|v| !yes(&v["child"]))
            .collect();
        items.sort_by(|a, b| share(b).total_cmp(&share(a)));
        let top = items.first().map_or(1., |v| share(v)).max(0.001);
        let lines = ((h - 26) / 22).max(0) as usize;
        for (i, v) in items.iter().take(lines).enumerate() {
            let py = y + 26 + i as i32 * 22;
            b.add(
                &format!("track{}_load", id(&v["track"])),
                "mapName",
                (x, py, w * 2 / 5, 20),
                s(&v["name"]),
                "",
            );
            b.add(
                "",
                "nohit",
                (
                    x + w * 2 / 5 + 8,
                    py + 6,
                    (share(v) / top * (w * 3 / 5 - 62) as f64) as i32,
                    8,
                ),
                "",
                "background:#74e8ce;border-radius:2px",
            );
            b.add(
                "",
                "nohit",
                (x + w - 48, py, 48, 20),
                &format!("{:.1}%", share(v) * 100.),
                "font-size:11px;color:#aab6c5;justify-content:flex-end",
            );
        }
        if items.is_empty() {
            b.text("muted", (x, y + 26, w, 22), "Measuring...");
        }
    }

    pub(super) fn paint_sound(&self, k: usize, c: &mut Canvas) {
        match k {
            SPECTRUM => self.paint_spectrum(c),
            FALL => self.paint_fall(c),
            MAP => self.paint_map(c),
            LOUD => self.paint_loudness(c),
            FIELD => self.paint_field(c),
            PHASE => self.paint_phase(c),
            WAVE => {
                c.ground(false);
                for x in 0..c.w {
                    c.blend(x, c.h / 2, ICE, 0.16);
                }
                let (mid, reach) = ((c.h - 1) as f32 * 0.5, c.h as f32 * 0.46);
                self.visuals.stereo(c, mid, reach);
            }
            _ => self.paint_song(c),
        }
        let Some((at, u, _)) = self.pointed() else {
            return;
        };
        let shared = at <= MAP && k <= MAP && !(k == SPECTRUM && self.visuals.style > 0);
        if shared || (at == k && matches!(k, LOUD | PHASE | SONG)) {
            let x = (u * (c.w - 1) as f64).round() as i32;
            for y in 0..c.h {
                c.blend(x, y, [235., 244., 255.], 0.55);
            }
        }
    }
    fn axis(&self, c: &mut Canvas) {
        for hz in [50., 100., 200., 500., 1000., 2000., 5000., 10000.] {
            let x = (place(hz) * (c.w - 1) as f64) as i32;
            let a = if matches!(hz as i32, 100 | 1000 | 10000) {
                0.2
            } else {
                0.1
            };
            for y in 0..c.h {
                c.blend(x, y, ICE, a);
            }
        }
    }
    fn paint_spectrum(&self, c: &mut Canvas) {
        if self.visuals.style > 0 {
            return self.visuals.panorama(c);
        }
        c.ground(false);
        self.axis(c);
        for db in [20, 40, 60, 80] {
            for x in 0..c.w {
                c.blend(x, c.h * db / 90, ICE, 0.1);
            }
        }
        let foot = (c.h - 1) as f32;
        let last = (c.w - 1).max(1) as f32;
        let line = self.visuals.line();
        for x in 0..c.w {
            let u = x as f32 / last;
            let tone = spectrum_ink(u);
            let v = visuals::sample(&line, u).clamp(0., 1.);
            if v < 0.004 {
                continue;
            }
            let top = foot * (1. - v);
            for y in top as i32..c.h {
                let fall = (y as f32 - top) / (foot - top).max(1.);
                c.blend(x, y, tone, 0.34 - 0.24 * fall);
            }
        }
        let trace = |c: &mut Canvas,
                     value: &dyn Fn(f32) -> f32,
                     tone: &dyn Fn(f32) -> Ink,
                     a: f32,
                     halo: i32| {
            let mut prev = None;
            for x in 0..c.w {
                let u = x as f32 / last;
                let v = value(u).clamp(0., 1.);
                let y = foot * (1. - v);
                if v > 0.004 {
                    c.trace(x, prev.unwrap_or(y), y, tone(u), a, halo);
                }
                prev = Some(y);
            }
        };
        for t in rows(&self.model["tracks"]) {
            let key = id(&t["id"]);
            if key != self.track
                && self.heard(t)
                && let Some(row) = self.sound.tracks.get(&key)
            {
                let tone = ink(t);
                trace(c, &|u| visuals::sample(row, u), &|_| tone, 0.42, 2);
            }
        }
        if self.sound.ceiling.len() == 96 {
            let peak: [f32; 96] = std::array::from_fn(|i| self.sound.ceiling[i]);
            trace(
                c,
                &|u| visuals::sample(&peak, u),
                &|_| [214., 226., 240.],
                0.3,
                2,
            );
        }
        trace(c, &|u| visuals::sample(&line, u), &spectrum_ink, 0.95, 5);
        if let Some(row) = self.sound.tracks.get(&self.track)
            && self.heard(self.track())
        {
            let tone = mix(ink(self.track()), [255.; 3], 0.25);
            trace(c, &|u| visuals::sample(row, u), &|_| tone, 1., 7);
        }
    }
    fn paint_fall(&self, c: &mut Canvas) {
        let palette = visuals::heat();
        let span = (c.w - 1).max(1) as f32;
        let columns: Vec<_> = (0..c.w)
            .map(|x| {
                let at = x as f32 / span * 95.;
                (at as usize, at.fract())
            })
            .collect();
        for y in 0..c.h {
            let row = y as usize * WATERFALL / c.h as usize;
            let line = self.sound.fall.get(row);
            for (x, &(i, t)) in columns.iter().enumerate() {
                let v = line.map_or(0., |l| l[i] + (l[(i + 1).min(95)] - l[i]) * t);
                c.set(x as i32, y, palette[(v.clamp(0., 1.) * 255.) as usize]);
            }
        }
        self.axis(c);
    }
    fn paint_map(&self, c: &mut Canvas) {
        c.ground(false);
        self.axis(c);
        let (first, visible, row) = self.lane_rows(c.h);
        let all = rows(&self.model["tracks"]);
        let span = (c.w - 1).max(1) as f32;
        // The loudest track in each column is drawn at full strength.
        let lines: Vec<_> = all
            .iter()
            .filter(|t| self.heard(t))
            .filter_map(|t| self.sound.tracks.get(&id(&t["id"])))
            .collect();
        let loudest: Vec<f32> = (0..c.w)
            .map(|x| {
                lines
                    .iter()
                    .map(|l| visuals::sample(l, x as f32 / span))
                    .fold(0.05, f32::max)
            })
            .collect();
        for (i, t) in all.iter().skip(first).take(visible).enumerate() {
            let top = i as i32 * row;
            let key = id(&t["id"]);
            for x in 0..c.w {
                if key == self.track {
                    for y in top..top + row - 1 {
                        c.blend(x, y, [120., 150., 190.], 0.13);
                    }
                }
                c.blend(x, top + row - 1, ICE, 0.1);
            }
            let Some(line) = self.sound.tracks.get(&key) else {
                continue;
            };
            let tone = ink(t);
            let strength = if self.heard(t) { 1. } else { 0.25 };
            let room = (row - 2).max(1) as f32;
            for x in 0..c.w {
                let v = visuals::sample(line, x as f32 / span).clamp(0., 1.);
                if v < 0.01 {
                    continue;
                }
                let leads = v >= loudest[x as usize] - 0.001;
                let height = (v * v * 1.15).min(1.) * room;
                let a = strength * if leads { 0.95 } else { 0.42 };
                for j in 0..height.ceil() as i32 {
                    let cover = (height - j as f32).min(1.);
                    c.blend(x, top + row - 2 - j, tone, a * cover);
                }
            }
        }
    }
    fn paint_loudness(&self, c: &mut Canvas) {
        c.ground(false);
        let foot = (c.h - 1) as f32;
        let y = |v: f32| (-v / 48.).clamp(0., 1.) * foot;
        for x in (0..c.w).step_by(4) {
            c.blend(x, y(-14.) as i32, GOLD, 0.45);
        }
        let mut prev = [None; 2];
        for x in 0..c.w {
            let back = (c.w - 1 - x) as usize * 719 / (c.w - 1).max(1) as usize;
            let values = self
                .sound
                .loud
                .len()
                .checked_sub(back + 1)
                .map_or([None; 2], |i| self.sound.loud[i].map(|v| v.map(y)));
            if let Some(top) = values[0] {
                for y in top as i32..c.h {
                    c.blend(x, y, MINT, 0.16);
                }
            }
            for (i, ink) in [MINT, GOLD].into_iter().enumerate() {
                if let Some(v) = values[i] {
                    c.trace(x, prev[i].unwrap_or(v), v, ink, 0.9, 3);
                }
                prev[i] = values[i];
            }
        }
    }
    fn paint_field(&self, c: &mut Canvas) {
        c.ground(false);
        let (cx, cy) = (c.w as f32 * 0.5, c.h as f32 * 0.5);
        let r = cx.min(cy) * 0.94;
        for j in 0..=r as i32 {
            for (dx, dy) in [(0, j), (0, -j), (j, 0), (-j, 0)] {
                c.blend(cx as i32 + dx, cy as i32 + dy, ICE, 0.18);
            }
        }
        for j in 0..720 {
            let (s, t) = (j as f32 * std::f32::consts::TAU / 720.).sin_cos();
            c.blend((cx + r * s) as i32, (cy + r * t) as i32, ICE, 0.3);
        }
        // Fill the circle at any level. Loudness has its own panel.
        let top = self
            .sound
            .dots
            .iter()
            .flatten()
            .map(|(l, r)| (l - r).hypot(l + r) * 0.5)
            .fold(0.02, f32::max);
        for (age, dots) in self.sound.dots.iter().enumerate().rev() {
            let a = 0.75 / (1. + age as f32);
            for &(l, right) in dots {
                let (side, mid) = ((l - right) * 0.5 / top, (l + right) * 0.5 / top);
                let tone = mix(MINT, ROSE, (side.abs() * 1.4 - mid.abs()).clamp(0., 1.));
                let (x, y) = ((cx - side * r) as i32, (cy - mid * r) as i32);
                for (dx, dy, k) in [
                    (0, 0, 1.),
                    (1, 0, 0.6),
                    (0, 1, 0.6),
                    (-1, 0, 0.3),
                    (0, -1, 0.3),
                ] {
                    c.blend(x + dx, y + dy, tone, a * k);
                }
            }
        }
    }
    fn paint_phase(&self, c: &mut Canvas) {
        c.ground(false);
        let mid = c.h as f32 * 0.5;
        for x in 0..c.w {
            c.blend(x, mid as i32, ICE, 0.35);
        }
        for i in 0..REGIONS {
            let Some(v) = self.sound.phase.get(i).copied().flatten() else {
                continue;
            };
            let l = i as i32 * c.w / REGIONS as i32 + 1;
            let r = (i as i32 + 1) * c.w / REGIONS as i32 - 1;
            let end = mid - v * (mid - 3.);
            let tone = if v < 0. {
                ROSE
            } else {
                mix(GOLD, MINT, (v * 1.6).min(1.))
            };
            for y in mid.min(end) as i32..=mid.max(end) as i32 {
                for x in l..r {
                    c.blend(x, y, tone, 0.72);
                }
            }
        }
    }
    fn paint_song(&self, c: &mut Canvas) {
        c.ground(false);
        let length = self.song_length();
        let span = (c.w - 1) as f64;
        let at = |beat: f64| (beat / length * span) as i32;
        let mut skip = self.bar() * 4.;
        while skip / length * span < 26. {
            skip *= 2.;
        }
        let mut beat = skip;
        while beat < length {
            for y in 0..c.h {
                c.blend(at(beat), y, ICE, 0.13);
            }
            beat += skip;
        }
        let tracks = rows(&self.model["tracks"]);
        let places: HashMap<_, _> = tracks
            .iter()
            .enumerate()
            .map(|(i, t)| (id(&t["id"]), (i as i32, ink(t), self.heard(t))))
            .collect();
        let count = tracks.len().max(1) as i32;
        for clip in rows(&self.model["clips"]) {
            let Some(&(i, tone, heard)) = places
                .get(&id(&clip["trackId"]))
                .filter(|_| clip["view"] != "session")
            else {
                continue;
            };
            let top = 2 + i * (c.h - 4) / count;
            let foot = (2 + (i + 1) * (c.h - 4) / count - 1).max(top + 1);
            let start = n(&clip["startBeat"]);
            let (l, r) = (at(start), at(start + n(&clip["lengthBeats"])) - 1);
            for y in top..foot {
                for x in l..r.max(l + 1).min(c.w) {
                    c.blend(x, y, tone, if heard { 0.55 } else { 0.18 });
                }
            }
        }
        // Level of the parts already played, so quiet and loud sections show.
        for x in 0..c.w {
            let key = (x as f64 / span * length * 2.) as i32;
            if let Some(&v) = self.sound.energy.get(&key) {
                let y = (c.h - 2) as f32 * (1. - v);
                c.trace(x, y, y, [240., 246., 255.], 0.85, 3);
            }
        }
        let x = at(n(&self.transport["positionBeats"]));
        for y in 0..c.h {
            for (dx, a) in [(-1, 0.4), (0, 1.), (1, 0.4)] {
                c.blend(x + dx, y, GOLD, a);
            }
        }
    }
}
