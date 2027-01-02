// SPDX-License-Identifier: GPL-3.0-or-later
use super::*;
use std::fmt::Write;
use timeline::RULER;
pub(super) const GRID: i32 = 128;
pub(super) const TRACK: i32 = 62;
/// The piano roll row height before Alt + wheel scales it.
pub(super) const KEY: i32 = 19;
pub(super) const LANE: i32 = 105;
pub(super) struct PageMarkup {
    /// Devices whose captured window this page wants.
    pub framed: Vec<usize>,
    pub html: String,
    offset: i32,
    pub previews: Vec<std::sync::Arc<ruin::image::Image>>,
    pub labels: Vec<(i64, i32, i32, i32)>,
    pub small: Vec<small::Spot>,
    pub targets: Vec<String>,
    pub controls: Vec<(String, String)>,
    pub dials: Vec<visuals::Dial>,
    /// Areas of whatever floats over the page.
    pub sheets: Vec<Bounds>,
}
type Bounds = (i32, i32, i32, i32);
struct Channel {
    fader: String,
    pan: String,
    entry: String,
    meter: i64,
    ink: String,
    volume: f64,
    balance: f64,
}
// Horizontal positions, either on screen or inside the scrolled time area.
pub(super) struct Span {
    shift: f64,
    pub zoom: f64,
    pub lo: i32,
    pub hi: i32,
}
impl Span {
    pub fn at(&self, beat: f64) -> f64 {
        beat * self.zoom + self.shift + 1e-6
    }
    pub fn beat(&self, x: f64) -> f64 {
        (x - self.shift) / self.zoom
    }
}
impl PageMarkup {
    pub(super) fn add(
        &mut self,
        name: &str,
        class: &str,
        (x, y, w, h): Bounds,
        label: &str,
        style: &str,
    ) {
        if w <= 0 || h <= 0 {
            return;
        }
        let y = y + self.offset;
        if class.split(' ').any(|c| c == "sheet")
            || matches!(name, "popup" | "modal" | "loadingToggle")
        {
            self.sheets.push((x, y, w, h));
        }
        let mut attr = String::new();
        if !name.is_empty() {
            attr = format!("id='{name}'");
            self.targets.push(name.into());
            if !label.is_empty()
                && !matches!(name, "status" | "counter" | "entry")
                && !matches!(class, "clip" | "note" | "clip chosen" | "note chosen")
            {
                self.controls.push((name.to_string(), label.to_string()));
            }
        }
        write!(self.html,"<div {attr} class='box {class}' style='left:{x}px;top:{y}px;width:{w}px;height:{h}px;{style}'>{}</div>",esc(label)).unwrap();
    }
    pub(super) fn disclosure(&mut self, x: i32, y: i32, open: bool, ink: &str) {
        // Draw the two strokes in Ruin so the shape survives font fallback.
        for side in [-1, 1] {
            let (cx, cy, angle) = if open {
                (x + 2 * side, y, -45 * side)
            } else {
                (x, y + 2 * side, -45 * side)
            };
            self.add(
                "",
                "nohit",
                (cx - 3, cy - 1, 6, 2),
                "",
                &format!("background:{ink};transform:rotate({angle}deg)"),
            );
        }
    }
    pub(super) fn rect(&mut self, class: &str, b: Bounds) {
        self.add("", class, b, "", "");
    }
    pub(super) fn text(&mut self, class: &str, b: Bounds, label: &str) {
        self.add("", class, b, label, "pointer-events:none");
    }
    pub(super) fn offset(&self) -> i32 {
        self.offset
    }
    /// A button drawn as an icon. `label` is its tooltip and spoken name.
    pub(super) fn icon(
        &mut self,
        name: &str,
        class: &str,
        area: Bounds,
        (shape, size, ink): (&str, i32, &str),
        label: &str,
    ) {
        self.add(name, class, area, "", "");
        self.controls.push((name.into(), label.into()));
        icons::draw(self, area, size, shape, ink);
    }
    /// Another tooltip and spoken name for the control added last.
    pub(super) fn hint(&mut self, name: &str, label: &str) {
        self.controls.pop_if(|c| c.0 == name);
        self.controls.push((name.into(), label.into()));
    }
    /// An on/off setting. The whole area takes the click.
    pub(super) fn toggle(&mut self, name: &str, (x, y, w, h): Bounds, on: bool) {
        self.add(name, "toggle", (x, y, w, h), "", "");
        self.controls
            .push((name.into(), if on { "On" } else { "Off" }.into()));
        let (l, t) = (x + w - 38, y + (h - 20) / 2);
        self.rect(
            if on { "nohit track on" } else { "nohit track" },
            (l, t, 38, 20),
        );
        self.rect(
            "nohit knob",
            (if on { l + 21 } else { l + 3 }, t + 3, 14, 14),
        );
    }
    /// Adds something, without competing with the page's main action.
    pub(super) fn adder(&mut self, name: &str, b: Bounds, label: &str) {
        self.add(name, "control adder", b, label, "");
    }
    pub(super) fn button(&mut self, name: &str, b: Bounds, label: &str, on: bool) {
        let class = if on { "hot" } else { "control" };
        let shape = match label {
            "<" => icons::LEFT,
            ">" => icons::RIGHT,
            "+" => icons::PLUS,
            "-" => icons::MINUS,
            _ => return self.add(name, class, b, label, ""),
        };
        let ink = if on { "#102822" } else { "soft" };
        self.icon(name, class, b, (shape, 12, ink), label);
    }
    pub(super) fn item(&mut self, name: &str, b: Bounds, label: &str) {
        self.add(name, "item", b, label, "");
    }
}
pub(super) fn tint(v: &V) -> String {
    let palette = [
        "80d4ba", "83afea", "e8a889", "b7a2e3", "e6cd83", "dd90aa", "7dcfdf",
    ];
    let rgb = id(&v["colourArgb"]);
    if rgb <= 0 || rgb & 0xffffff == 0 {
        return format!(
            "#{}",
            palette[id(&v["id"]).unsigned_abs() as usize % palette.len()]
        );
    }
    let c = |shift: u32| ((rgb >> shift) & 255) * 2 / 3 + 81;
    format!("#{:02x}{:02x}{:02x}", c(16), c(8), c(0))
}
/// The title keeps the track colour. The body sinks towards the page, so the
/// notes or waveform on it can carry that colour at full strength.
struct ClipInk {
    body: String,
    content: [u8; 3],
}
fn clip_ink(base: &str, light: bool) -> ClipInk {
    let rgb = u32::from_str_radix(base.trim_start_matches('#'), 16).unwrap_or(0x80d4ba);
    let mix = |towards: [u32; 3], part: u32| {
        [16, 8, 0].map(|shift: u32| {
            let i = (2 - shift / 8) as usize;
            ((((rgb >> shift) & 255) * (100 - part) + towards[i] * part) / 100) as u8
        })
    };
    let [r, g, b] = if light {
        mix([255; 3], 62)
    } else {
        mix([15, 24, 36], 70)
    };
    ClipInk {
        body: format!("#{r:02x}{g:02x}{b:02x}"),
        content: if light {
            mix([12, 20, 32], 55)
        } else {
            mix([255; 3], 22)
        },
    }
}
/// Quiet notes sink towards the background and loud ones glow.
fn velocity_ink(velocity: f64) -> String {
    let v = (velocity / 127.).clamp(0., 1.);
    let mix = |quiet: f64, loud: f64| (quiet + (loud - quiet) * v) as i32;
    format!(
        "background:rgb({},{},{});border-left:2px solid rgb({},{},{})",
        mix(46., 128.),
        mix(104., 246.),
        mix(112., 220.),
        mix(96., 214.),
        mix(176., 255.),
        mix(176., 244.)
    )
}
/// Default keys, shown beside the menu entry they repeat.
fn shortcut(action: &str) -> &'static str {
    match action {
        "duplicate" | "duplicatenotes" => "Ctrl + D",
        "split" => "Ctrl + E",
        "join" => "Ctrl + J",
        "quantize" => "Q",
        "toggleclip" => "0",
        "notes" => "F7",
        "page7" => "F6",
        "chain" => "F10",
        "allnotes" => "Ctrl + A",
        "copynotes" => "Ctrl + C",
        "cutnotes" => "Ctrl + X",
        "pastenotes" => "Ctrl + V",
        "deleteclip" | "deletenote" => "Delete",
        _ => "",
    }
}
/// The notes a clip sounds between two beats, loops unrolled: start, end, note.
fn played(c: &V, shifted: f64, seen: (f64, f64), least: f64) -> Vec<(f64, f64, &V)> {
    let (beat, period, base) = (n(&c["startBeat"]), n(&c["periodBeats"]), n(&c["loopBase"]));
    let trim = n(&c["trimBeats"]);
    let stop = (beat + n(&c["lengthBeats"])).min(seen.1);
    let mut out = vec![];
    for note in rows(&c["notes"]) {
        let (at, length) = (n(&note["startBeat"]), n(&note["lengthBeats"]));
        if period <= 0. {
            let from = beat + at - (trim - shifted).max(0.);
            if from < stop && from + length > seen.0.max(beat) {
                out.push((from, from + length, note));
            }
            continue;
        }
        if !(0.0..period).contains(&(at - base)) {
            continue;
        }
        let origin = beat + (at - base - trim + shifted).rem_euclid(period);
        let cycle = period.max(least);
        let first = ((seen.0 - origin) / cycle).floor().max(0.);
        for turn in 0..512 {
            let from = origin + (first + turn as f64) * cycle;
            if from >= stop {
                break;
            }
            out.push((from, from + length, note));
        }
    }
    out
}
pub(super) fn tone(pitch: i32) -> String {
    format!(
        "{}{}",
        [
            "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"
        ][pitch as usize % 12],
        pitch / 12 - 2
    )
}
impl Workspace {
    /// Draws the transport and reports whether the song scope fitted in it.
    fn transport_bar(&self, b: &mut PageMarkup, scope: &str, scoped: bool) -> bool {
        let w = self.w;
        let p = &self.model["project"];
        let t = &self.transport;
        b.rect("bar transport", (0, 0, w, 54));
        let edge = self.top_buttons(b);
        let last = b.controls.len();
        let small = w < 765;
        let roomy = w >= 1000;
        let core = if roomy {
            562
        } else if small {
            330
        } else {
            418
        };
        let start = if small {
            (edge - core - 4).max(4)
        } else {
            (edge - core - 12).clamp(115, 445)
        };
        let space = edge - start - core;
        if start >= 115 {
            b.add("menu", "brand", (15, 0, 108, 54), "MAGDA", "");
            for i in 0..3 {
                b.add(
                    "",
                    "nohit",
                    (94, 22 + i * 4, 12, 2),
                    "",
                    "background:#65eed1",
                );
            }
        }
        let mut title_end = start;
        if w >= 1050 && !self.docks.detached && (space >= 175 || start >= 284) {
            let (x, width) = if space >= 175 {
                (start + core + 12, (space - 24).min(450))
            } else {
                title_end -= 165;
                (title_end, 154)
            };
            b.add(
                "miniScope",
                "control",
                (x, 9, width, 35),
                "Master",
                "justify-content:flex-start;padding-left:7px;font-size:11px;color:#a8bed4",
            );
        }
        let wide_scope = scoped && title_end >= 254;
        if wide_scope {
            b.add(
                "songScope",
                "item lit",
                (121, 27, title_end - 135, 21),
                scope,
                "font-size:11px",
            );
        }
        let room = title_end - 132;
        b.text(
            "title",
            (
                121,
                0,
                if room < 40 { 0 } else { room },
                if wide_scope { 28 } else { 54 },
            ),
            &format!(
                "{}{}",
                s(&p["name"]),
                if yes(&p["dirty"]) { "  *" } else { "" }
            ),
        );
        let ink = "ink";
        b.icon(
            "home",
            "control",
            (start, 11, 34, 31),
            (icons::HOME, 15, ink),
            "Return to start",
        );
        let play = yes(&t["playing"]);
        b.icon(
            "play",
            if play { "hot" } else { "control" },
            (start + 38, 11, 48, 31),
            if play {
                (icons::STOP, 14, "#10362d")
            } else {
                (icons::PLAY, 16, "go")
            },
            if play { "Stop" } else { "Play" },
        );
        let recording = yes(&t["recording"]);
        b.icon(
            "record",
            if recording { "danger" } else { "control" },
            (start + 90, 11, 38, 31),
            (
                icons::RECORD,
                16,
                if recording { "#4a101c" } else { "#ff7587" },
            ),
            "Record",
        );
        let looping = yes(&t["loopEnabled"]);
        b.icon(
            "loop",
            if looping { "lit" } else { "control" },
            (start + 132, 11, 38, 31),
            (icons::LOOP, 16, if looping { "#83f1d9" } else { ink }),
            "Loop",
        );
        let mut at = start + 174;
        if !small {
            let click = yes(&self.mix["click"]);
            b.icon(
                "click",
                if click { "lit" } else { "control" },
                (at, 11, 38, 31),
                (icons::CLICK, 16, if click { "#83f1d9" } else { ink }),
                "Metronome",
            );
            at += 42;
        }
        // One display holds the position, the time, the tempo and the metre.
        at += 6;
        let wide = if roomy {
            250
        } else if small {
            148
        } else {
            184
        };
        b.rect("lcd", (at, 9, wide, 35));
        b.add("counter", "", (at + 2, 11, 84, 31), "1.1.1", "");
        let mut x = at + 88;
        if roomy {
            b.add("clock", "", (x, 11, 66, 31), "0:00.0", "");
            x += 66;
        }
        let tempo = p["tempo"].as_f64().unwrap_or(120.);
        let text = format!("{tempo:.2}");
        let text = text.trim_end_matches('0').trim_end_matches('.');
        b.rect("nohit rule", (x, 16, 1, 21));
        b.add("tempo", "reader", (x + 2, 10, 56, 23), text, "");
        b.text("unit", (x + 2, 31, 56, 11), "BPM");
        x += 58;
        if !small {
            b.rect("nohit rule", (x, 16, 1, 21));
            let metre = format!(
                "{}/{}",
                n(&p["timeSignatureNumerator"]).max(1.),
                n(&p["timeSignatureDenominator"]).max(1.)
            );
            b.add("signature", "reader", (x + 2, 11, 34, 31), &metre, "");
        }
        if roomy {
            at += wide + 8;
            for (name, shape, label) in
                [("undo", icons::UNDO, "Undo"), ("redo", icons::REDO, "Redo")]
            {
                // Without word from the host the button stays bright.
                let ready = self.mix[name] != false;
                b.icon(
                    name,
                    "tab",
                    (at, 11, 34, 31),
                    (shape, 16, if ready { "ink" } else { "dim" }),
                    label,
                );
                at += 36;
            }
        }
        // Tab reaches the transport before the buttons on the right.
        b.controls.rotate_left(last);
        wide_scope
    }
    pub(super) fn page_markup(&self) -> PageMarkup {
        let mut b = PageMarkup {
            framed: vec![],
            offset: 0,
            html: format!(
                "<style>{}{}</style><body>",
                include_str!("workspace.css"),
                self.workspace_style()
            ),
            targets: vec![],
            controls: vec![],
            dials: vec![],
            previews: vec![],
            small: vec![],
            labels: vec![],
            sheets: vec![],
        };
        let (w, h) = (self.w, self.h);
        if self.startup.is_object() {
            self.startup_view(&mut b);
            return b;
        }
        let p = &self.model["project"];
        let scope = s(&self.model["ost"]["title"]);
        let scoped = !scope.is_empty() && !self.docks.detached;
        let mut wide_scope = false;
        if !self.pane() {
            wide_scope = self.transport_bar(&mut b, scope, scoped);
        }
        match self.page {
            Devices if self.flow.full => self.draw_flow(&mut b, false),
            Arrange if self.docks.manager => {}
            Arrange | Notes | Automation => {
                self.timeline(&mut b);
                self.drop_note(&mut b);
            }
            Mix => self.mixer(&mut b),
            Devices => self.devices(&mut b),
            Session => self.session(&mut b),
            Project if self.chrome() => {}
            Project => self.project(&mut b),
            Steps => self.steps(&mut b),
            Sound => self.draw_sound(&mut b),
            Browser => self.draw_browser(&mut b),
        }
        let docked = self.pane();
        if !self.chrome() || self.activity.is_object() || self.external.is_object() {
            b.rect("bar", (0, h - 31, w, 31));
        }
        if self.activity.is_object() && !docked {
            self.draw_activity(&mut b);
        } else if self.external.is_object() && !docked {
            let start = if matches!(self.page, Arrange | Notes) {
                170
            } else {
                14
            };
            let end = w - if self.page == Arrange && w >= 965 {
                370
            } else {
                108
            };
            let reload = yes(&self.external["reload"]);
            let msg = if yes(&self.external["removed"]) {
                "File moved or deleted. Keep a copy."
            } else if reload {
                "Another editor changed this file."
            } else {
                "File changed on disk. Keep both versions."
            };
            b.add(
                "",
                "title nohit",
                (start, h - 31, end - start - 94, 31),
                msg,
                "color:#ffbc88;font-size:12px",
            );
            b.button(
                if reload { "reloadDisk" } else { "saveCopy" },
                (end - 88, h - 28, 84, 24),
                if reload { "Reload" } else { "Save As" },
                false,
            );
        } else if self.chrome() {
        } else if scoped && !wide_scope && !docked && self.status.is_empty() {
            let x = if self.page == Notes {
                self.roll_end()
            } else if self.page == Arrange {
                171
            } else {
                14
            };
            let width = w - x - if self.page == Arrange { 376 } else { 345 };
            b.add(
                "songScope",
                "item lit",
                (x, h - 28, width.max(75), 24),
                scope,
                "font-size:11px;padding:0 4px",
            );
        } else if self.page == Arrange
            && w >= 805
            && !self.docks.manager
            && !self.timeline_ui.palette
            && self.status.is_empty()
        {
            for (i, key) in [0, 1, 3, 4, 2].into_iter().enumerate() {
                let name = ["Move", "Draw", "Erase", "Cut", "Slip"][key];
                b.add(
                    &format!("editTool{key}"),
                    if self.tool() == key { "lit" } else { "tab" },
                    (171 + i as i32 * 53, h - 28, 51, 24),
                    name,
                    "",
                );
            }
            if w > 1020 {
                b.text(
                    "muted",
                    (450, h - 29, w - 820, 25),
                    [
                        "Alt + wheel scales lanes. Drag a divider to resize.",
                        "Drag an empty lane to draw MIDI.",
                        "Click a clip to erase it. Esc to exit.",
                        "Click inside a clip to split it.",
                        "Drag contents. Shift for fine edits.",
                    ][self.tool()],
                );
            }
        } else if !self.status.is_empty() || self.model["preferences"]["ShowInfoLine"] != false {
            let chosen = self.notes_chosen();
            b.add("status",if self.status.is_empty(){""}else{"notice"},(if self.roll_tools(){self.roll_end()}else if matches!(self.page,Arrange|Notes){171}else{14},h-31,w-if self.page==Arrange{547}else if self.page==Notes{341+self.roll_end()}else{355},31),if !self.status.is_empty(){&self.status}else if !chosen.is_empty(){&chosen}else{match self.page{
     Arrange=>"Drag empty space to select clips. Drag the ruler to loop or Shift + drag to select time. Ctrl + wheel zooms.",
     Notes=>["Double-click adds a copy of the last note clicked, or deletes one. Right-drag erases.","Click to add a copy of the last note clicked, drag for length. Right-drag erases.","Drag across notes to erase them.","Click a note to slice it. Drag down to slice a chord.","Drag to paint notes. Shift keeps one pitch. Right-drag erases."][self.tool()],
     Mix=>"Drag gain or pan, or right-click to automate it. Double-click a device to open it.",
     Automation=>"Double-click adds a point. Alt + drag bends a curve. Alt + click removes a point. Shift ignores the grid.",
     Devices if self.flow.full=>"Select a node to compare its main input and output. Use Hold to inspect a transient.",
     Devices if self.rack.panel.map.open=>"Drag a zone to move it. Drag its edges to resize.",
     Devices if self.rack.panel.seq.open=>"Double-click a step to toggle its gate.",
     Devices if self.rack.panel.open=>"Right-click a control to automate it. Double-click to reset.",
     Devices if self.kit.open=>"Click a pad, then a sample. Drag a sample onto any pad. Up and Down step through the folder.",
     Devices=>"Double-click a device to open it. Drag to reorder. Right-click for more. Delete removes it.",
     Session=>"Right-click a scene, clip or empty slot for options. Double-click an empty slot to add a MIDI clip.",
     Steps if self.beat_grid().is_some()=>"Drag across steps to paint them, right-drag to erase. The wheel over a step sets its velocity.",
     Steps=>"Click a step to toggle a note. Use the wheel to change rows and Shift + wheel to move through the clip.",
     Sound=>"Click to select the loudest track at that frequency. Double-click a panel to enlarge it.",
     Browser=>"Drag a sound to a track.",
     Project=>"Ctrl + K opens commands. Ctrl + F finds sounds.",
    }},"");
        }
        if self.page != Arrange
            && self.board.role == shell::Role::Whole
            && !self.activity.is_object()
            && !self.external.is_object()
        {
            b.text(
                "muted",
                (w - 331, h - 31, 220, 31),
                &format!(
                    "{} tracks     {} clips     {} Hz",
                    rows(&self.model["tracks"]).len(),
                    rows(&self.model["clips"]).len(),
                    n(&p["sampleRate"])
                ),
            );
        }
        if self.chrome() {
            self.draw_board(&mut b);
        } else {
            self.draw_bars(&mut b);
            self.draw_docks(&mut b);
        }
        if matches!(self.page, Arrange | Notes) && !self.docks.manager {
            b.button("musicOpen", (90, self.h - 28, 72, 24), "Music", false);
            if self.roll_tools() {
                self.scale_button(&mut b, 168);
            }
            if self.roll_tools() && self.w >= 560 {
                b.add("fitNotes", "tab", (314, self.h - 28, 46, 24), "Fit", "");
                b.add(
                    "ghostNotes",
                    if self.timeline_ui.ghosts {
                        "lit"
                    } else {
                        "tab"
                    },
                    (364, self.h - 28, 82, 24),
                    "Other parts",
                    "",
                );
            }
            let label = if self.page == Arrange && w >= 805 {
                "Tools"
            } else {
                ["Select", "Pencil", "Erase", "Split", "Slip"][self.tool()]
            };
            if self.grid_top() > GRID {
                let on = !self.notes.heard.off;
                let class = if on { "lit" } else { "tab" };
                b.add("hearNotes", class, (8, self.h - 28, 76, 24), "Hear", "");
            } else {
                b.button(
                    "studioTools",
                    (8, self.h - 28, 76, 24),
                    label,
                    self.tool() != 0 && label != "Tools",
                );
            }
        }
        b.sheets.clear();
        if self.studio.data.is_object()
            || self.library.open
            || self.prefs.is_some()
            || self.form.is_some()
            || !self.route.is_null()
            || self.context.is_some()
            || self.editing.is_some()
        {
            b.controls.clear();
        }
        if self.studio.data.is_object() {
            self.draw_studio(&mut b);
        } else if self.library.open {
            self.draw_library(&mut b);
        } else if let Some(p) = &self.prefs {
            p.draw(&mut b, w, h);
        } else if let Some(form) = &self.form {
            form.draw(&mut b, w, h);
        } else if !self.route.is_null() {
            self.routing(&mut b);
        } else if let (Some((px, py)), Some(menu)) = (self.context, self.notes.menu) {
            self.popup(&mut b, px, py, self.roll_menu(menu));
        } else if let (Some((px, py)), true) = (self.context, self.eq.menu) {
            self.popup(&mut b, px, py, self.eq_menu());
        } else if let (Some((px, py)), Some(knob)) = (self.context, &self.knob) {
            let list = self.knob_menu(knob);
            let list = list.iter().map(|(key, t)| (key.clone(), t.as_str()));
            self.popup(&mut b, px, py, list.collect());
        } else if let (Some((px, py)), Some(k)) = (self.context, self.slots.menu) {
            self.popup(&mut b, px, py, self.slot_menu(k));
        } else if let Some((px, py)) = self.context
            && self.page == Browser
        {
            self.popup(&mut b, px, py, self.browser_menu());
        } else if let Some((px, py)) = self.context
            && self.page == Session
        {
            self.draw_performance_menu(&mut b, px, py);
        } else if let Some((px, py)) = self.context
            && self.timeline_ui.lanes.menu
        {
            self.lane_choices(&mut b, px, py);
        } else if let Some((px, py)) = self.context {
            let mut options = vec![];
            if self.marker == 0 {
                options.push(("hereMarker", "Add marker here"));
            } else if self.marker > 0 {
                options.extend([
                    ("nameMarker", "Rename marker"),
                    ("deleteMarker", "Delete marker"),
                ]);
            } else if self.page == Notes {
                options.extend([
                    ("allnotes", "Select all notes"),
                    ("copynotes", "Copy notes"),
                    ("cutnotes", "Cut notes"),
                    ("pastenotes", "Paste at playhead"),
                    ("duplicatenotes", "Duplicate notes"),
                    ("chop2", "Split in 2"),
                    ("joinnotes", "Join notes"),
                    ("legatonotes", "Legato"),
                    ("snapnotes", "Quantize selection"),
                    ("scaleOpen", "Key and scale"),
                    ("deletenote", "Delete notes"),
                ]);
            } else if self.page == Arrange && self.group.len() > 1 {
                options.extend([
                    ("duplicate", "Duplicate selection"),
                    ("split", "Split at playhead"),
                    ("join", "Join adjacent clips"),
                    ("deleteclip", "Delete selection"),
                ]);
            } else if self.clip >= 0 {
                options.extend([
                    ("renameclip", "Rename clip"),
                    ("toggleclip", "Enable / disable"),
                    ("duplicate", "Duplicate"),
                    ("split", "Split at playhead"),
                ]);
                if self.clip()["type"] == "midi" {
                    options.extend([
                        ("notes", "Piano roll"),
                        ("page7", "Steps"),
                        ("upsemi", "Transpose +1"),
                        ("downsemi", "Transpose -1"),
                        ("quantize", "Quantize"),
                    ]);
                }
                if self.clip()["type"] == "audio" {
                    options.push(("waveEdit", "Edit waveform"));
                }
                options.push(("deleteclip", "Delete clip"));
            } else {
                options.extend([
                    ("rename", "Rename track"),
                    ("chain", "Device chain"),
                    ("newlane", "Add automation..."),
                    (
                        "freeze",
                        if yes(&self.track()["frozen"]) {
                            "Unfreeze track"
                        } else {
                            "Freeze track"
                        },
                    ),
                    ("newtrack", "Add track"),
                ]);
            }
            let on_track = options.iter().any(|v| v.0 == "newtrack");
            let mut options: Vec<(String, &str)> = options
                .into_iter()
                .map(|(key, title)| (key.to_owned(), title))
                .collect();
            let buses = if on_track { self.bus_menu() } else { vec![] };
            for (i, (key, title)) in buses.iter().enumerate() {
                options.insert(2 + i, (key.clone(), title));
            }
            self.popup(&mut b, px, py, options);
        } else if self.editing.as_deref() == Some("Commands") {
            self.commands(&mut b);
        } else if self.editing.as_deref() == Some("New track") {
            b.add("cancel", "", (0, 0, w, h), "", "background:#060a11bf");
            let (x, y) = (w / 2 - 221, h / 2 - 122);
            b.add("modal", "sheet", (x, y, 442, 244), "", "");
            b.text("sheetTitle", (x + 22, y + 13, 300, 32), "New track");
            for (i, label) in ["Audio / MIDI", "Group", "Aux return"].iter().enumerate() {
                b.add(
                    &format!("trackKind{i}"),
                    if self.timeline_ui.track_type == i {
                        "lit"
                    } else {
                        "tab"
                    },
                    (x + 22 + i as i32 * 134, y + 55, 130, 31),
                    label,
                    "",
                );
            }
            b.text(
                "muted",
                (x + 22, y + 92, 390, 22),
                [
                    "Record audio, play an instrument or arrange both.",
                    "Organize tracks and process them together.",
                    "Receive sends from other tracks.",
                ][self.timeline_ui.track_type],
            );
            let hint = if self.query.is_empty() {
                format!(
                    "{} {}",
                    ["Track", "Group", "Aux"][self.timeline_ui.track_type],
                    rows(&self.model["tracks"]).len() + 1
                )
            } else {
                format!("{}|", self.query)
            };
            b.add(
                "entry",
                "gallerySearch",
                (x + 22, y + 121, 398, 38),
                &hint,
                if self.query.is_empty() {
                    "color:#95abbd"
                } else {
                    ""
                },
            );
            b.button("cancelEdit", (x + 22, y + 187, 80, 34), "Cancel", false);
            if self.timeline_ui.track_type == 0 {
                b.button(
                    "createInstrument",
                    (x + 134, y + 187, 176, 34),
                    "Create + instrument",
                    false,
                );
            }
            b.button("accept", (x + 320, y + 187, 100, 34), "Create", true);
        } else if let Some(field) = &self.editing {
            b.add("cancel", "", (0, 0, w, h), "", "background:#060a11b8");
            let (x, y) = (w / 2 - 205, h / 2 - 79);
            b.add("modal", "sheet", (x, y, 410, 158), "", "");
            b.text("title", (x + 20, y + 10, 360, 33), field);
            b.add(
                "entry",
                "item",
                (x + 20, y + 48, 370, 41),
                &format!("{}|", self.query),
                "background:#0d1520;border:1px solid #74e8ce;color:#a8f3dd",
            );
            b.button("cancelEdit", (x + 209, y + 105, 80, 32), "Cancel", false);
            b.button("accept", (x + 296, y + 105, 94, 32), "Apply", true);
        }
        if self.wave.clip.is_some() {
            self.draw_wave(&mut b);
        }
        if self.timeline_ui.palette {
            self.tool_menu(&mut b);
        }
        if self.timeline_ui.scales && self.page == Notes {
            self.scale_menu(&mut b);
        }
        if self.modulation.open {
            self.draw_modulation(&mut b);
        }
        if self.recent.data.is_object() {
            self.draw_recent(&mut b);
        }
        if self.console.data.is_object() {
            self.draw_console(&mut b);
        }
        if !self.toast.is_empty() {
            let width =
                (self.toast.chars().count() as i32 * 8 + 40).clamp(200, (self.w - 36).max(200));
            b.add(
                "",
                "sheet nohit",
                (
                    self.w - width - 18,
                    if self.chrome() { 62 } else { 103 },
                    width,
                    42,
                ),
                &self.toast,
                "padding-left:15px;color:#aaf1df;border-left:3px solid #74e8ce",
            );
        }
        if self.music.open {
            self.draw_music(&mut b);
        }
        if self.recorder.visible() {
            self.recorder.draw(&mut b, w, h);
        }
        if self.models.data.is_object() {
            self.models.draw(&mut b, w, h);
        }
        if self.controllers.data.is_object() {
            self.controllers.draw(&mut b, w, h);
        }
        if self.providers.is_object() {
            self.draw_providers(&mut b);
        }
        if self.clients.data.is_object() {
            self.draw_clients(&mut b);
        }
        if self.gain.visible {
            self.gain
                .draw(&mut b, w, h, yes(&self.transport["playing"]));
        }
        if self.parameter_draft.data.is_object() {
            self.parameter_draft.draw(&mut b, w, h);
        }
        if self.catalog.is_array() {
            self.draw_gallery(&mut b);
        }
        if self.plugins.data.is_object() {
            self.plugins.draw(&mut b, w, h);
        }
        if self.projects.open {
            self.draw_projects(&mut b);
        }
        self.draw_board_menu(&mut b);
        self.draw_loading(&mut b);
        if self.notices.data.is_object() {
            self.draw_notice(&mut b);
        }
        // Text can only be set later on an element that starts with some.
        b.html
            .push_str("<div id='ghost' style='display:none'></div><div id='focusRing' style='display:none'></div><div id='readout' class='box nohit' style='display:none'>-</div><div id='hint' class='box nohit' style='display:none'>-</div></body>");
        b
    }
    /// Under the last track, say what the empty space takes.
    fn drop_note(&self, b: &mut PageMarkup) {
        let rows = self.row_layout().list;
        let Some(y) = rows.last().map(|r| r.y + r.h + 9) else {
            return;
        };
        if self.page == Arrange && self.pane() && y > GRID && y + 30 < self.bottom() {
            let area = (self.left() + 14, y, self.end() - self.left() - 28, 22);
            b.text(
                "muted",
                area,
                "Drop a sound or a device here for a new track",
            );
        }
    }
    fn popup(&self, b: &mut PageMarkup, px: i32, py: i32, options: Vec<(String, &str)>) {
        let row = if options.len() as i32 * 29 + 30 > self.h {
            24
        } else {
            29
        };
        let warns = |key: &str| key.starts_with("delete") || key.starts_with("slotDrop");
        let breaks = options.iter().skip(1).filter(|v| warns(&v.0)).count() as i32;
        let height = options.len() as i32 * row + breaks * 9 + 12;
        let x = px.min(self.w - 242).max(0);
        let mut y = py.min(self.h - height - 6).max(0);
        b.add("dismiss", "", (0, 0, self.w, self.h), "", "");
        b.add("popup", "sheet menu", (x, y, 236, height), "", "");
        y += 6;
        for (i, (key, title)) in options.into_iter().enumerate() {
            let warn = warns(&key);
            if i > 0 && warn {
                b.rect("nohit rule", (x + 10, y + 4, 216, 1));
                y += 9;
            }
            if key.is_empty() {
                b.text("nohit cap", (x + 16, y, 208, row - 1), title);
                y += row;
                continue;
            }
            b.add(
                &format!("context_{key}"),
                if warn { "menuRow warn" } else { "menuRow" },
                (x + 6, y, 224, row - 1),
                title,
                "",
            );
            b.text("menuKey", (x + 150, y, 71, row - 1), shortcut(&key));
            y += row;
        }
    }
    pub(super) fn place_cursor(&mut self) {
        let pos = self.position();
        if let Some(k) = self.doc.element_by_id("cursor") {
            let x =
                ((pos - self.origin()) * self.zoom).round() as i32 - self.start_px() + self.left();
            let style = if x >= self.left() && x < self.end() {
                format!(
                    "left:{}px;top:{}px;width:12px;height:{}px",
                    x - 5,
                    self.ruler_top(),
                    if self.page == Arrange && self.track().is_null() {
                        32
                    } else {
                        self.bottom() - self.ruler_top()
                    }
                )
            } else {
                "display:none".into()
            };
            self.doc.set_attr(k, "style", Some(&style));
        }
    }
    /// Bar, beat and sixteenth, all counted from one.
    pub(super) fn position_text(&self, pos: f64, bar: f64) -> String {
        let beat = 4. / n(&self.model["project"]["timeSignatureDenominator"]).max(1.);
        let pos = pos.max(0.) + 1e-6;
        let within = pos % bar;
        format!(
            "{}.{}.{}",
            (pos / bar).floor() as i32 + 1,
            (within / beat).floor() as i32 + 1,
            (within % beat / 0.25).floor() as i32 + 1
        )
    }
    pub(super) fn live(&mut self) {
        let pos = self.position();
        let bar = self.bar();
        if let Some(k) = self.doc.element_by_id("counter") {
            self.doc.set_text(k, &self.position_text(pos, bar));
        }
        if let Some(k) = self.doc.element_by_id("clock") {
            let tempo = self.model["project"]["tempo"].as_f64().unwrap_or(120.);
            let time = self.transport["seconds"]
                .as_f64()
                .unwrap_or(pos * 60. / tempo.max(1.))
                .max(0.);
            let tenths = (time * 10.) as i64;
            self.doc.set_text(
                k,
                &format!("{}:{:02}.{}", tenths / 600, tenths / 10 % 60, tenths % 10),
            );
        }
        self.place_cursor();
        if let Some(k) = self.doc.element_by_id("beatNow") {
            let style = self.beat_now();
            self.doc.set_attr(k, "style", Some(&style));
        }
        if matches!(self.page, Arrange | Automation) {
            for lane in rows(&self.model["lanes"]) {
                let name = format!("laneNow{}", id(&lane["id"]));
                if let Some(k) = self.doc.element_by_id(&name)
                    && let Some(value) = self.lane_value(lane, pos)
                {
                    let text = curves::reading(lane, value);
                    self.doc.set_text(k, &text);
                    if self.timeline_ui.now.insert(id(&lane["id"]), text.clone()) != Some(text) {
                        self.timeline_ui.read.push(name);
                    }
                }
            }
        }
        if matches!(self.page, Mix | Arrange) {
            let meters: std::collections::HashMap<_, _> = rows(&self.meters["tracks"])
                .iter()
                .filter(|m| m["available"] != false)
                .map(|m| (id(&m["trackId"]), m))
                .collect();
            let tracks = rows(&self.model["tracks"]).iter().map(|t| id(&t["id"]));
            for tid in tracks.chain((self.page == Mix).then_some(MASTER)) {
                let meter = if tid == MASTER {
                    &self.meters["master"]
                } else {
                    meters.get(&tid).copied().unwrap_or(&V::Null)
                };
                let amount = |peak: f64| ((peak.max(0.001).log10() + 3.) / 3.).clamp(0., 1.) * 100.;
                if self.page == Arrange {
                    if let Some(k) = self.doc.element_by_id(&format!("signal{tid}")) {
                        let peak = n(&meter["peakL"]).max(n(&meter["peakR"]));
                        let color = if peak >= 1. {
                            "#ff8293"
                        } else if peak >= 0.707 {
                            "#ffbc92"
                        } else {
                            "#74e8ce"
                        };
                        self.doc.set_attr(
                            k,
                            "style",
                            Some(&format!(
                                "width:{:.1}%;height:2px;background:{color}",
                                amount(peak)
                            )),
                        );
                    }
                } else {
                    if let Some(k) = self.doc.element_by_id(&format!("over{tid}")) {
                        let over = yes(&meter["clipped"])
                            || n(&meter["peakL"]).max(n(&meter["peakR"])) >= 1.;
                        let style = format!(
                            "width:100%;height:3px;background:{}",
                            if over { "#ff5f74" } else { "#1a2635" }
                        );
                        self.doc.set_attr(k, "style", Some(&style));
                    }
                    for (channel, key) in [("L", "peakL"), ("R", "peakR")] {
                        if let Some(k) = self.doc.element_by_id(&format!("peak{channel}{tid}")) {
                            self.doc.set_attr(
                                k,
                                "style",
                                Some(&format!(
                                    "position:absolute;bottom:0;width:100%;height:{:.1}%",
                                    amount(n(&meter[key]))
                                )),
                            );
                        }
                    }
                }
            }
        }
    }
    fn timeline(&self, b: &mut PageMarkup) {
        let (left, end, bottom) = (self.left(), self.end(), self.bottom());
        let ruler = self.ruler_top();
        self.roll_bar(b);
        b.rect("bar", (0, ruler, end, 32));
        if self.page == Arrange {
            b.adder(
                "newtrack",
                (8, 100, (left - 16).min(72), 23),
                if left < 80 { "+" } else { "+ Track" },
            );
        }
        if self.page == Automation {
            b.button("newlane", (8, 100, 72, 23), "+ Lane", false);
        }
        if self.page != Notes && left >= 210 {
            for (name, x, shape) in [("minus", 86, icons::MINUS), ("plus", 116, icons::PLUS)] {
                b.icon(name, "tab", (x, 100, 26, 23), (shape, 12, "soft"), "Zoom");
            }
        }
        if left >= 78 {
            b.button(
                "step",
                (left - 62, ruler + 4, 56, 23),
                &roll::grid_name(self.step),
                false,
            );
        }
        if self.page == Notes && self.activity.is_object() {
            b.add(
                "",
                "youBadge nohit",
                (5, ruler + 7, if left >= 112 { 36 } else { 16 }, 16),
                if left >= 112 { "YOU" } else { "Y" },
                "",
            );
        }
        b.add("ruler", "", (left, ruler, end - left, 32), "", "");
        let scrolled = self.page != Notes && bottom > GRID;
        let view_width = end - left;
        let span = self.span();
        let (lo, hi) = (span.lo, span.hi);
        let at = |beat: f64| span.at(beat).floor() as i32;
        let bar = self.bar();
        let mut skip = bar;
        while skip * self.zoom < 42. {
            skip *= 2.;
        }
        let first = ((self.start - (self.start_px() - lo).max(0) as f64 / self.zoom).max(0.) / skip)
            .floor() as i32;
        let first = if scrolled {
            first
        } else {
            (self.start / skip).floor() as i32
        };
        let count = ((hi - lo) as f64 / (skip * self.zoom)).ceil() as i32 + 1;
        let mut top = ruler;
        if scrolled {
            write!(b.html,"<div id='rulerViewport' class='timeArea' style='left:{left}px;top:{RULER}px;width:{view_width}px;height:32px'><div class='nohit' style='position:absolute;height:1px;width:{hi}px'></div>").unwrap();
            top = 0;
        }
        if self.page != Notes {
            let p = &self.model["project"];
            let l = at(n(&p["loopStartBeats"])).max(lo);
            let r = at(n(&p["loopEndBeats"])).min(hi);
            let live = yes(&self.transport["loopEnabled"]);
            let brace = if live { "loopBrace on" } else { "loopBrace" };
            b.rect(&format!("nohit {brace}"), (l, top + 27, r - l, 4));
            for x in [l, r - 2] {
                if r - l > 8 {
                    b.rect(&format!("nohit {brace}"), (x, top + 21, 2, 8));
                }
            }
        }
        let beat = 4. / n(&self.model["project"]["timeSignatureDenominator"]).max(1.);
        if skip == bar && beat * self.zoom >= 13. {
            for i in first..first + count {
                for q in 1..(bar / beat - 1e-6).ceil() as i32 {
                    let x = at(i as f64 * bar + q as f64 * beat);
                    if x < lo || x + 30 >= hi {
                        continue;
                    }
                    if beat * self.zoom >= 46. {
                        let label = format!("{}.{}", i + 1, q + 1);
                        b.text("tick minor", (x, top + 2, 40, 24), &label);
                    } else {
                        b.rect("nohit beat", (x, top + 20, 1, 7));
                    }
                }
            }
        }
        for i in first..first + count {
            let x = at(i as f64 * skip);
            if x >= lo && x + 27 < hi {
                b.text(
                    "tick",
                    (x, top + 2, 50, 24),
                    &format!("{}", (i as f64 * skip / bar).round() as i32 + 1),
                );
            }
        }
        if self.page != Notes {
            let markers = rows(&self.model["markers"]);
            for (i, m) in markers.iter().enumerate() {
                let x = at(n(&m["beat"]));
                if x + 110 < lo || x >= hi || (!scrolled && x < lo) {
                    continue;
                }
                let right = markers.get(i + 1).map_or(hi, |v| at(n(&v["beat"])));
                let width = (right - x - 2).clamp(5, 110);
                b.add(
                    &format!("marker{}", id(&m["id"])),
                    "marker",
                    (x, top + 15, width, 12),
                    s(&m["name"]),
                    &format!("border-left:3px solid {}", tint(m)),
                );
            }
        }
        if self.page == Arrange {
            let l = at(n(&self.model["rangeStart"])).max(lo);
            let r = at(n(&self.model["rangeEnd"])).min(hi);
            b.add(
                "",
                "nohit",
                (l, top, r - l, GRID - RULER),
                "",
                "background:#80c9ff27;border-left:1px solid #80c9ff;border-right:1px solid #80c9ff",
            );
        }
        if scrolled {
            b.html.push_str("</div>");
        }
        let mut layout = self.row_layout();
        let data = rows(&self.model["tracks"]);
        let lanes = rows(&self.model["lanes"]);
        if self.page == Notes && (self.clip().is_null() || self.clip()["type"] != "midi") {
            b.text(
                "title",
                (40, 170, end - 55, 50),
                "Select a MIDI clip in Arrange to edit its notes.",
            );
            return;
        }
        if self.page == Automation && lanes.is_empty() {
            b.text(
                "title",
                (36, 160, end - 48, 36),
                "Select a track in Arrange, then add a lane.",
            );
        }
        let retained = scrolled;
        let parents = if self.page == Arrange {
            self.parents()
        } else {
            HashMap::new()
        };
        let mut grid_top = GRID;
        let mut grid_end = bottom;
        if retained {
            let height = bottom - GRID;
            let extent = layout.max + height;
            write!(b.html,"<div id='trackViewport' style='position:absolute;top:{GRID}px;left:0;width:{end}px;height:{height}px;overflow:scroll;scrollbar-width:none'><div class='nohit' style='position:absolute;height:{extent}px;width:1px'></div>").unwrap();
            grid_top = (self.scroll - self.timeline_ui.pad.1).max(0);
            grid_end = (self.scroll + height + self.timeline_ui.pad.1).min(extent);
            for line in &mut layout.list {
                line.y += self.scroll - GRID;
            }
        }
        let key = self.key_height();
        let scale = self.song_scale().filter(|_| self.page == Notes);
        let locked = self.scale_lock().is_some();
        let count_rows = if self.page == Notes {
            ((bottom - self.grid_top() + key - 1) / key).max(0)
        } else {
            layout.list.len() as i32
        };
        for j in 0..count_rows {
            let (y, row, index, children) = if self.page == Notes {
                (self.grid_top() + j * key, key, 0, 0)
            } else {
                let line = layout.list[j as usize];
                if line.y + line.h <= grid_top {
                    continue;
                }
                if line.y >= grid_end {
                    break;
                }
                if let Some(i) = line.lane {
                    self.draw_lane(b, &lanes[i], &line);
                    continue;
                }
                (line.y, line.h, line.track.unwrap(), line.count)
            };
            let class = if j % 2 == 0 { "row" } else { "odd" };
            if self.page == Notes {
                let pitch = self.top - j;
                if pitch < 0 {
                    break;
                }
                let dark = matches!(pitch % 12, 1 | 3 | 6 | 8 | 10);
                let at = i64::from(pitch);
                let class = match scale {
                    // With a key set, the shading shows the scale, not the black keys.
                    Some(s) if s.home(at) => "row home octave",
                    Some(s) if s.has(at) => "row",
                    Some(_) if locked => "odd barred",
                    Some(_) => "odd",
                    None if dark => "odd",
                    None if pitch % 12 == 0 => "row octave",
                    None => "row",
                };
                b.add(
                    &format!("pitch{pitch}"),
                    class,
                    (left, y, end - left, row),
                    "",
                    "",
                );
                let keys = left - 1;
                b.add(
                    &format!("key{pitch}"),
                    if matches!(pitch % 12, 0 | 5) {
                        "ivory edge"
                    } else {
                        "ivory"
                    },
                    (0, y, keys, row),
                    "",
                    "",
                );
                if dark {
                    // White keys meet halfway behind the black one.
                    b.rect("nohit seam", (0, y + row / 2, keys, 1));
                    let name = if row >= 14 {
                        tone(pitch)
                    } else {
                        String::new()
                    };
                    b.text("ebony", (0, y, keys * 5 / 8, row), &name);
                } else if row >= 12 || pitch % 12 == 0 {
                    b.text(
                        if pitch % 12 == 0 {
                            "pitchName root"
                        } else {
                            "pitchName"
                        },
                        (0, y, keys - 6, row),
                        &tone(pitch),
                    );
                }
                if locked && scale.is_some_and(|s| !s.has(at)) {
                    b.rect("nohit offKey", (0, y, keys, row));
                }
            } else if let Some(t) = data.get(index) {
                let k = id(&t["id"]);
                if self.page == Arrange {
                    b.add(
                        &format!("lane{k}"),
                        if k == self.track { "sel lane" } else { class },
                        (left, y, end - left, row),
                        "",
                        "",
                    );
                    b.add(
                        &format!("track{k}"),
                        if k == self.track || self.timeline_ui.picked.contains(&k) {
                            "sel"
                        } else {
                            "row head"
                        },
                        (0, y, left - 1, row),
                        "",
                        "",
                    );
                    b.add(
                        "",
                        "nohit",
                        (0, y, 4, row - 1),
                        "",
                        &format!("background:{}", tint(t)),
                    );
                    if yes(&self.model["preferences"]["FullTrackColour"]) && self.track != k {
                        b.add(
                            "",
                            "nohit",
                            (4, y, left - 5, row - 1),
                            "",
                            &format!(
                                "background:linear-gradient(90deg,{}38,{}19)",
                                tint(t),
                                tint(t)
                            ),
                        );
                    }
                    if self.agent_track(k) {
                        b.add("","nohit",(4,y,left-5,row-1),"","background:linear-gradient(90deg,#b18aff30,#805df613);border-left:3px solid #b097ff;border-bottom:1px solid #a886fc66");
                        // An even shade lets the bars slide over it.
                        b.add(
                            "",
                            "nohit",
                            (left, y, end - left, row - 1),
                            "",
                            "background:#8f6cf81c;border-bottom:1px solid #a886fc66",
                        );
                    }
                    if self.track == k && self.activity.is_object() {
                        b.add("", "nohit", (0, y, 4, row - 1), "", "background:#64f2d1");
                    }
                    self.height_grip(b, false, k, y, row);
                    let parent = parents.get(&k);
                    let shift = if parent.is_some() { 43 } else { 0 };
                    if let Some(parent) = parent {
                        self.fold_chip(b, k, (9, y + 5), *parent);
                    }
                    if children > 0 {
                        let open = self.timeline_ui.lanes.open.contains(&k);
                        b.add(
                            &format!("autoGroup{k}"),
                            if open { "hot" } else { "control" },
                            (9 + shift, y + 5, 39, 21),
                            &children.to_string(),
                            "font-size:11px;padding-left:12px",
                        );
                        b.disclosure(
                            19 + shift,
                            y + 15,
                            open,
                            if open { "#102822" } else { "#bfcfe3" },
                        );
                    } else if parent.is_none() {
                        b.text("muted", (12, y + 5, 24, 21), &format!("{:02}", index + 1));
                    }
                    if left < 100 {
                        continue;
                    }
                    let button = self.source_button(b, k, (left - 12, y + 5), left >= 300);
                    let button = if button > 0 { button + 4 } else { 0 };
                    let reserve = button
                        + self.presence(
                            b,
                            k,
                            left - 9 - button,
                            y + 8,
                            left < 175 || (self.agent_track(k) && self.track == k && left < 278),
                        );
                    let title = match (children > 0, parent.is_some()) {
                        (false, false) => 38,
                        (true, true) => 97,
                        _ => 54,
                    };
                    b.text(
                        "title",
                        (title, y + 5, left - title - 8 - reserve, 21),
                        s(&t["name"]),
                    );
                    if row < 60 {
                        continue;
                    }
                    self.switches(b, t, 13, y + 31);
                    write!(b.html,"<div class='box nohit' style='left:13px;top:{}px;width:{}px;height:2px;background:#0b141f'><div id='signal{k}'></div></div>",y+55,left-25).unwrap();
                    b.add(
                        &format!("vol{k}"),
                        "control level",
                        (116, y + 31, left - 128, 23),
                        &db(self.strip_value(t, "volume")),
                        "",
                    );
                    // The value box doubles as a slider, so show where it stands.
                    let reach = travel(self.strip_value(t, "volume")) * (left - 130) as f64;
                    b.add(
                        "",
                        "nohit",
                        (117, y + 32, reach as i32, 21),
                        "",
                        &format!("background:{};opacity:0.22;border-radius:4px", tint(t)),
                    );
                } else {
                    let closed = self.timeline_ui.lanes.closed.contains(&k);
                    b.add(&format!("autoGroup{k}"),"row",(0,y,end,row),"",
                        &format!("background:linear-gradient(90deg,{}30,#19232f);border-left:4px solid {}",tint(t),tint(t)));
                    b.controls
                        .push((format!("autoGroup{k}"), s(&t["name"]).to_string()));
                    b.disclosure(17, y + 16, !closed, &tint(t));
                    b.text("title", (31, y + 3, left - 37, 25), s(&t["name"]));
                    b.text(
                        "muted",
                        (left + 12, y + 3, end - left - 28, 25),
                        &format!(
                            "{children} automation {}",
                            if children == 1 { "lane" } else { "lanes" }
                        ),
                    );
                }
            } else {
                break;
            }
        }
        if scrolled {
            let extent = layout.max + bottom - GRID;
            write!(b.html,"<div id='timeViewport' class='timeArea' style='left:{left}px;top:0;width:{view_width}px;height:{extent}px'><div class='nohit' style='position:absolute;height:1px;width:{hi}px'></div>").unwrap();
        }
        self.grid(b, &span, (first, count, skip), (grid_top, grid_end));
        if self.page == Arrange {
            let left_bound = at(n(&self.model["rangeStart"])).max(lo);
            let right_bound = at(n(&self.model["rangeEnd"])).min(hi);
            if right_bound > left_bound {
                let top = if retained { grid_top } else { self.grid_top() };
                b.add("timeRange","nohit",(left_bound,top,right_bound-left_bound,grid_end-top),"","background:#80c9ff27;border-left:1px solid #80c9ff;border-right:1px solid #80c9ff");
            }
            let track_rows: HashMap<_, _> = layout
                .list
                .iter()
                .filter(|r| r.lane.is_none() && r.y + r.h > grid_top && r.y < grid_end)
                .map(|r| {
                    let i = r.track.unwrap();
                    (id(&data[i]["id"]), (i, r.y + 3, r.h))
                })
                .collect();
            let light = self.light();
            let tempo = self.model["project"]["tempo"].as_f64().unwrap_or(120.);
            let mut sheets = small::Sheets::new(&self.sheets);
            for (order, c) in rows(&self.model["clips"]).iter().enumerate() {
                if c["view"] == "session" {
                    continue;
                }
                let Some(&(index, y, height)) = track_rows.get(&id(&c["trackId"])) else {
                    continue;
                };
                let k = id(&c["id"]);
                let beat = n(&c["startBeat"]);
                let l = at(beat).max(lo);
                let r = at(beat + n(&c["lengthBeats"])).min(hi);
                if r <= l {
                    continue;
                }
                let sticky = scrolled && r - l > 60;
                let color = tint(if id(&c["colourArgb"]) <= 0 {
                    &data[index]
                } else {
                    c
                });
                let ink = clip_ink(&color, light);
                // Chosen clips have a thicker frame above the title.
                let title = 19;
                let chosen = self.clip == k || self.group.contains(&k);
                let slip = self
                    .press
                    .as_ref()
                    .filter(|p| input::split(&p.target) == ("clip", k))
                    .and_then(|p| p.preview);
                let small = scrolled
                    && slip.is_none()
                    && !self.agent_clip(k)
                    && small::fits(c, r - l, self.zoom);
                if !small {
                    sheets.below(b, y + b.offset, l, r);
                    b.add(
                    &format!("clip{k}"),
                    if chosen {
                        "clip chosen"
                    } else {
                        "clip"
                    },
                    (l, y, (r - l - 1).max(2), height - 7),
                    // Padding and borders already consume 13 px. Avoid shaping
                    // a whole filename when even one glyph cannot fit.
                    if sticky || r - l <= 14 { "" } else { s(&c["name"]) },
                    &format!(
                        "background:linear-gradient(180deg,{color} 0px,{color} {title}px,{0} {title}px,{0} 100%);border-color:{color}99;opacity:{1};padding-right:{2}px",
                        ink.body,
                        if c["enabled"] == false {
                            "0.38"
                        } else if yes(&data[index]["muted"]) {
                            "0.55"
                        } else {
                            "1"
                        },
                        if self.agent_clip(k) && r - l >= 89 {
                            55
                        } else {
                            5
                        }
                    ),
                );
                }
                if sticky {
                    // Nest the name so it can follow the view inside its clip.
                    b.html.truncate(b.html.len() - "</div>".len());
                    let room = if self.agent_clip(k) && r - l >= 89 {
                        62
                    } else {
                        12
                    };
                    let name = s(&c["name"]);
                    // An upper bound for bold 11 px text at any font fallback.
                    let width = (r - l - 1 - room).min(name.chars().count() as i32 * 11 + 8);
                    write!(
                        b.html,
                        "<div id='name{k}' class='nohit' style='width:{}px'>{}</div></div>",
                        width,
                        esc(name)
                    )
                    .unwrap();
                    b.labels.push((k, l, r, width));
                }
                let shifted = slip.unwrap_or(0.);
                if let Some(delta) = slip {
                    b.add(
                        "",
                        "nohit",
                        (l + 1, y, (r - l - 2).max(1), 19),
                        &format!("Slip  {delta:+.2} beats"),
                        "background:#153338;color:#99ffdf;padding-left:5px;font-weight:700",
                    );
                }
                // Only the part of the source in the last peak snapshot is available mid-drag.
                let area = height - 30;
                let mut preview = preview::Preview::new(l, r, area);
                if c["type"] == "audio" {
                    let peaks = self.clip_peaks.get(k);
                    let length = n(&c["lengthBeats"]) * self.zoom;
                    let start = span.at(beat);
                    // Place bins from the clip start, so a new window agrees.
                    let stride = (length as i32 / 256).max(2);
                    let from = l - (l - start.floor() as i32).rem_euclid(stride);
                    for x in (from..r).step_by(stride as usize) {
                        let mut position =
                            ((x as f64 - start).max(0.) - shifted * self.zoom) / length;
                        if yes(&c["audio"]["looping"]) {
                            position = position.rem_euclid(1.);
                        }
                        if !(0.0..1.0).contains(&position) {
                            continue;
                        }
                        let idx = (position * peaks.len() as f64) as usize;
                        if let Some(v) = peaks.get(idx) {
                            let height = (f64::from(*v) * (area - 1) as f64 / 255.) as i32;
                            preview.bar(
                                x,
                                (area - 1) / 2 - height / 2,
                                stride,
                                height.max(1),
                                [ink.content[0], ink.content[1], ink.content[2], 215],
                            );
                        }
                    }
                }
                // Preserve chords and adapt the preview to this clip's actual pitch range.
                let notes = rows(&c["notes"]);
                let (low, high) = notes.iter().fold((127, 0), |(low, high), v| {
                    let pitch = id(&v["note"]);
                    (low.min(pitch), high.max(pitch))
                });
                let mut occupied = std::collections::HashSet::new();
                let seen = (span.beat(l as f64), span.beat(r as f64));
                for (a, z, note) in played(c, shifted, seen, 1. / self.zoom) {
                    let x = at(a).max(l);
                    let stop = (span.at(z).ceil() as i32).min(r);
                    if stop <= x {
                        continue;
                    }
                    let row = if low == high {
                        (area - 2) / 2
                    } else {
                        ((high - id(&note["note"])) * (area - 6) as i64 / (high - low)) as i32
                    };
                    if !occupied.insert((x, row)) {
                        continue;
                    }
                    let loud = note["velocity"].as_i64().unwrap_or(88).clamp(0, 127);
                    let [red, green, blue] = ink.content;
                    preview.bar(
                        x,
                        row,
                        stop - x,
                        (area / 16).clamp(2, 6),
                        [red, green, blue, (118 + loud) as u8],
                    );
                }
                if n(&c["periodBeats"]) * self.zoom >= 8. {
                    let period = n(&c["periodBeats"]);
                    let mut turn =
                        beat + period - (n(&c["trimBeats"]) + shifted).rem_euclid(period);
                    turn += ((seen.0 - turn) / period).ceil().max(0.) * period;
                    while turn < seen.1 {
                        let x = at(turn);
                        if x > l + 1 && x < r - 2 {
                            b.add(
                                "",
                                "nohit",
                                (x, y, 1, height - 7),
                                "",
                                "background:#0b142080",
                            );
                        }
                        turn += period;
                    }
                }
                let bars = if small {
                    std::mem::take(&mut preview.bars)
                } else {
                    preview.attach(b, y + 22);
                    vec![]
                };
                let mut fades = vec![];
                for (field, rising) in [("fadeInSeconds", true), ("fadeOutSeconds", false)] {
                    let wide = n(&c["audio"][field]) * tempo / 60. * self.zoom;
                    let whole = n(&c["lengthBeats"]) * self.zoom;
                    let edge = span.at(if rising {
                        beat
                    } else {
                        beat + n(&c["lengthBeats"])
                    });
                    let from = if rising { edge } else { edge - wide.min(whole) };
                    let wide = wide.min(whole).round();
                    if wide < 4. || area < 8 || from as i32 >= r || from + wide < l as f64 {
                        continue;
                    }
                    if small {
                        fades.push((from.round() as i32, wide as i32, rising));
                        continue;
                    }
                    // Shade what the fade takes away, under its line.
                    let (gone, line) = if rising {
                        (
                            format!("M0 0L{wide} 0L0 {area}Z"),
                            format!("M0 {area}L{wide} 0"),
                        )
                    } else {
                        (
                            format!("M0 0L{wide} 0L{wide} {area}Z"),
                            format!("M0 0L{wide} {area}"),
                        )
                    };
                    write!(b.html,"<svg class='nohit' viewBox='0 0 {wide} {area}' style='position:absolute;left:{}px;top:{}px;width:{wide}px;height:{area}px'><path d='{gone}' fill='#0b1420' fill-opacity='0.55' stroke='none'/><path d='{line}' fill='none' stroke='{color}' stroke-width='1.5'/></svg>",from.round(),y+20).unwrap();
                }
                let width = (r - l - 1).max(2);
                if small {
                    let at = (l, y + b.offset, width, height - 7);
                    let alpha = if c["enabled"] == false {
                        97
                    } else if yes(&data[index]["muted"]) {
                        140
                    } else {
                        255
                    };
                    b.small.push(small::Spot { key: k, order, at });
                    sheets.push(small::Face {
                        at,
                        color: small::rgb(&color),
                        body: small::rgb(&ink.body),
                        alpha,
                        border: if chosen { 2 } else { 1 },
                        bars,
                        fades,
                    });
                    continue;
                }
                if self.agent_clip(k) {
                    b.rect("agentFrame nohit", (l, y, width, height - 7));
                    if width >= 88 {
                        b.add(
                            "",
                            "agentBadge nohit",
                            (l + width - 53, y + 3, 49, 15),
                            "AGENT",
                            "",
                        );
                    }
                }
            }
            sheets.finish(b);
            b.html
                .push_str("<div id='clipHover' class='nohit' style='display:none'></div>");
        } else if self.page == Notes {
            if self.agent_clip(self.clip) {
                b.add(
                    "",
                    "nohit",
                    (left, self.grid_top(), end - left, 3),
                    "",
                    "background:#bc9aff",
                );
                b.add(
                    "",
                    "agentBadge nohit",
                    (end - 130, ruler + 4, 122, 21),
                    "AGENT IN CLIP",
                    "",
                );
            }
            let stop = (self.at(n(&self.clip()["lengthBeats"])) as i32).max(left);
            if stop < end {
                let grid = self.grid_top();
                b.rect("nohit beyond", (stop, grid, end - stop, bottom - grid));
            }
            if let Some(beat) = self.notes.paste_at {
                let x = self.at(beat) as i32;
                if x >= left && x < end {
                    b.add(
                        "",
                        "nohit",
                        (x, self.grid_top(), 1, bottom - self.grid_top()),
                        "",
                        "background:#a7c7ff",
                    );
                }
            }
            let place = |start: f64, stop: f64, pitch: i32| {
                let grid = self.grid_top();
                let y = grid + (self.top - pitch) * key;
                let x = (self.at(start) as i32).max(left);
                let r = (self.at(stop) as i32).min(end);
                (y >= grid && y < bottom && r > x).then_some((x, y + 1, (r - x).max(2), key - 2))
            };
            if self.timeline_ui.ghosts {
                let origin = self.origin();
                let seen = (
                    origin + self.start,
                    origin + self.beat(end as f64).min(n(&self.clip()["lengthBeats"])),
                );
                let others = rows(&self.model["clips"]).iter().filter(|c| {
                    c["type"] == "midi"
                        && c["view"] != "session"
                        && c["enabled"] != false
                        && c["trackId"] != self.clip()["trackId"]
                });
                for c in others {
                    let ink = tint(find(&self.model["tracks"], id(&c["trackId"])));
                    for (a, z, note) in played(c, 0., seen, 1. / self.zoom) {
                        if let Some(area) = place(a - origin, z - origin, id(&note["note"]) as i32)
                        {
                            b.add(
                                "",
                                "nohit ghostNote",
                                area,
                                "",
                                &format!("background:{ink}"),
                            );
                        }
                    }
                }
            }
            for (e, copy) in self.shown_events() {
                if e["type"] != "note" {
                    continue;
                }
                let k = id(&e["id"]);
                let pitch = id(&e["note"]) as i32;
                let beat = n(&e["beat"]);
                let Some(area) = place(beat, beat + n(&e["lengthBeats"]), pitch) else {
                    continue;
                };
                b.add(
                    &if copy {
                        String::new()
                    } else {
                        format!("note{k}")
                    },
                    if copy {
                        "nohit note chosen"
                    } else if self.notes.selected.contains(&k) {
                        "note chosen"
                    } else {
                        "note"
                    },
                    area,
                    &if area.2 >= 32 && key >= 14 {
                        tone(pitch)
                    } else {
                        String::new()
                    },
                    &if scale.is_some_and(|s| !s.has(pitch as i64))
                        && !self.notes.selected.contains(&k)
                    {
                        velocity_ink(n(&e["velocity"])) + ";border:2px solid #ff9d4d"
                    } else {
                        velocity_ink(n(&e["velocity"]))
                    },
                );
            }
            if let Some((beat, low, high)) = self.slice_line() {
                let (x, y) = (
                    self.at(beat) as i32,
                    self.grid_top() + (self.top - high as i32) * key,
                );
                b.rect(
                    "nohit sliceLine",
                    (x - 1, y, 2, (high - low + 1) as i32 * key),
                );
            }
            self.stretch_brace(b);
            self.lit_keys(b);
        }
        if self.page == Arrange || (self.page == Automation && !self.folded) {
            for line in &layout.list {
                let Some(index) = line.lane else { continue };
                let t = &lanes[index];
                let y = line.y;
                if y + line.h <= grid_top || y >= grid_end {
                    continue;
                }
                let ink = self.lane_ink(line);
                self.draw_curve(b, t, (y, line.h), false, &span, &ink);
                for c in rows(&self.model["automationClips"])
                    .iter()
                    .filter(|c| c["laneId"] == t["id"])
                {
                    let start = n(&c["startBeat"]);
                    let x = at(start).max(lo);
                    let r = at(start + n(&c["lengthBeats"])).min(hi);
                    if r <= x {
                        continue;
                    }
                    b.add(
                        &format!("autoclip{}", id(&c["id"])),
                        "region",
                        (x, y + 2, r - x, line.h - 4),
                        "",
                        &format!("background:{ink}1c;border-color:{ink}88"),
                    );
                    b.text("muted", (x + 6, y + 3, r - x - 12, 17), s(&c["name"]));
                    self.draw_curve(b, c, (y, line.h), true, &span, &ink);
                }
            }
        }
        if retained {
            b.html.push_str("</div></div>");
        }
        if self.page == Arrange && data.is_empty() && end - left >= 308 && bottom - GRID >= 155 {
            let width = (end - left - 26).min(466);
            let x = left + (end - left - width) / 2;
            let y = GRID + (bottom - GRID - 146) / 2;
            b.add("emptyStudio", "sheet", (x, y, width, 146), "", "");
            b.text(
                "cap",
                (x + 22, y + 12, width - 44, 23),
                "ARRANGEMENT    /    AUDIO + MIDI",
            );
            b.text(
                "sheetTitle",
                (x + 22, y + 39, width - 44, 32),
                "Add your first track",
            );
            b.button("startTrack", (x + 22, y + 89, 116, 34), "+ New track", true);
            if width >= 430 {
                b.button(
                    "startInstrument",
                    (x + 146, y + 89, 149, 34),
                    "Add instrument",
                    false,
                );
                b.button(
                    "startSamples",
                    (x + 303, y + 89, width - 325, 34),
                    "Browse samples",
                    false,
                );
            } else {
                b.button(
                    "startSamples",
                    (x + 147, y + 89, width - 165, 34),
                    "Samples",
                    false,
                );
            }
        }
        if self.page == Arrange && self.side() > 0 {
            self.inspector(b, end);
        }
        if self.expression_height() > 0 {
            self.expression_lane(b);
        }
        b.html.push_str(
            "<div id='cursor'><div class='cursorLine'></div><div class='cursorHandle'></div></div>",
        );
    }
    /// Bars, then beats, then the edit grid, each fainter and only with room.
    fn grid(
        &self,
        b: &mut PageMarkup,
        span: &Span,
        (first, count, skip): (i32, i32, f64),
        (top, end): (i32, i32),
    ) {
        const ROOM: f64 = 13.;
        let (bar, h) = (self.bar(), end - top);
        let beat = 4. / n(&self.model["project"]["timeSignatureDenominator"]).max(1.);
        let mut levels = vec![(skip, "grid")];
        if skip > bar && bar * span.zoom >= ROOM {
            levels.push((bar, "grid beat"));
        } else if skip == bar {
            if beat < bar && beat * span.zoom >= ROOM {
                levels.push((beat, "grid beat"));
            }
            if self.step < beat && self.step * span.zoom >= ROOM {
                levels.push((self.step, "grid step"));
            }
        }
        for i in first..first + count {
            for (level, (stride, class)) in levels.iter().enumerate() {
                for q in 0..(skip / stride - 1e-6).ceil() as i32 {
                    let offset = q as f64 * stride;
                    // A coarser level already drew this one.
                    let drawn = levels[..level].iter().any(|(wider, _)| {
                        let part = offset / wider;
                        (part - part.round()).abs() < 1e-6
                    });
                    let x = span.at(i as f64 * skip + offset).floor() as i32;
                    if !drawn && x >= span.lo && x < span.hi {
                        b.rect(class, (x, top, 1, h));
                    }
                }
            }
        }
    }
    fn span(&self) -> Span {
        if self.page == Notes || self.bottom() <= GRID {
            return Span {
                shift: self.left() as f64 - self.start * self.zoom,
                zoom: self.zoom,
                lo: self.left(),
                hi: self.end(),
            };
        }
        let ui = &self.timeline_ui;
        // Clips cut off by the window need their ends and names out of sight.
        let pad = ui.pad.0 + 240;
        Span {
            shift: 0.,
            zoom: self.zoom,
            lo: (ui.window_start - pad).max(0),
            hi: ui.window_start + self.end() - self.left() + pad,
        }
    }
    fn expression_lane(&self, b: &mut PageMarkup) {
        let left = self.left();
        let h = self.expression_height();
        let y = self.h - h - 31;
        b.add(
            "expression",
            "bar",
            (0, y, self.w, h),
            "",
            "border-top:1px solid #435068",
        );
        for (i, title) in ["Velocity", "CC", "Bend", "Pressure"].iter().enumerate() {
            b.add(
                &format!("express{i}"),
                if self.expression == i { "lit" } else { "tab" },
                (5, y + 5 + i as i32 * 29, left - 10, 25),
                if i == 1 { "" } else { title },
                "",
            );
            if i == 1 {
                b.add(
                    "",
                    "nohit tab",
                    (5, y + 34, left - 10, 25),
                    &format!("CC {}", self.cc),
                    if self.expression == 1 {
                        "color:#83f1d9"
                    } else if self.light() {
                        "color:#405974"
                    } else {
                        "color:#c9dae8"
                    },
                );
            }
        }
        let full = if self.expression == 2 { 16383. } else { 127. };
        let level = |v: f64| y + 6 + ((1. - v / full) * (h - 12) as f64) as i32;
        for q in 0..=4 {
            let class = if q == 2 {
                "nohit guide mid"
            } else {
                "nohit guide"
            };
            let line = y + 6 + (h - 12) * q / 4;
            b.rect(class, (left, line, self.w - left, 1));
        }
        let length = n(&self.clip()["lengthBeats"]);
        let bar = self.bar();
        let mut beat = (self.start / bar).ceil() * bar;
        while self.at(beat) < self.w as f64 && beat <= length && bar * self.zoom >= 6. {
            b.rect("grid", (self.at(beat) as i32, y + 1, 1, h - 1));
            beat += bar;
        }
        let stop = (self.at(length) as i32).max(left);
        if stop < self.w {
            b.rect("nohit beyond", (stop, y + 1, self.w - stop, h - 1));
        }
        let mut events: Vec<_> = self
            .shown_events()
            .into_iter()
            .map(|(e, _)| e)
            .filter(|e| self.expression_event(e))
            .collect();
        events.sort_by(|a, b| n(&a["beat"]).total_cmp(&n(&b["beat"])));
        for (i, e) in events.iter().enumerate() {
            let x = self.at(n(&e["beat"])) as i32;
            let notes = self.expression == 0;
            let k = id(&e["id"]);
            let value = if notes {
                self.velocity_of(self.clip, e) as f64
            } else {
                n(&e["value"])
            };
            let top = level(value);
            let near = notes && self.notes.near == Some(k);
            let chosen = notes && self.notes.selected.contains(&k);
            if !notes {
                // A controller holds its value until the next event.
                let next = events.get(i + 1).map_or(length, |v| n(&v["beat"]));
                let (l, r) = (x.max(left), (self.at(next) as i32).min(self.w));
                let rest = level(if self.expression == 2 { 8192. } else { 0. });
                let (from, to) = (top.min(rest), top.max(rest));
                b.rect("nohit held", (l, from, r - l, to - from));
                b.rect("nohit heldTop", (l, top, r - l, 2));
            }
            if x < left || x >= self.w {
                continue;
            }
            let ink = if chosen {
                "background:#f3bf6c".into()
            } else {
                velocity_ink(if notes { value } else { 100. })
            };
            if notes {
                let (bar, w) = if near { (x - 1, 5) } else { (x, 3) };
                b.add("", "nohit", (bar, top, w, y + h - 3 - top), "", &ink);
                // The note under the pointer is always numbered, the others where they have room.
                let clear = |o: &V| (self.at(n(&o["beat"])) as i32 - x).abs() >= 26;
                let room = events.get(i + 1).is_none_or(|o| clear(o))
                    && (i == 0 || events.get(i - 1).is_none_or(|o| clear(o)));
                if near || room {
                    let up = if top - y >= 20 { top - 18 } else { top + 5 };
                    b.text(
                        if near { "laneValue near" } else { "laneValue" },
                        (x + 5, up, 30, 14),
                        &(value as i64).to_string(),
                    );
                }
            }
            b.add(
                &format!("value{k}"),
                "dot",
                (x - 3, top - 4, 9, 9),
                "",
                if chosen { "background:#f3bf6c" } else { "" },
            );
        }
        // Each lane names its own ends.
        let ends = match self.expression {
            2 => ["+8191", "0", "-8192"],
            _ => ["127", "64", "0"],
        };
        for (i, text) in ends.iter().enumerate() {
            let line = y + 1 + (h - 16) * i as i32 / 2;
            b.text("laneScale", (self.w - 50, line, 38, 14), text);
        }
    }
    fn height_grip(&self, b: &mut PageMarkup, auto: bool, k: i64, y: i32, h: i32) {
        let key = if auto { "heightAuto" } else { "heightTrack" };
        let w = self.left();
        b.add(
            &format!("{key}{k}"),
            "rowGrip",
            (5, y + h - 6, w - 10, 6),
            "",
            "cursor:ns-resize",
        );
        b.add(
            "",
            "nohit",
            (w / 2 - 13, y + h - 4, 26, 2),
            "",
            "background:#5a6b80;border-radius:1px",
        );
    }

