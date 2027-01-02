// SPDX-License-Identifier: GPL-3.0-or-later
//! Device slots. Arrange, Mixer and Devices share these gestures:
//! click selects, double-click opens, drag reorders and right-click lists the rest.
use super::*;
use view::PageMarkup;

pub(super) enum Then {
    Action(String),
    Select(V),
}
#[derive(Default)]
pub(super) struct Slots {
    /// The last click landed on a device, so Delete and Return act on it.
    pub focus: bool,
    pub menu: Option<usize>,
    /// Runs once a snapshot arrives with this track selected.
    pub after: Option<(i64, Then)>,
    /// Where closing an internal editor returns to.
    pub back: Option<Page>,
    pub first: usize,
    pub page: usize,
    /// Captures of the plug-in windows in view, by device index.
    pub pictures: thumbnails::Thumbnails,
    pub framed: Vec<usize>,
}
type Bounds = (i32, i32, i32, i32);
const ROW: i32 = 31;

/// `device3_dock` and `device8_dock` are drawn in the same list.
fn list_of(name: &str) -> &str {
    name.find('_').map_or("", |i| &name[i..])
}
fn movable(d: &V) -> bool {
    d["devicePath"]["section"] != "postFx" && !yes(&d["postFx"])
}
fn siblings(a: &V, b: &V) -> bool {
    let (a, b) = (&a["devicePath"], &b["devicePath"]);
    let (x, y) = (rows(&a["steps"]), rows(&b["steps"]));
    a["trackId"] == b["trackId"]
        && a["section"] == b["section"]
        && x.len() == y.len()
        && x.iter().zip(y).rev().skip(1).all(|(p, q)| p == q)
}
/// The chain a device sits in, as `devices.add` addresses it.
fn parent(d: &V) -> V {
    let mut path = d["devicePath"].clone();
    match path["steps"].as_array_mut() {
        Some(steps) if !steps.is_empty() => {
            steps.pop();
            json!({"parentPath":path})
        }
        _ => json!({"trackId":d["trackId"]}),
    }
}

