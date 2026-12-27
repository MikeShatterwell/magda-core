// SPDX-License-Identifier: GPL-3.0-or-later
//! The library page of a Monolith: record takes, choose their sounds and arrange them.
use super::*;
use stones::{Bounds, Sound};
use view::PageMarkup;

pub(super) const FULL: usize = 127;

#[derive(Default)]
pub(super) struct Shop {
    pub open: bool,
    /// What the recorder last reported.
    data: V,
    takes: usize,
    row: usize,
    /// The sound of the shown recording that was heard last.
    heard: Option<usize>,
    hidden: bool,
    /// Where the dragged sound would go.
    pub gap: Option<usize>,
    naming: V,
    note: String,
    pub blend: blend::Blend,
}
impl Shop {
    pub fn receive(&mut self, data: V) {
        if data["wav"] != self.data["wav"] {
            self.row = 0;
            self.heard = None;
        }
        self.open &= !yes(&data["inserted"]);
        self.data = data;
    }
    /// The sound that is heard on its own, and how far into it that is, in seconds.
    pub fn hearing(&self) -> Option<(&str, f64, f64)> {
        let v = &self.data["heard"];
        Some((v[0].as_str()?, n(&v[1]), n(&v[2])))
    }
    /// Say something over the stones.
    pub fn say(&mut self, text: &str) -> V {
        self.note = text.into();
        V::Null
    }
    /// The file, age and name of each recording to combine. A sub that belongs to another
    /// recording is left out.
    pub fn known(&self) -> Vec<(String, i64, String)> {
        let list = self.library();
        let sub = |v: &V| {
            let own = s(&v[0]).strip_suffix(" Sub.wav");
            own.is_some_and(|w| list.iter().any(|v| s(&v[0]) == format!("{w}.wav")))
        };
        let shown = list.iter().filter(|v| !sub(v));
        shown
            .map(|v| (s(&v[0]).into(), id(&v[5]), s(&v[1]).into()))
            .collect()
    }
    fn active(&self) -> bool {
        yes(&self.data["recording"]) || yes(&self.data["processing"])
    }
    /// The recordings to list, as they come from the host.
    fn library(&self) -> Vec<&V> {
        let show = |v: &&V| self.hidden || !yes(&v[4]) || v[0] == self.data["wav"];
        rows(&self.data["library"]).iter().filter(show).collect()
    }
    fn current(&self) -> &V {
        let own = |v: &&V| v[0] == self.data["wav"];
        rows(&self.data["library"])
            .iter()
            .find(own)
            .unwrap_or(&V::Null)
    }
    /// The sounds of the recording in view.
    pub fn sounds(&self) -> Vec<Sound> {
        let stamp = id(&self.current()[5]);
        let sound = |v: &V| Sound {
            wav: s(&self.data["wav"]).into(),
            stamp,
            start: n(&v[1]),
            end: n(&v[2]),
        };
        rows(&self.data["sounds"]).iter().map(sound).collect()
    }
}

/// A sound in a new arrangement: one the instrument has, or one from a recording.
#[derive(Clone)]
pub(super) enum Part {
    Held(usize),
    New(Sound),
    /// A new sound that takes this one's place and its notes.
    Swap(usize, Sound),
}
pub(super) fn recorder(mode: &str, more: V) -> V {
    let mut args = json!({"mode":mode,"inline":true});
    if let Some(more) = more.as_object() {
        args.as_object_mut().unwrap().extend(more.clone());
    }
    op("workspace.monolith", args)
}
/// The velocities that play sound `i` of `count`.
fn share(i: usize, count: usize) -> (usize, usize) {
    (1 + i * FULL / count, (i + 1) * FULL / count)
}

