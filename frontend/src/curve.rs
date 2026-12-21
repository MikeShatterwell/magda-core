// SPDX-License-Identifier: GPL-3.0-or-later
use super::*;
use view::PageMarkup;

#[derive(Default)]
pub(super) struct Curve {
    before: V,
    preset: V,
    points: Vec<V>,
    samples: V,
    selected: usize,
    moving: bool,
    snap: bool,
}

fn point(x: f64, y: f64, t: f64) -> V {
    json!([x, y, t, 0, 0, 0, 0, 0])
}
fn shape(i: usize) -> Vec<V> {
    let lo = point(0., 0., 0.);
    let hi = point(1., 1., 0.);
    match i {
        1 => vec![
            point(0., 0.5, -0.7),
            point(0.25, 1., 0.7),
            point(0.5, 0.5, -0.7),
            point(0.75, 0., 0.7),
            point(1., 0.5, 0.),
        ],
        2 => vec![lo, hi],
        3 => vec![point(0., 1., 0.), point(1., 0., 0.)],
        4 => vec![point(0., 0., 0.8), point(0.5, 0.5, -0.8), hi],
        5 => vec![point(0., 0., 1.2), hi],
        6 => vec![point(0., 0., -1.2), hi],
        _ => vec![lo, point(0.5, 1., 0.), point(1., 0., 0.)],
    }
}
fn bounds(width: i32, height: i32) -> (i32, i32, i32, i32) {
    let w = (width - 100).min(880);
    let h = (height - 222).min(392);
    ((width - w) / 2, (height - h) / 2 - 10, w, h)
}
impl Curve {
    pub fn receive(data: &V) -> Option<Self> {
        let points = rows(&data["before"]);
        let mut curve = Self {
            before: data["before"].clone(),
            preset: data["preset"].clone(),
            samples: data["samples"].clone(),
            ..Default::default()
        };
        curve.points = if points.is_empty() {
            shape(id(&data["preset"]) as usize)
        } else if points.len() >= 2 && points.len() <= 512 {
            points.to_vec()
        } else {
            return None;
        };
        Some(curve)
    }
    fn update(&self, mode: &str) -> V {
        json!({"mode":mode,"before":self.before,"preset":self.preset,"points":self.points})
    }
    fn evaluate(&self, x: f64) -> f64 {
        if let Some(samples) = self.samples.as_array().filter(|r| r.len() == 257) {
            return n(&samples[(x * 256.).round() as usize]);
        }
        let next = self
            .points
            .partition_point(|p| n(&p[0]) <= x)
            .clamp(1, self.points.len() - 1);
        let (a, b) = (&self.points[next - 1], &self.points[next]);
        let t = ((x - n(&a[0])) / (n(&b[0]) - n(&a[0])).max(0.00001)).clamp(0., 1.);
        let z = n(&a[2]);
        let f = if id(&a[3]) == 2 && t < 1. {
            0.
        } else if z > 0. {
            t.powf(1. + 2. * z)
        } else {
            1. - (1. - t).powf(1. - 2. * z)
        };
        n(&a[1]) + (n(&b[1]) - n(&a[1])) * f
    }
    pub fn draw(&self, b: &mut PageMarkup, width: i32, height: i32, status: &str) {
        let (x, y, w, h) = bounds(width, height);
        let r = x + w;
        let bottom = y + h;
        b.add(
            "curveSheet",
            "sheet",
            (x - 24, y - 88, w + 48, h + 196),
            "",
            "",
        );
        b.text("sheetTitle", (x, y - 79, w - 166, 32), "LFO curve");
        b.button("curveCancel", (r - 161, y - 78, 76, 28), "Cancel", false);
        b.button("curveApply", (r - 79, y - 78, 79, 28), "Apply", true);
        for (i, label) in ["Triangle", "Sine", "Rise", "Fall", "S curve", "Exp", "Log"]
            .iter()
            .enumerate()
        {
            let cell = (w + 5) / 7;
            b.button(
                &format!("curvePreset{i}"),
                (x + i as i32 * cell, y - 41, cell - 5, 26),
                label,
                false,
            );
        }
        b.add(
            "curvePlot",
            "",
            (x - 8, y - 8, w + 16, h + 16),
            "",
            "background:#0d141f;border-radius:6px",
        );
        for i in 0..=16 {
            b.rect(
                "grid",
                (x + i * w / 16, y, if i % 4 == 0 { 2 } else { 1 }, h),
            )
        }
        for i in 0..=8 {
            b.rect("grid", (x, y + i * h / 8, w, 1))
        }
        let mut last = 0;
        for i in 0..=256 {
            let value = self.evaluate(i as f64 / 256.).clamp(0., 1.);
            let yy = bottom - (value * h as f64).round() as i32;
            if i == 0 {
                last = yy
            }
            let left = x + i * w / 256;
            let ww = (x + (i + 1) * w / 256 - left).max(1);
            b.add(
                "",
                "nohit",
                (left, yy, ww, bottom - yy),
                "",
                "background:#74e8ce16",
            );
            b.add(
                "",
                "nohit",
                (left, last.min(yy) - 1, ww, (yy - last).abs() + 2),
                "",
                "background:#74e8ce",
            );
            last = yy;
        }
        for (i, p) in self.points.iter().enumerate() {
            let px = x + (n(&p[0]) * w as f64).round() as i32;
            let py = bottom - (n(&p[1]) * h as f64).round() as i32;
            b.add(
                &format!("curveNode{i}"),
                "dot",
                (px - 6, py - 6, 12, 12),
                "",
                if i == self.selected {
                    "background:#ff9e64;border:2px solid white"
                } else {
                    "border:2px solid #0d141f"
                },
            );
        }
        let p = &self.points[self.selected];
        let yy = bottom + 19;
        b.button("curveSnap", (x, yy, 79, 28), "Snap 1/16", self.snap);
        b.button(
            "curveMode",
            (x + 86, yy, 92, 28),
            match id(&p[3]) {
                2 => "Step",
                3 => "Corner",
                1 => "Bezier",
                _ => "Linear",
            },
            false,
        );
        b.button("curveMinus", (x + 186, yy, 32, 28), "-", false);
        b.text(
            "center",
            (x + 222, yy, 92, 28),
            &format!("Bend {:+.1}", n(&p[2])),
        );
        b.button("curvePlus", (x + 316, yy, 32, 28), "+", false);
        b.button("curveMirror", (x + 356, yy, 75, 28), "Invert", false);
        if self.selected > 0 && self.selected + 1 < self.points.len() {
            b.button("curveDelete", (r - 92, yy, 92, 28), "Remove", false);
        }
        b.text(
            "muted",
            (x, bottom + 54, w, 22),
            &format!(
                "Point {} / {}      Phase {:.3}      Level {:.3}",
                self.selected + 1,
                self.points.len(),
                n(&p[0]),
                n(&p[1])
            ),
        );
        b.text(
            "muted",
            (x, bottom + 76, w, 22),
            if status.is_empty() {
                "Double-click to add a point. Drag to reshape. Alt-click removes a point."
            } else {
                status
            },
        );
    }
}
impl Workspace {
    pub(super) fn curve_reply(&mut self, e: &V) -> V {
        let m = &mut self.modulation;
        match s(&e["mode"]) {
            "open" => {
                m.curve = Curve::receive(e);
                m.status.clear();
                if m.curve.is_none() {
                    m.status = "Curve requires 2 to 512 points.".into();
                }
            }
            "preview" => {
                if let Some(c) = &mut m.curve {
                    c.samples = e["samples"].clone();
                }
            }
            "apply" => {
                m.curve = None;
                m.status = "Curve applied".into();
            }
            _ => {}
        }
        self.rebuild = true;
        V::Null
    }
    pub(super) fn curve_action(&mut self, key: &str, i: usize) -> V {
        let m = &mut self.modulation;
        let Some(c) = &mut m.curve else {
            return V::Null;
        };
        let k = c.selected;
        let mut mode = "preview";
        match key {
            "curveCancel" => {
                m.curve = None;
                m.status.clear();
                return V::Null;
            }
            "curveApply" => mode = "apply",
            "curvePreset" if i < 7 => {
                c.points = shape(i);
                c.selected = 0;
            }
            "curveSnap" => {
                c.snap = !c.snap;
                return V::Null;
            }
            "curveDelete" if k > 0 && k + 1 < c.points.len() => {
                c.points.remove(k);
                c.selected -= 1;
            }
            "curveMode" => {
                let v = id(&c.points[k][3]);
                c.points[k][3] = json!(match v {
                    0 => 2,
                    2 => 3,
                    _ => 0,
                });
            }
            "curveMinus" | "curvePlus" => {
                let v = n(&c.points[k][2]) + if key == "curvePlus" { 0.1 } else { -0.1 };
                c.points[k][2] = json!((v * 10.).round().clamp(-30., 30.) / 10.);
            }
            "curveMirror" => {
                for p in &mut c.points {
                    p[1] = json!(1. - n(&p[1]));
                    for j in [5, 7] {
                        p[j] = json!(-n(&p[j]));
                    }
                }
            }
            _ => return V::Null,
        }
        let args = c.update(mode);
        m.curve_request(&self.device, args)
    }
    pub(super) fn curve_input(&mut self, e: &V) -> Option<V> {
        let kind = s(&e["kind"]);
        let (mx, my) = (n(&e["x"]), n(&e["y"]));
        let target = self.target(mx, my);
        let c = self.modulation.curve.as_mut()?;
        if kind == "key" {
            self.rebuild = true;
            return Some(match s(&e["key"]).to_lowercase().as_str() {
                "escape" => self.curve_action("curveCancel", 0),
                "delete" | "backspace" => self.curve_action("curveDelete", 0),
                _ => V::Null,
            });
        }
        if kind == "blur" {
            c.moving = false;
            return None;
        }
        if !matches!(kind, "drag" | "up" | "down") {
            return None;
        }
        let (x, y, w, h) = bounds(self.w, self.h);
        let quant = |f: f64| if c.snap { (f * 16.).round() / 16. } else { f };
        let phase = quant(((mx - x as f64) / w as f64).clamp(0., 1.));
        let value = quant((1. - (my - y as f64) / h as f64).clamp(0., 1.));
        if kind == "down" {
            if yes(&e["right"]) {
                return Some(V::Null);
            }
            if let Some(k) = target
                .strip_prefix("curveNode")
                .and_then(|v| v.parse::<usize>().ok())
            {
                c.selected = k;
                self.rebuild = true;
                if yes(&e["alt"]) {
                    return Some(self.curve_action("curveDelete", 0));
                }
                c.moving = true;
            } else if target == "curvePlot" {
                if id(&e["count"]) >= 2
                    && c.points.len() < 512
                    && c.points.iter().all(|p| (n(&p[0]) - phase).abs() > 0.0001)
                {
                    let k = c.points.partition_point(|p| n(&p[0]) < phase);
                    c.points.insert(k, point(phase, value, 0.));
                    c.samples = V::Null;
                    c.selected = k;
                    c.moving = true;
                    self.rebuild = true;
                }
            } else {
                return None;
            }
            return Some(V::Null);
        }
        if !c.moving {
            return None;
        }
        let k = c.selected;
        self.rebuild = true;
        if kind == "drag" {
            if k > 0 && k + 1 < c.points.len() {
                let lo = n(&c.points[k - 1][0]) + 0.0001;
                let hi = n(&c.points[k + 1][0]) - 0.0001;
                if lo < hi {
                    c.points[k][0] = json!(phase.clamp(lo, hi));
                }
            }
            c.points[k][1] = json!(value);
            c.samples = V::Null;
            return Some(V::Null);
        }
        c.moving = false;
        let args = c.update("preview");
        Some(self.modulation.curve_request(&self.device, args))
    }
}
