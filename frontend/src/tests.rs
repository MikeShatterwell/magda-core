// SPDX-License-Identifier: GPL-3.0-or-later
use super::*;
fn example() -> V {
    let mut tracks = vec![];
    let mut clips = vec![];
    for (i, name) in [
        "Felt piano",
        "Cello ensemble",
        "Viola",
        "Plucked strings",
        "Winds",
        "Tape echo",
        "Choir",
        "Bass",
        "Drums",
        "Percussion",
        "Brushes",
        "Room",
    ]
    .iter()
    .enumerate()
    {
        tracks.push(json!({"id":i,"name":name,"volume":0.85,"pan":0.0,"soloed":i==2,"muted":i==4}));
        let notes: Vec<_> = (0..15)
            .map(|k| json!({"note":58+(k*7+i)%12,"startBeat":k as f64*0.5,"lengthBeats":0.42}))
            .collect();
        let events:Vec<_>=notes.iter().enumerate().map(|(k,v)|json!({"type":"note","id":k+1,"beat":v["startBeat"],"note":v["note"],"velocity":100,"keyswitch":false,"lengthBeats":0.42})).collect();
        clips.push(json!({"id":i+12,"name":name,"trackId":i,"type":"midi","view":"arrangement","startBeat":i%3*4,"lengthBeats":8,"notes":notes,"midiEvents":events}));
    }
    json!({"kind":"snapshot","revision":7,"project":{"open":true,"name":"Studio session","path":"demo","sampleRate":48000,"tempo":110,"timeSignatureNumerator":4,"timeSignatureDenominator":4,"loopStartBeats":4,"loopEndBeats":16},
 "transport":{"positionBeats":3.5,"playing":false},"tracks":tracks,"clips":clips,"selection":{"clipId":12},
 "devices":[{"trackId":0,"name":"Piano","devicePath":{"trackId":0,"topLevelDeviceId":1}}],
 "session":{"scenes":[{"id":40,"sceneIndex":0,"name":"Intro"}],"slots":[{"trackId":0,"sceneIndex":0,"clipId":12}]},
 "lanes":[{"type":"absolute","id":3,"name":"Volume","points":[{"beatPosition":2,"value":0.5,"curve":"linear"},{"beatPosition":8,"value":0.8,"curve":"bezier"}]}]})
}
fn ui() -> Workspace {
    let mut a = Workspace::new();
    a.event(example());
    a.event(json!({"kind":"size","width":1280,"height":760}));
    a
}
fn center(a: &Workspace, name: &str) -> (i32, i32) {
    let k = a
        .doc
        .element_by_id(name)
        .unwrap_or_else(|| panic!("missing {name}"));
    let r = a.doc.element_rect(k).unwrap();
    let p = ((r.x + r.w / 2.) as i32, (r.y + r.h / 2.) as i32);
    assert_eq!(a.target(p.0 as f64, p.1 as f64), name);
    p
}
fn gesture(a: &mut Workspace, (x, y): (i32, i32), dx: i32, dy: i32, count: i32) -> V {
    a.event(json!({"kind":"down","x":x,"y":y,"count":count}));
    if dx != 0 || dy != 0 {
        a.event(json!({"kind":"drag","x":x+dx,"y":y+dy}));
    }
    a.event(json!({"kind":"up","x":x+dx,"y":y+dy}))
}
fn click(a: &mut Workspace, name: &str) -> V {
    let p = center(a, name);
    gesture(a, p, 0, 0, 1)
}
#[test]
fn render_views() {
    let mut a = ui();
    for (i, (page, _)) in PAGES.into_iter().enumerate() {
        click(&mut a, &format!("page{i}"));
        assert_eq!(a.page, page);
        check_frame(&mut a, &format!("{page:?}"));
    }
    a.event(export_form("audio"));
    click(&mut a, "formStems1");
    check_frame(&mut a, "Export");
    a.event(settings_form());
    click(&mut a, "formTab1");
    check_frame(&mut a, "Credits");
    a.event(json!({"kind":"size","width":640,"height":410}));
    a.event(export_form("audio"));
    check_frame(&mut a, "SmallExport");
    a.event(settings_form());
    check_frame(&mut a, "SmallProject");
    click(&mut a, "formCancel");
    click(&mut a, "page6");
    for name in [
        "save", "tempo", "ost", "cmd24577", "cmd4", "recover", "cmd11",
    ] {
        center(&a, name);
    }
    check_frame(&mut a, "SmallPage");
}
fn check_frame(a: &mut Workspace, name: &str) {
    let diagnostics = a.doc.diagnostics();
    assert!(diagnostics.is_empty(), "{:?}", diagnostics.first());
    let mut rgba = a.render().unwrap().to_vec();
    assert_eq!(rgba.len(), (a.w * a.h * 4) as usize);
    assert!(rgba.chunks_exact(4).all(|p| p[3] == 255));
    if let Ok(dir) = std::env::var("MAGDA_RUST_SNAPSHOTS") {
        for p in rgba.chunks_exact_mut(4) {
            p.swap(0, 2);
        }
        let file = std::fs::File::create(format!("{dir}/{name}.png")).unwrap();
        let mut enc = png::Encoder::new(file, a.w as u32, a.h as u32);
        enc.set_color(png::ColorType::Rgba);
        enc.write_header().unwrap().write_image_data(&rgba).unwrap();
    }
}
#[test]
fn move_trim_select() {
    let mut a = ui();
    let p = center(&a, "clip12");
    let r = gesture(&mut a, p, 48, 62, 1);
    assert_eq!(r["op"], "clips.move");
    assert_eq!(
        r["args"]["destination"],
        json!({"view":"arrangement","trackId":1,"startBeat":2.0})
    );
    assert_eq!(r["revision"], 7);
    assert_eq!(
        gesture(&mut a, (398, 146), 24, 0, 1)["args"]["lengthBeats"],
        9.
    );
    assert_eq!(gesture(&mut a, p, 0, 0, 2)["op"], "selection.set");
    assert_eq!(a.page, Notes);
    let pt = center(&a, "note1");
    let r = gesture(&mut a, pt, 24, -19, 1);
    assert_eq!(r["op"], "clips.updateMidiEvents");
    assert_eq!(r["args"]["events"][0]["note"], 59);
    assert_eq!(r["args"]["events"][0]["beat"], 1.);
}
#[test]
fn transport_mixer_session_devices() {
    let mut a = ui();
    assert_eq!(click(&mut a, "play")["op"], "transport.play");
    assert_eq!(click(&mut a, "mute0")["args"]["muted"], true);
    assert_eq!(
        gesture(&mut a, (258, 104), 96, 0, 1)["op"],
        "project.setLoopRange"
    );
    click(&mut a, "page2");
    let p = center(&a, "fader0");
    assert_eq!(gesture(&mut a, p, 0, 40, 1)["op"], "tracks.update");
    click(&mut a, "page1");
    assert_eq!(click(&mut a, "fire12")["op"], "session.launchClip");
    click(&mut a, "page5");
    assert_eq!(click(&mut a, "device0")["op"], "devices.listParameters");
    assert_eq!(click(&mut a, "open0")["op"], "devices.openEditor");
}
#[test]
fn stale_or_cancelled_drag_never_writes() {
    let mut a = ui();
    a.event(json!({"kind":"down","x":240,"y":154}));
    let mut v = example();
    v["revision"] = json!(8);
    a.event(v);
    assert!(a.event(json!({"kind":"up","x":350,"y":154}))["op"].is_null());
    a.event(json!({"kind":"down","x":240,"y":154}));
    a.event(json!({"kind":"key","key":"escape"}));
    assert!(a.event(json!({"kind":"up","x":350,"y":154}))["op"].is_null());
}
#[test]
fn automation_and_text() {
    let mut a = ui();
    click(&mut a, "page4");
    let p = center(&a, "point3_0");
    let r = gesture(&mut a, p, 48, 3, 1);
    assert_eq!(r["args"]["points"][0]["beatPosition"], 4.);
    assert_eq!(r["args"]["points"][1]["curve"], "bezier");
    click(&mut a, "tempo");
    for k in ["1", "2", "8"] {
        a.event(json!({"kind":"key","text":k,"key":k}));
    }
    assert_eq!(click(&mut a, "accept")["args"]["tempo"], 128.);
}

