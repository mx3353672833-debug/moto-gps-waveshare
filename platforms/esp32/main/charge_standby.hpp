#pragma once

#include <cstdint>

namespace moto::power {

// AXP2101 PWRON_STATUS bits 2/3 report USB insertion or recovery of a
// charging cell above the power-on threshold. Bit 0 reports a physical key.
constexpr bool enter_standby(bool requested, bool saved_off, bool cold_start,
                             bool status_known, bool usb, bool source_known,
                             std::uint8_t source) {
  if (requested) return true;
  if (status_known && !usb) return false;
  if (saved_off) return true;
  if (!cold_start) return false;
  if (source_known && (source & 0x0c)) return true;
  if (source_known && (source & 0x01)) return false;
  return usb && !source_known;
}

struct StandbyKey {
  bool armed = false;
  bool down = false;
  std::uint64_t since = 0;

  bool wants_start(bool pressed, std::uint64_t now) {
    if (!pressed) {
      armed = true;
      down = false;
    } else if (armed && !down) {
      since = now;
      down = true;
    }
    return down && now - since >= 1200;
  }
};
}  // namespace moto::power
