// SPDX-License-Identifier: GPL-3.0-or-later
//! The combine page of a Monolith: find sounds in every recording, hear them, and mix them in
//! one at a time or by dealing from all that were found.
use super::*;
use kinds::{FORMS, KINDS, TONES};
use std::collections::BTreeSet;
use stones::{Bounds, Sound, css, titled};
use view::PageMarkup;
use workshop::{FULL, Part, recorder};

const SIZES: [usize; 4] = [FULL, 96, 64, 32];
const WAYS: [(&str, &str); 3] = [
    ("Even by type", "The same number of each type found"),
    ("Even by take", "The same number from each recording"),
    ("Any found", "Any found sound is as likely as another"),
];
const ORDERS: [&str; 3] = ["By recording", "By name", "Dark to bright"];
const PAGES: [&str; 3] = ["Type", "Sound", "From"];

/// A sound of any recording in the library.
pub(super) struct Item {
    pub sound: Sound,
    family: String,
    title: String,
    /// Which recording it is in.
    take: usize,
    kind: usize,
    star: bool,
    /// Every word it can be found by, each after a space.
    words: String,
    /// Its tone, form and brightness, once it has been read.
    look: Option<(usize, usize, f32)>,
}
struct Take {
    wav: String,
    stamp: i64,
    name: String,
}
#[derive(Default)]
struct Counts {
    kinds: [usize; KINDS.len()],
    tones: [usize; 3],
    forms: [usize; 3],
    takes: Vec<usize>,
    stars: usize,
    fresh: usize,
}
#[derive(Default)]
pub(super) struct Blend {
    pub open: bool,
    takes: Vec<Take>,
    items: Vec<Item>,
    /// The found sounds, in the order they are listed.
    hits: Vec<usize>,
    /// How many each choice would leave, with the other choices as they are.
    counts: Counts,
    text: String,
    typing: bool,
    /// What to look for. Nothing chosen looks for anything.
    kinds: BTreeSet<usize>,
    tones: BTreeSet<usize>,
    forms: BTreeSet<usize>,
    from: BTreeSet<String>,
    stars: bool,
    fresh: bool,
    order: usize,
    /// List the sounds most like this one first.
    like: Option<Sound>,
    heard: Option<Sound>,
    row: usize,
    take: usize,
    /// Which choices show when there is no room for all.
    page: usize,
    size: usize,
    way: usize,
    /// Let a shuffle take out what the song uses.
    lose_song: bool,
    keep_stars: bool,
    dice: riffs::Dice,
}
impl Blend {
    /// Forget what was read, so that new names and recordings show.
    pub fn stale(&mut self) {
        self.takes.clear();
        self.items.clear();
        self.hits.clear();
    }
    pub fn hit(&self, i: usize) -> Option<&Item> {
        self.items.get(*self.hits.get(i)?)
    }
    #[cfg(test)]
    pub fn found(&self) -> Vec<String> {
        let all = self.hits.iter().map(|i| &self.items[*i]);
        all.map(|v| format!("{} {}", v.family, v.title)).collect()
    }
    fn narrowed(&self) -> bool {
        let sets = [&self.kinds, &self.tones, &self.forms];
        let any = sets.iter().any(|v| !v.is_empty()) || !self.from.is_empty();
        any || self.stars || self.fresh || !self.text.is_empty()
    }
    fn at_heard(&self) -> Option<usize> {
        let heard = self.heard.as_ref()?;
        let own = |i: &usize| self.items[*i].sound.same(heard);
        self.hits.iter().position(own)
    }
    /// The types any recording has.
    fn kinds_known(&self) -> Vec<usize> {
        let has = |k: &usize| self.items.iter().any(|v| v.kind == *k);
        (0..KINDS.len()).filter(has).collect()
    }
    /// The searches typed. A comma separates them, and each needs all of its words.
    fn searches(&self) -> Vec<Vec<String>> {
        let words = |v| {
            let v = plain(v);
            v.split_whitespace().map(|w| format!(" {w}")).collect()
        };
        let all = self.text.split(',').map(words);
        all.filter(|v: &Vec<_>| !v.is_empty()).collect()
    }
}
/// The words of a text, each after a space.
fn plain(text: &str) -> String {
    let text = text.to_lowercase();
    format!(" {}", text.replace(|c: char| !c.is_alphanumeric(), " "))
}
/// The sounds listed beside a recording.
fn read(take: &Take, k: usize) -> Vec<Item> {
    let file = std::path::Path::new(&take.wav).with_extension("json");
    let text = std::fs::read_to_string(file).unwrap_or_default();
    let map: V = serde_json::from_str(&text).unwrap_or_default();
    let item = |(i, v): (usize, &V)| {
        let sound = Sound {
            wav: take.wav.clone(),
            stamp: take.stamp,
            start: n(&v["start"]),
            end: n(&v["end"]),
        };
        let (family, title) = titled(s(&v["name"]), i);
        let kind = kinds::kind(&family, &title);
        let label = KINDS[kind].0;
        let words = plain(&format!("{family} {title} {label} {}", take.name));
        (sound.end > sound.start).then_some(Item {
            sound,
            family,
            title,
            take: k,
            kind,
            star: yes(&v["star"]),
            words,
            look: None,
        })
    };
    let slices = rows(&map["slices"]).iter().enumerate();
    slices.filter_map(item).collect()
}
fn flip<T: Ord>(set: &mut BTreeSet<T>, v: T) {
    if !set.remove(&v) {
        set.insert(v);
    }
}
/// The colour of a type.
fn tint(kind: usize) -> visuals::Ink {
    forge::INKS[kind % forge::INKS.len()]
}
fn short(name: &str) -> &str {
    name.strip_prefix("Monolith ").unwrap_or(name)
}
/// How far down a list of `all` rows the `shown` ones from `first` are.
fn rail(b: &mut PageMarkup, (x, y, h): (i32, i32, i32), first: usize, shown: usize, all: usize) {
    if all > shown {
        let long = (h * shown as i32 / all as i32).max(18);
        let at = (h - long) * first as i32 / (all - shown) as i32;
        b.rect("forgeRail nohit", (x, y, 3, h));
        b.rect("forgeRail on nohit", (x, y + at, 3, long));
    }
}
/// A choice, which says how many sounds it would show.
fn chip(b: &mut PageMarkup, name: &str, area: Bounds, label: &str, count: usize, on: bool) {
    let class = match (on, count) {
        (true, _) => "blendChip on",
        (_, 0) => "blendChip none",
        _ => "blendChip",
    };
    let text = if area.2 >= label.len() as i32 * 6 + 30 {
        format!("{label}  {count}")
    } else {
        label.into()
    };
    let kind = input::split(name);
    let look = match kind {
        ("blendKind", k) if !on && count > 0 => format!(";color:{}", css(tint(k as usize))),
        _ => String::new(),
    };
    let size = if area.2 < 66 { 9 } else { 11 };
    b.add(
        name,
        class,
        area,
        &text,
        &format!("font-size:{size}px{look}"),
    );
}

