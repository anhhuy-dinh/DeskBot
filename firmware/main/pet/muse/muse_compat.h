// DeskBot stand-ins for the Muse gadget SDK pieces the ported Link setup code
// (ble_server.c, Apache-2.0, see components/MUSE_NOTICE.md) calls but DeskBot
// does not have: the stack monitor, PSRAM helper tasks and Muse's config_store.
// Everything here is a no-op or a thin bridge; no Muse logic lives here.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "sdkconfig.h"

// The Muse SDK's Kconfig (esp32/main/Kconfig.projbuild) default for the attested
// signer's epoch. Community pairing (DeskBot) always sends epoch 0; link_pairing.c
// names this only on the eFuse-signer path.
#ifndef CONFIG_HOMEHUB_PAIRING_AUTH_EPOCH
#define CONFIG_HOMEHUB_PAIRING_AUTH_EPOCH 1
#endif

#ifdef __cplusplus
extern "C" {
#endif

// stack_monitor.h: Muse logs each task's stack high-water mark. Not used here.
typedef struct {
    uint32_t min_free;
    uint32_t reported;
} stack_monitor_t;
#define STACK_MONITOR_INIT { UINT32_MAX, 0 }
static inline void stack_monitor_record(stack_monitor_t *state) { (void)state; }

// helper_task.h: Muse may put short-lived setup task stacks in PSRAM. DeskBot
// runs code from flash (no SPIRAM_FETCH_INSTRUCTIONS), so a task that writes NVS
// must keep an internal stack: plain xTaskCreate / vTaskDelete.
static inline BaseType_t helper_task_create(TaskFunction_t fn, const char *name, uint32_t stack_bytes,
                                            void *arg, UBaseType_t priority, TaskHandle_t *out) {
    return xTaskCreate(fn, name, stack_bytes, arg, priority, out);
}
static inline void helper_task_delete(TaskHandle_t task) { vTaskDelete(task); }

// config_store.h's config_setup_complete(): the "setup_complete" marker in the
// "muse" NVS namespace (muse_store.cc).
bool config_setup_complete(void);

#ifdef __cplusplus
}
#endif
