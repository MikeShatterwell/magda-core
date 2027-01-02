// SPDX-License-Identifier: GPL-3.0-or-later
//! The dockable viewport behind the ABI. One workspace draws the transport,
//! window titles and dialogs. Each open window is a workspace of its own,
//! placed by the layout tree and composed into one frame.
use super::*;
use board::{
    ARRANGE, AUTOMATION, BROWSER, Bar, Bounds, CHAIN, DEVICES, FLOW, HEAD, Head, MIXER, NOTES,
    Node, PRESETS, SOUND, STEPS, Side, WINDOWS,
};
use landing::{Cargo, Land};
use std::collections::{BTreeMap, BTreeSet, VecDeque};
use view::PageMarkup;

const TOP: i32 = 54;
/// Rows above a view's content: the transport and the row under it.
const CROP: i32 = 96;
const FOOT: i32 = 31;

#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub(super) enum Role {
    /// A complete view on its own, as the tests drive it.
    #[default]
    Whole,
    Chrome,
    Pane,
}
/// What a workspace knows about the viewport it belongs to.
#[derive(Default)]
pub(super) struct Board {
    pub role: Role,
    pub kind: usize,
    /// Actions another window carries out.
    pub forward: Vec<String>,
    pub heads: Vec<Head>,
    pub bars: Vec<Bar>,
    pub focus: usize,
    pub full: bool,
    pub menu: u8,
    pub tree: V,
    pub wanted: V,
    pub sheets: Vec<Bounds>,
    /// What is being carried and where the pointer has it.
    pub chip: Option<(String, f64, f64)>,
}

fn inside((x, y, w, h): Bounds, px: i32, py: i32) -> bool {
    px >= x && px < x + w && py >= y && py < y + h
}

impl Workspace {
    pub(super) fn chrome(&self) -> bool {
        self.board.role == Role::Chrome
    }
    pub(super) fn pane(&self) -> bool {
        self.board.role == Role::Pane
    }
    /// A pane keeps its page. Going elsewhere opens or raises that window.
    pub(super) fn leaves(&mut self, page: Page) -> bool {
        let to = PAGES.iter().position(|p| p.0 == page).unwrap_or(0);
        if self.board.role == Role::Whole || (self.pane() && self.board.kind == to) {
            return false;
        }
        self.context = None;
        self.board.forward.push(format!("page{to}"));
        true
    }
    /// Page flags that make a workspace one particular window.
    pub(super) fn settle_kind(&mut self) {
        if !self.pane() {
            return;
        }
        match self.board.kind {
            FLOW => self.flow.full = true,
            CHAIN => {
                self.docks.manager = true;
                self.docks.tab = 0;
            }
            k => {
                if let Some(panel) = board::panel(k) {
                    self.sound.large = Some(panel);
                    self.sound.pinned = true;
                }
            }
        }
    }
    /// Hand over an action that another window owns.
    pub(super) fn hands_over(&mut self, name: &str) -> bool {
        if self.board.role == Role::Whole {
            return false;
        }
        let (what, k) = input::split(name);
        if self.chrome() && !matches!(what, "winMenu" | "winMore") {
            self.rebuild |= std::mem::take(&mut self.board.menu) > 0;
        }
        let here = |kind| self.pane() && self.board.kind == kind;
        let away = match what {
            "page" => return self.leaves(PAGES.get(k as usize).map_or(Arrange, |p| p.0)),
            "miniScope" | "studioFocus" | "popout" | "winBrowser" => true,
            "samples" => !self.library.open,
            "open" => self.model["devices"][k as usize]["format"] == "internal" && !here(DEVICES),
            "chain" if k < 0 => {
                if !here(CHAIN) {
                    self.show_chain();
                }
                return true;
            }
            "chain" | "slotFull" | "slotPresets" | "slotMods" | "slotPads" | "kitLane" => {
                !here(DEVICES)
            }
            "fold" | "expandLane" => !here(AUTOMATION),
            "songScope" | "agentLocate" | "agentJump" | "dockShow" | "dockManager" => {
                !here(ARRANGE)
            }
            "studioTools" => !here(ARRANGE) && !here(NOTES),
            "flowOpen" | "flowChain" | "flowExpand" => true,
            "flowDevices" => {
                self.board.forward.push("page5".into());
                return true;
            }
            "flowEdit" => {
                self.board
                    .forward
                    .extend(["page5".into(), format!("device{k}")]);
                return true;
            }
            "invoke" => match id(&self.menu[k as usize]["id"]) {
                300..=302 | 305 | 312..=314 => !here(ARRANGE),
                _ => false,
            },
            _ if self.chrome() => {
                what.starts_with("win")
                    || matches!(
                        what,
                        "browse"
                            | "instrument"
                            | "quickInstrument"
                            | "quickEffect"
                            | "musicOpen"
                            | "plus"
                            | "minus"
                            | "waveEdit"
                            | "quantize"
                    )
            }
            _ => false,
        };
        if away {
            self.editing = None;
            self.board.forward.push(name.to_owned());
        }
        away
    }
    /// A dialog that needs more room than a docked window gives it.
    pub(super) fn dialog(&self) -> bool {
        self.notices.data.is_object()
            || self.projects.open
            || self.plugins.data.is_object()
            || self.catalog.is_array()
            || self.parameter_draft.data.is_object()
            || self.gain.visible
            || self.models.data.is_object()
            || self.controllers.data.is_object()
            || self.clients.data.is_object()
            || self.providers.is_object()
            || self.recorder.visible()
            || self.music.open
            || self.modulation.open
            || self.recent.data.is_object()
            || self.console.data.is_object()
            || self.wave.clip.is_some()
            || self.studio.data.is_object()
            || self.library.open
            || self.prefs.is_some()
            || self.form.is_some()
    }
    fn overlay(&self) -> bool {
        self.dialog()
            || self.context.is_some()
            || self.editing.is_some()
            || !self.route.is_null()
            || self.timeline_ui.palette
            || self.timeline_ui.scales
    }
    fn has_footer(&self) -> bool {
        matches!(self.board.kind, ARRANGE | NOTES)
    }

