// SPDX-License-Identifier: GPL-3.0-or-later
//! The Browser: folders, search and previews for samples, and a list of every device.
use super::*;
use finder::{Finder, Hit, Told, key};
use landing::{Cargo, stem};
use source::Source;
use std::{
    collections::{BTreeSet, HashSet},
    path::{Path, PathBuf},
    sync::Arc,
    time::{Duration, Instant},
};
use view::PageMarkup;

type Bounds = (i32, i32, i32, i32);
const ROW: i32 = 24;
const PANEL: i32 = 116;
const TABS: [&str; 3] = ["Sounds", "Instruments", "Effects"];
/// Folders that are not on disk.
const STARRED: &str = ":starred";
const RECENT: &str = ":recent";
const SONG: &str = ":song";
const COMPUTER: &str = ":computer";
/// A list longer than this is not worth scrolling.
const MOST: usize = 4000;

/// What the Browser remembers between sessions.
#[derive(Clone, Debug, PartialEq)]
struct Store {
    /// `None` until the person adds or removes one. MAGDA's own folders stand in.
    places: Option<Vec<String>>,
    starred: Vec<String>,
    recent: Vec<String>,
    auto: bool,
    fit: bool,
    gain: i32,
}
impl Default for Store {
    fn default() -> Self {
        Self {
            places: None,
            starred: vec![],
            recent: vec![],
            auto: true,
            fit: true,
            gain: 80,
        }
    }
}
impl Store {
    fn read(data: &V) -> Self {
        let list = |v: &V| -> Vec<String> { rows(v).iter().map(|v| s(v).to_owned()).collect() };
        Self {
            places: data["places"].is_array().then(|| list(&data["places"])),
            starred: list(&data["starred"]),
            recent: list(&data["recent"]),
            auto: data["auto"] != false,
            fit: data["fit"] != false,
            gain: data["gain"].as_i64().unwrap_or(80).clamp(0, 100) as i32,
        }
    }
    fn json(&self) -> V {
        json!({"places":self.places,"starred":self.starred,"recent":self.recent,"auto":self.auto,"fit":self.fit,"gain":self.gain})
    }
}
fn store() -> Option<PathBuf> {
    if cfg!(test) {
        return std::env::var_os("MAGDA_BROWSER_TEST").map(PathBuf::from);
    }
    Some(PathBuf::from(std::env::var_os("APPDATA")?).join("MAGDA/Browser.json"))
}

#[derive(Clone, Debug, PartialEq)]
enum Line {
    Folder {
        path: String,
        depth: i32,
        open: bool,
    },
    File {
        path: String,
        depth: i32,
    },
    Device(usize),
    Cap(String),
    Add,
}
impl Line {
    fn path(&self) -> Option<&str> {
        match self {
            Line::Folder { path, .. } | Line::File { path, .. } => Some(path),
            _ => None,
        }
    }
}
#[derive(Default)]
pub(super) struct Finding {
    tab: usize,
    query: String,
    typing: bool,
    chip: Option<usize>,
    keep: Store,
    started: bool,
    /// The folders and drives the host knows.
    host: V,
    places: Vec<String>,
    open: BTreeSet<String>,
    listed: HashMap<String, (Vec<String>, Vec<String>)>,
    index: Option<Arc<Vec<Hit>>>,
    counted: usize,
    finder: Option<Finder>,
    lines: Vec<Line>,
    /// Results past the end of the list.
    more: usize,
    sel: usize,
    picked: BTreeSet<String>,
    top: usize,
    /// The file, when it began and how long it lasts. Zero until the host answers.
    playing: Option<(String, Instant, f64)>,
    /// The last files whose details were asked for.
    asked: HashSet<String>,
    catalog: V,
    wanted: Option<Instant>,
    menu: Option<usize>,
    dice: u64,
    wheel: f64,
}
impl Finding {
    /// Whether loops are stretched to the song when they are placed.
    pub fn fits(&self) -> bool {
        self.keep.fit
    }
    pub fn learn(&mut self, fit: bool) {
        self.keep.fit = fit;
    }
    pub fn waits_for_sound(&self) -> bool {
        self.playing.as_ref().is_some_and(|p| p.2 == 0.)
    }
    pub fn typing(&self) -> bool {
        self.typing
    }
    fn searching(&self) -> bool {
        !self.query.trim().is_empty() || self.tab == 0 && self.chip.is_some()
    }
    fn save(&self) {
        let Some(path) = store() else {
            return;
        };
        let temp = path.with_extension("tmp");
        let ready = path
            .parent()
            .is_some_and(|p| std::fs::create_dir_all(p).is_ok());
        if ready && std::fs::write(&temp, self.keep.json().to_string()).is_ok() {
            let _ = std::fs::rename(&temp, &path);
        }
    }
    fn read(&self, path: &str) {
        if !path.starts_with(':')
            && let Some(finder) = &self.finder
        {
            finder.list(path);
        }
    }
    fn settle_places(&mut self) {
        let mut list: Vec<String> = match &self.keep.places {
            Some(places) => places.clone(),
            None => {
                let own = rows(&self.host["favorites"]).iter();
                let own = own.chain([&self.host["folder"]]).map(|v| s(v).to_owned());
                let mut list: Vec<String> = own.filter(|v| !v.is_empty()).collect();
                if list.is_empty() {
                    list.extend(self.host["music"].as_str().map(str::to_owned));
                }
                list
            }
        };
        let mut seen = HashSet::new();
        list.retain(|v| seen.insert(key(v)));
        if list != self.places {
            self.places = list;
            if let Some(finder) = &self.finder {
                finder.crawl(&self.places);
            }
        }
    }
    fn current(&self) -> Option<&Line> {
        self.lines.get(self.sel)
    }
    fn file(&self) -> Option<&str> {
        match self.current()? {
            Line::File { path, .. } => Some(path),
            _ => None,
        }
    }
    fn files(&self) -> Vec<String> {
        match self.file() {
            Some(path) if !self.picked.contains(path) => vec![path.to_owned()],
            _ => {
                let mut seen = HashSet::new();
                let chosen = self.lines.iter().filter_map(|l| match l {
                    Line::File { path, .. } if self.picked.contains(path) => Some(path.clone()),
                    _ => None,
                });
                chosen.filter(|p| seen.insert(p.clone())).collect()
            }
        }
    }
    fn used(&mut self, files: &[String]) {
        for path in files.iter().rev() {
            self.keep.recent.retain(|v| key(v) != key(path));
            self.keep.recent.insert(0, path.clone());
        }
        self.keep.recent.truncate(40);
        self.save();
    }
}
fn media(mode: &str, mut args: V) -> V {
    args["mode"] = json!(mode);
    op("workspace.media", args)
}
fn title(path: &str) -> &str {
    match path {
        STARRED => "Starred",
        RECENT => "Recently used",
        SONG => "In this song",
        COMPUTER => "Computer",
        _ => {
            let bare = path.trim_end_matches(['/', '\\']);
            bare.rsplit(['/', '\\']).next().unwrap_or(bare)
        }
    }
}
fn maker(v: &V) -> &str {
    let maker = s(&v["manufacturer"]);
    if v["format"] == "internal" || maker.is_empty() {
        "MAGDA"
    } else {
        maker
    }
}

