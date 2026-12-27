// SPDX-License-Identifier: GPL-3.0-or-later
//! What kind of sound a monolith holds: by its name, and by how it moves and how bright it is.
use monolith_scan::{BARS, Shape};

use super::*;

/// The kinds to look for, and the words that name each.
pub(super) const KINDS: [(&str, &str); 16] = [
    (
        "Growl",
        "growl fmgrowl growler bark barker chomp throaty troll frog snarl roar bubbly",
    ),
    ("Talk", "talk talking yoi yoink vowel vocal hiccups"),
    ("Wobble", "wobble wub riddim acid skrill"),
    ("Reese", "reese neuro"),
    ("Scream", "scream screech squeal whiny siren laser"),
    ("Stab", "stab fmstab hit slam rave donk"),
    ("Metal", "metal fused iron cyber mechanics shards anvil"),
    ("Digital", "digital glitch buzz resample fm spectral"),
    (
        "Chopped",
        "chop chopped stutter stop half reverse scratch scratchy gate speedup",
    ),
    (
        "Sweep",
        "sweep lowpass highpass bandpass comb notch phaser flanger shift disperse disperser overload",
    ),
    (
        "Synth",
        "saw future lead hoover pluck arp dark synth chord pad",
    ),
    ("Guitar", "chug riff power trem guitar"),
    (
        "Acoustic",
        "shamisen koto basskoto flute choir vox bow strings brass horn warhorn curse piano bell",
    ),
    ("Drum", "kick taiko drum snare tom clap hat cymbal"),
    ("Sub", "sub slide 808 lows"),
    ("Other", "fx"),
];
pub(super) const OTHER: usize = KINDS.len() - 1;
pub(super) const TONES: [&str; 3] = ["Dark", "Middle", "Bright"];
pub(super) const FORMS: [&str; 3] = ["Hit", "Held", "Pulsing"];

/// The kind its family names, or else the first word of its name that says one.
pub(super) fn kind(family: &str, title: &str) -> usize {
    let named = |word: &str| {
        let own = |k: &(&str, &str)| k.1.split(' ').any(|v| v == word);
        KINDS.iter().position(own)
    };
    // "flow-barks" says bark.
    let of = |word: &str| named(word).or_else(|| named(word.strip_suffix('s')?));
    let words = format!("{family} {title}").to_lowercase();
    let mut words = words.split(|c: char| !c.is_alphanumeric());
    words.find_map(of).unwrap_or(OTHER)
}
pub(super) fn tone(shape: &Shape) -> usize {
    match shape.bright {
        ..0.55 => 0,
        ..0.7 => 1,
        _ => 2,
    }
}
/// Its outline against its own loudest moment.
fn outline(shape: &Shape) -> [f32; BARS] {
    let top = shape.peaks.iter().fold(1e-4f32, |a, b| a.max(*b));
    shape.peaks.map(|v| v / top)
}
pub(super) fn form(shape: &Shape) -> usize {
    let line = outline(shape);
    // How often it falls away and comes back.
    let (mut down, mut beats) = (false, 0);
    for v in line {
        if v < 0.35 {
            down = true;
        } else if v > 0.6 && down {
            (down, beats) = (false, beats + 1);
        }
    }
    let tail = line[BARS * 2 / 5..].iter().sum::<f32>() / (BARS * 3 / 5) as f32;
    match beats {
        3.. => 2,
        _ if tail < 0.22 => 0,
        2 => 2,
        _ => 1,
    }
}
/// How unlike two sounds are in movement, loudness and brightness.
pub(super) fn apart(a: &Shape, b: &Shape) -> f32 {
    let (one, two) = (outline(a), outline(b));
    let moves = one.iter().zip(two).map(|(a, b)| (a - b).powi(2));
    let moves = (moves.sum::<f32>() / BARS as f32).sqrt();
    moves + (a.level - b.level).abs() * 0.5 + (a.bright - b.bright).abs() * 1.6
}

#[cfg(test)]
mod tests {
    use super::*;

    fn shape(line: impl Fn(usize) -> f32) -> Shape {
        Shape {
            peaks: std::array::from_fn(line),
            level: 0.5,
            bright: 0.5,
            tones: [[0.; monolith_scan::BANDS]; BARS],
        }
    }
    #[test]
    fn a_name_says_the_kind_and_the_family_comes_first() {
        let name = |family: &str, title: &str| KINDS[kind(family, title)].0;
        assert_eq!(name("fmgrowl", "Snap Brass turn saw room"), "Growl");
        assert_eq!(name("contrived", "Growl low"), "Growl");
        assert_eq!(name("shamisen", "Fall low F"), "Acoustic");
        assert_eq!(name("flow-barks", "Yoink low"), "Growl");
        assert_eq!(name("", "Slice 4"), "Other");
    }
    #[test]
    fn an_outline_says_the_form() {
        let of = |line: &dyn Fn(usize) -> f32| FORMS[form(&shape(line))];
        assert_eq!(of(&|i| (-(i as f32) / 9.).exp()), "Hit");
        assert_eq!(of(&|_| 0.3), "Held");
        assert_eq!(of(&|i| if i / 8 % 2 == 0 { 0.4 } else { 0. }), "Pulsing");
    }
}