/// Where the found sounds stand, and the buttons under them.
struct Grid {
    cols: usize,
    bands: usize,
    high: i32,
    /// Buttons to a line, the height of one, and that of all the lines.
    each: usize,
    button: i32,
    foot: i32,
}
/// Where each group of choices stands on the left plate.
struct Choices {
    /// There is room for every group at once.
    all: bool,
    find: Bounds,
    tabs: Bounds,
    /// The first line of types with its height, and how many share it.
    kinds: Bounds,
    cols: i32,
    sound: Bounds,
    /// The first recording, and how many fit.
    list: (Bounds, usize),
}

impl Workspace {
    fn blend_shown(&self) -> bool {
        self.shop.open && self.shop.blend.open
    }
    /// Read the recordings the library lists, and find what is asked for in them. Subs made to
    /// match another recording are left out.
    pub(super) fn blend_sync(&mut self) {
        if !self.blend_shown() {
            return;
        }
        let mut known = self.shop.known();
        known.sort_by(|a, b| a.2.cmp(&b.2));
        let b = &mut self.shop.blend;
        let same = |(t, k): (&Take, &(String, i64, String))| t.wav == k.0 && t.stamp == k.1;
        if b.takes.len() != known.len() || !b.takes.iter().zip(&known).all(same) {
            let take = |(wav, stamp, name)| Take { wav, stamp, name };
            b.takes = known.into_iter().map(take).collect();
            let takes = b.takes.iter().enumerate();
            b.items = takes.flat_map(|(k, t)| read(t, k)).collect();
            let takes = &b.takes;
            b.from.retain(|w| takes.iter().any(|t| t.wav == *w));
        }
        for item in b.items.iter_mut().filter(|v| v.look.is_none()) {
            if let Some(Some(shape)) = self.stones.seen.get(&item.sound.key()) {
                let (tone, form) = (kinds::tone(shape), kinds::form(shape));
                item.look = Some((tone, form, shape.bright));
                let more = format!(" {} {}", TONES[tone], FORMS[form]);
                item.words += &more.to_lowercase();
            }
        }
        self.blend_find();
    }
    fn blend_find(&mut self) {
        let b = &self.shop.blend;
        let searches = b.searches();
        let mut counts = Counts {
            takes: vec![0; b.takes.len()],
            ..Default::default()
        };
        let mut hits = vec![];
        let fits = |set: &BTreeSet<usize>, v: Option<usize>| {
            set.is_empty() || v.is_some_and(|v| set.contains(&v))
        };
        for (i, v) in b.items.iter().enumerate() {
            let all = |words: &Vec<String>| words.iter().all(|w| v.words.contains(w));
            if !searches.is_empty() && !searches.iter().any(all) {
                continue;
            }
            let (tone, form) = (v.look.map(|l| l.0), v.look.map(|l| l.1));
            let fresh = self.holds(&v.sound).is_none();
            let pass = [
                fits(&b.kinds, Some(v.kind)),
                fits(&b.tones, tone),
                fits(&b.forms, form),
                b.from.is_empty() || b.from.contains(&b.takes[v.take].wav),
                !b.stars || v.star,
                !b.fresh || fresh,
            ];
            let but = |k: usize| usize::from((0..pass.len()).all(|i| i == k || pass[i]));
            counts.kinds[v.kind] += but(0);
            if let (Some(tone), Some(form)) = (tone, form) {
                counts.tones[tone] += but(1);
                counts.forms[form] += but(2);
            }
            counts.takes[v.take] += but(3);
            counts.stars += usize::from(v.star) * but(4);
            counts.fresh += usize::from(fresh) * but(5);
            if !pass.contains(&false) {
                hits.push(i);
            }
        }
        let shape = |v: &Sound| self.stones.seen.get(&v.key())?.as_ref();
        if let Some(own) = b.like.as_ref().and_then(shape) {
            let far = |i: usize| shape(&b.items[i].sound).map_or(9., |v| kinds::apart(own, v));
            let mut near: Vec<_> = hits.iter().map(|i| (far(*i), *i)).collect();
            near.sort_by(|a, b| a.0.total_cmp(&b.0));
            hits = near.into_iter().map(|v| v.1).collect();
        } else if b.order == 0 {
            // Sounds without a name say the least, so they go last.
            hits.sort_by_key(|i| b.items[*i].family.is_empty());
        } else if b.order == 1 {
            hits.sort_by_key(|i| (&b.items[*i].family, &b.items[*i].title));
        } else if b.order == 2 {
            let bright = |i: &usize| b.items[*i].look.map_or(9., |v| v.2);
            hits.sort_by(|a, b| bright(a).total_cmp(&bright(b)));
        }
        let b = &mut self.shop.blend;
        (b.hits, b.counts) = (hits, counts);
        self.blend_clamp();
    }
    /// The next sounds to read: those on show, and then a recording at a time.
    pub(super) fn blend_unread(&self) -> Vec<Sound> {
        let b = &self.shop.blend;
        let new = |v: &&Item| !self.stones.seen.contains_key(&v.sound.key());
        let shown = self.blend_range().filter_map(|i| b.hit(i));
        let shown: Vec<_> = shown.filter(new).map(|v| v.sound.clone()).collect();
        if !shown.is_empty() {
            return shown;
        }
        let Some(first) = b.items.iter().find(new) else {
            return vec![];
        };
        let own = b.items.iter().filter(|v| v.take == first.take);
        own.filter(new).map(|v| v.sound.clone()).collect()
    }
    fn blend_grid(&self) -> Grid {
        let (_, _, w, h) = self.stone_layout().right;
        let lines = if w >= 860 { 1 } else { 2 };
        let button = if h < 200 { 20 } else { 27 };
        let foot = lines * (button + 4) + 7;
        let room = h - 32 - foot;
        let bands = (room / 78).max(1);
        Grid {
            cols: ((w - 24) / 146).max(2) as usize,
            bands: bands as usize,
            high: (room / bands).min(108),
            each: 8 / lines as usize,
            button,
            foot,
        }
    }
    /// The found sounds on show.
    fn blend_range(&self) -> std::ops::Range<usize> {
        let (b, g) = (&self.shop.blend, self.blend_grid());
        let from = (b.row * g.cols).min(b.hits.len());
        from..(from + g.cols * g.bands).min(b.hits.len())
    }
    fn blend_clamp(&mut self) {
        let g = self.blend_grid();
        let lines = self.blend_choices().list.1;
        let b = &mut self.shop.blend;
        let last = b.hits.len().div_ceil(g.cols).saturating_sub(g.bands);
        b.row = b.row.min(last);
        b.take = b.take.min(b.takes.len().saturating_sub(lines));
    }
    pub(super) fn blend_scroll(&mut self, choices: bool, by: i32) {
        let b = &mut self.shop.blend;
        let at = if choices { &mut b.take } else { &mut b.row };
        *at = at.saturating_add_signed(by as isize);
        self.blend_clamp();
        self.rebuild = true;
    }