impl Workspace {
    fn arrange(&mut self, parts: Vec<Part>, pick: usize) -> V {
        self.arrange_as(parts, pick, true)
    }
    /// Give the instrument these sounds. Notes `follow` theirs, or else keep their velocities.
    pub(super) fn arrange_as(&mut self, parts: Vec<Part>, pick: usize, follow: bool) -> V {
        let st = &self.stones;
        let note = if st.keyed {
            "Each sound has its own key here. Arrange a monolith that velocity plays."
        } else if parts.is_empty() {
            "A monolith keeps at least one sound."
        } else if parts.len() > FULL {
            "A monolith holds 127 sounds, one for each velocity."
        } else {
            ""
        };
        if !note.is_empty() {
            self.shop.note = note.into();
            return V::Null;
        }
        let count = parts.len();
        let mut place = vec![None; st.list.len()];
        let mut sounds = vec![];
        for (i, part) in parts.iter().enumerate() {
            let (zone, sound) = match part {
                Part::Held(k) => {
                    place[*k] = Some(i);
                    (if st.each { *k as i64 } else { 0 }, &st.list[*k].sound)
                }
                Part::New(sound) => (-1, sound),
                Part::Swap(k, sound) => {
                    place[*k] = Some(i);
                    (-1, sound)
                }
            };
            let (low, high) = share(i, count);
            sounds.push(json!([zone, sound.wav, sound.start, sound.end, low, high]));
        }
        // Notes follow their sound. Those of a removed one go to its nearest neighbour.
        let velocities: Vec<_> = (0..=FULL)
            .map(|v| {
                let Some((k, far)) = st.by_velocity[v].filter(|_| follow) else {
                    return v;
                };
                let (to, far) = match place[k] {
                    Some(to) => (to, far),
                    None => {
                        let near = (0..place.len()).filter(|i| place[*i].is_some());
                        match near.min_by_key(|i| i.abs_diff(k)) {
                            Some(i) => (place[i].unwrap(), 0.),
                            None => return v,
                        }
                    }
                };
                let (low, high) = share(to, count);
                (low + (far * (high - low + 1) as f64) as usize).min(high)
            })
            .collect();
        let chosen = match &parts[pick.min(count - 1)] {
            Part::Held(k) => st.list[*k].sound.clone(),
            Part::New(sound) | Part::Swap(_, sound) => sound.clone(),
        };
        self.stones.want = Some(chosen);
        op(
            "workspace.stones",
            json!({"mode":"arrange","devicePath":self.device,"sounds":sounds,"velocities":velocities}),
        )
    }
    pub(super) fn held(&self) -> Vec<Part> {
        (0..self.stones.list.len()).map(Part::Held).collect()
    }
    /// Put library sounds before stone `at`.
    pub(super) fn add_sounds(&mut self, new: Vec<Sound>, at: usize) -> V {
        let mut parts = self.held();
        let at = at.min(parts.len());
        parts.splice(at..at, new.into_iter().map(Part::New));
        self.arrange(parts, at)
    }
    /// Whether a new sound has to take the place of another.
    pub(super) fn shop_full(&self) -> bool {
        self.stones.list.len() >= FULL
    }
    /// Put a library sound where stone `at` is, which gives up its place when there is no room.
    pub(super) fn put_sound(&mut self, new: Sound, at: usize) -> V {
        if !self.shop_full() {
            return self.add_sounds(vec![new], at);
        }
        if let Some(i) = self.holds(&new) {
            self.stone_step(i as i64 - self.stones.pick as i64);
            return self.shop.say("That sound is in already.");
        }
        let mut parts = self.held();
        let at = at.min(parts.len() - 1);
        let text = format!(
            "Took the place of {}. Undo brings it back.",
            self.stones.list[at].title()
        );
        parts[at] = Part::Swap(at, new);
        let reply = self.arrange(parts, at);
        if reply["op"].is_string() {
            self.shop.say(&text);
        }
        reply
    }
    fn move_stone(&mut self, from: usize, gap: usize) -> V {
        let to = if gap > from { gap - 1 } else { gap };
        let mut parts = self.held();
        if to == from || from >= parts.len() || to >= parts.len() {
            return V::Null;
        }
        let part = parts.remove(from);
        parts.insert(to, part);
        self.arrange(parts, to)
    }
    pub(super) fn holds(&self, sound: &Sound) -> Option<usize> {
        self.stones.list.iter().position(|s| s.sound.same(sound))
    }

