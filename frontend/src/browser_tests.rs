// SPDX-License-Identifier: GPL-3.0-or-later
use super::*;
use crate::{
    board::{ARRANGE, BROWSER, DEVICES, STEPS},
    kit::checks::project,
    shell::{
        Shell,
        checks::{click, drag, save, spot},
    },
};

fn folder(name: &str) -> String {
    let root = std::env::temp_dir().join(format!("magda-browser-{name}-{}", std::process::id()));
    let _ = std::fs::remove_dir_all(&root);
    for file in [
        "Kicks/Kick 01 Deep.wav",
        "Kicks/Kick 02 Oak.wav",
        "Kicks/Kick 03 Felt.wav",
        "Loops/Break_174bpm.wav",
        "Snares/Snare Tight.wav",
        "Snares/Snare Wide.wav",
    ] {
        let file = root.join(file);
        std::fs::create_dir_all(file.parent().unwrap()).unwrap();
        std::fs::write(file, "").unwrap();
    }
    root.to_string_lossy().into_owned()
}
fn tick(a: &mut Shell) -> V {
    a.event(json!({"kind":"tick","transport":{"positionBeats":0.0,"playing":false}}))
}
/// Tick until the Browser shows a row with this name, and answer the row.
fn row(a: &mut Shell, name: &str) -> String {
    for _ in 0..400 {
        let lines = &a.at(Some(BROWSER)).browser.lines;
        let named = |l: &Line| l.path().is_some_and(|p| stem(title(p)) == name);
        if let Some(i) = lines.iter().position(named) {
            tick(a);
            return format!("bwRow{i}");
        }
        tick(a);
        std::thread::sleep(Duration::from_millis(5));
    }
    panic!("no row {name}: {:?}", a.at(Some(BROWSER)).browser.lines)
}
fn open(root: &str) -> Shell {
    let mut a = Shell::new();
    a.event(project());
    let mut asked = vec![a.event(json!({"kind":"size","width":1920,"height":1080}))];
    for _ in 0..6 {
        asked.push(tick(&mut a));
    }
    assert!(asked.iter().any(|r| r["args"]["mode"] == "places"));
    a.event(json!({"kind":"places","favorites":[root],"folder":"","music":"","home":"","drives":["D:\\"]}));
    a
}
fn know(a: &mut Shell, path: &str, seconds: f64) {
    let peaks: Vec<i64> = (0..200).map(|i| 250 - i).collect();
    a.event(json!({"kind":"samples","items":[{"path":path,"seconds":seconds,"peaks":peaks,"rate":48000,"channels":2,"note":36.0}]}));
}
/// A point in Arrange on the row of a track, or below them all.
fn lane(a: &mut Shell, track: Option<i64>, beat: f64) -> (i32, i32) {
    let (dx, dy) = a.local(Some(ARRANGE));
    let w = a.at(Some(ARRANGE));
    let layout = w.row_layout();
    let y = match track {
        Some(k) => {
            let on = |r: &&lane_layout::Row| {
                r.track
                    .is_some_and(|i| id(&w.model["tracks"][i]["id"]) == k)
            };
            let r = layout.list.iter().find(on).unwrap();
            r.y + r.h / 2
        }
        None => layout.list.last().map_or(200, |r| r.y + r.h + 20),
    };
    (w.at(beat) as i32 + 2 + dx, y + dy)
}

