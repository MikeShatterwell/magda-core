// SPDX-License-Identifier: GPL-3.0-or-later
//! The clip page of a Monolith: the selected MIDI clip with its sounds, edited in place.
use super::*;
use forge::Ingot;
use std::{
    collections::{BTreeMap, BTreeSet},
    fmt::Write,
    time::Instant,
};
use stones::{Bounds, css};
use velocity::Dose;
use view::PageMarkup;

/// Snap sizes in beats, and none.
const GRIDS: [(&str, f64); 7] = [
    ("1/4", 1.),
    ("1/8", 0.5),
    ("1/8 T", 1. / 3.),
    ("1/16", 0.25),
    ("1/16 T", 1. / 6.),
    ("1/32", 0.125),
    ("Off", 0.),
];
/// The keyboard beside the roll, with the gap after it.
pub(super) const KEYS: i32 = 46;

/// What the pressed mouse is changing.
pub(super) enum Grab {
    Notes(Held),
    /// Velocities or accents as they were. A lone note lets the stroke run over its neighbours.
    Levels(Vec<V>, i64, f64),
    /// The selection before, and the beat and height in keys where the box began.
    Box(BTreeSet<i64>, (f64, f64)),
    /// A new note, which is `fresh`.
    Draw,
    /// Where the right button last rubbed notes out.
    Erase((f64, f64)),
    /// A key held on the keyboard.
    Key(i64),
    /// The beat of the clip to play from.
    Seek(f64),
}
/// Notes in hand.
pub(super) struct Held {
    base: Vec<V>,
    /// The one pressed.
    note: i64,
    /// The end that is held, or 0 for the whole note.
    pub edge: i8,
    copy: bool,
    /// The beat and key that were pressed.
    from: (f64, i64),
}
#[derive(Default)]
pub(super) struct Score {
    pub open: bool,
    /// Steps on from the usual sixteenth grid.
    pub grid: usize,
    /// A press on an empty place selects instead of adding a note.
    pub picks: bool,
    /// The lane shows how hard notes are struck instead of which sound they play.
    pub accents: bool,
    /// The first beat on show and how many, or nothing for the whole clip.
    pub view: Option<(f64, f64)>,
    /// The clip `view` and `range` were set for.
    pub clip: i64,
    pub grab: Option<Grab>,
    /// Edited notes by id, drawn until the project shows them.
    pub draft: BTreeMap<i64, V>,
    /// New notes and removed ones, until the project shows that too.
    pub fresh: Vec<V>,
    pub gone: BTreeSet<i64>,
    /// The pitches on show, once anything has been pressed or scrolled.
    pub range: Option<(i64, i64)>,
    pub near: Option<i64>,
    /// The key the pointer is level with.
    pub over: Option<i64>,
    frame: Option<Bounds>,
    dice: Option<riffs::Dice>,
    pub note: String,
    /// When a drag past the edge last scrolled.
    pub rolled: Option<Instant>,
    /// Switch the loop on once its new range is in.
    pub looping: bool,
}
pub(super) struct Areas {
    pub head: Bounds,
    /// Where the second row of buttons is, when there is one.
    pub more: Option<i32>,
    pub ruler: Bounds,
    pub roll: Bounds,
    pub lane: Bounds,
}
pub(super) struct Mark {
    pub id: i64,
    pub beat: f64,
    pub long: f64,
    pub key: i64,
    velocity: i64,
    accent: i64,
}
/// An accent out of a hundred, whichever way it goes.
fn share(accent: i64) -> i64 {
    let most = if accent < 0 { 64. } else { 63. };
    (accent.abs() as f64 / most * 100.).round() as i64
}
impl Mark {
    fn dose(&self, what: Dose) -> i64 {
        match what {
            Dose::Velocity => self.velocity,
            Dose::Accent => self.accent,
        }
    }
}