#[test]
fn keyboard_menu_and_context() {
    let mut a = ui();
    assert_eq!(click(&mut a, "menu")["op"], "workspace.menu");
    a.event(json!({"kind":"menu","entries":[{"id":334,"title":"Mixer","group":"View"},{"id":103,"title":"Save","group":"File"}]}));
    a.event(json!({"kind":"key","text":"m","key":"M"}));
    a.event(json!({"kind":"key","key":"return"}));
    assert_eq!(a.page, Mix);
    click(&mut a, "page0");
    a.event(json!({"kind":"down","x":256,"y":150,"right":true}));
    assert_eq!(
        click(&mut a, "context_upsemi")["args"],
        json!({"clipId":12,"semitones":1})
    );
    assert!(a.context.is_none());
}
#[test]
fn audio_and_steps() {
    let mut a = ui();
    let r = a.event(json!({"kind":"drop","x":306,"y":149,"path":"sample.wav"}));
    assert_eq!(r["args"]["placement"]["startBeat"], 4.);
    click(&mut a, "page7");
    assert_eq!(click(&mut a, "cell58_0")["op"], "clips.deleteMidiEvents");
    assert_eq!(click(&mut a, "cell58_1")["args"]["startBeat"], 0.25);
    let mut ex = example();
    ex["clips"][0]["type"] = json!("audio");
    ex["clips"][0]["peaks"] = json!([20, 100, 255, 40]);
    ex["clips"][0]["audio"] = json!({"gainDb":2.5,"looping":true});
    a.event(ex);
    click(&mut a, "page0");
    let p = center(&a, "gain");
    assert_eq!(gesture(&mut a, p, 0, -10, 1)["args"]["gainDb"], 4.5);
    assert_eq!(click(&mut a, "cycle")["args"]["looping"], false);
}
#[test]
fn project_content_cannot_create_controls() {
    let mut a = ui();
    let mut ex = example();
    ex["tracks"][0]["name"] = json!("</div><div id='bad'>!!");
    a.event(ex);
    assert!(a.doc.element_by_id("bad").is_none());
    assert_eq!(gesture(&mut a, (60, 142), 0, 0, 1)["op"], "selection.set");
}
#[test]
fn resize_and_playback() {
    let mut a = ui();
    for (w, h) in [(820, 540), (1440, 810), (1920, 1080), (1040, 672)] {
        a.event(json!({"kind":"size","width":w,"height":h}));
        let before = a.render().unwrap().to_vec();
        assert_eq!(before.len(), (w * h * 4) as usize);
        let tick = json!({"kind":"tick","transport":{"positionBeats":1.,"playing":true}});
        a.event(tick.clone());
        assert_ne!(a.render().unwrap(), before.as_slice());
        assert!(a.event(tick).is_null());
        a.event(json!({"kind":"tick","transport":{"positionBeats":3.5,"playing":false}}));
        center(&a, "page7");
        center(&a, "play");
        center(&a, "save");
    }
}