    /// The right side of the transport. Returns where it starts.
    pub(super) fn top_buttons(&self, b: &mut PageMarkup) -> i32 {
        let w = self.w;
        let small = w < 765;
        let mut right = w - 12;
        let mut put = |b: &mut PageMarkup, name: &str, width: i32, label: &str, on: bool| {
            right -= width;
            b.add(
                name,
                if on { "lit" } else { "tab" },
                (right, 11, width - 6, 31),
                label,
                "",
            );
        };
        let save = if self.external.is_object() {
            "Save As"
        } else {
            "Save"
        };
        put(
            b,
            "save",
            if small { 64 } else { 72 },
            save,
            self.external.is_object(),
        );
        if self.board.role == Role::Whole {
            let width = if w >= 1400 { 250 } else { 92 };
            right -= width;
            self.projects_button(b, (right, 11, width - 6, 31));
            return right;
        }
        put(
            b,
            "winMore",
            if small { 54 } else { 62 },
            "More",
            self.board.menu == 2,
        );
        put(
            b,
            "winMenu",
            if small { 72 } else { 82 },
            "Windows",
            self.board.menu == 1,
        );
        if w >= 1000 {
            let open = self.board.heads.iter().any(|h| h.kind() == BROWSER);
            put(b, "winBrowser", 84, "Browser", open);
        }
        if w >= 900
            && let Some((label, on)) = self.solo_button()
        {
            put(b, "soloAll", 82, &label, on);
        }
        if w >= 1120 {
            if self.recorder.active() {
                right -= 97;
                self.recorder.button(b, (right, 11, 91, 31));
            } else {
                put(b, "ost", 97, "OST Maker", false);
            }
        }
        if w >= 1400 && !self.docks.detached {
            let busy = self.activity.is_object() || !self.projects.jobs.is_empty();
            let width = if busy && w >= 1750 { 250 } else { 92 };
            right -= width;
            self.projects_button(b, (right, 11, width - 6, 31));
        }
        right
    }
    fn glyph(&self, b: &mut PageMarkup, name: &str, (x, y): (i32, i32), label: &str) {
        b.add(name, "paneKey", (x, y, 22, 20), "", "");
        b.controls.push((name.into(), label.into()));
        let stroke = "background:#9fb1c8";
        match input::split(name).0 {
            "winClose" => {
                for angle in [-45, 45] {
                    b.add(
                        "",
                        "nohit",
                        (x + 6, y + 9, 11, 2),
                        "",
                        &format!("{stroke};transform:rotate({angle}deg)"),
                    );
                }
            }
            "winPop" => {
                for (l, t) in [(6, 8), (9, 5)] {
                    b.add(
                        "",
                        "nohit",
                        (x + l, y + t, 8, 7),
                        "",
                        "border:1px solid #9fb1c8;background:#172231",
                    );
                }
            }
            _ => b.add(
                "",
                "nohit",
                (x + 6, y + 5, 11, 10),
                "",
                if self.board.full {
                    "border:1px solid #74e8ce;border-top:3px solid #74e8ce"
                } else {
                    "border:1px solid #9fb1c8"
                },
            ),
        }
    }
    pub(super) fn draw_board(&self, b: &mut PageMarkup) {
        for (i, bar) in self.board.bars.iter().enumerate() {
            b.add(&format!("winBar{i}"), "paneBar", bar.area, "", "");
            b.controls
                .push((format!("winBar{i}"), "Drag to resize".into()));
            b.controls.pop();
        }
        for head in &self.board.heads {
            let (x, y, w, h) = head.area;
            let kind = head.kind();
            let lit = kind == self.board.focus && self.board.heads.len() > 1;
            b.add(
                "",
                if lit { "paneFrame lit" } else { "paneFrame" },
                (x - 1, y - 1, w + 2, h + 2),
                "",
                "",
            );
            b.add(
                &format!("winHead{kind}"),
                "paneHead",
                (x, y, w, HEAD),
                "",
                "",
            );
            let pops = !self.docks.detached && kind != FLOW;
            let keys = if pops { 72 } else { 48 };
            let room = (w - keys - 8).max(40) / head.tabs.len() as i32;
            let mut at = x + 4;
            for &k in &head.tabs {
                let name = WINDOWS[k].0;
                let width = (name.len() as i32 * 8 + 22).min(room);
                b.add(
                    &format!("winTab{k}"),
                    if k == kind { "paneTab on" } else { "paneTab" },
                    (at, y + 2, width - 2, HEAD - 4),
                    name,
                    "",
                );
                at += width;
            }
            let end = x + w - 3;
            self.glyph(
                b,
                &format!("winClose{kind}"),
                (end - 23, y + 2),
                "Close window",
            );
            self.glyph(
                b,
                &format!("winFull{kind}"),
                (end - 47, y + 2),
                if self.board.full {
                    "Back to the layout   /   ~"
                } else {
                    "Fill the workspace   /   ~"
                },
            );
            if pops {
                self.glyph(
                    b,
                    &format!("winPop{kind}"),
                    (end - 71, y + 2),
                    "Open in its own desktop window",
                );
            }
        }
        if self.board.heads.is_empty() {
            let (x, y) = (self.w / 2 - 170, self.h / 2 - 50);
            b.text("title", (x, y, 340, 30), "No windows are open.");
            b.button("winShow0", (x, y + 38, 120, 32), "Arrange", true);
            b.button(
                "winPreset0",
                (x + 128, y + 38, 150, 32),
                "Overview layout",
                false,
            );
        }
    }
    pub(super) fn draw_board_menu(&self, b: &mut PageMarkup) {
        if self.board.menu == 0 {
            return;
        }
        b.controls.clear();
        b.add("winShut", "", (0, 0, self.w, self.h), "", "");
        let row = if self.h < 560 { 21 } else { 27 };
        let area = |width: i32, lines: i32, from: &str| {
            let x = self.area(from).map_or(self.w, |r| r.0 + r.2);
            let x = (x - width).clamp(6, (self.w - width - 6).max(6));
            (x, 48, width, lines * row + 14)
        };
        if self.board.menu == 1 {
            let kinds: Vec<_> = (0..WINDOWS.len())
                .filter(|k| !(self.docks.detached && *k == FLOW))
                .collect();
            let (x, y, w, h) = area(392, kinds.len() as i32 + 1, "winMenu");
            b.add("winList", "sheet menu", (x, y, w, h), "", "");
            b.text("cap", (x + 14, y + 5, 170, row), "WINDOWS");
            let open = |k: &usize| {
                self.board.tree["all"]
                    .as_array()
                    .is_some_and(|v| v.iter().any(|v| v.as_u64() == Some(*k as u64)))
            };
            for (i, k) in kinds.iter().enumerate() {
                b.add(
                    &format!("winShow{k}"),
                    if open(k) { "menuRow on" } else { "menuRow" },
                    (x + 7, y + 5 + (i as i32 + 1) * row, 186, row - 2),
                    WINDOWS[*k].0,
                    "",
                );
                if open(k) {
                    let area = (x + 168, y + 5 + (i as i32 + 1) * row, 18, row - 2);
                    icons::draw(b, area, 12, icons::CHECK, "#83f1d9");
                }
            }
            let x = x + 202;
            b.text("cap", (x + 7, y + 5, 170, row), "LAYOUTS");
            for (i, name) in PRESETS.iter().enumerate() {
                b.add(
                    &format!("winPreset{i}"),
                    "menuRow",
                    (x, y + 5 + (i as i32 + 1) * row, 183, row - 2),
                    name,
                    "",
                );
            }
            b.add(
                "layouts",
                "menuRow",
                (x, y + 5 + 7 * row, 183, row - 2),
                "Saved layouts...",
                "",
            );
            for (i, line) in [
                "Drag a title to move a window.",
                "Drop it on an edge to split,",
                "or in the middle to stack.",
            ]
            .iter()
            .enumerate()
            {
                b.text(
                    "muted",
                    (x + 7, y + 5 + (9 + i as i32) * row, 180, row),
                    line,
                );
            }
            return;
        }
        // Each group ends with a rule.
        let groups: [&[(&str, &str, &str)]; 4] = [
            &[
                ("menu", "All commands", "Ctrl + K"),
                ("browse", "Add a device", "F8"),
                ("samples", "Find a sound", "Ctrl + F"),
                ("recentOpen", "Capture recent audio", ""),
            ],
            &[
                ("chatOpen", "AI chat", ""),
                ("agentProjects", "Agents", ""),
                ("ost", "OST Maker", ""),
            ],
            &[
                ("undo", "Undo", "Ctrl + Z"),
                ("redo", "Redo", "Ctrl + Y"),
                ("history", "Edit history", ""),
            ],
            &[
                ("winShow6", "Project", ""),
                ("cmd24576", "Preferences", "Ctrl + ,"),
                ("guide", "Help", ""),
            ],
        ];
        let lines: i32 = groups.iter().map(|g| g.len() as i32).sum();
        let (x, y, w, h) = area(252, lines, "winMore");
        let gap = if row < 27 { 0 } else { 9 };
        b.add("winList", "sheet menu", (x, y, w, h + gap * 3), "", "");
        let mut top = y + 7;
        for (g, group) in groups.into_iter().enumerate() {
            if g > 0 && gap > 0 {
                b.rect("nohit rule", (x + 12, top + 4, w - 24, 1));
                top += gap;
            }
            for (name, label, keys) in group {
                b.add(name, "menuRow", (x + 7, top, w - 14, row - 2), label, "");
                b.text("menuKey", (x + w - 106, top, 90, row - 2), keys);
                top += row;
            }
        }
    }
}

/// `None` is the frame around the windows.
pub(super) type Region = Option<usize>;
/// Something on its way to where it will be dropped.
struct Carry {
    from: Region,
    x: i32,
    y: i32,
    /// Known once it has left its place.
    cargo: Option<Cargo>,
    land: Option<Land>,
    /// The window last told about the files carried.
    told: Region,
    /// The paths Explorer is dragging over the window.
    outside: Vec<String>,
}
struct Grab {
    name: String,
    x: i32,
    y: i32,
    moved: bool,
    clicks: i64,
}
#[derive(Clone, Copy, Debug, PartialEq)]
struct Drop {
    near: Region,
    side: Side,
    tint: Bounds,
}
#[derive(Default)]
struct Reply {
    data: V,
    flags: bool,
    edits: bool,
}
/// Pixels per point of every frame handed out. The renderer cannot draw at another yet.
const FRAME_SCALE: f64 = 1.;
pub struct Shell {
    chrome: Workspace,
    panes: BTreeMap<usize, Workspace>,
    tree: Option<Node>,
    /// The person closed or opened windows, so an empty layout is theirs.
    chosen: bool,
    focus: usize,
    /// Which windows received the last snapshot.
    fed: BTreeSet<usize>,
    owner: Region,
    asked: HashMap<String, Region>,
    hover: Region,
    press: Option<Region>,
    grab: Option<Grab>,
    drop: Option<Drop>,
    carry: Option<Carry>,
    maximized: Region,
    /// A window whose dialog borrows the whole frame.
    dialog: Region,
    behind: Vec<u8>,
    frame: Vec<u8>,
    all: bool,
    /// The pointer shape the host was last given.
    shape: &'static str,
    queue: VecDeque<V>,
    saved: V,
    /// A layout from before the Browser was given one.
    grown: bool,
    w: i32,
    h: i32,
    /// Pixels per point on the host's display, 1 from a host that names none.
    pub scale: f64,
    /// What recent failed events and failed frames have cost. See `FAULT`.
    faults: [u32; 2],
    pub result: CString,
}

