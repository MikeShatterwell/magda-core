// SPDX-License-Identifier: GPL-3.0-or-later
//! Piano roll strokes, note tools and what is heard while editing.
use super::*;
use std::{
    collections::{BTreeMap, BTreeSet},
    time::{Duration, Instant},
};
use view::{PageMarkup, tone};

/// Height of the note tools above the ruler.
const BAR: i32 = 32;
/// The shortest note an edit leaves, a 128th.
const LEAST: f64 = 1. / 32.;
pub(super) const TOOLS: [(&str, &str); 5] = [
    ("Select", icons::SELECT),
    ("Draw", icons::PENCIL),
    ("Erase", icons::ERASER),
    ("Slice", icons::KNIFE),
    ("Paint", icons::BRUSH),
];
/// Left to right in the bar, which is also the number keys.
pub(super) const ORDER: [usize; 5] = [0, 1, 4, 3, 2];
const GRIDS: [(f64, &str); 11] = [
    (4., "1/1"),
    (2., "1/2"),
    (1., "1/4"),
    (0.5, "1/8"),
    (0.25, "1/16"),
    (0.125, "1/32"),
    (0.0625, "1/64"),
    (2. / 3., "1/4 T"),
    (1. / 3., "1/8 T"),
    (1. / 6., "1/16 T"),
    (1. / 12., "1/32 T"),
];
const EDITS: [(&str, &str); 6] = [
    ("joinnotes", "Join"),
    ("legatonotes", "Legato"),
    ("halfnotes", "Half time"),
    ("doublenotes", "Double time"),
    ("snapnotes", "Quantize"),
    ("duplicatenotes", "Duplicate"),
];
const CHOPS: [(&str, &str); 4] = [
    ("chop2", "Split in 2"),
    ("chop3", "Split in 3"),
    ("chop4", "Split in 4"),
    ("chop0", "Split at the grid"),
];

pub(super) fn grid_name(step: f64) -> String {
    GRIDS
        .iter()
        .find(|(v, _)| (v - step).abs() < 1e-6)
        .map_or_else(
            || format!("1/{}", (4. / step).round() as i32),
            |g| g.1.into(),
        )
}

#[derive(Clone, Copy, PartialEq, Eq)]
pub(super) enum Menu {
    Grid,
    Split,
    Edit,
}
pub(super) enum Stroke {
    Key,
    Draw,
    /// Grid cell to pitch, so a cell painted twice keeps the last row.
    Paint(BTreeMap<i64, i64>),
    Erase(BTreeSet<i64>),
    /// A right press that opens the note menu, or erases once it moves.
    Right,
    Slice,
    /// Drags the start (-1) or end (1) of the selection.
    Stretch(i8),
    Velocity(BTreeMap<i64, i64>),
}
pub(super) struct Brush {
    pub stroke: Stroke,
    pub last: (f64, f64),
}
#[derive(Default)]
pub(super) struct Heard {
    pub off: bool,
    /// Pitches and velocities the host was last told to hold.
    pub held: Vec<(i64, i64)>,
    pub blip: Option<(Vec<(i64, i64)>, Instant)>,
}

/// `e` cut at `cuts`. The first piece keeps its identity.
fn pieces(e: &V, cuts: &[f64]) -> Vec<V> {
    let (start, end) = (n(&e["beat"]), n(&e["beat"]) + n(&e["lengthBeats"]));
    let inside = cuts
        .iter()
        .copied()
        .filter(|c| *c > start + 1e-6 && *c < end - 1e-6);
    let edges: Vec<f64> = [start].into_iter().chain(inside).chain([end]).collect();
    edges
        .windows(2)
        .enumerate()
        .map(|(i, w)| {
            let mut part = e.clone();
            part["beat"] = json!(w[0]);
            part["lengthBeats"] = json!(w[1] - w[0]);
            if i > 0 {
                part.as_object_mut().map(|o| o.remove("id"));
            }
            part
        })
        .collect()
}
/// Scale `events` about `anchor`, times and lengths alike.
fn scaled(events: &mut [V], anchor: f64, by: f64) {
    for e in events {
        e["beat"] = json!((anchor + (n(&e["beat"]) - anchor) * by).max(0.));
        e["lengthBeats"] = json!(n(&e["lengthBeats"]) * by);
    }
}
fn extent(events: &[V]) -> (f64, f64) {
    events.iter().fold((f64::INFINITY, 0.), |(a, z), e| {
        let beat = n(&e["beat"]);
        (a.min(beat), f64::max(z, beat + n(&e["lengthBeats"])))
    })
}

