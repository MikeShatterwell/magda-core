// SPDX-License-Identifier: GPL-3.0-or-later
//! The combine page of a Monolith: light parts of several recordings and deal an instrument
//! from them.
use super::*;
use std::collections::BTreeSet;
use stones::{Bounds, Sound, css, titled};
use view::PageMarkup;
use workshop::{FULL, Part};

const SIZES: [usize; 4] = [32, 64, 96, FULL];
const WAYS: [(&str, &str); 3] = [
    ("Even by family", "The same number from each lit family"),
    (
        "Even by monolith",
        "The same number from each recording with a lit part",
    ),
    ("Anything", "Any lit sound is as likely as another"),
];

/// A family of one recording.
struct Group {
    family: String,
    sounds: Vec<Sound>,
}
struct Take {
    wav: String,
    stamp: i64,
    name: String,
    groups: Vec<Group>,
}
pub(super) struct Blend {
    pub open: bool,
    takes: Vec<Take>,
    /// Recordings and the families of theirs to deal from.
    lit: BTreeSet<(String, String)>,
    /// The first recording on show.
    row: usize,
    size: usize,
    way: usize,
    /// Keep the sounds the song uses, and the starred ones.
    song: bool,
    stars: bool,
    dice: riffs::Dice,
}
impl Default for Blend {
    fn default() -> Self {
        Self {
            open: false,
            takes: vec![],
            lit: Default::default(),
            row: 0,
            size: FULL,
            way: 0,
            song: true,
            stars: false,
            dice: Default::default(),
        }
    }
}
impl Blend {
    /// Forget what was read, so that new names and recordings show.
    pub fn stale(&mut self) {
        self.takes.clear();
    }
    pub fn scroll(&mut self, by: i32) {
        let last = self.takes.len().saturating_sub(1);
        self.row = self
            .row
            .saturating_add_signed(by.signum() as isize)
            .min(last);
    }
    fn is_lit(&self, take: &Take, group: &Group) -> bool {
        self.lit.contains(&(take.wav.clone(), group.family.clone()))
    }
}
/// The sounds listed beside a recording, by family.
fn read(wav: &str, stamp: i64) -> Vec<Group> {
    let file = std::path::Path::new(wav).with_extension("json");
    let text = std::fs::read_to_string(file).unwrap_or_default();
    let map: V = serde_json::from_str(&text).unwrap_or_default();
    let mut groups: Vec<Group> = vec![];
    for (i, v) in rows(&map["slices"]).iter().enumerate() {
        let sound = Sound {
            wav: wav.into(),
            stamp,
            start: n(&v["start"]),
            end: n(&v["end"]),
        };
        if sound.end <= sound.start {
            continue;
        }
        let family = titled(s(&v["name"]), i).0;
        match groups.iter_mut().find(|g| g.family == family) {
            Some(g) => g.sounds.push(sound),
            None => groups.push(Group {
                family,
                sounds: vec![sound],
            }),
        }
    }
    groups
}

