// SPDX-License-Identifier: GPL-3.0-or-later
//! Non-modal desktop load feedback. Only the start, end and collapse change
//! layout. Device completions update the same Ruin text and progress nodes.
use super::*;
use view::PageMarkup;

#[derive(Default)]
pub(super) struct Loading {
    data: V,
    pub compact: bool,
}

impl Workspace {
    pub(super) fn loading_event(&mut self, data: V) {
        let visible = yes(&data["visible"]);
        if visible != self.loading.data.is_object() {
            self.rebuild = true;
            self.loading.compact = false;
        }
        self.loading.data = if visible { data } else { V::Null };
        if !self.rebuild && visible {
            self.update_loading();
        }
    }

    fn loading_bounds(&self) -> (i32, i32, i32, i32) {
        let compact = self.loading.compact;
        let width = (self.w - 28).min(if compact { 246 } else { 394 }).max(1);
        let height = if compact { 37 } else { 87 };
        (self.w - width - 14, self.h - height - 43, width, height)
    }

    pub(super) fn draw_loading(&self, b: &mut PageMarkup) {
        if !self.loading.data.is_object() {
            return;
        }
        let (x, y, w, h) = self.loading_bounds();
        let small = self.loading.compact;
        // The whole card is one target. It never sends clicks to controls
        // under its surface, or steals focus from an ongoing drag or edit.
        b.add("loadingToggle","item",(x,y,w,h),if small {"+"} else {"-"},
            "background:linear-gradient(115deg,#193444,#162333);border:1px solid #476379;border-radius:9px;color:#bad1e4;font-size:18px;justify-content:flex-end;padding-right:13px");
        if let Some((_, label)) = b.controls.last_mut() {
            *label = if small {
                "Expand loading details"
            } else {
                "Minimize loading details"
            }
            .into();
        }
        let controls = b.controls.len();
        let left = x + 15;
        b.add(
            "loadingTitle",
            "nohit",
            (
                left,
                y + if small { 3 } else { 8 },
                w - if small { 54 } else { 128 },
                27,
            ),
            " ",
            "font-size:13px;color:#90ebda;font-weight:650",
        );
        if !small {
            b.add(
                "loadingTime",
                "nohit",
                (x + w - 125, y + 8, 76, 27),
                " ",
                "font-size:12px;color:#b6cbdf;justify-content:flex-end",
            );
            b.add(
                "loadingDetail",
                "nohit",
                (left, y + 35, w - 68, 24),
                " ",
                "font-size:13px;color:#e9eff8;font-weight:550",
            );
        }
        b.add(
            "",
            "nohit",
            (left, y + h - 11, w - 58, 4),
            "",
            "background:#081522;border-radius:2px",
        );
        b.add("loadingFill", "nohit", (left, y + h - 11, 1, 4), "", "");
        b.controls.truncate(controls);
    }

    pub(super) fn update_loading(&mut self) {
        let data = &self.loading.data;
        if data.is_null() {
            return;
        }
        let Some(bar) = self.doc.element_by_id("loadingFill") else {
            return;
        };
        let total = id(&data["total"]).max(0);
        let done = id(&data["done"]).clamp(0, total);
        let failed = id(&data["failed"]).max(0);
        let seconds = id(&data["seconds"]).max(0);
        let finished = total > 0 && done == total;
        let title = if total == 0 {
            "Opening project".into()
        } else if finished {
            if failed > 0 {
                format!("{failed} of {total} devices failed")
            } else if total == 1 {
                "Device loaded".into()
            } else {
                format!("{total} devices loaded")
            }
        } else if self.loading.compact {
            format!("Devices    {done} / {total}")
        } else {
            format!("Loading devices    {done} / {total}")
        };
        let detail = if finished {
            if failed > 0 {
                "Check the affected tracks before playback."
            } else {
                "Device queue complete."
            }
        } else {
            s(&data["detail"])
        };
        let elapsed = format!("{}:{:02}", seconds / 60, seconds % 60);
        for (key, value) in [
            ("loadingTitle", title.as_str()),
            ("loadingDetail", detail),
            ("loadingTime", elapsed.as_str()),
        ] {
            if let Some(node) = self.doc.element_by_id(key) {
                self.doc.set_text(node, value);
            }
        }
        let (x, y, w, h) = self.loading_bounds();
        let span = (w - 58).max(1);
        // File parsing has no byte count. Only plugin completion is determinate.
        let (left, width) = if total > 0 {
            (0, ((span as i64 * done) / total) as i32)
        } else {
            (span * (seconds.rem_euclid(4) as i32) / 4, span / 4)
        };
        let ink = if failed > 0 { "#ffae7d" } else { "#69ecd2" };
        self.doc.set_attr(
            bar,
            "style",
            Some(&format!(
                "left:{}px;top:{}px;width:{}px;height:4px;background:{ink};border-radius:2px",
                x + 15 + left,
                y + h - 11,
                width.max(1)
            )),
        );
        if !self.dirty && !self.rebuild && x >= 0 && y >= 0 {
            self.strips.push((x, y, w, h));
        }
        self.dirty = true;
    }
}
