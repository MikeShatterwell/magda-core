// SPDX-License-Identifier: GPL-3.0-or-later
use super::*;
use project::Edit;
use std::collections::BTreeMap;
use view::PageMarkup;

const SECTIONS: &[&str] = &[
    "General", "Editing", "Engine", "Projects", "Credits", "Browser", "Files", "Panels",
];
const ADVANCED: &[&str] = &[
    "Models",
    "Library",
    "Sync",
    "Services",
    "OSC",
    "Playback",
    "Appearance",
];
const IO: &[&str] = &["Audio", "Inputs", "Outputs", "MIDI in", "MIDI out"];
const ROW: i32 = 41;
type Field = (&'static str, &'static str, i64, i64, i64);
const FIELDS: &[&[Field]] = &[
    &[
        ("AutoSaveEnabled", "Autosave", 0, 0, 0),
        (
            "AutoSaveIntervalSeconds",
            "Interval in seconds",
            10,
            300,
            10,
        ),
        ("FollowPlayhead", "Follow playhead", 0, 0, 0),
        (
            "StopUpdatesPlayhead",
            "Move playhead when stopping",
            0,
            0,
            0,
        ),
        ("DefaultZoomViewBars", "Initial view in bars", 4, 128, 1),
        ("ZoomInSensitivity", "Zoom in sensitivity", 5, 100, 1),
        ("ZoomOutSensitivity", "Zoom out sensitivity", 5, 100, 1),
        ("AutoCheckUpdates", "Check for updates", 0, 0, 0),
    ],
    &[
        ("AutoCrossfadeByDefault", "Automatic crossfades", 0, 0, 0),
        ("AssumeProjectTempo", "Assume project tempo", 0, 0, 0),
        (
            "ClipOverlapPlaysBoth",
            "Play overlapping clips together",
            0,
            0,
            0,
        ),
        (
            "DuplicateLoopGrows",
            "Extend loop when duplicating",
            0,
            0,
            0,
        ),
        ("ConfirmTrackDelete", "Confirm track deletion", 0, 0, 0),
        (
            "AutoMonitorSelectedTrack",
            "Monitor selected track",
            0,
            0,
            0,
        ),
        (
            "PostFxPostFaderByDefault",
            "Post-fader effects by default",
            0,
            0,
            0,
        ),
        ("ChordPreviewOnByDefault", "Preview chords", 0, 0, 0),
        (
            "SeparatorAfterChordTrack",
            "Separator after chord track",
            0,
            0,
            0,
        ),
    ],
    &[
        ("CaptureEnabled", "Capture recent audio", 0, 0, 0),
        ("CaptureSeconds", "Capture buffer in seconds", 10, 14400, 10),
        ("CaptureBars", "Capture length in bars", 1, 64, 1),
        ("RenderAheadMs", "Render ahead in milliseconds", 0, 100, 1),
        (
            "UnloadPluginsOnFreeze",
            "Unload plug-ins on freeze",
            0,
            0,
            0,
        ),
        (
            "OpenPluginWindowOnDrop",
            "Open editor when adding plug-ins",
            0,
            0,
            0,
        ),
        ("ScanPluginsOnStartup", "Scan plug-ins at startup", 0, 0, 0),
    ],
    &[
        (
            "DefaultTimelineLengthBars",
            "Timeline length in bars",
            16,
            4096,
            16,
        ),
        ("RenderSampleRate", "Sample rate in Hz", 44100, 192000, 1),
        ("RenderBitDepth", "Render depth", 16, 32, 8),
        ("BounceBitDepth", "Bounce depth", 16, 32, 8),
    ],
    &[
        ("artist", "Artist", 0, 0, -1),
        ("composer", "Composer", 0, 0, -1),
        ("songwriter", "Songwriter", 0, 0, -1),
        ("producer", "Producer", 0, 0, -1),
        ("arranger", "Arranger", 0, 0, -1),
        ("genre", "Genre", 0, 0, -1),
        ("copyright", "Copyright", 0, 0, -1),
        ("website", "Website", 0, 0, -1),
    ],
    &[
        ("BrowserDefaultDirectory", "Default folder", 0, 0, -1),
        ("BrowserAutoPreview", "Preview automatically", 0, 0, 0),
        ("BrowserTreeView", "Folder tree", 0, 0, 0),
        ("BrowserFilterAudio", "Audio files", 0, 0, 0),
        ("BrowserFilterMidi", "MIDI files", 0, 0, 0),
        ("BrowserFilterPreset", "Presets", 0, 0, 0),
    ],
    &[
        ("RenderFolder", "Render folder", 0, 0, -1),
        ("RenderFilePattern", "Render file pattern", 0, 0, -1),
        ("BounceFilePattern", "Bounce file pattern", 0, 0, -1),
        ("CaptureDir", "Capture folder", 0, 0, -1),
        ("ExternalAudioEditorPath", "External audio editor", 0, 0, -1),
    ],
    &[
        ("ShowLeftPanel", "Track headers", 0, 0, 0),
        ("ShowRightPanel", "Inspector", 0, 0, 0),
        ("ShowBottomPanel", "Lower editor", 0, 0, 0),
        ("ShowInfoLine", "Information bar", 0, 0, 0),
        ("ShowTooltips", "Tooltips", 0, 0, 0),
        ("FlStyleNoteEditing", "Pencil note editing", 0, 0, 0),
        ("MixerShowFxChain", "Show mixer effects", 0, 0, 0),
        ("ScrollbarOnLeft", "Left scrollbar", 0, 0, 0),
        (
            "MainViewScrollbarsAutoHide",
            "Hide inactive scrollbars",
            0,
            0,
            0,
        ),
    ],
    &[
        ("LocalModelPath", "Model file", 0, 0, -1),
        ("LoadModelOnStartup", "Load at startup", 0, 0, 0),
        ("LocalLlamaPort", "Local inference port", 1, 65535, 1),
        ("LocalLlamaGpuLayers", "GPU layers (-1 auto)", -1, 1000, 1),
        ("LocalLlamaContextSize", "Context size", 128, 1048576, 128),
        ("LocalServerModel", "Server model", 0, 0, -1),
        ("AgentToolLoopEnabled", "Enable agent tool loop", 0, 0, 0),
    ],
    &[
        (
            "CustomPluginPaths",
            "Plug-in folders (use | between paths)",
            0,
            0,
            -1,
        ),
        ("MediaDbDir", "Media index folder", 0, 0, -1),
        ("SampleTaggerModelsDir", "Sample tagger models", 0, 0, -1),
        (
            "LoadSampleTaggerOnStartup",
            "Load sample tagger at startup",
            0,
            0,
            0,
        ),
        ("CommandModelModelsDir", "Command models", 0, 0, -1),
        ("SpeechModelDir", "Speech model folder", 0, 0, -1),
    ],
    &[
        ("AbletonLinkEnabled", "Ableton Link", 0, 0, 0),
        ("AbletonLinkStartStopSync", "Share start and stop", 0, 0, 0),
        (
            "AbletonLinkLatencyOffsetMs",
            "Latency offset in ms",
            -500,
            500,
            1,
        ),
        ("MidiClockInput", "Follow MIDI device", 0, 0, -1),
        (
            "MidiClockOutputs",
            "Send clock to (separate with |)",
            0,
            0,
            -1,
        ),
    ],
    &[
        ("RemoteApiWebSocketEnabled", "WebSocket listener", 0, 0, 0),
        ("RemoteApiPort", "WebSocket port (0 auto)", 0, 65535, 1),
        ("RemoteApiMcpEnabled", "MCP listener", 0, 0, 0),
        ("RemoteApiMcpPort", "MCP port (0 auto)", 0, 65535, 1),
    ],
    &[
        ("OscEnabled", "OSC control surfaces", 0, 0, 0),
        ("OscReceivePort", "Receive port", 1, 65535, 1),
        ("OscFeedbackPort", "Feedback port", 1, 65535, 1),
    ],
    &[
        (
            "PreviewOutputChannel",
            "Preview channel offset (stereo)",
            0,
            254,
            2,
        ),
        (
            "PersistMixerAnalysis",
            "Keep mixer analysis devices",
            0,
            0,
            0,
        ),
        (
            "SkipFourOscConversionPrompt",
            "Skip engine conversion prompt",
            0,
            0,
            0,
        ),
    ],
    &[
        ("Theme", "Theme", 0, 0, -2),
        ("FontPercent", "Text size (%)", 80, 150, 5),
        ("DensityPercent", "Device spacing (%)", 60, 140, 5),
        ("FullTrackColour", "Tint track headers", 0, 0, 0),
        ("CycleClipColour", "Cycle new clip colours", 0, 0, 0),
    ],
];
const AUDIO: [(&str, &str); 5] = [
    ("backend", "Driver"),
    ("output", "Output interface"),
    ("input", "Input interface"),
    ("rate", "Sample rate in Hz"),
    ("buffer", "Buffer in samples"),
];
const CHANNELS: [&str; 5] = ["", "ins", "outs", "midiIn", "midiOut"];
pub(super) fn request(mode: &str) -> V {
    op("workspace.preferences", json!({"mode":mode}))
}
#[derive(Default)]
pub(super) struct Preferences {
    mode: String,
    pub themes: V,
    palette: bool,
    swatch: usize,
    apply_palette: bool,
    has_project: bool,
    file_status: String,
    values: V,
    patch: BTreeMap<String, V>,
    section: usize,
    offset: usize,
    edit: Option<Edit>,
    error: String,
    filter: String,
    record: Option<usize>,
    picker: Option<usize>,
    confirm: bool,
}
impl Preferences {
    fn value(&self, key: &str) -> &V {
        self.patch.get(key).unwrap_or(&self.values[key])
    }
    fn set(&mut self, key: &str, v: V) {
        self.confirm = false;
        if key == "AbletonLinkEnabled" && yes(&v) && !s(self.value("MidiClockInput")).is_empty() {
            self.set("MidiClockInput", json!(""));
        } else if key == "MidiClockInput"
            && !s(&v).is_empty()
            && yes(self.value("AbletonLinkEnabled"))
        {
            self.set("AbletonLinkEnabled", json!(false));
        }
        if v == self.values[key] {
            self.patch.remove(key);
        } else {
            self.patch.insert(key.to_string(), v);
        }
    }
    pub(super) fn theme_choices(&mut self, mut data: V) {
        self.themes = data["options"].take();
        self.file_status = s(&data["status"]).into();
        let selected = s(&data["selected"]);
        if !selected.is_empty() && self.themes[selected].is_string() {
            self.set("Theme", json!(selected));
            self.file_status = "Imported. Apply to use this theme.".into();
        }
    }
    fn commit(&mut self) -> bool {
        if let Some(edit) = self.edit.take() {
            if self.palette {
                let mut colours = self.value("TrackPalette").clone();
                let text = edit.text.trim();
                let normalized = if edit.index == 0 {
                    let hex = text.strip_prefix('#').unwrap_or(text);
                    if hex.len() != 6 || !hex.bytes().all(|b| b.is_ascii_hexdigit()) {
                        self.error = "Use six hex digits, such as 56BFA8.".into();
                        self.edit = Some(edit);
                        return false;
                    }
                    hex.to_ascii_uppercase()
                } else {
                    if text.chars().count() > 128 {
                        self.error = "Use a shorter colour name.".into();
                        self.edit = Some(edit);
                        return false;
                    }
                    text.into()
                };
                if let Some(row) = colours.get_mut(self.swatch) {
                    row[edit.index] = json!(normalized);
                    self.set("TrackPalette", colours);
                }
                self.error.clear();
                return true;
            }
            let (key, _, min, max, step) = FIELDS[self.section][edit.index];
            let text = edit.text.trim();
            if step < 0 {
                self.set(key, json!(text));
            } else if let Ok(v) = text.parse::<i64>()
                && (min..=max).contains(&v)
                && (step != 16 || v % 16 == 0)
                && (key != "PreviewOutputChannel" || v % 2 == 0)
                && (key != "RenderSampleRate" || [44100, 48000, 88200, 96000, 192000].contains(&v))
                && (!key.ends_with("BitDepth") || [16, 24, 32].contains(&v))
            {
                self.set(key, json!(v));
            } else {
                self.error = match key {
                    "RenderSampleRate" => "Choose 44100, 48000, 88200, 96000 or 192000 Hz.".into(),
                    "RenderBitDepth" | "BounceBitDepth" => "Choose 16, 24 or 32 bits.".into(),
                    _ => format!("Enter a value from {min} to {max} in steps of {step}."),
                };
                self.edit = Some(edit);
                return false;
            }
        }
        self.error.clear();
        true
    }
    fn visible(&self) -> Vec<usize> {
        if self.mode == "keys" {
            let q = self.filter.to_lowercase();
            return rows(&self.values)
                .iter()
                .enumerate()
                .filter(|(_, v)| {
                    format!("{} {} {}", s(&v["name"]), s(&v["group"]), v["keys"])
                        .to_lowercase()
                        .contains(&q)
                })
                .map(|(i, _)| i)
                .collect();
        }
        if self.mode == "hardware" {
            if let Some(i) = self.picker {
                return (0..rows(&self.values[AUDIO[i].0]["options"]).len()).collect();
            }
            if self.section == 0 {
                return (0..6)
                    .filter(|&i| {
                        if i == 5 {
                            yes(&self.values["driverPanel"])
                        } else {
                            self.values[AUDIO[i].0].is_object()
                        }
                    })
                    .collect();
            }
            return (0..rows(&self.values[CHANNELS[self.section]]).len()).collect();
        }
        (0..FIELDS[self.section].len()).collect()
    }
    fn capacity(h: i32) -> usize {
        ((h.min(650) - 180) / ROW).max(1) as usize
    }
    fn scroll(&mut self, h: i32, amount: isize) {
        self.offset = self
            .offset
            .saturating_add_signed(amount)
            .min(self.visible().len().saturating_sub(Self::capacity(h)));
    }
    fn activate(&mut self, what: &str, k: usize, h: i32) -> V {
        if !self.commit() {
            return V::Null;
        }
        self.record = None;
        match what {
            "prefPalette" => {
                self.palette = !self.palette;
                self.file_status.clear();
                self.swatch = self
                    .swatch
                    .min(rows(self.value("TrackPalette")).len().saturating_sub(1));
            }
            "prefThemeFile" => {
                return op(
                    "workspace.themeFile",
                    json!({"import": k == 0,"base": self.value("Theme")}),
                );
            }
            "prefSwatch" => {
                let mut colours = rows(self.value("TrackPalette")).to_vec();
                if k == colours.len() && k < 16 {
                    colours.push(json!(["66D9BA", format!("Colour {}", k + 1)]));
                    self.set("TrackPalette", json!(colours));
                }
                if k < colours.len() {
                    self.swatch = k;
                }
            }
            "prefColour" => {
                if let Some(row) = rows(self.value("TrackPalette")).get(self.swatch) {
                    self.edit = Some(Edit::new(k, s(&row[k]).into()));
                }
            }
            "prefDropColour" => {
                let mut colours = rows(self.value("TrackPalette")).to_vec();
                if self.swatch < colours.len() {
                    colours.remove(self.swatch);
                    self.swatch = self.swatch.min(colours.len().saturating_sub(1));
                    self.set("TrackPalette", json!(colours));
                }
            }
            "prefUsePalette" => self.apply_palette = !self.apply_palette,
            "prefMore" => {
                self.section = if self.section < SECTIONS.len() {
                    SECTIONS.len()
                } else {
                    0
                };
                self.offset = 0;
                self.confirm = false;
            }
            "prefTab" => {
                self.section = k;
                self.picker = None;
                self.offset = 0;
            }
            "prefPage" => self.scroll(h, if k == 0 { -1 } else { 1 } * Self::capacity(h) as isize),
            "prefSave" => {
                if yes(self.value("RemoteApiWebSocketEnabled"))
                    && yes(self.value("RemoteApiMcpEnabled"))
                    && id(self.value("RemoteApiPort")) > 0
                    && self.value("RemoteApiPort") == self.value("RemoteApiMcpPort")
                {
                    self.error = "Assign different ports or use 0 for automatic.".into();
                    self.section = 11;
                    self.offset = 0;
                    return V::Null;
                }
                if !self.confirm
                    && [
                        "OscEnabled",
                        "AgentToolLoopEnabled",
                        "RemoteApiWebSocketEnabled",
                        "RemoteApiMcpEnabled",
                        "AbletonLinkEnabled",
                        "LoadModelOnStartup",
                        "LoadSampleTaggerOnStartup",
                    ]
                    .iter()
                    .any(|k| self.patch.get(*k) == Some(&V::Bool(true)))
                {
                    self.confirm = true;
                    return V::Null;
                }
                let mut patch = self.patch.clone();
                if self.apply_palette {
                    patch.insert("TrackPalette".into(), self.value("TrackPalette").clone());
                }
                return op(
                    "workspace.preferences",
                    json!({"mode":"general","patch":patch,"applyPalette":self.apply_palette}),
                );
            }
            "prefClear" => {
                self.filter.clear();
                self.offset = 0;
            }
            "prefAdd" => self.record = Some(k),
            "prefRemove" => {
                let row = &self.values[k / 100];
                return op(
                    "workspace.preferences",
                    json!({"mode":"keys","command":row["id"],"remove":true,"index":k%100,"binding":row["keys"][k%100]}),
                );
            }
            "prefRefresh" => return request("hardware"),
            "prefBack" => {
                self.picker = None;
                self.offset = 0;
            }
            "prefDriver" => {
                return op(
                    "workspace.preferences",
                    json!({"mode":"hardware","field":"driverPanel"}),
                );
            }
            "prefPick" => {
                self.picker = Some(k);
                self.offset = 0;
            }
            "prefOption" => {
                let field = AUDIO[self.picker.take().unwrap()].0;
                let item = &self.values[field];
                self.offset = 0;
                return op(
                    "workspace.preferences",
                    json!({"mode":"hardware","field":field,"value":item["options"][k],"before":item["value"]}),
                );
            }
            "prefChannel" => {
                let field = CHANNELS[self.section];
                let item = &self.values[field][k];
                return op(
                    "workspace.preferences",
                    json!({"mode":"hardware","field":field,"value":item["id"],"name":item["name"],"before":item["enabled"]}),
                );
            }
            "prefValue" | "prefMinus" | "prefPlus" => {
                let (key, _, min, max, step) = FIELDS[self.section][k];
                let value = self.value(key);
                if key == "Theme" {
                    if let Some(options) = self.themes.as_object()
                        && !options.is_empty()
                    {
                        let index = options.keys().position(|id| id == s(value)).unwrap_or(0);
                        let jump = if what == "prefMinus" {
                            options.len() - 1
                        } else {
                            1
                        };
                        let theme = options
                            .keys()
                            .nth((index + jump) % options.len())
                            .unwrap()
                            .clone();
                        self.set(key, json!(theme));
                    }
                    return V::Null;
                }
                if step == 0 {
                    self.set(key, json!(!yes(value)));
                } else if what == "prefValue" {
                    self.edit = Some(Edit::new(
                        k,
                        if step < 0 {
                            s(value).to_owned()
                        } else {
                            n(value).to_string()
                        },
                    ));
                } else {
                    let v = n(value) as i64;
                    let next = if key == "RenderSampleRate" {
                        let rates = [44100, 48000, 88200, 96000, 192000];
                        if what == "prefPlus" {
                            rates.into_iter().find(|r| *r > v).unwrap_or(max)
                        } else {
                            rates.into_iter().rev().find(|r| *r < v).unwrap_or(min)
                        }
                    } else {
                        (v + if what == "prefPlus" { step } else { -step }).clamp(min, max)
                    };
                    self.set(key, json!(next));
                }
            }
            _ => {}
        }
        V::Null
    }
    pub(super) fn draw(&self, b: &mut PageMarkup, width: i32, height: i32) {
        let w = (width - 32).min(880);
        let h = (height - 28).min(622);
        let (x, y) = ((width - w) / 2, (height - h) / 2);
        let (l, r) = (x + 22, x + w - 22);
        let keys = self.mode == "keys";
        let io = self.mode == "hardware";
        let title = if keys {
            "Keyboard shortcuts"
        } else if io {
            "Audio and MIDI"
        } else {
            "Preferences"
        };
        b.add(
            "prefsShade",
            "",
            (0, 0, width, height),
            "",
            "background:#060a11c9",
        );
        b.add("prefsPanel", "sheet", (x, y, w, h), "", "");
        if self.palette {
            let top = y + 58;
            let bottom = y + h - 49;
            let span = r - l;
            let colours = rows(self.value("TrackPalette"));
            b.text("sheetTitle", (l, y + 10, span - 290, 36), "Track colours");
            b.button(
                "prefThemeFile0",
                (r - 281, y + 12, 126, 30),
                "Import theme",
                false,
            );
            b.button(
                "prefThemeFile1",
                (r - 148, y + 12, 148, 30),
                "Save template",
                false,
            );
            let cell = span / 8;
            for i in 0..=colours.len().min(15) {
                let bounds = (
                    l + i as i32 % 8 * cell,
                    top + i as i32 / 8 * 42,
                    cell - 5,
                    36,
                );
                if let Some(row) = colours.get(i) {
                    let rgb = u32::from_str_radix(s(&row[0]), 16).unwrap_or(0) & 0xffffff;
                    let bright =
                        (rgb >> 16) * 299 + (rgb >> 8 & 255) * 587 + (rgb & 255) * 114 > 136000;
                    let ink = if bright { "#091524" } else { "#ffffff" };
                    let border = if self.swatch == i { 3 } else { 0 };
                    b.add(&format!("prefSwatch{i}"),"control",bounds,&format!("{:02}",i+1),
                        &format!("background:#{rgb:06x};color:{ink};border:{border}px solid {ink};border-radius:6px"));
                } else {
                    b.button(&format!("prefSwatch{i}"), bounds, "+", false);
                }
            }
            if let Some(row) = colours.get(self.swatch) {
                for (i, (left, ww)) in [(l, 114), (l + 122, span - 218)].into_iter().enumerate() {
                    let edit = self.edit.as_ref().filter(|e| e.index == i);
                    let text = edit
                        .map(|e| e.preview(ww - 18))
                        .unwrap_or_else(|| s(&row[i]).to_owned());
                    b.add(
                        &format!("prefColour{i}"),
                        if edit.is_some() { "entryFocus" } else { "item" },
                        (left, top + 90, ww, 34),
                        &text,
                        "",
                    );
                }
                b.button(
                    "prefDropColour",
                    (r - 90, top + 90, 90, 34),
                    "Remove",
                    false,
                );
            } else {
                b.text(
                    "muted",
                    (l, top + 90, span, 34),
                    "Using built-in colours. Press + for a custom palette.",
                );
            }
            if self.has_project {
                b.button(
                    "prefUsePalette",
                    (l, top + 136, span, 32),
                    if self.apply_palette {
                        "Use for new projects and this project"
                    } else {
                        "Use for new projects only"
                    },
                    self.apply_palette,
                );
            }
            b.text(
                if self.error.is_empty() {
                    "muted"
                } else {
                    "formError"
                },
                (l, top + 176, span, 30),
                if !self.error.is_empty() {
                    &self.error
                } else if !self.file_status.is_empty() {
                    &self.file_status
                } else {
                    "Select a colour to edit its hex value and name."
                },
            );
            b.button("prefClose", (l, bottom, 96, 32), "Cancel", false);
            b.button(
                "prefPalette",
                (r - 152, bottom, 152, 32),
                "Back to settings",
                true,
            );
            return;
        }
        b.text(
            "sheetTitle",
            (l, y + 10, if keys || io { w - 60 } else { w - 467 }, 38),
            title,
        );
        if io {
            b.button("ctlOpen", (r - 226, y + 14, 120, 28), "Controllers", false);
        }
        if !keys && !io {
            b.button("modelOpen", (r - 422, y + 14, 91, 28), "Downloads", false);
            b.button(
                "prefMore",
                (r - 325, y + 14, 91, 28),
                if self.section < SECTIONS.len() {
                    "Advanced"
                } else {
                    "Basic"
                },
                false,
            );
            b.button("providerOpen", (r - 228, y + 14, 87, 28), "API keys", false);
            b.button(
                "clientOpen",
                (r - 135, y + 14, 135, 28),
                "Remote clients",
                false,
            );
        }
        if keys {
            b.item(
                "prefClear",
                (l, y + 54, w - 44, 32),
                if self.filter.is_empty() {
                    "Type to filter commands or shortcuts"
                } else {
                    &self.filter
                },
            );
        } else {
            let advanced = !io && self.section >= SECTIONS.len();
            let tabs = if io {
                IO
            } else if advanced {
                ADVANCED
            } else {
                SECTIONS
            };
            let tw = (w - 40) / tabs.len() as i32;
            for (j, t) in tabs.iter().enumerate() {
                let i = j + if advanced { SECTIONS.len() } else { 0 };
                b.add(
                    &format!("prefTab{i}"),
                    if i == self.section { "tab on" } else { "tab" },
                    (l + j as i32 * tw, y + 54, tw - 4, 32),
                    if *t == "Appearance" && tw < 94 {
                        "Look"
                    } else {
                        t
                    },
                    "",
                );
            }
        }
        if io {
            b.button("prefRefresh", (r - 96, y + 14, 96, 28), "Refresh", false);
        }
        let visible = self.visible();
        let cap = Self::capacity(height);
        let offset = self.offset.min(visible.len().saturating_sub(cap));
        if visible.is_empty() {
            b.text("muted", (l, y + 100, w - 44, 34), "No matching entries.");
        }
        for (row, &i) in visible.iter().skip(offset).take(cap).enumerate() {
            let top = y + 100 + row as i32 * ROW;
            let middle = x + w * 47 / 100;
            if keys {
                let item = &self.values[i];
                b.text("title", (l, top, middle - l - 6, 19), s(&item["name"]));
                b.text(
                    "muted",
                    (l, top + 18, middle - l - 6, 15),
                    s(&item["group"]),
                );
                let bindings = rows(&item["keys"]);
                let size = (r - middle - 87) / bindings.len().max(1) as i32;
                for (j, key) in bindings.iter().enumerate() {
                    b.button(
                        &format!("prefRemove{}", i * 100 + j),
                        (middle + j as i32 * size, top, size - 4, 32),
                        &format!("{}  x", s(key)),
                        false,
                    );
                }
                let on = self.record == Some(i);
                b.button(
                    &format!("prefAdd{i}"),
                    (r - 84, top, 84, 32),
                    if on { "Press key" } else { "+ Bind" },
                    on,
                );
            } else if io {
                if let Some(pick) = self.picker {
                    let field = &self.values[AUDIO[pick].0];
                    let v = &field["options"][i];
                    b.button(
                        &format!("prefOption{i}"),
                        (l, top, w - 44, 33),
                        s(v),
                        v == &field["value"],
                    );
                } else if self.section > 0 {
                    let item = &self.values[CHANNELS[self.section]][i];
                    let on = yes(&item["enabled"]);
                    b.text("fieldLabel", (l, top, w - 170, 33), s(&item["name"]));
                    b.toggle(&format!("prefChannel{i}"), (r - 114, top, 114, 33), on);
                } else if i == 5 {
                    b.button(
                        "prefDriver",
                        (middle, top, r - middle, 33),
                        "Driver control panel",
                        false,
                    );
                } else {
                    let (key, label) = AUDIO[i];
                    b.text("fieldLabel", (l, top, middle - l, 33), label);
                    let text = s(&self.values[key]["value"]);
                    b.item(
                        &format!("prefPick{i}"),
                        (middle, top, r - middle, 33),
                        if text.is_empty() {
                            "Choose device"
                        } else {
                            text
                        },
                    );
                }
            } else {
                let (key, label, _, _, step) = FIELDS[self.section][i];
                let v = self.value(key);
                b.text(
                    if self.patch.contains_key(key) {
                        "changed"
                    } else {
                        "fieldLabel"
                    },
                    (l, top, middle - l - 6, 33),
                    label,
                );
                if key == "Theme" {
                    let label = s(&self.themes[s(v)]);
                    b.button(&format!("prefMinus{i}"), (middle, top, 36, 33), "<", false);
                    b.button(
                        &format!("prefValue{i}"),
                        (middle + 41, top, r - middle - 82, 33),
                        if label.is_empty() { s(v) } else { label },
                        false,
                    );
                    b.button(&format!("prefPlus{i}"), (r - 36, top, 36, 33), ">", false);
                } else if step == 0 {
                    b.toggle(&format!("prefValue{i}"), (r - 96, top, 96, 33), yes(v));
                } else {
                    // A number needs less room than a path or a name.
                    let middle = if step > 0 {
                        middle.max(r - 190)
                    } else {
                        middle
                    };
                    let pad = if step > 0 { 40 } else { 0 };
                    if step > 0 {
                        for (name, x, shape, label) in [
                            ("prefMinus", middle, icons::MINUS, "Less"),
                            ("prefPlus", r - 36, icons::PLUS, "More"),
                        ] {
                            b.icon(
                                &format!("{name}{i}"),
                                "control",
                                (x, top, 36, 33),
                                (shape, 12, "soft"),
                                label,
                            );
                        }
                    }
                    let edit = self.edit.as_ref().filter(|e| e.index == i);
                    let text = if let Some(e) = edit {
                        e.preview(r - middle - 2 * pad - 20)
                    } else if step > 0 {
                        n(v).to_string()
                    } else if s(v).is_empty() {
                        "Default".into()
                    } else {
                        s(v).into()
                    };
                    b.add(
                        &format!("prefValue{i}"),
                        if edit.is_some() { "entryFocus" } else { "item" },
                        (middle + pad, top, r - middle - 2 * pad, 33),
                        &text,
                        "",
                    );
                }
            }
        }
        let bottom = y + h - 49;
        let mut start = l;
        if visible.len() > cap {
            b.button("prefPage0", (l, bottom, 35, 32), "<", false);
            b.button("prefPage1", (l + 40, bottom, 35, 32), ">", false);
            start += 84;
        }
        if self.picker.is_some() {
            b.button("prefBack", (start, bottom, 77, 32), "Back", false);
            start += 87;
        }
        if !keys && !io && self.section == SECTIONS.len() + 1 {
            b.button("pluginOpen", (start, bottom, 89, 32), "Plug-ins", false);
            start += 96;
        }
        if !keys && !io && self.section == FIELDS.len() - 1 {
            b.button(
                "prefPalette",
                (start, bottom, 116, 32),
                "Palette / files",
                false,
            );
            start += 124;
        }
        let note = if !self.error.is_empty() {
            self.error.clone()
        } else if io {
            format!(
                "{}   /   {} dropouts    Changes apply immediately.",
                if yes(&self.values["online"]) {
                    "Online"
                } else {
                    "Offline"
                },
                id(&self.values["xruns"])
            )
        } else if keys {
            "Click a shortcut to remove it. Changes save immediately.".into()
        } else if self.confirm {
            "Confirm enabling the selected features.".into()
        } else if self.section == FIELDS.len() - 1 {
            "Apply to update the workspace.".into()
        } else if self.section >= SECTIONS.len() {
            format!(
                "{} changes   /   Restart MAGDA after Apply.",
                self.patch.len()
            )
        } else {
            match self.patch.len() {
                0 => "No changes yet".into(),
                1 => "1 change to apply".into(),
                k => format!("{k} changes to apply"),
            }
        };
        let live = keys || io;
        b.text(
            if self.error.is_empty() {
                "muted"
            } else {
                "formError"
            },
            (start, bottom, r - start - if live { 98 } else { 208 }, 32),
            &note,
        );
        b.button(
            "prefClose",
            (r - if live { 90 } else { 200 }, bottom, 90, 32),
            if live { "Done" } else { "Cancel" },
            false,
        );
        if !live {
            b.button(
                "prefSave",
                (r - 103, bottom, 103, 32),
                if self.confirm { "Confirm" } else { "Apply" },
                true,
            );
        }
    }
}

