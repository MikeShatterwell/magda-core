// SPDX-License-Identifier: GPL-3.0-or-later
use super::*;
use view::PageMarkup;

#[derive(Default)]
pub(super) struct Plugins {
    pub data: V,
    paths: V,
    excluded: V,
    report: V,
    tab: usize,
    offset: usize,
    pending: V,
}
impl Plugins {
    pub fn receive(&mut self, mut data: V) {
        if data["kind"] == "pluginReport" {
            if self.data.is_object() {
                self.report = data["lines"].take();
            }
            return;
        }
        if data["entries"].is_array() {
            self.paths = data["paths"].take();
            self.excluded = data["entries"].take();
            self.pending = V::Null;
        }
        self.data = data;
    }
    fn items(&self) -> &[V] {
        rows(match self.tab {
            0 => &self.paths,
            1 => &self.excluded,
            _ => &self.report,
        })
    }
    pub fn input(&mut self, e: &V) -> V {
        match s(&e["key"]).to_lowercase().as_str() {
            "escape" if !self.pending.is_null() => {
                self.pending = V::Null;
                V::Null
            }
            "escape" => self.action("pluginClose", 0),
            "up" | "cursor up" => self.action("pluginPrev", 0),
            "down" | "cursor down" => self.action("pluginNext", 0),
            _ if e["kind"] == "wheel" => self.action(
                if n(&e["dy"]) > 0. {
                    "pluginPrev"
                } else {
                    "pluginNext"
                },
                0,
            ),
            _ => V::Null,
        }
    }
    pub fn action(&mut self, key: &str, i: usize) -> V {
        let running = yes(&self.data["running"]);
        let pending = self.pending.take();
        let mut args = match key {
            "pluginOpen" => return op("workspace.plugins", json!({"mode":"open"})),
            "pluginClose" => {
                *self = Self::default();
                return op("workspace.plugins", json!({"mode":"close"}));
            }
            "pluginStop" if running && yes(&self.data["canStop"]) => {
                return op(
                    "workspace.plugins",
                    json!({"mode":"stop","run":self.data["run"]}),
                );
            }
            "pluginTab" if i < 3 => {
                self.tab = i;
                self.offset = 0;
                if i == 2 {
                    return op("workspace.plugins", json!({"mode":"report"}));
                }
                return V::Null;
            }
            "pluginPrev" => {
                self.offset = self.offset.saturating_sub(1);
                return V::Null;
            }
            "pluginNext" => {
                self.offset = (self.offset + 1).min(self.items().len().saturating_sub(1));
                return V::Null;
            }
            _ if running => return V::Null,
            "pluginNew" => json!({"mode":"new"}),
            "pluginAll" => json!({"mode":"all"}),
            "pluginRestore" if self.tab == 1 && i < self.items().len() => {
                let mut row = self.items()[i].clone();
                row["mode"] = json!("restore");
                row
            }
            _ => return V::Null,
        };
        if pending != args {
            self.pending = args;
            return V::Null;
        }
        args["confirm"] = json!(true);
        op("workspace.plugins", args)
    }
    pub fn draw(&self, b: &mut PageMarkup, width: i32, height: i32) {
        b.controls.clear();
        let (w, h) = ((width - 32).min(930), (height - 32).min(630));
        let (x, y) = ((width - w) / 2, (height - h) / 2);
        let (l, r, bt) = (x + 19, x + w - 19, y + h);
        let running = yes(&self.data["running"]);
        let label = s(&self.data["text"]);
        let pending = s(&self.pending["mode"]);
        b.add(
            "pluginOutside",
            "",
            (0, 0, width, height),
            "",
            "background:#050a13ba",
        );
        b.add("pluginSheet", "sheet", (x, y, w, h), "", "");
        b.text(
            "sheetTitle",
            (l, y + 9, w - 154, 35),
            &format!(
                "Plug-ins    /    {} available",
                id(&self.data["count"]).max(0)
            ),
        );
        b.button(
            "pluginClose",
            (r - 88, y + 12, 88, 29),
            if running { "Hide" } else { "Close" },
            false,
        );
        if running && yes(&self.data["canStop"]) {
            b.button("pluginStop", (r - 210, y + 12, 114, 29), "Stop scan", false);
        }
        b.text(
            "muted",
            (l, y + 49, w - 39, 25),
            if label.is_empty() {
                "Use Preferences > Advanced > Library to edit the search folders."
            } else {
                label
            },
        );
        if running {
            let pct = id(&self.data["percent"]);
            b.rect("row", (l, y + 78, w - 38, 4));
            if pct >= 0 {
                b.add(
                    "",
                    "nohit",
                    (l, y + 78, (w - 38) * pct as i32 / 100, 4),
                    "",
                    "background:#68ebcc",
                );
            }
        }
        let step = (w - 114) / 3;
        for (i, label) in ["Search folders", "Excluded", "Last report"]
            .iter()
            .enumerate()
        {
            b.add(
                &format!("pluginTab{i}"),
                if self.tab == i { "tab on" } else { "tab" },
                (l + i as i32 * step, y + 91, step - 6, 29),
                label,
                "",
            );
        }
        b.button("pluginPrev", (r - 74, y + 91, 34, 29), "<", false);
        b.button("pluginNext", (r - 35, y + 91, 34, 29), ">", false);
        let items = self.items();
        let stride = if self.tab == 1 { 55 } else { 30 };
        let start = self.offset.min(items.len().saturating_sub(1));
        if items.is_empty() {
            b.text(
                "muted",
                (l, y + 140, w - 38, 31),
                [
                    "No search folders available.",
                    "No failed plug-ins are excluded.",
                    "Reading the last report…",
                ][self.tab],
            );
        }
        for (j, item) in items
            .iter()
            .skip(start)
            .take(((h - 228) / stride) as usize)
            .enumerate()
        {
            let top = y + 133 + j as i32 * stride;
            let i = start + j;
            if self.tab == 1 {
                b.text("title", (l, top, w - 155, 24), s(&item["path"]));
                b.text(
                    "muted",
                    (l, top + 21, w - 155, 23),
                    &format!("{}    /    {}", s(&item["reason"]), s(&item["timestamp"])),
                );
                if !running {
                    b.button(
                        &format!("pluginRestore{i}"),
                        (r - 112, top + 6, 112, 29),
                        if self.pending["path"] == item["path"] {
                            "Confirm"
                        } else {
                            "Allow retry"
                        },
                        false,
                    );
                }
            } else {
                b.text(
                    if self.tab == 0 { "item" } else { "muted" },
                    (l, top, w - 38, 27),
                    s(item),
                );
            }
        }
        let text = match pending {
            "all" => "Rescan everything and clear exclusions, including prior crashes?",
            "new" => "Search the saved folders for new plug-ins?",
            "restore" => "Remove this exclusion? The next scan will retry the plug-in.",
            _ if running => "You can hide this window and continue editing.",
            _ => "Scan new skips excluded plug-ins.",
        };
        b.text("muted", (l, bt - 91, w - 38, 28), text);
        if !running {
            b.button(
                "pluginAll",
                (r - 269, bt - 54, 125, 32),
                if pending == "all" {
                    "Confirm all"
                } else {
                    "Rescan all"
                },
                pending == "all",
            );
            b.button(
                "pluginNew",
                (r - 135, bt - 54, 135, 32),
                if pending == "new" {
                    "Confirm scan"
                } else {
                    "Scan new"
                },
                pending != "all",
            );
        }
    }
}
