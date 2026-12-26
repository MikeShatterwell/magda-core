// SPDX-License-Identifier: GPL-3.0-or-later
use super::stones_tests::{COUNT, EACH, monolith, open, project, recording, settle};
use super::tests::{center, check_frame, click};
use super::*;

/// What the recorder reports with `wav` in view.
fn library(wav: &str, sounds: &[(&str, f64, f64)]) -> V {
    let sounds: Vec<_> = sounds.iter().map(|v| json!([v.0, v.1, v.2])).collect();
    json!({"kind":"monolith","visible":false,"recording":false,"processing":false,"insert":true,
        "rebuild":true,"status":"Ready to record   /   5 min per take","gap":"200 ms","gate":"-48 dB",
        "pitch":"Keep pitch","wav":wav,"sounds":sounds,"duration":1.2,
        "library":[[wav,"Rust and bone",sounds.len(),1.2,false,7],
            ["C:/Jam-2.wav","Jam-20261218-213535-C",5,173.4,false,8],
            ["C:/Old.wav","Old take",9,12.0,true,9]]})
}
const NEW: [(&str, f64, f64); 6] = [
    ("growl Torn", 0.0, 0.2),
    ("growl Wet", 0.2, 0.35),
    ("scrape Hull", 0.35, 0.6),
    ("slice_0004", 0.6, 0.8),
    ("slice_0005", 0.8, 1.0),
    ("hit Anvil", 1.0, 1.2),
];
fn shop(wav: &str, w: i32, h: i32) -> Workspace {
    let mut a = open(monolith(wav), w, h);
    let ask = click(&mut a, "shopOpen");
    assert_eq!(ask["op"], "workspace.monolith");
    assert_eq!(ask["args"], json!({"mode":"library","inline":true}));
    a.event(library(wav, &NEW));
    a
}
/// An instrument with one zone for each of `count` sounds of one recording.
fn apart(count: usize) -> V {
    let mut d = monolith("missing.wav");
    d["slices"].as_array_mut().unwrap().truncate(count);
    let zone = |i: usize| {
        let at = i as f64 * EACH;
        json!([
            0,
            41,
            1 + i * 127 / count,
            (i + 1) * 127 / count,
            at,
            at + EACH
        ])
    };
    d["zones"] = (0..count).map(zone).collect();
    d
}
/// Where each sound of an arrangement comes from.
fn zones(v: &V) -> Vec<i64> {
    assert_eq!(v["op"], "workspace.stones");
    rows(&v["args"]["sounds"])
        .iter()
        .map(|s| id(&s[0]))
        .collect()
}
fn velocity(v: &V, old: usize) -> i64 {
    id(&v["args"]["velocities"][old])
}

#[test]
fn library_sounds_join_the_instrument_and_notes_keep_theirs() {
    let wav = recording("shop");
    let mut a = shop(&wav, 1280, 760);
    settle(&mut a);
    check_frame(&mut a, "MonolithLibrary");
    let hear = click(&mut a, "shopWave2");
    assert_eq!(hear["args"]["mode"], "slice");
    assert_eq!(hear["args"]["index"], 2);
    let add = click(&mut a, "shopAdd2");
    let sounds = rows(&add["args"]["sounds"]);
    assert_eq!(sounds.len(), COUNT + 1);
    // One zone held every sound, so each names the span it takes from it.
    assert_eq!(sounds[1], json!([0, wav, EACH, EACH * 2., 6, 10]));
    assert_eq!(sounds[COUNT], json!([-1, wav, 0.35, 0.6, 122, 127]));
    // The fixture plays sound i at velocity i + 1.
    for (i, sound) in sounds[..COUNT].iter().enumerate() {
        assert_eq!(velocity(&add, i + 1), id(&sound[4]));
    }
    std::fs::remove_file(wav).unwrap();
}

