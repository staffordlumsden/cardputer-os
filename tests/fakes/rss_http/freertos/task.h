#pragma once
#include "Arduino.h"
inline void vTaskDelay(unsigned ticks) { fakeNow += ticks; }
inline int xTaskCreate(void (*)(void*), const char*, int, void*, int, void*) { return 1; }
inline unsigned uxTaskGetStackHighWaterMark(void*) { return 4096; }
