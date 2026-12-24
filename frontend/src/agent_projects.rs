// SPDX-License-Identifier: GPL-3.0-or-later
//! File discovery and opening output folders stay off MAGDA's event and audio threads.
use super::*;
use std::{
    fs,
    io::Read,
    path::{Path, PathBuf},
    sync::mpsc::{self, Receiver, SyncSender},
    thread::{self, JoinHandle},
    time::{Duration, SystemTime, UNIX_EPOCH},
};
use view::PageMarkup;

fn now() -> i64 {
    SystemTime::now()
        .duration_since(UNIX_EPOCH)
        .unwrap_or_default()
        .as_secs() as i64
}
fn active(v: &V) -> bool {
    matches!(
        s(&v["phase"]),
        "queued" | "building" | "rendering" | "writing"
    )
}
fn local_file(path: &Path, extensions: &[&str]) -> Option<fs::Metadata> {
    if !path.is_absolute()
        || !extensions.iter().any(|ext| {
            path.extension()
                .is_some_and(|e| e.eq_ignore_ascii_case(ext))
        })
    {
        return None;
    }
    #[cfg(windows)]
    if !matches!(path.components().next(), Some(std::path::Component::Prefix(p))
        if matches!(p.kind(), std::path::Prefix::Disk(_)))
    {
        return None;
    }
    fs::metadata(path)
        .ok()
        .filter(|m| m.is_file() && m.len() > 0)
}

