// SPDX-License-Identifier: GPL-3.0-or-later
//! Where something dragged from the browser or Explorer lands, and the edit it makes there.
use super::*;
use view::{GRID, TRACK};

type Bounds = (i32, i32, i32, i32);
#[derive(Clone, Debug, PartialEq)]
pub(super) enum Cargo {
    /// A Monolith riff this many beats long. Its own window writes it.
    Riff(f64),
    Files(Vec<String>),
    Folders(Vec<String>),
    Device {
        id: String,
        name: String,
        instrument: bool,
    },
}
#[derive(Clone, Debug, PartialEq)]
pub(super) struct Land {
    pub tint: Bounds,
    /// What letting go does, shown beside the pointer.
    pub note: String,
    /// Null where it cannot land.
    pub action: V,
}
pub(super) fn stem(path: &str) -> &str {
    let name = path.rsplit(['/', '\\']).next().unwrap_or(path);
    name.rfind('.')
        .filter(|i| *i > 0)
        .map_or(name, |i| &name[..i])
}
fn step(method: &str, params: V) -> V {
    json!({"method":method,"params":params})
}
fn from(step: usize, field: &str) -> V {
    json!({"$ref":format!("{step}.{field}")})
}
/// Several edits that undo together. Later ones can name what earlier ones made.
pub(super) fn steps(name: &str, list: Vec<V>) -> V {
    op("workspace.steps", json!({"name":name,"steps":list}))
}
fn pick(track: V, clip: V) -> V {
    let clips = if clip.is_null() {
        json!([])
    } else {
        json!([clip])
    };
    let track = if clip.is_null() { track } else { V::Null };
    step(
        "selection.set",
        json!({"trackId":track,"clipId":clip,"clipIds":clips,"automationLaneId":null,"automationClipId":null,"noteClipId":null,"noteIndices":[]}),
    )
}
/// Tracks that hold clips and instruments of their own.
fn holds_clips(track: &V) -> bool {
    matches!(track["type"].as_str(), None | Some("audio" | "multi_out"))
}

