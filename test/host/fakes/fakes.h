#pragma once
// Just enough of ESP-IDF and FreeRTOS to run the firmware's logic on a computer,
// with a clock that only moves when a test says so.
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

// --- esp_err, esp_log ---
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_ERR_NO_MEM 0x101
#define ESP_ERR_INVALID_ARG 0x102
#define ESP_ERR_INVALID_SIZE 0x104
#define ESP_ERR_NVS_NOT_FOUND 0x1102
#define ESP_ERR_NVS_NOT_ENOUGH_SPACE 0x1105
#define esp_err_to_name(err) ((void)(err), "error")
#define ESP_LOGI(tag, ...) do { (void)(tag); if (0) printf(__VA_ARGS__); } while (0)
#define ESP_LOGE ESP_LOGI

// --- FreeRTOS ---
typedef uint32_t TickType_t;
typedef int BaseType_t;
typedef struct fake_timer *TimerHandle_t;
typedef struct fake_mutex *SemaphoreHandle_t;
typedef void (*TaskFunction_t)(void *);
typedef void (*TimerCallbackFunction_t)(TimerHandle_t);
#define configTICK_RATE_HZ 100
#define pdMS_TO_TICKS(ms) ((TickType_t)((uint64_t)(ms) * configTICK_RATE_HZ / 1000))
#define portMAX_DELAY UINT32_MAX
#define pdFALSE 0
#define pdPASS 1
#define pdFAIL 0

TickType_t xTaskGetTickCount(void);
void vTaskDelay(TickType_t ticks);
BaseType_t xTaskCreate(TaskFunction_t task, const char *name, uint32_t stack, void *arg, int priority, void *handle);
SemaphoreHandle_t xSemaphoreCreateMutex(void);
BaseType_t xSemaphoreTake(SemaphoreHandle_t mutex, TickType_t wait);
BaseType_t xSemaphoreGive(SemaphoreHandle_t mutex);
TimerHandle_t xTimerCreate(const char *name, TickType_t period, int reload, void *id, TimerCallbackFunction_t callback);
BaseType_t xTimerStop(TimerHandle_t timer, TickType_t wait);
BaseType_t xTimerChangePeriod(TimerHandle_t timer, TickType_t period, TickType_t wait);
void *pvTimerGetTimerID(TimerHandle_t timer);

// --- GPIO ---
typedef int gpio_num_t;
typedef struct {
    uint64_t pin_bit_mask;
    int mode, pull_up_en, pull_down_en, intr_type;
} gpio_config_t;
enum { GPIO_MODE_OUTPUT = 1, GPIO_PULLUP_DISABLE = 0, GPIO_PULLDOWN_DISABLE = 0, GPIO_INTR_DISABLE = 0 };
esp_err_t gpio_set_level(gpio_num_t pin, uint32_t level);
esp_err_t gpio_config(const gpio_config_t *config);

// --- NVS, holding a single blob ---
typedef int nvs_handle_t;
enum { NVS_READONLY, NVS_READWRITE };
esp_err_t nvs_open(const char *name, int mode, nvs_handle_t *out);
esp_err_t nvs_set_blob(nvs_handle_t nvs, const char *key, const void *data, size_t size);
esp_err_t nvs_get_blob(nvs_handle_t nvs, const char *key, void *out, size_t *size);
esp_err_t nvs_commit(nvs_handle_t nvs);
void nvs_close(nvs_handle_t nvs);
esp_err_t nvs_flash_init(void);

// --- OTA. test_main.c provides these. ---
typedef struct { int unused; } esp_partition_t;
typedef enum { ESP_OTA_IMG_NEW, ESP_OTA_IMG_PENDING_VERIFY, ESP_OTA_IMG_VALID } esp_ota_img_states_t;
const esp_partition_t *esp_ota_get_running_partition(void);
esp_err_t esp_ota_get_state_partition(const esp_partition_t *partition, esp_ota_img_states_t *state);
esp_err_t esp_ota_mark_app_valid_cancel_rollback(void);
esp_err_t esp_ota_mark_app_invalid_rollback_and_reboot(void);

// --- For the tests ---
void fake_reset(TickType_t now);     // Forget everything and set the clock
void fake_advance_ms(uint32_t ms);   // Run timers and the created task for this long
bool fake_pin_is_low(gpio_num_t pin);
extern bool fake_timers_refuse;      // Starting a timer fails
extern bool fake_timers_never_fire;
extern bool fake_nvs_full;
extern char fake_blob[8192];
extern size_t fake_blob_size;
extern void (*fake_every_tick)(void);

extern int tests_failed;
#define CHECK(condition) do { if (!(condition)) { \
    printf("  FAILED %s:%d: %s\n", __FILE__, __LINE__, #condition); tests_failed++; } } while (0)
#define RUN(test) do { printf("%s\n", #test); test(); } while (0)
