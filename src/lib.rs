#![cfg_attr(target_arch = "wasm32", no_std)]

pub mod color;
pub mod fb;
pub mod input;
pub mod layers;
pub mod math;
pub mod scene;

#[cfg(target_arch = "wasm32")]
#[panic_handler]
fn panic(_info: &core::panic::PanicInfo<'_>) -> ! {
    core::arch::wasm32::unreachable()
}