    /// Follow a drag over the wall. A stone moves along it and a library sound joins it.
    pub(super) fn shop_drag(&mut self, x: f64, y: f64) -> bool {
        let Some(p) = self.press.as_ref().filter(|_| self.shop.open) else {
            return false;
        };
        let (what, _) = input::split(&p.target);
        let own = p.target == "stoneWall";
        if !own && !matches!(what, "shopSound" | "shopWave" | "blendSound" | "blendWave") {
            return false;
        }
        let far = (x - p.x).hypot(y - p.y) > 4.;
        let gap = self
            .area("stoneWall")
            .filter(|_| far)
            .and_then(|(l, t, w, h)| {
                let inside = y >= (t - 24) as f64 && y < (t + h) as f64;
                let count = self.stones.list.len();
                let (left, pitch) = forge::plot(w, count, 0);
                let at = (x as f32 - l as f32 - left) / pitch;
                if !own && self.shop_full() {
                    // It lands on a stone instead of between two.
                    return inside.then(|| (at.max(0.) as usize).min(count - 1));
                }
                (own || inside).then(|| (at.round().max(0.) as usize).min(count))
            });
        self.visuals.dirty |= gap != self.shop.gap;
        self.shop.gap = gap;
        far
    }
    /// Finish a drag, or leave a press to be a click.
    pub(super) fn shop_drop(&mut self, target: &str) -> Option<V> {
        let gap = self.shop.gap.take()?;
        self.shop.note.clear();
        if target == "stoneWall" {
            return Some(self.move_stone(self.stones.pick, gap));
        }
        let (what, k) = input::split(target);
        let sound = if what.starts_with("blend") {
            self.shop.blend.hit(k as usize)?.sound.clone()
        } else {
            self.shop.sounds().into_iter().nth(k as usize)?
        };
        Some(self.put_sound(sound, gap))
    }
    pub(super) fn shop_wheel(&mut self, x: i32, y: i32, by: i32) -> bool {
        let l = self.stone_layout();
        if !self.shop.open || y >= l.wall.1 {
            return false;
        }
        if self.shop.blend.open {
            self.blend_scroll(x < l.right.0, by);
            return true;
        }
        let at = if x < l.right.0 {
            &mut self.shop.takes
        } else {
            &mut self.shop.row
        };
        *at = at.saturating_add_signed(by as isize);
        self.shop_clamp();
        self.rebuild = true;
        true
    }
    fn shop_clamp(&mut self) {
        let (_, _, bands) = self.take_rows();
        let last = self.shop.library().len().saturating_sub(bands);
        self.shop.takes = self.shop.takes.min(last);
        let (cols, bands, _) = self.tiles();
        let count = rows(&self.shop.data["sounds"]).len();
        let last = count.div_ceil(cols).saturating_sub(bands);
        self.shop.row = self.shop.row.min(last);
    }

    pub(super) fn shop_action(&mut self, what: &str, k: usize) -> V {
        self.rebuild = true;
        self.shop.note.clear();
        let pick = self.stones.pick;
        let stone = self.stones.list.get(pick);
        let wav = self.shop.data["wav"].clone();
        match what {
            "shopOpen" if self.shop.open && self.shop.blend.open && !self.shop.data.is_null() => {
                self.shop.blend.open = false;
            }
            "shopOpen" | "shopLeave" => {
                self.shop.open = what == "shopOpen" && !self.shop.open;
                self.shop.blend.open &= self.shop.open;
                self.riffs.open &= !self.shop.open;
                self.score.open &= !self.shop.open;
                self.rack.panel.plain = false;
                self.rack.panel.map.open = false;
                return recorder(if self.shop.open { "library" } else { "leave" }, V::Null);
            }
            "shopRecord" => {
                let mode = if self.shop.active() { "stop" } else { "record" };
                return recorder(mode, V::Null);
            }
            "shopGap" => return recorder("gap", V::Null),
            "shopGate" => return recorder("gate", V::Null),
            "shopPitch" => return recorder("pitch", V::Null),
            "shopAgain" => return recorder("rebuild", V::Null),
            "shopFile" => return recorder("reveal", V::Null),
            "shopTrack" => return recorder("insert", V::Null),
            "shopHidden" => {
                self.shop.hidden = !self.shop.hidden;
                self.shop_clamp();
            }
            "shopTake" => {
                if let Some(take) = self.shop.library().get(k) {
                    return recorder("library", json!({"wav":take[0]}));
                }
            }
            "shopHide" => {
                let hidden = !yes(&self.shop.current()[4]);
                return op(
                    "workspace.stones",
                    json!({"mode":"label","wav":wav,"hidden":hidden}),
                );
            }
            "shopSound" | "shopWave" => {
                self.shop.heard = Some(k);
                return recorder("slice", json!({"index":k}));
            }
            "shopAdd" => {
                if let Some(sound) = self.shop.sounds().get(k) {
                    if let Some(i) = self.holds(sound) {
                        self.stone_step(i as i64 - pick as i64);
                    } else {
                        return self.put_sound(
                            sound.clone(),
                            if self.shop_full() { pick } else { usize::MAX },
                        );
                    }
                }
            }
            "shopAll" => {
                let mut new = self.shop.sounds();
                new.retain(|v| self.holds(v).is_none());
                if new.is_empty() {
                    self.shop.note = "All of these are in the instrument.".into();
                } else {
                    return self.add_sounds(new, usize::MAX);
                }
            }
            "shopOnly" => {
                let part = |v: Sound| self.holds(&v).map_or(Part::New(v), Part::Held);
                let parts: Vec<_> = self.shop.sounds().into_iter().map(part).collect();
                if !parts.is_empty() {
                    return self.arrange(parts, 0);
                }
            }
            "shopTitle" => {
                self.query = s(&self.shop.current()[1]).into();
                self.shop.naming = json!({"mode":"label","wav":wav});
                self.editing = Some("Recording name".into());
            }
            "shopName" => {
                if let Some(stone) = stone {
                    self.query = stone.title();
                    self.shop.naming =
                        json!({"mode":"label","wav":stone.sound.wav,"start":stone.sound.start});
                    self.editing = Some("Sound name".into());
                }
            }
            "shopLeft" if pick > 0 => return self.move_stone(pick, pick - 1),
            "shopRight" => return self.move_stone(pick, pick + 2),
            "shopRemove" if stone.is_some() => {
                let mut parts = self.held();
                parts.remove(pick);
                return self.arrange(parts, pick);
            }
            "shopGroup" => {
                let list = &self.stones.list;
                // Families keep the order they first appear in, and unnamed sounds go last.
                let first = |k: usize| {
                    let family = &list[k].family;
                    let at = list.iter().position(|s| s.family == *family);
                    (family.is_empty(), at)
                };
                let mut order: Vec<_> = (0..list.len()).collect();
                order.sort_by_key(|k| first(*k));
                let at = order.iter().position(|k| *k == pick).unwrap_or(0);
                if order.is_sorted() {
                    self.shop.note = "The families are together.".into();
                } else {
                    return self.arrange(order.into_iter().map(Part::Held).collect(), at);
                }
            }
            _ => {}
        }
        V::Null
    }
    /// Take the name typed for a sound or a recording.
    pub(super) fn shop_named(&mut self, name: &str) -> V {
        let mut args = self.shop.naming.take();
        if name.is_empty() || args.is_null() {
            return V::Null;
        }
        args["name"] = json!(name);
        op("workspace.stones", args)
    }

