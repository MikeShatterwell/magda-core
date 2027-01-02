// SPDX-License-Identifier: GPL-3.0-or-later
//! The Drum Grid as a drum machine: pads, a sample display and a shelf of files.
use super::*;
use std::time::{Duration, Instant};
use view::PageMarkup;

type Bounds = (i32, i32, i32, i32);
const ROW: i32 = 26;
const PADS: usize = 64;
/// Sampler parameters by index, in the order they matter for a drum.
const KNOBS: [i64; 5] = [4, 0, 1, 2, 3];
const PITCH: i64 = 4;
const FINE: i64 = 5;
const START: i64 = 7;
const END: i64 = 8;

/// The files to pick from, listed from a folder or found in the media index.
#[derive(Default)]
struct Shelf {
    path: String,
    /// The folder last opened for a pad. A folder the player opened stays.
    asked: Option<String>,
    own: bool,
    data: V,
    query: String,
    typing: bool,
    indexed: bool,
    waiting: bool,
    visible: Vec<usize>,
    top: usize,
    /// Only files in the song's key.
    keyed: bool,
}
#[derive(Default)]
pub(super) struct Kit {
    pub open: bool,
    grid: V,
    pad: usize,
    track: i64,
    revision: i64,
    shelf: Shelf,
    /// The file on its way to a pad, to be heard when it arrives.
    loading: Option<(usize, String)>,
    hit: Option<(i64, Instant)>,
    /// Restart the note even when it is still sounding.
    pub again: bool,
    /// The pad level or pan knob being turned, and where it stands.
    pub turn: Option<(bool, f64)>,
}
fn same(a: &str, b: &str) -> bool {
    let flat = |t: &str| t.replace('\\', "/").to_lowercase();
    flat(a) == flat(b)
}
fn folder(path: &str) -> &str {
    path.rfind(['/', '\\']).map_or("", |i| &path[..i])
}
/// A folder's own name, or the drive when it is one.
pub(super) fn folder_name(path: &str) -> &str {
    path.rsplit(['/', '\\'])
        .find(|t| !t.is_empty())
        .unwrap_or("Samples")
}
fn stem(file: &str) -> &str {
    file.rfind('.')
        .filter(|i| *i > 0)
        .map_or(file, |i| &file[..i])
}
fn media(mode: &str, path: &str) -> V {
    op(
        "workspace.media",
        json!({"mode":mode,"path":path,"gain":0.5}),
    )
}
impl Shelf {
    fn browse(&mut self, path: &str) -> V {
        self.indexed = false;
        self.waiting = true;
        self.typing = false;
        self.query.clear();
        self.top = 0;
        media("browse", path)
    }
    fn search(&mut self) -> V {
        self.indexed = true;
        self.waiting = true;
        self.typing = false;
        self.own = true;
        self.top = 0;
        op(
            "workspace.media",
            json!({"mode":"database","path":self.path,"query":self.query,"tags":false,"offset":0,"shape":"","seed":-1}),
        )
    }
    fn filter(&mut self, sounds: &samples::Sounds, scale: Option<scales::Scale>) {
        let words = self.query.to_lowercase();
        self.visible = rows(&self.data["entries"])
            .iter()
            .enumerate()
            .filter(|(_, v)| {
                let name = s(&v["name"]).to_lowercase();
                (self.indexed || words.split_whitespace().all(|w| name.contains(w)))
                    && (!self.keyed
                        || yes(&v["dir"])
                        || samples::fits(sounds.get(&v["path"]), scale))
            })
            .map(|(i, _)| i)
            .collect();
        self.top = 0;
    }
    fn entry(&self, row: usize) -> &V {
        self.visible
            .get(row)
            .map_or(&V::Null, |i| &self.data["entries"][*i])
    }
    fn row_of(&self, path: &str) -> Option<usize> {
        (0..self.visible.len()).find(|i| same(s(&self.entry(*i)["path"]), path))
    }
    /// The next file after `path`, passing over folders.
    fn step(&self, path: &str, forward: bool) -> Option<usize> {
        let files: Vec<usize> = (0..self.visible.len())
            .filter(|i| !yes(&self.entry(*i)["dir"]))
            .collect();
        let at = self
            .row_of(path)
            .and_then(|r| files.iter().position(|f| *f == r));
        match at {
            Some(i) => files.get(i.checked_add_signed(if forward { 1 } else { -1 })?),
            None => files.first(),
        }
        .copied()
    }
}

