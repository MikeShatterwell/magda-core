// SPDX-License-Identifier: GPL-3.0-or-later
use super::*;
use crate::tests::{analysis_packet, example, sound_frame};

pub(crate) fn shell(w: i32, h: i32) -> Shell {
    let mut a = Shell::new();
    a.event(example());
    a.event(json!({"kind":"size","width":w,"height":h}));
    a.render().unwrap();
    a
}
/// Centre of a control in frame coordinates.
pub(crate) fn spot(a: &mut Shell, region: Region, name: &str) -> (i32, i32) {
    let (dx, dy) = a.local(region);
    let (x, y, w, h) = a
        .at(region)
        .area(name)
        .unwrap_or_else(|| panic!("missing {name}"));
    (x + dx + w / 2, y + dy + h / 2)
}
pub(crate) fn drag(a: &mut Shell, (x, y): (i32, i32), (tx, ty): (i32, i32), count: i32) -> V {
    a.event(json!({"kind":"down","x":x,"y":y,"count":count}));
    if (x, y) != (tx, ty) {
        a.event(json!({"kind":"drag","x":(x+tx)/2,"y":(y+ty)/2}));
        a.event(json!({"kind":"drag","x":tx,"y":ty}));
    }
    a.event(json!({"kind":"up","x":tx,"y":ty}))
}
pub(crate) fn click(a: &mut Shell, region: Region, name: &str) -> V {
    let p = spot(a, region, name);
    drag(a, p, p, 1)
}
fn head(a: &Shell, kind: usize) -> Bounds {
    a.chrome
        .board
        .heads
        .iter()
        .find(|h| h.kind() == kind)
        .unwrap()
        .area
}
pub(crate) fn save(a: &mut Shell, name: &str) {
    for region in [None]
        .into_iter()
        .chain(a.fed.clone().into_iter().map(Some))
    {
        let found = a.at(region).doc.diagnostics();
        assert!(found.is_empty(), "{region:?} {:?}", found.first());
    }
    let (w, h) = a.size();
    let mut rgba = a.render().unwrap().to_vec();
    assert!(rgba.chunks_exact(4).all(|p| p[3] == 255));
    let Ok(dir) = std::env::var("MAGDA_RUST_SNAPSHOTS") else {
        return;
    };
    for p in rgba.chunks_exact_mut(4) {
        p.swap(0, 2);
    }
    let file = std::fs::File::create(format!("{dir}/{name}.png")).unwrap();
    let mut enc = png::Encoder::new(file, w as u32, h as u32);
    enc.set_color(png::ColorType::Rgba);
    enc.write_header().unwrap().write_image_data(&rgba).unwrap();
}
fn play(a: &mut Shell, count: usize) {
    for i in 0..count {
        a.event(sound_frame(i));
    }
}

