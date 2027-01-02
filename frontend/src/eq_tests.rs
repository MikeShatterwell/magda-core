// SPDX-License-Identifier: GPL-3.0-or-later
use super::*;
use crate::shell::{
    Shell,
    checks::{click, drag, save, shell, spot},
};

const CHAIN: usize = crate::board::CHAIN;

fn path() -> V {
    json!({"trackId":0,"section":"fx","steps":[{"type":"device","id":4}]})
}
fn params() -> V {
    let rest = [30., 100., 250., 800., 2000., 5000., 10000., 18000.];
    let mut list = vec![];
    let mut add = |name: String, scale: &str, unit: &str, (lo, hi): (f64, f64), value: f64| {
        let at = if scale == "logarithmic" {
            (value / lo).ln() / (hi / lo).ln()
        } else {
            (value - lo) / (hi - lo)
        };
        let choices = if name.ends_with("Type") {
            json!([
                "HP",
                "LowShelf",
                "Bell",
                "HighShelf",
                "LP",
                "Notch",
                "HP 24",
                "LP 24"
            ])
        } else {
            json!([])
        };
        list.push(json!({"index":list.len(),"name":name,"scale":scale,"unit":unit,"minValue":lo,"maxValue":hi,"currentValue":value,"defaultValue":value,"normalizedValue":at,"choices":choices,"visible":true}));
    };
    for (i, hz) in rest.into_iter().enumerate() {
        let (on, kind, hz, db, q) = match i {
            0 => (1., 6., 34., 0., 0.8),
            2 => (1., 2., 310., -5.5, 1.6),
            5 => (1., 2., 4200., 3.5, 0.9),
            6 => (1., 3., 9500., 4., 1.),
            _ => (0., 2., hz, 0., 1.),
        };
        let band = |field| format!("Band {} {field}", i + 1);
        add(band("Enabled"), "boolean", "", (0., 1.), on);
        add(band("Type"), "discrete", "", (0., 7.), kind);
        add(band("Freq"), "logarithmic", "Hz", (20., 20000.), hz);
        add(band("Gain"), "linear", "dB", (-24., 24.), db);
        add(band("Q"), "logarithmic", "", (0.1, 10.), q);
    }
    add("Output".into(), "linear", "dB", (-24., 12.), 0.);
    V::Array(list)
}
fn song() -> V {
    let mut v = crate::tests::example();
    v["devices"] = json!([{"devicePath":path(),"trackId":0,"name":"EQ","processor":"magda_eq","format":"internal","summary":[],
        "bands":[{"hz":34.,"db":0.,"q":0.8,"shape":"HP 24"},{"hz":310.,"db":-5.5,"q":1.6,"shape":"Bell"},{"hz":4200.,"db":3.5,"q":0.9,"shape":"Bell"},{"hz":9500.,"db":4.,"q":1.,"shape":"HighShelf"}]}]);
    v
}
fn studio(w: i32, h: i32) -> Shell {
    let mut a = shell(w, h);
    a.event(song());
    a.render().unwrap();
    let reply = click(&mut a, Some(CHAIN), "device0_dock");
    assert_eq!(reply["op"], "devices.listParameters", "{reply}");
    a.event(json!({"kind":"reply","op":"devices.listParameters","value":params()}));
    let heard = |lift: f64| -> Vec<f64> {
        (0..COLUMNS)
            .map(|i| {
                let u = i as f64 / COLUMNS as f64;
                -34. - 26. * u * u + 7. * (u * 41.).sin() + lift * (u * 9.).cos() * 4.
            })
            .collect()
    };
    a.event(json!({"kind":"tick","uiPulse":true,"transport":{},"meters":{},"eq":{"device":path(),"before":heard(0.),"after":heard(1.)}}));
    a.render().unwrap();
    a
}
fn dot(a: &mut Shell, band: usize) -> (i32, i32) {
    let (dx, dy) = a.local(Some(CHAIN));
    let w = a.at(Some(CHAIN));
    let area = w.area("eqGraph").unwrap();
    let (x, y) = Workspace::eq_node(area, &w.eq_bands()[band]);
    (x.round() as i32 + dx, y.round() as i32 + dy)
}
fn value(knobs: &V, index: i64) -> Option<f64> {
    rows(&knobs["args"]["knobs"])
        .iter()
        .find(|k| k["parameterIndex"] == index)
        .map(|k| n(&k["value"]))
}

