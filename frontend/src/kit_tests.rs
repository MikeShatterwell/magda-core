// SPDX-License-Identifier: GPL-3.0-or-later
use super::*;
use crate::tests::{center, check_frame, click, example, gesture};

const FOLDER: &str = "D:/Samples/Kicks";
fn path(k: i64) -> V {
    json!({"trackId":8,"topLevelDeviceId":k,"steps":[]})
}
fn sample(file: &str, seconds: f64, bite: f64) -> V {
    let peaks: Vec<i64> = (0..240)
        .map(|i| {
            let t = i as f64 / 240.;
            (250. * (-t * bite).exp() * (0.72 + 0.28 * (t * 210.).sin().abs())) as i64
        })
        .collect();
    json!({"path":file,"file":file.rsplit('/').next(),"zones":1,"missing":false,"seconds":seconds,"peaks":peaks,
        "shift":0,"rate":48000,"channels":2})
}
pub(crate) fn project() -> V {
    let mut v = example();
    v["selection"] = json!({"trackId":8});
    v["tracks"][9]["channelOf"] = json!(8);
    let mut devices = vec![
        json!({"trackId":8,"name":"Drum Grid","kit":true,"instrument":true,"devicePath":path(1)}),
    ];
    let mut pads = vec![];
    for (i, (index, name, file)) in [
        (0, "Kick", "D:/Samples/Kicks/Kick 02 Oak.wav"),
        (1, "Rim", "D:/Samples/Snares/Rim Dry.wav"),
        (2, "Snare", "D:/Samples/Snares/Snare Tight.wav"),
        (3, "Clap", "D:/Samples/Claps/Clap Room.wav"),
        (4, "Tom low", "D:/Samples/Toms/Tom 16.wav"),
        (6, "Closed hat", "D:/Samples/Hats/Hat Closed 3.wav"),
        (8, "Tom high", "D:/Samples/Toms/Tom 10.wav"),
        (10, "Open hat", "D:/Samples/Hats/Hat Open.wav"),
        (13, "Crash", "D:/Samples/Cymbals/Crash 18.wav"),
        (17, "Taiko", "D:/Samples/Taiko/Taiko Big.wav"),
    ]
    .into_iter()
    .enumerate()
    {
        let voice = path(20 + index);
        devices.push(
            json!({"trackId":8,"name":name,"instrument":true,"sampler":true,"padDevice":true,"devicePath":voice}),
        );
        pads.push(json!({"gridPath":path(1),"index":index,"name":name,"populated":true,"levelDb":-3.5,"pan":0,
            "muted":index==4,"solo":false,"devicePaths":[voice],
            "sample":sample(file, 0.8 + i as f64 * 0.2, 3. + (i * 3 % 7) as f64)}));
    }
    v["devices"] = V::Array(devices);
    v["pads"] = V::Array(pads);
    v
}
fn files() -> V {
    let mut list =
        vec![json!({"name":"Electronic","path":"D:/Samples/Kicks/Electronic","dir":true})];
    for name in [
        "Kick 01 Deep",
        "Kick 02 Oak",
        "Kick 03 Felt",
        "Kick 04 Punch",
        "Kick 05 Sub",
        "Kick 06 Room",
        "Kick 07 Metal",
        "Kick 08 Short",
        "Kick 09 Boom",
        "Kick 10 Click",
        "Kick 11 Vinyl",
        "Kick 12 Gran Cassa",
        "Kick 13 Soft",
        "Kick 14 Tape",
        "Kick 15 Long",
        "Kick 16 Dust",
        "Kick 17 Wide",
        "Kick 18 Dry",
    ] {
        list.push(json!({"name":format!("{name}.wav"),"path":format!("{FOLDER}/{name}.wav"),"size":"120 KB"}));
    }
    json!({"kind":"library","path":FOLDER,"parent":"D:/Samples","entries":list})
}
fn controls() -> V {
    let row = |i: i64, name: &str, unit: &str, v: f64, lo: f64, hi: f64| {
        json!({"index":i,"name":name,"unit":unit,"currentValue":v,"minValue":lo,"maxValue":hi,
            "defaultValue":lo,"normalizedValue":(v-lo)/(hi-lo),"scale":"linear"})
    };
    json!({"kind":"reply","op":"devices.listParameters","value":[
        row(0,"Attack","s",0.001,0.001,5.),row(1,"Decay","s",0.6,0.001,5.),row(2,"Sustain","",0.8,0.,1.),
        row(3,"Release","s",0.4,0.001,10.),row(4,"Pitch","st",-2.,-24.,24.),row(5,"Fine","ct",0.,-100.,100.),
        row(6,"Level","dB",0.,-60.,12.),row(7,"Sample Start","s",0.,0.,300.),row(8,"Sample End","s",0.8,0.,300.)]})
}
/// The kit as the player finds it, one click on the instrument later.
fn kit(w: i32, h: i32) -> Workspace {
    let mut a = Workspace::new();
    a.event(project());
    a.event(json!({"kind":"size","width":w,"height":h}));
    click(&mut a, "page5");
    let first = a.kit_open(0, None);
    assert_eq!(first["op"], "devices.listParameters");
    assert_eq!(a.event(controls())["args"]["path"], FOLDER);
    a.event(files());
    a
}
fn next(a: &mut Workspace, change: impl Fn(&mut V)) -> V {
    let mut v = a.model.clone();
    v["kind"] = json!("snapshot");
    v["revision"] = json!(id(&v["revision"]) + 1);
    change(&mut v);
    a.event(v)
}

