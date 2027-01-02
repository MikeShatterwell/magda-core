// SPDX-License-Identifier: GPL-3.0-or-later
//! The equalizer as a graph. Dots set a band's frequency and gain, the wheel its width.
//! The curve uses the same filter design as Eq.cpp, over the sound going in and coming out.
use super::*;
use std::{
    f64::consts::FRAC_1_SQRT_2,
    time::{Duration, Instant},
};
use view::PageMarkup;
use visuals::{Canvas, ICE, Ink, MINT, mix};

type Bounds = (i32, i32, i32, i32);
/// Columns of each spectrum the host sends, evenly spaced in octaves.
const COLUMNS: usize = 128;
const RANGE: f64 = 26.;
const REACH: f64 = 17.;
const RATE: f64 = 48000.;
const INKS: [Ink; 8] = [
    [255., 122., 122.],
    [255., 178., 92.],
    [240., 220., 110.],
    [136., 226., 130.],
    [94., 226., 208.],
    [106., 178., 255.],
    [176., 146., 255.],
    [248., 136., 208.],
];

#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub(super) enum Shape {
    LowCut,
    LowShelf,
    Bell,
    Notch,
    HighShelf,
    HighCut,
    LowCut24,
    HighCut24,
}
use Shape::*;
/// The engine's name for each shape, a caption and a label. The first six have buttons.
const SHAPES: [(Shape, &str, &str, &str); 8] = [
    (LowCut, "HP", "LC", "Low cut"),
    (LowShelf, "LowShelf", "LS", "Low shelf"),
    (Bell, "Bell", "Bell", "Bell"),
    (Notch, "Notch", "Notch", "Notch"),
    (HighShelf, "HighShelf", "HS", "High shelf"),
    (HighCut, "LP", "HC", "High cut"),
    (LowCut24, "HP 24", "", "Low cut, steep"),
    (HighCut24, "LP 24", "", "High cut, steep"),
];
impl Shape {
    fn gains(self) -> bool {
        matches!(self, Bell | LowShelf | HighShelf)
    }
    fn base(self) -> Self {
        match self {
            LowCut24 => LowCut,
            HighCut24 => HighCut,
            _ => self,
        }
    }
    fn steep(self) -> Self {
        match self {
            LowCut => LowCut24,
            HighCut => HighCut24,
            _ => self,
        }
    }
    fn named(choice: &str) -> Option<Self> {
        SHAPES.iter().find(|v| v.1 == choice).map(|v| v.0)
    }
}