#[test]
fn the_size_message_carries_a_scale_and_an_older_host_is_one_to_one() {
    let mut a = shell(1280, 760);
    assert_eq!(a.scale, 1.);
    let reply = a.event(json!({"kind":"size","width":1280,"height":760,"scale":1.5}));
    assert_eq!(a.scale, 1.5);
    // The frame scale the host is told is the one the frame is drawn at.
    assert_eq!(reply["scale"], 1.0);
    assert_eq!(a.render().unwrap().len(), 1280 * 760 * 4);
    for unusable in [json!("wide"), json!(0), json!(64), V::Null] {
        a.event(json!({"kind":"size","width":1280,"height":760,"scale":unusable}));
        assert_eq!(a.scale, 1.);
    }
}
#[test]
fn every_track_header_opens_what_it_plays() {
    let mut a = shell(1920, 1080);
    let mut v = example();
    let device = |track: i64, k: i64, name: &str, format: &str, instrument: bool| {
        json!({"name":name,"format":format,"instrument":instrument,"trackId":track,
            "devicePath":{"trackId":track,"topLevelDeviceId":k,"steps":[]}})
    };
    v["devices"] = json!([
        device(0, 1, "Pro-Q 4", "VST3", false),
        device(0, 2, "Serum 2", "VST3", true),
        device(1, 3, "Poly Synth", "internal", true),
        device(2, 4, "Drum Grid", "internal", true),
        device(4, 5, "ValhallaRoom", "VST3", false),
        device(5, 6, "Tape", "VST3", false),
        device(5, 7, "Echo", "VST3", false),
    ]);
    v["pads"] = json!([{"gridPath":v["devices"][3]["devicePath"],"index":0,"name":"Kick","populated":true}]);
    v["tracks"][7]["sourceTrack"] = json!(0);
    v["tracks"][8]["type"] = json!("separator");
    let clip = |k: i64, start: i64| {
        json!({"id":k,"name":format!("Rain {k}"),"trackId":3,"type":"audio","view":"arrangement",
            "startBeat":start,"lengthBeats":4,"audio":{"source":{"path":"D:/Rain.wav"},"sourceLengthSeconds":4}})
    };
    v["clips"]
        .as_array_mut()
        .unwrap()
        .extend([clip(90, 40), clip(91, 0)]);
    a.event(v.clone());
    save(&mut a, "SourceKeys");

    let vst = click(&mut a, Some(ARRANGE), "source0");
    assert_eq!(vst["op"], "devices.openEditor");
    assert_eq!(vst["args"]["devicePath"]["topLevelDeviceId"], 2);
    let output = click(&mut a, Some(ARRANGE), "source7");
    assert_eq!(output["args"]["devicePath"]["topLevelDeviceId"], 2);
    let effect = click(&mut a, Some(ARRANGE), "source4");
    assert_eq!(effect["args"]["devicePath"]["topLevelDeviceId"], 5);
    assert!(a.at(Some(ARRANGE)).area("source8").is_none());
    let label = a.panes[&ARRANGE].source_label(5);
    assert!(label.ends_with("Show 2 effects"), "{label}");

    // The sample under the playhead opens, not the first one listed.
    let sample = click(&mut a, Some(ARRANGE), "source3");
    assert_eq!(sample["args"]["clipId"], 91);
    assert_eq!(a.panes[&ARRANGE].wave.clip, Some(91));
    save(&mut a, "SourceSample");
    a.event(json!({"kind":"key","key":"escape"}));

    // MAGDA's own instruments open in Devices once their track is selected.
    let mut select = |a: &mut Shell, track: i64| {
        v["selection"] = json!({"trackId":track});
        v["revision"] = json!(id(&v["revision"]) + 1);
        a.event(v.clone())
    };
    assert_eq!(
        click(&mut a, Some(ARRANGE), "source1")["args"]["trackId"],
        1
    );
    assert_eq!(select(&mut a, 1)["op"], "devices.listParameters");
    assert!(a.panes[&DEVICES].rack.panel.open);
    assert_eq!(
        click(&mut a, Some(ARRANGE), "source2")["args"]["trackId"],
        2
    );
    assert_eq!(select(&mut a, 2)["op"], "workspace.media");
    assert!(a.panes[&DEVICES].kit.open);
    save(&mut a, "SourcePads");

    // An empty track offers instruments for itself, not for the old selection.
    assert_eq!(
        click(&mut a, Some(ARRANGE), "source6")["args"]["trackId"],
        6
    );
    assert_eq!(select(&mut a, 6)["op"], "devices.catalog");
    assert_eq!(a.panes[&ARRANGE].gallery.track, Some(6));
}
#[test]
fn track_headers_name_the_source_when_they_are_wide() {
    let mut a = shell(1920, 1080);
    let mut v = example();
    v["leftWidth"] = json!(340);
    v["devices"][0]["instrument"] = json!(true);
    a.event(v);
    save(&mut a, "SourceNames");
}

