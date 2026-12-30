// Checking and saving routines, and the JSON nesting limit
#include "fakes.h"
#include "relay_controller.h"
#include "routine_store.h"
#include <string.h>

// The linker sends the store's fopen here, so /spiffs/routines.json can be faked
static const char *old_file;
FILE *__wrap_fopen(const char *path, const char *mode);
FILE *__wrap_fopen(const char *path, const char *mode) {
    CHECK(strcmp(path, "/spiffs/routines.json") == 0);
    return old_file ? fmemopen((void *)old_file, strlen(old_file), mode) : NULL;
}

static void start(void) {
    fake_reset(0);
    old_file = NULL;
}

static bool stored_is(const char *expected) {
    cJSON *routines = routine_store_load();
    char *text = cJSON_PrintUnformatted(routines);
    bool same = strcmp(text, expected) == 0;
    if (!same) printf("  Stored: %s\n", text);
    free(text);
    cJSON_Delete(routines);
    return same;
}

#define GOOD "[{\"name\":\"Morning\",\"steps\":[{\"id\":0,\"duration\":5},{\"id\":3,\"duration\":20}]}]"

static void starts_empty(void) {
    start();
    CHECK(stored_is("[]"));
}

static void saves_and_loads(void) {
    start();
    CHECK(routine_store_save(GOOD) == ESP_OK);
    CHECK(stored_is(GOOD));
}

static void keeps_only_known_fields(void) {
    start();
    CHECK(routine_store_save("[{\"name\":\"A\",\"order\":1,\"steps\":["
        "{\"id\":0,\"duration\":5,\"name\":\"Plants\",\"enabled\":true},"
        "{\"id\":1,\"duration\":5,\"enabled\":false}]}]") == ESP_OK);
    CHECK(stored_is("[{\"name\":\"A\",\"steps\":[{\"id\":0,\"duration\":5}]}]"));
}

static void rejects_bad_routines(void) {
    static const char *bad[] = {
        "", "nonsense", "{}", "null", "[1]", "[{}]",
        "[{\"name\":1,\"steps\":[]}]",
        "[{\"name\":\"A\"}]",
        "[{\"name\":\"A\",\"steps\":[{}]}]",
        "[{\"name\":\"A\",\"steps\":[{\"id\":4,\"duration\":5}]}]",
        "[{\"name\":\"A\",\"steps\":[{\"id\":-1,\"duration\":5}]}]",
        "[{\"name\":\"A\",\"steps\":[{\"id\":\"0\",\"duration\":5}]}]",
        "[{\"name\":\"A\",\"steps\":[{\"id\":0,\"duration\":0}]}]",
        "[{\"name\":\"A\",\"steps\":[{\"id\":0,\"duration\":21}]}]",
    };
    start();
    routine_store_save(GOOD);
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        if (routine_store_save(bad[i]) != ESP_ERR_INVALID_ARG) {
            printf("  Accepted: %s\n", bad[i]);
            tests_failed++;
        }
    }
    CHECK(stored_is(GOOD));
}

static void limits_steps(void) {
    for (int count = MAX_ROUTINE_STEPS; count <= MAX_ROUTINE_STEPS + 1; count++) {
        start();
        char json[1024] = "[{\"name\":\"A\",\"steps\":[";
        for (int i = 0; i < count; i++) strcat(json, i ? ",{\"id\":0,\"duration\":1}" : "{\"id\":0,\"duration\":1}");
        strcat(json, "]}]");
        CHECK(routine_store_save(json) == (count > MAX_ROUTINE_STEPS ? ESP_ERR_INVALID_ARG : ESP_OK));
    }
}

static void failed_saves_keep_the_old_routines(void) {
    start();
    routine_store_save(GOOD);

    static char big[4096];
    strcpy(big, "[{\"name\":\"");
    memset(big + strlen(big), 'x', 3500);
    strcat(big, "\",\"steps\":[]}]");
    CHECK(routine_store_save(big) == ESP_ERR_INVALID_SIZE);
    CHECK(stored_is(GOOD));

    fake_nvs_full = true;
    CHECK(routine_store_save("[]") == ESP_ERR_NVS_NOT_ENOUGH_SPACE);
    CHECK(stored_is(GOOD));
}

static void copies_the_old_file_once(void) {
    start();
    old_file = GOOD;
    CHECK(routine_store_init() == ESP_OK);
    CHECK(stored_is(GOOD));
    old_file = "[{\"name\":\"Other\",\"steps\":[]}]";
    CHECK(routine_store_init() == ESP_OK);
    CHECK(stored_is(GOOD));
}

// The web page update stops on an error here, so routines aren't erased uncopied
static void reports_when_the_old_file_cannot_be_copied(void) {
    start();
    old_file = GOOD;
    fake_nvs_full = true;
    CHECK(routine_store_init() != ESP_OK);
    old_file = "nonsense";
    CHECK(routine_store_init() == ESP_OK); // Nothing worth keeping
}

static bool parses_nested(int depth) {
    char json[4097];
    memset(json, '[', depth);
    memset(json + depth, ']', depth);
    json[depth * 2] = '\0';
    cJSON *parsed = cJSON_Parse(json);
    cJSON_Delete(parsed);
    return parsed != NULL;
}

// This is what let anyone on the network crash the controller through /api/login
static void deep_json_is_refused(void) {
    CHECK(parses_nested(4)); // As deep as routines go
    CHECK(!parses_nested(11)); // The web server's stack is sized for 10
    CHECK(!parses_nested(2048));
}

int main(void) {
    RUN(starts_empty);
    RUN(saves_and_loads);
    RUN(keeps_only_known_fields);
    RUN(rejects_bad_routines);
    RUN(limits_steps);
    RUN(failed_saves_keep_the_old_routines);
    RUN(copies_the_old_file_once);
    RUN(reports_when_the_old_file_cannot_be_copied);
    RUN(deep_json_is_refused);
    return tests_failed != 0;
}
