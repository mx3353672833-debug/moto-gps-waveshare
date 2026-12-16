#include "moto_nav_ui.h"
#include "map_camera.hpp"
#include "../assets/camera_glyphs.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <type_traits>

#include "lvgl.h"
#include "src/misc/cache/instance/lv_image_cache.h"
#include "src/misc/lv_text_private.h"
#include "src/misc/lv_area_private.h"

LV_FONT_DECLARE(moto_font_nav_16);

namespace {

constexpr lv_color_t kBlack = LV_COLOR_MAKE(0x05, 0x06, 0x07);
constexpr lv_color_t kWhite = LV_COLOR_MAKE(0xF3, 0xF4, 0xEF);
constexpr lv_color_t kMapInk = LV_COLOR_MAKE(0x1E, 0x37, 0x49);
constexpr lv_color_t kIce = LV_COLOR_MAKE(0xB8, 0xED, 0xF5);
constexpr lv_color_t kGraphite = LV_COLOR_MAKE(0x30, 0x35, 0x39);
// Real surrounding roads need to remain legible on the AMOLED's true-black
// background.  LV_OPA_70 is 70/255 (not 70 percent), which made the previous
// road layer effectively disappear on the physical display.
constexpr lv_color_t kRoadGray = LV_COLOR_MAKE(0x42, 0x47, 0x4B);
constexpr lv_color_t kRoadMajor = LV_COLOR_MAKE(0x62, 0x69, 0x6D);
constexpr lv_color_t kRoadMinor = LV_COLOR_MAKE(0x2B, 0x30, 0x33);
constexpr lv_color_t kBuildingGray = LV_COLOR_MAKE(0x38, 0x3D, 0x40);
constexpr lv_color_t kBuildingFill = LV_COLOR_MAKE(0x1D, 0x22, 0x25);
constexpr lv_color_t kBuildingLandmarkFill = LV_COLOR_MAKE(0x2B, 0x33, 0x36);
constexpr lv_color_t kBuildingLandmark = LV_COLOR_MAKE(0x38, 0x40, 0x44);
constexpr lv_color_t kQuiet = LV_COLOR_MAKE(0x78, 0x7E, 0x7F);
constexpr lv_color_t kSoft = LV_COLOR_MAKE(0xAE, 0xB2, 0xB0);
constexpr lv_color_t kAmber = LV_COLOR_MAKE(0xE6, 0xC8, 0x4F);
constexpr lv_color_t kRed = LV_COLOR_MAKE(0xFF, 0x4B, 0x43);
constexpr lv_color_t kGreen = LV_COLOR_MAKE(0x69, 0xD4, 0x94);
constexpr double kPi = 3.14159265358979323846;
constexpr int kCompassTickCount = 24;
constexpr int kSpeedTickCount = 18;
constexpr int kDesignWidth = 360;
constexpr std::uint32_t kPageDotsVisibleMs = 5'000;
constexpr std::uint32_t kCameraStatusLifetimeMs = 7'000;
// Keep LVGL, the UI interpolation timer and IMU presentation on the same
// 40 Hz cadence. The previous 40/33 ms mismatch periodically produced a
// 66 ms visual gap even when both tasks were otherwise keeping up.
constexpr std::uint32_t kRouteMotionFrameMs = 25;
static_assert(LV_DEF_REFR_PERIOD == kRouteMotionFrameMs,
              "LVGL refresh and map motion must use the same cadence");
constexpr std::uint32_t kConnectionSuccessHoldMs = 920;
constexpr std::uint8_t kDefaultPageOrder = MOTO_UI_PAGE_SPEED |
    (MOTO_UI_PAGE_COMPASS << 2U) | (MOTO_UI_PAGE_MUSIC << 4U);

enum class LifecycleVisual : std::uint8_t {
    Hidden = 0,
    PhoneOffline,
    PhoneConnecting,
    Connected,
    Ready,
    Planning,
};

constexpr int px(int value) {
    return value >= 0
               ? (value * MOTO_UI_CANVAS_WIDTH + kDesignWidth / 2) /
                     kDesignWidth
               : -((-value * MOTO_UI_CANVAS_WIDTH + kDesignWidth / 2) /
                   kDesignWidth);
}

constexpr double px(double value) {
    return value * static_cast<double>(MOTO_UI_CANVAS_WIDTH) /
           static_cast<double>(kDesignWidth);
}

struct MapPolyline {
    const lv_point_precise_t *points = nullptr;
    std::uint16_t count = 0;
    const std::uint8_t *triangles = nullptr;
    std::uint16_t triangle_index_count = 0;
    const moto_ui_polyline_span_t *road_details = nullptr;
};

enum class MapGesture { Pending, Pan, Hold, Zoom, Rotate };

struct Ui {
    lv_obj_t *screen = nullptr;
    lv_obj_t *pages[MOTO_UI_PAGE_COUNT]{};
    lv_obj_t *page_dots[MOTO_UI_PAGE_COUNT]{};
    lv_timer_t *page_dots_timer = nullptr;
    moto_ui_page_t page = MOTO_UI_PAGE_NAVIGATION;
    bool page_dots_visible = true;
    std::uint16_t page_order = kDefaultPageOrder;
    bool explicit_page_order = false;

    lv_obj_t *battery = nullptr;
    lv_obj_t *charge_value = nullptr;
    lv_obj_t *charge_status = nullptr;
    lv_obj_t *charge_icon = nullptr;
    lv_point_t touch_start{}, touch_last{};
    lv_point_t page_swipe_start{};
    bool page_swipe_active = false;
    bool page_swiped = false;
    bool map_owns_touch = false;
    MapGesture map_gesture = MapGesture::Pending;
    std::uint32_t touch_started_ms = 0;
    std::uint32_t map_activity_ms = 0;
    std::uint32_t last_tap_ms = 0;
    lv_point_t last_tap{};
    bool tap_pending = false;
    bool touch_left_tap_zone = false;
    moto_ui_map_projection_t map_projection{};
    float map_follow_scale = 1;
    int map_ahead_y = 0;
    moto::ui::FollowView follow_target{};
    bool moving_fix = false;
    moto_map_focus_callback_t focus_callback = nullptr;
    void* focus_context = nullptr;
    bool phone_browsing = false;
    std::int32_t last_focus_latitude = 0, last_focus_longitude = 0;
    std::uint32_t focus_attempt_at = 0;
    int map_pan_x = 0, map_pan_y = 0;
    int map_angle = 0;  // Tenths of a degree, like LVGL transforms.
    float map_zoom_step = 0;
    float map_cos = 1, map_sin = 0;  // Scaled rotation.
    lv_obj_t *nav_map = nullptr;
    struct RoadGlyph { uint32_t letter; int16_t x, y; };
    RoadGlyph road_glyphs[144]{};
    unsigned road_glyph_count = 0;
    struct LabelPlacement {
        char name[40];
        unsigned road_index;
        float fraction;
        float x, y;
        int order;
    };
    std::array<LabelPlacement, 6> label_placements{};
    bool labels_dirty = true;
    lv_obj_t *nav_buildings[MOTO_UI_BUILDING_FOOTPRINT_CAPACITY]{};
    MapPolyline nav_building_lines[MOTO_UI_BUILDING_FOOTPRINT_CAPACITY]{};
    std::uint8_t nav_building_triangles[MOTO_UI_BUILDING_POINT_CAPACITY * 3]{};
    lv_point_precise_t nav_building_points[
        MOTO_UI_BUILDING_POINT_CAPACITY +
        MOTO_UI_BUILDING_FOOTPRINT_CAPACITY]{};
    float nav_building_x[MOTO_UI_BUILDING_POINT_CAPACITY]{};
    float nav_building_y[MOTO_UI_BUILDING_POINT_CAPACITY]{};
    float nav_building_target_x[MOTO_UI_BUILDING_POINT_CAPACITY]{};
    float nav_building_target_y[MOTO_UI_BUILDING_POINT_CAPACITY]{};
    moto_ui_building_span_t
        nav_building_spans[MOTO_UI_BUILDING_FOOTPRINT_CAPACITY]{};
    std::uint8_t nav_building_point_count = 0;
    std::uint8_t nav_building_footprint_count = 0;
    std::uint32_t nav_building_scene_revision = 0;
    lv_obj_t *nav_roads[MOTO_UI_ROAD_POLYLINE_CAPACITY]{};
    MapPolyline nav_road_lines[MOTO_UI_ROAD_POLYLINE_CAPACITY]{};
    lv_point_precise_t nav_road_points[MOTO_UI_ROAD_POINT_CAPACITY]{};
    float nav_road_x[MOTO_UI_ROAD_POINT_CAPACITY]{};
    float nav_road_y[MOTO_UI_ROAD_POINT_CAPACITY]{};
    float nav_road_target_x[MOTO_UI_ROAD_POINT_CAPACITY]{};
    float nav_road_target_y[MOTO_UI_ROAD_POINT_CAPACITY]{};
    moto_ui_polyline_span_t
        nav_road_spans[MOTO_UI_ROAD_POLYLINE_CAPACITY]{};
    std::uint8_t nav_road_point_count = 0;
    std::uint8_t nav_road_polyline_count = 0;
    std::uint32_t nav_road_scene_revision = 0;
    lv_obj_t *nav_route_shadow = nullptr;
    lv_obj_t *nav_route = nullptr;
    MapPolyline nav_route_shadow_line{};
    MapPolyline nav_route_line{};
    lv_point_precise_t nav_route_points[MOTO_UI_ROUTE_POINT_CAPACITY]{};
    float nav_route_x[MOTO_UI_ROUTE_POINT_CAPACITY]{};
    float nav_route_y[MOTO_UI_ROUTE_POINT_CAPACITY]{};
    float nav_route_target_x[MOTO_UI_ROUTE_POINT_CAPACITY]{};
    float nav_route_target_y[MOTO_UI_ROUTE_POINT_CAPACITY]{};
    std::uint8_t nav_route_point_count = 0;
    std::uint8_t nav_route_target_count = 0;
    std::uint32_t nav_route_identity = 0;
    std::uint32_t nav_route_generation = 0;
    lv_timer_t *nav_route_motion_timer = nullptr;
    lv_obj_t *nav_marker = nullptr;
    lv_obj_t *nav_status = nullptr;
    lv_obj_t *lane_strip = nullptr;
    std::array<std::uint8_t, 8> lane_bytes{};
    unsigned lane_count = 0;
    unsigned approach_percent = 0;
    std::array<std::uint8_t, MOTO_UI_ROUTE_POINT_CAPACITY> route_hints{};
    std::uint8_t nearby_camera_index = 0;
    std::uint8_t camera_limit_kph = 0;
    lv_obj_t *nav_distance = nullptr;
    lv_obj_t *nav_unit = nullptr;
    lv_obj_t *nav_maneuver = nullptr;
    moto_maneuver_t nav_maneuver_type = MOTO_MANEUVER_STRAIGHT;
    lv_obj_t *nav_limit = nullptr;
    lv_obj_t *nav_limit_value = nullptr;
    lv_obj_t *nav_progress = nullptr;

    // A full-screen empty-state surface replaces the old tiny
    // WAITING FOR PHONE / WAITING FOR ROUTE caption. It is kept inside the
    // navigation page so the speed and compass tools remain independently
    // usable while the phone is disconnected.
    lv_obj_t *nav_lifecycle = nullptr;
    lv_obj_t *nav_lifecycle_symbol = nullptr;
    lv_obj_t *nav_lifecycle_title = nullptr;
    lv_obj_t *nav_lifecycle_subtitle = nullptr;
    lv_timer_t *nav_lifecycle_timer = nullptr;
    lv_timer_t *nav_success_timer = nullptr;
    moto_ui_phone_connection_t phone_connection = MOTO_UI_PHONE_OFFLINE;
    LifecycleVisual lifecycle_visual = LifecycleVisual::Hidden;
    LifecycleVisual lifecycle_target = LifecycleVisual::Hidden;
    std::uint16_t lifecycle_phase_deg = 0;
    bool lifecycle_success_active = false;
    bool navigation_has_guidance = false;
    bool navigation_route_request_in_flight = false;

    lv_obj_t *speed_arc = nullptr;
    lv_obj_t *speed_value = nullptr;
    lv_obj_t *speed_ticks[kSpeedTickCount]{};
    lv_point_precise_t speed_tick_points[kSpeedTickCount][2]{};

    lv_obj_t *compass_heading = nullptr;
    lv_obj_t *compass_cardinal = nullptr;
    lv_obj_t *compass_speed = nullptr;
    lv_obj_t *compass_ticks[kCompassTickCount]{};
    lv_point_precise_t compass_tick_points[kCompassTickCount][2]{};
    lv_obj_t *compass_letters[4]{};

    lv_obj_t *recording_dot = nullptr;
    lv_obj_t *music_artwork = nullptr;
    lv_image_dsc_t artwork_desc{};
    alignas(4) std::uint8_t artwork_pixels[MOTO_ARTWORK_SIDE * MOTO_ARTWORK_SIDE * 2]{};
    lv_obj_t *music_source = nullptr;
    lv_obj_t *music_title = nullptr;
    lv_obj_t *music_artist = nullptr;
    lv_obj_t *music_buttons[4]{};
    lv_obj_t *music_button_labels[4]{};
    moto_music_state_t music{};
    char music_source_text[32]{};
    char music_title_text[64]{};
    char music_artist_text[48]{};

    lv_obj_t *camera_name = nullptr;
    lv_obj_t *camera_status = nullptr;
    lv_obj_t *camera_time = nullptr;
    lv_obj_t *camera_battery = nullptr;
    lv_obj_t *camera_buttons[2]{};
    lv_timer_t *camera_timer = nullptr;
    char camera_name_text[32]{};
    moto_camera_state_t camera{};
    std::uint32_t camera_received_ms = 0;
    bool camera_page_enabled = false;
    moto_camera_command_callback_t camera_callback = nullptr;
    void *camera_callback_context = nullptr;

