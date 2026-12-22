// SPDX-License-Identifier: GPL-3.0-or-later
//! A clip remains one interactive Ruin element. Its visible notes or sample
//! bins share one transparent, in-memory image, below badges and menus.
use crate::view::PageMarkup;
use ruin::image::Image;
use std::{fmt::Write, sync::Arc};

pub(super) const WAVE: [u8; 4] = [24, 41, 59, 158];
struct Bar {
    x: i32,
    y: i32,
    w: i32,
    h: i32,
    ink: [u8; 4],
}

pub(super) struct Preview {
    left: i32,
    width: usize,
    height: usize,
    bars: Vec<Bar>,
}

impl Preview {
    pub fn new(left: i32, right: i32, height: i32) -> Self {
        Self {
            height: height as usize,
            left,
            width: (right - left).max(0) as usize,
            bars: Vec::new(),
        }
    }

    pub fn bar(&mut self, x: i32, y: i32, w: i32, h: i32, ink: [u8; 4]) {
        let l = (x - self.left).max(0) as usize;
        let r = ((x - self.left + w).max(0) as usize).min(self.width);
        if l >= r {
            return;
        }
        self.bars.push(Bar {
            x: l as i32,
            y,
            w: (r - l) as i32,
            h,
            ink,
        });
    }

    pub fn attach(self, page: &mut PageMarkup, top: i32) {
        // At high zoom a handful of simple rectangles cost less than sampling
        // a long, mostly transparent image. Keep isolated notes rounded.
        if self.bars.len() <= 6 || self.width > self.bars.len() * 24 {
            for Bar { x, y, w, h, ink } in self.bars {
                let style = if ink == WAVE {
                    "background:#18293b9e".to_owned()
                } else {
                    format!("background:#102538{:02x};border-radius:1px", ink[3])
                };
                page.add("", "nohit", (self.left + x, top + y, w, h), "", &style);
            }
            return;
        }
        let height = self.height;
        let mut pixels = vec![0; self.width * height * 4];
        for Bar { x, y, w, h, ink } in self.bars {
            for row in y.max(0)..(y + h).min(height as i32) {
                let i = row as usize * self.width + x as usize;
                for pixel in pixels[i * 4..(i + w as usize) * 4].chunks_exact_mut(4) {
                    // Overlapping notes share the same ink. Combine opacity.
                    let alpha = u16::from(pixel[3]) * (255 - u16::from(ink[3]));
                    pixel.copy_from_slice(&ink);
                    pixel[3] += ((alpha + 127) / 255) as u8;
                }
            }
        }
        if let Ok(image) = Image::from_rgba8(self.width as u32, height as u32, pixels) {
            let y = top;
            let index = page.previews.len();
            page.previews.push(Arc::new(image));
            write!(page.html, "<img class='nohit' src='clip{index}.png' style='position:absolute;left:{}px;top:{y}px;width:{}px;height:{height}px'>", self.left,self.width).unwrap();
        }
    }
}