// A fault costs this much and each good call pays one back, so a third fault
// within a few hundred calls still ends the session for the host to take over.
const FAULT: u32 = 256;

/// Replies that open or fill a dialog of the frame.
const FRAME_KINDS: [&str; 20] = [
    "menu",
    "preferences",
    "form",
    "formResult",
    "studio",
    "recent",
    "recentStatus",
    "console",
    "providers",
    "clients",
    "controllers",
    "models",
    "plugins",
    "pluginReport",
    "notice",
    "loading",
    "toast",
    "monolith",
    "agentError",
    "agentLocate",
];

impl Shell {
    pub fn new() -> Self {
        let mut chrome = Workspace::new();
        chrome.board.role = Role::Chrome;
        chrome.page = Project;
        Self {
            chrome,
            panes: BTreeMap::new(),
            tree: None,
            chosen: false,
            focus: ARRANGE,
            fed: BTreeSet::new(),
            owner: None,
            asked: HashMap::new(),
            hover: None,
            press: None,
            grab: None,
            drop: None,
            carry: None,
            maximized: None,
            dialog: None,
            behind: vec![],
            frame: vec![],
            all: true,
            shape: "",
            queue: VecDeque::new(),
            saved: V::Null,
            grown: false,
            w: 0,
            h: 0,
            scale: 1.,
            faults: [0; 2],
            result: CString::default(),
        }
    }
    pub fn start(&mut self) {
        self.chrome.projects.start();
    }
    fn detached(&self) -> bool {
        self.chrome.docks.detached
    }
    pub(super) fn at(&mut self, region: Region) -> &mut Workspace {
        match region.and_then(|k| self.panes.get_mut(&k)) {
            Some(pane) => pane,
            None => &mut self.chrome,
        }
    }
    fn viewport(&self) -> Bounds {
        let foot = if self.chrome.activity.is_object() || self.chrome.external.is_object() {
            FOOT
        } else {
            0
        };
        (
            6,
            TOP + 5,
            (self.w - 12).max(1),
            (self.h - TOP - 11 - foot).max(1),
        )
    }
    fn visible(&self) -> Vec<(usize, Bounds)> {
        self.chrome
            .board
            .heads
            .iter()
            .map(|h| (h.kind(), h.body()))
            .collect()
    }
    pub(super) fn body(&self, kind: usize) -> Option<Bounds> {
        self.visible()
            .into_iter()
            .find(|v| v.0 == kind)
            .map(|v| v.1)
    }

    /// Recompute the layout, create new windows and resize the rest.
    fn arrange(&mut self, out: &mut Reply) {
        if self.w <= 0 || self.h <= 0 {
            return;
        }
        if self.tree.is_none() && !self.chosen {
            self.tree = Some(board::preset(0, self.w >= 1500 && self.h >= 800));
        }
        let (mut heads, mut bars) = (vec![], vec![]);
        if let Some(tree) = &self.tree {
            self.maximized = self.maximized.filter(|k| tree.has(*k));
            match self.maximized {
                Some(k) => board::leaf(&[k]).place(self.viewport(), &mut heads, &mut bars),
                None => tree.place(self.viewport(), &mut heads, &mut bars),
            }
        }
        if !heads.iter().any(|h| h.kind() == self.focus) {
            self.focus = heads.first().map_or(ARRANGE, Head::kind);
        }
        let tree = self.tree.as_ref().map_or(V::Null, Node::json);
        let mut known = json!({"root":tree});
        known["all"] = json!(self.tree.as_ref().map_or(vec![], Node::kinds));
        let board = &mut self.chrome.board;
        if board.heads != heads
            || board.bars != bars
            || board.tree != known
            || board.focus != self.focus
            || board.full != self.maximized.is_some()
        {
            board.heads = heads;
            board.bars = bars;
            board.tree = known;
            board.focus = self.focus;
            board.full = self.maximized.is_some();
            self.chrome.rebuild = true;
            self.all = true;
        }
        let shown = self.visible();
        self.fed.retain(|k| shown.iter().any(|v| v.0 == *k));
        for (kind, body) in shown {
            self.panes.entry(kind).or_insert_with(|| {
                let mut pane = Workspace::new();
                pane.board.role = Role::Pane;
                pane.board.kind = kind;
                pane.docks.detached = self.chrome.docks.detached;
                pane.enter(WINDOWS[kind].1);
                pane
            });
            if self.dialog != Some(kind) {
                self.fit(kind, body, out);
            }
            if self.fed.insert(kind) && self.chrome.model.is_object() {
                let c = &self.chrome;
                let mut data = c.model.clone();
                data["kind"] = json!("snapshot");
                data["transport"] = c.transport.clone();
                data["meters"] = c.meters.clone();
                data["mix"] = c.mix.clone();
                data["external"] = c.external.clone();
                data["live"] = c.activity.clone();
                self.send(Some(kind), data, out);
            }
        }
        if let Some(k) = self.dialog
            && !self.fed.contains(&k)
        {
            self.dialog = None;
        }
    }
    fn fit(&mut self, kind: usize, (_, _, w, h): Bounds, out: &mut Reply) {
        let pane = &self.panes[&kind];
        let h = h + CROP + if pane.has_footer() { 0 } else { FOOT };
        if (pane.w, pane.h) != (w, h) {
            self.send(Some(kind), json!({"kind":"size","width":w,"height":h}), out);
        }
    }
    fn send(&mut self, region: Region, data: V, out: &mut Reply) {
        if let Some(k) = region
            && data["kind"] == "snapshot"
        {
            self.panes.get_mut(&k).unwrap().clip_peaks = self.chrome.clip_peaks.clone();
        }
        let mut reply = self.at(region).event(data);
        if !reply.is_object() {
            return;
        }
        if yes(&reply["paint"]) {
            out.data["paint"] = json!(true);
        }
        out.flags |= reply.get("soundVisible").is_some();
        out.edits |= reply.get("editingTracks").is_some();
        for key in ["focus", "startup", "credits", "audition", "riff"] {
            if let Some(v) = reply.get(key).filter(|v| !v.is_null()) {
                out.data[key] = v.clone();
            }
        }
        if let Some(name) = reply["op"].as_str() {
            // A window can ask for a dialog that the frame shows.
            if reply["args"]["mode"] == "open" {
                self.chrome.console.wanted |= name == "workspace.console";
                self.chrome.models.wanted |= name == "workspace.models";
            }
            self.asked.insert(name.to_owned(), region);
            self.owner = region;
            let action =
                json!({"op":name,"args":reply["args"].take(),"revision":reply["revision"].take()});
            self.queue.push_back(action);
        }
    }
    fn act(&mut self, region: Region, name: &str, out: &mut Reply) {
        self.send(region, json!({"kind":"act","name":name}), out);
    }

