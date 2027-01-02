// SPDX-License-Identifier: GPL-3.0-or-later
use super::*;
#[derive(Default)]
pub(super) struct Navigation {
    pub shape: &'static str,
    /// Where a drag has reached, and whether Shift frees it from the grid.
    pub drag: Option<(f64, f64, bool)>,
    pub items: Vec<(String, String)>,
    pub current: Option<String>,
    pub hover: String,
    /// How many clicks led to the action being carried out.
    pub clicks: i64,
    pub hover_ticks: u8,
    pub mouse: (i32, i32),
}
fn switched(on: bool) -> &'static str {
    if on { "on" } else { "off" }
}
fn read_only(name: &str) -> bool {
    matches!(
        name.trim_end_matches(|c: char| c.is_ascii_digit()),
        "vol" | "pan" | "fader" | "masterFader" | "masterPan" | "entry"
    )
}
impl Workspace {
    pub(super) fn visible_control(&self, name: &str) -> bool {
        let Some(r) = self
            .doc
            .element_by_id(name)
            .and_then(|k| self.doc.element_rect(k))
        else {
            return false;
        };
        let x = r.x + r.w * 0.5;
        let y = r.y + r.h * 0.5;
        x > 0.
            && x < self.w as f32
            && y > 0.
            && y < self.h as f32
            && self.target(x as f64, y as f64) == name
    }
    fn descriptor(&self, name: &str, label: &str) -> Option<V> {
        if !self.visible_control(name) {
            return None;
        }
        let rect = self.doc.element_rect(self.doc.element_by_id(name)?)?;
        let x = rect.x.floor().max(0.) as i32;
        let y = rect.y.floor().max(0.) as i32;
        let w = ((rect.x + rect.w).ceil() as i32).min(self.w) - x;
        let h = ((rect.y + rect.h).ceil() as i32).min(self.h) - y;
        Some(
            json!({"id":name,"title":self.control_label(name,label),"x":x,"y":y,"w":w,"h":h,
            "readOnly":read_only(name),
            "revision":self.model["revision"],"notice":self.notices.data["id"],"page":self.page as usize}),
        )
    }
    pub(super) fn accessibility(&self) -> V {
        let controls: Vec<_> = self
            .nav
            .items
            .iter()
            .filter_map(|(name, label)| self.descriptor(name, label))
            .collect();
        json!({"controls":controls})
    }
    pub(super) fn access_event(&mut self, data: &V) -> V {
        let item = &data["control"];
        let name = s(&item["id"]);
        let Some((_, label)) = self.nav.items.iter().find(|(id, _)| id == name) else {
            return V::Null;
        };
        if self.press.is_some() || self.descriptor(name, label).as_ref() != Some(item) {
            return V::Null;
        }
        if data["kind"] == "accessFocus" {
            self.nav.hover.clear();
            self.nav.current = Some(name.to_owned());
            return json!({"focus":item["title"]});
        }
        if yes(&item["readOnly"]) {
            return V::Null;
        }
        self.activate_control(name)
    }
    fn activate_control(&mut self, name: &str) -> V {
        if self.press.is_some() || read_only(name) || !self.visible_control(name) {
            return V::Null;
        }
        if let Some(i) = name
            .strip_prefix("param")
            .and_then(|s| s.parse::<usize>().ok())
            && self.params.get(i).is_some()
            && self.params[i]["scale"] != "boolean"
        {
            self.rebuild = true;
            return self.rack_action("rackValue", i);
        }
        let Some(r) = self
            .doc
            .element_by_id(name)
            .and_then(|k| self.doc.element_rect(k))
        else {
            return V::Null;
        };
        let mut event = json!({"kind":"down","x":r.x+r.w*0.5,"y":r.y+r.h*0.5,"count":1});
        let action = self.interact(&event);
        if self.press.is_none() {
            return action;
        }
        event["kind"] = json!("up");
        self.interact(&event)
    }
    pub(super) fn navigation(&mut self, e: &V) -> Option<V> {
        let key = s(&e["key"]).to_lowercase();
        if key == "tab"
            && (self.nav.current.is_some() || (yes(&e["ctrl"]) && id(&e["command"]) <= 0))
        {
            let count = self.nav.items.len();
            let idx = self
                .nav
                .items
                .iter()
                .position(|(name, _)| Some(name) == self.nav.current.as_ref());
            let back = yes(&e["shift"]);
            let start = idx.unwrap_or(if back { 0 } else { count.saturating_sub(1) });
            for offset in 1..=count {
                let i = (start + if back { count - offset } else { offset }) % count;
                let (name, label) = &self.nav.items[i];
                if self.visible_control(name) {
                    self.nav.current = Some(name.clone());
                    self.nav.hover.clear();
                    return Some(json!({"focus":self.control_label(name,label)}));
                }
            }
            return Some(V::Null);
        }
        let current = self.nav.current.as_ref()?;
        if key == "escape" {
            self.nav.current = None;
            return Some(json!({"focus":"MAGDA"}));
        }
        if matches!(key.as_str(), "return" | "space" | "spacebar") {
            let current = self.nav.current.take().unwrap();
            return Some(self.activate_control(&current));
        }
        if !current.is_empty() {
            self.nav.current = None;
        }
        None
    }
    fn control_label(&self, name: &str, label: &str) -> String {
        if let Some(k) = name
            .strip_prefix("autoGroup")
            .and_then(|v| v.parse::<i64>().ok())
        {
            let track = find(&self.model["tracks"], k);
            let expanded = if self.page == Arrange {
                self.timeline_ui.lanes.open.contains(&k)
            } else {
                !self.timeline_ui.lanes.closed.contains(&k)
            };
            return format!(
                "{} automation / {}",
                if expanded { "Hide" } else { "Show" },
                s(&track["name"])
            );
        }
        if let Some(k) = name
            .strip_prefix("foldTrack")
            .and_then(|v| v.parse::<i64>().ok())
        {
            let (count, folded) = self.parents().get(&k).copied().unwrap_or_default();
            return format!(
                "{} {count} tracks inside {}",
                if folded { "Show" } else { "Hide" },
                s(&find(&self.model["tracks"], k)["name"])
            );
        }
        for (prefix, action) in [
            ("mute", "Mute"),
            ("solo", "Solo"),
            ("arm", "Arm recording"),
            ("vol", "Volume"),
            ("fader", "Volume"),
            ("pan", "Pan"),
            ("route", "Routing"),
        ] {
            if let Some(track) = name
                .strip_prefix(prefix)
                .and_then(|v| v.parse::<i64>().ok())
            {
                let row = find(&self.model["tracks"], track);
                let flag = |field: &str| switched(yes(&row[field]));
                let value = match prefix {
                    "vol" | "fader" => view::db(n(&row["volume"])),
                    "pan" => view::pan(n(&row["pan"])),
                    "mute" => flag("muted").into(),
                    "solo" => flag("soloed").into(),
                    "arm" => flag("recordArmed").into(),
                    _ => String::new(),
                };
                let scope = match (self.track == track, self.agent_track(track)) {
                    (true, true) => "You and agent",
                    (true, false) => "You",
                    (false, true) => "Agent",
                    _ => "",
                };
                return format!("{} / {action} {value} {scope}", s(&row["name"]))
                    .trim()
                    .into();
            }
        }
        if let ("source", track) = input::split(name) {
            return self.source_label(track);
        }
        match name {
            "menu" => "Search commands   /   Ctrl + K".into(),
            "home" => "Return to start   /   Home".into(),
            "play" => format!("{label}   /   Space"),
            "loop" => format!("Loop {}", switched(yes(&self.transport["loopEnabled"]))),
            "click" => format!("Metronome {}   /   C", switched(yes(&self.mix["click"]))),
            "soloAll" if label == "Solo" => "Solo the same tracks again".into(),
            "soloAll" => "Turn off every solo".into(),
            "undo" => "Undo   /   Ctrl + Z".into(),
            "redo" => "Redo   /   Ctrl + Y".into(),
            "signature" => format!("Time signature {label}   /   Project settings"),
            "masterFader" => format!("Master / Volume {}", view::db(n(&self.mix["volume"]))),
            "masterPan" => format!("Master / Pan {}", view::pan(n(&self.mix["pan"]))),
            "masterMute" => format!("Master / Mute {}", switched(yes(&self.mix["muted"]))),
            "masterSound" => "Open Sound   /   V".into(),
            "masterEntry" => "Master / Type a gain".into(),
            "agentProjects" => format!("{label} / Projects and recent renders"),
            _ if matches!(
                input::split(name).0,
                "jobsFolder" | "jobsOpen" | "jobsListen"
            ) =>
            {
                let i = input::split(name).1 as usize;
                self.projects
                    .jobs
                    .get(i)
                    .map(|v| {
                        format!(
                            "{label} / {} / {} / {}",
                            s(&v["name"]),
                            s(&v["agent"]),
                            s(&v["phase"])
                        )
                    })
                    .unwrap_or_else(|| label.into())
            }
            "agentJump" | "agentLocate" => {
                let target = self
                    .agent_destination()
                    .map(|(index, _, _)| s(&self.model["tracks"][index]["name"]))
                    .unwrap_or_default();
                [
                    "Locate agent",
                    s(&self.activity["client"]),
                    s(&self.activity["operation"]),
                    target,
                ]
                .into_iter()
                .filter(|v| !v.is_empty())
                .collect::<Vec<_>>()
                .join(" / ")
            }
            "gainOpen" => "Measure device peaks and review output trims".into(),
            "cfgOpen" => "Configure visible, Mini FX and agent parameters".into(),
            "libScan" => "Index this folder and its subfolders".into(),
            "miniScope" => "Master peaks   /   Open Sound   /   V".into(),
            "samples" => "Browse samples".into(),
            "winBrowser" => "Sounds, instruments and effects   /   Ctrl + Alt + B".into(),
            "ost" => "Open Samurai OST Maker".into(),
            "popout" if !self.docks.detached => "Open this view in its own window".into(),
            "minus" => "Zoom out".into(),
            "plus" => "Zoom in".into(),
            "step" => "Grid".into(),
            "hearNotes" => "Hear notes while editing".into(),
            "joinnotes" => "Join notes on one pitch   /   Ctrl + J".into(),
            "rollSplit" => "Split notes   /   Ctrl + E halves them".into(),
            "legatonotes" => "Stretch each note to the next".into(),
            "snapnotes" => "Quantize to the grid   /   Q".into(),
            "duplicatenotes" => "Duplicate   /   Ctrl + D".into(),
            "tempo" => "Edit tempo".into(),
            "record" => "Record".into(),
            "dockGo0" => "Previous".into(),
            "dockGo1" => "Next".into(),
            _ => label.into(),
        }
    }
    pub(super) fn draw_navigation(&mut self) {
        if let Some(k) = self.doc.element_by_id("readout") {
            let own = || Some((self.drag_note()?, self.nav.drag?));
            let own = own().map(|(text, (x, y, _))| (text, x, y));
            let style = if let Some((text, x, y)) = self.board.chip.clone().or(own) {
                let width = text.chars().count() as i32 * 7 + 22;
                let x = (x as i32 + 14).min(self.w - width - 6).max(0);
                let y = if y > 175. {
                    y as i32 - 36
                } else {
                    y as i32 + 20
                };
                self.doc.set_text(k, &text);
                format!("left:{x}px;top:{y}px;width:{width}px;height:25px")
            } else {
                "display:none".into()
            };
            self.doc.set_attr(k, "style", Some(&style));
        }
        if let Some(k) = self.doc.element_by_id("focusRing") {
            let rect = self
                .nav
                .current
                .as_ref()
                .filter(|n| self.visible_control(n))
                .and_then(|n| self.doc.element_by_id(n))
                .and_then(|n| self.doc.element_rect(n));
            let style = if let Some(r) = rect {
                format!(
                    "left:{}px;top:{}px;width:{}px;height:{}px",
                    r.x - 2.,
                    r.y - 2.,
                    r.w + 4.,
                    r.h + 4.
                )
            } else {
                "display:none".into()
            };
            self.doc.set_attr(k, "style", Some(&style));
        }
        if let Some(k) = self.doc.element_by_id("hint") {
            let stone = self.stone_hint().filter(|_| self.stone_shown());
            if (self.nav.hover_ticks >= 12 || stone.is_some())
                && self.press.is_none()
                && !self.nav.hover.is_empty()
                && self.model["preferences"]["ShowTooltips"] != false
                && let Some(text) = match input::split(&self.nav.hover).0 {
                    "heightTrack" | "heightAuto" => {
                        Some("Drag to resize / Double-click to reset".into())
                    }
                    "point" | "localpoint" => self.point_hint(),
                    _ if stone.is_some() => stone,
                    _ => self
                        .nav
                        .items
                        .iter()
                        .find(|(n, _)| *n == self.nav.hover)
                        .map(|(name, label)| self.control_label(name, label)),
                }
            {
                let width = (text.chars().count() as i32 * 7 + 24).clamp(64, 320);
                let (mx, my) = self.nav.mouse;
                let x = (mx + 12).min(self.w - width - 6).max(0);
                let y = if my + 55 >= self.h { my - 40 } else { my + 20 };
                self.doc.set_text(k, &text);
                self.doc.set_attr(
                    k,
                    "style",
                    Some(&format!("left:{x}px;top:{y}px;width:{width}px;height:30px")),
                );
            } else {
                self.doc.set_attr(k, "style", Some("display:none"));
            }
        }
    }
}
