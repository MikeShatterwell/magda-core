// SPDX-License-Identifier: GPL-3.0-or-later
//! Writes riffs for a monolith: a rhythm, a tune, and which sound plays each note.
//! The rhythms and tunes follow Argent Morph's riff machine.

pub(super) struct Style {
    pub name: &'static str,
    pub about: &'static str,
    /// One bar in 16 steps, or 12 for triplets. m short, M short and leaned on, X hit,
    /// o open, - rings on, . silence.
    bars: &'static [&'static str],
    /// A fill takes over the end of a bar.
    fills: &'static [&'static str],
    plans: &'static [Plan],
}
#[derive(Clone, Copy, PartialEq)]
enum Plan {
    Pedal,
    Accents,
    Shift,
    Beats,
    Climb,
}
use Plan::*;
/// Its bars are cells that do not fit the bar line.
const SHIFTED: usize = 8;
const LONG: usize = 6;
pub(super) const TRIPLETS: usize = 5;
#[rustfmt::skip]
pub(super) const STYLES: [Style; 9] = [
    Style { name: "Stomp", about: "Half-time hits with space around them",
        bars: &["X---..m.X-......", "X--m....X---mm..", "X-..m.m.X-----..", "X-----..X-X-....", "X...M.m.X---..M.", "X-m...X-X---....", "X--X--..X---..mm", "mmX-....X---..X-"],
        fills: &["X-X-", "mmmm", "X--M", "...."], plans: &[Pedal, Pedal, Accents, Shift, Climb] },
    Style { name: "Talk", about: "Short calls and longer answers",
        bars: &["X-m.o-----......", "m.M.X---..o-----", "X-X-..o-------..", "Mm.MX-..o---M...", "X---m.m.o---..X-", "o---..M.X-M.o---", "..M.X-..o-----mm"],
        fills: &["o---", "M.X-", "o-------", "X-X-"], plans: &[Accents, Shift, Beats] },
    Style { name: "Roller", about: "Rolls along, leaning off the beat",
        bars: &["X-.m.mX-..m.X-.m", "X.mX-.m.mX-.m.X-", "X-m..X-m.mX-..m.", "m.X-.mX-m.X-.mm.", "X--m.X--.mX-.m.m", "X-.mX-.mm.X-.mX-"],
        fills: &["mXmX", "X-mm", "m.mX", "X-X-"], plans: &[Pedal, Shift, Accents] },
    Style { name: "Chugs", about: "Driving short notes with accents and gaps",
        bars: &["XmmmMmm.MmmmMm.m", "Xmm.Mmm.MmmmMmm.", "X.mmM.mmM.mmMmmm", "XmmmMmmmM.mmM.m.", "X.m.MmmmM.m.Mmm.", "XmmmmmM.mmmmM.M.", "Xmmm..MmXmmm..Mm"],
        fills: &["MmMm", "X-X-", "MmmmX...", "...."], plans: &[Pedal, Accents, Shift, Beats, Climb] },
    Style { name: "Stutter", about: "Bursts that stop dead",
        bars: &["MmMm....X---....", "XmXmX-..MmMm....", "....MmMmX---..mm", "MmMmMmMmX-......", "X-..MmM.X-..MmMm", "mMmMmM..X---X-..", "X-..X-..MmMmMmM."],
        fills: &["MmMm", "X-..", "MMMM", "...."], plans: &[Pedal, Beats, Climb, Shift] },
    Style { name: "Triplets", about: "Three to the beat, short and open",
        bars: &["XmmMmmMmmMmm", "X.mM.mM.mMmm", "o--Mmmo--Mmm", "X-.mmmX-.mmm", "X.mM.mX-----", "XmmX-.XmmX-.", "o-----MmmMmm", "XmmMmmo-----"],
        fills: &["X-m", "MMM", "o--o--", "X-----", "MmmX.."], plans: &[Pedal, Accents, Beats, Shift] },
    Style { name: "Long", about: "Held notes that let a sound move",
        bars: &["o---------------", "o-------o-------", "o-----o-----o---", "o-----------o-o-", "o---------o-----", "X-------o---o---", "o-----------..X-", "X-----..o-------"],
        fills: &["o---", "o-o-", "X---", "o---o---"], plans: &[Accents] },
    Style { name: "Gallop", about: "An eighth and two sixteenths, both ways",
        bars: &["X.mmM.mmM.mmM.mm", "XmM.mmM.XmM.mmM.", "X.mmM.mmMmmmM.M.", "XmmmM.mmXmmmM.mm", "X.mmX-..M.mmX-..", "X.mmM.M.M.mmM.M."],
        fills: &["MmMm", "X-X-", "X-..X-..", "M.M.MmMm"], plans: &[Pedal, Beats, Shift, Accents] },
    Style { name: "Shifted", about: "Groups of 3, 5 and 7 that slide across the bar",
        bars: &["Xmm", "X-m", "Xm.mm", "X-mMm", "X-mX-mm", "Xmm.Mm.", "X-mmX-m", "X-.mmm", "X-.X-.m.", "X--mm", "o--mmmm", "o----mm"],
        fills: &["MmMm", "X-X-", "X---", "...."], plans: &[Accents, Pedal, Climb] },
];
pub(super) const SCALES: [(&str, &[i32]); 5] = [
    ("Phrygian", &[0, 1, 3, 5, 7, 8, 10]),
    ("Minor", &[0, 2, 3, 5, 7, 8, 10]),
    ("Spanish", &[0, 1, 4, 5, 7, 8, 10]),
    ("Locrian", &[0, 1, 3, 5, 6, 8, 10]),
    ("Diminished", &[0, 1, 3, 4, 6, 7, 9]),
];
#[rustfmt::skip]
const LINES: [[i32; 4]; 15] = [
    [0, 1, 0, 2], [0, 2, 1, 0], [4, 3, 2, 1], [0, 5, 4, 1], [2, 1, 0, -1], [0, 4, 3, 4], [7, 6, 5, 4], [0, 0, 1, 3],
    [6, 4, 3, 1], [0, 3, 2, 1], [1, 0, 1, 2], [5, 4, 5, 1], [0, -1, 0, 1], [3, 2, 4, 1], [0, 7, 1, 5],
];
#[rustfmt::skip]
const FIRST: [&str; 24] = ["Ashen", "Molten", "Hollow", "Iron", "Black", "Buried", "Burning", "Cursed", "Broken", "Rusted", "Savage", "Severed", "Silent", "Sunken", "Twisted", "Withered", "Crimson", "Barbed", "Grave", "Feral", "Forsaken", "Scorched", "Leaden", "Ravenous"];
#[rustfmt::skip]
const SECOND: [&str; 24] = ["Altar", "Anvil", "Maw", "Gate", "Hammer", "Throne", "Furnace", "Spine", "Crown", "Fang", "Chain", "Pyre", "Tomb", "Idol", "Jaw", "Marrow", "Oath", "Pit", "Shard", "Siege", "Sigil", "Talon", "Warden", "Omen"];
const NUMERALS: [&str; 9] = ["II", "III", "IV", "V", "VI", "VII", "VIII", "IX", "X"];