    /// Queue an edit whose reply goes back to one window.
    fn order(&mut self, region: Region, action: V) {
        self.asked.insert(s(&action["op"]).to_owned(), region);
        self.owner = region;
        self.queue.push_back(action);
    }
    /// Where a window opens when the layout does not have it yet.
    fn reveal(&mut self, kind: usize, out: &mut Reply) {
        self.focus = kind;
        self.chosen = true;
        if self.maximized.is_some_and(|k| k != kind) {
            self.maximized = None;
        }
        match self.tree.take() {
            None => self.tree = Some(board::leaf(&[kind])),
            Some(mut tree) if tree.has(kind) => {
                tree.activate(kind);
                self.tree = Some(tree);
            }
            Some(tree) => {
                let (mut heads, mut bars) = (vec![], vec![]);
                tree.place(self.viewport(), &mut heads, &mut bars);
                if kind == BROWSER {
                    let share = (320. / f64::from(self.w.max(1))).clamp(0.14, 0.4);
                    self.tree = Some(tree.with(None, kind, Side::Left, share));
                    return self.arrange(out);
                }
                let group: &[usize] = match kind {
                    ARRANGE | 1 | 6 => &[ARRANGE, 1, 6],
                    8 | 11.. => &[SOUND, 11, 12, 13, 14],
                    _ => &[NOTES, STEPS, AUTOMATION, DEVICES, MIXER, CHAIN, FLOW],
                };
                let near = heads
                    .iter()
                    .find(|h| h.tabs.iter().any(|k| group.contains(k)));
                let largest = heads.iter().max_by_key(|h| h.area.2 * h.area.3);
                let host = near.or(largest).map(|h| (h.kind(), h.area));
                self.tree = Some(match host {
                    Some((k, (_, _, w, h))) => {
                        let (side, share) = if near.is_some() || group[0] == ARRANGE {
                            (Side::Centre, 0.5)
                        } else if group[0] == SOUND && w >= 900 {
                            (Side::Right, 0.4)
                        } else if h >= 480 {
                            (Side::Bottom, 0.42)
                        } else {
                            (Side::Centre, 0.5)
                        };
                        tree.with(Some(k), kind, side, share)
                    }
                    None => tree,
                });
            }
        }
        self.arrange(out);
    }
    fn close(&mut self, kind: usize, out: &mut Reply) {
        self.chosen = true;
        self.tree = self.tree.take().and_then(|t| t.without(kind));
        if self.maximized == Some(kind) {
            self.maximized = None;
        }
        self.arrange(out);
    }
    /// Run an action the workspaces passed up.
    fn run(&mut self, from: Region, name: &str, out: &mut Reply) {
        let (what, k) = input::split(name);
        let kind = k.max(0) as usize;
        let known = kind < WINDOWS.len();
        let focused = self.fed.contains(&self.focus).then_some(self.focus);
        match what {
            "winMenu" | "winMore" => {
                let menu = if what == "winMenu" { 1 } else { 2 };
                let board = &mut self.chrome.board;
                board.menu = if board.menu == menu { 0 } else { menu };
                self.chrome.rebuild = true;
            }
            "winShut" => {}
            "winShow" if known => {
                if self.fed.contains(&kind) && self.focus == kind {
                    self.close(kind, out);
                } else {
                    self.reveal(kind, out);
                }
            }
            "winBrowser" => {
                if self.visible().iter().any(|v| v.0 == BROWSER) {
                    self.close(BROWSER, out);
                } else {
                    self.reveal(BROWSER, out);
                }
            }
            "samples" => {
                self.reveal(BROWSER, out);
                self.act(Some(BROWSER), "bwFocus", out);
            }
            "winTab" | "winHead" if known => self.reveal(kind, out),
            "winClose" if known => self.close(kind, out),
            "winFull" if known => {
                self.maximized = if self.maximized.is_some() {
                    None
                } else {
                    Some(kind)
                };
                self.focus = kind;
                self.arrange(out);
            }
            "studioFocus" => {
                if let Some(k) = focused {
                    self.run(from, &format!("winFull{k}"), out);
                }
            }
            "winPop" | "popout" => {
                let kind = if what == "winPop" { kind } else { self.focus };
                if known && kind != FLOW && !self.detached() {
                    self.close(kind, out);
                    let title = WINDOWS[kind].0;
                    self.queue
                        .push_back(op("workspace.detach", json!({"page":kind,"title":title})));
                }
            }
            "winPreset" => {
                self.maximized = None;
                self.chosen = true;
                self.tree = Some(board::preset(kind, self.w >= 1300 && self.h >= 700));
                self.arrange(out);
            }
            "page" => self.reveal(kind.min(PAGES.len() - 1), out),
            "miniScope" => self.reveal(SOUND, out),
            "flowOpen" | "flowChain" | "flowExpand" => {
                if !self.detached() {
                    self.reveal(FLOW, out);
                }
            }
            "chainShow" => self.reveal(CHAIN, out),
            "dockManager" => self.run(from, &format!("winShow{CHAIN}"), out),
            "dockShow" if k == 2 => self.run(from, &format!("winShow{CHAIN}"), out),
            _ => {
                let code = if what == "invoke" {
                    let menu = self.at(from).menu.clone();
                    let code = id(&menu[kind]["id"]);
                    self.at(from).editing = None;
                    if matches!(code, 302 | 305) {
                        return self.run(from, &format!("winShow{CHAIN}"), out);
                    }
                    if !self.fed.contains(&ARRANGE) {
                        self.reveal(ARRANGE, out);
                    }
                    self.at(Some(ARRANGE)).menu = menu;
                    code
                } else {
                    0
                };
                let to = match what {
                    "open" | "chain" | "slotFull" | "slotPresets" | "slotMods" | "slotPads"
                    | "kitLane" | "device" => DEVICES,
                    "fold" | "expandLane" => AUTOMATION,
                    "giveStone" => NOTES,
                    "songScope" | "agentLocate" | "agentJump" | "dockShow" => ARRANGE,
                    "studioTools" if !matches!(self.focus, ARRANGE | NOTES) => ARRANGE,
                    _ if code > 0 => ARRANGE,
                    _ => focused.unwrap_or(ARRANGE),
                };
                self.reveal(to, out);
                self.act(Some(to), name, out);
                if code > 0 {
                    self.at(Some(to)).menu = V::Null;
                }
            }
        }
    }

    /// Follow what the windows asked for until nothing is left to do.
    fn settle(&mut self, out: &mut Reply) {
        for _ in 0..12 {
            let mut todo: Vec<(Region, String)> = vec![];
            for (region, w) in std::iter::once((None, &mut self.chrome))
                .chain(self.panes.iter_mut().map(|(k, w)| (Some(*k), w)))
            {
                for name in w.board.forward.drain(..) {
                    if !todo.iter().any(|(_, n)| *n == name) {
                        todo.push((region, name));
                    }
                }
            }
            for (from, name) in &todo {
                self.run(*from, name, out);
            }
            let wanted = self.chrome.board.wanted.take();
            if let Some(tree) = Node::parse(&wanted) {
                self.tree = Some(tree);
                self.chosen = true;
                self.maximized = None;
                self.arrange(out);
            }
            if todo.is_empty() {
                break;
            }
        }
        self.dialogs(out);
        self.arrange(out);
        let mut stale: Vec<Region> = vec![];
        if self.chrome.rebuild {
            stale.push(None);
        }
        stale.extend(
            self.fed
                .iter()
                .filter(|k| self.panes[k].rebuild)
                .map(|k| Some(*k)),
        );
        for region in stale {
            self.send(region, json!({"kind":"refresh"}), out);
        }
    }
    /// Give a window the whole frame while its dialog is open.
    fn dialogs(&mut self, out: &mut Reply) {
        if let Some(k) = self.dialog
            && !self.panes[&k].overlay()
        {
            self.dialog = None;
            self.all = true;
        }
        if self.dialog.is_some() {
            return;
        }
        for (kind, (x, y, w, h)) in self.visible() {
            let pane = &self.panes[&kind];
            if !pane.overlay() {
                continue;
            }
            let cut = pane
                .board
                .sheets
                .iter()
                .any(|s| s.1 < CROP || s.1 + s.3 > CROP + h || s.0 < 0 || s.0 + s.2 > w);
            if pane.dialog() || cut {
                self.behind.clone_from(&self.frame);
                self.dialog = Some(kind);
                self.all = true;
                let pane = self.panes.get_mut(&kind).unwrap();
                if let Some(p) = pane.context.as_mut() {
                    *p = (p.0 + x, p.1 + y - CROP);
                }
                pane.nav.mouse = (pane.nav.mouse.0 + x, pane.nav.mouse.1 + y - CROP);
                let (w, h) = (self.w, self.h);
                self.send(Some(kind), json!({"kind":"size","width":w,"height":h}), out);
                return;
            }
        }
    }

