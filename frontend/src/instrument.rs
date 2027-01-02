// SPDX-License-Identifier: GPL-3.0-or-later
use super::*;
use view::PageMarkup;

#[derive(Default)]
pub(super) struct Panel {
    pub open: bool,
    /// Every control as a list, for a device with a face of its own.
    pub plain: bool,
    pub map: sampler::Map,
    pub seq: pattern::Sequencer,
    pub section: usize,
    pub filter: usize,
    pub draft: Option<(usize, f64)>,
}
const LABELS: [&str; 7] = [
    "All", "Voices", "Filters", "Envelope", "Motion", "Mix", "Other",
];
fn group(name: &str) -> usize {
    let lower = name.to_lowercase();
    for (i, terms) in [
        &["attack", "decay", "sustain", "release", "hold", "envelope"][..],
        &[
            "osc ",
            "oscillator",
            "voice",
            "wave",
            "unison",
            "tune",
            "pitch",
            "bend",
            "glide",
            "coarse",
            "octave",
            "operator",
            "ratio ",
        ],
        &[
            "filter",
            "cutoff",
            "resonance",
            "band ",
            "freq",
            "slope",
            "highpass",
            "lowpass",
            "shelf",
            "peak ",
        ],
        &[
            "lfo", "speed", "mod ", "depth", "rate", "delay", "sync", "phase", "motion", "vibrato",
            "tremolo", "flutter",
        ],
        &[
            "pan",
            "volume",
            "gain",
            "drive",
            "output",
            "input",
            "mix",
            "width",
            "wet",
            "dry",
            "feedback",
            "level",
            "balance",
            "threshold",
            "ratio",
            "ceiling",
        ],
    ]
    .iter()
    .enumerate()
    {
        if terms.iter().any(|t| lower.contains(t)) {
            return [3, 1, 2, 4, 5][i];
        }
    }
    6
}
pub(super) fn display(v: &V, value: f64, preview: bool) -> String {
    if !preview && !s(&v["displayValue"]).is_empty() {
        return s(&v["displayValue"]).into();
    }
    if v["scale"] == "boolean" {
        return if value > n(&v["minValue"]) {
            "On"
        } else {
            "Off"
        }
        .into();
    }
    if !rows(&v["choices"]).is_empty()
        && let Some(label) = v["choices"][(value - n(&v["minValue"])).round() as usize].as_str()
    {
        return label.into();
    }
    let text = if value.abs() >= 1000. {
        format!("{value:.1}")
    } else {
        format!("{value:.3}")
    };
    format!(
        "{} {}",
        text.trim_end_matches('0').trim_end_matches('.'),
        s(&v["unit"])
    )
}
/// Where a control sits in its range, using the engine's own curve until a drag begins.
pub(super) fn position(v: &V, draft: Option<f64>) -> f64 {
    let Some(value) = draft else {
        return n(&v["normalizedValue"]);
    };
    let (a, z) = (n(&v["minValue"]), n(&v["maxValue"]));
    if v["scale"] == "logarithmic" && a > 0. {
        (value / a).ln() / (z / a).ln()
    } else {
        (value - a) / (z - a)
    }
}
impl Workspace {
    pub(super) fn drag_value(&self, k: usize, delta: f64, shift: bool) -> Option<f64> {
        let v = &self.params[k];
        let (a, z) = (n(&v["minValue"]), n(&v["maxValue"]));
        if z <= a {
            return None;
        }
        let movement = delta / if shift { 2600. } else { 260. };
        let current = n(&v["currentValue"]);
        let value = if v["scale"] == "logarithmic" && a > 0. {
            current * (z / a).powf(movement)
        } else {
            current + movement * (z - a)
        };
        Some(
            if matches!(s(&v["scale"]), "discrete" | "boolean") {
                value.round()
            } else {
                value
            }
            .clamp(a, z),
        )
    }
    fn panel_filter(&self, p: &V) -> bool {
        match self.rack.panel.filter {
            1 => yes(&p["visible"]),
            2 => yes(&p["miniMixer"]),
            3 => yes(&p["aiAgentEnabled"]),
            _ => true,
        }
    }
    fn bank(&self) -> Vec<usize> {
        rows(&self.params)
            .iter()
            .enumerate()
            .filter(|(_, v)| {
                self.panel_filter(v)
                    && (self.rack.panel.section == 0
                        || self.rack.panel.section == group(s(&v["name"])))
            })
            .map(|(i, _)| i)
            .collect()
    }
    fn geometry(&self) -> (i32, i32, i32) {
        let density = self.model["preferences"]["DensityPercent"]
            .as_i64()
            .unwrap_or(100)
            .clamp(60, 140) as i32;
        let columns = (self.w / (255 * density / 100).max(248)).clamp(2, 6);
        let bands = ((self.h - 259) / (109 * density / 100).max(108)).clamp(1, 6);
        (columns, bands, ((self.h - 259) / bands).min(144))
    }
    pub(super) fn panel_scroll(&mut self, delta: i32) {
        let (cols, bands, _) = self.geometry();
        let last = ((self.bank().len() as i32 + cols - 1) / cols - bands).max(0);
        self.side_scroll = (self.side_scroll + delta).clamp(0, last);
        self.rebuild = true;
    }
    pub(super) fn panel_action(&mut self, key: &str, i: usize) -> V {
        self.rebuild = true;
        self.rack.panel.draft = None;
        match key {
            "panelClose" if self.shop.open && self.stone_shown() => {
                return self.shop_action("shopOpen", 0);
            }
            "panelClose" if self.riffs.open && self.stone_shown() => {
                self.riffs.open = false;
            }
            "panelClose" if self.rack.panel.plain && self.stone_open() => {
                self.rack.panel.plain = false;
                self.side_scroll = 0;
            }
            "panelClose" => {
                if let Some(page) = self.slots.back.take() {
                    self.switch(page);
                    return V::Null;
                }
                self.rack.panel = Default::default();
                self.side_scroll = 0;
            }
            "panelFilter" => {
                self.rack.panel.filter = (self.rack.panel.filter + 1) % 4;
                self.rack.panel.section = 0;
                self.side_scroll = 0;
            }
            "panelPrev" => self.panel_scroll(-self.geometry().1),
            "panelNext" => self.panel_scroll(self.geometry().1),
            "panelSection" => {
                self.rack.panel.section = i;
                self.side_scroll = 0;
            }
            "panelAll" | "panelOpen" => {
                self.rack.panel.open = true;
                self.rack.panel.filter = 0;
                self.rack.panel.section = 0;
                self.side_scroll = 0;
                return op(
                    "devices.listParameters",
                    json!({"devicePath":self.device,"assignedOnly":true}),
                );
            }
            "panelStep" => {
                let k = i / 2;
                let v = &self.params[k];
                let (a, z) = (n(&v["minValue"]), n(&v["maxValue"]));
                let d = if i.is_multiple_of(2) { -1. } else { 1. };
                let value = if v["scale"] == "boolean" {
                    if d > 0. { z } else { a }
                } else if v["scale"] == "discrete" || !rows(&v["choices"]).is_empty() {
                    n(&v["currentValue"]) + d
                } else {
                    self.drag_value(k, d * 2.6, false).unwrap_or(a)
                };
                return self.param_value(k, value);
            }
            _ => {}
        }
        V::Null
    }
    pub(super) fn draw_panel(&self, b: &mut PageMarkup) {
        let Some((idx, d)) = rows(&self.model["devices"])
            .iter()
            .enumerate()
            .find(|(_, v)| v["devicePath"] == self.device)
        else {
            return;
        };
        if self.stone_shown() {
            self.draw_stones(b);
            return;
        }
        let r = self.w - 14;
        let compact = self.w < 850;
        b.button(
            "panelClose",
            (14, 106, 88, 30),
            if self.slots.back.is_some() || self.stone_open() {
                "Back"
            } else {
                "Chain"
            },
            false,
        );
        b.text(
            "sheetTitle",
            (114, 103, r - 114 - if compact { 293 } else { 395 }, 35),
            s(&d["name"]),
        );
        b.button(
            &format!("bypass{idx}"),
            (r - 284, 106, 86, 30),
            "Bypass",
            yes(&d["bypassed"]),
        );
        b.button("modOpen", (r - 191, 106, 96, 30), "Mods", false);
        b.button("search", (r - 88, 106, 88, 30), "Search", false);
        if !compact {
            b.button("panelAll", (r - 385, 106, 94, 30), "Refresh", false);
        }
        let sampler = yes(&d["sampler"]);
        let seq = d["pattern"].is_object();
        let ir = yes(&d["impulse"]);
        if seq && self.rack.panel.seq.open {
            self.draw_pattern(b);
            return;
        }
        if seq {
            b.button("seqOpen", (r - 85, 145, 85, 28), "Pattern", false);
        }
        if ir {
            b.button("loadIR", (r - 85, 145, 85, 28), "Load IR", false);
        }
        if sampler && self.rack.panel.map.open {
            self.draw_zones(b);
            return;
        }
        if sampler {
            b.button("zoneOpen", (r - 85, 145, 85, 28), "Map", false);
        }
        if yes(&d["empty"]) {
            let area = (231, self.h - 68, 140, 27);
            b.button("shopOpen", area, "Monolith library", false);
        }
        b.button(
            "panelFilter",
            (14, self.h - 68, 108, 27),
            ["All controls", "Visible", "Mini FX", "Agent"][self.rack.panel.filter],
            self.rack.panel.filter != 0,
        );
        b.button("cfgOpen", (129, self.h - 68, 95, 27), "Configure", false);
        let mut counts = [0; 7];
        for p in rows(&self.params).iter().filter(|p| self.panel_filter(p)) {
            counts[group(s(&p["name"]))] += 1;
            counts[0] += 1;
        }
        let visible = counts.iter().filter(|c| **c > 0).count().max(1) as i32;
        let tw = ((self.w - 21 - if sampler || seq || ir { 94 } else { 0 }) / visible).min(157);
        let mut x = 14;
        for (i, label) in LABELS.iter().enumerate() {
            if i > 0 && counts[i] == 0 {
                continue;
            }
            b.add(
                &format!("panelSection{i}"),
                if i == self.rack.panel.section {
                    "tab on"
                } else {
                    "tab"
                },
                (x, 145, tw - 6, 28),
                label,
                "",
            );
            x += tw;
        }
        if self.eq_ready() {
            let label = if self.eq.knobs { "Graph" } else { "Knobs" };
            b.button("eqKnobs", (231, self.h - 68, 85, 27), label, false);
            let area = (14, 184, self.w - 28, self.h - 260);
            if !self.eq.knobs && self.rack.panel.section == 0 && self.eq_view(b, area) {
                return;
            }
        }
        let (cols, bands, h) = self.geometry();
        let w = (self.w - 20) / cols;
        let bank = self.bank();
        let size = (bands * cols) as usize;
        let offset = (self.side_scroll * cols) as usize;
        if bank.is_empty() {
            b.text(
                "muted",
                (16, 192, r - 135, 32),
                "No matching controls. Change the filter or use Configure.",
            );
            if compact {
                b.button("panelAll", (r - 105, 192, 105, 30), "Show all", true);
            }
            return;
        }
        for (j, &k) in bank.iter().skip(offset).take(size).enumerate() {
            let v = &self.params[k];
            let x = 14 + j as i32 % cols * w;
            let y = 184 + j as i32 / cols * h;
            let g = group(s(&v["name"]));
            let colour = [
                "#74e8ce", "#9fc1ff", "#74e8ce", "#ffae77", "#c4a6ff", "#e8cd83", "#a7b9d2",
            ][g];
            let draft = self
                .rack
                .panel
                .draft
                .filter(|(i, _)| *i == k)
                .map(|(_, v)| v);
            let value = draft.unwrap_or_else(|| n(&v["currentValue"]));
            let norm = position(v, draft);
            let ww = w - 34;
            let style = s(&d["controlStyle"]);
            let dial = !matches!(style, "text" | "sliders");
            let size = (h - 57).clamp(42, 76);
            let value_label = display(v, value, draft.is_some());
            let bar = y + (h - 8) / 2 - 4;
            b.add(
                &format!("param{k}"),
                "module",
                (x, y, w - 8, h - 8),
                s(&v["name"]),
                &format!("padding-right:{}px", if dial { size + 23 } else { 12 }),
            );
            b.add(
                "",
                "nohit",
                (x + 13, y + 12, 3, 15),
                "",
                &format!("background:{colour};border-radius:2px"),
            );
            if dial || style == "text" {
                if dial {
                    b.dials.push(visuals::Dial {
                        key: format!("param{k}"),
                        x: x + w - 20 - size,
                        y: y + 5,
                        size,
                        value: norm.clamp(0., 1.) as f32,
                        group: g,
                    });
                }
                b.add(
                    "",
                    "nohit",
                    (
                        x + 22,
                        y + 30,
                        w - 49 - if dial { size } else { 0 },
                        (h - 80).max(22),
                    ),
                    &value_label,
                    &format!("font-size:17px;font-weight:650;color:{colour}"),
                );
            } else {
                b.add(
                    "",
                    "nohit",
                    (x + 13, bar, ww, 5),
                    "",
                    "background:#0b111b;border-radius:3px",
                );
                let amount = (norm.clamp(0., 1.) * ww as f64).round() as i32;
                b.add(
                    "",
                    "nohit",
                    (x + 13, bar, amount, 5),
                    "",
                    &format!("background:{colour};border-radius:3px"),
                );
                b.rect("faderCap nohit", (x + 10 + amount, bar - 4, 7, 13));
            }
            let top = y + h - 46;
            b.button(
                &format!("panelStep{}", k * 2),
                (x + 10, top, 25, 27),
                "-",
                false,
            );
            b.button(
                &format!("rackValue{k}"),
                (x + 39, top, w - 185, 27),
                if dial || style == "text" {
                    "Edit value"
                } else {
                    &value_label
                },
                false,
            );
            b.button(
                &format!("panelStep{}", k * 2 + 1),
                (x + w - 142, top, 25, 27),
                "+",
                false,
            );
            b.button(
                &format!("rackReset{k}"),
                (x + w - 113, top, 45, 27),
                "Reset",
                false,
            );
            b.button(
                &format!("rackAuto{k}"),
                (x + w - 64, top, 46, 27),
                "Auto",
                false,
            );
        }
        let y = self.h - 68;
        b.text(
            "muted",
            (235, y, r - 396, 27),
            &format!(
                "{} - {} of {} controls{}",
                offset + 1,
                (offset + size).min(bank.len()),
                bank.len(),
                if self.w > 820 {
                    "     /     Shift-drag for fine control"
                } else {
                    ""
                }
            ),
        );
        if offset > 0 {
            b.button("panelPrev", (r - 151, y, 74, 27), "Previous", false);
        }
        if offset + size < bank.len() {
            b.button("panelNext", (r - 70, y, 70, 27), "Next", false);
        }
    }
}
