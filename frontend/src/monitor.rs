// SPDX-License-Identifier: GPL-3.0-or-later
use super::*;
use view::PageMarkup;
pub(super) struct Monitor {
    pub mode: usize,
    pub data: V,
    pub hold: bool,
    seconds: usize,
    offset: usize,
    detail: Option<i64>,
    grid: bool,
    range: i32,
    stereo_hold: bool,
    auto: bool,
    trail: usize,
    traces: std::collections::VecDeque<Vec<(f64, f64)>>,
    correlation: V,
    peak_hold: bool,
    peak: Option<f64>,
    true_peak: bool,
}
fn number(v: &V) -> String {
    v.as_f64().map_or("--".into(), |n| format!("{n:.1}"))
}
fn percent(v: &V) -> String {
    v.as_f64()
        .map_or("--".into(), |n| format!("{:.1}%", n * 100.))
}
impl Monitor {
    pub fn new() -> Self {
        Self {
            mode: 0,
            data: V::Null,
            hold: false,
            seconds: 8,
            offset: 0,
            detail: None,
            grid: true,
            range: 90,
            stereo_hold: false,
            auto: false,
            trail: 0,
            traces: Default::default(),
            correlation: V::Null,
            peak_hold: false,
            peak: None,
            true_peak: false,
        }
    }
    pub fn receive(&mut self, data: V) {
        if self.hold {
            return;
        }
        let true_peak = yes(&data["truePeak"]);
        if self.true_peak != true_peak {
            self.peak = None;
            self.true_peak = true_peak;
        }
        if let Some(peak) = data["peak"].as_f64() {
            self.peak = Some(self.peak.unwrap_or(peak).max(peak));
        }
        if self.mode == 0 && !self.stereo_hold {
            self.correlation = data["correlation"].clone();
            let dots = rows(&data["dots"])
                .chunks_exact(2)
                .take(128)
                .map(|p| (n(&p[0]), n(&p[1])))
                .collect();
            self.traces.push_front(dots);
            self.traces.truncate([1, 3, 6][self.trail]);
        }
        self.data = data;
    }
    pub fn request(&self, reset: bool) -> V {
        op(
            "workspace.analysis",
            json!({"mode":self.mode,"hold":self.hold,"seconds":self.seconds,"reset":reset}),
        )
    }
    fn items(&self) -> Vec<(usize, &V)> {
        rows(&self.data["entries"])
            .iter()
            .enumerate()
            .filter(|(_, v)| !yes(&v["child"]) || Some(id(&v["track"])) == self.detail)
            .collect()
    }
    pub fn wheel(&mut self, dy: f64) {
        self.offset = self
            .offset
            .saturating_add_signed(if dy > 0. { -2 } else { 2 })
            .min(self.items().len().saturating_sub(1));
    }
    pub fn action(&mut self, key: &str, k: usize) -> V {
        match key {
            "monitorClose" => return op("workspace.detach", json!({"page":8})),
            "monitorGrid" => {
                self.grid = !self.grid;
                return V::Null;
            }
            "monitorRange" => {
                self.range = match self.range {
                    90 => 120,
                    120 => 60,
                    _ => 90,
                };
                return V::Null;
            }
            "monitorStereo" => {
                self.stereo_hold = !self.stereo_hold;
                return V::Null;
            }
            "monitorScale" => {
                self.auto = !self.auto;
                return V::Null;
            }
            "monitorTrail" => {
                self.trail = (self.trail + 1) % 3;
                self.traces.truncate([1, 3, 6][self.trail]);
                return V::Null;
            }
            "monitorPeak" => {
                self.peak_hold = !self.peak_hold;
                return V::Null;
            }
            "monitorHold" => self.hold = !self.hold,
            "monitorSpan" => {
                self.seconds = if self.seconds == 16 {
                    4
                } else {
                    self.seconds * 2
                };
                self.hold = false;
                self.data = V::Null;
            }
            "monitorReset" => {
                self.peak = None;
                self.traces.clear();
                self.correlation = V::Null;
                self.stereo_hold = false;
                self.hold = false;
                self.data = V::Null;
            }
            "monitorTab" if k < 4 => {
                self.hold = false;
                self.mode = k;
                self.data = V::Null;
                self.offset = 0;
            }
            "monitorTrack" => {
                let track = id(&self.data["entries"][k]["track"]);
                self.detail = (self.detail != Some(track)).then_some(track);
                return V::Null;
            }
            _ => return V::Null,
        }
        self.request(key == "monitorReset")
    }
    pub fn draw(&self, b: &mut PageMarkup, w: i32, h: i32, visuals: &visuals::Visuals) {
        let data = &self.data;
        if self.mode == 3 && visuals.focus {
            if visuals.active() {
                b.add("visualCanvas", "nohit", (0, 0, w, h - 37), "", "");
            } else {
                b.text("title", (20, 30, w - 40, 34), "Waiting for master audio");
            }
            b.text(
                "cap",
                (18, h - 35, w - 145, 30),
                "MASTER    /    ESC TO RETURN",
            );
            b.button(
                "visualFocus",
                (w - 110, h - 34, 97, 29),
                "Show tools",
                false,
            );
            return;
        }
        b.rect("bar transport", (0, 0, w, 55));
        for (i, title) in ["Spectrum", "History", "CPU", "Visuals"].iter().enumerate() {
            let step = if w < 700 { 76 } else { 90 };
            b.add(
                &format!("monitorTab{i}"),
                if self.mode == i { "tab on" } else { "tab" },
                (12 + i as i32 * step, 11, step - 4, 32),
                title,
                "",
            );
        }
        if self.mode == 1 {
            b.button(
                "monitorSpan",
                (w - 317, 11, 70, 32),
                &format!("{} s", self.seconds),
                false,
            );
        }
        if self.mode != 2 {
            b.button("monitorReset", (w - 240, 11, 70, 32), "Reset", false);
        }
        b.button(
            "monitorHold",
            (w - 163, 11, 76, 32),
            if self.hold { "Resume" } else { "Hold" },
            self.hold,
        );
        b.button("monitorClose", (w - 80, 11, 68, 32), "Close", false);
        if self.mode == 3 {
            let span = ((w - 306) / 4).clamp(50, 105);
            for (i, title) in ["Trails", "Halo", "Heatmap", "Phase"].iter().enumerate() {
                b.add(
                    &format!("visualStyle{i}"),
                    if visuals.style == i { "lit" } else { "tab" },
                    (14 + i as i32 * span, 65, span - 4, 31),
                    title,
                    "",
                );
            }
            b.button("visualFocus", (w - 295, 66, 69, 29), "Focus", false);
            b.button(
                "visualWave",
                (w - 219, 66, 112, 29),
                "Stereo trace",
                visuals.scope,
            );
            b.button("visualDim", (w - 101, 66, 85, 29), "Dim", visuals.dim);
            b.rect("sheet", (14, 105, w - 28, h - 158));
            if visuals.active() {
                b.add("visualCanvas", "nohit", (16, 107, w - 32, h - 162), "", "");
            } else {
                b.add(
                    "",
                    "nohit",
                    (30, 105, w - 60, h - 158),
                    "Waiting for master audio",
                    "justify-content:center;color:#aab6c5",
                );
            }
            b.text(
                "muted",
                (24, h - 47, w / 2, 36),
                if self.hold {
                    "HELD     /     Last captured spectrum"
                } else {
                    [
                        "Bass to treble    /    Newest in front",
                        "Bass at top    /    Treble at bottom",
                        "Bass to treble    /    Newest at bottom",
                        "Stereo width    /    Mid vertical, side horizontal",
                    ][visuals.style]
                },
            );
            if visuals.scope {
                b.add(
                    "",
                    "nohit",
                    (w - 226, h - 47, 110, 36),
                    "Left channel",
                    "color:#74e8ce;font-size:12px",
                );
                b.add(
                    "",
                    "nohit",
                    (w - 116, h - 47, 108, 36),
                    "Right channel",
                    "color:#ffaf76;font-size:12px",
                );
            }
            return;
        }
        let cpu = self.mode == 2;
        let health = &data["health"];
        let cards = if cpu {
            [
                ("MAGDA CPU", percent(&data["cpu"])),
                ("CALLBACK LOAD", percent(&health["callbackLoad"])),
                (
                    "XRUNS",
                    health["xrunCount"]
                        .as_u64()
                        .map_or("--".into(), |i| i.to_string()),
                ),
                (
                    "AHEAD MISSES",
                    health["renderAheadMisses"]
                        .as_u64()
                        .map_or("--".into(), |i| i.to_string()),
                ),
            ]
        } else {
            [
                ("LUFS M", number(&data["momentary"])),
                ("LUFS S", number(&data["short"])),
                ("LUFS I", number(&data["integrated"])),
                (
                    if yes(&data["truePeak"]) {
                        "TRUE PEAK"
                    } else {
                        "PEAK"
                    },
                    if self.peak_hold {
                        self.peak.map_or("--".into(), |v| format!("{v:.1}"))
                    } else {
                        number(&data["peak"])
                    },
                ),
            ]
        };
        let cell = (w - 24) / 4;
        for (i, (label, value)) in cards.iter().enumerate() {
            let x = 16 + cell * i as i32;
            b.rect("sheet", (x, 69, cell - 8, 73));
            b.text("cap", (x + 14, 74, cell - 23, 23), label);
            b.add(
                "",
                "nohit",
                (x + 13, 94, cell - 23, 42),
                value,
                if i == 3
                    && !cpu
                    && (if self.peak_hold {
                        self.peak
                    } else {
                        data["peak"].as_f64()
                    })
                    .is_some_and(|n| n >= 0.)
                {
                    "font-size:24px;font-weight:700;color:#ff8293"
                } else {
                    "font-size:24px;font-weight:700;color:#74e8ce"
                },
            );
        }
        if cpu {
            b.text(
                "cap",
                (20, 154, w - 40, 26),
                "CPU SHARE BY TRACK     /     CALLBACK + RENDER AHEAD",
            );
            let items = self.items();
            if items.is_empty() {
                b.text(
                    "muted",
                    (20, 196, w - 40, 27),
                    "Per-track load unavailable on this engine.",
                );
            }
            for (j, (i, v)) in items
                .iter()
                .skip(self.offset.min(items.len().saturating_sub(1)))
                .enumerate()
            {
                let y = 184 + j as i32 * 36;
                if y + 32 > h - 35 {
                    break;
                }
                let name = s(&v["name"]);
                if yes(&v["child"]) {
                    b.text("muted", (54, y, w / 3 - 60, 30), name);
                } else {
                    b.item(
                        &format!("monitorTrack{i}"),
                        (17, y, w / 3 - 24, 30),
                        &format!(
                            "{}  {name}",
                            if self.detail == Some(id(&v["track"])) {
                                "-"
                            } else {
                                "+"
                            }
                        ),
                    );
                }
                let (a, z) = (
                    n(&v["callback"]).clamp(0., 1.),
                    n(&v["ahead"]).clamp(0., 1.),
                );
                let (l, len) = (w / 3 + 8, w - w / 3 - 176);
                b.rect("row", (l, y + 10, len, 10));
                let first = (a * len as f64) as i32;
                b.add(
                    "",
                    "nohit",
                    (l, y + 10, first, 10),
                    "",
                    "background:#74e8ce",
                );
                b.add(
                    "",
                    "nohit",
                    (
                        l + first,
                        y + 10,
                        ((z * len as f64) as i32).min(len - first),
                        10,
                    ),
                    "",
                    "background:#ff9e64",
                );
                b.text(
                    "muted",
                    (w - 150, y, 143, 30),
                    &format!("{}   +   {}", percent(&v["callback"]), percent(&v["ahead"])),
                );
            }
            b.text(
                "muted",
                (18, h - 33, w - 32, 28),
                "Select a track for its devices. Shares are measured across all CPU cores.",
            );
            return;
        }
        let bottom = h - 87;
        let controls = if self.mode == 0 { 6 } else { 3 };
        let stride = ((w - 24) / controls).min(152);
        for (i, (name, label, on)) in [
            ("monitorGrid", "Grid".to_owned(), self.grid),
            ("monitorRange", format!("{} dB", self.range), false),
            ("monitorPeak", "Peak hold".into(), self.peak_hold),
            ("monitorStereo", "Freeze field".into(), self.stereo_hold),
            ("monitorScale", "Auto scale".into(), self.auto),
            (
                "monitorTrail",
                ["No trails", "Short trails", "Long trails"][self.trail].into(),
                self.trail != 0,
            ),
        ]
        .into_iter()
        .take(controls as usize)
        .enumerate()
        {
            b.button(
                name,
                (15 + stride * i as i32, h - 41, stride - 6, 28),
                &label,
                on,
            );
        }
        let range = self.range as f64;
        let top = 183;
        let ph = bottom - top;
        let values = rows(&data["values"]);
        let high = data["high"].as_f64().unwrap_or(20000.);
        let width = if self.mode == 1 {
            w - 72
        } else {
            w * 2 / 3 - 49
        };
        let x = 42;
        b.add("", "nohit", (x, top, width, ph), "", "background:#09121c");
        if self.mode == 1 {
            b.text(
                "cap",
                (x, 149, width, 30),
                "MASTER HISTORY    /    HIGH TO LOW FREQUENCIES",
            );
            let colour = [
                "#0b1724", "#152b44", "#203e61", "#245881", "#217f90", "#23a398", "#5fd6a7",
                "#ffbb71", "#ffe1b5",
            ];
            for (i, v) in values.iter().take(1440).enumerate() {
                let (col, row) = (i as i32 / 24, i as i32 % 24);
                let px = x + col * width / 60;
                let py = top + row * ph / 24;
                let index = ((n(v) + range) * 9. / range).clamp(0., 8.) as usize;
                if index > 0 {
                    b.add(
                        "",
                        "nohit",
                        (
                            px,
                            py,
                            x + (col + 1) * width / 60 - px,
                            top + (row + 1) * ph / 24 - py,
                        ),
                        "",
                        &format!("background:{}", colour[index]),
                    );
                }
            }
            if self.grid {
                for i in 1..4 {
                    b.add(
                        "",
                        "nohit",
                        (x + width * i / 4, top, 1, ph),
                        "",
                        "background:#b7cee333",
                    );
                    b.add(
                        "",
                        "nohit",
                        (x, top + ph * i / 4, width, 1),
                        "",
                        "background:#b7cee333",
                    );
                }
            }
            for (i, label) in [
                format!("{:.0}k", high / 1000.),
                format!("{:.0}", (high * 20.).sqrt()),
                "20".into(),
            ]
            .iter()
            .enumerate()
            {
                b.text("muted", (6, top + (ph - 20) * i as i32 / 2, 36, 20), label);
            }
            b.text(
                "muted",
                (x, bottom + 8, width, 28),
                &format!(
                    "Last {} seconds     /     20 Hz to {:.0} Hz",
                    self.seconds, high
                ),
            );
        } else {
            b.text("cap", (x, 149, width, 30), "MASTER SPECTRUM    /    dBFS");
            for i in 0..=6 {
                let y = top + i * ph / 6;
                b.text(
                    "muted",
                    (7, y - 9, 33, 18),
                    &format!("{}", -self.range * i / 6),
                );
                if self.grid {
                    b.rect("grid", (x, y, width, 1));
                }
            }
            for (i, v) in values.iter().take(96).enumerate() {
                let height = (((n(v) + range) / range).clamp(0., 1.) * ph as f64) as i32;
                let px = x + i as i32 * width / 96;
                let size = (x + (i as i32 + 1) * width / 96 - px - 1).max(1);
                b.add(
                    "",
                    "nohit",
                    (px, bottom - height, size, height),
                    "",
                    "background:#49b7a5",
                );
                if height > 2 {
                    b.add(
                        "",
                        "nohit",
                        (px, bottom - height, size, 2),
                        "",
                        "background:#a1f7dd",
                    );
                }
            }
            for hz in [20_f64, 100., 500., 2000., 10000.] {
                if hz <= high {
                    b.text(
                        "muted",
                        (
                            x + ((hz / 20.).ln() / (high / 20.).ln() * width as f64) as i32,
                            bottom + 7,
                            56,
                            22,
                        ),
                        &format!("{hz:.0}"),
                    );
                }
            }
            let size = (w - x - width - 38).min(ph - 42);
            let cx = x + width + 20 + size / 2;
            let cy = top + size / 2;
            b.text("cap", (cx - size / 2, 149, size, 30), "STEREO");
            b.add(
                "",
                "nohit",
                (cx - size / 2, top, size, size),
                "",
                "background:#09121c;border:1px solid #304152;border-radius:50%",
            );
            b.rect("grid", (cx, top, 1, size));
            b.rect("grid", (cx - size / 2, cy, size, 1));
            let radius = if self.auto {
                self.traces
                    .iter()
                    .flatten()
                    .map(|(a, b)| a.hypot(*b))
                    .fold(0.05, f64::max)
            } else {
                2.0
            };
            for (age, line) in self.traces.iter().enumerate().rev() {
                for &(a, beta) in line {
                    let scale = (size as f64 - 6.) * 0.5 / radius.max(a.hypot(beta));
                    b.add(
                        "",
                        "nohit",
                        (
                            cx + (a * scale) as i32 - 1,
                            cy - (beta * scale) as i32 - 1,
                            3,
                            3,
                        ),
                        "",
                        if age == 0 {
                            "background:#ffae7aba"
                        } else if age < 3 {
                            "background:#ffae7a52"
                        } else {
                            "background:#ffae7a24"
                        },
                    );
                }
            }
            b.text(
                "title",
                (cx - size / 2, top + size + 6, size, 28),
                &format!("Corr   {}", number(&self.correlation)),
            );
        }
        if values.is_empty() {
            b.text(
                "muted",
                (x + 18, top + 20, width - 32, 28),
                "Waiting for master audio",
            );
        }
    }
}
