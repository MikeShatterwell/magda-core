// SPDX-License-Identifier: GPL-3.0-or-later
use super::*;
use project::Edit;
use view::PageMarkup;

#[derive(Default)]
pub(super) struct Indexer {
    pub open: bool,
    pub status: V,
    policy: usize,
    flags: [bool; 4],
    tags: Option<Edit>,
    confirm: bool,
    waiting: bool,
    error: String,
}
impl Indexer {
    pub fn receive(&mut self, data: V) {
        self.waiting = false;
        self.confirm = false;
        self.status = data;
    }
    pub fn running(&self) -> bool {
        self.waiting || yes(&self.status["running"])
    }
    pub fn keyboard(&mut self, e: &V, key: &str) -> V {
        if matches!(key, "escape" | "f12") {
            self.open = false;
            self.confirm = false;
            return V::Null;
        }
        if !self.running() && e["kind"] != "wheel" {
            self.confirm = false;
            let edit = self.tags.get_or_insert_with(|| Edit::new(0, String::new()));
            if e["kind"] == "paste" {
                edit.insert(s(&e["text"]));
            } else {
                return edit.key(e, key);
            }
        }
        V::Null
    }
    pub fn action(&mut self, key: &str, i: usize, path: &str) -> V {
        let confirmed = self.confirm;
        self.confirm = false;
        self.error.clear();
        match key {
            "libClose" | "scanBack" => self.open = false,
            "scanCancel" if yes(&self.status["running"]) => {
                return op(
                    "workspace.scan",
                    json!({"mode":"cancel","folder":self.status["folder"]}),
                );
            }
            _ if self.running() => {}
            "scanPolicy" if i < 3 => self.policy = i,
            "scanFlag" if i < 4 => self.flags[i] = !self.flags[i],
            "scanRun" => {
                let tags = self.tags.as_ref().map_or("", |e| e.text.trim());
                if path.is_empty()
                    || path.trim_end_matches(['/', '\\']).ends_with(':')
                    || path == "/"
                {
                    self.error = "Choose a sample folder below the drive root.".into();
                } else if tags.chars().count() > 512 || tags.split(',').count() > 32 {
                    self.error = "Use at most 32 tags and 512 characters.".into();
                } else if confirmed {
                    self.waiting = true;
                    return op(
                        "workspace.scan",
                        json!({"mode":"start","folder":path,"policy":self.policy,
                        "tags":tags,"rootName":self.flags[0],"folders":self.flags[1],"tempo":self.flags[2],"classify":self.flags[3],"confirm":true}),
                    );
                } else {
                    self.confirm = true;
                }
            }
            _ => {}
        }
        V::Null
    }
    pub fn draw(&self, b: &mut PageMarkup, (x, y, w, h): (i32, i32, i32, i32), path: &str) {
        let left = x + 22;
        let width = w - 44;
        let bottom = y + h;
        let running = self.running();
        b.text(
            "sheetTitle",
            (left, y + 10, width - 102, 34),
            "Index sample folder",
        );
        b.button(
            "scanBack",
            (x + w - 108, y + 13, 86, 29),
            if running { "Hide" } else { "Back" },
            false,
        );
        b.text(
            "muted",
            (left, y + 45, width, 24),
            if running && !self.waiting {
                s(&self.status["folder"])
            } else {
                path
            },
        );
        if running {
            let phase = match id(&self.status["phase"]) {
                1 => "Indexing sounds",
                2 => "Measuring tempo",
                3 => "Analyzing similarity",
                _ => "Preparing library",
            };
            let done = id(&self.status["done"]).max(0);
            let total = id(&self.status["total"]).max(0);
            let progress = if total > 0 {
                format!("{done} / {total}")
            } else {
                "Discovering files".into()
            };
            b.text(
                "title",
                (left, y + h / 2 - 58, width, 30),
                if yes(&self.status["cancelled"]) {
                    "Stopping after the current file"
                } else {
                    phase
                },
            );
            b.rect("row", (left, y + h / 2 - 15, width, 7));
            b.add(
                "",
                "nohit",
                (
                    left,
                    y + h / 2 - 15,
                    (width as i64 * done / total.max(1)).min(width as i64) as i32,
                    7,
                ),
                "",
                "background:#74e8ce;border-radius:3px",
            );
            b.text("muted", (left, y + h / 2, width, 32), &progress);
            b.text(
                "muted",
                (left, bottom - 58, width - 139, 32),
                "You can hide this panel and keep editing.",
            );
            if !yes(&self.status["cancelled"]) {
                b.button(
                    "scanCancel",
                    (x + w - 148, bottom - 58, 126, 32),
                    "Stop scan",
                    false,
                );
            }
            return;
        }
        let col = (width + 8) / 3;
        for (i, label) in ["New and changed", "Only new", "Re-index all"]
            .iter()
            .enumerate()
        {
            b.button(
                &format!("scanPolicy{i}"),
                (left + i as i32 * col, y + 80, col - 8, 31),
                label,
                self.policy == i,
            );
        }
        b.text(
            "cap",
            (left, y + 120, width, 22),
            "TAGS     /     SEPARATE WITH COMMAS",
        );
        let preview = self
            .tags
            .as_ref()
            .map_or_else(|| "Optional tags".into(), |v| v.preview(width - 20));
        b.text("entryFocus", (left, y + 147, width, 31), &preview);
        for (i, label) in [
            "Tag root folder",
            "Tag subfolders",
            "Measure tempo",
            "Sample Tagger",
        ]
        .iter()
        .enumerate()
        {
            b.button(
                &format!("scanFlag{i}"),
                (
                    left + i as i32 % 2 * (width + 8) / 2,
                    y + 190 + i as i32 / 2 * 37,
                    (width - 8) / 2,
                    30,
                ),
                label,
                self.flags[i],
            );
        }
        let text = if !self.error.is_empty() {
            &self.error
        } else if self.confirm {
            "Include subfolders and update the media index? Audio files will stay unchanged."
        } else if !s(&self.status["result"]).is_empty() {
            s(&self.status["result"])
        } else {
            "The scan runs in the background. Optional analysis uses local models."
        };
        b.text("muted", (left, y + 267, width, 26), text);
        if h > 440 && !s(&self.status["result"]).is_empty() {
            b.text(
                "muted",
                (left, y + 297, width, 23),
                s(&self.status["folder"]),
            );
        }
        b.button(
            "scanRun",
            (x + w - 181, bottom - 54, 159, 33),
            if self.confirm {
                "Confirm scan"
            } else {
                "Scan folder"
            },
            true,
        );
        b.button(
            "scanIndex",
            (left, bottom - 54, 130, 33),
            "Open index",
            false,
        );
    }
}
