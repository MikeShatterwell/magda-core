// SPDX-License-Identifier: GPL-3.0-or-later
use super::stones_tests::{COUNT, monolith, params, project, recording, settle};
use super::tests::{center, check_frame, click};
use super::*;
use std::time::Duration;

/// A clip of eight notes on the instrument's track, one on each beat.
fn with_clip(data: V, velocities: &[i64]) -> V {
    let note = |(i, v): (usize, &i64)| json!({"id":i+1,"type":"note","note":41+(i%3)*2,"velocity":v,"beat":i,"lengthBeats":0.75});
    let events: Vec<_> = velocities.iter().enumerate().map(note).collect();
    let mut model = project(data);
    let clips = model["clips"].as_array_mut().unwrap();
    clips.push(json!({"id":90,"trackId":0,"type":"midi","view":"arrangement","name":"Drop riff","startBeat":64.0,"lengthBeats":8.0,"midiEvents":events,"notes":[]}));
    model
}
fn page(data: V, velocities: &[i64], w: i32, h: i32) -> Workspace {
    let mut a = Workspace::new();
    a.event(with_clip(data, velocities));
    a.event(json!({"kind":"size","width":w,"height":h}));
    a.action("open0");
    a.event(params());
    a.clip = 90;
    a.score.near = None;
    click(&mut a, "scoreOpen");
    a.clip = 90;
    a.event(json!({"kind":"refresh"}));
    a
}
/// The middle of a note in the roll, found the way a pointer finds it.
fn spot(a: &mut Workspace, k: i64) -> (i32, i32) {
    let (l, t, w, h) = a.area("clipRoll").unwrap();
    for y in (t + 1..t + h).step_by(3) {
        let x = l + ((k - 1) as f64 + 0.35) as i32 * w / 8 + w / 24;
        a.event(json!({"kind":"move","x":x,"y":y}));
        if a.score.near == Some(k) {
            return (x, y);
        }
    }
    panic!("note {k} is not in the roll");
}
fn press(a: &mut Workspace, (x, y): (i32, i32), to: (i32, i32)) -> V {
    a.event(json!({"kind":"down","x":x,"y":y,"count":1}));
    if to != (x, y) {
        a.event(json!({"kind":"drag","x":to.0,"y":to.1}));
    }
    a.event(json!({"kind":"up","x":to.0,"y":to.1}))
}
fn velocity(v: &V, i: usize) -> i64 {
    id(&v["args"]["events"][i]["velocity"])
}

