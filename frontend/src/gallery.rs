// SPDX-License-Identifier: GPL-3.0-or-later
use super::*;
use std::fmt::Write;
use view::PageMarkup;

#[derive(Default)]
pub(super) struct Gallery {
    pub track: Option<i64>,
    kind: usize,
    source: usize,
    query: String,
    index: Vec<String>,
    results: Vec<usize>,
    selected: usize,
    first: usize,
    replacing: Option<(V, String)>,
    pending: Option<usize>,
    /// Insert next to this device, after it when true.
    pub beside: Option<(V, bool)>,
    pub pictures: thumbnails::Thumbnails,
}
const KINDS: [&str; 5] = ["All", "Instruments", "Effects", "MIDI", "Analysis"];
pub(super) fn kind(v: &V) -> usize {
    if yes(&v["instrument"]) || v["type"] == "instrument" {
        1
    } else {
        match s(&v["type"]) {
            "midi" => 3,
            "analysis" => 4,
            _ => 2,
        }
    }
}
struct Grid {
    x: i32,
    y: i32,
    width: i32,
    height: i32,
    columns: usize,
    rows: usize,
}
impl Grid {
    fn new(w: i32, h: i32) -> Self {
        let width = (w - 28).clamp(280, 1216);
        let height = (h - 28).clamp(256, 850);
        let columns = ((width - 22) / 193).clamp(2, 6) as usize;
        let rows = ((height - 186) / 145).clamp(1, 4) as usize;
        Self {
            x: (w - width) / 2,
            y: (h - height) / 2,
            width,
            height,
            columns,
            rows,
        }
    }
    fn capacity(&self) -> usize {
        self.columns * self.rows
    }
}
impl Gallery {
    fn filter(&mut self, entries: &[V]) {
        let query = self.query.to_lowercase();
        let tokens: Vec<_> = query.split_whitespace().collect();
        self.results = (0..entries.len())
            .filter(|&i| {
                let v = &entries[i];
                (self.kind == 0 || self.kind == kind(v))
                    && (self.source == 0 || (self.source == 1) == (v["format"] == "internal"))
                    && tokens.iter().all(|t| self.index[i].contains(t))
            })
            .collect();
        self.results.sort_by_cached_key(|&i| {
            (
                !self.index[i].starts_with(query.trim()),
                s(&entries[i]["name"]).to_lowercase(),
            )
        });
        self.first = 0;
        self.selected = 0;
    }
    fn reveal(&mut self, g: &Grid) {
        let row = self.selected / g.columns;
        self.first = self
            .first
            .min(row)
            .max((row + 1).saturating_sub(g.rows))
            .min(
                self.results
                    .len()
                    .div_ceil(g.columns)
                    .saturating_sub(g.rows),
            );
    }
    fn visible(&self, g: &Grid) -> &[usize] {
        let from = (self.first * g.columns).min(self.results.len());
        &self.results[from..(from + g.capacity()).min(self.results.len())]
    }
}
impl Workspace {
    pub(super) fn instrument_slot(&self) -> Option<usize> {
        rows(&self.model["devices"]).iter().position(|d| {
            d["trackId"] == self.track
                && kind(d) == 1
                && d["rackId"].is_null()
                && d["chainId"].is_null()
                && rows(&d["devicePath"]["steps"]).is_empty()
        })
    }
    pub(super) fn request_gallery(&mut self, filter: usize, replace: Option<usize>) -> V {
        if self.track().is_null() {
            self.status = "Create a track for the device first.".into();
            return self.action("newtrack");
        }
        self.gallery.track = Some(self.track);
        self.gallery.pending = None;
        self.gallery.beside = None;
        self.gallery.query.clear();
        self.gallery.kind = filter;
        self.gallery.source = 0;
        self.gallery.replacing = replace.map(|i| {
            let d = &self.model["devices"][i];
            (d["devicePath"].clone(), s(&d["name"]).to_owned())
        });
        self.catalog = V::Null;
        op("devices.catalog", json!({}))
    }
    pub(super) fn gallery_reply(&mut self, data: &mut V) {
        if self.gallery.track != Some(self.track) {
            return;
        }
        // A choice waiting for confirmation points into the list this replaces.
        self.gallery.pending = None;
        self.catalog = data["value"].take();
        self.gallery.index = rows(&self.catalog)
            .iter()
            .map(|v| {
                [
                    "name",
                    "manufacturer",
                    "category",
                    "format",
                    "type",
                    "description",
                ]
                .map(|key| s(&v[key]))
                .join(" ")
                .to_lowercase()
            })
            .collect();
        self.gallery.pictures.reset(
            rows(&data["galleryFiles"])
                .iter()
                .map(|v| s(v).to_owned())
                .collect(),
        );
        self.gallery.filter(rows(&self.catalog));
    }
    pub(super) fn refresh_gallery(&mut self) {
        if !self.catalog.is_array() {
            return;
        }
        let grid = Grid::new(self.w, self.h);
        self.gallery.reveal(&grid);
        let ids = self.gallery.visible(&grid).to_vec();
        self.rebuild |= self.gallery.pictures.update(&ids);
    }
    pub(super) fn close_gallery(&mut self) {
        self.catalog = V::Null;
        self.gallery.track = None;
        self.gallery.results.clear();
        self.gallery.index.clear();
        self.gallery.pending = None;
        self.gallery.replacing = None;
        self.gallery.beside = None;
        self.gallery.pictures.reset(vec![]);
        if self.graph.parent.is_object() {
            self.graph.active = true;
            self.graph.parent = V::Null;
        }
        self.rebuild = true;
    }
    pub(super) fn check_gallery(&mut self) {
        if let Some(track) = self.gallery.track
            && (track != self.track
                || self.gallery.replacing.as_ref().is_some_and(|(path, name)| {
                    !rows(&self.model["devices"])
                        .iter()
                        .any(|d| d["devicePath"] == *path && s(&d["name"]) == name)
                }))
        {
            self.close_gallery();
            self.status = "Destination changed. Reopen the device browser.".into();
        }
    }
    pub(super) fn gallery_input(&mut self, e: &V) -> V {
        self.rebuild = true;
        let key = s(&e["key"]).to_lowercase();
        let g = Grid::new(self.w, self.h);
        let gallery = &mut self.gallery;
        if gallery.pending.is_some() {
            return match key.as_str() {
                "escape" => self.gallery_action("rackCancel", 0),
                "return" | "enter" => self.gallery_action("rackConfirm", 0),
                _ => V::Null,
            };
        }
        let last = gallery.results.len().saturating_sub(1);
        let step = g.columns as isize;
        let delta = match key.as_str() {
            "escape" => return self.gallery_action("galleryClose", 0),
            "return" | "enter" => return self.gallery_action("galleryUse", 0),
            "up" | "cursor up" => -step,
            "down" | "cursor down" => step,
            "left" | "cursor left" => -1,
            "right" | "cursor right" => 1,
            "page up" | "pageup" => -(g.capacity() as isize),
            "page down" | "pagedown" => g.capacity() as isize,
            "home" => -(gallery.selected as isize),
            "end" => last as isize,
            "v" if yes(&e["ctrl"]) => return op("workspace.paste", json!({})),
            _ if e["kind"] == "wheel" => {
                let direction = if n(&e["dy"]) > 0. { -1 } else { 1 };
                gallery.first = gallery.first.saturating_add_signed(direction).min(
                    gallery
                        .results
                        .len()
                        .div_ceil(g.columns)
                        .saturating_sub(g.rows),
                );
                let first = gallery.first * g.columns;
                gallery.selected = gallery
                    .selected
                    .clamp(first, (first + g.capacity() - 1).min(last));
                return V::Null;
            }
            _ => {
                if key == "backspace" {
                    gallery.query.pop();
                } else if !yes(&e["ctrl"]) && !yes(&e["alt"]) {
                    let room = 96usize.saturating_sub(gallery.query.chars().count());
                    gallery
                        .query
                        .extend(s(&e["text"]).chars().filter(|c| !c.is_control()).take(room));
                } else {
                    return V::Null;
                }
                gallery.filter(rows(&self.catalog));
                return V::Null;
            }
        };
        gallery.selected = gallery.selected.saturating_add_signed(delta).min(last);
        gallery.reveal(&g);
        V::Null
    }
    pub(super) fn gallery_action(&mut self, what: &str, k: usize) -> V {
        self.rebuild = true;
        if let Some(i) = self.gallery.pending {
            match what {
                "rackCancel" | "galleryBack" => self.gallery.pending = None,
                "rackConfirm" if self.gallery.track == Some(self.track) => {
                    if let Some((path, _)) = &self.gallery.replacing {
                        let cmd = op(
                            "devices.replace",
                            json!({"devicePath":path,"catalogId":self.catalog[i]["catalogId"]}),
                        );
                        self.close_gallery();
                        return cmd;
                    }
                }
                _ => {}
            }
            return V::Null;
        }
        match what {
            "galleryClose" | "galleryOutside" => self.close_gallery(),
            "galleryNext" | "galleryPrev" => {
                let key = if what == "galleryNext" {
                    "page down"
                } else {
                    "page up"
                };
                return self.gallery_input(&json!({"key":key}));
            }
            "galleryClear" | "galleryKind" | "gallerySource" | "galleryReset" => {
                if what == "galleryKind" && k < KINDS.len() {
                    self.gallery.kind = k;
                }
                if what == "gallerySource" {
                    self.gallery.source = (self.gallery.source + 1) % 3;
                }
                if what == "galleryReset" {
                    self.gallery.kind = 0;
                    self.gallery.source = 0;
                }
                if matches!(what, "galleryClear" | "galleryReset") {
                    self.gallery.query.clear();
                }
                self.gallery.filter(rows(&self.catalog));
            }
            "galleryUse" | "add" => {
                let g = &self.gallery;
                let i = if what == "add" {
                    k
                } else {
                    *g.results.get(g.selected).unwrap_or(&usize::MAX)
                };
                if g.track != Some(self.track)
                    || !g.visible(&Grid::new(self.w, self.h)).contains(&i)
                {
                    return V::Null;
                }
                let v = &self.catalog[i];
                let Some(cid) = v["catalogId"].as_str() else {
                    return V::Null;
                };
                if g.replacing.is_some() {
                    self.gallery.pending = Some(i);
                } else {
                    let args = if self.graph.parent.is_object() {
                        json!({"parentPath":self.graph.parent,"catalogId":cid})
                    } else if let Some(args) = g
                        .beside
                        .as_ref()
                        .and_then(|(path, after)| self.insert_args(path, *after, cid))
                    {
                        args
                    } else {
                        json!({"trackId":self.track,"catalogId":cid})
                    };
                    return op("devices.add", args);
                }
            }
            _ => {}
        }
        V::Null
    }
}