    /// Hear the found sound `i`, whichever recording it is in.
    fn blend_hear(&mut self, i: usize) -> V {
        let Some(item) = self.shop.blend.hit(i) else {
            return V::Null;
        };
        let sound = item.sound.clone();
        let args = json!({"wav":sound.wav,"start":sound.start,"end":sound.end});
        let g = self.blend_grid();
        let b = &mut self.shop.blend;
        b.heard = Some(sound);
        let row = i / g.cols;
        b.row = b.row.clamp((row + 1).saturating_sub(g.bands), row);
        self.rebuild = true;
        recorder("hear", args)
    }
    /// Keys this page takes: the search, and up and down to hear one sound after another.
    pub(super) fn blend_key(&mut self, e: &V, key: &str) -> Option<V> {
        if !self.blend_shown() || self.press.is_some() || yes(&e["alt"]) {
            return None;
        }
        let ctrl = yes(&e["ctrl"]);
        let from = self.blend_range().start;
        let b = &mut self.shop.blend;
        match key.trim_start_matches("cursor ") {
            "f" if ctrl => b.typing = true,
            _ if ctrl => return None,
            way @ ("up" | "down") => {
                let at = match b.at_heard() {
                    Some(at) if way == "down" => (at + 1).min(b.hits.len() - 1),
                    Some(at) => at.saturating_sub(1),
                    None => from,
                };
                return Some(self.blend_hear(at));
            }
            _ if !b.typing => return None,
            "escape" | "tab" | "return" | "enter" => b.typing = false,
            _ => {
                if key == "backspace" {
                    b.text.pop();
                } else if b.text.len() < 60 {
                    let text = s(&e["text"]).chars().filter(|c| !c.is_control());
                    b.text.extend(text);
                }
                b.row = 0;
            }
        }
        self.rebuild = true;
        Some(V::Null)
    }
    /// A press anywhere else ends the typing.
    pub(super) fn blend_leave(&mut self, x: f64, y: f64) {
        if self.shop.blend.typing && self.target(x, y) != "blendFind" {
            self.shop.blend.typing = false;
            self.rebuild = true;
        }
    }