/// One biquad as Eq::designBand makes it, with a0 at 1.
struct Stage([f64; 5]);
impl Stage {
    fn new(shape: Shape, hz: f64, db: f64, q: f64) -> Self {
        let (sin, cos) = angle(hz.clamp(1., RATE * 0.45));
        let alpha = sin / (2. * q.max(0.05));
        let a = 10f64.powf(db / 40.);
        let root = 2f64.sqrt() * a.sqrt() * sin;
        let (b0, b1, b2, a0, a1, a2) = match shape {
            LowCut | LowCut24 => {
                let k = (1. + cos) * 0.5;
                (k, -2. * k, k, 1. + alpha, -2. * cos, 1. - alpha)
            }
            HighCut | HighCut24 => {
                let k = (1. - cos) * 0.5;
                (k, 2. * k, k, 1. + alpha, -2. * cos, 1. - alpha)
            }
            Bell => (
                1. + alpha * a,
                -2. * cos,
                1. - alpha * a,
                1. + alpha / a,
                -2. * cos,
                1. - alpha / a,
            ),
            Notch => (1., -2. * cos, 1., 1. + alpha, -2. * cos, 1. - alpha),
            LowShelf | HighShelf => {
                // A high shelf is the low one with the sign of the cosine turned.
                let way = if shape == LowShelf { 1. } else { -1. };
                let (up, down, c) = (a + 1., a - 1., cos * way);
                (
                    a * (up - down * c + root),
                    way * 2. * a * (down - up * c),
                    a * (up - down * c - root),
                    up + down * c + root,
                    way * -2. * (down + up * c),
                    up + down * c - root,
                )
            }
        };
        Self([b0 / a0, b1 / a0, b2 / a0, a1 / a0, a2 / a0])
    }
    fn db(&self, (sin, cos): (f64, f64)) -> f64 {
        let (sin2, cos2) = (2. * sin * cos, 2. * cos * cos - 1.);
        let [b0, b1, b2, a1, a2] = self.0;
        let size = |k: f64, a: f64, b: f64| {
            (k + a * cos + b * cos2).powi(2) + (a * sin + b * sin2).powi(2)
        };
        let gain = size(b0, b1, b2) / size(1., a1, a2).max(1e-20);
        10. * gain.max(1e-12).log10()
    }
}
fn design(shape: Shape, hz: f64, db: f64, q: f64) -> Vec<Stage> {
    if shape == shape.base() {
        return vec![Stage::new(shape, hz, db, q)];
    }
    // The two halves of a fourth-order Butterworth. The band's own width turns the second.
    vec![
        Stage::new(shape, hz, db, 0.5412),
        Stage::new(shape, hz, db, q * 1.3066 / FRAC_1_SQRT_2),
    ]
}
fn angle(hz: f64) -> (f64, f64) {
    (std::f64::consts::TAU * hz / RATE).sin_cos()
}
fn hz_at(u: f64) -> f64 {
    20. * 1000f64.powf(u.clamp(0., 1.))
}
fn place(hz: f64) -> f64 {
    ((hz / 20.).max(1e-6).log10() / 3.).clamp(0., 1.)
}
/// What the bands of a device card do together, in dB at each of `count` columns.
pub(super) fn response(bands: &[V], count: i32) -> Option<Vec<f64>> {
    let mut stages = vec![];
    for b in bands {
        let shape = Shape::named(s(&b["shape"]))?;
        stages.extend(design(shape, n(&b["hz"]), n(&b["db"]), n(&b["q"])));
    }
    let at = |i| angle(hz_at(i as f64 / (count - 1).max(1) as f64));
    Some(
        (0..count)
            .map(|i| stages.iter().map(|v| v.db(at(i))).sum())
            .collect(),
    )
}
fn note(hz: f64) -> String {
    let midi = (69. + 12. * (hz / 440.).log2()).round() as i64;
    let names = [
        "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B",
    ];
    // MAGDA counts middle C, note 60, as C3.
    format!("{}{}", names[midi.rem_euclid(12) as usize], midi / 12 - 2)
}
fn pitch(hz: f64) -> String {
    if hz >= 1000. {
        format!("{:.2} kHz", hz / 1000.)
    } else {
        format!("{hz:.0} Hz")
    }
}

const ON: usize = 0;
const KIND: usize = 1;
const FREQ: usize = 2;
const GAIN: usize = 3;
const WIDTH: usize = 4;
/// A band as it stands, with the places of its settings in the parameter list.
pub(super) struct Band {
    number: usize,
    on: bool,
    shape: Shape,
    hz: f64,
    db: f64,
    q: f64,
    keys: [usize; 5],
}
impl Band {
    fn level(&self) -> f64 {
        if self.shape.gains() { self.db } else { 0. }
    }
}
struct Held {
    band: usize,
    at: (f64, f64),
    from: (f64, f64, f64),
}
#[derive(Default)]
pub(super) struct Eq {
    band: usize,
    pub hover: Option<usize>,
    held: Option<Held>,
    /// Values shown before the host has confirmed them, by place in the parameter list.
    draft: Vec<(usize, f64)>,
    /// Set while the wheel turns a width that is not yet written.
    pub turn: Option<Instant>,
    pub menu: bool,
    /// The full panel shows its plain controls instead of the graph.
    pub knobs: bool,
    device: V,
    lines: [Vec<f32>; 2],
}