impl Workspace {
    pub(super) fn draw_gallery(&self, b: &mut PageMarkup) {
        let g = &self.gallery;
        if let Some(i) = g.pending
            && let Some((_, old)) = &g.replacing
        {
            b.controls.clear();
            let (x, y) = (self.w / 2 - 220, self.h / 2 - 111);
            b.add(
                "galleryBack",
                "",
                (0, 0, self.w, self.h),
                "",
                "background:#050912cb",
            );
            b.add("galleryPanel", "sheet", (x, y, 440, 222), "", "");
            b.text(
                "sheetTitle",
                (x + 22, y + 12, 396, 35),
                "Swap instrument or effect?",
            );
            b.text(
                "fieldLabel",
                (x + 22, y + 51, 396, 26),
                &format!("Current    /    {old}"),
            );
            b.text(
                "title",
                (x + 22, y + 78, 396, 30),
                &format!("New    /    {}", s(&self.catalog[i]["name"])),
            );
            b.text(
                "muted",
                (x + 22, y + 115, 396, 26),
                "The current device and its settings will be replaced.",
            );
            b.button(
                "rackCancel",
                (x + 22, y + 163, 142, 35),
                "Back to devices",
                false,
            );
            b.button("rackConfirm", (x + 288, y + 163, 130, 35), "Replace", true);
            return;
        }
        let grid = Grid::new(self.w, self.h);
        let Grid {
            x,
            y,
            width: w,
            height: h,
            ..
        } = grid;
        let (l, r, bottom) = (x + 16, x + w - 16, y + h);
        let compact = w < 780;
        let tiny = h < 400;
        let action = if g.replacing.is_some() {
            "Swap device"
        } else {
            "Add device"
        };
        let dest = if let Some((_, name)) = &g.replacing {
            format!("{}   /   {name}", s(&self.track()["name"]))
        } else if self.graph.parent.is_object() {
            let chain = rows(&self.model["chains"])
                .iter()
                .find(|v| v["nodePath"] == self.graph.parent);
            format!(
                "{}   /   {}",
                s(&self.track()["name"]),
                chain.map_or("Rack chain", |v| s(&v["name"]))
            )
        } else if let Some((path, after)) = &g.beside
            && let Some(d) = rows(&self.model["devices"])
                .iter()
                .find(|d| d["devicePath"] == *path)
        {
            format!(
                "{}   /   {} {}",
                s(&self.track()["name"]),
                if *after { "after" } else { "before" },
                s(&d["name"])
            )
        } else {
            s(&self.track()["name"]).to_owned()
        };
        b.controls.clear();
        b.add(
            "galleryOutside",
            "",
            (0, 0, self.w, self.h),
            "",
            "background:#030812c9",
        );
        b.add("galleryPanel", "sheet", (x, y, w, h), "", "");
        b.text("sheetTitle", (l, y + 8, 128, 34), action);
        b.add(
            "",
            "nohit",
            (l + 134, y + 10, w - 345, 31),
            &dest,
            "color:#77e5ca;font-weight:650",
        );
        b.button("pluginOpen", (r - 164, y + 11, 89, 28), "Plug-ins", false);
        b.button("galleryClose", (r - 68, y + 11, 68, 28), "Close", false);
        let sy = y + 48;
        let sw = if compact { w - 32 } else { w - 32 - 448 };
        let hint = if g.query.is_empty() {
            "Type to search devices, makers or tags"
        } else {
            &g.query
        };
        b.add(
            "gallerySearch",
            "gallerySearch",
            (l, sy, sw, 34),
            hint,
            if g.query.is_empty() {
                "color:#aabdd2"
            } else {
                "color:#edfff9"
            },
        );
        if !g.query.is_empty() {
            b.button(
                "galleryClear",
                (l + sw - 60, sy + 4, 56, 26),
                "Clear",
                false,
            );
        }
        let fy = if compact { sy + 41 } else { sy + 2 };
        let fx = if compact { l } else { l + sw + 9 };
        let span = r - fx;
        let mut dx = fx;
        for (i, (name, portion)) in KINDS.iter().zip([44, 103, 69, 54, 73]).enumerate() {
            let cw = span * portion / 440;
            b.add(
                &format!("galleryKind{i}"),
                if i == g.kind { "lit" } else { "tab" },
                (dx, fy, cw - 3, 30),
                name,
                "",
            );
            dx += cw;
        }
        b.button(
            "gallerySource",
            (dx + 3, fy, r - dx - 3, 30),
            ["All formats", "Built-in", "External"][g.source],
            g.source != 0,
        );
        let top = fy + 41;
        let foot = bottom - if tiny { 42 } else { 53 };
        let cw = (r - l + 10) / grid.columns as i32;
        let ch = (foot - top) / grid.rows as i32;
        let first = g.first * grid.columns;
        let visible = g.visible(&grid);
        for (j, &i) in visible.iter().enumerate() {
            let v = &self.catalog[i];
            let x = l + (j % grid.columns) as i32 * cw;
            let y = top + (j / grid.columns) as i32 * ch;
            let (w, h) = (cw - 10, ch - 10);
            let title = s(&v["name"]);
            let maker = s(&v["manufacturer"]);
            let ty = kind(v);
            let accent = ["#83b8ef", "#71e9ce", "#ffb37b", "#b9a0ff", "#76caff"][ty];
            let format = match s(&v["format"]) {
                "internal" => "Built-in".into(),
                "" => KINDS[ty].into(),
                s => s.to_ascii_uppercase(),
            };
            let id = format!("add{i}");
            let label = if maker.is_empty() {
                format.clone()
            } else {
                format!("{maker}   /   {format}")
            };
            b.add(
                &id,
                if j + first == g.selected {
                    "galleryCard gallerySelected"
                } else {
                    "galleryCard"
                },
                (x, y, w, h),
                "",
                "",
            );
            b.controls.push((
                id,
                format!("{action}   /   {title}   /   {label}   /   {dest}"),
            ));
            let ph = h - 53;
            if ph > 12 {
                b.add(
                    "",
                    "nohit",
                    (x + 4, y + 4, w - 8, ph),
                    "",
                    "background:#0c131e;border-radius:5px",
                );
                if g.pictures.has(i) {
                    write!(b.html,"<img class='nohit' src='editor{i}.png' style='position:absolute;left:{}px;top:{}px;width:{}px;height:{ph}px;object-fit:contain'>",x+4,y+4,w-8).unwrap();
                } else {
                    let seed = title
                        .bytes()
                        .fold(0u32, |s, c| s.wrapping_mul(31) + c as u32);
                    b.add("","nohit",(x+5,y+5,w-10,ph-2),"",&format!("background:linear-gradient(130deg,{accent}21,#101826);border-radius:5px"));
                    let bars = ((w - 34) / 6).max(1);
                    for n in 0..bars {
                        let u = n as f32 / bars as f32;
                        let f = (seed % 6 + 2) as f32;
                        let a = match ty {
                            1 => (u * f * std::f32::consts::PI).sin().abs() * (1. - 0.6 * u),
                            2 => (1. - u) * (0.65 + 0.35 * (u * f * 4.).cos()),
                            _ => ((u * f).fract() - 0.5).abs() * 1.7,
                        };
                        let bh = ((ph - 16) as f32 * (0.06 + a * 0.66)) as i32;
                        b.add(
                            "",
                            "nohit",
                            (x + 17 + n * 6, y + 4 + (ph - bh) / 2, 3, bh.max(2)),
                            "",
                            &format!("background:{accent}ae;border-radius:2px"),
                        );
                    }
                }
            }
            b.add(
                "",
                "nohit",
                (x + 6, y + h - 42, 3, 31),
                "",
                &format!("background:{accent};border-radius:2px"),
            );
            b.add(
                "",
                "nohit",
                (x + 17, y + h - 46, w - 24, 23),
                title,
                "font-size:13px;font-weight:700",
            );
            b.text("muted", (x + 17, y + h - 25, w - 24, 19), &label);
        }
        if visible.is_empty() {
            let mid = top + (foot - top) / 2;
            b.text(
                "title",
                (l + 12, mid - 39, w - 62, 30),
                "No devices match these filters.",
            );
            b.button(
                "galleryReset",
                (l + 12, mid, 135, 30),
                "Clear filters",
                true,
            );
        }
        let fy = foot + 1;
        let total = g.results.len();
        let buttons = if compact { 195 } else { 244 };
        let count = if total == 0 {
            "0 devices".into()
        } else {
            format!("{} - {} of {total}", first + 1, first + visible.len())
        };
        b.text("fieldLabel", (l, fy, 142, 31), &count);
        if !compact {
            b.text("muted",(l+149,fy,w-buttons-190,31),"Click to choose    /    Arrows to browse    /    Enter to use    /    Esc to close");
        }
        if first > 0 {
            b.button("galleryPrev", (r - buttons, fy, 62, 31), "Prev", false);
        }
        if first + visible.len() < total {
            b.button("galleryNext", (r - buttons + 68, fy, 62, 31), "Next", false);
        }
        if total > 0 {
            b.button(
                "galleryUse",
                (r - buttons + 136, fy, buttons - 136, 31),
                if compact { "Use" } else { action },
                true,
            );
        }
    }
}

