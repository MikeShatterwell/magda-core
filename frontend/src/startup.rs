// SPDX-License-Identifier: GPL-3.0-or-later
use super::*;
use view::PageMarkup;

impl Workspace {
    pub(super) fn startup_view(&self, b: &mut PageMarkup) {
        let d = &self.startup;
        let (w, h) = (self.w, self.h);
        b.add(
            "",
            "",
            (0, 0, w, h),
            "",
            "background:linear-gradient(155deg,#1b2e40,#0d141f);border:1px solid #35475d",
        );
        let mid = h / 4;
        // A static waveform, independent of the audio engine during initialisation.
        for i in -30_i32..=30 {
            let u = i as f64 / 30.;
            let height = (4.
                + (1. - u.abs()).powf(1.4)
                    * (60. + 53. * (u * 9. + 0.4).cos().abs() + 31. * (u * 40.).sin()))
            .round() as i32;
            let ink = if i.abs() <= 2 {
                "#ffa76f"
            } else if i.abs() < 13 {
                "#74e8ce"
            } else if i.abs() < 23 {
                "#55bdb4"
            } else {
                "#387683"
            };
            b.add(
                "",
                "",
                (w / 2 + i * 6 - 2, mid - height / 2, 4, height),
                "",
                &format!("background:{ink};border-radius:2px"),
            );
        }
        b.add(
            "",
            "",
            (16, mid + 82, w - 32, 47),
            s(&d["name"]),
            "font-size:32px;font-weight:800;letter-spacing:6px;justify-content:center",
        );
        b.add(
            "",
            "",
            (12, mid + 132, w - 24, 25),
            "Multi-Agent Digital Audio",
            "justify-content:center;font-size:15px;color:#c9d6e4",
        );
        let mut version = s(&d["version"]).to_owned();
        if !s(&d["engine"]).is_empty() {
            version.push_str("    /    ");
            version.push_str(s(&d["engine"]));
        }
        b.add(
            "",
            "muted",
            (12, mid + 158, w - 24, 22),
            &version,
            "justify-content:center",
        );
        b.add(
            "",
            "",
            (20, h - 127, w - 40, 35),
            s(&d["status"]),
            "justify-content:center;color:#83f1d9;background:#101f29;border-radius:6px",
        );
        b.rect("grid", (28, h - 74, w - 56, 1));
        b.add(
            "",
            "muted",
            (18, h - 64, w - 36, 24),
            "DSP by Faust",
            "justify-content:center",
        );
        b.add(
            "credits",
            "muted",
            (18, h - 41, w - 36, 23),
            "(C) 2026 Conceptual Machines",
            "justify-content:center",
        );
        b.html.push_str("</body>");
    }
}