impl Workspace {
    fn bar_height(&self) -> i32 {
        if self.page == Notes && self.h >= 330 && self.w >= 330 && self.clip()["type"] == "midi" {
            BAR
        } else {
            0
        }
    }
    pub(super) fn ruler_top(&self) -> i32 {
        timeline::RULER + self.bar_height()
    }
    pub(super) fn grid_top(&self) -> i32 {
        view::GRID + self.bar_height()
    }
    /// The start of the grid cell under `beat`.
    fn cell(&self, beat: f64) -> f64 {
        (beat / self.step + 1e-6).floor() * self.step
    }
    fn row_pitch(&self, y: f64) -> i64 {
        let row = ((y - self.grid_top() as f64) / self.key_height() as f64).floor();
        i64::from(self.top - row as i32).clamp(0, 127)
    }
    fn note_length(&self) -> f64 {
        self.notes.length.unwrap_or(self.step)
    }
    /// The next note placed copies this one's length and velocity.
    pub(super) fn take_note(&mut self, k: i64) {
        let e = find(&self.clip()["midiEvents"], k);
        if let (Some(length), Some(velocity)) = (e["lengthBeats"].as_f64(), e["velocity"].as_i64())
        {
            self.notes.length = Some(length);
            self.notes.velocity = Some(velocity);
        }
    }
    fn clip_length(&self) -> f64 {
        n(&self.clip()["lengthBeats"])
    }
    pub(super) fn erasing(&self) -> Option<&BTreeSet<i64>> {
        match &self.notes.brush.as_ref()?.stroke {
            Stroke::Erase(ids) => Some(ids),
            _ => None,
        }
    }
    /// The selected notes, or all of them when nothing is selected.
    pub(super) fn chosen_or_all(&self) -> Vec<V> {
        let all = self.notes.selected.is_empty();
        rows(&self.clip()["midiEvents"])
            .iter()
            .filter(|e| e["type"] == "note" && (all || self.notes.selected.contains(&id(&e["id"]))))
            .cloned()
            .collect()
    }