/// Where the parts of the machine sit in a window of this size.
struct Plan {
    pads: Bounds,
    deck: Bounds,
    shelf: Bounds,
    /// Knobs across, and rows of them.
    knobs: (i32, i32),
}
impl Workspace {
    pub(super) fn is_grid(&self, d: &V) -> bool {
        yes(&d["kit"])
            || d["devicePath"].is_object()
                && rows(&self.model["pads"])
                    .iter()
                    .any(|p| p["gridPath"] == d["devicePath"])
    }
    pub(super) fn kit_shown(&self) -> bool {
        self.page == Devices && self.kit.open && !self.rack.panel.open
    }
    /// The Drum Grid in view, which can sit on a parent of the selected track.
    pub(super) fn kit_holds(&self, d: &V) -> bool {
        self.kit.open && d["trackId"] == self.kit.grid["trackId"]
    }
    fn grid_index(&self) -> Option<usize> {
        rows(&self.model["devices"])
            .iter()
            .position(|d| d["devicePath"] == self.kit.grid)
    }
    fn kit_pad(&self, index: usize) -> &V {
        rows(&self.model["pads"])
            .iter()
            .find(|p| p["gridPath"] == self.kit.grid && p["index"] == index)
            .unwrap_or(&V::Null)
    }
    /// The device that makes the pad's sound, ahead of its effects.
    fn kit_voice(&self, index: usize) -> Option<usize> {
        let devices = rows(&self.model["devices"]);
        let found: Vec<usize> = rows(&self.kit_pad(index)["devicePaths"])
            .iter()
            .filter_map(|path| devices.iter().position(|d| d["devicePath"] == *path))
            .collect();
        found
            .iter()
            .find(|i| yes(&devices[**i]["instrument"]))
            .or(found.first())
            .copied()
    }
    fn kit_name(&self, index: usize) -> String {
        let pad = self.kit_pad(index);
        let (name, file) = (s(&pad["name"]), s(&pad["sample"]["file"]));
        if name.is_empty() { stem(file) } else { name }.to_owned()
    }
    fn first_pad(&self) -> usize {
        (0..PADS)
            .find(|i| yes(&self.kit_pad(*i)["populated"]))
            .unwrap_or(0)
    }
    /// The grid a kit part belongs to, and the pad it carries.
    pub(super) fn lane_pad(&self, track: i64) -> Option<(usize, usize)> {
        let pad = rows(&self.model["pads"])
            .iter()
            .find(|p| p["channelTrackId"].as_i64() == Some(track))?;
        let grid = rows(&self.model["devices"])
            .iter()
            .position(|d| d["devicePath"] == pad["gridPath"])?;
        Some((grid, id(&pad["index"]).max(0) as usize))
    }
    pub(super) fn kit_open(&mut self, device: usize, pad: Option<usize>) -> V {
        let grid = self.model["devices"][device]["devicePath"].clone();
        let shelf = std::mem::take(&mut self.kit.shelf);
        let kept = (grid == self.kit.grid).then_some(self.kit.pad);
        self.switch(Devices);
        self.graph = Default::default();
        self.catalog = V::Null;
        self.kit = Kit {
            open: true,
            grid,
            track: self.track,
            shelf,
            ..Default::default()
        };
        let pad = pad.or(kept).unwrap_or_else(|| self.first_pad());
        self.kit_select(pad)
    }
    fn kit_select(&mut self, pad: usize) -> V {
        self.rebuild = true;
        self.kit.pad = pad.min(PADS - 1);
        self.kit.revision = id(&self.model["revision"]);
        let voice = self
            .kit_voice(self.kit.pad)
            .map(|i| self.model["devices"][i]["devicePath"].clone());
        let next = voice.clone().unwrap_or_else(|| self.kit.grid.clone());
        if next != self.device {
            self.rack = Default::default();
            self.params = V::Null;
            self.device = next;
        }
        if voice.is_none() {
            return self.kit_follow();
        }
        op(
            "devices.listParameters",
            json!({"devicePath":self.device,"assignedOnly":true}),
        )
    }
    /// Show the files around the pad's sample, unless the player chose a folder.
    pub(super) fn kit_follow(&mut self) -> V {
        if !self.kit.open || self.kit.shelf.own {
            return V::Null;
        }
        let at = |k: usize| folder(s(&self.kit_pad(k)["sample"]["path"])).to_owned();
        let mut wanted = at(self.kit.pad);
        if wanted.is_empty() {
            if self.kit.shelf.asked.is_some() {
                return V::Null;
            }
            wanted = at(self.first_pad());
        }
        if self.kit.shelf.asked.as_deref() == Some(wanted.as_str()) {
            return V::Null;
        }
        self.kit.shelf.asked = Some(wanted.clone());
        self.kit.shelf.browse(&wanted)
    }
    /// Keep up with a project that changed underneath.
    pub(super) fn kit_sync(&mut self) -> V {
        if !self.kit.open {
            return V::Null;
        }
        if self.grid_index().is_none() {
            self.kit.open = false;
            return V::Null;
        }
        if self.track != self.kit.track {
            if let Some((grid, pad)) = self.lane_pad(self.track) {
                return self.kit_open(grid, Some(pad));
            }
            if let Some(source::Source::Pads(grid)) = self.track_source(self.track) {
                return self.kit_open(grid, None);
            }
            self.kit.open = false;
            return V::Null;
        }
        if let Some((pad, path)) = &self.kit.loading
            && same(s(&self.kit_pad(*pad)["sample"]["path"]), path)
        {
            let pad = *pad;
            self.kit.loading = None;
            // During playback the song already plays it.
            if !yes(&self.transport["playing"]) {
                self.kit_strike(pad);
            }
        }
        if self.kit.revision == id(&self.model["revision"]) || self.press.is_some() {
            return V::Null;
        }
        self.kit_select(self.kit.pad)
    }
    fn kit_strike(&mut self, pad: usize) {
        let row = self.kit_pad(pad);
        if !yes(&row["populated"]) {
            return;
        }
        let length = n(&row["sample"]["seconds"]);
        let length = if length > 0. { length } else { 0.4 }.clamp(0.15, 2.);
        self.kit.hit = Some((
            pad as i64 + 24,
            Instant::now() + Duration::from_secs_f64(length),
        ));
        self.kit.again = true;
    }
    pub(super) fn kit_sounding(&self) -> Vec<(i64, i64)> {
        if let Some((note, until)) = self.kit.hit
            && Instant::now() < until
        {
            return vec![(note, 100)];
        }
        // A pad held down keeps playing, as a key does.
        match self.press.as_ref().map(|p| input::split(&p.target)) {
            Some(("kitPad", k)) if yes(&self.kit_pad(k as usize)["populated"]) => {
                vec![(k + 24, 100)]
            }
            _ => vec![],
        }
    }
    pub(super) fn kit_grid(&self) -> &V {
        &self.kit.grid
    }
    pub(super) fn kit_track(&self) -> &V {
        &self.kit.grid["trackId"]
    }
    /// A pad sounds as it is pressed, not when it is let go.
    pub(super) fn kit_down(&mut self) {
        if let Some(p) = &self.press
            && let ("kitPad", k) = input::split(&p.target)
        {
            self.kit_strike(k as usize);
        }
    }
    fn kit_param(&self, index: i64) -> Option<usize> {
        rows(&self.params).iter().position(|p| p["index"] == index)
    }
    /// How long the sample is, and where the part that plays starts and ends.
    fn kit_range(&self) -> (f64, f64, f64) {
        let long = n(&self.kit_pad(self.kit.pad)["sample"]["seconds"]);
        let read = |index| {
            let k = self.kit_param(index)?;
            Some(match self.rack.panel.draft {
                Some((held, value)) if held == k => value,
                _ => n(&self.params[k]["currentValue"]),
            })
        };
        let start = read(START).unwrap_or(0.).clamp(0., long);
        let end = read(END).filter(|v| *v > start).unwrap_or(long).min(long);
        (long, start, end)
    }
    /// Load a file on a pad. Everything else about the pad stays as it is.
    fn kit_load(&mut self, pad: usize, path: &str) -> V {
        self.rebuild = true;
        if path.is_empty() {
            return V::Null;
        }
        self.kit.pad = pad;
        self.kit.loading = Some((pad, path.to_owned()));
        op(
            "workspace.pad",
            json!({"gridPath":self.kit.grid,"padIndex":pad,"path":path}),
        )
    }
    /// The file the pad plays, or is about to.
    fn kit_file(&self) -> &str {
        match &self.kit.loading {
            Some((pad, path)) if *pad == self.kit.pad => path,
            _ => s(&self.kit_pad(self.kit.pad)["sample"]["path"]),
        }
    }
    fn kit_step(&mut self, forward: bool) -> V {
        let Some(row) = self.kit.shelf.step(self.kit_file(), forward) else {
            return V::Null;
        };
        self.kit_show_row(row);
        let path = s(&self.kit.shelf.entry(row)["path"]).to_owned();
        self.kit_load(self.kit.pad, &path)
    }
    fn kit_lines(&self) -> usize {
        ((self.plan().shelf.3 - 92) / ROW).max(1) as usize
    }
    fn kit_show_row(&mut self, row: usize) {
        let lines = self.kit_lines();
        let top = self.kit.shelf.top;
        if row < top || row >= top + lines {
            self.kit.shelf.top = row.saturating_sub(lines / 2);
        }
    }
    pub(super) fn kit_files(&mut self, mut data: V) {
        let shelf = &mut self.kit.shelf;
        if !shelf.waiting {
            return;
        }
        shelf.waiting = false;
        shelf.path = s(&data["path"]).to_owned();
        if !shelf.indexed
            && let Some(items) = data["entries"].as_array_mut()
        {
            items.sort_by_cached_key(|e| (!yes(&e["dir"]), s(&e["name"]).to_lowercase()));
        }
        shelf.data = data;
        self.kit_filter();
        if let Some(row) = self.kit.shelf.row_of(self.kit_file()) {
            self.kit_show_row(row);
        }
    }
    fn kit_filter(&mut self) {
        let scale = self.song_scale();
        self.kit.shelf.filter(&self.sounds, scale);
    }
    /// Notes have come in, which can change what the key filter lets through.
    pub(super) fn kit_refresh(&mut self) {
        if self.kit.open && self.kit.shelf.keyed {
            let top = self.kit.shelf.top;
            self.kit_filter();
            let last = self
                .kit
                .shelf
                .visible
                .len()
                .saturating_sub(self.kit_lines());
            self.kit.shelf.top = top.min(last);
        }
    }
    /// The pitch the pad plays at, once tuned.
    fn kit_pitch(&self) -> Option<f64> {
        let sample = &self.kit_pad(self.kit.pad)["sample"];
        let (pitch, fine) = self.kit_tuning()?;
        (id(&sample["zones"]) < 2).then_some(())?;
        Some(sample["note"].as_f64()? + n(&sample["shift"]) + pitch + fine / 100.)
    }
    fn kit_tuning(&self) -> Option<(f64, f64)> {
        let voice = self.kit_voice(self.kit.pad)?;
        yes(&self.model["devices"][voice]["sampler"]).then_some(())?;
        let read = |index| Some(self.kit_reading(self.kit_param(index)?));
        Some((read(PITCH)?, read(FINE)?))
    }
    fn kit_reading(&self, k: usize) -> f64 {
        match self.rack.panel.draft {
            Some((held, value)) if held == k => value,
            _ => n(&self.params[k]["currentValue"]),
        }
    }
    /// The nearest note to tune the pad to: one in the song's key, when it has one.
    fn kit_goal(&self) -> Option<f64> {
        let now = self.kit_pitch()?;
        Some(
            self.song_scale()
                .map_or(now.round(), |k| k.closest(now) as f64),
        )
    }
    fn kit_tune(&mut self) -> V {
        let (Some(now), Some(goal), Some((pitch, fine))) =
            (self.kit_pitch(), self.kit_goal(), self.kit_tuning())
        else {
            return V::Null;
        };
        let total = pitch + fine / 100. + goal - now;
        let whole = total.round().clamp(-24., 24.);
        let cents = ((total - whole) * 100.).round().clamp(-100., 100.);
        self.kit_strike(self.kit.pad);
        op(
            "workspace.pad",
            json!({"gridPath":self.kit.grid,"padIndex":self.kit.pad,"pitch":whole,"fine":cents}),
        )
    }
    pub(super) fn kit_action(&mut self, what: &str, k: i64) -> V {
        self.rebuild = true;
        let row = k.max(0) as usize;
        if what == "kitLane" {
            let Some((grid, pad)) = self.lane_pad(k) else {
                return V::Null;
            };
            if self.track != k {
                return self.choose_track(k, slots::Then::Action(format!("kitLane{k}")));
            }
            return self.kit_open(grid, Some(pad));
        }
        if !self.kit.open {
            return V::Null;
        }
        let pad = self.kit_pad(self.kit.pad);
        let full = yes(&pad["populated"]);
        let flip = |key: &str| {
            op(
                "pads.update",
                json!({"gridPath":self.kit.grid,"padIndex":self.kit.pad,(key):!yes(&pad[key])}),
            )
        };
        match what {
            "kitPad" => return self.kit_select(row),
            "kitBank" => return self.kit_select(row.min(3) * 16 + self.kit.pad % 16),
            "kitTune" => return self.kit_tune(),
            "kitHit" => self.kit_strike(self.kit.pad),
            "kitPrev" => return self.kit_step(false),
            "kitNext" => return self.kit_step(true),
            "kitMute" if full => return flip("muted"),
            "kitSolo" if full => return flip("solo"),
            "kitClear" if full => {
                self.status = "Pad emptied. Ctrl + Z brings it back.".into();
                return op(
                    "pads.clear",
                    json!({"gridPath":self.kit.grid,"padIndex":self.kit.pad}),
                );
            }
            "kitMore" => {
                if let Some(voice) = self.kit_voice(self.kit.pad) {
                    let kit = std::mem::take(&mut self.kit);
                    let request = self.action(&format!("open{voice}"));
                    self.kit = kit;
                    return request;
                }
            }
            "kitClose" => {
                self.kit.open = false;
                if let Some(grid) = self.grid_index() {
                    return self.action(&format!("device{grid}"));
                }
            }
            "kitRow" => {
                let entry = self.kit.shelf.entry(row);
                let path = s(&entry["path"]).to_owned();
                if yes(&entry["dir"]) {
                    self.kit.shelf.own = true;
                    return self.kit.shelf.browse(&path);
                }
                return self.kit_load(self.kit.pad, &path);
            }
            "kitPlay" => return media("play", s(&self.kit.shelf.entry(row)["path"])),
            "kitUp" => {
                let up = s(&self.kit.shelf.data["parent"]).to_owned();
                if !up.is_empty() {
                    self.kit.shelf.own = true;
                    return self.kit.shelf.browse(&up);
                }
            }
            "kitHome" => {
                self.kit.shelf.own = false;
                self.kit.shelf.asked = None;
                return self.kit_follow();
            }
            "kitKey" if self.song_scale().is_none() && !self.kit.shelf.keyed => {
                self.status = "Set the song's key in the piano roll first.".into();
            }
            "kitKey" => {
                self.kit.shelf.keyed = !self.kit.shelf.keyed;
                self.kit_filter();
            }
            "kitPlaces" => {
                let shelf = &mut self.kit.shelf;
                shelf.indexed = false;
                shelf.query.clear();
                shelf.path = "Places".into();
                let roots: Vec<V> = rows(&shelf.data["roots"])
                    .iter()
                    .map(|root| json!({"name":folder_name(s(root)),"path":root,"dir":true}))
                    .collect();
                shelf.data["entries"] = V::Array(roots);
                self.kit_filter();
            }
            "kitFind" => self.kit.shelf.typing = true,
            "kitAll" if self.kit.shelf.indexed => return self.kit_action("kitHome", 0),
            "kitAll" => return self.kit.shelf.search(),
            _ => {}
        }
        V::Null
    }
    pub(super) fn kit_wheel(&mut self, x: i32, by: i32) {
        let (l, _, w, _) = self.plan().shelf;
        if x >= l && x < l + w {
            let last = self
                .kit
                .shelf
                .visible
                .len()
                .saturating_sub(self.kit_lines());
            let top = (self.kit.shelf.top as i32 + by).max(0) as usize;
            self.kit.shelf.top = top.min(last);
            self.rebuild = true;
        }
    }
    /// Keys the kit takes. The rest keep their usual meaning.
    pub(super) fn kit_key(&mut self, e: &V, key: &str) -> Option<V> {
        if yes(&e["ctrl"]) || yes(&e["alt"]) {
            return None;
        }
        if self.kit.shelf.typing {
            self.rebuild = true;
            let shelf = &mut self.kit.shelf;
            match key {
                "escape" | "tab" => shelf.typing = false,
                "return" | "enter" if shelf.indexed || shelf.visible.is_empty() => {
                    return Some(shelf.search());
                }
                "return" | "enter" => shelf.typing = false,
                "up" | "cursor up" => return Some(self.kit_step(false)),
                "down" | "cursor down" => return Some(self.kit_step(true)),
                _ => {
                    if key == "backspace" {
                        shelf.query.pop();
                    } else if shelf.query.len() < 80 {
                        let text = s(&e["text"]).chars().filter(|c| !c.is_control());
                        shelf.query.extend(text);
                    }
                    if !shelf.indexed {
                        self.kit_filter();
                    }
                }
            }
            return Some(V::Null);
        }
        match key {
            "escape" if self.press.is_none() => Some(self.kit_action("kitClose", 0)),
            "up" | "cursor up" => Some(self.kit_step(false)),
            "down" | "cursor down" => Some(self.kit_step(true)),
            // Never let Delete reach a clip selected in another window.
            "delete" | "backspace" => Some(V::Null),
            _ => None,
        }
    }