    /// Where the recordings are listed, the height of one, and how many fit.
    fn take_rows(&self) -> (Bounds, i32, usize) {
        let (x, y, w, h) = self.stone_layout().left;
        let tall = h > 190;
        let (top, foot, row) = if tall { (96, 40, 24) } else { (55, 28, 20) };
        let top = y + top;
        let area = (x + 12, top, w - 24, y + h - foot - top);
        (area, row, (area.3 / row).max(1) as usize)
    }
    /// Columns, visible bands and tile height of the sounds of a recording.
    fn tiles(&self) -> (usize, usize, i32) {
        let (_, _, w, h) = self.stone_layout().right;
        let room = h - 70;
        let bands = (room / 76).max(1);
        let cols = ((w - 24) / 142).max(2);
        (cols as usize, bands as usize, (room / bands).min(104))
    }
    pub(super) fn draw_shop(&self, b: &mut PageMarkup) {
        let l = self.stone_layout();
        if self.shop.blend.open {
            self.draw_blend(b);
        } else {
            self.draw_takes(b, l.left);
            self.draw_sounds(b, l.right);
        }
        self.draw_order(b, l.wall);
    }
    fn draw_takes(&self, b: &mut PageMarkup, (x, y, w, h): Bounds) {
        let (shop, d) = (&self.shop, &self.shop.data);
        let (l, wide) = (x + 12, w - 24);
        let (recording, busy) = (yes(&d["recording"]), yes(&d["processing"]));
        let (area, row, bands) = self.take_rows();
        let tall = row == 24;
        // The record button, the settings and the buttons below the list, as top and height.
        let (top, set, base) = if tall {
            ((9, 27), (40, 22), (35, 25))
        } else {
            ((7, 22), (32, 20), (26, 20))
        };
        let half = (wide - 6) / 2;
        let label = if recording {
            "Stop and slice"
        } else if busy {
            "Cancel"
        } else {
            "Record"
        };
        let class = if recording { "danger" } else { "forge on" };
        b.add("shopRecord", class, (l, y + top.0, half, top.1), label, "");
        let status = s(&d["status"]);
        if tall {
            b.text("stoneNote", (l + 4, y + 68, wide - 8, 20), status);
        }
        let beside = (l + half + 6, y + top.0, half, top.1);
        if yes(&d["rebuild"]) && !recording && !busy {
            b.add("shopAgain", "forge", beside, "Slice again", "");
        } else if !tall || recording {
            b.text("stoneNote", beside, status);
        }
        let cell = (wide + 6) / 3;
        for (i, (name, label, field)) in [
            ("shopGap", "Gap", "gap"),
            ("shopGate", "Below", "gate"),
            ("shopPitch", "Tune", "pitch"),
        ]
        .into_iter()
        .enumerate()
        {
            let text = match s(&d[field]) {
                "Keep pitch" => "No tuning".into(),
                value if cell > 104 => format!("{label} {value}"),
                value => value.into(),
            };
            let area = (l + i as i32 * cell, y + set.0, cell - 6, set.1);
            b.add(name, "forge", area, &text, "font-size:11px");
        }
        let list = shop.library();
        if list.is_empty() && !shop.active() {
            let text = "Press Record, then pause between sounds.";
            b.text("stoneNote", area, text);
        }
        let from = shop.takes.min(list.len().saturating_sub(bands));
        for (i, take) in list.iter().enumerate().skip(from).take(bands) {
            let y = area.1 + (i - from) as i32 * row;
            let on = take[0] == d["wav"];
            let class = if on { "shopRow on" } else { "shopRow" };
            let ink = if yes(&take[4]) { "color:#8b8178" } else { "" };
            b.add(
                &format!("shopTake{i}"),
                class,
                (area.0, y, area.2, row - 2),
                s(&take[1]),
                &format!("padding-right:52px;{ink}"),
            );
            let count = (area.0 + area.2 - 50, y, 44, row - 2);
            b.add("", "nohit shopCount", count, &id(&take[2]).to_string(), "");
        }
        let floor = y + h - base.0;
        let current = shop.current();
        let hidden = rows(&d["library"]).iter().filter(|v| yes(&v[4])).count();
        let mut foot = vec![];
        if !current.is_null() {
            foot.push(("shopTitle", "Rename"));
            foot.push(("shopHide", if yes(&current[4]) { "Unhide" } else { "Hide" }));
            foot.push(("shopFile", if tall { "Show file" } else { "File" }));
        }
        if hidden > 0 {
            foot.push(("shopHidden", if shop.hidden { "Fewer" } else { "Hidden" }));
        }
        buttons(b, (l, floor, wide, base.1), &foot);
    }
    fn draw_sounds(&self, b: &mut PageMarkup, (x, y, w, h): Bounds) {
        let (shop, d) = (&self.shop, &self.shop.data);
        let (l, wide) = (x + 12, w - 24);
        let list = rows(&d["sounds"]);
        if list.is_empty() {
            let text = if yes(&d["recording"]) {
                "Recording all you hear. Pause between sounds."
            } else if yes(&d["processing"]) {
                "Cutting the take at its pauses..."
            } else {
                "Sounds you record are listed here."
            };
            b.text("stoneNote", (l + 14, y, wide - 28, h), text);
            return;
        }
        let (cols, bands, high) = self.tiles();
        let row = shop
            .row
            .min(list.len().div_ceil(cols).saturating_sub(bands));
        let from = row * cols;
        let to = (from + cols * bands).min(list.len());
        let range = if to - from < list.len() {
            format!("{} - {} of {}", from + 1, to, list.len())
        } else {
            format!("{} sounds", list.len())
        };
        let text = format!("{}  \u{00b7}  {range}", s(&shop.current()[1]));
        b.text("shopHead", (l + 2, y + 6, wide - 4, 20), &text);
        if wide > 600 {
            let text = "Press to hear. Add, or drag to the stones below.";
            let look = "justify-content:flex-end;font-size:11px";
            let area = (l + 300, y + 6, wide - 304, 20);
            b.add("", "stoneNote nohit", area, text, look);
        }
        let all = list.len().div_ceil(cols);
        if all > bands {
            // How far down the list these are.
            let track = bands as i32 * high - 5;
            let long = (track * bands as i32 / all as i32).max(18);
            let at = (track - long) * row as i32 / (all - bands) as i32;
            b.rect("forgeRail nohit", (x + w - 8, y + 30, 3, track));
            b.rect("forgeRail on nohit", (x + w - 8, y + 30 + at, 3, long));
        }
        let sounds = shop.sounds();
        let cell = wide / cols as i32;
        for i in from..to {
            let (col, band) = ((i - from) % cols, (i - from) / cols);
            let (x, y) = (l + col as i32 * cell, y + 30 + band as i32 * high);
            let held = self.holds(&sounds[i]).is_some();
            let class = if shop.heard == Some(i) {
                "shopTile on"
            } else {
                "shopTile"
            };
            let (name, area) = (format!("shopSound{i}"), (x + 2, y, cell - 4, high - 5));
            b.add(&name, class, area, "", "");
            let (family, title) = stones::titled(s(&list[i][0]), i);
            let whole = format!("{family} {title}");
            b.controls.push((name, whole.trim().into()));
            let size = cell - 48;
            b.add("", "nohit shopName", (x + 8, y + 2, size, 19), &title, "");
            b.add(
                &format!("shopAdd{i}"),
                if held { "forge on" } else { "forge" },
                (x + cell - 36, y + 3, 30, 18),
                match (held, self.shop_full()) {
                    (true, _) => "In",
                    (_, true) => "Swap",
                    _ => "Add",
                },
                "font-size:10px",
            );
            let area = (x + 5, y + 24, cell - 10, high - 32);
            b.add(&format!("shopWave{i}"), "stoneArt", area, "", "");
        }
        let foot = [
            ("shopAll", "Add all"),
            ("shopOnly", "Use only these"),
            ("shopTrack", "New track"),
        ];
        let foot = &foot[..if yes(&d["insert"]) { 3 } else { 2 }];
        buttons(b, (l, y + h - 35, wide, 25), foot);
    }
    fn draw_order(&self, b: &mut PageMarkup, (x, y, w, h): Bounds) {
        let (st, l) = (&self.stones, x + 12);
        let mut left = x + w - 12;
        if !st.list.is_empty() {
            for (name, label, wide) in [
                ("shopRemove", "Remove", 66),
                ("shopName", "Rename", 66),
                ("shopRight", ">", 26),
                ("shopLeft", "<", 26),
                ("shopGroup", "Group families", 104),
            ] {
                left -= wide;
                b.add(
                    name,
                    "forge",
                    (left, y + 6, wide, 21),
                    label,
                    "font-size:11px",
                );
                left -= 5;
            }
        }
        let text = match st.list.get(st.pick) {
            _ if !self.shop.note.is_empty() => self.shop.note.clone(),
            Some(stone) => format!(
                "{} of {}  \u{00b7}  {}",
                st.pick + 1,
                st.list.len(),
                stone.title()
            ),
            None => "This instrument is empty. Add sounds from a recording.".into(),
        };
        b.text("shopHead", (l + 2, y + 6, left - l - 8, 21), &text);
        b.add("stoneWall", "stoneArt", (l, y + 31, w - 24, h - 40), "", "");
    }
    pub(super) fn shade_shop(&mut self) {
        if self.shop.blend.open {
            return self.shade_blend();
        }
        let sounds = self.shop.sounds();
        let shown = |a: &Self, v: &Sound| a.stones.seen.get(&v.key())?.clone();
        let shapes: Vec<_> = sounds.iter().map(|v| shown(self, v)).collect();
        let all = shapes.iter().flatten().flat_map(|s| s.peaks);
        let top = all.fold(1e-4, f32::max);
        let at = self.shop.data["playhead"].as_f64();
        let at = at.map(|v| v * n(&self.shop.data["duration"]));
        for (i, sound) in sounds.iter().enumerate() {
            let Some(shape) = &shapes[i] else { continue };
            let name = format!("shopWave{i}");
            let peaks = shape.peaks.map(|v| (v / top).sqrt());
            let far = at.map(|v| ((v - sound.start) / (sound.end - sound.start)) as f32);
            let far = far.filter(|v| (0. ..1.).contains(v));
            let raw = s(&rows(&self.shop.data["sounds"])[i][0]);
            let ink = self.stones.ink(&stones::titled(raw, i).0, i);
            self.paint_over(&name, (0, 0, 0, 0), |_, c| {
                forge::wave(c, &peaks, ink, far);
            });
        }
    }
}
/// A row of buttons that share the width.
pub(super) fn buttons(b: &mut PageMarkup, (x, y, w, h): Bounds, list: &[(&str, &str)]) {
    let cell = (w + 6) / list.len().max(1) as i32;
    let size = if cell < 84 { 10 } else { 12 };
    for (i, (name, label)) in list.iter().enumerate() {
        let area = (x + i as i32 * cell, y, cell - 6, h);
        b.add(name, "forge", area, label, &format!("font-size:{size}px"));
    }
}
