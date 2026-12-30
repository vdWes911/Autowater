// The timer queue, routines and the cut-off that stops water running for ever
#include "fakes.h"
#include "relay_controller.h"

static const int pins[NUM_RELAYS] = {6, 7, 5, 10};

static bool on(int relay) {
    CHECK(fake_pin_is_low(pins[relay]) == (relay_get_mode(relay) != RELAY_MODE_OFF));
    return fake_pin_is_low(pins[relay]);
}

static int count_on(void) {
    int count = 0;
    for (int i = 0; i < NUM_RELAYS; i++) count += on(i);
    return count;
}

static void at_most_one_on(void) {
    int count = 0;
    for (int i = 0; i < NUM_RELAYS; i++) count += fake_pin_is_low(pins[i]);
    CHECK(count <= 1);
}

static run_status_t status(void) {
    run_status_t s;
    relay_get_run_status(&s);
    return s;
}

static void start_at(TickType_t now) {
    fake_reset(now);
    relay_init();
    relay_stop_all();
}
static void start(void) { start_at(1000); }

static void everything_is_off_after_init(void) {
    fake_reset(0); // Every pin starts low, which would open the valves
    relay_init();
    CHECK(count_on() == 0);
}

static void manual_watering_stops_by_itself(void) {
    start();
    relay_switch_on(2);
    fake_advance_ms((MAX_ON_TIME_SEC - 1) * 1000);
    CHECK(on(2));
    CHECK(relay_get_remaining_time(2) == 1);
    fake_advance_ms(1000);
    CHECK(count_on() == 0);
}

static void no_cut_off_timer_means_no_water(void) {
    start();
    fake_timers_refuse = true;
    relay_switch_on(0);
    CHECK(count_on() == 0);
}

static void runner_steps_in_when_a_timer_is_lost(void) {
    start();
    fake_timers_never_fire = true;
    relay_queue_timer(0, 10);
    fake_advance_ms(9000);
    CHECK(on(0));
    fake_advance_ms(4000);
    CHECK(count_on() == 0);
    CHECK(status().kind == RUN_NONE);
}

static void timers_are_capped(void) {
    start();
    relay_queue_timer(0, 1000000);
    CHECK(relay_get_remaining_time(0) == MAX_ON_TIME_SEC);
}

static void unknown_stations_are_ignored(void) {
    start();
    relay_switch_on(NUM_RELAYS);
    relay_switch_off(NUM_RELAYS);
    relay_queue_timer(NUM_RELAYS, 10);
    CHECK(count_on() == 0);
    CHECK(status().kind == RUN_NONE);
}

static void queued_timers_take_turns(void) {
    start();
    fake_every_tick = at_most_one_on;
    relay_queue_timer(0, 10);
    relay_queue_timer(1, 10);
    relay_queue_timer(2, 10);
    CHECK(on(0) && !on(1) && !on(2));
    fake_advance_ms(11500);
    CHECK(on(1));
    fake_advance_ms(11000);
    CHECK(on(2));
    fake_advance_ms(12000);
    CHECK(count_on() == 0);
    CHECK(status().kind == RUN_NONE);
}

static void queueing_a_station_again_changes_its_time(void) {
    start();
    relay_queue_timer(0, 10);
    relay_queue_timer(1, 10);
    relay_queue_timer(1, 99);
    relay_queue_timer(0, 50);
    CHECK(status().num_steps == 2);
    CHECK(status().steps[1].duration_sec == 99);
    CHECK(relay_get_remaining_time(0) == 50);
}

static void switching_off_moves_on_or_leaves_the_queue(void) {
    start();
    relay_queue_timer(0, 10);
    relay_queue_timer(1, 10);
    relay_queue_timer(2, 10);
    relay_switch_off(1); // Waiting, so it just loses its place
    CHECK(on(0));
    CHECK(status().num_steps == 2);
    relay_switch_off(0); // Running, so the next one starts
    fake_advance_ms(1000);
    CHECK(on(2));
}

static void long_queues_forget_finished_steps(void) {
    start();
    fake_every_tick = at_most_one_on;
    relay_queue_timer(0, 5);
    for (int i = 1; i <= MAX_ROUTINE_STEPS * 2; i++) {
        relay_queue_timer(i % NUM_RELAYS, 5);
        relay_skip_step();
        fake_advance_ms(1000);
        CHECK(on(i % NUM_RELAYS));
        CHECK(status().num_steps <= MAX_ROUTINE_STEPS);
    }
}

static const run_step_t two_steps[] = {{0, 10}, {1, 20}};

static void routines_run_in_order(void) {
    start();
    CHECK(relay_start_routine("Morning", 3, two_steps, 2));
    CHECK(on(0));
    CHECK(status().kind == RUN_ROUTINE && status().routine_index == 3);
    CHECK(!relay_start_routine("Second", 0, two_steps, 2));
    relay_skip_step();
    fake_advance_ms(1000);
    CHECK(on(1) && !on(0));
    fake_advance_ms(21000);
    CHECK(status().kind == RUN_NONE);
}

static void routine_size_is_checked(void) {
    start();
    static const run_step_t many[MAX_ROUTINE_STEPS + 1];
    CHECK(!relay_start_routine("Empty", 0, many, 0));
    CHECK(!relay_start_routine("Long", 0, many, MAX_ROUTINE_STEPS + 1));
    CHECK(count_on() == 0);
}

static void timers_wait_for_the_routine(void) {
    start();
    fake_every_tick = at_most_one_on;
    relay_start_routine("Morning", 0, two_steps, 2);
    relay_queue_timer(3, 10);
    CHECK(status().num_pending == 1);
    fake_advance_ms(33000);
    CHECK(status().kind == RUN_QUEUE);
    CHECK(on(3));
}

static void stop_ends_everything(void) {
    start();
    relay_start_routine("Morning", 0, two_steps, 2);
    relay_queue_timer(3, 10);
    relay_stop_all();
    CHECK(count_on() == 0);
    fake_advance_ms(60000);
    CHECK(count_on() == 0);
}

// The tick counter wraps after 497 days
static void works_while_the_clock_wraps(void) {
    start_at(UINT32_MAX - 300);
    relay_queue_timer(0, 10);
    relay_queue_timer(1, 10);
    fake_advance_ms(9000);
    CHECK(on(0));
    fake_advance_ms(3000);
    CHECK(on(1) && !on(0));
    fake_advance_ms(12000);
    CHECK(count_on() == 0);
}

int main(void) {
    RUN(everything_is_off_after_init);
    RUN(manual_watering_stops_by_itself);
    RUN(no_cut_off_timer_means_no_water);
    RUN(runner_steps_in_when_a_timer_is_lost);
    RUN(timers_are_capped);
    RUN(unknown_stations_are_ignored);
    RUN(queued_timers_take_turns);
    RUN(queueing_a_station_again_changes_its_time);
    RUN(switching_off_moves_on_or_leaves_the_queue);
    RUN(long_queues_forget_finished_steps);
    RUN(routines_run_in_order);
    RUN(routine_size_is_checked);
    RUN(timers_wait_for_the_routine);
    RUN(stop_ends_everything);
    RUN(works_while_the_clock_wraps);
    return tests_failed != 0;
}