#[test]
fn controllers_and_pitch_bend() {
    let mut a = ui();
    click(&mut a, "page3");
    click(&mut a, "express1");
    let cc = gesture(&mut a, (126, 671), 0, 0, 2);
    assert_eq!(cc["op"], "clips.addMidiEvents");
    assert_eq!(cc["args"]["events"][0]["controller"], 1);
    assert_eq!(cc["args"]["events"][0]["beat"], 2.);
    click(&mut a, "express2");
    let bend = gesture(&mut a, (126, 610), 0, 0, 2);
    assert_eq!(bend["args"]["events"][0]["type"], "pitchBend");
    assert_eq!(bend["args"]["events"][0]["value"], 16383);
}
#[test]
fn routing_and_sends() {
    let mut a = ui();
    click(&mut a, "page2");
    assert_eq!(click(&mut a, "route0")["args"]["trackId"], 0);
    a.event(json!({"kind":"routing","current":{"trackId":0},"endpoints":[{"id":"track1","kind":"track","name":"Room","available":true,"trackId":1,"media":"audio","direction":"output"},{"id":"self","trackId":0,"available":true,"media":"audio","direction":"output"}],"sends":[{"id":"s1","enabled":true,"level":0.5,"destinationEndpointId":"track1"}]}));
    click(&mut a, "field1");
    assert_eq!(a.endpoints().len(), 1);
    assert_eq!(
        click(&mut a, "endpoint0")["args"]["audioOutputEndpointId"],
        "track1"
    );
    click(&mut a, "field4");
    assert_eq!(click(&mut a, "endpoint0")["op"], "sends.create");
    assert_eq!(click(&mut a, "sendtoggle0")["args"]["enabled"], false);
    let p = center(&a, "sendlevel0");
    assert_eq!(gesture(&mut a, p, 0, 20, 1)["args"]["level"], 0.3);
}
#[test]
fn clip_automation_is_relative() {
    let mut a = ui();
    let mut ex = example();
    ex["lanes"][0]["type"] = json!("clip_based");
    ex["lanes"][0]["points"] = json!([]);
    ex["automationClips"] = json!([{"id":7,"laneId":3,"startBeat":4.,"lengthBeats":4.,"name":"Volume","points":[{"beatPosition":1.,"value":0.5,"curve":"linear"}]}]);
    a.event(ex);
    click(&mut a, "page4");
    let p = center(&a, "localpoint7_0");
    let m = gesture(&mut a, p, 24, 0, 1);
    assert_eq!(m["op"], "automation.updateClip");
    assert_eq!(m["args"]["points"][0]["beatPosition"], 2.);
    assert_eq!(
        gesture(&mut a, (365, 155), 48, 0, 1)["args"]["startBeat"],
        6.
    );
    assert_eq!(
        gesture(&mut a, (399, 170), 24, 0, 1)["args"]["lengthBeats"],
        5.
    );
    assert_eq!(
        gesture(&mut a, (439, 160), 0, 0, 2)["op"],
        "automation.createClip"
    );
}