    /// Fit and Other parts, where an agent's strip leaves them room.
    pub(super) fn roll_tools(&self) -> bool {
        self.page == Notes
            && self.w >= if self.activity.is_object() { 900 } else { 420 }
            && self.clip()["type"] == "midi"
    }
    /// Where those buttons end and the footer's text begins.
    pub(super) fn roll_end(&self) -> i32 {
        if self.w >= 560 { 452 } else { 318 }
    }
    fn lane_ink(&self, line: &lane_layout::Row) -> String {
        let ink = line
            .track
            .map_or_else(|| "#75e1ce".into(), |i| tint(&self.model["tracks"][i]));
        if !self.light() {
            return ink;
        }
        let [r, g, b] = clip_ink(&ink, true).content;
        format!("#{r:02x}{g:02x}{b:02x}")
    }
    fn draw_lane(&self, b: &mut PageMarkup, t: &V, line: &lane_layout::Row) {
        let (left, end) = (self.left(), self.end());
        let (y, h, k) = (line.y, line.h, id(&t["id"]));
        let parent = line.track.map(|i| &self.model["tracks"][i]);
        let color = self.lane_ink(line);
        let inset = if parent.is_some() { 28 } else { 12 };
        let folded = self.page == Automation && self.folded;
        b.add(
            &format!("{}{k}", if folded { "expandLane" } else { "curve" }),
            "row",
            if folded {
                (0, y, end, h)
            } else {
                (left, y, end - left, h)
            },
            "",
            if self.light() {
                "border-bottom:1px solid #bacbd9"
            } else {
                "background:#101924;border-bottom:1px solid #273543"
            },
        );
        let (bed, edge) = if self.light() {
            ("#eef3f8", "#bacbd9")
        } else {
            ("#131d29", "#293341")
        };
        b.add(
            "",
            "nohit",
            (0, y, left - 1, h),
            "",
            &format!(
                "background:linear-gradient(90deg,{color}16,{bed});border-bottom:1px solid {edge}"
            ),
        );
        if parent.is_some() {
            b.add(
                "",
                "nohit",
                (12, y, 11, h / 2),
                "",
                &format!("border-left:2px solid {color}88;border-bottom:2px solid {color}88"),
            );
            b.add(
                "",
                "nohit",
                (12, y + h / 2, 2, h - h / 2),
                "",
                &format!("background:{color}33"),
            );
        }
        let name = s(&t["name"]);
        let kind = s(&t["target"]["kind"]).replace('_', " ");
        let label = if name.is_empty() { &kind } else { name };
        let room = left - inset - if folded { 7 } else { 60 };
        b.text("title", (inset, y + 4, room.max(20), 21), label);
        if folded {
            b.text(
                "muted",
                (left + 12, y + 4, end - left - 24, 24),
                &format!(
                    "{} points    /    Click to expand",
                    rows(&t["points"]).len()
                ),
            );
            return;
        }
        for q in 1..4 {
            b.rect(
                if q == 2 {
                    "nohit guide mid"
                } else {
                    "nohit guide"
                },
                (left, y + 6 + (h - 12) * q / 4, end - left, 1),
            );
        }
        let wide = left >= 100;
        if h >= 80 && wide {
            let detail = if parent.is_none() && kind == "tempo" {
                "Project"
            } else if self.page == Arrange {
                parent.map(|p| s(&p["name"])).unwrap_or(&kind)
            } else {
                &kind
            };
            b.add(
                "",
                "nohit",
                (inset, y + 25, left - inset - 50, 17),
                detail,
                "color:#93a5bb;font-size:11px",
            );
        }
        let foot = y + h - 29;
        if wide {
            // The scale the curve is drawn on, at its top, middle and bottom.
            for (value, top) in [(1., y + 1), (0.5, y + h / 2 - 7), (0., y + h - 16)] {
                b.text(
                    "laneScale",
                    (left - 58, top, 52, 14),
                    &curves::reading(t, value),
                );
            }
            b.add(
                &format!("laneNow{k}"),
                "nohit laneNow",
                (inset, foot, left - inset - 92, 22),
                &self
                    .lane_value(t, n(&self.transport["positionBeats"]))
                    .map_or(String::new(), |v| curves::reading(t, v)),
                &format!("color:{color}"),
            );
        }
        let options = format!("laneOptions{k}");
        let place = if wide {
            (left - 88, foot, 26, 21)
        } else {
            (inset, foot, left - inset - 8, 21)
        };
        b.icon(
            &options,
            "tab",
            place,
            (icons::MORE, 14, "soft"),
            "Lane options",
        );
        self.height_grip(b, true, k, y, h);
    }