// Older workers recorded only a source and folder. Never substitute a build's
// template for its editable fork, or pick arbitrary audio/stems from a shared folder.
fn artifacts(v: &mut V) {
    let folder = PathBuf::from(s(&v["folder"]));
    let legacy = v.get("project").is_none();
    let mut project = PathBuf::from(s(&v["project"]));
    let mut mixes = vec![PathBuf::from(s(&v["render"]))];
    if legacy && folder.is_absolute() {
        let manifest = folder.join("job.json");
        if manifest.exists() {
            if let Some(job) = fs::File::open(manifest)
                .ok()
                .and_then(|f| serde_json::from_reader::<_, V>(f.take(32768)).ok())
            {
                project = PathBuf::from(s(&job["project"]));
                mixes.push(PathBuf::from(s(&job["wav"])));
            }
        } else if matches!(s(&v["phase"]), "rendering" | "complete") {
            project = PathBuf::from(s(&v["source"]));
            if let Some(stem) = project.file_stem().and_then(|p| p.to_str()) {
                mixes.extend(
                    [
                        format!("{stem}.wav"),
                        format!("{}.wav", stem.replace(' ', "_")),
                        "mix.wav".into(),
                    ]
                    .map(|p| folder.join(p)),
                );
            }
        }
    }
    v["project"] = if local_file(&project, &["mgd"]).is_some() {
        json!(project)
    } else {
        V::Null
    };
    v["render"] = V::Null;
    if v["phase"] == "complete" {
        let interval = id(&v["started"]) - 2..=id(&v["updated"]) + 1;
        for mix in mixes {
            if let Some(time) = local_file(&mix, &["wav", "aiff", "aif", "flac", "ogg", "mp3"])
                .and_then(|m| m.modified().ok())
                .and_then(|t| t.duration_since(UNIX_EPOCH).ok())
                && interval.contains(&(time.as_secs() as i64))
            {
                v["render"] = json!(mix);
                break;
            }
        }
    }
}
// Nothing prunes the folder for certain and it is read every two seconds, so
// a pass opens at most this many of the newest records.
const RECORDS: usize = 256;
/// What each record held when last read. An unchanged file is not opened again.
#[derive(Default)]
struct Scan {
    seen: HashMap<PathBuf, (SystemTime, u64, Option<V>)>,
}
fn seconds(time: std::io::Result<SystemTime>) -> Option<i64> {
    let since = time.ok()?.duration_since(UNIX_EPOCH).ok()?;
    i64::try_from(since.as_secs()).ok()
}
#[cfg(test)]
fn read_activity(dir: &Path, stamp: i64) -> Vec<V> {
    Scan::default().read(dir, stamp)
}
impl Scan {
    fn read(&mut self, dir: &Path, stamp: i64) -> Vec<V> {
        let before = std::mem::take(&mut self.seen);
        let Ok(files) = fs::read_dir(dir) else {
            return vec![];
        };
        // The listing's own times are free. They only rule old records out.
        let mut recent = vec![];
        for entry in files.flatten() {
            let path = entry.path();
            if path.extension().is_none_or(|ext| ext != "json") {
                continue;
            }
            let listed = entry.metadata().ok().filter(fs::Metadata::is_file);
            if let Some(at) = listed.and_then(|m| seconds(m.modified()))
                && (-60..86400).contains(&(stamp - at))
            {
                recent.push((at, path));
            }
        }
        recent.sort_unstable_by(|a, b| b.cmp(a));
        recent.truncate(RECORDS);
        let mut jobs = vec![];
        for (_, path) in recent {
            let Ok(data) = fs::metadata(&path) else {
                continue;
            };
            let (Ok(modified), size) = (data.modified(), data.len()) else {
                continue;
            };
            let record = match before.get(&path) {
                Some((time, length, record)) if (*time, *length) == (modified, size) => {
                    record.clone()
                }
                _ => fs::File::open(&path)
                    .ok()
                    .and_then(|f| serde_json::from_reader::<_, V>(f.take(32768)).ok()),
            };
            self.seen.insert(path, (modified, size, record.clone()));
            if let Some(v) = record
                && let Some(at) = seconds(Ok(modified))
                && let Some(v) = current(v, stamp, at)
            {
                jobs.push(v);
            }
        }
        collapse(jobs)
    }
}
/// A record as it stands at `stamp`, when it is one to show.
fn current(mut v: V, stamp: i64, modified: i64) -> Option<V> {
    let age = stamp - modified;
    if !(-60..86400).contains(&age)
        || s(&v["name"]).is_empty()
        || s(&v["folder"]).is_empty()
        || !(0..=stamp + 60).contains(&id(&v["started"]))
        || !(0..=stamp + 60).contains(&id(&v["updated"]))
    {
        return None;
    }
    if active(&v) {
        if age > 45 {
            v["phase"] = json!("interrupted");
            v["updated"] = json!(modified);
        }
    } else if !matches!(s(&v["phase"]), "complete" | "failed") {
        return None;
    }
    Some(v)
}
fn collapse(mut jobs: Vec<V>) -> Vec<V> {
    jobs.sort_by_key(|v| {
        (
            !active(v),
            v["phase"] == "queued",
            std::cmp::Reverse(id(&v["updated"])),
            s(&v["folder"]).to_string(),
        )
    });
    for v in &mut jobs {
        artifacts(v);
    }
    let mut visible: Vec<V> = vec![];
    for mut job in jobs {
        if job["render"].is_string()
            && visible.iter().any(|v| {
                active(v)
                    && (v["output"] == job["render"]
                        || (v.get("output").is_none()
                            && v["folder"] == job["folder"]
                            && v["project"] == job["project"]))
            })
        {
            job["render"] = V::Null;
        }
        // Keep simultaneous workers distinct. Collapse repeat renders for one
        // project and keep its last finished mix available during the next pass.
        if !active(&job)
            && job["project"].is_string()
            && let Some(row) = visible.iter_mut().find(|v| {
                v["project"] == job["project"]
                    && v["folder"] == job["folder"]
                    && v["agent"] == job["agent"]
            })
        {
            if row["render"].is_null() && job["render"].is_string() {
                row["render"] = job["render"].take();
                row["previous"] = json!(true);
            }
            continue;
        }
        visible.push(job);
    }
    visible.truncate(visible.iter().filter(|v| active(v)).count() + 12);
    visible
}

