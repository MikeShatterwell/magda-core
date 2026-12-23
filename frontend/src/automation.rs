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
                    ("laneBezier", "Smooth (bezier)"),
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
        let warns = |key: &str| {
            matches!(
                key,
                "laneDrop" | "laneRemove" | "laneClear" | "laneDelete" | "laneConfirm"
            )
        };
        let first_warning = choices.iter().position(|(key, _)| warns(key));
        let h = choices.len() as i32 * 29 + 12 + if first_warning.is_some() { 9 } else { 0 };
        let curve = matches!(m.kind.as_str(), "point" | "localpoint")
            .then(|| self.curve_points(m.kind == "localpoint", m.id))
            .and_then(|points| points.get(m.point).map(|p| s(&p["curve"]).to_owned()));
        let current = curve.map(|curve| match curve.as_str() {
            "step" => "laneStep",
            "bezier" => "laneBezier",
            "hard_corner" => "laneCorner",
            _ => "laneLinear",
        });
        let left = x.clamp(4, (self.w - 244).max(4));
        let top = y.clamp(4, (self.h - h - 6).max(4));
        b.add("dismiss", "", (0, 0, self.w, self.h), "", "");
        b.add("laneMenu", "sheet menu", (left, top, 238, h), "", "");
        for (i, (key, title)) in choices.iter().enumerate() {
            let below = first_warning.is_some_and(|k| i >= k);
            let y = top + 6 + i as i32 * 29 + if below { 9 } else { 0 };
            if first_warning == Some(i) && i > 0 {
                b.rect("nohit rule", (left + 10, y - 5, 218, 1));
            }
            let on = current == Some(*key);
            b.add(
                key,
                if warns(key) {
                    "menuRow warn"
                } else if on {
                    "menuRow on"
                } else {
                    "menuRow"
                },
                (left + 6, y, 226, 28),
                title,
                "",
            );
            let hint = match *key {
                "laneDrop" => "Alt + click",
                "laneValue" => "Double-click",
                _ => "",
            };
            b.text("menuKey", (left + 130, y, 95, 28), hint);
        }
    }
    fn edit_point(&self, key: &str, value: Option<f64>) -> V {
        let m = &self.lane_menu;
        let region = m.kind == "localpoint";
        let mut points = self.curve_points(region, m.id);
        let Some(point) = points.get_mut(m.point) else {
            return V::Null;
        };
        if let Some(value) = value {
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
            // Choosing a plain line straightens one that was bent.
            if key == "laneLinear" {
                point.as_object_mut().unwrap().remove("tension");
                if point["shape"].is_array() {
                    point["shape"][2] = json!(0.);
                    point["shape"][3] = json!(0.);
                }
            }
        }
        self.write_curve(region, m.id, points)
    }
    /// The point under the pointer, read in its target's units.
    pub(super) fn point_hint(&self) -> Option<String> {
        let (what, key) = input::split(&self.nav.hover);
        let region = what == "localpoint";
        let i: usize = self.nav.hover.split('_').nth(1)?.parse().ok()?;
        let points = self.curve_points(region, key);
        let point = points.get(i)?;
        let start = if region {
            n(&find(&self.model["automationClips"], key)["startBeat"])
        } else {
            0.
        };
        Some(format!(
            "{}   {}",
            curves::reading(self.curve_lane(region, key), n(&point["value"])),
            self.position_text(start + n(&point["beatPosition"]), self.bar())
        ))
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
            _ if field.starts_with("Point value") => {
                let lane = self.curve_lane(self.lane_menu.kind == "localpoint", k);
                curves::typed(lane, text).map_or(V::Null, |v| self.edit_point("", Some(v)))
            }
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
                let lane = self.curve_lane(self.lane_menu.kind == "localpoint", k);
                self.editing = Some(match key {
                    "laneValue" => format!("Point value ({})", curves::range(lane)),
                    "laneLength" => "Loop length (beats)".into(),
                    _ => "Region name".into(),
                });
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