impl Workspace {
    pub(super) fn track_devices(&self, track: i64) -> Vec<(usize, &V)> {
        rows(&self.model["devices"])
            .iter()
            .enumerate()
            .filter(|(_, d)| id(&d["trackId"]) == track)
            .collect()
    }
    pub(super) fn selected_device(&self) -> Option<usize> {
        if self.device.is_null() {
            return None;
        }
        rows(&self.model["devices"])
            .iter()
            .position(|d| d["devicePath"] == self.device)
    }
    /// Racks share a chain's numbering, so prefer the host's own index.
    fn chain_index(&self, d: &V) -> i64 {
        d["chainIndex"].as_i64().unwrap_or_else(|| {
            rows(&self.model["devices"])
                .iter()
                .filter(|v| siblings(v, d))
                .position(|v| v["devicePath"] == d["devicePath"])
                .unwrap_or(0) as i64
        })
    }
    /// `gap` counts the spaces between devices, with 0 before the first.
    fn move_slot(&self, d: &V, gap: i64) -> V {
        let from = self.chain_index(d);
        if !movable(d) || gap < 0 || gap == from || gap == from + 1 {
            return V::Null;
        }
        // Drum Grid pads take the final position. Every other chain takes the gap.
        let pad = d["devicePath"]["steps"][0]["type"] == "pad_rack"
            && rows(&d["devicePath"]["steps"]).len() == 3;
        let to = if pad && gap > from { gap - 1 } else { gap };
        op(
            "devices.move",
            json!({"devicePath":d["devicePath"],"toIndex":to}),
        )
    }
    fn neighbour(&self, d: &V, forward: bool) -> Option<&V> {
        let list: Vec<_> = rows(&self.model["devices"])
            .iter()
            .filter(|v| siblings(v, d))
            .collect();
        let i = list
            .iter()
            .position(|v| v["devicePath"] == d["devicePath"])?;
        list.get(i.checked_add_signed(if forward { 1 } else { -1 })?)
            .copied()
    }
    pub(super) fn shift_slot(&self, d: &V, forward: bool) -> V {
        self.neighbour(d, forward).map_or(V::Null, |v| {
            self.move_slot(d, self.chain_index(v) + i64::from(forward))
        })
    }
    pub(super) fn insert_args(&self, anchor: &V, after: bool, catalog: &str) -> Option<V> {
        let d = rows(&self.model["devices"])
            .iter()
            .find(|d| d["devicePath"] == *anchor)?;
        let mut args = parent(d);
        args["catalogId"] = json!(catalog);
        args["index"] = json!(self.chain_index(d) + i64::from(after));
        Some(args)
    }
    pub(super) fn slot_drop(&self, target: &str, x: f64, y: f64) -> Option<(i64, Bounds)> {
        let devices = rows(&self.model["devices"]);
        let source = devices.get(input::split(target).1 as usize)?;
        let list = list_of(target);
        let across = list == "_dock";
        let (gap, bounds, _) = self
            .targets
            .values()
            .filter(|name| input::split(name).0 == "device" && list_of(name) == list)
            .filter_map(|name| {
                let d = devices.get(input::split(name).1 as usize)?;
                if !siblings(source, d) {
                    return None;
                }
                let r = self.doc.element_rect(self.doc.element_by_id(name)?)?;
                let (l, t, w, h) = (r.x as f64, r.y as f64, r.w as f64, r.h as f64);
                let (along, off) = if across {
                    (x - l - w / 2., (y - t - h / 2.).abs() - h / 2.)
                } else {
                    (y - t - h / 2., (x - l - w / 2.).abs() - w / 2.)
                };
                if off > 60. {
                    return None;
                }
                let after = along > 0.;
                let line = if across {
                    (if after { l + w + 6. } else { l - 9. }, t, 3., h)
                } else {
                    (l, if after { t + h } else { t - 3. }, w, 3.)
                };
                Some((
                    self.chain_index(d) + i64::from(after),
                    (line.0 as i32, line.1 as i32, line.2 as i32, line.3 as i32),
                    along.abs(),
                ))
            })
            .min_by(|a, b| a.2.total_cmp(&b.2))?;
        Some((gap, bounds))
    }
    pub(super) fn release_slot(&mut self, p: &Press, x: f64, y: f64) -> V {
        let (_, k) = input::split(&p.target);
        if (x - p.x).hypot(y - p.y) > 3. {
            let d = &self.model["devices"][k as usize];
            return self
                .slot_drop(&p.target, x, y)
                .map_or(V::Null, |(gap, _)| self.move_slot(d, gap));
        }
        let what = if self.is_grid(&self.model["devices"][k as usize]) {
            // A drum kit is worked on whole, so one click brings it up.
            "slotPads"
        } else if p.clicks >= 2 {
            "open"
        } else {
            "device"
        };
        self.action(&format!("{what}{k}"))
    }
    pub(super) fn choose_track(&mut self, track: i64, then: Then) -> V {
        self.track = track;
        self.clip = -1;
        self.group.clear();
        self.slots.first = 0;
        self.slots.after = Some((track, then));
        input::select(Some(track), None)
    }
    /// Continue what was waiting for the track selection to arrive.
    pub(super) fn slot_ready(&mut self) -> V {
        if self.slots.after.as_ref().is_none_or(|a| a.0 != self.track) {
            return V::Null;
        }
        match self.slots.after.take() {
            Some((_, Then::Action(name))) => self.action(&name),
            Some((_, Then::Select(path))) => rows(&self.model["devices"])
                .iter()
                .position(|d| d["devicePath"] == path)
                .map_or(V::Null, |i| self.action(&format!("device{i}"))),
            None => V::Null,
        }
    }
    pub(super) fn remove_slot(&mut self, k: usize) -> V {
        let d = self.model["devices"][k].clone();
        if !d.is_object() {
            return V::Null;
        }
        if d["devicePath"] == self.device
            && let Some(next) = self
                .neighbour(&d, true)
                .or_else(|| self.neighbour(&d, false))
        {
            self.slots.after = Some((id(&d["trackId"]), Then::Select(next["devicePath"].clone())));
        }
        self.status = format!("Removed {}. Ctrl + Z brings it back.", s(&d["name"]));
        op("devices.remove", json!({"devicePath":d["devicePath"]}))
    }
    pub(super) fn slot_key(&mut self, e: &V) -> Option<V> {
        if !self.slots.focus || yes(&e["ctrl"]) || yes(&e["alt"]) {
            return None;
        }
        let key = s(&e["key"]).to_lowercase();
        let delete = matches!(key.as_str(), "delete" | "backspace") || e["command"] == 0x1006;
        if !delete && !matches!(key.as_str(), "return" | "enter") {
            return None;
        }
        // Stay swallowed on an emptied chain, or a repeat would delete the clip.
        let Some(k) = self.selected_device() else {
            return delete.then_some(V::Null);
        };
        self.rebuild = true;
        Some(if delete {
            self.remove_slot(k)
        } else {
            self.action(&format!("open{k}"))
        })
    }
    pub(super) fn slot_action(&mut self, what: &str, k: i64) -> V {
        let d = self.model["devices"][k.max(0) as usize].clone();
        match what {
            "slotDrop" => return self.remove_slot(k as usize),
            "slotBefore" | "slotAfter" if d.is_object() => {
                let request = self.request_gallery(0, None);
                self.gallery.beside = Some((d["devicePath"].clone(), what == "slotAfter"));
                return request;
            }
            "slotSwap" if d.is_object() => return self.request_gallery(0, Some(k as usize)),
            "slotEarlier" | "slotLater" => return self.shift_slot(&d, what == "slotLater"),
            // A grid can sit on another track. Select that first.
            "slotPads" if d.is_object() => {
                self.switch(Devices);
                let track = id(&d["trackId"]);
                if track != self.track {
                    return self.choose_track(track, Then::Action(format!("slotPads{k}")));
                }
                return self.kit_open(k as usize, None);
            }
            "slotFull" | "slotPresets" | "slotMods" if d.is_object() => {
                self.switch(Devices);
                let track = id(&d["trackId"]);
                if track != self.track {
                    return self.choose_track(track, Then::Action(format!("{what}{k}")));
                }
                // Selecting again would drop controls that are already loaded.
                let request = if d["devicePath"] == self.device && what != "slotFull" {
                    V::Null
                } else {
                    self.action(&format!("device{k}"))
                };
                return match what {
                    "slotPresets" => self.action("rackTab1"),
                    "slotMods" => self.action("modOpen"),
                    _ => request,
                };
            }
            "slotAdd" => {
                if k != self.track {
                    return self.choose_track(k, Then::Action(format!("slotAdd{k}")));
                }
                return self.request_gallery(0, None);
            }
            "slotRest" => return self.action("chain"),
            "slotMore" => return self.action(&format!("track{k}")),
            "slotPage" => {
                self.slots.page =
                    self.slots
                        .page
                        .saturating_add_signed(if k == 0 { -1 } else { 1 });
            }
            _ => {}
        }
        V::Null
    }
    pub(super) fn slot_menu(&self, k: usize) -> Vec<(String, &'static str)> {
        let d = &self.model["devices"][k];
        let mut list = vec![
            (
                "open",
                if d["format"] == "internal" {
                    "Open controls"
                } else {
                    "Open plug-in window"
                },
            ),
            (
                "bypass",
                if yes(&d["bypassed"]) {
                    "Turn on"
                } else {
                    "Turn off"
                },
            ),
            ("slotFull", "All parameters"),
            ("slotPresets", "Presets"),
            ("slotMods", "Modulation"),
            ("slotSwap", "Replace..."),
        ];
        if movable(d) {
            list.extend([
                ("slotBefore", "Insert before..."),
                ("slotAfter", "Insert after..."),
            ]);
            if self.neighbour(d, false).is_some() {
                list.push(("slotEarlier", "Move earlier"));
            }
            if self.neighbour(d, true).is_some() {
                list.push(("slotLater", "Move later"));
            }
        }
        list.push(("slotDrop", "Remove"));
        list.into_iter()
            .map(|(key, label)| (format!("{key}{k}_menu"), label))
            .collect()
    }