#[test]
fn the_first_layout_shows_the_song_and_its_sound_together() {
    let mut a = shell(1920, 1080);
    assert_eq!(
        a.visible().iter().map(|v| v.0).collect::<Vec<_>>(),
        [BROWSER, ARRANGE, SOUND, MIXER, CHAIN]
    );
    play(&mut a, 60);
    save(&mut a, "DockOverview");
    // No view selector is left in the frame.
    for i in 0..PAGES.len() {
        assert!(a.chrome.area(&format!("page{i}")).is_none());
    }
    for (w, h) in [(1280, 760), (640, 410)] {
        a.event(json!({"kind":"size","width":w,"height":h}));
        save(&mut a, &format!("Dock{w}"));
        for name in ["play", "tempo", "winMenu", "winMore", "save"] {
            assert!(a.chrome.visible_control(name), "{name} at {w}");
        }
    }
}
#[test]
fn a_title_dragged_to_an_edge_splits_and_to_the_middle_stacks() {
    let mut a = shell(1920, 1080);
    let from = spot(&mut a, None, "winTab2");
    let (x, y, w, h) = head(&a, ARRANGE);
    a.event(json!({"kind":"down","x":from.0,"y":from.1,"count":1}));
    a.event(json!({"kind":"drag","x":x+w/2,"y":y+h/2}));
    a.event(json!({"kind":"drag","x":x+w-40,"y":y+h/2}));
    assert_eq!(a.drop.unwrap().side, Side::Right);
    save(&mut a, "DockDrag");
    let reply = a.event(json!({"kind":"up","x":x+w-40,"y":y+h/2}));
    assert!(reply["dock"].is_object());
    assert_eq!(head(&a, MIXER).1, head(&a, ARRANGE).1);
    assert!(head(&a, MIXER).0 > head(&a, ARRANGE).0);
    // The device chain took the space the mixer left.
    assert!(head(&a, CHAIN).2 > 1450);

    let from = spot(&mut a, None, "winTab10");
    let (x, y, w, h) = head(&a, SOUND);
    drag(&mut a, from, (x + w / 2, y + h / 2), 1);
    assert!(!a.fed.contains(&SOUND));
    assert_eq!(a.chrome.board.heads.last().unwrap().tabs, [SOUND, CHAIN]);
    click(&mut a, None, "winTab8");
    assert!(a.fed.contains(&SOUND) && !a.fed.contains(&CHAIN));

    // Dropped where it already is, or cancelled, nothing moves.
    let tree = a.tree.clone();
    let from = spot(&mut a, None, "winTab0");
    let (x, y, w, h) = head(&a, ARRANGE);
    drag(&mut a, from, (x + w / 2, y + h / 2), 1);
    a.event(json!({"kind":"down","x":from.0,"y":from.1,"count":1}));
    a.event(json!({"kind":"drag","x":1900,"y":500}));
    a.event(json!({"kind":"key","key":"escape"}));
    a.event(json!({"kind":"up","x":1900,"y":500}));
    assert_eq!(a.tree, tree);
}
#[test]
fn splitters_resize_and_the_layout_is_stored_once_released() {
    let mut a = shell(1920, 1080);
    let bars = a.chrome.board.bars.iter();
    let inner = bars.filter(|b| b.across && b.area.0 > 900).map(|b| b.area);
    let (x, y, _, h) = { inner }.next().unwrap();
    let wide = head(&a, SOUND).2;
    a.event(json!({"kind":"down","x":x+3,"y":y+h/2,"count":1}));
    let held = a.event(json!({"kind":"drag","x":x-197,"y":y+h/2}));
    assert!(held["dock"].is_null());
    let stored = a.event(json!({"kind":"up","x":x-197,"y":y+h/2}))["dock"].clone();
    assert!((head(&a, SOUND).2 - wide - 200).abs() < 4);
    assert!(a.event(json!({"kind":"move","x":300,"y":300}))["dock"].is_null());

    let mut b = Shell::new();
    b.event(json!({"kind":"dock","layout":stored}));
    b.event(example());
    b.event(json!({"kind":"size","width":1920,"height":1080}));
    // The file rounds shares to a thousandth.
    assert!((head(&b, SOUND).2 - head(&a, SOUND).2).abs() < 3);
}
#[test]
fn windows_open_close_maximize_and_pop_out() {
    let mut a = shell(1600, 900);
    click(&mut a, None, "winMenu");
    save(&mut a, "DockWindows");
    click(&mut a, None, "winShow3");
    assert_eq!(a.focus, NOTES);
    assert!(a.chrome.board.menu == 0 && a.fed.contains(&NOTES));
    save(&mut a, "DockNotes");
    click(&mut a, None, "winMore");
    save(&mut a, "DockMore");
    assert_eq!(click(&mut a, None, "history")["args"]["mode"], "history");

    let p = spot(&mut a, None, "winTab0");
    drag(&mut a, p, p, 2);
    assert_eq!(a.visible().len(), 1);
    drag(&mut a, spot(&mut shell(1600, 900), None, "winTab0"), p, 2);
    let p = spot(&mut a, None, "winTab0");
    if a.maximized.is_some() {
        drag(&mut a, p, p, 2);
    }
    assert!(a.visible().len() > 2);

    let out = click(&mut a, None, "winPop8");
    assert_eq!(out["op"], "workspace.detach");
    assert_eq!(out["args"]["page"], SOUND);
    assert!(!a.tree.as_ref().unwrap().has(SOUND));

    let mut own = Shell::new();
    own.event(example());
    own.event(json!({"kind":"detached","page":SOUND}));
    own.event(json!({"kind":"size","width":900,"height":600}));
    assert_eq!(own.visible().len(), 1);
    assert!(own.event(json!({"kind":"move","x":3,"y":3}))["dock"].is_null());
    save(&mut own, "DockOwnWindow");

    while let Some(k) = a.visible().first().map(|v| v.0) {
        click(&mut a, None, &format!("winClose{k}"));
    }
    save(&mut a, "DockEmpty");
    click(&mut a, None, "winShow0");
    assert_eq!(a.visible().len(), 1);
}
#[test]
fn every_action_reaches_the_window_that_owns_it() {
    let mut a = shell(1920, 1080);
    // A clip opened from the arrangement brings the piano roll up beside it.
    let p = spot(&mut a, Some(ARRANGE), "clip13");
    let reply = drag(&mut a, p, p, 2);
    assert_eq!(reply["op"], "selection.set");
    assert_eq!(a.focus, NOTES);
    assert!(a.fed.contains(&ARRANGE));
    let mut next = example();
    next["selection"] = json!({"clipId":13});
    a.event(next);
    assert_eq!(a.panes[&NOTES].clip, 13);
    let note = spot(&mut a, Some(NOTES), "note1");
    let edit = drag(&mut a, note, (note.0 + 48, note.1), 1);
    assert_eq!(edit["op"], "clips.updateMidiEvents");
    assert_eq!(edit["args"]["clipId"], 13);

    a.event(json!({"kind":"key","key":"f3"}));
    assert_eq!(click(&mut a, Some(MIXER), "mute3")["args"]["trackId"], 3);
    assert_eq!(click(&mut a, None, "play")["op"], "transport.play");
    for (key, kind) in [("f1", 1), ("v", SOUND), ("a", AUTOMATION), ("f2", ARRANGE)] {
        a.event(json!({"kind":"key","key":key}));
        assert_eq!(a.focus, kind, "{key}");
        assert!(a.fed.contains(&kind));
    }
    // Replies return to the window that asked.
    a.event(json!({"kind":"key","key":"f3"}));
    a.event(json!({"kind":"key","key":"f8"}));
    a.event(json!({"kind":"reply","op":"devices.catalog","value":[]}));
    assert_eq!(a.dialog, Some(MIXER));
    save(&mut a, "DockGallery");
    a.event(json!({"kind":"key","key":"escape"}));
    assert_eq!(a.dialog, None);
    let menu = json!([{"id":337,"title":"Automation","group":"View"},{"id":305,"title":"Device chain","group":"View"}]);
    a.event(json!({"kind":"menu","entries":menu}));
    save(&mut a, "DockCommands");
    a.event(json!({"kind":"key","key":"return"}));
    assert_eq!(a.focus, AUTOMATION);
    assert!(a.chrome.editing.is_none());
}
#[test]
fn a_context_menu_too_tall_for_its_window_keeps_every_option() {
    let mut a = shell(1280, 760);
    let (x, y) = spot(&mut a, Some(ARRANGE), "clip12");
    for h in [760, 420] {
        a.event(json!({"kind":"size","width":1280,"height":h}));
        a.event(json!({"kind":"down","x":x,"y":y,"right":true}));
        let region = a.region(x, y);
        let name = "context_deleteclip";
        let p = spot(&mut a, region, name);
        assert!(p.0 > 0 && p.1 > 0 && p.1 < h, "{p:?} at {h}");
        save(&mut a, &format!("DockContext{h}"));
        a.event(json!({"kind":"key","key":"escape"}));
        assert_eq!(a.dialog, None);
    }
}
/// MAGDA_SCROLL_MODEL may name a snapshot packet of a real project.
#[test]
#[ignore]
fn measure_editing_frames() {
    use std::time::Instant;
    let model = std::env::var("MAGDA_SCROLL_MODEL").map_or_else(
        |_| example(),
        |path| serde_json::from_slice(&std::fs::read(path).unwrap()).unwrap(),
    );
    for (w, h) in [(1920, 1080), (2560, 1400)] {
        let mut a = Shell::new();
        a.event(model.clone());
        a.event(json!({"kind":"size","width":w,"height":h}));
        a.render().unwrap();
        let (x, y, bw, bh) = a.body(ARRANGE).unwrap();
        let (cx, cy) = (x + bw / 2, y + bh / 2);
        let back = |i: i32| if i / 20 % 2 == 0 { -1. } else { 1. };
        let gestures: [(&str, &dyn Fn(i32) -> V); 7] = [
            ("tick", &|_| V::Null),
            (
                "rows",
                &|i| json!({"kind":"wheel","dy":0.15*back(i),"x":cx,"y":cy}),
            ),
            (
                "time",
                &|i| json!({"kind":"wheel","dx":0.15*back(i),"dy":0,"x":cx,"y":cy}),
            ),
            (
                "zoom",
                &|i| json!({"kind":"wheel","dy":0.05*back(i),"ctrl":true,"x":cx,"y":cy}),
            ),
            (
                "hover",
                &|i| json!({"kind":"move","x":cx-200+i*3,"y":cy-60+i%120}),
            ),
            (
                "marquee",
                &|i| json!({"kind":if i==0 {"down"} else {"drag"},"x":cx+i,"y":y+bh-60-i,"count":1}),
            ),
            ("snapshot", &|i| {
                // The host leaves out notes and samples that did not change.
                let mut m = model.clone();
                m["revision"] = json!(100 + i);
                m["transport"] = json!({"playing":true,"positionBeats":8. + i as f64 * 0.04});
                for c in m["clips"].as_array_mut().unwrap() {
                    let c = c.as_object_mut().unwrap();
                    if c.remove("notes").is_some() {
                        c.remove("midiEvents");
                        c.insert("retainMidi".into(), json!(true));
                    }
                    if c.remove("peaks").is_some() {
                        c.retain(|k, _| k == "id");
                        c.insert("retain".into(), json!(true));
                    }
                }
                m
            }),
        ];
        println!("{w}x{h} windows {:?}", a.visible());
        for (name, packet) in gestures {
            let mut spent: Vec<u128> = vec![];
            for i in 0..120 {
                let mut tick = sound_frame(90 + i as usize);
                tick["transport"] = json!({"playing":true,"positionBeats":8. + i as f64 * 0.04});
                let e = packet(i);
                let at = Instant::now();
                a.event(tick);
                if !e.is_null() {
                    a.event(e);
                }
                a.render().unwrap();
                spent.push(at.elapsed().as_micros());
            }
            a.event(json!({"kind":"key","key":"escape"}));
            spent.sort_unstable();
            println!(
                "{w}x{h} {name:9} median {} p95 {} worst {}",
                spent[60], spent[114], spent[119]
            );
        }
    }
}
#[test]
fn tilde_fills_the_workspace_with_the_focused_window() {
    let mut a = shell(1600, 900);
    let before = a.visible().len();
    a.focus = MIXER;
    a.event(json!({"kind":"key","key":"`","text":"`"}));
    assert_eq!(a.maximized, Some(MIXER));
    assert_eq!(a.visible().len(), 1);
    a.event(json!({"kind":"key","key":"`","text":"~","shift":true}));
    assert!(a.maximized.is_none());
    assert_eq!(a.visible().len(), before);
}
#[test]
fn keyboard_and_screen_reader_reach_every_window() {
    let mut a = shell(1920, 1080);
    let all = a.event(json!({"kind":"accessibility"}));
    let items = rows(&all["controls"]).to_vec();
    let find = |name: &str| items.iter().find(|v| v["id"] == name).cloned();
    assert!(find("play").is_some() && find("winClose8").is_some());
    let mute = find("2~mute3").unwrap();
    let (x, y, w, h) = a.body(MIXER).unwrap();
    assert!(inside(
        (x, y, w, h),
        id(&mute["x"]) as i32,
        id(&mute["y"]) as i32
    ));
    let press = a.event(json!({"kind":"accessPress","control":mute}));
    assert_eq!(press["op"], "tracks.update");
    assert_eq!(press["args"]["trackId"], 3);

    let tab = json!({"kind":"key","key":"tab","ctrl":true});
    let mut seen = BTreeSet::new();
    for _ in 0..5 {
        a.event(tab.clone());
        let held: Vec<_> = a
            .fed
            .iter()
            .filter(|k| a.panes[k].nav.current.is_some())
            .copied()
            .collect();
        assert!(held.len() + usize::from(a.chrome.nav.current.is_some()) == 1);
        seen.insert(held.first().copied());
    }
    assert_eq!(seen.len(), 5);
}
#[test]
fn stored_and_preset_layouts_replace_the_tree() {
    let mut a = shell(1600, 900);
    for (i, name) in PRESETS.iter().enumerate() {
        click(&mut a, None, "winMenu");
        click(&mut a, None, &format!("winPreset{i}"));
        play(&mut a, 40);
        save(&mut a, &format!("Layout{name}"));
    }
    a.event(json!({"kind":"studio","mode":"layouts","entries":[
        {"page":2,"headers":true,"inspector":false,"lower":true,"left":234,"right":245,"bottom":168},
        {"page":0,"windows":board::preset(4,true).json(),"headers":true,"inspector":true,"lower":false,"left":234,"right":245,"bottom":168},null]}));
    save(&mut a, "DockLayouts");
    let stored = click(&mut a, None, "studioSave2");
    assert!(stored["args"]["layout"]["windows"]["split"].is_string());
    assert_eq!(
        click(&mut a, None, "studioRecall1")["op"],
        "workspace.layout"
    );
    assert_eq!(a.tree, Some(board::preset(4, true)));
}
#[test]
fn telemetry_repaints_match_a_complete_frame() {
    let mut a = shell(1600, 900);
    play(&mut a, 12);
    a.render().unwrap();
    for i in 12..20 {
        a.event(sound_frame(i));
        let quick = a.render().unwrap().to_vec();
        a.all = true;
        for k in a.fed.clone() {
            let pane = a.panes.get_mut(&k).unwrap();
            pane.dirty = true;
            pane.damage = Damage::Full;
            pane.strips.clear();
        }
        assert!(a.render().unwrap() == quick.as_slice(), "frame {i}");
    }
}
#[test]
fn any_window_survives_any_small_size() {
    for kind in 0..WINDOWS.len() {
        let mut a = Shell::new();
        a.event(json!({"kind":"dock","layout":{"tabs":[kind]}}));
        a.event(example());
        for (w, h) in [
            (1500, 900),
            (640, 410),
            (420, 300),
            (300, 210),
            (180, 120),
            (40, 90),
        ] {
            a.event(json!({"kind":"size","width":w,"height":h}));
            a.event(sound_frame(3));
            save(&mut a, &format!("Window{kind}_{w}"));
            for (fx, fy) in [(1, 1), (1, 2), (3, 2), (1, 3)] {
                let (x, y) = (w * fx / 4, h * fy / 4);
                for e in ["move", "wheel", "down", "drag", "up"] {
                    a.event(json!({"kind":e,"x":x,"y":y,"dy":-0.2,"count":1}));
                }
                a.event(json!({"kind":"key","key":"escape"}));
            }
            assert!(a.render().is_some());
        }
    }
}
#[test]
fn an_idle_window_does_no_painting() {
    let mut a = shell(1600, 900);
    let mut tick = analysis_packet(0);
    tick["sound"] = V::Null;
    tick["transport"] = example()["transport"].clone();
    a.event(tick.clone());
    a.render().unwrap();
    assert_ne!(a.event(tick)["paint"], true);
}
#[test]
fn a_window_opens_the_chat_and_a_late_reply_cannot_reopen_it() {
    let mut a = shell(1600, 900);
    let chat = json!({"kind":"console","ready":true,"history":"MAGDA"});
    a.event(chat.clone());
    assert!(!a.chrome.console.data.is_object());
    let mut out = Reply::default();
    a.act(Some(ARRANGE), "chatOpen", &mut out);
    assert_eq!(
        a.queue.back().map(|v| &v["op"]),
        Some(&json!("workspace.console"))
    );
    a.event(chat.clone());
    assert!(a.chrome.console.data.is_object());
    a.event(json!({"kind":"key","key":"escape"}));
    a.event(chat);
    assert!(!a.chrome.console.data.is_object());
}
#[test]
fn one_fault_is_survived_and_repeated_faults_still_end_the_session() {
    let state = Box::into_raw(Box::new(shell(640, 410)));
    let send = |text: &str| {
        let text = CString::new(text).unwrap();
        let reply = unsafe { crate::magda_ui_event(state, text.as_ptr()) };
        (!reply.is_null()).then(|| {
            let text = unsafe { std::ffi::CStr::from_ptr(reply) }.to_str().unwrap();
            serde_json::from_str::<V>(text).unwrap_or(V::Null)
        })
    };
    let frame = |w: i32| {
        let pixels = unsafe { crate::magda_ui_pixels(state, w, 410) };
        (!pixels.is_null())
            .then(|| unsafe { std::slice::from_raw_parts(pixels, (w * 410 * 4) as usize) })
    };
    let lose_a_window = || unsafe { (*state).fed.insert(99) };
    let tick = json!({"kind":"tick","transport":example()["transport"]}).to_string();
    assert!(send(&tick).is_some());
    let shown = frame(640).unwrap().to_vec();

    // The event indexes a window that is not there and panics.
    lose_a_window();
    let reply = send(&tick).unwrap();
    assert!(reply["fault"].as_str().is_some_and(|text| !text.is_empty()));
    assert_eq!(reply["paint"], true);
    assert!(frame(640).unwrap() == shown.as_slice());
    assert!(send(&tick).is_some_and(|reply| reply["fault"].is_null()));
    // A frame of the wrong size still hands the host as many bytes as it copies.
    assert!(frame(641).unwrap().chunks_exact(4).all(|p| p[3] == 255));
    assert!(frame(640).unwrap() == shown.as_slice());

    // Faults that keep coming end the session as before.
    lose_a_window();
    assert!(send(&tick).is_some());
    lose_a_window();
    assert!(send(&tick).is_none());
    assert!(frame(641).is_some());
    assert!(frame(641).is_none());
    assert!(unsafe { crate::magda_ui_event(state, std::ptr::null()) }.is_null());
    assert!(unsafe { crate::magda_ui_pixels(std::ptr::null_mut(), 640, 410) }.is_null());
    unsafe { crate::magda_ui_destroy(state) };
}
/// Run with `cargo test --release measure_dock -- --ignored --nocapture`.
#[test]
#[ignore]
fn measure_dock_frames() {
    for (w, h) in [(1920, 1080), (3840, 2160)] {
        let mut a = shell(w, h);
        play(&mut a, 90);
        a.render().unwrap();
        let mut spent = [0.; 2];
        for i in 0..120 {
            let at = std::time::Instant::now();
            a.event(sound_frame(90 + i));
            spent[0] += at.elapsed().as_secs_f64();
            let at = std::time::Instant::now();
            a.render().unwrap();
            spent[1] += at.elapsed().as_secs_f64();
        }
        let ms = spent.map(|v| v * 1000. / 120.);
        println!("{w}x{h}: event {:.2} ms, render {:.2} ms", ms[0], ms[1]);
        let at = std::time::Instant::now();
        for i in 0..20 {
            a.event(json!({"kind":"size","width":w-i%2,"height":h}));
            a.render().unwrap();
        }
        println!("full repaint {:.2} ms", at.elapsed().as_secs_f64() * 50.);
    }
}

