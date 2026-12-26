// SPDX-License-Identifier: GPL-3.0-or-later
//! Turning note velocities and accents with the wheel: one notch is one step, and one spin is one edit.
use super::*;
use std::{
    collections::BTreeMap,
    time::{Duration, Instant},
};

/// A spin of the wheel over notes. It is written once the wheel rests.
pub(super) struct Turn {
    clip: i64,
    what: Dose,
    /// Values before the spin, so notes held at an end keep their distances on the way back.
    base: BTreeMap<i64, i64>,
    by: i64,
    /// The note under the pointer, which is heard when the wheel rests.
    hot: i64,
    at: Instant,
    sent: bool,
}
impl Turn {
    pub fn value(&self, k: i64) -> Option<i64> {
        let (low, high) = self.what.ends();
        self.base.get(&k).map(|v| (v + self.by).clamp(low, high))
    }
}
/// What a note is given an amount of. An accent is how hard it is struck, from soft to hard.
#[derive(Clone, Copy, PartialEq)]
pub(super) enum Dose {
    Velocity,
    Accent,
}
impl Dose {
    pub fn field(self) -> &'static str {
        match self {
            Dose::Velocity => "velocity",
            Dose::Accent => "accent",
        }
    }
    pub fn ends(self) -> (i64, i64) {
        match self {
            Dose::Velocity => (1, 127),
            Dose::Accent => (-64, 63),
        }
    }
}
const REST: Duration = Duration::from_millis(280);

