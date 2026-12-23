// SPDX-License-Identifier: GPL-3.0-or-later
//! Automation curves: the engine's own shapes, readings in the target's units,
//! and one draft that both previews a drag and becomes its edit.
use super::*;
use view::PageMarkup;

/// Points under edit, drawn in place of the stored ones until release.
#[derive(Clone)]
pub(super) struct Draft {
    pub region: bool,
    pub key: i64,
    pub points: Vec<V>,
    /// What the readout beside the pointer says.
    pub note: String,
}

fn shape(p: &V, i: usize) -> f64 {
    n(&p["shape"][i])
}
/// The AutomationCurve.cpp and CurveMath.hpp segment shapes, `t` across the run.
fn segment(p: &V, q: &V, t: f64) -> f64 {
    let (a, z) = (n(&p["value"]), n(&q["value"]));
    let (x0, x3) = (n(&p["beatPosition"]), n(&q["beatPosition"]));
    match s(&p["curve"]) {
        "step" => a,
        "bezier" => {
            let (x1, x2) = (x0 + shape(p, 2), x3 + shape(q, 0));
            let at = |s: f64, v: [f64; 4]| {
                let m = 1. - s;
                m * m * m * v[0] + 3. * m * m * s * v[1] + 3. * m * s * s * v[2] + s * s * s * v[3]
            };
            let mut u = t;
            for _ in 0..12 {
                let off = at(u, [x0, x1, x2, x3]) - (x0 + t * (x3 - x0));
                let m = 1. - u;
                let slope =
                    3. * m * m * (x1 - x0) + 6. * m * u * (x2 - x1) + 3. * u * u * (x3 - x2);
                if off.abs() < 1e-6 * (x3 - x0 + 1.) || slope.abs() < 1e-9 {
                    break;
                }
                u = (u - off / slope).clamp(0., 1.);
            }
            at(u, [a, a + shape(p, 3), z + shape(q, 1), z])
        }
        "hard_corner" => {
            let (at, top) = corner(p, q);
            if t < at {
                a + t / at * (top - a)
            } else {
                top + (t - at) / (1. - at) * (z - top)
            }
        }
        _ => {
            let rise = z - a;
            if rise.abs() < 1e-6 {
                return a;
            }
            let bent = [shape(p, 2), shape(p, 3), shape(q, 0), shape(q, 1)] != [0.; 4];
            let tension = n(&p["tension"]);
            let r = if bent {
                let raw = (0.25 * a + 0.5 * (a + shape(p, 3)) + 0.25 * z - a) / rise;
                if raw <= 0. {
                    1e-4 * (raw * 5.).exp()
                } else if raw >= 1. {
                    1. - 1e-4 * ((1. - raw) * 5.).exp()
                } else {
                    raw.clamp(1e-4, 1. - 1e-4)
                }
            } else if tension.abs() < 0.001 {
                return a + t * rise;
            } else if tension > 0. {
                0.5f64.powf(1. + tension * 2.).max(1e-4)
            } else {
                1. - 0.5f64.powf(1. - tension * 2.).max(1e-4)
            };
            let half = 0.5f64.ln();
            a + rise
                * if r <= 0.5 {
                    t.powf(r.ln() / half)
                } else {
                    1. - (1. - t).powf((1. - r).ln() / half)
                }
        }
    }
}
/// Where a hard corner turns, as a fraction of its run, and its value there.
fn corner(p: &V, q: &V) -> (f64, f64) {
    let run = n(&q["beatPosition"]) - n(&p["beatPosition"]);
    if shape(p, 2) == 0. && shape(p, 3) == 0. || run <= 0. {
        return (0.5, (n(&p["value"]) + n(&q["value"])) / 2.);
    }
    (
        (shape(p, 2) / run).clamp(1e-4, 1. - 1e-4),
        n(&p["value"]) + shape(p, 3),
    )
}
/// The point that opens the run around `beat`.
fn opener(points: &[V], beat: f64) -> Option<usize> {
    let i = points.partition_point(|p| n(&p["beatPosition"]) <= beat);
    (i > 0 && i < points.len()).then(|| i - 1)
}
pub(super) fn value_at(points: &[V], beat: f64) -> f64 {
    let Some(first) = points.first() else {
        return 0.5;
    };
    match opener(points, beat) {
        Some(i) => {
            let (p, q) = (&points[i], &points[i + 1]);
            let at = n(&p["beatPosition"]);
            segment(p, q, (beat - at) / (n(&q["beatPosition"]) - at).max(1e-9))
        }
        None if beat <= n(&first["beatPosition"]) => n(&first["value"]),
        None => n(&points[points.len() - 1]["value"]),
    }
}
/// The curve between two beats as (beat, value), exact at every turn.
fn trace(points: &[V], from: f64, to: f64, fine: f64) -> Vec<(f64, f64)> {
    let mut line = vec![(from, value_at(points, from))];
    let first = points
        .partition_point(|p| n(&p["beatPosition"]) <= from)
        .saturating_sub(1);
    for pair in points[first.min(points.len())..].windows(2) {
        let (p, q) = (&pair[0], &pair[1]);
        let (a, z) = (n(&p["beatPosition"]), n(&q["beatPosition"]));
        if a >= to {
            break;
        }
        if a > from {
            line.push((a, n(&p["value"])));
        }
        let curve = s(&p["curve"]);
        if curve == "step" {
            line.push((z.min(to), n(&p["value"])));
        } else if curve == "hard_corner" {
            let (at, top) = corner(p, q);
            let turn = a + at * (z - a);
            if turn > from && turn < to {
                line.push((turn, top));
            }
        } else if curve == "bezier"
            || p["tension"].is_number()
            || p["shape"].is_array()
            || q["shape"].is_array()
        {
            let (l, r) = (a.max(from), z.min(to));
            let count = ((r - l) / fine).ceil().clamp(1., 2000.) as i32;
            for i in 1..count {
                let beat = l + (r - l) * i as f64 / count as f64;
                line.push((beat, segment(p, q, (beat - a) / (z - a).max(1e-9))));
            }
        }
    }
    if let Some(last) = points.last()
        && (from..to).contains(&n(&last["beatPosition"]))
    {
        line.push((n(&last["beatPosition"]), n(&last["value"])));
    }
    line.push((to, value_at(points, to)));
    line
}