    moto_music_command_callback_t music_callback = nullptr;
    void *music_callback_context = nullptr;
    moto_page_change_callback_t page_callback = nullptr;
    void *page_callback_context = nullptr;
    moto_demo_change_callback_t demo_callback = nullptr;
    void *demo_callback_context = nullptr;
    bool music_page_enabled = true;
    bool demo_active = false;
    bool reduce_motion = false;
} ui;

void reset_ui_state() {
    static_assert(std::is_trivially_copyable_v<Ui>,
                  "Ui must remain safe to reset without a stack temporary");

    // `ui = {}` materializes the complete aggregate as a temporary.  The
    // offline map buffers make Ui about 15 KiB, so that temporary can consume
    // nearly the whole ESP-IDF main-task stack before LVGL is called.  Clear
    // the retained instance in place and restore the two non-zero defaults.
    std::memset(&ui, 0, sizeof(ui));
    ui.page = MOTO_UI_PAGE_NAVIGATION;
    ui.page_dots_visible = true;
    ui.page_order = kDefaultPageOrder;
    ui.map_cos = 1;
    ui.map_follow_scale = 1;
    ui.follow_target.scale = 1;
    ui.nav_maneuver_type = MOTO_MANEUVER_STRAIGHT;
    ui.phone_connection = MOTO_UI_PHONE_OFFLINE;
    ui.lifecycle_visual = LifecycleVisual::Hidden;
    ui.lifecycle_target = LifecycleVisual::Hidden;
    ui.music_page_enabled = true;
    // Force the first geometry payload to bind every mutable LVGL line even
    // when its protocol revision happens to start at zero.
    ui.nav_route_generation = ~std::uint32_t{0};
    ui.nav_route_identity = ~std::uint32_t{0};
    ui.nav_road_scene_revision = ~std::uint32_t{0};
    ui.nav_building_scene_revision = ~std::uint32_t{0};
}

lv_obj_t *make_layer(lv_obj_t *parent) {
    lv_obj_t *layer = lv_obj_create(parent);
    lv_obj_remove_style_all(layer);
    lv_obj_set_size(layer, MOTO_UI_CANVAS_WIDTH, MOTO_UI_CANVAS_HEIGHT);
    lv_obj_set_pos(layer, 0, 0);
    lv_obj_remove_flag(layer, LV_OBJ_FLAG_SCROLLABLE);
    return layer;
}

lv_obj_t *make_label(lv_obj_t *parent, const lv_font_t *font,
                     lv_color_t color, const char *text) {
    lv_obj_t *label = lv_label_create(parent);
    lv_obj_set_style_text_font(label, font, 0);
    lv_obj_set_style_text_color(label, color, 0);
    lv_label_set_text(label, text);
    return label;
}

void copy_text(char *destination, std::size_t capacity, const char *source,
               const char *fallback) {
    if(capacity == 0) return;
    const char *value = source != nullptr && source[0] != '\0' ? source : fallback;
    std::snprintf(destination, capacity, "%s", value != nullptr ? value : "");
}

lv_color_t traffic_color(moto_traffic_t traffic) {
    switch(traffic) {
        case MOTO_TRAFFIC_CLEAR: return kIce;
        case MOTO_TRAFFIC_SLOW: return kAmber;
        case MOTO_TRAFFIC_CONGESTED:
        case MOTO_TRAFFIC_SEVERE: return kRed;
        default: return kQuiet;
    }
}

const char *cardinal_name(std::uint16_t heading) {
    static const char *names[] = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"};
    return names[((heading + 22U) / 45U) % 8U];
}

void draw_vehicle_marker(lv_event_t *event) {
    lv_obj_t *object = lv_event_get_target_obj(event);
    lv_area_t area;
    lv_obj_get_coords(object, &area);
    lv_layer_t *layer = lv_event_get_layer(event);

    auto facet = [&](lv_color_t color, int tip_x, int tip_y, int wing_x, int wing_y, int tail_x, int tail_y) {
        lv_draw_triangle_dsc_t face;
        lv_draw_triangle_dsc_init(&face);
        face.color = color;
        face.p[0] = {area.x1 + px(tip_x), area.y1 + px(tip_y)};
        face.p[1] = {area.x1 + px(wing_x), area.y1 + px(wing_y)};
        face.p[2] = {area.x1 + px(tail_x), area.y1 + px(tail_y)};
        lv_draw_triangle(layer, &face);
    };
    facet(lv_color_hex(0x194B80), 25, 10, 11, 37, 25, 31);
    facet(lv_color_hex(0x174479), 25, 10, 39, 37, 25, 31);
    facet(lv_color_hex(0x519DE5), 25, 9, 12, 35, 25, 26);
    facet(lv_color_hex(0x2168AC), 25, 9, 38, 35, 25, 26);
}

int visible_pages(moto_ui_page_t (&pages)[MOTO_UI_PAGE_COUNT]) {
    pages[0] = MOTO_UI_PAGE_NAVIGATION;
    int count = 1;
    unsigned seen = 0U;
    const unsigned bits = ui.explicit_page_order ? 3U : 2U;
    for(unsigned i = 0; i < (ui.explicit_page_order ? 4U : 3U); ++i) {
        const auto page = static_cast<moto_ui_page_t>((ui.page_order >> (bits * i)) & ((1U << bits) - 1U));
        if(page == MOTO_UI_PAGE_NAVIGATION) break;
        if(page >= MOTO_UI_PAGE_COUNT || (seen & (1U << page)) != 0U ||
           (!ui.explicit_page_order && page == MOTO_UI_PAGE_MUSIC && !ui.music_page_enabled)) continue;
        seen |= 1U << page;
        pages[count++] = page;
    }
    if(!ui.explicit_page_order && ui.camera_page_enabled) pages[count++] = MOTO_UI_PAGE_CAMERA;
    return count;
}

bool page_visible(moto_ui_page_t page) {
    moto_ui_page_t pages[MOTO_UI_PAGE_COUNT];
    const int count = visible_pages(pages);
    return std::find(pages, pages + count, page) != pages + count;
}

void update_page_dots() {
    moto_ui_page_t pages[MOTO_UI_PAGE_COUNT];
    const int count = visible_pages(pages);
    for(int i = 0; i < MOTO_UI_PAGE_COUNT; ++i) {
        const bool active = i < count && pages[i] == ui.page;
        lv_obj_set_size(ui.page_dots[i], px(active ? 16 : 5), px(5));
        lv_obj_set_style_radius(ui.page_dots[i], px(3), 0);
        lv_obj_set_style_bg_color(ui.page_dots[i], active ? kWhite : kGraphite, 0);
        lv_obj_set_x(ui.page_dots[i], px(178 + (i * 2 - count + 1) * 11 - (active ? 5 : 0)));
        if(ui.page_dots_visible && i < count && count > 1) {
            lv_obj_remove_flag(ui.page_dots[i], LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(ui.page_dots[i], LV_OBJ_FLAG_HIDDEN);
        }
    }
}

void hide_page_dots(lv_timer_t *) {
    ui.page_dots_visible = false;
    update_page_dots();
    if(ui.page_dots_timer != nullptr) lv_timer_pause(ui.page_dots_timer);
}

void reveal_page_dots() {
    if(ui.screen == nullptr || ui.page_dots[0] == nullptr) return;
    ui.page_dots_visible = true;
    update_page_dots();
    if(ui.page_dots_timer != nullptr) {
        lv_timer_set_period(ui.page_dots_timer, kPageDotsVisibleMs);
        lv_timer_reset(ui.page_dots_timer);
        lv_timer_resume(ui.page_dots_timer);
    }
}

void show_page(moto_ui_page_t page, bool reveal_on_same_page = false) {
    if(page < MOTO_UI_PAGE_NAVIGATION || page >= MOTO_UI_PAGE_COUNT) return;
    if(!page_visible(page)) page = MOTO_UI_PAGE_NAVIGATION;
    const bool changed = page != ui.page;
    ui.page = page;
    if(changed) {
        ui.map_owns_touch = false;
        ui.tap_pending = false;
        if(ui.battery) {
            const bool battery_at_top = page == MOTO_UI_PAGE_MUSIC || page == MOTO_UI_PAGE_CAMERA;
            lv_obj_align(ui.battery, battery_at_top ? LV_ALIGN_TOP_MID : LV_ALIGN_BOTTOM_MID,
                         0, battery_at_top ? px(12) : px(-28));
        }
    }
    for(int i = 0; i < MOTO_UI_PAGE_COUNT; ++i) {
        if(i == static_cast<int>(page)) {
            lv_obj_remove_flag(ui.pages[i], LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(ui.pages[i], LV_OBJ_FLAG_HIDDEN);
        }
    }
    update_page_dots();
    // Navigation state arrives continuously. Only a real page transition or
    // user action may restart the five-second affordance timer.
    if(changed || reveal_on_same_page) reveal_page_dots();
}

void step_page(bool next, lv_indev_t *indev) {
    moto_ui_page_t pages[MOTO_UI_PAGE_COUNT];
    const int count = visible_pages(pages);
    const int current = static_cast<int>(std::find(pages, pages + count, ui.page) - pages);
    const auto requested = pages[(current + (next ? 1 : count - 1)) % count];
    if(requested != ui.page) {
        show_page(requested, true);
        if(ui.page_callback) ui.page_callback(requested, ui.page_callback_context);
    }
    reveal_page_dots();
    if(lv_indev_get_state(indev) == LV_INDEV_STATE_PRESSED) lv_indev_wait_release(indev);
}

void page_touch_event(lv_event_t *event) {
    auto *target = lv_event_get_target_obj(event);
    if(target != lv_event_get_current_target_obj(event)) return;
    auto *indev = lv_indev_active();
    if(!indev) return;
    const auto code = lv_event_get_code(event);
    lv_point_t point;
    lv_indev_get_point(indev, &point);
    if(code == LV_EVENT_PRESSED) {
        reveal_page_dots();
        ui.page_swiped = false;
        const bool map_target = target == ui.nav_map;
        ui.page_swipe_active = !(ui.page == MOTO_UI_PAGE_NAVIGATION &&
                                ui.nav_route_point_count >= 2 && map_target);
        ui.page_swipe_start = point;
    } else if(ui.page_swipe_active) {
        const int dx = point.x - ui.page_swipe_start.x;
        const int dy = point.y - ui.page_swipe_start.y;
        // Real controllers can repeat the same coordinate between new samples.
        // Count total displacement rather than consecutive high-velocity samples.
        if(code != LV_EVENT_PRESS_LOST && std::abs(dx) >= px(50) &&
           std::abs(dx) * 10 >= std::abs(dy) * 14) {
            ui.page_swiped = true;
            ui.page_swipe_active = false;
            step_page(dx < 0, indev);
        } else if(code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
            ui.page_swipe_active = false;
        }
    }
}

void install_page_touch(lv_obj_t *object) {
    for(auto code : {LV_EVENT_PRESSED, LV_EVENT_PRESSING, LV_EVENT_RELEASED, LV_EVENT_PRESS_LOST})
        lv_obj_add_event_cb(object, page_touch_event, code, nullptr);
    const std::uint32_t count = lv_obj_get_child_count(object);
    for(std::uint32_t i = 0; i < count; ++i)
        install_page_touch(lv_obj_get_child(object, static_cast<int32_t>(i)));
}

void draw_map_line(lv_layer_t *layer, const lv_draw_line_dsc_t &line) {
    const lv_area_t original_clip = layer->_clip_area;
    lv_area_t visible{
        std::max(original_clip.x1, static_cast<int32_t>(
            std::min(line.p1.x, line.p2.x) - line.width)),
        std::max(original_clip.y1, static_cast<int32_t>(
            std::min(line.p1.y, line.p2.y) - line.width)),
        std::min(original_clip.x2, static_cast<int32_t>(
            std::max(line.p1.x, line.p2.x) + line.width)),
        std::min(original_clip.y2, static_cast<int32_t>(
            std::max(line.p1.y, line.p2.y) + line.width)),
    };
    if(visible.x1 > visible.x2 || visible.y1 > visible.y2) return;
    const float dx = static_cast<float>(line.p2.x - line.p1.x);
    const float dy = static_cast<float>(line.p2.y - line.p1.y);
    constexpr int32_t band_height = 32;
    if(std::abs(dy) <= band_height || std::abs(dx) <= 64.0F ||
       visible.y2 - visible.y1 < band_height) {
        lv_draw_line(layer, &line);
        return;
    }

    // LVGL masks every pixel in a diagonal's bounding rectangle, including
    // the empty space beside a long thin street. Narrow that rectangle per
    // non-overlapping band. Keep the original endpoints so antialiasing and
    // round caps remain identical, including where adjacent bands meet.
    const float slope = dx / dy;
    const float padding = static_cast<float>(line.width) + 2.0F;
    const float minimum_y = static_cast<float>(std::min(line.p1.y, line.p2.y));
    const float maximum_y = static_cast<float>(std::max(line.p1.y, line.p2.y));
    for(int32_t y = visible.y1; y <= visible.y2; y += band_height) {
        lv_area_t band = visible;
        band.y1 = y;
        band.y2 = std::min(y + band_height - 1, visible.y2);
        const float low = std::clamp(static_cast<float>(band.y1) - padding,
                                     minimum_y, maximum_y);
        const float high = std::clamp(static_cast<float>(band.y2) + padding,
                                      minimum_y, maximum_y);
        const float a = line.p1.x + slope * (low - line.p1.y);
        const float b = line.p1.x + slope * (high - line.p1.y);
        band.x1 = std::max(band.x1, static_cast<int32_t>(
            std::floor(std::min(a, b) - padding)));
        band.x2 = std::min(band.x2, static_cast<int32_t>(
            std::ceil(std::max(a, b) + padding)));
        if(band.x1 > band.x2) continue;
        // lv_draw_line copies this clip into its task before dispatching.
        layer->_clip_area = band;
        lv_draw_line(layer, &line);
    }
    layer->_clip_area = original_clip;
}

struct RoadPosition {
    float x, y, dx, dy;
};

float segment_length(const lv_point_precise_t &start, const lv_point_precise_t &end) {
    return std::hypot(float(end.x - start.x), float(end.y - start.y));
}

RoadPosition road_position(const MapPolyline &road, float distance) {
    for(unsigned index = 1; index < road.count; ++index) {
        const auto start = road.points[index - 1], end = road.points[index];
        const float length = segment_length(start, end);
        if(length < 0.01F) continue;
        if(distance <= length || index + 1 == road.count) {
            const float dx = (end.x - start.x) / length, dy = (end.y - start.y) / length;
            return {start.x + distance * dx, start.y + distance * dy, dx, dy};
        }
        distance -= length;
    }
    return {};
}

void layout_road_names() {
    ui.labels_dirty = false;
    ui.road_glyph_count = 0;
    lv_draw_label_dsc_t text;
    lv_draw_label_dsc_init(&text);
    text.font = &moto_font_nav_16;
    lv_area_t occupied[6];
    const char *names[6];
    unsigned placed = 0;
    const auto previous = ui.label_placements;
    ui.label_placements = {};
    for(unsigned pass = 0; pass < 2; ++pass) {
      for(unsigned index = 0; index < ui.nav_road_polyline_count && placed < 2; ++index) {
        const auto &road = ui.nav_road_lines[index];
        const auto *name = ui.nav_road_spans[index].name;
        if(!name[0] || road.count < 2) continue;
        const auto prior = std::find_if(previous.begin(), previous.end(), [&](const Ui::LabelPlacement &entry) {
            return entry.road_index == index && std::strcmp(entry.name, name) == 0;
        });
        const bool retained = prior != previous.end();
        if((pass == 0) != retained) continue;
        bool duplicate = false;
        for(unsigned prior = 0; prior < placed; ++prior) duplicate |= std::strcmp(name, names[prior]) == 0;
        if(duplicate) continue;
        uint32_t letters[40], cursor = 0;
        unsigned count = 0;
        while(name[cursor] && count < 39) {
            const auto letter = lv_text_encoded_next(name, &cursor);
            lv_font_glyph_dsc_t glyph{};
            if(!lv_font_get_glyph_dsc(text.font, &glyph, letter, 0) || glyph.is_placeholder) { count = 0; break; }
            letters[count++] = letter;
        }
        if(!count) continue;
        float length = 0, anchor = 0, best = 1e20F;
        for(unsigned point = 1; point < road.count; ++point) {
            const auto start = road.points[point-1], end = road.points[point];
            const float size = segment_length(start,end);
            if(size < 1) continue;
            const float dx = (end.x-start.x)/size, dy = (end.y-start.y)/size;
            const float along = std::clamp((px(180)-start.x)*dx+(px(195)-start.y)*dy, 0.F, size);
            const float error = std::hypot(start.x+along*dx-px(180),start.y+along*dy-px(195));
            if(error < best) { best = error; anchor = length+along; }
            length += size;
        }
        const float half = (count-1)*9.F;
        if(length < 2*half+4) continue;
        for(const int shift : {3,0,-1,1,-2,2}) {
            if(shift == 3 && !retained) continue;
            const float center = std::clamp(shift == 3 ? prior->fraction*length : anchor+shift*(2*half+24),half,length-half);
            const auto midpoint = road_position(road, center);
            if(shift == 3 && std::hypot(midpoint.x-prior->x, midpoint.y-prior->y) > px(60)) continue;
            const auto first = road_position(road,center-half), last = road_position(road,center+half);
            const float dx = last.x-first.x, dy = last.y-first.y;
            const bool ambiguous = std::abs(std::abs(dx)-std::abs(dy)) < 0.18F*std::max(std::abs(dx),std::abs(dy));
            const int order = retained && ambiguous ? prior->order : ((std::abs(dx)>std::abs(dy)?dx:dy)<0 ? -1 : 1);
            lv_point_t positions[40];
            lv_area_t box{10000,10000,-10000,-10000};
            bool fits = true;
            for(unsigned glyph = 0; glyph < count; ++glyph) {
                const auto pos = road_position(road, center + order*(glyph*18.F-half));
                const float offset = 14 + ui.approach_percent*0.18F;
                const int32_t x = std::lround(pos.x+order*pos.dy*offset), y = std::lround(pos.y-order*pos.dx*offset);
                if(y < px(110) || std::hypot(float(x-px(180)),float(y-px(180))) > px(165) ||
                   (x>px(248) && y>px(218) && y<px(289)) || (std::abs(x-px(180))<px(24) && y>px(264) && y<px(315))) { fits=false; break; }
                positions[glyph]={x-8,y-text.font->line_height/2};
                box={std::min(box.x1,x-9),std::min(box.y1,y-10),std::max(box.x2,x+9),std::max(box.y2,y+10)};
            }
            for(unsigned prior=0; fits && prior<placed; ++prior) fits=!lv_area_is_on(&occupied[prior],&box);
            if(!fits || ui.road_glyph_count + count > 144) continue;
            names[placed]=name;
            auto &saved = ui.label_placements[placed];
            std::snprintf(saved.name, sizeof(saved.name), "%s", name);
            saved.road_index = index;
            saved.fraction = center/length;
            saved.x = midpoint.x;
            saved.y = midpoint.y;
            saved.order = order;
            lv_area_increase(&box, px(10), px(6));
            occupied[placed++]=box;
            for(unsigned glyph=0; glyph<count; ++glyph) {
                ui.road_glyphs[ui.road_glyph_count++] = {letters[glyph], static_cast<int16_t>(positions[glyph].x), static_cast<int16_t>(positions[glyph].y)};
            }
            break;
        }
      }
    }
}

void draw_road_names(lv_event_t *event) {
    if(ui.labels_dirty) layout_road_names();
    auto *layer = lv_event_get_layer(event);
    lv_area_t origin;
    lv_obj_get_coords(lv_event_get_target_obj(event), &origin);
    lv_draw_label_dsc_t text;
    lv_draw_label_dsc_init(&text);
    text.font = &moto_font_nav_16;
    for(unsigned index = 0; index < ui.road_glyph_count; ++index) {
                const auto &glyph = ui.road_glyphs[index];
                const lv_point_t pos{origin.x1 + glyph.x, origin.y1 + glyph.y};
                if(pos.y>layer->_clip_area.y2+1 || pos.y+text.font->line_height<layer->_clip_area.y1-1) continue;
                text.color=kWhite;
                for(const auto delta : {lv_point_t{-1,0},lv_point_t{1,0},lv_point_t{0,-1},lv_point_t{0,1}}) {
                    const lv_point_t outline{pos.x+delta.x,pos.y+delta.y};
                    lv_draw_character(layer,&text,&outline,glyph.letter);
                }
                text.color=kMapInk;
                lv_draw_character(layer,&text,&pos,glyph.letter);
    }
}

void draw_lanes(lv_layer_t *layer, const lv_draw_line_dsc_t &surface, float start_radius,
                float end_radius, const moto_ui_polyline_span_t &span, float distance_before) {
    const int forward = std::strlen(span.forward_lanes), backward = std::strlen(span.backward_lanes);
    const int total = forward + backward;
    if(!total || ui.approach_percent <= 35) return;
    const float margin = std::max(start_radius, end_radius) + 8;
    const auto &clip = layer->_clip_area;
    if(std::max(surface.p1.y,surface.p2.y)+margin < clip.y1 || std::min(surface.p1.y,surface.p2.y)-margin > clip.y2 ||
       std::max(surface.p1.x,surface.p2.x)+margin < clip.x1 || std::min(surface.p1.x,surface.p2.x)-margin > clip.x2) return;
    const float length = segment_length(surface.p1, surface.p2);
    if(length < 1) return;
    const float dx = (surface.p2.x-surface.p1.x)/length, dy = (surface.p2.y-surface.p1.y)/length;
    auto position = [&](float along, float lane, float side) {
        const float radius = start_radius+(end_radius-start_radius)*along/length;
        const float lateral = (2*lane/total-1)*radius+side;
        return lv_point_precise_t{static_cast<lv_value_precise_t>(std::lround(surface.p1.x+along*dx-lateral*dy)),
                                  static_cast<lv_value_precise_t>(std::lround(surface.p1.y+along*dy+lateral*dx))};
    };
    lv_draw_line_dsc_t marking = surface;
    marking.color = kWhite;
    marking.width = 2;
    marking.opa = (ui.approach_percent-35)*155/65;
    auto stroke = [&](float start, float end, float lane, float side1, float side2) {
        marking.p1=position(start,lane,side1);
        marking.p2=position(end,lane,side2);
        lv_draw_line(layer,&marking);
    };
    const float dash_period = px(38);
    for(int lane=1; lane<total; ++lane) {
        for(float along=-std::fmod(distance_before,dash_period); along<length; along+=dash_period) {
            const float end = std::min(length,along+px(13));
            if(end > 0) stroke(std::max(0.F,along),end,lane,0,0);
        }
    }
    marking.opa = (ui.approach_percent-35)*240/65;
    for(int lane=0; lane<total; ++lane) {
        const int sign=lane<backward?-1:1;
        const int mask=sign<0?span.backward_lanes[backward-1-lane]-'0':span.forward_lanes[lane-backward]-'0';
        if(mask<0 || mask>7) continue;
        const float period = mask ? px(135) : px(190);
        float first = std::fmod(px(46)-distance_before,period);
        if(first < 0) first += period;
        for(float along=first; along+9<length; along+=period) {
            const float radius=start_radius+(end_radius-start_radius)*along/length;
            if(along<9 || radius*2/total<(mask ? 13 : 9)) continue;
            const float middle=lane+0.5F;
            if(mask == 0) {
                stroke(along-3*sign,along+2*sign,middle,-3,0);
                stroke(along-3*sign,along+2*sign,middle,3,0);
                continue;
            }
            stroke(along-7*sign,along,middle,0,0);
            if(mask&2) {
                stroke(along,along+7*sign,middle,0,0);
                stroke(along+7*sign,along+3*sign,middle,0,3);
                stroke(along+7*sign,along+3*sign,middle,0,-3);
            }
            for(const int side : {-1,1}) if(mask&(side<0?1:4)) {
                const float tip=side*sign*5;
                stroke(along,along+3*sign,middle,0,tip);
                stroke(along+3*sign,along+5*sign,middle,tip,tip*0.35F);
                stroke(along+3*sign,along-sign,middle,tip,tip*0.9F);
            }
        }
    }
}

void draw_disc(lv_layer_t *layer, int x, int y, int diameter, lv_color_t color, lv_opa_t opacity);

unsigned glyph_for_camera(unsigned kind) {
    using namespace camera_art;
    constexpr Glyph glyphs[] = {Monitor,Monitor,Speed,Monitor,Signal,Capture,Bus,Emergency,Bicycle,Monitor,Start,End,Mobile,Toll,Monitor,Monitor};
    return glyphs[kind];
}

void draw_camera_badge(lv_layer_t *layer, int x, int y, int diameter) {
    draw_disc(layer,x,y,diameter,lv_color_hex(0x513a32),LV_OPA_COVER);
    draw_disc(layer,x,y,diameter-2,lv_color_hex(0xd45235),LV_OPA_COVER);
    draw_disc(layer,x,y,diameter-7,lv_color_hex(0xfffdfa),LV_OPA_COVER);
}

void draw_camera_glyph(lv_layer_t *layer, int x, int y, unsigned glyph) {
    static const auto images = [] {
        std::array<lv_image_dsc_t, std::size(camera_art::alpha)> result{};
        for(unsigned index = 0; index < result.size(); ++index) {
            auto& image = result[index];
            image.header.magic = LV_IMAGE_HEADER_MAGIC;
            image.header.cf = LV_COLOR_FORMAT_A8;
            image.header.w = image.header.h = image.header.stride = camera_art::size;
            image.data_size = sizeof(camera_art::alpha[index]);
            image.data = camera_art::alpha[index];
        }
        return result;
    }();
    lv_draw_image_dsc_t icon;
    lv_draw_image_dsc_init(&icon);
    icon.src = &images[glyph];
    icon.recolor = lv_color_hex(0x192329);
    icon.recolor_opa = LV_OPA_COVER;
    lv_area_t box{x-12,y-12,x+11,y+11};
    lv_draw_image(layer,&icon,&box);
}

void draw_map_polyline(lv_event_t *event) {
    lv_obj_t *object = lv_event_get_target_obj(event);
    const auto code = lv_event_get_code(event);
    if(code == LV_EVENT_REFR_EXT_DRAW_SIZE) {
        auto *size = static_cast<int32_t *>(lv_event_get_param(event));
        *size = std::max(*size, lv_obj_get_style_line_width(object, LV_PART_MAIN));
        return;
    }
    if(code != LV_EVENT_DRAW_MAIN) return;
    const auto *polyline = static_cast<const MapPolyline *>(
        lv_event_get_user_data(event));
    if(polyline->points == nullptr || polyline->count < 2) return;
    lv_layer_t *layer = lv_event_get_layer(event);
    lv_area_t object_area;
    lv_obj_get_coords(object, &object_area);
    lv_draw_line_dsc_t line;
    lv_draw_line_dsc_init(&line);
    line.base.layer = layer;
    lv_obj_init_draw_line_dsc(object, LV_PART_MAIN, &line);
    if(polyline->triangle_index_count != 0) {
        lv_draw_triangle_dsc_t fill;
        lv_draw_triangle_dsc_init(&fill);
        fill.color = lv_obj_get_style_bg_color(object, LV_PART_MAIN);
        fill.opa = LV_OPA_COVER;
        for(std::uint16_t i = 0; i < polyline->triangle_index_count; i += 3) {
            for(int corner = 0; corner < 3; ++corner) {
                fill.p[corner] = polyline->points[polyline->triangles[i + corner]];
                fill.p[corner].x += object_area.x1;
                fill.p[corner].y += object_area.y1;
            }
            lv_draw_triangle(layer, &fill);
        }
    }
    const auto base_color = line.color;
    const auto base_width = line.width;
    const bool selected_route = polyline == &ui.nav_route_line;
    float distance_before = 0;
    for(std::uint16_t index = 1; index < polyline->count; ++index) {
        line.p1 = polyline->points[index - 1];
        line.p2 = polyline->points[index];
        line.p1.x += object_area.x1;
        line.p2.x += object_area.x1;
        line.p1.y += object_area.y1;
        line.p2.y += object_area.y1;
        if(selected_route) {
            const auto status = ui.route_hints[index] & 7;
            line.color = status >= 3 ? kRed : status == 2 ? kAmber : status == 1 ? kGreen : base_color;
        }
        if(const auto *road = polyline->road_details) {
            const auto lane_count = std::strlen(road->forward_lanes) + std::strlen(road->backward_lanes);
            const float detail = ui.approach_percent / 100.0F;
            const float width = std::max<float>(base_width, std::min<std::size_t>(lane_count, 8) * px(10));
            line.width = std::lround(base_width + (width - base_width) * detail);
            draw_map_line(layer, line);
            if(lane_count && ui.approach_percent > 35) {
                draw_lanes(layer, line, line.width * 0.5F, line.width * 0.5F, *road, distance_before);
                distance_before += segment_length(line.p1, line.p2);
            }
        } else {
            draw_map_line(layer, line);
        }
        line.round_start = 0;
    }
    if(selected_route) {
        for(unsigned index = 1; index < polyline->count; ++index) {
            const int x = object_area.x1 + polyline->points[index].x;
            const int y = object_area.y1 + polyline->points[index].y;
            const auto hint = ui.route_hints[index];
            const unsigned camera = ((hint >> 3) & 1U) | ((hint >> 5) << 1);
            if(camera) {
                const bool near = index == ui.nearby_camera_index;
                const int side = x < MOTO_UI_CANVAS_WIDTH / 2 ? 1 : -1;
                const int center_y = near ? y - px(19) : y;
                const int center_x = near ? x + side * px(32) : x;
                if(near) {
                    lv_draw_line_dsc_t leader;
                    lv_draw_line_dsc_init(&leader);
                    leader.color = lv_color_hex(0x784a3c);
                    leader.width = 2;
                    leader.p1 = {x,y}; leader.p2 = {center_x,center_y};
                    lv_draw_line(layer,&leader);
                    draw_disc(layer,x,y,px(6),kWhite,LV_OPA_COVER);
                    draw_disc(layer,x,y,px(4),lv_color_hex(0xdd5033),LV_OPA_COVER);
                }
                const bool has_limit = near && ui.camera_limit_kph;
                const int glyph_x = center_x + (has_limit ? px(13) : 0);
                draw_camera_badge(layer,glyph_x,center_y,near ? 38 : 31);
                const unsigned glyph = camera == 2 && has_limit ? camera_art::Monitor : glyph_for_camera(camera);
                draw_camera_glyph(layer,glyph_x,center_y,glyph);
                if(has_limit) {
                    const int limit_x = center_x - px(13);
                    draw_camera_badge(layer,limit_x,center_y,42);
                    char digits[4];
                    std::snprintf(digits,sizeof(digits),"%u",unsigned(ui.camera_limit_kph));
                    lv_draw_label_dsc_t text;
                    lv_draw_label_dsc_init(&text);
                    text.text = digits; text.text_local = 1;
                    text.font = ui.camera_limit_kph >= 100 ? &lv_font_montserrat_16 : &lv_font_montserrat_20;
                    text.align = LV_TEXT_ALIGN_CENTER; text.color = kMapInk;
                    lv_area_t box{limit_x-19,center_y-text.font->line_height/2,limit_x+19,center_y+20};
                    lv_draw_label(layer,&text,&box);
                }
            }
            if(hint & 16) {
                lv_draw_rect_dsc_t badge;
                lv_draw_rect_dsc_init(&badge); badge.bg_color = kMapInk; badge.radius = px(4);
                lv_area_t box{x+px(5),y-px(19),x+px(14),y-px(2)};
                lv_draw_rect(layer,&badge,&box);
                for(int offset : {5,10,15}) draw_disc(layer,x+px(10),y-px(offset),px(3),kWhite,LV_OPA_COVER);
            }
        }
    }
}

lv_obj_t *create_map_polyline(lv_obj_t *parent, MapPolyline &polyline) {
    lv_obj_t *object = lv_obj_create(parent);
    lv_obj_remove_style_all(object);
    lv_obj_remove_flag(object, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(object, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_user_data(object, &polyline);
    lv_obj_add_event_cb(object, draw_map_polyline, LV_EVENT_ALL, &polyline);
    return object;
}

void set_map_polyline_points(lv_obj_t *object, const lv_point_precise_t *points,
                            std::uint16_t count) {
    auto *polyline = static_cast<MapPolyline *>(lv_obj_get_user_data(object));
    polyline->points = points;
    polyline->count = count;
    lv_obj_invalidate(object);
}

lv_point_precise_t map_point(float x, float y) {
    const float dx = x - px(180), dy = y - px(196);
    return {
        static_cast<lv_value_precise_t>(std::lround(px(180) + ui.map_pan_x +
                                         dx * ui.map_cos - dy * ui.map_sin)),
        static_cast<lv_value_precise_t>(std::lround(px(196) + ui.map_pan_y + ui.map_ahead_y +
                                         dx * ui.map_sin + dy * ui.map_cos))
    };
}

bool apply_route_geometry_frame(bool rebind_lines = true) {
    if(ui.nav_route_point_count < 2) return false;
    bool pixels_changed = false;
    for(std::uint8_t i = 0; i < ui.nav_route_point_count; ++i) {
        const auto [x, y] = map_point(ui.nav_route_x[i], ui.nav_route_y[i]);
        pixels_changed = pixels_changed || ui.nav_route_points[i].x != x ||
                         ui.nav_route_points[i].y != y;
        ui.nav_route_points[i] = {x, y};
    }
    if(rebind_lines) {
        set_map_polyline_points(ui.nav_route_shadow, ui.nav_route_points,
                                   ui.nav_route_point_count);
        set_map_polyline_points(ui.nav_route, ui.nav_route_points,
                                   ui.nav_route_point_count);
    }
    return pixels_changed || rebind_lines;
}

bool apply_road_geometry_frame(bool rebind_lines = true) {
    if(ui.nav_road_point_count < 2 || ui.nav_road_polyline_count == 0) {
        return false;
    }
    bool pixels_changed = false;
    for(std::uint8_t i = 0; i < ui.nav_road_point_count; ++i) {
        const auto [x, y] = map_point(ui.nav_road_x[i], ui.nav_road_y[i]);
        pixels_changed = pixels_changed || ui.nav_road_points[i].x != x ||
                         ui.nav_road_points[i].y != y;
        ui.nav_road_points[i] = {x, y};
    }
    if(rebind_lines) {
        for(std::uint8_t i = 0; i < ui.nav_road_polyline_count; ++i) {
            const moto_ui_polyline_span_t span = ui.nav_road_spans[i];
            set_map_polyline_points(
                ui.nav_roads[i],
                &ui.nav_road_points[span.first_point_index],
                span.point_count);
        }
    }
    ui.labels_dirty |= pixels_changed || rebind_lines;
    return pixels_changed || rebind_lines;
}

// Ear clipping preserves L/U-shaped footprints. Compute topology only when
// the map window changes; rotate the same vertices with the existing motion
// interpolation. Degenerate rings keep their outline instead of a fake fill.
std::uint16_t triangulate_footprint(const lv_point_precise_t *points,
                                   std::uint8_t count, std::uint8_t *output) {
    std::uint8_t remaining[MOTO_UI_BUILDING_POINT_CAPACITY];
    const auto cross = [&](std::uint8_t a, std::uint8_t b, std::uint8_t c) {
        const auto x = static_cast<std::int64_t>(points[b].x - points[a].x);
        const auto y = static_cast<std::int64_t>(points[b].y - points[a].y);
        return x * (points[c].y - points[a].y) - y * (points[c].x - points[a].x);
    };
    std::int64_t area = 0;
    for(std::uint8_t i = 0; i < count; ++i) {
        remaining[i] = i;
        area += cross(0, i, static_cast<std::uint8_t>((i + 1) % count));
    }
    if(area == 0) return 0;
    const int winding = area > 0 ? 1 : -1;
    std::uint16_t written = 0;
    for(int length = count; length >= 3;) {
        bool found = false;
        for(int i = 0; i < length; ++i) {
            const auto a = remaining[(i + length - 1) % length];
            const auto b = remaining[i];
            const auto c = remaining[(i + 1) % length];
            const auto turn = winding * cross(a, b, c);
            if(turn < 0) continue;
            if(turn != 0) {
                bool contains_vertex = false;
                for(int k = 0; k < length; ++k) {
                    const auto q = remaining[k];
                    if(q == a || q == b || q == c) continue;
                    if(winding * cross(a, b, q) >= 0 && winding * cross(b, c, q) >= 0 &&
                       winding * cross(c, a, q) >= 0) {
                        contains_vertex = true;
                        break;
                    }
                }
                if(contains_vertex) continue;
                output[written++] = a;
                output[written++] = b;
                output[written++] = c;
            }
            for(int j = i + 1; j < length; ++j) remaining[j - 1] = remaining[j];
            --length;
            found = true;
            break;
        }
        if(!found) return 0;
    }
    return written;
}

bool apply_building_geometry_frame(bool rebind_lines = true) {
    if(ui.nav_building_point_count < 3 ||
       ui.nav_building_footprint_count == 0) return false;
    bool pixels_changed = false;
    std::size_t packed_index = 0;
    std::size_t triangle_offset = 0;
    for(std::uint8_t footprint_index = 0;
        footprint_index < ui.nav_building_footprint_count;
        ++footprint_index) {
        const moto_ui_building_span_t span =
            ui.nav_building_spans[footprint_index];
        for(std::uint8_t point_index = 0; point_index < span.point_count;
            ++point_index) {
            const std::size_t source = span.first_point_index + point_index;
            const auto [x, y] = map_point(ui.nav_building_x[source], ui.nav_building_y[source]);
            pixels_changed = pixels_changed ||
                ui.nav_building_points[packed_index].x != x ||
                ui.nav_building_points[packed_index].y != y;
            ui.nav_building_points[packed_index++] = {x, y};
        }
        // BLE omits the duplicate closing point; LVGL needs it explicitly.
        const auto closing =
            ui.nav_building_points[packed_index - span.point_count];
        pixels_changed = pixels_changed ||
            ui.nav_building_points[packed_index].x != closing.x ||
            ui.nav_building_points[packed_index].y != closing.y;
        ui.nav_building_points[packed_index] = closing;
        if(rebind_lines) {
            const auto *points = &ui.nav_building_points[packed_index - span.point_count];
            auto &outline = ui.nav_building_lines[footprint_index];
            auto *triangles = &ui.nav_building_triangles[triangle_offset];
            outline.triangles = triangles;
            outline.triangle_index_count = triangulate_footprint(points, span.point_count, triangles);
            triangle_offset += outline.triangle_index_count;
            set_map_polyline_points(ui.nav_buildings[footprint_index], points, span.point_count + 1U);
        }
        ++packed_index;
    }
    return pixels_changed || rebind_lines;
}

void apply_map_view() {
    const float zoom = ui.map_follow_scale * std::exp2(ui.map_zoom_step * 0.5F);
    const float angle = ui.map_angle * static_cast<float>(kPi / 1800.0);
    ui.map_cos = zoom * std::cos(angle);
    ui.map_sin = zoom * std::sin(angle);
    apply_building_geometry_frame(false);
    apply_road_geometry_frame(false);
    apply_route_geometry_frame(false);
    lv_obj_set_pos(ui.nav_marker, px(155) + ui.map_pan_x, px(171) + ui.map_pan_y + ui.map_ahead_y);
    lv_obj_set_style_transform_rotation(ui.nav_marker, ui.map_angle, 0);
    lv_obj_invalidate(ui.nav_map);
}

void reset_map_view() {
    ui.map_pan_x = ui.map_pan_y = ui.map_angle = ui.map_zoom_step = 0;
    apply_map_view();
}

void constrain_map_pan(float zoom) {
    // Leave room to request roads outside the current scene. The limit is a
    // geographic radius, so zooming in does not shrink the browsable area.
    const float ppm = ui.map_projection.pixels_per_meter > 0
                        ? ui.map_projection.pixels_per_meter : 0.57F;
    const float radius = 1200.0F * ppm * zoom;
    const float distance = std::hypot(static_cast<float>(ui.map_pan_x),
                                      static_cast<float>(ui.map_pan_y));
    if(distance > radius) {
        ui.map_pan_x = std::lround(ui.map_pan_x * radius / distance);
        ui.map_pan_y = std::lround(ui.map_pan_y * radius / distance);
    }
}

void change_map_transform(float steps, int rotation) {
    const float new_steps = std::clamp(ui.map_zoom_step + steps, -4.0F, 4.0F);
    const float ratio = std::exp2((new_steps - ui.map_zoom_step) * 0.5F);
    const float angle = rotation * static_cast<float>(kPi / 1800.0);
    const float c = ratio * std::cos(angle), s = ratio * std::sin(angle);
    const int x = ui.map_pan_x, y = ui.map_pan_y;
    ui.map_pan_x = std::lround(c * x - s * y);
    ui.map_pan_y = std::lround(s * x + c * y);
    ui.map_zoom_step = new_steps;
    ui.map_angle = (ui.map_angle + rotation) % 3600;
    constrain_map_pan(ui.map_follow_scale * std::exp2(new_steps * 0.5F));
    apply_map_view();
}

void map_tap(lv_point_t point) {
    if(ui.tap_pending && lv_tick_elaps(ui.last_tap_ms) <= 460 &&
              std::abs(point.x - ui.last_tap.x) <= px(40) &&
              std::abs(point.y - ui.last_tap.y) <= px(40)) {
        reset_map_view();
    } else {
        ui.last_tap = point;
        ui.last_tap_ms = lv_tick_get();
        ui.tap_pending = true;
        return;
    }
    ui.tap_pending = false;
}

void map_touch_event(lv_event_t *event) {
    const auto code = lv_event_get_code(event);
    auto *indev = lv_indev_active();
    if(code == LV_EVENT_PRESS_LOST || !indev || ui.nav_route_point_count < 2) {
        ui.map_owns_touch = false;
        ui.tap_pending = false;
        return;
    }
    lv_point_t point;
    lv_indev_get_point(indev, &point);
    if(code == LV_EVENT_PRESSED) {
        ui.map_owns_touch = true;
        ui.touch_started_ms = ui.map_activity_ms = lv_tick_get();
        ui.map_gesture = MapGesture::Pending;
        ui.touch_left_tap_zone = false;
        ui.touch_start = ui.touch_last = point;
        return;
    }
    if(!ui.map_owns_touch) return;
    const bool released = code == LV_EVENT_RELEASED;
    const int dx = point.x - ui.touch_start.x, dy = point.y - ui.touch_start.y;
    const int ax = std::abs(dx), ay = std::abs(dy);
    const int delta_x = point.x - ui.touch_last.x, delta_y = point.y - ui.touch_last.y;
    const auto elapsed = lv_tick_elaps(ui.touch_started_ms);
    ui.map_activity_ms = lv_tick_get();
    if(ui.map_gesture == MapGesture::Pending) {
        // Defer a horizontal drag briefly so a glove swipe can commit the page
        // without first shifting the map. The lower HUD also accepts slow swipes.
        const bool horizontal = ax > ay * 1.4F;
        const bool page_swipe = horizontal && ax >= px(50) &&
                                (elapsed <= 300 || ui.touch_start.y >= px(280));
        if(page_swipe) {
            ui.map_owns_touch = ui.tap_pending = false;
            step_page(dx < 0, indev);
            return;
        }
        if(ax > px(9) || ay > px(9)) ui.touch_left_tap_zone = true;
        if(!ui.touch_left_tap_zone && elapsed >= 350 && ui.touch_start.y < px(280)) {
            ui.map_gesture = MapGesture::Hold;
            ui.tap_pending = false;
            ui.touch_last = point;
        } else if(ui.touch_left_tap_zone &&
                  (released || !horizontal || (elapsed > 300 && ui.touch_start.y < px(280)))) {
            ui.map_gesture = MapGesture::Pan;
            ui.tap_pending = false;
        }
    }
    if(ui.map_gesture == MapGesture::Hold && std::max(ax, ay) >= px(12))
        ui.map_gesture = ay >= ax ? MapGesture::Zoom : MapGesture::Rotate;

    if(ui.map_gesture == MapGesture::Pan) {
        if(delta_x || delta_y) {
            ui.map_pan_x += delta_x;
            ui.map_pan_y += delta_y;
            constrain_map_pan(ui.map_follow_scale * std::exp2(ui.map_zoom_step * 0.5F));
            apply_map_view();
        }
        ui.touch_last = point;
    } else if(ui.map_gesture == MapGesture::Zoom || ui.map_gesture == MapGesture::Rotate) {
        if(ui.map_gesture == MapGesture::Zoom && delta_y)
            change_map_transform(-static_cast<float>(delta_y) / px(50), 0);
        if(ui.map_gesture == MapGesture::Rotate && delta_x)
            change_map_transform(0, delta_x * 8);
        ui.touch_last = point;
    }
    if(released) {
        ui.map_owns_touch = false;
        if(!ui.touch_left_tap_zone && ui.map_gesture == MapGesture::Pending) map_tap(point);
    }
}

void install_map_touch(lv_obj_t *object) {
    lv_obj_add_flag(object, LV_OBJ_FLAG_PRESS_LOCK);
    for(auto code : {LV_EVENT_PRESSED, LV_EVENT_PRESSING, LV_EVENT_RELEASED, LV_EVENT_PRESS_LOST})
        lv_obj_add_event_cb(object, map_touch_event, code, nullptr);
}

bool manual_map_view() {
    return ui.map_pan_x || ui.map_pan_y || ui.map_angle || ui.map_zoom_step;
}

void update_phone_focus(bool browsing) {
    if(!ui.focus_callback || lv_tick_elaps(ui.focus_attempt_at) < 650) return;
    const auto& projection = ui.map_projection;
    const float norm = ui.map_cos * ui.map_cos + ui.map_sin * ui.map_sin;
    const float min_offset = 100.0F * projection.pixels_per_meter;
    const float offset2 = static_cast<float>(ui.map_pan_x) * ui.map_pan_x +
                          static_cast<float>(ui.map_pan_y) * ui.map_pan_y;
    if(!browsing || projection.pixels_per_meter <= 0 || offset2 < min_offset * min_offset * norm) {
        if(ui.phone_browsing) {
            ui.focus_attempt_at = lv_tick_get();
            if(ui.focus_callback(false, 0, 0, ui.focus_context)) ui.phone_browsing = false;
        }
        return;
    }
    std::int32_t latitude, longitude;
    if(!moto::ui::browse_point(projection, -ui.map_pan_x, -ui.map_pan_y,
                               ui.map_cos, ui.map_sin, latitude, longitude)) return;
    const float dx = (static_cast<double>(longitude) - ui.last_focus_longitude) *
                     projection.cos_latitude * 0.111195;
    const float dy = (static_cast<double>(latitude) - ui.last_focus_latitude) * 0.111195;
    if(ui.phone_browsing && dx * dx + dy * dy < 80.0F * 80.0F) return;
    ui.focus_attempt_at = lv_tick_get();
    if(ui.focus_callback(true, latitude, longitude, ui.focus_context)) {
        ui.phone_browsing = true;
        ui.last_focus_latitude = latitude;
        ui.last_focus_longitude = longitude;
    }
}

void update_follow_camera() {
    const bool guiding = ui.page == MOTO_UI_PAGE_NAVIGATION && ui.nav_route_point_count >= 2;
    if(manual_map_view() && (!guiding ||
       (!ui.map_owns_touch && lv_tick_elaps(ui.map_activity_ms) >= (ui.moving_fix ? 2500U : 8000U))))
        reset_map_view();
    update_phone_focus(guiding && manual_map_view());
    if(!guiding || manual_map_view() || ui.map_owns_touch) return;
    const int target_y = std::lround(MOTO_UI_CANVAS_HEIGHT * ui.follow_target.ahead);
    const float delta = ui.follow_target.scale - ui.map_follow_scale;
    if(std::abs(delta) < 0.001F && target_y == ui.map_ahead_y) return;
    if(ui.reduce_motion || std::abs(delta) < 0.01F) ui.map_follow_scale = ui.follow_target.scale;
    else ui.map_follow_scale += delta * 0.15F;
    if(ui.reduce_motion) ui.map_ahead_y = target_y;
    else ui.map_ahead_y += std::clamp(target_y - ui.map_ahead_y, -2, 2);
    apply_map_view();
}

void route_motion_tick(lv_timer_t *) {
    update_follow_camera();
    if(ui.nav_route_target_count < 2 || ui.nav_route_point_count < 2) return;
    // 0.39 at 25 ms has approximately the same smoothing time constant as
    // the old 0.56 at 40 ms, but supplies smaller and more frequent steps.
    // Screen coordinates need subpixel precision, not geographic doubles.
    // Float uses the ESP32-S3 FPU for every point in this 40 Hz hot loop.
    const float blend = ui.reduce_motion ? 1.0F : 0.39F;
    bool route_moved = false;
    for(std::uint8_t i = 0; i < ui.nav_route_point_count; ++i) {
        const float dx = ui.nav_route_target_x[i] - ui.nav_route_x[i];
        const float dy = ui.nav_route_target_y[i] - ui.nav_route_y[i];
        if(std::abs(dx) < 0.08F && std::abs(dy) < 0.08F) {
            ui.nav_route_x[i] = ui.nav_route_target_x[i];
            ui.nav_route_y[i] = ui.nav_route_target_y[i];
            continue;
        }
        ui.nav_route_x[i] += dx * blend;
        ui.nav_route_y[i] += dy * blend;
        route_moved = true;
    }
    bool roads_moved = false;
    for(std::uint8_t i = 0; i < ui.nav_road_point_count; ++i) {
        const float dx = ui.nav_road_target_x[i] - ui.nav_road_x[i];
        const float dy = ui.nav_road_target_y[i] - ui.nav_road_y[i];
        if(std::abs(dx) < 0.08F && std::abs(dy) < 0.08F) {
            ui.nav_road_x[i] = ui.nav_road_target_x[i];
            ui.nav_road_y[i] = ui.nav_road_target_y[i];
            continue;
        }
        ui.nav_road_x[i] += dx * blend;
        ui.nav_road_y[i] += dy * blend;
        roads_moved = true;
    }
    bool buildings_moved = false;
    for(std::uint8_t i = 0; i < ui.nav_building_point_count; ++i) {
        const float dx = ui.nav_building_target_x[i] - ui.nav_building_x[i];
        const float dy = ui.nav_building_target_y[i] - ui.nav_building_y[i];
        if(std::abs(dx) < 0.08F && std::abs(dy) < 0.08F) {
            ui.nav_building_x[i] = ui.nav_building_target_x[i];
            ui.nav_building_y[i] = ui.nav_building_target_y[i];
            continue;
        }
        ui.nav_building_x[i] += dx * blend;
        ui.nav_building_y[i] += dy * blend;
        buildings_moved = true;
    }
    // The line objects retain pointers to the mutable point arrays. Ordinary
    // animation therefore only changes those arrays and invalidates the one
    // common map layer. Rebinding every road/building used to invalidate the
    // same 466x232 region dozens of times per frame.
    bool pixels_changed = false;
    if(buildings_moved) {
        pixels_changed = apply_building_geometry_frame(false) || pixels_changed;
    }
    if(roads_moved) {
        pixels_changed = apply_road_geometry_frame(false) || pixels_changed;
    }
    if(route_moved) {
        pixels_changed = apply_route_geometry_frame(false) || pixels_changed;
    }
    if(pixels_changed) lv_obj_invalidate(ui.nav_map);
}

void update_road_geometry(const moto_ui_state_t *state) {
    const std::uint8_t point_count = std::min<std::uint8_t>(
        state->road_point_count, MOTO_UI_ROAD_POINT_CAPACITY);
    const std::uint8_t polyline_count = std::min<std::uint8_t>(
        state->road_polyline_count, MOTO_UI_ROAD_POLYLINE_CAPACITY);
    if(point_count < 2 || polyline_count == 0) {
        if(ui.nav_road_polyline_count != 0) {
            ui.labels_dirty = true;
            lv_obj_invalidate(ui.nav_map);
        }
        ui.nav_road_point_count = 0;
        ui.nav_road_polyline_count = 0;
        ui.nav_road_scene_revision = state->map_scene_revision;
        for(lv_obj_t *road : ui.nav_roads) {
            lv_obj_add_flag(road, LV_OBJ_FLAG_HIDDEN);
        }
        return;
    }

    bool spans_changed =
        ui.nav_road_scene_revision != state->map_scene_revision ||
        ui.nav_road_point_count != point_count ||
        ui.nav_road_polyline_count != polyline_count;
    for(std::uint8_t i = 0; i < point_count; ++i) {
        ui.nav_road_target_x[i] = state->road_points[i].x;
        ui.nav_road_target_y[i] = state->road_points[i].y;
    }
    for(std::uint8_t i = 0; i < polyline_count; ++i) {
        const moto_ui_polyline_span_t next = state->road_polylines[i];
        spans_changed = spans_changed ||
                        ui.nav_road_spans[i].first_point_index !=
                            next.first_point_index ||
                        ui.nav_road_spans[i].point_count != next.point_count ||
                        ui.nav_road_spans[i].road_class != next.road_class ||
                        std::strcmp(ui.nav_road_spans[i].name, next.name) != 0 ||
                        std::strcmp(ui.nav_road_spans[i].forward_lanes, next.forward_lanes) != 0 ||
                        std::strcmp(ui.nav_road_spans[i].backward_lanes, next.backward_lanes) != 0;
        ui.nav_road_spans[i] = next;
    }

    // A wide point can move more than 96 px during a perfectly ordinary fast
    // yaw. Treating screen-space distance as a route replacement made the
    // whole map jump. Only topology/revision changes snap; motion interpolates.
    const bool snap = spans_changed || ui.reduce_motion;
    ui.nav_road_point_count = point_count;
    ui.nav_road_polyline_count = polyline_count;
    ui.nav_road_scene_revision = state->map_scene_revision;
    if(snap) {
        for(std::uint8_t i = 0; i < point_count; ++i) {
            ui.nav_road_x[i] = ui.nav_road_target_x[i];
            ui.nav_road_y[i] = ui.nav_road_target_y[i];
        }
    }
    if(spans_changed) {
        for(std::uint8_t i = 0; i < MOTO_UI_ROAD_POLYLINE_CAPACITY; ++i) {
            if(i < polyline_count) {
                const std::uint8_t road_class = ui.nav_road_spans[i].road_class;
                const bool major = road_class <= 2U;
                const bool service = road_class >= 4U;
                lv_obj_set_style_line_width(
                    ui.nav_roads[i], px(major ? 4 : (service ? 2 : 3)), 0);
                lv_obj_set_style_line_color(
                    ui.nav_roads[i],
                    major ? kRoadMajor : (service ? kRoadMinor : kRoadGray), 0);
                lv_obj_remove_flag(ui.nav_roads[i], LV_OBJ_FLAG_HIDDEN);
            } else {
                lv_obj_add_flag(ui.nav_roads[i], LV_OBJ_FLAG_HIDDEN);
            }
        }
    }
    if(snap && apply_road_geometry_frame()) lv_obj_invalidate(ui.nav_map);
}


void update_building_geometry(const moto_ui_state_t *state) {
    const std::uint8_t point_count = std::min<std::uint8_t>(
        state->building_point_count, MOTO_UI_BUILDING_POINT_CAPACITY);
    const std::uint8_t footprint_count = std::min<std::uint8_t>(
        state->building_footprint_count,
        MOTO_UI_BUILDING_FOOTPRINT_CAPACITY);
    if(point_count < 3 || footprint_count == 0) {
        ui.nav_building_point_count = 0;
        ui.nav_building_footprint_count = 0;
        ui.nav_building_scene_revision = state->map_scene_revision;
        for(lv_obj_t *building : ui.nav_buildings) {
            lv_obj_add_flag(building, LV_OBJ_FLAG_HIDDEN);
        }
        return;
    }

    bool spans_changed =
        ui.nav_building_scene_revision != state->map_scene_revision ||
        ui.nav_building_point_count != point_count ||
        ui.nav_building_footprint_count != footprint_count;
    for(std::uint8_t i = 0; i < point_count; ++i) {
        ui.nav_building_target_x[i] = state->building_points[i].x;
        ui.nav_building_target_y[i] = state->building_points[i].y;
    }
    for(std::uint8_t i = 0; i < footprint_count; ++i) {
        const moto_ui_building_span_t next = state->building_footprints[i];
        spans_changed = spans_changed ||
                        ui.nav_building_spans[i].first_point_index !=
                            next.first_point_index ||
                        ui.nav_building_spans[i].point_count !=
                            next.point_count ||
                        ui.nav_building_spans[i].building_class !=
                            next.building_class;
        ui.nav_building_spans[i] = next;
    }

    const bool snap = spans_changed || ui.reduce_motion;
    ui.nav_building_point_count = point_count;
    ui.nav_building_footprint_count = footprint_count;
    ui.nav_building_scene_revision = state->map_scene_revision;
    if(snap) {
        for(std::uint8_t i = 0; i < point_count; ++i) {
            ui.nav_building_x[i] = ui.nav_building_target_x[i];
            ui.nav_building_y[i] = ui.nav_building_target_y[i];
        }
    }
    if(spans_changed) {
        for(std::uint8_t i = 0;
            i < MOTO_UI_BUILDING_FOOTPRINT_CAPACITY; ++i) {
            if(i < footprint_count) {
                const bool landmark =
                    ui.nav_building_spans[i].building_class == 1U;
                lv_obj_set_style_line_color(
                    ui.nav_buildings[i],
                    landmark ? kBuildingLandmark : kBuildingGray, 0);
                lv_obj_set_style_bg_color(ui.nav_buildings[i],
                    landmark ? kBuildingLandmarkFill : kBuildingFill, 0);
                lv_obj_set_style_line_width(ui.nav_buildings[i], px(1), 0);
                lv_obj_remove_flag(ui.nav_buildings[i], LV_OBJ_FLAG_HIDDEN);
            } else {
                lv_obj_add_flag(ui.nav_buildings[i], LV_OBJ_FLAG_HIDDEN);
            }
        }
    }
    if(snap) apply_building_geometry_frame();
}

void update_route_geometry(const moto_ui_state_t *state) {
    ui.map_projection = state->map_projection;
    const std::uint8_t count = std::min<std::uint8_t>(
        state->route_point_count, MOTO_UI_ROUTE_POINT_CAPACITY);
    if((count < 2 || state->route_identity != ui.nav_route_identity) &&
       (ui.map_pan_x || ui.map_pan_y || ui.map_angle || ui.map_zoom_step))
        reset_map_view();
    if(count < 2) {
        ui.nav_route_point_count = 0;
        ui.nav_route_target_count = 0;
        ui.nav_route_identity = state->route_identity;
        ui.nav_route_generation = state->route_generation;
        lv_obj_add_flag(ui.nav_route_shadow, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(ui.nav_route, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(ui.nav_marker, LV_OBJ_FLAG_HIDDEN);
        return;
    }

    for(std::uint8_t i = 0; i < count; ++i) {
        ui.nav_route_target_x[i] = state->route_points[i].x;
        ui.nav_route_target_y[i] = state->route_points[i].y;
    }

    // A new route or a wholesale reroute should appear immediately. Ordinary
    // GNSS/IMU updates are blended at 40 Hz so the road glides under the fixed
    // rider marker instead of jumping from one phone fix to the next.
    const bool snap = ui.nav_route_identity != state->route_identity ||
                      ui.nav_route_generation != state->route_generation ||
                      ui.nav_route_point_count != count || ui.reduce_motion;
    ui.nav_route_target_count = count;
    ui.nav_route_point_count = count;
    ui.nav_route_identity = state->route_identity;
    ui.nav_route_generation = state->route_generation;
    if(snap) {
        for(std::uint8_t i = 0; i < count; ++i) {
            ui.nav_route_x[i] = ui.nav_route_target_x[i];
            ui.nav_route_y[i] = ui.nav_route_target_y[i];
        }
    }

    lv_obj_remove_flag(ui.nav_route_shadow, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(ui.nav_route, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(ui.nav_marker, LV_OBJ_FLAG_HIDDEN);
    if(snap) apply_route_geometry_frame();
}

lv_point_precise_t arrow_base(const lv_point_precise_t& previous,
                              const lv_point_precise_t& tip,
                              double head_length = px(24.0)) {
    const double dx = static_cast<double>(tip.x - previous.x);
    const double dy = static_cast<double>(tip.y - previous.y);
    const double length = std::max(1.0, std::hypot(dx, dy));
    const double ux = dx / length;
    const double uy = dy / length;
    return {
        static_cast<lv_value_precise_t>(tip.x - ux * head_length),
        static_cast<lv_value_precise_t>(tip.y - uy * head_length),
    };
}

void draw_arrowhead(lv_layer_t *layer, const lv_area_t& area,
                    const lv_point_precise_t& previous,
                    const lv_point_precise_t& tip) {
    const double dx = static_cast<double>(tip.x - previous.x);
    const double dy = static_cast<double>(tip.y - previous.y);
    const double length = std::max(1.0, std::hypot(dx, dy));
    const double ux = dx / length;
    const double uy = dy / length;
    const auto base = arrow_base(previous, tip);
    const double wing = px(18.0);

    lv_draw_triangle_dsc_t triangle;
    lv_draw_triangle_dsc_init(&triangle);
    triangle.color = kWhite;
    triangle.opa = LV_OPA_COVER;
    triangle.p[0] = {
        static_cast<lv_value_precise_t>(area.x1 + tip.x),
        static_cast<lv_value_precise_t>(area.y1 + tip.y),
    };
    triangle.p[1] = {
        static_cast<lv_value_precise_t>(area.x1 + base.x - uy * wing),
        static_cast<lv_value_precise_t>(area.y1 + base.y + ux * wing),
    };
    triangle.p[2] = {
        static_cast<lv_value_precise_t>(area.x1 + base.x + uy * wing),
        static_cast<lv_value_precise_t>(area.y1 + base.y - ux * wing),
    };
    lv_draw_triangle(layer, &triangle);
}

void draw_maneuver_icon(lv_event_t *event) {
    lv_obj_t *object = lv_event_get_target_obj(event);
    lv_area_t area;
    lv_obj_get_coords(object, &area);
    lv_layer_t *layer = lv_event_get_layer(event);

    lv_point_precise_t points[8]{};
    int count = 0;
    switch(ui.nav_maneuver_type) {
        case MOTO_MANEUVER_RIGHT:
            points[0] = {px(34), px(102)};
            points[1] = {px(34), px(63)};
            points[2] = {px(55), px(42)};
            points[3] = {px(105), px(42)};
            count = 4;
            break;
        case MOTO_MANEUVER_LEFT:
            points[0] = {px(82), px(102)};
            points[1] = {px(82), px(63)};
            points[2] = {px(61), px(42)};
            points[3] = {px(11), px(42)};
            count = 4;
            break;
        case MOTO_MANEUVER_SLIGHT_RIGHT:
            points[0] = {px(36), px(102)};
            points[1] = {px(36), px(72)};
            points[2] = {px(96), px(12)};
            count = 3;
            break;
        case MOTO_MANEUVER_SLIGHT_LEFT:
            points[0] = {px(80), px(102)};
            points[1] = {px(80), px(72)};
            points[2] = {px(20), px(12)};
            count = 3;
            break;
        case MOTO_MANEUVER_UTURN:
            points[0] = {px(88), px(102)};
            points[1] = {px(88), px(50)};
            points[2] = {px(82), px(33)};
            points[3] = {px(69), px(23)};
            points[4] = {px(51), px(20)};
            points[5] = {px(34), px(27)};
            points[6] = {px(25), px(43)};
            points[7] = {px(25), px(84)};
            count = 8;
            break;
        case MOTO_MANEUVER_ROUNDABOUT: {
            lv_draw_line_dsc_t stem;
            lv_draw_line_dsc_init(&stem);
            stem.color = kWhite;
            stem.width = px(11);
            stem.round_start = 1;
            stem.round_end = 1;
            stem.p1 = {static_cast<lv_value_precise_t>(area.x1 + px(58)),
                       static_cast<lv_value_precise_t>(area.y1 + px(101))};
            stem.p2 = {static_cast<lv_value_precise_t>(area.x1 + px(58)),
                       static_cast<lv_value_precise_t>(area.y1 + px(79))};
            lv_draw_line(layer, &stem);

            lv_draw_arc_dsc_t circle;
            lv_draw_arc_dsc_init(&circle);
            circle.color = kWhite;
            circle.width = px(11);
            circle.rounded = 1;
            circle.center = {
                static_cast<int32_t>(area.x1 + px(58)),
                static_cast<int32_t>(area.y1 + px(53)),
            };
            circle.radius = px(27);
            circle.start_angle = 86;
            circle.end_angle = 326;
            lv_draw_arc(layer, &circle);

            const lv_point_precise_t previous = {px(69), px(24)};
            const lv_point_precise_t tip = {px(86), px(36)};
            draw_arrowhead(layer, area, previous, tip);
            return;
        }
        case MOTO_MANEUVER_ARRIVE: {
            lv_draw_line_dsc_t pole;
            lv_draw_line_dsc_init(&pole);
            pole.color = kWhite;
            pole.width = px(11);
            pole.round_start = 1;
            pole.round_end = 1;
            pole.p1 = {static_cast<lv_value_precise_t>(area.x1 + px(42)),
                       static_cast<lv_value_precise_t>(area.y1 + px(101))};
            pole.p2 = {static_cast<lv_value_precise_t>(area.x1 + px(42)),
                       static_cast<lv_value_precise_t>(area.y1 + px(17))};
            lv_draw_line(layer, &pole);

            lv_draw_triangle_dsc_t flag;
            lv_draw_triangle_dsc_init(&flag);
            flag.color = kWhite;
            flag.opa = LV_OPA_COVER;
            flag.p[0] = {
                static_cast<lv_value_precise_t>(area.x1 + px(46)),
                static_cast<lv_value_precise_t>(area.y1 + px(20)),
            };
            flag.p[1] = {
                static_cast<lv_value_precise_t>(area.x1 + px(102)),
                static_cast<lv_value_precise_t>(area.y1 + px(39)),
            };
            flag.p[2] = {
                static_cast<lv_value_precise_t>(area.x1 + px(46)),
                static_cast<lv_value_precise_t>(area.y1 + px(58)),
            };
            lv_draw_triangle(layer, &flag);
            return;
        }
        case MOTO_MANEUVER_STRAIGHT:
        default:
            points[0] = {px(58), px(103)};
            points[1] = {px(58), px(10)};
            count = 2;
            break;
    }

    lv_point_precise_t absolute[8]{};
    const lv_point_precise_t base = arrow_base(points[count - 2],
                                                points[count - 1]);
    for(int i = 0; i < count; ++i) {
        const lv_point_precise_t point = i == count - 1 ? base : points[i];
        absolute[i] = {
            static_cast<lv_value_precise_t>(area.x1 + point.x),
            static_cast<lv_value_precise_t>(area.y1 + point.y),
        };
    }
    lv_draw_line_dsc_t line;
    lv_draw_line_dsc_init(&line);
    line.color = kWhite;
    line.width = px(12);
    line.round_start = 1;
    line.round_end = 1;
    line.points = absolute;
    line.point_cnt = count;
    lv_draw_line(layer, &line);
    draw_arrowhead(layer, area, points[count - 2], points[count - 1]);
}

void update_maneuver(moto_maneuver_t maneuver) {
    if(ui.nav_maneuver_type == maneuver) return;
    ui.nav_maneuver_type = maneuver;
    lv_obj_invalidate(ui.nav_maneuver);
}

void draw_segment(lv_layer_t *layer, lv_color_t color, int width,
                  lv_opa_t opacity, const lv_point_precise_t *points,
                  int count) {
    lv_draw_line_dsc_t line;
    lv_draw_line_dsc_init(&line);
    line.color = color;
    line.width = width;
    line.opa = opacity;
    line.round_start = 1;
    line.round_end = 1;
    // LVGL's descriptor predates const-correct polyline inputs; the draw task
    // only reads the points for the duration of this call.
    line.points = const_cast<lv_point_precise_t *>(points);
    line.point_cnt = count;
    lv_draw_line(layer, &line);
}

void draw_disc(lv_layer_t *layer, int x, int y, int diameter,
               lv_color_t color, lv_opa_t opacity) {
    lv_draw_rect_dsc_t disc;
    lv_draw_rect_dsc_init(&disc);
    disc.radius = LV_RADIUS_CIRCLE;
    disc.bg_color = color;
    disc.bg_opa = opacity;
    disc.border_opa = LV_OPA_TRANSP;
    const lv_area_t area = {
        x - diameter / 2,
        y - diameter / 2,
        x + diameter / 2,
        y + diameter / 2,
    };
    lv_draw_rect(layer, &disc, &area);
}

void draw_pairing_devices(lv_layer_t *layer, const lv_area_t &area, bool connecting) {
    const auto at = [&area](int x, int y) -> lv_point_precise_t {
        return {area.x1 + px(x), area.y1 + px(y)};
    };

    // The round instrument and the phone sit on the same optical axis.
    const auto dial = at(31, 74);
    draw_disc(layer, dial.x, dial.y, px(54), kSoft, LV_OPA_COVER);
    draw_disc(layer, dial.x, dial.y, px(50), kGraphite, LV_OPA_COVER);
    draw_disc(layer, dial.x, dial.y, px(43), kBlack, LV_OPA_COVER);
    const lv_point_precise_t pointer[] = {at(23, 82), at(31, 62), at(39, 82), at(31, 78), at(23, 82)};
    draw_segment(layer, kWhite, px(2), LV_OPA_COVER, pointer, 5);

    lv_draw_rect_dsc_t frame;
    lv_draw_rect_dsc_init(&frame);
    frame.radius = px(7);
    frame.bg_color = kBlack;
    frame.border_color = kWhite;
    frame.border_width = px(2);
    const lv_area_t phone = {area.x1 + px(102), area.y1 + px(40),
                             area.x1 + px(138), area.y1 + px(107)};
    lv_draw_rect(layer, &frame, &phone);
    const lv_point_precise_t receiver[] = {at(117, 46), at(123, 46)};
    const lv_point_precise_t home[] = {at(115, 101), at(125, 101)};
    draw_segment(layer, kSoft, px(2), LV_OPA_COVER, receiver, 2);
    draw_segment(layer, kSoft, px(2), LV_OPA_COVER, home, 2);

    for(int i = 0; i < 3; ++i) {
        // The central discovers the peripheral. Light moves from the phone
        // toward the dial only during the handshake; waiting stays still.
        const auto dot = at(68 + i * 11, 74);
        const double wave = std::cos((ui.lifecycle_phase_deg + 100 * i) * kPi / 180.0);
        const auto opacity = static_cast<lv_opa_t>(connecting ? 158 + 85 * wave : 200);
        draw_disc(layer, dot.x, dot.y, px(3), kIce, opacity);
    }
}

void draw_connection_symbol(lv_event_t *event) {
    lv_obj_t *object = lv_event_get_target_obj(event);
    lv_area_t area;
    lv_obj_get_coords(object, &area);
    lv_layer_t *layer = lv_event_get_layer(event);
    const int center_x = area.x1 + px(75);
    const int center_y = area.y1 + px(73);
    const double phase = ui.lifecycle_phase_deg * kPi / 180.0;

    if(ui.lifecycle_visual == LifecycleVisual::Connected) {
        const int pulse = static_cast<int>(px(67) +
            std::lround((std::sin(phase) + 1.0) * px(3.0)));
        lv_draw_arc_dsc_t halo;
        lv_draw_arc_dsc_init(&halo);
        halo.color = kGreen;
        halo.width = px(3);
        halo.opa = LV_OPA_50;
        halo.rounded = 1;
        halo.center = {center_x, center_y};
        halo.radius = pulse;
        halo.start_angle = 0;
        halo.end_angle = 360;
        lv_draw_arc(layer, &halo);
        draw_disc(layer, center_x, center_y, px(92), kGreen, LV_OPA_COVER);
        const lv_point_precise_t check[] = {
            {static_cast<lv_value_precise_t>(area.x1 + px(53)),
             static_cast<lv_value_precise_t>(area.y1 + px(74))},
            {static_cast<lv_value_precise_t>(area.x1 + px(69)),
             static_cast<lv_value_precise_t>(area.y1 + px(89))},
            {static_cast<lv_value_precise_t>(area.x1 + px(99)),
             static_cast<lv_value_precise_t>(area.y1 + px(55))},
        };
        draw_segment(layer, kBlack, px(9), LV_OPA_COVER, check, 3);
        return;
    }

    if(ui.lifecycle_visual == LifecycleVisual::Ready ||
       ui.lifecycle_visual == LifecycleVisual::Planning) {
        const lv_point_precise_t route[] = {
            {static_cast<lv_value_precise_t>(area.x1 + px(34)),
             static_cast<lv_value_precise_t>(area.y1 + px(113))},
            {static_cast<lv_value_precise_t>(area.x1 + px(50)),
             static_cast<lv_value_precise_t>(area.y1 + px(91))},
            {static_cast<lv_value_precise_t>(area.x1 + px(80)),
             static_cast<lv_value_precise_t>(area.y1 + px(98))},
            {static_cast<lv_value_precise_t>(area.x1 + px(111)),
             static_cast<lv_value_precise_t>(area.y1 + px(48))},
        };
        draw_segment(layer, kGraphite, px(12), LV_OPA_COVER, route, 4);
        draw_segment(layer, kWhite, px(5), LV_OPA_COVER, route, 4);
        draw_disc(layer, route[0].x, route[0].y, px(16), kWhite,
                  LV_OPA_COVER);

        lv_draw_arc_dsc_t pin;
        lv_draw_arc_dsc_init(&pin);
        pin.color = kWhite;
        pin.width = px(5);
        pin.opa = LV_OPA_COVER;
        pin.rounded = 1;
        pin.center = {route[3].x, route[3].y};
        pin.radius = px(13);
        pin.start_angle = 0;
        pin.end_angle = 360;
        lv_draw_arc(layer, &pin);
        draw_disc(layer, route[3].x, route[3].y, px(7), kWhite,
                  LV_OPA_COVER);

        if(ui.lifecycle_visual == LifecycleVisual::Planning) {
            // A single travelling bead communicates progress without a
            // processor-heavy full-screen animation.
            const double t =
                static_cast<double>(ui.lifecycle_phase_deg % 120U) / 120.0;
            const int segment = std::min(2, static_cast<int>(t * 3.0));
            const double local = t * 3.0 - segment;
            const int x = static_cast<int>(std::lround(
                route[segment].x +
                (route[segment + 1].x - route[segment].x) * local));
            const int y = static_cast<int>(std::lround(
                route[segment].y +
                (route[segment + 1].y - route[segment].y) * local));
            draw_disc(layer, x, y, px(12), kWhite, LV_OPA_COVER);
        } else {
            const lv_opa_t ready_opa = static_cast<lv_opa_t>(
                150 + std::lround((std::sin(phase) + 1.0) * 40.0));
            draw_disc(layer, route[0].x, route[0].y, px(25), kWhite,
                      ready_opa);
        }
        return;
    }

    draw_pairing_devices(layer, area, ui.lifecycle_visual == LifecycleVisual::PhoneConnecting);
}

void set_layer_opacity(void *object, int32_t opacity) {
    lv_obj_set_style_opa(static_cast<lv_obj_t *>(object), opacity, 0);
}

void apply_lifecycle_content(LifecycleVisual visual) {
    ui.lifecycle_visual = visual;
    const char *title = "";
    const char *subtitle = "";
    lv_color_t title_color = kWhite;
    switch(visual) {
        case LifecycleVisual::PhoneOffline:
            title = "Waiting for phone";
            subtitle = "请打开手机应用";
            break;
        case LifecycleVisual::PhoneConnecting:
            title = "Connecting";
            subtitle = "正在建立连接";
            break;
        case LifecycleVisual::Connected:
            title = "Connected";
            subtitle = "连接成功";
            title_color = kGreen;
            break;
        case LifecycleVisual::Ready:
            title = "Ready to ride";
            subtitle = "请在手机选择目的地";
            break;
        case LifecycleVisual::Planning:
            title = "Building route";
            subtitle = "正在规划路线";
            break;
        case LifecycleVisual::Hidden:
            break;
    }
    lv_label_set_text(ui.nav_lifecycle_title, title);
    lv_label_set_text(ui.nav_lifecycle_subtitle, subtitle);
    lv_obj_set_style_text_color(ui.nav_lifecycle_title, title_color, 0);
    lv_obj_set_style_text_color(ui.nav_lifecycle_subtitle,
                                visual == LifecycleVisual::Connected
                                    ? kGreen : kSoft,
                                0);
    lv_obj_invalidate(ui.nav_lifecycle_symbol);
}

void lifecycle_fade_in();

void lifecycle_fade_out_complete(lv_anim_t *) {
    if(ui.nav_lifecycle == nullptr) return;
    if(ui.lifecycle_target == LifecycleVisual::Hidden) {
        ui.lifecycle_visual = LifecycleVisual::Hidden;
        lv_obj_add_flag(ui.nav_lifecycle, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_style_opa(ui.nav_lifecycle, LV_OPA_COVER, 0);
        return;
    }
    apply_lifecycle_content(ui.lifecycle_target);
    lifecycle_fade_in();
}

void lifecycle_fade_in() {
    lv_obj_remove_flag(ui.nav_lifecycle, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_style_opa(ui.nav_lifecycle, LV_OPA_TRANSP, 0);
    lv_anim_t fade;
    lv_anim_init(&fade);
    lv_anim_set_var(&fade, ui.nav_lifecycle);
    lv_anim_set_exec_cb(&fade, set_layer_opacity);
    lv_anim_set_values(&fade, LV_OPA_TRANSP, LV_OPA_COVER);
    lv_anim_set_duration(&fade, 220);
    lv_anim_set_path_cb(&fade, lv_anim_path_ease_out);
    lv_anim_start(&fade);
}

void transition_lifecycle(LifecycleVisual next) {
    if(ui.nav_lifecycle == nullptr) return;
    if(next == ui.lifecycle_target &&
       (next == ui.lifecycle_visual ||
        lv_obj_has_flag(ui.nav_lifecycle, LV_OBJ_FLAG_HIDDEN))) {
        return;
    }
    ui.lifecycle_target = next;
    lv_anim_delete(ui.nav_lifecycle, set_layer_opacity);
    if(ui.reduce_motion) {
        if(next == LifecycleVisual::Hidden) {
            ui.lifecycle_visual = LifecycleVisual::Hidden;
            lv_obj_add_flag(ui.nav_lifecycle, LV_OBJ_FLAG_HIDDEN);
        } else {
            apply_lifecycle_content(next);
            lv_obj_remove_flag(ui.nav_lifecycle, LV_OBJ_FLAG_HIDDEN);
            lv_obj_set_style_opa(ui.nav_lifecycle, LV_OPA_COVER, 0);
        }
        return;
    }
    if(ui.lifecycle_visual == LifecycleVisual::Hidden ||
       lv_obj_has_flag(ui.nav_lifecycle, LV_OBJ_FLAG_HIDDEN)) {
        if(next == LifecycleVisual::Hidden) return;
        apply_lifecycle_content(next);
        lifecycle_fade_in();
        return;
    }

    lv_anim_t fade;
    lv_anim_init(&fade);
    lv_anim_set_var(&fade, ui.nav_lifecycle);
    lv_anim_set_exec_cb(&fade, set_layer_opacity);
    lv_anim_set_values(&fade,
                       lv_obj_get_style_opa(ui.nav_lifecycle, LV_PART_MAIN),
                       LV_OPA_TRANSP);
    lv_anim_set_duration(&fade, 140);
    lv_anim_set_path_cb(&fade, lv_anim_path_ease_in);
    lv_anim_set_completed_cb(&fade, lifecycle_fade_out_complete);
    lv_anim_start(&fade);
}

LifecycleVisual desired_lifecycle_visual() {
    if(ui.demo_active) {
        return LifecycleVisual::Hidden;
    }
    if(ui.phone_connection == MOTO_UI_PHONE_OFFLINE) {
        return LifecycleVisual::PhoneOffline;
    }
    if(ui.phone_connection == MOTO_UI_PHONE_CONNECTING) {
        return LifecycleVisual::PhoneConnecting;
    }
    if(ui.lifecycle_success_active) {
        return LifecycleVisual::Connected;
    }
    if(ui.navigation_has_guidance) {
        return LifecycleVisual::Hidden;
    }
    if(ui.navigation_route_request_in_flight) {
        return LifecycleVisual::Planning;
    }
    return LifecycleVisual::Ready;
}

void refresh_lifecycle() {
    transition_lifecycle(desired_lifecycle_visual());
}

void lifecycle_tick(lv_timer_t *) {
    if(ui.reduce_motion || ui.nav_lifecycle_symbol == nullptr ||
       ui.lifecycle_visual == LifecycleVisual::Hidden ||
       ui.lifecycle_visual == LifecycleVisual::PhoneOffline || ui.page != MOTO_UI_PAGE_NAVIGATION) {
        return;
    }
    const std::uint16_t step =
        ui.lifecycle_visual == LifecycleVisual::PhoneConnecting ? 9U : 5U;
    ui.lifecycle_phase_deg =
        static_cast<std::uint16_t>((ui.lifecycle_phase_deg + step) % 360U);
    lv_obj_invalidate(ui.nav_lifecycle_symbol);
}

void connection_success_timeout(lv_timer_t *timer) {
    lv_timer_pause(timer);
    ui.lifecycle_success_active = false;
    refresh_lifecycle();
}

void set_navigation_guidance_visible(bool visible) {
    lv_obj_t *objects[] = {
        ui.nav_maneuver,
        ui.nav_distance,
        ui.nav_unit,
        ui.nav_progress,
    };
    for(lv_obj_t *object : objects) {
        if(visible) {
            lv_obj_remove_flag(object, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(object, LV_OBJ_FLAG_HIDDEN);
        }
    }
    if(!visible) lv_obj_add_flag(ui.nav_limit, LV_OBJ_FLAG_HIDDEN);
}

void update_nav_status(const moto_ui_state_t *state) {
    const char *text = "";
    lv_color_t color = kQuiet;
    if(ui.demo_active) {
        lv_label_set_text(ui.nav_status, "DEMO RIDE");
        lv_obj_set_style_text_color(ui.nav_status, kWhite, 0);
        return;
    }
    if(state->mode != MOTO_UI_ARRIVED && state->route_point_count < 2) {
        // Empty navigation states are rendered by the full lifecycle surface,
        // never by a tiny diagnostic caption floating in a black screen.
        lv_label_set_text(ui.nav_status, "");
        return;
    }
    switch(state->mode) {
        case MOTO_UI_ACQUIRING_FIX: text = "ACQUIRING GPS"; color = kAmber; break;
        case MOTO_UI_REROUTING: text = "REROUTING"; color = kAmber; break;
        case MOTO_UI_OFFLINE: text = "ROUTE CACHED"; color = kQuiet; break;
        case MOTO_UI_ARRIVED: text = "ARRIVED"; color = kGreen; break;
        case MOTO_UI_NAVIGATING:
            if(state->online == 0) text = "NO HOTSPOT";
            break;
    }
    lv_label_set_text(ui.nav_status, text);
    lv_obj_set_style_text_color(ui.nav_status, color, 0);
}

void update_navigation(const moto_ui_state_t *state) {
    ui.follow_target = moto::ui::follow_view(*state);
    ui.moving_fix = state->moving_fix;
    update_building_geometry(state);
    update_road_geometry(state);
    update_route_geometry(state);
    update_maneuver(state->maneuver);
    update_nav_status(state);

    // Never suggest "go straight for 0 m" while there is no route. Waiting is
    // a connection state, not actionable navigation guidance.
    const bool has_guidance = ui.demo_active ||
                              state->mode == MOTO_UI_ARRIVED ||
                              state->route_point_count >= 2;
    ui.navigation_has_guidance = has_guidance;
    ui.navigation_route_request_in_flight =
        state->route_request_in_flight != 0;
    set_navigation_guidance_visible(has_guidance);
    refresh_lifecycle();
    const bool driving = has_guidance && state->mode == MOTO_UI_NAVIGATING;
    const auto approach = driving ? state->approach_percent : 0;
    if(ui.approach_percent != approach) {
        ui.approach_percent = approach;
        ui.labels_dirty = true;
        lv_obj_invalidate(ui.nav_map);
    }
    if(ui.nearby_camera_index != state->nearby_camera_index ||
       ui.camera_limit_kph != state->camera_limit_kph ||
       std::memcmp(ui.route_hints.data(), state->route_hints, ui.route_hints.size()) != 0) {
        ui.nearby_camera_index = state->nearby_camera_index;
        ui.camera_limit_kph = state->camera_limit_kph;
        std::copy_n(state->route_hints, ui.route_hints.size(), ui.route_hints.begin());
        lv_obj_invalidate(ui.nav_map);
    }
    const auto count = driving ? std::min<unsigned>(state->guidance_lane_count, ui.lane_bytes.size()) : 0;
    if(count != ui.lane_count || std::memcmp(ui.lane_bytes.data(), state->guidance_lanes, count) != 0) {
        ui.lane_count = count;
        std::copy_n(state->guidance_lanes, count, ui.lane_bytes.begin());
        lv_obj_set_width(ui.lane_strip, px(static_cast<int>(std::max(1U, count)) * 30));
        lv_obj_align(ui.lane_strip, LV_ALIGN_TOP_MID, 0, px(108));
        lv_obj_invalidate(ui.lane_strip);
    }
    lv_obj_set_flag(ui.lane_strip, LV_OBJ_FLAG_HIDDEN, count == 0);
    if(!has_guidance) return;

    char value[16];
    const char *unit = "m";
    if(state->distance_to_maneuver_m >= 1000) {
        std::snprintf(value, sizeof(value), "%.1f",
                      state->distance_to_maneuver_m / 1000.0);
        unit = "km";
    } else {
        std::snprintf(value, sizeof(value), "%u",
                      static_cast<unsigned>(state->distance_to_maneuver_m));
    }
    if(state->mode == MOTO_UI_ARRIVED) std::snprintf(value, sizeof(value), "0");
    lv_label_set_text(ui.nav_distance, value);
    lv_label_set_text(ui.nav_unit, unit);
    // This number is never the total trip distance. Its physical attachment to
    // the maneuver glyph makes that meaning clear without an explanatory label.
    lv_obj_align(ui.nav_distance, LV_ALIGN_TOP_LEFT, px(151), px(244));
    lv_obj_align_to(ui.nav_unit, ui.nav_distance, LV_ALIGN_OUT_RIGHT_BOTTOM,
                    px(6), px(-7));

    lv_arc_set_value(ui.nav_progress,
                     std::min<int>(100, state->route_progress_percent));
    lv_obj_set_style_arc_color(ui.nav_progress, traffic_color(state->traffic),
                               LV_PART_INDICATOR);

    if(state->speed_limit_kph > 0) {
        char limit[8];
        std::snprintf(limit, sizeof(limit), "%u",
                      static_cast<unsigned>(state->speed_limit_kph));
        lv_label_set_text(ui.nav_limit_value, limit);
        lv_obj_remove_flag(ui.nav_limit, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(ui.nav_limit, LV_OBJ_FLAG_HIDDEN);
    }
}

void update_speedometer(const moto_ui_state_t *state) {
    char value[8];
    std::snprintf(value, sizeof(value), "%u",
                  static_cast<unsigned>(state->speed_kph));
    lv_label_set_text(ui.speed_value, value);
    lv_obj_align(ui.speed_value, LV_ALIGN_CENTER, 0, px(-10));
    lv_arc_set_value(ui.speed_arc, std::min<int>(160, state->speed_kph));
    for(int i = 0; i < kSpeedTickCount; ++i) {
        const bool active = state->speed_kph >= static_cast<unsigned>(i * 10);
        lv_obj_set_style_line_color(ui.speed_ticks[i], active ? kWhite : kGraphite, 0);
    }
}

void update_compass(const moto_ui_state_t *state) {
    char heading[12];
    std::snprintf(heading, sizeof(heading), "%03u°",
                  static_cast<unsigned>(state->heading_deg));
    lv_label_set_text(ui.compass_heading, heading);
    lv_label_set_text(ui.compass_cardinal, cardinal_name(state->heading_deg));
    char speed[20];
    std::snprintf(speed, sizeof(speed), "%u km/h",
                  static_cast<unsigned>(state->speed_kph));
    lv_label_set_text(ui.compass_speed, speed);

    const double heading_rad = state->heading_deg * kPi / 180.0;
    for(int i = 0; i < kCompassTickCount; ++i) {
        const double angle = i * 15.0 * kPi / 180.0 - heading_rad;
        const double inner = px(i % 3 == 0 ? 138.0 : 145.0);
        ui.compass_tick_points[i][0] = {
            static_cast<lv_value_precise_t>(px(180.0) + std::sin(angle) * px(154.0)),
            static_cast<lv_value_precise_t>(px(180.0) - std::cos(angle) * px(154.0)),
        };
        ui.compass_tick_points[i][1] = {
            static_cast<lv_value_precise_t>(px(180.0) + std::sin(angle) * inner),
            static_cast<lv_value_precise_t>(px(180.0) - std::cos(angle) * inner),
        };
        lv_line_set_points_mutable(ui.compass_ticks[i],
                                   ui.compass_tick_points[i], 2);
        lv_obj_set_style_line_color(ui.compass_ticks[i], i == 0 ? kAmber : kQuiet, 0);
    }

    static const double bearings[4] = {0.0, 90.0, 180.0, 270.0};
    static const char *letters[4] = {"N", "E", "S", "W"};
    for(int i = 0; i < 4; ++i) {
        const double angle = bearings[i] * kPi / 180.0 - heading_rad;
        const int x = static_cast<int>(px(180.0) + std::sin(angle) * px(112.0));
        const int y = static_cast<int>(px(180.0) - std::cos(angle) * px(112.0));
        lv_label_set_text(ui.compass_letters[i], letters[i]);
        lv_obj_set_pos(ui.compass_letters[i], x - px(14), y - px(10));
        lv_obj_set_style_text_color(ui.compass_letters[i], i == 0 ? kAmber : kQuiet, 0);
    }
}

void update_music_view() {
    lv_label_set_text(ui.music_source, ui.music.connected ? ui.music_source_text : "PHONE NOT CONNECTED");
    lv_label_set_text(ui.music_title, ui.music.connected ? ui.music_title_text : "");
    lv_label_set_text(ui.music_artist, ui.music.connected ? ui.music_artist_text : "");
    lv_label_set_text(ui.music_button_labels[1], ui.music.playing ? "II" : ">");
    lv_label_set_text(ui.music_button_labels[3], ui.music.liked ? "SENT" : "LIKE");
    if(ui.music.connected && ui.music.like_available) {
        lv_obj_remove_flag(ui.music_buttons[3], LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(ui.music_buttons[3], LV_OBJ_FLAG_HIDDEN);
    }
    for(int i = 0; i < 3; ++i) lv_obj_set_flag(ui.music_buttons[i], LV_OBJ_FLAG_HIDDEN, !ui.music.connected);
}

void music_button_event(lv_event_t *event) {
    if(ui.page_swiped || !ui.music.connected) return;
    const auto command = static_cast<moto_music_command_t>(
        reinterpret_cast<std::intptr_t>(lv_event_get_user_data(event)));
    if(command == MOTO_MUSIC_TOGGLE_PLAYBACK) {
        ui.music.playing = ui.music.playing == 0;
    } else if(command == MOTO_MUSIC_LIKE && ui.music.like_available) {
        ui.music.liked = 1;
    }
    update_music_view();
    if(ui.music_callback != nullptr) ui.music_callback(command, ui.music_callback_context);
}

void set_camera_label(lv_obj_t *label, const char *text) {
    if(std::strcmp(lv_label_get_text(label), text) != 0) lv_label_set_text(label, text);
}

void update_camera_view(bool expired = false) {
    const auto phase = expired ? MOTO_CAMERA_DISCONNECTED : ui.camera.phase;
    const char *status = "DISCONNECTED";
    auto color = kSoft;
    bool start = false;
    bool stop = false;
    switch(phase) {
        case MOTO_CAMERA_DISCONNECTED: break;
        case MOTO_CAMERA_CONNECTING: status = "CONNECTING"; break;
        case MOTO_CAMERA_UNAVAILABLE: status = "UNAVAILABLE"; color = kAmber; break;
        case MOTO_CAMERA_IDLE: status = "READY"; start = true; break;
        case MOTO_CAMERA_RECORDING: status = "RECORDING"; color = kRed; stop = true; break;
        case MOTO_CAMERA_STARTING: status = "STARTING"; break;
        case MOTO_CAMERA_STOPPING: status = "STOPPING"; break;
        case MOTO_CAMERA_START_FAILED: status = "START FAILED"; color = kAmber; start = true; break;
        case MOTO_CAMERA_STOP_FAILED: status = "STOP FAILED"; color = kRed; stop = true; break;
        case MOTO_CAMERA_STATUS_UNKNOWN: status = "STATUS UNKNOWN"; color = kAmber; start = stop = true; break;
        case MOTO_CAMERA_IDLE_FROM_COMMAND: status = "LAST: STOPPED"; color = kAmber; start = stop = true; break;
        case MOTO_CAMERA_RECORDING_FROM_COMMAND: status = "LAST: STARTED"; color = kAmber; start = stop = true; break;
        case MOTO_CAMERA_PRE_RECORDING: status = "PRE-REC"; color = kAmber; start = true; break;
    }
    // A pending stop preserves the last confirmed indicator until camera telemetry changes.
    if(phase != MOTO_CAMERA_STOPPING) {
        const bool recording = phase == MOTO_CAMERA_RECORDING || phase == MOTO_CAMERA_STOP_FAILED;
        lv_obj_set_flag(ui.recording_dot, LV_OBJ_FLAG_HIDDEN, !recording);
    }
    set_camera_label(ui.camera_name, ui.camera_name_text[0] ? ui.camera_name_text : "Camera");
    if(std::strcmp(lv_label_get_text(ui.camera_status), status) != 0) {
        lv_label_set_text(ui.camera_status, status);
        lv_obj_set_style_text_color(ui.camera_status, color, 0);
    }

    char time[24] = "--:--";
    const auto seconds = ui.camera.elapsed_seconds;
    if(!expired && seconds != UINT32_MAX) {
        const auto hours = static_cast<unsigned>(seconds / 3600U);
        const auto minutes = static_cast<unsigned>((seconds / 60U) % 60U);
        const auto remainder = static_cast<unsigned>(seconds % 60U);
        if(hours != 0U) std::snprintf(time, sizeof(time), "%u:%02u:%02u", hours, minutes, remainder);
        else std::snprintf(time, sizeof(time), "%02u:%02u", minutes, remainder);
    }
    set_camera_label(ui.camera_time, time);

    char battery[24] = "CAMERA  --%";
    if(!expired && ui.camera.battery_percent >= 0) {
        std::snprintf(battery, sizeof(battery), "CAMERA  %d%%", ui.camera.battery_percent);
    }
    set_camera_label(ui.camera_battery, battery);
    for(int i = 0; i < 2; ++i) {
        lv_obj_t *button = ui.camera_buttons[i];
        if(i == 0 ? start : stop) {
            const bool two_buttons = start && stop;
            lv_obj_set_width(button, px(two_buttons ? 96 : 180));
            lv_obj_align(button, LV_ALIGN_TOP_MID, px(two_buttons ? (i == 0 ? -53 : 53) : 0), px(246));
            lv_obj_remove_flag(button, LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(button, LV_OBJ_FLAG_HIDDEN);
        }
    }
}

void expire_camera_status(lv_timer_t *timer) {
    lv_timer_pause(timer);
    update_camera_view(true);
}

void camera_button_event(lv_event_t *event) {
    if(ui.page_swiped || !ui.camera_page_enabled || ui.page != MOTO_UI_PAGE_CAMERA || !ui.camera_callback ||
       lv_tick_elaps(ui.camera_received_ms) >= kCameraStatusLifetimeMs) return;
    const bool start = lv_event_get_target_obj(event) == ui.camera_buttons[0];
    if(ui.camera_callback(start, ui.camera.token, ui.camera_callback_context)) {
        ui.camera.phase = start ? MOTO_CAMERA_STARTING : MOTO_CAMERA_STOPPING;
        update_camera_view();
    }
}

void create_page_dots() {
    for(int i = 0; i < MOTO_UI_PAGE_COUNT; ++i) {
        ui.page_dots[i] = lv_obj_create(ui.screen);
        lv_obj_remove_style_all(ui.page_dots[i]);
        lv_obj_set_size(ui.page_dots[i], px(5), px(5));
        lv_obj_set_y(ui.page_dots[i], px(337));
        lv_obj_set_style_bg_opa(ui.page_dots[i], LV_OPA_COVER, 0);
        lv_obj_set_style_radius(ui.page_dots[i], px(3), 0);
        lv_obj_clear_flag(ui.page_dots[i], LV_OBJ_FLAG_CLICKABLE);
    }
    ui.page_dots_timer = lv_timer_create(hide_page_dots,
                                         kPageDotsVisibleMs, nullptr);
    update_page_dots();
    reveal_page_dots();
}

void draw_guidance_lanes(lv_event_t *event) {
    lv_area_t area;
    lv_obj_get_coords(ui.lane_strip, &area);
    lv_draw_line_dsc_t pen;
    lv_draw_line_dsc_init(&pen);
    pen.width = px(2);
    auto line = [&](int left, int top, int right, int bottom) {
        pen.p1 = {left, top}; pen.p2 = {right, bottom};
        lv_draw_line(lv_event_get_layer(event), &pen);
    };
    for(unsigned index = 0; index < ui.lane_count; ++index) {
        const unsigned lane = ui.lane_bytes[index];
        const int center = area.x1 + px(30 * static_cast<int>(index) + 15), middle = area.y1 + px(16);
        if(lane & 128) {
            static constexpr const char *directions[] = {"直", "左", "直左", "右", "直右", "掉头", "左右", "三向", "右掉", "直掉", "直掉", "左掉", "右掉", "直", "左掉", "?", "左掉", "右掉", "多向", "多向", "多向", "公交", "?", "可变"};
            const unsigned code = lane & 31;
            lv_draw_label_dsc_t text;
            lv_draw_label_dsc_init(&text);
            text.text = code < 24 ? directions[code] : "?";
            text.font = &moto_font_nav_16; text.align = LV_TEXT_ALIGN_CENTER;
            text.color = lane & 32 ? lv_color_white() : lv_color_hex(0x909da6);
            lv_area_t slot{center-px(15),middle-text.font->line_height/2,center+px(15),area.y2};
            lv_draw_label(lv_event_get_layer(event),&text,&slot);
            continue;
        }
        for(unsigned direction : {1U, 2U, 4U}) {
            if(!(lane & direction)) continue;
            pen.color = (lane >> 3) & direction ? lv_color_white() : lv_color_hex(0x909da6);
            if(direction == 2) {
                line(center,middle,center,middle-px(9));
                for(int side : {-1,1}) line(center,middle-px(9),center+side*px(4),middle-px(5));
            } else {
                const int side = direction == 1 ? -1 : 1;
                const int tip = center+side*px(9);
                line(center,middle,center,middle-px(4));
                line(center,middle-px(4),tip,middle-px(4));
                for(int delta : {-1,1}) line(tip,middle-px(4),tip-side*px(4),middle-px(4)+delta*px(4));
            }
        }
        pen.color = lane >> 3 ? lv_color_white() : lv_color_hex(0x909da6);
        line(center,middle,center,middle+px(8));
    }
}

void create_navigation_page() {
    lv_obj_t *page = ui.pages[MOTO_UI_PAGE_NAVIGATION];
    ui.nav_map = make_layer(page);
    lv_obj_add_flag(ui.nav_map, LV_OBJ_FLAG_GESTURE_BUBBLE);
    install_map_touch(ui.nav_map);

    // Draw the real footprints as a quiet fill and outline below streets
    // and route guidance. No extra geometry is sent over BLE.
    for(std::uint8_t i = 0;
        i < MOTO_UI_BUILDING_FOOTPRINT_CAPACITY; ++i) {
        ui.nav_buildings[i] = create_map_polyline(ui.nav_map,
                                                  ui.nav_building_lines[i]);
        lv_obj_set_size(ui.nav_buildings[i], MOTO_UI_CANVAS_WIDTH, MOTO_UI_CANVAS_HEIGHT);
        lv_obj_set_style_line_width(ui.nav_buildings[i], px(1), 0);
        lv_obj_set_style_line_color(ui.nav_buildings[i], kBuildingGray, 0);
        lv_obj_set_style_line_opa(ui.nav_buildings[i], LV_OPA_COVER, 0);
        lv_obj_set_style_line_rounded(ui.nav_buildings[i], false, 0);
        lv_obj_add_flag(ui.nav_buildings[i], LV_OBJ_FLAG_HIDDEN);
    }

    // Quiet, real street context sits behind the selected route. Each road is
    // its own LVGL line so disconnected streets are never joined by a fake
    // diagonal. The bundled Jinan fixture uses all eight bounded slots; a
    // future online provider must simplify its response to the same limit.
    for(std::uint8_t i = 0; i < MOTO_UI_ROAD_POLYLINE_CAPACITY; ++i) {
        ui.nav_road_lines[i].road_details = &ui.nav_road_spans[i];
        ui.nav_roads[i] = create_map_polyline(ui.nav_map, ui.nav_road_lines[i]);
        lv_obj_set_size(ui.nav_roads[i], MOTO_UI_CANVAS_WIDTH, MOTO_UI_CANVAS_HEIGHT);
        lv_obj_set_style_line_width(ui.nav_roads[i], px(3), 0);
        lv_obj_set_style_line_color(ui.nav_roads[i], kRoadGray, 0);
        lv_obj_set_style_line_opa(ui.nav_roads[i], LV_OPA_COVER, 0);
        lv_obj_set_style_line_rounded(ui.nav_roads[i], true, 0);
        lv_obj_add_flag(ui.nav_roads[i], LV_OBJ_FLAG_HIDDEN);
    }

    ui.nav_route_shadow = create_map_polyline(ui.nav_map, ui.nav_route_shadow_line);
    lv_obj_set_size(ui.nav_route_shadow, MOTO_UI_CANVAS_WIDTH, MOTO_UI_CANVAS_HEIGHT);
    lv_obj_set_style_line_width(ui.nav_route_shadow, px(13), 0);
    lv_obj_set_style_line_color(ui.nav_route_shadow, kGraphite, 0);
    lv_obj_set_style_line_rounded(ui.nav_route_shadow, true, 0);
    ui.nav_route = create_map_polyline(ui.nav_map, ui.nav_route_line);
    lv_obj_set_size(ui.nav_route, MOTO_UI_CANVAS_WIDTH, MOTO_UI_CANVAS_HEIGHT);
    lv_obj_set_style_line_width(ui.nav_route, px(6), 0);
    lv_obj_set_style_line_color(ui.nav_route, kWhite, 0);
    lv_obj_set_style_line_rounded(ui.nav_route, true, 0);
    ui.nav_route_motion_timer = lv_timer_create(route_motion_tick,
                                                 kRouteMotionFrameMs,
                                                 nullptr);

    auto *road_names = make_layer(ui.nav_map);
    lv_obj_remove_flag(road_names, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(road_names, draw_road_names, LV_EVENT_DRAW_MAIN, nullptr);

    ui.nav_marker = lv_obj_create(ui.nav_map);
    lv_obj_remove_style_all(ui.nav_marker);
    lv_obj_set_size(ui.nav_marker, px(50), px(50));
    lv_obj_set_style_transform_pivot_x(ui.nav_marker, px(25), 0);
    lv_obj_set_style_transform_pivot_y(ui.nav_marker, px(25), 0);
    lv_obj_set_pos(ui.nav_marker, px(155), px(171));
    lv_obj_set_style_radius(ui.nav_marker, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(ui.nav_marker, kWhite, 0);
    lv_obj_set_style_bg_opa(ui.nav_marker, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(ui.nav_marker, px(2), 0);
    lv_obj_set_style_border_color(ui.nav_marker, lv_color_hex(0xACD1E8), 0);
    lv_obj_clear_flag(ui.nav_marker, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(ui.nav_marker, draw_vehicle_marker,
                        LV_EVENT_DRAW_MAIN_END, nullptr);

    ui.nav_status = make_label(page, &lv_font_montserrat_16, kAmber, "");
    lv_obj_set_width(ui.nav_status, px(220));
    lv_obj_set_style_text_align(ui.nav_status, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(ui.nav_status, LV_ALIGN_TOP_MID, 0, px(16));

    // Navigation instructions sit directly over the edge-to-edge map. Only
    // the icon, glyphs and progress stroke cover underlying map pixels.
    ui.nav_maneuver = lv_obj_create(page);
    lv_obj_remove_style_all(ui.nav_maneuver);
    lv_obj_set_size(ui.nav_maneuver, px(116), px(108));
    lv_obj_set_pos(ui.nav_maneuver, px(29), px(220));
    lv_obj_clear_flag(ui.nav_maneuver, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(ui.nav_maneuver, draw_maneuver_icon,
                        LV_EVENT_DRAW_MAIN_END, nullptr);

    ui.nav_distance = make_label(page, &lv_font_montserrat_48, kWhite, "300");
    ui.nav_unit = make_label(page, &lv_font_montserrat_20, kQuiet, "m");

    ui.nav_limit = lv_obj_create(page);
    lv_obj_set_size(ui.nav_limit, px(61), px(61));
    // Keep the optional demo/SDK-provided value inside the circular safe area.
    // Real AMap Web-Service snapshots use zero and remain hidden because that
    // API does not return a road speed limit.
    lv_obj_set_pos(ui.nav_limit, px(248), px(238));
    lv_obj_set_style_radius(ui.nav_limit, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(ui.nav_limit, kWhite, 0);
    lv_obj_set_style_bg_opa(ui.nav_limit, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(ui.nav_limit, kRed, 0);
    lv_obj_set_style_border_width(ui.nav_limit, px(6), 0);
    lv_obj_set_style_pad_all(ui.nav_limit, 0, 0);
    lv_obj_clear_flag(ui.nav_limit, LV_OBJ_FLAG_CLICKABLE);
    ui.nav_limit_value = make_label(ui.nav_limit, &lv_font_montserrat_28, kBlack, "70");
    lv_obj_center(ui.nav_limit_value);

    ui.nav_progress = lv_arc_create(page);
    lv_obj_set_size(ui.nav_progress, px(316), px(316));
    lv_obj_center(ui.nav_progress);
    lv_arc_set_rotation(ui.nav_progress, 48);
    lv_arc_set_bg_angles(ui.nav_progress, 0, 84);
    lv_arc_set_range(ui.nav_progress, 0, 100);
    lv_arc_set_value(ui.nav_progress, 24);
    lv_obj_remove_style(ui.nav_progress, nullptr, LV_PART_KNOB);
    lv_obj_clear_flag(ui.nav_progress, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_arc_width(ui.nav_progress, px(3), LV_PART_MAIN);
    lv_obj_set_style_arc_color(ui.nav_progress, kGraphite, LV_PART_MAIN);
    lv_obj_set_style_arc_width(ui.nav_progress, px(4), LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(ui.nav_progress, kIce, LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(ui.nav_progress, LV_OPA_TRANSP, LV_PART_MAIN);

    ui.lane_strip = make_layer(page);
    lv_obj_set_height(ui.lane_strip, px(31));
    lv_obj_set_style_radius(ui.lane_strip, px(8), 0);
    lv_obj_set_style_bg_color(ui.lane_strip, kGraphite, 0);
    lv_obj_set_style_bg_opa(ui.lane_strip, LV_OPA_90, 0);
    lv_obj_remove_flag(ui.lane_strip, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(ui.lane_strip, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_event_cb(ui.lane_strip, draw_guidance_lanes, LV_EVENT_DRAW_MAIN_END, nullptr);

    // Connection lifecycle overlay. The composition follows the same circular
    // safe area as the navigation instrument and intentionally uses one hero
    // symbol instead of a dashboard of technical status labels.
    ui.nav_lifecycle = make_layer(page);
    lv_obj_set_style_bg_color(ui.nav_lifecycle, kBlack, 0);
    lv_obj_set_style_bg_opa(ui.nav_lifecycle, LV_OPA_COVER, 0);
    lv_obj_add_flag(ui.nav_lifecycle, LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_add_flag(ui.nav_lifecycle, LV_OBJ_FLAG_GESTURE_BUBBLE);

    auto *brand = make_label(ui.nav_lifecycle, &lv_font_montserrat_20, kSoft, "Glimpse");
    lv_obj_align(brand, LV_ALIGN_TOP_MID, 0, px(42));

    ui.nav_lifecycle_symbol = lv_obj_create(ui.nav_lifecycle);
    lv_obj_remove_style_all(ui.nav_lifecycle_symbol);
    lv_obj_set_size(ui.nav_lifecycle_symbol, px(150), px(150));
    lv_obj_align(ui.nav_lifecycle_symbol, LV_ALIGN_TOP_MID, 0, px(75));
    lv_obj_clear_flag(ui.nav_lifecycle_symbol, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(ui.nav_lifecycle_symbol, draw_connection_symbol,
                        LV_EVENT_DRAW_MAIN_END, nullptr);

    ui.nav_lifecycle_title = make_label(
        ui.nav_lifecycle, &lv_font_montserrat_28, kWhite, "");
    lv_obj_set_width(ui.nav_lifecycle_title, px(310));
    lv_obj_set_style_text_align(ui.nav_lifecycle_title, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(ui.nav_lifecycle_title, LV_ALIGN_TOP_MID, 0, px(216));

    ui.nav_lifecycle_subtitle = make_label(
        ui.nav_lifecycle, &moto_font_nav_16, kSoft, "");
    lv_obj_set_width(ui.nav_lifecycle_subtitle, px(280));
    lv_obj_set_style_text_align(ui.nav_lifecycle_subtitle, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(ui.nav_lifecycle_subtitle, LV_ALIGN_TOP_MID, 0, px(255));

    ui.nav_lifecycle_timer = lv_timer_create(lifecycle_tick, 40, nullptr);
    ui.nav_success_timer = lv_timer_create(connection_success_timeout,
                                            kConnectionSuccessHoldMs,
                                            nullptr);
    lv_timer_pause(ui.nav_success_timer);
    apply_lifecycle_content(LifecycleVisual::PhoneOffline);
    ui.lifecycle_target = LifecycleVisual::PhoneOffline;
}

void create_speed_page() {
    lv_obj_t *page = ui.pages[MOTO_UI_PAGE_SPEED];
    lv_obj_t *title = make_label(page, &lv_font_montserrat_16, kQuiet, "SPEED");
    lv_obj_set_style_text_letter_space(title, px(4), 0);
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, px(48));

    ui.speed_arc = lv_arc_create(page);
    lv_obj_set_size(ui.speed_arc, px(312), px(312));
    lv_obj_center(ui.speed_arc);
    lv_arc_set_rotation(ui.speed_arc, 138);
    lv_arc_set_bg_angles(ui.speed_arc, 0, 264);
    lv_arc_set_range(ui.speed_arc, 0, 160);
    lv_obj_remove_style(ui.speed_arc, nullptr, LV_PART_KNOB);
    lv_obj_clear_flag(ui.speed_arc, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_arc_width(ui.speed_arc, px(5), LV_PART_MAIN);
    lv_obj_set_style_arc_color(ui.speed_arc, kGraphite, LV_PART_MAIN);
    lv_obj_set_style_arc_width(ui.speed_arc, px(7), LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(ui.speed_arc, kIce, LV_PART_INDICATOR);

    for(int i = 0; i < kSpeedTickCount; ++i) {
        const double angle = (138.0 + i * (264.0 / (kSpeedTickCount - 1))) * kPi / 180.0;
        const double inner = px(i % 2 == 0 ? 132.0 : 136.0);
        ui.speed_tick_points[i][0] = {
            static_cast<lv_value_precise_t>(px(180.0) + std::cos(angle) * px(142.0)),
            static_cast<lv_value_precise_t>(px(180.0) + std::sin(angle) * px(142.0)),
        };
        ui.speed_tick_points[i][1] = {
            static_cast<lv_value_precise_t>(px(180.0) + std::cos(angle) * inner),
            static_cast<lv_value_precise_t>(px(180.0) + std::sin(angle) * inner),
        };
        ui.speed_ticks[i] = lv_line_create(page);
        lv_obj_set_size(ui.speed_ticks[i], MOTO_UI_CANVAS_WIDTH,
                        MOTO_UI_CANVAS_HEIGHT);
        lv_line_set_points_mutable(ui.speed_ticks[i], ui.speed_tick_points[i], 2);
        lv_obj_set_style_line_width(ui.speed_ticks[i], px(i % 2 == 0 ? 3 : 2), 0);
        lv_obj_set_style_line_color(ui.speed_ticks[i], kGraphite, 0);
    }
    ui.speed_value = make_label(page, &lv_font_montserrat_48, kWhite, "72");
    lv_obj_align(ui.speed_value, LV_ALIGN_CENTER, 0, px(-10));
    lv_obj_t *unit = make_label(page, &lv_font_montserrat_20, kQuiet, "km/h");
    lv_obj_set_style_text_letter_space(unit, px(2), 0);
    lv_obj_align(unit, LV_ALIGN_CENTER, 0, px(45));
    lv_obj_t *caption = make_label(page, &lv_font_montserrat_16, kQuiet, "LIVE SPEED");
    lv_obj_set_style_text_letter_space(caption, px(2), 0);
    lv_obj_align(caption, LV_ALIGN_BOTTOM_MID, 0, px(-49));
}

void create_compass_page() {
    lv_obj_t *page = ui.pages[MOTO_UI_PAGE_COMPASS];
    for(int i = 0; i < kCompassTickCount; ++i) {
        ui.compass_ticks[i] = lv_line_create(page);
        lv_obj_set_size(ui.compass_ticks[i], MOTO_UI_CANVAS_WIDTH,
                        MOTO_UI_CANVAS_HEIGHT);
        lv_obj_set_style_line_width(ui.compass_ticks[i], px(i % 3 == 0 ? 3 : 2), 0);
        lv_obj_set_style_line_color(ui.compass_ticks[i], kQuiet, 0);
    }
    for(int i = 0; i < 4; ++i) {
        ui.compass_letters[i] = make_label(page, &lv_font_montserrat_16, kQuiet, "N");
        lv_obj_set_size(ui.compass_letters[i], px(28), px(22));
        lv_obj_set_style_text_align(ui.compass_letters[i], LV_TEXT_ALIGN_CENTER, 0);
    }
    lv_obj_t *index = lv_obj_create(page);
    lv_obj_remove_style_all(index);
    lv_obj_set_size(index, px(9), px(9));
    lv_obj_set_pos(index, px(176), px(18));
    lv_obj_set_style_bg_color(index, kRed, 0);
    lv_obj_set_style_bg_opa(index, LV_OPA_COVER, 0);
    lv_obj_set_style_transform_rotation(index, 450, 0);

    ui.compass_heading = make_label(page, &lv_font_montserrat_48, kAmber, "359°");
    lv_obj_align(ui.compass_heading, LV_ALIGN_CENTER, 0, px(-37));
    ui.compass_cardinal = make_label(page, &lv_font_montserrat_20, kAmber, "N");
    lv_obj_align(ui.compass_cardinal, LV_ALIGN_CENTER, 0, px(10));
    ui.compass_speed = make_label(page, &lv_font_montserrat_20, kWhite, "72 km/h");
    lv_obj_set_style_text_letter_space(ui.compass_speed, px(1), 0);
    lv_obj_align(ui.compass_speed, LV_ALIGN_CENTER, 0, px(57));
}

void create_music_page() {
    lv_obj_t *page = ui.pages[MOTO_UI_PAGE_MUSIC];
    ui.music_source = make_label(page, &lv_font_montserrat_16, kQuiet, "");
    lv_obj_set_style_text_letter_space(ui.music_source, px(2), 0);
    lv_obj_align(ui.music_source, LV_ALIGN_TOP_MID, 0, px(37));

    ui.artwork_desc.header.magic = LV_IMAGE_HEADER_MAGIC;
    ui.artwork_desc.header.cf = LV_COLOR_FORMAT_RGB565;
    ui.artwork_desc.header.w = MOTO_ARTWORK_SIDE;
    ui.artwork_desc.header.h = MOTO_ARTWORK_SIDE;
    ui.artwork_desc.header.stride = MOTO_ARTWORK_SIDE * 2;
    ui.artwork_desc.data = ui.artwork_pixels;
    ui.artwork_desc.data_size = sizeof(ui.artwork_pixels);
    ui.music_artwork = lv_image_create(page);
    lv_image_set_src(ui.music_artwork, &ui.artwork_desc);
    lv_image_set_scale(ui.music_artwork, px(104) * 256 / MOTO_ARTWORK_SIDE);
    lv_obj_align(ui.music_artwork, LV_ALIGN_CENTER, 0, px(-57));
    lv_obj_remove_flag(ui.music_artwork, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(ui.music_artwork, LV_OBJ_FLAG_HIDDEN);

    ui.music_title = make_label(page, &lv_font_montserrat_20, kWhite, "");
    lv_obj_set_width(ui.music_title, px(260));
    lv_obj_set_style_text_align(ui.music_title, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(ui.music_title, LV_LABEL_LONG_DOT);
    lv_obj_align(ui.music_title, LV_ALIGN_TOP_MID, 0, px(190));
    ui.music_artist = make_label(page, &lv_font_montserrat_16, kQuiet, "");
    lv_obj_set_width(ui.music_artist, px(260));
    lv_obj_set_style_text_align(ui.music_artist, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(ui.music_artist, LV_LABEL_LONG_DOT);
    lv_obj_align(ui.music_artist, LV_ALIGN_TOP_MID, 0, px(216));

    static const char *labels[4] = {"<<", ">", ">>", "LIKE"};
    static const int positions[4][3] = {
        {72, 254, 54}, {153, 247, 62}, {234, 254, 54}, {147, 312, 66},
    };
    for(int i = 0; i < 4; ++i) {
        ui.music_buttons[i] = lv_button_create(page);
        lv_obj_set_size(ui.music_buttons[i], px(positions[i][2]),
                        px(i == 3 ? 28 : positions[i][2]));
        lv_obj_set_pos(ui.music_buttons[i], px(positions[i][0]),
                       px(positions[i][1]));
        lv_obj_set_style_radius(ui.music_buttons[i], LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(ui.music_buttons[i], i == 1 ? kWhite : kGraphite, 0);
        lv_obj_set_style_bg_opa(ui.music_buttons[i], LV_OPA_COVER, 0);
        lv_obj_set_style_shadow_width(ui.music_buttons[i], 0, 0);
        lv_obj_set_style_border_width(ui.music_buttons[i], 0, 0);
        // Pin the pressed appearance to the idle appearance. The LVGL default
        // theme darkens and grows pressed buttons (recolor 35% + 3 px grow);
        // on the ESP32 PPA render path that pre-composited recolor painted as
        // a hard-edged yellow-green block over the round button. Identical
        // pressed styles remove the visual state difference by construction.
        lv_obj_set_style_bg_color(ui.music_buttons[i], i == 1 ? kWhite : kGraphite,
                                  LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(ui.music_buttons[i], LV_OPA_COVER,
                                LV_STATE_PRESSED);
        lv_obj_set_style_radius(ui.music_buttons[i], LV_RADIUS_CIRCLE,
                                LV_STATE_PRESSED);
        lv_obj_set_style_shadow_width(ui.music_buttons[i], 0, LV_STATE_PRESSED);
        lv_obj_set_style_border_width(ui.music_buttons[i], 0, LV_STATE_PRESSED);
        lv_obj_set_style_recolor_opa(ui.music_buttons[i], LV_OPA_TRANSP,
                                     LV_STATE_PRESSED);
        lv_obj_set_style_transform_width(ui.music_buttons[i], 0,
                                         LV_STATE_PRESSED);
        lv_obj_set_style_transform_height(ui.music_buttons[i], 0,
                                          LV_STATE_PRESSED);
        lv_obj_add_flag(ui.music_buttons[i], LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_add_event_cb(
            ui.music_buttons[i], music_button_event, LV_EVENT_CLICKED,
            reinterpret_cast<void *>(static_cast<std::intptr_t>(i)));
        ui.music_button_labels[i] = make_label(
            ui.music_buttons[i], i == 3 ? &lv_font_montserrat_16 : &lv_font_montserrat_20,
            i == 1 ? kBlack : kWhite, labels[i]);
        lv_obj_center(ui.music_button_labels[i]);
    }
}

void create_camera_page() {
    auto *page = ui.pages[MOTO_UI_PAGE_CAMERA];
    ui.camera.battery_percent = -1;
    ui.camera.elapsed_seconds = UINT32_MAX;
    ui.camera_name = make_label(page, &lv_font_montserrat_20, kWhite, "CAMERA");
    lv_obj_set_width(ui.camera_name, px(260));
    lv_obj_set_style_text_align(ui.camera_name, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(ui.camera_name, LV_LABEL_LONG_DOT);
    lv_obj_align(ui.camera_name, LV_ALIGN_TOP_MID, 0, px(47));
    ui.camera_status = make_label(page, &lv_font_montserrat_20, kSoft, "DISCONNECTED");
    lv_obj_align(ui.camera_status, LV_ALIGN_TOP_MID, 0, px(93));
    ui.camera_time = make_label(page, &lv_font_montserrat_48, kWhite, "--:--");
    lv_obj_align(ui.camera_time, LV_ALIGN_TOP_MID, 0, px(129));
    ui.camera_battery = make_label(page, &lv_font_montserrat_16, kSoft, "CAMERA  --%");
    lv_obj_align(ui.camera_battery, LV_ALIGN_TOP_MID, 0, px(201));

    for(int i = 0; i < 2; ++i) {
        auto *button = lv_button_create(page);
        ui.camera_buttons[i] = button;
        lv_obj_remove_style_all(button);
        lv_obj_set_height(button, px(58));
        lv_obj_remove_flag(button, LV_OBJ_FLAG_SCROLL_ON_FOCUS);
        lv_obj_remove_flag(button, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(button, LV_OBJ_FLAG_PRESS_LOCK);
        lv_obj_set_style_radius(button, px(24), 0);
        lv_obj_set_style_bg_opa(button, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(button, i == 0 ? kWhite : kRed, 0);
        lv_obj_set_style_bg_opa(button, LV_OPA_70, LV_STATE_PRESSED);
        lv_obj_add_flag(button, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_event_cb(button, camera_button_event, LV_EVENT_SHORT_CLICKED, nullptr);
        auto *label = make_label(button, &lv_font_montserrat_20, kBlack,
                                 i == 0 ? "RECORD" : "STOP");
        lv_obj_center(label);
    }
    ui.camera_timer = lv_timer_create(expire_camera_status, kCameraStatusLifetimeMs, nullptr);
    lv_timer_pause(ui.camera_timer);
}

void set_boot_content_opacity(void *object, int32_t opacity) {
    lv_obj_set_style_opa(static_cast<lv_obj_t *>(object), opacity, 0);
}

}  // namespace

extern "C" void moto_nav_ui_show_boot_screen(void) {
    /* This entry point is also used while the full UI is live. Delete every
       timer that retains widget pointers before reset_ui_state() and
       lv_obj_clean() invalidate the tree. */
    if(ui.page_dots_timer != nullptr) {
        lv_timer_delete(ui.page_dots_timer);
        ui.page_dots_timer = nullptr;
    }
    if(ui.camera_timer != nullptr) {
        lv_timer_delete(ui.camera_timer);
        ui.camera_timer = nullptr;
    }
    if(ui.nav_route_motion_timer != nullptr) {
        lv_timer_delete(ui.nav_route_motion_timer);
        ui.nav_route_motion_timer = nullptr;
    }
    if(ui.nav_lifecycle_timer != nullptr) {
        lv_timer_delete(ui.nav_lifecycle_timer);
        ui.nav_lifecycle_timer = nullptr;
    }
    if(ui.nav_success_timer != nullptr) {
        lv_timer_delete(ui.nav_success_timer);
        ui.nav_success_timer = nullptr;
    }
    reset_ui_state();
    ui.screen = lv_screen_active();
    lv_obj_clean(ui.screen);
    lv_obj_remove_flag(ui.screen, LV_OBJ_FLAG_SCROLLABLE);
    const lv_color_t boot_black = LV_COLOR_MAKE(0x00, 0x00, 0x00);
    const lv_color_t boot_white = LV_COLOR_MAKE(0xFF, 0xFF, 0xFF);
    lv_obj_set_style_bg_color(ui.screen, boot_black, 0);
    lv_obj_set_style_bg_opa(ui.screen, LV_OPA_COVER, 0);

    // Keep the AMOLED background truly black and animate only the white mark.
    // A single opacity animation with a delayed reverse is cheaper than
    // per-letter animation and fits inside the existing 1.25 s boot cadence.
    lv_obj_t *content = make_layer(ui.screen);
    lv_obj_set_style_opa(content, LV_OPA_TRANSP, 0);

    lv_obj_t *brand = make_label(content, &lv_font_montserrat_48, boot_white, "Glimpse");
    lv_obj_center(brand);

    lv_anim_t fade;
    lv_anim_init(&fade);
    lv_anim_set_var(&fade, content);
    lv_anim_set_exec_cb(&fade, set_boot_content_opacity);
    lv_anim_set_values(&fade, LV_OPA_TRANSP, LV_OPA_COVER);
    lv_anim_set_delay(&fade, 30);
    lv_anim_set_duration(&fade, 230);
    lv_anim_set_reverse_delay(&fade, 650);
    lv_anim_set_reverse_duration(&fade, 260);
    lv_anim_set_path_cb(&fade, lv_anim_path_ease_in_out);
    lv_anim_start(&fade);
}

extern "C" void moto_nav_ui_show_power_off_screen(void) {
    if(ui.screen == nullptr) return;
    if(ui.page_dots_timer != nullptr) {
        lv_timer_delete(ui.page_dots_timer);
        ui.page_dots_timer = nullptr;
    }
    if(ui.nav_route_motion_timer != nullptr) {
        lv_timer_delete(ui.nav_route_motion_timer);
        ui.nav_route_motion_timer = nullptr;
    }
    if(ui.nav_lifecycle_timer != nullptr) {
        lv_timer_delete(ui.nav_lifecycle_timer);
        ui.nav_lifecycle_timer = nullptr;
    }
    if(ui.nav_success_timer != nullptr) {
        lv_timer_delete(ui.nav_success_timer);
        ui.nav_success_timer = nullptr;
    }

    // The renderer and BLE callbacks can still update their retained widgets
    // until the rails fall or the MCU restarts. Keep that tree alive.
    lv_obj_t *overlay = make_layer(ui.screen);
    lv_obj_set_style_bg_color(overlay, LV_COLOR_MAKE(0x00, 0x00, 0x00), 0);
    lv_obj_set_style_bg_opa(overlay, LV_OPA_COVER, 0);

    lv_obj_t *brand = make_label(overlay, &lv_font_montserrat_48,
                                 LV_COLOR_MAKE(0xFF, 0xFF, 0xFF), "Glimpse");
    lv_obj_align(brand, LV_ALIGN_CENTER, 0, px(-18));

    lv_obj_t *status = make_label(overlay, &lv_font_montserrat_16,
                                  LV_COLOR_MAKE(0xFF, 0xFF, 0xFF),
                                  "POWER OFF");
    lv_obj_set_style_text_letter_space(status, px(4), 0);
    lv_obj_align(status, LV_ALIGN_CENTER, 0, px(35));
}

namespace {
const char *battery_symbol(int percent) {
    if(percent < 10) return LV_SYMBOL_BATTERY_EMPTY;
    if(percent < 35) return LV_SYMBOL_BATTERY_1;
    if(percent < 65) return LV_SYMBOL_BATTERY_2;
    if(percent < 90) return LV_SYMBOL_BATTERY_3;
    return LV_SYMBOL_BATTERY_FULL;
}
}

extern "C" void moto_nav_ui_set_battery(int percent, bool charging) {
    if(!ui.battery) return;
    char text[32];
    if(percent >= 0) std::snprintf(text, sizeof(text), "%s %d%%",
                                  charging ? LV_SYMBOL_CHARGE : battery_symbol(percent), percent);
    else std::snprintf(text, sizeof(text), "%s --", LV_SYMBOL_BATTERY_EMPTY);
    if(std::strcmp(lv_label_get_text(ui.battery), text))
        lv_label_set_text(ui.battery, text);
    lv_obj_set_style_text_color(ui.battery, charging ? kGreen :
                                percent >= 0 && percent <= 15 ? kAmber : kWhite, 0);
    lv_obj_remove_flag(ui.battery, LV_OBJ_FLAG_HIDDEN);
}

extern "C" void moto_nav_ui_show_charge_screen(void) {
    auto *screen = lv_screen_active();
    lv_obj_clean(screen);
    lv_obj_set_style_bg_color(screen, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
    ui.charge_icon = make_label(screen, &lv_font_montserrat_48, kGreen,
                                LV_SYMBOL_BATTERY_EMPTY);
    lv_obj_align(ui.charge_icon, LV_ALIGN_CENTER, 0, px(-54));
    ui.charge_value = make_label(screen, &lv_font_montserrat_48, kWhite, "--");
    lv_obj_center(ui.charge_value);
    ui.charge_status = make_label(screen, &lv_font_montserrat_16, kSoft, "");
    lv_obj_align(ui.charge_status, LV_ALIGN_CENTER, 0, px(46));
}

extern "C" void moto_nav_ui_update_charge_screen(int percent, bool charging, bool usb_present) {
    if(!ui.charge_value) return;
    char value[12] = "--";
    if(percent >= 0) std::snprintf(value, sizeof(value), "%d%%", percent);
    const char *status = !usb_present ? "" : charging ? "CHARGING" :
                         percent == 100 ? "FULL" : "USB POWER";
    const char *icon = battery_symbol(percent);
    if(std::strcmp(value, lv_label_get_text(ui.charge_value))) lv_label_set_text(ui.charge_value, value);
    if(std::strcmp(status, lv_label_get_text(ui.charge_status))) lv_label_set_text(ui.charge_status, status);
    if(std::strcmp(icon, lv_label_get_text(ui.charge_icon))) lv_label_set_text(ui.charge_icon, icon);
}

extern "C" void moto_nav_ui_create(void) {
    if(ui.camera_timer != nullptr) lv_timer_delete(ui.camera_timer);
    reset_ui_state();
    ui.screen = lv_screen_active();
    lv_obj_clean(ui.screen);
    lv_obj_remove_flag(ui.screen, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(ui.screen, kBlack, 0);
    lv_obj_set_style_bg_opa(ui.screen, LV_OPA_COVER, 0);
    for(int i = 0; i < MOTO_UI_PAGE_COUNT; ++i) {
        ui.pages[i] = make_layer(ui.screen);
        lv_obj_add_flag(ui.pages[i], LV_OBJ_FLAG_GESTURE_BUBBLE);
    }
    create_navigation_page();
    create_speed_page();
    create_compass_page();
    create_music_page();
    create_camera_page();
    // A child of navigation, above its lifecycle overlay, so REC survives
    // waiting, planning and guidance without appearing on unrelated pages.
    ui.recording_dot = lv_obj_create(ui.pages[MOTO_UI_PAGE_NAVIGATION]);
    lv_obj_remove_style_all(ui.recording_dot);
    lv_obj_set_size(ui.recording_dot, px(10), px(10));
    lv_obj_set_pos(ui.recording_dot, px(115), px(41));
    lv_obj_set_style_radius(ui.recording_dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(ui.recording_dot, kRed, 0);
    lv_obj_set_style_bg_opa(ui.recording_dot, LV_OPA_COVER, 0);
    lv_obj_remove_flag(ui.recording_dot, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(ui.recording_dot, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(ui.recording_dot, LV_OBJ_FLAG_HIDDEN);
    create_page_dots();
    ui.battery = make_label(ui.screen, &lv_font_montserrat_16, kWhite, "");
    lv_obj_set_style_bg_color(ui.battery, kBlack, 0);
    lv_obj_set_style_bg_opa(ui.battery, LV_OPA_90, 0);
    lv_obj_set_style_radius(ui.battery, px(8), 0);
    lv_obj_set_style_pad_hor(ui.battery, px(4), 0);
    lv_obj_align(ui.battery, LV_ALIGN_BOTTOM_MID, 0, px(-28));
    lv_obj_add_flag(ui.battery, LV_OBJ_FLAG_HIDDEN);
    // Press events are delivered to the topmost object under the finger, not
    // necessarily to its page. Register once across the finished tree so any
    // touch reliably wakes the dots, including the map and music controls.
    install_page_touch(ui.screen);

    moto_music_state_t initial_music{};
    moto_nav_ui_set_music_state(&initial_music);

    moto_ui_state_t initial{};
    initial.mode = MOTO_UI_ACQUIRING_FIX;
    initial.page = MOTO_UI_PAGE_NAVIGATION;
    initial.maneuver = MOTO_MANEUVER_STRAIGHT;
    initial.traffic = MOTO_TRAFFIC_UNKNOWN;
    moto_nav_ui_set_state(&initial);
    show_page(MOTO_UI_PAGE_NAVIGATION, true);
}

extern "C" void moto_nav_ui_set_state(const moto_ui_state_t *state) {
    if(state == nullptr || ui.screen == nullptr) return;
    show_page(state->page);
    // Hidden pages do not need to be invalidated. Page changes immediately
    // apply a fresh snapshot through PhoneNavBridge, so this keeps every page
    // correct while avoiding three full page redraws per navigation update.
    switch(ui.page) {
        case MOTO_UI_PAGE_NAVIGATION: update_navigation(state); break;
        case MOTO_UI_PAGE_SPEED: update_speedometer(state); break;
        case MOTO_UI_PAGE_COMPASS: update_compass(state); break;
        case MOTO_UI_PAGE_MUSIC:
        case MOTO_UI_PAGE_CAMERA:
        case MOTO_UI_PAGE_COUNT: break;
    }
}

extern "C" void moto_nav_ui_set_motion_state(const moto_ui_state_t *state) {
    if(state == nullptr || ui.screen == nullptr) return;
    const auto page = page_visible(state->page) ? state->page : MOTO_UI_PAGE_NAVIGATION;
    if(page != ui.page) return;
    // QMI8658 samples arrive at high frequency. Only the route polyline or
    // compass rose actually changes with yaw; labels, arcs and hidden pages
    // remain untouched so LVGL submits a small, bounded dirty region.
    if(ui.page == MOTO_UI_PAGE_NAVIGATION) {
        update_building_geometry(state);
        update_road_geometry(state);
        update_route_geometry(state);
    } else if(ui.page == MOTO_UI_PAGE_COMPASS) {
        update_compass(state);
    }
}

extern "C" void moto_nav_ui_set_phone_connection(
    moto_ui_phone_connection_t connection) {
    if(ui.screen == nullptr || connection < MOTO_UI_PHONE_OFFLINE ||
       connection > MOTO_UI_PHONE_ONLINE) {
        return;
    }
    if(ui.phone_connection == connection) return;
    const bool became_online =
        connection == MOTO_UI_PHONE_ONLINE &&
        ui.phone_connection != MOTO_UI_PHONE_ONLINE;
    ui.phone_connection = connection;
    if(connection == MOTO_UI_PHONE_OFFLINE) ui.phone_browsing = false;
    if(became_online) {
        ui.lifecycle_success_active = true;
        if(ui.nav_success_timer != nullptr) {
            lv_timer_set_period(ui.nav_success_timer,
                                kConnectionSuccessHoldMs);
            lv_timer_reset(ui.nav_success_timer);
            lv_timer_resume(ui.nav_success_timer);
        }
    } else if(connection != MOTO_UI_PHONE_ONLINE) {
        ui.lifecycle_success_active = false;
        if(ui.nav_success_timer != nullptr) {
            lv_timer_pause(ui.nav_success_timer);
        }
    }
    refresh_lifecycle();
}

extern "C" void moto_nav_ui_set_reduce_motion(uint8_t reduce_motion) {
    ui.reduce_motion = reduce_motion != 0;
    if(ui.nav_lifecycle_timer != nullptr) {
        if(ui.reduce_motion) {
            lv_timer_pause(ui.nav_lifecycle_timer);
        } else {
            lv_timer_resume(ui.nav_lifecycle_timer);
        }
    }
    refresh_lifecycle();
}

extern "C" void moto_nav_ui_set_page(moto_ui_page_t page) {
    if(ui.screen != nullptr) show_page(page, true);
}

extern "C" moto_ui_page_t moto_nav_ui_get_page(void) {
    return ui.page;
}

extern "C" void moto_nav_ui_set_page_change_callback(
    moto_page_change_callback_t callback, void *context) {
    ui.page_callback = callback;
    ui.page_callback_context = context;
}

extern "C" void moto_nav_ui_set_music_state(const moto_music_state_t *state) {
    if(state == nullptr || ui.screen == nullptr) return;
    // Direct callers can replace metadata independently of the BLE renderer.
    if(!state->connected || std::strcmp(ui.music_title_text, state->track_title ? state->track_title : "") ||
       std::strcmp(ui.music_artist_text, state->artist_name ? state->artist_name : "")) {
        moto_nav_ui_set_artwork(nullptr);
    }
    ui.music = *state;
    copy_text(ui.music_source_text, sizeof(ui.music_source_text),
              state->source_name, "MUSIC");
    copy_text(ui.music_title_text, sizeof(ui.music_title_text),
              state->track_title, "");
    copy_text(ui.music_artist_text, sizeof(ui.music_artist_text),
              state->artist_name, "");
    ui.music.source_name = ui.music_source_text;
    ui.music.track_title = ui.music_title_text;
    ui.music.artist_name = ui.music_artist_text;
    update_music_view();
}

extern "C" void moto_nav_ui_set_camera_state(const moto_camera_state_t *state) {
    if(!ui.camera_name) return;
    if(!state) {
        if(!ui.camera_page_enabled) return;
        ui.camera_page_enabled = false;
        ui.camera = {};
        lv_timer_pause(ui.camera_timer);
        ui.camera_name_text[0] = 0;
        ui.camera.battery_percent = -1;
        ui.camera.elapsed_seconds = UINT32_MAX;
        update_camera_view(true);
        if(!ui.explicit_page_order && ui.page == MOTO_UI_PAGE_CAMERA) {
            show_page(MOTO_UI_PAGE_NAVIGATION, true);
            if(ui.page_callback) ui.page_callback(MOTO_UI_PAGE_NAVIGATION, ui.page_callback_context);
        }
        update_page_dots();
        return;
    }
    const bool was_enabled = ui.camera_page_enabled;
    ui.camera_page_enabled = true;
    if(state->token != ui.camera.token || lv_tick_elaps(ui.camera_received_ms) >= kCameraStatusLifetimeMs) {
        lv_obj_add_flag(ui.recording_dot, LV_OBJ_FLAG_HIDDEN);
    }
    ui.camera = *state;
    copy_text(ui.camera_name_text, sizeof(ui.camera_name_text), state->name, "CAMERA");
    ui.camera.name = ui.camera_name_text;
    ui.camera_received_ms = lv_tick_get();
    lv_timer_reset(ui.camera_timer);
    lv_timer_resume(ui.camera_timer);
    update_camera_view();
    if(!was_enabled) reveal_page_dots();
}

extern "C" void moto_nav_ui_set_camera_command_callback(moto_camera_command_callback_t callback,
                                                          void *context) {
    ui.camera_callback = callback;
    ui.camera_callback_context = context;
}

extern "C" void moto_nav_ui_set_display_order(uint16_t order) {
    if(!ui.screen || (ui.explicit_page_order && ui.page_order == order)) return;
    ui.explicit_page_order = true;
    ui.page_order = order;
    if(!page_visible(ui.page)) show_page(MOTO_UI_PAGE_NAVIGATION, true);
    reveal_page_dots();
}

extern "C" void moto_nav_ui_set_artwork(const uint8_t *rgb565_le) {
    if(!ui.music_artwork) return;
    if(rgb565_le) {
        lv_image_cache_drop(&ui.artwork_desc);
        std::memcpy(ui.artwork_pixels, rgb565_le, sizeof(ui.artwork_pixels));
        lv_image_set_src(ui.music_artwork, &ui.artwork_desc);
        lv_obj_invalidate(ui.music_artwork);
    }
    lv_obj_set_flag(ui.music_artwork, LV_OBJ_FLAG_HIDDEN, !rgb565_le);
    lv_obj_align(ui.music_title, LV_ALIGN_TOP_MID, 0, px(rgb565_le ? 190 : 131));
    lv_obj_align(ui.music_artist, LV_ALIGN_TOP_MID, 0, px(rgb565_le ? 216 : 160));
}

extern "C" void moto_nav_ui_set_page_order(uint8_t packed_order) {
    if(ui.screen == nullptr || (!ui.explicit_page_order && ui.page_order == packed_order)) return;
    ui.explicit_page_order = false;
    ui.page_order = packed_order;
    if(!page_visible(ui.page)) show_page(MOTO_UI_PAGE_NAVIGATION, true);
    reveal_page_dots();
}

extern "C" void moto_nav_ui_set_music_page_enabled(uint8_t enabled) {
    if(ui.screen == nullptr) return;
    ui.music_page_enabled = enabled != 0;
    if(!ui.explicit_page_order && !ui.music_page_enabled && ui.page == MOTO_UI_PAGE_MUSIC) {
        show_page(MOTO_UI_PAGE_NAVIGATION, true);
    }
    update_page_dots();
}

extern "C" void moto_nav_ui_set_music_command_callback(
    moto_music_command_callback_t callback, void *context) {
    ui.music_callback = callback;
    ui.music_callback_context = context;
}

extern "C" void moto_nav_ui_set_demo_active(uint8_t enabled) {
    ui.demo_active = enabled != 0;
    refresh_lifecycle();
}

extern "C" void moto_nav_ui_set_map_focus_callback(moto_map_focus_callback_t callback, void *context) {
    ui.focus_callback = callback;
    ui.focus_context = context;
}

extern "C" void moto_nav_ui_set_demo_change_callback(
    moto_demo_change_callback_t callback, void *context) {
    ui.demo_callback = callback;
    ui.demo_callback_context = context;
}
