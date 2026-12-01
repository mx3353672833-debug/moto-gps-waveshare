#pragma once

#include "lvgl.h"

void start_doudou_standby(const uint8_t* pixels, int (*local_minute)());
void stop_doudou_standby();
void set_doudou_navigation_active(bool active);
