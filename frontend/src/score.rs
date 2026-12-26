// SPDX-License-Identifier: GPL-3.0-or-later
//! The clip page of a Monolith: the selected MIDI clip with its sounds, edited in place.
use super::*;
use forge::Ingot;
use std::{
    collections::{BTreeMap, BTreeSet},
    fmt::Write,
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
const KEYS: i32 = 34;

/// What the pressed mouse is changing.
enum Grab {
    /// Notes as they were, the one pressed, and whether its end is held.
    Notes(Vec<V>, i64, bool),
    /// Velocities or accents as they were. A lone note lets the stroke run over its neighbours.
    Levels(Vec<V>, i64, f64),
    Box(BTreeSet<i64>),
}
#[derive(Default)]
pub(super) struct Score {
    pub open: bool,
    /// Steps on from the usual sixteenth grid.
    grid: usize,
    /// The lane shows how hard notes are struck instead of which sound they play.
    accents: bool,
    /// The first beat on show and how many, or nothing for the whole clip.
    view: Option<(f64, f64)>,
    /// The clip `view` was set for.
    clip: i64,
    grab: Option<Grab>,
    /// Edited notes by id, drawn until the project shows them.
    draft: BTreeMap<i64, V>,
    /// The pitches on show, which stay put during a drag.
    range: Option<(i64, i64)>,
    pub near: Option<i64>,
    frame: Option<Bounds>,
    dice: Option<riffs::Dice>,
    note: String,
}
struct Areas {
    head: Bounds,
    roll: Bounds,
    lane: Bounds,
}
struct Mark {
    id: i64,
    beat: f64,
    long: f64,
    key: i64,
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
    fn score_clip(&self) -> &V {
        let c = self.clip();
        if c["type"] == "midi" && c["trackId"] == *self.stone_track() {
            c
        } else {
            &V::Null
        }
    }
    /// The MIDI clips on the instrument's track, in the order they play.
    fn score_clips(&self) -> Vec<&V> {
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
    fn score_areas(&self) -> Areas {
        let (x, y, w, h) = self.stone_layout().left;
        let lane = (h * 27 / 100).clamp(42, 118);
        let top = y + 42;
        let roll = (y + h - 12 - lane - 17 - top).max(20);
        let (l, wide) = (x + 12 + KEYS, w - 24 - KEYS);
        Areas {
            head: (x + 12, y + 9, w - 24, 24),
            roll: (l, top, wide, roll),
            lane: (l, top + roll + 17, wide, lane),
        }
    }
    /// The first beat on show and how many.
    fn score_view(&self) -> (f64, f64) {
        let long = n(&self.score_clip()["lengthBeats"]).max(0.25);
        match self.score.view.filter(|_| self.score.clip == self.clip) {
            Some((from, span)) => {
                let span = span.min(long);
                (from.clamp(0., long - span), span)
            }
            None => (0., long),
        }
    }
    fn score_x(&self, beat: f64) -> f64 {
        let ((from, span), a) = (self.score_view(), self.score_areas());
        f64::from(a.roll.0) + (beat - from) / span * f64::from(a.roll.2)
    }
    fn score_beat(&self, x: f64) -> f64 {
        let ((from, span), a) = (self.score_view(), self.score_areas());
        from + (x - f64::from(a.roll.0)) / f64::from(a.roll.2) * span
    }
    fn score_grid(&self) -> (&'static str, f64) {
        GRIDS[(self.score.grid + 3) % GRIDS.len()]
    }
    fn score_snap(&self, beat: f64) -> f64 {
        let step = self.score_grid().1;
        if step > 0. && !self.notes.free {
            (beat / step).round() * step
        } else {
            beat
        }
    }
    fn score_marks(&self) -> Vec<Mark> {
        let events = rows(&self.score_clip()["midiEvents"]).iter();
        events
            .filter(|e| e["type"] == "note")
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
            .collect()
    }
    /// The lowest and highest key on show, never fewer than eleven.
    fn score_range(&self, marks: &[Mark]) -> (i64, i64) {
        if let Some(range) = self.score.range {
            return range;
        }
        let zones = self.stone_device().map(|(_, d)| &d["monolith"]["zones"]);
        let root = zones.map_or(60, |z| id(&z[0][1]));
        let low = marks.iter().map(|m| m.key).min().unwrap_or(root) - 2;
        let high = marks.iter().map(|m| m.key).max().unwrap_or(root) + 2;
        let more = (11 - (high - low + 1)).max(0);
        let low = (low - more / 3).clamp(0, 117);
        (low, (high + more - more / 3).clamp(low + 10, 127))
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
    fn score_hit(&self, x: f64, y: f64) -> Option<i64> {
        let a = self.score_areas().roll;
        let marks = self.score_marks();
        let range = self.score_range(&marks);
        let (x, y) = ((x - f64::from(a.0)) as f32, (y - f64::from(a.1)) as f32);
        let on = |m: &&Mark| {
            let (l, t, w, h) = self.score_place(m, range);
            x >= l - 2. && x <= l + w.max(7.) && y >= t && y < t + h
        };
        marks.iter().rev().find(on).map(|m| m.id)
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
        let found = marks.iter().filter_map(|m| Some((near(m)?, m.id)));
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
    fn score_under(&self, x: f64, y: f64) -> Option<i64> {
        match self.target(x, y).as_str() {
            "clipRoll" => self.score_hit(x, y),
            "clipLane" => self.score_bar(x, y),
            _ => None,
        }
    }
    /// Show the sound of a note, and play it while the song rests.
    fn score_hear(&mut self, k: i64) {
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
    fn score_turn(&mut self, k: i64, by: i64) -> V {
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
    /// Elsewhere it moves along the clip, and zooms with Ctrl.
    pub(super) fn score_wheel(&mut self, e: &V) -> Option<V> {
        if !self.score_shown() || self.score_clip().is_null() {
            return None;
        }
        let (x, y) = (n(&e["x"]), n(&e["y"]));
        let target = self.target(x, y);
        let own = matches!(target.as_str(), "clipRoll" | "clipLane");
        if yes(&e["ctrl"]) {
            if own {
                let long = n(&self.score_clip()["lengthBeats"]);
                let (from, span) = self.score_view();
                let at = self.score_beat(x).clamp(from, from + span);
                let next = (span * 2f64.powf(-n(&e["dy"]) * 1.5)).clamp(1f64.min(long), long);
                let from = at - (at - from) / span * next;
                self.score.view = (next < long - 1e-6).then_some((from, next));
                self.score.clip = self.clip;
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
        if self.score.view.is_some() {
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
        if !self.score_shown() || !matches!(target.as_str(), "clipRoll" | "clipLane") {
            return;
        }
        self.score.note.clear();
        self.score.range = Some(self.score_range(&self.score_marks()));
        self.rebuild = true;
        let more = yes(&e["ctrl"]) || yes(&e["shift"]);
        if target == "clipLane" {
            if let Some(k) = self.score_bar(x, y) {
                self.notes.select(k, false, true);
                self.score.grab = Some(Grab::Levels(self.selected_events(), k, x));
            }
            return;
        }
        let Some(k) = self.score_hit(x, y) else {
            if !more {
                self.notes.selected.clear();
            }
            self.score.grab = Some(Grab::Box(self.notes.selected.clone()));
            return;
        };
        self.notes.select(k, more, true);
        if !self.notes.selected.contains(&k) {
            return;
        }
        self.score_hear(k);
        let e = find(&self.score_clip()["midiEvents"], k);
        let from = self.score_x(n(&e["beat"]));
        let to = self.score_x(n(&e["beat"]) + n(&e["lengthBeats"]));
        let end = to - x < ((to - from) * 0.3).min(8.);
        self.score.grab = Some(Grab::Notes(self.selected_events(), k, end));
    }
    pub(super) fn score_drag(&mut self, x: f64, y: f64) -> bool {
        let Some(p) = self.press.as_ref().filter(|_| self.score_shown()) else {
            return false;
        };
        let (px, py, far) = (p.x, p.y, (x - p.x).hypot(y - p.y) > 3.);
        let Some(mut grab) = self.score.grab.take() else {
            return false;
        };
        if far {
            match &mut grab {
                Grab::Box(kept) => self.score_box(kept, (px, py), (x, y)),
                Grab::Levels(base, k, last) => {
                    self.score_levels(base, *k, (*last, x), y);
                    *last = x;
                }
                Grab::Notes(base, k, end) => self.score_shift(base, *k, *end, (x - px, y - py)),
            }
        }
        self.score.grab = Some(grab);
        self.rebuild = true;
        true
    }
    fn score_box(&mut self, kept: &BTreeSet<i64>, p: (f64, f64), q: (f64, f64)) {
        let a = self.score_areas().roll;
        let ((l, r), (t, f)) = ((p.0.min(q.0), p.0.max(q.0)), (p.1.min(q.1), p.1.max(q.1)));
        let marks = self.score_marks();
        let range = self.score_range(&marks);
        self.notes.selected = kept.clone();
        for m in &marks {
            let (ml, mt, mw, mh) = self.score_place(m, range);
            let (ml, mt) = (f64::from(ml) + a.0 as f64, f64::from(mt) + a.1 as f64);
            if ml < r && ml + f64::from(mw) > l && mt < f && mt + f64::from(mh) > t {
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
    fn score_shift(&mut self, base: &[V], k: i64, end: bool, (dx, dy): (f64, f64)) {
        let Some(held) = base.iter().find(|e| id(&e["id"]) == k) else {
            return;
        };
        let long = n(&self.score_clip()["lengthBeats"]);
        let a = self.score_areas().roll;
        let by = dx / f64::from(a.2) * self.score_view().1;
        let edge = n(&held["beat"]) + if end { n(&held["lengthBeats"]) } else { 0. };
        let mut by = self.score_snap(edge + by) - edge;
        let range = self.score_range(&[]);
        let row = f64::from(a.3) / (range.1 - range.0 + 1) as f64;
        let mut rise = (-dy / row).round() as i64;
        for e in base {
            let (at, span, key) = (n(&e["beat"]), n(&e["lengthBeats"]), id(&e["note"]));
            by = by.max(if end { 0.05 - span } else { -at });
            by = by.min(long - at - span);
            rise = rise.clamp(-key, 127 - key);
        }
        for e in base {
            let mut e = e.clone();
            if end {
                e["lengthBeats"] = json!(n(&e["lengthBeats"]) + by);
            } else {
                e["beat"] = json!((n(&e["beat"]) + by).max(0.));
                e["note"] = json!(id(&e["note"]) + rise);
            }
            self.score.draft.insert(id(&e["id"]), e);
        }
    }
    /// Finish the press on this page as one edit.
    pub(super) fn score_up(&mut self, p: &Press) -> Option<V> {
        if !self.score_shown()
            || !matches!(p.target.as_str(), "clipRoll" | "clipLane" | "stoneWall")
        {
            return None;
        }
        let grab = self.score.grab.take();
        self.score.range = None;
        self.score.frame = None;
        self.rebuild = true;
        if let Some(Grab::Box(_)) = grab
            && p.clicks >= 2
            && self.notes.selected.is_empty()
        {
            return Some(self.score_add(p.x, p.y));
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
        if let Some(Grab::Notes(_, k, _) | Grab::Levels(_, k, _)) = grab {
            self.score_hear(k);
        }
        Some(self.write_notes(changed, false))
    }
    /// Forget edits that were not taken, or that the project now shows.
    pub(super) fn score_reset(&mut self) {
        self.score.draft.clear();
        self.score.grab = None;
        self.score.range = None;
        self.score.frame = None;
    }
    /// Put a note with the picked sound where the pointer is.
    fn score_add(&mut self, x: f64, y: f64) -> V {
        let a = self.score_areas().roll;
        let range = self.score_range(&self.score_marks());
        let row = f64::from(a.3) / (range.1 - range.0 + 1) as f64;
        let key = range.1 - ((y - f64::from(a.1)) / row) as i64;
        let step = self.score_grid().1;
        let (at, long) = (self.score_beat(x), n(&self.score_clip()["lengthBeats"]));
        let at = if step > 0. {
            (at / step + 1e-6).floor() * step
        } else {
            at
        };
        let stone = self.stones.list.get(self.stones.pick);
        let velocity = stone.and_then(|s| s.note).map_or(100, |v| v.1);
        let size = self.notes.length.unwrap_or(step.max(0.25)).min(long - at);
        let event = json!({"type":"note","note":key.clamp(0,127),"velocity":velocity,"beat":at.max(0.),"lengthBeats":size});
        self.write_notes(vec![event], true)
    }
    fn score_delete(&mut self, gone: Vec<i64>) -> V {
        if gone.is_empty() {
            return V::Null;
        }
        self.notes.selected.retain(|k| !gone.contains(k));
        self.rebuild = true;
        op(
            "clips.deleteMidiEvents",
            json!({"clipId":self.clip,"eventIds":gone}),
        )
    }
    /// A right-click removes the note under it.
    pub(super) fn score_erase(&mut self, x: f64, y: f64) -> Option<V> {
        let shown = self.score_shown() && self.context.is_none() && self.editing.is_none();
        let target = self.target(x, y);
        if !shown || !matches!(target.as_str(), "clipRoll" | "clipLane") {
            return None;
        }
        let gone = self.score_under(x, y).into_iter().collect();
        Some(self.score_delete(gone))
    }
    pub(super) fn score_key(&mut self, e: &V, key: &str) -> Option<V> {
        if !self.score_shown()
            || self.editing.is_some()
            || self.context.is_some()
            || !self.route.is_null()
            || self.press.is_some()
            || self.score_clip().is_null()
        {
            return None;
        }
        let ctrl = yes(&e["ctrl"]);
        let first = self.notes.selected.first().copied();
        let (many, free) = (yes(&e["shift"]), !ctrl && self.nav.current.is_none());
        let key = key.trim_start_matches("cursor ");
        Some(match (key, first) {
            ("a", _) if ctrl => {
                self.notes.selected = self.score_marks().iter().map(|m| m.id).collect();
                self.rebuild = true;
                V::Null
            }
            ("escape", Some(_)) => {
                self.notes.selected.clear();
                self.rebuild = true;
                V::Null
            }
            ("delete" | "backspace", Some(_)) => {
                self.score_delete(self.notes.selected.iter().copied().collect())
            }
            ("left" | "right", Some(k)) if free => {
                let by = if key == "left" { -1 } else { 1 };
                self.score_turn(k, if many { by * 10 } else { by })
            }
            ("up" | "down", Some(k)) if free => {
                let by = if key == "up" { 1 } else { -1 };
                let mut events = self.selected_events();
                for e in &mut events {
                    e["note"] = json!(id(&e["note"]) + if many { by * 12 } else { by });
                }
                let reply = self.write_notes(events.clone(), false);
                if reply["op"].is_string() {
                    let own = |e: V| (id(&e["id"]), e);
                    self.score.draft.extend(events.into_iter().map(own));
                    self.score_hear(k);
                }
                reply
            }
            _ => return None,
        })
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
            "scoreFit" => self.score.view = None,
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
        let style = self.score_line();
        if let Some(node) = self.doc.element_by_id("scoreNow") {
            self.dirty |= self.doc.set_attr(node, "style", Some(&style));
        }
    }
    /// The playhead's place over the roll, unseen while it is outside the clip.
    fn score_line(&self) -> String {
        let (a, c) = (self.score_areas(), self.score_clip());
        let high = a.lane.1 + a.lane.3 - a.roll.1;
        let beat = n(&self.transport["positionBeats"]) - n(&c["startBeat"]);
        let (from, span) = self.score_view();
        let seen = c["view"] != "session" && beat >= from && beat < from + span;
        let (x, look) = if seen {
            (self.score_x(beat) as i32, "")
        } else {
            (a.roll.0, ";opacity:0")
        };
        let top = a.roll.1;
        format!("left:{x}px;top:{top}px;width:2px;height:{high}px{look}")
    }
    fn score_said(&self, marks: &[Mark]) -> String {
        if !self.score.note.is_empty() {
            return self.score.note.clone();
        }
        let few = self.notes.selected.len();
        let one = self.score.near.or_else(|| {
            let own = self.notes.selected.first().copied();
            own.filter(|_| few == 1)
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
            0 if marks.is_empty() => "Double-click to add a note with the picked sound".into(),
            0 if self.score.accents => {
                "Drag a bar up to strike its note harder, down for softer".into()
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
            let text = "This track has no MIDI clip yet. Riffs can write one.";
            (text, "riffOpen", "Open Riffs")
        };
        let look = "justify-content:center;font-size:14px";
        let area = (x, middle - 40, w, 24);
        b.add("", "stoneNote nohit", area, text, look);
        let area = (x + w / 2 - 95, middle - 4, 190, 30);
        b.add(name, "forge on", area, label, "");
    }
    pub(super) fn draw_score(&self, b: &mut PageMarkup) {
        let a = self.score_areas();
        let clip = self.score_clip();
        if clip.is_null() {
            return self.draw_no_clip(b);
        }
        let (x, y, w, h) = a.head;
        let marks = self.score_marks();
        let small = w < 900;
        let size = format!("font-size:{}px", if small { 10 } else { 11 });
        b.add("scorePrev", "forge", (x, y, 26, h), "<", "");
        b.add("scoreNext", "forge", (x + 30, y, 26, h), ">", "");
        let mut r = x + w;
        let grid = format!("Grid {}", self.score_grid().0);
        let accents = self.score.accents;
        for (name, label, wide) in [
            ("scoreGrid", grid.as_str(), 74),
            ("scoreFit", "Fit", 38 * i32::from(self.score.view.is_some())),
            ("scoreKin", "Same family", if accents { 0 } else { 84 }),
            ("scoreDeal", "Shuffle sounds", if accents { 0 } else { 100 }),
            (
                "scoreFeel",
                "Accent the beat",
                if accents { 104 } else { 0 },
            ),
            ("scoreAccents", "Accents", 62),
        ] {
            if wide > 0 {
                r -= wide;
                let lit =
                    matches!(name, "scoreDeal" | "scoreFeel") || name == "scoreAccents" && accents;
                let on = if lit { " on" } else { "" };
                let class = format!("forge{on}");
                b.add(name, &class, (r, y, wide, h), label, &size);
                r -= 5;
            }
        }
        let title = if small { 110 } else { 190 };
        b.text("shopHead", (x + 66, y, title, h), s(&clip["name"]));
        let area = (x + 72 + title, y, r - x - 76 - title, h);
        b.text("stoneNote", area, &self.score_said(&marks));

        let range = self.score_range(&marks);
        if let Some(image) = self.score_picture(&marks, range) {
            let (i, (l, top, wide, _)) = (b.previews.len(), a.roll);
            let high = a.lane.1 + a.lane.3 - top;
            b.previews.push(image);
            write!(b.html, "<img class='nohit' src='clip{i}.png' style='position:absolute;left:{l}px;top:{top}px;width:{wide}px;height:{high}px'>").unwrap();
        }
        b.add("clipRoll", "", a.roll, "", "");
        let lane = (a.lane.0, a.lane.1 - 17, a.lane.2, a.lane.3 + 17);
        b.add("clipLane", "", lane, "", "");
        let side = "font-size:10px;justify-content:flex-end";
        let row = f64::from(a.roll.3) / (range.1 - range.0 + 1) as f64;
        for key in range.0..=range.1 {
            // Every key where there is room, or else each C.
            if key % 12 == 0 || row >= 15. {
                let top = a.roll.1 + (row * (range.1 - key) as f64) as i32;
                let ink = if key % 12 == 0 { "#e9ddcb" } else { "#8b8178" };
                let area = (x, top, KEYS - 6, row as i32);
                let look = format!("color:{ink};{side}");
                b.add("", "nohit forgeText", area, &sampler::note(key), &look);
            }
        }
        let ends = if accents {
            [("hard", 0), ("soft", a.lane.3 - 12)]
        } else {
            [("127", 0), ("1", a.lane.3 - 12)]
        };
        for (text, at) in ends {
            let area = (x, a.lane.1 + at, KEYS - 6, 12);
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
