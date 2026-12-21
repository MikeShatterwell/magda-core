// SPDX-License-Identifier: GPL-3.0-or-later
use super::*;
use view::PageMarkup;

impl Workspace {
    // A retained array belongs to the last delivered snapshot for this
    // particular window. Moving it avoids reparsing every note on every mix edit.
    pub(super) fn retain_events(&mut self, next: &mut V) {
        let Some(incoming) = next["clips"].as_array_mut() else {
            return;
        };
        if !incoming.iter().any(|c| yes(&c["retainMidi"])) {
            return;
        }
        let Some(previous) = self.model["clips"].as_array_mut() else {
            return;
        };
        let positions: std::collections::HashMap<_, _> = previous
            .iter()
            .enumerate()
            .map(|(i, c)| (id(&c["id"]), i))
            .collect();
        for clip in incoming {
            if !yes(&clip["retainMidi"]) {
                continue;
            }
            let Some(&i) = positions.get(&id(&clip["id"])) else {
                continue;
            };
            let old = &mut previous[i];
            if let Some(obj) = clip.as_object_mut() {
                obj.remove("retainMidi");
            }
            for field in ["notes", "midiEvents"] {
                // Held gestures compare the old clip with the new one before
                // rebasing, so retain those originals until validation.
                clip[field] = if self.press.is_some()
                    && (self.clip == id(&clip["id"])
                        || self.group.contains(&id(&clip["id"]))
                        || self
                            .press
                            .as_ref()
                            .is_some_and(|p| input::split(&p.target).1 == id(&clip["id"])))
                {
                    old[field].clone()
                } else {
                    old[field].take()
                };
            }
        }
    }

    // Only live commits from this project can advance a held gesture. Unknown
    // revisions still take the conservative cancellation path.
    pub(super) fn concurrent(&self, next: &V) -> bool {
        let delta = id(&next["revision"]).checked_sub(id(&self.model["revision"]));
        delta.is_some_and(|d| d > 0)
            && next["agentCommits"]
                .as_i64()
                .and_then(|c| c.checked_sub(self.model["agentCommits"].as_i64().unwrap_or(0)))
                == delta
            && self.model["project"]["open"] == next["project"]["open"]
            && self.model["project"]["path"] == next["project"]["path"]
    }
    pub(super) fn edit_tracks(&self) -> Vec<i64> {
        let mut ids = vec![];
        if let Some(p) = &self.press {
            let (name, k) = input::split(&p.target);
            match name {
                "clip" => {
                    ids.push(id(&find(&self.model["clips"], k)["trackId"]));
                    if self.group.contains(&k) {
                        for &other in &self.group {
                            ids.push(id(&find(&self.model["clips"], other)["trackId"]));
                        }
                    }
                }
                "vol" | "pan" | "fader" | "track" | "lane" | "mute" | "solo" | "arm" => ids.push(k),
                "note" | "pitch" | "value" | "expression" | "waveCanvas" | "wavePoint"
                | "param" | "zoneBox" | "seqStep" => ids.push(self.track),
                "point" | "curve" => ids.push(id(
                    &find(&self.model["lanes"], k)["target"]["devicePath"]["trackId"],
                )),
                _ => {}
            }
        }
        if matches!(
            self.editing.as_deref(),
            Some("Track name" | "Clip name" | "Sample zone value" | "Parameter value")
        ) {
            ids.push(self.track);
        }
        ids.retain(|v| *v >= 0);
        ids.sort_unstable();
        ids.dedup();
        ids
    }
    pub(super) fn compatible_press(&self, next: &V) -> bool {
        let Some(p) = &self.press else { return false };
        let (name, k) = input::split(&p.target);
        let same = |key: &str, i| {
            let before = find(&self.model[key], i);
            !before.is_null() && before == find(&next[key], i)
        };
        // A move uses the row under the pointer. Inserting or reordering
        // tracks above that row would silently retarget the drop.
        let stable_rows = || {
            rows(&self.model["tracks"])
                .iter()
                .enumerate()
                .all(|(i, t)| t["id"] == next["tracks"][i]["id"])
        };
        match name {
            "clip" => {
                same("clips", k) && stable_rows() && self.group.iter().all(|&i| same("clips", i))
            }
            "note" | "pitch" | "value" | "expression" => same("clips", self.clip),
            "vol" | "pan" | "fader" | "mute" | "solo" | "arm" => same("tracks", k) && stable_rows(),
            "point" | "curve" => same("lanes", k) && self.model["lanes"] == next["lanes"],
            "livePause" | "liveStop" | "liveAllow" | "liveResume" | "play" | "home" | "loop"
            | "scrollTime" | "scrollRows" => true,
            "page" | "menu" | "tempo" | "newtrack" | "samples" | "ost" | "miniScope"
            | "monitorOpen" | "history" | "layouts" | "guide" | "plus" | "minus" | "step"
            | "studioTools" | "musicOpen" => true,
            "rename" => same("tracks", self.track),
            "renameclip" => same("clips", self.clip),
            "accept" | "cancelEdit" => self.compatible_field(next),
            _ => false,
        }
    }
    pub(super) fn compatible_field(&self, next: &V) -> bool {
        match self.editing.as_deref() {
            Some("Track name") => {
                !self.track().is_null()
                    && self.track()["name"] == find(&next["tracks"], self.track)["name"]
            }
            Some("Clip name") => {
                !self.clip().is_null()
                    && self.clip()["name"] == find(&next["clips"], self.clip)["name"]
            }
            Some("Tempo (20 - 400 BPM)") => {
                self.model["project"]["tempo"] == next["project"]["tempo"]
            }
            Some("Marker name") => {
                find(&self.model["markers"], self.marker) == find(&next["markers"], self.marker)
            }
            Some("New track" | "Search" | "Commands" | "Controller number (0 - 127)") => true,
            _ => false,
        }
    }
    pub(super) fn draw_activity(&self, b: &mut PageMarkup) {
        let (w, h) = (self.w, self.h);
        let mode = id(&self.activity["mode"]);
        let (badge, action, title) = match mode {
            0 => ("LIVE EDITS", "livePause", "Pause"),
            1 => ("PAUSED", "liveResume", "Resume"),
            2 => ("STOPPED", "liveAllow", "Allow edits"),
            _ => ("PROTECTED", "liveAllow", "Allow edits"),
        };
        let x = if matches!(self.page, Arrange | Notes) {
            170
        } else {
            12
        };
        let end = w - if self.page == Arrange && w >= 965 {
            370
        } else {
            108
        };
        let at = end - if mode < 2 { 140 } else { 95 };
        let accent = if mode == 0 { "#74e8ce" } else { "#ffb678" };
        b.add(
            "",
            "nohit",
            (x, h - 19, 7, 7),
            "",
            &format!("background:{accent};border-radius:50%"),
        );
        b.add(
            "",
            "cap nohit",
            (x + 14, h - 31, 93, 31),
            badge,
            &format!("color:{accent}"),
        );
        let msg = if self.status.is_empty() {
            s(&self.activity["activity"])
        } else {
            &self.status
        };
        b.text("title", (x + 109, h - 31, at - x - 117, 31), msg);
        b.button(
            action,
            (at, h - 28, if mode < 2 { 75 } else { 92 }, 24),
            title,
            mode != 0,
        );
        if mode < 2 {
            b.button("liveStop", (at + 80, h - 28, 57, 24), "Stop", false);
        }
    }
}