    /// Start a stroke if this press is one. Moving notes and marquees are not.
    pub(super) fn roll_down(&mut self, x: f64, y: f64, right: bool) {
        let Some(p) = &self.press else { return };
        if self.page != Notes || self.clip()["type"] != "midi" {
            return;
        }
        let (what, k) = input::split(&p.target);
        let paint = || Stroke::Paint(BTreeMap::new());
        let tool = self.tool();
        let stroke = match (what, tool) {
            _ if right && matches!(tool, 1 | 4) => Stroke::Erase(BTreeSet::new()),
            _ if right => Stroke::Right,
            ("key", _) => Stroke::Key,
            ("stretch", _) => Stroke::Stretch(if k == 0 { -1 } else { 1 }),
            ("expression", _) if self.expression == 0 && x >= self.left() as f64 => {
                Stroke::Velocity(BTreeMap::new())
            }
            ("pitch", 1) if !p.ctrl => Stroke::Draw,
            ("pitch", 0) if p.clicks >= 2 => Stroke::Draw,
            ("pitch" | "note", 2) => Stroke::Erase(BTreeSet::new()),
            ("pitch" | "note", 3) => Stroke::Slice,
            ("pitch" | "note", 4) => paint(),
            _ => return,
        };
        self.notes.brush = Some(Brush {
            stroke,
            last: (x, y),
        });
        self.status.clear();
        self.roll_drag(x, y, false);
    }
    /// Follow a stroke to here. False when none is in progress.
    pub(super) fn roll_drag(&mut self, x: f64, y: f64, shift: bool) -> bool {
        let (Some(p), Some(mut brush)) = (self.press.clone(), self.notes.brush.take()) else {
            return false;
        };
        let from = brush.last;
        if matches!(brush.stroke, Stroke::Right) {
            if (x - p.x).hypot(y - p.y) <= 3. {
                self.notes.brush = Some(brush);
                return true;
            }
            brush.stroke = Stroke::Erase(BTreeSet::new());
        }
        match &mut brush.stroke {
            Stroke::Draw => self.notes.draft = self.drawn(&p, x).map(|e| (vec![e], true)),
            Stroke::Paint(cells) => {
                let stride = self.note_length().max(self.step);
                let origin = self.cell(self.beat(p.x));
                let index = |x: f64| ((self.beat(x) - origin) / stride + 1e-6).floor() as i64;
                let (a, z) = (index(from.0), index(x));
                for i in a.min(z)..=a.max(z) {
                    let along = if a == z {
                        1.
                    } else {
                        (i - a) as f64 / (z - a) as f64
                    };
                    let row = if shift {
                        p.y
                    } else {
                        from.1 + (y - from.1) * along
                    };
                    cells.insert(i, self.placed(self.row_pitch(row)));
                }
                self.notes.draft = Some((self.painted(cells, origin, stride), true));
            }
            Stroke::Erase(ids) => {
                let steps = ((x - from.0).hypot(y - from.1) / 4.).ceil().max(1.) as i32;
                for i in 0..=steps {
                    let t = i as f64 / steps as f64;
                    let at = (from.0 + (x - from.0) * t, from.1 + (y - from.1) * t);
                    ids.extend(self.notes_at(at));
                }
            }
            Stroke::Stretch(edge) => self.notes.draft = self.stretched(*edge, x - p.x),
            Stroke::Velocity(values) => {
                self.sweep_velocity(values, from, (x, y));
                let mut events = self.chosen_or_all();
                events.retain(|e| values.contains_key(&id(&e["id"])));
                for e in &mut events {
                    e["velocity"] = json!(values[&id(&e["id"])]);
                }
                self.notes.draft = Some((events, false));
            }
            Stroke::Key | Stroke::Slice | Stroke::Right => {}
        }
        brush.last = (x, y);
        self.notes.brush = Some(brush);
        self.rebuild = true;
        true
    }
    /// Turn the finished stroke into its one edit.
    pub(super) fn roll_up(&mut self, p: &Press) -> Option<V> {
        let brush = self.notes.brush.take()?;
        let draft = self.notes.draft.clone().map(|d| d.0).unwrap_or_default();
        Some(match brush.stroke {
            Stroke::Key => V::Null,
            Stroke::Draw => {
                let Some(e) = draft.first() else {
                    self.status = "This is past the end of the clip.".into();
                    return Some(V::Null);
                };
                if (brush.last.0 - p.x).abs() > 3. {
                    self.notes.length = Some(n(&e["lengthBeats"]));
                }
                self.notes.expect(
                    self.clip,
                    find(&self.model["clips"], self.clip),
                    BTreeSet::new(),
                );
                op(
                    "clips.addMidiNote",
                    json!({"clipId":self.clip,"startBeat":e["beat"],"lengthBeats":e["lengthBeats"],"velocity":e["velocity"],"note":e["note"]}),
                )
            }
            Stroke::Paint(_) => self.write_notes(draft, true),
            Stroke::Erase(ids) => {
                // Drawn as gone until the host confirms it.
                self.notes.erased = ids.clone();
                self.delete_notes(ids)
            }
            Stroke::Right => {
                if let ("note", k) = input::split(&p.target) {
                    self.notes.select(k, false, true);
                    self.context = Some((p.x as i32, p.y as i32));
                }
                V::Null
            }
            Stroke::Slice => self.slice(p, brush.last),
            Stroke::Stretch(_) | Stroke::Velocity(_) => self.write_notes(draft, false),
        })
    }
    /// The note a Draw press makes, lengthened by dragging either way.
    fn drawn(&self, p: &Press, x: f64) -> Option<V> {
        let free = self.notes.free;
        let origin = self.cell(self.beat(p.x));
        let (mut start, mut end) = (origin, origin + self.note_length());
        if (x - p.x).abs() > 3. {
            let at = self.beat(x);
            if at < origin {
                start = if free { at } else { self.cell(at) };
                end = origin + self.step;
            } else {
                end = if free {
                    at.max(origin + LEAST)
                } else {
                    self.cell(at) + self.step
                };
            }
        }
        let end = end.min(self.clip_length());
        let (_, k) = input::split(&p.target);
        (end - start > 1e-6).then(|| self.new_note(self.placed(k), start, end - start))
    }
    fn new_note(&self, pitch: i64, beat: f64, length: f64) -> V {
        json!({"type":"note","note":pitch,"velocity":self.notes.velocity.unwrap_or(100),"beat":beat,"lengthBeats":length})
    }
    fn painted(&self, cells: &BTreeMap<i64, i64>, origin: f64, stride: f64) -> Vec<V> {
        let (limit, length) = (self.clip_length(), self.note_length());
        cells
            .iter()
            .filter_map(|(i, pitch)| {
                let start = origin + *i as f64 * stride;
                let length = length.min(limit - start);
                let taken = rows(&self.clip()["midiEvents"]).iter().any(|e| {
                    let beat = n(&e["beat"]);
                    e["type"] == "note"
                        && id(&e["note"]) == *pitch
                        && beat < start + length - 1e-6
                        && beat + n(&e["lengthBeats"]) > start + 1e-6
                });
                (start >= 0. && length > 1e-6 && !taken)
                    .then(|| self.new_note(*pitch, start, length))
            })
            .collect()
    }
    fn notes_at(&self, (x, y): (f64, f64)) -> Vec<i64> {
        if y < self.grid_top() as f64 || x < self.left() as f64 {
            return vec![];
        }
        let pitch = self.row_pitch(y);
        rows(&self.clip()["midiEvents"])
            .iter()
            .filter(|e| {
                let l = self.at(n(&e["beat"]));
                let r = l + (n(&e["lengthBeats"]) * self.zoom).max(3.);
                e["type"] == "note" && id(&e["note"]) == pitch && x >= l && x < r
            })
            .map(|e| id(&e["id"]))
            .collect()
    }
    fn sweep_velocity(
        &self,
        values: &mut BTreeMap<i64, i64>,
        from: (f64, f64),
        (x, y): (f64, f64),
    ) {
        for e in self.chosen_or_all() {
            let at = self.at(n(&e["beat"]));
            if at < from.0.min(x) - 4. || at > from.0.max(x) + 4. {
                continue;
            }
            let t = if (x - from.0).abs() < 1. {
                1.
            } else {
                ((at - from.0) / (x - from.0)).clamp(0., 1.)
            };
            let value = self.expression_value(from.1 + (y - from.1) * t);
            values.insert(id(&e["id"]), value.max(1));
        }
    }
    pub(super) fn stretched(&self, edge: i8, dx: f64) -> Option<(Vec<V>, bool)> {
        let mut events = self.selected_events();
        if events.is_empty() || dx.abs() <= 3. {
            return None;
        }
        let (a, z) = extent(&events);
        let (anchor, held) = if edge > 0 { (a, z) } else { (z, a) };
        let shortest = events
            .iter()
            .map(|e| n(&e["lengthBeats"]))
            .fold(f64::INFINITY, f64::min);
        let raw = held + dx / self.zoom;
        let to = if self.notes.free { raw } else { self.snap(raw) };
        let to = to.clamp(0., self.clip_length().max(z));
        let least = (LEAST / shortest).min(1.);
        scaled(
            &mut events,
            anchor,
            ((to - anchor) / (held - anchor)).max(least),
        );
        Some((events, false))
    }
    /// Where the Slice tool would cut, and the rows it covers.
    pub(super) fn slice_line(&self) -> Option<(f64, i64, i64)> {
        let (p, brush) = (self.press.as_ref()?, self.notes.brush.as_ref()?);
        matches!(brush.stroke, Stroke::Slice).then(|| self.cut_at(p, brush.last))
    }
    fn cut_at(&self, p: &Press, last: (f64, f64)) -> (f64, i64, i64) {
        let (raw, a, z) = (
            self.beat(p.x),
            self.row_pitch(p.y),
            self.row_pitch(last.1.max(self.grid_top() as f64)),
        );
        let snapped = self.snap(raw);
        let (low, high) = (a.min(z), a.max(z));
        // A note shorter than the grid can still be cut where it was clicked.
        let fits = rows(&self.clip()["midiEvents"]).iter().any(|e| {
            let beat = n(&e["beat"]);
            (low..=high).contains(&id(&e["note"]))
                && raw > beat
                && raw < beat + n(&e["lengthBeats"])
                && snapped > beat + 1e-6
                && snapped < beat + n(&e["lengthBeats"]) - 1e-6
        });
        let beat = if fits && !self.notes.free {
            snapped
        } else {
            raw
        };
        (beat, low, high)
    }
    fn slice(&mut self, p: &Press, last: (f64, f64)) -> V {
        let (beat, low, high) = self.cut_at(p, last);
        let (_, k) = input::split(&p.target);
        let group = p.target.starts_with("note") && self.notes.selected.contains(&k);
        let events = rows(&self.clip()["midiEvents"])
            .iter()
            .filter(|e| {
                e["type"] == "note"
                    && ((low..=high).contains(&id(&e["note"]))
                        || group && self.notes.selected.contains(&id(&e["id"])))
            })
            .cloned()
            .collect();
        self.cut(events, |_| vec![beat])
    }
    fn cut(&mut self, events: Vec<V>, cuts: impl Fn(&V) -> Vec<f64>) -> V {
        let (mut heads, mut tails, mut keep) = (vec![], vec![], BTreeSet::new());
        for e in &events {
            let mut parts = pieces(e, &cuts(e)).into_iter();
            if parts.len() > 1 {
                keep.insert(id(&e["id"]));
                heads.extend(parts.next());
                tails.extend(parts);
            }
        }
        if heads.is_empty() {
            self.status = "Nothing to split here.".into();
            return V::Null;
        }
        self.rewrite(BTreeSet::new(), heads, tails, keep)
    }
    /// Remove, change and add notes as one undo step, then select the result.
    fn rewrite(
        &mut self,
        gone: BTreeSet<i64>,
        changed: Vec<V>,
        added: Vec<V>,
        keep: BTreeSet<i64>,
    ) -> V {
        if gone.len() + changed.len() + added.len() > 4096 {
            self.status = "Select at most 4096 notes per edit.".into();
            return V::Null;
        }
        let mut steps = vec![];
        if !gone.is_empty() {
            steps.push(
                json!({"method":"clips.deleteMidiEvents","params":{"clipId":self.clip,"eventIds":gone}}),
            );
        }
        for (list, method) in [
            (changed, "clips.updateMidiEvents"),
            (added, "clips.addMidiEvents"),
        ] {
            if !list.is_empty() {
                steps.push(json!({"method":method,"params":{"clipId":self.clip,"events":list}}));
            }
        }
        self.notes
            .expect(self.clip, find(&self.model["clips"], self.clip), keep);
        op("batch.apply", json!({"steps":steps}))
    }
    pub(super) fn delete_notes(&mut self, ids: BTreeSet<i64>) -> V {
        if ids.is_empty() {
            return V::Null;
        }
        if ids.len() > 4096 {
            self.status = "Select at most 4096 notes per edit.".into();
            return V::Null;
        }
        let request = op(
            "clips.deleteMidiEvents",
            json!({"clipId":self.clip,"eventIds":ids}),
        );
        self.notes.deleted = Some((self.clip, ids, false));
        request
    }
    /// Split, Join, Legato and the two time scales.
    pub(super) fn reshape(&mut self, what: &str, k: i64) -> V {
        self.rebuild = true;
        self.status.clear();
        let mut events = self.chosen_or_all();
        if events.is_empty() {
            self.status = "This clip has no notes yet.".into();
            return V::Null;
        }
        events.sort_by(|a, b| n(&a["beat"]).total_cmp(&n(&b["beat"])));
        match what {
            "chop" if k > 1 => self.cut(events, |e| {
                let (beat, length) = (n(&e["beat"]), n(&e["lengthBeats"]));
                (1..k)
                    .map(|i| beat + length * i as f64 / k as f64)
                    .collect()
            }),
            "chop" => {
                let step = self.step;
                self.cut(events, |e| {
                    let beat = n(&e["beat"]);
                    let first = (beat / step + 1e-6).floor() as i64 + 1;
                    let last = ((beat + n(&e["lengthBeats"])) / step).ceil() as i64;
                    (first..last).map(|i| i as f64 * step).collect()
                })
            }
            "joinnotes" => self.join(events),
            "legatonotes" => {
                let starts: Vec<f64> = events.iter().map(|e| n(&e["beat"])).collect();
                events.retain_mut(|e| {
                    let beat = n(&e["beat"]);
                    let next = starts.iter().find(|s| **s > beat + 1e-6);
                    let length = next.map(|s| s - beat);
                    let changes = length.is_some_and(|l| (l - n(&e["lengthBeats"])).abs() > 1e-6);
                    if changes {
                        e["lengthBeats"] = json!(length);
                    }
                    changes
                });
                self.write_notes(events, false)
            }
            _ => {
                let first = extent(&events).0;
                scaled(
                    &mut events,
                    first,
                    if what == "halfnotes" { 0.5 } else { 2. },
                );
                self.write_notes(events, false)
            }
        }
    }
    /// Notes that touch on one pitch become one. Selected notes also bridge gaps.
    fn join(&mut self, events: Vec<V>) -> V {
        let bridge = !self.notes.selected.is_empty();
        let mut runs: BTreeMap<i64, Vec<(V, bool)>> = BTreeMap::new();
        let mut gone = BTreeSet::new();
        for e in events {
            let run = runs.entry(id(&e["note"])).or_default();
            if let Some((last, grown)) = run.last_mut() {
                let from = n(&last["beat"]);
                let end = from + n(&last["lengthBeats"]);
                if bridge || n(&e["beat"]) <= end + 1e-6 {
                    let to = end.max(n(&e["beat"]) + n(&e["lengthBeats"]));
                    last["lengthBeats"] = json!(to - from);
                    *grown = true;
                    gone.insert(id(&e["id"]));
                    continue;
                }
            }
            run.push((e, false));
        }
        if gone.is_empty() {
            self.status = "Join needs two notes on the same pitch.".into();
            return V::Null;
        }
        let kept = runs.into_values().flatten().filter(|r| r.1).map(|r| r.0);
        let kept: Vec<V> = kept.collect();
        let keep = kept.iter().map(|e| id(&e["id"])).collect();
        self.rewrite(gone, kept, vec![], keep)
    }