    fn switches(&self, b: &mut PageMarkup, t: &V, x: i32, y: i32) {
        for (j, (key, field, label)) in [
            ("mute", "muted", "M"),
            ("solo", "soloed", "S"),
            ("arm", "recordArmed", "R"),
        ]
        .iter()
        .enumerate()
        {
            b.add(
                &format!("{key}{}", id(&t["id"])),
                if yes(&t[*field]) {
                    match j {
                        0 => "mutedSwitch",
                        2 => "danger",
                        _ => "soloSwitch",
                    }
                } else {
                    "switch"
                },
                (x + 33 * j as i32, y, 29, 23),
                label,
                "",
            );
        }
    }
    fn inspector(&self, b: &mut PageMarkup, x: i32) {
        b.rect("bar", (x, 96, self.side(), self.h - 96));
        let x = x + 15;
        b.text("cap", (x, 108, 210, 22), "INSPECTOR");
        if self.activity.is_object() {
            b.add("", "youBadge nohit", (x + 165, 111, 39, 17), "YOU", "");
        }
        b.text("title", (x, 134, 210, 26), s(&self.track()["name"]));
        b.button("rename", (x, 168, 95, 26), "Rename", false);
        b.button(
            "chain",
            (x + 100, 168, 105, 26),
            if self.pane() {
                "Device chain"
            } else {
                "Devices"
            },
            false,
        );
        if self.group.len() > 1 {
            b.text("cap", (x, 215, 210, 22), "SELECTION");
            b.text(
                "title",
                (x, 242, 210, 27),
                &format!("{} clips", self.group.len()),
            );
            for (i, (key, label)) in [
                ("duplicate", "Duplicate selection"),
                ("split", "Split at playhead"),
                ("join", "Join adjacent clips"),
                ("deleteclip", "Delete selection"),
            ]
            .into_iter()
            .enumerate()
            {
                b.button(key, (x, 286 + i as i32 * 36, 206, 29), label, false);
            }
            return;
        }
        if self.clip >= 0 {
            b.text("cap", (x, 215, 210, 22), "SELECTED CLIP");
            b.text("title", (x, 242, 210, 27), s(&self.clip()["name"]));
            b.text(
                "muted",
                (x, 271, 207, 19),
                &format!(
                    "{:.2} beats     \u{b7}     {}",
                    n(&self.clip()["lengthBeats"]),
                    s(&self.clip()["type"])
                ),
            );
            b.button("duplicate", (x, 304, 95, 27), "Duplicate", false);
            b.button("split", (x + 100, 304, 105, 27), "Split", false);
            if self.clip()["type"] == "midi" {
                b.button("notes", (x, 338, 95, 27), "Edit notes", false);
                b.button("quantize", (x + 100, 338, 105, 27), "Quantize", false);
            } else {
                let audio = &self.clip()["audio"];
                b.button("waveEdit", (x, 406, 205, 27), "Edit waveform", false);
                b.button(
                    "gain",
                    (x, 338, 95, 27),
                    &format!("{:+.1} dB", n(&audio["gainDb"])),
                    false,
                );
                b.button(
                    "cycle",
                    (x + 100, 338, 105, 27),
                    "Loop clip",
                    yes(&audio["looping"]),
                );
                b.button(
                    "fadein",
                    (x, 372, 95, 27),
                    &format!("In  {:.2}s", n(&audio["fadeInSeconds"])),
                    false,
                );
                b.button(
                    "fadeout",
                    (x + 100, 372, 105, 27),
                    &format!("Out  {:.2}s", n(&audio["fadeOutSeconds"])),
                    false,
                );
            }
        }
        let mut y = if self.clip >= 0 {
            if self.clip()["type"] == "audio" {
                445
            } else {
                392
            }
        } else {
            221
        };
        y = self.agent_inspector(b, x, y);
        // Beside other windows, the Device chain window is the one place for this.
        if self.pane() {
            return;
        }
        b.text("cap", (x, y, 200, 24), "DEVICE CHAIN");
        y += 28;
        self.chain_buttons(b, x, y, 206);
        y += 40;
        let devices = self.track_devices(self.track);
        for (slot, (i, _)) in devices.iter().enumerate() {
            if y + 28 > self.bottom() {
                break;
            }
            if y + 59 > self.bottom() && slot + 1 < devices.len() {
                b.button(
                    "slotRest",
                    (x, y, self.side() - 30, 26),
                    &format!("{} more", devices.len() - slot),
                    false,
                );
                break;
            }
            self.slot_row(b, *i, "_side", (x, y, self.side() - 30));
            y += 31;
        }
    }

