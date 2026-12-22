// SPDX-License-Identifier: GPL-3.0-or-later
use super::*;
use view::{GRID, KEY, PageMarkup};

#[derive(Clone, Copy)]
pub(super) struct Bar {
    vertical: bool,
    start: i32,
    span: i32,
    cross: i32,
    thumb: i32,
    size: i32,
    maximum: f64,
}
impl Bar {
    fn new(
        vertical: bool,
        (start, span, cross): (i32, i32, i32),
        extent: f64,
        visible: f64,
        pos: f64,
    ) -> Option<Self> {
        if extent <= visible || span < 40 || visible <= 0. {
            return None;
        }
        let size = (visible / extent * span as f64)
            .round()
            .clamp(28., span as f64 - 1.) as i32;
        let maximum = extent - visible;
        let thumb = start + ((span - size) as f64 * (pos / maximum).clamp(0., 1.)).round() as i32;
        Some(Self {
            vertical,
            start,
            span,
            cross,
            thumb,
            size,
            maximum,
        })
    }
    fn bounds(self, thumb: bool) -> (i32, i32, i32, i32) {
        let (at, len) = if thumb {
            (self.thumb, self.size)
        } else {
            (self.start, self.span)
        };
        if self.vertical {
            (self.cross, at, 10, len)
        } else {
            (at, self.cross, len, 10)
        }
    }
    fn name(self) -> &'static str {
        if self.vertical {
            "scrollRows"
        } else {
            "scrollTime"
        }
    }
}
#[derive(Default)]
pub(super) struct Timeline {
    pub fade: u8,
    pub window_origin: i32,
    pub thumb_origin: i32,
    pub wheel_remainder: f64,
    pub painted_scroll: i32,
    pub shift: bool,
    pub lanes: lane_layout::Lanes,
    pub palette: bool,
    pub arrange: usize,
    pub position: Option<(f64, f64, i32)>,
    pub track_type: usize,
    pub after_create: Option<i64>,
    pub notes: Option<usize>,
}
impl Workspace {
    pub(super) fn tool(&self) -> usize {
        match self.page {
            Notes => self.timeline_ui.notes.unwrap_or(usize::from(yes(
                &self.model["preferences"]["FlStyleNoteEditing"]
            ))),
            Arrange => self.timeline_ui.arrange,
            _ => 0,
        }
    }
    pub(super) fn tool_menu(&self, b: &mut PageMarkup) {
        b.controls.clear();
        let x = (self.nav.mouse.0 - 90).clamp(8, (self.w - 206).max(8));
        let y = (self.nav.mouse.1 - 15).clamp(90, (self.h - 218).max(90));
        b.add(
            "toolOutside",
            "",
            (0, 0, self.w, self.h),
            "",
            "background:#04091159",
        );
        b.add(
            "toolBox",
            "sheet",
            (x, y, 196, if self.page == Arrange { 208 } else { 140 }),
            "",
            "",
        );
        b.text("cap", (x + 12, y + 4, 174, 23), "EDIT TOOLS");
        for (i, label) in [
            "Select and move",
            "Draw MIDI clip",
            "Erase",
            "Split",
            "Slip content",
        ]
        .iter()
        .take(if self.page == Arrange { 5 } else { 3 })
        .enumerate()
        {
            b.button(
                &format!("editTool{i}"),
                (x + 10, y + 29 + 34 * i as i32, 176, 29),
                if self.page == Notes && i == 1 {
                    "Draw notes"
                } else {
                    label
                },
                self.tool() == i,
            );
        }
    }
    pub(super) fn scroll_bars(&self) -> [Option<Bar>; 2] {
        if !matches!(self.page, Arrange | Notes | Automation) || self.docks.manager {
            return [None, None];
        }
        let left = self.left();
        let end = self.end();
        let bottom = self.bottom() - self.expression_height();
        let visible = (end - left - 10) as f64 / self.zoom;
        let length = if self.page == Notes {
            n(&self.clip()["lengthBeats"])
        } else {
            let initial =
                n(&self.model["preferences"]["DefaultTimelineLengthBars"]).max(16.) * self.bar();
            rows(&self.model["clips"])
                .iter()
                .filter(|v| v["view"] != "session")
                .chain(rows(&self.model["automationClips"]))
                .map(|v| n(&v["startBeat"]) + n(&v["lengthBeats"]) + self.bar())
                .fold(initial, f64::max)
        };
        let horizontal = Bar::new(
            false,
            (left, end - left - 11, bottom - 10),
            length.max(self.start + visible),
            visible,
            self.start,
        );
        let (extent, visible_rows, offset) = if self.page == Notes {
            (
                128.,
                ((bottom - GRID - 10) / KEY).max(1) as f64,
                127 - self.top,
            )
        } else {
            let layout = self.row_layout();
            let visible = (bottom - GRID - 10).max(1) as f64;
            (
                visible + layout.max as f64,
                visible,
                self.scroll.min(layout.max),
            )
        };
        let x = if yes(&self.model["preferences"]["ScrollbarOnLeft"]) {
            0
        } else {
            end - 10
        };
        let vertical = Bar::new(
            true,
            (GRID, bottom - GRID - 11, x),
            extent,
            visible_rows,
            offset as f64,
        );
        [horizontal, vertical]
    }
    pub(super) fn show_bars(&mut self) {
        if self.timeline_ui.fade == 0
            && yes(&self.model["preferences"]["MainViewScrollbarsAutoHide"])
        {
            self.rebuild = true;
        }
        self.timeline_ui.fade = 26;
    }
    pub(super) fn draw_bars(&self, b: &mut PageMarkup) {
        if yes(&self.model["preferences"]["MainViewScrollbarsAutoHide"])
            && self.timeline_ui.fade == 0
        {
            return;
        }
        for bar in self.scroll_bars().into_iter().flatten() {
            b.add(
                bar.name(),
                "",
                bar.bounds(false),
                "",
                "background:#0a121be0",
            );
            b.add(
                if bar.vertical { "rowsThumb" } else { "" },
                "nohit",
                bar.bounds(true),
                "",
                "background:#546a80;border:2px solid #0a121b;border-radius:5px",
            );
        }
    }
    pub(super) fn scrollbar(&self, what: &str) -> Option<Bar> {
        if !matches!(what, "scrollTime" | "scrollRows") {
            return None;
        }
        self.scroll_bars()
            .into_iter()
            .flatten()
            .find(|b| b.name() == what)
    }
    pub(super) fn move_bar(&mut self, p: &Press, x: f64, y: f64) {
        let Some(bar) = p.scrollbar else {
            return;
        };
        let (first, now) = if bar.vertical { (p.y, y) } else { (p.x, x) };
        let delta = first - bar.thumb as f64;
        let grab = if delta >= 0. && delta <= bar.size as f64 {
            delta
        } else {
            bar.size as f64 * 0.5
        };
        let value = ((now - bar.start as f64 - grab) / (bar.span - bar.size) as f64).clamp(0., 1.)
            * bar.maximum;
        if !bar.vertical {
            self.start = value;
        } else if self.page == Notes {
            self.top = 127 - value.round() as i32;
        } else {
            self.show_bars();
            self.scroll_tracks(value.round() as i32);
            return;
        }
        self.rebuild = true;
        self.show_bars();
    }
    pub(super) fn row_pad(&self) -> i32 {
        (self.bottom() - GRID).clamp(320, 1152)
    }
    // Keep nearby rows on both sides. Ruin updates hit testing with the
    // scroll offset and the raster pass moves already painted pixels.
    pub(super) fn scroll_tracks(&mut self, to: i32) {
        let max = self.row_layout().max;
        let next = to.clamp(0, max);
        if next == self.scroll {
            return;
        }
        self.scroll = next;
        self.timeline_ui.shift = !self.dirty
            && !self.rebuild
            && self.nav.current.is_none()
            && !self.timeline_ui.palette
            && !self.docks.manager
            && self.doc.element_by_id("trackViewport").is_some();
        if self.rebuild
            || (next - self.timeline_ui.window_origin).abs() > self.row_pad()
            || self.doc.element_by_id("trackViewport").is_none()
        {
            self.rebuild = true;
        } else {
            self.position_tracks();
        }
    }
    pub(super) fn position_tracks(&mut self) {
        if let Some(node) = self.doc.element_by_id("trackViewport") {
            self.doc.scroll_to(node, (0., self.scroll as f32));
            if let Some(thumb) = self.doc.element_by_id("rowsThumb")
                && let Some(bar) = self.scroll_bars()[1]
            {
                let delta = bar.thumb - self.timeline_ui.thumb_origin;
                self.doc.set_translate(thumb, Some((0., delta as f32)));
            }
        }
    }
    pub(super) fn prepare_tracks(&mut self) {
        self.scroll = self.scroll.clamp(0, self.row_layout().max);
        self.timeline_ui.window_origin = self.scroll;
        self.timeline_ui.thumb_origin = self.scroll_bars()[1].map_or(0, |bar| bar.thumb);
    }
    pub(super) fn mixer_fx(&self) -> i32 {
        if yes(&self.model["preferences"]["MixerShowFxChain"]) {
            ((self.h - 428) / 27).clamp(0, 4)
        } else {
            0
        }
    }
    pub(super) fn mixer_height(&self) -> i32 {
        (self.h - 363 - 27 * self.mixer_fx()).max(44)
    }
}
