#include "../../platforms/esp32/main/charge_standby.hpp"
#include <cstdlib>

using moto::power::enter_standby;

// Exercise AXP2101 register combinations and ESP reset history independently.
static_assert(enter_standby(false, false, true, true, true, true, 0x04));
static_assert(enter_standby(false, false, true, true, true, true, 0x08));
static_assert(!enter_standby(false, false, true, true, false, true, 0x01));
static_assert(!enter_standby(false, false, true, true, true, true, 0x01));
static_assert(enter_standby(false, true, false, true, true, true, 0x01));
static_assert(enter_standby(false, true, true, true, true, true, 0x01));
static_assert(enter_standby(true, false, false, false, false, false, 0));
static_assert(!enter_standby(false, false, false, true, true, true, 0x04));
static_assert(enter_standby(false, false, true, true, true, false, 0));

int main() {
    moto::power::StandbyKey key;
    // Ignore a shutdown press still held across reset.
    if(key.wants_start(true, 0) || key.wants_start(true, 5000)) return EXIT_FAILURE;
    key.wants_start(false, 5100);
    if(key.wants_start(true, 5200) || key.wants_start(false, 5300)) return EXIT_FAILURE;
    if(key.wants_start(true, 6000) || key.wants_start(true, 7199)) return EXIT_FAILURE;
    return key.wants_start(true, 7200) ? EXIT_SUCCESS : EXIT_FAILURE;
}
