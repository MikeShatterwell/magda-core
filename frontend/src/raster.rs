// SPDX-License-Identifier: GPL-3.0-or-later
//! A bounded raster pool shared by all windows in this DLL. No global Rayon
//! pool: the last workspace must join every worker before FreeLibrary.
use rayon_core::{ThreadPool, ThreadPoolBuilder};
use ruin::jobs::{Jobs, Pool};
use std::sync::{Arc, Mutex, Weak};
use std::thread::{self, JoinHandle};

#[derive(Default)]
struct Workers {
    pool: Option<ThreadPool>,
    handles: Vec<JoinHandle<()>>,
}

impl Drop for Workers {
    fn drop(&mut self) {
        drop(self.pool.take());
        for handle in self.handles.drain(..) {
            let _ = handle.join();
        }
    }
}

struct Raster(Arc<Workers>);

impl Jobs for Raster {
    fn threads(&self) -> usize {
        self.0.handles.len()
    }

    fn run(&self, count: usize, task: &(dyn Fn(usize) + Sync)) {
        if count <= 1 {
            (0..count).for_each(task);
            return;
        }
        self.0.pool.as_ref().unwrap().scope(|scope| {
            for i in 1..count {
                scope.spawn(move |_| task(i));
            }
            task(0);
        });
    }
}

fn shared() -> Pool {
    static SHARED: Mutex<Weak<Workers>> = Mutex::new(Weak::new());
    let mut slot = SHARED.lock().unwrap_or_else(|e| e.into_inner());
    if let Some(existing) = slot.upgrade() {
        return Pool::new(Raster(existing));
    }
    let threads = thread::available_parallelism().map_or(1, |n| (n.get() / 2).clamp(1, 4));
    if threads == 1 {
        return Pool::serial();
    }
    let mut workers = Workers::default();
    let pool = ThreadPoolBuilder::new()
        .num_threads(threads)
        .spawn_handler(|thread| {
            workers.handles.push(
                thread::Builder::new()
                    .name(format!("MAGDA paint {}", thread.index()))
                    .spawn(move || thread.run())?,
            );
            Ok(())
        })
        .build();
    let Ok(pool) = pool else {
        return Pool::serial();
    };
    workers.pool = Some(pool);
    let workers = Arc::new(workers);
    *slot = Arc::downgrade(&workers);
    Pool::new(Raster(workers))
}

pub(super) fn renderer() -> ruin::paint::cpu::Renderer {
    let mut renderer = ruin::paint::cpu::Renderer::new();
    renderer.set_jobs(shared());
    renderer
}

// Moving the cursor, changing digits or resizing meters can replace draw
// commands at identical indices. Repaint just those spans and leave the
// rest of the retained frame intact. A shift in any index needs a full draw.
pub(super) fn damage(mut damage: ruin::Damage) -> ruin::Damage {
    if let ruin::Damage::Splice(edit) = &mut damage
        && edit.cut() == edit.added()
    {
        let added = edit.added().to_vec();
        edit.change(&added);
        return ruin::Damage::Paint(edit.changed().to_vec());
    }
    damage
}
