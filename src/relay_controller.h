#pragma once
#include <stdint.h>
#include <stdbool.h>

#define NUM_RELAYS 4
#define MAX_ON_TIME_SEC 1200 // 20 minutes fallback
#define MAX_ROUTINE_STEPS 16

typedef enum {
    RELAY_MODE_OFF = 0,
    RELAY_MODE_MANUAL,
    RELAY_MODE_TIMED
} relay_mode_t;

// What the runner is working through. Stations started with a timer form a
// queue, which runs exactly like a routine that was never saved.
typedef enum {
    RUN_NONE = 0,
    RUN_ROUTINE,
    RUN_QUEUE
} run_kind_t;

typedef struct {
    uint8_t relay_id;
    uint16_t duration_sec;
} run_step_t;

typedef struct {
    run_kind_t kind;
    char name[32];
    uint8_t routine_index; // Only meaningful for RUN_ROUTINE
    uint8_t current_step;
    uint8_t num_steps;
    run_step_t steps[MAX_ROUTINE_STEPS];
    uint32_t step_remaining_sec;
    // Timers added while a routine runs. They become a queue once it ends.
    run_step_t pending[NUM_RELAYS];
    uint8_t num_pending;
} run_status_t;

void relay_init(void);

// Switch a station on now, without queueing. Stops after MAX_ON_TIME_SEC.
void relay_switch_on(uint8_t relay_num);

// Switch a station off and drop any timer it is waiting for. If it is the
// current step of a run, the run moves on to the next step.
void relay_switch_off(uint8_t relay_num);

// Water a station for a while. Starts now if nothing is running, otherwise
// waits its turn. A station that is already running or waiting gets the new time.
void relay_queue_timer(uint8_t relay_num, uint32_t seconds);

relay_mode_t relay_get_mode(uint8_t relay_num);
uint32_t relay_get_remaining_time(uint8_t relay_num);

// Returns false if a routine or timer queue is already running.
bool relay_start_routine(const char *name, uint8_t index, const run_step_t *steps, uint8_t num_steps);
void relay_skip_step(void);
void relay_stop_all(void);
void relay_get_run_status(run_status_t *out);
