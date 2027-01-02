// SPDX-License-Identifier: GPL-3.0-or-later
//! What MAGDA has worked out about sample files: length, waveform and note.
use super::*;
use std::collections::HashMap;

const NAMES: [&str; 12] = [
    "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B",
];
/// A note by name, counting C3 as 60 like the rest of MAGDA, and the cents beside it.
pub(super) fn spell(note: f64) -> (String, i64) {
    let near = note.round() as i64;
    let name = NAMES[near.rem_euclid(12) as usize];
    let cents = ((note - near as f64) * 100.).round() as i64;
    (format!("{name}{}", near.div_euclid(12) - 2), cents)
}
pub(super) fn spell_fully(note: f64) -> String {
    match spell(note) {
        (name, 0) => name,
        (name, cents) => format!("{name} {cents:+} ct"),
    }
}
pub(super) fn length(seconds: f64) -> String {
    match seconds {
        s if s <= 0. => String::new(),
        s if s < 1. => format!("{:.0} ms", s * 1000.),
        s if s < 60. => format!("{s:.1} s"),
        s => format!("{}:{:02}", s as i64 / 60, s as i64 % 60),
    }
}
/// The key a file name states, short enough for a list: "A minor" is "Am".
fn stated(row: &V) -> Option<(i64, String)> {
    let named = s(&row["named"]);
    let (root, scale) = named.split_once(' ').unwrap_or((named, ""));
    let pitch = NAMES.iter().position(|v| *v == root)? as i64;
    let minor = if scale == "minor" { "m" } else { "" };
    Some((pitch, format!("{root}{minor}")))
}
/// The note in a list, and whether it was heard in the sound or only read from the name.
pub(super) fn tag(row: &V) -> Option<(String, bool)> {
    match row["note"].as_f64() {
        Some(note) => Some((spell(note).0, true)),
        None => stated(row).map(|v| (v.1, false)),
    }
}
pub(super) fn fits(row: &V, scale: Option<scales::Scale>) -> bool {
    let pitch = row["note"]
        .as_f64()
        .map(|v| v.round() as i64)
        .or_else(|| stated(row).map(|v| v.0));
    scale.zip(pitch).is_some_and(|(scale, p)| scale.has(p))
}

#[derive(Default)]
pub(super) struct Sounds {
    known: HashMap<String, V>,
}
impl Sounds {
    fn key(path: &str) -> String {
        path.replace('\\', "/").to_lowercase()
    }
    pub fn get(&self, path: &V) -> &V {
        self.known.get(&Self::key(s(path))).unwrap_or(&V::Null)
    }
    pub fn receive(&mut self, items: &mut V) {
        if self.known.len() > 20_000 {
            self.known.clear();
        }
        if let Some(items) = items.as_array_mut() {
            for item in items.drain(..) {
                self.known.insert(Self::key(s(&item["path"])), item);
            }
        }
    }
}
impl Workspace {
    pub(super) fn sounds_arrived(&mut self, mut data: V) {
        self.sounds.receive(&mut data["items"]);
        let scale = self.song_scale();
        self.library.refresh(&self.sounds, scale);
        self.kit_refresh();
        self.rebuild |= self.library.open || self.kit_shown() || self.page == Browser;
    }
}
