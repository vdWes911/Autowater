#include "relay_controller.h"

#include <esp_log.h>
#include <string.h>
#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/timers.h"
#include "freertos/task.h"

#define STEP_GAP_MS 500      // Pause between steps
#define STEP_GRACE_MS 2000   // How late a relay timer may be before the runner steps in

static const char *TAG = "RELAY";

// Plants, Grass, Patio Grass, Front Lawn
static const gpio_num_t relay_pins[NUM_RELAYS] = {(gpio_num_t) 6, (gpio_num_t) 7, (gpio_num_t) 5, (gpio_num_t) 10};
static volatile relay_mode_t relay_modes[NUM_RELAYS] = {RELAY_MODE_OFF};
static TickType_t relay_ends[NUM_RELAYS] = {0};
static TimerHandle_t relay_timers[NUM_RELAYS] = {0};

// Everything below is shared by the web server and the runner task
static SemaphoreHandle_t run_lock;
static run_status_t run;
static bool in_gap;          // Between steps, nothing running yet
static TickType_t next_event; // End of the gap, or the latest a step may finish

static bool reached(TickType_t when) {
    return (int32_t)(xTaskGetTickCount() - when) >= 0;
}

static void relay_off(uint8_t relay_num) {
    xTimerStop(relay_timers[relay_num], 0);
    gpio_set_level(relay_pins[relay_num], 1); // HIGH = OFF for active-low relays
    relay_modes[relay_num] = RELAY_MODE_OFF;
    ESP_LOGI(TAG, "Relay %d turned OFF", relay_num + 1);
}

static void relay_on(uint8_t relay_num, relay_mode_t mode, uint32_t seconds) {
    TickType_t ticks = pdMS_TO_TICKS(seconds * 1000);
    relay_ends[relay_num] = xTaskGetTickCount() + ticks;
    relay_modes[relay_num] = mode;
    gpio_set_level(relay_pins[relay_num], 0); // LOW = ON for active-low relays

    // Changing the period also starts the timer
    if (xTimerChangePeriod(relay_timers[relay_num], ticks, 0) != pdPASS) {
        // Never leave water running without a cut-off
        ESP_LOGE(TAG, "Relay %d has no timer, switching it off", relay_num + 1);
        relay_off(relay_num);
        return;
    }
    ESP_LOGI(TAG, "Relay %d turned ON for %u seconds", relay_num + 1, (unsigned int)seconds);
}

static void relay_timer_callback(TimerHandle_t xTimer) {
    relay_off((uint8_t)(uintptr_t)pvTimerGetTimerID(xTimer));
}

// --- Runner. These helpers expect run_lock to be held. ---

static run_step_t *current(void) {
    return &run.steps[run.current_step];
}

static bool is_current(uint8_t relay_num) {
    return run.kind != RUN_NONE && current()->relay_id == relay_num;
}

static void start_step(void) {
    in_gap = false;
    next_event = xTaskGetTickCount() + pdMS_TO_TICKS(current()->duration_sec * 1000 + STEP_GRACE_MS);
    ESP_LOGI(TAG, "Step %d of %d", run.current_step + 1, run.num_steps);
    relay_on(current()->relay_id, RELAY_MODE_TIMED, current()->duration_sec);
}

static void finish_step(void) {
    if (!in_gap) relay_off(current()->relay_id);

    if (run.current_step + 1 < run.num_steps) {
        run.current_step++;
    } else if (run.num_pending > 0) {
        run.kind = RUN_QUEUE;
        run.name[0] = '\0';
        run.current_step = 0;
        run.num_steps = run.num_pending;
        memcpy(run.steps, run.pending, sizeof(run.pending));
        run.num_pending = 0;
    } else {
        ESP_LOGI(TAG, "Run finished");
        run.kind = RUN_NONE;
        return;
    }
    in_gap = true;
    next_event = xTaskGetTickCount() + pdMS_TO_TICKS(STEP_GAP_MS);
}

static void remove_at(run_step_t *steps, uint8_t *count, uint8_t i) {
    memmove(&steps[i], &steps[i + 1], (*count - i - 1) * sizeof(run_step_t));
    (*count)--;
}

// The timers still waiting: the rest of the queue, or those behind a routine
static run_step_t *find_waiting(uint8_t relay_num) {
    if (run.kind == RUN_QUEUE) {
        for (int i = run.current_step + 1; i < run.num_steps; i++) {
            if (run.steps[i].relay_id == relay_num) return &run.steps[i];
        }
    }
    for (int i = 0; i < run.num_pending; i++) {
        if (run.pending[i].relay_id == relay_num) return &run.pending[i];
    }
    return NULL;
}

static void drop_waiting(uint8_t relay_num) {
    run_step_t *step = find_waiting(relay_num);
    if (!step) return;
    if (run.kind == RUN_QUEUE) {
        remove_at(run.steps, &run.num_steps, step - run.steps);
    } else {
        remove_at(run.pending, &run.num_pending, step - run.pending);
    }
}

static void runner_task(void *arg) {
    while (1) {
        xSemaphoreTake(run_lock, portMAX_DELAY);
        if (run.kind != RUN_NONE) {
            if (in_gap) {
                if (reached(next_event)) start_step();
            } else if (relay_modes[current()->relay_id] == RELAY_MODE_OFF || reached(next_event)) {
                finish_step();
            }
        }
        xSemaphoreGive(run_lock);
        vTaskDelay(pdMS_TO_TICKS(100));
    }
}

