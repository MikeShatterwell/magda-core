// SPDX-License-Identifier: GPL-3.0-or-later
use super::*;
use view::{GRID, KEY, PageMarkup};

pub(super) const RULER: i32 = 96;
const THUMB: &str = "background:#546a80;border:2px solid #0a121b;border-radius:5px";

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
// A clip name inside the time area, with its clip's extent.
pub(super) struct Label {
    pub node: ruin::dom::NodeId,
    pub l: i32,
    pub r: i32,
    pub width: i32,
}
#[derive(Default)]
pub(super) struct Timeline {
    pub fade: u8,
    pub window_origin: i32,
    pub thumb_origin: i32,
    pub wheel_remainder: f64,
    pub painted_scroll: i32,
    pub painted_start: i32,
    pub painted_zoom: f64,
    pub shift: bool,
    // The pending rebuild only extends the retained window.
    pub reanchor: bool,
    // Axes that ran out of retained content. Only these get a margin.
    pub grow: (bool, bool),
    pub window_start: i32,
    pub pad: (i32, i32),
    pub labels: Vec<Label>,
    pub unhovered: Vec<String>,
    pub lanes: lane_layout::Lanes,
    pub palette: bool,
    pub arrange: usize,
    pub position: Option<(f64, f64, i32)>,
    pub track_type: usize,
    pub after_create: Option<i64>,
    /// Track headers chosen together with Ctrl or Shift.
    pub picked: std::collections::BTreeSet<i64>,
    pub soloed: Vec<i64>,
    pub new_bus: bool,
    pub notes: Option<usize>,
    /// Piano roll row height, or 0 for the default.
    pub key: i32,
    /// Show what other tracks play behind the notes.
    pub ghosts: bool,
    /// The key and scale card is open.
    pub scales: bool,
    pub draft: Option<curves::Draft>,
    /// Where a drag holds the playhead, until the button is let go.
    pub scrub: Option<f64>,
    /// Lane readings that changed since the last paint.
    pub read: Vec<String>,
    pub now: std::collections::HashMap<i64, String>,
}
impl Workspace {
    pub(super) fn key_height(&self) -> i32 {
        match self.timeline_ui.key {
            0 => KEY,
            h => h,
        }
    }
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
        b.add("toolBox", "sheet", (x, y, 196, 208), "", "");
        b.text("cap", (x + 12, y + 4, 174, 23), "EDIT TOOLS");
        for (i, label) in [
            "Select and move",
            "Draw MIDI clip",
            "Erase",
            "Split",
            "Slip content",
        ]
        .iter()
        .enumerate()
        {
            b.button(
                &format!("editTool{i}"),
                (x + 10, y + 29 + 34 * i as i32, 176, 29),
                if self.page == Notes {
                    ["Select and move", "Draw notes", "Erase", "Slice", "Paint"][i]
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
                ((bottom - self.grid_top() - 10) / self.key_height()).max(1) as f64,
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
            (self.grid_top(), bottom - self.grid_top() - 11, x),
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
            self.timeline_ui.reanchor = false;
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
                if bar.vertical {
                    "rowsThumb"
                } else {
                    "timeThumb"
                },
                "nohit",
                bar.bounds(true),
                "",
                THUMB,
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
            self.show_bars();
            self.scroll_time(value);
            return;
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
    pub(super) fn start_px(&self) -> i32 {
        (self.start * self.zoom).round() as i32
    }
    // The time axis moves by whole pixels so painted columns can be reused.
    pub(super) fn scroll_time(&mut self, to: f64) {
        let before = self.start_px();
        let had_bar = self.scroll_bars()[0].is_some();
        let next = (to.max(0.) * self.zoom).round();
        if next as i32 == before {
            return;
        }
        self.start = next / self.zoom;
        if self.scroll_bars()[0].is_some() != had_bar {
            self.rebuild = true;
            self.timeline_ui.reanchor = false;
        }
        self.slide();
    }
    // Keep nearby rows and bars on every side. Ruin updates hit testing with
    // the scroll offset and the raster pass moves already painted pixels.
    pub(super) fn scroll_tracks(&mut self, to: i32) {
        let max = self.row_layout().max;
        let next = to.clamp(0, max);
        if next == self.scroll {
            return;
        }
        self.scroll = next;
        self.slide();
    }
    fn slide(&mut self) {
        let retained = self.doc.element_by_id("timeViewport").is_some();
        let pending = self.rebuild && !self.timeline_ui.reanchor;
        let ui = &self.timeline_ui;
        let smooth = !self.dirty
            && !pending
            && retained
            && self.nav.current.is_none()
            && self.toast.is_empty()
            && !ui.palette
            && !self.docks.manager
            && !rows(&self.model["tracks"]).is_empty();
        let outside = (
            (self.start_px() - ui.window_start).abs() > ui.pad.0,
            (self.scroll - ui.window_origin).abs() > ui.pad.1,
        );
        self.timeline_ui.shift = smooth;
        if smooth {
            self.drop_hover();
        }
        if pending || !retained || outside.0 || outside.1 {
            // Keep a margin the other axis already has, for diagonal scrolling.
            let pad = self.timeline_ui.pad;
            let grow = &mut self.timeline_ui.grow;
            *grow = (
                grow.0 || outside.0 || pad.0 > 0,
                grow.1 || outside.1 || pad.1 > 0,
            );
            self.timeline_ui.reanchor = smooth;
            self.rebuild = true;
        } else if !self.rebuild {
            self.position_tracks();
        }
    }
    /// The playhead in song beats, as drawn.
    pub(super) fn position(&self) -> f64 {
        self.timeline_ui
            .scrub
            .unwrap_or_else(|| n(&self.transport["positionBeats"]))
    }
    pub(super) fn on_playhead(&self, x: f64, reach: f64) -> bool {
        let at = self.at(self.position() - self.origin());
        at >= self.left() as f64 && (x - at).abs() <= reach
    }
    /// The lower half of the ruler sets the loop. The rest moves the playhead.
    pub(super) fn on_loop_strip(&self, y: f64) -> bool {
        y >= (self.ruler_top() + 20) as f64
    }
    /// Turn a plain press on the ruler or the playhead into moving the playhead.
    pub(super) fn grab_playhead(&mut self, shift: bool) {
        let Some(p) = &self.press else { return };
        if shift || p.ctrl || p.alt || self.editing.is_some() {
            return;
        }
        let near = match input::split(&p.target).0 {
            "ruler" => self.on_playhead(p.x, 7.),
            "lane" => {
                if self.page != Arrange
                    || self.tool() != 0
                    || p.clicks > 1
                    || !self.on_playhead(p.x, 4.)
                {
                    return;
                }
                true
            }
            _ => return,
        };
        if !near && self.on_loop_strip(p.y) {
            return;
        }
        // A press elsewhere on the ruler brings the playhead to it at once.
        let x = p.x;
        if let Some(p) = &mut self.press {
            p.target = "playhead".into();
        }
        if !near {
            self.scrub_to(x);
        }
    }
    pub(super) fn scrub_to(&mut self, x: f64) {
        let x = x.clamp(self.left() as f64, self.end() as f64);
        self.timeline_ui.scrub = Some(self.snap(self.beat(x)).max(0.) + self.origin());
        self.rebuild = true;
    }
    // Content moves away from a resting pointer. Its highlight returns with
    // the next move, and is repainted wherever that element has gone.
    fn drop_hover(&mut self) {
        if let Some(at) = self.small_hot {
            let key = self.small.iter().rev().find(|s| s.at == at).map(|s| s.key);
            self.timeline_ui
                .unhovered
                .extend(key.map(|k| format!("clip{k}")));
            self.small_hover("");
        }
        let user = User::FIRST;
        let mut node = self.doc.hovered(user);
        while let Some(k) = node {
            if let Some(name) = self.targets.get(&k) {
                self.timeline_ui.unhovered.push(name.clone());
                break;
            }
            node = self.doc.tree().get(k).and_then(|v| v.parent());
        }
        if self.doc.hovered(user).is_some() {
            self.doc.set_hovered(user, None);
        }
    }
    pub(super) fn position_tracks(&mut self) {
        let x = self.start_px();
        if let Some(node) = self.doc.element_by_id("trackViewport") {
            self.doc.scroll_to(node, (0., self.scroll as f32));
        }
        for name in ["timeViewport", "rulerViewport"] {
            if let Some(node) = self.doc.element_by_id(name) {
                self.doc.scroll_to(node, (x as f32, 0.));
            }
        }
        // A clip that starts before the view keeps its name in sight.
        for &Label { node, l, r, width } in &self.timeline_ui.labels {
            let offset = if l < x && r > x {
                (x - l).min((r - l - width - 12).max(0))
            } else {
                0
            };
            self.doc
                .set_translate(node, (offset > 0).then_some((offset as f32, 0.)));
        }
        self.place_cursor();
        let [time, tracks] = self.scroll_bars();
        if let Some(thumb) = self.doc.element_by_id("rowsThumb")
            && let Some(bar) = tracks
        {
            let delta = bar.thumb - self.timeline_ui.thumb_origin;
            self.doc.set_translate(thumb, Some((0., delta as f32)));
        }
        if let Some(thumb) = self.doc.element_by_id("timeThumb")
            && let Some(bar) = time
        {
            let (x, y, w, h) = bar.bounds(true);
            let style = format!("left:{x}px;top:{y}px;width:{w}px;height:{h}px;{THUMB}");
            self.doc.set_attr(thumb, "style", Some(&style));
        }
    }
    pub(super) fn prepare_tracks(&mut self) {
        let layout = self.row_layout();
        self.scroll = self.scroll.clamp(0, layout.max);
        self.start = f64::from(self.start_px()) / self.zoom;
        self.timeline_ui.window_origin = self.scroll;
        self.timeline_ui.window_start = self.start_px();
        let grow = std::mem::take(&mut self.timeline_ui.grow);
        let width = (self.end() - self.left()).max(0);
        self.timeline_ui.pad = (
            if grow.0 { width * 3 / 4 } else { 0 },
            if grow.1 { self.row_pad() } else { 0 },
        );
        self.timeline_ui.thumb_origin = self.scroll_bars()[1].map_or(0, |bar| bar.thumb);
    }
    // Move what is already on screen and list the areas that still need paint.
    pub(super) fn reuse_frame(&mut self, dx: i32, dy: i32) {
        let (left, end, bottom) = (self.left(), self.end(), self.bottom());
        let left_bar = yes(&self.model["preferences"]["ScrollbarOnLeft"]);
        if dy != 0 {
            self.strips.extend(raster::shift_tracks(
                &mut self.frame,
                self.w,
                end,
                bottom,
                dy,
                left_bar,
            ));
        }
        if dx != 0 {
            let right = if left_bar { end } else { end - 10 };
            let height = bottom - RULER;
            let area = (left, RULER, right - left, height - 10);
            raster::shift_time(&mut self.frame, self.w, area, dx);
            // The playhead moves with the bars but overhangs both edges.
            let x = self.at(self.position()).round() as i32;
            for edge in [left, end] {
                if (x - edge).abs() < 14 || (x + dx - edge).abs() < 14 {
                    self.strips
                        .push((edge - 8, RULER, (self.w - edge + 8).min(16), height));
                }
            }
            // Names follow the view edge. Old ones have moved with the bars.
            let now = self.start_px();
            let names = self
                .timeline_ui
                .labels
                .iter()
                .filter(|v| [now, now - dx].iter().any(|x| v.l < *x && v.r > *x))
                .map(|v| v.width + 16 + dx.abs())
                .max()
                .unwrap_or(0)
                .min(right - left);
            // Each strip has a fixed cost, so join neighbours.
            if dx > 0 {
                self.strips
                    .push((right - dx, RULER, end - right + dx, height));
            } else if right < end {
                self.strips.push((right, RULER, end - right, height));
            }
            let exposed = names.max(-dx);
            if exposed > 0 {
                self.strips.push((left, RULER, exposed, height));
            }
            self.strips.push((0, bottom - 10, end, 10));
        }
        for name in std::mem::take(&mut self.timeline_ui.unhovered) {
            self.strips.extend(self.control_bounds(&name));
        }
    }
    pub(super) fn mixer_fx(&self) -> i32 {
        if yes(&self.model["preferences"]["MixerShowFxChain"]) {
            ((self.h - 428) / 27).clamp(0, 4)
        } else {
            0
        }
    }
    pub(super) fn mixer_height(&self) -> i32 {
        (self.h - 351 - 27 * self.mixer_fx()).max(44)
    }
}