impl Workspace {
    /// The velocity a note shows, with a spin in progress applied.
    pub(super) fn velocity_of(&self, clip: i64, e: &V) -> i64 {
        self.dose_of(clip, e, Dose::Velocity)
    }
    pub(super) fn dose_of(&self, clip: i64, e: &V, what: Dose) -> i64 {
        self.notes
            .turn
            .as_ref()
            .filter(|t| t.clip == clip && t.what == what)
            .and_then(|t| t.value(id(&e["id"])))
            .unwrap_or_else(|| e[what.field()].as_i64().unwrap_or(0))
    }
    /// The note a pointer in the Velocity lane means: the nearest bar, or else the note sounding there.
    pub(super) fn velocity_near(&self, x: f64, y: f64) -> Option<i64> {
        let top = (self.h - 31 - self.expression_height()) as f64;
        if self.page != Notes
            || self.expression != 0
            || self.expression_height() == 0
            || x < self.left() as f64
            || y < top
            || y >= (self.h - 31) as f64
            || self.clip()["type"] != "midi"
        {
            return None;
        }
        let events = rows(&self.clip()["midiEvents"])
            .iter()
            .filter(|e| e["type"] == "note");
        let far = |e: &V| (self.at(n(&e["beat"])) - x).abs();
        let least = events.clone().map(far).fold(f64::INFINITY, f64::min);
        if least <= 24. {
            // Notes of a chord share a bar. Take a selected one, or else the closest in height.
            let aim = self.expression_value(y);
            return events
                .filter(|e| far(e) <= least + 2.)
                .min_by_key(|e| {
                    let k = id(&e["id"]);
                    let free = !self.notes.selected.contains(&k);
                    (free, (id(&e["velocity"]) - aim).abs())
                })
                .map(|e| id(&e["id"]));
        }
        let beat = self.beat(x);
        events
            .filter(|e| {
                let start = n(&e["beat"]);
                beat >= start && beat < start + n(&e["lengthBeats"])
            })
            .max_by(|a, b| n(&a["beat"]).total_cmp(&n(&b["beat"])))
            .map(|e| id(&e["id"]))
    }
    pub(super) fn turning(&self) -> bool {
        self.notes.turn.as_ref().is_some_and(|t| !t.sent)
    }
    /// Whole steps in this wheel event. A notch is one; finer wheels and trackpads add up to one.
    pub(super) fn wheel_steps(&mut self, e: &V) -> i64 {
        let (dx, dy) = (n(&e["dx"]), n(&e["dy"]));
        let d = if dy != 0. { dy } else { dx };
        if d.abs() >= 0.1 {
            self.notes.wheel = 0.;
            return d.signum() as i64;
        }
        if d.signum() != self.notes.wheel.signum() {
            self.notes.wheel = 0.;
        }
        self.notes.wheel += d;
        let whole = (self.notes.wheel / 0.1) as i64;
        self.notes.wheel -= whole as f64 * 0.1;
        whole
    }
    /// Turn `k`, or the whole selection when it is part of one. Returns the last spin if it was
    /// over other notes and is still to be written.
    pub(super) fn turn_velocity(&mut self, clip: i64, k: i64, by: i64) -> V {
        self.turn_dose(clip, k, by, Dose::Velocity)
    }
    pub(super) fn turn_dose(&mut self, clip: i64, k: i64, by: i64, what: Dose) -> V {
        if by == 0 {
            return V::Null;
        }
        let events = rows(&find(&self.model["clips"], clip)["midiEvents"]);
        let group = clip == self.clip && self.notes.selected.contains(&k);
        let base: BTreeMap<i64, i64> = events
            .iter()
            .filter(|e| {
                let i = id(&e["id"]);
                e["type"] == "note" && (i == k || group && self.notes.selected.contains(&i))
            })
            .map(|e| (id(&e["id"]), self.dose_of(clip, e, what)))
            .collect();
        if !base.contains_key(&k) {
            return V::Null;
        }
        let same = |t: &Turn| t.clip == clip && t.what == what && t.base.keys().eq(base.keys());
        let mut reply = V::Null;
        if !self.notes.turn.as_ref().is_some_and(|t| same(t) && !t.sent) {
            if !self.notes.turn.as_ref().is_some_and(same) {
                reply = self.settle_turn();
            }
            self.notes.turn = Some(Turn {
                clip,
                what,
                base,
                by: 0,
                hot: k,
                at: Instant::now(),
                sent: false,
            });
        }
        if let Some(t) = &mut self.notes.turn {
            let (floor, top) = what.ends();
            let low = t.base.values().min().copied().unwrap_or(floor);
            let high = t.base.values().max().copied().unwrap_or(top);
            // Stop where every note is already at the end.
            t.by = (t.by + by).clamp(floor - high, top - low);
            (t.hot, t.at) = (k, Instant::now());
            if what == Dose::Velocity && (group || self.notes.selected.is_empty()) {
                self.notes.velocity = t.value(k);
            }
        }
        self.rebuild = true;
        reply
    }
    /// The edit that writes the spin, as one undo step. Notes deleted meanwhile are left out.
    pub(super) fn settle_turn(&mut self) -> V {
        let Some(t) = self.notes.turn.as_mut().filter(|t| !t.sent) else {
            return V::Null;
        };
        (t.sent, t.at) = (true, Instant::now());
        let t = &*t;
        let clip = find(&self.model["clips"], t.clip);
        let mut events = vec![];
        let mut heard = vec![];
        for e in rows(&clip["midiEvents"]) {
            let k = id(&e["id"]);
            if let Some(v) = t.value(k).filter(|_| e["type"] == "note") {
                if k == t.hot {
                    let loud = match t.what {
                        Dose::Velocity => v,
                        Dose::Accent => id(&e["velocity"]).max(1),
                    };
                    heard.push((id(&e["note"]).clamp(0, 127), loud));
                }
                let field = t.what.field();
                if e[field].as_i64().unwrap_or(0) != v {
                    let mut e = e.clone();
                    e[field] = json!(v);
                    events.push(e);
                }
            }
        }
        let clip = t.clip;
        if clip == self.clip && !self.notes.heard.off && !yes(&self.transport["playing"]) {
            self.notes.heard.blip = Some((heard, Instant::now() + Duration::from_millis(420)));
        }
        if events.is_empty() || events.len() > 4096 {
            self.notes.turn = None;
            self.rebuild = true;
            return V::Null;
        }
        op(
            "clips.updateMidiEvents",
            json!({"clipId":clip,"events":events}),
        )
    }
    /// Write a spin once the wheel has rested, and let go of it when the project shows it.
    pub(super) fn turn_tick(&mut self) -> V {
        let Some(t) = &self.notes.turn else {
            return V::Null;
        };
        if !t.sent {
            return if t.at.elapsed() >= REST {
                self.settle_turn()
            } else {
                V::Null
            };
        }
        let clip = find(&self.model["clips"], t.clip);
        let landed = rows(&clip["midiEvents"]).iter().all(|e| {
            t.value(id(&e["id"]))
                .is_none_or(|v| v == e[t.what.field()].as_i64().unwrap_or(0))
        });
        if landed || t.at.elapsed() > Duration::from_secs(2) {
            self.notes.turn = None;
            self.rebuild = true;
        }
        V::Null
    }
}
