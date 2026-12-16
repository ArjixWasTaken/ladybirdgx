/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! The shader of a GX mod, which every page that the compositor presents to its client is drawn through.
//!
//! A shader is a Skia runtime effect in SkSL, as Opera GX runs them. It reads the page as the child shader `iChunk`,
//! and may read these uniforms, in device pixels: `iChunkSize`, the size of the viewport; `iChunkOffset`, how far the
//! page is scrolled; `iContentSize`, the size of the document; `iMouse`, where the pointer is on the page; `iFrame`, the
//! counter of its animation; `iTick`, the seconds since it was set; `iDate`, the local date and time; and, as newer GX
//! shaders read, `iVisibleRect`, where the page shows of `iChunk`, and `iRootViewColor`, the colour behind it.

use ak::time::MonotonicTime;

/// How a shader animates: its frame counter runs from 0 to `steps` over `duration` seconds, then again.
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct PageShaderAnimation {
    pub duration: f64,
    pub steps: f64,
}

impl PageShaderAnimation {
    /// The animation, where it animates at all.
    pub fn new(duration: f64, steps: f64) -> Option<Self> {
        (duration.is_finite() && duration > 0.0 && steps.is_finite() && steps > 0.0).then_some(Self { duration, steps })
    }
}

/// The shader that pages are drawn through, as the raster host compiled it.
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct PageShader {
    /// What the raster host knows the compiled shader by.
    pub handle: u64,
    pub animation: Option<PageShaderAnimation>,
    /// Whether the shader reads the time, as iTick or iDate, which then draws it differently each frame.
    pub reads_time: bool,
    /// When the shader was set, which its animation starts at.
    pub started_at: MonotonicTime,
}

impl PageShader {
    /// Whether the shader draws differently from one frame to the next, which a page that changes nothing then needs.
    pub fn is_animated(&self) -> bool {
        self.animation.is_some() || self.reads_time
    }

    /// Seconds since the shader was set, which iTick counts.
    pub fn tick_at(&self, now: MonotonicTime) -> f32 {
        (now.to_seconds_f64() - self.started_at.to_seconds_f64()).max(0.0) as f32
    }

    /// The counter of its animation, as of the time: it counts up to the steps of the animation over its duration, and
    /// starts again from 0. A shader that does not animate stays at 0.
    pub fn frame_at(&self, now: MonotonicTime) -> f32 {
        let Some(animation) = self.animation else {
            return 0.0;
        };
        let elapsed = (now.to_seconds_f64() - self.started_at.to_seconds_f64()).max(0.0);
        let phase = (elapsed % animation.duration) / animation.duration;
        (phase * animation.steps) as f32
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn shader(animation: Option<PageShaderAnimation>) -> PageShader {
        PageShader {
            handle: 1,
            animation,
            reads_time: false,
            started_at: MonotonicTime::from_nanoseconds(1_000_000_000),
        }
    }

    #[test]
    fn the_frame_counter_counts_the_steps_over_the_duration_and_starts_again() {
        let shader = shader(PageShaderAnimation::new(60.0, 3600.0));
        assert!(shader.is_animated());
        assert_eq!(shader.frame_at(MonotonicTime::from_nanoseconds(1_000_000_000)), 0.0);
        assert_eq!(shader.frame_at(MonotonicTime::from_nanoseconds(2_000_000_000)), 60.0);
        assert_eq!(shader.frame_at(MonotonicTime::from_nanoseconds(31_000_000_000)), 1800.0);
        assert_eq!(shader.frame_at(MonotonicTime::from_nanoseconds(62_000_000_000)), 60.0);
        // NB: A time before the shader was set is its start.
        assert_eq!(shader.frame_at(MonotonicTime::from_nanoseconds(0)), 0.0);
    }

    #[test]
    fn a_shader_without_an_animation_stays_still() {
        assert_eq!(PageShaderAnimation::new(0.0, 10.0), None);
        assert_eq!(PageShaderAnimation::new(10.0, f64::NAN), None);
        let mut shader = shader(None);
        assert!(!shader.is_animated());
        assert_eq!(shader.tick_at(MonotonicTime::from_nanoseconds(3_500_000_000)), 2.5);
        shader.reads_time = true;
        assert!(shader.is_animated());
        assert_eq!(shader.frame_at(MonotonicTime::from_nanoseconds(5_000_000_000)), 0.0);
    }
}
