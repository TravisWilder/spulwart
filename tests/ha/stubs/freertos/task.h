// Tasks as threads, with the notifications ha.cpp uses (ha_test.cpp).
#pragma once
#include "FreeRTOS.h"
struct FakeTask;
typedef FakeTask *TaskHandle_t;
typedef enum { eSetBits } eNotifyAction;
void vTaskDelay(TickType_t ticks);
void vTaskDelete(TaskHandle_t task);
BaseType_t xTaskCreatePinnedToCore(void (*fn)(void *), const char *name, uint32_t stack, void *arg, int prio, TaskHandle_t *handle, int core);
BaseType_t xTaskNotify(TaskHandle_t task, uint32_t bits, eNotifyAction action);
BaseType_t xTaskNotifyWait(uint32_t clear_before, uint32_t clear_after, uint32_t *value, TickType_t ticks);
