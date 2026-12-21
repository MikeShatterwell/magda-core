// SPDX-License-Identifier: GPL-3.0-or-later
use super::*;
use view::PageMarkup;

#[derive(Default)]
pub(super) struct Notices {
    pub data: V,
    offset: usize,
    discard: bool,
    checked: bool,
}
impl Workspace {
    pub(super) fn receive_notice(&mut self, data: V) {
        if data["id"] != self.notices.data["id"] {
            self.notices.offset = 0;
            self.notices.discard = false;
            self.notices.checked = false;
            self.nav.current = None;
            self.press = None;
            self.context = None;
        }
        self.notices.data = if id(&data["id"]) > 0 { data } else { V::Null };
        self.rebuild = true;
    }
    pub(super) fn notice_action(&mut self, name: &str) -> V {
        let v = &self.notices.data;
        if yes(&v["cancelling"]) {
            return V::Null;
        }
        if matches!(name, "noticePrev" | "noticeNext") {
            let step = self.notice_capacity() as isize;
            self.scroll_notice(if name == "noticePrev" { -step } else { step });
            return V::Null;
        }
        let choice = match name {
            "noticeOption" if !s(&v["option"]).is_empty() => {
                self.notices.checked = !self.notices.checked;
                self.rebuild = true;
                return V::Null;
            }
            "noticeCancel" => 0,
            "noticeAccept" if !s(&v["accept"]).is_empty() => 1,
            "noticeAlternate" if !s(&v["alternate"]).is_empty() => {
                if !self.notices.discard && v["confirmAlternate"] != "" {
                    self.notices.discard = true;
                    self.rebuild = true;
                    return V::Null;
                }
                2
            }
            _ => return V::Null,
        };
        let mut args = json!({"id":v["id"],"choice":choice});
        if !s(&v["option"]).is_empty() {
            args["checked"] = self.notices.checked.into();
        }
        op("workspace.notice", args)
    }
    fn notice_capacity(&self) -> usize {
        if yes(&self.notices.data["review"]) {
            ((self.h - 200) / 23).clamp(5, 22) as usize
        } else {
            5
        }
    }
    fn scroll_notice(&mut self, delta: isize) {
        self.notices.offset = self.notices.offset.saturating_add_signed(delta).min(
            self.notice_lines()
                .len()
                .saturating_sub(self.notice_capacity()),
        );
        self.rebuild = true;
    }
    fn notice_lines(&self) -> Vec<String> {
        let mut lines = vec![];
        let review = yes(&self.notices.data["review"]);
        let chars = (((self.w - 36).min(if review { 850 } else { 600 }) - 56)
            / if review { 10 } else { 8 })
        .max(1) as usize;
        for line in s(&self.notices.data["body"]).lines() {
            let mut remaining = line.trim();
            while let Some((pos, _)) = remaining.char_indices().nth(chars) {
                let cut = remaining[..pos]
                    .rfind(' ')
                    .filter(|k| *k > pos / 2)
                    .unwrap_or(pos);
                lines.push(remaining[..cut].to_string());
                remaining = remaining[cut..].trim_start();
            }
            lines.push(remaining.into());
        }
        lines
    }
    pub(super) fn notice_input(&mut self, e: &V) -> V {
        let key = s(&e["key"]).to_lowercase();
        if key == "escape" {
            return self.notice_action("noticeCancel");
        }
        if key == "return" && s(&self.notices.data["cancel"]).is_empty() {
            return self.notice_action("noticeAccept");
        }
        let delta = match key.as_str() {
            "page up" => -(self.notice_capacity() as isize),
            "page down" => self.notice_capacity() as isize,
            "up" | "cursor up" => -1,
            "down" | "cursor down" => 1,
            _ if e["kind"] == "wheel" => {
                if n(&e["dy"]) > 0. {
                    -2
                } else {
                    2
                }
            }
            _ => return V::Null,
        };
        self.scroll_notice(delta);
        V::Null
    }
    pub(super) fn draw_notice(&self, b: &mut PageMarkup) {
        b.controls.clear();
        let v = &self.notices.data;
        let review = yes(&v["review"]);
        let cap = self.notice_capacity();
        let extra = (cap as i32 - 5) * 23;
        let w = (self.w - 36).min(if review { 850 } else { 600 });
        let x = (self.w - w) / 2;
        let y = (self.h - 278 - extra) / 2;
        let r = x + w - 20;
        b.add(
            "noticeBackdrop",
            "",
            (0, 0, self.w, self.h),
            "",
            "background:#050a13d6",
        );
        b.add("noticeBody", "sheet", (x, y, w, 278 + extra), "", "");
        b.text("sheetTitle", (x + 22, y + 16, w - 44, 32), s(&v["title"]));
        let lines = self.notice_lines();
        let start = self.notices.offset.min(lines.len().saturating_sub(cap));
        for (i, line) in lines.iter().skip(start).take(cap).enumerate() {
            b.text("", (x + 22, y + 58 + i as i32 * 23, w - 44, 23), line);
        }
        let y = y + extra;
        if review {
            b.text(
                "muted",
                (x + 22, y + 194, w - 46, 23),
                "Request access covers subsequent edits in this turn.",
            );
            if lines.len() > cap {
                b.button("noticePrev", (r - 156, y + 171, 73, 25), "Back", false);
                b.button("noticeNext", (r - 77, y + 171, 77, 25), "Next", false);
            }
        }
        if lines.len() > cap {
            b.text(
                "muted",
                (x + 22, y + 175, 250, 24),
                &format!(
                    "Lines {} - {} of {}    /    Scroll to read",
                    start + 1,
                    start + cap,
                    lines.len()
                ),
            );
        }
        if yes(&v["working"]) {
            let progress = n(&v["progress"]) / 1000.;
            b.rect("grid", (x + 22, y + 207, w - 44, 6));
            if progress >= 0. {
                b.add(
                    "",
                    "nohit",
                    (
                        x + 22,
                        y + 207,
                        ((w - 44) as f64 * progress.clamp(0., 1.)) as i32,
                        6,
                    ),
                    "",
                    "background:#74e8ce;border-radius:3px",
                );
                b.text(
                    "title",
                    (r - 60, y + 173, 60, 28),
                    &format!("{:.0}%", progress * 100.),
                );
            }
            if yes(&v["cancelling"]) {
                b.text(
                    "changed",
                    (x + 22, y + 226, w - 44, 32),
                    "Cancelling safely...",
                );
            } else {
                b.button(
                    "noticeCancel",
                    (r - 131, y + 226, 131, 32),
                    s(&v["cancel"]),
                    false,
                );
            }
            return;
        }
        if !s(&v["option"]).is_empty() {
            b.button(
                "noticeOption",
                (x + 22, y + 224, 188, 34),
                &format!(
                    "{}   {}",
                    if self.notices.checked { "[x]" } else { "[ ]" },
                    s(&v["option"])
                ),
                self.notices.checked,
            );
        }
        if !s(&v["cancel"]).is_empty() {
            b.button(
                "noticeCancel",
                (r - 284, y + 224, 130, 34),
                s(&v["cancel"]),
                false,
            );
        }
        if !s(&v["alternate"]).is_empty() {
            b.add(
                "noticeAlternate",
                if self.notices.discard {
                    "danger"
                } else {
                    "control"
                },
                (x + 22, y + 224, 164, 34),
                if self.notices.discard {
                    v["confirmAlternate"].as_str().unwrap_or("Confirm discard")
                } else {
                    s(&v["alternate"])
                },
                "",
            );
        }
        b.button(
            "noticeAccept",
            (r - 144, y + 224, 144, 34),
            s(&v["accept"]),
            true,
        );
    }
}
