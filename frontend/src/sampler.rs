// SPDX-License-Identifier: GPL-3.0-or-later
use super::*;
use view::PageMarkup;

const FIELDS: [(&str, &str); 7] = [
    ("root", "Root"),
    ("low", "Low key"),
    ("high", "High key"),
    ("soft", "Min vel"),
    ("hard", "Max vel"),
    ("tune", "Cents"),
    ("gain", "Gain dB"),
];

#[derive(Default)]
pub(super) struct Map {
    pub open: bool,
    pub index: usize,
    pub remove: bool,
    pub preview: Option<(usize, V)>,
    field: usize,
}
pub(super) fn note(i: i64) -> String {
    format!(
        "{}{}",
        [
            "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"
        ][i.clamp(0, 127) as usize % 12],
        i / 12 - 2
    )
}
fn bounds(z: &V, w: i32, h: i32) -> (i32, i32, i32, i32) {
    let x = |k| (k * w + 64) / 128;
    let y = |v| ((127 - v) * h + 63) / 127;
    let (l, r, t, b) = (
        x(id(&z["low"]) as i32),
        x(id(&z["high"]) as i32 + 1),
        y(id(&z["hard"]) as i32),
        y(id(&z["soft"]) as i32 - 1),
    );
    (14 + l, 185 + t, (r - l).max(1), (b - t).max(1))
}
impl Workspace {
    fn zone_area(&self) -> (i32, i32) {
        (self.w - 28, (self.h - 321).max(34))
    }
    fn map_rows(&self) -> &[V] {
        rows(&self.model["devices"])
            .iter()
            .find(|d| d["devicePath"] == self.device)
            .map_or(&[], |d| rows(&d["sampleMap"]))
    }
    fn map_request(&self, mode: &str) -> V {
        op(
            "workspace.zones",
            json!({"mode":mode,"devicePath":self.device,"index":self.rack.panel.map.index}),
        )
    }
    pub(super) fn zone_drag(&self, p: &Press, i: usize, x: f64, y: f64) -> Option<V> {
        let mut z = self.map_rows().get(i)?.clone();
        let (w, h) = self.zone_area();
        let (left, top, width, height) = bounds(&z, w, h);
        let dx = ((x - p.x) * 128. / w as f64).round() as i64;
        let dy = ((p.y - y) * 127. / h as f64).round() as i64;
        let (lo, hi, min, max) = (
            id(&z["low"]),
            id(&z["high"]),
            id(&z["soft"]),
            id(&z["hard"]),
        );
        let (u, v) = (p.x - left as f64, p.y - top as f64);
        let ex = (width as f64 * 0.22).min(7.);
        let ey = (height as f64 * 0.22).min(7.);
        if u < ex {
            z["low"] = json!((lo + dx).clamp(0, hi));
        } else if u > width as f64 - ex {
            z["high"] = json!((hi + dx).clamp(lo, 127));
        } else if v < ey {
            z["hard"] = json!((max + dy).clamp(min, 127));
        } else if v > height as f64 - ey {
            z["soft"] = json!((min + dy).clamp(1, max));
        } else {
            let dx = dx.clamp(-lo, 127 - hi);
            let dy = dy.clamp(1 - min, 127 - max);
            z["low"] = json!(lo + dx);
            z["high"] = json!(hi + dx);
            z["root"] = json!((id(&z["root"]) + dx).clamp(0, 127));
            z["soft"] = json!(min + dy);
            z["hard"] = json!(max + dy);
        }
        Some(z)
    }
    pub(super) fn zone_move(&mut self, p: &Press, i: usize, x: f64, y: f64) -> V {
        self.rack.panel.map.preview = None;
        self.rack.panel.map.remove = false;
        self.rack.panel.map.index = i;
        if let Some(z) = self.zone_drag(p, i, x, y)
            && z != self.map_rows()[i]
        {
            let mut command = self.map_request("edit");
            command["args"]["value"] = z;
            return command;
        }
        V::Null
    }
    pub(super) fn zone_file(&self, e: &V) -> V {
        let (w, h) = self.zone_area();
        let (x, y) = (n(&e["x"]) as i32 - 14, n(&e["y"]) as i32 - 185);
        if !(0..w).contains(&x) {
            return V::Null;
        }
        let mut out = if (0..h + 22).contains(&y) {
            let mut cmd = self.map_request("add");
            cmd["args"]["key"] = json!(x * 128 / w);
            cmd
        } else if self.target(n(&e["x"]), n(&e["y"])) == "zoneSource" && !self.map_rows().is_empty()
        {
            self.map_request("replace")
        } else {
            return V::Null;
        };
        out["args"]["path"] = e["path"].clone();
        out
    }
    pub(super) fn zone_submit(&self, q: &str) -> V {
        let m = &self.rack.panel.map;
        let Some(mut z) = self.map_rows().get(m.index).cloned() else {
            return V::Null;
        };
        let Ok(value) = q.parse::<f64>() else {
            return V::Null;
        };
        let field = FIELDS[m.field].0;
        let (a, b) = match field {
            "low" => (0., n(&z["high"])),
            "high" => (n(&z["low"]), 127.),
            "soft" => (1., n(&z["hard"])),
            "hard" => (n(&z["soft"]), 127.),
            "gain" => (-48., 12.),
            "tune" => (-1200., 1200.),
            _ => (0., 127.),
        };
        if !(a..=b).contains(&value) || (m.field < 5 && value.fract() != 0.) {
            return V::Null;
        }
        z[field] = if m.field < 5 {
            json!(value as i64)
        } else {
            json!(value)
        };
        let mut cmd = self.map_request("edit");
        cmd["args"]["value"] = z;
        cmd
    }
    pub(super) fn zone_action(&mut self, what: &str, k: usize) -> V {
        let count = self.map_rows().len();
        let m = &mut self.rack.panel.map;
        let confirmed = m.remove;
        m.remove = false;
        match what {
            "zoneOpen" => {
                m.open = true;
                return self.map_request("open");
            }
            "zoneClose" => {
                *m = Map::default();
                return self.map_request("close");
            }
            "zoneSource" if m.index < count => return self.library_action("zoneSource", 0),
            "zoneBlank" => {
                m.index = count;
                return self.map_request("blank");
            }
            "zonePrev" if count > 0 => m.index = (m.index + count - 1) % count,
            "zoneNext" if count > 0 => m.index = (m.index + 1) % count,
            "zoneField" if k < 7 && m.index < count => {
                m.field = k;
                self.query.clear();
                self.editing = Some("Sample zone value".into());
            }
            "zoneRemove" if m.index < count => {
                if confirmed {
                    return self.map_request("remove");
                }
                m.remove = true;
            }
            "zoneLoop" | "zoneRobin" if m.index < count => {
                let i = m.index;
                let mut z = self.map_rows()[i].clone();
                let key = if what == "zoneLoop" { "loop" } else { "rr" };
                z[key] = json!(!yes(&z[key]));
                let mut cmd = self.map_request("edit");
                cmd["args"]["value"] = z;
                return cmd;
            }
            _ => {}
        }
        V::Null
    }
    pub(super) fn draw_zones(&self, b: &mut PageMarkup) {
        let m = &self.rack.panel.map;
        let zones = self.map_rows();
        let i = m
            .preview
            .as_ref()
            .map_or(m.index, |p| p.0)
            .min(zones.len().saturating_sub(1));
        let (w, h) = self.zone_area();
        let r = self.w - 14;
        b.button("zoneClose", (14, 145, 96, 29), "Controls", false);
        b.button("zonePrev", (118, 145, 34, 29), "<", false);
        b.text(
            "title",
            (157, 145, 86, 29),
            &format!(
                "{} / {}",
                if zones.is_empty() { 0 } else { i + 1 },
                zones.len()
            ),
        );
        b.button("zoneNext", (244, 145, 34, 29), ">", false);
        b.button("zoneBlank", (r - 100, 145, 100, 29), "+ Zone", false);
        b.text(
            "muted",
            (290, 145, r - 398, 29),
            "Drop a sample on a key to add a zone",
        );
        b.rect("odd", (14, 185, w, h));
        for k in 0..128 {
            let x = 14 + (k * w + 64) / 128;
            let next = 14 + ((k + 1) * w + 64) / 128;
            let dark = matches!(k % 12, 1 | 3 | 6 | 8 | 10);
            b.add(
                "",
                "nohit",
                (x, 185 + h, next - x - 1, if dark { 13 } else { 21 }),
                "",
                if dark {
                    "background:#405169"
                } else {
                    "background:#bfd0dd"
                },
            );
            if k % 12 == 0 {
                b.rect("grid", (x, 185, 1, h));
                b.text("tick", (x, 184 + h - 19, 45, 18), &note(k as i64));
            }
        }
        for v in 1..4 {
            b.rect("grid", (14, 185 + h * v / 4, w, 1));
        }
        for j in (0..zones.len())
            .filter(|j| *j != i)
            .chain((!zones.is_empty()).then_some(i))
        {
            let z = if let Some((idx, ref z)) = m.preview
                && idx == j
            {
                z
            } else {
                &zones[j]
            };
            let (x, y, width, height) = bounds(z, w, h);
            b.add(
                &format!("zoneBox{j}"),
                if i == j { "mapzone active" } else { "mapzone" },
                (x, y, width, height),
                "",
                "",
            );
            if width > 56 && height > 22 {
                b.text(
                    "title",
                    (x + 6, y + 2, width - 10, 20),
                    &format!("{}   {}", note(id(&z["root"])), s(&z["file"])),
                );
            }
            if i == j {
                let cx = 14 + ((id(&z["root"]) as i32 * 2 + 1) * w) / 256;
                b.add(
                    "",
                    "nohit",
                    (cx - 2, 185 + h, 4, 21),
                    "",
                    "background:#ff9e64",
                );
            }
        }
        let y = 185 + h + 27;
        let Some(z) = m.preview.as_ref().map(|p| &p.1).or_else(|| zones.get(i)) else {
            b.text(
                "muted",
                (14, y, w, 32),
                "No zones yet. Drop audio on the map, or create an empty zone.",
            );
            return;
        };
        b.item(
            "zoneSource",
            (14, y, w - 313, 28),
            if s(&z["file"]).is_empty() {
                "Drop sample here"
            } else {
                s(&z["file"])
            },
        );
        b.button(
            "zoneRobin",
            (r - 306, y, 107, 28),
            "Round robin",
            yes(&z["rr"]),
        );
        b.button("zoneLoop", (r - 192, y, 72, 28), "Loop", yes(&z["loop"]));
        b.button(
            "zoneRemove",
            (r - 113, y, 113, 28),
            if m.remove { "Confirm delete" } else { "Remove" },
            m.remove,
        );
        for (j, (key, label)) in FIELDS.iter().enumerate() {
            let x = 14 + j as i32 * w / 7;
            let width = w / 7 - 4;
            b.text("muted", (x, y + 30, width, 18), label);
            let value = if j < 3 {
                format!("{}  {}", note(id(&z[*key])), id(&z[*key]))
            } else if j > 4 {
                format!("{:.1}", n(&z[*key]))
            } else {
                id(&z[*key]).to_string()
            };
            b.button(
                &format!("zoneField{j}"),
                (x, y + 48, width, 26),
                &value,
                false,
            );
        }
    }
}
