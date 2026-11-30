#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "moto_nav_ui.h"

namespace moto::ui {

struct FollowView {
    float scale = 1.0F;
    float ahead = 0.0F;  // Vertical rider offset as a fraction of screen height.
};

inline FollowView follow_view(const moto_ui_state_t& state) {
    if (state.map_projection.pixels_per_meter <= 0 || state.route_point_count < 2)
        return {};
    const float speed = state.moving_fix ? state.speed_kph : 0.0F;
    const float cruise = std::clamp((speed - 20.0F) / 70.0F, 0.0F, 1.0F);
    const float turn_distance = std::max(100.0F, speed * (12.0F / 3.6F));
    const bool approaching_turn = state.maneuver != MOTO_MANEUVER_STRAIGHT &&
                                  state.distance_to_maneuver_m > 0;
    const float approach = approaching_turn ? std::clamp(
        (turn_distance * 2 - state.distance_to_maneuver_m) / turn_distance,
        0.0F, 1.0F) : 0.0F;
    const bool congested = state.traffic == MOTO_TRAFFIC_CONGESTED ||
                           state.traffic == MOTO_TRAFFIC_SEVERE;
    float scale = 1.0F - 0.42F * cruise;
    if (congested) scale = std::max(scale, 1.10F);
    return {scale + (1.45F - scale) * approach,
            (0.06F * cruise + 0.025F * approach) * (speed > 0)};
}

// Convert an offset from the rider in the final viewport back to GCJ-02.
// map_cos/map_sin already include the total view scale and manual rotation.
inline bool browse_point(const moto_ui_map_projection_t& projection,
                         float dx, float dy, float map_cos, float map_sin,
                         std::int32_t& latitude_e6, std::int32_t& longitude_e6) {
    const float norm = map_cos * map_cos + map_sin * map_sin;
    if (projection.pixels_per_meter <= 0 || projection.cos_latitude <= 0.01F || norm < 0.01F)
        return false;
    const float meters = 1.0F / (norm * projection.pixels_per_meter);
    const float right = (dx * map_cos + dy * map_sin) * meters;
    const float forward = (dx * map_sin - dy * map_cos) * meters;
    const float east = right * projection.cos_heading + forward * projection.sin_heading;
    const float north = forward * projection.cos_heading - right * projection.sin_heading;
    constexpr float meters_per_microdegree = 0.111195F;
    latitude_e6 = projection.latitude_e6 + std::lround(north / meters_per_microdegree);
    auto longitude = static_cast<std::int64_t>(projection.longitude_e6) +
                     std::lround(east / (meters_per_microdegree * projection.cos_latitude));
    if (longitude > 180000000) longitude -= 360000000;
    if (longitude < -180000000) longitude += 360000000;
    longitude_e6 = static_cast<std::int32_t>(longitude);
    return true;
}

} // namespace moto::ui
