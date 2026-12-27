// SPDX-License-Identifier: GPL-3.0-or-later
//! The riff page of a Monolith: makes riffs from its sounds, loops them and puts one in a clip.
use super::*;
use riffs::{CHANGES, Dice, Limits, Note, Riff, SCALES, STYLES, Voice};
use std::{collections::BTreeSet, path::PathBuf};
use stones::{Bounds, Key, Sound};
use view::PageMarkup;

const BUSY: [(&str, f32); 4] = [("few", 0.8), ("some", 1.6), ("many", 2.4), ("packed", 3.4)];
const RING: [(&str, f32); 3] = [("little", 0.12), ("half", 0.45), ("most", 0.8)];
const SPACE: [(&str, f32); 3] = [("none", 0.), ("some", 0.2), ("wide", 0.45)];
const BARS: [usize; 4] = [1, 2, 4, 8];
const REACH: [(&str, i32); 4] = [("root", 0), ("5 semis", 5), ("7 semis", 7), ("octave", 12)];
const KEYS: [&str; 12] = [
    "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B",
];
/// What a heading says about the lights under it. None lit means all of them.
fn lights(count: usize) -> String {
    match count {
        0 => "any".into(),
        n => format!("{n} lit"),
    }
}
const HOLDS: [&str; 3] = ["Rhythm", "Notes", "Sounds"];

/// A riff kept on disk. Its sounds are named, because another monolith lists them elsewhere.
#[derive(Clone)]
struct Kept {
    riff: Riff,
    sounds: Vec<Sound>,
}
pub(super) struct Machine {
    pub open: bool,
    pub playing: bool,
    /// Styles, families and stars to draw from. None lit means all of them.
    styles: BTreeSet<usize>,
    families: BTreeSet<String>,
    starred: bool,
    limits: Limits,
    /// The key to play in, or the recording's own.
    key: Option<i64>,
    change: usize,
    /// Which of `riffs::FEELS` its notes are struck with.
    feel: usize,
    hold: [bool; 3],
    trail: Vec<Riff>,
    at: usize,
    recent: Vec<usize>,
    /// The note that takes the next stone pressed.
    pub pick: Option<usize>,
    dice: Dice,
    /// The instrument and the sounds the riffs were made for.
    device: V,
    keys: Vec<Key>,
    /// What the host was last told to play.
    sent: V,
    restart: bool,
    pub beat: Option<f64>,
    kept: Vec<Kept>,
    listing: bool,
    row: usize,
    note: String,
    /// The bar where the next clip would start.
    target: Option<i64>,
}
impl Default for Machine {
    fn default() -> Self {
        Self {
            open: false,
            playing: false,
            styles: Default::default(),
            families: Default::default(),
            starred: false,
            limits: Default::default(),
            key: None,
            change: 0,
            feel: 0,
            hold: [false; 3],
            trail: vec![],
            at: 0,
            recent: vec![],
            pick: None,
            dice: Default::default(),
            device: V::Null,
            keys: vec![],
            sent: V::Null,
            restart: false,
            beat: None,
            kept: vec![],
            listing: false,
            row: 0,
            note: String::new(),
            target: None,
        }
    }
}
impl Machine {
    pub fn riff(&self) -> Option<&Riff> {
        self.trail.get(self.at)
    }
    fn show(&mut self, riff: Riff) {
        self.trail.truncate(self.at + 1);
        self.trail.push(riff);
        if self.trail.len() > 200 {
            self.trail.remove(0);
        }
        self.turn(self.trail.len() - 1);
    }
    fn turn(&mut self, at: usize) {
        self.at = at;
        self.pick = None;
        self.restart = true;
        self.listing = false;
    }
    /// The style that has gone unheard for longest comes up first.
    fn style(&mut self) -> usize {
        let open: Vec<_> = (0..STYLES.len())
            .filter(|s| self.styles.is_empty() || self.styles.contains(s))
            .collect();
        let skip = self.recent.len().min(open.len() / 2);
        let late = &self.recent[self.recent.len() - skip..];
        let mut rested = open.clone();
        rested.retain(|s| !late.contains(s));
        let list = if rested.is_empty() { open } else { rested };
        let style = list[self.dice.below(list.len())];
        self.recent.push(style);
        if self.recent.len() > STYLES.len() {
            self.recent.remove(0);
        }
        style
    }
}
fn store() -> Option<PathBuf> {
    if cfg!(test) {
        return std::env::var_os("MAGDA_RIFFS_TEST").map(PathBuf::from);
    }
    let base = PathBuf::from(std::env::var_os("LOCALAPPDATA")?);
    Some(base.join("MAGDA/Monolith/riffs.json"))
}
fn read_kept(text: &str) -> Vec<Kept> {
    let data: V = serde_json::from_str(text).unwrap_or_default();
    let riff = |v: &V| {
        let sound = |v: &V| Sound {
            wav: s(&v[4]).into(),
            stamp: 0,
            start: n(&v[5]),
            end: n(&v[6]),
        };
        let note = |v: &V| Note {
            at: n(&v[0]),
            long: n(&v[1]),
            step: id(&v[2]).clamp(-24, 24) as i32,
            lean: yes(&v[3]),
            stone: 0,
        };
        let own = rows(&v["notes"]);
        let riff = Riff {
            name: s(&v["name"]).into(),
            style: (id(&v["style"]).max(0) as usize).min(STYLES.len() - 1),
            beats: n(&v["beats"]),
            notes: own.iter().map(note).collect(),
        };
        let fits = |n: &Note| n.at >= 0. && n.at < riff.beats && n.long > 0.;
        let good = (1. ..=256.).contains(&riff.beats) && !own.is_empty() && own.len() <= 512;
        (good && riff.notes.iter().all(fits)).then(|| Kept {
            sounds: own.iter().map(sound).collect(),
            riff,
        })
    };
    rows(&data).iter().filter_map(riff).collect()
}
fn write_kept(list: &[Kept]) -> String {
    let riff = |k: &Kept| {
        let note =
            |(n, s): (&Note, &Sound)| json!([n.at, n.long, n.step, n.lean, s.wav, s.start, s.end]);
        let notes: Vec<_> = k.riff.notes.iter().zip(&k.sounds).map(note).collect();
        json!({"name":k.riff.name,"style":k.riff.style,"beats":k.riff.beats,"notes":notes})
    };
    json!(list.iter().map(riff).collect::<Vec<_>>()).to_string()
}
/// The kept riffs, or nothing when a list is there that cannot be read.
fn load() -> Option<Vec<Kept>> {
    match std::fs::read_to_string(store()?) {
        Ok(text) => Some(read_kept(&text)),
        Err(e) if e.kind() == std::io::ErrorKind::NotFound => Some(vec![]),
        Err(_) => None,
    }
}
fn save(list: &[Kept]) -> bool {
    let Some(path) = store() else {
        return false;
    };
    let temp = path.with_extension("tmp");
    // The old list stays until the whole new one is on disk.
    path.parent()
        .is_some_and(|p| std::fs::create_dir_all(p).is_ok())
        && std::fs::write(&temp, write_kept(list)).is_ok()
        && std::fs::rename(&temp, &path).is_ok()
}
/// Step through nothing asked and then each choice.
fn cycle<T: Copy + PartialEq>(now: &mut Option<T>, list: &[T], by: i64) {
    let known = now.and_then(|v| list.iter().position(|x| *x == v));
    let at = known.map_or(0, |k| k as i64 + 1);
    let next = (at + by).rem_euclid(list.len() as i64 + 1);
    *now = (next > 0).then(|| list[next as usize - 1]);
}
fn named<T: PartialEq + Copy>(now: Option<T>, list: &[(&str, T)]) -> String {
    let own = now.and_then(|v| list.iter().find(|x| x.1 == v));
    own.map_or("any", |v| v.0).into()
}