/// A lane position in its target's units, on the ParameterDescriptor scales.
fn real(lane: &V, value: f64) -> f64 {
    let v = value.clamp(0., 1.);
    let (a, z) = (
        n(&lane["minValue"]),
        lane["maxValue"].as_f64().unwrap_or(1.),
    );
    let anchor = n(&lane["scaleAnchor"]);
    let skewed = |place: f64| {
        if anchor > a && anchor < z && place > 0. && place < 1. {
            v.powf(place.ln() / 0.5f64.ln())
        } else {
            v
        }
    };
    match s(&lane["scale"]) {
        "logarithmic" if a > 0. => {
            let range = (z / a).ln();
            a * (skewed((anchor.max(1e-9) / a).ln() / range) * range).exp()
        }
        "exponential" => v.powf(lane["exponent"].as_f64().unwrap_or(1.)) * (z - a) + a,
        "discrete" => (v * (rows(&lane["choices"]).len() as f64 - 1.).max(0.)).round(),
        "boolean" => f64::from(v >= 0.5),
        "fader_db" => {
            let place = lane["unityPosition"].as_f64().unwrap_or(0.75);
            let unity = n(&lane["unityDb"]);
            if v < place {
                a + v / place * (unity - a)
            } else {
                unity + (v - place) / (1. - place) * (z - unity)
            }
        }
        "linear" => a + skewed((anchor - a) / (z - a)) * (z - a),
        _ => a + v * (z - a),
    }
}
/// How far typed numbers sit from the stored ones: percent and pan read in hundredths.
fn typed_scale(lane: &V) -> f64 {
    let whole = lane["maxValue"].as_f64().unwrap_or(1.) == 1.;
    if whole && matches!(s(&lane["unit"]), "" | "%") && !stepped(lane) {
        100.
    } else {
        1.
    }
}
fn stepped(lane: &V) -> bool {
    matches!(s(&lane["scale"]), "discrete" | "boolean")
}
pub(super) fn reading(lane: &V, value: f64) -> String {
    let v = real(lane, value);
    let unit = s(&lane["unit"]);
    if lane["target"]["kind"] == "track_pan" {
        return view::pan(v);
    }
    match s(&lane["scale"]) {
        "boolean" => return if v > 0.5 { "On" } else { "Off" }.into(),
        "discrete" => {
            if let Some(label) = lane["choices"][v as usize].as_str() {
                return label.into();
            }
        }
        _ => {}
    }
    if unit == "dB" {
        return if v <= -59.99 && n(&lane["minValue"]) <= -60. {
            "-inf dB".into()
        } else {
            format!("{v:+.1} dB")
        };
    }
    if unit.eq_ignore_ascii_case("Hz") && v >= 1000. {
        return format!("{:.2} kHz", v / 1000.);
    }
    if typed_scale(lane) == 100. {
        return format!("{:.0} %", v * 100.);
    }
    let places = if v.abs() >= 100. {
        0
    } else if v.abs() >= 10. {
        1
    } else {
        2
    };
    format!("{v:.places$} {unit}").trim_end().into()
}
/// What a typed value means on this lane, or nothing outside its range.
pub(super) fn typed(lane: &V, text: &str) -> Option<f64> {
    let text = text.trim().to_lowercase();
    let end = text
        .find(|c: char| !matches!(c, '0'..='9' | '+' | '-' | '.'))
        .unwrap_or(text.len());
    let kilo = text[end..].trim_start().starts_with('k');
    let want = text[..end].parse::<f64>().ok()? * if kilo { 1000. } else { 1. } / typed_scale(lane);
    let slack = 1e-6 * (real(lane, 1.) - real(lane, 0.)).abs();
    if !(real(lane, 0.) - slack..=real(lane, 1.) + slack).contains(&want) {
        return None;
    }
    // Every scale rises, so halve towards the position that reads `want`.
    let (mut low, mut high) = (0., 1.);
    for _ in 0..48 {
        let mid = (low + high) / 2.;
        if real(lane, mid) < want {
            low = mid;
        } else {
            high = mid;
        }
    }
    Some(if stepped(lane) {
        high
    } else {
        (low + high) / 2.
    })
}
/// The range a value prompt offers, such as "-60 to 6 dB".
pub(super) fn range(lane: &V) -> String {
    let by = typed_scale(lane);
    let unit = if lane["target"]["kind"] == "track_pan" {
        ", left to right"
    } else if by == 100. {
        " %"
    } else {
        s(&lane["unit"])
    };
    let gap = if unit.is_empty() || unit.starts_with([' ', ',']) {
        ""
    } else {
        " "
    };
    format!(
        "{} to {}{gap}{unit}",
        (real(lane, 0.) * by * 100.).round() / 100.,
        (real(lane, 1.) * by * 100.).round() / 100.
    )
}