    /// Whether a held gesture still means the same thing in the next snapshot.
    pub(super) fn roll_survives(&self, next: &V) -> bool {
        let Some(p) = &self.press else { return false };
        let clip = find(&next["clips"], self.clip);
        let chosen = &next["selection"]["clipId"];
        if self.page != Notes
            || clip.is_null()
            || clip["lengthBeats"] != self.clip()["lengthBeats"]
            || !(chosen.is_null() || id(chosen) == self.clip)
        {
            return false;
        }
        match input::split(&p.target) {
            ("pitch" | "key" | "expression", _) => true,
            ("note" | "value", k) => {
                let held = find(&self.clip()["midiEvents"], k);
                !held.is_null() && held == find(&clip["midiEvents"], k)
            }
            _ => false,
        }
    }

    /// What should be sounding now: a held key, or the note being edited.
    pub(super) fn sounding(&self) -> Vec<(i64, i64)> {
        if self.kit_shown() {
            return self.kit_sounding();
        }
        if self.stone_shown() {
            return self.stone_sounding();
        }
        if self.beat_grid().is_some() {
            return self.beat_sounding();
        }
        if self.page != Notes {
            return vec![];
        }
        let blip = || {
            let (notes, until) = self.notes.heard.blip.as_ref()?;
            (Instant::now() < *until).then(|| notes.clone())
        };
        let Some(p) = &self.press else {
            return blip().unwrap_or_default();
        };
        let heard = |e: &V| vec![(id(&e["note"]).clamp(0, 127), id(&e["velocity"]).max(1))];
        let drawn = || self.notes.draft.as_ref().map(|d| &d.0);
        match self.notes.brush.as_ref().map(|b| (&b.stroke, b.last)) {
            Some((Stroke::Key, (x, y))) => {
                // Further out on the key plays louder.
                let reach = (x / self.left() as f64).clamp(0., 1.);
                vec![(self.row_pitch(y), 50 + (reach * 70.) as i64)]
            }
            _ if self.notes.heard.off => vec![],
            Some((Stroke::Draw, _)) => drawn().and_then(|d| d.first()).map_or(vec![], heard),
            Some((Stroke::Paint(_), (x, _))) => {
                let at = self.beat(x);
                let near = drawn().into_iter().flatten().min_by(|a, b| {
                    let far = |e: &V| (n(&e["beat"]) - at).abs();
                    far(a).total_cmp(&far(b))
                });
                near.map_or(vec![], heard)
            }
            Some(_) => vec![],
            None => match input::split(&p.target) {
                ("note", k) if p.edge == 0 => {
                    let moved = drawn().and_then(|d| d.iter().find(|e| id(&e["id"]) == k));
                    let e = moved.unwrap_or_else(|| find(&self.clip()["midiEvents"], k));
                    if e.is_null() { vec![] } else { heard(e) }
                }
                _ => vec![],
            },
        }
    }
    /// Play these for a moment, after a key press moves notes.
    pub(super) fn blip(&mut self, reply: &V) {
        let notes: Vec<_> = rows(&reply["args"]["events"])
            .iter()
            .take(8)
            .map(|e| (id(&e["note"]), id(&e["velocity"])))
            .collect();
        if !self.notes.heard.off && !notes.is_empty() {
            self.notes.heard.blip = Some((notes, Instant::now() + Duration::from_millis(220)));
        }
    }
    /// Tell the host when the held notes change. It keeps no other state.
    pub(super) fn hear(&mut self, response: &mut V) {
        let now = self.sounding();
        let again = std::mem::take(&mut self.kit.again) && !now.is_empty();
        if now != self.notes.heard.held || again {
            let track = if self.kit_shown() {
                self.kit_track().clone()
            } else if self.stone_shown() {
                self.stone_track().clone()
            } else if let Some(grid) = self.beat_grid() {
                grid["trackId"].clone()
            } else {
                self.clip()["trackId"].clone()
            };
            response["audition"] = json!({"trackId":track,"notes":now,"again":again});
            if self.page == Notes {
                self.rebuild = true;
            }
            self.notes.heard.held = now;
        }
    }
    /// The pointer shape for what is under it.
    pub(super) fn point_shape(&self, x: f64, y: f64) -> &'static str {
        let target = self.target(x, y);
        let (what, k) = input::split(&target);
        match what {
            "key" => "hand",
            "eqGraph" if self.eq.hover.is_some() => "hand",
            "ruler" if self.on_playhead(x, 7.) => "sides",
            "ruler" if self.on_loop_strip(y) => "cross",
            "lane" if self.page == Arrange && self.tool() == 0 && self.on_playhead(x, 4.) => {
                "sides"
            }
            "stretch" | "kitStart" | "kitEnd" => "sides",
            "beatPad" | "bwWave" | "kitPad" | "kitRow" | "kitPlay" | "stoneWall" | "stoneSlab"
            | "stoneWave" | "clipLane" | "clipKeys" | "riffRoll" | "riffTitle" | "shopSound"
            | "shopWave" | "blendSound" | "blendWave" => "hand",
            "clipRoll" => self.score_shape(x),
            "clipRuler" => "sides",
            "heightTrack" | "heightAuto" | "sizeBottom" => "rows",
            "sizeLeft" | "sizeRight" => "sides",
            "pitch" | "note" if self.page == Notes && self.tool() >= 2 => "cross",
            "pitch" if self.page == Notes && self.tool() == 1 => "cross",
            "note" | "clip" | "autoclip" if self.edge(what, k, x) != 0 => "sides",
            _ => "",
        }
    }
    /// Which end of a clip or note `x` would trim, or 0 to move it.
    pub(super) fn edge(&self, what: &str, k: i64, x: f64) -> i8 {
        let (v, start) = match what {
            "autoclip" => (find(&self.model["automationClips"], k), "startBeat"),
            "clip" => (find(&self.model["clips"], k), "startBeat"),
            "note" => (find(&self.clip()["midiEvents"], k), "beat"),
            _ => return 0,
        };
        let l = self.at(n(&v[start]));
        let length = n(&v["lengthBeats"]) * self.zoom;
        let grip = (length * 0.25).min(if what == "note" { 9. } else { 6. });
        if x - l < grip {
            -1
        } else if l + length - x < grip {
            1
        } else {
            0
        }
    }

    pub(super) fn roll_action(&mut self, what: &str, k: i64) -> V {
        self.rebuild = true;
        let below = |a: &Self, name: &str| {
            let r = a
                .doc
                .element_by_id(name)
                .and_then(|n| a.doc.element_rect(n));
            r.map(|r| (r.x as i32, (r.y + r.h) as i32 + 3))
        };
        match what {
            "rollTool" if (0..5).contains(&k) => {
                self.timeline_ui.notes = Some(k as usize);
                self.status.clear();
            }
            "rollGrid" => {
                self.context = below(self, "step");
                self.notes.menu = Some(Menu::Grid);
            }
            "rollSplit" => {
                self.context = below(self, "rollSplit");
                self.notes.menu = Some(Menu::Split);
            }
            "rollEdit" => {
                self.context = below(self, "rollEdit");
                self.notes.menu = Some(Menu::Edit);
            }
            "gridTo" => {
                if let Some(g) = GRIDS.get(k as usize) {
                    self.step = g.0;
                    self.notes.length = None;
                }
            }
            "hearNotes" => self.notes.heard.off = !self.notes.heard.off,
            _ => {}
        }
        V::Null
    }
    pub(super) fn roll_menu(&self, menu: Menu) -> Vec<(String, &'static str)> {
        let own = |list: &[(&str, &'static str)]| -> Vec<(String, &'static str)> {
            list.iter().map(|(k, t)| ((*k).into(), *t)).collect()
        };
        match menu {
            Menu::Grid => GRIDS
                .iter()
                .enumerate()
                .map(|(i, g)| (format!("gridTo{i}"), g.1))
                .collect(),
            Menu::Split => own(&CHOPS),
            Menu::Edit => [own(&CHOPS), own(&EDITS)].concat(),
        }
    }
    pub(super) fn roll_bar(&self, b: &mut PageMarkup) {
        if self.bar_height() == 0 {
            return;
        }
        let (y, end) = (timeline::RULER, self.end());
        b.rect("bar", (0, y, end, BAR));
        let mut x = 8;
        for (i, k) in ORDER.into_iter().enumerate() {
            // A right-drag borrows the eraser.
            let on = k
                == if self.erasing().is_some() {
                    2
                } else {
                    self.tool()
                };
            let (name, shape) = TOOLS[k];
            let ink = if on { "#83f1d9" } else { "soft" };
            b.icon(
                &format!("rollTool{k}"),
                if on { "lit" } else { "tab" },
                (x, y + 4, 32, 24),
                (shape, 15, ink),
                &format!("{name}   /   {}", i + 1),
            );
            x += 34;
        }
        b.rect("nohit divider", (x + 5, y + 7, 1, 18));
        x += 12;
        if end < 700 {
            b.add("rollEdit", "tab", (x, y + 4, 86, 24), "Edit notes", "");
            return;
        }
        b.add("rollSplit", "tab", (x, y + 4, 50, 24), "Split", "");
        x += 52;
        for ((name, title), w) in EDITS.iter().zip([44, 58, 74, 88, 70, 74]) {
            b.add(name, "tab", (x, y + 4, w, 24), title, "");
            x += w + 2;
        }
    }
    /// A brace over the selection. Its ends stretch the notes in time.
    pub(super) fn stretch_brace(&self, b: &mut PageMarkup) {
        if self.notes.selected.len() < 2 {
            return;
        }
        let (left, end) = (self.left(), self.end());
        let shown: Vec<V> = self
            .shown_events()
            .into_iter()
            .filter(|(e, copy)| !copy && self.notes.selected.contains(&id(&e["id"])))
            .map(|(e, _)| e.clone())
            .collect();
        if shown.is_empty() {
            return;
        }
        let (from, to) = extent(&shown);
        let (l, r) = (self.at(from) as i32, self.at(to) as i32);
        let y = self.grid_top() - 9;
        let (a, z) = (l.max(left), r.min(end));
        b.rect("nohit stretchBar", (a, y + 3, z - a, 3));
        for (k, x) in [(0, l), (1, r - 9)] {
            if x >= left - 4 && x + 9 <= end {
                b.add(&format!("stretch{k}"), "stretchGrip", (x, y, 9, 9), "", "");
            }
        }
    }
    /// The keys that are sounding, over the drawn keyboard.
    pub(super) fn lit_keys(&self, b: &mut PageMarkup) {
        let key = self.key_height();
        for (pitch, _) in &self.notes.heard.held {
            let y = self.grid_top() + (self.top - *pitch as i32) * key;
            if y >= self.grid_top() && y + key <= self.bottom() - self.expression_height() {
                let area = (0, y, self.left() - 1, key);
                b.text("nohit pressed", area, &tone(*pitch as i32));
            }
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    fn note(id: i64, beat: f64, length: f64) -> V {
        json!({"type":"note","id":id,"note":60,"velocity":90,"beat":beat,"lengthBeats":length})
    }
    #[test]
    fn pieces_fill_the_note_and_only_the_first_keeps_its_id() {
        let parts = pieces(&note(4, 1., 1.), &[0.5, 1.25, 1.75, 2., 3.]);
        assert_eq!(parts.len(), 3);
        assert_eq!(parts[0]["id"], 4);
        assert!(parts[1..].iter().all(|p| p.get("id").is_none()));
        let total: f64 = parts.iter().map(|p| n(&p["lengthBeats"])).sum();
        assert!((total - 1.).abs() < 1e-9);
        assert_eq!(parts[2]["beat"], 1.75);
    }
    #[test]
    fn scaling_keeps_the_anchor_and_the_proportions() {
        let mut list = [note(1, 2., 0.5), note(2, 3., 1.)];
        scaled(&mut list, 2., 0.5);
        assert_eq!(extent(&list), (2., 3.));
        assert_eq!(list[1]["beat"], 2.5);
        assert_eq!(grid_name(1. / 6.), "1/16 T");
        assert_eq!(grid_name(0.25), "1/16");
    }
}
