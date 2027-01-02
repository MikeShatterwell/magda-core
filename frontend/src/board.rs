// SPDX-License-Identifier: GPL-3.0-or-later
//! The dock layout: a tree of splits whose leaves hold stacked windows.
use super::*;

pub(super) type Bounds = (i32, i32, i32, i32);
pub(super) const ARRANGE: usize = 0;
pub(super) const MIXER: usize = 2;
pub(super) const NOTES: usize = 3;
pub(super) const AUTOMATION: usize = 4;
pub(super) const DEVICES: usize = 5;
pub(super) const STEPS: usize = 7;
pub(super) const SOUND: usize = 8;
pub(super) const FLOW: usize = 9;
pub(super) const CHAIN: usize = 10;
pub(super) const BROWSER: usize = 15;
/// Every window, by the number layouts and the host store. Append only.
pub(super) const WINDOWS: [(&str, Page); 16] = [
    ("Arrange", Arrange),
    ("Session", Session),
    ("Mixer", Mix),
    ("Piano roll", Notes),
    ("Automation", Automation),
    ("Devices", Devices),
    ("Project", Project),
    ("Steps", Steps),
    ("Sound", Sound),
    ("Signal flow", Devices),
    ("Device chain", Arrange),
    ("Spectrum", Sound),
    ("Track spectra", Sound),
    ("Loudness", Sound),
    ("Stereo field", Sound),
    ("Browser", Browser),
];
pub(super) const PRESETS: [&str; 6] = ["Overview", "Arrange", "Compose", "Beats", "Mix", "Sound"];
pub(super) const HEAD: i32 = 25;
const GAP: i32 = 6;