    pub(super) fn slot_power(&self, b: &mut PageMarkup, i: usize, list: &str, x: i32, y: i32) {
        let d = &self.model["devices"][i];
        let on = !yes(&d["bypassed"]);
        let name = format!("bypass{i}{list}");
        b.add(&name, "slotKey", (x, y, 24, 24), "", "");
        b.add(
            "",
            if on { "nohit power on" } else { "nohit power" },
            (x + 7, y + 7, 10, 10),
            "",
            "",
        );
        b.controls.push((
            name,
            format!(
                "{} / {}",
                if on { "Turn off" } else { "Turn on" },
                s(&d["name"])
            ),
        ));
    }
    /// A key whose spoken label and tooltip say more than its caption.
    pub(super) fn slot_key_button(
        &self,
        b: &mut PageMarkup,
        name: &str,
        class: &str,
        bounds: Bounds,
        caption: &str,
        label: &str,
    ) {
        b.add(name, class, bounds, caption, "");
        if let Some((_, spoken)) = b.controls.last_mut().filter(|(key, _)| key == name) {
            *spoken = label.into();
        }
    }
    /// What the host reports for a device whose separate process is not keeping up.
    pub(super) fn isolation_label(&self, d: &V) -> Option<&str> {
        rows(&self.isolation)
            .iter()
            .find(|v| v["devicePath"] == d["devicePath"])
            .map(|v| s(&v["label"]))
    }
    pub(super) fn slot_row(
        &self,
        b: &mut PageMarkup,
        i: usize,
        list: &str,
        (x, y, w): (i32, i32, i32),
    ) {
        let d = &self.model["devices"][i];
        let name = s(&d["name"]);
        let full = w >= 180;
        self.slot_base(
            b,
            i,
            list,
            (x, y, w, if full { ROW - 3 } else { 24 }),
            if full { 82 } else { 4 },
        );
        self.slot_power(b, i, list, x + 4, y + if full { 2 } else { 0 });
        if full {
            self.slot_key_button(
                b,
                &format!("open{i}{list}"),
                "control",
                (x + w - 75, y + 3, 46, 22),
                "Open",
                &format!("Open {name}"),
            );
            self.slot_key_button(
                b,
                &format!("slotDrop{i}{list}"),
                "slotKey remove",
                (x + w - 26, y + 3, 22, 22),
                "\u{d7}",
                &format!("Remove {name}"),
            );
        }
    }
    pub(super) fn slot_base(
        &self,
        b: &mut PageMarkup,
        i: usize,
        list: &str,
        bounds: Bounds,
        reserve: i32,
    ) {
        let d = &self.model["devices"][i];
        b.add(
            &format!("device{i}{list}"),
            match (self.selected_device() == Some(i), yes(&d["bypassed"])) {
                (true, false) => "slot chosenSlot",
                (true, true) => "slot chosenSlot off",
                (false, true) => "slot off",
                _ => "slot",
            },
            bounds,
            &match self.isolation_label(d) {
                Some(label) => format!("{} ({label})", s(&d["name"])),
                None => s(&d["name"]).to_owned(),
            },
            &format!(
                "border-left:3px solid {};padding-right:{reserve}px",
                chain::ink(d)
            ),
        );
    }
    /// The selected device's own controls, kept beside its chain.
    pub(super) fn slot_controls(&self, b: &mut PageMarkup, (x, y, w, h): Bounds) {
        let Some(i) = self.selected_device() else {
            b.text(
                "muted",
                (x, y, w, 26),
                "Click a device to adjust it here. Double-click to open it.",
            );
            return;
        };
        // Knobs where a whole row of them fits, bars in a shallower strip.
        let knobs = h >= 122 && w >= 240;
        let columns = if knobs {
            (w / 78).min(12)
        } else {
            (w / 165).clamp(1, 3)
        };
        let lines = ((h - 32) / if knobs { 90 } else { 28 }).max(0);
        let all = rows(&self.params);
        if self.eq_view(b, (x, y + 32, w, h - 32)) {
            let part = (w / 4).clamp(60, 200);
            b.text(
                "title",
                (x, y, part, 26),
                s(&self.model["devices"][i]["name"]),
            );
            let reading = self.eq_reading().unwrap_or_default();
            b.text("nohit reading", (x + part, y, w - part - 70, 26), &reading);
            self.slot_key_button(
                b,
                &format!("slotFull{i}_pane"),
                "control",
                (x + w - 58, y + 1, 58, 24),
                "All",
                "Every parameter, preset and sidechain",
            );
            return;
        }
        let mut shown: Vec<_> = (0..all.len())
            .filter(|k| yes(&all[*k]["visible"]))
            .collect();
        if shown.is_empty() {
            shown = (0..all.len()).collect();
        }
        let capacity = (columns * lines).max(1) as usize;
        let last = shown.len().saturating_sub(1) / capacity;
        let page = self.slots.page.min(last);
        b.text(
            "title",
            (x, y, w - if last > 0 { 132 } else { 62 }, 26),
            s(&self.model["devices"][i]["name"]),
        );
        if last > 0 {
            for (n, (dx, caption, label)) in
                [(128, "<", "Previous controls"), (96, ">", "More controls")]
                    .into_iter()
                    .enumerate()
            {
                self.slot_key_button(
                    b,
                    &format!("slotPage{n}"),
                    "control",
                    (x + w - dx, y + 1, 28, 24),
                    caption,
                    label,
                );
            }
        }
        self.slot_key_button(
            b,
            &format!("slotFull{i}_pane"),
            "control",
            (x + w - 58, y + 1, 58, 24),
            "All",
            "Every parameter, preset and sidechain",
        );
        if all.is_empty() {
            b.text(
                "muted",
                (x, y + 32, w, 24),
                "No parameters yet. Open the device to edit it.",
            );
            return;
        }
        let cell = w / columns;
        for (j, &k) in shown
            .iter()
            .skip(page * capacity)
            .take(capacity)
            .enumerate()
        {
            let p = &all[k];
            let draft = self.rack.panel.draft.filter(|v| v.0 == k).map(|v| v.1);
            let value = draft.unwrap_or_else(|| n(&p["currentValue"]));
            if knobs {
                let area = (
                    x + j as i32 % columns * cell,
                    y + 32 + j as i32 / columns * 90,
                    cell - 6,
                    86,
                );
                self.slot_knob(b, k, value, draft, area);
                continue;
            }
            let (px, py) = (
                x + j as i32 / lines.max(1) * cell,
                y + 32 + j as i32 % lines.max(1) * 28,
            );
            let ink = chain::ink(&self.model["devices"][i]);
            self.slot_bar(b, k, s(&p["name"]), draft, (px, py, cell - 6, 25), &ink);
        }
    }
    /// A parameter as a short bar. `draft` is what a drag would set.
    pub(super) fn slot_bar(
        &self,
        b: &mut PageMarkup,
        k: usize,
        name: &str,
        draft: Option<f64>,
        (x, y, w, h): Bounds,
        ink: &str,
    ) {
        let p = &self.params[k];
        let draft = draft.filter(|v| *v != n(&p["currentValue"]));
        let reading = match draft {
            Some(value) => instrument::display(p, value, true),
            None => chain::reading(p),
        };
        let room = (w / 2).min(78);
        b.add(
            &format!("param{k}"),
            "item",
            (x, y, w, h),
            name,
            &format!("font-size:11px;padding-right:{room}px"),
        );
        b.text("nohit reading", (x + w - room, y, room - 7, h), &reading);
        let filled = instrument::position(p, draft).clamp(0., 1.) * w as f64;
        let area = (x, y + h - 2, filled as i32, 2);
        b.add("", "nohit", area, "", &format!("background:{ink}"));
    }
    fn slot_knob(
        &self,
        b: &mut PageMarkup,
        k: usize,
        value: f64,
        draft: Option<f64>,
        (x, y, w, h): Bounds,
    ) {
        let (p, d) = (&self.params[k], &self.model["devices"]);
        let device = self.selected_device().map_or(&V::Null, |i| &d[i]);
        let name = s(&p["name"]);
        let key = format!("param{k}");
        b.add(&key, "knobCell", (x, y, w, h), "", "");
        b.controls.push((
            key.clone(),
            format!("{name} {}", instrument::display(p, value, draft.is_some())),
        ));
        let size = 46;
        b.dials.push(visuals::Dial {
            key,
            x: x + (w - size) / 2,
            y: y + 3,
            size,
            value: instrument::position(p, draft).clamp(0., 1.) as f32,
            group: if yes(&device["bypassed"]) {
                6
            } else if yes(&device["instrument"]) {
                4
            } else {
                0
            },
        });
        b.text("nohit knobName", (x + 1, y + 50, w - 2, 16), name);
        let reading = if draft.is_some() {
            instrument::display(p, value, true)
        } else {
            chain::reading(p)
        };
        b.text("nohit knobValue", (x + 1, y + 66, w - 2, 16), &reading);
    }
    pub(super) fn mixer_side(&self) -> i32 {
        if self.w >= 1000 && !self.track().is_null() {
            286
        } else {
            0
        }
    }
    pub(super) fn mixer_channels(&self) -> i32 {
        ((self.w - self.mixer_side() - self.master_width() - 8) / 138).max(1)
    }
    fn mixer_slots(&self) -> usize {
        ((self.h - 330) / 2 / ROW).clamp(2, 10) as usize
    }
    pub(super) fn slot_scroll(&mut self, by: i32) {
        let last = self
            .track_devices(self.track)
            .len()
            .saturating_sub(self.mixer_slots());
        self.slots.first = self
            .slots
            .first
            .saturating_add_signed(by as isize)
            .min(last);
        self.rebuild = true;
    }
    pub(super) fn mixer_chain(&self, b: &mut PageMarkup) {
        let side = self.mixer_side();
        if side == 0 {
            return;
        }
        let left = self.w - side;
        b.add(
            "slotPanel",
            "bar",
            (left, 128, side, self.h - 159),
            "",
            "border-left:1px solid #314053",
        );
        let (x, w) = (left + 12, side - 24);
        b.text("cap", (x, 134, 90, 24), "EFFECTS");
        b.text("title", (x + 74, 134, w - 74, 24), s(&self.track()["name"]));
        let devices = self.track_devices(self.track);
        let capacity = self.mixer_slots();
        let first = self.slots.first.min(devices.len().saturating_sub(capacity));
        let mut y = 164;
        for (i, _) in devices.iter().skip(first).take(capacity) {
            self.slot_row(b, *i, "_fx", (x, y, w));
            y += ROW;
        }
        if devices.len() > capacity {
            b.text(
                "muted",
                (x, y, w, 20),
                &format!(
                    "{} to {} of {}. Scroll for more.",
                    first + 1,
                    first + capacity,
                    devices.len()
                ),
            );
            y += 22;
        }
        self.chain_buttons(b, x, y + 4, w);
        y += 50;
        if self.h - 40 - y >= 60 {
            self.slot_controls(b, (x, y, w, self.h - 40 - y));
        }
    }
}
