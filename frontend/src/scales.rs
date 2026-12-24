// SPDX-License-Identifier: GPL-3.0-or-later
//! The song's key in the piano roll, and the lock that keeps placed notes in it.
use super::*;
use view::PageMarkup;

const ROOTS: [&str; 12] = [
    "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B",
];
/// Name, stored word, semitones above the root, and whether it counts as minor.
type Kind = (&'static str, &'static str, &'static [i64], bool);
/// Major and minor store no word, so the project's own key quality says which.
const KINDS: [Kind; 15] = [
    ("Major", "", &[0, 2, 4, 5, 7, 9, 11], false),
    ("Minor", "", &[0, 2, 3, 5, 7, 8, 10], true),
    (
        "Harmonic minor",
        "harmonic_minor",
        &[0, 2, 3, 5, 7, 8, 11],
        true,
    ),
    (
        "Melodic minor",
        "melodic_minor",
        &[0, 2, 3, 5, 7, 9, 11],
        true,
    ),
    ("Dorian", "dorian", &[0, 2, 3, 5, 7, 9, 10], true),
    ("Phrygian", "phrygian", &[0, 1, 3, 5, 7, 8, 10], true),
    (
        "Phrygian dom.",
        "phrygian_dominant",
        &[0, 1, 4, 5, 7, 8, 10],
        false,
    ),
    ("Lydian", "lydian", &[0, 2, 4, 6, 7, 9, 11], false),
    ("Mixolydian", "mixolydian", &[0, 2, 4, 5, 7, 9, 10], false),
    ("Locrian", "locrian", &[0, 1, 3, 5, 6, 8, 10], true),
    (
        "Major pentatonic",
        "major_pentatonic",
        &[0, 2, 4, 7, 9],
        false,
    ),
    (
        "Minor pentatonic",
        "minor_pentatonic",
        &[0, 3, 5, 7, 10],
        true,
    ),
    ("Blues", "blues", &[0, 3, 5, 6, 7, 10], true),
    ("Hirajoshi", "hirajoshi", &[0, 2, 3, 7, 8], true),
    ("Miyako-bushi", "miyako_bushi", &[0, 1, 5, 7, 8], true),
];

#[derive(Clone, Copy, PartialEq, Debug)]
pub(super) struct Scale {
    root: i64,
    kind: usize,
}
impl Scale {
    pub fn has(self, pitch: i64) -> bool {
        KINDS[self.kind]
            .2
            .contains(&(pitch - self.root).rem_euclid(12))
    }
    pub fn home(self, pitch: i64) -> bool {
        (pitch - self.root).rem_euclid(12) == 0
    }
    /// The nearest allowed pitch, the lower one on a tie.
    pub fn nearest(self, pitch: i64) -> i64 {
        (0..12)
            .flat_map(|d| [pitch - d, pitch + d])
            .find(|p| (0..=127).contains(p) && self.has(*p))
            .unwrap_or(pitch)
    }
    /// The allowed pitch closest to one between the keys.
    pub fn closest(self, pitch: f64) -> i64 {
        let near = pitch.round() as i64;
        (near - 6..=near + 6)
            .filter(|p| self.has(*p))
            .min_by(|a, b| {
                (*a as f64 - pitch)
                    .abs()
                    .total_cmp(&(*b as f64 - pitch).abs())
            })
            .unwrap_or(near)
    }
    /// `pitch` moved by scale degrees, so a chord keeps its shape in the key.
    pub fn step(self, pitch: i64, degrees: i64) -> i64 {
        let mut at = self.nearest(pitch);
        for _ in 0..degrees.abs() {
            at += degrees.signum();
            while !self.has(at) {
                at += degrees.signum();
            }
        }
        at
    }
    /// How a move of the held note by `by` semitones moves any other note.
    pub fn shift(self, held: i64, by: i64, pitch: i64) -> i64 {
        // Notes that only move in time keep their pitch, and octaves are exact.
        if by % 12 == 0 {
            return pitch + by;
        }
        let from = self.nearest(held);
        let to = self.nearest((held + by).clamp(0, 127));
        let degrees = (from.min(to)..from.max(to))
            .filter(|p| self.has(*p))
            .count() as i64;
        self.step(pitch, degrees * (to - from).signum())
    }
    pub fn title(self) -> String {
        format!("{} {}", ROOTS[self.root as usize], KINDS[self.kind].0)
    }
}

impl Workspace {
    /// The song's key, when it has one.
    pub(super) fn song_scale(&self) -> Option<Scale> {
        let p = &self.model["project"];
        let root = p["keyRoot"]
            .as_i64()
            .filter(|root| (0..12).contains(root))?;
        let word = s(&p["keyScale"]);
        let minor = p["keyQuality"] == "minor";
        let kind = KINDS
            .iter()
            .position(|k| !word.is_empty() && k.1 == word)
            .unwrap_or(usize::from(minor));
        Some(Scale { root, kind })
    }
    /// The scale notes must stay in. Drum Grid pads are not pitches, so never there.
    pub(super) fn scale_lock(&self) -> Option<Scale> {
        let on = yes(&self.model["project"]["keyLock"]) && !self.pads_on(self.track);
        self.song_scale().filter(|_| on)
    }
    fn pads_on(&self, track: i64) -> bool {
        rows(&self.model["pads"])
            .iter()
            .any(|p| p["gridPath"]["trackId"] == track)
    }
    /// Where a note placed on this row lands.
    pub(super) fn placed(&self, pitch: i64) -> i64 {
        self.scale_lock().map_or(pitch, |s| s.nearest(pitch))
    }
    fn stray_notes(&self, scale: Scale) -> Vec<V> {
        let chosen = &self.notes.selected;
        rows(&self.clip()["midiEvents"])
            .iter()
            .filter(|e| e["type"] == "note" && !scale.has(id(&e["note"])))
            .filter(|e| chosen.is_empty() || chosen.contains(&id(&e["id"])))
            .cloned()
            .collect()
    }
    /// The major or minor key that best fits every pitched part (Krumhansl-Kessler).
    fn heard_key(&self) -> Option<(i64, usize)> {
        const PROFILES: [[f64; 12]; 2] = [
            [
                6.35, 2.23, 3.48, 2.33, 4.38, 4.09, 2.52, 5.19, 2.39, 3.66, 2.29, 2.88,
            ],
            [
                6.33, 2.68, 3.52, 5.38, 2.60, 3.53, 2.54, 4.75, 3.98, 2.69, 3.34, 3.17,
            ],
        ];
        let mut heard = [0f64; 12];
        for c in rows(&self.model["clips"]) {
            let track = id(&c["trackId"]);
            let name = s(&find(&self.model["tracks"], track)["name"]).to_lowercase();
            let drums = ["drum", "perc", "kick", "snare", "hat", "tom", "cymbal"];
            if c["type"] != "midi" || self.pads_on(track) || drums.iter().any(|d| name.contains(d))
            {
                continue;
            }
            for note in rows(&c["notes"]) {
                heard[id(&note["note"]).rem_euclid(12) as usize] += n(&note["lengthBeats"]);
            }
        }
        let spread = |v: &[f64; 12]| {
            let mean = v.iter().sum::<f64>() / 12.;
            v.map(|x| x - mean)
        };
        let heard = spread(&heard);
        if heard.iter().all(|v| v.abs() < 1e-9) {
            return None;
        }
        let mut best = (f64::MIN, 0, 0);
        for (kind, profile) in PROFILES.iter().enumerate() {
            let profile = spread(profile);
            let size = profile.iter().map(|v| v * v).sum::<f64>().sqrt();
            for root in 0..12 {
                let score = (0..12)
                    .map(|i| heard[(i + root) % 12] * profile[i])
                    .sum::<f64>()
                    / size;
                if score > best.0 {
                    best = (score, root, kind);
                }
            }
        }
        Some((best.1 as i64, best.2))
    }
    pub(super) fn scale_action(&mut self, what: &str, k: i64) -> V {
        self.rebuild = true;
        self.status.clear();
        let current = self.song_scale();
        let lock = yes(&self.model["project"]["keyLock"]);
        let store = |root: i64, kind: usize, lock: bool| {
            let (_, word, _, minor) = KINDS[kind];
            op(
                "workspace.key",
                json!({"root":root,"quality":i64::from(minor),"scale":word,"lock":lock}),
            )
        };
        let kind = current.map_or(0, |s| s.kind);
        // Choosing a first key is asking for it, so the lock comes on with it.
        let on = lock || current.is_none();
        match what {
            "scaleOpen" => self.timeline_ui.scales = !self.timeline_ui.scales,
            "scaleShut" => self.timeline_ui.scales = false,
            "scaleRoot" if (0..12).contains(&k) => return store(k, kind, on),
            "scaleKind" if (k as usize) < KINDS.len() => {
                return store(current.map_or(0, |s| s.root), k as usize, on);
            }
            "scaleLock" => return current.map_or(V::Null, |s| store(s.root, s.kind, !lock)),
            "scaleNone" => return store(-1, 0, false),
            "scaleFind" => {
                let Some((root, kind)) = self.heard_key() else {
                    self.status = "There are no pitched MIDI notes to read a key from.".into();
                    return V::Null;
                };
                return store(root, kind, on);
            }
            "scaleFix" => {
                let Some(s) = current else {
                    return V::Null;
                };
                let mut notes = self.stray_notes(s);
                for e in &mut notes {
                    e["note"] = json!(s.nearest(id(&e["note"])));
                }
                self.timeline_ui.scales = false;
                return self.write_notes(notes, false);
            }
            _ => {}
        }
        V::Null
    }
    pub(super) fn scale_button(&self, b: &mut PageMarkup, x: i32) {
        let title = self.song_scale().map_or("Set key".into(), Scale::title);
        b.add(
            "scaleOpen",
            if self.scale_lock().is_some() {
                "lit"
            } else {
                "tab"
            },
            (x, self.h - 28, 142, 24),
            &title,
            "",
        );
    }
    pub(super) fn scale_menu(&self, b: &mut PageMarkup) {
        let current = self.song_scale();
        let (w, h) = (380.min(self.w), 296);
        let (x, y) = (168.min(self.w - w).max(0), (self.h - 34 - h).max(0));
        b.add("scaleShut", "", (0, 0, self.w, self.h), "", "");
        b.add("scalePanel", "sheet menu", (x, y, w, h), "", "");
        b.text("cap", (x + 14, y + 8, 200, 22), "SONG KEY");
        b.add(
            "scaleFind",
            "tab",
            (x + w - 124, y + 7, 112, 24),
            "Find from notes",
            "",
        );
        let cell = (w - 24) / 12;
        for (i, name) in ROOTS.iter().enumerate() {
            let class = if current.is_some_and(|s| s.root == i as i64) {
                "lit"
            } else {
                "switch"
            };
            let place = (x + 12 + i as i32 * cell, y + 36, cell - 3, 28);
            b.add(&format!("scaleRoot{i}"), class, place, name, "");
        }
        let column = (w - 24) / 3;
        for (i, (name, ..)) in KINDS.iter().enumerate() {
            let class = if current.is_some_and(|s| s.kind == i) {
                "menuRow on"
            } else {
                "menuRow"
            };
            let (col, row) = (i as i32 / 5, i as i32 % 5);
            let place = (x + 12 + col * column, y + 72 + row * 26, column - 4, 25);
            b.add(&format!("scaleKind{i}"), class, place, name, "");
        }
        b.rect("nohit rule", (x + 12, y + 209, w - 24, 1));
        let Some(scale) = current else {
            let hint = "Pick a key and new notes stay in it.";
            b.text("muted", (x + 14, y + 218, w - 28, 24), hint);
            return;
        };
        let pads = self.pads_on(self.track);
        b.toggle(
            "scaleLock",
            (x + 14, y + 216, w - 28, 28),
            yes(&self.model["project"]["keyLock"]),
        );
        let caption = if pads {
            "Keep notes in the scale (off for Drum Grid)"
        } else {
            "Keep notes in the scale"
        };
        b.text("nohit", (x + 14, y + 216, w - 80, 28), caption);
        let stray = if pads {
            0
        } else {
            self.stray_notes(scale).len()
        };
        if stray > 0 {
            let label = format!(
                "Move {stray} {} into the scale",
                if stray == 1 { "note" } else { "notes" }
            );
            b.button("scaleFix", (x + 12, y + 256, 208, 27), &label, false);
        } else {
            let hint = "Every note here is in the scale.";
            b.text(
                "muted",
                (x + 14, y + 256, 220, 27),
                if pads { "" } else { hint },
            );
        }
        b.add(
            "scaleNone",
            "tab",
            (x + w - 92, y + 256, 80, 27),
            "No key",
            "",
        );
    }
}

#[cfg(test)]
mod checks {
    use super::*;
    #[test]
    fn moves_by_degree_keep_chords_in_the_key() {
        let minor = Scale { root: 9, kind: 1 };
        assert_eq!(minor.nearest(61), 60);
        assert_eq!(minor.nearest(60), 60);
        // A minor to B diminished, then an exact octave.
        let up = |by| [57, 60, 64].map(|p| minor.shift(57, by, p));
        assert_eq!(up(2), [59, 62, 65]);
        assert_eq!(up(12), [69, 72, 76]);
        assert_eq!(up(0), [57, 60, 64]);
        // Moving in time alone leaves a passing note as written.
        assert_eq!(minor.shift(57, 0, 61), 61);
        let down = |by| [57, 60, 64].map(|p| minor.shift(57, by, p));
        assert_eq!(down(-2), [55, 59, 62]);
        for kind in 0..KINDS.len() {
            for root in 0..12 {
                let s = Scale { root, kind };
                assert!((0..128).all(|p| s.has(s.nearest(p)) && (0..128).contains(&s.nearest(p))));
            }
        }
    }
}
