// SPDX-License-Identifier: GPL-3.0-or-later
//! Several tracks at once: picking them, soloing them, folding kit parts away
//! and routing them through a shared track.
use super::*;
use view::PageMarkup;

/// A new shared effect starts quiet enough to sit behind the dry sound.
const SEND: f64 = 0.5;

fn batch(steps: Vec<V>) -> V {
    if steps.is_empty() {
        return V::Null;
    }
    op("batch.apply", json!({"steps":steps}))
}
fn set(track: i64, field: &str, on: bool) -> V {
    json!({"method":"tracks.update","params":{"trackId":track,(field):on}})
}

impl Workspace {
    fn soloed(&self) -> Vec<i64> {
        rows(&self.model["tracks"])
            .iter()
            .filter(|t| yes(&t["soloed"]))
            .map(|t| id(&t["id"]))
            .collect()
    }
    /// Keep the last solos, so one click can bring them back.
    pub(super) fn recall_solo(&mut self) {
        let now = self.soloed();
        if !now.is_empty() {
            self.timeline_ui.soloed = now;
        }
    }
    /// The transport's solo button and whether it is lit. None when nothing
    /// has been soloed yet.
    pub(super) fn solo_button(&self) -> Option<(String, bool)> {
        match self.soloed().len() {
            0 if self.timeline_ui.soloed.is_empty() => None,
            0 => Some(("Solo".into(), false)),
            n => Some((format!("Unsolo {n}"), true)),
        }
    }
    pub(super) fn solo_all(&self) -> V {
        let now = self.soloed();
        let on = now.is_empty();
        let list = if on { &self.timeline_ui.soloed } else { &now };
        batch(
            list.iter()
                .filter(|k| !find(&self.model["tracks"], **k).is_null())
                .map(|k| set(*k, "soloed", on))
                .collect(),
        )
    }
    /// Solo this track alone, or nothing if it already is.
    pub(super) fn solo_only(&self, track: i64) -> V {
        let now = self.soloed();
        let mut steps: Vec<V> = now
            .iter()
            .filter(|k| **k != track || now.len() == 1)
            .map(|k| set(*k, "soloed", false))
            .collect();
        if !now.contains(&track) {
            steps.push(set(track, "soloed", true));
        }
        batch(steps)
    }
    /// A switch on one picked track sets them all.
    pub(super) fn switch_picked(&self, track: i64, field: &str) -> Option<V> {
        let picked = &self.timeline_ui.picked;
        if picked.len() < 2 || !picked.contains(&track) {
            return None;
        }
        let on = !yes(&find(&self.model["tracks"], track)[field]);
        Some(batch(picked.iter().map(|k| set(*k, field, on)).collect()))
    }

    /// Ctrl adds or removes a track, Shift picks every row up to it.
    pub(super) fn pick_track(&mut self, k: i64, shift: bool) {
        self.rebuild = true;
        let from = self.track;
        let picked = &mut self.timeline_ui.picked;
        if picked.is_empty() && from >= 0 {
            picked.insert(from);
        }
        if !shift {
            if !picked.insert(k) {
                picked.remove(&k);
            }
            return;
        }
        let shown: Vec<i64> = self
            .row_layout()
            .list
            .iter()
            .filter(|r| r.lane.is_none())
            .filter_map(|r| r.track)
            .map(|i| id(&self.model["tracks"][i]["id"]))
            .collect();
        let at = |k| shown.iter().position(|v| *v == k);
        if let (Some(a), Some(z)) = (at(from), at(k)) {
            self.timeline_ui.picked = shown[a.min(z)..=a.max(z)].iter().copied().collect();
        }
    }
    fn bus_sources(&self) -> Vec<i64> {
        match self.timeline_ui.picked.len() {
            0 | 1 => vec![self.track],
            _ => rows(&self.model["tracks"])
                .iter()
                .map(|t| id(&t["id"]))
                .filter(|k| self.timeline_ui.picked.contains(k))
                .collect(),
        }
    }
    /// Sources that do not feed `bus` yet. It never feeds itself.
    fn unsent(&self, bus: i64) -> Vec<i64> {
        self.bus_sources()
            .into_iter()
            .filter(|k| {
                *k != bus
                    && !rows(&find(&self.model["tracks"], *k)["flowSends"])
                        .iter()
                        .any(|s| id(&s["target"]) == bus)
            })
            .collect()
    }
    pub(super) fn bus_menu(&self) -> Vec<(String, String)> {
        let count = self.bus_sources().len();
        let what = if count > 1 {
            format!("{count} tracks")
        } else {
            "track".into()
        };
        let mut menu = vec![];
        if count > 1 {
            menu.push(("busNew".into(), format!("Group {what} into a new bus")));
        }
        menu.push(("sendNew".into(), format!("Send {what} to a new effect bus")));
        for t in rows(&self.model["tracks"]) {
            let k = id(&t["id"]);
            if t["type"] == "aux" && menu.len() < 7 && !self.unsent(k).is_empty() {
                menu.push((
                    format!("sendTo{k}"),
                    format!("Send {what} to {}", s(&t["name"])),
                ));
            }
        }
        menu.push((
            format!("route{}", self.track),
            "Routing and send levels".into(),
        ));
        menu
    }
    pub(super) fn bus_action(&mut self, what: &str, k: i64) -> V {
        let sources = self.bus_sources();
        let named = |kind: &str| {
            let same = |t: &&V| s(&t["name"]).starts_with(kind);
            let n = rows(&self.model["tracks"]).iter().filter(same).count();
            format!("{kind} {}", n + 1)
        };
        let send = |track: i64, to: V| json!({"method":"sends.create","params":{"trackId":track,"destinationEndpointId":to,"level":SEND}});
        let request = match what {
            "busNew" => op(
                "tracks.group",
                json!({"trackIds":sources,"name":named("Bus")}),
            ),
            "sendNew" => {
                let create = json!({"method":"tracks.create","params":{"type":"aux","name":named("Effect bus")}});
                let mut steps = vec![create];
                steps.extend(
                    sources
                        .iter()
                        .map(|k| send(*k, json!({"$ref":"track:0.id"}))),
                );
                batch(steps)
            }
            _ => {
                return batch(
                    self.unsent(k)
                        .into_iter()
                        .map(|v| send(v, json!(format!("track:{k}"))))
                        .collect(),
                );
            }
        };
        self.timeline_ui.new_bus = true;
        request
    }
    /// Select a new bus and show its device chain, ready for an effect.
    pub(super) fn bus_ready(&mut self, reply: &V) -> V {
        let made = match s(&reply["op"]) {
            "tracks.group" => &reply["value"]["id"],
            "batch.apply" => &reply["value"]["results"][0]["id"],
            _ => return V::Null,
        };
        let Some(track) = made.as_i64() else {
            return V::Null;
        };
        if !std::mem::take(&mut self.timeline_ui.new_bus) {
            return V::Null;
        }
        self.timeline_ui.picked.clear();
        self.timeline_ui.lanes.reveal = Some(track);
        self.track = track;
        self.clip = -1;
        self.group.clear();
        self.show_chain();
        self.status = "Add effects to the new bus in its device chain.".into();
        input::select(Some(track), None)
    }
    /// The one place a track's devices are edited beside the arrangement.
    pub(super) fn show_chain(&mut self) {
        if self.board.role == shell::Role::Whole {
            self.docks.manager = true;
            self.docks.tab = 0;
        } else {
            self.board.forward.push("chainShow".into());
        }
    }