#[test]
fn a_sample_changes_in_three_clicks() {
    let mut a = Workspace::new();
    a.event(project());
    a.event(json!({"kind":"size","width":1280,"height":760}));
    click(&mut a, "page5");
    // One: the instrument. Its first pad is ready, with its folder beside it.
    assert_eq!(click(&mut a, "device0")["op"], "devices.listParameters");
    assert!(a.kit.open);
    assert_eq!(a.event(controls())["args"]["path"], FOLDER);
    a.event(files());
    // Two: the pad. It plays when pressed.
    let p = center(&a, "kitPad2");
    a.event(json!({"kind":"down","x":p.0,"y":p.1,"count":1}));
    assert_eq!(a.kit_sounding(), [(26, 100)]);
    a.event(json!({"kind":"up","x":p.0,"y":p.1}));
    assert_eq!(a.kit.pad, 2);
    assert_eq!(a.device, path(22));
    // Three: the file. It is loaded at once.
    let load = click(&mut a, "kitRow4");
    assert_eq!(load["op"], "workspace.pad");
    assert_eq!(
        load["args"],
        json!({"gridPath":path(1),"padIndex":2,"path":"D:/Samples/Kicks/Kick 04 Punch.wav"})
    );
    // It is heard on arrival, and the row shows which file is in.
    a.kit.hit = None;
    next(&mut a, |v| {
        v["pads"][2]["sample"] = sample("D:\\Samples\\Kicks\\Kick 04 Punch.wav", 1., 4.)
    });
    assert!(a.kit.loading.is_none());
    assert_eq!(a.kit_sounding(), [(26, 100)]);
}
#[test]
fn listening_never_loads_and_songs_are_not_interrupted() {
    let mut a = kit(1280, 760);
    let play = click(&mut a, "kitPlay3");
    assert_eq!(play["args"]["mode"], "play");
    assert!(a.kit.loading.is_none());
    click(&mut a, "kitRow3");
    a.kit.hit = None;
    next(&mut a, |v| {
        v["transport"]["playing"] = json!(true);
        v["pads"][0]["sample"]["path"] = json!("D:/Samples/Kicks/Kick 03 Felt.wav");
    });
    assert!(a.kit.loading.is_none());
    assert!(a.kit.hit.is_none());
}
#[test]
fn the_next_sample_is_one_press_away() {
    let mut a = kit(1280, 760);
    let file = |v: V| s(&v["args"]["path"]).to_owned();
    assert!(file(click(&mut a, "kitNext")).ends_with("Kick 03 Felt.wav"));
    // A second press goes on from the file still on its way.
    assert!(
        file(a.event(json!({"kind":"key","key":"cursor down"}))).ends_with("Kick 04 Punch.wav")
    );
    assert!(file(a.event(json!({"kind":"key","key":"cursor up"}))).ends_with("Kick 03 Felt.wav"));
    a.kit.loading = None;
    click(&mut a, "kitPrev");
    a.kit.loading = Some((0, format!("{FOLDER}/Kick 01 Deep.wav")));
    // The folder above the first file is not a sample.
    assert!(click(&mut a, "kitPrev")["op"].is_null());
}
#[test]
fn knobs_and_flags_write_one_value_when_released() {
    let mut a = kit(1280, 760);
    let p = center(&a, "kitLevel");
    a.event(json!({"kind":"down","x":p.0,"y":p.1,"count":1}));
    assert!(a.event(json!({"kind":"drag","x":p.0,"y":p.1-20}))["op"].is_null());
    assert_eq!(a.kit.turn, Some((false, 1.5)));
    let level = a.event(json!({"kind":"up","x":p.0,"y":p.1-20}));
    assert_eq!(
        level["args"],
        json!({"gridPath":path(1),"padIndex":0,"levelDb":1.5})
    );
    let p = center(&a, "kitPan");
    assert_eq!(gesture(&mut a, p, -40, 0, 1)["args"]["pan"], -0.5);
    assert_eq!(gesture(&mut a, p, 0, 0, 2)["args"]["pan"], 0.);
    // Tune is the first of the sound's own knobs.
    let tune = a.kit_param(4).unwrap();
    let p = center(&a, &format!("param{tune}"));
    let turned = gesture(&mut a, p, 0, -30, 1);
    assert_eq!(turned["op"], "devices.setParameter");
    assert_eq!(turned["args"]["parameterIndex"], 4);
    let (l, _, w, _) = a.lcd_area();
    let p = center(&a, "kitStart");
    let start = gesture(&mut a, p, w / 4, 0, 1);
    assert_eq!(start["args"]["parameterIndex"], START);
    assert!((n(&start["args"]["value"]) - 0.2).abs() < 0.02, "{start}");
    // The end cannot pass the start.
    let p = center(&a, "kitEnd");
    let end = gesture(&mut a, p, l - p.0 - 40, 0, 1);
    assert_eq!(end["args"]["parameterIndex"], END);
    assert!(n(&end["args"]["value"]) > 0.);
}
#[test]
fn files_and_pads_drag_onto_pads() {
    let mut a = kit(1280, 760);
    let (from, to) = (center(&a, "kitRow5"), center(&a, "kitPad5"));
    let load = gesture(&mut a, from, to.0 - from.0, to.1 - from.1, 1);
    assert_eq!(load["op"], "workspace.pad");
    assert_eq!(load["args"]["padIndex"], 5);
    let (from, to) = (center(&a, "kitPad0"), center(&a, "kitPad2"));
    let swap = gesture(&mut a, from, to.0 - from.0, to.1 - from.1, 1);
    assert_eq!(swap["op"], "pads.swap");
    assert_eq!(
        (id(&swap["args"]["padA"]), id(&swap["args"]["padB"])),
        (0, 2)
    );
    // Let go outside, nothing happens.
    let from = center(&a, "kitRow5");
    assert!(gesture(&mut a, from, 0, -400, 1)["op"].is_null());
    let drop = a.event(json!({"kind":"drop","x":to.0,"y":to.1,"path":"D:/New.wav"}));
    assert_eq!(drop["op"], "workspace.pad");
    assert_eq!(drop["args"]["padIndex"], 2);
}
#[test]
fn an_empty_pad_fills_from_the_same_shelf() {
    let mut a = kit(1280, 760);
    click(&mut a, "kitPad5");
    check_frame(&mut a, "KitEmpty");
    assert!(a.kit_sounding().is_empty());
    assert_eq!(click(&mut a, "kitRow2")["args"]["padIndex"], 5);
    assert!(click(&mut a, "kitMute")["op"].is_null());
    click(&mut a, "kitPad4");
    assert_eq!(click(&mut a, "kitMute")["args"]["muted"], false);
    assert_eq!(click(&mut a, "kitClear")["op"], "pads.clear");
    // Delete is for clips, so here it does nothing.
    assert!(a.event(json!({"kind":"key","key":"delete"}))["op"].is_null());
    click(&mut a, "kitBank1");
    assert_eq!(a.kit.pad, 20);
    center(&a, "kitPad17");
}
#[test]
fn the_shelf_follows_the_pad_until_a_folder_is_chosen() {
    let mut a = kit(1280, 760);
    click(&mut a, "kitPad2");
    let follow = a.event(controls());
    assert_eq!(follow["args"]["path"], "D:/Samples/Snares");
    a.event(files());
    assert_eq!(click(&mut a, "kitUp")["args"]["path"], "D:/Samples");
    a.event(files());
    click(&mut a, "kitPad0");
    assert!(a.event(controls())["op"].is_null());
    assert_eq!(click(&mut a, "kitHome")["args"]["path"], FOLDER);
    a.event(files());
    click(&mut a, "kitFind");
    for key in ["b", "o", "o"] {
        a.event(json!({"kind":"key","key":key,"text":key}));
    }
    assert_eq!(a.kit.shelf.visible.len(), 1);
    a.event(json!({"kind":"key","key":"return"}));
    assert!(s(&click(&mut a, "kitRow0")["args"]["path"]).ends_with("Kick 09 Boom.wav"));
    let all = click(&mut a, "kitAll");
    assert_eq!(
        (s(&all["args"]["mode"]), s(&all["args"]["query"])),
        ("database", "boo")
    );
}
#[test]
fn undo_and_removal_keep_the_kit_in_step() {
    let mut a = kit(1280, 760);
    let again = next(&mut a, |_| {});
    assert_eq!(again["op"], "devices.listParameters");
    assert!(next(&mut a, |v| v["revision"] = json!(id(&v["revision"]) - 1))["op"].is_null());
    next(&mut a, |v| {
        v["devices"] = json!([]);
        v["pads"] = json!([]);
    });
    assert!(!a.kit.open);
    let mut a = kit(1280, 760);
    a.event(json!({"kind":"key","key":"escape"}));
    assert!(!a.kit.open);
}
#[test]
fn the_kit_reads_well_at_every_size() {
    for (w, h) in [
        (1280, 760),
        (950, 385),
        (1900, 1000),
        (640, 410),
        (420, 320),
    ] {
        let mut a = kit(w, h);
        check_frame(&mut a, &format!("Kit{w}"));
        for name in [
            "kitPad0", "kitPad15", "kitRow2", "kitHit", "kitFind", "kitClose",
        ] {
            if w < 560 && name == "kitHit" {
                continue;
            }
            center(&a, name);
        }
    }
}
/// C minor, a pad that sounds near A0 and what the host learned about the folder.
fn pitched(w: i32, h: i32) -> Workspace {
    let mut a = kit(w, h);
    next(&mut a, |v| {
        v["project"]["keyRoot"] = json!(0);
        v["project"]["keyQuality"] = json!("minor");
        v["pads"][0]["sample"]["note"] = json!(35.1);
    });
    a.event(controls());
    a.event(notes(FOLDER));
    a
}
fn notes(folder: &str) -> V {
    let names = files();
    let items: Vec<V> = rows(&names["entries"])
        .iter()
        .skip(1)
        .enumerate()
        .map(|(i, row)| {
            let file = s(&row["path"]).rsplit('/').next().unwrap();
            let mut v = sample(
                &format!("{folder}/{file}"),
                0.3 + i as f64 * 0.21,
                3. + (i % 5) as f64,
            );
            match i % 6 {
                0 => v["named"] = json!("A minor"),
                5 => {}
                _ => v["note"] = json!(30.98 + i as f64),
            }
            v
        })
        .collect();
    json!({"kind":"samples","items":items})
}