/// Repeats exactly from its seed.
pub(super) struct Dice(pub u64);
impl Default for Dice {
    fn default() -> Self {
        let now = std::time::SystemTime::now().duration_since(std::time::UNIX_EPOCH);
        Self(now.map_or(1, |v| v.as_nanos() as u64))
    }
}
impl Dice {
    fn next(&mut self) -> u64 {
        self.0 = self.0.wrapping_add(0x9e37_79b9_7f4a_7c15);
        let mut v = self.0;
        v = (v ^ (v >> 30)).wrapping_mul(0xbf58_476d_1ce4_e5b9);
        v = (v ^ (v >> 27)).wrapping_mul(0x94d0_49bb_1331_11eb);
        v ^ (v >> 31)
    }
    pub fn below(&mut self, count: usize) -> usize {
        (self.next() % count.max(1) as u64) as usize
    }
    fn any<'a, T>(&mut self, list: &'a [T]) -> &'a T {
        &list[self.below(list.len())]
    }
    fn part(&mut self) -> f32 {
        (self.next() >> 40) as f32 / (1u64 << 24) as f32
    }
}

#[derive(Clone, Debug, PartialEq)]
pub(super) struct Note {
    /// In beats from the start of the riff.
    pub at: f64,
    pub long: f64,
    /// Semitones above the riff's root.
    pub step: i32,
    /// A hit, an open note or an accent, instead of a short note in a run.
    pub lean: bool,
    /// Its place in the monolith's list of sounds.
    pub stone: usize,
}
#[derive(Clone, Debug, Default, PartialEq)]
pub(super) struct Riff {
    pub name: String,
    pub style: usize,
    pub beats: f64,
    pub notes: Vec<Note>,
}
/// What is asked of every new riff. Nothing asked is left to chance.
#[derive(Clone, Debug, Default, PartialEq)]
pub(super) struct Limits {
    pub scale: Option<usize>,
    pub bars: Option<usize>,
    /// The highest step above the root.
    pub reach: Option<i32>,
    /// Notes to a beat, and the shares of the bar that ring and that are silent.
    pub busy: Option<f32>,
    pub ring: Option<f32>,
    pub space: Option<f32>,
}
impl Limits {
    fn shaped(&self) -> bool {
        self.busy.is_some() || self.ring.is_some() || self.space.is_some()
    }
    /// How far a pattern is from what was asked.
    fn strain(&self, bars: &[String], beat: usize) -> f32 {
        let (mut all, mut hits, mut open, mut gaps) = (0, 0, 0, 0);
        for bar in bars {
            let mut rings = false;
            for c in bar.bytes() {
                all += 1;
                hits += i32::from(!matches!(c, b'-' | b'.'));
                if c != b'-' {
                    rings = matches!(c, b'o' | b'X');
                }
                open += i32::from(rings);
                gaps += i32::from(c == b'.');
            }
        }
        let all = all.max(1) as f32;
        let off = |is: f32, want: Option<f32>| want.map_or(0., |w| (is - w).powi(2));
        2. * off(
            hits as f32 * beat as f32 / all / 4.,
            self.busy.map(|v| v / 4.),
        ) + off(open as f32 / all, self.ring)
            + off(gaps as f32 / all, self.space)
    }
}

