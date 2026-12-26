// SPDX-License-Identifier: GPL-3.0-or-later
use super::tests::{center, check_frame, click, example, gesture};
use super::*;
use std::time::Duration;

pub(super) const COUNT: usize = 24;
pub(super) const EACH: f64 = 0.05;
/// A short 16-bit recording of rising tones, one to a slice.
pub(super) fn recording(name: &str) -> String {
    let rate = 48000.;
    let mut data = vec![];
    for i in 0..COUNT {
        let hertz = 90. * 1.22f64.powi(i as i32);
        for k in 0..(EACH * rate) as usize {
            let t = k as f64 / rate;
            let v = (t * hertz * std::f64::consts::TAU).sin() * (1. - t / EACH);
            data.extend(((v * 30000.) as i16).to_le_bytes());
        }
    }
    let mut wav = b"RIFF\0\0\0\0WAVEfmt \x10\0\0\0\x01\0\x01\0".to_vec();
    wav.extend(48000u32.to_le_bytes());
    wav.extend(96000u32.to_le_bytes());
    wav.extend([2, 0, 16, 0]);
    wav.extend(b"data");
    wav.extend((data.len() as u32).to_le_bytes());
    wav.extend(data);
    let path = std::env::temp_dir().join(format!("magda-{}-{name}.wav", std::process::id()));
    std::fs::write(&path, wav).unwrap();
    path.to_string_lossy().into()
}
pub(super) fn monolith(wav: &str) -> V {
    let slices: Vec<_> = (0..COUNT)
        .map(|i| {
            let family = ["growl", "metal", "reese"][i * 3 / COUNT];
            let at = i as f64 * EACH;
            json!([format!("{:03}_{family} Test {i}", i + 1), at, at + EACH, 0])
        })
        .collect();
    let end = COUNT as f64 * EACH;
    json!({"wavs":[[wav,1,"Test"]],"scan":1.0,"slices":slices,"zones":[[0,41,1,COUNT,0.0,end]]})
}
pub(super) fn params() -> V {
    let row = |(i, (name, now, unit)): (usize, (&str, f64, &str))| {
        let value = now * 100.;
        json!({"index":i,"name":name,"minValue":0,"maxValue":100,"normalizedValue":now,"currentValue":value,"unit":unit})
    };
    let list = [
        ("Attack", 0.02, "ms"),
        ("Decay", 0.3, "ms"),
        ("Sustain", 1., "%"),
        ("Release", 0.16, "ms"),
        ("Pitch", 0.5, "st"),
        ("Fine", 0.5, "ct"),
        ("Level", 0.8, "dB"),
        ("Glide", 0.1, "ms"),
        ("Cutoff", 0.86, "%"),
        ("Resonance", 0.24, "%"),
        ("Filter Env", 0.4, "%"),
        ("Vel Start", 1., "%"),
        ("Takes", 0.5, "%"),
        ("Accent", 1., "%"),
        ("Vel Amount", 0., "%"),
    ];
    let value: Vec<_> = list.into_iter().enumerate().map(row).collect();
    json!({"kind":"reply","op":"devices.listParameters","value":value})
}
pub(super) fn project(data: V) -> V {
    let mut model = example();
    model["devices"][0] = json!({"trackId":0,"name":"Monolith","format":"internal","sampler":true,"instrument":true,"devicePath":{"trackId":0,"topLevelDeviceId":1},"monolith":data});
    model
}
pub(super) fn open(data: V, w: i32, h: i32) -> Workspace {
    let mut a = Workspace::new();
    a.event(project(data));
    a.event(json!({"kind":"size","width":w,"height":h}));
    a.action("open0");
    a.event(params());
    a
}
fn tick(a: &mut Workspace, at: f64, peak: f64) -> V {
    a.event(json!({"kind":"tick","transport":{"positionBeats":1.0,"playing":true},"stone":at,"meters":{"tracks":[{"trackId":0,"peakL":peak,"peakR":peak}]}}))
}
/// Wait for the thread that reads the recording.
pub(super) fn settle(a: &mut Workspace) {
    for _ in 0..6000 {
        tick(a, -1., 0.);
        if a.stones.ready() {
            return;
        }
        std::thread::sleep(Duration::from_millis(10));
    }
    panic!("the recording was not read");
}

