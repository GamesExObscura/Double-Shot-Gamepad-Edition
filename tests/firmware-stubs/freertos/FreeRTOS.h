// SPDX-License-Identifier: MIT
// Host-only deterministic fixtures; never included in the device firmware build.
#pragma once
#include <cstdint>
using TickType_t=std::uint32_t;
constexpr int pdTRUE=1,pdFALSE=0,pdPASS=1;
#define pdMS_TO_TICKS(ms) (ms)