impl Workspace {
    fn eq_value(&self, k: usize) -> f64 {
        let mut drafts = self.eq.draft.iter().chain(&self.rack.panel.draft);
        drafts
            .rfind(|d| d.0 == k)
            .map(|d| d.1)
            .unwrap_or_else(|| n(&self.params[k]["currentValue"]))
    }
    fn eq_key(&self, name: &str) -> Option<usize> {
        rows(&self.params).iter().position(|p| p["name"] == name)
    }
    /// The bands of the selected device, when it is an equalizer with its settings loaded.
    fn eq_bands(&self) -> Vec<Band> {
        let Some(device) = self.selected_device() else {
            return vec![];
        };
        let processor = s(&self.model["devices"][device]["processor"]);
        if !matches!(processor, "magda_eq" | "magda_dyneq") {
            return vec![];
        }
        (1..=INKS.len())
            .map_while(|number| {
                let mut keys = [0; 5];
                let fields = ["Enabled", "Type", "Freq", "Gain", "Q"];
                for (key, field) in keys.iter_mut().zip(fields) {
                    *key = self.eq_key(&format!("Band {number} {field}"))?;
                }
                let kind = self.eq_value(keys[KIND]).round().max(0.) as usize;
                Some(Band {
                    number,
                    on: self.eq_value(keys[ON]) >= 0.5,
                    shape: Shape::named(s(&self.params[keys[KIND]]["choices"][kind]))?,
                    hz: self.eq_value(keys[FREQ]),
                    db: self.eq_value(keys[GAIN]),
                    q: self.eq_value(keys[WIDTH]),
                    keys,
                })
            })
            .collect()
    }
    pub(super) fn eq_ready(&self) -> bool {
        !self.eq_bands().is_empty()
    }
    /// The device whose sound the host should measure for the graph on show.
    pub(super) fn eq_watch(&self) -> V {
        if self.doc.element_by_id("eqGraph").is_some() {
            self.device.clone()
        } else {
            V::Null
        }
    }
    pub(super) fn eq_read(&mut self, data: &V) {
        if !data.is_object() || data["device"] != self.device || self.device.is_null() {
            return;
        }
        for (line, key) in self.eq.lines.iter_mut().zip(["before", "after"]) {
            *line = rows(&data[key])
                .iter()
                .take(COLUMNS)
                .map(|v| ((n(v) + 84.) / 78.).clamp(0., 1.) as f32)
                .collect();
        }
        self.eq.device = self.device.clone();
        self.visuals.dirty |= self.doc.element_by_id("eqGraph").is_some();
    }
    /// The host has written a setting, so what it holds is what to draw.
    pub(super) fn eq_settled(&mut self, k: usize) {
        if self.eq.held.is_none() && self.eq.turn.is_none() {
            self.eq.draft.retain(|d| d.0 != k);
        }
    }
    pub(super) fn eq_drop(&mut self) {
        self.eq.held = None;
        self.eq.turn = None;
        self.eq.draft.clear();
    }

    fn eq_node(area: Bounds, band: &Band) -> (f64, f64) {
        (
            area.0 as f64 + place(band.hz) * (area.2 - 1) as f64,
            area.1 as f64 + (0.5 - band.level() / (2. * RANGE)) * (area.3 - 1) as f64,
        )
    }
    fn eq_at(&self, x: f64, y: f64) -> Option<usize> {
        if self.target(x, y) != "eqGraph" {
            return None;
        }
        let area = self.area("eqGraph")?;
        let far = |b: &Band| {
            let (nx, ny) = Self::eq_node(area, b);
            // A band in use wins over an idle one under it.
            (nx - x).hypot(ny - y) + if b.on { 0. } else { 3. }
        };
        self.eq_bands()
            .iter()
            .enumerate()
            .map(|(i, b)| (i, far(b)))
            .filter(|v| v.1 <= REACH)
            .min_by(|a, b| a.1.total_cmp(&b.1))
            .map(|v| v.0)
    }
    fn eq_op(&self, live: bool) -> V {
        let knobs: Vec<_> = self
            .eq
            .draft
            .iter()
            .map(|&(k, value)| self.param_value(k, value)["args"].take())
            .filter(V::is_object)
            .collect();
        let name = if live {
            "workspace.gesture"
        } else {
            "workspace.knobs"
        };
        op(name, json!({"knobs":knobs}))
    }
    /// Write settings together as one undo step, and draw them at once.
    fn eq_write(&mut self, edits: Vec<(usize, f64)>) -> V {
        self.eq.draft = edits;
        self.rebuild = true;
        self.eq_op(false)
    }