    /// Which stones a shuffle leaves in.
    fn blend_kept(&self) -> Vec<bool> {
        let b = &self.shop.blend;
        let used = self.stones_used();
        let list = self.stones.list.iter().enumerate();
        list.map(|(i, s)| !b.lose_song && used[i] || b.keep_stars && s.star)
            .collect()
    }
    /// Up to `count` found sounds the instrument lacks, or that it may take again when `again`.
    fn blend_draw(&mut self, count: usize, kept: &[bool], again: bool) -> Vec<(String, Sound)> {
        let b = &self.shop.blend;
        let mut piles = std::collections::BTreeMap::<usize, Vec<_>>::new();
        for v in b.hits.iter().map(|i| &b.items[*i]) {
            if self.holds(&v.sound).is_some_and(|i| !again || kept[i]) {
                continue;
            }
            let pile = [v.kind, v.take, 0][b.way];
            let own = (v.family.clone(), v.sound.clone());
            piles.entry(pile).or_default().push(own);
        }
        let mut piles: Vec<_> = piles.into_values().collect();
        let dice = &mut self.shop.blend.dice;
        let mut out = vec![];
        while out.len() < count && !piles.is_empty() {
            // Which piles give one more than the rest is left to chance.
            for i in (1..piles.len()).rev() {
                piles.swap(i, dice.below(i + 1));
            }
            for pile in &mut piles {
                if out.len() < count {
                    out.push(pile.swap_remove(dice.below(pile.len())));
                }
            }
            piles.retain(|p| !p.is_empty());
        }
        out
    }
    fn blend_shuffle(&mut self) -> V {
        let kept = self.blend_kept();
        let held = kept.iter().filter(|v| **v).count();
        let count = SIZES[self.shop.blend.size].saturating_sub(held);
        let new = self.blend_draw(count, &kept, true);
        if new.is_empty() {
            let text = if count == 0 {
                "The kept sounds already fill it. Ask for more, or keep fewer."
            } else {
                "Nothing new was found to shuffle in. Clear a filter."
            };
            return self.shop.say(text);
        }
        let list = &self.stones.list;
        let mut parts: Vec<(String, Part)> = (0..list.len())
            .filter(|i| kept[*i])
            .map(|i| (list[i].family.clone(), Part::Held(i)))
            .collect();
        parts.extend(new.into_iter().map(|(family, v)| {
            let part = self.holds(&v).map_or(Part::New(v), Part::Held);
            (family, part)
        }));
        // Families stand together, and those of one type side by side.
        parts.sort_by_key(|p| (kinds::kind(&p.0, ""), p.0.clone()));
        let parts: Vec<_> = parts.into_iter().map(|p| p.1).collect();
        let count = parts.len();
        let follow = !self.shop.blend.lose_song;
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
    fn blend_some(&mut self) -> V {
        let kept = self.blend_kept();
        let mut free: Vec<_> = (0..kept.len()).filter(|i| !kept[*i]).collect();
        let new = self.blend_draw(free.len().div_ceil(4), &kept, false);
        if new.is_empty() {
            return self
                .shop
                .say("Every found sound is in already. Look for more, or keep fewer.");
        }
        let mut parts = self.held();
        let count = new.len();
        for (_, sound) in new {
            let at = free.swap_remove(self.shop.blend.dice.below(free.len()));
            parts[at] = Part::Swap(at, sound);
        }
        let reply = self.arrange_as(parts, self.stones.pick, true);
        if reply["op"].is_string() {
            self.shop.say(&format!("Swapped {count} sounds."));
        }
        reply
    }
    fn blend_all(&mut self) -> V {
        let b = &self.shop.blend;
        let found = b.hits.iter().map(|i| &b.items[*i].sound);
        let all: Vec<_> = found.filter(|v| self.holds(v).is_none()).cloned().collect();
        let room = FULL.saturating_sub(self.stones.list.len());
        if all.is_empty() {
            return self.shop.say("Every found sound is in already.");
        }
        if all.len() > room {
            let text = format!(
                "{} found sounds to add and room for {room}. Narrow the search, or shuffle.",
                all.len()
            );
            return self.shop.say(&text);
        }
        self.add_sounds(all, usize::MAX)
    }
    pub(super) fn blend_action(&mut self, what: &str, k: usize) -> V {
        self.rebuild = true;
        self.shop.say("");
        let b = &mut self.shop.blend;
        // Looking for something else shows the new list from its start.
        if matches!(
            what,
            "blendKind"
                | "blendTone"
                | "blendForm"
                | "blendFrom"
                | "blendStarred"
                | "blendFresh"
                | "blendClear"
                | "blendOrder"
                | "blendLike"
        ) {
            b.row = 0;
        }
        match what {
            "blendOpen" => {
                b.open = true;
                b.stale();
                if !self.shop.open {
                    return self.shop_action("shopOpen", 0);
                }
            }
            "blendFind" => b.typing = true,
            "blendKind" => flip(&mut b.kinds, k),
            "blendTone" => flip(&mut b.tones, k),
            "blendForm" => flip(&mut b.forms, k),
            "blendFrom" => {
                if let Some(take) = b.takes.get(k) {
                    flip(&mut b.from, take.wav.clone());
                }
            }
            "blendStarred" => b.stars = !b.stars,
            "blendFresh" => b.fresh = !b.fresh,
            "blendClear" => {
                b.text.clear();
                for set in [&mut b.kinds, &mut b.tones, &mut b.forms] {
                    set.clear();
                }
                b.from.clear();
                (b.stars, b.fresh) = (false, false);
            }
            "blendPage" => b.page = k,
            "blendOrder" if b.like.is_some() => b.like = None,
            "blendOrder" => b.order = (b.order + 1) % ORDERS.len(),
            "blendLike" => {
                // From the sound heard last, or else the picked stone.
                let pick = self.stones.list.get(self.stones.pick);
                let own = b.heard.clone().or(pick.map(|v| v.sound.clone()));
                let again = matches!((&b.like, &own), (Some(a), Some(b)) if a.same(b));
                b.like = own.filter(|_| !again);
            }
            "blendSound" | "blendWave" => return self.blend_hear(k),
            "blendIn" => {
                let Some(sound) = b.hit(k).map(|v| v.sound.clone()) else {
                    return V::Null;
                };
                let pick = self.stones.pick;
                if let Some(i) = self.holds(&sound) {
                    self.stone_step(i as i64 - pick as i64);
                } else {
                    let full = self.shop_full();
                    return self.put_sound(sound, if full { pick } else { usize::MAX });
                }
            }
            "blendSize" => b.size = (b.size + 1) % SIZES.len(),
            "blendWay" => b.way = (b.way + 1) % WAYS.len(),
            "blendSong" => b.lose_song = !b.lose_song,
            "blendStars" => b.keep_stars = !b.keep_stars,
            "blendShuffle" => return self.blend_shuffle(),
            "blendSwap" => return self.blend_some(),
            "blendAll" => return self.blend_all(),
            "blendUndo" => return self.action("undo"),
            _ => {}
        }
        V::Null
    }
    pub(super) fn blend_help(&self, what: &str, k: i64) -> Option<&'static str> {
        Some(match what {
            "blendOpen" => "Find sounds in every monolith and mix them into this one",
            "blendFind" => "Ctrl + F  /  Try: dark growl  /  A comma finds either: growl, talk",
            "blendKind" => "Show this type. Light several to see them all.",
            "blendTone" => "By how bright it sounds",
            "blendForm" => match k {
                0 => "Dies away soon after it starts",
                1 => "Lasts without a break",
                _ => "Falls away and comes back, again and again",
            },
            "blendFrom" => "Only from this recording. Light several to use them all.",
            "blendStarred" => "Only your favourites",
            "blendFresh" => "Only sounds this instrument does not have",
            "blendClear" => "Show every sound again",
            "blendLike" => "First those most like the sound you heard last",
            "blendOrder" => "The order they are listed in. Click for the next.",
            "blendSound" | "blendWave" => {
                "Press to hear, or use Up and Down  /  Drag to the stones to place it"
            }
            "blendIn" if self.shop_full() => "It is full: take the place of the picked stone",
            "blendIn" => "Add it after the last stone",
            "blendWay" => WAYS[self.shop.blend.way].1,
            "blendSize" => "How many sounds a shuffle leaves in. Click for another number.",
            "blendSong" => "Lit: notes keep their sounds. Unlit: they play the new ones.",
            "blendStars" => "A shuffle leaves your favourites in",
            "blendShuffle" => "Fill the instrument again from the sounds found",
            "blendSwap" => "Trade a quarter of the sounds for ones found",
            "blendAll" => "Add every sound found after the ones here",
            "blendUndo" => "Bring back the sounds before  /  Ctrl + Z",
            _ => return None,
        })
    }