impl Workspace {
    fn browser_top(&self) -> i32 {
        if self.browser.tab > 0 || self.h < 480 {
            return 166;
        }
        self.browser_chips().last().map_or(166, |c| c.1.1 + 27)
    }
    fn browser_chips(&self) -> Vec<(usize, Bounds)> {
        let (mut x, mut y) = (8, 166);
        let mut list = vec![];
        for (i, (name, _)) in finder::KINDS.iter().enumerate() {
            let w = name.len() as i32 * 7 + 15;
            if x + w > self.w - 8 {
                (x, y) = (8, y + 25);
            }
            list.push((i, (x, y, w, 21)));
            x += w + 4;
        }
        list
    }
    fn browser_floor(&self) -> i32 {
        self.h - 31 - PANEL
    }
    fn browser_rows(&self) -> usize {
        ((self.browser_floor() - self.browser_top()) / ROW).max(1) as usize
    }
    fn song_files(&self) -> Vec<String> {
        let pads = rows(&self.model["pads"]).iter();
        let clips = rows(&self.model["clips"]).iter();
        let mut seen = HashSet::new();
        let mut list: Vec<String> = pads
            .map(|p| &p["sample"]["path"])
            .chain(clips.map(|c| &c["audio"]["source"]["path"]))
            .map(|v| s(v).to_owned())
            .filter(|v| !v.is_empty() && seen.insert(key(v)))
            .collect();
        list.sort_by_cached_key(|v| stem(v).to_lowercase());
        list
    }
    fn browser_folder(&self, out: &mut Vec<Line>, path: &str, depth: i32) {
        let b = &self.browser;
        let open = b.open.contains(&key(path));
        out.push(Line::Folder {
            path: path.to_owned(),
            depth,
            open,
        });
        if !open || depth > 24 {
            return;
        }
        let (dirs, files) = match path {
            STARRED => (vec![], b.keep.starred.clone()),
            RECENT => (vec![], b.keep.recent.clone()),
            SONG => (vec![], self.song_files()),
            COMPUTER => {
                let own = [&b.host["music"], &b.host["home"]].into_iter();
                let list = own.chain(rows(&b.host["drives"])).map(|v| s(v).to_owned());
                (list.filter(|v| !v.is_empty()).collect(), vec![])
            }
            _ => b.listed.get(&key(path)).cloned().unwrap_or_default(),
        };
        for dir in dirs {
            self.browser_folder(out, &dir, depth + 1);
        }
        out.extend(files.into_iter().map(|path| Line::File {
            path,
            depth: depth + 1,
        }));
    }
    fn device_lines(&self) -> Vec<Line> {
        let b = &self.browser;
        let words = b.query.to_lowercase();
        let words: Vec<&str> = words.split_whitespace().collect();
        let mut found: Vec<(usize, &V)> = rows(&b.catalog)
            .iter()
            .enumerate()
            .filter(|(_, v)| (gallery::kind(v) == 1) == (b.tab == 1))
            .filter(|(_, v)| {
                let text = ["name", "manufacturer", "category", "description"];
                let text = text.map(|k| s(&v[k])).join(" ").to_lowercase();
                words.iter().all(|w| text.contains(w))
            })
            .collect();
        found.sort_by_cached_key(|(_, v)| {
            let by = maker(v);
            (
                by != "MAGDA",
                by.to_lowercase(),
                s(&v["name"]).to_lowercase(),
            )
        });
        let mut lines = vec![];
        let mut last = "";
        for (i, v) in found {
            if maker(v) != last {
                last = maker(v);
                lines.push(Line::Cap(last.to_uppercase()));
            }
            lines.push(Line::Device(i));
        }
        lines
    }
    /// Work out the list again, keeping the selected row where it can.
    fn browser_list(&mut self) {
        let b = &self.browser;
        let mut lines = vec![];
        let mut more = 0;
        if b.tab > 0 {
            lines = self.device_lines();
        } else if b.searching() {
            if let Some(all) = &b.index {
                let found = finder::search(all, &b.query, b.chip);
                more = found.len().saturating_sub(MOST);
                lines.extend(found.into_iter().take(MOST).map(|i| Line::File {
                    path: all[i].path.clone(),
                    depth: 0,
                }));
            }
        } else {
            for (path, some) in [
                (STARRED, !b.keep.starred.is_empty()),
                (RECENT, !b.keep.recent.is_empty()),
                (SONG, !self.song_files().is_empty()),
            ] {
                if some {
                    self.browser_folder(&mut lines, path, 0);
                }
            }
            lines.push(Line::Cap("MY FOLDERS".into()));
            for path in &b.places {
                self.browser_folder(&mut lines, path, 0);
            }
            lines.push(Line::Add);
            self.browser_folder(&mut lines, COMPUTER, 0);
        }
        let same = |l: &Line| match (b.current(), l.path()) {
            (Some(held), Some(path)) => held.path() == Some(path),
            (held, None) => held == Some(l),
            _ => false,
        };
        let sel = if lines.get(b.sel).is_some_and(same) {
            b.sel
        } else {
            lines.iter().position(same).unwrap_or(0)
        };
        let b = &mut self.browser;
        b.sel = sel;
        b.more = more;
        b.lines = lines;
        let most = self.browser.lines.len().saturating_sub(self.browser_rows());
        self.browser.top = self.browser.top.min(most);
        self.rebuild = true;
    }
    /// List again for other words or another kind, from the start.
    fn browser_find(&mut self) {
        self.browser.picked.clear();
        self.browser_list();
        let b = &mut self.browser;
        b.top = 0;
        b.sel = usize::from(matches!(b.lines.first(), Some(Line::Cap(_))));
    }
    fn browser_reveal(&mut self) {
        let shown = self.browser_rows();
        let b = &mut self.browser;
        b.top = b.top.clamp((b.sel + 1).saturating_sub(shown), b.sel);
    }
    /// Called with every tick while the window is open. Answers what to ask the host next.
    pub(super) fn browser_tick(&mut self, snapshot: bool) -> V {
        if self.page != Browser {
            return V::Null;
        }
        if !self.browser.started {
            self.browser.started = true;
            if let Some(text) = store().and_then(|p| std::fs::read_to_string(p).ok()) {
                self.browser.keep = Store::read(&serde_json::from_str(&text).unwrap_or_default());
            }
            self.browser.finder = Finder::start();
            self.browser.settle_places();
            self.browser_list();
            return media("places", json!({}));
        }
        let mut fresh = snapshot && !self.browser.searching() && self.browser.tab == 0;
        while let Some(told) = self.browser.finder.as_ref().and_then(Finder::heard) {
            fresh = true;
            match told {
                Told::Count(count) => self.browser.counted = count,
                Told::Found(all) => {
                    self.browser.counted = all.len();
                    self.browser.index = Some(all);
                }
                Told::Listed(path, dirs, files) => {
                    self.browser.listed.insert(key(&path), (dirs, files));
                }
            }
        }
        // A row under the pointer must not change between press and release.
        if fresh && self.press.is_none() {
            self.browser_list();
        }
        if let Some((_, since, long)) = &self.browser.playing {
            let gone = since.elapsed().as_secs_f64();
            // A reply that never came should not hold the button.
            if *long > 0. && gone >= *long || *long == 0. && gone > 8. {
                self.browser.playing = None;
                self.rebuild = true;
            } else if let Some(k) = self.doc.element_by_id("bwHead") {
                let style = self.browser_head();
                self.doc.set_attr(k, "style", Some(&style));
            }
        }
        let late = |t: Instant| t.elapsed() > Duration::from_secs(8);
        if self.browser.tab > 0
            && !self.browser.catalog.is_array()
            && self.browser.wanted.is_none_or(late)
        {
            self.browser.wanted = Some(Instant::now());
            return op("devices.catalog", json!({}));
        }
        let b = &self.browser;
        let seen = b.lines.iter().skip(b.top).take(self.browser_rows());
        let unknown: HashSet<String> = seen
            .filter_map(|l| match l {
                Line::File { path, .. } if self.sounds.get(&json!(path)).is_null() => {
                    Some(path.clone())
                }
                _ => None,
            })
            .collect();
        if !unknown.is_subset(&b.asked) {
            let request = media("describe", json!({"paths":unknown}));
            self.browser.asked = unknown;
            return request;
        }
        V::Null
    }
    /// The host's folders, or ones the person just added.
    pub(super) fn browser_places(&mut self, data: V) {
        let add: Vec<String> = rows(&data["add"]).iter().map(|v| s(v).to_owned()).collect();
        if data["drives"].is_array() {
            self.browser.host = data;
        }
        for path in &add {
            self.browser_pin(path, true);
        }
        self.browser.settle_places();
        if let Some(path) = add.last() {
            self.browser.tab = 0;
            self.browser.query.clear();
            self.browser.chip = None;
            self.browser_list();
            let at = |l: &Line| l.path().is_some_and(|p| key(p) == key(path));
            self.browser.sel = self.browser.lines.iter().position(at).unwrap_or(0);
            self.browser_reveal();
        } else {
            self.browser_list();
        }
    }
    fn browser_pin(&mut self, path: &str, on: bool) {
        let b = &mut self.browser;
        let mut list = b.places.clone();
        list.retain(|v| key(v) != key(path));
        if on {
            list.push(path.to_owned());
            b.open.insert(key(path));
            b.read(path);
        }
        b.keep.places = Some(list);
        b.settle_places();
        b.save();
    }
    pub(super) fn browser_heard(&mut self, duration: f64) {
        if duration <= 0. {
            self.browser.playing = None;
            self.status = "This file could not be played.".into();
        } else if let Some((_, since, long)) = self.browser.playing.as_mut() {
            (*since, *long) = (Instant::now(), duration);
        }
        self.rebuild = true;
    }
    pub(super) fn browser_catalog(&mut self, value: V) {
        self.browser.catalog = value;
        self.browser_list();
    }
    fn browser_play(&mut self) -> V {
        let Some(path) = self.browser.file().map(str::to_owned) else {
            return V::Null;
        };
        self.status.clear();
        let gain = f64::from(self.browser.keep.gain) / 100.;
        self.browser.playing = Some((path.clone(), Instant::now(), 0.));
        media("play", json!({"path":path,"gain":gain}))
    }
    fn browser_stop(&mut self) -> V {
        self.browser.playing = None;
        media("stop", json!({}))
    }
    fn browser_fold(&mut self, path: &str, open: bool) {
        let b = &mut self.browser;
        if open {
            b.open.insert(key(path));
            b.read(path);
        } else {
            b.open.remove(&key(path));
        }
        self.browser_list();
    }
    fn browser_star(&mut self, files: &[String]) {
        let b = &mut self.browser;
        let on = |v: &String| b.keep.starred.iter().any(|p| key(p) == key(v));
        let all = files.iter().all(on);
        for path in files {
            b.keep.starred.retain(|v| key(v) != key(path));
            if !all {
                b.keep.starred.push(path.clone());
            }
        }
        b.save();
        self.browser_list();
    }
    fn browser_device(&self) -> Option<Cargo> {
        let Some(Line::Device(i)) = self.browser.current() else {
            return None;
        };
        let v = &self.browser.catalog[*i];
        Some(Cargo::Device {
            id: s(&v["catalogId"]).into(),
            name: s(&v["name"]).into(),
            instrument: gallery::kind(v) == 1,
        })
    }
    /// What the pressed row carries away when it is dragged.
    pub(super) fn browser_cargo(&self) -> Option<Cargo> {
        if self.page != Browser {
            return None;
        }
        let ("bwRow", k) = input::split(&self.press.as_ref()?.target) else {
            return None;
        };
        match self.browser.lines.get(usize::try_from(k).ok()?)? {
            Line::File { .. } => Some(self.browser.files())
                .filter(|v| !v.is_empty())
                .map(Cargo::Files),
            Line::Device(_) => self.browser_device(),
            _ => None,
        }
    }
    /// What is known about these files, for the window they are dragged over.
    pub(super) fn browser_facts(&self, cargo: &Cargo) -> V {
        let Cargo::Files(files) = cargo else {
            return json!([]);
        };
        let known = files.iter().map(|p| self.sounds.get(&json!(p)));
        json!(known.filter(|v| !v.is_null()).collect::<Vec<_>>())
    }
    pub(super) fn browser_used(&mut self, cargo: &Cargo) {
        if let Cargo::Files(files) = cargo {
            self.browser.used(files);
            self.browser.playing = None;
            self.browser_list();
        }
    }
    /// Put the selection in the song without dragging it.
    fn browser_add(&mut self, fresh: bool) -> V {
        self.status.clear();
        let bar = self.playhead_bar();
        let source = self.track_source(self.track);
        let played = matches!(source, Some(Source::Instrument(_) | Source::Pads(_)));
        if let Some(device) = self.browser_device() {
            let Cargo::Device {
                id,
                name,
                instrument,
            } = &device
            else {
                return V::Null;
            };
            let busy = played || matches!(source, None | Some(Source::Sample(_)));
            if fresh || *instrument && busy {
                return self.on_new_device(id, name);
            }
            return self.browser_onto(&device);
        }
        let files = self.browser.files();
        let Some(first) = files.first() else {
            return V::Null;
        };
        let end = bar + self.file_beats(first);
        let taken = rows(&self.model["clips"]).iter().any(|c| {
            let from = n(&c["startBeat"]);
            id(&c["trackId"]) == self.track
                && c["view"] != "session"
                && from < end - 1e-6
                && from + n(&c["lengthBeats"]) > bar + 1e-6
        });
        let track = self.track();
        let plain =
            !track.is_null() && matches!(track["type"].as_str(), None | Some("audio")) && !played;
        let cargo = Cargo::Files(files.clone());
        let reply = if !fresh && matches!(source, Some(Source::Pads(_))) {
            self.browser_onto(&cargo)
        } else if !fresh && plain && !taken {
            self.on_lane(self.track, &files, bar)
        } else {
            self.on_new_tracks(&files, bar)
        };
        if !reply.is_null() {
            self.browser_used(&cargo);
        }
        reply
    }
    fn browser_onto(&mut self, cargo: &Cargo) -> V {
        let (note, action) = self.onto_track(self.track, cargo);
        if action.is_null() {
            self.status = note;
        }
        action
    }
    fn browser_step(&mut self, by: i64) -> V {
        let b = &mut self.browser;
        let last = b.lines.len().saturating_sub(1) as i64;
        let (way, from) = (by.signum(), b.sel as i64);
        let mut at = (from + by).clamp(0, last);
        let cap = |at: i64| matches!(b.lines.get(at as usize), None | Some(Line::Cap(_)));
        while cap(at) && (0..=last).contains(&(at + way)) {
            at += way;
        }
        if cap(at) {
            at = from;
        }
        b.sel = at as usize;
        b.picked.clear();
        let hear = b.keep.auto && b.file().is_some() && at != from;
        self.browser_reveal();
        self.rebuild = true;
        if hear { self.browser_play() } else { V::Null }
    }
    pub(super) fn browser_down(&mut self, e: &V) -> V {
        let Some(target) = self.press.as_ref().map(|p| p.target.clone()) else {
            return V::Null;
        };
        let (what, k) = input::split(&target);
        if self.browser.typing && !matches!(what, "bwFind" | "bwClear") {
            self.browser.typing = false;
            self.rebuild = true;
        }
        if what != "bwRow" {
            return V::Null;
        }
        self.rebuild = true;
        let b = &mut self.browser;
        let (old, at) = (b.sel, k.max(0) as usize);
        b.sel = at;
        let Some(path) = b.file().map(str::to_owned) else {
            b.picked.clear();
            return V::Null;
        };
        if yes(&e["ctrl"]) {
            if b.picked.is_empty()
                && let Some(Line::File { path, .. }) = b.lines.get(old)
            {
                b.picked.insert(path.clone());
            }
            if at != old && !b.picked.remove(&path) {
                b.picked.insert(path);
            }
            return V::Null;
        }
        if yes(&e["shift"]) {
            let span = b.lines.get(old.min(at)..=old.max(at)).unwrap_or_default();
            b.picked = span
                .iter()
                .filter_map(|l| match l {
                    Line::File { path, .. } => Some(path.clone()),
                    _ => None,
                })
                .collect();
            return V::Null;
        }
        // Dragging one of several chosen files takes them all.
        if b.picked.contains(&path) {
            return V::Null;
        }
        b.picked.clear();
        if b.keep.auto && id(&e["count"]) < 2 {
            return self.browser_play();
        }
        V::Null
    }
    pub(super) fn browser_menu_at(&mut self, e: &V) {
        let (x, y) = (n(&e["x"]), n(&e["y"]));
        self.context = None;
        let target = self.target(x, y);
        let ("bwRow", k) = input::split(&target) else {
            return;
        };
        let b = &mut self.browser;
        b.sel = k.max(0) as usize;
        b.menu = Some(b.sel);
        if b.file().is_none_or(|p| !b.picked.contains(p)) {
            b.picked.clear();
        }
        if !self.browser_menu().is_empty() {
            self.context = Some((x as i32, y as i32));
        }
    }
    pub(super) fn browser_menu(&self) -> Vec<(String, &'static str)> {
        let b = &self.browser;
        let list: Vec<(&str, &str)> = match b.menu.and_then(|k| b.lines.get(k)) {
            Some(Line::File { path, .. }) => {
                let starred = b.keep.starred.iter().any(|v| key(v) == key(path));
                vec![
                    ("bwAdd", "Add at playhead"),
                    ("bwNewTrack", "Add on a new track"),
                    ("bwNewKit", "New drum track"),
                    ("bwNewSampler", "New sampler track"),
                    ("bwStar", if starred { "Remove star" } else { "Star" }),
                    ("bwShow", "Show in Explorer"),
                ]
            }
            Some(Line::Folder { path, .. }) if !path.starts_with(':') => {
                let pinned = b.places.iter().any(|v| key(v) == key(path));
                vec![
                    if pinned {
                        ("bwUnpin", "Remove from My folders")
                    } else {
                        ("bwPin", "Add to My folders")
                    },
                    ("bwAgain", "Refresh"),
                    ("bwShow", "Show in Explorer"),
                ]
            }
            Some(Line::Device(_)) => vec![
                ("bwAdd", "Add to this track"),
                ("bwNewTrack", "Add on a new track"),
            ],
            _ => vec![],
        };
        list.into_iter().map(|(k, t)| (k.to_owned(), t)).collect()
    }
    fn browser_path(&self) -> Option<String> {
        self.browser
            .current()
            .and_then(Line::path)
            .map(str::to_owned)
    }
    pub(super) fn browser_action(&mut self, what: &str, k: i64) -> V {
        self.rebuild = true;
        let at = k.max(0) as usize;
        match what {
            "bwFocus" => {
                self.browser.typing = true;
                if std::mem::take(&mut self.browser.tab) > 0 {
                    self.browser_find();
                }
            }
            "bwFind" => self.browser.typing = true,
            "bwClear" => {
                self.browser.query.clear();
                self.browser.typing = true;
                self.browser_find();
            }
            "bwTab" => {
                self.browser.tab = at.min(2);
                self.browser_find();
            }
            "bwChip" => {
                self.browser.chip = (self.browser.chip != Some(at)).then_some(at);
                self.browser_find();
            }
            "bwRow" => {
                self.browser.sel = at;
                match self.browser.current().cloned() {
                    Some(Line::Folder { path, open, .. }) => self.browser_fold(&path, !open),
                    Some(Line::Add) => return media("addFolder", json!({})),
                    Some(Line::File { .. } | Line::Device(_)) if self.nav.clicks == 2 => {
                        return self.browser_add(false);
                    }
                    _ => {}
                }
            }
            "bwAdd" => return self.browser_add(false),
            "bwNewTrack" => return self.browser_add(true),
            "bwNewKit" | "bwNewSampler" => {
                let files = self.browser.files();
                let Some(first) = files.first() else {
                    return V::Null;
                };
                let reply = if what == "bwNewKit" {
                    self.on_new_kit(&files)
                } else {
                    self.on_new_sampler(first)
                };
                self.browser_used(&Cargo::Files(files));
                return reply;
            }
            "bwStar" => {
                let files = self.browser.files();
                self.browser_star(&files);
            }
            "bwPin" | "bwUnpin" => {
                if let Some(path) = self.browser_path() {
                    self.browser_pin(&path, what == "bwPin");
                    self.browser_list();
                }
            }
            "bwAgain" => {
                if let Some(path) = self.browser_path() {
                    self.browser.read(&path);
                    if let Some(finder) = &self.browser.finder {
                        finder.crawl(&self.browser.places);
                    }
                }
            }
            "bwShow" => {
                if let Some(path) = self.browser_path() {
                    return media("show", json!({"path":path}));
                }
            }
            "bwPlay" | "bwWave" => {
                let playing = self.browser.playing.as_ref().map(|p| p.0.as_str());
                if playing.is_some() && playing == self.browser.file() {
                    return self.browser_stop();
                }
                return self.browser_play();
            }
            "bwDice" => {
                let b = &mut self.browser;
                let files: Vec<usize> = (0..b.lines.len())
                    .filter(|i| matches!(b.lines[*i], Line::File { .. }))
                    .collect();
                if files.is_empty() {
                    self.status = "Open a folder or search first.".into();
                    return V::Null;
                }
                if b.dice == 0 {
                    let now = std::time::UNIX_EPOCH.elapsed();
                    b.dice = now.map_or(7, |v| v.as_nanos() as u64) | 1;
                }
                b.dice ^= b.dice << 13;
                b.dice ^= b.dice >> 7;
                b.dice ^= b.dice << 17;
                b.sel = files[(b.dice % files.len() as u64) as usize];
                b.picked.clear();
                self.browser_reveal();
                return self.browser_play();
            }
            "bwAuto" => {
                self.browser.keep.auto = !self.browser.keep.auto;
                self.browser.save();
                if !self.browser.keep.auto {
                    return self.browser_stop();
                }
            }
            "bwFit" => {
                self.browser.keep.fit = !self.browser.keep.fit;
                self.browser.save();
            }
            "bwGain" => {
                let now = self.browser.keep.gain;
                return self.browser_gain(if now >= 100 { 20 } else { (now / 20 + 1) * 20 });
            }
            _ => {}
        }
        V::Null
    }
    fn browser_gain(&mut self, gain: i32) -> V {
        let gain = gain.clamp(0, 100);
        self.browser.keep.gain = gain;
        self.browser.save();
        self.rebuild = true;
        media("gain", json!({"gain":f64::from(gain)/100.}))
    }
    pub(super) fn browser_wheel(&mut self, e: &V) -> V {
        let (x, y, dy) = (n(&e["x"]), n(&e["y"]), n(&e["dy"]));
        if self.target(x, y) == "bwGain" {
            let by = self.wheel_steps(e) as i32 * 5;
            return if by == 0 {
                V::Null
            } else {
                self.browser_gain(self.browser.keep.gain + by)
            };
        }
        let most = self.browser.lines.len().saturating_sub(self.browser_rows());
        let b = &mut self.browser;
        b.wheel -= dy * 24.;
        let whole = b.wheel.trunc();
        b.wheel -= whole;
        let top = (b.top as i64 + whole as i64).clamp(0, most as i64) as usize;
        self.rebuild |= top != b.top;
        b.top = top;
        V::Null
    }
    pub(super) fn browser_paste(&mut self, text: &str) {
        let room = 200usize.saturating_sub(self.browser.query.chars().count());
        let clean = text.chars().filter(|c| !c.is_control()).take(room);
        self.browser.query.extend(clean);
        self.browser_find();
    }
    /// Keys this window keeps. `None` leaves the rest to MAGDA's shortcuts.
    pub(super) fn browser_key(&mut self, e: &V, name: &str) -> Option<V> {
        let typing = self.browser.typing;
        let name = name.trim_start_matches("cursor ");
        if yes(&e["alt"]) {
            return None;
        }
        if yes(&e["ctrl"]) {
            return (name == "v" && typing).then(|| op("workspace.paste", json!({})));
        }
        self.rebuild = true;
        let page = self.browser_rows() as i64;
        let done = Some(V::Null);
        match name {
            "up" => return Some(self.browser_step(-1)),
            "down" => return Some(self.browser_step(1)),
            "pageup" | "page up" => return Some(self.browser_step(-page)),
            "pagedown" | "page down" => return Some(self.browser_step(page)),
            "return" => {
                let sel = self.browser.sel as i64;
                return Some(match self.browser.current() {
                    Some(Line::File { .. } | Line::Device(_)) => self.browser_add(false),
                    Some(_) => self.browser_action("bwRow", sel),
                    None => V::Null,
                });
            }
            "escape" => {
                if !self.browser.query.is_empty() || self.browser.chip.is_some() {
                    self.browser.query.clear();
                    self.browser.chip = None;
                    self.browser_find();
                } else if !typing && self.browser.playing.is_some() {
                    return Some(self.browser_stop());
                }
                self.browser.typing = false;
                return done;
            }
            "left" | "right" => {
                let want = name == "right";
                match self.browser.current().cloned() {
                    Some(Line::Folder { path, open, .. }) if open != want => {
                        self.browser_fold(&path, want);
                    }
                    // From a file or a closed folder, Left goes back to what holds it.
                    Some(Line::Folder { depth, .. } | Line::File { depth, .. }) if !want => {
                        let above = self.browser.lines.iter().take(self.browser.sel);
                        let outer =
                            |l: &Line| matches!(l, Line::Folder { depth: d, .. } if *d < depth);
                        let found = above.enumerate().rfind(|(_, l)| outer(l));
                        if let Some((i, _)) = found {
                            self.browser.sel = i;
                            self.browser_reveal();
                        }
                    }
                    _ => {}
                }
                return done;
            }
            "backspace" if typing => {
                self.browser.query.pop();
                self.browser_find();
                return done;
            }
            _ => {}
        }
        // Space plays the song until there are words to put it between.
        if !typing || matches!(name, "space" | "spacebar") && self.browser.query.is_empty() {
            return None;
        }
        let text: String = s(&e["text"]).chars().filter(|c| !c.is_control()).collect();
        if text.is_empty() {
            return None;
        }
        self.browser_paste(&text);
        done
    }
    fn browser_wave(&self) -> Bounds {
        (8, self.browser_floor() + 27, self.w - 16, 38)
    }
    fn browser_head(&self) -> String {
        let (x, y, w, h) = self.browser_wave();
        match &self.browser.playing {
            Some((path, since, long))
                if *long > 0. && self.browser.file() == Some(path.as_str()) =>
            {
                let at = (since.elapsed().as_secs_f64() / long).clamp(0., 1.);
                let x = x + (at * f64::from(w - 2)) as i32;
                format!("left:{x}px;top:{y}px;width:2px;height:{h}px")
            }
            _ => "display:none".into(),
        }
    }
    pub(super) fn draw_browser(&self, b: &mut PageMarkup) {
        let (w, own) = (self.w, &self.browser);
        let text = match (own.typing, own.query.as_str()) {
            (true, text) => format!("{text}|"),
            (false, "") if own.tab == 0 => "Search sounds".into(),
            (false, "") => "Search devices".into(),
            (false, text) => text.into(),
        };
        let class = if own.typing { "find on" } else { "find" };
        b.add("bwFind", class, (8, 102, w - 16, 28), &text, "");
        b.hint("bwFind", "Search   /   Ctrl + F");
        icons::draw(b, (12, 102, 24, 28), 14, icons::SEARCH, "soft");
        if !own.query.is_empty() {
            let area = (w - 34, 105, 22, 22);
            b.icon(
                "bwClear",
                "slotKey",
                area,
                (icons::CLOSE, 11, "soft"),
                "Clear",
            );
        }
        let wide = (w - 16) / 3;
        for (i, name) in TABS.iter().enumerate() {
            let class = if own.tab == i {
                "paneTab on"
            } else {
                "paneTab"
            };
            let area = (8 + i as i32 * wide, 136, wide - 3, 24);
            b.add(&format!("bwTab{i}"), class, area, name, "");
        }
        if self.browser_top() > 166 {
            for (i, area) in self.browser_chips() {
                let class = if own.chip == Some(i) {
                    "chip on"
                } else {
                    "chip"
                };
                b.add(&format!("bwChip{i}"), class, area, finder::KINDS[i].0, "");
            }
        }
        let (top, shown) = (self.browser_top(), self.browser_rows());
        let many = own.lines.len() > shown;
        let right = w - if many { 16 } else { 8 };
        let rows = own.lines.iter().enumerate().skip(own.top).take(shown);
        for (j, line) in rows {
            self.browser_line(b, j, line, top + (j - own.top) as i32 * ROW, right);
        }
        if many {
            let tall = shown as i32 * ROW;
            let thumb = (tall * shown as i32 / own.lines.len() as i32).max(18);
            let most = (own.lines.len() - shown) as i32;
            let at = (tall - thumb) * (own.top as i32).min(most) / most;
            b.rect("shelfBar nohit", (w - 10, top + at, 4, thumb));
        }
        if own.lines.is_empty() {
            let waiting = if own.tab > 0 {
                !own.catalog.is_array()
            } else {
                own.index.is_none()
            };
            let text = match (waiting, own.tab) {
                (true, 0) => format!("Reading folders... {} sounds", own.counted),
                (true, _) => "Reading devices...".into(),
                _ => "Nothing matches.".into(),
            };
            b.text("muted", (14, top + 4, w - 28, 22), &text);
            if !waiting && own.tab == 0 {
                let text = "Search looks inside My folders.";
                b.text("muted", (14, top + 24, w - 28, 22), text);
            }
        }
        b.rect("bar", (0, self.browser_floor(), w, PANEL + 31));
        if own.tab > 0 {
            self.draw_device_panel(b);
        } else {
            self.draw_sound_panel(b);
        }
    }
    fn browser_line(&self, b: &mut PageMarkup, j: usize, line: &Line, y: i32, right: i32) {
        let (w, own) = (self.w, &self.browser);
        let class = match line {
            Line::File { path, .. } if own.picked.contains(path) => "soundRow picked",
            _ if j == own.sel => "soundRow sel",
            _ => "soundRow",
        };
        let tall = ROW - 1;
        let name = match line {
            Line::Cap(text) => return b.text("cap", (12, y + 2, right - 20, tall), text),
            Line::Add => "Add a folder of sounds",
            Line::Folder { path, .. } | Line::File { path, .. } => title(path),
            Line::Device(i) => s(&own.catalog[*i]["name"]),
        };
        let row = format!("bwRow{j}");
        b.add(&row, class, (6, y, right - 6, tall), "", "");
        b.controls.push((row, name.to_owned()));
        let inset = |depth: i32| (depth * 13).min(w / 3);
        match line {
            Line::Add => b.text(
                "soundName adder",
                (16, y, right - 20, tall),
                "+ Add folder...",
            ),
            Line::Folder { depth, open, .. } => {
                let x = 16 + inset(*depth);
                b.disclosure(x, y + 11, *open, "#8fa1b8");
                icons::draw(b, (x + 7, y, 18, tall), 13, icons::FOLDER, "soft");
                let text = (x + 28, y, right - x - 32, tall);
                b.text("soundName folder", text, name);
            }
            Line::File { path, depth } => {
                let known = self.sounds.get(&json!(path));
                let live = own.playing.as_ref().is_some_and(|p| p.0 == *path);
                let class = if live { "soundName live" } else { "soundName" };
                let (x, wide) = (12 + inset(*depth), w >= 330);
                let facts = if wide { 98 } else { 56 };
                b.text(class, (x, y, right - x - facts, tall), stem(name));
                let long = samples::length(n(&known["seconds"]));
                b.text("noteTag", (right - 54, y, 50, tall), &long);
                if wide && let Some((text, heard)) = samples::tag(known) {
                    let class = match (samples::fits(known, self.song_scale()), heard) {
                        (true, _) => "noteTag fits",
                        (_, false) => "noteTag stated",
                        _ => "noteTag",
                    };
                    b.text(class, (right - 96, y, 38, tall), &text);
                }
            }
            Line::Device(i) => {
                b.text("soundName", (18, y, right - 96, tall), name);
                let format = s(&own.catalog[*i]["format"]);
                let format = if format == "internal" { "" } else { format };
                b.text("noteTag stated", (right - 70, y, 64, tall), format);
            }
            Line::Cap(_) => {}
        }
    }
    fn draw_device_panel(&self, b: &mut PageMarkup) {
        let (w, y) = (self.w, self.browser_floor());
        let device = match self.browser.current() {
            Some(Line::Device(i)) => &self.browser.catalog[*i],
            _ => &V::Null,
        };
        let name = s(&device["name"]);
        let name = if name.is_empty() {
            "Choose a device"
        } else {
            name
        };
        b.text("title", (10, y + 5, w - 20, 20), name);
        b.text("muted", (10, y + 27, w - 20, 18), s(&device["description"]));
        let facts = ["manufacturer", "category"].map(|k| s(&device[k]));
        let facts: Vec<&str> = facts.into_iter().filter(|v| !v.is_empty()).collect();
        b.text("muted", (10, y + 47, w - 20, 18), &facts.join("   /   "));
        let (class, text) = if self.status.is_empty() {
            ("muted", "Drag it to a track, or below the last one.")
        } else {
            ("soundWarn", self.status.as_str())
        };
        b.text(class, (10, y + 67, w - 20, 18), text);
        if !device.is_null() {
            b.button("bwAdd", (w - 62, y + 88, 54, 23), "Add", true);
        }
    }
    fn draw_sound_panel(&self, b: &mut PageMarkup) {
        let (w, own, y) = (self.w, &self.browser, self.browser_floor());
        let keys = y + 88;
        let file = own.file();
        let known = file.map_or(&V::Null, |p| self.sounds.get(&json!(p)));
        let name = match (file, own.files().len()) {
            (_, count @ 2..) => format!("{count} sounds"),
            (Some(path), _) => stem(path).to_owned(),
            _ => "Choose a sound to hear it".into(),
        };
        b.text("title", (10, y + 5, w - 20, 20), &name);
        let (x, top, wide, tall) = self.browser_wave();
        b.add("bwWave", "soundWell", (x, top, wide, tall), "", "");
        let ink = [116, 232, 206, 255];
        kit::wave(b, known, (x + 2, top + 2, wide - 4, tall - 4), ink);
        let head = self.browser_head();
        b.add("bwHead", "hearHead nohit", (0, 0, 1, 1), "", &head);
        let facts = if !self.status.is_empty() {
            self.status.clone()
        } else if let Some((bpm, beats)) = file.and_then(|p| self.fitted(p)) {
            let bars = (beats / self.bar() * 100.).round() / 100.;
            let unit = if bars == 1. { "bar" } else { "bars" };
            format!("{bpm} BPM loop, {bars} {unit}. Fits the song")
        } else if file.is_some() {
            self.sound_facts(known).join("   /   ")
        } else if own.more > 0 {
            format!("First {MOST} of {} results", MOST + own.more)
        } else {
            format!("{} sounds in My folders", own.counted)
        };
        let class = if self.status.is_empty() {
            "muted"
        } else {
            "soundWarn"
        };
        b.text(class, (10, y + 67, w - 20, 18), &facts);
        let (shape, label) = if own.playing.is_some() {
            (icons::STOP, "Stop")
        } else {
            (icons::PLAY, "Play")
        };
        b.icon(
            "bwPlay",
            "control",
            (8, keys, 27, 23),
            (shape, 12, "go"),
            label,
        );
        let label = "Pick a random sound from this list";
        let dice = (icons::DICE, 14, "soft");
        b.icon("bwDice", "control", (38, keys, 27, 23), dice, label);
        let lit = |on| if on { "lit" } else { "tab" };
        b.add("bwAuto", lit(own.keep.auto), (69, keys, 42, 23), "Auto", "");
        b.hint("bwAuto", "Play sounds as they are selected");
        b.add("bwFit", lit(own.keep.fit), (114, keys, 32, 23), "Fit", "");
        b.hint("bwFit", "Stretch loops to the song's tempo");
        let gain = format!("{}%", own.keep.gain);
        b.add("bwGain", "tab", (149, keys, 42, 23), &gain, "");
        b.hint("bwGain", "Preview level. Turn the wheel");
        if file.is_some() {
            b.button("bwAdd", (w - 58, keys, 50, 23), "Add", true);
        }
    }
}

/// What Explorer drags in: sounds, or else folders of them.
pub(super) fn outside(paths: &[String]) -> Option<Cargo> {
    let files: Vec<String> = paths
        .iter()
        .filter(|p| finder::audio(title(p)))
        .cloned()
        .collect();
    if !files.is_empty() {
        return Some(Cargo::Files(files));
    }
    let folders = paths.iter().filter(|p| Path::new(p).is_dir());
    let folders: Vec<String> = folders.cloned().collect();
    (!folders.is_empty()).then_some(Cargo::Folders(folders))
}

#[cfg(test)]
#[path = "browser_tests.rs"]
mod checks;