#[test]
fn a_monolith_gives_its_sound_to_notes_selected_in_another_window() {
    use crate::stones_tests::{monolith, params, project};
    let mut a = Shell::new();
    let path = std::env::var("MAGDA_MONOLITH_WAV").unwrap_or("missing.wav".into());
    a.event(project(monolith(&path)));
    a.event(json!({"kind":"size","width":1900,"height":1000}));
    a.tree = Some(Node::Split {
        across: false,
        at: 0.38,
        a: Box::new(board::leaf(&[NOTES])),
        b: Box::new(board::leaf(&[DEVICES])),
    });
    a.event(json!({"kind":"refresh"}));
    let shown = a.event(json!({"kind":"act","name":"open0"}));
    assert_eq!(shown["op"], "devices.listParameters");
    let ready = a.event(params());
    assert_eq!(ready["stoneWatch"]["topLevelDeviceId"], 1);
    let roll = a.at(Some(NOTES));
    assert_eq!(roll.clip, 12);
    roll.notes.selected.extend([2, 5, 6]);
    a.event(json!({"kind":"tick","transport":{"positionBeats":0.0},"stone":-1.0}));
    save(&mut a, "DockedMonolith");
    click(&mut a, Some(DEVICES), "stoneNext");
    let give = click(&mut a, Some(DEVICES), "stoneGive");
    assert_eq!(give["op"], "clips.updateMidiEvents");
    let events = rows(&give["args"]["events"]);
    assert_eq!(events.len(), 3);
    assert!(events.iter().all(|e| e["velocity"] == 2));
    // Holding a stone sounds it through its own track.
    let (x, y) = spot(&mut a, Some(DEVICES), "stoneWall");
    let down = a.event(json!({"kind":"down","x":x,"y":y,"count":1}));
    assert_eq!(down["audition"]["trackId"], 0);
    assert_eq!(down["audition"]["notes"][0][0], 41);
}