#[test]
fn the_wheel_takes_a_note_from_sound_to_sound() {
    let wav = recording("score");
    let mut a = page(monolith(&wav), &[3, 9, 9, 14, 20, 3, 9, 14], 1280, 760);
    settle(&mut a);
    a.event(json!({"kind":"tick","transport":{"positionBeats":1.0}}));
    let (x, y) = spot(&mut a, 2);
    check_frame(&mut a, "MonolithClip");
    for _ in 0..3 {
        let quiet = a.event(json!({"kind":"wheel","x":x,"y":y,"dy":0.2}));
        assert!(quiet["op"].is_null());
    }
    // The new sound is heard at the note's own key before anything is written.
    assert_eq!(a.score_key_heard(), Some(43));
    assert_eq!(a.stones.pick, 11);
    std::thread::sleep(Duration::from_millis(300));
    let edit = a.event(json!({"kind":"tick","transport":{"positionBeats":1.0}}));
    assert_eq!(edit["op"], "clips.updateMidiEvents");
    assert_eq!(edit["args"]["clipId"], 90);
    assert_eq!(rows(&edit["args"]["events"]).len(), 1);
    assert_eq!(velocity(&edit, 0), 12);
    std::fs::remove_file(wav).unwrap();
}
#[test]
fn notes_move_and_take_the_pressed_stone() {
    let mut a = page(
        monolith("missing.wav"),
        &[3, 9, 9, 14, 20, 3, 9, 14],
        1280,
        760,
    );
    let at = spot(&mut a, 2);
    let wide = a.area("clipRoll").unwrap().2;
    let moved = press(&mut a, at, (at.0 + wide / 16, at.1));
    assert_eq!(moved["args"]["events"][0]["beat"], 1.5);
    assert_eq!(moved["args"]["events"][0]["note"], 43);
    a.score_reset();
    a.event(json!({"kind":"refresh"}));
    assert_eq!(a.notes.selected.len(), 1);
    let (l, t, w, _) = a.area("stoneWall").unwrap();
    let (from, pitch) = forge::plot(w, COUNT, 16);
    let stone = (l + (from + pitch / 2.) as i32, t + 30);
    let given = press(&mut a, stone, stone);
    assert_eq!(given["op"], "clips.updateMidiEvents");
    assert_eq!(velocity(&given, 0), 17);
    a.score_reset();
    a.event(json!({"kind":"refresh"}));
    // Every note at once, then only the first by a drag in the lane.
    a.event(json!({"kind":"key","key":"a","ctrl":true}));
    let all = press(&mut a, stone, stone);
    assert_eq!(rows(&all["args"]["events"]).len(), 8);
    a.score_reset();
    a.event(json!({"kind":"key","key":"escape"}));
    assert!(a.notes.selected.is_empty() && a.score.open);
    let (l, t, _, h) = a.area("clipLane").unwrap();
    let low = press(&mut a, (l + 2, t + 40), (l + 2, t + h - 2));
    assert_eq!(rows(&low["args"]["events"]).len(), 1);
    assert_eq!(low["args"]["events"][0]["id"], 1);
    assert!(velocity(&low, 0) < 6);
}
#[test]
fn notes_are_added_removed_and_dealt_other_sounds() {
    let mut a = page(
        monolith("missing.wav"),
        &[3, 9, 9, 14, 20, 3, 9, 14],
        1000,
        640,
    );
    let at = spot(&mut a, 3);
    let gone = a.event(json!({"kind":"down","x":at.0,"y":at.1,"right":true}));
    assert_eq!(gone["op"], "clips.deleteMidiEvents");
    assert_eq!(gone["args"]["eventIds"], json!([3]));
    let (l, t, w, _) = a.area("clipRoll").unwrap();
    let free = (l + w * 15 / 16 + 14, t + 3);
    a.event(json!({"kind":"down","x":free.0,"y":free.1,"count":2}));
    let new = a.event(json!({"kind":"up","x":free.0,"y":free.1}));
    assert_eq!(new["op"], "clips.addMidiEvents");
    assert_eq!(new["args"]["events"][0]["beat"], 7.5);
    let deal = click(&mut a, "scoreDeal");
    let list = rows(&deal["args"]["events"]);
    assert_eq!(list.len(), 8);
    // Notes that shared a sound still do, and none keeps the one it had.
    assert_eq!(velocity(&deal, 1), velocity(&deal, 6));
    assert!(
        [3, 9, 9, 14]
            .iter()
            .enumerate()
            .all(|(i, v)| velocity(&deal, i) != *v)
    );
    a.score_reset();
    let kin = click(&mut a, "scoreKin");
    // The first family of the recording is its first eight sounds.
    assert!((1..=8).contains(&velocity(&kin, 0)));
}
#[test]
fn a_clip_elsewhere_is_never_edited_here() {
    let mut a = page(monolith("missing.wav"), &[3, 9], 820, 520);
    check_frame(&mut a, "SmallMonolithClip");
    a.clip = 13;
    a.rebuild = true;
    a.event(json!({"kind":"refresh"}));
    assert!(a.area("clipRoll").is_none());
    let find = click(&mut a, "scoreFind");
    assert_eq!(find["op"], "selection.set");
    center(&a, "scoreOpen");
}

