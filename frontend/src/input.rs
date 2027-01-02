// SPDX-License-Identifier: GPL-3.0-or-later
use super::*;
use view::{GRID, LANE, TRACK};
pub(super) fn split(t: &str) -> (&str, i64) {
    let i = t.find(|c: char| c.is_ascii_digit()).unwrap_or(t.len());
    (
        &t[..i],
        t[i..].split('_').next().unwrap_or("").parse().unwrap_or(-1),
    )
}
pub(super) fn place(t: i64, b: f64) -> V {
    json!({"view":"arrangement","trackId":t,"startBeat":b})
}
pub(super) fn select(track: Option<i64>, clip: Option<i64>) -> V {
    op(
        "selection.set",
        json!({"trackId":track,"clipId":clip,"clipIds":clip.into_iter().collect::<Vec<_>>(),"automationLaneId":null,"automationClipId":null,"noteClipId":null,"noteIndices":[]}),
    )
}
impl Workspace {
    pub(super) fn switch(&mut self, page: Page) {
        if !self.leaves(page) {
            self.enter(page);
        }
    }
    pub(super) fn enter(&mut self, page: Page) {
        self.context = None;
        self.docks.manager = false;
        self.timeline_ui.palette = false;
        self.timeline_ui.scales = false;
        if self.page == Arrange && page != Arrange {
            self.timeline_ui.position = Some((self.start, self.zoom, self.scroll));
        }
        self.flow.full = false;
        self.page = page;
        self.slots.back = None;
        self.rack.panel = Default::default();
        self.kit.open = false;
        self.rebuild = true;
        self.scroll = 0;
        self.timeline_ui.wheel_remainder = 0.;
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
                    + (self.h - self.grid_top() - self.expression_height())
                        / self.key_height()
                        / 2)
                .min(127);
                self.start = (beat - self.bar()).floor().max(0.);
            }
            if self.beat_grid().is_some() {
                self.start = 0.;
            }
            if page == Notes {
                self.fit_notes(24.);
            }
        }
        if page == Automation
            && let Some((_, zoom, _)) = self.timeline_ui.position
        {
            self.zoom = zoom;
        }
        if page == Arrange
            && let Some((start, zoom, scroll)) = self.timeline_ui.position.take()
        {
            self.start = start;
            self.zoom = zoom;
            self.scroll = scroll.min(self.row_layout().max);
        }
        if page == Mix {
            let index = rows(&self.model["tracks"])
                .iter()
                .position(|v| id(&v["id"]) == self.track)
                .unwrap_or(0) as i32;
            let channels = self.mixer_channels();
            self.scroll = (index - channels + 1).max(0);
        }
        if page == Devices {
            self.scroll = rows(&self.model["tracks"])
                .iter()
                .position(|v| id(&v["id"]) == self.track)
                .unwrap_or(0) as i32;
        }
        self.settle_kind();
    }
    fn zoom_at(&mut self, x: f64, f: f64) {
        let key = if f > 1. {
            "ZoomInSensitivity"
        } else {
            "ZoomOutSensitivity"
        };
        let f = f.powf(self.model["preferences"][key].as_f64().unwrap_or(25.) / 25.);
        let before = self.beat(x);
        self.zoom = (self.zoom * f).clamp(2., 512.);
        let start = (before - (x - self.left() as f64) / self.zoom).max(0.);
        self.start = (start * self.zoom).round() / self.zoom;
        self.rebuild = true;
        self.timeline_ui.reanchor = false;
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
        if self.flow.full
            || (self.page == Arrange
                && self.docks.tab == 3
                && self.bottom() < self.h - 31
                && n(&e["y"]) >= self.bottom() as f64)
        {
            self.flow_wheel(x, step(dy));
            return;
        }
        if self.page == Arrange && self.bottom() < self.h - 31 && n(&e["y"]) >= self.bottom() as f64
        {
            let count = if matches!(self.docks.tab, 1 | 4) {
                rows(&self.model["tracks"]).len()
            } else {
                rows(&self.model["devices"])
                    .iter()
                    .filter(|d| d["trackId"] == self.track)
                    .count()
            };
            self.docks.scroll = self
                .docks
                .scroll
                .saturating_add_signed(step(dy) as isize)
                .min(count.saturating_sub(1));
            self.rebuild = true;
            return;
        }
        if self.page == Mix && x >= (self.w - self.mixer_side()) as f64 {
            return self.slot_scroll(step(if dy != 0. { dy } else { dx }).signum());
        }
        let side = x > (self.w * 44 / 100).max(346) as f64;
        let tracks = rows(&self.model["tracks"]).len() as i32;
        let shift = yes(&e["shift"]);
        match self.page {
            Devices if self.rack.panel.map.open => {
                self.zone_action(if dy > 0. { "zonePrev" } else { "zoneNext" }, 0);
                self.rebuild = true;
            }
            Devices if self.stone_shown() => {
                let y = n(&e["y"]);
                if !self.shop_wheel(x as i32, y as i32, step(dy))
                    && !self.riff_wheel(x, y, step(dy))
                {
                    self.stone_step(step(dy).signum() as i64);
                }
            }
            Devices if self.rack.panel.open => self.panel_scroll(step(dy).signum()),
            Devices if self.kit.open => self.kit_wheel(x as i32, step(dy)),
            Devices if side => {
                self.side_scroll =
                    (self.side_scroll + step(dy)).clamp(0, (self.rack_count() as i32 - 1).max(0))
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
            Project | Browser => return,
            Sound => self.sound_wheel(step(dy).signum()),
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
            Arrange | Automation if yes(&e["alt"]) && dy != 0. => {
                self.scale_rows(n(&e["y"]), -step(dy) * 8)
            }
            Notes if yes(&e["alt"]) && dy != 0. => {
                // Keep the key under the pointer where it is.
                let (y, old) = (n(&e["y"]) - self.grid_top() as f64, self.key_height());
                let next = (old + dy.signum() as i32 * 2).clamp(9, 32);
                let pitch = self.top as f64 - y / old as f64;
                let shown = (self.h - self.grid_top() - 31 - self.expression_height()) / next;
                self.timeline_ui.key = next;
                self.top = ((pitch + y / next as f64).round() as i32).clamp(shown.min(127), 127);
            }
            _ if yes(&e["ctrl"]) => self.zoom_at(x.max(self.left() as f64), 2f64.powf(dy * 1.5)),
            _ if shift || dx != 0. => {
                let travel = 500. * if dx != 0. { dx } else { dy };
                self.scroll_time(self.start - travel / self.zoom);
                if self.page != Notes {
                    return;
                }
            }
            Notes => {
                self.top = (self.top - step(dy) * 2).clamp(
                    ((self.h - self.grid_top() - 31 - self.expression_height())
                        / self.key_height())
                    .clamp(0, 127),
                    127,
                )
            }
            _ => {
                // A typical JUCE wheel notch travels about 48 logical pixels.
                // Preserve fractional input from precision trackpads between events.
                let delta = self.timeline_ui.wheel_remainder - dy * 320.;
                self.timeline_ui.wheel_remainder = delta - delta.round();
                self.scroll_tracks(self.scroll.saturating_add(delta.round() as i32));
                return;
            }
        }
        self.timeline_ui.reanchor = false;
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
        if let Some(reply) = self.score_key(e, &key) {
            return reply;
        }
        if self.page == Browser
            && self.editing.is_none()
            && self.context.is_none()
            && let Some(reply) = self.browser_key(e, &key)
        {
            return reply;
        }
        if self.stone_shown()
            && self.editing.is_none()
            && self.context.is_none()
            && self.route.is_null()
            && let Some(reply) = self.blend_key(e, &key)
        {
            return reply;
        }
        if self.kit_shown()
            && self.editing.is_none()
            && self.context.is_none()
            && self.route.is_null()
            && let Some(reply) = self.kit_key(e, &key)
        {
            return reply;
        }
        if matches!(key.trim_start_matches("cursor "), "left" | "right")
            && self.stone_shown()
            && self.editing.is_none()
            && self.context.is_none()
            && self.route.is_null()
            && self.press.is_none()
            && self.nav.current.is_none()
        {
            self.stone_step(if key.ends_with("left") { -1 } else { 1 });
            return V::Null;
        }
        if key == "escape"
            && self.page == Arrange
            && self.tool() != 0
            && self.editing.is_none()
            && self.context.is_none()
            && self.route.is_null()
            && self.press.is_none()
        {
            self.timeline_ui.arrange = 0;
            self.rebuild = true;
            return V::Null;
        }
        if key == "escape" {
            self.rack.panel.draft = None;
            if self.timeline_ui.draft.is_some()
                || self.timeline_ui.scrub.is_some()
                || self.notes.draft.is_some()
                || self.notes.brush.is_some()
            {
                self.press = None;
                self.drop_drafts();
                self.rebuild = true;
                return V::Null;
            }
            if self.page == Devices
                && self.rack.panel.open
                && self.editing.is_none()
                && self.press.is_none()
                && self.context.is_none()
            {
                if self.rack.panel.seq.open {
                    return self.seq_action("seqClose", 0);
                }
                if self.rack.panel.map.open {
                    self.rebuild = true;
                    return self.zone_action("zoneClose", 0);
                }
                return self.panel_action("panelClose", 0);
            }
            if self.page == Notes
                && self.editing.is_none()
                && self.context.is_none()
                && self.press.is_none()
            {
                self.notes.reset();
            }
            if self.page == Sound && self.context.is_none() && !self.sound.pinned {
                self.sound.large = None;
            }
            self.route = V::Null;
            self.press = None;
            self.context = None;
            self.editing = None;
            self.rebuild = true;
            return V::Null;
        }
        if self.context.is_some() || !self.route.is_null() {
            if !(yes(&e["ctrl"]) && key == "z" && self.editing.is_none()) {
                return V::Null;
            }
            // Undo can remove what the menu was opened on.
            self.context = None;
            self.route = V::Null;
            self.rebuild = true;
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
        if self.page == Notes
            && !self.notes.selected.is_empty()
            && !yes(&e["ctrl"])
            && matches!(
                key.as_str(),
                "up" | "cursor up"
                    | "down"
                    | "cursor down"
                    | "left"
                    | "cursor left"
                    | "right"
                    | "cursor right"
            )
            && (id(&e["command"]) <= 0 || e["command"] == e["defaultCommand"])
        {
            self.rebuild = true;
            let shift = yes(&e["shift"]);
            if shift
                && matches!(
                    key.as_str(),
                    "left" | "cursor left" | "right" | "cursor right"
                )
            {
                let by = if key.ends_with("left") {
                    -self.step
                } else {
                    self.step
                };
                return self.move_notes(1, by, 0, None, false);
            }
            let amount = if shift { 12 } else { 1 };
            let (beat, pitch) = match key.as_str() {
                "up" | "cursor up" => (0., amount),
                "down" | "cursor down" => (0., -amount),
                "left" | "cursor left" => (-self.step, 0),
                _ => (self.step, 0),
            };
            let reply = self.move_notes(0, beat, pitch, None, false);
            if pitch != 0 {
                self.blip(&reply);
            }
            return reply;
        }
        if let Some(reply) = self.slot_key(e) {
            return reply;
        }
        if id(&e["command"]) == 0 && id(&e["defaultCommand"]) > 0 {
            return V::Null;
        }
        if let Some(code) = e["command"].as_i64()
            && code > 0
        {
            let action = match code {
                5 => return project::open("audio"),
                7 => return project::open("settings"),
                9 => return project::open("midi"),
                0x5000 => return studio::open("help"),
                0x6000 => return preferences::request("general"),
                0x6001 => return preferences::request("hardware"),
                0x4016 => return self.action("chatOpen"),
                0x200c | 425 => return self.action("recentOpen"),
                0x4019 => return studio::open("layouts"),
                0x401a => return studio::open("history"),
                0x401b => "studioFocus",
                0x400c => "studioTools",
                0x4015 => {
                    self.timeline_ui.notes = None;
                    return cmd(0x4015);
                }
                0x5001 => return cmd(0x5001),
                0x4010 => "instrument",
                0x4018 => "samples",
                0x4013 => "fold",
                0x4001 => {
                    if self.page == Session {
                        "page0"
                    } else {
                        "page1"
                    }
                }
                0x4004 | 0x4005 => {
                    let i = PAGES.iter().position(|(p, _)| *p == self.page).unwrap_or(0);
                    self.switch(
                        PAGES[(i + if code == 0x4004 { 1 } else { PAGES.len() - 1 }) % PAGES.len()]
                            .0,
                    );
                    return V::Null;
                }
                0x4006 => {
                    if self.page == Notes {
                        "page0"
                    } else {
                        "notes"
                    }
                }
                0x4009 => "page1",
                0x400a => "page0",
                0x400b => "page2",
                0x400d => "page7",
                0x400e => "notes",
                0x400f => "chain",
                0x4011 | 0x4014 => "browse",
                0x4012 => "page4",
                0x4017 => "menu",
                0x4007 => "plus",
                0x4008 => "minus",
                0x2000 => "play",
                0x2002 => "record",
                0x2003 => "home",
                0x2005 => "addMarker",
                0x1002..=0x1007 if self.page == Notes => {
                    return self.note_action(
                        [
                            "cutnotes",
                            "copynotes",
                            "pastenotes",
                            "duplicatenotes",
                            "deletenote",
                            "allnotes",
                        ][(code - 0x1002) as usize],
                    );
                }
                0x1008 if self.page == Notes => return self.reshape("chop", 2),
                0x1009 if self.page == Notes => return self.reshape("joinnotes", 0),
                0x1005 if self.page == Arrange => "duplicate",
                0x1006 if self.page == Arrange && self.clip >= 0 => "deleteclip",
                0x1007 if self.page == Arrange => {
                    return self.select_clips(
                        rows(&self.model["clips"])
                            .iter()
                            .filter(|c| c["view"] != "session")
                            .map(|c| id(&c["id"]))
                            .collect(),
                    );
                }
                0x1008
                    if self.page == Arrange
                        && n(&self.model["rangeEnd"]) <= n(&self.model["rangeStart"]) =>
                {
                    "split"
                }
                0x1009 if self.page == Arrange && self.group.len() > 1 => {
                    return self.edit_group("join", 0., 0);
                }
                0x1023 => "waveEdit",
                0x1024 if self.clip >= 0 => "quantize",
                0x101e if self.clip >= 0 => "toggleclip",
                _ => return cmd(code as i32),
            };
            return self.action(action);
        }
        if yes(&e["ctrl"]) {
            return match key.as_str() {
                "," => preferences::request("general"),
                "a" if self.page == Notes => self.note_action("allnotes"),
                "c" if self.page == Notes => self.note_action("copynotes"),
                "x" if self.page == Notes => self.note_action("cutnotes"),
                "v" if self.page == Notes => self.note_action("pastenotes"),
                "d" if self.page == Notes => self.note_action("duplicatenotes"),
                "e" if self.page == Notes => self.reshape("chop", 2),
                "j" if self.page == Notes => self.reshape("joinnotes", 0),
                "k" => self.action("menu"),
                "f" => self.action("samples"),
                "b" if yes(&e["alt"]) => self.action("winBrowser"),
                "s" => cmd(if yes(&e["shift"]) || self.external.is_object() {
                    4
                } else {
                    3
                }),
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
        if self.page == Notes
            && let Ok(i @ 1..=5) = key.parse::<usize>()
        {
            return self.roll_action("rollTool", roll::ORDER[i - 1] as i64);
        }
        match key.as_str() {
            "`" | "~" => self.action("studioFocus"),
            "spacebar" | "space" => self.action("play"),
            "home" => self.action("home"),
            "v" => self.action("miniScope"),
            "f1" => self.action("page1"),
            "f2" => self.action("page0"),
            "f3" => self.action("page2"),
            "f6" => self.action("page7"),
            "f7" => self.action("notes"),
            "f8" => self.action("browse"),
            "f10" => self.action("chain"),
            "f11" => self.action("instrument"),
            "f12" => self.action("samples"),
            "a" if yes(&e["shift"]) => self.action("fold"),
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
        if kind == "key"
            && let Some(reply) = self.navigation(e)
        {
            return reply;
        }
        if matches!(kind, "blur" | "down" | "wheel" | "leave" | "key") {
            self.nav.hover.clear();
            self.nav.hover_ticks = 0;
        }
        if matches!(kind, "blur" | "down") {
            self.nav.current = None;
        }
        if matches!(kind, "move" | "wheel")
            && matches!(self.page, Arrange | Automation | Notes)
            && (kind == "wheel"
                || (x - self.end() as f64).abs() < 20.
                || x < 18.
                || (y - f64::from(self.bottom() - self.expression_height())).abs() < 20.)
        {
            self.show_bars();
        }
        if kind == "leave" {
            self.small_hover("");
        }
        if matches!(kind, "move" | "leave") && self.page == Notes {
            let near = (kind == "move").then(|| self.velocity_near(x, y)).flatten();
            self.rebuild |= near != self.notes.near;
            self.notes.near = near;
        }
        if matches!(kind, "move" | "leave") && (self.score_shown() || self.score.near.is_some()) {
            self.score_hover((kind == "move").then_some((x, y)));
        }
        if kind == "move" {
            let target = self.target(x, y);
            self.small_hover(&target);
            if self.nav.hover != target {
                self.nav.hover = target;
                self.nav.hover_ticks = 0;
                self.nav.mouse = (x as i32, y as i32);
            }
            self.eq_hover(x, y);
            self.nav.shape = self.point_shape(x, y);
            if self.stone_shown() {
                // The name follows the pointer from stone to stone.
                self.nav.mouse = (x as i32, y as i32);
                self.stone_hover(x);
            }
        }
        if self.notices.data.is_object() {
            match kind {
                "key" | "paste" | "wheel" => return self.notice_input(e),
                "drop" => return V::Null,
                "down" if yes(&e["right"]) => return V::Null,
                _ => {}
            }
        } else if self.projects.open {
            match kind {
                "key" => {
                    match s(&e["key"]).to_lowercase().as_str() {
                        "escape" => {
                            return self.projects_action("jobsClose", -1);
                        }
                        "space" | " " => {
                            return self.projects_action("jobsStop", -1);
                        }
                        "down" | "pagedown" => self.project_scroll(1),
                        "up" | "pageup" => self.project_scroll(-1),
                        _ => {}
                    }
                    return V::Null;
                }
                "wheel" => {
                    let dy = n(&e["dy"]);
                    if dy != 0. {
                        self.project_scroll(if dy > 0. { -1 } else { 1 });
                    }
                    return V::Null;
                }
                "drop" | "paste" => return V::Null,
                "down" if yes(&e["right"]) => return V::Null,
                _ => {}
            }
        } else if self.plugins.data.is_object() {
            match kind {
                "key" | "wheel" => {
                    self.rebuild = true;
                    return self.plugins.input(e);
                }
                "drop" | "paste" => return V::Null,
                "down" if yes(&e["right"]) => return V::Null,
                _ => {}
            }
        } else if self.catalog.is_array() {
            match kind {
                "key" | "paste" | "wheel" => return self.gallery_input(e),
                "drop" => return V::Null,
                "down" if yes(&e["right"]) => return V::Null,
                _ => {}
            }
        } else if self.parameter_draft.data.is_object() {
            match kind {
                "key" | "paste" | "wheel" => {
                    self.rebuild = true;
                    return self
                        .parameter_draft
                        .input(e, parameters::Parameters::capacity(self.h));
                }
                "drop" => return V::Null,
                "down" if yes(&e["right"]) => return V::Null,
                _ => {}
            }
        } else if self.gain.visible {
            match kind {
                "key" | "wheel" => {
                    self.rebuild = true;
                    return self.gain.input(e, yes(&self.transport["playing"]));
                }
                "drop" | "paste" => return V::Null,
                "down" if yes(&e["right"]) => return V::Null,
                _ => {}
            }
        } else if self.models.data.is_object() {
            match kind {
                "key" | "wheel" => {
                    self.rebuild = true;
                    return self.models.input(e);
                }
                "drop" | "paste" => return V::Null,
                "down" if yes(&e["right"]) => return V::Null,
                _ => {}
            }
        } else if self.controllers.data.is_object() {
            match kind {
                "key" | "wheel" => {
                    self.rebuild = true;
                    return self.controllers.input(e);
                }
                "drop" | "paste" => return V::Null,
                "down" if yes(&e["right"]) => return V::Null,
                _ => {}
            }
        } else if self.clients.data.is_object() {
            match kind {
                "key" if s(&e["key"]).eq_ignore_ascii_case("escape") => {
                    return self.client_action("clientClose", 0);
                }
                "key" | "wheel" | "paste" | "drop" => return V::Null,
                "down" if yes(&e["right"]) => return V::Null,
                _ => {}
            }
        } else if self.providers.is_object() {
            match kind {
                "key" if s(&e["key"]).eq_ignore_ascii_case("escape") => {
                    return self.provider_action("providerClose", 0);
                }
                "key" | "paste" | "wheel" | "drop" => return V::Null,
                "down" if yes(&e["right"]) => return V::Null,
                _ => {}
            }
        } else if self.recorder.visible() {
            match kind {
                "key" if s(&e["key"]).eq_ignore_ascii_case("escape") => {
                    return self.action("monoHide");
                }
                "key" if matches!(s(&e["key"]).to_lowercase().as_str(), "space" | "spacebar") => {
                    return cmd(0x2000);
                }
                "key" | "wheel" | "paste" | "drop" => return V::Null,
                "down" if yes(&e["right"]) => return V::Null,
                _ => {}
            }
        } else if self.music.open {
            match kind {
                "key" | "wheel" | "paste" => return self.music_input(e),
                "drop" => return V::Null,
                "down" if yes(&e["right"]) => return V::Null,
                _ => {}
            }
        } else if self.timeline_ui.palette || self.timeline_ui.scales {
            match kind {
                "key" => {
                    if s(&e["key"]).eq_ignore_ascii_case("escape") {
                        self.timeline_ui.palette = false;
                        self.timeline_ui.scales = false;
                        self.rebuild = true;
                    }
                    return V::Null;
                }
                "paste" | "wheel" | "drop" => return V::Null,
                "down" if yes(&e["right"]) => return V::Null,
                _ => {}
            }
        } else if self.modulation.open {
            if self.modulation.curve.is_some()
                && let Some(reply) = self.curve_input(e)
            {
                return reply;
            }
            match kind {
                "key" | "wheel" | "paste" => return self.modulation_input(e),
                "drop" => return V::Null,
                "down" if yes(&e["right"]) => return V::Null,
                _ => {}
            }
        } else if self.recent.data.is_object() {
            match kind {
                "key" if s(&e["key"]).eq_ignore_ascii_case("escape") => {
                    return self.recent_action("recentClose");
                }
                "key" | "paste" | "drop" | "wheel" => return V::Null,
                "down" if yes(&e["right"]) => return V::Null,
                _ => {}
            }
        } else if self.console.data.is_object() {
            match kind {
                "key" | "wheel" | "paste" => return self.console_input(e),
                "drop" => return V::Null,
                "down" if yes(&e["right"]) => return V::Null,
                _ => {}
            }
        } else if self.wave.clip.is_some() {
            match kind {
                "key" | "paste" => return self.wave_input(e),
                "wheel" | "drop" => return V::Null,
                "down" if yes(&e["right"]) => return V::Null,
                _ => {}
            }
        } else if self.studio.data.is_object() {
            match kind {
                "key" | "paste" | "wheel" => return self.studio_input(e),
                "drop" => return V::Null,
                "down" if yes(&e["right"]) => return V::Null,
                _ => {}
            }
        }
        if self.library.open {
            match kind {
                "wheel" | "key" | "paste" => return self.library_input(e),
                "drop" => return V::Null,
                "down" if yes(&e["right"]) => return V::Null,
                _ => {}
            }
        }
        if self.prefs.is_some() {
            match kind {
                "wheel" | "key" | "paste" => return self.preference_input(e),
                "drop" => return V::Null,
                "down" if yes(&e["right"]) => return V::Null,
                _ => {}
            }
        }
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
            "drop" if self.kit_shown() && self.editing.is_none() && self.context.is_none() => {
                return self.kit_drop(e);
            }
            "drop"
                if self.page == Devices
                    && self.rack.panel.map.open
                    && self.editing.is_none()
                    && self.context.is_none() =>
            {
                return self.zone_file(e);
            }
            "drop"
                if self.page == Arrange
                    && self.editing.is_none()
                    && x >= self.left() as f64
                    && x < self.end() as f64
                    && y >= GRID as f64
                    && y < self.bottom() as f64 =>
            {
                if let Some(row) = self.row_layout().track_at(y) {
                    let t = &self.model["tracks"][row];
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
                self.rack.panel.draft = None;
                self.rack.panel.map.preview = None;
                self.rack.panel.seq.preview = None;
                self.press = None;
                self.drop_drafts();
                self.rebuild = true;
            }
            "leave" => {
                self.doc.input(u, Input::PointerLeave(pt));
                if self.page == Sound {
                    self.sound_move(None);
                }
            }
            "wheel" if self.context.is_none() && self.press.is_none() && self.editing.is_none() => {
                if let Some(reply) = self.score_wheel(e) {
                    return reply;
                }
                if self.page == Browser {
                    return self.browser_wheel(e);
                }
                if let Some(reply) = self.beat_wheel(e).or_else(|| self.eq_wheel(e)) {
                    return reply;
                }
                if !yes(&e["ctrl"])
                    && !yes(&e["alt"])
                    && self.route.is_null()
                    && let Some(k) = self.velocity_near(x, y)
                {
                    let by = self.wheel_steps(e) * if yes(&e["shift"]) { 10 } else { 1 };
                    self.notes.near = Some(k);
                    return self.turn_velocity(self.clip, k, by);
                }
                self.wheel(e)
            }
            "move" | "drag" => {
                self.doc.input(u, Input::PointerMove(pt));
                if self.page == Sound {
                    self.sound_move(Some((x as i32, y as i32)));
                }
                if kind == "drag" {
                    self.nav.drag = Some((x, y, yes(&e["shift"])));
                    if let Some(reply) = self.eq_drag(x, y, yes(&e["shift"])) {
                        return reply;
                    }
                    self.notes.free = yes(&e["ctrl"]);
                    if self.roll_drag(x, y, yes(&e["shift"])) || self.beat_drag(x) {
                        return V::Null;
                    }
                    if self.stone_shown()
                        && (self.shop_drag(x, y) || self.score_drag(x, y) || self.stone_drag(x))
                        || self.kit_shown() && self.kit_drag(x, y, yes(&e["shift"]))
                    {
                        return V::Null;
                    }
                }
                if kind == "drag"
                    && let Some(p) = &self.press
                {
                    if p.target == "playhead" {
                        if (x - p.x).hypot(y - p.y) > 3. || self.timeline_ui.scrub.is_some() {
                            self.scrub_to(x);
                        }
                        return V::Null;
                    }
                    if p.scrollbar.is_some() {
                        self.move_bar(&p.clone(), x, y);
                        return V::Null;
                    }
                    let (what, k) = split(&p.target);
                    if matches!(what, "heightTrack" | "heightAuto") {
                        let h = p.preview.unwrap_or_default() + (y - p.y);
                        self.timeline_ui
                            .lanes
                            .resize(what == "heightAuto", k, h.round() as i32);
                        self.rebuild = true;
                        return V::Null;
                    }
                    if what == "clip" && (self.tool() == 4 || p.alt && p.ctrl) {
                        let raw = (x - p.x) / self.zoom;
                        let shift = if yes(&e["shift"]) {
                            raw
                        } else {
                            self.snap(raw)
                        };
                        self.press.as_mut().unwrap().preview = Some(shift);
                        self.rebuild = true;
                        return V::Null;
                    }
                    if matches!(
                        what,
                        "fader" | "pan" | "vol" | "mixGain" | "masterFader" | "masterPan"
                    ) {
                        let value = self.mix_drag(p, x, y, yes(&e["shift"]));
                        let far = (x - p.x).hypot(y - p.y) > 3. || p.clicks >= 2;
                        let held = p.target.clone();
                        let field = if what.ends_with("an") {
                            "pan"
                        } else {
                            "volume"
                        };
                        let mut args = json!({(field):value});
                        if !what.starts_with("master") {
                            args["trackId"] = json!(k);
                        }
                        self.press.as_mut().unwrap().preview = Some(value);
                        self.rebuild = true;
                        // The host plays each move without history. The release commits it.
                        if !far && self.gesture.is_none() {
                            return V::Null;
                        }
                        self.gesture = Some(held);
                        return op("workspace.gesture", args);
                    }
                    if what == "seqStep" {
                        let (_, v) = self.seq_drag(k as usize, y - p.y);
                        self.rack.panel.seq.preview = Some((k as usize, v));
                        self.rebuild = true;
                        return V::Null;
                    }
                    if what == "zoneBox" {
                        self.rack.panel.map.preview =
                            self.zone_drag(p, k as usize, x, y).map(|z| (k as usize, z));
                        self.rebuild = true;
                        return V::Null;
                    }
                    if what == "device" {
                        let drop = self.slot_drop(&p.target, x, y);
                        if let Some(node) = self.doc.element_by_id("ghost") {
                            let style = drop.map_or("display:none".into(), |(_, (l, t, w, h))| {
                                format!("left:{l}px;top:{t}px;width:{w}px;height:{h}px;background:#74e8ce")
                            });
                            self.doc.set_attr(node, "style", Some(&style));
                        }
                        return V::Null;
                    }
                    if what == "param" {
                        let value =
                            self.drag_value(k as usize, (x - p.x) - (y - p.y), yes(&e["shift"]));
                        // A double click resets on release, so it never opens a live drag.
                        let far = (x - p.x).hypot(y - p.y) > 3. && p.clicks < 2;
                        let held = p.target.clone();
                        if self.rack.panel.open || self.kit.open || self.page != Devices {
                            self.rack.panel.draft = value.map(|v| (k as usize, v));
                            self.rebuild = true;
                        } else if let Some(node) = self.doc.element_by_id("ghost") {
                            // The Devices list draws no draft: its marker follows the pointer.
                            let style = format!(
                                "left:{}px;top:{}px;width:10px;height:10px",
                                x - 5.,
                                y - 5.
                            );
                            self.doc.set_attr(node, "style", Some(&style));
                        }
                        let mut live = value.map_or(V::Null, |v| self.param_value(k as usize, v));
                        if live.is_null() || !far && self.gesture.is_none() {
                            return V::Null;
                        }
                        // As for a fader: the host plays each move and the release commits it.
                        self.gesture = Some(held);
                        live["op"] = json!("workspace.gesture");
                        return live;
                    }
                    let free = yes(&e["shift"]);
                    if matches!(what, "note" | "value") {
                        self.notes.draft = self.note_draft(p, x, y, free);
                        self.rebuild = true;
                        return V::Null;
                    }
                    if what.ends_with("point") && what != "wavePoint"
                        || p.alt && matches!(what, "curve" | "autoclip")
                    {
                        self.timeline_ui.draft = self.curve_draft(p, x, y, free);
                        if (y - p.y).abs() > 3. {
                            self.press.as_mut().unwrap().preview = Some(0.);
                        }
                        self.rebuild = true;
                        return V::Null;
                    }
                    let mut left = p.x.min(x);
                    let top;
                    let mut width = (p.x - x).abs();
                    let height;
                    if what == "recentBand" {
                        let (_, y0, _, h) = self.recent_area();
                        top = y0 as f64;
                        height = h as f64;
                    } else if matches!(what, "sizeLeft" | "sizeRight") {
                        left = x;
                        top = 96.;
                        width = 4.;
                        height = (self.bottom() - 96) as f64;
                    } else if what == "sizeBottom" {
                        left = 0.;
                        top = y;
                        width = self.w as f64;
                        height = 4.;
                    } else if matches!(what, "clip" | "autoclip") {
                        let v = if what == "autoclip" {
                            find(&self.model["automationClips"], k)
                        } else {
                            find(&self.model["clips"], k)
                        };
                        left = self.at(n(&v["startBeat"]));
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
                        let pinned = what == "autoclip" || p.edge != 0;
                        let row = self.row_layout().at(if pinned { p.y } else { y });
                        let Some(row) = row.filter(|r| pinned || r.lane.is_none()) else {
                            self.rebuild = true;
                            return V::Null;
                        };
                        height = row.h as f64;
                        top = row.y as f64;
                    } else if matches!(what, "pitch" | "lane") {
                        top = p.y.min(y);
                        height = (y - p.y).abs().max(2.);
                    } else if what == "ruler" {
                        top = self.ruler_top() as f64;
                        height = self.bottom() as f64 - top;
                    } else if matches!(
                        what,
                        "musicOffset"
                            | "wavePoint"
                            | "sendlevel"
                            | "fader"
                            | "pan"
                            | "vol"
                            | "mixGain"
                            | "masterFader"
                            | "masterPan"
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
                self.blend_leave(x, y);
                self.drop_drafts();
                if yes(&e["right"]) {
                    self.press = None;
                    if let Some(reply) = self.score_erase(e) {
                        return reply;
                    }
                    self.slots.menu = None;
                    self.knob = None;
                    self.eq.menu = false;
                    if self.editing.is_none() {
                        let target = self.target(x, y);
                        let (what, k) = split(&target);
                        if self.page == Notes
                            && self.clip()["type"] == "midi"
                            && matches!(what, "note" | "pitch")
                        {
                            self.context = None;
                            self.notes.menu = None;
                            self.rebuild = true;
                            self.press = Some(self.pressed(target, 0, e));
                            self.roll_down(x, y, true);
                            return V::Null;
                        }
                        if what == "beatStep" {
                            self.context = None;
                            self.press = Some(self.pressed(target, 0, e));
                            self.beat_down(x, true);
                            return V::Null;
                        }
                        if self.page == Browser {
                            self.browser_menu_at(e);
                            self.rebuild = true;
                            return V::Null;
                        }
                        self.marker = -1;
                        self.notes.menu = None;
                        self.timeline_ui.lanes.menu = false;
                        self.knob = self.knob_at(what, k);
                        match what {
                            "eqGraph" if self.eq_menu_at(x, y) => {}
                            _ if self.knob.is_some() => {
                                self.context = Some((x as i32, y as i32));
                            }
                            "slot" | "fire" | "launch" if self.page == Session => {
                                self.performance_menu(what, k, &target, x as i32, y as i32)
                            }
                            "curve" | "point" | "localpoint" | "autoclip"
                                if matches!(self.page, Automation | Arrange) =>
                            {
                                self.lane_menu(what, k, &target, x as i32, y as i32)
                            }
                            "marker" | "ruler" if self.page != Notes => {
                                self.marker = if what == "marker" { k } else { 0 };
                                self.marker_beat = self.snap(self.beat(x));
                                self.context = Some((x as i32, y as i32));
                            }
                            "device" | "open" | "bypass" | "slotDrop"
                                if self.model["devices"][k.max(0) as usize].is_object() =>
                            {
                                let d = &self.model["devices"][k as usize];
                                let request = if d["devicePath"] != self.device
                                    && id(&d["trackId"]) == self.track
                                {
                                    self.action(&format!("device{k}"))
                                } else {
                                    V::Null
                                };
                                self.slots.menu = Some(k as usize);
                                self.context = Some((x as i32, y as i32));
                                self.rebuild = true;
                                return request;
                            }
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
                                if !self.timeline_ui.picked.contains(&k) {
                                    self.timeline_ui.picked.clear();
                                }
                                self.track = k;
                                self.group.clear();
                                self.clip = -1;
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
                self.slots.focus = what == "device";
                let edge = self.edge(what, k, x);
                self.press = Some(self.pressed(target, edge, e));
                self.roll_down(x, y, false);
                if self.kit_shown() {
                    self.kit_down();
                }
                if self.stone_shown() {
                    self.stone_drag(x);
                    self.score_down(e);
                }
                self.grab_playhead(yes(&e["shift"]));
                self.beat_down(x, false);
                self.eq_down(x, y);
                if self.page == Browser {
                    return self.browser_down(e);
                }
            }
            "up" => {
                self.rack.panel.draft = None;
                self.rack.panel.map.preview = None;
                self.rack.panel.seq.preview = None;
                self.doc.input(
                    u,
                    Input::PointerUp {
                        pointer: pt,
                        button: Button::Primary,
                    },
                );
                self.nav.drag = None;
                if self.press.is_some() {
                    self.notes.free = yes(&e["ctrl"]);
                    self.roll_drag(x, y, yes(&e["shift"]));
                }
                if let Some(p) = self.press.take() {
                    // On release, so that dragging the riff away picks nothing.
                    if p.target == "riffRoll" && self.target(x, y) == p.target {
                        self.riff_press(x);
                    }
                    self.status.clear();
                    self.rebuild = true;
                    // Moving the playhead edits nothing, so no change can outdate it.
                    let reply =
                        if p.target == "playhead" || p.revision == id(&self.model["revision"]) {
                            self.release(p, x, y, yes(&e["shift"]))
                        } else {
                            V::Null
                        };
                    // An accepted edit stays drawn until the host confirms it.
                    if reply["op"].is_null() {
                        self.drop_drafts();
                    }
                    return reply;
                }
            }
            _ => {}
        }
        V::Null
    }
    pub(super) fn pressed(&self, target: String, edge: i8, e: &V) -> Press {
        let (what, k) = split(&target);
        Press {
            preview: matches!(what, "heightTrack" | "heightAuto")
                .then(|| self.timeline_ui.lanes.height(what == "heightAuto", k) as f64),
            scrollbar: self.scrollbar(what),
            x: n(&e["x"]),
            y: n(&e["y"]),
            edge,
            origin: self.mix_origin(what, k),
            revision: id(&self.model["revision"]),
            clicks: id(&e["count"]),
            alt: yes(&e["alt"]),
            ctrl: yes(&e["ctrl"]),
            target,
        }
    }
    fn release(&mut self, mut p: Press, x: f64, y: f64, shift: bool) -> V {
        let dx = x - p.x;
        let dy = y - p.y;
        let drag = dx.hypot(dy) > 3.;
        if p.target == "playhead" {
            if let Some(beat) = self.timeline_ui.scrub.take() {
                self.transport["positionBeats"] = json!(beat);
                return op("transport.seek", json!({"positionBeats":beat}));
            }
            // A click on the line belongs to the lane behind it.
            p.target = self.target(p.x, p.y);
            if p.target == "ruler" || p.revision != id(&self.model["revision"]) {
                return V::Null;
            }
        }
        let (what, k) = split(&p.target);
        if self.beats.stroke.is_some() {
            return self.beat_up();
        }
        if let Some(reply) = self.roll_up(&p) {
            return reply;
        }
        if let Some(reply) = self.score_up(&p) {
            return reply;
        }
        if self.shop.open
            && let Some(reply) = self.shop_drop(&p.target)
        {
            return reply;
        }
        let b = self.snap(self.beat(x));
        let delta = self.snap(dx / self.zoom);
        match what {
            "heightTrack" | "heightAuto" => {
                let auto = what == "heightAuto";
                let h = if p.clicks >= 2 {
                    if auto { LANE } else { TRACK }
                } else {
                    (p.preview.unwrap_or_default() + dy).round() as i32
                };
                self.timeline_ui.lanes.resize(auto, k, h);
                return V::Null;
            }
            "scrollTime" | "scrollRows" => {
                self.move_bar(&p, x, y);
                return V::Null;
            }
            "seqStep" => return self.seq_release(k as usize, dy, p.clicks >= 2),
            "zoneBox" => return self.zone_move(&p, k as usize, x, y),
            "monoWave" if self.recorder.visible() => return self.recorder.pick(x, self.w),
            "musicOffset" => {
                self.groove_offset(k as usize, dy, p.clicks >= 2);
                return V::Null;
            }
            "recentBand" => return self.recent_range(p.x, x),
            "waveCanvas" | "wavePoint" => return self.wave_release(&p, x, y, k, shift),
            "sizeLeft" | "sizeRight" | "sizeBottom" if drag => {
                return self.resize_panel(what, x, y);
            }
            "marker" => {
                self.marker = k;
                if p.clicks > 1 {
                    return self.action("nameMarker");
                }
                let m = find(&self.model["markers"], k);
                return self.marker_op(
                    if drag { "update" } else { "go" },
                    if drag {
                        (n(&m["beat"]) + delta).max(0.)
                    } else {
                        n(&m["beat"])
                    },
                    s(&m["name"]),
                );
            }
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
                if self.tool() == 4 || (drag && p.alt && p.ctrl) {
                    if !drag
                        || x < self.left() as f64
                        || x >= self.end() as f64
                        || y < GRID as f64
                        || y >= self.bottom() as f64
                    {
                        return V::Null;
                    }
                    let beats = if shift { dx / self.zoom } else { delta };
                    if beats.abs() < 1e-8 {
                        return V::Null;
                    }
                    return op("workspace.slip", json!({"clipId":k,"deltaBeats":-beats}));
                }
                if !drag && self.tool() == 2 {
                    return op("clips.delete", json!({"clipId":k}));
                }
                if !drag && self.tool() == 3 {
                    let start = n(&c["startBeat"]);
                    if b > start && b < start + n(&c["lengthBeats"]) {
                        return op("clips.split", json!({"clipId":k,"beats":[b]}));
                    }
                    return V::Null;
                }
                if drag {
                    if y < GRID as f64
                        || y >= self.bottom() as f64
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
                        let layout = self.row_layout();
                        let (Some(row), Some(prior)) = (layout.track_at(y), layout.track_at(p.y))
                        else {
                            return V::Null;
                        };
                        if row == prior && delta == 0. {
                            return V::Null;
                        }
                        return self.edit_group(
                            if p.alt { "copy" } else { "move" },
                            delta,
                            row as isize - prior as isize,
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
                    let Some(row) = self.row_layout().track_at(y) else {
                        return V::Null;
                    };
                    let dest = &self.model["tracks"][row];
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
                } else if p.clicks >= 2 && c["type"] == "audio" {
                    self.wave.clip = Some(k);
                }
                return select(None, Some(k));
            }
            "track" if drag && self.page == Arrange => {
                if x >= 0. && x < self.left() as f64 && y >= GRID as f64 && y < self.bottom() as f64
                {
                    return self.row_layout().track_at(y).map_or(V::Null, |row| {
                        op("tracks.move", json!({"trackId":k,"position":row+1}))
                    });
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
            "lane" if self.tool() == 1 && !p.ctrl => {
                let at = self.snap(self.beat(p.x));
                let len = if drag {
                    (b - at).abs().max(self.step)
                } else {
                    self.bar()
                };
                return op(
                    "clips.createMidi",
                    json!({"placement":place(k,at.min(b)),"lengthBeats":len}),
                );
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
                }
            }
            "note" if self.tool() == 0 && p.clicks == 2 && !drag && !p.ctrl => {
                let ids = std::collections::BTreeSet::from([k]);
                self.notes.erased = ids.clone();
                return self.delete_notes(ids);
            }
            "note" => {
                self.notes.select(k, p.ctrl && !drag, drag);
                if !p.ctrl {
                    self.take_note(k);
                }
                if drag {
                    return match self.note_draft(&p, x, y, shift) {
                        Some((events, copy)) => {
                            if let Some(e) = events.iter().find(|e| id(&e["id"]) == k) {
                                if shift {
                                    self.notes.velocity = e["velocity"].as_i64();
                                } else if p.edge != 0 {
                                    self.notes.length = e["lengthBeats"].as_f64();
                                }
                            }
                            self.write_notes(events, copy)
                        }
                        None => V::Null,
                    };
                }
            }
            "expression" | "value" => {
                if self.expression_height() == 0 || x < self.left() as f64 {
                    return V::Null;
                }
                let value = self.expression_value(y);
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
            "point" | "localpoint" | "curve" | "autoclip"
                if drag && (p.alt || what.ends_with("point")) =>
            {
                return self
                    .curve_draft(&p, x, y, shift)
                    .map_or(V::Null, |d| self.write_curve(d.region, d.key, d.points));
            }
            "point" | "localpoint" if p.alt || p.clicks >= 2 => {
                self.lane_menu(what, k, &p.target, x as i32, y as i32);
                self.context = None;
                self.timeline_ui.lanes.menu = false;
                return self.lane_action(if p.alt { "laneDrop" } else { "laneValue" }, 0);
            }
            "autoclip" => {
                let clip = find(&self.model["automationClips"], k);
                let start = n(&clip["startBeat"]);
                let len = n(&clip["lengthBeats"]);
                if drag {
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
                if p.clicks >= 2
                    && let Some(value) = self.point_value(id(&clip["laneId"]), y)
                {
                    let mut points = self.curve_points(true, k);
                    let local = (b - start).clamp(0., len);
                    points.push(json!({"beatPosition":local,"value":value,"curve":"linear"}));
                    return self.write_curve(true, k, points);
                }
            }
            "curve" if p.clicks >= 2 && !drag => {
                if find(&self.model["lanes"], k)["type"] != "absolute" {
                    return op(
                        "automation.createClip",
                        json!({"laneId":k,"startBeat":b,"lengthBeats":self.bar()}),
                    );
                }
                let at = if shift { self.beat(x) } else { b };
                if let Some(value) = self.point_value(k, y) {
                    return op(
                        "automation.addPoint",
                        json!({"laneId":k,"beatPosition":at,"value":value,"curve":"linear"}),
                    );
                }
            }
            "vol" | "mixGain" | "fader" | "pan" if drag || p.clicks >= 2 => {
                let field = if what == "pan" { "pan" } else { "volume" };
                let value = self.mix_drag(&p, x, y, shift);
                self.gesture = None;
                return op("tracks.update", json!({"trackId":k,(field):value}));
            }
            "masterFader" | "masterPan" if drag || p.clicks >= 2 => {
                let field = if what == "masterPan" { "pan" } else { "volume" };
                let value = self.mix_drag(&p, x, y, shift);
                self.gesture = None;
                return op("workspace.mix", json!({(field):value}));
            }
            _ if what.starts_with("kit") => return self.kit_release(&p, x, y, shift),
            "device" => return self.release_slot(&p, x, y),
            "track" if self.page == Arrange && (p.ctrl || shift) => {
                self.pick_track(k, shift);
                return V::Null;
            }
            "solo" if p.ctrl => return self.solo_only(k),
            "eqGraph" => return self.eq_up(&p, x, y),
            "soundView" if !drag => return self.sound_press(k as usize, x, y, p.clicks),
            "param" if p.clicks >= 2 => return self.rack_action("rackReset", k as usize),
            "param" if !drag && self.params[k as usize]["scale"] == "boolean" => {
                let v = &self.params[k as usize];
                return self.param_value(
                    k as usize,
                    if n(&v["normalizedValue"]) > 0.5 {
                        n(&v["minValue"])
                    } else {
                        n(&v["maxValue"])
                    },
                );
            }
            "param" if drag => {
                self.gesture = None;
                return self
                    .drag_value(k as usize, dx - dy, shift)
                    .map_or(V::Null, |v| self.param_value(k as usize, v));
            }
            _ => {
                if self.target(x, y) == p.target {
                    if what == "slot" && p.clicks < 2 {
                        return V::Null;
                    }
                    self.nav.clicks = p.clicks;
                    let reply = self.action(&p.target);
                    self.nav.clicks = 0;
                    return reply;
                }
            }
        }
        V::Null
    }

    pub(super) fn drop_drafts(&mut self) {
        self.beats.stroke = None;
        // A width still being turned is written before it is let go.
        if self.eq.turn.is_none() {
            self.eq_drop();
        }
        self.notes.draft = None;
        self.notes.brush = None;
        self.notes.erased.clear();
        self.score_reset();
        self.timeline_ui.draft = None;
        self.timeline_ui.scrub = None;
        self.nav.drag = None;
    }
    /// What a drag in progress would set, for the readout beside the pointer.
    pub(super) fn drag_note(&self) -> Option<String> {
        let (x, y, shift) = self.nav.drag?;
        let p = self.press.as_ref()?;
        if (x - p.x).hypot(y - p.y) <= 3. {
            return None;
        }
        let (what, k) = split(&p.target);
        let at = |beat: f64| self.position_text(beat, self.bar());
        let beats = |v: f64| format!("{} beats", (v * 1000.).round() / 1000.);
        let delta = self.snap((x - p.x) / self.zoom);
        match what {
            "point" | "localpoint" | "curve" | "autoclip" if self.timeline_ui.draft.is_some() => {
                Some(self.timeline_ui.draft.as_ref()?.note.clone())
            }
            "clip" | "autoclip" if self.tool() != 4 && !(p.alt && p.ctrl) => {
                let v = find(
                    &self.model[if what == "clip" {
                        "clips"
                    } else {
                        "automationClips"
                    }],
                    k,
                );
                let (start, length) = (n(&v["startBeat"]), n(&v["lengthBeats"]));
                Some(match p.edge {
                    0 => at((start + delta).max(0.)),
                    -1 => format!(
                        "{}   {}",
                        at((start + delta).max(0.)),
                        beats(length - delta)
                    ),
                    _ => beats((length + delta).max(0.)),
                })
            }
            "note" | "value" => {
                let (events, _) = self.notes.draft.as_ref()?;
                let e = events.iter().find(|e| id(&e["id"]) == k)?;
                Some(if what == "value" && self.expression > 0 {
                    let value = id(&e["value"]) - if self.expression == 2 { 8192 } else { 0 };
                    format!("{value}   {}", at(self.origin() + n(&e["beat"])))
                } else if what == "value" || shift {
                    format!("Velocity {}", id(&e["velocity"]))
                } else if p.edge != 0 {
                    beats(n(&e["lengthBeats"]))
                } else {
                    let name = view::tone(id(&e["note"]).clamp(0, 127) as i32);
                    format!("{name}   {}", at(self.origin() + n(&e["beat"])))
                })
            }
            "playhead" => Some(at(self.timeline_ui.scrub?)),
            "ruler" => {
                let (a, z) = (self.snap(self.beat(p.x)), self.snap(self.beat(x)));
                Some(format!("{} to {}", at(a.min(z)), at(a.max(z))))
            }
            _ => None,
        }
    }
    // The value a level or pan drag starts from. Live moves change the host's copy under it.
    fn mix_origin(&self, what: &str, k: i64) -> Option<f64> {
        let field = match what {
            "pan" | "masterPan" => "pan",
            "fader" | "vol" | "mixGain" | "masterFader" => "volume",
            _ => return None,
        };
        let t = if what.starts_with("master") {
            &self.mix
        } else {
            find(&self.model["tracks"], k)
        };
        Some(n(&t[field]))
    }
    fn mix_drag(&self, p: &Press, x: f64, y: f64, shift: bool) -> f64 {
        let what = split(&p.target).0;
        let from = p.origin.unwrap_or_default();
        if matches!(what, "pan" | "masterPan") {
            if p.clicks >= 2 {
                return 0.;
            }
            return (from + (x - p.x) / if shift { 350. } else { 70. }).clamp(-1., 1.);
        }
        if p.clicks >= 2 {
            return 1.;
        }
        if matches!(what, "vol" | "mixGain") || shift {
            return (from - (y - p.y) / if shift { 500. } else { 100. }).clamp(0., 2.);
        }
        2. * (1. - (y - 255.) / (self.mixer_height() - 12) as f64)
            .clamp(0., 1.)
            .powi(2)
    }
    fn marker_op(&self, mode: &str, beat: f64, name: &str) -> V {
        let m = find(&self.model["markers"], self.marker);
        op(
            "workspace.marker",
            json!({"mode":mode,"id":self.marker,"beat":beat,"name":name,"before":m["name"],"oldBeat":m["beat"]}),
        )
    }
    pub(super) fn action(&mut self, name: &str) -> V {
        self.rebuild = true;
        self.context = None;
        self.slots.menu = None;
        self.notes.menu = None;
        self.eq.menu = false;
        let knob = self.knob.take();
        let name = name.strip_prefix("context_").unwrap_or(name);
        let (what, k) = split(name);
        if let Some(knob) = knob.filter(|_| what.starts_with("knob")) {
            return self.knob_action(what, knob);
        }
        if self.hands_over(name) {
            return V::Null;
        }
        if what == "loadingToggle" && !self.notices.data.is_object() {
            self.loading.compact = !self.loading.compact;
            return V::Null;
        }
        if self.notices.data.is_object() {
            return self.notice_action(name);
        }
        if self.projects.open || what == "agentProjects" {
            return self.projects_action(what, k);
        }
        if self.plugins.data.is_object() || what == "pluginOpen" {
            return self.plugins.action(what, k as usize);
        }
        if self.catalog.is_array() {
            return self.gallery_action(what, k as usize);
        }
        if self.parameter_draft.data.is_object() {
            return self.parameter_draft.action(
                what,
                k as usize,
                parameters::Parameters::capacity(self.h),
            );
        }
        if what == "cfgOpen" && self.device.is_object() {
            return op(
                "workspace.parameters",
                json!({"mode":"open","devicePath":self.device}),
            );
        }
        if self.gain.visible {
            return self
                .gain
                .action(what, k as usize, yes(&self.transport["playing"]));
        }
        if what == "gainOpen" {
            return op("workspace.gain", json!({"mode":"open","track":self.track}));
        }
        if matches!(what, "agentLocate" | "agentJump") {
            self.locate_agent();
            return V::Null;
        }
        if let Some(command) = what.strip_prefix("live")
            && self.activity.is_object()
            && matches!(command, "Pause" | "Resume" | "Stop" | "Allow")
        {
            return op("workspace.live", json!({"command":command.to_lowercase()}));
        }
        if self.models.data.is_object() || what == "modelOpen" {
            return self.models.action(what, k as usize);
        }
        if self.controllers.data.is_object() || what == "ctlOpen" {
            return self.controllers.action(what, k as usize);
        }
        if self.clients.data.is_object() || what == "clientOpen" {
            return self.client_action(what, k as usize);
        }
        if self.providers.is_object() || what == "providerOpen" {
            return self.provider_action(what, k as usize);
        }
        if self.recorder.visible() || what == "monoOpen" {
            return self.recorder.action(what);
        }
        if self.music.open || what == "musicOpen" {
            return self.music_action(what, k as usize);
        }
        if what.starts_with("sound") {
            return self.sound_action(what, k);
        }
        if what == "miniScope" {
            self.switch(Sound);
            return V::Null;
        }
        if what.starts_with("flow") {
            return self.flow_action(what, k);
        }
        if self.timeline_ui.scales || what == "scaleOpen" {
            return self.scale_action(what, k);
        }
        if self.timeline_ui.palette || what == "editTool" {
            if what == "editTool" && (0..=4).contains(&k) {
                if self.page == Notes {
                    self.timeline_ui.notes = Some(k as usize);
                } else {
                    self.timeline_ui.arrange = k as usize;
                }
            }
            self.timeline_ui.palette = false;
            return V::Null;
        }
        if self.modulation.open || what == "modOpen" {
            return self.modulation_action(what, k as usize);
        }
        if self.recent.data.is_object() || what == "recentOpen" {
            return self.recent_action(what);
        }
        if self.console.data.is_object() || what == "chatOpen" {
            return self.console_action(name);
        }
        if self.wave.clip.is_some() {
            return self.wave_action(what, k as usize);
        }
        if self.studio.data.is_object() || what.starts_with("studio") {
            return self.studio_action(what, k as usize);
        }
        if self.library.open || what == "samples" {
            self.library.twice = self.nav.clicks >= 2;
            return self.library_action(
                if what == "libExit" { "libClose" } else { what },
                k as usize,
            );
        }
        if what.starts_with("bw") {
            return self.browser_action(what, k);
        }
        if what.starts_with("eq") {
            return self.eq_action(what, k);
        }
        if what.starts_with("beat") {
            return self.beat_action(what, k);
        }
        if what.starts_with("dock") || what == "popout" {
            return self.dock_action(what, k);
        }
        if what == "foldTrack" {
            self.fold_track(k);
            return V::Null;
        }
        if what == "soloAll" {
            return self.solo_all();
        }
        if matches!(what, "busNew" | "sendNew" | "sendTo") {
            return self.bus_action(what, k);
        }
        if what == "autoGroup" {
            let set = if self.page == Arrange {
                &mut self.timeline_ui.lanes.open
            } else {
                &mut self.timeline_ui.lanes.closed
            };
            if !set.remove(&k) {
                set.insert(k);
            }
            self.scroll = self.scroll.min(self.row_layout().max);
            return V::Null;
        }
        if what == "laneOptions" || (what == "newlane" && matches!(self.page, Automation | Arrange))
        {
            let top = if what == "laneOptions" {
                self.doc
                    .element_by_id(name)
                    .and_then(|node| self.doc.element_rect(node))
                    .map_or(130, |r| r.y as i32)
            } else {
                130
            };
            self.lane_menu(what, k, name, 11, top);
            return V::Null;
        }
        if what.starts_with("lane") && what != "lane" {
            return self.lane_action(what, k);
        }
        if what.starts_with("slot") && what != "slot" {
            return self.slot_action(what, k);
        }
        if what.starts_with("perf") {
            return self.performance_action(what);
        }
        if what.starts_with("node") {
            return self.graph_action(what, k as usize);
        }
        if what == "loadIR" && self.rack.panel.open {
            return self.library_action("loadIR", 0);
        }
        if what.starts_with("seq") && self.rack.panel.open {
            return self.seq_action(what, k as usize);
        }
        if what.starts_with("zone") && self.rack.panel.open {
            return self.zone_action(what, k as usize);
        }
        if what.starts_with("panel") {
            return self.panel_action(what, k as usize);
        }
        if what == "giveStone" {
            return self.give_stone(k);
        }
        if what.starts_with("shop") {
            return self.shop_action(what, k as usize);
        }
        if what.starts_with("score") {
            return self.score_action(what);
        }
        if what.starts_with("blend") {
            return self.blend_action(what, k as usize);
        }
        if what.starts_with("riff") {
            return self.riff_action(what, k);
        }
        if what.starts_with("stone") {
            return self.stone_action(what, k as usize);
        }
        if what.starts_with("kit") {
            return self.kit_action(what, k);
        }
        if what.starts_with("rack") {
            return self.rack_action(what, k as usize);
        }
        if self.prefs.is_some() {
            return self.preference_action(what, k as usize);
        }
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
        if d.is_object()
            && id(&d["trackId"]) != self.track
            && (what == "device" || (what == "open" && d["format"] == "internal"))
        {
            let then = slots::Then::Action(format!("{what}{k}"));
            return self.choose_track(id(&d["trackId"]), then);
        }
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
            "chop" | "joinnotes" | "legatonotes" | "halfnotes" | "doublenotes" => {
                return self.reshape(what, k);
            }
            "step" if self.page == Notes => return self.roll_action("rollGrid", 0),
            "rollTool" | "rollSplit" | "rollEdit" | "gridTo" | "hearNotes" => {
                return self.roll_action(what, k);
            }
            "fitNotes" => self.fit_notes(4.),
            "ghostNotes" => {
                self.timeline_ui.ghosts = !self.timeline_ui.ghosts;
                self.rebuild = true;
            }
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
            "fold" | "expandLane" => {
                if self.page != Automation {
                    self.switch(Automation);
                }
                self.folded = !self.folded;
            }
            "songScope" => {
                if self.page != Arrange {
                    self.switch(Arrange);
                }
                self.song_pending = true;
                return op("workspace.scope", json!({}));
            }
            "menu" => return op("workspace.menu", json!({})),
            "invoke" => {
                self.editing = None;
                let item = &self.menu[k as usize];
                let code = id(&item["id"]);
                match code {
                    918274 => return self.action("monoOpen"),
                    918273 => return self.action("ost"),
                    300..=302 => {
                        if self.page != Arrange {
                            self.switch(Arrange);
                        }
                        return self.dock_action("dockShow", code - 300);
                    }
                    305 => {
                        if self.page != Arrange {
                            self.switch(Arrange);
                        }
                        return self.dock_action("dockManager", 0);
                    }
                    299 => return preferences::request("general"),
                    111 => return project::open("audio"),
                    112 => return project::open("midi"),
                    116 => return project::open("settings"),
                    117 => return project::open("recovery"),
                    330 => self.switch(Arrange),
                    331 => self.switch(Steps),
                    332 => self.switch(Notes),
                    333 => return self.action("browse"),
                    334 => self.switch(Mix),
                    335 => self.switch(Devices),
                    503 => return self.action("musicOpen"),
                    422 => return self.action("addMarker"),
                    336 => return self.action("instrument"),
                    337 => self.switch(Automation),
                    339 | 0x4015 => {
                        self.timeline_ui.notes = None;
                        return op("workspace.invoke", json!({"index":k}));
                    }
                    338 | 0x4013 => return self.action("fold"),
                    0x4016 => return self.action("chatOpen"),
                    0x200c | 425 => return self.action("recentOpen"),
                    0x4019 => return studio::open("layouts"),
                    0x401a => return studio::open("history"),
                    0x401b => return self.action("studioFocus"),
                    700 | 0x5000 => return studio::open("help"),
                    0x4018 => return self.action("samples"),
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
                        return op("workspace.invoke", json!({"index":k}));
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
                    0x6000 => preferences::request("general"),
                    0x6001 => preferences::request("hardware"),
                    5 => project::open("audio"),
                    7 => project::open("settings"),
                    9 => project::open("midi"),
                    _ => cmd(k as i32),
                };
            }
            "recentProject" => return self.recent_action("recentOpen"),
            "chatProject" => return self.console_action("chatOpen"),
            "guide" | "projectHelp" => return studio::open("help"),
            "history" | "projectHistory" => return studio::open("history"),
            "layouts" | "projectLayouts" => return studio::open("layouts"),
            "shortcuts" => return preferences::request("keys"),
            "recover" => return project::open("recovery"),
            "classic" => return op("workspace.classic", json!({})),
            "ost" => return op("workspace.ost", json!({})),
            "save" | "saveCopy" => return cmd(if self.external.is_object() { 4 } else { 3 }),
            "reloadDisk" if yes(&self.external["reload"]) => {
                return op(
                    "workspace.reload",
                    json!({"generation":self.external["generation"]}),
                );
            }
            "click" => return cmd(0x200d),
            "signature" => return project::open("settings"),
            "masterMute" => {
                return op("workspace.mix", json!({"muted":!yes(&self.mix["muted"])}));
            }
            "masterSound" => return self.action("miniScope"),
            "masterEntry" => {
                self.gain_track = Some(MASTER);
                self.query.clear();
                self.editing = Some("Master  /  Gain in dB".into());
            }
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
            "addMarker" => return self.marker_op("add", n(&self.transport["positionBeats"]), ""),
            "hereMarker" => return self.marker_op("add", self.marker_beat, ""),
            "deleteMarker" => return self.marker_op("delete", 0., ""),
            "nameMarker" => {
                self.query.clear();
                self.editing = Some("Marker name".into());
            }
            "gainEntry" if !t.is_null() => {
                self.gain_track = Some(k);
                self.query.clear();
                self.editing = Some(format!("{}  /  Gain in dB", s(&t["name"])));
            }
            "trackKind" if (0..=2).contains(&k) => self.timeline_ui.track_type = k as usize,
            "createInstrument" if self.editing.as_deref() == Some("New track") => {
                self.timeline_ui.track_type = 0;
                self.timeline_ui.after_create = Some(-1);
                return self.action("accept");
            }
            "tempo" | "rename" | "renameclip" | "search" | "newtrack" => {
                if what == "newtrack" {
                    self.timeline_ui.track_type = 0;
                    self.timeline_ui.after_create = None;
                }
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
                    Some(label) if label.ends_with("  /  Gain in dB") => {
                        if let Some(track) = self.gain_track.take()
                            && (track == MASTER || !find(&self.model["tracks"], track).is_null())
                            && let Ok(db) = q.parse::<f64>()
                            && (-100.0..=6.021).contains(&db)
                        {
                            let v = if db <= -100. {
                                0.
                            } else {
                                10f64.powf(db / 20.).min(2.)
                            };
                            if track == MASTER {
                                return op("workspace.mix", json!({"volume":v}));
                            }
                            return op("tracks.update", json!({"trackId":track,"volume":v}));
                        }
                        self.status = "Enter a gain from -100 to +6 dB.".into();
                    }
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
                    Some("Marker name") if !q.is_empty() => {
                        return self.marker_op(
                            "update",
                            n(&find(&self.model["markers"], self.marker)["beat"]),
                            q,
                        );
                    }
                    Some("Track name") if !q.is_empty() => {
                        return op("tracks.update", json!({"trackId":self.track,"name":q}));
                    }
                    Some("New track") => {
                        let kind = self.timeline_ui.track_type;
                        let name = if q.is_empty() {
                            format!(
                                "{} {}",
                                ["Track", "Group", "Aux"][kind],
                                rows(&self.model["tracks"]).len() + 1
                            )
                        } else {
                            q.to_string()
                        };
                        return op(
                            "tracks.create",
                            json!({"type":(["audio","group","aux"][kind]),"name":name}),
                        );
                    }
                    Some(mode @ ("Rack name" | "Chain name" | "Rename chain" | "Zone value")) => {
                        let action = self.graph_submit(mode, q);
                        if action.is_null() {
                            self.status = "Enter a valid name or zone value.".into();
                        }
                        return action;
                    }
                    Some(mode @ ("Scene name" | "Follow delay (beats)" | "Follow loop count")) => {
                        let action = self.performance_submit(mode, q);
                        if action.is_null() {
                            self.status = "Enter a valid scene name or follow value.".into();
                        }
                        return action;
                    }
                    Some(
                        mode @ ("Region name" | "Loop length (beats)" | "Point value (0 - 1)"),
                    ) => {
                        let action = self.lane_submit(mode, q);
                        if action.is_null() {
                            self.status = "Check the automation value and range.".into();
                        }
                        return action;
                    }
                    Some("Pattern value") => {
                        let result = self.seq_submit(q);
                        if result.is_null() {
                            self.status = "Enter a valid step value.".into();
                        }
                        return result;
                    }
                    Some("Sound name" | "Recording name") => {
                        let name = q.to_string();
                        return self.shop_named(&name);
                    }
                    Some("Sample zone value") => {
                        let cmd = self.zone_submit(q);
                        if cmd.is_null() {
                            self.status = "Enter a value within the zone range.".into();
                        }
                        return cmd;
                    }
                    Some("Parameter value") => {
                        if let Ok(value) = q.parse::<f64>() {
                            return self.param_value(self.rack.param, value);
                        }
                        self.status = "Enter a number in the parameter's displayed units.".into();
                    }
                    Some("Search") => {
                        self.rack.panel.section = 0;
                        self.side_scroll = 0;
                        return op(
                            "devices.listParameters",
                            json!({"devicePath":self.device,"query":q,"assignedOnly":true}),
                        );
                    }
                    _ => {}
                }
            }
            "track" => {
                self.graph = Default::default();
                self.catalog = V::Null;
                self.group.clear();
                self.timeline_ui.picked.clear();
                self.track = k;
                self.clip = -1;
                self.notes.reset();
                self.side_scroll = 0;
                self.rack = Default::default();
                self.params = V::Null;
                self.device = V::Null;
                return select(Some(k), None);
            }
            "source" => return self.open_source(k),
            "mute" | "arm" | "solo" => {
                let field = match what {
                    "mute" => "muted",
                    "arm" => "recordArmed",
                    _ => "soloed",
                };
                if let Some(all) = self.switch_picked(k, field) {
                    return all;
                }
                return op(
                    "tracks.update",
                    json!({"trackId":k,(field):!yes(&t[field])}),
                );
            }
            "waveEdit" if self.clip()["type"] == "audio" => {
                self.wave.clip = Some(self.clip);
                self.status.clear();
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
            "instrument" => {
                if let Some(i) = rows(&self.model["devices"])
                    .iter()
                    .position(|d| id(&d["trackId"]) == self.track && yes(&d["instrument"]))
                {
                    return self.action(&format!("open{i}"));
                }
                self.status = "Select a track with an instrument.".into();
            }
            "open" if self.is_grid(d) => return self.kit_open(k as usize, None),
            "open" if d["format"] == "internal" => {
                let from = self.page;
                if from != Devices {
                    self.switch(Devices);
                    self.slots.back = Some(from);
                }
                let request = self.action(&format!("device{k}"));
                self.rack.panel.open = true;
                return request;
            }
            "open" => return op("devices.openEditor", json!({"devicePath":d["devicePath"]})),
            "bypass" => {
                return op(
                    "devices.setBypassed",
                    json!({"devicePath":d["devicePath"],"bypassed":!yes(&d["bypassed"])}),
                );
            }
            "device" => {
                self.graph = Default::default();
                self.catalog = V::Null;
                self.kit.open = false;
                self.rack = Default::default();
                self.side_scroll = 0;
                self.slots.page = 0;
                self.params = V::Null;
                self.device = d["devicePath"].clone();
                return op(
                    "devices.listParameters",
                    json!({"devicePath":self.device,"assignedOnly":true}),
                );
            }
            "browse" | "quickInstrument" | "quickEffect" => {
                self.graph = Default::default();
                let slot = self.instrument_slot();
                let (filter, replace) = match what {
                    "quickInstrument" => (1, slot),
                    "quickEffect" => (2, None),
                    _ => (0, None),
                };
                return self.request_gallery(filter, replace);
            }
            "quickTrack" | "startTrack" => return self.action("newtrack"),
            "startInstrument" => {
                self.action("newtrack");
                return self.action("createInstrument");
            }
            "startSamples" => return self.action("samples"),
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
