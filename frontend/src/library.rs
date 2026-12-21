// SPDX-License-Identifier: GPL-3.0-or-later
use super::*;
use project::Edit;
use view::PageMarkup;
const FIELDS: [(&str, &str); 6] = [
    ("family", "Family"),
    ("shape", "Shape"),
    ("bpm", "Tempo (BPM)"),
    ("root", "Key"),
    ("scale", "Scale"),
    ("tags", "Tags, separated by commas"),
];
struct Metadata {
    draft: V,
    input: Edit,
    error: String,
    confirm: bool,
}
impl Metadata {
    fn select(&mut self, index: usize) {
        self.draft[FIELDS[self.input.index].0] = json!(self.input.text.trim());
        self.input = Edit::new(index, s(&self.draft[FIELDS[index].0]).to_owned());
    }
    fn draw(&self, b: &mut PageMarkup, x: i32, y: i32, w: i32, h: i32, name: &str) {
        b.text(
            "sheetTitle",
            (x + 20, y + 10, w - 40, 34),
            "Sample metadata",
        );
        b.text("muted", (x + 20, y + 44, w - 40, 26), name);
        let row = ((h - 159) / 4).clamp(44, 72);
        for (i, (field, label)) in FIELDS.iter().enumerate() {
            let (col, line) = if i == 5 { (0, 3) } else { (i % 2, i / 2) };
            let width = if i >= 4 { w - 40 } else { (w - 52) / 2 };
            let left = x + 20 + col as i32 * (width + 12);
            let top = y + 74 + line as i32 * row;
            b.text("muted", (left, top, width, 18), label);
            let focused = self.input.index == i;
            let value = if focused {
                self.input.preview(width - 26)
            } else {
                s(&self.draft[*field]).to_string()
            };
            b.add(
                &format!("libField{i}"),
                if focused { "item lit" } else { "item" },
                (left, top + 19, width, (row - 23).min(32)),
                if value.is_empty() { "-" } else { &value },
                "",
            );
        }
        let bottom = y + h;
        b.text(
            "muted",
            (x + 20, bottom - 83, w - 40, 26),
            if !self.error.is_empty() {
                &self.error
            } else if self.confirm {
                "Saving replaces the tags currently assigned to this file."
            } else {
                "Edits apply to the media index. Audio files stay unchanged."
            },
        );
        b.button(
            "libDiscard",
            (x + 20, bottom - 48, 104, 30),
            "Cancel",
            false,
        );
        b.button(
            "libSave",
            (x + w - 171, bottom - 48, 151, 30),
            if self.confirm {
                "Replace tags"
            } else {
                "Save metadata"
            },
            true,
        );
    }
}

