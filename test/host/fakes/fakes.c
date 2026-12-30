#include "fakes.h"
#include <setjmp.h>
#include <string.h>

int tests_failed;
bool fake_timers_refuse, fake_timers_never_fire, fake_nvs_full;
void (*fake_every_tick)(void);

// --- Clock, timers and the one task ---

struct fake_timer {
    TickType_t period, due;
    bool active;
    void *id;
    TimerCallbackFunction_t callback;
};
struct fake_mutex { bool taken; };

static struct fake_timer timers[16];
static int num_timers;
static struct fake_mutex mutex;
static TickType_t now, target;
static TaskFunction_t task;
static bool in_task;
static jmp_buf task_paused;

TickType_t xTaskGetTickCount(void) { return now; }

static void tick(void) {
    now++;
    for (int i = 0; i < num_timers; i++) {
        if (timers[i].active && timers[i].due == now && !fake_timers_never_fire) {
            timers[i].active = false;
            timers[i].callback(&timers[i]);
        }
    }
    if (fake_every_tick) fake_every_tick();
}

// A task's loop starts afresh after each delay, so it can be left here once the
// time is up, and called again later
void vTaskDelay(TickType_t ticks) {
    while (ticks--) {
        tick();
        if (in_task && now == target) longjmp(task_paused, 1);
    }
}

void fake_advance_ms(uint32_t ms) {
    target = now + pdMS_TO_TICKS(ms);
    if (now == target) return;
    in_task = true;
    if (setjmp(task_paused) == 0) task(NULL);
    in_task = false;
}

BaseType_t xTaskCreate(TaskFunction_t fn, const char *name, uint32_t stack, void *arg, int priority, void *handle) {
    (void)name; (void)stack; (void)arg; (void)priority; (void)handle;
    task = fn;
    return pdPASS;
}

SemaphoreHandle_t xSemaphoreCreateMutex(void) { return &mutex; }

BaseType_t xSemaphoreTake(SemaphoreHandle_t m, TickType_t wait) {
    (void)wait;
    if (m->taken) {
        printf("  Deadlock: the lock is already held\n");
        exit(1);
    }
    m->taken = true;
    return pdPASS;
}

BaseType_t xSemaphoreGive(SemaphoreHandle_t m) {
    m->taken = false;
    return pdPASS;
}

TimerHandle_t xTimerCreate(const char *name, TickType_t period, int reload, void *id, TimerCallbackFunction_t callback) {
    (void)name; (void)reload;
    timers[num_timers] = (struct fake_timer){.period = period, .id = id, .callback = callback};
    return &timers[num_timers++];
}

BaseType_t xTimerStop(TimerHandle_t timer, TickType_t wait) {
    (void)wait;
    timer->active = false;
    return pdPASS;
}

BaseType_t xTimerChangePeriod(TimerHandle_t timer, TickType_t period, TickType_t wait) {
    (void)wait;
    if (fake_timers_refuse) return pdFAIL;
    timer->period = period;
    timer->due = now + period;
    timer->active = true;
    return pdPASS;
}

void *pvTimerGetTimerID(TimerHandle_t timer) { return timer->id; }

// --- GPIO ---

static uint64_t pins_low = UINT64_MAX;

esp_err_t gpio_set_level(gpio_num_t pin, uint32_t level) {
    if (level) pins_low &= ~(1ULL << pin); else pins_low |= 1ULL << pin;
    return ESP_OK;
}

// The relays are active-low, so a pin must be high before it becomes an output
esp_err_t gpio_config(const gpio_config_t *config) {
    CHECK((pins_low & config->pin_bit_mask) == 0);
    return ESP_OK;
}

bool fake_pin_is_low(gpio_num_t pin) { return pins_low >> pin & 1; }

// --- NVS ---

char fake_blob[8192];
size_t fake_blob_size;

esp_err_t nvs_open(const char *name, int mode, nvs_handle_t *out) {
    (void)name;
    *out = 1;
    return mode == NVS_READONLY && !fake_blob_size ? ESP_ERR_NVS_NOT_FOUND : ESP_OK;
}

esp_err_t nvs_set_blob(nvs_handle_t nvs, const char *key, const void *data, size_t size) {
    (void)nvs; (void)key;
    if (fake_nvs_full || size > sizeof(fake_blob)) return ESP_ERR_NVS_NOT_ENOUGH_SPACE;
    memcpy(fake_blob, data, size);
    fake_blob_size = size;
    return ESP_OK;
}

esp_err_t nvs_get_blob(nvs_handle_t nvs, const char *key, void *out, size_t *size) {
    (void)nvs; (void)key;
    if (!fake_blob_size) return ESP_ERR_NVS_NOT_FOUND;
    if (out) memcpy(out, fake_blob, fake_blob_size);
    *size = fake_blob_size;
    return ESP_OK;
}

esp_err_t nvs_commit(nvs_handle_t nvs) { (void)nvs; return ESP_OK; }
void nvs_close(nvs_handle_t nvs) { (void)nvs; }

void fake_reset(TickType_t start) {
    now = start;
    num_timers = 0;
    mutex.taken = false;
    pins_low = UINT64_MAX;
    fake_blob_size = 0;
    fake_timers_refuse = fake_timers_never_fire = fake_nvs_full = false;
    fake_every_tick = NULL;
}
