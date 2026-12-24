#pragma once
#include "FreeRTOS.h"
void vTaskDelay(TickType_t ticks);
unsigned uxTaskGetStackHighWaterMark(void *task);
int xTaskCreatePinnedToCoreWithCaps(void (*fn)(void *), const char *name, uint32_t stack, void *arg, int prio, void *handle, int core, uint32_t caps);