    pub(super) fn eq_down(&mut self, x: f64, y: f64) {
        self.eq.held = None;
        if self.press.as_ref().is_none_or(|p| p.target != "eqGraph") {
            return;
        }
        if let Some(band) = self.eq_at(x, y) {
            let b = &self.eq_bands()[band];
            self.eq.held = Some(Held {
                band,
                at: (x, y),
                from: (b.hz, b.level(), b.q),
            });
            self.eq.band = band;
            self.rebuild = true;
        }
    }
    /// Move the held band and let the host play it.
    pub(super) fn eq_drag(&mut self, x: f64, y: f64, fine: bool) -> Option<V> {
        let held = self.eq.held.as_ref()?;
        let area = self.area("eqGraph")?;
        let (dx, dy) = (x - held.at.0, y - held.at.1);
        if dx.hypot(dy) <= 3. && self.gesture.is_none() {
            return Some(V::Null);
        }
        let slow = if fine { 0.2 } else { 1. };
        let bands = self.eq_bands();
        let b = bands.get(held.band)?;
        let hz = hz_at(place(held.from.0) + slow * dx / (area.2 - 1).max(1) as f64);
        let mut edits = vec![(b.keys[FREQ], hz)];
        let rise = -slow * dy / (area.3 - 1).max(1) as f64;
        if b.shape.gains() {
            let db = (held.from.1 + rise * 2. * RANGE).clamp(-24., 24.);
            // Zero is easy to find again.
            let db = if db.abs() < 0.25 && !fine { 0. } else { db };
            edits.push((b.keys[GAIN], db));
        } else {
            let q = (held.from.2 * 16f64.powf(rise * 2.)).clamp(0.1, 10.);
            edits.push((b.keys[WIDTH], q));
        }
        // Picking up a band that is off turns it on.
        if !b.on || self.eq.draft.iter().any(|d| d.0 == b.keys[ON]) {
            edits.push((b.keys[ON], 1.));
        }
        self.eq.draft = edits;
        self.gesture = Some("eqGraph".into());
        self.rebuild = true;
        Some(self.eq_op(true))
    }
    pub(super) fn eq_up(&mut self, p: &Press, x: f64, y: f64) -> V {
        let held = self.eq.held.take();
        if self.gesture.take().is_some() {
            return self.eq_op(false);
        }
        if p.clicks < 2 || self.target(x, y) != "eqGraph" {
            return V::Null;
        }
        let bands = self.eq_bands();
        if let Some(b) = held.and_then(|h| bands.get(h.band)) {
            return self.eq_write(vec![(b.keys[ON], f64::from(!b.on))]);
        }
        let Some(area) = self.area("eqGraph") else {
            return V::Null;
        };
        let hz = hz_at((x - area.0 as f64) / (area.2 - 1).max(1) as f64);
        let db = (0.5 - (y - area.1 as f64) / (area.3 - 1).max(1) as f64) * 2. * RANGE;
        // The idle band that rests nearest, so the numbers keep running from low to high.
        let near = |b: &Band| (place(b.hz) - place(hz)).abs();
        let Some(b) = bands
            .iter()
            .filter(|b| !b.on)
            .min_by(|a, b| near(a).total_cmp(&near(b)))
        else {
            self.status = "All eight bands are in use. Double-click a dot to free one.".into();
            return V::Null;
        };
        let shape = if hz < 35. {
            LowCut
        } else if hz > 15000. {
            HighCut
        } else {
            Bell
        };
        let (db, q) = if shape.gains() { (db, 1.) } else { (0., 0.71) };
        let mut edits = vec![
            (b.keys[FREQ], hz),
            (b.keys[GAIN], db.clamp(-24., 24.)),
            (b.keys[WIDTH], q),
            (b.keys[ON], 1.),
        ];
        edits.extend(self.eq_kind(b, shape).map(|v| (b.keys[KIND], v)));
        self.eq.band = b.number - 1;
        self.eq_write(edits)
    }
    fn eq_kind(&self, b: &Band, shape: Shape) -> Option<f64> {
        let name = SHAPES.iter().find(|v| v.0 == shape)?.1;
        let choices = rows(&self.params[b.keys[KIND]]["choices"]);
        choices.iter().position(|c| c == name).map(|i| i as f64)
    }
    pub(super) fn eq_wheel(&mut self, e: &V) -> Option<V> {
        let (x, y) = (n(&e["x"]), n(&e["y"]));
        if self.target(x, y) != "eqGraph" {
            return None;
        }
        let by = self.wheel_steps(e);
        let band = match self.eq.turn {
            Some(_) => self.eq.band,
            None => self.eq_at(x, y).unwrap_or(self.eq.band),
        };
        let bands = self.eq_bands();
        let Some(b) = bands.get(band).filter(|b| b.on && by != 0) else {
            return Some(V::Null);
        };
        let q = (b.q * 1.12f64.powi(by as i32)).clamp(0.1, 10.);
        self.eq.band = band;
        self.eq.draft = vec![(b.keys[WIDTH], q)];
        self.eq.turn = Some(Instant::now());
        self.rebuild = true;
        Some(self.eq_op(true))
    }
    /// Write a turned width once the wheel has rested, or at once before another gesture.
    pub(super) fn eq_rest(&mut self, now: bool) -> V {
        let rested = |t: Instant| now || t.elapsed() >= Duration::from_millis(300);
        if self.eq.turn.is_none_or(|t| !rested(t)) {
            return V::Null;
        }
        self.eq.turn = None;
        self.eq_op(false)
    }
    pub(super) fn eq_hover(&mut self, x: f64, y: f64) {
        let over = self.eq_at(x, y);
        if over != self.eq.hover {
            self.eq.hover = over;
            self.visuals.dirty = true;
        }
    }
    pub(super) fn eq_menu_at(&mut self, x: f64, y: f64) -> bool {
        let Some(band) = self.eq_at(x, y) else {
            return false;
        };
        self.eq.band = band;
        self.eq.menu = true;
        self.context = Some((x as i32, y as i32));
        true
    }
    pub(super) fn eq_menu(&self) -> Vec<(String, &'static str)> {
        let bands = self.eq_bands();
        let Some(b) = bands.get(self.eq.band) else {
            return vec![];
        };
        let turn = if b.on { "Turn off" } else { "Turn on" };
        let mut list = vec![("eqOn0_menu".to_owned(), turn)];
        for (i, (shape, _, _, label)) in SHAPES.iter().enumerate() {
            if *shape != b.shape && self.eq_kind(b, *shape).is_some() {
                list.push((format!("eqType{i}_menu"), *label));
            }
        }
        if b.shape.gains() && b.db != 0. {
            list.push(("eqFlat0_menu".into(), "Set gain to 0 dB"));
        }
        list
    }
    pub(super) fn eq_action(&mut self, what: &str, k: i64) -> V {
        self.rebuild = true;
        if what == "eqKnobs" {
            self.eq.knobs = !self.eq.knobs;
            return V::Null;
        }
        // The track's own equalizer, or a new one at the end of its chain.
        if what == "eqAdd" {
            let own = self
                .track_devices(self.track)
                .into_iter()
                .find(|(_, d)| matches!(s(&d["processor"]), "magda_eq" | "magda_dyneq"))
                .map(|v| v.0);
            return match own {
                Some(i) if self.selected_device() == Some(i) => V::Null,
                Some(i) => self.action(&format!("device{i}")),
                None => op(
                    "devices.add",
                    json!({"trackId":self.track,"catalogId":"magda_eq"}),
                ),
            };
        }
        let bands = self.eq_bands();
        let Some(b) = bands.get(self.eq.band) else {
            return V::Null;
        };
        let kind = |shape| self.eq_kind(b, shape).map(|v| (KIND, v));
        let edit = match what {
            "eqOn" => Some((ON, f64::from(!b.on))),
            "eqFlat" => Some((GAIN, 0.)),
            "eqSlope" if b.shape == b.shape.base() => kind(b.shape.steep()),
            "eqSlope" => kind(b.shape.base()),
            "eqType" => SHAPES.get(k.max(0) as usize).and_then(|v| kind(v.0)),
            _ => None,
        };
        let Some((field, value)) = edit else {
            return V::Null;
        };
        let mut edits = vec![(b.keys[field], value)];
        if field == KIND && !b.on {
            edits.push((b.keys[ON], 1.));
        }
        self.eq_write(edits)
    }