    /// Kit parts and extra plug-in outputs start folded into their source.
    fn folds_away(t: &V) -> bool {
        matches!(s(&t["type"]), "pad" | "multi_out")
    }
    /// Foldable parents by id, with the number of rows directly under each.
    pub(super) fn parents(&self) -> std::collections::HashMap<i64, (usize, bool)> {
        let mut out = std::collections::HashMap::new();
        for t in rows(&self.model["tracks"]) {
            if let Some(parent) = t["parentId"].as_i64().filter(|k| *k >= 0) {
                let entry = out.entry(parent).or_insert((0, false));
                entry.0 += 1;
                entry.1 |= Self::folds_away(t);
            }
        }
        for (k, (_, folded)) in &mut out {
            *folded ^= self.timeline_ui.lanes.flipped.contains(k);
        }
        out
    }
    /// Tracks with no row of their own, because a parent is folded.
    pub(super) fn hidden_tracks(&self) -> std::collections::HashSet<i64> {
        let parents = self.parents();
        let mut hidden = std::collections::HashSet::new();
        if !parents.values().any(|v| v.1) {
            return hidden;
        }
        let up: std::collections::HashMap<i64, i64> = rows(&self.model["tracks"])
            .iter()
            .filter_map(|t| Some((id(&t["id"]), t["parentId"].as_i64()?)))
            .collect();
        for &k in up.keys() {
            let mut at = k;
            // Bounded, so a damaged project cannot loop here.
            for _ in 0..32 {
                let Some(&parent) = up.get(&at).filter(|p| **p >= 0) else {
                    break;
                };
                if parents.get(&parent).is_some_and(|v| v.1) {
                    hidden.insert(k);
                    break;
                }
                at = parent;
            }
        }
        hidden
    }
    pub(super) fn fold_track(&mut self, k: i64) {
        let set = &mut self.timeline_ui.lanes.flipped;
        if !set.remove(&k) {
            set.insert(k);
        }
        self.scroll = self.scroll.min(self.row_layout().max);
        self.rebuild = true;
    }
    pub(super) fn fold_chip(
        &self,
        b: &mut PageMarkup,
        k: i64,
        at: (i32, i32),
        parent: (usize, bool),
    ) {
        // A lit chip says a part you cannot see is soloed or muted.
        let busy = parent.1
            && rows(&self.model["tracks"]).iter().any(|t| {
                t["parentId"].as_i64() == Some(k) && (yes(&t["soloed"]) || yes(&t["muted"]))
            });
        b.add(
            &format!("foldTrack{k}"),
            if busy { "hot" } else { "control" },
            (at.0, at.1, 39, 21),
            &parent.0.to_string(),
            "font-size:11px;padding-left:12px",
        );
        let ink = if busy { "#102822" } else { "#bfcfe3" };
        b.disclosure(at.0 + 10, at.1 + 10, !parent.1, ink);
    }
}