#[test]
fn a_monolith_opens_as_stones_that_play_the_velocity_they_stand_for() {
    let wav = recording("wall");
    let mut a = open(monolith(&wav), 1280, 760);
    settle(&mut a);
    check_frame(&mut a, "Monolith");
    let wall = center(&a, "stoneWall");
    let (x, y, w, _) = a.area("stoneWall").unwrap();
    // The first stone plays velocity 1 for as long as it is held.
    let at = |i: usize| {
        let (l, pitch) = forge::plot(w, COUNT, i);
        (x as f32 + l + pitch / 2.) as i32
    };
    let down = a.event(json!({"kind":"down","x":at(4),"y":y+20,"count":1}));
    assert_eq!(down["audition"]["notes"], json!([[41, 5]]));
    assert_eq!(down["audition"]["trackId"], 0);
    // The next stone uses the same key, so the note has to start again.
    let next = a.event(json!({"kind":"drag","x":at(5),"y":y+20}));
    assert_eq!(next["audition"]["notes"], json!([[41, 6]]));
    assert_eq!(next["audition"]["again"], true);
    let up = a.event(json!({"kind":"up","x":at(5),"y":y+20}));
    assert_eq!(up["audition"]["notes"], json!([]));
    assert!(up["op"].is_null());
    let step = a.event(json!({"kind":"key","key":"right"}));
    assert_eq!(step["audition"]["notes"], json!([[41, 7]]));
    assert_eq!(
        click(&mut a, "stoneFamily8")["audition"]["notes"],
        json!([[41, 9]])
    );
    // While it plays, the face follows the sampler and asks for a new frame.
    assert_eq!(tick(&mut a, 17.5 * EACH, 0.6)["paint"], true);
    check_frame(&mut a, "MonolithPlaying");
    assert_eq!(a.stones.showing(), 17);
    // A second press on the lit family brings every stone back.
    click(&mut a, "stoneFamily8");
    assert_eq!(center(&a, "stoneWall"), wall);
    std::fs::remove_file(wav).unwrap();
}

#[test]
fn the_wall_can_show_one_family_or_the_favourites() {
    let mut data = monolith("missing.wav");
    for i in [3, 20] {
        let slice = data["slices"][i].as_array_mut().unwrap();
        slice.push(json!(true));
    }
    let mut a = open(data, 1280, 760);
    click(&mut a, "stoneFamily8");
    assert_eq!(a.stones.stands(), (8..16).collect::<Vec<_>>());
    // The first stone on the wall is now the first of its family.
    let (x, y, w, _) = a.area("stoneWall").unwrap();
    let edge = |i| (x as f32 + forge::plot(w, 8, i).0) as i32 + 9;
    let down = a.event(json!({"kind":"down","x":edge(2),"y":y+20,"count":1}));
    assert_eq!(down["audition"]["notes"], json!([[41, 11]]));
    a.event(json!({"kind":"up","x":edge(2),"y":y+20}));
    // The arrows stay among the stones on show.
    click(&mut a, "stoneView1");
    assert_eq!(a.stones.stands(), [3, 20]);
    click(&mut a, "stoneNext");
    assert_eq!(a.stones.pick, 20);
    click(&mut a, "stoneNext");
    assert_eq!(a.stones.pick, 20);
    click(&mut a, "stonePrev");
    assert_eq!(a.stones.pick, 3);
    // Choosing a sound that is not on the wall shows them all again.
    a.stone_show(9);
    assert_eq!(a.stones.stands().len(), COUNT);
    // The library arranges every sound, whatever the wall showed before.
    click(&mut a, "stoneView1");
    click(&mut a, "shopOpen");
    assert_eq!(a.stones.stands().len(), COUNT);
    click(&mut a, "stonePage");
    assert_eq!(a.stones.stands().len(), 2);
}

#[test]
fn a_monolith_keeps_its_controls_and_map_one_press_away() {
    let mut a = open(monolith("missing.wav"), 640, 410);
    check_frame(&mut a, "SmallMonolithFace");
    for name in ["stoneHear", "stonePrev", "zoneOpen", "modOpen", "bypass0"] {
        center(&a, name);
    }
    assert_eq!(a.stone_watch(), a.device);
    let cutoff = center(&a, "param8");
    let set = gesture(&mut a, cutoff, 0, 26, 1);
    assert_eq!(set["op"], "devices.setParameter");
    assert_eq!(set["args"]["parameterIndex"], 8);
    click(&mut a, "stoneControls");
    center(&a, "panelFilter");
    assert!(a.stone_watch().is_null());
    // Back returns to the stones before it leaves the device.
    click(&mut a, "panelClose");
    center(&a, "stoneWall");
    click(&mut a, "panelClose");
    assert!(!a.rack.panel.open);
}

#[test]
fn velocity_that_does_not_move_the_start_offers_to_and_keys_pick_their_own_slice() {
    let mut data = monolith("missing.wav");
    data["scan"] = json!(0.0);
    let mut a = open(data.clone(), 1000, 640);
    let set = click(&mut a, "stoneScan");
    assert_eq!(
        (&set["args"]["parameterIndex"], &set["args"]["value"]),
        (&json!(11), &json!(1.0))
    );
    let zone = |i: usize| {
        let at = i as f64 * EACH;
        json!([36 + i, 36 + i, 1, 127, at, at + EACH])
    };
    data["zones"] = (0..COUNT).map(zone).collect();
    let mut a = open(data, 1000, 640);
    assert!(a.doc.element_by_id("stoneScan").is_none());
    assert_eq!(
        click(&mut a, "stoneNext")["audition"]["notes"],
        json!([[37, 100]])
    );
}

