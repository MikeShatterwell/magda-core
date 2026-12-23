// SPDX-License-Identifier: GPL-3.0-or-later
//! Line icons on a 16 by 16 grid. Text glyphs change shape with the fallback font.
use super::view::PageMarkup;
use std::fmt::Write;

pub(super) const HOME: &str = "<path d='M3.5 3v10'/><path class='f' d='M13 3v10L6 8z'/>";
pub(super) const PLAY: &str = "<path class='f' d='M4.5 2.5L13 8l-8.5 5.5z'/>";
pub(super) const STOP: &str = "<rect class='f' x='3.5' y='3.5' width='9' height='9' rx='1'/>";
pub(super) const RECORD: &str = "<circle class='f' cx='8' cy='8' r='4.6'/>";
pub(super) const LOOP: &str = "<path d='M2.5 8V6.5a2.5 2.5 0 0 1 2.5-2.5h7.5M10.3 1.8L12.5 4l-2.2 2.2M13.5 8v1.5a2.5 2.5 0 0 1-2.5 2.5H3.5M5.7 9.8L3.5 12l2.2 2.2'/>";
pub(super) const CLICK: &str = "<path d='M6 2.5h4l3 11H3zM8 10.5l5-7M4.3 10.5h7.4'/>";
pub(super) const UNDO: &str = "<path d='M6 2.8L2.8 6 6 9.2M3 6h6.2a3.6 3.6 0 0 1 0 7.2H6.5'/>";
pub(super) const REDO: &str = "<path d='M10 2.8L13.2 6 10 9.2M13 6H6.8a3.6 3.6 0 0 0 0 7.2h2.7'/>";
pub(super) const PLUS: &str = "<path d='M8 3v10M3 8h10'/>";
pub(super) const MINUS: &str = "<path d='M3 8h10'/>";
pub(super) const LEFT: &str = "<path d='M10 3.5L5.5 8l4.5 4.5'/>";
pub(super) const RIGHT: &str = "<path d='M6 3.5L10.5 8 6 12.5'/>";
pub(super) const MORE: &str = "<circle class='f' cx='3.5' cy='8' r='0.8'/><circle class='f' cx='8' cy='8' r='0.8'/><circle class='f' cx='12.5' cy='8' r='0.8'/>";
pub(super) const OPEN: &str = "<path d='M9.5 3H13v3.5M13 3L7.5 8.5M7 4H3.5v8.5H12V9'/>";
pub(super) const CHECK: &str = "<path d='M3 8.5l3.2 3.2L13 4.8'/>";

/// Draws `shape` centred in `area`, over whatever takes the clicks. `ink` is
/// a colour, or a class such as `ink` or `soft` that follows the theme.
pub(super) fn draw(
    b: &mut PageMarkup,
    (x, y, w, h): (i32, i32, i32, i32),
    size: i32,
    shape: &str,
    ink: &str,
) {
    let (l, t) = (x + (w - size) / 2, y + (h - size) / 2 + b.offset());
    let (class, colour) = if ink.starts_with('#') {
        ("", format!(";color:{ink}"))
    } else {
        (ink, String::new())
    };
    write!(
        b.html,
        "<svg class='icon {class}' viewBox='0 0 16 16' style='left:{l}px;top:{t}px;width:{size}px;height:{size}px{colour}'>{shape}</svg>"
    )
    .unwrap();
}