    fn region(&self, x: i32, y: i32) -> Region {
        if self.chrome.overlay() || self.chrome.board.menu > 0 {
            return None;
        }
        if self.dialog.is_some() {
            return self.dialog;
        }
        self.visible()
            .into_iter()
            .find(|(_, b)| inside(*b, x, y))
            .map(|v| v.0)
    }
    pub(super) fn local(&self, region: Region) -> (i32, i32) {
        match region {
            Some(k) if self.dialog != region => {
                self.body(k).map_or((0, 0), |(x, y, _, _)| (x, y - CROP))
            }
            _ => (0, 0),
        }
    }
    fn point(&mut self, region: Region, mut data: V, out: &mut Reply) {
        let (dx, dy) = self.local(region);
        data["x"] = json!(n(&data["x"]) - dx as f64);
        data["y"] = json!(n(&data["y"]) - dy as f64);
        self.send(region, data, out);
    }
    fn pointer(&mut self, data: V, out: &mut Reply) {
        let kind = s(&data["kind"]).to_owned();
        let (x, y) = (n(&data["x"]) as i32, n(&data["y"]) as i32);
        if self.grab.is_some() && matches!(kind.as_str(), "drag" | "move" | "up") {
            return self.drag(&kind, x, y, out);
        }
        if self.carry.is_some()
            && matches!(kind.as_str(), "drag" | "move" | "up")
            && self.carried(&kind, x, y, out)
        {
            return;
        }
        let region = match (&self.press, kind.as_str()) {
            (Some(held), "drag" | "up") => *held,
            _ => self.region(x, y),
        };
        match kind.as_str() {
            "down" => {
                let mut all: Vec<Region> = self.fed.iter().map(|k| Some(*k)).collect();
                all.push(None);
                for other in all.into_iter().filter(|r| *r != region) {
                    if self.at(other).nav.current.is_some() {
                        self.send(other, json!({"kind":"leave"}), out);
                        self.at(other).nav.current = None;
                        self.at(other).rebuild = true;
                    }
                }
                if let Some(k) = region {
                    self.focus = k;
                }
                if region.is_none() && !yes(&data["right"]) {
                    let name = self.chrome.target(x as f64, y as f64);
                    if matches!(input::split(&name).0, "winTab" | "winHead" | "winBar") {
                        self.grab = Some(Grab {
                            name,
                            x,
                            y,
                            moved: false,
                            clicks: id(&data["count"]),
                        });
                        return;
                    }
                }
                self.press = (!yes(&data["right"])).then_some(region);
            }
            "up" => self.press = None,
            "move" => {
                if self.hover != region {
                    let old = std::mem::replace(&mut self.hover, region);
                    if old.is_none_or(|k| self.fed.contains(&k)) {
                        self.send(old, json!({"kind":"leave"}), out);
                    }
                }
            }
            "drop" if region.is_none() => return,
            _ => {}
        }
        self.point(region, data, out);
        if kind == "down" {
            let w = self.at(region);
            let held = w.riff_held() || w.browser_cargo().is_some();
            self.carry = (held && self.press == Some(region)).then_some(Carry {
                from: region,
                x,
                y,
                cargo: None,
                land: None,
                told: None,
                outside: vec![],
            });
        }
        // A right press only holds the pointer when it began a stroke.
        if kind == "down" && self.press.is_none() && self.at(region).press.is_some() {
            self.press = Some(region);
        }
        if matches!(kind.as_str(), "move" | "leave") {
            let shape = self.at(region).nav.shape;
            if shape != self.shape {
                self.shape = shape;
                out.data["pointer"] = json!(shape);
            }
        }
    }
    /// Move what is pressed. False leaves the event to the window, as for a click.
    fn carried(&mut self, kind: &str, x: i32, y: i32, out: &mut Reply) -> bool {
        let Some(mut carry) = self.carry.take() else {
            return false;
        };
        if !carry.outside.is_empty() {
            self.put_down(out);
            return false;
        }
        if carry.cargo.is_none() {
            if kind == "up" {
                return false;
            }
            if (x - carry.x).abs() + (y - carry.y).abs() <= 6 {
                self.carry = Some(carry);
                return false;
            }
            self.press = None;
            carry.cargo = self.at(carry.from).lift();
            // The window's own press ends here, away from every button.
            self.send(carry.from, json!({"kind":"up","x":-1,"y":-1}), out);
            if carry.cargo.is_none() {
                return true;
            }
        }
        self.aim(&mut carry, x, y, out);
        if kind == "up" {
            self.land(carry, out);
        } else {
            self.carry = Some(carry);
        }
        true
    }
    /// Find where the cargo would land from here, and show it.
    fn aim(&mut self, carry: &mut Carry, x: i32, y: i32, out: &mut Reply) {
        let Some(cargo) = carry.cargo.clone() else {
            return;
        };
        let over = self.region(x, y);
        if over != carry.told && carry.outside.is_empty() {
            let from = self.at(carry.from);
            let (mut facts, fit) = (from.browser_facts(&cargo), from.browser.fits());
            let to = self.at(over);
            to.sounds.receive(&mut facts);
            to.browser.learn(fit);
        }
        carry.told = over;
        let (dx, dy) = self.local(over);
        let (lx, ly) = (f64::from(x - dx), f64::from(y - dy));
        let mut land = match &cargo {
            Cargo::Riff(beats) => {
                let found = self.at(over).riff_land(lx, ly, *beats);
                found.map(|(track, beat, tint)| Land {
                    tint,
                    note: String::new(),
                    action: json!({"kind":"riffDrop","track":track,"beat":beat}),
                })
            }
            _ => self.at(over).cargo_land(lx, ly, &cargo),
        };
        if let Some(land) = land.as_mut() {
            land.tint.0 += dx;
            land.tint.1 += dy;
        }
        let name = match &cargo {
            Cargo::Riff(_) => String::new(),
            Cargo::Files(v) if v.len() == 1 => landing::stem(&v[0]).chars().take(40).collect(),
            Cargo::Files(v) => format!("{} sounds", v.len()),
            Cargo::Folders(v) if v.len() == 1 => "Folder".into(),
            Cargo::Folders(v) => format!("{} folders", v.len()),
            Cargo::Device { name, .. } => name.clone(),
        };
        let note = land.as_ref().map_or("", |l| l.note.as_str());
        let text = if note.is_empty() {
            name.clone()
        } else {
            format!("{name}   /   {note}")
        };
        let chip = (!name.is_empty()).then(|| (text, x.into(), y.into()));
        if land != carry.land || chip.is_some() {
            self.all = true;
            out.data["paint"] = json!(true);
        }
        carry.land = land;
        if self.chrome.board.chip != chip {
            self.chrome.board.chip = chip;
            self.send(None, json!({"kind":"refresh"}), out);
        }
    }
    /// Let the cargo go. False when nothing there takes it.
    fn land(&mut self, carry: Carry, out: &mut Reply) -> bool {
        self.put_down(out);
        let over = carry.told;
        let Some(land) = carry.land else {
            if matches!(carry.cargo, Some(Cargo::Riff(_)))
                && !self.visible().iter().any(|v| v.0 == ARRANGE)
            {
                self.at(carry.from).riff_nowhere();
                self.send(carry.from, json!({"kind":"refresh"}), out);
            }
            return false;
        };
        match s(&land.action["kind"]) {
            "riffDrop" => self.send(carry.from, land.action, out),
            "" if land.action.is_null() => {}
            "" => {
                if let Some(cargo) = &carry.cargo
                    && let Some(own) = self.panes.get_mut(&BROWSER)
                {
                    own.browser_used(cargo);
                }
                if let Some(k) = over {
                    self.focus = k;
                }
                self.order(over, land.action);
            }
            _ => self.send(over, land.action, out),
        }
        true
    }
    /// Forget what was carried and clear its marks.
    fn put_down(&mut self, out: &mut Reply) {
        self.carry = None;
        self.all = true;
        out.data["paint"] = json!(true);
        if self.chrome.board.chip.take().is_some() {
            self.send(None, json!({"kind":"refresh"}), out);
        }
    }
    /// Files and folders dragged in from Explorer.
    fn outside(&mut self, kind: &str, data: V, out: &mut Reply) {
        let (x, y) = (n(&data["x"]) as i32, n(&data["y"]) as i32);
        let paths: Vec<String> = match data["paths"].as_array() {
            Some(list) => list.iter().map(|v| s(v).to_owned()).collect(),
            None => vec![s(&data["path"]).to_owned()],
        };
        let held = self.carry.take().filter(|c| c.outside == paths);
        let mut carry = held.unwrap_or_else(|| {
            let cargo = browser::outside(&paths);
            if let Some(Cargo::Files(files)) = &cargo
                && kind == "dragover"
            {
                // Their lengths decide how much of the track each one covers.
                let files: Vec<_> = files.iter().take(64).collect();
                let asks = json!({"mode":"describe","paths":files});
                self.order(None, op("workspace.media", asks));
            }
            Carry {
                from: None,
                x,
                y,
                cargo,
                land: None,
                told: None,
                outside: paths,
            }
        });
        self.aim(&mut carry, x, y, out);
        if kind == "dragover" {
            self.carry = Some(carry);
        } else if !self.land(carry, out) {
            // A dialog, or an open sampler map, takes a file its own way.
            self.pointer(data, out);
        }
    }
    fn drag(&mut self, kind: &str, x: i32, y: i32, out: &mut Reply) {
        let Some(mut grab) = self.grab.take() else {
            return;
        };
        grab.moved |= (x - grab.x).abs() + (y - grab.y).abs() > 6;
        let (what, k) = input::split(&grab.name);
        let k = k.max(0) as usize;
        if what == "winBar" {
            if grab.moved
                && let Some(bar) = self.chrome.board.bars.get(k)
                && let Some(tree) = &mut self.tree
            {
                let at = if bar.across { x } else { y } - 3 - bar.span.0;
                tree.resize(&bar.path, at as f64 / bar.span.1 as f64);
                self.chosen = true;
                self.arrange(out);
            }
        } else if kind != "up" {
            let drop = if grab.moved {
                self.drop_at(k, x, y)
            } else {
                None
            };
            if drop != self.drop {
                self.drop = drop;
                self.all = true;
                out.data["paint"] = json!(true);
            }
        } else if grab.moved {
            self.all = true;
            out.data["paint"] = json!(true);
            if let Some(drop) = self.drop.take()
                && let Some(tree) = self.tree.take()
            {
                // A window dropped beside its own stack keeps a neighbour to land on.
                let near = drop.near.map(|n| {
                    self.chrome
                        .board
                        .heads
                        .iter()
                        .find(|h| h.tabs.contains(&n))
                        .and_then(|h| h.tabs.iter().find(|t| **t != k).copied())
                        .unwrap_or(n)
                });
                let share = if near.is_some() { 0.5 } else { 0.3 };
                self.tree = Some(match tree.clone().without(k) {
                    Some(rest) => rest.with(near, k, drop.side, share),
                    None => tree,
                });
                self.chosen = true;
                self.focus = k;
                self.arrange(out);
            }
        } else if grab.clicks >= 2 {
            self.run(None, &format!("winFull{k}"), out);
        } else {
            self.run(None, &format!("winTab{k}"), out);
        }
        if kind != "up" {
            self.grab = Some(grab);
        }
    }
    /// The place a dragged window would take.
    fn drop_at(&self, kind: usize, x: i32, y: i32) -> Option<Drop> {
        if self.maximized.is_some() {
            return None;
        }
        let part = |side, (x, y, w, h): Bounds, share: f64| {
            let (a, b) = ((w as f64 * share) as i32, (h as f64 * share) as i32);
            match side {
                Side::Centre => (x, y, w, h),
                Side::Left => (x, y, a, h),
                Side::Right => (x + w - a, y, a, h),
                Side::Top => (x, y, w, b),
                Side::Bottom => (x, y + h - b, w, b),
            }
        };
        let heads = &self.chrome.board.heads;
        let area = self.viewport();
        if !inside(area, x, y) {
            return None;
        }
        let edge = [
            (x - area.0, Side::Left),
            (area.0 + area.2 - x, Side::Right),
            (y - area.1, Side::Top),
            (area.1 + area.3 - y, Side::Bottom),
        ];
        if heads.len() > 1
            && let Some((_, side)) = edge.iter().filter(|e| e.0 < 12).min_by_key(|e| e.0)
        {
            return Some(Drop {
                near: None,
                side: *side,
                tint: part(*side, area, 0.3),
            });
        }
        let head = heads.iter().find(|h| inside(h.area, x, y))?;
        let alone = head.tabs == [kind];
        let (l, t, w, h) = head.area;
        let (u, v) = ((x - l) as f64 / w as f64, (y - t) as f64 / h as f64);
        let side = if y < t + HEAD {
            Side::Centre
        } else {
            [
                (u, Side::Left),
                (1. - u, Side::Right),
                (v, Side::Top),
                (1. - v, Side::Bottom),
            ]
            .into_iter()
            .filter(|e| e.0 < 0.27)
            .min_by(|a, b| a.0.total_cmp(&b.0))
            .map_or(Side::Centre, |e| e.1)
        };
        if alone || (side == Side::Centre && head.tabs.contains(&kind)) {
            return None;
        }
        Some(Drop {
            near: Some(head.kind()),
            side,
            tint: part(side, head.area, 0.5),
        })
    }

