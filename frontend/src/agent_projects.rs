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
fn read_activity(dir: &Path, stamp: i64) -> Vec<V> {
    let Ok(files) = fs::read_dir(dir) else {
        return vec![];
    };
    let mut jobs = vec![];
    for entry in files.flatten() {
        let path = entry.path();
        if path.extension().is_none_or(|ext| ext != "json")
            || !entry.file_type().is_ok_and(|ty| ty.is_file())
        {
            continue;
        }
        let Ok(file) = fs::File::open(path) else {
            continue;
        };
        let Some(modified) = file
            .metadata()
            .ok()
            .and_then(|m| m.modified().ok())
            .and_then(|t| t.duration_since(UNIX_EPOCH).ok())
        else {
            continue;
        };
        let age = stamp - modified.as_secs() as i64;
        if !(-60..86400).contains(&age) {
            continue;
        }
        let Ok(mut v) = serde_json::from_reader::<_, V>(file.take(32768)) else {
            continue;
        };
        if s(&v["name"]).is_empty()
            || s(&v["folder"]).is_empty()
            || !(0..=stamp + 60).contains(&id(&v["started"]))
            || !(0..=stamp + 60).contains(&id(&v["updated"]))
        {
            continue;
        }
        if active(&v) {
            if age > 45 {
                v["phase"] = json!("interrupted");
                v["updated"] = json!(modified.as_secs());
            }
        } else if !matches!(s(&v["phase"]), "complete" | "failed") {
            continue;
        }
        jobs.push(v);
    }
    jobs.sort_by_key(|v| {
        (
            !active(v),
            v["phase"] == "queued",
            std::cmp::Reverse(id(&v["updated"])),
            s(&v["folder"]).to_string(),
        )
    });
    jobs.truncate(jobs.iter().filter(|v| active(v)).count() + 12);
    jobs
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
                loop {
                    let jobs = read_activity(&dir, now());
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
    pub(super) fn projects_button(&self, b: &mut PageMarkup, x: i32, w: i32) {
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
            if count > 0 { "agentFind" } else { "control" },
            (x, 60, w, 28),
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
    pub(super) fn projects_action(&mut self, what: &str, k: i64) {
        match what {
            "agentProjects" => {
                self.projects.open = true;
                self.projects.missing = false;
                self.projects.first = 0;
            }
            "jobsClose" | "jobsOutside" => self.projects.open = false,
            "jobsLocate" => {
                self.projects.open = false;
                self.locate_agent();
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
    }
    pub(super) fn draw_projects(&self, b: &mut PageMarkup) {
        b.controls.clear();
        let w = (self.w - 24).clamp(290, 536);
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
            &if self.projects.missing {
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
                let source = Path::new(s(&v["source"]))
                    .file_name()
                    .and_then(|p| p.to_str())
                    .unwrap_or_default();
                let detail = [s(&v["agent"]), source, &since]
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
            b.text("title", (x + 118, top + 5, w - 222, 25), title);
            b.text("muted", (x + 24, top + 29, w - 130, 20), &detail);
            b.text("muted", (x + 24, top + 52, w - 46, 19), &path);
            if let Some((key, label)) = button {
                b.button(&key, (x + w - 91, top + 13, 66, 25), label, false);
            }
        }
        let foot = y + h - 36;
        if self.last_job() > 0 {
            b.text(
                "muted",
                (x + 17, foot, w - 158, 24),
                &format!("{} - {} of {len}", first + 1, first + shown),
            );
            if first > 0 {
                b.button("jobsPrev", (x + w - 141, foot, 60, 24), "Prev", false);
            }
            if first < self.last_job() {
                b.button("jobsNext", (x + w - 74, foot, 58, 24), "Next", false);
            }
        } else {
            b.text(
                "muted",
                (x + 17, foot, w - 34, 23),
                "Updates automatically. Opening a folder keeps your session in place.",
            );
        }
    }
}

#[cfg(test)]
mod checks {
    use super::*;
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
}