/// Steps to notes, with the tune and the sounds still to come.
fn play(steps: &str, from: f64, step: f64, out: &mut Vec<Note>) {
    let steps = steps.as_bytes();
    for (i, c) in steps.iter().enumerate() {
        if matches!(c, b'-' | b'.') {
            continue;
        }
        let ring = steps[i + 1..].iter().take_while(|c| **c == b'-').count() as f64 + 1.;
        let short = matches!(c, b'm' | b'M');
        out.push(Note {
            at: from + i as f64 * step,
            long: step * if short { 0.8 } else { ring * 0.95 },
            step: 0,
            lean: *c != b'm',
            stone: 0,
        });
    }
}
fn within(n: &Note, from: f64, long: f64) -> bool {
    n.at >= from - 1e-6 && n.at < from + long - 1e-6
}
struct Tune {
    plan: Plan,
    line: [i32; 4],
}
impl Tune {
    fn any(dice: &mut Dice, style: usize) -> Self {
        Self {
            plan: *dice.any(STYLES[style].plans),
            line: *dice.any(&LINES),
        }
    }
    /// Give the notes between two beats their pitches.
    fn sing(&self, notes: &mut [Note], (from, long): (f64, f64), scale: &[i32], reach: i32) {
        let steps: Vec<_> = (0..2)
            .flat_map(|octave| scale.iter().map(move |s| s + 12 * octave))
            .filter(|s| *s <= reach)
            .collect();
        let degree = |d: i32| steps[d.unsigned_abs() as usize % steps.len()];
        let line = |k: usize| self.line[k % 4];
        let count = notes.iter().filter(|n| within(n, from, long)).count();
        let mut leans = 0;
        let own = notes.iter_mut().filter(|n| within(n, from, long));
        for (i, n) in own.enumerate() {
            let at = n.at - from + 1e-6;
            let d = match self.plan {
                Pedal => 0,
                Accents if n.lean => line(leans),
                Accents => 0,
                Shift if at >= long * 0.75 => line(3),
                Shift if at >= long * 0.5 => line(0),
                Shift => 0,
                Beats => line(at as usize),
                Climb if count - i <= 4 => line(4 + i - count),
                Climb => 0,
            };
            leans += usize::from(n.lean);
            n.step = degree(d);
        }
    }
}
/// How much a riff leans on its strong notes.
pub(super) const FEELS: [(&str, f32); 3] = [("light", 0.45), ("strong", 0.9), ("none", 0.)];
/// How hard to strike a note `at` beats into its bar, from -64 to 63. The beat is firm, what comes
/// between is lighter the further off it falls, and a note the riff leans on is the hardest.
pub(super) fn accent(at: f64, lean: bool, amount: f32) -> i64 {
    let on = |unit: f64| (at / unit - (at / unit).round()).abs() < 0.02;
    let force = match () {
        _ if lean => 1.,
        _ if on(1.) => 0.3,
        _ if on(0.5) => -0.2,
        _ => -0.6,
    };
    (force * amount * 63.).round() as i64
}
fn step_at(notes: &[Note], beat: f64) -> i32 {
    let before = notes.iter().rev().find(|n| n.at <= beat + 1e-6);
    before.or(notes.first()).map_or(0, |n| n.step)
}
fn reach(limits: &Limits) -> i32 {
    limits.reach.unwrap_or(12)
}
fn scale(limits: &Limits, dice: &mut Dice) -> &'static [i32] {
    let k = limits.scale.unwrap_or_else(|| dice.below(SCALES.len()));
    SCALES[k % SCALES.len()].1
}