#[test]
fn a_docked_monolith_shows_its_library_in_its_own_window() {
    use crate::stones_tests::{monolith, params, project};
    let mut a = Shell::new();
    a.event(project(monolith("missing.wav")));
    a.event(json!({"kind":"size","width":1900,"height":1000}));
    a.tree = Some(Node::Split {
        across: false,
        at: 0.38,
        a: Box::new(board::leaf(&[NOTES])),
        b: Box::new(board::leaf(&[DEVICES])),
    });
    a.event(json!({"kind":"refresh"}));
    a.event(json!({"kind":"act","name":"open0"}));
    a.event(params());
    let ask = click(&mut a, Some(DEVICES), "shopOpen");
    assert_eq!(ask["args"]["mode"], "library");
    let mut take = json!({"kind":"monolith","visible":false,"insert":true,"recording":true,
        "status":"Recording   0:03  /  5:00","gap":"200 ms","gate":"-48 dB","pitch":"C",
        "library":[["C:/Jam.wav","Jam",1,2.0,false,5]]});
    a.event(take.clone());
    // The toolbar shows the recording too, for when the instrument is out of view.
    assert!(a.chrome.recorder.active() && !a.chrome.recorder.visible());
    let stop = click(&mut a, Some(DEVICES), "shopRecord");
    assert_eq!(stop["args"]["mode"], "stop");
    take["recording"] = json!(false);
    take["wav"] = json!("C:/Jam.wav");
    take["sounds"] = json!([["slice_0001", 0.0, 2.0]]);
    a.event(take.clone());
    save(&mut a, "DockedMonolithLibrary");
    let add = click(&mut a, Some(DEVICES), "shopAdd0");
    assert_eq!(add["op"], "workspace.stones");
    assert_eq!(rows(&add["args"]["sounds"]).len(), 25);
    // The recorder's own dialog stays in the main window.
    take["visible"] = json!(true);
    a.event(take);
    assert!(a.chrome.recorder.visible());
    assert!(!a.at(Some(DEVICES)).recorder.visible());
}

