// SPDX-License-Identifier: GPL-3.0-or-later
//! Steps on a track with a Drum Grid: one row for each sound, as in a channel rack.
use super::*;
use landing::{Cargo, Land};
use std::{
    collections::BTreeSet,
    time::{Duration, Instant},
};
use view::PageMarkup;

const TOP: i32 = 143;
const ROW: i32 = 34;
const LEFT: i32 = 226;
/// Steps being painted on one row, or cleared from it.
pub(super) struct Stroke {
    pad: i64,
    add: bool,
    cells: BTreeSet<i32>,
}
#[derive(Default)]
pub(super) struct Beats {
    pub stroke: Option<Stroke>,
}
impl Workspace {
    /// The Drum Grid the Steps window edits. A melodic clip keeps its pitch rows.
    pub(super) fn beat_grid(&self) -> Option<V> {
        if self.page != Steps {
            return None;
        }
        self.grid_of(self.track)
    }
    fn beat_track(&self) -> i64 {
        self.beat_grid().map_or(self.track, |g| id(&g["trackId"]))
    }
    /// The selected clip, or else the one this track plays at the playhead.
    fn beat_clip(&self) -> &V {
        let track = self.beat_track();
        let own =
            |c: &&V| c["type"] == "midi" && id(&c["trackId"]) == track && c["view"] != "session";
        let chosen = self.clip();
        if chosen["type"] == "midi" && id(&chosen["trackId"]) == track {
            return chosen;
        }
        let now = n(&self.transport["positionBeats"]);
        let mut clips = rows(&self.model["clips"]).iter().filter(own);
        let first = clips.clone().next();
        clips
            .find(|c| (0.0..n(&c["lengthBeats"])).contains(&(now - n(&c["startBeat"]))))
            .or(first)
            .unwrap_or(&V::Null)
    }
    fn beat_pads(&self) -> Vec<&V> {
        let Some(grid) = self.beat_grid() else {
            return vec![];
        };
        let mut pads: Vec<&V> = rows(&self.model["pads"])
            .iter()
            .filter(|p| p["gridPath"] == grid && yes(&p["populated"]))
            .collect();
        pads.sort_by_key(|p| id(&p["index"]));
        pads
    }
    fn beat_count(&self) -> i32 {
        if self.w - LEFT >= 32 * 25 { 32 } else { 16 }
    }
    fn beat_width(&self) -> i32 {
        ((self.w - LEFT - 14) / self.beat_count()).max(15)
    }
    fn beat_lines(&self) -> usize {
        ((self.h - 31 - TOP) / ROW).max(1) as usize
    }
    fn beat_notes(&self, pad: i64) -> impl Iterator<Item = &V> {
        rows(&self.beat_clip()["midiEvents"])
            .iter()
            .filter(move |e| e["type"] == "note" && id(&e["note"]) == pad + 24)
    }
    /// The hits inside a step, played on the grid or not.
    fn beat_hits(&self, pad: i64, cell: i32) -> Vec<&V> {
        let from = self.start + f64::from(cell) * self.step;
        self.beat_notes(pad)
            .filter(|e| (from - 1e-6..from + self.step - 1e-6).contains(&n(&e["beat"])))
            .collect()
    }
    fn beat_cell(&self, x: f64) -> Option<i32> {
        let cell = ((x - f64::from(LEFT)) / f64::from(self.beat_width())).floor() as i32;
        (0..self.beat_count()).contains(&cell).then_some(cell)
    }
    fn beat_hear(&mut self, pad: i64) {
        if !yes(&self.transport["playing"]) && !self.notes.heard.off {
            let until = Instant::now() + Duration::from_millis(350);
            self.notes.heard.blip = Some((vec![(pad + 24, 100)], until));
            self.kit.again = true;
        }
    }
    pub(super) fn beat_sounding(&self) -> Vec<(i64, i64)> {
        if let Some(("beatPad", pad)) = self.press.as_ref().map(|p| input::split(&p.target)) {
            return vec![(pad + 24, 100)];
        }
        match &self.notes.heard.blip {
            Some((notes, until)) if Instant::now() < *until => notes.clone(),
            _ => vec![],
        }
    }
    pub(super) fn beat_down(&mut self, x: f64, erase: bool) {
        let Some(target) = self.press.as_ref().map(|p| p.target.clone()) else {
            return;
        };
        match input::split(&target) {
            ("beatPad", _) => {
                self.notes.heard.blip = None;
                self.kit.again = true;
            }
            ("beatStep", pad) => {
                let Some(cell) = self.beat_cell(x) else {
                    return;
                };
                let add = !erase && self.beat_hits(pad, cell).is_empty();
                if add {
                    self.beat_hear(pad);
                }
                self.beats.stroke = Some(Stroke {
                    pad,
                    add,
                    cells: BTreeSet::from([cell]),
                });
                self.rebuild = true;
            }
            _ => {}
        }
    }
    pub(super) fn beat_drag(&mut self, x: f64) -> bool {
        let cell = self.beat_cell(x).filter(|_| self.press.is_some());
        let Some(stroke) = self.beats.stroke.as_mut() else {
            return false;
        };
        if let Some(cell) = cell {
            // A fast drag passes over steps without stopping on them.
            let near = stroke
                .cells
                .iter()
                .copied()
                .min_by_key(|c| (c - cell).abs());
            let near = near.unwrap_or(cell);
            for c in near.min(cell)..=near.max(cell) {
                self.rebuild |= stroke.cells.insert(c);
            }
        }
        true
    }
    /// How long a hit rings: its whole sound, unless the same sound comes again first.
    fn beat_length(&self, pad: i64, beat: f64, next: f64) -> f64 {
        let sample = self
            .beat_pads()
            .iter()
            .find(|p| id(&p["index"]) == pad)
            .map_or(0., |p| n(&p["sample"]["seconds"]));
        let tempo = self.model["project"]["tempo"].as_f64().unwrap_or(120.);
        (sample * tempo / 60.)
            .clamp(self.step, 16.)
            .min(next - beat)
            .max(0.01)
    }
    /// Write the stroke. It stays drawn until the song shows it.
    pub(super) fn beat_up(&mut self) -> V {
        let Some(stroke) = self.beats.stroke.take() else {
            return V::Null;
        };
        self.rebuild = true;
        let reply = self.beat_write(&stroke);
        self.beats.stroke = (!reply.is_null()).then_some(stroke);
        reply
    }
    fn beat_write(&self, stroke: &Stroke) -> V {
        let (pad, add, cells) = (stroke.pad, stroke.add, &stroke.cells);
        let clip = self.beat_clip();
        let key = id(&clip["id"]);
        if !add {
            let ids: Vec<&V> = cells
                .iter()
                .flat_map(|c| self.beat_hits(pad, *c))
                .map(|e| &e["id"])
                .collect();
            if ids.is_empty() {
                return V::Null;
            }
            return op(
                "clips.deleteMidiEvents",
                json!({"clipId":key,"eventIds":ids}),
            );
        }
        let bar = self.bar();
        let end = if clip.is_null() {
            bar * (f64::from(self.beat_count()) * self.step / bar)
                .ceil()
                .max(1.)
        } else {
            n(&clip["lengthBeats"])
        };
        let fresh: Vec<f64> = cells
            .iter()
            .filter(|c| self.beat_hits(pad, **c).is_empty())
            .map(|c| self.start + f64::from(*c) * self.step)
            .filter(|b| *b < end - 1e-6)
            .collect();
        let old: Vec<&V> = self.beat_notes(pad).collect();
        let next = |beat: f64| {
            let after = |b: &f64| *b > beat + 1e-6;
            old.iter()
                .map(|e| n(&e["beat"]))
                .chain(fresh.iter().copied())
                .filter(after)
                .fold(end, f64::min)
        };
        let events: Vec<V> = fresh
            .iter()
            .map(|&beat| json!({"type":"note","note":pad+24,"velocity":100,"beat":beat,"lengthBeats":self.beat_length(pad, beat, next(beat))}))
            .collect();
        if events.is_empty() {
            return V::Null;
        }
        // A hit that still rang here stops where the new one starts.
        let cut: Vec<V> = old
            .iter()
            .filter_map(|e| {
                let (beat, limit) = (n(&e["beat"]), next(n(&e["beat"])));
                (beat + n(&e["lengthBeats"]) > limit + 1e-6 && fresh.contains(&limit)).then(|| {
                    let mut e = (*e).clone();
                    e["lengthBeats"] = json!(limit - beat);
                    e
                })
            })
            .collect();
        let step = |method: &str, params: V| json!({"method":method,"params":params});
        if clip.is_null() {
            let made = json!({"$ref":"0.id"});
            let at = self.playhead_bar();
            return landing::steps(
                "Add Beat",
                vec![
                    step(
                        "clips.createMidi",
                        json!({"lengthBeats":end,"placement":input::place(self.beat_track(), at)}),
                    ),
                    step(
                        "clips.addMidiEvents",
                        json!({"clipId":made,"events":events}),
                    ),
                    step(
                        "selection.set",
                        json!({"trackId":null,"clipId":made,"clipIds":[made],"automationLaneId":null,"automationClipId":null,"noteClipId":null,"noteIndices":[]}),
                    ),
                ],
            );
        }
        let write = json!({"clipId":key,"events":events});
        if cut.is_empty() {
            return op("clips.addMidiEvents", write);
        }
        landing::steps(
            "Add Steps",
            vec![
                step("clips.updateMidiEvents", json!({"clipId":key,"events":cut})),
                step("clips.addMidiEvents", write),
            ],
        )
    }
    pub(super) fn beat_wheel(&mut self, e: &V) -> Option<V> {
        let grid = self.beat_grid()?;
        if yes(&e["ctrl"]) || yes(&e["alt"]) {
            return None;
        }
        let (x, y) = (n(&e["x"]), n(&e["y"]));
        let name = self.target(x, y);
        let by = self.wheel_steps(e);
        self.rebuild = true;
        if let ("beatLevel", pad) = input::split(&name) {
            let now = self
                .beat_pads()
                .iter()
                .find(|p| id(&p["index"]) == pad)
                .map_or(0., |p| n(&p["levelDb"]));
            let level = (now + by as f64).clamp(-60., 6.);
            if by == 0 || level == now {
                return Some(V::Null);
            }
            return Some(op(
                "pads.update",
                json!({"gridPath":grid,"padIndex":pad,"levelDb":level}),
            ));
        }
        if let ("beatStep", pad) = input::split(&name)
            && !yes(&e["shift"])
            && let Some(cell) = self.beat_cell(x)
            && let Some(hit) = self.beat_hits(pad, cell).first().map(|e| id(&e["id"]))
        {
            let clip = id(&self.beat_clip()["id"]);
            return Some(self.turn_velocity(clip, hit, by * 5));
        }
        if yes(&e["shift"]) || n(&e["dx"]) != 0. {
            self.beat_page(-by);
        } else {
            let most = (self.beat_pads().len() + 1).saturating_sub(self.beat_lines());
            self.scroll = (self.scroll - by as i32).clamp(0, most as i32);
        }
        Some(V::Null)
    }
    fn beat_page(&mut self, by: i64) {
        let wide = f64::from(self.beat_count()) * self.step;
        let end = n(&self.beat_clip()["lengthBeats"]);
        let next = self.start + by as f64 * wide;
        if next < end - 1e-6 {
            self.start = next.max(0.);
        }
        self.rebuild = true;
    }
    pub(super) fn beat_action(&mut self, what: &str, k: i64) -> V {
        self.rebuild = true;
        let Some(grid) = self.beat_grid() else {
            return if what == "beatNew" {
                self.on_new_kit(&[])
            } else {
                V::Null
            };
        };
        let clip = self.beat_clip();
        let (key, length) = (id(&clip["id"]), n(&clip["lengthBeats"]));
        let pad = |k: i64| {
            rows(&self.model["pads"])
                .iter()
                .find(|p| p["gridPath"] == grid && id(&p["index"]) == k)
        };
        match what {
            "beatPrev" => self.beat_page(-1),
            "beatNext" => self.beat_page(1),
            "beatMute" | "beatSolo" => {
                let field = if what == "beatMute" { "muted" } else { "solo" };
                let on = pad(k).is_some_and(|p| yes(&p[field]));
                return op(
                    "pads.update",
                    json!({"gridPath":grid,"padIndex":k,(field):!on}),
                );
            }
            "beatPad" if self.nav.clicks >= 2 => {
                let part = pad(k).map_or(-1, |p| id(&p["channelTrackId"]));
                if part >= 0 && self.lane_pad(part).is_some() {
                    return self.action(&format!("kitLane{part}"));
                }
                let found = rows(&self.model["devices"])
                    .iter()
                    .position(|d| d["devicePath"] == grid);
                if let Some(i) = found {
                    return self.action(&format!("slotPads{i}"));
                }
            }
            "beatAdd" => {
                self.board.forward.push("samples".into());
            }
            "beatMore" | "beatLess" if key >= 0 => {
                let bar = self.bar();
                let next = length + if what == "beatMore" { bar } else { -bar };
                if next > 0. {
                    return op(
                        "clips.resize",
                        json!({"clipId":key,"edge":"end","lengthBeats":next}),
                    );
                }
            }
            "beatDouble" if key >= 0 => {
                let copies: Vec<V> = rows(&clip["midiEvents"])
                    .iter()
                    .filter(|e| n(&e["beat"]) < length)
                    .map(|e| {
                        let mut e = e.clone();
                        e["beat"] = json!(n(&e["beat"]) + length);
                        if let Some(e) = e.as_object_mut() {
                            e.remove("id");
                            e.remove("keyswitch");
                        }
                        e
                    })
                    .collect();
                let mut list = vec![
                    json!({"method":"clips.resize","params":{"clipId":key,"edge":"end","lengthBeats":length*2.}}),
                ];
                if !copies.is_empty() {
                    list.push(json!({"method":"clips.addMidiEvents","params":{"clipId":key,"events":copies}}));
                }
                return landing::steps("Double Pattern", list);
            }
            _ => {}
        }
        V::Null
    }
    pub(super) fn beat_land(&self, x: f64, y: f64, cargo: &Cargo) -> Option<Land> {
        let body = (0, 96, self.w, (self.h - 127).max(1));
        let Cargo::Files(files) = cargo else {
            let (note, action) = self.onto_track(self.track, cargo);
            return Some(Land {
                tint: body,
                note,
                action,
            });
        };
        let Some(grid) = self.beat_grid() else {
            return Some(Land {
                tint: body,
                note: "New drum track".into(),
                action: self.on_new_kit(files),
            });
        };
        let pads = self.beat_pads();
        let row = (y as i32 - TOP).div_euclid(ROW) + self.scroll;
        let over = (x >= 0. && y as i32 >= TOP && row >= 0 && files.len() == 1)
            .then(|| pads.get(row as usize))
            .flatten();
        if let Some(pad) = over {
            return Some(Land {
                tint: (8, TOP + (row - self.scroll) * ROW, self.w - 16, ROW - 2),
                note: format!("Swap the sound of {}", self.beat_name(pad)),
                action: self.on_pads(&grid, files, Some(id(&pad["index"]))),
            });
        }
        let last = (pads.len() as i32 - self.scroll).clamp(0, self.beat_lines() as i32 - 1);
        let (note, action) = self.onto_track(self.track, cargo);
        Some(Land {
            tint: (8, TOP + last * ROW, self.w - 16, ROW - 2),
            note,
            action,
        })
    }
    fn beat_name(&self, pad: &V) -> String {
        let (name, file) = (s(&pad["name"]), s(&pad["sample"]["file"]));
        if name.is_empty() {
            landing::stem(file)
        } else {
            name
        }
        .to_owned()
    }
    /// The step the song is on, for the marker over the grid.
    pub(super) fn beat_now(&self) -> String {
        let hidden = "display:none".to_owned();
        let clip = self.beat_clip();
        if !yes(&self.transport["playing"]) || clip.is_null() {
            return hidden;
        }
        let mut at = n(&self.transport["positionBeats"]) - n(&clip["startBeat"]);
        if !(0.0..n(&clip["lengthBeats"])).contains(&at) {
            return hidden;
        }
        let period = n(&clip["periodBeats"]);
        if period > 0. {
            at = at.rem_euclid(period);
        }
        let cell = ((at - self.start) / self.step + 1e-6).floor();
        if !(0.0..f64::from(self.beat_count())).contains(&cell) {
            return hidden;
        }
        let w = self.beat_width();
        format!(
            "left:{}px;top:{}px;width:{}px;height:3px",
            LEFT + cell as i32 * w,
            TOP - 5,
            w - 3
        )
    }
    pub(super) fn draw_beats(&self, b: &mut PageMarkup) {
        let (count, width) = (self.beat_count(), self.beat_width());
        let clip = self.beat_clip();
        let end = n(&clip["lengthBeats"]);
        let bar = self.bar();
        for (name, x, shape, label) in [
            ("beatPrev", 14, icons::LEFT, "Earlier steps"),
            ("beatNext", 101, icons::RIGHT, "Later steps"),
        ] {
            b.icon(
                name,
                "control",
                (x, 105, 30, 27),
                (shape, 13, "soft"),
                label,
            );
        }
        b.button(
            "step",
            (48, 105, 49, 27),
            &format!("1/{}", (4. / self.step) as i32),
            false,
        );
        if !clip.is_null() {
            b.button("beatDouble", (137, 105, 62, 27), "Double", false);
            b.hint("beatDouble", "Repeat the pattern and double its length");
        }
        for i in 0..count {
            let beat = self.start + f64::from(i) * self.step;
            if (beat.fract()).abs() > 1e-6 || (!clip.is_null() && beat >= end) {
                continue;
            }
            let whole = (beat / bar).fract().abs() < 1e-6;
            let text = format!(
                "{}.{}",
                (beat / bar + 1e-6).floor() as i64 + 1,
                (beat % bar) as i64 + 1
            );
            b.text(
                if whole { "stepBeat whole" } else { "stepBeat" },
                (LEFT + i * width, 106, (4 * width).min(44), 26),
                &text,
            );
        }
        let pads = self.beat_pads();
        let top = self.scroll.clamp(0, pads.len() as i32);
        let lines = self.beat_lines();
        let beats_to_step = (1. / self.step).round().max(1.) as i32;
        for (j, pad) in pads.iter().skip(top as usize).take(lines).enumerate() {
            let k = id(&pad["index"]);
            let y = TOP + j as i32 * ROW;
            let quiet = yes(&pad["muted"]);
            b.add(
                &format!("beatPad{k}"),
                if quiet { "beatName off" } else { "beatName" },
                (10, y, 134, ROW - 4),
                &self.beat_name(pad),
                "",
            );
            b.add(
                &format!("beatMute{k}"),
                if quiet { "mapKey muted" } else { "mapKey" },
                (148, y + 4, 20, ROW - 12),
                "M",
                "",
            );
            b.add(
                &format!("beatLevel{k}"),
                "mapKey",
                (172, y + 4, 46, ROW - 12),
                &format!("{:+.0} dB", n(&pad["levelDb"])),
                "",
            );
            b.hint(
                &format!("beatLevel{k}"),
                "Level. Turn the wheel to change it",
            );
            let held = self.beats.stroke.as_ref().filter(|s| s.pad == k);
            for i in 0..count {
                let beat = self.start + f64::from(i) * self.step;
                if !clip.is_null() && beat >= end - 1e-6 {
                    break;
                }
                let hits = self.beat_hits(k, i);
                let painted = held.is_some_and(|s| s.cells.contains(&i));
                let on = if painted {
                    held.is_some_and(|s| s.add)
                } else {
                    !hits.is_empty()
                };
                let class = match (on, i / beats_to_step % 2 == 0) {
                    (true, _) => "beatCell on",
                    (_, true) => "beatCell strong",
                    _ => "beatCell",
                };
                let area = (LEFT + i * width, y, width - 3, ROW - 4);
                b.add(&format!("beatStep{k}_{i}"), class, area, "", "");
                if on {
                    let velocity = hits.first().map_or(100, |e| {
                        let shown = self.dose_of(id(&clip["id"]), e, velocity::Dose::Velocity);
                        shown.clamp(1, 127)
                    });
                    let tall = ((ROW - 8) * velocity as i32 / 127).max(3);
                    b.rect(
                        "beatFill nohit",
                        (area.0 + 2, y + ROW - 6 - tall, area.2 - 4, tall),
                    );
                }
            }
        }
        let j = pads.len() as i32 - top;
        if j < lines as i32 {
            let y = TOP + j * ROW;
            b.adder("beatAdd", (10, y, 134, ROW - 4), "+ Add sound");
            b.text(
                "muted",
                (LEFT, y, self.w - LEFT - 10, ROW - 4),
                "Drop a sound here for a new row, or on a row to swap it.",
            );
        }
        b.add("beatNow", "beatNow nohit", (0, 0, 1, 1), "", "display:none");
    }
    /// Steps with nothing to edit yet.
    pub(super) fn draw_beat_start(&self, b: &mut PageMarkup) {
        let (x, y) = ((self.w / 2 - 170).max(14), (self.h / 2 - 50).max(120));
        b.text(
            "title",
            (x, y, 340, 30),
            "Drop drum sounds here to start a beat.",
        );
        b.text(
            "muted",
            (x, y + 28, 340, 22),
            "Or select a MIDI clip in Arrange to edit its notes as steps.",
        );
        b.button("beatNew", (x, y + 58, 150, 32), "New drum track", true);
    }
}
