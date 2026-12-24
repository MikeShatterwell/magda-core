// SPDX-License-Identifier: GPL-3.0-or-later
use super::*;
use project::Edit;
use view::PageMarkup;
const ROOTS: [&str; 12] = [
    "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B",
];
const LIST: [&str; 3] = ["chordTrack.get", "grooves.list", "trackPresets.list"];
#[derive(Default)]
pub(super) struct Music {
    pub open: bool,
    tab: usize,
    items: Vec<V>,
    qualities: V,
    first: usize,
    at: usize,
    octave: usize,
    window: usize,
    edit: Option<Edit>,
    confirm: String,
    pub status: String,
    draft: bool,
    target: usize,
    template: String,
    grid: usize,
    offsets: [f64; 16],
    custom: bool,
}
impl Music {
    pub fn receive(&mut self, d: &V) {
        if d["op"] == "chordTrack.detect" {
            let result = rows(&d["value"]["chords"]);
            if result.is_empty() {
                self.status = "No supported chords in the selected clip.".into();
                return;
            }
            self.items = result.to_vec();
            self.draft = true;
            self.at = 0;
            self.first = 0;
            self.confirm.clear();
            self.status =
                "Preview only. Apply replaces the chord track with root-position voicings.".into();
            return;
        }
        let Some(tab) = LIST.iter().position(|v| *v == d["op"]) else {
            return;
        };
        *self = Self {
            open: true,
            tab,
            octave: 4,
            window: 2,
            qualities: d["qualities"].clone(),
            grid: 4,
            ..Default::default()
        };
        if tab == 0 {
            self.items = rows(&d["value"]["chords"]).to_vec();
            for item in &mut self.items {
                if let Some((pitch, quality)) = s(&item["name"]).split_once(' ') {
                    let root = pitch
                        .trim_end_matches(|v: char| v.is_ascii_digit())
                        .to_owned();
                    let quality = quality.to_owned();
                    if ROOTS.contains(&root.as_str())
                        && rows(&self.qualities).iter().any(|v| *v == quality)
                    {
                        if let Some(oct) = pitch.chars().last().and_then(|c| c.to_digit(10)) {
                            self.octave = oct.min(6) as usize;
                        }
                        item["root"] = json!(root);
                        item["quality"] = json!(quality);
                    }
                }
            }
        } else {
            self.items = rows(&d["value"]).to_vec();
        }
    }
    fn valid(&self) -> bool {
        let mut end = 0.;
        self.items.len() <= 256
            && self.items.iter().all(|c| {
                let start = n(&c["startBeat"]);
                let len = n(&c["lengthBeats"]);
                let ok =
                    start >= end && len > 0. && c["root"].is_string() && c["quality"].is_string();
                end = start + len;
                ok && end <= 1e6
            })
    }
    fn commit(&mut self) {
        let Some(e) = self.edit.take() else {
            return;
        };
        self.confirm.clear();
        self.status.clear();
        if e.index == 2 {
            self.template = e.text.trim().into();
            return;
        }
        let Some(c) = self.items.get_mut(self.at) else {
            return;
        };
        let Ok(value) = e.text.parse::<f64>() else {
            self.status = "Enter a beat value.".into();
            self.edit = Some(e);
            return;
        };
        if !value.is_finite() || !(0. ..=1e6).contains(&value) || (e.index == 1 && value == 0.) {
            self.status = "Check start and length.".into();
            self.edit = Some(e);
            return;
        }
        c[["startBeat", "lengthBeats"][e.index]] = json!(value);
        self.draft = true;
    }
    fn field(&self, i: usize, fallback: &str, w: i32) -> String {
        self.edit
            .as_ref()
            .filter(|e| e.index == i)
            .map_or_else(|| fallback.to_owned(), |e| e.preview(w))
    }
    // Apply replaces the whole progression behind a confirmation, so chords
    // being written stay valid when an agent edits something else.
    pub fn keep_draft(&mut self) -> bool {
        if self.draft {
            self.confirm.clear();
            self.status = "Project changed. Your chord changes are kept.".into();
        }
        self.draft
    }
    fn armed(&mut self, key: &str) -> bool {
        let ready = self.confirm == key;
        self.confirm = if ready { String::new() } else { key.into() };
        ready
    }
    fn scroll(&mut self, delta: isize) {
        self.first = self
            .first
            .saturating_add_signed(delta)
            .min(self.items.len().saturating_sub(1));
    }
}
impl Workspace {
    fn musical_targets(&self) -> Vec<i64> {
        rows(&self.model["tracks"])
            .iter()
            .filter(|v| {
                id(&v["id"]) >= 0
                    && !yes(&v["frozen"])
                    && matches!(s(&v["type"]), "media" | "audio" | "")
            })
            .map(|v| id(&v["id"]))
            .collect()
    }
    pub(super) fn music_input(&mut self, e: &V) -> V {
        self.rebuild = true;
        let key = s(&e["key"]).to_lowercase();
        let m = &mut self.music;
        if key == "escape" {
            if m.edit.take().is_none() {
                m.open = false;
            }
        } else if e["kind"] == "wheel" {
            m.scroll(if n(&e["dy"]) > 0. { -2 } else { 2 });
        } else if let Some(edit) = &mut m.edit {
            if e["kind"] == "paste" {
                edit.insert(s(&e["text"]));
            } else if matches!(key.as_str(), "return" | "enter") {
                m.commit();
            } else {
                return edit.key(e, &key);
            }
        }
        V::Null
    }
    pub(super) fn music_action(&mut self, key: &str, k: usize) -> V {
        self.rebuild = true;
        let targets = self.musical_targets();
        let clip = self.clip();
        let midi = clip["type"] == "midi";
        let length = n(&clip["lengthBeats"]);
        let bar = self.bar();
        let m = &mut self.music;
        // A stray click beside the dialog must not discard chords being written.
        if key == "musicOutside" && m.draft {
            m.status = "Chord changes are not applied. Apply or Close.".into();
            return V::Null;
        }
        if key == "musicClose" || key == "musicOutside" {
            m.open = false;
            return V::Null;
        }
        if key == "musicOpen" {
            return op(LIST[0], json!({}));
        }
        if m.edit.is_some() {
            m.commit();
            return V::Null;
        }
        if key != m.confirm {
            m.confirm.clear();
        }
        m.status.clear();
        if key == "musicTab" && k < 3 {
            return op(LIST[k], json!({}));
        }
        let at = m.at;
        let row = m.items.get(at).unwrap_or(&V::Null);
        match key {
            "musicRow" if k < m.items.len() => m.at = k,
            "musicCreate" => return op("chordTrack.ensure", json!({})),
            "musicAdd" if m.items.len() < 256 => {
                let start = m
                    .items
                    .last()
                    .map_or(0., |v| n(&v["startBeat"]) + n(&v["lengthBeats"]));
                m.items
                    .push(json!({"startBeat":start,"lengthBeats":bar,"root":"C","quality":"maj"}));
                m.at = m.items.len() - 1;
                m.first = m.at.saturating_sub(1);
                m.draft = true;
            }
            "musicDelete" if at < m.items.len() => {
                m.items.remove(at);
                m.at = at.saturating_sub(1);
                m.scroll(0);
                m.draft = true;
            }
            "musicRoot" if !row.is_null() => {
                let pos = ROOTS
                    .iter()
                    .position(|v| *v == row["root"])
                    .map_or(0, |i| (i + 1) % 12);
                m.items[at]["root"] = json!(ROOTS[pos]);
                m.draft = true;
            }
            "musicQuality" if !row.is_null() && !rows(&m.qualities).is_empty() => {
                let list = rows(&m.qualities);
                let pos = list
                    .iter()
                    .position(|v| *v == row["quality"])
                    .map_or(0, |i| (i + 1) % list.len());
                m.items[at]["quality"] = list[pos].clone();
                m.draft = true;
            }
            "musicField" if k < 2 && !row.is_null() => {
                m.edit = Some(Edit::new(
                    k,
                    n(&row[["startBeat", "lengthBeats"][k]]).to_string(),
                ))
            }
            "musicOctave" => {
                m.octave = (m.octave + 1) % 7;
                m.draft = true;
            }
            "musicWindow" => m.window = if m.window == 16 { 1 } else { m.window * 2 },
            "musicDetect" if midi => {
                return op(
                    "chordTrack.detect",
                    json!({"sourceClipId":self.clip,"startBeat":0.,"endBeat":length,"windowBeats":m.window}),
                );
            }
            "musicApply" if m.draft => {
                if !m.valid() {
                    m.status = "Check for overlapping chords or unsupported names.".into();
                } else if m.armed(key) {
                    let chords=m.items.iter().map(|v|json!({"root":v["root"],"quality":v["quality"],"startBeat":v["startBeat"],"lengthBeats":v["lengthBeats"]})).collect::<Vec<_>>();
                    return op(
                        "chordTrack.replaceProgression",
                        json!({"chords":chords,"octave":m.octave,"inversion":0,"voicing":"root"}),
                    );
                } else {
                    m.status =
                        "This replaces all chord clips, including custom voicings and edits."
                            .into();
                }
            }
            "musicTarget" if !targets.is_empty() => m.target = (m.target + 1) % targets.len(),
            "musicSend" if row["clipId"].is_number() && !m.draft && m.target < targets.len() => {
                return op(
                    "chordTrack.sendToTrack",
                    json!({"sourceClipId":row["clipId"],"targetTrackId":targets[m.target],"startBeat":n(&row["startBeat"])-n(&row["clipBeat"]),"occupiedPolicy":"fail","voicing":"source","instrumentPolicy":"preserve_target"}),
                );
            }
            "musicUse" if self.clip >= 0 && row.is_string() => {
                return op(
                    "clips.update",
                    json!({"clipId":self.clip,"grooveTemplate":row}),
                );
            }
            "musicClear" if self.clip >= 0 => {
                return op(
                    "clips.update",
                    json!({"clipId":self.clip,"grooveTemplate":""}),
                );
            }
            "musicCustom" => m.custom = !m.custom,
            "musicGrid" => m.grid = if m.grid == 16 { 1 } else { m.grid * 2 },
            "musicName" => m.edit = Some(Edit::new(2, m.template.clone())),
            "musicSave" if !m.template.is_empty() => {
                if m.items
                    .iter()
                    .any(|v| s(v).eq_ignore_ascii_case(&m.template))
                    && !m.armed(key)
                {
                    m.status = "Confirm replacing this groove template.".into();
                    return V::Null;
                }
                return op(
                    "grooves.upsert",
                    json!({"name":m.template,"notesPerBeat":m.grid,"latenessProportions":m.offsets}),
                );
            }
            "musicNewTrack" if row["id"].is_string() => {
                return op("tracks.createFromPreset", json!({"presetId":row["id"]}));
            }
            "musicReplace" if self.track >= 0 && row["id"].is_string() => {
                let preset = row["id"].clone();
                if m.armed(key) {
                    return op(
                        "tracks.applyPreset",
                        json!({"trackId":self.track,"presetId":preset}),
                    );
                }
                m.status = "Confirm replacing the selected track's device chain.".into();
            }
            _ => {}
        }
        V::Null
    }
    pub(super) fn groove_offset(&mut self, i: usize, dy: f64, reset: bool) {
        if let Some(v) = self.music.offsets.get_mut(i) {
            *v = if reset {
                0.
            } else {
                (*v - dy / 125.).clamp(-1., 1.)
            };
            self.music.confirm.clear();
        }
    }
}

