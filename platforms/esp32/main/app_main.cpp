#include <cstdint>

#include "ble_nav_transport_nimble.h"
#include "board_port.h"
#include "charge_standby.hpp"
#include "esp_attr.h"
#include "esp_system.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "esp_err.h"
#include "esp_log.h"
#include "esp_sleep.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "moto_nav_presenter.hpp"
#include "moto_nav_ui.h"
#include "motion_heading_sensor.h"
#include "phone_nav_bridge.h"

namespace {
constexpr char kTag[] = "moto_gps";
constexpr std::uint64_t kPowerHoldMs = 3'000;

moto::ble::AckStatus receive_phone_message(
    const moto::ble::ReassembledMessage& message, void* context) {
  return static_cast<PhoneNavBridge*>(context)->on_message(message);
}

void update_phone_link(bool active, void* context) {
  static_cast<PhoneNavBridge*>(context)->on_link_state(active);
}

void update_motion_heading(float heading_rate_dps, std::uint64_t sample_ms,
                           void* context) {
  static_cast<PhoneNavBridge*>(context)->on_imu_sample(heading_rate_dps,
                                                       sample_ms);
}

void demo_tick_task(void* context) {
  auto* bridge = static_cast<PhoneNavBridge*>(context);
  while (true) {
    const auto now_ms = static_cast<std::uint64_t>(esp_timer_get_time()) /
                        1'000U;
    bridge->update_demo(now_ms);
    // Match the display and route interpolation at 40 Hz. Keeping all three
    // clocks phase-compatible avoids periodic long frame gaps.
    vTaskDelay(pdMS_TO_TICKS(25));
  }
}

constexpr std::uint32_t kChargeRestart = 0x43524745;
RTC_NOINIT_ATTR std::uint32_t restart_mode;
nvs_handle_t power_store;
bool saved_off;

void remember_off(bool off) {
  if (!power_store || saved_off == off) return;
  esp_err_t result = nvs_set_u8(power_store, "off", off);
  if (result == ESP_OK) result = nvs_commit(power_store);
  if (result == ESP_OK) saved_off = off;
  else ESP_LOGW(kTag, "could not save power state: %s", esp_err_to_name(result));
}

void switch_off() {
  if (board_port_lock(UINT32_MAX)) {
    board_port_set_panel_visible(false);
    board_port_unlock();
  }
  board_battery_t battery{};
  if (board_port_read_battery(&battery) != ESP_OK || battery.usb_present) {
    restart_mode = kChargeRestart;
    esp_restart();
  }
  const esp_err_t result = board_port_power_off();
  vTaskDelay(pdMS_TO_TICKS(500));
  ESP_LOGW(kTag, "PMIC rails still on after shutdown (%s)", esp_err_to_name(result));
  while (board_port_power_button_pressed()) vTaskDelay(pdMS_TO_TICKS(20));
  // A cable plugged during rail shutdown must still reach the charge screen.
  if (board_port_read_battery(&battery) == ESP_OK && battery.usb_present) {
    restart_mode = kChargeRestart;
    esp_restart();
  }
  ESP_ERROR_CHECK(esp_sleep_enable_ext1_wakeup_io(1ULL << 3, ESP_EXT1_WAKEUP_ANY_HIGH));
  // The PMIC normally cuts the battery rails. If they remain up, sample VBUS
  // between light sleeps so inserting a cable can still bring up standby.
  ESP_ERROR_CHECK(esp_sleep_enable_timer_wakeup(1000000));
  while (true) {
    esp_light_sleep_start();
    if (board_port_read_battery(&battery) == ESP_OK && battery.usb_present) {
      restart_mode = kChargeRestart;
      esp_restart();
    }
    if (board_port_power_button_pressed() ||
        esp_sleep_get_wakeup_cause() == ESP_SLEEP_WAKEUP_EXT1) esp_restart();
    vTaskDelay(pdMS_TO_TICKS(20));
  }
}

void handle_charge_startup(lv_display_t* display) {
  if (nvs_flash_init() == ESP_OK &&
      nvs_open("moto_power", NVS_READWRITE, &power_store) == ESP_OK) {
    std::uint8_t off = 0;
    saved_off = nvs_get_u8(power_store, "off", &off) == ESP_OK && off;
  }
  board_battery_t battery{false, false, -1};
  const bool known = board_port_read_battery(&battery) == ESP_OK;
  std::uint8_t source = 0;
  const bool source_known = board_port_power_on_source(&source) == ESP_OK;
  const auto reason = esp_reset_reason();
  const bool requested = reason == ESP_RST_SW && restart_mode == kChargeRestart;
  restart_mode = 0;
  ESP_LOGI(kTag, "power state: reset=%d source=0x%02x saved_off=%d usb=%d charging=%d soc=%d",
           static_cast<int>(reason), source, saved_off, battery.usb_present,
           battery.charging, battery.percent);
  if (moto::power::enter_standby(requested, saved_off, reason == ESP_RST_POWERON,
                                 known, battery.usb_present, source_known, source)) {
    remember_off(true);
    ESP_LOGI(kTag, "charge standby, PMIC source=0x%02x", source);
    board_port_lock(UINT32_MAX);
    moto_nav_ui_show_charge_screen();
    lv_display_trigger_activity(display);
    board_port_unlock();
    moto::power::StandbyKey key;
    unsigned unplugged_samples = 0;
    std::int64_t poll_at = 0;
    bool visible = false;
    while (true) {
      const std::int64_t now = esp_timer_get_time() / 1000;
      const bool pressed = board_port_power_button_pressed();
      if (key.wants_start(pressed, now)) break;
      const bool poll = now >= poll_at;
      if (poll) {
        poll_at = now + 500;
        if (board_port_read_battery(&battery) == ESP_OK) {
          unplugged_samples = battery.usb_present ? 0 : unplugged_samples + 1;
        } else {
          battery.percent = -1;
          unplugged_samples = 0;
        }
        if (unplugged_samples >= 3) switch_off();
      }
      board_port_lock(UINT32_MAX);
      if (pressed && key.armed) lv_display_trigger_activity(display);
      if (poll) moto_nav_ui_update_charge_screen(battery.percent, battery.charging,
                                                 battery.usb_present);
      const bool show = lv_display_get_inactive_time(display) < 8000;
      if (show != visible) {
        if (show) lv_refr_now(display);
        if (board_port_set_panel_visible(show) == ESP_OK) {
          visible = show;
          ESP_LOGI(kTag, "charge display %s, soc=%d", show ? "awake" : "asleep", battery.percent);
        }
      }
      board_port_unlock();
      vTaskDelay(pdMS_TO_TICKS(40));
    }
    board_port_lock(UINT32_MAX);
    board_port_set_panel_visible(false);
    board_port_unlock();
  }
  remember_off(false);
}

void power_button_task(void*) {
  std::uint64_t pressed_since_ms = 0;
  // The AXP2101 needs roughly a one-second press to power the board on, so
  // the task usually starts while the user is still holding PWR. Arm the
  // hold-to-shutdown detector only after the line has been seen low once;
  // otherwise the tail of the power-on press is counted as a new 3-second
  // hold and the freshly booted unit switches itself off.
  bool released_once = false;
  std::uint64_t battery_due_ms = 0;
  while (true) {
    const std::uint64_t now_ms =
        static_cast<std::uint64_t>(esp_timer_get_time()) / 1'000U;
    if (now_ms >= battery_due_ms) {
      board_battery_t battery{false, false, -1};
      board_port_read_battery(&battery);
      if (board_port_lock(UINT32_MAX)) {
        moto_nav_ui_set_battery(battery.percent, battery.charging);
        board_port_unlock();
      }
      battery_due_ms = now_ms + 5000;
    }
    if (!board_port_power_button_pressed()) {
      if (!released_once) {
        released_once = true;
        ESP_LOGI(kTag, "PWR ready: button released, hold detection armed");
      }
      pressed_since_ms = 0;
      vTaskDelay(pdMS_TO_TICKS(20));
      continue;
    }
    if (!released_once) {
      // Startup press still in progress; do not start the hold timer.
      vTaskDelay(pdMS_TO_TICKS(20));
      continue;
    }
    if (pressed_since_ms == 0) {
      pressed_since_ms = now_ms;
      ESP_LOGI(kTag, "PWR press started");
    } else if (now_ms - pressed_since_ms >= kPowerHoldMs) {
      ESP_LOGI(kTag, "PWR held for 3 seconds; requesting shutdown");
      if (board_port_lock(UINT32_MAX)) {
        moto_nav_ui_show_power_off_screen();
        board_port_unlock();
      }
      vTaskDelay(pdMS_TO_TICKS(300));
      remember_off(true);
      switch_off();
    }
    vTaskDelay(pdMS_TO_TICKS(20));
  }
}
} // namespace

