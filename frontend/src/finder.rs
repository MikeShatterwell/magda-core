// SPDX-License-Identifier: GPL-3.0-or-later
//! Reads sample folders off MAGDA's event and audio threads, and searches them by name.
use std::{
    collections::HashSet,
    fs,
    sync::{
        Arc,
        mpsc::{self, Receiver, Sender},
    },
    thread,
};

/// What a file name or its folders say a sound is. Short words must stand alone.
pub(super) const KINDS: [(&str, &[&str]); 14] = [
    ("Kick", &["kick", "bd"]),
    ("Snare", &["snare", "snr", "sd", "rimshot", "rim"]),
    ("Clap", &["clap", "clp", "snap"]),
    ("Hat", &["hat", "hihat", "hh"]),
    (
        "Cymbal",
        &["cymbal", "crash", "ride", "splash", "china", "cym"],
    ),
    ("Tom", &["tom", "taiko"]),
    (
        "Perc",
        &[
            "perc",
            "conga",
            "bongo",
            "shaker",
            "tambourine",
            "tamb",
            "cowbell",
            "woodblock",
        ],
    ),
    ("Bass", &["bass", "sub", "reese", "808", "growl", "wobble"]),
    (
        "Synth",
        &["synth", "lead", "pad", "chord", "stab", "pluck", "arp"],
    ),
    ("Guitar", &["guitar", "gtr", "riff", "chug"]),
    (
        "Vocal",
        &["vocal", "vox", "voice", "acapella", "shout", "chant"],
    ),
    (
        "FX",
        &[
            "fx",
            "sfx",
            "riser",
            "impact",
            "sweep",
            "downlifter",
            "uplifter",
            "whoosh",
            "noise",
            "transition",
            "atmos",
            "ambience",
            "boom",
            "hit",
        ],
    ),
    ("Loop", &["loop"]),
    ("One-shot", &[]),
];
const LOOP: usize = 12;
const SHOT: usize = 13;
/// Kinds that are single hits unless the name says loop.
const HITS: u16 = 0b1111111;
/// A disk root added as a place should not fill memory.
const MOST: usize = 400_000;

#[derive(Debug)]
pub(super) struct Hit {
    pub path: String,
    /// The place's own name and everything under it, in lower case.
    low: String,
    name: usize,
    kinds: u16,
}
impl Hit {
    fn new(path: String, root: usize) -> Self {
        let low = key(path.get(root..).unwrap_or(&path));
        let name = low.rfind('/').map_or(0, |i| i + 1);
        let kinds = kinds(&low[..name], &low[name..]);
        Self {
            path,
            low,
            name,
            kinds,
        }
    }
}
/// One spelling for a path, however it was written.
pub(super) fn key(path: &str) -> String {
    path.replace('\\', "/").to_lowercase()
}
pub(super) fn audio(name: &str) -> bool {
    let end = name.rsplit_once('.').map_or("", |v| v.1);
    !name.starts_with("._")
        && ["wav", "aif", "aiff", "flac", "ogg", "mp3"]
            .iter()
            .any(|v| end.eq_ignore_ascii_case(v))
}
/// Runs of letters and runs of digits.
fn words(text: &str) -> impl Iterator<Item = &str> {
    text.split(|c: char| !c.is_alphanumeric())
        .flat_map(|part| {
            let cut = part
                .char_indices()
                .zip(part.chars().skip(1))
                .find(|((_, a), b)| a.is_ascii_digit() != b.is_ascii_digit())
                .map_or(part.len(), |((i, a), _)| i + a.len_utf8());
            [&part[..cut], &part[cut..]]
        })
        .filter(|w| !w.is_empty())
}
fn kinds(folder: &str, name: &str) -> u16 {
    let read = |text: &str| {
        let list: Vec<&str> = words(text).collect();
        KINDS.iter().enumerate().fold(0u16, |all, (i, (_, names))| {
            let said = names.iter().any(|n| {
                n.len() > 4 && text.contains(n)
                    || list
                        .iter()
                        .any(|w| w == n || w.strip_suffix('s').is_some_and(|w| w == *n))
                    || matches!(*n, "kick" | "clap" | "perc" | "loop") && text.contains(n)
            });
            all | u16::from(said) << i
        })
    };
    let own = read(name);
    let near = read(folder);
    let looped = (own | near) & 1 << LOOP;
    let mut found = own & !(1 << LOOP);
    if found == 0 {
        found = near & !(1 << LOOP);
    }
    let shot = looped == 0
        && (found & HITS != 0
            || ["one shot", "one-shot", "oneshot", "one_shot"]
                .iter()
                .any(|w| folder.contains(w) || name.contains(w)));
    found | looped | u16::from(shot) << SHOT
}
/// The tempo a file name states.
pub(super) fn tempo(name: &str) -> Option<f64> {
    let low = name.to_lowercase();
    let list: Vec<&str> = words(&low).collect();
    let value = |w: &str| w.parse::<f64>().ok().filter(|v| (60.0..=220.0).contains(v));
    let by_unit = list.iter().enumerate().find_map(|(i, w)| {
        (*w == "bpm").then(|| {
            i.checked_sub(1)
                .and_then(|k| value(list[k]))
                .or_else(|| list.get(i + 1).and_then(|w| value(w)))
        })?
    });
    by_unit.or_else(|| {
        let mut bare = list
            .iter()
            .filter(|w| w.len() >= 2)
            .filter_map(|w| value(w));
        bare.next().filter(|_| bare.next().is_none())
    })
}
/// The whole beats a loop lasts at the tempo in its name, when its length agrees.
pub(super) fn loop_beats(name: &str, seconds: f64) -> Option<(f64, f64)> {
    let bpm = tempo(name)?;
    let beats = seconds * bpm / 60.;
    let whole = beats.round();
    (whole >= 4. && whole % 2. == 0. && (beats - whole).abs() < 0.06).then_some((bpm, whole))
}