impl Workspace {
    pub(super) fn draw_music(&self, b: &mut PageMarkup) {
        b.controls.clear();
        let m = &self.music;
        let w = (self.w - 62).min(880);
        let h = (self.h - 54).min(570);
        let (x, y) = ((self.w - w) / 2, (self.h - h) / 2);
        let right = x + w;
        let bottom = y + h;
        b.add(
            "musicOutside",
            "",
            (0, 0, self.w, self.h),
            "",
            "background:#040911ce",
        );
        b.add(
            "musicBody",
            "sheet",
            (x - 14, y - 5, w + 28, h + 10),
            "",
            "",
        );
        for (i, label) in ["Chords", "Grooves", "Track presets"].iter().enumerate() {
            b.add(
                &format!("musicTab{i}"),
                if m.tab == i { "tab on" } else { "tab" },
                (x + i as i32 * 126, y + 7, 120, 32),
                label,
                "",
            );
        }
        b.button("musicClose", (right - 82, y + 7, 82, 32), "Close", false);
        let row = m.items.get(m.at).unwrap_or(&V::Null);
        let mut top = y + 99;
        let mut limit = bottom - 88;
        let info = if !m.status.is_empty() {
            m.status.clone()
        } else {
            match m.tab{
            0 if m.draft=>"Draft    /    Applying replaces the entire chord track.".into(),
            0=>"Detect previews the selected MIDI clip. Send copies the source clip to an empty range.".into(),
            1 if m.custom=>"Drag slot offsets vertically. Double-click to reset. Values are fractions of a grid slot.".into(),
            1=>format!("Selected clip    /    {}",s(&self.clip()["name"])),
            _=>format!("Selected track    /    {}",s(&self.track()["name"])),
        }
        };
        b.text("muted", (x, bottom - 36, w, 29), &info);
        if m.tab == 0 {
            b.button("musicAdd", (x, y + 53, 105, 29), "+ Chord", false);
            b.button(
                "musicOctave",
                (x + 111, y + 53, 99, 29),
                &format!("Octave {}", m.octave),
                false,
            );
            b.button(
                "musicWindow",
                (x + 216, y + 53, 116, 29),
                &format!("{} beats", m.window),
                false,
            );
            if self.clip()["type"] == "midi" {
                b.button("musicDetect", (x + 338, y + 53, 98, 29), "Detect", false);
            }
            if m.items.is_empty() && !m.draft {
                b.button(
                    "musicCreate",
                    (right - 134, y + 53, 134, 29),
                    "Create track",
                    false,
                );
            }
            if !row.is_null() {
                let unit = (w + 6) / 5;
                for (i, (name, label)) in [
                    ("musicRoot", format!("Root  {}", s(&row["root"]))),
                    ("musicQuality", format!("Type  {}", s(&row["quality"]))),
                    (
                        "musicField0",
                        format!(
                            "At  {}",
                            m.field(0, &n(&row["startBeat"]).to_string(), unit - 37)
                        ),
                    ),
                    (
                        "musicField1",
                        format!(
                            "Beats  {}",
                            m.field(1, &n(&row["lengthBeats"]).to_string(), unit - 53)
                        ),
                    ),
                    ("musicDelete", "Remove".into()),
                ]
                .iter()
                .enumerate()
                {
                    b.button(
                        name,
                        (x + unit * i as i32, limit - 38, unit - 6, 30),
                        label,
                        false,
                    );
                }
                limit -= 43;
            }
            if m.draft {
                b.button(
                    "musicApply",
                    (right - 184, bottom - 77, 184, 32),
                    if m.confirm == "musicApply" {
                        "Confirm replace"
                    } else {
                        "Apply progression"
                    },
                    true,
                );
            } else if row["clipId"].is_number() {
                let targets = self.musical_targets();
                if let Some(t) = targets.get(m.target) {
                    let target = find(&self.model["tracks"], *t);
                    b.button(
                        "musicTarget",
                        (x, bottom - 77, w - 168, 32),
                        &format!("Destination    /    {}", s(&target["name"])),
                        false,
                    );
                    b.button(
                        "musicSend",
                        (right - 160, bottom - 77, 160, 32),
                        "Send chord clip",
                        true,
                    );
                }
            }
        } else if m.tab == 1 {
            b.button(
                "musicCustom",
                (x, y + 53, 125, 29),
                if m.custom {
                    "Back to list"
                } else {
                    "+ Template"
                },
                false,
            );
            if m.custom {
                b.button(
                    "musicGrid",
                    (x + 132, y + 53, 122, 29),
                    &format!("{} per beat", m.grid),
                    false,
                );
                b.item(
                    "musicName",
                    (x + 262, y + 53, w - 262, 29),
                    &m.field(
                        2,
                        if m.template.is_empty() {
                            "Template name"
                        } else {
                            &m.template
                        },
                        w - 292,
                    ),
                );
                let mid = (top + limit) / 2;
                for (i, value) in m.offsets.iter().enumerate() {
                    let px = x + w * i as i32 / 16;
                    let width = w / 16 - 3;
                    b.add(
                        &format!("musicOffset{i}"),
                        if i % m.grid == 0 { "sel" } else { "item" },
                        (px, top, width, limit - top),
                        "",
                        "",
                    );
                    b.add(
                        "",
                        "nohit",
                        (
                            px + 2,
                            mid - (value * (mid - top - 20) as f64).round() as i32,
                            width - 4,
                            4,
                        ),
                        "",
                        "background:#74e8ce",
                    );
                    b.text(
                        "muted",
                        (px + 3, top, width - 4, 22),
                        &format!("{:.0}", value * 100.),
                    );
                }
                b.button(
                    "musicSave",
                    (right - 167, bottom - 77, 167, 32),
                    if m.confirm == "musicSave" {
                        "Confirm replace"
                    } else {
                        "Save template"
                    },
                    true,
                );
                return;
            }
            if self.clip >= 0 {
                b.button(
                    "musicClear",
                    (x, bottom - 77, 120, 32),
                    "Clear groove",
                    false,
                );
                if row.is_string() {
                    b.button(
                        "musicUse",
                        (right - 152, bottom - 77, 152, 32),
                        "Apply to clip",
                        true,
                    );
                }
            }
        } else {
            top = y + 58;
            if row.is_object() {
                if self.track >= 0 {
                    b.button(
                        "musicReplace",
                        (x, bottom - 77, 172, 32),
                        if m.confirm == "musicReplace" {
                            "Confirm replace"
                        } else {
                            "Replace chain"
                        },
                        false,
                    );
                }
                b.button(
                    "musicNewTrack",
                    (right - 164, bottom - 77, 164, 32),
                    "Create new track",
                    true,
                );
            }
        }
        if m.items.is_empty() {
            b.text(
                "muted",
                (x, top, w, 30),
                [
                    "Add chords or detect them from the selected clip.",
                    "No templates saved.",
                    "No track presets saved.",
                ][m.tab],
            );
        }
        for (i, v) in m.items.iter().enumerate().skip(m.first) {
            if top + 32 > limit {
                break;
            }
            let label = match m.tab {
                0 => {
                    let name = if v["root"].is_string() {
                        format!("{} {}", s(&v["root"]), s(&v["quality"]))
                    } else {
                        s(&v["name"]).into()
                    };
                    format!(
                        "{:02}     {name}       /       beat {:.2}       /       {:.2} beats",
                        i + 1,
                        n(&v["startBeat"]),
                        n(&v["lengthBeats"])
                    )
                }
                1 => s(v).into(),
                _ => format!("{}    /    {}", s(&v["category"]), s(&v["name"])),
            };
            b.add(
                &format!("musicRow{i}"),
                if m.at == i { "lit" } else { "item" },
                (x, top, w, 31),
                &label,
                "justify-content:flex-start;padding-left:13px",
            );
            top += 35;
        }
    }
}