struct Reader {
    requests: Option<SyncSender<PathBuf>>,
    results: Receiver<Vec<V>>,
    errors: Receiver<()>,
    thread: Option<JoinHandle<()>>,
}
impl Reader {
    fn start(dir: PathBuf) -> Option<Self> {
        let (tx, rx) = mpsc::sync_channel::<PathBuf>(1);
        let (out, results) = mpsc::sync_channel(1);
        let (failed, errors) = mpsc::sync_channel(1);
        let thread = thread::Builder::new()
            .name("MAGDA agent projects".into())
            .spawn(move || {
                let mut scan = Scan::default();
                loop {
                    let jobs = scan.read(&dir, now());
                    if let Err(mpsc::TrySendError::Disconnected(_)) = out.try_send(jobs) {
                        break;
                    }
                    match rx.recv_timeout(Duration::from_secs(2)) {
                        Ok(folder) => {
                            if !reveal(&folder) {
                                let _ = failed.try_send(());
                            }
                        }
                        Err(mpsc::RecvTimeoutError::Disconnected) => break,
                        Err(mpsc::RecvTimeoutError::Timeout) => {}
                    }
                }
            })
            .ok()?;
        Some(Self {
            requests: Some(tx),
            results,
            errors,
            thread: Some(thread),
        })
    }
}
impl Drop for Reader {
    fn drop(&mut self) {
        self.requests.take();
        if let Some(worker) = self.thread.take() {
            let _ = worker.join();
        }
    }
}
fn reveal(folder: &Path) -> bool {
    #[cfg(windows)]
    {
        use std::path::{Component, Prefix};
        if !matches!(folder.components().next(),Some(Component::Prefix(p)) if matches!(p.kind(),Prefix::Disk(_)))
        {
            return false;
        }
    }
    if !folder.is_absolute() || !folder.is_dir() {
        return false;
    }
    #[cfg(windows)]
    let program = PathBuf::from(std::env::var_os("WINDIR").unwrap_or_else(|| "C:/Windows".into()))
        .join("explorer.exe");
    #[cfg(target_os = "macos")]
    let program = "open";
    #[cfg(not(any(windows, target_os = "macos")))]
    let program = "xdg-open";
    std::process::Command::new(program)
        .arg(folder)
        .spawn()
        .is_ok()
}