impl Workspace {
    pub(super) fn receive_prefs(&mut self, data: V) {
        self.rebuild = true;
        self.press = None;
        if yes(&data["saved"]) {
            self.prefs = None;
            self.status = "Preferences saved.".into();
            return;
        }
        let mode = s(&data["mode"]);
        let p = self.prefs.get_or_insert_with(Preferences::default);
        if p.mode != mode {
            *p = Preferences {
                mode: mode.into(),
                ..Default::default()
            };
        }
        if data["hasProject"].is_boolean() {
            p.has_project = yes(&data["hasProject"]);
        }
        if !data["values"].is_null() {
            p.values = data["values"].clone();
        }
        p.error = s(&data["error"]).into();
        p.record = None;
        p.scroll(self.h, 0);
    }
    pub(super) fn preference_action(&mut self, what: &str, i: usize) -> V {
        self.rebuild = true;
        if what == "prefClose" {
            self.prefs = None;
            return V::Null;
        }
        self.prefs.as_mut().unwrap().activate(what, i, self.h)
    }
    pub(super) fn preference_input(&mut self, e: &V) -> V {
        self.rebuild = true;
        let p = self.prefs.as_mut().unwrap();
        match s(&e["kind"]) {
            "wheel" => {
                if p.commit() {
                    p.scroll(self.h, if n(&e["dy"]) > 0. { -2 } else { 2 });
                }
            }
            "paste" => {
                if let Some(edit) = &mut p.edit {
                    edit.insert(&s(&e["text"]).replace(['\n', '\r'], ""));
                }
            }
            "key" => {
                let key = s(&e["key"]).to_lowercase();
                if key == "escape" {
                    self.press = None;
                    p.error.clear();
                    if p.edit.take().is_none()
                        && p.record.take().is_none()
                        && p.picker.take().is_none()
                    {
                        if p.palette {
                            p.palette = false;
                        } else {
                            self.prefs = None;
                        }
                    }
                } else if let Some(i) = p.record.take() {
                    return op(
                        "workspace.preferences",
                        json!({"mode":"keys","command":p.values[i]["id"],"binding":e["binding"]}),
                    );
                } else if key == "return" {
                    if p.edit.is_some() {
                        p.commit();
                    } else if p.palette {
                        p.palette = false;
                    } else if p.mode == "general" {
                        return p.activate("prefSave", 0, self.h);
                    }
                } else if let Some(edit) = &mut p.edit {
                    return edit.key(e, &key);
                } else if matches!(key.as_str(), "up" | "cursor up" | "down" | "cursor down") {
                    p.scroll(self.h, if key.ends_with("up") { -1 } else { 1 });
                } else if p.mode == "keys" {
                    if key == "backspace" {
                        p.filter.pop();
                    } else if !yes(&e["ctrl"]) {
                        p.filter
                            .extend(s(&e["text"]).chars().filter(|c| !c.is_control()));
                    }
                    p.offset = 0;
                }
            }
            _ => {}
        }
        V::Null
    }
}

