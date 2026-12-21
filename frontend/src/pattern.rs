// SPDX-License-Identifier: GPL-3.0-or-later
use super::*;
use view::PageMarkup;
#[derive(Default)]
pub(super) struct Sequencer {
    pub open: bool,
    step: usize,
    note: usize,
    confirm: bool,
    field: usize,
    pub preview: Option<(usize, i64)>,
}
const FIELDS: [(&str, &str, i64, i64); 7] = [
    ("length", "Length", 1, 32),
    ("pitch", "Pitch", 0, 127),
    ("octave", "Octave", -2, 2),
    ("velocity", "Velocity", 1, 127),
    ("chance", "Chance %", 0, 100),
    ("level", "Note vel", 0, 127),
    ("add", "Add pitch", 0, 127),
];
impl Workspace {
    fn pattern(&self) -> &V {
        rows(&self.model["devices"])
            .iter()
            .find(|d| d["devicePath"] == self.device)
            .map_or(&V::Null, |d| &d["pattern"])
    }
    fn seq_request(&self, field: &str, value: i64) -> V {
        let seq = &self.rack.panel.seq;
        op(
            "workspace.pattern",
            json!({"devicePath":self.device,"index":seq.step,"note":seq.note,"field":field,"value":value}),
        )
    }
    pub(super) fn seq_submit(&self, q: &str) -> V {
        let (key, _, lo, hi) = FIELDS[self.rack.panel.seq.field];
        if let Ok(v) = q.parse::<i64>()
            && (lo..=hi).contains(&v)
        {
            return self.seq_request(key, v);
        }
        V::Null
    }
    pub(super) fn seq_drag(&self, i: usize, dy: f64) -> (usize, i64) {
        let p = self.pattern();
        let poly = yes(&p["poly"]);
        let field = if poly { 3 } else { 1 };
        let (key, _, lo, hi) = FIELDS[field];
        let value = id(&p["steps"][i][key]);
        (
            field,
            (value - (dy / if poly { 1.5 } else { 4. }).round() as i64).clamp(lo, hi),
        )
    }
    pub(super) fn seq_release(&mut self, i: usize, dy: f64, double: bool) -> V {
        self.rack.panel.seq.preview = None;
        self.seq_action("seqStep", i);
        if double {
            return self.seq_request("gate", 0);
        }
        if dy.abs() > 3. {
            let (field, v) = self.seq_drag(i, dy);
            return self.seq_request(FIELDS[field].0, v);
        }
        V::Null
    }
    pub(super) fn seq_action(&mut self, key: &str, i: usize) -> V {
        let seq = &mut self.rack.panel.seq;
        let confirmed = seq.confirm;
        seq.confirm = false;
        match key {
            "seqOpen" => seq.open = true,
            "seqClose" => *seq = Default::default(),
            "seqStep" if i < 32 => {
                seq.step = i;
                seq.note = 0;
            }
            "seqPage" => {
                let size = if self.w < 910 { 8 } else { 16 };
                seq.step = (seq.step / size * size + if i == 0 { 32 - size } else { size }) % 32;
                seq.note = 0;
            }
            "seqNote" if i < 8 => seq.note = i,
            "seqField" if i < FIELDS.len() => {
                seq.field = i;
                self.query.clear();
                self.editing = Some("Pattern value".into());
            }
            "seqToggle" if i < 4 => {
                return self.seq_request(["gate", "tie", "glide", "accent"][i], 0);
            }
            "seqRandom" if !confirmed => seq.confirm = true,
            "seqRandom" => return self.seq_request("random", 0),
            "seqCopy" => return self.seq_request("copy", 0),
            "seqRemove" => {
                let cmd = self.seq_request("remove", 0);
                self.rack.panel.seq.note = 0;
                return cmd;
            }
            _ => {}
        }
        self.rebuild = true;
        V::Null
    }
    pub(super) fn draw_pattern(&self, b: &mut PageMarkup) {
        let p = self.pattern();
        let seq = &self.rack.panel.seq;
        let poly = yes(&p["poly"]);
        let step = &p["steps"][seq.step];
        let r = self.w - 14;
        let w = r - 14;
        let size = if self.w < 910 { 8 } else { 16 };
        let first = seq.step / size * size;
        b.button("seqClose", (14, 145, 84, 28), "Controls", false);
        b.button("seqPage0", (106, 145, 31, 28), "<", false);
        b.text(
            "title",
            (146, 145, 72, 28),
            &format!("{} - {}", first + 1, first + size),
        );
        b.button("seqPage1", (220, 145, 31, 28), ">", false);
        b.button(
            "seqField0",
            (r - 319, 145, 99, 28),
            &format!("Length  {}", id(&p["length"])),
            false,
        );
        b.button("seqCopy", (r - 213, 145, 100, 28), "Copy MIDI", false);
        b.button(
            "seqRandom",
            (r - 106, 145, 106, 28),
            if seq.confirm { "Confirm" } else { "Randomize" },
            seq.confirm,
        );
        let h = (self.h - 339).clamp(58, 220);
        let top = 184;
        for i in first..first + size {
            let cell = &p["steps"][i];
            let x = 14 + (i - first) as i32 * w / size as i32;
            let width = w / size as i32 - if i % 4 == 3 { 7 } else { 3 };
            let selected = i == seq.step;
            let inside = i < id(&p["length"]) as usize;
            let active =
                yes(&cell["gate"]) && inside && (!poly || !rows(&cell["notes"]).is_empty());
            let value = seq.preview.filter(|(k, _)| *k == i).map_or_else(
                || id(&cell[if poly { "velocity" } else { "pitch" }]),
                |(_, v)| v,
            );
            let label = if !inside {
                "-".into()
            } else if !yes(&cell["gate"]) {
                "Rest".into()
            } else if poly {
                format!("{} n", rows(&cell["notes"]).len())
            } else {
                super::sampler::note((value + 12 * id(&cell["octave"])).clamp(0, 127))
            };
            b.add(
                &format!("seqStep{i}"),
                if selected { "seq current" } else { "seq" },
                (x, top, width, h),
                &format!("{:02}", i + 1),
                "",
            );
            let bar = ((h - 43) as f64 * (value as f64 / 127.)).round() as i32;
            if active {
                b.add(
                    "",
                    "nohit",
                    (x + 5, top + h - 23 - bar, width - 10, bar.max(2)),
                    "",
                    if selected {
                        "background:#ff9e64"
                    } else {
                        "background:#55baa9"
                    },
                );
            }
            b.text(
                if active { "title" } else { "muted" },
                (x + 6, top + h - 22, width - 9, 19),
                &label,
            );
        }
        let y = top + h + 8;
        let cw = w / 4;
        for (j, name) in ["Gate", "Tie", "Glide", "Accent"]
            .iter()
            .enumerate()
            .take(if poly { 2 } else { 4 })
        {
            b.button(
                &format!("seqToggle{j}"),
                (14 + j as i32 * cw, y, cw - 5, 29),
                name,
                yes(&step[name.to_ascii_lowercase()]),
            );
        }
        let field = |b: &mut PageMarkup, i: usize, col: i32, line: i32, value: i64| {
            b.button(
                &format!("seqField{i}"),
                (14 + col * cw, y + line * 35, cw - 5, 29),
                &format!("{}  {}", FIELDS[i].1, value),
                false,
            );
        };
        if poly {
            field(b, 3, 2, 0, id(&step["velocity"]));
            field(b, 4, 3, 0, id(&step["chance"]));
            let notes = rows(&step["notes"]);
            for (i, note) in notes.iter().take(8).enumerate() {
                b.button(
                    &format!("seqNote{i}"),
                    (14 + i as i32 * w / 8, y + 35, w / 8 - 5, 29),
                    &super::sampler::note(id(&note["pitch"])),
                    i == seq.note,
                );
            }
            if notes.len() < 8 {
                b.button("seqField6", (14, y + 70, cw - 5, 29), "+ Note", false);
            }
            if let Some(note) = notes.get(seq.note) {
                field(b, 1, 1, 2, id(&note["pitch"]));
                field(b, 5, 2, 2, id(&note["level"]));
                b.button(
                    "seqRemove",
                    (14 + 3 * cw, y + 70, cw - 5, 29),
                    "Remove note",
                    false,
                );
            }
        } else {
            field(b, 1, 0, 1, id(&step["pitch"]));
            field(b, 2, 1, 1, id(&step["octave"]));
        }
        if self.h > 490 {
            b.text("muted",(14,y+110,w,25),if poly{"Drag a step for velocity. Double-click toggles its gate. A note velocity of 0 follows the step."}else{"Drag a step for pitch. Double-click toggles its gate. Copy MIDI places the pattern on the clip clipboard."});
        }
    }
}
