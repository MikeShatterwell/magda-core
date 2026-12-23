// SPDX-License-Identifier: GPL-3.0-or-later
//! One selected processor, paired samples. The dock shares the full view's
//! selection and images without rebuilding the arrangement on each packet.
use super::*;
use chain::Plot;
use std::{fmt::Write, sync::Arc};
use view::PageMarkup;

#[derive(Default)]
pub(super) struct Flow {
    pub full: bool,
    hold: bool,
    frame: V,
    quiet: bool,
    first: usize,
    upstream: bool,
    route_page: usize,
}
impl Flow {
    pub(super) fn receive(&mut self, packet: V) -> bool {
        let was_quiet = self.quiet;
        self.quiet = n(&packet["after"]["rms"]).max(n(&packet["before"]["rms"])) <= -110.;
        if !self.quiet || self.frame["source"] != packet["source"] {
            self.frame = packet;
            return true;
        }
        !was_quiet
    }
}

const INPUT: [u8; 3] = [124, 184, 255];
const OUTPUT: [u8; 3] = [89, 232, 195];
const SIDE: [u8; 3] = [216, 158, 255];
fn trace(p: &mut Plot, series: &V, range: (i32, i32), center: i32, scale: f64, kind: usize) {
    let values = rows(series);
    let (left, right) = range;
    let mut last = None;
    let limit = p.h - 3;
    let y = |v: f64| (center - (v * scale).round() as i32).clamp(2, limit);
    if kind == 1 {
        for (i, v) in values.iter().enumerate() {
            let x = left + (right - left) * i as i32 / 119;
            let point = (x, y(n(v) + 90.));
            if let Some(prev) = last {
                p.line(prev, point, 0.96);
            }
            last = Some(point);
        }
    } else {
        for (i, v) in values.chunks_exact(2).enumerate() {
            if kind == 0 {
                let x = left + (right - left) * i as i32 / 255;
                let a = (x, y(n(&v[0])));
                let b = (x, y(n(&v[1])));
                if let Some(prev) = last {
                    p.line(prev, a, 0.54);
                }
                p.line(a, b, 0.96);
                last = Some(b);
            } else {
                let x = ((left + right) / 2 + (n(&v[0]) * scale) as i32).clamp(left, right);
                let y = y(n(&v[1]));
                p.dot(x, y, 1.);
                p.dot(x + 1, y, 0.5);
                p.dot(x, y + 1, 0.5);
            }
        }
    }
}
fn plot(w: i32, h: i32, data: &V, gain: f64, ink: [u8; 3]) -> Option<Arc<ruin::image::Image>> {
    if w < 80 || h < 12 {
        return None;
    }
    let mut p = Plot {
        w,
        h,
        ink: [53, 76, 99],
        pixels: vec![0; (w * h * 4) as usize],
    };
    let a = w * 34 / 100;
    let b = w * 79 / 100;
    let mid = h / 2;
    let cx = (w + b) / 2;
    for i in 1..8 {
        let y = h * i / 8;
        p.line((0, y), (b - 4, y), if i == 4 { 0.96 } else { 0.35 });
    }
    for i in 0..=10 {
        let x = a + 4 + (b - a - 9) * i / 10;
        p.line((x, 1), (x, h - 2), 0.6);
    }
    let radius = (mid - 3).min((w - b) / 2 - 4);
    for i in 0..=100 {
        let t = i as f64 * std::f64::consts::TAU / 100.;
        p.dot(
            cx + (t.cos() * radius as f64) as i32,
            mid + (t.sin() * radius as f64) as i32,
            0.9,
        );
    }
    p.line((cx - radius, mid), (cx + radius, mid), 0.9);
    p.line((cx, mid - radius), (cx, mid + radius), 0.9);
    p.ink = ink;
    trace(
        &mut p,
        &data["wave"],
        (3, a - 5),
        mid,
        gain * (mid - 3) as f64,
        0,
    );
    trace(
        &mut p,
        &data["space"],
        (b + 3, w - 4),
        mid,
        gain * radius as f64,
        2,
    );
    for (name, color) in [("sides", SIDE), ("mid", ink)] {
        p.ink = color;
        trace(
            &mut p,
            &data[name],
            (a + 4, b - 5),
            h - 3,
            (h - 6) as f64 / 90.,
            1,
        );
    }
    ruin::image::Image::from_rgba8(w as u32, h as u32, p.pixels)
        .ok()
        .map(Arc::new)
}
fn level(v: &V) -> String {
    if n(v) <= -110. {
        "silence".into()
    } else {
        format!("{:.1} dBFS", n(v))
    }
}
impl Workspace {
    fn flow_nodes(&self) -> Vec<(usize, &V)> {
        rows(&self.model["devices"])
            .iter()
            .enumerate()
            .filter(|(_, d)| d["trackId"] == self.track)
            .collect()
    }
    fn flow_index(&self, nodes: &[(usize, &V)]) -> usize {
        nodes
            .iter()
            .position(|(_, d)| d["devicePath"] == self.device)
            .unwrap_or(0)
    }
    fn flow_source(&self) -> V {
        let nodes = self.flow_nodes();
        let Some((_, d)) = nodes.get(self.flow_index(&nodes)) else {
            return V::Null;
        };
        if !d["flowId"].is_i64() || yes(&d["bypassed"]) {
            return V::Null;
        }
        json!({"track":self.track,"id":d["flowId"],"post":yes(&d["postFx"]),"project":self.model["project"]["path"]})
    }
    pub(super) fn flow_watch(&self) -> V {
        if self.docks.detached
            || (self.flow.hold && self.flow.frame["source"] == self.flow_source())
            || self.startup.is_object()
        {
            return V::Null;
        }
        if self.flow.full
            || (self.page == Arrange && self.docks.tab == 3 && self.bottom() < self.h - 31)
        {
            self.flow_source()
        } else {
            V::Null
        }
    }
    pub(super) fn flow_action(&mut self, what: &str, k: i64) -> V {
        match what {
            "flowOpen" | "flowChain" | "flowExpand" => {
                self.switch(Devices);
                self.flow.full = true;
                self.flow.first = rows(&self.model["tracks"])
                    .iter()
                    .position(|t| t["id"] == self.track)
                    .unwrap_or(0)
                    .saturating_sub(2);
            }
            "flowDevices" => self.switch(Devices),
            "flowBus" => {
                if let Some((id, _)) = self.flow_links().get(k as usize) {
                    return self.flow_action("flowTrack", *id);
                }
            }
            "flowUpstream" => {
                self.flow.upstream = !self.flow.upstream;
                self.flow.route_page = 0;
            }
            "flowMore" => self.flow.route_page = self.flow.route_page.wrapping_add(1),
            "flowDock" => {
                self.switch(Arrange);
                self.docks.tab = 3;
                if !yes(&self.model["preferences"]["ShowBottomPanel"]) {
                    return op("workspace.layout", json!({"lower":true}));
                }
            }
            "flowHold" => {
                self.flow.hold = self.flow.frame.is_object()
                    && self.flow.frame["source"] == self.flow_source()
                    && !self.flow.hold;
            }
            "flowTrack" => {
                self.flow.route_page = 0;
                self.flow.hold = false;
                self.flow.first = rows(&self.model["tracks"])
                    .iter()
                    .position(|t| t["id"] == k)
                    .unwrap_or(0)
                    .saturating_sub(2);
                return self.action(&format!("track{k}"));
            }
            "flowEdit" => {
                self.switch(Devices);
                return self.action(&format!("device{k}"));
            }
            "flowNode" | "flowPrev" | "flowNext" => {
                let nodes = self.flow_nodes();
                let i = self.flow_index(&nodes);
                let index = match what {
                    "flowPrev" => i.saturating_sub(1),
                    "flowNext" => (i + 1).min(nodes.len().saturating_sub(1)),
                    _ => nodes
                        .iter()
                        .position(|(idx, _)| *idx == k as usize)
                        .unwrap_or(i),
                };
                if let Some((_, d)) = nodes.get(index) {
                    self.device = d["devicePath"].clone();
                    self.params = V::Null;
                    self.flow.hold = false;
                }
            }
            _ => {}
        }
        V::Null
    }
    fn flow_left(&self) -> i32 {
        if self.w < 880 {
            148
        } else {
            (self.w / 6).clamp(174, 264)
        }
    }
    pub(super) fn flow_wheel(&mut self, x: f64, step: i32) {
        if self.flow.full && x < self.flow_left() as f64 {
            self.flow.first = self
                .flow
                .first
                .saturating_add_signed(step as isize)
                .min(rows(&self.model["tracks"]).len().saturating_sub(1));
        } else if step != 0 {
            self.flow_action(if step > 0 { "flowNext" } else { "flowPrev" }, 0);
        }
        self.rebuild = true;
    }
    fn flow_size(&self) -> (i32, i32, i32, i32) {
        if self.flow.full {
            let x = self.flow_left() + 10;
            (x, 99, self.w - x - 12, self.h - 134)
        } else {
            (
                12,
                self.bottom() + 45,
                self.w - 24,
                self.h - 34 - self.bottom() - 45,
            )
        }
    }
    fn graph_size(&self) -> (i32, i32, i32, i32) {
        let (x, y, w, h) = self.flow_size();
        if self.flow.full {
            let start = if h >= 400 { 148 } else { 117 };
            let foot = if h >= 400 { 76 } else { 40 };
            (x, y + start, w, ((h - start - foot) / 2 - 15).max(16))
        } else {
            (x + 206, y + 24, w - 206, ((h - 24) / 2 - 2).max(12))
        }
    }
    pub(super) fn refresh_flow(&mut self) {
        if self.doc.element_by_id("flowReadout").is_none() {
            return;
        }
        let source = self.flow_source();
        let data = if source.is_object() && source == self.flow.frame["source"] {
            &self.flow.frame
        } else {
            &V::Null
        };
        let (_, _, w, h) = self.graph_size();
        let mut text = Vec::new();
        let peak = ["before", "after"]
            .into_iter()
            .flat_map(|key| rows(&data[key]["wave"]))
            .map(|v| n(v).abs())
            .fold(0.00001, f64::max);
        let gain = (1. / peak).clamp(0.001, 128.);
        for (name, key, ink) in [("flowIn", "before", INPUT), ("flowOut", "after", OUTPUT)] {
            let row = &data[key];
            if let Some(img) = plot(w, h, row, gain, ink) {
                self.doc.set_image(&format!("{name}.png"), img);
            }
            let label = if key == "before" { "IN" } else { "OUT" };
            let value = if data.is_null() {
                label.into()
            } else if n(&row["rms"]) <= -110. {
                format!("{label}    silence")
            } else {
                format!(
                    "{label}    {} RMS       Side {:.0}%       Correlation {:+.2}",
                    level(&row["rms"]),
                    n(&row["side"]) * 100.,
                    n(&row["correlation"])
                )
            };
            text.push((name, value));
        }
        let mut readout: String = if source.is_null() {
            "Bypassed or unavailable".into()
        } else if data.is_null() {
            "Play to capture a signal".into()
        } else if self.flow.hold {
            "HELD".into()
        } else if self.flow.quiet {
            "SILENT  /  Last signal".into()
        } else {
            "LIVE".into()
        };
        if !data.is_null() {
            let note = id(&data["note"]);
            if note >= 0 {
                let key = [
                    "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B",
                ][note as usize % 12];
                write!(
                    readout,
                    "    {key}{}  /  velocity {}",
                    note / 12 - 2,
                    id(&data["velocity"])
                )
                .unwrap();
            }
            let a = n(&data["before"]["rms"]);
            let b = n(&data["after"]["rms"]);
            if a > -110. && b > -110. {
                write!(readout, "    {:+.1} dB", b - a).unwrap();
            } else {
                write!(readout, "    {}", level(&data["after"]["rms"])).unwrap();
            }
            if self.flow.full && w > 700 {
                write!(
                    readout,
                    "     {:.1} ms window",
                    4096000. / n(&data["rate"]).max(1.)
                )
                .unwrap();
            }
        }
        text.push(("flowReadout", readout));
        if self.flow.full && w >= 760 {
            let mut label = String::new();
            if !data.is_null() {
                for (band, range) in [("Low", 0..36), ("Body", 36..72), ("Edge", 72..120)] {
                    let peak = |key: &str| {
                        ["mid", "sides"]
                            .into_iter()
                            .flat_map(|part| {
                                rows(&data[key][part])
                                    .iter()
                                    .enumerate()
                                    .filter(|(i, _)| range.contains(i))
                                    .map(|(_, v)| n(v))
                            })
                            .fold(-120., f64::max)
                    };
                    let (input, output) = (peak("before"), peak("after"));
                    if input > -90. && output > -90. {
                        write!(label, "{band} {:+.1}    ", output - input).unwrap();
                    }
                }
            }
            if !label.is_empty() {
                label.insert_str(0, "Peak change (dB)    ");
            }
            text.push(("flowBands", label));
        }
        for (key, value) in text {
            if let Some(node) = self.doc.element_by_id(key) {
                self.doc.set_text(node, &value);
            }
        }
        // A live dock redraw stays below the clip viewport. When an input
        // or model update already needs a paint, leave that damage intact.
        if !self.dirty
            && !self.rebuild
            && !self.flow.full
            && self.frame.len() == (self.w * self.h * 4) as usize
        {
            let top = self.bottom();
            if top > 0 && top < self.h - 31 {
                self.strips.push((0, top, self.w, self.h - 31 - top));
            }
        }
        self.dirty = true;
    }
    pub(super) fn draw_flow(&self, b: &mut PageMarkup, dock: bool) {
        let (x, y, w, h) = self.flow_size();
        let tracks = rows(&self.model["tracks"]);
        let nodes = self.flow_nodes();
        let selected = self.flow_index(&nodes);
        if !dock {
            b.rect("sheet", (6, y, x - 15, h));
            b.text("cap", (16, y + 2, x - 30, 26), "TRACKS   /   BUSES");
            for (i, t) in tracks.iter().skip(self.flow.first).enumerate() {
                let top = y + 34 + i as i32 * 33;
                if top + 30 > y + h {
                    break;
                }
                b.add(
                    &format!("flowTrack{}", id(&t["id"])),
                    if t["id"] == self.track { "lit" } else { "item" },
                    (11, top, x - 25, 29),
                    s(&t["name"]),
                    &format!("border-left:3px solid {}", view::tint(t)),
                );
            }
            b.text("title", (x, y, w - 296, 30), s(&self.track()["name"]));
            if !self.pane() {
                b.button(
                    "flowDock",
                    (x + w - 289, y, 121, 28),
                    "Dock in Arrange",
                    false,
                );
            }
            b.button(
                "flowHold",
                (x + w - 161, y, 73, 28),
                if self.flow.hold && self.flow.frame["source"] == self.flow_source() {
                    "Resume"
                } else {
                    "Hold"
                },
                self.flow.hold,
            );
            b.button("flowDevices", (x + w - 81, y, 81, 28), "Devices", false);
        }
        let Some(&(idx, d)) = nodes.get(selected) else {
            if !dock && self.track >= 0 && h >= 132 {
                self.flow_routes(b, x, y + 87, w);
            }
            b.text(
                "title",
                (x, y + 36, w - 126, 30),
                if self.track >= 0 {
                    "No processors on this track."
                } else {
                    "Choose a track to inspect."
                },
            );
            b.button(
                if dock {
                    "flowExpand"
                } else if self.track < 0 {
                    "newtrack"
                } else {
                    "quickEffect"
                },
                (x + w - 122, y + 36, 120, 28),
                if dock {
                    "Expand"
                } else if self.track < 0 {
                    "+ Track"
                } else {
                    "+ Effect"
                },
                false,
            );
            return;
        };
        if dock {
            b.button("flowPrev", (x, y, 32, 25), "<", false);
            b.button("flowNext", (x + 36, y, 32, 25), ">", false);
            b.button("flowExpand", (x + 74, y, 69, 25), "Expand", true);
            b.button(
                "flowHold",
                (x + 147, y, 52, 25),
                if self.flow.hold { "Live" } else { "Hold" },
                self.flow.hold,
            );
            self.device_card(
                b,
                &format!("flowEdit{idx}"),
                d,
                (x, y + 30, 199, (h - 31).min(66)),
            );
            if h > 124 {
                b.text("cap", (x, y + 99, 196, 23), "BLUE IN    /    MINT OUT");
            }
        } else {
            let visible = (w / 215).clamp(1, 5) as usize;
            let first = selected
                .saturating_sub(visible / 2)
                .min(nodes.len().saturating_sub(visible));
            let span = (w - 68) / visible.min(nodes.len()) as i32;
            let height = if h >= 400 { 65 } else { 42 };
            b.button("flowPrev", (x, y + 35, 28, height), "<", false);
            b.button("flowNext", (x + w - 28, y + 35, 28, height), ">", false);
            for (j, (i, node)) in nodes.iter().skip(first).take(visible).enumerate() {
                let left = x + 35 + j as i32 * span;
                let active = first + j == selected;
                self.device_card(
                    b,
                    &format!("flowNode{i}"),
                    node,
                    (left, y + 35, span - 16, height),
                );
                if active {
                    b.add(
                        "",
                        "nohit",
                        (left, y + 35 + height, span - 16, 3),
                        "",
                        "background:#57e1c2",
                    );
                }
                if j + 1 < visible.min(nodes.len()) {
                    b.text(
                        "title",
                        (left + span - 15, y + 35, 15, height),
                        if yes(&node["nested"]) || yes(&nodes[first + j + 1].1["nested"]) {
                            "|"
                        } else {
                            ">"
                        },
                    );
                }
            }
            let row = y + height + 42;
            b.button(
                &format!("flowEdit{idx}"),
                (x + w - 162, row, 78, 25),
                "Settings",
                false,
            );
            b.button(
                &format!("bypass{idx}"),
                (x + w - 78, row, 78, 25),
                "Bypass",
                yes(&d["bypassed"]),
            );
            if w >= 760 {
                b.add(
                    "flowBands",
                    "nohit",
                    (x + 270, row, w - 438, 24),
                    " ",
                    "color:#94dacf;font-size:12px",
                );
            }
            let title = if yes(&d["instrument"]) && d["format"] != "internal" {
                "Instrument / internals hidden"
            } else if yes(&d["nested"]) {
                "Rack branch"
            } else if yes(&d["postFx"]) {
                "Post FX"
            } else {
                "Main I/O"
            };
            b.text(
                "cap",
                (x, row, (w - 165).min(if w >= 760 { 264 } else { 348 }), 24),
                &format!("{:02} / {:02}     {title}", selected + 1, nodes.len()),
            );
            if h >= 400 {
                let footer = y + h - 72;
                b.text(
                    "cap",
                    (x, footer, w * 34 / 100 - 22, 22),
                    if w < 850 {
                        "WAVEFORM"
                    } else {
                        "WAVEFORM   /   SHARED SCALE"
                    },
                );
                for (i, label) in ["20 Hz", "80", "320", "1.3k", "5k", "20k"]
                    .iter()
                    .enumerate()
                {
                    let pos = x + w * 34 / 100 + 4 + (w * 45 / 100 - 9) * i as i32 / 5;
                    b.add(
                        "",
                        "nohit",
                        (pos - 19, footer, 41, 22),
                        label,
                        "font-size:11px;color:#a9bcd1;justify-content:center",
                    );
                }
                b.text(
                    "cap",
                    (x + w * 79 / 100 + 25, footer, w * 21 / 100 - 25, 22),
                    if w < 850 {
                        "STEREO"
                    } else {
                        "STEREO   /   SIDE + MID"
                    },
                );
            }
            if h >= 245 {
                self.flow_routes(b, x, y + h - 35, w);
            }
        }
        let (l, t, width, height) = self.graph_size();
        let read_y = if dock { y } else { t - 17 };
        let read_x = if dock { l } else { x + w * 49 / 100 };
        b.add(
            "flowReadout",
            "nohit",
            (read_x, read_y, x + w - read_x, 21),
            "Waiting",
            "color:#efc58d;font-size:12px",
        );
        for (i, (name, color)) in [("flowIn", "#85bdff"), ("flowOut", "#69eaca")]
            .iter()
            .enumerate()
        {
            let top = t + i as i32 * (height + if dock { 3 } else { 29 });
            if !dock {
                b.add(
                    name,
                    "nohit",
                    (l, top - 17, width * 49 / 100, 20),
                    "Signal",
                    &format!("color:{color};font-size:12px"),
                );
                if i == 1 {
                    b.add(
                        "",
                        "nohit",
                        (l + width * 49 / 100, top - 17, width * 51 / 100, 20),
                        "Mid spectrum   /   violet = side   /   -90 to 0 dBFS",
                        "color:#c5a5eb;font-size:12px",
                    );
                }
            }
            write!(b.html,"<img class='nohit' src='{name}.png' style='position:absolute;left:{l}px;top:{}px;width:{width}px;height:{height}px;background:#0a1420;border-left:2px solid {color};border-radius:4px'>",top+3).unwrap();
        }
    }
    fn flow_links(&self) -> Vec<(i64, String)> {
        let track = self.track();
        let output = |t: &V| {
            s(&t["flowOutput"])
                .strip_prefix("track:")
                .and_then(|s| s.parse::<i64>().ok())
        };
        let mut targets = vec![];
        if self.flow.upstream {
            for t in rows(&self.model["tracks"]) {
                if output(t) == Some(self.track) {
                    targets.push((id(&t["id"]), "IN".into()));
                }
                if rows(&t["flowSends"])
                    .iter()
                    .any(|send| send["target"] == self.track)
                {
                    targets.push((id(&t["id"]), "SEND".into()));
                }
            }
            let nodes = self.flow_nodes();
            if let Some((_, d)) = nodes.get(self.flow_index(&nodes))
                && let Some(key) = d["sidechain"]["sourceTrackId"].as_i64()
                && key >= 0
            {
                targets.insert(0, (key, "KEY".into()));
            }
        } else {
            if let Some(k) = output(track) {
                targets.push((k, "OUT".into()));
            }
            for send in rows(&track["flowSends"]) {
                targets.push((
                    id(&send["target"]),
                    format!(
                        "{} {}",
                        if yes(&send["pre"]) { "PRE" } else { "SEND" },
                        view::db(n(&send["gain"]))
                    ),
                ));
            }
        }
        targets
    }
    fn flow_routes(&self, b: &mut PageMarkup, x: i32, y: i32, w: i32) {
        let targets = self.flow_links();
        let output = s(&self.track()["flowOutput"]);
        let k = self.track;
        b.button(&format!("route{k}"), (x, y, 72, 29), "Routing", false);
        b.button(
            "flowUpstream",
            (x + 77, y, 89, 29),
            if self.flow.upstream {
                "Inputs"
            } else {
                "Outputs"
            },
            self.flow.upstream,
        );
        let mut start = 172;
        if !self.flow.upstream
            && !output.starts_with("track:")
            && !output.is_empty()
            && (w > 570 || targets.is_empty())
        {
            b.text("cap", (x + start, y, 105, 29), &format!("OUT > {output}"));
            start += 110;
        }
        if self.flow.upstream && targets.is_empty() {
            b.text(
                "cap",
                (x + start, y, w - start, 29),
                "No incoming track routes",
            );
        }
        let paged = targets.len() as i32 * 178 > w - start;
        let space = w - start - if paged { 68 } else { 0 };
        let count = targets.len().min((space / 178).max(1) as usize).max(1);
        let span = (space / count as i32).min(340);
        let pages = targets.len().div_ceil(count).max(1);
        let page = self.flow.route_page % pages;
        if pages > 1 {
            b.button(
                "flowMore",
                (x + w - 66, y, 65, 29),
                &format!("{}/{} >", page + 1, pages),
                false,
            );
        }
        for (j, (target, kind)) in targets.iter().skip(page * count).take(count).enumerate() {
            let t = find(&self.model["tracks"], *target);
            if !t.is_null() {
                let arrow = if self.flow.upstream { "<" } else { ">" };
                let name = s(&t["name"]);
                b.add(
                    &format!("flowBus{}", page * count + j),
                    "item",
                    (x + start + j as i32 * span, y, span - 5, 29),
                    &format!("{kind} {arrow} {name}"),
                    &format!("border-left:3px solid {}", view::tint(t)),
                );
            }
        }
    }
}