    fn keyboard(&mut self, data: V, out: &mut Reply) {
        let key = s(&data["key"]).to_lowercase();
        let carried = self.carry.as_ref().is_some_and(|c| c.cargo.is_some());
        if (self.grab.is_some() || carried) && key == "escape" {
            self.grab = None;
            self.drop = None;
            self.put_down(out);
            return;
        }
        if self.chrome.board.menu > 0 && self.chrome.nav.current.is_none() && key == "escape" {
            self.chrome.board.menu = 0;
            self.chrome.rebuild = true;
            return;
        }
        let modal = self.chrome.overlay() || self.chrome.board.menu > 0;
        let held = std::iter::once(None)
            .chain(self.fed.iter().map(|k| Some(*k)))
            .find(|r| match r {
                None => self.chrome.nav.current.is_some(),
                Some(k) => self.panes[k].nav.current.is_some(),
            });
        let mut region = if modal {
            None
        } else if self.dialog.is_some() {
            self.dialog
        } else if let Some(held) = held {
            held
        } else {
            self.fed.contains(&self.focus).then_some(self.focus)
        };
        // Ctrl + Tab walks the windows, Tab the controls inside one.
        if key == "tab"
            && yes(&data["ctrl"])
            && !modal
            && self.dialog.is_none()
            && let Some(from) = held
        {
            let mut order: Vec<Region> = self.visible().iter().map(|v| Some(v.0)).collect();
            order.push(None);
            let i = order.iter().position(|r| *r == from).unwrap_or(0);
            let step = if yes(&data["shift"]) {
                order.len() - 1
            } else {
                1
            };
            region = order[(i + step) % order.len()];
            if region != from {
                let old = self.at(from);
                old.nav.current = None;
                old.rebuild = true;
            }
            if let Some(k) = region {
                self.focus = k;
            }
        }
        self.send(region, data, out);
    }
    fn access(&mut self, mut data: V, out: &mut Reply) {
        let item = &mut data["control"];
        let name = s(&item["id"]).to_owned();
        let (tag, rest) = name.split_once('~').unwrap_or(("", &name));
        let region: Region = tag.parse().ok().filter(|k| self.fed.contains(k));
        let (dx, dy) = self.local(region);
        item["id"] = json!(rest);
        item["x"] = json!(id(&item["x"]) - dx as i64);
        item["y"] = json!(id(&item["y"]) - dy as i64);
        if let Some(k) = region {
            self.focus = k;
        }
        self.send(region, data, out);
    }
    fn controls(&mut self) -> V {
        let mut all = vec![];
        let modal = self.chrome.overlay() || self.chrome.board.menu > 0;
        let mut regions: Vec<Region> = vec![];
        if self.dialog.is_none() || modal {
            regions.push(None);
        }
        if !modal {
            match self.dialog {
                Some(k) => regions.push(Some(k)),
                None => regions.extend(self.visible().iter().map(|v| Some(v.0))),
            }
        }
        for region in regions {
            let (dx, dy) = self.local(region);
            let clip = region
                .filter(|_| self.dialog.is_none())
                .and_then(|k| self.body(k));
            for mut item in rows(&self.at(region).accessibility()["controls"])
                .iter()
                .cloned()
            {
                let (x, y) = (id(&item["x"]) as i32 + dx, id(&item["y"]) as i32 + dy);
                let middle = (x + id(&item["w"]) as i32 / 2, y + id(&item["h"]) as i32 / 2);
                if clip.is_some_and(|b| !inside(b, middle.0, middle.1)) {
                    continue;
                }
                if let Some(k) = region {
                    item["id"] = json!(format!("{k}~{}", s(&item["id"])));
                }
                item["x"] = json!(x);
                item["y"] = json!(y);
                all.push(item);
            }
        }
        json!({"controls":all})
    }