// --- Public API ---

void relay_init(void) {
    gpio_config_t io_conf = {
        .pin_bit_mask = 0,
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE
    };

    for (int i = 0; i < NUM_RELAYS; i++) {
        io_conf.pin_bit_mask |= (1ULL << relay_pins[i]);
        gpio_set_level(relay_pins[i], 1); // Start with HIGH = OFF for active-low relays
        relay_timers[i] = xTimerCreate("relay", pdMS_TO_TICKS(1000), pdFALSE, (void *)(uintptr_t)i, relay_timer_callback);
    }
    gpio_config(&io_conf);

    run_lock = xSemaphoreCreateMutex();
    xTaskCreate(runner_task, "runner", 4096, NULL, 5, NULL);
    ESP_LOGI(TAG, "Relay controller initialized");
}

void relay_switch_on(uint8_t relay_num) {
    if (relay_num >= NUM_RELAYS) return;
    xSemaphoreTake(run_lock, portMAX_DELAY);
    drop_waiting(relay_num);
    // A station that a run is already watering keeps its timer
    if (!is_current(relay_num)) relay_on(relay_num, RELAY_MODE_MANUAL, MAX_ON_TIME_SEC);
    xSemaphoreGive(run_lock);
}

void relay_switch_off(uint8_t relay_num) {
    if (relay_num >= NUM_RELAYS) return;
    xSemaphoreTake(run_lock, portMAX_DELAY);
    drop_waiting(relay_num);
    relay_off(relay_num);
    if (is_current(relay_num)) finish_step();
    xSemaphoreGive(run_lock);
}

void relay_queue_timer(uint8_t relay_num, uint32_t seconds) {
    if (relay_num >= NUM_RELAYS) return;
    if (seconds == 0) {
        relay_switch_off(relay_num);
        return;
    }
    if (seconds > MAX_ON_TIME_SEC) seconds = MAX_ON_TIME_SEC;

    xSemaphoreTake(run_lock, portMAX_DELAY);
    run_step_t step = {.relay_id = relay_num, .duration_sec = seconds};
    run_step_t *waiting = find_waiting(relay_num);

    if (run.kind == RUN_NONE) {
        memset(&run, 0, sizeof(run));
        run.kind = RUN_QUEUE;
        run.num_steps = 1;
        run.steps[0] = step;
        start_step();
    } else if (is_current(relay_num)) {
        current()->duration_sec = seconds;
        if (!in_gap) start_step();
    } else if (waiting) {
        waiting->duration_sec = seconds;
    } else if (run.kind == RUN_ROUTINE) {
        run.pending[run.num_pending++] = step; // One slot per station, so this always fits
    } else {
        if (run.num_steps == MAX_ROUTINE_STEPS) {
            // Forget the oldest finished step. At most one step per station is unfinished.
            remove_at(run.steps, &run.num_steps, 0);
            run.current_step--;
        }
        run.steps[run.num_steps++] = step;
    }
    xSemaphoreGive(run_lock);
}

relay_mode_t relay_get_mode(uint8_t relay_num) {
    return relay_num < NUM_RELAYS ? relay_modes[relay_num] : RELAY_MODE_OFF;
}

uint32_t relay_get_remaining_time(uint8_t relay_num) {
    if (relay_get_mode(relay_num) == RELAY_MODE_OFF) return 0;
    int32_t left = (int32_t)(relay_ends[relay_num] - xTaskGetTickCount());
    return left > 0 ? (left + configTICK_RATE_HZ - 1) / configTICK_RATE_HZ : 0;
}

bool relay_start_routine(const char *name, uint8_t index, const run_step_t *steps, uint8_t num_steps) {
    if (num_steps == 0 || num_steps > MAX_ROUTINE_STEPS) return false;

    xSemaphoreTake(run_lock, portMAX_DELAY);
    bool idle = run.kind == RUN_NONE;
    if (idle) {
        memset(&run, 0, sizeof(run));
        run.kind = RUN_ROUTINE;
        run.routine_index = index;
        strncpy(run.name, name, sizeof(run.name) - 1);
        run.num_steps = num_steps;
        memcpy(run.steps, steps, num_steps * sizeof(run_step_t));
        start_step();
    }
    xSemaphoreGive(run_lock);
    return idle;
}

void relay_skip_step(void) {
    xSemaphoreTake(run_lock, portMAX_DELAY);
    if (run.kind != RUN_NONE) finish_step();
    xSemaphoreGive(run_lock);
}

void relay_stop_all(void) {
    xSemaphoreTake(run_lock, portMAX_DELAY);
    memset(&run, 0, sizeof(run));
    for (int i = 0; i < NUM_RELAYS; i++) relay_off(i);
    xSemaphoreGive(run_lock);
}

void relay_get_run_status(run_status_t *out) {
    xSemaphoreTake(run_lock, portMAX_DELAY);
    *out = run;
    if (run.kind != RUN_NONE) {
        out->step_remaining_sec = in_gap ? current()->duration_sec : relay_get_remaining_time(current()->relay_id);
    }
    xSemaphoreGive(run_lock);
}