#[test]
fn a_stone_goes_to_the_notes_selected_in_the_piano_roll() {
    let mut a = open(monolith("missing.wav"), 1280, 760);
    a.notes.selected.extend([1, 3]);
    let give = a.action("giveStone17");
    assert_eq!(give["op"], "clips.updateMidiEvents");
    let events = rows(&give["args"]["events"]);
    assert_eq!(events.len(), 2);
    assert!(events.iter().all(|e| e["velocity"] == 17));
    assert_eq!(a.stone_picked(&json!(0)), 2);
    assert_eq!(a.stone_picked(&json!(3)), 0);
    a.stones.chosen = 2;
    a.rebuild = true;
    a.event(json!({"kind":"refresh"}));
    assert!(rows(&click(&mut a, "stoneGive")["args"]["events"]).len() == 2);
}

#[test]
fn runes_light_in_the_column_of_the_band_that_sounds() {
    let wav = recording("runes");
    let mut a = open(monolith(&wav), 1280, 760);
    settle(&mut a);
    let rest = |a: &mut Workspace| (0..200).for_each(|_| drop(tick(a, -1., 0.)));
    let play = |a: &mut Workspace, i: usize| {
        for k in 0..40 {
            tick(a, (i as f64 + 0.1 + k as f64 * 0.005) * EACH, 0.9);
        }
        (a.stones.pulse.light(1), a.stones.pulse.light(6))
    };
    rest(&mut a);
    let still = (a.stones.pulse.light(1), a.stones.pulse.light(6));
    let (low, high) = play(&mut a, 0);
    assert!(
        low > high * 2. && low > still.0 * 3.,
        "{low} {high} {still:?}"
    );
    let (low, high) = play(&mut a, COUNT - 1);
    assert!(high > low * 2., "{low} {high}");
    // Silence puts the fire out, and the picture then stays as it is.
    rest(&mut a);
    assert!(a.stones.pulse.ring.is_none() && a.stones.pulse.deep == 0.);
    a.visuals.dirty = false;
    tick(&mut a, -1., 0.);
    assert!(!a.visuals.dirty);
    let _ = std::fs::remove_file(wav);
}

/// Draw a real recording: set MAGDA_MONOLITH to the folder and name, without an extension.
#[test]
fn a_real_recording_can_be_looked_at() {
    let Ok(path) = std::env::var("MAGDA_MONOLITH") else {
        return;
    };
    let text = std::fs::read_to_string(format!("{path}.json")).unwrap();
    let map: V = serde_json::from_str(&text).unwrap();
    let slices: Vec<_> = rows(&map["slices"])
        .iter()
        .map(|v| json!([v["name"], v["start"], v["end"], 0]))
        .collect();
    let data = json!({"wavs":[[map["wav"],1,map["name"]]],"scan":1.0,"slices":slices,
        "zones":[[0,map["rootNote"],1,127,0.0,map["seconds"]]]});
    for (w, h, name) in [
        (1280, 760, "RealMonolith"),
        (1900, 1000, "WideMonolith"),
        (820, 520, "MiddleMonolith"),
    ] {
        let mut a = open(data.clone(), w, h);
        settle(&mut a);
        a.stones.chosen = 4;
        a.stone_step(63);
        a.event(json!({"kind":"refresh"}));
        check_frame(&mut a, name);
        let slice = &slices[slices.len() * 2 / 3];
        tick(&mut a, n(&slice[1]) * 0.4 + n(&slice[2]) * 0.6, 0.5);
        let start = std::time::Instant::now();
        a.render();
        let first = start.elapsed();
        tick(&mut a, n(&slice[1]) * 0.35 + n(&slice[2]) * 0.65, 0.4);
        let start = std::time::Instant::now();
        a.render();
        eprintln!(
            "{name}: {first:?} for a new sound, then {:?}",
            start.elapsed()
        );
        check_frame(&mut a, &format!("{name}Playing"));
        // The same sound from its start, a sixtieth of a second at a time.
        let (from, to) = (n(&slice[1]), n(&slice[2]));
        let peaks = a.stones.shapes[slices.len() * 2 / 3].peaks;
        tick(&mut a, -1., 0.);
        for k in 0..64 {
            let at = k as f64 / 60.;
            let far = (at / (to - from)).min(0.999);
            tick(
                &mut a,
                from + far * (to - from),
                peaks[(far * 96.) as usize].powi(2) as f64,
            );
            if [3, 9, 18, 36, 60].contains(&k) {
                check_frame(&mut a, &format!("{name}Beat{k:02}"));
            }
        }
        a.stones.chosen = 0;
        tick(&mut a, -1., 0.);
        let own = (0..60).rev().find(|i| {
            let name = format!("stoneFamily{i}");
            a.doc.element_by_id(&name).is_some()
        });
        click(&mut a, &format!("stoneFamily{}", own.unwrap()));
        check_frame(&mut a, &format!("{name}Family"));
        a.action("riffOpen");
        a.event(json!({"kind":"refresh"}));
        click(&mut a, "riffPlay");
        let riff = json!([n(&slice[1]) * 0.4 + n(&slice[2]) * 0.6, 0, 5.1]);
        a.event(json!({"kind":"tick","transport":{"positionBeats":1.0},"stone":riff}));
        check_frame(&mut a, &format!("{name}Riffs"));
    }
}
