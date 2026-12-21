// SPDX-License-Identifier: GPL-3.0-or-later
use super::*;
use view::{GRID, KEY, LANE, TRACK};
fn split(t: &str) -> (&str, i64) {
    let i = t.find(|c: char| c.is_ascii_digit()).unwrap_or(t.len());
    (
        &t[..i],
        t[i..].split('_').next().unwrap_or("").parse().unwrap_or(-1),
    )
}
fn place(t: i64, b: f64) -> V {
    json!({"view":"arrangement","trackId":t,"startBeat":b})
}
fn select(track: Option<i64>, clip: Option<i64>) -> V {
    op(
        "selection.set",
        json!({"trackId":track,"clipId":clip,"clipIds":clip.into_iter().collect::<Vec<_>>(),"automationLaneId":null,"automationClipId":null,"noteClipId":null,"noteIndices":[]}),
    )
}
impl Workspace {
    pub(super) fn switch(&mut self, page: Page) {
        self.context = None;
        self.page = page;
        self.rebuild = true;
        self.scroll = 0;
        self.side_scroll = 0;
        self.start = 0.;
        self.press = None;
        self.editing = None;
        self.status.clear();
        if matches!(page, Notes | Steps) {
            self.zoom = self.zoom.max(24.);
            let events = rows(&self.clip()["midiEvents"]);
            if let Some(e) = events.iter().find(|e| e["type"] == "note") {
                let beat = n(&e["beat"]);
                self.top = (id(&e["note"]) as i32
                    + (self.h - GRID - self.expression_height()) / KEY / 2)
                    .min(127);
                self.start = (beat - self.bar()).floor().max(0.);
            }
        }
        if page == Devices {
            self.scroll = rows(&self.model["tracks"])
                .iter()
                .position(|v| id(&v["id"]) == self.track)
                .unwrap_or(0) as i32;
        }
    }
    fn zoom_at(&mut self, x: f64, f: f64) {
        let before = self.beat(x);
        self.zoom = (self.zoom * f).clamp(2., 512.);
        self.start = (before - (x - self.left() as f64) / self.zoom).max(0.);
        self.rebuild = true;
    }
    pub(super) fn endpoints(&self) -> Vec<(usize, &V)> {
        let media = if matches!(self.route_field, 2 | 3) {
            "midi"
        } else {
            "audio"
        };
        let direction = if matches!(self.route_field, 0 | 2) {
            "input"
        } else {
            "output"
        };
        rows(&self.route["endpoints"])
            .iter()
            .enumerate()
            .filter(|(_, v)| {
                v["media"] == media
                    && v["direction"] == direction
                    && yes(&v["available"])
                    && v["trackId"] != self.route["current"]["trackId"]
                    && (self.route_field != 4 || v["kind"] == "track")
            })
            .collect()
    }
    fn wheel(&mut self, e: &V) {
        let (x, dx, dy) = (n(&e["x"]), n(&e["dx"]), n(&e["dy"]));
        let step = |v: f64| {
            if v == 0. {
                0
            } else {
                (-v.signum() * ((v.abs() * 5.).ceil().max(1.))) as i32
            }
        };
        if !self.route.is_null() {
            self.route_scroll = (self.route_scroll as i32 + step(dy))
                .clamp(0, self.endpoints().len().saturating_sub(1) as i32)
                as usize;
            self.rebuild = true;
            return;
        }
        let side = x > (self.w * 44 / 100).max(346) as f64;
        let tracks = rows(&self.model["tracks"]).len() as i32;
        let shift = yes(&e["shift"]);
        match self.page {
            Devices if side => {
                self.side_scroll = (self.side_scroll + step(dy)).clamp(
                    0,
                    (rows(&self.catalog).len().max(rows(&self.params).len()) as i32 - 1).max(0),
                )
            }
            Session if !shift && dx == 0. => {
                self.side_scroll = (self.side_scroll + step(dy)).clamp(
                    0,
                    (rows(&self.model["session"]["scenes"]).len() as i32 - 1).max(0),
                )
            }
            Steps if shift || dx != 0. => {
                self.start = (self.start
                    + step(if dx == 0. { dy } else { dx }) as f64 * self.step * 16.)
                    .clamp(0., (n(&self.clip()["lengthBeats"]) - self.step).max(0.));
            }
            Steps => self.top = (self.top - step(dy)).clamp(0, 127),
            Project => return,
            Mix | Devices | Session => {
                let count = tracks
                    + if self.page == Devices {
                        rows(&self.model["devices"])
                            .iter()
                            .filter(|d| d["trackId"] == self.track)
                            .count() as i32
                    } else {
                        0
                    };
                self.scroll = (self.scroll + step(if dx != 0. { dx } else { dy }))
                    .clamp(0, (count - 1).max(0));
            }
            _ if yes(&e["ctrl"]) => self.zoom_at(x.max(self.left() as f64), 2f64.powf(dy * 1.5)),
            _ if shift || dx != 0. => {
                self.start =
                    (self.start - 500. * (if dx != 0. { dx } else { dy }) / self.zoom).max(0.)
            }
            Notes => {
                self.top = (self.top - step(dy) * 2).clamp(
                    ((self.h - GRID - 31 - self.expression_height()) / KEY).clamp(0, 127),
                    127,
                )
            }
            _ => {
                let count = if self.page == Automation {
                    rows(&self.model["lanes"]).len() as i32
                } else {
                    tracks
                };
                self.scroll = (self.scroll + step(dy)).clamp(0, (count - 1).max(0));
            }
        }
        self.rebuild = true;
    }
    pub(super) fn matches(&self) -> Vec<(usize, &V)> {
        let q = self.query.to_lowercase();
        rows(&self.menu)
            .iter()
            .enumerate()
            .filter(|(_, v)| {
                format!("{} {}", s(&v["group"]), s(&v["title"]))
                    .to_lowercase()
                    .contains(&q)
            })
            .collect()
    }
    fn key(&mut self, e: &V) -> V {
        let key = s(&e["key"]).to_lowercase();
        if key == "escape" {
            if self.page == Notes
                && self.editing.is_none()
                && self.context.is_none()
                && self.press.is_none()
            {
                self.notes.reset();
            }
            self.route = V::Null;
            self.press = None;
            self.context = None;
            self.editing = None;
            self.rebuild = true;
            return V::Null;
        }
        if self.context.is_some() || !self.route.is_null() {
            return V::Null;
        }
        if self.editing.is_some() {
            if yes(&e["ctrl"]) && key == "v" {
                return op("workspace.paste", json!({}));
            }
            self.rebuild = true;
            if self.editing.as_deref() == Some("Commands") {
                match key.as_str() {
                    "up" | "cursor up" => {
                        self.choice = self.choice.saturating_sub(1);
                        return V::Null;
                    }
                    "down" | "cursor down" => {
                        self.choice = (self.choice + 1).min(self.matches().len().saturating_sub(1));
                        return V::Null;
                    }
                    "return" => {
                        if let Some((i, _)) = self.matches().get(self.choice) {
                            return self.action(&format!("invoke{i}"));
                        }
                        return V::Null;
                    }
                    _ => self.choice = 0,
                }
            }
            match key.as_str() {
                "return" => return self.action("accept"),
                "backspace" => {
                    self.query.pop();
                }
                _ => {
                    if self.query.len() < 256 && !yes(&e["ctrl"]) {
                        self.query
                            .extend(s(&e["text"]).chars().filter(|c| !c.is_control()));
                    }
                }
            }
            return V::Null;
        }
        if yes(&e["ctrl"]) {
            return match key.as_str() {
                "a" if self.page == Notes => self.note_action("allnotes"),
                "c" if self.page == Notes => self.note_action("copynotes"),
                "x" if self.page == Notes => self.note_action("cutnotes"),
                "v" if self.page == Notes => self.note_action("pastenotes"),
                "d" if self.page == Notes => self.note_action("duplicatenotes"),
                "k" => self.action("menu"),
                "s" => cmd(if yes(&e["shift"]) { 4 } else { 3 }),
                "o" => cmd(2),
                "n" => cmd(1),
                "z" => cmd(if yes(&e["shift"]) { 0x1001 } else { 0x1000 }),
                "y" => cmd(0x1001),
                "a" if self.page == Arrange => self.select_clips(
                    rows(&self.model["clips"])
                        .iter()
                        .filter(|c| c["view"] != "session")
                        .map(|c| id(&c["id"]))
                        .collect(),
                ),
                "j" if self.page == Arrange && self.group.len() > 1 => {
                    self.edit_group("join", 0., 0)
                }
                "d" if self.page == Arrange => self.action("duplicate"),
                "e" if self.page == Arrange => self.action("split"),
                _ => V::Null,
            };
        }
        match key.as_str() {
            "spacebar" | "space" => self.action("play"),
            "home" => self.action("home"),
            "f1" => self.action("page1"),
            "f2" => self.action("page0"),
            "f3" => self.action("page2"),
            "f6" => self.action("page7"),
            "f7" => self.action("notes"),
            "f8" => {
                self.switch(Devices);
                self.action("browse")
            }
            "f10" => self.action("chain"),
            "f11" => cmd(0x4010),
            "m" if self.track >= 0 => self.action(&format!("mute{}", self.track)),
            "s" if self.track >= 0 && yes(&e["shift"]) => {
                self.action(&format!("solo{}", self.track))
            }
            "c" => cmd(0x200d),
            "0" if self.clip >= 0 => self.action("toggleclip"),
            "a" => self.action("page4"),
            "h" | "+" | "=" => self.action("plus"),
            "g" | "-" => self.action("minus"),
            "q" if self.clip >= 0 => self.action("quantize"),
            "delete" | "backspace" if self.page == Notes => self.note_action("deletenote"),
            "up" | "cursor up" | "down" | "cursor down" | "left" | "cursor left" | "right"
            | "cursor right"
                if self.page == Notes && !self.notes.selected.is_empty() =>
            {
                self.rebuild = true;
                let amount = if yes(&e["shift"]) { 12 } else { 1 };
                let (beat, pitch) = match key.as_str() {
                    "up" | "cursor up" => (0., amount),
                    "down" | "cursor down" => (0., -amount),
                    "left" | "cursor left" => (-self.step, 0),
                    _ => (self.step, 0),
                };
                self.move_notes(0, beat, pitch, None, false)
            }
            "delete" | "backspace" if self.page == Arrange && self.clip >= 0 => {
                self.action("deleteclip")
            }
            _ => V::Null,
        }
    }
    pub(super) fn interact(&mut self, e: &V) -> V {
        let (x, y) = (n(&e["x"]), n(&e["y"]));
        let pt = Pointer::mouse(x as f32, y as f32);
        let u = User::FIRST;
        let kind = s(&e["kind"]);
        if self.form.is_some() {
            match kind {
                "wheel" | "key" | "paste" => return self.form_input(e),
                "drop" => return V::Null,
                "down" if yes(&e["right"]) => return V::Null,
                _ => {}
            }
        }
        match kind {
            "key" => return self.key(e),
            "drop"
                if self.page == Arrange
                    && self.editing.is_none()
                    && x >= self.left() as f64
                    && x < self.end() as f64
                    && y >= GRID as f64
                    && y < (self.h - 31) as f64 =>
            {
                let row = ((y as i32 - GRID) / TRACK + self.scroll) as usize;
                if let Some(t) = rows(&self.model["tracks"]).get(row) {
                    return op(
                        "clips.loadSample",
                        json!({"samplePath":e["path"],"placement":place(id(&t["id"]),self.snap(self.beat(x)))}),
                    );
                }
            }
            "wheel" if self.editing.as_deref() == Some("Commands") => {
                self.choice = (self.choice as i32 - (n(&e["dy"]) * 12.).round() as i32)
                    .clamp(0, self.matches().len().saturating_sub(1) as i32)
                    as usize;
                self.rebuild = true;
            }
            "blur" => {
                self.press = None;
                self.rebuild = true;
            }
            "leave" => {
                self.doc.input(u, Input::PointerLeave(pt));
            }
            "wheel" if self.context.is_none() && self.press.is_none() && self.editing.is_none() => {
                self.wheel(e)
            }
            "move" | "drag" => {
                self.doc.input(u, Input::PointerMove(pt));
                if kind == "drag"
                    && let Some(p) = &self.press
                {
                    let (what, k) = split(&p.target);
                    let mut left = p.x.min(x);
                    let top;
                    let mut width = (p.x - x).abs();
                    let height;
                    if matches!(what, "clip" | "note" | "autoclip") {
                        let v = if what == "autoclip" {
                            find(&self.model["automationClips"], k)
                        } else if what == "clip" {
                            find(&self.model["clips"], k)
                        } else {
                            find(&self.clip()["midiEvents"], k)
                        };
                        let at = n(&v[if what == "note" { "beat" } else { "startBeat" }]);
                        left = self.at(at);
                        width = n(&v["lengthBeats"]) * self.zoom;
                        let dx = self.snap((x - p.x) / self.zoom) * self.zoom;
                        match p.edge {
                            -1 => {
                                left += dx;
                                width -= dx
                            }
                            1 => width += dx,
                            _ => left += dx,
                        }
                        height = match what {
                            "autoclip" => LANE,
                            "clip" => TRACK,
                            _ => KEY,
                        } as f64;
                        top = GRID as f64 + ((y - GRID as f64) / height).floor() * height;
                    } else if matches!(what, "pitch" | "lane") {
                        top = p.y.min(y);
                        height = (y - p.y).abs().max(2.);
                    } else if what == "ruler" {
                        top = 96.;
                        height = (self.h - 127) as f64;
                    } else if matches!(
                        what,
                        "value"
                            | "localpoint"
                            | "point"
                            | "sendlevel"
                            | "fader"
                            | "pan"
                            | "vol"
                            | "param"
                    ) {
                        top = y - 5.;
                        left = x - 5.;
                        width = 10.;
                        height = 10.;
                    } else {
                        return V::Null;
                    }
                    if let Some(k) = self.doc.element_by_id("ghost") {
                        self.doc.set_attr(
                            k,
                            "style",
                            Some(&format!(
                                "left:{left}px;top:{top}px;width:{}px;height:{height}px",
                                width.max(2.)
                            )),
                        );
                    }
                }
            }
            "down" => {
                if yes(&e["right"]) {
                    self.press = None;
                    if self.editing.is_none() {
                        let target = self.target(x, y);
                        let (what, k) = split(&target);
                        match what {
                            "clip" => {
                                if !self.group.contains(&k) {
                                    self.group.clear();
                                }
                                self.clip = k;
                                self.notes.reset();
                                self.track = id(&self.clip()["trackId"]);
                                self.context = Some((x as i32, y as i32));
                            }
                            "lane" | "track" => {
                                self.track = k;
                                self.group.clear();
                                self.clip = -1;
                                self.context = Some((x as i32, y as i32));
                            }
                            "note" => {
                                self.notes.select(k, false, true);
                                self.context = Some((x as i32, y as i32));
                            }
                            _ => self.context = None,
                        }
                    }
                    self.rebuild = true;
                    return V::Null;
                }
                self.doc.input(
                    u,
                    Input::PointerDown {
                        pointer: pt,
                        button: Button::Primary,
                    },
                );
                let target = self.target(x, y);
                let (what, k) = split(&target);
                let edge = if matches!(what, "clip" | "note" | "autoclip") {
                    let v = if what == "autoclip" {
                        find(&self.model["automationClips"], k)
                    } else if what == "clip" {
                        find(&self.model["clips"], k)
                    } else {
                        find(&self.clip()["midiEvents"], k)
                    };
                    let l = self.at(n(&v[if what == "note" { "beat" } else { "startBeat" }]));
                    let length = n(&v["lengthBeats"]) * self.zoom;
                    let grip = (length * 0.25).min(6.);
                    if x - l < grip {
                        -1
                    } else if l + length - x < grip {
                        1
                    } else {
                        0
                    }
                } else {
                    0
                };
                self.press = Some(Press {
                    target,
                    x,
                    y,
                    edge,
                    revision: id(&self.model["revision"]),
                    clicks: id(&e["count"]),
                    alt: yes(&e["alt"]),
                    ctrl: yes(&e["ctrl"]),
                });
            }
            "up" => {
                self.doc.input(
                    u,
                    Input::PointerUp {
                        pointer: pt,
                        button: Button::Primary,
                    },
                );
                if let Some(p) = self.press.take() {
                    self.status.clear();
                    self.rebuild = true;
                    if p.revision == id(&self.model["revision"]) {
                        return self.release(p, x, y, yes(&e["shift"]));
                    }
                }
            }
            _ => {}
        }
        V::Null
    }
    fn release(&mut self, p: Press, x: f64, y: f64, shift: bool) -> V {
        let dx = x - p.x;
        let dy = y - p.y;
        let drag = dx.hypot(dy) > 3.;
        let (what, k) = split(&p.target);
        let t = find(&self.model["tracks"], k);
        let b = self.snap(self.beat(x));
        let delta = self.snap(dx / self.zoom);
        match what {
            "ruler" => {
                let a = self.snap(self.beat(p.x));
                if shift && self.page == Arrange {
                    return op(
                        "workspace.range",
                        if drag && a != b {
                            json!({"start":a.min(b),"end":a.max(b)})
                        } else {
                            json!({"start":0.,"end":0.})
                        },
                    );
                }
                if drag && a != b {
                    return op(
                        "project.setLoopRange",
                        json!({"startBeat":a.min(b)+self.origin(),"endBeat":a.max(b)+self.origin()}),
                    );
                }
                return op("transport.seek", json!({"positionBeats":b+self.origin()}));
            }
            "clip" => {
                let c = find(&self.model["clips"], k);
                if drag {
                    if y < GRID as f64
                        || y >= (self.h - 31) as f64
                        || x < self.left() as f64
                        || x >= self.end() as f64
                    {
                        return V::Null;
                    }
                    if self.group.len() > 1 && self.group.contains(&k) {
                        if p.edge != 0 {
                            return self.edit_group(
                                if p.edge < 0 { "trimleft" } else { "trimright" },
                                delta,
                                0,
                            );
                        }
                        let row = (y as i32 - GRID) / TRACK;
                        let prior = (p.y as i32 - GRID) / TRACK;
                        if row == prior && delta == 0. {
                            return V::Null;
                        }
                        return self.edit_group(
                            if p.alt { "copy" } else { "move" },
                            delta,
                            (row - prior) as isize,
                        );
                    }
                    let a = n(&c["startBeat"]);
                    let len = n(&c["lengthBeats"]);
                    if p.edge != 0 {
                        let length = if p.edge < 0 {
                            (len - delta).min(a + len)
                        } else {
                            len + delta
                        };
                        if length <= 0. || length == len {
                            return V::Null;
                        }
                        return op(
                            "clips.resize",
                            json!({"clipId":k,"edge":if p.edge<0{"start"}else{"end"},"lengthBeats":length}),
                        );
                    }
                    let row = ((y as i32 - GRID) / TRACK + self.scroll) as usize;
                    let Some(dest) = rows(&self.model["tracks"]).get(row) else {
                        return V::Null;
                    };
                    if !p.alt && dest["id"] == c["trackId"] && delta == 0. {
                        return V::Null;
                    }
                    return op(
                        if p.alt {
                            "clips.duplicate"
                        } else {
                            "clips.move"
                        },
                        json!({"clipId":k,"destination":place(id(&dest["id"]),(a+delta).max(0.))}),
                    );
                }
                if p.ctrl {
                    return self.toggle_clip(k);
                }
                self.group.clear();
                self.clip = k;
                self.notes.reset();
                self.track = id(&c["trackId"]);
                if p.clicks >= 2 && c["type"] == "midi" {
                    self.switch(Notes);
                }
                return select(None, Some(k));
            }
            "track" if drag && self.page == Arrange => {
                if x >= 0. && x < self.left() as f64 && y >= GRID as f64 && y < (self.h - 31) as f64
                {
                    let row = (y as i32 - GRID) / TRACK + self.scroll;
                    if row < rows(&self.model["tracks"]).len() as i32 {
                        return op("tracks.move", json!({"trackId":k,"position":row+1}));
                    }
                }
            }
            "gain" | "fadein" | "fadeout" if drag || p.clicks >= 2 => {
                let key = match what {
                    "gain" => "gainDb",
                    "fadein" => "fadeInSeconds",
                    _ => "fadeOutSeconds",
                };
                let current = n(&self.clip()["audio"][key]);
                let value = if p.clicks >= 2 {
                    0.
                } else if what == "gain" {
                    (current - dy / 5.).clamp(-96., 24.)
                } else {
                    (current - dy / 100.).clamp(0., 600.)
                };
                return op("clips.updateAudio", json!({"clipId":self.clip,(key):value}));
            }
            "lane" if drag && self.page == Arrange => return self.select_area(&p, x, y),
            "lane" if !drag => {
                self.group.clear();
                self.notes.reset();
                self.track = k;
                self.clip = -1;
                if p.clicks >= 2 {
                    return op(
                        "clips.createMidi",
                        json!({"placement":place(k,b),"lengthBeats":self.bar()}),
                    );
                }
                return select(Some(k), None);
            }
            "pitch" => {
                if drag {
                    self.select_rect(&p, x, y);
                } else {
                    self.notes.reset();
                    self.notes.paste_at = Some(b);
                    let len = self.step.min(n(&self.clip()["lengthBeats"]) - b);
                    if p.clicks >= 2 && len > 0. {
                        self.notes.paste_at = None;
                        return op(
                            "clips.addMidiNote",
                            json!({"clipId":self.clip,"startBeat":b,"lengthBeats":len,"velocity":100,"note":k}),
                        );
                    }
                }
            }
            "note" => {
                self.notes.select(k, p.ctrl && !drag, drag);
                if drag {
                    return self.move_notes(
                        p.edge,
                        delta,
                        -(dy / KEY as f64).round() as i64,
                        shift.then_some(-(dy as i64)),
                        p.alt && !shift && p.edge == 0,
                    );
                }
            }
            "expression" | "value" => {
                if self.expression_height() == 0 || x < self.left() as f64 {
                    return V::Null;
                }
                let max = if self.expression == 2 { 16383. } else { 127. };
                let ratio = ((self.h - 37) as f64 - y) / (self.expression_height() - 12) as f64;
                let value = (ratio.clamp(0., 1.) * max).round() as i64;
                if what == "value" {
                    let mut event = find(&self.clip()["midiEvents"], k).clone();
                    if !self.expression_event(&event) {
                        return V::Null;
                    }
                    if self.expression == 0 {
                        self.notes.select(k, false, true);
                    }
                    if p.alt && self.expression != 0 {
                        return op(
                            "clips.deleteMidiEvents",
                            json!({"clipId":self.clip,"eventIds":[k]}),
                        );
                    }
                    if !drag {
                        return V::Null;
                    }
                    if self.expression == 0 {
                        return self.move_notes(
                            0,
                            0.,
                            0,
                            Some(value.max(1) - id(&event["velocity"])),
                            false,
                        );
                    } else {
                        event["value"] = json!(value);
                        if dx.abs() > 3. {
                            event["beat"] = json!(b.min(n(&self.clip()["lengthBeats"])));
                        }
                    }
                    return op(
                        "clips.updateMidiEvents",
                        json!({"clipId":self.clip,"events":[event]}),
                    );
                }
                if self.expression > 0 && p.clicks >= 2 && b < n(&self.clip()["lengthBeats"]) {
                    let mut event = json!({"type":(["note","controlChange","pitchBend","channelPressure"][self.expression]),"beat":b,"value":value});
                    if self.expression == 1 {
                        event["controller"] = json!(self.cc);
                    }
                    return op(
                        "clips.addMidiEvents",
                        json!({"clipId":self.clip,"events":[event]}),
                    );
                }
            }
            "sendlevel" if drag => {
                let snd = &self.route["sends"][k as usize];
                return op(
                    "sends.update",
                    json!({"sendId":snd["id"],"level":(n(&snd["level"])-dy/100.).clamp(0.,1.)}),
                );
            }
            "autoclip" | "localpoint" => {
                let clip = find(&self.model["automationClips"], k);
                let start = n(&clip["startBeat"]);
                let len = n(&clip["lengthBeats"]);
                if what == "autoclip" && drag {
                    if p.edge != 0 {
                        let length = if p.edge < 0 {
                            (len - delta).min(start + len)
                        } else {
                            len + delta
                        };
                        if length < 0.1 || length == len {
                            return V::Null;
                        }
                        return op(
                            "automation.resizeClip",
                            json!({"clipId":k,"edge":if p.edge<0{"start"}else{"end"},"lengthBeats":length}),
                        );
                    }
                    return op(
                        "automation.moveClip",
                        json!({"clipId":k,"startBeat":(start+delta).max(0.)}),
                    );
                }
                if (what == "autoclip" && p.clicks >= 2) || (what == "localpoint" && drag) {
                    let top = GRID + ((p.y as i32 - GRID) / LANE) * LANE;
                    let value = (1. - (y - top as f64 - 6.) / (LANE - 12) as f64).clamp(0., 1.);
                    let mut points:Vec<_>=rows(&clip["points"]).iter().map(|v|json!({"beatPosition":v["beatPosition"],"value":v["value"],"curve":v["curve"]})).collect();
                    let local = (b - start).clamp(0., len);
                    if what == "localpoint" {
                        let Some(i) = p
                            .target
                            .split('_')
                            .nth(1)
                            .and_then(|v| v.parse::<usize>().ok())
                        else {
                            return V::Null;
                        };
                        if i >= points.len() {
                            return V::Null;
                        }
                        points[i]["beatPosition"] = json!(local);
                        points[i]["value"] = json!(value);
                    } else {
                        points.push(json!({"beatPosition":local,"value":value,"curve":"linear"}));
                    }
                    points.sort_by(|a, b| n(&a["beatPosition"]).total_cmp(&n(&b["beatPosition"])));
                    return op("automation.updateClip", json!({"clipId":k,"points":points}));
                }
            }
            "curve" | "point" => {
                let lane = find(&self.model["lanes"], k);
                if lane["type"] != "absolute" {
                    if what == "curve" && p.clicks >= 2 && !drag {
                        return op(
                            "automation.createClip",
                            json!({"laneId":k,"startBeat":b,"lengthBeats":self.bar()}),
                        );
                    }
                    return V::Null;
                }
                let top = GRID + ((p.y as i32 - GRID) / LANE) * LANE;
                let value = (1. - (y - top as f64 - 6.) / (LANE - 12) as f64).clamp(0., 1.);
                if what == "curve" && p.clicks >= 2 && !drag {
                    return op(
                        "automation.addPoint",
                        json!({"laneId":k,"beatPosition":b,"value":value,"curve":"linear"}),
                    );
                }
                if what == "point" && drag {
                    let Some(i) = p
                        .target
                        .split('_')
                        .nth(1)
                        .and_then(|v| v.parse::<usize>().ok())
                    else {
                        return V::Null;
                    };
                    let mut points:Vec<_>=rows(&lane["points"]).iter().map(|v|json!({"beatPosition":v["beatPosition"],"value":v["value"],"curve":v["curve"]})).collect();
                    if i >= points.len() {
                        return V::Null;
                    }
                    points[i]["beatPosition"] = json!(b);
                    points[i]["value"] = json!(value);
                    points.sort_by(|a, b| n(&a["beatPosition"]).total_cmp(&n(&b["beatPosition"])));
                    return op("automation.setPoints", json!({"laneId":k,"points":points}));
                }
            }
            "vol" | "fader" | "pan" if drag || p.clicks >= 2 => {
                let reset = p.clicks >= 2;
                if what == "pan" {
                    let pan = if reset {
                        0.
                    } else {
                        (n(&t["pan"]) + dx / 70.).clamp(-1., 1.)
                    };
                    return op("tracks.update", json!({"trackId":k,"pan":pan}));
                }
                let vol = if reset {
                    1.
                } else if what == "vol" {
                    (n(&t["volume"]) - dy / 100.).clamp(0., 2.)
                } else {
                    2. * (1. - (y - 255.) / ((self.h - 363).max(88) - 12) as f64)
                        .clamp(0., 1.)
                        .powi(2)
                };
                return op("tracks.update", json!({"trackId":k,"volume":vol}));
            }
            "param" if drag => {
                let v = &self.params[k as usize];
                let a = n(&v["minValue"]);
                let z = n(&v["maxValue"]);
                if v.is_null() || z <= a {
                    return V::Null;
                }
                let value = (n(&v["currentValue"]) + (dx - dy) * (z - a) / 260.).clamp(a, z);
                return op(
                    "devices.setParameter",
                    json!({"devicePath":self.device,"parameterIndex":v["index"],"expectedName":v["name"],"value":value}),
                );
            }
            _ => {
                if self.target(x, y) == p.target {
                    if what == "slot" && p.clicks < 2 {
                        return V::Null;
                    }
                    return self.action(&p.target);
                }
            }
        }
        V::Null
    }