    fn turned(&self, p: &Press, x: f64, y: f64, shift: bool) -> (bool, f64) {
        let pan = p.target == "kitPan";
        let pad = self.kit_pad(self.kit.pad);
        let by = ((x - p.x) - (y - p.y)) / if shift { 1600. } else { 160. };
        let value = if p.clicks >= 2 {
            0.
        } else if pan {
            (n(&pad["pan"]) + by * 2.).clamp(-1., 1.)
        } else {
            (n(&pad["levelDb"]) + by * 40.).clamp(-60., 6.)
        };
        (pan, value)
    }
    /// Where a dragged start or end flag would leave its parameter.
    fn trimmed(&self, p: &Press, x: f64) -> Option<(usize, f64)> {
        let (long, start, end) = self.kit_range();
        let (l, _, w, _) = self.lcd_area();
        let at = ((x - l as f64) / w.max(1) as f64).clamp(0., 1.) * long;
        let gap = (long * 0.01).max(0.002);
        Some(if p.target == "kitStart" {
            (self.kit_param(START)?, at.min(end - gap).max(0.))
        } else {
            (self.kit_param(END)?, at.max(start + gap).min(long))
        })
    }
    /// The pad a dragged file or pad would land on.
    fn kit_under(&self, x: f64, y: f64) -> Option<usize> {
        match input::split(&self.target(x, y)) {
            ("kitPad", k) => Some(k as usize),
            _ => None,
        }
    }
    pub(super) fn kit_drag(&mut self, x: f64, y: f64, shift: bool) -> bool {
        let Some(p) = self.press.clone() else {
            return false;
        };
        let (what, k) = input::split(&p.target);
        match what {
            "kitLevel" | "kitPan" => {
                self.kit.turn = Some(self.turned(&p, x, y, shift));
                self.rebuild = true;
            }
            "kitStart" | "kitEnd" => {
                self.rack.panel.draft = self.trimmed(&p, x);
                self.rebuild = true;
            }
            "kitRow" | "kitPlay" | "kitPad" => {
                let over = self
                    .kit_under(x, y)
                    .filter(|o| what != "kitPad" || *o != k as usize)
                    .filter(|_| (x - p.x).hypot(y - p.y) > 3.)
                    .and_then(|o| self.doc.element_by_id(&format!("kitPad{o}")))
                    .and_then(|node| self.doc.element_rect(node));
                if let Some(ghost) = self.doc.element_by_id("ghost") {
                    let style = over.map_or("display:none".into(), |r| {
                        format!(
                            "left:{}px;top:{}px;width:{}px;height:{}px",
                            r.x, r.y, r.w, r.h
                        )
                    });
                    self.doc.set_attr(ghost, "style", Some(&style));
                }
            }
            _ => return what.starts_with("kit"),
        }
        true
    }
    pub(super) fn kit_release(&mut self, p: &Press, x: f64, y: f64, shift: bool) -> V {
        self.kit.turn = None;
        let (what, k) = input::split(&p.target);
        let row = k.max(0) as usize;
        let moved = (x - p.x).hypot(y - p.y) > 3.;
        match what {
            "kitLevel" | "kitPan" if moved || p.clicks >= 2 => {
                let (pan, value) = self.turned(p, x, y, shift);
                let key = if pan { "pan" } else { "levelDb" };
                return op(
                    "pads.update",
                    json!({"gridPath":self.kit.grid,"padIndex":self.kit.pad,(key):value}),
                );
            }
            "kitStart" | "kitEnd" if moved || p.clicks >= 2 => {
                let next = if p.clicks < 2 {
                    self.trimmed(p, x)
                } else if what == "kitEnd" {
                    self.kit_param(END).map(|i| (i, self.kit_range().0))
                } else {
                    self.kit_param(START).map(|i| (i, 0.))
                };
                return next.map_or(V::Null, |(i, v)| self.param_value(i, v));
            }
            "kitRow" | "kitPlay" if moved && !yes(&self.kit.shelf.entry(row)["dir"]) => {
                let path = s(&self.kit.shelf.entry(row)["path"]).to_owned();
                if let Some(pad) = self.kit_under(x, y) {
                    return self.kit_load(pad, &path);
                }
            }
            "kitPad" if moved => {
                if let Some(to) = self.kit_under(x, y).filter(|to| *to != row) {
                    self.kit.pad = to;
                    return op(
                        "pads.swap",
                        json!({"gridPath":self.kit.grid,"padA":row,"padB":to}),
                    );
                }
            }
            _ => {}
        }
        if self.target(x, y) == p.target {
            self.kit_action(what, k)
        } else {
            V::Null
        }
    }
    /// An audio file dropped from Explorer, on a pad or anywhere else.
    pub(super) fn kit_drop(&mut self, e: &V) -> V {
        let pad = self.kit_under(n(&e["x"]), n(&e["y"]));
        self.kit_load(pad.unwrap_or(self.kit.pad), s(&e["path"]))
    }

