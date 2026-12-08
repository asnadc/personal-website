#![cfg_attr(target_arch = "wasm32", no_std)]

pub mod color;
pub mod fb;
pub mod input;
pub mod layers;
pub mod math;
pub mod scene;

use core::cell::UnsafeCell;

use fb::Framebuffer;
use input::SimState;
use scene::FrameCtx;

/// Self-contained renderer and simulation engine.
pub struct Engine {
    pub fb: Framebuffer,
    pub sim: SimState,
}

impl Default for Engine {
    fn default() -> Self {
        Self::new()
    }
}

impl Engine {
    pub const fn new() -> Self {
        Self {
            fb: Framebuffer::new(),
            sim: SimState::new(),
        }
    }

    /// All-zero constructor so `static ENGINE` is placed in `.bss` (0 data bytes).
    pub const fn zeroed() -> Self {
        Self {
            fb: Framebuffer::zeroed(),
            sim: SimState::new(),
        }
    }

    pub fn resize(&mut self, vw: i32, vh: i32) -> u32 {
        let (packed, changed) = self.fb.resize(vw, vh);
        if changed {
            self.sim.mark_dirty();
        }
        packed
    }

    pub fn on_ptr(&mut self, kind: i32, id: i32, x: f32, y: f32, vw: f32, vh: f32) {
        self.sim.on_ptr(kind, id, x, y, vw, vh);
    }

    pub fn on_key(&mut self, dir: i32, down: i32) {
        self.sim.on_key(dir, down);
    }

    pub fn tick(&mut self, dt: f32) -> i32 {
        if !self.sim.advance(dt) {
            return 0;
        }
        self.fb.ensure_dims();
        let ctx = FrameCtx::new(
            self.fb.width(),
            self.fb.height(),
            self.sim.elapsed,
            self.sim.journey_t,
            self.sim.steer,
            self.sim.throttle,
        );
        layers::render_journey(&ctx, &mut self.fb);
        1
    }
}

struct EngineCell(UnsafeCell<Engine>);

// SAFETY: WebAssembly Core 1.0 (`wasm32v1-none`) is strictly single-threaded
// with no shared memory or preemptive interrupts; the 5 exported C-ABI entry
// points are invoked sequentially by the browser main thread.
unsafe impl Sync for EngineCell {}

impl EngineCell {
    #[inline]
    fn with<R>(&self, f: impl FnOnce(&mut Engine) -> R) -> R {
        // SAFETY: Single-threaded Wasm execution guarantees exclusive,
        // non-reentrant access across exported entry points.
        let engine = unsafe { &mut *self.0.get() };
        f(engine)
    }
}

static ENGINE: EngineCell = EngineCell(UnsafeCell::new(Engine::zeroed()));

#[unsafe(no_mangle)]
pub extern "C" fn get_fb() -> *mut u32 {
    ENGINE.with(|e| e.fb.as_mut_ptr())
}

#[unsafe(no_mangle)]
pub extern "C" fn resize(vw: i32, vh: i32) -> u32 {
    ENGINE.with(|e| e.resize(vw, vh))
}

#[unsafe(no_mangle)]
pub extern "C" fn on_ptr(kind: i32, id: i32, x: f32, y: f32, vw: f32, vh: f32) {
    ENGINE.with(|e| e.on_ptr(kind, id, x, y, vw, vh));
}

#[unsafe(no_mangle)]
pub extern "C" fn on_key(dir: i32, down: i32) {
    ENGINE.with(|e| e.on_key(dir, down));
}

#[unsafe(no_mangle)]
pub extern "C" fn tick(dt: f32) -> i32 {
    ENGINE.with(|e| e.tick(dt))
}

#[cfg(target_arch = "wasm32")]
#[panic_handler]
fn panic(_info: &core::panic::PanicInfo<'_>) -> ! {
    core::arch::wasm32::unreachable()
}

#[cfg(test)]
mod tests {
    use super::*;

    fn fnv1a_fb(pixels: &[u32]) -> u64 {
        let mut h: u64 = 14_695_981_039_346_656_037;
        for &v in pixels {
            for shift in [0u32, 8, 16, 24] {
                h ^= u64::from((v >> shift) & 0xFF);
                h = h.wrapping_mul(1_099_511_628_211);
            }
        }
        h
    }

    #[test]
    fn full_engine_150_tick_simulation_matches_c99_oracle_bit_exact() {
        let mut engine = Engine::zeroed();
        assert_eq!(engine.resize(1920, 1080), (320 << 16) | 180);

        let mut rendered = 0;
        engine.on_key(1, 1);
        engine.on_key(2, 1);
        for _ in 0..60 {
            rendered += engine.tick(0.016);
        }
        engine.on_key(1, 0);
        engine.on_key(2, 0);

        engine.on_ptr(0, 7, 500.0, 400.0, 1920.0, 1080.0);
        engine.on_ptr(1, 7, 300.0, 520.0, 1920.0, 1080.0);
        for _ in 0..60 {
            rendered += engine.tick(0.016);
        }
        engine.on_ptr(2, 7, 0.0, 0.0, 0.0, 0.0);

        for _ in 0..30 {
            rendered += engine.tick(0.008);
        }

        assert_eq!(rendered, 135);
        assert_eq!(fnv1a_fb(engine.fb.as_slice()), 0xb407_148e_08e4_6f43);
    }

    #[test]
    fn zeroed_engine_defaults_to_base_dims_before_resize() {
        let mut engine = Engine::zeroed();
        assert_eq!(engine.tick(0.05), 1);
        assert_eq!((engine.fb.width(), engine.fb.height()), (320, 180));
        assert_eq!(fnv1a_fb(engine.fb.as_slice()), 0xacd2_8f81_4dff_2194);
    }
}