#[test]
fn a_pad_tunes_to_the_song_in_one_click() {
    let mut a = pitched(1280, 760);
    // Recorded at 35.1 and turned down two semitones, it sounds just above A0.
    assert!((a.kit_pitch().unwrap() - 33.1).abs() < 1e-9);
    assert_eq!(samples::spell_fully(33.1), "A0 +10 ct");
    // C minor has A#, not A. G# is a little further.
    assert_eq!(a.kit_goal(), Some(34.));
    check_frame(&mut a, "KitKey");
    let tune = click(&mut a, "kitTune");
    assert_eq!(tune["op"], "workspace.pad");
    assert_eq!(
        tune["args"],
        json!({"gridPath":path(1),"padIndex":0,"pitch":-1.,"fine":-10.})
    );
    // Without a key it goes to the nearest note.
    next(&mut a, |v| v["project"]["keyRoot"] = V::Null);
    a.event(controls());
    assert_eq!(a.kit_goal(), Some(33.));
    // A sound with no clear note cannot be tuned.
    next(&mut a, |v| v["pads"][0]["sample"]["note"] = V::Null);
    a.event(controls());
    assert!(a.doc.element_by_id("kitTune").is_none());
}
#[test]
fn the_shelf_shows_notes_and_keeps_to_the_key() {
    let mut a = pitched(1280, 760);
    let all = a.kit.shelf.visible.len();
    click(&mut a, "kitKey");
    let scale = a.song_scale();
    assert!(a.kit.shelf.visible.len() < all);
    for row in 1..a.kit.shelf.visible.len() {
        let entry = a.kit.shelf.entry(row);
        assert!(samples::fits(a.sounds.get(&entry["path"]), scale));
    }
    // Folders stay, so there is always a way on.
    assert!(yes(&a.kit.shelf.entry(0)["dir"]));
    click(&mut a, "kitKey");
    assert_eq!(a.kit.shelf.visible.len(), all);
    a.kit.shelf.data["roots"] = json!(["D:/", "D:/Samples"]);
    click(&mut a, "kitPlaces");
    assert_eq!(click(&mut a, "kitRow0")["args"]["path"], "D:/");
}
#[test]
fn the_browser_sorts_filters_and_loads_by_note() {
    let mut a = pitched(1280, 760);
    click(&mut a, "samples");
    let mut list = files();
    list["roots"] = json!(["D:/Music", "D:/Samples", "D:/"]);
    a.event(list);
    click(&mut a, "libItem3");
    check_frame(&mut a, "Browser");
    let name = |a: &Workspace, row: usize| {
        let item = a.doc.element_by_id(&format!("libItem{row}"));
        assert!(item.is_some());
        s(&a.library.entry(row)["name"]).to_owned()
    };
    assert_eq!(name(&a, 0), "Electronic");
    // The wheel looks around without choosing or playing anything.
    let p = center(&a, "libItem5");
    assert!(a.event(json!({"kind":"wheel","x":p.0,"y":p.1,"dy":-1}))["op"].is_null());
    assert!(a.doc.element_by_id("libItem0").is_none());
    click(&mut a, "libSort1");
    assert_eq!(name(&a, 1), "Kick 02 Oak.wav");
    click(&mut a, "libSort1");
    assert_eq!(name(&a, 1), "Kick 17 Wide.wav");
    assert_eq!(name(&a, 0), "Electronic");
    click(&mut a, "libKey");
    let scale = a.song_scale();
    assert!(samples::fits(
        a.sounds.get(&a.library.entry(1)["path"]),
        scale
    ));
    check_frame(&mut a, "BrowserKey");
    let hear = click(&mut a, "libHear2");
    assert_eq!(
        (s(&hear["args"]["mode"]), &hear["args"]["path"]),
        ("play", &a.library.entry(2)["path"])
    );
    assert_eq!(click(&mut a, "libCrumb1")["args"]["path"], "D:/Samples");
    a.event(files());
    // Two clicks on a file use it.
    let p = center(&a, "libItem2");
    assert_eq!(gesture(&mut a, p, 0, 0, 2)["op"], "clips.loadSample");
}
#[test]
fn notes_are_spelled_from_c3_at_sixty() {
    assert_eq!(samples::spell(60.), ("C3".into(), 0));
    assert_eq!(samples::spell(23.6), ("C0".into(), -40));
    assert_eq!(samples::spell(11.), ("B-2".into(), 0));
    assert_eq!(samples::length(0.05), "50 ms");
    assert_eq!(samples::length(75.), "1:15");
}
