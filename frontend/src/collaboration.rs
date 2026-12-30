// SPDX-License-Identifier: GPL-3.0-or-later
use super::*;
use view::PageMarkup;

impl Workspace {
    /// Leave a stub for each lane this window already holds, so that a long
    /// automation curve is not copied into every window on every edit.
    pub(super) fn thin_lanes(&self, next: &mut V) {
        let old: std::collections::HashMap<_, _> = rows(&self.model["lanes"])
            .iter()
            .map(|l| (id(&l["id"]), l))
            .collect();
        for lane in next["lanes"].as_array_mut().into_iter().flatten() {
            let k = id(&lane["id"]);
            if old.get(&k).is_some_and(|l| **l == *lane) {
                *lane = json!({"id":k,"retain":true});
            }
        }
        // Samples too. Copying a thousand of them to every window costs more than drawing.
        let old: std::collections::HashMap<_, _> = rows(&self.model["clips"])
            .iter()
            .filter(|c| c["type"] == "audio")
            .map(|c| (id(&c["id"]), c))
            .collect();
        for clip in next["clips"].as_array_mut().into_iter().flatten() {
            let k = id(&clip["id"]);
            if old.get(&k).is_some_and(|c| **c == *clip) {
                *clip = json!({"id":k,"retain":true});
            }
        }
    }
    fn retain_samples(&mut self, next: &mut V) {
        // A held gesture is checked against the old clips afterwards.
        let held = self.press.is_some() || self.editing.is_some();
        let Some(old) = self.model["clips"].as_array_mut() else {
            return;
        };
        let mut old: std::collections::HashMap<_, _> =
            old.iter_mut().map(|c| (id(&c["id"]), c)).collect();
        for clip in next["clips"].as_array_mut().into_iter().flatten() {
            if yes(&clip["retain"])
                && let Some(last) = old.get_mut(&id(&clip["id"]))
            {
                *clip = if held { last.clone() } else { last.take() };
            }
        }
    }
    fn retain_lanes(&mut self, next: &mut V) {
        // A held gesture is checked against the old lanes afterwards.
        let held = self.press.is_some();
        let Some(old) = self.model["lanes"].as_array_mut() else {
            return;
        };
        let mut old: std::collections::HashMap<_, _> =
            old.iter_mut().map(|l| (id(&l["id"]), l)).collect();
        for lane in next["lanes"].as_array_mut().into_iter().flatten() {
            if yes(&lane["retain"])
                && let Some(kept) = old.get_mut(&id(&lane["id"]))
            {
                *lane = if held { kept.clone() } else { kept.take() };
            }
        }
    }
    // A retained array belongs to the last delivered snapshot for this
    // particular window. Moving it avoids reparsing every note on every mix edit.
    pub(super) fn retain_events(&mut self, next: &mut V) {
        self.retain_lanes(next);
        self.retain_samples(next);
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
                "autoclip" | "localpoint" => {
                    let lane = id(&find(&self.model["automationClips"], k)["laneId"]);
                    ids.push(id(
                        &find(&self.model["lanes"], lane)["target"]["devicePath"]["trackId"],
                    ));
                }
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
                && (self.timeline_ui.lanes.open.is_empty()
                    || rows(&self.model["lanes"])
                        .iter()
                        .map(|l| (&l["id"], &l["target"]["devicePath"]["trackId"]))
                        .eq(rows(&next["lanes"])
                            .iter()
                            .map(|l| (&l["id"], &l["target"]["devicePath"]["trackId"]))))
        };
        if (self.parameter_draft.data.is_object() && name.starts_with("cfg"))
            || (self.plugins.data.is_object() && name.starts_with("plugin"))
            || (self.gain.visible && name.starts_with("gain"))
            || (self.indexer.open && name.starts_with("scan"))
        {
            return true;
        }
        match name {
            "clip" => {
                same("clips", k) && stable_rows() && self.group.iter().all(|&i| same("clips", i))
            }
            "note" | "pitch" | "value" | "expression" | "stretch" => same("clips", self.clip),
            "vol" | "pan" | "fader" | "mute" | "solo" | "arm" | "source" => {
                same("tracks", k) && stable_rows()
            }
            "point" | "curve" => {
                stable_rows() && same("lanes", k) && self.model["lanes"] == next["lanes"]
            }
            "autoclip" | "localpoint" => {
                stable_rows() && same("automationClips", k) && self.model["lanes"] == next["lanes"]
            }
            "heightTrack" | "autoGroup" => stable_rows() && same("tracks", k),
            "heightAuto" => stable_rows() && same("lanes", k),
            "agentProjects" | "jobsClose" | "jobsOutside" | "jobsPrev" | "jobsNext"
            | "jobsFolder" | "jobsListen" | "jobsStop" | "jobsOpen" | "agentJump"
            | "agentLocate" | "livePause" | "liveStop" | "liveAllow" | "liveResume" | "play"
            | "home" | "loop" | "click" | "signature" | "masterFader" | "masterPan"
            | "masterMute" | "scrollTime" | "scrollRows" => true,
            "page" | "menu" | "tempo" | "newtrack" | "samples" | "ost" | "miniScope"
            | "history" | "layouts" | "guide" | "plus" | "minus" | "step" | "studioTools"
            | "musicOpen" => true,
            "rename" => same("tracks", self.track),
            "renameclip" => same("clips", self.clip),
            "accept" | "cancelEdit" => self.compatible_field(next),
            _ => false,
        }
    }
    // These dialogs act on their own state alone, so a held button outlives a
    // project change. Losing it drops Cancel while an agent is committing.
    pub(super) fn dialog_press(&self) -> bool {
        let Some(p) = &self.press else { return false };
        [
            (self.notices.data.is_object(), "notice"),
            (self.models.data.is_object(), "model"),
            (self.controllers.data.is_object(), "ctl"),
            (self.clients.data.is_object(), "client"),
            (self.providers.is_object(), "provider"),
            (self.recent.data.is_object(), "recent"),
            (self.console.data.is_object(), "chat"),
        ]
        .iter()
        .find(|dialog| dialog.0)
        .is_some_and(|dialog| p.target.starts_with(dialog.1))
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
            Some("Sound name" | "Recording name") => true,
            Some("New track" | "Search" | "Commands" | "Controller number (0 - 127)") => true,
            _ => false,
        }
    }
    pub(super) fn agent_track(&self, tid: i64) -> bool {
        tid >= 0
            && !yes(&self.activity["refused"])
            && id(&self.activity["mode"]) == 0
            && (self.activity["track"] == tid
                || rows(&self.activity["tracks"]).iter().any(|v| *v == tid))
    }
    pub(super) fn agent_clip(&self, cid: i64) -> bool {
        cid >= 0
            && !yes(&self.activity["refused"])
            && id(&self.activity["mode"]) == 0
            && rows(&self.activity["clips"]).iter().any(|v| *v == cid)
    }
    pub(super) fn agent_destination(&self) -> Option<(usize, Option<f64>, bool)> {
        let tracks = rows(&self.model["tracks"]);
        let clip = rows(&self.model["clips"])
            .iter()
            .find(|c| self.agent_clip(id(&c["id"])));
        let index = tracks.iter().position(|t| {
            clip.map_or_else(
                || self.agent_track(id(&t["id"])),
                |c| c["trackId"] == t["id"],
            )
        })?;
        Some((
            index,
            clip.map(|c| n(&c["startBeat"])),
            clip.is_some_and(|c| c["view"] == "session"),
        ))
    }
    pub(super) fn locate_agent(&mut self) {
        let Some((index, beat, session)) = self.agent_destination() else {
            return;
        };
        if !self.docks.detached
            && (session || !matches!(self.page, Arrange | Mix) || self.docks.manager)
        {
            self.switch(if session { Session } else { Arrange });
        }
        if self.page == Arrange {
            self.reveal_track(index);
            if let Some(start) = beat {
                self.start = (start - self.bar()).max(0.);
            }
        } else if matches!(self.page, Session | Mix) {
            self.scroll = index.saturating_sub(1) as i32;
            if self.page == Session
                && session
                && let Some(slot) = rows(&self.model["session"]["slots"])
                    .iter()
                    .find(|slot| self.agent_clip(id(&slot["clipId"])))
                && let Some(scene) = rows(&self.model["session"]["scenes"])
                    .iter()
                    .position(|row| row["sceneIndex"] == slot["sceneIndex"])
            {
                self.side_scroll = scene.saturating_sub(1) as i32;
            }
        }
        self.rebuild = true;
    }
    // Labels and placement distinguish presence even without colour vision.
    pub(super) fn presence(
        &self,
        b: &mut PageMarkup,
        tid: i64,
        right: i32,
        y: i32,
        compact: bool,
    ) -> i32 {
        if !self.activity.is_object() {
            return 0;
        }
        let mut offset = 0;
        for (on, label, short, class, w) in [
            (self.agent_track(tid), "AGENT", "A", "agentBadge nohit", 51),
            (self.track == tid, "YOU", "Y", "youBadge nohit", 36),
        ] {
            if on {
                let width = if compact { 16 } else { w };
                offset += width;
                b.add(
                    "",
                    class,
                    (right - offset, y, width, 16),
                    if compact { short } else { label },
                    "",
                );
                offset += 4;
            }
        }
        offset
    }
    pub(super) fn agent_inspector(&self, b: &mut PageMarkup, x: i32, top: i32) -> i32 {
        let Some((idx, beat, session)) = self.agent_destination() else {
            return top;
        };
        if self.h - top < 218 || self.side() < 222 {
            return top;
        }
        let track = &self.model["tracks"][idx];
        let label = s(&self.activity["client"]);
        let title = if label.is_empty() {
            "Live edits"
        } else {
            label
        };
        b.add("","nohit",(x,top,205,116),"","background:linear-gradient(110deg,#31284d,#211e35);border:1px solid #635084;border-radius:7px");
        b.add(
            "",
            "agentBadge nohit",
            (x + 10, top + 10, 52, 17),
            "AGENT",
            "",
        );
        b.text("title agentInfo", (x + 70, top + 6, 124, 25), title);
        b.add(
            "",
            "nohit",
            (x + 10, top + 37, 185, 20),
            s(&self.activity["operation"]),
            "color:#dabfff;font-weight:600",
        );
        b.text(
            "title agentInfo",
            (x + 10, top + 58, 185, 22),
            &format!("{:02}   {}", idx + 1, s(&track["name"])),
        );
        let count = rows(&self.activity["tracks"]).len();
        let caption = if count > 1 {
            format!("{count} tracks")
        } else if session {
            "Session".to_owned()
        } else if let Some(start) = beat {
            format!("Bar {}", (start / self.bar()).floor() as i64 + 1)
        } else {
            "Mixer".to_owned()
        };
        b.text("muted agentInfo", (x + 10, top + 84, 97, 23), &caption);
        b.add(
            "agentJump",
            "agentFind",
            (x + 111, top + 82, 84, 25),
            "Locate",
            "",
        );
        top + 133
    }
    pub(super) fn draw_activity(&self, b: &mut PageMarkup) {
        let (w, h) = (self.w, self.h);
        let mode = id(&self.activity["mode"]);
        let (badge, action, title) = match mode {
            0 if yes(&self.activity["refused"]) => ("PROTECTED", "livePause", "Pause"),
            0 => ("AGENT", "livePause", "Pause"),
            1 => ("PAUSED", "liveResume", "Resume"),
            2 => ("STOPPED", "liveAllow", "Allow edits"),
            _ => ("PROTECTED", "liveAllow", "Allow edits"),
        };
        let x = if self.roll_tools() && !self.chrome() {
            self.roll_end()
        } else if matches!(self.page, Arrange | Notes) && !self.chrome() {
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
        let active = mode == 0 && !yes(&self.activity["refused"]);
        let locate = self.agent_destination().is_some()
            && (!self.docks.detached || matches!(self.page, Arrange | Session | Mix));
        let badge_w = if active { 62 } else { 92 };
        let left = x + badge_w + 10;
        b.add(
            "",
            if active {
                "agentBadge nohit"
            } else {
                "agentPaused nohit"
            },
            (x, h - 25, badge_w, 19),
            badge,
            "",
        );
        let client = s(&self.activity["client"]);
        let op = s(&self.activity["operation"]);
        let target = find(&self.model["tracks"], id(&self.activity["track"]));
        let detail = if !self.status.is_empty() {
            self.status.clone()
        } else if !active || op.is_empty() {
            s(&self.activity["activity"]).to_string()
        } else {
            [client, op, s(&target["name"])]
                .into_iter()
                .filter(|v| !v.is_empty())
                .collect::<Vec<_>>()
                .join("    /    ")
        };
        let end = at - if locate { 72 } else { 5 };
        if locate
            && end - left < 125
            && self.status.is_empty()
            && let Some((idx, _, _)) = self.agent_destination()
        {
            b.add(
                "agentLocate",
                "agentFind",
                (left, h - 28, at - left - 6, 24),
                &format!("Locate track {:02}", idx + 1),
                "",
            );
            b.button(action, (at, h - 28, 75, 24), title, mode != 0);
            b.button("liveStop", (at + 80, h - 28, 57, 24), "Stop", false);
            return;
        }
        if locate {
            b.add(
                "agentLocate",
                "agentFind",
                (at - 71, h - 28, 65, 24),
                "Locate",
                "",
            );
        }
        b.text("title", (left, h - 31, end - left - 4, 31), &detail);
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
