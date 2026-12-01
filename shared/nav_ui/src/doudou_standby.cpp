#include "doudou_standby.hpp"

#include <cstdio>
#ifdef ESP_PLATFORM
#include "esp_log.h"
#endif

LV_FONT_DECLARE(doudou_clock_font);

namespace {
lv_obj_t* overlay;
lv_obj_t* eyes;
lv_image_dsc_t portrait_image{};
lv_image_dsc_t eye_images[5]{};
lv_timer_t* blink_timer;
unsigned blink_step;
constexpr unsigned blink_delays[] = {1700, 100, 130, 100, 1500};

void bind_pixels(lv_image_dsc_t& image, const uint8_t* data, unsigned width, unsigned height) {
  image.header.magic = LV_IMAGE_HEADER_MAGIC;
  image.header.cf = LV_COLOR_FORMAT_RGB565;
  image.header.w = width;
  image.header.h = height;
  image.header.stride = width * 2;
  image.data_size = width * height * 2;
  image.data = data;
}

void blink(lv_timer_t* timer) {
  blink_step = (blink_step + 1) % 5;
  lv_image_set_src(eyes, &eye_images[blink_step]);
  lv_timer_set_period(timer, blink_delays[blink_step]);
#ifdef ESP_PLATFORM
  static bool reported_cycle = false;
  if (!reported_cycle && blink_step == 4) {
    ESP_LOGI("standby", "Completed first blink cycle");
    reported_cycle = true;
  }
#endif
}
lv_obj_t* clock_label;
lv_timer_t* idle_timer;
bool navigation_active;
int (*read_minute)();
int displayed_minute = -2;

void update_clock() {
  const int minute = read_minute();
  if (minute == displayed_minute) return;
  displayed_minute = minute;
  char text[6] = "--:--";
  if (minute >= 0 && minute < 1440) {
    std::snprintf(text, sizeof(text), "%02d:%02d", minute / 60, minute % 60);
  }
  lv_label_set_text(clock_label, text);
  const int leading_one_offset = text[0] == '1' ? -5 : 0;
  lv_obj_align(clock_label, LV_ALIGN_CENTER, leading_one_offset, 0);
}

void check_idle(lv_timer_t*) {
  if (navigation_active) return;
  if (lv_obj_has_flag(overlay, LV_OBJ_FLAG_HIDDEN)) {
    if (lv_display_get_inactive_time(lv_obj_get_display(overlay)) < 300000U) return;
    lv_obj_remove_flag(overlay, LV_OBJ_FLAG_HIDDEN);
    lv_timer_resume(blink_timer);
  }
  update_clock();
}

void dismiss_overlay() {
  lv_timer_pause(blink_timer);
  lv_obj_add_flag(overlay, LV_OBJ_FLAG_HIDDEN);
  lv_display_trigger_activity(lv_obj_get_display(overlay));
}

void wake(lv_event_t* event) {
  lv_indev_wait_release(lv_event_get_indev(event));
  dismiss_overlay();
}

void mark_release(lv_event_t* event) {
  auto* input = static_cast<lv_indev_t*>(lv_event_get_current_target(event));
  lv_display_trigger_activity(lv_indev_get_display(input));
}
}

void start_doudou_standby(const uint8_t* pixels, int (*local_minute)()) {
  read_minute = local_minute;
  overlay = lv_obj_create(lv_layer_top());
  lv_obj_remove_style_all(overlay);
  lv_obj_set_size(overlay, lv_pct(100), lv_pct(100));
  lv_obj_set_style_bg_color(overlay, lv_color_hex(0xebeaf0), 0);
  lv_obj_set_style_bg_opa(overlay, LV_OPA_COVER, 0);
  lv_obj_remove_flag(overlay, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_flag(overlay, LV_OBJ_FLAG_CLICKABLE);
  auto* portrait = lv_image_create(overlay);
  bind_pixels(portrait_image, pixels, 466, 466);
  lv_image_set_src(portrait, &portrait_image);
  lv_obj_center(portrait);
  lv_obj_remove_flag(portrait, LV_OBJ_FLAG_CLICKABLE);
  pixels += portrait_image.data_size;
  for (auto& eye_image : eye_images) {
    bind_pixels(eye_image, pixels, 164, 92);
    pixels += eye_image.data_size;
  }
  eyes = lv_image_create(overlay);
  lv_image_set_src(eyes, &eye_images[0]);
  lv_obj_set_pos(eyes, 148, 160);
  lv_obj_remove_flag(eyes, LV_OBJ_FLAG_CLICKABLE);
  blink_timer = lv_timer_create(blink, blink_delays[0], nullptr);
  lv_obj_t* badge = lv_obj_create(overlay);
  lv_obj_remove_style_all(badge);
  lv_obj_set_size(badge, 96, 40);
  lv_obj_align(badge, LV_ALIGN_BOTTOM_MID, 0, -48);
  lv_obj_set_style_radius(badge, 20, 0);
  lv_obj_set_style_bg_color(badge, lv_color_white(), 0);
  lv_obj_set_style_bg_opa(badge, 216, 0);
  lv_obj_remove_flag(badge, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_remove_flag(badge, LV_OBJ_FLAG_SCROLLABLE);
  clock_label = lv_label_create(badge);
  lv_obj_remove_flag(clock_label, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_style_text_font(clock_label, &doudou_clock_font, 0);
  lv_obj_set_style_text_color(clock_label, lv_color_hex(0x37343d), 0);
  update_clock();
  lv_obj_add_event_cb(overlay, wake, LV_EVENT_PRESSED, nullptr);
  for (auto* input = lv_indev_get_next(nullptr); input; input = lv_indev_get_next(input)) {
    if (lv_indev_get_type(input) == LV_INDEV_TYPE_POINTER) {
      lv_indev_add_event_cb(input, mark_release, LV_EVENT_RELEASED, nullptr);
    }
  }
  idle_timer = lv_timer_create(check_idle, 250, nullptr);
}

void stop_doudou_standby() {
  if (!idle_timer) return;
  lv_timer_pause(idle_timer);
  lv_timer_pause(blink_timer);
  lv_obj_add_flag(overlay, LV_OBJ_FLAG_HIDDEN);
}

void set_doudou_navigation_active(bool active) {
  if (!idle_timer || navigation_active == active) return;
  navigation_active = active;
  dismiss_overlay();
}