    pub(super) fn draw_blend(&self, b: &mut PageMarkup) {
        self.draw_choices(b);
        self.draw_found(b);
    }
    fn blend_choices(&self) -> Choices {
        let (x, y, w, h) = self.stone_layout().left;
        let (l, wide, floor) = (x + 12, w - 24, y + h - 9);
        let all = h >= 330;
        let tall = if all { 26 } else { 22 };
        let find = (l, y + 9, wide, tall);
        let mut top = y + 16 + tall;
        let tabs = (l, top, wide, 20);
        if !all {
            top += 24;
        }
        let count = self.shop.blend.kinds_known().len() as i32;
        let cols = if all || (count + 2) / 3 * 19 <= floor - top {
            3
        } else {
            4
        };
        let lines = (count + cols - 1) / cols;
        let mut c = Choices {
            all,
            find,
            tabs,
            kinds: (l, top, wide, ((floor - top) / lines.max(1)).clamp(14, 24)),
            cols,
            sound: (l, top, wide, ((floor - top) / 3).clamp(15, 26)),
            list: ((l, top, wide, 19), 0),
        };
        if all {
            let step = ((h - 170) / 11).clamp(19, 27);
            c.kinds.3 = step;
            c.sound = (l, top + lines * step + 6, wide, step + 1);
            c.list.0 = (l, c.sound.1 + 3 * (step + 1) + 6, wide, 21);
        }
        c.list.1 = ((floor - c.list.0.1) / c.list.0.3).max(1) as usize;
        c
    }
    fn draw_choices(&self, b: &mut PageMarkup) {
        let (m, c) = (&self.shop.blend, self.blend_choices());
        let shows = |k: usize| c.all || m.page == k;
        let (l, y, wide, h) = c.find;
        let class = if m.typing {
            "blendFind on"
        } else {
            "blendFind"
        };
        let wide = if m.narrowed() { wide - 50 } else { wide };
        b.add("blendFind", class, (l, y, wide, h), "", "");
        b.controls.push(("blendFind".into(), "Find sounds".into()));
        let (text, ink) = match (m.typing, m.text.is_empty()) {
            (true, _) => (format!("{}|", m.text), "#fff0da"),
            (_, true) => ("Find: dark growl, stutter...".into(), "#a3968a"),
            _ => (m.text.clone(), "#fff0da"),
        };
        let look = format!("color:{ink};font-size:12px");
        b.add("", "nohit", (l + 9, y, wide - 16, h), &text, &look);
        if m.narrowed() {
            let area = (l + wide + 5, y, 45, h);
            b.add("blendClear", "forge", area, "Clear", "font-size:11px");
        }
        if !c.all {
            let (l, y, wide, h) = c.tabs;
            let heard = !m.tones.is_empty() || !m.forms.is_empty() || m.stars || m.fresh;
            let lit = [!m.kinds.is_empty(), heard, !m.from.is_empty()];
            for (i, name) in PAGES.iter().enumerate() {
                let class = if m.page == i {
                    "forgePage on"
                } else {
                    "forgePage"
                };
                let area = (l + i as i32 * wide / 3, y, wide / 3 - 3, h);
                let text = format!("{name}{}", if lit[i] { " \u{2022}" } else { "" });
                let name = format!("blendPage{i}");
                b.add(&name, class, area, &text, "font-size:11px");
            }
        }
        if shows(0) {
            let (l, top, wide, step) = c.kinds;
            let cell = (wide + 4) / c.cols;
            for (i, k) in m.kinds_known().into_iter().enumerate() {
                let (col, line) = (i as i32 % c.cols, i as i32 / c.cols);
                let area = (l + col * cell, top + line * step, cell - 4, step - 3);
                let (name, on) = (format!("blendKind{k}"), m.kinds.contains(&k));
                chip(b, &name, area, KINDS[k].0, m.counts.kinds[k], on);
            }
        }
        if shows(1) {
            let (l, top, wide, line) = c.sound;
            let cell = (wide + 4) / 3;
            for i in 0..3 {
                let area = (l + i as i32 * cell, top, cell - 4, line - 3);
                let (name, on) = (format!("blendTone{i}"), m.tones.contains(&i));
                chip(b, &name, area, TONES[i], m.counts.tones[i], on);
                let area = (area.0, top + line, area.2, area.3);
                let (name, on) = (format!("blendForm{i}"), m.forms.contains(&i));
                chip(b, &name, area, FORMS[i], m.counts.forms[i], on);
            }
            let half = (wide + 4) / 2;
            let area = (l, top + 2 * line, half - 4, line - 3);
            chip(b, "blendStarred", area, "Starred", m.counts.stars, m.stars);
            let area = (l + half, area.1, area.2, area.3);
            chip(b, "blendFresh", area, "Not in yet", m.counts.fresh, m.fresh);
        }
        if shows(2) {
            let ((l, top, wide, lane), lines) = c.list;
            for (i, take) in m.takes.iter().enumerate().skip(m.take).take(lines) {
                let y = top + (i - m.take) as i32 * lane;
                let on = m.from.contains(&take.wav);
                let class = if on { "shopRow on" } else { "shopRow" };
                let count = m.counts.takes[i];
                let ink = if count == 0 && !on {
                    "color:#75695f"
                } else {
                    ""
                };
                let look = format!("padding-right:44px;font-size:11px;{ink}");
                let (name, area) = (format!("blendFrom{i}"), (l, y, wide - 7, lane - 2));
                b.add(&name, class, area, short(&take.name), &look);
                let area = (l + wide - 52, y, 38, lane - 2);
                b.add("", "nohit shopCount", area, &count.to_string(), "");
            }
            let track = (l + wide - 3, top, lane * lines as i32 - 2);
            rail(b, track, m.take, lines, m.takes.len());
        }
    }
    fn draw_found(&self, b: &mut PageMarkup) {
        let (x, y, w, h) = self.stone_layout().right;
        let (m, g) = (&self.shop.blend, self.blend_grid());
        let (l, wide) = (x + 12, w - 24);
        let mut text = match (m.hits.len(), m.items.len()) {
            (found, all) if found == all => format!("{all} sounds"),
            (found, all) => format!("{found} of {all} sounds"),
        };
        let new = |v: &Item| !self.stones.seen.contains_key(&v.sound.key());
        if m.items.iter().any(new) {
            text += "  \u{00b7}  listening...";
        }
        b.text("shopHead", (l + 2, y + 6, wide - 196, 21), &text);
        let like = m.like.is_some();
        let class = if like { "forge on" } else { "forge" };
        let size = "font-size:11px";
        let area = (l + wide - 182, y + 6, 70, 21);
        b.add("blendLike", class, area, "Similar", size);
        let order = if like { "Nearest" } else { ORDERS[m.order] };
        let area = (l + wide - 108, y + 6, 106, 21);
        b.add("blendOrder", "forge", area, order, size);
        if m.hits.is_empty() {
            let text = if m.items.is_empty() {
                "Recordings in the library are searched here."
            } else {
                "Nothing matches all of that. Clear a filter, or try another word."
            };
            let area = (l, y + 32, wide, h - 32 - g.foot);
            b.add("", "stoneNote nohit", area, text, "justify-content:center");
        }
        let cell = wide / g.cols as i32;
        let shown = self.blend_range();
        let heard = m.at_heard();
        for i in shown.clone() {
            let Some(item) = m.hit(i) else { continue };
            let k = i - shown.start;
            let x = l + (k % g.cols) as i32 * cell;
            let y = y + 32 + (k / g.cols) as i32 * g.high;
            let held = self.holds(&item.sound).is_some();
            let class = if heard == Some(i) {
                "shopTile on"
            } else {
                "shopTile"
            };
            let (name, area) = (format!("blendSound{i}"), (x + 2, y, cell - 4, g.high - 5));
            b.add(&name, class, area, "", "");
            let whole = format!("{} {}", item.family, item.title);
            b.controls.push((name, whole.trim().into()));
            let (label, long) = match (held, self.shop_full()) {
                (true, _) => ("In", 30),
                (_, true) => ("Swap", 38),
                _ => ("Add", 30),
            };
            let area = (x + 8, y + 2, cell - long - 18, 19);
            b.add("", "nohit shopName", area, &item.title, "");
            let class = if held { "forge on" } else { "forge" };
            let area = (x + cell - long - 6, y + 3, long, 18);
            b.add(&format!("blendIn{i}"), class, area, label, "font-size:10px");
            let foot = if g.high >= 72 { 15 } else { 0 };
            let area = (x + 5, y + 24, cell - 10, g.high - 32 - foot);
            b.add(&format!("blendWave{i}"), "stoneArt", area, "", "");
            if foot > 0 {
                let from = short(&m.takes[item.take].name);
                let text = match item.family.as_str() {
                    "" => from.into(),
                    family => format!("{}  \u{00b7}  {from}", family.to_uppercase()),
                };
                let look = format!("font-size:9px;color:{}", css(tint(item.kind)));
                let area = (x + 8, y + g.high - 21, cell - 16, 14);
                b.add("", "nohit", area, &text, &look);
            }
        }
        let all = m.hits.len().div_ceil(g.cols);
        let track = (x + w - 8, y + 32, g.bands as i32 * g.high - 5);
        rail(b, track, m.row, g.bands, all);

        let size = format!("{} sounds", SIZES[m.size]);
        let foot = [
            ("blendShuffle", "Shuffle", true),
            ("blendSwap", "Swap a few", false),
            ("blendAll", "Add all", false),
            ("blendUndo", "Undo", false),
            ("blendSize", &size, false),
            ("blendWay", WAYS[m.way].0, false),
            ("blendSong", "Keep used", !m.lose_song),
            ("blendStars", "Keep starred", m.keep_stars),
        ];
        let cell = (wide + 5) / g.each as i32;
        let top = y + h - g.foot + 1;
        for (i, (name, label, on)) in foot.into_iter().enumerate() {
            let (col, line) = ((i % g.each) as i32, (i / g.each) as i32);
            let area = (
                l + col * cell,
                top + line * (g.button + 4),
                cell - 5,
                g.button,
            );
            let class = if on { "forge on" } else { "forge" };
            let size = if cell < 104 { 10 } else { 12 };
            b.add(name, class, area, label, &format!("font-size:{size}px"));
        }
    }
    pub(super) fn shade_blend(&mut self) {
        let look = |i: usize| {
            let item = self.shop.blend.hit(i)?;
            let shape = self.stones.seen.get(&item.sound.key())?.as_ref()?;
            let Sound {
                wav, start, end, ..
            } = &item.sound;
            let hearing = self.shop.hearing();
            let own = hearing.filter(|v| v.0 == wav && (v.1 - start).abs() < 0.001);
            let far = own.map(|v| (v.2 / (end - start)) as f32);
            Some((i, shape.peaks, tint(item.kind), far))
        };
        let shown: Vec<_> = self.blend_range().filter_map(look).collect();
        let top = shown.iter().flat_map(|v| v.1).fold(1e-4, f32::max);
        for (i, peaks, ink, far) in shown {
            let peaks = peaks.map(|v| (v / top).sqrt());
            self.paint_over(&format!("blendWave{i}"), (0, 0, 0, 0), |_, c| {
                forge::wave(c, &peaks, ink, far);
            });
        }
    }
}
