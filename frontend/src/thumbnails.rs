// SPDX-License-Identifier: GPL-3.0-or-later
//! Only visible editor captures are decoded. The audio, client and UI threads
//! never read the PNG files or wait for queue capacity.
use ruin::image::Image;
use std::{
    collections::HashMap,
    io::Read,
    sync::{
        Arc,
        atomic::{AtomicU64, Ordering},
        mpsc::{self, Receiver, SyncSender},
    },
    thread::{self, JoinHandle},
};

type Picture = Option<Arc<Image>>;
struct Batch {
    generation: u64,
    files: Vec<(usize, String)>,
}
struct Worker {
    requests: Option<SyncSender<Batch>>,
    replies: Receiver<(u64, usize, Picture)>,
    generation: Arc<AtomicU64>,
    thread: Option<JoinHandle<()>>,
}
impl Worker {
    fn new() -> Option<Self> {
        let (tx, rx) = mpsc::sync_channel::<Batch>(1);
        let (out, replies) = mpsc::channel();
        let generation = Arc::new(AtomicU64::new(0));
        let latest = generation.clone();
        let thread = thread::Builder::new()
            .name("MAGDA thumbnails".into())
            .spawn(move || {
                while let Ok(batch) = rx.recv() {
                    for (i, file) in batch.files {
                        if latest.load(Ordering::Relaxed) != batch.generation {
                            break;
                        }
                        let image = read(&file);
                        if out.send((batch.generation, i, image)).is_err() {
                            return;
                        }
                    }
                }
            })
            .ok()?;
        Some(Self {
            requests: Some(tx),
            replies,
            generation,
            thread: Some(thread),
        })
    }
}
impl Drop for Worker {
    fn drop(&mut self) {
        // The host may unload this DLL after destroying the workspace.
        self.generation.fetch_add(1, Ordering::Relaxed);
        self.requests.take();
        if let Some(t) = self.thread.take() {
            let _ = t.join();
        }
    }
}
fn read(path: &str) -> Picture {
    let mut bytes = Vec::new();
    std::fs::File::open(path)
        .ok()?
        .take(4_194_305)
        .read_to_end(&mut bytes)
        .ok()?;
    if bytes.len() > 4_194_304 || !bytes.starts_with(b"\x89PNG\r\n\x1a\n") {
        return None;
    }
    let w = u32::from_be_bytes(bytes.get(16..20)?.try_into().ok()?);
    let h = u32::from_be_bytes(bytes.get(20..24)?.try_into().ok()?);
    if w.saturating_mul(h) > 1_048_576 {
        return None;
    }
    let image = Image::decode(&bytes).ok()?;
    // Some hardware-backed editors saved an empty black/white child window.
    // Sample a small grid so those get the illustrated fallback too.
    if w >= 32 && h >= 32 {
        let rgba = image.rgba(0);
        let visible = rgba
            .chunks_exact(4)
            .step_by((w * h / 1024).max(1) as usize)
            .filter(|p| p[3] > 0 && p[..3].iter().any(|&c| (10..245).contains(&c)))
            .take(12)
            .count();
        if visible < 12 {
            return None;
        }
    }
    Some(Arc::new(image))
}

#[derive(Default)]
pub(super) struct Thumbnails {
    worker: Option<Worker>,
    files: Vec<String>,
    visible: Vec<usize>,
    cache: HashMap<usize, Picture>,
    queued: bool,
}
impl Thumbnails {
    fn cancel(&mut self) {
        if let Some(worker) = &self.worker {
            worker.generation.fetch_add(1, Ordering::Relaxed);
        }
        self.queued = false;
    }
    /// Keep what is decoded while the same files are asked for.
    pub fn follow(&mut self, files: Vec<String>) {
        if self.files != files {
            self.reset(files);
        }
    }
    pub fn reset(&mut self, files: Vec<String>) {
        self.cancel();
        self.visible.clear();
        self.cache.clear();
        self.files = files;
    }
    pub fn update(&mut self, visible: &[usize]) -> bool {
        if self.visible != visible {
            self.cancel();
            self.visible = visible.to_vec();
            if self.cache.len() > 64 {
                self.cache.retain(|i, _| visible.contains(i));
            }
        }
        if visible.is_empty() || self.files.is_empty() {
            return false;
        }
        if self.worker.is_none() {
            self.worker = Worker::new();
        }
        let Some(worker) = &self.worker else {
            return false;
        };
        let generation = worker.generation.load(Ordering::Relaxed);
        let mut changed = false;
        while let Ok((seq, i, image)) = worker.replies.try_recv() {
            if seq == generation {
                changed |= image.is_some();
                self.cache.insert(i, image);
            }
        }
        if !self.queued {
            let files = visible
                .iter()
                .filter(|i| !self.cache.contains_key(i))
                .filter_map(|&i| {
                    let file = self.files.get(i)?;
                    (!file.is_empty()).then(|| (i, file.clone()))
                })
                .collect::<Vec<_>>();
            self.queued = files.is_empty()
                || worker
                    .requests
                    .as_ref()
                    .is_some_and(|q| q.try_send(Batch { generation, files }).is_ok());
        }
        changed
    }
    pub fn has(&self, i: usize) -> bool {
        self.cache.get(&i).is_some_and(Option::is_some)
    }
    pub fn attach(&self, doc: &mut ruin::Document, name: &str) {
        for i in &self.visible {
            if let Some(Some(image)) = self.cache.get(i) {
                doc.set_image(&format!("{name}{i}.png"), image.clone());
            }
        }
    }
}
