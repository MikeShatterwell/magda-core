// SPDX-License-Identifier: GPL-3.0-or-later
use super::*;
use std::collections::BTreeSet;
use view::GRID;

#[derive(Default)]
pub(super) struct NoteEditor {
    pub selected: BTreeSet<i64>,
    pub paste_at: Option<f64>,
    clipboard: Vec<V>,
    /// Events as a drag would leave them, and whether they are copies.
    pub draft: Option<(Vec<V>, bool)>,
    // An add returns the whole clip. Remember existing IDs to select only the
    // new notes, even if they have the same pitch and time as existing ones.
    adding: Option<(i64, BTreeSet<i64>)>,
}
impl NoteEditor {
    pub fn reset(&mut self) {
        self.selected.clear();
        self.paste_at = None;
        self.adding = None;
        self.draft = None;
    }
    pub fn select(&mut self, k: i64, extend: bool, keep_group: bool) {
        if extend {
            if !self.selected.insert(k) {
                self.selected.remove(&k);
            }
        } else if !keep_group || !self.selected.contains(&k) {
            self.selected.clear();
            self.selected.insert(k);
        }
        self.paste_at = None;
    }
    pub fn added(&mut self, clip: &V) {
        if let Some((key, existing)) = self.adding.take()
            && id(&clip["id"]) == key
        {
            self.selected = rows(&clip["midiEvents"])
                .iter()
                .filter(|e| e["type"] == "note" && !existing.contains(&id(&e["id"])))
                .map(|e| id(&e["id"]))
                .collect();
            self.paste_at = None;
        }
    }
}
impl Workspace {
    pub(super) fn select_rect(&mut self, p: &Press, x: f64, y: f64) {
        let (left, right) = (self.beat(x.min(p.x)), self.beat(x.max(p.x)));
        let (top, bottom) = (
            y.min(p.y).max(GRID as f64),
            y.max(p.y)
                .min((self.h - 31 - self.expression_height()) as f64),
        );
        let mut selected = if p.ctrl {
            self.notes.selected.clone()
        } else {
            BTreeSet::new()
        };
        let key = self.key_height();
        for e in rows(&self.clip()["midiEvents"]) {
            if e["type"] != "note" {
                continue;
            }
            let beat = n(&e["beat"]);
            let row = (GRID + (self.top - id(&e["note"]) as i32) * key) as f64;
            if beat < right
                && beat + n(&e["lengthBeats"]) > left
                && row < bottom
                && row + key as f64 > top
            {
                selected.insert(id(&e["id"]));
            }
        }
        self.notes.selected = selected;
        self.notes.paste_at = None;
    }
    pub(super) fn selected_events(&self) -> Vec<V> {
        rows(&self.clip()["midiEvents"])
            .iter()
            .filter(|e| e["type"] == "note" && self.notes.selected.contains(&id(&e["id"])))
            .cloned()
            .collect()
    }
    pub(super) fn write_notes(&mut self, mut events: Vec<V>, add: bool) -> V {
        if events.is_empty() {
            return V::Null;
        }
        if events.len() > 4096 {
            self.status = "Select at most 4096 notes per edit.".into();
            return V::Null;
        }
        let length = n(&self.clip()["lengthBeats"]);
        for e in &mut events {
            let start = n(&e["beat"]);
            let duration = n(&e["lengthBeats"]);
            if start < 0.
                || duration <= 0.
                || start + duration > length + 1.0e-7
                || !(0..=127).contains(&id(&e["note"]))
            {
                self.status =
                    "The selection would extend beyond the clip or MIDI pitch range.".into();
                return V::Null;
            }
            if add && let Some(obj) = e.as_object_mut() {
                obj.remove("id");
            }
        }
        if add {
            let ids = rows(&self.clip()["midiEvents"])
                .iter()
                .map(|e| id(&e["id"]))
                .collect();
            self.notes.adding = Some((self.clip, ids));
        }
        op(
            if add {
                "clips.addMidiEvents"
            } else {
                "clips.updateMidiEvents"
            },
            json!({"clipId":self.clip,"events":events}),
        )
    }
    pub(super) fn move_notes(
        &mut self,
        edge: i8,
        beats: f64,
        pitch: i64,
        velocity: Option<i64>,
        copy: bool,
    ) -> V {
        let lock = self.scale_lock().filter(|_| pitch % 12 != 0);
        let shift = |p: i64| match lock {
            // An arrow key moves one degree, whatever its size in semitones.
            Some(s) => s.step(p, pitch.signum()),
            None => p + pitch,
        };
        let events = moved(self.selected_events(), edge, beats, shift, velocity);
        self.write_notes(events, copy)
    }
    /// Notes with any drag in progress applied. A copy keeps its original too.
    pub(super) fn shown_events(&self) -> Vec<(&V, bool)> {
        let stored = rows(&self.clip()["midiEvents"]);
        let Some((draft, copy)) = &self.notes.draft else {
            return stored.iter().map(|e| (e, false)).collect();
        };
        let edited: std::collections::HashMap<_, _> =
            draft.iter().map(|e| (id(&e["id"]), e)).collect();
        let mut list: Vec<_> = stored
            .iter()
            .map(|e| {
                let moved = edited.get(&id(&e["id"])).filter(|_| !copy);
                (moved.copied().unwrap_or(e), false)
            })
            .collect();
        if *copy {
            list.extend(draft.iter().map(|e| (e, true)));
        }
        list
    }
    /// What releasing this note or controller drag would write.
    pub(super) fn note_draft(
        &self,
        p: &Press,
        x: f64,
        y: f64,
        shift: bool,
    ) -> Option<(Vec<V>, bool)> {
        let (what, k) = input::split(&p.target);
        let (dx, dy) = (x - p.x, y - p.y);
        if dx.hypot(dy) <= 3. {
            return None;
        }
        let held = find(&self.clip()["midiEvents"], k);
        let events = if self.notes.selected.contains(&k) {
            self.selected_events()
        } else {
            vec![held.clone()]
        };
        if what == "note" {
            let copy = p.alt && !shift && p.edge == 0;
            let pitch = -(dy / self.key_height() as f64).round() as i64;
            let velocity = shift.then_some(-(dy as i64));
            let beats = self.snap(dx / self.zoom);
            let from = id(&held["note"]);
            let lock = self.scale_lock();
            let shift = |p: i64| lock.map_or(p + pitch, |s| s.shift(from, pitch, p));
            return Some((moved(events, p.edge, beats, shift, velocity), copy));
        }
        let value = self.expression_value(y);
        if self.expression == 0 {
            let by = value.max(1) - id(&held["velocity"]);
            return Some((moved(events, 0, 0., |p| p, Some(by)), false));
        }
        let mut event = held.clone();
        event["value"] = json!(value);
        if dx.abs() > 3. {
            let beat = self.snap(self.beat(x));
            event["beat"] = json!(beat.min(n(&self.clip()["lengthBeats"])));
        }
        Some((vec![event], false))
    }
    pub(super) fn expression_value(&self, y: f64) -> i64 {
        let max = if self.expression == 2 { 16383. } else { 127. };
        let ratio = ((self.h - 37) as f64 - y) / (self.expression_height() - 12) as f64;
        (ratio.clamp(0., 1.) * max).round() as i64
    }
    /// The selection in one line, for the footer.
    pub(super) fn notes_chosen(&self) -> String {
        if self.page != Notes || self.notes.selected.is_empty() {
            return String::new();
        }
        let events = self.selected_events();
        let ends = |key: &str| {
            let all = events.iter().map(|e| id(&e[key]));
            (all.clone().min().unwrap_or(0), all.max().unwrap_or(0))
        };
        let span = |a: String, z: String| if a == z { a } else { format!("{a} to {z}") };
        let (low, high) = ends("note");
        let (soft, loud) = ends("velocity");
        format!(
            "{} {}  ·  {}  ·  Velocity {}",
            events.len(),
            if events.len() == 1 { "note" } else { "notes" },
            span(view::tone(low as i32), view::tone(high as i32)),
            span(soft.to_string(), loud.to_string())
        )
    }
    /// Frame the clip: its whole length, and every pitch it plays.
    pub(super) fn fit_notes(&mut self, least: f64) {
        let clip = self.clip();
        let length = n(&clip["lengthBeats"]);
        if clip["type"] != "midi" || length <= 0. {
            return;
        }
        let pitches = rows(&clip["midiEvents"])
            .iter()
            .filter(|e| e["type"] == "note")
            .map(|e| id(&e["note"]) as i32);
        let low = pitches.clone().min().unwrap_or(60);
        let high = pitches.max().unwrap_or(60);
        let room = self.h - 31 - self.expression_height() - GRID;
        let width = (self.end() - self.left() - 54).max(40) as f64;
        self.zoom = (width / length).clamp(least, 192.);
        self.start = 0.;
        let rows = high - low + 5;
        self.timeline_ui.key = (room / rows.max(1)).clamp(10, view::KEY);
        let shown = room / self.key_height();
        self.top = ((low + high + shown) / 2).clamp(shown.min(127), 127);
        self.rebuild = true;
    }
}
fn moved(
    mut events: Vec<V>,
    edge: i8,
    beats: f64,
    pitch: impl Fn(i64) -> i64,
    velocity: Option<i64>,
) -> Vec<V> {
    let first = events
        .iter()
        .map(|e| n(&e["beat"]))
        .fold(f64::INFINITY, f64::min);
    let delta = beats.max(-first);
    for e in &mut events {
        if let Some(by) = velocity {
            e["velocity"] = json!((id(&e["velocity"]) + by).clamp(1, 127));
        } else if edge == 1 {
            e["lengthBeats"] = json!(n(&e["lengthBeats"]) + beats);
        } else {
            e["beat"] = json!(n(&e["beat"]) + delta);
            if edge == -1 {
                e["lengthBeats"] = json!(n(&e["lengthBeats"]) - delta);
            } else {
                e["note"] = json!(pitch(id(&e["note"])));
            }
        }
    }
    events
}
impl Workspace {
    pub(super) fn note_action(&mut self, name: &str) -> V {
        self.rebuild = true;
        self.status.clear();
        if self.clip()["type"] != "midi" {
            return V::Null;
        }
        match name {
            "allnotes" => {
                self.notes.selected = rows(&self.clip()["midiEvents"])
                    .iter()
                    .filter(|e| e["type"] == "note")
                    .map(|e| id(&e["id"]))
                    .collect();
                self.notes.paste_at = None;
            }
            "deletenote" | "cutnotes" if !self.notes.selected.is_empty() => {
                if self.notes.selected.len() > 4096 {
                    self.status = "Select at most 4096 notes per edit.".into();
                    return V::Null;
                }
                if name == "cutnotes" {
                    self.notes.clipboard = self.selected_events();
                }
                return op(
                    "clips.deleteMidiEvents",
                    json!({"clipId":self.clip,"eventIds":self.notes.selected}),
                );
            }
            "copynotes" if !self.notes.selected.is_empty() => {
                self.notes.clipboard = self.selected_events();
                self.status = format!(
                    "Copied {} notes. Click an empty row to set the paste position.",
                    self.notes.clipboard.len()
                );
            }
            "pastenotes" | "duplicatenotes" => {
                let mut events = if name == "pastenotes" {
                    self.notes.clipboard.clone()
                } else {
                    self.selected_events()
                };
                if events.is_empty() {
                    return V::Null;
                }
                let first = events
                    .iter()
                    .map(|e| n(&e["beat"]))
                    .fold(f64::INFINITY, f64::min);
                let end = events
                    .iter()
                    .map(|e| n(&e["beat"]) + n(&e["lengthBeats"]))
                    .fold(0., f64::max);
                let target = if name == "pastenotes" {
                    self.notes.paste_at.unwrap_or_else(|| {
                        self.snap((n(&self.transport["positionBeats"]) - self.origin()).max(0.))
                    })
                } else {
                    first + ((end - first) / self.step - 1e-8).ceil().max(1.) * self.step
                };
                for e in &mut events {
                    e["beat"] = json!(target + (n(&e["beat"]) - first));
                }
                return self.write_notes(events, true);
            }
            "snapnotes" => {
                let mut events = self.selected_events();
                for e in &mut events {
                    e["beat"] = json!(self.snap(n(&e["beat"])));
                }
                return self.write_notes(events, false);
            }
            _ => {}
        }
        V::Null
    }
}
