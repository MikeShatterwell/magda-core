// SPDX-License-Identifier: GPL-3.0-or-later
use super::*;
use view::PageMarkup;

const RATES: [i64; 5] = [44100, 48000, 88200, 96000, 192000];
const MP3: [i64; 7] = [1000, 1002, 1004, 128, 192, 256, 320];
const OPUS: [i64; 7] = [64, 96, 128, 160, 192, 256, 320];
const ROW: i32 = 43;

pub(super) fn open(form: &str) -> V {
    op("workspace.form", json!({"form":form}))
}

#[derive(Default)]
pub(super) struct Form {
    data: V,
    credits: bool,
    edit: Option<Edit>,
    scroll: usize,
    error: String,
}

// Byte offsets always fall on UTF-8 boundaries. The original value remains
// untouched until the editor is committed, so Escape can revert a single field.
pub(super) struct Edit {
    pub(super) index: usize,
    pub(super) text: String,
    anchor: usize,
    cursor: usize,
}
impl Edit {
    pub(super) fn new(index: usize, text: String) -> Self {
        Self {
            index,
            cursor: text.len(),
            anchor: 0,
            text,
        }
    }
    fn selection(&self) -> std::ops::Range<usize> {
        self.anchor.min(self.cursor)..self.anchor.max(self.cursor)
    }
    pub(super) fn insert(&mut self, value: &str) {
        let range = self.selection();
        let value: String = value
            .chars()
            .filter(|c| !c.is_control() || *c == '\n')
            .collect();
        self.cursor = range.start + value.len();
        self.anchor = self.cursor;
        self.text.replace_range(range, &value);
    }
    pub(super) fn key(&mut self, e: &V, key: &str) -> V {
        let ctrl = yes(&e["ctrl"]);
        let left = self.text[..self.cursor]
            .char_indices()
            .next_back()
            .map_or(0, |(i, _)| i);
        let right = self.text[self.cursor..]
            .chars()
            .next()
            .map_or(self.cursor, |c| self.cursor + c.len_utf8());
        let selection = self.selection();
        match key {
            "v" if ctrl => return op("workspace.paste", json!({"long":true})),
            "a" if ctrl => {
                self.anchor = 0;
                self.cursor = self.text.len();
            }
            "c" | "x" if ctrl && !selection.is_empty() => {
                let copy = op(
                    "workspace.copy",
                    json!({"text":self.text[selection].to_owned()}),
                );
                if key == "x" {
                    self.insert("");
                }
                return copy;
            }
            "backspace" | "delete" => {
                if selection.is_empty() {
                    self.anchor = if key == "backspace" { left } else { right };
                }
                self.insert("");
            }
            "left" | "cursor left" | "right" | "cursor right" | "home" | "end" => {
                let shift = yes(&e["shift"]);
                self.cursor = match key {
                    "home" => 0,
                    "end" => self.text.len(),
                    "left" | "cursor left" => {
                        if !shift && !selection.is_empty() {
                            selection.start
                        } else {
                            left
                        }
                    }
                    _ => {
                        if !shift && !selection.is_empty() {
                            selection.end
                        } else {
                            right
                        }
                    }
                };
                if !shift {
                    self.anchor = self.cursor;
                }
            }
            _ if !ctrl
                && !s(&e["text"]).is_empty()
                && !s(&e["text"]).chars().any(char::is_control) =>
            {
                self.insert(s(&e["text"]))
            }
            _ => {}
        }
        V::Null
    }
    pub(super) fn preview(&self, width: i32) -> String {
        let before = &self.text[..self.cursor];
        let start = before
            .char_indices()
            .rev()
            .nth((width / 10).max(1) as usize)
            .map_or(0, |(i, _)| i);
        let value = if self.anchor != self.cursor {
            let r = self.selection();
            format!(
                "{}[{}]{}",
                &self.text[..r.start],
                &self.text[r.clone()],
                &self.text[r.end..]
            )
        } else {
            format!("{}|{}", &before[start..], &self.text[self.cursor..])
        };
        value.replace('\n', "  /  ")
    }
}
impl Form {
    pub(super) fn settings(&self) -> bool {
        self.data["form"] == "settings"
    }

