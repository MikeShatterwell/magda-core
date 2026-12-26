// SPDX-License-Identifier: GPL-3.0-or-later
use super::*;
use view::PageMarkup;

#[derive(Default)]
pub(super) struct Recorder {
    data: V,
    confirm: bool,
}
impl Recorder {
    pub fn visible(&self) -> bool {
        yes(&self.data["visible"])
    }
    pub fn active(&self) -> bool {
        yes(&self.data["recording"]) || yes(&self.data["processing"])
    }
    pub fn receive(&mut self, data: V) {
        if data["visible"] != self.data["visible"] || data["recording"] != self.data["recording"] {
            self.confirm = false;
        }
        self.data = data;
    }
    pub fn button(&self, b: &mut PageMarkup, area: (i32, i32, i32, i32)) {
        b.add(
            "monoOpen",
            if yes(&self.data["recording"]) {
                "danger"
            } else {
                "lit"
            },
            area,
            if yes(&self.data["recording"]) {
                "Recording"
            } else {
                "Building"
            },
            "",
        );
    }
    pub fn action(&mut self, key: &str) -> V {
        let d = &self.data;
        if key != "monoRecord" {
            self.confirm = false;
        }
        let mode = match key {
            "monoOpen" => "open",
            "monoHide" | "monoOutside" => "hide",
            "monoRecord" if !self.active() => {
                if !self.confirm {
                    self.confirm = true;
                    return V::Null;
                }
                self.confirm = false;
                "record"
            }
            "monoStop" if self.active() => "stop",
            "monoGap" => "gap",
            "monoGate" => "gate",
            "monoPitch" => "pitch",
            "monoPrevious" | "monoNext" => {
                let k = id(&d["selected"]) + if key == "monoNext" { 1 } else { -1 };
                if k < 0 || k >= rows(&d["slices"]).len() as i64 {
                    return V::Null;
                }
                return Self::slice(k as usize);
            }
            "monoListen" => "preview",
            "monoMap" => "mapping",
            "monoRoot" | "monoRootBack" => "root",
            "monoHistory" | "monoBack" => "take",
            "monoRaw" => "raw",
            "monoReveal" => "reveal",
            "monoRebuild" => "rebuild",
            "monoInsert" if yes(&d["insert"]) => "insert",
            _ => return V::Null,
        };
        op(
            "workspace.monolith",
            json!({"mode":mode,"back":matches!(key,"monoBack"|"monoRootBack")}),
        )
    }
    fn slice(k: usize) -> V {
        op("workspace.monolith", json!({"mode":"slice","index":k}))
    }
    pub fn pick(&self, x: f64, width: i32) -> V {
        let w = (width - 72).min(826);
        let p = (x - ((width - w) / 2) as f64) / w as f64;
        if !(0.0..=1.0).contains(&p) {
            return V::Null;
        }
        rows(&self.data["slices"])
            .iter()
            .position(|r| p >= n(&r[0]) && p <= n(&r[1]))
            .map_or(V::Null, Self::slice)
    }
    pub fn draw(&self, b: &mut PageMarkup, width: i32, height: i32) {
        let forge = |b: &mut PageMarkup, name: &str, area, label: &str, on: bool| {
            b.add(name, if on { "forge on" } else { "forge" }, area, label, "");
        };
        b.controls.clear();
        let d = &self.data;
        let w = (width - 72).min(826);
        let h = (height - 48).min(504);
        let x = (width - w) / 2;
        let y = (height - h) / 2;
        let r = x + w;
        let floor = y + h;
        let rec = yes(&d["recording"]);
        let busy = yes(&d["processing"]);
        let slices = rows(&d["slices"]);
        b.add(
            "monoOutside",
            "",
            (0, 0, width, height),
            "",
            "background:#080504dc",
        );
        b.add(
            "monoBody",
            "sheet forgeSheet",
            (x - 16, y - 7, w + 32, h + 14),
            "",
            "",
        );
        b.text("forgeTitle", (x, y + 1, w - 250, 33), "Monolith Recorder");
        forge(
            b,
            "monoHide",
            (r - 82, y + 4, 82, 28),
            if self.active() { "Hide" } else { "Close" },
            false,
        );
        b.add(
            if rec || busy {
                "monoStop"
            } else {
                "monoRecord"
            },
            if rec || busy || self.confirm {
                "danger"
            } else {
                "forge"
            },
            (r - 239, y + 4, 148, 28),
            if rec {
                "Stop and build"
            } else if busy {
                "Cancel build"
            } else if self.confirm {
                "Start recording?"
            } else {
                "Record master"
            },
            "",
        );
        let cell = (w + 6) / 3;
        for (i, (button, label, field)) in [
            ("monoGap", "Split after", "gap"),
            ("monoGate", "Below peak", "gate"),
            ("monoPitch", "Tune to", "pitch"),
        ]
        .iter()
        .enumerate()
        {
            let xx = x + i as i32 * cell;
            b.add(
                if busy { "" } else { button },
                if busy { "stoneNote" } else { "forge" },
                (xx, y + 43, cell - 6, 28),
                &format!("{label}   {}", s(&d[*field])),
                "",
            );
        }
        b.text("forgeLine", (x, y + 76, w, 27), s(&d["status"]));
        let top = y + 111;
        let bottom = floor - 136;
        let height = bottom - top;
        b.add(
            "monoWave",
            "",
            (x, top, w, height),
            "",
            "background:#0b0908;border:1px solid #4a423e",
        );
        let at = |u: f64| x + (u.clamp(0., 1.) * w as f64).round() as i32;
        let current = id(&d["selected"]) as usize;
        if let Some(part) = slices.get(current) {
            let l = at(n(&part[0]));
            b.add(
                "",
                "nohit",
                (l, top, at(n(&part[1])) - l, height),
                "",
                "background:#4a1c0c",
            );
            for (i, p) in rows(&d["peaks"]).iter().enumerate() {
                let len = ((height - 20) as f64 * n(p).clamp(0., 1.)).round().max(2.) as i32;
                let a = i as i32 * w / 256;
                b.add(
                    "",
                    "nohit",
                    (
                        x + a,
                        top + (height - len) / 2,
                        ((i as i32 + 1) * w / 256 - a).max(1),
                        len,
                    ),
                    "",
                    "background:linear-gradient(180deg,#ff7a3c,#ffd9a0,#ff7a3c)",
                );
            }
            let mut last = -1;
            for part in slices {
                let u = at(n(&part[0]));
                if u != last {
                    b.rect("forgeGrid", (u, top, 1, height));
                    last = u
                }
            }
            if d["playhead"].is_number() {
                b.add(
                    "",
                    "nohit",
                    (at(n(&d["playhead"])), top, 2, height),
                    "",
                    "background:#fff0d8",
                );
            }
            let yy = bottom + 6;
            forge(b, "monoPrevious", (x, yy, 32, 28), "<", false);
            b.text(
                "forgeLine",
                (x + 41, yy, 97, 28),
                &format!("{} / {}", current + 1, slices.len()),
            );
            forge(b, "monoNext", (x + 138, yy, 32, 28), ">", false);
            forge(
                b,
                "monoListen",
                (x + 177, yy, 84, 28),
                if yes(&d["playing"]) { "Stop" } else { "Listen" },
                yes(&d["playing"]),
            );
            forge(
                b,
                "monoMap",
                (x + 268, yy, w - 389, 28),
                s(&d["mapping"]),
                false,
            );
            forge(b, "monoRootBack", (r - 115, yy, 24, 28), "<", false);
            forge(
                b,
                "monoRoot",
                (r - 86, yy, 86, 28),
                &format!(
                    "{} {}",
                    if yes(&d["keyMode"]) { "First" } else { "Root" },
                    s(&d["root"])
                ),
                false,
            );
        } else {
            b.text(
                "stoneNote",
                (x + 18, top, w - 36, height),
                if rec {
                    "Recording the stereo master. Hide this panel to keep working."
                } else if busy {
                    "Processing the raw take..."
                } else {
                    "Record up to five minutes. Leave a pause between sounds to create slices."
                },
            );
        }
        b.text("stoneNote", (x, floor - 97, w, 25), s(&d["hint"]));
        if !self.active() && id(&d["takes"]) > 0 {
            forge(b, "monoBack", (x, floor - 69, 33, 28), "<", false);
            forge(
                b,
                "monoHistory",
                (x + 39, floor - 69, w - 241, 28),
                if s(&d["history"]).is_empty() {
                    "Choose a previous take"
                } else {
                    s(&d["history"])
                },
                false,
            );
        }
        if yes(&d["reveal"]) {
            forge(
                b,
                "monoReveal",
                (r - 194, floor - 69, 94, 28),
                "Show WAV",
                false,
            );
        }
        if yes(&d["raw"]) {
            forge(
                b,
                "monoRaw",
                (r - 94, floor - 69, 94, 28),
                "Raw take",
                false,
            );
        }
        if yes(&d["rebuild"]) {
            forge(b, "monoRebuild", (x, floor - 34, 108, 29), "Rebuild", false);
        }
        if yes(&d["insert"]) {
            forge(
                b,
                "monoInsert",
                (r - 188, floor - 34, 188, 29),
                "Add sampler track",
                true,
            );
        }
    }
}
