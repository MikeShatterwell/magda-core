// SPDX-License-Identifier: GPL-3.0-or-later
use super::*;
use view::PageMarkup;
#[derive(Default)]
pub(super) struct Clients {
    pub data: V,
    index: usize,
    flags: V,
    confirm: String,
}
impl Clients {
    pub fn receive(&mut self, data: V) {
        self.index = rows(&data["entries"])
            .iter()
            .position(|v| v["name"] == data["name"])
            .unwrap_or(0);
        self.data = data;
        self.select(self.index);
    }
    fn select(&mut self, index: usize) {
        self.confirm.clear();
        self.index = index;
        self.flags = self.data["entries"][self.index]["flags"].clone();
    }
    fn entry(&self) -> &V {
        &self.data["entries"][self.index]
    }
}
const SCOPES: [(&str, &str); 5] = [
    ("read", "Read project"),
    ("edit", "Edit content"),
    ("transport", "Transport"),
    ("session", "Session"),
    ("hardware-midi", "Hardware MIDI"),
];
impl Workspace {
    pub(super) fn client_action(&mut self, key: &str, k: usize) -> V {
        self.rebuild = true;
        let c = &mut self.clients;
        let count = rows(&c.data["entries"]).len();
        match key {
            "clientOpen" | "clientRefresh" => {
                return op("workspace.clients", json!({"name":c.entry()["name"]}));
            }
            "clientClose" | "clientOutside" => *c = Default::default(),
            "clientPrev" | "clientNext" if count > 1 => {
                c.select((c.index + if key == "clientPrev" { count - 1 } else { 1 }) % count)
            }
            "clientScope" if k > 0 && k < SCOPES.len() && count > 0 => {
                let field = SCOPES[k].0;
                c.flags[field] = json!(!yes(&c.flags[field]));
                c.confirm.clear();
            }
            "clientForget" | "clientApply" | "clientDisconnect" if count > 0 => {
                if c.confirm != key {
                    c.confirm = key.into();
                    return V::Null;
                }
                let mode = match key {
                    "clientForget" => "forget",
                    "clientDisconnect" => "disconnect",
                    _ => "apply",
                };
                c.confirm.clear();
                return op(
                    "workspace.clients",
                    json!({"mode":mode,"name":c.entry()["name"],"version":c.entry()["version"],"flags":c.flags}),
                );
            }
            _ => {}
        }
        V::Null
    }
    pub(super) fn draw_clients(&self, b: &mut PageMarkup) {
        b.controls.clear();
        let c = &self.clients;
        let (w, h) = ((self.w - 68).min(760), (self.h - 52).min(418));
        let (x, y) = ((self.w - w) / 2, (self.h - h) / 2);
        let r = x + w;
        let bottom = y + h;
        let list = rows(&c.data["entries"]);
        b.add(
            "clientOutside",
            "",
            (0, 0, self.w, self.h),
            "",
            "background:#040911d9",
        );
        b.add(
            "clientBody",
            "sheet",
            (x - 15, y - 5, w + 30, h + 10),
            "",
            "",
        );
        b.text("sheetTitle", (x, y + 4, w - 204, 35), "Remote clients");
        b.button("clientRefresh", (r - 186, y + 7, 92, 29), "Refresh", false);
        b.button("clientClose", (r - 86, y + 7, 86, 29), "Close", false);
        if !list.is_empty() {
            b.button("clientPrev", (x, y + 53, 40, 30), "<", false);
            b.button("clientNext", (x + 46, y + 53, 40, 30), ">", false);
            b.text(
                "title",
                (x + 101, y + 53, w - 106, 30),
                &format!(
                    "{} / {}     {}",
                    c.index + 1,
                    list.len(),
                    s(&c.entry()["name"])
                ),
            );
            let ports = s(&c.entry()["ports"]);
            b.text(
                "muted",
                (x, y + 90, w, 26),
                if ports.is_empty() {
                    "Disconnected"
                } else {
                    ports
                },
            );
            b.text("cap", (x, y + 124, w, 24), "ACCESS ON FUTURE REQUESTS");
            let width = (w + 6) / 5;
            for (i, (key, label)) in SCOPES.iter().enumerate() {
                let rect = (x + i as i32 * width, y + 154, width - 6, 34);
                if i == 0 {
                    b.text("muted", rect, "Read always");
                } else {
                    b.button(&format!("clientScope{i}"), rect, label, yes(&c.flags[*key]));
                }
            }
            b.text("muted",(x,y+201,w,28),"Clients supply their own names. Permissions apply to all connections with that name.");
            for (key, left, width, label) in [
                ("clientForget", x, 123, "Forget"),
                ("clientDisconnect", x + 133, 148, "Disconnect"),
                ("clientApply", r - 155, 155, "Apply changes"),
            ] {
                if (key == "clientDisconnect" && ports.is_empty())
                    || (key == "clientApply" && c.flags == c.entry()["flags"])
                {
                    continue;
                }
                let confirm = c.confirm == key;
                b.add(
                    key,
                    if confirm { "danger" } else { "control" },
                    (left, bottom - 47, width, 33),
                    if confirm { "Confirm" } else { label },
                    "",
                );
            }
        } else {
            b.text("muted", (x, y + 66, w, 30), "No saved clients.");
        }
        b.text("formError", (x, bottom - 94, w, 32), s(&c.data["error"]));
    }
}