/// A library of two recordings on disk, the first of them the instrument's.
fn library(name: &str) -> (Vec<String>, V) {
    let wavs: Vec<_> = (0..2).map(|i| recording(&format!("{name}{i}"))).collect();
    let mut list = vec![];
    for (i, wav) in wavs.iter().enumerate() {
        let own = monolith(wav);
        let family = |k: usize| if i == 0 { "" } else { ["saw ", "lead "][k % 2] };
        let slices: Vec<_> = rows(&own["slices"])
            .iter()
            .enumerate()
            .map(|(k, v)| {
                let title = if i == 0 {
                    s(&v[0]).to_string()
                } else {
                    format!("{}New {k}", family(k))
                };
                json!({"name":title,"start":v[1],"end":v[2]})
            })
            .collect();
        std::fs::write(
            wav.replace(".wav", ".json"),
            json!({"slices":slices}).to_string(),
        )
        .unwrap();
        list.push(json!([wav, format!("Take {i}"), COUNT, 1.2, false, 1]));
    }
    let data = json!({"kind":"monolith","wav":wavs[0],"sounds":[],"library":list});
    (wavs, data)
}
/// Type into the search of the Combine page.
fn find(a: &mut Workspace, text: &str) {
    click(a, "blendFind");
    for c in text.chars() {
        let c = c.to_string();
        a.event(json!({"kind":"key","key":c,"text":c}));
    }
    a.event(json!({"kind":"key","key":"return"}));
}
#[test]
fn sounds_are_found_by_name_type_tone_and_likeness() {
    let (wavs, data) = library("find");
    let mut a = page(monolith(&wavs[0]), &[3], 1280, 760);
    click(&mut a, "blendOpen");
    a.event(data);
    settle(&mut a);
    for _ in 0..300 {
        a.event(json!({"kind":"tick","transport":{"positionBeats":1.0},"stone":-1.}));
        std::thread::sleep(Duration::from_millis(2));
    }
    // Any of several searches, each with all of its words.
    find(&mut a, "gro test, new 7");
    let found = a.shop.blend.found();
    assert_eq!(found.len(), COUNT / 3 + 1);
    assert!(found.contains(&"lead New 7".into()));
    click(&mut a, "blendClear");
    find(&mut a, "dark growl held");
    let found = a.shop.blend.found();
    assert!(!found.is_empty() && found.iter().all(|v| v.starts_with("growl")));
    // Space is typed, and a press elsewhere gives the keys back.
    click(&mut a, "blendClear");
    click(&mut a, "blendFind");
    click(&mut a, "blendKind6");
    a.event(json!({"kind":"key","key":"x","text":"x"}));
    let found = a.shop.blend.found();
    assert!(found.len() == COUNT / 3 && found.iter().all(|v| v.starts_with("metal")));
    // The tones rise, so the last of them is not dark.
    click(&mut a, "blendClear");
    click(&mut a, "blendTone0");
    let dark = a.shop.blend.found();
    assert!(!dark.is_empty() && dark.iter().all(|v| !v.contains("23")));
    assert!(dark.contains(&"growl Test 0".into()));
    click(&mut a, "blendClear");
    // Both recordings hold the same tones, so each sound's twin comes right after it.
    let hear = click(&mut a, "blendWave1");
    assert_eq!(hear["args"]["mode"], "hear");
    assert_eq!(hear["args"]["wav"], wavs[0]);
    click(&mut a, "blendLike");
    assert_eq!(a.shop.blend.found()[..2], ["growl Test 1", "lead New 1"]);
    let next = a.event(json!({"kind":"key","key":"down"}));
    assert_eq!(next["args"]["wav"], wavs[1]);
    for wav in wavs {
        std::fs::remove_file(wav.replace(".wav", ".json")).unwrap();
        std::fs::remove_file(wav).unwrap();
    }
}
#[test]
fn a_found_sound_takes_the_place_of_a_stone_when_the_monolith_is_full() {
    let (wavs, library) = library("full");
    let mut data = monolith(&wavs[0]);
    let slice = |i: usize| {
        json!([
            format!("growl Old {i}"),
            i as f64 * 0.009,
            i as f64 * 0.009 + 0.009,
            0
        ])
    };
    data["slices"] = (0..127).map(slice).collect();
    data["zones"] = json!([[0, 41, 1, 127, 0.0, 127. * 0.009]]);
    let mut a = page(data, &[41], 1280, 760);
    click(&mut a, "blendOpen");
    a.event(library);
    find(&mut a, "saw");
    a.stones.pick = 40;
    let swap = click(&mut a, "blendIn0");
    let sounds = rows(&swap["args"]["sounds"]);
    assert_eq!((sounds.len(), &sounds[40][1]), (127, &json!(wavs[1])));
    // The note that played the old stone plays the new one.
    assert_eq!(id(&swap["args"]["velocities"][41]), 41);
    // Dropping it on a stone takes that one's place.
    let at = center(&a, "blendWave0");
    let (l, t, w, h) = a.area("stoneWall").unwrap();
    let (left, pitch) = forge::plot(w, 127, 90);
    let to = (l + (left + pitch / 2.) as i32, t + h / 2);
    let drop = press(&mut a, at, to);
    let sounds = rows(&drop["args"]["sounds"]);
    assert_eq!((sounds.len(), &sounds[90][1]), (127, &json!(wavs[1])));
    for wav in wavs {
        std::fs::remove_file(wav.replace(".wav", ".json")).unwrap();
        std::fs::remove_file(wav).unwrap();
    }
}
#[test]
fn parts_of_two_monoliths_are_dealt_into_one() {
    let (wavs, data) = library("blend");
    let velocities = [3, 9, 9, 14, 20, 3, 9, 14];
    let mut a = page(monolith(&wavs[0]), &velocities, 1280, 760);
    let ask = click(&mut a, "blendOpen");
    assert_eq!(ask["op"], "workspace.monolith");
    a.event(data);
    // It starts with every sound there is.
    assert_eq!(a.shop.blend.found().len(), COUNT * 2);
    check_frame(&mut a, "MonolithCombine");
    click(&mut a, "blendFrom0");
    click(&mut a, "blendFresh");
    assert!(a.shop.blend.found().is_empty());
    assert!(click(&mut a, "blendShuffle")["op"].is_null());
    click(&mut a, "blendClear");
    // The other recording's leads, on top of the sounds in the clip.
    find(&mut a, "lead");
    assert_eq!(a.shop.blend.found().len(), COUNT / 2);
    let deal = click(&mut a, "blendShuffle");
    assert_eq!(deal["op"], "workspace.stones");
    let sounds = rows(&deal["args"]["sounds"]);
    assert_eq!(sounds.len(), 4 + COUNT / 2);
    assert_eq!(sounds.iter().filter(|v| v[1] == wavs[1]).count(), COUNT / 2);
    // The four sounds in the clip stay, and their notes follow them.
    let own = monolith(&wavs[0]);
    for v in [3, 9, 14, 20] {
        let to = id(&deal["args"]["velocities"][v]);
        let now = sounds
            .iter()
            .find(|s| (id(&s[4])..=id(&s[5])).contains(&to));
        let now = now.unwrap();
        assert_eq!(
            (&now[1], &now[2]),
            (&own["wavs"][0][0], &own["slices"][v - 1][1])
        );
    }
    // Without them the clip's velocities stay, so it plays whatever was dealt.
    click(&mut a, "blendSong");
    let deal = click(&mut a, "blendShuffle");
    let same = rows(&deal["args"]["velocities"]).iter().enumerate();
    assert!(same.into_iter().all(|(i, v)| id(v) == i as i64));
    let add = click(&mut a, "blendAll");
    assert_eq!(rows(&add["args"]["sounds"]).len(), COUNT + COUNT / 2);
    let swap = click(&mut a, "blendSwap");
    let new = rows(&swap["args"]["sounds"]).iter();
    assert_eq!(new.filter(|v| v[0] == -1).count(), COUNT.div_ceil(4));
    click(&mut a, "shopOpen");
    assert!(a.shop.open && !a.shop.blend.open);
    assert_eq!(click(&mut a, "stonePage")["args"]["mode"], "leave");
    for wav in wavs {
        std::fs::remove_file(wav.replace(".wav", ".json")).unwrap();
        std::fs::remove_file(wav).unwrap();
    }
}
/// Draw these pages with real recordings: MAGDA_MONOLITH names one, without an extension.
#[test]
fn real_clip_and_parts_can_be_looked_at() {
    let Ok(path) = std::env::var("MAGDA_MONOLITH") else {
        return;
    };
    let text = std::fs::read_to_string(format!("{path}.json")).unwrap();
    let map: V = serde_json::from_str(&text).unwrap();
    let slice = |v: &V| json!([v["name"], v["start"], v["end"], 0]);
    let slices: Vec<_> = rows(&map["slices"]).iter().map(slice).collect();
    let data = json!({"wavs":[[map["wav"],1,map["name"]]],"scan":1.0,"slices":slices,
        "zones":[[0,map["rootNote"],1,127,0.0,map["seconds"]]]});
    let folder = std::path::Path::new(&path).parent().unwrap();
    let mut library = vec![];
    for file in std::fs::read_dir(folder).unwrap().flatten() {
        let file = file.path();
        if file.extension().is_some_and(|v| v == "json") {
            let own: V = serde_json::from_str(&std::fs::read_to_string(&file).unwrap()).unwrap();
            let name = file.file_stem().unwrap().to_string_lossy();
            let title = own["name"].as_str().unwrap_or(&name);
            let count = rows(&own["slices"]).len();
            let wav = file
                .with_extension("wav")
                .to_string_lossy()
                .replace('/', "\\");
            library.push(json!([wav, title, count, 1.0, false, 1]));
        }
    }
    for (w, h, name) in [
        (1280, 760, "Real"),
        (1900, 1000, "Wide"),
        (820, 520, "Middle"),
        (640, 410, "Small"),
    ] {
        let mut a = page(data.clone(), &[1, 1, 68, 90, 14, 14, 105, 118], w, h);
        settle(&mut a);
        if name != "Small" {
            let at = spot(&mut a, 3);
            press(&mut a, at, at);
        }
        a.event(json!({"kind":"tick","transport":{"positionBeats":68.4},"stone":-1.}));
        check_frame(&mut a, &format!("{name}Clip"));
        click(&mut a, "blendOpen");
        a.event(json!({"kind":"monolith","wav":map["wav"],"sounds":[],"library":library}));
        for _ in 0..400 {
            a.event(json!({"kind":"tick","transport":{"positionBeats":1.0},"stone":-1.}));
            std::thread::sleep(Duration::from_millis(10));
        }
        let begun = std::time::Instant::now();
        for _ in 0..10 {
            a.rebuild = true;
            a.event(json!({"kind":"refresh"}));
        }
        println!("{name} drawn in {:?}", begun.elapsed() / 10);
        check_frame(&mut a, &format!("{name}Combine"));
        click(&mut a, "blendKind0");
        click(&mut a, "blendKind6");
        if a.area("blendTone0").is_some() {
            click(&mut a, "blendTone0");
        }
        click(&mut a, "blendWave1");
        click(&mut a, "blendLike");
        check_frame(&mut a, &format!("{name}Found"));
        click(&mut a, "stonePage");
        let (l, t, w, h) = a.area("stoneWall").unwrap();
        a.event(json!({"kind":"move","x":l+w*2/5,"y":t+h/2}));
        let tag = a.area("stoneTag").unwrap();
        assert!(tag.2 > 60 && tag.1 < t);
        check_frame(&mut a, &format!("{name}Hover"));
    }
}

