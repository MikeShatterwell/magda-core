// SPDX-License-Identifier: GPL-3.0-or-later
use super::*;
use view::PageMarkup;

#[derive(Default)]
pub(super) struct Rack {
    pub panel: instrument::Panel,
    pub tab: usize,
    pub data: V,
    pub replace: bool,
    pub confirm: Option<V>,
    pub source: usize,
    pub param: usize,
    pub pad: usize,
    pub pad_page: usize,
}
impl Workspace {
    pub(super) fn rack_count(&self) -> usize {
        if self.graph.active {
            return self.graph_count();
        }
        if !self.catalog.is_null() {
            return rows(&self.catalog).len();
        }
        match self.rack.tab {
            1 => rows(&self.rack.data).len(),
            2 => rows(&self.model["tracks"]).len(),
            _ => rows(&self.params).len(),
        }
    }
    fn device_index(&self) -> Option<(usize, usize)> {
        let d = rows(&self.model["devices"]);
        let selected = d.iter().find(|v| v["devicePath"] == self.device)?;
        let mut siblings = d
            .iter()
            .filter(|v| {
                v["trackId"] == selected["trackId"]
                    && v["chainId"] == selected["chainId"]
                    && v["rackId"] == selected["rackId"]
                    && v["devicePath"]["section"] == self.device["section"]
            })
            .peekable();
        let index = siblings.position(|v| v["devicePath"] == self.device)?;
        Some((index, index + 1 + siblings.count()))
    }
    fn pad(&self, k: usize) -> &V {
        rows(&self.model["pads"])
            .iter()
            .find(|v| v["gridPath"] == self.device && v["index"] == k)
            .unwrap_or(&V::Null)
    }
    pub(super) fn param_value(&self, k: usize, value: f64) -> V {
        let p = &self.params[k];
        let (min, max) = (n(&p["minValue"]), n(&p["maxValue"]));
        if !(min < max && value.is_finite()) {
            return V::Null;
        }
        let value = if matches!(s(&p["scale"]), "boolean" | "discrete") {
            value.round()
        } else {
            value
        };
        op(
            "devices.setParameter",
            json!({"devicePath":self.device,"parameterIndex":p["index"],"expectedName":p["name"],"value":value.clamp(min,max)}),
        )
    }
    pub(super) fn rack_action(&mut self, what: &str, k: usize) -> V {
        self.rebuild = true;
        let d = &self.rack.data;
        let path = &self.device;
        let mut side = json!({"ownerPath":path});
        match what {
            "rackTab" => {
                self.side_scroll = 0;
                self.rack.tab = k;
                self.rack.data = V::Null;
                self.rack.source = 0;
                self.rack.replace = false;
                self.catalog = V::Null;
                return match k {
                    0 => op(
                        "devices.listParameters",
                        json!({"devicePath":path,"assignedOnly":true}),
                    ),
                    1 => op("devicePresets.list", json!({"devicePath":path})),
                    2 => op("sidechains.get", json!({"ownerPath":path})),
                    _ => V::Null,
                };
            }
            "rackPreset" => {
                return op(
                    "devices.applyPreset",
                    json!({"devicePath":path,"presetId":d[k]["id"]}),
                );
            }
            "rackReplace" => {
                self.side_scroll = 0;
                self.rack.replace = true;
                return op("devices.catalog", json!({}));
            }
            "rackRemove" => {
                self.rack.confirm = Some(op("devices.remove", json!({"devicePath":path})))
            }
            "rackConfirm" => return self.rack.confirm.take().unwrap_or(V::Null),
            "rackCancel" => self.rack.confirm = None,
            "rackUp" | "rackDown" => {
                if let Some(i) = self.device_index().and_then(|(i, count)| {
                    i.checked_add_signed(if what == "rackUp" { -1 } else { 1 })
                        .filter(|n| *n < count)
                }) {
                    return op("devices.move", json!({"devicePath":path,"toIndex":i}));
                }
            }
            "rackReset" => return self.param_value(k, n(&self.params[k]["defaultValue"])),
            "rackValue" => {
                self.rack.param = k;
                self.query.clear();
                self.editing = Some("Parameter value".into());
            }
            "rackAuto" => {
                let args = json!({"type":"absolute","target":{"kind":"plugin_param","devicePath":path,"parameterIndex":self.params[k]["index"],"modId":-1,"modParameterIndex":-1,"sendBusIndex":-1}});
                self.switch(Automation);
                return op("automation.createLane", args);
            }
            "rackType" => self.rack.source = k,
            "rackSource" => {
                let tid = id(&self.model["tracks"][k]["id"]);
                if tid < 0 || tid == self.track {
                    return V::Null;
                }
                side["type"] = d["supportedTypes"][self.rack.source].clone();
                side["sourceEndpointId"] = json!(format!("track:{tid}"));
                side["enabled"] = json!(true);
            }
            "rackDisconnect" => side["sourceEndpointId"] = V::Null,
            "rackEnable" => side["enabled"] = json!(!yes(&d["enabled"])),
            "rackListen" => side["listen"] = json!(!yes(&d["listen"])),
            "rackTap" => {
                side["tapPoint"] = json!(if d["tapPoint"] == "preFx" {
                    "postFader"
                } else {
                    "preFx"
                })
            }
            "rackGain" => {
                side["gainDb"] = json!(
                    (n(&d["gainDb"]) + if k == 0 { -1. } else { 1. })
                        .max(n(&d["gainDbMin"]))
                        .min(n(&d["gainDbMax"]))
                )
            }
            "rackPadPage" => {
                self.rack.pad_page = k;
                self.rack.pad = k * 16;
            }
            "rackPad" => self.rack.pad = k,
            "rackCreate" => {
                return op(
                    "pads.create",
                    json!({"gridPath":path,"padIndex":self.rack.pad}),
                );
            }
            "rackMute" | "rackSolo" | "rackBypass" | "rackLevel" | "rackPan" => {
                let pad = self.pad(self.rack.pad);
                let (key, value) = match what {
                    "rackMute" => ("muted", json!(!yes(&pad["muted"]))),
                    "rackSolo" => ("solo", json!(!yes(&pad["solo"]))),
                    "rackBypass" => ("bypassed", json!(!yes(&pad["bypassed"]))),
                    "rackLevel" => (
                        "levelDb",
                        json!((n(&pad["levelDb"]) + if k == 0 { -1. } else { 1. }).clamp(-60., 6.)),
                    ),
                    _ => (
                        "pan",
                        json!((n(&pad["pan"]) + if k == 0 { -0.05 } else { 0.05 }).clamp(-1., 1.)),
                    ),
                };
                return op(
                    "pads.update",
                    json!({"gridPath":path,"padIndex":self.rack.pad,(key):value}),
                );
            }
            _ => {}
        }
        if side.as_object().unwrap().len() > 1 {
            op("sidechains.set", side)
        } else {
            V::Null
        }
    }
    pub(super) fn rack_view(&self, b: &mut PageMarkup, x: i32, w: i32) {
        let catalog = !self.catalog.is_null();
        let tab = self.rack.tab;
        let d = &self.rack.data;
        let mut y = 106;
        if catalog || self.device.is_null() {
            b.text(
                "cap",
                (x, y, w - if catalog { 193 } else { 104 }, 27),
                if self.rack.replace {
                    "REPLACE DEVICE"
                } else if self.graph.parent.is_object() {
                    "ADD TO CHAIN"
                } else if catalog {
                    "ADD TO TRACK"
                } else {
                    "DEVICE EDITOR"
                },
            );
            b.button(
                "pluginOpen",
                (x + w - if catalog { 184 } else { 87 }, y, 85, 27),
                "Plug-ins",
                false,
            );
            if !catalog {
                b.text(
                    "muted",
                    (x, y + 44, w, 28),
                    "Select a device to edit its controls.",
                );
                return;
            }
            b.button("search", (x + w - 92, y, 92, 27), "Search", false);
            y += 38;
            if self.graph.parent.is_object() {
                b.button(
                    "nodeBack",
                    (x, y, w, 28),
                    "Cancel and return to racks",
                    false,
                );
                y += 36;
            } else if self.rack.replace {
                b.button("rackTab0", (x, y, w, 28), "Cancel replacement", false);
                y += 36;
            }
        } else {
            let have_pads = rows(&self.model["pads"])
                .iter()
                .any(|v| v["gridPath"] == self.device);
            let count = if have_pads { 4 } else { 3 };
            let stride = (w + 4) / count;
            for (i, name) in ["Controls", "Presets", "Sidechain", "Pads"]
                .iter()
                .take(count as usize)
                .enumerate()
            {
                b.add(
                    &format!("rackTab{i}"),
                    if i == tab { "tab on" } else { "tab" },
                    (x + i as i32 * stride, y, stride - 4, 29),
                    name,
                    "",
                );
            }
            y += 38;
            let buttons = if tab == 0 { 6 } else { 4 };
            let width = (w + 4) / buttons;
            for (i, (key, text)) in [
                ("rackUp", "Up"),
                ("rackDown", "Down"),
                ("rackReplace", "Replace"),
                ("rackRemove", "Remove"),
                ("modOpen", "Mods"),
                ("search", "Search"),
            ]
            .iter()
            .take(buttons as usize)
            .enumerate()
            {
                let title = if width < 68 {
                    ["Up", "Down", "Swap", "Del", "Mods", "Find"][i]
                } else {
                    text
                };
                b.button(key, (x + i as i32 * width, y, width - 4, 27), title, false);
            }
            y += 39;
            if tab == 0 && self.rack.confirm.is_none() {
                b.button("panelOpen", (x, y, w / 2 - 3, 27), "Expand controls", false);
                b.button(
                    "cfgOpen",
                    (x + w / 2 + 3, y, w / 2 - 3, 27),
                    "Configure",
                    false,
                );
                y += 35;
            }
        }
        if self.rack.confirm.is_some() {
            b.text(
                "title",
                (x, y, w, 36),
                if self.rack.replace {
                    "Replace this device and its settings?"
                } else {
                    "Remove this device from the chain?"
                },
            );
            b.button("rackCancel", (x, y + 46, 105, 32), "Cancel", false);
            b.add(
                "rackConfirm",
                "danger",
                (x + 115, y + 46, 115, 32),
                if self.rack.replace {
                    "Replace"
                } else {
                    "Remove"
                },
                "",
            );
            return;
        }
        if !catalog && tab == 3 {
            let width = (w + 4) / 4;
            for i in 0..4 {
                b.button(
                    &format!("rackPadPage{i}"),
                    (x + i * width, y, width - 4, 26),
                    &format!("Page {}", i + 1),
                    self.rack.pad_page == i as usize,
                );
            }
            y += 33;
            let height = ((self.h - y - 122) / 4).clamp(25, 72);
            for i in 0..16 {
                let index = self.rack.pad_page * 16 + i;
                let pad = self.pad(index);
                let title = if s(&pad["name"]).is_empty() {
                    format!("Note {}", index + 24)
                } else {
                    s(&pad["name"]).into()
                };
                let class = if self.rack.pad == index {
                    "hot"
                } else if yes(&pad["populated"]) {
                    "lit"
                } else {
                    "control"
                };
                b.add(
                    &format!("rackPad{index}"),
                    class,
                    (
                        x + i as i32 % 4 * width,
                        y + (3 - i as i32 / 4) * height,
                        width - 4,
                        height - 4,
                    ),
                    &title,
                    "",
                );
            }
            y += height * 4 + 5;
            let pad = self.pad(self.rack.pad);
            if !yes(&pad["populated"]) {
                b.button("rackCreate", (x, y, w, 30), "Create pad chain", false);
                return;
            }
            for (i, (key, title, field)) in [
                ("rackMute", "Mute", "muted"),
                ("rackSolo", "Solo", "solo"),
                ("rackBypass", "Bypass", "bypassed"),
            ]
            .iter()
            .enumerate()
            {
                b.button(
                    key,
                    (x + i as i32 * w / 3, y, w / 3 - 4, 28),
                    title,
                    yes(&pad[*field]),
                );
            }
            for (i, (key, label)) in [
                ("rackLevel", format!("{:.1} dB", n(&pad["levelDb"]))),
                ("rackPan", format!("Pan {:.0}", 100. * n(&pad["pan"]))),
            ]
            .iter()
            .enumerate()
            {
                let l = x + i as i32 * w / 2;
                b.button(&format!("{key}0"), (l, y + 35, 28, 28), "-", false);
                b.text("control", (l + 30, y + 35, w / 2 - 64, 28), label);
                b.button(
                    &format!("{key}1"),
                    (l + w / 2 - 32, y + 35, 28, 28),
                    "+",
                    false,
                );
            }
            return;
        }
        if !catalog && tab == 2 {
            let kinds = rows(&d["supportedTypes"]);
            if kinds.is_empty() {
                b.text("muted", (x, y, w, 28), "No sidechain input on this device.");
                return;
            }
            for (i, t) in kinds.iter().enumerate() {
                b.button(
                    &format!("rackType{i}"),
                    (x + i as i32 * 85, y, 80, 28),
                    &s(t).to_uppercase(),
                    i == self.rack.source,
                );
            }
            if !d["sourceEndpointId"].is_null() {
                b.button(
                    "rackDisconnect",
                    (x + w - 99, y, 99, 28),
                    "Disconnect",
                    false,
                );
                y += 34;
                b.button("rackEnable", (x, y, 76, 28), "Enabled", yes(&d["enabled"]));
                if d["type"] == "audio" {
                    if yes(&d["supportsListen"]) {
                        b.button(
                            "rackListen",
                            (x + 82, y, 72, 28),
                            "Listen",
                            yes(&d["listen"]),
                        );
                    }
                    if rows(&d["supportedTapPoints"]).len() > 1 {
                        b.button(
                            "rackTap",
                            (x + 160, y, 98, 28),
                            if d["tapPoint"] == "preFx" {
                                "Pre FX"
                            } else {
                                "Post fader"
                            },
                            false,
                        );
                    }
                    if yes(&d["supportsGain"]) {
                        y += 34;
                        b.button("rackGain0", (x, y, 32, 26), "-", false);
                        b.text(
                            "control",
                            (x + 36, y, 106, 26),
                            &format!("{:.1} dB", n(&d["gainDb"])),
                        );
                        b.button("rackGain1", (x + 146, y, 32, 26), "+", false);
                    }
                }
            }
            y += 38;
            for (i, t) in rows(&self.model["tracks"])
                .iter()
                .enumerate()
                .skip(self.side_scroll as usize)
            {
                if id(&t["id"]) == self.track {
                    continue;
                }
                if y + 32 > self.h - 31 {
                    break;
                }
                b.button(
                    &format!("rackSource{i}"),
                    (x, y, w, 30),
                    s(&t["name"]),
                    d["sourceEndpointId"] == format!("track:{}", id(&t["id"])),
                );
                y += 35;
            }
            return;
        }
        let data = rows(if catalog {
            &self.catalog
        } else if tab == 1 {
            d
        } else {
            &self.params
        });
        if data.is_empty() {
            b.text("muted", (x, y, w, 30), "No matching entries.");
        }
        for (i, v) in data.iter().enumerate().skip(self.side_scroll as usize) {
            if y + 34 > self.h - 31 {
                break;
            }
            if catalog || tab == 1 {
                let key = if catalog { "add" } else { "rackPreset" };
                b.item(&format!("{key}{i}"), (x, y, w, 33), "");
                b.text(
                    "",
                    (x + 10, y, w - if catalog && w > 420 { 174 } else { 20 }, 33),
                    s(&v["name"]),
                );
                if catalog && w > 420 {
                    b.text("muted", (x + w - 150, y, 142, 33), s(&v["manufacturer"]));
                }
                y += 38;
            } else {
                let small = w < 430;
                if small && y + 65 > self.h - 31 {
                    break;
                }
                let pw = if small { w } else { w - 208 };
                let display = if s(&v["displayValue"]).is_empty() {
                    format!("{:.3} {}", n(&v["currentValue"]), s(&v["unit"]))
                } else {
                    s(&v["displayValue"]).to_owned()
                };
                b.item(&format!("param{i}"), (x, y, pw, 30), s(&v["name"]));
                b.add(
                    "",
                    "nohit",
                    (x, y + 29, (n(&v["normalizedValue"]) * pw as f64) as i32, 3),
                    "",
                    "background:#74e8ce",
                );
                if small {
                    y += 35;
                }
                let l = if small { x } else { x + pw + 5 };
                b.button(
                    &format!("rackValue{i}"),
                    (l, y, x + w - l - 105, 30),
                    &display,
                    false,
                );
                b.button(
                    &format!("rackReset{i}"),
                    (x + w - 101, y, 50, 30),
                    "Reset",
                    false,
                );
                b.button(
                    &format!("rackAuto{i}"),
                    (x + w - 47, y, 47, 30),
                    "Auto",
                    false,
                );
                y += 40;
            }
        }
    }
}
