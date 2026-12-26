// SPDX-License-Identifier: GPL-3.0-or-later
use super::*;
pub(super) fn example() -> V {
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
 "transport":{"positionBeats":3.5,"playing":false},"mix":{"volume":0.9,"pan":0.0,"muted":false,"click":false,"undo":true,"redo":false},"tracks":tracks,"clips":clips,"selection":{"clipId":12},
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
pub(super) fn center(a: &Workspace, name: &str) -> (i32, i32) {
    let k = a
        .doc
        .element_by_id(name)
        .unwrap_or_else(|| panic!("missing {name}"));
    let r = a.doc.element_rect(k).unwrap();
    let p = ((r.x + r.w / 2.) as i32, (r.y + r.h / 2.) as i32);
    assert_eq!(a.target(p.0 as f64, p.1 as f64), name);
    p
}
pub(super) fn gesture(a: &mut Workspace, (x, y): (i32, i32), dx: i32, dy: i32, count: i32) -> V {
    a.event(json!({"kind":"down","x":x,"y":y,"count":count}));
    if dx != 0 || dy != 0 {
        a.event(json!({"kind":"drag","x":x+dx,"y":y+dy}));
    }
    a.event(json!({"kind":"up","x":x+dx,"y":y+dy}))
}
/// Back to fixed cells after the piano roll frames its clip.
fn plain_cells(a: &mut Workspace) {
    let shown = (a.h - view::GRID - a.expression_height()) / view::KEY;
    a.zoom = 24.;
    a.timeline_ui.key = view::KEY;
    a.top = 60 + shown / 2;
    settle(a);
}
/// The host's answer to an accepted edit, here with nothing changed.
fn settle(a: &mut Workspace) {
    let mut data = a.model.clone();
    data["kind"] = json!("snapshot");
    a.event(data);
}
pub(super) fn click(a: &mut Workspace, name: &str) -> V {
    // Views and tools open from the frame around a view, which has no buttons here.
    if a.doc.element_by_id(name).is_none()
        && matches!(
            input::split(name).0,
            "page"
                | "flowOpen"
                | "history"
                | "layouts"
                | "guide"
                | "recentOpen"
                | "chatOpen"
                | "ost"
                | "samples"
                | "agentProjects"
                | "undo"
                | "redo"
                | "monoOpen"
        )
    {
        return a.event(json!({"kind":"act","name":name}));
    }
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
    for name in ["save", "tempo", "cmd24577", "cmd4", "recover", "cmd11"] {
        center(&a, name);
    }
    check_frame(&mut a, "SmallPage");
}
pub(super) fn check_frame(a: &mut Workspace, name: &str) {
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
    plain_cells(&mut a);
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
        gesture(&mut a, (258, 120), 96, 0, 1)["op"],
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
fn a_hosted_device_whose_process_falls_behind_says_so_on_its_slot() {
    let mut a = ui();
    click(&mut a, "page2");
    assert!(!a.page_markup().html.contains("blocks late"));
    let idle = json!({"kind":"tick","transport":{"positionBeats":3.5,"playing":false}});
    let mut late = idle.clone();
    late["isolation"] =
        json!([{"devicePath":example()["devices"][0]["devicePath"],"label":"3 blocks late"}]);
    a.event(late);
    assert!(a.page_markup().html.contains("(3 blocks late)"));
    // A frame that says nothing about it leaves the label alone.
    a.event(idle.clone());
    assert!(a.page_markup().html.contains("(3 blocks late)"));
    // The device page says it on the device itself.
    click(&mut a, "page5");
    assert!(a.page_markup().html.contains("3 blocks late"));
    let mut recovered = idle;
    recovered["isolation"] = json!([]);
    a.event(recovered);
    assert!(!a.page_markup().html.contains("blocks late"));
}
#[test]
fn a_level_drag_is_heard_live_and_commits_or_cancels_once() {
    let mut a = ui();
    click(&mut a, "page2");
    let (x, y) = center(&a, "fader0");
    a.event(json!({"kind":"down","x":x,"y":y,"count":1}));
    let held = a.event(json!({"kind":"drag","x":x,"y":y+40}));
    assert_eq!(held["op"], "workspace.gesture");
    assert_eq!(held["args"]["trackId"], 0);
    assert!(held["args"]["volume"].is_number());
    let done = a.event(json!({"kind":"up","x":x,"y":y+40}));
    assert_eq!(done["op"], "tracks.update");
    assert_eq!(done["args"], held["args"]);
    let idle = json!({"kind":"tick","transport":{"positionBeats":3.5,"playing":false}});
    assert!(a.event(idle.clone())["op"].is_null());

    let (x, y) = center(&a, "masterPan");
    a.event(json!({"kind":"down","x":x,"y":y,"count":1}));
    let held = a.event(json!({"kind":"drag","x":x-35,"y":y}));
    assert_eq!(held["op"], "workspace.gesture");
    assert_eq!(held["args"], json!({"pan":-0.5}));
    // The host reports the moved value back. The drag still measures from where it began.
    let mut moved = idle.clone();
    moved["mix"] =
        json!({"volume":0.9,"pan":-0.5,"muted":false,"click":false,"undo":true,"redo":false});
    a.event(moved);
    let further = a.event(json!({"kind":"drag","x":x-49,"y":y}));
    assert!((n(&further["args"]["pan"]) + 0.7).abs() < 1e-9);
    let cancelled = a.event(json!({"kind":"key","key":"escape"}));
    assert_eq!(cancelled["op"], "workspace.gesture");
    assert_eq!(cancelled["args"], json!({"cancel":true}));
    assert!(a.event(json!({"kind":"up","x":x-49,"y":y}))["op"].is_null());
    assert!(a.event(idle)["op"].is_null());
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
        center(&a, "play");
        center(&a, "save");
    }
}

#[test]
fn controllers_and_pitch_bend() {
    let mut a = ui();
    click(&mut a, "page3");
    plain_cells(&mut a);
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
    plain_cells(&mut a);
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
    settle(&mut a);
    let trim = gesture(&mut a, (first.0 + 4, first.1), 6, 0, 1);
    for e in rows(&trim["args"]["events"]) {
        // The held end lands on the grid.
        assert!((n(&e["lengthBeats"]) - 0.75).abs() < 1e-6);
    }
    assert_eq!(trim["args"]["events"].as_array().unwrap().len(), 2);
    settle(&mut a);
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
fn the_playhead_drags_from_the_ruler_and_its_line() {
    let mut a = ui();
    let head = |a: &Workspace| a.at(n(&a.transport["positionBeats"])) as i32;
    // The upper ruler moves the playhead at once and follows the drag.
    a.event(json!({"kind":"down","x":402,"y":106,"count":1}));
    assert_eq!(a.position(), 8.);
    a.event(json!({"kind":"drag","x":498,"y":106}));
    assert_eq!(a.position(), 12.);
    // A tick from the engine does not pull it out of the hand.
    a.event(json!({"kind":"tick","transport":{"playing":true,"positionBeats":1.}}));
    assert_eq!(a.position(), 12.);
    let q = a.event(json!({"kind":"up","x":498,"y":106}));
    assert_eq!(q["op"], "transport.seek");
    assert_eq!(q["args"]["positionBeats"], 12.);
    // The head wins over the loop strip, and a plain click on it stays put.
    let x = head(&a);
    assert_eq!(a.point_shape(x as f64, 120.), "sides");
    assert!(gesture(&mut a, (x, 120), 0, 0, 1)["op"].is_null());
    assert_eq!(
        gesture(&mut a, (x, 120), -96, 0, 1)["args"]["positionBeats"],
        8.
    );
    // So does its line where the lane is empty.
    let (x, y) = (head(&a) + 2, center(&a, "clip12").1);
    assert_eq!(input::split(&a.target(x as f64, y as f64)).0, "lane");
    assert_eq!(gesture(&mut a, (x, y), 48, 0, 1)["op"], "transport.seek");
    // Escape puts it back. Ctrl still draws a loop anywhere on the ruler.
    let from = a.position();
    a.event(json!({"kind":"down","x":306,"y":106,"count":1}));
    a.event(json!({"kind":"key","key":"escape"}));
    assert_eq!(a.position(), from);
    a.event(json!({"kind":"down","x":258,"y":106,"ctrl":true}));
    let q = a.event(json!({"kind":"up","x":402,"y":106,"ctrl":true}));
    assert_eq!(q["op"], "project.setLoopRange");
}
/// The example with a kit under Drums, a hall to send to and three solos.
fn kit() -> V {
    let mut m = example();
    let list = m["tracks"].as_array_mut().unwrap();
    for t in list.iter_mut() {
        t["parentId"] = V::Null;
        t["type"] = json!("audio");
        t["soloed"] = json!([1, 2].contains(&id(&t["id"])));
    }
    let at = list.iter().position(|t| t["name"] == "Drums").unwrap();
    for i in 0..4 {
        let part = json!({"id":60+i,"name":format!("Kit {i}"),"type":"pad","parentId":8,"volume":0.8,"pan":0.});
        list.insert(at + 1, part);
    }
    list.push(json!({"id":70,"name":"Hall","type":"aux","parentId":null,"volume":0.8,"pan":0.}));
    m
}
#[test]
fn kit_parts_fold_into_their_drum_track() {
    let mut a = ui();
    a.event(kit());
    a.event(json!({"kind":"size","width":1280,"height":1000}));
    let shown = |a: &Workspace, name: &str| a.doc.element_by_id(name).is_some();
    assert!(shown(&a, "track8") && !shown(&a, "track60"));
    check_frame(&mut a, "KitFolded");
    click(&mut a, "foldTrack8");
    assert!(shown(&a, "track60") && shown(&a, "track63"));
    check_frame(&mut a, "KitOpen");
    click(&mut a, "foldTrack8");
    assert!(!shown(&a, "track60"));
    // Folding never touches the project, and other tracks keep their rows.
    assert!(shown(&a, "track9"));
}
#[test]
fn every_solo_clears_and_comes_back() {
    let mut a = ui();
    a.event(kit());
    assert_eq!(a.solo_button(), Some(("Unsolo 2".into(), true)));
    let q = a.action("soloAll");
    let steps = rows(&q["args"]["steps"]);
    assert_eq!(steps.len(), 2);
    assert!(steps.iter().all(|s| s["params"]["soloed"] == false));
    let mut m = kit();
    for t in m["tracks"].as_array_mut().unwrap() {
        t["soloed"] = json!(false);
    }
    a.event(m);
    assert_eq!(a.solo_button(), Some(("Solo".into(), false)));
    let q = a.action("soloAll");
    assert_eq!(
        q["args"]["steps"][1]["params"],
        json!({"trackId":2,"soloed":true})
    );
    // Ctrl + click leaves only that track soloed.
    a.event(kit());
    let p = center(&a, "solo3");
    a.event(json!({"kind":"down","x":p.0,"y":p.1,"count":1,"ctrl":true}));
    let q = a.event(json!({"kind":"up","x":p.0,"y":p.1}));
    assert_eq!(rows(&q["args"]["steps"]).len(), 3);
}
#[test]
fn picked_tracks_share_a_bus() {
    let mut a = ui();
    a.event(kit());
    let pick = |a: &mut Workspace, k: i64, key: &str| {
        let (x, y, _, _) = a.control_bounds(&format!("track{k}")).unwrap();
        let at = json!({"kind":"down","x":x+60,"y":y+14,"count":1,(key):true});
        a.event(at.clone());
        let mut up = at;
        up["kind"] = json!("up");
        a.event(up)
    };
    let (x, y, _, _) = a.control_bounds("track1").unwrap();
    gesture(&mut a, (x + 60, y + 14), 0, 0, 1);
    pick(&mut a, 3, "shift");
    assert_eq!(
        a.timeline_ui.picked.iter().copied().collect::<Vec<_>>(),
        [1, 2, 3]
    );
    pick(&mut a, 2, "ctrl");
    assert_eq!(a.timeline_ui.picked.len(), 2);
    a.event(json!({"kind":"down","x":x+60,"y":y+14,"right":true}));
    check_frame(&mut a, "BusMenu");
    let q = a.action("busNew");
    assert_eq!(q["op"], "tracks.group");
    assert_eq!(q["args"], json!({"trackIds":[1,3],"name":"Bus 1"}));
    let q = a.action("sendTo70");
    assert_eq!(rows(&q["args"]["steps"]).len(), 2);
    assert_eq!(
        q["args"]["steps"][0]["params"]["destinationEndpointId"],
        "track:70"
    );
    let q = a.action("sendNew");
    let steps = rows(&q["args"]["steps"]);
    assert_eq!(steps[0]["method"], "tracks.create");
    assert_eq!(
        steps[2]["params"]["destinationEndpointId"]["$ref"],
        "track:0.id"
    );
    // The new bus is selected, so its device chain is what shows.
    let mut m = kit();
    m["tracks"].as_array_mut().unwrap().push(
        json!({"id":71,"name":"Effect bus 1","type":"aux","parentId":null,"volume":0.8,"pan":0.}),
    );
    a.event(m);
    let q =
        a.event(json!({"kind":"reply","op":"batch.apply","value":{"results":[{"id":71},{},{}]}}));
    assert_eq!(q["args"]["trackId"], 71);
    assert!(a.track == 71 && a.timeline_ui.picked.is_empty());
}
#[test]
fn markers_leave_the_bar_numbers_readable() {
    let mut a = ui();
    let mut m = example();
    m["markers"] = json!([{"id":8,"name":"Intro","beat":0.},{"id":9,"name":"Theme","beat":8.},{"id":10,"name":"Bridge gap","beat":16.}]);
    a.event(m);
    check_frame(&mut a, "RulerMarkers");
    let (_, y, _, h) = a.control_bounds("marker9").unwrap();
    assert!(y >= timeline::RULER + 14 && y + h <= timeline::RULER + 28);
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
        gesture(&mut a, (258, 120), 144, 0, 1)["op"],
        "project.setLoopRange"
    );
    a.event(json!({"kind":"down","x":258,"y":110,"shift":true}));
    let clear = a.event(json!({"kind":"up","x":258,"y":110,"shift":true}));
    assert_eq!(clear["args"], json!({"start":0.,"end":0.}));
}

#[test]
fn preferences_use_drafts_and_block_background_shortcuts() {
    let mut a = ui();
    click(&mut a, "page6");
    assert_eq!(click(&mut a, "cmd24576")["args"]["mode"], "general");
    a.event(json!({"kind":"preferences","mode":"general","values":{"AutoSaveEnabled":true,"AutoSaveIntervalSeconds":60,"FollowPlayhead":false,"StopUpdatesPlayhead":true,"DefaultZoomViewBars":32,"ZoomInSensitivity":25,"ZoomOutSensitivity":25}}));
    check_frame(&mut a, "Preferences");
    click(&mut a, "prefValue0");
    click(&mut a, "prefPlus1");
    assert!(a.event(json!({"kind":"key","key":"space","command":8192}))["op"].is_null());
    click(&mut a, "prefTab4");
    click(&mut a, "prefValue0");
    a.event(json!({"kind":"paste","text":"Studio"}));
    let patch = click(&mut a, "prefSave");
    assert_eq!(
        patch["args"]["patch"],
        json!({"AutoSaveEnabled":false,"AutoSaveIntervalSeconds":70,"artist":"Studio"})
    );
    a.event(json!({"kind":"preferences","mode":"general","error":"Outdated"}));
    assert_eq!(click(&mut a, "prefSave")["args"], patch["args"]);
    assert!(click(&mut a, "prefClose")["op"].is_null());
    assert_eq!(click(&mut a, "cmd24577")["args"]["mode"], "hardware");
}
#[test]
fn hardware_and_shortcut_changes_are_explicit() {
    let mut a = ui();
    a.event(json!({"kind":"preferences","mode":"hardware","values":{"backend":{"value":"ASIO","options":["ASIO","WASAPI"]},"buffer":{"value":"128","options":["128","256"]},"online":true,"xruns":0,"midiIn":[{"id":"dev3","name":"Controller","enabled":false}]}}));
    click(&mut a, "prefPick4");
    assert_eq!(
        click(&mut a, "prefOption1")["args"],
        json!({"mode":"hardware","field":"buffer","value":"256","before":"128"})
    );
    click(&mut a, "prefTab3");
    let midi = click(&mut a, "prefChannel0");
    assert_eq!(midi["args"]["value"], "dev3");
    assert_eq!(midi["args"]["before"], false);
    click(&mut a, "prefClose");
    click(&mut a, "page6");
    assert_eq!(click(&mut a, "shortcuts")["args"]["mode"], "keys");
    a.event(json!({"kind":"preferences","mode":"keys","values":[{"id":16395,"name":"Mixer","group":"View","keys":["F3"]}]}));
    click(&mut a, "prefAdd0");
    let binding = a.event(json!({"kind":"key","key":"p","binding":"ctrl + P","ctrl":true}));
    assert_eq!(binding["args"]["binding"], "ctrl + P");
    assert_eq!(binding["args"]["command"], 16395);
    assert_eq!(click(&mut a, "prefRemove0")["args"]["binding"], "F3");
    click(&mut a, "prefClose");
    a.event(json!({"kind":"key","key":"p","command":16395,"ctrl":true}));
    assert_eq!(a.page, Mix);
}
#[test]
fn visual_chain_preserves_addresses_and_exposes_settings() {
    let mut a = ui();
    let mut v = example();
    v["preferences"] =
        json!({"ShowBottomPanel":true,"ShowRightPanel":true,"MixerShowFxChain":true});
    v["lowerHeight"] = json!(172);
    let mut devices = vec![];
    for (i, (name, processor, values)) in [
        (
            "Poly Synth",
            "magda_polysynth",
            vec![("Cutoff", 1850.0, "Hz"), ("Resonance", 0.32, "")],
        ),
        (
            "Surgical EQ",
            "magda_eq",
            vec![("Band 1 Freq", 370.0, "Hz"), ("Band 1 Gain", -4.5, "dB")],
        ),
        (
            "Compressor",
            "magda_compressor",
            vec![
                ("Threshold", -26.0, "dB"),
                ("Ratio", 4.0, ""),
                ("Attack", 16.0, "ms"),
                ("Release", 130.0, "ms"),
            ],
        ),
        (
            "Tape Saturator",
            "magda_saturator",
            vec![("Drive", 8.0, "dB"), ("Mix", 0.45, "")],
        ),
        (
            "Room",
            "magda_reverb",
            vec![("Decay", 2.5, "s"), ("Mix", 0.25, "")],
        ),
    ]
    .into_iter()
    .enumerate()
    {
        let summary=values.into_iter().enumerate().map(|(j,(key,value,unit))|json!({"name":key,"index":j+2,"currentValue":value,"normalizedValue":0.7-j as f64*0.16,"unit":unit,"fraction":key=="Mix"})).collect::<Vec<_>>();
        devices.push(json!({"name":name,"processor":processor,"type":"effect","format":"internal","instrument":i==0,"trackId":0,"bypassed":i==4,"devicePath":{"trackId":0,"topLevelDeviceId":i+1},"summary":summary}));
    }
    devices[1]["bands"] =
        json!([{"hz":75,"db":-6},{"hz":370,"db":-4.5},{"hz":1400,"db":3},{"hz":8800,"db":5}]);
    v["devices"] = json!(devices);
    a.event(v);
    check_frame(&mut a, "ChainOverview");
    assert_eq!(
        click(&mut a, "device2_dock")["args"]["devicePath"],
        devices[2]["devicePath"]
    );
    assert_eq!(a.page, Arrange);
    click(&mut a, "slotFull2_pane");
    assert_eq!(a.page, Devices);
    check_frame(&mut a, "ChainControls");
    for (i, token) in [
        (0, "1.85 kHz"),
        (1, "370 Hz"),
        (2, "4.0:1"),
        (3, "45%"),
        (4, "Bypassed"),
    ] {
        assert!(
            a.nav
                .items
                .iter()
                .any(|(key, label)| key == &format!("device{i}") && label.contains(token))
        );
    }
    let bypass = click(&mut a, "bypass3");
    assert_eq!(bypass["args"]["devicePath"], devices[3]["devicePath"]);
    a.event(json!({"kind":"size","width":740,"height":460}));
    check_frame(&mut a, "ChainSmall");
    center(&a, "device2");
    click(&mut a, "page2");
    check_frame(&mut a, "ChainMixer");
}
#[test]
fn device_controls_and_routing() {
    let mut a = ui();
    click(&mut a, "page5");
    click(&mut a, "device0");
    a.event(json!({"kind":"reply","op":"devices.listParameters","value":[{"index":7,"name":"Cutoff","minValue":20,"maxValue":20000,"currentValue":600,"normalizedValue":0.48,"defaultValue":1000,"unit":"Hz","scale":"logarithmic"}]}));
    check_frame(&mut a, "DeviceControls");
    let reset = click(&mut a, "rackReset0");
    assert_eq!(reset["args"]["parameterIndex"], 7);
    assert_eq!(reset["args"]["value"], 1000.);
    click(&mut a, "rackValue0");
    a.event(json!({"kind":"paste","text":"777"}));
    let typed = click(&mut a, "accept");
    assert_eq!(typed["args"]["expectedName"], "Cutoff");
    assert_eq!(typed["args"]["value"], 777.);
    assert_eq!(click(&mut a, "rackTab1")["op"], "devicePresets.list");
    a.event(json!({"kind":"reply","op":"devicePresets.list","value":[{"name":"Soft piano","id":"opaque"}]}));
    assert_eq!(click(&mut a, "rackPreset0")["args"]["presetId"], "opaque");
    assert_eq!(click(&mut a, "rackTab2")["op"], "sidechains.get");
    a.event(json!({"kind":"reply","op":"sidechains.get","value":{"supportedTypes":["audio","midi"],"sourceEndpointId":"track:2","type":"audio","enabled":true,"supportsGain":true,"gainDb":-3,"gainDbMin":-60,"gainDbMax":24,"supportsListen":true,"supportedTapPoints":["preFx","postFader"],"tapPoint":"preFx"}}));
    check_frame(&mut a, "Sidechain");
    assert_eq!(
        click(&mut a, "rackSource1")["args"]["sourceEndpointId"],
        "track:1"
    );
    assert_eq!(click(&mut a, "rackTap")["args"]["tapPoint"], "postFader");
    assert_eq!(click(&mut a, "rackGain1")["args"]["gainDb"], -2.);
    assert_eq!(click(&mut a, "rackListen")["args"]["listen"], true);
    let clear = click(&mut a, "rackDisconnect");
    assert_eq!(
        clear["args"],
        json!({"ownerPath":a.device,"sourceEndpointId":null})
    );
    assert_eq!(click(&mut a, "rackRemove")["op"], "devices.remove");
}
#[test]
fn panels_share_arrangement_geometry() {
    let mut a = ui();
    let mut snap = example();
    snap["preferences"] =
        json!({"ShowLeftPanel":true,"ShowBottomPanel":true,"ShowRightPanel":true});
    snap["leftWidth"] = json!(245);
    snap["rightWidth"] = json!(270);
    snap["lowerHeight"] = json!(160);
    a.event(snap.clone());
    check_frame(&mut a, "Docked");
    assert_eq!((a.left(), a.end(), a.bottom()), (245, 1010, 569));
    let p = center(&a, "sizeBottom");
    let result = gesture(&mut a, p, 0, -42, 1);
    assert_eq!(result["args"]["bottom"], 200);
    let p = center(&a, "sizeLeft");
    assert_eq!(gesture(&mut a, p, 50, 0, 1)["op"], "workspace.layout");
    click(&mut a, "dockManager");
    assert_eq!(click(&mut a, "dockMute1")["args"]["trackId"], 1);
    assert_eq!(click(&mut a, "dockTrack2")["args"]["trackId"], 2);
    click(&mut a, "dockManager");
    assert_eq!(click(&mut a, "dockShow1")["args"]["inspector"], false);
    assert_eq!(click(&mut a, "popout")["args"]["title"], "Arrange");
    a.event(json!({"kind":"detached","page":2}));
    assert_eq!(a.page, Mix);
    assert!(a.docks.detached);
}
#[test]
fn samples_preview_filter_and_insert() {
    let mut a = ui();
    assert_eq!(click(&mut a, "samples")["args"]["mode"], "browse");
    assert_eq!(
        a.event(json!({"kind":"key","key":"space","command":8192}))["op"],
        V::Null
    );
    a.event(json!({"kind":"library","path":"D:/Samples","parent":"D:/","roots":["D:/Music","D:/Samples"],"entries":[
        {"name":"Soft bell.wav","path":"D:/Samples/Soft bell.wav","size":"3.9 MB"},
        {"name":"Cello.wav","path":"D:/Samples/Cello.wav","size":"2.1 MB"},
        {"name":"Percussion","path":"D:/Samples/Percussion","dir":true}]}));
    check_frame(&mut a, "Samples");
    click(&mut a, "libItem1");
    assert_eq!(
        click(&mut a, "libPlay")["args"]["path"],
        "D:/Samples/Cello.wav"
    );
    assert_eq!(click(&mut a, "libGain0")["args"]["gain"], 0.45);
    a.event(json!({"kind":"size","width":640,"height":410}));
    a.event(json!({"kind":"key","key":"b","text":"b"}));
    check_frame(&mut a, "SmallSamples");
    let insert = click(&mut a, "libUse");
    assert_eq!(insert["op"], "clips.loadSample");
    assert_eq!(insert["args"]["samplePath"], "D:/Samples/Soft bell.wav");
    assert_eq!(insert["args"]["placement"]["startBeat"], 3.5);
    assert_eq!(insert["args"]["placement"]["trackId"], 0);
    assert!(!a.library.open);
    a.event(json!({"kind":"key","key":"f12","command":16408}));
    assert_eq!(click(&mut a, "libExit")["args"]["mode"], "stop");
    a.event(json!({"kind":"library","entries":[]}));
    assert!(!a.library.open);
}
#[test]
fn folded_lanes_and_removed_bindings() {
    let mut a = ui();
    assert_eq!(
        a.event(json!({"kind":"key","key":"space","command":0,"defaultCommand":8192}))["op"],
        V::Null
    );
    a.event(json!({"kind":"key","key":"a","command":16403,"shift":true}));
    assert_eq!(a.page, Automation);
    assert!(a.folded);
    assert!(a.doc.element_by_id("curve3").is_none());
    click(&mut a, "expandLane3");
    assert!(!a.folded);
    center(&a, "curve3");
}
#[test]
fn replacement_is_cancelled_when_device_disappears() {
    let mut a = ui();
    a.device = a.model["devices"][0]["devicePath"].clone();
    assert_eq!(a.rack_action("rackReplace", 0)["op"], "devices.catalog");
    gallery_fixture(&mut a);
    click(&mut a, "add0");
    center(&a, "rackConfirm");
    let mut next = example();
    next["revision"] = json!(8);
    next["devices"] = json!([]);
    a.event(next);
    assert!(a.catalog.is_null());
    assert!(a.action("add0").is_null());
}

#[test]
fn studio_history_and_layouts() {
    let mut a = ui();
    assert_eq!(click(&mut a, "history")["args"]["mode"], "history");
    a.event(json!({"kind":"studio","mode":"history","entries":[{"id":"20","name":"Start of history","saved":true},{"id":"21","name":"Add MIDI clip","current":true}]}));
    check_frame(&mut a, "History");
    click(&mut a, "studioStep0");
    let jump = click(&mut a, "studioJump");
    assert_eq!(jump["args"]["step"], "20");
    assert_eq!(jump["args"]["current"], "21");
    click(&mut a, "studioName");
    a.event(json!({"kind":"key","key":"x","text":"x"}));
    assert_eq!(click(&mut a, "studioName")["args"]["name"], "x");
    click(&mut a, "studioClose");
    a.event(json!({"kind":"size","width":640,"height":410}));
    a.event(json!({"kind":"studio","mode":"layouts","entries":[{"page":2,"headers":true,"inspector":false,"lower":true,"left":234,"right":245,"bottom":168},null,null]}));
    check_frame(&mut a, "Layouts");
    assert!(click(&mut a, "studioSave0")["op"].is_null());
    assert_eq!(click(&mut a, "studioSave0")["args"]["replace"], true);
    assert_eq!(click(&mut a, "studioRecall0")["args"]["left"], 234);
    assert_eq!(a.page, Mix);
    a.event(json!({"kind":"studio","mode":"help","version":"1.0"}));
    check_frame(&mut a, "Guide");
    assert_eq!(click(&mut a, "studioKeys")["op"], "workspace.preferences");
}

#[test]
fn keyboard_focus_is_scoped_to_visible_controls() {
    let mut a = ui();
    let tab = json!({"kind":"key","key":"tab","ctrl":true});
    let label = a.event(tab.clone());
    assert!(s(&label["focus"]).contains("Search commands"));
    let menu = a.event(json!({"kind":"key","key":"return"}));
    assert_eq!(menu["op"], "workspace.menu");
    assert_eq!(menu["focus"], "MAGDA");
    a.event(json!({"kind":"studio","mode":"help"}));
    assert_eq!(a.event(tab.clone())["focus"], "Close");
    check_frame(&mut a, "Focus");
    assert_eq!(a.event(tab)["focus"], "Keyboard shortcuts");
    assert_eq!(
        a.event(json!({"kind":"key","key":"return"}))["op"],
        "workspace.preferences"
    );
}
#[test]
fn marker_click_move_rename_and_delete() {
    let mut a = ui();
    let mut m = example();
    m["markers"] = json!([{"id":8,"name":"Theme","beat":8.0}]);
    a.event(m);
    let p = center(&a, "marker8");
    assert_eq!(click(&mut a, "marker8")["args"]["mode"], "go");
    let drag = gesture(&mut a, (210 + 192 + 2, 114), 48, 0, 1);
    assert_eq!(drag["args"]["beat"], 10.);
    assert_eq!(drag["args"]["oldBeat"], 8.);
    gesture(&mut a, p, 0, 0, 2);
    a.event(json!({"kind":"key","key":"b","text":"B"}));
    let rename = a.event(json!({"kind":"key","key":"return"}));
    assert_eq!(rename["args"]["name"], "B");
    a.event(json!({"kind":"down","x":p.0,"y":p.1,"right":true}));
    assert_eq!(
        click(&mut a, "context_deleteMarker")["args"]["mode"],
        "delete"
    );
    a.event(json!({"kind":"down","x":234,"y":104,"right":true}));
    assert_eq!(click(&mut a, "context_hereMarker")["args"]["beat"], 1.);
}

#[test]
fn progress_blocks_edits_and_discard_is_explicit() {
    let mut a = ui();
    let mut progress = json!({"kind":"notice","id":21,"title":"Export audio","working":true,"body":"Rendering   /   Session.wav","progress":632,"cancel":"Cancel"});
    a.event(progress.clone());
    check_frame(&mut a, "Render");
    assert_eq!(
        a.event(json!({"kind":"key","key":"space","command":8192}))["op"],
        V::Null
    );
    let cancel = click(&mut a, "noticeCancel");
    assert_eq!(cancel["args"], json!({"id":21,"choice":0}));
    progress["cancelling"] = json!(true);
    a.event(progress);
    assert!(a.doc.element_by_id("noticeCancel").is_none());
    assert_eq!(a.event(json!({"kind":"key","key":"escape"}))["op"], V::Null);
    a.event(json!({"kind":"notice","id":22,"title":"Recover Unsaved Project","body":"Studio session","accept":"Recover","alternate":"Discard","cancel":"Cancel"}));
    assert_eq!(a.event(json!({"kind":"key","key":"return"}))["op"], V::Null);
    assert_eq!(click(&mut a, "noticeAlternate")["op"], V::Null);
    assert_eq!(
        click(&mut a, "noticeAlternate")["args"],
        json!({"id":22,"choice":2})
    );
    a.event(json!({"kind":"notice"}));
    assert!(a.doc.element_by_id("noticeAlternate").is_none());
    center(&a, "play");
}

#[test]
fn nested_chains_zones_and_sampler_preserve_path() {
    let mut a = ui();
    let mut model = example();
    let rack = json!({"trackId":0,"steps":[{"kind":"rack","id":5}]});
    let chain = json!({"trackId":0,"steps":[{"kind":"rack","id":5},{"kind":"chain","id":2}]});
    model["racks"] = json!([{"trackId":0,"id":5,"nodePath":rack,"name":"Strings","chainIds":[2]}]);
    model["chains"] = json!([{"id":2,"rackId":5,"nodePath":chain,"name":"Room","deviceIds":[21],"muted":false,"pan":0.0,"volumeDb":-3.0,"outputIndex":0,"zones":{"keyLow":26,"keyHigh":88,"velocityLow":1,"velocityHigh":127,"roundRobin":true}}]);
    a.event(model.clone());
    click(&mut a, "page5");
    click(&mut a, "nodeBrowser");
    click(&mut a, "nodeRack0");
    assert_eq!(click(&mut a, "nodeBypass")["args"]["rackPath"], rack);
    click(&mut a, "nodeBack");
    click(&mut a, "nodeChain0");
    check_frame(&mut a, "Chain");
    assert_eq!(
        click(&mut a, "nodeMute")["args"],
        json!({"chainPath":chain,"muted":true})
    );
    assert_eq!(click(&mut a, "nodeGain1")["args"]["volumeDb"], -2.0);
    click(&mut a, "nodeZones");
    assert_eq!(
        click(&mut a, "nodeRobin")["args"]["zones"]["roundRobin"],
        false
    );
    click(&mut a, "nodeZone0");
    a.event(json!({"kind":"key","key":"3","text":"32"}));
    let zone = click(&mut a, "accept");
    assert_eq!(zone["args"]["zones"]["keyLow"], 32);
    click(&mut a, "nodeZones");
    a.event(json!({"kind":"size","width":640,"height":410}));
    check_frame(&mut a, "SmallChain");
    click(&mut a, "nodeSampler");
    a.event(json!({"kind":"library","path":"D:/Samples","entries":[{"name":"Bell.wav","path":"D:/Samples/Bell.wav"}]}));
    assert_eq!(
        click(&mut a, "libUse")["args"],
        json!({"parentPath":chain,"samplePath":"D:/Samples/Bell.wav"})
    );
    click(&mut a, "nodeDevice");
    a.event(
        json!({"kind":"reply","op":"devices.catalog","value":[{"catalogId":"fx","name":"Delay"}]}),
    );
    assert_eq!(
        click(&mut a, "add0")["args"],
        json!({"parentPath":chain,"catalogId":"fx"})
    );
    model["chains"] = json!([]);
    model["revision"] = json!(8);
    a.event(model);
    assert!(a.catalog.is_null());
    assert!(a.action("add0").is_null());
}

#[test]
fn waveform_source_coordinates_and_warp_are_distinct() {
    let mut a = ui();
    let mut m = example();
    let c = &mut m["clips"][0];
    c["type"] = json!("audio");
    c["peaks"] = json!((0..256).map(|i| 40 + (i * 97) % 184).collect::<Vec<_>>());
    c["audio"] = json!({"source":{"path":"D:/Samples/Cello.wav","sampleRate":48000},"sourceStartSeconds":2.0,"sourceLengthSeconds":4.0,"warped":true,"markers":[{"source":0,"warp":0},{"source":3,"warp":3.5},{"source":8,"warp":8}],"gainEnvelope":[{"sourceSeconds":3.0,"gainDb":-6.,"curve":"linear"},{"sourceSeconds":5.0,"gainDb":-18.,"curve":"linear"}],"tempo":120,"stretch":"signalsmith","playback":"beat","fadeInCurve":"linear","fadeOutCurve":"linear"});
    a.event(m.clone());
    let clip = center(&a, "clip12");
    gesture(&mut a, clip, 0, 0, 2);
    check_frame(&mut a, "Waveform");
    assert_eq!(click(&mut a, "waveReverse")["args"]["reversed"], true);
    let canvas = center(&a, "waveCanvas");
    let msg = gesture(&mut a, canvas, 0, 0, 2);
    assert_eq!(msg["op"], "workspace.wave");
    assert_eq!(msg["args"]["source"], 4.);
    assert_eq!(msg["args"]["mode"], "add");
    let point = center(&a, "wavePoint0");
    let moved = gesture(&mut a, point, 30, 10, 1);
    assert_eq!(moved["args"]["before"], 3.);
    assert!(n(&moved["args"]["source"]) > 3.);
    click(&mut a, "waveField2");
    a.event(json!({"kind":"key","key":"1","text":"1"}));
    assert_eq!(click(&mut a, "waveApply")["args"]["fadeInSeconds"], 1.);
    click(&mut a, "waveWarp");
    a.event(json!({"kind":"size","width":640,"height":410}));
    check_frame(&mut a, "SmallWarp");
    let marker = center(&a, "wavePoint1");
    let moved = gesture(&mut a, marker, 35, 0, 1);
    assert_eq!(moved["args"]["source"], 3.);
    assert!(n(&moved["args"]["target"]) > 3.5);
    m["revision"] = json!(8);
    m["selection"]["clipId"] = json!(13);
    a.event(m);
    assert!(a.wave.clip.is_none());
}

#[test]
fn session_scene_slot_capture_and_launch_options() {
    let mut a = ui();
    let mut model = example();
    model["capture"] = json!({"performanceCapture":true,"slotRecording":true});
    model["session"]["slots"] = json!([{"trackId":0,"sceneId":40,"sceneIndex":0,"clipId":12,"state":"queued","launchSettings":{"launchMode":"trigger","launchQuantize":"1/4","followAction":"none","followActionLoopCount":2,"followActionDelayBeats":1.0}},{"trackId":1,"sceneId":40,"sceneIndex":0,"recordArmed":true}]);
    a.event(model.clone());
    assert_eq!(click(&mut a, "page1")["sessionVisible"], true);
    let context = |a: &mut Workspace, key: &str| {
        let (x, y) = center(a, key);
        a.event(json!({"kind":"down","x":x,"y":y,"right":true}));
    };
    context(&mut a, "launch0");
    assert_eq!(
        click(&mut a, "perfCopy")["args"],
        json!({"sceneId":40,"copyClips":true})
    );
    context(&mut a, "launch0");
    assert!(click(&mut a, "perfRemove")["op"].is_null());
    assert_eq!(
        click(&mut a, "perfDelete")["args"],
        json!({"sceneId":40,"populatedPolicy":"deleteClips"})
    );
    context(&mut a, "fire12");
    check_frame(&mut a, "LaunchOptions");
    assert_eq!(
        click(&mut a, "perfQuant")["args"],
        json!({"clipId":12,"launchQuantize":"1/8"})
    );
    context(&mut a, "slot1_0");
    assert_eq!(
        click(&mut a, "perfRecord")["args"],
        json!({"trackId":1,"sceneId":40,"occupiedPolicy":"fail"})
    );
    a.event(json!({"kind":"tick","transport":model["transport"],"session":model["session"],"capture":model["capture"],"recordings":[{"id":"take","kind":"session.slotRecording"}]}));
    assert_eq!(click(&mut a, "perfFinish")["args"], json!({"jobId":"take"}));
    assert!(a.doc.element_by_id("perfCapture").is_none());
}

#[test]
fn lane_and_point_options_are_scoped_to_the_visible_target() {
    let mut a = ui();
    click(&mut a, "page4");
    click(&mut a, "newlane");
    let msg = click(&mut a, "laneCreate4");
    assert_eq!(msg["args"]["type"], "clip_based");
    assert_eq!(msg["args"]["target"]["kind"], "track_pan");
    assert_eq!(msg["args"]["target"]["devicePath"]["trackId"], 0);
    click(&mut a, "laneOptions3");
    click(&mut a, "laneClear");
    assert_eq!(click(&mut a, "laneConfirm")["args"]["laneId"], 3);
    let (x, y) = center(&a, "point3_0");
    a.event(json!({"kind":"down","right":true,"x":x,"y":y}));
    let msg = click(&mut a, "laneStep");
    assert_eq!(msg["args"]["points"][0]["curve"], "step");
    assert_eq!(msg["args"]["points"][1]["curve"], "bezier");
    a.event(json!({"kind":"down","right":true,"x":x,"y":y}));
    assert_eq!(rows(&click(&mut a, "laneDrop")["args"]["points"]).len(), 1);
}

#[test]
fn recent_capture_selects_frozen_range_and_blocks_empty_audio() {
    let mut a = ui();
    assert_eq!(
        a.event(json!({"kind":"key","command":0x200c}))["op"],
        "workspace.recent"
    );
    a.event(json!({"kind":"recent","serial":31,"enabled":true,"available":true,"from":0.25,"to":0.8,"seconds":20,
        "peaks":(0..500).map(|i|if i>105{(i%23) as f64/25.}else{0.}).collect::<Vec<_>>(),
        "notes":[{"from":0.4,"to":0.53,"key":67},{"from":0.52,"to":0.78,"key":60},{"from":0.6,"to":0.77,"key":64}]}));
    check_frame(&mut a, "Recent");
    assert_eq!(click(&mut a, "recentPlay")["args"]["serial"], 31);
    a.event(json!({"kind":"recentStatus","playing":true}));
    let (x, y, w, _) = a.recent_area();
    assert_eq!(
        gesture(&mut a, (x + w * 3 / 4, y + 62), -w / 4, 0, 1)["args"]["mode"],
        "stop"
    );
    a.event(json!({"kind":"recentStatus","playing":false}));
    let req = click(&mut a, "recentMidi");
    assert!((n(&req["args"]["from"]) - 0.5).abs() < 0.005);
    assert_eq!(req["args"]["mode"], "midi");
    gesture(&mut a, (x + 1, y + 30), w / 8, 0, 1);
    assert!(a.doc.element_by_id("recentAudio").is_none());
    assert!(a.doc.element_by_id("recentMidi").is_none());
    a.event(json!({"kind":"recentStatus","status":"Expired"}));
    assert_eq!(a.recent.status, "Expired");
    assert_eq!(click(&mut a, "recentClose")["args"]["mode"], "close");
}
#[test]
fn console_preserves_drafts_and_requires_explicit_send() {
    let mut a = ui();
    assert_eq!(click(&mut a, "chatOpen")["op"], "workspace.console");
    let data = json!({"kind":"console","ready":true,"external":true,"target":"Piano","context":true,"history":"MAGDA\n\nReview the selection.\n<test> & data"});
    a.event(data.clone());
    assert!(a.event(json!({"kind":"paste","text":"My draft"}))["op"].is_null());
    assert!(a.event(json!({"kind":"key","key":"return"}))["op"].is_null());
    a.event(json!({"kind":"paste","text":"Line two"}));
    a.event(data.clone());
    a.event(json!({"kind":"size","width":800,"height":480}));
    check_frame(&mut a, "SmallConsole");
    assert_eq!(click(&mut a, "chatProvider")["args"]["mode"], "providers");
    let mut providers = data.clone();
    providers["choices"] = json!(["MAGDA agents", "Ascend Code", "New conversation"]);
    a.event(providers);
    assert!(click(&mut a, "chatOption0")["op"].is_null());
    assert_eq!(click(&mut a, "chatChoose")["args"]["label"], "MAGDA agents");
    a.event(json!({"kind":"key","key":"escape"}));
    assert!(a.console.draft.is_some());
    click(&mut a, "chatClose");
    assert!(!a.console.data.is_object());
    // A reply that was already on its way leaves the dialog closed.
    a.event(data.clone());
    assert!(!a.console.data.is_object());
    click(&mut a, "chatOpen");
    a.event(data);
    let send = click(&mut a, "chatSend");
    assert_eq!(send["args"]["text"], "My draft\nLine two");
    assert_eq!(send["args"]["target"], "Piano");
    assert_eq!(send["args"]["external"], true);
    a.event(json!({"kind":"console","ready":true,"accepted":true,"busy":true,"waiting":true}));
    assert!(a.console.draft.is_none());
    assert_eq!(click(&mut a, "chatStop")["args"]["mode"], "stop");
}

#[test]
fn modulation_links_use_wire_indices_and_cancel_on_revision_change() {
    let mut a = ui();
    click(&mut a, "page5");
    click(&mut a, "device0");
    a.event(json!({"kind":"reply","op":"devices.listParameters","value":[{"index":7,"name":"Cutoff"},{"index":93,"name":"Pan"}]}));
    assert_eq!(click(&mut a, "modOpen")["op"], "mods.list");
    a.event(json!({"kind":"reply","op":"mods.list","devicePath":a.device,"modelRevision":a.model["revision"],"sources":[{"modId":3,"name":"Drift","type":"lfo","rate":1.75,"waveform":"triangle","enabled":true,"links":[{"target":{"paramIndex":93},"amount":0.4,"bipolar":true}]}]}));
    check_frame(&mut a, "Modulation");
    let cut = click(&mut a, "modLink1");
    assert_eq!(cut["op"], "mods.unlink");
    assert_eq!(cut["args"]["modId"], 3);
    assert_eq!(cut["args"]["parameterIndex"], 93);
    click(&mut a, "modField7");
    a.event(json!({"kind":"paste","text":"-0.35"}));
    click(&mut a, "modApply");
    click(&mut a, "modBipolar");
    let link = click(&mut a, "modLink0");
    assert_eq!(link["args"]["amount"], -0.35);
    assert_eq!(link["args"]["parameterIndex"], 7);
    assert_eq!(link["args"]["bipolar"], true);
    assert_eq!(click(&mut a, "modNew1")["args"]["type"], "envelope");
    assert_eq!(click(&mut a, "modMacros")["op"], "macros.list");
    a.event(json!({"kind":"reply","op":"macros.list","devicePath":a.device,"modelRevision":a.model["revision"],"sources":[{"macroIndex":9,"name":"Brightness","value":0.4}]}));
    a.event(json!({"kind":"size","width":640,"height":410}));
    check_frame(&mut a, "SmallMacros");
    click(&mut a, "modField6");
    a.event(json!({"kind":"paste","text":"0.57"}));
    let value = click(&mut a, "modApply");
    assert_eq!(value["op"], "macros.setValue");
    assert_eq!(value["args"]["macroIndex"], 9);
    assert_eq!(value["args"]["value"], 0.57);
    let mut next = example();
    next["revision"] = json!(231);
    a.event(next);
    assert!(!a.modulation.open);
}

#[test]
fn timeline_tools_are_scoped_and_bars_respond_to_position_preferences() {
    let mut a = ui();
    let mut data = example();
    data["preferences"] =
        json!({"ScrollbarOnLeft":true,"DefaultTimelineLengthBars":96,"MixerShowFxChain":true});
    a.event(data.clone());
    let (x, y) = center(&a, "scrollRows");
    assert!(x < 12);
    gesture(&mut a, (x, y), 0, 800, 1);
    assert!(a.scroll > 0);
    gesture(&mut a, (x, y), 0, -800, 1);
    assert_eq!(a.scroll, 0);
    let p = center(&a, "scrollTime");
    gesture(&mut a, p, 90, 0, 1);
    assert!(a.start > 20.);
    gesture(&mut a, p, -1000, 0, 1);
    assert_eq!(a.start, 0.);
    click(&mut a, "studioTools");
    check_frame(&mut a, "EditTools");
    click(&mut a, "editTool3");
    assert_eq!(click(&mut a, "clip12")["op"], "clips.split");
    click(&mut a, "studioTools");
    click(&mut a, "editTool1");
    assert_eq!(
        gesture(&mut a, (630, 172), 72, 0, 1)["args"]["lengthBeats"],
        3.
    );
    click(&mut a, "page3");
    assert_eq!(a.tool(), 0);
    a.event(json!({"kind":"key","command":0x400c}));
    click(&mut a, "editTool1");
    let point = center(&a, "pitch60");
    let add = gesture(&mut a, (131, point.1), 30, 0, 1);
    assert_eq!(add["op"], "clips.addMidiNote");
    click(&mut a, "page2");
    check_frame(&mut a, "MixerFx");
    assert_eq!(click(&mut a, "device0_mix")["op"], "devices.listParameters");
    assert_eq!(a.page, Mix);
    data["preferences"]["MainViewScrollbarsAutoHide"] = json!(true);
    a.event(data);
    click(&mut a, "page0");
    for _ in 0..28 {
        a.event(json!({"kind":"tick"}));
    }
    assert!(a.doc.element_by_id("scrollRows").is_none());
    a.event(json!({"kind":"move","x":4,"y":150}));
    assert!(a.doc.element_by_id("scrollRows").is_some());
}

#[test]
fn sound_reads_one_frequency_across_every_panel() {
    let mut a = ui();
    let mut v = example();
    v["tracks"][2]["soloed"] = json!(false);
    a.event(v.clone());
    click(&mut a, "page8");
    a.event(json!({"kind":"size","width":1600,"height":900}));
    check_frame(&mut a, "SoundIdle");
    for i in 0..60 {
        a.event(sound_frame(i));
    }
    check_frame(&mut a, "Sound");
    // Track 1 alone holds this band, so pointing there names it.
    let (x, y, w, _) = a.area("soundView0").unwrap();
    let at = x + w * 3 / 10;
    a.event(json!({"kind":"move","x":at,"y":y+30}));
    let text = |a: &Workspace| a.sound.shown["soundReadout"].clone();
    let read = text(&a);
    assert!(read.contains("Loudest: Cello ensemble"), "{read}");
    let hz = read.split(" \u{b7} ").next().unwrap().to_owned();
    let (_, y, _, _) = a.area("soundView2").unwrap();
    a.event(json!({"kind":"move","x":at,"y":y+30}));
    assert!(text(&a).starts_with(&hz));
    check_frame(&mut a, "SoundPointer");
    let (_, y, _, _) = a.area("soundView0").unwrap();
    assert_eq!(gesture(&mut a, (at, y + 30), 0, 0, 1)["args"]["trackId"], 1);

    // Muted tracks are not heard, so they own nothing.
    v["tracks"][1]["muted"] = json!(true);
    a.event(v);
    a.event(json!({"kind":"move","x":at,"y":y+30}));
    assert!(!text(&a).contains("Cello ensemble"));

    let (x, y, w, h) = a.area("soundView7").unwrap();
    let seek = gesture(&mut a, (x + w / 2, y + h / 2), 0, 0, 1);
    assert_eq!(seek["op"], "transport.seek");
    for k in 0..7 {
        a.event(json!({"kind":"act","name":format!("soundLarge{k}")}));
        check_frame(&mut a, &format!("SoundLarge{k}"));
        a.event(json!({"kind":"key","key":"escape"}));
        assert!(a.sound.large.is_none());
    }
    click(&mut a, "soundLoads");
    let mut data = sound_frame(61);
    data["sound"]["load"] = json!({"cpu":0.25,"entries":[{"track":1,"name":"Piano","ahead":0.1,"callback":0.08},{"track":1,"child":true,"name":"Reverb","ahead":0.05,"callback":0.03}]});
    data["sound"]["health"] = json!({"callbackLoad":0.32,"xrunCount":2});
    assert_eq!(a.event(data)["loadsVisible"], true);
    check_frame(&mut a, "SoundLoad");
}
pub(super) fn sound_frame(i: usize) -> V {
    let mut sound = analysis_packet(i);
    let time = i as f64 * 0.11;
    let dots: Vec<_> = (0..256)
        .flat_map(|k| {
            let t = k as f64 * 0.23 + time;
            [(t.sin() * 14000.) as i32, ((t + 0.5).sin() * 12000.) as i32]
        })
        .collect();
    sound["dots"] = json!(dots);
    for (key, v) in [
        ("momentary", -14.3 + 4. * time.sin()),
        ("short", -15.5 + time.cos()),
        ("integrated", -16.1),
        ("peak", -1.4),
        ("correlation", 0.62),
    ] {
        sound[key] = json!(v);
    }
    let tracks: Vec<_> = (0..12)
        .map(|t| {
            let bands: Vec<_> = (0..64)
                .map(|b| {
                    let centre = [44., 19., 30., 50., 36., 58., 40., 7., 11., 54., 60., 25.][t];
                    let d = (b as f64 - centre) / 4.5;
                    -90. + (64. + 7. * (time * 2. + t as f64).sin()) * (-d * d).exp()
                })
                .collect();
            json!({"id":t,"bands":bands})
        })
        .collect();
    let stereo: Vec<_> = (0..20)
        .map(|k| {
            if k == 19 {
                V::Null
            } else {
                json!(0.9 - (k as f64 * 0.5).sin().abs() * 1.2)
            }
        })
        .collect();
    let level = |k: f64| json!((time * 3. + k).sin().abs() * 0.8);
    let meters: Vec<_> = (0..12)
        .map(|t| json!({"trackId":t,"peakL":level(t as f64),"peakR":level(t as f64 + 0.3)}))
        .collect();
    json!({"kind":"tick","uiPulse":i.is_multiple_of(2),"transport":{"positionBeats":3.5+time,"playing":true},
        "meters":{"master":{"peakL":level(0.),"peakR":level(0.4)},"tracks":meters},
        "sound":sound,"spectra":{"kind":"spectra","tracks":tracks,"stereo":stereo}})
}

#[test]
fn remote_client_permissions_are_staged_and_explicit() {
    let mut a = ui();
    a.event(json!({"kind":"preferences","mode":"general","values":{"AutoSaveEnabled":true}}));
    assert_eq!(click(&mut a, "clientOpen")["op"], "workspace.clients");
    a.event(json!({"kind":"size","width":640,"height":410}));
    a.event(json!({"kind":"clients","entries":[{"name":"Preview","ports":"websocket","version":"shown","flags":{"read":true,"edit":false,"session":false,"hardware-midi":false,"transport":false}}]}));
    assert!(a.doc.element_by_id("clientApply").is_none());
    assert!(click(&mut a, "clientScope1")["op"].is_null());
    check_frame(&mut a, "SmallPermissions");
    assert!(click(&mut a, "clientApply")["op"].is_null());
    let change = click(&mut a, "clientApply");
    assert_eq!(change["args"]["version"], "shown");
    assert_eq!(change["args"]["flags"]["read"], true);
    assert_eq!(change["args"]["flags"]["edit"], true);
    assert_eq!(change["args"]["flags"]["hardware-midi"], false);
    assert!(click(&mut a, "clientForget")["op"].is_null());
    assert!(a.event(json!({"kind":"key","key":"escape"}))["op"].is_null());
    assert!(a.prefs.is_some());
    a.event(json!({"kind":"notice","id":34,"title":"Remote client permissions","body":"Denied","accept":"Review","alternate":"Allow and save","confirmAlternate":"Confirm access","cancel":"Keep read-only"}));
    assert!(a.event(json!({"kind":"key","key":"return"}))["op"].is_null());
    assert!(click(&mut a, "noticeAlternate")["op"].is_null());
    assert_eq!(
        a.event(json!({"kind":"key","key":"escape"}))["args"]["choice"],
        0
    );
}

#[test]
fn harmony_is_a_draft_and_preset_replacement_is_explicit() {
    let mut a = ui();
    assert_eq!(click(&mut a, "musicOpen")["op"], "chordTrack.get");
    let chord = json!({"clipId":20,"startBeat":2.,"clipBeat":2.,"lengthBeats":4.,"name":"A3 min"});
    a.event(json!({"kind":"reply","op":"chordTrack.get","value":{"chords":[chord]},"qualities":["maj","min","dim"]}));
    let send = click(&mut a, "musicSend");
    assert_eq!(send["args"]["occupiedPolicy"], "fail");
    assert_eq!(send["args"]["instrumentPolicy"], "preserve_target");
    assert_eq!(send["args"]["startBeat"], 0.);
    let detect = click(&mut a, "musicDetect");
    assert_eq!(detect["args"]["sourceClipId"], 12);
    assert_eq!(detect["args"]["endBeat"], 8.);
    a.event(json!({"kind":"reply","op":"chordTrack.detect","value":{"chords":[{"root":"E","quality":"min","startBeat":0.,"lengthBeats":4.,"confidence":0.8}]}}));
    click(&mut a, "musicAdd");
    click(&mut a, "musicRoot");
    check_frame(&mut a, "Chords");
    assert!(click(&mut a, "musicApply")["op"].is_null());
    let apply = click(&mut a, "musicApply");
    assert_eq!(apply["op"], "chordTrack.replaceProgression");
    assert!(apply["args"]["chords"][0]["confidence"].is_null());
    assert_eq!(apply["args"]["chords"][1]["root"], "C#");
    assert_eq!(click(&mut a, "musicTab1")["op"], "grooves.list");
    a.event(json!({"kind":"reply","op":"grooves.list","value":["Swing"]}));
    assert_eq!(click(&mut a, "musicUse")["args"]["grooveTemplate"], "Swing");
    click(&mut a, "musicCustom");
    a.event(json!({"kind":"size","width":640,"height":410}));
    let pt = center(&a, "musicOffset3");
    gesture(&mut a, pt, 0, -25, 1);
    click(&mut a, "musicName");
    a.event(json!({"kind":"paste","text":"Swing"}));
    a.event(json!({"kind":"key","key":"return"}));
    check_frame(&mut a, "SmallGroove");
    assert!(click(&mut a, "musicSave")["op"].is_null());
    assert_eq!(
        click(&mut a, "musicSave")["args"]["latenessProportions"][3],
        0.2
    );
    assert_eq!(click(&mut a, "musicTab2")["op"], "trackPresets.list");
    a.event(json!({"kind":"reply","op":"trackPresets.list","value":[{"id":"one","name":"Piano","category":"Keys"}]}));
    assert_eq!(click(&mut a, "musicNewTrack")["args"]["presetId"], "one");
    assert!(click(&mut a, "musicReplace")["op"].is_null());
    assert_eq!(click(&mut a, "musicReplace")["op"], "tracks.applyPreset");
}

#[test]
fn database_results_keep_relevance_and_require_search_before_insertion() {
    let mut a = ui();
    click(&mut a, "samples");
    a.event(json!({"kind":"library","path":"D:/Samples","entries":[]}));
    assert_eq!(click(&mut a, "libIndex")["args"]["mode"], "database");
    let hits = json!({"kind":"library","indexed":true,"path":"D:/Samples","more":true,"entries":[{"name":"Warm percussion","size":"122 BPM","id":44,"detail":"loop / drums","path":"D:/Samples/Beat.wav"},{"name":"A bell","size":"14 KB","id":2,"path":"D:/Samples/Bell.wav"}]});
    a.event(hits.clone());
    assert_eq!(click(&mut a, "libSimilar")["args"]["seed"], 44);
    a.event(hits.clone());
    a.event(json!({"kind":"paste","text":"drums"}));
    assert!(a.doc.element_by_id("libUse").is_none());
    let q = a.event(json!({"kind":"key","key":"return"}));
    assert_eq!(q["args"]["query"], "drums");
    assert_eq!(q["args"]["seed"], -1);
    a.event(hits.clone());
    a.event(json!({"kind":"size","width":640,"height":410}));
    check_frame(&mut a, "SmallIndex");
    assert_eq!(click(&mut a, "libNext")["args"]["offset"], 64);
    a.event(hits);
    assert_eq!(
        click(&mut a, "libUse")["args"]["samplePath"],
        "D:/Samples/Beat.wav"
    );
}

#[test]
fn locate_is_immediate_and_conversion_choices_are_per_notice() {
    let mut a = ui();
    a.w = 640;
    a.h = 410;
    a.event(json!({"kind":"notice","id":98,"title":"Missing audio","body":"Samples missing","accept":"Search folder","alternate":"Locate files","confirmAlternate":"","cancel":"Keep offline"}));
    assert_eq!(
        click(&mut a, "noticeAlternate")["args"],
        json!({"id":98,"choice":2})
    );
    let mut msg = json!({"kind":"notice","id":99,"title":"Open as a MAGDA Engine project?","body":"Save a converted copy alongside your project.","accept":"Create it","cancel":"Not now","option":"Don't ask again"});
    a.event(msg.clone());
    click(&mut a, "noticeOption");
    check_frame(&mut a, "SmallConversion");
    assert_eq!(
        click(&mut a, "noticeCancel")["args"],
        json!({"id":99,"choice":0,"checked":true})
    );
    msg["id"] = 100.into();
    a.event(msg);
    assert_eq!(
        click(&mut a, "noticeAccept")["args"],
        json!({"id":100,"choice":1,"checked":false})
    );
}

#[test]
fn lfo_curve_preview_is_local_and_apply_keeps_source_identity() {
    let mut a = ui();
    click(&mut a, "page5");
    click(&mut a, "device0");
    a.event(json!({"kind":"reply","op":"mods.list","devicePath":a.device,"modelRevision":a.model["revision"],"sources":[{"modId":3,"name":"Drift","type":"lfo","waveform":"custom"}]}));
    assert_eq!(click(&mut a, "modNew4")["args"]["waveform"], "custom");
    assert_eq!(click(&mut a, "modCurve")["args"]["mode"], "open");
    a.event(json!({"kind":"reply","op":"workspace.curve","mode":"open","before":[],"preset":0}));
    a.event(json!({"kind":"size","width":640,"height":410}));
    let r = click(&mut a, "curvePreset1");
    assert_eq!(r["args"]["mode"], "preview");
    let p = center(&a, "curveNode1");
    let upd = gesture(&mut a, p, 40, 50, 1);
    assert_eq!(upd["args"]["mode"], "preview");
    assert!(n(&upd["args"]["points"][1][1]) < 0.9);
    click(&mut a, "curveMode");
    check_frame(&mut a, "SmallCurve");
    let apply = click(&mut a, "curveApply");
    assert_eq!(apply["args"]["mode"], "apply");
    assert_eq!(apply["args"]["modId"], 3);
    assert_eq!(apply["args"]["devicePath"], a.device);
    assert_eq!(apply["args"]["points"][1][3], 2);
    assert_eq!(apply["args"]["before"], json!([]));
    assert!(click(&mut a, "curveCancel")["op"].is_null());
    center(&a, "modCurve");
}

#[test]
fn provider_setup_never_uses_general_paste_or_sends_an_edited_key() {
    let mut a = ui();
    a.event(json!({"kind":"size","width":640,"height":410}));
    a.event(json!({"kind":"preferences","mode":"general","values":{}}));
    assert_eq!(click(&mut a, "providerOpen")["args"]["mode"], "list");
    a.event(json!({"kind":"providers","entries":[{"provider":"openai_chat","name":"OpenAI","configured":false},{"provider":"anthropic","name":"Anthropic","configured":true},{"name":"Gemini"},{"name":"DeepSeek"},{"name":"OpenRouter"}]}));
    check_frame(&mut a, "SmallProviders");
    assert!(a.event(json!({"kind":"key","key":"v","ctrl":true}))["op"].is_null());
    assert_eq!(
        click(&mut a, "providerPaste0")["args"],
        json!({"mode":"paste","provider":"openai_chat","configured":false})
    );
    assert_eq!(
        click(&mut a, "providerRemove1")["args"],
        json!({"mode":"remove","provider":"anthropic","configured":true})
    );
    click(&mut a, "providerClose");
    center(&a, "providerOpen");
}

#[test]
fn internal_instruments_open_grouped_controls_and_preview_drags() {
    let mut a = ui();
    let mut model = example();
    model["devices"][0]["format"] = json!("internal");
    model["devices"][0]["instrument"] = json!(true);
    model["devices"][0]["name"] = json!("Poly Synth");
    a.event(model);
    let open = a.event(json!({"kind":"key","key":"F11","command":0x4010}));
    assert_eq!(open["op"], "devices.listParameters");
    let params:Vec<V>=["Osc 1 Wave","Osc 1 Level","Osc 1 Coarse","Osc 1 Fine","Filter Type","Cutoff","Resonance","Drive","Amp Attack","Amp Decay","Amp Sustain","Amp Release","LFO rate","LFO depth","Glide","Output","Unison Voices","Filter Routing","Noise","Osc 2 Level"].into_iter().enumerate().map(|(i,name)|json!({"index":i+16,"name":name,"minValue":0,"maxValue":100,"currentValue":20+i*3,"defaultValue":50,"normalizedValue":(20+i*3)as f64/100.,"unit":"%"})).collect();
    a.event(json!({"kind":"reply","op":"devices.listParameters","value":params}));
    check_frame(&mut a, "Instrument");
    click(&mut a, "panelSection3");
    let p = center(&a, "param8");
    a.event(json!({"kind":"down","x":p.0,"y":p.1,"count":1}));
    let held = a.event(json!({"kind":"drag","x":p.0,"y":p.1-26}));
    assert_eq!(held["op"], "workspace.gesture");
    assert!(a.rack.panel.draft.is_some());
    let moved = a.event(json!({"kind":"up","x":p.0,"y":p.1-26}));
    assert_eq!(moved["args"], held["args"]);
    assert_eq!(moved["args"]["parameterIndex"], 24);
    assert_eq!(moved["args"]["value"], 54.);
    assert!(a.rack.panel.draft.is_none());
    a.event(json!({"kind":"size","width":640,"height":410}));
    check_frame(&mut a, "SmallInstrument");
    assert_eq!(click(&mut a, "panelStep17")["args"]["value"], 45.);
    click(&mut a, "panelNext");
    center(&a, "param10");
    a.event(json!({"kind":"size","width":1536,"height":900}));
    center(&a, "param8");
    assert_eq!(a.side_scroll, 0);
    click(&mut a, "panelClose");
    assert_eq!(a.page, Arrange);
    click(&mut a, "page5");
    center(&a, "panelOpen");
}

#[test]
fn startup_is_independent_of_project_and_audio_services() {
    let mut a = Workspace::new();
    assert!(yes(&a.event(json!({"kind":"startup","name":"MAGDA","version":"Version 1.0","engine":"MAGDA Engine","status":"Opening audio devices..."}))["startup"]));
    check_frame(&mut a, "Startup");
    let (x, y) = center(&a, "credits");
    assert!(yes(
        &a.event(json!({"kind":"startupHit","x":x,"y":y}))["credits"]
    ));
    a.event(json!({"kind":"startup","name":"MAGDA","status":"<div id='fake'>"}));
    assert!(a.doc.element_by_id("fake").is_none());
    assert!(!yes(
        &a.event(json!({"kind":"startupHit","x":0,"y":0}))["credits"]
    ));
}

#[test]
fn monolith_capture_is_explicit_and_slice_targets_follow_the_map() {
    let mut a = ui();
    a.event(json!({"kind":"menu","entries":[{"name":"Monolith Recorder","id":918274}]}));
    assert_eq!(a.action("invoke0")["args"]["mode"], "open");
    a.event(json!({"kind":"size","width":640,"height":410}));
    let peaks: Vec<_> = (0..256)
        .map(|i| ((i as f64 * 0.15).cos() * 0.7).abs())
        .collect();
    a.event(json!({"kind":"monolith","visible":true,"slices":[[0.,0.27],[0.27,0.65],[0.65,1.]],"peaks":peaks,"selected":1,"gap":"200 ms","gate":"-48 dB","pitch":"C","takes":2,"history":"Studio jam","insert":true,"raw":true,"rebuild":true,"reveal":true,"root":"C3","mapping":"Velocity scans slice","status":"3 slices    /    7.6 s    /    Root C3","hint":"Velocity 1 to 127 runs through slice 2"}));
    check_frame(&mut a, "SmallMonolith");
    assert_eq!(click(&mut a, "monoWave")["args"]["index"], 1);
    assert_eq!(click(&mut a, "monoNext")["args"]["index"], 2);
    assert_eq!(click(&mut a, "monoInsert")["args"]["mode"], "insert");
    assert!(click(&mut a, "monoRecord")["op"].is_null());
    assert_eq!(click(&mut a, "monoRecord")["args"]["mode"], "record");
    a.event(json!({"kind":"monolith","visible":true,"recording":true}));
    assert_eq!(
        a.event(json!({"kind":"key","key":"escape"}))["args"]["mode"],
        "hide"
    );
    a.event(json!({"kind":"monolith","visible":false,"recording":true}));
    assert_eq!(click(&mut a, "monoOpen")["args"]["mode"], "open");
    a.event(json!({"kind":"monolith","visible":true,"recording":true}));
    assert_eq!(click(&mut a, "monoStop")["args"]["mode"], "stop");
    // A build can be cancelled from the place recording was stopped.
    a.event(json!({"kind":"monolith","visible":true,"processing":true}));
    assert!(a.doc.element_by_id("monoRecord").is_none());
    assert_eq!(click(&mut a, "monoStop")["args"]["mode"], "stop");
}

#[test]
fn service_changes_stay_in_draft_until_confirmed_and_link_excludes_midi_clock() {
    let mut a = ui();
    a.event(json!({"kind":"size","width":640,"height":410}));
    a.event(json!({"kind":"preferences","mode":"general","values":{"RemoteApiWebSocketEnabled":false,"RemoteApiMcpEnabled":true,"RemoteApiPort":9999,"RemoteApiMcpPort":9999,"MidiClockInput":"Clock A","AbletonLinkEnabled":false}}));
    click(&mut a, "prefMore");
    click(&mut a, "prefTab10");
    click(&mut a, "prefValue0");
    check_frame(&mut a, "SmallSync");
    click(&mut a, "prefTab11");
    click(&mut a, "prefValue0");
    assert!(click(&mut a, "prefSave")["op"].is_null());
    click(&mut a, "prefPlus1");
    assert!(click(&mut a, "prefSave")["op"].is_null());
    let req = click(&mut a, "prefSave");
    assert_eq!(
        req["args"]["patch"],
        json!({"RemoteApiPort":10000,"RemoteApiWebSocketEnabled":true,"MidiClockInput":"","AbletonLinkEnabled":true})
    );
}

#[test]
fn accessibility_excludes_obscured_controls_and_guards_queued_presses() {
    let mut a = ui();
    let control = |a: &mut Workspace, name: &str| {
        let tree = a.event(json!({"kind":"accessibility"}));
        rows(&tree["controls"])
            .iter()
            .find(|v| v["id"] == name)
            .cloned()
            .unwrap_or(V::Null)
    };
    let tempo = control(&mut a, "tempo");
    assert_eq!(tempo["title"], "Edit tempo");
    assert_eq!(
        a.event(json!({"kind":"accessFocus","control":tempo}))["focus"],
        "Edit tempo"
    );
    assert_eq!(a.nav.current.as_deref(), Some("tempo"));
    a.model["revision"] = json!(123456);
    a.event(json!({"kind":"accessPress","control":tempo}));
    assert!(a.editing.is_none());
    a.event(
        json!({"kind":"notice","id":31,"accept":"Save","cancel":"Cancel","title":"Save project"}),
    );
    assert!(control(&mut a, "tempo").is_null());
    let save = control(&mut a, "noticeAccept");
    assert_eq!(save["title"], "Save");
    a.event(
        json!({"kind":"notice","id":32,"accept":"Save","cancel":"Cancel","title":"Save project"}),
    );
    assert!(a.event(json!({"kind":"accessPress","control":save}))["op"].is_null());
    let save = control(&mut a, "noticeAccept");
    let result = a.event(json!({"kind":"accessPress","control":save}));
    assert_eq!(result["args"]["id"], 32);
    a.event(json!({"kind":"notice","id":0}));
    let tempo = control(&mut a, "tempo");
    a.event(json!({"kind":"accessPress","control":tempo}));
    assert!(a.editing.is_some());
}

#[test]
fn sampler_ranges_drop_and_selection_use_the_visible_map() {
    let mut a = ui();
    let mut m = example();
    let device = &mut m["devices"][0];
    device["format"] = json!("internal");
    device["instrument"] = json!(true);
    device["name"] = json!("Sampler");
    device["sampler"] = json!(true);
    device["sampleMap"] = json!([
        {"file":"Bell A.wav","root":60,"low":48,"high":71,"soft":1,"hard":80,"tune":0,"gain":-3,"loop":false,"rr":false},
        {"file":"Bell B.wav","root":60,"low":48,"high":71,"soft":81,"hard":127,"tune":0,"gain":0,"loop":true,"rr":false},
        {"file":"Harmonics.wav","root":82,"low":72,"high":100,"soft":1,"hard":127,"tune":-4,"gain":-4,"loop":false,"rr":true}
    ]);
    a.event(m);
    a.event(json!({"kind":"key","key":"F11","command":0x4010}));
    assert_eq!(click(&mut a, "zoneOpen")["args"]["mode"], "open");
    check_frame(&mut a, "SamplerMap");
    let pos = center(&a, "zoneBox0");
    let moved = gesture(&mut a, pos, 98, -20, 1);
    assert_eq!(moved["args"]["value"]["root"], 70);
    assert_eq!(moved["args"]["value"]["high"], 81);
    assert_eq!(moved["args"]["value"]["soft"], 7);
    let edge = gesture(&mut a, (pos.0 - 115, pos.1), -98, 0, 1);
    assert_eq!(edge["args"]["value"]["low"], 38);
    assert_eq!(edge["args"]["value"]["root"], 60);
    click(&mut a, "zoneNext");
    assert_eq!(click(&mut a, "zoneLoop")["args"]["value"]["loop"], false);
    click(&mut a, "zoneField3");
    assert!(a.zone_submit("0").is_null());
    assert_eq!(a.zone_submit("49")["args"]["value"]["soft"], 49);
    a.event(json!({"kind":"key","key":"escape"}));
    let drop = a.event(json!({"kind":"drop","x":640,"y":200,"path":"bell.wav"}));
    assert_eq!(drop["args"]["key"], 64);
    a.event(json!({"kind":"size","width":640,"height":410}));
    check_frame(&mut a, "SmallMap");
    assert_eq!(click(&mut a, "zoneSource")["args"]["mode"], "browse");
    a.event(
        json!({"kind":"library","path":"C:/","entries":[{"path":"C:/Bell.wav","name":"Bell.wav"}]}),
    );
    let replace = click(&mut a, "libUse");
    assert_eq!(replace["args"]["index"], 1);
    assert_eq!(replace["args"]["mode"], "replace");
    assert!(click(&mut a, "zoneRemove")["op"].is_null());
    assert_eq!(click(&mut a, "zoneRemove")["args"]["index"], 1);
    assert_eq!(click(&mut a, "zoneClose")["args"]["mode"], "close");
}

#[test]
fn sample_metadata_is_staged_and_guarded() {
    let mut a = ui();
    a.event(json!({"kind":"size","width":640,"height":410}));
    a.event(json!({"kind":"key","key":"F12"}));
    a.event(json!({"kind":"library","path":"D:/","entries":[]}));
    click(&mut a, "libIndex");
    a.event(json!({"kind":"library","indexed":true,"path":"D:/","entries":[{"name":"Wind chimes","id":6,"path":"D:/Bell.wav","metadata":{"family":"bells","shape":"one-shot","bpm":"90","root":"C","scale":"Minor","tags":"wind, metallic"}}]}));
    click(&mut a, "libEdit");
    click(&mut a, "libField2");
    a.event(json!({"kind":"paste","text":"102.5"}));
    click(&mut a, "libField5");
    a.event(json!({"kind":"paste","text":"wind, metallic, bright"}));
    assert!(click(&mut a, "libSave")["op"].is_null());
    check_frame(&mut a, "SmallMetadata");
    let save = click(&mut a, "libSave");
    assert_eq!(save["args"]["edit"]["before"]["bpm"], "90");
    assert_eq!(save["args"]["edit"]["after"]["bpm"], "102.5");
    assert_eq!(
        save["args"]["edit"]["after"]["tags"],
        "wind, metallic, bright"
    );
}

#[test]
fn controller_ports_and_scripts_are_scoped_and_confirmed() {
    let mut a = ui();
    a.event(json!({"kind":"preferences","mode":"hardware","values":{"online":true}}));
    assert_eq!(click(&mut a, "ctlOpen")["args"]["mode"], "open");
    let data = json!({"kind":"controllers","version":41,"controllers":[{"id":"dev","name":"Studio keys","detail":"Keys 49","input":"","output":"midi","enabled":true}],"profiles":[{"id":"pad","name":"Pad 8","detail":"8 pads"}],"scripts":[{"id":"test.lua","name":"test.lua","detail":"User Lua script","active":false}],"inputs":[{"name":"Unassigned","id":""},{"name":"Keyboard","id":"midi1"}],"outputs":[{"name":"Unassigned","id":""},{"name":"Feedback","id":"midi"}]});
    a.event(data.clone());
    click(&mut a, "ctlIn1");
    assert!(click(&mut a, "ctlAssign")["op"].is_null());
    let cmd = click(&mut a, "ctlAssign");
    assert_eq!(cmd["args"]["version"], 41);
    assert_eq!(cmd["args"]["input"], "midi1");
    assert_eq!(cmd["args"]["output"], "midi");
    a.event(data);
    a.event(json!({"kind":"size","width":640,"height":410}));
    check_frame(&mut a, "SmallControllers");
    assert!(click(&mut a, "ctlRemove")["op"].is_null());
    click(&mut a, "ctlTab2");
    assert!(click(&mut a, "ctlAction")["op"].is_null());
    let load = click(&mut a, "ctlAction");
    assert_eq!(load["args"]["mode"], "load");
    assert_eq!(load["args"]["id"], "test.lua");
    click(&mut a, "ctlClose");
    center(&a, "ctlOpen");
}

#[test]
fn review_permission_is_explicit_and_scoped_to_the_pending_notice() {
    let mut a = ui();
    a.event(json!({"kind":"notice","id":77,"review":true,"title":"Review AI edit","body":"batch.apply\n".to_owned()+&"Update track gain  -4.0 dB to -3.0 dB\n".repeat(32),"accept":"Allow once","alternate":"Allow this request","confirmAlternate":"Confirm request","cancel":"Decline changes"}));
    assert!(a.event(json!({"kind":"key","key":"return"}))["op"].is_null());
    click(&mut a, "noticeNext");
    check_frame(&mut a, "EditReview");
    assert!(click(&mut a, "noticeAlternate")["op"].is_null());
    assert_eq!(
        click(&mut a, "noticeAlternate")["args"],
        json!({"id":77,"choice":2})
    );
    assert_eq!(
        a.event(json!({"kind":"key","key":"escape"}))["args"]["choice"],
        0
    );
}

#[test]
fn model_operations_require_a_current_choice_and_confirmation() {
    let mut a = ui();
    a.event(json!({"kind":"preferences","mode":"general","values":{"AutoSaveEnabled":true}}));
    a.event(json!({"kind":"size","width":640,"height":410}));
    check_frame(&mut a, "SmallGeneral");
    assert_eq!(click(&mut a, "modelOpen")["op"], "workspace.models");
    let mut msg = json!({"kind":"models","entries":(0..7).map(|_|json!({"action":"download","name":"Audio encoder","size":"318 MB","location":"D:/Music/Models","source":"Example model bundle"})).collect::<Vec<_>>()});
    a.event(msg.clone());
    click(&mut a, "modelSelect2");
    assert!(click(&mut a, "modelChange0")["op"].is_null());
    msg["entries"][2] = json!({"name":"Demucs v4","action":"cancel","progress":0.45,"running":true,"size":"318 MB","location":"D:/Music/Models","source":"Example model bundle"});
    a.event(msg);
    check_frame(&mut a, "SmallDownloads");
    assert!(click(&mut a, "modelChange0")["op"].is_null());
    let cancel = click(&mut a, "modelChange0");
    assert_eq!(cancel["args"]["action"], "cancel");
    assert_eq!(cancel["args"]["index"], 2);
    assert_eq!(click(&mut a, "modelClose")["args"]["mode"], "close");
}

#[test]
fn internal_pattern_edits_and_impulse_response_use_the_selected_path() {
    let mut a = ui();
    let mut m = example();
    let d = &mut m["devices"][0];
    d["name"] = json!("Poly sequencer");
    d["format"] = json!("internal");
    d["instrument"] = json!(true);
    d["pattern"] = json!({"poly":true,"length":16,"steps":(0..32).map(|i|json!({"gate":i%4!=3,"chance":99,"velocity":48+i*4%72,"notes":[{"pitch":60,"level":0},{"pitch":67,"level":86}]})).collect::<Vec<_>>()});
    a.event(m.clone());
    a.event(json!({"kind":"key","key":"F11","command":0x4010}));
    click(&mut a, "seqOpen");
    let pt = center(&a, "seqStep2");
    let result = gesture(&mut a, pt, 0, -30, 1);
    assert_eq!(result["args"]["value"], 76);
    assert_eq!(result["args"]["field"], "velocity");
    check_frame(&mut a, "PolySteps");
    click(&mut a, "seqNote1");
    click(&mut a, "seqField5");
    assert_eq!(a.seq_submit("99")["args"]["note"], 1);
    assert!(a.seq_submit("128").is_null());
    a.event(json!({"kind":"key","key":"escape"}));
    a.event(json!({"kind":"size","width":640,"height":410}));
    check_frame(&mut a, "SmallPolySteps");
    assert!(click(&mut a, "seqRandom")["op"].is_null());
    assert_eq!(click(&mut a, "seqRandom")["args"]["field"], "random");
    click(&mut a, "seqClose");
    m["devices"][0]["pattern"] = V::Null;
    m["devices"][0]["impulse"] = json!(true);
    a.event(m);
    click(&mut a, "loadIR");
    a.event(
        json!({"kind":"library","path":"C:/","entries":[{"path":"C:/Hall.wav","name":"Hall.wav"}]}),
    );
    let cmd = click(&mut a, "libUse");
    assert_eq!(cmd["args"]["field"], "ir");
    assert_eq!(cmd["args"]["devicePath"], a.device);
    assert_eq!(cmd["args"]["path"], "C:/Hall.wav");
}

#[test]
fn ost_section_focus_happens_once_and_reopens_in_arrange() {
    let mut a = ui();
    let mut song = example();
    song["ost"] = json!({"title":"SONG  /  Chorus","first":48,"last":64,"track":-1,"focus":14,"generation":1});
    song["rangeStart"] = json!(48);
    song["rangeEnd"] = json!(64);
    a.event(song.clone());
    assert!(a.at(48.) > a.left() as f64 && a.at(64.) < a.end() as f64);
    check_frame(&mut a, "SongScope");
    a.start = 8.;
    a.event(song.clone());
    // The time axis rests on whole pixels.
    assert!((a.start - 8.).abs() * a.zoom <= 0.501);
    click(&mut a, "page2");
    song["ost"]["focus"] = json!(15);
    a.event(song);
    assert_eq!(a.page, Mix);
    assert_eq!(click(&mut a, "songScope")["op"], "workspace.scope");
    assert_eq!(a.page, Arrange);
    assert!((a.start - 46.08).abs() * a.zoom <= 0.501);
    a.event(json!({"kind":"size","width":640,"height":410}));
    assert!(a.at(64.) < a.end() as f64);
    check_frame(&mut a, "SmallScope");
    center(&a, "songScope");
    a.event(example());
    assert!(a.doc.element_by_id("songScope").is_none());
}

#[test]
fn live_background_writes_preserve_local_selection_and_safe_edits() {
    let mut a = ui();
    let (x, y) = center(&a, "clip12");
    let down = a.event(json!({"kind":"down","x":x,"y":y}));
    assert_eq!(down["editingTracks"], json!([0]));
    let mut snap = example();
    snap["revision"] = json!(8);
    snap["agentCommits"] = json!(1);
    snap["live"] = json!({"mode":0,"activity":"Writing MIDI   /   Bass   /   Composer","track":1});
    snap["clips"][1]["name"] = json!("Agent take");
    snap["selection"] = json!({"clipId":13,"trackId":1});
    a.event(snap.clone());
    assert_eq!(a.clip, 12);
    assert_eq!(a.model["clips"][1]["name"], "Agent take");
    let up = a.event(json!({"kind":"up","x":x+48,"y":y}));
    assert_eq!(up["op"], "clips.move");
    assert_eq!(up["revision"], 8);
    assert_eq!(up["editingTracks"], json!([]));
    check_frame(&mut a, "LiveEdits");
    assert_eq!(click(&mut a, "livePause")["args"]["command"], "pause");
    a.action("renameclip");
    a.event(json!({"kind":"paste","text":"Player take"}));
    snap["revision"] = json!(10);
    snap["agentCommits"] = json!(3);
    snap["live"]["mode"] = json!(1);
    a.event(snap.clone());
    assert_eq!(a.query, "Player take");
    let write = click(&mut a, "accept");
    assert_eq!(write["args"]["clipId"], 12);
    assert_eq!(write["revision"], 10);
    a.event(json!({"kind":"size","width":640,"height":410}));
    check_frame(&mut a, "SmallLive");
    assert_eq!(click(&mut a, "liveResume")["args"]["command"], "resume");
    assert_eq!(click(&mut a, "liveStop")["args"]["command"], "stop");
    let (x, y) = center(&a, "clip12");
    a.event(json!({"kind":"down","x":x,"y":y}));
    snap["revision"] = json!(11);
    snap["agentCommits"] = json!(4);
    snap["clips"][0]["startBeat"] = json!(3);
    snap["live"]["mode"] = json!(3);
    a.event(snap);
    assert!(a.event(json!({"kind":"up","x":x+48,"y":y}))["op"].is_null());
    assert_eq!(click(&mut a, "liveAllow")["args"]["command"], "allow");
}

pub(super) fn analysis_packet(i: usize) -> V {
    let time = i as f64 * 0.19;
    let values = (0..96)
        .map(|k| {
            let u = k as f64;
            let ridge = |center: f64, width: f64| (-((u - center) / width).powi(2)).exp();
            -78. + 46. * ridge(18. + 6. * time.sin(), 8.)
                + 58. * ridge(36. + 5. * (time * 0.7).cos(), 6.)
                + 37. * ridge(56. - 4. * time.cos(), 12.)
                + 28. * ridge(78. + time.sin(), 5.)
                + 9. * (u * 0.62 + time).sin()
                + 6. * (u * 1.9 - time).cos()
        })
        .collect::<Vec<_>>();
    let wave = (0..512)
        .map(|j| {
            let t = (j / 2) as f64 * 0.14 + time + (j % 2) as f64 * 0.69;
            (16000. * t.sin() + 5400. * (2. * t).sin() + 2200. * (5. * t).sin()) as i32
        })
        .collect::<Vec<_>>();
    json!({"kind":"tick","values":values,"wave":wave})
}
#[test]
fn master_visuals_use_only_live_data_and_respect_hold_and_reset() {
    let mut a = ui();
    let idle = a.render().unwrap().to_vec();
    for i in 0..72 {
        let peak = (i as f64 * 0.43).sin().powi(4);
        a.event(json!({"kind":"tick","transport":example()["transport"],"meters":{"master":{"peakL":peak,"peakR":0.72*peak},"tracks":[{"trackId":0,"peakL":peak,"peakR":peak*0.5}]}}));
    }
    assert_ne!(a.render().unwrap(), idle);
    check_frame(&mut a, "Reactive");
    click(&mut a, "page2");
    a.event(json!({"kind":"tick","transport":example()["transport"],"meters":{"tracks":(0..10).map(|i|json!({"trackId":i,"peakL":0.99/(1.+i as f64),"peakR":0.5/(1.+i as f64)})).collect::<Vec<_>>()}}));
    check_frame(&mut a, "MeterMix");
    assert_eq!(click(&mut a, "miniScope")["soundVisible"], true);
    assert_eq!(a.page, Sound);
    for i in 0..32 {
        a.event(sound_frame(i));
    }
    let before = a.render().unwrap().to_vec();
    assert_eq!(a.event(sound_frame(40))["paint"], true);
    assert_ne!(a.render().unwrap(), before);
    click(&mut a, "soundHold");
    let line = a.visuals.line();
    a.event(sound_frame(41));
    assert_eq!(a.visuals.line(), line);
    assert_eq!(click(&mut a, "soundReset")["args"]["reset"], true);
    assert!(!a.visuals.active());
    a.event(sound_frame(7));
    for _ in 0..33 {
        a.event(json!({"kind":"tick","transport":example()["transport"],"sound":{"values":[]}}));
    }
    assert!(!a.visuals.active());
}
#[test]
fn retained_midi_survives_agent_updates_reorder_and_replacement() {
    let mut a = ui();
    let mut next = example();
    let events = next["clips"][0]["midiEvents"].clone();
    for c in next["clips"].as_array_mut().unwrap() {
        c["retainMidi"] = json!(true);
        c["notes"] = json!([]);
        c["midiEvents"] = json!([]);
    }
    next["clips"].as_array_mut().unwrap().reverse();
    next["revision"] = json!(8);
    next["agentCommits"] = json!(1);
    next["clips"][0]["name"] = json!("Updated");
    let (x, y) = center(&a, "clip12");
    a.event(json!({"kind":"down","x":x,"y":y}));
    a.event(next.clone());
    assert_eq!(a.clip()["midiEvents"], events);
    assert_eq!(a.model["clips"][0]["name"], "Updated");
    assert_eq!(
        a.event(json!({"kind":"up","x":x+48,"y":y}))["op"],
        "clips.move"
    );
    next["revision"] = json!(9);
    next["clips"][11]["retainMidi"] = json!(false);
    a.event(next);
    assert_eq!(a.clip()["midiEvents"], json!([]));
}
#[test]
fn dense_previews_keep_clip_hit_testing_and_follow_edits() {
    let mut a = ui();
    let mut model = example();
    model["clips"][0]["notes"] = json!((0..512).map(|i|
        json!({"note":48+i%17,"startBeat":i as f64/64., "lengthBeats":0.125, "velocity":97})
    ).collect::<Vec<_>>());
    model["revision"] = json!(8);
    a.event(model.clone());
    let (x, y) = center(&a, "clip12");
    let page = a.page_markup();
    assert!(!page.previews.is_empty());
    assert!(page.previews[0].rgba(0).chunks_exact(4).any(|p| p[3] > 0));
    let before = a.render().unwrap().to_vec();
    model["revision"] = json!(9);
    model["clips"][0]["notes"] = json!([]);
    a.event(model);
    assert!(a.render().unwrap() != before);
    assert_eq!(gesture(&mut a, (x, y), 48, 0, 1)["op"], "clips.move");
}

#[test]
fn dense_audio_preview_clips_to_the_visible_region() {
    let a = ui();
    let mut page = a.page_markup();
    let mut bars = preview::Preview::new(100, 124, 32);
    for k in 0..30 {
        bars.bar(96 + k, 0, 1, 31, [24, 41, 59, 158]);
    }
    bars.attach(&mut page, 0);
    let image = page.previews.last().unwrap();
    assert_eq!((image.width(), image.height()), (24, 32));
    assert_eq!(image.rgba(0)[3], 158);
    assert_eq!(image.rgba(0)[(31 * 24 - 1) * 4 + 3], 158);
    assert_eq!(image.rgba(0)[31 * 24 * 4 + 3], 0);
}

#[test]
fn retained_meter_and_transport_pixels_match_complete_frames() {
    let mut a = ui();
    let mut reference = ui();
    for page in ["page0", "page2"] {
        click(&mut a, page);
        click(&mut reference, page);
        a.render().unwrap();
        reference.render().unwrap();
        let mut partial = 0;
        for i in 0..20 {
            let packet = json!({"kind":"tick","transport":{"playing":true,"positionBeats":i as f64*0.38},
                "meters":{"tracks":(0..10).map(|k|json!({"trackId":k,"peakL":((i+k)%11) as f64/10.0,"peakR":((i*2+k)%7) as f64/6.0})).collect::<Vec<_>>()}});
            a.event(packet.clone());
            reference.event(packet);
            partial += usize::from(matches!(a.damage, Damage::Paint(_)) || !a.strips.is_empty());
            reference.strips.clear();
            reference.damage = Damage::Full;
            reference.dirty = true;
            assert!(
                a.render().unwrap() == reference.render().unwrap(),
                "{page} tick {i}"
            );
        }
        assert!(partial > 0, "{page} never reused the static frame");
    }
}

fn scroll_fixture(width: i32, height: i32) -> Workspace {
    let mut a = Workspace::new();
    let mut model = example();
    let mut tracks = vec![];
    let mut clips = vec![];
    for i in 0..80 {
        let mut t = model["tracks"][i % 12].clone();
        t["id"] = json!(i);
        tracks.push(t);
        for j in 0..12 {
            let mut c = model["clips"][i % 12].clone();
            c["id"] = json!(12 + i * 12 + j);
            c["trackId"] = json!(i);
            c["startBeat"] = json!(j * 8);
            clips.push(c);
        }
    }
    model["tracks"] = json!(tracks);
    model["clips"] = json!(clips);
    a.event(model);
    a.event(json!({"kind":"size","width":width,"height":height}));
    a.render().unwrap();
    a
}

#[test]
#[ignore = "Release-mode timeline timing exercise"]
fn measure_track_scroll() {
    use std::time::Instant;
    for (w, h) in [(1920, 1080), (2560, 1440)] {
        let mut a = scroll_fixture(w, h);
        let mut samples = [vec![], vec![], vec![]];
        for i in 0..96 {
            let start = Instant::now();
            a.event(json!({"kind":"wheel","dy":if i%48<24 {-0.15} else {0.15},"x":410,"y":290}));
            let event = start.elapsed().as_micros();
            std::hint::black_box(a.render().unwrap());
            let total = start.elapsed().as_micros();
            samples[0].push(event);
            samples[1].push(total - event);
            samples[2].push(total);
        }
        for (mut times, stage) in samples.into_iter().zip(["event", "render", "total"]) {
            times.sort_unstable();
            println!("{w} {stage} median {} us p95 {} us", times[48], times[91]);
        }
    }
}

// MAGDA_SCROLL_MODEL may name a snapshot packet of a real project.
#[test]
#[ignore = "Release-mode timeline timing exercise"]
fn measure_timeline_navigation() {
    use std::time::Instant;
    let load = || {
        let mut a = scroll_fixture(1920, 1080);
        if let Ok(path) = std::env::var("MAGDA_SCROLL_MODEL") {
            a = Workspace::new();
            a.event(serde_json::from_slice(&std::fs::read(path).unwrap()).unwrap());
            a.event(json!({"kind":"size","width":1920,"height":1080}));
        }
        a.render().unwrap();
        a
    };
    for open in [false, true] {
        for (label, packet) in [
            ("vertical", json!({"dy":-0.15})),
            ("horizontal", json!({"dx":-0.15,"dy":0})),
            ("zoom", json!({"dy":0.05,"ctrl":true})),
        ] {
            let mut a = load();
            if open {
                a.timeline_ui.lanes.open = rows(&a.model["tracks"])
                    .iter()
                    .map(|t| id(&t["id"]))
                    .collect();
                a.rebuild = true;
            }
            let mut samples = [vec![], vec![], vec![]];
            for i in 0..120 {
                let mut e = packet.clone();
                e["kind"] = json!("wheel");
                e["x"] = json!(900);
                e["y"] = json!(500);
                if i / 30 % 2 == 1 {
                    for k in ["dx", "dy"] {
                        e[k] = json!(-n(&e[k]));
                    }
                }
                let start = Instant::now();
                a.event(e);
                let event = start.elapsed().as_micros();
                std::hint::black_box(a.render().unwrap());
                let total = start.elapsed().as_micros();
                samples[0].push(event);
                samples[1].push(total - event);
                samples[2].push(total);
            }
            print!("lanes {open} {label:10}");
            for (mut times, stage) in samples.into_iter().zip(["event", "render", "total"]) {
                times.sort_unstable();
                print!("  {stage} {} / {} / {}", times[60], times[114], times[119]);
            }
            let start = Instant::now();
            let page = a.page_markup();
            let markup = start.elapsed().as_micros();
            let mut doc = Document::from_html("workspace.html", &page.html);
            let parse = start.elapsed().as_micros() - markup;
            doc.update(Viewport {
                width: 1920.,
                height: 1080.,
                auto_height: false,
            });
            let update = start.elapsed().as_micros() - markup - parse;
            println!(
                "  | markup {markup} parse {parse} update {update} html {}",
                page.html.len()
            );
        }
    }
}

fn assert_retained_frame(a: &mut Workspace, step: &str) {
    let width = a.w as usize;
    let actual = a.render().unwrap().to_vec();
    a.damage = Damage::Full;
    a.dirty = true;
    let expected = a.render().unwrap();
    let mut wrong = actual
        .chunks_exact(4)
        .zip(expected.chunks_exact(4))
        .enumerate()
        .filter(|(_, (a, b))| a != b)
        .map(|(i, _)| (i % width, i / width));
    if let Some(first) = wrong.next() {
        panic!("{step}: {} wrong pixels from {first:?}", wrong.count() + 1);
    }
}
#[test]
fn time_scroll_pixels_match_full_draw() {
    for left_bar in [false, true] {
        let mut a = scroll_fixture(1000, 640);
        let mut model = example();
        model["tracks"] = a.model["tracks"].clone();
        model["clips"] = a.model["clips"].clone();
        model["preferences"] = json!({"ScrollbarOnLeft":left_bar});
        model["markers"] =
            json!([{"id":1,"beat":4,"name":"Verse"},{"id":2,"beat":21,"name":"Chorus"}]);
        model["rangeStart"] = json!(6);
        model["rangeEnd"] = json!(30);
        a.zoom = 61.7;
        a.event(model);
        let (x, y) = center(&a, "clip12");
        a.event(json!({"kind":"move","x":x,"y":y}));
        a.render().unwrap();
        let before = a.at(4.);
        let mut reused = 0;
        for (i, (dx, dy)) in [
            (-0.03, 0.),
            (-0.15, 0.),
            (-0.1, 0.),
            (0.12, 0.),
            (0., -0.15),
            (-0.4, 0.),
            (-0.9, 0.),
            (0.07, 0.),
            (0., 0.1),
            (1.2, 0.),
            (0.3, 0.),
            (-0.02, 0.),
        ]
        .into_iter()
        .enumerate()
        {
            let packet = json!({"kind":"wheel","dx":dx,"dy":dy,"x":350,"y":200});
            a.event(packet);
            reused += usize::from(a.timeline_ui.shift);
            assert_retained_frame(&mut a, &format!("left bar {left_bar} wheel {i}"));
            let playhead = a.at(n(&a.transport["positionBeats"]));
            if let Some(r) = a.control_bounds("cursor") {
                assert!((r.0 as f64 + 5. - playhead).abs() < 1.5);
            } else {
                assert!(playhead < a.left() as f64 || playhead > a.end() as f64 - 1.);
            }
            let beat = i as f64 * 1.1;
            a.event(json!({"kind":"tick","transport":{"playing":true,"positionBeats":beat}}));
            assert_retained_frame(&mut a, &format!("left bar {left_bar} tick {i}"));
        }
        assert_eq!(reused, 12);
        assert!((a.at(4.) - before).abs() < 150.);
        // A rebuilt document agrees with the retained one.
        let retained = a.render().unwrap().to_vec();
        a.rebuild = true;
        a.event(json!({"kind":"tick","transport":a.transport.clone()}));
        assert!(retained == a.render().unwrap());
    }
}
#[test]
fn undo_reaches_the_project_with_a_menu_open() {
    let mut a = ui();
    let (x, y) = center(&a, "clip12");
    a.event(json!({"kind":"down","x":x,"y":y,"right":true}));
    assert!(a.context.is_some());
    assert!(
        a.event(json!({"kind":"key","key":"x","ctrl":true}))["op"]
            .as_str()
            .is_none()
    );
    let undo = a.event(json!({"kind":"key","key":"z","ctrl":true}));
    assert_eq!(undo["op"], "workspace.command");
    assert_eq!(undo["args"]["id"], 0x1000);
    assert!(a.context.is_none());
}
#[test]
fn scrolled_time_keeps_targets_beats_and_drags_aligned() {
    let mut a = ui();
    a.render().unwrap();
    let (x, y) = center(&a, "clip13");
    let beat = a.beat(x as f64);
    a.event(json!({"kind":"wheel","dx":-0.06,"dy":0,"x":x,"y":y}));
    assert_eq!(center(&a, "clip13").0, x - 30);
    assert!((a.beat(x as f64 - 30.) - beat).abs() < 0.001);
    let drag = gesture(&mut a, (x - 30, y), 48, 0, 1);
    assert_eq!(drag["op"], "clips.move");
    // The dragged scrollbar and the wheel share the retained area.
    a.zoom = 90.;
    a.rebuild = true;
    a.event(json!({"kind":"tick","transport":a.transport.clone()}));
    a.render().unwrap();
    let p = center(&a, "scrollTime");
    let thumb = a.control_bounds("timeThumb").unwrap();
    a.event(json!({"kind":"down","x":thumb.0+4,"y":p.1,"count":1}));
    a.render().unwrap();
    for i in 1..6 {
        a.event(json!({"kind":"drag","x":thumb.0+4+i*9,"y":p.1}));
        assert_retained_frame(&mut a, &format!("scrollbar {i}"));
        assert_eq!(a.control_bounds("timeThumb").unwrap().0, thumb.0 + i * 9);
    }
    a.event(json!({"kind":"up","x":thumb.0+49,"y":p.1}));
    assert!(a.start > 0.);
}

#[test]
fn scroll_pixels_match_full_draw() {
    let mut a = scroll_fixture(1000, 640);
    a.event(json!({"kind":"move","x":340,"y":184}));
    a.render().unwrap();
    for dy in [-0.08, -0.15, -0.23, 0.12, -0.95, -0.3, 0.11, 0.12] {
        a.event(json!({"kind":"wheel","dy":dy,"x":350,"y":200}));
        let actual = a.render().unwrap().to_vec();
        a.damage = Damage::Full;
        a.dirty = true;
        let reference = a.render().unwrap();
        let diffs: Vec<_> = actual
            .chunks_exact(4)
            .zip(reference.chunks_exact(4))
            .enumerate()
            .filter(|(_, (a, b))| a != b)
            .map(|(i, _)| (i % 1000, i / 1000))
            .collect();
        assert!(
            diffs.is_empty(),
            "{} first {:?} last {:?} delta {dy}",
            diffs.len(),
            diffs.first(),
            diffs.last()
        );
    }
}
#[test]
fn fractional_scroll_keeps_nested_targets_and_playback_aligned() {
    let mut a = nested_timeline();
    a.model["preferences"] = json!({"ScrollbarOnLeft":true,"ShowBottomPanel":true});
    a.track = 0;
    click(&mut a, "autoGroup0");
    let initial = center(&a, "point3_0");
    a.render().unwrap();
    for i in 1..=6 {
        let tick = json!({"kind":"tick","transport":{"playing":true,"positionBeats":i as f64*0.45},
            "meters":{"tracks":[{"trackId":1,"peakL":i as f64*0.12}]}});
        for packet in [tick, json!({"kind":"wheel","dy":-0.0125,"x":350,"y":200})] {
            a.event(packet);
            let actual = a.render().unwrap().to_vec();
            a.damage = Damage::Full;
            a.dirty = true;
            // Ruin samples rotated automation segments at fractional coordinates.
            // Moving a cached edge may round a channel one shade differently.
            let expected = a.render().unwrap();
            let worst = actual
                .iter()
                .zip(expected)
                .map(|(x, y)| x.abs_diff(*y))
                .max()
                .unwrap();
            assert!(
                worst <= 1,
                "tick {i} scroll {} max difference {worst}",
                a.scroll
            );
        }
        assert_eq!(center(&a, "point3_0"), (initial.0, initial.1 - i * 4));
    }
    let (_, y) = center(&a, "clip13");
    assert_eq!(
        a.event(json!({"kind":"drop","x":500,"y":y,"path":"sample.wav"}))["args"]["placement"]["trackId"],
        1
    );
}
#[test]
fn wheel_bursts_preserve_order_and_flush_before_the_next_gesture() {
    let mut a = ui();
    let mut reference = ui();
    a.render().unwrap();
    reference.render().unwrap();
    for i in 0..24 {
        let mut packet = json!({"kind":"wheel","x":350+i*9,"y":235,"dy":if i%5==0 {0.15} else {-0.07},"shift":i%3==0,"ctrl":i%3==1});
        reference.event(packet.clone());
        reference.render().unwrap();
        packet["deferPaint"] = json!(i < 23);
        let response = a.event(packet);
        assert_eq!(yes(&response["paint"]), i == 23);
    }
    assert_eq!(
        (a.start, a.scroll, a.zoom),
        (reference.start, reference.scroll, reference.zoom)
    );
    assert!(a.render().unwrap() == reference.render().unwrap());
    assert_eq!(click(&mut a, "page2"), click(&mut reference, "page2"));
}

#[test]
fn frame_ticks_keep_slow_ui_timing_and_sleep_on_idle() {
    let mut a = ui();
    a.render().unwrap();
    a.timeline_ui.fade = 20;
    for i in 0..30 {
        let tick = json!({"kind":"tick","transport":example()["transport"],"uiPulse":i%5<2});
        assert!(!yes(&a.event(tick)["paint"]));
    }
    assert_eq!(a.timeline_ui.fade, 8);
    let tick = json!({"kind":"tick","transport":example()["transport"],"uiPulse":false,
        "meters":{"tracks":[{"trackId":0,"peakL":0.83,"peakR":0.75}]}});
    assert!(yes(&a.event(tick.clone())["paint"]));
    a.render().unwrap();
    assert!(!yes(&a.event(tick)["paint"]));
}

#[test]
#[ignore = "Release-mode UI timing exercise"]
fn measure_streamed_frames() {
    let mut a = ui();
    a.event(json!({"kind":"size","width":1920,"height":1080}));
    let mut sample = example();
    let measure = |a: &mut Workspace, label: &str, packets: Vec<V>| {
        let mut times = vec![];
        for data in packets {
            let serialized = serde_json::to_vec(&data).unwrap();
            let start = std::time::Instant::now();
            a.event(serde_json::from_slice(&serialized).unwrap());
            std::hint::black_box(a.render().unwrap());
            times.push(start.elapsed().as_micros());
        }
        times.sort_unstable();
        println!(
            "{label} (microseconds) median {} p95 {}",
            times[times.len() / 2],
            times[times.len() * 95 / 100]
        );
    };
    measure(
        &mut a,
        "Concurrent edits",
        (0..90)
            .map(|i| {
                sample["revision"] = json!(8 + i);
                sample["agentCommits"] = json!(1 + i);
                sample["clips"][1]["name"] = json!(format!("Agent pass {i}"));
                sample["live"] = json!({"mode":0,"activity":"Mixing","track":1});
                sample.clone()
            })
            .collect(),
    );
    a.event(json!({"kind":"detached","page":8}));
    measure(&mut a, "Sound", (0..90).map(sound_frame).collect());
}

#[test]
fn disk_updates_are_nonmodal_and_never_replace_a_dirty_session() {
    let mut a = ui();
    let (x, y) = center(&a, "clip12");
    a.event(json!({"kind":"down","x":x,"y":y}));
    let change = |reload| json!({"kind":"tick","transport":example()["transport"],"external":{"generation":10,"reload":reload}});
    let effect = a.event(change(false));
    assert!(effect["op"].is_null());
    assert_eq!(
        a.event(json!({"kind":"up","x":x+48,"y":y}))["op"],
        "clips.move"
    );
    assert_eq!(click(&mut a, "save")["args"]["id"], 4);
    assert_eq!(
        a.event(json!({"kind":"key","key":"s","ctrl":true}))["args"]["id"],
        4
    );
    assert!(a.action("reloadDisk").is_null());
    a.event(change(true));
    a.event(json!({"kind":"size","width":640,"height":410}));
    check_frame(&mut a, "DiskNotice");
    let action = click(&mut a, "reloadDisk");
    assert_eq!(action["op"], "workspace.reload");
    assert_eq!(action["args"]["generation"], 10);
    assert_eq!(action["revision"], 7);
    a.event(json!({"kind":"tick","transport":example()["transport"]}));
    assert_eq!(click(&mut a, "save")["args"]["id"], 3);
}

#[test]
fn live_stream_keeps_keyboard_navigation_and_settings_drafts() {
    let mut a = ui();
    a.event(json!({"kind":"key","key":"tab","ctrl":true}));
    let focus = a.nav.current.clone();
    assert!(focus.is_some());
    let mut snap = example();
    snap["revision"] = json!(8);
    snap["agentCommits"] = json!(1);
    snap["tracks"][2]["name"] = json!("Agent layer");
    a.event(snap.clone());
    assert_eq!(a.nav.current, focus);
    a.event(json!({"kind":"key","key":"escape"}));
    a.event(settings_form());
    click(&mut a, "formTab1");
    click(&mut a, "formEdit0");
    a.event(json!({"kind":"paste","text":"Draft credits"}));
    snap["revision"] = json!(9);
    snap["agentCommits"] = json!(2);
    snap["tracks"][2]["volume"] = json!(0.3);
    a.event(snap);
    assert_eq!(
        click(&mut a, "formApply")["args"]["fields"][0]["text"],
        "Draft credits"
    );
}

#[test]
fn agent_badges_and_locate_never_take_over_the_local_selection() {
    let mut a = ui();
    let mut data = example();
    data["live"] = json!({"mode":0,"operation":"Writing MIDI","client":"Composer","track":1,"tracks":[1,3],"clips":[13,15]});
    a.event(data.clone());
    assert!(a.agent_track(1) && a.agent_track(3) && !a.agent_track(0));
    assert!(a.agent_clip(13) && !a.agent_clip(12));
    check_frame(&mut a, "AgentArrange");
    assert_eq!(
        a.target(center(&a, "clip13").0 as f64, center(&a, "clip13").1 as f64),
        "clip13"
    );
    click(&mut a, "page2");
    check_frame(&mut a, "AgentMix");
    click(&mut a, "page1");
    check_frame(&mut a, "AgentSession");
    click(&mut a, "page0");
    a.event(json!({"kind":"size","width":640,"height":410}));
    check_frame(&mut a, "AgentCompact");
    let selection = (a.track, a.clip);
    data["live"]["clips"] = json!([22]);
    data["live"]["tracks"] = json!([10]);
    data["live"]["track"] = json!(10);
    data["clips"][10]["startBeat"] = json!(72.);
    a.event(data.clone());
    assert!(click(&mut a, "agentLocate")["op"].is_null());
    assert_eq!((a.track, a.clip), selection);
    assert!(a.scroll > 0 && a.start > 0.);
    center(&a, "clip22");
    data["live"]["refused"] = json!(true);
    a.event(data);
    assert!(!a.agent_track(10) && !a.agent_clip(22));
    assert!(a.doc.element_by_id("agentLocate").is_none());
}

#[test]
fn background_indexing_requires_confirmation_and_can_be_hidden_and_cancelled() {
    let mut a = ui();
    click(&mut a, "samples");
    a.event(json!({"kind":"library","path":"D:/Samples","roots":[],"entries":[]}));
    click(&mut a, "libScan");
    click(&mut a, "scanPolicy2");
    click(&mut a, "scanFlag1");
    a.event(json!({"kind":"paste","text":"drums, kit"}));
    assert!(click(&mut a, "scanRun")["op"].is_null());
    check_frame(&mut a, "LibraryScan");
    let request = click(&mut a, "scanRun");
    assert_eq!(request["op"], "workspace.scan");
    assert_eq!(request["args"]["tags"], "drums, kit");
    assert_eq!(request["args"]["folders"], true);
    assert_eq!(request["args"]["policy"], 2);
    assert_eq!(request["args"]["confirm"], true);
    a.event(json!({"kind":"indexProgress","running":true,"done":47,"total":120,"phase":1,"folder":"D:/Samples"}));
    a.event(json!({"kind":"size","width":640,"height":410}));
    check_frame(&mut a, "LibraryProgress");
    click(&mut a, "scanBack");
    click(&mut a, "libScan");
    assert_eq!(click(&mut a, "scanCancel")["args"]["mode"], "cancel");
    a.event(
        json!({"kind":"indexProgress","running":false,"result":"Stopped","folder":"D:/Samples"}),
    );
    check_frame(&mut a, "LibraryStopped");
    assert_eq!(click(&mut a, "scanIndex")["args"]["mode"], "database");
}

#[test]
fn gain_staging_review_is_bound_to_the_capture_and_never_auto_applies() {
    let mut a = ui();
    click(&mut a, "page2");
    let open = click(&mut a, "gainOpen");
    assert_eq!(open["args"]["track"], 0);
    let mut data = json!({"kind":"gains","phase":"idle","track":0,"name":"Felt piano","visible":true,"version":0,"target":-12.0});
    a.event(data.clone());
    click(&mut a, "gainSet2");
    click(&mut a, "gainStep0");
    check_frame(&mut a, "GainSetup");
    let start = click(&mut a, "gainStart");
    assert_eq!(start["args"]["target"], -9.5);
    assert_eq!(start["args"]["mode"], "start");
    data["phase"] = json!("capture");
    data["version"] = json!(1);
    data["target"] = json!(-9.5);
    data["entries"] = json!([{"name":"Piano","peak":-18.4,"gain":-6.0,"proposal":2.9},{"name":"Utility","peak":-8.2,"gain":4.0,"proposal":-6.2},{"name":"Tape","peak":0.6,"gain":3.0,"proposal":-5.8},{"name":"Room","peak":-100.0,"gain":0.0}]);
    a.event(data.clone());
    check_frame(&mut a, "GainMeters");
    assert_eq!(click(&mut a, "gainPlay")["op"], "transport.play");
    assert_eq!(click(&mut a, "gainReview")["args"]["send"], false);
    data["phase"] = json!("review");
    data["version"] = json!(2);
    assert!(a.event(data.clone())["op"].is_null());
    a.event(json!({"kind":"size","width":640,"height":410}));
    check_frame(&mut a, "GainReview");
    assert_eq!(
        click(&mut a, "gainApply")["args"],
        json!({"track":0,"mode":"apply","version":2,"target":-9.5,"ai":false,"send":false})
    );
    data["phase"] = json!("capture");
    data["ai"] = json!(true);
    data["version"] = json!(3);
    a.event(data);
    assert!(a.doc.element_by_id("gainReview").is_none());
    assert_eq!(click(&mut a, "gainSend")["args"]["send"], true);
    assert_eq!(
        a.event(json!({"kind":"key","key":"escape"}))["args"]["mode"],
        "hide"
    );
}

#[test]
fn parameter_configuration_preserves_untouched_rows_and_requires_explicit_save() {
    let mut a = ui();
    click(&mut a, "page5");
    click(&mut a, "device0");
    assert_eq!(
        click(&mut a, "cfgOpen")["args"]["devicePath"]["topLevelDeviceId"],
        1
    );
    let mut draft = json!({"kind":"parameterDraft","name":"Aurora","token":17,"style":"knobs","prompt":"Keep the low end open.","entries":[]});
    for (i, name) in [
        "Cutoff",
        "Drive",
        "Resonance",
        "Mix",
        "Room",
        "Pre-delay",
        "High cut",
        "Low cut",
        "Sustain",
        "Attack",
        "Release",
        "Modulation",
    ]
    .iter()
    .enumerate()
    {
        draft["entries"].as_array_mut().unwrap().push(json!({"name":name,"mini":i<2,"visible":i<6,"agent":i%2==0,"unit":"Hz","min":10,"max":20000,"center":1000,"scale":"logarithmic"}));
    }
    a.event(draft.clone());
    check_frame(&mut a, "ParameterConfig");
    click(&mut a, "cfgToggle5");
    click(&mut a, "cfgField2");
    a.event(json!({"kind":"paste","text":"24000"}));
    assert!(click(&mut a, "cfgSave")["op"].is_null());
    click(&mut a, "cfgField2");
    a.event(json!({"kind":"paste","text":"2400"}));
    click(&mut a, "cfgField6");
    a.event(json!({"kind":"paste","text":"cut"}));
    a.event(json!({"kind":"key","key":"return"}));
    a.event(json!({"kind":"size","width":640,"height":410}));
    check_frame(&mut a, "ParameterCompact");
    assert!(click(&mut a, "cfgSave")["op"].is_null());
    let save = click(&mut a, "cfgSave");
    assert_eq!(
        save["args"]["changes"],
        json!([{"index":0,"min":10,"center":2400.0,"max":20000},{"index":1,"agent":true}])
    );
    assert_eq!(save["args"]["token"], 17);
    a.event(json!({"kind":"parameterSaved","ok":false,"token":17}));
    center(&a, "cfgSave");
    click(&mut a, "cfgCancel");
    draft["internal"] = json!(true);
    a.event(draft);
    assert!(
        a.doc.element_by_id("cfgToggle0").is_none() && a.doc.element_by_id("cfgToggle2").is_none()
    );
    click(&mut a, "cfgToggle1");
    click(&mut a, "cfgSave");
    assert_eq!(
        click(&mut a, "cfgSave")["args"]["changes"],
        json!([{"index":0,"mini":false}])
    );
}

#[test]
fn shared_track_keeps_both_identities_and_session_locator_finds_the_scene() {
    let mut a = ui();
    let mut data = example();
    data["live"] = json!({"mode":0,"operation":"Writing MIDI","client":"Composer","track":0,"tracks":[0],"clips":[12]});
    a.event(data.clone());
    check_frame(&mut a, "AgentShared");
    click(&mut a, "page3");
    check_frame(&mut a, "AgentNotes");
    click(&mut a, "page5");
    check_frame(&mut a, "AgentDevices");
    click(&mut a, "page0");
    data["session"]["scenes"] = json!(
        (0..18)
            .map(|i| json!({"sceneIndex":i,"name":format!("Scene {i}")}))
            .collect::<Vec<_>>()
    );
    data["session"]["slots"][0]["sceneIndex"] = json!(16);
    data["clips"][0]["view"] = json!("session");
    a.event(data);
    click(&mut a, "agentLocate");
    assert_eq!(a.page, Page::Session);
    assert_eq!(a.side_scroll, 15);
    center(&a, "fire12");
    check_frame(&mut a, "AgentScene");
}

#[test]
fn plugin_management_requires_consent_and_cannot_stop_another_scan() {
    let mut a = ui();
    click(&mut a, "page5");
    assert_eq!(click(&mut a, "pluginOpen")["op"], "workspace.plugins");
    let mut data = json!({"kind":"plugins","run":0,"count":74,"running":false,"entries":[{"path":"D:/Synth/Instrument.vst3","reason":"timeout","timestamp":"2026-10-01"}],"paths":["C:/Program Files/Common Files/VST3","D:/Synth"]});
    a.event(data.clone());
    click(&mut a, "pluginTab1");
    assert!(click(&mut a, "pluginRestore0")["op"].is_null());
    assert_eq!(click(&mut a, "pluginRestore0")["args"]["reason"], "timeout");
    assert!(click(&mut a, "pluginAll")["op"].is_null());
    a.event(json!({"kind":"size","width":640,"height":410}));
    check_frame(&mut a, "PluginManager");
    assert_eq!(click(&mut a, "pluginAll")["args"]["confirm"], true);
    data["running"] = json!(true);
    data["run"] = json!(1);
    a.event(data.clone());
    assert!(a.doc.element_by_id("pluginStop").is_none());
    data["canStop"] = json!(true);
    data["text"] = json!("Scanning    /    Instrument.vst3");
    data["percent"] = json!(48);
    a.event(data);
    check_frame(&mut a, "PluginProgress");
    assert_eq!(click(&mut a, "pluginStop")["args"]["run"], 1);
    assert_eq!(click(&mut a, "pluginClose")["args"]["mode"], "close");
}

#[test]
fn parameter_detection_is_scoped_and_discardable() {
    let mut a = ui();
    a.event(json!({"kind":"parameterDraft","name":"Reverb","token":8,"style":"","entries":[{"name":"Room","visible":true,"unit":"%","min":0.0,"center":0.5,"max":1.0},{"name":"Locked","visible":false,"agent":false},{"name":"Pre-delay","agent":true}]}));
    assert!(click(&mut a, "cfgAi")["op"].is_null());
    let request = click(&mut a, "cfgAi");
    assert_eq!(request["args"]["indices"], json!([0, 2]));
    assert_eq!(request["args"]["confirm"], true);
    assert_eq!(click(&mut a, "cfgStop")["args"]["mode"], "stop");
    let result = json!({"kind":"parameterDetection","token":8,"entries":[{"index":0,"scale":"linear","min":0.0,"center":500.0,"max":1000.0,"unit":"ms"}]});
    a.event(result.clone());
    assert_eq!(a.parameter_draft.data["entries"][0]["unit"], "%");
    assert_eq!(click(&mut a, "cfgDetect")["args"]["ai"], false);
    a.event(result);
    assert_eq!(a.parameter_draft.data["entries"][0]["unit"], "ms");
    click(&mut a, "cfgUndo");
    assert_eq!(a.parameter_draft.data["entries"][0]["unit"], "%");
}
#[test]
fn configured_knobs_and_assignments_keep_the_original_parameter_addresses() {
    let mut a = ui();
    click(&mut a, "page5");
    click(&mut a, "device0");
    click(&mut a, "panelOpen");
    let data = json!({"kind":"reply","op":"devices.listParameters","value":[
        {"index":7,"name":"Cutoff","visible":true,"minValue":20,"maxValue":20000,"normalizedValue":0.55,"currentValue":440.0,"unit":"Hz"},
        {"index":16,"name":"Drive","miniMixer":true,"aiAgentEnabled":true,"minValue":0,"maxValue":1,"normalizedValue":0.75,"currentValue":0.75,"defaultValue":0.5}]});
    a.event(data.clone());
    assert_eq!(a.dials.len(), 2);
    click(&mut a, "panelFilter");
    assert_eq!(a.dials.len(), 1);
    center(&a, "param0");
    click(&mut a, "panelFilter");
    assert_eq!(click(&mut a, "rackReset1")["args"]["parameterIndex"], 16);
    click(&mut a, "panelFilter");
    center(&a, "param1");
    a.model["devices"][0]["controlStyle"] = json!("sliders");
    a.event(data);
    assert!(a.dials.is_empty());
    center(&a, "param1");
}

#[test]
fn appearance_uses_installed_theme_ids_and_preserves_the_draft() {
    let mut a = ui();
    let mut model = example();
    model["live"] =
        json!({"mode":0,"track":1,"clips":[13],"operation":"Writing MIDI","client":"Composer"});
    model["appearance"] = json!({"base":0xe4eaf1,"panel":0xf9fafc,"surface":0xdce3eb,"hover":0xc6dbe5,"text":0x1c3144,"muted":0x405974,"accent":0x0a6b66,"button":0xe5edf6,"line":0xb4c3d2});
    model["preferences"] = json!({"Theme":"light","FontPercent":105,"DensityPercent":100,"FullTrackColour":true,"CycleClipColour":false});
    a.event(model.clone());
    check_frame(&mut a, "LightArrange");
    a.timeline_ui.ghosts = true;
    click(&mut a, "page3");
    check_frame(&mut a, "LightNotes");
    click(&mut a, "page4");
    check_frame(&mut a, "LightAutomation");
    click(&mut a, "page0");
    a.event(json!({"kind":"size","width":640,"height":410}));
    a.event(json!({"kind":"preferences","mode":"general","values":model["preferences"]}));
    a.event(json!({"kind":"themeChoices","options":{"dark":"Studio dark","light":"Light","high-contrast":"High contrast"}}));
    click(&mut a, "prefMore");
    click(&mut a, "prefTab14");
    check_frame(&mut a, "Appearance");
    click(&mut a, "prefMinus0");
    click(&mut a, "prefPlus1");
    click(&mut a, "prefValue3");
    let patch = click(&mut a, "prefSave");
    assert_ne!(patch["args"]["patch"]["Theme"], "light");
    assert_eq!(patch["args"]["patch"]["FontPercent"], 110);
    assert_eq!(patch["args"]["patch"]["FullTrackColour"], false);
    assert_eq!(a.model["preferences"]["Theme"], "light");
}

#[test]
fn track_palette_and_theme_import_stay_in_the_draft_until_apply() {
    let mut a = ui();
    a.event(example());
    a.event(json!({"kind":"size","width":640,"height":410}));
    let values = json!({"Theme":"light","TrackPalette":[["65D3C3","Jade"],["CE98FA","Iris"],["F8A26C","Coral"],["9BC6F9","Sky"]]});
    for cancel in [true, false] {
        a.event(json!({"kind":"preferences","mode":"general","values":values,"hasProject":true}));
        click(&mut a, "prefMore");
        click(&mut a, "prefTab14");
        click(&mut a, "prefPalette");
        assert_eq!(click(&mut a, "prefThemeFile1")["args"]["base"], "light");
        a.event(json!({"kind":"themeChoices","options":{"light":"Light","coral":"Coral"},"selected":"coral"}));
        click(&mut a, "prefSwatch4");
        click(&mut a, "prefColour0");
        a.event(json!({"kind":"paste","text":"#DEF851"}));
        click(&mut a, "prefColour1");
        a.event(json!({"kind":"paste","text":"Lime"}));
        click(&mut a, "prefUsePalette");
        check_frame(&mut a, "TrackPalette");
        if cancel {
            let cancelled = click(&mut a, "prefClose");
            assert!(s(&cancelled["op"]).is_empty(), "{cancelled}");
            assert!(a.prefs.is_none());
        } else {
            click(&mut a, "prefPalette");
            let action = click(&mut a, "prefSave");
            assert_eq!(
                action["args"]["patch"]["TrackPalette"][4],
                json!(["DEF851", "Lime"])
            );
            assert_eq!(action["args"]["patch"]["Theme"], "coral");
            assert_eq!(action["args"]["applyPalette"], true);
        }
    }
}

#[test]
fn mixer_accessibility_exposes_values_and_live_ownership_without_moving_faders() {
    let mut a = ui();
    let mut model = example();
    model["live"] = json!({"mode":0,"track":1,"operation":"Writing MIDI","client":"Composer"});
    model["tracks"][1]["pan"] = json!(0.12);
    a.event(model);
    click(&mut a, "page2");
    let result = a.event(json!({"kind":"accessibility"}));
    let item = |name: &str| {
        rows(&result["controls"])
            .iter()
            .find(|v| v["id"] == name)
            .unwrap()
            .clone()
    };
    let fader = item("fader0");
    assert!(yes(&fader["readOnly"]));
    assert_eq!(fader["title"], "Felt piano / Volume -1.4 dB You");
    assert_eq!(item("pan1")["title"], "Cello ensemble / Pan 12 R Agent");
    assert_eq!(
        item("agentLocate")["title"],
        "Locate agent / Composer / Writing MIDI / Cello ensemble"
    );
    a.event(json!({"kind":"accessFocus","control":fader}));
    assert!(a.event(json!({"kind":"key","key":"return"}))["op"].is_null());
    assert!(a.press.is_none());
}

#[test]
fn command_results_are_exposed_and_keyboard_focus_stays_inside_the_palette() {
    let mut a = ui();
    a.event(json!({"kind":"menu","entries":[{"id":334,"title":"Mixer","group":"View"}]}));
    let result = a.event(json!({"kind":"accessibility"}));
    let items = rows(&result["controls"]);
    assert_eq!(items.len(), 2);
    assert!(yes(&items[0]["readOnly"]));
    assert_eq!(items[0]["title"], "Search commands / 1 result");
    assert_eq!(items[1]["title"], "View / Mixer");
    a.event(json!({"kind":"accessPress","control":items[1]}));
    assert_eq!(a.page, Mix);
}

fn gallery_fixture(a: &mut Workspace) {
    let mut entries = vec![];
    let mut paths = vec![];
    for i in 0..60 {
        let instrument = i % 3 == 0;
        let name = match i {
            0 => "Celesta".to_string(),
            1 => "Tape delay".into(),
            2 => "Prism".into(),
            _ => format!("Studio {i:02}"),
        };
        entries.push(json!({"name":name,"catalogId":format!("slot-{i}"),"manufacturer":if i==1{"Echo Works"}else{"Studio"},"type":if instrument{"instrument"}else{"effect"},"format":if i%2==0{"internal"}else{"vst3"}}));
        paths.push(String::new());
    }
    a.event(json!({"kind":"reply","op":"devices.catalog","value":entries,"galleryFiles":paths}));
}
#[test]
fn gallery_filters_preserve_opaque_ids_and_destination() {
    let mut a = ui();
    assert_eq!(click(&mut a, "quickEffect")["op"], "devices.catalog");
    gallery_fixture(&mut a);
    check_frame(&mut a, "DeviceGallery");
    assert!(a.doc.element_by_id("add0").is_none());
    a.event(json!({"kind":"paste","text":"ECHO delay"}));
    assert_eq!(
        a.event(json!({"kind":"key","key":"return"}))["args"],
        json!({"trackId":0,"catalogId":"slot-1"})
    );
    click(&mut a, "galleryClear");
    a.event(json!({"kind":"size","width":640,"height":410}));
    check_frame(&mut a, "SmallGallery");
    click(&mut a, "galleryNext");
    assert!(a.doc.element_by_id("add1").is_none());
    click(&mut a, "galleryPrev");
    click(&mut a, "galleryKind1");
    assert_eq!(click(&mut a, "add0")["args"]["catalogId"], "slot-0");
    let mut m = example();
    m["selection"] = json!({"trackId":4});
    m["revision"] = json!(8);
    a.event(m);
    assert!(a.catalog.is_null());
    assert!(a.action("add0").is_null());
}
#[test]
fn gallery_swap_requires_confirmation_and_cancel_preserves_arrangement() {
    let mut a = ui();
    let mut data = example();
    data["devices"][0]["instrument"] = json!(true);
    a.event(data);
    click(&mut a, "quickInstrument");
    gallery_fixture(&mut a);
    a.event(json!({"kind":"key","key":"escape"}));
    assert_eq!(a.page, Arrange);
    assert!(a.catalog.is_null());
    click(&mut a, "quickInstrument");
    gallery_fixture(&mut a);
    assert!(!click(&mut a, "add0")["op"].is_string());
    let cmd = click(&mut a, "rackConfirm");
    assert_eq!(cmd["op"], "devices.replace");
    assert_eq!(cmd["args"]["devicePath"]["topLevelDeviceId"], 1);
}
#[test]
fn gallery_renders_decoded_png_and_tolerates_missing_images() {
    let mut a = ui();
    let file = std::env::temp_dir().join(format!("gallery-{}.png", std::process::id()));
    {
        let mut enc = png::Encoder::new(std::fs::File::create(&file).unwrap(), 4, 3);
        enc.set_color(png::ColorType::Rgb);
        enc.write_header()
            .unwrap()
            .write_image_data(&[224, 44, 191].repeat(12))
            .unwrap();
    }
    click(&mut a, "quickEffect");
    a.event(json!({"kind":"reply","op":"devices.catalog","value":[{"name":"Echo","type":"effect","catalogId":"echo"},{"name":"Room","catalogId":"room"}],"galleryFiles":[file,"missing.png"]}));
    for _ in 0..100 {
        if a.gallery.pictures.has(0) {
            break;
        }
        std::thread::sleep(std::time::Duration::from_millis(5));
        a.event(json!({"kind":"tick"}));
    }
    std::fs::remove_file(file).unwrap();
    assert!(a.gallery.pictures.has(0));
    check_frame(&mut a, "GalleryPNG");
    assert!(
        a.frame
            .chunks_exact(4)
            .filter(|p| p[0] == 191 && p[1] == 44 && p[2] == 224)
            .count()
            > 100
    );
    assert_eq!(click(&mut a, "add1")["args"]["catalogId"], "room");
}

#[test]
fn studio_track_creation_and_instrument_handoff() {
    let mut a = ui();
    click(&mut a, "newtrack");
    check_frame(&mut a, "NewTrack");
    click(&mut a, "trackKind1");
    let req = click(&mut a, "accept");
    assert_eq!(req["args"], json!({"name":"Group 13","type":"group"}));
    click(&mut a, "newtrack");
    a.event(json!({"kind":"paste","text":"Bass lead"}));
    let req = click(&mut a, "createInstrument");
    assert_eq!(req["args"], json!({"name":"Bass lead","type":"audio"}));
    a.event(json!({"kind":"reply","op":"tracks.create","value":{"id":21}}));
    let mut data = example();
    data["tracks"]
        .as_array_mut()
        .unwrap()
        .push(json!({"id":21,"name":"Bass lead"}));
    data["selection"] = json!({"trackId":21});
    data["revision"] = json!(8);
    assert_eq!(a.event(data)["op"], "devices.catalog");
    gallery_fixture(&mut a);
    assert!(a.doc.element_by_id("add1").is_none());
    assert_eq!(click(&mut a, "add0")["args"]["trackId"], 21);
}
#[test]
fn arrangement_slip_tools_and_mixer_gain() {
    let mut a = ui();
    click(&mut a, "editTool4");
    let p = center(&a, "clip12");
    let slip = gesture(&mut a, p, -48, 0, 1);
    assert_eq!(slip["op"], "workspace.slip");
    assert_eq!(slip["args"], json!({"clipId":12,"deltaBeats":2.0}));
    assert_eq!(slip["revision"], 7);
    a.event(json!({"kind":"key","key":"escape"}));
    assert_eq!(a.tool(), 0);
    click(&mut a, "editTool3");
    assert_eq!(click(&mut a, "clip12")["op"], "clips.split");
    a.start = 6.0;
    a.zoom = 40.0;
    a.track = 11;
    click(&mut a, "page2");
    center(&a, "fader11");
    click(&mut a, "gainEntry11");
    a.event(json!({"kind":"paste","text":"-6.0"}));
    let cmd = click(&mut a, "accept");
    assert_eq!(cmd["args"]["trackId"], 11);
    assert!((n(&cmd["args"]["volume"]) - 0.501187).abs() < 0.00001);
    click(&mut a, "page0");
    assert_eq!((a.start, a.zoom), (6., 40.));
}
#[test]
fn spectrum_styles_draw_the_same_history_differently() {
    let mut a = ui();
    click(&mut a, "page8");
    for i in 0..32 {
        a.event(sound_frame(i));
    }
    let mut previous = vec![];
    for name in ["Lines", "Trails", "Halo"] {
        check_frame(&mut a, &format!("Sound{name}"));
        let frame = a.render().unwrap().to_vec();
        assert_ne!(previous, frame);
        previous = frame;
        click(&mut a, "soundStyle");
    }
    assert_eq!(a.visuals.style, 0);
}
#[test]
fn empty_studio_and_compact_controls() {
    let mut a = ui();
    let mut data = example();
    data["tracks"] = json!([]);
    data["devices"] = json!([]);
    data["clips"] = json!([]);
    data["preferences"] = json!({"ShowBottomPanel":true});
    a.event(data);
    check_frame(&mut a, "EmptyStudio");
    click(&mut a, "startTrack");
    assert_eq!(click(&mut a, "accept")["op"], "tracks.create");
    a.event(json!({"kind":"size","width":640,"height":410}));
    check_frame(&mut a, "EmptyCompact");
    click(&mut a, "newtrack");
    click(&mut a, "cancelEdit");
}

fn nested_timeline() -> Workspace {
    let mut a = ui();
    let mut v = example();
    v["lanes"][0]["target"] = json!({"kind":"track_volume","devicePath":{"trackId":0}});
    v["lanes"].as_array_mut().unwrap().extend([
        json!({"id":5,"name":"Room send","type":"absolute","target":{"kind":"send_level","devicePath":{"trackId":1}},"points":[{"beatPosition":1,"value":0.28},{"beatPosition":8,"value":0.73}]}),
        json!({"id":4,"name":"Filter cutoff","type":"clip_based","target":{"kind":"device_parameter","devicePath":{"trackId":0}}}),
        json!({"id":6,"name":"Tempo","type":"absolute","target":{"kind":"tempo"}})
    ]);
    v["automationClips"] = json!([{"id":9,"laneId":4,"startBeat":2.,"lengthBeats":9.,"name":"Opening","points":[{"beatPosition":1.,"value":0.25},{"beatPosition":6.,"value":0.86}]}]);
    a.event(v);
    a
}

#[test]
fn vertical_lanes_resize_nest_and_edit_in_place() {
    let mut a = nested_timeline();
    let original = center(&a, "clip13").1;
    let grip = center(&a, "heightTrack0");
    gesture(&mut a, grip, 0, 64, 1);
    assert_eq!(center(&a, "clip13").1, original + 64);
    click(&mut a, "autoGroup0");
    assert_eq!(center(&a, "clip13").1, original + 64 + 2 * view::LANE);
    assert!(a.doc.element_by_id("curve5").is_none());
    let grip = center(&a, "heightAuto3");
    gesture(&mut a, grip, 0, 40, 1);
    let p = center(&a, "point3_0");
    let q = gesture(&mut a, p, 0, -32, 1);
    assert_eq!(q["op"], "automation.setPoints");
    assert!((n(&q["args"]["points"][0]["value"]) - 0.74).abs() < 0.02);
    let p = center(&a, "localpoint9_0");
    let q = gesture(&mut a, p, 0, -23, 1);
    assert_eq!(q["op"], "automation.updateClip");
    assert!((n(&q["args"]["points"][0]["value"]) - 0.5).abs() < 0.02);
    settle(&mut a);
    check_frame(&mut a, "NestedArrange");
    a.event(json!({"kind":"down","right":true,"x":p.0,"y":p.1}));
    assert_eq!(click(&mut a, "laneStep")["args"]["clipId"], 9);
    let clip = center(&a, "clip12");
    assert!(gesture(&mut a, clip, 0, p.1 - clip.1, 1)["op"].is_null());
    let dest = center(&a, "clip13").1;
    let q = gesture(&mut a, clip, 0, dest - clip.1, 1);
    assert_eq!(q["args"]["destination"]["trackId"], 1);
    assert_eq!(
        a.event(json!({"kind":"drop","x":500,"y":dest,"path":"sample.wav"}))["args"]["placement"]["trackId"],
        1
    );
    let grip = center(&a, "heightTrack0");
    gesture(&mut a, grip, 0, 0, 2);
    click(&mut a, "autoGroup0");
    assert_eq!(center(&a, "clip13").1, original);
}

#[test]
fn auto_groups_and_vertical_zoom_keep_identity_across_views() {
    let mut a = nested_timeline();
    click(&mut a, "autoGroup1");
    a.event(json!({"kind":"wheel","alt":true,"dy":0.1,"x":440,"y":150}));
    assert_eq!(a.row_layout().list[0].h, view::TRACK + 8);
    let old = center(&a, "point5_0");
    click(&mut a, "page4");
    check_frame(&mut a, "NestedAutomation");
    let layout = a.row_layout();
    let order: Vec<_> = layout.list.iter().filter_map(|r| r.lane).collect();
    assert_eq!(order, [3, 0, 2, 1]);
    click(&mut a, "autoGroup0");
    assert!(a.doc.element_by_id("curve3").is_none());
    center(&a, "point5_0");
    center(&a, "curve6");
    click(&mut a, "page0");
    assert_eq!(center(&a, "point5_0"), old);
    assert!(a.doc.element_by_id("curve3").is_none());
    a.event(json!({"kind":"wheel","dy":-20.,"x":455,"y":160}));
    assert_eq!(a.scroll, a.row_layout().max);
    center(&a, "clip23");
}

#[test]
fn inline_creation_targets_header_and_guarded_drops_ignore_new_rows() {
    let mut a = nested_timeline();
    a.event(json!({"kind":"down","right":true,"x":75,"y":view::GRID+view::TRACK+12}));
    click(&mut a, "context_newlane");
    let create = click(&mut a, "laneCreate1");
    assert_eq!(create["args"]["target"]["kind"], "track_pan");
    assert_eq!(create["args"]["target"]["devicePath"]["trackId"], 1);
    center(&a, "point5_0");
    let (x, y) = center(&a, "clip12");
    let dest = center(&a, "clip14").1;
    a.event(json!({"kind":"down","x":x,"y":y}));
    let mut data = a.model.clone();
    data["kind"] = json!("snapshot");
    data["revision"] = json!(8);
    data["agentCommits"] = json!(1);
    data["lanes"].as_array_mut().unwrap().push(json!({"id":7,"name":"Pan","type":"absolute","target":{"kind":"track_pan","devicePath":{"trackId":1}}}));
    a.event(data);
    assert!(a.event(json!({"kind":"up","x":x+50,"y":dest}))["op"].is_null());
    center(&a, "curve7");
}

#[test]
fn agent_projects_show_live_and_offline_work_without_switching_files() {
    let mut a = ui();
    let mut data = example();
    data["project"]["dirty"] = json!(true);
    data["live"] = json!({"mode":0,"track":1,"client":"Composer","operation":"Writing MIDI"});
    a.projects.jobs = vec![];
    for (i, (phase, name, agent)) in [
        ("rendering", "Ossuary Rite XIX", "Claude"),
        ("building", "Paper Moon", "Codex"),
        ("queued", "Harbor lights", "Composer"),
        ("complete", "Nightfall", "OST Maker"),
        ("failed", "Frost", "Offline worker"),
    ]
    .into_iter()
    .enumerate()
    {
        a.projects.jobs.push(json!({"name":name,"agent":agent,"phase":phase,"folder":format!("P:/MCPMusic/jobs/{name}"),"started":-85,"updated":-245-i as i64}));
    }
    a.projects.jobs[0]["project"] = json!("P:/Music/Ossuary Rite XIX.mgd");
    a.projects.jobs[3]["project"] = json!("P:/Music/Nightfall.mgd");
    a.projects.jobs[3]["render"] = json!("P:/Music/Nightfall.wav");
    a.event(data);
    let before = a.model["project"].clone();
    let pos = (a.track, a.clip, a.scroll);
    assert!(
        a.nav
            .items
            .iter()
            .any(|(k, v)| k == "agentProjects" && v == "Agents  4")
    );
    click(&mut a, "agentProjects");
    assert!(a.projects.open);
    center(&a, "jobsFolder0");
    center(&a, "jobsLocate");
    check_frame(&mut a, "AgentProjects");
    let play = click(&mut a, "jobsListen3");
    assert_eq!(play["op"], "workspace.agentProject");
    assert_eq!(
        play["args"],
        json!({"mode":"play","path":"P:/Music/Nightfall.wav"})
    );
    assert_eq!(a.model["project"], before);
    a.event(json!({"kind":"tick","live":a.activity,"agentPreview":"P:/Music/Nightfall.wav","agentPosition":65,"agentLength":212}));
    check_frame(&mut a, "Listening");
    assert_eq!(click(&mut a, "jobsStop")["args"]["mode"], "stop");
    let open = click(&mut a, "jobsOpen0");
    assert_eq!(
        open["args"],
        json!({"mode":"open","path":"P:/Music/Ossuary Rite XIX.mgd"})
    );
    assert_eq!(open["revision"], 7);
    a.event(json!({"kind":"agentError","error":"Save first"}));
    assert!(a.projects.open);
    click(&mut a, "jobsListen3");
    assert_eq!(
        a.event(json!({"kind":"key","key":"escape"}))["args"]["mode"],
        "stop"
    );
    click(&mut a, "agentProjects");
    a.event(json!({"kind":"size","width":1600,"height":900}));
    click(&mut a, "jobsClose");
    assert!(
        a.nav
            .items
            .iter()
            .any(|(k, v)| k == "agentProjects" && v.contains("Ossuary Rite XIX"))
    );
    click(&mut a, "agentProjects");
    assert!(click(&mut a, "jobsFolder0")["op"].is_null());
    a.event(json!({"kind":"size","width":640,"height":410}));
    check_frame(&mut a, "SmallAgentProjects");
    a.event(json!({"kind":"wheel","dy":-1.,"x":400,"y":210}));
    assert_eq!(a.projects.first, 1);
    click(&mut a, "jobsNext");
    assert_eq!(a.projects.first, 2);
    a.event(json!({"kind":"key","key":"escape"}));
    assert!(!a.projects.open);
    assert_eq!(pos, (a.track, a.clip, a.scroll));
    assert_eq!(a.model["project"], before);
    click(&mut a, "agentProjects");
    click(&mut a, "jobsLocate");
    assert!(!a.projects.open);
    assert_eq!(a.model["project"], before);
}

#[test]
fn signal_flow_tracks_taps_routing_hold_and_docked_mixing() {
    let mut a = ui();
    let mut v = example();
    v["preferences"] = json!({"ShowBottomPanel":true});
    v["lowerHeight"] = json!(209);
    v["tracks"][0]["flowOutput"] = json!("track:1");
    v["tracks"][0]["flowSends"] = json!([{"target":2,"gain":0.6,"pre":false}]);
    v["devices"]=json!(["Source","Drive","Amp","Cabinet","Room"].iter().enumerate().map(|(i,name)| json!({"name":name,"trackId":0,"flowId":10+i,"devicePath":{"trackId":0,"topLevelDeviceId":10+i},"instrument":i==0,"bypassed":i==4,"summary":[{"name":"Drive","currentValue":3.5,"unit":"dB","normalizedValue":0.65}]})).collect::<Vec<_>>());
    a.event(v);
    assert_eq!(click(&mut a, "flowOpen")["flowWatch"]["id"], 10);
    let source = click(&mut a, "flowNode1")["flowWatch"].clone();
    assert_eq!(source["id"], 11);
    let row = |gain: f64| {
        let wave = (0..512)
            .map(|i| {
                let t = i as f64 / 9.;
                (t.sin() + 0.25 * (t * 3.).cos()) * gain
            })
            .collect::<Vec<_>>();
        let mid = (0..120)
            .map(|i| -63. + gain * (20. + (i as f64 / 9.).sin() * 14. + (i as f64 / 3.).cos() * 7.))
            .collect::<Vec<_>>();
        let sides = mid.iter().map(|v| v * 1.12 - 8.).collect::<Vec<_>>();
        json!({"rms":20.*gain.log10()-12.,"side":0.32,"correlation":0.8,"mid":mid,"sides":sides,"wave":wave,"space":wave})
    };
    let packet = json!({"kind":"flow","source":source,"note":29,"velocity":108,"rate":48000,"before":row(0.5),"after":row(0.85)});
    a.event(packet.clone());
    check_frame(&mut a, "ChainFlow");
    assert!(click(&mut a, "flowHold")["flowWatch"].is_null());
    assert_eq!(click(&mut a, "flowHold")["flowWatch"], source);
    assert_eq!(click(&mut a, "flowDock")["flowWatch"], source);
    a.event(packet.clone());
    check_frame(&mut a, "ChainDockFlow");
    let mut next = packet.clone();
    next["after"] = row(0.26);
    a.event(next);
    assert_eq!(a.strips.len(), 1);
    let dock_frame = a.render().unwrap().to_vec();
    a.dirty = true;
    a.damage = Damage::Full;
    assert!(a.render().unwrap() == dock_frame.as_slice());
    assert_eq!(click(&mut a, "flowNext")["flowWatch"]["id"], 12);
    assert!(a.event(packet).is_null());
    click(&mut a, "flowExpand");
    click(&mut a, "flowNext");
    assert!(click(&mut a, "flowNext")["flowWatch"].is_null());
    assert_eq!(click(&mut a, "flowBus1")["args"]["trackId"], 2);
    click(&mut a, "flowUpstream");
    assert_eq!(click(&mut a, "flowBus0")["args"]["trackId"], 0);
    click(&mut a, "flowUpstream");
    click(&mut a, "flowTrack0");
    a.event(json!({"kind":"size","width":780,"height":470}));
    check_frame(&mut a, "ChainFlowSmall");
    a.event(json!({"kind":"size","width":1280,"height":760}));
    click(&mut a, "flowDock");
    assert!(click(&mut a, "dockTab4")["flowWatch"].is_null());
    check_frame(&mut a, "ChainDockMixer");
    let pos = center(&a, "mixGain1");
    let gain = gesture(&mut a, pos, 0, -10, 1);
    assert_eq!(gain["args"]["trackId"], 1);
    assert!(n(&gain["args"]["volume"]) > 0.85);
    assert_eq!(click(&mut a, "dockMute1")["args"]["trackId"], 1);
    check_frame(&mut a, "ChainInline");
    assert!(!a.docks.detached);
}

#[test]
fn loading_progress_is_non_modal_and_survives_view_and_layout_changes() {
    let mut a = ui();
    let packet = |name: &str, done: i32, total: i32, failed: i32| json!({"kind":"loading","visible":true,"detail":name,"done":done,"total":total,"failed":failed,"seconds":8});
    a.event(packet("Rite Pulse", 0, 0, 0));
    check_frame(&mut a, "LoadProject");
    assert_eq!(click(&mut a, "play")["op"], "transport.play");
    a.event(packet("Kontakt 8", 8, 31, 0));
    check_frame(&mut a, "LoadDevices");
    a.event(packet("Serum 2", 9, 31, 0));
    assert_eq!(a.strips.len(), 1);
    let incremental = a.render().unwrap().to_vec();
    a.dirty = true;
    a.damage = Damage::Full;
    assert!(incremental.as_slice() == a.render().unwrap());
    click(&mut a, "loadingToggle");
    assert!(a.loading.compact);
    click(&mut a, "page2");
    assert_eq!(a.page, Mix);
    check_frame(&mut a, "LoadCompact");
    click(&mut a, "loadingToggle");
    a.event(json!({"kind":"size","width":680,"height":438}));
    a.event(packet("", 31, 31, 2));
    check_frame(&mut a, "LoadFailed");
    a.event(json!({"kind":"loading","visible":false}));
    assert!(a.doc.element_by_id("loadingToggle").is_none());
    assert_eq!(a.page, Mix);
}

#[test]
fn loading_card_stays_fixed_over_scrolling_tracks() {
    let mut a = scroll_fixture(1000, 640);
    a.event(json!({"kind":"loading","visible":true,"done":7,"total":31,"detail":"Kontakt 8","seconds":3}));
    a.render().unwrap();
    for (dx, dy) in [
        (0., -0.1),
        (0., -0.2),
        (0., 0.08),
        (0., -0.6),
        (0., 0.18),
        (-0.1, 0.),
        (-0.7, 0.),
        (0.3, 0.),
        (0.02, 0.),
    ] {
        a.event(json!({"kind":"wheel","dx":dx,"dy":dy,"x":350,"y":200}));
        let shifted = a.render().unwrap().to_vec();
        a.damage = Damage::Full;
        a.dirty = true;
        assert!(
            a.render().unwrap() == shifted.as_slice(),
            "loading card moved at {dx} {dy}"
        );
    }
}

fn chain_example() -> V {
    let mut v = example();
    v["preferences"] =
        json!({"ShowBottomPanel":true,"ShowRightPanel":true,"MixerShowFxChain":true});
    v["lowerHeight"] = json!(200);
    let device = |track: i64, k: i64, name: &str, format: &str, index: i64| {
        json!({"name":name,"type":"effect","format":format,"instrument":k==1,"trackId":track,"bypassed":k==4,
            "chainIndex":index,"devicePath":{"trackId":track,"section":"fx","topLevelDeviceId":k,"steps":[]},
            "summary":[{"name":"Mix","index":2,"currentValue":0.4,"normalizedValue":0.4,"unit":"%","fraction":true}]})
    };
    // A rack sits at index 2, so the last two devices are numbered past it.
    v["devices"] = json!([
        device(0, 1, "Serum 2", "VST3", 0),
        device(0, 2, "Pro-Q 4", "VST3", 1),
        device(0, 3, "Compressor", "internal", 3),
        device(0, 4, "ValhallaRoom", "VST3", 4),
        device(1, 5, "Kontakt 8", "VST3", 0),
        device(1, 6, "Tape Saturator", "internal", 1),
    ]);
    v
}
fn right(a: &mut Workspace, name: &str) -> V {
    let (x, y) = center(a, name);
    a.event(json!({"kind":"down","x":x,"y":y,"right":true}))
}
fn controls() -> V {
    let row = |i: usize, name: &str, value: f64| json!({"index":i,"name":name,"minValue":0,"maxValue":1,"currentValue":value,"normalizedValue":value,"defaultValue":0.5,"unit":"","scale":"linear"});
    let list: Vec<_> = [
        "Threshold",
        "Ratio",
        "Attack",
        "Release",
        "Knee",
        "Makeup",
        "Mix",
        "Lookahead",
        "Range",
        "Hold",
        "Stereo link",
        "Output",
    ]
    .iter()
    .enumerate()
    .map(|(i, name)| row(i, name, 0.1 + i as f64 * 0.07))
    .collect();
    json!({"kind":"reply","op":"devices.listParameters","value":list})
}
#[test]
fn slots_open_toggle_and_remove_without_leaving_the_page() {
    let mut a = ui();
    a.event(chain_example());
    a.event(json!({"kind":"size","width":1280,"height":1000}));
    for (page, list) in [("page0", "_dock"), ("page0", "_side"), ("page2", "_fx")] {
        click(&mut a, page);
        let shown = a.page;
        let open = click(&mut a, &format!("open1{list}"));
        assert_eq!(open["op"], "devices.openEditor");
        assert_eq!(open["args"]["devicePath"]["topLevelDeviceId"], 2);
        let p = center(&a, &format!("device1{list}"));
        assert_eq!(gesture(&mut a, p, 0, 0, 1)["op"], "devices.listParameters");
        assert_eq!(gesture(&mut a, p, 0, 0, 2)["op"], "devices.openEditor");
        let power = click(&mut a, &format!("bypass1{list}"));
        assert_eq!(power["args"]["bypassed"], true);
        let gone = click(&mut a, &format!("slotDrop1{list}"));
        assert_eq!(gone["op"], "devices.remove");
        assert_eq!(gone["args"]["devicePath"]["topLevelDeviceId"], 2);
        assert_eq!(a.page, shown);
        a.slots.after = None;
    }
    a.event(json!({"kind":"reply","op":"devices.openEditor","value":{"accepted":false}}));
    assert!(a.status.contains("still be loading"));
}
#[test]
fn slots_drag_to_reorder_around_racks() {
    let mut a = ui();
    a.event(chain_example());
    let from = center(&a, "device0_dock");
    let to = center(&a, "device2_dock");
    let r = gesture(&mut a, from, to.0 - from.0 + 30, 0, 1);
    assert_eq!(r["op"], "devices.move");
    assert_eq!(r["args"]["devicePath"]["topLevelDeviceId"], 1);
    assert_eq!(r["args"]["toIndex"], 4);
    let r = gesture(&mut a, from, to.0 - from.0 - 30, 0, 1);
    assert_eq!(r["args"]["toIndex"], 3);
    // A drop beside itself, or away from the chain, changes nothing.
    assert!(gesture(&mut a, from, 40, 0, 1)["op"].is_null());
    assert!(gesture(&mut a, from, 0, -400, 1)["op"].is_null());
    click(&mut a, "page2");
    let from = center(&a, "device3_fx");
    let to = center(&a, "device1_fx");
    let r = gesture(&mut a, from, 0, to.1 - from.1 - 6, 1);
    assert_eq!(r["args"]["toIndex"], 1);
    // The engine reads the index as a gap, so moving later skips past the neighbour.
    click(&mut a, "page5");
    click(&mut a, "device0");
    assert_eq!(click(&mut a, "rackDown")["args"]["toIndex"], 2);
    click(&mut a, "device1");
    assert_eq!(click(&mut a, "rackUp")["args"]["toIndex"], 0);
}
#[test]
fn slots_insert_beside_a_device_and_follow_nested_chains() {
    let mut a = ui();
    let mut v = chain_example();
    a.event(v.clone());
    let catalog = json!({"kind":"reply","op":"devices.catalog","value":[{"name":"Limiter","catalogId":"lim","format":"internal","type":"effect"}]});
    assert_eq!(click(&mut a, "slotBefore2_dock")["op"], "devices.catalog");
    a.event(catalog.clone());
    let added = a.event(json!({"kind":"key","key":"return"}));
    assert_eq!(
        added["args"],
        json!({"trackId":0,"catalogId":"lim","index":3})
    );
    a.close_gallery();
    v["devices"][1]["devicePath"] = json!({"trackId":0,"section":"fx","topLevelDeviceId":null,"steps":[{"type":"rack","id":9},{"type":"chain","id":4},{"type":"device","id":2}]});
    v["devices"][1]["chainIndex"] = json!(0);
    a.event(v);
    right(&mut a, "device1_dock");
    check_frame(&mut a, "SlotMenu");
    click(&mut a, "context_slotAfter1_menu");
    a.event(catalog);
    let added = a.event(json!({"kind":"key","key":"return"}));
    assert_eq!(added["args"]["index"], 1);
    assert_eq!(
        added["args"]["parentPath"]["steps"],
        json!([{"type":"rack","id":9},{"type":"chain","id":4}])
    );
}
#[test]
fn slot_keys_never_reach_the_selected_clip() {
    let mut a = ui();
    let mut v = chain_example();
    a.event(v.clone());
    click(&mut a, "device3_dock");
    let gone = a.event(json!({"kind":"key","key":"delete","command":0x1006}));
    assert_eq!(gone["op"], "devices.remove");
    v["devices"].as_array_mut().unwrap().remove(3);
    v["revision"] = json!(8);
    let next = a.event(v.clone());
    assert_eq!(next["op"], "devices.listParameters");
    assert_eq!(a.device["topLevelDeviceId"], 3);
    v["devices"] = json!([]);
    v["revision"] = json!(9);
    a.event(v);
    assert!(a.event(json!({"kind":"key","key":"delete"}))["op"].is_null());
    click(&mut a, "clip12");
    assert_eq!(
        a.event(json!({"kind":"key","key":"delete"}))["op"],
        "clips.delete"
    );
}
#[test]
fn a_parameter_drag_is_heard_live_and_commits_or_cancels_once() {
    let mut a = ui();
    let mut v = chain_example();
    a.event(v.clone());
    click(&mut a, "page2");
    click(&mut a, "device5_mix");
    v["selection"] = json!({"trackId":1});
    v["revision"] = json!(8);
    a.event(v);
    a.event(controls());
    let (x, y) = center(&a, "param0");
    a.event(json!({"kind":"down","x":x,"y":y,"count":1}));
    assert!(a.event(json!({"kind":"drag","x":x+2,"y":y}))["op"].is_null());
    let held = a.event(json!({"kind":"drag","x":x+26,"y":y}));
    assert_eq!(held["op"], "workspace.gesture");
    assert_eq!(held["args"]["devicePath"], a.device);
    assert_eq!(held["args"]["parameterIndex"], 0);
    assert_eq!(held["args"]["expectedName"], "Threshold");
    assert!((n(&held["args"]["value"]) - 0.2).abs() < 1e-9);
    // Back inside the click slop the drag is still the host's to follow.
    assert_eq!(
        a.event(json!({"kind":"drag","x":x+1,"y":y}))["op"],
        "workspace.gesture"
    );
    a.event(json!({"kind":"drag","x":x+26,"y":y}));
    let done = a.event(json!({"kind":"up","x":x+26,"y":y}));
    assert_eq!(done["op"], "devices.setParameter");
    assert_eq!(done["args"], held["args"]);
    let idle = json!({"kind":"tick","transport":{"positionBeats":3.5,"playing":false}});
    assert!(a.event(idle.clone())["op"].is_null());

    // The host's answer moves the knob, unless it names a device that is not the one shown.
    let mut value = a.params[0].clone();
    value["currentValue"] = json!(0.6);
    a.event(json!({"kind":"reply","op":"devices.setParameter","devicePath":{"trackId":9},"value":value}));
    assert!((n(&a.params[0]["currentValue"]) - 0.1).abs() < 1e-9);
    a.event(
        json!({"kind":"reply","op":"devices.setParameter","devicePath":a.device,"value":value}),
    );
    assert!((n(&a.params[0]["currentValue"]) - 0.6).abs() < 1e-9);

    let (x, y) = center(&a, "param0");
    a.event(json!({"kind":"down","x":x,"y":y,"count":1}));
    let held = a.event(json!({"kind":"drag","x":x+26,"y":y}));
    assert!((n(&held["args"]["value"]) - 0.7).abs() < 1e-9);
    let cancelled = a.event(json!({"kind":"key","key":"escape"}));
    assert_eq!(cancelled["op"], "workspace.gesture");
    assert_eq!(cancelled["args"], json!({"cancel":true}));
    assert!(a.event(json!({"kind":"up","x":x+26,"y":y}))["op"].is_null());
    assert!(a.event(idle)["op"].is_null());

    // A double click resets on release and never opens a live drag.
    a.event(json!({"kind":"down","x":x,"y":y,"count":2}));
    assert!(a.event(json!({"kind":"drag","x":x+26,"y":y}))["op"].is_null());
    let reset = a.event(json!({"kind":"up","x":x+26,"y":y}));
    assert_eq!(reset["op"], "devices.setParameter");
    assert_eq!(reset["args"]["value"], 0.5);

    // The Devices list has no dial to redraw, and its rows are held the same way.
    let mut a = ui();
    click(&mut a, "page5");
    click(&mut a, "device0");
    a.event(json!({"kind":"reply","op":"devices.listParameters","value":[{"index":7,"name":"Cutoff","minValue":20,"maxValue":20000,"currentValue":600,"normalizedValue":0.48,"defaultValue":1000,"unit":"Hz","scale":"logarithmic"}]}));
    let (x, y) = center(&a, "param0");
    a.event(json!({"kind":"down","x":x,"y":y,"count":1}));
    let held = a.event(json!({"kind":"drag","x":x+26,"y":y}));
    assert_eq!(held["op"], "workspace.gesture");
    assert_eq!(held["args"]["parameterIndex"], 7);
    assert!((n(&held["args"]["value"]) - 600. * 1000f64.powf(0.1)).abs() < 1e-6);
    let done = a.event(json!({"kind":"up","x":x+26,"y":y}));
    assert_eq!(done["op"], "devices.setParameter");
    assert_eq!(done["args"], held["args"]);
}
#[test]
fn mixer_slots_select_their_own_track_first() {
    let mut a = ui();
    let mut v = chain_example();
    a.event(v.clone());
    click(&mut a, "page2");
    let pick = click(&mut a, "device5_mix");
    assert_eq!(pick["op"], "selection.set");
    assert_eq!(pick["args"]["trackId"], 1);
    v["selection"] = json!({"trackId":1});
    v["revision"] = json!(8);
    let load = a.event(v.clone());
    assert_eq!(load["op"], "devices.listParameters");
    assert_eq!(load["args"]["devicePath"]["topLevelDeviceId"], 6);
    a.event(controls());
    check_frame(&mut a, "SlotMixer");
    let p = center(&a, "param0");
    assert_eq!(gesture(&mut a, p, 26, 0, 1)["op"], "devices.setParameter");
    // An internal device opens its faceplate and Back returns to the mixer.
    click(&mut a, "open5_fx");
    assert_eq!(a.page, Devices);
    click(&mut a, "panelClose");
    assert_eq!(a.page, Mix);
    assert_eq!(click(&mut a, "slotAdd2")["args"]["trackId"], 2);
    v["selection"] = json!({"trackId":2});
    v["revision"] = json!(9);
    assert_eq!(a.event(v)["op"], "devices.catalog");
}
#[test]
fn slot_views_render() {
    let mut a = ui();
    a.event(chain_example());
    check_frame(&mut a, "SlotIdle");
    click(&mut a, "device2_dock");
    a.event(controls());
    check_frame(&mut a, "SlotDock");
    click(&mut a, "page5");
    check_frame(&mut a, "SlotDevices");
    click(&mut a, "page0");
    let (x, y) = center(&a, "device0_dock");
    a.event(json!({"kind":"down","x":x,"y":y}));
    a.event(json!({"kind":"drag","x":x+400,"y":y}));
    check_frame(&mut a, "SlotDrag");
    a.event(json!({"kind":"up","x":x,"y":y}));
    a.event(json!({"kind":"size","width":820,"height":520}));
    check_frame(&mut a, "SlotSmall");
    a.event(json!({"kind":"size","width":1920,"height":1080}));
    check_frame(&mut a, "SlotWide");
}

#[test]
fn the_master_strip_edits_the_master_and_never_a_track() {
    let mut a = ui();
    click(&mut a, "page2");
    let fader = center(&a, "masterFader");
    let drag = gesture(&mut a, fader, 0, 40, 1);
    assert_eq!(drag["op"], "workspace.mix");
    assert!(n(&drag["args"]["volume"]) > 0. && n(&drag["args"]["volume"]) < 2.);
    let pan = center(&a, "masterPan");
    let args = gesture(&mut a, pan, -35, 0, 1)["args"].clone();
    assert_eq!(args, json!({"pan":-0.5}));
    assert_eq!(gesture(&mut a, pan, 0, 0, 2)["args"], json!({"pan":0.0}));
    assert_eq!(click(&mut a, "masterMute")["args"], json!({"muted":true}));
    click(&mut a, "masterEntry");
    a.event(json!({"kind":"key","key":"-","text":"-"}));
    a.event(json!({"kind":"key","key":"6","text":"6"}));
    let typed = click(&mut a, "accept");
    assert_eq!(typed["op"], "workspace.mix");
    assert!((n(&typed["args"]["volume"]) - 0.501).abs() < 0.001);
    click(&mut a, "masterSound");
    assert_eq!(a.page, Sound);
}
#[test]
fn a_host_without_a_master_channel_shows_no_master_strip() {
    let mut a = Workspace::new();
    let mut v = example();
    v.as_object_mut().unwrap().remove("mix");
    a.event(v);
    a.event(json!({"kind":"size","width":1280,"height":760}));
    click(&mut a, "page2");
    assert!(a.doc.element_by_id("masterFader").is_none());
    assert_eq!(a.master_width(), 0);
}
#[test]
fn the_display_counts_bars_beats_and_sixteenths_in_the_song_metre() {
    let mut a = ui();
    let bar = a.bar();
    for (beats, text) in [
        (0., "1.1.1"),
        (3.5, "1.4.3"),
        (4., "2.1.1"),
        (9.75, "3.2.4"),
    ] {
        assert_eq!(a.position_text(beats, bar), text);
    }
    let mut v = example();
    v["project"]["timeSignatureNumerator"] = json!(7);
    v["project"]["timeSignatureDenominator"] = json!(8);
    a.event(v);
    let bar = a.bar();
    for (beats, text) in [(3.5, "2.1.1"), (3.25, "1.7.2"), (0.5, "1.2.1")] {
        assert_eq!(a.position_text(beats, bar), text);
    }
}
#[test]
fn transport_icons_send_their_commands_and_say_their_state() {
    let mut a = ui();
    assert_eq!(click(&mut a, "click")["args"]["id"], 0x200d);
    assert_eq!(click(&mut a, "undo")["args"]["id"], 0x1000);
    let label = |a: &Workspace, name: &str| {
        let all = a.accessibility();
        let row = rows(&all["controls"])
            .iter()
            .find(|v| v["id"] == name)
            .cloned();
        s(&row.unwrap()["title"]).to_owned()
    };
    assert!(label(&a, "click").starts_with("Metronome off"));
    let mut mix = example()["mix"].clone();
    mix["click"] = json!(true);
    a.event(json!({"kind":"tick","transport":example()["transport"],"mix":mix}));
    assert!(label(&a, "click").starts_with("Metronome on"));
    assert!(label(&a, "play").starts_with("Play"));
}

#[test]
fn shaped_curves_keep_their_bends_and_alt_edits_them() {
    let mut a = nested_timeline();
    let mut v = a.model.clone();
    v["kind"] = json!("snapshot");
    v["lanes"][0]["unit"] = json!("dB");
    v["lanes"][0]["minValue"] = json!(-60.);
    v["lanes"][0]["maxValue"] = json!(6.);
    v["lanes"][0]["scale"] = json!("fader_db");
    v["lanes"][0]["points"] = json!([
        {"beatPosition":2.,"value":0.2,"curve":"linear","tension":1.2},
        {"beatPosition":8.,"value":0.8,"curve":"bezier","shape":[-1.,0.,2.,0.1]},
        {"beatPosition":16.,"value":0.4,"curve":"linear"}]);
    a.event(v.clone());
    click(&mut a, "autoGroup0");
    let p = center(&a, "point3_1");
    a.event(json!({"kind":"down","x":p.0,"y":p.1}));
    a.event(json!({"kind":"drag","x":p.0+24,"y":p.1+20}));
    let shown = a.drag_note().unwrap();
    assert!(shown.contains("dB") && shown.contains("3.2.1"), "{shown}");
    check_frame(&mut a, "CurveDrag");
    let q = a.event(json!({"kind":"up","x":p.0+24,"y":p.1+20}));
    assert_eq!(q["op"], "workspace.points");
    let points = &q["args"]["points"];
    assert_eq!(points[0]["tension"], 1.2);
    assert_eq!(points[1]["shape"], json!([-1., 0., 2., 0.1]));
    assert_eq!(points[1]["beatPosition"], 9.);
    a.event(v.clone());
    // Alt and a drag on the line bends the run it lands on.
    let (x, y) = (p.0 - 60, center(&a, "point3_1").1 + 36);
    assert_eq!(a.target(x as f64, y as f64), "curve3");
    a.event(json!({"kind":"down","x":x,"y":y,"alt":true}));
    a.event(json!({"kind":"drag","x":x,"y":y-45,"alt":true}));
    check_frame(&mut a, "CurveBend");
    let q = a.event(json!({"kind":"up","x":x,"y":y-45,"alt":true}));
    let bend = n(&q["args"]["points"][0]["tension"]);
    assert!((bend - 0.2).abs() < 1e-6, "{bend}");
    a.event(v.clone());
    // Escape leaves the stored curve alone.
    a.event(json!({"kind":"down","x":p.0,"y":p.1}));
    a.event(json!({"kind":"drag","x":p.0,"y":p.1+20}));
    a.event(json!({"kind":"key","key":"escape"}));
    assert!(a.timeline_ui.draft.is_none());
    assert!(a.event(json!({"kind":"up","x":p.0,"y":p.1+20}))["op"].is_null());
    // Alt and a click removes the point. The others keep their shapes.
    a.event(json!({"kind":"down","x":p.0,"y":p.1,"alt":true}));
    let q = a.event(json!({"kind":"up","x":p.0,"y":p.1,"alt":true}));
    assert_eq!(q["args"]["points"].as_array().unwrap().len(), 2);
    assert_eq!(q["args"]["points"][0]["tension"], 1.2);
    a.event(v);
    a.event(json!({"kind":"down","right":true,"x":p.0,"y":p.1}));
    check_frame(&mut a, "CurveMenu");
    a.event(json!({"kind":"key","key":"escape"}));
    // A double-click takes the value in the target's own unit.
    a.event(json!({"kind":"down","x":p.0,"y":p.1,"count":2}));
    a.event(json!({"kind":"up","x":p.0,"y":p.1,"count":2}));
    assert_eq!(a.editing.as_deref(), Some("Point value (-60 to 6 dB)"));
    check_frame(&mut a, "CurveValue");
}

#[test]
fn piano_roll_scales_keys_shows_other_parts_and_previews_the_group() {
    let mut a = ui();
    let p = center(&a, "clip12");
    gesture(&mut a, p, 0, 0, 2);
    // The whole clip and all it plays are in view on arrival.
    for e in rows(&a.clip()["midiEvents"]) {
        center(&a, &format!("note{}", id(&e["id"])));
    }
    let first = center(&a, "note1");
    let pitch = |a: &Workspace| a.top - (first.1 - view::GRID) / a.key_height();
    let (before, key) = (pitch(&a), a.key_height());
    a.event(json!({"kind":"wheel","alt":true,"dy":0.1,"x":first.0,"y":first.1}));
    assert_eq!(a.key_height(), key + 2);
    assert!((pitch(&a) - before).abs() <= 1);
    click(&mut a, "ghostNotes");
    assert!(a.page_markup().html.contains("ghostNote"));
    click(&mut a, "fitNotes");
    assert_eq!(a.key_height(), key);
    a.event(json!({"kind":"key","key":"a","ctrl":true}));
    assert!(a.notes_chosen().starts_with("15 notes"));
    let (x, y) = center(&a, "note1");
    a.event(json!({"kind":"down","x":x,"y":y}));
    a.event(json!({"kind":"drag","x":x,"y":y-2*key}));
    let moved = |a: &Workspace| -> Vec<i64> {
        a.shown_events()
            .iter()
            .map(|(e, _)| id(&e["note"]))
            .collect()
    };
    let drawn = moved(&a);
    assert_eq!(drawn[0], id(&a.clip()["midiEvents"][0]["note"]) + 2);
    check_frame(&mut a, "NotesDrag");
    let q = a.event(json!({"kind":"up","x":x,"y":y-2*key}));
    let sent: Vec<_> = rows(&q["args"]["events"])
        .iter()
        .map(|e| id(&e["note"]))
        .collect();
    assert_eq!(sent, drawn);
}

#[test]
fn a_captured_window_replaces_the_drawn_settings() {
    let mut a = ui();
    let mut v = chain_example();
    let kept = std::env::var("MAGDA_PLUGIN_PICTURE").ok();
    let file = std::env::temp_dir().join(format!("magda-chain-{}.png", std::process::id()));
    if let Some(from) = &kept {
        std::fs::copy(from, &file).unwrap();
    } else {
        let mut enc = png::Encoder::new(std::fs::File::create(&file).unwrap(), 64, 40);
        enc.set_color(png::ColorType::Rgb);
        enc.write_header()
            .unwrap()
            .write_image_data(&[191, 44, 224].repeat(64 * 40))
            .unwrap();
    }
    v["devices"][0]["picture"] = json!(file);
    a.event(v);
    for _ in 0..200 {
        if a.slots.pictures.has(0) {
            break;
        }
        std::thread::sleep(std::time::Duration::from_millis(5));
        a.event(json!({"kind":"tick"}));
    }
    std::fs::remove_file(file).unwrap();
    assert!(a.slots.pictures.has(0));
    check_frame(&mut a, "SlotPicture");
    if kept.is_none() {
        let paint = a
            .frame
            .chunks_exact(4)
            .filter(|p| p[..3] == [224, 44, 191] || p[..3] == [191, 44, 224]);
        assert!(paint.count() > 1000);
    }
}

#[test]
fn a_tooltip_shows_its_words() {
    let mut a = nested_timeline();
    click(&mut a, "autoGroup0");
    let (x, y) = center(&a, "point3_0");
    a.event(json!({"kind":"tick","transport":{"positionBeats":1.}}));
    a.event(json!({"kind":"move","x":x,"y":y}));
    for i in 0..14 {
        a.event(json!({"kind":"tick","transport":{"positionBeats":i as f64 * 0.01}}));
    }
    let r = a
        .doc
        .element_rect(a.doc.element_by_id("hint").unwrap())
        .unwrap();
    assert!(r.w > 40.);
    check_frame(&mut a, "Tooltip");
    let mut inks = std::collections::BTreeSet::new();
    for yy in r.y as usize + 4..(r.y + r.h) as usize - 4 {
        for xx in r.x as usize + 8..(r.x + r.w) as usize - 8 {
            inks.insert(a.frame[(yy * a.w as usize + xx) * 4]);
        }
    }
    assert!(inks.len() > 8, "a blank card: {inks:?}");
}

#[test]
fn a_locked_key_keeps_placed_dragged_and_nudged_notes_in_the_scale() {
    let mut a = ui();
    let keyed = |a: &mut Workspace, lock: bool, pads: bool| {
        let mut v = example();
        v["project"]["keyRoot"] = json!(0);
        v["project"]["keyQuality"] = json!("major");
        v["project"]["keyLock"] = json!(lock);
        if pads {
            v["pads"] = json!([{"gridPath":{"trackId":0,"topLevelDeviceId":1},"index":0}]);
        }
        a.event(v);
    };
    let p = center(&a, "clip12");
    gesture(&mut a, p, 0, 0, 2);
    // With no key, a first choice turns the lock on with it.
    click(&mut a, "scaleOpen");
    let q = click(&mut a, "scaleRoot9");
    assert_eq!(q["op"], "workspace.key");
    assert_eq!(
        q["args"],
        json!({"root":9,"quality":0,"scale":"","lock":true})
    );
    a.event(json!({"kind":"key","key":"escape"}));
    assert!(!a.timeline_ui.scales);
    keyed(&mut a, true, false);
    let place = |a: &mut Workspace, pitch: i32| {
        let y = a.grid_top() + (a.top - pitch) * a.key_height() + a.key_height() / 2;
        // The last sixteenth of the clip is empty on every row.
        let x = a.at(7.8) as i32;
        assert_eq!(a.target(x as f64, y as f64), format!("pitch{pitch}"));
        gesture(a, (x, y), 0, 0, 2)["args"]["note"].clone()
    };
    assert_eq!(place(&mut a, 61), 60);
    assert_eq!(place(&mut a, 62), 62);
    check_frame(&mut a, "ScaleNotes");
    // Dragging previews and writes the same notes, all of them in the key.
    a.event(json!({"kind":"key","key":"a","ctrl":true}));
    let (x, y) = center(&a, "note1");
    let key = a.key_height();
    a.event(json!({"kind":"down","x":x,"y":y}));
    a.event(json!({"kind":"drag","x":x,"y":y-3*key}));
    let drawn: Vec<_> = a
        .shown_events()
        .iter()
        .map(|(e, _)| id(&e["note"]))
        .collect();
    let q = a.event(json!({"kind":"up","x":x,"y":y-3*key}));
    let sent: Vec<_> = rows(&q["args"]["events"])
        .iter()
        .map(|e| id(&e["note"]))
        .collect();
    assert_eq!(sent, drawn);
    let scale = a.song_scale().unwrap();
    assert!(sent.iter().all(|p| scale.has(*p)), "{sent:?}");
    settle(&mut a);
    a.event(json!({"kind":"key","key":"a","ctrl":true}));
    let q = a.event(json!({"kind":"key","key":"up"}));
    assert!(
        rows(&q["args"]["events"])
            .iter()
            .all(|e| scale.has(id(&e["note"])))
    );
    settle(&mut a);
    // Moving in time alone rewrites no pitch.
    let before: Vec<_> = a.selected_events().iter().map(|e| id(&e["note"])).collect();
    let q = a.event(json!({"kind":"key","key":"right"}));
    if q["op"].is_string() {
        let after: Vec<_> = rows(&q["args"]["events"])
            .iter()
            .map(|e| id(&e["note"]))
            .collect();
        assert_eq!(after, before);
    }
    settle(&mut a);
    click(&mut a, "scaleOpen");
    check_frame(&mut a, "ScaleMenu");
    let q = click(&mut a, "scaleKind13");
    assert_eq!(q["args"]["scale"], "hirajoshi");
    assert_eq!(q["args"]["quality"], 1);
    assert_eq!(click(&mut a, "scaleLock")["args"]["lock"], false);
    assert_eq!(click(&mut a, "scaleFind")["op"], "workspace.key");
    let q = click(&mut a, "scaleFix");
    assert_eq!(q["op"], "clips.updateMidiEvents");
    let fixed = rows(&q["args"]["events"]);
    assert!(!fixed.is_empty() && fixed.iter().all(|e| scale.has(id(&e["note"]))));
    // Off, or on a Drum Grid track, every row takes notes.
    keyed(&mut a, false, false);
    assert_eq!(place(&mut a, 61), 61);
    keyed(&mut a, true, true);
    assert_eq!(place(&mut a, 61), 61);
}

/// A piano roll at fixed cells, and points in it by pitch and beat.
fn roll() -> Workspace {
    let mut a = ui();
    let p = center(&a, "clip12");
    gesture(&mut a, p, 0, 0, 2);
    a
}
fn spot(a: &Workspace, pitch: i32, beat: f64) -> (i32, i32) {
    let y = a.grid_top() + (a.top - pitch) * a.key_height() + a.key_height() / 2;
    (a.at(beat).round() as i32 + 1, y)
}
/// The host's next snapshot, with these events in the open clip.
fn confirm(a: &mut Workspace, edit: impl Fn(&mut Vec<V>)) {
    let mut data = a.model.clone();
    data["kind"] = json!("snapshot");
    data["revision"] = json!(id(&data["revision"]) + 1);
    edit(data["clips"][0]["midiEvents"].as_array_mut().unwrap());
    a.event(data);
}

#[test]
fn keys_play_while_held_and_slide_to_their_neighbours() {
    let mut a = roll();
    let (x, y) = center(&a, "key62");
    let down = a.event(json!({"kind":"down","x":x,"y":y,"count":1}));
    assert_eq!(down["audition"]["trackId"], 0);
    assert_eq!(down["audition"]["notes"][0][0], 62);
    check_frame(&mut a, "RollKeys");
    let key = a.key_height();
    let slide = a.event(json!({"kind":"drag","x":x,"y":y-key}));
    assert_eq!(slide["audition"]["notes"][0][0], 63);
    // Holding still sends nothing more.
    let still = a.event(json!({"kind":"drag","x":x,"y":y-key}));
    assert!(still.get("audition").is_none());
    let up = a.event(json!({"kind":"up","x":x,"y":y-key}));
    assert_eq!(up["audition"]["notes"], json!([]));
    assert!(up["op"].is_null());
    // Losing the window releases the note too.
    a.event(json!({"kind":"down","x":x,"y":y,"count":1}));
    assert_eq!(
        a.event(json!({"kind":"blur"}))["audition"]["notes"],
        json!([])
    );
    // Notes sound as they are picked up, unless Hear is off. Keys always do.
    let (x, y) = center(&a, "note1");
    let pick = a.event(json!({"kind":"down","x":x,"y":y,"count":1}));
    assert_eq!(pick["audition"]["notes"], json!([[58, 100]]));
    let moved = a.event(json!({"kind":"drag","x":x,"y":y-2*key}));
    assert_eq!(moved["audition"]["notes"][0][0], 60);
    a.event(json!({"kind":"up","x":x,"y":y-2*key}));
    settle(&mut a);
    click(&mut a, "hearNotes");
    let pick = a.event(json!({"kind":"down","x":x,"y":y,"count":1}));
    assert!(pick.get("audition").is_none());
    a.event(json!({"kind":"up","x":x,"y":y}));
}

#[test]
fn drawing_fills_the_cell_under_the_pointer_and_keeps_its_length() {
    let mut a = roll();
    a.event(json!({"kind":"key","key":"2"}));
    assert_eq!(a.tool(), 1);
    // The right half of a cell still belongs to that cell.
    let (x, y) = spot(&a, 70, 1.0);
    let half = (a.zoom * 0.2) as i32;
    a.event(json!({"kind":"down","x":x+half,"y":y,"count":1}));
    assert_eq!(a.shown_events().len(), 16);
    let q = a.event(json!({"kind":"up","x":x+half,"y":y}));
    assert_eq!(q["op"], "clips.addMidiNote");
    assert_eq!(q["args"]["startBeat"], 1.);
    assert_eq!(q["args"]["lengthBeats"], 0.25);
    // A second press survives the first note being confirmed, and is drawn on.
    let (x, y) = spot(&a, 71, 2.0);
    a.event(json!({"kind":"down","x":x,"y":y,"count":1}));
    confirm(&mut a, |e| {
        e.push(json!({"type":"note","id":90,"beat":1.,"note":70,"velocity":100,"lengthBeats":0.25}))
    });
    assert!(a.press.is_some());
    assert_eq!(a.notes.selected, std::collections::BTreeSet::from([90]));
    let to = a.at(2.6) as i32;
    a.event(json!({"kind":"drag","x":to,"y":y}));
    let q = a.event(json!({"kind":"up","x":to,"y":y}));
    assert_eq!(q["args"]["lengthBeats"], 0.75);
    assert_eq!(q["revision"], 8);
    settle(&mut a);
    // The next note repeats that length until the grid changes.
    let (x, y) = spot(&a, 72, 4.0);
    let q = gesture(&mut a, (x, y), 0, 0, 1);
    assert_eq!(q["args"]["lengthBeats"], 0.75);
    settle(&mut a);
    click(&mut a, "step");
    check_frame(&mut a, "RollGrid");
    click(&mut a, "context_gridTo8");
    let p = spot(&a, 72, 4.4);
    let q = gesture(&mut a, p, 0, 0, 1);
    assert!((n(&q["args"]["startBeat"]) - 13. / 3.).abs() < 1e-9);
    assert!((n(&q["args"]["lengthBeats"]) - 1. / 3.).abs() < 1e-9);
}

#[test]
fn paint_and_erase_are_one_edit_each() {
    let mut a = roll();
    click(&mut a, "rollTool4");
    let (from, to) = (spot(&a, 71, 0.), spot(&a, 71, 2.9));
    a.event(json!({"kind":"down","x":from.0,"y":from.1,"count":1}));
    // One long jump still fills every cell on the way.
    a.event(json!({"kind":"drag","x":to.0,"y":to.1}));
    check_frame(&mut a, "RollPaint");
    let q = a.event(json!({"kind":"up","x":to.0,"y":to.1}));
    assert_eq!(q["op"], "clips.addMidiEvents");
    let notes = rows(&q["args"]["events"]);
    assert_eq!(notes.len(), 12);
    assert!(
        notes
            .iter()
            .all(|e| e["note"] == 71 && e.get("id").is_none())
    );
    settle(&mut a);
    // Painting over a note leaves it alone.
    let (x, y) = center(&a, "note1");
    assert!(gesture(&mut a, (x, y), 0, 0, 1)["op"].is_null());
    // The right button erases from the same tool.
    let (from, to) = (center(&a, "note1"), center(&a, "note2"));
    a.event(json!({"kind":"down","right":true,"x":from.0,"y":from.1,"count":1}));
    a.event(json!({"kind":"drag","x":to.0,"y":to.1}));
    assert_eq!(a.shown_events().len(), 13);
    let q = a.event(json!({"kind":"up","x":to.0,"y":to.1}));
    assert_eq!(q["op"], "clips.deleteMidiEvents");
    assert_eq!(q["args"]["eventIds"], json!([1, 2]));
    let kept = a.clip()["midiEvents"].clone();
    confirm(&mut a, |e| {
        e.drain(..2);
    });
    assert_eq!(a.shown_events().len(), 13);
    // Undo brings them back selected.
    confirm(&mut a, |e| e.clone_from(kept.as_array().unwrap()));
    assert_eq!(a.notes.selected.iter().copied().collect::<Vec<_>>(), [1, 2]);
    // In Select a right-drag erases too, from an empty row or a note.
    a.event(json!({"kind":"key","key":"1"}));
    let (from, to) = (spot(&a, 71, 0.), center(&a, "note1"));
    a.event(json!({"kind":"down","right":true,"x":from.0,"y":from.1,"count":1}));
    a.event(json!({"kind":"drag","x":to.0,"y":to.1}));
    assert_eq!(a.shown_events().len(), 14);
    check_frame(&mut a, "RollRightErase");
    let q = a.event(json!({"kind":"up","x":to.0,"y":to.1}));
    assert_eq!(q["args"]["eventIds"], json!([1]));
    assert!(a.context.is_none());
    assert_eq!(a.tool(), 0);
    settle(&mut a);
    // Without a drag the right button still opens the note's menu.
    let p = center(&a, "note2");
    a.event(json!({"kind":"down","right":true,"x":p.0,"y":p.1,"count":1}));
    assert!(a.context.is_none());
    let q = a.event(json!({"kind":"up","x":p.0+1,"y":p.1}));
    assert!(q["op"].is_null() && a.context.is_some());
    a.event(json!({"kind":"key","key":"escape"}));
    // A double-click deletes the note under it.
    let p = center(&a, "note3");
    assert_eq!(gesture(&mut a, p, 0, 0, 2)["args"]["eventIds"], json!([3]));
}

#[test]
fn notes_split_join_slice_and_stretch() {
    let mut a = roll();
    let first = center(&a, "note1");
    gesture(&mut a, first, 0, 0, 1);
    click(&mut a, "rollSplit");
    check_frame(&mut a, "RollSplit");
    let q = click(&mut a, "context_chop3");
    assert_eq!(q["op"], "batch.apply");
    let steps = rows(&q["args"]["steps"]);
    assert_eq!(steps[0]["method"], "clips.updateMidiEvents");
    let tails = rows(&steps[1]["params"]["events"]);
    assert_eq!(tails.len(), 2);
    assert!((n(&tails[1]["beat"]) - 0.28).abs() < 1e-9);
    // Every piece ends up selected, ready to be joined again.
    let tails = tails.to_vec();
    confirm(&mut a, |e| {
        e[0]["lengthBeats"] = json!(0.14);
        for (i, t) in tails.iter().enumerate() {
            let mut t = t.clone();
            t["id"] = json!(50 + i);
            e.push(t);
        }
    });
    assert_eq!(
        a.notes.selected.iter().copied().collect::<Vec<_>>(),
        [1, 50, 51]
    );
    let q = a.event(json!({"kind":"key","key":"j","ctrl":true,"command":0x1009}));
    let steps = rows(&q["args"]["steps"]);
    assert_eq!(steps[0]["params"]["eventIds"], json!([50, 51]));
    assert!((n(&steps[1]["params"]["events"][0]["lengthBeats"]) - 0.42).abs() < 1e-9);
    confirm(&mut a, |e| {
        e.truncate(15);
        e[0]["lengthBeats"] = json!(0.42);
    });
    // Slice cuts at the grid, or where it was clicked when no line fits.
    a.event(json!({"kind":"key","key":"4"}));
    let x = a.at(0.3) as i32;
    let q = gesture(&mut a, (x, first.1), 0, 0, 1);
    let cut = &q["args"]["steps"][1]["params"]["events"][0];
    assert_eq!(cut["beat"], 0.25);
    settle(&mut a);
    a.event(json!({"kind":"key","key":"1"}));
    a.event(json!({"kind":"key","key":"a","ctrl":true}));
    check_frame(&mut a, "RollStretch");
    // 7.42 beats of notes dragged in to end at 3.75.
    let (x, y) = center(&a, "stretch1");
    let dx = ((3.75 - 7.42) * a.zoom) as i32;
    let q = gesture(&mut a, (x, y), dx, 0, 1);
    let notes = rows(&q["args"]["events"]);
    let last = &notes[14];
    assert!((n(&last["beat"]) + n(&last["lengthBeats"]) - 3.75).abs() < 1e-6);
    assert_eq!(notes[0]["beat"], 0.);
    settle(&mut a);
    // Legato meets the next note, and the last keeps its length.
    let q = click(&mut a, "legatonotes");
    let notes = rows(&q["args"]["events"]);
    assert_eq!(notes.len(), 14);
    assert!(notes.iter().all(|e| e["lengthBeats"] == 0.5));
    settle(&mut a);
    let q = click(&mut a, "halfnotes");
    assert_eq!(q["args"]["events"][2]["beat"], 0.5);
    settle(&mut a);
    // A group pushed past the end stops there instead of being refused.
    let p = center(&a, "note1");
    let q = gesture(&mut a, p, 900, 0, 1);
    let last = &q["args"]["events"][14];
    assert!((n(&last["beat"]) + n(&last["lengthBeats"]) - 8.).abs() < 1e-6);
    settle(&mut a);
    let q = a.event(json!({"kind":"key","key":"left","shift":true}));
    assert!((n(&q["args"]["events"][0]["lengthBeats"]) - 0.17).abs() < 1e-6);
}

#[test]
fn the_wheel_turns_one_velocity_or_the_selection() {
    let mut a = roll();
    let note = |a: &Workspace, i: usize| {
        let notes = rows(&a.clip()["midiEvents"]);
        let e = notes.iter().filter(|e| e["type"] == "note").nth(i).unwrap();
        (id(&e["id"]), a.at(n(&e["beat"])) as i32, id(&e["velocity"]))
    };
    let y = a.h - 60;
    let rest = |a: &mut Workspace| {
        std::thread::sleep(std::time::Duration::from_millis(300));
        a.event(json!({"kind":"tick","transport":a.transport,"meters":a.meters}))
    };
    let turn = |a: &mut Workspace, x: i32, dy: f64, shift: bool| {
        a.event(json!({"kind":"wheel","x":x,"y":y,"dx":0,"dy":dy,"shift":shift}))
    };
    // Near the bar is enough, and nothing is written until the wheel rests.
    let (k, x, v) = note(&a, 1);
    let top = a.top;
    for _ in 0..3 {
        assert!(turn(&mut a, x + 6, 0.234, false)["op"].is_null());
    }
    turn(&mut a, x + 6, -0.234, false);
    let e = find(&a.clip()["midiEvents"], k).clone();
    assert_eq!((a.velocity_of(a.clip, &e), a.top), (v + 2, top));
    let q = rest(&mut a);
    assert_eq!(q["op"], "clips.updateMidiEvents");
    let events = rows(&q["args"]["events"]);
    assert_eq!((events.len(), id(&events[0]["id"])), (1, k));
    assert_eq!(id(&events[0]["velocity"]), v + 2);
    confirm(&mut a, |e| {
        for e in e.iter_mut().filter(|e| id(&e["id"]) == k) {
            e["velocity"] = json!(v + 2);
        }
    });
    assert!(rest(&mut a)["op"].is_null() && a.notes.turn.is_none());
    // Shift is ten steps, small trackpad moves add up, and a selection turns together.
    let (second, _, w) = note(&a, 2);
    a.notes.selected = [k, second].into();
    turn(&mut a, x, -0.234, true);
    for _ in 0..3 {
        turn(&mut a, x, -0.05, false);
    }
    let q = rest(&mut a);
    let events = rows(&q["args"]["events"]);
    assert_eq!(events.len(), 2);
    assert_eq!(id(&events[0]["velocity"]), v + 2 - 11);
    assert_eq!(id(&events[1]["velocity"]), w - 11);
    // Undo during a spin takes the spin back.
    a.notes.turn = None;
    turn(&mut a, x, 0.234, false);
    let q = a.event(json!({"kind":"key","key":"z","ctrl":true}));
    assert!(q["op"].is_null() && a.notes.turn.is_none());
    // Above the lane the wheel still scrolls.
    a.event(json!({"kind":"wheel","x":x,"y":a.grid_top()+40,"dy":0.234,"dx":0}));
    assert!(a.notes.turn.is_none());
}

#[test]
fn a_velocity_sweep_draws_a_ramp() {
    let mut a = roll();
    let y =
        |a: &Workspace, v: f64| a.h - 37 - (v / 127. * (a.expression_height() - 12) as f64) as i32;
    let (from, to) = (a.at(0.) as i32 + 1, a.at(7.) as i32 + 2);
    a.event(json!({"kind":"down","x":from,"y":y(&a,20.),"count":1}));
    a.event(json!({"kind":"drag","x":to,"y":y(&a,120.)}));
    let q = a.event(json!({"kind":"up","x":to,"y":y(&a,120.)}));
    let values: Vec<_> = rows(&q["args"]["events"])
        .iter()
        .map(|e| id(&e["velocity"]))
        .collect();
    assert_eq!(values.len(), 15);
    assert!(values.windows(2).all(|w| w[0] <= w[1]), "{values:?}");
    assert!(
        (values[0] - 20).abs() < 3 && (values[14] - 120).abs() < 3,
        "{values:?}"
    );
}

#[test]
fn the_pointer_shows_what_a_press_would_do() {
    let a = roll();
    let k = a.doc.element_by_id("note1").unwrap();
    let r = a.doc.element_rect(k).unwrap();
    let y = (r.y + 5.) as f64;
    assert_eq!(a.point_shape(r.x as f64 + 2., y), "sides");
    assert_eq!(a.point_shape((r.x + r.w / 2.) as f64, y), "");
    assert_eq!(a.point_shape((r.x + r.w - 2.) as f64, y), "sides");
    assert_eq!(a.point_shape(20., y), "hand");
}

#[test]
fn mixer_slot_presets_and_mods_select_their_own_track_first() {
    for (name, wanted) in [
        ("slotPresets5", "devicePresets.list"),
        ("slotMods5", "mods.list"),
    ] {
        let mut a = ui();
        let mut v = chain_example();
        a.event(v.clone());
        click(&mut a, "page2");
        let pick = a.event(json!({"kind":"act","name":name}));
        assert_eq!(pick["op"], "selection.set", "{name}");
        assert_eq!(pick["args"]["trackId"], 1);
        v["selection"] = json!({"trackId":1});
        v["revision"] = json!(8);
        let list = a.event(v);
        assert_eq!(list["op"], wanted, "{name}");
        assert_eq!(list["args"]["devicePath"]["topLevelDeviceId"], 6);
        assert_eq!(a.device["topLevelDeviceId"], 6);
        assert_eq!(a.track, 1);
    }
}

#[test]
fn a_dialog_button_held_through_a_project_change_still_fires() {
    let mut a = ui();
    click(&mut a, "chatOpen");
    a.event(json!({"kind":"console","ready":true,"busy":true,"history":"Working"}));
    let (x, y) = center(&a, "chatStop");
    a.event(json!({"kind":"down","x":x,"y":y,"count":1}));
    let mut next = example();
    next["revision"] = json!(8);
    a.event(next);
    let stop = a.event(json!({"kind":"up","x":x,"y":y}));
    assert_eq!(stop["op"], "workspace.console");
    assert_eq!(stop["args"]["mode"], "stop");
    assert_ne!(a.status, "Project changed. Gesture cancelled.");
}

#[test]
fn a_chord_draft_survives_agent_edits_and_a_click_beside_the_dialog() {
    let open = |a: &mut Workspace| {
        click(a, "musicOpen");
        let chord =
            json!({"clipId":20,"startBeat":2.,"clipBeat":2.,"lengthBeats":4.,"name":"A3 min"});
        a.event(json!({"kind":"reply","op":"chordTrack.get","value":{"chords":[chord]},"qualities":["maj","min","dim"]}));
        click(a, "musicAdd");
        click(a, "musicRoot");
    };
    let mut a = ui();
    open(&mut a);
    let mut next = example();
    next["revision"] = json!(8);
    next["agentCommits"] = json!(1);
    a.event(next.clone());
    assert!(a.music.open);
    a.event(json!({"kind":"act","name":"musicOutside"}));
    assert!(a.music.open);
    assert_eq!(
        a.music.status,
        "Chord changes are not applied. Apply or Close."
    );
    assert!(click(&mut a, "musicApply")["op"].is_null());
    let apply = click(&mut a, "musicApply");
    assert_eq!(apply["op"], "chordTrack.replaceProgression");
    assert_eq!(apply["args"]["chords"][1]["root"], "C#");
    click(&mut a, "musicClose");
    assert!(!a.music.open);
    // A change that is not an agent's still reloads the dialog.
    open(&mut a);
    next["revision"] = json!(9);
    a.event(next);
    assert!(!a.music.open);
}

#[test]
fn another_project_starts_the_sound_page_empty() {
    let mut a = ui();
    click(&mut a, "page8");
    for i in 0..40 {
        a.event(sound_frame(i));
    }
    assert!(a.visuals.active());
    assert_eq!(a.sound.shown["soundP"], "-1.4");
    let mut next = example();
    next["project"]["path"] = json!("other");
    a.event(next.clone());
    let mut fresh = Workspace::new();
    fresh.event(next);
    fresh.event(json!({"kind":"size","width":1280,"height":760}));
    // Let the frame's own meter fall back so only the Sound page can differ.
    let rest = json!({"kind":"tick","transport":example()["transport"]});
    for a in [&mut a, &mut fresh] {
        click(a, "page8");
        for _ in 0..80 {
            a.event(rest.clone());
        }
    }
    assert!(!a.visuals.active());
    assert_eq!(a.sound.shown["soundP"], "--");
    assert!(a.render().unwrap() == fresh.render().unwrap());
}

#[test]
fn a_silent_sound_page_stops_painting_and_wakes_for_sound() {
    let mut a = ui();
    click(&mut a, "page8");
    for i in 0..40 {
        a.event(sound_frame(i));
    }
    // What the host sends each frame while the device runs and nothing plays.
    let silent = json!({"kind":"tick","transport":{"positionBeats":8.,"playing":false},
        "sound":{"values":vec![-90.;96],"wave":vec![0;512],"dots":vec![0;512],
            "momentary":null,"short":null,"integrated":-16.1,"correlation":0.62},
        "spectra":{"kind":"spectra","tracks":[],"stereo":vec![V::Null;20]}});
    // The histories scroll out first. Clearing the flags stands in for the host taking the frame.
    let mut frames = 0;
    while !a.event(silent.clone()).is_null() {
        (a.dirty, a.visuals.dirty) = (false, false);
        frames += 1;
        assert!(frames < 2500, "still painting silence");
    }
    assert!(frames > 200, "{frames}");
    assert!(a.event(silent).is_null());
    assert_eq!(a.sound.shown["soundM"], "--");
    assert_eq!(a.sound.shown["soundReadout"], "Press Play to see the mix.");
    assert_eq!(a.event(sound_frame(3))["paint"], true);
}

#[test]
fn late_replies_do_not_reopen_closed_dialogs() {
    let mut a = ui();
    let chat = json!({"kind":"console","ready":true,"history":"MAGDA"});
    a.event(chat.clone());
    assert!(!a.console.data.is_object());
    click(&mut a, "chatOpen");
    a.event(chat.clone());
    assert!(a.console.data.is_object());
    a.event(json!({"kind":"key","key":"escape"}));
    a.event(chat);
    assert!(!a.console.data.is_object());

    a.event(json!({"kind":"preferences","mode":"general","values":{"AutoSaveEnabled":true}}));
    let list = json!({"kind":"models","entries":[{"action":"download","name":"Audio encoder","size":"318 MB","location":"D:/Music/Models","source":"Example model bundle"}]});
    a.event(list.clone());
    assert!(!a.models.data.is_object());
    click(&mut a, "modelOpen");
    a.event(list.clone());
    assert!(a.models.data.is_object());
    assert_eq!(click(&mut a, "modelClose")["args"]["mode"], "close");
    a.event(list);
    assert!(!a.models.data.is_object());
}

#[test]
fn a_reloaded_catalogue_drops_the_replacement_waiting_for_confirmation() {
    let mut a = ui();
    let mut data = example();
    data["devices"][0]["instrument"] = json!(true);
    a.event(data);
    click(&mut a, "quickInstrument");
    gallery_fixture(&mut a);
    assert!(!click(&mut a, "add0")["op"].is_string());
    assert!(a.doc.element_by_id("rackConfirm").is_some());
    // A plug-in window closing reloads the list, where entries can have moved.
    assert_eq!(
        a.event(json!({"kind":"pluginClosed"}))["op"],
        "devices.catalog"
    );
    gallery_fixture(&mut a);
    assert!(a.doc.element_by_id("rackConfirm").is_none());
    assert!(a.action("rackConfirm").is_null());
    assert!(!click(&mut a, "add0")["op"].is_string());
    assert_eq!(click(&mut a, "rackConfirm")["op"], "devices.replace");
}

#[test]
fn a_right_click_on_a_knob_makes_its_automation_clip() {
    let right = |a: &mut Workspace, name: &str| {
        let (x, y) = center(a, name);
        a.event(json!({"kind":"down","right":true,"x":x,"y":y,"count":1}))
    };
    let mut a = ui();
    let mut v = chain_example();
    a.event(v.clone());
    click(&mut a, "page2");
    click(&mut a, "device5_mix");
    v["selection"] = json!({"trackId":1});
    v["revision"] = json!(8);
    v["automationShown"] = json!({"lane":-1,"beat":-1.,"count":0});
    a.event(v.clone());
    a.event(controls());
    assert!(right(&mut a, "param0")["op"].is_null());
    check_frame(&mut a, "KnobMenu");
    let device = a.device.clone();
    let q = click(&mut a, "context_knobClip");
    assert_eq!(q["op"], "workspace.automate");
    assert_eq!(q["args"]["kind"], "plugin_param");
    assert_eq!(q["args"]["devicePath"], device);
    assert_eq!(q["args"]["parameterIndex"], 0);
    assert_eq!(q["args"]["lane"], false);
    assert_eq!(a.page, Arrange);
    // The host names the lane it made, and the arrangement opens on it.
    v["revision"] = json!(9);
    v["lanes"] = json!([{"id":70,"type":"clip_based","name":"Threshold","target":{"kind":"plugin_param","devicePath":device,"parameterIndex":0}}]);
    v["automationClips"] = json!([{"id":71,"laneId":70,"name":"Automation 71","startBeat":400.,"lengthBeats":8.,"points":[{"beatPosition":0.,"value":0.4,"curve":"linear"},{"beatPosition":8.,"value":0.4,"curve":"linear"}]}]);
    v["automationShown"] = json!({"lane":70,"beat":400.,"count":1});
    a.event(v.clone());
    check_frame(&mut a, "KnobClip");
    center(&a, "autoclip71");
    // Later snapshots leave the view alone.
    let at = a.start;
    a.start = 0.;
    a.event(v.clone());
    assert!(at > 390. && a.start == 0.);

    // Faders offer the same, and a control with a lane offers to show it.
    click(&mut a, "page2");
    a.event(controls());
    right(&mut a, "pan1");
    assert!(a.doc.element_by_id("context_knobReset").is_none());
    let q = click(&mut a, "context_knobLane");
    assert_eq!(
        q["args"],
        json!({"kind":"track_pan","trackId":1,"lane":true})
    );
    click(&mut a, "page2");
    right(&mut a, "param0");
    assert_eq!(
        click(&mut a, "context_knobReset")["op"],
        "devices.setParameter"
    );
    // Dismissing the menu forgets the knob.
    right(&mut a, "param0");
    a.event(json!({"kind":"key","key":"escape"}));
    assert!(a.context.is_none());
}

#[test]
fn a_placed_note_copies_the_note_clicked_before_it() {
    let mut a = roll();
    confirm(&mut a, |e| {
        e[0]["lengthBeats"] = json!(0.75);
        e[0]["velocity"] = json!(63);
    });
    // Select places with a double-click, whose first click clears the selection.
    let p = center(&a, "note1");
    gesture(&mut a, p, 0, 0, 1);
    let p = spot(&a, 71, 2.);
    assert!(gesture(&mut a, p, 0, 0, 1)["op"].is_null());
    let q = gesture(&mut a, p, 0, 0, 2);
    assert_eq!(q["op"], "clips.addMidiNote");
    assert_eq!(q["args"]["note"], 71);
    assert_eq!(q["args"]["lengthBeats"], 0.75);
    assert_eq!(q["args"]["velocity"], 63);
    settle(&mut a);
    // Draw does it with one click, from whichever note was clicked last.
    a.event(json!({"kind":"key","key":"2"}));
    let p = center(&a, "note2");
    gesture(&mut a, p, 0, 0, 1);
    let p = spot(&a, 72, 3.);
    let q = gesture(&mut a, p, 0, 0, 1);
    assert!((n(&q["args"]["lengthBeats"]) - 0.42).abs() < 1e-9);
    assert_eq!(q["args"]["velocity"], 100);
}
