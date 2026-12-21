// SPDX-License-Identifier: GPL-3.0-or-later
use super::*;
use view::PageMarkup;

#[derive(Default)]
pub(super) struct Gain {
    data: V,
    pub visible: bool,
    target: f64,
    agent: bool,
    offset: usize,
    reason_page: usize,
}
impl Gain {
    fn phase(&self) -> &str {
        s(&self.data["phase"])
    }
    pub fn caption(&self) -> &str {
        match self.phase() {
            "capture" => "Measuring peaks",
            "thinking" => "Agent working",
            "review" => "Review trims",
            _ => "Gain staging",
        }
    }
    pub fn receive(&mut self, data: V) {
        self.visible = yes(&data["visible"]);
        if self.data["version"] != data["version"] || self.data["track"] != data["track"] {
            self.target = n(&data["target"]).clamp(-36., 0.);
            self.agent = yes(&data["ai"]);
            self.offset = 0;
            self.reason_page = 0;
        }
        self.data = data;
    }
    pub fn input(&mut self, e: &V, playing: bool) -> V {
        match s(&e["key"]).to_lowercase().as_str() {
            "escape" => self.action("gainHide", 0, playing),
            "space" => self.action("gainPlay", 0, playing),
            "up" | "cursor up" => self.action("gainPrev", 0, playing),
            "down" | "cursor down" => self.action("gainNext", 0, playing),
            _ if e["kind"] == "wheel" => self.action(
                if n(&e["dy"]) > 0. {
                    "gainPrev"
                } else {
                    "gainNext"
                },
                0,
                playing,
            ),
            _ => V::Null,
        }
    }
    pub fn action(&mut self, key: &str, i: usize, playing: bool) -> V {
        let phase = self.phase();
        let mode = match key {
            "gainHide" | "gainOutside" => "hide",
            "gainPlay" => {
                return op(
                    if playing {
                        "transport.stop"
                    } else {
                        "transport.play"
                    },
                    json!({}),
                );
            }
            "gainStart" if phase == "idle" => "start",
            "gainReview" if phase == "capture" && !self.agent => "review",
            "gainSend" if phase == "capture" && self.agent => "review",
            "gainApply" if phase == "review" => "apply",
            "gainDiscard" => "discard",
            _ => {
                match key {
                    "gainStep" if phase == "idle" => {
                        self.target =
                            (self.target + if i == 0 { -0.5 } else { 0.5 }).clamp(-36., 0.)
                    }
                    "gainSet" if phase == "idle" && i < 4 => {
                        self.target = [-18., -12., -9., -6.][i]
                    }
                    "gainSource" if phase == "idle" => self.agent = i == 1,
                    "gainPrev" => self.offset = self.offset.saturating_sub(1),
                    "gainNext" => {
                        self.offset = (self.offset + 1)
                            .min(rows(&self.data["entries"]).len().saturating_sub(1))
                    }
                    "gainReason" => {
                        self.reason_page += 1;
                        return V::Null;
                    }
                    _ => {}
                }
                self.reason_page = 0;
                return V::Null;
            }
        };
        op(
            "workspace.gain",
            json!({"mode":mode,"version":self.data["version"],"track":self.data["track"],
            "ai":self.agent,"target":self.target,"send":key=="gainSend"}),
        )
    }
    pub fn draw(&self, b: &mut PageMarkup, width: i32, height: i32, playing: bool) {
        b.controls.clear();
        let (w, h) = ((width - 32).min(848), (height - 32).min(468));
        let (x, y) = ((width - w) / 2, (height - h) / 2);
        let (l, r, bt) = (x + 20, x + w - 20, y + h);
        let phase = self.phase();
        let entries = rows(&self.data["entries"]);
        b.add(
            "gainOutside",
            "",
            (0, 0, width, height),
            "",
            "background:#050a13b8",
        );
        b.add("gainSheet", "sheet", (x, y, w, h), "", "");
        b.text("sheetTitle", (l, y + 10, w - 260, 32), "Gain staging");
        b.text("cap", (l, y + 46, w - 230, 23), s(&self.data["name"]));
        b.button(
            "gainPlay",
            (r - 162, y + 15, 80, 29),
            if playing { "Stop" } else { "Play" },
            playing,
        );
        b.button(
            "gainHide",
            (r - 74, y + 15, 74, 29),
            if matches!(phase, "idle" | "busy") {
                "Close"
            } else {
                "Hide"
            },
            false,
        );
        let target = format!("{:.1} dBFS", self.target);
        let mut note = s(&self.data["note"]);
        if matches!(phase, "idle" | "busy") {
            b.text("cap", (l, y + 85, 154, 22), "TARGET PEAK");
            b.text("title", (l + 41, y + 111, 101, 32), &target);
            b.button("gainStep0", (l, y + 111, 32, 32), "-", false);
            b.button("gainStep1", (l + 144, y + 111, 32, 32), "+", false);
            let step = (w - 240) / 4;
            for (i, level) in [-18., -12., -9., -6.].iter().enumerate() {
                b.button(
                    &format!("gainSet{i}"),
                    (l + 205 + i as i32 * step, y + 111, step - 7, 32),
                    &format!("{level} dB"),
                    self.target == *level,
                );
            }
            b.text("cap", (l, y + 165, w - 40, 22), "TRIM METHOD");
            for (i, title) in ["Match target", "Agent proposal"].iter().enumerate() {
                b.button(
                    &format!("gainSource{i}"),
                    (l + i as i32 * (w - 32) / 2, y + 192, (w - 48) / 2, 33),
                    title,
                    self.agent == (i == 1),
                );
            }
            b.text("muted",(l,y+232,w-40,26),if self.agent{"Send measured levels and device settings to your configured agent after capture."}else{"Account for upstream gain changes at each stage of the chain."});
            if phase == "busy" {
                note = "Another gain pass is active.";
            } else if !s(&self.data["name"]).is_empty() {
                b.button(
                    "gainStart",
                    (r - 159, bt - 54, 159, 33),
                    "Measure peaks",
                    true,
                );
            } else {
                note = "Select a mixer channel first.";
            }
            b.text(
                "muted",
                (l, bt - 54, w - 210, 33),
                "Play a loud passage while measuring.",
            );
        } else {
            b.text(
                "cap",
                (l, y + 73, w - 202, 23),
                &format!("{}    /    {target}", self.caption().to_uppercase()),
            );
            b.button("gainPrev", (r - 72, y + 70, 32, 25), "<", false);
            b.button("gainNext", (r - 32, y + 70, 32, 25), ">", false);
            b.text(
                "muted",
                (r - 153, y + 70, 78, 25),
                &format!("{} / {}", self.offset + 1, entries.len()),
            );
            for (i, d) in entries
                .iter()
                .skip(self.offset)
                .take(((h - 210) / 42) as usize)
                .enumerate()
            {
                let top = y + 106 + i as i32 * 42;
                let peak = n(&d["peak"]);
                let meter = w - 405;
                b.rect("row", (l, top, w - 40, 37));
                b.text("title", (l + 9, top, 151, 37), s(&d["name"]));
                b.add(
                    "",
                    "nohit",
                    (l + 167, top + 15, meter, 7),
                    "",
                    "background:#0a121d;border-radius:3px",
                );
                let len = ((peak + 60.).clamp(0., 60.) / 60. * f64::from(meter)) as i32;
                if len > 0 {
                    b.add(
                        "",
                        "nohit",
                        (l + 167, top + 15, len, 7),
                        "",
                        if peak >= 0. {
                            "background:#ff7888"
                        } else {
                            "background:linear-gradient(90deg,#46a9b0,#7bf1ce);border-radius:3px"
                        },
                    );
                }
                b.add(
                    "",
                    "nohit",
                    (
                        l + 167 + ((self.target + 60.) / 60. * f64::from(meter)) as i32,
                        top + 11,
                        2,
                        15,
                    ),
                    "",
                    "background:#ffbf7f",
                );
                b.text(
                    "muted",
                    (r - 188, top, 74, 37),
                    &if peak <= -100. {
                        "Silent".into()
                    } else {
                        format!("{peak:.1} dB")
                    },
                );
                if phase == "review" && d["proposal"].is_number() {
                    b.text(
                        "title",
                        (r - 114, top, 111, 37),
                        &format!("{:.1} → {:.1} dB", n(&d["gain"]), n(&d["proposal"])),
                    );
                }
            }
            b.button("gainDiscard", (l, bt - 54, 127, 33), "Discard", false);
            match phase {
                "capture" if self.agent => {
                    note = "Send device settings and peaks to your agent for review?";
                    b.button(
                        "gainSend",
                        (r - 180, bt - 54, 180, 33),
                        "Send to agent",
                        true,
                    );
                }
                "capture" => {
                    note = "The amber tick marks the target peak. Hide to keep editing.";
                    b.button(
                        "gainReview",
                        (r - 162, bt - 54, 162, 33),
                        "Review trims",
                        true,
                    );
                }
                "review" => {
                    if let Some(row) = entries.get(self.offset)
                        && !s(&row["reason"]).is_empty()
                    {
                        note = s(&row["reason"]);
                    }
                    if note.is_empty() {
                        note = "Review output trims. Apply as one undo step.";
                    }
                    b.button(
                        "gainApply",
                        (r - 162, bt - 54, 162, 33),
                        "Apply trims",
                        true,
                    );
                }
                _ => note = "Waiting for your agent. Discard ignores late replies.",
            }
        }
        let per_page = ((w - 126) / 8).max(1) as usize;
        let pages = note.chars().count().div_ceil(per_page).max(1);
        let page = self.reason_page % pages;
        let text = note
            .chars()
            .skip(page * per_page)
            .take(per_page)
            .collect::<String>();
        b.text("muted", (l, bt - 95, w - 118, 32), &text);
        if pages > 1 {
            b.button(
                "gainReason",
                (r - 74, bt - 93, 74, 28),
                &format!("{}/{} >", page + 1, pages),
                false,
            );
        }
    }
}
