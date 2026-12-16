// Deterministic host-side rendering tests for the LVGL navigation UI.
// A headless LVGL display renders the real moto_nav_ui into an RGB565
// framebuffer; frames are hashed to verify bit-exact determinism, clean page
// transitions and label/geometry residue cleanup.

#include "moto_nav_ui.h"
#include "../../shared/nav_ui/src/map_camera.hpp"

#include <lvgl.h>

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>
#include <utility>
#include <vector>

namespace {

int failures = 0;

#define CHECK(condition)                                                   \
  do {                                                                     \
    if (!(condition)) {                                                    \
      std::cerr << __FILE__ << ':' << __LINE__                             \
                << " CHECK failed: " #condition << '\n';                   \
      ++failures;                                                          \
    }                                                                      \
  } while (false)

constexpr int kWidth = MOTO_UI_CANVAS_WIDTH;
constexpr int kHeight = MOTO_UI_CANVAS_HEIGHT;
constexpr std::size_t kFrameBytes = static_cast<std::size_t>(kWidth) *
                                    static_cast<std::size_t>(kHeight) *
                                (LV_COLOR_DEPTH / 8);

std::vector<std::uint8_t> shadow_frame;
std::uint64_t flush_count = 0;

void flush_cb(lv_display_t* display, const lv_area_t* area,
              std::uint8_t* px_map) {
  // Partial rendering: stitch each flushed area into the shadow frame so a
  // complete deterministic frame is always available for hashing.
  const int bytes_per_pixel = LV_COLOR_DEPTH / 8;
  for (int y = area->y1; y <= area->y2; ++y) {
    const std::size_t row_bytes =
        static_cast<std::size_t>(area->x2 - area->x1 + 1) * bytes_per_pixel;
    const std::size_t src =
        static_cast<std::size_t>(y - area->y1) *
        static_cast<std::size_t>(area->x2 - area->x1 + 1) * bytes_per_pixel;
    const std::size_t dst =
        (static_cast<std::size_t>(y) * kWidth +
         static_cast<std::size_t>(area->x1)) * bytes_per_pixel;
    std::memcpy(shadow_frame.data() + dst, px_map + src, row_bytes);
  }
  ++flush_count;
  lv_display_flush_ready(display);
}

void init_display(int buffer_rows, int extra_pool_bytes) {
  lv_init();
  static std::vector<std::uint32_t> extra_pool;
  if(extra_pool_bytes > 0) {
    extra_pool.resize((static_cast<std::size_t>(extra_pool_bytes) + 3U) / 4U);
    const bool added = lv_mem_add_pool(extra_pool.data(), extra_pool.size() * 4U) != nullptr;
    CHECK(added);
    if(!added) std::exit(EXIT_FAILURE);
  }
  shadow_frame.assign(kFrameBytes, 0);
  // Exercise both small partial strips and the firmware's map-sized buffer.
  static std::vector<std::uint8_t> draw_buffer(
      static_cast<std::size_t>(kWidth) * buffer_rows * (LV_COLOR_DEPTH / 8));
  lv_display_t* display = lv_display_create(kWidth, kHeight);
  lv_display_set_flush_cb(display, flush_cb);
  lv_display_set_buffers(
      display, draw_buffer.data(), nullptr, draw_buffer.size(),
      LV_DISPLAY_RENDER_MODE_PARTIAL);
}

void pump(int cycles = 40) {
  for (int i = 0; i < cycles; ++i) {
    lv_tick_inc(5);
    lv_timer_handler();
  }
}

std::uint64_t frame_hash() {
  std::uint64_t hash = 1'469'598'103'934'665'603ULL;
  for (const std::uint8_t byte : shadow_frame) {
    hash ^= byte;
    hash *= 1'099'511'628'211ULL;
  }
  return hash;
}

struct Frame {
  std::uint64_t hash;
  std::vector<std::uint8_t> bytes;
};

Frame capture() {
  pump();
  return Frame{frame_hash(), shadow_frame};
}

moto_ui_state_t base_state() {
  moto_ui_state_t state{};
  state.page = MOTO_UI_PAGE_NAVIGATION;
  state.mode = MOTO_UI_NAVIGATING;
  state.maneuver = MOTO_MANEUVER_RIGHT;
  state.traffic = MOTO_TRAFFIC_SLOW;
  state.distance_to_maneuver_m = 120;
  state.remaining_distance_m = 1'500;
  state.remaining_time_s = 200;
  state.route_progress_percent = 40;
  state.gps_accuracy_m = 5;
  state.online = 1;
  state.has_destination = 1;
  state.route_identity = 77;
  state.route_generation = 1;
  state.map_scene_revision = 4;
  state.speed_kph = 48;
  state.speed_limit_kph = 50;
  state.heading_deg = 90;
  state.road_name = "经十路";
  state.next_road_name = "青年大街";
  return state;
}

void fill_route(moto_ui_state_t& state, int count) {
  count = count < 0 ? MOTO_UI_ROUTE_POINT_CAPACITY : count;
  state.route_point_count = static_cast<std::uint8_t>(count);
  for (int i = 0; i < count; ++i) {
    state.route_points[i] = {static_cast<std::int16_t>(40 + i * 16),
                             static_cast<std::int16_t>(233 + (i % 2) * 40)};
  }
}

void fill_streets(moto_ui_state_t& state) {
  state.road_point_count = 8;
  for (int i = 0; i < 8; ++i) {
    state.road_points[i] = {static_cast<std::int16_t>(10 + i * 55),
                            static_cast<std::int16_t>(30 + i * 60)};
  }
  state.road_polyline_count = 1;
  state.road_polylines[0] = {0, 8, 1};
  state.building_point_count = 6;
  for (int i = 0; i < 6; ++i) {
    state.building_points[i] = {
        static_cast<std::int16_t>(300 + (i % 3) * 40),
        static_cast<std::int16_t>(300 + (i / 3) * 40)};
  }
  state.building_footprint_count = 1;
  state.building_footprints[0] = {0, 6, 1};
}

void test_frames_are_deterministic() {
  // Identical UI state must produce a bit-identical frame every time.
  moto_nav_ui_create();
  moto_nav_ui_set_reduce_motion(1);
  moto_nav_ui_set_phone_connection(MOTO_UI_PHONE_ONLINE);

  moto_ui_state_t state = base_state();
  fill_route(state, 12);
  fill_streets(state);
  moto_nav_ui_set_state(&state);
  const Frame first = capture();

  moto_nav_ui_set_state(&state);
  const Frame second = capture();
  CHECK(first.hash == second.hash);
  CHECK(first.bytes == second.bytes);

  // Perturb the UI with an unrelated page, then come back: the restored
  // navigation frame must be identical to the original (no residue).
  moto_nav_ui_set_page(MOTO_UI_PAGE_SPEED);
  const Frame speed_page = capture();
  moto_nav_ui_set_page(MOTO_UI_PAGE_NAVIGATION);
  const Frame restored = capture();
  CHECK(restored.hash == first.hash);

  // The speed page must actually render different pixels.
  CHECK(speed_page.hash != first.hash);

  // Determinism holds across repeated renders of the same page as well.
  moto_nav_ui_set_page(MOTO_UI_PAGE_SPEED);
  const Frame speed_again = capture();
  CHECK(speed_again.hash == speed_page.hash);
}

void test_road_details_render_and_clear() {
  moto_nav_ui_set_page(MOTO_UI_PAGE_NAVIGATION);
  moto_nav_ui_set_reduce_motion(1);
  moto_nav_ui_set_demo_active(1);
  auto state = base_state();
  state.has_maneuver_distance = 1;
  state.route_point_count = 3;
  state.route_points[0] = {233, 254};
  state.route_points[1] = {233, 183};
  state.route_points[2] = {255, 100};
  state.road_point_count = 2;
  state.road_points[0] = {147, 280};
  state.road_points[1] = {159, 107};
  state.road_polyline_count = 1;
  state.road_polylines[0] = {0, 2, 1};
  moto_nav_ui_set_state(&state);
  pump(2000);
  const auto base = capture().hash;

  auto detailed = state;
  detailed.approach_percent = 100;
  detailed.road_polylines[0] = {0, 2, 1, "经十路", "126", "2"};
  detailed.guidance_lane_count = 3;
  detailed.guidance_lanes[0] = 1;
  detailed.guidance_lanes[1] = 18;
  detailed.guidance_lanes[2] = 4;
  detailed.route_hints[1] = 35;
  detailed.nearby_camera_index = 1;
  detailed.camera_limit_kph = 60;
  moto_nav_ui_set_state(&detailed);
  CHECK(capture().hash != base);

  moto_nav_ui_set_state(&state);
  CHECK(capture().hash == base);
  moto_nav_ui_set_demo_active(0);
}

void test_clearing_geometry_leaves_no_residue() {
  moto_ui_state_t with_route = base_state();
  fill_route(with_route, 18);
  fill_streets(with_route);
  moto_nav_ui_set_state(&with_route);
  const Frame route_frame = capture();

  moto_ui_state_t without_route = with_route;
  without_route.route_point_count = 0;
  without_route.road_point_count = 0;
  without_route.road_polyline_count = 0;
  without_route.building_point_count = 0;
  without_route.building_footprint_count = 0;
  moto_nav_ui_set_state(&without_route);
  const Frame cleared_frame = capture();
  CHECK(route_frame.hash != cleared_frame.hash);

  // Re-drawing the geometry must restore the exact original frame: nothing
  // was left behind by the clear, and nothing accumulated by the redraw.
  moto_nav_ui_set_state(&with_route);
  const Frame redrawn = capture();
  CHECK(redrawn.hash == route_frame.hash);
}

void test_music_page_state_and_fallback() {
  moto_nav_ui_set_music_page_enabled(1);
  moto_nav_ui_set_page(MOTO_UI_PAGE_MUSIC);
  CHECK(moto_nav_ui_get_page() == MOTO_UI_PAGE_MUSIC);

  moto_music_state_t music{};
  music.connected = 1;
  music.playing = 1;
  music.like_available = 1;
  music.source_name = "NetEase";
  music.track_title = "公路之歌";
  music.artist_name = "新裤子";
  moto_nav_ui_set_music_state(&music);
  const Frame titled = capture();
  std::vector<uint8_t> art(MOTO_ARTWORK_SIDE * MOTO_ARTWORK_SIDE * 2, 0x88);
  moto_nav_ui_set_artwork(art.data());
  const auto illustrated = capture();
  CHECK(illustrated.hash != titled.hash);
  moto_nav_ui_set_artwork(nullptr);
  CHECK(capture().hash == titled.hash);
  moto_nav_ui_set_artwork(art.data());

  // Emptying the strings must visibly clear the labels (no stale text).
  moto_music_state_t empty_state{};
  empty_state.connected = 1;
  moto_nav_ui_set_music_state(&empty_state);
  const Frame emptied = capture();
  moto_nav_ui_set_artwork(nullptr);
  CHECK(capture().hash == emptied.hash);
  CHECK(titled.hash != emptied.hash);

  // Disabling the music page while it is on screen must fall back to the
  // navigation page; re-enabling must not restore it by itself.
  moto_nav_ui_set_music_page_enabled(0);
  pump();
  CHECK(moto_nav_ui_get_page() != MOTO_UI_PAGE_MUSIC);
}

void test_phone_lifecycle_renders_deterministically() {
  // The connection lifecycle is a full-screen overlay for the empty
  // navigation page; cycle it there and require visually distinct terminal
  // states plus deterministic repetition (no accumulated residue).
  moto_ui_state_t empty = base_state();
  empty.mode = MOTO_UI_ACQUIRING_FIX;
  empty.has_destination = 0;
  empty.route_point_count = 0;
  empty.road_name = nullptr;
  empty.next_road_name = nullptr;
  moto_nav_ui_set_state(&empty);
  moto_nav_ui_set_phone_connection(MOTO_UI_PHONE_OFFLINE);
  const Frame offline = capture();
  moto_nav_ui_set_phone_connection(MOTO_UI_PHONE_ONLINE);
  const Frame online = capture();
  CHECK(offline.hash != online.hash);

  moto_nav_ui_set_phone_connection(MOTO_UI_PHONE_OFFLINE);
  const Frame offline_again = capture();
  CHECK(offline_again.hash == offline.hash);

  moto_nav_ui_set_phone_connection(MOTO_UI_PHONE_CONNECTING);
  const Frame connecting = capture();
  CHECK(connecting.hash != offline.hash);
  CHECK(connecting.hash != online.hash);
  moto_nav_ui_set_phone_connection(MOTO_UI_PHONE_OFFLINE);
  CHECK(capture().hash == offline.hash);
}

void test_camera_preference_and_recording_indicator() {
  moto_ui_state_t state = base_state();
  state.has_destination = 0;
  state.route_point_count = 0;
  state.mode = MOTO_UI_ACQUIRING_FIX;
  moto_nav_ui_set_state(&state);
  moto_nav_ui_set_phone_connection(MOTO_UI_PHONE_OFFLINE);
  moto_nav_ui_set_camera_state(nullptr);
  moto_nav_ui_set_display_order(4 | (2 << 3) | (1 << 6));
  moto_nav_ui_set_page(MOTO_UI_PAGE_CAMERA);
  CHECK(moto_nav_ui_get_page() == MOTO_UI_PAGE_CAMERA);
  moto_nav_ui_set_page(MOTO_UI_PAGE_NAVIGATION);
  const auto idle = capture().hash;
  moto_camera_state_t camera{"Sample", MOTO_CAMERA_RECORDING, 71, 93, 1};
  moto_nav_ui_set_camera_state(&camera);
  const auto recording = capture().hash;
  CHECK(recording != idle);
  camera.phase = MOTO_CAMERA_STOPPING;
  moto_nav_ui_set_camera_state(&camera);
  CHECK(capture().hash == recording);
  camera.token = 2;
  moto_nav_ui_set_camera_state(&camera);
  CHECK(capture().hash == idle);
  camera.phase = MOTO_CAMERA_PRE_RECORDING;
  moto_nav_ui_set_camera_state(&camera);
  CHECK(capture().hash == idle);
  camera.phase = MOTO_CAMERA_RECORDING_FROM_COMMAND;
  moto_nav_ui_set_camera_state(&camera);
  CHECK(capture().hash == idle);
  camera.phase = MOTO_CAMERA_STOPPING;
  moto_nav_ui_set_camera_state(&camera);
  CHECK(capture().hash == idle);
  moto_nav_ui_set_page(MOTO_UI_PAGE_CAMERA);
  moto_nav_ui_set_display_order(1);
  CHECK(moto_nav_ui_get_page() == MOTO_UI_PAGE_NAVIGATION);
  moto_nav_ui_set_camera_state(nullptr);
  moto_nav_ui_set_page_order(1U | (2U << 2U) | (3U << 4U));
}

void test_demo_mode_visual_contract() {
  // Demo mode suppresses the full-screen connection lifecycle and labels the
  // status line "DEMO RIDE"; toggling it must be perfectly reversible.
  moto_ui_state_t empty = base_state();
  empty.mode = MOTO_UI_ACQUIRING_FIX;
  empty.has_destination = 0;
  empty.route_point_count = 0;
  empty.road_name = nullptr;
  empty.next_road_name = nullptr;
  moto_nav_ui_set_state(&empty);
  moto_nav_ui_set_phone_connection(MOTO_UI_PHONE_OFFLINE);
  moto_nav_ui_set_demo_active(0);
  const Frame without_demo = capture();

  moto_nav_ui_set_demo_active(1);
  const Frame with_demo = capture();
  CHECK(with_demo.hash != without_demo.hash);

  moto_nav_ui_set_demo_active(0);
  CHECK(capture().hash == without_demo.hash);

  // Contract: demo mode is connection-independent. The lifecycle surface is
  // hidden while demo is active, so connecting the phone must not change a
  // single pixel of the demo frame.
  moto_nav_ui_set_demo_active(1);
  moto_nav_ui_set_phone_connection(MOTO_UI_PHONE_ONLINE);
  CHECK(capture().hash == with_demo.hash);
  moto_nav_ui_set_demo_active(0);
  moto_nav_ui_set_phone_connection(MOTO_UI_PHONE_OFFLINE);
}

void test_capacity_payloads_render_stably() {
  // Maximum-capacity geometry must render identically across repeats.
  moto_ui_state_t max_state = base_state();
  fill_route(max_state, -1);
  fill_streets(max_state);
  max_state.road_point_count = MOTO_UI_ROAD_POINT_CAPACITY;
  for (int i = 0; i < MOTO_UI_ROAD_POINT_CAPACITY; ++i) {
    max_state.road_points[i] = {
        static_cast<std::int16_t>((i * 7) % kWidth),
        static_cast<std::int16_t>((i * 13) % kHeight)};
  }
  max_state.road_polyline_count = 4;
  for (int i = 0; i < 4; ++i) {
    max_state.road_polylines[i] = {
        static_cast<std::uint8_t>(i * 48),
        48,
        static_cast<std::uint8_t>(i % 6)};
  }
  moto_nav_ui_set_state(&max_state);
  const Frame max_first = capture();
  moto_nav_ui_set_state(&max_state);
  const Frame max_second = capture();
  CHECK(max_first.hash == max_second.hash);
}

void test_motion_frames_interpolate_then_settle_without_residue() {
  moto_nav_ui_set_reduce_motion(1);
  moto_nav_ui_set_phone_connection(MOTO_UI_PHONE_ONLINE);
  moto_ui_state_t state = base_state();
  state.route_point_count = 3;
  state.route_points[0] = {233, 254};
  state.route_points[1] = {233, 150};
  state.route_points[2] = {233, 30};
  state.road_point_count = 2;
  state.road_points[0] = {110, 280};
  state.road_points[1] = {110, 30};
  state.road_polyline_count = 1;
  state.road_polylines[0] = {0, 2, 1};
  state.building_point_count = 4;
  state.building_points[0] = {300, 80};
  state.building_points[1] = {350, 80};
  state.building_points[2] = {350, 130};
  state.building_points[3] = {300, 130};
  state.building_footprint_count = 1;
  state.building_footprints[0] = {0, 4, 1};
  moto_nav_ui_set_state(&state);
  pump(260);  // finish the transient connected indication before comparing
  const auto before = capture().hash;

  // One heading frame moves all retained arrays through the ordinary motion
  // path, preserving the anchor and topology while the map turns under it.
  for (int index = 1; index < 3; ++index) state.route_points[index].x -= 130;
  for (int index = 0; index < 2; ++index) state.road_points[index].x += 110;
  for (int index = 0; index < 4; ++index) state.building_points[index].x -= 90;
  moto_nav_ui_set_reduce_motion(0);
  moto_nav_ui_set_motion_state(&state);
  pump(10);  // 50 ms contains two 25 ms interpolation opportunities.
  const auto intermediate = frame_hash();
  CHECK(intermediate != before);
  pump(200);
  const auto settled = frame_hash();
  const auto settled_bytes = shadow_frame;
  CHECK(settled != intermediate);

  // The eventual animated frame must match a direct render exactly, including
  // clearing the old road/building pixels in the shared invalidated region.
  moto_nav_ui_set_reduce_motion(1);
  moto_nav_ui_set_state(&state);
  const auto direct = capture();
  // Compare the map viewport. The page dots below it expire independently at
  // five seconds, which may fall between the two captured frames.
  constexpr int map_height = (232 * kWidth + 180) / 360;
  constexpr std::size_t map_bytes = kWidth * map_height * (LV_COLOR_DEPTH / 8);
  CHECK(std::equal(direct.bytes.begin(), direct.bytes.begin() + map_bytes,
                   settled_bytes.begin()));
}

void test_map_extends_under_the_hud_and_fills_concave_buildings() {
  moto_nav_ui_set_reduce_motion(1);
  moto_nav_ui_set_phone_connection(MOTO_UI_PHONE_ONLINE);
  auto state = base_state();
  state.route_point_count = 2;
  state.route_points[0] = {230, 60};
  state.route_points[1] = {230, 250};
  moto_nav_ui_set_state(&state);
  pump(260);
  const auto bare = capture();
  state.road_point_count = 2;
  state.road_polyline_count = 1;
  state.road_polylines[0] = {0, 2, 0};
  state.road_points[0] = {166, 425};
  state.road_points[1] = {303, 425};
  state.building_point_count = 6;
  state.building_footprint_count = 1;
  state.building_footprints[0] = {0, 6, 0};
  const moto_ui_point_t points[] = {{160, 75}, {220, 75}, {220, 102},
                                   {185, 102}, {185, 135}, {160, 135}};
  std::copy(std::begin(points), std::end(points), std::begin(state.building_points));
  moto_nav_ui_set_state(&state);
  const auto populated = capture();
  const auto same_pixel = [&](int x, int y) {
    const auto index = (y * kWidth + x) * (LV_COLOR_DEPTH / 8);
    return std::equal(bare.bytes.begin() + index, bare.bytes.begin() + index + LV_COLOR_DEPTH / 8,
                      populated.bytes.begin() + index);
  };
  CHECK(!same_pixel(240, 425));  // road near the bottom of the round display
  CHECK(!same_pixel(171, 111));  // the building is filled, not just outlined
  CHECK(same_pixel(207, 120));   // the concave cutout is still open map
}

void test_hidden_display_page_falls_back_to_navigation() {
  moto_nav_ui_set_music_page_enabled(1);
  moto_nav_ui_set_page_order(3U | (1U << 2U)); // Music, Speed; Compass hidden.
  moto_nav_ui_set_page(MOTO_UI_PAGE_MUSIC);
  CHECK(moto_nav_ui_get_page() == MOTO_UI_PAGE_MUSIC);
  moto_nav_ui_set_page(MOTO_UI_PAGE_COMPASS);
  CHECK(moto_nav_ui_get_page() == MOTO_UI_PAGE_NAVIGATION);
  moto_nav_ui_set_page(MOTO_UI_PAGE_SPEED);
  CHECK(moto_nav_ui_get_page() == MOTO_UI_PAGE_SPEED);
  moto_nav_ui_set_page_order(0);
  CHECK(moto_nav_ui_get_page() == MOTO_UI_PAGE_NAVIGATION);
  moto_nav_ui_set_page_order(1U | (2U << 2U) | (3U << 4U));
}

lv_indev_data_t touch_sample{};

void read_test_touch(lv_indev_t*, lv_indev_data_t* data) {
  data->point = touch_sample.point;
  data->state = touch_sample.state;
}

void test_display_swipes_follow_visible_page_order() {
  moto_nav_ui_set_music_page_enabled(1);
  moto_nav_ui_set_page_order(3U | (1U << 2U));  // Navigation, Music, Speed.
  moto_nav_ui_set_page(MOTO_UI_PAGE_NAVIGATION);
  auto* input = lv_indev_create();
  lv_indev_set_type(input, LV_INDEV_TYPE_POINTER);
  lv_indev_set_read_cb(input, read_test_touch);
  lv_indev_set_mode(input, LV_INDEV_MODE_EVENT);
  const auto swipe = [input](int x, int y, int dx, unsigned step_ms) {
    touch_sample.state = LV_INDEV_STATE_PRESSED;
    touch_sample.point = {x, y};
    lv_indev_read(input);
    for(int i = 0; i < 8; ++i) {
      lv_tick_inc(step_ms);
      touch_sample.point.x += dx;
      lv_indev_read(input);
      // Stationary samples are common between coordinate reports on CST9217.
      lv_indev_read(input);
    }
    touch_sample.state = LV_INDEV_STATE_RELEASED;
    lv_indev_read(input);
  };
  swipe(220, 200, 16, 25); // Center, right, wraps to last enabled page.
  CHECK(moto_nav_ui_get_page() == MOTO_UI_PAGE_SPEED);
  swipe(260, 200, -16, 25);
  CHECK(moto_nav_ui_get_page() == MOTO_UI_PAGE_NAVIGATION);
  swipe(397, 150, -16, 25); // Swiping over + also changes page.
  CHECK(moto_nav_ui_get_page() == MOTO_UI_PAGE_MUSIC);
  swipe(250, 200, -16, 25);
  CHECK(moto_nav_ui_get_page() == MOTO_UI_PAGE_SPEED);
  swipe(260, 200, -16, 25);
  CHECK(moto_nav_ui_get_page() == MOTO_UI_PAGE_NAVIGATION);
  swipe(280, 379, -15, 100); // Slow deliberate swipe in the lower HUD.
  CHECK(moto_nav_ui_get_page() == MOTO_UI_PAGE_MUSIC);
  swipe(200, 200, 16, 25);
  CHECK(moto_nav_ui_get_page() == MOTO_UI_PAGE_NAVIGATION);
  lv_indev_delete(input);
  moto_nav_ui_set_page_order(1U | (2U << 2U) | (3U << 4U));
}

bool has_visible_label(lv_obj_t* object, const char* text) {
  if (lv_obj_has_flag(object, LV_OBJ_FLAG_HIDDEN)) return false;
  if (lv_obj_check_type(object, &lv_label_class) &&
      std::strcmp(lv_label_get_text(object), text) == 0) return true;
  for (uint32_t i = 0; i < lv_obj_get_child_count(object); ++i) {
    if (has_visible_label(lv_obj_get_child(object, i), text)) return true;
  }
  return false;
}

void test_camera_page_controls_and_swipe() {
  using CameraAction = std::pair<bool, uint32_t>;
  std::vector<CameraAction> actions;
  moto_nav_ui_set_camera_command_callback(
      [](bool record, uint32_t token, void* context) {
        static_cast<std::vector<CameraAction>*>(context)->emplace_back(record, token);
        return true;
      }, &actions);

  moto_nav_ui_set_music_page_enabled(0);
  moto_nav_ui_set_page_order(1U);  // Navigation, Speed.
  moto_nav_ui_set_page(MOTO_UI_PAGE_CAMERA);
  CHECK(moto_nav_ui_get_page() == MOTO_UI_PAGE_NAVIGATION);
  constexpr uint32_t osmo_token = 481U;
  moto_camera_state_t camera{"Osmo Action 5 Pro", MOTO_CAMERA_IDLE, 76,
                              UINT32_MAX, osmo_token};
  moto_nav_ui_set_camera_state(&camera);
  moto_nav_ui_set_page(MOTO_UI_PAGE_SPEED);
  pump();

  auto* input = lv_indev_create();
  lv_indev_set_type(input, LV_INDEV_TYPE_POINTER);
  lv_indev_set_read_cb(input, read_test_touch);
  lv_indev_set_mode(input, LV_INDEV_MODE_EVENT);
  const auto touch = [input](int x, int y, bool down) {
    touch_sample.point = {x, y};
    touch_sample.state = down ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
    lv_indev_read(input);
  };
  const auto tap = [&](int x, int y) {
    touch(x, y, true);
    lv_tick_inc(40);
    touch(x, y, false);
  };
  const auto swipe = [&](int x, int y, int dx) {
    touch(x, y, true);
    for (int i = 0; i < 8; ++i) {
      lv_tick_inc(20);
      x += dx;
      touch(x, y, true);
    }
    touch(x, y, false);
  };
  const auto has_label = [](const char* text) {
    return has_visible_label(lv_screen_active(), text);
  };

  swipe(260, 200, -16);
  CHECK(moto_nav_ui_get_page() == MOTO_UI_PAGE_CAMERA);
  const Frame ready = capture();
  CHECK(has_label("Osmo Action 5 Pro"));
  CHECK(has_label("READY"));
  CHECK(has_label("CAMERA  76%"));
  CHECK(has_label("--:--"));

  auto nav = base_state();
  nav.page = MOTO_UI_PAGE_CAMERA;
  moto_nav_ui_set_state(&nav);
  CHECK(moto_nav_ui_get_page() == MOTO_UI_PAGE_CAMERA);

  // This swipe starts and ends within the wide record button.
  swipe(295, 360, -16);
  CHECK(moto_nav_ui_get_page() == MOTO_UI_PAGE_NAVIGATION);
  CHECK(actions.empty());
  swipe(200, 200, 16);
  CHECK(moto_nav_ui_get_page() == MOTO_UI_PAGE_CAMERA);
  pump();

  touch(233, 360, true);
  lv_tick_inc(700);
  touch(233, 360, true);
  touch(233, 360, false);
  CHECK(actions.empty());

  tap(233, 360);
  CHECK((actions == std::vector<CameraAction>{{true, osmo_token}}));
  CHECK(has_label("STARTING"));
  tap(233, 360);
  CHECK(actions.size() == 1);

  camera.phase = MOTO_CAMERA_RECORDING;
  camera.elapsed_seconds = 93;
  moto_nav_ui_set_camera_state(&camera);
  CHECK(capture().hash != ready.hash);
  CHECK(has_label("RECORDING"));
  CHECK(has_label("01:33"));
  tap(233, 360);
  CHECK(actions.size() == 2);
  if (actions.size() == 2) CHECK(actions[1] == CameraAction(false, osmo_token));
  CHECK(has_label("STOPPING"));

  constexpr uint32_t insta_token = 539U;
  camera = {"Insta360 X5", MOTO_CAMERA_STATUS_UNKNOWN, -1, UINT32_MAX, insta_token};
  moto_nav_ui_set_camera_state(&camera);
  pump();
  CHECK(has_label("STATUS UNKNOWN"));
  CHECK(has_label("CAMERA  --%"));
  tap(159, 360);
  moto_nav_ui_set_camera_state(&camera);
  pump();
  tap(307, 360);
  const std::vector<CameraAction> expected{
      {true, osmo_token}, {false, osmo_token},
      {true, insta_token}, {false, insta_token},
  };
  CHECK(actions == expected);

  camera.phase = MOTO_CAMERA_IDLE_FROM_COMMAND;
  moto_nav_ui_set_camera_state(&camera);
  CHECK(has_label("LAST: STOPPED"));
  camera.phase = MOTO_CAMERA_RECORDING_FROM_COMMAND;
  camera.elapsed_seconds = 7;
  moto_nav_ui_set_camera_state(&camera);
  CHECK(has_label("LAST: STARTED"));
  CHECK(has_label("00:07"));
  pump(1'410);
  CHECK(has_label("DISCONNECTED"));
  tap(159, 360);
  CHECK(actions == expected);
  moto_nav_ui_set_camera_state(nullptr);
  CHECK(moto_nav_ui_get_page() == MOTO_UI_PAGE_NAVIGATION);
  moto_nav_ui_set_camera_command_callback(nullptr, nullptr);
  lv_indev_delete(input);
  moto_nav_ui_set_music_page_enabled(1);
  moto_nav_ui_set_page_order(1U | (2U << 2U) | (3U << 4U));
}

void test_map_touch_and_battery() {
  auto state = base_state();
  fill_route(state, 12);
  fill_streets(state);
  moto_nav_ui_set_state(&state);
  moto_nav_ui_set_reduce_motion(1);
  pump(260);
  auto* input = lv_indev_create();
  lv_indev_set_type(input, LV_INDEV_TYPE_POINTER);
  lv_indev_set_read_cb(input, read_test_touch);
  lv_indev_set_mode(input, LV_INDEV_MODE_EVENT);
  auto touch = [input](int x, int y, bool down) {
    touch_sample.point = {x, y};
    touch_sample.state = down ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
    lv_indev_read(input);
  };
  auto tap = [&](int x, int y) { touch(x, y, true); touch(x, y, false); };
  tap(230, 225); // Wake page dots before comparing frames.
  const auto original = capture().bytes;
  auto map_changed = [&]() {
    const auto frame = capture();
    const int first = 80 * kWidth * 2, last = 270 * kWidth * 2;
    return !std::equal(original.begin() + first, original.begin() + last,
                       frame.bytes.begin() + first);
  };
  touch(230, 225, true);
  touch(265, 235, true);
  touch(265, 235, false);
  CHECK(moto_nav_ui_get_page() == MOTO_UI_PAGE_NAVIGATION);
  CHECK(map_changed());
  auto recenter = [&]() {
    tap(220, 200);
    lv_tick_inc(120);
    tap(236, 196);
  };
  recenter();
  CHECK(capture().bytes == original);
  auto held_stroke = [&](int x, int y, int dx, int dy) {
    touch(x, y, true);
    pump(80);
    touch(x, y, true);
    touch(x + dx, y + dy, true);
    touch(x + dx, y + dy, false);
  };
  held_stroke(226, 225, 0, -65);
  CHECK(map_changed());
  held_stroke(226, 160, 0, 65);
  CHECK(capture().bytes == original);
  held_stroke(230, 225, 65, 0);
  CHECK(map_changed());
  recenter();
  CHECK(capture().bytes == original);

  // Slow horizontal drags keep the navigation page, even after crossing the
  // same distance that would have turned the page with a quick swipe.
  touch(160, 210, true);
  for(int i = 1; i <= 8; ++i) {
    lv_tick_inc(90);
    touch(160 + i * 18, 210, true);
  }
  touch(304, 210, false);
  CHECK(moto_nav_ui_get_page() == MOTO_UI_PAGE_NAVIGATION);
  CHECK(map_changed());
  recenter();
  CHECK(capture().bytes == original);
  lv_indev_delete(input);
  moto_nav_ui_set_battery(72, false);
  auto battery = capture();
  CHECK(battery.bytes != original);
  moto_nav_ui_set_battery(72, true);
  CHECK(capture().bytes != battery.bytes);
  moto_nav_ui_set_battery(-1, false);
  CHECK(capture().bytes != battery.bytes);
}

void test_browse_loading_and_follow_camera() {
  auto state = base_state();
  fill_route(state, 12);
  fill_streets(state);
  state.map_projection = {36'650'000, 117'000'000, 0.57F, 0.8F, 0, 1};
  state.maneuver = MOTO_MANEUVER_STRAIGHT;
  state.speed_kph = 0;
  state.moving_fix = false;
  moto_nav_ui_set_state(&state);
  moto_nav_ui_set_reduce_motion(1);
  pump(260);
  struct Focus {
    int requests = 0, clears = 0;
    int32_t latitude = 0, longitude = 0;
  } focus;
  moto_nav_ui_set_map_focus_callback([](bool browsing, int32_t lat, int32_t lon, void *ctx) {
    auto &log = *static_cast<Focus *>(ctx);
    if(browsing) {
      ++log.requests;
      log.latitude = lat;
      log.longitude = lon;
    } else ++log.clears;
    return true;
  }, &focus);
  auto *input = lv_indev_create();
  lv_indev_set_type(input, LV_INDEV_TYPE_POINTER);
  lv_indev_set_read_cb(input, read_test_touch);
  lv_indev_set_mode(input, LV_INDEV_MODE_EVENT);
  auto touch = [input](int y, bool down) {
    touch_sample.point = {233, y};
    touch_sample.state = down ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
    lv_indev_read(input);
  };
  auto map_pixels = [] {
    pump(10);
    return std::vector<std::uint8_t>(shadow_frame.begin() + kWidth * 80 * 2,
                                     shadow_frame.begin() + kWidth * 280 * 2);
  };
  pump(1200); // Compare the unobstructed map after the controls have faded.
  const auto home = map_pixels();
  for(int i = 0; i < 5; ++i) {
    touch(95, true); touch(260, true); touch(260, false);
    pump(135);
  }
  CHECK(map_pixels() != home);
  CHECK(focus.requests >= 3);
  const float north_m = (focus.latitude - state.map_projection.latitude_e6) * 0.111195F;
  CHECK(north_m > 1150.0F && north_m < 1210.0F);
  CHECK(focus.longitude == state.map_projection.longitude_e6);
  pump(1200);
  CHECK(map_pixels() != home);
  pump(380);
  CHECK(map_pixels() == home);
  CHECK(focus.clears == 1);

  touch(120, true); touch(275, true); touch(275, false);
  pump(135);
  CHECK(map_pixels() != home);
  state.moving_fix = true;
  state.speed_kph = 10;
  moto_nav_ui_set_state(&state);
  pump(200);
  CHECK(map_pixels() != home);
  pump(200);
  CHECK(map_pixels() == home);
  CHECK(focus.clears == 2);
  // At speed the camera shows more upcoming road. Approaching a turn zooms
  // back in. Physical projection plus map layer and marker move together.
  state.speed_kph = 85;
  moto_nav_ui_set_state(&state);
  const auto cruise = map_pixels();
  CHECK(cruise != home);
  state.maneuver = MOTO_MANEUVER_LEFT;
  state.distance_to_maneuver_m = 65;
  moto_nav_ui_set_state(&state);
  CHECK(map_pixels() != cruise);
  CHECK(moto::ui::follow_view(state).scale > 1);
  state.maneuver = MOTO_MANEUVER_STRAIGHT;
  state.traffic = MOTO_TRAFFIC_CLEAR;
  const float open_road = moto::ui::follow_view(state).scale;
  state.traffic = MOTO_TRAFFIC_CONGESTED;
  CHECK(moto::ui::follow_view(state).scale > open_road);
  // South-up displayed orientation + a 90-degree manual rotation at 2x.
  state.map_projection.cos_heading = -1;
  std::int32_t lat, lon;
  CHECK(moto::ui::browse_point(state.map_projection, 0, 114, 0, 2, lat, lon));
  CHECK(lat == state.map_projection.latitude_e6);
  CHECK(lon < state.map_projection.longitude_e6 - 1100);
  moto_nav_ui_set_map_focus_callback(nullptr, nullptr);
  lv_indev_delete(input);
}

void test_diagonal_map_pixels_are_independent_of_partial_buffer_height() {
  moto_nav_ui_set_reduce_motion(1);
  moto_nav_ui_set_phone_connection(MOTO_UI_PHONE_ONLINE);
  auto state = base_state();
  fill_route(state, -1);
  fill_streets(state);
  state.road_point_count = MOTO_UI_ROAD_POINT_CAPACITY;
  state.road_polyline_count = MOTO_UI_ROAD_POLYLINE_CAPACITY;
  for (int i = 0; i < state.road_point_count; ++i) {
    // Long crossing diagonals, partially outside the viewport, exercise
    // band borders, both slope signs and the different road stroke widths.
    state.road_points[i] = {
        static_cast<std::int16_t>((i * 83) % 780 - 160),
        static_cast<std::int16_t>((i * 127) % 590 - 110)};
  }
  for (int i = 0; i < state.road_polyline_count; ++i) {
    state.road_polylines[i] = {
        static_cast<std::uint8_t>(i * 8), 8,
        static_cast<std::uint8_t>(i % 6)};
  }
  moto_nav_ui_set_state(&state);
  pump(260);
  auto* display = lv_display_get_default();
  static std::vector<std::uint8_t> short_buffer(kWidth * 40 * 2);
  static std::vector<std::uint8_t> tall_buffer(kWidth * 320 * 2);
  const auto draw_with_buffer = [display](std::vector<std::uint8_t>& buffer) {
    lv_display_set_buffers(display, buffer.data(), nullptr, buffer.size(),
                            LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_obj_invalidate(lv_screen_active());
    lv_refr_now(display);
    return shadow_frame;
  };
  const auto short_frame = draw_with_buffer(short_buffer);
  const auto tall_frame = draw_with_buffer(tall_buffer);
  CHECK(tall_frame == short_frame);
  CHECK(draw_with_buffer(short_buffer) == tall_frame);
}

}  // namespace

int main(int argc, char **argv) {
  const int buffer_rows = argc > 1 ? std::atoi(argv[1]) : 40;
  const int extra_pool_bytes = argc > 2 ? std::atoi(argv[2]) : 0;
  if(buffer_rows < 1 || buffer_rows > kHeight) return EXIT_FAILURE;
  if(extra_pool_bytes < 0) return EXIT_FAILURE;
  init_display(buffer_rows, extra_pool_bytes);

  // Production cadence: the boot animation completes before the full UI is
  // created, so settle it before moto_nav_ui_create().
  moto_nav_ui_show_boot_screen();
  pump(260);
  const Frame settled_boot = capture();
  const bool all_black = std::all_of(
      settled_boot.bytes.begin(), settled_boot.bytes.end(),
      [](std::uint8_t byte) { return byte == 0x00; });
  CHECK(all_black);

  test_frames_are_deterministic();
  test_clearing_geometry_leaves_no_residue();
  test_road_details_render_and_clear();
  test_music_page_state_and_fallback();
  test_phone_lifecycle_renders_deterministically();
  test_demo_mode_visual_contract();
  test_camera_preference_and_recording_indicator();
  test_capacity_payloads_render_stably();
  test_motion_frames_interpolate_then_settle_without_residue();
  test_map_extends_under_the_hud_and_fills_concave_buildings();
  test_hidden_display_page_falls_back_to_navigation();
  test_display_swipes_follow_visible_page_order();
  test_camera_page_controls_and_swipe();
  test_map_touch_and_battery();
  test_browse_loading_and_follow_camera();
  test_diagonal_map_pixels_are_independent_of_partial_buffer_height();

  // Terminal screens run last: they tear the full UI down.
  moto_nav_ui_show_boot_screen();
  pump(260);
  const Frame boot_again = capture();
  CHECK(std::all_of(boot_again.bytes.begin(), boot_again.bytes.end(),
                    [](std::uint8_t byte) { return byte == 0x00; }));

  moto_nav_ui_show_power_off_screen();
  pump(260);
  const Frame power_off = capture();
  moto_nav_ui_show_power_off_screen();
  pump(260);
  CHECK(power_off.hash == capture().hash);
  CHECK(power_off.hash != settled_boot.hash);

  moto_nav_ui_show_charge_screen();
  moto_nav_ui_update_charge_screen(73, true, true);
  const auto charging = capture().hash;
  moto_nav_ui_update_charge_screen(100, false, true);
  CHECK(charging != capture().hash);
  moto_nav_ui_update_charge_screen(73, true, true);
  CHECK(charging == capture().hash);

  if (failures != 0) {
    std::cerr << failures << " nav_ui render checks failed\n";
    return EXIT_FAILURE;
  }
  std::cout << "All nav_ui render checks passed\n";
  return EXIT_SUCCESS;
}