fn accents(v: &V) -> Vec<i64> {
    let list = rows(&v["args"]["events"]).iter();
    list.map(|e| e["accent"].as_i64().unwrap_or(0)).collect()
}
#[test]
fn accents_are_drawn_turned_and_laid_on_the_beat() {
    let wav = recording("accent");
    let mut a = page(monolith(&wav), &[3, 9, 9, 14, 20, 3, 9, 14], 1280, 760);
    settle(&mut a);
    // Alt and the wheel leave the sound alone and write one edit.
    let (x, y) = spot(&mut a, 2);
    for _ in 0..3 {
        a.event(json!({"kind":"wheel","x":x,"y":y,"dy":0.2,"alt":true}));
    }
    std::thread::sleep(Duration::from_millis(300));
    let edit = a.event(json!({"kind":"tick","transport":{"positionBeats":1.0}}));
    assert_eq!(edit["op"], "clips.updateMidiEvents");
    assert_eq!((accents(&edit), velocity(&edit, 0)), (vec![12], 9));
    a.notes.turn = None;

    click(&mut a, "scoreAccents");
    let (l, t, _, h) = a.area("clipLane").unwrap();
    let soft = press(&mut a, (l + 2, t + 40), (l + 2, t + h - 2));
    assert!(accents(&soft)[0] <= -60 && velocity(&soft, 0) == 3);
    a.score_reset();
    let hard = press(&mut a, (l + 2, t + 60), (l + 2, t + 18));
    assert!(accents(&hard)[0] >= 60);
    a.score_reset();
    a.event(json!({"kind":"key","key":"escape"}));

    let light = accents(&click(&mut a, "scoreFeel"));
    assert_eq!(light.len(), 8);
    assert!(light[0] > light[1] && light[1] > 0);
    // Once the project shows them, the next press leans further.
    for (i, v) in light.iter().enumerate() {
        let clips = a.model["clips"].as_array_mut().unwrap();
        let clip = clips.iter_mut().find(|c| c["id"] == 90).unwrap();
        clip["midiEvents"][i]["accent"] = json!(v);
    }
    a.score_reset();
    a.event(json!({"kind":"refresh"}));
    check_frame(&mut a, "MonolithAccents");
    let strong = accents(&click(&mut a, "scoreFeel"));
    assert!(strong[0] > light[0]);
    std::fs::remove_file(wav).unwrap();
}
