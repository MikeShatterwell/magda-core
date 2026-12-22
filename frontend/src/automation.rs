// SPDX-License-Identifier: GPL-3.0-or-later
use super::*;
use view::PageMarkup;

#[derive(Default)]
pub(super) struct LaneMenu {
    kind: String,
    id: i64,
    point: usize,
    pending: Option<V>,
}
impl Workspace {
    pub(super) fn lane_menu(&mut self, what: &str, key: i64, target: &str, x: i32, y: i32) {
        self.timeline_ui.lanes.menu = true;
        self.lane_menu = LaneMenu {
            kind: what.into(),
            id: key,
            point: target
                .split('_')
                .nth(1)
                .and_then(|v| v.parse().ok())
                .unwrap_or(0),
            pending: None,
        };
        self.context = Some((x, y));
        self.rebuild = true;
    }
    pub(super) fn lane_choices(&self, b: &mut PageMarkup, x: i32, y: i32) {
        let m = &self.lane_menu;
        let mut choices = vec![];
        if m.pending.is_some() {
            choices.extend([("laneCancel", "Cancel"), ("laneConfirm", "Confirm removal")]);
        } else {
            match m.kind.as_str() {
                "newlane" => {
                    choices.extend([
                        ("laneCreate0", "Track volume"),
                        ("laneCreate1", "Track pan"),
                        ("laneCreate2", "Project tempo"),
                        ("laneCreate3", "Volume regions"),
                        ("laneCreate4", "Pan regions"),
                        ("laneCreate5", "Tempo regions"),
                    ]);
                    if self.page == Arrange {
                        choices.retain(|(key, _)| !matches!(*key, "laneCreate2" | "laneCreate5"));
                    }
                }
                "autoclip" => {
                    let c = find(&self.model["automationClips"], m.id);
                    choices.extend([
                        ("laneRename", "Rename region"),
                        ("laneCopy", "Duplicate region"),
                        (
                            "laneLoop",
                            if yes(&c["looping"]) {
                                "Disable loop"
                            } else {
                                "Loop region"
                            },
                        ),
                        ("laneLength", "Loop length in beats"),
                        ("laneRemove", "Remove region..."),
                    ]);
                }
                "point" | "localpoint" => choices.extend([
                    ("laneValue", "Enter exact value"),
                    ("laneLinear", "Linear"),
                    ("laneStep", "Step"),
                    ("laneBezier", "Bezier"),
                    ("laneCorner", "Hard corner"),
                    ("laneDrop", "Delete point"),
                ]),
                _ => {
                    if find(&self.model["lanes"], m.id)["type"] == "absolute" {
                        choices.push(("laneClear", "Clear all points..."));
                    }
                    choices.extend([
                        (
                            "laneFold",
                            if self.page == Arrange {
                                "Hide track automation"
                            } else {
                                "Fold lanes"
                            },
                        ),
                        ("laneDelete", "Remove lane and regions..."),
                    ]);
                }
            }
        }
        let h = choices.len() as i32 * 34 + 12;
        let left = x.clamp(4, (self.w - 244).max(4));
        let top = y.clamp(4, (self.h - h - 6).max(4));
        b.add(
            "dismiss",
            "",
            (0, 0, self.w, self.h),
            "",
            "background:#080d1455",
        );
        b.add("laneMenu", "sheet", (left, top, 238, h), "", "");
        for (i, (key, title)) in choices.iter().enumerate() {
            b.add(
                key,
                if *key == "laneConfirm" {
                    "danger"
                } else {
                    "item"
                },
                (left + 6, top + 6 + i as i32 * 34, 226, 31),
                title,
                "",
            );
        }
    }
    fn edit_point(&self, key: &str, value: Option<f64>) -> V {
        let m = &self.lane_menu;
        let local = m.kind == "localpoint";
        let data = find(
            &self.model[if local { "automationClips" } else { "lanes" }],
            m.id,
        );
        let mut points: Vec<_> = rows(&data["points"])
            .iter()
            .map(
                |p| json!({"beatPosition":p["beatPosition"],"value":p["value"],"curve":p["curve"]}),
            )
            .collect();
        let Some(point) = points.get_mut(m.point) else {
            return V::Null;
        };
        if let Some(value) = value {
            if !(0.0..=1.0).contains(&value) {
                return V::Null;
            }
            point["value"] = json!(value);
        } else if key == "laneDrop" {
            points.remove(m.point);
        } else {
            point["curve"] = json!(match key {
                "laneStep" => "step",
                "laneBezier" => "bezier",
                "laneCorner" => "hard_corner",
                _ => "linear",
            });
        }
        if local {
            op(
                "automation.updateClip",
                json!({"clipId":m.id,"points":points}),
            )
        } else {
            op(
                "automation.setPoints",
                json!({"laneId":m.id,"points":points}),
            )
        }
    }
    pub(super) fn lane_submit(&self, field: &str, text: &str) -> V {
        let k = self.lane_menu.id;
        match field {
            "Region name" if !text.is_empty() => {
                op("automation.updateClip", json!({"clipId":k,"name":text}))
            }
            "Loop length (beats)" => text
                .parse::<f64>()
                .ok()
                .filter(|x| x.is_finite() && *x >= 0.1)
                .map_or(V::Null, |x| {
                    op(
                        "automation.updateClip",
                        json!({"clipId":k,"loopLengthBeats":x}),
                    )
                }),
            "Point value (0 - 1)" => text
                .parse()
                .ok()
                .map_or(V::Null, |v| self.edit_point("", Some(v))),
            _ => V::Null,
        }
    }
    pub(super) fn lane_action(&mut self, key: &str, i: i64) -> V {
        let k = self.lane_menu.id;
        match key {
            "laneCreate" if (0..6).contains(&i) => {
                let kind = ["track_volume", "track_pan", "tempo"][i as usize % 3];
                let path = if kind == "tempo" {
                    V::Null
                } else if self.track >= 0 {
                    json!({"trackId":self.track,"section":"fx","trackLevel":true,"topLevelDeviceId":null,"steps":[]})
                } else {
                    self.status = "Select a track first.".into();
                    return V::Null;
                };
                self.folded = false;
                if kind != "tempo" {
                    self.timeline_ui.lanes.closed.remove(&self.track);
                    if self.page == Arrange {
                        self.timeline_ui.lanes.open.insert(self.track);
                    }
                }
                return op(
                    "automation.createLane",
                    json!({"type":if i>=3{"clip_based"}else{"absolute"},"target":{"kind":kind,"devicePath":path,"parameterIndex":-1,"modId":-1,"modParameterIndex":-1,"sendBusIndex":-1}}),
                );
            }
            "laneFold" if self.page == Arrange => {
                let lane = find(&self.model["lanes"], k);
                self.timeline_ui
                    .lanes
                    .open
                    .remove(&id(&lane["target"]["devicePath"]["trackId"]));
            }
            "laneFold" => self.folded = true,
            "laneDelete" | "laneClear" | "laneRemove" => {
                self.lane_menu.pending = Some(match key {
                    "laneRemove" => op("automation.deleteClip", json!({"clipId":k})),
                    "laneClear" => op("automation.clearLane", json!({"laneId":k})),
                    _ => op("automation.deleteLane", json!({"laneId":k})),
                });
                self.context = Some((self.w / 2 - 120, self.h / 2 - 45));
            }
            "laneConfirm" => return self.lane_menu.pending.take().unwrap_or(V::Null),
            "laneCancel" => self.lane_menu.pending = None,
            "laneCopy" => return op("automation.duplicateClip", json!({"clipId":k})),
            "laneLoop" => {
                return op(
                    "automation.updateClip",
                    json!({"clipId":k,"looping":!yes(&find(&self.model["automationClips"],k)["looping"])}),
                );
            }
            "laneValue" | "laneLength" | "laneRename" => {
                self.editing = Some(
                    match key {
                        "laneValue" => "Point value (0 - 1)",
                        "laneLength" => "Loop length (beats)",
                        _ => "Region name",
                    }
                    .into(),
                );
                self.query.clear();
            }
            "laneLinear" | "laneStep" | "laneBezier" | "laneCorner" | "laneDrop" => {
                return self.edit_point(key, None);
            }
            _ => {}
        }
        V::Null
    }
}
