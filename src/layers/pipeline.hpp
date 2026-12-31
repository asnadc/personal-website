#pragma once

// Composable 11-layer Painter's Algorithm rendering pipeline.

#include "../fb.hpp"
#include "../scene.hpp"
#include "entities.hpp"
#include "sky.hpp"
#include "terrain.hpp"
#include "urban.hpp"

namespace pw::layers {

// Render all 11 procedural layers back-to-front.
inline void render_journey(const FrameCtx& c, Framebuffer& fb) noexcept {
    draw_sky(c, fb);
    draw_stars(c, fb);
    draw_aurora(c, fb);
    draw_sunset_sun(c, fb);
    draw_clouds(c, fb);
    draw_mountains(c, fb);
    draw_birds(c, fb);
    draw_ground(c, fb);
    draw_urban_blocks(c, fb);
    draw_snow(c, fb);
    draw_vehicle(c, fb);
}

} // namespace pw::layers