    pub(super) fn new(mut data: V) -> Self {
        let form = data["form"].take();
        if form == "settings" {
            data = data["values"].take();
        } else if form == "audio" || form == "midi" {
            let rate = n(&data["rate"]);
            data["rate"] = json!(
                [44100, 48000, 96000, 192000]
                    .into_iter()
                    .rev()
                    .find(|&r| r as f64 <= rate)
                    .unwrap_or(44100)
            );
            if !MP3.contains(&id(&data["mp3"])) {
                data["mp3"] = json!(1002);
            }
            if !OPUS.contains(&id(&data["opus"])) {
                data["opus"] = json!(160);
            }
            data["range"] = json!("song");
            data["multi"] = json!(true);
            data["lead"] = json!(0);
            data["dither"] = json!(1);
            data["stems"] = json!(false);
            data["fx"] = json!(true);
            data["selected"] = json!(!rows(&data["tracks"]).is_empty());
            data["normalize"] = json!(false);
            data["realtime"] = json!(false);
            Self::constrain(&mut data);
        }
        data["form"] = form;
        Self {
            data,
            ..Self::default()
        }
    }
    fn constrain(d: &mut V) {
        if d["format"] == "MP3" && id(&d["rate"]) > 48000 {
            d["rate"] = json!(48000);
        }
        if !matches!(id(&d["depth"]), 16 | 24 | 32) || (d["format"] == "FLAC" && d["depth"] == 32) {
            d["depth"] = json!(24);
        }
    }
    fn commit(&mut self) -> bool {
        let Some(edit) = self.edit.take() else {
            return true;
        };
        if self.credits {
            self.data["fields"][edit.index]["text"] = json!(edit.text.trim());
        } else if let Ok(bars) = edit.text.trim().parse::<i64>()
            && (16..=4096).contains(&bars)
            && bars % 16 == 0
        {
            self.data["bars"] = json!(bars);
        } else {
            self.error = "Use a multiple of 16 between 16 and 4096.".into();
            self.edit = Some(edit);
            return false;
        }
        self.error.clear();
        true
    }
    fn edit(&mut self, i: usize) {
        let value = if self.credits {
            s(&self.data["fields"][i]["text"]).to_owned()
        } else {
            self.data["bars"].to_string()
        };
        self.edit = Some(Edit::new(i, value));
    }
    fn count(&self) -> usize {
        match s(&self.data["form"]) {
            "settings" if self.credits => rows(&self.data["fields"]).len(),
            "settings" => 4,
            "recovery" => rows(&self.data["entries"]).len().max(1),
            "midi" => 2,
            _ => {
                8 + usize::from(
                    matches!(s(&self.data["format"]), "WAV" | "FLAC") && self.data["depth"] != 32,
                ) + usize::from(yes(&self.data["stems"]))
            }
        }
    }
    fn capacity(&self, h: i32) -> usize {
        ((h - 180) / ROW).max(1) as usize
    }
    fn limit(&self, h: i32) -> usize {
        self.count().saturating_sub(self.capacity(h))
    }
    fn scroll_by(&mut self, h: i32, by: isize) {
        self.scroll = self
            .scroll
            .min(self.limit(h))
            .saturating_add_signed(by)
            .min(self.limit(h));
    }
    fn apply(&mut self, what: &str, k: usize) -> V {
        let d = &mut self.data;
        match what {
            "formApply" => return op("workspace.submit", d.clone()),
            "formOlder" => return op("workspace.submit", json!({"form":"recovery","browse":true})),
            "formRecover" => {
                let entry = &d["entries"][k];
                return op(
                    "workspace.submit",
                    json!({"form":"recovery","path":entry["path"],"saved":entry["saved"]}),
                );
            }
            "formTab" => {
                self.credits = k == 1;
                self.scroll = 0;
            }
            "formEdit" => self.edit(k),
            "formRate" => d["rate"] = json!(RATES[k]),
            "formDepth" => d["depth"] = json!([16, 24, 32][k]),
            "formBounce" => d["bounce"] = json!([16, 24, 32][k]),
            "formRange" => d["range"] = json!(["song", "selection", "loop"][k]),
            "formMulti" => d["multi"] = json!(k == 1),
            "formFormat" => {
                d["format"] = json!(["WAV", "FLAC", "OPUS", "MP3"][k]);
                Self::constrain(d);
            }
            "formMp" => d["mp3"] = json!(MP3[k]),
            "formOpus" => d["opus"] = json!(OPUS[k]),
            "formDither" => d["dither"] = json!(k),
            "formLead" => d["lead"] = json!((id(&d["lead"]) + [-1, 1][k]).clamp(0, 20)),
            "formBars" => {
                d["bars"] = json!(((id(&d["bars"]) + [-1, 16][k]) / 16 * 16).clamp(16, 4096))
            }
            "formPreset" => {
                d["format"] = json!(if k == 2 { "MP3" } else { "WAV" });
                d["depth"] = json!(if k == 1 { 32 } else { 24 });
                if k == 2 {
                    d["mp3"] = json!(320);
                }
                d["rate"] = json!(48000);
                d["normalize"] = json!(false);
                d["dither"] = json!(0);
                d["stems"] = json!(k >= 3);
                d["fx"] = json!(k != 4);
            }
            "formStems" => d["stems"] = json!(k == 1),
            "formToggle" => {
                let field = ["normalize", "realtime", "fx", "selected"][k];
                d[field] = json!(!yes(&d[field]));
            }
            _ => {}
        }
        V::Null
    }
}
impl Workspace {
    pub(super) fn receive_form(&mut self, data: V) {
        self.rebuild = true;
        self.press = None;
        if let Some(error) = data["error"].as_str() {
            if let Some(f) = self.form.as_mut() {
                f.error = error.into();
            } else {
                self.status = error.into();
            }
        } else if data["kind"] == "form" {
            self.form = Some(Form::new(data));
            self.status.clear();
        } else {
            self.form = None;
            if data["form"] == "settings" {
                self.status = "Project settings applied.".into();
            }
        }
    }
    pub(super) fn form_action(&mut self, what: &str, k: usize) -> V {
        self.rebuild = true;
        if what == "formCancel" {
            self.form = None;
            return V::Null;
        }
        let Some(f) = self.form.as_mut() else {
            return V::Null;
        };
        if !what.starts_with("form") || !f.commit() {
            return V::Null;
        }
        if what == "formScroll" {
            f.scroll_by(self.h, [-1, 1][k]);
            return V::Null;
        }
        let op = f.apply(what, k);
        f.scroll_by(self.h, 0);
        op
    }
    pub(super) fn form_input(&mut self, e: &V) -> V {
        let f = self.form.as_mut().unwrap();
        self.rebuild = true;
        match s(&e["kind"]) {
            "wheel" => {
                let dy = n(&e["dy"]);
                if dy != 0. && f.commit() {
                    f.scroll_by(self.h, if dy > 0. { -1 } else { 1 });
                }
            }
            "paste" => {
                if let Some(edit) = &mut f.edit {
                    let text = s(&e["text"]).replace("\r\n", "\n");
                    edit.insert(&text);
                }
            }
            "key" => {
                let key = s(&e["key"]).to_lowercase();
                match key.as_str() {
                    "escape" => {
                        self.press = None;
                        if f.edit.take().is_none() {
                            self.form = None;
                        } else {
                            f.error.clear();
                        }
                    }
                    "return"
                        if yes(&e["shift"])
                            && f.credits
                            && f.edit.as_ref().is_some_and(|edit| {
                                f.data["fields"][edit.index]["key"] == "comment"
                            }) =>
                    {
                        f.edit.as_mut().unwrap().insert("\n");
                    }
                    "return" if f.edit.is_some() => {
                        f.commit();
                    }
                    "tab" if f.credits && f.count() > 0 => {
                        let next = match &f.edit {
                            None => 0,
                            Some(edit) if yes(&e["shift"]) => {
                                (edit.index + f.count() - 1) % f.count()
                            }
                            Some(edit) => (edit.index + 1) % f.count(),
                        };
                        f.commit();
                        f.edit(next);
                        let cap = f.capacity(self.h);
                        f.scroll = f.scroll.clamp((next + 1).saturating_sub(cap), next);
                    }
                    _ if f.edit.is_some() => return f.edit.as_mut().unwrap().key(e, &key),
                    "up" | "cursor up" => f.scroll_by(self.h, -1),
                    "down" | "cursor down" => f.scroll_by(self.h, 1),
                    "return" if f.data["form"] != "recovery" => {
                        return self.form_action("formApply", 0);
                    }
                    _ => {}
                }
            }
            _ => {}
        }
        V::Null
    }
}