#[test]
fn a_riff_dragged_onto_a_track_becomes_a_clip_there() {
    use crate::stones_tests::{monolith, params, project, recording};
    let wav = std::env::var("MAGDA_MONOLITH_WAV").unwrap_or_else(|_| recording("dragged"));
    let mut a = Shell::new();
    a.event(project(monolith(&wav)));
    a.event(json!({"kind":"size","width":1900,"height":1000}));
    a.tree = Some(Node::Split {
        across: false,
        at: 0.45,
        a: Box::new(board::leaf(&[ARRANGE])),
        b: Box::new(board::leaf(&[DEVICES])),
    });
    a.event(json!({"kind":"refresh"}));
    a.event(json!({"kind":"act","name":"open0"}));
    a.event(params());
    for _ in 0..500 {
        a.event(json!({"kind":"tick","transport":{"positionBeats":0.0},"stone":-1.0}));
        if a.at(Some(DEVICES)).stones.ready() {
            break;
        }
        std::thread::sleep(std::time::Duration::from_millis(10));
    }
    click(&mut a, Some(DEVICES), "riffOpen");
    // A click on the roll still picks a note.
    let roll = spot(&mut a, Some(DEVICES), "riffRoll");
    let line = |a: &mut Shell| a.at(Some(DEVICES)).riff_line();
    let plain = line(&mut a);
    drag(&mut a, roll, roll, 1);
    let picked = line(&mut a);
    assert_ne!(picked, plain);

    let (dx, dy) = a.local(Some(ARRANGE));
    let lanes = a.at(Some(ARRANGE));
    let row = lanes.row_layout().list[1];
    let track = id(&lanes.model["tracks"][row.track.unwrap()]["id"]);
    let to = (lanes.at(8.) as i32 + dx + 2, row.y + dy + row.h / 2);
    a.event(json!({"kind":"down","x":roll.0,"y":roll.1,"count":1}));
    a.event(json!({"kind":"drag","x":to.0,"y":to.1}));
    save(&mut a, "RiffDrag");
    let put = a.event(json!({"kind":"up","x":to.0,"y":to.1}));
    assert_eq!(put["op"], "batch.apply");
    let place = &put["args"]["steps"][0]["params"]["placement"];
    assert_eq!(id(&place["trackId"]), track);
    assert_eq!(n(&place["startBeat"]), 8.);
    save(&mut a, "RiffDropped");
    // Escape, or letting go off the lanes, makes no clip.
    let title = spot(&mut a, Some(DEVICES), "riffTitle");
    a.event(json!({"kind":"down","x":title.0,"y":title.1,"count":1}));
    a.event(json!({"kind":"drag","x":to.0,"y":to.1}));
    assert!(a.carry.as_ref().unwrap().land.is_some());
    a.event(json!({"kind":"key","key":"escape"}));
    assert!(a.event(json!({"kind":"up","x":to.0,"y":to.1}))["op"].is_null());
    assert!(drag(&mut a, title, (title.0 + 90, title.1), 1)["op"].is_null());
    assert!(a.carry.is_none());
    // The chord track and buses take no MIDI clip.
    let lanes = a.at(Some(ARRANGE));
    lanes.model["tracks"][row.track.unwrap()]["type"] = json!("aux");
    assert!(drag(&mut a, title, to, 1)["op"].is_null());
    // With no timeline in view, the page says what to do.
    a.maximized = Some(DEVICES);
    a.event(json!({"kind":"refresh"}));
    let title = spot(&mut a, Some(DEVICES), "riffTitle");
    drag(&mut a, title, (title.0 + 90, title.1), 1);
    assert!(line(&mut a).starts_with("Show Arrange"));
}