#[test]
fn filters_match_their_settings() {
    let at = |shape, hz, db, q, listen: f64| -> f64 {
        design(shape, hz, db, q)
            .iter()
            .map(|v| v.db(angle(listen)))
            .sum()
    };
    assert!((at(Bell, 1000., 6., 2., 1000.) - 6.).abs() < 1e-6);
    assert!(at(Bell, 1000., 6., 2., 60.).abs() < 0.1);
    assert!((at(LowShelf, 200., -9., 1., 20.) + 9.).abs() < 0.2);
    assert!(at(LowShelf, 200., -9., 1., 8000.).abs() < 0.1);
    assert!((at(HighShelf, 4000., 5., 1., 20000.) - 5.).abs() < 0.2);
    assert!(at(HighShelf, 4000., 5., 1., 100.).abs() < 0.1);
    assert!(at(Notch, 500., 0., 4., 500.) < -60.);
    assert!((at(LowCut, 100., 0., FRAC_1_SQRT_2, 100.) + 3.01).abs() < 0.05);
    assert!((at(LowCut24, 100., 0., FRAC_1_SQRT_2, 100.) + 3.01).abs() < 0.05);
    // Two octaves into the cut, 12 and 24 dB for each.
    assert!((at(LowCut, 400., 0., FRAC_1_SQRT_2, 100.) + 24.).abs() < 0.5);
    assert!((at(HighCut24, 1000., 0., FRAC_1_SQRT_2, 4000.) + 48.).abs() < 1.5);
    assert_eq!(note(440.), "A3");
    assert_eq!(note(261.63), "C3");
}

#[test]
fn a_dot_sets_frequency_and_gain_in_one_step() {
    let mut a = studio(1920, 1080);
    save(&mut a, "EqChain");
    assert_eq!(a.at(Some(CHAIN)).eq_watch(), path());
    let (x, y) = dot(&mut a, 2);
    a.event(json!({"kind":"down","x":x,"y":y,"count":1}));
    let live = a.event(json!({"kind":"drag","x":x+80,"y":y-40}));
    assert_eq!(live["op"], "workspace.gesture", "{live}");
    assert!(value(&live, 12).unwrap() > 310. && value(&live, 13).unwrap() > -5.5);
    assert_eq!(value(&live, 10), None);
    let done = a.event(json!({"kind":"up","x":x+80,"y":y-40}));
    assert_eq!(done["op"], "workspace.knobs");
    assert_eq!(done["args"], live["args"]);
    // The dot stays where it was let go until the host answers.
    let (now, _) = dot(&mut a, 2);
    assert!((now - x - 80).abs() <= 1, "{now} {x}");
    let mut written = params()[12].clone();
    written["currentValue"] = json!(value(&done, 12));
    a.event(json!({"kind":"reply","op":"devices.setParameter","value":written}));
    let (now, _) = dot(&mut a, 2);
    assert!((now - x - 80).abs() <= 1);
}

#[test]
fn a_dot_that_is_off_turns_on_and_back() {
    let mut a = studio(1920, 1080);
    let p = dot(&mut a, 3);
    let done = drag(&mut a, p, (p.0, p.1 - 60), 1);
    assert_eq!(value(&done, 15), Some(1.), "{done}");
    let p = dot(&mut a, 5);
    let off = drag(&mut a, p, p, 2);
    assert_eq!(off["op"], "workspace.knobs");
    assert_eq!(value(&off, 25), Some(0.));
    assert_eq!(rows(&off["args"]["knobs"]).len(), 1);
}

#[test]
fn a_double_click_adds_the_nearest_free_band() {
    let mut a = studio(1920, 1080);
    let (dx, dy) = a.local(Some(CHAIN));
    let (l, t, w, h) = a.at(Some(CHAIN)).area("eqGraph").unwrap();
    let p = (l + dx + w * 70 / 100, t + dy + h * 3 / 4);
    let made = drag(&mut a, p, p, 2);
    // Band 5 rests at 2 kHz.
    assert_eq!(value(&made, 20), Some(1.), "{made}");
    assert_eq!(value(&made, 21), Some(2.));
    assert!((value(&made, 22).unwrap() - 2518.).abs() < 40.);
    assert!((value(&made, 23).unwrap() + 13.).abs() < 0.5);
    let p = (l + dx + 6, t + dy + h / 4);
    let cut = drag(&mut a, p, p, 2);
    assert_eq!(rows(&cut["args"]["knobs"]).len(), 5);
    let kind = rows(&cut["args"]["knobs"]).last().unwrap();
    assert!(s(&kind["expectedName"]).ends_with("Type") && kind["value"] == 0.);
}