#[derive(Default)]
pub(super) struct Projects {
    pub open: bool,
    pub jobs: Vec<V>,
    pub first: usize,
    reader: Option<Reader>,
    clock: i64,
    missing: bool,
    error: String,
    playing: String,
    position: i64,
    length: i64,
}
impl Projects {
    pub fn start(&mut self) {
        if let Some(base) = std::env::var_os("LOCALAPPDATA")
            .map(PathBuf::from)
            .or_else(|| std::env::var_os("HOME").map(|p| PathBuf::from(p).join(".local/share")))
        {
            self.reader = Reader::start(base.join("MAGDA/Offline/activity"));
        }
    }
    pub fn refresh(&mut self) -> bool {
        let Some(reader) = &self.reader else {
            return false;
        };
        let error = reader.errors.try_recv().is_ok();
        if error {
            self.missing = true;
        }
        let Ok(data) = reader.results.try_recv() else {
            return error;
        };
        let changed = self.jobs != data;
        let stamp = now();
        let tick = self.open && !data.is_empty() && self.clock / 10 != stamp / 10;
        self.clock = stamp;
        if changed {
            self.jobs = data;
        }
        error || changed || tick
    }
}
fn age(seconds: i64) -> String {
    let seconds = seconds.max(0);
    if seconds < 60 {
        format!("{seconds}s")
    } else if seconds < 3600 {
        format!("{}m", seconds / 60)
    } else {
        format!("{}h {}m", seconds / 3600, seconds % 3600 / 60)
    }
}
fn shorten(text: &str, limit: usize) -> String {
    let len = text.chars().count();
    if len <= limit {
        return text.into();
    }
    format!(
        "...{}",
        text.chars()
            .skip(len - limit.saturating_sub(3))
            .collect::<String>()
    )
}
impl Workspace {
    fn editing_live(&self) -> bool {
        self.activity["mode"] == 0 && !yes(&self.activity["refused"])
    }
    fn job_count(&self) -> usize {
        self.projects.jobs.iter().filter(|v| active(v)).count() + usize::from(self.editing_live())
    }
    pub(super) fn projects_button(&self, b: &mut PageMarkup, area: (i32, i32, i32, i32)) {
        let w = area.2;
        let count = self.job_count();
        let label = if count > 0 && w >= 170 {
            let title = self
                .projects
                .jobs
                .iter()
                .find(|v| active(v))
                .map(|v| s(&v["name"]))
                .unwrap_or_else(|| s(&self.model["project"]["name"]));
            format!(
                "Agents  {count}   /   {}",
                shorten(title, ((w - 99) / 8) as usize)
            )
        } else if count > 0 {
            format!("Agents  {count}")
        } else {
            "Agents".into()
        };
        b.add(
            "agentProjects",
            if count > 0 { "agentFind" } else { "tab" },
            area,
            &label,
            "",
        );
    }
    fn capacity(&self) -> usize {
        ((self.h - 212) / 87).max(1) as usize
    }
    fn last_job(&self) -> usize {
        (self.projects.jobs.len() + usize::from(self.activity.is_object()))
            .saturating_sub(self.capacity())
    }
    pub(super) fn project_scroll(&mut self, by: i32) {
        self.projects.first = self
            .projects
            .first
            .min(self.last_job())
            .saturating_add_signed(by as isize)
            .min(self.last_job());
        self.rebuild = true;
    }
    pub(super) fn project_status(&mut self, data: &V) {
        let p = &mut self.projects;
        let path = s(&data["agentPreview"]);
        let position = id(&data["agentPosition"]);
        let length = id(&data["agentLength"]);
        if p.playing != path || p.position != position || p.length != length {
            p.playing = path.into();
            p.position = position;
            p.length = length;
            self.rebuild |= p.open;
        }
    }
    pub(super) fn project_error(&mut self, error: &str) {
        self.projects.error = error.into();
        self.projects.playing.clear();
        self.rebuild = true;
    }
    pub(super) fn projects_action(&mut self, what: &str, k: i64) -> V {
        self.rebuild = true;
        self.projects.error.clear();
        match what {
            "agentProjects" => {
                self.projects.open = true;
                self.projects.missing = false;
                self.projects.first = 0;
            }
            "jobsClose" | "jobsOutside" | "jobsLocate" | "jobsStop" => {
                if what != "jobsStop" {
                    self.projects.open = false;
                }
                if what == "jobsLocate" {
                    self.locate_agent();
                }
                // A click can reach the host before its first preview tick.
                self.projects.playing.clear();
                return op("workspace.agentProject", json!({"mode":"stop"}));
            }
            "jobsListen" | "jobsOpen" => {
                self.projects.missing = false;
                if let Some(job) = self.projects.jobs.get(k as usize) {
                    let listen = what == "jobsListen";
                    let path = s(&job[if listen { "render" } else { "project" }]);
                    if !path.is_empty() {
                        if listen && path == self.projects.playing {
                            return self.projects_action("jobsStop", -1);
                        }
                        if listen {
                            self.projects.playing = path.into();
                            self.projects.length = -1;
                        }
                        return op(
                            "workspace.agentProject",
                            json!({"mode":if listen {"play"} else {"open"},"path":path}),
                        );
                    }
                }
            }
            "jobsPrev" => self.project_scroll(-1),
            "jobsNext" => self.project_scroll(1),
            "jobsFolder" => {
                if let Some(v) = self.projects.jobs.get(k as usize)
                    && let Some(tx) = self
                        .projects
                        .reader
                        .as_ref()
                        .and_then(|r| r.requests.as_ref())
                {
                    self.projects.missing = tx.try_send(PathBuf::from(s(&v["folder"]))).is_err();
                }
            }
            _ => {}
        }
        V::Null
    }
    pub(super) fn draw_projects(&self, b: &mut PageMarkup) {
        b.controls.clear();
        let w = (self.w - 24).clamp(290, 648);
        let x = self.w - w - 12;
        let live = usize::from(self.activity.is_object());
        let len = self.projects.jobs.len() + live;
        let first = self.projects.first.min(self.last_job());
        let shown = self.capacity().min(len);
        let h = 111 + 87 * shown.max(1) as i32;
        let y = (self.h - h - 8).clamp(4, 97);
        b.add(
            "jobsOutside",
            "",
            (0, 0, self.w, self.h),
            "",
            "background:#04091366",
        );
        b.add(
            "jobsPanel",
            "sheet",
            (x, y, w, h),
            "",
            "background:#111c2b;border:1px solid #485673",
        );
        b.text("sheetTitle", (x + 18, y + 9, w - 110, 26), "Agent projects");
        b.button("jobsClose", (x + w - 79, y + 14, 63, 26), "Close", false);
        let count = self.job_count();
        let queued = self
            .projects
            .jobs
            .iter()
            .filter(|v| v["phase"] == "queued")
            .count();
        b.text(
            "muted",
            (x + 18, y + 36, w - 30, 21),
            &if !self.projects.error.is_empty() {
                self.projects.error.clone()
            } else if self.projects.missing {
                "Could not open the folder. Temporary files may have been removed.".to_string()
            } else {
                format!(
                    "{} active    /    {queued} queued    /    Recent jobs from the last 24h",
                    count - queued
                )
            },
        );
        if len == 0 {
            b.text(
                "title",
                (x + 20, y + 76, w - 40, 26),
                "No agent projects yet",
            );
            b.text(
                "muted",
                (x + 20, y + 104, w - 40, 24),
                "Live edits and offline MAGDA jobs will appear here.",
            );
        }
        for j in 0..shown {
            let idx = first + j;
            let top = y + 65 + 87 * j as i32;
            let (title, stage, detail, path, button, ink) = if idx < live {
                let t = find(&self.model["tracks"], id(&self.activity["track"]));
                let detail = [
                    s(&self.activity["client"]),
                    s(&self.activity["operation"]),
                    s(&t["name"]),
                ]
                .into_iter()
                .filter(|v| !v.is_empty())
                .collect::<Vec<_>>()
                .join("  /  ");
                let stage = if self.editing_live() {
                    "LIVE EDIT"
                } else if self.activity["mode"] == 1 {
                    "PAUSED"
                } else if self.activity["mode"] == 2 {
                    "STOPPED"
                } else {
                    "PROTECTED"
                };
                let name = s(&self.model["project"]["name"]);
                (
                    if name.is_empty() { "Untitled" } else { name },
                    stage,
                    if detail.is_empty() {
                        s(&self.activity["activity"]).into()
                    } else {
                        detail
                    },
                    "Your open session".into(),
                    self.agent_destination()
                        .map(|_| ("jobsLocate".to_string(), "Locate")),
                    "#c4a4ff",
                )
            } else {
                let i = idx - live;
                let v = &self.projects.jobs[i];
                let (stage, ink) = match s(&v["phase"]) {
                    "queued" => ("QUEUED", "#f2c077"),
                    "building" => ("BUILDING", "#94baff"),
                    "writing" => ("WRITING", "#bf9af8"),
                    "rendering" => ("RENDERING", "#6de2cb"),
                    "failed" => ("FAILED", "#ff8e9f"),
                    "interrupted" => ("INTERRUPTED", "#ffbe85"),
                    _ => ("COMPLETE", "#93a6bd"),
                };
                let since = if active(v) {
                    format!("{} elapsed", age(self.projects.clock - id(&v["started"])))
                } else {
                    format!("{} ago", age(self.projects.clock - id(&v["updated"])))
                };
                let source = Path::new(s(if v["project"].is_string() {
                    &v["project"]
                } else {
                    &v["source"]
                }))
                .file_name()
                .and_then(|p| p.to_str())
                .unwrap_or_default();
                let previous = if yes(&v["previous"]) {
                    "Previous mix available"
                } else {
                    ""
                };
                let detail = [s(&v["agent"]), previous, source, &since]
                    .into_iter()
                    .filter(|v| !v.is_empty())
                    .collect::<Vec<_>>()
                    .join("  /  ");
                (
                    s(&v["name"]),
                    stage,
                    detail,
                    shorten(s(&v["folder"]), ((w - 44) / 7) as usize),
                    Some((format!("jobsFolder{i}"), "Folder")),
                    ink,
                )
            };
            b.add("","nohit",(x+12,top,w-24,80),"",&format!("background:linear-gradient(105deg,{ink}16,#192535);border-left:3px solid {ink};border-radius:5px"));
            b.add(
                "",
                "nohit",
                (x + 24, top + 7, 93, 21),
                stage,
                &format!("color:{ink};font-size:10px;font-weight:750;letter-spacing:0.5px"),
            );
            let narrow = w < 495;
            let mut right = x + w - 23;
            let by = top + if narrow { 49 } else { 9 };
            if let Some((key, label)) = button {
                b.button(&key, (right - 66, by, 66, 25), label, false);
                right -= 72;
            }
            if idx >= live {
                let i = idx - live;
                let job = &self.projects.jobs[i];
                if job["project"].is_string() {
                    b.button(
                        &format!("jobsOpen{i}"),
                        (right - 62, by, 62, 25),
                        "Open",
                        false,
                    );
                    right -= 68;
                }
                if let Some(path) = job["render"].as_str() {
                    let playing = self.projects.playing == path;
                    b.button(
                        &format!("jobsListen{i}"),
                        (right - 74, by, 74, 25),
                        if playing { "Stop" } else { "Listen" },
                        true,
                    );
                    right -= 80;
                }
            }
            let title_end = if narrow { x + w - 20 } else { right };
            b.text("title", (x + 118, top + 6, title_end - x - 120, 25), title);
            b.text(
                "muted",
                (x + 24, top + if narrow { 27 } else { 33 }, w - 46, 20),
                &detail,
            );
            if !narrow {
                b.text("muted", (x + 24, top + 53, w - 46, 19), &path);
            }
        }
        let foot = y + h - 36;
        if !self.projects.playing.is_empty() {
            let p = &self.projects;
            let time = |v: i64| format!("{}:{:02}", v / 60, v % 60);
            let elapsed = if p.length < 0 {
                "Loading".into()
            } else {
                format!("{} / {}", time(p.position), time(p.length))
            };
            let file = Path::new(&p.playing)
                .file_name()
                .and_then(|v| v.to_str())
                .unwrap_or_default();
            b.button("jobsStop", (x + 16, foot, 58, 24), "Stop", true);
            b.text(
                "muted",
                (
                    x + 84,
                    foot,
                    w - if self.last_job() > 0 { 232 } else { 100 },
                    24,
                ),
                &format!("{elapsed}    {file}"),
            );
        } else if self.last_job() > 0 {
            b.text(
                "muted",
                (x + 17, foot, w - 158, 24),
                &format!("{} - {} of {len}", first + 1, first + shown),
            );
        } else {
            b.text(
                "muted",
                (x + 17, foot, w - 34, 23),
                "Listen previews the latest finished mix. Open shows the project in Arrange.",
            );
        }
        if self.last_job() > 0 {
            if first > 0 {
                b.button("jobsPrev", (x + w - 141, foot, 60, 24), "Prev", false);
            }
            if first < self.last_job() {
                b.button("jobsNext", (x + w - 74, foot, 58, 24), "Next", false);
            }
        }
    }
}

