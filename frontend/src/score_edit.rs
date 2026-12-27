// SPDX-License-Identifier: GPL-3.0-or-later
//! Writing notes on the clip page of a Monolith: its tools, keyboard, ruler, clipboard and clip.
use super::*;
use score::{Areas, Grab, KEYS};
use std::time::{Duration, Instant};
use view::PageMarkup;

const TINY: f64 = 1e-6;
/// The shortest a note is made without a grid.
const LEAST: f64 = 0.05;

/// Whole bars where they are whole.
fn bars(long: f64, bar: f64) -> String {
    let count = (long / bar * 100.).round() / 100.;
    format!("{count} {}", if count == 1. { "bar" } else { "bars" })
}
impl Workspace {
    /// Another clip starts from the usual view.
    pub(super) fn score_hold(&mut self) {
        if self.score.clip != self.clip {
            self.score.view = None;
            self.score.range = None;
            self.score.clip = self.clip;
        }
    }
    /// A place in the roll in keys, from the bottom of the lowest there is.
    pub(super) fn score_height(&self, y: f64) -> f64 {
        let (low, high) = self.score_range(&self.score_marks());
        let (_, top, _, h) = self.score_areas().roll;
        (high + 1) as f64 - (y - f64::from(top)) / f64::from(h) * (high - low + 1) as f64
    }
    pub(super) fn score_y(&self, height: f64) -> f64 {
        let (low, high) = self.score_range(&self.score_marks());
        let (_, top, _, h) = self.score_areas().roll;
        f64::from(top) + ((high + 1) as f64 - height) / (high - low + 1) as f64 * f64::from(h)
    }
    /// The key level with the pointer, which may be out of view during a drag.
    pub(super) fn score_pitch(&self, y: f64) -> i64 {
        // The top of a row belongs to it, as it does when a note is pressed.
        ((self.score_height(y) - TINY).floor() as i64).clamp(0, 127)
    }
    /// Go up or down the keys.
    pub(super) fn score_scroll(&mut self, by: i64) {
        let (low, high) = self.score_range(&self.score_marks());
        let by = by.clamp(-low, 127 - high);
        self.score.range = Some((low + by, high + by));
        self.rebuild = true;
    }
    /// Show this many keys more or fewer, and keep the one at `y` in place.
    pub(super) fn score_zoom_keys(&mut self, y: f64, more: i64) {
        let (low, high) = self.score_range(&self.score_marks());
        let was = high - low + 1;
        let most = i64::from(self.score_areas().roll.3 / 6)
            .clamp(8, 128)
            .max(was);
        let count = (was + more).clamp(5, most);
        let share = (self.score_height(y) - low as f64) / was as f64;
        let at = self.score_height(y) - share * count as f64;
        let low = (at.round() as i64).clamp(0, 128 - count);
        self.score.range = Some((low, low + count - 1));
        self.rebuild = true;
    }
    /// Scroll as little as brings these keys into view.
    fn score_reveal(&mut self, events: &[V]) {
        self.score_hold();
        let keys = events.iter().map(|e| id(&e["note"]));
        let (low, high) = self.score_range(&self.score_marks());
        if let (Some(a), Some(z)) = (keys.clone().min(), keys.max()) {
            self.score.range = Some((low, high));
            self.score_scroll((z - high).max(0) + (a - low).min(0));
        }
    }
    /// The beat of the clip to play from, on the grid.
    pub(super) fn score_spot(&self, x: f64) -> f64 {
        let ((from, span), long) = (self.score_view(), n(&self.score_clip()["lengthBeats"]));
        let at = self.score_beat(x).clamp(from, from + span);
        self.score_snap(at).clamp(0., long)
    }
    pub(super) fn score_seek(&mut self, beat: f64) -> V {
        let clip = self.score_clip();
        if clip["view"] == "session" {
            self.score.note = "Launch this clip in Session to hear it.".into();
            return V::Null;
        }
        let at = n(&clip["startBeat"]) + beat;
        self.transport["positionBeats"] = json!(at);
        op("transport.seek", json!({"positionBeats":at}))
    }
    /// The start of the grid cell a beat is in.
    fn score_cell(&self, beat: f64) -> f64 {
        let step = self.score_grid().1;
        if step > 0. && !self.notes.free {
            (beat / step + TINY).floor() * step
        } else {
            beat
        }
    }
    /// A note of the picked sound at a point of the roll.
    pub(super) fn score_event(&self, x: f64, y: f64) -> Option<V> {
        let long = n(&self.score_clip()["lengthBeats"]);
        let at = self.score_cell(self.score_beat(x)).max(0.);
        let size = self.notes.length.unwrap_or(match self.score_grid().1 {
            0. => 0.25,
            step => step,
        });
        let size = size.min(long - at);
        (size > TINY).then(|| {
            json!({"type":"note","note":self.score_pitch(y),"velocity":self.score_velocity(),
                "beat":at,"lengthBeats":size})
        })
    }
    /// The velocity that plays the picked sound. Where keys choose the sound it is an even one.
    fn score_velocity(&self) -> i64 {
        let stone = self.stones.list.get(self.stones.pick);
        let note = stone.and_then(|s| s.note).filter(|_| !self.stones.keyed);
        note.map_or(100, |v| v.1)
    }
    /// Drag the new note's end to the pointer.
    pub(super) fn score_stretch(&mut self, x: f64) {
        let long = n(&self.score_clip()["lengthBeats"]);
        let step = match self.score_grid().1 {
            step if step > 0. && !self.notes.free => step,
            _ => 0.,
        };
        let to = self.score_cell(self.score_beat(x)) + step;
        if let Some(e) = self.score.fresh.first_mut() {
            let at = n(&e["beat"]);
            let size = (to - at).max(step.max(LEAST)).min(long - at);
            e["lengthBeats"] = json!(size);
        }
    }
    /// Take out every note between two points of the roll.
    pub(super) fn score_rub(&mut self, from: (f64, f64), to: (f64, f64)) {
        let steps = ((to.0 - from.0).hypot(to.1 - from.1) / 4.).ceil().max(1.);
        for i in 0..=steps as i32 {
            let along = f64::from(i) / steps;
            let (x, y) = (
                from.0 + (to.0 - from.0) * along,
                from.1 + (to.1 - from.1) * along,
            );
            let (l, t, w, h) = self.score_areas().roll;
            let inside = x >= f64::from(l)
                && x < f64::from(l + w)
                && y >= f64::from(t)
                && y < f64::from(t + h);
            if inside && let Some(k) = self.score_hit(x, y) {
                self.score.gone.insert(k);
            }
        }
    }
    /// The right button removes the note under it, and every note it is dragged over.
    pub(super) fn score_erase(&mut self, e: &V) -> Option<V> {
        let (x, y) = (n(&e["x"]), n(&e["y"]));
        let shown = self.score_shown() && self.context.is_none() && self.editing.is_none();
        let target = self.target(x, y);
        if !shown || !matches!(target.as_str(), "clipRoll" | "clipLane") {
            return None;
        }
        self.score_hold();
        self.score.note.clear();
        let gone = self.score_under(x, y);
        self.score.gone.extend(gone);
        self.score.near = None;
        self.rebuild = true;
        if target == "clipRoll" {
            // The keys stay put while notes go.
            let marks = self.score_marks();
            self.score.range = Some(self.score_range(&marks));
        }
        self.press = Some(self.pressed(target, 0, e));
        self.score.grab = Some(Grab::Erase((x, y)));
        Some(V::Null)
    }
    fn score_delete(&mut self) -> V {
        let gone = std::mem::take(&mut self.notes.selected);
        self.score.gone = gone.clone();
        self.rebuild = true;
        self.delete_notes(gone)
    }
    /// What the held key or the note being drawn plays.
    pub(super) fn score_sounding(&self) -> Option<Vec<(i64, i64)>> {
        let velocity = self.score_velocity();
        match self.score.grab.as_ref().filter(|_| self.press.is_some())? {
            Grab::Key(k) => Some(vec![(*k, velocity)]),
            Grab::Draw if !yes(&self.transport["playing"]) => {
                let e = self.score.fresh.first()?;
                Some(vec![(id(&e["note"]), velocity)])
            }
            _ => None,
        }
    }
    pub(super) fn score_shape(&self, x: f64) -> &'static str {
        match self.score.near {
            Some(k) if self.score_edge(k, x) != 0 => "sides",
            Some(_) => "hand",
            None if self.score.picks => "",
            None => "cross",
        }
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
        let (ctrl, alt) = (yes(&e["ctrl"]), yes(&e["alt"]));
        let first = self.notes.selected.first().copied();
        let (many, free) = (yes(&e["shift"]), !ctrl && self.nav.current.is_none());
        let key = key.trim_start_matches("cursor ");
        self.score.note.clear();
        Some(match (key, first) {
            ("a", _) if ctrl => {
                self.notes.selected = self.score_marks().iter().map(|m| m.id).collect();
                self.rebuild = true;
                V::Null
            }
            ("c" | "x", Some(_)) if ctrl => {
                self.notes.clipboard = self.selected_events();
                let count = self.notes.clipboard.len();
                self.score.note = format!("{count} copied. Point where they go and paste.");
                self.rebuild = true;
                if key == "x" {
                    self.score_delete()
                } else {
                    V::Null
                }
            }
            ("v", _) if ctrl => self.score_paste(),
            ("d", _) if ctrl => self.score_double(),
            ("q", _) if free => self.score_quantize(),
            ("1", _) if free => self.score_action("scorePick"),
            ("2", _) if free => self.score_action("scoreDraw"),
            ("escape", Some(_)) => {
                self.notes.selected.clear();
                self.rebuild = true;
                V::Null
            }
            ("delete" | "backspace", Some(_)) => self.score_delete(),
            ("left" | "right", Some(_)) if free && alt => {
                let step = match self.score_grid().1 {
                    0. => 1. / 32.,
                    step => step,
                };
                let by = if key == "left" { -step } else { step };
                let limit = n(&self.score_clip()["lengthBeats"]);
                let events = self.selected_events();
                self.score_change(notes::moved(events, 0, by, |k| k, None, limit))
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
                let reply = self.score_change(events.clone());
                if reply["op"].is_string() {
                    self.score_reveal(&events);
                    self.score_hear(k);
                }
                reply
            }
            _ => return None,
        })
    }
    /// Write changed notes, and draw them so at once.
    fn score_change(&mut self, events: Vec<V>) -> V {
        let list = &self.score_clip()["midiEvents"];
        let new = |e: &V| find(list, id(&e["id"])) != e;
        let events: Vec<V> = events.into_iter().filter(new).collect();
        let reply = self.write_notes(events.clone(), false);
        if reply["op"].is_string() {
            let own = |e: V| (id(&e["id"]), e);
            self.score.draft.extend(events.into_iter().map(own));
        }
        self.rebuild = true;
        reply
    }
    pub(super) fn score_quantize(&mut self) -> V {
        let step = self.score_grid().1;
        if step <= 0. {
            self.score.note = "Choose a grid first.".into();
            return V::Null;
        }
        let limit = n(&self.score_clip()["lengthBeats"]);
        let mut events = self.chosen_or_all();
        for e in &mut events {
            let last = (limit - n(&e["lengthBeats"])).max(0.);
            let at = (n(&e["beat"]) / step).round() * step;
            // A note that is on it but for rounding is left alone.
            if (at - n(&e["beat"])).abs() > TINY {
                e["beat"] = json!(at.min(last));
            }
        }
        let reply = self.score_change(events);
        if reply.is_null() {
            self.score.note = "Every note is on the grid.".into();
        }
        reply
    }
    /// Paste at the pointer when it is over the roll, or else at the playhead.
    fn score_paste(&mut self) -> V {
        let mut events = self.notes.clipboard.clone();
        if events.is_empty() {
            self.score.note = "Nothing is copied yet.".into();
            self.rebuild = true;
            return V::Null;
        }
        let long = n(&self.score_clip()["lengthBeats"]);
        let (first, end) = ends(&events);
        let (x, y) = (f64::from(self.nav.mouse.0), f64::from(self.nav.mouse.1));
        let at = if self.target(x, y) == "clipRoll" {
            self.score_beat(x)
        } else {
            let now = n(&self.transport["positionBeats"]) - n(&self.score_clip()["startBeat"]);
            if (0. ..long).contains(&now) { now } else { 0. }
        };
        // Notes keep their distance from the grid.
        let lead = first - self.score_cell(first);
        let mut by = self.score_cell(at) + lead - first;
        if by.abs() < TINY && self.score_has(&events) {
            by = self.score_stride(first, end);
        }
        for e in &mut events {
            e["beat"] = json!((n(&e["beat"]) + by).max(0.));
        }
        self.score_put(events, 0.)
    }
    /// Whether the clip already holds these very notes.
    fn score_has(&self, events: &[V]) -> bool {
        let list = rows(&self.score_clip()["midiEvents"]);
        let same =
            |a: &V, b: &V| a["note"] == b["note"] && (n(&a["beat"]) - n(&b["beat"])).abs() < TINY;
        events.iter().all(|e| list.iter().any(|v| same(e, v)))
    }
    /// How far on a copy goes: whole beats once it is longer than one, so that it stays in time.
    fn score_stride(&self, first: f64, end: f64) -> f64 {
        let span = end - first;
        let unit = match self.score_grid().1 {
            _ if span > 1. + TINY => 1.,
            0. => return span,
            step => step,
        };
        (span / unit - TINY).ceil().max(1.) * unit
    }
    /// The selected notes again right after, or the whole clip when none are.
    fn score_double(&mut self) -> V {
        let few = !self.notes.selected.is_empty();
        let mut events = self.chosen_or_all();
        if events.is_empty() {
            return V::Null;
        }
        let (first, end) = ends(&events);
        let long = n(&self.score_clip()["lengthBeats"]);
        let (by, least) = if few {
            (self.score_stride(first, end), 0.)
        } else {
            (long, long * 2.)
        };
        for e in &mut events {
            e["beat"] = json!(n(&e["beat"]) + by);
        }
        self.score_put(events, least)
    }
    /// Add notes, in a longer clip if they need one or `least` asks for it.
    fn score_put(&mut self, mut events: Vec<V>, least: f64) -> V {
        self.rebuild = true;
        let (long, room) = (n(&self.score_clip()["lengthBeats"]), self.score_room());
        let end = ends(&events).1.max(least);
        if end > room + TINY {
            self.score.note = "The next clip is in the way.".into();
            return V::Null;
        }
        self.score_reveal(&events);
        self.score.fresh = events.clone();
        if end <= long + TINY {
            let reply = self.write_notes(events, true);
            if reply.is_null() {
                self.score.fresh.clear();
            }
            return reply;
        }
        if events.len() > 4096 {
            self.score.fresh.clear();
            self.score.note = "Select at most 4096 notes.".into();
            return V::Null;
        }
        for e in events.iter_mut().filter_map(V::as_object_mut) {
            e.remove("id");
        }
        let bar = self.bar();
        let long = ((end / bar - TINY).ceil() * bar).min(room);
        let clip = find(&self.model["clips"], self.clip);
        self.notes.expect(self.clip, clip, Default::default());
        let steps = json!([
            {"method":"clips.resize","params":{"clipId":self.clip,"edge":"end","lengthBeats":long}},
            {"method":"clips.addMidiEvents","params":{"clipId":self.clip,"events":events}},
        ]);
        op("batch.apply", json!({"steps":steps}))
    }
    /// How long the clip can be before it meets the next one.
    fn score_room(&self) -> f64 {
        let clip = self.score_clip();
        let start = n(&clip["startBeat"]);
        if clip["view"] == "session" {
            return f64::INFINITY;
        }
        let own = n(&clip["lengthBeats"]);
        self.score_next(start + TINY)
            .map_or(f64::INFINITY, |v| (v - start).max(own))
    }
    /// Where the first clip of the track at or after a beat starts.
    fn score_next(&self, from: f64) -> Option<f64> {
        let list = self.score_clips().into_iter();
        let starts = list
            .filter(|c| c["view"] != "session" && id(&c["id"]) != self.clip)
            .map(|c| n(&c["startBeat"]));
        starts.filter(|v| *v >= from).min_by(f64::total_cmp)
    }
    /// Make the clip a bar longer or shorter. It never cuts a note or covers another clip.
    pub(super) fn score_resize(&mut self, by: i64) -> V {
        let (bar, clip) = (self.bar(), self.score_clip());
        let long = n(&clip["lengthBeats"]);
        let to = if by > 0 {
            (((long / bar + TINY).floor() + 1.) * bar).min(self.score_room())
        } else {
            ((long / bar - TINY).ceil() - 1.) * bar
        };
        let notes = rows(&clip["midiEvents"]).iter();
        let end = notes
            .filter(|e| e["type"] == "note")
            .map(|e| n(&e["beat"]) + n(&e["lengthBeats"]))
            .fold(0., f64::max);
        self.rebuild = true;
        let why = if by > 0 {
            (to <= long + TINY).then_some("The next clip is in the way.")
        } else if to < bar - TINY {
            Some("One bar is the shortest.")
        } else {
            (to < end - TINY).then_some("There are notes in the last bar.")
        };
        if let Some(why) = why {
            self.score.note = why.into();
            return V::Null;
        }
        self.score.note.clear();
        op(
            "clips.resize",
            json!({"clipId":self.clip,"edge":"end","lengthBeats":to}),
        )
    }
    /// An empty clip of four bars, or as many as there is room for.
    pub(super) fn score_new(&mut self) -> V {
        let bar = self.bar();
        let at = self.free_bar(bar);
        let list = self.score_clips().into_iter();
        let next = list
            .filter(|c| c["view"] != "session")
            .map(|c| n(&c["startBeat"]))
            .filter(|v| *v >= at + bar - TINY)
            .fold(f64::INFINITY, f64::min);
        let long = (4. * bar).min(next - at);
        let track = id(self.stone_track());
        self.score.picks = false;
        op(
            "clips.createMidi",
            json!({"placement":input::place(track, at),"lengthBeats":long}),
        )
    }
    /// Whether the song loops over just this clip.
    fn score_loops(&self) -> bool {
        let (clip, project) = (self.score_clip(), &self.model["project"]);
        let start = n(&clip["startBeat"]);
        let near = |a: f64, b: &V| (a - n(b)).abs() < 1e-3;
        yes(&self.transport["loopEnabled"])
            && near(start, &project["loopStartBeats"])
            && near(start + n(&clip["lengthBeats"]), &project["loopEndBeats"])
    }
    pub(super) fn score_loop(&mut self) -> V {
        let clip = self.score_clip();
        if clip["view"] == "session" {
            self.score.note = "A clip in Session loops by itself.".into();
            return V::Null;
        }
        if self.score_loops() {
            return op("transport.setLoopEnabled", json!({"enabled":false}));
        }
        let start = n(&clip["startBeat"]);
        let end = start + n(&clip["lengthBeats"]);
        self.score.looping = !yes(&self.transport["loopEnabled"]);
        op(
            "project.setLoopRange",
            json!({"startBeat":start,"endBeat":end}),
        )
    }
    /// Notes, a box or a new note held past an edge scroll the roll.
    pub(super) fn score_follow(&mut self) {
        let flat = match &self.score.grab {
            Some(Grab::Notes(held)) => held.edge != 0,
            Some(Grab::Box(..)) => false,
            Some(Grab::Draw) => true,
            _ => return,
        };
        let Some((x, y, _)) = self.nav.drag.filter(|_| self.press.is_some()) else {
            return;
        };
        let recent = |t: Instant| t.elapsed() < Duration::from_millis(60);
        if self.score.rolled.is_some_and(recent) {
            return;
        }
        let (l, t, w, h) = self.score_areas().roll;
        let side = |at: f64, from: i32, long: i32| {
            i64::from(at > f64::from(from + long)) - i64::from(at < f64::from(from))
        };
        let (along, down) = (side(x, l, w), side(y, t, h));
        let before = (self.score.view, self.score.range);
        if down != 0 && !flat {
            self.score_scroll(-down);
        }
        if along != 0 && self.score.view.is_some() {
            let (from, span) = self.score_view();
            self.score.view = Some((from + along as f64 * span / 24., span));
            self.score.view = Some(self.score_view());
        }
        if before != (self.score.view, self.score.range) {
            self.score.rolled = Some(Instant::now());
            self.score_drag(x, y);
        }
    }
    /// The buttons over the roll, in one row or two. The least needed ones go first where there
    /// is no room.
    pub(super) fn draw_tools(&self, b: &mut PageMarkup, a: &Areas, said: &str) {
        let (x, y, w, h) = a.head;
        let clip = self.score_clip();
        let two = a.more.is_some();
        let size = if w < 900 { 10 } else { 11 };
        let look = format!("font-size:{size}px");
        let put = |b: &mut PageMarkup, name: &str, on: bool, area, label: &str| {
            b.add(
                name,
                if on { "forge on" } else { "forge" },
                area,
                label,
                &look,
            );
        };
        put(b, "scorePrev", false, (x, y, 24, h), "<");
        put(b, "scoreNext", false, (x + 27, y, 24, h), ">");
        put(b, "scoreNew", false, (x + 54, y, 42, h), "New");
        let picks = self.score.picks;
        put(b, "scoreDraw", !picks, (x + 106, y, 48, h), "Draw");
        put(b, "scorePick", picks, (x + 156, y, 52, h), "Select");

        let accents = self.score.accents;
        let grid = format!("Grid {}", self.score_grid().0);
        // The higher number is the first to go.
        let tools: Vec<_> = [
            ("scoreGrid", grid.as_str(), false, 74, 0),
            ("scoreSnap", "Quantize", false, 64, 3),
            ("scoreFit", "Fit", false, 34, 1),
            ("scoreLoop", "Loop", self.score_loops(), 44, 4),
            ("scoreKin", "Same family", false, 82, 5),
            ("scoreDeal", "Shuffle sounds", false, 98, 2),
            ("scoreFeel", "Accent the beat", false, 104, 2),
            ("scoreAccents", "Accents", accents, 58, 0),
        ]
        .into_iter()
        .filter(|v| match v.0 {
            "scoreKin" | "scoreDeal" => !accents,
            "scoreFeel" => accents,
            _ => true,
        })
        .collect();
        let title = (w / 9).clamp(60, 150);
        let long = if w >= 700 { 116 } else { 0 };
        let used = 218 + title + long;
        // The line of text keeps enough for a sound's name.
        let room = if two { w } else { w - used - 170 };
        let wide = |last: i32| -> i32 {
            let kept = tools.iter().filter(|v| v.4 <= last);
            kept.map(|v| v.3 + 5).sum()
        };
        let last = (0..=5).rev().find(|k| wide(*k) <= room).unwrap_or(0);
        let mut r = x + w;
        for (name, label, on, wide, rank) in &tools {
            if *rank <= last {
                r -= wide;
                let area = (r, a.more.unwrap_or(y), *wide, h);
                put(b, name, *on, area, label);
                r -= 5;
            }
        }
        let mut l = x + 218;
        b.text("shopHead", (l, y, title, h), s(&clip["name"]));
        l += title + 6;
        if long > 0 {
            let text = bars(n(&clip["lengthBeats"]), self.bar());
            put(b, "scoreLess", false, (l, y, 20, h), "-");
            b.add("", "nohit forgeText", (l + 21, y, 62, h), &text, "");
            put(b, "scoreMore", false, (l + 84, y, 20, h), "+");
            l += long;
        }
        let area = match a.more {
            Some(more) => (x, more, r - x, h),
            None => (l, y, r - l, h),
        };
        b.text("stoneNote", area, said);
    }
    /// The keyboard: each key as tall as its row, with the names there is room for.
    pub(super) fn draw_keys(&self, b: &mut PageMarkup, a: &Areas, (low, high): (i64, i64)) {
        let (_, top, _, h) = a.roll;
        let x = a.head.0;
        let row = f64::from(h) / (high - low + 1) as f64;
        let held = match self.score.grab {
            Some(Grab::Key(k)) => Some(k),
            _ => self.score.over,
        };
        let at = |k: i64| top + (row * (high - k) as f64).round() as i32;
        for key in low..=high {
            let (t, tall) = (at(key), at(key - 1) - at(key));
            let black = matches!(key.rem_euclid(12), 1 | 3 | 6 | 8 | 10);
            let hot = held == Some(key);
            let area = (x, t, KEYS - 4, tall);
            b.rect("nohit scoreKey", area);
            if black {
                b.rect("nohit scoreBlack", (x, t, (KEYS - 4) * 3 / 5, tall));
            }
            if hot {
                b.rect("nohit scoreHeld", area);
            }
            // Every white key where there is room, or else each C.
            let named = hot || key % 12 == 0 && row >= 7. || !black && row >= 14.;
            if named {
                let size = if row < 11. { 8 } else { 10 };
                let look = format!("font-size:{size}px");
                let area = (x, t + tall / 2 - 7, KEYS - 7, 14);
                b.add("", "nohit scoreKeyName", area, &sampler::note(key), &look);
            }
        }
        b.add("clipKeys", "", (x, top, KEYS - 4, h), "", "");
    }
    /// Bar numbers of the song, or of the clip when it is in Session.
    pub(super) fn draw_ruler(&self, b: &mut PageMarkup, a: &Areas) {
        let (l, t, w, h) = a.ruler;
        if h == 0 {
            return;
        }
        b.rect("nohit scoreRuler", a.ruler);
        let (clip, bar) = (self.score_clip(), self.bar());
        let start = match clip["view"] == "session" {
            true => 0.,
            false => n(&clip["startBeat"]),
        };
        let (from, span) = self.score_view();
        let beat = f64::from(w) / span;
        let mut step = if beat >= 44. { 1. } else { bar };
        while step * beat < 34. {
            step *= 2.;
        }
        let mut at = ((start + from) / step - TINY).ceil() * step;
        while at < start + from + span - TINY {
            let x = self.score_x(at - start) as i32;
            let number = (at / bar + TINY).floor();
            let part = at - number * bar;
            let (text, ink) = if part < 1e-3 {
                (format!("{}", number + 1.), "#f2e6d3")
            } else {
                (format!("{}.{}", number + 1., part.round() + 1.), "#8b8178")
            };
            b.rect("nohit scoreTick", (x, t + 3, 1, h - 3));
            let area = (x + 4, t, 40.min(l + w - x - 4), h);
            let look = format!("color:{ink};justify-content:flex-start;font-size:10px");
            b.add("", "nohit forgeText", area, &text, &look);
            at += step;
        }
        b.add("clipRuler", "", a.ruler, "", "");
    }
}
/// The first beat of some notes and the last.
fn ends(events: &[V]) -> (f64, f64) {
    let first = events.iter().map(|e| n(&e["beat"]));
    let last = events.iter().map(|e| n(&e["beat"]) + n(&e["lengthBeats"]));
    (first.fold(f64::INFINITY, f64::min), last.fold(0., f64::max))
}
