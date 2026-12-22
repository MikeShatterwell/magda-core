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

// Between pure vertical input packets the playhead and time selection are
// constant down each column. Keep the scrollbars out of the copied area.
pub(super) fn shift_tracks(
    frame: &mut [u8],
    width: i32,
    end: i32,
    bottom: i32,
    delta: i32,
    left_bar: bool,
) -> [(i32, i32, i32, i32); 3] {
    let top = super::view::GRID;
    let stop = bottom - 10;
    let offset = |y: i32| ((y * width + if left_bar { 10 } else { 0 }) * 4) as usize;
    let length = ((end - 10) * 4) as usize;
    for i in 0..stop - top - delta.abs() {
        let y = if delta > 0 { top + i } else { stop - 1 - i };
        let src = offset(y + delta);
        frame.copy_within(src..src + length, offset(y));
    }
    [
        (
            0,
            if delta > 0 { stop - delta } else { top },
            end,
            delta.abs(),
        ),
        (if left_bar { 0 } else { end - 10 }, top, 10, stop - top),
        (0, stop, end, 10),
    ]
}
pub(super) fn shift_time(
    frame: &mut [u8],
    width: i32,
    (x, y, w, h): (i32, i32, i32, i32),
    delta: i32,
) {
    let length = ((w - delta.abs()) * 4) as usize;
    for row in y..y + h {
        let at = |offset: i32| ((row * width + x + offset) * 4) as usize;
        let src = at(delta.max(0));
        frame.copy_within(src..src + length, at((-delta).max(0)));
    }
}
pub(super) fn copy_strip(frame: &mut [u8], width: i32, x: i32, y: i32, w: i32, pixels: &[u8]) {
    let stride = width as usize * 4;
    for (row, src) in pixels.chunks_exact(w as usize * 4).enumerate() {
        let start = (row + y as usize) * stride + x as usize * 4;
        let dst = &mut frame[start..start + src.len()];
        dst.copy_from_slice(src);
        for p in dst.chunks_exact_mut(4) {
            p.swap(0, 2);
        }
    }
}