    /// Draw the equalizer in this area. False when the selected device has no graph.
    pub(super) fn eq_view(&self, b: &mut PageMarkup, (x, y, w, h): Bounds) -> bool {
        let bands = self.eq_bands();
        let wide = w >= 720;
        let foot = if wide { 31 } else { 89 };
        if bands.is_empty() || w < 230 || h < foot + 76 {
            return false;
        }
        let own = &bands[self.eq.band.min(bands.len() - 1)];
        let (gw, gh) = (w - 28, h - foot - 18);
        let ground = "background:#0b1623;border-radius:4px";
        b.add("eqGraph", "", (x, y, gw, gh), "", ground);
        for db in [18, 12, 6, 0, -6, -12, -18] {
            if gh < 150 && db % 12 != 0 {
                continue;
            }
            let at = y + ((0.5 - db as f64 / (2. * RANGE)) * (gh - 1) as f64) as i32;
            let text = if db > 0 {
                format!("+{db}")
            } else {
                db.to_string()
            };
            b.text("nohit eqScale", (x + gw + 2, at - 7, 26, 14), &text);
        }
        for (hz, text) in [
            (50, "50"),
            (100, "100"),
            (200, "200"),
            (500, "500"),
            (1000, "1k"),
            (2000, "2k"),
            (5000, "5k"),
            (10000, "10k"),
        ] {
            let at = x + (place(hz as f64) * (gw - 1) as f64) as i32;
            b.text("nohit eqScale mid", (at - 18, y + gh + 2, 36, 14), text);
        }
        let mut top = y + h - foot + 4;
        let ink = INKS[own.number - 1].map(|v| v as u8);
        let ink = format!("#{:02x}{:02x}{:02x}", ink[0], ink[1], ink[2]);
        b.add(
            "eqOn",
            if own.on { "lit" } else { "control" },
            (x, top, 52, 26),
            &format!("{} {}", own.number, if own.on { "On" } else { "Off" }),
            &format!("padding:0;border-left:3px solid {ink}"),
        );
        let turn = if own.on { "off" } else { "on" };
        b.hint("eqOn", &format!("Turn band {} {turn}", own.number));
        let steep = own.shape.base().steep();
        let slope = steep != own.shape.base() && self.eq_kind(own, steep).is_some();
        let types = match w {
            900.. => 330,
            720.. => 286,
            _ => w - 56,
        };
        let each = (types - if slope { 38 } else { 0 }) / 6;
        for (i, (shape, _, short, label)) in SHAPES.iter().take(6).enumerate() {
            let key = format!("eqType{i}");
            let class = if own.shape.base() == *shape {
                "tab on"
            } else {
                "tab"
            };
            let area = (x + 56 + i as i32 * each, top, each - 3, 26);
            let short = if each < 46 && *short == "Notch" {
                "Nch"
            } else {
                short
            };
            b.add(&key, class, area, short, "padding:0");
            b.hint(&key, label);
        }
        if slope {
            let text = if own.shape == steep { "24" } else { "12" };
            let area = (x + 56 + 6 * each, top, 35, 26);
            b.add("eqSlope", "control", area, text, "padding:0");
            b.hint("eqSlope", "Slope in dB for each octave");
        }
        let mut keys = vec![own.keys[FREQ]];
        if own.shape.gains() {
            keys.push(own.keys[GAIN]);
        }
        keys.push(own.keys[WIDTH]);
        for field in ["Range", "Threshold"] {
            keys.extend(self.eq_key(&format!("Band {} {field}", own.number)));
        }
        keys.extend(self.eq_key("Output"));
        keys.truncate(if wide { 6 } else { 4 });
        let (left, room, columns) = if wide {
            (x + 64 + types, w - 64 - types, keys.len() as i32)
        } else {
            top += 29;
            (x, w, 2)
        };
        let cell = (room + 5) / columns;
        let prefix = format!("Band {} ", own.number);
        for (i, k) in keys.into_iter().enumerate() {
            let (column, line) = (i as i32 % columns, i as i32 / columns);
            let area = (left + column * cell, top + line * 28, cell - 5, 26);
            let name = s(&self.params[k]["name"]);
            let name = name.strip_prefix(&prefix).unwrap_or(name);
            self.slot_bar(b, k, name, Some(self.eq_value(k)), area, &ink);
        }
        true
    }
    /// What the chosen band is set to, for the line above the graph.
    pub(super) fn eq_reading(&self) -> Option<String> {
        let bands = self.eq_bands();
        let b = bands.get(self.eq.band)?;
        if bands.iter().all(|b| !b.on) {
            return Some("Drag a dot, or double-click to add a band".into());
        }
        let level = if b.shape.gains() {
            format!("{:+.1} dB  \u{b7}  ", b.db)
        } else {
            String::new()
        };
        let (at, key) = (pitch(b.hz), note(b.hz));
        Some(format!("{at}  \u{b7}  {key}  \u{b7}  {level}Q {:.2}", b.q))
    }