#[cfg(test)]
mod checks {
    use super::*;
    #[test]
    fn projects_use_finished_mixes_and_never_fall_back_to_the_template() {
        let root =
            std::env::temp_dir().join(format!("magda-mixes-{}-{}", std::process::id(), now()));
        let records = root.join("activity");
        fs::create_dir_all(&records).unwrap();
        let project = root.join("Paper Moon.mgd");
        let mix = root.join("Paper_Moon.wav");
        let stem = root.join("Paper_Moon-track-1.wav");
        for path in [&project, &mix, &stem] {
            fs::write(path, b"data").unwrap();
        }
        let stamp = now();
        let record = json!({"name":"Moon","source":project,"folder":root,"started":stamp-5,"updated":stamp,"phase":"complete"});
        let write = |name: &str, v: &V| fs::write(records.join(name), v.to_string()).unwrap();
        write("first.json", &record);
        let jobs = read_activity(&records, stamp);
        assert_eq!(jobs[0]["project"], json!(project));
        assert_eq!(jobs[0]["render"], json!(mix));

        let mut next = record.clone();
        next["project"] = json!(project);
        next["output"] = json!(root.join("final.wav"));
        next["phase"] = json!("rendering");
        write("next.json", &next);
        let jobs = read_activity(&records, stamp);
        assert_eq!(jobs.len(), 1);
        assert_eq!(jobs[0]["render"], json!(mix));
        assert!(yes(&jobs[0]["previous"]));
        next["output"] = json!(mix);
        write("next.json", &next);
        assert!(read_activity(&records, stamp)[0]["render"].is_null());

        fs::remove_file(records.join("next.json")).unwrap();
        fs::remove_file(&mix).unwrap();
        assert!(read_activity(&records, stamp)[0]["render"].is_null());
        let mut building = record.clone();
        building["project"] = V::Null;
        building["phase"] = json!("building");
        write("first.json", &building);
        assert!(read_activity(&records, stamp)[0]["project"].is_null());
        let fork = root.join("fork.mgd");
        fs::write(&fork, b"fork").unwrap();
        fs::write(root.join("job.json"), json!({"project":fork}).to_string()).unwrap();
        write("first.json", &record);
        assert_eq!(read_activity(&records, stamp)[0]["project"], json!(fork));
        fs::remove_dir_all(root).unwrap();
    }
    #[test]
    fn only_live_jobs_count_and_stale_heartbeats_expire() {
        let root =
            std::env::temp_dir().join(format!("magda-activity-{}-{}", std::process::id(), now()));
        fs::create_dir(&root).unwrap();
        let stamp = now();
        for (i, phase) in ["complete", "queued", "rendering", "failed", "unknown"]
            .into_iter()
            .enumerate()
        {
            let entry = json!({"phase":phase,"started":stamp-120,"updated":stamp,"name":"Studio","agent":"Composer","folder":"D:/Mix"});
            fs::write(root.join(format!("{i}.json")), entry.to_string()).unwrap();
        }
        fs::write(root.join("pending.json"), "{").unwrap();
        let jobs = read_activity(&root, stamp);
        assert_eq!(jobs.len(), 4);
        assert_eq!(jobs[0]["phase"], "rendering");
        assert_eq!(jobs[1]["phase"], "queued");
        let expired = read_activity(&root, stamp + 60);
        assert!(!expired.iter().any(active));
        assert_eq!(
            expired
                .iter()
                .filter(|v| v["phase"] == "interrupted")
                .count(),
            2
        );
        assert!(read_activity(&root, stamp + 86500).is_empty());
        fs::remove_dir_all(root).unwrap();
    }
    #[test]
    fn unchanged_records_are_not_read_again_and_a_crowded_folder_is_capped() {
        let root =
            std::env::temp_dir().join(format!("magda-scan-{}-{}", std::process::id(), now()));
        fs::create_dir(&root).unwrap();
        let stamp = now();
        let record = |name: &str| {
            json!({"phase":"complete","started":stamp-120,"updated":stamp,"name":name,"agent":"Composer","folder":"D:/Mix"}).to_string()
        };
        let touch = |path: &Path, time: SystemTime| {
            let file = fs::File::options().write(true).open(path).unwrap();
            file.set_modified(time).unwrap();
        };
        let path = root.join("first.json");
        fs::write(&path, record("One")).unwrap();
        let mut scan = Scan::default();
        assert_eq!(scan.read(&root, stamp)[0]["name"], "One");

        // Same time and size, so the record comes from memory and not the file.
        let time = fs::metadata(&path).unwrap().modified().unwrap();
        fs::write(&path, record("Two")).unwrap();
        touch(&path, time);
        assert_eq!(scan.read(&root, stamp)[0]["name"], "One");
        assert_eq!(read_activity(&root, stamp)[0]["name"], "Two");
        touch(&path, time + Duration::from_secs(30));
        assert_eq!(scan.read(&root, stamp)[0]["name"], "Two");

        // A record past its day is neither opened nor remembered.
        let old = root.join("old.json");
        fs::write(&old, record("Old")).unwrap();
        touch(&old, time - Duration::from_secs(2 * 86400));
        assert_eq!(scan.read(&root, stamp).len(), 1);
        assert!(!scan.seen.contains_key(&old));

        for i in 0..RECORDS + 4 {
            fs::write(root.join(format!("{i}.json")), record("More")).unwrap();
        }
        scan.read(&root, stamp);
        assert_eq!(scan.seen.len(), RECORDS);
        assert!(scan.seen.contains_key(&path));
        fs::remove_file(&path).unwrap();
        scan.read(&root, stamp);
        assert!(!scan.seen.contains_key(&path));
        fs::remove_dir_all(root).unwrap();
    }
}
