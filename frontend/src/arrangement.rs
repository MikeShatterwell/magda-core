// SPDX-License-Identifier: GPL-3.0-or-later
use super::*;
use std::collections::BTreeSet;
use view::{GRID, TRACK};

impl Workspace {
    pub(super) fn select_clips(&mut self, ids: BTreeSet<i64>) -> V {
        self.rebuild = true;
        self.notes.reset();
        if !ids.contains(&self.clip) {
            self.clip = ids.first().copied().unwrap_or(-1);
        }
        if self.clip >= 0 {
            self.track = id(&self.clip()["trackId"]);
        }
        self.group = ids;
        op(
            "selection.set",
            json!({"trackId":null,"clipId":if self.group.len()==1{Some(self.clip)}else{None},
            "clipIds":self.group,"automationLaneId":null,"automationClipId":null,"noteClipId":null,"noteIndices":[]}),
        )
    }
    pub(super) fn toggle_clip(&mut self, key: i64) -> V {
        let mut ids = self.group.clone();
        if self.clip >= 0 && self.clip()["view"] != "session" {
            ids.insert(self.clip);
        }
        if !ids.insert(key) {
            ids.remove(&key);
        } else {
            self.clip = key;
        }
        self.select_clips(ids)
    }
    pub(super) fn select_area(&mut self, p: &Press, x: f64, y: f64) -> V {
        let mut ids = if p.ctrl {
            self.group.clone()
        } else {
            BTreeSet::new()
        };
        if p.ctrl && self.clip >= 0 && self.clip()["view"] != "session" {
            ids.insert(self.clip);
        }
        let left = self.beat(x.min(p.x));
        let right = self.beat(x.max(p.x).min(self.end() as f64));
        let top = p.y.min(y).max(GRID as f64);
        let bottom = p.y.max(y).min(self.bottom() as f64);
        let tracks = rows(&self.model["tracks"]);
        let visible: BTreeSet<_> = tracks
            .iter()
            .enumerate()
            .filter_map(|(i, t)| {
                let row = (GRID + (i as i32 - self.scroll) * TRACK) as f64;
                (row < bottom && row + TRACK as f64 > top).then_some(id(&t["id"]))
            })
            .collect();
        for c in rows(&self.model["clips"]) {
            let beat = n(&c["startBeat"]);
            if c["view"] != "session"
                && visible.contains(&id(&c["trackId"]))
                && beat < right
                && beat + n(&c["lengthBeats"]) > left
            {
                ids.insert(id(&c["id"]));
            }
        }
        self.select_clips(ids)
    }
    pub(super) fn edit_group(&mut self, action: &str, delta: f64, lanes: isize) -> V {
        self.rebuild = true;
        let mut group: Vec<_> = rows(&self.model["clips"])
            .iter()
            .filter(|c| c["view"] != "session" && self.group.contains(&id(&c["id"])))
            .collect();
        if group.len() != self.group.len() || group.len() < 2 {
            return V::Null;
        }
        group.sort_by(|a, b| n(&a["startBeat"]).total_cmp(&n(&b["startBeat"])));
        if action == "join" {
            return op(
                "clips.join",
                json!({"clipIds":group.iter().map(|c|id(&c["id"])).collect::<Vec<_>>()}),
            );
        }
        if group.len() > 1024 {
            self.status = "Select at most 1024 clips per edit.".into();
            return V::Null;
        }
        let tracks = rows(&self.model["tracks"]);
        let first = n(&group[0]["startBeat"]);
        let end = group
            .iter()
            .map(|c| n(&c["startBeat"]) + n(&c["lengthBeats"]))
            .fold(0., f64::max);
        let shift = if action == "duplicate" {
            end - first
        } else {
            delta.max(-first)
        };
        let mut steps = Vec::new();
        for c in group {
            let key = id(&c["id"]);
            let beat = n(&c["startBeat"]);
            let len = n(&c["lengthBeats"]);
            let (method, args) = match action {
                "deleteclip" => ("clips.delete", json!({"clipId":key})),
                "split" => {
                    let pos = n(&self.transport["positionBeats"]);
                    if pos <= beat || pos >= beat + len {
                        continue;
                    }
                    ("clips.split", json!({"clipId":key,"beats":[pos]}))
                }
                "trimleft" | "trimright" => {
                    let left = action == "trimleft";
                    let length = if left { len - shift } else { len + delta };
                    if length <= 0. {
                        self.status = "Trim would remove a clip.".into();
                        return V::Null;
                    }
                    (
                        "clips.resize",
                        json!({"clipId":key,"edge":if left{"start"}else{"end"},"lengthBeats":length}),
                    )
                }
                "duplicate" | "copy" | "move" => {
                    let Some(index) = tracks.iter().position(|t| t["id"] == c["trackId"]) else {
                        return V::Null;
                    };
                    let Some(target) = index.checked_add_signed(lanes).and_then(|i| tracks.get(i))
                    else {
                        self.status =
                            "The selection would move beyond the available tracks.".into();
                        return V::Null;
                    };
                    (
                        if action == "move" {
                            "clips.move"
                        } else {
                            "clips.duplicate"
                        },
                        json!({"clipId":key,"destination":{"view":"arrangement","trackId":target["id"],"startBeat":beat+shift}}),
                    )
                }
                _ => return V::Null,
            };
            steps.push(json!({"method":method,"params":args}));
        }
        if steps.is_empty() {
            self.status = "Move the playhead inside a selected clip.".into();
            return V::Null;
        }
        op("batch.apply", json!({"steps":steps}))
    }
}