/// Folders and audio files directly inside, each sorted by name.
pub(super) fn list(path: &str) -> (Vec<String>, Vec<String>) {
    let (mut dirs, mut files) = (vec![], vec![]);
    for entry in fs::read_dir(path).into_iter().flatten().flatten() {
        let name = entry.file_name().to_string_lossy().into_owned();
        let Ok(kind) = entry.file_type() else {
            continue;
        };
        if name.starts_with(['.', '$']) || kind.is_symlink() {
            continue;
        }
        let full = entry.path().to_string_lossy().into_owned();
        if kind.is_dir() {
            dirs.push(full);
        } else if audio(&name) {
            files.push(full);
        }
    }
    dirs.sort_by_cached_key(|v| v.to_lowercase());
    files.sort_by_cached_key(|v| v.to_lowercase());
    (dirs, files)
}
/// Every audio file under the places. `told` hears the count and can stop it with false.
pub(super) fn crawl(places: &[String], told: &mut dyn FnMut(usize) -> bool) -> Option<Vec<Hit>> {
    let mut found = vec![];
    let mut seen = HashSet::new();
    for place in places {
        let root = place.trim_end_matches(['/', '\\']);
        let root = root.rfind(['/', '\\']).map_or(0, |i| i + 1);
        let mut todo = vec![place.clone()];
        while let Some(dir) = todo.pop() {
            if !seen.insert(key(&dir)) || found.len() > MOST {
                continue;
            }
            let (dirs, files) = list(&dir);
            todo.extend(dirs.into_iter().rev());
            found.extend(files.into_iter().map(|path| Hit::new(path, root)));
            if !told(found.len()) {
                return None;
            }
        }
    }
    Some(found)
}
/// The hits for some words and a kind, best first. Words in the name beat words in a folder.
pub(super) fn search(all: &[Hit], query: &str, kind: Option<usize>) -> Vec<usize> {
    let query = key(query);
    let wanted: Vec<&str> = query.split_whitespace().collect();
    let mut found: Vec<(usize, usize)> = all
        .iter()
        .enumerate()
        .filter(|(_, hit)| kind.is_none_or(|k| hit.kinds >> k & 1 == 1))
        .filter(|(_, hit)| wanted.iter().all(|w| hit.low.contains(w)))
        .map(|(i, hit)| {
            let name = &hit.low[hit.name..];
            (wanted.iter().filter(|w| !name.contains(*w)).count(), i)
        })
        .collect();
    found.sort_by(|a, b| {
        let name = |i: usize| &all[i].low[all[i].name..];
        a.0.cmp(&b.0).then_with(|| name(a.1).cmp(name(b.1)))
    });
    found.into_iter().map(|v| v.1).collect()
}

