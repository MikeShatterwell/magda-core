// SPDX-License-Identifier: GPL-3.0-or-later
use super::*;
use project::Edit;
use view::PageMarkup;
#[derive(Default)]
pub(super) struct Studio {
    pub data: V,
    pub previous: V,
    cursor: usize,
    replace: Option<usize>,
    edit: Option<Edit>,
}

pub(super) fn open(mode: &str) -> V {
    op("workspace.studio", json!({"mode":mode}))
}

impl Workspace {
    pub(super) fn receive_studio(&mut self, data: V) {
        self.rebuild = true;
        self.studio.cursor = rows(&data["entries"])
            .iter()
            .position(|e| yes(&e["current"]))
            .unwrap_or(0);
        self.studio.data = data;
        self.studio.replace = None;
        self.studio.edit = None;
        self.press = None;
    }
    fn layout(&self) -> V {
        let p = &self.model["preferences"];
        json!({"windows":self.board.tree["root"],"page":self.page as usize,"tab":self.docks.tab,"headers":p["ShowLeftPanel"]!=false,"inspector":p["ShowRightPanel"]!=false,"lower":yes(&p["ShowBottomPanel"]),"left":self.model["leftWidth"].as_i64().unwrap_or(210),"right":self.model["rightWidth"].as_i64().unwrap_or(238),"bottom":self.model["lowerHeight"].as_i64().unwrap_or(166)})
    }
    fn restore(&mut self, layout: V) -> V {
        let Some((page, _)) = PAGES.get(id(&layout["page"]) as usize) else {
            return V::Null;
        };
        if !["headers", "inspector", "lower"]
            .iter()
            .all(|k| layout[*k].is_boolean())
            || !["left", "right", "bottom"]
                .iter()
                .all(|k| layout[*k].is_i64())
        {
            return V::Null;
        }
        self.studio.previous = self.layout();
        self.studio.data = V::Null;
        if self.chrome() {
            // Layouts saved before windows could dock name a single page.
            self.board.wanted = if layout["windows"].is_object() {
                layout["windows"].clone()
            } else {
                json!({"tabs":[layout["page"]]})
            };
        }
        if self.page != *page {
            self.switch(*page);
        }
        self.docks.manager = false;
        self.docks.tab = id(&layout["tab"]).clamp(0, 2) as usize;
        self.docks.scroll = 0;
        op("workspace.layout", layout)
    }
    pub(super) fn studio_action(&mut self, action: &str, i: usize) -> V {
        self.rebuild = true;
        let docked = self.chrome();
        let state = &mut self.studio;
        let entries = rows(&state.data["entries"]);
        let current = entries
            .iter()
            .find(|v| yes(&v["current"]))
            .unwrap_or(&V::Null);
        match action {
            "studioClose" | "studioOutside" => {
                state.data = V::Null;
                state.edit = None;
            }
            "studioStep" => {
                state.cursor = i;
                state.edit = None;
            }
            "studioJump" if state.cursor < entries.len() => {
                return op(
                    "workspace.studio",
                    json!({"mode":"history","current":current["id"],"step":entries[state.cursor]["id"]}),
                );
            }
            "studioName" if !current.is_null() => {
                if let Some(edit) = state.edit.take() {
                    return op(
                        "workspace.studio",
                        json!({"mode":"history","current":current["id"],"name":edit.text.trim().chars().take(80).collect::<String>()}),
                    );
                }
                state.edit = Some(Edit::new(0, s(&current["checkpoint"]).into()));
            }
            "studioRecall" if i < entries.len() => {
                let v = entries[i].clone();
                return self.restore(v);
            }
            "studioPrevious" => return self.restore(self.studio.previous.clone()),
            "studioSave" if i < 3 => {
                let replace = state.replace == Some(i);
                if !replace && entries.get(i).is_some_and(V::is_object) {
                    state.replace = Some(i);
                } else {
                    return op(
                        "workspace.studio",
                        json!({"mode":"layouts","slot":i,"replace":replace,"layout":self.layout()}),
                    );
                }
            }
            "studioPreset" if docked => {
                self.studio.previous = self.layout();
                self.studio.data = V::Null;
                self.board.forward.push(format!("winPreset{i}"));
            }
            "studioPreset" => {
                let mut v = self.layout();
                v["page"] = json!([0, 3, 7, 2, 5, 4][i]);
                v["headers"] = json!(true);
                v["inspector"] = json!(true);
                v["lower"] = json!(i == 0);
                v["tab"] = json!(0);
                return self.restore(v);
            }
            "studioFocus" => {
                let mut v = self.layout();
                if v["page"] == 0
                    && !yes(&v["headers"])
                    && !yes(&v["inspector"])
                    && !yes(&v["lower"])
                {
                    if self.studio.previous.is_object() {
                        return self.restore(self.studio.previous.clone());
                    }
                    v["headers"] = json!(true);
                    v["inspector"] = json!(true);
                } else if self.page == Arrange {
                    v["headers"] = json!(false);
                    v["inspector"] = json!(false);
                    v["lower"] = json!(false);
                } else {
                    return self.dock_action("popout", 0);
                }
                return self.restore(v);
            }
            "studioKeys" => {
                state.data = V::Null;
                return preferences::request("keys");
            }
            "studioTools" => {
                state.data = V::Null;
                if !matches!(self.page, Arrange | Notes) {
                    self.switch(Arrange);
                }
                self.timeline_ui.palette = true;
            }
            _ => {}
        }
        V::Null
    }
    pub(super) fn studio_input(&mut self, e: &V) -> V {
        self.rebuild = true;
        let k = s(&e["key"]).to_lowercase();
        let state = &mut self.studio;
        if k == "escape" {
            if state.edit.take().is_none() && state.replace.take().is_none() {
                state.data = V::Null;
            }
        } else if state.data["mode"] == "history" {
            if let Some(edit) = &mut state.edit {
                if k == "return" {
                    return self.studio_action("studioName", 0);
                }
                if e["kind"] == "paste" {
                    edit.insert(s(&e["text"]));
                } else {
                    return edit.key(e, &k);
                }
            } else {
                if k == "return" {
                    return self.studio_action("studioJump", 0);
                }
                let d = match k.as_str() {
                    "up" | "cursor up" => -1,
                    "down" | "cursor down" => 1,
                    _ if e["kind"] == "wheel" => {
                        if n(&e["dy"]) > 0. {
                            -1
                        } else {
                            1
                        }
                    }
                    _ => 0,
                };
                state.cursor = state
                    .cursor
                    .saturating_add_signed(d)
                    .min(rows(&state.data["entries"]).len().saturating_sub(1));
            }
        }
        V::Null
    }
    pub(super) fn draw_studio(&self, b: &mut PageMarkup) {
        let state = &self.studio;
        let data = &state.data;
        let mode = s(&data["mode"]);
        let w = (self.w - 36).min(696);
        let h = (self.h - 36).min(if mode == "history" { 564 } else { 426 });
        let x = (self.w - w) / 2;
        let y = (self.h - h) / 2;
        let left = x + 20;
        let right = x + w - 20;
        let bottom = y + h;
        b.add(
            "studioOutside",
            "",
            (0, 0, self.w, self.h),
            "",
            "background:#050a13bb",
        );
        b.add("studioBody", "sheet", (x, y, w, h), "", "");
        b.text(
            "sheetTitle",
            (left, y + 12, w - 140, 32),
            match mode {
                "history" => "Edit history",
                "layouts" => "Workspaces",
                _ => "MAGDA   /   Studio guide",
            },
        );
        b.button("studioClose", (right - 74, y + 13, 74, 30), "Close", false);
        let entries = rows(&data["entries"]);
        match mode {
            "history" => {
                let count = ((h - 160) / 34).max(1) as usize;
                let start = state
                    .cursor
                    .saturating_sub(count / 2)
                    .min(entries.len().saturating_sub(count));
                for (j, (i, e)) in entries
                    .iter()
                    .enumerate()
                    .skip(start)
                    .take(count)
                    .enumerate()
                {
                    let cy = y + 57 + j as i32 * 34;
                    b.add(
                        &format!("studioStep{i}"),
                        if i == state.cursor { "lit" } else { "item" },
                        (left, cy, w - 40, 31),
                        "",
                        "",
                    );
                    b.text(
                        "muted",
                        (left + 9, cy, 75, 31),
                        match (yes(&e["current"]), yes(&e["saved"])) {
                            (true, true) => "Now / saved",
                            (true, _) => "Current",
                            (_, true) => "Saved",
                            _ => "",
                        },
                    );
                    b.text("", (left + 88, cy, w - 320, 31), s(&e["name"]));
                    b.text("changed", (right - 185, cy, 172, 31), s(&e["checkpoint"]));
                }
                if let Some(e) = &state.edit {
                    b.text(
                        "entryFocus",
                        (left, bottom - 89, w - 206, 32),
                        &e.preview(w - 226),
                    );
                } else {
                    b.text(
                        "muted",
                        (left, bottom - 89, w - 206, 32),
                        "Select an edit to revisit it. A checkpoint names the current step.",
                    );
                }
                b.button(
                    "studioName",
                    (right - 160, bottom - 89, 160, 32),
                    if state.edit.is_some() {
                        "Save checkpoint"
                    } else {
                        "Name current step"
                    },
                    false,
                );
                if !entries.is_empty() && state.edit.is_none() {
                    b.button(
                        "studioJump",
                        (right - 160, bottom - 49, 160, 32),
                        "Go to selected edit",
                        true,
                    );
                }
            }
            "layouts" => {
                b.text("cap", (left, y + 52, w - 42, 24), "OPEN A WORKSPACE");
                let cw = (w - 32) / 3;
                for (i, title) in board::PRESETS.iter().enumerate() {
                    b.button(
                        &format!("studioPreset{i}"),
                        (
                            left + (i % 3) as i32 * cw,
                            y + 79 + (i / 3) as i32 * 37,
                            cw - 8,
                            31,
                        ),
                        title,
                        false,
                    );
                }
                b.text("cap", (left, y + 157, w - 42, 24), "SAVED LAYOUTS");
                for i in 0..3 {
                    let cy = y + 185 + i as i32 * 40;
                    let slot = &data["entries"][i];
                    let names = board::Node::parse(&slot["windows"]).map(|tree| {
                        tree.kinds()
                            .iter()
                            .map(|k| board::WINDOWS[*k].0)
                            .collect::<Vec<_>>()
                            .join(", ")
                    });
                    let title = names.unwrap_or_else(|| {
                        PAGES
                            .get(id(&slot["page"]) as usize)
                            .map_or("Empty", |(_, t)| *t)
                            .into()
                    });
                    b.text(
                        "title",
                        (left, cy, w - 329, 32),
                        &format!("Layout {}    /    {title}", i + 1),
                    );
                    if slot.is_object() {
                        b.button(
                            &format!("studioRecall{i}"),
                            (right - 254, cy, 94, 31),
                            "Recall",
                            false,
                        );
                    }
                    b.button(
                        &format!("studioSave{i}"),
                        (right - 152, cy, 152, 31),
                        if state.replace == Some(i) {
                            "Confirm replace"
                        } else if slot.is_object() {
                            "Replace"
                        } else {
                            "Save current"
                        },
                        state.replace == Some(i),
                    );
                }
                if state.previous.is_object() {
                    b.button(
                        "studioPrevious",
                        (right - 152, bottom - 52, 152, 32),
                        "Previous layout",
                        false,
                    );
                }
            }
            _ => {
                b.text(
                    "changed",
                    (left, y + 54, w - 40, 28),
                    &format!(
                        "MAGDA {}    /    Rust + Ruin    /    GPL-3.0-or-later",
                        s(&data["version"])
                    ),
                );
                for (i, (label, hint)) in [
                    (
                        "Commands",
                        "Ctrl + K to search actions. Escape cancels the current edit.",
                    ),
                    (
                        "Arrange",
                        "Drag the ruler to loop. Hold Shift to select time for export.",
                    ),
                    (
                        "Piano roll",
                        "Double-click to add a note. Shift + drag adjusts velocity.",
                    ),
                    (
                        "Automation",
                        "Double-click for a point or region. Shift + A folds lanes.",
                    ),
                    (
                        "Devices",
                        "Drag to adjust. Hold Shift for fine changes. Double-click to reset.",
                    ),
                    (
                        "Samples",
                        "Ctrl+F finds a sound. Click to hear it, drag it to a track or press Enter to add it.",
                    ),
                    (
                        "Workspace",
                        "Windows opens views. Drag a title to dock it, an edge to resize.",
                    ),
                ]
                .iter()
                .enumerate()
                {
                    let cy = y + 91 + i as i32 * 31;
                    b.text("fieldLabel", (left, cy, 111, 30), label);
                    b.text("", (left + 115, cy, w - 155, 30), hint);
                }
                b.button(
                    "studioKeys",
                    (right - 184, bottom - 53, 184, 32),
                    "Keyboard shortcuts",
                    true,
                );
            }
        }
        if !s(&data["error"]).is_empty() {
            b.text(
                "formError",
                (left, bottom - 52, w - 220, 34),
                s(&data["error"]),
            );
        } else if yes(&data["saved"]) {
            b.text("changed", (left, bottom - 52, w - 220, 34), "Layout saved");
        }
    }
}