fn export_form(kind: &str) -> V {
    json!({"kind":"form","form":kind,"tracks":[1,4],"start":1.25,"end":6.75,"loop":true,
    "format":"WAV","mp3":1002,"opus":160,"depth":32,"rate":96000.0})
}
fn settings_form() -> V {
    let fields:Vec<_>=["Title","Artist","Album","OriginalArtist","Composer","Songwriter","Producer","Arranger","Year","Genre","Copyright","Website","Comment"].iter().map(|label|json!({"key":if *label=="OriginalArtist"{"originalArtist".to_owned()}else{label.to_lowercase()},"label":label,"text":"Player"})).collect();
    json!({"kind":"form","form":"settings","values":{"fields":fields,"rate":48000.0,"depth":24,"bounce":32,"bars":128}})
}
#[test]
fn project_forms_from_menu_and_page() {
    let mut a = ui();
    click(&mut a, "page6");
    for (control, code, form) in [
        ("cmd5", 111, "audio"),
        ("cmd7", 116, "settings"),
        ("cmd9", 112, "midi"),
        ("recover", 117, "recovery"),
    ] {
        let result = click(&mut a, control);
        assert_eq!(result["op"], "workspace.form");
        assert_eq!(result["args"]["form"], form);
        a.event(json!({"kind":"menu","entries":[{"title":"Open","id":code}]}));
        let result = a.event(json!({"kind":"key","key":"return"}));
        assert_eq!(result["args"]["form"], form);
    }
}
#[test]
fn export_constraints_and_stems() {
    let mut a = ui();
    a.event(export_form("audio"));
    assert!(a.doc.diagnostics().is_empty());
    assert!(a.doc.element_by_id("formDither0").is_none());
    click(&mut a, "formFormat1");
    assert!(a.doc.element_by_id("formDepth2").is_none());
    click(&mut a, "formDither2");
    click(&mut a, "formStems1");
    click(&mut a, "formRange1");
    click(&mut a, "formToggle2");
    click(&mut a, "formLead1");
    let v = click(&mut a, "formApply");
    assert_eq!(v["op"], "workspace.submit");
    let d = &v["args"];
    assert_eq!(d["range"], "selection");
    assert_eq!(d["format"], "FLAC");
    assert_eq!(d["depth"], 24);
    assert_eq!(d["lead"], 1);
    assert_eq!(d["dither"], 2);
    assert_eq!(d["tracks"], json!([1, 4]));
    assert!(yes(&d["stems"]) && yes(&d["selected"]) && !yes(&d["fx"]));
    a.event(json!({"kind":"formResult","error":"Selection changed"}));
    click(&mut a, "formFormat3");
    assert!(a.doc.element_by_id("formRate3").is_none());
    click(&mut a, "formMp0");
    let v = click(&mut a, "formApply");
    assert_eq!(v["args"]["rate"], 48000);
    assert_eq!(v["args"]["mp3"], 1000);
    click(&mut a, "formFormat2");
    click(&mut a, "formOpus5");
    assert_eq!(click(&mut a, "formApply")["args"]["opus"], 256);
    click(&mut a, "formPreset4");
    let v = click(&mut a, "formApply");
    assert_eq!(v["args"]["format"], "WAV");
    assert_eq!(v["args"]["fx"], false);
    a.event(json!({"kind":"formResult","form":"audio"}));
    assert!(a.form.is_none());
}
#[test]
fn modal_does_not_leak_shortcuts_or_drops() {
    let mut a = ui();
    let mut data = export_form("midi");
    data["end"] = json!(0);
    a.event(data);
    assert!(a.doc.element_by_id("formRange1").is_none());
    for input in [
        json!({"kind":"key","key":"space"}),
        json!({"kind":"key","ctrl":true,"key":"s"}),
        json!({"kind":"drop","x":310,"y":160,"path":"test.wav"}),
    ] {
        assert!(a.event(input)["op"].is_null());
    }
    assert!(gesture(&mut a, (24, 169), 0, 0, 1)["op"].is_null());
    click(&mut a, "formRange2");
    click(&mut a, "formMulti0");
    let v = click(&mut a, "formApply");
    assert_eq!(v["args"]["multi"], false);
    assert_eq!(v["args"]["range"], "loop");
    let mut snapshot = example();
    snapshot["revision"] = json!(243);
    a.event(snapshot);
    assert!(a.form.is_none());
}
#[test]
fn settings_unicode_validation_and_cancel() {
    let mut a = ui();
    a.event(settings_form());
    click(&mut a, "formEdit0");
    a.event(json!({"kind":"paste","text":"47"}));
    assert!(click(&mut a, "formApply")["op"].is_null());
    a.event(json!({"kind":"key","key":"escape"}));
    click(&mut a, "formBars1");
    click(&mut a, "formRate2");
    click(&mut a, "formTab1");
    click(&mut a, "formEdit0");
    a.event(json!({"kind":"paste","text":"月🎵X"}));
    a.event(json!({"kind":"key","key":"left"}));
    a.event(json!({"kind":"key","key":"backspace"}));
    a.event(json!({"kind":"key","key":"tab"}));
    assert_eq!(
        a.event(json!({"kind":"key","key":"c","ctrl":true}))["args"]["text"],
        "Player"
    );
    a.event(json!({"kind":"key","key":"a","text":"A"}));
    let v = click(&mut a, "formApply");
    assert_eq!(v["args"]["fields"][0]["text"], "月X");
    assert_eq!(v["args"]["fields"][1]["text"], "A");
    assert_eq!(v["args"]["bars"], 144);
    assert_eq!(v["args"]["rate"], 88200);
    assert!(click(&mut a, "formCancel")["op"].is_null());
    assert!(a.form.is_none());
}
#[test]
fn recovery_and_small_windows() {
    let mut a = ui();
    a.event(json!({"kind":"size","width":640,"height":410}));
    a.event(export_form("audio"));
    for _ in 0..6 {
        click(&mut a, "formScroll1");
    }
    click(&mut a, "formRange2");
    assert_eq!(click(&mut a, "formApply")["args"]["range"], "loop");
    click(&mut a, "formCancel");
    a.event(json!({"kind":"form","form":"recovery","entries":[]}));
    assert_eq!(click(&mut a, "formOlder")["args"]["browse"], true);
    let list:Vec<_>=(0..20).map(|i|json!({"path":format!("snapshot{i}"),"saved":9876543210123i64,"name":"<div id='bad'>"})).collect();
    a.event(json!({"kind":"form","form":"recovery","entries":list}));
    assert!(a.doc.element_by_id("bad").is_none());
    for _ in 0..20 {
        a.event(json!({"kind":"wheel","dy":-0.2}));
    }
    let v = click(&mut a, "formRecover19");
    assert_eq!(v["args"]["path"], "snapshot19");
    assert_eq!(v["args"]["saved"], 9876543210123i64);
}

