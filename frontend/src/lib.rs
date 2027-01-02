// SPDX-License-Identifier: GPL-3.0-or-later
//! In-process desktop frontend. Only JSON messages and a borrowed BGRA frame
//! cross the ABI. Each surface owns one state and calls it only from its own worker thread.
use ruin::{Button, Damage, Document, Input, Pointer, User, Viewport, dom::NodeId};
use serde_json::{Value as V, json};
use std::{
    collections::HashMap,
    ffi::{CStr, CString, c_char},
    panic::{AssertUnwindSafe, catch_unwind},
};
mod agent_projects;
mod arrangement;
mod automation;
mod beats;
mod blend;
mod board;
mod browser;
mod buses;
mod chain;
mod clients;
mod collaboration;
mod console;
mod controllers;
mod curve;
mod curves;
mod devices;
mod docks;
mod eq;
mod finder;
mod flow;
mod forge;
mod gain;
mod gallery;
mod graph;
mod icons;
mod indexer;
mod input;
mod instrument;
mod kinds;
mod kit;
mod knob;
mod landing;
mod lane_layout;
mod library;
mod loading;
mod models;
mod modulation;
mod monolith;
mod monolith_scan;
mod music;
mod navigation;
mod notes;
mod notices;
mod parameters;
mod pattern;
mod plugins;
mod preferences;
mod preview;
mod project;
mod raster;
mod recent;
mod riff_page;
mod riffs;
mod roll;
mod runes;
mod sampler;
mod samples;
mod scales;
mod score;
mod score_edit;
#[cfg(test)]
mod score_tests;
mod session;
mod shell;
mod slots;
mod small;
mod sound;
mod source;
mod startup;
mod stones;
#[cfg(test)]
mod stones_tests;
mod studio;
#[cfg(test)]
mod tests;
mod thumbnails;
mod timeline;
mod velocity;
mod view;
mod visuals;
mod wave;
mod workshop;
#[cfg(test)]
mod workshop_tests;