    fn action(&mut self, name: &str) -> V {
        self.rebuild = true;
        self.context = None;
        let name = name.strip_prefix("context_").unwrap_or(name);
        let (what, k) = split(name);
        if self.form.is_some() {
            return self.form_action(what, k as usize);
        }
        if self.page == Arrange
            && self.group.len() > 1
            && matches!(what, "deleteclip" | "duplicate" | "split" | "join")
        {
            return self.edit_group(what, 0., 0);
        }
        let t = find(&self.model["tracks"], k);
        let d = &self.model["devices"][k as usize];
        match what {
            "page" => {
                if let Some((page, _)) = PAGES.get(k as usize) {
                    self.switch(*page);
                }
            }
            "express" => {
                if self.expression == 1 && k == 1 {
                    self.editing = Some("Controller number (0 - 127)".into());
                    self.query.clear();
                }
                self.expression = k as usize;
            }
            "route" => return op("workspace.routing", json!({"trackId":k})),
            "routemodal" => {}
            "dismissroute" | "dismiss" => self.route = V::Null,
            "field" => {
                self.route_field = k as usize;
                self.route_scroll = 0;
            }
            "endpoint" => {
                let field = ROUTES[self.route_field].0;
                let tid = &self.route["current"]["trackId"];
                let dest = &self.route["endpoints"][k as usize]["id"];
                if self.route_field == 4 {
                    return op(
                        "sends.create",
                        json!({"trackId":tid,"destinationEndpointId":dest}),
                    );
                }
                return op("routing.set", json!({"trackId":tid,(field):dest}));
            }
            "sendtoggle" | "sendpos" => {
                let snd = &self.route["sends"][k as usize];
                if what == "sendtoggle" {
                    return op(
                        "sends.update",
                        json!({"sendId":snd["id"],"enabled":!yes(&snd["enabled"])}),
                    );
                }
                return op(
                    "sends.update",
                    json!({"sendId":snd["id"],"position":if snd["position"]=="pre_fader"{"post_fader"}else{"pre_fader"}}),
                );
            }
            "toggleclip" => {
                return op(
                    "clips.update",
                    json!({"clipId":self.clip,"enabled":!yes(&self.clip()["enabled"])}),
                );
            }
            "upsemi" | "downsemi" => {
                return op(
                    "clips.transpose",
                    json!({"clipId":self.clip,"semitones":if what=="upsemi"{1}else{-1}}),
                );
            }
            "deleteclip" => return op("clips.delete", json!({"clipId":self.clip})),
            "deletenote" | "cutnotes" | "copynotes" | "pastenotes" | "duplicatenotes"
            | "allnotes" | "snapnotes" => return self.note_action(what),
            "freeze" => {
                return op(
                    if yes(&self.track()["frozen"]) {
                        "tracks.unfreeze"
                    } else {
                        "tracks.freeze"
                    },
                    json!({"trackId":self.track}),
                );
            }
            "menu" => return op("workspace.menu", json!({})),
            "invoke" => {
                self.editing = None;
                let item = &self.menu[k as usize];
                let code = id(&item["id"]);
                match code {
                    111 => return project::open("audio"),
                    112 => return project::open("midi"),
                    116 => return project::open("settings"),
                    117 => return project::open("recovery"),
                    330 => self.switch(Arrange),
                    331 => self.switch(Steps),
                    332 => self.switch(Notes),
                    333 => {
                        self.switch(Devices);
                        return self.action("browse");
                    }
                    334 => self.switch(Mix),
                    335 => self.switch(Devices),
                    337 => self.switch(Automation),
                    310 => return self.action("plus"),
                    311 => return self.action("minus"),
                    312..=314 => {
                        let (a, z) = match code {
                            313 => (
                                n(&self.model["project"]["loopStartBeats"]),
                                n(&self.model["project"]["loopEndBeats"]),
                            ),
                            314 => (
                                n(&self.clip()["startBeat"]),
                                n(&self.clip()["startBeat"]) + n(&self.clip()["lengthBeats"]),
                            ),
                            _ => (
                                0.,
                                rows(&self.model["clips"])
                                    .iter()
                                    .map(|c| n(&c["startBeat"]) + n(&c["lengthBeats"]))
                                    .fold(self.bar(), f64::max),
                            ),
                        };
                        if z > a {
                            self.switch(Arrange);
                            self.start = a;
                            self.zoom =
                                ((self.end() - self.left() - 8) as f64 / (z - a)).clamp(2., 512.);
                        }
                    }
                    _ => {
                        return op(
                            "workspace.invoke",
                            json!({"index":k,"classic":yes(&item["command"])||matches!(code,300..=305|325|338|339)}),
                        );
                    }
                }
            }
            "cycle" => {
                return op(
                    "clips.updateAudio",
                    json!({"clipId":self.clip,"looping":!yes(&self.clip()["audio"]["looping"])}),
                );
            }
            "prevsteps" => self.start = (self.start - self.step * 16.).max(0.),
            "nextsteps" => {
                if self.start + self.step * 16. < n(&self.clip()["lengthBeats"]) {
                    self.start += self.step * 16.;
                }
            }
            "cell" => {
                let Some(i) = name.split('_').nth(1).and_then(|s| s.parse::<i32>().ok()) else {
                    return V::Null;
                };
                let beat = self.start + i as f64 * self.step;
                if let Some(e) = rows(&self.clip()["midiEvents"]).iter().find(|e| {
                    e["type"] == "note"
                        && id(&e["note"]) == k
                        && (n(&e["beat"]) - beat).abs() < 0.00001
                }) {
                    return op(
                        "clips.deleteMidiEvents",
                        json!({"clipId":self.clip,"eventIds":[e["id"]]}),
                    );
                }
                return op(
                    "clips.addMidiNote",
                    json!({"clipId":self.clip,"startBeat":beat,"lengthBeats":self.step.min(n(&self.clip()["lengthBeats"])-beat),"velocity":100,"note":k}),
                );
            }
            "cmd" => {
                return match k {
                    5 => project::open("audio"),
                    7 => project::open("settings"),
                    9 => project::open("midi"),
                    _ => cmd(k as i32),
                };
            }
            "recover" => return project::open("recovery"),
            "classic" => return op("workspace.classic", json!({})),
            "ost" => return op("workspace.ost", json!({})),
            "save" => return cmd(3),
            "undo" => return cmd(0x1000),
            "redo" => return cmd(0x1001),
            "home" => {
                self.start = 0.;
                return op("transport.seek", json!({"positionBeats":0}));
            }
            "play" => {
                return op(
                    if yes(&self.transport["playing"]) {
                        "transport.stop"
                    } else {
                        "transport.play"
                    },
                    json!({}),
                );
            }
            "record" => {
                return op(
                    "transport.setRecording",
                    json!({"recording":!yes(&self.transport["recording"])}),
                );
            }
            "loop" => {
                return op(
                    "transport.setLoopEnabled",
                    json!({"enabled":!yes(&self.transport["loopEnabled"])}),
                );
            }
            "plus" | "minus" => self.zoom_at(
                self.left() as f64,
                if what == "plus" { 1.5 } else { 1. / 1.5 },
            ),
            "step" => {
                self.step = if self.step <= 0.125 {
                    4.
                } else {
                    self.step / 2.
                }
            }
            "tempo" | "rename" | "renameclip" | "search" | "newtrack" => {
                self.query = String::new();
                self.editing = Some(
                    match what {
                        "tempo" => "Tempo (20 - 400 BPM)",
                        "rename" => "Track name",
                        "renameclip" => "Clip name",
                        "search" => "Search",
                        "newtrack" => "New track",
                        _ => unreachable!(),
                    }
                    .into(),
                );
            }
            "cancel" | "cancelEdit" => self.editing = None,
            "accept" => {
                let q = self.query.trim();
                match self.editing.take().as_deref() {
                    Some("Controller number (0 - 127)") => {
                        if let Ok(cc) = q.parse::<i64>()
                            && (0..=127).contains(&cc)
                        {
                            self.cc = cc;
                        } else {
                            self.status = "Controller numbers run from 0 through 127.".into();
                        }
                    }
                    Some("Tempo (20 - 400 BPM)") => {
                        if let Ok(v) = q.parse::<f64>()
                            && (20.0..=400.0).contains(&v)
                        {
                            return op("project.setTempo", json!({"tempo":v}));
                        } else {
                            self.status = "Tempo must be between 20 and 400 BPM.".into();
                        }
                    }
                    Some("Clip name") if !q.is_empty() => {
                        return op("clips.update", json!({"clipId":self.clip,"name":q}));
                    }
                    Some("Track name") if !q.is_empty() => {
                        return op("tracks.update", json!({"trackId":self.track,"name":q}));
                    }
                    Some("New track") if !q.is_empty() => {
                        return op("tracks.create", json!({"type":"audio","name":q}));
                    }
                    Some("Search") => {
                        self.side_scroll = 0;
                        return if self.catalog.is_null() {
                            op(
                                "devices.listParameters",
                                json!({"devicePath":self.device,"query":q,"assignedOnly":true}),
                            )
                        } else {
                            op("devices.catalog", json!({"query":q}))
                        };
                    }
                    _ => {}
                }
            }
            "track" => {
                self.group.clear();
                self.track = k;
                self.clip = -1;
                self.notes.reset();
                self.side_scroll = 0;
                self.params = V::Null;
                self.device = V::Null;
                return select(Some(k), None);
            }
            "mute" | "arm" | "solo" => {
                let field = match what {
                    "mute" => "muted",
                    "arm" => "recordArmed",
                    _ => "soloed",
                };
                return op(
                    "tracks.update",
                    json!({"trackId":k,(field):!yes(&t[field])}),
                );
            }
            "notes" => self.switch(Notes),
            "duplicate" if self.clip >= 0 => {
                let c = self.clip();
                return op(
                    "clips.duplicate",
                    json!({"clipId":self.clip,"destination":place(id(&c["trackId"]),n(&c["startBeat"])+n(&c["lengthBeats"]))}),
                );
            }
            "split" if self.clip >= 0 => {
                return op(
                    "clips.split",
                    json!({"clipId":self.clip,"beats":[self.transport["positionBeats"]]}),
                );
            }
            "quantize" if self.page == Notes && !self.notes.selected.is_empty() => {
                return self.note_action("snapnotes");
            }
            "quantize" if self.clip >= 0 => {
                return op(
                    "clips.quantize",
                    json!({"clipId":self.clip,"gridResolution":self.step}),
                );
            }
            "newlane" if self.track >= 0 => {
                return op(
                    "automation.createLane",
                    json!({"type":"absolute","target":{"kind":"track_volume","devicePath":{"trackId":self.track,"section":"fx","trackLevel":true,"topLevelDeviceId":null,"steps":[]},"parameterIndex":-1,"modId":-1,"modParameterIndex":-1,"sendBusIndex":-1}}),
                );
            }
            "chain" => {
                if k >= 0 {
                    self.track = k;
                    self.clip = -1;
                }
                self.switch(Devices);
                if k >= 0 {
                    return select(Some(k), None);
                }
            }
            "open" => return op("devices.openEditor", json!({"devicePath":d["devicePath"]})),
            "bypass" => {
                return op(
                    "devices.setBypassed",
                    json!({"devicePath":d["devicePath"],"bypassed":!yes(&d["bypassed"])}),
                );
            }
            "device" => {
                self.side_scroll = 0;
                self.catalog = V::Null;
                self.params = V::Null;
                self.device = d["devicePath"].clone();
                return op(
                    "devices.listParameters",
                    json!({"devicePath":self.device,"assignedOnly":true}),
                );
            }
            "browse" => {
                self.side_scroll = 0;
                return op("devices.catalog", json!({}));
            }
            "add" if self.track >= 0 => {
                return op(
                    "devices.add",
                    json!({"trackId":self.track,"catalogId":self.catalog[k as usize]["catalogId"]}),
                );
            }
            "scene" => return op("session.createScene", json!({})),
            "launch" => return op("session.launchScene", json!({"sceneIndex":k})),
            "stoptrack" => return op("session.stopTrack", json!({"trackId":k})),
            "fire" => return op("session.launchClip", json!({"clipId":k})),
            "stopall" => return op("session.stopAll", json!({})),
            "return" => return op("session.returnToArrangement", json!({})),
            "slot" => {
                let index = name
                    .split('_')
                    .nth(1)
                    .and_then(|v| v.parse::<i64>().ok())
                    .unwrap_or(-1);
                if let Some(sc) = rows(&self.model["session"]["scenes"])
                    .iter()
                    .find(|v| v["sceneIndex"] == index)
                {
                    return op(
                        "clips.createMidi",
                        json!({"lengthBeats":self.bar(),"placement":{"view":"session","trackId":k,"sceneId":sc["id"],"occupiedPolicy":"fail"}}),
                    );
                }
            }
            _ => {}
        }
        V::Null
    }
}