    /// The master strip stays in view while the channels scroll.
    pub(super) fn master_width(&self) -> i32 {
        if self.mix["volume"].is_number() && self.w - self.mixer_side() >= 440 {
            146
        } else {
            0
        }
    }
    fn master_value(&self, field: &str) -> f64 {
        let held = if field == "pan" {
            "masterPan"
        } else {
            "masterFader"
        };
        self.press
            .as_ref()
            .filter(|p| p.target == held)
            .and_then(|p| p.preview)
            .unwrap_or_else(|| n(&self.mix[field]))
    }
    fn master_strip(&self, b: &mut PageMarkup) {
        if self.master_width() == 0 {
            return;
        }
        let h = self.mixer_height();
        let x = self.w - self.mixer_side() - self.master_width() + 7;
        let full = h + 177 + 27 * self.mixer_fx();
        b.rect("masterBed", (x - 7, 128, 146, self.h - 159));
        b.rect("row strip", (x, 132, 132, full));
        b.add("", "nohit", (x, 132, 132, 3), "", "background:#dce6f3");
        b.text("title", (x + 10, 139, 113, 29), "Master");
        let muted = yes(&self.mix["muted"]);
        b.add(
            "masterMute",
            if muted { "mutedSwitch" } else { "switch" },
            (x + 18, 177, 95, 23),
            if muted { "Muted" } else { "Mute" },
            "",
        );
        self.channel(
            b,
            x,
            h,
            &Channel {
                fader: "masterFader".into(),
                pan: "masterPan".into(),
                entry: "masterEntry".into(),
                meter: MASTER,
                ink: "#c9d8ea".into(),
                volume: self.master_value("volume"),
                balance: self.master_value("pan"),
            },
        );
        b.button("masterSound", (x + 9, 283 + h, 114, 25), "Sound", false);
    }
    pub(super) fn strip_value(&self, track: &V, field: &str) -> f64 {
        if let Some(p) = &self.press
            && let Some(value) = p.preview
        {
            let (what, id) = input::split(&p.target);
            if matches!(what, "fader" | "pan" | "vol" | "mixGain")
                && track["id"] == id
                && (what == "pan") == (field == "pan")
            {
                return value;
            }
        }
        n(&track[field])
    }
    fn mixer(&self, b: &mut PageMarkup) {
        b.text(
            "cap",
            (16, 101, (self.w - 424).min(315), 25),
            &format!("{} CHANNELS", rows(&self.model["tracks"]).len()),
        );
        b.button(
            "gainOpen",
            (self.w - 245, 100, 132, 24),
            self.gain.caption(),
            self.gain.caption() != "Gain staging",
        );
        b.adder("newtrack", (self.w - 104, 100, 90, 24), "+ Track");
        let h = self.mixer_height();
        for (j, t) in rows(&self.model["tracks"])
            .iter()
            .skip(self.scroll as usize)
            .enumerate()
        {
            let x = 11 + j as i32 * 138;
            if x >= self.w - self.mixer_side() - self.master_width() {
                break;
            }
            let k = id(&t["id"]);
            b.add(
                &format!("track{k}"),
                if self.track == k {
                    "sel strip"
                } else {
                    "row strip"
                },
                (x, 132, 132, h + 177 + 27 * self.mixer_fx()),
                "",
                "",
            );
            b.add(
                "",
                "nohit",
                (x, 132, 132, 3),
                "",
                &format!("background:{}", tint(t)),
            );
            let reserve = self.presence(b, k, x + 125, 146, true);
            if self.agent_track(k) {
                b.add("","nohit",(x,135,132,h+173+27*self.mixer_fx()),"","background:linear-gradient(180deg,#b18aff24,#8a64f309);border:1px solid #ad8eff88");
            }
            b.text("title", (x + 10, 139, 113 - reserve, 29), s(&t["name"]));
            self.switches(b, t, x + 18, 177);
            self.channel(
                b,
                x,
                h,
                &Channel {
                    fader: format!("fader{k}"),
                    pan: format!("pan{k}"),
                    entry: format!("gainEntry{k}"),
                    meter: k,
                    ink: tint(t),
                    volume: self.strip_value(t, "volume"),
                    balance: self.strip_value(t, "pan"),
                },
            );
            let count = self.mixer_fx() as usize;
            let devices = self.track_devices(k);
            for (slot, (i, _)) in devices.iter().take(count).enumerate() {
                let y = 314 + h + slot as i32 * 27;
                if slot + 1 == count && devices.len() > count {
                    b.button(
                        &format!("slotMore{k}"),
                        (x + 7, y, 118, 24),
                        &format!("{} more", devices.len() - slot),
                        false,
                    );
                } else {
                    self.slot_row(b, *i, "_mix", (x + 7, y, 118));
                }
            }
            if devices.len() < count {
                self.slot_key_button(
                    b,
                    &format!("slotAdd{k}"),
                    "emptySlot",
                    (x + 7, 314 + h + devices.len() as i32 * 27, 118, 24),
                    "+",
                    &format!("Add a device to {}", s(&t["name"])),
                );
            }
            b.button(
                &format!("chain{k}"),
                (x + 7, 283 + h, 70, 25),
                "Devices",
                false,
            );
            b.button(
                &format!("route{k}"),
                (x + 81, 283 + h, 44, 25),
                "I/O",
                false,
            );
        }
        self.master_strip(b);
        self.mixer_chain(b);
    }
    /// Pan, fader, meters and gain, the same on every strip.
    fn channel(&self, b: &mut PageMarkup, x: i32, h: i32, c: &Channel) {
        b.button(&c.pan, (x + 12, 211, 107, 25), &pan(c.balance), false);
        b.add(
            &c.fader,
            "item",
            (x + 18, 249, 70, h),
            "",
            "background:linear-gradient(90deg,#0a111b,#101c2b,#0a121d);border:1px solid #2d4054",
        );
        // The rail is drawn without a text node. Register its accessible value separately.
        b.controls.push((c.fader.clone(), db(c.volume)));
        let v = travel(c.volume);
        let cap_y = 249 + ((1. - v) * (h - 12) as f64).round() as i32;
        b.add(
            "",
            "nohit",
            (x + 42, 252, 4, h - 5),
            "",
            "background:#354357;border-radius:2px",
        );
        b.add(
            "",
            "nohit",
            (x + 42, cap_y + 5, 4, 249 + h - cap_y - 8),
            "",
            &format!("background:{};border-radius:2px", c.ink),
        );
        for db in [6i32, 0, -6, -12, -24, -48] {
            if h < 205 && !matches!(db, 0 | -12) {
                continue;
            }
            let py = 255
                + ((1. - (10f64.powf(db as f64 / 20.) / 2.).sqrt()) * (h - 12) as f64).round()
                    as i32;
            b.add("", "nohit", (x + 62, py, 4, 1), "", "background:#4e6179");
            b.text("scale", (x + 69, py - 7, 18, 14), &db.abs().to_string());
        }
        b.add(
            "",
            "nohit",
            (x + 24, cap_y + 5, 40, 12),
            "",
            "background:#030812aa;border-radius:5px",
        );
        b.add("", "nohit faderCap", (x + 26, cap_y, 36, 12), "", "");
        b.add(
            "",
            "nohit",
            (x + 27, cap_y + 5, 34, 2),
            "",
            "background:#344359",
        );
        // A live pan position marker keeps the balance legible at a glance.
        let px = x + 65 + (c.balance.clamp(-1., 1.) * 46.).round() as i32;
        b.add("", "nohit", (x + 18, 232, 94, 2), "", "background:#0c1927");
        b.add(
            "",
            "nohit",
            (px.min(x + 65), 232, (px - x - 65).abs() + 2, 2),
            "",
            &format!("background:{}", c.ink),
        );
        b.add(
            "",
            "nohit",
            (px - 1, 230, 4, 5),
            "",
            &format!("background:{};border-radius:2px", c.ink),
        );
        for (offset, channel) in [(95, "L"), (105, "R")] {
            write!(b.html,"<div class='box nohit' style='left:{}px;top:249px;width:8px;height:{h}px;background:#0a121b;border-radius:2px'><div id='peak{channel}{}'><div style='position:absolute;bottom:0;width:100%;height:{h}px;background:linear-gradient(0deg,#278b9b 0%,#74e8ce 80%,#ffbc72 94%,#ff8293 100%)'></div></div></div>",x+offset,c.meter).unwrap();
        }
        write!(b.html,"<div class='box nohit' style='left:{}px;top:244px;width:18px;height:3px;border-radius:1px'><div id='over{}'></div></div>",x+95,c.meter).unwrap();
        for db in [3, 6, 12, 18, 24, 36, 48] {
            if h < 120 && db < 12 {
                continue;
            }
            b.add(
                "",
                "nohit",
                (x + 95, 249 + h * db / 60, 18, 1),
                "",
                "background:#0e1520aa",
            );
        }
        b.button(&c.entry, (x + 9, 254 + h, 114, 24), &db(c.volume), false);
    }
    fn routing(&self, b: &mut PageMarkup) {
        let width = (self.w - 40).min(780);
        let height = (self.h - 60).min(610);
        let (x, y) = ((self.w - width) / 2, (self.h - height) / 2);
        let route = &self.route["current"];
        let track = find(&self.model["tracks"], id(&route["trackId"]));
        b.add(
            "dismiss",
            "",
            (0, 0, self.w, self.h),
            "",
            "background:#060a11b8",
        );
        b.add(
            "routemodal",
            "item",
            (x, y, width, height),
            "",
            "background:#1b2431",
        );
        b.text(
            "title",
            (x + 18, y + 10, width - 110, 32),
            &format!("Routing    /    {}", s(&track["name"])),
        );
        b.button(
            "dismissroute",
            (x + width - 80, y + 10, 65, 30),
            "Close",
            false,
        );
        let entries = rows(&self.route["endpoints"]);
        let name = |key: &V| {
            entries
                .iter()
                .find(|v| v["id"] == *key)
                .map(|v| s(&v["name"]))
                .unwrap_or("None")
        };
        for (i, (field, title)) in ROUTES.iter().enumerate() {
            let label = if i == 4 {
                title.to_string()
            } else {
                format!("{title}    /    {}", name(&route[*field]))
            };
            b.add(
                &format!("field{i}"),
                if i == self.route_field { "lit" } else { "item" },
                (x + 16, y + 56 + i as i32 * 37, width / 2 - 25, 32),
                &label,
                "",
            );
        }
        for (i, snd) in rows(&self.route["sends"]).iter().enumerate() {
            let py = y + 251 + i as i32 * 39;
            if py + 35 > y + height {
                break;
            }
            b.item(
                &format!("sendlevel{i}"),
                (x + 16, py, width / 2 - 112, 33),
                &format!(
                    "{:.0}%    {}",
                    100. * n(&snd["level"]),
                    name(&snd["destinationEndpointId"])
                ),
            );
            b.button(
                &format!("sendtoggle{i}"),
                (x + width / 2 - 91, py, 37, 33),
                "On",
                yes(&snd["enabled"]),
            );
            b.button(
                &format!("sendpos{i}"),
                (x + width / 2 - 50, py, 43, 33),
                if snd["position"] == "pre_fader" {
                    "Pre"
                } else {
                    "Post"
                },
                false,
            );
        }
        b.text(
            "cap",
            (x + width / 2 + 8, y + 50, width / 2 - 25, 24),
            "AVAILABLE ENDPOINTS",
        );
        for (row, (i, e)) in self.endpoints().iter().skip(self.route_scroll).enumerate() {
            let py = y + 82 + row as i32 * 36;
            if py + 32 > y + height - 10 {
                break;
            }
            b.item(
                &format!("endpoint{i}"),
                (x + width / 2 + 6, py, width / 2 - 20, 32),
                s(&e["name"]),
            );
        }
    }
    fn devices(&self, b: &mut PageMarkup) {
        if self.rack.panel.open {
            return self.draw_panel(b);
        }
        if self.kit.open {
            return self.draw_kit(b);
        }
        let mid = (self.w * 44 / 100).max(346);
        let right = self.w - mid - 24;
        if !self.docks.detached {
            b.button(
                "flowChain",
                (10, 106, (mid - 302).min(112), 27),
                if mid >= 394 { "Signal flow" } else { "Flow" },
                false,
            );
        }
        b.button(
            "nodeBrowser",
            (mid - 287, 106, 77, 27),
            "Racks",
            self.graph.active,
        );
        b.button("nodeSampler", (mid - 205, 106, 81, 27), "Sampler", false);
        b.button("browse", (mid - 119, 106, 109, 27), "+ Device", true);
        let mut y = 144;
        let mut index = 0;
        for t in rows(&self.model["tracks"]) {
            let k = id(&t["id"]);
            if index >= self.scroll {
                b.add(
                    &format!("track{k}"),
                    if self.track == k { "lit" } else { "item" },
                    (14, y, mid - 24, 30),
                    s(&t["name"]),
                    &if self.agent_track(k) {
                        "background:linear-gradient(90deg,#342a50,#252139);border-left:3px solid #b69aff;padding-right:103px".into()
                    } else {
                        format!("justify-content:flex-start;padding-left:12px;border-left:4px solid {}", tint(t))
                    },
                );
                let count = self.track_devices(k).len();
                if count > 0 && !self.agent_track(k) {
                    b.text("laneScale", (mid - 70, y, 48, 30), &count.to_string());
                }
                self.presence(b, k, mid - 18, y + 7, false);
                y += 34;
            }
            index += 1;
            if self.track == k {
                for (i, d) in rows(&self.model["devices"])
                    .iter()
                    .enumerate()
                    .filter(|(_, d)| id(&d["trackId"]) == k)
                {
                    if index >= self.scroll {
                        let height = if self.h < 540 { 43 } else { 62 };
                        if y + height > self.h - 31 {
                            break;
                        }
                        self.device_card(b, &format!("device{i}"), d, (29, y, mid - 179, height));
                        let by = y + (height - 30) / 2;
                        self.slot_power(b, i, "", mid - 145, by + 3);
                        b.button(&format!("open{i}"), (mid - 113, by, 68, 30), "Open", false);
                        self.slot_key_button(
                            b,
                            &format!("slotDrop{i}"),
                            "slotKey remove",
                            (mid - 38, by + 3, 24, 24),
                            "\u{d7}",
                            &format!("Remove {}", s(&d["name"])),
                        );
                        y += height + 5;
                    }
                    index += 1;
                }
            }
            if y >= self.h - 30 {
                break;
            }
        }
        if self.graph.active {
            self.graph_view(b, mid + 8, right);
        } else {
            self.rack_view(b, mid + 8, right);
        }
    }
    fn session(&self, b: &mut PageMarkup) {
        b.button("scene", (12, 105, 101, 28), "+ Scene", false);
        b.button("stopall", (120, 105, 94, 28), "Stop all", false);
        b.button("return", (221, 105, 166, 28), "Back to arrangement", false);
        if let Some(job) = rows(&self.model["recordings"]).first() {
            b.add(
                "perfFinish",
                "danger",
                (395, 105, 174, 28),
                if job["kind"] == "session.performanceCapture" {
                    "Finish capture"
                } else {
                    "Finish slot recording"
                },
                "",
            );
        } else if yes(&self.model["capture"]["performanceCapture"]) {
            b.button(
                "perfCapture",
                (395, 105, 174, 28),
                "Capture to Arrange",
                false,
            );
        }
        let model = &self.model["session"];
        for (i, t) in rows(&self.model["tracks"])
            .iter()
            .skip(self.scroll as usize)
            .enumerate()
        {
            let x = 158 + i as i32 * 156;
            if x >= self.w {
                break;
            }
            let tid = id(&t["id"]);
            let reserve = if self.activity.is_object() {
                20 * (i32::from(self.agent_track(tid)) + i32::from(self.track == tid))
            } else {
                0
            };
            b.add(
                &format!("stoptrack{tid}"),
                "item",
                (x, 145, 151, 32),
                s(&t["name"]),
                &format!(
                    "padding-left:26px;padding-right:{}px;border-top:2px solid {}",
                    reserve + 5,
                    if self.agent_track(tid) {
                        "#b598ff".to_string()
                    } else {
                        tint(t)
                    }
                ),
            );
            self.presence(b, tid, x + 144, 153, true);
            if self.agent_track(tid) || (self.activity.is_object() && tid == self.track) {
                b.add("","nohit",(x,179,151,self.h-214),"",if self.agent_track(tid){"background:linear-gradient(180deg,#ae83ff26,#ae83ff02);border-top:2px solid #bc9afe"}else{"background:linear-gradient(180deg,#67e8d020,#67e8d003);border-top:2px solid #67e8d0"});
            }
            b.add(
                "",
                "nohit",
                (x + 10, 158, 8, 8),
                "",
                "background:#aab6c5;border-radius:1px",
            );
        }
        for (j, sc) in rows(&model["scenes"])
            .iter()
            .skip(self.side_scroll as usize)
            .enumerate()
        {
            let scene = id(&sc["sceneIndex"]);
            let y = 183 + j as i32 * 58;
            if y >= self.h - 30 {
                break;
            }
            b.add(
                &format!("launch{scene}"),
                "control",
                (12, y, 139, 52),
                s(&sc["name"]),
                "justify-content:flex-start;padding-left:36px",
            );
            icons::draw(b, (12, y, 36, 52), 13, icons::PLAY, "go");
            for (i, t) in rows(&self.model["tracks"])
                .iter()
                .skip(self.scroll as usize)
                .enumerate()
            {
                let x = 158 + i as i32 * 156;
                if x >= self.w {
                    break;
                }
                let tid = id(&t["id"]);
                let slot = rows(&model["slots"])
                    .iter()
                    .find(|v| v["trackId"] == tid && v["sceneIndex"] == scene)
                    .unwrap_or(&V::Null);
                let k = id(&slot["clipId"]);
                if k < 0 {
                    b.add(
                        &format!("slot{tid}_{scene}"),
                        if yes(&slot["recording"]) {
                            "danger"
                        } else if yes(&slot["recordArmed"]) {
                            "lit"
                        } else {
                            "emptySlot"
                        },
                        (x, y, 151, 52),
                        if yes(&slot["recording"]) {
                            "Recording"
                        } else if yes(&slot["recordArmed"]) {
                            "Armed"
                        } else {
                            "+"
                        },
                        "",
                    );
                } else {
                    let colour = tint(t);
                    let playing = slot["state"] == "playing";
                    b.add(
                        &format!("fire{k}"),
                        "sceneClip",
                        (x, y, 151, 52),
                        s(&find(&self.model["clips"], k)["name"]),
                        &format!(
                            "border-left:4px solid {colour};color:{colour};background:{colour}{}",
                            if playing { "55" } else { "23" }
                        ),
                    );
                    if self.agent_clip(k) {
                        b.rect("agentFrame nohit", (x, y, 151, 52));
                    }
                    b.add(
                        "",
                        "nohit",
                        (x + 13, y + 32, 8, 8),
                        "",
                        &format!("background:{colour};border-radius:4px"),
                    );
                    b.text(
                        "muted",
                        (x + 27, y + 26, 112, 20),
                        if playing {
                            "Playing"
                        } else if slot["state"] == "queued" {
                            "Queued"
                        } else {
                            "Launch"
                        },
                    );
                }
            }
        }
    }
    fn commands(&self, b: &mut PageMarkup) {
        let width = (self.w - 48).min(670);
        let x = (self.w - width) / 2;
        let y = 60;
        let visible = ((self.h - y - 115) / 36).max(1) as usize;
        b.add(
            "cancel",
            "",
            (0, 0, self.w, self.h),
            "",
            "background:#070b13bd",
        );
        let items = self.matches();
        let lines = items.len().clamp(1, visible) as i32;
        b.add("modal", "sheet", (x, y, width, 85 + 36 * lines), "", "");
        b.text(
            "cap",
            (x + 20, y + 5, width - 40, 25),
            "COMMANDS     /     CTRL + K",
        );
        b.add(
            "entry",
            "item",
            (x + 14, y + 33, width - 28, 35),
            &format!("{}|", self.query),
            "background:#0f151e;color:#acead9",
        );
        let count = match items.len() {
            0 => "No results".into(),
            1 => "1 result".into(),
            n => format!("{n} results"),
        };
        let description = ["Search commands", self.query.as_str(), &count]
            .into_iter()
            .filter(|v| !v.is_empty())
            .collect::<Vec<_>>()
            .join(" / ");
        b.controls.push(("entry".into(), description));
        let first = self.choice.saturating_sub(visible - 1);
        for (row, (i, v)) in items.iter().skip(first).take(visible).enumerate() {
            let ty = y + 75 + row as i32 * 36;
            b.add(
                &format!("invoke{i}"),
                if self.choice == row + first {
                    "lit"
                } else {
                    "item"
                },
                (x + 14, ty, width - 28, 34),
                "",
                "",
            );
            b.controls.push((
                format!("invoke{i}"),
                format!("{} / {}", s(&v["group"]), s(&v["title"])),
            ));
            b.text("muted", (x + 25, ty, 148, 34), s(&v["group"]));
            b.text("title", (x + 177, ty, width - 205, 34), s(&v["title"]));
        }
        if items.is_empty() {
            b.text(
                "muted",
                (x + 23, y + 78, width - 40, 28),
                "No matching commands",
            );
        }
    }
    fn steps(&self, b: &mut PageMarkup) {
        if self.beat_grid().is_some() {
            return self.draw_beats(b);
        }
        if self.clip()["type"] != "midi" {
            return self.draw_beat_start(b);
        }
        let width = ((self.w - 145) / 16).max(18);
        b.icon(
            "prevsteps",
            "control",
            (14, 107, 34, 27),
            (icons::LEFT, 13, "soft"),
            "Earlier steps",
        );
        b.button(
            "step",
            (53, 107, 49, 27),
            &format!("1/{}", (4. / self.step) as i32),
            false,
        );
        b.icon(
            "nextsteps",
            "control",
            (107, 107, 31, 27),
            (icons::RIGHT, 13, "soft"),
            "Later steps",
        );
        let events = rows(&self.clip()["midiEvents"]);
        for i in 0..16 {
            let x = 144 + i * width;
            let beat = self.start + i as f64 * self.step;
            if beat >= n(&self.clip()["lengthBeats"]) {
                break;
            }
            let whole = beat.fract().abs() < 1e-6;
            b.text(
                if whole { "stepBeat whole" } else { "stepBeat" },
                (x, 106, width - 4, 29),
                &if whole {
                    format!("{}", beat as i64 + 1)
                } else {
                    let part = (beat.fract() / self.step).round() as i64 + 1;
                    format!("{}.{part}", beat as i64 + 1)
                },
            );
            for j in 0..((self.h - 169) / 34) {
                let pitch = self.top - j;
                if pitch < 0 {
                    break;
                }
                let y = 143 + j * 34;
                if i == 0 {
                    b.text("title", (25, y, 90, 29), &tone(pitch));
                }
                let event = events.iter().find(|e| {
                    e["type"] == "note"
                        && id(&e["note"]) == pitch as i64
                        && (n(&e["beat"]) - beat).abs() < 0.00001
                });
                let style = if event.is_some() {
                    "hot"
                } else if (i / 4) % 2 == 0 {
                    "cell strong"
                } else {
                    "cell"
                };
                let label = event.map(|e| e["velocity"].to_string()).unwrap_or_default();
                b.add(
                    &format!("cell{pitch}_{i}"),
                    style,
                    (x, y, width - 4, 29),
                    &label,
                    "",
                );
            }
        }
    }
    fn project(&self, b: &mut PageMarkup) {
        let project = &self.model["project"];
        let width = (self.w - 40).min(1080);
        let x = (self.w - width) / 2;
        let short = self.h < 520;
        let header = if short { 106 } else { 138 };
        let top = header + if short { 64 } else { 102 };
        let stride = ((self.h - top - 108) / 4).clamp(25, 52);
        let column = (width + 12) / 3;
        b.text(
            "sheetTitle",
            (x, header, width - 324, 34),
            s(&project["name"]),
        );
        b.text(
            "muted",
            (x, header + 32, width, 23),
            if s(&project["path"]).is_empty() {
                "Unsaved project"
            } else {
                s(&project["path"])
            },
        );
        b.button(
            "shortcuts",
            (x + width - 308, header + 2, 124, 32),
            "Shortcuts",
            false,
        );
        b.button(
            "recover",
            (x + width - 176, header + 2, 176, 32),
            "Recover project",
            false,
        );
        {
            for (i, (key, title)) in [
                ("projectLayouts", "Workspaces"),
                ("projectHistory", "Edit history"),
                ("projectHelp", "Studio guide"),
                ("recentProject", "Capture"),
                ("chatProject", "AI Chat"),
            ]
            .iter()
            .enumerate()
            {
                b.button(
                    key,
                    (
                        x + (width + 10) / 5 * i as i32,
                        self.h - 71,
                        (width + 10) / 5 - 10,
                        29,
                    ),
                    title,
                    false,
                );
            }
        }
        let groups = [
            (
                "PROJECT",
                [
                    (1, "New project"),
                    (2, "Open project"),
                    (3, "Save"),
                    (4, "Save as"),
                ],
            ),
            (
                "IMPORT AND EXPORT",
                [
                    (5, "Export audio"),
                    (9, "Export MIDI"),
                    (10, "Import DAWproject"),
                    (11, "Export DAWproject"),
                ],
            ),
            (
                "SETUP",
                [
                    (7, "Project settings"),
                    (8, "Collect files"),
                    (0x6000, "Preferences"),
                    (0x6001, "Audio settings"),
                ],
            ),
        ];
        for (i, (title, items)) in groups.into_iter().enumerate() {
            let left = x + column * i as i32;
            b.text("cap", (left, top, column - 12, 25), title);
            for (j, (code, label)) in items.into_iter().enumerate() {
                b.item(
                    &format!("cmd{code}"),
                    (left, top + 29 + stride * j as i32, column - 12, stride - 6),
                    label,
                );
            }
        }
    }
}
/// Balance as consoles print it: C, then 1 to 100 to either side.
pub(super) fn pan(v: f64) -> String {
    match (v.clamp(-1., 1.) * 100.).round() as i32 {
        0 => "C".into(),
        k if k < 0 => format!("{} L", -k),
        k => format!("{k} R"),
    }
}
/// Where a gain sits on a fader, from 0 at the bottom to 1 at +6 dB.
fn travel(gain: f64) -> f64 {
    (gain.clamp(0., 2.) / 2.).sqrt()
}
pub(super) fn db(v: f64) -> String {
    if v <= 0.0001 {
        "-inf dB".into()
    } else {
        format!("{:+.1} dB", 20. * v.log10())
    }
}