impl Workspace {
    /// Read the recordings the library lists. Subs made to match another one are left out.
    pub(super) fn blend_sync(&mut self) {
        if !self.shop.blend.open {
            return;
        }
        let known = self.shop.known();
        let same = |t: &Take, k: &(String, i64, String)| t.wav == k.0 && t.stamp == k.1;
        let takes = &self.shop.blend.takes;
        if takes.len() == known.len() && known.iter().all(|k| takes.iter().any(|t| same(t, k))) {
            return;
        }
        let mut takes: Vec<_> = known
            .into_iter()
            .map(|(wav, stamp, name)| Take {
                groups: read(&wav, stamp),
                wav,
                stamp,
                name,
            })
            .collect();
        // Takes without named sounds go last.
        takes.sort_by_key(|t| t.groups.iter().all(|g| g.family.is_empty()));
        let b = &mut self.shop.blend;
        if b.lit.is_empty() {
            // Start from what the instrument already holds.
            for (t, g) in takes
                .iter()
                .flat_map(|t| t.groups.iter().map(move |g| (t, g)))
            {
                let has = |v: &Sound| self.stones.list.iter().any(|s| s.sound.same(v));
                if g.sounds.iter().any(has) {
                    b.lit.insert((t.wav.clone(), g.family.clone()));
                }
            }
        }
        b.takes = takes;
    }
    /// Which stones a shuffle leaves in.
    fn blend_kept(&self) -> Vec<bool> {
        let b = &self.shop.blend;
        let used = self.stones_used();
        let list = self.stones.list.iter().enumerate();
        list.map(|(i, s)| b.song && used[i] || b.stars && s.star)
            .collect()
    }
    /// Up to `count` lit sounds the instrument lacks, or that it may take again when `again`.
    fn blend_draw(&mut self, count: usize, kept: &[bool], again: bool) -> Vec<(String, Sound)> {
        let list = &self.stones.list;
        let taken = |v: &Sound| {
            let own = |(i, s): (usize, &stones::Stone)| (!again || kept[i]) && s.sound.same(v);
            list.iter().enumerate().any(own)
        };
        let b = &self.shop.blend;
        let mut piles: Vec<Vec<(String, Sound)>> = vec![];
        for t in &b.takes {
            for (i, g) in t.groups.iter().filter(|g| b.is_lit(t, g)).enumerate() {
                let fresh = match b.way {
                    0 => true,
                    1 => i == 0,
                    _ => piles.is_empty(),
                };
                if fresh {
                    piles.push(vec![]);
                }
                let own = g.sounds.iter().filter(|v| !taken(v));
                let own = own.map(|v| (g.family.clone(), v.clone()));
                if let Some(pile) = piles.last_mut() {
                    pile.extend(own);
                }
            }
        }
        let dice = &mut self.shop.blend.dice;
        let mut out = vec![];
        while out.len() < count {
            piles.retain(|p| !p.is_empty());
            if piles.is_empty() {
                break;
            }
            // Which piles give one more than the rest is left to chance.
            for i in (1..piles.len()).rev() {
                piles.swap(i, dice.below(i + 1));
            }
            for pile in &mut piles {
                if out.len() < count {
                    out.push(pile.swap_remove(dice.below(pile.len())));
                }
            }
        }
        out
    }
    fn blend_shuffle(&mut self) -> V {
        let kept = self.blend_kept();
        let held = kept.iter().filter(|v| **v).count();
        let count = self.shop.blend.size.saturating_sub(held);
        let new = self.blend_draw(count, &kept, true);
        if new.is_empty() {
            let text = if count == 0 {
                "The kept sounds already fill it. Ask for more, or keep fewer."
            } else {
                "Light some parts to shuffle from."
            };
            return self.shop.say(text);
        }
        let list = &self.stones.list;
        let mut parts: Vec<(String, Part)> = (0..list.len())
            .filter(|i| kept[*i])
            .map(|i| (list[i].family.clone(), Part::Held(i)))
            .collect();
        let own = |v: &Sound| list.iter().position(|s| s.sound.same(v));
        parts.extend(new.into_iter().map(|(family, v)| {
            let part = own(&v).map_or(Part::New(v), Part::Held);
            (family, part)
        }));
        // Families stand together, in the order the page lists them.
        let mut order: Vec<&str> = vec![];
        for g in self.shop.blend.takes.iter().flat_map(|t| &t.groups) {
            if !order.contains(&g.family.as_str()) {
                order.push(&g.family);
            }
        }
        parts.sort_by_key(|p| order.iter().position(|f| *f == p.0));
        let parts: Vec<_> = parts.into_iter().map(|p| p.1).collect();
        let count = parts.len();
        let follow = self.shop.blend.song;
        let reply = self.arrange_as(parts, 0, follow);
        if reply["op"].is_string() {
            let notes = if follow {
                "Your notes keep their sounds."
            } else {
                "Your notes play the new sounds."
            };
            self.shop.say(&format!(
                "Dealt {count} sounds. {notes} Undo brings back the last."
            ));
        }
        reply
    }
    /// Trade a quarter of the sounds for others and leave the rest where they stand.
    fn blend_swap(&mut self) -> V {
        let kept = self.blend_kept();
        let mut free: Vec<_> = (0..kept.len()).filter(|i| !kept[*i]).collect();
        let count = free.len().div_ceil(4);
        let new = self.blend_draw(count, &kept, false);
        if new.is_empty() {
            return self
                .shop
                .say("Every lit sound is in already. Light more parts, or keep fewer.");
        }
        let mut parts: Vec<_> = (0..kept.len()).map(Part::Held).collect();
        let count = new.len();
        for (_, sound) in new {
            let at = self.shop.blend.dice.below(free.len());
            parts[free.swap_remove(at)] = Part::New(sound);
        }
        let reply = self.arrange_as(parts, self.stones.pick, false);
        if reply["op"].is_string() {
            self.shop.say(&format!("Swapped {count} sounds."));
        }
        reply
    }
    fn blend_add(&mut self) -> V {
        let all = self.blend_draw(usize::MAX, &[], false);
        let room = FULL.saturating_sub(self.stones.list.len());
        if all.is_empty() {
            return self.shop.say("Every lit sound is in already.");
        }
        if all.len() > room {
            let text = format!(
                "{} lit sounds to add and room for {room}. Shuffle picks for you.",
                all.len()
            );
            return self.shop.say(&text);
        }
        // Dealing mixed them, so put them back in their recordings' order.
        let mut all: Vec<_> = all.into_iter().map(|v| v.1).collect();
        all.sort_by(|a, b| a.wav.cmp(&b.wav).then(a.start.total_cmp(&b.start)));
        self.add_sounds(all, usize::MAX)
    }
    pub(super) fn blend_action(&mut self, what: &str, k: usize) -> V {
        self.rebuild = true;
        self.shop.say("");
        let b = &mut self.shop.blend;
        match what {
            "blendOpen" => {
                b.open = true;
                b.stale();
                if !self.shop.open {
                    return self.shop_action("shopOpen", 0);
                }
            }
            "blendPart" => {
                if let Some(t) = b.takes.get(k / 100)
                    && let Some(g) = t.groups.get(k % 100)
                {
                    let own = (t.wav.clone(), g.family.clone());
                    if !b.lit.remove(&own) {
                        b.lit.insert(own);
                    }
                }
            }
            "blendTake" => {
                if let Some(t) = b.takes.get(k) {
                    let all = t.groups.iter().all(|g| b.is_lit(t, g));
                    let own = t.groups.iter().map(|g| (t.wav.clone(), g.family.clone()));
                    for own in own.collect::<Vec<_>>() {
                        if all {
                            b.lit.remove(&own);
                        } else {
                            b.lit.insert(own);
                        }
                    }
                }
            }
            "blendAll" => {
                let every = |t: &Take| {
                    let own = t.groups.iter().map(|g| (t.wav.clone(), g.family.clone()));
                    own.collect::<Vec<_>>()
                };
                b.lit = b.takes.iter().flat_map(every).collect();
            }
            "blendNone" => b.lit.clear(),
            "blendSize" if k < SIZES.len() => b.size = SIZES[k],
            "blendWay" if k < WAYS.len() => b.way = k,
            "blendSong" => b.song = !b.song,
            "blendStars" => b.stars = !b.stars,
            "blendShuffle" => return self.blend_shuffle(),
            "blendSwap" => return self.blend_swap(),
            "blendAdd" => return self.blend_add(),
            "blendUndo" => return self.action("undo"),
            _ => {}
        }
        V::Null
    }
    pub(super) fn blend_help(&self, what: &str, k: i64) -> Option<&'static str> {
        Some(match what {
            "blendOpen" => "Mix sounds from several monoliths, or shuffle them",
            "blendPart" => "Light the parts to deal from",
            "blendTake" => "Light or clear all of this monolith",
            "blendWay" => WAYS.get(k as usize)?.1,
            "blendSize" => "How many sounds the instrument gets",
            "blendSong" => "Lit: notes keep their sounds. Unlit: they play the new ones.",
            "blendStars" => "Favourites stay in",
            "blendShuffle" => "Deal the instrument again from the lit parts",
            "blendSwap" => "Trade a quarter of the sounds for others",
            "blendAdd" => "Add every lit sound after the ones here",
            "blendUndo" => "Bring back the sounds before  /  Ctrl + Z",
            _ => return None,
        })
    }
    pub(super) fn draw_blend(&self, b: &mut PageMarkup) {
        let l = self.stone_layout();
        self.draw_parts(b, l.left);
        self.draw_deal(b, l.right);
    }
    fn draw_parts(&self, b: &mut PageMarkup, (x, y, w, h): Bounds) {
        let m = &self.shop.blend;
        let (l, wide) = (x + 14, w - 32);
        b.text("forgeCap", (l + 2, y + 10, 200, 15), "PARTS TO DEAL FROM");
        let small = "font-size:10px";
        b.add(
            "blendNone",
            "forge",
            (l + wide - 50, y + 7, 50, 20),
            "None",
            small,
        );
        b.add(
            "blendAll",
            "forge",
            (l + wide - 104, y + 7, 50, 20),
            "All",
            small,
        );
        let groups = m
            .takes
            .iter()
            .flat_map(|t| t.groups.iter().map(move |g| (t, g)));
        let lit = groups.filter(|(t, g)| m.is_lit(t, g));
        let lit: usize = lit.map(|v| v.1.sounds.len()).sum();
        let look = "justify-content:flex-end;font-size:11px";
        let area = (l + 190, y + 7, wide - 302, 20);
        b.add(
            "",
            "stoneNote nohit",
            area,
            &format!("{lit} sounds lit"),
            look,
        );
        if m.takes.is_empty() {
            let text = "Recordings in the library are listed here.";
            b.text("stoneNote", (l + 4, y + 34, wide, h - 44), text);
            return;
        }
        let floor = y + h - 10;
        let mut top = y + 34;
        let mut shown = 0;
        for (t, take) in m.takes.iter().enumerate().skip(m.row) {
            // Lay the chips out first: a monolith is shown whole or not at all.
            let mut chips = vec![];
            let (mut cx, mut cy) = (0, 0);
            for (g, group) in take.groups.iter().enumerate() {
                let name = if group.family.is_empty() {
                    "unnamed"
                } else {
                    &group.family
                };
                let count = group.sounds.len();
                let size = (name.len() as i32 * 8 + 42).min(wide - 12);
                if cx + size > wide - 12 && cx > 0 {
                    (cx, cy) = (0, cy + 28);
                }
                chips.push((g, name, count, (cx, cy, size)));
                cx += size + 5;
            }
            let high = 28 + cy + 28 + 6;
            if top + high > floor && shown > 0 {
                break;
            }
            let on = take.groups.iter().filter(|g| m.is_lit(take, g)).count();
            let class = if on > 0 { "blendTake on" } else { "blendTake" };
            b.rect(&format!("{class} nohit"), (l, top, wide, high - 6));
            let area = (l + 1, top + 1, wide - 2, 25);
            b.add(&format!("blendTake{t}"), "blendName", area, &take.name, "");
            let all: usize = take.groups.iter().map(|g| g.sounds.len()).sum();
            let has = |v: &Sound| self.stones.list.iter().any(|s| s.sound.same(v));
            let own = take.groups.iter().flat_map(|g| &g.sounds);
            let text = match own.filter(|v| has(v)).count() {
                0 => format!("{all}"),
                k => format!("{k} of {all} in"),
            };
            let area = (l + wide - 130, top + 1, 120, 25);
            b.add("", "nohit shopCount", area, &text, "");
            for (g, name, count, (cx, cy, size)) in chips {
                let family = &take.groups[g].family;
                let ink = css(self.stones.ink(family, 0));
                let on = m.is_lit(take, &take.groups[g]);
                let look = if on {
                    format!("color:#fff4e2;background:{ink}4d;border:1px solid {ink}")
                } else {
                    format!("color:{ink};opacity:0.62")
                };
                let area = (l + 6 + cx, top + 27 + cy, size, 23);
                let text = format!("{}  {count}", name.to_uppercase());
                let key = format!("blendPart{}", t * 100 + g);
                b.add(&key, "blendChip", area, &text, &look);
            }
            top += high;
            shown += 1;
        }
        let all = m.takes.len();
        if shown < all {
            let track = h - 46;
            let long = (track * shown as i32 / all as i32).max(18);
            let last = (all - shown).max(1);
            let at = (track - long) * m.row.min(last) as i32 / last as i32;
            b.rect("forgeRail nohit", (x + w - 10, y + 34, 3, track));
            b.rect("forgeRail on nohit", (x + w - 10, y + 34 + at, 3, long));
        }
    }
    fn draw_deal(&self, b: &mut PageMarkup, (x, y, w, h): Bounds) {
        let m = &self.shop.blend;
        let (l, wide) = (x + 14, w - 28);
        // Eight rows and three headings share the plate.
        let row = ((h - 74) / 8).clamp(20, 40);
        let button = (row - 5).clamp(15, 34);
        let size = "font-size:11px";
        let class = |on: bool| if on { "forge on" } else { "forge" };
        let mut top = y + 9;
        let cap = |b: &mut PageMarkup, top: &mut i32, text: &str| {
            b.text("forgeCap", (l + 2, *top, wide - 4, 15), text);
            *top += 18;
        };
        cap(b, &mut top, "HOW MANY SOUNDS");
        let cell = (wide + 5) / 4;
        for (i, k) in SIZES.iter().enumerate() {
            let area = (l + i as i32 * cell, top, cell - 5, button);
            let name = format!("blendSize{i}");
            b.add(&name, class(m.size == *k), area, &k.to_string(), size);
        }
        top += row;
        cap(b, &mut top, "DEALT");
        for (i, (name, _)) in WAYS.iter().enumerate() {
            let area = (l, top, wide, button);
            b.add(&format!("blendWay{i}"), class(m.way == i), area, name, size);
            top += row;
        }
        cap(b, &mut top, "KEEP IN");
        let half = (wide + 5) / 2;
        let kept = [
            ("blendSong", "Sounds in my clips", m.song),
            ("blendStars", "Starred", m.stars),
        ];
        for (i, (name, label, on)) in kept.into_iter().enumerate() {
            let area = (l + i as i32 * half, top, half - 5, button);
            b.add(name, class(on), area, label, size);
        }
        let floor = y + h - 12;
        let foot = floor - button;
        let third = (wide + 5) / 3;
        for (i, (name, label)) in [
            ("blendSwap", "Swap a few"),
            ("blendAdd", "Add lit"),
            ("blendUndo", "Undo"),
        ]
        .into_iter()
        .enumerate()
        {
            let area = (l + i as i32 * third, foot, third - 5, button);
            b.add(name, "forge", area, label, size);
        }
        let high = (foot - 5 - top - row).clamp(20, 46);
        let area = (l, foot - 5 - high, wide, high);
        b.add(
            "blendShuffle",
            "forge on",
            area,
            "Shuffle",
            "font-size:15px",
        );
    }
}