/// The parts of a riff and the order they come in. A turn plays its part with another ending.
#[derive(Clone)]
struct Plot {
    parts: Vec<String>,
    form: Vec<(usize, String)>,
    /// Steps in a run of cells that ignores the bar lines, or 0.
    run: usize,
}
impl Plot {
    fn draft(style: usize, limits: &Limits, dice: &mut Dice) -> Self {
        let kit = &STYLES[style];
        let bar = |dice: &mut Dice| dice.any(kit.bars).to_string();
        let turn = |dice: &mut Dice| dice.any(kit.fills).to_string();
        if style == SHIFTED {
            let own = if dice.below(4) == 0 { 2 } else { 4 };
            let mut parts = vec![bar(dice), bar(dice)];
            if dice.below(3) > 0 {
                parts[1] = parts[0].clone();
            }
            if limits.shaped() {
                // A longer cell has more ways to meet the limits, and still does not fit the bar.
                for p in &mut parts {
                    let once = p.clone();
                    while p.len() < 10 {
                        p.push_str(&once);
                    }
                }
            }
            let run = 16 * limits.bars.unwrap_or(own);
            let form = vec![(0, turn(dice))];
            return Self { parts, form, run };
        }
        let mut parts: Vec<_> = (0..3).map(|_| bar(dice)).collect();
        for _ in 0..8 {
            if parts[1] == parts[0] {
                parts[1] = bar(dice);
            }
        }
        let own = if style != LONG && dice.below(7) == 0 {
            2
        } else {
            4
        };
        let same = String::new;
        let bars = limits.bars.unwrap_or(own);
        let mut form = match bars {
            1 if dice.below(2) == 0 => vec![(0, same())],
            1 => vec![(0, turn(dice))],
            2 => vec![(0, same()), (1, turn(dice))],
            _ => match dice.below(6) {
                0 => vec![(0, same()), (0, same()), (1, same()), (0, turn(dice))],
                1 => vec![(0, same()), (1, same()), (0, same()), (2, turn(dice))],
                2 => vec![(0, same()), (0, same()), (0, same()), (1, turn(dice))],
                3 => vec![(0, same()), (1, same()), (0, same()), (1, turn(dice))],
                4 => vec![(0, same()), (0, turn(dice)), (1, same()), (2, turn(dice))],
                _ => vec![(0, same()), (0, same()), (1, same()), (2, same())],
            },
        };
        if bars == 8 {
            // The second time round ends another way.
            form.extend(form.clone());
            form[7] = (2, turn(dice));
        }
        Self {
            parts,
            form,
            run: 0,
        }
    }
    fn bars(&self) -> Vec<String> {
        let end = |bar: &str, turn: &str| format!("{}{turn}", &bar[..bar.len() - turn.len()]);
        if self.run == 0 {
            let bar = |(k, turn): &(usize, String)| end(&self.parts[*k], turn);
            return self.form.iter().map(bar).collect();
        }
        let mut run = String::new();
        for i in 0.. {
            run.push_str(&self.parts[usize::from(i % 4 == 3)]);
            if run.len() >= self.run {
                break;
            }
        }
        run.truncate(self.run);
        vec![end(&run, &self.form[0].1)]
    }
    /// Change one step somewhere, so every repeat of a bar changes alike.
    fn nudge(&mut self, dice: &mut Dice) {
        let turns = self.form.iter_mut().map(|f| &mut f.1);
        let mut open: Vec<_> = self.parts.iter_mut().chain(turns).collect();
        open.retain(|v| !v.is_empty());
        let k = dice.below(open.len());
        let mut b = open[k].clone().into_bytes();
        let mut put = |k: usize, c: u8| {
            if k < b.len() && (k > 0 || !matches!(c, b'.' | b'-')) {
                b[k] = c;
            }
        };
        let at = dice.below(open[k].len());
        match dice.below(6) {
            0 => put(at, b'm'),
            1 => put(at, b'.'),
            2 => put(at, b'-'),
            3 => put(at, b'M'),
            _ => {
                // Long notes start on the stronger steps.
                let start = at / 2 * 2;
                put(start, if dice.below(2) == 0 { b'X' } else { b'o' });
                for i in 0..=dice.below(6) {
                    put(start + 1 + i, b'-');
                }
            }
        }
        for i in 0..b.len() {
            // Nothing rings on from a short note or a gap.
            if b[i] == b'-' && !(i > 0 && matches!(b[i - 1], b'o' | b'X' | b'-')) {
                b[i] = if i == 0 { b'X' } else { b'.' };
            }
        }
        *open[k] = String::from_utf8(b).unwrap();
    }
}

