// SPDX-License-Identifier: GPL-3.0-or-later
//! Compact Ruin device cards. Plots encode control settings, never estimated audio levels.
use super::*;
use std::{fmt::Write, sync::Arc};
use view::PageMarkup;

pub(super) fn reading(p: &V) -> String {
    if !s(&p["displayValue"]).is_empty() {
        return s(&p["displayValue"]).into();
    }
    let value = n(&p["currentValue"]);
    if p["scale"] == "boolean" || !rows(&p["choices"]).is_empty() {
        return instrument::display(p, value, false);
    }
    let unit = s(&p["unit"]);
    let name = s(&p["name"]);
    if unit.eq_ignore_ascii_case("Hz") && value.abs() >= 1000. {
        return format!("{:.2} kHz", value / 1000.);
    }
    if name == "Ratio" && unit.is_empty() {
        return format!("{value:.1}:1");
    }
    if (yes(&p["fraction"]) || (p["minValue"] == 0 && p["maxValue"] == 1))
        && (unit == "%"
            || (unit.is_empty()
                && matches!(name, "Mix" | "Amount" | "Depth" | "Feedback" | "Dry/Wet")))
    {
        return format!("{:.0}%", value * 100.);
    }
    let number = if value.fract().abs() < 0.0001 || value.abs() >= 100. {
        format!("{value:.0}")
    } else if value.abs() < 1. {
        format!("{value:.2}")
    } else {
        format!("{value:.1}")
    };
    format!("{number} {unit}").trim().into()
}

fn caption(p: &V) -> String {
    format!("{}  {}", short(p), reading(p))
}
fn short(p: &V) -> String {
    let name = s(&p["name"]);
    let short = match name {
        "Threshold" => "Thresh",
        "Frequency" => "Freq",
        _ => name,
    };
    short
        .strip_prefix("Band ")
        .map(|v| format!("B{v}"))
        .unwrap_or_else(|| short.into())
}

fn accent(d: &V) -> [u8; 3] {
    if yes(&d["bypassed"]) {
        return [127, 141, 159];
    }
    if yes(&d["instrument"]) {
        return [192, 157, 255];
    }
    match s(&d["processor"]) {
        "magda_eq" | "magda_dyneq" | "magda_unmask" | "magda_deharsh" => [106, 205, 255],
        "magda_compressor" | "magda_limiter" | "magda_transient" => [255, 191, 116],
        "magda_saturator" | "magda_clipper" | "magda_mb_dist" => [255, 139, 137],
        _ => [102, 229, 199],
    }
}

pub(super) fn ink(d: &V) -> String {
    let [r, g, b] = accent(d);
    format!("#{r:02x}{g:02x}{b:02x}")
}

