// SPDX-License-Identifier: GPL-3.0-or-later
use super::*;
use view::PageMarkup;

#[derive(Default)]
pub(super) struct SessionTarget {
    scene: i64,
    track: Option<i64>,
    clip: Option<i64>,
    confirm: bool,
}
const QUANTIZE: [&str; 9] = [
    "none", "8_bars", "4_bars", "2_bars", "1_bar", "1/2", "1/4", "1/8", "1/16",
];
const FOLLOW: [&str; 6] = ["none", "next", "previous", "random", "stop", "again"];
fn cycle<'a>(current: &V, options: &[&'a str]) -> &'a str {
    options[options
        .iter()
        .position(|v| current == v)
        .map_or(0, |n| (n + 1) % options.len())]
}
impl Workspace {
    pub(super) fn performance_menu(&mut self, what: &str, k: i64, target: &str, x: i32, y: i32) {
        let slots = rows(&self.model["session"]["slots"]);
        let index = match what {
            "slot" => target
                .split('_')
                .nth(1)
                .and_then(|v| v.parse().ok())
                .unwrap_or(-1),
            "fire" => slots
                .iter()
                .find(|slot| id(&slot["clipId"]) == k)
                .map_or(-1, |s| id(&s["sceneIndex"])),
            _ => k,
        };
        let Some(scene) = rows(&self.model["session"]["scenes"])
            .iter()
            .find(|sc| id(&sc["sceneIndex"]) == index)
        else {
            return;
        };
        self.performance = SessionTarget {
            scene: id(&scene["id"]),
            track: (what == "slot").then_some(k),
            clip: (what == "fire").then_some(k),
            confirm: false,
        };
        self.context = Some((x, y));
    }
    fn performance_slot(&self) -> &V {
        let p = &self.performance;
        rows(&self.model["session"]["slots"])
            .iter()
            .find(|slot| {
                p.clip.is_some_and(|k| slot["clipId"] == k)
                    || (p.track.is_some_and(|t| slot["trackId"] == t) && slot["sceneId"] == p.scene)
            })
            .unwrap_or(&V::Null)
    }
    pub(super) fn draw_performance_menu(&self, b: &mut PageMarkup, px: i32, py: i32) {
        let p = &self.performance;
        let mut choices: Vec<(&str, String)> = Vec::new();
        let slot = self.performance_slot();
        if p.confirm {
            choices.push(("perfCancel", "Cancel".into()));
            choices.push(("perfDelete", "Delete scene and its clips".into()));
        } else if let Some(k) = p.clip {
            let launch = &slot["launchSettings"];
            choices.push(("perfStop", "Stop clip".into()));
            choices.push((
                "perfEdit",
                if find(&self.model["clips"], k)["type"] == "audio" {
                    "Edit waveform"
                } else {
                    "Edit notes"
                }
                .into(),
            ));
            for (key, label, field) in [
                ("perfMode", "Launch", "launchMode"),
                ("perfQuant", "Quantize", "launchQuantize"),
                ("perfFollow", "Follow", "followAction"),
                ("perfDelay", "Delay in beats", "followActionDelayBeats"),
                ("perfLoops", "Loops", "followActionLoopCount"),
            ] {
                let value = &launch[field];
                let title = value
                    .as_str()
                    .map(str::to_string)
                    .unwrap_or_else(|| value.to_string());
                choices.push((key, format!("{label}    /    {title}")));
            }
        } else if p.track.is_some() {
            choices.push(("perfNew", "Create MIDI clip".into()));
            if yes(&self.model["capture"]["slotRecording"]) {
                choices.push((
                    "perfArm",
                    if yes(&slot["recordArmed"]) {
                        "Disarm slot"
                    } else {
                        "Arm slot"
                    }
                    .into(),
                ));
                if rows(&self.model["recordings"]).is_empty() && yes(&slot["recordArmed"]) {
                    choices.push(("perfRecord", "Record into this slot".into()));
                }
            }
        } else {
            for (key, label) in [
                ("perfName", "Rename scene"),
                ("perfUp", "Move up"),
                ("perfDown", "Move down"),
                ("perfCopy", "Duplicate with clips"),
                ("perfBlank", "Duplicate empty"),
                ("perfRemove", "Delete scene..."),
            ] {
                choices.push((key, label.into()));
            }
        }
        let h = 14 + choices.len() as i32 * 35;
        let (x, y) = (px.min(self.w - 287).max(4), py.min(self.h - h - 8).max(4));
        b.add(
            "dismiss",
            "",
            (0, 0, self.w, self.h),
            "",
            "background:#080d1455",
        );
        b.add("perfMenu", "sheet", (x, y, 280, h), "", "");
        for (i, (key, label)) in choices.iter().enumerate() {
            b.add(
                key,
                if *key == "perfDelete" {
                    "danger"
                } else {
                    "item"
                },
                (x + 7, y + 7 + i as i32 * 35, 266, 32),
                label,
                "",
            );
        }
    }
    pub(super) fn performance_action(&mut self, key: &str) -> V {
        let p = &self.performance;
        let scene = p.scene;
        let mut patch = json!({"clipId":p.clip});
        let slot = self.performance_slot();
        let launch = &slot["launchSettings"];
        match key {
            "perfCapture" if rows(&self.model["recordings"]).is_empty() => {
                return op("session.beginPerformanceCapture", json!({}));
            }
            "perfFinish" => {
                let job = &self.model["recordings"][0];
                if !job["id"].is_string() {
                    return V::Null;
                }
                return op(
                    if job["kind"] == "session.performanceCapture" {
                        "session.stopPerformanceCapture"
                    } else {
                        "session.stopSlotRecording"
                    },
                    json!({"jobId":job["id"]}),
                );
            }
            "perfArm" | "perfRecord" | "perfNew"
                if p.track.is_some() && slot["clipId"].is_null() =>
            {
                let mut args = json!({"trackId":p.track,"sceneId":scene,"occupiedPolicy":"fail"});
                if key == "perfNew" {
                    args["view"] = json!("session");
                    return op(
                        "clips.createMidi",
                        json!({"lengthBeats":self.bar(),"placement":args}),
                    );
                }
                if key == "perfArm" {
                    args["armed"] = json!(!yes(&slot["recordArmed"]));
                    return op("session.armSlotRecording", args);
                }
                if !rows(&self.model["recordings"]).is_empty() || !yes(&slot["recordArmed"]) {
                    return V::Null;
                }
                return op("session.beginSlotRecording", args);
            }
            "perfUp" | "perfDown" => {
                let scenes = &self.model["session"]["scenes"];
                let pos =
                    id(&find(scenes, scene)["sceneIndex"]) + if key == "perfUp" { -1 } else { 1 };
                if pos >= 0 && pos < rows(scenes).len() as i64 {
                    return op("session.moveScene", json!({"sceneId":scene,"toIndex":pos}));
                }
            }
            "perfRemove" => {
                self.performance.confirm = true;
                self.context = Some((self.w / 2 - 140, self.h / 2 - 52));
            }
            "perfDelete" if p.confirm => {
                return op(
                    "session.deleteScene",
                    json!({"sceneId":scene,"populatedPolicy":"deleteClips"}),
                );
            }
            "perfCopy" | "perfBlank" => {
                return op(
                    "session.duplicateScene",
                    json!({"sceneId":scene,"copyClips":key=="perfCopy"}),
                );
            }
            "perfName" | "perfDelay" | "perfLoops" => {
                self.query.clear();
                self.editing = Some(
                    match key {
                        "perfName" => "Scene name",
                        "perfDelay" => "Follow delay (beats)",
                        _ => "Follow loop count",
                    }
                    .into(),
                );
            }
            "perfStop" => return op("session.stopClip", patch),
            "perfEdit" => {
                let Some(clip) = p.clip else {
                    return V::Null;
                };
                let c = find(&self.model["clips"], clip);
                if c.is_null() {
                    return V::Null;
                }
                self.clip = clip;
                self.track = id(&c["trackId"]);
                self.notes.reset();
                self.group.clear();
                if c["type"] == "audio" {
                    self.wave.clip = Some(clip);
                } else {
                    self.switch(Notes);
                }
                return op(
                    "selection.set",
                    json!({"trackId":self.track,"clipId":clip,"clipIds":[clip],"noteIndices":[]}),
                );
            }
            "perfMode" => {
                patch["launchMode"] = json!(cycle(&launch["launchMode"], &["trigger", "toggle"]))
            }
            "perfQuant" => {
                patch["launchQuantize"] = json!(cycle(&launch["launchQuantize"], &QUANTIZE))
            }
            "perfFollow" => patch["followAction"] = json!(cycle(&launch["followAction"], &FOLLOW)),
            _ => {}
        }
        if patch.as_object().unwrap().len() > 1 {
            op("session.updateClipSettings", patch)
        } else {
            V::Null
        }
    }
    pub(super) fn performance_submit(&self, key: &str, text: &str) -> V {
        match key {
            "Scene name" if !text.is_empty() => op(
                "session.updateScene",
                json!({"sceneId":self.performance.scene,"name":text}),
            ),
            "Follow delay (beats)" => text
                .parse::<f64>()
                .ok()
                .filter(|v| (0.0..=1000000.).contains(v))
                .map_or(V::Null, |v| {
                    op(
                        "session.updateClipSettings",
                        json!({"clipId":self.performance.clip,"followActionDelayBeats":v}),
                    )
                }),
            "Follow loop count" => text
                .parse::<u32>()
                .ok()
                .filter(|v| (1..=100000).contains(v))
                .map_or(V::Null, |v| {
                    op(
                        "session.updateClipSettings",
                        json!({"clipId":self.performance.clip,"followActionLoopCount":v}),
                    )
                }),
            _ => V::Null,
        }
    }
}
