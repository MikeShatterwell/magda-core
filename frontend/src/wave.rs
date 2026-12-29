// SPDX-License-Identifier: GPL-3.0-or-later
use super::*;
use project::Edit;
use view::PageMarkup;

#[derive(Default)]
pub(super) struct Wave {
    pub clip: Option<i64>,
    warp: bool,
    edit: Option<Edit>,
}
const FIELDS: [(&str, &str, f64, f64); 5] = [
    ("gainDb", "Gain dB", -60., 6.),
    ("volumeDb", "Volume dB", -60., 6.),
    ("fadeInSeconds", "Fade in (s)", 0., 600.),
    ("fadeOutSeconds", "Fade out (s)", 0., 600.),
    ("sourceBpm", "Source BPM", 20., 999.),
];
fn next<'a>(value: &str, choices: &[&'a str]) -> &'a str {
    choices[(choices
        .iter()
        .position(|v| *v == value)
        .map_or(0, |i| i + 1))
        % choices.len()]
}
fn number(audio: &V, i: usize) -> f64 {
    n(&audio[if i == 4 { "tempo" } else { FIELDS[i].0 }])
}
impl Workspace {
    fn wave_area(&self) -> (i32, i32, i32, i32) {
        let w = (self.w - 72).min(1330);
        let h = (self.h - 250).clamp(48, 524);
        ((self.w - w) / 2, (self.h - h) / 2 - 36, w, h)
    }
    fn wave_audio(&self) -> &V {
        &find(&self.model["clips"], self.wave.clip.unwrap_or(-1))["audio"]
    }
    pub(super) fn wave_input(&mut self, e: &V) -> V {
        self.rebuild = true;
        let key = s(&e["key"]).to_lowercase();
        if key == "escape" {
            if self.wave.edit.take().is_none() {
                self.wave.clip = None;
            }
        } else if key == "return" {
            return self.wave_action("waveApply", 0);
        } else if let Some(edit) = &mut self.wave.edit {
            if e["kind"] == "paste" {
                edit.insert(s(&e["text"]));
            } else {
                return edit.key(e, &key);
            }
        }
        V::Null
    }
    pub(super) fn wave_action(&mut self, key: &str, i: usize) -> V {
        self.rebuild = true;
        if key == "waveClose" {
            self.wave = Default::default();
            return V::Null;
        }
        if key == "waveApply" {
            if let Some(edit) = self.wave.edit.take() {
                let (field, _, min, max) = FIELDS[edit.index];
                if let Ok(v) = edit.text.trim().parse::<f64>()
                    && (min..=max).contains(&v)
                {
                    self.status.clear();
                    return op(
                        "clips.updateAudio",
                        json!({"clipId":self.wave.clip,(field):v}),
                    );
                }
                self.status = format!("Enter a value between {min} and {max}.");
                self.wave.edit = Some(edit);
            }
            return V::Null;
        }
        let a = self.wave_audio();
        if a.is_null() {
            return V::Null;
        }
        let mut patch = json!({"clipId":self.wave.clip});
        match key {
            "waveField" if i < FIELDS.len() => {
                self.wave.edit = Some(Edit::new(i, number(a, i).to_string()))
            }
            "waveGain" => self.wave.warp = false,
            "waveWarp" => self.wave.warp = true,
            "waveToggle" => {
                return op(
                    "workspace.wave",
                    json!({"clipId":self.wave.clip,"mode":"toggle"}),
                );
            }
            "waveReverse" => patch["reversed"] = json!(!yes(&a["reversed"])),
            "waveLoop" => patch["looping"] = json!(!yes(&a["looping"])),
            "waveSync" => {
                patch["playback"] = json!(if a["playback"] == "beat" {
                    "free"
                } else {
                    "beat"
                })
            }
            "waveStretch" => {
                patch["stretch"] = json!(next(
                    s(&a["stretch"]),
                    &["off", "signalsmith", "soundtouch", "soundtouch_hq"]
                ))
            }
            "waveCross" => patch["autoCrossfade"] = json!(!yes(&a["autoCrossfade"])),
            "waveCurve" => {
                let field = if i == 0 {
                    "fadeInCurve"
                } else {
                    "fadeOutCurve"
                };
                patch[field] = json!(next(
                    s(&a[field]),
                    &["linear", "convex", "concave", "s_curve"]
                ));
            }
            _ => {}
        }
        if patch.as_object().unwrap().len() > 1 {
            op("clips.updateAudio", patch)
        } else {
            V::Null
        }
    }
    pub(super) fn wave_release(&mut self, p: &Press, x: f64, y: f64, k: i64, shift: bool) -> V {
        let (left, top, width, height) = self.wave_area();
        let a = self.wave_audio();
        let start = n(&a["sourceStartSeconds"]);
        let span = n(&a["sourceLengthSeconds"]);
        let warp = self.wave.warp;
        if span <= 0. || (warp && !yes(&a["warped"])) {
            return V::Null;
        }
        let add = p.target == "waveCanvas";
        if add && p.clicks < 2 {
            return V::Null;
        }
        let point = &a[if warp { "markers" } else { "gainEnvelope" }][k as usize];
        let before = n(&point[if warp { "source" } else { "sourceSeconds" }]);
        let pos = start + ((x - left as f64) / width as f64).clamp(0., 1.) * span;
        let gain = (6. - (y - top as f64) * 66. / height as f64).clamp(-60., 6.);
        let mode = if add {
            "add"
        } else if p.alt {
            "remove"
        } else if !warp && (shift || p.clicks >= 2) {
            "curve"
        } else if (p.x - x).hypot(p.y - y) > 2. {
            "move"
        } else {
            return V::Null;
        };
        let target = if warp && add {
            let points = rows(&a["markers"]);
            points
                .windows(2)
                .find_map(|pair| {
                    let (l, r) = (n(&pair[0]["source"]), n(&pair[1]["source"]));
                    if l < pos && pos < r {
                        Some(
                            n(&pair[0]["warp"])
                                + (pos - l) / (r - l) * (n(&pair[1]["warp"]) - n(&pair[0]["warp"])),
                        )
                    } else {
                        None
                    }
                })
                .unwrap_or(pos)
        } else {
            pos
        };
        op(
            "workspace.wave",
            json!({"clipId":self.wave.clip,"mode":mode,"warp":warp,"index":k,"source":if warp&&!add{before}else{pos},"target":target,"before":before,"gain":gain}),
        )
    }
    pub(super) fn draw_wave(&self, b: &mut PageMarkup) {
        b.controls.clear();
        let (x, y, w, h) = self.wave_area();
        let bottom = y + h;
        let clip = find(&self.model["clips"], self.wave.clip.unwrap_or(-1));
        let a = &clip["audio"];
        let warp = self.wave.warp;
        let start = n(&a["sourceStartSeconds"]);
        let span = n(&a["sourceLengthSeconds"]).max(0.00001);
        b.add(
            "waveBackdrop",
            "",
            (0, 0, self.w, self.h),
            "",
            "background:#040911cf",
        );
        b.add(
            "waveBody",
            "sheet",
            (x - 18, y - 76, w + 36, h + 218),
            "",
            "",
        );
        b.text("sheetTitle", (x, y - 70, w - 330, 30), s(&clip["name"]));
        b.button(
            "waveGain",
            (x + w - 315, y - 68, 119, 29),
            "Gain envelope",
            !warp,
        );
        b.button("waveWarp", (x + w - 190, y - 68, 94, 29), "Warp", warp);
        b.button("waveClose", (x + w - 74, y - 68, 74, 29), "Close", false);
        b.text(
            "muted",
            (x, y - 34, w - 110, 28),
            &format!(
                "{start:.3} s    /    {:.3} s     /     {} Hz     /     {}",
                start + span,
                n(&a["source"]["sampleRate"]),
                s(&a["source"]["path"])
            ),
        );
        if warp {
            b.button(
                "waveToggle",
                (x + w - 106, y - 33, 106, 27),
                if yes(&a["warped"]) {
                    "Warp enabled"
                } else {
                    "Enable warp"
                },
                yes(&a["warped"]),
            );
        }
        b.add(
            "waveCanvas",
            "",
            (x, y, w, h),
            "",
            "background:#0b1521;border-radius:5px",
        );
        let peaks = self.clip_peaks.get(id(&clip["id"]));
        for (i, p) in peaks.iter().enumerate() {
            let px = x + i as i32 * w / peaks.len() as i32;
            let height = (f64::from(*p) * (h - 16) as f64 / 255.) as i32;
            b.add(
                "",
                "nohit",
                (
                    px,
                    y + (h - height) / 2,
                    (w / peaks.len() as i32 - 1).max(1),
                    height.max(1),
                ),
                "",
                "background:#487686",
            );
        }
        b.rect("grid", (x, y + h / 2, w, 1));
        for i in 1..8 {
            b.rect("grid", (x + i * w / 8, y, 1, h));
        }
        if peaks.is_empty() {
            b.text(
                "muted",
                (x + 14, y + h / 2 - 28, w - 28, 24),
                "Waveform unavailable",
            );
        }
        let at = |sec: f64| x + ((sec - start) * w as f64 / span).round() as i32;
        if warp {
            let markers = rows(&a["markers"]);
            for (i, m) in markers.iter().enumerate() {
                let src = at(n(&m["source"]));
                let dst = at(n(&m["warp"]));
                if (x..x + w).contains(&src) {
                    b.add("", "nohit", (src, y, 1, h), "", "background:#a6b9d5");
                }
                if i == 0 || i + 1 == markers.len() || !(x..x + w).contains(&dst) {
                    continue;
                }
                b.add(
                    &format!("wavePoint{i}"),
                    "warpHandle",
                    (dst - 5, y, 11, h),
                    "",
                    "",
                );
                b.add("", "nohit", (dst - 1, y, 2, h), "", "background:#ffb17b");
                b.add(
                    "",
                    "nohit",
                    (dst - 5, y, 11, 12),
                    "",
                    "background:#ffb17b;border-radius:2px",
                );
            }
        } else {
            for db in [0, -12, -24, -36, -48] {
                let py = y + (6 - db) * h / 66;
                b.rect("grid", (x, py, w, 1));
                b.text("muted", (x + 6, py - 13, 55, 15), &format!("{db} dB"));
            }
            let mut prev: Option<(i32, i32, bool)> = None;
            for (i, p) in rows(&a["gainEnvelope"]).iter().enumerate() {
                let px = at(n(&p["sourceSeconds"]));
                let py =
                    y + ((6. - n(&p["gainDb"])).clamp(0., 66.) * h as f64 / 66.).round() as i32;
                if let Some((ax, ay, step)) = prev
                    && px > ax
                {
                    let left = ax.max(x);
                    let right = px.min(x + w);
                    if left < right {
                        let slope = if step {
                            0.
                        } else {
                            (py - ay) as f64 / (px - ax) as f64
                        };
                        let sy = ay + ((left - ax) as f64 * slope) as i32;
                        let len = (right - left) as f64;
                        b.add(
                            "",
                            "nohit",
                            (left, sy, len.hypot(slope * len) as i32, 2),
                            "",
                            &format!(
                                "background:#74e8ce;transform-origin:0 0;transform:rotate({}deg)",
                                slope.atan().to_degrees()
                            ),
                        );
                        if step && px <= x + w {
                            b.add(
                                "",
                                "nohit",
                                (px, py.min(ay), 2, (py - ay).abs()),
                                "",
                                "background:#74e8ce",
                            );
                        }
                    }
                }
                prev = Some((px, py, p["curve"] == "step"));
                if (x..=x + w).contains(&px) {
                    b.add(
                        &format!("wavePoint{i}"),
                        "dot",
                        (px - 6, py - 6, 12, 12),
                        "",
                        "border:2px solid #133f3b",
                    );
                }
            }
        }
        let stride = (w + 5) / 5;
        for (i, (key, label, on)) in [
            ("waveSync", "Beat sync", a["playback"] == "beat"),
            ("waveLoop", "Loop", yes(&a["looping"])),
            ("waveReverse", "Reverse", yes(&a["reversed"])),
            ("waveCross", "Crossfade", yes(&a["autoCrossfade"])),
            ("waveStretch", s(&a["stretch"]), a["stretch"] != "off"),
        ]
        .iter()
        .enumerate()
        {
            b.button(
                key,
                (x + i as i32 * stride, bottom + 10, stride - 5, 28),
                label,
                *on,
            );
        }
        for (i, (_, label, _, _)) in FIELDS.iter().enumerate() {
            let left = x + i as i32 * stride;
            b.text("muted", (left + 2, bottom + 39, stride - 5, 20), label);
            if let Some(edit) = &self.wave.edit
                && edit.index == i
            {
                b.text(
                    "entryFocus",
                    (left, bottom + 60, stride - 5, 27),
                    &edit.preview(stride - 16),
                );
            } else {
                b.button(
                    &format!("waveField{i}"),
                    (left, bottom + 60, stride - 5, 27),
                    &format!("{:.2}", number(a, i)),
                    false,
                );
            }
        }
        for (i, label) in ["fadeInCurve", "fadeOutCurve"].iter().enumerate() {
            b.button(
                &format!("waveCurve{i}"),
                (x + (i as i32 + 2) * stride, bottom + 92, stride - 5, 26),
                s(&a[*label]),
                false,
            );
        }
        b.text("muted", (x, bottom + 91, stride * 2 - 10, 28), "Fade shape");
        if self.wave.edit.is_some() {
            b.button(
                "waveApply",
                (x + 4 * stride, bottom + 92, stride - 5, 26),
                "Apply",
                true,
            );
        }
        let hint = if warp {
            "Double-click to add a warp marker. Drag to stretch. Alt + click removes it."
        } else {
            "Double-click to add gain. Drag to edit. Shift + click for a step. Alt + click removes a point."
        };
        b.text(
            "muted",
            (x, bottom + 119, w, 20),
            if self.status.is_empty() {
                hint
            } else {
                &self.status
            },
        );
    }
}