    /// Windows on the same track agree about the selected device.
    fn share_device(&mut self, from: usize) {
        let Some(pane) = self.panes.get(&from).filter(|p| p.device.is_object()) else {
            return;
        };
        let (track, device, params) = (pane.track, pane.device.clone(), pane.params.clone());
        for (k, other) in &mut self.panes {
            if *k == from || other.track != track {
                continue;
            }
            if other.device != device {
                other.device = device.clone();
                other.rack = Default::default();
                other.params = params.clone();
                other.rebuild = true;
            } else if other.params != params && !params.is_null() {
                other.params = params.clone();
                other.rebuild = true;
            }
        }
    }

    pub fn event(&mut self, mut data: V) -> V {
        let kind = s(&data["kind"]).to_owned();
        if kind.starts_with("startup") || self.chrome.startup.is_object() {
            let reply = self.chrome.event(data);
            (self.w, self.h) = (self.chrome.w, self.chrome.h);
            return reply;
        }
        let mut out = Reply::default();
        let mut acted: Region = None;
        match kind.as_str() {
            "accessibility" => return self.controls(),
            "accessFocus" | "accessPress" => {
                self.access(data, &mut out);
                acted = Some(self.focus);
            }
            "dock" => {
                if let Some(mut tree) = Node::parse(&data["layout"]) {
                    // Show the Browser once in a layout older than it. Closing it then stays.
                    if data["layout"]["browser"] != true && !tree.has(BROWSER) {
                        tree = tree.with(None, BROWSER, Side::Left, 0.19);
                        self.grown = true;
                    }
                    self.tree = Some(tree);
                }
                self.saved = data["layout"].take();
            }
            "detached" => {
                let k = (id(&data["page"]).max(0) as usize).min(WINDOWS.len() - 1);
                self.chrome.docks.detached = true;
                self.chrome.rebuild = true;
                for pane in self.panes.values_mut() {
                    pane.docks.detached = true;
                }
                if !self.chosen {
                    self.tree = None;
                }
                self.reveal(k, &mut out);
            }
            "size" => {
                (self.w, self.h) = (id(&data["width"]) as i32, id(&data["height"]) as i32);
                self.scale = Some(n(&data["scale"]))
                    .filter(|scale| (1.0..=4.0).contains(scale))
                    .unwrap_or(1.);
                // The host fetches and draws frames at the scale answered here.
                out.data["scale"] = json!(FRAME_SCALE);
                self.grab = None;
                self.drop = None;
                self.put_down(&mut out);
                self.press = None;
                self.send(None, data.clone(), &mut out);
                if self.dialog.is_some() {
                    self.behind.clear();
                    self.send(self.dialog, data, &mut out);
                }
                self.arrange(&mut out);
            }
            "snapshot" | "tick" => {
                let (sound, spectra) = (data["sound"].take(), data["spectra"].take());
                let held = self.chrome.model["revision"].clone();
                if kind == "snapshot" {
                    self.chrome.clip_peaks.update(&mut data);
                }
                self.chrome.thin_lanes(&mut data);
                self.send(None, data.clone(), &mut out);
                for k in self.fed.clone() {
                    let mut copy = data.clone();
                    if kind == "snapshot" && self.panes[&k].model["revision"] != held {
                        copy["lanes"] = self.chrome.model["lanes"].clone();
                        copy["clips"] = self.chrome.model["clips"].clone();
                    }
                    if self.panes[&k].page == Sound {
                        copy["sound"] = sound.clone();
                        copy["spectra"] = spectra.clone();
                    }
                    self.send(Some(k), copy, &mut out);
                }
            }
            "dragover" | "drop" => {
                self.outside(&kind, data, &mut out);
                acted = (kind == "drop").then_some(self.focus);
            }
            "dragout" => self.put_down(&mut out),
            "down" | "up" | "drag" | "move" | "wheel" => {
                self.pointer(data, &mut out);
                acted = matches!(kind.as_str(), "down" | "up").then_some(self.focus);
            }
            "leave" | "blur" => {
                self.hover = None;
                self.press = None;
                if self.grab.take().is_some() | self.carry.is_some() {
                    self.drop = None;
                    self.put_down(&mut out);
                }
                self.send(None, data.clone(), &mut out);
                for k in self.fed.clone() {
                    self.send(Some(k), data.clone(), &mut out);
                }
            }
            "key" | "paste" => {
                self.keyboard(data, &mut out);
                acted = Some(self.focus);
            }
            "flow" => {
                if self.fed.contains(&FLOW) {
                    self.send(Some(FLOW), data, &mut out);
                }
            }
            "pluginClosed" => {
                for k in self.fed.clone() {
                    self.send(Some(k), data.clone(), &mut out);
                }
            }
            // Every window with a list of files learns about them.
            "samples" => {
                for k in self.fed.clone() {
                    self.send(Some(k), data.clone(), &mut out);
                }
            }
            "places" => {
                if self.fed.contains(&BROWSER) {
                    self.send(Some(BROWSER), data, &mut out);
                }
            }
            "preview"
                if self.fed.contains(&BROWSER)
                    && self.panes[&BROWSER].browser.waits_for_sound() =>
            {
                self.send(Some(BROWSER), data, &mut out);
            }
            k if FRAME_KINDS.contains(&k) || k == "themeChoices" => {
                if k == "monolith" && self.panes.contains_key(&DEVICES) {
                    let mut own = data.clone();
                    own["visible"] = json!(false);
                    self.send(Some(DEVICES), own, &mut out);
                }
                self.send(None, data, &mut out);
            }
            k => {
                // Bring a track the edit made into view.
                if let Some(made) = data["made"].as_i64()
                    && let Some(song) = self.panes.get_mut(&ARRANGE)
                {
                    song.timeline_ui.lanes.reveal = Some(made);
                }
                let library = matches!(k, "library" | "preview" | "indexProgress")
                    .then(|| {
                        let open = |of: &dyn Fn(&Workspace) -> bool| {
                            self.fed.iter().find(|k| of(&self.panes[k]))
                        };
                        open(&|p| p.library.open).or_else(|| open(&|p| p.kit.open))
                    })
                    .flatten()
                    .map(|k| Some(*k));
                let name = match k {
                    "reply" => s(&data["op"]),
                    "routing" => "workspace.routing",
                    "gains" => "workspace.gain",
                    k if k.starts_with("parameter") => "workspace.parameters",
                    _ => "",
                };
                let to = library
                    .or_else(|| self.asked.get(name).copied())
                    .unwrap_or(self.owner)
                    .filter(|k| self.fed.contains(k));
                self.send(to, data, &mut out);
                acted = to;
            }
        }
        if let Some(k) = acted {
            self.share_device(k);
        }
        self.share_notes();
        self.settle(&mut out);
        self.finish(out)
    }
    /// Tell an open monolith how many notes the piano roll has selected for it.
    fn share_notes(&mut self) {
        let Some(device) = self.panes.get(&DEVICES).filter(|p| p.stone_shown()) else {
            return;
        };
        let roll = self.panes.get(&NOTES).filter(|_| self.fed.contains(&NOTES));
        let count = roll.map_or(0, |p| p.stone_picked(device.stone_track()));
        if device.stones.chosen != count
            && let Some(device) = self.panes.get_mut(&DEVICES)
        {
            device.stones.chosen = count;
            device.rebuild = true;
        }
    }
    fn finish(&mut self, mut out: Reply) -> V {
        let live = |f: &dyn Fn(&Workspace) -> bool| self.fed.iter().any(|k| f(&self.panes[k]));
        if out.flags {
            let sound = live(&|p| p.page == Sound);
            let session = live(&|p| p.page == Session);
            let loads = live(&|p| p.page == Sound && p.sound.loads);
            let watch = self
                .fed
                .contains(&FLOW)
                .then(|| self.panes[&FLOW].flow_watch());
            out.data["soundVisible"] = json!(sound);
            out.data["loadsVisible"] = json!(loads);
            out.data["sessionVisible"] = json!(session);
            out.data["consoleVisible"] = json!(self.chrome.console.data.is_object());
            out.data["flowWatch"] = watch.unwrap_or(V::Null);
            let stones = self.fed.contains(&DEVICES);
            let stones = stones.then(|| self.panes[&DEVICES].stone_watch());
            out.data["stoneWatch"] = stones.unwrap_or(V::Null);
            let mut graphs = self.fed.iter().map(|k| self.panes[k].eq_watch());
            out.data["eqWatch"] = graphs.find(V::is_object).unwrap_or(V::Null);
        }
        if out.edits {
            let mut ids = self.chrome.edit_tracks();
            for k in &self.fed {
                ids.extend(self.panes[k].edit_tracks());
            }
            ids.sort_unstable();
            ids.dedup();
            out.data["editingTracks"] = json!(ids);
        }
        if let Some(mut action) = self.queue.pop_front() {
            for key in ["op", "args", "revision"] {
                out.data[key] = action[key].take();
            }
            if out.data["revision"].is_null() {
                out.data["revision"] = self.chrome.model["revision"].clone();
            }
        }
        // A held splitter would write the layout file on every move.
        let mut tree = self.chrome.board.tree["root"].clone();
        if tree.is_object() {
            tree["browser"] = json!(true);
        }
        let changed = (self.chosen || self.grown) && tree != self.saved;
        if self.grab.is_none() && changed && !self.detached() {
            self.saved = tree.clone();
            out.data["dock"] = tree;
        }
        if self.all && self.w > 0 {
            out.data["paint"] = json!(true);
        }
        out.data
    }