    pub(super) fn paint_eq(&self, c: &mut Canvas) {
        let bands = self.eq_bands();
        let (w, h) = (c.w, c.h);
        let last = (w - 1).max(1) as f64;
        let level = |db: f64| ((0.5 - db / (2. * RANGE)) * (h - 1) as f64) as f32;
        c.ground(false);
        for hz in [50., 100., 200., 500., 1000., 2000., 5000., 10000.] {
            let x = (place(hz) * last) as i32;
            let a = if matches!(hz as i32, 100 | 1000 | 10000) {
                0.2
            } else {
                0.09
            };
            (0..h).for_each(|y| c.blend(x, y, ICE, a));
        }
        for db in [-18., -12., -6., 0., 6., 12., 18.] {
            let a = if db == 0. { 0.34 } else { 0.1 };
            (0..w).for_each(|x| c.blend(x, level(db) as i32, ICE, a));
        }
        if self.eq.device == self.device {
            self.paint_eq_sound(c);
        }
        let muted = self
            .selected_device()
            .is_some_and(|i| yes(&self.model["devices"][i]["bypassed"]));
        let fade = if muted { 0.35 } else { 1. };
        let designs: Vec<_> = bands
            .iter()
            .map(|b| design(b.shape, b.hz, b.db, b.q))
            .collect();
        let output = self.eq_key("Output").map_or(0., |k| self.eq_value(k));
        let own = self.eq.band;
        let zero = level(0.);
        let (high, low) = (-8f32, h as f32 + 8.);
        let mut before = None;
        for x in 0..w {
            let at = angle(hz_at(x as f64 / last));
            let of = |i: usize| designs[i].iter().map(|v| v.db(at)).sum::<f64>();
            let total: f64 = (0..bands.len()).filter(|i| bands[*i].on).map(of).sum();
            let mut fill = |to: f32, ink: Ink, a: f32| {
                let (top, end) = (zero.min(to).max(0.), zero.max(to).min(h as f32));
                for y in top as i32..end as i32 {
                    c.blend(x, y, ink, a);
                }
            };
            if bands.get(own).is_some_and(|b| b.on) {
                fill(level(of(own)), INKS[own], 0.2 * fade);
            }
            let y = level(total + output);
            fill(y, MINT, 0.07 * fade);
            let from = before.unwrap_or(y);
            // A cut leaves the graph instead of running along its floor.
            if y < low || from < low {
                let ink = [232., 246., 255.];
                c.trace(
                    x,
                    from.clamp(high, low),
                    y.clamp(high, low),
                    ink,
                    0.95 * fade,
                    6,
                );
            }
            before = Some(y);
        }
        // The chosen band is drawn last, over any it meets.
        let mut order: Vec<_> = (0..bands.len()).collect();
        order.sort_by_key(|&i| (bands[i].on, i == own));
        for i in order {
            let b = &bands[i];
            let (x, y) = Self::eq_node((0, 0, w, h), b);
            let size = if b.on { 9. } else { 7. };
            if i == own || self.eq.hover == Some(i) {
                c.disc(x, y, size + 5., INKS[i], 0.26);
            }
            if b.on {
                c.disc(x, y, size, INKS[i], if muted { 0.5 } else { 1. });
                c.digit(x, y, b.number, [10., 18., 28.], 1.);
            } else {
                let dim = mix(INKS[i], [110., 128., 150.], 0.5);
                c.disc(x, y, size, dim, 0.75);
                c.disc(x, y, size - 1.5, [14., 24., 36.], 1.);
                c.digit(x, y, b.number, dim, 0.9);
            }
        }
    }
    /// The sound going in as a shade, and coming out as a line.
    fn paint_eq_sound(&self, c: &mut Canvas) {
        let foot = (c.h - 1) as f32;
        for (side, line) in self.eq.lines.iter().enumerate() {
            let Ok(line) = <&[f32; COLUMNS]>::try_from(line.as_slice()) else {
                continue;
            };
            let mut before = None;
            for x in 0..c.w {
                let u = x as f32 / (c.w - 1).max(1) as f32;
                let v = visuals::sample(line, u).clamp(0., 1.);
                let y = foot * (1. - v);
                if v > 0.004 && side == 0 {
                    for yy in y as i32..c.h {
                        c.blend(x, yy, [120., 146., 178.], 0.17);
                    }
                } else if v > 0.004 {
                    c.trace(x, before.unwrap_or(y), y, mix(ICE, MINT, u), 0.55, 3);
                }
                before = Some(y);
            }
        }
    }
}
impl Canvas<'_> {
    fn disc(&mut self, x: f64, y: f64, size: f64, ink: Ink, a: f32) {
        let reach = size.ceil() as i32 + 1;
        for py in y as i32 - reach..=y as i32 + reach {
            for px in x as i32 - reach..=x as i32 + reach {
                let edge = size + 0.5 - (px as f64 - x).hypot(py as f64 - y);
                self.blend(px, py, ink, a * edge.clamp(0., 1.) as f32);
            }
        }
    }
    /// A digit five wide and seven tall, because page text would lie under this picture.
    fn digit(&mut self, x: f64, y: f64, digit: usize, ink: Ink, a: f32) {
        const DIGITS: [[u8; 7]; 8] = [
            [4, 12, 4, 4, 4, 4, 14],
            [14, 17, 1, 2, 4, 8, 31],
            [14, 17, 1, 6, 1, 17, 14],
            [2, 6, 10, 18, 31, 2, 2],
            [31, 16, 30, 1, 1, 17, 14],
            [6, 8, 16, 30, 17, 17, 14],
            [31, 1, 2, 4, 8, 8, 8],
            [14, 17, 17, 14, 17, 17, 14],
        ];
        let (left, top) = (x.round() as i32 - 2, y.round() as i32 - 3);
        for (j, row) in DIGITS[(digit - 1) % 8].iter().enumerate() {
            for i in (0..5).filter(|i| row >> (4 - i) & 1 == 1) {
                self.blend(left + i, top + j as i32, ink, a);
            }
        }
    }
}

#[cfg(test)]
#[path = "eq_tests.rs"]
mod checks;
