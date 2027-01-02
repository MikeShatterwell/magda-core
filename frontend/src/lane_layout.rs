// SPDX-License-Identifier: GPL-3.0-or-later
//! A single row order for drawing, scrolling, hit tests and clip placement.
use super::*;
use std::collections::{HashMap, HashSet};
use view::{GRID, LANE, TRACK};

#[derive(Default)]
pub(super) struct Lanes {
    heights: HashMap<(bool, i64), i32>,
    pub open: HashSet<i64>,
    pub closed: HashSet<i64>,
    /// Parents whose folding differs from how their kind starts.
    pub flipped: HashSet<i64>,
    pub menu: bool,
    pub reveal: Option<i64>,
    /// An automation lane to bring into view, and the beat to show or -1.
    pub show: Option<(i64, f64)>,
}

#[derive(Clone, Copy)]
pub(super) struct Row {
    pub track: Option<usize>,
    pub lane: Option<usize>,
    pub count: usize,
    pub y: i32,
    pub h: i32,
}
#[derive(Default)]
pub(super) struct Layout {
    pub list: Vec<Row>,
    pub max: i32,
}
impl Layout {
    pub fn at(&self, y: f64) -> Option<Row> {
        self.list
            .iter()
            .copied()
            .find(|r| y >= r.y as f64 && y < (r.y + r.h) as f64)
    }
    pub fn track_at(&self, y: f64) -> Option<usize> {
        self.at(y).filter(|r| r.lane.is_none())?.track
    }
}
impl Lanes {
    pub fn height(&self, auto: bool, key: i64) -> i32 {
        self.heights
            .get(&(auto, key))
            .copied()
            .unwrap_or(if auto { LANE } else { TRACK })
    }
    pub fn resize(&mut self, auto: bool, key: i64, h: i32) {
        self.heights
            .insert((auto, key), h.clamp(if auto { 56 } else { 36 }, 320));
    }
}

impl Workspace {
    pub(super) fn row_layout(&self) -> Layout {
        if !matches!(self.page, Arrange | Automation) {
            return Layout::default();
        }
        let ui = &self.timeline_ui.lanes;
        let tracks = rows(&self.model["tracks"]);
        let lanes = rows(&self.model["lanes"]);
        let mut groups = HashMap::<i64, Vec<usize>>::new();
        let mut other = vec![];
        let indices: HashMap<_, _> = tracks
            .iter()
            .enumerate()
            .map(|(i, t)| (id(&t["id"]), i))
            .collect();
        for (i, l) in lanes.iter().enumerate() {
            let target = &l["target"];
            let owner = target["devicePath"]["trackId"]
                .as_i64()
                .or_else(|| target["trackId"].as_i64());
            if let Some(k) = owner.filter(|k| indices.contains_key(k) && target["kind"] != "tempo")
            {
                groups.entry(k).or_default().push(i);
            } else {
                other.push(i)
            }
        }
        let visible = (self.bottom() - GRID - 10).max(1);
        let mut layout = Layout::default();
        let mut y = GRID;
        let mut push = |track: Option<usize>, lane: Option<usize>, count: usize, h: i32| {
            let h = h.min(visible.max(62));
            layout.list.push(Row {
                track,
                lane,
                count,
                y,
                h,
            });
            y += h;
        };
        let lane_height = |i: usize| {
            if self.page == Automation && self.folded {
                36
            } else {
                ui.height(true, id(&lanes[i]["id"]))
            }
        };
        if self.page == Automation {
            for i in other {
                push(None, Some(i), 0, lane_height(i))
            }
        }
        let hidden = if self.page == Arrange {
            self.hidden_tracks()
        } else {
            HashSet::new()
        };
        for (index, t) in tracks.iter().enumerate() {
            let k = id(&t["id"]);
            if hidden.contains(&k) {
                continue;
            }
            let children = groups.get(&k).map(Vec::as_slice).unwrap_or_default();
            if self.page == Arrange {
                push(Some(index), None, children.len(), ui.height(false, k));
                if !ui.open.contains(&k) {
                    continue;
                }
            } else if !children.is_empty() {
                push(Some(index), None, children.len(), 32);
                if ui.closed.contains(&k) {
                    continue;
                }
            }
            for &i in children {
                push(Some(index), Some(i), 0, lane_height(i))
            }
        }
        // Room below the last track, where a dropped sound makes a new one.
        let spare = if self.page == Arrange { 48 } else { 0 };
        layout.max = (y + spare - GRID - visible).max(0);
        let offset = self.scroll.clamp(0, layout.max);
        for r in &mut layout.list {
            r.y -= offset;
        }
        layout
    }
    pub(super) fn reveal_track(&mut self, index: usize) {
        let layout = self.row_layout();
        if let Some(row) = layout
            .list
            .iter()
            .find(|r| r.track == Some(index) && r.lane.is_none())
        {
            let center = row.y + row.h / 2 - (self.bottom() - GRID) / 2;
            self.scroll = (self.scroll.min(layout.max) + center - GRID).clamp(0, layout.max);
        }
    }
    pub(super) fn scale_rows(&mut self, y: f64, delta: i32) {
        let layout = self.row_layout();
        let anchor = layout.at(y);
        let ui = &mut self.timeline_ui.lanes;
        for (auto, items) in [(false, "tracks"), (true, "lanes")] {
            if !auto && self.page == Automation {
                continue;
            }
            for item in rows(&self.model[items]) {
                let k = id(&item["id"]);
                ui.resize(auto, k, ui.height(auto, k) + delta);
            }
        }
        self.folded = false;
        let next = self.row_layout();
        if let Some(a) = anchor
            && let Some(r) = next
                .list
                .iter()
                .find(|r| r.track == a.track && r.lane == a.lane)
        {
            self.scroll = (self.scroll.min(next.max) + r.y - a.y).clamp(0, next.max);
        }
    }
    pub(super) fn point_value(&self, key: i64, y: f64) -> Option<f64> {
        let layout = self.row_layout();
        let row = layout.list.iter().find(|r| {
            r.lane
                .is_some_and(|i| id(&self.model["lanes"][i]["id"]) == key)
        })?;
        Some((1. - (y - row.y as f64 - 6.) / (row.h - 12) as f64).clamp(0., 1.))
    }
}