#[test]
fn marquee_chords_move_trim_velocity_and_clipboard() {
    let mut a = ui();
    let p = center(&a, "clip12");
    gesture(&mut a, p, 0, 0, 2);
    let first = center(&a, "note1");
    let second = center(&a, "note2");
    let start = (first.0 - 4, second.1 - 20);
    gesture(&mut a, start, 23, first.1 - start.1 + 3, 1);
    assert_eq!(a.notes.selected.iter().copied().collect::<Vec<_>>(), [1, 2]);
    let moved = gesture(&mut a, first, 24, -19, 1);
    let notes = rows(&moved["args"]["events"]);
    assert_eq!(notes.len(), 2);
    assert_eq!(notes[0]["beat"], 1.);
    assert_eq!(notes[1]["beat"], 1.5);
    assert_eq!(notes[1]["note"], 66);
    let trim = gesture(&mut a, (first.0 + 4, first.1), 6, 0, 1);
    for e in rows(&trim["args"]["events"]) {
        assert!((n(&e["lengthBeats"]) - 0.67).abs() < 1e-6);
    }
    assert_eq!(trim["args"]["events"].as_array().unwrap().len(), 2);
    a.event(json!({"kind":"down","x":first.0,"y":first.1}));
    let velocity = a.event(json!({"kind":"up","x":first.0,"y":first.1-8,"shift":true}));
    assert_eq!(velocity["args"]["events"][1]["velocity"], 108);
    let duplicate = a.event(json!({"kind":"key","key":"d","ctrl":true}));
    assert_eq!(duplicate["op"], "clips.addMidiEvents");
    assert!(duplicate["args"]["events"][0].get("id").is_none());
    assert_eq!(duplicate["args"]["events"][1]["beat"], 1.5);
    a.event(json!({"kind":"key","key":"c","ctrl":true}));
    gesture(&mut a, (174, first.1 + 20), 0, 0, 1);
    let paste = a.event(json!({"kind":"key","key":"v","ctrl":true}));
    assert_eq!(paste["args"]["events"][0]["beat"], 4.);
    assert_eq!(paste["args"]["events"][1]["beat"], 4.5);
    gesture(&mut a, (270, first.1 + 20), 0, 0, 1);
    assert!(a.event(json!({"kind":"key","key":"v","ctrl":true}))["op"].is_null());
}
#[test]
fn note_selection_toggle_and_revision() {
    let mut a = ui();
    let p = center(&a, "clip12");
    gesture(&mut a, p, 0, 0, 2);
    a.event(json!({"kind":"key","key":"a","ctrl":true}));
    assert_eq!(a.notes.selected.len(), 15);
    let (x, y) = center(&a, "note1");
    a.event(json!({"kind":"down","x":x,"y":y,"ctrl":true}));
    a.event(json!({"kind":"up","x":x,"y":y,"ctrl":true}));
    assert!(!a.notes.selected.contains(&1));
    let cut = a.event(json!({"kind":"key","key":"x","ctrl":true}));
    assert_eq!(cut["op"], "clips.deleteMidiEvents");
    assert_eq!(rows(&cut["args"]["eventIds"]).len(), 14);
    let mut snap = example();
    snap["revision"] = json!(10);
    snap["clips"][0]["midiEvents"]
        .as_array_mut()
        .unwrap()
        .truncate(1);
    a.event(snap);
    assert!(a.notes.selected.is_empty());
    assert!(a.event(json!({"kind":"key","key":"delete"}))["op"].is_null());
}