impl Workspace {
    // The choice comes from MAGDA's resolved theme. Only numeric RGB values
    // cross into the stylesheet, including for user-supplied JSON themes.
    pub(super) fn workspace_style(&self) -> String {
        use std::fmt::Write;
        let prefs = &self.model["preferences"];
        let theme = s(&prefs["Theme"]);
        let palette = &self.model["appearance"];
        let mut css = String::new();
        if !matches!(theme, "" | "dark") && palette.is_object() {
            let rgb = |key: &str| format!("#{:06x}", id(&palette[key]) & 0xffffff);
            let (base, panel, surface, hover) =
                (rgb("base"), rgb("panel"), rgb("surface"), rgb("hover"));
            let (text, muted, button, line, accent) = (
                rgb("text"),
                rgb("muted"),
                rgb("button"),
                rgb("line"),
                rgb("accent"),
            );
            write!(
                css,
                "
            body,.odd{{background:{base};color:{text}}}
            .row,.bar,.sheet,.transport{{background:{panel};color:{text};border-color:{line}}}
            .item,.entry,.emptySlot{{background:{surface};color:{text};border-color:{line}}}
            .control,.switch,.cell{{background:{button};color:{text};border-color:{line}}}
            .control:hover,.switch:hover,.item:hover,.tab:hover{{background:{hover};color:{text}}}
            .tab,.muted,.cap,.fieldLabel,.tick{{color:{muted}}}
            .sheetTitle{{color:{text}}}
            .grid,.splitter{{background:{line}}}
            .adder{{color:{text}}}
            .toggle + .track{{background:{line}}}
            .toggle + .track.on{{background:#3fae98}}
            .beat{{opacity:0.5}}.step{{opacity:0.25}}
            .icon.ink{{color:{text}}}.icon.soft{{color:{muted}}}.icon.dim{{color:{line}}}
            .level{{background:{surface}}}
            .stepBeat{{color:{muted}}}.stepBeat.whole{{color:{text}}}
            .menuKey{{color:{muted}}}
            .brand,.changed{{color:{accent}}}
            .sel{{background:#1c3440;color:#edfff8}}
            .sel .muted,.module,.scale,.seq{{color:#dfebf9}}
            .tab.on{{color:#ffbc92}}
            #status{{color:{muted}}}
            .entryFocus{{color:#abfbe6}}
            .formError{{background:{panel};color:#dc4255}}"
            )
            .unwrap();
            let base = id(&palette["base"]);
            if ((base >> 16) & 255) * 3 + ((base >> 8) & 255) * 6 + (base & 255) > 1400 {
                css.push_str(".sel{background:#c7ece4;color:#132b2b}.row,.odd,.sel{border-bottom:1px solid #bacbd9}.tick{border-color:#9baaba}.title.agentInfo{color:#f3ebff}.muted.agentInfo{color:#d6c4f3}.agentFind{color:#f1e8ff}.formError{color:#962438}.icon.go{color:#12806b}.menuRow{color:#1c2a3a}.menuRow.warn{color:#b3243c}.menuRow:hover{background:#d5e1ec;color:#0d1a26}.masterBed{background:#dde5ee}.guide{background:#dbe4ec}.home{background:#d3f0ea}.barred{background:#c9d4df}.guide.mid{background:#c3d0dc}.point{background:#ffffff}.point:hover{background:#10202c}.beyond{background:#8fa3b866}.laneScale{color:#5a7087}.minor{color:#5a7087;border-color:#bacbd9}.octave{border-bottom:1px solid #8ea2b6}.moduleName{color:#afbed2}.knobName{color:#405974}.knobValue{color:#0a6b66}.knobCell:hover{background:#d5e1ec}");
            }
            if theme == "high-contrast" {
                css.push_str(".agentBadge,.agentFind,.youBadge,.control,.tab,.item,.switch{border:1px solid #bdcde2}.grid{background:#647991}.chosen{border:3px solid #ffffff}");
            }
        }
        let percent = prefs["FontPercent"].as_i64().unwrap_or(100).clamp(80, 150);
        if percent != 100 {
            let px = |base: i64| (base * percent + 50) / 100;
            write!(css,"body,.item,.entry,.entryFocus{{font-size:{}px}} .muted,.cap,.fieldLabel{{font-size:{}px}} .title,.module{{font-size:{}px}} .control,.tab,.switch,.hot,.lit{{font-size:{}px}}",px(13),px(11),px(14),px(12)).unwrap();
        }
        css
    }
}
