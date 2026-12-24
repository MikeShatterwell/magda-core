// SPDX-License-Identifier: GPL-3.0-or-later
use super::*;
use view::PageMarkup;
#[derive(Default)]
pub(super) struct Models {
    pub data: V,
    // A list sent before Close must not bring the dialog back.
    pub wanted: bool,
    index: usize,
    confirm: V,
}
impl Models {
    fn row(&self) -> &V {
        &self.data["entries"][self.index]
    }
    pub fn receive(&mut self, data: V) {
        if !self.wanted {
            return;
        }
        if data["entries"][self.index]["action"] != self.row()["action"]
            || data["entries"][self.index]["source"] != self.row()["source"]
        {
            self.confirm = V::Null;
        }
        self.data = data;
    }
    pub fn action(&mut self, key: &str, i: usize) -> V {
        match key {
            "modelOpen" => {
                self.wanted = true;
                return op("workspace.models", json!({"mode":"open"}));
            }
            "modelOutside" | "modelClose" => {
                *self = Self::default();
                return op("workspace.models", json!({"mode":"close"}));
            }
            "modelSelect" if i < rows(&self.data["entries"]).len() => {
                self.index = i;
                self.confirm = V::Null;
            }
            "modelChange" => {
                let row = self.row();
                let action = s(&row[if i == 0 { "action" } else { "secondary" }]);
                if matches!(action, "" | "wait") {
                    return V::Null;
                }
                let args = json!({"mode":"change","action":action,"name":row["name"],"source":row["source"],"location":row["location"],"index":self.index});
                if self.confirm != args {
                    self.confirm = args;
                    return V::Null;
                }
                self.confirm = V::Null;
                return op("workspace.models", args);
            }
            _ => {}
        }
        V::Null
    }
    pub fn input(&mut self, e: &V) -> V {
        let delta = match s(&e["key"]).to_lowercase().as_str() {
            "escape" if self.confirm.is_object() => {
                self.confirm = V::Null;
                return V::Null;
            }
            "escape" => return self.action("modelClose", 0),
            "up" | "cursor up" => -1,
            "down" | "cursor down" => 1,
            _ if e["kind"] == "wheel" => {
                if n(&e["dy"]) > 0. {
                    -1
                } else {
                    1
                }
            }
            _ => return V::Null,
        };
        self.action("modelSelect", self.index.saturating_add_signed(delta))
    }
    pub fn draw(&self, b: &mut PageMarkup, width: i32, height: i32) {
        b.controls.clear();
        let (w, h) = ((width - 32).min(890), (height - 32).min(506));
        let (x, y) = ((width - w) / 2, (height - h) / 2);
        let (l, r, bottom) = (x + 18, x + w - 18, y + h);
        let middle = l + (w * 37 / 100).min(318);
        let rw = r - middle;
        b.add(
            "modelOutside",
            "",
            (0, 0, width, height),
            "",
            "background:#050a13b8",
        );
        b.add("modelSheet", "sheet", (x, y, w, h), "", "");
        b.text("sheetTitle", (l, y + 9, w - 144, 37), "Local models");
        b.button("modelClose", (r - 88, y + 12, 88, 28), "Close", false);
        let step = ((h - 110) / 7).min(48);
        let names = [
            "Sample tagging",
            "Beat tracking",
            "Demucs",
            "Spleeter",
            "Command recognition",
            "Speech",
            "Local assistant",
        ];
        for (i, item) in rows(&self.data["entries"]).iter().take(7).enumerate() {
            let top = y + 57 + i as i32 * step;
            b.add(
                &format!("modelSelect{i}"),
                if self.index == i { "item lit" } else { "item" },
                (l, top, middle - l - 14, step - 5),
                names[i],
                "",
            );
            if yes(&item["running"]) || yes(&item["installed"]) {
                b.add(
                    "",
                    "dot nohit",
                    (middle - 31, top + (step - 12) / 2, 7, 7),
                    "",
                    if yes(&item["running"]) {
                        "background:#ff9e64"
                    } else {
                        ""
                    },
                );
            }
        }
        let row = self.row();
        let running = yes(&row["running"]);
        let action = s(&row["action"]);
        let status = if action == "unload" {
            "Loaded"
        } else if running {
            "In progress"
        } else if action == "resume" {
            "Paused"
        } else if yes(&row["installed"]) {
            "Installed"
        } else {
            "Available"
        };
        b.text("title", (middle, y + 54, rw, 28), s(&row["name"]));
        b.text(
            "muted",
            (middle, y + 86, rw, 25),
            &format!("{status}    {}", s(&row["size"])),
        );
        let summary = [
            "Search audio by sound and text.",
            "Estimate tempo from the recording.",
            "Separate drums, bass, voice and other parts.",
            "Separate vocals and accompaniment.",
            "Recognize studio commands locally.",
            "Transcribe speech on this machine.",
            "Run a GGUF model on this machine.",
        ];
        b.text(
            "fieldLabel",
            (middle, y + 121, rw, 25),
            summary[self.index.min(6)],
        );
        b.text("muted", (middle, y + 151, rw, 25), s(&row["source"]));
        if running {
            let progress = n(&row["progress"]).clamp(0., 1.);
            b.rect("grid", (middle, y + 187, rw, 6));
            b.add(
                "",
                "nohit",
                (middle, y + 187, (rw as f64 * progress) as i32, 6),
                "",
                "background:#74e8ce",
            );
            b.text(
                "muted",
                (middle, y + 199, rw, 23),
                &format!("{:.0}%", progress * 100.),
            );
        }
        b.text("muted", (middle, bottom - 142, rw, 24), s(&row["location"]));
        b.text(
            "formError",
            (middle, bottom - 116, rw, 24),
            s(&row["message"]),
        );
        for (i, key) in ["action", "secondary"].iter().enumerate() {
            let action = s(&row[*key]);
            if action.is_empty() {
                continue;
            }
            let confirmed = self.confirm["action"] == action;
            let label = if confirmed {
                "Confirm"
            } else {
                match action {
                    "download" => "Download",
                    "cancel" => "Cancel",
                    "resume" => "Resume",
                    "load" => "Load",
                    "unload" => "Unload",
                    "discard" => "Discard partial",
                    "remove" => "Remove files",
                    _ => "Working...",
                }
            };
            let area = (
                middle + i as i32 * (rw / 2 + 3),
                bottom - 83,
                rw / 2 - 4,
                31,
            );
            if action == "wait" {
                b.text("muted", area, label);
            } else {
                b.add(
                    &format!("modelChange{i}"),
                    if confirmed && matches!(action, "remove" | "discard") {
                        "danger"
                    } else if i == 0 {
                        "hot"
                    } else {
                        "control"
                    },
                    area,
                    label,
                    "",
                );
            }
        }
        let msg = match s(&self.confirm["action"]) {
            "discard" => "Delete the partial download?",
            "remove" => "Remove the installed model files from this computer?",
            "download" => "Start downloading the selected model?",
            "cancel" => "Stop this download?",
            "resume" => "Resume the partial download?",
            "load" => "Load this model into memory?",
            "unload" => "Unload this model?",
            _ => "Downloads use saved paths and continue when this panel closes.",
        };
        b.text("muted", (l, bottom - 42, w - 36, 28), msg);
    }
}