#[test]
fn the_wheel_turns_the_width_and_writes_it_once() {
    let mut a = studio(1920, 1080);
    let (x, y) = dot(&mut a, 2);
    let turn = json!({"kind":"wheel","x":x,"y":y,"dx":0.,"dy":0.2});
    let live = a.event(turn.clone());
    assert_eq!(live["op"], "workspace.gesture", "{live}");
    let once = value(&live, 14).unwrap();
    let twice = value(&a.event(turn), 14).unwrap();
    assert!(once > 1.6 && twice > once);
    std::thread::sleep(Duration::from_millis(320));
    let tick = json!({"kind":"tick","uiPulse":true,"transport":{},"meters":{}});
    let done = a.event(tick.clone());
    assert_eq!(done["op"], "workspace.knobs");
    assert_eq!(value(&done, 14), Some(twice));
    assert!(a.event(tick)["op"].is_null());
}

#[test]
fn shapes_come_from_the_strip_and_the_menu() {
    let mut a = studio(1920, 1080);
    let (x, y) = dot(&mut a, 2);
    drag(&mut a, (x, y), (x, y), 1);
    a.render().unwrap();
    let notch = click(&mut a, Some(CHAIN), "eqType3");
    assert_eq!(value(&notch, 11), Some(5.), "{notch}");
    a.event(json!({"kind":"reply","op":"devices.listParameters","value":params()}));
    a.render().unwrap();
    a.event(json!({"kind":"down","x":x,"y":y,"right":true,"count":1}));
    a.event(json!({"kind":"up","x":x,"y":y}));
    a.render().unwrap();
    save(&mut a, "EqMenu");
    let flat = click(&mut a, Some(CHAIN), "context_eqFlat0_menu");
    assert_eq!(value(&flat, 13), Some(0.), "{flat}");
}

#[test]
fn every_size_keeps_the_graph_or_falls_back_to_knobs() {
    for (w, h) in [(1280, 760), (1600, 900), (2560, 1400), (960, 560)] {
        let mut a = shell(w, h);
        a.event(song());
        a.render().unwrap();
        if a.at(Some(CHAIN)).area("device0_dock").is_none() {
            continue;
        }
        let p = spot(&mut a, Some(CHAIN), "device0_dock");
        drag(&mut a, p, p, 1);
        a.event(json!({"kind":"reply","op":"devices.listParameters","value":params()}));
        save(&mut a, &format!("Eq{w}"));
    }
}
#[test]
fn the_eq_button_opens_the_track_eq_or_adds_one() {
    let mut a = studio(1920, 1080);
    assert!(click(&mut a, Some(CHAIN), "dockEq")["op"].is_null());
    let mut bare = song();
    bare["devices"] = json!([]);
    bare["revision"] = json!(n(&bare["revision"]) + 1.);
    a.event(bare);
    a.render().unwrap();
    let add = click(&mut a, Some(CHAIN), "dockEq");
    assert_eq!(add["op"], "devices.add", "{add}");
    assert_eq!(add["args"]["catalogId"], "magda_eq");
}

#[test]
fn the_devices_page_and_the_open_device_show_the_graph() {
    let mut a = Workspace::new();
    a.event(song());
    a.event(json!({"kind":"size","width":1280,"height":760}));
    a.action("page5");
    a.action("device0");
    a.event(json!({"kind":"reply","op":"devices.listParameters","value":params()}));
    crate::tests::check_frame(&mut a, "EqDevices");
    assert!(a.area("eqGraph").is_some() && a.area("param0").is_some());
    a.action("panelOpen");
    a.event(json!({"kind":"reply","op":"devices.listParameters","value":params()}));
    crate::tests::check_frame(&mut a, "EqOpen");
    assert!(a.area("eqGraph").is_some_and(|r| r.3 > 300));
    let at = crate::tests::center(&a, "eqKnobs");
    crate::tests::gesture(&mut a, at, 0, 0, 1);
    assert!(a.area("eqGraph").is_none());
}