impl Workspace {
    pub(super) fn chain_buttons(&self, b: &mut PageMarkup, x: i32, y: i32, w: i32) {
        let split = (w * 3 / 5).min(w - 76);
        b.adder(
            "quickInstrument",
            (x, y, split - 52, 28),
            if self.instrument_slot().is_some() {
                "Swap instrument"
            } else {
                "+ Instrument"
            },
        );
        b.adder(
            "quickEffect",
            (x + split + 3, y, w - split - 3, 28),
            "+ Effect",
        );
        b.adder("eqAdd", (x + split - 46, y, 43, 28), "EQ");
        b.hint("eqAdd", "Open this track's EQ, or add one");
    }
    pub(super) fn device_starter(&self, b: &mut PageMarkup, x: i32, y: i32, w: i32) {
        let w = w.min(540);
        if self.track().is_null() {
            b.text("title", (x, y, w, 30), "Create a track first");
            b.button("quickTrack", (x, y + 43, 150, 32), "+ New track", true);
            return;
        }
        b.text("sheetTitle", (x, y, w, 34), s(&self.track()["name"]));
        b.text(
            "muted",
            (x, y + 37, w, 23),
            "Select a device in the chain to edit it.",
        );
        self.chain_buttons(b, x, y + 76, w);
        b.text("cap", (x, y + 138, w, 23), "BROWSE DEVICES    /    F8");
        b.text(
            "muted",
            (x, y + 164, w, 23),
            "Search by name, manufacturer or category.",
        );
    }
}