// One non-interactive image per card keeps graph detail out of layout and hit testing.
pub(super) struct Plot {
    pub(super) w: i32,
    pub(super) h: i32,
    pub(super) ink: [u8; 3],
    pub(super) pixels: Vec<u8>,
}
impl Plot {
    pub(super) fn dot(&mut self, x: i32, y: i32, strength: f32) {
        if x < 0 || y < 0 || x >= self.w || y >= self.h {
            return;
        }
        let ix = ((y * self.w + x) * 4) as usize;
        let pixel = &mut self.pixels[ix..ix + 4];
        pixel[..3].copy_from_slice(&self.ink);
        pixel[3] = pixel[3].max((strength * 255.) as u8);
    }
    pub(super) fn line(&mut self, a: (i32, i32), b: (i32, i32), alpha: f32) {
        let (dx, dy) = (b.0 - a.0, b.1 - a.1);
        let steps = dx.abs().max(dy.abs()).max(1);
        for i in 0..=steps {
            let t = i as f32 / steps as f32;
            let x = a.0 as f32 + t * dx as f32;
            let y = a.1 as f32 + t * dy as f32;
            for xx in [x.floor() as i32, x.ceil() as i32] {
                for yy in [y.floor() as i32, y.ceil() as i32] {
                    self.dot(
                        xx,
                        yy,
                        alpha * (1. - (xx as f32 - x).abs()) * (1. - (yy as f32 - y).abs()),
                    );
                }
            }
        }
    }
    fn draw(&mut self, d: &V, settings: &[&V]) {
        let (w, h) = (self.w - 4, self.h - 4);
        let level = |v: f64| h - (v.clamp(0., 1.) * (h - 3) as f64).round() as i32;
        for i in 1..4 {
            self.line((3, h * i / 4), (w, h * i / 4), 0.10);
            self.line((w * i / 4, 3), (w * i / 4, h), 0.09);
        }
        let get = |key: &str| {
            settings
                .iter()
                .find(|p| p["name"] == key)
                .map(|p| n(&p["currentValue"]))
        };
        if !rows(&d["bands"]).is_empty() {
            self.line((3, level(0.5)), (w, level(0.5)), 0.48);
            if let Some(curve) = eq::response(rows(&d["bands"]), w - 2) {
                let at = |i: usize| (3 + i as i32, level(0.5 + curve[i] / 36.));
                for i in 1..curve.len() {
                    self.line(at(i - 1), at(i), 1.);
                }
                return self.cross(d);
            }
            for band in rows(&d["bands"]) {
                let pos = (n(&band["hz"]) / 20.).log10() / 3.;
                let x = 3 + ((w - 3) as f64 * pos.clamp(0., 1.)) as i32;
                let y = level(0.5 + n(&band["db"]) / 36.);
                self.line((x, level(0.5)), (x, y), 0.8);
                for dx in -2i32..=2 {
                    for dy in -2i32..=2 {
                        if dx * dx + dy * dy <= 4 {
                            self.dot(x + dx, y + dy, 1.);
                        }
                    }
                }
            }
        } else if d["processor"] == "magda_compressor"
            && let (Some(threshold), Some(ratio)) = (get("Threshold"), get("Ratio"))
            && ratio >= 1.
        {
            // Static hard-knee guide, before makeup gain.
            let knee = (1. + threshold / 72.).clamp(0., 1.);
            let pivot = (3 + (knee * (w - 3) as f64).round() as i32, level(knee));
            self.line((3, h), (w, 3), 0.3);
            self.line((3, h), pivot, 1.);
            self.line(pivot, (w, level(knee + (1. - knee) / ratio)), 1.);
            self.line((pivot.0, h), pivot, 0.5);
        } else if !settings.is_empty() {
            let count = settings.len() as i32;
            let step = (h - 2) / count;
            for (i, p) in settings.iter().enumerate() {
                let y = 3 + step / 2 + i as i32 * step;
                let x =
                    3 + (n(&p["normalizedValue"]).clamp(0., 1.) * (w - 3) as f64).round() as i32;
                self.line((3, y), (w, y), 0.21);
                self.line((3, y), (x, y), 0.88);
                self.line((x, y - 1), (x, y + 1), 1.);
            }
        } else if yes(&d["instrument"]) {
            for i in 0..7 {
                let x = 3 + (w - 2) * i / 7;
                let next = 3 + (w - 2) * (i + 1) / 7;
                for xx in x..next - 1 {
                    self.line(
                        (xx, if i == 0 || i == 3 { 3 } else { h / 2 }),
                        (xx, h),
                        0.88,
                    );
                }
            }
        } else {
            // Slot trim, with unity at the middle.
            let x = 3 + ((n(&d["gainDb"]) / 48. + 0.5).clamp(0., 1.) * (w - 3) as f64) as i32;
            self.line((3, h / 2), (w, h / 2), 0.6);
            self.line((x, 3), (x, h), 1.);
        }
        self.cross(d);
    }
    fn cross(&mut self, d: &V) {
        if yes(&d["bypassed"]) {
            self.line((2, self.h - 4), (self.w - 4, 2), 1.);
        }
    }
    fn attach(b: &mut PageMarkup, d: &V, settings: &[&V], (x, y, w, h): (i32, i32, i32, i32)) {
        let mut plot = Self {
            w,
            h,
            ink: accent(d),
            pixels: vec![0; (w * h * 4) as usize],
        };
        plot.draw(d, settings);
        let index = b.previews.len();
        if let Ok(img) = ruin::image::Image::from_rgba8(w as u32, h as u32, plot.pixels) {
            b.previews.push(Arc::new(img));
            write!(b.html,"<img class='nohit' src='clip{index}.png' style='position:absolute;left:{x}px;top:{y}px;width:{w}px;height:{h}px;background:#0b1623;border-radius:4px'>").unwrap();
        }
    }
}

