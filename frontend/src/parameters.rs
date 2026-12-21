// SPDX-License-Identifier: GPL-3.0-or-later
use super::*;
use project::Edit;
use view::PageMarkup;

const FLAGS: [&str; 3] = ["visible", "mini", "agent"];
const FIELDS: [&str; 7] = [
    "unit", "min", "center", "max", "choices", "prompt", "search",
];
const SCALES: [&str; 6] = [
    "linear",
    "logarithmic",
    "exponential",
    "discrete",
    "boolean",
    "fader_db",
];
const STYLES: [&str; 4] = ["", "knobs", "sliders", "text"];

#[derive(Default)]
pub(super) struct Parameters {
    pub data: V,
    original: V,
    page: usize,
    selected: usize,
    edit: Option<Edit>,
    query: String,
    error: String,
    confirm: bool,
    saving: bool,
    detect_confirm: bool,
    detecting: bool,
}
impl Parameters {
    pub fn receive(&mut self, data: V) {
        *self = Self {
            original: data.clone(),
            data,
            ..Default::default()
        };
    }
    pub fn detected(&mut self, data: &V) {
        if !self.detecting || self.data["token"] != data["token"] {
            return;
        }
        self.detecting = false;
        let mut count = 0;
        for e in rows(&data["entries"]) {
            let i = id(&e["index"]) as usize;
            if i >= rows(&self.data["entries"]).len() {
                continue;
            }
            for k in ["unit", "scale", "min", "center", "max", "choices"] {
                if !e[k].is_null() {
                    self.data["entries"][i][k] = e[k].clone();
                }
            }
            count += 1;
        }
        self.error = if data["error"].is_string() {
            s(&data["error"]).to_owned()
        } else {
            format!("Detected {count} controls. Review before saving.")
        };
    }
    pub fn saved(&mut self, data: &V) -> bool {
        if !self.saving || data["token"] != self.data["token"] {
            return false;
        }
        if yes(&data["ok"]) {
            *self = Self::default();
            true
        } else {
            self.saving = false;
            self.error = "Save failed or changed elsewhere. Reopen to refresh.".into();
            false
        }
    }
    fn internal(&self) -> bool {
        yes(&self.data["internal"])
    }
    fn filtered(&self) -> Vec<usize> {
        let q = self.query.to_lowercase();
        rows(&self.data["entries"])
            .iter()
            .enumerate()
            .filter_map(|(i, d)| {
                (q.is_empty() || s(&d["name"]).to_lowercase().contains(&q)).then_some(i)
            })
            .collect()
    }
    fn value(&self, i: usize) -> String {
        match i {
            6 => self.query.clone(),
            5 => s(&self.data["prompt"]).to_owned(),
            1..=3 => n(&self.data["entries"][self.selected][FIELDS[i]]).to_string(),
            _ => s(&self.data["entries"][self.selected][FIELDS[i]]).to_owned(),
        }
    }
    fn commit(&mut self) -> bool {
        let Some(edit) = self.edit.take() else {
            return true;
        };
        let i = edit.index;
        let text = edit.text.trim();
        match i {
            6 => {
                self.query = text.into();
                self.page = 0;
            }
            5 => self.data["prompt"] = json!(edit.text),
            1..=3 => {
                if let Ok(value) = text.parse::<f32>()
                    && value.is_finite()
                {
                    self.data["entries"][self.selected][FIELDS[i]] = json!(value);
                } else {
                    self.error = "Enter a finite number.".into();
                    self.edit = Some(edit);
                    return false;
                }
            }
            _ => self.data["entries"][self.selected][FIELDS[i]] = json!(text),
        }
        true
    }
    fn save(&mut self) -> V {
        let mut changes = vec![];
        for (i, row) in rows(&self.data["entries"]).iter().enumerate() {
            let base = &self.original["entries"][i];
            if row == base {
                continue;
            }
            let mut change = json!({"index":i});
            for key in ["mini", "agent", "visible", "scale", "unit", "choices"] {
                if row[key] != base[key] {
                    change[key] = row[key].clone();
                }
            }
            if ["min", "max", "center"].iter().any(|k| row[*k] != base[*k]) {
                let (lo, mid, hi) = (n(&row["min"]), n(&row["center"]), n(&row["max"]));
                if !(lo < hi && lo <= mid && mid <= hi) {
                    self.error = format!("{} needs min ≤ center ≤ max.", s(&row["name"]));
                    self.selected = i;
                    return V::Null;
                }
                for key in ["min", "max", "center"] {
                    change[key] = row[key].clone();
                }
            }
            changes.push(change);
        }
        if !self.confirm {
            self.confirm = true;
            return V::Null;
        }
        self.saving = true;
        self.confirm = false;
        op(
            "workspace.parameters",
            json!({"mode":"save","confirm":true,"token":self.data["token"],"changes":changes,
            "prompt":self.data["prompt"],"style":self.data["style"]}),
        )
    }
    pub fn action(&mut self, key: &str, i: usize, capacity: usize) -> V {
        if self.saving {
            return V::Null;
        }
        if self.detecting {
            if key == "cfgCancel" || key == "cfgStop" {
                self.detecting = false;
                return op(
                    "workspace.parameters",
                    json!({"mode":"stop","token":self.data["token"]}),
                );
            }
            return V::Null;
        }
        if key == "cfgCancel" {
            *self = Self::default();
            return op("workspace.parameters", json!({"mode":"close"}));
        }
        self.error.clear();
        if !self.commit() {
            return V::Null;
        }
        let send = std::mem::take(&mut self.detect_confirm);
        if key == "cfgSave" {
            return self.save();
        }
        self.confirm = false;
        let internal = self.internal();
        match key {
            "cfgUndo" => self.receive(self.original.clone()),
            "cfgDetect" | "cfgAi" if !internal => {
                let indices: Vec<_> = self
                    .filtered()
                    .into_iter()
                    .filter(|i| {
                        let d = &self.data["entries"][*i];
                        yes(&d["visible"]) || yes(&d["agent"])
                    })
                    .collect();
                if indices.is_empty() {
                    self.error = "Select visible or agent controls first.".into();
                    return V::Null;
                }
                let ai = key == "cfgAi";
                if ai && !send {
                    self.detect_confirm = true;
                    return V::Null;
                }
                self.detecting = true;
                return op(
                    "workspace.parameters",
                    json!({"mode":"detect","indices":indices,"token":self.data["token"],"ai":ai,"confirm":ai&&send}),
                );
            }
            "cfgSelect" if i < rows(&self.data["entries"]).len() => self.selected = i,
            "cfgPrev" => self.page = self.page.saturating_sub(capacity),
            "cfgNext" if self.page + capacity < self.filtered().len() => self.page += capacity,
            "cfgStyle" if i < 4 => self.data["style"] = json!(STYLES[i]),
            "cfgField" if i < FIELDS.len() => self.edit = Some(Edit::new(i, self.value(i))),
            "cfgScale" if !internal => {
                let row = &mut self.data["entries"][self.selected];
                let at = SCALES
                    .iter()
                    .position(|k| *k == s(&row["scale"]))
                    .unwrap_or(0);
                row["scale"] = json!(SCALES[(at + 1) % SCALES.len()]);
            }
            "cfgToggle"
                if i / 3 < rows(&self.data["entries"]).len() && (!internal || i % 3 == 1) =>
            {
                let row = &mut self.data["entries"][i / 3];
                let key = FLAGS[i % 3];
                row[key] = json!(!yes(&row[key]));
            }
            "cfgBulk" if i < 3 && (!internal || i == 1) => {
                let list = self.filtered();
                let key = FLAGS[i];
                let on = list.iter().any(|&k| !yes(&self.data["entries"][k][key]));
                for k in list {
                    self.data["entries"][k][key] = json!(on);
                }
            }
            _ => {}
        }
        V::Null
    }
    pub fn input(&mut self, e: &V, capacity: usize) -> V {
        if self.saving {
            return V::Null;
        }
        let key = s(&e["key"]).to_lowercase();
        if key == "escape" && self.detect_confirm {
            self.detect_confirm = false;
            return V::Null;
        }
        if key == "escape" {
            if self.edit.take().is_none() && !self.confirm {
                return self.action("cfgCancel", 0, capacity);
            }
            self.confirm = false;
            self.error.clear();
            return V::Null;
        }
        if e["kind"] == "wheel" {
            return self.action(
                if n(&e["dy"]) > 0. {
                    "cfgPrev"
                } else {
                    "cfgNext"
                },
                0,
                capacity,
            );
        }
        if key == "return" || key == "enter" {
            self.commit();
            return V::Null;
        }
        if let Some(edit) = self.edit.as_mut() {
            self.error.clear();
            if e["kind"] == "paste" {
                edit.insert(s(&e["text"]));
            } else {
                return edit.key(e, &key);
            }
        }
        V::Null
    }
    pub fn capacity(height: i32) -> usize {
        (((height - 32).min(674) - 290) / 31).max(1) as usize
    }
    fn field(&self, b: &mut PageMarkup, i: usize, x: i32, y: i32, w: i32, placeholder: &str) {
        let edit = self.edit.as_ref().filter(|e| e.index == i);
        let text = edit.map_or_else(|| self.value(i), |e| e.preview(w - 16));
        b.add(
            &format!("cfgField{i}"),
            if edit.is_some() {
                "entryFocus"
            } else {
                "entry"
            },
            (x, y, w, 28),
            if text.is_empty() { placeholder } else { &text },
            "padding-left:8px",
        );
    }
    pub fn draw(&self, b: &mut PageMarkup, width: i32, height: i32) {
        b.controls.clear();
        let (w, h) = ((width - 32).min(990), (height - 32).min(674));
        let (x, y) = ((width - w) / 2, (height - h) / 2);
        let (l, r, bt) = (x + 16, x + w - 16, y + h);
        let internal = self.internal();
        let list = self.filtered();
        let cap = Self::capacity(height);
        let page = self.page.min(list.len().saturating_sub(1));
        b.add(
            "cfgOutside",
            "",
            (0, 0, width, height),
            "",
            "background:#050a13bc",
        );
        b.add("cfgSheet", "sheet", (x, y, w, h), "", "");
        b.text(
            "sheetTitle",
            (l, y + 7, w - 392, 34),
            &format!("Parameters    /    {}", s(&self.data["name"])),
        );
        if !internal {
            b.button("cfgDetect", (r - 343, y + 10, 73, 27), "Detect", false);
            b.button(
                "cfgAi",
                (r - 264, y + 10, 89, 27),
                if self.detect_confirm {
                    "Confirm AI"
                } else {
                    "AI detect"
                },
                self.detect_confirm,
            );
        }
        b.button("cfgUndo", (r - 169, y + 10, 73, 27), "Revert", false);
        b.button(
            "cfgCancel",
            (r - 91, y + 10, 91, 27),
            if self.detecting { "Stop" } else { "Cancel" },
            false,
        );
        self.field(b, 6, l, y + 50, w - 344, "Filter parameters");
        for (i, style) in ["Default", "Knobs", "Sliders", "Text"].iter().enumerate() {
            b.button(
                &format!("cfgStyle{i}"),
                (r - 302 + i as i32 * 77, y + 50, 71, 28),
                style,
                self.data["style"] == STYLES[i],
            );
        }
        let step = if w < 760 { 70 } else { 96 };
        let edge = r - 3 * step;
        let cols = if internal { 1..2 } else { 0..3 };
        for i in cols.clone() {
            b.button(
                &format!("cfgBulk{i}"),
                (edge + i as i32 * step, y + 87, step - 5, 24),
                ["Visible", "Mini FX", "Agent"][i],
                false,
            );
        }
        b.button("cfgPrev", (l, y + 87, 32, 24), "<", false);
        b.button("cfgNext", (l + 38, y + 87, 32, 24), ">", false);
        b.text(
            "muted",
            (l + 82, y + 87, edge - l - 88, 24),
            &format!(
                "{}–{} of {}    /    Toggle column to set all matches",
                (page + 1).min(list.len()),
                (page + cap).min(list.len()),
                list.len()
            ),
        );
        for (j, &i) in list.iter().skip(page).take(cap).enumerate() {
            let top = y + 118 + j as i32 * 31;
            let row = &self.data["entries"][i];
            b.add(
                &format!("cfgSelect{i}"),
                if i == self.selected {
                    "item on"
                } else {
                    "item"
                },
                (l, top, edge - l - 7, 27),
                s(&row["name"]),
                "",
            );
            for col in cols.clone() {
                let on = yes(&row[FLAGS[col]]);
                let style = if on && col == 2 {
                    "agentBadge"
                } else if on {
                    "hot"
                } else {
                    "control"
                };
                b.add(
                    &format!("cfgToggle{}", 3 * i + col),
                    style,
                    (edge + col as i32 * step, top, step - 5, 27),
                    if on { "On" } else { "Off" },
                    "",
                );
            }
        }
        if !internal {
            let row = &self.data["entries"][self.selected];
            b.text(
                "cap",
                (l, bt - 170, w - 32, 22),
                &format!(
                    "{}    /    UNIT     MIN     CENTER     MAX     SCALE     CHOICES  ( | )",
                    s(&row["name"])
                ),
            );
            let cell = (w - 32) / 7;
            for i in 0..4 {
                self.field(
                    b,
                    i,
                    l + i as i32 * cell,
                    bt - 144,
                    cell - 4,
                    ["Unit", "Min", "Center", "Max"][i],
                );
            }
            b.button(
                "cfgScale",
                (l + 4 * cell, bt - 144, cell + 17, 28),
                s(&row["scale"]),
                false,
            );
            self.field(b, 4, l + 5 * cell + 22, bt - 144, 2 * cell - 22, "Labels");
        } else {
            b.text(
                "muted",
                (l, bt - 164, w - 32, 42),
                "Internal devices use Mini FX assignments. Their panel layout stays fixed.",
            );
        }
        b.text("cap", (l, bt - 106, 118, 28), "AGENT PROMPT");
        self.field(
            b,
            5,
            l + 123,
            bt - 106,
            w - 155,
            "Optional instructions for this plug-in",
        );
        b.text(
            "muted",
            (l, bt - 56, w - 211, 32),
            if self.detecting {
                "Analyzing controls. Stop to discard results."
            } else if self.detect_confirm {
                "Send plug-in and parameter details to your AI provider?"
            } else if !self.error.is_empty() {
                &self.error
            } else if self.confirm {
                "Update all instances of this plug-in?"
            } else {
                "Saved per plug-in across projects."
            },
        );
        if self.detecting {
            b.controls.clear();
            b.button(
                "cfgStop",
                (r - 160, bt - 56, 160, 32),
                "Stop detection",
                false,
            );
            return;
        }
        b.button(
            "cfgSave",
            (r - 160, bt - 56, 160, 32),
            if self.saving {
                "Saving…"
            } else if self.confirm {
                "Confirm changes"
            } else {
                "Save settings"
            },
            true,
        );
    }
}