    pub fn size(&self) -> (i32, i32) {
        (self.w, self.h)
    }
    pub fn render(&mut self) -> Option<&[u8]> {
        if self.chrome.startup.is_object() {
            return self.chrome.render();
        }
        let (w, h) = (self.w, self.h);
        let size = w as usize * h as usize * 4;
        let framed = self.chrome.dirty || self.chrome.visuals.dirty;
        self.chrome.render()?;
        let mut fresh = vec![];
        for (k, _) in self.visible() {
            let pane = self.panes.get_mut(&k)?;
            if self.all || pane.dirty || pane.visuals.dirty {
                pane.render()?;
                fresh.push(k);
            }
        }
        let front = self.chrome.dialog() || self.chrome.overlay();
        let hint = self.chrome.area("hint");
        let over = !self.chrome.board.sheets.is_empty() || hint.is_some();
        let whole = self.all
            || framed
            || front
            || over
            || self.dialog.is_some()
            || self.drop.is_some()
            || self.carry.as_ref().is_some_and(|c| c.cargo.is_some())
            || self.frame.len() != size;
        if whole {
            self.frame.clone_from(&self.chrome.frame);
            fresh = self.visible().iter().map(|v| v.0).collect();
        }
        for k in fresh {
            if self.dialog == Some(k) {
                continue;
            }
            let (x, y, bw, bh) = self.body(k)?;
            let pane = &self.panes[&k];
            blit(
                &mut self.frame,
                w,
                (x, y),
                &pane.frame,
                pane.w,
                (0, CROP, bw, bh),
            );
            let quiet = pane.has_footer() || pane.page == Browser;
            if !quiet && !pane.status.is_empty() && bh > FOOT * 2 {
                let from = (0, pane.h - FOOT, bw, FOOT);
                blit(
                    &mut self.frame,
                    w,
                    (x, y + bh - FOOT),
                    &pane.frame,
                    pane.w,
                    from,
                );
            }
        }
        if let Some(k) = self.dialog {
            // The window under the dialog is laid out for the frame, so show
            // what it looked like before.
            if self.behind.len() == size
                && let Some((x, y, bw, bh)) = self.body(k)
            {
                blit(&mut self.frame, w, (x, y), &self.behind, w, (x, y, bw, bh));
            }
            dim(&mut self.frame);
            let pane = &self.panes[&k];
            for b in &pane.board.sheets {
                blit(&mut self.frame, w, (b.0, b.1), &pane.frame, pane.w, *b);
            }
            if let Some(b) = pane.area("hint") {
                blit(&mut self.frame, w, (b.0, b.1), &pane.frame, pane.w, b);
            }
        }
        if front {
            dim(&mut self.frame);
        }
        for b in self.chrome.board.sheets.iter().copied().chain(hint) {
            blit(&mut self.frame, w, (b.0, b.1), &self.chrome.frame, w, b);
        }
        if let Some(drop) = self.drop {
            tint(&mut self.frame, w, h, drop.tint, MINT);
        }
        if let Some(land) = self.carry.as_ref().and_then(|c| c.land.as_ref()) {
            let ink = if land.action.is_null() { RED } else { MINT };
            tint(&mut self.frame, w, h, land.tint, ink);
        }
        if self.chrome.board.chip.is_some()
            && let Some(b) = self.chrome.area("readout")
        {
            blit(&mut self.frame, w, (b.0, b.1), &self.chrome.frame, w, b);
        }
        self.all = false;
        (self.frame.len() == size).then_some(&self.frame)
    }

    pub fn good(&mut self, frame: bool) {
        let cost = &mut self.faults[usize::from(frame)];
        *cost = cost.saturating_sub(1);
    }
    /// Carry on after a panic or a failed frame: let go of what was held and
    /// draw everything again. `None` once faults come too close together.
    pub fn fault(&mut self, frame: bool, cause: &str) -> Option<CString> {
        let cost = &mut self.faults[usize::from(frame)];
        *cost = cost.saturating_add(FAULT);
        if *cost > 2 * FAULT {
            return None;
        }
        (self.press, self.grab, self.drop, self.all) = (None, None, None, true);
        self.carry = None;
        self.chrome.board.chip = None;
        self.fed.retain(|k| self.panes.contains_key(k));
        self.dialog = self.dialog.filter(|k| self.fed.contains(k));
        for w in std::iter::once(&mut self.chrome).chain(self.panes.values_mut()) {
            w.press = None;
            w.rebuild = true;
        }
        let paint = !frame && self.w > 0 && self.h > 0;
        CString::new(json!({"paint":paint,"fault":cause}).to_string()).ok()
    }
    /// The last whole frame while it still fits, else the backdrop.
    pub fn spare(&mut self, size: usize) -> &[u8] {
        if self.frame.len() != size {
            self.frame = [27, 20, 16, 255].repeat(size / 4);
        }
        &self.frame
    }
}

/// Copy a rectangle between two BGRA frames, clipped to both.
fn blit(to: &mut [u8], tw: i32, (x, y): (i32, i32), from: &[u8], fw: i32, area: Bounds) {
    let (mut sx, mut sy, mut w, mut h) = area;
    let (mut x, mut y) = (x, y);
    let cut = [-sx, -x, 0].into_iter().max().unwrap_or(0);
    (sx, x, w) = (sx + cut, x + cut, w - cut);
    let cut = [-sy, -y, 0].into_iter().max().unwrap_or(0);
    (sy, y, h) = (sy + cut, y + cut, h - cut);
    if tw <= 0 || fw <= 0 {
        return;
    }
    let (th, fh) = (
        (to.len() / 4 / tw as usize) as i32,
        (from.len() / 4 / fw as usize) as i32,
    );
    w = w.min(tw - x).min(fw - sx);
    h = h.min(th - y).min(fh - sy);
    if w <= 0 || h <= 0 {
        return;
    }
    let bytes = w as usize * 4;
    for row in 0..h {
        let a = ((y + row) * tw + x) as usize * 4;
        let b = ((sy + row) * fw + sx) as usize * 4;
        to[a..a + bytes].copy_from_slice(&from[b..b + bytes]);
    }
}
fn dim(frame: &mut [u8]) {
    for p in frame.chunks_exact_mut(4) {
        for (v, base) in p.iter_mut().zip([19u16, 10, 5]) {
            *v = ((*v as u16 * 80 + base * 176) >> 8) as u8;
        }
    }
}
/// Blue, green and red of a place that takes the cargo, and of one that does not.
const MINT: [u16; 3] = [206, 232, 116];
const RED: [u16; 3] = [116, 99, 255];
fn tint(frame: &mut [u8], w: i32, h: i32, (x, y, tw, th): Bounds, ink: [u16; 3]) {
    for py in y.max(0)..(y + th).min(h) {
        for px in x.max(0)..(x + tw).min(w) {
            let edge = px < x + 2 || py < y + 2 || px >= x + tw - 2 || py >= y + th - 2;
            let a = if edge { 230u16 } else { 70 };
            let i = ((py * w + px) * 4) as usize;
            for (v, ink) in frame[i..i + 3].iter_mut().zip(ink) {
                *v = ((*v as u16 * (256 - a) + ink * a) >> 8) as u8;
            }
        }
    }
}

#[cfg(test)]
#[path = "dock_tests.rs"]
pub(super) mod checks;