#[test]
fn adding_all_leaves_out_what_is_in_and_replacing_keeps_what_is_shared() {
    let mut a = open(apart(4), 1280, 760);
    click(&mut a, "shopOpen");
    let own: Vec<_> = (2..6)
        .map(|i| ("growl", i as f64 * EACH, (i + 1) as f64 * EACH))
        .collect();
    a.event(library("missing.wav", &own));
    assert_eq!(zones(&click(&mut a, "shopAll")), [0, 1, 2, 3, -1, -1]);
    let only = click(&mut a, "shopOnly");
    assert_eq!(zones(&only), [2, 3, -1, -1]);
    // Notes of the two sounds that left go to the nearest one that stayed.
    assert_eq!((velocity(&only, 1), velocity(&only, 32)), (1, 1));
    assert_eq!(velocity(&only, 64), 1);
    assert_eq!(velocity(&only, 96), 32);
    // A sound already in is picked, not added again.
    assert!(click(&mut a, "shopAdd1")["op"].is_null());
    assert_eq!(a.stones.pick, 3);
}

#[test]
fn stones_are_dragged_moved_grouped_and_removed() {
    let mut a = open(apart(6), 1280, 760);
    click(&mut a, "shopOpen");
    a.event(library("missing.wav", &NEW));
    let (x, y, w, _) = a.area("stoneWall").unwrap();
    let edge = |i: usize| (x as f32 + forge::plot(w, 6, i).0) as i32;
    let down = a.event(json!({"kind":"down","x":edge(1)+20,"y":y+30,"count":1}));
    assert_eq!(rows(&down["audition"]["notes"]).len(), 1);
    // It is heard when pressed and quiet once it is carried.
    let drag = a.event(json!({"kind":"drag","x":edge(4)+3,"y":y+30}));
    assert_eq!(drag["audition"]["notes"], json!([]));
    assert_eq!(a.shop.gap, Some(4));
    check_frame(&mut a, "MonolithDrag");
    let up = a.event(json!({"kind":"up","x":edge(4)+3,"y":y+30}));
    assert_eq!(zones(&up), [0, 2, 3, 1, 4, 5]);
    // The new order arrives and the moved sound stays picked.
    let mut next = apart(6);
    let moved = [0, 2, 3, 1, 4, 5].map(|i: usize| next["slices"][i].clone());
    for (i, slice) in moved.iter().enumerate() {
        (next["zones"][i][4], next["zones"][i][5]) = (slice[1].clone(), slice[2].clone());
    }
    next["slices"] = json!(moved);
    a.event(project(next));
    assert_eq!(a.stones.pick, 3);
    assert_eq!(zones(&click(&mut a, "shopLeft")), [0, 1, 3, 2, 4, 5]);
    assert_eq!(zones(&click(&mut a, "shopRight")), [0, 1, 2, 4, 3, 5]);
    assert_eq!(zones(&click(&mut a, "shopRemove")), [0, 1, 2, 4, 5]);
    // A library sound dropped on the wall goes where it is let go.
    let (from, y0) = center(&a, "shopWave0");
    a.event(json!({"kind":"down","x":from,"y":y0,"count":1}));
    a.event(json!({"kind":"drag","x":edge(2)+2,"y":y+30}));
    let drop = a.event(json!({"kind":"up","x":edge(2)+2,"y":y+30}));
    assert_eq!(zones(&drop), [0, 1, -1, 2, 3, 4, 5]);
}

#[test]
fn families_come_together_in_the_order_they_first_appear() {
    let mut d = apart(5);
    for (i, name) in ["metal A", "kick", "growl B", "metal C", "growl D"]
        .iter()
        .enumerate()
    {
        d["slices"][i][0] = json!(name);
    }
    let mut a = open(d, 1000, 640);
    click(&mut a, "shopOpen");
    assert_eq!(zones(&click(&mut a, "shopGroup")), [0, 3, 2, 4, 1]);
}