extern "C" void app_main(void) {
  static_assert(MOTO_DISPLAY_WIDTH == MOTO_UI_CANVAS_WIDTH &&
                    MOTO_DISPLAY_HEIGHT == MOTO_UI_CANVAS_HEIGHT,
                "The board and shared UI canvas must have one resolution");
  static_assert(LV_COLOR_DEPTH == MOTO_DISPLAY_BITS_PER_PIXEL,
                "Firmware and Web must both build the shared UI as RGB565");

  ESP_LOGI(kTag, "starting %dx%d RGB565 firmware target",
           MOTO_DISPLAY_WIDTH, MOTO_DISPLAY_HEIGHT);

  const esp_err_t init_result = board_port_init();
  if (init_result != ESP_OK) {
    ESP_LOGE(kTag, "board initialization stopped before shared UI startup: %s",
             esp_err_to_name(init_result));
    vTaskDelete(nullptr);
    return;
  }

  lv_display_t *const display = board_port_get_display();
  if (display == nullptr) {
    ESP_LOGE(kTag, "board port returned no LVGL display");
    vTaskDelete(nullptr);
    return;
  }

  if (lv_display_get_horizontal_resolution(display) != MOTO_DISPLAY_WIDTH ||
      lv_display_get_vertical_resolution(display) != MOTO_DISPLAY_HEIGHT ||
      lv_display_get_color_format(display) != LV_COLOR_FORMAT_RGB565) {
    ESP_LOGE(kTag, "board display violates the shared RGB565 portability "
                   "contract");
    vTaskDelete(nullptr);
    return;
  }

  handle_charge_startup(display);

  if (!board_port_lock(UINT32_MAX)) {
    ESP_LOGE(kTag, "could not acquire LVGL lock");
    vTaskDelete(nullptr);
    return;
  }

  moto_nav_ui_show_boot_screen();
  // Commit the deliberately black first animation frame while the physical
  // panel is still hidden, then reveal it.  This removes the white frame that
  // used to leak from LVGL's default startup screen.
  lv_refr_now(display);
  const esp_err_t reveal_result = board_port_reveal_display();
  if (reveal_result != ESP_OK) {
    ESP_LOGE(kTag, "could not reveal boot animation: %s",
             esp_err_to_name(reveal_result));
  }
  board_port_unlock();

  // Give the display worker enough time to commit the monochrome power-on
  // frame before constructing the full production UI.
  vTaskDelay(pdMS_TO_TICKS(1'250));

  if (!board_port_lock(UINT32_MAX)) {
    ESP_LOGE(kTag, "could not reacquire LVGL lock after boot screen");
    vTaskDelete(nullptr);
    return;
  }

  moto_nav_ui_create();
  static moto::nav::NavPresenter presenter;
  static PhoneNavBridge phone_bridge(presenter);
  static BleNavTransport transport;
  // NavSnapshot contains the complete bounded roads/buildings window and is
  // several kilobytes.  A temporary here inflates app_main's stack frame for
  // the entire display/BSP startup call chain, which can trip the FreeRTOS
  // main-task canary before this line is even reached.  Keep the immutable
  // initial state in static storage just like the bridge's retained snapshots.
  static const moto::nav::NavSnapshot initial_snapshot{};
  presenter.update(initial_snapshot);
  presenter.apply_to_lvgl();
  moto_nav_ui_set_music_page_enabled(0);
  phone_bridge.install_ui_callbacks();
  // Radio calibration may write flash. Finish the last PSRAM-backed SPI
  // transfer and hold the display worker until controller startup returns.
  ESP_ERROR_CHECK(board_port_wait_display_idle());

  if (!phone_bridge.start_renderer()) {
    board_port_unlock();
    ESP_LOGE(kTag, "UI renderer startup failed; BLE was not started");
    vTaskDelete(nullptr);
    return;
  }

  phone_bridge.set_sender(BleNavTransport::send_from_bridge, &transport);
  transport.set_callbacks(receive_phone_message, update_phone_link,
                          &phone_bridge);
  const esp_err_t ble_result = transport.start();
  board_port_unlock();
  if (ble_result != ESP_OK) {
    ESP_LOGE(kTag, "BLE startup failed; display remains in offline mode: %s",
             esp_err_to_name(ble_result));
  }

  static MotionHeadingSensor motion_sensor;
  const esp_err_t motion_result = motion_sensor.start(update_motion_heading,
                                                      &phone_bridge);
  if (motion_result != ESP_OK) {
    ESP_LOGW(kTag, "QMI8658 heading assist could not start: %s",
             esp_err_to_name(motion_result));
  }

  // Demo generation fills the retained snapshot in place, but geometry and
  // LVGL projection still use deeper C++ call frames than a trivial task.
  if (xTaskCreate(demo_tick_task, "moto_demo", 6'144, &phone_bridge, 2,
                  nullptr) != pdPASS) {
    ESP_LOGW(kTag, "navigation demo task could not start");
  }
  if (xTaskCreate(power_button_task, "moto_power", 4'608, nullptr, 3,
                  nullptr) != pdPASS) {
    ESP_LOGW(kTag, "PWR long-hold task could not start");
  }

  ESP_LOGI(kTag,
           "iPhone BLE + QMI heading -> NavPresenter -> shared LVGL running");
  vTaskDelete(nullptr);
}