/// A new rhythm and tune. The sounds are dealt afterwards.
pub(super) fn write(style: usize, limits: &Limits, dice: &mut Dice) -> Riff {
    let scale = scale(limits, dice);
    let beat = if style == TRIPLETS { 3 } else { 4 };
    let mut plot = Plot::draft(style, limits, dice);
    if limits.shaped() {
        let mut best = limits.strain(&plot.bars(), beat);
        for i in 0..1500 {
            let mut next = if i < 24 {
                Plot::draft(style, limits, dice)
            } else {
                plot.clone()
            };
            if i >= 24 {
                next.nudge(dice);
            }
            let now = limits.strain(&next.bars(), beat);
            if now < best {
                (plot, best) = (next, now);
            }
            if best < 2e-4 {
                break;
            }
        }
    }
    let name = format!("{} {}", dice.any(&FIRST), dice.any(&SECOND));
    let mut out = Riff {
        name,
        style,
        ..Default::default()
    };
    let mut tunes: Vec<_> = plot.parts.iter().map(|_| Tune::any(dice, style)).collect();
    // Most riffs open on the root, where the sounds were recorded.
    while tunes[0].line[0] != 0 && dice.below(5) > 0 {
        tunes[0].line = *dice.any(&LINES);
    }
    for (bar, (part, turn)) in plot.bars().iter().zip(&plot.form) {
        let long = bar.len() as f64 / beat as f64;
        play(bar, out.beats, 1. / beat as f64, &mut out.notes);
        let tune = &tunes[*part];
        let plan = if turn.is_empty() || plot.run > 0 {
            tune.plan
        } else {
            Climb
        };
        let line = tune.line;
        Tune { plan, line }.sing(&mut out.notes, (out.beats, long), scale, reach(limits));
        out.beats += long;
    }
    out
}
/// Another tune over the same rhythm. Bars with one rhythm keep one tune.
pub(super) fn resing(riff: &mut Riff, limits: &Limits, dice: &mut Dice) {
    let scale = scale(limits, dice);
    let bar = if riff.style == SHIFTED {
        riff.beats
    } else {
        4.
    };
    let mut sung: Vec<(Vec<(i64, bool)>, Tune)> = vec![];
    let mut from = 0.;
    while from < riff.beats - 1e-6 {
        let own = riff.notes.iter().filter(|n| within(n, from, bar));
        let shape: Vec<_> = own
            .map(|n| (((n.at - from) * 48.).round() as i64, n.lean))
            .collect();
        let k = sung.iter().position(|v| v.0 == shape).unwrap_or_else(|| {
            sung.push((shape, Tune::any(dice, riff.style)));
            sung.len() - 1
        });
        sung[k]
            .1
            .sing(&mut riff.notes, (from, bar), scale, reach(limits));
        from += bar;
    }
}
/// Put the tune of `was` on the rhythm of `riff`.
pub(super) fn keep_tune(riff: &mut Riff, was: &Riff) {
    for n in &mut riff.notes {
        n.step = step_at(&was.notes, n.at % was.beats.max(1.));
    }
}
/// Change the rhythm or the tune of one bar. The other bars stay as they are.
pub(super) fn vary(was: &Riff, limits: &Limits, dice: &mut Dice) -> Riff {
    let mut out = was.clone();
    let bars = ((was.beats / 4.).round() as usize).max(1);
    for _ in 0..16 {
        let from = 4. * dice.below(bars) as f64;
        if dice.below(2) == 0 {
            // Stay in a scale the riff already fits, if there is one.
            let own = |s: &&(&str, &'static [i32])| {
                was.notes
                    .iter()
                    .all(|n| s.1.contains(&n.step.rem_euclid(12)))
            };
            let fits: Vec<_> = SCALES.iter().filter(own).map(|s| s.1).collect();
            let scale = match limits.scale {
                None if !fits.is_empty() => dice.any(&fits),
                _ => scale(limits, dice),
            };
            let mut tune = Tune::any(dice, was.style);
            if tune.plan == Pedal {
                tune.plan = Climb;
            }
            tune.sing(&mut out.notes, (from, 4.), scale, reach(limits));
        } else {
            let whole = if was.style == TRIPLETS { 12 } else { 16 };
            let mut steps = String::new();
            while steps.len() < whole {
                let bar: &&str = dice.any(STYLES[was.style].bars);
                steps.push_str(bar);
            }
            steps.truncate(whole);
            let mut fresh = vec![];
            play(&steps, from, 4. / whole as f64, &mut fresh);
            for n in &mut fresh {
                n.step = step_at(&was.notes, n.at);
                let before = was.notes.iter().rev().find(|v| v.at <= n.at + 1e-6);
                n.stone = before.or(was.notes.first()).map_or(0, |v| v.stone);
            }
            out.notes.retain(|n| !within(n, from, 4.));
            out.notes.extend(fresh);
            out.notes.sort_by(|a, b| a.at.total_cmp(&b.at));
            for i in 1..out.notes.len() {
                let room = out.notes[i].at - out.notes[i - 1].at;
                out.notes[i - 1].long = out.notes[i - 1].long.min(room);
            }
        }
        if out.notes != was.notes && !out.notes.is_empty() {
            break;
        }
        out = was.clone();
    }
    out.name = renamed(&was.name);
    out
}
/// "Iron Maw" becomes "Iron Maw II", then III.
fn renamed(name: &str) -> String {
    let (front, last) = name.rsplit_once(' ').unwrap_or((name, ""));
    match NUMERALS.iter().position(|n| *n == last) {
        Some(k) => format!("{front} {}", NUMERALS[(k + 1) % NUMERALS.len()]),
        None => format!("{name} II"),
    }
}