enum Ask {
    Crawl(Vec<String>),
    List(String),
}
pub(super) enum Told {
    Count(usize),
    Found(Arc<Vec<Hit>>),
    Listed(String, Vec<String>, Vec<String>),
}
/// Two workers, so opening a folder never waits for a crawl.
pub(super) struct Finder {
    crawls: Sender<Ask>,
    lists: Sender<Ask>,
    told: Receiver<Told>,
}
impl Finder {
    pub fn start() -> Option<Self> {
        let (out, told) = mpsc::channel();
        let worker = |name: &str| {
            let (ask, asked) = mpsc::channel::<Ask>();
            let out = out.clone();
            thread::Builder::new()
                .name(name.into())
                .spawn(move || serve(&asked, &out))
                .ok()?;
            Some(ask)
        };
        Some(Self {
            crawls: worker("MAGDA sound index")?,
            lists: worker("MAGDA sound folders")?,
            told,
        })
    }
    pub fn crawl(&self, places: &[String]) {
        let _ = self.crawls.send(Ask::Crawl(places.to_vec()));
    }
    pub fn list(&self, path: &str) {
        let _ = self.lists.send(Ask::List(path.to_owned()));
    }
    pub fn heard(&self) -> Option<Told> {
        self.told.try_recv().ok()
    }
}
fn serve(asked: &Receiver<Ask>, out: &Sender<Told>) {
    let mut next = asked.recv().ok();
    while let Some(ask) = next.take() {
        match ask {
            Ask::List(path) => {
                let (dirs, files) = list(&path);
                if out.send(Told::Listed(path, dirs, files)).is_err() {
                    return;
                }
            }
            Ask::Crawl(places) => {
                let mut last = 0;
                let found = crawl(&places, &mut |count| {
                    if count >= last + 2000 {
                        last = count;
                        if out.send(Told::Count(count)).is_err() {
                            return false;
                        }
                    }
                    // A newer list of places makes this one pointless.
                    match asked.try_recv() {
                        Ok(newer) => {
                            next = Some(newer);
                            false
                        }
                        Err(e) => e == mpsc::TryRecvError::Empty,
                    }
                });
                if let Some(found) = found
                    && out.send(Told::Found(Arc::new(found))).is_err()
                {
                    return;
                }
            }
        }
        if next.is_none() {
            next = asked.recv().ok();
        }
    }
}

#[cfg(test)]
mod checks {
    use super::*;
    fn hit(path: &str) -> Hit {
        Hit::new(path.into(), 3)
    }
    fn is(path: &str, kind: &str) -> bool {
        let k = KINDS.iter().position(|v| v.0 == kind).unwrap();
        hit(path).kinds >> k & 1 == 1
    }
    #[test]
    fn names_and_folders_say_what_a_sound_is() {
        assert!(is("D:/Kit/BD_01.wav", "Kick"));
        assert!(is("D:/Kit/Kicks/01.wav", "Kick"));
        assert!(is("D:/Kit/Kicks/01.wav", "One-shot"));
        assert!(!is("D:/Kit/Kicks/Snare 3.wav", "Kick"));
        assert!(is("D:/Kit/Loops/Top 174.wav", "Loop"));
        assert!(!is("D:/Kit/Loops/Kick 174.wav", "One-shot"));
        assert!(!is("D:/Kit/Custom/That.wav", "Tom"));
        assert!(!is("D:/Kit/Custom/That.wav", "Hat"));
        assert!(is("D:/Kit/Hats2/a.wav", "Hat"));
    }
    #[test]
    fn a_name_match_comes_before_a_folder_match() {
        let all = [
            hit("D:/Dark Kicks/zap.wav"),
            hit("D:/Other/Kick dark.wav"),
            hit("D:/Other/Snare.wav"),
        ];
        assert_eq!(search(&all, "dark KICK", None), [1, 0]);
        assert_eq!(search(&all, "", Some(1)), [2]);
        assert!(search(&all, "nothing", None).is_empty());
    }
    #[test]
    fn a_loop_needs_a_tempo_and_a_length_that_agree() {
        assert_eq!(
            loop_beats("Break_174bpm_Am.wav", 16. * 60. / 174.),
            Some((174., 16.))
        );
        assert_eq!(loop_beats("Top 140.wav", 8. * 60. / 140.), Some((140., 8.)));
        assert_eq!(loop_beats("Break_174bpm.wav", 1.1), None);
        assert_eq!(loop_beats("Kick 03.wav", 2.), None);
        assert_eq!(tempo("DnB 170 BPM 01"), Some(170.));
    }
    #[test]
    fn a_crawl_finds_audio_once_and_skips_the_rest() {
        let root = std::env::temp_dir().join(format!("magda-finder-{}", std::process::id()));
        let _ = fs::remove_dir_all(&root);
        fs::create_dir_all(root.join("Kicks/Deep")).unwrap();
        for name in [
            "Kicks/a.wav",
            "Kicks/Deep/b.FLAC",
            "Kicks/notes.txt",
            "._c.wav",
        ] {
            fs::write(root.join(name), "").unwrap();
        }
        let place = root.to_string_lossy().into_owned();
        let inner = root.join("Kicks").to_string_lossy().into_owned();
        let found = crawl(&[place.clone(), inner], &mut |_| true).unwrap();
        assert_eq!(found.len(), 2);
        assert!(crawl(std::slice::from_ref(&place), &mut |_| false).is_none());
        let (dirs, files) = list(&place);
        assert_eq!((dirs.len(), files.len()), (1, 0));
        let finder = Finder::start().unwrap();
        finder.crawl(&[place]);
        let heard = loop {
            match finder.heard() {
                Some(Told::Found(all)) => break all.len(),
                _ => thread::sleep(std::time::Duration::from_millis(5)),
            }
        };
        assert_eq!(heard, 2);
        fs::remove_dir_all(&root).unwrap();
    }
}