#[test]
fn a_sound_is_heard_when_pressed_and_dragged_onto_a_track() {
    let root = folder("drag");
    let mut a = open(&root);
    let top = row(&mut a, root.rsplit(['/', '\\']).next().unwrap());
    click(&mut a, Some(BROWSER), &top);
    let kicks = row(&mut a, "Kicks");
    click(&mut a, Some(BROWSER), &kicks);
    let kick = row(&mut a, "Kick 02 Oak");
    let from = spot(&mut a, Some(BROWSER), &kick);
    let heard = a.event(json!({"kind":"down","x":from.0,"y":from.1,"count":1}));
    assert_eq!(heard["op"], "workspace.media");
    assert_eq!(heard["args"]["mode"], "play");
    let path = s(&heard["args"]["path"]).to_owned();
    assert!(path.ends_with("Kick 02 Oak.wav"), "{path}");
    a.event(json!({"kind":"preview","duration":0.5}));
    a.event(json!({"kind":"up","x":from.0,"y":from.1}));
    know(&mut a, &path, 0.5);
    save(&mut a, "BrowserSounds");

    let to = lane(&mut a, Some(1), 20.);
    a.event(json!({"kind":"down","x":from.0,"y":from.1,"count":1}));
    a.event(json!({"kind":"drag","x":from.0+20,"y":from.1}));
    a.event(json!({"kind":"drag","x":to.0,"y":to.1}));
    save(&mut a, "BrowserDrag");
    assert!(
        a.at(None)
            .board
            .chip
            .as_ref()
            .unwrap()
            .0
            .starts_with("Kick 02 Oak")
    );
    let reply = a.event(json!({"kind":"up","x":to.0,"y":to.1}));
    assert_eq!(reply["op"], "workspace.steps");
    let steps = &reply["args"]["steps"];
    assert_eq!(steps[0]["method"], "clips.loadSample");
    assert_eq!(steps[0]["params"]["samplePath"], path);
    assert_eq!(
        steps[0]["params"]["placement"],
        json!({"view":"arrangement","trackId":1,"startBeat":20.0})
    );
    assert!(a.at(None).board.chip.is_none());
    assert_eq!(
        a.at(Some(BROWSER)).browser.keep.recent,
        std::slice::from_ref(&path)
    );

    // Below the last track it makes one.
    let kick = row(&mut a, "Kick 02 Oak");
    let from = spot(&mut a, Some(BROWSER), &kick);
    a.at(Some(ARRANGE)).scroll = 10_000;
    let most = a.at(Some(ARRANGE)).row_layout().max;
    a.at(Some(ARRANGE)).scroll = most;
    let to = lane(&mut a, None, 8.);
    let reply = drag(&mut a, from, to, 1);
    assert_eq!(reply["args"]["steps"][0]["method"], "tracks.create");
    assert_eq!(
        reply["args"]["steps"][1]["params"]["placement"]["trackId"],
        json!({"$ref":"0.id"})
    );
    // Escape on the way lets it go.
    a.event(json!({"kind":"down","x":from.0,"y":from.1,"count":1}));
    a.event(json!({"kind":"drag","x":to.0,"y":to.1}));
    a.event(json!({"kind":"key","key":"escape"}));
    let reply = a.event(json!({"kind":"up","x":to.0,"y":to.1}));
    assert!(reply["op"].is_null(), "{reply}");
    std::fs::remove_dir_all(root).unwrap();
}
#[test]
fn search_finds_sounds_in_every_folder_and_keys_walk_them() {
    let root = folder("search");
    let mut a = open(&root);
    for _ in 0..400 {
        if a.at(Some(BROWSER)).browser.index.is_some() {
            break;
        }
        tick(&mut a);
        std::thread::sleep(Duration::from_millis(5));
    }
    a.event(json!({"kind":"key","key":"f","ctrl":true}));
    for c in "snare".chars() {
        let reply = a.event(json!({"kind":"key","key":c.to_string(),"text":c.to_string()}));
        assert!(reply["op"].is_null(), "{c} reached a shortcut: {reply}");
    }
    let names = |a: &mut Shell| -> Vec<String> {
        let lines = &a.at(Some(BROWSER)).browser.lines;
        lines
            .iter()
            .filter_map(Line::path)
            .map(|p| stem(title(p)).to_owned())
            .collect()
    };
    assert_eq!(names(&mut a), ["Snare Tight", "Snare Wide"]);
    let heard = a.event(json!({"kind":"key","key":"cursor down"}));
    assert!(s(&heard["args"]["path"]).ends_with("Snare Wide.wav"));
    save(&mut a, "BrowserSearch");
    // Return adds it at the playhead, on a new track because this one plays pads.
    let added = a.event(json!({"kind":"key","key":"return"}));
    let first = if added["op"] == "workspace.pad" {
        added["args"]["path"].clone()
    } else {
        added["args"]["steps"][0]["params"]["samplePath"].clone()
    };
    assert!(s(&first).ends_with("Snare Wide.wav"), "{added}");
    a.event(json!({"kind":"key","key":"escape"}));
    a.event(json!({"kind":"key","key":"escape"}));
    click(&mut a, Some(BROWSER), "bwChip0");
    assert_eq!(names(&mut a).len(), 3);
    std::fs::remove_dir_all(root).unwrap();
}
#[test]
fn a_loop_is_fitted_to_the_song_unless_switched_off() {
    let path = "D:/Loops/Break_174bpm.wav";
    let mut w = Workspace::new();
    w.event(project());
    w.sounds
        .receive(&mut json!([{"path":path,"seconds":16. * 60. / 174.}]));
    let files = [path.to_owned()];
    let reply = w.on_lane(1, &files, 4.);
    let steps = &reply["args"]["steps"];
    assert_eq!(steps[1]["method"], "clips.updateAudio");
    assert_eq!(steps[1]["params"]["sourceBpm"], 174.);
    assert_eq!(steps[2]["params"]["lengthBeats"], 16.);
    w.browser.learn(false);
    let reply = w.on_lane(1, &files, 4.);
    assert_eq!(reply["args"]["steps"][1]["method"], "selection.set");
}
#[test]
fn devices_list_by_maker_and_drop_on_tracks() {
    let root = folder("devices");
    let mut a = open(&root);
    click(&mut a, Some(BROWSER), "bwTab1");
    let mut asked = V::Null;
    for _ in 0..5 {
        let reply = tick(&mut a);
        if reply["op"] == "devices.catalog" {
            asked = reply;
        }
    }
    assert_eq!(asked["op"], "devices.catalog");
    let device = |id: &str, name: &str, maker: &str, format: &str, instrument: bool| json!({"catalogId":id,"name":name,"manufacturer":maker,"format":format,"instrument":instrument,"type":if instrument {"instrument"} else {"effect"},"category":"","description":"Plays notes"});
    a.event(json!({"kind":"reply","op":"devices.catalog","value":[
        device("s2","Serum 2","Xfer Records","VST3",true),
        device("sampler","Sampler","","internal",true),
        device("q4","Pro-Q 4","FabFilter","VST3",false)]}));
    assert!(!a.at(Some(BROWSER)).dialog());
    assert_eq!(
        a.at(Some(BROWSER)).browser.lines,
        [
            Line::Cap("MAGDA".into()),
            Line::Device(1),
            Line::Cap("XFER RECORDS".into()),
            Line::Device(0)
        ]
    );
    save(&mut a, "BrowserDevices");
    let from = spot(&mut a, Some(BROWSER), "bwRow3");
    let (x, y) = lane(&mut a, Some(1), 4.);
    let reply = drag(&mut a, from, (x, y), 1);
    assert_eq!(reply["op"], "devices.add");
    assert_eq!(reply["args"], json!({"trackId":1,"catalogId":"s2"}));
    std::fs::remove_dir_all(root).unwrap();
}
#[test]
fn files_from_explorer_land_and_folders_become_places() {
    let root = folder("outside");
    let mut a = open(&root);
    let (x, y) = lane(&mut a, Some(1), 8.);
    let files = json!(["D:/a.wav", "D:/b.wav", "D:/notes.txt"]);
    a.event(json!({"kind":"dragover","x":x,"y":y,"paths":files}));
    assert!(a.at(None).board.chip.is_some());
    a.event(json!({"kind":"dragout"}));
    assert!(a.at(None).board.chip.is_none());
    let reply = a.event(json!({"kind":"drop","x":x,"y":y,"paths":files}));
    let steps = rows(&reply["args"]["steps"]);
    let loads = steps.iter().filter(|s| s["method"] == "clips.loadSample");
    assert_eq!(loads.count(), 2);
    let (bx, by, bw, bh) = a.body(BROWSER).unwrap();
    let dir = PathBuf::from(&root)
        .join("Loops")
        .to_string_lossy()
        .into_owned();
    a.event(json!({"kind":"drop","x":bx+bw/2,"y":by+bh/2,"paths":[dir]}));
    assert_eq!(a.at(Some(BROWSER)).browser.places, [root.clone(), dir]);
    row(&mut a, "Break_174bpm");
    std::fs::remove_dir_all(root).unwrap();
}
#[test]
fn an_older_layout_gains_the_browser_once() {
    let old = json!({"split":"h","at":0.6,"a":{"tabs":[ARRANGE],"active":0},"b":{"tabs":[DEVICES],"active":0}});
    let mut a = Shell::new();
    a.event(json!({"kind":"dock","layout":old}));
    a.event(project());
    let stored = a.event(json!({"kind":"size","width":1600,"height":900}))["dock"].clone();
    assert_eq!(stored["browser"], true);
    assert!(a.body(BROWSER).is_some());
    let closed = click(&mut a, None, "winBrowser")["dock"].clone();
    assert!(a.body(BROWSER).is_none());
    let mut b = Shell::new();
    b.event(json!({"kind":"dock","layout":closed}));
    b.event(project());
    b.event(json!({"kind":"size","width":1600,"height":900}));
    assert!(b.body(BROWSER).is_none());
    b.event(json!({"kind":"act","name":"none"}));
    b.event(json!({"kind":"key","key":"f12"}));
    assert!(b.body(BROWSER).is_some() && b.at(Some(BROWSER)).browser.typing());
}
#[test]
fn what_it_remembers_reads_back() {
    let keep = Store {
        places: Some(vec!["D:/Sounds".into()]),
        starred: vec!["D:/a.wav".into()],
        recent: vec![],
        auto: false,
        fit: false,
        gain: 45,
    };
    assert_eq!(Store::read(&keep.json()), keep);
    assert_eq!(Store::read(&V::Null), Store::default());
    assert_eq!(Store::read(&Store::default().json()), Store::default());
}