#[test]
fn sample_peaks_are_shared_between_panes_and_follow_only_retained_ids() {
    let mut a = shell(1920, 1080);
    let mut model = example();
    model["clips"][0] = json!({"id":12,"type":"audio","trackId":0,"startBeat":0,
        "lengthBeats":8,"name":"Hit","peaks":[0,123,255]});
    a.event(model.clone());
    let bins = a.chrome.clip_peaks.get(12);
    assert_eq!(bins, [0, 123, 255]);
    for k in &a.fed {
        assert!(std::ptr::eq(a.panes[k].clip_peaks.get(12), bins));
        assert!(a.panes[k].model["clips"][0]["peaks"].is_null());
    }
    model["clips"][0].as_object_mut().unwrap().remove("peaks");
    model["clips"][0]["retainPeaks"] = json!(true);
    model["clips"][0]["startBeat"] = json!(4);
    model["clips"].as_array_mut().unwrap().swap(0, 1);
    a.event(model.clone());
    assert_eq!(a.panes[&ARRANGE].clip_peaks.get(12), [0, 123, 255]);
    model["clips"][1]
        .as_object_mut()
        .unwrap()
        .remove("retainPeaks");
    model["clips"][1]["peaks"] = json!([55, 42]);
    a.event(model.clone());
    assert_eq!(a.panes[&ARRANGE].clip_peaks.get(12), [55, 42]);
    model["clips"][1].as_object_mut().unwrap().remove("peaks");
    a.event(model);
    assert!(a.panes[&ARRANGE].clip_peaks.get(12).is_empty());
}

