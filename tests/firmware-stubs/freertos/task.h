// SPDX-License-Identifier: MIT
#pragma once
#include "FreeRTOS.h"
inline int xTaskCreate(void(*)(void*),const char*,unsigned,void*,unsigned,void*){return pdPASS;}