    fn plan(&self) -> Plan {
        let top = 135;
        let h = (self.h - 41 - top).max(60);
        let (l, w) = (14, self.w - 28);
        if w < 560 {
            // No room for three columns: the shelf goes under the display.
            let pads = (w * 46 / 100).max(150);
            let (x, right) = (l + pads + 10, w - pads - 10);
            let deck = (h * 34 / 100).clamp(62, 120);
            return Plan {
                pads: (l, top, pads, h),
                deck: (x, top, right, deck),
                shelf: (x, top + deck + 8, right, h - deck - 8),
                knobs: (0, 0),
            };
        }
        let pads = (h * 13 / 10).clamp(210, (w * 36 / 100).max(210));
        let shelf = (w * 27 / 100).clamp(176, 380);
        let deck = w - pads - shelf - 24;
        let across = (deck / 52).clamp(1, 7);
        let room = ((h - 116) / 82).max(0);
        Plan {
            pads: (l, top, pads, h),
            deck: (l + pads + 12, top, deck, h),
            shelf: (l + pads + deck + 24, top, shelf, h),
            knobs: (across, ((6 + across) / across).min(room)),
        }
    }
    fn screen(&self) -> Bounds {
        let plan = self.plan();
        let (x, y, w, h) = plan.deck;
        let below = if plan.knobs.0 == 0 {
            0
        } else {
            42 + plan.knobs.1 * 82
        };
        (x, y, w, (h - below).max(56))
    }
    fn lcd_area(&self) -> Bounds {
        let (x, y, w, h) = self.screen();
        (
            x + 12,
            y + 28,
            w - 24,
            (h - if h < 74 { 36 } else { 52 }).max(18),
        )
    }
    pub(super) fn draw_kit(&self, b: &mut PageMarkup) {
        let (w, h) = (self.w, self.h);
        b.rect("rig nohit", (4, 98, w - 8, h - 31 - 100));
        for (x, y) in [
            (9, 103),
            (w - 18, 103),
            (9, h - 32 - 13),
            (w - 18, h - 32 - 13),
        ] {
            b.rect("screw nohit", (x, y, 9, 9));
            b.rect("screwSlot nohit", (x + 1, y + 4, 7, 1));
        }
        let plan = self.plan();
        self.kit_top(b);
        self.kit_pads(b, plan.pads);
        self.kit_screen(b);
        if plan.knobs.0 > 0 {
            self.kit_deck(b, &plan);
        }
        self.kit_shelf(b, plan.shelf);
    }
    fn kit_top(&self, b: &mut PageMarkup) {
        let end = self.w - 24;
        b.add(
            "kitClose",
            "hardKey",
            (end - 92, 102, 92, 25),
            "All devices",
            "",
        );
        let banks = end - 110 - 4 * 34;
        if self.w >= 520 {
            b.text("silk", (banks - 40, 102, 36, 25), "BANK");
        }
        for (i, name) in ["A", "B", "C", "D"].into_iter().enumerate() {
            let x = banks + i as i32 * 34;
            b.add(
                &format!("kitBank{i}"),
                if self.kit.pad / 16 == i {
                    "hardKey down"
                } else {
                    "hardKey"
                },
                (x, 102, 30, 25),
                name,
                "padding-left:9px",
            );
            let used = (i * 16..i * 16 + 16).any(|k| yes(&self.kit_pad(k)["populated"]));
            b.rect(
                if used { "led mint nohit" } else { "led nohit" },
                (x + 5, 112, 5, 5),
            );
        }
        let track = find(&self.model["tracks"], id(self.kit_track()));
        let name = self
            .grid_index()
            .map_or("Drum Grid", |i| s(&self.model["devices"][i]["name"]));
        let title = format!("{}  /  {name}", s(&track["name"]));
        b.text("plate", (26, 102, banks - 74, 25), &title);
    }
    fn kit_pads(&self, b: &mut PageMarkup, (x, y, w, h): Bounds) {
        b.rect("well nohit", (x, y, w, h));
        let (cw, ch) = ((w - 9) / 4, (h - 9) / 4);
        let bank = self.kit.pad / 16 * 16;
        for i in 0..16 {
            // Pads count up from the bottom left, as on the hardware.
            let (l, t) = (x + 7 + i % 4 * cw, y + 6 + (3 - i / 4) * ch);
            let (pw, ph) = (cw - 5, ch - 6);
            let index = bank + i as usize;
            let pad = self.kit_pad(index);
            let full = yes(&pad["populated"]);
            let chosen = index == self.kit.pad;
            let class = match (full, chosen) {
                (true, true) => "drumPad lit",
                (true, false) => "drumPad",
                (false, true) => "drumPad empty lit",
                (false, false) => "drumPad empty",
            };
            let key = format!("kitPad{index}");
            let name = self.kit_name(index);
            b.add(&key, class, (l, t, pw, ph), "", "");
            b.controls.push((
                key,
                if full {
                    format!("Pad {}: {name}", index + 1)
                } else {
                    format!("Pad {} is empty. Pick a sample to fill it", index + 1)
                },
            ));
            b.text(
                if chosen && full {
                    "padNumber inked"
                } else {
                    "padNumber"
                },
                (l + 6, t + 2, 24, 13),
                &(index + 1).to_string(),
            );
            if !full {
                let ink = if chosen { "#ffd9a8" } else { "#66717f" };
                icons::draw(b, (l, t + 3, pw, ph - 3), 14, icons::PLUS, ink);
                continue;
            }
            let quiet = yes(&pad["muted"]);
            if quiet || yes(&pad["solo"]) {
                let led = if quiet {
                    "led amber nohit"
                } else {
                    "led blue nohit"
                };
                b.rect(led, (l + pw - 13, t + 6, 6, 6));
            }
            let label = 15;
            if ph >= 48 {
                let ink = if chosen {
                    [74, 40, 8, 235]
                } else if quiet {
                    [120, 130, 145, 150]
                } else {
                    [148, 214, 204, 215]
                };
                wave(
                    b,
                    &pad["sample"],
                    (l + 7, t + 15, pw - 14, ph - 19 - label),
                    ink,
                );
            }
            b.text(
                if chosen { "padName inked" } else { "padName" },
                (l + 5, t + ph - label - 3, pw - 10, label),
                &name,
            );
        }
    }
    fn kit_screen(&self, b: &mut PageMarkup) {
        let (x, y, w, h) = self.screen();
        b.rect("lcdGlass nohit", (x, y, w, h));
        let pad = self.kit_pad(self.kit.pad);
        let sample = &pad["sample"];
        // The note is what the pad sounds at now, with its tuning.
        let known = sample["seconds"].is_number() && !yes(&sample["missing"]);
        let (reading, class) = match self.kit_pitch() {
            Some(note) => (samples::spell_fully(note), "lcdText big right"),
            None if known && w >= 260 => ("No clear note".into(), "lcdText faint right"),
            None => (String::new(), "lcdText right"),
        };
        let side = if reading.is_empty() { 0 } else { 92 };
        b.text(class, (x + w - side - 12, y + 5, side, 19), &reading);
        let title = (x + 12, y + 5, w - side - 24, 19);
        if !sample.is_object() {
            let (name, line) = if yes(&pad["populated"]) {
                (
                    self.kit_name(self.kit.pad),
                    "This pad plays a device, not a sample.",
                )
            } else {
                ("Empty pad".into(), "Click a sample to put it here.")
            };
            b.text("lcdText big", title, &name);
            b.text("lcdText", (x + 12, y + 28, w - 24, 20), line);
            return;
        }
        b.text(
            "lcdText big",
            title,
            &format!("{}  {}", self.kit.pad + 1, s(&sample["file"])),
        );
        let area = self.lcd_area();
        let (l, t, ww, wh) = area;
        if yes(&sample["missing"]) {
            let line = "File not found. Pick another sample.";
            b.text("lcdText warn", (l, t, ww, 20), line);
            return;
        }
        b.rect("lcdAxis nohit", (l, t + wh / 2, ww, 1));
        wave(b, sample, area, [20, 52, 44, 240]);
        let (long, start, end) = self.kit_range();
        let foot = y + h - 22;
        if long > 0. && self.kit_param(START).is_some() && self.kit_param(END).is_some() {
            let at = |v: f64| l + (v / long * ww as f64).round() as i32;
            let (a, z) = (at(start), at(end));
            b.rect("lcdShade nohit", (l, t, a - l, wh));
            b.rect("lcdShade nohit", (z, t, l + ww - z, wh));
            for (name, edge, side, tip) in [
                ("kitStart", a, 0, "Drag to move where it starts"),
                ("kitEnd", z - 2, -7, "Drag to move where it ends"),
            ] {
                b.rect("lcdFlag nohit", (edge, t, 2, wh));
                b.rect("lcdFlag nohit", (edge + side, t, 9, 10));
                b.add(name, "", (edge - 6, t, 14, wh), "", "");
                b.controls.push((name.into(), tip.into()));
            }
            let text = format!("{start:.3} to {end:.3} of {long:.2} s");
            if h >= 74 && ww >= 260 {
                b.text("lcdText", (l, foot, ww - 108, 16), &text);
            }
        }
        if h < 74 {
            return;
        }
        let zones = id(&sample["zones"]);
        if let (Some(now), Some(goal)) = (self.kit_pitch(), self.kit_goal()) {
            let area = (l + ww - 100, foot - 2, 100, 19);
            if (goal - now).abs() < 0.015 {
                let keyed = self.song_scale().is_some();
                let text = if keyed { "In key" } else { "In tune" };
                b.text("lcdText right", area, text);
            } else {
                let text = format!("Tune to {}", samples::spell(goal).0);
                b.add("kitTune", "softKey", area, &text, "");
                b.controls.retain(|c| c.0 != "kitTune");
                let tip = self.song_scale().map_or("The nearest note".into(), |k| {
                    format!("The nearest note in {}", k.title())
                });
                b.controls.push(("kitTune".into(), tip));
            }
        } else {
            let text = if zones > 1 {
                format!("{zones} samples")
            } else if ww < 260 {
                format!("{long:.2} s")
            } else {
                String::new()
            };
            b.text("lcdText right", (l + ww - 90, foot, 90, 16), &text);
        }
    }
    fn kit_deck(&self, b: &mut PageMarkup, plan: &Plan) {
        let (x, y, w, h) = plan.deck;
        let (_, sy, _, sh) = self.screen();
        let keys = sy + sh + 8;
        let pad = self.kit_pad(self.kit.pad);
        let full = yes(&pad["populated"]);
        let step = (w + 5) / 7;
        let wide = step >= 52;
        for (i, (name, label, shape, tip)) in [
            (
                "kitPrev",
                "",
                icons::LEFT,
                "Load the previous sample in the folder",
            ),
            ("kitHit", "", icons::PLAY, "Play this pad"),
            (
                "kitNext",
                "",
                icons::RIGHT,
                "Load the next sample in the folder",
            ),
            ("kitMute", "Mute", "", "Mute this pad"),
            ("kitSolo", "Solo", "", "Solo this pad"),
            ("kitClear", "Clear", icons::ERASER, "Empty this pad"),
            (
                "kitMore",
                "More",
                icons::MORE,
                "Every control of this pad's sound",
            ),
        ]
        .into_iter()
        .enumerate()
        {
            let area = (x + i as i32 * step, keys, step - 5, 26);
            let on = i == 3 && yes(&pad["muted"]) || i == 4 && yes(&pad["solo"]);
            let class = match (full || i == 0 || i == 2, on) {
                (_, true) => "hardKey down",
                (true, _) => "hardKey",
                _ => "hardKey idle",
            };
            let text = if wide || shape.is_empty() { label } else { "" };
            let text = if wide || text.is_empty() {
                text
            } else {
                &text[..1]
            };
            let led = matches!(i, 3 | 4) && step >= 34;
            let shift = if led { "padding-left:9px" } else { "" };
            b.add(name, class, area, text, shift);
            b.controls.retain(|c| c.0 != name);
            b.controls.push((name.into(), tip.into()));
            if text.is_empty() {
                let live = full || i == 0 || i == 2;
                icons::draw(b, area, 13, shape, if live { "#dfe7f0" } else { "#6f7a88" });
            } else if led {
                let led = match (on, i) {
                    (true, 3) => "led amber nohit",
                    (true, _) => "led blue nohit",
                    _ => "led nohit",
                };
                b.rect(led, (area.0 + 5, keys + 10, 5, 5));
            }
        }
        let (across, lines) = plan.knobs;
        if !full || lines == 0 {
            return;
        }
        let cell = w / across;
        let top = y + h - lines * 82 + 2;
        let spot = |place: i32| {
            (place / across < lines).then_some((
                x + place % across * cell,
                top + place / across * 82,
                cell,
            ))
        };
        for pan in [false, true] {
            let Some(area) = spot(i32::from(pan)) else {
                return;
            };
            let (key, field, label) = if pan {
                ("kitPan", "pan", "PAN")
            } else {
                ("kitLevel", "levelDb", "LEVEL")
            };
            let value = match self.kit.turn {
                Some((which, v)) if which == pan => v,
                _ => n(&pad[field]),
            };
            let (text, at) = if pan {
                let text = match (value * 100.).round() as i32 {
                    0 => "Centre".into(),
                    v if v < 0 => format!("{} L", -v),
                    v => format!("{v} R"),
                };
                (text, (value + 1.) / 2.)
            } else {
                (format!("{value:.1} dB"), (value + 34.) / 40.)
            };
            knob(b, key, area, (label, &text), at, 0);
        }
        let sampler = self
            .kit_voice(self.kit.pad)
            .is_some_and(|i| yes(&self.model["devices"][i]["sampler"]));
        let chosen: Vec<usize> = if sampler {
            KNOBS.iter().filter_map(|k| self.kit_param(*k)).collect()
        } else {
            (0..rows(&self.params).len().min(5)).collect()
        };
        for (place, k) in chosen.into_iter().enumerate() {
            let Some(area) = spot(place as i32 + 2) else {
                return;
            };
            let p = &self.params[k];
            let draft = self
                .rack
                .panel
                .draft
                .filter(|(held, _)| *held == k)
                .map(|d| d.1);
            let now = draft.unwrap_or(n(&p["currentValue"]));
            let text = match draft {
                // Drum attacks are a few milliseconds, which reads as 0.00 s.
                _ if s(&p["unit"]) == "s" && now < 0.1 => format!("{:.0} ms", now * 1000.),
                _ if sampler && p["index"] == PITCH && self.kit_tuning().is_some() => {
                    let (whole, cents) = self.kit_tuning().unwrap_or_default();
                    let text = format!("{:+.2}", whole + cents / 100.);
                    format!("{} st", text.trim_end_matches('0').trim_end_matches('.'))
                }
                Some(v) => instrument::display(p, v, true),
                None => chain::reading(p),
            };
            let label = match s(&p["name"]) {
                "Pitch" if sampler => "TUNE".into(),
                name => name.to_uppercase(),
            };
            knob(
                b,
                &format!("param{k}"),
                area,
                (&label, &text),
                instrument::position(p, draft),
                4,
            );
        }
    }
    fn kit_shelf(&self, b: &mut PageMarkup, (x, y, w, h): Bounds) {
        let shelf = &self.kit.shelf;
        b.rect("well nohit", (x, y, w, h));
        let places = w >= 230;
        for (i, (name, shape, tip)) in [
            ("kitUp", icons::UP, "Up to the folder above"),
            ("kitHome", icons::HOMING, "Back to this pad's folder"),
            ("kitPlaces", icons::FOLDER, "Pinned folders and drives"),
        ]
        .into_iter()
        .take(if places { 3 } else { 2 })
        .enumerate()
        {
            let area = (x + 6 + i as i32 * 31, y + 6, 28, 24);
            b.icon(name, "hardKey", area, (shape, 13, "#dfe7f0"), tip);
        }
        let place = if shelf.indexed {
            "All samples"
        } else {
            folder_name(&shelf.path)
        };
        let left = if places { 103 } else { 72 };
        b.text("label", (x + left, y + 6, w - left - 62, 24), place);
        b.add(
            "kitKey",
            if shelf.keyed {
                "hardKey down"
            } else {
                "hardKey"
            },
            (x + w - 57, y + 6, 52, 24),
            "In key",
            "",
        );
        b.controls.retain(|c| c.0 != "kitKey");
        let tip = self
            .song_scale()
            .map_or("Set the song's key in the piano roll first".into(), |k| {
                format!("Only samples that fit {}", k.title())
            });
        b.controls.push(("kitKey".into(), tip));
        let scale = self.song_scale();
        let all = if w >= 215 { 78 } else { 40 };
        b.add(
            "kitFind",
            if shelf.typing { "slotIn on" } else { "slotIn" },
            (x + 6, y + 35, w - all - 16, 26),
            "",
            "",
        );
        b.controls
            .push(("kitFind".into(), "Type to find a sample".into()));
        let typed = if shelf.typing {
            format!("{}|", shelf.query)
        } else if shelf.query.is_empty() {
            "Find a sample".to_owned()
        } else {
            shelf.query.clone()
        };
        b.text("finder", (x + 14, y + 35, w - all - 32, 26), &typed);
        b.add(
            "kitAll",
            if shelf.indexed {
                "hardKey down"
            } else {
                "hardKey"
            },
            (x + w - all - 5, y + 35, all, 26),
            if all > 50 { "All folders" } else { "All" },
            "",
        );
        let now = self.kit_file();
        let lines = self.kit_lines();
        let top = y + 67;
        for line in 0..lines {
            let row = shelf.top + line;
            let entry = shelf.entry(row);
            if entry.is_null() {
                break;
            }
            let t = top + line as i32 * ROW;
            let dir = yes(&entry["dir"]);
            let on = !dir && same(s(&entry["path"]), now);
            let class = match (on, dir) {
                (true, _) => "tag on",
                (_, true) => "tag folder",
                _ => "tag",
            };
            let name = s(&entry["name"]);
            b.add(
                &format!("kitRow{row}"),
                class,
                (x + 6, t, w - 14, ROW - 3),
                if dir { name } else { stem(name) },
                "",
            );
            let details = self.sounds.get(&entry["path"]);
            if !dir && let Some((note, heard)) = samples::tag(details) {
                let class = match (on, heard && samples::fits(details, scale)) {
                    (true, _) => "noteTag dark",
                    (_, true) => "noteTag fits",
                    _ if heard => "noteTag",
                    _ => "noteTag stated",
                };
                b.text(class, (x + w - 50, t, 38, ROW - 3), &note);
            }
            let mark = (x + 9, t + 1, 21, ROW - 5);
            if dir {
                icons::draw(b, mark, 13, icons::FOLDER, "#d9ae70");
            } else {
                b.icon(
                    &format!("kitPlay{row}"),
                    "listen",
                    mark,
                    (icons::PLAY, 10, if on { "#4a2a0a" } else { "#8fd8cb" }),
                    "Listen without loading",
                );
            }
        }
        let total = shelf.visible.len();
        let error = s(&shelf.data["error"]);
        let note = if shelf.waiting {
            "Reading files..."
        } else if !error.is_empty() {
            error
        } else if total == 0 && shelf.keyed {
            "Nothing here fits the song's key."
        } else if total == 0 && !shelf.query.is_empty() && !shelf.indexed {
            "Not here. Enter searches every folder."
        } else if total == 0 {
            "No samples here."
        } else {
            "Click a sample to load it."
        };
        if total == 0 || lines as i32 * ROW + 86 <= h {
            b.text("silk soft", (x + 8, y + h - 22, w - 16, 18), note);
        }
        if total > lines {
            let track = lines as i32 * ROW - 3;
            let size = (track * lines as i32 / total as i32).max(18);
            let room = (track - size) as usize;
            let at = top + (room * shelf.top / (total - lines)).min(room) as i32;
            b.rect("shelfBar nohit", (x + w - 6, at, 3, size));
        }
    }
}
fn knob(
    b: &mut PageMarkup,
    key: &str,
    (x, y, w): (i32, i32, i32),
    (label, text): (&str, &str),
    at: f64,
    group: usize,
) {
    b.add(key, "", (x + 1, y, w - 2, 78), "", "");
    b.controls.push((key.into(), format!("{label} {text}")));
    b.text("silk centre", (x, y, w, 13), label);
    let size = 42;
    let left = x + (w - size) / 2;
    // Printed marks around the knob, as on a panel.
    for i in 0..11 {
        let turn = (i as f64 / 10. - 0.5) * 1.5 * std::f64::consts::PI;
        let (sin, cos) = turn.sin_cos();
        let (cx, cy) = (left as f64 + 21. + sin * 24., y as f64 + 38. - cos * 24.);
        b.rect(
            if i % 5 == 0 {
                "mark strong nohit"
            } else {
                "mark nohit"
            },
            (cx.round() as i32 - 1, cy.round() as i32 - 1, 2, 2),
        );
    }
    b.dials.push(visuals::Dial {
        key: key.into(),
        x: left,
        y: y + 17,
        size,
        value: at.clamp(0., 1.) as f32,
        group,
    });
    b.text("engraved", (x, y + 62, w, 15), text);
}
pub(super) fn wave(b: &mut PageMarkup, sample: &V, (x, y, w, h): Bounds, ink: [u8; 4]) {
    let peaks = rows(&sample["peaks"]);
    if peaks.is_empty() || w < 4 || h < 4 {
        return;
    }
    let mut picture = preview::Preview::new(x, x + w, h);
    for i in 0..w as usize {
        let at = |i: usize| i * peaks.len() / w as usize;
        let top = peaks[at(i)..at(i + 1).max(at(i) + 1)]
            .iter()
            .map(n)
            .fold(0., f64::max);
        let tall = ((top / 255. * h as f64) as i32).max(1);
        picture.bar(x + i as i32, (h - tall) / 2, 1, tall, ink);
    }
    picture.attach(b, y);
}

#[cfg(test)]
#[path = "kit_tests.rs"]
pub(super) mod checks;