/// Only the fields an edit may send, with any bend or handles kept.
fn plain(p: &V) -> V {
    let mut out = json!({"beatPosition":p["beatPosition"],"value":p["value"],"curve":p["curve"].as_str().unwrap_or("linear")});
    for key in ["tension", "shape"] {
        if !p[key].is_null() {
            out[key] = p[key].clone();
        }
    }
    out
}
fn index(target: &str) -> Option<usize> {
    target.split('_').nth(1)?.parse().ok()
}
impl Workspace {
    fn curve_source(&self, region: bool, key: i64) -> &V {
        find(
            &self.model[if region { "automationClips" } else { "lanes" }],
            key,
        )
    }
    pub(super) fn curve_points(&self, region: bool, key: i64) -> Vec<V> {
        rows(&self.curve_source(region, key)["points"])
            .iter()
            .map(plain)
            .collect()
    }
    pub(super) fn curve_lane(&self, region: bool, key: i64) -> &V {
        if region {
            find(
                &self.model["lanes"],
                id(&self.curve_source(true, key)["laneId"]),
            )
        } else {
            self.curve_source(false, key)
        }
    }
    /// The public operations carry no bends, so a shaped curve goes to the host whole.
    pub(super) fn write_curve(&self, region: bool, key: i64, mut points: Vec<V>) -> V {
        points.sort_by(|a, b| n(&a["beatPosition"]).total_cmp(&n(&b["beatPosition"])));
        let owner = if region { "clipId" } else { "laneId" };
        let shaped = points
            .iter()
            .any(|p| p["tension"].is_number() || p["shape"].is_array());
        op(
            if shaped {
                "workspace.points"
            } else if region {
                "automation.updateClip"
            } else {
                "automation.setPoints"
            },
            json!({(owner):key,"points":points}),
        )
    }
    /// A point being dragged, or with Alt the run under the pointer being bent.
    pub(super) fn curve_draft(&self, p: &Press, x: f64, y: f64, free: bool) -> Option<Draft> {
        let (what, key) = input::split(&p.target);
        let region = matches!(what, "localpoint" | "autoclip");
        let source = self.curve_source(region, key);
        let start = if region { n(&source["startBeat"]) } else { 0. };
        let mut points = self.curve_points(region, key);
        let lane = self.curve_lane(region, key);
        let note;
        match what {
            "point" | "localpoint" => {
                let at = points.get_mut(index(&p.target)?)?;
                let moved = (x - p.x).abs() > 3.;
                let mut beat = if !moved {
                    start + n(&at["beatPosition"])
                } else if free {
                    self.beat(x)
                } else {
                    self.snap(self.beat(x))
                };
                if region {
                    beat = beat.clamp(start, start + n(&source["lengthBeats"]));
                }
                let value = if (y - p.y).abs() > 3. || p.preview.is_some() {
                    self.point_value(id(&lane["id"]), y)?
                } else {
                    n(&at["value"])
                };
                at["beatPosition"] = json!(beat - start);
                at["value"] = json!(value);
                note = format!(
                    "{}   {}",
                    reading(lane, value),
                    self.position_text(beat, self.bar())
                );
                points.sort_by(|a, b| n(&a["beatPosition"]).total_cmp(&n(&b["beatPosition"])));
            }
            "curve" | "autoclip" if p.alt => {
                let i = opener(&points, self.beat(p.x) - start)?;
                let rise = n(&points[i + 1]["value"]) - n(&points[i]["value"]);
                if rise == 0. {
                    return None;
                }
                let bend =
                    (n(&points[i]["tension"]) + (y - p.y) / 45. * rise.signum()).clamp(-3., 3.);
                points[i]["curve"] = json!("linear");
                points[i]["tension"] = json!(bend);
                // The outgoing and incoming handles would overrule the bend.
                for (at, from) in [(i, 2), (i + 1, 0)] {
                    if points[at]["shape"].is_array() {
                        points[at]["shape"][from] = json!(0.);
                        points[at]["shape"][from + 1] = json!(0.);
                    }
                }
                note = format!("Bend {bend:+.2}");
            }
            _ => return None,
        }
        Some(Draft {
            region,
            key,
            points,
            note,
        })
    }
    /// What an absolute lane or a row of regions is worth at a beat.
    pub(super) fn lane_value(&self, lane: &V, beat: f64) -> Option<f64> {
        if lane["type"] == "absolute" {
            let points = rows(&lane["points"]);
            return (!points.is_empty()).then(|| value_at(points, beat));
        }
        let regions = || {
            rows(&self.model["automationClips"])
                .iter()
                .filter(|c| c["laneId"] == lane["id"])
        };
        let start = |c: &V| n(&c["startBeat"]);
        let end = |c: &V| start(c) + n(&c["lengthBeats"]);
        // Between regions the last value holds.
        let (region, beat) = if let Some(c) = regions().find(|c| beat >= start(c) && beat < end(c))
        {
            (c, beat - start(c))
        } else if let Some(c) = regions()
            .filter(|c| end(c) <= beat)
            .max_by(|a, b| end(a).total_cmp(&end(b)))
        {
            (c, n(&c["lengthBeats"]))
        } else {
            (regions().min_by(|a, b| start(a).total_cmp(&start(b)))?, 0.)
        };
        let cycle = n(&region["loopLengthBeats"]);
        let local = if yes(&region["looping"]) && cycle > 0. {
            let wrapped = beat % cycle;
            if beat > 0. && wrapped < 1e-4 && beat >= n(&region["lengthBeats"]) {
                cycle
            } else {
                wrapped
            }
        } else {
            beat
        };
        Some(value_at(rows(&region["points"]), local))
    }
    /// The line, the tint under it and its points, inside `lo..hi` of the row.
    pub(super) fn draw_curve(
        &self,
        b: &mut PageMarkup,
        t: &V,
        (y, h): (i32, i32),
        region: bool,
        span: &view::Span,
        ink: &str,
    ) {
        let key = id(&t["id"]);
        let draft = self
            .timeline_ui
            .draft
            .as_ref()
            .filter(|d| d.region == region && d.key == key);
        let points = draft.map_or(rows(&t["points"]), |d| d.points.as_slice());
        if points.is_empty() {
            return;
        }
        let start = if region { n(&t["startBeat"]) } else { 0. };
        let end = if region {
            start + n(&t["lengthBeats"])
        } else {
            span.beat(span.hi as f64)
        };
        let (from, to) = (
            span.beat(span.lo as f64).max(start),
            span.beat(span.hi as f64).min(end),
        );
        if to <= from {
            return;
        }
        let cycle = if region && yes(&t["looping"]) && n(&t["loopLengthBeats"]) > 0.05 {
            n(&t["loopLengthBeats"])
        } else {
            f64::INFINITY
        };
        let fine = 3. / span.zoom;
        let mut line = vec![];
        let mut turn = if cycle.is_finite() {
            start + ((from - start) / cycle).floor() * cycle
        } else {
            start
        };
        while turn < to {
            let stop = (turn + cycle).min(to);
            line.extend(
                trace(points, from.max(turn) - turn, stop - turn, fine)
                    .into_iter()
                    .map(|(beat, v)| (beat + turn, v)),
            );
            turn += cycle;
        }
        let (l, r) = (span.at(from).floor(), span.at(to).ceil());
        let row = |v: f64| 6. + (1. - v.clamp(0., 1.)) * (h - 12) as f64;
        let mut path = String::new();
        for (i, (beat, v)) in line.iter().enumerate() {
            path.push_str(if i == 0 { "M" } else { "L" });
            path.push_str(&format!("{:.1} {:.1}", span.at(*beat) - l, row(*v)));
        }
        let top = y + b.offset();
        let (w, floor) = (r - l, h - 2);
        b.html.push_str(&format!(
            "<svg class='nohit' viewBox='0 0 {w} {h}' style='position:absolute;pointer-events:none;left:{l}px;top:{top}px;width:{w}px;height:{h}px'><path d='{path}L{w} {floor}L0 {floor}Z' fill='{ink}' fill-opacity='0.15' stroke='none'/><path d='{path}' fill='none' stroke='{ink}' stroke-width='1.8' stroke-linejoin='round'/></svg>"
        ));
        let mut last = i32::MIN / 2;
        for (i, p) in points.iter().enumerate() {
            let x = span.at(start + n(&p["beatPosition"])).floor() as i32;
            // Points closer than their handles open up with zoom.
            if x < span.lo || x >= span.hi || x - last < 5 && draft.is_none() {
                continue;
            }
            last = x;
            let py = y + row(n(&p["value"])) as i32;
            b.add(
                &format!("{}{key}_{i}", if region { "localpoint" } else { "point" }),
                "dot point",
                (x - 5, py - 5, 11, 11),
                "",
                &format!("border-color:{ink}"),
            );
        }
    }
}