/// The panel a single-panel Sound window shows.
pub(super) fn panel(kind: usize) -> Option<usize> {
    [sound::SPECTRUM, sound::MAP, sound::LOUD, sound::FIELD]
        .get(kind.wrapping_sub(11))
        .copied()
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub(super) enum Side {
    Centre,
    Left,
    Right,
    Top,
    Bottom,
}
#[derive(Clone, Debug, PartialEq)]
pub(super) enum Node {
    Leaf {
        tabs: Vec<usize>,
        active: usize,
    },
    Split {
        across: bool,
        at: f64,
        a: Box<Node>,
        b: Box<Node>,
    },
}
#[derive(Clone, Debug, PartialEq)]
pub(super) struct Head {
    pub area: Bounds,
    pub tabs: Vec<usize>,
    pub active: usize,
}
impl Head {
    pub fn kind(&self) -> usize {
        self.tabs[self.active]
    }
    pub fn body(&self) -> Bounds {
        let (x, y, w, h) = self.area;
        (x, y + HEAD, w, (h - HEAD).max(1))
    }
}
#[derive(Clone, Debug, PartialEq)]
pub(super) struct Bar {
    pub area: Bounds,
    pub across: bool,
    /// Start and length of the space the two sides share.
    pub span: (i32, i32),
    pub path: Vec<bool>,
}

pub(super) fn leaf(tabs: &[usize]) -> Node {
    Node::Leaf {
        tabs: tabs.to_vec(),
        active: 0,
    }
}
fn split(across: bool, at: f64, a: Node, b: Node) -> Node {
    Node::Split {
        across,
        at,
        a: Box::new(a),
        b: Box::new(b),
    }
}
/// The arrangement for a new profile, or one of the named presets.
pub(super) fn preset(i: usize, roomy: bool) -> Node {
    let tree = bare_preset(i, roomy);
    if roomy && i < 4 {
        tree.with(None, BROWSER, Side::Left, 0.19)
    } else {
        tree
    }
}
fn bare_preset(i: usize, roomy: bool) -> Node {
    let (row, column) = (true, false);
    match i {
        0 if roomy => split(
            column,
            0.6,
            split(row, 0.62, leaf(&[ARRANGE]), leaf(&[SOUND])),
            split(row, 0.5, leaf(&[MIXER]), leaf(&[CHAIN])),
        ),
        0 => split(column, 0.62, leaf(&[ARRANGE]), leaf(&[CHAIN, MIXER, SOUND])),
        2 => split(
            column,
            0.42,
            leaf(&[ARRANGE]),
            split(column, 0.7, leaf(&[NOTES]), leaf(&[CHAIN])),
        ),
        3 => split(
            column,
            0.45,
            leaf(&[ARRANGE]),
            split(row, 0.6, leaf(&[STEPS]), leaf(&[MIXER])),
        ),
        4 => split(
            row,
            0.6,
            split(column, 0.7, leaf(&[MIXER]), leaf(&[CHAIN])),
            leaf(&[SOUND]),
        ),
        5 => split(column, 0.72, leaf(&[SOUND]), leaf(&[ARRANGE])),
        _ => split(column, 0.72, leaf(&[ARRANGE]), leaf(&[CHAIN])),
    }
}

impl Node {
    pub fn json(&self) -> V {
        match self {
            Node::Leaf { tabs, active } => json!({"tabs":tabs,"active":active}),
            Node::Split { across, at, a, b } => {
                json!({"split":if *across {"h"} else {"v"},"at":(at*1000.).round()/1000.,"a":a.json(),"b":b.json()})
            }
        }
    }
    /// Unknown or repeated windows are dropped, so an old file still opens.
    pub fn parse(v: &V) -> Option<Node> {
        fn read(v: &V, seen: &mut Vec<usize>, depth: usize) -> Option<Node> {
            if let Some(tabs) = v["tabs"].as_array() {
                let mut kept = vec![];
                for k in tabs.iter().filter_map(V::as_u64) {
                    let k = k as usize;
                    if k < WINDOWS.len() && !seen.contains(&k) {
                        seen.push(k);
                        kept.push(k);
                    }
                }
                let active = (id(&v["active"]).max(0) as usize).min(kept.len().saturating_sub(1));
                return (!kept.is_empty()).then_some(Node::Leaf { tabs: kept, active });
            }
            if depth > 14 || !v["a"].is_object() || !v["b"].is_object() {
                return None;
            }
            let (a, b) = (
                read(&v["a"], seen, depth + 1),
                read(&v["b"], seen, depth + 1),
            );
            match (a, b) {
                (Some(a), Some(b)) => Some(split(
                    v["split"] == "h",
                    v["at"].as_f64().unwrap_or(0.5).clamp(0.05, 0.95),
                    a,
                    b,
                )),
                (a, b) => a.or(b),
            }
        }
        read(v, &mut vec![], 0)
    }
    pub fn kinds(&self) -> Vec<usize> {
        match self {
            Node::Leaf { tabs, .. } => tabs.clone(),
            Node::Split { a, b, .. } => [a.kinds(), b.kinds()].concat(),
        }
    }
    pub fn has(&self, kind: usize) -> bool {
        self.kinds().contains(&kind)
    }
    pub fn activate(&mut self, kind: usize) {
        match self {
            Node::Leaf { tabs, active } => {
                if let Some(i) = tabs.iter().position(|k| *k == kind) {
                    *active = i;
                }
            }
            Node::Split { a, b, .. } => {
                a.activate(kind);
                b.activate(kind);
            }
        }
    }
    pub fn without(self, kind: usize) -> Option<Node> {
        match self {
            Node::Leaf {
                mut tabs,
                mut active,
            } => {
                if let Some(i) = tabs.iter().position(|k| *k == kind) {
                    tabs.remove(i);
                    if i < active || active >= tabs.len() {
                        active = active.saturating_sub(1);
                    }
                }
                (!tabs.is_empty()).then_some(Node::Leaf { tabs, active })
            }
            Node::Split { across, at, a, b } => match (a.without(kind), b.without(kind)) {
                (Some(a), Some(b)) => Some(split(across, at, a, b)),
                (a, b) => a.or(b),
            },
        }
    }
    fn beside(self, kind: usize, side: Side, share: f64) -> Node {
        let new = leaf(&[kind]);
        match side {
            Side::Left => split(true, share, new, self),
            Side::Right => split(true, 1. - share, self, new),
            Side::Top => split(false, share, new, self),
            _ => split(false, 1. - share, self, new),
        }
    }
    /// Dock a window on the leaf holding `near`, or on the outer edge.
    pub fn with(self, near: Option<usize>, kind: usize, side: Side, share: f64) -> Node {
        let Some(near) = near else {
            return self.beside(kind, side, share);
        };
        match self {
            Node::Leaf { mut tabs, .. } if tabs.contains(&near) && side == Side::Centre => {
                tabs.push(kind);
                Node::Leaf {
                    active: tabs.len() - 1,
                    tabs,
                }
            }
            Node::Leaf { ref tabs, .. } if tabs.contains(&near) => self.beside(kind, side, share),
            Node::Split { across, at, a, b } => split(
                across,
                at,
                a.with(Some(near), kind, side, share),
                b.with(Some(near), kind, side, share),
            ),
            other => other,
        }
    }
    pub fn resize(&mut self, path: &[bool], share: f64) {
        if let Node::Split { at, a, b, .. } = self {
            match path.split_first() {
                None => *at = share.clamp(0.05, 0.95),
                Some((second, rest)) => if *second { b } else { a }.resize(rest, share),
            }
        }
    }
    pub fn place(&self, area: Bounds, heads: &mut Vec<Head>, bars: &mut Vec<Bar>) {
        self.place_at(area, heads, bars, vec![]);
    }
    fn place_at(&self, area: Bounds, heads: &mut Vec<Head>, bars: &mut Vec<Bar>, path: Vec<bool>) {
        let (x, y, w, h) = area;
        match self {
            Node::Leaf { tabs, active } => heads.push(Head {
                area,
                tabs: tabs.clone(),
                active: *active,
            }),
            Node::Split { across, at, a, b } => {
                let (start, total, least) = if *across { (x, w, 260) } else { (y, h, 130) };
                let room = (total - GAP).max(2);
                let least = least.min(room / 2);
                let first = ((room as f64 * at).round() as i32).clamp(least, room - least);
                let rest = room - first;
                let (one, bar, two) = if *across {
                    (
                        (x, y, first, h),
                        (x + first, y, GAP, h),
                        (x + first + GAP, y, rest, h),
                    )
                } else {
                    (
                        (x, y, w, first),
                        (x, y + first, w, GAP),
                        (x, y + first + GAP, w, rest),
                    )
                };
                bars.push(Bar {
                    area: bar,
                    across: *across,
                    span: (start, room),
                    path: path.clone(),
                });
                a.place_at(one, heads, bars, [path.clone(), vec![false]].concat());
                b.place_at(two, heads, bars, [path, vec![true]].concat());
            }
        }
    }
}

#[cfg(test)]
mod checks {
    use super::*;
    #[test]
    fn every_preset_survives_a_round_trip_and_fills_its_area() {
        for i in 0..PRESETS.len() {
            for roomy in [false, true] {
                let tree = preset(i, roomy);
                assert_eq!(Node::parse(&tree.json()), Some(tree.clone()));
                let (mut heads, mut bars) = (vec![], vec![]);
                tree.place((6, 58, 1268, 696), &mut heads, &mut bars);
                assert_eq!(heads.len(), bars.len() + 1);
                let covered: i32 = heads
                    .iter()
                    .map(|h| h.area)
                    .chain(bars.iter().map(|b| b.area))
                    .map(|(_, _, w, h)| w * h)
                    .sum();
                assert_eq!(covered, 1268 * 696);
            }
        }
    }
    #[test]
    fn windows_move_close_and_never_repeat() {
        let tree = preset(1, false);
        let tree = tree.with(Some(CHAIN), MIXER, Side::Centre, 0.5);
        assert_eq!(tree.kinds(), [ARRANGE, CHAIN, MIXER]);
        let tree = tree.without(MIXER).unwrap();
        let tree = tree.with(None, MIXER, Side::Right, 0.3);
        assert_eq!(tree.kinds(), [ARRANGE, CHAIN, MIXER]);
        let tree = tree.without(ARRANGE).unwrap().without(CHAIN).unwrap();
        assert_eq!(tree, leaf(&[MIXER]));
        assert_eq!(tree.without(MIXER), None);
        let twice = json!({"split":"h","at":0.5,"a":{"tabs":[2,2,99]},"b":{"tabs":[2]}});
        assert_eq!(Node::parse(&twice), Some(leaf(&[MIXER])));
        assert_eq!(Node::parse(&json!({"tabs":[]})), None);
    }
}