#[derive(Default)]
pub(super) struct Library {
    pub open: bool,
    destination: V,
    revision: i64,
    pub waiting: bool,
    pub path: String,
    pub notice: String,
    pub gain: i32,
    pub auto: bool,
    data: V,
    query: String,
    visible: Vec<usize>,
    selected: usize,
    roots_start: usize,
    indexed: bool,
    tags: bool,
    shape: usize,
    offset: usize,
    seed: i64,
    pending: bool,
    metadata: Option<Metadata>,
}
const SHAPES: [&str; 4] = ["", "loop", "one-shot", "sustained"];
fn request(mode: &str, path: &str, gain: i32) -> V {
    op(
        "workspace.media",
        json!({"mode":mode,"path":path,"gain":gain as f64/100.}),
    )
}
impl Library {
    fn search(&mut self) -> V {
        self.indexed = true;
        self.waiting = true;
        self.pending = false;
        self.notice.clear();
        self.visible.clear();
        self.selected = 0;
        op(
            "workspace.media",
            json!({"mode":"database","path":self.path,"query":self.query,"tags":self.tags,"offset":self.offset,"shape":SHAPES[self.shape],"seed":self.seed}),
        )
    }
    fn filter(&mut self) {
        let q = self.query.to_lowercase();
        self.visible = rows(&self.data["entries"])
            .iter()
            .enumerate()
            .filter(|(_, item)| self.indexed || s(&item["name"]).to_lowercase().contains(&q))
            .map(|(i, _)| i)
            .collect();
        self.selected = 0;
    }
    fn current(&self) -> &V {
        self.visible
            .get(self.selected)
            .and_then(|i| rows(&self.data["entries"]).get(*i))
            .unwrap_or(&V::Null)
    }
    fn browse(&mut self, path: String) -> V {
        self.indexed = false;
        self.pending = false;
        self.seed = -1;
        self.offset = 0;
        self.waiting = true;
        self.notice.clear();
        self.visible.clear();
        self.query.clear();
        self.path = path;
        request("browse", &self.path, 0)
    }
    pub fn receive(&mut self, mut data: V) {
        if !self.open || !self.waiting {
            return;
        }
        self.waiting = false;
        self.path = s(&data["path"]).into();
        self.notice = if yes(&data["saved"]) {
            "Saved sample metadata.".into()
        } else {
            s(&data["error"]).into()
        };
        if self.data.is_null() {
            self.auto = yes(&data["auto"]);
        }
        if !self.indexed
            && let Some(items) = data["entries"].as_array_mut()
        {
            items.sort_by_cached_key(|e| (!yes(&e["dir"]), s(&e["name"]).to_lowercase()));
        }
        self.data = data;
        self.filter();
    }
    fn select(&mut self, i: usize) -> V {
        self.selected = i.min(self.visible.len().saturating_sub(1));
        self.notice.clear();
        if self.auto && !self.current().is_null() && !yes(&self.current()["dir"]) {
            request("play", s(&self.current()["path"]), self.gain)
        } else {
            request("stop", "", 0)
        }
    }
}
impl Workspace {
    pub(super) fn library_action(&mut self, key: &str, i: usize) -> V {
        self.rebuild = true;
        let lib = &mut self.library;
        if self.indexer.open {
            if key == "scanIndex" && !self.indexer.running() {
                self.indexer.open = false;
                lib.query.clear();
                lib.offset = 0;
                lib.seed = -1;
                return lib.search();
            }
            return self.indexer.action(key, i, &lib.path);
        }
        if key == "libScan" && !lib.waiting && lib.metadata.is_none() {
            self.indexer.open = true;
            return request("stop", "", 0);
        }
        if let Some(editor) = lib.metadata.as_mut() {
            match key {
                "libDiscard" | "libClose" => lib.metadata = None,
                "libField" if i < FIELDS.len() => editor.select(i),
                "libSave" => {
                    editor.select(editor.input.index);
                    let after = editor.draft.clone();
                    let confirmed = editor.confirm;
                    let item = lib.current();
                    let before = &item["metadata"];
                    let invalid = FIELDS.iter().any(|(key, _)| {
                        let v = s(&after[*key]);
                        if *key == "tags" {
                            return v.split(',').count() > 64
                                || v.split(',').any(|tag| tag.trim().chars().count() > 64);
                        }
                        if before[*key] == after[*key] {
                            return false;
                        }
                        v.is_empty()
                            || v.chars().count() > 80
                            || v.contains(['\r', '\n'])
                            || (*key == "bpm"
                                && (!v.chars().all(|c| c.is_ascii_digit() || c == '.')
                                    || !v.parse::<f64>().is_ok_and(|x| (1.0..=999.0).contains(&x))))
                    });
                    if invalid {
                        lib.metadata.as_mut().unwrap().error =
                            "Check tempo (1 to 999), field length and empty values.".into();
                        return V::Null;
                    }
                    if before["tags"] != after["tags"] && !confirmed {
                        let editor = lib.metadata.as_mut().unwrap();
                        editor.confirm = true;
                        editor.error.clear();
                        return V::Null;
                    }
                    let edit =
                        json!({"id":item["id"],"path":item["path"],"before":before,"after":after});
                    lib.metadata = None;
                    let mut cmd = lib.search();
                    cmd["args"]["edit"] = edit;
                    return cmd;
                }
                _ => {}
            }
            return V::Null;
        }
        if matches!(key, "samples" | "sampler" | "zoneSource" | "loadIR") {
            lib.revision = id(&self.model["revision"]);
            lib.destination = if key == "loadIR" {
                json!({"field":"ir","devicePath":self.device})
            } else if key == "zoneSource" {
                json!({"devicePath":self.device,"index":self.rack.panel.map.index,"mode":"replace"})
            } else if key == "sampler" {
                if self.graph.active && self.graph.chain && self.graph.path.is_object() {
                    json!({"parentPath":self.graph.path})
                } else {
                    json!({"trackId":self.track})
                }
            } else {
                V::Null
            };
            lib.open = true;
            if lib.data.is_null() {
                lib.gain = 50;
            }
            return lib.browse(lib.path.clone());
        }
        if key == "libClose" {
            lib.open = false;
            lib.waiting = false;
            return request("stop", "", 0);
        }
        if lib.waiting {
            return V::Null;
        }
        let item = lib.current();
        match key {
            "libEdit" if lib.indexed && item["metadata"].is_object() => {
                let draft = item["metadata"].clone();
                lib.metadata = Some(Metadata {
                    input: Edit::new(0, s(&draft["family"]).into()),
                    draft,
                    error: String::new(),
                    confirm: false,
                });
                return request("stop", "", 0);
            }
            "libIndex" => {
                lib.query.clear();
                lib.seed = -1;
                lib.offset = 0;
                return lib.search();
            }
            "libFolder" => return lib.browse(lib.path.clone()),
            "libPin" => {
                lib.waiting = true;
                return op(
                    "workspace.media",
                    json!({"mode":"favorite","path":lib.path,"enabled":!yes(&lib.data["favorite"])}),
                );
            }
            "libSearch" => {
                lib.seed = -1;
                lib.offset = 0;
                return lib.search();
            }
            "libTags" => {
                lib.tags = !lib.tags;
                lib.seed = -1;
                lib.offset = 0;
                return lib.search();
            }
            "libShape" => {
                lib.shape = (lib.shape + 1) % SHAPES.len();
                lib.offset = 0;
                return lib.search();
            }
            "libSimilar" if id(&item["id"]) > 0 => {
                lib.seed = id(&item["id"]);
                lib.query.clear();
                lib.offset = 0;
                return lib.search();
            }
            "libPrev" => {
                lib.offset = lib.offset.saturating_sub(64);
                return lib.search();
            }
            "libNext" if yes(&lib.data["more"]) => {
                lib.offset += 64;
                return lib.search();
            }
            "libHome" => return lib.browse(s(&lib.data["roots"][i]).into()),
            "libUp" => return lib.browse(s(&lib.data["parent"]).into()),
            "libReload" => return lib.browse(lib.path.clone()),
            "libItem" if lib.visible.get(i).is_some() => {
                let v = &lib.data["entries"][lib.visible[i]];
                if yes(&v["dir"]) {
                    return lib.browse(s(&v["path"]).into());
                }
                return lib.select(i);
            }
            "libUse" if !item.is_null() => {
                if yes(&item["dir"]) {
                    return lib.browse(s(&item["path"]).into());
                }
                if self.track < 0 {
                    lib.notice = "Select a track before importing.".into();
                    return V::Null;
                }
                let path = item["path"].clone();
                if lib.revision != id(&self.model["revision"]) {
                    lib.notice =
                        "Project changed. Reopen Samples to choose the destination again.".into();
                    return request("stop", "", 0);
                }
                lib.open = false;
                if lib.destination.is_object() {
                    let mut args = lib.destination.take();
                    if args["field"] == "ir" {
                        args["path"] = path;
                        return op("workspace.pattern", args);
                    }
                    if args["mode"] == "replace" {
                        args["path"] = path;
                        return op("workspace.zones", args);
                    }
                    args["samplePath"] = path;
                    return op("devices.addSampler", args);
                }
                return op(
                    "clips.loadSample",
                    json!({"samplePath":path,"placement":{"view":"arrangement","trackId":self.track,"startBeat":self.snap(n(&self.transport["positionBeats"]))}}),
                );
            }
            "libPlay" if !item.is_null() && !yes(&item["dir"]) => {
                return request("play", s(&item["path"]), lib.gain);
            }
            "libStop" => {
                lib.notice.clear();
                return request("stop", "", 0);
            }
            "libAuto" => lib.auto = !lib.auto,
            "libGain" => {
                lib.gain = (lib.gain + if i == 0 { -5 } else { 5 }).clamp(0, 100);
                return request("gain", "", lib.gain);
            }
            _ => {}
        }
        V::Null
    }
    pub(super) fn library_input(&mut self, e: &V) -> V {
        self.rebuild = true;
        let lib = &mut self.library;
        let key = s(&e["key"]).to_lowercase();
        if self.indexer.open {
            return self.indexer.keyboard(e, &key);
        }
        if let Some(editor) = lib.metadata.as_mut() {
            if e["kind"] == "wheel" {
                return V::Null;
            }
            if matches!(key.as_str(), "escape" | "f12") {
                lib.metadata = None;
                return V::Null;
            }
            if matches!(key.as_str(), "tab" | "return") {
                editor.select((editor.input.index + if yes(&e["shift"]) { 5 } else { 1 }) % 6);
                return V::Null;
            }
            editor.confirm = false;
            editor.error.clear();
            if e["kind"] == "paste" {
                editor.input.insert(s(&e["text"]));
                return V::Null;
            }
            return editor.input.key(e, &key);
        }
        if key == "escape" || key == "f12" {
            return self.library_action("libClose", 0);
        }
        if lib.waiting {
            return V::Null;
        }
        if e["kind"] == "wheel" {
            let delta = if n(&e["dy"]) > 0. { -1 } else { 1 };
            if n(&e["x"]) < ((self.w - 1000).max(32) / 2 + 181) as f64 {
                lib.roots_start = lib
                    .roots_start
                    .saturating_add_signed(delta)
                    .min(rows(&lib.data["roots"]).len().saturating_sub(1));
                return V::Null;
            }
            return lib.select(lib.selected.saturating_add_signed(delta));
        }
        match key.as_str() {
            "up" | "cursor up" => return lib.select(lib.selected.saturating_sub(1)),
            "down" | "cursor down" => return lib.select(lib.selected + 1),
            "return" if lib.indexed && lib.pending => return self.library_action("libSearch", 0),
            "return" => return self.library_action("libUse", 0),
            "left" | "cursor left" => return self.library_action("libStop", 0),
            "right" | "cursor right" => return self.library_action("libPlay", 0),
            "backspace" if lib.query.is_empty() && !lib.indexed => {
                return self.library_action("libUp", 0);
            }
            "backspace" => {
                lib.query.pop();
            }
            _ if yes(&e["ctrl"]) && key == "v" => return op("workspace.paste", json!({})),
            _ if !yes(&e["ctrl"]) => {
                lib.query.extend(
                    s(&e["text"])
                        .chars()
                        .filter(|c| !c.is_control())
                        .take(128usize.saturating_sub(lib.query.chars().count())),
                );
            }
            _ => return V::Null,
        }
        if lib.indexed {
            lib.visible.clear();
            lib.pending = true;
            lib.notice = "Press Enter to search the index.".into();
        } else {
            lib.filter();
        }
        request("stop", "", 0)
    }
    pub(super) fn draw_library(&self, b: &mut PageMarkup) {
        let lib = &self.library;
        let w = (self.w - 32).min(1000);
        let h = (self.h - 32).min(668);
        let x = (self.w - w) / 2;
        let y = (self.h - h) / 2;
        let end = x + w;
        let bottom = y + h;
        b.add(
            "libClose",
            "",
            (0, 0, self.w, self.h),
            "",
            "background:#050a13b8",
        );
        b.add("libBody", "sheet", (x, y, w, h), "", "");
        if self.indexer.open {
            return self.indexer.draw(b, (x, y, w, h), &lib.path);
        }
        if let Some(editor) = &lib.metadata {
            editor.draw(b, x, y, w, h, s(&lib.current()["name"]));
            return;
        }
        b.text("sheetTitle", (x + 18, y + 8, 158, 38), "Samples");
        if lib.indexed {
            b.button("libFolder", (x + 180, y + 13, 75, 27), "Folders", false);
            b.button("libSearch", (x + 261, y + 13, 74, 27), "Search", true);
            b.text(
                "muted",
                (x + 347, y + 10, w - 432, 33),
                &format!(
                    "{}    /    Page {}",
                    if lib.seed > 0 {
                        "Similar sounds"
                    } else {
                        "Media index"
                    },
                    lib.offset / 64 + 1
                ),
            );
        } else {
            b.button("libUp", (x + 180, y + 13, 52, 27), "Up", false);
            b.button("libReload", (x + 238, y + 13, 68, 27), "Refresh", false);
            b.button(
                "libPin",
                (x + 312, y + 13, 65, 27),
                if yes(&lib.data["favorite"]) {
                    "Unpin"
                } else {
                    "Pin"
                },
                yes(&lib.data["favorite"]),
            );
            b.button(
                "libScan",
                (x + 384, y + 13, 92, 27),
                if self.indexer.running() {
                    "Scanning"
                } else {
                    "Index folder"
                },
                self.indexer.running(),
            );
            b.text("muted", (x + 484, y + 10, w - 569, 33), &lib.path);
        }
        b.button("libExit", (end - 76, y + 13, 60, 27), "Close", false);
        if lib.indexed {
            b.text("cap", (x + 19, y + 53, 143, 30), "FILTERS");
        } else {
            b.button("libIndex", (x + 15, y + 51, 151, 30), "Media index", false);
        }
        b.text(
            "entryFocus",
            (x + 180, y + 51, w - 196, 31),
            if lib.query.is_empty() {
                if lib.indexed {
                    if lib.tags {
                        "Enter tags and press Enter"
                    } else {
                        "Search the index and press Enter"
                    }
                } else {
                    "Type to filter this folder"
                }
            } else {
                &lib.query
            },
        );
        let count = ((h - 192) / 32).max(1) as usize;
        if lib.indexed {
            b.button(
                "libTags",
                (x + 15, y + 91, 151, 29),
                if lib.tags { "Tags" } else { "Full text" },
                lib.tags,
            );
            b.button(
                "libShape",
                (x + 15, y + 124, 151, 29),
                if lib.shape == 0 {
                    "All shapes"
                } else {
                    SHAPES[lib.shape]
                },
                lib.shape > 0,
            );
            if lib.current().is_object() {
                b.button(
                    "libSimilar",
                    (x + 15, y + 157, 151, 29),
                    "Find similar",
                    lib.seed > 0,
                );
            }
            if lib.offset > 0 {
                b.button("libPrev", (x + 15, y + 192, 72, 29), "Prev", false);
            }
            if yes(&lib.data["more"]) && !lib.pending {
                b.button("libNext", (x + 94, y + 192, 72, 29), "Next", false);
            }
        } else {
            for (j, (i, path)) in rows(&lib.data["roots"])
                .iter()
                .enumerate()
                .skip(lib.roots_start)
                .take(count)
                .enumerate()
            {
                let root = s(path);
                let title = root
                    .trim_end_matches(['\\', '/'])
                    .rsplit(['\\', '/'])
                    .next()
                    .unwrap_or(root);
                b.add(
                    &format!("libHome{i}"),
                    if root == lib.path { "lit" } else { "item" },
                    (x + 15, y + 91 + 32 * j as i32, 151, 29),
                    title,
                    "",
                );
            }
        }
        let start = lib
            .selected
            .saturating_sub(count / 2)
            .min(lib.visible.len().saturating_sub(count));
        for (j, (i, index)) in lib
            .visible
            .iter()
            .enumerate()
            .skip(start)
            .take(count)
            .enumerate()
        {
            let row = &lib.data["entries"][*index];
            let cy = y + 91 + j as i32 * 32;
            let dir = yes(&row["dir"]);
            b.add(
                &format!("libItem{i}"),
                if i == lib.selected {
                    "item sel"
                } else {
                    "item"
                },
                (x + 180, cy, w - 196, 30),
                "",
                if i == lib.selected {
                    "background:#20443f;border:1px solid #458977"
                } else {
                    ""
                },
            );
            b.text(
                if dir { "changed" } else { "muted" },
                (x + 191, cy, 61, 30),
                if dir { "Folder" } else { "Audio" },
            );
            b.text("", (x + 251, cy, w - 381, 30), s(&row["name"]));
            b.text("muted", (end - 117, cy, 95, 30), s(&row["size"]));
        }
        if lib.visible.is_empty() {
            b.text(
                "muted",
                (x + 193, y + 100, w - 226, 32),
                if lib.waiting {
                    if lib.indexed {
                        "Searching..."
                    } else {
                        "Reading folder..."
                    }
                } else if lib.pending {
                    "Run search to load results."
                } else {
                    "No matching folders or audio files."
                },
            );
        }
        b.rect("grid", (x + 16, bottom - 92, w - 32, 1));
        let item = lib.current();
        let editable = lib.indexed && item["metadata"].is_object();
        if editable {
            b.button(
                "libEdit",
                (end - 122, bottom - 86, 106, 27),
                "Metadata",
                false,
            );
        }
        let description = if lib.indexed {
            format!("{}    /    {}", s(&item["name"]), s(&item["detail"]))
        } else {
            s(&item["name"]).to_owned()
        };
        b.text(
            "fieldLabel",
            (
                x + 18,
                bottom - 89,
                w - 36 - if editable { 118 } else { 0 },
                35,
            ),
            if lib.notice.is_empty() {
                &description
            } else {
                &lib.notice
            },
        );
        b.button("libPlay", (x + 16, bottom - 48, 75, 30), "Preview", false);
        b.button("libStop", (x + 96, bottom - 48, 52, 30), "Stop", false);
        b.button("libAuto", (x + 153, bottom - 48, 58, 30), "Auto", lib.auto);
        b.button("libGain0", (x + 224, bottom - 48, 30, 30), "-", false);
        b.text(
            "fieldLabel",
            (x + 264, bottom - 48, 41, 30),
            &format!("{}%", lib.gain),
        );
        b.button("libGain1", (x + 308, bottom - 48, 30, 30), "+", false);
        let dir = yes(&lib.current()["dir"]);
        if !lib.current().is_null() {
            b.button(
                "libUse",
                (end - 192, bottom - 48, 176, 30),
                if dir {
                    "Open folder"
                } else if lib.destination["field"] == "ir" {
                    "Load impulse response"
                } else if lib.destination["mode"] == "replace" {
                    "Replace zone sample"
                } else if lib.destination.is_object() {
                    "Add sampler"
                } else {
                    "Insert at playhead"
                },
                true,
            );
        }
    }
}