impl Workspace {
    /// Take what the press holds, when it is something that can be dropped.
    pub(super) fn lift(&mut self) -> Option<Cargo> {
        if let Some(cargo) = self.browser_cargo() {
            self.press = None;
            self.nav.drag = None;
            self.rebuild = true;
            return Some(cargo);
        }
        self.riff_lift().map(Cargo::Riff)
    }
    /// How a loop would be fitted to the song, when its name and length agree on a tempo.
    pub(super) fn fitted(&self, path: &str) -> Option<(f64, f64)> {
        let known = self.sounds.get(&json!(path));
        finder::loop_beats(stem(path), known["seconds"].as_f64()?).filter(|_| self.browser.fits())
    }
    /// The beats a file covers once placed. Unknown lengths are drawn as one bar.
    pub(super) fn file_beats(&self, path: &str) -> f64 {
        if let Some((_, beats)) = self.fitted(path) {
            return beats;
        }
        let tempo = self.model["project"]["tempo"].as_f64().unwrap_or(120.);
        self.sounds.get(&json!(path))["seconds"]
            .as_f64()
            .map_or(self.bar(), |v| v * tempo / 60.)
    }
    /// Load a file as a clip, fitted to the song when it is a loop. Answers the clip's reference.
    fn put_clip(&self, list: &mut Vec<V>, path: &str, placement: V) -> V {
        let clip = from(list.len(), "id");
        list.push(step(
            "clips.loadSample",
            json!({"samplePath":path,"placement":placement}),
        ));
        if let Some((bpm, beats)) = self.fitted(path) {
            list.push(step(
                "clips.updateAudio",
                json!({"clipId":clip,"playback":"beat","sourceBpm":bpm}),
            ));
            if placement["view"] != "session" {
                list.push(step(
                    "clips.resize",
                    json!({"clipId":clip,"edge":"end","lengthBeats":beats}),
                ));
            }
        }
        clip
    }
    /// A new track for each file, all starting together.
    fn put_tracks(&self, list: &mut Vec<V>, files: &[String], beat: f64) -> V {
        let mut clip = V::Null;
        for path in files {
            let track = from(list.len(), "id");
            let name: String = stem(path).chars().take(48).collect();
            list.push(step("tracks.create", json!({"type":"audio","name":name})));
            let placement = json!({"view":"arrangement","trackId":track,"startBeat":beat});
            clip = self.put_clip(list, path, placement);
        }
        clip
    }
    pub(super) fn on_new_tracks(&self, files: &[String], beat: f64) -> V {
        let mut list = vec![];
        let clip = self.put_tracks(&mut list, files, beat);
        list.push(pick(V::Null, clip));
        steps("Add Sample Tracks", list)
    }
    /// The first file as a clip on this track, any others on new ones.
    pub(super) fn on_lane(&self, track: i64, files: &[String], beat: f64) -> V {
        let Some((first, rest)) = files.split_first() else {
            return V::Null;
        };
        let mut list = vec![];
        let clip = self.put_clip(&mut list, first, input::place(track, beat));
        self.put_tracks(&mut list, rest, beat);
        list.push(pick(V::Null, clip));
        steps("Add Sample", list)
    }
    /// Pads with nothing on them, the first page before later ones.
    fn free_pads(&self, grid: &V) -> Vec<i64> {
        let full: Vec<i64> = rows(&self.model["pads"])
            .iter()
            .filter(|p| p["gridPath"] == *grid && yes(&p["populated"]))
            .map(|p| id(&p["index"]))
            .collect();
        (0..64).filter(|k| !full.contains(k)).collect()
    }
    /// The Drum Grid on a track, or the one a kit part belongs to.
    pub(super) fn grid_of(&self, track: i64) -> Option<V> {
        match self.track_source(track)? {
            source::Source::Pads(i) => Some(self.model["devices"][i]["devicePath"].clone()),
            _ => None,
        }
    }
    pub(super) fn on_pads(&self, grid: &V, files: &[String], at: Option<i64>) -> V {
        if let ([file], Some(pad)) = (files, at) {
            return op(
                "workspace.pad",
                json!({"gridPath":grid,"padIndex":pad,"path":file}),
            );
        }
        let pads = self.free_pads(grid);
        let list = files.iter().zip(pads).map(|(path, pad)| {
            step(
                "pads.setSample",
                json!({"gridPath":grid,"padIndex":pad,"samplePath":path}),
            )
        });
        steps("Add Drum Sounds", list.collect())
    }
    /// A Drum Grid on a new track, a sound on each pad and an empty clip to write in.
    pub(super) fn on_new_kit(&self, files: &[String]) -> V {
        let track = from(0, "id");
        let grid = from(1, "devicePath");
        let mut list = vec![
            step("tracks.create", json!({"type":"audio","name":"Drums"})),
            step(
                "devices.add",
                json!({"trackId":track,"catalogId":"drumgrid"}),
            ),
        ];
        for (pad, path) in files.iter().take(64).enumerate() {
            list.push(step(
                "pads.setSample",
                json!({"gridPath":grid,"padIndex":pad,"samplePath":path}),
            ));
        }
        let clip = from(list.len(), "id");
        let bar = self.bar();
        let beat = (n(&self.transport["positionBeats"]) / bar).floor() * bar;
        list.push(step(
            "clips.createMidi",
            json!({"lengthBeats":bar,"placement":{"view":"arrangement","trackId":track,"startBeat":beat}}),
        ));
        list.push(pick(V::Null, clip));
        steps("New Drum Track", list)
    }
    pub(super) fn on_new_sampler(&self, file: &str) -> V {
        let name: String = stem(file).chars().take(48).collect();
        let track = from(0, "id");
        steps(
            "New Sampler Track",
            vec![
                step("tracks.create", json!({"type":"audio","name":name})),
                step(
                    "devices.addSampler",
                    json!({"trackId":track,"samplePath":file}),
                ),
                pick(track, V::Null),
            ],
        )
    }
    pub(super) fn on_new_device(&self, catalog: &str, name: &str) -> V {
        let track = from(0, "id");
        steps(
            "Add Device Track",
            vec![
                step("tracks.create", json!({"type":"audio","name":name})),
                step("devices.add", json!({"trackId":track,"catalogId":catalog})),
                pick(track, V::Null),
            ],
        )
    }
    /// What a track does with something that is not a clip: play it, or process through it.
    pub(super) fn onto_track(&self, track: i64, cargo: &Cargo) -> (String, V) {
        let row = find(&self.model["tracks"], track);
        let owner = s(&row["name"]);
        if row.is_null() {
            return ("Choose a track first.".into(), V::Null);
        }
        let playing = match self.track_source(track) {
            Some(source::Source::Instrument(i)) => Some((i, false)),
            Some(source::Source::Pads(i)) => Some((i, true)),
            _ => None,
        };
        match cargo {
            Cargo::Files(files) => match playing {
                Some((i, true)) => {
                    let grid = &self.model["devices"][i]["devicePath"];
                    let Some(pad) = self.free_pads(grid).first().copied() else {
                        return (format!("Every pad on {owner} is taken"), V::Null);
                    };
                    let what = match files.len() {
                        1 => format!("Pad {}", pad + 1),
                        count => format!("{count} pads"),
                    };
                    let at = (files.len() == 1).then_some(pad);
                    (format!("{what} on {owner}"), self.on_pads(grid, files, at))
                }
                Some((i, false)) => {
                    let d = &self.model["devices"][i];
                    if yes(&d["sampler"]) && !d["monolith"].is_object() {
                        return (
                            format!("Swap the sound of {}", s(&d["name"])),
                            op(
                                "workspace.zones",
                                json!({"devicePath":d["devicePath"],"index":0,"mode":"replace","path":files[0]}),
                            ),
                        );
                    }
                    let name = s(&d["name"]);
                    (
                        format!("{owner} plays {name}. Drop on its lane for a clip"),
                        V::Null,
                    )
                }
                None if holds_clips(row) => (
                    format!("Play it from the keyboard on {owner}"),
                    op(
                        "devices.addSampler",
                        json!({"trackId":track,"samplePath":files[0]}),
                    ),
                ),
                None => (format!("{owner} cannot play a sample"), V::Null),
            },
            Cargo::Device {
                id: catalog,
                name,
                instrument,
            } => {
                if !instrument {
                    return (
                        format!("{name} on {owner}"),
                        op("devices.add", json!({"trackId":track,"catalogId":catalog})),
                    );
                }
                if !holds_clips(row) {
                    return (format!("{owner} cannot hold an instrument"), V::Null);
                }
                match playing {
                    Some((i, _)) => {
                        let d = &self.model["devices"][i];
                        (
                            format!("Replace {} with {name}", s(&d["name"])),
                            op(
                                "devices.replace",
                                json!({"devicePath":d["devicePath"],"catalogId":catalog}),
                            ),
                        )
                    }
                    None => (
                        format!("{name} on {owner}"),
                        op("devices.add", json!({"trackId":track,"catalogId":catalog})),
                    ),
                }
            }
            Cargo::Folders(_) => (
                "Drop folders on the Browser to keep them there".into(),
                V::Null,
            ),
            Cargo::Riff(_) => (String::new(), V::Null),
        }
    }
    fn onto_new(&self, cargo: &Cargo, beat: f64) -> (String, V) {
        match cargo {
            Cargo::Files(files) => (
                match files.len() {
                    1 => format!("New track at {}", self.position_text(beat, self.bar())),
                    count => format!("{count} new tracks"),
                },
                self.on_new_tracks(files, beat),
            ),
            Cargo::Device { id, name, .. } => (
                format!("New track with {name}"),
                self.on_new_device(id, name),
            ),
            _ => self.onto_track(self.track, cargo),
        }
    }
    /// Where cargo let go at this point would land. `None` is nowhere in particular.
    pub(super) fn cargo_land(&self, x: f64, y: f64, cargo: &Cargo) -> Option<Land> {
        if self.editing.is_some() || self.context.is_some() || self.dialog() {
            return None;
        }
        let (px, py) = (x as i32, y as i32);
        let body = (0, 96, self.w, (self.h - 127).max(1));
        let land = |tint, (note, action)| Some(Land { tint, note, action });
        match self.page {
            Arrange if !self.docks.manager => {
                let (left, end, floor) = (self.left(), self.end(), self.bottom());
                if px < 0 || px >= end || py < GRID || py >= floor {
                    return None;
                }
                let beat = self.snap(self.beat(x.max(f64::from(left))));
                let layout = self.row_layout();
                let Some(row) = layout.at(y) else {
                    let top = layout.list.last().map_or(GRID, |r| r.y + r.h).max(GRID);
                    let tall = TRACK.min(floor - top).max(4);
                    return land((0, top, end, tall), self.onto_new(cargo, beat));
                };
                let track = &self.model["tracks"][row.track?];
                let key = id(&track["id"]);
                let top = row.y.max(GRID);
                let tall = (row.y + row.h).min(floor) - top;
                if let Cargo::Files(files) = cargo
                    && px >= left
                {
                    if row.lane.is_some() {
                        return None;
                    }
                    if !holds_clips(track) {
                        let note = format!(
                            "{} holds no clips. Drop below for a new track",
                            s(&track["name"])
                        );
                        return land((left, top, end - left, tall), (note, V::Null));
                    }
                    let from = (self.at(beat) as i32).clamp(left, end - 2);
                    let wide = (self.file_beats(files.first()?) * self.zoom) as i32;
                    let mut note = self.position_text(beat, self.bar());
                    if let Some((bpm, _)) = self.fitted(&files[0]) {
                        let tempo = n(&self.model["project"]["tempo"]);
                        if (bpm - tempo).abs() > 0.01 {
                            note += &format!("   /   {bpm} to {tempo} BPM");
                        }
                    }
                    return land(
                        (from, top, wide.clamp(2, end - from), tall),
                        (note, self.on_lane(key, files, beat)),
                    );
                }
                land((0, top, left.min(end), tall), self.onto_track(key, cargo))
            }
            Mix => {
                let x = px - 11;
                let end = self.w - self.mixer_side() - self.master_width();
                let count = rows(&self.model["tracks"]).len() as i32;
                let strip = self.scroll + x.max(0) / 138;
                if px >= end {
                    return land(
                        (end, 96, self.w - end, body.3),
                        self.onto_track(self.track, cargo),
                    );
                }
                if strip >= count {
                    let at = (11 + (count - self.scroll) * 138, 132, 132, self.h - 166);
                    return land(at, self.onto_new(cargo, self.playhead_bar()));
                }
                let key = id(&self.model["tracks"][strip as usize]["id"]);
                let at = (11 + (strip - self.scroll) * 138, 132, 132, self.h - 166);
                land(at, self.onto_track(key, cargo))
            }
            Session => {
                let name = self.target(x, y);
                let ("slot", track) = input::split(&name) else {
                    return None;
                };
                let index = name.split('_').nth(1)?.parse::<i64>().ok()?;
                let scene = rows(&self.model["session"]["scenes"])
                    .iter()
                    .find(|v| v["sceneIndex"] == index)?;
                let Cargo::Files(files) = cargo else {
                    return land(self.area(&name)?, self.onto_track(track, cargo));
                };
                let mut list = vec![];
                let place = json!({"view":"session","trackId":track,"sceneId":scene["id"],"occupiedPolicy":"fail"});
                self.put_clip(&mut list, files.first()?, place);
                land(
                    self.area(&name)?,
                    (
                        "Clip in this slot".into(),
                        steps("Add Session Sample", list),
                    ),
                )
            }
            Devices if self.kit_shown() => {
                if let (Cargo::Files(files), ("kitPad", pad)) =
                    (cargo, input::split(&self.target(x, y)))
                {
                    let grid = self.kit_grid();
                    let at = (files.len() == 1).then_some(pad);
                    return land(
                        self.area(&format!("kitPad{pad}"))?,
                        (format!("Pad {}", pad + 1), self.on_pads(grid, files, at)),
                    );
                }
                land(body, self.onto_track(self.track, cargo))
            }
            Devices if self.rack.panel.map.open || self.flow.full => None,
            Steps => self.beat_land(x, y, cargo),
            Browser => match cargo {
                Cargo::Folders(paths) => land(
                    body,
                    (
                        "Keep in My folders".into(),
                        json!({"kind":"places","add":paths}),
                    ),
                ),
                _ => None,
            },
            Arrange | Devices | Notes => land(body, self.onto_track(self.track, cargo)),
            _ => None,
        }
    }
    pub(super) fn playhead_bar(&self) -> f64 {
        let bar = self.bar();
        (n(&self.transport["positionBeats"]) / bar).floor() * bar
    }
}