impl Workspace {
    fn riff_bpm(&self) -> f64 {
        let bpm = n(&self.model["project"]["tempo"]);
        if bpm > 0. { bpm } else { 120. }
    }
    /// The sounds the machine may use, or all of them when the choice leaves none.
    fn riff_pool(&self) -> Vec<Voice> {
        let (m, st) = (&self.riffs, &self.stones);
        let voice = |(i, s): (usize, &stones::Stone)| {
            s.note?;
            Some(Voice {
                stone: i,
                family: st.families.iter().position(|f| *f == s.family).unwrap_or(0),
                seconds: s.sound.end - s.sound.start,
                peaks: st.shapes.get(i).map_or([0.7; 96], |v| v.peaks),
            })
        };
        let all: Vec<_> = st.list.iter().enumerate().filter_map(voice).collect();
        let lit = |v: &&Voice| {
            let s = &st.list[v.stone];
            (m.families.is_empty() || m.families.contains(&s.family)) && (!m.starred || s.star)
        };
        let some: Vec<_> = all.iter().filter(lit).cloned().collect();
        if some.is_empty() { all } else { some }
    }
    /// Which stones the machine may use, for the wall.
    pub(super) fn riff_lit(&self) -> Vec<bool> {
        let mut out = vec![false; self.stones.list.len()];
        for v in self.riff_pool() {
            out[v.stone] = true;
        }
        out
    }
    pub(super) fn riff_used(&self) -> Vec<bool> {
        let mut out = vec![false; self.stones.list.len()];
        for n in self.riffs.riff().iter().flat_map(|r| &r.notes) {
            if let Some(v) = out.get_mut(n.stone) {
                *v = true;
            }
        }
        out
    }
    /// Give the notes sounds. `own` keeps to the handful the riff on show uses.
    fn riff_deal(&mut self, mut riff: Riff, own: bool) -> Riff {
        let mut pool = self.riff_pool();
        if own && let Some(was) = self.riffs.riff() {
            let used: BTreeSet<_> = was.notes.iter().map(|n| n.stone).collect();
            let some: Vec<_> = pool.iter().filter(|v| used.contains(&v.stone)).collect();
            if !some.is_empty() {
                pool = some.into_iter().cloned().collect();
            }
        }
        let bpm = self.riff_bpm();
        let m = &mut self.riffs;
        riffs::deal(&mut riff, &pool, m.change, bpm, &mut m.dice);
        riff
    }
    fn riff_next(&mut self) {
        let m = &mut self.riffs;
        let was = m.riff().cloned();
        let limits = m.limits.clone();
        let hold = if was.is_some() { m.hold } else { [false; 3] };
        let was = was.unwrap_or_default();
        let riff = match hold {
            [true, true, true] => riffs::vary(&was, &limits, &mut m.dice),
            [true, tune, sounds] => {
                let mut riff = was;
                if !tune {
                    riffs::resing(&mut riff, &limits, &mut m.dice);
                }
                if sounds {
                    riff
                } else {
                    self.riff_deal(riff, false)
                }
            }
            [false, tune, sounds] => {
                let style = m.style();
                let mut riff = riffs::write(style, &limits, &mut m.dice);
                if tune {
                    riffs::keep_tune(&mut riff, &was);
                }
                self.riff_deal(riff, sounds)
            }
        };
        self.riffs.show(riff);
    }
    /// Keep the riffs in step with the instrument on show and the order of its sounds.
    pub(super) fn riff_sync(&mut self) {
        let keys: Vec<_> = self.stones.list.iter().map(|s| s.sound.key()).collect();
        let m = &mut self.riffs;
        if m.device != self.device {
            *m = Machine {
                open: m.open,
                sent: m.sent.take(),
                device: self.device.clone(),
                ..Default::default()
            };
        } else if keys != m.keys && !keys.is_empty() {
            let to = |own: &Key| keys.iter().position(|k| k == own);
            let map: Vec<_> = m.keys.iter().map(to).collect();
            for n in m.trail.iter_mut().flat_map(|r| &mut r.notes) {
                let near = n.stone.min(keys.len() - 1);
                n.stone = map.get(n.stone).copied().flatten().unwrap_or(near);
            }
        }
        m.keys = keys;
        if m.open && m.trail.is_empty() && !self.stones.list.is_empty() {
            self.riffs.kept = load().unwrap_or_default();
            self.riff_next();
        }
        self.riffs.target = self.riff_bar().map(|v| v.1);
    }
    /// The notes as the sampler gets them: start, length, key, velocity and accent.
    fn riff_notes(&self) -> Vec<(f64, f64, i64, i64, i64)> {
        let (m, st) = (&self.riffs, &self.stones);
        let Some(riff) = m.riff() else {
            return vec![];
        };
        let zones = self.stone_device().map(|(_, d)| &d["monolith"]["zones"]);
        let root = zones.map_or(60, |z| id(&z[0][1]));
        let shift = m.key.map_or(0, |k| (k - root + 5).rem_euclid(12) - 5);
        let bpm = self.riff_bpm();
        let note = |n: &Note| {
            let stone = st.list.get(n.stone)?;
            let (own, velocity) = stone.note?;
            let step = if st.keyed {
                0
            } else {
                shift + i64::from(n.step)
            };
            let key = if st.keyed { own } else { root + step };
            // Played for longer than its slice, a sound would run on into the next one.
            let fast = 2f64.powf(step as f64 / 12.);
            let room = (stone.sound.end - stone.sound.start) / fast * bpm / 60. - 0.01;
            Some((
                n.at,
                n.long.min(room.max(0.02)),
                key.clamp(0, 127),
                velocity,
                riffs::accent(n.at, n.lean, riffs::FEELS[m.feel].1),
            ))
        };
        riff.notes.iter().filter_map(note).collect()
    }
    /// Tell the host when the riff to play changes. It keeps no other state.
    pub(super) fn riff_hear(&mut self, response: &mut V) {
        self.riffs.playing &= self.stone_open() && self.riffs.riff().is_some();
        let mut now = V::Null;
        if self.riffs.playing {
            let notes = self.riff_notes();
            let beats = self.riffs.riff().map_or(4., |r| r.beats);
            if !notes.is_empty() {
                now = json!({"devicePath":self.device,"beats":beats,"notes":notes});
            }
        }
        let restart = std::mem::take(&mut self.riffs.restart);
        if now != self.riffs.sent {
            // The frame drops a null, so false stops it.
            response["riff"] = json!(false);
            if now.is_object() {
                response["riff"] = now.clone();
                response["riff"]["restart"] = json!(restart || self.riffs.sent.is_null());
            }
            self.riffs.sent = now;
        }
    }
    /// Follow the sampler through the riff.
    pub(super) fn riff_tick(&mut self, beat: f64) {
        let beat = (beat >= 0. && self.riffs.playing).then_some(beat);
        self.visuals.dirty |= self.riffs.open && self.riffs.beat != beat;
        self.riffs.beat = beat;
        if self.riffs.open && self.stone_shown() {
            self.rebuild |= self.riff_bar().map(|v| v.1) != self.riffs.target;
        }
    }
    /// The first free place from the playhead's bar on, in beats and as a bar number.
    fn riff_bar(&self) -> Option<(f64, i64)> {
        let at = self.free_bar(self.riffs.riff()?.beats);
        Some((at, (at / self.bar()).round() as i64 + 1))
    }
    /// The first bar from the playhead with room for a clip on the instrument's track.
    pub(super) fn free_bar(&self, beats: f64) -> f64 {
        let bar = self.bar();
        let now = n(&self.transport["positionBeats"]).max(0.);
        let mut at = (now / bar + 1e-6).floor() * bar;
        let track = self.stone_track();
        let mut taken: Vec<_> = rows(&self.model["clips"])
            .iter()
            .filter(|c| c["trackId"] == *track && c["view"] != "session")
            .map(|c| (n(&c["startBeat"]), n(&c["lengthBeats"])))
            .collect();
        taken.sort_by(|a, b| a.0.total_cmp(&b.0));
        for (start, long) in taken {
            if start < at + beats - 1e-6 && start + long > at + 1e-6 {
                at = ((start + long) / bar - 1e-6).ceil() * bar;
            }
        }
        at
    }
    fn riff_put(&mut self) -> V {
        let Some((at, _)) = self.riff_bar() else {
            return V::Null;
        };
        self.riff_drop(id(self.stone_track()), at)
    }
    /// Whether the press is on something that drags as a clip.
    pub(super) fn riff_held(&self) -> bool {
        let held = self.press.as_ref().map(|p| input::split(&p.target).0);
        matches!(held, Some("riffRoll" | "riffTitle" | "riffRow"))
    }
    /// Turn the press into a drag, and answer how many beats it carries.
    pub(super) fn riff_lift(&mut self) -> Option<f64> {
        let press = self.press.take()?;
        self.nav.drag = None;
        if let ("riffRow", k) = input::split(&press.target) {
            self.riff_recall(k.max(0) as usize);
        }
        self.riffs.note.clear();
        self.rebuild = true;
        Some(self.riffs.riff()?.beats)
    }
    pub(super) fn riff_nowhere(&mut self) {
        self.riffs.note = "Show Arrange beside this window to drop riffs on it.".into();
        self.rebuild = true;
    }
    /// Where a clip let go here would start, and the area it would cover.
    pub(super) fn riff_land(&self, x: f64, y: f64, beats: f64) -> Option<(i64, f64, Bounds)> {
        let (left, end) = (self.left(), self.end());
        if self.page != Arrange
            || self.editing.is_some()
            || x < f64::from(left)
            || x >= f64::from(end)
            || y < f64::from(view::GRID)
            || y >= f64::from(self.bottom())
        {
            return None;
        }
        let row = self.row_layout().at(y).filter(|r| r.lane.is_none())?;
        let track = &self.model["tracks"][row.track?];
        // Groups, buses and the chord track hold no MIDI clips.
        if !matches!(track["type"].as_str(), None | Some("audio" | "multi_out")) {
            return None;
        }
        let beat = self.snap(self.beat(x));
        let from = (self.at(beat) as i32).clamp(left, end - 2);
        let to = (self.at(beat + beats) as i32).clamp(from + 2, end);
        let top = row.y.max(view::GRID);
        let floor = (row.y + row.h).min(self.bottom());
        Some((id(&track["id"]), beat, (from, top, to - from, floor - top)))
    }
    /// Put the riff in a new clip on a track.
    pub(super) fn riff_drop(&mut self, track: i64, at: f64) -> V {
        let Some(riff) = self.riffs.riff() else {
            return V::Null;
        };
        let note = |(beat, long, key, velocity, accent): (f64, f64, i64, i64, i64)| json!({"type":"note","note":key,"velocity":velocity,"accent":accent,"beat":beat,"lengthBeats":long});
        let events: Vec<_> = self.riff_notes().into_iter().map(note).collect();
        if events.is_empty() {
            return V::Null;
        }
        let made = json!({"$ref":"0.id"});
        let steps = json!([
            {"method":"clips.createMidi","params":{"lengthBeats":riff.beats,
                "placement":input::place(track, at)}},
            {"method":"clips.update","params":{"clipId":made,"name":riff.name}},
            {"method":"clips.addMidiEvents","params":{"clipId":made,"events":events}},
        ]);
        let bar = (at / self.bar() + 1e-6).floor();
        let beat = at - bar * self.bar();
        let mut note = format!("Put in a clip at bar {}", bar + 1.);
        if beat > 1e-3 {
            note += &format!(", beat {}", (beat * 100.).round() / 100. + 1.);
        }
        if track != id(self.stone_track()) {
            // Velocity picks the sound only on this instrument.
            note += ". Its sounds are on the Monolith's own track";
        }
        self.riffs.note = note + ".";
        self.rebuild = true;
        // The song plays it from here.
        self.riffs.playing = false;
        op("batch.apply", json!({"steps":steps}))
    }
    fn riff_keep(&mut self) {
        let Some(riff) = self.riffs.riff().cloned() else {
            return;
        };
        let sound = |n: &Note| self.stones.list.get(n.stone).map(|s| s.sound.clone());
        let Some(sounds) = riff.notes.iter().map(sound).collect::<Option<Vec<_>>>() else {
            return;
        };
        self.riff_store("Kept.", |list| {
            list.retain(|k| k.riff.name != riff.name || k.riff.beats != riff.beats);
            list.insert(0, Kept { riff, sounds });
        });
    }
    /// Change the list on disk, which another window may have changed since.
    fn riff_store(&mut self, done: &str, change: impl FnOnce(&mut Vec<Kept>)) {
        let list = load().and_then(|mut list| {
            change(&mut list);
            save(&list).then_some(list)
        });
        self.riffs.note = if list.is_some() {
            done.into()
        } else {
            "The list of kept riffs could not be changed.".into()
        };
        if let Some(list) = list {
            self.riffs.kept = list;
        }
    }
    fn riff_recall(&mut self, k: usize) {
        let Some(kept) = self.riffs.kept.get(k).cloned() else {
            return;
        };
        let find = |s: &Sound| self.stones.list.iter().position(|v| v.sound.same(s));
        let found: Vec<_> = kept.sounds.iter().map(find).collect();
        let mut riff = self.riff_deal(kept.riff, false);
        for (n, own) in riff.notes.iter_mut().zip(&found) {
            n.stone = own.unwrap_or(n.stone);
        }
        self.riffs.show(riff);
        if found.contains(&None) {
            self.riffs.note = "Some of its sounds are not here. Others took their notes.".into();
        }
    }
    /// The pressed stone goes to the note picked in the riff.
    pub(super) fn riff_give(&mut self, stone: usize) {
        let m = &mut self.riffs;
        if !m.open || self.stones.list.get(stone).is_none_or(|s| s.note.is_none()) {
            return;
        }
        if let Some(k) = m.pick
            && let Some(note) = m.trail.get_mut(m.at).and_then(|r| r.notes.get_mut(k))
            && note.stone != stone
        {
            note.stone = stone;
            self.rebuild = true;
        }
    }
    /// The note at or before a point in the roll.
    fn riff_under(&self, x: f64) -> Option<usize> {
        let (l, _, w, _) = self.area("riffRoll")?;
        let riff = self.riffs.riff()?;
        let (left, wide) = forge::staff(w);
        let beat = (x - f64::from(l + left)) / f64::from(wide) * riff.beats;
        let before = riff.notes.iter().rposition(|n| n.at <= beat + 0.02);
        Some(before.unwrap_or(0))
    }
    pub(super) fn riff_hint(&self, x: f64) -> Option<String> {
        let k = self.riff_under(x)?;
        let said = self.stones.said(self.riffs.riff()?.notes[k].stone);
        Some(format!("{said}  /  Drag the riff to a track in Arrange"))
    }
    /// Pick the note pressed in the roll, or let go of it.
    pub(super) fn riff_press(&mut self, x: f64) {
        let Some(k) = self.riff_under(x) else {
            return;
        };
        self.riffs.note.clear();
        self.riffs.pick = (self.riffs.pick != Some(k)).then_some(k);
        if self.riffs.pick.is_some() {
            let stone = self.riffs.riff().map_or(0, |r| r.notes[k].stone);
            self.stone_show(stone);
        }
        self.rebuild = true;
    }
    pub(super) fn riff_wheel(&mut self, x: f64, y: f64, by: i32) -> bool {
        if !self.riffs.open || y >= f64::from(self.stone_layout().wall.1) {
            return false;
        }
        let target = self.target(x, y);
        let (what, k) = input::split(&target);
        if matches!(what, "riffAsk" | "riffChange") {
            self.riff_ask(what, k, i64::from(by.signum()));
        } else if self.riffs.listing {
            let row = self.riffs.row.saturating_add_signed(by.signum() as isize);
            self.riffs.row = row.min(self.riffs.kept.len().saturating_sub(1));
        }
        self.rebuild = true;
        true
    }
    fn riff_ask(&mut self, what: &str, k: i64, by: i64) {
        let m = &mut self.riffs;
        let l = &mut m.limits;
        if what == "riffChange" {
            m.change = (m.change as i64 + by).rem_euclid(CHANGES.len() as i64) as usize;
            return self.riff_redeal();
        }
        match k {
            // The same riff goes on in its new key.
            0 => return cycle(&mut m.key, &[0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11], by),
            1 => cycle(&mut l.scale, &[0, 1, 2, 3, 4], by),
            2 => cycle(&mut l.bars, &BARS, by),
            3 => cycle(&mut l.reach, &REACH.map(|v| v.1), by),
            4 => cycle(&mut l.busy, &BUSY.map(|v| v.1), by),
            5 => cycle(&mut l.ring, &RING.map(|v| v.1), by),
            6 => cycle(&mut l.space, &SPACE.map(|v| v.1), by),
            // So does the riff on show.
            _ => {
                let count = riffs::FEELS.len() as i64;
                m.feel = (m.feel as i64 + by).rem_euclid(count) as usize;
                return;
            }
        }
        m.trail.truncate(m.at + 1);
        m.note = "The next riff follows this.".into();
    }
    /// Other sounds on the same rhythm and tune, without starting over.
    fn riff_redeal(&mut self) {
        if let Some(riff) = self.riffs.riff().cloned() {
            let riff = self.riff_deal(riff, false);
            self.riffs.show(riff);
            self.riffs.restart = false;
        }
    }
    pub(super) fn riff_action(&mut self, what: &str, k: i64) -> V {
        self.rebuild = true;
        self.riffs.note.clear();
        let i = k.max(0) as usize;
        let m = &mut self.riffs;
        match what {
            "riffOpen" => {
                m.open = !m.open;
                self.rack.panel.plain = false;
                self.rack.panel.map.open = false;
                self.score.open &= !m.open;
                if m.open && self.shop.open {
                    // Its own action closes the recorder's side too.
                    let reply = self.shop_action("shopLeave", 0);
                    self.riffs.open = true;
                    return reply;
                }
            }
            "riffPlay" => {
                m.playing = !m.playing;
                m.restart = true;
            }
            "riffNext" if m.at + 1 < m.trail.len() => m.turn(m.at + 1),
            "riffNext" => self.riff_next(),
            "riffPrev" if m.at > 0 => m.turn(m.at - 1),
            "riffVary" => {
                if let Some(was) = m.riff().cloned() {
                    let riff = riffs::vary(&was, &m.limits, &mut m.dice);
                    m.show(riff);
                    m.restart = false;
                }
            }
            "riffDeal" => self.riff_redeal(),
            "riffStyle" => {
                if !m.styles.remove(&i) {
                    m.styles.insert(i);
                }
                if m.styles.len() == STYLES.len() {
                    m.styles.clear();
                }
                m.trail.truncate(m.at + 1);
                // A riff outside the lit styles gives way.
                let now = m.riff().map(|r| r.style);
                if !m.styles.is_empty() && now.is_some_and(|s| !m.styles.contains(&s)) {
                    self.riff_next();
                }
            }
            "riffAsk" | "riffChange" => self.riff_ask(what, k, 1),
            "riffMode" if i < CHANGES.len() => {
                m.change = i;
                self.riff_redeal();
            }
            "riffFamily" => {
                if let Some(family) = self.stones.families.get(i).cloned() {
                    if !m.families.remove(&family) {
                        m.families.insert(family);
                    }
                    if m.families.len() == self.stones.families.len() {
                        m.families.clear();
                    }
                    self.riff_redeal();
                }
            }
            "riffStars" => {
                if !m.starred && !self.stones.list.iter().any(|s| s.star) {
                    m.note = "No sound has a star yet. Star gives one on the first page.".into();
                } else {
                    m.starred = !m.starred;
                    self.riff_redeal();
                }
            }
            "riffReset" => {
                (m.limits, m.key, m.feel) = Default::default();
                m.trail.truncate(m.at + 1);
            }
            "riffHold" if i < 3 => {
                m.hold[i] = !m.hold[i];
                m.trail.truncate(m.at + 1);
            }
            "riffKeep" => self.riff_keep(),
            "riffList" => {
                m.kept = load().unwrap_or_default();
                m.listing = !m.listing;
                m.row = 0;
            }
            "riffRow" => self.riff_recall(i),
            "riffDrop" => {
                if let Some(own) = m.kept.get(i).map(|k| k.riff.clone()) {
                    self.riff_store("Removed.", |list| list.retain(|k| k.riff != own));
                }
            }
            "riffPut" => return self.riff_put(),
            _ => {}
        }
        V::Null
    }

