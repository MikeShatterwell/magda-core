// SPDX-License-Identifier: GPL-3.0-or-later
//! What a track plays, and the header button that opens it.
use super::*;
use view::PageMarkup;

#[derive(Clone, Copy, PartialEq, Debug)]
pub(super) enum Source {
    Instrument(usize),
    Pads(usize),
    Sample(i64),
    Effect(usize),
    Effects(usize),
    Empty,
}

impl Workspace {
    /// The instrument, then the audio clip nearest the playhead, then effects.
    /// `None` for rows that hold no sound of their own.
    pub(super) fn track_source(&self, track: i64) -> Option<Source> {
        let row = find(&self.model["tracks"], track);
        let kind = s(&row["type"]);
        if matches!(kind, "chord" | "separator") {
            return None;
        }
        // An extra output shares the instrument of the track it came from.
        if let Some(parent) = row["sourceTrack"].as_i64()
            && let Some(source) = self.instrument_of(parent)
        {
            return Some(source);
        }
        if let Some(source) = self.instrument_of(track) {
            return Some(source);
        }
        let now = n(&self.transport["positionBeats"]);
        let away = |c: &V| {
            let start = n(&c["startBeat"]);
            (start - now)
                .max(now - start - n(&c["lengthBeats"]))
                .max(0.)
        };
        let samples = || {
            let clips = &self.model["clips"];
            let own = self.samples_on.get(&track).into_iter().flatten();
            own.map(|i| &clips[*i])
                .filter(|c| c["type"] == "audio" && c["view"] != "session")
        };
        if let Some(clip) = samples()
            .find(|c| id(&c["id"]) == self.clip)
            .or_else(|| samples().min_by(|a, b| away(a).total_cmp(&away(b))))
        {
            return Some(Source::Sample(id(&clip["id"])));
        }
        let effects = self.track_devices(track);
        Some(match effects.as_slice() {
            [] => Source::Empty,
            [(i, _)] => Source::Effect(*i),
            many => Source::Effects(many.len()),
        })
    }
    /// Which clips are samples, by track. Every header asks for its own on every rebuild.
    pub(super) fn index_samples(&mut self) {
        self.samples_on.clear();
        for (i, c) in rows(&self.model["clips"]).iter().enumerate() {
            if c["type"] == "audio" {
                self.samples_on.entry(id(&c["trackId"])).or_default().push(i);
            }
        }
    }
    fn instrument_of(&self, track: i64) -> Option<Source> {
        let devices = self.track_devices(track);
        let mut found = devices.iter().filter(|(_, d)| yes(&d["instrument"]));
        let first = found.clone().next()?;
        // In a layered rack, prefer a layer that is switched on.
        let (i, d) = found.find(|(_, d)| !yes(&d["bypassed"])).unwrap_or(first);
        Some(if self.is_grid(d) {
            Source::Pads(*i)
        } else {
            Source::Instrument(*i)
        })
    }
    pub(super) fn open_source(&mut self, track: i64) -> V {
        match self.track_source(track) {
            Some(Source::Instrument(i) | Source::Effect(i)) => self.action(&format!("open{i}")),
            // A kit part opens on its own pad.
            Some(Source::Pads(i)) => self.action(&if self.lane_pad(track).is_some() {
                format!("kitLane{track}")
            } else {
                format!("slotPads{i}")
            }),
            Some(Source::Sample(clip)) => {
                self.group.clear();
                self.notes.reset();
                self.status.clear();
                self.clip = clip;
                self.track = track;
                self.wave.clip = Some(clip);
                input::select(None, Some(clip))
            }
            Some(Source::Effects(_)) => self.action(&format!("chain{track}")),
            Some(Source::Empty) => {
                let midi = matches!(s(&find(&self.model["tracks"], track)["type"]), "" | "audio");
                let next = if midi { "quickInstrument" } else { "browse" };
                if track == self.track {
                    self.action(next)
                } else {
                    self.choose_track(track, slots::Then::Action(next.into()))
                }
            }
            None => V::Null,
        }
    }
    fn source_name(&self, source: Source) -> String {
        match source {
            Source::Instrument(i) | Source::Pads(i) | Source::Effect(i) => {
                s(&self.model["devices"][i]["name"]).into()
            }
            Source::Sample(clip) => s(&find(&self.model["clips"], clip)["name"]).into(),
            Source::Effects(count) => format!("{count} effects"),
            Source::Empty => "Add".into(),
        }
    }
    pub(super) fn source_label(&self, track: i64) -> String {
        let owner = s(&find(&self.model["tracks"], track)["name"]);
        let Some(source) = self.track_source(track) else {
            return owner.into();
        };
        let name = self.source_name(source);
        match source {
            Source::Sample(_) => format!("{owner} / Open sample {name}"),
            Source::Effects(_) => format!("{owner} / Show {name}"),
            Source::Empty => format!("{owner} / Add an instrument or effect"),
            _ => format!("{owner} / Open {name}"),
        }
    }
    /// Draws the button against `right` and returns the width it took.
    pub(super) fn source_button(
        &self,
        b: &mut PageMarkup,
        track: i64,
        (right, y): (i32, i32),
        named: bool,
    ) -> i32 {
        let Some(source) = self.track_source(track) else {
            return 0;
        };
        let w = if named { 116 } else { 28 };
        let x = right - w;
        b.add(
            &format!("source{track}"),
            "control sourceKey",
            (x, y, w, 21),
            &if named {
                self.source_name(source)
            } else {
                String::new()
            },
            if named {
                "padding-left:28px;padding-right:6px;justify-content:flex-start"
            } else {
                ""
            },
        );
        if !named {
            b.controls
                .push((format!("source{track}"), self.source_label(track)));
        }
        let ink = match source {
            Source::Instrument(i) | Source::Pads(i) | Source::Effect(i) => {
                chain::ink(&self.model["devices"][i])
            }
            Source::Sample(_) => "#8fc7ff".into(),
            _ => "#afbed2".into(),
        };
        let marks: &[Bounds] = match source {
            // Piano keys
            Source::Instrument(_) => &[(0, 0, 3, 11), (4, 0, 3, 7), (8, 0, 3, 11), (12, 0, 3, 7)],
            // Pads
            Source::Pads(_) => &[(1, 0, 5, 5), (8, 0, 5, 5), (1, 7, 5, 5), (8, 7, 5, 5)],
            // Waveform
            Source::Sample(_) => &[
                (0, 4, 2, 3),
                (3, 1, 2, 9),
                (6, 3, 2, 5),
                (9, 0, 2, 11),
                (12, 4, 2, 3),
            ],
            // Sliders
            Source::Effect(_) | Source::Effects(_) => {
                &[(0, 2, 14, 1), (3, 0, 3, 5), (0, 9, 14, 1), (9, 7, 3, 5)]
            }
            Source::Empty => &[(6, 1, 2, 10), (2, 5, 10, 2)],
        };
        for (l, t, w, h) in marks {
            b.add(
                "",
                "nohit",
                (x + 7 + l, y + 5 + t, *w, *h),
                "",
                &format!("background:{ink}"),
            );
        }
        w
    }
}
type Bounds = (i32, i32, i32, i32);
