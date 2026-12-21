// SPDX-License-Identifier: GPL-3.0-or-later
use super::*;
use std::collections::BTreeSet;
use view::{GRID, KEY};

#[derive(Default)]
pub(super) struct NoteEditor {
    pub selected: BTreeSet<i64>,
    pub paste_at: Option<f64>,
    clipboard: Vec<V>,
    // An add returns the whole clip. Remember existing IDs to select only the
    // new notes, even if they have the same pitch and time as existing ones.
    adding: Option<(i64, BTreeSet<i64>)>,
}
impl NoteEditor {
    pub fn reset(&mut self) {
        self.selected.clear();
        self.paste_at = None;
        self.adding = None;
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
        for e in rows(&self.clip()["midiEvents"]) {
            if e["type"] != "note" {
                continue;
            }
            let beat = n(&e["beat"]);
            let row = (GRID + (self.top - id(&e["note"]) as i32) * KEY) as f64;
            if beat < right
                && beat + n(&e["lengthBeats"]) > left
                && row < bottom
                && row + KEY as f64 > top
            {
                selected.insert(id(&e["id"]));
            }
        }
        self.notes.selected = selected;
        self.notes.paste_at = None;
    }
    fn selected_events(&self) -> Vec<V> {
        rows(&self.clip()["midiEvents"])
            .iter()
            .filter(|e| e["type"] == "note" && self.notes.selected.contains(&id(&e["id"])))
            .cloned()
            .collect()
    }
    fn write_notes(&mut self, mut events: Vec<V>, add: bool) -> V {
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
        let mut events = self.selected_events();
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
                    e["note"] = json!(id(&e["note"]) + pitch);
                }
            }
        }
        self.write_notes(events, copy)
    }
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