#[test]
fn takes_are_recorded_and_named_without_leaving_the_instrument() {
    let mut a = shop("missing.wav", 640, 410);
    check_frame(&mut a, "SmallMonolithLibrary");
    assert_eq!(click(&mut a, "shopRecord")["args"]["mode"], "record");
    let mut busy = library("", &[]);
    busy["recording"] = json!(true);
    busy["status"] = json!("Recording   0:12  /  5:00");
    a.event(busy);
    check_frame(&mut a, "SmallMonolithRecording");
    assert_eq!(click(&mut a, "shopRecord")["args"]["mode"], "stop");
    a.event(library("missing.wav", &NEW));
    let other = click(&mut a, "shopTake1");
    assert_eq!(other["args"]["wav"], "C:/Jam-2.wav");
    // The hidden take is listed only when asked for.
    assert!(a.doc.element_by_id("shopTake2").is_none());
    click(&mut a, "shopHidden");
    a.event(json!({"kind":"wheel","x":60,"y":200,"dy":-1.0}));
    assert!(a.doc.element_by_id("shopTake2").is_some());
    click(&mut a, "shopTitle");
    assert_eq!(a.query, "Rust and bone");
    a.query = " Bone yard ".into();
    let named = a.action("accept");
    assert_eq!(
        named["args"],
        json!({"mode":"label","wav":"missing.wav","name":"Bone yard"})
    );
    a.event(json!({"kind":"refresh"}));
    click(&mut a, "shopName");
    assert_eq!(a.query, "growl Test 0");
    a.query = "Metal Gate".into();
    let named = a.action("accept");
    assert_eq!(named["args"]["start"], 0.0);
    assert_eq!(named["args"]["name"], "Metal Gate");
    a.event(json!({"kind":"refresh"}));
    assert_eq!(click(&mut a, "shopHide")["args"]["hidden"], true);
    // Back closes the library and then the instrument.
    assert_eq!(click(&mut a, "panelClose")["args"]["mode"], "leave");
    center(&a, "stoneSlab");
}

#[test]
fn an_empty_sampler_becomes_a_monolith_and_a_keyed_one_is_left_alone() {
    let mut model = project(V::Null);
    model["devices"][0]["empty"] = json!(true);
    let mut a = Workspace::new();
    a.event(model);
    a.event(json!({"kind":"size","width":1000,"height":640}));
    a.action("open0");
    a.event(super::stones_tests::params());
    click(&mut a, "shopOpen");
    a.event(library("missing.wav", &NEW));
    check_frame(&mut a, "EmptyMonolith");
    let all = click(&mut a, "shopAll");
    assert_eq!(zones(&all), [-1; 6]);
    assert_eq!(all["args"]["sounds"][5][5], 127);
    let mut keys = apart(4);
    for i in 0..4 {
        keys["zones"][i][0] = json!(36 + i);
    }
    let mut a = open(keys, 1000, 640);
    click(&mut a, "shopOpen");
    assert!(click(&mut a, "shopRemove")["op"].is_null());
}

/// Draw the library on this machine: MAGDA_MONOLITH names a recording in it.
#[test]
fn a_real_library_can_be_looked_at() {
    let Ok(path) = std::env::var("MAGDA_MONOLITH") else {
        return;
    };
    let text = std::fs::read_to_string(format!("{path}.json")).unwrap();
    let map: V = serde_json::from_str(&text).unwrap();
    let slices: Vec<_> = rows(&map["slices"])
        .iter()
        .map(|v| json!([v["name"], v["start"], v["end"], 0]))
        .collect();
    let few: Vec<_> = slices.iter().step_by(6).cloned().collect();
    let count = few.len();
    let zones: Vec<_> = (0..count)
        .map(|i| {
            json!([
                0,
                41,
                1 + i * 127 / count,
                (i + 1) * 127 / count,
                few[i][1],
                few[i][2]
            ])
        })
        .collect();
    let data = json!({"wavs":[[map["wav"],7,map["name"]]],"scan":0.0,"slices":few,"zones":zones});
    for (w, h, name) in [
        (1280, 760, "RealLibrary"),
        (1900, 1000, "WideLibrary"),
        (820, 520, "MiddleLibrary"),
    ] {
        let mut a = open(data.clone(), w, h);
        click(&mut a, "shopOpen");
        let mut all = library(s(&map["wav"]), &[]);
        all["library"][0][1] = map["name"].clone();
        all["library"][0][2] = json!(slices.len());
        all["sounds"] = slices.iter().map(|v| json!([v[0], v[1], v[2]])).collect();
        a.event(all);
        settle(&mut a);
        for _ in 0..200 {
            a.stone_tick(-1., None);
            std::thread::sleep(std::time::Duration::from_millis(10));
        }
        a.event(json!({"kind":"wheel","x":w-60,"y":240,"dy":-0.2}));
        let seen = |k: &usize| a.doc.element_by_id(&format!("shopWave{k}")).is_some();
        let first = (0..60).find(seen).unwrap() + 1;
        click(&mut a, &format!("shopWave{first}"));
        check_frame(&mut a, name);
    }
}
