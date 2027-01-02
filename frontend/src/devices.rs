// SPDX-License-Identifier: GPL-3.0-or-later
use super::*;
use view::PageMarkup;

#[derive(Default)]
pub(super) struct Rack {
    pub panel: instrument::Panel,
    pub tab: usize,
    pub data: V,
    pub source: usize,
    pub param: usize,
}
impl Workspace {
    pub(super) fn rack_count(&self) -> usize {
        if self.graph.active {
            return self.graph_count();
        }
        match self.rack.tab {
            1 => rows(&self.rack.data).len(),
            2 => rows(&self.model["tracks"]).len(),
            _ => rows(&self.params).len(),
        }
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
            "rackTab" if k == 3 => {
                return self
                    .selected_device()
                    .map_or(V::Null, |i| self.kit_open(i, None));
            }
            "rackTab" => {
                self.side_scroll = 0;
                self.rack.tab = k;
                self.rack.data = V::Null;
                self.rack.source = 0;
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
                if let Some(i) = rows(&self.model["devices"])
                    .iter()
                    .position(|d| d["devicePath"] == self.device)
                {
                    return self.request_gallery(0, Some(i));
                }
            }
            "rackRemove" => {
                if let Some(i) = self.selected_device() {
                    return self.remove_slot(i);
                }
            }
            "rackUp" | "rackDown" => {
                if let Some(i) = self.selected_device() {
                    return self.shift_slot(&self.model["devices"][i], what == "rackDown");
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
            _ => {}
        }
        if side.as_object().unwrap().len() > 1 {
            op("sidechains.set", side)
        } else {
            V::Null
        }
    }
    pub(super) fn rack_view(&self, b: &mut PageMarkup, x: i32, w: i32) {
        let tab = self.rack.tab;
        let d = &self.rack.data;
        let mut y = 106;
        if self.device.is_null() {
            b.text("cap", (x, y, w - 95, 27), "DEVICE CHAIN");
            b.button("pluginOpen", (x + w - 90, y, 90, 27), "Plug-ins", false);
            self.device_starter(b, x, y + 50, w);
            return;
        } else {
            let grid = self
                .selected_device()
                .is_some_and(|i| self.is_grid(&self.model["devices"][i]));
            let count = if grid { 4 } else { 3 };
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
            if tab == 0 {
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
        if tab == 2 {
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
        if tab == 0 {
            let tall = ((self.h - 31 - y) * 3 / 5).min(330);
            if self.eq_view(b, (x, y, w, tall)) {
                y += tall + 8;
            }
        }
        let data = rows(if tab == 1 { d } else { &self.params });
        if data.is_empty() {
            b.text("muted", (x, y, w, 30), "No matching entries.");
        }
        for (i, v) in data.iter().enumerate().skip(self.side_scroll as usize) {
            if y + 34 > self.h - 31 {
                break;
            }
            if tab == 1 {
                b.item(&format!("rackPreset{i}"), (x, y, w, 33), s(&v["name"]));
                y += 38;
            } else {
                let small = w < 430;
                if small && y + 65 > self.h - 31 {
                    break;
                }
                let pw = if small { w } else { w - 208 };
                let display = if s(&v["displayValue"]).is_empty() {
                    chain::reading(v)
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
                b.add(
                    &format!("rackReset{i}"),
                    "tab",
                    (x + w - 101, y, 50, 30),
                    "Reset",
                    "",
                );
                b.add(
                    &format!("rackAuto{i}"),
                    "tab",
                    (x + w - 47, y, 47, 30),
                    "Auto",
                    "",
                );
                y += 40;
            }
        }
    }
}
