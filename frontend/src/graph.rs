// SPDX-License-Identifier: GPL-3.0-or-later
use super::*;
use view::PageMarkup;

#[derive(Default)]
pub(super) struct Graph {
    pub active: bool,
    pub track: i64,
    pub parent: V,
    pub path: V,
    pub chain: bool,
    pub remove: bool,
    field: usize,
    zones: bool,
}
const ZONES: [(&str, &str); 12] = [
    ("keyLow", "Lowest key"),
    ("keyHigh", "Highest key"),
    ("keyFadeLow", "Key fade in"),
    ("keyFadeHigh", "Key fade out"),
    ("velocityLow", "Lowest velocity"),
    ("velocityHigh", "Highest velocity"),
    ("velocityFadeLow", "Velocity fade in"),
    ("velocityFadeHigh", "Velocity fade out"),
    ("selectorLow", "Selector start"),
    ("selectorHigh", "Selector end"),
    ("selectorFadeLow", "Selector fade in"),
    ("selectorFadeHigh", "Selector fade out"),
];

impl Workspace {
    fn graph_rows(&self) -> Vec<(bool, usize, &V)> {
        let mut items = vec![];
        for (i, r) in rows(&self.model["racks"])
            .iter()
            .enumerate()
            .filter(|(_, r)| id(&r["trackId"]) == self.track)
        {
            items.push((false, i, r));
            for (j, c) in rows(&self.model["chains"])
                .iter()
                .enumerate()
                .filter(|(_, c)| c["rackId"] == r["id"] && c["nodePath"]["trackId"] == self.track)
            {
                items.push((true, j, c));
            }
        }
        items
    }
    fn node(&self) -> &V {
        rows(&self.model[if self.graph.chain { "chains" } else { "racks" }])
            .iter()
            .find(|v| {
                v["nodePath"] == self.graph.path && id(&v["nodePath"]["trackId"]) == self.track
            })
            .unwrap_or(&V::Null)
    }
    pub(super) fn validate_graph(&mut self) {
        let old = &self.graph;
        if (old.active || old.parent.is_object())
            && (old.track != self.track || (old.path.is_object() && self.node().is_null()))
        {
            self.graph = Default::default();
            self.catalog = V::Null;
            self.side_scroll = 0;
            self.status = "Rack selection changed. Choose the destination again.".into();
        }
    }
    pub(super) fn graph_count(&self) -> usize {
        if self.graph.path.is_null() {
            self.graph_rows().len()
        } else if self.graph.zones {
            ZONES.len()
        } else {
            1
        }
    }
    fn update_node(&self, field: &str, value: V) -> V {
        if self.node().is_null() {
            return V::Null;
        }
        let (cmd, path) = if self.graph.chain {
            ("chains.update", "chainPath")
        } else {
            ("racks.update", "rackPath")
        };
        op(cmd, json!({(path):self.graph.path,(field):value}))
    }
    pub(super) fn graph_submit(&self, mode: &str, name: &str) -> V {
        if name.is_empty() || self.track != self.graph.track {
            return V::Null;
        }
        let path = &self.graph.path;
        match mode {
            "Rack name" if path.is_null() => {
                op("racks.create", json!({"trackId":self.track,"name":name}))
            }
            "Rack name" if self.graph.chain => {
                op("racks.create", json!({"parentPath":path,"name":name}))
            }
            "Chain name" if !self.graph.chain => {
                op("chains.create", json!({"rackPath":path,"name":name}))
            }
            "Rename chain" => self.update_node("name", json!(name)),
            "Zone value" => {
                let (field, _) = ZONES[self.graph.field];
                let min = if field == "velocityLow" || field == "velocityHigh" {
                    1
                } else {
                    0
                };
                if let Ok(value) = name.parse::<i64>()
                    && (min..=127).contains(&value)
                {
                    return self.update_node("zones", json!({(field):value}));
                }
                V::Null
            }
            _ => V::Null,
        }
    }
    pub(super) fn graph_action(&mut self, what: &str, index: usize) -> V {
        let path = &self.graph.path;
        let value = self.node();
        match what {
            "nodeBrowser" => {
                self.graph = Graph {
                    active: !self.graph.active,
                    track: self.track,
                    ..Default::default()
                };
                self.catalog = V::Null;
                self.side_scroll = 0;
                self.rack.confirm = None;
            }
            "nodeBack" => {
                self.graph.active = true;
                self.graph.path = V::Null;
                self.graph.parent = V::Null;
                self.graph.chain = false;
                self.graph.remove = false;
                self.graph.zones = false;
                self.catalog = V::Null;
                self.side_scroll = 0;
            }
            "nodeRack" | "nodeChain" => {
                let chain = what == "nodeChain";
                let node = &self.model[if chain { "chains" } else { "racks" }][index];
                if id(&node["nodePath"]["trackId"]) == self.track {
                    self.graph.path = node["nodePath"].clone();
                    self.graph.chain = chain;
                    self.graph.remove = false;
                    self.side_scroll = 0;
                }
            }
            "nodeNewRack" | "nodeNewChain" | "nodeRename" | "nodeZone" => {
                self.graph.field = index.min(ZONES.len() - 1);
                self.editing = Some(
                    match what {
                        "nodeNewRack" => "Rack name",
                        "nodeNewChain" => "Chain name",
                        "nodeZone" => "Zone value",
                        _ => "Rename chain",
                    }
                    .into(),
                );
                self.query.clear();
            }
            "nodeZones" => {
                self.graph.zones = !self.graph.zones;
                self.side_scroll = 0;
            }
            "nodeMute" => return self.update_node("muted", json!(!yes(&value["muted"]))),
            "nodeSolo" => return self.update_node("solo", json!(!yes(&value["solo"]))),
            "nodeBypass" => return self.update_node("bypassed", json!(!yes(&value["bypassed"]))),
            "nodeRobin" => {
                return self.update_node(
                    "zones",
                    json!({"roundRobin":!yes(&value["zones"]["roundRobin"])}),
                );
            }
            "nodeGain" | "nodePan" | "nodeSelector" | "nodeOutput" => {
                let delta = if index == 1 { 1. } else { -1. };
                let (key, val) = match what {
                    "nodeGain" => (
                        "volumeDb",
                        json!((n(&value["volumeDb"]) + delta).clamp(-60., 12.)),
                    ),
                    "nodePan" => (
                        "pan",
                        json!((n(&value["pan"]) + delta * 0.05).clamp(-1., 1.)),
                    ),
                    "nodeOutput" => (
                        "outputIndex",
                        json!((id(&value["outputIndex"]) + delta as i64).max(0)),
                    ),
                    _ => (
                        "chainSelector",
                        json!((n(&value["chainSelector"]) + delta).clamp(0., 127.)),
                    ),
                };
                return self.update_node(key, val);
            }
            "nodeRemove" => self.graph.remove = true,
            "nodeCancel" => self.graph.remove = false,
            "nodeConfirm" if self.graph.remove && !value.is_null() => {
                let action = if self.graph.chain {
                    op("chains.remove", json!({"chainPath":path}))
                } else {
                    op("racks.remove", json!({"rackPath":path}))
                };
                self.graph.remove = false;
                return action;
            }
            "nodeDevice" if self.graph.chain && !value.is_null() => {
                self.graph.parent = path.clone();
                self.graph.active = false;
                self.side_scroll = 0;
                self.rack = Default::default();
                return op("devices.catalog", json!({}));
            }
            "nodeSampler" => return self.library_action("sampler", 0),
            _ => {}
        }
        V::Null
    }
    pub(super) fn graph_view(&self, b: &mut PageMarkup, x: i32, w: i32) {
        let g = &self.graph;
        if g.path.is_null() {
            b.text("cap", (x, 105, w - 112, 29), "RACKS AND CHAINS");
            b.button("nodeNewRack", (x + w - 100, 105, 100, 29), "+ Rack", true);
            let list = self.graph_rows();
            if list.is_empty() {
                b.text(
                    "muted",
                    (x, 153, w, 32),
                    "Add a rack to create parallel chains.",
                );
            }
            for (j, (chain, i, v)) in list.iter().skip(self.side_scroll as usize).enumerate() {
                let y = 145 + j as i32 * 39;
                if y + 34 > self.h - 31 {
                    break;
                }
                let level = rows(&v["nodePath"]["steps"]).len().saturating_sub(1).min(4) as i32;
                let indent = if *chain { 16 } else { 0 } + level * 8;
                let name = if *chain { "nodeChain" } else { "nodeRack" };
                let desc = if *chain {
                    format!("{} devices", rows(&v["deviceIds"]).len())
                } else {
                    format!("{} chains", rows(&v["chainIds"]).len())
                };
                b.item(&format!("{name}{i}"), (x + indent, y, w - indent, 34), "");
                b.text(
                    if *chain { "muted" } else { "changed" },
                    (x + indent + 10, y, 52, 34),
                    if *chain { "Chain" } else { "Rack" },
                );
                b.text(
                    "title",
                    (x + indent + 65, y, w - indent - 160, 34),
                    s(&v["name"]),
                );
                b.text(
                    "muted",
                    (x + w - 87, y, 84, 34),
                    if yes(&v["bypassed"]) {
                        "Bypassed"
                    } else {
                        &desc
                    },
                );
            }
            return;
        }
        let v = self.node();
        b.button("nodeBack", (x, 105, 70, 28), "Racks", false);
        b.text("title", (x + 78, 105, w - 78, 28), s(&v["name"]));
        if g.remove {
            b.text(
                "changed",
                (x, 148, w, 30),
                "Remove this branch and all of its devices?",
            );
            b.button("nodeCancel", (x, 188, 110, 30), "Cancel", false);
            b.add(
                "nodeConfirm",
                "danger",
                (x + 118, 188, 112, 30),
                "Remove",
                "",
            );
            return;
        }
        let step = (w + 5) / 3;
        if g.chain {
            for (i, (key, label, field)) in [
                ("nodeMute", "Mute", "muted"),
                ("nodeSolo", "Solo", "solo"),
                ("nodeBypass", "Bypass", "bypassed"),
            ]
            .iter()
            .enumerate()
            {
                b.button(
                    key,
                    (x + step * i as i32, 143, step - 5, 29),
                    label,
                    yes(&v[*field]),
                );
            }
            b.button(
                "nodeZones",
                (x, 179, step - 5, 28),
                if g.zones { "Levels" } else { "Zones" },
                g.zones,
            );
            if g.zones {
                b.button(
                    "nodeRobin",
                    (x + step, 179, w - step, 28),
                    "Round robin",
                    yes(&v["zones"]["roundRobin"]),
                );
                for (i, (key, label)) in ZONES.iter().enumerate().skip(self.side_scroll as usize) {
                    let y = 216 + (i as i32 - self.side_scroll) * 34;
                    if y + 30 > self.h - 31 {
                        break;
                    }
                    b.text("fieldLabel", (x + 8, y, w - 110, 30), label);
                    b.button(
                        &format!("nodeZone{i}"),
                        (x + w - 92, y, 92, 29),
                        &id(&v["zones"][*key]).to_string(),
                        false,
                    );
                }
                return;
            }
            b.button("nodeRename", (x + step, 179, step - 5, 28), "Rename", false);
            b.button(
                "nodeRemove",
                (x + step * 2, 179, step - 5, 28),
                "Remove",
                false,
            );
        } else {
            b.button("nodeNewChain", (x, 143, step - 5, 29), "+ Chain", true);
            b.button(
                "nodeBypass",
                (x + step, 143, step - 5, 29),
                "Bypass",
                yes(&v["bypassed"]),
            );
            b.button(
                "nodeRemove",
                (x + 2 * step, 143, step - 5, 29),
                "Remove",
                false,
            );
        }
        let mut fields = vec![("nodeGain", "Level", format!("{:.1} dB", n(&v["volumeDb"])))];
        if g.chain {
            fields.push(("nodePan", "Pan", format!("{:+.0}", 100. * n(&v["pan"]))));
            fields.push((
                "nodeOutput",
                "Output",
                format!("{}", id(&v["outputIndex"]) + 1),
            ));
        } else {
            fields.push((
                "nodeSelector",
                "Chain selector",
                format!("{:.0}", n(&v["chainSelector"])),
            ));
        }
        for (i, (key, label, text)) in fields.iter().enumerate() {
            let y = if g.chain { 215 } else { 181 } + i as i32 * 36;
            b.text("fieldLabel", (x + 8, y, w - 176, 30), label);
            b.button(&format!("{key}0"), (x + w - 158, y, 30, 30), "-", false);
            b.text("control", (x + w - 124, y, 90, 30), text);
            b.button(&format!("{key}1"), (x + w - 30, y, 30, 30), "+", false);
        }
        if g.chain {
            for (i, (key, label)) in [
                ("nodeDevice", "+ Device"),
                ("nodeNewRack", "+ Rack"),
                ("nodeSampler", "Sampler"),
            ]
            .iter()
            .enumerate()
            {
                b.button(key, (x + step * i as i32, 328, step - 5, 30), label, i == 0);
            }
        }
    }
}
