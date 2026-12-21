// SPDX-License-Identifier: GPL-3.0-or-later
use super::*;
#[derive(Default)]
pub(super) struct Navigation {
    pub items: Vec<(String, String)>,
    pub current: Option<String>,
    pub hover: String,
    pub hover_ticks: u8,
    pub mouse: (i32, i32),
}
impl Workspace {
    fn visible_control(&self, name: &str) -> bool {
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
            return Some(if self.visible_control(&current) {
                self.action(&current)
            } else {
                V::Null
            });
        }
        if !current.is_empty() {
            self.nav.current = None;
        }
        None
    }
    fn control_label(&self, name: &str, label: &str) -> String {
        for (prefix, action) in [
            ("mute", "Mute"),
            ("solo", "Solo"),
            ("arm", "Arm recording"),
            ("vol", "Volume"),
            ("pan", "Pan"),
            ("route", "Routing"),
        ] {
            if let Some(track) = name
                .strip_prefix(prefix)
                .and_then(|v| v.parse::<i64>().ok())
            {
                return format!(
                    "{}   /   {action}",
                    s(&find(&self.model["tracks"], track)["name"])
                );
            }
        }
        match name {
            "menu" => "Search commands   /   Ctrl + K".into(),
            "home" => "Return to start".into(),
            "samples" => "Browse samples   /   F12".into(),
            "ost" => "Open Samurai OST Maker".into(),
            "popout" if !self.docks.detached => "Open this view in its own window".into(),
            "minus" => "Zoom out".into(),
            "plus" => "Zoom in".into(),
            "step" => "Change grid division".into(),
            "tempo" => "Edit tempo".into(),
            "record" => "Record".into(),
            "dockGo0" => "Previous".into(),
            "dockGo1" => "Next".into(),
            _ => label.into(),
        }
    }
    pub(super) fn draw_navigation(&mut self) {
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
            if self.nav.hover_ticks >= 12
                && self.press.is_none()
                && !self.nav.hover.is_empty()
                && self.model["preferences"]["ShowTooltips"] != false
                && let Some((name, label)) =
                    self.nav.items.iter().find(|(n, _)| *n == self.nav.hover)
            {
                let text = self.control_label(name, label);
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