impl Workspace {
    pub(super) fn provider_action(&mut self, key: &str, i: usize) -> V {
        self.rebuild = true;
        let row = &self.providers["entries"][i];
        match key {
            "providerOpen" => op("workspace.providers", json!({"mode":"list"})),
            "providerClose" | "providerOutside" => {
                self.providers = V::Null;
                V::Null
            }
            "providerPaste" | "providerRemove" if row["provider"].is_string() => op(
                "workspace.providers",
                json!({"mode":if key=="providerPaste"{"paste"}else{"remove"},"provider":row["provider"],"configured":row["configured"]}),
            ),
            _ => V::Null,
        }
    }
    pub(super) fn draw_providers(&self, b: &mut PageMarkup) {
        b.controls.clear();
        let w = (self.w - 72).min(662);
        let h = (self.h - 56).min(398);
        let (x, y) = ((self.w - w) / 2, (self.h - h) / 2);
        let r = x + w;
        b.add(
            "providerOutside",
            "",
            (0, 0, self.w, self.h),
            "",
            "background:#040911ce",
        );
        b.add(
            "providerBody",
            "sheet",
            (x - 18, y - 9, w + 36, h + 18),
            "",
            "",
        );
        b.text("sheetTitle", (x, y, w - 115, 34), "Provider API keys");
        b.button("providerClose", (r - 90, y + 4, 90, 28), "Close", false);
        b.text(
            "muted",
            (x, y + 38, w, 23),
            "Copy a key first. Confirm the provider to paste and save it in MAGDA settings.",
        );
        let row = (h - 105) / 5;
        for (i, item) in rows(&self.providers["entries"]).iter().take(5).enumerate() {
            let top = y + 71 + i as i32 * row;
            let on = yes(&item["configured"]);
            b.rect(if i % 2 == 0 { "row" } else { "odd" }, (x, top, w, row - 3));
            b.text("title", (x + 12, top, 137, row - 3), s(&item["name"]));
            b.text(
                if on { "title" } else { "muted" },
                (x + 160, top, w - 400, row - 3),
                if on { "Configured" } else { "No key" },
            );
            let by = top + (row - 31) / 2;
            b.button(
                &format!("providerPaste{i}"),
                (r - 223, by, 122, 28),
                if on { "Replace key" } else { "Add key" },
                false,
            );
            if on {
                b.button(
                    &format!("providerRemove{i}"),
                    (r - 94, by, 87, 28),
                    "Remove",
                    false,
                );
            }
        }
        b.text(
            "muted",
            (x, y + h - 29, w, 27),
            s(&self.providers["status"]),
        );
    }
}
