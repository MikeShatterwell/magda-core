// SPDX-License-Identifier: GPL-3.0-or-later
use super::*;
use view::PageMarkup;
#[derive(Default)]
pub(super) struct Recent {
    pub data: V,
    from: f64,
    to: f64,
    pub status: String,
    pub playing: bool,
}
impl Recent {
    pub fn receive(&mut self, data: V) {
        *self = Self {
            data,
            ..Default::default()
        };
        self.last_pass();
    }
    fn last_pass(&mut self) {
        self.from = n(&self.data["from"]).clamp(0., 1.);
        self.to = n(&self.data["to"]).clamp(0., 1.);
        if !yes(&self.data["available"]) || self.to <= self.from {
            self.from = 0.;
            self.to = 1.;
        }
    }
    fn audio(&self) -> bool {
        let peaks = rows(&self.data["peaks"]);
        peaks.iter().enumerate().any(|(i, p)| {
            n(p) > 0.001
                && ((i + 1) as f64) > self.from * peaks.len() as f64
                && (i as f64) < self.to * peaks.len() as f64
        })
    }
    fn midi(&self) -> bool {
        rows(&self.data["notes"])
            .iter()
            .any(|v| n(&v["from"]) < self.to && n(&v["to"]) > self.from)
    }
    fn request(&self, mode: &str) -> V {
        op(
            "workspace.recent",
            json!({"mode":mode,"serial":self.data["serial"],"from":self.from,"to":self.to}),
        )
    }
}
impl Workspace {
    pub(super) fn recent_area(&self) -> (i32, i32, i32, i32) {
        let w = (self.w - 80).min(1092);
        let h = (self.h - 202).clamp(70, 380);
        ((self.w - w) / 2, (self.h - h) / 2 - 8, w, h)
    }
    pub(super) fn recent_range(&mut self, a: f64, z: f64) -> V {
        let (x, _, w, _) = self.recent_area();
        let pos = |v: f64| ((v - f64::from(x)) / f64::from(w)).clamp(0., 1.);
        if (a - z).abs() > 2. {
            self.recent.from = pos(a.min(z));
            self.recent.to = pos(a.max(z));
            self.recent.status.clear();
            if self.recent.playing {
                return self.recent.request("stop");
            }
        }
        V::Null
    }
    pub(super) fn recent_action(&mut self, key: &str) -> V {
        self.rebuild = true;
        let r = &mut self.recent;
        match key {
            "recentClose" | "recentOutside" => {
                *r = Recent::default();
                return r.request("close");
            }
            "recentOpen" | "recentRefresh" => return r.request("open"),
            "recentAll" => {
                r.from = 0.;
                r.to = 1.;
            }
            "recentPass" => r.last_pass(),
            "recentPlay" if r.playing => return r.request("stop"),
            "recentPlay" if r.audio() => return r.request("play"),
            "recentAudio" if r.audio() => return r.request("audio"),
            "recentMidi" if r.midi() => return r.request("midi"),
            _ => return V::Null,
        }
        r.status.clear();
        if r.playing {
            r.request("stop")
        } else {
            V::Null
        }
    }
    pub(super) fn draw_recent(&self, b: &mut PageMarkup) {
        b.controls.clear();
        let r = &self.recent;
        let (x, y, w, h) = self.recent_area();
        let bottom = y + h;
        let at = |f: f64| x + (f.clamp(0., 1.) * w as f64).round() as i32;
        let seconds = n(&r.data["seconds"]);
        b.add(
            "recentOutside",
            "",
            (0, 0, self.w, self.h),
            "",
            "background:#040911cf",
        );
        b.add(
            "recentBody",
            "sheet",
            (x - 18, y - 77, w + 36, h + 170),
            "",
            "",
        );
        b.text("sheetTitle", (x, y - 69, w - 200, 32), "Recent Capture");
        b.button(
            "recentRefresh",
            (x + w - 180, y - 65, 94, 28),
            "Refresh",
            false,
        );
        b.button("recentClose", (x + w - 80, y - 65, 80, 28), "Close", false);
        b.text("muted",(x,y-35,w,29),&format!("Drag across audio or MIDI to select     /     {:.2} s selected     /     {:.2} s in view",seconds*(r.to-r.from),seconds));
        b.add("recentBand", "", (x, y, w, h), "", "background:#091420");
        let mid = h * 3 / 5;
        let peaks = rows(&r.data["peaks"]);
        for (i, p) in peaks.iter().enumerate() {
            let f = i as f64 / peaks.len() as f64;
            let size = (n(p).clamp(0., 1.) * (mid - 10) as f64) as i32;
            b.add(
                "",
                "nohit",
                (
                    at(f),
                    y + (mid - size) / 2,
                    (w / peaks.len() as i32 - 1).max(1),
                    size.max(1),
                ),
                "",
                if f >= r.from && f < r.to {
                    "background:#74e8ce"
                } else {
                    "background:#497784"
                },
            );
        }
        b.add("", "nohit", (x, y + mid, w, 1), "", "background:#304251");
        let notes = rows(&r.data["notes"]);
        let low = notes.iter().map(|v| id(&v["key"])).min().unwrap_or(0);
        let high = notes.iter().map(|v| id(&v["key"])).max().unwrap_or(127);
        for v in notes {
            let l = at(n(&v["from"]));
            let pitch = (id(&v["key"]) - low) as i32;
            let py = bottom - 9 - (h - mid - 18) * pitch / ((high - low) as i32).max(1);
            b.add(
                "",
                "nohit",
                (l, py, (at(n(&v["to"])) - l).max(2).min(x + w - l), 4),
                "",
                "background:#ffab70;border-radius:2px",
            );
        }
        b.add(
            "",
            "nohit",
            (at(r.from), y, at(r.to) - at(r.from), h),
            "",
            "background:#74e8ce10;border-left:2px solid #74e8ce;border-right:2px solid #74e8ce",
        );
        let mut px = x;
        for (name, label, enabled, width) in [
            ("recentPass", "Just played", yes(&r.data["available"]), 116),
            ("recentAll", "All", true, 62),
            (
                "recentPlay",
                if r.playing { "Stop" } else { "Preview" },
                r.audio() || r.playing,
                96,
            ),
            ("recentAudio", "Keep audio", r.audio(), 118),
            ("recentMidi", "Keep MIDI", r.midi(), 116),
        ] {
            let bounds = (px, bottom + 13, width, 32);
            if enabled {
                b.button(name, bounds, label, name == "recentPlay" && r.playing);
            } else {
                b.text("muted", bounds, label);
            }
            px += width + 8;
        }
        b.text(
            "muted",
            (x, bottom + 51, w, 29),
            if !r.status.is_empty() {
                &r.status
            } else if !yes(&r.data["enabled"]) {
                "Capture buffer unavailable. Check capture settings."
            } else if !r.audio() && !r.midi() {
                "No signal in this selection."
            } else {
                "Keep creates a new track. Refresh updates the captured window."
            },
        );
    }
}
