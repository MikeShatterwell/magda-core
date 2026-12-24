// SPDX-License-Identifier: GPL-3.0-or-later
use super::*;
use project::Edit;
use view::PageMarkup;

#[derive(Default)]
pub(super) struct Console {
    pub data: V,
    pub draft: Option<Edit>,
    // A reply to a request made before Close must not bring the dialog back.
    pub wanted: bool,
    scroll: usize,
    choices: V,
    selected: Option<usize>,
    first: usize,
    error: String,
}
impl Console {
    pub fn receive(&mut self, data: V) {
        if yes(&data["accepted"]) {
            self.draft = None;
            self.error.clear();
            self.scroll = 0;
        }
        if !self.wanted {
            return;
        }
        if !s(&data["error"]).is_empty() {
            self.error = s(&data["error"]).to_owned();
        }
        if data["choices"].is_array() {
            self.choices = data["choices"].clone();
            self.selected = None;
            self.first = 0;
            self.error.clear();
        }
        if yes(&data["chosen"]) {
            self.choices = V::Null;
            self.selected = None;
            self.error.clear();
        }
        self.data = data;
    }
    fn ready(&self) -> bool {
        yes(&self.data["ready"]) && !yes(&self.data["busy"]) && !yes(&self.data["draft"])
    }
    fn lines(&self, w: i32) -> Vec<String> {
        let mut lines = Vec::new();
        let count = ((w - 36) / 9).max(8) as usize;
        for line in s(&self.data["history"]).lines() {
            let chars: Vec<char> = line.chars().collect();
            if chars.is_empty() {
                lines.push(String::new());
            }
            for part in chars.chunks(count) {
                lines.push(part.iter().collect());
            }
        }
        lines
    }
}
impl Workspace {
    pub(super) fn console_action(&mut self, key: &str) -> V {
        self.rebuild = true;
        let c = &mut self.console;
        let d = &c.data;
        let request = |mode: &str| op("workspace.console", json!({"mode":mode}));
        match key {
            "chatOpen" => {
                c.wanted = true;
                return request("open");
            }
            "chatProvider" if !yes(&d["busy"]) => return request("providers"),
            "chatBack" => {
                c.choices = V::Null;
                c.selected = None;
                c.error.clear();
            }
            "chatChoose" if !yes(&d["busy"]) => {
                let Some(i) = c.selected else {
                    return V::Null;
                };
                return op(
                    "workspace.console",
                    json!({"mode":"choose","provider":d["provider"],"model":d["model"],"external":d["external"],"index":i,"label":c.choices[i]}),
                );
            }
            _ if key.starts_with("chatOption") => {
                c.selected = key[10..].parse().ok();
            }
            "chatClose" | "chatOutside" => {
                c.wanted = false;
                c.choices = V::Null;
                c.data = V::Null;
                c.error.clear();
            }
            "chatContext" => {
                return op(
                    "workspace.console",
                    json!({"mode":"context","enabled":!yes(&d["context"])}),
                );
            }
            "chatAttach" => return request("attach"),
            "chatDetach" => return request("detach"),
            "chatStop" if yes(&d["busy"]) => return request("stop"),
            "chatSend" if c.ready() => {
                let text = c.draft.as_ref().map_or("", |e| e.text.trim());
                if !text.is_empty() {
                    return op(
                        "workspace.console",
                        json!({"mode":"send","text":text,"provider":d["provider"],"model":d["model"],"external":d["external"],"context":d["context"],"target":d["target"]}),
                    );
                }
            }
            "chatCopy" => return op("workspace.copy", json!({"text":d["history"]})),
            "chatRecall" if !s(&d["last"]).is_empty() => {
                let e = c.draft.get_or_insert_with(|| Edit::new(0, String::new()));
                let mut text = e.text.clone();
                if !text.is_empty() {
                    text.push('\n');
                }
                text.push_str(s(&d["last"]));
                *e = Edit::new(0, String::new());
                e.insert(&text);
            }
            "chatLatest" => c.scroll = 0,
            _ => {}
        }
        V::Null
    }
    pub(super) fn console_input(&mut self, e: &V) -> V {
        self.rebuild = true;
        let key = s(&e["key"]).to_lowercase();
        if key == "escape" {
            return self.console_action(if self.console.choices.is_array() {
                "chatBack"
            } else {
                "chatClose"
            });
        }
        let c = &mut self.console;
        if c.choices.is_array() {
            if e["kind"] == "wheel" {
                c.first = c
                    .first
                    .saturating_add_signed(if n(&e["dy"]) > 0. { -3 } else { 3 })
                    .min(rows(&c.choices).len().saturating_sub(1));
            }
            return V::Null;
        }
        if e["kind"] == "wheel" {
            let total = c.lines((self.w - 76).min(940)).len();
            c.scroll = c
                .scroll
                .saturating_add_signed(if n(&e["dy"]) > 0. { 3 } else { -3 })
                .min(total.saturating_sub(1));
            return V::Null;
        }
        c.error.clear();
        let draft = c.draft.get_or_insert_with(|| Edit::new(0, String::new()));
        if e["kind"] == "paste" {
            draft.insert(s(&e["text"]));
        } else if matches!(key.as_str(), "return" | "enter") {
            draft.insert("\n");
        } else {
            return draft.key(e, &key);
        }
        V::Null
    }
    pub(super) fn draw_console(&self, b: &mut PageMarkup) {
        b.controls.clear();
        let w = (self.w - 76).min(940);
        let h = (self.h - 60).min(700);
        let (x, y) = ((self.w - w) / 2, (self.h - h) / 2);
        let c = &self.console;
        let d = &c.data;
        let busy = yes(&d["busy"]);
        b.add(
            "chatOutside",
            "",
            (0, 0, self.w, self.h),
            "",
            "background:#040911cf",
        );
        b.add("chatBody", "sheet", (x - 16, y - 8, w + 32, h + 16), "", "");
        b.text("sheetTitle", (x, y, w - 368, 36), "AI Chat");
        if c.choices.is_array() {
            b.button("chatBack", (x + w - 84, y + 4, 84, 30), "Back", false);
            b.text(
                "cap",
                (x, y + 39, w, 27),
                "ASSISTANT   /   CHOOSE A PROVIDER AND MODEL",
            );
            for (i, choice) in rows(&c.choices).iter().enumerate().skip(c.first) {
                let top = y + 73 + ((i - c.first) as i32) * 36;
                if top + 33 > y + h - 57 {
                    break;
                }
                b.add(
                    &format!("chatOption{i}"),
                    if c.selected == Some(i) { "lit" } else { "item" },
                    (x, top, w, 31),
                    s(choice),
                    "",
                );
            }
            if c.selected.is_some() {
                b.button(
                    "chatChoose",
                    (x + w - 110, y + h - 43, 110, 32),
                    "Apply",
                    true,
                );
            }
            b.text(
                "muted",
                (x, y + h - 43, w - 120, 32),
                if c.error.is_empty() {
                    "Changing models starts a new conversation. Your draft stays here."
                } else {
                    &c.error
                },
            );
            return;
        }
        b.button(
            "chatProvider",
            (x + w - 360, y + 4, 270, 29),
            d["label"].as_str().unwrap_or(if yes(&d["external"]) {
                "Ascend Code"
            } else {
                "MAGDA agents"
            }),
            false,
        );
        b.button("chatClose", (x + w - 78, y + 4, 78, 29), "Close", false);
        let context = yes(&d["context"]);
        b.button(
            "chatContext",
            (x, y + 43, 112, 28),
            if context { "Context on" } else { "Context off" },
            context,
        );
        b.button("chatAttach", (x + 120, y + 43, 112, 28), "Use MIDI", false);
        b.button("chatDetach", (x + 240, y + 43, 86, 28), "Detach", false);
        b.text("muted", (x + 336, y + 43, w - 336, 28), s(&d["target"]));
        let y0 = y + 82;
        let bottom = y + h;
        b.add(
            "chatHistory",
            "",
            (x, y0, w, h - 214),
            "",
            "background:#0b1521;border-radius:5px",
        );
        let lines = c.lines(w);
        let count = ((h - 228) / 21).max(1) as usize;
        let end = lines
            .len()
            .saturating_sub(c.scroll)
            .max(count)
            .min(lines.len());
        for (i, line) in lines[end.saturating_sub(count)..end].iter().enumerate() {
            b.text(
                if line.starts_with('\u{25cf}') {
                    "cap"
                } else {
                    "label"
                },
                (x + 12, y0 + 6 + i as i32 * 21, w - 24, 21),
                line,
            );
        }
        b.button("chatCopy", (x, bottom - 123, 89, 27), "Copy", false);
        b.button(
            "chatLatest",
            (x + 97, bottom - 123, 89, 27),
            "Latest",
            c.scroll > 0,
        );
        b.button(
            "chatRecall",
            (x + 194, bottom - 123, 108, 27),
            "Recall last",
            false,
        );
        b.text(
            "muted",
            (x + 310, bottom - 123, w - 310, 27),
            if busy {
                "Working..."
            } else {
                "Enter adds a line. Send submits."
            },
        );
        let text = c
            .draft
            .as_ref()
            .map_or_else(|| "Type a request...".into(), |e| e.preview(w - 155));
        b.add(
            "chatDraft",
            "item",
            (x, bottom - 86, w - 124, 41),
            &text,
            "background:#0d1724;color:#e4ebf5",
        );
        if busy {
            b.button(
                "chatStop",
                (x + w - 114, bottom - 86, 114, 41),
                if yes(&d["waiting"]) {
                    "Stop waiting"
                } else {
                    "Cancel"
                },
                false,
            );
        } else if c.ready() && c.draft.as_ref().is_some_and(|v| !v.text.trim().is_empty()) {
            b.button(
                "chatSend",
                (x + w - 114, bottom - 86, 114, 41),
                "Send",
                true,
            );
        } else {
            b.text("muted", (x + w - 114, bottom - 86, 114, 41), "Send");
        }
        b.text(
            "muted",
            (x, bottom - 38, w, 32),
            if !c.error.is_empty() {
                &c.error
            } else if yes(&d["draft"]) {
                "A draft is open in Classic. It has been preserved."
            } else if yes(&d["waiting"]) {
                "Stopping the wait leaves the remote task running."
            } else {
                "Closing keeps your draft. The agent can edit this project."
            },
        );
    }
}