#[cfg(test)]
mod checks {
    use super::*;
    /// Readings from AutomationCurve.cpp and CurveMath.hpp for the same two points.
    #[test]
    fn curves_match_the_engine() {
        let cases = [
            (
                json!({"tension":1.2}),
                json!({}),
                [0.2, 0.224935, 0.463212, 0.9],
            ),
            (
                json!({"tension":-0.7}),
                json!({}),
                [0.2, 0.673426, 0.874872, 0.9],
            ),
            (
                json!({"shape":[0,0,1.0,0.5]}),
                json!({}),
                [0.2, 0.528499, 0.791964, 0.9],
            ),
            (
                json!({"curve":"bezier","shape":[0,0,2.0,0.1]}),
                json!({"shape":[-1.0,-0.4,0,0]}),
                [0.2, 0.313336, 0.572315, 0.9],
            ),
            (
                json!({"curve":"hard_corner","shape":[0,0,3.0,-0.1]}),
                json!({}),
                [0.2, 0.15, 0.1, 0.9],
            ),
            (
                json!({"curve":"hard_corner"}),
                json!({}),
                [0.2, 0.4625, 0.725, 0.9],
            ),
            (json!({"curve":"step"}), json!({}), [0.2, 0.2, 0.2, 0.9]),
        ];
        for (mut a, mut z, want) in cases {
            a["beatPosition"] = json!(2.);
            a["value"] = json!(0.2);
            z["beatPosition"] = json!(6.);
            z["value"] = json!(0.9);
            let points = [a, z];
            for (beat, want) in [2., 3.5, 5., 6.5].into_iter().zip(want) {
                let got = value_at(&points, beat);
                assert!((got - want).abs() < 2e-5, "{points:?} at {beat}: {got}");
            }
        }
    }
    #[test]
    fn readings_follow_the_target_and_typed_values_return_to_them() {
        let fader = json!({"unit":"dB","minValue":-60.,"maxValue":6.,"scale":"fader_db"});
        assert_eq!(reading(&fader, 0.75), "+0.0 dB");
        assert_eq!(reading(&fader, 0.), "-inf dB");
        assert!((typed(&fader, "-3 dB").unwrap() - 0.7125).abs() < 1e-6);
        assert!(typed(&fader, "9").is_none() && typed(&fader, "loud").is_none());
        let filter = json!({"unit":"Hz","minValue":20.,"maxValue":20000.,"scale":"logarithmic"});
        assert_eq!(reading(&filter, 0.5), "632 Hz");
        let place = typed(&filter, "1.2k").unwrap();
        assert_eq!(reading(&filter, place), "1.20 kHz");
        let pan =
            json!({"target":{"kind":"track_pan"},"minValue":-1.,"maxValue":1.,"scale":"linear"});
        assert!((typed(&pan, "-50").unwrap() - 0.25).abs() < 1e-6);
        assert_eq!(range(&pan), "-100 to 100, left to right");
        let mode = json!({"scale":"discrete","choices":["Low","Band","High"],"maxValue":2.});
        assert_eq!(reading(&mode, 0.5), "Band");
    }
}
