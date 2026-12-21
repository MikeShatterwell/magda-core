// SPDX-License-Identifier: GPL-3.0-or-later
use super::*;
use project::Edit;
use view::PageMarkup;

const TYPES: [&str; 4] = ["lfo", "envelope", "random", "follower"];
const WAVES: [&str; 6] = ["sine", "triangle", "square", "saw", "reverse_saw", "custom"];
const SYNC: [(i64, &str); 20] = [
    (1600, "16 bars"),
    (800, "8 bars"),
    (400, "4 bars"),
    (200, "2 bars"),
    (1, "1 bar"),
    (3, "1/2."),
    (2, "1/2"),
    (33, "1/2 T"),
    (6, "1/4."),
    (4, "1/4"),
    (66, "1/4 T"),
    (12, "1/8."),
    (8, "1/8"),
    (132, "1/8 T"),
    (24, "1/16."),
    (16, "1/16"),
    (264, "1/16 T"),
    (48, "1/32."),
    (32, "1/32"),
    (528, "1/32 T"),
];
const FIELDS: [&str; 8] = [
    "name",
    "rate",
    "attackMs",
    "decayMs",
    "sustain",
    "releaseMs",
    "value",
    "amount",
];
#[derive(Default)]
pub(super) struct Modulation {
    pub open: bool,
    pub curve: Option<curve::Curve>,
    pub revision: i64,
    data: V,
    macros: bool,
    slot: usize,
    edit: Option<Edit>,
    remove: bool,
    scroll: usize,
    amount: Option<f64>,
    bipolar: bool,
    pub status: String,
}
impl Modulation {
    pub fn curve_request(&self, path: &V, mut args: V) -> V {
        args["devicePath"] = path.clone();
        args["modId"] = self.source()["modId"].clone();
        op("workspace.curve", args)
    }
    fn key(&self) -> &str {
        if self.macros { "macroIndex" } else { "modId" }
    }
    fn source(&self) -> &V {
        &self.data[self.slot]
    }
    fn request(&self, path: &V, mode: &str, mut args: V) -> V {
        args["devicePath"] = path.clone();
        if !matches!(mode, "create" | "list") {
            if self.source()[self.key()].is_null() {
                return V::Null;
            }
            args[self.key()] = self.source()[self.key()].clone();
        }
        op(
            &format!("{}.{mode}", if self.macros { "macros" } else { "mods" }),
            args,
        )
    }
    pub fn receive(&mut self, d: &mut V) {
        let macros = s(&d["op"]).starts_with("macros.");
        if self.macros != macros {
            self.slot = 0;
            self.scroll = 0;
        }
        self.curve = None;
        self.macros = macros;
        self.open = true;
        self.edit = None;
        self.remove = false;
        self.status.clear();
        self.revision = id(&d["modelRevision"]);
        self.data = d["sources"].take();
        if d["op"] == "mods.create" {
            self.slot = rows(&self.data)
                .iter()
                .position(|v| v["modId"] == d["value"]["modId"])
                .unwrap_or(0);
        }
        self.slot = self.slot.min(rows(&self.data).len().saturating_sub(1));
    }
    fn amount(&self) -> f64 {
        self.amount.unwrap_or(0.3)
    }
    fn value(&self, index: usize) -> String {
        if let Some(e) = &self.edit
            && e.index == index
        {
            return e.preview(104);
        }
        if index == 7 {
            return format!("{:+.2}", self.amount());
        }
        let v = &self.source()[FIELDS[index]];
        if index == 0 {
            return s(v).to_owned();
        }
        format!("{:.3}", n(v))
    }
    fn link(&self, param: &V) -> Option<&V> {
        rows(&self.source()["links"])
            .iter()
            .find(|l| l["target"]["paramIndex"] == param["index"])
    }
}
impl Workspace {
    pub(super) fn modulation_input(&mut self, e: &V) -> V {
        self.rebuild = true;
        let key = s(&e["key"]).to_lowercase();
        let m = &mut self.modulation;
        if key == "escape" {
            if m.edit.take().is_none() {
                m.open = false;
            }
        } else if e["kind"] == "wheel" {
            m.scroll = m
                .scroll
                .saturating_add_signed(if n(&e["dy"]) > 0. { -2 } else { 2 })
                .min(rows(&self.params).len().saturating_sub(1));
        } else if let Some(edit) = &mut m.edit {
            if e["kind"] == "paste" {
                edit.insert(s(&e["text"]));
            } else if key == "return" || key == "enter" {
                return self.modulation_action("modApply", 0);
            } else {
                return edit.key(e, &key);
            }
        }
        V::Null
    }
    pub(super) fn modulation_action(&mut self, key: &str, k: usize) -> V {
        self.rebuild = true;
        if self.modulation.curve.is_some() {
            return self.curve_action(key, k);
        }
        let path = &self.device;
        let m = &mut self.modulation;
        let source = m.source();
        if matches!(key, "modClose" | "modOutside") {
            *m = Default::default();
            return V::Null;
        }
        if matches!(key, "modOpen" | "modMods" | "modMacros") {
            return op(
                if key == "modMacros" {
                    "macros.list"
                } else {
                    "mods.list"
                },
                json!({"devicePath":path}),
            );
        }
        if !m.open || m.revision != id(&self.model["revision"]) {
            return V::Null;
        }
        match key {
            "modCurve" if source["waveform"] == "custom" => {
                return m.curve_request(path, json!({"mode":"open"}));
            }
            "modNew" if k == 4 && !m.macros => {
                return m.request(path, "create", json!({"type":"lfo","waveform":"custom"}));
            }
            "modPrev" | "modNext" => {
                let count = rows(&m.data).len().max(1);
                m.slot = (m.slot + if key == "modPrev" { count - 1 } else { 1 }) % count;
                m.edit = None;
                m.remove = false;
                m.status.clear();
            }
            "modNew" if k < TYPES.len() && !m.macros => {
                return m.request(path, "create", json!({"type":TYPES[k]}));
            }
            "modRemove" if !m.macros => {
                if m.remove {
                    return m.request(path, "remove", json!({}));
                }
                m.remove = true;
            }
            "modField" if k < FIELDS.len() => {
                if m.edit.as_ref().is_some_and(|v| v.index == k) {
                    return self.modulation_action("modApply", 0);
                }
                let text = if k == 7 {
                    m.amount().to_string()
                } else if k == 0 {
                    s(&source["name"]).to_owned()
                } else {
                    n(&source[FIELDS[k]]).to_string()
                };
                m.edit = Some(Edit::new(k, text));
                m.status.clear();
            }
            "modApply" => {
                let Some(edit) = &m.edit else {
                    return V::Null;
                };
                let i = edit.index;
                if i == 0 {
                    return m.request(path, "update", json!({"name":edit.text.trim()}));
                }
                let val = edit.text.trim().parse::<f64>().unwrap_or(f64::NAN);
                if !val.is_finite()
                    || !match i {
                        1 => val > 0.,
                        4 | 6 => (0. ..=1.).contains(&val),
                        7 => (-1. ..=1.).contains(&val),
                        _ => (0. ..=30000.).contains(&val),
                    }
                {
                    m.status = "Value outside the allowed range.".into();
                    return V::Null;
                }
                if i == 7 {
                    m.amount = Some(val);
                    m.edit = None;
                    m.status.clear();
                } else {
                    return m.request(
                        path,
                        if i == 6 { "setValue" } else { "update" },
                        json!({(FIELDS[i]):val}),
                    );
                }
            }
            "modEnabled" | "modSync" | "modOnce" => {
                let field = match key {
                    "modEnabled" => "enabled",
                    "modSync" => "tempoSync",
                    _ => "oneShot",
                };
                return m.request(path, "update", json!({(field):!yes(&source[field])}));
            }
            "modWave" => {
                let i = WAVES
                    .iter()
                    .position(|v| *v == source["waveform"])
                    .map_or(0, |i| (i + 1) % WAVES.len());
                return m.request(path, "update", json!({"waveform":WAVES[i]}));
            }
            "modDivision" => {
                let i = SYNC
                    .iter()
                    .position(|v| v.0 == source["syncDivision"])
                    .map_or(0, |i| (i + 1) % SYNC.len());
                return m.request(path, "update", json!({"syncDivision":SYNC[i].0}));
            }
            "modBipolar" => m.bipolar = !m.bipolar,
            "modLink" if self.params[k]["index"].is_number() && m.edit.is_none() => {
                let param = &self.params[k];
                if m.link(param).is_some() {
                    return m.request(path, "unlink", json!({"parameterIndex":param["index"]}));
                }
                return m.request(path,"link",json!({"parameterIndex":param["index"],"amount":m.amount(),"bipolar":m.bipolar}));
            }
            _ => {}
        }
        V::Null
    }
    pub(super) fn draw_modulation(&self, b: &mut PageMarkup) {
        b.controls.clear();
        let m = &self.modulation;
        let source = m.source();
        let w = (self.w - 64).min(916);
        let h = (self.h - 48).min(600);
        let (x, y) = ((self.w - w) / 2, (self.h - h) / 2);
        b.add(
            "modOutside",
            "",
            (0, 0, self.w, self.h),
            "",
            "background:#040911cf",
        );
        if let Some(curve) = &m.curve {
            curve.draw(b, self.w, self.h, &m.status);
            return;
        }
        b.add("modBody", "sheet", (x - 14, y - 5, w + 28, h + 10), "", "");
        b.text("sheetTitle", (x, y, w - 329, 38), "Modulation");
        b.button(
            "modMods",
            (x + w - 318, y + 4, 120, 29),
            "Modulators",
            !m.macros,
        );
        b.button(
            "modMacros",
            (x + w - 191, y + 4, 100, 29),
            "Macros",
            m.macros,
        );
        b.button("modClose", (x + w - 84, y + 4, 84, 29), "Close", false);
        if !m.macros {
            for (i, label) in ["+ LFO", "+ Envelope", "+ Random", "+ Follower", "+ Curve"]
                .iter()
                .enumerate()
            {
                b.button(
                    &format!("modNew{i}"),
                    (x + i as i32 * (w + 6) / 5, y + 45, (w + 6) / 5 - 6, 28),
                    label,
                    false,
                );
            }
        }
        let mut top = y + if m.macros { 46 } else { 82 };
        if source.is_null() {
            b.text(
                "muted",
                (x, top, w, 32),
                if m.macros {
                    "No macros on this device."
                } else {
                    "Add a source to modulate this device."
                },
            );
            return;
        }
        b.button("modPrev", (x, top, 36, 28), "<", false);
        b.button("modNext", (x + 42, top, 36, 28), ">", false);
        b.text(
            "cap",
            (x + 86, top, 125, 28),
            &format!(
                "{} / {}   {}",
                m.slot + 1,
                rows(&m.data).len(),
                s(&source["type"]).to_uppercase()
            ),
        );
        let field = |b: &mut PageMarkup, i: usize, x: i32, y: i32, w: i32, title: &str| {
            b.button(
                &format!("modField{i}"),
                (x, y, w, 28),
                &format!("{title} {}", m.value(i)),
                m.edit.as_ref().is_some_and(|e| e.index == i),
            );
        };
        if m.macros {
            b.text("title", (x + 216, top, w - 390, 28), s(&source["name"]));
            field(b, 6, x + w - 166, top, 166, "Value");
        } else {
            field(b, 0, x + 212, top, w - 422, "");
            b.button(
                "modEnabled",
                (x + w - 204, top, 88, 28),
                if yes(&source["enabled"]) {
                    "Enabled"
                } else {
                    "Bypassed"
                },
                yes(&source["enabled"]),
            );
            b.button(
                "modRemove",
                (x + w - 110, top, 110, 28),
                if m.remove { "Confirm" } else { "Remove" },
                m.remove,
            );
            top += 36;
            let cell = (w + 6) / 4;
            if source["type"] == "envelope" || source["type"] == "follower" {
                for (i, label) in ["A ms", "D ms", "S", "R ms"].iter().enumerate() {
                    field(b, i + 2, x + cell * i as i32, top, cell - 6, label);
                }
            } else {
                let custom = source["waveform"] == "custom" && source["type"] == "lfo";
                if custom {
                    b.button("modCurve", (x, top, cell - 44, 28), "Edit curve", true);
                }
                b.button(
                    "modWave",
                    if custom {
                        (x + cell - 38, top, 32, 28)
                    } else {
                        (x, top, cell - 6, 28)
                    },
                    if custom { ">" } else { s(&source["waveform"]) },
                    false,
                );
                b.button(
                    "modSync",
                    (x + cell, top, cell - 6, 28),
                    "Sync",
                    yes(&source["tempoSync"]),
                );
                if yes(&source["tempoSync"]) {
                    let label = SYNC
                        .iter()
                        .find(|v| v.0 == source["syncDivision"])
                        .map_or("Division", |v| v.1);
                    b.button(
                        "modDivision",
                        (x + cell * 2, top, cell - 6, 28),
                        label,
                        false,
                    );
                } else {
                    field(b, 1, x + cell * 2, top, cell - 6, "Hz");
                }
                b.button(
                    "modOnce",
                    (x + cell * 3, top, cell - 6, 28),
                    "One shot",
                    yes(&source["oneShot"]),
                );
            }
        }
        top += 40;
        b.text("cap", (x, top, w - 375, 30), "PARAMETER LINKS");
        field(b, 7, x + w - 370, top, 152, "Amount");
        b.button(
            "modBipolar",
            (x + w - 212, top, 100, 28),
            "Bipolar",
            m.bipolar,
        );
        if m.edit.is_some() {
            b.button("modApply", (x + w - 105, top, 105, 28), "Apply", true);
        }
        top += 36;
        for (i, p) in rows(&self.params).iter().enumerate().skip(m.scroll) {
            if top + 33 > y + h - 32 {
                break;
            }
            let link = m.link(p);
            b.text("item", (x, top, w - 116, 29), s(&p["name"]));
            if let Some(l) = link {
                b.text(
                    "cap",
                    (x + w - 246, top, 126, 29),
                    &format!(
                        "{:+.2}  {}",
                        n(&l["amount"]),
                        if yes(&l["bipolar"]) { "BIPOLAR" } else { "" }
                    ),
                );
            }
            if m.edit.is_none() {
                b.button(
                    &format!("modLink{i}"),
                    (x + w - 110, top, 110, 29),
                    if link.is_some() { "Unlink" } else { "Link" },
                    link.is_some(),
                );
            }
            top += 34;
        }
        b.text(
            "muted",
            (x, y + h - 30, w, 28),
            if !m.status.is_empty() {
                &m.status
            } else if m.edit.is_some() {
                "Enter applies the value. Escape cancels."
            } else {
                "Choose an amount from -1 to 1 before linking. Scroll to see more parameters."
            },
        );
    }
}