#[test]
fn arrangement_group_moves_copies_and_splits() {
    let mut a = ui();
    let first = center(&a, "clip12");
    let (x, y) = center(&a, "clip13");
    a.event(json!({"kind":"down","x":x,"y":y,"ctrl":true}));
    let sel = a.event(json!({"kind":"up","x":x,"y":y}));
    assert_eq!(sel["args"]["clipIds"], json!([12, 13]));
    let mut snap = example();
    snap["selection"] = sel["args"].clone();
    snap["revision"] = json!(8);
    a.event(snap);
    let moved = gesture(&mut a, first, 48, 62, 1);
    assert_eq!(moved["op"], "batch.apply");
    let steps = &moved["args"]["steps"];
    assert_eq!(steps[0]["params"]["destination"]["startBeat"], 2.);
    assert_eq!(steps[1]["params"]["destination"]["startBeat"], 6.);
    assert_eq!(steps[1]["params"]["destination"]["trackId"], 2);
    let duplicated = click(&mut a, "duplicate");
    assert_eq!(
        duplicated["args"]["steps"][0]["params"]["destination"]["startBeat"],
        12.
    );
    assert_eq!(
        duplicated["args"]["steps"][1]["params"]["destination"]["startBeat"],
        16.
    );
    assert_eq!(rows(&click(&mut a, "split")["args"]["steps"]).len(), 1);
    assert_eq!(click(&mut a, "join")["args"]["clipIds"], json!([12, 13]));
    let deleted = a.event(json!({"kind":"key","key":"delete"}));
    assert_eq!(rows(&deleted["args"]["steps"]).len(), 2);
    assert_eq!(deleted["args"]["steps"][0]["method"], "clips.delete");
}
#[test]
fn marquee_excludes_session_clips_and_blocks_out_of_bounds_edits() {
    let mut a = ui();
    let mut snap = example();
    snap["clips"][2]["view"] = json!("session");
    a.event(snap);
    let selection = gesture(&mut a, (550, 150), -300, 160, 1);
    assert_eq!(selection["args"]["clipIds"], json!([12, 13]));
    let second = center(&a, "clip13");
    assert!(gesture(&mut a, second, 24, -62, 1)["op"].is_null());
    let all = a.event(json!({"kind":"key","key":"a","ctrl":true}));
    assert_eq!(rows(&all["args"]["clipIds"]).len(), 11);
}

#[test]
fn ruler_time_selection_is_independent_of_loop() {
    let mut a = ui();
    a.event(json!({"kind":"down","x":402,"y":110,"shift":true}));
    let selection = a.event(json!({"kind":"up","x":258,"y":110,"shift":true}));
    assert_eq!(selection["op"], "workspace.range");
    assert_eq!(selection["args"], json!({"start":2.,"end":8.}));
    let mut snap = example();
    snap["rangeStart"] = json!(2.);
    snap["rangeEnd"] = json!(8.);
    a.event(snap);
    assert!(a.doc.element_by_id("timeRange").is_some());
    assert_eq!(
        gesture(&mut a, (258, 110), 144, 0, 1)["op"],
        "project.setLoopRange"
    );
    a.event(json!({"kind":"down","x":258,"y":110}));
    let clear = a.event(json!({"kind":"up","x":258,"y":110,"shift":true}));
    assert_eq!(clear["args"], json!({"start":0.,"end":0.}));
}