impl Workspace {
    pub(super) fn score_shown(&self) -> bool {
        self.score.open && self.stone_shown()
    }
    /// The clip on this page, or nothing when the selected one plays another track.
    pub(super) fn score_clip(&self) -> &V {
        let c = self.clip();
        if c["type"] == "midi" && c["trackId"] == *self.stone_track() {
            c
        } else {
            &V::Null
        }
    }
    /// The MIDI clips on the instrument's track, in the order they play.
    pub(super) fn score_clips(&self) -> Vec<&V> {
        let track = self.stone_track();
        let own = |c: &&V| c["trackId"] == *track && c["type"] == "midi";
        let mut list: Vec<_> = rows(&self.model["clips"]).iter().filter(own).collect();
        list.sort_by(|a, b| {
            let late = |c: &V| c["view"] == "session";
            let start = |c: &V| n(&c["startBeat"]);
            late(a).cmp(&late(b)).then(start(a).total_cmp(&start(b)))
        });
        list
    }
    pub(super) fn score_areas(&self) -> Areas {
        let (x, y, w, h) = self.stone_layout().left;
        // The lane and the ruler go first where there is little room.
        let two = w < 1220 && h >= 300;
        let lane = if h < 170 {
            0
        } else {
            (h * 24 / 100).clamp(40, 118)
        };
        let gap = if lane > 0 { 17 } else { 0 };
        let ruler = if h < 200 { 0 } else { 16 };
        let top = y + 40 + ruler + if two { 28 } else { 0 };
        let roll = (y + h - 10 - lane - gap - top).max(20);
        let (l, wide) = (x + 12 + KEYS, w - 24 - KEYS);
        Areas {
            head: (x + 12, y + 9, w - 24, 24),
            more: two.then_some(y + 37),
            ruler: (l, top - ruler, wide, ruler),
            roll: (l, top, wide, roll),
            lane: (l, top + roll + gap, wide, lane),
        }
    }
    /// The first beat on show and how many.
    pub(super) fn score_view(&self) -> (f64, f64) {
        let long = n(&self.score_clip()["lengthBeats"]).max(0.25);
        match self.score.view.filter(|_| self.score.clip == self.clip) {
            Some((from, span)) => {
                let span = span.min(long);
                (from.clamp(0., long - span), span)
            }
            None => (0., long),
        }
    }
    pub(super) fn score_x(&self, beat: f64) -> f64 {
        let ((from, span), a) = (self.score_view(), self.score_areas());
        f64::from(a.roll.0) + (beat - from) / span * f64::from(a.roll.2)
    }
    pub(super) fn score_beat(&self, x: f64) -> f64 {
        let ((from, span), a) = (self.score_view(), self.score_areas());
        from + (x - f64::from(a.roll.0)) / f64::from(a.roll.2) * span
    }
    pub(super) fn score_grid(&self) -> (&'static str, f64) {
        GRIDS[(self.score.grid + 3) % GRIDS.len()]
    }
    pub(super) fn score_snap(&self, beat: f64) -> f64 {
        let step = self.score_grid().1;
        if step > 0. && !self.notes.free {
            (beat / step).round() * step
        } else {
            beat
        }
    }
    pub(super) fn score_marks(&self) -> Vec<Mark> {
        let events = rows(&self.score_clip()["midiEvents"]).iter();
        events
            .filter(|e| e["type"] == "note" && !self.score.gone.contains(&id(&e["id"])))
            .map(|e| {
                let own = id(&e["id"]);
                let draft = self.score.draft.get(&own);
                let v = draft.unwrap_or(e);
                Mark {
                    id: own,
                    beat: n(&v["beat"]),
                    long: n(&v["lengthBeats"]),
                    key: id(&v["note"]),
                    velocity: match draft {
                        Some(v) => id(&v["velocity"]),
                        None => self.velocity_of(self.clip, e),
                    },
                    accent: match draft {
                        Some(v) => v["accent"].as_i64().unwrap_or(0),
                        None => self.dose_of(self.clip, e, Dose::Accent),
                    },
                }
            })
            .chain(self.score.fresh.iter().enumerate().map(|(i, v)| Mark {
                // New notes have no number yet, and nothing can take hold of them.
                id: -1 - i as i64,
                beat: n(&v["beat"]),
                long: n(&v["lengthBeats"]),
                key: id(&v["note"]),
                velocity: id(&v["velocity"]),
                accent: v["accent"].as_i64().unwrap_or(0),
            }))
            .collect()
    }
    /// The lowest and highest key on show: as many as fit well, or every note's until scrolled.
    pub(super) fn score_range(&self, marks: &[Mark]) -> (i64, i64) {
        let kept = self.score.range.filter(|_| self.score.clip == self.clip);
        kept.unwrap_or_else(|| {
            let zones = self.stone_device().map(|(_, d)| &d["monolith"]["zones"]);
            let root = zones.map_or(60, |z| id(&z[0][1]));
            let low = marks.iter().map(|m| m.key).min().unwrap_or(root) - 2;
            let high = marks.iter().map(|m| m.key).max().unwrap_or(root) + 2;
            let fits = i64::from(self.score_areas().roll.3 / 17).clamp(5, 25);
            let count = fits.max(high - low + 1).min(128);
            let low = (low - (count - (high - low + 1)) / 2).clamp(0, 128 - count);
            (low, low + count - 1)
        })
    }
    /// Where a note lies in the roll, relative to it.
    fn score_place(&self, m: &Mark, (low, high): (i64, i64)) -> (f32, f32, f32, f32) {
        let a = self.score_areas().roll;
        let row = a.3 as f32 / (high - low + 1) as f32;
        let x = (self.score_x(m.beat) - f64::from(a.0)) as f32;
        let to = (self.score_x(m.beat + m.long) - f64::from(a.0)) as f32;
        (x, (high - m.key) as f32 * row, (to - x).max(3.), row)
    }
    /// The stone a note plays.
    fn score_stone(&self, m: &Mark) -> Option<usize> {
        let st = &self.stones;
        if st.keyed {
            let hit = |s: &stones::Stone| s.note.is_some_and(|v| v.0 == m.key);
            return st.list.iter().position(hit);
        }
        let v = m.velocity.clamp(0, 127) as usize;
        st.by_velocity.get(v).copied().flatten().map(|v| v.0)
    }
    /// The note at a point of the roll.
    pub(super) fn score_hit(&self, x: f64, y: f64) -> Option<i64> {
        let a = self.score_areas().roll;
        let marks = self.score_marks();
        let range = self.score_range(&marks);
        let (x, y) = ((x - f64::from(a.0)) as f32, (y - f64::from(a.1)) as f32);
        let on = |m: &&Mark| {
            let (l, t, w, h) = self.score_place(m, range);
            x >= l - 2. && x <= l + w.max(7.) && y >= t && y < t + h
        };
        let own = marks.iter().rev().filter(|m| m.id >= 0);
        own.into_iter().find(on).map(|m| m.id)
    }
    fn score_dose(&self) -> Dose {
        if self.score.accents {
            Dose::Accent
        } else {
            Dose::Velocity
        }
    }
    /// The note whose bar in the velocity lane is nearest. A selected one of a chord comes first.
    fn score_bar(&self, x: f64, y: f64) -> Option<i64> {
        let aim = self.score_level(y);
        let marks = self.score_marks();
        let what = self.score_dose();
        let near = |m: &Mark| {
            let (from, to) = (self.score_x(m.beat), self.score_x(m.beat + m.long));
            let far = (from - x).abs();
            (far <= 24. || x >= from && x < to).then(|| {
                let free = !self.notes.selected.contains(&m.id);
                ((far / 3.) as i64, free, (m.dose(what) - aim).abs())
            })
        };
        let own = marks.iter().filter(|m| m.id >= 0);
        let found = own.filter_map(|m| Some((near(m)?, m.id)));
        found.min().map(|v| v.1)
    }
    fn score_level(&self, y: f64) -> i64 {
        let (_, top, _, h) = self.score_areas().lane;
        let up = (f64::from(top + h) - y) / f64::from(h.max(1));
        let (low, high) = self.score_dose().ends();
        let level = (up * 127.).round() as i64;
        match self.score_dose() {
            Dose::Velocity => level.clamp(low, high),
            // The middle holds on to a pointer near it.
            Dose::Accent if (level - 64).abs() <= 3 => 0,
            Dose::Accent => (level - 64).clamp(low, high),
        }
    }
    pub(super) fn score_under(&self, x: f64, y: f64) -> Option<i64> {
        match self.target(x, y).as_str() {
            "clipRoll" => self.score_hit(x, y),
            "clipLane" => self.score_bar(x, y),
            _ => None,
        }
    }
    /// Show the sound of a note, and play it while the song rests.
    pub(super) fn score_hear(&mut self, k: i64) {
        let mark = self.score_marks().into_iter().find(|m| m.id == k);
        if let Some(i) = mark.and_then(|m| self.score_stone(&m)) {
            if yes(&self.transport["playing"]) {
                self.stones.pick = i;
                self.rebuild = true;
            } else {
                self.stone_show(i);
                self.kit.again = true;
            }
        }
    }
    /// The key that the picked sound is heard at on this page.
    pub(super) fn score_key_heard(&self) -> Option<i64> {
        let k = self.score.near.or(self.notes.selected.first().copied());
        let k = k.filter(|_| self.score_shown())?;
        let e = self.score.draft.get(&k);
        let e = e.unwrap_or_else(|| find(&self.score_clip()["midiEvents"], k));
        e["note"].as_i64()
    }
    pub(super) fn score_hover(&mut self, at: Option<(f64, f64)>) {
        let near = at
            .filter(|_| self.score_shown() && self.press.is_none())
            .and_then(|(x, y)| self.score_under(x, y));
        self.rebuild |= near != self.score.near;
        self.score.near = near;
        let level = at.filter(|(x, y)| {
            self.score_shown() && matches!(self.target(*x, *y).as_str(), "clipRoll" | "clipKeys")
        });
        let over = level.map(|(_, y)| self.score_pitch(y));
        self.rebuild |= over != self.score.over;
        self.score.over = over;
    }
    /// The pressed stone goes to the selected notes.
    pub(super) fn score_give(&mut self, i: usize) {
        if !self.score_shown() || self.stones.keyed || self.score_clip().is_null() {
            return;
        }
        let Some((_, v)) = self.stones.list.get(i).and_then(|s| s.note) else {
            return;
        };
        for mut e in self.selected_events() {
            let k = id(&e["id"]);
            if id(&e["velocity"]) == v {
                self.score.draft.remove(&k);
            } else {
                e["velocity"] = json!(v);
                self.score.draft.insert(k, e);
            }
            self.rebuild = true;
        }
    }
    /// Take the selected notes, or one, `by` sounds along.
    pub(super) fn score_turn(&mut self, k: i64, by: i64) -> V {
        let Some(m) = self.score_marks().into_iter().find(|m| m.id == k) else {
            return V::Null;
        };
        let st = &self.stones;
        // One step is one sound, however many velocities it answers to.
        let to = match self.score_stone(&m).filter(|_| !st.keyed) {
            Some(i) => {
                let heard: Vec<_> = (0..st.list.len())
                    .filter(|k| st.list[*k].note.is_some())
                    .collect();
                let at = heard.binary_search(&i).unwrap_or(0) as i64 + by;
                let next = heard[at.clamp(0, heard.len() as i64 - 1) as usize];
                if next == i {
                    return V::Null;
                }
                st.list[next].note.map_or(m.velocity, |v| v.1)
            }
            None => (m.velocity + by).clamp(1, 127),
        };
        let reply = self.turn_velocity(self.clip, k, to - m.velocity);
        self.score_hear(k);
        reply
    }
    /// The wheel changes the sound of the note under it, or of the selected notes over the wall.
    /// With Alt, or while the lane shows accents, it changes how hard the note is struck.
    /// On an empty place it goes up and down the keys, or along the clip with Shift. Ctrl zooms the
    /// time, or the keys when it is over the keyboard.
    pub(super) fn score_wheel(&mut self, e: &V) -> Option<V> {
        if !self.score_shown() || self.score_clip().is_null() {
            return None;
        }
        let (x, y) = (n(&e["x"]), n(&e["y"]));
        let target = self.target(x, y);
        let own = matches!(
            target.as_str(),
            "clipRoll" | "clipLane" | "clipKeys" | "clipRuler"
        );
        match target.as_str() {
            "scoreGrid" => {
                let next = self.score.grid as i64 - self.wheel_steps(e);
                self.score.grid = next.rem_euclid(GRIDS.len() as i64) as usize;
                self.rebuild = true;
                return Some(V::Null);
            }
            "scoreMore" | "scoreLess" => {
                return Some(match self.wheel_steps(e) {
                    0 => V::Null,
                    by => self.score_resize(by.signum()),
                });
            }
            _ => {}
        }
        if own {
            self.score_hold();
        }
        if yes(&e["ctrl"]) {
            if target == "clipKeys" {
                let by = self.wheel_steps(e);
                self.score_zoom_keys(y, -by * 2);
            } else if own {
                let long = n(&self.score_clip()["lengthBeats"]);
                let (from, span) = self.score_view();
                let at = self.score_beat(x).clamp(from, from + span);
                let next = (span * 2f64.powf(-n(&e["dy"]) * 1.5)).clamp(1f64.min(long), long);
                let from = at - (at - from) / span * next;
                self.score.view = (next < long - 1e-6).then_some((from, next));
                self.rebuild = true;
            }
            return Some(V::Null);
        }
        let near = match target.as_str() {
            "stoneWall" => self.notes.selected.first().copied(),
            _ => self.score_under(x, y),
        };
        if let Some(k) = near {
            let by = self.wheel_steps(e) * if yes(&e["shift"]) { 10 } else { 1 };
            self.score.near = Some(k);
            if target != "stoneWall" && (self.score.accents || yes(&e["alt"])) {
                self.rebuild = true;
                return Some(self.turn_dose(self.clip, k, by * 4, Dose::Accent));
            }
            return Some(self.score_turn(k, by));
        }
        if !own {
            return None;
        }
        let up = matches!(target.as_str(), "clipRoll" | "clipKeys");
        if up && !yes(&e["shift"]) && n(&e["dy"]) != 0. {
            let by = self.wheel_steps(e) * 2;
            self.score_scroll(by);
        } else if self.score.view.is_some() {
            let (from, span) = self.score_view();
            let d = if n(&e["dy"]) != 0. {
                &e["dy"]
            } else {
                &e["dx"]
            };
            self.score.view = Some((from - n(d) * span * 0.8, span));
            self.score.view = Some(self.score_view());
            self.rebuild = true;
        }
        Some(V::Null)
    }
    pub(super) fn score_down(&mut self, e: &V) {
        let (x, y) = (n(&e["x"]), n(&e["y"]));
        let Some(target) = self.press.as_ref().map(|p| p.target.clone()) else {
            return;
        };
        if !self.score_shown() || !target.starts_with("clip") || self.score_clip().is_null() {
            return;
        }
        self.score.note.clear();
        self.score_hold();
        self.score.range = Some(self.score_range(&self.score_marks()));
        self.rebuild = true;
        let more = yes(&e["ctrl"]) || yes(&e["shift"]);
        self.notes.free = false;
        match target.as_str() {
            "clipKeys" => {
                self.score.grab = Some(Grab::Key(self.score_pitch(y)));
                return;
            }
            "clipRuler" => {
                self.score.grab = Some(Grab::Seek(self.score_spot(x)));
                return;
            }
            "clipLane" => {
                if let Some(k) = self.score_bar(x, y) {
                    self.notes.select(k, false, true);
                    self.score.grab = Some(Grab::Levels(self.selected_events(), k, x));
                }
                return;
            }
            _ => {}
        }
        let Some(k) = self.score_hit(x, y) else {
            if !more {
                self.notes.selected.clear();
            }
            self.score.grab = if self.score.picks || more {
                let from = (self.score_beat(x), self.score_height(y));
                Some(Grab::Box(self.notes.selected.clone(), from))
            } else {
                let event = self.score_event(x, y);
                self.score.fresh.extend(event);
                (!self.score.fresh.is_empty()).then_some(Grab::Draw)
            };
            return;
        };
        self.notes.select(k, more, true);
        if !self.notes.selected.contains(&k) {
            return;
        }
        // The next note drawn is like this one.
        self.take_note(k);
        self.score_hear(k);
        let edge = self.score_edge(k, x);
        self.score.grab = Some(Grab::Notes(Held {
            base: self.selected_events(),
            note: k,
            edge,
            copy: yes(&e["alt"]) && edge == 0,
            from: (self.score_beat(x), self.score_pitch(y)),
        }));
    }
    /// Which end of a note is under the pointer, or 0 for its middle.
    pub(super) fn score_edge(&self, k: i64, x: f64) -> i8 {
        let e = find(&self.score_clip()["midiEvents"], k);
        let from = self.score_x(n(&e["beat"]));
        let to = self.score_x(n(&e["beat"]) + n(&e["lengthBeats"]));
        let grip = ((to - from) * 0.3).min(8.);
        if to - x < grip {
            1
        } else if x - from < grip && to - from >= 14. {
            -1
        } else {
            0
        }
    }
    pub(super) fn score_drag(&mut self, x: f64, y: f64) -> bool {
        let Some(p) = self.press.as_ref().filter(|_| self.score_shown()) else {
            return false;
        };
        let (px, far) = (p.x, (x - p.x).hypot(y - p.y) > 3.);
        let Some(mut grab) = self.score.grab.take() else {
            return false;
        };
        match &mut grab {
            Grab::Key(k) => *k = self.score_pitch(y),
            Grab::Seek(beat) => *beat = self.score_spot(x),
            Grab::Erase(last) => {
                self.score_rub(*last, (x, y));
                *last = (x, y);
            }
            Grab::Draw if (x - px).abs() > 6. => self.score_stretch(x),
            Grab::Box(kept, from) if far => self.score_box(kept, *from, (x, y)),
            Grab::Levels(base, k, last) if far => {
                self.score_levels(base, *k, (*last, x), y);
                *last = x;
            }
            Grab::Notes(held) if far => self.score_shift(held, (x, y)),
            _ => {}
        }
        self.score.grab = Some(grab);
        self.rebuild = true;
        true
    }
    fn score_box(&mut self, kept: &BTreeSet<i64>, from: (f64, f64), q: (f64, f64)) {
        let a = self.score_areas().roll;
        let p = (self.score_x(from.0), self.score_y(from.1));
        let ((l, r), (t, f)) = ((p.0.min(q.0), p.0.max(q.0)), (p.1.min(q.1), p.1.max(q.1)));
        let marks = self.score_marks();
        let range = self.score_range(&marks);
        self.notes.selected = kept.clone();
        for m in &marks {
            let (ml, mt, mw, mh) = self.score_place(m, range);
            let (ml, mt) = (f64::from(ml) + a.0 as f64, f64::from(mt) + a.1 as f64);
            if m.id >= 0 && ml < r && ml + f64::from(mw) > l && mt < f && mt + f64::from(mh) > t {
                self.notes.selected.insert(m.id);
            }
        }
        // The frame stays inside the roll.
        let (l, r) = (l.max(a.0 as f64), r.min((a.0 + a.2) as f64));
        let (t, f) = (t.max(a.1 as f64), f.min((a.1 + a.3) as f64));
        self.score.frame = Some((l as i32, t as i32, (r - l) as i32, (f - t) as i32));
    }
    fn score_levels(&mut self, base: &[V], k: i64, (last, x): (f64, f64), y: f64) {
        let level = self.score_level(y);
        let what = self.score_dose();
        let (field, (low, high)) = (what.field(), what.ends());
        if base.len() > 1 {
            let was = base.iter().find(|e| id(&e["id"]) == k);
            let was = was.map_or(level, |e| e[field].as_i64().unwrap_or(0));
            for e in base {
                let mut e = e.clone();
                let v = e[field].as_i64().unwrap_or(0) + level - was;
                e[field] = json!(v.clamp(low, high));
                self.score.draft.insert(id(&e["id"]), e);
            }
            return;
        }
        // A quick stroke still reaches every bar it passes.
        let (l, r) = (x.min(last) - 5., x.max(last) + 5.);
        let first = self.score.draft.is_empty();
        let events = rows(&self.score_clip()["midiEvents"]).to_vec();
        for mut e in events.into_iter().filter(|e| e["type"] == "note") {
            let (own, at) = (id(&e["id"]), self.score_x(n(&e["beat"])));
            let held = own == k && (first || (x - at).abs() < 24.);
            if held || own != k && (l..=r).contains(&at) && (x - self.score_near_x(k)).abs() > 8. {
                e[field] = json!(level);
                self.score.draft.insert(own, e);
            }
        }
    }
    fn score_near_x(&self, k: i64) -> f64 {
        self.score_x(n(&find(&self.score_clip()["midiEvents"], k)["beat"]))
    }
    fn score_shift(&mut self, held: &Held, (x, y): (f64, f64)) {
        let Some(own) = held.base.iter().find(|e| id(&e["id"]) == held.note) else {
            return;
        };
        let limit = n(&self.score_clip()["lengthBeats"]);
        let (start, long) = (n(&own["beat"]), n(&own["lengthBeats"]));
        let was = start + if held.edge == 1 { long } else { 0. };
        let mut at = self.score_snap(was + self.score_beat(x) - held.from.0);
        // A trimmed note keeps a step of the grid, unless it was shorter.
        let least = self.score_grid().1.min(long);
        match held.edge {
            1 => at = at.max(start + least),
            -1 => at = at.min(start + long - least),
            _ => {}
        }
        let keys = held.base.iter().map(|e| id(&e["note"]));
        let (low, high) = (keys.clone().min(), keys.max());
        let rise = self.score_pitch(y) - held.from.1;
        let rise = rise.clamp(-low.unwrap_or(0), 127 - high.unwrap_or(127));
        let shift = |k: i64| if held.edge == 0 { k + rise } else { k };
        let base = held.base.clone();
        let events = notes::moved(base, held.edge, at - was, shift, None, limit);
        if !held.copy {
            let own = |e: V| (id(&e["id"]), e);
            self.score.draft = events.into_iter().map(own).collect();
        } else if events != held.base {
            self.score.fresh = events;
        } else {
            self.score.fresh.clear();
        }
    }
    /// Finish the press on this page as one edit.
    pub(super) fn score_up(&mut self, p: &Press) -> Option<V> {
        if !self.score_shown()
            || !matches!(
                p.target.as_str(),
                "clipRoll" | "clipLane" | "clipKeys" | "clipRuler" | "stoneWall"
            )
        {
            return None;
        }
        let grab = self.score.grab.take();
        self.score.frame = None;
        self.rebuild = true;
        match &grab {
            Some(Grab::Key(_)) => return Some(V::Null),
            Some(Grab::Seek(beat)) => return Some(self.score_seek(*beat)),
            Some(Grab::Erase(_)) => {
                self.notes.selected = &self.notes.selected - &self.score.gone;
                return Some(self.delete_notes(self.score.gone.clone()));
            }
            Some(Grab::Box(..)) if p.clicks >= 2 && self.notes.selected.is_empty() => {
                let event = self.score_event(p.x, p.y);
                self.score.fresh.extend(event);
            }
            _ => {}
        }
        if !self.score.fresh.is_empty() {
            let drawn = matches!(grab, Some(Grab::Draw));
            let reply = self.write_notes(self.score.fresh.clone(), true);
            if drawn {
                self.notes.length = self.score.fresh[0]["lengthBeats"].as_f64();
                // A stone pressed next is for the next note, so this one is not selected.
                self.notes.give_up();
            }
            if reply.is_null() {
                self.score.fresh.clear();
            }
            return Some(reply);
        }
        let changed: Vec<_> = self
            .score
            .draft
            .iter()
            .filter(|(k, e)| find(&self.score_clip()["midiEvents"], **k) != *e)
            .map(|v| v.1.clone())
            .collect();
        if changed.is_empty() {
            return Some(V::Null);
        }
        if let Some(Grab::Notes(Held { note: k, .. }) | Grab::Levels(_, k, _)) = grab {
            if let Some(e) = self.score.draft.get(&k) {
                self.notes.length = e["lengthBeats"].as_f64();
            }
            self.score_hear(k);
        }
        Some(self.write_notes(changed, false))
    }
    /// Forget edits that were not taken, or that the project now shows.
    pub(super) fn score_reset(&mut self) {
        self.score.draft.clear();
        self.score.fresh.clear();
        self.score.gone.clear();
        self.score.grab = None;
        self.score.frame = None;
    }
    /// Give the selected notes, or all of them, other sounds. Notes that shared one still do.
    fn score_deal(&mut self, family: bool) -> V {
        let st = &self.stones;
        if st.keyed {
            self.score.note = "Each sound has its own key here, so keys choose them.".into();
            return V::Null;
        }
        let reach = |k: &usize| st.list[*k].note.is_some();
        let shown: Vec<_> = st.stands().into_iter().filter(reach).collect();
        let all: Vec<_> = (0..st.list.len()).filter(reach).collect();
        let mut dice = self.score.dice.take().unwrap_or_default();
        let mut to = BTreeMap::new();
        let few = !self.notes.selected.is_empty();
        let mut events = vec![];
        for e in rows(&self.score_clip()["midiEvents"]) {
            if e["type"] != "note" || few && !self.notes.selected.contains(&id(&e["id"])) {
                continue;
            }
            let v = id(&e["velocity"]).clamp(0, 127) as usize;
            let Some((from, _)) = st.by_velocity[v] else {
                continue;
            };
            let next = *to.entry(from).or_insert_with(|| {
                let own = &st.list[from].family;
                let pool: Vec<_> = if family { &all } else { &shown }
                    .iter()
                    .filter(|k| **k != from && (!family || st.list[**k].family == *own))
                    .collect();
                (!pool.is_empty()).then(|| *pool[dice.below(pool.len())])
            });
            if let Some((_, v)) = next.and_then(|k| st.list[k].note) {
                let mut e = e.clone();
                e["velocity"] = json!(v);
                events.push(e);
            }
        }
        self.score.dice = Some(dice);
        if events.is_empty() {
            self.score.note = "There is no other sound to use here.".into();
            return V::Null;
        }
        let own = |e: &V| (id(&e["id"]), e.clone());
        self.score.draft.extend(events.iter().map(own));
        self.write_notes(events, false)
    }
    /// Strike the selected notes, or all of them, the way the bar leans. Pressed again it leans
    /// further, and then not at all.
    fn score_feel(&mut self) -> V {
        let few = !self.notes.selected.is_empty();
        let own =
            |e: &&V| e["type"] == "note" && (!few || self.notes.selected.contains(&id(&e["id"])));
        let events: Vec<V> = rows(&self.score_clip()["midiEvents"])
            .iter()
            .filter(own)
            .cloned()
            .collect();
        let bar = self.bar();
        let lean = |e: &V, amount: f32| {
            let at = n(&e["beat"]).rem_euclid(bar);
            riffs::accent(at, at < 1e-3, amount)
        };
        let is = |amount: f32| {
            let same = |e: &V| e["accent"].as_i64().unwrap_or(0) == lean(e, amount);
            events.iter().all(same)
        };
        let [(light, _), (strong, _), _] = riffs::FEELS.map(|v| (v.1, v.0));
        let (amount, said) = if is(light) {
            (strong, "Strong accents on the beat.")
        } else if is(strong) {
            (0., "Every note is struck the same.")
        } else {
            (light, "Light accents on the beat.")
        };
        let mut events = events;
        for e in &mut events {
            e["accent"] = json!(lean(e, amount));
            self.score.draft.insert(id(&e["id"]), e.clone());
        }
        self.score.note = said.into();
        self.write_notes(events, false)
    }
    pub(super) fn score_action(&mut self, what: &str) -> V {
        self.rebuild = true;
        self.score.note.clear();
        match what {
            "scoreOpen" => {
                let reply = self.stone_action("stonePage", 0);
                self.score.open = true;
                // Leaving the library tells the recorder first. The page then offers the clip.
                if reply.is_null()
                    && self.score_clip().is_null()
                    && let Some(k) = self.score_first()
                {
                    return self.select_clips([k].into());
                }
                return reply;
            }
            "scoreFind" => {
                if let Some(k) = self.score_first() {
                    return self.select_clips([k].into());
                }
            }
            "scorePrev" | "scoreNext" => {
                let ids: Vec<_> = self.score_clips().iter().map(|c| id(&c["id"])).collect();
                let at = ids.iter().position(|k| *k == self.clip);
                let next = match (at, what) {
                    (Some(at), "scorePrev") => at.checked_sub(1),
                    (at, _) => Some(at.map_or(0, |v| v + 1)),
                };
                if let Some(k) = next.and_then(|i| ids.get(i)) {
                    return self.select_clips([*k].into());
                }
            }
            "scoreGrid" => self.score.grid = (self.score.grid + 1) % GRIDS.len(),
            "scoreFit" => {
                self.score.view = None;
                self.score.range = None;
            }
            "scoreDraw" => self.score.picks = false,
            "scorePick" => self.score.picks = true,
            "scoreNew" => return self.score_new(),
            "scoreLess" => return self.score_resize(-1),
            "scoreMore" => return self.score_resize(1),
            "scoreSnap" => return self.score_quantize(),
            "scoreLoop" => return self.score_loop(),
            "scoreDeal" => return self.score_deal(false),
            "scoreKin" => return self.score_deal(true),
            "scoreAccents" => self.score.accents = !self.score.accents,
            "scoreFeel" => return self.score_feel(),
            _ => {}
        }
        V::Null
    }
    /// The clip under the playhead, or else the first.
    fn score_first(&self) -> Option<i64> {
        let list = self.score_clips();
        let now = n(&self.transport["positionBeats"]);
        let here = list.iter().find(|c| {
            let from = n(&c["startBeat"]);
            c["view"] != "session" && now >= from && now < from + n(&c["lengthBeats"])
        });
        here.or(list.first()).map(|c| id(&c["id"]))
    }
    /// The sounds the clip plays, for the marks under the stones.
    pub(super) fn score_used(&self) -> Vec<bool> {
        let mut used = vec![false; self.stones.list.len()];
        for m in self.score_marks() {
            if let Some(i) = self.score_stone(&m) {
                used[i] = true;
            }
        }
        used
    }
    pub(super) fn score_tick(&mut self) {
        if !self.score_shown() {
            return;
        }
        self.score_follow();
        let style = self.score_line();
        if let Some(node) = self.doc.element_by_id("scoreNow") {
            self.dirty |= self.doc.set_attr(node, "style", Some(&style));
        }
    }
    /// The playhead's place over the roll, unseen while it is outside the clip.
    fn score_line(&self) -> String {
        let (a, c) = (self.score_areas(), self.score_clip());
        let high = a.lane.1 + a.lane.3 - a.ruler.1;
        let beat = match self.score.grab {
            Some(Grab::Seek(beat)) => beat,
            _ => n(&self.transport["positionBeats"]) - n(&c["startBeat"]),
        };
        let (from, span) = self.score_view();
        let seen = c["view"] != "session" && beat >= from && beat < from + span;
        let (x, look) = if seen {
            (self.score_x(beat) as i32, "")
        } else {
            (a.roll.0, ";opacity:0")
        };
        let top = a.ruler.1;
        format!("left:{x}px;top:{top}px;width:2px;height:{high}px{look}")
    }
    fn score_said(&self, marks: &[Mark]) -> String {
        if !self.score.note.is_empty() {
            return self.score.note.clone();
        }
        let few = self.notes.selected.len();
        let one = self.score.near.or_else(|| {
            let own = self.notes.selected.first().copied();
            let draws = !self.score.picks && self.score.over.is_some();
            own.filter(|_| few == 1 && !draws)
        });
        if let Some(m) = one.and_then(|k| marks.iter().find(|m| m.id == k)) {
            let sound = self.score_stone(m).map(|i| self.stones.said(i));
            let sound = sound.unwrap_or_else(|| format!("{}  no sound", m.velocity));
            let force = match m.accent {
                0 => String::new(),
                v => format!(
                    "  \u{00b7}  {} {}%",
                    if v < 0 { "Soft" } else { "Hard" },
                    share(v)
                ),
            };
            return format!("{sound}  \u{00b7}  {}{force}", sampler::note(m.key));
        }
        match few {
            0 if self.score.accents => {
                "Drag a bar up to strike its note harder, down for softer".into()
            }
            0 if !self.score.picks => {
                let sound = self.stones.said(self.stones.pick);
                let key = self.score.over.map(sampler::note);
                let key = key.map_or(String::new(), |k| format!("{k}  \u{00b7}  "));
                format!("{key}Draws {sound}")
            }
            0 => format!(
                "{} notes  \u{00b7}  Turn the wheel over one to change its sound",
                marks.len()
            ),
            _ => format!("{few} selected  \u{00b7}  Press a stone to give them its sound"),
        }
    }
    fn draw_no_clip(&self, b: &mut PageMarkup) {
        let (x, y, w, h) = self.stone_layout().left;
        let (some, middle) = (!self.score_clips().is_empty(), y + h / 2);
        let (text, name, label) = if some {
            let text = "The selected clip plays another track.";
            (text, "scoreFind", "Show this track's clip")
        } else {
            let text = "This track has no MIDI clip yet. Draw one, or let Riffs write it.";
            (text, "riffOpen", "Open Riffs")
        };
        let look = "justify-content:center;font-size:14px";
        b.add("", "stoneNote nohit", (x, middle - 40, w, 24), text, look);
        let (new, other) = if some {
            ("forge", "forge on")
        } else {
            ("forge on", "forge")
        };
        let left = x + w / 2;
        let area = (left - 175, middle - 4, 170, 30);
        b.add("scoreNew", new, area, "New clip", "");
        b.add(name, other, (left + 5, middle - 4, 170, 30), label, "");
    }
    pub(super) fn draw_score(&self, b: &mut PageMarkup) {
        let a = self.score_areas();
        let clip = self.score_clip();
        if clip.is_null() {
            return self.draw_no_clip(b);
        }
        let marks = self.score_marks();
        self.draw_tools(b, &a, &self.score_said(&marks));
        let range = self.score_range(&marks);
        if let Some(image) = self.score_picture(&marks, range) {
            let (i, (l, top, wide, _)) = (b.previews.len(), a.roll);
            let high = a.lane.1 + a.lane.3 - top;
            b.previews.push(image);
            write!(b.html, "<img class='nohit' src='clip{i}.png' style='position:absolute;left:{l}px;top:{top}px;width:{wide}px;height:{high}px'>").unwrap();
        }
        b.add("clipRoll", "", a.roll, "", "");
        if a.lane.3 > 0 {
            let lane = (a.lane.0, a.lane.1 - 17, a.lane.2, a.lane.3 + 17);
            b.add("clipLane", "", lane, "", "");
        }
        self.draw_keys(b, &a, range);
        self.draw_ruler(b, &a);
        let side = "font-size:10px;justify-content:flex-end";
        let ends = if self.score.accents {
            [("hard", 0), ("soft", a.lane.3 - 12)]
        } else {
            [("127", 0), ("1", a.lane.3 - 12)]
        };
        for (text, at) in ends.into_iter().filter(|_| a.lane.3 > 0) {
            let area = (a.head.0, a.lane.1 + at, KEYS - 6, 12);
            b.add(
                "",
                "nohit forgeText",
                area,
                text,
                &format!("color:#8b8178;{side}"),
            );
        }
        self.draw_marks(b, &marks, range);
        if let Some(frame) = self.score.frame {
            b.rect("scoreBox nohit", frame);
        }
        let line = self.score_line();
        write!(
            b.html,
            "<div id='scoreNow' class='box nohit' style='{line}'></div>"
        )
        .unwrap();
    }
    /// The names on the notes, and the velocities over their bars.
    fn draw_marks(&self, b: &mut PageMarkup, marks: &[Mark], range: (i64, i64)) {
        let a = self.score_areas();
        let right = a.roll.2 as f32;
        let mut last = -100.;
        let hot = |m: &Mark| self.score.near == Some(m.id) || self.notes.selected.contains(&m.id);
        let mut order: Vec<_> = marks.iter().collect();
        order.sort_by(|a, b| a.beat.total_cmp(&b.beat));
        // Those of selected notes are drawn over the rest.
        let (over, under): (Vec<_>, Vec<_>) = order.into_iter().partition(|m| hot(m));
        for m in under.into_iter().chain(over) {
            let (l, t, wide, high) = self.score_place(m, range);
            if l + wide < 0. || l > right {
                continue;
            }
            let stone = self.score_stone(m).map(|i| &self.stones.list[i]);
            let from = l.max(0.);
            let room = (l + wide).min(right) - from - 8.;
            if let Some(stone) = stone.filter(|_| room > 30. && high >= 12.) {
                let (left, top) = (a.roll.0 + from as i32 + 5, a.roll.1 + t as i32);
                let area = (left, top, room as i32, high as i32);
                b.add("", "nohit scoreName", area, &stone.name, "");
            }
            if a.lane.3 == 0 {
                continue;
            }
            let look = if hot(m) {
                "color:#fff4e2;font-size:12px;background:#3a2015;border-radius:3px".into()
            } else if l - last >= 24. {
                last = l;
                let ink = stone.map_or("#8b8178".into(), |s| css(s.ink));
                format!("color:{ink};font-size:10px")
            } else {
                continue;
            };
            let left = (l as i32 - 9).clamp(0, a.lane.2 - 26);
            let area = (a.lane.0 + left, a.lane.1 - 16, 26, 15);
            let text = match self.score_dose() {
                Dose::Velocity => m.velocity.to_string(),
                Dose::Accent if m.accent == 0 => String::new(),
                Dose::Accent => format!("{:+}", m.accent.signum() * share(m.accent)),
            };
            b.add("", "nohit forgeText", area, &text, &look);
        }
    }
    /// The roll and the velocity lane as one picture.
    fn score_picture(
        &self,
        marks: &[Mark],
        range: (i64, i64),
    ) -> Option<std::sync::Arc<ruin::image::Image>> {
        let a = self.score_areas();
        let (w, h) = (a.roll.2, a.lane.1 + a.lane.3 - a.roll.1);
        let lane = a.lane.1 - a.roll.1;
        let (from, span) = self.score_view();
        let bpm = n(&self.model["project"]["tempo"]).max(20.);
        forge::picture(w, h, |c| {
            let time = (from, span, self.bar(), self.score_grid().1);
            forge::staves(c, (a.roll.3, lane), range, time);
            let chosen = |m: &Mark| self.notes.selected.contains(&m.id);
            let near = |m: &Mark| self.score.near == Some(m.id);
            let (over, under): (Vec<_>, Vec<_>) = marks.iter().partition(|m| chosen(m) || near(m));
            for m in under.into_iter().chain(over) {
                let (l, t, wide, high) = self.score_place(m, range);
                let i = self.score_stone(m);
                let stone = i.map(|i| &self.stones.list[i]);
                let share = |s: &stones::Stone| {
                    (m.long * 60. / bpm / (s.sound.end - s.sound.start)).min(1.) as f32
                };
                let ingot = Ingot {
                    ink: stone.map_or([120., 112., 106.], |s| s.ink),
                    peaks: i.and_then(|i| self.stones.shapes.get(i)).map(|s| s.peaks),
                    share: stone.map_or(1., share),
                    chosen: chosen(m),
                };
                let middle = t + high / 2.;
                // A soft note is a thinner ingot, a hard one has a white edge.
                let thick = (high - 1.) * (1. + 0.6 * (m.accent as f32 / 64.).min(0.));
                let place = (l + 0.5, (l + wide - 1.).max(l + 2.), middle, thick);
                forge::ingot(c, &ingot, place, near(m), a.roll.3);
                if m.accent > 0 {
                    let edge = (l, l + wide, middle - thick / 2.);
                    forge::struck(c, edge, m.accent as f32 / 63., a.roll.3);
                }
                if a.lane.3 == 0 {
                    continue;
                }
                let hot = chosen(m) || near(m);
                let force = match m.accent {
                    v if v < 0 => v as f32 / 64.,
                    v => v as f32 / 63.,
                };
                if self.score.accents {
                    forge::lever(c, (l, wide), (lane, h), (force, ingot.ink), hot);
                } else {
                    let level = m.velocity as f32 / 127.;
                    forge::bar(c, (l, wide), (lane, h), (level, ingot.ink), hot);
                }
            }
        })
    }
}
