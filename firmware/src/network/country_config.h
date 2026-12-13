// SPDX-License-Identifier: GPL-3.0-only
// Modified DoubleShot GamePad Edition firmware, 2026-12-10.
#pragma once
#include <stddef.h>
#include <stdint.h>
void country_config_init();
bool country_config_ready();
void country_config_report(uint32_t sequence=0);
void country_config_request(uint32_t sequence,const uint8_t* p,size_t size);
void country_config_poll();
