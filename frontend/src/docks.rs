// SPDX-License-Identifier: GPL-3.0-or-later
use super::*;
use view::PageMarkup;
#[derive(Default)]
pub(super) struct Docks {
    pub detached: bool,
    pub manager: bool,
    pub tab: usize,
    pub scroll: usize,
}
impl Workspace {
    pub(super) fn left(&self) -> i32 {
        match self.page {
            Notes => 78,
            Arrange if self.model["preferences"]["ShowLeftPanel"] == false => 54,
            Arrange => {
                (id(&self.model["leftWidth"]) as i32).clamp(210, (self.w / 3).clamp(210, 640))
            }
            _ => 210,
        }
    }
    pub(super) fn side(&self) -> i32 {
        if self.page == Arrange
            && !self.track().is_null()
            && self.w >= 960
            && self.model["preferences"]["ShowRightPanel"] != false
        {
            (id(&self.model["rightWidth"]) as i32).clamp(238, (self.w / 3).clamp(238, 640))
        } else {
            0
        }
    }
    pub(super) fn bottom(&self) -> i32 {
        let full = self.h - 31;
        if self.page != Arrange {
            return full;
        }
        if self.docks.manager {
            return 96;
        }
        // Docked windows replace the lower panel.
        if self.pane()
            || self.track().is_null()
            || self.h < 460
            || !yes(&self.model["preferences"]["ShowBottomPanel"])
        {
            return full;
        }
        full - self.model["lowerHeight"]
            .as_i64()
            .unwrap_or(166)
            .clamp(118, ((self.h - 240).min(720)) as i64) as i32
    }
    pub(super) fn resize_panel(&self, key: &str, x: f64, y: f64) -> V {
        let args = match key {
            "sizeLeft" => json!({"left":(x as i32).clamp(210,(self.w/3).max(210))}),
            "sizeRight" => json!({"right":(self.w-x as i32).clamp(238,(self.w/3).max(238))}),
            _ => json!({"bottom":(self.h-31-y as i32).clamp(118,(self.h-240).max(118))}),
        };
        op("workspace.layout", args)
    }
    pub(super) fn dock_action(&mut self, what: &str, k: i64) -> V {
        self.rebuild = true;
        match what {
            "popout" => {
                let page = PAGES.iter().position(|p| p.0 == self.page).unwrap_or(0);
                return op(
                    "workspace.detach",
                    json!({"page":page,"title":PAGES[page].1}),
                );
            }
            "dockShow" => {
                let (name, field, default) = [
                    ("headers", "ShowLeftPanel", true),
                    ("inspector", "ShowRightPanel", true),
                    ("lower", "ShowBottomPanel", false),
                ][k as usize];
                self.docks.manager = false;
                return op(
                    "workspace.layout",
                    json!({(name):!self.model["preferences"][field].as_bool().unwrap_or(default)}),
                );
            }
            "dockTab" => {
                self.docks.tab = k as usize;
                self.docks.scroll = if k == 4 {
                    rows(&self.model["tracks"])
                        .iter()
                        .position(|t| t["id"] == self.track)
                        .unwrap_or(0)
                        .saturating_sub(1)
                } else {
                    0
                };
            }
            "dockManager" => {
                self.docks.manager = !self.docks.manager;
                self.docks.tab = 1;
                self.docks.scroll = 0;
            }
            "dockAdd" => return self.action("browse"),
            "dockInstrument" => return self.action("quickInstrument"),
            "dockEffect" => return self.action("quickEffect"),
            "dockEq" => return self.action("eqAdd"),
            "dockNotes" => self.switch(Notes),
            "dockGo" => {
                self.docks.scroll =
                    (self.docks.scroll as isize + if k == 0 { -1 } else { 1 }).max(0) as usize;
            }
            "dockRoute" => return self.action(&format!("route{k}")),
            "dockTrack" => return self.action(&format!("track{k}")),
            "dockMute" => return self.action(&format!("mute{k}")),
            "dockSolo" => return self.action(&format!("solo{k}")),
            "dockArm" => return self.action(&format!("arm{k}")),
            _ => {}
        }
        V::Null
    }
    fn dock_mixer(&self, b: &mut PageMarkup, top: i32, bottom: i32) {
        let tracks = rows(&self.model["tracks"]);
        let count = ((self.w - 16) / 152).max(1) as usize;
        let start = self.docks.scroll.min(tracks.len().saturating_sub(count));
        let width = (self.w - 16) / count as i32;
        for (i, t) in tracks.iter().skip(start).take(count).enumerate() {
            let x = 10 + i as i32 * width;
            let k = id(&t["id"]);
            b.add(
                &format!("dockTrack{k}"),
                if k == self.track { "lit" } else { "item" },
                (x, top, width - 6, 26),
                s(&t["name"]),
                &format!("border-left:3px solid {}", view::tint(t)),
            );
            let half = (width - 10) / 2;
            b.item(
                &format!("mixGain{k}"),
                (x, top + 31, half, 28),
                &view::db(self.strip_value(t, "volume")),
            );
            b.item(
                &format!("pan{k}"),
                (x + half + 4, top + 31, half, 28),
                &format!("Pan {}", view::pan(self.strip_value(t, "pan"))),
            );
            if bottom - top >= 92 {
                for (dx, name, field, label, lit) in [
                    (0, "dockMute", "muted", "M", "mutedSwitch"),
                    (48, "dockSolo", "soloed", "S", "soloSwitch"),
                ] {
                    b.add(
                        &format!("{name}{k}"),
                        if yes(&t[field]) { lit } else { "switch" },
                        (x + dx, top + 64, 44, 26),
                        label,
                        "",
                    );
                }
                b.button(
                    &format!("chain{k}"),
                    (x + 96, top + 64, width - 102, 26),
                    "FX",
                    false,
                );
            }
            if bottom - top >= 124 {
                b.button(
                    &format!("dockRoute{k}"),
                    (x, top + 96, width - 6, 26),
                    "Routing",
                    false,
                );
            }
        }
    }
    fn dock_chain(&self, b: &mut PageMarkup, top: i32, bottom: i32) {
        b.text("title", (16, top, 132, 26), s(&self.track()["name"]));
        if bottom - top >= 125 {
            b.adder(
                "dockInstrument",
                (16, top + 32, 134, 28),
                if self.instrument_slot().is_some() {
                    "Swap instrument"
                } else {
                    "+ Instrument"
                },
            );
            b.adder("dockEffect", (16, top + 65, 84, 28), "+ Effect");
            b.adder("dockEq", (105, top + 65, 45, 28), "EQ");
            b.hint("dockEq", "Open this track's EQ, or add one");
        } else {
            b.adder("dockAdd", (16, top + 29, 134, 27), "+ Device");
        }
        let devices = self.track_devices(self.track);
        // Hold this space open, so selecting a device never moves the others.
        let height = (bottom - top).min(128);
        // A tall window has room for the controls under the chain.
        let below = self.pane() && bottom - top >= height + 120;
        let pane = if self.w >= 900 && !below {
            (self.w * 27 / 100).min(520)
        } else {
            0
        };
        let end = self.w - pane - 14;
        let offset = self.docks.scroll.min(devices.len().saturating_sub(1));
        let mut x = 170;
        for (i, d) in devices.into_iter().skip(offset) {
            if x + 160 > end {
                break;
            }
            if d["devicePath"]["section"] != "postFx" && !yes(&d["postFx"]) {
                self.slot_key_button(
                    b,
                    &format!("slotBefore{i}_dock"),
                    "gap",
                    (x - 17, top, 15, height),
                    "+",
                    &format!("Insert before {}", s(&d["name"])),
                );
            }
            self.device_module(b, i, (x, top, 160, height));
            x += 178;
        }
        if x + 28 <= end {
            self.slot_key_button(
                b,
                &format!("slotAdd{}_dock", self.track),
                "emptySlot",
                (x - 1, top, (end - x).min(74), height),
                "+",
                "Add a device at the end",
            );
        }
        if below {
            let top = top + height + 14;
            self.slot_controls(b, (18, top, self.w - 36, bottom - top));
        }
        if pane > 0 {
            b.add(
                "",
                "nohit",
                (end + 6, top, 1, height),
                "",
                "background:#314053",
            );
            self.slot_controls(b, (end + 18, top, pane - 18, bottom - top));
        }
    }
    pub(super) fn draw_docks(&self, b: &mut PageMarkup) {
        let footer = self.h - 28;
        let pane = self.pane();
        if !pane {
            b.button(
                "popout",
                (self.w - 98, footer, 88, 24),
                if self.docks.detached {
                    "Close view"
                } else {
                    "Pop out"
                },
                false,
            );
        }
        if self.page != Arrange {
            return;
        }
        for (i, (label, enabled)) in [
            ("Headers", self.left() > 54),
            ("Inspector", self.side() > 0),
            ("Lower", self.bottom() < self.h - 31),
        ]
        .into_iter()
        .enumerate()
        {
            if !pane && (self.activity.is_object() || self.external.is_object()) && self.w < 965 {
                continue;
            }
            if pane && (i == 2 || self.w < 560 || self.docks.manager) {
                continue;
            }
            if i > 0 && self.track().is_null() {
                continue;
            }
            if (i == 1 && self.w < 960) || (i == 2 && self.h < 460) {
                continue;
            }
            b.add(
                &format!("dockShow{i}"),
                if enabled { "lit" } else { "control" },
                (
                    self.w - if pane { 182 } else { 362 } + i as i32 * 87,
                    footer,
                    82,
                    24,
                ),
                label,
                "",
            );
        }
        let y = self.bottom();
        if !self.docks.manager {
            if self.left() > 54 {
                b.add(
                    "sizeLeft",
                    "splitter",
                    (self.left() - 5, 128, 5, y - 128),
                    "",
                    "",
                );
            }
            if self.side() > 0 {
                b.add("sizeRight", "splitter", (self.end(), 96, 5, y - 96), "", "");
            }
        }
        if y >= self.h - 31 {
            return;
        }
        b.add(
            "dockPanel",
            "bar",
            (0, y, self.w, self.h - 31 - y),
            "",
            "background:#111b28",
        );
        if !self.docks.manager {
            b.add("sizeBottom", "splitter", (0, y, self.w, 5), "", "");
        }
        if pane {
            return self.dock_chain(b, y + 8, self.h - 34);
        }
        let tab_width = ((self.w - 212) / 5).clamp(60, 105);
        for (i, name) in [
            if tab_width < 97 {
                "Chain"
            } else {
                "Device chain"
            },
            "Tracks",
            "Clip",
            "Flow",
            "Mixer",
        ]
        .iter()
        .enumerate()
        {
            b.add(
                &format!("dockTab{i}"),
                if i == self.docks.tab { "tab on" } else { "tab" },
                (11 + i as i32 * tab_width, y + 10, tab_width - 5, 26),
                name,
                "",
            );
        }
        b.button(
            "dockManager",
            (self.w - 119, y + 10, 105, 26),
            if self.docks.manager {
                "Restore"
            } else {
                "Track list"
            },
            false,
        );
        let top = y + 45;
        let bottom = self.h - 34;
        if self.docks.tab == 3 {
            return self.draw_flow(b, true);
        }
        if self.docks.tab != 2 {
            b.button("dockGo0", (self.w - 197, y + 10, 32, 26), "<", false);
            b.button("dockGo1", (self.w - 161, y + 10, 32, 26), ">", false);
        }
        if self.docks.tab == 4 {
            return self.dock_mixer(b, top, bottom);
        }
        if self.docks.tab == 1 {
            let tracks = rows(&self.model["tracks"]);
            let offset = self.docks.scroll.min(tracks.len().saturating_sub(1));
            for (row, t) in tracks.iter().skip(offset).enumerate() {
                let y = top + row as i32 * 37;
                if y + 32 > bottom {
                    break;
                }
                let k = id(&t["id"]);
                b.add(
                    &format!("dockTrack{k}"),
                    if self.track == k { "lit" } else { "item" },
                    (12, y, self.w - 402, 31),
                    s(&t["name"]),
                    "",
                );
                b.add(
                    "",
                    "nohit",
                    (12, y, 4, 31),
                    "",
                    &format!("background:{}", view::tint(t)),
                );
                for (i, (key, label, field)) in [
                    ("dockMute", "Mute", "muted"),
                    ("dockSolo", "Solo", "soloed"),
                    ("dockArm", "Arm", "recordArmed"),
                ]
                .iter()
                .enumerate()
                {
                    b.button(
                        &format!("{key}{k}"),
                        (self.w - 384 + i as i32 * 65, y, 60, 31),
                        label,
                        yes(&t[*field]),
                    );
                }
                b.button(
                    &format!("dockRoute{k}"),
                    (self.w - 188, y, 73, 31),
                    "I/O",
                    false,
                );
                b.button(
                    &format!("chain{k}"),
                    (self.w - 109, y, 97, 31),
                    "Devices",
                    false,
                );
            }
        } else if self.docks.tab == 0 {
            self.dock_chain(b, top, bottom);
        } else if self.clip >= 0 {
            let clip = self.clip();
            b.text("title", (18, top, self.w - 44, 26), s(&clip["name"]));
            b.text(
                "muted",
                (18, top + 25, self.w - 325, 28),
                &format!(
                    "Start {:.2}     Length {:.2} beats     {} notes",
                    n(&clip["startBeat"]),
                    n(&clip["lengthBeats"]),
                    rows(&clip["notes"]).len()
                ),
            );
            b.button(
                "renameclip",
                (self.w - 298, top + 25, 88, 28),
                "Rename",
                false,
            );
            b.button(
                "toggleclip",
                (self.w - 204, top + 25, 91, 28),
                if yes(&clip["enabled"]) {
                    "Disable"
                } else {
                    "Enable"
                },
                false,
            );
            if clip["type"] == "midi" {
                b.button("dockNotes", (self.w - 107, top + 25, 91, 28), "Notes", true);
            }
        } else {
            b.text(
                "muted",
                (18, top, self.w - 48, 31),
                "Select a clip to inspect its timing.",
            );
        }
    }
}