impl Workspace {
    /// A dock module: power, name and remove on top, then what it looks like and reads.
    pub(super) fn device_module(
        &self,
        b: &mut PageMarkup,
        i: usize,
        (x, y, w, h): (i32, i32, i32, i32),
    ) {
        let d = &self.model["devices"][i];
        let name = s(&d["name"]);
        self.slot_base(b, i, "_dock", (x, y, w, h), 28);
        self.slot_power(b, i, "_dock", x + 4, y + 2);
        self.slot_key_button(
            b,
            &format!("slotDrop{i}_dock"),
            "slotKey remove",
            (x + w - 25, y + 3, 22, 22),
            "\u{d7}",
            &format!("Remove {name}"),
        );
        let summary: Vec<_> = rows(&d["summary"]).iter().take(4).collect();
        let mut lines: Vec<_> = summary.iter().map(|p| (short(p), reading(p))).collect();
        if lines.is_empty() {
            let kind = if yes(&d["instrument"]) {
                "Instrument"
            } else {
                "Effect"
            };
            let preset = s(&d["preset"]);
            lines.push((
                if preset.is_empty() { kind } else { preset }.into(),
                "".into(),
            ));
        }
        if yes(&d["sidechain"]["enabled"]) {
            lines.insert(0, ("Sidechain".into(), "On".into()));
        }
        let count = ((h - 78) / 16).clamp(0, lines.len().min(3) as i32);
        let plot = (x + 9, y + 30, w - 17, h - 37 - count * 16);
        if plot.3 >= 18 {
            self.device_picture(b, i, &summary, plot);
        }
        for (j, (name, value)) in lines.iter().take(count as usize).enumerate() {
            let y = plot.1 + plot.3 + 3 + j as i32 * 16;
            let half = if value.is_empty() { 0 } else { (w - 17) / 2 };
            b.text("nohit moduleName", (x + 10, y, w - 19 - half, 16), name);
            b.text("nohit reading", (x + w - 9 - half, y, half, 16), value);
        }
        let open = format!("open{i}_dock");
        let place = (x + w - 36, plot.1 + plot.3 - 26, 25, 23);
        b.icon(
            &open,
            "control",
            place,
            (icons::OPEN, 14, "soft"),
            &format!("Open {name}"),
        );
    }
    /// The plug-in's own window when one was captured, else its settings drawn.
    fn device_picture(
        &self,
        b: &mut PageMarkup,
        i: usize,
        settings: &[&V],
        (x, y, w, h): (i32, i32, i32, i32),
    ) {
        let d = &self.model["devices"][i];
        if s(&d["picture"]).is_empty() {
            return Plot::attach(b, d, settings, (x, y, w, h));
        }
        b.framed.push(i);
        if !self.slots.pictures.has(i) {
            return Plot::attach(b, d, settings, (x, y, w, h));
        }
        let dim = if yes(&d["bypassed"]) { 0.35 } else { 1. };
        let y = y + b.offset();
        write!(b.html,"<img class='nohit' src='chain{i}.png' style='position:absolute;left:{x}px;top:{y}px;width:{w}px;height:{h}px;object-fit:cover;background:#0b1623;border-radius:4px;opacity:{dim}'>").unwrap();
    }
    pub(super) fn device_card(
        &self,
        b: &mut PageMarkup,
        key: &str,
        d: &V,
        (x, y, w, h): (i32, i32, i32, i32),
    ) {
        let selected =
            self.page == Devices && self.device.is_object() && self.device == d["devicePath"];
        let bypass = yes(&d["bypassed"]);
        let ink = ink(d);
        let summary = rows(&d["summary"]);
        let settings: Vec<_> = if summary.is_empty() && selected {
            rows(&self.params)
                .iter()
                .filter(|p| p["name"] != "Bypass")
                .take(4)
                .collect()
        } else {
            summary.iter().take(4).collect()
        };
        let tiny = h <= 30;
        let plot = if tiny {
            26
        } else if w >= 280 {
            78
        } else {
            48
        };
        let name = s(&d["name"]);
        let bg = if selected {
            "#283e4d"
        } else if bypass {
            "#19222f"
        } else {
            "#1d2b3e"
        };
        let fg = if bypass { "#96a2b2" } else { "#e6edf8" };
        let pad = plot + if tiny { 8 } else { 16 };
        b.add(key,"item",(x,y,w,h),name,&format!("background:{bg};border-left:3px solid {ink};padding:0 4px 0 {pad}px;color:{fg};font-size:{}px;{}",if tiny {11}else{13},if tiny {""}else{"align-items:flex-start;padding-top:5px;font-weight:650"}));
        let inset = if tiny { 3 } else { 6 };
        let area = (x + inset + 2, y + inset, plot, h - 2 * inset);
        // Racks and pads list their own devices, which have no captures here.
        match rows(&self.model["devices"])
            .iter()
            .position(|v| std::ptr::eq(v, d))
        {
            Some(i) if !tiny => self.device_picture(b, i, &settings, area),
            _ => Plot::attach(b, d, &settings, area),
        }
        let fallback = if !s(&d["preset"]).is_empty() {
            s(&d["preset"]).into()
        } else if let Some(gain) = d["gainDb"].as_f64() {
            format!("Trim  {gain:+.1} dB")
        } else if yes(&d["instrument"]) {
            "Instrument".into()
        } else {
            "Effect".into()
        };
        let mut lines: Vec<_> = settings.iter().map(|p| caption(p)).collect();
        if lines.is_empty() {
            lines.push(fallback);
        }
        if yes(&d["sidechain"]["enabled"]) {
            lines.insert(0, "Sidechain on".into());
        }
        if bypass {
            lines.insert(0, "Bypassed".into());
        }
        if let Some(label) = self.isolation_label(d) {
            lines.insert(0, label.into());
        }
        if let Some((_, label)) = b.controls.last_mut().filter(|(id, _)| id == key) {
            *label = format!("{name} / {}", lines.join(" / "));
        }
        if tiny {
            return;
        }
        let slots = if w >= 320 { 2 } else { 1 };
        let stride = (w - pad - 7) / slots;
        let count = if h >= 60 { 2 } else { 1 };
        for (j, text) in lines.iter().take((slots * count) as usize).enumerate() {
            let col = j as i32 % slots;
            let row = j as i32 / slots;
            b.add(
                "",
                "nohit",
                (
                    x + pad + 3 + col * stride,
                    y + 23 + row * 16,
                    stride - 3,
                    16,
                ),
                text,
                &format!(
                    "color:{};font-size:11px",
                    if row == 0 { &ink } else { "#afbed2" }
                ),
            );
        }
    }
}