/// How often the sound changes.
pub(super) const CHANGES: [(&str, &str); 5] = [
    ("Phrases", "A run of short notes keeps one sound"),
    ("Every note", "No note repeats the sound before it"),
    ("Every beat", "Each beat has its own sound"),
    (
        "Two in turn",
        "Two sounds answer each other, a new pair each bar",
    ),
    ("Every bar", "One sound holds the whole bar"),
];
/// What the dealer knows about one sound.
#[derive(Clone)]
pub(super) struct Voice {
    pub stone: usize,
    pub family: usize,
    pub seconds: f64,
    /// Loudness from its start to its end, each from 0 to 1.
    pub peaks: [f32; 96],
}
impl Voice {
    /// How well it fills a note this long: its quietest third counts as much as the rest.
    fn fills(&self, seconds: f64) -> f32 {
        let share = seconds / self.seconds.max(0.01);
        let end = ((share * 96.).ceil() as usize).clamp(3, 96);
        let mean = |v: &[f32]| v.iter().sum::<f32>() / v.len() as f32;
        let parts = self.peaks[..end].chunks(end.div_ceil(3)).map(mean);
        let low = parts.fold(1f32, f32::min);
        let short = (1. / share.max(1.)) as f32;
        (0.5 * mean(&self.peaks[..end]) + 0.5 * low) * short
    }
}
/// The notes that share a sound, as the group each belongs to.
fn groups(riff: &Riff, change: usize) -> Vec<usize> {
    let mut out: Vec<usize> = vec![];
    for (i, n) in riff.notes.iter().enumerate() {
        let new = match change {
            _ if i == 0 => false,
            1 | 3 => true,
            2 => (n.at + 1e-6).floor() > (riff.notes[i - 1].at + 1e-6).floor(),
            4 => ((n.at + 1e-6) / 4.).floor() > ((riff.notes[i - 1].at + 1e-6) / 4.).floor(),
            _ => {
                let last = &riff.notes[i - 1];
                let open = |n: &Note| n.lean && n.long > 0.3;
                // A run that crosses into a new bar changes there too.
                let bar = |n: &Note| ((n.at + 1e-6) / 4.).floor();
                n.at - last.at - last.long > 0.2 || open(n) || open(last) || bar(n) > bar(last)
            }
        };
        out.push(out.last().map_or(0, |g| g + usize::from(new)));
    }
    out
}
/// Choose a sound for every note. Long notes get sounds that last, neighbours differ, and no
/// two bars open alike while there are sounds to choose from.
pub(super) fn deal(riff: &mut Riff, pool: &[Voice], change: usize, bpm: f64, dice: &mut Dice) {
    if pool.is_empty() {
        return;
    }
    let groups = groups(riff, change);
    let count = groups.last().map_or(0, |g| g + 1);
    // A riff that uses every sound once has no identity, so later groups return to earlier ones.
    let most = match change {
        1 => 10,
        3 => 12,
        _ => 7,
    };
    let mut chosen: Vec<usize> = vec![];
    let mut openers: Vec<usize> = vec![];
    let mut pair: [Option<usize>; 2] = [None; 2];
    let mut bar = -1.;
    for g in 0..count {
        let own = || riff.notes.iter().zip(&groups).filter(|v| *v.1 == g);
        let first = own().next().unwrap().0;
        let now = ((first.at + 1e-6) / 4.).floor();
        let opens = now > bar;
        if opens {
            (bar, pair) = (now, [None; 2]);
        }
        if change == 3
            && let Some(k) = pair[g % 2]
        {
            chosen.push(k);
            continue;
        }
        let need = own().map(|v| v.0.long).fold(0., f64::max) * 60. / bpm.max(20.);
        let mut used = chosen.clone();
        used.sort_unstable();
        used.dedup();
        let last = chosen.last().copied();
        let score = |k: usize, luck: f32| {
            let mut v = pool[k].fills(need) + luck * 0.55;
            v -= 9. * f32::from(last == Some(k));
            v -= 3. * f32::from(opens && openers.contains(&k));
            v -= 0.22 * f32::from(last.is_some_and(|l| pool[l].family == pool[k].family));
            v + match used.contains(&k) {
                true => 0.25,
                false if used.len() >= most => -2.,
                false => 0.,
            }
        };
        let list: Vec<_> = (0..pool.len()).map(|k| score(k, dice.part())).collect();
        let best = (0..pool.len()).max_by(|a, b| list[*a].total_cmp(&list[*b]));
        let k = best.unwrap_or(0);
        pair[g % 2] = Some(k);
        if opens {
            openers.push(k);
        }
        chosen.push(k);
    }
    for (n, g) in riff.notes.iter_mut().zip(groups) {
        n.stone = pool[chosen[g]].stone;
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn pool() -> Vec<Voice> {
        let voice = |i: usize| Voice {
            stone: i,
            family: i / 5,
            seconds: 1.7,
            // Every other sound dies away early.
            peaks: std::array::from_fn(|k| if i % 2 == 1 && k > 12 { 0.02 } else { 0.8 }),
        };
        (0..30).map(voice).collect()
    }
    #[test]
    fn every_style_writes_whole_bars_that_never_overlap() {
        for (style, kit) in STYLES.iter().enumerate() {
            for bar in kit.bars {
                let whole = if style == TRIPLETS { 12 } else { 16 };
                assert!(style == SHIFTED || bar.len() == whole, "{bar}");
            }
            for seed in 0..200 {
                let mut dice = Dice(seed);
                let mut r = write(style, &Limits::default(), &mut dice);
                if seed % 2 == 0 {
                    r = vary(&r, &Limits::default(), &mut dice);
                }
                assert!(!r.notes.is_empty() && r.beats % 4. == 0.);
                assert!(r.notes.iter().all(|n| (0..=12).contains(&n.step)));
                for v in r.notes.windows(2) {
                    assert!(v[0].at + v[0].long <= v[1].at + 1e-6, "{style} {seed}");
                }
                let last = r.notes.last().unwrap();
                assert!(last.at + last.long <= r.beats + 1e-6);
                assert!(r.notes.len() <= 512);
            }
        }
    }
    #[test]
    fn limits_shape_a_riff() {
        let ask = |busy, space, bars, reach| Limits {
            busy: Some(busy),
            space: Some(space),
            bars: Some(bars),
            reach: Some(reach),
            ..Default::default()
        };
        for style in 0..STYLES.len() {
            for seed in 0..20 {
                let few = write(style, &ask(0.8, 0.45, 4, 5), &mut Dice(seed));
                let many = write(style, &ask(3., 0., 4, 0), &mut Dice(seed));
                assert_eq!((few.beats, many.beats), (16., 16.));
                assert!(few.notes.len() * 2 < many.notes.len(), "{style} {seed}");
                assert!(few.notes.iter().all(|n| n.step <= 5));
                assert!(many.notes.iter().all(|n| n.step == 0));
            }
        }
    }
    #[test]
    fn sounds_suit_their_notes_and_bars_open_differently() {
        let pool = pool();
        for seed in 0..60 {
            let mut dice = Dice(seed);
            let mut long = write(LONG, &Limits::default(), &mut dice);
            deal(&mut long, &pool, 0, 140., &mut dice);
            assert!(long.notes.iter().all(|n| n.long < 1. || n.stone % 2 == 0));
            for change in 0..CHANGES.len() {
                let mut r = write(seed as usize % 9, &Limits::default(), &mut dice);
                deal(&mut r, &pool, change, 140., &mut dice);
                let mut first = vec![];
                let mut bar = -1.;
                for n in &r.notes {
                    if (n.at / 4.).floor() > bar {
                        bar = (n.at / 4.).floor();
                        first.push(n.stone);
                    }
                }
                let count = first.len();
                first.sort_unstable();
                first.dedup();
                assert!(
                    first.len() * 2 > count,
                    "{change} {seed}: {first:?} of {count}"
                );
                if change == 1 {
                    assert!(r.notes.windows(2).all(|v| v[0].stone != v[1].stone));
                }
            }
        }
    }
    #[test]
    fn a_held_part_stays() {
        let mut dice = Dice(5);
        let was = write(0, &Limits::default(), &mut dice);
        let mut other = was.clone();
        resing(&mut other, &Limits::default(), &mut dice);
        let rhythm = |r: &Riff| r.notes.iter().map(|n| (n.at, n.long)).collect::<Vec<_>>();
        assert_eq!(rhythm(&was), rhythm(&other));
        let mut tune = write(3, &Limits::default(), &mut dice);
        keep_tune(&mut tune, &was);
        assert_eq!(tune.notes[0].step, was.notes[0].step);
        assert_eq!(renamed("Iron Maw"), "Iron Maw II");
        assert_eq!(renamed("Iron Maw II"), "Iron Maw III");
    }
}