    pub(super) fn draw_riffs(&self, b: &mut PageMarkup) {
        let l = self.stone_layout();
        self.draw_asks(b, l.left);
        self.draw_phrase(b, l.slab);
        self.draw_choice(b, l.right);
    }
    fn draw_asks(&self, b: &mut PageMarkup, (x, y, w, h): Bounds) {
        let m = &self.riffs;
        let (l, wide) = (x + 14, w - 28);
        // Seven rows of buttons and two headings share the plate.
        let row = ((h - 62) / 7).clamp(20, 41);
        let button = (row - 5).clamp(16, 34);
        let cell = (wide + 5) / 3;
        b.text("forgeCap", (l + 2, y + 9, wide - 4, 15), "STYLE");
        let right = "justify-content:flex-end;font-size:11px";
        let area = (l + 80, y + 8, wide - 82, 16);
        b.add("", "stoneNote nohit", area, &lights(m.styles.len()), right);
        for (i, style) in STYLES.iter().enumerate() {
            let (col, band) = ((i % 3) as i32, (i / 3) as i32);
            let on = m.styles.contains(&i);
            let class = if on { "forge on" } else { "forge" };
            let area = (l + col * cell, y + 27 + band * row, cell - 5, button);
            let name = format!("riffStyle{i}");
            b.add(&name, class, area, style.name, "font-size:11px");
        }
        let top = y + 27 + row * 3 + 4;
        b.text("forgeCap", (l + 2, top, wide - 70, 15), "ASK FOR");
        let q = &m.limits;
        let key = m.key.map_or("recorded", |k| KEYS[k as usize]);
        let scale = q.scale.map_or("any", |k| SCALES[k].0);
        let bars = q.bars.map_or("any".into(), |k| k.to_string());
        let asks = [
            ("Key", key.into(), m.key.is_some()),
            ("Scale", scale.into(), q.scale.is_some()),
            ("Bars", bars, q.bars.is_some()),
            ("Reach", named(q.reach, &REACH), q.reach.is_some()),
            ("Notes", named(q.busy, &BUSY), q.busy.is_some()),
            ("Ringing", named(q.ring, &RING), q.ring.is_some()),
            ("Gaps", named(q.space, &SPACE), q.space.is_some()),
            ("Accents", riffs::FEELS[m.feel].0.into(), m.feel != 0),
        ];
        if asks.iter().any(|a| a.2) {
            let area = (l + wide - 52, top - 2, 52, 18);
            b.add("riffReset", "forge", area, "Reset", "font-size:10px");
        }
        let half = (wide + 5) / 2;
        for (i, (name, value, on)) in asks.iter().enumerate() {
            let (col, band) = ((i % 2) as i32, (i / 2) as i32);
            let area = (l + col * half, top + 19 + band * row, half - 5, button);
            let class = if *on { "forge on" } else { "forge" };
            let size = if half < 110 { 10 } else { 11 };
            let key = format!("riffAsk{i}");
            b.add(&key, class, area, "", "");
            b.controls.push((key, format!("{name}: {value}")));
            // The question on the left, its answer on the right.
            let area = (area.0 + 8, area.1, area.2 - 16, area.3);
            let inks = if *on {
                ["#ffd9bd", "#fff4e2"]
            } else {
                ["#a3968a", "#d8ccba"]
            };
            let [ask, answer] = inks.map(|v| format!("color:{v};font-size:{size}px"));
            b.add("", "nohit", area, name, &ask);
            b.add("", "nohit forgeAsk", area, value, &answer);
        }
    }
    fn draw_choice(&self, b: &mut PageMarkup, (x, y, w, h): Bounds) {
        let (m, st) = (&self.riffs, &self.stones);
        let (l, wide) = (x + 14, w - 28);
        let count = st.families.len() as i32 + 1;
        let cols = if wide < 260 { 3 } else { 4 };
        let bands = (count + cols - 1) / cols;
        // A tall plate lists every way to change sounds. A low one steps through them.
        let list = h - 80 > (bands + 7) * 24;
        let modes = if list { CHANGES.len() as i32 } else { 1 };
        let row = ((h - 86) / (bands + modes + 1)).clamp(19, 39);
        let button = (row - 5).clamp(16, 34);
        let small = "font-size:11px";
        b.text(
            "forgeCap",
            (l + 2, y + 9, wide - 4, 15),
            "THE SOUND CHANGES",
        );
        let mut top = y + 27;
        if list {
            for (i, (name, about)) in CHANGES.iter().enumerate() {
                let class = if m.change == i { "forge on" } else { "forge" };
                let key = format!("riffMode{i}");
                let text = if wide < 300 { name } else { about };
                b.add(&key, class, (l, top, wide, button), text, small);
                b.controls.push((key, (*name).into()));
                top += row;
            }
        } else {
            let area = (l, top, wide, button);
            b.add("riffChange", "forge", area, CHANGES[m.change].0, small);
            top += row;
        }
        b.text("forgeCap", (l + 2, top + 2, wide - 4, 15), "SOUNDS FROM");
        let right = "justify-content:flex-end;font-size:11px";
        let area = (l + 130, top + 1, wide - 132, 16);
        let own = lights(m.families.len());
        b.add("", "stoneNote nohit", area, &own, right);
        top += 20;
        let cell = (wide + 4) / cols;
        let area = |i: i32| {
            let at = (l + i % cols * cell, top + i / cols * row);
            (at.0, at.1, cell - 4, button)
        };
        for (i, family) in st.families.iter().enumerate() {
            let on = m.families.is_empty() || m.families.contains(family);
            let ink = stones::css(forge::INKS[i % forge::INKS.len()]);
            let name = if family.is_empty() { "other" } else { family };
            let shade = if on { "" } else { ";opacity:0.4" };
            let size = if cell < 76 || name.len() > 8 { 9 } else { 10 };
            b.add(
                &format!("riffFamily{i}"),
                "forge",
                area(i as i32),
                &name.to_uppercase(),
                &format!("color:{ink};border-bottom:2px solid {ink};font-size:{size}px{shade}"),
            );
        }
        let class = if m.starred { "forge on" } else { "forge" };
        let size = "font-size:10px";
        b.add("riffStars", class, area(count - 1), "Starred", size);
        top += bands * row;
        b.text("forgeCap", (l + 2, top + 2, wide - 4, 15), "NEW RIFF KEEPS");
        top += 20;
        let cell = (wide + 5) / 3;
        for (i, name) in HOLDS.iter().enumerate() {
            let class = if m.hold[i] { "forge on" } else { "forge" };
            let area = (l + i as i32 * cell, top, cell - 5, button);
            b.add(&format!("riffHold{i}"), class, area, name, small);
        }
    }
    /// What the page says under the riff's name.
    pub(super) fn riff_line(&self) -> String {
        let m = &self.riffs;
        let Some(riff) = m.riff() else {
            return String::new();
        };
        match m.pick.and_then(|k| riff.notes.get(k)) {
            _ if !m.note.is_empty() => m.note.clone(),
            Some(n) => format!("{}.  Press a stone to swap it.", self.stones.said(n.stone)),
            None => {
                let bars = (riff.beats / 4.).round();
                let style = &STYLES[riff.style];
                let s = if bars == 1. { "" } else { "s" };
                let about = style.about.to_lowercase();
                format!("{bars} bar{s}  \u{00b7}  {}: {about}", style.name)
            }
        }
    }
    fn draw_phrase(&self, b: &mut PageMarkup, (x, y, w, h): Bounds) {
        let m = &self.riffs;
        let (l, wide) = (x + 14, w - 28);
        let Some(riff) = m.riff() else {
            let text = "Add sounds in Library to write riffs.";
            b.text("stoneNote", (l + 12, y, wide - 24, h), text);
            return;
        };
        let title = "color:#f2e6d3;font-size:18px;font-weight:750;padding-left:19px";
        let ends = if wide > 330 { 146 } else { 122 };
        let half = (ends - 5) / 2;
        let r = l + wide - 10;
        let area = (l + 12, y + 8, wide - ends - 28, 24);
        b.add("riffTitle", "", area, &riff.name, title);
        // The grip that says it can be dragged.
        for i in 0..3 {
            let line = (l + 12, y + 15 + i * 4, 11, 2);
            b.add("", "", line, "", "background:#a8794f;pointer-events:none");
        }
        let small = "font-size:11px";
        b.add(
            "riffKeep",
            "forge",
            (r - ends, y + 9, half, 22),
            "Keep",
            small,
        );
        let text = format!("Kept {}", m.kept.len());
        let class = if m.listing { "forge on" } else { "forge" };
        b.add("riffList", class, (r - half, y + 9, half, 22), &text, small);
        let line = self.riff_line();
        b.text("stoneNote", (l + 12, y + 33, wide - 24, 18), &line);
        let floor = y + h - 36;
        let area = (l, y + 56, wide, floor - y - 64);
        if m.listing {
            self.draw_kept(b, area);
        } else {
            b.add("riffRoll", "stoneArt", area, "", "");
        }
        let long = wide > 480;
        let bar = match m.target {
            Some(k) if long => format!("Put in a clip at bar {k}"),
            Some(k) => format!("To bar {k}"),
            None => String::new(),
        };
        let play = if m.playing { "Stop" } else { "Play" };
        // After going back, it returns before it writes anything new.
        let ahead = m.at + 1 < m.trail.len();
        let next = if ahead { "Next" } else { "New riff" };
        // Each button and its share of the width.
        let row = [
            ("riffPlay", play, 52),
            ("riffPrev", "<", 28),
            ("riffNext", next, 64),
            ("riffVary", "Vary", 46),
            ("riffDeal", if long { "New sounds" } else { "Sounds" }, 66),
            ("riffPut", &bar, if long { 130 } else { 72 }),
        ];
        let share: i32 = row.iter().map(|v| v.2).sum();
        // Clear of the bolts in the corners.
        let room = wide - 28 - 5 * (row.len() as i32 - 1);
        let mut at = l + 14;
        for (name, label, part) in row {
            let size = room * part / share;
            let class = if matches!(name, "riffPlay" | "riffNext") {
                "forge on"
            } else {
                "forge"
            };
            b.add(name, class, (at, floor, size, 27), label, "font-size:12px");
            at += size + 5;
        }
    }
    fn draw_kept(&self, b: &mut PageMarkup, (x, y, w, h): Bounds) {
        let m = &self.riffs;
        if m.kept.is_empty() {
            let text = "Riffs you keep are listed here, in every song.";
            b.text("stoneNote", (x + 12, y, w - 24, h), text);
            return;
        }
        let bands = (h / 25).max(1) as usize;
        let from = m.row.min(m.kept.len().saturating_sub(bands));
        for (i, k) in m.kept.iter().enumerate().skip(from).take(bands) {
            let y = y + (i - from) as i32 * 25;
            let bars = (k.riff.beats / 4.).round();
            let style = STYLES[k.riff.style].name;
            let text = format!("{}  \u{00b7}  {style}  \u{00b7}  {bars}", k.riff.name);
            let area = (x, y, w - 68, 22);
            b.add(&format!("riffRow{i}"), "shopRow", area, &text, "");
            let area = (x + w - 64, y, 64, 22);
            let name = format!("riffDrop{i}");
            b.add(&name, "forge", area, "Remove", "font-size:10px");
        }
    }
    pub(super) fn shade_riffs(&mut self) {
        self.paint_over("riffRoll", (0, 0, 0, 0), |a, c| {
            let (m, st) = (&a.riffs, &a.stones);
            let Some(riff) = m.riff() else {
                return;
            };
            let bar = |(i, n): (usize, &Note)| {
                let stone = st.list.get(n.stone);
                let heard = |s: &stones::Stone| {
                    let seconds = n.long * 60. / a.riff_bpm();
                    (seconds / (s.sound.end - s.sound.start)).min(1.) as f32
                };
                let ingot = forge::Ingot {
                    ink: stone.map_or(forge::EMBER, |s| s.ink),
                    peaks: st.shapes.get(n.stone).map(|s| s.peaks),
                    share: stone.map_or(1., heard),
                    chosen: m.pick == Some(i),
                };
                let part = |v: f64| (v / riff.beats) as f32;
                (part(n.at), part(n.long), n.step, ingot)
            };
            let bars: Vec<_> = riff.notes.iter().enumerate().map(bar).collect();
            let steps = if riff.style == riffs::TRIPLETS { 3 } else { 4 };
            let at = m.beat.map(|v| (v / riff.beats) as f32);
            forge::phrase(c, &bars, (riff.beats as i32, steps), at);
        });
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::{
        stones_tests::{COUNT, monolith, open, recording, settle},
        tests::{center, check_frame, click},
    };

    fn riff(a: &Workspace) -> Riff {
        a.riffs.riff().unwrap().clone()
    }
    fn page(w: i32, h: i32) -> (Workspace, String) {
        let wav = recording(&format!("riffs{w}"));
        let mut a = open(monolith(&wav), w, h);
        settle(&mut a);
        a.riffs.dice = Dice(7);
        click(&mut a, "riffOpen");
        (a, wav)
    }
    #[test]
    fn a_riff_plays_on_the_sampler_and_goes_into_a_clip() {
        let (mut a, wav) = page(1280, 760);
        check_frame(&mut a, "MonolithRiffs");
        let play = click(&mut a, "riffPlay");
        let notes = rows(&play["riff"]["notes"]);
        assert_eq!(play["riff"]["devicePath"], a.device);
        assert_eq!(play["riff"]["restart"], true);
        assert_eq!(notes.len(), riff(&a).notes.len());
        let own = |n: &V| (1..=COUNT as i64).contains(&id(&n[3])) && id(&n[2]) >= 41;
        assert!(notes.iter().all(own));
        // The sounds are short here, so no note may run into the next slice.
        assert!(notes.iter().all(|n| n[1].as_f64().unwrap() < 0.1));
        let at = json!({"kind":"tick","transport":{"positionBeats":1.0},"stone":[0.12,0,2.5]});
        assert_eq!(a.event(at)["paint"], true);
        assert_eq!(a.riffs.beat, Some(2.5));
        check_frame(&mut a, "MonolithRiffPlaying");
        // Nothing is sent again until it changes, and other sounds do not start it over.
        assert!(a.event(json!({"kind":"refresh"}))["riff"].is_null());
        let deal = click(&mut a, "riffDeal");
        assert_eq!(deal["riff"]["restart"], false);
        let next = click(&mut a, "riffNext");
        assert_eq!(next["riff"]["restart"], true);
        let put = click(&mut a, "riffPut");
        assert_eq!(put["op"], "batch.apply");
        assert_eq!(put["riff"], false);
        let steps = rows(&put["args"]["steps"]);
        let start = n(&steps[0]["params"]["placement"]["startBeat"]);
        let long = n(&steps[0]["params"]["lengthBeats"]);
        let clips = rows(&a.model["clips"]).iter();
        for c in clips.filter(|c| c["trackId"] == 0 && c["view"] != "session") {
            let (from, wide) = (n(&c["startBeat"]), n(&c["lengthBeats"]));
            assert!(from >= start + long || from + wide <= start, "{c}");
        }
        assert_eq!(steps[2]["params"]["clipId"]["$ref"], "0.id");
        assert_eq!(
            rows(&steps[2]["params"]["events"]).len(),
            riff(&a).notes.len()
        );
        std::fs::remove_file(wav).unwrap();
    }
    #[test]
    fn held_parts_stay_and_the_trail_goes_both_ways() {
        let (mut a, wav) = page(1000, 640);
        let first = riff(&a);
        click(&mut a, "riffHold0");
        click(&mut a, "riffNext");
        let times = |r: &Riff| r.notes.iter().map(|n| n.at).collect::<Vec<_>>();
        assert_eq!(times(&first), times(&riff(&a)));
        click(&mut a, "riffPrev");
        assert_eq!(riff(&a), first);
        click(&mut a, "riffHold0");
        click(&mut a, "riffHold2");
        click(&mut a, "riffNext");
        let used = |r: &Riff| r.notes.iter().map(|n| n.stone).collect::<BTreeSet<_>>();
        assert!(used(&riff(&a)).is_subset(&used(&first)));
        // One family lit leaves only its sounds, and one style only its riffs.
        click(&mut a, "riffHold2");
        click(&mut a, "riffFamily1");
        assert!(used(&riff(&a)).iter().all(|k| (8..16).contains(k)));
        click(&mut a, "riffStyle5");
        assert_eq!(riff(&a).style, 5);
        // The clock and scale change what is written next, and the key what is sent now.
        click(&mut a, "riffAsk2");
        click(&mut a, "riffNext");
        assert_eq!(riff(&a).beats, 4.);
        click(&mut a, "riffPlay");
        let key = |v: &V| rows(&v["riff"]["notes"]).iter().map(|n| id(&n[2])).min();
        assert_eq!(key(&click(&mut a, "riffAsk0")).unwrap() % 12, 0);
        std::fs::remove_file(wav).unwrap();
    }
    #[test]
    fn a_pressed_stone_takes_the_picked_note() {
        let (mut a, wav) = page(820, 520);
        check_frame(&mut a, "SmallMonolithRiffs");
        let (x, y, w, _) = a.area("riffRoll").unwrap();
        let (left, _) = forge::staff(w);
        let at = riff(&a).notes[0].at / riff(&a).beats * w as f64;
        let x = x + left + at as i32 + 1;
        a.event(json!({"kind":"down","x":x,"y":y+9,"count":1}));
        a.event(json!({"kind":"up","x":x,"y":y+9}));
        assert_eq!(a.riffs.pick, Some(0));
        let (l, t, w, _) = a.area("stoneWall").unwrap();
        for stone in [3, 20] {
            let (from, pitch) = forge::plot(w, COUNT, stone);
            let x = l + (from + pitch / 2.) as i32;
            a.event(json!({"kind":"down","x":x,"y":t+20,"count":1}));
            a.event(json!({"kind":"up","x":x,"y":t+20}));
            assert_eq!(riff(&a).notes[0].stone, stone);
        }
        a.event(json!({"kind":"move","x":l+5,"y":t+20}));
        assert_eq!(a.stone_hint().unwrap(), "1  GROWL Test 0");
        // Leaving the instrument stops the riff.
        click(&mut a, "riffPlay");
        click(&mut a, "panelClose");
        assert!(a.riffs.playing);
        center(&a, "stoneHear");
        assert_eq!(click(&mut a, "panelClose")["riff"], false);
        assert!(!a.riffs.playing);
        std::fs::remove_file(wav).unwrap();
    }
    #[test]
    fn kept_riffs_read_back_as_they_were() {
        let (a, wav) = page(1100, 700);
        let own = riff(&a);
        let sounds: Vec<_> = own
            .notes
            .iter()
            .map(|n| a.stones.list[n.stone].sound.clone())
            .collect();
        let text = write_kept(&[Kept {
            riff: own.clone(),
            sounds: sounds.clone(),
        }]);
        let back = read_kept(&text).remove(0);
        assert_eq!((&back.riff.name, back.riff.beats), (&own.name, own.beats));
        assert!(
            back.riff
                .notes
                .iter()
                .zip(&own.notes)
                .all(|(a, b)| a.at == b.at && a.step == b.step)
        );
        assert!(back.sounds.iter().zip(&sounds).all(|(a, b)| a.same(b)));
        assert!(read_kept("{not json").is_empty());
        std::fs::remove_file(wav).unwrap();
    }
}