fn steps_window() -> Shell {
    let mut a = Shell::new();
    a.event(json!({"kind":"dock","layout":{"browser":true,"tabs":[STEPS],"active":0}}));
    a.event(project());
    a.event(json!({"kind":"size","width":1300,"height":620}));
    a
}
#[test]
fn a_drum_track_has_a_row_of_steps_for_each_sound() {
    let mut a = steps_window();
    save(&mut a, "StepsRack");
    let w = a.at(Some(STEPS));
    assert!(w.beat_grid().is_some());
    let at = |a: &mut Shell, name: &str| spot(a, Some(STEPS), name);
    // Dragging across four steps paints them in one edit.
    let (from, to) = (at(&mut a, "beatStep2_0"), at(&mut a, "beatStep2_3"));
    a.event(json!({"kind":"down","x":from.0,"y":from.1,"count":1}));
    a.event(json!({"kind":"drag","x":to.0,"y":to.1}));
    save(&mut a, "StepsPaint");
    let reply = a.event(json!({"kind":"up","x":to.0,"y":to.1}));
    let events = rows(&reply["args"]["events"]);
    let beats: Vec<f64> = events.iter().map(|e| n(&e["beat"])).collect();
    assert_eq!(beats, [0., 0.25, 0.5, 0.75], "{reply}");
    assert!(events.iter().all(|e| e["note"] == 26));
    // Each one rings until the next, and the last for the whole sound.
    assert_eq!(events[0]["lengthBeats"], 0.25);
    assert!(n(&events[3]["lengthBeats"]) > 1.);
    assert!(!a.at(Some(STEPS)).status.contains("cancel"));
    // The wheel over the level changes it by a decibel.
    let (x, y) = at(&mut a, "beatLevel2");
    let reply = a.event(json!({"kind":"wheel","x":x,"y":y,"dy":0.2}));
    assert_eq!(reply["op"], "pads.update");
    assert_eq!(reply["args"]["levelDb"], -2.5);
    let muted = click(&mut a, Some(STEPS), "beatMute0");
    assert_eq!(muted["args"]["muted"], true);
    // A press on a name plays it.
    let (x, y) = at(&mut a, "beatPad1");
    let reply = a.event(json!({"kind":"down","x":x,"y":y,"count":1}));
    assert_eq!(reply["audition"]["notes"], json!([[25, 100]]));
    let reply = a.event(json!({"kind":"up","x":x,"y":y}));
    assert_eq!(reply["audition"]["notes"], json!([]));
}
#[test]
fn steps_are_erased_by_a_second_click_and_written_to_a_new_clip_when_there_is_none() {
    let mut v = project();
    for c in v["clips"].as_array_mut().unwrap() {
        if c["trackId"] == 8 {
            c["midiEvents"] = json!([{"type":"note","id":5,"beat":1.0,"note":24,"velocity":90,"lengthBeats":2.0}]);
        }
    }
    let mut a = steps_window();
    v["revision"] = json!(8);
    a.event(v.clone());
    let reply = click(&mut a, Some(STEPS), "beatStep0_4");
    assert_eq!(reply["op"], "clips.deleteMidiEvents");
    assert_eq!(reply["args"]["eventIds"], json!([5]));
    // A new hit under a ringing one ends it.
    a.event({
        v["revision"] = json!(9);
        v.clone()
    });
    let reply = click(&mut a, Some(STEPS), "beatStep0_6");
    assert_eq!(reply["op"], "workspace.steps");
    assert_eq!(
        reply["args"]["steps"][0]["params"]["events"][0]["lengthBeats"],
        0.5
    );
    v["clips"]
        .as_array_mut()
        .unwrap()
        .retain(|c| c["trackId"] != 8);
    v["revision"] = json!(10);
    a.event(v);
    let reply = click(&mut a, Some(STEPS), "beatStep0_0");
    assert_eq!(reply["args"]["steps"][0]["method"], "clips.createMidi");
    assert_eq!(
        reply["args"]["steps"][0]["params"]["placement"]["trackId"],
        8
    );
}