/// A drum track of narrow hits under one wide clip.
fn hits() -> V {
    let mut model = example();
    let hit = |k: i64, beat: f64, length: f64| {
        json!({"id":k,"type":"audio","view":"arrangement","trackId":0,"name":format!("Hit {k}"),
            "startBeat":beat,"lengthBeats":length,"enabled":true,"peaks":[255,90,10],
            "audio":{"fadeInSeconds":0,"fadeOutSeconds":0.2}})
    };
    let clips = model["clips"].as_array_mut().unwrap();
    clips.retain(|c| c["trackId"] != 0);
    clips.push(hit(100, 0., 8.));
    clips.extend((0..8).map(|i| hit(101 + i, 1. + i as f64 * 0.75, 0.5)));
    clips.push(hit(120, 5.25, 8.));
    model["selection"] = json!({"clipId":100});
    model
}
#[test]
fn narrow_clips_share_a_picture_and_still_take_clicks() {
    let mut a = Shell::new();
    a.event(hits());
    a.event(json!({"kind":"size","width":1920,"height":1080}));
    a.render().unwrap();
    let (dx, dy) = a.local(Some(ARRANGE));
    let pane = a.panes.get_mut(&ARRANGE).unwrap();
    assert!(pane.doc.element_by_id("clip100").is_some());
    assert!(pane.doc.element_by_id("clip101").is_none());
    assert_eq!(pane.doc.diagnostics().len(), 0);
    let middle = |pane: &Workspace, k: i64| {
        let (x, y, w, h) = pane.control_bounds(&format!("clip{k}")).unwrap();
        ((x + w / 2) as f64, (y + h / 2) as f64)
    };
    // On top of the wide clip below it, and hidden by the one above.
    let (x, y) = middle(pane, 101);
    assert_eq!(pane.target(x, y), "clip101");
    assert_eq!(pane.target(x - 14., y), "clip100");
    let covered = middle(pane, 107);
    assert_eq!(pane.target(covered.0, covered.1), "clip120");
    let at = (x as i32 + dx, y as i32 + dy);
    a.event(json!({"kind":"move","x":at.0,"y":at.1}));
    assert!(a.panes[&ARRANGE].area("clipHover").is_some());
    a.event(json!({"kind":"down","x":at.0,"y":at.1,"count":1}));
    let reply = a.event(json!({"kind":"up","x":at.0,"y":at.1}));
    assert_eq!(reply["args"]["clipId"], 101, "{reply}");
    a.render().unwrap();
    // Scrolling moves the painted clips and what a click finds with them.
    let pane = a.panes.get_mut(&ARRANGE).unwrap();
    pane.scroll_time(1.);
    let moved = middle(pane, 103);
    assert_eq!(pane.target(moved.0, moved.1), "clip103");
}
#[test]
fn unchanged_samples_arrive_as_stubs() {
    let mut a = Shell::new();
    let mut model = hits();
    a.event(model.clone());
    a.event(json!({"kind":"size","width":1920,"height":1080}));
    let before = a.panes[&ARRANGE].model["clips"].clone();
    for c in model["clips"].as_array_mut().unwrap() {
        if c["type"] == "audio" && c["id"] != 103 {
            *c = json!({"id":c["id"],"retain":true});
        } else if c["id"] == 103 {
            c["startBeat"] = json!(3);
        }
    }
    model["revision"] = json!(8);
    a.event(model);
    for k in a.fed.clone() {
        let clips = &a.panes[&k].model["clips"];
        assert_eq!(find(clips, 101), find(&before, 101));
        assert_eq!(find(clips, 103)["startBeat"], 3);
        assert_eq!(a.panes[&k].clip_peaks.get(101), [255, 90, 10]);
    }
}
