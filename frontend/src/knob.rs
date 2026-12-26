// SPDX-License-Identifier: GPL-3.0-or-later
//! The menu a right-click opens on any knob, slider or fader, and showing what it automated.
use super::*;

pub(super) struct Knob {
    name: String,
    /// What the host automates.
    target: V,
    /// Its place in the device's controls. A track's volume and pan have none.
    param: Option<usize>,
}

impl Workspace {
    /// The control under a right-click, if the project can automate it.
    pub(super) fn knob_at(&self, what: &str, k: i64) -> Option<Knob> {
        match what {
            "param" | "rackValue" | "rackReset" | "rackAuto" => {
                let k = usize::try_from(k).ok()?;
                let p = self.params.get(k).filter(|_| self.device.is_object())?;
                Some(Knob {
                    name: s(&p["name"]).into(),
                    target: json!({"kind":"plugin_param","devicePath":self.device,"parameterIndex":p["index"]}),
                    param: Some(k),
                })
            }
            "vol" | "mixGain" | "fader" | "pan" => {
                let t = find(&self.model["tracks"], k);
                let (kind, label) = if what == "pan" {
                    ("track_pan", "pan")
                } else {
                    ("track_volume", "volume")
                };
                t.is_object().then(|| Knob {
                    name: format!("{} {label}", s(&t["name"])),
                    target: json!({"kind":kind,"trackId":k}),
                    param: None,
                })
            }
            _ => None,
        }
    }
    fn knob_lane(&self, knob: &Knob) -> bool {
        let t = &knob.target;
        rows(&self.model["lanes"]).iter().any(|l| {
            let at = &l["target"];
            at["kind"] == t["kind"]
                && if knob.param.is_some() {
                    at["devicePath"] == t["devicePath"]
                        && at["parameterIndex"] == t["parameterIndex"]
                } else {
                    at["devicePath"]["trackId"] == t["trackId"]
                }
        })
    }
    pub(super) fn knob_menu(&self, knob: &Knob) -> Vec<(String, String)> {
        let lane = if self.knob_lane(knob) {
            "Show its automation"
        } else {
            "Automate the whole song"
        };
        let mut list = vec![
            ("", knob.name.as_str()),
            ("knobClip", "Create automation clip"),
            ("knobLane", lane),
        ];
        if knob.param.is_some() {
            list.extend([
                ("knobValue", "Type a value"),
                ("knobReset", "Reset to default"),
            ]);
        }
        list.into_iter()
            .map(|(key, title)| (key.into(), title.into()))
            .collect()
    }
    pub(super) fn knob_action(&mut self, what: &str, knob: Knob) -> V {
        match (what, knob.param) {
            ("knobValue", Some(k)) => return self.rack_action("rackValue", k),
            ("knobReset", Some(k)) => return self.rack_action("rackReset", k),
            ("knobClip" | "knobLane", _) => {}
            _ => return V::Null,
        }
        // A separate window leaves the main one to show the lane.
        if self.page != Arrange && !self.docks.detached {
            self.switch(Arrange);
        }
        let mut args = knob.target;
        args["lane"] = json!(what == "knobLane");
        op("workspace.automate", args)
    }
    /// Open, and scroll to, the lane the host last created or was asked for.
    pub(super) fn show_automation(&mut self) {
        let Some((lane, beat)) = self.timeline_ui.lanes.show else {
            return;
        };
        let Some(index) = rows(&self.model["lanes"])
            .iter()
            .position(|l| id(&l["id"]) == lane)
        else {
            return;
        };
        let track = id(&self.model["lanes"][index]["target"]["devicePath"]["trackId"]);
        self.timeline_ui.lanes.open.insert(track);
        self.timeline_ui.lanes.closed.remove(&track);
        if !matches!(self.page, Arrange | Automation) {
            return;
        }
        self.timeline_ui.lanes.show = None;
        self.folded = false;
        // Unfold whatever the track is folded into. Bounded against a damaged project.
        let mut at = track;
        for _ in 0..32 {
            at = match find(&self.model["tracks"], at)["parentId"].as_i64() {
                Some(parent) if parent >= 0 => parent,
                _ => break,
            };
            if self.parents().get(&at).is_some_and(|v| v.1) {
                self.fold_track(at);
            }
        }
        let layout = self.row_layout();
        if let Some(row) = layout.list.iter().find(|r| r.lane == Some(index))
            && (row.y < view::GRID || row.y + row.h > self.bottom())
        {
            let middle = row.y + row.h / 2 - (view::GRID + self.bottom()) / 2;
            self.scroll = (self.scroll.min(layout.max) + middle).clamp(0, layout.max);
        }
        let shown = (self.end() - self.left()) as f64 / self.zoom;
        if beat >= 0. && !(self.start..self.start + shown * 0.9).contains(&beat) {
            self.start = (beat - self.bar()).max(0.);
        }
        self.rebuild = true;
    }
}