fn rows(v: &V) -> &[V] {
    v.as_array().map(Vec::as_slice).unwrap_or_default()
}
fn s(v: &V) -> &str {
    v.as_str().unwrap_or_default()
}
fn n(v: &V) -> f64 {
    v.as_f64().unwrap_or_default()
}
fn id(v: &V) -> i64 {
    v.as_i64().unwrap_or(-1)
}
fn find(v: &V, k: i64) -> &V {
    rows(v)
        .iter()
        .find(|x| id(&x["id"]) == k)
        .unwrap_or(&V::Null)
}
fn yes(v: &V) -> bool {
    v.as_bool().unwrap_or_default()
}
fn esc(t: &str) -> String {
    t.replace('&', "&amp;")
        .replace('<', "&lt;")
        .replace('>', "&gt;")
        .replace('"', "&quot;")
        .replace('\'', "&#39;")
}
fn op(name: &str, args: V) -> V {
    json!({"op":name,"args":args})
}
fn cmd(code: i32) -> V {
    op("workspace.command", json!({"id":code}))
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
enum Page {
    Arrange,
    Session,
    Mix,
    Notes,
    Automation,
    Devices,
    Project,
    Steps,
    Sound,
    Browser,
}
use Page::*;
/// The host keeps the master outside the track list, under this id.
const MASTER: i64 = -2;
const ROUTES: [(&str, &str); 5] = [
    ("audioInputEndpointId", "Audio in"),
    ("audioOutputEndpointId", "Audio out"),
    ("midiInputEndpointId", "MIDI in"),
    ("midiOutputEndpointId", "MIDI out"),
    ("send", "Add send"),
];
const PAGES: [(Page, &str); 9] = [
    (Arrange, "Arrange"),
    (Session, "Session"),
    (Mix, "Mixer"),
    (Notes, "Piano roll"),
    (Automation, "Automation"),
    (Devices, "Devices"),
    (Project, "Project"),
    (Steps, "Steps"),
    (Sound, "Sound"),
];
#[derive(Clone)]
struct Press {
    preview: Option<f64>,
    scrollbar: Option<timeline::Bar>,
    target: String,
    x: f64,
    y: f64,
    revision: i64,
    origin: Option<f64>,
    edge: i8,
    clicks: i64,
    alt: bool,
    ctrl: bool,
}
pub struct Workspace {
    music: music::Music,
    sound: sound::Sound,
    board: shell::Board,
    flow: flow::Flow,
    timeline_ui: timeline::Timeline,
    performance: session::SessionTarget,
    wave: wave::Wave,
    notices: notices::Notices,
    toast: String,
    loading: loading::Loading,
    nav: navigation::Navigation,
    doc: Document,
    targets: HashMap<NodeId, String>,
    w: i32,
    h: i32,
    model: V,
    clip_peaks: preview::ClipPeaks,
    samples_on: HashMap<i64, Vec<usize>>,
    /// Clips painted together, in stacking order.
    small: Vec<small::Spot>,
    small_hot: Option<(i32, i32, i32, i32)>,
    sheets: small::Cache,
    song_pending: bool,
    transport: V,
    visuals: visuals::Visuals,
    dials: Vec<visuals::Dial>,
    external: V,
    activity: V,
    projects: agent_projects::Projects,
    meters: V,
    /// The master channel, metronome and undo state, sent with every frame.
    mix: V,
    gesture: Option<String>,
    eq: eq::Eq,
    /// Hosted devices whose separate process is late, refused or stopped.
    isolation: V,
    page: Page,
    track: i64,
    clip: i64,
    group: std::collections::BTreeSet<i64>,
    notes: notes::NoteEditor,
    expression: usize,
    cc: i64,
    start: f64,
    zoom: f64,
    step: f64,
    top: i32,
    scroll: i32,
    side_scroll: i32,
    press: Option<Press>,
    status: String,
    query: String,
    editing: Option<String>,
    gain_track: Option<i64>,
    prefs: Option<preferences::Preferences>,
    form: Option<project::Form>,
    route: V,
    route_field: usize,
    route_scroll: usize,
    context: Option<(i32, i32)>,
    menu: V,
    choice: usize,
    catalog: V,
    gallery: gallery::Gallery,
    params: V,
    docks: docks::Docks,
    graph: graph::Graph,
    rack: devices::Rack,
    slots: slots::Slots,
    kit: kit::Kit,
    browser: browser::Finding,
    beats: beats::Beats,
    clients: clients::Clients,
    controllers: controllers::Controllers,
    models: models::Models,
    providers: V,
    startup: V,
    console: console::Console,
    recent: recent::Recent,
    recorder: monolith::Recorder,
    stones: stones::Stones,
    riffs: riff_page::Machine,
    shop: workshop::Shop,
    score: score::Score,
    modulation: modulation::Modulation,
    plugins: plugins::Plugins,
    parameter_draft: parameters::Parameters,
    gain: gain::Gain,
    indexer: indexer::Indexer,
    library: library::Library,
    sounds: samples::Sounds,
    lane_menu: automation::LaneMenu,
    knob: Option<knob::Knob>,
    folded: bool,
    marker: i64,
    marker_beat: f64,
    studio: studio::Studio,
    device: V,
    rebuild: bool,
    dirty: bool,
    renderer: ruin::paint::cpu::Renderer,
    damage: Damage,
    strips: Vec<(i32, i32, i32, i32)>,
    frame: Vec<u8>,
}
impl Workspace {
    fn new() -> Self {
        Self {
            music: Default::default(),
            sound: Default::default(),
            board: Default::default(),
            flow: Default::default(),
            timeline_ui: Default::default(),
            performance: Default::default(),
            wave: Default::default(),
            notices: Default::default(),
            toast: String::new(),
            loading: Default::default(),
            nav: Default::default(),
            doc: Document::new(),
            targets: HashMap::new(),
            w: 0,
            h: 0,
            model: V::Null,
            clip_peaks: Default::default(),
            samples_on: HashMap::new(),
            small: vec![],
            small_hot: None,
            sheets: Default::default(),
            song_pending: false,
            transport: V::Null,
            visuals: Default::default(),
            dials: Vec::new(),
            external: V::Null,
            activity: V::Null,
            projects: Default::default(),
            meters: V::Null,
            mix: V::Null,
            gesture: None,
            eq: Default::default(),
            isolation: V::Null,
            page: Arrange,
            track: -1,
            clip: -1,
            group: Default::default(),
            notes: notes::NoteEditor::default(),
            expression: 0,
            cc: 1,
            start: 0.,
            zoom: 24.,
            step: 0.25,
            top: 75,
            scroll: 0,
            side_scroll: 0,
            press: None,
            status: String::new(),
            query: String::new(),
            editing: None,
            gain_track: None,
            prefs: None,
            form: None,
            route: V::Null,
            route_field: 0,
            route_scroll: 0,
            context: None,
            menu: V::Null,
            choice: 0,
            catalog: V::Null,
            gallery: Default::default(),
            params: V::Null,
            docks: Default::default(),
            graph: Default::default(),
            rack: Default::default(),
            slots: Default::default(),
            kit: Default::default(),
            browser: Default::default(),
            beats: Default::default(),
            clients: Default::default(),
            controllers: Default::default(),
            models: Default::default(),
            providers: V::Null,
            startup: V::Null,
            console: Default::default(),
            recent: Default::default(),
            recorder: Default::default(),
            stones: Default::default(),
            riffs: Default::default(),
            shop: Default::default(),
            score: Default::default(),
            modulation: Default::default(),
            plugins: Default::default(),
            parameter_draft: Default::default(),
            gain: Default::default(),
            indexer: Default::default(),
            library: Default::default(),
            sounds: Default::default(),
            lane_menu: Default::default(),
            knob: None,
            folded: false,
            marker: -1,
            marker_beat: 0.,
            studio: Default::default(),
            device: V::Null,
            rebuild: true,
            dirty: true,
            renderer: raster::renderer(),
            damage: Damage::Full,
            strips: vec![],
            frame: vec![],
        }
    }
    fn clip(&self) -> &V {
        find(&self.model["clips"], self.clip)
    }
    fn track(&self) -> &V {
        find(&self.model["tracks"], self.track)
    }
    fn bar(&self) -> f64 {
        let p = &self.model["project"];
        (n(&p["timeSignatureNumerator"]).max(1.) * 4. / n(&p["timeSignatureDenominator"]).max(1.))
            .max(0.125)
    }
    /// Whether the page is light enough to need dark ink on it.
    fn light(&self) -> bool {
        let base = id(&self.model["appearance"]["base"]);
        !matches!(s(&self.model["preferences"]["Theme"]), "" | "dark")
            && ((base >> 16) & 255) * 3 + ((base >> 8) & 255) * 6 + (base & 255) > 1400
    }
    fn expression_height(&self) -> i32 {
        if self.page == Notes && self.h >= 460 {
            125
        } else {
            0
        }
    }
    fn expression_event(&self, event: &V) -> bool {
        match self.expression {
            0 => event["type"] == "note",
            1 => event["type"] == "controlChange" && event["controller"] == self.cc,
            2 => event["type"] == "pitchBend",
            _ => event["type"] == "channelPressure",
        }
    }
    fn origin(&self) -> f64 {
        if self.page == Notes {
            n(&self.clip()["startBeat"])
        } else {
            0.
        }
    }
    fn end(&self) -> i32 {
        self.w - self.side()
    }
    fn beat(&self, x: f64) -> f64 {
        (self.start + (x - self.left() as f64) / self.zoom).max(0.)
    }
    fn at(&self, b: f64) -> f64 {
        self.left() as f64 + (b - self.start) * self.zoom
    }
    fn snap(&self, b: f64) -> f64 {
        (b / self.step).round() * self.step
    }
    fn target(&self, x: f64, y: f64) -> String {
        let mut node = self.doc.hit_test(x as f32, y as f32);
        while let Some(k) = node {
            if let Some(t) = self.targets.get(&k) {
                return self.small_at(x, y, t).unwrap_or_else(|| t.clone());
            }
            node = self.doc.tree().get(k).and_then(|v| v.parent());
        }
        String::new()
    }
    fn song_view(&self) -> Option<(f64, f64)> {
        let scope = &self.model["ost"];
        let (a, b) = (n(&scope["first"]), n(&scope["last"]));
        if !(a >= 0. && b > a && b < 10000000.) {
            return None;
        }
        let pad = (b - a) * 0.12;
        let start = (a - pad).max(0.);
        let zoom =
            ((self.end() - self.left() - 8).max(1) as f64 / (b + pad - start)).clamp(2., 512.);
        Some(((start * zoom).round() / zoom, zoom))
    }
    fn follow_song(&mut self) {
        if !self.song_pending
            || self.docks.detached
            || self.w <= 0
            || self.press.is_some()
            || self.editing.is_some()
            || self.page != Arrange
            || self.docks.manager
        {
            return;
        }
        self.song_pending = false;
        if let Some((start, zoom)) = self.song_view() {
            self.start = start;
            self.zoom = zoom;
            self.rebuild = true;
        }
    }
    fn snapshot(&mut self, mut data: V) {
        if self.board.role == shell::Role::Whole {
            self.clip_peaks.update(&mut data);
        }
        self.retain_events(&mut data);
        let concurrent = self.concurrent(&data);
        if concurrent {
            data["selection"] = self.model["selection"].clone();
            if self.compatible_press(&data)
                && let Some(p) = self.press.as_mut()
            {
                p.revision = id(&data["revision"]);
            }
        }
        // Drawing goes on while an earlier note is still being confirmed.
        if (self.roll_survives(&data) || self.dialog_press())
            && let Some(p) = self.press.as_mut()
        {
            p.revision = id(&data["revision"]);
        }
        let changed = self.model["project"]["path"] != data["project"]["path"]
            || self.model["project"]["open"] != data["project"]["open"];
        if changed {
            self.projects.open = false;
            self.flow = Default::default();
            self.music = Default::default();
            self.timeline_ui = Default::default();
            self.form = None;
            self.modulation = Default::default();
            self.console = Default::default();
            self.sound.forget();
            self.visuals.clear();
            self.recent = Default::default();
            self.studio.data = V::Null;
            self.close_gallery();
            self.rack = Default::default();
            self.slots = Default::default();
            self.kit = Default::default();
            self.notes.reset();
            self.enter(match self.board.role {
                shell::Role::Whole => Arrange,
                _ => self.page,
            });
            self.timeline_ui.position = None;
            self.marker = -1;
            self.graph = Default::default();
            self.zoom = 24.;
            if self.w > 0 {
                let end = rows(&data["clips"])
                    .iter()
                    .filter(|c| c["view"] != "session")
                    .map(|c| n(&c["startBeat"]) + n(&c["lengthBeats"]))
                    .fold(1., f64::max);
                let bars = n(&data["preferences"]["DefaultZoomViewBars"]);
                let extent = if bars >= 4. {
                    bars * n(&data["project"]["timeSignatureNumerator"]).max(1.) * 4.
                        / n(&data["project"]["timeSignatureDenominator"]).max(1.)
                } else {
                    end
                };
                self.zoom = ((self.end() - self.left() - 12) as f64 / extent).clamp(2., 24.);
            }
            self.track = -1;
            self.clip = -1;
            self.press = None;
            self.device = V::Null;
            self.params = V::Null;
            self.status.clear();
        }
        if self
            .press
            .as_ref()
            .is_some_and(|p| p.revision != id(&data["revision"]))
        {
            self.press = None;
            self.rack.panel.draft = None;
            self.status = "Project changed. Gesture cancelled.".into();
        }
        if self.model["revision"] != data["revision"] {
            self.context = None;
            self.graph.remove = false;
            self.route = V::Null;
            if self.music.open && !(concurrent && self.music.keep_draft()) {
                self.music = Default::default();
                self.status = "Project changed. Reopen Music to review the current content.".into();
            }
            // Project settings have an independent host-side draft guard. Keep
            // the draft and selection intact while unrelated agent edits arrive.
            if !(concurrent && self.form.as_ref().is_some_and(project::Form::settings))
                && self.form.take().is_some()
            {
                self.status = "Project changed. Reopen the panel to continue.".into();
            }
        }
        if self.model["revision"] != data["revision"]
            && self.editing.is_some()
            && !(concurrent && self.compatible_field(&data))
        {
            self.editing = None;
            self.status = "Project changed. Reopen the field to continue.".into();
        }
        if self.modulation.open && self.modulation.revision != id(&data["revision"]) {
            self.modulation = Default::default();
            self.status = "Project changed. Reopen Modulation to refresh links.".into();
        }
        if self.rack.panel.map.open {
            let zones = |model: &V| {
                rows(&model["devices"])
                    .iter()
                    .find(|d| d["devicePath"] == self.device)
                    .map(|d| d["sampleMap"].clone())
            };
            let next = zones(&data);
            if zones(&self.model) != next {
                self.rack.panel.map.remove = false;
                self.rack.panel.map.preview = None;
                self.press = None;
                if self.editing.as_deref() == Some("Sample zone value") {
                    self.editing = None;
                }
            }
            let count = next.as_ref().map_or(0, |v| rows(v).len());
            self.rack.panel.map.index = self.rack.panel.map.index.min(count.saturating_sub(1));
        }
        let scoped = data["ost"].is_object() && !self.docks.detached;
        let new_scope =
            scoped && (changed || self.model["ost"]["generation"] != data["ost"]["generation"]);
        if !scoped {
            self.song_pending = false;
        } else if new_scope || self.model["ost"]["focus"] != data["ost"]["focus"] {
            self.song_pending = true;
        }
        let shown = &data["automationShown"];
        if self.model["automationShown"].is_object()
            && shown.is_object()
            && self.model["automationShown"]["count"] != shown["count"]
        {
            self.timeline_ui.lanes.show = Some((id(&shown["lane"]), n(&shown["beat"])));
        }
        self.model = data;
        self.index_samples();
        self.show_automation();
        if self.page == Arrange
            && let Some(k) = self.timeline_ui.lanes.reveal
            && let Some(index) = rows(&self.model["tracks"])
                .iter()
                .position(|t| id(&t["id"]) == k)
        {
            self.reveal_track(index);
            self.timeline_ui.lanes.reveal = None;
        }
        let shown = self.clip;
        let sel = &self.model["selection"];
        let mut cid = id(&sel["clipId"]);
        let previous_group = self.group.len() > 1;
        self.group = rows(&sel["clipIds"]).iter().map(id).collect();
        if self.group.len() > 1 {
            self.group = rows(&self.model["clips"])
                .iter()
                .filter(|c| c["view"] != "session")
                .map(|c| id(&c["id"]))
                .filter(|key| self.group.contains(key))
                .collect();
            cid = if self.group.contains(&self.clip) {
                self.clip
            } else {
                self.group.first().copied().unwrap_or(-1)
            };
        } else if previous_group && cid < 0 {
            self.clip = -1;
            self.notes.reset();
        }

        if cid < 0 && id(&sel["trackId"]) >= 0 && id(&sel["trackId"]) != self.track {
            self.clip = -1;
            self.notes.reset();
        }
        if cid >= 0 && cid != self.clip && !find(&self.model["clips"], cid).is_null() {
            self.notes.reset();
            self.clip = cid;
        }
        if self.clip().is_null() {
            self.clip = -1;
            self.notes.reset();
        }
        if !self.notes.selected.is_empty() {
            let events = rows(&find(&self.model["clips"], self.clip)["midiEvents"]);
            let mut valid = std::collections::BTreeSet::new();
            for event in events {
                let k = id(&event["id"]);
                if event["type"] == "note" && self.notes.selected.contains(&k) {
                    valid.insert(k);
                }
            }
            self.notes.selected = valid;
        }
        let now = find(&self.model["clips"], self.clip).clone();
        self.notes.added(&now);
        self.notes.restored(&now);
        // A docked piano roll follows the selection made in other windows.
        let recentre = self.pane()
            && matches!(self.page, Notes | Steps)
            && self.clip != shown
            && self.press.is_none();
        let tid = id(&sel["trackId"]);
        if tid >= 0 {
            self.track = tid;
        }
        if self.clip >= 0 {
            self.track = id(&self.clip()["trackId"]);
        }
        if self.track().is_null() {
            self.track = rows(&self.model["tracks"])
                .first()
                .map_or(-1, |t| id(&t["id"]));
        }
        if changed
            || self.wave.clip.is_some_and(|key| {
                find(&self.model["clips"], key)["type"] != "audio" || key != self.clip
            })
        {
            self.wave = Default::default();
        }
        if new_scope {
            let track = id(&self.model["ost"]["track"]);
            if self.board.role == shell::Role::Whole
                && track >= 0
                && self.track == track
                && self.editing.is_none()
                && self.press.is_none()
            {
                self.switch(Devices);
            }
        }
        self.check_gallery();
        self.validate_graph();
        let pictures = rows(&self.model["devices"]).iter();
        self.slots
            .pictures
            .follow(pictures.map(|d| s(&d["picture"]).to_owned()).collect());
        if !rows(&self.model["devices"]).iter().any(|d| {
            d["devicePath"] == self.device && (id(&d["trackId"]) == self.track || self.kit_holds(d))
        }) {
            self.rack = Default::default();
            self.params = V::Null;
            self.device = V::Null;
        }
        if recentre {
            self.enter(self.page);
        }
        if self.press.is_none() {
            self.drop_drafts();
        }
        self.rebuild = true;
    }
    fn event(&mut self, mut data: V) -> V {
        self.strips.clear();
        let mut live_regions = None;
        let pulse = data["uiPulse"] != false;
        let defer_wheel = data["kind"] == "wheel" && yes(&data["deferPaint"]);
        let had_focus = self.nav.current.is_some();
        if !matches!(s(&data["kind"]), "wheel" | "drag") || self.dirty {
            self.timeline_ui.shift = false;
        }
        let hint_visible = self.nav.hover_ticks >= 12;
        let prior_edits = self.edit_tracks();
        let streaming = (data["kind"] == "snapshot" && self.concurrent(&data))
            || (data["kind"] == "tick" && (self.activity.is_object() || data["live"].is_object()));
        let telemetry = matches!(s(&data["kind"]), "snapshot" | "tick");
        let press = matches!(s(&data["kind"]), "down" | "key" | "blur");
        let mut response = V::Null;
        match s(&data["kind"]) {
            "accessibility" => return self.accessibility(),
            "accessFocus" | "accessPress" => response = self.access_event(&data),
            "startup" => {
                self.w = 450;
                self.h = 446;
                self.startup = data;
                self.rebuild = true;
                response = json!({"startup":true});
            }
            "startupHit" if self.startup.is_object() => {
                response = json!({"credits":self.target(n(&data["x"]),n(&data["y"]))=="credits"});
            }
            "loading" => self.loading_event(data),
            "toast" => {
                self.toast = s(&data["text"]).to_owned();
                self.rebuild = true;
            }
            "notice" => self.receive_notice(data),
            "plugins" | "pluginReport" => {
                if !self.plugins.data.is_object() {
                    self.press = None;
                }
                self.plugins.receive(data);
                self.rebuild = true;
            }
            "pluginClosed" if self.catalog.is_array() => {
                response = op("devices.catalog", json!({}));
            }
            "parameterDetection" => {
                self.parameter_draft.detected(&data);
                self.rebuild = true;
            }
            "themeChoices" => {
                if let Some(p) = self.prefs.as_mut() {
                    p.theme_choices(data);
                    self.rebuild = true;
                }
            }
            "parameterDraft" => {
                self.press = None;
                self.parameter_draft.receive(data);
                self.rebuild = true;
            }
            "parameterSaved" => {
                if self.parameter_draft.saved(&data) {
                    self.status = "Plug-in settings saved.".into();
                    if self.device.is_object() {
                        response = op(
                            "devices.listParameters",
                            json!({"devicePath":self.device,"assignedOnly":true}),
                        );
                    }
                }
                self.rebuild = true;
            }
            "gains" => {
                if !self.gain.visible {
                    self.press = None;
                }
                self.gain.receive(data);
                self.rebuild = true;
            }
            "models" => {
                self.models.receive(data);
                self.rebuild = true;
            }
            "controllers" => {
                self.press = None;
                self.controllers.receive(data);
                self.rebuild = true;
            }
            "providers" => {
                self.press = None;
                self.providers = data;
                self.rebuild = true;
            }
            "clients" => {
                self.press = None;
                self.clients.receive(data);
                self.rebuild = true;
            }
            "console" => {
                self.console.receive(data);
                self.rebuild = true;
            }
            "monolith" => {
                if yes(&data["inserted"]) {
                    self.switch(Devices);
                }
                // A docked instrument has the library, and the main window has the dialog.
                self.rebuild |= !self.pane() || self.shop.open;
                self.shop.receive(data.clone());
                if !self.pane() {
                    self.recorder.receive(data);
                }
            }
            "recent" => {
                self.recent.receive(data);
                self.rebuild = true;
            }
            "recentStatus" => {
                self.recent.status = s(&data["status"]).to_string();
                self.recent.playing = yes(&data["playing"]);
                self.rebuild = true;
            }
            "studio" => self.receive_studio(data),
            "indexProgress" => {
                self.indexer.receive(data);
                self.rebuild |= self.library.open;
            }
            "library" => {
                if self.library.open {
                    let scale = self.song_scale();
                    self.library.receive(data, &self.sounds, scale);
                } else {
                    self.kit_files(data);
                }
                self.rebuild = true;
            }
            "samples" => self.sounds_arrived(data),
            "preview" if self.page == Browser && !self.library.open => {
                self.browser_heard(n(&data["duration"]));
            }
            "places" => self.browser_places(data),
            "preview" => {
                let d = n(&data["duration"]);
                self.library.notice = if d > 0. {
                    format!("Preview   /   {d:.2} s")
                } else {
                    "Unable to preview this file.".into()
                };
                self.rebuild = true;
            }
            "flow" => {
                if data["source"].is_object() && data["source"] == self.flow_watch() {
                    if self.flow.receive(data) {
                        self.refresh_flow();
                    }
                } else {
                    return V::Null;
                }
            }
            "detached" => {
                self.form = None;
                self.prefs = None;
                self.route = V::Null;
                self.modulation = Default::default();
                self.console = Default::default();
                self.recent = Default::default();
                self.studio.data = V::Null;
                self.wave = Default::default();
                self.library.open = false;
                self.library.waiting = false;
                self.docks.detached = true;
                if let Some((page, _)) = PAGES.get(id(&data["page"]) as usize) {
                    self.switch(*page);
                }
            }
            "size" => {
                if self.page == Arrange && self.song_view() == Some((self.start, self.zoom)) {
                    self.song_pending = true;
                }
                self.w = id(&data["width"]) as i32;
                self.h = id(&data["height"]) as i32;
                if self.page == Devices && self.rack.panel.open {
                    self.panel_scroll(0);
                    self.rack.panel.draft = None;
                }
                self.rebuild = true;
                self.press = None;
            }
            "act" => response = self.action(s(&data["name"])),
            "riffDrop" => response = self.riff_drop(id(&data["track"]), n(&data["beat"])),
            "refresh" => {}
            "agentError" => self.project_error(s(&data["error"])),
            "agentLocate" => {
                self.projects.open = false;
                self.switch(Arrange);
                self.rebuild = true;
            }
            "snapshot" | "tick" => {
                self.project_status(&data);
                self.refresh_gallery();
                self.rebuild |= self.slots.pictures.update(&self.slots.framed);
                if pulse && !self.docks.detached && !self.pane() && self.press.is_none() {
                    self.rebuild |= self.projects.refresh();
                }
                let snapshot = data["kind"] == "snapshot";
                let change = ["playing", "recording", "loopEnabled"]
                    .iter()
                    .any(|k| data["transport"][*k] != self.transport[*k]);
                let moved = self.transport["positionBeats"] != data["transport"]["positionBeats"];
                self.transport = data["transport"].take();
                let levels_changed = matches!(self.page, Arrange | Mix)
                    && (self.meters["tracks"] != data["meters"]["tracks"]
                        || self.page == Mix && self.meters["master"] != data["meters"]["master"]);
                self.meters = data["meters"].take();
                let stone = &data["stone"];
                let at = stone[0].as_f64().or(stone.as_f64());
                let zone = stone[1].as_u64().map(|v| v as usize);
                let beat = stone[2].as_f64();
                self.stone_tick(at.unwrap_or(-1.), zone);
                self.riff_tick(beat.unwrap_or(-1.));
                self.score_tick();
                if data["isolation"].is_array() && self.isolation != data["isolation"] {
                    self.isolation = data["isolation"].take();
                    self.rebuild = true;
                }
                if data["mix"].is_object() && self.mix != data["mix"] {
                    self.mix = data["mix"].take();
                    self.rebuild |= self.page == Mix || !self.pane();
                }
                if !snapshot
                    && !self.dirty
                    && self.nav.hover_ticks < 11
                    && self.nav.current.is_none()
                    && self.doc.element_by_id("trackViewport").is_some()
                {
                    live_regions = Some((moved, levels_changed, self.control_bounds("cursor")));
                }
                let (sound, spectra) = (data["sound"].take(), data["spectra"].take());
                self.sound_read(&sound, &spectra, pulse);
                let heard = data["eq"].take();
                self.eq_read(&heard);
                if pulse && !self.docks.detached && !self.pane() && self.w >= 1050 {
                    self.visuals.meter(&self.meters["master"]);
                }
                if self.external != data["external"] {
                    self.external = data["external"].take();
                    self.rebuild = true;
                }
                if self.activity != data["live"] {
                    self.activity = data["live"].take();
                    self.rebuild = true;
                }
                if snapshot {
                    self.snapshot(data);
                    self.recall_solo();
                    if !self.timeline_ui.picked.is_empty() {
                        let tracks = rows(&self.model["tracks"]);
                        self.timeline_ui
                            .picked
                            .retain(|k| tracks.iter().any(|t| id(&t["id"]) == *k));
                    }
                    if let Some(track) = self.timeline_ui.after_create
                        && track >= 0
                    {
                        self.timeline_ui.after_create = None;
                        if self.track == track && !self.track().is_null() {
                            response = self.action("quickInstrument");
                        }
                    }
                    if response.is_null() {
                        response = self.slot_ready();
                    }
                    if response.is_null() {
                        response = self.kit_sync();
                    }
                } else if data["session"].is_object() {
                    for field in ["session", "recordings", "capture"] {
                        if data[field] != self.model[field] {
                            self.model[field] = data[field].take();
                            self.rebuild = true;
                        }
                    }
                }
                if response.is_null() {
                    response = self.browser_tick(snapshot);
                }
                if moved
                    && !self.rebuild
                    && self.press.is_none()
                    && yes(&self.transport["playing"])
                    && yes(&self.model["preferences"]["FollowPlayhead"])
                    && matches!(self.page, Arrange | Notes | Automation)
                {
                    let beat = n(&self.transport["positionBeats"]) - self.origin();
                    if beat >= 0. && (self.at(beat) >= self.end() as f64 || beat < self.start) {
                        self.start = (beat - self.bar() * 0.5).max(0.);
                        self.rebuild = true;
                    }
                }
                if change {
                    self.rebuild = true;
                }
                if pulse && self.timeline_ui.fade > 0 && self.press.is_none() {
                    self.timeline_ui.fade -= 1;
                    if self.timeline_ui.fade == 0
                        && yes(&self.model["preferences"]["MainViewScrollbarsAutoHide"])
                    {
                        self.rebuild = true;
                    }
                }
                let hint = pulse && !self.nav.hover.is_empty() && self.nav.hover_ticks < 12;
                if hint {
                    self.nav.hover_ticks += 1;
                }
                if response.is_null()
                    && !(self.rebuild
                        || self.sounding() != self.notes.heard.held
                        || moved
                        || levels_changed
                        || self.visuals.dirty
                        || self.eq.turn.is_some()
                        || hint && self.nav.hover_ticks == 12)
                {
                    return V::Null;
                }
            }
            "paste" if self.browser.typing() && self.editing.is_none() => {
                self.browser_paste(s(&data["text"]));
            }
            "paste" if self.editing.is_some() && self.notices.data.is_null() => {
                let room = 256usize.saturating_sub(self.query.chars().count());
                self.query.extend(
                    s(&data["text"])
                        .chars()
                        .filter(|c| !c.is_control())
                        .take(room),
                );
                self.rebuild = true;
                self.choice = 0;
            }
            "preferences" => self.receive_prefs(data),
            "form" | "formResult" => self.receive_form(data),
            "routing" => {
                if data["current"].is_object() {
                    self.route = data;
                    self.route_field = 0;
                    self.route_scroll = 0;
                } else {
                    self.status = "Routing is unavailable for this track.".into();
                }
                self.rebuild = true;
            }
            "menu" => {
                self.menu = data["entries"].take();
                self.choice = 0;
                self.editing = Some("Commands".into());
                self.query.clear();
                self.rebuild = true;
            }
            "reply" => {
                if data["op"] == "clips.addMidiEvents" {
                    self.notes.added(&data["value"]);
                }
                if let Some(e) = data["error"].as_str() {
                    self.drop_drafts();
                    self.notes.give_up();
                    self.status = e.into();
                    self.slots.after = None;
                    self.timeline_ui.new_bus = false;
                    if data["op"] == "tracks.create" {
                        self.timeline_ui.after_create = None;
                    }
                    if matches!(s(&data["op"]), "devices.catalog" | "devices.add") {
                        self.close_gallery();
                    }
                    if self.music.open {
                        self.music.status = e.into();
                    }
                    if self.modulation.open {
                        self.modulation.status = e.into();
                    }
                } else {
                    match s(&data["op"]) {
                        "grooves.list" | "chordTrack.get" | "trackPresets.list"
                        | "chordTrack.detect" => self.music.receive(&data),
                        "tracks.applyPreset"
                        | "tracks.createFromPreset"
                        | "grooves.upsert"
                        | "chordTrack.replaceProgression"
                        | "chordTrack.sendToTrack"
                        | "chordTrack.ensure"
                        | "clips.update"
                            if self.music.open =>
                        {
                            self.music = Default::default();
                            if data["op"] == "tracks.createFromPreset" {
                                self.track = id(&data["value"]["trackId"]);
                            }
                            self.status = "Changes applied.".into();
                        }
                        "workspace.curve" => response = self.curve_reply(&data),
                        "tracks.group" | "batch.apply" => response = self.bus_ready(&data),
                        key if key.starts_with("mods.") || key.starts_with("macros.") => {
                            if data["devicePath"] == self.device {
                                self.modulation.receive(&mut data);
                            }
                        }
                        // The host also sends this unasked, after undo, for a device named in it.
                        "devices.setParameter"
                            if data["devicePath"].is_null()
                                || data["devicePath"] == self.device =>
                        {
                            let at = rows(&self.params)
                                .iter()
                                .position(|v| v["index"] == data["value"]["index"]);
                            if let Some(k) = at {
                                self.params[k] = data["value"].take();
                                self.eq_settled(k);
                            }
                        }
                        "devices.openEditor" if data["value"]["accepted"] == false => {
                            self.status =
                                "No window opened. The plug-in may still be loading.".into();
                        }
                        "devicePresets.list" => self.rack.data = data["value"].take(),
                        "sidechains.get" | "sidechains.set" => {
                            self.rack.data = if data["op"] == "sidechains.set" {
                                data["value"]["sidechain"].take()
                            } else {
                                data["value"].take()
                            };
                            self.rack.source = rows(&self.rack.data["supportedTypes"])
                                .iter()
                                .position(|t| *t == self.rack.data["type"])
                                .unwrap_or(0);
                        }
                        "racks.remove" | "chains.remove" => {
                            self.graph_action("nodeBack", 0);
                        }
                        "devices.add"
                        | "devices.addSampler"
                        | "devices.replace"
                        | "devices.applyPreset" => {
                            self.graph = Default::default();
                            if data["op"] != "devices.applyPreset" {
                                self.device = data["value"]["devicePath"].take();
                            }
                            self.close_gallery();
                            self.rack = Default::default();
                            self.params = data["parameters"].take();
                            self.side_scroll = 0;
                            if self.params.is_null() {
                                self.status = "Select the device to refresh its controls.".into();
                            }
                        }
                        "devices.catalog" if self.page == Browser => {
                            self.browser_catalog(data["value"].take());
                        }
                        "devices.catalog" => self.gallery_reply(&mut data),
                        "devices.listParameters" => {
                            self.params = data["value"].take();
                            self.eq_drop();
                        }
                        "clips.createMidi" | "clips.duplicate" | "clips.loadSample" => {
                            self.group.clear();
                            self.notes.reset();
                            self.clip = id(&data["value"]["id"])
                        }
                        "tracks.create" => {
                            self.track = id(&data["value"]["id"]);
                            self.clip = -1;
                            self.group.clear();
                            self.notes.reset();
                            if self.timeline_ui.after_create == Some(-1) {
                                self.timeline_ui.after_create = Some(self.track);
                            }
                            let count = rows(&self.model["tracks"]).len() as i32;
                            let capacity = match self.page {
                                Mix => self.mixer_channels(),
                                Arrange => {
                                    self.timeline_ui.lanes.reveal = Some(self.track);
                                    count + 1
                                }
                                _ => count + 1,
                            };
                            self.scroll = (count + 1 - capacity).max(0);
                        }
                        _ => {}
                    }
                }
                if data["op"] == "devices.listParameters" {
                    response = self.kit_follow();
                }
                if data["op"] == "project.setLoopRange"
                    && std::mem::take(&mut self.score.looping)
                    && data["error"].is_null()
                {
                    response = op("transport.setLoopEnabled", json!({"enabled":true}));
                }
                self.rebuild = true;
            }
            _ => {
                let undo = data["kind"] == "key"
                    && yes(&data["ctrl"])
                    && !yes(&data["shift"])
                    && data["key"] == "z";
                if undo && self.turning() {
                    // Undo in the middle of a spin takes back the spin.
                    self.notes.turn = None;
                    self.rebuild = true;
                } else {
                    response = self.interact(&data);
                }
            }
        }
        if telemetry && response.is_null() {
            response = self.turn_tick();
            if response.is_null() {
                response = self.eq_rest(false);
            }
        } else if press && response.is_null() {
            response = self.settle_turn();
            if response.is_null() {
                response = self.eq_rest(true);
            }
        }
        // A live drag that ended without its release asks the host for the old value.
        if let Some(held) = &self.gesture
            && self.press.as_ref().is_none_or(|p| &p.target != held)
            && !response["op"].is_string()
        {
            self.gesture = None;
            response["op"] = json!("workspace.gesture");
            response["args"] = json!({"cancel":true});
        }
        self.hear(&mut response);
        self.riff_hear(&mut response);
        if hint_visible || (self.rebuild && !self.timeline_ui.reanchor) {
            self.timeline_ui.shift = false;
        }
        let edits = self.edit_tracks();
        if prior_edits != edits {
            response["editingTracks"] = json!(edits);
        }
        // Adjacent wheel updates keep their individual deltas, anchors and
        // modifiers. Only the intermediate document rebuilds are redundant.
        if defer_wheel && response.is_null() {
            return V::Null;
        }
        self.follow_song();
        if self.w > 0 && self.h > 0 {
            let viewport = Viewport {
                width: self.w as f32,
                height: self.h as f32,
                auto_height: false,
            };
            let new_timeline = self.rebuild && matches!(self.page, Arrange | Automation);
            if new_timeline {
                if !std::mem::take(&mut self.timeline_ui.reanchor) {
                    self.timeline_ui.shift = false;
                }
                self.prepare_tracks();
            }
            let update_live = self.rebuild || telemetry;
            if self.rebuild {
                self.refresh_gallery();
                self.stone_sync();
                let page = self.page_markup();
                response["consoleVisible"] = json!(self.console.data.is_object());
                response["sessionVisible"] = json!(self.page == Session);
                response["soundVisible"] = json!(self.page == Sound);
                response["loadsVisible"] = json!(self.sound.loads);
                response["flowWatch"] = self.flow_watch();
                response["stoneWatch"] = self.stone_watch();
                response["eqWatch"] = self.eq_watch();
                if !streaming
                    || !self.nav.current.as_ref().is_some_and(|name| {
                        let before = self.nav.items.iter().find(|(key, _)| key == name);
                        before.is_some()
                            && before == page.controls.iter().find(|(key, _)| key == name)
                    })
                {
                    self.nav.current = None;
                }
                self.board.sheets = page.sheets;
                self.dials = page.dials;
                self.small = page.small;
                self.small_hot = None;
                self.slots.framed = page.framed;
                self.nav.items = page.controls;
                self.nav.hover.clear();
                self.doc = Document::from_html("workspace.html", &page.html);
                for (index, image) in page.previews.into_iter().enumerate() {
                    self.doc.set_image(&format!("clip{index}.png"), image);
                }
                self.refresh_flow();
                self.stone_attach();
                self.update_loading();
                if self.catalog.is_array() {
                    self.gallery.pictures.attach(&mut self.doc, "editor");
                }
                self.slots.pictures.attach(&mut self.doc, "chain");
                self.targets = page
                    .targets
                    .into_iter()
                    .filter_map(|name| self.doc.element_by_id(&name).map(|k| (k, name)))
                    .collect();
                self.timeline_ui.labels = page
                    .labels
                    .into_iter()
                    .filter_map(|(k, l, r, width)| {
                        let node = self.doc.element_by_id(&format!("name{k}"))?;
                        Some(timeline::Label { node, l, r, width })
                    })
                    .collect();
                self.rebuild = false;
                self.timeline_ui.now.clear();
                self.dirty = true;
                self.sound_fresh();
            }
            if self.page == Sound && self.board.sheets.is_empty() && update_live {
                self.sound_text(self.dirty);
            }
            if update_live {
                self.live();
            }
            if new_timeline {
                self.doc.update(viewport);
                self.position_tracks();
                self.damage = Damage::Full;
            }
            if streaming && self.nav.current.is_some() && self.dirty {
                self.doc.update(viewport);
                if !self
                    .nav
                    .current
                    .as_ref()
                    .is_some_and(|name| self.visible_control(name))
                {
                    self.nav.current = None;
                }
            }
            self.draw_navigation();
            let damage = self.doc.update(viewport);
            if damage != Damage::None {
                // On an unchanged timeline, live() only moves the playhead,
                // counter and header meters. Their bounds stay independent of
                // the scroll offset. Other changes require a normal paint.
                if !self.dirty
                    && let Some((moved, levels, previous)) = live_regions
                {
                    if moved {
                        for name in ["counter", "clock"] {
                            self.strips.extend(self.control_bounds(name));
                        }
                        let current = self.control_bounds("cursor");
                        self.strips.extend(previous);
                        if current != previous {
                            self.strips.extend(current);
                        }
                    }
                    for name in std::mem::take(&mut self.timeline_ui.read) {
                        self.strips.extend(self.control_bounds(&name));
                    }
                    if levels && self.page == Arrange {
                        self.strips.push((
                            0,
                            view::GRID,
                            self.left().min(self.w),
                            self.bottom() - view::GRID,
                        ));
                    }
                }
                if !self.dirty
                    && self.page == Sound
                    && telemetry
                    && self.nav.hover_ticks < 11
                    && self.nav.current.is_none()
                {
                    self.sound_strips();
                }
                self.damage = if self.dirty {
                    Damage::Full
                } else {
                    raster::damage(damage)
                };
                self.dirty = true;
            }
            if self.dirty || self.visuals.dirty {
                response["paint"] = json!(true);
            }
        }
        if had_focus && self.nav.current.is_none() {
            response["focus"] = json!("MAGDA");
        }
        if response["op"].is_string() {
            response["revision"] = self.model["revision"].clone();
        }
        response
    }
    fn control_bounds(&self, name: &str) -> Option<(i32, i32, i32, i32)> {
        let Some(node) = self.doc.element_by_id(name) else {
            let (x, y, w, h) = self.small_bounds(name)?;
            let (l, t) = (x.max(0), y.max(0));
            let (w, h) = ((x + w).min(self.w) - l, (y + h).min(self.h) - t);
            return (w > 0 && h > 0).then_some((l, t, w, h));
        };
        let r = self.doc.element_rect(node)?;
        let x = (r.x.floor() as i32).max(0);
        let y = (r.y.floor() as i32).max(0);
        let end = ((r.x + r.w).ceil() as i32).min(self.w);
        let bottom = ((r.y + r.h).ceil() as i32).min(self.h);
        (end > x && bottom > y).then_some((x, y, end - x, bottom - y))
    }
    fn render(&mut self) -> Option<&[u8]> {
        let mut painted = vec![];
        if self.dirty {
            let dy = self.scroll - self.timeline_ui.painted_scroll;
            let dx = self.start_px() - self.timeline_ui.painted_start;
            let (bottom, width) = (self.bottom(), self.end() - self.left());
            let slide = std::mem::take(&mut self.timeline_ui.shift)
                && (dx != 0 || dy != 0)
                && self.end() > 10
                && dy.abs() < bottom - view::GRID - 10
                && dx.abs() < width - 10
                // Automation rows shade and label the full width.
                && (dx == 0 || self.page == Arrange)
                && self.zoom == self.timeline_ui.painted_zoom
                && self.frame.len() == self.w as usize * self.h as usize * 4;
            if slide && let Some((x, y, w, h)) = self.control_bounds("loadingToggle") {
                // The loading card is pinned to the window. Repair its current
                // position and the copy that shifting the frame will leave.
                let (l, t) = (x.min(x - dx).max(0), y.min(y - dy).max(timeline::RULER));
                let r = (x + w).max(x + w - dx).min(self.end());
                let b = (y + h).max(y + h - dy).min(bottom);
                if r > l && b > t {
                    self.strips.push((l, t, r - l, b - t));
                }
            }
            self.timeline_ui.painted_scroll = self.scroll;
            self.timeline_ui.painted_start = self.start_px();
            self.timeline_ui.painted_zoom = self.zoom;
            if slide {
                self.reuse_frame(dx, dy);
            }
            self.timeline_ui.unhovered.clear();
            painted = self.cover_dials();
            let (frame, engine) = self.doc.current_with_engine()?;
            self.renderer.set_backdrop(ruin::style::values::Color::rgba(
                16. / 255.,
                20. / 255.,
                27. / 255.,
                1.,
            ));
            let ranges = match &self.damage {
                Damage::Paint(p) => Some(p.as_slice()),
                _ => None,
            };
            if !self.strips.is_empty() {
                for (x, y, w, h) in self.strips.drain(..) {
                    self.renderer
                        .set_view((w as u32, h as u32), (x as f32, y as f32));
                    let img = self.renderer.render(&frame.display_list, engine, None);
                    raster::copy_strip(&mut self.frame, self.w, x, y, w, &img.pixels);
                }
                self.renderer.clear_view();
            } else {
                let img = self.renderer.render(&frame.display_list, engine, ranges);
                if img.width != self.w as u32 || img.height != self.h as u32 {
                    return None;
                }
                self.frame.clone_from(&img.pixels);
                for p in self.frame.chunks_exact_mut(4) {
                    p.swap(0, 2);
                }
            }
        }
        if self.dirty && !self.dials.is_empty() {
            self.shade_dials(&painted);
        }
        if self.dirty || self.visuals.dirty {
            self.shade();
            self.visuals.dirty = false;
            self.dirty = false;
        }
        Some(&self.frame)
    }
}

// A null return ends the session. Never let an unwind cross a native stack frame.
#[unsafe(no_mangle)]
pub extern "C" fn magda_ui_create(version: i32) -> *mut shell::Shell {
    if version != 2 {
        return std::ptr::null_mut();
    }
    catch_unwind(|| {
        let mut ui = Box::new(shell::Shell::new());
        ui.start();
        Box::into_raw(ui)
    })
    .unwrap_or_default()
}
/// # Safety
/// State must be a live handle returned by create, exclusively held until return.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn magda_ui_destroy(state: *mut shell::Shell) {
    if !state.is_null() {
        let _ = catch_unwind(AssertUnwindSafe(|| drop(unsafe { Box::from_raw(state) })));
    }
}
/// # Safety
/// State is exclusive and input is NUL-terminated UTF-8. Copy the result before the next call.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn magda_ui_event(
    state: *mut shell::Shell,
    input: *const c_char,
) -> *const c_char {
    let (Some(ui), false) = (unsafe { state.as_mut() }, input.is_null()) else {
        return std::ptr::null();
    };
    let reply = catch_unwind(AssertUnwindSafe(|| {
        let reply =
            ui.event(serde_json::from_slice(unsafe { CStr::from_ptr(input) }.to_bytes()).ok()?);
        if reply.is_null() {
            Some(CString::default())
        } else {
            CString::new(reply.to_string()).ok()
        }
    }));
    catch_unwind(AssertUnwindSafe(|| {
        ui.result = match reply {
            Ok(Some(text)) => {
                ui.good(false);
                text
            }
            failed => ui.fault(false, &cause(failed.err()))?,
        };
        Some(ui.result.as_ptr())
    }))
    .ok()
    .flatten()
    .unwrap_or_default()
}
// The host ends the session on null. One panic answers with a reply it can
// carry on from, and null is kept for faults that keep coming.
fn cause(panic: Option<Box<dyn std::any::Any + Send>>) -> String {
    let Some(panic) = panic else {
        return "The interface could not answer.".into();
    };
    panic
        .downcast_ref::<&str>()
        .map(|text| (*text).to_owned())
        .or_else(|| panic.downcast_ref::<String>().cloned())
        .unwrap_or_else(|| "The interface stopped unexpectedly.".into())
}
/// # Safety
/// Borrow the opaque BGRA pixels only until the next call on this exclusive handle.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn magda_ui_pixels(state: *mut shell::Shell, w: i32, h: i32) -> *const u8 {
    let size = usize::try_from(w)
        .ok()
        .zip(usize::try_from(h).ok())
        .and_then(|(w, h)| w.checked_mul(h)?.checked_mul(4))
        .filter(|size| *size > 0);
    let (Some(ui), Some(size)) = (unsafe { state.as_mut() }, size) else {
        return std::ptr::null();
    };
    let frame = catch_unwind(AssertUnwindSafe(|| {
        if (w, h) != ui.size() {
            return None;
        }
        let frame = ui.render()?;
        (frame.len() == size).then_some(frame.as_ptr())
    }));
    // The host copies this many bytes, so a failed frame still hands it that many.
    catch_unwind(AssertUnwindSafe(|| match frame {
        Ok(Some(frame)) => {
            ui.good(true);
            Some(frame)
        }
        failed => {
            ui.fault(true, &cause(failed.err()))?;
            Some(ui.spare(size).as_ptr())
        }
    }))
    .ok()
    .flatten()
    .unwrap_or_default()
}
