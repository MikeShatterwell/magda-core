// SPDX-License-Identifier: GPL-3.0-or-later
use super::*;
use view::PageMarkup;

const TABS: [(&str, &str); 4] = [
    ("controllers", "My devices"),
    ("profiles", "Add profile"),
    ("scripts", "Lua scripts"),
    ("factory", "Bundled scripts"),
];
#[derive(Default)]
pub(super) struct Controllers {
    pub data: V,
    tab: usize,
    index: usize,
    input: String,
    output: String,
    confirm: String,
}
impl Controllers {
    fn entries(&self) -> &[V] {
        rows(&self.data[TABS[self.tab].0])
    }
    fn current(&self) -> &V {
        self.entries().get(self.index).unwrap_or(&V::Null)
    }
    pub fn receive(&mut self, data: V) {
        let id = s(&self.current()["id"]).to_owned();
        self.data = data;
        self.index = self
            .entries()
            .iter()
            .position(|e| e["id"] == id)
            .unwrap_or(0);
        self.reset();
    }
    fn reset(&mut self) {
        self.input = s(&self.current()["input"]).into();
        self.output = s(&self.current()["output"]).into();
        self.confirm.clear();
    }
    fn next(&mut self, delta: isize) {
        self.index = self
            .index
            .saturating_add_signed(delta)
            .min(self.entries().len().saturating_sub(1));
        self.reset();
    }
    fn step(&self, field: &str, value: &str, reverse: bool) -> String {
        let ports = rows(&self.data[field]);
        if ports.is_empty() {
            return String::new();
        }
        let i = ports.iter().position(|p| p["id"] == value).unwrap_or(0);
        let j = (i + if reverse { ports.len() - 1 } else { 1 }) % ports.len();
        s(&ports[j]["id"]).into()
    }
    fn port(&self, field: &str, value: &str) -> String {
        rows(&self.data[field])
            .iter()
            .find(|p| p["id"] == value)
            .map_or_else(|| "Missing port".into(), |v| s(&v["name"]).into())
    }
    fn request(&self, mode: &str) -> V {
        op(
            "workspace.controllers",
            json!({"mode":mode,"section":TABS[self.tab].0,"id":self.current()["id"],"input":self.input,"output":self.output,"version":self.data["version"],"scripts":self.tab>=2}),
        )
    }
    pub fn action(&mut self, key: &str, i: usize) -> V {
        let confirmed = self.confirm == key;
        self.confirm.clear();
        match key {
            "ctlOpen" => {
                *self = Self::default();
                return self.request("open");
            }
            "ctlRefresh" => return self.request("open"),
            "ctlClose" | "ctlOutside" => *self = Self::default(),
            "ctlTab" if i < 4 => {
                self.tab = i;
                self.index = 0;
                self.reset();
            }
            "ctlNext" => self.next(1),
            "ctlPrev" => self.next(-1),
            "ctlSelect" if i < self.entries().len() => {
                self.index = i;
                self.reset();
            }
            "ctlFolder" => return self.request("folder"),
            "ctlIn" => self.input = self.step("inputs", &self.input, i == 0),
            "ctlOut" => self.output = self.step("outputs", &self.output, i == 0),
            "ctlRemove" | "ctlAction" | "ctlAssign" if !self.current().is_null() => {
                if !confirmed {
                    self.confirm = key.into();
                    return V::Null;
                }
                let mode = match key {
                    "ctlRemove" => "remove",
                    "ctlAssign" => "assign",
                    _ => match self.tab {
                        0 if yes(&self.current()["enabled"]) => "disable",
                        0 => "enable",
                        2 if yes(&self.current()["active"]) => "stop",
                        2 => "load",
                        _ => "add",
                    },
                };
                return self.request(mode);
            }
            _ => {}
        }
        V::Null
    }
    pub fn input(&mut self, e: &V) -> V {
        match s(&e["key"]).to_lowercase().as_str() {
            "escape" if !self.confirm.is_empty() => self.confirm.clear(),
            "escape" => *self = Self::default(),
            "up" | "cursor up" => self.next(-1),
            "down" | "cursor down" => self.next(1),
            _ if e["kind"] == "wheel" => self.next(if n(&e["dy"]) > 0. { -1 } else { 1 }),
            _ => {}
        }
        V::Null
    }
    pub fn draw(&self, b: &mut PageMarkup, width: i32, height: i32) {
        b.controls.clear();
        let (w, h) = ((width - 32).min(930), (height - 32).min(535));
        let (x, y) = ((width - w) / 2, (height - h) / 2);
        let (l, r, bottom) = (x + 18, x + w - 18, y + h);
        b.add(
            "ctlOutside",
            "",
            (0, 0, width, height),
            "",
            "background:#050a13b8",
        );
        b.add("ctlSheet", "sheet", (x, y, w, h), "", "");
        b.text("sheetTitle", (l, y + 10, w - 302, 32), "MIDI controllers");
        b.button("ctlFolder", (r - 260, y + 12, 94, 28), "Show folder", false);
        b.button("ctlRefresh", (r - 159, y + 12, 81, 28), "Refresh", false);
        b.button("ctlClose", (r - 71, y + 12, 71, 28), "Close", false);
        let tw = (w - 30) / 4;
        for (i, (_, name)) in TABS.iter().enumerate() {
            b.add(
                &format!("ctlTab{i}"),
                if self.tab == i { "tab on" } else { "tab" },
                (l + i as i32 * tw, y + 52, tw - 6, 30),
                name,
                "",
            );
        }
        let items = self.entries();
        let list_w = (w * 36 / 100).min(305);
        let left = l + list_w + 15;
        let rw = r - left;
        let cap = ((h - 174) / 33).max(1) as usize;
        let start = self
            .index
            .saturating_sub(cap / 2)
            .min(items.len().saturating_sub(cap));
        for (j, (i, v)) in items.iter().enumerate().skip(start).take(cap).enumerate() {
            b.add(
                &format!("ctlSelect{i}"),
                if self.index == i { "item lit" } else { "item" },
                (l, y + 96 + j as i32 * 33, list_w, 29),
                s(&v["name"]),
                "",
            );
        }
        if items.is_empty() {
            b.text(
                "muted",
                (l, y + 100, w - 36, 34),
                [
                    "Choose Add profile to set up a MIDI controller.",
                    "No controller profiles found. Check the folder and refresh.",
                    "No Lua scripts enabled. Choose Bundled scripts or open the folder.",
                    "No more bundled scripts available.",
                ][self.tab],
            );
        } else {
            let row = self.current();
            b.button("ctlPrev", (l, bottom - 77, 34, 27), "<", false);
            b.text(
                "muted",
                (l + 44, bottom - 77, list_w - 83, 27),
                &format!("{} of {}", self.index + 1, items.len()),
            );
            b.button(
                "ctlNext",
                (l + list_w - 34, bottom - 77, 34, 27),
                ">",
                false,
            );
            b.text("title", (left, y + 92, rw, 25), s(&row["name"]));
            b.text("muted", (left, y + 117, rw, 24), s(&row["detail"]));
            if self.tab.is_multiple_of(2) {
                for (j, (name, label, value)) in [
                    ("ctlIn", "Input", self.port("inputs", &self.input)),
                    ("ctlOut", "Output", self.port("outputs", &self.output)),
                ]
                .iter()
                .enumerate()
                {
                    let top = y + 148 + j as i32 * 37;
                    b.text("muted", (left, top, 58, 29), label);
                    b.button(&format!("{name}0"), (left + 60, top, 30, 29), "<", false);
                    b.button(
                        &format!("{name}1"),
                        (left + 95, top, rw - 95, 29),
                        value,
                        false,
                    );
                }
                b.button(
                    "ctlAssign",
                    (left, y + 225, rw, 28),
                    if self.confirm == "ctlAssign" {
                        "Confirm assignment"
                    } else {
                        "Assign ports"
                    },
                    self.confirm == "ctlAssign",
                );
            }
            let label = match self.tab {
                0 if yes(&row["enabled"]) => "Disable bindings",
                0 => "Restore defaults",
                2 if yes(&row["active"]) => "Stop script",
                2 => "Load script",
                3 => "Enable script",
                _ => "Add controller",
            };
            let remove = self.tab == 0 || (self.tab == 2 && yes(&row["factory"]));
            let locked = self.tab == 0 && yes(&row["project"]);
            if !locked {
                b.button(
                    "ctlAction",
                    (left, bottom - 79, rw - if remove { 122 } else { 0 }, 30),
                    if self.confirm == "ctlAction" {
                        "Confirm"
                    } else {
                        label
                    },
                    true,
                );
                if remove {
                    b.button(
                        "ctlRemove",
                        (r - 115, bottom - 79, 115, 30),
                        if self.confirm == "ctlRemove" {
                            "Confirm"
                        } else {
                            "Remove"
                        },
                        false,
                    );
                }
            }
            if locked {
                b.text(
                    "muted",
                    (left, bottom - 79, rw, 30),
                    "This project uses these bindings.",
                );
            }
        }
        let msg = match self.confirm.as_str() {
            "ctlRemove" if self.tab == 0 => "Remove this controller and its global bindings?",
            "ctlRemove" => "Disable this bundled script and stop it if active?",
            "ctlAction" if self.tab == 2 && !yes(&self.current()["active"]) => {
                "Run this Lua script? This replaces the active script."
            }
            "ctlAction" if self.tab == 0 && yes(&self.current()["enabled"]) => {
                "Clear this device's global bindings? Restoring uses profile defaults."
            }
            "ctlAction" | "ctlAssign" => "Apply this change now?",
            _ => s(&self.data["status"]),
        };
        b.text("muted", (l, bottom - 41, w - 36, 30), msg);
    }
}