// Every visible row uses the same geometry for layout and pointer targeting.
struct Body<'a> {
    b: &'a mut PageMarkup,
    x: i32,
    y: i32,
    w: i32,
    label: i32,
    offset: usize,
    capacity: usize,
    index: usize,
}
impl Body<'_> {
    fn row(&mut self, label: &str) -> Option<(i32, i32, i32)> {
        let i = self.index;
        self.index += 1;
        if i < self.offset || i >= self.offset + self.capacity {
            return None;
        }
        let y = self.y + (i - self.offset) as i32 * ROW;
        if label.is_empty() {
            return Some((self.x, y, self.w));
        }
        self.b
            .text("fieldLabel", (self.x, y, self.label - 6, 34), label);
        Some((self.x + self.label, y, self.w - self.label))
    }
    fn choices(
        &mut self,
        label: &str,
        key: &str,
        items: &[&str],
        active: Option<usize>,
        skip: &[usize],
    ) {
        let Some((x, y, w)) = self.row(label) else {
            return;
        };
        let count = (items.len() - skip.len()) as i32;
        let mut j = 0;
        for (i, title) in items.iter().enumerate() {
            if skip.contains(&i) {
                continue;
            }
            self.b.add(
                &format!("form{key}{i}"),
                if Some(i) == active { "lit" } else { "control" },
                (
                    x + j * w / count,
                    y,
                    (j + 1) * w / count - j * w / count - 4,
                    34,
                ),
                title,
                "",
            );
            j += 1;
        }
    }
    fn toggle(&mut self, label: &str, d: &V, items: &[(usize, &str, &str)]) {
        let Some((x, y, w)) = self.row(label) else {
            return;
        };
        let width = w / items.len() as i32;
        for (i, (k, field, title)) in items.iter().enumerate() {
            let on = yes(&d[*field]);
            self.b.add(
                &format!("formToggle{k}"),
                if on { "lit" } else { "control" },
                (x + i as i32 * width, y, width - 4, 34),
                &format!("{title}   {}", if on { "On" } else { "Off" }),
                "",
            );
        }
    }
    fn number(&mut self, label: &str, key: &str, value: &str, edit: Option<&Edit>) {
        let Some((x, y, w)) = self.row(label) else {
            return;
        };
        self.b
            .button(&format!("form{key}0"), (x, y, 38, 34), "-", false);
        self.b
            .button(&format!("form{key}1"), (x + w - 42, y, 38, 34), "+", false);
        let bounds = (x + 44, y, w - 92, 34);
        if key == "Bars" {
            self.b.add(
                "formEdit0",
                if edit.is_some() { "entryFocus" } else { "item" },
                bounds,
                &edit.map_or_else(|| value.to_owned(), |e| e.preview(w - 112)),
                "",
            );
        } else {
            self.b.text("control", bounds, value);
        }
    }
}
impl Form {
    pub(super) fn draw(&self, b: &mut PageMarkup, w: i32, h: i32) {
        let d = &self.data;
        let kind = s(&d["form"]);
        let (title, action, help) = match kind {
            "settings" => (
                "Project settings",
                "Apply changes",
                if self.credits {
                    "Tab moves between credits. Shift + Enter adds a comment line."
                } else {
                    "Enter a timeline length in multiples of 16 bars."
                },
            ),
            "audio" => (
                "Export audio",
                "Choose destination",
                "Choose a file or a folder for stems in the next step.",
            ),
            "midi" => (
                "Export MIDI",
                "Choose destination",
                "Format 1 keeps tracks separate. Format 0 combines them.",
            ),
            _ => (
                "Recover project",
                "Older autosave",
                "Choose a snapshot to review before restoring.",
            ),
        };
        let width = (w - 32).min(774);
        let cap = self.capacity(h).min(self.count());
        let height = 146 + cap as i32 * ROW;
        let (x, y) = ((w - width) / 2, (h - height) / 2);
        b.add("blocker", "", (0, 0, w, h), "", "background:#060a11c9");
        b.add("sheet", "sheet", (x, y, width, height), "", "");
        b.text("sheetTitle", (x + 24, y + 9, width - 48, 44), title);
        if kind == "settings" {
            b.button(
                "formTab0",
                (x + width - 224, y + 13, 96, 32),
                "General",
                !self.credits,
            );
            b.button(
                "formTab1",
                (x + width - 124, y + 13, 100, 32),
                "Metadata",
                self.credits,
            );
        }
        let limit = self.limit(h);
        let offset = self.scroll.min(limit);
        let mut body = Body {
            b,
            x: x + 24,
            y: y + 65,
            w: width - 44,
            label: ((width - 44) / 4).min(158),
            offset,
            capacity: cap,
            index: 0,
        };
        let rate = RATES.iter().position(|&v| v as f64 == n(&d["rate"]));
        let depth = |k: &str| [16, 24, 32].iter().position(|&v| v == id(&d[k]));
        let rates = ["44.1 kHz", "48 kHz", "88.2 kHz", "96 kHz", "192 kHz"];
        let depths = ["16-bit", "24-bit", "32-bit float"];
        if kind == "settings" && self.credits {
            for (i, field) in rows(&d["fields"]).iter().enumerate() {
                let label = if field["key"] == "originalArtist" {
                    "Original artist"
                } else {
                    s(&field["label"])
                };
                if let Some((x, y, w)) = body.row(label) {
                    let edit = self.edit.as_ref().filter(|e| e.index == i);
                    let value = edit.map_or_else(
                        || s(&field["text"]).replace('\n', "  /  "),
                        |e| e.preview(w - 28),
                    );
                    body.b.add(
                        &format!("formEdit{i}"),
                        if edit.is_some() { "entryFocus" } else { "item" },
                        (x, y, w - 4, 34),
                        &value,
                        "",
                    );
                }
            }
        } else if kind == "settings" {
            body.number(
                "Timeline",
                "Bars",
                &format!("{} bars", d["bars"]),
                self.edit.as_ref(),
            );
            body.choices("Sample rate", "Rate", &rates, rate, &[]);
            body.choices("Render depth", "Depth", &depths, depth("depth"), &[]);
            body.choices("Bounce depth", "Bounce", &depths, depth("bounce"), &[]);
        } else if kind == "recovery" {
            if rows(&d["entries"]).is_empty() {
                body.b.text(
                    "muted",
                    (body.x, body.y, body.w, 34),
                    "No unsaved projects found.",
                );
            }
            for (i, item) in rows(&d["entries"]).iter().enumerate() {
                if let Some((x, y, w)) = body.row("") {
                    body.b
                        .item(&format!("formRecover{i}"), (x, y, w - 4, 36), "");
                    body.b
                        .text("title", (x + 12, y, w / 2 - 24, 36), s(&item["name"]));
                    body.b.text(
                        "muted",
                        (x + w / 2, y, w / 2 - 12, 36),
                        &format!(
                            "{}    {} tracks    MAGDA {}",
                            s(&item["date"]),
                            item["tracks"],
                            s(&item["version"])
                        ),
                    );
                }
            }
        } else {
            let mp3 = d["format"] == "MP3";
            if kind == "audio" {
                body.choices(
                    "Presets",
                    "Preset",
                    &["Mix", "Master", "MP3 320", "Wet stems", "Dry stems"],
                    None,
                    &[],
                );
                body.choices(
                    "Format",
                    "Format",
                    &["WAV", "FLAC", "Opus", "MP3"],
                    ["WAV", "FLAC", "OPUS", "MP3"]
                        .iter()
                        .position(|v| d["format"] == *v),
                    &[],
                );
                body.choices(
                    "Sample rate",
                    "Rate",
                    &rates,
                    rate,
                    if mp3 { &[2, 3, 4] } else { &[2] },
                );
                if mp3 {
                    body.choices(
                        "MP3 quality",
                        "Mp",
                        &["V0", "V2", "V4", "128k", "192k", "256k", "320k"],
                        MP3.iter().position(|&v| v == id(&d["mp3"])),
                        &[],
                    );
                } else if d["format"] == "OPUS" {
                    body.choices(
                        "Bitrate (kbps)",
                        "Opus",
                        &["64", "96", "128", "160", "192", "256", "320"],
                        OPUS.iter().position(|&v| v == id(&d["opus"])),
                        &[],
                    );
                } else {
                    body.choices(
                        "Bit depth",
                        "Depth",
                        &depths,
                        depth("depth"),
                        if d["format"] == "FLAC" { &[2] } else { &[] },
                    );
                    if d["depth"] != 32 {
                        body.choices(
                            "Dither",
                            "Dither",
                            &["Off", "TPDF", "Noise shaped"],
                            Some(id(&d["dither"]) as usize),
                            &[],
                        );
                    }
                }
                body.toggle(
                    "Render",
                    d,
                    &[(0, "normalize", "Normalize"), (1, "realtime", "Real time")],
                );
                body.number(
                    "Lead-in silence",
                    "Lead",
                    &format!("{:.1} seconds", n(&d["lead"]) / 10.),
                    None,
                );
                body.choices(
                    "Output",
                    "Stems",
                    &["Stereo mix", "Track stems"],
                    Some(yes(&d["stems"]) as usize),
                    &[],
                );
                if yes(&d["stems"]) {
                    let title = format!("Selected tracks ({})", rows(&d["tracks"]).len());
                    let mut items = vec![(2, "fx", "Track effects")];
                    if !rows(&d["tracks"]).is_empty() {
                        items.push((3, "selected", &title));
                    }
                    body.toggle("Stems", d, &items);
                }
            } else {
                body.choices(
                    "MIDI format",
                    "Multi",
                    &["0   Single track", "1   Multiple tracks"],
                    Some(yes(&d["multi"]) as usize),
                    &[],
                );
            }
            let mut skip = vec![];
            if n(&d["end"]) <= n(&d["start"]) {
                skip.push(1);
            }
            if !yes(&d["loop"]) {
                skip.push(2);
            }
            body.choices(
                "Range",
                "Range",
                &["Entire song", "Time selection", "Loop region"],
                ["song", "selection", "loop"]
                    .iter()
                    .position(|v| d["range"] == *v),
                &skip,
            );
        }
        let foot = y + height - 57;
        b.rect("grid", (x + 24, foot - 13, width - 48, 1));
        if limit > 0 {
            b.button("formScroll0", (x + 24, foot, 50, 34), "Up", false);
            b.button("formScroll1", (x + 79, foot, 56, 34), "Down", false);
            b.text(
                "muted",
                (x + 145, foot, width - 422, 34),
                &format!("{} - {} of {}", offset + 1, offset + cap, self.count()),
            );
        } else if self.error.is_empty() {
            b.text("muted", (x + 24, foot, width - 306, 34), help);
        }
        if !self.error.is_empty() {
            b.add(
                "",
                "formError",
                (x + 20, foot - 22, width - 40, 20),
                &self.error,
                "",
            );
        }
        b.button(
            "formCancel",
            (x + width - 276, foot, 84, 34),
            "Cancel",
            false,
        );
        b.button(
            if kind == "recovery" {
                "formOlder"
            } else {
                "formApply"
            },
            (x + width - 184, foot, 160, 34),
            action,
            true,
        );
    }
}
