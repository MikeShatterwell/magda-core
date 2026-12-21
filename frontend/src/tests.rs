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
        let diagnostics = a.doc.diagnostics();
        assert!(diagnostics.is_empty(), "{:?}", diagnostics.first());
        let mut rgba = a.render().unwrap().to_vec();
        assert_eq!(rgba.len(), 1280 * 760 * 4);
        assert!(rgba.chunks_exact(4).all(|p| p[3] == 255));
        if let Ok(dir) = std::env::var("MAGDA_RUST_SNAPSHOTS") {
            for p in rgba.chunks_exact_mut(4) {
                p.swap(0, 2);
            }
            let file = std::fs::File::create(format!("{dir}/{page:?}.png")).unwrap();
            let mut enc = png::Encoder::new(file, 1280, 760);
            enc.set_color(png::ColorType::Rgba);
            enc.write_header().unwrap().write_image_data(&rgba).unwrap();
        }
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
